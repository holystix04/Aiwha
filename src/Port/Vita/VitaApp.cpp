// the vita host: the game thread, the pad, and the launch arguments.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <strings.h>
#include <vector>
#include <atomic>
#include <pthread.h>
#include <psp2/ctrl.h>
#include <psp2/io/dirent.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/touch.h>
#include "PortApp.h"
#include "PortProfile.h"
#include "VitaLog.h"

// the newlib heap holds every game allocation, and the game thread's stack is made below
extern "C" {
unsigned int _newlib_heap_size_user = 256 * 1024 * 1024;
unsigned int _pthread_stack_default_user = 1024 * 1024;
// the main thread runs the static initializers; at -O3 one of them (the native layout tables) has a 541 KB frame,
// past the default 256 KB
__attribute__((used, externally_visible)) int sceUserMainThreadStackSize = 2 * 1024 * 1024;
}

// a helper thread: cores 0 and 1, never the game thread's core 2, named for the thread cpu line
extern "C" void VitaPinWorker(const char* Name)
{
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_0 | SCE_KERNEL_CPU_MASK_USER_1);
    // short lived threads stay out of the fixed size list
    if (Name)
        VitaRegisterThread(Name);
}

namespace {

// where the game's files go on the memory card: System, Maps and the rest, as on the disc
const char* const GameRoot = "ux0:data/deltasquad/";

int (*GGame)(int, char**);
std::vector<std::string> GArgs;
std::atomic<bool> GGameDone{false};

void* GameThread(void*)
{
    // the game thread has core 2 to itself; a thread can only change its own affinity once running
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_2);
    VitaRegisterThread("game");
    // newlib gives each thread its own stdout, so the log is made line buffered here too
    setvbuf(stdout, nullptr, _IOLBF, 0);
    std::vector<char*> Argv;
    for (std::string& Arg : GArgs)
        Argv.push_back(&Arg[0]);
    Argv.push_back(nullptr);
    VitaLog("game thread running");
    const int Result = GGame(static_cast<int>(Argv.size()) - 1, Argv.data());
    VitaLog("game returned %d", Result);
    GGameDone = true;
    return nullptr;
}

// dev aid: padseq.txt beside the game's folders holds one line like "a@5-5.2,ly+@10-14", each control held between
// two times in seconds from the start, as DELTASQUAD_PAD_SEQ does on the mac
struct FSeqItem
{
    std::string Name;
    double Start, End;
};

const std::vector<FSeqItem>& PadSequence()
{
    static const std::vector<FSeqItem> Items = [] {
        std::vector<FSeqItem> Out;
        std::string Rest;
        if (FILE* File = fopen((std::string(GameRoot) + "padseq.txt").c_str(), "rb"))
        {
            char Line[2048] = "";
            if (fgets(Line, sizeof(Line), File))
                Rest = Line;
            fclose(File);
        }
        while (!Rest.empty() && (Rest.back() == '\n' || Rest.back() == '\r'))
            Rest.pop_back();
        while (!Rest.empty())
        {
            const size_t Comma = Rest.find(',');
            const std::string Item = Rest.substr(0, Comma);
            Rest = Comma == std::string::npos ? "" : Rest.substr(Comma + 1);
            const size_t At = Item.find('@');
            const size_t Dash = Item.find('-', At);
            if (At != std::string::npos && Dash != std::string::npos)
                Out.push_back({Item.substr(0, At), atof(Item.c_str() + At + 1), atof(Item.c_str() + Dash + 1)});
        }
        return Out;
    }();
    return Items;
}

void Press(port::PadState* State, const std::string& Name)
{
    static const char* const Analog[] = {"a", "b", "x", "y", "black", "white", "lt", "rt"};
    for (int i = 0; i < 8; i++)
    {
        if (Name == Analog[i])
            State->Analog[i] = 255;
    }
    if (Name == "start") State->Digital |= port::PAD_Start;
    if (Name == "back") State->Digital |= port::PAD_Back;
    if (Name == "up") State->Digital |= port::PAD_DpadUp;
    if (Name == "down") State->Digital |= port::PAD_DpadDown;
    if (Name == "left") State->Digital |= port::PAD_DpadLeft;
    if (Name == "right") State->Digital |= port::PAD_DpadRight;
    if (Name == "lx+") State->LeftX = 32767;
    if (Name == "lx-") State->LeftX = -32768;
    if (Name == "ly+") State->LeftY = 32767;
    if (Name == "ly-") State->LeftY = -32768;
    if (Name == "rx+") State->RightX = 32767;
    if (Name == "rx-") State->RightX = -32768;
    if (Name == "ry+") State->RightY = 32767;
    if (Name == "ry-") State->RightY = -32768;
}

// the rear touch pad's active area, read once at start
SceTouchPanelInfo GRearPanel;

// the rear pad's edges where hands hold the vita count for nothing: this share of the width at the left and right,
// and of the height at the top and bottom
constexpr float RearEdgeX = 0.15f, RearEdgeY = 0.12f;

// the xbox buttons the vita lacks, one per quarter of a square in the middle of the rear touch pad
void ReadRearTouch(port::PadState* State)
{
    SceTouchData Touch;
    if (sceTouchPeek(SCE_TOUCH_PORT_BACK, &Touch, 1) < 0)
        return;
    const int MidX = (GRearPanel.minAaX + GRearPanel.maxAaX) / 2;
    const int MidY = (GRearPanel.minAaY + GRearPanel.maxAaY) / 2;
    const int EdgeX = static_cast<int>((GRearPanel.maxAaX - GRearPanel.minAaX) * RearEdgeX);
    const int EdgeY = static_cast<int>((GRearPanel.maxAaY - GRearPanel.minAaY) * RearEdgeY);
    for (SceUInt32 i = 0; i < Touch.reportNum; i++)
    {
        const int X = Touch.report[i].x, Y = Touch.report[i].y;
        if (X < GRearPanel.minAaX + EdgeX || X > GRearPanel.maxAaX - EdgeX || Y < GRearPanel.minAaY + EdgeY || Y > GRearPanel.maxAaY - EdgeY)
            continue;
        const bool Left = X < MidX;
        const bool Top = Y < MidY;
        if (Top && Left)
            State->Analog[port::PAD_White] = 255;
        else if (Top)
            State->Analog[port::PAD_Black] = 255;
        else if (Left)
            State->Digital |= port::PAD_LeftThumb;
        else
            State->Digital |= port::PAD_RightThumb;
    }
}

bool FileExists(const char* Path)
{
    SceIoStat Stat;
    return sceIoGetstat(Path, &Stat) >= 0;
}

// what the log needs to tell a slow first boot from a broken setup: memory, the shader compiler, the game data
void LogSetup()
{
    // the eboot's size and time tell builds apart; a compile time here only moves when this file changes
    SceIoStat Eboot;
    if (sceIoGetstat("app0:eboot.bin", &Eboot) >= 0)
        VitaLog("Delta Squad for Vita, eboot.bin %u bytes, written %04d-%02d-%02d %02d:%02d:%02d", static_cast<unsigned>(Eboot.st_size),
            Eboot.st_mtime.year, Eboot.st_mtime.month, Eboot.st_mtime.day, Eboot.st_mtime.hour, Eboot.st_mtime.minute, Eboot.st_mtime.second);
    else
        VitaLog("Delta Squad for Vita");
    SceKernelFreeMemorySizeInfo Memory;
    Memory.size = sizeof(Memory);
    if (sceKernelGetFreeMemorySize(&Memory) >= 0)
        VitaLog("free memory after the 256 MB heap: user %u KB, cdram %u KB, phycont %u KB", Memory.size_user / 1024,
            Memory.size_cdram / 1024, Memory.size_phycont / 1024);
    if (FileExists("ur0:data/libshacccg.suprx"))
        VitaLog("shader compiler: ur0:data/libshacccg.suprx found");
    else if (FileExists("ur0:data/external/libshacccg.suprx"))
        VitaLog("shader compiler: ur0:data/external/libshacccg.suprx found");
    else
        VitaLog("ERROR: shader compiler missing: put libshacccg.suprx in ur0:data/ (extract it with ShaRKF00D). "
                "without it nothing is drawn and the screen stays black");
    int Isos = 0;
    const SceUID Dir = sceIoDopen("ux0:data/deltasquad");
    if (Dir >= 0)
    {
        SceIoDirent Entry;
        while (sceIoDread(Dir, &Entry) > 0)
        {
            const size_t Length = strlen(Entry.d_name);
            if (Length > 4 && strcasecmp(Entry.d_name + Length - 4, ".iso") == 0)
            {
                VitaLog("game data: %s, %llu MB", Entry.d_name, static_cast<unsigned long long>(Entry.d_stat.st_size) >> 20);
                Isos++;
            }
        }
        sceIoDclose(Dir);
    }
    if (!Isos)
        VitaLog(FileExists("ux0:data/deltasquad/System/Core.u") ? "game data: no iso, loose files in ux0:data/deltasquad"
                                                                : "ERROR: no game data: put the game's .iso in ux0:data/deltasquad/");
    std::string Line;
    for (size_t i = 1; i < GArgs.size(); i++)
        Line += " " + GArgs[i];
    VitaLog("arguments:%s", Line.c_str());
    if (FileExists("ux0:data/deltasquad/padseq.txt"))
        VitaLog("note: padseq.txt is present, scripted pad presses are on");
}

int16_t StickValue(unsigned char Value, bool Flip)
{
    // clamped, since an unclamped full push once wrapped to a full push the other way (right stick up looked down).
    // the vita's sticks stop short of the ends, where the xbox's reached them: the game's curve keeps its fastest
    // turning for the last 5% of the range, so the outer 12% of travel counts as a full push
    const int Centred = Flip ? 128 - Value : Value - 128;
    constexpr int Reach = 112;
    const int Scaled = Centred * 32767 / Reach;
    return static_cast<int16_t>(Scaled < -32768 ? -32768 : Scaled > 32767 ? 32767 : Scaled);
}

}

int port::RunApp(int (*game)(int, char**), int argc, char** argv)
{
    // the app manager's own options are not the game's. the game's command line comes from cmdline.txt beside the
    // game's folders, one argument per word, so a map can be picked without a rebuild.
    GGame = game;
    GArgs.push_back(argc > 0 && argv[0] ? argv[0] : "deltasquad");
    GArgs.push_back(std::string("BASEDIR=") + GameRoot + "System/");
    // the game starts in its System folder and writes its settings there; with only the iso copied it is not there yet
    sceIoMkdir("ux0:data/deltasquad", 0777);
    sceIoMkdir("ux0:data/deltasquad/System", 0777);
    if (FILE* File = fopen((std::string(GameRoot) + "cmdline.txt").c_str(), "rb"))
    {
        char Word[512];
        while (fscanf(File, "%511s", Word) == 1)
            GArgs.push_back(Word);
        fclose(File);
    }

    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_START);
    sceTouchGetPanelInfo(SCE_TOUCH_PORT_BACK, &GRearPanel);

    // the highest clocks a game may set
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);
    LogSetup();
    VitaLog("clocks: cpu %d, bus %d, gpu %d, xbar %d MHz", scePowerGetArmClockFrequency(), scePowerGetBusClockFrequency(),
        scePowerGetGpuClockFrequency(), scePowerGetGpuXbarClockFrequency());

    // the profiler costs the game thread time, so it only runs when asked for
    SceIoStat ProfileStat;
    GPortProfileOn = sceIoGetstat("ux0:data/deltasquad/profile", &ProfileStat) >= 0;
    VitaLog("profiler %s", GPortProfileOn ? "on" : "off (an empty file ux0:data/deltasquad/profile turns it on)");
    // the sampler wakes every millisecond; it must not share the game thread's core
    GPortProfileThreadHook = [] { VitaPinWorker("profiler"); };
    VitaRegisterThread("main");
    pthread_attr_t Attr;
    pthread_attr_init(&Attr);
    pthread_attr_setstacksize(&Attr, 16 * 1024 * 1024);
    pthread_t Thread;
    if (pthread_create(&Thread, &Attr, GameThread, nullptr) != 0)
    {
        VitaLog("ERROR: could not start the game thread");
        return 1;
    }
    // this thread only logs a status line every 10 s, so a hang shows as heartbeats with nothing in between
    while (!GGameDone)
    {
        for (int i = 0; i < 100 && !GGameDone; i++)
            sceKernelDelayThread(100 * 1000);
        if (!GGameDone)
            VitaLogHeartbeat();
    }
    pthread_join(Thread, nullptr);
    VitaLogFlush();
    return 0;
}

static bool GMenuOpen = false;

void port::SetMenuOpen(bool open)
{
    GMenuOpen = open;
}

void port::ReadPad(int index, PadState* state)
{
    memset(state, 0, sizeof(*state));
    SceCtrlData Data;
    if (index != 0 || sceCtrlPeekBufferPositive(0, &Data, 1) < 0)
        return;
    const auto Analog = [&](unsigned Button, int Slot)
    {
        state->Analog[Slot] = (Data.buttons & Button) ? 255 : 0;
    };
    Analog(SCE_CTRL_CROSS, PAD_A);
    Analog(SCE_CTRL_CIRCLE, PAD_B);
    Analog(SCE_CTRL_SQUARE, PAD_X);
    Analog(SCE_CTRL_TRIANGLE, PAD_Y);
    Analog(SCE_CTRL_LTRIGGER, PAD_LeftTrigger);
    Analog(SCE_CTRL_RTRIGGER, PAD_RightTrigger);
    if (Data.buttons & SCE_CTRL_UP) state->Digital |= PAD_DpadUp;
    if (Data.buttons & SCE_CTRL_DOWN) state->Digital |= PAD_DpadDown;
    if (Data.buttons & SCE_CTRL_LEFT) state->Digital |= PAD_DpadLeft;
    if (Data.buttons & SCE_CTRL_RIGHT) state->Digital |= PAD_DpadRight;
    if (Data.buttons & SCE_CTRL_START) state->Digital |= PAD_Start;
    if (Data.buttons & SCE_CTRL_SELECT) state->Digital |= PAD_Back;
    // the vita's sticks run from 0 at the top left to 255; the xbox's y grows upwards
    state->LeftX = StickValue(Data.lx, false);
    state->LeftY = StickValue(Data.ly, true);
    state->RightX = StickValue(Data.rx, false);
    state->RightY = StickValue(Data.ry, true);
    // headlamp top left, switch grenade top right, crouch bottom left, zoom bottom right
    if (!GMenuOpen)
        ReadRearTouch(state);
    const double Now = sceKernelGetProcessTimeWide() / 1000000.0;
    for (const FSeqItem& Item : PadSequence())
    {
        if (Now >= Item.Start && Now < Item.End)
            Press(state, Item.Name);
    }
}

bool port::PadConnected(int index)
{
    return index == 0;
}

bool port::HasPointer()
{
    return false;
}

void port::ReadMouse(MouseState* state)
{
    memset(state, 0, sizeof(*state));
}

bool port::QuitRequested()
{
    return false;
}

const char* port::IniName()
{
    return "VitaPort.ini";
}

const char* port::SettingsName()
{
    return "VitaSettings.ini";
}

// the screen's own size
void port::DefaultResolution(int& width, int& height)
{
    width = 960;
    height = 544;
}

// 960x544 is the screen's own wide ratio
const char* port::DefaultAspect()
{
    return "16:9";
}

const char* port::ButtonIconFolder()
{
    return "Vita";
}

// ux0:data/deltasquad/fixedstep holds the step in seconds
float port::FixedStep()
{
    float Step = 0.f;
    if (FILE* File = fopen("ux0:data/deltasquad/fixedstep", "rb"))
    {
        if (fscanf(File, "%f", &Step) != 1)
            Step = 0.f;
        fclose(File);
        VitaLog("fixed step %.4f s per frame", Step);
    }
    return Step;
}

void port::PinWorkerThread()
{
    VitaPinWorker("pinned worker");
}

const char* port::ConsoleName()
{
    return "VITA";
}

const char* port::ButtonKeyName(int key)
{
    // the xbox's triggers are l and r, back is select; black and white are the rear pad's upper quarters and the
    // stick clicks its lower ones
    static const char* const Names[] = {"CROSS", "CIRCLE", "SQUARE", "TRIANGLE", "REAR TOP RIGHT", "REAR TOP LEFT",
        "L", "R", "UP", "DOWN", "LEFT", "RIGHT", "START", "SELECT", "REAR BOTTOM LEFT", "REAR BOTTOM RIGHT"};
    return key >= 200 && key <= 215 ? Names[key - 200] : nullptr;
}

// a soft look for the vita's short sticks: a small round dead zone that the curve starts from without a jump, a curve
// gentle in the middle (0.25 m + 0.75 m^3, scaled to 80% at a full push), a full push that ramps from 80% to full speed
// over half a second, and 40 ms of smoothing against the sticks' jitter
bool port::LookResponse(float stickX, float stickY, float seconds, float& lookX, float& lookY)
{
    constexpr float DeadZone = 0.12f, FullPush = 0.95f, RampSeconds = 0.5f, SmoothSeconds = 0.04f;
    static float Ramp = 0.f, OutX = 0.f, OutY = 0.f;
    const float Length = sqrtf(stickX * stickX + stickY * stickY);
    float TargetX = 0.f, TargetY = 0.f;
    if (Length > DeadZone)
    {
        const float M = fminf((Length - DeadZone) / (1.f - DeadZone), 1.f);
        Ramp = Length >= FullPush ? fminf(Ramp + seconds / RampSeconds, 1.f) : 0.f;
        const float Speed = (0.25f * M + 0.75f * M * M * M) * (0.8f + 0.2f * Ramp);
        TargetX = stickX / Length * Speed;
        TargetY = stickY / Length * Speed;
    }
    else
        Ramp = 0.f;
    const float Blend = 1.f - expf(-seconds / SmoothSeconds);
    OutX += (TargetX - OutX) * Blend;
    OutY += (TargetY - OutY) * Blend;
    // a released stick stops at once instead of drifting on the smoothing's tail
    if (TargetX == 0.f && TargetY == 0.f)
        OutX = OutY = 0.f;
    lookX = OutX;
    lookY = OutY;
    return true;
}

bool port::AimAssist(float& coneScale, float& slowdown, float& pullRate, float& pullDegrees)
{
    // the vita's sticks are short and stiff: a wider auto aim cone, a firmer slowdown and a gentle pull onto targets
    coneScale = 3.f;
    slowdown = 0.4f;
    pullRate = 4.f;
    pullDegrees = 8.f;
    return true;
}

const char* port::ButtonIconNote(int key)
{
    // the four rear pad quarters share one picture
    switch (key)
    {
    case 204: return "REAR TOP RIGHT";
    case 205: return "REAR TOP LEFT";
    case 214: return "REAR BOTTOM LEFT";
    case 215: return "REAR BOTTOM RIGHT";
    default: return nullptr;
    }
}
