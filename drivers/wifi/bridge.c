/* Win95 user-mode client of the optional AuroraCsm G9WB transport. */
#include <windows.h>
#include "bridge.h"

#define BASE 0x5040
#define MAGIC 0x42573947u
#define HEAD 6432u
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
    unsigned char *d=(unsigned char *)p;
    /* A Win95 page-in during REP INS can consume a FIFO word before
       completing the store. Keep the port read and memory write separate. */
    while(n>=4u) {
        DWORD word=get32(BASE+12);
        d[0]=(BYTE)word; d[1]=(BYTE)(word>>8); d[2]=(BYTE)(word>>16); d[3]=(BYTE)(word>>24);
        d+=4;
        n-=4;
    }
}
int bridge_open(void) {
    if (IsBadReadPtr((const void *)0x000FD070u,4) ||
        *(const volatile DWORD *)0x000FD070u != MAGIC) return 0;
    pending=0;
    return get32(BASE)==MAGIC;
}
int bridge_send(int op, int x, int y, const char *text) {
    unsigned i=0;
    if (pending || op<4 || op>7) return 0;
    if (text && lstrlenA(text)>63) return 0;
    put32(BASE, MAGIC);
    expected=get32(BASE+4);
    if(!expected || expected==0xffffffffu)return 0;
    put32(BASE+4, (DWORD)op); put32(BASE+4,(DWORD)x); put32(BASE+4,(DWORD)y);
    if (text) while (text[i]) {
        DWORD d=0; unsigned j;
        for(j=0;j<4 && text[i];++j) d|=(DWORD)(unsigned char)text[i++]<<(j*8u);
        put32(BASE+4,d);
    }
    started=GetTickCount();
    put32(BASE+8,1);
    pending=1; return 1;
}
int bridge_poll(char *generation,char *status,char *networks) {
    DWORD total,meta[8];
    if (!pending) return 0;
    total=get32(BASE+8);
    if (!total && GetTickCount()-started<35000u) return 0;
    pending=0;
    if(total!=HEAD) return -1;
    readBytes(meta,32u);
    if(meta[0]!=MAGIC || meta[1]!=expected || meta[2]<2u || meta[2]>3u) return -1;
    readBytes(generation,2048); readBytes(status,256); readBytes(networks,4096);
    generation[2047]=0;status[255]=0;networks[4095]=0;
    return (int)meta[2];
}
void bridge_close(void) { pending=0; }
