/* SPDX-License-Identifier: MIT
 * Single-owner polled G15C hardware path for the temporary J516c BSP.
 * The firmware and UAT walker can retain pointers after errors. Use one
 * non-recycling reserved pool, and never retry the boot in the same session.
 */
#include "g9_agx_platform.h"
#include <string.h>
#ifndef G9_BOOT_PROBE
#include "g9_submit.h"
#include "g9_dispatch.h"
#include "../../protocol.h"
#include "readback.h"
#endif

extern void g9_hw_log(const char *, uint64_t, uint64_t, uint64_t);
extern void g9_hw_delay(unsigned);
extern int g9_hw_map(uint64_t, uint64_t, unsigned);
extern int g9_hw_overlap(void *, uint64_t, uint64_t);
extern uint64_t g9_hw_reserve(uint64_t, uint64_t);

#define PAGE_BYTES UINT64_C(0x4000)
#define RETAIN_BYTES (UINT64_C(1600) << 20)
#define HOST_BYTES (UINT64_C(32) << 20)
#define USER_SIZE (UINT64_C(256) << 10)

#define PTR(pa) ((uint8_t *)(uintptr_t)(pa))

static struct agxw_g17_boot gpu;
static struct agxw_g17_boot_config config;
static struct agxw_g17_boot_ops bops;
static struct agxw_g17_job_ops jops;
static struct g9_agx_j516c_resources res;
static struct {
    uint64_t base, used, cached_used, tables[1024], graph_pa[2048];
    unsigned ntables, npa;
    uint64_t last_poll;
    int started, active, fault;
} pool;

static void barrier(void *ctx)
{
    (void)ctx;
    __asm__ volatile("dsb sy" ::: "memory");
}

static void tlbi_all(void *ctx)
{
    (void)ctx;
    __asm__ volatile("dsb sy\n\ttlbi vmalle1os\n\tdsb sy\n\tisb" ::: "memory");
}

static void tlbi_asid(void *ctx, uint32_t asid)
{
    (void)ctx;
    uint64_t value = (uint64_t)(asid & 0xffffu) << 48;
    __asm__ volatile("dsb sy\n\ttlbi aside1os, %0\n\tdsb sy\n\tisb" :: "r"(value) : "memory");
}

static uint64_t counter(void *ctx)
{
    uint64_t v;
    (void)ctx;
    __asm__ volatile("isb\n\tmrs %0, cntpct_el0" : "=r"(v));
    return v;
}

static void delay(void *ctx, uint32_t us)
{
    (void)ctx;
    g9_hw_delay(us);
}

static void clean(void *ctx, const void *p, size_t n)
{
    uint64_t ctr;
    __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
    uintptr_t step = (uintptr_t)4 << ((ctr >> 16) & 15u);
    uintptr_t end = (uintptr_t)p + n;
    for (uintptr_t v = (uintptr_t)p & ~(step-1); v < end; v += step)
        __asm__ volatile("dc cvac, %0" :: "r"(v) : "memory");
    barrier(ctx);
}

static uintptr_t reg_pa(uint32_t win, uint32_t offset, uint32_t bytes)
{
    const struct g9_agx_phys_range *range = win == AGXW_G17_WINDOW_SGX ?
        &res.sgx_mmio : &res.asc_mmio;
    if ((win != AGXW_G17_WINDOW_SGX && win != AGXW_G17_WINDOW_GFX) ||
        (offset & (bytes-1)) || (uint64_t)offset + bytes > range->size) {
        pool.fault = 1;
        return 0;
    }
    return (uintptr_t)(range->base + offset);
}

#define IO(bits, type) \
static type read##bits(void *ctx, uint32_t win, uint32_t off) { \
    uintptr_t p = reg_pa(win, off, sizeof(type)); \
    barrier(ctx); type result = p ? *(volatile type *)p : 0; barrier(ctx); return result; \
} \
static void write##bits(void *ctx, uint32_t win, uint32_t off, type val) { \
    uintptr_t p = reg_pa(win, off, sizeof(type)); \
    barrier(ctx); if (p) *(volatile type *)p = val; barrier(ctx); \
}
IO(32, uint32_t)
IO(64, uint64_t)

static uint64_t retain(uint64_t n)
{
    if (!pool.base || !n || n > RETAIN_BYTES - pool.used) return 0;
    uint64_t pa = pool.base + pool.used;
    pool.used += (n + PAGE_BYTES - 1) & ~(PAGE_BYTES - 1);
    return pa;
}

static int dma(void *ctx, uint32_t role, uint8_t ep, uint64_t bytes, uint64_t *pa)
{
    (void)ctx; (void)role; (void)ep;
    if (!pa || bytes > (16u << 20)) return -1;
    *pa = retain(bytes);
    return *pa ? 0 : -1;
}

static int32_t table_alloc(void *ctx, uint32_t level, struct agxw_kernel_uat_page *out)
{
    (void)ctx; (void)level;
    if (!out || pool.ntables >= sizeof(pool.tables)/sizeof(pool.tables[0])) return -1;
    uint64_t p = retain(PAGE_BYTES);
    if (!p) return -1;
    pool.tables[pool.ntables++] = p;
    *out = (struct agxw_kernel_uat_page){p,p,p};
    return 0;
}

static void table_release(void *ctx, const struct agxw_kernel_uat_page *page)
{
    (void)ctx; (void)page; /* Permanently retained by the firmware session. */
}

static int32_t resolve(void *ctx, uint64_t pa, struct agxw_kernel_uat_page *out)
{
    (void)ctx;
    if (!out || !pa || (pa & (PAGE_BYTES-1))) return -1;
    /* The boot graph temporarily points upper L1[2] at iBoot's shared
     * L2. It predates the allocator. Accept only the two validated table
     * regions, never the other iBoot objects or arbitrary physical RAM. */
    if ((pa >= res.shared_l2.physical && pa-res.shared_l2.physical < res.shared_l2.size) ||
        (pa >= res.pagetables.physical && pa-res.pagetables.physical < res.pagetables.size)) {
        *out = (struct agxw_kernel_uat_page){pa,pa,pa};
        return 0;
    }
    for (unsigned i = 0; i < pool.ntables; ++i) {
        if (pool.tables[i] == pa) {
            *out = (struct agxw_kernel_uat_page){pa,pa,pa};
            return 0;
        }
    }
    return -1;
}

static int32_t table_read(void *ctx, const struct agxw_kernel_uat_page *page,
                          uint32_t off, uint64_t *out)
{
    if (!page || !page->cpu_cookie || !out || (off & 7) || off > PAGE_BYTES-8) return -1;
    barrier(ctx);
    *out = *(volatile uint64_t *)(PTR(page->cpu_cookie) + off);
    return 0;
}

static int32_t table_write(void *ctx, const struct agxw_kernel_uat_page *page,
                           uint32_t off, uint64_t value)
{
    if (!page || !page->cpu_cookie || (off & 7) || off > PAGE_BYTES-8) return -1;
    uint8_t *p = PTR(page->cpu_cookie) + off;
    *(volatile uint64_t *)p = value;
    clean(ctx, p, 8);
    return 0;
}

static int graph_alloc(void *ctx, uint32_t id, uint32_t pages, struct agxw_g17_buffer *buf)
{
    (void)ctx; (void)id;
    if (!buf || !pages || pages > sizeof(pool.graph_pa)/sizeof(pool.graph_pa[0])-pool.npa)
        return -1;
    uint64_t pa = retain(pages * PAGE_BYTES);
    if (!pa) return -1;
    uint64_t *list = &pool.graph_pa[pool.npa];
    for (uint32_t i=0; i<pages; ++i) list[i] = pa + i*PAGE_BYTES;
    pool.npa += pages;
    buf->cpu = PTR(pa);
    buf->pages = list;
    buf->cookie = pa;
    buf->page_count = pages;
    return 0;
}

static int graph_release(void *ctx, struct agxw_g17_buffer *buf)
{
    (void)ctx; (void)buf;
    return -1;
}

static int graph_sync(void *ctx, const struct agxw_g17_buffer *buf)
{
    if (!buf || !buf->cpu) return -1;
    clean(ctx, buf->cpu, buf->page_count * PAGE_BYTES);
    return 0;
}

static int job_alloc(void *ctx, uint32_t purpose, uint64_t n, struct agxw_g17_job_memory *mem)
{
    (void)ctx;
    if (!mem || !n || (n & (PAGE_BYTES-1))) return -1;
    uint64_t pa;
    if (purpose == AGXW_G17_JOB_MEM_HOST) {
        if (n > HOST_BYTES - pool.cached_used) return -1;
        pa = pool.base + RETAIN_BYTES + pool.cached_used;
        pool.cached_used += n;
    } else {
        pa = retain(n);
    }
    if (!pa) return -1;
    mem->physical = pa;
    mem->cpu = PTR(pa);
    mem->bytes = n;
    return 0;
}

static int physical_read(void *ctx, uint64_t pa, void *out, uint32_t n)
{
    if (!out || !n || n > 48 || pa < pool.base || n > pool.used ||
        pa - pool.base > pool.used - n || (pa & (PAGE_BYTES-1)) + n > PAGE_BYTES)
        return -1;
    barrier(ctx);
    memcpy(out,PTR(pa),n);
    return 0;
}

void g9_hw_stop(void)
{
    if (!pool.active) return;
    struct agxw_g17_gpu_off_result result = {0};
    pool.active = 0;
    int rc = agxw_g15_boot_gpu_off(&gpu, &result);
    g9_hw_log("power-off", (uint32_t)rc, result.step, result.control[0]);
}

void g9_hw_idle(void)
{
    if (!pool.active) return;
    uint64_t now = counter(NULL);
    if (now - pool.last_poll < config.counter_hz/100) return;
    pool.last_poll = now;
    int rc = agxw_g15_boot_poll(&gpu);
    if (rc || pool.fault) {
        g9_hw_log("poll-error", (uint32_t)rc, gpu.trace.failed_stage, gpu.trace.detail);
        g9_hw_stop();
    }
}

static int known_image(const uint8_t *text, uint64_t minor)
{
    if (minor != 41 && minor != 60) return 0;
    if (agxw_g17_fw_text_is_v27_3(text,AGXW_G15C_TEXT_SIZE) != (minor==60)) return 0;
    uint32_t off;
    memcpy(&off,text+0x20c,4);
    if (off > AGXW_G15C_TEXT_SIZE-128 || memcmp(text+0x204,"uuid",4) || text[0x208]!=5) return 0;
    for (unsigned i=0; i<116 && text[off+i]; i++)
        if (!memcmp(text+off+i,minor==41 ? "-3514.41." : "-3514.60.",9)) return 1;
    return 0;
}

int g9_hw_start(const uint64_t *r)
{
    if (pool.started || !r || r[0]!=0x6031 || r[1]!=0x46) return -1;
    pool.started = 1;
    res.chip_id = (uint32_t)r[0];
    res.board_id = (uint32_t)r[1];
    res.sgx_mmio = (struct g9_agx_phys_range){r[2],r[3]};
    res.asc_mmio = (struct g9_agx_phys_range){r[4],r[5]};
    struct agxw_g17_memory_region *regions[] = {&res.handoff,&res.ttbs,&res.pagetables,
        &res.shared_l2,&res.gfx_text,&res.gfx_data,&res.gfx_shared_ro};
    for (unsigned i=0; i<7; i++) {
        uint64_t pa = r[6+i*2];
        *regions[i]=(struct agxw_g17_memory_region){pa,r[7+i*2],i<5? PTR(pa):NULL};
    }
    int rc = g9_agx_j516c_validate_resources(&res,g9_hw_overlap,NULL);
    if (rc) {
        g9_hw_log("resources", (uint32_t)rc, r[3], r[5]);
        return -1;
    }
    if (g9_hw_map(r[2],r[3],1) || g9_hw_map(r[4],r[5],1) ||
        g9_hw_map(r[14],r[15],0)) return -1;
    if (!known_image(res.gfx_text.cpu,r[20])) {
        g9_hw_log("unsupported-rtkit",0,0,0);
        return -1;
    }
    for (unsigned i=0; i<4; i++)
        if (g9_hw_map(regions[i]->physical,regions[i]->size,2)) return -1;
    pool.base = g9_hw_reserve(RETAIN_BYTES+HOST_BYTES,HOST_BYTES);
    if (!pool.base) {
        g9_hw_log("reserve-failed", RETAIN_BYTES,0,0);
        return -1;
    }
    for (unsigned i=0; i<7; i++) {
        uint64_t p = regions[i]->physical;
        if (p < pool.base+RETAIN_BYTES+HOST_BYTES && p+regions[i]->size > pool.base) return -1;
    }
    bops = (struct agxw_g17_boot_ops){
        .context=&pool, .read32=read32, .write32=write32, .read64=read64, .write64=write64,
        .sleep_us=delay, .stall_us=delay, .counter=counter, .barrier=barrier,
        .tlbi_all=tlbi_all, .tlbi_asid=tlbi_asid, .alloc_dma=dma, .clean_poc=clean
    };
    struct agxw_kernel_uat_ops uat={&pool, table_alloc, table_release, table_read, table_write, tlbi_all, resolve};
    struct agxw_g17_ops graph={&pool,graph_alloc,graph_release,graph_sync};
    struct agxw_kernel_uat_page root;
    if (table_alloc(NULL,0,&root)) return -1;
    uint64_t hz;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(hz));
    rc = g9_agx_j516c_init_boot_config(&res,NULL,NULL,&bops,&root,&uat,&graph,hz,&config);
    g9_hw_log("boot-config", (uint32_t)rc, hz, config.fw_v27_3);
    if (rc) return -1;
    jops=(struct agxw_g17_job_ops){.context=&pool,.allocate=job_alloc,
          .flags=AGXW_G17_JOB_ZEROED,.read_physical=physical_read};
    rc=agxw_g15_boot_run(&gpu,&bops,&config);
    if (rc || !gpu.running || pool.fault) {
        g9_hw_log("boot-state",gpu.trace.id_version,gpu.trace.total_cores,(uint32_t)gpu.trace.uat_status);
        g9_hw_log("boot-failed",(uint32_t)rc,gpu.trace.failed_stage,gpu.trace.detail);
        /* No shutdown write on a busy or unrecognized device. Past cold
         * admission the physical GPU belongs to this firmware session. */
        if (gpu.trace.failed_stage >= AGXW_G17_STAGE_UAT_PREPARE || gpu.running) {
            pool.active=1;
            g9_hw_stop();
        }
        return -1;
    }
    pool.active=1;
    g9_hw_log("rtkit-running",gpu.trace.id_version,gpu.trace.total_cores,pool.used);
    return 0;
}

#ifndef G9_BOOT_PROBE
/* Only g9_hw_start can set active, after the T6031 / board 46 gate,
 * G15C resource and firmware checks, and RTKit startup. */
unsigned g9_hw_adapter(void)
{
    return pool.active ? G9_T6031 : 0;
}

/* Fixed, page-aligned CPU-only slots precede the job allocator. Reserve
 * both before opening the queue so a later guest restart can reuse them. */
/* Depth, upload, bound texture and a 1280 x 800 front buffer. */
/* The BSP submits one job at a time. The last completed destination and
 * read-only texels remain mapped until the next submission. Comparison and
 * desktop paths always read back the full surface. GPU-only draws copy
 * conservative spans after retirement. Comparison also checks those spans. */
static struct {
    unsigned color, depth, texture, width, height, texture_words;
    const unsigned *color_ptr, *depth_ptr, *texture_ptr;
    uint64_t target_bytes_saved, texture_bytes_saved;
} resident;

extern void g9_hw_reuse(unsigned, uint64_t, uint64_t);

static void invalidate_all(void)
{
    resident.color = resident.depth = resident.texture = 0;
    resident.texture_words = 0;
    resident.color_ptr = resident.depth_ptr = resident.texture_ptr = NULL;
}

void g9_hw_cpu_write(unsigned command)
{
    switch (command) {
    case G9_CLEAR:   resident.color = 0; break;
    case G9_Z_CLEAR: resident.depth = 0; break;
    case G9_BIND:    resident.texture = 0; break;
    default:         invalidate_all(); break;
    }
}

#define PLANE_BYTES (9u << 20)
#define REF_BYTES (9u << 20)
void *g9_hw_planes(unsigned size)
{
    if (!pool.active || size > PLANE_BYTES) return NULL;
    /* Called on every OPEN and before the aliasing VGA palette job. */
    invalidate_all();
    if (!pool.cached_used) pool.cached_used = PLANE_BYTES + REF_BYTES;
    return PTR(pool.base + RETAIN_BYTES);
}
void *g9_hw_reference(unsigned size)
{
    if (!pool.active || size > REF_BYTES || !pool.cached_used) return NULL;
    return PTR(pool.base + RETAIN_BYTES + PLANE_BYTES);
}

static uint64_t arena, usc, packet, dst;
static uint32_t generation, draws, desktop_frames;
static _Alignas(64) uint8_t payload[4096];

/* The only GPU-accessible data from Windows are validated attributes, texels and the
 * bounded surface contents. The shader, USC/CDM streams and addresses never
 * come from the guest. No second submission before the first has retired. */
static int render(const unsigned *v, unsigned w, unsigned h, unsigned *pixels,
               unsigned *depth, const unsigned *image,
               const unsigned *expected, const unsigned *expected_z, const unsigned *palette)
{
    if (!pool.active || pool.fault || !gpu.running || !v || !pixels || (!palette && !depth) || !image ||
        !w || !h || w>1280 || h>800 || generation==UINT32_MAX) return 0;
    unsigned n = w*h, flags = v[9], words = 0;
    if (palette) {
        if (flags!=1024 || w!=640 || h!=480) return 0;
    } else if (flags==G9_COPY_RECT || flags==G9_FILL_RECT) {
        if (!v[2] || !v[3] || v[2]>w || v[3]>h || v[0]>w-v[2] || v[1]>h-v[3]) return 0;
        if (flags==G9_COPY_RECT) {
            if (v[2]>G9_TILE || v[3]>G9_TILE) return 0;
            words=v[2]*v[3];
        }
    } else {
        if (!G9_VALID_DRAW_FLAGS(flags)) return 0;
        if (flags & G9_EFFECTS)
            for (unsigned i=21; i<24; ++i)
                if (!G9_VALID_FX(flags,v[i])) return 0;
        if (flags & 1u) {
            if (!G9_FITS_IMAGE(v[19],v[20])) return 0;
            words=v[19]*v[20];
        }
    }
    if (expected && !expected_z && !palette) return 0;
    uint32_t bytes = sizeof(payload);
    if (!arena) {
        arena=retain(USER_SIZE);
        usc=retain(USER_SIZE);
        packet=retain(G9_PACKET_SIZE);
        dst=retain(G9_DST_SIZE);
        if (!arena || !usc || !packet || !dst) goto fail;
        g9_hw_log("open-begin", pool.used, pool.ntables, 0);
        int rc=g9_submit_init(&gpu,&jops,arena,usc,packet,dst);
        g9_hw_log("open-end",(uint32_t)rc,pool.used,pool.ntables);
        if (rc || pool.fault) goto fail;
    }
    memcpy(PTR(packet), v, G9_WORDS*sizeof(*v));
    if (palette) {
        memcpy(PTR(packet)+G9_WORDS*4, palette, 64);
        memcpy(PTR(packet)+G9_WORDS*4+64, image, 0x40000);
    } else {
        if (resident.width != w || resident.height != h) invalidate_all();
        if (resident.color_ptr != pixels) resident.color = 0;
        if (resident.depth_ptr != depth) resident.depth = 0;
        if (words) {
            /* COPY_RECT uses transient upload data, never the bound texture. */
            if (flags == G9_COPY_RECT || resident.texture_ptr != image ||
                resident.texture_words != words) resident.texture = 0;
            if (!resident.texture) memcpy(PTR(packet)+G9_WORDS*4, image, words*4);
            else resident.texture_bytes_saved += words*4;
        }
        if (!resident.color) memcpy(PTR(dst), pixels, n*4);
        else resident.target_bytes_saved += n*4;
        if (flags & 6u) {
            if (!resident.depth) memcpy(PTR(dst)+n*4,depth,n*4);
            else resident.target_bytes_saved += n*4;
        }
    }
    int rc=g9_dispatch(PTR(arena),PTR(usc),w,h,payload,&bytes);
    if (rc || !bytes || bytes>sizeof(payload)) {
        g9_hw_log("encode-failed",(uint32_t)rc,w,h);
        goto fail;
    }
    barrier(NULL);
    uint32_t tag=++generation;
    unsigned draw = palette ? 0 : ++draws;
    /* The optional GL 1.1 mask and logic-op tests emit per-pixel repairs.
     * Preserve a bounded full trace on the comparison build only. */
    unsigned trace = draw && draw <= (expected ? 4096u : 512u);
    if (trace) {
        g9_hw_log("submit",draw,w,h);
        g9_hw_log("state",draw,flags,words);
    }
    uint64_t start=counter(NULL);
    rc=g9_submit_compute(payload,bytes,tag);
    barrier(NULL);
    if (rc || pool.fault) {
        g9_hw_log("submit-failed",tag,(uint32_t)rc,gpu.trace.detail);
        goto fail;
    }
    uint64_t elapsed=counter(NULL)-start;
    if (trace) g9_hw_log("retired",draw,elapsed,config.counter_hz);
    if (expected) {
        volatile uint32_t *data=(volatile uint32_t *)PTR(dst);
        uint32_t changed=0;
        for (unsigned i=0; i<n; ++i) {
            uint32_t pixel=data[i];
            if (pixel!=expected[i]) {
                g9_hw_log("mismatch",tag,i,0);
                goto fail;
            }
            if ((flags & 6u) && data[n+i]!=expected_z[i]) {
                g9_hw_log("z-mismatch",tag,i,((uint64_t)data[n+i]<<32)|expected_z[i]);
                goto fail;
            }
            changed += pixel!=pixels[i];
        }
        /* Compare the optimized copy as well as every hardware word. A
         * missing span must fail here, before a subsequent clear can hide it.
         * Keep the normal full readback for the comparison profile below. */
        if (!palette) {
            g9_readback_gpu_only(v,w,h,PTR(dst),pixels,depth);
            if (memcmp(pixels,expected,n*4) ||
                ((flags & 4u) && memcmp(depth,expected_z,n*4))) {
                g9_hw_log("mismatch",tag,n,0);
                goto fail;
            }
        }
        if (trace) g9_hw_log("matched",draw,n,changed);
    }
    if (!palette) {
        resident.width = w;
        resident.height = h;
        resident.color = 1;
        resident.color_ptr = pixels;
        if (flags & 6u) {
            resident.depth = 1;
            resident.depth_ptr = depth;
        }
        if (flags & 1u) {
            resident.texture = 1;
            resident.texture_ptr = image;
            resident.texture_words = words;
        }
        if (trace && !(draw % 64))
            g9_hw_reuse(draw,resident.target_bytes_saved,resident.texture_bytes_saved);
    }
    if (palette && (++desktop_frames<=4 || !(desktop_frames%128)))
        g9_hw_log(expected ? "desktop-checked" : "desktop",desktop_frames,tag,elapsed);
    if (expected || palette) {
        memcpy(pixels,PTR(dst),n*sizeof(*pixels));
        if (flags & 4u) memcpy(depth,PTR(dst)+n*4,n*4);
    } else {
        g9_readback_gpu_only(v,w,h,PTR(dst),pixels,depth);
    }
    return 1;
fail:
    invalidate_all();
    g9_hw_stop();
    return 0;
}

int g9_hw_draw(const unsigned *v, unsigned w, unsigned h, unsigned *pixels,
               unsigned *depth, const unsigned *image,
               const unsigned *expected, const unsigned *expected_z)
{
    return render(v,w,h,pixels,depth,image,expected,expected_z,NULL);
}

/* Only CSM's planar VGA path can call this. No palette, guest addresses,
 * screen contents or pixel hashes are ever reported over the serial port. */
int g9_hw_desktop(const unsigned char *vram, const unsigned *palette,
                  unsigned *out, int check)
{
    static const unsigned cmd[G9_WORDS] = { [9] = 1024 };
    if (!palette || !g9_hw_planes(PLANE_BYTES)) return 0;
    return render(cmd,640,480,out,NULL,(const unsigned *)vram,check?out:NULL,NULL,palette);
}
#endif
