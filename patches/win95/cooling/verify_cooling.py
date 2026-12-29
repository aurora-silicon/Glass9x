#!/usr/bin/env python3
"""End-to-end verification harness for the J516c Win9x cooling reliability patch.

Operates strictly on temporary copies of staged AuroraCsmUefiHost.c files
(never mutates inputs):
1. Runs patch_cooling.py CLI end-to-end (--check, in-place patch, already-patched
   detection, --allow-already-patched, --output, symlink/CRLF/drifted/partial
   fail-closed rejections, and two-phase batch rollback).
2. Extracts the ACTUAL patched C structs, helpers, PollLegacyPower/CloseLegacyPower,
   manual '|' handler, terminal exit/TempSave hook, and RestartGuest hook from
   the patched AuroraCsmUefiHost.c and compiles them with cc -std=c11 -Wall
   -Wextra -Werror against an Aura EL2 (32824a70) + UEFI Boot Services simulator.
3. Executes 5 end-to-end behavioral scenarios including replay of the sanitized
   97-sample J516c Windows Me thermal trace, strict dominance over the original
   85/95 C curve, hysteresis, telemetry-loss fail-safe, timer guards, G9SM ABI
   validation, restart_power.py regex validation, and all SMC release paths.
4. Writes a deterministic, verifiable JSON artifact when --artifact is passed.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
PATCHER: Path

# Exact regex from unified-windows/Glass9x/tools/win9x/lab/restart_power.py
RESTART_POWER_SAMPLE_RE = re.compile(
    r"\[CSM-POWER\] seq=(\d+) mask=3FF pct=(\d+) ac=[01] chg=[01] fan=[012] "
    r"hot=(\d+) pack=\d+ rpm=\d+,\d+"
)

# Sanitized pure-numeric (seq, hot_deciC, rpm0, rpm1) trace from physical J516c
# Windows Me agxdrawme [CSM-POWER] samples (97 samples; zero IDs or private data).
ME_THERMAL_TRACE: tuple[tuple[int, int, int, int], ...] = (
    (2, 748, 0, 0), (4, 823, 0, 0), (6, 821, 0, 0), (8, 828, 0, 0),
    (10, 833, 0, 0), (12, 834, 0, 0), (14, 838, 0, 0), (16, 841, 0, 0),
    (18, 842, 0, 0), (20, 846, 0, 0), (22, 849, 0, 0), (24, 851, 0, 0),
    (26, 842, 0, 0), (28, 841, 0, 0), (30, 843, 0, 0), (32, 846, 0, 0),
    (34, 853, 0, 0), (36, 851, 0, 0), (38, 858, 0, 0), (40, 860, 0, 0),
    (42, 862, 0, 0), (44, 867, 0, 0), (46, 862, 0, 0), (48, 868, 0, 0),
    (50, 867, 0, 0), (52, 869, 0, 0), (54, 872, 0, 0), (56, 874, 0, 0),
    (58, 875, 0, 0), (60, 877, 0, 0), (62, 879, 0, 0), (64, 883, 0, 0),
    (66, 888, 0, 0), (68, 885, 0, 0), (70, 890, 0, 0), (72, 893, 0, 0),
    (74, 894, 0, 0), (76, 895, 0, 0), (78, 898, 0, 0), (80, 899, 0, 0),
    (82, 897, 0, 0), (84, 901, 0, 0), (86, 905, 0, 0), (88, 906, 0, 0),
    (90, 908, 0, 0), (92, 913, 0, 0), (94, 911, 0, 0), (96, 916, 0, 0),
    (98, 919, 0, 0), (100, 920, 0, 0), (102, 922, 0, 0), (104, 925, 0, 0),
    (106, 926, 0, 0), (108, 927, 0, 0), (110, 929, 262, 261), (112, 930, 1157, 1135),
    (114, 930, 1444, 1576), (116, 928, 1354, 1451), (118, 927, 1358, 1475), (120, 926, 1360, 1461),
    (122, 926, 1348, 1464), (124, 925, 1368, 1456), (126, 924, 1352, 1451), (128, 923, 1344, 1457),
    (130, 921, 1333, 1474), (132, 922, 1361, 1455), (134, 918, 1358, 1455), (136, 915, 1347, 1468),
    (138, 914, 1359, 1455), (140, 916, 1359, 1455), (142, 917, 1342, 1465), (144, 914, 1352, 1449),
    (146, 914, 1359, 1459), (148, 915, 1347, 1453), (150, 888, 1354, 1474), (152, 917, 1352, 1464),
    (154, 913, 1352, 1468), (156, 913, 1336, 1470), (158, 915, 1338, 1457), (160, 917, 1339, 1454),
    (162, 915, 1336, 1467), (164, 913, 1354, 1462), (166, 915, 1349, 1463), (168, 912, 1343, 1451),
    (170, 914, 1358, 1447), (172, 915, 1346, 1452), (174, 916, 1355, 1456), (176, 915, 1379, 1450),
    (178, 916, 1308, 1459), (180, 916, 1340, 1475), (210, 921, 1371, 1478), (240, 926, 1343, 1464),
    (270, 935, 1354, 1457), (300, 929, 1346, 1472), (330, 935, 1360, 1473), (360, 939, 1350, 1469),
    (390, 948, 1335, 1450),
)


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run_patcher(*cli_args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, "-B", str(PATCHER), *cli_args],
        text=True,
        capture_output=True,
        check=False,
    )


def extract_between(text: str, start_marker: str, end_marker: str) -> str:
    start = text.index(start_marker)
    end = text.index(end_marker, start) + len(end_marker)
    return text[start:end]


def build_c_harness(patched_text: str) -> str:
    """Assemble a C11 E2E harness compiling the ACTUAL patched C code."""
    ctx_fields = extract_between(
        patched_text,
        "  UINT64                             PowerLastNs;\n",
        "  UINT64                             PowerLastLoggedDelay;\n",
    )
    power_funcs = extract_between(
        patched_text,
        "// The SMC controller, thermal guard and EFI timer belong to the host.\n",
        "    H->PowerLastLoggedDelay = H->PowerDelay;\n"
        "    H->PowerLastFanPolicy   = Block[15];\n"
        "  }\n"
        "}\n",
    )
    pipe_handler = extract_between(
        patched_text,
        "      if (Key.UnicodeChar == L'|') {\n",
        "        continue;\n      }\n",
    )
    exit_block = extract_between(
        patched_text,
        "    ExitReason = CsmMachineRun (M);\n",
        "    CsmVgaPresentIfDirty (M);\n",
    )
    restart_block = extract_between(
        patched_text,
        "  if (ExitReason == CSM_EXIT_REBOOT && H->NumVcpus == 1 && H->RamDiskHdd != NULL &&\n",
        "    goto RestartGuest;\n  }\n",
    )

    trace_c_rows = ",\n".join(
        f"  {{ {seq}u, {hot}u, {r0}u, {r1}u }}"
        for seq, hot, r0, r1 in ME_THERMAL_TRACE
    )

    return f"""#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Minimal EDK2/UEFI types & macros matching AuroraCsmUefiHost.c */
#define STATIC static
#define VOID void
#define IN
#define OUT
#define CONST const
#define TRUE 1
#define FALSE 0
#define CSM_TRUE 1
#define CSM_FALSE 0

typedef uint8_t  UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
typedef uint64_t UINT64;
typedef size_t   UINTN;
typedef uint8_t  BOOLEAN;
typedef uint8_t  CSM_BOOL;
typedef uint32_t EFI_STATUS;
typedef void    *EFI_EVENT;

#define EFI_SUCCESS   0u
#define EFI_NOT_READY 6u
#define EFI_DEVICE_ERROR 7u
#define EFI_ERROR(st) ((st) != EFI_SUCCESS)

#define BIT0  (1u << 0)
#define BIT1  (1u << 1)
#define BIT2  (1u << 2)
#define BIT3  (1u << 3)
#define BIT4  (1u << 4)
#define BIT5  (1u << 5)
#define BIT6  (1u << 6)
#define BIT7  (1u << 7)
#define BIT8  (1u << 8)
#define BIT9  (1u << 9)

#define EVT_TIMER      0x80000000u
#define TPL_CALLBACK   8u
#define TimerRelative  2u
#define DEBUG_ERROR    0u

#define AURORA_CSM_CTL_MAGIC          0x4155524143534D43ULL
#define AURORA_CSM_CTL_ACK            0x4155524143534D41ULL
#define AURORA_CSM_CTL_OP_POWER       4ULL
#define AURORA_CSM_CTL_OP_POWER_CLOSE 5ULL
#define AURORA_CSM_CTL_CAP_POWER      (1ULL << 4)
#define AURORA_CSM_BOOT_HDD_FIRST     1u

#define CSM_BOOT_LEGACY_BIOS  1u
#define CSM_BIOS_POWER_OFFSET 0xD000u
#define CSM_GPA_LFB_SIZE      64u

#define CSM_EXIT_REBOOT   1u
#define CSM_EXIT_SHUTDOWN 2u
#define CSM_EXIT_USER_ESC 3u

typedef struct {{
  UINT64 Arg0, Arg1, Arg2, Arg3;
}} ARM_HVC_ARGS;

typedef struct {{
  UINT32 BootDeviceOrder;
  void (*SetTso)(void *, CSM_BOOL);
}} CSM_HOST_OPS;

typedef struct {{
  CSM_BOOL ApmPowerChanged;
  UINT16   ApmMinutes;
}} CSM_BIOS_STATE;

typedef struct {{
  UINT32         ActiveBootMode;
  UINT32         NumVcpus;
  UINT8         *BiosRom;
  UINT64         LastPollNs;
  CSM_BIOS_STATE Bios;
  CSM_HOST_OPS   Host;
}} CSM_MACHINE;

typedef struct {{
  UINT64       AuraCaps;
  UINT32       NumVcpus;
  UINT8       *RamDiskHdd;
  void        *UsbHddBlk;
  BOOLEAN      LastFrameValid;
  UINT64       StartNs, LastStatNs, LastStatInsns;
  UINT8        EscChordCount;
  CSM_MACHINE *Machine;
{ctx_fields}
}} UEFI_CSM_HOST_CTX;

/* Log capture ring */
#include <stdarg.h>
static char   gLogLines[2048][256];
static size_t gLogCount = 0;

static void SimDebugReal(UINT32 Level, const char *Fmt, ...) {{
  (void)Level;
  if (gLogCount >= 2048) return;
  /* EDK2 PrintLib prints %x as uppercase hex (e.g. mask=3FF). */
  char EdkFmt[256];
  size_t n = strlen(Fmt);
  if (n >= sizeof(EdkFmt)) n = sizeof(EdkFmt) - 1;
  memcpy(EdkFmt, Fmt, n + 1);
  for (size_t i = 0; i + 1 < n; i++) {{
    if (EdkFmt[i] == '%' && EdkFmt[i + 1] == 'x') EdkFmt[i + 1] = 'X';
  }}
  va_list ap;
  va_start(ap, Fmt);
  vsnprintf(gLogLines[gLogCount], sizeof(gLogLines[0]), EdkFmt, ap);
  va_end(ap);
  gLogCount++;
}}
#define DEBUG(args) SimDebugReal args

static void ZeroMem(void *Buf, size_t Len) {{ memset(Buf, 0, Len); }}
static void MemoryFence(void) {{ __atomic_thread_fence(__ATOMIC_SEQ_CST); }}

static UINT16 CsmReadLe16(const UINT8 *p) {{
  return (UINT16)p[0] | ((UINT16)p[1] << 8);
}}
static UINT32 CsmReadLe32(const UINT8 *p) {{
  return (UINT32)p[0] | ((UINT32)p[1] << 8) | ((UINT32)p[2] << 16) | ((UINT32)p[3] << 24);
}}
static void CsmWriteLe16(UINT8 *p, UINT16 v) {{
  p[0] = (UINT8)v; p[1] = (UINT8)(v >> 8);
}}
static void CsmWriteLe32(UINT8 *p, UINT32 v) {{
  p[0] = (UINT8)v; p[1] = (UINT8)(v >> 8); p[2] = (UINT8)(v >> 16); p[3] = (UINT8)(v >> 24);
}}
static void CsmWriteLe64(UINT8 *p, UINT64 v) {{
  CsmWriteLe32(p, (UINT32)v); CsmWriteLe32(p + 4, (UINT32)(v >> 32));
}}

/* Simulated UEFI Boot Services & Clock */
static UINT64  gNowNs = 1000000000ULL;
static BOOLEAN gIrqEnabled = TRUE;
static BOOLEAN gCreateEventFail = FALSE;
static BOOLEAN gSetTimerFail = FALSE;
static BOOLEAN gTimerSignaled = TRUE;
static int     gTimerEventToken = 0x1234;
static UINT32  gCreateCalls = 0, gCloseCalls = 0, gWaitCalls = 0, gSetTimerCalls = 0;
static UINT64  gLastTimerDelay = 0;
static UINT64  gTotalSleep100Ns = 0;

static UINT64 UefiNowNs(const UEFI_CSM_HOST_CTX *H) {{
  (void)H;
  return gNowNs;
}}
static BOOLEAN GetInterruptState(void) {{ return gIrqEnabled; }}

static EFI_STATUS SimCreateEvent(UINT32 Type, UINT32 Tpl, void *Fn, void *Ctx, EFI_EVENT *Ev) {{
  (void)Type; (void)Tpl; (void)Fn; (void)Ctx;
  gCreateCalls++;
  if (gCreateEventFail) return EFI_DEVICE_ERROR;
  *Ev = &gTimerEventToken;
  return EFI_SUCCESS;
}}
static EFI_STATUS SimSetTimer(EFI_EVENT Ev, UINT32 Type, UINT64 TriggerTime) {{
  (void)Ev; (void)Type;
  gSetTimerCalls++;
  if (gSetTimerFail) return EFI_DEVICE_ERROR;
  gLastTimerDelay = TriggerTime;
  if (TriggerTime != 10000ULL) gTimerSignaled = FALSE;
  return EFI_SUCCESS;
}}
static EFI_STATUS SimCheckEvent(EFI_EVENT Ev) {{
  (void)Ev;
  return gTimerSignaled ? EFI_SUCCESS : EFI_NOT_READY;
}}
/* An unrelated IRQ halfway through the wait must not finish the delay. */
static void CpuSleep(void) {{
  if (!gIrqEnabled || gTimerSignaled) abort();
  gWaitCalls++;
  gNowNs += gLastTimerDelay * 50ULL;
  gTotalSleep100Ns += gLastTimerDelay / 2;
  if (!(gWaitCalls & 1)) gTimerSignaled = TRUE;
}}
static EFI_STATUS SimCloseEvent(EFI_EVENT Ev) {{
  (void)Ev;
  gCloseCalls++;
  return EFI_SUCCESS;
}}

typedef struct {{
  EFI_STATUS (*CreateEvent)(UINT32, UINT32, void *, void *, EFI_EVENT *);
  EFI_STATUS (*SetTimer)(EFI_EVENT, UINT32, UINT64);
  EFI_STATUS (*CheckEvent)(EFI_EVENT);
  EFI_STATUS (*CloseEvent)(EFI_EVENT);
}} SIM_BS;

static SIM_BS gBsImpl = {{
  SimCreateEvent, SimSetTimer, SimCheckEvent, SimCloseEvent
}};
static SIM_BS *gBS = &gBsImpl;

/* Simulated Aura EL2 hv_csm_smc.c (commit 32824a70) */
static struct {{
  BOOLEAN EnforceRateLimit;
  UINT64  NextReadNs;
  BOOLEAN SessionOpen;
  BOOLEAN ForceCloseNoAck;
  BOOLEAN ForcePowerNoAck;
  UINT16  Valid;
  UINT8   Pct, Ac, Chg, FanPolicy;
  UINT16  Hot, Pack, Rpm0, Rpm1, Max0, Max1;
  UINT32  OpPowerCalls;
  UINT32  OpCloseCalls;
  UINT32  RateLimitHits;
  UINT32  UnexpectedOps;
}} gEl2;

static void ArmCallHvc(ARM_HVC_ARGS *Args) {{
  if (Args->Arg0 != AURORA_CSM_CTL_MAGIC) {{
    gEl2.UnexpectedOps++;
    return;
  }}
  if (Args->Arg1 == AURORA_CSM_CTL_OP_POWER) {{
    gEl2.OpPowerCalls++;
    if (gEl2.ForcePowerNoAck) {{
      Args->Arg0 = 0;
      return;
    }}
    Args->Arg0 = AURORA_CSM_CTL_ACK;
    if (gEl2.EnforceRateLimit && gEl2.NextReadNs != 0 && gNowNs < gEl2.NextReadNs) {{
      gEl2.RateLimitHits++;
      Args->Arg1 = Args->Arg2 = Args->Arg3 = 0;
      return;
    }}
    gEl2.NextReadNs = gNowNs + 1000000000ULL;
    gEl2.SessionOpen = TRUE;
    Args->Arg1 = (UINT64)gEl2.Valid |
                 ((UINT64)gEl2.Pct << 16) |
                 ((UINT64)gEl2.Ac << 24) |
                 ((UINT64)gEl2.Chg << 32) |
                 ((UINT64)gEl2.FanPolicy << 40);
    Args->Arg2 = (UINT64)gEl2.Hot |
                 ((UINT64)gEl2.Pack << 16) |
                 ((UINT64)gEl2.Rpm0 << 32) |
                 ((UINT64)gEl2.Rpm1 << 48);
    Args->Arg3 = (UINT64)gEl2.Max0 | ((UINT64)gEl2.Max1 << 16);
    return;
  }}
  if (Args->Arg1 == AURORA_CSM_CTL_OP_POWER_CLOSE) {{
    gEl2.OpCloseCalls++;
    if (gEl2.ForceCloseNoAck) {{
      Args->Arg0 = 0;
      return;
    }}
    gEl2.SessionOpen = FALSE;
    gEl2.NextReadNs = 0;
    Args->Arg0 = AURORA_CSM_CTL_ACK;
    return;
  }}
  gEl2.UnexpectedOps++;
}}

/* ---- BEGIN ACTUAL EXTRACTED PATCHED C FUNCTIONS ---- */
{power_funcs}
/* ---- END ACTUAL EXTRACTED PATCHED C FUNCTIONS ---- */

/* Exercise actual patched '|' key handler snippet */
typedef struct {{ uint16_t UnicodeChar; }} SIM_KEY;
static void RunPatchedPipeHandler(UEFI_CSM_HOST_CTX *H, uint16_t Ch) {{
  SIM_KEY Key = {{ Ch }};
  for (int once = 0; once < 1; once++) {{
{pipe_handler}
  }}
}}

/* Exercise actual patched post-CsmMachineRun + TempSave + RestartGuest snippets */
static UINT32  gNextExitReason = CSM_EXIT_SHUTDOWN;
static BOOLEAN G9Private = FALSE;
static BOOLEAN gTempSaveOk = TRUE;
static UINT32  gTempSaveCalls = 0;
static BOOLEAN gEl2OpenDuringTempSave = FALSE;
static BOOLEAN gEl2OpenAtCpuPause = FALSE;
static UINT32  gCpuPauseHit = 0;
static UINT32  gGpuStops = 0;
#define g9_hw_stop() (++gGpuStops)
#define HAS_AGX {int("extern void g9_hw_stop (void);" in patched_text)}
static UINT32  gRestartTaken = 0;
static UINT32  gDestroyCalls = 0;
static UINT32  gG9ShutdownCalls = 0;

static UINT32 CsmMachineRun(CSM_MACHINE *M) {{ (void)M; return gNextExitReason; }}
static void G9Shutdown(void) {{ gG9ShutdownCalls++; }}
static BOOLEAN TempSave(UEFI_CSM_HOST_CTX *H) {{
  (void)H;
  gTempSaveCalls++;
  gEl2OpenDuringTempSave = gEl2.SessionOpen;
  return gTempSaveOk;
}}
static void CsmVgaPresentIfDirty(CSM_MACHINE *M) {{ (void)M; }}
static void CsmMachineDestroy(CSM_MACHINE *M) {{ (void)M; gDestroyCalls++; }}

#include <setjmp.h>
static jmp_buf gParkJmp;
static void CpuPause(void) {{
  gCpuPauseHit++;
  gEl2OpenAtCpuPause = gEl2.SessionOpen;
  longjmp(gParkJmp, 1);
}}

static void RunPatchedExitFlow(UEFI_CSM_HOST_CTX *H, CSM_MACHINE *M, UINT32 InitialRestartCount) {{
  UINT32 ExitReason = 0;
  UINT32 RestartCount = InitialRestartCount;
  CSM_HOST_OPS Ops;
  UINT8 DummyRam[64], DummyVram[64], DummyScratch[64];
  UINT64 RamAddr = (UINT64)(uintptr_t)DummyRam, RamBytes = sizeof(DummyRam);
  UINT64 VramAddr = (UINT64)(uintptr_t)DummyVram;
  UINT64 ScratchAddr = (UINT64)(uintptr_t)DummyScratch, ScratchBytes = sizeof(DummyScratch);
  memset(&Ops, 0, sizeof(Ops));

  if (setjmp(gParkJmp) != 0) {{
    return;
  }}
  goto EnterRun;

RestartGuest:
  gRestartTaken++;
  return;

EnterRun:
  {{
{exit_block}
  }}
{restart_block}
  CloseLegacyPower(H);
}}

static void AssertCond(bool cond, const char *msg) {{
  if (!cond) {{
    fprintf(stderr, "FAIL: %s\\n", msg);
    exit(1);
  }}
}}

static UINT64 OriginalDelay(UINT64 Cur, UINT16 Hot) {{
  if (Hot >= 950u) return 100000ULL;
  if (Hot >= 850u) return 20000ULL;
  if (Hot <= 800u) return 0ULL;
  return Cur;
}}

static void VerifyG9smAbi(const UINT8 *BiosRom, UINT32 ExpectedSeq, UINT16 ExpectedValid) {{
  const UINT8 *b = BiosRom + CSM_BIOS_POWER_OFFSET;
  AssertCond(CsmReadLe32(b) == 0x4D533947u, "G9SM magic");
  AssertCond(b[4] == 1u && b[5] == 32u, "G9SM version=1 size=32");
  AssertCond(CsmReadLe16(b + 6) == ExpectedValid, "G9SM valid mask");
  AssertCond(CsmReadLe32(b + 8) == ExpectedSeq && (ExpectedSeq % 2u) == 0u, "G9SM even seq");
  AssertCond(CsmReadLe32(b + 28) == 0u, "G9SM reserved bytes must be 0");
}}

static void ResetSim(UEFI_CSM_HOST_CTX *H, CSM_MACHINE *M, UINT8 *BiosRom) {{
  memset(H, 0, sizeof(*H));
  memset(M, 0, sizeof(*M));
  memset(BiosRom, 0, 0x10000);
  memset(&gEl2, 0, sizeof(gEl2));
  gLogCount = 0;
  gNowNs = 1000000000ULL;
  gIrqEnabled = TRUE;
  gCreateEventFail = FALSE;
  gSetTimerFail = FALSE;
  gTimerSignaled = TRUE;
  gCreateCalls = gCloseCalls = gWaitCalls = gSetTimerCalls = 0;
  gLastTimerDelay = 0;
  gTotalSleep100Ns = 0;
  H->AuraCaps = AURORA_CSM_CTL_CAP_POWER;
  H->NumVcpus = 1;
  H->RamDiskHdd = BiosRom;
  H->Machine = M;
  M->ActiveBootMode = CSM_BOOT_LEGACY_BIOS;
  M->NumVcpus = 1;
  M->BiosRom = BiosRom;
  gEl2.EnforceRateLimit = TRUE;
  gEl2.Valid = 0x3FFu;
  gEl2.Pct = 99; gEl2.Ac = 1; gEl2.Chg = 1; gEl2.FanPolicy = 1;
  gEl2.Pack = 315; gEl2.Max0 = 5349; gEl2.Max1 = 5777;
}}

typedef struct {{ UINT32 seq; UINT16 hot; UINT16 r0; UINT16 r1; }} TraceSample;
static const TraceSample kMeTrace[] = {{
{trace_c_rows}
}};

int main(void) {{
  UEFI_CSM_HOST_CTX H;
  CSM_MACHINE M;
  static UINT8 BiosRom[0x10000];

  /* === Scenario 1: Real sanitized J516c WinMe agxdrawme 97-sample replay === */
  ResetSim(&H, &M, BiosRom);
  UINT64 origDelay = 0;
  double origDutySum = 0.0, newDutySum = 0.0;
  UINT64 firstThrottleSeqOrig = 0, firstThrottleSeqNew = 0;
  UINT64 peakDelayOrig = 0, peakDelayNew = 0;
  size_t nTrace = sizeof(kMeTrace) / sizeof(kMeTrace[0]);

  for (size_t i = 0; i < nTrace; i++) {{
    gNowNs += 2100000000ULL;
    gEl2.Hot  = kMeTrace[i].hot;
    gEl2.Rpm0 = kMeTrace[i].r0;
    gEl2.Rpm1 = kMeTrace[i].r1;
    PollLegacyPower(&H, gNowNs);
    VerifyG9smAbi(BiosRom, (UINT32)((i + 1) * 2), 0x3FFu);

    origDelay = OriginalDelay(origDelay, kMeTrace[i].hot);
    AssertCond(H.PowerDelay >= origDelay, "patched delay must never drop below original curve");

    if (origDelay > 0 && firstThrottleSeqOrig == 0) firstThrottleSeqOrig = kMeTrace[i].seq;
    if (H.PowerDelay > 0 && firstThrottleSeqNew == 0) firstThrottleSeqNew = kMeTrace[i].seq;
    if (origDelay > peakDelayOrig) peakDelayOrig = origDelay;
    if (H.PowerDelay > peakDelayNew) peakDelayNew = H.PowerDelay;

    origDutySum += 40000.0 / (40000.0 + (double)origDelay);
    newDutySum  += 40000.0 / (40000.0 + (double)H.PowerDelay);
  }}
  AssertCond(firstThrottleSeqOrig == 24u, "original Me trace first throttled at seq=24");
  AssertCond(firstThrottleSeqNew == 2u, "patched Me trace engages throttling immediately at seq=2");
  AssertCond(peakDelayOrig == 20000ULL, "original Me trace peaked at 20000");
  AssertCond(peakDelayNew == 160000ULL, "patched Me trace escalates to 160000");
  AssertCond(gEl2.UnexpectedOps == 0 && gEl2.RateLimitHits == 0, "no unexpected HVCs or rate-limit hits");

  double origAvgDuty = 100.0 * origDutySum / (double)nTrace;
  double newAvgDuty  = 100.0 * newDutySum / (double)nTrace;
  AssertCond(newAvgDuty < origAvgDuty - 30.0, "substantial duty-cycle reduction on Me trace");

  /* Emit captured [CSM-POWER] lines for Python restart_power.py regex check */
  size_t csmPowerLogCount = 0;
  for (size_t i = 0; i < gLogCount; i++) {{
    if (strncmp(gLogLines[i], "[CSM-POWER] seq=", 16) == 0) {{
      csmPowerLogCount++;
      printf("LOG:%s", gLogLines[i]);
    }}
  }}
  AssertCond(csmPowerLogCount >= 90, "expected >= 90 logged [CSM-POWER] samples");

  /* === Scenario 2: Full temperature sweep, 4.0 C hysteresis & strict dominance === */
  for (int stopped = 0; stopped <= 1; stopped++) {{
    UINT64 cur = 0, orig = 0;
    for (UINT16 hot = 680; hot <= 980; hot++) {{
      cur  = ComputeThermalWorkloadDelay(cur, hot, stopped ? TRUE : FALSE);
      orig = OriginalDelay(orig, hot);
      AssertCond(cur >= orig, "rising sweep strict dominance");
    }}
    AssertCond(cur == 160000ULL, "reached max tier 160000");
    /* Jitter test at every tier boundary (no oscillation!) */
    UINT16 thresholds[4] = {{ 920, 880, 830, 780 }};
    UINT64 delays[4]     = {{ 160000ULL, 100000ULL, 40000ULL, 20000ULL }};
    for (int t = 0; t < 4; t++) {{
      UINT16 edge = (UINT16)(thresholds[t] - (stopped ? 40u : 0u));
      UINT64 d = ComputeThermalWorkloadDelay(0, edge, stopped ? TRUE : FALSE);
      AssertCond(d == delays[t], "exact upward threshold engagement");
      /* Drop 3.9 C below edge -> MUST hold */
      d = ComputeThermalWorkloadDelay(d, (UINT16)(edge - 39u), stopped ? TRUE : FALSE);
      AssertCond(d == delays[t], "must hold inside 4.0 C hysteresis band");
      /* Drop 4.0 C below edge -> steps down cleanly */
      d = ComputeThermalWorkloadDelay(d, (UINT16)(edge - 40u), stopped ? TRUE : FALSE);
      AssertCond(d < delays[t], "steps down at exact 4.0 C cooldown");
    }}
    /* Monotonic falling sweep */
    UINT64 prev = 160000ULL;
    for (UINT16 hot = 980; hot >= 680; hot--) {{
      UINT64 next = ComputeThermalWorkloadDelay(prev, hot, stopped ? TRUE : FALSE);
      AssertCond(next <= prev, "monotonic cooldown");
      prev = next;
    }}
    AssertCond(prev == 0ULL, "returns to 0 at 68.0 C");
  }}

  /* === Scenario 3: Telemetry loss & invalid telemetry fail-safe === */
  /* 3a: Hot -> sudden loss holds 160000, zero SMC writes/closes */
  ResetSim(&H, &M, BiosRom);
  gEl2.Hot = 930; gEl2.Rpm0 = 1400; gEl2.Rpm1 = 1500;
  PollLegacyPower(&H, gNowNs);
  AssertCond(H.PowerDelay == 160000ULL, "engaged 160000");
  gNowNs += 2100000000ULL;
  gEl2.ForcePowerNoAck = TRUE;
  UINT32 closeBefore = gEl2.OpCloseCalls;
  PollLegacyPower(&H, gNowNs);
  AssertCond(H.PowerDelay == 160000ULL, "holds 160000 on telemetry loss");
  AssertCond(gEl2.OpCloseCalls == closeBefore, "no SMC close on invalid telemetry");

  /* 3b: Cool -> 1 transient miss stays 0 -> 2nd miss engages 40000 fail-safe + creates timer */
  ResetSim(&H, &M, BiosRom);
  gEl2.Hot = 650; gEl2.Rpm0 = 1200; gEl2.Rpm1 = 1200;
  PollLegacyPower(&H, gNowNs);
  AssertCond(H.PowerDelay == 0ULL && H.PowerTimer == NULL, "cool start unthrottled");
  gNowNs += 2100000000ULL;
  gEl2.Valid = 0; gEl2.Hot = 0;
  PollLegacyPower(&H, gNowNs);
  AssertCond(H.PowerDelay == 0ULL && H.PowerInvalidStreak == 1u, "single miss no false alarm");
  gNowNs += 2100000000ULL;
  PollLegacyPower(&H, gNowNs);
  AssertCond(H.PowerDelay == 40000ULL && H.PowerInvalidStreak == 2u, "2nd miss engages 4ms fail-safe");
  AssertCond(H.PowerTimer != NULL, "fail-safe creates PowerTimer outside HotValid");
  /* Telemetry recovers cool -> clears fail-safe */
  gNowNs += 2100000000ULL;
  gEl2.Valid = 0x3FFu; gEl2.Hot = 650;
  PollLegacyPower(&H, gNowNs);
  AssertCond(H.PowerInvalidStreak == 0u && H.PowerDelay == 0ULL, "recovery clears fail-safe");

  /* 3c: Invalid fan bits (BIT6/BIT7 clear, Rpm=0) do NOT falsely add 4.0 C margin */
  ResetSim(&H, &M, BiosRom);
  gEl2.Valid = BIT4; gEl2.Hot = 750; gEl2.Rpm0 = 0; gEl2.Rpm1 = 0;
  PollLegacyPower(&H, gNowNs);
  AssertCond(H.PowerDelay == 0ULL, "invalid fan bits use base curve, not stopped-fan margin");
  gNowNs += 2100000000ULL;
  gEl2.Hot = 780;
  PollLegacyPower(&H, gNowNs);
  AssertCond(H.PowerDelay == 20000ULL, "base curve engages at 78.0 C without fan bits");

  /* === Scenario 4: EFI timer safety & clock refresh === */
  ResetSim(&H, &M, BiosRom);
  gSetTimerFail = TRUE;
  gEl2.Hot = 860; gEl2.Rpm0 = 1500; gEl2.Rpm1 = 1500;
  PollLegacyPower(&H, gNowNs);
  AssertCond(H.PowerTimer == NULL && gCreateCalls == 1 && gCloseCalls == 1,
             "SetTimer failure closes and clears leaked timer handle");

  gSetTimerFail = FALSE;
  gTimerSignaled = FALSE;
  gNowNs += 2100000000ULL;
  PollLegacyPower(&H, gNowNs);
  AssertCond(H.PowerTimer != NULL && !H.PowerTimerReady, "timer created, awaiting first fire");
  gNowNs += 5000000ULL;
  PollLegacyPower(&H, gNowNs);
  AssertCond(gWaitCalls == 0 && !H.PowerTimerReady, "unfired timer never sleeps");

  gTimerSignaled = TRUE;
  gIrqEnabled = FALSE;
  PollLegacyPower(&H, gNowNs);
  AssertCond(gWaitCalls == 0, "disabled IRQs never sleep");

  gIrqEnabled = TRUE;
  UINT64 beforeWait = gNowNs;
  PollLegacyPower(&H, gNowNs);
  AssertCond(gWaitCalls == 2 && H.PowerTimerReady, "early IRQ and timer completion both observed");
  AssertCond(M.LastPollNs == beforeWait + H.PowerDelay * 100ULL, "LastPollNs refreshed on wake");

  /* === Scenario 5: Reliable return to SMC on EVERY path === */
  /* 5a: '|' manual release closes SMC permanently while keeping active PowerDelay sleep */
  ResetSim(&H, &M, BiosRom);
  gEl2.Hot = 900; gEl2.Rpm0 = 1400; gEl2.Rpm1 = 1400;
  PollLegacyPower(&H, gNowNs);
  AssertCond(H.PowerSessionOpen && gEl2.SessionOpen && H.PowerDelay == 100000ULL, "session open + hot");
  RunPatchedPipeHandler(&H, L'|');
  AssertCond(H.PowerReleased && !H.PowerSessionOpen && !gEl2.SessionOpen && gEl2.OpCloseCalls == 1,
             "| releases SMC immediately");
  UINT32 powerBefore = gEl2.OpPowerCalls;
  UINT32 waitsBefore = gWaitCalls;
  gNowNs += 10000000000ULL;
  PollLegacyPower(&H, gNowNs);
  AssertCond(gEl2.OpPowerCalls == powerBefore && !gEl2.SessionOpen,
             "PollLegacyPower never re-opens SMC after |");
  AssertCond(gWaitCalls == waitsBefore + 2, "active thermal delay still executes after |");
  CloseLegacyPower(&H);
  AssertCond(gEl2.OpCloseCalls == 1 && H.PowerTimer == NULL,
             "CloseLegacyPower is idempotent after acked close and frees timer");

  /* 5b: Fast RestartGuest (< 1s) respects Aura 1s EL2 rate limit (zero mask=0!) */
  ResetSim(&H, &M, BiosRom);
  gEl2.Hot = 840; gEl2.Rpm0 = 1400; gEl2.Rpm1 = 1400;
  PollLegacyPower(&H, gNowNs);
  AssertCond(H.PowerSequence == 2u, "Boot 1 sample");
  gNextExitReason = CSM_EXIT_REBOOT; G9Private = TRUE; gRestartTaken = 0;
  RunPatchedExitFlow(&H, &M, 0);
  AssertCond(gRestartTaken == 1 && gEl2.SessionOpen && H.PowerRepublish,
             "valid guest restart preserves EL2 session and sets PowerRepublish");
  /* Only 300 ms later in Boot 2 -> must NOT call OP_POWER into Aura 1s rate limit */
  gNowNs += 300000000ULL;
  PollLegacyPower(&H, gNowNs);
  AssertCond(gEl2.RateLimitHits == 0 && H.PowerSequence == 2u && H.PowerRepublish,
             "waits past Aura 1s rate limit");
  /* At 1.15 s total -> republishes immediately with full valid mask=3FF */
  gNowNs += 850000000ULL;
  PollLegacyPower(&H, gNowNs);
  AssertCond(gEl2.RateLimitHits == 0 && H.PowerSequence == 4u && !H.PowerRepublish,
             "republishes valid sample immediately at 1.15s without mask=0");
  VerifyG9smAbi(BiosRom, 4u, 0x3FFu);

  AssertCond(gGpuStops == 0, "successful restart retains the GPU");

  /* 5c: TempSave failure during reboot closes SMC BEFORE CpuPause park loop */
  ResetSim(&H, &M, BiosRom);
  gEl2.Hot = 880; gEl2.Rpm0 = 0; gEl2.Rpm1 = 0;
  PollLegacyPower(&H, gNowNs);
  gNextExitReason = CSM_EXIT_REBOOT; G9Private = FALSE; gTempSaveOk = FALSE;
  gCpuPauseHit = 0; gEl2OpenAtCpuPause = TRUE;
  RunPatchedExitFlow(&H, &M, 0);
  AssertCond(gCpuPauseHit == 1 && !gEl2OpenAtCpuPause && !gEl2.SessionOpen,
             "TempSave failure closes SMC before entering CpuPause loop");

  AssertCond(gGpuStops == HAS_AGX, "TempSave failure powers off an attached GPU before parking");

  /* 5d: Terminal shutdown closes SMC BEFORE TempSave */
  ResetSim(&H, &M, BiosRom);
  gEl2.Hot = 880; gEl2.Rpm0 = 1400; gEl2.Rpm1 = 1400;
  PollLegacyPower(&H, gNowNs);
  gNextExitReason = CSM_EXIT_SHUTDOWN; G9Private = FALSE; gTempSaveOk = TRUE;
  gTempSaveCalls = 0; gEl2OpenDuringTempSave = TRUE;
  RunPatchedExitFlow(&H, &M, 0);
  AssertCond(gTempSaveCalls == 1 && !gEl2OpenDuringTempSave && !gEl2.SessionOpen,
             "terminal shutdown closes SMC before TempSave");

  /* 5e: Exhausted restarts (RestartCount == 6) closes SMC BEFORE TempSave */
  ResetSim(&H, &M, BiosRom);
  gEl2.Hot = 880; gEl2.Rpm0 = 1400; gEl2.Rpm1 = 1400;
  PollLegacyPower(&H, gNowNs);
  gNextExitReason = CSM_EXIT_REBOOT; G9Private = FALSE; gTempSaveOk = TRUE;
  gTempSaveCalls = 0; gEl2OpenDuringTempSave = TRUE;
  RunPatchedExitFlow(&H, &M, 6u);
  AssertCond(gTempSaveCalls == 1 && !gEl2OpenDuringTempSave && !gEl2.SessionOpen,
             "exhausted restart count closes SMC before TempSave");

  /* 5f: Unacked close leaves PowerSessionOpen=TRUE so final exit retries */
  ResetSim(&H, &M, BiosRom);
  gEl2.Hot = 880; gEl2.Rpm0 = 1400; gEl2.Rpm1 = 1400;
  PollLegacyPower(&H, gNowNs);
  gEl2.ForceCloseNoAck = TRUE;
  CloseLegacyPower(&H);
  AssertCond(H.PowerSessionOpen && gEl2.OpCloseCalls == 1, "unacked close keeps PowerSessionOpen");
  gEl2.ForceCloseNoAck = FALSE;
  CloseLegacyPower(&H);
  AssertCond(!H.PowerSessionOpen && !gEl2.SessionOpen && gEl2.OpCloseCalls == 2,
             "subsequent CloseLegacyPower retries and succeeds");

  printf("METRICS:first_orig=%" PRIu64 " first_new=%" PRIu64
         " peak_orig=%" PRIu64 " peak_new=%" PRIu64
         " avg_duty_orig=%.2f avg_duty_new=%.2f logs=%zu\\n",
         firstThrottleSeqOrig, firstThrottleSeqNew,
         peakDelayOrig, peakDelayNew,
         origAvgDuty, newAvgDuty, csmPowerLogCount);
  return 0;
}}
"""


def test_patcher_cli(sources: list[Path], work: Path) -> tuple[dict, str]:
    results: list[dict] = []
    first_patched_text = ""

    for idx, src in enumerate(sources):
        label = f"{src.parent.parent.name}/{src.name}"
        copy = work / f"copy_{idx}.c"
        shutil.copyfile(src, copy)
        copy.chmod(0o640)
        orig_sha = sha256_file(copy)

        # 1. --check must pass without modifying bytes
        chk = run_patcher("--check", str(copy))
        if chk.returncode != 0 or sha256_file(copy) != orig_sha:
            raise RuntimeError(f"--check failed on {label}: rc={chk.returncode} err={chk.stderr}")

        # 2. In-place patch must succeed and preserve permissions
        pat = run_patcher(str(copy))
        if pat.returncode != 0:
            raise RuntimeError(f"in-place patch failed on {label}: rc={pat.returncode} err={pat.stderr}")
        patched_sha = sha256_file(copy)
        if patched_sha == orig_sha:
            raise RuntimeError(f"in-place patch was a no-op on {label}")
        if (os.stat(copy).st_mode & 0o777) != 0o640:
            raise RuntimeError(f"file permissions not preserved on {label}")

        # 3. Re-running without --allow-already-patched must exit 2 and keep bytes unchanged
        rep = run_patcher(str(copy))
        if rep.returncode != 2 or sha256_file(copy) != patched_sha:
            raise RuntimeError(f"already-patched check failed on {label}: rc={rep.returncode}")

        # 4. --allow-already-patched must exit 0 and keep bytes unchanged
        ok_rep = run_patcher("--allow-already-patched", str(copy))
        if ok_rep.returncode != 0 or sha256_file(copy) != patched_sha:
            raise RuntimeError(f"--allow-already-patched failed on {label}: rc={ok_rep.returncode}")

        if idx == 0:
            first_patched_text = copy.read_text(encoding="utf-8")

        results.append({
            "label": label,
            "orig_sha256": orig_sha,
            "patched_sha256": patched_sha,
            "check_pass": True,
            "in_place_pass": True,
            "idempotency_guard_pass": True,
        })

    # Negative / fail-closed tests using a copy of sources[0]
    neg: dict[str, bool] = {}

    # --output writes new file and refuses overwrite
    out_in = work / "out_in.c"
    out_dst = work / "out_dst.c"
    shutil.copyfile(sources[0], out_in)
    r_out = run_patcher(str(out_in), "--output", str(out_dst))
    r_out_dup = run_patcher(str(out_in), "--output", str(out_dst))
    neg["output_mode_and_no_overwrite"] = (
        r_out.returncode == 0
        and out_dst.is_file()
        and sha256_file(out_in) == sha256_file(sources[0])
        and r_out_dup.returncode == 1
    )

    # Symlink refusal
    sym_target = work / "sym_target.c"
    sym_link = work / "sym_link.c"
    shutil.copyfile(sources[0], sym_target)
    sym_link.symlink_to(sym_target)
    r_sym = run_patcher(str(sym_link))
    neg["refuses_symlink"] = r_sym.returncode == 1 and sha256_file(sym_target) == sha256_file(sources[0])

    # CRLF refusal
    crlf_copy = work / "crlf.c"
    crlf_bytes = sources[0].read_bytes().replace(b"\n", b"\r\n")
    crlf_copy.write_bytes(crlf_bytes)
    r_crlf = run_patcher(str(crlf_copy))
    neg["refuses_crlf"] = r_crlf.returncode == 1 and crlf_copy.read_bytes() == crlf_bytes

    # Drifted anchor refusal (file untouched)
    drift_copy = work / "drifted.c"
    drift_text = sources[0].read_text("utf-8").replace("H->PowerDelay = 100000;", "H->PowerDelay = 999999;", 1)
    drift_copy.write_text(drift_text, encoding="utf-8")
    r_drift = run_patcher(str(drift_copy))
    neg["refuses_drifted_anchor"] = r_drift.returncode == 1 and drift_copy.read_text("utf-8") == drift_text

    # Two-phase batch atomicity: 1 valid + 1 drifted -> NEITHER file modified
    batch_ok = work / "batch_ok.c"
    shutil.copyfile(sources[0], batch_ok)
    r_batch = run_patcher(str(batch_ok), str(drift_copy))
    neg["batch_two_phase_atomic"] = (
        r_batch.returncode == 1 and sha256_file(batch_ok) == sha256_file(sources[0])
    )

    if not all(neg.values()):
        raise RuntimeError(f"negative safety checks failed: {neg}")

    return {"targets": results, "negative_checks": neg}, first_patched_text


def run_compiled_c_e2e(patched_text: str, work: Path) -> dict:
    harness_c = work / "cooling_e2e_harness.c"
    harness_bin = work / "cooling_e2e_harness"
    harness_c.write_text(build_c_harness(patched_text), encoding="utf-8")

    cc_ver = subprocess.check_output(["cc", "--version"], text=True).splitlines()[0]
    comp = subprocess.run(
        ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", str(harness_c), "-o", str(harness_bin)],
        text=True,
        capture_output=True,
        check=False,
    )
    if comp.returncode != 0:
        raise RuntimeError(f"C compilation failed:\n{comp.stderr}")

    run = subprocess.run([str(harness_bin)], text=True, capture_output=True, check=False)
    if run.returncode != 0:
        raise RuntimeError(f"C E2E harness failed (rc={run.returncode}):\n{run.stderr}\n{run.stdout}")

    csm_logs = [line[4:] for line in run.stdout.splitlines() if line.startswith("LOG:")]
    if not csm_logs:
        raise RuntimeError("no [CSM-POWER] logs emitted by C harness")
    regex_failures = [line for line in csm_logs if not RESTART_POWER_SAMPLE_RE.search(line)]
    if regex_failures:
        raise RuntimeError(f"restart_power.py regex mismatch: {regex_failures[:3]}")

    metrics_line = next((line[8:] for line in run.stdout.splitlines() if line.startswith("METRICS:")), "")
    if not metrics_line:
        raise RuntimeError("missing METRICS line from C harness")
    metrics = dict(item.split("=", 1) for item in metrics_line.split())

    return {
        "compiler": cc_ver,
        "compile_flags": ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O2"],
        "scenarios_passed": [
            "me_agxdrawme_97sample_thermal_replay",
            "temperature_sweep_hysteresis_and_strict_dominance",
            "telemetry_loss_and_invalid_fan_failsafe",
            "efi_timer_safety_and_clock_refresh",
            "reliable_smc_return_across_all_exit_and_release_paths",
        ],
        "restart_power_regex_checked_lines": len(csm_logs),
        "restart_power_regex_all_matched": True,
        "me_replay_metrics": {
            "first_throttle_seq_orig": int(metrics["first_orig"]),
            "first_throttle_seq_patched": int(metrics["first_new"]),
            "peak_guard_100ns_orig": int(metrics["peak_orig"]),
            "peak_guard_100ns_patched": int(metrics["peak_new"]),
            "avg_active_duty_pct_orig": float(metrics["avg_duty_orig"]),
            "avg_active_duty_pct_patched": float(metrics["avg_duty_new"]),
        },
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "sources",
        nargs="+",
        type=Path,
        help="read-only reference AuroraCsmUefiHost.c file(s) (copied to temp before testing)",
    )
    parser.add_argument(
        "--artifact",
        type=Path,
        help="write verifiable JSON E2E report to this path",
    )
    parser.add_argument("--source", type=Path, required=True, help="verified Mu Win9x export")
    args = parser.parse_args(argv)
    global PATCHER
    sys.path.insert(0, str(HERE.parents[1] / "win9x"))
    from volatile import TOOLS, verify
    source = args.source.resolve()
    verify(source, json.loads((source / "source.json").read_bytes())["guest"])
    PATCHER = source / TOOLS / "patch_cooling.py"

    for src in args.sources:
        if not src.is_file():
            parser.error(f"missing source file: {src}")

    with tempfile.TemporaryDirectory(prefix="glass9x-cooling-e2e-") as tmp:
        work = Path(tmp)
        cli_report, patched_text = test_patcher_cli(args.sources, work)
        c_report = run_compiled_c_e2e(patched_text, work)

    artifact = {
        "schema": "glass9x.cooling.e2e.v1",
        "status": "PASS",
        "patcher_sha256": sha256_file(PATCHER),
        "verifier_sha256": sha256_file(Path(__file__).resolve()),
        "patcher_cli": cli_report,
        "compiled_c_e2e": c_report,
    }

    encoded = json.dumps(artifact, indent=2) + "\n"
    if args.artifact is not None:
        args.artifact.parent.mkdir(parents=True, exist_ok=True)
        args.artifact.write_text(encoded, encoding="utf-8")
        print(f"ARTIFACT {args.artifact} sha256={hashlib.sha256(encoded.encode('utf-8')).hexdigest()}")
    print(encoded, end="")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
