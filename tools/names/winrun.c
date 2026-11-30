// tools/names/winrun.c — phase 6h step 6: run a pure Windows (GOG 1.1.641) function natively in a 32-bit process and print
// its answer as exact bits, so the port's unit tests can assert the same answer. The exe is read at run time (never
// committed); its image is mapped at its base address and the function is called directly. Only functions that make no
// OS calls work: tools/names/puremath.py selects them (no calls but pure CRT helpers, memory only through the arguments).
//
//   clang -m32 -static -fno-pic -no-pie -O0 -o winrun tools/names/winrun.c
//   ./winrun "scratch/testbed/game/Apps/SimCity 4.exe" < spec.txt
//
// One call per spec line (blank lines and lines starting with # are skipped):
//   ADDR CONV [FPU] ARG...
//   ADDR   the function's address in hex
//   CONV   cdecl | stdcall | thiscall | fastcall (thiscall: `this` in ECX; fastcall: the first two dword args in ECX/EDX)
//   FPU    optional: fpu24 / fpu53 / fpu64 sets the x87 precision before the call (default fpu53, the MSVC CRT default)
//   ARG    i:N (dword, decimal or 0x..), f:X (float as a dword), d:X (double: two dwords), this:N:HEX / buf:N:HEX (a buffer
//          of N bytes, the hex its first bytes, zero after; passed by address; `this` goes to ECX for thiscall),
//          mem:N:HEX (a buffer that is not an argument, for a set: to point at),
//          set:B:OFF:K (no argument: writes buffer K's address at byte OFF of buffer B; buffers count from 0 in order)
// Output per call: "ADDR eax=XXXXXXXX edx=XXXXXXXX st0=<long double bits as float/double/hex> buf0=HEX buf1=HEX ..."
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

enum { kMaxArgs = 16, kMaxBufs = 8 };

__attribute__((used)) uint32_t g_args[kMaxArgs];
__attribute__((used)) int g_argc;
__attribute__((used)) uint32_t g_func, g_ecx, g_edx, g_eax_out, g_edx_out, g_savedEsp;
__attribute__((used)) long double g_st0;
__attribute__((used)) uint16_t g_cw, g_status;

static void Call(void) {
    // push the dwords right to left, set ECX / EDX, call, keep EAX / EDX / ST0, restore ESP (stdcall pops, cdecl does not)
    __asm__ volatile(
        "movl %%esp, g_savedEsp\n\t"
        "movl g_argc, %%ecx\n\t"
        "1:\n\t"
        "testl %%ecx, %%ecx\n\t"
        "jz 2f\n\t"
        "decl %%ecx\n\t"
        "pushl g_args(,%%ecx,4)\n\t"
        "jmp 1b\n\t"
        "2:\n\t"
        "fldcw g_cw\n\t"
        "movl g_ecx, %%ecx\n\t"
        "movl g_edx, %%edx\n\t"
        "call *g_func\n\t"
        "movl %%eax, g_eax_out\n\t"
        "movl %%edx, g_edx_out\n\t"
        "fnstsw g_status\n\t"
        "movl g_savedEsp, %%esp\n\t"
        :
        :
        : "eax", "ecx", "edx", "ebx", "esi", "edi", "memory", "cc");
    // ST0 when the function returned a float (an empty x87 stack reads as a NaN with the stack-fault flag set)
    if (((g_status >> 11) & 7) != 0) {
        __asm__ volatile("fstpt %0" : "=m"(g_st0));
    } else {
        g_st0 = 0.0L / 0.0L;
    }
    __asm__ volatile("fninit");
}

static int Hex(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "usage: winrun EXE < spec\n"); return 2; }
    FILE* f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 3; }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* file = malloc((size_t)size);
    if (fread(file, 1, (size_t)size, f) != (size_t)size) return 4;
    fclose(f);
    uint32_t pe = *(uint32_t*)(file + 0x3c);
    uint16_t sections = *(uint16_t*)(file + pe + 6), optSize = *(uint16_t*)(file + pe + 20);
    uint32_t base = *(uint32_t*)(file + pe + 24 + 28), imageSize = *(uint32_t*)(file + pe + 24 + 56);
    uint8_t* image = mmap((void*)(uintptr_t)base, imageSize, PROT_READ | PROT_WRITE | PROT_EXEC,
                          MAP_FIXED | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (image != (uint8_t*)(uintptr_t)base) { fprintf(stderr, "cannot map the image at %08x\n", base); return 5; }
    uint8_t* sec = file + pe + 24 + optSize;
    for (int i = 0; i < sections; ++i, sec += 40) {
        uint32_t va = *(uint32_t*)(sec + 12), rawSize = *(uint32_t*)(sec + 16), rawPtr = *(uint32_t*)(sec + 20);
        if (rawSize) memcpy(image + va, file + rawPtr, rawSize);
    }

    char line[65536];
    static uint8_t bufs[kMaxBufs][4096];
    while (fgets(line, sizeof line, stdin)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        char* save = NULL;
        char* tok = strtok_r(line, " \t\r\n", &save);
        if (!tok) continue;
        g_func = (uint32_t)strtoul(tok, NULL, 16);
        const char* conv = strtok_r(NULL, " \t\r\n", &save);
        if (!conv) continue;
        g_cw = 0x027f;   // 53-bit precision, round to nearest, all exceptions masked
        g_argc = 0;
        g_ecx = g_edx = 0;
        int nbufs = 0, bufSize[kMaxBufs];
        uint32_t regArgs[2];
        int nreg = 0;
        const int fastcall = strcmp(conv, "fastcall") == 0, thiscall = strcmp(conv, "thiscall") == 0;
        while ((tok = strtok_r(NULL, " \t\r\n", &save))) {
            uint32_t words[2];
            int nwords = 1;
            if (!strcmp(tok, "fpu24")) { g_cw = 0x007f; continue; }
            if (!strcmp(tok, "fpu53")) { g_cw = 0x027f; continue; }
            if (!strcmp(tok, "fpu64")) { g_cw = 0x037f; continue; }
            if (!strncmp(tok, "set:", 4)) {   // set:B:OFF:K = the address of buffer K at byte OFF of buffer B
                int b = 0, off = 0, k = 0;
                if (sscanf(tok + 4, "%d:%i:%d", &b, &off, &k) != 3 || b >= nbufs || k >= nbufs || off < 0 || off + 4 > bufSize[b]) {
                    fprintf(stderr, "bad set %s (buffers are numbered in the order given, set after both)\n", tok);
                    return 9;
                }
                const uint32_t address = (uint32_t)(uintptr_t)bufs[k];
                memcpy(bufs[b] + off, &address, 4);
                continue;
            }
            if (!strncmp(tok, "i:", 2)) {
                words[0] = (uint32_t)strtoll(tok + 2, NULL, 0);
            } else if (!strncmp(tok, "f:", 2)) {
                float v = strtof(tok + 2, NULL);
                memcpy(words, &v, 4);
            } else if (!strncmp(tok, "d:", 2)) {
                double v = strtod(tok + 2, NULL);
                memcpy(words, &v, 8);
                nwords = 2;
            } else if (!strncmp(tok, "buf:", 4) || !strncmp(tok, "this:", 5) || !strncmp(tok, "mem:", 4)) {
                const int isThis = tok[0] == 't', isMem = tok[0] == 'm';
                char* p = tok + (isThis ? 5 : 4);
                const int n = (int)strtol(p, &p, 10);
                if (nbufs >= kMaxBufs || n <= 0 || n > 4096) { fprintf(stderr, "bad buffer %s\n", tok); return 6; }
                memset(bufs[nbufs], 0, sizeof bufs[nbufs]);
                if (*p == ':') {
                    ++p;
                    for (int k = 0; p[0] && p[1] && k < n; p += 2, ++k) bufs[nbufs][k] = (uint8_t)(Hex(p[0]) * 16 + Hex(p[1]));
                }
                bufSize[nbufs] = n;
                const uint32_t address = (uint32_t)(uintptr_t)bufs[nbufs++];
                if (isThis) { g_ecx = address; continue; }
                if (isMem) continue;   // memory a `set:` points at, not an argument
                words[0] = address;
            } else {
                fprintf(stderr, "bad argument %s\n", tok);
                return 7;
            }
            for (int k = 0; k < nwords; ++k) {
                if (fastcall && nreg < 2 && nwords == 1) { regArgs[nreg++] = words[k]; continue; }
                if (g_argc >= kMaxArgs) { fprintf(stderr, "too many arguments\n"); return 8; }
                g_args[g_argc++] = words[k];
            }
        }
        if (fastcall) {
            if (nreg > 0) g_ecx = regArgs[0];
            if (nreg > 1) g_edx = regArgs[1];
        }
        (void)thiscall;
        Call();
        float st0f = (float)g_st0;
        double st0d = (double)g_st0;
        uint32_t st0fb;
        uint64_t st0db;
        memcpy(&st0fb, &st0f, 4);
        memcpy(&st0db, &st0d, 8);
        printf("%08x sw=%04x eax=%08x edx=%08x st0=%.9g(f %08x, d %016llx)", g_func, g_status, g_eax_out, g_edx_out, st0d, st0fb,
               (unsigned long long)st0db);
        for (int b = 0; b < nbufs; ++b) {
            printf(" buf%d=", b);
            for (int k = 0; k < bufSize[b]; ++k) printf("%02x", bufs[b][k]);
        }
        printf("\n");
        fflush(stdout);
    }
    return 0;
}
