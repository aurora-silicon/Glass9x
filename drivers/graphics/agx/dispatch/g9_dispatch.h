/* SPDX-License-Identifier: MIT
 * G15C launch addresses shared by the offline Mesa packer and the BSP.
 * All guest-controlled dimensions are validated before writing the arena.
 */
#ifndef GLASS9X_G9_DISPATCH_H
#define GLASS9X_G9_DISPATCH_H
#include <stdint.h>

#define G9_ARENA_VA      UINT64_C(0x1000800000)
#define G9_USC_VA        UINT64_C(0x10000100000)
#define G9_PACKET_VA     UINT64_C(0x4000000000)
#define G9_DST_VA        UINT64_C(0x4000400000)
#define G9_ARGS_OFF   0x1000u
#define G9_LOADER_OFF 0x10000u
int g9_dispatch(void *arena, void *usc, unsigned width, unsigned height,
                void *payload, uint32_t *bytes);
#endif
