/* SPDX-License-Identifier: MIT */
/*
 * J516c Device Manager hardware label interface for Windows 95,
 * Windows 98 (FE and SE), and Windows Me.
 *
 * Dependencies: KERNEL32.dll and ADVAPI32.dll only (no CRT, no SETUPAPI).
 * Safe to call from tools/win95/desktop.c or a Win98/Me desktop launcher.
 */
#ifndef G9X_J516C_IDENTITY_H
#define G9X_J516C_IDENTITY_H

/* Supported Win9x OS editions detected via GetVersionExA(). */
enum j516c_os_kind {
    J516C_OS_UNSUPPORTED = 0,
    J516C_OS_WIN95       = 1, /* 4.00 (RTM / OSR1 / OSR2 / OSR2.5) */
    J516C_OS_WIN98_FE    = 2, /* 4.10.1998 */
    J516C_OS_WIN98_SE    = 3, /* 4.10.2222 */
    J516C_OS_WINME       = 4  /* 4.90.3000 */
};

/* Result codes returned by j516c_probe_host() and j516c_labels_run(). */
enum j516c_status {
    J516C_OK                 = 0, /* Host accepted; enumeration completed */
    J516C_ERR_UNSUPPORTED_OS = 1, /* Non-Win9x or unsupported Win9x build */
    J516C_ERR_UNKNOWN_HOST   = 2, /* Missing AuroraCsm firmware signatures */
    J516C_ERR_WRONG_MACHINE  = 3, /* Conflicting SMBIOS or registry target */
    J516C_ERR_NO_ATTESTATION = 4, /* AuroraCsm found without J516c/G9 evidence */
    J516C_ERR_ENUM_OPEN      = 5  /* Failed to open HKLM\Enum */
};

/* Bitmask of read-only host and target signals collected before any hardware I/O. */
enum j516c_host_flags {
    J516C_HOST_BIOS_BANNER   = 0x0001u, /* 0x000FE000 "Aurora CSM" */
    J516C_HOST_ACPI_RSDP     = 0x0002u, /* 0x000E0000 RSDP OEM "AURORA" */
    J516C_HOST_SMBIOS_AURORA = 0x0004u, /* 0x000E1000 SMBIOS "Aurora Silicon" */
    J516C_HOST_SMBIOS_J516C  = 0x0008u, /* SMBIOS Type 1 names J516c/Mac15,9 */
    J516C_HOST_SMBIOS_OTHER  = 0x0010u, /* SMBIOS Type 1 names another machine */
    J516C_HOST_OEMINFO_J516C = 0x0020u, /* %SystemRoot%\SYSTEM\OEMINFO.INI J516c */
    J516C_HOST_REG_J516C     = 0x0040u, /* HKLM\Software\Glass9x Target=J516c */
    J516C_HOST_REG_OTHER     = 0x0080u, /* HKLM\Software\Glass9x conflicting target */
    J516C_HOST_G9SM          = 0x0100u, /* 0x000FD000 valid G9SM header */
    J516C_HOST_G9TP          = 0x0200u, /* 0x000FD040 valid G9TP header */
    J516C_HOST_G9WB          = 0x0400u  /* 0x000FD070 valid G9WB magic */
};

/* Optional behavior flags for j516c_probe_host() and j516c_labels_run(). */
enum j516c_run_flags {
    J516C_RUN_DEFAULT         = 0x0000u, /* Strict 98/Me host gate; Win95 compat */
    J516C_RUN_STRICT_95       = 0x0001u, /* Enforce 98/Me host gate on Win95 too */
    J516C_RUN_NO_SERIAL       = 0x0002u, /* Suppress COM1 0x3f8 [G9NAME] trace */
    J516C_RUN_DRY_RUN         = 0x0004u, /* Enumerate only; zero registry writes */
    J516C_RUN_REQUIRE_G9_FW   = 0x0008u, /* Require live G9SM/G9TP/G9WB block */
    J516C_RUN_REQUIRE_TARGET  = 0x0010u  /* Require explicit J516c/Mac15,9 marker */
};

struct j516c_identity_report {
    int          status;               /* enum j516c_status */
    int          os_kind;              /* enum j516c_os_kind */
    unsigned int os_major;
    unsigned int os_minor;
    unsigned int os_build;
    unsigned int host_flags;           /* bitmask of enum j516c_host_flags */
    unsigned int scanned;              /* HKLM\Enum device instances inspected */
    unsigned int matched;              /* recognized J516c devices matched */
    unsigned int updated;              /* devices newly labeled and verified */
    unsigned int already_labeled;      /* devices already holding target label */
    unsigned int skipped_custom;       /* recognized devices with custom names */
    unsigned int skipped_unrecognized; /* unrecognized/unrelated/failed devices */
    unsigned int write_errors;         /* failed registry write/readback ops */
};

/*
 * Legacy zero-argument entry point called by tools/win95/desktop.c and
 * compatible Win9x desktop launchers. Equivalent to:
 *   (void)j516c_labels_run(J516C_RUN_DEFAULT, NULL);
 */
void j516c_labels(void);

/*
 * Check OS version and read-only host/target preconditions without executing
 * hardware I/O or modifying the registry. Returns enum j516c_status.
 */
int j516c_probe_host(unsigned int flags, struct j516c_identity_report *report);

/*
 * Verify host preconditions and dynamically label recognized J516c Device
 * Manager entries on Win95, Win98 FE, Win98 SE, and Windows Me.
 * Preserves hardware IDs, bus resources, driver files, network bindings,
 * unrecognized devices, and user-supplied names.
 * report may be NULL. Returns enum j516c_status.
 */
int j516c_labels_run(unsigned int flags, struct j516c_identity_report *report);

#endif /* G9X_J516C_IDENTITY_H */
