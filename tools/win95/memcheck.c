/* Win95 COW boot diagnostic. Uses COM1 and replaces the shell for this boot. */
#include <windows.h>

#define BLOCKS 52u
#define BLOCK_BYTES (8u * 1024u * 1024u)
#define PAGE_BYTES 4096u
static volatile DWORD *blocks[BLOCKS];

static DWORD report(const char *step, DWORD count)
{
    MEMORYSTATUS s;
    char line[192], *p;
    s.dwLength = sizeof(s);
    GlobalMemoryStatus(&s);
    wsprintfA(line, "[G9RAM] %s blocks=%lu total_kib=%lu free_kib=%lu\r\n",
              step, count, s.dwTotalPhys / 1024, s.dwAvailPhys / 1024);
    for (p = line; *p; p++)
        __asm__ __volatile__("outb %%al,%%dx" : : "a"(*p), "d"((WORD)0x3f8));
    return s.dwTotalPhys;
}

void WINAPI WinMainCRTStartup(void)
{
    DWORD b, i, n = 0, rc = 1;
    const DWORD words = BLOCK_BYTES / sizeof(DWORD);
    const DWORD stride = PAGE_BYTES / sizeof(DWORD);
    if (report("start", 0) < BLOCKS * BLOCK_BYTES)
        ExitProcess(1);
    while (n < BLOCKS) {
        volatile DWORD *p = VirtualAlloc(NULL, BLOCK_BYTES, MEM_COMMIT | MEM_RESERVE,
                                         PAGE_READWRITE);
        if (!p) {
            report("allocation-failed", n);
            goto done;
        }
        blocks[n] = p;
        for (i = 0; i < words; i += stride) {
            DWORD tag = (n * words + i) ^ 0xa5936ce7UL;
            p[i] = tag;
            p[i + stride - 1] = ~tag;
        }
        n++;
    }
    report("touched", n);
    /* Keep the entire working set alive. Detect aliasing between blocks too. */
    for (b = n; b-- > 0;) {
        for (i = words; i != 0;) {
            DWORD tag;
            i -= stride;
            tag = (b * words + i) ^ 0xa5936ce7UL;
            if (blocks[b][i] != tag || blocks[b][i + stride - 1] != ~tag) {
                report("mismatch", b);
                goto done;
            }
        }
    }
    rc = 0;
done:
    while (n) {
        if (!VirtualFree((void *)blocks[--n], 0, MEM_RELEASE))
            rc = 1;
    }
    report(rc ? "FAIL" : "PASS", 0);
    ExitProcess(rc);
}
