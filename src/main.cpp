// NightreignCoreSpread: me3 native DLL for ELDEN RING NIGHTREIGN.
// The engine confines its "EWP_*" worker threads to logical CPUs 0-3 (console core layout). With SMT these are
// only 2 physical cores. This DLL finds those threads by name and widens their affinity.
// No hooks and no game memory access: only documented thread APIs, so it does not depend on the game version.
#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <vector>
#include <algorithm>

typedef LONG (NTAPI *NtGetNextThread_t)(HANDLE, HANDLE, ACCESS_MASK, ULONG, ULONG, PHANDLE);
typedef LONG (NTAPI *NtQueryInformationThread_t)(HANDLE, int, PVOID, ULONG, PULONG);
typedef HRESULT (WINAPI *GetThreadDescription_t)(HANDLE, PWSTR *);
struct ThreadBasicInfo { LONG ExitStatus; PVOID Teb; HANDLE Pid, Tid; ULONG_PTR Affinity; LONG Priority, BasePriority; };

enum Mode { MODE_VANILLA = 0, MODE_SPREAD = 1, MODE_ALL = 2 };
struct Worker { HANDLE h; DWORD tid; char name[64]; DWORD_PTR original, applied; LONG prio; ULONGLONG lastCpu; bool failed; };

static HMODULE g_self;
static char g_dir[MAX_PATH];
static NtGetNextThread_t pNextThread;
static NtQueryInformationThread_t pQueryThread;
static GetThreadDescription_t pGetDesc;
static std::vector<DWORD_PTR> g_cores;      // logical-CPU mask of each physical core, fastest class first
static std::vector<Worker> g_workers;
static volatile LONG g_mode = MODE_ALL;  // wanted mode (hotkey / test export)
static LONG g_iniMode = MODE_ALL;
static int g_key = VK_F10, g_ctrl = 1, g_logLoad = 0;
static FILE *g_log;

static void Log(const char *f, ...) {
    if (!g_log) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(g_log, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a; va_start(a, f); vfprintf(g_log, f, a); va_end(a);
    fputc('\n', g_log); fflush(g_log);
}
static int Bits(DWORD_PTR m) { int n = 0; for (; m; m &= m - 1) n++; return n; }
static const char *ModeName(LONG m) { return m == MODE_VANILLA ? "vanilla" : m == MODE_ALL ? "all cores" : "spread"; }

static void ReadTopology() {
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, NULL, &len);
    std::vector<BYTE> buf(len);
    if (!len || !GetLogicalProcessorInformationEx(RelationProcessorCore, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buf.data(), &len)) return;
    struct Core { BYTE cls; DWORD_PTR mask; };
    std::vector<Core> c;
    for (DWORD o = 0; o < len;) {
        auto *p = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)(buf.data() + o);
        if (p->Processor.GroupMask[0].Group == 0) c.push_back({p->Processor.EfficiencyClass, p->Processor.GroupMask[0].Mask});
        o += p->Size;
    }
    std::stable_sort(c.begin(), c.end(), [](const Core &a, const Core &b) {
        if (a.cls != b.cls) return a.cls > b.cls;
        return (a.mask & (0 - a.mask)) < (b.mask & (0 - b.mask)); });
    for (auto &x : c) g_cores.push_back(x.mask);
}

// What a worker with the game's mask `m` should get in mode `mode`.
static DWORD_PTR Target(DWORD_PTR m, DWORD_PTR process, LONG mode) {
    if (mode == MODE_VANILLA || !m || m == process || Bits(m) > 4) return m;   // not confined: leave alone
    if (mode == MODE_ALL || Bits(m) > 1 || g_cores.empty()) return process;    // a group of CPUs: any core
    DWORD n = 0; _BitScanForward64(&n, m);                                     // pinned to CPU n: physical core n
    DWORD_PTR t = g_cores[n % g_cores.size()] & process;
    return t ? t : process;
}

static bool Query(HANDLE h, ThreadBasicInfo &i) { return pQueryThread(h, 0, &i, sizeof(i), NULL) >= 0; }

static void Apply(Worker &w, DWORD_PTR process, LONG mode) {
    ThreadBasicInfo i;
    if (!Query(w.h, i)) return;
    if (i.Affinity != w.applied) {            // changed by the game or a tool since our last write: the new baseline
        if (w.applied != w.original) Log("%s: mask changed from outside to 0x%llx", w.name, (unsigned long long)i.Affinity);
        w.original = w.applied = i.Affinity; w.failed = false;
    }
    DWORD_PTR t = Target(w.original, process, mode);
    if (t == w.applied || w.failed) return;
    if (SetThreadAffinityMask(w.h, t)) {
        Log("%-24s tid %5lu prio %2ld: 0x%llx -> 0x%llx", w.name, w.tid, w.prio, (unsigned long long)w.applied, (unsigned long long)t);
        w.applied = t;
    } else { w.failed = true; Log("%s: SetThreadAffinityMask(0x%llx) failed, error %lu", w.name, (unsigned long long)t, GetLastError()); }
}

static void Sweep(LONG mode) {
    DWORD_PTR process = 0, system = 0;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &process, &system) || !process) return;
    for (size_t k = 0; k < g_workers.size();) {
        if (WaitForSingleObject(g_workers[k].h, 0) == WAIT_OBJECT_0) { CloseHandle(g_workers[k].h); g_workers.erase(g_workers.begin() + k); }
        else k++;
    }
    HANDLE cur = NULL, next = NULL;
    while (pNextThread(GetCurrentProcess(), cur, THREAD_QUERY_INFORMATION | THREAD_SET_INFORMATION | SYNCHRONIZE, 0, 0, &next) >= 0) {
        if (cur) CloseHandle(cur);
        cur = next; next = NULL;
        DWORD tid = GetThreadId(cur);
        bool known = false;
        for (auto &w : g_workers) if (w.tid == tid) { known = true; break; }
        PWSTR d = NULL;
        if (known || FAILED(pGetDesc(cur, &d)) || !d) continue;
        ThreadBasicInfo i;
        if (!wcsncmp(d, L"EWP_", 4) && Query(cur, i)) {
            Worker w = {};
            if (DuplicateHandle(GetCurrentProcess(), cur, GetCurrentProcess(), &w.h, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
                w.tid = tid; w.original = w.applied = i.Affinity; w.prio = GetThreadPriority(cur);
                WideCharToMultiByte(CP_UTF8, 0, d, -1, w.name, sizeof(w.name) - 1, NULL, NULL);
                g_workers.push_back(w);
                Log("found %-24s tid %5lu prio %2ld mask 0x%llx", w.name, tid, w.prio, (unsigned long long)i.Affinity);
            }
        }
        LocalFree(d);
    }
    if (cur) CloseHandle(cur);
    for (auto &w : g_workers) Apply(w, process, mode);
}

// Optional: CPU use of the workers the game confines, in % of one logical CPU.
static void LogLoad(double seconds, LONG mode) {
    double sum = 0, top = 0; const char *who = "-"; bool base = false;
    for (auto &w : g_workers) {
        FILETIME a, b, k, u;
        if (!GetThreadTimes(w.h, &a, &b, &k, &u)) continue;
        ULONGLONG c = (((ULONGLONG)k.dwHighDateTime << 32) | k.dwLowDateTime) + (((ULONGLONG)u.dwHighDateTime << 32) | u.dwLowDateTime);
        base |= w.lastCpu != 0;
        double p = w.lastCpu ? (c - w.lastCpu) / 1e5 / seconds : 0;
        w.lastCpu = c;
        if (Bits(w.original) > 4) continue;
        sum += p; if (p > top) { top = p; who = w.name; }
    }
    if (base) Log("load [%s]: confined workers %.0f%% of one CPU in total, busiest %s %.0f%%", ModeName(mode), sum, who, top);
}

static bool GameInFront() { DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid); return pid == GetCurrentProcessId(); }

static DWORD WINAPI Main(LPVOID) {
    char ini[MAX_PATH], path[MAX_PATH];
    snprintf(ini, sizeof(ini), "%s\\NightreignCoreSpread.ini", g_dir);
    snprintf(path, sizeof(path), "%s\\NightreignCoreSpread.log", g_dir);
    if (GetPrivateProfileIntA("General", "Log", 1, ini)) {            // keep the logs of the last 5 starts
        for (int i = 4; i >= 0; i--) {
            char from[MAX_PATH + 8], to[MAX_PATH + 8];
            snprintf(from, sizeof(from), i ? "%s.%d" : "%s", path, i); snprintf(to, sizeof(to), "%s.%d", path, i + 1);
            MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING);
        }
        g_log = _fsopen(path, "w", _SH_DENYWR);
    }
    g_iniMode = GetPrivateProfileIntA("General", "Mode", MODE_ALL, ini);
    if (g_iniMode < 0 || g_iniMode > 2) g_iniMode = MODE_ALL;
    g_key = GetPrivateProfileIntA("General", "ToggleKey", VK_F10, ini);
    g_ctrl = GetPrivateProfileIntA("General", "ToggleNeedsCtrl", 1, ini);
    g_logLoad = GetPrivateProfileIntA("General", "LogLoad", 0, ini);
    InterlockedExchange(&g_mode, g_iniMode);
    HMODULE nt = GetModuleHandleA("ntdll.dll"), kb = GetModuleHandleA("kernelbase.dll");
    pNextThread = (NtGetNextThread_t)GetProcAddress(nt, "NtGetNextThread");
    pQueryThread = (NtQueryInformationThread_t)GetProcAddress(nt, "NtQueryInformationThread");
    pGetDesc = (GetThreadDescription_t)GetProcAddress(kb, "GetThreadDescription");
    if (!pNextThread || !pQueryThread || !pGetDesc) { Log("required Windows functions missing, doing nothing"); return 0; }
    if (GetActiveProcessorGroupCount() > 1) { Log("more than 64 logical CPUs, doing nothing"); return 0; }
    ReadTopology();
    Log("NightreignCoreSpread 0.1.1, pid %lu, %zu physical cores, mode: %s", GetCurrentProcessId(), g_cores.size(), ModeName(g_iniMode));
    if (g_iniMode == MODE_VANILLA && !g_key && !g_logLoad) return 0;
    LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f);
    double costMax = 0; LONG last = g_mode; bool down = false;
    ULONGLONG start = GetTickCount64(), nextSweep = 0, nextLoad = start + 10000, lastLoad = start, nextCost = start + 60000;
    for (;;) {
        ULONGLONG now = GetTickCount64();
        bool key = g_key && (GetAsyncKeyState(g_key) & 0x8000) && (!g_ctrl || (GetAsyncKeyState(VK_CONTROL) & 0x8000));
        if (key && !down && GameInFront()) {
            LONG on = g_iniMode ? g_iniMode : MODE_ALL;
            InterlockedExchange(&g_mode, g_mode == MODE_VANILLA ? on : MODE_VANILLA);
            Beep(g_mode ? 1200 : 500, 120);
        }
        down = key;
        LONG mode = g_mode;
        if (mode != last) { Log("mode: %s", ModeName(mode)); last = mode; nextSweep = 0; }
        if (now >= nextSweep) {
            QueryPerformanceCounter(&a); Sweep(mode); QueryPerformanceCounter(&b);
            costMax = std::max(costMax, (b.QuadPart - a.QuadPart) * 1000.0 / f.QuadPart);
            nextSweep = now + (now - start < 180000 ? 500 : 5000);
        }
        if (g_logLoad && now >= nextLoad) { LogLoad((now - lastLoad) / 1000.0, mode); lastLoad = now; nextLoad = now + 10000; }
        if (nextCost && now >= nextCost) { Log("slowest check so far %.2f ms (own thread, not the game's)", costMax); nextCost = 0; }
        Sleep(50);
    }
}

extern "C" __declspec(dllexport) void CoreSpread_SetMode(int m) { InterlockedExchange(&g_mode, m); }   // used by the test host

BOOL WINAPI DllMain(HMODULE self, DWORD reason, LPVOID) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    g_self = self; DisableThreadLibraryCalls(self);
    char exe[MAX_PATH]; GetModuleFileNameA(NULL, exe, MAX_PATH);
    const char *n = strrchr(exe, '\\');
    if (_stricmp(n ? n + 1 : exe, "nightreign.exe")) return TRUE;          // only inside the game
    char m[64]; snprintf(m, sizeof(m), "NightreignCoreSpread_%lu", GetCurrentProcessId());
    CreateMutexA(NULL, FALSE, m);
    if (GetLastError() == ERROR_ALREADY_EXISTS) return TRUE;               // listed twice in the profile
    GetModuleFileNameA(self, g_dir, MAX_PATH);
    if (char *s = strrchr(g_dir, '\\')) *s = 0;
    if (HANDLE t = CreateThread(NULL, 0, Main, NULL, 0, NULL)) CloseHandle(t);
    return TRUE;
}
