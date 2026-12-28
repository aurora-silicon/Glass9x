/*
 * Glass9x Win9x Read-Only USB Enumerator & Hotplug Monitor (G9XUSB.EXE)
 *
 * Native Win32 x86 (PE subsystem 4.0, i486, ANSI, zero CRT) read-only USB
 * guest enumeration validator and functional hotplug monitor for Windows 95
 * (including OSR2 / USBSUPP), Windows 98 FE, Windows 98 SE and Windows Me
 * on J516c AuroraCsm.
 *
 * Architectural & safety invariants:
 * - Read-only registry/file/BIOS-memory inspection only; zero registry writes.
 * - Zero PCI config (0xCF8/0xCFC), UHCI/xHCI controller, IDE/AHCI, or storage
 *   hardware accesses.
 * - Sanitized fixed COM1 (0x3F8) diagnostic markers emitted ONLY on verified
 *   Win9x + AuroraCsm hosts (unless /noserial); zero raw VID/PID, serials,
 *   device descriptions, file paths, or user identifiers in reports or serial.
 * - Explicitly distinguishes PnP host controller / root hub startup from
 *   functional non-hub USB device enumeration and started USB class devices
 *   (HID / Keyboard / Mouse / External Hub / Storage / Other), and separates
 *   PS/2 input bridge devices from USB/HID input devices.
 * - Enforces Mac storage isolation checks (flags Apple PCIe 106B, started
 *   ICH9 AHCI 8086:2922, and USB Mass Storage exposure). No audio support.
 */

#ifndef G9XUSB_HOST_E2E
#include <windows.h>
#endif

#define APP_CLASS_NAME     "Glass9xUsbMonitor"
#define APP_WINDOW_TITLE   "Glass9x Win9x USB Monitor"
#define DEFAULT_OUT_PATH   "G9XUSB.TXT"

#define CLIENT_W           468
#define CLIENT_H           364

#define MAX_OUT_PATH       240u
#define REPORT_CAP         6144u
#define SERIAL_LINE_CAP    256u
#define MAX_DYN_NODES      2048u
#define MAX_HIST_KEYS      1024u
#define COUNTER_CAP        999999u

#define TIMER_ID_POLL      1u
#define TIMER_ID_TIMEOUT   2u
#define DEFAULT_POLL_MS    1000u
#define MIN_POLL_MS        250u
#define MAX_POLL_MS        10000u

#define EXIT_CODE_PASS     0u
#define EXIT_CODE_FAIL     1u
#define EXIT_CODE_ERROR    2u

#ifndef SM_CLEANBOOT
#define SM_CLEANBOOT       67
#endif
#ifndef SM_MOUSEWHEELPRESENT
#define SM_MOUSEWHEELPRESENT 75
#endif
#ifndef WM_DEVICECHANGE
#define WM_DEVICECHANGE    0x0219u
#endif

#define G9_DBT_DEVNODES_CHANGED        0x0007u
#define G9_DBT_CONFIGCHANGED           0x0018u
#define G9_DBT_DEVICEARRIVAL           0x8000u
#define G9_DBT_DEVICEREMOVEPENDING     0x8003u
#define G9_DBT_DEVICEREMOVECOMPLETE    0x8004u
#define G9_DBT_DEVTYP_DEVICEINTERFACE  0x00000005u
#define G9_DEVICE_NOTIFY_WINDOW_HANDLE 0x00000000u

#define DN_STARTED         0x00000008u
#define DN_HAS_PROBLEM     0x00000400u

#define BIOS_VGAROM_ADDR   0x000C0000u
#define BIOS_RSDP_ADDR     0x000E0000u
#define BIOS_BANNER_ADDR   0x000FE000u

#define FW_FLAG_VGAROM     0x01u
#define FW_FLAG_RSDP       0x02u
#define FW_FLAG_BANNER     0x04u

typedef struct {
    DWORD Data1;
    WORD  Data2;
    WORD  Data3;
    BYTE  Data4[8];
} G9Guid;

typedef struct {
    DWORD  dbcc_size;
    DWORD  dbcc_devicetype;
    DWORD  dbcc_reserved;
    G9Guid dbcc_classguid;
    char   dbcc_name[1];
} G9DevBroadcastInterfaceA;

#ifndef G9XUSB_HOST_E2E
typedef HANDLE (WINAPI *RegisterDeviceNotificationAFn)(HANDLE, LPVOID, DWORD);
typedef BOOL   (WINAPI *UnregisterDeviceNotificationFn)(HANDLE);
#endif

typedef struct {
    char  *data;
    DWORD  len;
    DWORD  cap;
    int    overflow;
} StrBuf;

typedef struct {
    char   out_path[MAX_OUT_PATH];
    DWORD  timeout_sec;
    DWORD  poll_ms;
    int    monitor_mode;
    int    headless;
    int    require_usb;
    int    require_hid;
    int    forbid_usb_storage;
    int    force_serial;
    int    no_serial;
    int    show_help;
    int    bad_args;
} AppConfig;

typedef struct {
    /* OS & firmware context */
    DWORD       os_major;
    DWORD       os_minor;
    DWORD       os_build;
    DWORD       os_platform;
    const char *os_edition;
    int         is_win9x;
    int         is_98_or_me;
    int         safe_mode;

    DWORD       aurora_fw_flags;
    int         aurora_fw_verified;
    const char *aurora_fw_str;
    int         serial_enabled;
    const char *serial_mode_str;

    /* Win9x USB WDM/VxD stack file presence (read-only) */
    int         stack_ntkern;
    int         stack_uhcd;
    int         stack_usbd;
    int         stack_usbhub;
    int         stack_hidusb;
    int         stack_hidclass;
    int         stack_kbdhid;
    int         stack_mouhid;

    /* Layer 1: PCI USB host controllers & root hubs (PnP startup) */
    int         pci_uhci_found;
    DWORD       pci_uhci_status;
    DWORD       pci_uhci_problem;
    const char *pci_uhci_state;
    const char *pci_uhci_inf;
    const char *pci_uhci_drv;

    int         pci_xhci_found;
    DWORD       pci_xhci_status;
    DWORD       pci_xhci_problem;
    const char *pci_xhci_state;

    DWORD       other_ctrl_total;
    DWORD       other_ctrl_started;
    DWORD       other_ctrl_problem;

    DWORD       pnp_ctrl_started;
    DWORD       root_hub_total;
    DWORD       root_hub_started;
    DWORD       root_hub_problem;
    const char *root_hub_drv;
    int         pnp_usb_host_started;

    /* Layer 2: Live non-root-hub functional USB devices */
    DWORD       usb_dev_live;
    DWORD       usb_dev_started;
    DWORD       usb_dev_problem;
    int         usb_func_enum_active;

    /* Layer 3: Functional USB class devices */
    DWORD       usb_class_hid_started;
    DWORD       usb_class_hid_problem;
    DWORD       usb_class_kbd_started;
    DWORD       usb_class_kbd_problem;
    DWORD       usb_class_mouse_started;
    DWORD       usb_class_mouse_problem;
    DWORD       usb_class_exthub_started;
    DWORD       usb_class_exthub_problem;
    DWORD       usb_class_storage_count;
    DWORD       usb_class_storage_started;
    DWORD       usb_class_other_started;
    DWORD       usb_audio_ignored;
    int         usb_class_hid_input_active;

    /* Historical registry keys (never counted as live) */
    DWORD       reg_usb_history_count;
    DWORD       reg_hid_history_count;

    /* Layer 4: PS/2 input bridge & Win32 input capability summary */
    int         ps2_kbd_found;
    DWORD       ps2_kbd_problem;
    const char *ps2_kbd_bus;
    const char *ps2_kbd_state;

    int         ps2_mouse_found;
    DWORD       ps2_mouse_problem;
    const char *ps2_mouse_bus;
    const char *ps2_mouse_state;

    int         win32_kbd_present;
    int         win32_mouse_present;
    int         win32_mouse_buttons;
    int         win32_mouse_wheel;
    const char *active_input_path;

    /* Storage isolation guard */
    DWORD       apple_pci_found;
    int         ahci_started_unexpected;
    const char *mac_storage_guard;
    const char *usb_storage_guard;

    /* Order-independent live topology digest for hotplug change detection */
    DWORD       topo_xor;
    DWORD       topo_sum;
    DWORD       topo_nodes;

    /* Verdict */
    const char *usb_tier;
    int         pass;
    const char *reason;
} UsbSnapshot;

typedef struct {
    AppConfig   cfg;
    UsbSnapshot cur;
    UsbSnapshot prev;
    int         has_prev;

    DWORD       start_tick;
    DWORD       poll_count;
    DWORD       devchange_count;
    DWORD       arrival_count;
    DWORD       removal_count;
    DWORD       change_count;
    const char *last_event;
    const char *hotplug_api;

    int         busy;
    int         rescan_armed;
    int         close_armed;
    int         report_write_ok;

#ifndef G9XUSB_HOST_E2E
    HWND        hwnd;
    HANDLE      mutex;
    HANDLE      dev_notify[3];
    UnregisterDeviceNotificationFn pUnregDevNotify;
#endif
} AppState;

#ifndef G9XUSB_HOST_E2E
/* Initialized writable globals ensure a valid non-zero PE32 BaseOfData. */
static char g_app_title[] = "Glass9x Win9x USB Enumerator & Hotplug Monitor";
static RECT g_banner_rc   = {   0,   0, CLIENT_W, 30 };
static RECT g_rescan_rc   = { 296, 324, 372, 352 };
static RECT g_close_rc    = { 380, 324, 456, 352 };

static const G9Guid g_usb_notify_guids[3] = {
    /* GUID_DEVINTERFACE_USB_DEVICE {A5DCBF10-6530-11D2-901F-00C04FB951ED} */
    { 0xA5DCBF10u, 0x6530u, 0x11D2u, { 0x90u, 0x1Fu, 0x00u, 0xC0u, 0x4Fu, 0xB9u, 0x51u, 0xEDu } },
    /* GUID_DEVINTERFACE_USB_HUB    {F18A0E88-C30C-11D0-8815-00A0C906BED8} */
    { 0xF18A0E88u, 0xC30Cu, 0x11D0u, { 0x88u, 0x15u, 0x00u, 0xA0u, 0xC9u, 0x06u, 0xBEu, 0xD8u } },
    /* GUID_DEVINTERFACE_HID        {4D1E55B2-F16F-11CF-88CB-001111000030} */
    { 0x4D1E55B2u, 0xF16Fu, 0x11CFu, { 0x88u, 0xCBu, 0x00u, 0x11u, 0x11u, 0x00u, 0x00u, 0x30u } }
};
#endif

static AppState g_app;
static char g_report_buf[REPORT_CAP];
static char g_serial_buf[SERIAL_LINE_CAP];

/* Scratch buffers in static BSS keep Win9x stack frames small (<512 B). */
static char g_hwkey_buf[256];
static char g_enum_path_buf[288];
static char g_cls_buf[64];
static char g_drv_buf[64];
static char g_hwid_buf[384];
static char g_compid_buf[384];
static char g_val_buf[128];
static char g_sub_buf[64];

/* ------------------------------------------------------------------------- */
/* Minimal zero-CRT memory, string, hash & buffer helpers                    */
/* ------------------------------------------------------------------------- */

static void
ZeroBytes(void *ptr, DWORD count)
{
    volatile unsigned char *p = (volatile unsigned char *)ptr;
    DWORD i;
    for (i = 0u; i < count; i++) {
        p[i] = 0u;
    }
}

static void
CopyBytes(void *dst, const void *src, DWORD count)
{
    volatile unsigned char *d = (volatile unsigned char *)dst;
    const volatile unsigned char *s = (const volatile unsigned char *)src;
    DWORD i;
    for (i = 0u; i < count; i++) {
        d[i] = s[i];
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

static int
ParseU32(const char *s, DWORD *out_val)
{
    DWORD val = 0u;
    DWORD i = 0u;
    if (!s || s[0] == '\0') {
        return 0;
    }
    while (s[i] != '\0') {
        char c = s[i];
        DWORD digit;
        if (c < '0' || c > '9') {
            return 0;
        }
        digit = (DWORD)(c - '0');
        if (val > (0xFFFFFFFFu - digit) / 10u) {
            return 0;
        }
        val = val * 10u + digit;
        i++;
    }
    *out_val = val;
    return 1;
}

static DWORD
SatIncCap(DWORD v, DWORD cap)
{
    return (v < cap) ? (v + 1u) : cap;
}

static BYTE
SumBytes(const BYTE *p, DWORD n)
{
    BYTE s = 0u;
    DWORD i;
    for (i = 0u; i < n; i++) {
        s = (BYTE)(s + p[i]);
    }
    return s;
}

static DWORD
RdLe32(const BYTE *p)
{
    return (DWORD)p[0] |
           ((DWORD)p[1] << 8) |
           ((DWORD)p[2] << 16) |
           ((DWORD)p[3] << 24);
}

static DWORD
Fnv1aInit(void)
{
    return 2166136261u;
}

static DWORD
Fnv1aByte(DWORD h, BYTE b)
{
    return (h ^ (DWORD)b) * 16777619u;
}

static DWORD
Fnv1aStrLower(DWORD h, const char *s)
{
    DWORD i = 0u;
    if (!s) {
        return h;
    }
    while (s[i] != '\0') {
        h = Fnv1aByte(h, (BYTE)AsciiLower(s[i]));
        i++;
    }
    return Fnv1aByte(h, 0u);
}

static DWORD
Fnv1aU32(DWORD h, DWORD v)
{
    h = Fnv1aByte(h, (BYTE)(v & 0xFFu));
    h = Fnv1aByte(h, (BYTE)((v >> 8) & 0xFFu));
    h = Fnv1aByte(h, (BYTE)((v >> 16) & 0xFFu));
    h = Fnv1aByte(h, (BYTE)((v >> 24) & 0xFFu));
    return h;
}

static void
TopoMixNode(UsbSnapshot *s, const char *hwkey, DWORD status, DWORD problem, const char *drv)
{
    DWORD h1 = Fnv1aInit();
    DWORD h2 = 0x9E3779B9u;

    h1 = Fnv1aStrLower(h1, hwkey);
    h1 = Fnv1aU32(h1, status);
    h1 = Fnv1aU32(h1, problem);
    h1 = Fnv1aStrLower(h1, drv);

    h2 = Fnv1aU32(h2, h1 ^ 0xA5A55A5Au);
    h2 = Fnv1aStrLower(h2, hwkey);
    h2 = Fnv1aU32(h2, (status << 5) ^ problem);

    /* Order-independent commutative combination prevents false hotplug churn. */
    s->topo_xor ^= h1;
    s->topo_sum += h2;
    s->topo_nodes = SatIncCap(s->topo_nodes, COUNTER_CAP);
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

/* ------------------------------------------------------------------------- */
/* Platform boundary (read-only BIOS/FS/registry + gated COM1 serial marker) */
/* ------------------------------------------------------------------------- */

static int
ReadBiosMem(DWORD addr, BYTE *dst, DWORD len)
{
#ifdef G9XUSB_HOST_E2E
    return g9_e2e_read_bios(addr, dst, len);
#else
    const volatile BYTE *src;
    DWORD i;
    if (len == 0u || addr < 0x000C0000u || len > 0x00040000u ||
        addr + len > 0x00100000u) {
        return 0;
    }
    src = (const volatile BYTE *)(UINT_PTR)addr;
    if (IsBadReadPtr((const void *)(UINT_PTR)addr, (UINT_PTR)len)) {
        return 0;
    }
    for (i = 0u; i < len; i++) {
        dst[i] = src[i];
    }
    return 1;
#endif
}

/*
 * Sanitized fixed COM1 (0x3F8) diagnostic marker byte emitter.
 * Strictly gated by: Win9x platform AND read-only AuroraCsm firmware attestation
 * AND serial enabled. Never touches PCI config, USB, IDE, or storage ports.
 */
static void
SerialEmitRawByte(BYTE ch)
{
#ifdef G9XUSB_HOST_E2E
    g9_e2e_serial_byte(ch);
#else
    __asm__ __volatile__("outb %%al,%%dx" : : "a"(ch), "d"((WORD)0x3F8));
#endif
}

static void
SerialEmitLine(const UsbSnapshot *s, const char *line)
{
    DWORD i;
    if (!s->serial_enabled || !s->is_win9x || !s->aurora_fw_verified || !line) {
        return;
    }
    for (i = 0u; line[i] != '\0'; i++) {
        BYTE c = (BYTE)line[i];
        if (c == '\r' || c == '\n' || (c >= 0x20u && c <= 0x7Eu)) {
            SerialEmitRawByte(c);
        }
    }
}

static int
FileExistsA(const char *path)
{
#ifdef G9XUSB_HOST_E2E
    return g9_e2e_file_exists(path);
#else
    DWORD attr = GetFileAttributesA(path);
    return (attr != 0xFFFFFFFFu) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0u);
#endif
}

static int
WriteReportFile(const char *path, const char *data, DWORD len)
{
#ifdef G9XUSB_HOST_E2E
    return g9_e2e_write_file(path, data, len);
#else
    HANDLE hFile;
    DWORD written_total = 0u;
    hFile = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        return 0;
    }
    while (written_total < len) {
        DWORD chunk = 0u;
        if (!WriteFile(hFile, data + written_total, len - written_total, &chunk, NULL) ||
            chunk == 0u) {
            CloseHandle(hFile);
            return 0;
        }
        written_total += chunk;
    }
    if (!FlushFileBuffers(hFile)) {
        CloseHandle(hFile);
        return 0;
    }
    return CloseHandle(hFile) ? 1 : 0;
#endif
}

/* ------------------------------------------------------------------------- */
/* Command-line parsing (zero CRT, handles quoted Win9x paths)               */
/* ------------------------------------------------------------------------- */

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
ParseCommandLine(AppConfig *cfg, const char *cmdline)
{
    const char *p = cmdline;
    char tok[MAX_OUT_PATH + 24u];
    int truncated = 0;

    ZeroBytes(cfg, (DWORD)sizeof(*cfg));
    CopyStrSafe(cfg->out_path, MAX_OUT_PATH, DEFAULT_OUT_PATH);
    cfg->poll_ms = DEFAULT_POLL_MS;

    if (!p) {
        return;
    }

    /* Skip executable name (arg0). */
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
            if (StrEqIgnoreCaseA(arg, "probe")) {
                cfg->monitor_mode = 0;
                continue;
            }
            if (StrEqIgnoreCaseA(arg, "monitor")) {
                cfg->monitor_mode = 1;
                continue;
            }
            if (StrEqIgnoreCaseA(arg, "headless")) {
                cfg->headless = 1;
                continue;
            }
            if (StrEqIgnoreCaseA(arg, "require-usb")) {
                cfg->require_usb = 1;
                continue;
            }
            if (StrEqIgnoreCaseA(arg, "require-hid")) {
                cfg->require_hid = 1;
                continue;
            }
            if (StrEqIgnoreCaseA(arg, "no-usb-storage")) {
                cfg->forbid_usb_storage = 1;
                continue;
            }
            if (StrEqIgnoreCaseA(arg, "serial")) {
                cfg->force_serial = 1;
                cfg->no_serial = 0;
                continue;
            }
            if (StrEqIgnoreCaseA(arg, "noserial")) {
                cfg->no_serial = 1;
                cfg->force_serial = 0;
                continue;
            }
            if (StrStartsWithIgnoreCaseA(arg, "out:")) {
                const char *path = arg + 4;
                if (path[0] == '\0' || !CopyStrSafe(cfg->out_path, MAX_OUT_PATH, path)) {
                    cfg->bad_args = 1;
                    return;
                }
                continue;
            }
            if (StrStartsWithIgnoreCaseA(arg, "timeout:")) {
                DWORD secs = 0u;
                if (!ParseU32(arg + 8, &secs) || secs == 0u || secs > 86400u) {
                    cfg->bad_args = 1;
                    return;
                }
                cfg->timeout_sec = secs;
                continue;
            }
            if (StrStartsWithIgnoreCaseA(arg, "poll:")) {
                DWORD ms = 0u;
                if (!ParseU32(arg + 5, &ms) || ms < MIN_POLL_MS || ms > MAX_POLL_MS) {
                    cfg->bad_args = 1;
                    return;
                }
                cfg->poll_ms = ms;
                continue;
            }
        }
        cfg->bad_args = 1;
        return;
    }
}

/* ------------------------------------------------------------------------- */
/* Read-only OS, AuroraCsm firmware, stack file, and registry helpers        */
/* ------------------------------------------------------------------------- */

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

static DWORD
ProbeAuroraFw(void)
{
    BYTE buf[64];
    DWORD flags = 0u;

    /* 1. AuroraCsm VGA Option ROM at 0x000C0000 */
    if (ReadBiosMem(BIOS_VGAROM_ADDR, buf, 64u)) {
        WORD pcir_off = (WORD)((WORD)buf[0x18] | ((WORD)buf[0x19] << 8));
        if (buf[0] == 0x55u && buf[1] == 0xAAu && pcir_off == 0x0038u &&
            buf[0x1A] == 'A' && buf[0x1B] == 'u' && buf[0x1C] == 'r' && buf[0x1D] == 'o' &&
            buf[0x1E] == 'r' && buf[0x1F] == 'a' && buf[0x20] == ' ' && buf[0x21] == 'C' &&
            buf[0x22] == 'S' && buf[0x23] == 'M' && buf[0x24] == ' ' && buf[0x25] == 'V' &&
            buf[0x38] == 'P' && buf[0x39] == 'C' && buf[0x3A] == 'I' && buf[0x3B] == 'R' &&
            buf[0x3C] == 0x34u && buf[0x3D] == 0x12u && buf[0x3E] == 0x11u && buf[0x3F] == 0x11u) {
            flags |= FW_FLAG_VGAROM;
        }
    }

    /* 2. AuroraCsm ACPI RSDP at 0x000E0000 */
    if (ReadBiosMem(BIOS_RSDP_ADDR, buf, 36u)) {
        if (buf[0] == 'R' && buf[1] == 'S' && buf[2] == 'D' && buf[3] == ' ' &&
            buf[4] == 'P' && buf[5] == 'T' && buf[6] == 'R' && buf[7] == ' ' &&
            buf[9] == 'A' && buf[10] == 'U' && buf[11] == 'R' &&
            buf[12] == 'O' && buf[13] == 'R' && buf[14] == 'A' &&
            SumBytes(buf, 20u) == 0u) {
            if (buf[15] < 2u || (RdLe32(buf + 20u) == 36u && SumBytes(buf, 36u) == 0u)) {
                flags |= FW_FLAG_RSDP;
            }
        }
    }

    /* 3. AuroraCsm Legacy BIOS banner at 0x000FE000 */
    if (ReadBiosMem(BIOS_BANNER_ADDR, buf, 32u)) {
        if (buf[0] == 'A' && buf[1] == 'u' && buf[2] == 'r' && buf[3] == 'o' &&
            buf[4] == 'r' && buf[5] == 'a' && buf[6] == ' ' &&
            buf[7] == 'C' && buf[8] == 'S' && buf[9] == 'M') {
            flags |= FW_FLAG_BANNER;
        }
    }

    return flags;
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

/* Read REG_SZ or REG_MULTI_SZ, normalizing internal NULs to ',' for scanning. */
static int
ReadRegMultiOrSz(HKEY key, const char *name, char *buf, DWORD cap)
{
    DWORD type = 0u;
    DWORD sz = cap;
    DWORD i;
    if (cap < 2u) {
        return 0;
    }
    buf[0] = '\0';
    if (RegQueryValueExA(key, name, NULL, &type, (LPBYTE)buf, &sz) != ERROR_SUCCESS) {
        return 0;
    }
    if ((type != REG_SZ && type != REG_MULTI_SZ) || sz == 0u || sz > cap) {
        buf[0] = '\0';
        return 0;
    }
    if (type == REG_MULTI_SZ) {
        DWORD end = (sz > 1u) ? (sz - 1u) : 0u;
        for (i = 0u; i < end; i++) {
            if (buf[i] == '\0') {
                buf[i] = ',';
            }
        }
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
        *out_val = RdLe32(raw);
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
        if (problem == 28u) {
            return "PROBLEM_28";
        }
        if (problem == 22u) {
            return "PROBLEM_22";
        }
        return "PROBLEM";
    }
    if ((status & DN_STARTED) != 0u) {
        return "STARTED";
    }
    return "STOPPED";
}

static const char *
ClassifyBus(const char *hwkey)
{
    if (StrStartsWithIgnoreCaseA(hwkey, "ACPI\\")) {
        return "ACPI";
    }
    if (StrStartsWithIgnoreCaseA(hwkey, "ROOT\\")) {
        return "ROOT";
    }
    if (StrStartsWithIgnoreCaseA(hwkey, "BIOS\\")) {
        return "BIOS";
    }
    if (StrStartsWithIgnoreCaseA(hwkey, "HID\\")) {
        return "HID";
    }
    if (StrStartsWithIgnoreCaseA(hwkey, "USB\\")) {
        return "USB";
    }
    return "OTHER";
}

static const char *
ClassifyUsbInf(const char *s)
{
    if (s[0] == '\0') {
        return "MISSING";
    }
    if (StrContainsIgnoreCaseA(s, "usbport.inf")) {
        return "USBPORT_INF";
    }
    if (StrContainsIgnoreCaseA(s, "usb.inf")) {
        return "USB_INF";
    }
    if (StrContainsIgnoreCaseA(s, "hiddev.inf")) {
        return "HIDDEV_INF";
    }
    if (StrContainsIgnoreCaseA(s, "input.inf")) {
        return "INPUT_INF";
    }
    if (StrContainsIgnoreCaseA(s, "usbstor.inf")) {
        return "USBSTOR_INF";
    }
    return "CUSTOM";
}

static const char *
ClassifyUsbDriver(const char *ntmp, const char *devl, const char *mdrv)
{
    if (StrContainsIgnoreCaseA(ntmp, "uhcd.sys") || StrContainsIgnoreCaseA(devl, "uhcd.sys")) {
        return "UHCD";
    }
    if (StrContainsIgnoreCaseA(ntmp, "openhci.sys") || StrContainsIgnoreCaseA(devl, "openhci.sys")) {
        return "OPENHCI";
    }
    if (StrContainsIgnoreCaseA(ntmp, "usbhub.sys") || StrContainsIgnoreCaseA(devl, "usbhub.sys")) {
        return "USBHUB";
    }
    if (StrContainsIgnoreCaseA(ntmp, "hidusb.sys") || StrContainsIgnoreCaseA(devl, "hidusb.sys")) {
        return "HIDUSB";
    }
    if (StrContainsIgnoreCaseA(ntmp, "hidclass.sys") || StrContainsIgnoreCaseA(devl, "hidclass.sys")) {
        return "HIDCLASS";
    }
    if (StrContainsIgnoreCaseA(ntmp, "kbdhid.vxd") || StrContainsIgnoreCaseA(devl, "kbdhid.vxd")) {
        return "KBDHID";
    }
    if (StrContainsIgnoreCaseA(ntmp, "mouhid.vxd") || StrContainsIgnoreCaseA(devl, "mouhid.vxd") ||
        StrContainsIgnoreCaseA(mdrv, "mouhid.vxd")) {
        return "MOUHID";
    }
    if (StrContainsIgnoreCaseA(ntmp, "usbstor.sys") || StrContainsIgnoreCaseA(devl, "usbstor.sys")) {
        return "USBSTOR";
    }
    if (StrContainsIgnoreCaseA(ntmp, "usbd.sys") || StrContainsIgnoreCaseA(devl, "usbd.sys")) {
        return "USBD";
    }
    if (StrContainsIgnoreCaseA(devl, "*ntkern") || StrContainsIgnoreCaseA(devl, "ntkern.vxd")) {
        return "NTKERN";
    }
    if (ntmp[0] == '\0' && devl[0] == '\0' && mdrv[0] == '\0') {
        return "MISSING";
    }
    return "CUSTOM";
}

static int
CheckSysFile(const char *base_dir, const char *rel)
{
    char path[280];
    if (!base_dir || base_dir[0] == '\0') {
        return 0;
    }
    if (!CopyStrSafe(path, (DWORD)sizeof(path), base_dir)) {
        return 0;
    }
    if (path[StrLenA(path) - 1u] != '\\') {
        if (!AppendStrSafe(path, (DWORD)sizeof(path), "\\")) {
            return 0;
        }
    }
    if (!AppendStrSafe(path, (DWORD)sizeof(path), rel)) {
        return 0;
    }
    return FileExistsA(path);
}

static void
ProbeUsbStackFiles(UsbSnapshot *s)
{
    char win_dir[220];
    char sys_dir[220];

    ZeroBytes(win_dir, (DWORD)sizeof(win_dir));
    ZeroBytes(sys_dir, (DWORD)sizeof(sys_dir));
    (void)GetWindowsDirectoryA(win_dir, (DWORD)sizeof(win_dir));
    (void)GetSystemDirectoryA(sys_dir, (DWORD)sizeof(sys_dir));

    s->stack_ntkern = CheckSysFile(sys_dir, "VMM32\\NTKERN.VXD") ||
                      CheckSysFile(sys_dir, "NTKERN.VXD");
    s->stack_uhcd   = CheckSysFile(sys_dir, "DRIVERS\\UHCD.SYS") ||
                      CheckSysFile(win_dir, "SYSTEM32\\DRIVERS\\UHCD.SYS");
    s->stack_usbd   = CheckSysFile(sys_dir, "DRIVERS\\USBD.SYS") ||
                      CheckSysFile(win_dir, "SYSTEM32\\DRIVERS\\USBD.SYS");
    s->stack_usbhub = CheckSysFile(sys_dir, "DRIVERS\\USBHUB.SYS") ||
                      CheckSysFile(win_dir, "SYSTEM32\\DRIVERS\\USBHUB.SYS");
    s->stack_hidusb = CheckSysFile(sys_dir, "DRIVERS\\HIDUSB.SYS") ||
                      CheckSysFile(win_dir, "SYSTEM32\\DRIVERS\\HIDUSB.SYS");
    s->stack_hidclass = CheckSysFile(sys_dir, "DRIVERS\\HIDCLASS.SYS") ||
                        CheckSysFile(win_dir, "SYSTEM32\\DRIVERS\\HIDCLASS.SYS");
    s->stack_kbdhid = CheckSysFile(sys_dir, "KBDHID.VXD") ||
                      CheckSysFile(sys_dir, "VMM32\\KBDHID.VXD") ||
                      CheckSysFile(win_dir, "SYSTEM32\\DRIVERS\\KBDHID.VXD");
    s->stack_mouhid = CheckSysFile(sys_dir, "MOUHID.VXD") ||
                      CheckSysFile(sys_dir, "VMM32\\MOUHID.VXD") ||
                      CheckSysFile(win_dir, "SYSTEM32\\DRIVERS\\MOUHID.VXD");
}

static void
InspectClassDriverKey(const char *drv_rel, const char **out_inf, const char **out_drv)
{
    char path[256];
    char ntmp[64];
    char devl[64];
    char mdrv[64];
    HKEY cls = NULL;

    if (out_inf) {
        *out_inf = "MISSING";
    }
    if (out_drv) {
        *out_drv = "MISSING";
    }
    if (!drv_rel || drv_rel[0] == '\0') {
        return;
    }
    if (!CopyStrSafe(path, (DWORD)sizeof(path), "System\\CurrentControlSet\\Services\\Class\\") ||
        !AppendStrSafe(path, (DWORD)sizeof(path), drv_rel)) {
        return;
    }
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0u, KEY_READ, &cls) != ERROR_SUCCESS) {
        return;
    }
    if (out_inf && ReadRegStr(cls, "InfPath", g_val_buf, (DWORD)sizeof(g_val_buf))) {
        *out_inf = ClassifyUsbInf(g_val_buf);
    }
    ntmp[0] = '\0';
    devl[0] = '\0';
    mdrv[0] = '\0';
    (void)ReadRegStr(cls, "NTMPDriver", ntmp, (DWORD)sizeof(ntmp));
    (void)ReadRegStr(cls, "DevLoader", devl, (DWORD)sizeof(devl));
    (void)ReadRegStr(cls, "MouseDriver", mdrv, (DWORD)sizeof(mdrv));
    if (out_drv) {
        *out_drv = ClassifyUsbDriver(ntmp, devl, mdrv);
    }
    RegCloseKey(cls);
}

static DWORD
CountNonRootSubkeys(const char *subpath, int skip_root_hub)
{
    HKEY hk = NULL;
    DWORD idx;
    DWORD count = 0u;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, subpath, 0u, KEY_READ, &hk) != ERROR_SUCCESS) {
        return 0u;
    }
    for (idx = 0u; idx < MAX_HIST_KEYS; idx++) {
        DWORD len = (DWORD)sizeof(g_sub_buf);
        if (RegEnumKeyExA(hk, idx, g_sub_buf, &len, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) {
            break;
        }
        if (skip_root_hub && StrStartsWithIgnoreCaseA(g_sub_buf, "ROOT_HUB")) {
            continue;
        }
        count++;
    }
    RegCloseKey(hk);
    return count;
}

static int
MatchesAnyToken(const char *a, const char *b, const char *needle)
{
    return StrContainsIgnoreCaseA(a, needle) || StrContainsIgnoreCaseA(b, needle);
}

static void
ProbeLivePnp(UsbSnapshot *s)
{
    HKEY dyn = NULL;
    DWORD idx;

    s->pci_uhci_state  = "ABSENT";
    s->pci_uhci_inf    = "MISSING";
    s->pci_uhci_drv    = "MISSING";
    s->pci_xhci_state  = "ABSENT";
    s->root_hub_drv    = "MISSING";
    s->ps2_kbd_bus     = "NONE";
    s->ps2_kbd_state   = "ABSENT";
    s->ps2_mouse_bus   = "NONE";
    s->ps2_mouse_state = "ABSENT";

    if (RegOpenKeyExA(HKEY_DYN_DATA, "Config Manager\\Enum", 0u, KEY_READ, &dyn) != ERROR_SUCCESS) {
        return;
    }

    for (idx = 0u; idx < MAX_DYN_NODES; idx++) {
        DWORD sub_len = (DWORD)sizeof(g_sub_buf);
        HKEY node = NULL;
        DWORD status = 0u;
        DWORD problem = 0u;
        int is_problem;
        int is_started;
        const char *drv_inf = "MISSING";
        const char *drv_kind = "MISSING";

        if (RegEnumKeyExA(dyn, idx, g_sub_buf, &sub_len, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) {
            break;
        }
        if (RegOpenKeyExA(dyn, g_sub_buf, 0u, KEY_READ, &node) != ERROR_SUCCESS) {
            continue;
        }
        if (!ReadRegStr(node, "HardWareKey", g_hwkey_buf, (DWORD)sizeof(g_hwkey_buf))) {
            RegCloseKey(node);
            continue;
        }
        (void)ReadRegDwordOrBin4(node, "Status", &status);
        (void)ReadRegDwordOrBin4(node, "Problem", &problem);
        RegCloseKey(node);

        is_problem = ((status & DN_HAS_PROBLEM) != 0u || problem != 0u) ? 1 : 0;
        is_started = (!is_problem && (status & DN_STARTED) != 0u) ? 1 : 0;

        g_cls_buf[0] = '\0';
        g_drv_buf[0] = '\0';
        g_hwid_buf[0] = '\0';
        g_compid_buf[0] = '\0';
        if (CopyStrSafe(g_enum_path_buf, (DWORD)sizeof(g_enum_path_buf), "Enum\\") &&
            AppendStrSafe(g_enum_path_buf, (DWORD)sizeof(g_enum_path_buf), g_hwkey_buf)) {
            HKEY ek = NULL;
            if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, g_enum_path_buf, 0u, KEY_READ, &ek) == ERROR_SUCCESS) {
                (void)ReadRegStr(ek, "Class", g_cls_buf, (DWORD)sizeof(g_cls_buf));
                (void)ReadRegStr(ek, "Driver", g_drv_buf, (DWORD)sizeof(g_drv_buf));
                (void)ReadRegMultiOrSz(ek, "HardwareID", g_hwid_buf, (DWORD)sizeof(g_hwid_buf));
                (void)ReadRegMultiOrSz(ek, "CompatibleIDs", g_compid_buf, (DWORD)sizeof(g_compid_buf));
                RegCloseKey(ek);
            }
        }

        /* 1. Storage isolation checks (Apple PCIe 106B & ICH9 AHCI 8086:2922) */
        if (StrStartsWithIgnoreCaseA(g_hwkey_buf, "PCI\\VEN_106B")) {
            s->apple_pci_found++;
            TopoMixNode(s, g_hwkey_buf, status, problem, g_drv_buf);
            continue;
        }
        if (StrStartsWithIgnoreCaseA(g_hwkey_buf, "PCI\\VEN_8086&DEV_2922")) {
            if (is_started) {
                s->ahci_started_unexpected = 1;
            }
            continue;
        }

        /* 2. AuroraCsm Intel PIIX3 UHCI (PCI 00:01.2, 8086:7020) */
        if (StrStartsWithIgnoreCaseA(g_hwkey_buf, "PCI\\VEN_8086&DEV_7020")) {
            s->pci_uhci_found = 1;
            s->pci_uhci_status = status;
            s->pci_uhci_problem = problem;
            s->pci_uhci_state = ClassifyDevState(1, status, problem);
            if (g_drv_buf[0] != '\0') {
                InspectClassDriverKey(g_drv_buf, &s->pci_uhci_inf, &s->pci_uhci_drv);
            }
            if (is_started) {
                s->pnp_ctrl_started++;
            }
            TopoMixNode(s, g_hwkey_buf, status, problem, g_drv_buf);
            continue;
        }

        /* 3. AuroraCsm QEMU xHCI (PCI 00:05.0, 1B36:000D) */
        if (StrStartsWithIgnoreCaseA(g_hwkey_buf, "PCI\\VEN_1B36&DEV_000D")) {
            s->pci_xhci_found = 1;
            s->pci_xhci_status = status;
            s->pci_xhci_problem = problem;
            if (is_started) {
                s->pci_xhci_state = "STARTED_UNEXPECTED";
            } else {
                s->pci_xhci_state = ClassifyDevState(1, status, problem);
            }
            TopoMixNode(s, g_hwkey_buf, status, problem, g_drv_buf);
            continue;
        }

        /* 4. Any other PCI USB host controller (PCI\CC_0C03xx or Class=USB) */
        if (StrStartsWithIgnoreCaseA(g_hwkey_buf, "PCI\\") &&
            (MatchesAnyToken(g_hwid_buf, g_compid_buf, "PCI\\CC_0C03") ||
             StrEqIgnoreCaseA(g_cls_buf, "USB"))) {
            s->other_ctrl_total++;
            if (is_problem) {
                s->other_ctrl_problem++;
            } else if (is_started) {
                s->other_ctrl_started++;
                s->pnp_ctrl_started++;
            }
            TopoMixNode(s, g_hwkey_buf, status, problem, g_drv_buf);
            continue;
        }

        /* 5. USB Root Hub (explicitly separated from functional non-hub devices!) */
        if (StrStartsWithIgnoreCaseA(g_hwkey_buf, "USB\\ROOT_HUB")) {
            s->root_hub_total++;
            if (is_problem) {
                s->root_hub_problem++;
            } else if (is_started) {
                s->root_hub_started++;
            }
            if (g_drv_buf[0] != '\0') {
                InspectClassDriverKey(g_drv_buf, NULL, &drv_kind);
                if (!StrEqIgnoreCaseA(drv_kind, "MISSING")) {
                    s->root_hub_drv = drv_kind;
                }
            }
            TopoMixNode(s, g_hwkey_buf, status, problem, g_drv_buf);
            continue;
        }

        /* 6. USB Mass Storage child bus (USBSTOR\...) */
        if (StrStartsWithIgnoreCaseA(g_hwkey_buf, "USBSTOR\\")) {
            s->usb_class_storage_count++;
            if (is_started) {
                s->usb_class_storage_started++;
            }
            TopoMixNode(s, g_hwkey_buf, status, problem, g_drv_buf);
            continue;
        }

        /* 7. Non-root-hub live USB devices (USB\VID_... etc.) */
        if (StrStartsWithIgnoreCaseA(g_hwkey_buf, "USB\\")) {
            int is_audio;
            int is_storage;
            int is_exthub;
            int is_hid;
            int is_kbd;
            int is_mouse;

            if (g_drv_buf[0] != '\0') {
                InspectClassDriverKey(g_drv_buf, &drv_inf, &drv_kind);
            }

            /* No audio: explicitly account and skip USB Audio Class (01). */
            is_audio = MatchesAnyToken(g_hwid_buf, g_compid_buf, "USB\\CLASS_01") ||
                       StrEqIgnoreCaseA(g_cls_buf, "MEDIA");
            if (is_audio) {
                s->usb_audio_ignored++;
                TopoMixNode(s, g_hwkey_buf, status, problem, g_drv_buf);
                continue;
            }

            s->usb_dev_live++;
            if (is_problem) {
                s->usb_dev_problem++;
            } else if (is_started) {
                s->usb_dev_started++;
            }

            is_storage = MatchesAnyToken(g_hwid_buf, g_compid_buf, "USB\\CLASS_08") ||
                         StrEqIgnoreCaseA(drv_inf, "USBSTOR_INF") ||
                         StrEqIgnoreCaseA(drv_kind, "USBSTOR");
            is_exthub  = MatchesAnyToken(g_hwid_buf, g_compid_buf, "USB\\CLASS_09") ||
                         StrEqIgnoreCaseA(drv_kind, "USBHUB");
            is_hid     = MatchesAnyToken(g_hwid_buf, g_compid_buf, "USB\\CLASS_03") ||
                         StrEqIgnoreCaseA(g_cls_buf, "HIDClass") ||
                         StrEqIgnoreCaseA(g_cls_buf, "HID") ||
                         StrEqIgnoreCaseA(drv_kind, "HIDUSB") ||
                         StrEqIgnoreCaseA(drv_kind, "HIDCLASS");
            is_kbd     = StrEqIgnoreCaseA(g_cls_buf, "Keyboard") ||
                         StrEqIgnoreCaseA(drv_kind, "KBDHID");
            is_mouse   = StrEqIgnoreCaseA(g_cls_buf, "Mouse") ||
                         StrEqIgnoreCaseA(drv_kind, "MOUHID");

            if (is_storage) {
                s->usb_class_storage_count++;
                if (is_started) {
                    s->usb_class_storage_started++;
                }
            } else if (is_exthub) {
                if (is_problem) {
                    s->usb_class_exthub_problem++;
                } else if (is_started) {
                    s->usb_class_exthub_started++;
                }
            } else if (is_kbd) {
                if (is_problem) {
                    s->usb_class_kbd_problem++;
                } else if (is_started) {
                    s->usb_class_kbd_started++;
                }
            } else if (is_mouse) {
                if (is_problem) {
                    s->usb_class_mouse_problem++;
                } else if (is_started) {
                    s->usb_class_mouse_started++;
                }
            } else if (is_hid) {
                if (is_problem) {
                    s->usb_class_hid_problem++;
                } else if (is_started) {
                    s->usb_class_hid_started++;
                }
            } else if (is_started && g_drv_buf[0] != '\0' &&
                       !StrEqIgnoreCaseA(g_cls_buf, "Unknown")) {
                s->usb_class_other_started++;
            }

            TopoMixNode(s, g_hwkey_buf, status, problem, g_drv_buf);
            continue;
        }

        /* 8. HID class child devices (HID\VID_... -> KBDHID / MOUHID / HID) */
        if (StrStartsWithIgnoreCaseA(g_hwkey_buf, "HID\\")) {
            int is_kbd;
            int is_mouse;

            if (g_drv_buf[0] != '\0') {
                InspectClassDriverKey(g_drv_buf, &drv_inf, &drv_kind);
            }

            is_kbd = StrEqIgnoreCaseA(g_cls_buf, "Keyboard") ||
                     StrEqIgnoreCaseA(drv_kind, "KBDHID") ||
                     MatchesAnyToken(g_hwid_buf, g_compid_buf, "HID_DEVICE_SYSTEM_KEYBOARD") ||
                     MatchesAnyToken(g_hwid_buf, g_compid_buf, "UP:0001_U:0006");
            is_mouse = StrEqIgnoreCaseA(g_cls_buf, "Mouse") ||
                       StrEqIgnoreCaseA(drv_kind, "MOUHID") ||
                       MatchesAnyToken(g_hwid_buf, g_compid_buf, "HID_DEVICE_SYSTEM_MOUSE") ||
                       MatchesAnyToken(g_hwid_buf, g_compid_buf, "UP:0001_U:0002");

            if (is_problem) {
                s->usb_class_hid_problem++;
                if (is_kbd) {
                    s->usb_class_kbd_problem++;
                }
                if (is_mouse) {
                    s->usb_class_mouse_problem++;
                }
            } else if (is_started) {
                s->usb_class_hid_started++;
                if (is_kbd) {
                    s->usb_class_kbd_started++;
                }
                if (is_mouse) {
                    s->usb_class_mouse_started++;
                }
            }

            TopoMixNode(s, g_hwkey_buf, status, problem, g_drv_buf);
            continue;
        }

        /* 9. PS/2 input bridge devices (explicitly separated from USB/HID!) */
        if (StrStartsWithIgnoreCaseA(g_hwkey_buf, "ROOT\\") ||
            StrStartsWithIgnoreCaseA(g_hwkey_buf, "BIOS\\") ||
            StrStartsWithIgnoreCaseA(g_hwkey_buf, "ACPI\\")) {
            int is_ps2_kbd = StrContainsIgnoreCaseA(g_hwkey_buf, "PNP0303") ||
                             StrEqIgnoreCaseA(g_cls_buf, "Keyboard");
            int is_ps2_mouse = StrContainsIgnoreCaseA(g_hwkey_buf, "PNP0F13") ||
                               StrContainsIgnoreCaseA(g_hwkey_buf, "PNP0F0E") ||
                               StrContainsIgnoreCaseA(g_hwkey_buf, "PNP0F03") ||
                               StrEqIgnoreCaseA(g_cls_buf, "Mouse");

            if (is_ps2_kbd && (!s->ps2_kbd_found || is_started)) {
                s->ps2_kbd_found = 1;
                s->ps2_kbd_problem = problem;
                s->ps2_kbd_bus = ClassifyBus(g_hwkey_buf);
                s->ps2_kbd_state = ClassifyDevState(1, status, problem);
                TopoMixNode(s, g_hwkey_buf, status, problem, g_drv_buf);
            }
            if (is_ps2_mouse && (!s->ps2_mouse_found || is_started)) {
                s->ps2_mouse_found = 1;
                s->ps2_mouse_problem = problem;
                s->ps2_mouse_bus = ClassifyBus(g_hwkey_buf);
                s->ps2_mouse_state = ClassifyDevState(1, status, problem);
                TopoMixNode(s, g_hwkey_buf, status, problem, g_drv_buf);
            }
        }
    }

    RegCloseKey(dyn);
}

static void
RunUsbProbe(UsbSnapshot *s, const AppConfig *cfg)
{
    OSVERSIONINFOA osvi;
    DWORD func_class_started;
    int ps2_active;
    int usb_hid_active;

    ZeroBytes(s, (DWORD)sizeof(*s));
    ZeroBytes(&osvi, (DWORD)sizeof(osvi));
    osvi.dwOSVersionInfoSize = (DWORD)sizeof(osvi);
    if (GetVersionExA(&osvi)) {
        s->os_major = osvi.dwMajorVersion;
        s->os_minor = osvi.dwMinorVersion;
        s->os_build = osvi.dwBuildNumber & 0xFFFFu;
        s->os_platform = osvi.dwPlatformId;
        s->os_edition = ClassifyOsEdition(
            s->os_platform, s->os_major, s->os_minor, s->os_build, osvi.szCSDVersion);
    } else {
        s->os_edition = "UNKNOWN";
    }

    s->is_win9x = (s->os_platform == VER_PLATFORM_WIN32_WINDOWS && s->os_major == 4u) ? 1 : 0;
    s->is_98_or_me = (s->is_win9x && s->os_minor >= 10u) ? 1 : 0;
    s->safe_mode = GetSystemMetrics(SM_CLEANBOOT);

    s->aurora_fw_flags = ProbeAuroraFw();
    s->aurora_fw_verified = (s->aurora_fw_flags != 0u) ? 1 : 0;
    s->aurora_fw_str = s->aurora_fw_verified ? "AURORA_CSM" : "ABSENT";

    if (cfg->no_serial) {
        s->serial_enabled = 0;
        s->serial_mode_str = "DISABLED_BY_FLAG";
    } else if (!s->is_win9x) {
        s->serial_enabled = 0;
        s->serial_mode_str = "SKIPPED_NON_WIN9X";
    } else if (!s->aurora_fw_verified) {
        s->serial_enabled = 0;
        s->serial_mode_str = "SKIPPED_NO_AURORA_FW";
    } else {
        s->serial_enabled = 1;
        s->serial_mode_str = "ENABLED_COM1_3F8";
    }

    s->win32_kbd_present   = (GetKeyboardType(0) > 0) ? 1 : 0;
    s->win32_mouse_present = GetSystemMetrics(SM_MOUSEPRESENT) ? 1 : 0;
    s->win32_mouse_buttons = GetSystemMetrics(SM_CMOUSEBUTTONS);
    s->win32_mouse_wheel   = GetSystemMetrics(SM_MOUSEWHEELPRESENT) ? 1 : 0;

    ProbeUsbStackFiles(s);
    ProbeLivePnp(s);

    s->reg_usb_history_count = CountNonRootSubkeys("Enum\\USB", 1);
    s->reg_hid_history_count = CountNonRootSubkeys("Enum\\HID", 0);

    s->pnp_usb_host_started =
        (s->pnp_ctrl_started > 0u && s->root_hub_started > 0u && s->root_hub_problem == 0u) ? 1 : 0;
    s->usb_func_enum_active =
        (s->pnp_usb_host_started && s->usb_dev_started > 0u) ? 1 : 0;
    s->usb_class_hid_input_active =
        (s->usb_class_kbd_started > 0u || s->usb_class_mouse_started > 0u) ? 1 : 0;

    ps2_active = (StrEqIgnoreCaseA(s->ps2_kbd_state, "STARTED") ||
                  StrEqIgnoreCaseA(s->ps2_mouse_state, "STARTED")) ? 1 : 0;
    usb_hid_active = s->usb_class_hid_input_active;

    if (usb_hid_active && ps2_active) {
        s->active_input_path = "USB_HID_AND_PS2";
    } else if (usb_hid_active) {
        s->active_input_path = "USB_HID_ONLY";
    } else if (ps2_active) {
        s->active_input_path = "PS2_BRIDGE_ONLY";
    } else {
        s->active_input_path = "NONE";
    }

    if (s->apple_pci_found > 0u) {
        s->mac_storage_guard = "FAIL_APPLE_PCI_EXPOSED";
    } else if (s->ahci_started_unexpected) {
        s->mac_storage_guard = "FAIL_AHCI_STARTED";
    } else {
        s->mac_storage_guard = "OK_NO_MAC_STORAGE";
    }
    s->usb_storage_guard = (s->usb_class_storage_count > 0u) ? "PRESENT" : "NONE";

    func_class_started = s->usb_class_hid_started +
                         s->usb_class_kbd_started +
                         s->usb_class_mouse_started +
                         s->usb_class_exthub_started +
                         s->usb_class_other_started +
                         s->usb_class_storage_started;

    /* Verdict strictly separates PnP startup from functional USB & class devices. */
    if (s->safe_mode != 0) {
        s->usb_tier = "TIER_ERR_PROBLEM";
        s->pass = 0;
        s->reason = "SAFE_MODE_BOOT";
    } else if (s->apple_pci_found > 0u) {
        s->usb_tier = "TIER_ERR_PROBLEM";
        s->pass = 0;
        s->reason = "APPLE_PCI_STORAGE_EXPOSED";
    } else if (s->ahci_started_unexpected) {
        s->usb_tier = "TIER_ERR_PROBLEM";
        s->pass = 0;
        s->reason = "AHCI_UNEXPECTED_BINDING";
    } else if (cfg->forbid_usb_storage && s->usb_class_storage_count > 0u) {
        s->usb_tier = "TIER_ERR_PROBLEM";
        s->pass = 0;
        s->reason = "USB_STORAGE_FORBIDDEN";
    } else if (StrEqIgnoreCaseA(s->pci_xhci_state, "STARTED_UNEXPECTED")) {
        s->usb_tier = "TIER_ERR_PROBLEM";
        s->pass = 0;
        s->reason = "XHCI_UNEXPECTED_BINDING";
    } else if (s->pci_uhci_found && StrEqIgnoreCaseA(s->pci_uhci_state, "PROBLEM")) {
        s->usb_tier = "TIER_ERR_PROBLEM";
        s->pass = 0;
        s->reason = "UHCI_CONTROLLER_PROBLEM";
    } else if (s->pci_uhci_found && StrEqIgnoreCaseA(s->pci_uhci_state, "PROBLEM_28") &&
               s->stack_uhcd) {
        s->usb_tier = "TIER_ERR_PROBLEM";
        s->pass = 0;
        s->reason = "UHCI_UNBOUND_WITH_STACK";
    } else if (s->other_ctrl_problem > 0u) {
        s->usb_tier = "TIER_ERR_PROBLEM";
        s->pass = 0;
        s->reason = "USB_CONTROLLER_PROBLEM";
    } else if (s->root_hub_problem > 0u) {
        s->usb_tier = "TIER_ERR_PROBLEM";
        s->pass = 0;
        s->reason = "ROOT_HUB_PROBLEM";
    } else if (s->pnp_ctrl_started > 0u && s->root_hub_started == 0u) {
        s->usb_tier = "TIER_ERR_PROBLEM";
        s->pass = 0;
        s->reason = "ROOT_HUB_MISSING";
    } else if (s->usb_dev_problem > 0u || s->usb_class_hid_problem > 0u ||
               s->usb_class_kbd_problem > 0u || s->usb_class_mouse_problem > 0u ||
               s->usb_class_exthub_problem > 0u) {
        s->usb_tier = "TIER_ERR_PROBLEM";
        s->pass = 0;
        s->reason = "USB_DEVICE_OR_CLASS_PROBLEM";
    } else if (!s->pnp_usb_host_started) {
        s->usb_tier = "TIER_0_NO_USB_STACK_OR_DISABLED";
        if (cfg->require_hid) {
            s->pass = 0;
            s->reason = "NO_USB_HID_CLASS_DEVICE";
        } else if (cfg->require_usb) {
            s->pass = 0;
            s->reason = "NO_USB_HOST_OR_DEVICES";
        } else {
            s->pass = 1;
            s->reason = "USB_DISABLED_OR_NO_WIN95_STACK";
        }
    } else if (!s->usb_func_enum_active) {
        s->usb_tier = "TIER_1_PNP_HOST_ONLY";
        if (cfg->require_hid) {
            s->pass = 0;
            s->reason = "NO_USB_HID_CLASS_DEVICE";
        } else if (cfg->require_usb) {
            s->pass = 0;
            s->reason = "PNP_HOST_ONLY_NOT_FUNCTIONAL";
        } else {
            s->pass = 1;
            s->reason = "USB_PNP_HOST_ONLY_NO_DEVICES";
        }
    } else if (func_class_started == 0u) {
        s->usb_tier = "TIER_2_FUNC_USB_NO_CLASS";
        if (cfg->require_hid) {
            s->pass = 0;
            s->reason = "NO_USB_HID_CLASS_DEVICE";
        } else {
            s->pass = 1;
            s->reason = "USB_DEVICES_WITHOUT_CLASS_DRIVER";
        }
    } else {
        s->usb_tier = "TIER_3_FUNC_CLASS_READY";
        if (cfg->require_hid && !s->usb_class_hid_input_active) {
            s->pass = 0;
            s->reason = "NO_USB_HID_CLASS_DEVICE";
        } else {
            s->pass = 1;
            s->reason = "USB_FUNC_CLASS_READY";
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Sanitized fixed serial marker emission (allow-listed tokens + counts)     */
/* ------------------------------------------------------------------------- */

static void
EmitSerialStart(const UsbSnapshot *s, const AppConfig *cfg)
{
    StrBuf sb;
    BufInit(&sb, g_serial_buf, (DWORD)sizeof(g_serial_buf));
    BufPutStr(&sb, "[G9XUSB] start mode=");
    BufPutStr(&sb, cfg->monitor_mode ? "MONITOR" : "PROBE");
    BufPutStr(&sb, " os=");
    BufPutStr(&sb, s->os_edition);
    BufPutStr(&sb, "\r\n");
    SerialEmitLine(s, sb.data);
}

static void
EmitSerialSnapshot(const UsbSnapshot *s)
{
    StrBuf sb;

    BufInit(&sb, g_serial_buf, (DWORD)sizeof(g_serial_buf));
    BufPutStr(&sb, "[G9XUSB] ctrl uhci=");
    BufPutStr(&sb, s->pci_uhci_state);
    BufPutStr(&sb, " xhci=");
    BufPutStr(&sb, s->pci_xhci_state);
    BufPutStr(&sb, " other_started=");
    BufPutU32(&sb, s->other_ctrl_started);
    BufPutStr(&sb, " roothub_started=");
    BufPutU32(&sb, s->root_hub_started);
    BufPutStr(&sb, " roothub_problem=");
    BufPutU32(&sb, s->root_hub_problem);
    BufPutStr(&sb, "\r\n");
    SerialEmitLine(s, sb.data);

    BufInit(&sb, g_serial_buf, (DWORD)sizeof(g_serial_buf));
    BufPutStr(&sb, "[G9XUSB] stack ntkern=");
    BufPutU32(&sb, (DWORD)s->stack_ntkern);
    BufPutStr(&sb, " uhcd=");
    BufPutU32(&sb, (DWORD)s->stack_uhcd);
    BufPutStr(&sb, " usbd=");
    BufPutU32(&sb, (DWORD)s->stack_usbd);
    BufPutStr(&sb, " usbhub=");
    BufPutU32(&sb, (DWORD)s->stack_usbhub);
    BufPutStr(&sb, " hidusb=");
    BufPutU32(&sb, (DWORD)s->stack_hidusb);
    BufPutStr(&sb, " hidclass=");
    BufPutU32(&sb, (DWORD)s->stack_hidclass);
    BufPutStr(&sb, " kbdhid=");
    BufPutU32(&sb, (DWORD)s->stack_kbdhid);
    BufPutStr(&sb, " mouhid=");
    BufPutU32(&sb, (DWORD)s->stack_mouhid);
    BufPutStr(&sb, "\r\n");
    SerialEmitLine(s, sb.data);

    BufInit(&sb, g_serial_buf, (DWORD)sizeof(g_serial_buf));
    BufPutStr(&sb, "[G9XUSB] func pnp_host=");
    BufPutU32(&sb, (DWORD)s->pnp_usb_host_started);
    BufPutStr(&sb, " usb_dev_started=");
    BufPutU32(&sb, s->usb_dev_started);
    BufPutStr(&sb, " usb_dev_problem=");
    BufPutU32(&sb, s->usb_dev_problem);
    BufPutStr(&sb, " hid=");
    BufPutU32(&sb, s->usb_class_hid_started);
    BufPutStr(&sb, " kbd=");
    BufPutU32(&sb, s->usb_class_kbd_started);
    BufPutStr(&sb, " mouse=");
    BufPutU32(&sb, s->usb_class_mouse_started);
    BufPutStr(&sb, " exthub=");
    BufPutU32(&sb, s->usb_class_exthub_started);
    BufPutStr(&sb, " stor=");
    BufPutU32(&sb, s->usb_class_storage_count);
    BufPutStr(&sb, " other=");
    BufPutU32(&sb, s->usb_class_other_started);
    BufPutStr(&sb, "\r\n");
    SerialEmitLine(s, sb.data);

    BufInit(&sb, g_serial_buf, (DWORD)sizeof(g_serial_buf));
    BufPutStr(&sb, "[G9XUSB] input path=");
    BufPutStr(&sb, s->active_input_path);
    BufPutStr(&sb, " ps2_kbd=");
    BufPutStr(&sb, s->ps2_kbd_state);
    BufPutStr(&sb, " ps2_mouse=");
    BufPutStr(&sb, s->ps2_mouse_state);
    BufPutStr(&sb, "\r\n");
    SerialEmitLine(s, sb.data);

    BufInit(&sb, g_serial_buf, (DWORD)sizeof(g_serial_buf));
    BufPutStr(&sb, "[G9XUSB] guard mac_storage=");
    BufPutStr(&sb, s->mac_storage_guard);
    BufPutStr(&sb, " usb_storage=");
    BufPutStr(&sb, s->usb_storage_guard);
    BufPutStr(&sb, "\r\n");
    SerialEmitLine(s, sb.data);

    BufInit(&sb, g_serial_buf, (DWORD)sizeof(g_serial_buf));
    BufPutStr(&sb, "[G9XUSB] tier ");
    BufPutStr(&sb, s->usb_tier);
    BufPutStr(&sb, "\r\n");
    SerialEmitLine(s, sb.data);
}

static void
EmitSerialHotplug(const AppState *st, const char *kind)
{
    StrBuf sb;
    BufInit(&sb, g_serial_buf, (DWORD)sizeof(g_serial_buf));
    BufPutStr(&sb, "[G9XUSB] hotplug kind=");
    BufPutStr(&sb, kind);
    BufPutStr(&sb, " devchange=");
    BufPutU32(&sb, st->devchange_count);
    BufPutStr(&sb, " arrivals=");
    BufPutU32(&sb, st->arrival_count);
    BufPutStr(&sb, " removals=");
    BufPutU32(&sb, st->removal_count);
    BufPutStr(&sb, " changes=");
    BufPutU32(&sb, st->change_count);
    BufPutStr(&sb, "\r\n");
    SerialEmitLine(&st->cur, sb.data);
}

static void
EmitSerialDone(const UsbSnapshot *s)
{
    StrBuf sb;
    BufInit(&sb, g_serial_buf, (DWORD)sizeof(g_serial_buf));
    BufPutStr(&sb, "[G9XUSB] result ");
    BufPutStr(&sb, s->pass ? "PASS" : "FAIL");
    BufPutStr(&sb, " reason=");
    BufPutStr(&sb, s->reason);
    BufPutStr(&sb, "\r\n");
    SerialEmitLine(s, sb.data);
    SerialEmitLine(s, "[G9XUSB] done\r\n");
}

/* ------------------------------------------------------------------------- */
/* Sanitized repeatable key=value report generator                           */
/* ------------------------------------------------------------------------- */

static int
WriteUsbReport(AppState *st)
{
    const UsbSnapshot *s = &st->cur;
    StrBuf sb;

    BufInit(&sb, g_report_buf, (DWORD)sizeof(g_report_buf));
    BufPutKVStr(&sb, "GLASS9X_USB_CHECK", "1");
    BufPutKVStr(&sb, "MODE", st->cfg.monitor_mode ? "MONITOR" : "PROBE");
    BufPutKVStr(&sb, "RESULT", s->pass ? "PASS" : "FAIL");
    BufPutKVStr(&sb, "REASON", s->reason ? s->reason : "UNKNOWN");
    BufPutKVStr(&sb, "USB_TIER", s->usb_tier ? s->usb_tier : "UNKNOWN");

    BufPutKVStr(&sb, "OS_EDITION", s->os_edition);
    BufPutKVU32(&sb, "OS_MAJOR", s->os_major);
    BufPutKVU32(&sb, "OS_MINOR", s->os_minor);
    BufPutKVU32(&sb, "OS_BUILD", s->os_build);
    BufPutKVU32(&sb, "OS_PLATFORM", s->os_platform);
    BufPutKVI32(&sb, "SAFE_MODE", s->safe_mode);
    BufPutKVStr(&sb, "AURORA_FW", s->aurora_fw_str);
    BufPutKVStr(&sb, "SERIAL_MARKERS", s->serial_mode_str);

    /* Win9x USB stack files */
    BufPutKVStr(&sb, "STACK_NTKERN", s->stack_ntkern ? "PRESENT" : "ABSENT");
    BufPutKVStr(&sb, "STACK_UHCD", s->stack_uhcd ? "PRESENT" : "ABSENT");
    BufPutKVStr(&sb, "STACK_USBD", s->stack_usbd ? "PRESENT" : "ABSENT");
    BufPutKVStr(&sb, "STACK_USBHUB", s->stack_usbhub ? "PRESENT" : "ABSENT");
    BufPutKVStr(&sb, "STACK_HIDUSB", s->stack_hidusb ? "PRESENT" : "ABSENT");
    BufPutKVStr(&sb, "STACK_HIDCLASS", s->stack_hidclass ? "PRESENT" : "ABSENT");
    BufPutKVStr(&sb, "STACK_KBDHID", s->stack_kbdhid ? "PRESENT" : "ABSENT");
    BufPutKVStr(&sb, "STACK_MOUHID", s->stack_mouhid ? "PRESENT" : "ABSENT");

    /* Layer 1: Host controllers & root hubs (PnP driver startup) */
    BufPutKVStr(&sb, "PCI_UHCI_8086_7020", s->pci_uhci_state);
    BufPutKVU32(&sb, "PCI_UHCI_8086_7020_PROBLEM", s->pci_uhci_problem);
    BufPutKVStr(&sb, "PCI_UHCI_8086_7020_INF", s->pci_uhci_inf);
    BufPutKVStr(&sb, "PCI_UHCI_8086_7020_DRV", s->pci_uhci_drv);
    BufPutKVStr(&sb, "PCI_XHCI_1B36_000D", s->pci_xhci_state);
    BufPutKVU32(&sb, "PCI_XHCI_1B36_000D_PROBLEM", s->pci_xhci_problem);
    BufPutKVU32(&sb, "PCI_USB_OTHER_TOTAL", s->other_ctrl_total);
    BufPutKVU32(&sb, "PCI_USB_OTHER_STARTED", s->other_ctrl_started);
    BufPutKVU32(&sb, "PCI_USB_OTHER_PROBLEM", s->other_ctrl_problem);
    BufPutKVU32(&sb, "PNP_CTRL_STARTED_COUNT", s->pnp_ctrl_started);
    BufPutKVU32(&sb, "PNP_ROOT_HUB_TOTAL", s->root_hub_total);
    BufPutKVU32(&sb, "PNP_ROOT_HUB_STARTED", s->root_hub_started);
    BufPutKVU32(&sb, "PNP_ROOT_HUB_PROBLEM", s->root_hub_problem);
    BufPutKVStr(&sb, "PNP_ROOT_HUB_DRV", s->root_hub_drv);
    BufPutKVStr(&sb, "PNP_USB_HOST_STARTED", s->pnp_usb_host_started ? "YES" : "NO");

    /* Layer 2: Functional non-hub USB enumeration */
    BufPutKVU32(&sb, "USB_DEV_LIVE_COUNT", s->usb_dev_live);
    BufPutKVU32(&sb, "USB_DEV_STARTED_COUNT", s->usb_dev_started);
    BufPutKVU32(&sb, "USB_DEV_PROBLEM_COUNT", s->usb_dev_problem);
    BufPutKVStr(&sb, "USB_FUNC_ENUM_ACTIVE", s->usb_func_enum_active ? "YES" : "NO");

    /* Layer 3: Functional USB class devices */
    BufPutKVU32(&sb, "USB_CLASS_HID_STARTED", s->usb_class_hid_started);
    BufPutKVU32(&sb, "USB_CLASS_HID_PROBLEM", s->usb_class_hid_problem);
    BufPutKVU32(&sb, "USB_CLASS_KBD_STARTED", s->usb_class_kbd_started);
    BufPutKVU32(&sb, "USB_CLASS_KBD_PROBLEM", s->usb_class_kbd_problem);
    BufPutKVU32(&sb, "USB_CLASS_MOUSE_STARTED", s->usb_class_mouse_started);
    BufPutKVU32(&sb, "USB_CLASS_MOUSE_PROBLEM", s->usb_class_mouse_problem);
    BufPutKVU32(&sb, "USB_CLASS_EXTHUB_STARTED", s->usb_class_exthub_started);
    BufPutKVU32(&sb, "USB_CLASS_EXTHUB_PROBLEM", s->usb_class_exthub_problem);
    BufPutKVU32(&sb, "USB_CLASS_STORAGE_COUNT", s->usb_class_storage_count);
    BufPutKVU32(&sb, "USB_CLASS_STORAGE_STARTED", s->usb_class_storage_started);
    BufPutKVU32(&sb, "USB_CLASS_OTHER_STARTED", s->usb_class_other_started);
    BufPutKVU32(&sb, "USB_AUDIO_IGNORED_COUNT", s->usb_audio_ignored);
    BufPutKVStr(&sb, "USB_CLASS_HID_INPUT_ACTIVE", s->usb_class_hid_input_active ? "YES" : "NO");

    /* Historical registry entries (non-live) */
    BufPutKVU32(&sb, "REG_ENUM_USB_HISTORY_COUNT", s->reg_usb_history_count);
    BufPutKVU32(&sb, "REG_ENUM_HID_HISTORY_COUNT", s->reg_hid_history_count);

    /* Layer 4: Input path & storage isolation guard */
    BufPutKVStr(&sb, "ACTIVE_INPUT_PATH", s->active_input_path);
    BufPutKVStr(&sb, "PS2_KBD_BUS", s->ps2_kbd_bus);
    BufPutKVStr(&sb, "PS2_KBD_STATE", s->ps2_kbd_state);
    BufPutKVU32(&sb, "PS2_KBD_PROBLEM", s->ps2_kbd_problem);
    BufPutKVStr(&sb, "PS2_MOUSE_BUS", s->ps2_mouse_bus);
    BufPutKVStr(&sb, "PS2_MOUSE_STATE", s->ps2_mouse_state);
    BufPutKVU32(&sb, "PS2_MOUSE_PROBLEM", s->ps2_mouse_problem);
    BufPutKVI32(&sb, "WIN32_KBD_PRESENT", s->win32_kbd_present);
    BufPutKVI32(&sb, "WIN32_MOUSE_PRESENT", s->win32_mouse_present);
    BufPutKVI32(&sb, "WIN32_MOUSE_BUTTONS", s->win32_mouse_buttons);
    BufPutKVI32(&sb, "WIN32_MOUSE_WHEEL", s->win32_mouse_wheel);
    BufPutKVStr(&sb, "MAC_STORAGE_GUARD", s->mac_storage_guard);
    BufPutKVStr(&sb, "USB_STORAGE_GUARD", s->usb_storage_guard);

    /* Hotplug monitor counters */
    BufPutKVStr(&sb, "HOTPLUG_API", st->hotplug_api ? st->hotplug_api : "PROBE_ONLY");
    BufPutKVU32(&sb, "HOTPLUG_POLLS", st->poll_count);
    BufPutKVU32(&sb, "HOTPLUG_DEVCHANGE", st->devchange_count);
    BufPutKVU32(&sb, "HOTPLUG_ARRIVALS", st->arrival_count);
    BufPutKVU32(&sb, "HOTPLUG_REMOVALS", st->removal_count);
    BufPutKVU32(&sb, "HOTPLUG_CHANGES", st->change_count);
    BufPutKVStr(&sb, "HOTPLUG_LAST_EVENT", st->last_event ? st->last_event : "NONE");

    if (sb.overflow) {
        st->report_write_ok = 0;
        return 0;
    }

    st->report_write_ok = WriteReportFile(st->cfg.out_path, sb.data, sb.len);
    return st->report_write_ok;
}

/* ------------------------------------------------------------------------- */
/* Live hotplug diff engine (order-independent topology comparison)          */
/* ------------------------------------------------------------------------- */

static int
MonitorPollStep(AppState *st, int from_devchange, DWORD dbt_event)
{
    int changed = 0;
    const char *kind = NULL;

    if (st->busy) {
        return 0;
    }
    st->busy = 1;

    if (from_devchange) {
        st->devchange_count = SatIncCap(st->devchange_count, COUNTER_CAP);
    }
    st->poll_count = SatIncCap(st->poll_count, COUNTER_CAP);

    RunUsbProbe(&st->cur, &st->cfg);

    if (!st->has_prev) {
        CopyBytes(&st->prev, &st->cur, (DWORD)sizeof(UsbSnapshot));
        st->has_prev = 1;
        st->last_event = "INITIAL";
        EmitSerialStart(&st->cur, &st->cfg);
        EmitSerialSnapshot(&st->cur);
        if (st->cfg.monitor_mode) {
            SerialEmitLine(&st->cur, "[G9XUSB] monitor ready\r\n");
        }
        (void)WriteUsbReport(st);
        st->busy = 0;
        return 1;
    }

    if (st->cur.topo_xor != st->prev.topo_xor ||
        st->cur.topo_sum != st->prev.topo_sum ||
        st->cur.topo_nodes != st->prev.topo_nodes ||
        st->cur.usb_dev_live != st->prev.usb_dev_live ||
        st->cur.usb_dev_started != st->prev.usb_dev_started ||
        st->cur.usb_class_hid_started != st->prev.usb_class_hid_started ||
        st->cur.usb_class_kbd_started != st->prev.usb_class_kbd_started ||
        st->cur.usb_class_mouse_started != st->prev.usb_class_mouse_started ||
        st->cur.usb_class_storage_count != st->prev.usb_class_storage_count ||
        st->cur.pnp_ctrl_started != st->prev.pnp_ctrl_started ||
        st->cur.root_hub_started != st->prev.root_hub_started) {
        changed = 1;
        if (st->cur.usb_dev_live > st->prev.usb_dev_live ||
            st->cur.topo_nodes > st->prev.topo_nodes ||
            dbt_event == G9_DBT_DEVICEARRIVAL) {
            st->arrival_count = SatIncCap(st->arrival_count, COUNTER_CAP);
            kind = "ARRIVAL";
        } else if (st->cur.usb_dev_live < st->prev.usb_dev_live ||
                   st->cur.topo_nodes < st->prev.topo_nodes ||
                   dbt_event == G9_DBT_DEVICEREMOVECOMPLETE) {
            st->removal_count = SatIncCap(st->removal_count, COUNTER_CAP);
            kind = "REMOVAL";
        } else {
            st->change_count = SatIncCap(st->change_count, COUNTER_CAP);
            kind = "STATE_CHANGE";
        }
        st->last_event = kind;
        CopyBytes(&st->prev, &st->cur, (DWORD)sizeof(UsbSnapshot));
        EmitSerialHotplug(st, kind);
        EmitSerialSnapshot(&st->cur);
        (void)WriteUsbReport(st);
    } else if (from_devchange &&
               (dbt_event == G9_DBT_DEVICEARRIVAL ||
                dbt_event == G9_DBT_DEVICEREMOVECOMPLETE ||
                dbt_event == G9_DBT_DEVNODES_CHANGED ||
                dbt_event == G9_DBT_CONFIGCHANGED)) {
        /* Record WM_DEVICECHANGE delivery without fabricating an arrival/removal. */
        st->last_event = "DEVCHANGE_NO_DIFF";
        EmitSerialHotplug(st, "DEVCHANGE");
        (void)WriteUsbReport(st);
    }

    st->busy = 0;
    return changed;
}

#ifndef G9XUSB_HOST_E2E

/* ------------------------------------------------------------------------- */
/* 16-color VGA-safe Win9x monitor GUI                                       */
/* ------------------------------------------------------------------------- */

static void
PaintBox(HDC hdc, const RECT *r, COLORREF c, int frame)
{
    HBRUSH br = CreateSolidBrush(c);
    if (br) {
        if (frame) {
            FrameRect(hdc, r, br);
        } else {
            FillRect(hdc, r, br);
        }
        DeleteObject(br);
    }
}

static void
DrawRow(HDC hdc, int idx, const char *lbl, const char *val, COLORREF vc)
{
    int y = 40 + idx * 24;
    RECT rl = { 20, y, 168, y + 22 };
    RECT rv = { 172, y, CLIENT_W - 20, y + 22 };
    SetTextColor(hdc, RGB(0, 0, 0));
    DrawTextA(hdc, lbl, -1, &rl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SetTextColor(hdc, vc);
    DrawTextA(hdc, val, -1, &rv, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    if (idx < 9) {
        RECT sep = { 18, y + 23, CLIENT_W - 18, y + 24 };
        PaintBox(hdc, &sep, RGB(192, 192, 192), 0);
    }
}

static void
PaintWindow(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    HFONT fnt;
    HGDIOBJ oldf;
    RECT cli;
    RECT card = { 12, 36, CLIENT_W - 12, 286 };
    RECT foot = { 12, 294, CLIENT_W - 12, 318 };
    RECT stat = { 12, 324, 288, 352 };
    COLORREF bg = RGB(0, 0, 128);
    COLORREF fg = RGB(255, 255, 255);
    const UsbSnapshot *s = &g_app.cur;
    char line[128];
    StrBuf sb;

    if (!hdc) {
        return;
    }

    fnt = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    if (!fnt) {
        fnt = (HFONT)GetStockObject(SYSTEM_FONT);
    }
    oldf = fnt ? SelectObject(hdc, fnt) : NULL;
    SetBkMode(hdc, TRANSPARENT);
    GetClientRect(hwnd, &cli);
    PaintBox(hdc, &cli, RGB(192, 192, 192), 0);

    BufInit(&sb, line, (DWORD)sizeof(line));
    if (StrEqIgnoreCaseA(s->usb_tier, "TIER_3_FUNC_CLASS_READY")) {
        bg = RGB(0, 128, 0);
        BufPutStr(&sb, "USB FUNCTIONAL: ");
        BufPutU32(&sb, s->usb_dev_started);
        BufPutStr(&sb, " dev / HID kbd=");
        BufPutU32(&sb, s->usb_class_kbd_started);
        BufPutStr(&sb, " mouse=");
        BufPutU32(&sb, s->usb_class_mouse_started);
    } else if (StrEqIgnoreCaseA(s->usb_tier, "TIER_2_FUNC_USB_NO_CLASS")) {
        bg = RGB(0, 128, 128);
        BufPutStr(&sb, "USB DEVICES PRESENT (NO CLASS DRIVER)");
    } else if (StrEqIgnoreCaseA(s->usb_tier, "TIER_1_PNP_HOST_ONLY")) {
        bg = RGB(0, 0, 128);
        BufPutStr(&sb, "USB PNP HOST ONLY (0 FUNCTIONAL DEVICES)");
    } else if (StrEqIgnoreCaseA(s->usb_tier, "TIER_0_NO_USB_STACK_OR_DISABLED")) {
        bg = RGB(255, 255, 0);
        fg = RGB(0, 0, 0);
        BufPutStr(&sb, "USB DISABLED OR NO WIN95 USB STACK");
    } else {
        bg = RGB(128, 0, 0);
        BufPutStr(&sb, "USB PROBLEM: ");
        BufPutStr(&sb, s->reason);
    }
    PaintBox(hdc, &g_banner_rc, bg, 0);
    SetTextColor(hdc, fg);
    DrawTextA(hdc, sb.data, -1, &g_banner_rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    PaintBox(hdc, &card, RGB(255, 255, 255), 0);
    PaintBox(hdc, &card, RGB(128, 128, 128), 1);

    BufInit(&sb, line, (DWORD)sizeof(line));
    BufPutStr(&sb, s->os_edition);
    BufPutStr(&sb, " | FW=");
    BufPutStr(&sb, s->aurora_fw_str);
    BufPutStr(&sb, " | Serial=");
    BufPutStr(&sb, s->serial_enabled ? "ON" : "OFF");
    DrawRow(hdc, 0, "Guest / Firmware", sb.data, RGB(0, 0, 0));

    BufInit(&sb, line, (DWORD)sizeof(line));
    BufPutStr(&sb, s->pci_uhci_state);
    BufPutStr(&sb, " (");
    BufPutStr(&sb, s->pci_uhci_drv);
    BufPutStr(&sb, ") | RootHub=");
    BufPutU32(&sb, s->root_hub_started);
    DrawRow(hdc, 1, "PIIX3 UHCI 8086:7020", sb.data,
            StrEqIgnoreCaseA(s->pci_uhci_state, "STARTED") ? RGB(0, 128, 0) : RGB(0, 0, 0));

    BufInit(&sb, line, (DWORD)sizeof(line));
    BufPutStr(&sb, s->pci_xhci_state);
    BufPutStr(&sb, " (no Win9x xHCI driver)");
    DrawRow(hdc, 2, "QEMU xHCI 1B36:000D", sb.data,
            StrEqIgnoreCaseA(s->pci_xhci_state, "STARTED_UNEXPECTED") ? RGB(128, 0, 0) : RGB(128, 128, 128));

    BufInit(&sb, line, (DWORD)sizeof(line));
    BufPutStr(&sb, "UHCD=");
    BufPutU32(&sb, (DWORD)s->stack_uhcd);
    BufPutStr(&sb, " HUB=");
    BufPutU32(&sb, (DWORD)s->stack_usbhub);
    BufPutStr(&sb, " HID=");
    BufPutU32(&sb, (DWORD)s->stack_hidusb);
    BufPutStr(&sb, " KBD=");
    BufPutU32(&sb, (DWORD)s->stack_kbdhid);
    BufPutStr(&sb, " MOU=");
    BufPutU32(&sb, (DWORD)s->stack_mouhid);
    DrawRow(hdc, 3, "Win9x USB Stack", sb.data, RGB(0, 0, 0));

    BufInit(&sb, line, (DWORD)sizeof(line));
    BufPutStr(&sb, "Host=");
    BufPutStr(&sb, s->pnp_usb_host_started ? "YES" : "NO");
    BufPutStr(&sb, " | FuncDev=");
    BufPutU32(&sb, s->usb_dev_started);
    BufPutStr(&sb, " (prob=");
    BufPutU32(&sb, s->usb_dev_problem);
    BufPutChar(&sb, ')');
    DrawRow(hdc, 4, "PnP vs Functional", sb.data,
            s->usb_func_enum_active ? RGB(0, 128, 0) : RGB(0, 0, 128));

    BufInit(&sb, line, (DWORD)sizeof(line));
    BufPutStr(&sb, "HID=");
    BufPutU32(&sb, s->usb_class_hid_started);
    BufPutStr(&sb, " Kbd=");
    BufPutU32(&sb, s->usb_class_kbd_started);
    BufPutStr(&sb, " Mouse=");
    BufPutU32(&sb, s->usb_class_mouse_started);
    BufPutStr(&sb, " Hub=");
    BufPutU32(&sb, s->usb_class_exthub_started);
    BufPutStr(&sb, " Oth=");
    BufPutU32(&sb, s->usb_class_other_started);
    DrawRow(hdc, 5, "USB Class Devices", sb.data,
            s->usb_class_hid_input_active ? RGB(0, 128, 0) : RGB(128, 128, 128));

    BufInit(&sb, line, (DWORD)sizeof(line));
    BufPutStr(&sb, s->active_input_path);
    BufPutStr(&sb, " (PS2 ");
    BufPutStr(&sb, s->ps2_kbd_state);
    BufPutChar(&sb, '/');
    BufPutStr(&sb, s->ps2_mouse_state);
    BufPutChar(&sb, ')');
    DrawRow(hdc, 6, "Active Input Path", sb.data, RGB(0, 0, 0));

    BufInit(&sb, line, (DWORD)sizeof(line));
    BufPutStr(&sb, "Mac=");
    BufPutStr(&sb, s->mac_storage_guard);
    BufPutStr(&sb, " | UsbStor=");
    BufPutU32(&sb, s->usb_class_storage_count);
    DrawRow(hdc, 7, "Storage Isolation", sb.data,
            StrEqIgnoreCaseA(s->mac_storage_guard, "OK_NO_MAC_STORAGE") ? RGB(0, 128, 0) : RGB(128, 0, 0));

    BufInit(&sb, line, (DWORD)sizeof(line));
    BufPutStr(&sb, "Arr=");
    BufPutU32(&sb, g_app.arrival_count);
    BufPutStr(&sb, " Rem=");
    BufPutU32(&sb, g_app.removal_count);
    BufPutStr(&sb, " Chg=");
    BufPutU32(&sb, g_app.change_count);
    BufPutStr(&sb, " DevChg=");
    BufPutU32(&sb, g_app.devchange_count);
    DrawRow(hdc, 8, "Hotplug Events", sb.data, RGB(0, 0, 0));

    BufInit(&sb, line, (DWORD)sizeof(line));
    BufPutStr(&sb, g_app.last_event ? g_app.last_event : "NONE");
    BufPutStr(&sb, " | Polls=");
    BufPutU32(&sb, g_app.poll_count);
    BufPutStr(&sb, " | Hist=");
    BufPutU32(&sb, s->reg_usb_history_count);
    DrawRow(hdc, 9, "Monitor State", sb.data, RGB(0, 0, 0));

    PaintBox(hdc, &foot, RGB(255, 255, 255), 0);
    PaintBox(hdc, &foot, RGB(128, 128, 128), 1);
    BufInit(&sb, line, (DWORD)sizeof(line));
    BufPutStr(&sb, "Read-only | Zero PCI/USB writes | ");
    BufPutStr(&sb, g_app.hotplug_api ? g_app.hotplug_api : "POLL");
    SetTextColor(hdc, RGB(0, 0, 0));
    DrawTextA(hdc, sb.data, -1, &foot, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    PaintBox(hdc, &stat, RGB(255, 255, 255), 0);
    PaintBox(hdc, &stat, RGB(128, 128, 128), 1);
    BufInit(&sb, line, (DWORD)sizeof(line));
    BufPutStr(&sb, "Result: ");
    BufPutStr(&sb, s->pass ? "PASS" : "FAIL");
    BufPutStr(&sb, " (");
    BufPutStr(&sb, s->reason);
    BufPutChar(&sb, ')');
    SetTextColor(hdc, s->pass ? RGB(0, 128, 0) : RGB(128, 0, 0));
    DrawTextA(hdc, sb.data, -1, &stat, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    PaintBox(hdc, &g_rescan_rc, g_app.rescan_armed ? RGB(128, 128, 128) : RGB(255, 255, 255), 0);
    PaintBox(hdc, &g_rescan_rc, RGB(0, 0, 0), 1);
    SetTextColor(hdc, g_app.rescan_armed ? RGB(255, 255, 255) : RGB(0, 0, 0));
    DrawTextA(hdc, "Rescan", -1, &g_rescan_rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    PaintBox(hdc, &g_close_rc, g_app.close_armed ? RGB(128, 128, 128) : RGB(255, 255, 255), 0);
    PaintBox(hdc, &g_close_rc, RGB(0, 0, 0), 1);
    SetTextColor(hdc, g_app.close_armed ? RGB(255, 255, 255) : RGB(0, 0, 0));
    DrawTextA(hdc, "Close", -1, &g_close_rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    if (oldf) {
        SelectObject(hdc, oldf);
    }
    EndPaint(hwnd, &ps);
}

static void
TryRegisterDeviceNotifications(HWND hwnd)
{
    HMODULE hUser = GetModuleHandleA("USER32.DLL");
    union {
        FARPROC raw;
        RegisterDeviceNotificationAFn fn;
    } reg_fn;
    union {
        FARPROC raw;
        UnregisterDeviceNotificationFn fn;
    } unreg_fn;
    DWORD i;
    int any_ok = 0;

    g_app.hotplug_api = "WM_DEVICECHANGE_POLL";
    if (!hUser) {
        return;
    }
    reg_fn.raw = GetProcAddress(hUser, "RegisterDeviceNotificationA");
    unreg_fn.raw = GetProcAddress(hUser, "UnregisterDeviceNotification");
    if (!reg_fn.raw || !unreg_fn.raw) {
        return;
    }
    g_app.pUnregDevNotify = unreg_fn.fn;

    for (i = 0u; i < 3u; i++) {
        G9DevBroadcastInterfaceA filt;
        ZeroBytes(&filt, (DWORD)sizeof(filt));
        filt.dbcc_size = (DWORD)sizeof(filt);
        filt.dbcc_devicetype = G9_DBT_DEVTYP_DEVICEINTERFACE;
        filt.dbcc_classguid = g_usb_notify_guids[i];
        g_app.dev_notify[i] = reg_fn.fn(hwnd, &filt, G9_DEVICE_NOTIFY_WINDOW_HANDLE);
        if (g_app.dev_notify[i] != NULL) {
            any_ok = 1;
        }
    }
    if (any_ok) {
        g_app.hotplug_api = "REGDEVNOTIFY_AND_POLL";
    }
}

static void
UnregisterDeviceNotifications(void)
{
    DWORD i;
    if (!g_app.pUnregDevNotify) {
        return;
    }
    for (i = 0u; i < 3u; i++) {
        if (g_app.dev_notify[i] != NULL) {
            (void)g_app.pUnregDevNotify(g_app.dev_notify[i]);
            g_app.dev_notify[i] = NULL;
        }
    }
}

static LRESULT CALLBACK
MonitorWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
        case WM_CREATE:
            g_app.hwnd = hwnd;
            TryRegisterDeviceNotifications(hwnd);
            (void)MonitorPollStep(&g_app, 0, 0u);
            SetTimer(hwnd, TIMER_ID_POLL, (UINT)g_app.cfg.poll_ms, NULL);
            if (g_app.cfg.timeout_sec > 0u) {
                SetTimer(hwnd, TIMER_ID_TIMEOUT, 500u, NULL);
            }
            return 0;

        case WM_DEVICECHANGE:
            (void)MonitorPollStep(&g_app, 1, (DWORD)wParam);
            if (!g_app.cfg.headless) {
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return TRUE;

        case WM_TIMER:
            if (wParam == TIMER_ID_POLL) {
                (void)MonitorPollStep(&g_app, 0, 0u);
                if (!g_app.cfg.headless) {
                    InvalidateRect(hwnd, NULL, FALSE);
                }
            } else if (wParam == TIMER_ID_TIMEOUT && g_app.cfg.timeout_sec > 0u) {
                DWORD elapsed_ms = (DWORD)(GetTickCount() - g_app.start_tick);
                if (elapsed_ms >= g_app.cfg.timeout_sec * 1000u) {
                    PostMessageA(hwnd, WM_CLOSE, 0u, 0L);
                }
            }
            return 0;

        case WM_PAINT:
            if (!g_app.cfg.headless) {
                PaintWindow(hwnd);
                return 0;
            }
            break;

        case WM_ERASEBKGND:
            return g_app.cfg.headless ? DefWindowProcA(hwnd, msg, wParam, lParam) : 1;

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                PostMessageA(hwnd, WM_CLOSE, 0u, 0L);
                return 0;
            }
            if (wParam == VK_F5) {
                (void)MonitorPollStep(&g_app, 0, 0u);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            return 0;

        case WM_LBUTTONDOWN:
            if (!g_app.cfg.headless) {
                POINT pt;
                pt.x = (LONG)(short)(lParam & 0xFFFF);
                pt.y = (LONG)(short)((lParam >> 16) & 0xFFFF);
                if (PtInRect(&g_rescan_rc, pt)) {
                    g_app.rescan_armed = 1;
                    g_app.close_armed = 0;
                    SetCapture(hwnd);
                    InvalidateRect(hwnd, &g_rescan_rc, FALSE);
                } else if (PtInRect(&g_close_rc, pt)) {
                    g_app.close_armed = 1;
                    g_app.rescan_armed = 0;
                    SetCapture(hwnd);
                    InvalidateRect(hwnd, &g_close_rc, FALSE);
                }
                return 0;
            }
            break;

        case WM_LBUTTONUP:
            if (!g_app.cfg.headless) {
                POINT pt;
                int was_rescan = g_app.rescan_armed;
                int was_close = g_app.close_armed;
                pt.x = (LONG)(short)(lParam & 0xFFFF);
                pt.y = (LONG)(short)((lParam >> 16) & 0xFFFF);
                g_app.rescan_armed = 0;
                g_app.close_armed = 0;
                if (was_rescan || was_close) {
                    ReleaseCapture();
                }
                if (was_rescan && PtInRect(&g_rescan_rc, pt)) {
                    (void)MonitorPollStep(&g_app, 0, 0u);
                    InvalidateRect(hwnd, NULL, FALSE);
                    return 0;
                }
                if (was_close && PtInRect(&g_close_rc, pt)) {
                    PostMessageA(hwnd, WM_CLOSE, 0u, 0L);
                    return 0;
                }
                if (was_rescan || was_close) {
                    InvalidateRect(hwnd, NULL, FALSE);
                }
                return 0;
            }
            break;

        case WM_CANCELMODE:
        case WM_CAPTURECHANGED:
            if (g_app.rescan_armed || g_app.close_armed) {
                g_app.rescan_armed = 0;
                g_app.close_armed = 0;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;

        case WM_ENDSESSION:
            if (wParam) {
                DestroyWindow(hwnd);
            }
            return 0;

        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, TIMER_ID_POLL);
            KillTimer(hwnd, TIMER_ID_TIMEOUT);
            UnregisterDeviceNotifications();
            (void)WriteUsbReport(&g_app);
            EmitSerialDone(&g_app.cur);
            PostQuitMessage(0);
            return 0;

        default:
            break;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

void __attribute__((noreturn))
WinMainCRTStartup(void)
{
    MSG msg;
    HINSTANCE hInst;
    WNDCLASSA wc;
    HWND hwnd;

    ZeroBytes(&msg, (DWORD)sizeof(msg));
    (void)PeekMessageA(&msg, NULL, 0u, 0u, PM_NOREMOVE);

    ZeroBytes(&g_app, (DWORD)sizeof(g_app));
    g_app.start_tick = GetTickCount();
    ParseCommandLine(&g_app.cfg, GetCommandLineA());

    if (g_app.cfg.show_help) {
        MessageBoxA(
            NULL,
            "Glass9x Win9x Read-Only USB Enumerator & Hotplug Monitor\r\n\r\n"
            "Usage: G9XUSB.EXE [/probe | /monitor] [/headless] [/out:<file>]\r\n"
            "                  [/poll:<ms>] [/timeout:<sec>] [/require-usb]\r\n"
            "                  [/require-hid] [/no-usb-storage] [/serial | /noserial]\r\n\r\n"
            "Distinguishes PnP controller/root-hub startup from functional USB\r\n"
            "devices and USB class drivers (HID/Kbd/Mouse/Hub/Storage), checks\r\n"
            "Mac storage isolation, monitors WM_DEVICECHANGE + live PnP hotplug,\r\n"
            "and emits sanitized fixed COM1 markers on verified AuroraCsm hosts.\r\n"
            "Exit codes: 0=PASS, 1=FAIL, 2=ERROR.",
            g_app_title,
            MB_OK | MB_ICONINFORMATION);
        ExitProcess(EXIT_CODE_PASS);
    }

    if (g_app.cfg.bad_args) {
        MessageBoxA(
            NULL,
            "Invalid arguments.\r\n"
            "Usage: G9XUSB.EXE [/probe | /monitor] [/headless] [/out:<file>]\r\n"
            "                  [/poll:<ms>] [/timeout:<sec>] [/require-usb]\r\n"
            "                  [/require-hid] [/no-usb-storage] [/serial | /noserial]",
            g_app_title,
            MB_OK | MB_ICONERROR);
        ExitProcess(EXIT_CODE_ERROR);
    }

    if (!g_app.cfg.monitor_mode) {
        g_app.hotplug_api = "PROBE_ONLY";
        g_app.poll_count = 1u;
        g_app.last_event = "PROBE";
        RunUsbProbe(&g_app.cur, &g_app.cfg);
        EmitSerialStart(&g_app.cur, &g_app.cfg);
        EmitSerialSnapshot(&g_app.cur);
        if (!WriteUsbReport(&g_app)) {
            ExitProcess(EXIT_CODE_ERROR);
        }
        EmitSerialDone(&g_app.cur);
        ExitProcess(g_app.cur.pass ? EXIT_CODE_PASS : EXIT_CODE_FAIL);
    }

    /* Single-instance guard for /monitor mode only (probes can run concurrently). */
    g_app.mutex = CreateMutexA(NULL, FALSE, APP_CLASS_NAME);
    if (!g_app.mutex) {
        ExitProcess(EXIT_CODE_ERROR);
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(g_app.mutex);
        ExitProcess(EXIT_CODE_PASS);
    }

    hInst = GetModuleHandleA(NULL);
    ZeroBytes(&wc, (DWORD)sizeof(wc));
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = MonitorWndProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconA(NULL, IDI_APPLICATION);
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.lpszClassName = APP_CLASS_NAME;

    if (!RegisterClassA(&wc)) {
        CloseHandle(g_app.mutex);
        ExitProcess(EXIT_CODE_ERROR);
    }

    if (g_app.cfg.headless) {
        hwnd = CreateWindowExA(WS_EX_TOOLWINDOW, APP_CLASS_NAME, APP_WINDOW_TITLE,
                               WS_POPUP, 0, 0, 0, 0, NULL, NULL, hInst, NULL);
    } else {
        RECT wr = { 0, 0, CLIENT_W, CLIENT_H };
        DWORD st = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        int ww, wh, sw, sh;
        AdjustWindowRectEx(&wr, st, FALSE, 0u);
        ww = wr.right - wr.left;
        wh = wr.bottom - wr.top;
        sw = GetSystemMetrics(SM_CXSCREEN);
        sh = GetSystemMetrics(SM_CYSCREEN);
        hwnd = CreateWindowExA(0u, APP_CLASS_NAME, APP_WINDOW_TITLE, st,
                               (sw > ww) ? ((sw - ww) / 2) : 0,
                               (sh > wh) ? ((sh - wh) / 2) : 0,
                               ww, wh, NULL, NULL, hInst, NULL);
    }

    if (!hwnd) {
        CloseHandle(g_app.mutex);
        ExitProcess(EXIT_CODE_ERROR);
    }

    if (!g_app.cfg.headless) {
        ShowWindow(hwnd, SW_SHOWNORMAL);
        UpdateWindow(hwnd);
    }

    while (GetMessageA(&msg, NULL, 0u, 0u) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

    CloseHandle(g_app.mutex);
    if (!g_app.report_write_ok) {
        ExitProcess(EXIT_CODE_ERROR);
    }
    ExitProcess(g_app.cur.pass ? EXIT_CODE_PASS : EXIT_CODE_FAIL);
}

#endif /* !G9XUSB_HOST_E2E */
