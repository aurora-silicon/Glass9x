/* SPDX-License-Identifier: MIT */
/*
 * End-to-End behavioral verification of the upstream AppleAgxWddm/core G15C
 * (J516c / T6031 / 26B123) polled boot + UAT + job_open + job_submit +
 * job_service + gpu_off lifecycle through our freestanding bridge
 * (g9_agx_g15c_compat.c) and J516c contract (g9_agx_j516c_contract.c).
 *
 * Uses a deterministic, zero-hardware in-memory T6031 G15C 26B123 hardware /
 * firmware responder that walks the real UAT page tables via
 * ntasi_agx_uat_walk_root() and parses the actual firmware ABI records.
 *
 * Zero hardware touching. Emits a machine-readable JSON report to stdout.
 */

#include "g15c_sim.h"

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
        uint32_t kind = agxw_le_ld32(rec, 0x10u);
        uint16_t head = (uint16_t)rec[0x14u] | ((uint16_t)rec[0x15u] << 8);
        (void)kind;

        uint8_t *qinfo = sim_fw_va_to_cpu(sim, qinfo_va, 0x90u);
        if (qinfo == NULL)
            return -2;
        uint64_t qstate_va = agxw_le_ld64(qinfo, 0x00u);
        uint64_t qring_va = agxw_le_ld64(qinfo, 0x08u);
        uint64_t sched_va = agxw_le_ld64(qinfo, 0x78u);
        uint8_t *qstate = sim_fw_va_to_cpu(sim, qstate_va, 0x60u);
        uint8_t *qring = sim_fw_va_to_cpu(sim, qring_va, 256u * 8u);
        uint8_t *sched = sim_fw_va_to_cpu(sim, sched_va, 0x40u);
        if (qstate == NULL || qring == NULL || sched == NULL)
            return -3;

        /* Context registration barrier on TA channel before work submission. */
        if (sched[0] == 0xffu && sched[1] == 0xffu) {
            sched[0] = 0u;
            sched[1] = 0u;
            sched[2] = 4u;
            sim->sched_ctx_registered = 1;
            agxw_vol_st32(qstate, 0x30u, head);
            agxw_vol_st32(qstate, 0x00u, head);
        } else {
            uint32_t qrd = agxw_vol_ld32(qstate, 0x30u);
            while (qrd != (uint32_t)head) {
                uint64_t item_va = agxw_le_ld64(qring, (size_t)qrd * 8u);
                uint8_t *work = sim_fw_va_to_cpu(sim, item_va, 0x1000u);
                if (work != NULL) {
                    uint32_t wtype = agxw_le_ld32(work, 0x00u);
                    if (ch == AGXW_G15_CHANNEL_TA && wtype == 0u) {
                        uint64_t ust_va = agxw_le_ld64(work, 0x878u);
                        uint64_t fst_va = agxw_le_ld64(work, 0x880u);
                        uint32_t target = agxw_le_ld32(work, 0x888u);
                        uint64_t its0_va = agxw_le_ld64(work, 0x8c8u);
                        uint64_t its1_va = agxw_le_ld64(work, 0x8d0u);
                        uint8_t *ust = sim_fw_va_to_cpu(sim, ust_va, 4u);
                        uint8_t *fst = sim_fw_va_to_cpu(sim, fst_va, 4u);
                        uint8_t *its0 = sim_fw_va_to_cpu(sim, its0_va, 8u);
                        uint8_t *its1 = sim_fw_va_to_cpu(sim, its1_va, 8u);
                        if (ust != NULL) agxw_vol_st32(ust, 0u, target);
                        if (fst != NULL) agxw_vol_st32(fst, 0u, target);
                        if (its0 != NULL) agxw_vol_st64(its0, 0u, 1000u);
                        if (its1 != NULL) agxw_vol_st64(its1, 0u, 2000u);
                    } else if (ch == AGXW_G15_CHANNEL_FS && wtype == 1u) {
                        uint64_t ust_va = agxw_le_ld64(work, 0xbc0u);
                        uint64_t fst_va = agxw_le_ld64(work, 0xbc8u);
                        uint32_t target = agxw_le_ld32(work, 0xbd0u);
                        uint64_t its0_va = agxw_le_ld64(work, 0xc10u);
                        uint64_t its1_va = agxw_le_ld64(work, 0xc18u);
                        uint64_t uma_va = agxw_le_ld64(work, 0xc46u);
                        uint8_t *ust = sim_fw_va_to_cpu(sim, ust_va, 4u);
                        uint8_t *fst = sim_fw_va_to_cpu(sim, fst_va, 4u);
                        uint8_t *its0 = sim_fw_va_to_cpu(sim, its0_va, 8u);
                        uint8_t *its1 = sim_fw_va_to_cpu(sim, its1_va, 8u);
                        uint8_t *uma = sim_fw_va_to_cpu(sim, uma_va, 0xa0u);
                        if (ust != NULL) agxw_vol_st32(ust, 0u, target);
                        if (fst != NULL) agxw_vol_st32(fst, 0u, target);
                        if (its0 != NULL) agxw_vol_st64(its0, 0u, 3000u);
                        if (its1 != NULL) agxw_vol_st64(its1, 0u, 4500u);
                        if (uma != NULL) {
                            uint64_t sub_ptr_va = agxw_le_ld64(uma, 0x4cu);
                            uint8_t *sub_ptr = sim_fw_va_to_cpu(sim, sub_ptr_va, 8u);
                            if (sub_ptr != NULL) {
                                uint64_t sub_val = agxw_vol_ld64(sub_ptr, 0u);
                                agxw_vol_st64(uma, 0x54u, sub_val);
                            }
                        }
                        sim->render_completions++;
                    }
                }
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
    if (sim->defer_work_completion && sim->sched_ctx_registered)
        sim->pending_work_mask |= (1u << ch);
    else
        (void)sim_process_channel(sim, ch);
}

static void ops_sleep_us(void *ctx, uint32_t us)
{
    struct g15c_sim *sim = (struct g15c_sim *)ctx;
    sim->counter_ticks += (uint64_t)us * 24u;
}

static void ops_stall_us(void *ctx, uint32_t us)
{
    struct g15c_sim *sim = (struct g15c_sim *)ctx;
    sim->counter_ticks += (uint64_t)us * 24u;
}

static uint64_t ops_counter(void *ctx)
{
    struct g15c_sim *sim = (struct g15c_sim *)ctx;
    sim->counter_ticks += 24u;
    return sim->counter_ticks;
}

static void ops_power_state(void *ctx, uint32_t on)
{
    struct g15c_sim *sim = (struct g15c_sim *)ctx;
    if (on)
        sim->power_hook_on++;
    else
        sim->power_hook_off++;
}

static int ram_overlap_none(void *ctx, uint64_t base, uint64_t size)
{
    (void)ctx;
    (void)base;
    (void)size;
    return 0;
}

static int ram_overlap_hit(void *ctx, uint64_t base, uint64_t size)
{
    (void)ctx;
    (void)base;
    (void)size;
    return 1;
}

int main(void)
{
    struct g15c_sim *sim = (struct g15c_sim *)calloc(1u, sizeof(*sim));
    struct agxw_g17_boot *boot = (struct agxw_g17_boot *)calloc(1u, sizeof(*boot));
    struct agxw_g17_job *job = (struct agxw_g17_job *)calloc(1u, sizeof(*job));
    struct agxw_kernel_uat_mapper *user_vm =
        (struct agxw_kernel_uat_mapper *)calloc(1u, sizeof(*user_vm));
    struct ntasi_agx_uat_path_snapshot *journal =
        (struct ntasi_agx_uat_path_snapshot *)calloc(16u, sizeof(*journal));
    if (!sim || !boot || !job || !user_vm || !journal)
        return fail_msg("host allocation failed");

    sim->next_pa = G9_AGX_J516C_DRAM_BASE + UINT64_C(0x10000000);

    /* Allocate J516c iBoot carveouts. */
    sim->handoff = sim_alloc_seg(sim, PAGE_SZ, 0, &sim->handoff_pa);
    sim->ttbs = sim_alloc_seg(sim, PAGE_SZ, 0, &sim->ttbs_pa);
    sim->pagetables = sim_alloc_seg(sim, AGXW_G15C_PAGETABLES_MIN, 0, &sim->pagetables_pa);
    sim->shared_l2 = sim_alloc_seg(sim, PAGE_SZ, 0, &sim->shared_l2_pa);
    uint8_t *fw_text = sim_alloc_seg(sim, AGXW_G15C_TEXT_SIZE, 0, &sim->text_pa);
    sim->data_pa = sim->next_pa;
    sim->next_pa += AGXW_G15C_DATA_SIZE + PAGE_SZ;
    sim->shared_ro_pa = sim->next_pa;
    sim->next_pa += AGXW_G15C_SHARED_RO_SIZE + PAGE_SZ;

    struct g9_agx_j516c_resources res;
    memset(&res, 0, sizeof(res));
    res.chip_id = G9_AGX_J516C_CHIP_ID;
    res.board_id = G9_AGX_J516C_BOARD_ID;
    res.sgx_mmio.base = AGXW_G15C_SGX_BASE;
    res.sgx_mmio.size = AGXW_G15C_SGX_SIZE;
    res.asc_mmio.base = AGXW_G15C_ASC_BASE;
    res.asc_mmio.size = AGXW_G15C_ASC_SIZE;
    res.handoff = (struct agxw_g17_memory_region){sim->handoff_pa, PAGE_SZ, sim->handoff};
    res.ttbs = (struct agxw_g17_memory_region){sim->ttbs_pa, PAGE_SZ, sim->ttbs};
    res.pagetables = (struct agxw_g17_memory_region){
        sim->pagetables_pa, AGXW_G15C_PAGETABLES_MIN, sim->pagetables};
    res.shared_l2 = (struct agxw_g17_memory_region){sim->shared_l2_pa, PAGE_SZ, sim->shared_l2};
    res.gfx_text = (struct agxw_g17_memory_region){sim->text_pa, AGXW_G15C_TEXT_SIZE, fw_text};
    res.gfx_data = (struct agxw_g17_memory_region){sim->data_pa, AGXW_G15C_DATA_SIZE, NULL};
    res.gfx_shared_ro =
        (struct agxw_g17_memory_region){sim->shared_ro_pa, AGXW_G15C_SHARED_RO_SIZE, NULL};

    /* 1. Fail-closed contract validation checks. */
    {
        struct g9_agx_j516c_resources bad = res;
        bad.chip_id = 0x8142u;
        if (g9_agx_j516c_validate_resources(&bad, ram_overlap_none, NULL) != G9_AGX_ERR_IDENTITY)
            return fail_msg("wrong chip_id was not rejected");

        bad = res;
        bad.sgx_mmio.base = AGXW_G17_SGX_BASE;
        if (g9_agx_j516c_validate_resources(&bad, ram_overlap_none, NULL) != G9_AGX_ERR_MMIO_WINDOW)
            return fail_msg("wrong SGX base was not rejected");

        bad = res;
        bad.gfx_data.cpu = fw_text;
        if (g9_agx_j516c_validate_resources(&bad, ram_overlap_none, NULL) != G9_AGX_ERR_CARVEOUT_BOUNDS)
            return fail_msg("non-NULL gfx_data.cpu was not rejected");

        bad = res;
        bad.shared_l2.physical = bad.pagetables.physical;
        if (g9_agx_j516c_validate_resources(&bad, ram_overlap_none, NULL) != G9_AGX_ERR_CARVEOUT_OVERLAP)
            return fail_msg("overlapping carveouts were not rejected");

        if (g9_agx_j516c_validate_resources(&res, ram_overlap_hit, NULL) != G9_AGX_ERR_RAM_OVERLAP)
            return fail_msg("RAM overlap was not rejected");
    }

    /* VA range checks matching Mesa agx_va_runtime_hole.h + AGXW_PROFILE_J516C. */
    if (!g9_agx_j516c_vdm_va_valid(UINT64_C(0x1000800000), PAGE_SZ))
        return fail_msg("valid Mesa VDM alias VA rejected");
    if (g9_agx_j516c_vdm_va_valid(G9_AGX_J516C_KMD_HOLE1_START, PAGE_SZ))
        return fail_msg("KMD Hole 1 VDM VA accepted");
    if (g9_agx_j516c_user_va_valid(G9_AGX_J516C_KMD_HOLE2_START, PAGE_SZ))
        return fail_msg("KMD Hole 2 user VA accepted");
    if (!g9_agx_j516c_user_va_valid(G9_AGX_J516C_USC_WINDOW_BASE, PAGE_SZ))
        return fail_msg("G15C USC window base rejected");

    /* 2. Build boot config (fail-closed when clean_poc == NULL). */
    struct agxw_g17_boot_ops bops;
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
    bops.on_power_state = ops_power_state;
    bops.clean_poc = NULL;

    struct agxw_kernel_uat_ops uops = {
        sim, uat_alloc_page, uat_free_page, uat_read64, uat_write64, ops_tlbi_all, uat_resolve_page
    };
    struct agxw_g17_ops gops = {sim, graph_alloc, graph_release, graph_sync};

    uint64_t lower_root_pa = 0u;
    uint8_t *lower_root_cpu = sim_alloc_seg(sim, PAGE_SZ, 0, &lower_root_pa);
    struct agxw_kernel_uat_page lower_root = {
        lower_root_pa, (uint64_t)(uintptr_t)lower_root_cpu, lower_root_pa
    };
    struct agxw_g17_boot_config bcfg;
    if (g9_agx_j516c_init_boot_config(&res, ram_overlap_none, NULL, &bops, &lower_root,
                                      &uops, &gops, G9_AGX_J516C_COUNTER_HZ_NATIVE,
                                      &bcfg) != G9_AGX_ERR_HOOK_MISSING)
        return fail_msg("missing clean_poc hook was not rejected");

    bops.clean_poc = ops_clean_poc;
    if (g9_agx_j516c_init_boot_config(&res, ram_overlap_none, NULL, &bops, &lower_root,
                                      &uops, &gops, G9_AGX_J516C_COUNTER_HZ_NATIVE,
                                      &bcfg) != G9_AGX_OK)
        return fail_msg("valid J516c boot config rejected");

    /* 3. Execute actual upstream agxw_g15_boot_run(). */
    int st = agxw_g15_boot_run(boot, &bops, &bcfg);
    if (st != AGXW_G17_BOOT_OK) {
        fprintf(stderr, "agxw_g15_boot_run failed: st=%d stage=%u detail=0x%llx\n",
                st, boot->trace.failed_stage, (unsigned long long)boot->trace.detail);
        return 1;
    }
    if (!boot->running || boot->trace.stage != AGXW_G17_STAGE_RUNNING ||
        boot->trace.total_cores != 40u || !sim->hello_acked || !sim->epmap_acked ||
        !sim->crashlog_echoed || !sim->log_buf_received || !sim->ap_pwr_acked ||
        !sim->initdata_received || !sim->devctl_boot_retired || !sim->receive_db_seen ||
        sim->start_poke != 0x70001u || (sim->axi2af_104 & 1u) == 0u ||
        (sim->axi2af_108 & 1u) == 0u || sim->host_ready != 1u || sim->clean_poc_calls == 0u)
        return fail_msg("boot protocol invariants not all satisfied");

    /* 4. Create 42/42 user VM, map VDM + USC buffers, publish TTBAT[5]. */
    uint64_t user_ttb0_pa = 0u, user_ttb1_pa = 0u, vdm_pa = 0u, usc_pa = 0u;
    uint8_t *user_ttb0_cpu = sim_alloc_seg(sim, PAGE_SZ, 0, &user_ttb0_pa);
    uint8_t *user_ttb1_cpu = sim_alloc_seg(sim, PAGE_SZ, 0, &user_ttb1_pa);
    uint8_t *vdm_cpu = sim_alloc_seg(sim, PAGE_SZ, 0, &vdm_pa);
    uint8_t *usc_cpu = sim_alloc_seg(sim, PAGE_SZ, 0, &usc_pa);
    if (!user_ttb0_cpu || !user_ttb1_cpu || !vdm_cpu || !usc_cpu)
        return fail_msg("user VM page alloc failed");

    struct agxw_kernel_uat_page u_r0 = {user_ttb0_pa, (uint64_t)(uintptr_t)user_ttb0_cpu, user_ttb0_pa};
    struct agxw_kernel_uat_page u_r1 = {user_ttb1_pa, (uint64_t)(uintptr_t)user_ttb1_cpu, user_ttb1_pa};
    const struct ntasi_agx_uat_params geom42 = {42u, 42u};
    agxw_kernel_uat_init(user_vm, &uops);
    if (agxw_kernel_uat_configure_geometry(user_vm, &u_r0, &u_r1, 0u,
                                           UINT64_MAX - (PAGE_SZ - 1u),
                                           &geom42) != AGXW_KERNEL_UAT_OK)
        return fail_msg("user VM configure_geometry failed");

    struct ntasi_agx_uat_prot uprot;
    if (ntasi_agx_uat_user_protection(true, true, &uprot) != NTASI_AGX_UAT_OK)
        return fail_msg("user_protection failed");
    const uint64_t vdm_va = UINT64_C(0x1000800000);
    const uint64_t usc_va = G9_AGX_J516C_USC_WINDOW_BASE;
    if (agxw_kernel_uat_map_pages(user_vm, vdm_va, &vdm_pa, 1u, &uprot, journal, 16u) != 0 ||
        agxw_kernel_uat_map_pages(user_vm, usc_va, &usc_pa, 1u, &uprot, journal, 16u) != 0)
        return fail_msg("user VM map_pages failed");

    uint64_t tr_pa = 0u, tr_pte = 0u;
    if (agxw_kernel_uat_translate(user_vm, vdm_va, &tr_pa, &tr_pte) != 0 || tr_pa != vdm_pa)
        return fail_msg("user VM translate mismatch");

    uint64_t ttb0 = ntasi_agx_uat_ttbr_encode(user_ttb0_pa, 5u);
    uint64_t ttb1 = ntasi_agx_uat_ttbr_encode(user_ttb1_pa, 5u);
    if (agxw_g15_boot_publish_context(boot, 5u, ttb0, ttb1) != 0)
        return fail_msg("agxw_g15_boot_publish_context failed");
    uint64_t read_ttb[2] = {0u, 0u};
    if (agxw_g17_boot_read_context(boot, 5u, read_ttb) != 0 ||
        read_ttb[0] != ttb0 || read_ttb[1] != ttb1)
        return fail_msg("agxw_g17_boot_read_context mismatch");

    /* 5. Build valid G15C render command and call actual agxw_g15_job_open(). */
    struct agxw_g17_uapi_cmd_render rcmd;
    memset(&rcmd, 0, sizeof(rcmd));
    rcmd.base.vdm_ctrl_stream_base = vdm_va;
    rcmd.base.width_px = 256u;
    rcmd.base.height_px = 256u;
    rcmd.base.layers = 1u;
    rcmd.base.samples = 1u;
    rcmd.base.sample_size_B = 4u;
    rcmd.base.utile_width_px = 16u;
    rcmd.base.utile_height_px = 16u;
    rcmd.base.bg.usc = 0x100u; /* offset inside G15_USC_BASE */
    rcmd.base.eot.usc = 0x200u;
    rcmd.base.partial_bg.usc = 0x100u;
    rcmd.base.partial_eot.usc = 0x200u;

    struct agxw_g17_job_ops jops;
    memset(&jops, 0, sizeof(jops));
    jops.context = sim;
    jops.allocate = job_alloc;
    jops.flags = AGXW_G17_JOB_ZEROED;

    struct agxw_g17_job_vm jvm;
    jvm.mapper = user_vm;
    jvm.context = 5u;
    jvm.ttb0 = ttb0;
    jvm.ttb1 = ttb1;

    st = agxw_g15_job_open(job, boot, &jops, NULL, &jvm, &rcmd, 320u);
    if (st != AGXW_G17_JOB_OK || !sim->sched_ctx_registered) {
        fprintf(stderr, "agxw_g15_job_open failed: st=%d stage=%u detail=0x%llx\n",
                st, job->trace.failed_stage, (unsigned long long)job->trace.detail);
        return 1;
    }

    /* 6. Execute actual agxw_g15_job_submit() + pending/retired/idle agxw_g15_job_service(). */
    sim->defer_work_completion = 1;
    const uint64_t expected_tag = UINT64_C(0x4739523100000001);
    st = agxw_g15_job_submit(job, &rcmd, 320u, expected_tag, NULL);
    if (st != AGXW_G17_JOB_OK) {
        fprintf(stderr, "agxw_g15_job_submit failed: st=%d\n", st);
        return 1;
    }

    uint64_t retired_tag = 0u;
    st = agxw_g15_job_service(job, &retired_tag);
    if (st != AGXW_G17_JOB_SERVICE_PENDING) {
        fprintf(stderr, "expected PENDING before completion, got %d\n", st);
        return 1;
    }

    /* Responder executes pending FS + TA work records from the real UAT rings. */
    if ((sim->pending_work_mask & (1u << AGXW_G15_CHANNEL_TA)) == 0u ||
        (sim->pending_work_mask & (1u << AGXW_G15_CHANNEL_FS)) == 0u)
        return fail_msg("expected both TA and FS doorbells before completion");
    if (sim_process_channel(sim, AGXW_G15_CHANNEL_TA) != 0 ||
        sim_process_channel(sim, AGXW_G15_CHANNEL_FS) != 0)
        return fail_msg("responder failed processing TA/FS channel records");
    sim->pending_work_mask = 0u;

    st = agxw_g15_job_service(job, &retired_tag);
    if (st != AGXW_G17_JOB_SERVICE_RETIRED || retired_tag != expected_tag ||
        job->generation != 1u || sim->render_completions != 1u) {
        fprintf(stderr, "expected RETIRED with tag, got st=%d tag=0x%llx gen=%u\n",
                st, (unsigned long long)retired_tag, job->generation);
        return 1;
    }

    uint64_t ta_s = 0u, ta_e = 0u, fs_s = 0u, fs_e = 0u;
    if (agxw_g15_job_read_timestamps(job, 1u, &ta_s, &ta_e, &fs_s, &fs_e) == 0 ||
        ta_s != 1000u || ta_e != 2000u || fs_s != 3000u || fs_e != 4500u)
        return fail_msg("render timestamps did not round-trip from firmware work records");

    if (agxw_g15_job_service(job, &retired_tag) != AGXW_G17_JOB_SERVICE_IDLE)
        return fail_msg("expected IDLE after retirement");

    /* Verify compat agxw_g17_job_compute_evidence via compute refusal path. */
    uint8_t bad_compute[16];
    memset(bad_compute, 0, sizeof(bad_compute));
    if (agxw_g15_job_check_compute(job, bad_compute, sizeof(bad_compute)) == 0)
        return fail_msg("truncated compute command was not refused");

    /* 7. Clean GPU power-off via actual agxw_g15_boot_gpu_off(). */
    struct agxw_g17_gpu_off_result off_res;
    st = agxw_g15_boot_gpu_off(boot, &off_res);
    if (st != 0 || !boot->powered_off || sim->power_hook_on != 1u || sim->power_hook_off != 1u ||
        (sim->asc_ctrl & 0x10u) != 0u || sim->pmgr_gfx != 0u || sim->pmgr_afr != 0u)
        return fail_msg("agxw_g15_boot_gpu_off failed to power down cleanly");

    size_t sz_boot = 0u, sz_job = 0u, sz_g15 = 0u;
    g9_agx_j516c_struct_sizes(&sz_boot, &sz_job, &sz_g15);

    printf("{\n"
           "  \"verdict\": \"PASS\",\n"
           "  \"chip_id\": \"0x6031\",\n"
           "  \"boot_stage\": %u,\n"
           "  \"total_cores\": %u,\n"
           "  \"sched_ctx_registered\": %d,\n"
           "  \"render_generation_retired\": %u,\n"
           "  \"retired_tag\": \"0x%016llx\",\n"
           "  \"timestamps\": {\"ta_start\": %llu, \"ta_end\": %llu, \"fs_start\": %llu, \"fs_end\": %llu},\n"
           "  \"gpu_powered_off\": %u,\n"
           "  \"struct_sizes\": {\"agxw_g17_boot\": %zu, \"agxw_g17_job\": %zu, \"agxw_g15_boot_state\": %zu},\n"
           "  \"allocations\": {\n"
           "    \"graph_count\": %u, \"graph_bytes\": %llu,\n"
           "    \"job_count\": %u, \"job_bytes\": %llu,\n"
           "    \"uat_tables\": %u\n"
           "  },\n"
           "  \"arch_hooks\": {\n"
           "    \"clean_poc_calls\": %llu, \"clean_poc_bytes\": %llu,\n"
           "    \"barrier_calls\": %llu, \"tlbi_all_calls\": %llu, \"tlbi_asid_calls\": %llu\n"
           "  }\n"
           "}\n",
           boot->trace.stage,
           boot->trace.total_cores,
           sim->sched_ctx_registered,
           job->generation,
           (unsigned long long)retired_tag,
           (unsigned long long)ta_s, (unsigned long long)ta_e,
           (unsigned long long)fs_s, (unsigned long long)fs_e,
           boot->powered_off,
           sz_boot, sz_job, sz_g15,
           sim->total_graph_allocs, (unsigned long long)sim->total_graph_alloc_bytes,
           sim->total_job_allocs, (unsigned long long)sim->total_job_alloc_bytes,
           sim->uat_table_allocs,
           (unsigned long long)sim->clean_poc_calls, (unsigned long long)sim->clean_poc_bytes,
           (unsigned long long)sim->barrier_calls,
           (unsigned long long)sim->tlbi_all_calls,
           (unsigned long long)sim->tlbi_asid_calls);

    for (uint32_t i = 0u; i < sim->seg_count; i++) {
        if (sim->segs[i].is_mmap)
            munmap(sim->segs[i].cpu, (size_t)sim->segs[i].size);
        else
            free(sim->segs[i].cpu);
    }
    free(journal);
    free(user_vm);
    free(job);
    free(boot);
    free(sim);
    return 0;
}
