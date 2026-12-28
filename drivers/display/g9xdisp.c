/*
 * Glass9x Win9x Read-Only Display & Palette Validator (G9XDISP.EXE)
 *
 * Native Win32 x86 (PE subsystem 4.0, i486, ANSI, zero CRT, windowless GUI)
 * read-only on-guest validator for Windows 95, 98 FE, 98 SE and Me on J516c
 * AuroraCsm. Performs zero raw I/O port accesses, zero registry writes, and
 * emits only sanitized allow-listed classifications (no PII or host strings).
 */

#include <windows.h>

#define DEFAULT_OUT_PATH "G9XDISP.TXT"
#define MAX_OUT_PATH     240u
#define REPORT_CAP       3072u

#define EXIT_CODE_PASS   0u
#define EXIT_CODE_FAIL   1u
#define EXIT_CODE_ERROR  2u

#ifndef SM_CLEANBOOT
#define SM_CLEANBOOT     67
#endif
#ifndef SM_CMONITORS
#define SM_CMONITORS     80
#endif
#ifndef VREFRESH
#define VREFRESH         116
#endif

#define DN_STARTED       0x00000008u
#define DN_HAS_PROBLEM   0x00000400u

#define VGAROM_PHYS_ADDR 0x000C0000u

typedef struct {
    DWORD cb;
    CHAR  DeviceName[32];
    CHAR  DeviceString[128];
    DWORD StateFlags;
    CHAR  DeviceID[128];
    CHAR  DeviceKey[128];
} G9xDisplayDeviceA;

typedef BOOL (WINAPI *EnumDisplayDevicesAFn)(LPCSTR, DWORD, G9xDisplayDeviceA *, DWORD);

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
    int         is_98_or_me;
    int         safe_mode;
    int         monitors;

    const char *csm_vgarom;

    int         disp_w;
    int         disp_h;
    int         disp_planes;
    int         disp_bitspixel;
    int         disp_bpp;
    int         disp_numcolors;
    int         disp_paletized;
    int         disp_vrefresh;
    const char *disp_mode_class;

    int         enum_disp_avail;
    DWORD       enum_disp_count;
    DWORD       enum_disp_primary_flags;

    const char *ini_display_drv;
    int         ini_boot_mmsystem;
    int         ini_boot_power;
    int         ini_g9xpal_reg;
    int         sys_g9xpal_file;
    int         inf_g9xdisp_in_wininf;

    DWORD       pnp_disp_count;
    DWORD       pnp_disp_started;
    DWORD       pnp_disp_problem;

    int         pci_1234_found;
    DWORD       pci_1234_status;
    DWORD       pci_1234_problem;
    const char *pci_1234_state;
    const char *pci_1234_inf;
    const char *pci_1234_drv;
    const char *pci_1234_vdd;
    const char *pci_1234_mode;

    int         legacy_vga_found;
    const char *legacy_vga_state;

    const char *takeover_check;
    const char *palette_check;

    int         pass;
    const char *reason;
} DispReport;

/* Initialized writable global ensures a valid non-zero PE32 BaseOfData. */
static char g_app_title[] = "Glass9x Win9x Display Validator";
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
BufPutHex32(StrBuf *b, DWORD v)
{
    static const char hex[] = "0123456789ABCDEF";
    int shift;
    BufPutStr(b, "0x");
    for (shift = 28; shift >= 0; shift -= 4) {
        BufPutChar(b, hex[(v >> (unsigned)shift) & 0xFu]);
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

static void
BufPutKVHex32(StrBuf *b, const char *k, DWORD v)
{
    BufPutStr(b, k);
    BufPutChar(b, '=');
    BufPutHex32(b, v);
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

static const char *
ClassifyDevState(int found, DWORD status, DWORD problem)
{
    if (!found) {
        return "ABSENT";
    }
    if ((status & DN_HAS_PROBLEM) != 0u || problem != 0u) {
        return "PROBLEM";
    }
    if ((status & DN_STARTED) != 0u) {
        return "STARTED";
    }
    return "STOPPED";
}

static const char *
ClassifyDispDrv(const char *s)
{
    if (s[0] == '\0') {
        return "MISSING";
    }
    if (StrContainsIgnoreCaseA(s, "vga.drv")) {
        return "VGA_DRV";
    }
    if (StrContainsIgnoreCaseA(s, "framebuf.drv")) {
        return "FRAMEBUF_DRV";
    }
    if (StrContainsIgnoreCaseA(s, "pnpdrvr.drv")) {
        return "PNPDRVR_DRV";
    }
    if (StrContainsIgnoreCaseA(s, "vbemp")) {
        return "VBEMP_DRV";
    }
    return "CUSTOM";
}

static const char *
ClassifyDispInf(const char *s)
{
    if (s[0] == '\0') {
        return "MISSING";
    }
    if (StrContainsIgnoreCaseA(s, "milldisp.inf")) {
        return "MILLDISP";
    }
    if (StrContainsIgnoreCaseA(s, "msdisp.inf")) {
        return "MSDISP";
    }
    if (StrContainsIgnoreCaseA(s, "g9xdisp.inf")) {
        return "G9XDISP";
    }
    if (StrContainsIgnoreCaseA(s, "vbemp")) {
        return "VBEMP";
    }
    return "CUSTOM";
}

static const char *
ClassifyDispVdd(const char *s)
{
    int has_vdd;
    int has_vflatd;
    if (s[0] == '\0') {
        return "MISSING";
    }
    has_vdd = StrContainsIgnoreCaseA(s, "*vdd") || StrContainsIgnoreCaseA(s, "vdd.vxd");
    has_vflatd = StrContainsIgnoreCaseA(s, "*vflatd") || StrContainsIgnoreCaseA(s, "vflatd.vxd");
    if (has_vdd && has_vflatd) {
        return "VDD_VFLATD";
    }
    if (has_vdd) {
        return "VDD_ONLY";
    }
    return "CUSTOM";
}

static const char *
ClassifyDispModeStr(const char *s)
{
    if (s[0] == '\0') {
        return "MISSING";
    }
    if (StrEqIgnoreCaseA(s, "4,640,480")) {
        return "4_640_480";
    }
    return "OTHER";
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

static int
FileExistsA(const char *path)
{
    DWORD attr = GetFileAttributesA(path);
    return (attr != 0xFFFFFFFFu) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0u);
}

static void
InspectDisplayClass(const char *driver_rel, DispReport *r)
{
    char path[256];
    char val[128];
    HKEY cls = NULL;
    HKEY defk = NULL;

    if (!CopyStrSafe(path, (DWORD)sizeof(path), "System\\CurrentControlSet\\Services\\Class\\") ||
        !AppendStrSafe(path, (DWORD)sizeof(path), driver_rel)) {
        return;
    }
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0u, KEY_READ, &cls) != ERROR_SUCCESS) {
        return;
    }
    if (ReadRegStr(cls, "InfPath", val, (DWORD)sizeof(val))) {
        r->pci_1234_inf = ClassifyDispInf(val);
    }
    if (RegOpenKeyExA(cls, "DEFAULT", 0u, KEY_READ, &defk) == ERROR_SUCCESS) {
        if (ReadRegStr(defk, "drv", val, (DWORD)sizeof(val))) {
            r->pci_1234_drv = ClassifyDispDrv(val);
        }
        if (ReadRegStr(defk, "vdd", val, (DWORD)sizeof(val))) {
            r->pci_1234_vdd = ClassifyDispVdd(val);
        }
        if (ReadRegStr(defk, "Mode", val, (DWORD)sizeof(val))) {
            r->pci_1234_mode = ClassifyDispModeStr(val);
        }
        RegCloseKey(defk);
    }
    RegCloseKey(cls);
}

static void
ProbeLiveDisplayPnp(DispReport *r)
{
    HKEY dyn = NULL;
    DWORD idx;
    char sub[64];

    r->pci_1234_inf = "MISSING";
    r->pci_1234_drv = "MISSING";
    r->pci_1234_vdd = "MISSING";
    r->pci_1234_mode = "MISSING";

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
        int is_1234;
        int is_pnp0900;
        int is_disp_class = 0;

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

        is_1234 = StrStartsWithIgnoreCaseA(hwkey, "PCI\\VEN_1234&DEV_1111");
        /* A MONITOR instance may include its parent adapter's ID. Only
         * match the actual legacy VGA device, never its child path. */
        is_pnp0900 = StrStartsWithIgnoreCaseA(hwkey, "ROOT\\*PNP0900\\") ||
                     StrStartsWithIgnoreCaseA(hwkey, "ROOT\\PNP0900\\") ||
                     StrStartsWithIgnoreCaseA(hwkey, "BIOS\\*PNP0900\\") ||
                     StrStartsWithIgnoreCaseA(hwkey, "BIOS\\PNP0900\\");

        cls[0] = '\0';
        drv_rel[0] = '\0';
        if (CopyStrSafe(enum_path, (DWORD)sizeof(enum_path), "Enum\\") &&
            AppendStrSafe(enum_path, (DWORD)sizeof(enum_path), hwkey)) {
            HKEY ek = NULL;
            if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, enum_path, 0u, KEY_READ, &ek) == ERROR_SUCCESS) {
                ReadRegStr(ek, "Class", cls, (DWORD)sizeof(cls));
                ReadRegStr(ek, "Driver", drv_rel, (DWORD)sizeof(drv_rel));
                RegCloseKey(ek);
            }
        }
        is_disp_class = StrEqIgnoreCaseA(cls, "Display");

        if (is_disp_class || is_1234 || is_pnp0900) {
            r->pnp_disp_count++;
            if ((status & DN_HAS_PROBLEM) != 0u || problem != 0u) {
                r->pnp_disp_problem++;
            } else if ((status & DN_STARTED) != 0u) {
                r->pnp_disp_started++;
            }
        }
        if (is_1234 && !r->pci_1234_found) {
            r->pci_1234_found = 1;
            r->pci_1234_status = status;
            r->pci_1234_problem = problem;
            if (drv_rel[0] != '\0') {
                InspectDisplayClass(drv_rel, r);
            }
        } else if (is_pnp0900 && !r->legacy_vga_found) {
            r->legacy_vga_found = 1;
            r->legacy_vga_state = ClassifyDevState(1, status, problem);
            if (!r->pci_1234_found && drv_rel[0] != '\0' &&
                StrEqIgnoreCaseA(r->pci_1234_inf, "MISSING")) {
                InspectDisplayClass(drv_rel, r);
            }
        } else if (is_disp_class && (status & DN_STARTED) != 0u &&
                   !r->pci_1234_found && drv_rel[0] != '\0' &&
                   StrEqIgnoreCaseA(r->pci_1234_inf, "MISSING")) {
            InspectDisplayClass(drv_rel, r);
        }
    }

    RegCloseKey(dyn);
}

static void
RunProbe(DispReport *r)
{
    OSVERSIONINFOA osvi;
    HDC hdc;
    HMODULE hUser;
    EnumDisplayDevicesAFn pEnumDisp;
    char buf[260];
    char dir[220];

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
    r->is_98_or_me = (r->os_platform == VER_PLATFORM_WIN32_WINDOWS &&
                      r->os_major == 4u && r->os_minor >= 10u) ? 1 : 0;
    r->safe_mode = GetSystemMetrics(SM_CLEANBOOT);
    r->monitors = GetSystemMetrics(SM_CMONITORS);
    if (r->monitors <= 0) {
        r->monitors = 1;
    }

    r->csm_vgarom = ProbeVgaRom();

    hdc = GetDC(NULL);
    if (hdc) {
        r->disp_w = GetDeviceCaps(hdc, HORZRES);
        r->disp_h = GetDeviceCaps(hdc, VERTRES);
        r->disp_planes = GetDeviceCaps(hdc, PLANES);
        r->disp_bitspixel = GetDeviceCaps(hdc, BITSPIXEL);
        r->disp_bpp = r->disp_planes * r->disp_bitspixel;
        r->disp_numcolors = GetDeviceCaps(hdc, NUMCOLORS);
        r->disp_paletized = (GetDeviceCaps(hdc, RASTERCAPS) & RC_PALETTE) ? 1 : 0;
        r->disp_vrefresh = GetDeviceCaps(hdc, VREFRESH);
        ReleaseDC(NULL, hdc);
    }

    if (r->disp_bpp == 4 && r->disp_planes == 4) {
        r->disp_mode_class = "VGA_PLANAR_16";
    } else if (r->disp_bpp == 8) {
        r->disp_mode_class = "PALETIZED_256";
    } else if (r->disp_bpp == 15 || r->disp_bpp == 16) {
        r->disp_mode_class = "HIGH_COLOR_16BPP";
    } else if (r->disp_bpp == 24 || r->disp_bpp == 32) {
        r->disp_mode_class = "TRUE_COLOR_24_32BPP";
    } else {
        r->disp_mode_class = "OTHER";
    }

    hUser = GetModuleHandleA("USER32.DLL");
    pEnumDisp = hUser ? (EnumDisplayDevicesAFn)(UINT_PTR)GetProcAddress(hUser, "EnumDisplayDevicesA") : NULL;
    if (pEnumDisp) {
        DWORD i;
        r->enum_disp_avail = 1;
        for (i = 0u; i < 16u; i++) {
            G9xDisplayDeviceA dd;
            ZeroBytes(&dd, (DWORD)sizeof(dd));
            dd.cb = (DWORD)sizeof(dd);
            if (!pEnumDisp(NULL, i, &dd, 0u)) {
                break;
            }
            r->enum_disp_count++;
            if ((dd.StateFlags & 0x00000004u) != 0u || i == 0u) {
                r->enum_disp_primary_flags = dd.StateFlags;
            }
        }
    }

    ZeroBytes(buf, (DWORD)sizeof(buf));
    GetPrivateProfileStringA("boot", "display.drv", "", buf, (DWORD)sizeof(buf), "system.ini");
    r->ini_display_drv = ClassifyDispDrv(buf);

    ZeroBytes(buf, (DWORD)sizeof(buf));
    GetPrivateProfileStringA("boot", "drivers", "", buf, (DWORD)sizeof(buf), "system.ini");
    r->ini_boot_mmsystem = StrContainsIgnoreCaseA(buf, "mmsystem.dll") ? 1 : 0;
    r->ini_boot_power = StrContainsIgnoreCaseA(buf, "power.drv") ? 1 : 0;
    r->ini_g9xpal_reg = StrContainsIgnoreCaseA(buf, "g9xpal.drv") ? 1 : 0;

    ZeroBytes(dir, (DWORD)sizeof(dir));
    if (GetSystemDirectoryA(dir, (DWORD)sizeof(dir)) > 0u) {
        if (CopyStrSafe(buf, (DWORD)sizeof(buf), dir) &&
            AppendStrSafe(buf, (DWORD)sizeof(buf), "\\G9XPAL.DRV")) {
            r->sys_g9xpal_file = FileExistsA(buf) ? 1 : 0;
        }
    }

    ZeroBytes(dir, (DWORD)sizeof(dir));
    if (GetWindowsDirectoryA(dir, (DWORD)sizeof(dir)) > 0u) {
        if (CopyStrSafe(buf, (DWORD)sizeof(buf), dir) &&
            AppendStrSafe(buf, (DWORD)sizeof(buf), "\\INF\\G9XDISP.INF") &&
            FileExistsA(buf)) {
            r->inf_g9xdisp_in_wininf = 1;
        }
        if (!r->inf_g9xdisp_in_wininf &&
            CopyStrSafe(buf, (DWORD)sizeof(buf), dir) &&
            AppendStrSafe(buf, (DWORD)sizeof(buf), "\\INF\\OTHER\\G9XDISP.INF") &&
            FileExistsA(buf)) {
            r->inf_g9xdisp_in_wininf = 1;
        }
    }

    r->legacy_vga_state = "ABSENT";
    ProbeLiveDisplayPnp(r);
    r->pci_1234_state = ClassifyDevState(r->pci_1234_found, r->pci_1234_status, r->pci_1234_problem);

    if (r->inf_g9xdisp_in_wininf) {
        r->takeover_check = "WARN_G9XDISP_IN_WININF";
    } else if (r->is_98_or_me && StrEqIgnoreCaseA(r->pci_1234_inf, "G9XDISP")) {
        r->takeover_check = "WARN_95_INF_ON_NEWER_OS";
    } else {
        r->takeover_check = "OK";
    }

    if (r->is_98_or_me) {
        if (r->ini_g9xpal_reg && !StrEqIgnoreCaseA(r->disp_mode_class, "VGA_PLANAR_16")) {
            r->palette_check = "WARN_G9XPAL_ON_NON_PLANAR";
        } else if (r->ini_g9xpal_reg) {
            r->palette_check = "OPT_IN_VERIFY_CONTROL_BOOT";
        } else {
            r->palette_check = "OMITTED_DEFAULT_OK";
        }
    } else {
        r->palette_check = r->ini_g9xpal_reg ? "REGISTERED" : "NOT_REGISTERED";
    }

    if (r->disp_w <= 0 || r->disp_h <= 0 || r->disp_bpp <= 0) {
        r->pass = 0;
        r->reason = "INVALID_DISPLAY_CAPS";
    } else if (!StrEqIgnoreCaseA(r->takeover_check, "OK")) {
        r->pass = 0;
        r->reason = "TAKEOVER_WARNING";
    } else if (StrEqIgnoreCaseA(r->palette_check, "WARN_G9XPAL_ON_NON_PLANAR")) {
        r->pass = 0;
        r->reason = "PALETTE_WARNING";
    } else if (r->pnp_disp_problem > 0u) {
        r->pass = 0;
        r->reason = "DISP_PNP_PROBLEM";
    } else if (r->pnp_disp_started == 0u && r->safe_mode == 0) {
        r->pass = 0;
        r->reason = "NO_STARTED_DISPLAY_DEVNODE";
    } else if (r->pnp_disp_started > 1u && r->monitors <= 1) {
        r->pass = 0;
        r->reason = "DUPLICATE_DISPLAY_ADAPTER";
    } else if (r->safe_mode != 0) {
        r->pass = 0;
        r->reason = "SAFE_MODE_BOOT";
    } else {
        r->pass = 1;
        r->reason = "DISPLAY_OK";
    }
}

static int
WriteReport(const char *path, const DispReport *r)
{
    StrBuf sb;
    HANDLE hFile;
    DWORD written = 0u;
    BOOL ok;

    BufInit(&sb, g_report_buf, (DWORD)sizeof(g_report_buf));
    BufPutKVStr(&sb, "GLASS9X_DISPLAY_CHECK", "1");
    BufPutKVStr(&sb, "RESULT", r->pass ? "PASS" : "FAIL");
    BufPutKVStr(&sb, "REASON", r->reason ? r->reason : "UNKNOWN");

    BufPutKVStr(&sb, "OS_EDITION", r->os_edition);
    BufPutKVU32(&sb, "OS_MAJOR", r->os_major);
    BufPutKVU32(&sb, "OS_MINOR", r->os_minor);
    BufPutKVU32(&sb, "OS_BUILD", r->os_build);
    BufPutKVU32(&sb, "OS_PLATFORM", r->os_platform);
    BufPutKVI32(&sb, "SAFE_MODE", r->safe_mode);
    BufPutKVI32(&sb, "MONITORS", r->monitors);
    BufPutKVStr(&sb, "CSM_VGAROM", r->csm_vgarom);

    BufPutKVI32(&sb, "DISPLAY_W", r->disp_w);
    BufPutKVI32(&sb, "DISPLAY_H", r->disp_h);
    BufPutKVI32(&sb, "DISPLAY_BPP", r->disp_bpp);
    BufPutKVI32(&sb, "DISPLAY_PLANES", r->disp_planes);
    BufPutKVI32(&sb, "DISPLAY_BITSPIXEL", r->disp_bitspixel);
    BufPutKVI32(&sb, "DISPLAY_NUMCOLORS", r->disp_numcolors);
    BufPutKVI32(&sb, "DISPLAY_PALETIZED", r->disp_paletized);
    BufPutKVI32(&sb, "DISPLAY_VREFRESH", r->disp_vrefresh);
    BufPutKVStr(&sb, "DISPLAY_MODE_CLASS", r->disp_mode_class);

    BufPutKVStr(&sb, "ENUM_DISP_API", r->enum_disp_avail ? "AVAILABLE" : "UNAVAILABLE");
    BufPutKVU32(&sb, "ENUM_DISP_COUNT", r->enum_disp_count);
    BufPutKVHex32(&sb, "ENUM_DISP_PRIMARY_FLAGS", r->enum_disp_primary_flags);

    BufPutKVStr(&sb, "INI_DISPLAY_DRV", r->ini_display_drv);
    BufPutKVStr(&sb, "INI_BOOT_MMSYSTEM", r->ini_boot_mmsystem ? "YES" : "NO");
    BufPutKVStr(&sb, "INI_BOOT_POWER", r->ini_boot_power ? "YES" : "NO");
    BufPutKVStr(&sb, "INI_G9XPAL_REGISTERED", r->ini_g9xpal_reg ? "YES" : "NO");
    BufPutKVStr(&sb, "SYS_G9XPAL_FILE", r->sys_g9xpal_file ? "PRESENT" : "ABSENT");
    BufPutKVStr(&sb, "INF_G9XDISP_IN_WININF", r->inf_g9xdisp_in_wininf ? "PRESENT_HAZARD" : "ABSENT");

    BufPutKVU32(&sb, "PNP_DISP_COUNT", r->pnp_disp_count);
    BufPutKVU32(&sb, "PNP_DISP_STARTED", r->pnp_disp_started);
    BufPutKVU32(&sb, "PNP_DISP_PROBLEM", r->pnp_disp_problem);
    BufPutKVStr(&sb, "PNP_PCI_1234_1111", r->pci_1234_state);
    BufPutKVU32(&sb, "PNP_PCI_1234_1111_PROBLEM", r->pci_1234_problem);
    BufPutKVStr(&sb, "PNP_DISP_INF", r->pci_1234_inf);
    BufPutKVStr(&sb, "PNP_DISP_DRV", r->pci_1234_drv);
    BufPutKVStr(&sb, "PNP_DISP_VDD", r->pci_1234_vdd);
    BufPutKVStr(&sb, "PNP_DISP_MODE", r->pci_1234_mode);
    BufPutKVStr(&sb, "PNP_LEGACY_VGA", r->legacy_vga_state);

    BufPutKVStr(&sb, "TAKEOVER_CHECK", r->takeover_check);
    BufPutKVStr(&sb, "PALETTE_CHECK", r->palette_check);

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
    DispReport rep;

    ParseCommandLine(&cfg);

    if (cfg.show_help) {
        MessageBoxA(
            NULL,
            "Glass9x Win9x Read-Only Display & Palette Validator\r\n\r\n"
            "Usage: G9XDISP.EXE [/out:<file>]\r\n\r\n"
            "Inspects OS version, GDI mode, SYSTEM.INI, G9XPAL.DRV status and\r\n"
            "live PnP display devnodes (zero raw I/O) and writes a sanitized\r\n"
            "report (default: G9XDISP.TXT).\r\n"
            "Exit codes: 0=PASS, 1=FAIL, 2=ERROR.",
            g_app_title,
            MB_OK | MB_ICONINFORMATION);
        ExitProcess(EXIT_CODE_PASS);
    }

    if (cfg.bad_args) {
        MessageBoxA(
            NULL,
            "Invalid arguments.\r\nUsage: G9XDISP.EXE [/out:<file>]",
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
