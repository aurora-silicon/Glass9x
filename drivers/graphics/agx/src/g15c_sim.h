/* SPDX-License-Identifier: MIT
 * Shared T6031 responder for the render and compute lifecycle executables.
 * Both walk the same firmware tables, mailbox and device-control rings.
 * Each executable supplies its own work encoder, clock and doorbell handling.
 */
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "agxw_boot_common.h"
#include "agxw_g15_boot.h"
#include "agxw_g15_job.h"
#include "g9_agx_platform.h"

#define PAGE_SZ UINT64_C(0x4000)
#define PA_MASK UINT64_C(0x3ffffffc000)

/* T6031 SGX / ASC register offsets (matching agxw_g15_boot.c). */
#define REG_PMGR_AFR 0xe80100u
#define REG_PMGR_GFX 0xe80110u
#define REG_SGX_START_POKE 0xd14000u
#define REG_SGX_ID_VERSION 0xd04000u
#define REG_SGX_ID_COUNTS_1 0xd04010u
#define REG_SGX_CORE_MASK_0 0xe01500u
#define REG_SGX_CORE_MASK_1 0xe01504u
#define REG_SGX_AXI2AF_104 0x1000104u
#define REG_SGX_AXI2AF_108 0x1000108u
#define REG_SGX_HOST_BLOCK 0xd60000u
#define REG_SGX_HOST_READY 0xd60060u

#define REG_ASC_CPU_CONTROL 0x0044u
#define REG_ASC_CPU_STATUS 0x0048u
#define REG_ASC_A2I_CONTROL 0x8110u
#define REG_ASC_I2A_CONTROL 0x8114u
#define REG_ASC_A2I_SEND0 0x8800u
#define REG_ASC_A2I_SEND1 0x8808u
#define REG_ASC_I2A_RECV0 0x8830u
#define REG_ASC_I2A_RECV1 0x8838u
#define MBOX_EMPTY (1u << 17)

#define PPL_MAGIC UINT64_C(0x4b1d000000000003)
#define ROOT_MAGIC_T6031 UINT64_C(0x0c8a836f049604b8)

#define MAX_PHYS_SEGMENTS 1024u
#define MAX_MBOX_QUEUE 64u

struct phys_segment {
    uint64_t pa;
    uint64_t size;
    uint8_t *cpu;
    int is_mmap;
};

struct mbox_msg {
    uint64_t lo;
    uint64_t hi;
};

enum sim_fault_mode {
    SIM_MODE_LIFECYCLE = 0,
    SIM_MODE_TIMEOUT = 1,
    SIM_MODE_FW_HALT = 2
};

struct g15c_sim {
    struct phys_segment segs[MAX_PHYS_SEGMENTS];
    uint32_t seg_count;
    uint64_t next_pa;

    /* iBoot carveouts */
    uint8_t *handoff;
    uint64_t handoff_pa;
    uint8_t *ttbs;
    uint64_t ttbs_pa;
    uint8_t *pagetables;
    uint64_t pagetables_pa;
    uint8_t *shared_l2;
    uint64_t shared_l2_pa;
    uint64_t text_pa;
    uint64_t data_pa;
    uint64_t shared_ro_pa;

    /* Hardware register state */
    uint32_t pmgr_afr;
    uint32_t pmgr_gfx;
    uint32_t start_poke;
    uint32_t axi2af_104;
    uint32_t axi2af_108;
    uint32_t host_ready;
    uint32_t asc_ctrl;
    uint32_t asc_status;

    /* Mailbox queues (I2A = firmware -> host) */
    struct mbox_msg i2a[MAX_MBOX_QUEUE];
    uint32_t i2a_head;
    uint32_t i2a_tail;
    uint64_t a2i_lo;
    int a2i_have_lo;

    /* Firmware protocol state discovered via real UAT walks */
    uint64_t root_va;
    uint64_t runtime_va;
    uint64_t control_va;
    uint64_t fwdata_va;
    uint64_t devctl_gen_va;
    uint64_t devctl_state_va;
    uint64_t devctl_ring_va;
    uint64_t ch_state_va[3];
    uint64_t ch_ring_va[3];
    uint32_t ch_read[3];
    int hello_acked;
    int epmap_acked;
    int ep1_started;
    int crashlog_echoed;
    int log_buf_received;
    int ap_pwr_acked;
    int ep20_started;
    int ep21_started;
    int initdata_received;
    int devctl_boot_retired;
    int receive_db_seen;
    int sched_ctx_registered;
    int defer_work_completion;
    uint32_t pending_work_mask;

    int compute_pending;
    uint32_t compute_delay_polls;
    enum sim_fault_mode fault_mode;

    /* Architectural hook telemetry */
    uint64_t counter_ticks;
    uint64_t clean_poc_calls;
    uint64_t clean_poc_bytes;
    uint64_t barrier_calls;
    uint64_t tlbi_all_calls;
    uint64_t tlbi_asid_calls;
    uint64_t total_job_alloc_bytes;
    uint32_t total_job_allocs;
    uint64_t total_graph_alloc_bytes;
    uint32_t total_graph_allocs;
    uint32_t uat_table_allocs;
    uint32_t power_hook_on;
    uint32_t power_hook_off;
    uint32_t render_completions;
    uint64_t read_physical_calls;
    uint32_t uat_root_allocs;
    uint32_t compute_completions;
    uint64_t last_cs_base_seen;
    uint64_t last_cs_end_m4_seen;
    uint32_t last_pixel_written;
};

static int fail_msg(const char *msg)
{
    fprintf(stderr, "E2E FAIL: %s\n", msg);
    return 1;
}

static uint8_t *sim_alloc_seg(struct g15c_sim *sim, uint64_t size, int use_mmap,
                              uint64_t *pa_out)
{
    uint64_t aligned = (size + PAGE_SZ - 1u) & ~(PAGE_SZ - 1u);
    uint8_t *cpu;

    if (sim->seg_count >= MAX_PHYS_SEGMENTS)
        return NULL;
    if (use_mmap) {
        void *p = mmap(NULL, (size_t)aligned, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANON, -1, 0);
        if (p == MAP_FAILED)
            return NULL;
        cpu = (uint8_t *)p;
    } else {
        cpu = (uint8_t *)calloc(1u, (size_t)aligned);
        if (cpu == NULL)
            return NULL;
    }
    uint64_t pa = sim->next_pa;
    sim->next_pa += aligned + PAGE_SZ; /* 16 KiB unmapped guard between segments */
    sim->segs[sim->seg_count].pa = pa;
    sim->segs[sim->seg_count].size = aligned;
    sim->segs[sim->seg_count].cpu = cpu;
    sim->segs[sim->seg_count].is_mmap = use_mmap;
    sim->seg_count++;
    *pa_out = pa;
    return cpu;
}

static uint8_t *sim_pa_to_cpu(const struct g15c_sim *sim, uint64_t pa, size_t len)
{
    for (uint32_t i = 0u; i < sim->seg_count; i++) {
        const struct phys_segment *s = &sim->segs[i];
        if (pa >= s->pa && pa - s->pa <= s->size && len <= s->size - (pa - s->pa))
            return s->cpu + (pa - s->pa);
    }
    return NULL;
}

static int sim_phys_read64(void *ctx, uint64_t pa, uint64_t *out)
{
    const struct g15c_sim *sim = (const struct g15c_sim *)ctx;
    uint8_t *p = sim_pa_to_cpu(sim, pa, 8u);
    if (p == NULL)
        return -1;
    *out = agxw_le_ld64(p, 0u);
    return 0;
}

/* Walk context-0 upper UAT (TTBAT[0].ttb1 -> L1 -> L2 -> L3) like real ASC firmware. */
static uint8_t *sim_fw_va_to_cpu(const struct g15c_sim *sim, uint64_t va, size_t len)
{
    uint64_t ttb1 = agxw_le_ld64(sim->ttbs, 8u);
    uint64_t root_pa = ttb1 & PA_MASK;
    uint64_t pa = 0u;
    uint64_t pte = 0u;

    if ((ttb1 & 1u) == 0u || root_pa == 0u)
        return NULL;
    if (ntasi_agx_uat_walk_root(&ntasi_agx_uat_params_g15plus, sim_phys_read64,
                                (void *)sim, root_pa, va, &pa, &pte) != NTASI_AGX_UAT_OK)
        return NULL;
    return sim_pa_to_cpu(sim, pa, len);
}

static void sim_push_i2a(struct g15c_sim *sim, uint8_t ep, uint64_t msg)
{
    uint32_t next = (sim->i2a_tail + 1u) % MAX_MBOX_QUEUE;
    if (next == sim->i2a_head)
        return;
    sim->i2a[sim->i2a_tail].lo = msg;
    sim->i2a[sim->i2a_tail].hi = (uint64_t)ep;
    sim->i2a_tail = next;
}

static void sim_doorbell(struct g15c_sim *sim, uint32_t ch);

static void sim_handle_a2i(struct g15c_sim *sim, uint8_t ep, uint64_t msg)
{
    if (ep == 0u) {
        uint32_t mtype = (uint32_t)((msg >> 52) & 0xffu);
        if (mtype == 2u) { /* HELLO_REPLY */
            sim->hello_acked = 1;
            /* Send EPMAP covering EP0, EP1 (CRASHLOG), EP0x20, EP0x21 (last=1). */
            uint64_t epmap = (UINT64_C(8) << 52) | (UINT64_C(1) << 51) |
                             (UINT64_C(0) << 32) | 0x00000003u;
            sim_push_i2a(sim, 0u, epmap);
        } else if (mtype == 8u) { /* EPMAP_REPLY */
            sim->epmap_acked = 1;
        } else if (mtype == 5u) { /* STARTEP */
            uint32_t target_ep = (uint32_t)((msg >> 32) & 0xffu);
            if (target_ep == 1u) {
                sim->ep1_started = 1;
                /* Firmware sends COPROC_PLACES_BUFFERS request naming __DATA_SHARED_RO. */
                uint64_t req = (UINT64_C(1) << 52) | (UINT64_C(2) << 44) |
                               UINT64_C(0x00000018c000);
                sim_push_i2a(sim, 1u, req);
            } else if (target_ep == 0x20u) {
                sim->ep20_started = 1;
            } else if (target_ep == 0x21u) {
                sim->ep21_started = 1;
            }
        } else if (mtype == 11u) { /* AP_PWR */
            sim->ap_pwr_acked = 1;
            sim_push_i2a(sim, 0u, (UINT64_C(11) << 52) | (msg & 0xffffu));
        }
    } else if (ep == 1u) {
        uint32_t mtype = (uint32_t)((msg >> 52) & 0xffu);
        if (mtype == 1u) {
            sim->crashlog_echoed = 1;
        } else if (mtype == 9u) {
            sim->log_buf_received = 1;
        }
    } else if (ep == 0x20u) {
        /* EP_INITDATA: walk UAT to ROOT, validate magic, discover RUNTIME/CONTROL/DevCtl/channels. */
        uint64_t va = UINT64_C(0xfffff00000000000) | (msg & UINT64_C(0xfffffffffff));
        uint8_t *root = sim_fw_va_to_cpu(sim, va, 0xc8u);
        if (root != NULL && agxw_le_ld64(root, 0x00u) == ROOT_MAGIC_T6031 &&
            agxw_le_ld32(root, 0x2cu) != 0u) {
            sim->initdata_received = 1;
            sim->root_va = va;
            sim->runtime_va = agxw_le_ld64(root, 0x18u);
            sim->control_va = agxw_le_ld64(root, 0xa8u);
            sim->fwdata_va = agxw_le_ld64(root, 0xb0u);
            uint8_t *rt = sim_fw_va_to_cpu(sim, sim->runtime_va, 0x200u);
            uint8_t *ctrl = sim_fw_va_to_cpu(sim, sim->control_va, 0x20u);
            if (rt != NULL && ctrl != NULL) {
                sim->devctl_gen_va = agxw_le_ld64(rt, 0x018u);
                sim->devctl_state_va = agxw_le_ld64(rt, 0x1a0u);
                sim->devctl_ring_va = agxw_le_ld64(rt, 0x1b8u);
                for (uint32_t c = 0u; c < 3u; c++) {
                    sim->ch_state_va[c] = agxw_le_ld64(rt, 0x020u + (size_t)c * 0x20u);
                    sim->ch_ring_va[c] = agxw_le_ld64(rt, 0x038u + (size_t)c * 0x20u);
                }
                agxw_vol_st32(ctrl, 0x14u, 1u); /* CTRL_READY = 1 */
            }
        }
    } else if (ep == 0x21u) {
        if (msg == AGXW_G15_DEVCTL_DOORBELL) {
            uint8_t *st = sim_fw_va_to_cpu(sim, sim->devctl_state_va, 0x30u);
            uint8_t *rg = sim_fw_va_to_cpu(sim, sim->devctl_ring_va, 0x4000u);
            if (st != NULL && rg != NULL) {
                uint32_t wr = agxw_vol_ld32(st, 0x20u);
                uint32_t op0 = agxw_le_ld32(rg, 0u);
                uint32_t op1 = agxw_le_ld32(rg, 0x40u);
                if (wr == 2u && op0 == 0x30u && op1 == 0x0au)
                    sim->devctl_boot_retired = 1;
                agxw_vol_st32(st, 0x00u, wr);
                agxw_vol_st32(st, 0x10u, wr);
                uint8_t *gen_p = sim_fw_va_to_cpu(sim, sim->devctl_gen_va, 4u);
                uint8_t *tally_p = sim_fw_va_to_cpu(sim, sim->fwdata_va + 0xedc8u, 4u);
                if (gen_p != NULL && tally_p != NULL)
                    agxw_vol_st32(tally_p, 0u, agxw_vol_ld32(gen_p, 0u));
            }
        } else if (msg == AGXW_G15_RECEIVE_DOORBELL) {
            sim->receive_db_seen = 1;
        } else if ((msg & ~UINT64_C(0xff)) == AGXW_G15_DOORBELL_BASE) {
            uint32_t ch = (uint32_t)(msg & 0xffu);
            if (ch < 3u) sim_doorbell(sim, ch);
        }
    }
}

/* ---- Platform callbacks implementing agxw_g17_boot_ops / uat / graph / job ---- */

static uint32_t ops_read32(void *ctx, uint32_t win, uint32_t off)
{
    struct g15c_sim *sim = (struct g15c_sim *)ctx;
    if (win == AGXW_G17_WINDOW_SGX) {
        switch (off) {
        case REG_PMGR_AFR: return sim->pmgr_afr;
        case REG_PMGR_GFX: return sim->pmgr_gfx;
        case REG_SGX_ID_VERSION: return 0x07041100u;
        case REG_SGX_ID_COUNTS_1: return 0x0021040au;
        case REG_SGX_CORE_MASK_0: return 0xffffffffu;
        case REG_SGX_CORE_MASK_1: return 0x000000ffu;
        case REG_SGX_AXI2AF_104: return sim->axi2af_104;
        case REG_SGX_AXI2AF_108: return sim->axi2af_108;
        case REG_SGX_HOST_READY: return sim->host_ready;
        default: return 0u;
        }
    }
    if (win == AGXW_G17_WINDOW_GFX) {
        switch (off) {
        case REG_ASC_CPU_CONTROL: return sim->asc_ctrl;
        case REG_ASC_CPU_STATUS: return sim->asc_status;
        case REG_ASC_A2I_CONTROL: return 0u; /* never full */
        case REG_ASC_I2A_CONTROL:
            return (sim->i2a_head == sim->i2a_tail) ? MBOX_EMPTY : 0u;
        default: return 0u;
        }
    }
    return 0u;
}

static void ops_write32(void *ctx, uint32_t win, uint32_t off, uint32_t val)
{
    struct g15c_sim *sim = (struct g15c_sim *)ctx;
    if (win == AGXW_G17_WINDOW_SGX) {
        switch (off) {
        case REG_PMGR_AFR:
            sim->pmgr_afr = (val & 0xfu) | ((val & 0xfu) << 4);
            break;
        case REG_PMGR_GFX:
            sim->pmgr_gfx = (val & 0xfu) | ((val & 0xfu) << 4);
            break;
        case REG_SGX_START_POKE:
            sim->start_poke = val;
            break;
        case REG_SGX_AXI2AF_104:
            sim->axi2af_104 = val;
            break;
        case REG_SGX_AXI2AF_108:
            sim->axi2af_108 = val;
            break;
        case REG_SGX_HOST_READY:
            sim->host_ready = val;
            break;
        default:
            break;
        }
        return;
    }
    if (win == AGXW_G17_WINDOW_GFX && off == REG_ASC_CPU_CONTROL) {
        uint32_t prev = sim->asc_ctrl;
        sim->asc_ctrl = val;
        if ((prev & 0x10u) == 0u && (val & 0x10u) != 0u) {
            /* Cold ASC RUN: firmware requires zeroed PTPB and writes root[2] + FW magic. */
            int pt_zero = agxw_vol_all_zero(sim->pagetables, (size_t)AGXW_G15C_PAGETABLES_MIN);
            uint64_t ap_magic = agxw_vol_ld64(sim->handoff, 0x00u);
            if (pt_zero && ap_magic == PPL_MAGIC) {
                agxw_vol_st64(sim->pagetables, 2u * 8u, (sim->shared_l2_pa & PA_MASK) | 0x403u);
                agxw_vol_st64(sim->handoff, 0x08u, PPL_MAGIC);
                /* Firmware sends RTKit v12 HELLO(12, 12) on EP 0. */
                sim_push_i2a(sim, 0u, (UINT64_C(1) << 52) | (UINT64_C(12) << 16) | 12u);
            }
        }
    }
}

static uint64_t ops_read64(void *ctx, uint32_t win, uint32_t off)
{
    struct g15c_sim *sim = (struct g15c_sim *)ctx;
    if (win == AGXW_G17_WINDOW_GFX && sim->i2a_head != sim->i2a_tail) {
        if (off == REG_ASC_I2A_RECV0)
            return sim->i2a[sim->i2a_head].lo;
        if (off == REG_ASC_I2A_RECV1) {
            uint64_t hi = sim->i2a[sim->i2a_head].hi;
            sim->i2a_head = (sim->i2a_head + 1u) % MAX_MBOX_QUEUE;
            return hi;
        }
    }
    return 0u;
}

static void ops_write64(void *ctx, uint32_t win, uint32_t off, uint64_t val)
{
    struct g15c_sim *sim = (struct g15c_sim *)ctx;
    if (win == AGXW_G17_WINDOW_GFX) {
        if (off == REG_ASC_A2I_SEND0) {
            sim->a2i_lo = val;
            sim->a2i_have_lo = 1;
        } else if (off == REG_ASC_A2I_SEND1 && sim->a2i_have_lo) {
            sim->a2i_have_lo = 0;
            sim_handle_a2i(sim, (uint8_t)(val & 0xffu), sim->a2i_lo);
        }
    }
}

static void ops_barrier(void *ctx)
{
    ((struct g15c_sim *)ctx)->barrier_calls++;
}

static void ops_tlbi_all(void *ctx)
{
    ((struct g15c_sim *)ctx)->tlbi_all_calls++;
}

static void ops_tlbi_asid(void *ctx, uint32_t asid)
{
    (void)asid;
    ((struct g15c_sim *)ctx)->tlbi_asid_calls++;
}

static void ops_clean_poc(void *ctx, const void *ptr, size_t len)
{
    struct g15c_sim *sim = (struct g15c_sim *)ctx;
    (void)ptr;
    sim->clean_poc_calls++;
    sim->clean_poc_bytes += (uint64_t)len;
}

static int32_t uat_alloc_page(void *ctx, uint32_t level, struct agxw_kernel_uat_page *out)
{
    struct g15c_sim *sim = (struct g15c_sim *)ctx;
    uint64_t pa = 0u;
    uint8_t *cpu = sim_alloc_seg(sim, PAGE_SZ, 0, &pa);
    if (level == 1u) sim->uat_root_allocs++;
    if (cpu == NULL)
        return -1;
    sim->uat_table_allocs++;
    out->physical_address = pa;
    out->cpu_cookie = (uint64_t)(uintptr_t)cpu;
    out->platform_cookie = pa;
    return 0;
}

static void uat_free_page(void *ctx, const struct agxw_kernel_uat_page *page)
{
    (void)ctx;
    (void)page;
}

static int32_t uat_read64(void *ctx, const struct agxw_kernel_uat_page *page,
                          uint32_t off, uint64_t *out)
{
    (void)ctx;
    if (page == NULL || page->cpu_cookie == 0u || off > PAGE_SZ - 8u)
        return -1;
    *out = agxw_vol_ld64((const uint8_t *)(uintptr_t)page->cpu_cookie, off);
    return 0;
}

static int32_t uat_write64(void *ctx, const struct agxw_kernel_uat_page *page,
                           uint32_t off, uint64_t val)
{
    struct g15c_sim *sim = (struct g15c_sim *)ctx;
    uint8_t *dst;
    if (page == NULL || page->cpu_cookie == 0u || off > PAGE_SZ - 8u)
        return -1;
    dst = (uint8_t *)(uintptr_t)page->cpu_cookie;
    agxw_vol_st64(dst, off, val);
    ops_clean_poc(sim, dst + off, 8u);
    return 0;
}

static int32_t uat_resolve_page(void *ctx, uint64_t pa, struct agxw_kernel_uat_page *out)
{
    struct g15c_sim *sim = (struct g15c_sim *)ctx;
    uint8_t *cpu = sim_pa_to_cpu(sim, pa, (size_t)PAGE_SZ);
    if (cpu == NULL)
        return -1;
    out->physical_address = pa;
    out->cpu_cookie = (uint64_t)(uintptr_t)cpu;
    out->platform_cookie = pa;
    return 0;
}

static int graph_alloc(void *ctx, uint32_t obj_id, uint32_t pages,
                       struct agxw_g17_buffer *out)
{
    struct g15c_sim *sim = (struct g15c_sim *)ctx;
    uint64_t bytes = (uint64_t)pages * PAGE_SZ;
    uint64_t pa = 0u;
    uint8_t *cpu = sim_alloc_seg(sim, bytes, 0, &pa);
    uint64_t *plist;
    (void)obj_id;
    if (cpu == NULL)
        return -1;
    plist = (uint64_t *)calloc(pages, sizeof(uint64_t));
    if (plist == NULL)
        return -1;
    for (uint32_t i = 0u; i < pages; i++)
        plist[i] = pa + (uint64_t)i * PAGE_SZ;
    out->cpu = cpu;
    out->pages = plist;
    out->cookie = pa;
    out->page_count = pages;
    sim->total_graph_alloc_bytes += bytes;
    sim->total_graph_allocs++;
    return 0;
}

static int graph_release(void *ctx, struct agxw_g17_buffer *buf)
{
    (void)ctx;
    (void)buf;
    return -1; /* retained until reboot */
}

static int graph_sync(void *ctx, const struct agxw_g17_buffer *buf)
{
    struct g15c_sim *sim = (struct g15c_sim *)ctx;
    if (buf != NULL && buf->cpu != NULL)
        ops_clean_poc(sim, buf->cpu, (size_t)buf->page_count * (size_t)PAGE_SZ);
    ops_barrier(sim);
    return 0;
}

static int job_alloc(void *ctx, uint32_t purpose, uint64_t bytes,
                     struct agxw_g17_job_memory *out)
{
    struct g15c_sim *sim = (struct g15c_sim *)ctx;
    uint64_t pa = 0u;
    /* Use anonymous demand-paged mmap for >= 256 KiB pools so the real ~1.37 GiB
     * T6031 reservation runs fast with minimal host RSS while remaining zeroed. */
    int use_mmap = (bytes >= UINT64_C(0x40000));
    uint8_t *cpu = sim_alloc_seg(sim, bytes, use_mmap, &pa);
    (void)purpose;
    if (cpu == NULL)
        return -1;
    out->cpu = cpu;
    out->physical = pa;
    out->bytes = bytes;
    sim->total_job_alloc_bytes += bytes;
    sim->total_job_allocs++;
    return 0;
}
