/* SPDX-License-Identifier: MIT */
/*
 * Compact host E2E verification of submit/g9_submit.{h,c} against real upstream
 * AppleAgxWddm/core G15C (J516c / T6031 / 26B123) boot, UAT, and compute job
 * engines at 1 GHz counter_hz (matching live J516c hardware).
 *
 * Modes (argv[1]):
 *   lifecycle  - fail-closed init gates, real boot, real g9_submit_init (8 MiB
 *                dst + 16 KiB UX helper at 0x10000000000), independent 578-page
 *                TTBAT[ctx] walk, invalid-cmd refusal, 2 simulated dispatches
 *                writing 1280x800x4 dst pixels + retirement fence proof, gpu_off
 *   timeout    - stalled compute -> 1 GHz counter_hz 10 s timeout + fail_stop
 *   fw_halt    - firmware FWDATA_PHASE=1 halt -> fail_stop + fault latch
 *
 * Zero hardware touching. Emits machine-readable JSON to stdout.
 */

#include "../src/g15c_sim.h"
#include "g9_submit.h"
#include "kmd_uapi.h"

#define COUNTER_HZ_1GHZ UINT64_C(1000000000)
#define TICKS_PER_US_1GHZ UINT64_C(1000)
#define FWDATA_PHASE_OFF 0x5190u

static uint8_t *sim_user_va_to_cpu(const struct g15c_sim *sim, uint32_t ctx,
                                   uint64_t va, size_t len, uint64_t *pte_out)
{
    uint64_t pa = 0u, pte = 0u;
    if (ntasi_agx_uat_walk(&ntasi_agx_uat_params_g15plus, sim_phys_read64,
                           (void *)sim, sim->ttbs_pa, ctx, va, &pa, &pte) != NTASI_AGX_UAT_OK)
        return NULL;
    if (pte_out != NULL)
        *pte_out = pte;
    return sim_pa_to_cpu(sim, pa, len);
}

static uint64_t sim_find_cp_reg(const uint8_t *work, uint32_t sel)
{
    uint16_t count = agxw_le_ld16(work, 0x728u);
    const uint8_t *p = work + 0x20u;
    for (uint16_t i = 0u; i < count && i < 64u; i++) {
        uint32_t s = agxw_le_ld32(p + (size_t)i * 12u, 0u);
        if (s == sel)
            return agxw_le_ld64(p + (size_t)i * 12u, 4u);
    }
    return 0u;
}

static int sim_process_channel(struct g15c_sim *sim, uint32_t ch)
{
    uint8_t *st = sim_fw_va_to_cpu(sim, sim->ch_state_va[ch], 0x30u);
    uint8_t *rg = sim_fw_va_to_cpu(sim, sim->ch_ring_va[ch], 0x1800u);
    if (st == NULL || rg == NULL)
        return -1;

    uint32_t wr = agxw_vol_ld32(st, 0x20u);
    uint32_t rd = sim->ch_read[ch];
    while (rd != wr) {
        uint8_t *rec = rg + (size_t)rd * 0x18u;
        uint64_t qinfo_va = agxw_le_ld64(rec, 0x08u);
        uint16_t head = (uint16_t)rec[0x14u] | ((uint16_t)rec[0x15u] << 8);

        uint8_t *qinfo = sim_fw_va_to_cpu(sim, qinfo_va, 0x90u);
        if (qinfo == NULL)
            return -2;
        uint8_t *qstate = sim_fw_va_to_cpu(sim, agxw_le_ld64(qinfo, 0x00u), 0x60u);
        uint8_t *qring = sim_fw_va_to_cpu(sim, agxw_le_ld64(qinfo, 0x08u), 256u * 8u);
        uint8_t *sched = sim_fw_va_to_cpu(sim, agxw_le_ld64(qinfo, 0x78u), 0x40u);
        if (qstate == NULL || qring == NULL || sched == NULL)
            return -3;

        if (sched[0] == 0xffu && sched[1] == 0xffu) {
            sched[0] = 0u;
            sched[1] = 0u;
            sched[2] = 4u;
            sim->sched_ctx_registered = 1;
            agxw_vol_st32(qstate, 0x30u, head);
            agxw_vol_st32(qstate, 0x00u, head);
        } else if (ch == AGXW_G15_CHANNEL_COMPUTE) {
            uint32_t qrd = agxw_vol_ld32(qstate, 0x30u);
            while (qrd != (uint32_t)head) {
                uint64_t item_va = agxw_le_ld64(qring, (size_t)qrd * 8u);
                uint8_t *work = sim_fw_va_to_cpu(sim, item_va, 0xc00u);
                if (work == NULL || agxw_le_ld32(work, 0x00u) != 3u)
                    return -4;

                uint32_t ctx = agxw_le_ld32(work, 0x0cu);
                uint64_t cs_base = sim_find_cp_reg(work, 0x1a420u);
                uint64_t cs_end_m4 = agxw_le_ld64(work, 0x7a0u);
                uint64_t ust_va = agxw_le_ld64(work, 0x800u);
                uint64_t fst_va = agxw_le_ld64(work, 0x808u);
                uint32_t target = agxw_le_ld32(work, 0x810u);
                uint64_t its0_va = agxw_le_ld64(work, 0x834u);
                uint64_t its1_va = agxw_le_ld64(work, 0x83cu);
                uint64_t uma_va = agxw_le_ld64(work, 0x86au);

                /* Walk user UAT TTBAT[ctx] for all 5 mapped regions like real CDM/USC. */
                uint64_t pte_arena = 0u, pte_usc = 0u, pte_helper = 0u;
                uint64_t pte_pkt = 0u, pte_dst0 = 0u, pte_dst_pix = 0u, pte_dst_end = 0u;
                uint8_t *cdm0 = sim_user_va_to_cpu(sim, ctx, cs_base, 4u, &pte_arena);
                uint8_t *cdm1 = sim_user_va_to_cpu(sim, ctx, cs_end_m4, 4u, NULL);
                uint8_t *usc0 = sim_user_va_to_cpu(sim, ctx, G9_USC_VA, 4u, &pte_usc);
                uint8_t *hlp0 = sim_user_va_to_cpu(sim, ctx, G9_USC_HELPER_VA, 4u, &pte_helper);
                uint8_t *pkt0 = sim_user_va_to_cpu(sim, ctx, G9_PACKET_VA, 4u, &pte_pkt);
                uint8_t *dst0 = sim_user_va_to_cpu(sim, ctx, G9_DST_VA, 4u, &pte_dst0);
                uint8_t *dst_pix = sim_user_va_to_cpu(sim, ctx, G9_DST_VA + 1280u * 800u * 4u - 4u,
                                                      4u, &pte_dst_pix);
                uint8_t *dst_end = sim_user_va_to_cpu(sim, ctx, G9_DST_VA + G9_DST_SIZE - 4u,
                                                      4u, &pte_dst_end);
                if (cdm0 == NULL || cdm1 == NULL || usc0 == NULL || hlp0 == NULL ||
                    pkt0 == NULL || dst0 == NULL || dst_pix == NULL || dst_end == NULL)
                    return -5;
                if ((ntasi_agx_uat_perm_gpu(pte_dst0) & NTASI_AGX_UAT_PERM_W) == 0u ||
                    (ntasi_agx_uat_perm_gpu(pte_dst_pix) & NTASI_AGX_UAT_PERM_W) == 0u ||
                    (ntasi_agx_uat_perm_gpu(pte_dst_end) & NTASI_AGX_UAT_PERM_W) == 0u ||
                    (ntasi_agx_uat_perm_gpu(pte_usc) & NTASI_AGX_UAT_PERM_R) == 0u ||
                    (ntasi_agx_uat_perm_gpu(pte_helper) & NTASI_AGX_UAT_PERM_R) == 0u ||
                    ((pte_helper >> 54) & 1u) != 0u)
                    return -6;

                sim->compute_completions++;
                sim->last_cs_base_seen = cs_base;
                sim->last_cs_end_m4_seen = cs_end_m4;
                uint32_t pixel = agxw_le_ld32(cdm0, 0u) ^ agxw_le_ld32(cdm1, 0u) ^
                                 agxw_le_ld32(usc0, 0u) ^ agxw_le_ld32(hlp0, 0u) ^
                                 agxw_le_ld32(pkt0, 0u) ^ sim->compute_completions;
                agxw_vol_st32(dst0, 0u, pixel);
                agxw_vol_st32(dst_pix, 0u, pixel);
                agxw_vol_st32(dst_end, 0u, pixel);
                sim->last_pixel_written = pixel;

                uint8_t *ust = sim_fw_va_to_cpu(sim, ust_va, 4u);
                uint8_t *fst = sim_fw_va_to_cpu(sim, fst_va, 4u);
                uint8_t *its0 = sim_fw_va_to_cpu(sim, its0_va, 8u);
                uint8_t *its1 = sim_fw_va_to_cpu(sim, its1_va, 8u);
                uint8_t *uma = sim_fw_va_to_cpu(sim, uma_va, 0xa0u);
                if (ust == NULL || fst == NULL || its0 == NULL || its1 == NULL || uma == NULL)
                    return -7;
                uint64_t ts_base = UINT64_C(10000) * (uint64_t)sim->compute_completions;
                agxw_vol_st64(its0, 0u, ts_base);
                agxw_vol_st64(its1, 0u, ts_base + 777u);
                uint8_t *sub_ptr = sim_fw_va_to_cpu(sim, agxw_le_ld64(uma, 0x4cu), 8u);
                if (sub_ptr == NULL)
                    return -8;
                agxw_vol_st64(uma, 0x54u, agxw_vol_ld64(sub_ptr, 0u));
                agxw_vol_st32(ust, 0u, target);
                agxw_vol_st32(fst, 0u, target);
                qrd = (qrd + 1u) % 256u;
            }
            agxw_vol_st32(qstate, 0x30u, head);
            agxw_vol_st32(qstate, 0x00u, head);
        }
        rd = (rd + 1u) % 256u;
    }
    sim->ch_read[ch] = rd;
    agxw_vol_st32(st, 0x00u, rd);
    agxw_vol_st32(st, 0x10u, rd);
    return 0;
}

static void sim_doorbell(struct g15c_sim *sim, uint32_t ch)
{
    if (ch == AGXW_G15_CHANNEL_TA && !sim->sched_ctx_registered) {
        (void)sim_process_channel(sim, ch);
    } else if (ch == AGXW_G15_CHANNEL_COMPUTE) {
        if (sim->fault_mode == SIM_MODE_FW_HALT) {
            uint8_t *ph = sim_fw_va_to_cpu(sim, sim->fwdata_va + FWDATA_PHASE_OFF, 4u);
            if (ph != NULL)
                agxw_vol_st32(ph, 0u, 1u); /* FirmwareData phase = 1 (halted) */
        } else if (sim->fault_mode == SIM_MODE_TIMEOUT) {
            /* Deliberately never complete compute channel. */
        } else {
            /* Defer completion by 2 polls to exercise real bounded polling. */
            sim->compute_pending = 1;
            sim->compute_delay_polls = 2u;
        }
    }
}

static void ops_sleep_us(void *ctx, uint32_t us)
{
    struct g15c_sim *sim = (struct g15c_sim *)ctx;
    if (sim->fault_mode == SIM_MODE_TIMEOUT && sim->sched_ctx_registered) {
        /* Advance 50 ms per poll at 1 GHz so 10 s counter_hz budget fires in ~200 polls. */
        sim->counter_ticks += UINT64_C(50000) * TICKS_PER_US_1GHZ;
    } else {
        sim->counter_ticks += (uint64_t)us * TICKS_PER_US_1GHZ;
    }
    if (sim->compute_pending) {
        if (sim->compute_delay_polls > 0u)
            sim->compute_delay_polls--;
        if (sim->compute_delay_polls == 0u) {
            sim->compute_pending = 0;
            (void)sim_process_channel(sim, AGXW_G15_CHANNEL_COMPUTE);
        }
    }
}

static void ops_stall_us(void *ctx, uint32_t us)
{
    ((struct g15c_sim *)ctx)->counter_ticks += (uint64_t)us * TICKS_PER_US_1GHZ;
}

static uint64_t ops_counter(void *ctx)
{
    struct g15c_sim *sim = (struct g15c_sim *)ctx;
    sim->counter_ticks += TICKS_PER_US_1GHZ;
    return sim->counter_ticks;
}

static int job_read_physical(void *ctx, uint64_t physical, void *out, uint32_t bytes)
{
    struct g15c_sim *sim = (struct g15c_sim *)ctx;
    if (out == NULL || bytes == 0u || bytes > 48u)
        return -1;
    if ((physical & (PAGE_SZ - 1u)) + bytes > PAGE_SZ)
        return -1;
    uint8_t *src = sim_pa_to_cpu(sim, physical, bytes);
    if (src == NULL)
        return -1;
    memcpy(out, src, bytes);
    sim->read_physical_calls++;
    return 0;
}

static int boot_g15c(struct g15c_sim *sim, struct agxw_g17_boot *boot)
{
    struct g9_agx_j516c_resources res;
    struct agxw_g17_boot_ops bops;
    struct agxw_kernel_uat_ops uops;
    struct agxw_g17_ops gops;
    struct agxw_kernel_uat_page lower_root;
    struct agxw_g17_boot_config cfg;

    sim->next_pa = UINT64_C(0x10010000000);
    sim->handoff = sim_alloc_seg(sim, PAGE_SZ, 0, &sim->handoff_pa);
    sim->ttbs = sim_alloc_seg(sim, PAGE_SZ, 0, &sim->ttbs_pa);
    sim->pagetables = sim_alloc_seg(sim, AGXW_G15C_PAGETABLES_MIN, 0, &sim->pagetables_pa);
    sim->shared_l2 = sim_alloc_seg(sim, AGXW_G15C_SHARED_L2_MIN, 0, &sim->shared_l2_pa);
    uint8_t *text_cpu = sim_alloc_seg(sim, AGXW_G15C_TEXT_SIZE, 0, &sim->text_pa);
    (void)sim_alloc_seg(sim, AGXW_G15C_DATA_SIZE, 1, &sim->data_pa);
    uint8_t *sro_cpu = sim_alloc_seg(sim, AGXW_G15C_SHARED_RO_SIZE, 0, &sim->shared_ro_pa);
    uint64_t lr_pa = 0u;
    uint8_t *lr_cpu = sim_alloc_seg(sim, PAGE_SZ, 0, &lr_pa);
    if (!sim->handoff || !sim->ttbs || !sim->pagetables || !sim->shared_l2 ||
        !text_cpu || !sro_cpu || !lr_cpu)
        return -1;

    memset(&res, 0, sizeof(res));
    res.chip_id = G9_AGX_J516C_CHIP_ID;
    res.board_id = G9_AGX_J516C_BOARD_ID;
    res.sgx_mmio.base = AGXW_G15C_SGX_BASE;
    res.sgx_mmio.size = AGXW_G15C_SGX_SIZE;
    res.asc_mmio.base = AGXW_G15C_ASC_BASE;
    res.asc_mmio.size = AGXW_G15C_ASC_SIZE;
    res.handoff = (struct agxw_g17_memory_region){sim->handoff_pa, PAGE_SZ, sim->handoff};
    res.ttbs = (struct agxw_g17_memory_region){sim->ttbs_pa, PAGE_SZ, sim->ttbs};
    res.pagetables = (struct agxw_g17_memory_region){sim->pagetables_pa, AGXW_G15C_PAGETABLES_MIN, sim->pagetables};
    res.shared_l2 = (struct agxw_g17_memory_region){sim->shared_l2_pa, AGXW_G15C_SHARED_L2_MIN, sim->shared_l2};
    res.gfx_text = (struct agxw_g17_memory_region){sim->text_pa, AGXW_G15C_TEXT_SIZE, text_cpu};
    res.gfx_data = (struct agxw_g17_memory_region){sim->data_pa, AGXW_G15C_DATA_SIZE, NULL};
    res.gfx_shared_ro = (struct agxw_g17_memory_region){sim->shared_ro_pa, AGXW_G15C_SHARED_RO_SIZE, sro_cpu};

    memset(&bops, 0, sizeof(bops));
    bops.context = sim;
    bops.read32 = ops_read32;
    bops.write32 = ops_write32;
    bops.read64 = ops_read64;
    bops.write64 = ops_write64;
    bops.sleep_us = ops_sleep_us;
    bops.stall_us = ops_stall_us;
    bops.counter = ops_counter;
    bops.barrier = ops_barrier;
    bops.tlbi_all = ops_tlbi_all;
    bops.tlbi_asid = ops_tlbi_asid;
    bops.clean_poc = ops_clean_poc;

    memset(&uops, 0, sizeof(uops));
    uops.context = sim;
    uops.allocate_page = uat_alloc_page;
    uops.free_page = uat_free_page;
    uops.read64 = uat_read64;
    uops.write64 = uat_write64;
    uops.sync_tlbi = ops_tlbi_all;
    uops.resolve_page = uat_resolve_page;

    memset(&gops, 0, sizeof(gops));
    gops.context = sim;
    gops.allocate = graph_alloc;
    gops.release = graph_release;
    gops.sync = graph_sync;

    lower_root.physical_address = lr_pa;
    lower_root.cpu_cookie = (uint64_t)(uintptr_t)lr_cpu;
    lower_root.platform_cookie = lr_pa;

    if (g9_agx_j516c_init_boot_config(&res, NULL, NULL, &bops, &lower_root,
                                      &uops, &gops, COUNTER_HZ_1GHZ, &cfg) != G9_AGX_OK)
        return -2;
    memset(boot, 0, sizeof(*boot));
    return agxw_g15_boot_run(boot, &bops, &cfg);
}

static int verify_user_page(const struct g15c_sim *sim, uint32_t ctx,
                            uint64_t va, uint64_t expected_pa, int expect_write)
{
    uint64_t pa = 0u, pte = 0u;
    if (ntasi_agx_uat_walk(&ntasi_agx_uat_params_g15plus, sim_phys_read64,
                           (void *)sim, sim->ttbs_pa, ctx, va, &pa, &pte) != NTASI_AGX_UAT_OK)
        return -1;
    if (pa != expected_pa)
        return -2;
    uint8_t perm = ntasi_agx_uat_perm_gpu(pte);
    if ((perm & NTASI_AGX_UAT_PERM_R) == 0u)
        return -3;
    if (expect_write) {
        if ((perm & NTASI_AGX_UAT_PERM_W) == 0u)
            return -4;
    } else {
        if ((perm & NTASI_AGX_UAT_PERM_W) != 0u || ((pte >> 54) & 1u) != 0u)
            return -5;
    }
    return 0;
}

static int verify_unmapped(const struct g15c_sim *sim, uint32_t ctx, uint64_t va)
{
    uint64_t pa = 0u, pte = 0u;
    int st = ntasi_agx_uat_walk(&ntasi_agx_uat_params_g15plus, sim_phys_read64,
                                (void *)sim, sim->ttbs_pa, ctx, va, &pa, &pte);
    return st == NTASI_AGX_UAT_ERR_UNMAPPED ? 0 : -1;
}

int main(int argc, char **argv)
{
    enum sim_fault_mode mode = SIM_MODE_LIFECYCLE;
    const char *mode_name = "lifecycle";

    if (argc >= 2) {
        mode_name = argv[1];
        if (strcmp(mode_name, "timeout") == 0)
            mode = SIM_MODE_TIMEOUT;
        else if (strcmp(mode_name, "fw_halt") == 0)
            mode = SIM_MODE_FW_HALT;
        else if (strcmp(mode_name, "lifecycle") != 0)
            return fail_msg("unknown mode (expected lifecycle|timeout|fw_halt)");
    }

    struct g15c_sim *sim = (struct g15c_sim *)calloc(1u, sizeof(*sim));
    struct agxw_g17_boot *boot = (struct agxw_g17_boot *)calloc(1u, sizeof(*boot));
    if (sim == NULL || boot == NULL)
        return fail_msg("oom");
    sim->fault_mode = mode;

    /* Fail-closed pre-boot checks. */
    struct agxw_g17_job_ops jops;
    memset(&jops, 0, sizeof(jops));
    jops.context = sim;
    jops.allocate = job_alloc;
    jops.read_physical = job_read_physical;
    if (g9_submit_init(NULL, &jops, 0x10000u, 0x20000u, 0x30000u, 0x40000u) != G9_SUBMIT_ERR_STATE)
        return fail_msg("expected ERR_STATE on NULL boot");
    if (g9_submit_init(boot, &jops, 0x10000u, 0x20000u, 0x30000u, 0x40000u) != G9_SUBMIT_ERR_STATE)
        return fail_msg("expected ERR_STATE on unbooted boot");

    if (boot_g15c(sim, boot) != 0)
        return fail_msg("agxw_g15_boot_run failed");
    if (boot->trace.total_cores != 40u || boot->ticks_per_us != 1000u)
        return fail_msg("unexpected boot core count or 1 GHz ticks_per_us");

    /* Allocate the 4 physically contiguous renderer buffers (dst = exact 8 MiB). */
    uint64_t arena_pa = 0u, usc_pa = 0u, packet_pa = 0u, dst_pa = 0u;
    uint8_t *arena = sim_alloc_seg(sim, G9_ARENA_SIZE, 0, &arena_pa);
    uint8_t *usc = sim_alloc_seg(sim, G9_USC_SIZE, 0, &usc_pa);
    uint8_t *packet = sim_alloc_seg(sim, G9_PACKET_SIZE, 0, &packet_pa);
    uint8_t *dst = sim_alloc_seg(sim, G9_DST_SIZE, 0, &dst_pa);
    if (!arena || !usc || !packet || !dst)
        return fail_msg("renderer buffer allocation failed");

    /* Fail-closed argument validation checks (zero state mutation). */
    struct agxw_g17_job_ops bad_ops = jops;
    bad_ops.read_physical = NULL;
    if (g9_submit_init(boot, &bad_ops, arena_pa, usc_pa, packet_pa, dst_pa) != G9_SUBMIT_ERR_ARGUMENT)
        return fail_msg("expected ERR_ARGUMENT when read_physical is NULL");
    if (g9_submit_init(boot, &jops, arena_pa + 4u, usc_pa, packet_pa, dst_pa) != G9_SUBMIT_ERR_ARGUMENT)
        return fail_msg("expected ERR_ARGUMENT on misaligned arena_pa");
    if (g9_submit_init(boot, &jops, arena_pa, arena_pa, packet_pa, dst_pa) != G9_SUBMIT_ERR_ARGUMENT)
        return fail_msg("expected ERR_ARGUMENT on overlapping arena/usc");
    if (g9_submit_init(boot, &jops, sim->handoff_pa, usc_pa, packet_pa, dst_pa) != G9_SUBMIT_ERR_ARGUMENT)
        return fail_msg("expected ERR_ARGUMENT on carveout overlap");

    /* Real g9_submit_init(). */
    if (g9_submit_init(boot, &jops, arena_pa, usc_pa, packet_pa, dst_pa) != G9_SUBMIT_OK)
        return fail_msg("g9_submit_init failed");

    struct g9_submit_status st;
    g9_submit_get_status(&st);
    if (!st.initialized || st.faulted || st.context != 5u)
        return fail_msg("unexpected status after g9_submit_init");
    if (sim->uat_root_allocs < 2u || sim->read_physical_calls < 7u)
        return fail_msg("expected uat_ops root allocs and read_physical probes");

    /* Independently walk live TTBAT[ctx] across all 578 mapped pages + guards. */
    uint32_t verified_pages = 0u;
    for (uint32_t p = 0u; p < G9_ARENA_SIZE / PAGE_SZ; p++, verified_pages++)
        if (verify_user_page(sim, st.context, G9_ARENA_VA + p * PAGE_SZ, arena_pa + p * PAGE_SZ, 1) != 0)
            return fail_msg("arena UAT walk mismatch");
    for (uint32_t p = 0u; p < G9_USC_SIZE / PAGE_SZ; p++, verified_pages++)
        if (verify_user_page(sim, st.context, G9_USC_VA + p * PAGE_SZ, usc_pa + p * PAGE_SZ, 0) != 0)
            return fail_msg("usc UAT walk mismatch");
    if (verify_user_page(sim, st.context, G9_USC_HELPER_VA, usc_pa + G9_USC_HELPER_PA_OFFSET, 0) != 0)
        return fail_msg("usc helper (0x10000000000 -> usc_pa+0x3c000 UX) UAT walk mismatch");
    verified_pages++;
    for (uint32_t p = 0u; p < G9_PACKET_SIZE / PAGE_SZ; p++, verified_pages++)
        if (verify_user_page(sim, st.context, G9_PACKET_VA + p * PAGE_SZ, packet_pa + p * PAGE_SZ, 0) != 0)
            return fail_msg("packet UAT walk mismatch");
    for (uint32_t p = 0u; p < G9_DST_SIZE / PAGE_SZ; p++, verified_pages++)
        if (verify_user_page(sim, st.context, G9_DST_VA + p * PAGE_SZ, dst_pa + p * PAGE_SZ, 1) != 0)
            return fail_msg("dst 8 MiB UAT walk mismatch");

    if (verify_unmapped(sim, st.context, G9_USC_HELPER_VA + PAGE_SZ) != 0 ||
        verify_unmapped(sim, st.context, G9_PACKET_VA + G9_PACKET_SIZE) != 0 ||
        verify_unmapped(sim, st.context, G9_DST_VA + G9_DST_SIZE) != 0)
        return fail_msg("guard page unexpectedly mapped");

    /* Populate arena CDM stream, usc shader, usc helper tail page, packet, and poison dst. */
    agxw_le_st32(arena, 0u, UINT32_C(0x11223344));
    agxw_le_st32(arena, 44u, UINT32_C(0x55667788));
    agxw_le_st32(usc, 0u, UINT32_C(0x99aabbcc));
    agxw_le_st32(usc, (size_t)G9_USC_HELPER_PA_OFFSET, UINT32_C(0xddeeff01));
    agxw_le_st32(packet, 0u, UINT32_C(0x13572468));
    agxw_le_st32(dst, 0u, UINT32_C(0xdeadbeef));
    agxw_le_st32(dst, 1280u * 800u * 4u - 4u, UINT32_C(0xdeadbeef));
    agxw_le_st32(dst, (size_t)G9_DST_SIZE - 4u, UINT32_C(0xdeadbeef));

    /* Refusal of invalid command must NOT fault the session. */
    struct ntasi_kmd_uapi_cmd_compute bad_cmd;
    memset(&bad_cmd, 0, sizeof(bad_cmd));
    bad_cmd.cdm_ctrl_stream_base = G9_DST_VA + G9_DST_SIZE;
    bad_cmd.cdm_ctrl_stream_end = G9_DST_VA + G9_DST_SIZE + 48u;
    if (g9_submit_compute(&bad_cmd, (uint32_t)sizeof(bad_cmd), 99u) != G9_SUBMIT_ERR_INVALID_CMD)
        return fail_msg("expected ERR_INVALID_CMD on unmapped CDM stream");
    g9_submit_get_status(&st);
    if (st.faulted != 0u)
        return fail_msg("invalid command refusal unexpectedly faulted session");

    /* Build real compute command referencing [G9_ARENA_VA, G9_ARENA_VA + 48). */
    struct ntasi_kmd_uapi_cmd_compute cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdm_ctrl_stream_base = G9_ARENA_VA;
    cmd.cdm_ctrl_stream_end = G9_ARENA_VA + 48u;

    if (mode == SIM_MODE_TIMEOUT) {
        int rc = g9_submit_compute(&cmd, (uint32_t)sizeof(cmd), 0x101u);
        if (rc != G9_SUBMIT_ERR_TIMEOUT)
            return fail_msg("expected G9_SUBMIT_ERR_TIMEOUT");
        g9_submit_get_status(&st);
        if (!st.faulted || !boot->faulted || st.last_elapsed_us < G9_SUBMIT_TIMEOUT_US)
            return fail_msg("timeout did not fail-stop cleanly at 10 s 1 GHz budget");
        if (g9_submit_compute(&cmd, (uint32_t)sizeof(cmd), 0x102u) != G9_SUBMIT_ERR_STATE)
            return fail_msg("faulted session accepted subsequent submit");
        printf("{\"mode\":\"timeout\",\"rc\":%d,\"faulted\":%u,\"polls\":%u,"
               "\"elapsed_us\":%llu,\"verified_pages\":%u}\n",
               rc, st.faulted, st.last_polls, (unsigned long long)st.last_elapsed_us,
               verified_pages);
        return 0;
    }

    if (mode == SIM_MODE_FW_HALT) {
        int rc = g9_submit_compute(&cmd, (uint32_t)sizeof(cmd), 0x201u);
        if (rc != G9_SUBMIT_ERR_FAULT)
            return fail_msg("expected G9_SUBMIT_ERR_FAULT on firmware halt");
        g9_submit_get_status(&st);
        if (!st.faulted || !boot->faulted)
            return fail_msg("firmware halt did not fail-stop cleanly");
        if (g9_submit_compute(&cmd, (uint32_t)sizeof(cmd), 0x202u) != G9_SUBMIT_ERR_STATE)
            return fail_msg("faulted session accepted subsequent submit");
        printf("{\"mode\":\"fw_halt\",\"rc\":%d,\"faulted\":%u,\"polls\":%u,"
               "\"verified_pages\":%u}\n",
               rc, st.faulted, st.last_polls, verified_pages);
        return 0;
    }

    /* Lifecycle mode: execute 2 simulated dispatches and verify retirement + 8 MiB dst. */
    const uint32_t tags[2] = {UINT32_C(0x12345678), UINT32_C(0xffffffff)};
    for (uint32_t k = 0u; k < 2u; k++) {
        uint64_t poc_before = sim->clean_poc_calls;
        uint64_t rphys_before = sim->read_physical_calls;
        int rc = g9_submit_compute(&cmd, (uint32_t)sizeof(cmd), tags[k]);
        if (rc != G9_SUBMIT_OK)
            return fail_msg("g9_submit_compute failed");
        g9_submit_get_status(&st);
        uint32_t expected_pix = UINT32_C(0x11223344) ^ UINT32_C(0x55667788) ^
                                UINT32_C(0x99aabbcc) ^ UINT32_C(0xddeeff01) ^
                                UINT32_C(0x13572468) ^ (k + 1u);
        if (st.last_tag != tags[k] || st.last_generation != k + 1u ||
            st.retirements != k + 1u || st.last_polls < 2u ||
            st.last_ts_end <= st.last_ts_start)
            return fail_msg("compute retirement metadata mismatch");
        if (sim->clean_poc_calls < poc_before + 4u ||
            sim->read_physical_calls < rphys_before + 2u)
            return fail_msg("expected clean_poc and read_physical calls per submit");
        if (agxw_le_ld32(dst, 0u) != expected_pix ||
            agxw_le_ld32(dst, 1280u * 800u * 4u - 4u) != expected_pix ||
            agxw_le_ld32(dst, (size_t)G9_DST_SIZE - 4u) != expected_pix)
            return fail_msg("8 MiB dst pixel output mismatch");
    }

    struct agxw_g17_gpu_off_result off_res;
    if (agxw_g15_boot_gpu_off(boot, &off_res) != 0 || !boot->powered_off)
        return fail_msg("agxw_g15_boot_gpu_off failed");

    printf("{\"mode\":\"lifecycle\",\"context\":%u,\"verified_pages\":%u,"
           "\"dst_bytes\":%llu,\"usc_helper_va\":\"0x%llx\","
           "\"submits\":%u,\"retirements\":%u,\"last_tag\":\"0x%x\","
           "\"last_polls\":%u,\"ts_start\":%llu,\"ts_end\":%llu,"
           "\"clean_poc_calls\":%llu,\"read_physical_calls\":%llu,"
           "\"uat_root_allocs\":%u,\"job_alloc_bytes\":%llu,"
           "\"gpu_off\":true}\n",
           st.context, verified_pages, (unsigned long long)G9_DST_SIZE,
           (unsigned long long)G9_USC_HELPER_VA,
           st.submits, st.retirements, st.last_tag, st.last_polls,
           (unsigned long long)st.last_ts_start, (unsigned long long)st.last_ts_end,
           (unsigned long long)sim->clean_poc_calls,
           (unsigned long long)sim->read_physical_calls,
           sim->uat_root_allocs, (unsigned long long)sim->total_job_alloc_bytes);
    return 0;
}
