/* SPDX-License-Identifier: MIT */
/*
 * Minimal freestanding ARM64 PE32+ EFI_APPLICATION closed-link probe for
 * submit/g9_submit.c linked against G9AgxG15cStandalone.lib via lld-link
 * /nodefaultlib /opt:ref. Never executed on hardware.
 */

#include <stddef.h>
#include <stdint.h>

#include "g9_submit.h"

static struct agxw_g17_boot g_probe_boot;
static struct agxw_g17_job_ops g_probe_ops;
static struct g9_submit_status g_probe_status;
static uint8_t g_probe_payload[64];
static volatile uintptr_t g_probe_sink;

void g9_hw_log(const char *name, uint64_t a, uint64_t b, uint64_t c)
{
    g_probe_sink ^= (uintptr_t)name ^ (uintptr_t)a ^ (uintptr_t)b ^ (uintptr_t)c;
}

uint64_t EfiMain(void *image_handle, void *system_table)
{
    int rc;

    (void)image_handle;
    (void)system_table;

    rc = g9_submit_init(&g_probe_boot, &g_probe_ops,
                        UINT64_C(0x10010000000),
                        UINT64_C(0x10010100000),
                        UINT64_C(0x10010200000),
                        UINT64_C(0x10010400000));
    g_probe_sink ^= (uintptr_t)(uint32_t)rc;
    rc = g9_submit_compute(g_probe_payload, (uint32_t)sizeof(g_probe_payload), 1u);
    g_probe_sink ^= (uintptr_t)(uint32_t)rc;
    g9_submit_get_status(&g_probe_status);
    g_probe_sink ^= (uintptr_t)g_probe_status.context ^
                    (uintptr_t)G9_ARENA_VA ^ (uintptr_t)G9_USC_VA ^
                    (uintptr_t)G9_USC_HELPER_VA ^ (uintptr_t)G9_PACKET_VA ^
                    (uintptr_t)G9_DST_VA;
    return (uint64_t)g_probe_sink;
}
