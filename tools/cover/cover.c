// Coverage of the original program: which of a list of functions it runs.
// Takes VERSION.dll's place beside the program (like hook/main.cpp), forwards every VERSION.dll export to the real
// one, and on load plants a breakpoint (one 0xCC byte) at every address listed in ob-cover.txt (hexadecimal, one per
// line, in the program's working folder). The first time the program reaches one, the exception handler puts the
// original byte back, notes the hit and resumes at the same address: each function costs one exception, once.
// Every second in which something new was reached, the hits so far go to ob-cover-hits.txt (address, order of first
// reach); the file not changing means the program is running nothing new.
// Only confirmed entry points belong in the list (a called address or a class table slot): a byte planted in data that
// the program reads would change what it reads.
// Build: tools/cover/build.sh (32-bit MinGW; no C runtime).
#include <windows.h>

#define MAX_ADDR 40000
static unsigned long g_addr[MAX_ADDR];      // sorted
static unsigned char g_orig[MAX_ADDR];
static volatile long g_hit[MAX_ADDR];       // 0 = not reached, else the order of first reach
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

static LONG CALLBACK on_exception(EXCEPTION_POINTERS* info)
{
    if (info->ExceptionRecord->ExceptionCode != EXCEPTION_BREAKPOINT) return EXCEPTION_CONTINUE_SEARCH;
    unsigned long at = (unsigned long)info->ExceptionRecord->ExceptionAddress;
    int i = find(at);
    if (i < 0) return EXCEPTION_CONTINUE_SEARCH;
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
        unsigned j = i;
        while (j > 0 && g_addr[j - 1] > v) { g_addr[j] = g_addr[j - 1]; --j; }
        g_addr[j] = v;
    }
}

static void load_list(void)
{
    HANDLE f = CreateFileA("ob-cover.txt", GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD size = GetFileSize(f, 0), got = 0;
    char* text = (char*)VirtualAlloc(0, size + 1, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (text && ReadFile(f, text, size, &got, 0)) {
        unsigned long v = 0;
        int digits = 0;
        for (DWORD i = 0; i <= got; ++i) {
            char c = i < got ? text[i] : '\n';
            int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (d >= 0) { v = v * 16 + (unsigned long)d; ++digits; }
            else { if (digits && g_count < MAX_ADDR) g_addr[g_count++] = v; v = 0; digits = 0; }
        }
    }
    CloseHandle(f);
    sort_addresses();
}

static void plant(void)
{
    for (unsigned i = 0; i < g_count; ++i) {
        unsigned char* p = (unsigned char*)g_addr[i];
        DWORD old;
        if (i > 0 && g_addr[i] == g_addr[i - 1]) continue;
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
    char* text = (char*)VirtualAlloc(0, MAX_ADDR * 20 + 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!text) return 0;
    long written_order = -1;
    for (;;) {
        Sleep(1000);
        if (g_order == written_order) continue;     // nothing new: the file stays as it is (a quiet file = a settled stage)
        written_order = g_order;
        char* out = text;
        for (unsigned i = 0; i < g_count; ++i) {
            if (!g_hit[i]) continue;
            out = put_hex(out, g_addr[i], 8);
            *out++ = ' ';
            out = put_hex(out, (unsigned long)g_hit[i], 5);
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
