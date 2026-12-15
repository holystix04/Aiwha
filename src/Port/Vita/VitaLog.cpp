// the vita's log file. a writer thread on an idle core puts each line on the card as soon as it is queued, so a crash
// or hang loses at most the line being written, and the game thread never waits for the card.
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <atomic>
#include <malloc.h>
#include <mutex>
#include <pthread.h>
#include <string>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include "PortProfile.h"
#include "VitaLog.h"

namespace {

const char* const LogPath = "ux0:data/deltasquad/log.txt";
const char* const PreviousPath = "ux0:data/deltasquad/log_prev.txt";

std::mutex GLock;
SceUID GFile = -1;
bool GOpened = false;
std::atomic<unsigned> GFrames{0};
std::atomic<unsigned> GDisplayed{0};
std::atomic<unsigned> GWideDraws{0};
std::atomic<unsigned> GTargetSwitches{0}, GWindowSwitches{0}, GMovedScenes{0};
std::atomic<unsigned> GFrameCompiles{0}; // programs built on demand since the last frame
// sums since the last heartbeat, from the game thread
std::atomic<unsigned long long> GBeforeUs{0}, GSceneUs{0}, GSwapUs{0}, GWaitUs{0}, GRenderUs{0}, GFrameUs{0}, GCompileUs{0};
std::atomic<unsigned> GDraws{0}, GCompiles{0}, GSlowFrames{0};
unsigned long long GLastFrame = 0;
unsigned long long GLastLine = 0; // process time of the last line that was not a heartbeat

std::condition_variable GQueued, GWritten;
std::string GPending; // lines waiting for the writer, under GLock
bool GWriting = false;

// threads that named themselves, for the per thread cpu time line
struct FThread
{
    const char* Name;
    SceUID Id;
    unsigned long long LastClocks;
    unsigned LastPreempts, LastIntr;
};
constexpr int MaxThreads = 24;
FThread GThreads[MaxThreads];
std::atomic<int> GThreadCount{0};
unsigned long long GSubmitWaitUs = 0, GDisplayWaitUs = 0;

void* WriterThread(void*)
{
    // cores 0 and 1; the game thread is on core 2
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_0 | SCE_KERNEL_CPU_MASK_USER_1);
    VitaRegisterThread("log writer");
    std::string Lines;
    for (;;)
    {
        {
            std::unique_lock<std::mutex> Guard(GLock);
            GWriting = false;
            GWritten.notify_all();
            GQueued.wait(Guard, [] { return !GPending.empty(); });
            Lines.swap(GPending);
            GWriting = true;
        }
        sceClibPrintf("%s", Lines.c_str());
        if (GFile >= 0)
            sceIoWrite(GFile, Lines.data(), Lines.size());
        Lines.clear();
    }
    return nullptr;
}

void Write(const char* Text, bool Heartbeat = false)
{
    std::lock_guard<std::mutex> Guard(GLock);
    if (!GOpened)
    {
        GOpened = true;
        sceIoMkdir("ux0:data/deltasquad", 0777);
        sceIoRemove(PreviousPath);
        sceIoRename(LogPath, PreviousPath);
        GFile = sceIoOpen(LogPath, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
        pthread_t Thread;
        pthread_create(&Thread, nullptr, WriterThread, nullptr);
        pthread_detach(Thread);
    }
    const unsigned long long Micro = sceKernelGetProcessTimeWide();
    if (!Heartbeat)
    {
        GLastLine = Micro;
    }
    char Line[2048];
    int Length = snprintf(Line, sizeof(Line), "[%5llu.%03llu] %s", Micro / 1000000, Micro / 1000 % 1000, Text);
    if (Length < 0)
        return;
    if (Length > static_cast<int>(sizeof(Line)) - 2)
        Length = sizeof(Line) - 2;
    if (Length == 0 || Line[Length - 1] != '\n')
    {
        Line[Length++] = '\n';
        Line[Length] = 0;
    }
    // a card that stops taking writes must not grow the queue without end
    if (GPending.size() < 4 * 1024 * 1024)
        GPending.append(Line, Length);
    GQueued.notify_one();
}

}

void VitaLog(const char* Format, ...)
{
    char Text[1900];
    va_list Args;
    va_start(Args, Format);
    vsnprintf(Text, sizeof(Text), Format, Args);
    va_end(Args);
    Write(Text);
}

// vitaGL's own error lines (built with LOG_ERRORS), kept in the same log
extern "C" void vgl_port_log(const char* Format, ...)
{
    char Text[1900];
    va_list Args;
    va_start(Args, Format);
    vsnprintf(Text, sizeof(Text), Format, Args);
    va_end(Args);
    // the shader compiler's warnings come for nearly every program and say nothing about a fault
    if (strstr(Text, "Shader Compiler: W]"))
        return;
    char Line[1950];
    snprintf(Line, sizeof(Line), "vitaGL: %s", Text);
    Write(Line);
}

extern "C" void VitaLogLine(const char* Prefix, const char* Text)
{
    char Line[1900];
    snprintf(Line, sizeof(Line), "%s: %s", Prefix, Text);
    Write(Line);
}

void VitaLogFrame(unsigned long long BeforeUs, unsigned long long SceneUs, unsigned long long WaitUs, unsigned Draws)
{
    const unsigned long long Now = sceKernelGetProcessTimeWide();
    if (GFrames.fetch_add(1) == 0)
        VitaLog("first frame presented");
    else
    {
        const unsigned long long Frame = Now - GLastFrame;
        GFrameUs += Frame;
        PortProfileFrame(Frame / 1000.0);
        const unsigned Built = GFrameCompiles.exchange(0);
        if (Frame > 100000)
        {
            GSlowFrames++;
            // what a hitch is made of, frame by frame
            VitaLog("slow frame: %.1f ms: game logic %.1f, scene %.1f, render wait %.1f; %u programs built on demand", Frame / 1000.0,
                BeforeUs / 1000.0, SceneUs / 1000.0, WaitUs / 1000.0, Built);
        }
    }
    GLastFrame = Now;
    // every 150 frames, for comparing fixed step runs frame for frame
    static unsigned long long WindowStart = 0, WindowCpu = 0;
    static unsigned WindowFrames = 0;
    if (!WindowStart)
        WindowStart = Now;
    WindowCpu += BeforeUs + SceneUs;
    if (++WindowFrames == 150)
    {
        VitaLog("bench: frames to %u, %.2f ms a frame, game cpu %.2f ms", GFrames.load(), (Now - WindowStart) / 1000.0 / WindowFrames,
            WindowCpu / 1000.0 / WindowFrames);
        WindowStart = Now;
        WindowCpu = 0;
        WindowFrames = 0;
    }
    GBeforeUs += BeforeUs;
    GSceneUs += SceneUs;
    GWaitUs += WaitUs;
    GDraws += Draws;
}

void VitaLogRender(unsigned long long BusyUs)
{
    GRenderUs += BusyUs;
}

void VitaLogSwap(unsigned long long Us)
{
    GSwapUs += Us;
}

void VitaLogCompile(unsigned long long Us)
{
    GCompiles++;
    GFrameCompiles++;
    GCompileUs += Us;
}

void VitaLogDisplayed()
{
    GDisplayed++;
}

void VitaLogTargetSwitch(bool window)
{
    (window ? GWindowSwitches : GTargetSwitches)++;
}

void VitaLogMovedScenes(unsigned count)
{
    GMovedScenes += count;
}

void VitaLogWideIndexDraw()
{
    GWideDraws++;
}

void VitaLogFrameCounts(unsigned& Presented, unsigned& Displayed)
{
    Presented = GFrames.load();
    Displayed = GDisplayed.load();
}

extern "C" void VitaRegisterThread(const char* Name)
{
    const int Slot = GThreadCount.fetch_add(1);
    if (Slot >= MaxThreads)
        return;
    GThreads[Slot] = {Name, sceKernelGetThreadId(), 0, 0, 0};
}

void VitaLogWaitSplit(unsigned long long SubmitUs, unsigned long long DisplayUs)
{
    GSubmitWaitUs += SubmitUs;
    GDisplayWaitUs += DisplayUs;
}

// each named thread's cpu time since the last heartbeat, the core it last ran on and how often it was preempted;
// a game thread that runs less than the wall time while not waiting is losing its core to another thread
static void LogThreads(double Seconds)
{
    if (Seconds <= 0.0)
        return;
    char Text[1800];
    int Length = snprintf(Text, sizeof(Text), "threads: cpu %% of the last %.1f s (core, preempted by threads / interrupts):", Seconds);
    const int Count = GThreadCount.load() < MaxThreads ? GThreadCount.load() : MaxThreads;
    for (int i = 0; i < Count && Length < static_cast<int>(sizeof(Text)) - 96; i++)
    {
        FThread& T = GThreads[i];
        SceKernelThreadInfo Info;
        memset(&Info, 0, sizeof(Info));
        Info.size = sizeof(Info);
        if (sceKernelGetThreadInfo(T.Id, &Info) < 0)
            continue;
        const unsigned long long Clocks = Info.runClocks;
        const bool First = !T.LastClocks;
        const double Percent = First ? 0.0 : (Clocks - T.LastClocks) / 10000.0 / Seconds;
        Length += snprintf(Text + Length, sizeof(Text) - Length, " %s %.1f (core %d, %u / %u),", T.Name, Percent, Info.lastExecutedCpuId,
            Info.threadPreemptCount - T.LastPreempts, Info.intrPreemptCount - T.LastIntr);
        T.LastClocks = Clocks;
        T.LastPreempts = Info.threadPreemptCount;
        T.LastIntr = Info.intrPreemptCount;
    }
    Write(Text, true);
}

void VitaLogHeartbeat()
{
    static unsigned LastFrames = 0;
    static unsigned FramesAtTiming = 0;
    static unsigned long long LastTime = 0;
    const unsigned long long Now = sceKernelGetProcessTimeWide();
    const unsigned Frames = GFrames.load();
    const double Seconds = LastTime ? (Now - LastTime) / 1000000.0 : Now / 1000000.0;
    const struct mallinfo Info = mallinfo();
    unsigned long long Last;
    {
        std::lock_guard<std::mutex> Guard(GLock);
        Last = GLastLine;
    }
    char Text[512];
    snprintf(Text, sizeof(Text), "heartbeat: %u frames total, %u flipped to by the display, %.1f fps, heap %u KB used of %u KB, last log line %llu s ago",
        Frames, GDisplayed.load(), Seconds > 0 ? (Frames - LastFrames) / Seconds : 0.0, static_cast<unsigned>(Info.uordblks / 1024),
        static_cast<unsigned>(Info.arena / 1024), Last ? (Now - Last) / 1000000 : 0);
    LastFrames = Frames;
    LastTime = Now;
    Write(Text, true);
    LogThreads(Seconds);
    // where the frames' time went on the game thread: before the first draw (game logic), from the first draw to
    // present (the engine building the scene), and waiting on the gpu at present; the profile lines split it further
    const unsigned Count = Frames - FramesAtTiming;
    FramesAtTiming = Frames;
    const unsigned long long FrameUs = GFrameUs.exchange(0), BeforeUs = GBeforeUs.exchange(0), SceneUs = GSceneUs.exchange(0);
    const unsigned long long SwapUs = GSwapUs.exchange(0), WaitUs = GWaitUs.exchange(0), RenderUs = GRenderUs.exchange(0);
    const unsigned Draws = GDraws.exchange(0), Compiles = GCompiles.exchange(0), Slow = GSlowFrames.exchange(0);
    const unsigned long long CompileUs = GCompileUs.exchange(0);
    if (Count)
    {
        snprintf(Text, sizeof(Text), "frame time: %.1f ms average: game logic %.1f, scene %.1f, render wait %.1f; render thread %.1f "
                 "of which present %.1f; %u draws per frame (%u with 32 bit indices); %.1f target and %.1f screen switches per frame (%.1f target scenes moved ahead); "
                 "%u frames over 100 ms; %u shaders built taking %.1f s",
            FrameUs / 1000.0 / Count, BeforeUs / 1000.0 / Count, SceneUs / 1000.0 / Count, WaitUs / 1000.0 / Count,
            RenderUs / 1000.0 / Count, SwapUs / 1000.0 / Count,
            Draws / Count, GWideDraws.exchange(0) / Count, GTargetSwitches.exchange(0) / static_cast<double>(Count),
            GWindowSwitches.exchange(0) / static_cast<double>(Count), GMovedScenes.exchange(0) / static_cast<double>(Count), Slow, Compiles, CompileUs / 1000000.0);
        Write(Text, true);
        snprintf(Text, sizeof(Text), "frame end waits per frame: %.2f ms for the render thread, %.2f ms for the display",
            GSubmitWaitUs / 1000.0 / Count, GDisplayWaitUs / 1000.0 / Count);
        GSubmitWaitUs = GDisplayWaitUs = 0;
        Write(Text, true);
    }
}

void VitaLogFlush()
{
    std::unique_lock<std::mutex> Guard(GLock);
    if (GOpened)
        GWritten.wait(Guard, [] { return GPending.empty() && !GWriting; });
}
