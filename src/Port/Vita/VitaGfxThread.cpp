// the vita backend on its own core: the game thread records each port::gfx call with copies of the memory it points
// at, and a render thread on core 1 replays the calls through vitaGL (VitaGfx.cpp) while the game builds the next
// frame. handles are made on the game thread at once and get their gl objects when the render thread reaches them.
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <mutex>
#include <unordered_set>
#include <pthread.h>
#include <vector>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include "PortGfx.h"
#include "VitaGfxImpl.h"
#include "VitaLog.h"
#include "PortProfile.h"

using namespace port::gfx;

namespace {

enum class ECmd : uint8_t
{
    Run, BeginFrame, SetViewport, Clear, InitTexture, Upload, UploadCube, DestroyTexture, InitBuffer, InitNarrow,
    DestroyBuffer, InitTarget, ResizeTarget, DestroyTarget, SetTarget, Draw, DrawHw, DrawHwStreams, EndFrame
};

struct FCmd
{
    ECmd Type;
    bool Flag;
    void* Handle;
    const void* Data;
    void* Extra;
    void (*Fn)(void*);
    int I[4];
    float F[5];
};

struct FHwArgs
{
    HwDrawState State;
    Prim Primitive;
    const float* Inputs;
    int VertexCount, InputsPerVertex;
    const uint32_t* Indices;
    int IndexCount;
    void* KeptInputs;
    void* KeptIndices16;
};

struct FHwStreamArgs
{
    HwDrawState State;
    Prim Primitive;
    Stream Streams[MaxStreams];
    int NumStreams;
    const HwInput* Inputs;
    int NumInputs;
    int FirstVertex, VertexCount;
    const uint32_t* Indices;
    int IndexCount;
    void* KeptIndices16;
};

// a batch's copies: chunks kept between frames, large blocks freed each time
constexpr size_t ChunkSize = 1 << 20;
constexpr size_t KeptChunks = 4;
// a batch this large goes to the render thread before its frame ends, as loading uploads whole levels
constexpr size_t FlushBytes = 24 << 20;

struct FArena
{
    std::vector<uint8_t*> Chunks;
    std::vector<void*> Big;
    size_t Index = 0, Used = 0, Total = 0;

    void* Alloc(size_t Bytes)
    {
        Bytes = (Bytes + 15) & ~static_cast<size_t>(15);
        Total += Bytes;
        if (Bytes > ChunkSize / 4)
        {
            void* P = memalign(16, Bytes);
            Big.push_back(P);
            return P;
        }
        if (Index < Chunks.size() && Used + Bytes > ChunkSize)
        {
            Index++;
            Used = 0;
        }
        if (Index == Chunks.size())
            Chunks.push_back(static_cast<uint8_t*>(memalign(16, ChunkSize)));
        void* P = Chunks[Index] + Used;
        Used += Bytes;
        return P;
    }

    void Reset()
    {
        for (void* P : Big)
            free(P);
        Big.clear();
        while (Chunks.size() > KeptChunks)
        {
            free(Chunks.back());
            Chunks.pop_back();
        }
        Index = Used = Total = 0;
    }
};

enum EState { Free, Queued, Replaying };

struct FBatch
{
    FArena Arena;
    std::vector<FCmd> Cmds;
    EState State = Free;
    // the jobs queued when it was submitted: its draws may read what they write, so the render thread waits for them
    unsigned JobsNeeded = 0;

    FCmd& Add(ECmd Type)
    {
        Cmds.emplace_back();
        FCmd& C = Cmds.back();
        memset(&C, 0, sizeof(C));
        C.Type = Type;
        return C;
    }
    const void* Copy(const void* Data, size_t Bytes)
    {
        if (!Data || !Bytes)
            return nullptr;
        void* P = Arena.Alloc(Bytes);
        memcpy(P, Data, Bytes);
        return P;
    }
    template <class T> T* New() { return static_cast<T*>(Arena.Alloc(sizeof(T))); }
};

// the game records one while the render thread replays the other
constexpr int BatchCount = 2;
FBatch GBatches[BatchCount];
int GRecording = 0; // the batch the game thread fills
// the batch the render thread replays next. the game queues them in turn, so several can be queued at once and the
// oldest must go first.
int GReplayNext = 0;
std::mutex GLock;
std::condition_variable GToRender, GToGame;
bool GStarted = false;
// without the render thread (ux0:data/deltasquad/norenderthread exists) batches replay on the game thread
bool GThreaded = true;

// FrameAlloc's memory: one arena per frame, the older one reset once its frame is drawn
FArena GFrameArenas[2];
int GFrameArena = 0;

// a worker on core 0 runs jobs in order from a ring; a full ring runs the job at once
struct FJob
{
    void (*Fn)(void*);
    void* Arg;
};
constexpr unsigned MaxJobs = 1024;
FJob GJobs[MaxJobs];
unsigned GJobsQueued = 0, GJobsDone = 0; // under GJobLock
// also under GJobLock: who is asleep, so a wake or finish is only signalled when someone waits for it
bool GWorkerAsleep = false, GGameWaiting = false, GRenderWaiting = false;
std::mutex GJobLock;
std::condition_variable GJobWake, GJobFinished;
bool GWorker = false;

void* WorkerThread(void*)
{
    // core 0 or 1, whichever is free: on core 0 the audio thread took 40 to 50% (test 2) while the render thread on
    // core 1 used under 25%, mostly blocked on the gpu, and the game thread waited on jobs 6% of its time. one step
    // below the render thread's priority, so it never delays the render thread on core 1
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_0 | SCE_KERNEL_CPU_MASK_USER_1);
    const int Priority = sceKernelGetThreadCurrentPriority();
    const int Changed = sceKernelChangeThreadPriority(sceKernelGetThreadId(), Priority + 1);
    VitaLog("VitaGfx: gfx worker on cores 0 and 1 at priority %d (was %d, result 0x%08x)", sceKernelGetThreadCurrentPriority(), Priority, Changed);
    PortProfileThread(PT_Worker);
    VitaRegisterThread("gfx worker");
    for (;;)
    {
        FJob Job;
        {
            std::unique_lock<std::mutex> Lock(GJobLock);
            GWorkerAsleep = true;
            GJobWake.wait(Lock, [] { return GJobsDone != GJobsQueued; });
            GWorkerAsleep = false;
            Job = GJobs[GJobsDone % MaxJobs];
        }
        {
            FPortZone Zone(PZ_Job);
            Job.Fn(Job.Arg);
        }
        bool Signal;
        {
            std::lock_guard<std::mutex> Lock(GJobLock);
            GJobsDone++;
            Signal = (GGameWaiting && GJobsDone == GJobsQueued) || GRenderWaiting;
        }
        if (Signal)
            GJobFinished.notify_all();
    }
    return nullptr;
}

// the game thread's frame times, for the log
unsigned long long GFrameStart = 0, GFirstDraw = 0;
unsigned GDraws = 0;

// the textures a draw samples
template <class F> void ForDrawTextures(const DrawState& S, F&& Each)
{
    for (void* T : {S.Texture, S.Lightmap, S.Texture2, S.MaskTexture, S.Emissive, S.EmissiveMask, S.Cube, S.CubeMask, S.EnvTexture,
             S.Gradient, S.Detail, S.Opacity, S.DiffuseEnv, S.Bump, S.SpecEnv, S.SpecMask})
        if (T)
            Each(T);
}

template <class F> void ForCmdTextures(const FCmd& C, F&& Each)
{
    if (C.Type == ECmd::Draw)
        ForDrawTextures(*static_cast<const DrawState*>(C.Extra), Each);
    else if (C.Type == ECmd::DrawHw || C.Type == ECmd::DrawHwStreams)
    {
        const HwDrawState& S = C.Type == ECmd::DrawHw ? static_cast<const FHwArgs*>(C.Extra)->State : static_cast<const FHwStreamArgs*>(C.Extra)->State;
        ForDrawTextures(S.Base, Each);
        for (void* T : S.Textures)
            if (T)
                Each(T);
    }
}

bool Has(const std::vector<const void*>& List, const void* P)
{
    for (const void* Q : List)
        if (Q == P)
            return true;
    return false;
}

// the order a batch replays in. a frame splits the screen's and the world target's scenes each time it draws a small
// target (a shadow bitmap) in the middle of them, and the vita's gpu stores and reloads the whole split scene. a target
// scene that reads nothing drawn earlier in the frame, and whose target nothing earlier reads or draws, goes ahead of
// the frame instead. things made this frame (new textures, buffers and targets) can go ahead too, since nothing
// earlier can use them.
std::vector<unsigned> GOrder;

unsigned PlanOrder(const FBatch& B)
{
    const std::vector<FCmd>& Cmds = B.Cmds;
    const unsigned N = static_cast<unsigned>(Cmds.size());
    GOrder.clear();
    unsigned Begin = 0;
    while (Begin < N && Cmds[Begin].Type != ECmd::BeginFrame)
        Begin++;
    if (Begin == N)
    {
        for (unsigned i = 0; i < N; i++)
            GOrder.push_back(i);
        return 0;
    }
    unsigned End = Begin + 1;
    while (End < N && Cmds[End].Type != ECmd::EndFrame)
        End++;
    static std::vector<char> Move;
    static std::vector<const void*> Fresh, Written, Read, Changed, Resized;
    Move.assign(N, 0);
    Fresh.clear();
    Written.clear();
    Read.clear();
    Changed.clear();
    Resized.clear();
    bool Blocked = false;
    // a command that stays where it is
    const auto Stay = [&](unsigned k)
    {
        const FCmd& C = Cmds[k];
        switch (C.Type)
        {
        case ECmd::Run: Blocked = true; break;
        case ECmd::InitTexture:
        case ECmd::InitBuffer:
        case ECmd::InitTarget:
            Fresh.push_back(C.Handle);
            Move[k] = 1;
            break;
        case ECmd::InitNarrow: Move[k] = 1; break;
        case ECmd::Upload:
        case ECmd::UploadCube:
            if (Has(Fresh, C.Handle))
                Move[k] = 1;
            else
                Changed.push_back(C.Handle);
            break;
        case ECmd::ResizeTarget: Resized.push_back(C.Handle); break;
        default: ForCmdTextures(C, [&](void* T) { Read.push_back(T); }); break;
        }
    };
    unsigned Moved = 0;
    for (unsigned i = Begin + 1; i < End;)
    {
        if (Cmds[i].Type != ECmd::SetTarget || !Cmds[i].Handle)
        {
            Stay(i++);
            continue;
        }
        void* Target = Cmds[i].Handle;
        void* Color = vgl::RenderTargetColor(Target);
        unsigned j = i + 1;
        while (j < End && Cmds[j].Type != ECmd::SetTarget)
            j++;
        bool Ok = !Blocked && !Has(Written, Color) && !Has(Read, Color) && !Has(Resized, Target);
        for (unsigned k = i + 1; k < j && Ok; k++)
        {
            const FCmd& C = Cmds[k];
            switch (C.Type)
            {
            case ECmd::SetViewport:
            case ECmd::Clear:
            case ECmd::InitTexture:
            case ECmd::InitBuffer:
            case ECmd::InitTarget:
            case ECmd::InitNarrow:
                break;
            case ECmd::Upload:
            case ECmd::UploadCube:
                Ok = Has(Fresh, C.Handle);
                break;
            case ECmd::Draw:
            case ECmd::DrawHw:
            case ECmd::DrawHwStreams:
                ForCmdTextures(C, [&](void* T) { Ok = Ok && T != Color && !Has(Written, T) && !Has(Changed, T); });
                break;
            default: Ok = false; break;
            }
        }
        for (unsigned k = i; k < j; k++)
        {
            if (Ok)
            {
                Move[k] = 1;
                const ECmd T = Cmds[k].Type;
                if (T == ECmd::InitTexture || T == ECmd::InitBuffer || T == ECmd::InitTarget)
                    Fresh.push_back(Cmds[k].Handle);
            }
            else if (k > i)
                Stay(k);
        }
        if (Ok)
            Moved++;
        else
            Written.push_back(Color);
        i = j;
    }
    for (unsigned i = 0; i < Begin; i++)
        GOrder.push_back(i);
    for (unsigned i = Begin + 1; i < End; i++)
        if (Move[i])
            GOrder.push_back(i);
    GOrder.push_back(Begin);
    for (unsigned i = Begin + 1; i < N; i++)
        if (!Move[i])
            GOrder.push_back(i);
    return Moved;
}

// whether each gpu scene loads and stores depth and stencil. vitaGL is built to load and store both in every scene
// (STORE_DEPTH_STENCIL; without it depth was lost when a target was bound again in a frame), about 2.6 MB each way at
// 960x544 even for a glow pass that never tests depth. walking the batch in replay order, the way vitaGL begins scenes
// (a scene starts at the first draw or clear on another framebuffer than the open one), a scene that never tests,
// writes or clears depth or stencil skips both: their memory is left as it was. every other scene keeps both. skipping
// them in depth using scenes too (when the plan judged them not needed) made models vanish for a frame in heavy views
// (tests 7 and 8): a scene vitaGL ends and begins again on the same target in between loses the depth drawn before.
// GDepthMode holds, by command index, the mode for the bind that begins a scene: -1 none, 0 skip both, 3 keep both.
std::vector<int8_t> GDepthMode;

namespace depthplan {

struct FScene
{
    void* Target;
    unsigned BindCmd; // the command that bound it, where the mode goes
    bool bUses = false;
};

bool DrawUsesDepth(const DrawState& D)
{
    // as ApplyDepthStencil decides
    const bool Stencil = (D.StencilTest != 0 && D.StencilTest != 8) || D.StencilFail > 1 || D.StencilZFail > 1 || D.StencilPass > 1;
    return D.DepthTest || D.DepthWrite || Stencil;
}

}

void PlanDepthModes(const FBatch& B)
{
    using namespace depthplan;
    const std::vector<FCmd>& Cmds = B.Cmds;
    GDepthMode.assign(Cmds.size(), -1);
    if (!vgl::DepthModesAllowed())
        return;
    for (const FCmd& C : Cmds)
        if (C.Type == ECmd::Run)
            return;

    static std::vector<FScene> Scenes;
    Scenes.clear();
    // the bound target, whether a bind happened since its last scene began, and the open gpu scene
    void* Bound = nullptr;
    unsigned BindCmd = 0;
    bool bBoundKnown = false;
    int Open = -1;
    // the screen holds its clears until its first draw (VitaGfx.cpp FlushScreenClears)
    bool bScreenDrawn = false;
    bool bHeldDepthClear = false;
    const auto Activity = [&]() -> FScene&
    {
        if (Open < 0 || Scenes[Open].Target != Bound)
        {
            // a scene whose bind was in an earlier batch gets no mode
            Scenes.push_back(FScene{Bound, bBoundKnown ? BindCmd : ~0u, false});
            Open = static_cast<int>(Scenes.size()) - 1;
        }
        return Scenes[Open];
    };
    const auto Bind = [&](void* T, unsigned k, bool bImplicitStencil)
    {
        Bound = T;
        BindCmd = k;
        bBoundKnown = true;
        if (!T)
            bScreenDrawn = false;
        // a screen sized target clears its stencil when bound (SetRenderTarget)
        int W = 0, H = 0, SW, SH;
        vgl::TargetSize(T, W, H);
        vgl::TargetSize(nullptr, SW, SH);
        if (bImplicitStencil && T && W == SW && H == SH)
            Activity().bUses = true;
    };
    for (unsigned Index : GOrder)
    {
        const FCmd& C = Cmds[Index];
        switch (C.Type)
        {
        case ECmd::BeginFrame:
            bHeldDepthClear = false;
            Bind(nullptr, Index, false);
            break;
        case ECmd::SetTarget:
            if (!bBoundKnown || C.Handle != Bound)
                Bind(C.Handle, Index, true);
            break;
        case ECmd::Clear:
        {
            const bool bDepth = C.I[1] != 0 || C.I[2] != 0;
            if (!Bound && !bScreenDrawn)
                bHeldDepthClear = bHeldDepthClear || bDepth;
            else if (bDepth || C.I[0])
                Activity().bUses = Activity().bUses || bDepth;
            break;
        }
        case ECmd::Draw:
        case ECmd::DrawHw:
        case ECmd::DrawHwStreams:
        {
            const DrawState& D = C.Type == ECmd::Draw ? *static_cast<const DrawState*>(C.Extra)
                : C.Type == ECmd::DrawHw ? static_cast<const FHwArgs*>(C.Extra)->State.Base
                                         : static_cast<const FHwStreamArgs*>(C.Extra)->State.Base;
            FScene& S = Activity();
            if (!Bound && !bScreenDrawn)
            {
                S.bUses = S.bUses || bHeldDepthClear;
                bHeldDepthClear = false;
                bScreenDrawn = true;
            }
            S.bUses = S.bUses || DrawUsesDepth(D);
            break;
        }
        case ECmd::DestroyTarget:
            // a destroyed bound target sends drawing to the screen without a recorded bind
            if (C.Handle == Bound)
                return;
            break;
        case ECmd::EndFrame:
            // the screen's held clears are made here, in a scene of their own after a bind: vitaGL keeps both there
            bHeldDepthClear = false;
            Open = -1;
            bBoundKnown = false;
            break;
        default: break;
        }
    }
    for (const FScene& S : Scenes)
    {
        // one bind can begin only one scene; a bind that begins a second (the first ended by a later bind of its own
        // target without a draw) keeps the default
        if (S.BindCmd == ~0u)
            continue;
        const int8_t Mode = S.bUses ? 3 : 0;
        GDepthMode[S.BindCmd] = GDepthMode[S.BindCmd] == -1 ? Mode : 3;
    }
}

// the handles whose gl objects exist (render thread). a destroy of one not in it (never made, or destroyed already)
// is logged and skipped: a second glDelete of a reused name frees another object's memory twice inside vitaGL
std::unordered_set<void*> GLive;
unsigned GBadDestroys = 0;

bool TakeLive(void* Handle, const char* What)
{
    if (GLive.erase(Handle))
        return true;
    if (GBadDestroys++ < 20)
        VitaLog("ERROR: VitaGfx: destroy of a %s %p that does not exist (never made or destroyed before), skipped", What, Handle);
    return false;
}

// the depth mode of the command RunCmd runs (Replay sets it from GDepthMode; -1 elsewhere)
int GCmdDepthMode = -1;

void RunCmd(const FCmd& C)
{
    switch (C.Type)
    {
    case ECmd::Run: C.Fn(C.Extra); break;
    case ECmd::BeginFrame: vgl::BeginFrame(GCmdDepthMode); break;
    case ECmd::SetViewport: vgl::SetViewport(C.I[0], C.I[1], C.I[2], C.I[3]); break;
    case ECmd::Clear: vgl::Clear(C.I[0], C.F[0], C.F[1], C.F[2], C.F[3], C.I[1], C.F[4], C.I[2], static_cast<unsigned>(C.I[3])); break;
    case ECmd::InitTexture: GLive.insert(C.Handle); vgl::InitTexture(C.Handle); break;
    case ECmd::Upload: vgl::UploadTexture(C.Handle, C.I[0], C.I[1], C.I[2], C.Data, C.I[3]); break;
    case ECmd::UploadCube: vgl::UploadCubeFace(C.Handle, C.I[0], C.I[1], C.Data, C.I[3]); break;
    case ECmd::DestroyTexture:
        if (TakeLive(C.Handle, "texture"))
            vgl::DestroyTexture(C.Handle);
        break;
    case ECmd::InitBuffer: GLive.insert(C.Handle); vgl::InitBuffer(C.Handle, C.Data); break;
    case ECmd::InitNarrow: vgl::InitNarrow(C.Handle, static_cast<const uint16_t*>(C.Data), C.I[0]); break;
    case ECmd::DestroyBuffer:
        if (TakeLive(C.Handle, "buffer"))
            vgl::DestroyBuffer(C.Handle);
        break;
    case ECmd::InitTarget: GLive.insert(C.Handle); vgl::InitRenderTarget(C.Handle, C.I[0], C.I[1]); break;
    case ECmd::ResizeTarget: vgl::ResizeRenderTarget(C.Handle, C.I[0], C.I[1]); break;
    case ECmd::DestroyTarget:
        if (TakeLive(C.Handle, "render target"))
            vgl::DestroyRenderTarget(C.Handle);
        break;
    case ECmd::SetTarget: vgl::SetRenderTarget(C.Handle, GCmdDepthMode); break;
    case ECmd::Draw: vgl::Draw(*static_cast<const DrawState*>(C.Extra), *static_cast<const Geometry*>(C.Data)); break;
    case ECmd::DrawHw:
    {
        const FHwArgs& A = *static_cast<const FHwArgs*>(C.Extra);
        vgl::DrawHw(A.State, A.Primitive, A.Inputs, A.VertexCount, A.InputsPerVertex, A.Indices, A.IndexCount, A.KeptInputs, A.KeptIndices16);
        break;
    }
    case ECmd::DrawHwStreams:
    {
        const FHwStreamArgs& A = *static_cast<const FHwStreamArgs*>(C.Extra);
        vgl::DrawHwStreams(A.State, A.Primitive, A.Streams, A.NumStreams, A.Inputs, A.NumInputs, A.FirstVertex, A.VertexCount, A.Indices,
            A.IndexCount, A.KeptIndices16);
        break;
    }
    case ECmd::EndFrame: vgl::EndFrame(C.Flag); break;
    }
}

void Replay(FBatch& B)
{
    VitaLogMovedScenes(PlanOrder(B));
    // a frame's batch starts with its moved scenes or its BeginFrame
    for (const FCmd& C : B.Cmds)
        if (C.Type == ECmd::BeginFrame)
        {
            vgl::PrepareFrame();
            vgl::StartTimedFrame();
            break;
        }
    PlanDepthModes(B);
    for (size_t Pos = 0; Pos < GOrder.size(); Pos++)
    {
        const FCmd& C = B.Cmds[GOrder[Pos]];
        GCmdDepthMode = GDepthMode[GOrder[Pos]];
        RunCmd(C);
        GCmdDepthMode = -1;
    }
}

// held while the render thread builds a program ahead, and by the game thread when it uses vitaGL itself
std::mutex GPrebuildLock;
// the last batch replayed ended a frame, so no gpu scene is open
bool GAtFrameEnd = false;
// for the 10 s line
unsigned long long GNextBadDestroyLine = 0;

void* RenderThread(void*)
{
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_1);
    PortProfileThread(PT_Render);
    VitaRegisterThread("render");
    for (;;)
    {
        int Index = -1;
        {
            std::unique_lock<std::mutex> Lock(GLock);
            const auto Ready = [] { return GBatches[GReplayNext].State == Queued; };
            // with nothing to replay between frames (no gpu scene open), a program is built ahead instead of waiting
            if (!Ready() && GAtFrameEnd && vgl::PrebuildPending())
                Index = -1;
            else
            {
                GToRender.wait(Lock, Ready);
                Index = GReplayNext;
                GReplayNext = (GReplayNext + 1) % BatchCount;
                GBatches[Index].State = Replaying;
            }
        }
        if (Index < 0)
        {
            std::lock_guard<std::mutex> Guard(GPrebuildLock);
            vgl::PrebuildOne();
            continue;
        }
        FBatch& B = GBatches[Index];
        // the jobs this batch's draws read, which the game thread no longer waits for
        if (GWorker)
        {
            std::unique_lock<std::mutex> Lock(GJobLock);
            if (static_cast<int>(B.JobsNeeded - GJobsDone) > 0)
            {
                FPortZone Zone(PZ_JobWait);
                GRenderWaiting = true;
                GJobFinished.wait(Lock, [&] { return static_cast<int>(B.JobsNeeded - GJobsDone) <= 0; });
                GRenderWaiting = false;
            }
        }
        const unsigned long long Start = sceKernelGetProcessTimeWide();
        {
            FPortZone Zone(PZ_Replay);
            Replay(B);
        }
        GAtFrameEnd = !B.Cmds.empty() && B.Cmds.back().Type == ECmd::EndFrame;
        VitaLogRender(sceKernelGetProcessTimeWide() - Start);
        B.Cmds.clear();
        B.Arena.Reset();
        {
            std::lock_guard<std::mutex> Lock(GLock);
            B.State = Free;
        }
        GToGame.notify_all();
        const unsigned long long Now = sceKernelGetProcessTimeWide();
        if (Now > GNextBadDestroyLine)
        {
            if (GNextBadDestroyLine && GBadDestroys)
                VitaLog("VitaGfx: %u bad destroys since boot", GBadDestroys);
            GNextBadDestroyLine = Now + 10000000ull;
        }
    }
    return nullptr;
}

FBatch& Rec()
{
    return GBatches[GRecording];
}

void WaitAllJobs()
{
    if (!GWorker)
        return;
    std::unique_lock<std::mutex> Lock(GJobLock);
    if (GJobsDone == GJobsQueued)
        return;
    FPortZone Zone(PZ_JobWait);
    GGameWaiting = true;
    GJobFinished.wait(Lock, [] { return GJobsDone == GJobsQueued; });
    GGameWaiting = false;
}

// hands the recorded batch to the render thread, then waits for the other batch to be free to record into
void Submit()
{
    FBatch& B = Rec();
    if (B.Cmds.empty())
        return;
    // the batch's draws may read what the jobs write: the render thread waits for them, so the game thread goes on
    if (!GThreaded)
    {
        WaitAllJobs();
        FPortZone Zone(PZ_Replay);
        Replay(B);
        B.Cmds.clear();
        B.Arena.Reset();
        return;
    }
    if (GWorker)
    {
        std::lock_guard<std::mutex> Lock(GJobLock);
        B.JobsNeeded = GJobsQueued;
    }
    {
        std::lock_guard<std::mutex> Lock(GLock);
        B.State = Queued;
    }
    GToRender.notify_one();
    FPortZone Zone(PZ_RenderWait);
    const int NextIndex = (GRecording + 1) % BatchCount;
    FBatch& Next = GBatches[NextIndex];
    {
        std::unique_lock<std::mutex> Lock(GLock);
        GToGame.wait(Lock, [&] { return Next.State == Free; });
    }
    GRecording = NextIndex;
}

// everything recorded so far is drawn and the render thread is idle
void Drain()
{
    Submit();
    FPortZone Zone(PZ_RenderWait);
    std::unique_lock<std::mutex> Lock(GLock);
    GToGame.wait(Lock, []
    {
        for (const FBatch& B : GBatches)
            if (B.State != Free)
                return false;
        return true;
    });
}

void FlushIfLarge()
{
    if (Rec().Arena.Total > FlushBytes)
        Submit();
}

// a hardware draw's state without the vertex constants its program never reads: most read a handful of the 96
void CopyHwState(HwDrawState& Out, const HwDrawState& In)
{
    const int Count = vgl::HwConstCount(In.Program);
    const size_t Head = offsetof(HwDrawState, VertexConstants) + static_cast<size_t>(Count) * 4 * sizeof(float);
    const size_t Tail = offsetof(HwDrawState, PixelConstants);
    memcpy(&Out, &In, Head);
    memcpy(reinterpret_cast<char*>(&Out) + Tail, reinterpret_cast<const char*>(&In) + Tail, sizeof(HwDrawState) - Tail);
}

void CountDraw()
{
    GDraws++;
    if (!GFirstDraw)
        GFirstDraw = sceKernelGetProcessTimeWide();
}

struct FOpenArgs
{
    int Width, Height;
};

}

void port::gfx::Open(int width, int height)
{
    if (GStarted)
        return;
    GStarted = true;
    for (FBatch& B : GBatches)
        B.Cmds.reserve(4096);
    if (FILE* Off = fopen("ux0:data/deltasquad/norenderthread", "rb"))
    {
        fclose(Off);
        GThreaded = false;
        VitaLog("VitaGfx: no render thread, calls replay on the game thread");
    }
    pthread_attr_t Attr;
    pthread_attr_init(&Attr);
    // the shader compiler runs on this thread for the fixed function programs
    pthread_attr_setstacksize(&Attr, 8 * 1024 * 1024);
    pthread_t Thread;
    if (GThreaded && pthread_create(&Thread, &Attr, RenderThread, nullptr) != 0)
    {
        VitaLog("ERROR: VitaGfx: could not start the render thread");
        GThreaded = false;
    }
    pthread_attr_t WorkerAttr;
    pthread_attr_init(&WorkerAttr);
    pthread_attr_setstacksize(&WorkerAttr, 256 * 1024);
    pthread_t Worker;
    GWorker = GThreaded && pthread_create(&Worker, &WorkerAttr, WorkerThread, nullptr) == 0;
    FOpenArgs Args{width, height};
    FCmd& C = Rec().Add(ECmd::Run);
    C.Fn = [](void* P) { vgl::Open(static_cast<FOpenArgs*>(P)->Width, static_cast<FOpenArgs*>(P)->Height); };
    C.Extra = &Args;
    Drain();
}

void port::gfx::Resize(int width, int height) {}
void port::gfx::SetFullscreen(bool fullscreen) {}
bool port::gfx::IsFullscreen() { return true; }
void port::gfx::SetVSync(bool vsync) { vgl::SetVSync(vsync); }
// frames the game may be ahead of the screen (EndFrame); 1 unless the video setting says 2
int GFramesAhead = 1;
bool port::gfx::FramesAheadAvailable() { return true; }
void port::gfx::SetFramesAhead(int frames)
{
    GFramesAhead = frames == 1 ? 1 : 2;
    VitaLog("VitaGfx: frames ahead %d", GFramesAhead);
}

void port::gfx::ReleaseFreed()
{
    FCmd& C = Rec().Add(ECmd::Run);
    C.Fn = [](void*) { vgl::ReleaseFreed(); };
}

void port::gfx::BeginFrame()
{
    GFrameStart = sceKernelGetProcessTimeWide();
    GFirstDraw = 0;
    GDraws = 0;
    Rec().Add(ECmd::BeginFrame);
}

void port::gfx::SetViewport(int x, int y, int width, int height)
{
    FCmd& C = Rec().Add(ECmd::SetViewport);
    C.I[0] = x;
    C.I[1] = y;
    C.I[2] = width;
    C.I[3] = height;
}

void port::gfx::Clear(bool color, float r, float g, float b, float a, bool depth, float z, bool stencil, unsigned stencilValue)
{
    FCmd& C = Rec().Add(ECmd::Clear);
    C.I[0] = color;
    C.I[1] = depth;
    C.I[2] = stencil;
    C.I[3] = static_cast<int>(stencilValue);
    C.F[0] = r;
    C.F[1] = g;
    C.F[2] = b;
    C.F[3] = a;
    C.F[4] = z;
}

void* port::gfx::CreateTexture(Format format, int width, int height, int mips)
{
    void* T = vgl::NewTexture(format, mips, false);
    Rec().Add(ECmd::InitTexture).Handle = T;
    return T;
}

void port::gfx::UploadTexture(void* texture, int mip, int width, int height, const void* data, int bytesPerRow)
{
    FBatch& B = Rec();
    FCmd& C = B.Add(ECmd::Upload);
    C.Handle = texture;
    C.I[0] = mip;
    C.I[1] = width;
    C.I[2] = height;
    C.I[3] = bytesPerRow;
    C.Data = B.Copy(data, vgl::UploadBytes(texture, width, height, bytesPerRow));
    FlushIfLarge();
}

void port::gfx::DestroyTexture(void* texture)
{
    if (texture)
        Rec().Add(ECmd::DestroyTexture).Handle = texture;
}

void* port::gfx::CreateBuffer(const void* data, int bytes)
{
    void* Buffer = vgl::NewBuffer(bytes);
    FBatch& B = Rec();
    FCmd& C = B.Add(ECmd::InitBuffer);
    C.Handle = Buffer;
    C.Data = B.Copy(data, bytes);
    FlushIfLarge();
    return Buffer;
}

void port::gfx::DestroyBuffer(void* buffer)
{
    if (buffer)
        Rec().Add(ECmd::DestroyBuffer).Handle = buffer;
}

void* port::gfx::CreateHwProgram(const char* vertexText, const char* pixelText, const char* macros, unsigned cubeStages, unsigned colorInputs)
{
    // rare, and its answer is needed now: built here while the render thread waits, and not building ahead
    Drain();
    std::lock_guard<std::mutex> Guard(GPrebuildLock);
    return vgl::CreateHwProgram(vertexText, pixelText, macros, cubeStages, colorInputs);
}

int port::gfx::HwProgramInputCount(void* program)
{
    return vgl::HwProgramInputCount(program);
}

void port::gfx::DrawHw(const HwDrawState& state, Prim prim, const float* inputs, int vertexCount, int inputsPerVertex, const uint32_t* indices, int indexCount,
    void* keptInputs, void* keptIndices16)
{
    if (vertexCount <= 0 || !state.Program)
        return;
    FPortZone Zone(PZ_Record);
    CountDraw();
    FBatch& B = Rec();
    FHwArgs* A = B.New<FHwArgs>();
    CopyHwState(A->State, state);
    A->Primitive = prim;
    A->VertexCount = vertexCount;
    A->InputsPerVertex = inputsPerVertex;
    A->IndexCount = indexCount;
    A->KeptInputs = keptInputs;
    A->KeptIndices16 = keptIndices16;
    // the backend reads the rows unless it draws the kept copy, and the indices unless it has the kept 16 bit ones
    const bool UsesKept = keptInputs && vgl::HwRowWidth(state.Program, inputsPerVertex) == inputsPerVertex;
    A->Inputs = UsesKept ? nullptr : static_cast<const float*>(B.Copy(inputs, static_cast<size_t>(vertexCount) * inputsPerVertex * 16));
    A->Indices = keptIndices16 ? nullptr : static_cast<const uint32_t*>(B.Copy(indices, static_cast<size_t>(indexCount) * 4));
    B.Add(ECmd::DrawHw).Extra = A;
    FlushIfLarge();
}

bool port::gfx::SupportsHwStreams()
{
    return true;
}

void port::gfx::DrawHwStreams(const HwDrawState& state, Prim prim, const Stream* streams, int numStreams, const HwInput* inputs, int numInputs,
    int firstVertex, int vertexCount, const uint32_t* indices, int indexCount, void* keptIndices16)
{
    if (vertexCount <= 0 || !state.Program)
        return;
    FPortZone Zone(PZ_Record);
    CountDraw();
    FBatch& B = Rec();
    FHwStreamArgs* A = B.New<FHwStreamArgs>();
    CopyHwState(A->State, state);
    A->Primitive = prim;
    A->NumStreams = numStreams < MaxStreams ? numStreams : MaxStreams;
    for (int i = 0; i < A->NumStreams; i++)
    {
        A->Streams[i] = streams[i];
        Stream& S = A->Streams[i];
        if (!S.Buffer && S.Data && S.Stride > 0 && !S.FrameData)
        {
            // only this draw's vertices are copied; the pointer is moved back so firstVertex still finds them
            const size_t Skip = static_cast<size_t>(firstVertex) * S.Stride;
            const uint8_t* Copied = static_cast<const uint8_t*>(B.Copy(static_cast<const uint8_t*>(S.Data) + Skip, static_cast<size_t>(vertexCount) * S.Stride));
            S.Data = reinterpret_cast<const void*>(reinterpret_cast<uintptr_t>(Copied) - Skip);
        }
    }
    A->Inputs = static_cast<const HwInput*>(B.Copy(inputs, sizeof(HwInput) * numInputs));
    A->NumInputs = numInputs;
    A->FirstVertex = firstVertex;
    A->VertexCount = vertexCount;
    A->Indices = keptIndices16 ? nullptr : static_cast<const uint32_t*>(B.Copy(indices, static_cast<size_t>(indexCount) * 4));
    A->IndexCount = indexCount;
    A->KeptIndices16 = keptIndices16;
    B.Add(ECmd::DrawHwStreams).Extra = A;
    FlushIfLarge();
}

void* port::gfx::CreateCubeTexture(Format format, int size)
{
    void* T = vgl::NewTexture(format, 1, true);
    Rec().Add(ECmd::InitTexture).Handle = T;
    return T;
}

void port::gfx::UploadCubeFace(void* texture, int face, int size, const void* data, int bytesPerRow)
{
    FBatch& B = Rec();
    FCmd& C = B.Add(ECmd::UploadCube);
    C.Handle = texture;
    C.I[0] = face;
    C.I[1] = size;
    C.I[3] = bytesPerRow;
    C.Data = B.Copy(data, vgl::UploadBytes(texture, size, size, bytesPerRow));
    FlushIfLarge();
}

void* port::gfx::CreateRenderTarget(int width, int height)
{
    void* T = vgl::NewRenderTarget();
    FCmd& C = Rec().Add(ECmd::InitTarget);
    C.Handle = T;
    C.I[0] = width;
    C.I[1] = height;
    return T;
}

void port::gfx::ResizeRenderTarget(void* target, int width, int height)
{
    FCmd& C = Rec().Add(ECmd::ResizeTarget);
    C.Handle = target;
    C.I[0] = width;
    C.I[1] = height;
}

void port::gfx::DestroyRenderTarget(void* target)
{
    if (target)
        Rec().Add(ECmd::DestroyTarget).Handle = target;
}

void port::gfx::SetRenderTarget(void* target)
{
    Rec().Add(ECmd::SetTarget).Handle = target;
}

void* port::gfx::RenderTargetColor(void* target)
{
    return vgl::RenderTargetColor(target);
}

void port::gfx::Draw(const DrawState& state, const Geometry& geometry)
{
    const int Count = geometry.IndexData ? geometry.IndexCount : geometry.VertexCount;
    if (Count <= 0)
        return;
    FPortZone Zone(PZ_Record);
    CountDraw();
    FBatch& B = Rec();
    // a kept 32 bit index buffer gets its 16 bit twin from its first draw when every index fits, read here while the
    // engine's copy is surely alive
    if (geometry.IndexData && geometry.IndexBuffer && !geometry.BaseVertex && geometry.IndexSize == 4 && vgl::TakeNarrowCheck(geometry.IndexBuffer))
    {
        const uint32_t* Base = static_cast<const uint32_t*>(geometry.IndexData) - geometry.FirstIndex;
        const int Total = vgl::BufferBytes(geometry.IndexBuffer) / 4;
        uint16_t* Narrow = static_cast<uint16_t*>(B.Arena.Alloc(static_cast<size_t>(Total) * 2));
        uint32_t Highest = 0;
        for (int i = 0; i < Total; i++)
        {
            uint32_t Value;
            memcpy(&Value, Base + i, 4);
            Highest = Value > Highest ? Value : Highest;
            Narrow[i] = static_cast<uint16_t>(Value);
        }
        if (Highest < 0xffff && Total > 0)
        {
            FCmd& C = B.Add(ECmd::InitNarrow);
            C.Handle = geometry.IndexBuffer;
            C.Data = Narrow;
            C.I[0] = Total;
        }
    }
    // the unused lights at the end are left out
    const size_t StateBytes = DrawStateBytes(state);
    DrawState* S = static_cast<DrawState*>(B.Arena.Alloc(StateBytes));
    memcpy(S, &state, StateBytes);
    Geometry* G = B.New<Geometry>();
    memcpy(G, &geometry, sizeof(geometry));
    for (int i = 0; i < G->NumStreams && i < MaxStreams; i++)
    {
        Stream& From = G->Streams[i];
        if (!From.Buffer && From.Data && From.Bytes > 0 && !From.FrameData)
            From.Data = B.Copy(From.Data, From.Bytes);
    }
    // the backend reads the list itself unless it draws a kept buffer
    if (G->IndexData && (!G->IndexBuffer || G->BaseVertex))
        G->IndexData = B.Copy(G->IndexData, static_cast<size_t>(Count) * G->IndexSize);
    FCmd& C = B.Add(ECmd::Draw);
    C.Extra = S;
    C.Data = G;
    FlushIfLarge();
}

// occlusion queries make the cpu wait on the gpu and are not emulated by vita3k, so nothing is counted and everything
// is seen; the engine draws what its own visibility leaves
void port::gfx::BeginQuery(int slot) {}
void port::gfx::EndQuery() {}

bool port::gfx::QueryResult(int slot, unsigned& samples)
{
    samples = 0xffffffu;
    return true;
}

void port::gfx::EndFrame(bool show)
{
    Rec().Add(ECmd::EndFrame).Flag = show;
    // port: every 300 frames, what a frame records for the render thread
    {
        static unsigned long long Bytes = 0, Cmds = 0;
        static unsigned Frames = 0;
        Bytes += Rec().Arena.Total;
        Cmds += Rec().Cmds.size();
        if (++Frames == 300)
        {
            VitaLog("recorded per frame: %.0f KB, %.0f commands", Bytes / 1024.0 / Frames, Cmds / static_cast<double>(Frames));
            Bytes = Cmds = 0;
            Frames = 0;
        }
    }
    const unsigned long long End = sceKernelGetProcessTimeWide();
    Submit();
    const unsigned long long Submitted = sceKernelGetProcessTimeWide();
    if (show)
    {
        // input lag: the next frame starts only once every shown frame but this one is on screen (one frame ahead), or
        // all but this one and the one before it (two ahead: the game builds a frame while the gpu draws the last, more
        // frames a second for a frame more lag; the video setting FramesAhead). the timeout covers a missed flip.
        FPortZone Zone(PZ_RenderWait);
        unsigned Presented, Displayed;
        VitaLogFrameCounts(Presented, Displayed);
        // this frame is counted by VitaLogFrame below
        const unsigned Target = Presented >= static_cast<unsigned>(GFramesAhead - 1) ? Presented - (GFramesAhead - 1) : 0;
        for (int i = 0; i < 400 && Displayed < Target; i++)
        {
            sceKernelDelayThread(250);
            VitaLogFrameCounts(Presented, Displayed);
        }
    }
    const unsigned long long Waited = sceKernelGetProcessTimeWide() - End;
    if (show)
    {
        // only the wait for the display says the gpu is behind; a wait for the render thread is cpu time
        vgl::UpdateDynamicScale(Waited - (Submitted - End));
        // the part spent waiting for the render thread to free a batch, and the part waiting for the display
        VitaLogWaitSplit(Submitted - End, Waited - (Submitted - End));
    }
    // the frame before this one is drawn now (Submit waited for its batch), so its frame memory is free
    GFrameArena = 1 - GFrameArena;
    GFrameArenas[GFrameArena].Reset();
    if (show)
    {
        const unsigned long long First = GFirstDraw ? GFirstDraw : End;
        VitaLogFrame(GFrameStart && First > GFrameStart ? First - GFrameStart : 0, End - First, Waited, GDraws);
    }
}

void* port::gfx::FrameAlloc(int bytes)
{
    // without the render thread the batch replays at its end, before the next frame resets this
    return GFrameArenas[GFrameArena].Alloc(static_cast<size_t>(bytes));
}

void port::gfx::RunJob(void (*fn)(void*), void* arg)
{
    if (!GWorker)
    {
        fn(arg);
        return;
    }
    bool Wake = false;
    {
        std::lock_guard<std::mutex> Lock(GJobLock);
        if (GJobsQueued - GJobsDone < MaxJobs)
        {
            GJobs[GJobsQueued % MaxJobs] = FJob{fn, arg};
            GJobsQueued++;
            fn = nullptr;
            Wake = GWorkerAsleep;
        }
    }
    if (fn)
        fn(arg);
    else if (Wake)
        GJobWake.notify_one();
}

void port::gfx::WaitJobs()
{
    WaitAllJobs();
}
