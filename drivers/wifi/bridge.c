/* Win95 user-mode client of the optional AuroraCsm G9WB transport. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "bridge.h"

#define BASE  0x5040u
#define MAGIC 0x42573947u
#define HEAD  6432u
#define POLL_TIMEOUT_MS 35000u

static DWORD started;
static int pending;
static DWORD expected;

static DWORD get32(WORD port) {
    DWORD v;
    __asm__ __volatile__("inl %%dx,%%eax" : "=a"(v) : "d"(port) : "memory");
    return v;
}

static void put32(WORD port, DWORD v) {
    __asm__ __volatile__("outl %%eax,%%dx" : : "a"(v), "d"(port) : "memory");
}

static void readBytes(void *p, DWORD n) {
    unsigned char *d = (unsigned char *)p;
    /* A Win95 page-in during REP INS can consume a FIFO word before
       completing the store. Keep the port read and memory write separate. */
    while (n >= 4u) {
        DWORD word = get32((WORD)(BASE + 12u));
        d[0] = (BYTE)word;
        d[1] = (BYTE)(word >> 8);
        d[2] = (BYTE)(word >> 16);
        d[3] = (BYTE)(word >> 24);
        d += 4;
        n -= 4;
    }
}

int bridge_open(void) {
    if (IsBadReadPtr((const void *)0x000FD070u, 4) ||
        *(const volatile DWORD *)0x000FD070u != MAGIC) {
        return 0;
    }
    pending = 0;
    return get32((WORD)BASE) == MAGIC;
}

int bridge_send(int op, int x, int y, const char *text) {
    unsigned i = 0;
    volatile DWORD d = 0;
    if (pending || op < 4 || op > 7) return 0;
    if (text && lstrlenA(text) > 63) return 0;
    put32((WORD)BASE, MAGIC);
    expected = get32((WORD)(BASE + 4u));
    if (!expected || expected == 0xffffffffu) return 0;
    put32((WORD)(BASE + 4u), (DWORD)op);
    put32((WORD)(BASE + 4u), (DWORD)x);
    put32((WORD)(BASE + 4u), (DWORD)y);
    if (text) {
        while (text[i]) {
            DWORD word = 0;
            unsigned j;
            for (j = 0; j < 4u && text[i]; ++j) {
                word |= (DWORD)(unsigned char)text[i++] << (j * 8u);
            }
            d = word;
            put32((WORD)(BASE + 4u), d);
            d = 0;
            word = 0;
        }
    }
    started = GetTickCount();
    put32((WORD)(BASE + 8u), 1u);
    pending = 1;
    return 1;
}

int bridge_poll(char *generation, char *status, char *networks) {
    DWORD total;
    DWORD meta[8];
    if (!pending) return BRIDGE_POLL_PENDING;
    total = get32((WORD)(BASE + 8u));
    if (!total) {
        if ((DWORD)(GetTickCount() - started) < POLL_TIMEOUT_MS) {
            return BRIDGE_POLL_PENDING;
        }
        pending = 0;
        if (generation) generation[0] = '\0';
        if (status) status[0] = '\0';
        if (networks) networks[0] = '\0';
        return BRIDGE_POLL_ERR_TIMEOUT;
    }
    pending = 0;
    if (total != HEAD) {
        if (generation) generation[0] = '\0';
        if (status) status[0] = '\0';
        if (networks) networks[0] = '\0';
        return BRIDGE_POLL_ERR_IO;
    }
    readBytes(meta, 32u);
    if (meta[0] != MAGIC || meta[1] != expected ||
        (meta[2] != (DWORD)BRIDGE_POLL_LIST && meta[2] != (DWORD)BRIDGE_POLL_STATUS)) {
        if (generation) generation[0] = '\0';
        if (status) status[0] = '\0';
        if (networks) networks[0] = '\0';
        return BRIDGE_POLL_ERR_IO;
    }
    readBytes(generation, 2048u);
    readBytes(status, 256u);
    readBytes(networks, 4096u);
    generation[2047] = '\0';
    status[255] = '\0';
    networks[4095] = '\0';
    return (int)meta[2];
}

void bridge_close(void) {
    pending = 0;
    expected = 0;
}
