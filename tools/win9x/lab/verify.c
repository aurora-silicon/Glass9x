/* Installed desktop replay for a fresh disposable 98/Me image.
 * Never start the tray helpers here. G9START owns them. Emit only fixed
 * diagnostic markers, even when screen and disk capture are disabled.
 *
 * Default behavior writes and verifies 8 MiB in C:\G9X\REPLAY.BIN using
 * CREATE_NEW. Opt-in two-boot 32 MiB persistence testing activates only when
 * C:\G9X\PERSIST.MRK contains the exact fail-closed marker payload, uses only
 * ordinary Windows file I/O, never replaces existing unrelated files, and
 * never forces IDE DMA state. */
#define WIN32_LEAN_AND_MEAN
#define WINVER 0x0400
#include <windows.h>

#ifndef INVALID_FILE_SIZE
#define INVALID_FILE_SIZE ((DWORD)0xFFFFFFFFu)
#endif
#ifndef INVALID_SET_FILE_POINTER
#define INVALID_SET_FILE_POINTER ((DWORD)0xFFFFFFFFu)
#endif

#define BLOCK_DWORDS         8192u
#define BLOCK_BYTES          (BLOCK_DWORDS * 4u)
#define REPLAY_BLOCKS        256u
#define REPLAY_BYTES         (REPLAY_BLOCKS * BLOCK_BYTES)
#define PERSIST_BLOCKS       1024u
#define PERSIST_BYTES        (PERSIST_BLOCKS * BLOCK_BYTES)
#define PERSIST_MIN_FREE_MIB 48u

#define PERSIST_STEP         0x9E3779B1u
#define PERSIST_SEED         0x50535431u
#define PERSIST_MASK_MUL     0x27D4EB2Du
#define PERSIST_MASK_XOR     0xA55A5AA5u

#define PATH_REPLAY          "C:\\G9X\\REPLAY.BIN"
#define PATH_PERSIST_MRK     "C:\\G9X\\PERSIST.MRK"
#define PATH_PERSIST_BIN     "C:\\G9X\\PERSIST.BIN"
#define PATH_PERSIST_B1      "C:\\G9X\\PERSIST.B1"
#define PATH_PERSIST_B2      "C:\\G9X\\PERSIST.B2"
#define PATH_APMTEST          "C:\\G9X\\APMTEST.TXT"

#define MAGIC_HEADER         "GLASS9X-DISPOSABLE-PERSIST-V1"
#define MAGIC_MARKER_LINE2   "SIZE_MIB=32"
#define MAGIC_B1_LINE2       "PHASE=BOOT1_DONE"
#define MAGIC_B2_LINE2       "PHASE=BOOT2_DONE"
#define CONTENT_B1           "GLASS9X-DISPOSABLE-PERSIST-V1\r\nPHASE=BOOT1_DONE\r\n"
#define CONTENT_B2           "GLASS9X-DISPOSABLE-PERSIST-V1\r\nPHASE=BOOT2_DONE\r\n"

enum {
    PERSIST_OFF = 0,
    PERSIST_BOOT1 = 1,
    PERSIST_BOOT2 = 2,
    PERSIST_DONE = 3,
    PERSIST_INVALID = 4,
    PERSIST_CONFLICT = 5
};

/* Initialized writable global ensures a valid non-zero PE32 BaseOfData. */
static volatile DWORD g_data_anchor = 0x39475631u;
static DWORD io_buf[BLOCK_DWORDS];
static char reportbuf[8192];

static void zero_bytes(void *ptr, DWORD n) {
    volatile unsigned char *p = (volatile unsigned char *)ptr;
    DWORD i;
    for (i = 0u; i < n; i++)
        p[i] = 0u;
}

static void event(const char *s) {
    for (; *s; s++)
        __asm__ __volatile__("outb %%al,%%dx" ::"a"(*s), "d"((WORD)0x3f8));
}

static void start(const char *exe, UINT show) {
    if (WinExec(exe, show) <= 31)
        event("[VERIFY] launch failed\r\n");
}

/* Return 0 if absent, 1 if regular file exists, -1 if directory or error. */
static int file_state(const char *path) {
    DWORD attr = GetFileAttributesA(path);
    if (attr == INVALID_FILE_ATTRIBUTES) {
        DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND)
            return 0;
        return -1;
    }
    if ((attr & FILE_ATTRIBUTE_DIRECTORY) != 0u)
        return -1;
    return 1;
}

static int match_line_eol(const char *buf, DWORD count, DWORD *pos, const char *line) {
    DWORD len = (DWORD)lstrlenA(line);
    DWORD p = *pos;
    DWORD k;
    if (p + len >= count)
        return 0;
    for (k = 0u; k < len; k++) {
        if (buf[p + k] != line[k])
            return 0;
    }
    p += len;
    if (buf[p] == '\r') {
        p++;
        if (p >= count || buf[p] != '\n')
            return 0;
        p++;
    } else if (buf[p] == '\n') {
        p++;
    } else {
        return 0;
    }
    *pos = p;
    return 1;
}

/* Return 0 if absent, 1 if exact two-line magic file, -1 otherwise (fail closed). */
static int check_magic_file(const char *path, const char *line1, const char *line2) {
    char tmp[96];
    DWORD hi = 0u, lo, count = 0u, pos = 0u;
    HANDLE f;
    int st = file_state(path);
    if (st <= 0)
        return st;
    f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return -1;
    lo = GetFileSize(f, &hi);
    if (hi != 0u || lo == 0u || lo > (DWORD)sizeof(tmp)) {
        CloseHandle(f);
        return -1;
    }
    if (!ReadFile(f, tmp, lo, &count, NULL) || count != lo) {
        CloseHandle(f);
        return -1;
    }
    CloseHandle(f);
    if (!match_line_eol(tmp, count, &pos, line1))
        return -1;
    if (!match_line_eol(tmp, count, &pos, line2))
        return -1;
    return (pos == count) ? 1 : -1;
}

/* Always CREATE_NEW so existing files can never be overwritten. */
static int write_magic_file_new(const char *path, const char *content, const char *line2) {
    DWORD len = (DWORD)lstrlenA(content);
    DWORD count = 0u;
    HANDLE f = CreateFileA(path, GENERIC_WRITE, 0u, NULL, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    if (!WriteFile(f, content, len, &count, NULL) || count != len) {
        CloseHandle(f);
        return 0;
    }
    if (!FlushFileBuffers(f)) {
        CloseHandle(f);
        return 0;
    }
    if (!CloseHandle(f))
        return 0;
    return check_magic_file(path, MAGIC_HEADER, line2) == 1;
}

static int verify_replay_file(const char *p) {
    DWORD block, count, i, hi = 0u, lo;
    BYTE extra = 0u;
    HANDLE f = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    lo = GetFileSize(f, &hi);
    if (lo != REPLAY_BYTES || hi != 0u) {
        CloseHandle(f);
        return 0;
    }
    for (block = 0u; block < REPLAY_BLOCKS; block++) {
        if (!ReadFile(f, io_buf, sizeof(io_buf), &count, NULL) || count != sizeof(io_buf)) {
            CloseHandle(f);
            return 0;
        }
        for (i = 0u; i < BLOCK_DWORDS; i++) {
            if (io_buf[i] != block * BLOCK_DWORDS + i) {
                CloseHandle(f);
                return 0;
            }
        }
    }
    if (!ReadFile(f, &extra, 1u, &count, NULL) || count != 0u) {
        CloseHandle(f);
        return 0;
    }
    return CloseHandle(f);
}

/* Exercise a new 8 MiB file on the test disk. Check short transfers, failed flush,
   stale reads and out-of-order blocks. Compare again offline after shutdown. */
static int exercise(void) {
    DWORD block, count, i;
    HANDLE f = CreateFileA(PATH_REPLAY, GENERIC_WRITE, 0u, NULL, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    for (block = 0u; block < REPLAY_BLOCKS; block++) {
        for (i = 0u; i < BLOCK_DWORDS; i++)
            io_buf[i] = block * BLOCK_DWORDS + i;
        if (!WriteFile(f, io_buf, sizeof(io_buf), &count, NULL) || count != sizeof(io_buf)) {
            CloseHandle(f);
            return 0;
        }
    }
    if (!FlushFileBuffers(f)) {
        CloseHandle(f);
        return 0;
    }
    if (!CloseHandle(f))
        return 0;
    return verify_replay_file(PATH_REPLAY);
}

static void fill_persist_block(DWORD *out, DWORD block) {
    DWORD v = (block * BLOCK_DWORDS) * PERSIST_STEP + PERSIST_SEED;
    DWORD mask = (block * PERSIST_MASK_MUL) ^ PERSIST_MASK_XOR;
    DWORD i;
    for (i = 0u; i < BLOCK_DWORDS; i++) {
        out[i] = v ^ mask;
        v += PERSIST_STEP;
    }
}

static int check_persist_block(const DWORD *in, DWORD block) {
    DWORD v = (block * BLOCK_DWORDS) * PERSIST_STEP + PERSIST_SEED;
    DWORD mask = (block * PERSIST_MASK_MUL) ^ PERSIST_MASK_XOR;
    DWORD i;
    for (i = 0u; i < BLOCK_DWORDS; i++) {
        if (in[i] != (v ^ mask))
            return 0;
        v += PERSIST_STEP;
    }
    return 1;
}

static int has_enough_free_space(DWORD min_mib) {
    DWORD spc = 0u, bps = 0u, free_c = 0u, tot_c = 0u;
    DWORD bpc, free_mib;
    if (!GetDiskFreeSpaceA("C:\\", &spc, &bps, &free_c, &tot_c))
        return 0;
    if (spc == 0u || bps == 0u)
        return 0;
    bpc = spc * bps;
    if (bpc == 0u)
        return 0;
    if (bpc >= 1024u) {
        DWORD kpc = bpc >> 10;
        free_mib = (free_c / 1024u) * kpc + ((free_c % 1024u) * kpc) / 1024u;
    } else {
        DWORD cpk = 1024u / bpc;
        if (cpk == 0u)
            return 0;
        free_mib = free_c / (cpk * 1024u);
    }
    return free_mib >= min_mib;
}

static int verify_persist_file(const char *p) {
    static const DWORD seek_blocks[5] = { 1023u, 512u, 255u, 1u, 0u };
    DWORD block, count, hi = 0u, lo, s;
    BYTE extra = 0u;
    HANDLE f = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    lo = GetFileSize(f, &hi);
    if (lo != PERSIST_BYTES || hi != 0u) {
        CloseHandle(f);
        return 0;
    }
    for (block = 0u; block < PERSIST_BLOCKS; block++) {
        if (!ReadFile(f, io_buf, sizeof(io_buf), &count, NULL) || count != sizeof(io_buf)) {
            CloseHandle(f);
            return 0;
        }
        if (!check_persist_block(io_buf, block)) {
            CloseHandle(f);
            return 0;
        }
    }
    if (!ReadFile(f, &extra, 1u, &count, NULL) || count != 0u) {
        CloseHandle(f);
        return 0;
    }
    for (s = 0u; s < 5u; s++) {
        DWORD blk = seek_blocks[s];
        DWORD off = blk * BLOCK_BYTES;
        DWORD pos = SetFilePointer(f, (LONG)off, NULL, FILE_BEGIN);
        if (pos == INVALID_SET_FILE_POINTER || pos != off) {
            CloseHandle(f);
            return 0;
        }
        if (!ReadFile(f, io_buf, sizeof(io_buf), &count, NULL) || count != sizeof(io_buf)) {
            CloseHandle(f);
            return 0;
        }
        if (!check_persist_block(io_buf, blk)) {
            CloseHandle(f);
            return 0;
        }
    }
    return CloseHandle(f);
}

static int write_and_verify_persist_file(void) {
    DWORD block, count;
    HANDLE f = CreateFileA(PATH_PERSIST_BIN, GENERIC_WRITE, 0u, NULL, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    for (block = 0u; block < PERSIST_BLOCKS; block++) {
        fill_persist_block(io_buf, block);
        if (!WriteFile(f, io_buf, sizeof(io_buf), &count, NULL) || count != sizeof(io_buf)) {
            CloseHandle(f);
            return 0;
        }
    }
    if (!FlushFileBuffers(f)) {
        CloseHandle(f);
        return 0;
    }
    if (!CloseHandle(f))
        return 0;
    return verify_persist_file(PATH_PERSIST_BIN);
}

static int detect_persist_mode(void) {
    int mrk = check_magic_file(PATH_PERSIST_MRK, MAGIC_HEADER, MAGIC_MARKER_LINE2);
    int b1, b2, bin;
    if (mrk == 0)
        return PERSIST_OFF;
    if (mrk < 0)
        return PERSIST_INVALID;
    b1 = check_magic_file(PATH_PERSIST_B1, MAGIC_HEADER, MAGIC_B1_LINE2);
    b2 = check_magic_file(PATH_PERSIST_B2, MAGIC_HEADER, MAGIC_B2_LINE2);
    bin = file_state(PATH_PERSIST_BIN);
    if (b1 < 0 || b2 < 0 || bin < 0)
        return PERSIST_CONFLICT;
    if (b1 == 0) {
        if (b2 != 0 || bin != 0 || file_state(PATH_REPLAY) != 0)
            return PERSIST_CONFLICT;
        return PERSIST_BOOT1;
    }
    if (b2 == 1)
        return PERSIST_DONE;
    if (file_state("C:\\G9X\\VIDEO2.TXT") != 0 ||
        file_state("C:\\G9X\\STORAGE2.TXT") != 0 ||
        file_state("C:\\G9X\\INPUT2.TXT") != 0)
        return PERSIST_CONFLICT;
    return PERSIST_BOOT2;
}

static int checkreport(const char *file, const char *field, const char *yes, const char *no) {
    DWORD count = 0u;
    HANDLE f = CreateFileA(file, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, 0u, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        event("[DISKTEST] missing report\r\n");
        return 0;
    }
    if (!ReadFile(f, reportbuf, sizeof(reportbuf) - 1, &count, NULL))
        count = 0u;
    CloseHandle(f);
    reportbuf[count] = 0;
    int len = lstrlenA(field);
    for (int i = 0; i + len <= (int)count; i++) {
        if (i && reportbuf[i - 1] != '\n')
            continue;
        int k = 0;
        while (k < len && field[k] == reportbuf[i + k])
            k++;
        if (k == len &&
            (!reportbuf[i + k] || reportbuf[i + k] == '\r' || reportbuf[i + k] == '\n')) {
            event(yes);
            return 1;
        }
    }
    event(no);
    return 0;
}

/* Positively distinguish PNP_ESDI_DMA_ENABLED=0 vs =1 vs missing/unexpected. */
static void report_dma_state(const char *file) {
    static const char prefix[] = "PNP_ESDI_DMA_ENABLED=";
    DWORD count = 0u;
    int plen = lstrlenA(prefix);
    int dma_lines = 0;
    int dma0 = 0;
    int dma1 = 0;
    int i;
    HANDLE f = CreateFileA(file, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, 0u, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        event("[DISKTEST] DMA state missing\r\n");
        return;
    }
    if (!ReadFile(f, reportbuf, sizeof(reportbuf) - 1, &count, NULL))
        count = 0u;
    CloseHandle(f);
    reportbuf[count] = 0;
    for (i = 0; i < (int)count; ) {
        int line_start = i;
        int line_end, line_len;
        while (i < (int)count && reportbuf[i] != '\n')
            i++;
        line_end = i;
        if (line_end > line_start && reportbuf[line_end - 1] == '\r')
            line_end--;
        if (i < (int)count && reportbuf[i] == '\n')
            i++;
        line_len = line_end - line_start;
        if (line_len >= plen) {
            int k = 0;
            while (k < plen && prefix[k] == reportbuf[line_start + k])
                k++;
            if (k == plen) {
                dma_lines++;
                if (line_len == plen + 1 && reportbuf[line_start + plen] == '0')
                    dma0 = 1;
                else if (line_len == plen + 1 && reportbuf[line_start + plen] == '1')
                    dma1 = 1;
            }
        }
    }
    if (dma_lines == 1 && dma0 && !dma1) {
        event("[DISKTEST] DMA=0 yes\r\n");
        event("[DISKTEST] DMA=1 no\r\n");
    } else if (dma_lines == 1 && dma1 && !dma0) {
        event("[DISKTEST] DMA=0 no\r\n");
        event("[DISKTEST] DMA=1 yes\r\n");
    } else {
        event("[DISKTEST] DMA=0 no\r\n");
        event("[DISKTEST] DMA=1 no\r\n");
        event("[DISKTEST] DMA state unexpected\r\n");
    }
}

/* Startup may have finished its APM report before this verifier runs.
 * Use a separate, fixed output and require the child that flushed it to
 * exit cleanly. FAT timestamps cannot distinguish a fresh report reliably. */
static int fresh_power_report(void) {
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    DWORD code = 1;
    char cmd[] = "C:\\G9X\\G9XAPM.EXE /labcheck";
    zero_bytes(&si, (DWORD)sizeof(si));
    zero_bytes(&pi, (DWORD)sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    if (!CreateProcessA("C:\\G9X\\G9XAPM.EXE", cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        return 0;
    CloseHandle(pi.hThread);
    int ok = WaitForSingleObject(pi.hProcess, 60000) == WAIT_OBJECT_0 &&
             GetExitCodeProcess(pi.hProcess, &code) && code == 0;
    CloseHandle(pi.hProcess);
    return ok;
}

void WINAPI WinMainCRTStartup(void) {
    MSG m;
    MEMORYSTATUS mem;
    char txt[100];
    int mode;
    int n;
    const char *video_path = "C:\\G9X\\VIDEO.TXT";
    const char *stor_path = "C:\\G9X\\STORAGE.TXT";
    const char *input_path = "C:\\G9X\\INPUT.TXT";

    g_data_anchor ^= 1u;
    PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE);
    for (n = 0; n < 480 && !FindWindowA("Shell_TrayWnd", NULL); n++)
        Sleep(250);
    if (n == 480) {
        event("[VERIFY] shell absent\r\n");
        ExitProcess(1);
    }
    event("[VERIFY] explorer\r\n");
    mem.dwLength = sizeof(mem);
    GlobalMemoryStatus(&mem);
    wsprintfA(txt, "[VERIFY] physical bytes %lu\r\n", mem.dwTotalPhys);
    event(txt);
    for (n = 0; n < 240 && !FindWindowA("G9XWifiPickerWnd", NULL); n++)
        Sleep(250);
    Sleep(2500);

    mode = detect_persist_mode();
    if (mode == PERSIST_CONFLICT) {
        event("[DISKTEST] persist conflict\r\n");
        event("[DISKTEST] done\r\n");
        ExitProcess(1);
    }
    if (mode == PERSIST_DONE) {
        event("[DISKTEST] persist phase done\r\n");
        event("[DISKTEST] persist already complete\r\n");
        event("[DISKTEST] done\r\n");
        ExitProcess(0);
    }

    if (mode == PERSIST_BOOT2) {
        video_path = "C:\\G9X\\VIDEO2.TXT";
        stor_path = "C:\\G9X\\STORAGE2.TXT";
        input_path = "C:\\G9X\\INPUT2.TXT";
        start("C:\\G9X\\G9XDISP.EXE /out:C:\\G9X\\VIDEO2.TXT", SW_HIDE);
        start("C:\\G9X\\G9XSTOR.EXE /out:C:\\G9X\\STORAGE2.TXT", SW_HIDE);
        start("C:\\G9X\\G9XINPT.EXE /probe /out:C:\\G9X\\INPUT2.TXT", SW_HIDE);
    } else {
        start("C:\\G9X\\G9XDISP.EXE /out:C:\\G9X\\VIDEO.TXT", SW_HIDE);
        start("C:\\G9X\\G9XSTOR.EXE /out:C:\\G9X\\STORAGE.TXT", SW_HIDE);
        start("C:\\G9X\\G9XINPT.EXE /probe /out:C:\\G9X\\INPUT.TXT", SW_HIDE);
    }

    Sleep(4000);

    if (mode == PERSIST_OFF) {
        event(exercise() ? "[VERIFY] 8 MiB write and read pass\r\n" : "[VERIFY] I/O failure\r\n");
        event("[DISKTEST] persist off\r\n");
    } else if (mode == PERSIST_INVALID) {
        event(exercise() ? "[VERIFY] 8 MiB write and read pass\r\n" : "[VERIFY] I/O failure\r\n");
        event("[DISKTEST] persist marker invalid\r\n");
    } else if (mode == PERSIST_BOOT1) {
        int replay_ok = exercise();
        event(replay_ok ? "[VERIFY] 8 MiB write and read pass\r\n" : "[VERIFY] I/O failure\r\n");
        event("[DISKTEST] persist phase boot1\r\n");
        if (!replay_ok) {
            event("[DISKTEST] persist skipped replay fail\r\n");
            event("[DISKTEST] persist boot1 fail\r\n");
        } else if (!has_enough_free_space(PERSIST_MIN_FREE_MIB)) {
            event("[DISKTEST] persist space fail\r\n");
            event("[DISKTEST] persist boot1 fail\r\n");
        } else if (write_and_verify_persist_file() &&
                   write_magic_file_new(PATH_PERSIST_B1, CONTENT_B1, MAGIC_B1_LINE2)) {
            event("[VERIFY] 32 MiB write and read pass\r\n");
            event("[DISKTEST] persist boot1 pass\r\n");
        } else {
            event("[VERIFY] 32 MiB I/O failure\r\n");
            event("[DISKTEST] persist boot1 fail\r\n");
        }
    } else {
        int replay_ok, persist_ok;
        event("[DISKTEST] persist phase boot2\r\n");
        replay_ok = verify_replay_file(PATH_REPLAY);
        event(replay_ok ? "[VERIFY] 8 MiB persist read pass\r\n"
                        : "[VERIFY] 8 MiB persist read fail\r\n");
        if (file_state(PATH_PERSIST_BIN) == 0)
            event("[DISKTEST] persist boot2 missing\r\n");
        persist_ok = verify_persist_file(PATH_PERSIST_BIN);
        event(persist_ok ? "[VERIFY] 32 MiB persist read pass\r\n"
                         : "[VERIFY] 32 MiB persist read fail\r\n");
        if (replay_ok && persist_ok &&
            write_magic_file_new(PATH_PERSIST_B2, CONTENT_B2, MAGIC_B2_LINE2)) {
            event("[DISKTEST] persist boot2 pass\r\n");
        } else {
            event("[DISKTEST] persist boot2 fail\r\n");
        }
    }

    Sleep(5000);
    for (int i = 0; i < 20; i++) {
        if (GetFileAttributesA(video_path) != INVALID_FILE_ATTRIBUTES &&
            GetFileAttributesA(input_path) != INVALID_FILE_ATTRIBUTES &&
            GetFileAttributesA(stor_path) != INVALID_FILE_ATTRIBUTES)
            break;
        Sleep(500);
    }

    checkreport(video_path, "RESULT=PASS",
                "[DISKTEST] display yes\r\n", "[DISKTEST] display no\r\n");
    checkreport(input_path, "RESULT=PASS",
                "[DISKTEST] input yes\r\n", "[DISKTEST] input no\r\n");
    checkreport(stor_path, "PNP_IDE_CHANNELS_STARTED=2",
                "[DISKTEST] two channels yes\r\n", "[DISKTEST] two channels no\r\n");
    checkreport(stor_path, "PNP_ESDI_STARTED=1",
                "[DISKTEST] one ESDI yes\r\n", "[DISKTEST] one ESDI no\r\n");
    checkreport(stor_path, "PNP_ESDI_DMA_ENABLED=1",
                "[DISKTEST] DMA yes\r\n", "[DISKTEST] DMA no\r\n");
    report_dma_state(stor_path);
    checkreport(stor_path, "IOS_NOIDE_FLAG=CLEAR",
                "[DISKTEST] NoIDE clear yes\r\n", "[DISKTEST] NoIDE clear no\r\n");
    checkreport(stor_path, "PNP_IDE_PORTDRV=ESDI_506",
                "[DISKTEST] portdrv ESDI_506 yes\r\n", "[DISKTEST] portdrv ESDI_506 no\r\n");
    checkreport(stor_path, "REASON=NO_ESDI_DISK",
                "[DISKTEST] fallback yes\r\n", "[DISKTEST] fallback no\r\n");
    checkreport(stor_path, "RESULT=PASS",
                "[DISKTEST] storage yes\r\n", "[DISKTEST] storage no\r\n");

    event("[DISKTEST] probing battery\r\n");
    if (fresh_power_report())
        checkreport(PATH_APMTEST, "result: PASS",
                    "[DISKTEST] battery yes\r\n", "[DISKTEST] battery no\r\n");
    else
        event("[DISKTEST] battery no\r\n");

    event("[DISKTEST] done\r\n");
    ExitProcess(0);
}
