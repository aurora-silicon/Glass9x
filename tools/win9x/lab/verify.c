/* Installed desktop replay for a fresh disposable 98/Me image.
 * Never start the tray helpers here. G9START owns them. Emit only fixed
 * diagnostic markers, even when screen and disk capture are disabled. */
#define WIN32_LEAN_AND_MEAN
#define WINVER 0x0400
#include <windows.h>
static void event(const char *s) {
    for (; *s; s++)
        __asm__ __volatile__("outb %%al,%%dx" ::"a"(*s), "d"((WORD)0x3f8));
}
static void start(const char *exe, UINT show) {
    if (WinExec(exe, show) <= 31)
        event("[VERIFY] launch failed\r\n");
}
/* Exercise a new file on the test disk. Check short transfers, failed flush,
   stale reads and out-of-order blocks. Compare again offline after shutdown. */
static int exercise(void) {
    static DWORD buf[8192];
    const char *p = "C:\\G9X\\REPLAY.BIN";
    DWORD block, count, i;
    HANDLE f = CreateFileA(p, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    for (block = 0; block < 256; block++) {
        for (i = 0; i < 8192; i++)
            buf[i] = block * 8192 + i;
        if (!WriteFile(f, buf, sizeof(buf), &count, NULL) || count != sizeof(buf)) {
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
    f = CreateFileA(p, GENERIC_READ, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    for (block = 0; block < 256; block++) {
        if (!ReadFile(f, buf, sizeof(buf), &count, NULL) || count != sizeof(buf)) {
            CloseHandle(f);
            return 0;
        }
        for (i = 0; i < 8192; i++)
            if (buf[i] != block * 8192 + i) {
                CloseHandle(f);
                return 0;
            }
    }
    return CloseHandle(f);
}
static char reportbuf[8192];
static int checkreport(const char *file, const char *field, const char *yes, const char *no) {
    DWORD count = 0;
    HANDLE f = CreateFileA(file, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        event("[DISKTEST] missing report\r\n");
        return 0;
    }
    if (!ReadFile(f, reportbuf, sizeof(reportbuf) - 1, &count, NULL))
        count = 0;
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
#define RESULT(file, query, description)                                                           \
    checkreport("C:\\G9X\\" file ".TXT", query, "[DISKTEST] " description " yes\r\n",              \
                "[DISKTEST] " description " no\r\n")
void WINAPI WinMainCRTStartup(void) {
    MSG m;
    MEMORYSTATUS mem;
    char txt[100];
    PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE);
    int n;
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
    start("C:\\G9X\\G9XDISP.EXE /out:C:\\G9X\\VIDEO.TXT", SW_HIDE);
    start("C:\\G9X\\G9XSTOR.EXE /out:C:\\G9X\\STORAGE.TXT", SW_HIDE);
    start("C:\\G9X\\G9XINPT.EXE /probe /out:C:\\G9X\\INPUT.TXT", SW_HIDE);
    Sleep(4000);
    event(exercise() ? "[VERIFY] 8 MiB write and read pass\r\n" : "[VERIFY] I/O failure\r\n");

    Sleep(5000);
    RESULT("VIDEO", "RESULT=PASS", "display");
    RESULT("INPUT", "RESULT=PASS", "input");
    RESULT("STORAGE", "PNP_IDE_CHANNELS_STARTED=2", "two channels");
    RESULT("STORAGE", "PNP_ESDI_STARTED=1", "one ESDI");
    RESULT("STORAGE", "PNP_ESDI_DMA_ENABLED=1", "DMA");
    RESULT("STORAGE", "REASON=NO_ESDI_DISK", "fallback");
    RESULT("STORAGE", "RESULT=PASS", "storage");
    for (int i = 0; i < 50 && GetFileAttributesA("C:\\G9X\\APMWIN.TXT") == INVALID_FILE_ATTRIBUTES;
         i++)
        Sleep(500);
    Sleep(1000);
    RESULT("APMWIN", "result: PASS", "battery");
    event("[DISKTEST] done\r\n");
    ExitProcess(0);
}
