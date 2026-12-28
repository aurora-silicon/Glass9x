#!/usr/bin/env python3
"""Repeatable isolated E2E verifier for Glass9x Win9x USB (G9XUSB.EXE).

Audits the cross-built PE32 binary (headers, Win95/98/Me export allow-list,
i486-only ISA, zero PCI/USB/storage port I/O, reproducible SHA-256) and executes
10 end-to-end Win95/98SE/Me + hotplug scenarios directly against g9xusb.c via a
simulated Win32/registry/BIOS-memory harness, emitting a verifiable JSON report.
"""

import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

DIR = Path(__file__).resolve().parent
SRC = DIR / "g9xusb.c"

# Strict allow-list of ANSI exports present on Windows 95 RTM/OSR2, 98 FE/SE, and Me.
WIN95_EXPORTS = {
    "ADVAPI32.dll": {
        "RegCloseKey",
        "RegEnumKeyExA",
        "RegOpenKeyExA",
        "RegQueryValueExA",
    },
    "GDI32.dll": {
        "CreateSolidBrush",
        "DeleteObject",
        "GetStockObject",
        "SelectObject",
        "SetBkMode",
        "SetTextColor",
    },
    "KERNEL32.dll": {
        "CloseHandle",
        "CreateFileA",
        "CreateMutexA",
        "ExitProcess",
        "FlushFileBuffers",
        "GetCommandLineA",
        "GetFileAttributesA",
        "GetLastError",
        "GetModuleHandleA",
        "GetProcAddress",
        "GetSystemDirectoryA",
        "GetTickCount",
        "GetVersionExA",
        "GetWindowsDirectoryA",
        "IsBadReadPtr",
        "WriteFile",
    },
    "USER32.dll": {
        "AdjustWindowRectEx",
        "BeginPaint",
        "CreateWindowExA",
        "DefWindowProcA",
        "DestroyWindow",
        "DispatchMessageA",
        "DrawTextA",
        "EndPaint",
        "FillRect",
        "FrameRect",
        "GetClientRect",
        "GetKeyboardType",
        "GetMessageA",
        "GetSystemMetrics",
        "InvalidateRect",
        "KillTimer",
        "LoadCursorA",
        "LoadIconA",
        "MessageBoxA",
        "PeekMessageA",
        "PostMessageA",
        "PostQuitMessage",
        "PtInRect",
        "RegisterClassA",
        "ReleaseCapture",
        "SetCapture",
        "SetTimer",
        "ShowWindow",
        "TranslateMessage",
        "UpdateWindow",
    },
}

E2E_HARNESS_C = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* Minimal Win32 ABI shim for isolated host E2E simulation of g9xusb.c */
typedef uint8_t  BYTE;
typedef uint16_t WORD;
typedef uint32_t DWORD;
typedef int32_t  LONG;
typedef uint32_t UINT;
typedef int      BOOL;
typedef void    *HANDLE;
typedef void    *HKEY;
typedef BYTE    *LPBYTE;
typedef uintptr_t UINT_PTR;

#define TRUE 1
#define FALSE 0
#define ERROR_SUCCESS 0L
#define ERROR_FILE_NOT_FOUND 2L
#define ERROR_NO_MORE_ITEMS 259L
#define KEY_READ 0x20019u
#define REG_SZ 1u
#define REG_BINARY 3u
#define REG_DWORD 4u
#define REG_MULTI_SZ 7u
#define VER_PLATFORM_WIN32_WINDOWS 1u
#define VER_PLATFORM_WIN32_NT 2u
#define SM_MOUSEPRESENT 19
#define SM_CMOUSEBUTTONS 43
#define SM_CLEANBOOT 67
#define SM_MOUSEWHEELPRESENT 75

#define HKEY_LOCAL_MACHINE ((HKEY)(uintptr_t)0x80000002u)
#define HKEY_DYN_DATA      ((HKEY)(uintptr_t)0x80000006u)

typedef struct {
    DWORD dwOSVersionInfoSize;
    DWORD dwMajorVersion;
    DWORD dwMinorVersion;
    DWORD dwBuildNumber;
    DWORD dwPlatformId;
    char  szCSDVersion[128];
} OSVERSIONINFOA;

/* Simulated guest state */
typedef struct {
    HKEY   root;
    char   path[288];
    char   name[64];
    DWORD  type;
    BYTE   data[384];
    DWORD  len;
} SimRegVal;

typedef struct {
    HKEY   root;
    char   path[288];
} SimRegKey;

#define MAX_SIM_KEYS  256
#define MAX_SIM_VALS  1024
#define MAX_SIM_FILES 64
#define MAX_SIM_HANDLES 64

static OSVERSIONINFOA g_sim_os;
static int   g_sim_safe_mode = 0;
static int   g_sim_kbd_type = 4;
static int   g_sim_mouse_present = 1;
static int   g_sim_mouse_buttons = 2;
static int   g_sim_mouse_wheel = 0;
static int   g_sim_aurora_fw = 1;
static char  g_sim_windir[128] = "C:\\WINDOWS";
static char  g_sim_sysdir[128] = "C:\\WINDOWS\\SYSTEM";

static SimRegKey g_keys[MAX_SIM_KEYS];
static int       g_key_count = 0;
static SimRegVal g_vals[MAX_SIM_VALS];
static int       g_val_count = 0;
static char      g_files[MAX_SIM_FILES][256];
static int       g_file_count = 0;

static char  g_serial_cap[16384];
static DWORD g_serial_len = 0;
static char  g_last_report_path[256];
static char  g_last_report_data[8192];
static DWORD g_last_report_len = 0;

static int sim_ieq(const char *a, const char *b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

static void sim_reset(void) {
    memset(&g_sim_os, 0, sizeof(g_sim_os));
    g_sim_os.dwOSVersionInfoSize = sizeof(g_sim_os);
    g_sim_os.dwPlatformId = VER_PLATFORM_WIN32_WINDOWS;
    g_sim_os.dwMajorVersion = 4;
    g_sim_os.dwMinorVersion = 10;
    g_sim_os.dwBuildNumber = 0x040A08AEu; /* 2222 Win98 SE */
    g_sim_safe_mode = 0;
    g_sim_kbd_type = 4;
    g_sim_mouse_present = 1;
    g_sim_mouse_buttons = 2;
    g_sim_mouse_wheel = 0;
    g_sim_aurora_fw = 1;
    g_key_count = 0;
    g_val_count = 0;
    g_file_count = 0;
    g_serial_len = 0;
    g_serial_cap[0] = '\0';
    g_last_report_path[0] = '\0';
    g_last_report_data[0] = '\0';
    g_last_report_len = 0;
}

static void sim_add_file(const char *p) {
    if (g_file_count < MAX_SIM_FILES) {
        strncpy(g_files[g_file_count], p, sizeof(g_files[0]) - 1);
        g_files[g_file_count][sizeof(g_files[0]) - 1] = '\0';
        g_file_count++;
    }
}

static void sim_add_win98_usb_stack_files(void) {
    sim_add_file("C:\\WINDOWS\\SYSTEM\\VMM32\\NTKERN.VXD");
    sim_add_file("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\UHCD.SYS");
    sim_add_file("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\USBD.SYS");
    sim_add_file("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\USBHUB.SYS");
    sim_add_file("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\HIDUSB.SYS");
    sim_add_file("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\HIDCLASS.SYS");
    sim_add_file("C:\\WINDOWS\\SYSTEM\\KBDHID.VXD");
    sim_add_file("C:\\WINDOWS\\SYSTEM\\MOUHID.VXD");
}

static void sim_add_key(HKEY root, const char *path) {
    for (int i = 0; i < g_key_count; i++) {
        if (g_keys[i].root == root && sim_ieq(g_keys[i].path, path)) return;
    }
    if (g_key_count < MAX_SIM_KEYS) {
        g_keys[g_key_count].root = root;
        strncpy(g_keys[g_key_count].path, path, sizeof(g_keys[0].path) - 1);
        g_keys[g_key_count].path[sizeof(g_keys[0].path) - 1] = '\0';
        g_key_count++;
    }
}

static void sim_set_sz(HKEY root, const char *path, const char *name, const char *val) {
    sim_add_key(root, path);
    if (g_val_count < MAX_SIM_VALS) {
        SimRegVal *v = &g_vals[g_val_count++];
        v->root = root;
        strncpy(v->path, path, sizeof(v->path) - 1);
        strncpy(v->name, name, sizeof(v->name) - 1);
        v->type = REG_SZ;
        size_t n = strlen(val) + 1;
        if (n > sizeof(v->data)) n = sizeof(v->data);
        memcpy(v->data, val, n);
        v->data[sizeof(v->data) - 1] = '\0';
        v->len = (DWORD)n;
    }
}

static void sim_set_bin4(HKEY root, const char *path, const char *name, DWORD val) {
    sim_add_key(root, path);
    if (g_val_count < MAX_SIM_VALS) {
        SimRegVal *v = &g_vals[g_val_count++];
        v->root = root;
        strncpy(v->path, path, sizeof(v->path) - 1);
        strncpy(v->name, name, sizeof(v->name) - 1);
        v->type = REG_BINARY;
        v->data[0] = (BYTE)(val & 0xFFu);
        v->data[1] = (BYTE)((val >> 8) & 0xFFu);
        v->data[2] = (BYTE)((val >> 16) & 0xFFu);
        v->data[3] = (BYTE)((val >> 24) & 0xFFu);
        v->len = 4;
    }
}

static void sim_add_dyn_node(const char *handle, const char *hwkey, DWORD status, DWORD problem) {
    char p[288];
    sim_add_key(HKEY_DYN_DATA, "Config Manager\\Enum");
    snprintf(p, sizeof(p), "Config Manager\\Enum\\%s", handle);
    sim_set_sz(HKEY_DYN_DATA, p, "HardWareKey", hwkey);
    sim_set_bin4(HKEY_DYN_DATA, p, "Status", status);
    sim_set_bin4(HKEY_DYN_DATA, p, "Problem", problem);
}

static void sim_add_enum(const char *hwkey, const char *cls, const char *drv,
                         const char *hwid, const char *compid) {
    char p[288];
    snprintf(p, sizeof(p), "Enum\\%s", hwkey);
    sim_add_key(HKEY_LOCAL_MACHINE, p);
    if (cls)    sim_set_sz(HKEY_LOCAL_MACHINE, p, "Class", cls);
    if (drv)    sim_set_sz(HKEY_LOCAL_MACHINE, p, "Driver", drv);
    if (hwid)   sim_set_sz(HKEY_LOCAL_MACHINE, p, "HardwareID", hwid);
    if (compid) sim_set_sz(HKEY_LOCAL_MACHINE, p, "CompatibleIDs", compid);
}

static void sim_add_class(const char *drv_rel, const char *inf, const char *ntmp,
                          const char *devl, const char *mdrv) {
    char p[288];
    snprintf(p, sizeof(p), "System\\CurrentControlSet\\Services\\Class\\%s", drv_rel);
    sim_add_key(HKEY_LOCAL_MACHINE, p);
    if (inf)  sim_set_sz(HKEY_LOCAL_MACHINE, p, "InfPath", inf);
    if (ntmp) sim_set_sz(HKEY_LOCAL_MACHINE, p, "NTMPDriver", ntmp);
    if (devl) sim_set_sz(HKEY_LOCAL_MACHINE, p, "DevLoader", devl);
    if (mdrv) sim_set_sz(HKEY_LOCAL_MACHINE, p, "MouseDriver", mdrv);
}

/* Win32 API implementations backing g9xusb.c */
static int g9_e2e_read_bios(DWORD addr, BYTE *dst, DWORD len) {
    memset(dst, 0, len);
    if (!g_sim_aurora_fw) return 1;
    if (addr == 0x000C0000u && len >= 64u) {
        dst[0] = 0x55u; dst[1] = 0xAAu;
        dst[0x18] = 0x38u; dst[0x19] = 0x00u;
        memcpy(dst + 0x1A, "Aurora CSM V", 12);
        memcpy(dst + 0x38, "PCIR", 4);
        dst[0x3C] = 0x34u; dst[0x3D] = 0x12u; dst[0x3E] = 0x11u; dst[0x3F] = 0x11u;
        return 1;
    }
    if (addr == 0x000E0000u && len >= 36u) {
        memcpy(dst, "RSD PTR ", 8);
        memcpy(dst + 9, "AURORA", 6);
        dst[15] = 0; /* rev 1 */
        BYTE sum = 0;
        for (int i = 0; i < 20; i++) sum = (BYTE)(sum + dst[i]);
        dst[8] = (BYTE)(0u - sum);
        return 1;
    }
    if (addr == 0x000FE000u && len >= 32u) {
        memcpy(dst, "Aurora CSM Legacy BIOS", 22);
        return 1;
    }
    return 0;
}

static void g9_e2e_serial_byte(BYTE ch) {
    if (g_serial_len + 1u < sizeof(g_serial_cap)) {
        g_serial_cap[g_serial_len++] = (char)ch;
        g_serial_cap[g_serial_len] = '\0';
    }
}

static int g9_e2e_file_exists(const char *path) {
    for (int i = 0; i < g_file_count; i++) {
        if (sim_ieq(g_files[i], path)) return 1;
    }
    return 0;
}

static int g9_e2e_write_file(const char *path, const char *data, DWORD len) {
    strncpy(g_last_report_path, path, sizeof(g_last_report_path) - 1);
    if (len >= sizeof(g_last_report_data)) return 0;
    memcpy(g_last_report_data, data, len);
    g_last_report_data[len] = '\0';
    g_last_report_len = len;
    return 1;
}

static BOOL GetVersionExA(OSVERSIONINFOA *v) { *v = g_sim_os; return TRUE; }
static int  GetSystemMetrics(int idx) {
    if (idx == SM_CLEANBOOT) return g_sim_safe_mode;
    if (idx == SM_MOUSEPRESENT) return g_sim_mouse_present;
    if (idx == SM_CMOUSEBUTTONS) return g_sim_mouse_buttons;
    if (idx == SM_MOUSEWHEELPRESENT) return g_sim_mouse_wheel;
    return 0;
}
static int  GetKeyboardType(int idx) { return (idx == 0) ? g_sim_kbd_type : 0; }
static UINT GetWindowsDirectoryA(char *buf, UINT sz) {
    strncpy(buf, g_sim_windir, sz - 1); buf[sz - 1] = '\0'; return (UINT)strlen(buf);
}
static UINT GetSystemDirectoryA(char *buf, UINT sz) {
    strncpy(buf, g_sim_sysdir, sz - 1); buf[sz - 1] = '\0'; return (UINT)strlen(buf);
}

typedef struct { int used; HKEY root; char path[288]; } OpenKey;
static OpenKey g_open[MAX_SIM_HANDLES];

static LONG RegOpenKeyExA(HKEY root, const char *sub, DWORD opt, DWORD sam, HKEY *out) {
    (void)opt; (void)sam;
    char full[288];
    if (root == HKEY_LOCAL_MACHINE || root == HKEY_DYN_DATA) {
        strncpy(full, sub, sizeof(full) - 1); full[sizeof(full) - 1] = '\0';
    } else {
        OpenKey *par = (OpenKey *)root;
        root = par->root;
        snprintf(full, sizeof(full), "%s\\%s", par->path, sub);
    }
    int found = 0;
    for (int i = 0; i < g_key_count; i++) {
        if (g_keys[i].root == root && sim_ieq(g_keys[i].path, full)) { found = 1; break; }
    }
    if (!found) return ERROR_FILE_NOT_FOUND;
    for (int i = 0; i < MAX_SIM_HANDLES; i++) {
        if (!g_open[i].used) {
            g_open[i].used = 1;
            g_open[i].root = root;
            strncpy(g_open[i].path, full, sizeof(g_open[i].path) - 1);
            *out = (HKEY)&g_open[i];
            return ERROR_SUCCESS;
        }
    }
    return ERROR_FILE_NOT_FOUND;
}

static LONG RegCloseKey(HKEY k) {
    OpenKey *o = (OpenKey *)k;
    if (o) o->used = 0;
    return ERROR_SUCCESS;
}

static LONG RegQueryValueExA(HKEY k, const char *name, DWORD *rsv, DWORD *type, LPBYTE data, DWORD *sz) {
    (void)rsv;
    OpenKey *o = (OpenKey *)k;
    for (int i = 0; i < g_val_count; i++) {
        if (g_vals[i].root == o->root && sim_ieq(g_vals[i].path, o->path) && sim_ieq(g_vals[i].name, name)) {
            if (type) *type = g_vals[i].type;
            if (g_vals[i].len > *sz) return 234L;
            memcpy(data, g_vals[i].data, g_vals[i].len);
            *sz = g_vals[i].len;
            return ERROR_SUCCESS;
        }
    }
    return ERROR_FILE_NOT_FOUND;
}

static LONG RegEnumKeyExA(HKEY k, DWORD idx, char *name, DWORD *name_len,
                          DWORD *rsv, char *cls, DWORD *cls_len, void *ft) {
    (void)rsv; (void)cls; (void)cls_len; (void)ft;
    OpenKey *o = (OpenKey *)k;
    size_t plen = strlen(o->path);
    DWORD seen = 0;
    for (int i = 0; i < g_key_count; i++) {
        if (g_keys[i].root != o->root) continue;
        if (strlen(g_keys[i].path) <= plen + 1) continue;
        if (strncasecmp(g_keys[i].path, o->path, plen) != 0) continue;
        if (g_keys[i].path[plen] != '\\') continue;
        const char *rest = g_keys[i].path + plen + 1;
        if (strchr(rest, '\\') != NULL) continue; /* direct children only */
        if (seen == idx) {
            size_t rlen = strlen(rest);
            if (rlen + 1 > *name_len) return 234L;
            memcpy(name, rest, rlen + 1);
            *name_len = (DWORD)rlen;
            return ERROR_SUCCESS;
        }
        seen++;
    }
    return ERROR_NO_MORE_ITEMS;
}

#define G9XUSB_HOST_E2E 1
#include "g9xusb.c"

/* Helpers to populate realistic AuroraCsm J516c baselines */
static void setup_ps2_baseline(void) {
    sim_add_dyn_node("00000010", "ROOT\\*PNP0303\\0000", DN_STARTED, 0);
    sim_add_enum("ROOT\\*PNP0303\\0000", "Keyboard", "Keyboard\\0000", "*PNP0303", "");
    sim_add_dyn_node("00000011", "ROOT\\*PNP0F13\\0000", DN_STARTED, 0);
    sim_add_enum("ROOT\\*PNP0F13\\0000", "Mouse", "Mouse\\0000", "*PNP0F13", "");
    /* Unbound ICH9 AHCI (expected) */
    sim_add_dyn_node("00000012", "PCI\\VEN_8086&DEV_2922&SUBSYS_00000000&REV_02\\BUS_00&DEV_1F&FUNC_02",
                     DN_HAS_PROBLEM, 28);
}

static void setup_auroracsm_uhci_started_empty(void) {
    sim_add_win98_usb_stack_files();
    setup_ps2_baseline();
    sim_add_dyn_node("00000020", "PCI\\VEN_8086&DEV_7020&SUBSYS_00000000&REV_01\\BUS_00&DEV_01&FUNC_02",
                     DN_STARTED, 0);
    sim_add_enum("PCI\\VEN_8086&DEV_7020&SUBSYS_00000000&REV_01\\BUS_00&DEV_01&FUNC_02",
                 "USB", "USB\\0000", "PCI\\VEN_8086&DEV_7020", "PCI\\CC_0C0300");
    sim_add_class("USB\\0000", "USB.INF", "uhcd.sys", "*ntkern", NULL);

    sim_add_dyn_node("00000021", "USB\\ROOT_HUB\\PCI&VEN_8086&DEV_7020&BUS_00&DEV_01&FUNC_02",
                     DN_STARTED, 0);
    sim_add_enum("USB\\ROOT_HUB\\PCI&VEN_8086&DEV_7020&BUS_00&DEV_01&FUNC_02",
                 "USB", "USB\\0001", "USB\\ROOT_HUB", "");
    sim_add_class("USB\\0001", "USB.INF", "usbhub.sys", "*ntkern", NULL);

    sim_add_dyn_node("00000022", "PCI\\VEN_1B36&DEV_000D&SUBSYS_11001AF4&REV_01\\BUS_00&DEV_05&FUNC_00",
                     DN_HAS_PROBLEM, 28);
    sim_add_enum("PCI\\VEN_1B36&DEV_000D&SUBSYS_11001AF4&REV_01\\BUS_00&DEV_05&FUNC_00",
                 "Unknown", "", "PCI\\VEN_1B36&DEV_000D", "PCI\\CC_0C0330");
}

static void add_hid_mouse_a(void) {
    sim_add_dyn_node("00000030", "USB\\VID_046D&PID_C077\\SENSITIVE_SERIAL_ABC123", DN_STARTED, 0);
    sim_add_enum("USB\\VID_046D&PID_C077\\SENSITIVE_SERIAL_ABC123",
                 "HIDClass", "HIDClass\\0000", "USB\\VID_046D&PID_C077",
                 "USB\\Class_03&SubClass_01&Prot_02,USB\\Class_03");
    sim_add_class("HIDClass\\0000", "HIDDEV.INF", "hidusb.sys", "*ntkern", NULL);

    sim_add_dyn_node("00000031", "HID\\VID_046D&PID_C077\\0000", DN_STARTED, 0);
    sim_add_enum("HID\\VID_046D&PID_C077\\0000",
                 "Mouse", "Mouse\\0001", "HID\\VID_046D&PID_C077",
                 "HID_DEVICE_SYSTEM_MOUSE,HID_DEVICE_UP:0001_U:0002");
    sim_add_class("Mouse\\0001", "MSMOUSE.INF", NULL, "*vmouse", "mouhid.vxd");
}

static void add_hid_kbd_a(void) {
    sim_add_dyn_node("00000032", "USB\\VID_045E&PID_0750\\USER_KBD_SERIAL_999", DN_STARTED, 0);
    sim_add_enum("USB\\VID_045E&PID_0750\\USER_KBD_SERIAL_999",
                 "HIDClass", "HIDClass\\0001", "USB\\VID_045E&PID_0750",
                 "USB\\Class_03&SubClass_01&Prot_01,USB\\Class_03");
    sim_add_class("HIDClass\\0001", "HIDDEV.INF", "hidusb.sys", "*ntkern", NULL);

    sim_add_dyn_node("00000033", "HID\\VID_045E&PID_0750\\0000", DN_STARTED, 0);
    sim_add_enum("HID\\VID_045E&PID_0750\\0000",
                 "Keyboard", "Keyboard\\0001", "HID\\VID_045E&PID_0750",
                 "HID_DEVICE_SYSTEM_KEYBOARD,HID_DEVICE_UP:0001_U:0006");
    sim_add_class("Keyboard\\0001", "KEYBOARD.INF", NULL, "kbdhid.vxd", NULL);
}

static void run_probe_cmd(const char *cmdline) {
    ZeroBytes(&g_app, sizeof(g_app));
    ParseCommandLine(&g_app.cfg, cmdline);
    g_app.hotplug_api = "PROBE_ONLY";
    g_app.poll_count = 1;
    g_app.last_event = "PROBE";
    RunUsbProbe(&g_app.cur, &g_app.cfg);
    EmitSerialStart(&g_app.cur, &g_app.cfg);
    EmitSerialSnapshot(&g_app.cur);
    (void)WriteUsbReport(&g_app);
    EmitSerialDone(&g_app.cur);
}

static int has_line(const char *buf, const char *needle) {
    const char *p = strstr(buf, needle);
    if (!p) return 0;
    if (p != buf && p[-1] != '\n') return 0;
    char end = p[strlen(needle)];
    return end == '\0' || end == '\r' || end == '\n';
}

static int assert_no_pii(const char *buf) {
    const char *forbidden[] = {
        "046D", "C077", "045E", "0750", "SENSITIVE", "ABC123", "USER_KBD", "999",
        "1234", "5678", "TESTDISK", "AppleSecret"
    };
    for (size_t i = 0; i < sizeof(forbidden)/sizeof(forbidden[0]); i++) {
        if (strstr(buf, forbidden[i]) != NULL) return 0;
    }
    return 1;
}

static void print_json_escaped(const char *s) {
    putchar('"');
    for (; *s; s++) {
        if (*s == '"') fputs("\\\"", stdout);
        else if (*s == '\\') fputs("\\\\", stdout);
        else if (*s == '\r') fputs("\\r", stdout);
        else if (*s == '\n') fputs("\\n", stdout);
        else putchar(*s);
    }
    putchar('"');
}

static int g_sc_idx = 0;
static int g_all_ok = 1;

static void emit_scenario(const char *id, int ok, const char *tier, const char *reason,
                          const char *detail) {
    if (!ok) g_all_ok = 0;
    if (g_sc_idx++ > 0) fputs(",\n", stdout);
    fputs("    {\"id\": ", stdout); print_json_escaped(id);
    printf(", \"pass\": %s, \"tier\": ", ok ? "true" : "false");
    print_json_escaped(tier ? tier : "");
    fputs(", \"reason\": ", stdout); print_json_escaped(reason ? reason : "");
    fputs(", \"detail\": ", stdout); print_json_escaped(detail ? detail : "");
    fputs(", \"serial_bytes\": ", stdout); printf("%u", g_serial_len);
    fputs(", \"serial_sanitized\": ", stdout); print_json_escaped(g_serial_cap);
    fputs("}", stdout);
}

int main(void) {
    fputs("{\n  \"scenarios\": [\n", stdout);

    /* 1. Win98 SE on J516c AuroraCsm: UHCI+RootHub PnP started, empty ports */
    sim_reset();
    setup_auroracsm_uhci_started_empty();
    run_probe_cmd("G9XUSB.EXE /out:C:\\G9X\\USB01.TXT");
    {
        int ok = g_app.cur.pass == 1 &&
                 has_line(g_last_report_data, "RESULT=PASS") &&
                 has_line(g_last_report_data, "USB_TIER=TIER_1_PNP_HOST_ONLY") &&
                 has_line(g_last_report_data, "PNP_USB_HOST_STARTED=YES") &&
                 has_line(g_last_report_data, "USB_FUNC_ENUM_ACTIVE=NO") &&
                 has_line(g_last_report_data, "USB_CLASS_HID_INPUT_ACTIVE=NO") &&
                 has_line(g_last_report_data, "PCI_UHCI_8086_7020=STARTED") &&
                 has_line(g_last_report_data, "PCI_XHCI_1B36_000D=PROBLEM_28") &&
                 has_line(g_last_report_data, "ACTIVE_INPUT_PATH=PS2_BRIDGE_ONLY") &&
                 has_line(g_last_report_data, "MAC_STORAGE_GUARD=OK_NO_MAC_STORAGE") &&
                 strstr(g_serial_cap, "[G9XUSB] tier TIER_1_PNP_HOST_ONLY") != NULL &&
                 strstr(g_serial_cap, "[G9XUSB] func pnp_host=1 usb_dev_started=0") != NULL &&
                 strstr(g_serial_cap, "[G9XUSB] done") != NULL;
        emit_scenario("win98se_j516c_pnp_host_only", ok, g_app.cur.usb_tier, g_app.cur.reason,
                      "UHCI+RootHub started in PnP, 0 functional devices, PS/2 bridge active");
    }

    /* 2. Strict /require-usb and /require-hid MUST fail when only PnP host started */
    sim_reset();
    setup_auroracsm_uhci_started_empty();
    run_probe_cmd("G9XUSB.EXE /require-usb /out:C:\\G9X\\USB02A.TXT");
    int ok_req_usb = (g_app.cur.pass == 0 &&
                      has_line(g_last_report_data, "RESULT=FAIL") &&
                      has_line(g_last_report_data, "REASON=PNP_HOST_ONLY_NOT_FUNCTIONAL") &&
                      has_line(g_last_report_data, "PNP_USB_HOST_STARTED=YES") &&
                      has_line(g_last_report_data, "USB_FUNC_ENUM_ACTIVE=NO"));
    sim_reset();
    setup_auroracsm_uhci_started_empty();
    run_probe_cmd("G9XUSB.EXE /require-hid /out:C:\\G9X\\USB02B.TXT");
    int ok_req_hid = (g_app.cur.pass == 0 &&
                      has_line(g_last_report_data, "RESULT=FAIL") &&
                      has_line(g_last_report_data, "REASON=NO_USB_HID_CLASS_DEVICE"));
    emit_scenario("strict_require_usb_and_hid_reject_pnp_only", ok_req_usb && ok_req_hid,
                  g_app.cur.usb_tier, g_app.cur.reason,
                  "Distinguishes PnP host startup from functional USB and HID class devices");

    /* 3. Windows Me + historical ghost HKLM\Enum\USB key must not count as live */
    sim_reset();
    g_sim_os.dwMinorVersion = 90;
    g_sim_os.dwBuildNumber = 0x045A0BB8u; /* 3000 WinMe */
    setup_auroracsm_uhci_started_empty();
    sim_add_key(HKEY_LOCAL_MACHINE, "Enum\\USB");
    sim_add_key(HKEY_LOCAL_MACHINE, "Enum\\USB\\ROOT_HUB");
    sim_add_key(HKEY_LOCAL_MACHINE, "Enum\\USB\\VID_046D&PID_C077");
    run_probe_cmd("G9XUSB.EXE /out:C:\\G9X\\USB03.TXT");
    {
        int ok = g_app.cur.pass == 1 &&
                 has_line(g_last_report_data, "OS_EDITION=WINME") &&
                 has_line(g_last_report_data, "USB_DEV_LIVE_COUNT=0") &&
                 has_line(g_last_report_data, "REG_ENUM_USB_HISTORY_COUNT=1") &&
                 has_line(g_last_report_data, "USB_FUNC_ENUM_ACTIVE=NO") &&
                 has_line(g_last_report_data, "USB_TIER=TIER_1_PNP_HOST_ONLY") &&
                 assert_no_pii(g_last_report_data) && assert_no_pii(g_serial_cap);
        emit_scenario("winme_ignores_historical_ghost_enum", ok, g_app.cur.usb_tier, g_app.cur.reason,
                      "WinMe records ghost Enum\\USB history without miscounting as live");
    }

    /* 4. Windows 95 OSR2 stock (no USBSUPP stack; UHCI + xHCI both Code 28) */
    sim_reset();
    g_sim_os.dwMinorVersion = 0;
    g_sim_os.dwBuildNumber = 0x04000457u; /* 1111 Win95 OSR2 */
    strcpy(g_sim_os.szCSDVersion, " B");
    setup_ps2_baseline();
    sim_add_dyn_node("00000020", "PCI\\VEN_8086&DEV_7020&SUBSYS_00000000&REV_01\\BUS_00&DEV_01&FUNC_02",
                     DN_HAS_PROBLEM, 28);
    sim_add_dyn_node("00000022", "PCI\\VEN_1B36&DEV_000D&SUBSYS_11001AF4&REV_01\\BUS_00&DEV_05&FUNC_00",
                     DN_HAS_PROBLEM, 28);
    run_probe_cmd("G9XUSB.EXE /out:C:\\G9X\\USB04.TXT");
    {
        int ok = g_app.cur.pass == 1 &&
                 has_line(g_last_report_data, "OS_EDITION=WIN95_OSR2") &&
                 has_line(g_last_report_data, "STACK_UHCD=ABSENT") &&
                 has_line(g_last_report_data, "PCI_UHCI_8086_7020=PROBLEM_28") &&
                 has_line(g_last_report_data, "USB_TIER=TIER_0_NO_USB_STACK_OR_DISABLED") &&
                 has_line(g_last_report_data, "REASON=USB_DISABLED_OR_NO_WIN95_STACK");
        emit_scenario("win95_osr2_no_usbsupp", ok, g_app.cur.usb_tier, g_app.cur.reason,
                      "Win95 OSR2 without USBSUPP reports TIER_0 cleanly with PS/2 active");
    }

    /* 5. Win98 SE with firmware DisableUsb=1 (UHCI & xHCI absent) */
    sim_reset();
    sim_add_win98_usb_stack_files();
    setup_ps2_baseline();
    run_probe_cmd("G9XUSB.EXE /out:C:\\G9X\\USB05.TXT");
    {
        int ok = g_app.cur.pass == 1 &&
                 has_line(g_last_report_data, "PCI_UHCI_8086_7020=ABSENT") &&
                 has_line(g_last_report_data, "PCI_XHCI_1B36_000D=ABSENT") &&
                 has_line(g_last_report_data, "USB_TIER=TIER_0_NO_USB_STACK_OR_DISABLED");
        emit_scenario("win98se_usb_disabled_in_fw", ok, g_app.cur.usb_tier, g_app.cur.reason,
                      "Absent USB PCI controllers cleanly classified as TIER_0");
    }

    /* 6. Functional USB HID keyboard + mouse (+ ignored USB audio) + PII scrub check */
    sim_reset();
    setup_auroracsm_uhci_started_empty();
    add_hid_mouse_a();
    add_hid_kbd_a();
    /* USB Audio device must be ignored (no audio support) and never leak VID/PID */
    sim_add_dyn_node("00000035", "USB\\VID_1234&PID_5678\\AUDIO_SERIAL", DN_STARTED, 0);
    sim_add_enum("USB\\VID_1234&PID_5678\\AUDIO_SERIAL", "MEDIA", "MEDIA\\0000",
                 "USB\\VID_1234&PID_5678", "USB\\Class_01&SubClass_01");
    run_probe_cmd("G9XUSB.EXE /require-hid /out:C:\\G9X\\USB06.TXT");
    {
        int ok = g_app.cur.pass == 1 &&
                 has_line(g_last_report_data, "RESULT=PASS") &&
                 has_line(g_last_report_data, "USB_TIER=TIER_3_FUNC_CLASS_READY") &&
                 has_line(g_last_report_data, "USB_FUNC_ENUM_ACTIVE=YES") &&
                 has_line(g_last_report_data, "USB_CLASS_HID_INPUT_ACTIVE=YES") &&
                 has_line(g_last_report_data, "USB_DEV_STARTED_COUNT=2") &&
                 has_line(g_last_report_data, "USB_CLASS_KBD_STARTED=1") &&
                 has_line(g_last_report_data, "USB_CLASS_MOUSE_STARTED=1") &&
                 has_line(g_last_report_data, "USB_AUDIO_IGNORED_COUNT=1") &&
                 has_line(g_last_report_data, "ACTIVE_INPUT_PATH=USB_HID_AND_PS2") &&
                 assert_no_pii(g_last_report_data) && assert_no_pii(g_serial_cap);
        emit_scenario("functional_usb_hid_kbd_mouse_and_sanitization", ok,
                      g_app.cur.usb_tier, g_app.cur.reason,
                      "Enumerates functional HID keyboard+mouse, ignores audio, strips all VID/PID/serials");
    }

    /* 7. Hotplug monitor lifecycle: init -> shuffle(no-op) -> arrival -> swap -> removal */
    sim_reset();
    setup_auroracsm_uhci_started_empty();
    ZeroBytes(&g_app, sizeof(g_app));
    ParseCommandLine(&g_app.cfg, "G9XUSB.EXE /monitor /headless /out:C:\\G9X\\USB07.TXT");
    g_app.hotplug_api = "WM_DEVICECHANGE_POLL";
    (void)MonitorPollStep(&g_app, 0, 0u);
    int step_init = (g_app.arrival_count == 0 && g_app.removal_count == 0 &&
                     g_app.change_count == 0 &&
                     strstr(g_serial_cap, "[G9XUSB] monitor ready") != NULL);

    /* Shuffle registry order with identical nodes -> must produce ZERO hotplug churn */
    {
        SimRegKey tmp = g_keys[0];
        g_keys[0] = g_keys[g_key_count - 1];
        g_keys[g_key_count - 1] = tmp;
    }
    int chg_shuffle = MonitorPollStep(&g_app, 0, 0u);
    int step_shuffle = (chg_shuffle == 0 && g_app.arrival_count == 0 &&
                        g_app.removal_count == 0 && g_app.change_count == 0);

    /* Plug in USB HID Mouse A via WM_DEVICECHANGE */
    add_hid_mouse_a();
    int chg_arr = MonitorPollStep(&g_app, 1, G9_DBT_DEVICEARRIVAL);
    int step_arr = (chg_arr == 1 && g_app.arrival_count == 1 &&
                    g_app.cur.usb_class_mouse_started == 1 &&
                    StrEqIgnoreCaseA(g_app.cur.usb_tier, "TIER_3_FUNC_CLASS_READY") &&
                    strstr(g_serial_cap, "[G9XUSB] hotplug kind=ARRIVAL") != NULL);

    /* Swap Mouse A for Mouse B (same node count, different instance key) */
    sim_reset();
    setup_auroracsm_uhci_started_empty();
    sim_add_dyn_node("00000040", "USB\\VID_045E&PID_0750\\SWAPPED_MOUSE", DN_STARTED, 0);
    sim_add_enum("USB\\VID_045E&PID_0750\\SWAPPED_MOUSE",
                 "HIDClass", "HIDClass\\0002", "USB\\VID_045E&PID_0750", "USB\\Class_03");
    sim_add_class("HIDClass\\0002", "HIDDEV.INF", "hidusb.sys", "*ntkern", NULL);
    sim_add_dyn_node("00000041", "HID\\VID_045E&PID_0750\\0000", DN_STARTED, 0);
    sim_add_enum("HID\\VID_045E&PID_0750\\0000",
                 "Mouse", "Mouse\\0002", "HID\\VID_045E&PID_0750", "HID_DEVICE_SYSTEM_MOUSE");
    sim_add_class("Mouse\\0002", "MSMOUSE.INF", NULL, "*vmouse", "mouhid.vxd");
    int chg_swap = MonitorPollStep(&g_app, 0, 0u);
    int step_swap = (chg_swap == 1 && g_app.change_count == 1 &&
                     strstr(g_serial_cap, "[G9XUSB] hotplug kind=STATE_CHANGE") != NULL);

    /* Unplug Mouse B via WM_DEVICECHANGE */
    sim_reset();
    setup_auroracsm_uhci_started_empty();
    int chg_rem = MonitorPollStep(&g_app, 1, G9_DBT_DEVICEREMOVECOMPLETE);
    EmitSerialDone(&g_app.cur);
    int step_rem = (chg_rem == 1 && g_app.removal_count == 1 &&
                    g_app.cur.usb_dev_started == 0 &&
                    StrEqIgnoreCaseA(g_app.cur.usb_tier, "TIER_1_PNP_HOST_ONLY") &&
                    strstr(g_serial_cap, "[G9XUSB] hotplug kind=REMOVAL") != NULL &&
                    assert_no_pii(g_last_report_data) && assert_no_pii(g_serial_cap));
    emit_scenario("hotplug_monitor_lifecycle_order_invariant",
                  step_init && step_shuffle && step_arr && step_swap && step_rem,
                  g_app.cur.usb_tier, g_app.cur.reason,
                  "Detects arrival, same-count swap, removal; immune to registry enumeration reorder");

    /* 8. PnP problem detection (UHCI Code 12 conflict & unexpected xHCI start) */
    sim_reset();
    sim_add_win98_usb_stack_files();
    setup_ps2_baseline();
    sim_add_dyn_node("00000020", "PCI\\VEN_8086&DEV_7020&SUBSYS_00000000&REV_01\\BUS_00&DEV_01&FUNC_02",
                     DN_HAS_PROBLEM, 12);
    run_probe_cmd("G9XUSB.EXE /out:C:\\G9X\\USB08A.TXT");
    int ok_p12 = (g_app.cur.pass == 0 &&
                  has_line(g_last_report_data, "REASON=UHCI_CONTROLLER_PROBLEM") &&
                  has_line(g_last_report_data, "PCI_UHCI_8086_7020_PROBLEM=12"));
    sim_reset();
    setup_auroracsm_uhci_started_empty();
    /* Force xHCI started unexpectedly */
    sim_reset();
    sim_add_win98_usb_stack_files();
    setup_ps2_baseline();
    sim_add_dyn_node("00000022", "PCI\\VEN_1B36&DEV_000D&SUBSYS_11001AF4&REV_01\\BUS_00&DEV_05&FUNC_00",
                     DN_STARTED, 0);
    run_probe_cmd("G9XUSB.EXE /out:C:\\G9X\\USB08B.TXT");
    int ok_xhci = (g_app.cur.pass == 0 &&
                   has_line(g_last_report_data, "PCI_XHCI_1B36_000D=STARTED_UNEXPECTED") &&
                   has_line(g_last_report_data, "REASON=XHCI_UNEXPECTED_BINDING"));
    emit_scenario("pnp_problem_detection", ok_p12 && ok_xhci,
                  g_app.cur.usb_tier, g_app.cur.reason,
                  "Flags UHCI Code 12 conflict and unexpected xHCI binding");

    /* 9. Mac storage isolation guard (Apple 106B, started AHCI 2922, /no-usb-storage) */
    sim_reset();
    setup_auroracsm_uhci_started_empty();
    sim_add_dyn_node("00000050", "PCI\\VEN_106B&DEV_2005\\BUS_00&DEV_08&FUNC_00", DN_STARTED, 0);
    run_probe_cmd("G9XUSB.EXE /out:C:\\G9X\\USB09A.TXT");
    int ok_106b = (g_app.cur.pass == 0 &&
                   has_line(g_last_report_data, "MAC_STORAGE_GUARD=FAIL_APPLE_PCI_EXPOSED") &&
                   has_line(g_last_report_data, "REASON=APPLE_PCI_STORAGE_EXPOSED"));

    sim_reset();
    sim_add_win98_usb_stack_files();
    sim_add_dyn_node("00000010", "ROOT\\*PNP0303\\0000", DN_STARTED, 0);
    sim_add_dyn_node("00000012", "PCI\\VEN_8086&DEV_2922&SUBSYS_00000000&REV_02\\BUS_00&DEV_1F&FUNC_02",
                     DN_STARTED, 0);
    run_probe_cmd("G9XUSB.EXE /out:C:\\G9X\\USB09B.TXT");
    int ok_ahci = (g_app.cur.pass == 0 &&
                   has_line(g_last_report_data, "MAC_STORAGE_GUARD=FAIL_AHCI_STARTED") &&
                   has_line(g_last_report_data, "REASON=AHCI_UNEXPECTED_BINDING"));

    sim_reset();
    setup_auroracsm_uhci_started_empty();
    sim_add_dyn_node("00000055", "USBSTOR\\DISK&VEN_TESTDISK\\0000", DN_STARTED, 0);
    run_probe_cmd("G9XUSB.EXE /no-usb-storage /out:C:\\G9X\\USB09C.TXT");
    int ok_ustor = (g_app.cur.pass == 0 &&
                    has_line(g_last_report_data, "USB_STORAGE_GUARD=PRESENT") &&
                    has_line(g_last_report_data, "REASON=USB_STORAGE_FORBIDDEN") &&
                    assert_no_pii(g_last_report_data));
    emit_scenario("mac_and_usb_storage_isolation_guard", ok_106b && ok_ahci && ok_ustor,
                  g_app.cur.usb_tier, g_app.cur.reason,
                  "Blocks Apple PCIe 106B, started AHCI 8086:2922, and forbidden USB mass storage");

    /* 10. Non-AuroraCsm host safety (ZERO COM1 bytes even with /serial) + Safe Mode */
    sim_reset();
    g_sim_aurora_fw = 0;
    setup_auroracsm_uhci_started_empty();
    run_probe_cmd("G9XUSB.EXE /serial /out:C:\\G9X\\USB10A.TXT");
    int ok_no_fw = (g_serial_len == 0 &&
                    has_line(g_last_report_data, "AURORA_FW=ABSENT") &&
                    has_line(g_last_report_data, "SERIAL_MARKERS=SKIPPED_NO_AURORA_FW") &&
                    has_line(g_last_report_data, "RESULT=PASS"));
    sim_reset();
    g_sim_safe_mode = 1;
    setup_auroracsm_uhci_started_empty();
    run_probe_cmd("G9XUSB.EXE /out:C:\\G9X\\USB10B.TXT");
    int ok_safe = (g_app.cur.pass == 0 &&
                   has_line(g_last_report_data, "SAFE_MODE=1") &&
                   has_line(g_last_report_data, "REASON=SAFE_MODE_BOOT"));
    emit_scenario("non_auroracsm_serial_gate_and_safe_mode", ok_no_fw && ok_safe,
                  g_app.cur.usb_tier, g_app.cur.reason,
                  "Emits zero COM1 I/O on non-AuroraCsm hosts and flags Safe Mode");

    fputs("\n  ],\n", stdout);
    printf("  \"all_passed\": %s\n}\n", g_all_ok ? "true" : "false");
    return g_all_ok ? 0 : 1;
}
'''


def sha256_file(path: Path) -> str:
    return sha256(path.read_bytes()).hexdigest()


def audit_pe32(binary: Path, objdump: str) -> dict:
    data = binary.read_bytes()
    if len(data) < 0x100 or data[:2] != b"MZ":
        raise ValueError("not an MZ/PE binary")
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe_off:pe_off + 4] != b"PE\x00\x00":
        raise ValueError("missing PE signature")
    machine, num_sec, timestamp, _, _, opt_sz, _ = struct.unpack_from("<HHIIIHH", data, pe_off + 4)
    opt_off = pe_off + 24
    magic = struct.unpack_from("<H", data, opt_off)[0]
    base_of_data = struct.unpack_from("<I", data, opt_off + 24)[0]
    os_maj, os_min, _, _, sub_maj, sub_min = struct.unpack_from("<HHHHHH", data, opt_off + 40)
    subsystem = struct.unpack_from("<H", data, opt_off + 68)[0]

    checks = {
        "machine_i386": machine == 0x014C,
        "pe32_magic": magic == 0x010B,
        "timestamp_zero": timestamp == 0,
        "base_of_data_nonzero": base_of_data != 0,
        "os_version_4_0": (os_maj, os_min) == (4, 0),
        "subsystem_version_4_0": (sub_maj, sub_min) == (4, 0),
        "subsystem_windows_gui": subsystem == 2,
    }

    hdr = subprocess.check_output([objdump, "-p", str(binary)], text=True)
    imports = {}
    cur_dll = None
    for line in hdr.splitlines():
        m = re.match(r"^\s*DLL Name:\s*(\S+)", line)
        if m:
            cur_dll = m.group(1)
            imports[cur_dll] = []
            continue
        if cur_dll:
            m2 = re.match(r"^\s*[0-9a-fA-F]+\s+(?:<none>|\d+)\s+[0-9a-fA-F]+\s+(\S+)\s*$", line)
            if m2:
                imports[cur_dll].append(m2.group(1))
            elif line.strip() == "":
                cur_dll = None

    unexpected_dlls = sorted(set(imports) - set(WIN95_EXPORTS))
    unexpected_syms = {}
    for dll, syms in imports.items():
        bad = sorted(set(syms) - WIN95_EXPORTS.get(dll, set()))
        if bad:
            unexpected_syms[dll] = bad
    checks["dll_allowlist_ok"] = len(unexpected_dlls) == 0 and set(imports) == set(WIN95_EXPORTS)
    checks["imports_nonempty"] = bool(imports) and all(len(v) > 0 for v in imports.values())
    checks["win95_98_me_exports_ok"] = checks["imports_nonempty"] and len(unexpected_syms) == 0

    dis = subprocess.check_output([objdump, "-d", str(binary)], text=True)
    bad_isa = re.findall(
        r"\b(cmov[a-z]+|rdtsc|cpuid|fcomi[a-z]*|fucomi[a-z]*|ud2|emms|sysenter|syscall|movd|movq|pxor|xmm[0-7]|mm[0-7])\b",
        dis,
        re.I,
    )
    in_ops = re.findall(r"\t(in[bwl]?|ins[bwd]?|outs[bwd]?)\s", dis, re.I)
    out_lines = [ln.strip() for ln in dis.splitlines() if re.search(r"\tout[bwl]?\s", ln, re.I)]
    pci_consts = re.findall(r"\$0x(cf8|cfc|c040)\b", dis, re.I)

    checks["i486_only_isa"] = len(bad_isa) == 0
    checks["zero_port_reads"] = len(in_ops) == 0
    checks["single_gated_com1_out_only"] = len(out_lines) == 1
    checks["zero_pci_or_uhci_port_consts"] = len(pci_consts) == 0

    # Reproducibility check: rebuild into isolated temp file and compare SHA-256.
    with tempfile.TemporaryDirectory() as tmp:
        rebuilt = Path(tmp) / "G9XUSB.EXE"
        subprocess.run(
            ["make", "-C", str(DIR), "all", f"OUT={rebuilt}"],
            check=True,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
        )
        checks["deterministic_rebuild"] = sha256_file(rebuilt) == sha256_file(binary)

    return {
        "binary": str(binary),
        "size_bytes": len(data),
        "sha256": sha256_file(binary),
        "sections": num_sec,
        "base_of_data": f"0x{base_of_data:08x}",
        "imports": {k: sorted(v) for k, v in sorted(imports.items())},
        "import_count": sum(len(v) for v in imports.values()),
        "out_instructions": out_lines,
        "unexpected_dlls": unexpected_dlls,
        "unexpected_symbols": unexpected_syms,
        "checks": checks,
        "all_passed": all(checks.values()),
    }


def run_e2e_scenarios(host_cc: str) -> dict:
    with tempfile.TemporaryDirectory() as tmp:
        tdir = Path(tmp)
        harness = tdir / "e2e_harness.c"
        exe = tdir / "e2e_harness"
        harness.write_text(E2E_HARNESS_C, encoding="ascii")
        subprocess.run(
            [
                host_cc,
                "-std=c99",
                "-O2",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-I",
                str(DIR),
                str(harness),
                "-o",
                str(exe),
            ],
            check=True,
        )
        proc = subprocess.run([str(exe)], capture_output=True, text=True, check=False)
        data = json.loads(proc.stdout)
        if proc.returncode != 0:
            data["all_passed"] = False
        return data


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True, help="Path to built G9XUSB.EXE")
    parser.add_argument("--objdump", default="i686-w64-mingw32-objdump")
    parser.add_argument("--host-cc", default="clang")
    parser.add_argument("--report", type=Path, help="Optional output path for JSON artifact")
    args = parser.parse_args()

    pe_audit = audit_pe32(args.binary.resolve(), args.objdump)
    e2e = run_e2e_scenarios(args.host_cc)
    result = {
        "component": "Glass9x/drivers/usb/G9XUSB.EXE",
        "source_sha256": sha256_file(SRC),
        "pe32_audit": pe_audit,
        "e2e_scenarios": e2e,
        "overall_pass": bool(pe_audit["all_passed"] and e2e["all_passed"]),
    }

    text = json.dumps(result, indent=2, sort_keys=True) + "\n"
    if args.report:
        os.umask(0o077)
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(text, encoding="utf-8")
    else:
        sys.stdout.write(text)
    return 0 if result["overall_pass"] else 1


if __name__ == "__main__":
    sys.exit(main())
