// SPDX-License-Identifier: MIT
// J516c only, English 4.00.1111 one-boot image. Preserve device IDs, bus
// resources, driver files, network bindings and any user-supplied names.
#include <windows.h>
#define CLASS_ROOT "System\\CurrentControlSet\\Services\\Class\\"

struct item {
    const char *driver, *stock, *label;
};

static const struct item names[] = {
    {"Net\\0000", "AMD PCNET Family Ethernet Adapter (PCI&ISA)",
     "Apple Wi-Fi (Broadcom BCM4388, PCnet bridge)"},
    {"Keyboard\\0000", "Standard 101/102-Key or Microsoft Natural Keyboard",
     "Apple Built-in Keyboard"},
    {"Mouse\\0000", "Standard PS/2 Port Mouse",
     "Apple Force Touch Trackpad (PS/2 bridge)"},
    {"Display\\0000", "Standard Display Adapter (VGA)",
     "Apple M3 Max Display (VGA compatibility)"},
    {"Monitor\\0001", "Plug and Play Monitor", "Built-in Liquid Retina XDR Display"},
    {"Monitor\\0002", "Plug and Play Monitor", "Built-in Liquid Retina XDR Display"},
    {"System\\0006", "System board", "Apple MacBook Pro (M3 Max, J516c)"},
    {"System\\0008", "Advanced Power Management support",
     "Apple System Management Controller (APM bridge)"}
};

static void trace(const char *s) {
    for (; *s; ++s)
        __asm__ __volatile__("outb %%al,%%dx" : : "a"(*s), "d"((WORD)0x3f8));
}

static LONG read_name(HKEY key, const char *field, char *buf) {
    DWORD type = 0, size = 160;
    LONG rc = RegQueryValueExA(key, field, NULL, &type, (BYTE *)buf, &size);
    if (rc) return rc;
    if (type != REG_SZ || !size || size > 160) return ERROR_INVALID_DATA;
    buf[size - 1] = 0;
    return ERROR_SUCCESS;
}

static int assign(HKEY key, const char *field, const char *label) {
    char check[160];
    return !RegSetValueExA(key, field, 0, REG_SZ, (const BYTE *)label, lstrlenA(label)+1)
        && !read_name(key, field, check) && !lstrcmpA(check, label);
}

static void label_device(HKEY key) {
    char desc[160], driver[160], friendly[160], path[160];
    if (read_name(key, "DeviceDesc", desc) || read_name(key, "Driver", driver)) return;
    for (unsigned i = 0; i < sizeof(names)/sizeof(names[0]); ++i) {
        const struct item *m = &names[i];
        if (lstrcmpiA(driver, m->driver) || lstrcmpA(desc, m->stock)) continue;
        LONG r = read_name(key, "FriendlyName", friendly);
        if (r != ERROR_FILE_NOT_FOUND && (r || (*friendly && lstrcmpA(friendly, desc)))) return;
        if (!assign(key, "FriendlyName", m->label) || !assign(key, "DeviceDesc", m->label)) return;
        HKEY cls;
        lstrcpyA(path, CLASS_ROOT);
        lstrcatA(path, m->driver);
        if (!RegOpenKeyA(HKEY_LOCAL_MACHINE, path, &cls)) {
            if (!read_name(cls, "DriverDesc", friendly) && !lstrcmpA(friendly, desc))
                assign(cls, "DriverDesc", m->label);
            RegCloseKey(cls);
        }
        trace("[G9NAME] "); trace(m->label); trace("\r\n");
        return;
    }
}

static void walk(HKEY parent, const char *subkey, int depth) {
    HKEY key;
    char name[256];
    if (RegOpenKeyA(parent, subkey, &key)) return;
    label_device(key);
    if (depth > 0)
        for (DWORD i=0; !RegEnumKeyA(key, i, name, sizeof name); ++i)
            walk(key, name, depth-1);
    RegCloseKey(key);
}

void j516c_labels(void) {
    walk(HKEY_LOCAL_MACHINE, "Enum", 4);
    trace("[G9NAME] complete\r\n");
}
