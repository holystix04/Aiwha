// port: the hang watchdog behind PortWatchdog.h
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include "PortWatchdog.h"

#if defined(__linux__) && defined(__GLIBC__)
#define PORT_WATCHDOG 1
#include <csignal>
#include <cxxabi.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <pthread.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace {

std::atomic<unsigned> GFrames{0};
std::atomic<int> GLoads{0};

#if PORT_WATCHDOG

pthread_t GGameThread;
long GGameTid = 0;
// the game thread's stack, taken by the game thread itself in the signal handler
constexpr int MaxFrames = 100;
void* GFramesSeen[MaxFrames];
std::atomic<int> GFrameCount{-1};
std::atomic<bool> GAsked{false};
const int StackSignal = SIGUSR2;

void OnStackSignal(int)
{
    if (!GAsked.exchange(false))
        return;
    GFrameCount.store(backtrace(GFramesSeen, MaxFrames));
}

// a debugger stops the game thread at will, so a long frame then is no hang
bool Traced()
{
    FILE* File = fopen("/proc/self/status", "r");
    if (!File)
        return false;
    char Line[256];
    bool bTraced = false;
    while (fgets(Line, sizeof(Line), File))
        if (!strncmp(Line, "TracerPid:", 10))
            bTraced = atoi(Line + 10) != 0;
    fclose(File);
    return bTraced;
}

std::string ReadTaskFile(const char* Name)
{
    char Path[96];
    snprintf(Path, sizeof(Path), "/proc/self/task/%ld/%s", GGameTid, Name);
    FILE* File = fopen(Path, "r");
    if (!File)
        return "?";
    char Text[512] = {};
    const size_t Read = fread(Text, 1, sizeof(Text) - 1, File);
    fclose(File);
    std::string Out(Text, Read);
    while (!Out.empty() && (Out.back() == '\n' || Out.back() == '\0'))
        Out.pop_back();
    return Out.empty() ? "-" : Out;
}

void Report(double Stalled, bool bLoading)
{
    fprintf(stderr, "watchdog: the game thread (%ld) has not finished a frame for %.0f s%s\n", GGameTid, Stalled,
        bLoading ? ", in a map load" : "");
    // its state (R running, S sleeping, D in the kernel), the kernel function it waits in, and its system call
    std::string Stat = ReadTaskFile("stat");
    const size_t Paren = Stat.rfind(')');
    const char State = Paren != std::string::npos && Paren + 2 < Stat.size() ? Stat[Paren + 2] : '?';
    fprintf(stderr, "watchdog: state %c, waiting in %s, system call %s\n", State, ReadTaskFile("wchan").c_str(),
        ReadTaskFile("syscall").c_str());

    GFrameCount.store(-1);
    GAsked.store(true);
    pthread_kill(GGameThread, StackSignal);
    for (int i = 0; i < 300 && GFrameCount.load() < 0; i++)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    const int Count = GFrameCount.load();
    if (Count < 0)
    {
        GAsked.store(false);
        fprintf(stderr, "watchdog: the game thread did not answer in 3 s (it is in the kernel, or the signal is blocked)\n");
        fflush(stderr);
        return;
    }
    Dl_info Self;
    if (!dladdr(reinterpret_cast<void*>(&Report), &Self))
        Self.dli_fbase = nullptr;
    char Exe[512] = {};
    if (readlink("/proc/self/exe", Exe, sizeof(Exe) - 1) <= 0)
        strcpy(Exe, "aiwha");
    std::string Offsets;
    fprintf(stderr, "watchdog: the game thread's stack, %d frames (the first ones are the signal's):\n", Count);
    for (int i = 0; i < Count; i++)
    {
        const char* Module = "?";
        const char* Symbol = nullptr;
        uintptr_t Offset = reinterpret_cast<uintptr_t>(GFramesSeen[i]);
        Dl_info Info;
        if (dladdr(GFramesSeen[i], &Info))
        {
            Module = Info.dli_fname && *Info.dli_fname ? Info.dli_fname : "?";
            Offset -= reinterpret_cast<uintptr_t>(Info.dli_fbase);
            Symbol = Info.dli_sname;
            // our own frames, for addr2line: a return address less one is inside the call
            if (Info.dli_fbase == Self.dli_fbase)
            {
                char Text[32];
                snprintf(Text, sizeof(Text), " 0x%lx", static_cast<unsigned long>(Offset - (i ? 1 : 0)));
                Offsets += Text;
            }
        }
        int Status = -1;
        char* Demangled = Symbol ? abi::__cxa_demangle(Symbol, nullptr, nullptr, &Status) : nullptr;
        fprintf(stderr, "watchdog: #%-2d %s+0x%lx %s\n", i, Module, static_cast<unsigned long>(Offset),
            Status == 0 ? Demangled : Symbol ? Symbol : "");
        free(Demangled);
    }
    if (!Offsets.empty())
        fprintf(stderr, "watchdog: our frames: addr2line -Cfipe %s%s\n", Exe, Offsets.c_str());
    fflush(stderr);
}

void Watch(double Limit, bool bAbort)
{
    pthread_setname_np(pthread_self(), "watchdog");
    using Clock = std::chrono::steady_clock;
    unsigned Last = GFrames.load();
    Clock::time_point LastFrame = Clock::now(), LastWake = LastFrame;
    bool bReported = false;
    for (;;)
    {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        const Clock::time_point Now = Clock::now();
        // the whole process was stopped, or the machine slept: no fault of the game thread's
        if (Now - LastWake > std::chrono::seconds(5))
            LastFrame = Now;
        LastWake = Now;
        const unsigned Frames = GFrames.load();
        const double Stalled = std::chrono::duration<double>(Now - LastFrame).count();
        if (Frames != Last)
        {
            if (bReported)
                fprintf(stderr, "watchdog: the game thread finished a frame again after %.0f s\n", Stalled);
            Last = Frames;
            LastFrame = Now;
            bReported = false;
            continue;
        }
        const bool bLoading = GLoads.load() > 0;
        if (bReported || Stalled < (bLoading ? std::max(Limit * 4.0, 120.0) : Limit) || Traced())
            continue;
        Report(Stalled, bLoading);
        bReported = true;
        if (bAbort)
        {
            fprintf(stderr, "watchdog: aborting for a core (AIWHA_WATCHDOG_ABORT)\n");
            fflush(stderr);
            abort();
        }
    }
}

#endif

}

void PortWatchdogStart()
{
    const char* Text = getenv("AIWHA_WATCHDOG");
    const double Limit = Text ? atof(Text) : 0.0;
    if (Limit <= 0.0)
        return;
#if PORT_WATCHDOG
    static bool bStarted = false;
    if (bStarted)
        return;
    bStarted = true;
    GGameThread = pthread_self();
    GGameTid = static_cast<long>(syscall(SYS_gettid));
    // the first backtrace loads the unwinder, which a signal handler must not be the one to do
    void* Prime[4];
    backtrace(Prime, 4);
    struct sigaction Action = {};
    Action.sa_handler = OnStackSignal;
    sigemptyset(&Action.sa_mask);
    // a system call the signal interrupts carries on, so the game thread sees nothing of it
    Action.sa_flags = SA_RESTART;
    sigaction(StackSignal, &Action, nullptr);
    sigset_t Signals;
    sigemptyset(&Signals);
    sigaddset(&Signals, StackSignal);
    pthread_sigmask(SIG_UNBLOCK, &Signals, nullptr);
    const char* AbortText = getenv("AIWHA_WATCHDOG_ABORT");
    const bool bAbort = AbortText && atoi(AbortText) != 0;
    fprintf(stderr, "watchdog: on, %.0f s without a frame%s\n", Limit, bAbort ? ", then abort" : "");
    std::thread(Watch, Limit, bAbort).detach();
#else
    fprintf(stderr, "watchdog: AIWHA_WATCHDOG is only on Linux\n");
#endif
}

void PortWatchdogFrame()
{
    GFrames.fetch_add(1, std::memory_order_relaxed);
}

void PortWatchdogLoading(bool bLoading)
{
    GLoads.fetch_add(bLoading ? 1 : -1, std::memory_order_relaxed);
    // the frame the load was in counts as ended, so the load's time is measured from its start
    GFrames.fetch_add(1, std::memory_order_relaxed);
}
