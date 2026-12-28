/* SPDX-License-Identifier: MIT */
/*
 * J516c Device Manager hardware labels for Windows 95, Windows 98 (FE and SE),
 * and Windows Me under AuroraCsm.
 *
 * Preserves device IDs, bus resources, driver files, network bindings,
 * unrecognized devices, and any user-supplied names.
 *
 * On Windows 98 FE/SE and Windows Me, unknown or conflicting hosts are
 * rejected strictly via read-only OS/firmware/target checks before any
 * hardware I/O (including COM1 0x3f8) or registry writes occur.
 *
 * Built with -nostdlib against KERNEL32.dll and ADVAPI32.dll only (Win95 4.0+
 * ANSI exports, i486 codegen, non-zero PE32 BaseOfData).
 */
#include <windows.h>
#include "identity.h"

#define CLASS_ROOT         "System\\CurrentControlSet\\Services\\Class\\"
#define TARGET_REG_PATH    "Software\\Glass9x"

#define BIOS_RSDP_ADDR     0x000E0000u
#define BIOS_RSDP_LEN      36u
#define BIOS_SMBIOS_ADDR   0x000E1000u
#define BIOS_SMBIOS_EPS    31u
#define BIOS_SMBIOS_MAX    4096u
#define BIOS_G9SM_ADDR     0x000FD000u
#define BIOS_G9SM_LEN      32u
#define BIOS_G9TP_ADDR     0x000FD040u
#define BIOS_G9TP_LEN      16u
#define BIOS_G9WB_ADDR     0x000FD070u
#define BIOS_G9WB_LEN      4u
#define BIOS_BANNER_ADDR   0x000FE000u
#define BIOS_BANNER_LEN    32u

#define G9SM_MAGIC         0x4D533947u /* "G9SM" LE */
#define G9TP_MAGIC         0x50543947u /* "G9TP" LE */
#define G9WB_MAGIC         0x42573947u /* "G9WB" LE */

#define STR_CAP            256u
#define HWID_CAP           512u
#define MAX_ENUM_KEYS      256u
#define MAX_DEVID_KEYS     512u
#define MAX_INST_KEYS      256u
#define MAX_SMBIOS_STRUCTS 64u

#define CF_REINSTALL       0x00000020u
#define CF_FAILEDINSTALL   0x00000040u

/* Initialized writable global ensures a valid non-zero PE32 BaseOfData. */
static DWORD g_data_anchor = 1u;
/* Static SMBIOS scratch buffer keeps Win9x stack frames well below 4 KiB. */
static BYTE g_smbios_table[BIOS_SMBIOS_MAX];

#ifdef G9_IDENTITY_HOST_TEST
int  g9_host_test_read_phys(DWORD addr, BYTE *dst, DWORD len);
void g9_host_test_serial_byte(BYTE ch);
#endif

/* -------------------------------------------------------------------------
 * Zero-CRT memory, integer, and bounded ASCII string helpers
 * ------------------------------------------------------------------------- */

static void zero_bytes(void *p, DWORD n) {
    volatile unsigned char *b = (volatile unsigned char *)p;
    DWORD i;
    for (i = 0u; i < n; ++i)
        b[i] = 0u;
}

static void copy_report(struct j516c_identity_report *dst,
                        const struct j516c_identity_report *src) {
    volatile unsigned char *d = (volatile unsigned char *)dst;
    const volatile unsigned char *s = (const volatile unsigned char *)src;
    DWORD i;
    if (!dst || !src)
        return;
    for (i = 0u; i < (DWORD)sizeof(*dst); ++i)
        d[i] = s[i];
}

static WORD rd_le16(const BYTE *p) {
    return (WORD)((unsigned int)p[0] | ((unsigned int)p[1] << 8));
}

static DWORD rd_le32(const BYTE *p) {
    return (DWORD)p[0] |
           ((DWORD)p[1] << 8) |
           ((DWORD)p[2] << 16) |
           ((DWORD)p[3] << 24);
}

static BYTE sum_bytes(const BYTE *p, DWORD n) {
    BYTE s = 0u;
    DWORD i;
    for (i = 0u; i < n; ++i)
        s = (BYTE)(s + p[i]);
    return s;
}

static char ascii_lower(char c) {
    if (c >= 'A' && c <= 'Z')
        return (char)(c + ('a' - 'A'));
    return c;
}

static DWORD str_len(const char *s) {
    return (DWORD)lstrlenA(s);
}

static int str_eq(const char *a, const char *b) {
    DWORD i = 0u;
    while (a[i] != '\0' && a[i] == b[i])
        ++i;
    return a[i] == b[i];
}

static int str_ieq(const char *a, const char *b) {
    DWORD i = 0u;
    while (a[i] != '\0' && ascii_lower(a[i]) == ascii_lower(b[i]))
        ++i;
    return ascii_lower(a[i]) == ascii_lower(b[i]);
}

static int mem_eq_lit(const BYTE *buf, const char *lit, DWORD len) {
    DWORD i;
    for (i = 0u; i < len; ++i) {
        if (buf[i] != (BYTE)lit[i])
            return 0;
    }
    return 1;
}

static int str_iprefix(const char *s, const char *prefix) {
    DWORD i = 0u;
    while (prefix[i] != '\0') {
        if (ascii_lower(s[i]) != ascii_lower(prefix[i]))
            return 0;
        ++i;
    }
    return 1;
}

static int str_icontains(const char *hay, const char *needle) {
    DWORD i, j;
    if (needle[0] == '\0')
        return 1;
    for (i = 0u; hay[i] != '\0'; ++i) {
        for (j = 0u; needle[j] != '\0'; ++j) {
            if (hay[i + j] == '\0' ||
                ascii_lower(hay[i + j]) != ascii_lower(needle[j]))
                break;
        }
        if (needle[j] == '\0')
            return 1;
    }
    return 0;
}

static int str_copy_bounded(char *dst, DWORD cap, const char *src) {
    DWORD i = 0u;
    if (cap == 0u)
        return 0;
    while (src[i] != '\0') {
        if (i + 1u >= cap) {
            dst[0] = '\0';
            return 0;
        }
        dst[i] = src[i];
        ++i;
    }
    dst[i] = '\0';
    return 1;
}

static int str_append_bounded(char *dst, DWORD cap, const char *src) {
    DWORD dlen = str_len(dst);
    DWORD i = 0u;
    if (dlen >= cap)
        return 0;
    while (src[i] != '\0') {
        if (dlen + i + 1u >= cap) {
            dst[dlen] = '\0';
            return 0;
        }
        dst[dlen + i] = src[i];
        ++i;
    }
    dst[dlen + i] = '\0';
    return 1;
}

/* -------------------------------------------------------------------------
 * Serial trace (only called after host verification succeeds)
 * ------------------------------------------------------------------------- */

static void serial_out_byte(BYTE ch) {
#ifdef G9_IDENTITY_HOST_TEST
    g9_host_test_serial_byte(ch);
#else
    __asm__ __volatile__("outb %%al,%%dx" : : "a"(ch), "d"((WORD)0x3f8));
#endif
}

static void trace_str(int enable, const char *s) {
    if (!enable)
        return;
    for (; *s != '\0'; ++s)
        serial_out_byte((BYTE)*s);
}

/* -------------------------------------------------------------------------
 * Safe read-only BIOS memory probes (zero port I/O)
 * ------------------------------------------------------------------------- */

static int read_bios_mem(DWORD addr, BYTE *dst, DWORD len) {
#ifdef G9_IDENTITY_HOST_TEST
    return g9_host_test_read_phys(addr, dst, len);
#else
    const volatile BYTE *src;
    DWORD i;
    if (len == 0u || addr < 0x000C0000u || len > 0x00040000u ||
        addr + len > 0x00100000u)
        return 0;
    src = (const volatile BYTE *)(UINT_PTR)addr;
    if (IsBadReadPtr((const void *)(UINT_PTR)addr, (UINT_PTR)len))
        return 0;
    for (i = 0u; i < len; ++i)
        dst[i] = src[i];
    return 1;
#endif
}

static int text_names_j516c(const char *s) {
    return str_icontains(s, "J516c") || str_icontains(s, "Mac15,9");
}

static int smbios_is_generic_aurora(const char *s) {
    if (s[0] == '\0')
        return 1;
    if (str_iprefix(s, "Aurora CSM") || str_ieq(s, "ACSM-PC") ||
        str_ieq(s, "Aurora Silicon") || str_ieq(s, "1.0"))
        return 1;
    return 0;
}

static const char *smbios_get_string(const BYTE *str_start, const BYTE *str_end,
                                     BYTE index) {
    const BYTE *p = str_start;
    BYTE cur = 1u;
    if (index == 0u || str_start >= str_end)
        return NULL;
    while (p < str_end && *p != 0u) {
        const BYTE *item = p;
        while (p < str_end && *p != 0u)
            ++p;
        if (p >= str_end)
            return NULL; /* unterminated string */
        if (cur == index)
            return (const char *)item;
        ++p; /* skip NUL */
        ++cur;
    }
    return NULL;
}

static void probe_smbios(unsigned int *host_flags) {
    BYTE eps[BIOS_SMBIOS_EPS];
    DWORD table_addr, table_len, pos;
    unsigned int count;

    if (!read_bios_mem(BIOS_SMBIOS_ADDR, eps, BIOS_SMBIOS_EPS))
        return;
    if (!mem_eq_lit(eps, "_SM_", 4u) || eps[5] != (BYTE)BIOS_SMBIOS_EPS)
        return;
    if (sum_bytes(eps, BIOS_SMBIOS_EPS) != 0u)
        return;
    if (!mem_eq_lit(eps + 16, "_DMI_", 5u) || sum_bytes(eps + 16, 15u) != 0u)
        return;

    table_len  = (DWORD)rd_le16(eps + 22);
    table_addr = rd_le32(eps + 24);
    if (table_len < 4u || table_len > BIOS_SMBIOS_MAX)
        return;
    if (table_addr < 0x000E0000u || table_addr > 0x00100000u - table_len)
        return;
    if (!read_bios_mem(table_addr, g_smbios_table, table_len))
        return;

    pos = 0u;
    for (count = 0u; count < MAX_SMBIOS_STRUCTS && pos + 4u <= table_len; ++count) {
        BYTE stype = g_smbios_table[pos];
        BYTE slen  = g_smbios_table[pos + 1u];
        DWORD str_off, next_off;
        const BYTE *str_start;
        const BYTE *str_end;

        if (slen < 4u || (DWORD)slen > table_len - pos)
            break;

        str_off = pos + (DWORD)slen;
        next_off = str_off;
        /* Advance past the double-NUL terminator of the string section. */
        {
            int found_term = 0;
            while (next_off + 1u < table_len) {
                if (g_smbios_table[next_off] == 0u &&
                    g_smbios_table[next_off + 1u] == 0u) {
                    next_off += 2u;
                    found_term = 1;
                    break;
                }
                ++next_off;
            }
            if (!found_term)
                break;
        }

        str_start = g_smbios_table + str_off;
        str_end   = g_smbios_table + next_off - 1u;

        if (stype == 0u && slen >= 6u) {
            const char *vendor = smbios_get_string(str_start, str_end,
                                                   g_smbios_table[pos + 4u]);
            const char *ver    = smbios_get_string(str_start, str_end,
                                                   g_smbios_table[pos + 5u]);
            if ((vendor && str_icontains(vendor, "Aurora Silicon")) ||
                (ver && str_icontains(ver, "Aurora CSM")))
                *host_flags |= J516C_HOST_SMBIOS_AURORA;
        } else if (stype == 1u && slen >= 8u) {
            const char *mfg  = smbios_get_string(str_start, str_end,
                                                 g_smbios_table[pos + 4u]);
            const char *prod = smbios_get_string(str_start, str_end,
                                                 g_smbios_table[pos + 5u]);
            const char *ver  = smbios_get_string(str_start, str_end,
                                                 g_smbios_table[pos + 6u]);
            const char *sku  = (slen >= 26u)
                ? smbios_get_string(str_start, str_end, g_smbios_table[pos + 25u])
                : NULL;

            if (mfg && str_icontains(mfg, "Aurora Silicon"))
                *host_flags |= J516C_HOST_SMBIOS_AURORA;

            if ((prod && text_names_j516c(prod)) ||
                (ver  && text_names_j516c(ver))  ||
                (sku  && text_names_j516c(sku))) {
                *host_flags |= J516C_HOST_SMBIOS_J516C;
            } else if ((prod && !smbios_is_generic_aurora(prod)) ||
                       (sku  && !smbios_is_generic_aurora(sku))) {
                *host_flags |= J516C_HOST_SMBIOS_OTHER;
            }
        } else if (stype == 127u) {
            break;
        }

        pos = next_off;
    }
}

static void probe_firmware_memory(unsigned int *host_flags) {
    BYTE buf[BIOS_RSDP_LEN];

    /* Legacy BIOS ROM banner at 0x000FE000 */
    if (read_bios_mem(BIOS_BANNER_ADDR, buf, BIOS_BANNER_LEN) &&
        mem_eq_lit(buf, "Aurora CSM", 10u)) {
        *host_flags |= J516C_HOST_BIOS_BANNER;
    }

    /* ACPI RSDP v1/v2 at 0x000E0000 */
    if (read_bios_mem(BIOS_RSDP_ADDR, buf, BIOS_RSDP_LEN) &&
        mem_eq_lit(buf, "RSD PTR ", 8u) &&
        mem_eq_lit(buf + 9, "AURORA", 6u) &&
        sum_bytes(buf, 20u) == 0u) {
        if (buf[15] < 2u ||
            (rd_le32(buf + 20) == BIOS_RSDP_LEN &&
             sum_bytes(buf, BIOS_RSDP_LEN) == 0u)) {
            *host_flags |= J516C_HOST_ACPI_RSDP;
        }
    }

    /* SMBIOS 2.7 at 0x000E1000 */
    probe_smbios(host_flags);

    /* AuroraCsm G9SM SMC block at 0x000FD000 */
    if (read_bios_mem(BIOS_G9SM_ADDR, buf, BIOS_G9SM_LEN) &&
        rd_le32(buf) == G9SM_MAGIC &&
        buf[4] == 1u && buf[5] == (BYTE)BIOS_G9SM_LEN &&
        (rd_le16(buf + 6) & 0xFC00u) == 0u &&
        rd_le32(buf + 28) == 0u) {
        *host_flags |= J516C_HOST_G9SM;
    }

    /* AuroraCsm G9TP trackpad block at 0x000FD040 */
    if (read_bios_mem(BIOS_G9TP_ADDR, buf, BIOS_G9TP_LEN) &&
        rd_le32(buf) == G9TP_MAGIC &&
        buf[4] == 1u && buf[5] == (BYTE)BIOS_G9TP_LEN &&
        rd_le32(buf + 12) == 0u) {
        *host_flags |= J516C_HOST_G9TP;
    }

    /* AuroraCsm G9WB radio bridge presence at 0x000FD070 */
    if (read_bios_mem(BIOS_G9WB_ADDR, buf, BIOS_G9WB_LEN) &&
        rd_le32(buf) == G9WB_MAGIC) {
        *host_flags |= J516C_HOST_G9WB;
    }
}

/* -------------------------------------------------------------------------
 * Safe registry string helpers (read-only and verified write)
 * ------------------------------------------------------------------------- */

static LONG read_reg_sz(HKEY key, const char *field, char *buf, DWORD cap) {
    DWORD type = 0u, size;
    LONG rc;
    if (cap < 2u)
        return ERROR_INVALID_PARAMETER;
    size = cap - 1u;
    rc = RegQueryValueExA(key, field, NULL, &type, (BYTE *)buf, &size);
    if (rc != ERROR_SUCCESS) {
        buf[0] = '\0';
        return rc;
    }
    if (type != REG_SZ || size >= cap) {
        buf[0] = '\0';
        return ERROR_INVALID_DATA;
    }
    buf[size] = '\0';
    return ERROR_SUCCESS;
}

static LONG read_reg_u32(HKEY key, const char *field, DWORD *out) {
    BYTE raw[4];
    DWORD type = 0u, size = sizeof(raw);
    LONG rc = RegQueryValueExA(key, field, NULL, &type, raw, &size);
    if (rc != ERROR_SUCCESS)
        return rc;
    if ((type != REG_DWORD && type != REG_BINARY) || size != 4u)
        return ERROR_INVALID_DATA;
    *out = rd_le32(raw);
    return ERROR_SUCCESS;
}

static int write_reg_sz_verified(HKEY key, const char *field, const char *val) {
    char check[STR_CAP];
    DWORD len = str_len(val);
    if (len == 0u || len + 1u >= STR_CAP)
        return 0;
    if (RegSetValueExA(key, field, 0u, REG_SZ,
                       (const BYTE *)val, len + 1u) != ERROR_SUCCESS)
        return 0;
    if (read_reg_sz(key, field, check, sizeof(check)) != ERROR_SUCCESS)
        return 0;
    return str_eq(check, val);
}

static void probe_staged_target(unsigned int *host_flags) {
    char path[STR_CAP], buf[STR_CAP];
    UINT slen;
    HKEY key;

    /* 1. Read-only check of %SystemRoot%\SYSTEM\OEMINFO.INI */
    slen = GetSystemDirectoryA(path, (UINT)(sizeof(path) - 16u));
    if (slen > 0u && slen < sizeof(path) - 16u) {
        if (path[slen - 1u] != '\\') {
            path[slen++] = '\\';
            path[slen] = '\0';
        }
        if (str_append_bounded(path, sizeof(path), "OEMINFO.INI")) {
            buf[0] = '\0';
            GetPrivateProfileStringA("General", "Manufacturer", "",
                                     buf, (DWORD)sizeof(buf), path);
            if (str_ieq(buf, "Apple Inc.")) {
                int found = 0;
                buf[0] = '\0';
                GetPrivateProfileStringA("General", "Model", "",
                                         buf, (DWORD)sizeof(buf), path);
                if (text_names_j516c(buf)) {
                    found = 1;
                } else {
                    static const char * const lines[8] = {
                        "Line1", "Line2", "Line3", "Line4",
                        "Line5", "Line6", "Line7", "Line8"
                    };
                    unsigned int i;
                    for (i = 0u; i < 8u && !found; ++i) {
                        buf[0] = '\0';
                        GetPrivateProfileStringA("Support Information", lines[i],
                                                 "", buf, (DWORD)sizeof(buf), path);
                        if (text_names_j516c(buf))
                            found = 1;
                    }
                }
                if (found)
                    *host_flags |= J516C_HOST_OEMINFO_J516C;
            }
        }
    }

    /* 2. Read-only check of HKLM\Software\Glass9x Target / Model */
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, TARGET_REG_PATH, 0u,
                      KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
        if (read_reg_sz(key, "Target", buf, sizeof(buf)) == ERROR_SUCCESS &&
            buf[0] != '\0') {
            if (str_ieq(buf, "J516c"))
                *host_flags |= J516C_HOST_REG_J516C;
            else
                *host_flags |= J516C_HOST_REG_OTHER;
        }
        if (read_reg_sz(key, "Model", buf, sizeof(buf)) == ERROR_SUCCESS &&
            buf[0] != '\0') {
            if (str_ieq(buf, "Mac15,9"))
                *host_flags |= J516C_HOST_REG_J516C;
            else
                *host_flags |= J516C_HOST_REG_OTHER;
        }
        RegCloseKey(key);
    }
}

/* -------------------------------------------------------------------------
 * OS classification and host admission gate
 * ------------------------------------------------------------------------- */

static int classify_os(unsigned int *out_major, unsigned int *out_minor,
                       unsigned int *out_build) {
    OSVERSIONINFOA osvi;
    unsigned int major, minor, build;

    zero_bytes(&osvi, (DWORD)sizeof(osvi));
    osvi.dwOSVersionInfoSize = (DWORD)sizeof(osvi);
    if (!GetVersionExA(&osvi))
        return J516C_OS_UNSUPPORTED;

    major = (unsigned int)osvi.dwMajorVersion;
    minor = (unsigned int)osvi.dwMinorVersion;
    build = (unsigned int)(osvi.dwBuildNumber & 0xFFFFu);
    *out_major = major;
    *out_minor = minor;
    *out_build = build;

    if (osvi.dwPlatformId != VER_PLATFORM_WIN32_WINDOWS || major != 4u)
        return J516C_OS_UNSUPPORTED;
    if (minor == 0u)
        return J516C_OS_WIN95;
    if (minor == 10u) {
        if (build == 1998u)
            return J516C_OS_WIN98_FE;
        if (build == 2222u)
            return J516C_OS_WIN98_SE;
        return J516C_OS_UNSUPPORTED;
    }
    if (minor == 90u && build == 3000u)
        return J516C_OS_WINME;

    return J516C_OS_UNSUPPORTED;
}

int j516c_probe_host(unsigned int flags, struct j516c_identity_report *report) {
    struct j516c_identity_report local;
    int enforce_host;
    unsigned int hf = 0u;
    int has_aurora, has_g9_fw, has_j516c_target;

    zero_bytes(&local, (DWORD)sizeof(local));
    local.os_kind = classify_os(&local.os_major, &local.os_minor, &local.os_build);
    if (local.os_kind == J516C_OS_UNSUPPORTED) {
        local.status = J516C_ERR_UNSUPPORTED_OS;
        copy_report(report, &local);
        return local.status;
    }

    probe_firmware_memory(&hf);
    probe_staged_target(&hf);
    local.host_flags = hf;

    enforce_host = (local.os_kind != J516C_OS_WIN95) ||
                   ((flags & (J516C_RUN_STRICT_95 | J516C_RUN_REQUIRE_G9_FW |
                              J516C_RUN_REQUIRE_TARGET)) != 0u);

    if (enforce_host) {
        if ((hf & (J516C_HOST_SMBIOS_OTHER | J516C_HOST_REG_OTHER)) != 0u) {
            local.status = J516C_ERR_WRONG_MACHINE;
            copy_report(report, &local);
            return local.status;
        }

        has_aurora = (hf & (J516C_HOST_BIOS_BANNER |
                            J516C_HOST_ACPI_RSDP |
                            J516C_HOST_SMBIOS_AURORA)) != 0u;
        has_g9_fw  = (hf & (J516C_HOST_G9SM |
                            J516C_HOST_G9TP |
                            J516C_HOST_G9WB)) != 0u;
        has_j516c_target = (hf & (J516C_HOST_SMBIOS_J516C |
                                  J516C_HOST_OEMINFO_J516C |
                                  J516C_HOST_REG_J516C)) != 0u;

        if (!has_aurora) {
            local.status = J516C_ERR_UNKNOWN_HOST;
            copy_report(report, &local);
            return local.status;
        }

        if ((flags & J516C_RUN_REQUIRE_G9_FW) != 0u && !has_g9_fw) {
            local.status = J516C_ERR_NO_ATTESTATION;
            copy_report(report, &local);
            return local.status;
        }
        if ((flags & J516C_RUN_REQUIRE_TARGET) != 0u && !has_j516c_target) {
            local.status = J516C_ERR_NO_ATTESTATION;
            copy_report(report, &local);
            return local.status;
        }
        if (!has_g9_fw && !has_j516c_target) {
            local.status = J516C_ERR_NO_ATTESTATION;
            copy_report(report, &local);
            return local.status;
        }
    }

    local.status = J516C_OK;
    copy_report(report, &local);
    return J516C_OK;
}

/* -------------------------------------------------------------------------
 * Device classification rules (dynamic enumeration across Win95/98/Me)
 * ------------------------------------------------------------------------- */

enum enum_bus_mask {
    BUS_NONE    = 0x00u,
    BUS_PCI     = 0x01u,
    BUS_BIOS    = 0x02u,
    BUS_ACPI    = 0x04u,
    BUS_ROOT    = 0x08u,
    BUS_MONITOR = 0x10u
};

enum match_mode {
    MATCH_PCI_VID_DID = 1, /* PCI\VEN_xxxx&DEV_yyyy (boundary '&' or NUL) */
    MATCH_PNP_ID      = 2, /* [*]<PNPxxxx> under ROOT/BIOS/ACPI */
    MATCH_MONITOR_ID  = 3  /* Aurora/generic MONITOR IDs (+ Win95 compat) */
};

struct device_rule {
    unsigned int       bus_mask;
    int                mode;
    const char        *class_name;
    const char * const *ids;
    const char * const *stock_descs;
    const char        *label;
    int                win98_me_extra_desc; /* optional index into extra_descs */
};

static const char * const ids_pcnet[] = {
    "VEN_1022&DEV_2000", NULL
};
static const char * const desc_pcnet[] = {
    "AMD PCNET Family Ethernet Adapter (PCI&ISA)",
    "AMD PCNET Family Ethernet Adapter (PCI-ISA)",
    "AMD PCNET Family PCI Ethernet Adapter",
    "AMD PCNET Family Ethernet Adapter",
    NULL
};

static const char * const ids_keyboard[] = {
    "PNP0303", NULL
};
static const char * const desc_keyboard[] = {
    "Standard 101/102-Key or Microsoft Natural Keyboard",
    "Standard 101/102-Key or Microsoft Natural PS/2 Keyboard",
    "PC/AT Enhanced PS/2 Keyboard (101/102-Key)",
    NULL
};

static const char * const ids_mouse[] = {
    "PNP0F13", "PNP0F0E", "PNP0F03", NULL
};
static const char * const desc_mouse[] = {
    "Standard PS/2 Port Mouse",
    "PS/2 Compatible Mouse Port",
    "PS/2 Compatible Mouse",
    "Microsoft PS/2 Port Mouse",
    "Microsoft PS/2 Mouse",
    NULL
};

static const char * const ids_display_pci[] = {
    "VEN_1234&DEV_1111", NULL
};
static const char * const ids_display_pnp[] = {
    "PNP0900", NULL
};
static const char * const desc_display[] = {
    "Standard Display Adapter (VGA)",
    "Standard PCI Graphics Adapter (VGA)",
    NULL
};

static const char * const ids_monitor[] = {
    "AUR0001", "DEFAULT_MONITOR", "PNP09FF", "*PNP09FF", NULL
};
static const char * const desc_monitor_base[] = {
    "Plug and Play Monitor",
    NULL
};
/* On Win98/Me, VGA without DDC often binds MONITOR\DEFAULT_MONITOR as
 * "Default Monitor". Kept off on Win95 to preserve OSR2's exact 8 records. */
static const char * const desc_monitor_98me[] = {
    "Default Monitor",
    NULL
};

static const char * const ids_sysboard[] = {
    "PNP0C01", NULL
};
static const char * const desc_sysboard[] = {
    "System board",
    NULL
};

static const char * const ids_apm[] = {
    "PNP0C05", NULL
};
static const char * const desc_apm[] = {
    "Advanced Power Management support",
    NULL
};

static const struct device_rule g_rules[] = {
    {
        BUS_PCI, MATCH_PCI_VID_DID, "Net",
        ids_pcnet, desc_pcnet,
        "Apple Wi-Fi (Broadcom BCM4388, PCnet bridge)", 0
    },
    {
        BUS_BIOS | BUS_ACPI | BUS_ROOT, MATCH_PNP_ID, "Keyboard",
        ids_keyboard, desc_keyboard,
        "Apple Built-in Keyboard", 0
    },
    {
        BUS_BIOS | BUS_ACPI | BUS_ROOT, MATCH_PNP_ID, "Mouse",
        ids_mouse, desc_mouse,
        "Apple Force Touch Trackpad (PS/2 bridge)", 0
    },
    {
        BUS_PCI, MATCH_PCI_VID_DID, "Display",
        ids_display_pci, desc_display,
        "Apple M3 Max Display (VGA compatibility)", 0
    },
    {
        BUS_ROOT | BUS_BIOS | BUS_ACPI, MATCH_PNP_ID, "Display",
        ids_display_pnp, desc_display,
        "Apple M3 Max Display (VGA compatibility)", 0
    },
    {
        BUS_MONITOR, MATCH_MONITOR_ID, "Monitor",
        ids_monitor, desc_monitor_base,
        "Built-in Liquid Retina XDR Display", 1
    },
    {
        BUS_ROOT | BUS_BIOS | BUS_ACPI, MATCH_PNP_ID, "System",
        ids_sysboard, desc_sysboard,
        "Apple MacBook Pro (M3 Max, J516c)", 0
    },
    {
        BUS_ROOT | BUS_BIOS | BUS_ACPI, MATCH_PNP_ID, "System",
        ids_apm, desc_apm,
        "Apple System Management Controller (APM bridge)", 0
    }
};

static unsigned int classify_enumerator(const char *name) {
    if (str_ieq(name, "PCI"))     return BUS_PCI;
    if (str_ieq(name, "BIOS"))    return BUS_BIOS;
    if (str_ieq(name, "ACPI"))    return BUS_ACPI;
    if (str_ieq(name, "ROOT"))    return BUS_ROOT;
    if (str_ieq(name, "MONITOR")) return BUS_MONITOR;
    return BUS_NONE;
}

/* Validate Driver == "<expected_class>\<1..8 ASCII digits>" (no traversal). */
static int driver_matches_class(const char *driver, const char *expected_class) {
    DWORD clen = str_len(expected_class);
    DWORD i, digits = 0u;

    if (!str_iprefix(driver, expected_class))
        return 0;
    if (driver[clen] != '\\')
        return 0;
    for (i = clen + 1u; driver[i] != '\0'; ++i) {
        if (driver[i] < '0' || driver[i] > '9')
            return 0;
        ++digits;
    }
    return digits >= 1u && digits <= 8u;
}

/* Match "VEN_xxxx&DEV_yyyy" with exact boundary ('\0' or '&'). */
static int pci_id_matches(const char *token, const char *vid_did) {
    DWORD len = str_len(vid_did);
    if (!str_iprefix(token, vid_did))
        return 0;
    return token[len] == '\0' || token[len] == '&';
}

/* Match "[*]<PNPxxxx>" case-insensitively with exact end of token. */
static int pnp_id_matches(const char *token, const char *pnp_id) {
    if (token[0] == '*')
        ++token;
    return str_ieq(token, pnp_id);
}

static int id_token_matches_rule(const struct device_rule *rule,
                                 const char *enumerator,
                                 const char *token,
                                 int strip_bus_prefix) {
    const char *p = token;
    unsigned int i;

    if (strip_bus_prefix) {
        DWORD elen = str_len(enumerator);
        if (str_iprefix(p, enumerator) && p[elen] == '\\')
            p += elen + 1u;
    }

    for (i = 0u; rule->ids[i] != NULL; ++i) {
        if (rule->mode == MATCH_PCI_VID_DID) {
            if (pci_id_matches(p, rule->ids[i]))
                return 1;
        } else if (rule->mode == MATCH_PNP_ID) {
            if (pnp_id_matches(p, rule->ids[i]))
                return 1;
        } else if (rule->mode == MATCH_MONITOR_ID) {
            if (str_ieq(p, rule->ids[i]))
                return 1;
        }
    }
    return 0;
}

/*
 * Win9x HardwareID is a comma-separated REG_SZ list. Check whether at least
 * one non-empty comma-delimited token matches the rule.
 */
static int hwid_list_matches(const struct device_rule *rule,
                             const char *enumerator,
                             const char *hwid_list) {
    char tok[STR_CAP];
    const char *p = hwid_list;

    while (*p != '\0') {
        DWORD n = 0u;
        while (*p == ' ' || *p == '\t' || *p == ',')
            ++p;
        if (*p == '\0')
            break;
        while (*p != '\0' && *p != ',') {
            if (n + 1u < sizeof(tok))
                tok[n++] = *p;
            ++p;
        }
        while (n > 0u && (tok[n - 1u] == ' ' || tok[n - 1u] == '\t'))
            --n;
        tok[n] = '\0';
        if (n > 0u && id_token_matches_rule(rule, enumerator, tok, 1))
            return 1;
    }
    return 0;
}

static int desc_is_stock(const struct device_rule *rule, int os_kind,
                         const char *desc) {
    unsigned int i;
    for (i = 0u; rule->stock_descs[i] != NULL; ++i) {
        if (str_eq(desc, rule->stock_descs[i]))
            return 1;
    }
    if (rule->win98_me_extra_desc && os_kind != J516C_OS_WIN95) {
        for (i = 0u; desc_monitor_98me[i] != NULL; ++i) {
            if (str_eq(desc, desc_monitor_98me[i]))
                return 1;
        }
    }
    return 0;
}

static const struct device_rule *match_rule(int os_kind,
                                            unsigned int bus_bit,
                                            const char *enumerator,
                                            const char *devid,
                                            const char *driver,
                                            const char *cls_val,
                                            const char *hwid_val,
                                            int has_hwid) {
    unsigned int i;
    for (i = 0u; i < (unsigned int)(sizeof(g_rules) / sizeof(g_rules[0])); ++i) {
        const struct device_rule *r = &g_rules[i];
        int devid_ok;

        if ((r->bus_mask & bus_bit) == 0u)
            continue;
        if (!driver_matches_class(driver, r->class_name))
            continue;
        if (cls_val[0] != '\0' && !str_ieq(cls_val, r->class_name))
            continue;

        devid_ok = id_token_matches_rule(r, enumerator, devid, 0);
        if (!devid_ok) {
            /* Preserve exact Win95 OSR2 Monitor\0001 and Monitor\0002 compat. */
            if (os_kind == J516C_OS_WIN95 && r->mode == MATCH_MONITOR_ID &&
                (str_ieq(driver, "Monitor\\0001") ||
                 str_ieq(driver, "Monitor\\0002"))) {
                return r;
            }
            continue;
        }

        if (has_hwid && hwid_val[0] != '\0') {
            if (!hwid_list_matches(r, enumerator, hwid_val))
                continue;
        }

        return r;
    }
    return NULL;
}

/* -------------------------------------------------------------------------
 * Safe per-device inspection and atomic/rollback-guarded labeling
 * ------------------------------------------------------------------------- */

static void process_instance(HKEY devid_key,
                             const char *enumerator,
                             unsigned int bus_bit,
                             const char *devid,
                             const char *inst_name,
                             unsigned int flags,
                             int trace_enabled,
                             struct j516c_identity_report *rep) {
    HKEY ro_key = NULL;
    HKEY rw_key = NULL;
    HKEY cls_ro = NULL;
    HKEY cls_rw = NULL;
    char desc[STR_CAP], driver[STR_CAP], cls_val[STR_CAP];
    char friendly[STR_CAP], cls_path[STR_CAP], drv_desc[STR_CAP];
    char hwid[HWID_CAP];
    DWORD cfg_flags = 0u;
    LONG rc_friendly, rc_hwid, rc_cls_desc;
    int has_friendly = 0, has_cls_desc = 0, need_cls_write = 0;
    int desc_is_target, friendly_is_target, cls_desc_is_target;
    const struct device_rule *rule;

    if (RegOpenKeyExA(devid_key, inst_name, 0u, KEY_QUERY_VALUE, &ro_key)
        != ERROR_SUCCESS)
        return;

    ++rep->scanned;

    /* Required baseline fields: DeviceDesc and Driver (non-empty). */
    if (read_reg_sz(ro_key, "DeviceDesc", desc, sizeof(desc)) != ERROR_SUCCESS ||
        desc[0] == '\0' ||
        read_reg_sz(ro_key, "Driver", driver, sizeof(driver)) != ERROR_SUCCESS ||
        driver[0] == '\0') {
        ++rep->skipped_unrecognized;
        RegCloseKey(ro_key);
        return;
    }

    /* Skip devices with broken/pending driver installations. */
    if (read_reg_u32(ro_key, "ConfigFlags", &cfg_flags) == ERROR_SUCCESS &&
        (cfg_flags & (CF_REINSTALL | CF_FAILEDINSTALL)) != 0u) {
        ++rep->skipped_unrecognized;
        RegCloseKey(ro_key);
        return;
    }

    /* Optional Class check (if present, must be REG_SZ matching rule class). */
    cls_val[0] = '\0';
    {
        LONG rc_cls = read_reg_sz(ro_key, "Class", cls_val, sizeof(cls_val));
        if (rc_cls != ERROR_SUCCESS && rc_cls != ERROR_FILE_NOT_FOUND) {
            ++rep->skipped_unrecognized;
            RegCloseKey(ro_key);
            return;
        }
    }

    /* Optional HardwareID check (if present, must be valid REG_SZ and match). */
    hwid[0] = '\0';
    rc_hwid = read_reg_sz(ro_key, "HardwareID", hwid, sizeof(hwid));
    if (rc_hwid != ERROR_SUCCESS && rc_hwid != ERROR_FILE_NOT_FOUND) {
        ++rep->skipped_unrecognized;
        RegCloseKey(ro_key);
        return;
    }

    rule = match_rule(rep->os_kind, bus_bit, enumerator, devid, driver,
                      cls_val, hwid, rc_hwid == ERROR_SUCCESS);
    if (!rule) {
        ++rep->skipped_unrecognized;
        RegCloseKey(ro_key);
        return;
    }

    ++rep->matched;

    /* Check DeviceDesc: must be allowlisted stock string or already target label. */
    desc_is_target = str_eq(desc, rule->label);
    if (!desc_is_target && !desc_is_stock(rule, rep->os_kind, desc)) {
        ++rep->skipped_custom;
        RegCloseKey(ro_key);
        return;
    }

    /* Check FriendlyName: preserve any non-empty custom user name. */
    friendly[0] = '\0';
    rc_friendly = read_reg_sz(ro_key, "FriendlyName", friendly, sizeof(friendly));
    if (rc_friendly == ERROR_SUCCESS) {
        has_friendly = 1;
        friendly_is_target = str_eq(friendly, rule->label);
        if (friendly[0] != '\0' &&
            !friendly_is_target &&
            !str_eq(friendly, desc)) {
            ++rep->skipped_custom;
            RegCloseKey(ro_key);
            return;
        }
    } else if (rc_friendly == ERROR_FILE_NOT_FOUND) {
        friendly_is_target = 0;
    } else {
        /* Unexpected type/size on FriendlyName: never clobber. */
        ++rep->skipped_custom;
        RegCloseKey(ro_key);
        return;
    }

    /* Inspect Services\Class\<driver>\DriverDesc before writing anything. */
    drv_desc[0] = '\0';
    cls_desc_is_target = 1;
    if (str_copy_bounded(cls_path, sizeof(cls_path), CLASS_ROOT) &&
        str_append_bounded(cls_path, sizeof(cls_path), driver) &&
        RegOpenKeyExA(HKEY_LOCAL_MACHINE, cls_path, 0u, KEY_QUERY_VALUE, &cls_ro)
        == ERROR_SUCCESS) {
        rc_cls_desc = read_reg_sz(cls_ro, "DriverDesc", drv_desc, sizeof(drv_desc));
        RegCloseKey(cls_ro);
        cls_ro = NULL;
        if (rc_cls_desc == ERROR_SUCCESS) {
            has_cls_desc = 1;
            cls_desc_is_target = str_eq(drv_desc, rule->label);
            if (!cls_desc_is_target) {
                if (!str_eq(drv_desc, desc) &&
                    !desc_is_stock(rule, rep->os_kind, drv_desc)) {
                    /* Third-party or user-customized class driver desc. */
                    ++rep->skipped_custom;
                    RegCloseKey(ro_key);
                    return;
                }
                need_cls_write = 1;
            }
        } else if (rc_cls_desc != ERROR_FILE_NOT_FOUND) {
            ++rep->skipped_custom;
            RegCloseKey(ro_key);
            return;
        }
    }

    RegCloseKey(ro_key);
    ro_key = NULL;

    /* Idempotent short-circuit: already fully labeled, zero writes needed. */
    if (desc_is_target && friendly_is_target && (!has_cls_desc || cls_desc_is_target)) {
        ++rep->already_labeled;
        return;
    }

    if ((flags & J516C_RUN_DRY_RUN) != 0u) {
        ++rep->updated;
        return;
    }

    /* Open device instance key for write only after all read checks pass. */
    if (RegOpenKeyExA(devid_key, inst_name, 0u,
                      KEY_QUERY_VALUE | KEY_SET_VALUE, &rw_key) != ERROR_SUCCESS) {
        ++rep->write_errors;
        return;
    }

    if (!write_reg_sz_verified(rw_key, "FriendlyName", rule->label)) {
        ++rep->write_errors;
        RegCloseKey(rw_key);
        return;
    }

    if (!desc_is_target && !write_reg_sz_verified(rw_key, "DeviceDesc", rule->label)) {
        /* Roll back FriendlyName on partial failure. */
        if (has_friendly)
            (void)write_reg_sz_verified(rw_key, "FriendlyName", friendly);
        else
            (void)RegDeleteValueA(rw_key, "FriendlyName");
        ++rep->write_errors;
        RegCloseKey(rw_key);
        return;
    }

    if (need_cls_write) {
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, cls_path, 0u,
                          KEY_QUERY_VALUE | KEY_SET_VALUE, &cls_rw) != ERROR_SUCCESS ||
            !write_reg_sz_verified(cls_rw, "DriverDesc", rule->label)) {
            if (cls_rw)
                RegCloseKey(cls_rw);
            /* Roll back Enum updates so Enum and Class stay consistent. */
            if (!desc_is_target)
                (void)write_reg_sz_verified(rw_key, "DeviceDesc", desc);
            if (has_friendly)
                (void)write_reg_sz_verified(rw_key, "FriendlyName", friendly);
            else
                (void)RegDeleteValueA(rw_key, "FriendlyName");
            ++rep->write_errors;
            RegCloseKey(rw_key);
            return;
        }
        RegCloseKey(cls_rw);
    }

    RegCloseKey(rw_key);
    ++rep->updated;
    trace_str(trace_enabled, "[G9NAME] ");
    trace_str(trace_enabled, rule->label);
    trace_str(trace_enabled, "\r\n");
}

static void walk_devid(HKEY enum_bus_key,
                       const char *enumerator,
                       unsigned int bus_bit,
                       const char *devid,
                       unsigned int flags,
                       int trace_enabled,
                       struct j516c_identity_report *rep) {
    HKEY devid_key = NULL;
    char inst_name[STR_CAP];
    DWORD i;

    if (RegOpenKeyExA(enum_bus_key, devid, 0u,
                      KEY_ENUMERATE_SUB_KEYS, &devid_key) != ERROR_SUCCESS)
        return;

    for (i = 0u; i < MAX_INST_KEYS; ++i) {
        DWORD len = (DWORD)sizeof(inst_name);
        LONG rc = RegEnumKeyExA(devid_key, i, inst_name, &len,
                                NULL, NULL, NULL, NULL);
        if (rc == ERROR_NO_MORE_ITEMS)
            break;
        if (rc == ERROR_MORE_DATA)
            continue;
        if (rc != ERROR_SUCCESS)
            break;
        inst_name[sizeof(inst_name) - 1u] = '\0';
        process_instance(devid_key, enumerator, bus_bit, devid, inst_name,
                         flags, trace_enabled, rep);
    }

    RegCloseKey(devid_key);
}

static void walk_enumerator(HKEY enum_root,
                            const char *enumerator,
                            unsigned int bus_bit,
                            unsigned int flags,
                            int trace_enabled,
                            struct j516c_identity_report *rep) {
    HKEY bus_key = NULL;
    char devid[STR_CAP];
    DWORD i;

    if (RegOpenKeyExA(enum_root, enumerator, 0u,
                      KEY_ENUMERATE_SUB_KEYS, &bus_key) != ERROR_SUCCESS)
        return;

    for (i = 0u; i < MAX_DEVID_KEYS; ++i) {
        DWORD len = (DWORD)sizeof(devid);
        LONG rc = RegEnumKeyExA(bus_key, i, devid, &len,
                                NULL, NULL, NULL, NULL);
        if (rc == ERROR_NO_MORE_ITEMS)
            break;
        if (rc == ERROR_MORE_DATA)
            continue;
        if (rc != ERROR_SUCCESS)
            break;
        devid[sizeof(devid) - 1u] = '\0';
        walk_devid(bus_key, enumerator, bus_bit, devid,
                   flags, trace_enabled, rep);
    }

    RegCloseKey(bus_key);
}

/* -------------------------------------------------------------------------
 * Public entry points
 * ------------------------------------------------------------------------- */

int j516c_labels_run(unsigned int flags, struct j516c_identity_report *report) {
    struct j516c_identity_report rep;
    HKEY enum_root = NULL;
    char enumerator[STR_CAP];
    DWORD i;
    int trace_enabled;

    if (g_data_anchor == 0u)
        g_data_anchor = 1u;

    /* Reject unsupported OS or unknown 98/Me host before any I/O or writes. */
    if (j516c_probe_host(flags, &rep) != J516C_OK) {
        copy_report(report, &rep);
        return rep.status;
    }

    trace_enabled = ((flags & (J516C_RUN_NO_SERIAL | J516C_RUN_DRY_RUN)) == 0u);

    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Enum", 0u,
                      KEY_ENUMERATE_SUB_KEYS, &enum_root) != ERROR_SUCCESS) {
        rep.status = J516C_ERR_ENUM_OPEN;
        copy_report(report, &rep);
        return rep.status;
    }

    for (i = 0u; i < MAX_ENUM_KEYS; ++i) {
        DWORD len = (DWORD)sizeof(enumerator);
        unsigned int bus_bit;
        LONG rc = RegEnumKeyExA(enum_root, i, enumerator, &len,
                                NULL, NULL, NULL, NULL);
        if (rc == ERROR_NO_MORE_ITEMS)
            break;
        if (rc == ERROR_MORE_DATA)
            continue;
        if (rc != ERROR_SUCCESS)
            break;
        enumerator[sizeof(enumerator) - 1u] = '\0';
        bus_bit = classify_enumerator(enumerator);
        if (bus_bit == BUS_NONE)
            continue;
        walk_enumerator(enum_root, enumerator, bus_bit,
                        flags, trace_enabled, &rep);
    }

    RegCloseKey(enum_root);
    trace_str(trace_enabled, "[G9NAME] complete\r\n");

    rep.status = J516C_OK;
    copy_report(report, &rep);
    return J516C_OK;
}

void j516c_labels(void) {
    (void)j516c_labels_run(J516C_RUN_DEFAULT, NULL);
}
