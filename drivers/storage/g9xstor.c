/*
 * Glass9x Win9x Read-Only Storage Validator (G9XSTOR.EXE)
 *
 * Native Win32 x86 (PE subsystem 4.0, i486, ANSI, zero CRT, windowless GUI)
 * read-only on-guest validator for Windows 95, 98 FE, 98 SE and Me storage on
 * J516c AuroraCsm. Performs zero raw IDE/ATA port accesses, zero disk writes
 * beyond the report file, and emits only sanitized classifications (no volume
 * labels, serial numbers or user identifiers).
 */

#include <windows.h>

#define DEFAULT_OUT_PATH "G9XSTOR.TXT"
#define MAX_OUT_PATH     240u
#define REPORT_CAP       3072u

#define EXIT_CODE_PASS   0u
#define EXIT_CODE_FAIL   1u
#define EXIT_CODE_ERROR  2u

#ifndef SM_CLEANBOOT
#define SM_CLEANBOOT     67
#endif

#define DN_STARTED       0x00000008u
#define DN_HAS_PROBLEM   0x00000400u

#define VGAROM_PHYS_ADDR 0x000C0000u
#define LBA28_MAX_MIB    131072u /* 128 GiB = 2^28 * 512 B */

typedef BOOL (WINAPI *GetDiskFreeSpaceExAFn)(
    LPCSTR, PULARGE_INTEGER, PULARGE_INTEGER, PULARGE_INTEGER);

typedef struct {
    char  *data;
    DWORD  len;
    DWORD  cap;
    int    overflow;
} StrBuf;

typedef struct {
    char  out_path[MAX_OUT_PATH];
    int   show_help;
    int   bad_args;
} AppConfig;

typedef struct {
    DWORD       os_major;
    DWORD       os_minor;
    DWORD       os_build;
    DWORD       os_platform;
    const char *os_edition;
    int         safe_mode;

    const char *csm_vgarom;

    const char *sys_drive_type;
    const char *sys_drive_fs;
    DWORD       sys_drive_total_mib;
    DWORD       sys_drive_free_mib;
    int         sys_drive_space_ok;
    const char *sys_drive_lba28_safe;

    int         ios_noide_set;

    int         piix3_found;
    DWORD       piix3_status;
    DWORD       piix3_problem;
    const char *piix3_state;
    const char *piix3_inf;
    const char *piix3_devloader;

    DWORD       ide_chan_started;
    DWORD       ide_chan_problem;
    const char *ide_portdrv;

    DWORD       esdi_started;
    DWORD       esdi_problem;
    DWORD       esdi_dma_enabled;
    const char *esdi_dma_advisory;
    DWORD       scsi_atapi_started;

    int         ahci_found;
    DWORD       ahci_status;
    DWORD       ahci_problem;
    const char *ahci_state;

    int         pass;
    const char *reason;
} StorReport;

/* Initialized writable global ensures a valid non-zero PE32 BaseOfData. */
static char g_app_title[] = "Glass9x Win9x Storage Validator";
static char g_report_buf[REPORT_CAP];

static void
ZeroBytes(void *ptr, DWORD count)
{
    volatile unsigned char *p = (volatile unsigned char *)ptr;
    DWORD i;
    for (i = 0u; i < count; i++) {
        p[i] = 0u;
    }
}

static char
AsciiLower(char c)
{
    if (c >= 'A' && c <= 'Z') {
        return (char)(c + ('a' - 'A'));
    }
    return c;
}

static DWORD
StrLenA(const char *s)
{
    DWORD n = 0u;
    if (!s) {
        return 0u;
    }
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

static int
StrEqIgnoreCaseA(const char *a, const char *b)
{
    DWORD i = 0u;
    while (a[i] != '\0' && b[i] != '\0') {
        if (AsciiLower(a[i]) != AsciiLower(b[i])) {
            return 0;
        }
        i++;
    }
    return a[i] == '\0' && b[i] == '\0';
}

static int
StrStartsWithIgnoreCaseA(const char *s, const char *prefix)
{
    DWORD i = 0u;
    while (prefix[i] != '\0') {
        if (s[i] == '\0' || AsciiLower(s[i]) != AsciiLower(prefix[i])) {
            return 0;
        }
        i++;
    }
    return 1;
}

static int
StrContainsIgnoreCaseA(const char *haystack, const char *needle)
{
    DWORD i;
    DWORD nlen = StrLenA(needle);
    if (nlen == 0u) {
        return 1;
    }
    for (i = 0u; haystack[i] != '\0'; i++) {
        DWORD j = 0u;
        while (j < nlen && haystack[i + j] != '\0' &&
               AsciiLower(haystack[i + j]) == AsciiLower(needle[j])) {
            j++;
        }
        if (j == nlen) {
            return 1;
        }
    }
    return 0;
}

static int
CopyStrSafe(char *dst, DWORD cap, const char *src)
{
    DWORD i = 0u;
    if (cap == 0u) {
        return 0;
    }
    while (src[i] != '\0') {
        if (i + 1u >= cap) {
            dst[i] = '\0';
            return 0;
        }
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
    return 1;
}

static int
AppendStrSafe(char *dst, DWORD cap, const char *src)
{
    DWORD cur = StrLenA(dst);
    if (cur >= cap) {
        return 0;
    }
    return CopyStrSafe(dst + cur, cap - cur, src);
}

static void
BufInit(StrBuf *b, char *storage, DWORD cap)
{
    b->data = storage;
    b->len = 0u;
    b->cap = cap;
    b->overflow = 0;
    if (cap > 0u) {
        b->data[0] = '\0';
    }
}

static void
BufPutChar(StrBuf *b, char c)
{
    if (b->len + 1u >= b->cap) {
        b->overflow = 1;
        return;
    }
    b->data[b->len++] = c;
    b->data[b->len] = '\0';
}

static void
BufPutStr(StrBuf *b, const char *s)
{
    DWORD i = 0u;
    if (!s) {
        return;
    }
    while (s[i] != '\0') {
        BufPutChar(b, s[i]);
        i++;
    }
}

static void
BufPutU32(StrBuf *b, DWORD v)
{
    char tmp[12];
    DWORD n = 0u;
    if (v == 0u) {
        BufPutChar(b, '0');
        return;
    }
    while (v > 0u && n < (DWORD)sizeof(tmp)) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0u) {
        BufPutChar(b, tmp[--n]);
    }
}

static void
BufPutI32(StrBuf *b, int v)
{
    DWORD mag;
    if (v < 0) {
        BufPutChar(b, '-');
        mag = (DWORD)(-(v + 1)) + 1u;
    } else {
        mag = (DWORD)v;
    }
    BufPutU32(b, mag);
}

static void
BufPutKVStr(StrBuf *b, const char *k, const char *v)
{
    BufPutStr(b, k);
    BufPutChar(b, '=');
    BufPutStr(b, v);
    BufPutStr(b, "\r\n");
}

static void
BufPutKVU32(StrBuf *b, const char *k, DWORD v)
{
    BufPutStr(b, k);
    BufPutChar(b, '=');
    BufPutU32(b, v);
    BufPutStr(b, "\r\n");
}

static void
BufPutKVI32(StrBuf *b, const char *k, int v)
{
    BufPutStr(b, k);
    BufPutChar(b, '=');
    BufPutI32(b, v);
    BufPutStr(b, "\r\n");
}

static const char *
SkipSpaces(const char *p)
{
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    return p;
}

static const char *
NextToken(const char *p, char *out, DWORD cap, int *truncated)
{
    DWORD len = 0u;
    int in_quotes = 0;

    *truncated = 0;
    p = SkipSpaces(p);
    if (*p == '\0') {
        if (cap > 0u) {
            out[0] = '\0';
        }
        return p;
    }

    while (*p != '\0') {
        if (*p == '"') {
            in_quotes = !in_quotes;
            p++;
            continue;
        }
        if (!in_quotes && (*p == ' ' || *p == '\t')) {
            break;
        }
        if (len + 1u < cap) {
            out[len++] = *p;
        } else {
            *truncated = 1;
        }
        p++;
    }
    if (cap > 0u) {
        out[len] = '\0';
    }
    return p;
}

static void
ParseCommandLine(AppConfig *cfg)
{
    const char *p = GetCommandLineA();
    char tok[MAX_OUT_PATH + 16u];
    int truncated = 0;

    ZeroBytes(cfg, (DWORD)sizeof(*cfg));
    CopyStrSafe(cfg->out_path, MAX_OUT_PATH, DEFAULT_OUT_PATH);

    if (!p) {
        return;
    }
    p = NextToken(p, tok, (DWORD)sizeof(tok), &truncated);
    while (*(p = SkipSpaces(p)) != '\0') {
        const char *arg;
        p = NextToken(p, tok, (DWORD)sizeof(tok), &truncated);
        if (truncated) {
            cfg->bad_args = 1;
            return;
        }
        if (tok[0] == '/' || tok[0] == '-') {
            arg = tok + 1;
            if (StrEqIgnoreCaseA(arg, "?") || StrEqIgnoreCaseA(arg, "h") ||
                StrEqIgnoreCaseA(arg, "help")) {
                cfg->show_help = 1;
                return;
            }
            if (StrStartsWithIgnoreCaseA(arg, "out:")) {
                const char *path = arg + 4;
                if (path[0] == '\0' || !CopyStrSafe(cfg->out_path, MAX_OUT_PATH, path)) {
                    cfg->bad_args = 1;
                    return;
                }
                continue;
            }
        }
        cfg->bad_args = 1;
        return;
    }
}

static const char *
ClassifyOsEdition(DWORD platform, DWORD major, DWORD minor, DWORD build, const char *csd)
{
    if (platform != VER_PLATFORM_WIN32_WINDOWS) {
        return "NON_WIN9X";
    }
    if (major == 4u && minor == 0u) {
        if (build >= 1111u || StrContainsIgnoreCaseA(csd, "B") ||
            StrContainsIgnoreCaseA(csd, "C")) {
            return "WIN95_OSR2";
        }
        return "WIN95";
    }
    if (major == 4u && minor == 10u) {
        if (build >= 2222u) {
            return "WIN98_SE";
        }
        if (build >= 1998u) {
            return "WIN98_FE";
        }
        return "WIN98_OTHER";
    }
    if (major == 4u && minor == 90u) {
        return "WINME";
    }
    return "WIN9X_OTHER";
}

static int
ReadRegStr(HKEY key, const char *name, char *buf, DWORD cap)
{
    DWORD type = 0u;
    DWORD sz = cap;
    if (cap == 0u) {
        return 0;
    }
    buf[0] = '\0';
    if (RegQueryValueExA(key, name, NULL, &type, (LPBYTE)buf, &sz) != ERROR_SUCCESS) {
        return 0;
    }
    if (type != REG_SZ || sz == 0u || sz > cap) {
        buf[0] = '\0';
        return 0;
    }
    buf[sz - 1u] = '\0';
    return 1;
}

static int
ReadRegDwordOrBin4(HKEY key, const char *name, DWORD *out_val)
{
    DWORD type = 0u;
    BYTE raw[4];
    DWORD sz = (DWORD)sizeof(raw);
    if (RegQueryValueExA(key, name, NULL, &type, raw, &sz) != ERROR_SUCCESS) {
        return 0;
    }
    if ((type == REG_DWORD || type == REG_BINARY) && sz == 4u) {
        *out_val = (DWORD)raw[0] | ((DWORD)raw[1] << 8) |
                   ((DWORD)raw[2] << 16) | ((DWORD)raw[3] << 24);
        return 1;
    }
    return 0;
}

static int
ReadRegFlagNonZero(HKEY key, const char *name)
{
    DWORD type = 0u;
    BYTE raw[4];
    DWORD sz = (DWORD)sizeof(raw);
    DWORD i;
    if (RegQueryValueExA(key, name, NULL, &type, raw, &sz) != ERROR_SUCCESS) {
        return 0;
    }
    if ((type == REG_BINARY || type == REG_DWORD) && sz >= 1u && sz <= 4u) {
        for (i = 0u; i < sz; i++) {
            if (raw[i] != 0u) {
                return 1;
            }
        }
    }
    return 0;
}

static const char *
ProbeVgaRom(void)
{
    const BYTE *rom = (const BYTE *)(UINT_PTR)VGAROM_PHYS_ADDR;
    WORD pcir_off;
    if (IsBadReadPtr(rom, 0x40u)) {
        return "UNREADABLE";
    }
    if (rom[0] != 0x55u || rom[1] != 0xAAu) {
        return "OTHER";
    }
    pcir_off = (WORD)((WORD)rom[0x18] | ((WORD)rom[0x19] << 8));
    if (pcir_off == 0x0038u &&
        rom[0x1A] == 'A' && rom[0x1B] == 'u' && rom[0x1C] == 'r' && rom[0x1D] == 'o' &&
        rom[0x1E] == 'r' && rom[0x1F] == 'a' && rom[0x20] == ' ' && rom[0x21] == 'C' &&
        rom[0x22] == 'S' && rom[0x23] == 'M' && rom[0x24] == ' ' && rom[0x25] == 'V' &&
        rom[0x38] == 'P' && rom[0x39] == 'C' && rom[0x3A] == 'I' && rom[0x3B] == 'R' &&
        rom[0x3C] == 0x34u && rom[0x3D] == 0x12u && rom[0x3E] == 0x11u && rom[0x3F] == 0x11u) {
        return "AURORA_CSM_1234_1111";
    }
    return "OTHER";
}

static DWORD
U64ToMiB(DWORD hi, DWORD lo)
{
    if (hi >= 0x00100000u) {
        return 0xFFFFFFFFu;
    }
    return (hi << 12) | (lo >> 20);
}

static void
ProbeSystemVolume(StorReport *r)
{
    char win_dir[260];
    char root[4];
    char fs_name[32];
    UINT dtype;
    HMODULE hK32;
    GetDiskFreeSpaceExAFn pFreeEx;

    r->sys_drive_type = "OTHER";
    r->sys_drive_fs = "UNKNOWN";
    r->sys_drive_lba28_safe = "UNKNOWN";

    ZeroBytes(win_dir, (DWORD)sizeof(win_dir));
    if (GetWindowsDirectoryA(win_dir, (DWORD)sizeof(win_dir)) < 2u || win_dir[1] != ':') {
        CopyStrSafe(root, (DWORD)sizeof(root), "C:\\");
    } else {
        root[0] = win_dir[0];
        root[1] = ':';
        root[2] = '\\';
        root[3] = '\0';
    }

    dtype = GetDriveTypeA(root);
    if (dtype == DRIVE_FIXED) {
        r->sys_drive_type = "FIXED";
    }

    ZeroBytes(fs_name, (DWORD)sizeof(fs_name));
    if (GetVolumeInformationA(root, NULL, 0u, NULL, NULL, NULL,
                              fs_name, (DWORD)sizeof(fs_name))) {
        if (StrEqIgnoreCaseA(fs_name, "FAT")) {
            r->sys_drive_fs = "FAT";
        } else if (StrEqIgnoreCaseA(fs_name, "FAT32")) {
            r->sys_drive_fs = "FAT32";
        } else if (fs_name[0] != '\0') {
            r->sys_drive_fs = "OTHER";
        }
    }

    hK32 = GetModuleHandleA("KERNEL32.DLL");
    pFreeEx = hK32 ? (GetDiskFreeSpaceExAFn)(UINT_PTR)GetProcAddress(hK32, "GetDiskFreeSpaceExA") : NULL;
    if (pFreeEx) {
        ULARGE_INTEGER avail, total, free_b;
        ZeroBytes(&avail, (DWORD)sizeof(avail));
        ZeroBytes(&total, (DWORD)sizeof(total));
        ZeroBytes(&free_b, (DWORD)sizeof(free_b));
        if (pFreeEx(root, &avail, &total, &free_b)) {
            r->sys_drive_total_mib = U64ToMiB(total.u.HighPart, total.u.LowPart);
            r->sys_drive_free_mib = U64ToMiB(free_b.u.HighPart, free_b.u.LowPart);
            r->sys_drive_space_ok = 1;
        }
    }
    if (!r->sys_drive_space_ok) {
        DWORD spc = 0u, bps = 0u, free_c = 0u, tot_c = 0u;
        if (GetDiskFreeSpaceA(root, &spc, &bps, &free_c, &tot_c)) {
            DWORD bpc = spc * bps;
            DWORD kpc = bpc >> 10;
            if (kpc > 0u) {
                r->sys_drive_total_mib = (tot_c / 1024u) * kpc;
                r->sys_drive_free_mib = (free_c / 1024u) * kpc;
                r->sys_drive_space_ok = 1;
            }
        }
    }

    if (r->sys_drive_space_ok) {
        r->sys_drive_lba28_safe =
            (r->sys_drive_total_mib <= LBA28_MAX_MIB) ? "YES" : "WARN_EXCEEDS_LBA28";
    }
}

static void
ProbeIosNoIde(StorReport *r)
{
    HKEY k = NULL;
    DWORD type = 0u;
    BYTE buf[16];
    DWORD sz = (DWORD)sizeof(buf);

    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE,
                      "System\\CurrentControlSet\\Services\\VxD\\IOS",
                      0u, KEY_READ, &k) != ERROR_SUCCESS) {
        return;
    }
    if (RegQueryValueExA(k, "NoIDE", NULL, &type, buf, &sz) == ERROR_SUCCESS) {
        r->ios_noide_set = 1;
    }
    RegCloseKey(k);
}

static const char *
ClassifyHdcDevLoader(const char *s)
{
    if (s[0] == '\0') {
        return "MISSING";
    }
    if (StrContainsIgnoreCaseA(s, "*ios") || StrContainsIgnoreCaseA(s, "ios.vxd")) {
        return "IOS";
    }
    if (StrContainsIgnoreCaseA(s, "*configmg") || StrContainsIgnoreCaseA(s, "pci.vxd") ||
        StrContainsIgnoreCaseA(s, "*ntkern")) {
        return "CONFIGMG";
    }
    return "CUSTOM";
}

static void
InspectHdcClass(const char *driver_rel, int is_parent_piix3, StorReport *r)
{
    char path[256];
    char val[128];
    HKEY cls = NULL;

    if (!CopyStrSafe(path, (DWORD)sizeof(path), "System\\CurrentControlSet\\Services\\Class\\") ||
        !AppendStrSafe(path, (DWORD)sizeof(path), driver_rel)) {
        return;
    }
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0u, KEY_READ, &cls) != ERROR_SUCCESS) {
        return;
    }
    if (is_parent_piix3) {
        if (ReadRegStr(cls, "InfPath", val, (DWORD)sizeof(val))) {
            r->piix3_inf = StrContainsIgnoreCaseA(val, "mshdc.inf") ? "MSHDC" : "CUSTOM";
        }
        if (ReadRegStr(cls, "DevLoader", val, (DWORD)sizeof(val))) {
            r->piix3_devloader = ClassifyHdcDevLoader(val);
        }
    }
    if (ReadRegStr(cls, "PortDriver", val, (DWORD)sizeof(val))) {
        if (StrContainsIgnoreCaseA(val, "esdi_506.pdr")) {
            r->ide_portdrv = "ESDI_506";
        } else if (StrEqIgnoreCaseA(r->ide_portdrv, "MISSING")) {
            r->ide_portdrv = "CUSTOM";
        }
    }
    RegCloseKey(cls);
}

static void
ProbeLiveStoragePnp(StorReport *r)
{
    HKEY dyn = NULL;
    DWORD idx;
    char sub[64];

    r->piix3_state = "ABSENT";
    r->piix3_inf = "MISSING";
    r->piix3_devloader = "MISSING";
    r->ide_portdrv = "MISSING";
    r->ahci_state = "ABSENT";

    if (RegOpenKeyExA(HKEY_DYN_DATA, "Config Manager\\Enum", 0u, KEY_READ, &dyn) != ERROR_SUCCESS) {
        return;
    }

    for (idx = 0u; ; idx++) {
        DWORD sub_len = (DWORD)sizeof(sub);
        HKEY node = NULL;
        char hwkey[256];
        char enum_path[280];
        char cls[64];
        char drv_rel[64];
        DWORD status = 0u;
        DWORD problem = 0u;
        int dma_used = 0;

        if (RegEnumKeyExA(dyn, idx, sub, &sub_len, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) {
            break;
        }
        if (RegOpenKeyExA(dyn, sub, 0u, KEY_READ, &node) != ERROR_SUCCESS) {
            continue;
        }
        if (!ReadRegStr(node, "HardWareKey", hwkey, (DWORD)sizeof(hwkey))) {
            RegCloseKey(node);
            continue;
        }
        ReadRegDwordOrBin4(node, "Status", &status);
        ReadRegDwordOrBin4(node, "Problem", &problem);
        RegCloseKey(node);

        cls[0] = '\0';
        drv_rel[0] = '\0';
        if (CopyStrSafe(enum_path, (DWORD)sizeof(enum_path), "Enum\\") &&
            AppendStrSafe(enum_path, (DWORD)sizeof(enum_path), hwkey)) {
            HKEY ek = NULL;
            if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, enum_path, 0u, KEY_READ, &ek) == ERROR_SUCCESS) {
                ReadRegStr(ek, "Class", cls, (DWORD)sizeof(cls));
                ReadRegStr(ek, "Driver", drv_rel, (DWORD)sizeof(drv_rel));
                dma_used = ReadRegFlagNonZero(ek, "DMACurrentlyUsed");
                RegCloseKey(ek);
            }
        }

        if (StrStartsWithIgnoreCaseA(hwkey, "PCI\\VEN_8086&DEV_7010")) {
            r->piix3_found = 1;
            r->piix3_status = status;
            r->piix3_problem = problem;
            if ((status & DN_HAS_PROBLEM) != 0u || problem != 0u) {
                r->piix3_state = "PROBLEM";
            } else if ((status & DN_STARTED) != 0u) {
                r->piix3_state = "STARTED";
            } else {
                r->piix3_state = "STOPPED";
            }
            if (drv_rel[0] != '\0') {
                InspectHdcClass(drv_rel, 1, r);
            }
            continue;
        }

        if (StrStartsWithIgnoreCaseA(hwkey, "PCI\\VEN_8086&DEV_2922")) {
            r->ahci_found = 1;
            r->ahci_status = status;
            r->ahci_problem = problem;
            if ((status & DN_STARTED) != 0u && (status & DN_HAS_PROBLEM) == 0u && problem == 0u) {
                r->ahci_state = "STARTED_UNEXPECTED";
            } else {
                r->ahci_state = "UNBOUND_EXPECTED";
            }
            continue;
        }

        if (StrStartsWithIgnoreCaseA(hwkey, "ESDI\\")) {
            if ((status & DN_HAS_PROBLEM) != 0u || problem != 0u) {
                r->esdi_problem++;
            } else if ((status & DN_STARTED) != 0u) {
                r->esdi_started++;
                if (dma_used) {
                    r->esdi_dma_enabled++;
                }
            }
            continue;
        }

        if (StrStartsWithIgnoreCaseA(hwkey, "SCSI\\")) {
            if ((status & DN_STARTED) != 0u && (status & DN_HAS_PROBLEM) == 0u && problem == 0u) {
                r->scsi_atapi_started++;
            }
            continue;
        }

        if (StrEqIgnoreCaseA(cls, "hdc") ||
            StrContainsIgnoreCaseA(hwkey, "PNP0600") ||
            (StrStartsWithIgnoreCaseA(hwkey, "MF\\") &&
             StrContainsIgnoreCaseA(hwkey, "VEN_8086&DEV_7010"))) {
            if ((status & DN_HAS_PROBLEM) != 0u || problem != 0u) {
                r->ide_chan_problem++;
            } else if ((status & DN_STARTED) != 0u) {
                r->ide_chan_started++;
            }
            if (drv_rel[0] != '\0') {
                InspectHdcClass(drv_rel, 0, r);
            }
        }
    }

    RegCloseKey(dyn);
}

static void
RunProbe(StorReport *r)
{
    OSVERSIONINFOA osvi;

    ZeroBytes(r, (DWORD)sizeof(*r));
    ZeroBytes(&osvi, (DWORD)sizeof(osvi));
    osvi.dwOSVersionInfoSize = (DWORD)sizeof(osvi);
    if (GetVersionExA(&osvi)) {
        r->os_major = osvi.dwMajorVersion;
        r->os_minor = osvi.dwMinorVersion;
        r->os_build = osvi.dwBuildNumber & 0xFFFFu;
        r->os_platform = osvi.dwPlatformId;
        r->os_edition = ClassifyOsEdition(
            r->os_platform, r->os_major, r->os_minor, r->os_build, osvi.szCSDVersion);
    } else {
        r->os_edition = "UNKNOWN";
    }
    r->safe_mode = GetSystemMetrics(SM_CLEANBOOT);
    r->csm_vgarom = ProbeVgaRom();

    ProbeSystemVolume(r);
    ProbeIosNoIde(r);
    ProbeLiveStoragePnp(r);

    r->esdi_dma_advisory =
        (r->esdi_dma_enabled > 0u) ? "DMA_UNVERIFIED_ON_CSM" : "PIO_OR_DEFAULT";

    if (r->safe_mode != 0) {
        r->pass = 0;
        r->reason = "SAFE_MODE_NO_PMODE_IDE";
    } else if (r->ios_noide_set) {
        r->pass = 0;
        r->reason = "IOS_COMPAT_MODE_NOIDE";
    } else if (StrEqIgnoreCaseA(r->sys_drive_lba28_safe, "WARN_EXCEEDS_LBA28")) {
        r->pass = 0;
        r->reason = "LBA28_LIMIT_EXCEEDED";
    } else if (StrEqIgnoreCaseA(r->piix3_state, "PROBLEM") || r->ide_chan_problem > 0u) {
        r->pass = 0;
        r->reason = "PIIX3_IDE_PROBLEM";
    } else if (StrEqIgnoreCaseA(r->ahci_state, "STARTED_UNEXPECTED")) {
        r->pass = 0;
        r->reason = "AHCI_UNEXPECTED_BINDING";
    } else if (r->esdi_problem > 0u) {
        r->pass = 0;
        r->reason = "ESDI_DISK_PROBLEM";
    } else if (r->esdi_started == 0u) {
        r->pass = 0;
        r->reason = "NO_ESDI_DISK";
    } else {
        r->pass = 1;
        r->reason = "STORAGE_OK";
    }
}

static int
WriteReport(const char *path, const StorReport *r)
{
    StrBuf sb;
    HANDLE hFile;
    DWORD written = 0u;
    BOOL ok;

    BufInit(&sb, g_report_buf, (DWORD)sizeof(g_report_buf));
    BufPutKVStr(&sb, "GLASS9X_STORAGE_CHECK", "1");
    BufPutKVStr(&sb, "RESULT", r->pass ? "PASS" : "FAIL");
    BufPutKVStr(&sb, "REASON", r->reason ? r->reason : "UNKNOWN");

    BufPutKVStr(&sb, "OS_EDITION", r->os_edition);
    BufPutKVU32(&sb, "OS_MAJOR", r->os_major);
    BufPutKVU32(&sb, "OS_MINOR", r->os_minor);
    BufPutKVU32(&sb, "OS_BUILD", r->os_build);
    BufPutKVU32(&sb, "OS_PLATFORM", r->os_platform);
    BufPutKVI32(&sb, "SAFE_MODE", r->safe_mode);
    BufPutKVStr(&sb, "CSM_VGAROM", r->csm_vgarom);

    BufPutKVStr(&sb, "SYS_DRIVE_TYPE", r->sys_drive_type);
    BufPutKVStr(&sb, "SYS_DRIVE_FS", r->sys_drive_fs);
    BufPutKVU32(&sb, "SYS_DRIVE_TOTAL_MIB", r->sys_drive_total_mib);
    BufPutKVU32(&sb, "SYS_DRIVE_FREE_MIB", r->sys_drive_free_mib);
    BufPutKVStr(&sb, "SYS_DRIVE_LBA28_SAFE", r->sys_drive_lba28_safe);

    BufPutKVStr(&sb, "IOS_NOIDE_FLAG", r->ios_noide_set ? "SET_COMPAT_MODE" : "CLEAR");

    BufPutKVStr(&sb, "PNP_PIIX3_IDE", r->piix3_state);
    BufPutKVU32(&sb, "PNP_PIIX3_IDE_PROBLEM", r->piix3_problem);
    BufPutKVStr(&sb, "PNP_PIIX3_INF", r->piix3_inf);
    BufPutKVStr(&sb, "PNP_PIIX3_DEVLOADER", r->piix3_devloader);

    BufPutKVU32(&sb, "PNP_IDE_CHANNELS_STARTED", r->ide_chan_started);
    BufPutKVU32(&sb, "PNP_IDE_CHANNELS_PROBLEM", r->ide_chan_problem);
    BufPutKVStr(&sb, "PNP_IDE_PORTDRV", r->ide_portdrv);

    BufPutKVU32(&sb, "PNP_ESDI_STARTED", r->esdi_started);
    BufPutKVU32(&sb, "PNP_ESDI_PROBLEM", r->esdi_problem);
    BufPutKVU32(&sb, "PNP_ESDI_DMA_ENABLED", r->esdi_dma_enabled);
    BufPutKVStr(&sb, "PNP_ESDI_DMA_ADVISORY", r->esdi_dma_advisory);
    BufPutKVU32(&sb, "PNP_ATAPI_SCSI_STARTED", r->scsi_atapi_started);

    BufPutKVStr(&sb, "PNP_AHCI_2922", r->ahci_state);
    BufPutKVU32(&sb, "PNP_AHCI_2922_PROBLEM", r->ahci_problem);

    if (sb.overflow) {
        return 0;
    }

    hFile = CreateFileA(path, GENERIC_WRITE, 0u, NULL, CREATE_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        return 0;
    }
    ok = WriteFile(hFile, sb.data, sb.len, &written, NULL);
    CloseHandle(hFile);
    return (ok && written == sb.len) ? 1 : 0;
}

void __attribute__((noreturn))
WinMainCRTStartup(void)
{
    AppConfig cfg;
    StorReport rep;

    ParseCommandLine(&cfg);

    if (cfg.show_help) {
        MessageBoxA(
            NULL,
            "Glass9x Win9x Read-Only Storage Validator\r\n\r\n"
            "Usage: G9XSTOR.EXE [/out:<file>]\r\n\r\n"
            "Inspects OS version, system volume FS/size (LBA28 safety), IOS NoIDE\r\n"
            "compatibility mode, PIIX3 IDE / ESDI_506 / DMA state and AHCI 8086:2922\r\n"
            "(zero raw I/O) and writes a sanitized report (default: G9XSTOR.TXT).\r\n"
            "Exit codes: 0=PASS, 1=FAIL, 2=ERROR.",
            g_app_title,
            MB_OK | MB_ICONINFORMATION);
        ExitProcess(EXIT_CODE_PASS);
    }

    if (cfg.bad_args) {
        MessageBoxA(
            NULL,
            "Invalid arguments.\r\nUsage: G9XSTOR.EXE [/out:<file>]",
            g_app_title,
            MB_OK | MB_ICONERROR);
        ExitProcess(EXIT_CODE_ERROR);
    }

    RunProbe(&rep);
    if (!WriteReport(cfg.out_path, &rep)) {
        ExitProcess(EXIT_CODE_ERROR);
    }
    ExitProcess(rep.pass ? EXIT_CODE_PASS : EXIT_CODE_FAIL);
}
