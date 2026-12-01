// Coverage of the original program: which of a list of functions it runs.
// Takes VERSION.dll's place beside the program (like hook/main.cpp), forwards every VERSION.dll export to the real
// one, and on load instruments every address listed in ob-cover.txt (program's working folder; lines "ADDRESS LENGTH",
// hexadecimal address, decimal length):
//   with a length: the first LENGTH bytes (whole instructions, at least 5, no relative branch among them; chosen by
//     tools/names/win_cover.py from the exe's instruction list) move to a stub that marks the function reached, runs
//     them and jumps back; the function starts with a jump to the stub. No exception is ever raised.
//   without one: a breakpoint (0xCC) that the exception handler takes out on the first reach. Under Wine's WoW64 mode a
//     city load with breakpoints planted ended the process silently (s117), so the lists use lengths.
// Every second in which something new was reached, the hits so far go to ob-cover-hits.txt (address, order of first
// reach); the file not changing means the program is running nothing new.
// Call sites: every call into a jump-patched function passes its return address to record(), which keeps up to
// kSites distinct ones per function; a function stops recording after kCalls calls or kSites sites (the stub then goes
// straight to the moved bytes). They go to ob-cover-edges.txt ("ADDRESS SITE SITE ..."), virtual calls included.
// Only confirmed entry points belong in the list (a called address or a class table slot): a byte planted in data that
// the program reads would change what it reads.
// Build: tools/cover/build.sh (32-bit MinGW; no C runtime).
#include <windows.h>

#define MAX_ADDR 40000
static unsigned long g_addr[MAX_ADDR];      // sorted
static unsigned char g_len[MAX_ADDR];       // bytes moved to the stub (0: a breakpoint)
static volatile unsigned char g_flag[MAX_ADDR];   // set by the stub on the first reach
static volatile unsigned long g_caller[MAX_ADDR];  // the return address on the stack at the first reach (the caller)
static unsigned char g_orig[MAX_ADDR];
static volatile long g_hit[MAX_ADDR];       // 0 = not reached, else the order of first reach
#define kSites 8
#define kCalls 20000
static volatile unsigned char g_seen[MAX_ADDR];            // reached (jump-patched functions)
static volatile unsigned long g_sites[MAX_ADDR][kSites];   // distinct return addresses
static volatile unsigned char g_nsite[MAX_ADDR];
static volatile long g_calls[MAX_ADDR];
static volatile long g_edges_changed;
static unsigned g_count;
static volatile long g_order;
void* g_real[17];

static int find(unsigned long a)
{
    int lo = 0, hi = (int)g_count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (g_addr[mid] == a) return mid;
        if (g_addr[mid] < a) lo = mid + 1; else hi = mid - 1;
    }
    return -1;
}

static volatile long g_logged;
static char* put_hex(char* out, unsigned long v, int width);

// Every exception that is not one of our own first reaches is noted in ob-cover-exceptions.txt (code, address, the
// byte there, thread), at most 200: a planted byte that the program copies or reads shows up here.
static void note_exception(EXCEPTION_RECORD* r)
{
    if (InterlockedIncrement(&g_logged) > 200) return;
    char line[256], *out = line;
    out = put_hex(out, r->ExceptionCode, 8); *out++ = ' ';
    out = put_hex(out, (unsigned long)r->ExceptionAddress, 8); *out++ = ' ';
    unsigned char b = 0;
    if (!IsBadReadPtr(r->ExceptionAddress, 1)) b = *(unsigned char*)r->ExceptionAddress;
    out = put_hex(out, b, 2); *out++ = ' ';
    out = put_hex(out, GetCurrentThreadId(), 4);
    // an MSVC C++ throw: ThrowInfo (parameter 2) -> catchable type array -> first type -> its decorated name; and the
    // return address of the code that threw (the first stack word above RaiseException's frame is not reliable, so the
    // thrower is found through the frame pointer chain: two frames up)
    if (r->ExceptionCode == 0xe06d7363 && r->NumberParameters >= 3) {
        unsigned long* ti = (unsigned long*)r->ExceptionInformation[2];
        if (ti && !IsBadReadPtr(ti, 16)) {
            unsigned long* cta = (unsigned long*)ti[3];
            if (cta && !IsBadReadPtr(cta, 8)) {
                unsigned long* ct = (unsigned long*)cta[1];
                if (ct && !IsBadReadPtr(ct, 8)) {
                    const char* name = (const char*)(ct[1] + 8);
                    if (!IsBadReadPtr(name, 1)) {
                        *out++ = ' ';
                        for (int k = 0; k < 40 && name[k]; ++k) *out++ = name[k];
                    }
                }
            }
        }
    }
    *out++ = '\r'; *out++ = '\n';
    {
        unsigned long* sp = (unsigned long*)&r;
        int n = 0;
        for (int k = 0; k < 2048 && n < 6; ++k) {
            if (IsBadReadPtr(sp + k, 4)) break;
            unsigned long v = sp[k];
            if (v >= 0x407000 && v < 0xa80000) { *(out - 2) = ' '; out = put_hex(out - 1, v, 8); *out++ = '\r'; *out++ = '\n'; ++n; }
        }
    }
    HANDLE f = CreateFileA("ob-cover-exceptions.txt", FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (f != INVALID_HANDLE_VALUE) {
        DWORD written;
        WriteFile(f, line, (DWORD)(out - line), &written, 0);
        CloseHandle(f);
    }
}

static LONG CALLBACK on_exception(EXCEPTION_POINTERS* info)
{
    unsigned long at = (unsigned long)info->ExceptionRecord->ExceptionAddress;
    int i = info->ExceptionRecord->ExceptionCode == EXCEPTION_BREAKPOINT ? find(at) : -1;
    if (i < 0) {
        note_exception(info->ExceptionRecord);
        return EXCEPTION_CONTINUE_SEARCH;
    }
    DWORD old;
    if (InterlockedCompareExchange(&g_hit[i], InterlockedIncrement(&g_order), 0) == 0) {
        if (VirtualProtect((void*)at, 1, PAGE_EXECUTE_READWRITE, &old)) {
            *(unsigned char*)at = g_orig[i];
            VirtualProtect((void*)at, 1, old, &old);
            FlushInstructionCache(GetCurrentProcess(), (void*)at, 1);
        }
    }
    info->ContextRecord->Eip = at;          // run the restored instruction
    return EXCEPTION_CONTINUE_EXECUTION;
}

static void sort_addresses(void)
{
    // insertion into a mostly sorted list is fast enough for a one-time load
    for (unsigned i = 1; i < g_count; ++i) {
        unsigned long v = g_addr[i];
        unsigned char l = g_len[i];
        unsigned j = i;
        while (j > 0 && g_addr[j - 1] > v) { g_addr[j] = g_addr[j - 1]; g_len[j] = g_len[j - 1]; --j; }
        g_addr[j] = v;
        g_len[j] = l;
    }
}

static void load_list(void)
{
    HANDLE f = CreateFileA("ob-cover.txt", GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD size = GetFileSize(f, 0), got = 0;
    char* text = (char*)VirtualAlloc(0, size + 1, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (text && ReadFile(f, text, size, &got, 0)) {
        unsigned long v = 0, len = 0;
        int digits = 0, field = 0;
        for (DWORD i = 0; i <= got; ++i) {
            char c = i < got ? text[i] : '\n';
            if (c == '\r') continue;
            if (c == '\n') {
                if (digits && g_count < MAX_ADDR) {
                    if (field == 0) { g_addr[g_count] = v; g_len[g_count++] = 0; }
                    else { g_len[g_count++] = (unsigned char)(len >= 5 && len < 32 ? len : 0); }
                }
                v = len = 0; digits = 0; field = 0;
                continue;
            }
            if (c == ' ' || c == '\t') {
                if (field == 0 && digits) { g_addr[g_count] = v; field = 1; }
                continue;
            }
            if (field == 0) {
                int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                if (d >= 0) { v = v * 16 + (unsigned long)d; ++digits; }
            } else if (c >= '0' && c <= '9') {
                len = len * 10 + (unsigned long)(c - '0');
            }
        }
    }
    CloseHandle(f);
    sort_addresses();
}

static unsigned char* g_stubs;

// called by the stubs (cdecl; the stub saves EAX, ECX and EDX around it)
__attribute__((used)) static void __cdecl record(unsigned i, unsigned long ret)
{
    if (!g_caller[i]) g_caller[i] = ret;
    g_seen[i] = 1;
    unsigned n = g_nsite[i];
    for (unsigned k = 0; k < n; ++k)
        if (g_sites[i][k] == ret) goto counted;
    if (n < kSites) {
        g_sites[i][n] = ret;
        g_nsite[i] = (unsigned char)(n + 1);
        g_edges_changed = 1;
    }
counted:
    if (++g_calls[i] >= kCalls || g_nsite[i] >= kSites) g_flag[i] = 1;   // enough: the stub skips record() from now on
}

static void plant(void)
{
    // a stub per jump-patched function (96 bytes each):
    //   cmp byte [flag], 0 / jne moved / push eax, ecx, edx / record(i, return address) / pop edx, ecx, eax
    //   moved: the moved bytes / jmp back
    // The flags register is free at a function's entry (no calling convention passes anything in it).
    g_stubs = (unsigned char*)VirtualAlloc(0, g_count * 96, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    for (unsigned i = 0; i < g_count; ++i) {
        unsigned char* p = (unsigned char*)g_addr[i];
        DWORD old;
        if (i > 0 && g_addr[i] == g_addr[i - 1]) continue;
        unsigned n = g_len[i];
        if (n && g_stubs) {
            unsigned char* st = g_stubs + i * 96;
            unsigned char* q = st;
            *q++ = 0x80; *q++ = 0x3D; *(unsigned long*)q = (unsigned long)&g_flag[i]; q += 4; *q++ = 0x00;   // cmp byte [flag], 0
            *q++ = 0x75; *q++ = 26;                                                                         // jne +26 (to the moved bytes)
            *q++ = 0x50; *q++ = 0x51; *q++ = 0x52;                                                          // push eax / ecx / edx
            *q++ = 0x8B; *q++ = 0x44; *q++ = 0x24; *q++ = 0x0C;                                             // mov eax, [esp + 12] (return address)
            *q++ = 0x50;                                                                                    // push eax
            *q++ = 0x68; *(unsigned long*)q = (unsigned long)i; q += 4;                                     // push i
            *q++ = 0xB8; *(unsigned long*)q = (unsigned long)&record; q += 4;                               // mov eax, record
            *q++ = 0xFF; *q++ = 0xD0;                                                                       // call eax
            *q++ = 0x83; *q++ = 0xC4; *q++ = 0x08;                                                          // add esp, 8
            *q++ = 0x5A; *q++ = 0x59; *q++ = 0x58;                                                          // pop edx / ecx / eax
            for (unsigned k = 0; k < n; ++k) *q++ = p[k];
            *q++ = 0xE9;
            *(long*)q = (long)((p + n) - (q + 4));   // jmp back: relative to the end of this instruction
            q += 4;
            if (!VirtualProtect(p, n, PAGE_EXECUTE_READWRITE, &old)) continue;
            p[0] = 0xE9;
            *(long*)(p + 1) = (long)(st - (p + 5));
            for (unsigned k = 5; k < n; ++k) p[k] = 0xCC;   // never run: no jump lands inside the moved bytes
            VirtualProtect(p, n, old, &old);
            continue;
        }
        if (!VirtualProtect(p, 1, PAGE_EXECUTE_READWRITE, &old)) continue;
        g_orig[i] = *p;
        *p = 0xCC;
        VirtualProtect(p, 1, old, &old);
    }
    FlushInstructionCache(GetCurrentProcess(), 0, 0);
}

static char* put_hex(char* out, unsigned long v, int width)
{
    for (int s = (width - 1) * 4; s >= 0; s -= 4) *out++ = "0123456789abcdef"[(v >> s) & 15];
    return out;
}

static DWORD WINAPI report(LPVOID unused)
{
    (void)unused;
    char* text = (char*)VirtualAlloc(0, MAX_ADDR * (10 + 9 * kSites) + 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!text) return 0;
    long written = -1;
    for (;;) {
        Sleep(1000);
        long reached = 0;
        for (unsigned i = 0; i < g_count; ++i) {
            if (g_seen[i] && !g_hit[i]) g_hit[i] = InterlockedIncrement(&g_order);   // the order the report first saw it
            if (g_hit[i]) ++reached;
        }
        if (InterlockedExchange(&g_edges_changed, 0)) {
            char* out = text;
            for (unsigned i = 0; i < g_count; ++i) {
                unsigned n = g_nsite[i];
                if (!n) continue;
                out = put_hex(out, g_addr[i], 8);
                for (unsigned k = 0; k < n && k < kSites; ++k) { *out++ = ' '; out = put_hex(out, g_sites[i][k], 8); }
                *out++ = '\r';
                *out++ = '\n';
            }
            HANDLE f = CreateFileA("ob-cover-edges.txt", GENERIC_WRITE, FILE_SHARE_READ, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
            if (f != INVALID_HANDLE_VALUE) {
                DWORD w;
                WriteFile(f, text, (DWORD)(out - text), &w, 0);
                CloseHandle(f);
            }
        }
        if (reached == written) continue;     // nothing new: the file stays as it is (a quiet file = a settled stage)
        written = reached;
        char* out = text;
        for (unsigned i = 0; i < g_count; ++i) {
            if (!g_hit[i]) continue;
            out = put_hex(out, g_addr[i], 8);
            *out++ = ' ';
            out = put_hex(out, (unsigned long)g_hit[i], 5);
            *out++ = ' ';
            out = put_hex(out, g_caller[i], 8);
            *out++ = '\r';
            *out++ = '\n';
        }
        HANDLE f = CreateFileA("ob-cover-hits.txt", GENERIC_WRITE, FILE_SHARE_READ, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
        if (f != INVALID_HANDLE_VALUE) {
            DWORD written;
            WriteFile(f, text, (DWORD)(out - text), &written, 0);
            CloseHandle(f);
        }
    }
}

static const char* const kExports[17] = {
    "GetFileVersionInfoA", "GetFileVersionInfoByHandle", "GetFileVersionInfoExA", "GetFileVersionInfoExW",
    "GetFileVersionInfoSizeA", "GetFileVersionInfoSizeExA", "GetFileVersionInfoSizeExW", "GetFileVersionInfoSizeW",
    "GetFileVersionInfoW", "VerFindFileA", "VerFindFileW", "VerInstallFileA", "VerInstallFileW", "VerLanguageNameA",
    "VerLanguageNameW", "VerQueryValueA", "VerQueryValueW" };

static void load_real_version(void)
{
    char path[260];
    UINT n = GetSystemDirectoryA(path, 260 - 16);
    lstrcpyA(path + n, "\\version.dll");
    HMODULE real = LoadLibraryA(path);
    if (!real) return;
    for (int i = 0; i < 17; ++i) g_real[i] = (void*)GetProcAddress(real, kExports[i]);
}

// Each export is a bare jump to the real function: arguments and calling convention pass through untouched.
#define FORWARD(index, name) \
    __attribute__((naked)) void Forward_##name(void) { __asm__("jmp *(_g_real + 4 * " #index ")"); }

FORWARD(0, GetFileVersionInfoA) FORWARD(1, GetFileVersionInfoByHandle) FORWARD(2, GetFileVersionInfoExA)
FORWARD(3, GetFileVersionInfoExW) FORWARD(4, GetFileVersionInfoSizeA) FORWARD(5, GetFileVersionInfoSizeExA)
FORWARD(6, GetFileVersionInfoSizeExW) FORWARD(7, GetFileVersionInfoSizeW) FORWARD(8, GetFileVersionInfoW)
FORWARD(9, VerFindFileA) FORWARD(10, VerFindFileW) FORWARD(11, VerInstallFileA) FORWARD(12, VerInstallFileW)
FORWARD(13, VerLanguageNameA) FORWARD(14, VerLanguageNameW) FORWARD(15, VerQueryValueA) FORWARD(16, VerQueryValueW)

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID reserved)
{
    (void)self; (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        load_real_version();
        load_list();
        if (g_count) {
            AddVectoredExceptionHandler(1, on_exception);
            plant();
            DWORD id;
            CreateThread(0, 0, report, 0, 0, &id);
        }
    }
    return TRUE;
}
