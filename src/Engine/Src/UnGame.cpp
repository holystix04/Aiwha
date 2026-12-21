#include <new>

#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include "UnRender.h"
#include "UnProfile.h"
#include "PortProfile.h"
#include "PortWatchdog.h"

void KInitGameKarma();
void KTermGameKarma();
void KSetGameEnding();
void KTermActorDynamics(AActor* Actor);

FEngineStats GEngineStats;

// ---------------------------------------------------------------------------------------------- engine stats

// 0x00168b27
// pc (engine 0x103fa7c0): budgets out of 128 MB, with 48 MB of textures, 2 MB of sound and 40 MB of rendering, and
// the audio and executable budgets left as they were. the xbox's split 64 MB, with 12 MB of textures, 1 MB of sound,
// 8 MB of rendering, 4 MB of audio and 6 MB of executable.
void FEngineMemStats::InitMemBudgets()
{
    static const INT Budgets[13] = { 0x3000000, 0x200000, 0x300000, 0x500000, 0x200000, 0x200000, 0x200000, 0x100000, 0x200000, 0x200000, 0x200000, 0, 0x200000 };
    static const INT Budgets2[8] = { 0x2800000, 0, 0x200000, 0, 0, 0, 0x400000, 0 };
    TotalMemory = 0x8000000;
    for (INT i = 0; i < 13; i++)
        Unknown38[i] = { Budgets[i], 0, 0, 0 };
    for (INT i = 0; i < 8; i++)
        if (i != EM_Audio && i != EM_Executable)
            Unknown118[i] = { Budgets2[i], 0, 0, 0 };
    Unknown19C = { 0x100000, 0, 0, 0 };
    Unknown1AC = 0x100000;
    UpdateMemTotals();
}

// 0x00168a57
void FEngineMemStats::UpdateMemTotals()
{
    Unknown28 = { 0, 0, 0, 0 };
    for (INT i = 12; i >= 0; i--)
        Unknown28.Budget += Unknown38[i].Budget;
    Unknown108 = { 0, 0, 0, 0 };
    for (INT i = 7; i >= 0; i--)
        Unknown108.Budget += Unknown118[i].Budget;
    Unknown198 = TotalMemory - Unknown28.Budget - Unknown108.Budget;
    Unknown1B0 = Unknown198 - Unknown1AC - Unknown19C.Budget;
}

namespace
{
    // 0x00023b56. the xbox asks its allocator for each block's real size; here the requested size is all there is.
    class FArchiveCountMem : public FArchive
    {
    public:
        // counting, with the object kept for the render resources that ask for it (pc 0x10105060, the xbox's slot 0x60)
        explicit FArchiveCountMem(UObject* InObject = nullptr)
            : Object(InObject)
        {
            ArIsCountingMem = 1;
            if (Object)
                Object->Serialize(*this);
        }

        UObject* GetResourceObject() override { return Object; }

        // 0x00023bb2
        void CountBytes(void* Data, DWORD Max) override
        {
            if (Data)
                Add(Total, FMemCount{ Max, Max, Max });
        }

        // 0x00023bdd
        void CountBytes(char Category, const FMemCount& Count) override
        {
            Add(Category ? Find(Category) : Total, Count);
        }

        // 0x000235fb. overflow goes to a shared slot, as on the xbox.
        FMemCount& Find(char Category)
        {
            for (INT i = 0; i < NumCategories; i++)
                if (Categories[i] == Category)
                    return Counts[i];
            if (NumCategories < 6)
            {
                Categories[NumCategories] = Category;
                return Counts[NumCategories++];
            }
            static FMemCount Overflow{};
            return Overflow;
        }

        // 0x00169f20
        void Merge(FArchiveCountMem& Other)
        {
            Add(Total, Other.Total);
            for (INT i = 0; i < Other.NumCategories; i++)
                Add(Find(Other.Categories[i]), Other.Counts[i]);
        }

        static void Add(FMemCount& To, const FMemCount& Count)
        {
            To.Num += Count.Num;
            To.Max += Count.Max;
            To.Slack += Count.Slack;
        }

        UObject*  Object;
        FMemCount Total{};
        INT       NumCategories = 0;
        char      Categories[6]{};
        FMemCount Counts[6]{};
    };

    // 0x00169fa1
    FMemBudget ObjectMem(FArchiveCountMem& Ar)
    {
        FMemBudget Mem = { static_cast<INT>(Ar.Total.Max), 0, static_cast<INT>(Ar.Total.Slack - Ar.Total.Max), 0 };
        const FMemCount& R = Ar.Find('R');
        Mem.Budget += R.Max;
        Mem.Unknown8 += R.Slack - R.Max;
        const FMemCount& M = Ar.Find('M');
        Mem.Budget += M.Max;
        Mem.Unknown8 += M.Slack - M.Max;
        if (Ar.Find('U').Num != 0 && Ar.Find('R').Num == 0)
            Mem.Unknown4 += Ar.Total.Max;
        return Mem;
    }

    void AddMem(FMemBudget& To, const FMemBudget& Mem)
    {
        To.Budget += Mem.Budget;
        To.Unknown4 += Mem.Unknown4;
        To.Unknown8 += Mem.Unknown8;
        To.UnknownC += Mem.UnknownC;
    }
}

void KGetMemStatSizes(INT& Size, INT& Size2);

// 0x0016a243. the free memory call (0x004595f8 slot 0x84), GMalloc's statistics (slot 0x48), the file
// cache size and the counts of GEngineMem, GCache and 0x004595e8 have no counterpart here and read as 0.
UBOOL FEngineMemStats::Update(UBOOL bForce)
{
    const DWORD Used = 0;
    if (Used < static_cast<DWORD>(TotalMemory) + 0x40000)
    {
        const INT Old = Unknown1B4++;
        INT Moved = static_cast<INT>(Used) - TotalMemory;
        if (Moved < 0)
            Moved = -Moved;
        if ((Old < 0x20 || Moved < 0x80000) && !bForce)
            return 0;
    }

    *this = FEngineMemStats{};
    TotalMemory = Used;
    FMemCount RenderMem = GEngine->GRenDev->ResourceMemTotal();
    const INT RenderSlack = RenderMem.Slack - RenderMem.Max;
    Unknown19C.UnknownC = RenderSlack;
    Unknown19C.Unknown8 = Unknown4[2] - Unknown4[1];
    Unknown19C.Budget = RenderSlack + Unknown19C.Unknown8;
    Unknown1AC = Unknown4[5];
    const INT MemStackMem = 0;

    INT KarmaSize, KarmaSize2;
    KGetMemStatSizes(KarmaSize, KarmaSize2);
    Unknown118[EM_Karma] = { KarmaSize, 0, 0, 0 };
    Unknown38[CM_StaticMeshKarma] = { KarmaSize2, 0, 0, 0 };
    Unknown118[EM_File] = { 0, 0, 0, 0 };

    FArchiveCountMem Objects;
    FMemCount Linkers{};
    FMemCount ResourceMem = GEngine->GRenDev->ResourceMem(nullptr, nullptr);

    for (INT i = 0; i < GObjObjects.Num(); i++)
        if (GObjObjects[i])
            GObjObjects[i]->ClearFlags(RF_ErrorShutdown);

    UClass* WindowBase = static_cast<UClass*>(UObject::StaticFindObject(UClass::StaticClass(), ANY_PACKAGE, TEXT("UWindowBase"), 0));
    for (INT ObjectIndex = 0; ObjectIndex < GObjObjects.Num(); ObjectIndex++)
    {
        UObject* Object = GObjObjects[ObjectIndex];
        if (!Object)
            continue;
        UClass* Class = Object->GetClass();
        FArchiveCountMem Ar(Object);
        Objects.Merge(Ar);
        Unknown19C.Budget += Ar.Total.Slack - Ar.Total.Max;
        if (Class->IsChildOf(UClass::StaticClass()))
        {
            Unknown118[EM_Script].Budget += Ar.Total.Max;
            Unknown118[EM_Script].Unknown8 += Ar.Total.Slack - Ar.Total.Max;
            Ar.Total.Max = 0;
            Ar.Total.Slack = 0;
        }
        const auto Is = [&](UClass* Other) { return Other && Class->IsChildOf(Other); };
        FMemBudget* Bucket;
        if (Class->IsChildOf(UField::StaticClass()))
            Bucket = &Unknown118[EM_Script];
        else if (Class->IsChildOf(UParticleEmitter::StaticClass()) || Class->IsChildOf(AEmitter::StaticClass()) || Class->IsChildOf(UParticleMaterial::StaticClass()))
            Bucket = &Unknown38[CM_Particle];
        else if (Class->IsChildOf(UStaticMesh::StaticClass()))
            Bucket = &Unknown38[CM_StaticMesh];
        else if (Class->IsChildOf(UStaticMeshInstance::StaticClass()))
            Bucket = &Unknown38[CM_StaticMeshInstance];
        else if (Class->IsChildOf(ULodMesh::StaticClass()))
            Bucket = &Unknown38[CM_SkeletalMesh];
        else if (Class->IsChildOf(UMeshAnimation::StaticClass()))
            Bucket = &Unknown38[CM_Animation];
        else if (Class->IsChildOf(UModel::StaticClass()) || Class->IsChildOf(UPolys::StaticClass()))
            Bucket = &Unknown38[CM_BSP];
        else if (Class->IsChildOf(UTerrainSector::StaticClass()) || Class->IsChildOf(ATerrainInfo::StaticClass()))
            Bucket = &Unknown38[CM_Terrain];
        else if (Class->IsChildOf(ULinker::StaticClass()))
        {
            FArchiveCountMem::Add(Linkers, Ar.Total);
            continue;
        }
        else if (Class->IsChildOf(URenderDevice::StaticClass()) || Class->IsChildOf(UProxyBitmapMaterial::StaticClass()) || Class->IsChildOf(UFrameFX::StaticClass()))
            Bucket = &Unknown118[EM_Rendering];
        else if (Class->IsChildOf(UAudioSubsystem::StaticClass()))
            Bucket = &Unknown118[EM_Audio];
        else if (Class->IsChildOf(UFont::StaticClass()) || Class->IsChildOf(UMovie::StaticClass()) || Class->IsChildOf(UMovieTexture::StaticClass()) || Class->IsChildOf(AMenu::StaticClass()) || Is(WindowBase))
            Bucket = &Unknown38[CM_UI];
        else if (Class->IsChildOf(UMaterial::StaticClass()) || Class->IsChildOf(UPalette::StaticClass()))
            Bucket = &Unknown38[CM_Texture];
        else if (Class->IsChildOf(USound::StaticClass()))
        {
            // the xbox tests UAudioSubsystem again here; it can never be true by now
            AddMem(Unknown38[CM_Sound], ObjectMem(Ar));
            const FMemCount& Audio = Ar.Find('A');
            Unknown38[CM_Sound].Budget += Audio.Max;
            Unknown38[CM_Sound].Unknown8 += Audio.Slack - Audio.Max;
            continue;
        }
        else if (Class->IsChildOf(UPackageMap::StaticClass()) || Class->IsChildOf(UChannel::StaticClass()) || Class->IsChildOf(UNetConnection::StaticClass()) || Class->IsChildOf(UNetDriver::StaticClass()))
            Bucket = &Unknown118[EM_Network];
        else if (Class->IsChildOf(AActor::StaticClass()))
            Bucket = static_cast<AActor*>(Object)->StaticMeshInstance ? &Unknown38[CM_StaticMeshInstance] : &Unknown38[CM_Actor];
        else
            Bucket = &Unknown38[CM_MiscObject];
        AddMem(*Bucket, ObjectMem(Ar));
    }

    // 0x00092712 and 0x000253aa: the name table and the object arrays
    FArchiveCountMem Tables;
    GObjObjects.CountBytes(Tables);
    GObjLoaded.CountBytes(Tables);
    GObjLoaders.CountBytes(Tables);
    GObjAvailable.CountBytes(Tables);
    GObjRoot.CountBytes(Tables);
    Unknown38[CM_MiscObject].Budget += Tables.Total.Max;
    Unknown38[CM_MiscObject].Unknown8 += Tables.Total.Slack - Tables.Total.Max;
    Unknown19C.Budget += Tables.Total.Slack - Tables.Total.Max;

    const INT Rest = Unknown4[1] - static_cast<INT>(Objects.Find('R').Max) - Unknown118[EM_File].Budget - Unknown38[CM_StaticMeshKarma].Budget
        - static_cast<INT>(Objects.Total.Slack) - Unknown118[EM_Karma].Budget - static_cast<INT>(Tables.Total.Slack) - MemStackMem + static_cast<INT>(RenderMem.Max);
    Unknown118[EM_MiscEngine] = { Rest, 0, 0, 0 };
    Unknown118[EM_Rendering].Budget += MemStackMem;
    Unknown118[EM_File].Budget += ResourceMem.Max;
    Unknown118[EM_File].Unknown8 += ResourceMem.Slack - ResourceMem.Max;
    UpdateMemTotals();
    return 1;
}

// 0x0016ae16
void FEngineMemStats::SaveRow(FArchive& Ar) const
{
    const INT Values[] = {
        TotalMemory, Unknown28.Budget,
        Unknown38[CM_Texture].Budget, Unknown38[CM_StaticMesh].Budget, Unknown38[CM_StaticMeshInstance].Budget, Unknown38[CM_StaticMeshKarma].Budget,
        Unknown38[CM_SkeletalMesh].Budget, Unknown38[CM_Animation].Budget, Unknown38[CM_BSP].Budget, Unknown38[CM_Terrain].Budget, Unknown38[CM_Particle].Budget,
        Unknown38[CM_Sound].Budget, Unknown38[CM_Actor].Budget, Unknown38[CM_UI].Budget, Unknown38[CM_MiscObject].Budget,
        Unknown108.Budget, Unknown118[EM_Executable].Budget, Unknown118[EM_Rendering].Budget, Unknown118[EM_Audio].Budget, Unknown118[EM_Script].Budget,
        Unknown118[EM_Karma].Budget, Unknown118[EM_File].Budget, Unknown118[EM_Network].Budget, Unknown118[EM_MiscEngine].Budget,
        Unknown198, Unknown1B0, Unknown19C.Budget, Unknown1AC,
    };
    FString Row;
    for (INT Value : Values)
        Row += FString::Printf(TEXT("%.3f,"), static_cast<DOUBLE>(static_cast<FLOAT>(Value) * 9.5367431640625e-07f));
    Ar.SerializeText(Row);
}

// 0x0016bb81
static void SaveMemReport(FEngineMemStats& Current, const FString& MapName, const FString& Label, const FEngineMemStats& Budget)
{
    const FString Filename = (GOutDir * *MapName) + TEXT("_mem_") + FString::Printf(TEXT("%d"), ENGINE_BUILD) + TEXT(".csv");
    const INT Size = GFileManager->FileSize(*Filename);
    // 0x10 appends
    FArchive* Ar = GFileManager->CreateFileWriter(*Filename, 0x10, GLogDetail);
    if (!Ar)
        return;
    if (Size < 1)
    {
        GStats.SaveContextHeader(*Ar);
        Ar->SerializeText(TEXT("TOTAL,CONTENT,Texture,StaticMesh,StaticMeshInst,StaticMeshKarma,SkeletalMesh,Animation,BSP,Terrain,Particle,Sound,Actor,UI,Misc Object,ENGINE,Executable,Rendering,Audio,Script,Karma,File,Net,Misc Engine,SYSTEM,Misc OS,Mem Overhead,Mem Freed"));
        Ar->SerializeText(TEXT("\r\n"));
        GStats.SaveContextData(*Ar, FString(TEXT("BUDGET")));
        Budget.SaveRow(*Ar);
        Ar->SerializeText(TEXT("\r\n"));
    }
    GStats.SaveContextData(*Ar, Label);
    Current.SaveRow(*Ar);
    Ar->SerializeText(TEXT("\r\n"));
    delete Ar;
}

// 0x0016bd9d
void FEngineStats::SaveMem(const FString& MapName, const FString& Label)
{
    CurrentMem.Update(1);
    SaveMemReport(CurrentMem, MapName, Label, Unknown1598);
}

// ---------------------------------------------------------------------------------------------- feedback

namespace
{
    // the engine's warning device while it runs: passes everything on to the previous GWarn and moves the
    // loading bar during slow tasks. its real name is not known.
    class FEngineFeedbackContext : public FFeedbackContext
    {
    public:
        // 0x0011e6bd
        explicit FEngineFeedbackContext(UGameEngine* InEngine)
            : Engine(InEngine), Previous(GWarn), SlowTaskCount(0), LastUpdateTime(0.f), ProgressStart(0.f), ProgressEnd(1.f), ShowStatus(0)
        {
            GWarn = this;
        }

        // 0x0011e70b
        void Serialize(const TCHAR* Text, EName Event) override
        {
            Previous->Serialize(Text, Event);
        }

        // 0x0011f4eb
        void BeginSlowTask(const TCHAR* InTask, UBOOL StatusWindow) override
        {
            Previous->BeginSlowTask(InTask, StatusWindow);
            if (SlowTaskCount++ == 0)
            {
                ShowStatus = StatusWindow != 0;
                Task = InTask;
                Engine->LoadProgressFraction = 0.f;
                ProgressStart = 0.f;
                ProgressEnd = 1.f;
                if (StatusWindow)
                    Engine->UpdateProgress();
                LastUpdateTime = static_cast<FLOAT>(appSeconds());
            }
        }

        // 0x0011e712
        void EndSlowTask() override
        {
            Previous->EndSlowTask();
            if (--SlowTaskCount == 0)
            {
                Engine->LoadProgressFraction = 1.f;
                ProgressStart = 0.f;
                ProgressEnd = 1.f;
                if (ShowStatus)
                    Engine->UpdateProgress();
            }
        }

        // 0x0011e75e. updates at most ten times a second and passes on the task name, not the message.
        UBOOL StatusUpdatef(INT Numerator, INT Denominator, const TCHAR* Fmt, ...) override
        {
            if (appSeconds() <= LastUpdateTime + 0.1f)
                return 0;
            SetProgress(Denominator ? static_cast<FLOAT>(Numerator) / static_cast<FLOAT>(Denominator) : 0.f);
            return Previous->StatusUpdatef(Numerator, Denominator, *Task);
        }

        // 0x0011e818
        void SetProgressRange(FLOAT Start, FLOAT End) override
        {
            if (SlowTaskCount != 1)
                return;
            if (Start < 0.f)
            {
                ProgressStart = ProgressEnd;
                ProgressEnd = (1.f - ProgressEnd) * End + ProgressEnd;
            }
            else
            {
                ProgressStart = Start;
                ProgressEnd = End;
            }
            if (appSeconds() > LastUpdateTime + 0.1f)
                SetProgress(0.f);
        }

    private:
        // 0x0011e7d4
        void SetProgress(FLOAT Fraction)
        {
            const FLOAT Progress = (ProgressEnd - ProgressStart) * Fraction + ProgressStart;
            if (Progress > Engine->LoadProgressFraction)
            {
                Engine->LoadProgressFraction = Progress;
                Engine->UpdateProgress();
                ShowStatus = 1;
                LastUpdateTime = static_cast<FLOAT>(appSeconds());
            }
        }

        UGameEngine*      Engine;
        FFeedbackContext* Previous;
        FString           Task;
        INT               SlowTaskCount;
        FLOAT             LastUpdateTime;
        FLOAT             ProgressStart;
        FLOAT             ProgressEnd;
        UBOOL             ShowStatus;
    };
}

// ---------------------------------------------------------------------------------------------- game engine

// 0x0012227e. without a client (the SERVER parameter) there is no viewport, sound or entry map.
void UGameEngine::Destroy()
{
    if (GLevel)
    {
        if (bAutoSaveStats)
        {
            const FString Position(TEXT(",,,,"));
            const FString Label(TEXT("ENDLEVEL"));
            const FString MapName(GLevel->GetOutermostPackage()->GetName());
            GStats.SaveStatsToFile(MapName, Label, Position);
        }
        GStats.SaveHistoryToFile(FString(GLevel->GetOutermostPackage()->GetName()), FString(TEXT("ENDGAME")));
    }
    if (GPendingLevel)
        CancelPending();
    GLevel = nullptr;
    GLog->Logf(NAME_Exit, TEXT("Game engine shut down"));
    KSetGameEnding();
    KTermGameKarma();
    Super::Destroy();
}

void UGameEngine::MouseDelta(UViewport* Viewport, DWORD Buttons, FLOAT DX, FLOAT DY)
{
    // 8 is the first button down, 0x10 the last one up
    if ((Buttons & 8) && Client && Client->Viewports.Num() == 1 && GLevel && !Client->Viewports[0]->IsFullscreen()
        && !GLevel->IsPaused() && !Viewport->bShowWindowsMouse)
    {
        Viewport->SetMouseCapture(1, 1, 1);
    }
    else if ((Buttons & 0x10) && Client && !Client->CaptureMouse)
    {
        Viewport->SetMouseCapture(0, 0, 0);
    }
}

void UGameEngine::SetAttractTiming(FLOAT InTimeUntilExit, FLOAT InInitialAttractTime, UBOOL bInExitDuringMovie)
{
    TimeUntilExit = InTimeUntilExit;
    InitialAttractTime = InInitialAttractTime;
    ExitDuringMovie = bInExitDuringMovie & 1;
}

UBOOL UGameEngine::CanDisplayError()
{
    return Client && Client->Viewports.Num() > 0;
}

UGameEngine::UGameEngine()
{
    ExitDuringMovie = 0;
    TimeUntilExit = 0.f;
    InitialAttractTime = 0.f;
}

void UGameEngine::Init()
{
    Super::Init();

    // the script of every native class not loaded from a package yet
    UObject::BeginLoad(TEXT("native classes"));
    for (INT i = 0; i < GObjObjects.Num(); i++)
    {
        UClass* Class = Cast<UClass>(GObjObjects[i]);
        if (Class && !Class->GetLinker() && !(Class->ClassFlags & CLASS_NoAutoLoad))
            StaticLoadObject(UClass::StaticClass(), Class->GetOuter(), Class->GetName(), nullptr, LOAD_NoThrow | LOAD_Unknown2, nullptr);
    }
    UObject::EndLoad();

    new FEngineFeedbackContext(this);
    GLevel = nullptr;
    // pc (engine 0x1041ba6e): the cache's stale files go; the xbox has no such cache
    appCleanFileCache();
    if (GIsClient)
    {
        // the viewport manager, the renderer, the cubemap manager and the profiles
        UClass* ClientClass = StaticLoadClass(UClient::StaticClass(), nullptr, TEXT("ini:Engine.Engine.ViewportManager"), nullptr, LOAD_NoFail, nullptr);
        Client = static_cast<UClient*>(StaticConstructObject(ClientClass));
        Client->Init(this);
        UClass* RenDevClass = StaticLoadClass(URenderDevice::StaticClass(), nullptr, TEXT("ini:Engine.Engine.RenderDevice"), nullptr, LOAD_NoFail, nullptr);
        GRenDev = static_cast<URenderDevice*>(StaticConstructObject(RenDevClass));
        GRenDev->Init();
        GCubemapManager = new(GetTransientPackage(), FName(TEXT("CubemapManager"), FNAME_Add), RF_Native | RF_Public) UCubemapManager;
        FProfileManager* Profiles = new FProfileManager;
        Profiles->Init(Client, ProfilePrefix);
    }

    KInitGameKarma();
    bCheatProtection = !ParseParam(appCmdLine(), TEXT("nocheat"));
    if (!bCheatProtection)
        GWarn->Logf(TEXT("Cheat protection disabled"));
    if (Client)
    {
        // the entry level, and a controller for the loading screens at its loading view
        // both builds load the entry map directly (slot 0x100), not through Browse
        FString Error;
        if (!LoadMap(FURL(TEXT("Entry")), nullptr, nullptr, Error, 0))
            GError->Logf(LocalizeError(TEXT("FailedBrowse"), TEXT("Engine")), TEXT("Entry"), *Error);
        if (!LevelLoadingController)
        {
            ALevelLoadingView* View = nullptr;
            for (INT i = 0; i < GObjObjects.Num() && !View; i++)
                View = Cast<ALevelLoadingView>(GObjObjects[i]);
            const FVector Location = View ? View->Location : FVector(0, 0, 0);
            const FRotator Rotation = View ? View->Rotation : FRotator(0, 0, 0);
            LevelLoadingController = static_cast<APlayerController*>(GLevel->SpawnActor(APlayerController::StaticClass(), NAME_None, Location, Rotation));
        }
    }

    FURL DefaultURL(nullptr);
    DefaultURL.LoadURLConfig(TEXT("DefaultPlayer"), TEXT("User"));
    LastURL = DefaultURL;

    // the level to start in: the ini's AutoLevel, or the first word of the command line
    FString AutoLevel;
    GConfig->GetString(TEXT("Engine.GameEngine"), TEXT("AutoLevel"), AutoLevel);
    TCHAR Parm[4096] = TEXT("");
    const TCHAR* Tmp = appCmdLine();
    if (ParseToken(Tmp, Parm, ARRAY_COUNT(Parm), 0) && (appStricmp(Parm, TEXT("SERVER")) != 0 || ParseToken(Tmp, Parm, ARRAY_COUNT(Parm), 0)) && Parm[0] != '-')
        AutoLevel = Parm;
    else
        Parm[0] = 0;
    if (Client)
    {
        // the input system, the interaction master, the first viewport with its console, the sound, and the
        // player's controller in the entry level
        UInput::StaticInitInput();
        UClass* MasterClass = StaticLoadClass(UInteractionMaster::StaticClass(), nullptr, TEXT("engine.InteractionMaster"), nullptr, LOAD_NoFail, nullptr);
        Client->InteractionMaster = static_cast<UInteractionMaster*>(StaticConstructObject(MasterClass));
        Client->InteractionMaster->Client = Client;
        UViewport* Viewport = Client->NewViewport(NAME_None);
        UInteraction* Console = Client->InteractionMaster->eventAddInteraction(TEXT("ini:Engine.Engine.Console"), Viewport);
        if (Console)
            Client->InteractionMaster->Console = Console;
        Console->ViewportOwner = Viewport;
        Viewport->Console = Cast<UConsole>(Console);
        InitAudio();
        FString Error;
        if (!GLevel->SpawnPlayActor(Viewport, 2 /* ROLE_SimulatedProxy */, DefaultURL, Error))
            GError->Logf(TEXT("%s"), *Error);
        // both builds start the audio on the viewport here (slot 0x8c)
        if (Audio)
            Audio->Start(Viewport);
        Viewport->Input->Init(Viewport);
        Viewport->OpenWindow(0, 0, -1, -1, -1, -1);
        GLevel->DetailChange(Viewport->RenDev->SuperHighDetailActors ? 2 : Viewport->RenDev->HighDetailActors != 0);
    }

    GEntry = GLevel;
    static FName NAME_InitLevelLoadingInfo(TEXT("InitLevelLoadingInfo"), FNAME_Intrinsic);
    ProcessEvent(FindFunctionChecked(NAME_InitLevelLoadingInfo), nullptr);
    GLog->Logf(NAME_Init, TEXT("Game engine init time: %f seconds total, %f app"), appSeconds(), appSeconds());
    // both builds log the file manager's stats here, and reset them
    GLog->Logf(TEXT("Game init load stats: %s"), *GFileManager->GetFileStats(1).Describe());
    GEngineStats.Init();

    // with linear saving on, the entry map is saved for linear loading the first time
    const FString EntryPath = FString(TEXT("../LinearMaps/Entry.")) + *FURL::DefaultMapExt;
    if (GSys->bLinearSave && GFileManager->FileSize(*EntryPath) <= 0)
    {
        GFileManager->MakeDirectory(TEXT("../LinearMaps"));
        // port: no particle update may be running while the level is written
        PortJoinParticles();
        UObject::SavePackage(GEntry->GetOuter(), nullptr, 0, *EntryPath, GWarn, GLevel->GetLinker(), 0x20, 0);
        UObject::LoadPackage(GEntry->GetOuter(), nullptr, 0);
    }

    for (INT i = 0; i < GObjObjects.Num(); i++)
    {
        if (GObjObjects[i])
            GObjObjects[i]->SetFlags(RF_Marked);
    }
    if (Client)
    {
        // input recorded to or played back from a replay; a replay starts in its own level
        UViewport* Viewport = Client->Viewports[0];
        FString ReplayName;
        if ((Parse(appCmdLine(), TEXT("-RECORD="), ReplayName) || GConfig->GetString(TEXT("Engine.GameEngine"), TEXT("AutoRecord"), ReplayName)) && ReplayName.Len())
        {
            Viewport->Input->Replay.Start(*ReplayName, 1, *AutoLevel, *GLog);
        }
        else if ((Parse(appCmdLine(), TEXT("-REPLAY="), ReplayName) || GConfig->GetString(TEXT("Engine.GameEngine"), TEXT("AutoReplay"), ReplayName))
            && ReplayName.Len() && Viewport->Input->Replay.Play(*ReplayName, *GLog))
        {
            AutoLevel = Viewport->Input->Replay.MapName;
        }

        // without a level to start in, the front end's menu instead
        UBOOL bBrowse = 1;
        if (InitialMenuClass != TEXT("") && !AutoLevel.Len())
        {
            if (bUseXInterface && Viewport->Actor && GUseFrontEnd)
                Viewport->Actor->eventClientOpenXMenu(InitialMenuClass, 0, FString(TEXT("")), FString(TEXT("")));
            bBrowse = 0;
        }
        UPlayer* Player = Viewport->Actor->Player;
        if (Player && Player->Console)
            Player->Console->bUIEnabled = GUseFrontEnd;
        if (!bBrowse)
            return;
    }

    // browse to the start level, then to the local map if that fails
    ULevel* Entry = GEntry;
    GEntry = GLevel;
    GLevel = Entry;
    FURL URL(&DefaultURL, *AutoLevel, TRAVEL_Partial);
    if (!URL.Valid)
        appErrorf(LocalizeError(TEXT("InvalidUrl"), TEXT("Engine")), *AutoLevel);
    FString Error;
    if (!Browse(URL, nullptr, Error))
    {
        if (FURL::DefaultLocalMap != AutoLevel && Browse(FURL(&DefaultURL, *FURL::DefaultLocalMap, TRAVEL_Partial), nullptr, Error))
            return;
        appErrorf(LocalizeError(TEXT("FailedBrowse"), TEXT("Engine")), *AutoLevel, *Error);
    }
}

// 0x00121d03
void UGameEngine::SetProgress(const TCHAR* Str1, const TCHAR* Str2, FLOAT Seconds)
{
    // only shows anything in a client's viewport
    if (!Client || !Client->Viewports.Num())
        return;
    APlayerController* Actor = Client->Viewports[0]->Actor;
    if (Seconds == -1.f && Actor->myHUD)
        Actor->myHUD->eventShowUpgradeMenu();
    Actor->eventSetProgressMessage(0, Str1, FColor(255, 255, 255, 255));
    Actor->eventSetProgressMessage(1, Str2, FColor(255, 255, 255, 255));
    Actor->eventSetProgressTime(Seconds);
}

// 0x0011f0ff
static void SpawnViewportActors(UClient* Client, ULevel* Level, const FURL& URL)
{
    for (INT i = 0; i < Client->Viewports.Num(); i++)
    {
        UViewport* Viewport = Client->Viewports[i];
        FString Error;
        GLog->Logf(NAME_Log, TEXT("Spawning new actor for Viewport %s"), Viewport->GetName());
        if (!Level->SpawnPlayActor(Viewport, 2, URL, Error))
            GError->Logf(TEXT("%s"), *Error);
    }
}

// 0x00122c5b
// closes the control channel of a driver's server connection and sends what is queued
static void CloseServerConnection(UNetDriver* Driver)
{
    if (Driver && Driver->ServerConnection && Driver->ServerConnection->Channels[0])
    {
        Driver->ServerConnection->Channels[0]->Close();
        Driver->ServerConnection->FlushNet();
    }
}

INT UGameEngine::Browse(const FURL& InURL, const TMap<FString, FString>* TravelInfo, FString& Error)
{
    Error = TEXT("");
    FURL URL(InURL);
    if (Audio)
        Audio->LeaveVoiceChat();

    // a .unreal file names the server to link to
    const TCHAR* Map = *URL.Map;
    const INT Tail = appStrlen(Map) - appStrlen(TEXT(".unreal"));
    const TCHAR* Extension = appStrstr(Map, TEXT(".unreal"));
    if (Extension && Extension - Map == Tail)
    {
        GLog->Logf(TEXT("Link: %s"), *URL.Map);
        FString NewURL;
        if (!GConfig->GetString(TEXT("Link"), TEXT("Server"), NewURL, *URL.Map))
        {
            Error = FString::Printf(LocalizeError(TEXT("InvalidLink"), TEXT("Engine")), *URL.Map);
            return 0;
        }
        URL = FURL(nullptr, *NewURL, TRAVEL_Absolute);
    }

    GLog->Logf(TEXT("Browse: %s %s"), *URL.String(), appTimestamp(1, 1));
    if (!URL.Valid)
    {
        Error = FString::Printf(LocalizeError(TEXT("InvalidUrl"), TEXT("Engine")), *URL.String());
        return 0;
    }
    if (URL.HasOption(TEXT("failed")) || URL.HasOption(TEXT("entry")))
    {
        GLog->Logf(NAME_Log, LocalizeError(TEXT("AbortToEntry"), TEXT("Engine")));
        if (GLevel && GLevel != GEntry)
            UObject::ResetLoaders(GLevel->GetOuter(), 1, 0);
        NotifyLevelChange();
        GLevel = GEntry;
        GLevel->GetLevelInfo()->LevelAction = 0;
        SpawnViewportActors(Client, GLevel, URL);
        if (Audio)
            Audio->Stop();
        if (URL.HasOption(TEXT("failed")) && !GPendingLevel)
            SetProgress(LocalizeError(TEXT("ConnectionFailed"), TEXT("Engine")), TEXT(""), 6.f);
        return 1;
    }
    if (URL.HasOption(TEXT("restart")))
    {
        URL = LastURL;
    }
    else if (const TCHAR* Load = URL.GetOption(TEXT("load="), nullptr))
    {
        FString Container;
        Client->GetSaveContainer(FString(Load), Container);
        FString Path = GSys->SavePath;
        Path *= *Container;
        Path *= Load;
        Path += TEXT(".cts?load");
        FString LoadError;
        if (!LoadMap(FURL(&LastURL, *Path, TRAVEL_Partial), nullptr, nullptr, LoadError, 1))
            return 0;
        LastURL = GLevel->URL;
        return 1;
    }

    if (URL.IsLocalInternal())
    {
        const INT Result = LoadMap(URL, nullptr, TravelInfo, Error, 1) != nullptr;
        // the xbox compares the DedicatedServer option with "true" and drops the result
        (void)(FString(URL.GetOption(TEXT("DedicatedServer="), TEXT(""))) == TEXT("true"));
        return Result;
    }
    if (URL.IsInternal() && GIsClient)
    {
        if (GPendingLevel)
            CancelPending();
        if (UNetDriver::GetNetworkState() == 2)
        {
            APlayerController* Player = Client->Viewports[0]->Actor;
            FString Gamertag = Player->Gamertag;
            if (Gamertag.Len())
            {
                for (TCHAR* Char = const_cast<TCHAR*>(*Gamertag); *Char; Char++)
                {
                    if (*Char == ' ')
                        *Char = '_';
                }
            }
            URL.AddOption(*FString::Printf(TEXT("XGAMERTAG=%s"), *Gamertag));
            URL.AddOption(*FString::Printf(TEXT("XUID=%s"), *Player->xuid));
            URL.AddOption(*FString::Printf(TEXT("SKILL=%d"), Player->Skill));
            GLog->Logf(TEXT("Adding gamertag/xuid to browse URL: %s/%s"), *Gamertag, *Player->xuid);
        }
        GPendingLevel = new (UObject::GetTransientPackage()) UNetPendingLevel(this, URL);
        if (!GPendingLevel->NetDriver)
        {
            SetProgress(TEXT("Networking Failed"), *GPendingLevel->Error, 6.f);
            delete GPendingLevel;
            GPendingLevel = nullptr;
        }
        return 0;
    }
    if (URL.IsInternal())
    {
        Error = LocalizeError(TEXT("ServerOpen"), TEXT("Engine"));
        return 0;
    }
    // pc (engine 0x1041dcf1): other protocols go to the host's browser. the xbox build launches
    // nothing. the port's hook only logs in scripted, offscreen and server runs
    appLaunchURL(*URL.String(), TEXT(""), &Error);
    return 0;
}

// 0x004321d8. whether the last tick was paused or showing the windows cursor.
static UBOOL GUnknown4321D8;

// 0x0011e8aa
static void ExportTravelActor(FOutputDevice& Out, AActor* Actor)
{
    if (!Actor->bTravel)
        return;
    if (Actor->GetFName() == NAME_None || Actor->GetFName() == NAME_InGameTempName)
        Actor->Rename();
    Out.Logf(TEXT("Class=%s Name=%s\r\n{\r\n"), Actor->GetClass()->GetPathName(), Actor->GetName());
    for (TFieldIterator<UProperty> It(Actor->GetClass()); It; ++It)
    {
        UProperty* Prop = *It;
        for (INT Index = 0; Index < Prop->ArrayDim; Index++)
        {
            TCHAR Value[1024];
            if (!(Prop->PropertyFlags & CPF_Travel)
                || !Prop->ExportText(Index, Value, reinterpret_cast<BYTE*>(Actor),
                       reinterpret_cast<BYTE*>(Actor->GetClass()->GetDefaultObject()), 0))
                continue;
            Out.Log(Prop->GetName());
            if (Prop->ArrayDim != 1)
                Out.Logf(TEXT("[%i]"), Index);
            Out.Log(TEXT("="));
            // the xbox logs an actor reference's name and then its exported value as well
            UObjectProperty* Ref = Cast<UObjectProperty>(Prop);
            if (Ref && Ref->PropertyClass->IsChildOf(AActor::StaticClass()))
            {
                UObject* Other = *reinterpret_cast<UObject**>(reinterpret_cast<BYTE*>(Actor) + Prop->Offset + Index * Prop->GetElementSize());
                Out.Logf(TEXT("%s\r\n"), Other ? Other->GetName() : TEXT("None"));
            }
            Out.Logf(TEXT("%s\r\n"), Value);
        }
    }
    Out.Logf(TEXT("}\r\n"));
}

// 0x0011ea8e. names the unnamed actors of the inventory chain, then exports the whole chain.
static void ExportTravelActors(FOutputDevice& Out, AActor* Pawn)
{
    for (AActor* Actor = Pawn; Actor; Actor = Actor->Inventory)
        if (Actor->GetFName() == NAME_None || Actor->GetFName() == NAME_InGameTempName)
            Actor->Rename();
    for (AActor* Actor = Pawn; Actor; Actor = Actor->Inventory)
        ExportTravelActor(Out, Actor);
}

static UConsole* GetViewportConsole(UViewport* Viewport)
{
    if (!Viewport || !Viewport->Actor || !Viewport->Actor->Player)
        return nullptr;
    return Viewport->Actor->Player->Console;
}

void UGameEngine::Tick(FLOAT DeltaSeconds)
{
    FPortZone PortZone(PZ_EngineTick);
    if (Client && !Client->Viewports.Num())
    {
        GLog->Logf(TEXT("All Windows Closed"));
        appRequestExit(0);
        return;
    }
    UViewport* Viewport = Client ? Client->Viewports[0] : nullptr;
    if (Viewport)
    {
        // a paused replay waits for its next frame
        UInput::FInputReplay& Replay = Viewport->Input->Replay;
        if (Replay.bPaused && !Replay.Unknown18)
            return;
        Replay.Sync(DeltaSeconds);
    }

    if (DeltaSeconds < 0.f)
        GError->Logf(TEXT("Negative delta time!"));
    ElapsedInactiveTime += DeltaSeconds;

    // exits after TimeUntilExit seconds of play, counted once the level has run a second or while it is paused
    if (TimeUntilExit > 0.f && !GIsLoadingLevel)
    {
        ALevelInfo* Info = GLevel ? GLevel->GetLevelInfo() : nullptr;
        if (!GLevel || !Info || Info->TimeSeconds >= 1.f || GLevel->IsPaused())
        {
            ElapsedExitTime += DeltaSeconds;
            if ((ExitDuringMovie || (Client && !Client->IsMoviePlaying())) && TimeUntilExit <= ElapsedExitTime)
            {
                if (Client && Client->IsMoviePlaying())
                    Client->StopMovie();
                GIsRequestingExit = 1;
                return;
            }
        }
        else
        {
            ElapsedExitTime = 0.f;
        }
    }

    // opens the pause menu after TimeUntilAutoPause seconds without a menu in a standalone game
    if (TimeUntilAutoPause > 0.f && !GIsLoadingLevel)
    {
        ALevelInfo* Info = GLevel ? GLevel->GetLevelInfo() : nullptr;
        UConsole* Console = GetViewportConsole(Viewport);
        if ((Info && Info->TimeSeconds < 1.f && !GLevel->IsPaused()) || !Info || Info->NetMode != 0 || !Client
            || Client->IsMoviePlaying() || !Console || Console->eventShowingMenu())
        {
            ElapsedAutoPauseTime = 0.f;
        }
        else
        {
            ElapsedAutoPauseTime += DeltaSeconds;
            if (TimeUntilAutoPause <= ElapsedAutoPauseTime)
            {
                Viewport->Actor->eventShowMenu(TEXT(""), TEXT(""), TEXT(""), TEXT(""), TEXT(""));
                ElapsedAutoPauseTime = 0.f;
                return;
            }
        }
    }

    // attract mode: the movie that plays over an idle menu or level
    static UBOOL bMovieWasPlaying = 0; // 0x0047ef4c
    if (Client)
    {
        if (!Client->IsMoviePlaying() && bMovieWasPlaying)
        {
            ALevelInfo* Info = GLevel ? GLevel->GetLevelInfo() : nullptr;
            UPlayer* Player = (Info && Info->LocalPlayerController) ? Info->LocalPlayerController->Player : nullptr;
            if (Player && bUseXInterface && GUseFrontEnd && Player->Console && Player->Console->eventShowingMenu())
            {
                Player->Console->eventRestartMenuBackgroundMusic(0);
            }
            else
            {
                if (Info)
                    Info->Pauser = nullptr;
                if (Audio)
                {
                    if (bMoviePausedLevelSound)
                        Audio->PauseSound(nullptr, nullptr, 0);
                    if (bMoviePausedLevelMusic)
                        Audio->ResumeMusic();
                }
            }
            bMovieWasPlaying = 0;
            ElapsedInactiveAttractTime = 0.f;
            InitialAttractTime = 0.f;
        }
        else if (Client->IsMoviePlaying())
        {
            bMovieWasPlaying = 1;
        }
        else if ((TimeUntilAttractMode > 0.f || InitialAttractTime > 0.f) && !GIsLoadingLevel)
        {
            ALevelInfo* Info = GLevel ? GLevel->GetLevelInfo() : nullptr;
            if (Info && Info->TimeSeconds < 1.f)
            {
                ElapsedInactiveAttractTime = 0.f;
            }
            else if (bAttractDuringLevel || GLevel == GEntry)
            {
                UConsole* Console = GetViewportConsole(Viewport);
                if (!AttractModeMenuClass.Len() || (Console && Console->eventShowingMenuClass(AttractModeMenuClass)))
                {
                    ElapsedInactiveAttractTime += DeltaSeconds;
                    if ((TimeUntilAttractMode > 0.f && TimeUntilAttractMode <= ElapsedInactiveAttractTime)
                        || (InitialAttractTime > 0.f && InitialAttractTime <= ElapsedInactiveAttractTime))
                    {
                        ElapsedInactiveAttractTime = 0.f;
                        InitialAttractTime = 0.f;
                        if (bAttractExitLevel)
                        {
                            if (InitialMenuClass != TEXT("") && bUseXInterface && Viewport->Actor && GUseFrontEnd)
                                Viewport->Actor->eventClientOpenXMenu(InitialMenuClass, 0, TEXT(""), TEXT(""));
                            FString Error;
                            LoadMap(FURL(TEXT("Entry")), nullptr, nullptr, Error, 0);
                        }
                        PlayMovie(*AttractModeMovie, bLoopAttractModeMovie, 1, 1, 1, AttractModeMenuClass.Len() > 0);
                        bMovieWasPlaying = 1;
                    }
                }
            }
        }
    }

    // captures the mouse except while paused or showing the windows cursor
    if (Viewport && GLevel)
    {
        const UBOOL bPaused = GLevel->IsPaused() || Viewport->bShowWindowsMouse;
        if (!bPaused)
        {
            if (GUnknown4321D8 && Client->CaptureMouse)
                Viewport->SetMouseCapture(1, 1, 1);
        }
        else if (!GUnknown4321D8 && !Viewport->IsFullscreen())
        {
            Viewport->SetMouseCapture(0, 0, 0);
        }
        GStats.Unknown0 = !bPaused;
        GUnknown4321D8 = bPaused;
    }
    else
    {
        GUnknown4321D8 = 0;
    }

    UObject::StaticTick();
    GCache.Tick();

    if (GLevel)
    {
        if (Client)
        {
            ALevelInfo* Info = GLevel->GetLevelInfo();
            Info->bDropDetail = DeltaSeconds > 1.f / Clamp(Client->MinDesiredFrameRate, 1.f, 100.f) && !GIsBenchmarking;
            Info->bAggressiveLOD = DeltaSeconds > 1.f / Clamp(Client->MinDesiredFrameRate - 5.f, 1.f, 100.f) && !GIsBenchmarking;
        }
        { FPortZone PortLevel(PZ_LevelTick); GLevel->Tick(LEVELTICK_All, DeltaSeconds); }
    }
    if (Client && Client->Viewports.Num() && Viewport->Actor->XLevel != GLevel)
        Viewport->Actor->XLevel->Tick(LEVELTICK_All, DeltaSeconds);
    if (Client && Client->InteractionMaster)
        Client->InteractionMaster->MasterProcessTick(DeltaSeconds);

    // server travel once the level's switch countdown runs out
    ALevelInfo* Info = GLevel ? GLevel->GetLevelInfo() : nullptr;
    if (Info && Info->NextURL != TEXT(""))
    {
        Info->NextSwitchCountdown -= DeltaSeconds;
        if (Info->NextSwitchCountdown <= 0.f)
        {
            TMap<FString, FString> TravelInfo;
            if (Info->NextURL == TEXT("?RESTART"))
            {
                TravelInfo = GLevel->TravelInfo;
            }
            else if (Info->bNextItems)
            {
                TravelInfo = GLevel->TravelInfo;
                // each player's pawn exports its inventory under the player's name
                for (INT i = 0; i < GLevel->Actors.Num(); i++)
                {
                    APlayerController* PC = Cast<APlayerController>(GLevel->Actors[i]);
                    if (PC && PC->Player && PC->Pawn)
                    {
                        FStringOutputDevice Out(TEXT(""));
                        ExportTravelActors(Out, PC->Pawn);
                        TravelInfo.Set(PC->PlayerReplicationInfo->PlayerName, Out);
                        if (UViewport* TravelViewport = Cast<UViewport>(PC->Player))
                            TravelViewport->TravelURL = TEXT("");
                    }
                }
            }
            const FString URL = Info->NextURL;
            Info->NextURL = TEXT("");
            GLog->Logf(TEXT("Server switch level: %s"), *URL);
            FString Error;
            Browse(FURL(&LastURL, *URL, TRAVEL_Relative), &TravelInfo, Error);
            return;
        }
    }

    UBOOL bTravelled = 0;
    if (Viewport && Viewport->TravelURL != TEXT(""))
    {
        TMap<FString, FString> TravelInfo;
        if (Viewport->TravelURL == TEXT("?RESTART"))
        {
            TravelInfo = GLevel->TravelInfo;
        }
        else if (Viewport->bTravelItems)
        {
            const FString& PlayerName = Viewport->Actor->PlayerReplicationInfo->PlayerName;
            GLog->Logf(TEXT("Export travel for: %s"), *PlayerName);
            FStringOutputDevice Out(TEXT(""));
            ExportTravelActors(Out, Viewport->Actor->Pawn);
            TravelInfo.Set(PlayerName, Out);
        }
        FString Error;
        Browse(FURL(&LastURL, *Viewport->TravelURL, static_cast<ETravelType>(Viewport->TravelType)), &TravelInfo, Error);
        Viewport->TravelURL = TEXT("");
        bTravelled = 1;
    }

    if (!bTravelled)
    {
        if (GPendingLevel)
        {
            GPendingLevel->Tick(DeltaSeconds);
            if (!(GPendingLevel->Error == TEXT("")))
            {
                SetProgress(LocalizeError(TEXT("ConnectionFailed"), TEXT("Engine")), *GPendingLevel->Error, 4.f);
                GLog->Logf(NAME_DevNet, LocalizeError(TEXT("Pending"), TEXT("Engine")), *GPendingLevel->URL.String(), *GPendingLevel->Error);
                delete GPendingLevel;
                GPendingLevel = nullptr;
            }
            else if (GPendingLevel->Success && !GPendingLevel->FilesNeeded && !GPendingLevel->SentJoin)
            {
                FString Error;
                LoadMap(GPendingLevel->URL, GPendingLevel, nullptr, Error, 1);
                if (Error == TEXT(""))
                {
                    if (!GPendingLevel->LonePlayer)
                    {
                        GLevel->GetLevelInfo()->LevelAction = 3;
                        GEntry->GetLevelInfo()->LevelAction = 3;
                        if (Client)
                            Client->Tick();
                        GPendingLevel->SendJoin();
                        GPendingLevel->NetDriver = nullptr;
                        GPendingLevel->DemoRecDriver = nullptr;
                    }
                }
                else
                {
                    SetProgress(LocalizeError(TEXT("ConnectionFailed"), TEXT("Engine")), *Error, 4.f);
                }
                delete GPendingLevel;
                GPendingLevel = nullptr;
            }
        }
        if (Client)
        {
            FPortZone PortClient(PZ_ClientTick);
            Client->Tick();
        }
    }

    // the xbox also ticks an object at 0x00459600 here; nothing ever sets it. the pc's is GWindowManager, set only
    // by the editor's windows.
    GStats.Tick();
    // both builds work in double: the cycle count times the double GSecondsPerCycle, rounded to a float at the end
    CurrentTickRate = static_cast<FLOAT>(1.0 / (static_cast<DOUBLE>(FStatRecord::Main().Pad1) * GSecondsPerCycle));

    if (Viewport && Viewport->Input->Replay.Ar && !Viewport->Input->Replay.bRecording)
    {
        INT Event[3];
        while (Viewport->Input->Replay.ReadEvent(Event, 1))
            InputEvent(Viewport, Event[1], Event[0], *reinterpret_cast<FLOAT*>(&Event[2]));
    }

    // a pad pulled out brings up the disconnect menu, unless a menu that can't be interrupted is up.
    // pc (engine 0x10420d90): has none of this; the port's CheckPad is always true, so it never runs.
    if (Client)
    {
        static const TCHAR* const Uninterruptible[] = { TEXT("MenuMatchMakingQuery"), TEXT("MenuWarningTransition"), TEXT("MenuLoadingProfile"),
            TEXT("CTSavingMenu"), TEXT("CTSavingSettingsMenu"), TEXT("CTControllerDisconnect") };
        for (INT i = 0; i < Client->Viewports.Num(); i++)
        {
            UViewport* PadViewport = Client->Viewports[i];
            if (PadViewport->CheckPad())
                continue;
            UConsole* Console = PadViewport->Actor->Player->Console;
            const FString MainMenu = InitialMenuClass.Right(InitialMenuClass.Len() - InitialMenuClass.InStr(TEXT("."), 1) - 1);
            FString MenuName;
            if (Console->CurMenu)
                MenuName = Console->CurMenu->GetClass()->GetName();
            if (MenuName != TEXT("") && MenuName == MainMenu)
                continue;
            UBOOL bShow = 1;
            for (INT j = 0; j < ARRAY_COUNT(Uninterruptible) && bShow; j++)
                bShow = MenuName != Uninterruptible[j];
            if (!bShow)
                continue;
            if (Client->IsMoviePlaying())
                Client->StopMovie();
            PadViewport->Actor->eventClientShowSingularMenu(TEXT("XInterfaceCTMenus.CTControllerDisconnect"),
                FString::Printf(TEXT("%i"), PadViewport->GamePadIndex + 1));
        }
    }

    GFrameCounter++;
}

// 0x00121dc5
void UGameEngine::SaveGame(const TCHAR* Name)
{
    FString Container;
    if (!Client->CreateSaveContainer(FString(Name), Container))
        return;
    FString Path = GSys->SavePath;
    Path *= *Container;
    Path *= Name;
    Path += TEXT(".cts");

    ALevelInfo* Info = GLevel->GetLevelInfo();
    Info->LevelAction = 2;
    GPeriodicCallbacks.Tick();
    GLevel->CleanupDestroyed(1);
    // port: no particle update may be running while the level is written
    PortJoinParticles();
    UObject::SavePackage(GLevel->GetOuter(), GLevel, 0, *Path, GWarn, nullptr, 0x40, Client->GetSaveGamePadSize());
    for (INT i = 0; i < GLevel->Actors.Num(); i++)
    {
        if (AMover* Mover = Cast<AMover>(GLevel->Actors[i]))
            Mover->SavedPos = FVector(-1.f, -1.f, -1.f);
    }
    Info->LevelAction = 0;
    GCache.Flush(0, 0xffffffff, 0);
}

UBOOL UGameEngine::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
    const TCHAR* Str = Cmd;
    if (ParseCommand(&Str, TEXT("OPEN")))
    {
        FString Error;
        // the client travels its first viewport
        if (Client && Client->Viewports.Num())
            SetClientTravel(Client->Viewports[0], Str, 0, TRAVEL_Partial);
        else if (!Browse(FURL(&LastURL, Str, TRAVEL_Partial), nullptr, Error) && Error != TEXT(""))
            Ar.Logf(TEXT("Open failed: %s"), *Error);
    }
    else if (ParseCommand(&Str, TEXT("START")))
    {
        FString Error;
        if (Client && Client->Viewports.Num())
            SetClientTravel(Client->Viewports[0], Str, 0, TRAVEL_Absolute);
        else if (!Browse(FURL(&LastURL, Str, TRAVEL_Absolute), nullptr, Error) && Error != TEXT(""))
            Ar.Logf(TEXT("Start failed: %s"), *Error);
    }
    else if (ParseCommand(&Str, TEXT("SERVERTRAVEL")) && GIsServer && !GIsClient)
    {
        GLevel->GetLevelInfo()->eventServerTravel(FString(Str), 0);
    }
    else if (ParseCommand(&Str, TEXT("GAMELOG")))
    {
        // the rest goes to the client console's menu as HandleGameLog
        if (GLevel->IsDedicatedServer() && Client && Client->Viewports.Num())
        {
            UViewport* Viewport = Client->Viewports[0];
            UConsole* Console = (Viewport->Actor && Viewport->Actor->Player) ? Cast<UConsole>(Viewport->Actor->Player->Console) : nullptr;
            UObject* Menu = Console ? Console->CurMenu : nullptr;
            UFunction* Function = Menu ? Menu->FindFunctionGlobal(FName(TEXT("HandleGameLog"), FNAME_Add)) : nullptr;
            if (Function)
            {
                FString Parms(Cmd + appStrlen(TEXT("GAMELOG ")));
                Menu->ProcessEvent(Function, &Parms, nullptr);
            }
        }
    }
    else if (ParseCommand(&Str, TEXT("GET_HOST_DETAILS")))
    {
        if (GLevel->IsDedicatedServer())
        {
            ALevelInfo* Info = GLevel->GetLevelInfo();
            Ar.Logf(TEXT("%s - %s"), *Info->Game->GameName, *Info->Title);
        }
    }
    else if (ParseCommand(&Str, TEXT("GET_HOST_PLAYER_COUNT")))
    {
        if (GLevel->IsDedicatedServer())
            Ar.Logf(TEXT("%d"), GLevel->GetLevelInfo()->Game->NumPlayers);
    }
    else if (ParseCommand(&Str, TEXT("GET_HOST_PLAYER_MAX")))
    {
        if (GLevel->IsDedicatedServer())
            Ar.Logf(TEXT("%d"), GLevel->GetLevelInfo()->Game->MaxPlayers);
    }
    else if (GIsServer && !GIsClient && ParseCommand(&Str, TEXT("SAY")))
    {
        GLevel->GetLevelInfo()->Game->eventBroadcast(nullptr, FString(Str), NAME_None);
    }
    else if (ParseCommand(&Str, TEXT("DISCONNECT")))
    {
        FString Error;
        // the client goes back to the menu named by the defaults' DisconnectMenuClass and drops its connections
        if (Client && Client->Viewports.Num())
        {
            UGameEngine* Defaults = static_cast<UGameEngine*>(GetClass()->GetDefaultObject());
            FString URL;
            if (!Defaults->DisconnectMenuClass.Len())
            {
                URL = FURL::DefaultLocalMap;
            }
            else
            {
                URL = FString::Printf(TEXT("Entry.ctm?MENU=%s?MENUARGS=\"%s\""), *Defaults->DisconnectMenuClass, *Defaults->DisconnectMenuArgs);
                Defaults->DisconnectMenuClass = TEXT("");
                Defaults->DisconnectMenuArgs = TEXT("");
                Defaults->SaveConfig();
            }
            // closes the control channels of both server connections. both builds then delete a pending level
            // whose connection had a control channel.
            if (GLevel && GLevel->NetDriver && GLevel->NetDriver->ServerConnection)
                CloseServerConnection(GLevel->NetDriver);
            if (GPendingLevel && GPendingLevel->NetDriver && GPendingLevel->NetDriver->ServerConnection
                && GPendingLevel->NetDriver->ServerConnection->Channels[0])
            {
                CloseServerConnection(GPendingLevel->NetDriver);
                delete GPendingLevel;
                GPendingLevel = nullptr;
            }
            Client->Exec(TEXT("XLIVE DISCONNECT"), *GLog);
            SetClientTravel(Client->Viewports[0], *URL, 0, TRAVEL_Absolute);
            // both builds clear the entry level's travel url
            GEntry->GetLevelInfo()->NextURL = TEXT("");
        }
        else if (!Browse(FURL(&LastURL, TEXT("?closed?Menu=XInterfaceCommon.MenuConnectionFailed"), TRAVEL_Absolute), nullptr, Error) && Error != TEXT(""))
            Ar.Logf(TEXT("Disconnect failed: %s"), *Error);
    }
    else if (ParseCommand(&Str, TEXT("RECONNECT")))
    {
        FString Error;
        if (Client && Client->Viewports.Num())
            SetClientTravel(Client->Viewports[0], *LastURL.String(), 0, TRAVEL_Absolute);
        else if (!Browse(FURL(LastURL), nullptr, Error) && Error != TEXT(""))
            Ar.Logf(TEXT("Reconnect failed: %s"), *Error);
    }
    else if (ParseCommand(&Cmd, TEXT("EXIT")) || ParseCommand(&Cmd, TEXT("QUIT")))
    {
        // closes the control channels of the level's and the pending level's server connections first
        if (GLevel && GLevel->NetDriver && GLevel->NetDriver->ServerConnection)
            CloseServerConnection(GLevel->NetDriver);
        if (GPendingLevel)
            CloseServerConnection(GPendingLevel->NetDriver);
        Ar.Log(TEXT("Closing by request"));
        appRequestExit(0);
    }
    else if (ParseCommand(&Str, TEXT("GETCURRENTTICKRATE")))
    {
        Ar.Logf(TEXT("%f"), CurrentTickRate);
    }
    else if (ParseCommand(&Str, TEXT("GETMAXTICKRATE")))
    {
        Ar.Logf(TEXT("%f"), GetMaxTickRate());
    }
    else if (ParseCommand(&Str, TEXT("SAVEGAME")))
    {
        // saves when the first viewport's pawn is alive in a standalone game. the xbox reads the client unchecked.
        if (Client && Client->Viewports.Num())
        {
            APawn* Pawn = Client->Viewports[0]->Actor->Pawn;
            if (Pawn && Pawn->Health > 0.f && GLevel && GLevel->GetLevelInfo()->NetMode == 0)
                SaveGame(Str);
        }
    }
    else if (ParseCommand(&Cmd, TEXT("CANCEL")))
    {
        static UBOOL InCancel = 0;
        if (!InCancel)
        {
            InCancel = 1;
            if (GPendingLevel)
            {
                if (GPendingLevel->TrySkipFile())
                {
                    InCancel = 0;
                    return 1;
                }
                SetProgress(LocalizeProgress(TEXT("CancelledConnect"), TEXT("Engine")), TEXT(""), 2.f);
            }
            else
                SetProgress(TEXT(""), TEXT(""), 0.f);
            CancelPending();
            InCancel = 0;
        }
    }
    else if (ParseCommand(&Cmd, TEXT("SOUND_REBOOT")))
    {
        // recreates the audio subsystem on the same viewport
        if (Audio)
        {
            UViewport* AudioViewport = Audio->Viewport;
            Audio->Stop();
            delete Audio;
            InitAudio();
            if (Audio)
                Audio->Start(AudioViewport);
        }
    }
    else if (GLevel && ParseCommand(&Cmd, TEXT("DUMPMEM")))
    {
        const FString Label(*Cmd ? Cmd : TEXT("MANUAL"));
        const FString MapName(GLevel->GetOutermostPackage()->GetName());
        GEngineStats.SaveMem(MapName, Label);
    }
    else if (GLevel && ParseCommand(&Cmd, TEXT("DUMPTIME")))
    {
        // the first viewport's location and view rotation
        FString Position;
        if (Client && Client->Viewports.Num() && Client->Viewports[0]->Actor)
        {
            APlayerController* Controller = Client->Viewports[0]->Actor;
            AActor* Viewer = Controller->Pawn ? static_cast<AActor*>(Controller->Pawn) : Controller;
            const FLOAT RotationToDegrees = 360.f / 65536.f;
            Position = FString::Printf(TEXT("%.0f,%.0f,%.0f,%.0f,%.0f"), Viewer->Location.X, Viewer->Location.Y, Viewer->Location.Z,
                static_cast<SWORD>(Controller->Rotation.Yaw) * RotationToDegrees, static_cast<SWORD>(Controller->Rotation.Pitch) * RotationToDegrees);
        }
        const FString Label(*Cmd ? Cmd : TEXT("MANUAL"));
        const FString MapName(GLevel->GetOutermostPackage()->GetName());
        GStats.SaveStatsToFile(MapName, Label, Position);
    }
    else
    {
        if (GLevel && GLevel->Exec(Cmd, Ar))
            return 1;
        if (GLevel && GLevel->GetLevelInfo()->Game && GLevel->GetLevelInfo()->Game->ScriptConsoleExec(Cmd, Ar, nullptr))
            return 1;
        // a client may not set properties of actors other than the game info, except config ones
        if (GLevel && GLevel->GetLevelInfo()->NetMode == 3)
        {
            const TCHAR* SetStr = Cmd;
            TCHAR ClassName[256];
            TCHAR PropertyName[256];
            UClass* Class;
            UProperty* Property;
            if (ParseCommand(&SetStr, TEXT("SET"))
                && ParseToken(SetStr, ClassName, ARRAY_COUNT(ClassName), 1)
                && (Class = Cast<UClass>(UObject::StaticFindObject(UClass::StaticClass(), ANY_PACKAGE, ClassName))) != nullptr
                && ParseToken(SetStr, PropertyName, ARRAY_COUNT(PropertyName), 1)
                && (Property = FindField<UProperty>(Class, PropertyName)) != nullptr
                && Class->IsChildOf(AActor::StaticClass())
                && !Class->IsChildOf(AGameInfo::StaticClass())
                && !(Property->PropertyFlags & (CPF_Config | CPF_GlobalConfig)))
            {
                GLog->Logf(TEXT("Not allowing set command: %u %u %u"), Class->IsChildOf(AActor::StaticClass()),
                    !Class->IsChildOf(AGameInfo::StaticClass()), 1);
                return 0;
            }
        }
        return UEngine::Exec(Cmd, Ar) != 0;
    }
    return 1;
}

void UGameEngine::CancelPending()
{
    if (GPendingLevel)
    {
        UNetDriver* Driver = GPendingLevel->NetDriver;
        if (Driver && Driver->ServerConnection && Driver->ServerConnection->Channels[0])
        {
            Driver->ServerConnection->Channels[0]->Close();
            Driver->ServerConnection->FlushNet();
        }
        delete GPendingLevel;
        GPendingLevel = nullptr;
    }
}

// 0x0011eb07
FLOAT UGameEngine::GetMaxTickRate()
{
    // the net driver's lan rate applies with -lanplay
    static UBOOL LanPlay = ParseParam(appCmdLine(), TEXT("lanplay"));
    if (!GLevel)
        return 0.f;
    UNetDriver* DemoDriver = GLevel->DemoRecDriver;
    UNetDriver* NetDriver = GLevel->NetDriver;
    // a server recording a demo
    if (DemoDriver && !DemoDriver->ServerConnection && NetDriver && !GIsClient)
        return static_cast<FLOAT>(Clamp(LanPlay ? DemoDriver->LanServerMaxTickRate : DemoDriver->NetServerMaxTickRate, 20, 60));
    if (NetDriver && !GIsClient)
        return static_cast<FLOAT>(Clamp(LanPlay ? NetDriver->LanServerMaxTickRate : NetDriver->NetServerMaxTickRate, 10, 120));
    // a client capping its frame rate: the connection's speed over MoveRepSize, at most 90
    if (NetDriver && NetDriver->ServerConnection && GLevel->GetLevelInfo()->bCapFramerate)
    {
        const FLOAT Rate = static_cast<FLOAT>(NetDriver->ServerConnection->CurrentNetSpeed) / GLevel->GetLevelInfo()->MoveRepSize;
        return Rate < 90.f ? Rate : 90.f;
    }
    return 0.f;
}

void KTermActorKarma(AActor* Actor);

// 0x0011e132
void UGameEngine::NotifyLevelChange()
{
    if (Client)
    {
        for (INT i = 0; i < Client->Viewports.Num(); i++)
            Client->Viewports[i]->Unknown158 = 0;
        Client->Exec(TEXT("NOTIFY_LEVEL_CHANGE"), *GLog);
    }
    if (Audio)
        Audio->StopAllMusic(0.f);
}

// 0x00121aa7. name invented.
void UGameEngine::LoadLoadingHints()
{
    LoadingHints.Empty();
    for (INT i = 0;; i++)
    {
        const FString TitleKey = FString::Printf(TEXT("HintTitle[%i]"), i);
        const FString TextKey = FString::Printf(TEXT("HintText[%i]"), i);
        const FString PicKey = FString::Printf(TEXT("HintPicIndex[%i]"), i);
        const FString Title = Localize(TEXT("Hints"), *TitleKey, TEXT("Hints"), nullptr, 1);
        const FString Text = Localize(TEXT("Hints"), *TextKey, TEXT("Hints"), nullptr, 1);
        const FString Pic = Localize(TEXT("Hints"), *PicKey, TEXT("Hints"), nullptr, 1);
        // both builds read the index with strtol in base 0 and stop at the first hint without text, not title
        const INT PicIndex = static_cast<INT>(strtol(*Pic, nullptr, 0));
        if (Text == TEXT(""))
            break;
        FLoadingHint* Hint = new (&LoadingHints[LoadingHints.Add(1)]) FLoadingHint();
        Hint->Title = Title;
        Hint->Text = Text;
        Hint->PicIndex = PicIndex;
    }
    GConfig->UnloadLocalizedFiles(TEXT("Hints"));
}

// the name a package's linker records in its first import, or NAME_None (0x000c3320)
static FName GetLinkerImportName(ULinkerLoad* Linker)
{
    if ((Linker->Summary.FileVersion & 0xffff) < 0x9e || !Linker->ImportMap.Num() || Linker->ImportMap[0].ClassName != NAME_Package
        || Linker->ImportMap[0].PackageIndex != 0)
        return NAME_None;
    return Linker->ImportMap[0].ObjectName;
}

// part of LoadMap: picks the map's loading screen from LevelLoadingInfo and hands it to the console.
void UGameEngine::ShowLoadingMenu(const FURL& URL, UPendingLevel* Pending)
{
    APlayerController* Actor = Client->Viewports[0]->Actor;
    LoadLoadingHints();
    UConsole* Console = Cast<UConsole>(Actor->Player->Console);

    FString MapName;
    UObject::BeginLoad(TEXT(""));
    if (ULinkerLoad* Linker = GetPackageLinker(nullptr, *URL.Map, 0, nullptr, nullptr))
    {
        MapName = *GetLinkerImportName(Linker);
        delete Linker;
    }
    if (MapName == TEXT("") || MapName == TEXT("None") || MapName == TEXT("myLevel"))
    {
        MapName = URL.Map;
        const INT Dot = MapName.InStr(TEXT("."), 1);
        if (Dot > 0)
            MapName = MapName.Left(Dot);
    }
    UObject::EndLoad();

    FString MenuClass, Pic, Title, Text;
    UBOOL bFound = 0, bShowHints = 0;
    for (INT i = 0; i < LevelLoadingInfo.Num() && !bFound; i++)
    {
        const FLevelLoadingInfoEntry& Entry = LevelLoadingInfo[i];
        if (Entry.MapName == MapName)
        {
            bFound = 1;
            Pic = Entry.LoadingPic;
            MenuClass = Entry.LoadingMenuClass;
            Title = Entry.LoadingTitle;
            Text = Entry.LoadingText;
            bShowHints = Entry.LoadingShowHints;
        }
    }

    const INT Progress = eventGetLevelProgressIdx(MapName);
    if (Actor->LevelProgress < Progress)
    {
        Actor->LevelProgress = Progress;
        Actor->SaveConfig();
    }

    if (!bFound)
    {
        Console->eventLoadingStarted(LoadingMenuClass, TEXT(""), TEXT(""), TEXT(""), 0);
        return;
    }
    if (MenuClass == TEXT(""))
        MenuClass = LoadingInfoMenuClass;

    FString GameType;
    if (Pending)
    {
        GameType = Pending->GameType;
    }
    else
    {
        TCHAR GameClass[0x100] = { 0 };
        for (INT i = 0; i < URL.Op.Num(); i++)
            Parse(*URL.Op[i], TEXT("GAME="), GameClass, ARRAY_COUNT(GameClass));
        if (appStrlen(GameClass))
        {
            if (!appStricmp(GameClass, TEXT("MPGame.DMGame")))
                GameType = TEXT("DM");
            else if (!appStricmp(GameClass, TEXT("MPGame.TDGame")))
                GameType = TEXT("TD");
            else if (!appStricmp(GameClass, TEXT("MPGame.CTFGame")))
                GameType = TEXT("CTF");
            else if (!appStricmp(GameClass, TEXT("MPGame.ASGame")))
                GameType = TEXT("AS");
        }
    }
    const FString* ModeName = nullptr;
    if (GameType == TEXT("DM"))
        ModeName = &DeathMatchStr;
    else if (GameType == TEXT("TD"))
        ModeName = &TeamDeathMatchStr;
    else if (GameType == TEXT("CTF"))
        ModeName = &CaptureTheFlagStr;
    else if (GameType == TEXT("AS"))
        ModeName = &AssaultStr;
    if (ModeName)
        Title = *ModeName + TEXT(" - ") + Title;
    Console->eventLoadingStarted(MenuClass, Pic, Title, Text, bShowHints);
}

// 0x0011f1ac
void UGameEngine::UnloadCurrentMap()
{
    if (GLevel)
        NotifyLevelChange();
    // the viewports' controllers leave with the old level
    if (Client && GLevel != GEntry)
    {
        for (INT i = 0; i < Client->Viewports.Num(); i++)
        {
            UViewport* Viewport = Client->Viewports[i];
            APlayerController* Actor = Viewport->Actor;
            ULevel* Level = Actor->XLevel;
            Actor->Player = nullptr;
            Viewport->Actor = nullptr;
            if (Actor->Pawn)
                Level->DestroyActor(Actor->Pawn, 0);
            Level->DestroyActor(Actor, 0);
            // the xbox also returns the viewport's render chunks to their pool here (0x0016ff8d)
        }
    }
    if (GLevel)
    {
        if (GLevel != GEntry)
            UObject::ResetLoaders(GLevel->GetOuter(), 1, 0);
        delete GLevel->NetDriver;
        GLevel->NetDriver = nullptr;
        delete GLevel->DemoRecDriver;
        GLevel->DemoRecDriver = nullptr;
        if (Audio)
            Audio->Stop();
        if (Client && Client->Viewports.Num() && Client->Viewports[0]->Console)
            Client->Viewports[0]->Console->eventMenuClose();
        GLevel->CleanupDestroyed(1);
        for (INT i = 0; i < GLevel->Actors.Num(); i++)
            if (GLevel->Actors[i])
                KTermActorKarma(GLevel->Actors[i]);
        GEngineMem.Exit();
        GLevel = nullptr;
        // port: the backend's jobs (skinning reads meshes) finish before anything is freed, and the model collision
        // caches let go of the models
        if (GPortParticleWait)
            GPortParticleWait();
        PortFlushOwnedModels();
        // both builds drop from every skeletal mesh the animations linked with a zero flag that were not loaded
        // with the game (RF_Marked, set at the end of Init), so the collection below frees them (after the
        // port's jobs have finished, as skinning reads the linkups): PurgeNonCoreAnims,
        // the xbox's 0x00050b88 and the pc's 0x10512a70. a linkup without an animation goes too, as on loading.
        for (INT o = 0; o < GObjObjects.Num(); o++)
        {
            USkeletalMesh* Mesh = Cast<USkeletalMesh>(GObjObjects[o]);
            if (!Mesh)
                continue;
            TArray<FMeshAnimLinkup>& Linkups = Mesh->AnimLinkups;
            for (INT i = 0; i < Linkups.Num(); i++)
            {
                if (!Linkups[i].Unknown0 && (!Linkups[i].Anim || !(Linkups[i].Anim->GetFlags() & RF_Marked)))
                {
                    Linkups.Remove(i, 1);
                    i--;
                }
            }
        }
        UObject::CollectGarbage(0xc000000);
        // pc (engine 0x104187fd): the name and object watermarks too; the xbox logs only the count
        GLog->Logf(TEXT("FName High Watermark: %d"), FName::GetHighWatermark());
        GLog->Logf(TEXT("FName Current Count: %d"), FName::GetNumNames());
        GLog->Logf(TEXT("FName Slots Available: %d"), FName::GetMaxNames() - FName::GetNumNames());
        GLog->Logf(TEXT("UObject High Watermark: %d"), UObject::GetHighWatermark());
        // the xbox also compacts both allocators twice here when leaving a real level
        Flush(0);
    }
    GLevel = GEntry;
}

namespace
{
    // wall clock laps for LoadMap's timing lines (0x0011d849). the xbox keeps a second double beside the time
    // that is never set, so its second lap value is garbage; the logs only print the first.
    struct FLoadTimer
    {
        DOUBLE Time = appSeconds();

        // 0x0011e88b
        FString Lap()
        {
            const DOUBLE Now = appSeconds();
            const DOUBLE Delta = Now - Time;
            Time = Now;
            return FString::Printf(TEXT("%.3f sec"), Delta);
        }
    };

    // written by LoadMap when the level's objects are moved to another package (the pc's 0x107ac1c8); Draw resets
    // its loaders and clears it
    UObject* Unknown47EE40;
}

// port: how many levels LoadMap has loaded, for the test aids. a map loaded again has the old level's name, and can be
// allocated at its address, so neither tells the two apart.
INT GPortLevelLoads = 0;

// 0x00124114. checked against the pc (engine 0x1041de70) in full.
ULevel* UGameEngine::LoadMap(const FURL& URL, UPendingLevel* Pending, const TMap<FString, FString>* TravelInfo, FString& Error, UBOOL Unknown)
{
    // port: the hang watchdog gives a load longer
    FPortWatchdogLoad WatchdogLoad;
    // the xbox logs its allocator's peak use here; the port's allocator keeps none
    GLog->Logf(TEXT("Pre load memory watermark: %d"), 0);
    if (GLevel)
    {
        if (bAutoSaveStats)
        {
            {
                const FString Label(TEXT("ENDLEVEL"));
                const FString MapName(GLevel->GetOutermostPackage()->GetName());
                GEngineStats.SaveMem(MapName, Label);
            }
            const FString Position(TEXT(",,,,"));
            const FString Label(TEXT("ENDLEVEL"));
            const FString MapName(GLevel->GetOutermostPackage()->GetName());
            GStats.SaveStatsToFile(MapName, Label, Position);
        }
        GStats.SaveHistoryToFile(FString(GLevel->GetOutermostPackage()->GetName()), FString(TEXT("ENDLEVEL")));
    }

    FFileStats Stats = GFileManager->GetFileStats(1);
    if (Stats.Reads)
        GLog->Logf(TEXT("%s pre-load stats: %s"), *URL.Map, *Stats.Describe());
    FLoadTimer TotalTimer;
    if (Audio)
    {
        GLog->Logf(TEXT("LoadMap: Loading new level. Pausing/Stopping file caching."));
        Audio->StopCaching();
    }
    if (GLevel && GLevel->IsDedicatedServer() && Client && Client->Viewports.Num())
        Client->Viewports[0]->Actor->eventClientCloseXMenu(1, 0);
    if (Client && Client->Viewports.Num() > 1)
    {
        for (INT i = 0; i < Client->Viewports.Num(); i++)
            if (Client->Viewports[i] && Client->Viewports[i]->Actor)
                Client->Viewports[i]->Actor->eventClientCloseXMenu(1, 0);
    }

    const UBOOL bEntry = URL.Map == TEXT("Entry.ctm") && GEntry;
    GIsLoadingLevel = 1;
    UPackageMap* PendingMap = Pending ? Pending->GetDriver()->ServerConnection->PackageMap : nullptr;

    // check every file the level needs exists before unloading the current one. both builds look for the level in
    // the first package of a pending level's package map, and anywhere otherwise.
    UObject* LevelOuter = nullptr;
    UObject::BeginLoad(TEXT("level verify"));
    if (Pending && PendingMap->List.Num())
    {
        LevelOuter = PendingMap->List[0].Parent;
        INT First = 0;
        if (GSys->bLinearSave)
        {
            ULinkerLoad* Linker = GetPackageLinker(LevelOuter, nullptr, 0x9a, nullptr, nullptr);
            if (Linker && !(Linker->Summary.PackageFlags & 0x20))
                First = 1;
        }
        for (INT Index = First; Index < PendingMap->List.Num(); Index++)
            PendingMap->List[Index].GetLinker(0x10);
    }
    UObject::StaticLoadObject(ULevel::StaticClass(), LevelOuter, TEXT("MyLevel"), *URL.Map, LOAD_Unknown2 | LOAD_Throw | LOAD_Verify, nullptr);
    UObject::EndLoad();
    if (Unknown && Client && Client->Viewports.Num() && !bEntry)
    {
        UViewport* Viewport = Client->Viewports[0];
        if (bUseXInterface && Viewport && Viewport->Actor && Viewport->Actor->Player && Viewport->Actor->Player->Console && GUseFrontEnd)
            ShowLoadingMenu(URL, Pending);
    }

    GWarn->BeginSlowTask(TEXT("Loading level"), 1);
    GLog->Logf(NAME_Log, TEXT("LoadMap: %s %s"), *URL.String(), appTimestamp(1, 1));
    Error = TEXT("");
    // pc (engine 0x1041e936): the script's runaway counts start again here. the xbox calls an empty stub
    // (0x52bf0) here and again after the players spawn; the pc has only this one.
    GInitRunaway();
    const INT SavedHubStackLevel = GLevel ? GLevel->GetLevelInfo()->HubStackLevel : 0;
    UnloadCurrentMap();
    GLog->Logf(TEXT("Pre load memory watermark: %d"), 0);

    GWarn->SetProgressRange(0.05f, 0.65f);
    FLoadTimer Timer;
    GLevel = Cast<ULevel>(UObject::StaticLoadObject(ULevel::StaticClass(), LevelOuter, TEXT("MyLevel"), *URL.Map, LOAD_NoFail, nullptr));
    GPortLevelLoads++;
    GLog->Logf(TEXT("%s load time: %s"), *URL.Map, *Timer.Lap());

    if (GLevel->Unknown2C && GLevel->Unknown2C != GLevel->GetOuter())
    {
        // the level was saved inside another package: move its objects there
        UObject* Outer = GLevel->GetOuter();
        Unknown47EE40 = Outer;
        for (INT i = 0; i < GObjObjects.Num(); i++)
        {
            UObject* Object = GObjObjects[i];
            if (Object && Object->GetOuter() == Outer)
                Object->Rename(Object->GetName(), GLevel->Unknown2C);
        }
    }
    else if (GSys->bLinearSave && GEntry && GEntry != GLevel)
    {
        // saves a linear copy of the level the first time it is loaded
        const FString LinearPath = FString(TEXT("../LinearMaps")) * GLevel->GetOuter()->GetName() + TEXT(".") + *FURL::DefaultMapExt;
        if (GFileManager->FileSize(*LinearPath) < 1)
        {
            GWarn->SetProgressRange(-1.f, 0.5f);
            // port: no particle update may be running while the level is written
            PortJoinParticles();
            UObject::SavePackage(GLevel->GetOuter(), GLevel, 0, *LinearPath, GWarn, GLevel->GetLinker(), 0x20, 0);
            UObject::LoadPackage(GLevel->GetOuter(), nullptr, 0);
            if (Pending)
            {
                UObject::BeginLoad(TEXT(""));
                PendingMap->List[0].GetLinker(0x10);
                UObject::EndLoad();
            }
            GLevel->GetLevelInfo()->LevelAction = 0;
        }
    }

    // 0x00124de2: the client's package map is computed now that its packages are loaded, and the server is told
    // of any package generation that differs from its own, unless this is a lone player
    if (Pending)
    {
        UPendingLevel* Teller = Pending->LonePlayer ? nullptr : Pending;
        PendingMap->Compute();
        for (INT i = 0; i < PendingMap->List.Num(); i++)
        {
            const FPackageInfo& Info = PendingMap->List[i];
            if (Info.LocalGeneration != Info.RemoteGeneration && Teller)
                Teller->GetDriver()->ServerConnection->Logf(TEXT("HAVE GUID=%s GEN=%i"), Info.Guid.String(), Info.LocalGeneration);
        }
    }

    ALevelInfo* Info = GLevel->GetLevelInfo();
    Info->ComputerName = appComputerName();
    Info->DeterminePlatform();
    if (URL.HasOption(TEXT("load")))
        ;
    else if (URL.HasOption(TEXT("push")))
        Info->HubStackLevel = SavedHubStackLevel + 1;
    else if (URL.HasOption(TEXT("pop")))
        Info->HubStackLevel = Max(SavedHubStackLevel - 1, 0);
    else
        Info->HubStackLevel = URL.HasOption(TEXT("peer")) ? SavedHubStackLevel : 0;
    if (Pending)
    {
        GLevel->NetDriver = Pending->NetDriver;
        if (GLevel->NetDriver)
            GLevel->NetDriver->Notify = GLevel;
        GLevel->DemoRecDriver = Pending->DemoRecDriver;
        if (GLevel->DemoRecDriver)
            GLevel->DemoRecDriver->Notify = GLevel;
        GLevel->GetLevelInfo()->NetMode = 3;
    }
    if (!URL.GetOption(TEXT("load"), nullptr))
        GLevel->URL = URL;
    Info->EngineVersion = FString::Printf(TEXT("%i"), ENGINE_VERSION);
    Info->MinNetVersion = FString::Printf(TEXT("%i"), ENGINE_MIN_NET_VERSION);
    GLevel->Engine = this;
    if (TravelInfo)
        GLevel->TravelInfo = *TravelInfo;

    for (INT i = 0; i < GObjObjects.Num(); i++)
    {
        UMaterial* Material = Cast<UMaterial>(GObjObjects[i]);
        if (Material)
            Material->ClearCachedPasses();
    }
    // a device without cubemap support drops every cubemap from the material graph
    if (GLevel->Engine->GRenDev && GLevel->Engine->GRenDev->Unknown64)
    {
        const auto IsCubemap = [](UMaterial* Material) { return Material && Material->IsA(UCubemap::StaticClass()); };
        for (INT i = 0; i < GObjObjects.Num(); i++)
        {
            UObject* Object = GObjObjects[i];
            if (UModifier* Modifier = Cast<UModifier>(Object))
            {
                if (IsCubemap(Modifier->Material))
                    Modifier->Material = nullptr;
            }
            else if (UCombiner* Combiner = Cast<UCombiner>(Object))
            {
                if (IsCubemap(Combiner->Material1))
                {
                    Combiner->Material1 = Combiner->Material2;
                    Combiner->Material2 = nullptr;
                }
                if (IsCubemap(Combiner->Material2))
                    Combiner->Material2 = nullptr;
            }
            else if (UShader* Shader = Cast<UShader>(Object))
            {
                UMaterial** const Slots[] = { &Shader->Diffuse, &Shader->Opacity, &Shader->Specular, &Shader->SpecularityMask,
                    &Shader->SelfIllumination, &Shader->SelfIlluminationMask, &Shader->Detail };
                for (UMaterial** Slot : Slots)
                    if (IsCubemap(*Slot))
                        *Slot = nullptr;
            }
        }
    }

    // flag the entry level's actors that the new level doesn't own (object flag 0x400)
    if (GEntry && GLevel != GEntry)
    {
        UObject* Outer = GLevel->GetOuter();
        for (INT i = 0; i < GObjObjects.Num(); i++)
        {
            AActor* Actor = Cast<AActor>(GObjObjects[i]);
            if (Actor && Actor->IsIn(Outer))
                Actor->SetFlags(0x400);
        }
        for (INT i = 0; i < GLevel->Actors.Num(); i++)
            if (GLevel->Actors[i])
                GLevel->Actors[i]->ClearFlags(0x400);
    }
    if (GCubemapManager)
        GCubemapManager->Release();
    // pc (engine 0x104206ca): empty on the pc too
    UObject::PurgeFNames();

    Timer = FLoadTimer();
    GWarn->SetProgressRange(-1.f, 0.2f);
    GLevel->SetActorCollision(1, 0);
    GLog->Logf(TEXT(" %s init actor coll time: %s"), *URL.Map, *Timer.Lap());

    // how many zone portals apart each pair of zones is, 255 for unreachable
    QWORD Reach[64];
    for (INT i = 0; i < 64; i++)
    {
        Reach[i] = GLevel->Model->Zones[i].Connectivity;
        for (INT j = 0; j < 64; j++)
            GLevel->ZoneDist[i][j] = i == j ? 0 : 255;
    }
    for (INT Dist = 1; Dist < 64; Dist++)
    {
        for (INT i = 0; i < 64; i++)
            for (INT j = 0; j < 64; j++)
                if (GLevel->ZoneDist[i][j] > Dist && (Reach[i] & (static_cast<QWORD>(1) << j)))
                    GLevel->ZoneDist[i][j] = static_cast<BYTE>(Dist);
        QWORD Next[64] = {};
        for (INT i = 0; i < 64; i++)
            for (INT j = 0; j < 64; j++)
                if (Reach[i] & (static_cast<QWORD>(1) << j))
                    Next[i] |= Reach[j];
        memcpy(Reach, Next, sizeof(Reach));
    }
    GLevel->UpdateTime(Info);

    TCHAR Options[1024] = TEXT("");
    TCHAR GameParam[256] = TEXT("");
    TCHAR MenuParam[256] = TEXT("");
    TCHAR MenuArgsParam[256] = TEXT("");
    FString GameError;
    for (INT i = 0; i < URL.Op.Num(); i++)
    {
        appStrcat(Options, TEXT("?"));
        appStrcat(Options, *URL.Op[i]);
        Parse(*URL.Op[i], TEXT("GAME="), GameParam, ARRAY_COUNT(GameParam));
        Parse(*URL.Op[i], TEXT("MENU="), MenuParam, ARRAY_COUNT(MenuParam));
        Parse(*URL.Op[i], TEXT("MENUARGS="), MenuArgsParam, ARRAY_COUNT(MenuArgsParam));
    }

    if (GLevel->IsServer() && !Info->Game)
    {
        // both builds load the game class within the pending level's package map, when there is one
        UClass* GameClass = nullptr;
        if (GameParam[0])
            GameClass = UObject::StaticLoadClass(AGameInfo::StaticClass(), nullptr, GameParam, nullptr, LOAD_NoFail, PendingMap);
        if (!GameClass && Info->DefaultGameType.Len() > 0)
            GameClass = UObject::StaticLoadClass(AGameInfo::StaticClass(), nullptr, *Info->DefaultGameType, nullptr, LOAD_NoFail, PendingMap);
        if (!GameClass)
            GameClass = UObject::StaticLoadClass(AGameInfo::StaticClass(), nullptr,
                Client ? TEXT("ini:Engine.Engine.DefaultGame") : TEXT("ini:Engine.Engine.DefaultServerGame"), nullptr, LOAD_NoFail, PendingMap);
        if (!GameClass)
            GameClass = AGameInfo::StaticClass();
        GLog->Logf(NAME_Log, TEXT("Game class is '%s'"), GameClass->GetName());
        Info->Game = Cast<AGameInfo>(GLevel->SpawnActor(GameClass));
    }

    if (!Client || URL.HasOption(TEXT("Listen")))
    {
        if (GPendingLevel)
        {
            delete GPendingLevel;
            GPendingLevel = nullptr;
        }
        FString ListenError;
        if (!GLevel->Listen(ListenError))
            GError->Logf(LocalizeError(TEXT("ServerListen"), TEXT("Engine")), *ListenError);
    }

    Info->DetailMode = 2;
    if (Client && Client->Viewports.Num() && Client->Viewports[0]->RenDev)
    {
        URenderDevice* RenDev = Client->Viewports[0]->RenDev;
        Info->DetailMode = RenDev->SuperHighDetailActors ? 2 : (RenDev->HighDetailActors != 0);
    }
    if (GStatGraph)
        GStatGraph->Reset();
    GWarn->SetProgressRange(-1.f, 0.25f);
    GLevel->iFirstDynamicActor = 0;
    GLevel->Ticked = 1;

    if (!Info->bBegunPlay)
    {
        GLog->Logf(TEXT("Level is %s"), GLevel->GetFullName());
        if (!Info->bPathsRebuilt)
            GLog->Logf(TEXT("*** WARNING - PATHS MAY NOT BE VALID ***"));
        GLog->Logf(NAME_Log, TEXT("Bringing %s up for play (%i) %s..."), GLevel->GetFullName(), appRound(GetMaxTickRate()), appTimestamp(1, 1));
        GLevel->UnknownE0 = 0;
        Info->TimeSeconds = 0.f;
        Info->GetDefaultPhysicsVolume()->bNoDelete = 1;

        // a client keeps only the actors it simulates; the rest swap roles
        if (!GLevel->IsServer())
        {
            for (INT i = 0; i < GLevel->Actors.Num(); i++)
            {
                AActor* Actor = GLevel->Actors[i];
                if (!Actor)
                    continue;
                if (Actor->bStatic || Actor->bNoDelete)
                    Exchange(Actor->Role, Actor->RemoteRole);
                else
                    GLevel->DestroyActor(Actor);
            }
        }

        GWarn->StatusUpdatef(1, 10, TEXT(""));
        for (INT i = 0; i < GLevel->Actors.Num(); i++)
            if (GLevel->Actors[i])
                GLevel->Actors[i]->InitExecution();
        Info->bBegunPlay = 1;
        Info->bStartup = 1;
        if (Info->Game)
            Info->Game->eventInitGame(Options, GameError);

        GWarn->StatusUpdatef(2, 10, TEXT(""));
        for (INT i = 0; i < GLevel->Actors.Num(); i++)
            if (GLevel->Actors[i] && !GLevel->Actors[i]->bScriptInitialized)
                GLevel->Actors[i]->eventPreBeginPlay();
        GWarn->StatusUpdatef(3, 10, TEXT(""));
        for (INT i = 0; i < GLevel->Actors.Num(); i++)
            if (GLevel->Actors[i] && !GLevel->Actors[i]->bScriptInitialized)
                GLevel->Actors[i]->eventBeginPlay();
        GWarn->StatusUpdatef(4, 10, TEXT(""));
        for (INT i = 0; i < GLevel->Actors.Num(); i++)
            if (GLevel->Actors[i] && !GLevel->Actors[i]->bScriptInitialized)
                GLevel->Actors[i]->SetZone(1, 1);
        GWarn->StatusUpdatef(5, 10, TEXT(""));
        for (INT i = 0; i < GLevel->Actors.Num(); i++)
        {
            if (GLevel->Actors[i] && !GLevel->Actors[i]->bScriptInitialized)
            {
                GLevel->Actors[i]->eventPostBeginPlay();
                if (GLevel->Actors[i])
                    GLevel->Actors[i]->PostBeginPlay();
            }
        }
        GWarn->StatusUpdatef(6, 10, TEXT(""));
        for (INT i = 0; i < GLevel->Actors.Num(); i++)
            if (GLevel->Actors[i] && !GLevel->Actors[i]->bScriptInitialized)
                GLevel->Actors[i]->eventPostNetBeginPlay();
        GWarn->StatusUpdatef(7, 10, TEXT(""));
        for (INT i = 0; i < GLevel->Actors.Num(); i++)
            if (GLevel->Actors[i] && !GLevel->Actors[i]->bScriptInitialized)
                GLevel->Actors[i]->eventSetInitialState();

        // attach actors to the actor their AttachTag names, or base them on what is below
        GWarn->StatusUpdatef(8, 10, TEXT(""));
        for (INT i = 0; i < GLevel->Actors.Num(); i++)
        {
            AActor* Actor = GLevel->Actors[i];
            if (!Actor)
                continue;
            if (Actor->AttachTag != NAME_None)
            {
                for (INT j = 0; j < GLevel->Actors.Num(); j++)
                {
                    AActor* Other = GLevel->Actors[j];
                    if (Other && (Other->Tag == Actor->AttachTag || Other->GetFName() == Actor->AttachTag))
                    {
                        Actor->SetBase(Other, FVector(0.f, 0.f, 1.f), 0);
                        break;
                    }
                }
            }
            else if (Actor->bCollideWorld && Actor->bShouldBaseAtStartup && (Actor->Physics == 0 || Actor->Physics == 5)) // PHYS_None, PHYS_Rotating
            {
                Actor->FindBase();
            }
        }

        // karma actors only simulated on detailed or client machines lose their bodies here
        GWarn->StatusUpdatef(9, 10, TEXT(""));
        for (INT i = 0; i < GLevel->Actors.Num(); i++)
        {
            AActor* Actor = GLevel->Actors[i];
            if (!Actor || Actor->Physics != 13 /* PHYS_Karma */ || !Cast<UKarmaParams>(Actor->KParams))
                continue;
            UKarmaParams* KParams = Cast<UKarmaParams>(Actor->KParams);
            if (Info->PhysicsDetailLevel < 2 && KParams->bHighDetailOnly)
                KTermActorDynamics(Actor);
            if (Info->NetMode == 1 && (KParams->bHighDetailOnly || KParams->bClientOnly))
                KTermActorDynamics(Actor);
        }
        Info->bStartup = 0;
    }
    GLog->Logf(TEXT(" %s init BeginPlay time: %s %s"), *URL.Map, *Timer.Lap(), appTimestamp(1, 1));

    UPawnAudioTable::Reset();
    GWarn->SetProgressRange(-1.f, 0.25f);
    for (INT i = 0; i < GLevel->Actors.Num(); i++)
    {
        AActor* Actor = GLevel->Actors[i];
        if (!Actor)
            continue;
        Actor->LastRenderTime = 0.f;
        Actor->Touching.Empty();
        Actor->CurrentPhysicsVolume = Info->GetDefaultPhysicsVolume();
        if (!Actor->bScriptInitialized)
            Actor->SetVolumes();
        Actor->eventPostLoadBeginPlay();
    }
    GWarn->StatusUpdatef(1, 3, TEXT(""));
    for (INT i = 0; i < GLevel->Actors.Num(); i++)
        if (GLevel->Actors[i])
            GLevel->Actors[i]->Unknown14C();

    // order the actors: the level info and brush, then static actors that are never relevant to the net,
    // then static relevant ones, then everything else
    TArray<AActor*> Sorted;
    Sorted.AddItem(GLevel->Actors[0]);
    Sorted.AddItem(GLevel->Actors[1]);
    for (INT i = 2; i < GLevel->Actors.Num(); i++)
        if (GLevel->Actors[i] && GLevel->Actors[i]->bStatic && !GLevel->Actors[i]->bAlwaysRelevant)
            Sorted.AddItem(GLevel->Actors[i]);
    GLevel->iFirstNetRelevantActor = Sorted.Num();
    for (INT i = 2; i < GLevel->Actors.Num(); i++)
        if (GLevel->Actors[i] && GLevel->Actors[i]->bStatic && GLevel->Actors[i]->bAlwaysRelevant)
            Sorted.AddItem(GLevel->Actors[i]);
    GLevel->iFirstDynamicActor = Sorted.Num();
    for (INT i = 2; i < GLevel->Actors.Num(); i++)
        if (GLevel->Actors[i] && !GLevel->Actors[i]->bStatic)
            Sorted.AddItem(GLevel->Actors[i]);
    GLevel->Actors.Empty();
    GLevel->Actors.AddZeroed(Sorted.Num());
    for (INT i = 0; i < Sorted.Num(); i++)
        GLevel->Actors[i] = Sorted[i];

    GWarn->StatusUpdatef(2, 3, TEXT(""));
    if (Info->Game)
        Info->GRI = Info->Game->GameReplicationInfo;
    if (Client)
    {
        // pc (engine 0x1041de70): the audio starts once, after the players spawn. the xbox's (0x00124114) also starts
        // the base audio on the first viewport before they spawn, then stops it with a null viewport just before the
        // real start, both with iMUSE's level start blocked (0x004ab454).
        SpawnViewportActors(Client, GLevel->IsServer() ? GLevel : GEntry, URL);
        for (INT i = 0; i < Client->Viewports.Num(); i++)
        {
            UViewport* Viewport = Client->Viewports[i];
            Viewport->Input->ResetInput();
            if (Viewport->RenDev)
                Viewport->RenDev->PrecacheOnFlip = 1;
        }
        if (Audio && !GLevel->IsDedicatedServer() && Client->Viewports.Num())
        {
            Audio->Start(Client->Viewports[0]);
            GLog->Logf(TEXT(" %s init audio start time: %s"), *URL.Map, *Timer.Lap());
        }
    }
    GLevel->DetailChange(Info->DetailMode);

    LastURL = URL;
    LastURL.RemoveOption(TEXT("MENU"));
    LastURL.RemoveOption(TEXT("MENUARGS"));
    if (GIsClient)
    {
        URL.SaveURLConfig(TEXT("DefaultPlayer"), TEXT("Name"), TEXT("User"));
        URL.SaveURLConfig(TEXT("DefaultPlayer"), TEXT("Team"), TEXT("User"));
        URL.SaveURLConfig(TEXT("DefaultPlayer"), TEXT("Class"), TEXT("User"));
        URL.SaveURLConfig(TEXT("DefaultPlayer"), TEXT("Skin"), TEXT("User"));
        URL.SaveURLConfig(TEXT("DefaultPlayer"), TEXT("Face"), TEXT("User"));
        URL.SaveURLConfig(TEXT("DefaultPlayer"), TEXT("Voice"), TEXT("User"));
        URL.SaveURLConfig(TEXT("DefaultPlayer"), TEXT("OverrideClass"), TEXT("User"));
    }
    if (GCubemapManager)
        GCubemapManager->Reset();
    GWarn->EndSlowTask();
    FramePresentPending = 0;
    UViewport* FirstViewport = (Client && Client->Viewports.Num()) ? Client->Viewports[0] : nullptr;
    if (Unknown && FirstViewport && !bEntry)
    {
        UPlayer* Player = FirstViewport->Actor ? FirstViewport->Actor->Player : nullptr;
        UConsole* Console = (bUseXInterface && Player && Player->Console) ? Cast<UConsole>(Player->Console) : nullptr;
        if (bUseXInterface && Console && GUseFrontEnd)
        {
            Console->eventLoadingFinished();
            LoadingHints.Empty();
        }
    }
    if (FirstViewport)
    {
        if (appStrlen(MenuParam) >= 1)
            FirstViewport->Actor->eventClientOpenXMenu(MenuParam, 0, MenuArgsParam, TEXT(""));
        else if (GLevel->IsDedicatedServer())
            FirstViewport->Actor->eventClientOpenXMenu(TEXT("XInterfaceLive.MenuDedicatedServer"), 0, MenuArgsParam, TEXT(""));
        else if (GLevel->GetLevelInfo()->NetMode == 3)
            FirstViewport->Actor->eventClientOpenXMenu(TEXT("XInterfaceCommon.MenuProgress"), 0, TEXT("CONNECTING"), TEXT(""));
    }

    GLog->Logf(TEXT("Post load memory watermark: %d"), 0);
    GLog->Logf(TEXT("%s init time: %s"), *URL.Map, *TotalTimer.Lap());
    Stats = GFileManager->GetFileStats(1);
    GLog->Logf(TEXT("%s file load stats: %s"), GLevel->GetOuter()->GetName(), *Stats.Describe());
    GIsLoadingLevel = 0;
    if (Audio && GLevel && Info->bAsyncCacheFiles)
    {
        GLog->Logf(TEXT("LoadMap: Level finished loading starting/resuming file caching"));
        Audio->StartCaching();
    }
    GLog->Logf(TEXT("Exiting LoadMap %s"), appTimestamp(1, 1));
    return GLevel;
}

void UGameEngine::BuildServerMasterMap(UNetDriver* NetDriver, ULevel* InLevel)
{
    BeginLoad();
    NetDriver->MasterMap->AddLinker(GetPackageLinker(InLevel->GetOutermostPackage(), nullptr, LOAD_NoFail, nullptr, nullptr));
    for (INT i = 0; i < ServerPackages.Num(); i++)
    {
        GLog->Logf(TEXT("Server Package: %s"), *ServerPackages[i]);
        ULinkerLoad* Linker = GetPackageLinker(nullptr, *ServerPackages[i], LOAD_NoFail, nullptr, nullptr);
        if (NetDriver->MasterMap->AddLinker(Linker) == INDEX_NONE)
            GLog->Logf(TEXT("   (server-side only)"));
    }
    NetDriver->MasterMap->Compute();
    EndLoad();
}

// 0x0011e2f0. draws a frame of the loading menu while a level loads.
void UGameEngine::UpdateProgress()
{
    if (!GIsLoadingLevel || !Client || !Client->Viewports.Num())
        return;
    UViewport* Viewport = Client->Viewports[0];
    if (!Viewport->RenDev || !Viewport->RI)
        return;
    if (!Viewport->Actor)
    {
        Viewport->Actor = LevelLoadingController;
        Viewport->Actor->Player = Viewport;
        Viewport->Actor->ShowFlags = 0x33c6844d;
    }

    UConsole* Console = nullptr;
    if (bUseXInterface && Viewport->Actor && Viewport->Actor->Player && Viewport->Actor->Player->Console)
        Console = Cast<UConsole>(Viewport->Actor->Player->Console);
    if (bUseXInterface)
    {
        if (!Console)
            return;
        if (GUseFrontEnd)
            Console->eventUpdateLoadingProgress(LoadProgressFraction);
    }

    static UBOOL bDrawing = 0;
    if (!Console || !Console->LoadingMenu || !GUseFrontEnd || bDrawing)
        return;
    bDrawing = 1;
    if (Viewport->Lock())
    {
        Viewport->RI->Clear(1, FColor(0, 0, 0, 255), 1, 1.f, 1, 0);
        Viewport->Canvas->Update();
        const INT SavedX = Viewport->Unknown88;
        const INT SavedY = Viewport->Unknown8C;
        Viewport->Unknown88 = 0;
        Viewport->Unknown8C = 0;
        // port: a single view keeps its own size, the window's. the client's sizes are the ones the graphics menu
        // has picked, which apply only when its apply sets the mode, and the full screen one can differ.
        if (Client->Viewports.Num() > 1)
        {
            Viewport->SizeX = Client->WindowedViewportX;
            Viewport->SizeY = Client->WindowedViewportY;
        }
        Viewport->Canvas->PortWholeView([&] { Console->LoadingMenu->DrawMenu(Viewport->Canvas, 1); });
        Viewport->Canvas->Flush();
        Viewport->Unknown184 = 0;
        Viewport->Unknown88 = SavedX;
        Viewport->Unknown8C = SavedY;
        Viewport->Canvas->Update();
        Viewport->Unlock();
        Viewport->Present();
    }
    bDrawing = 0;
}

FString UGameEngine::GetLocalizedKeyName(BYTE Key)
{
    return FString(Client->Viewports[0]->GetLocalizedKeyName(Key));
}

// pc (engine 0x103120c0): the native for GetLocalizedKeyName, the key's name in the viewport's language. the xbox has no such native.
void UGameEngine::execGetLocalizedKeyName(FFrame& Stack, RESULT_DECL)
{
    P_GET_BYTE(Key);
    P_FINISH;
    *static_cast<FString*>(Result) = GetLocalizedKeyName(Key);
}

void UGameEngine::SetClientTravel(UPlayer* Viewport, const TCHAR* NextURL, UBOOL bItems, BYTE TravelType)
{
    UViewport* TravelViewport = CastChecked<UViewport>(Viewport);
    TravelViewport->TravelURL = NextURL;
    TravelViewport->TravelType = TravelType;
    TravelViewport->bTravelItems = bItems;
}

void UGameEngine::GetNewLoadingHint(FString& Title, FString& Text, INT& PicIndex)
{
    const INT Num = LoadingHints.Num();
    // both builds draw from the seeded generator (appSRand, 0x0003ae29), times the count plus a half in x87
    // precision, truncated
    INT Index = static_cast<INT>(static_cast<DOUBLE>(appSRand()) * Num + 0.5);
    if (Index < 0)
        Index = 0;
    else if (Index >= Num)
        Index = Num - 1;
    Title = LoadingHints[Index].Title;
    Text = LoadingHints[Index].Text;
    PicIndex = LoadingHints[Index].PicIndex;
}

void UGameEngine::PlayMovie(const TCHAR* Name, UBOOL bLoop, UBOOL bInterruptable, UBOOL bPauseMusic, UBOOL bPauseSound, UBOOL bDisassociatePads)
{
    if (GLevel && GLevel->GetLevelInfo() && GLevel->GetLevelInfo()->LocalPlayerController)
        GLevel->GetLevelInfo()->Pauser = GLevel->GetLevelInfo()->LocalPlayerController->PlayerReplicationInfo;
    bMovieDisassociatePads = bDisassociatePads;
    if (Audio)
    {
        if (bPauseSound)
        {
            Audio->PauseSound(nullptr, nullptr, 1);
            bMoviePausedLevelSound = 1;
        }
        if (bPauseMusic)
        {
            Audio->PauseMusic();
            bMoviePausedLevelMusic = 1;
        }
    }
    // a looping movie can always be skipped
    bMovieInterruptable = (bLoop && !bInterruptable) ? 1 : bInterruptable;
    Client->StartMovie(FString(Name), bLoop);
}

namespace
{
    // the meshes' render data is loaded ahead of the first frame that needs them; their materials go on the material list
    void PrecacheStaticMeshes(UViewport* Viewport)
    {
        ALevelInfo* Level = Viewport->Actor->Level;
        for (INT MeshIndex = 0; MeshIndex < Level->PrecacheStaticMeshes.Num(); MeshIndex++)
        {
            UStaticMesh* Mesh = Level->PrecacheStaticMeshes[MeshIndex];
            if (!Mesh || Mesh->VertexStream.Vertices.Num() == 0)
                continue;
            FVertexStream* Streams[9] = {&Mesh->VertexStream};
            INT NumStreams = 1;
            if (Mesh->UseVertexColor)
            {
                if (Mesh->ColorStream.Colors.Num() != 0)
                    Streams[NumStreams++] = &Mesh->ColorStream;
            }
            else if (Mesh->AlphaStream.Colors.Num() != 0)
            {
                Streams[NumStreams++] = &Mesh->AlphaStream;
            }
            for (INT Index = 0; Index < Mesh->UVStreams.Num(); Index++)
                Streams[NumStreams++] = &Mesh->UVStreams[Index];
            if (Mesh->TangentStream.Tangents.Num() != 0)
                Streams[NumStreams++] = &Mesh->TangentStream;
            Viewport->RI->SetVertexStreams(VS_FixedFunction, Streams, NumStreams);
            Viewport->RI->SetIndexBuffer(&Mesh->IndexBuffer, 0);
            for (INT Index = 0; Index < Mesh->Materials.Num(); Index++)
                Level->PrecacheMaterials.AddItem(Mesh->Materials[Index].Material);
        }
        Level->PrecacheStaticMeshes.Empty();
    }

    void PrecacheMaterials(UViewport* Viewport)
    {
        ALevelInfo* Level = Viewport->Actor->Level;
        for (INT Index = 0; Index < Level->PrecacheMaterials.Num(); Index++)
            Viewport->RI->SetMaterial(Level->PrecacheMaterials[Index], nullptr, nullptr, nullptr);
        Level->PrecacheMaterials.Empty();
    }

    // the matrix the visibility of a frozen view is taken from, built from the projection of the map view
    void BuildFixedVisibility(UViewport* Viewport, const FVector& Location, const FRotator& Rotation)
    {
        APlayerController* Actor = Viewport->Actor;
        FMatrix World = FTranslationMatrix(-Location);
        const INT RendMap = Actor->RendMap;
        if (RendMap != 0xd && RendMap != 0xe && RendMap != 0xf && RendMap != 0x22)
            World = World * FInverseRotationMatrix(Rotation);
        FMatrix Projection(FPlane(0.f, 0.f, 0.f, 0.f), FPlane(0.f, 0.f, 0.f, 0.f), FPlane(0.f, 0.f, 0.f, 0.f), FPlane(0.f, 0.f, 0.f, 1.f));
        const FLOAT X = Viewport->ScaleX;
        const FLOAT Y = Viewport->ScaleY;
        if (RendMap == 0xd)
        {
            Projection.M[0][0] = X;
            Projection.M[1][1] = -Y;
            Projection.M[2][2] = -1.f;
            Projection.M[3][2] = -Location.Z;
        }
        else if (RendMap == 0xe)
        {
            Projection.M[0][0] = X;
            Projection.M[2][1] = Y;
            Projection.M[1][2] = -1.f;
            Projection.M[3][2] = -Location.Y;
        }
        else
        {
            Projection.M[1][0] = X;
            Projection.M[2][1] = Y;
            Projection.M[0][2] = 1.f;
            if (RendMap == 0xf)
                Projection.M[3][2] = Location.X;
        }
        Actor->RenderWorldToCamera = World * Projection;
    }
}

// 0x0011f6ab. one frame for a viewport.
void UGameEngine::Draw(UViewport* Viewport, UBOOL Blit, BYTE* HitData, INT* HitSize)
{
    FPortZone PortZone(PZ_Draw);
    // port: hud and canvas draws of actors read particles too
    PortJoinParticles();
    static INT FramesDrawn = 0;
    if (!GIsRunning || Viewport->Unknown18C || !Viewport->Actor)
        return;

    if (Client->IsMoviePlaying())
    {
        if (Audio && Viewport->Actor)
        {
            APlayerController* Player = Viewport->Actor;
            FRotator Rotation = Player->Rotation;
            FPlayerSceneNode Node(Viewport, &Viewport->RenderTarget, Player, Player->Location, Rotation, Player->FovAngle);
            { FPortZone PortAudio(PZ_Audio); Audio->Update(&Node); }
        }
        if (!Client->UpdateMovie())
            return;
        Viewport->Present();
        if (!Viewport->RI)
        {
            Viewport->Lock();
            Viewport->Unlock();
        }
        Viewport->RI->Clear(1, FColor(0, 0, 0, 0xff), 1, 1.f, 1, 0);
        return;
    }

    UConsole* Console = Cast<UConsole>(Viewport->Console);
    AActor* CameraActor = Viewport->Actor;
    FVector CameraLocation = Viewport->Actor->Location;
    FRotator CameraRotation = Viewport->Actor->Rotation;
    {
        struct { AActor* ViewActor; FVector Location; FRotator Rotation; } Parms = { CameraActor, CameraLocation, CameraRotation };
        Viewport->Actor->ProcessEvent(Viewport->Actor->FindFunctionChecked([]() { static const FName Name(TEXT("PlayerCalcView"), FNAME_Intrinsic); return Name; }()), &Parms);
        CameraActor = Parms.ViewActor;
        CameraLocation = Parms.Location;
        CameraRotation = Parms.Rotation;
    }
    if (!CameraActor)
    {
        GLog->Logf(TEXT("Warning: NULL CameraActor returned from PlayerCalcView for %s"), Viewport->Actor->GetPathName());
        CameraActor = Viewport->Actor;
    }
    if (GCubemapManager)
        GCubemapManager->SetView(CameraLocation, CameraRotation);
    if (Viewport->Actor->XLevel != GLevel && GLevel->GetLevelInfo()->NetMode != 3)
        return;

    PaintProgress();
    BYTE& LevelAction = Viewport->Actor->Level->LevelAction;
    const BYTE SavedLevelAction = LevelAction;
    if (Viewport->RenDev->PrecacheOnFlip)
        LevelAction = 4;
    if (FramePresentPending && !Viewport->RenDev->PrecacheOnFlip)
    {
        Viewport->Present();
        FramePresentPending = 0;
    }

    UBOOL bPrecached = 0;
    if (!Viewport->RenDev->PrecacheOnFlip)
    {
        if (Viewport->Lock(HitData, HitSize))
        {
            if (Viewport->Actor->UseFixedVisibility)
            {
                BuildFixedVisibility(Viewport, CameraLocation, CameraRotation);
                CameraLocation = Viewport->Actor->FixedLocation;
                CameraRotation = Viewport->Actor->FixedRotation;
                Viewport->RI->Clear(1, FColor(0, 0, 0, 0xff), 1, 1.f, 1, 0);
            }
            FPlayerSceneNode Node(Viewport, &Viewport->RenderTarget, CameraActor, CameraLocation, CameraRotation, Viewport->Actor->FovAngle);
            Viewport->Unknown184 = reinterpret_cast<PTRINT>(&Node);
            const UBOOL bDepthComplexity = Viewport->Actor && Viewport->Actor->RendMap == 8;
            Viewport->RI->Clear(0, FColor(0, 0, 0, 0xff), 1, 1.f, 1, bDepthComplexity ? ~0xf : ~0);
            if (Audio)
                Audio->Update(&Node);
            Node.Render(Viewport->RI);
            if (Viewport->Canvas->pCanvasUtil)
                Viewport->Canvas->pCanvasUtil->Flush();
            Viewport->Unknown18C = 1;
            PrecacheStaticMeshes(Viewport);
            PrecacheMaterials(Viewport);
            Viewport->Unknown18C = 0;
            Viewport->Unknown184 = 0;
            Viewport->Unlock();
            FramePresentPending = Blit != 0;
            if (bAutoSaveStats && FramesDrawn == 2)
            {
                GStats.Clear();
                GStats.Unknown0 = 1;
                GStats.Unknown2 = 1;
            }
            FramesDrawn++;
        }
    }
    else
    {
        // both builds name the level info here, not the player
        GLog->Logf(TEXT("Precaching: %s"), Viewport->Actor->Level->GetPathName());
        Viewport->RenDev->PrecacheOnFlip = 0;
        FLoadTimer Timer;
        Viewport->Actor->Level->ProcessEvent(Viewport->Actor->Level->FindFunctionChecked(FName(TEXT("FillPrecacheMaterialsArray"), FNAME_Intrinsic)), nullptr);
        Viewport->Actor->Level->ProcessEvent(Viewport->Actor->Level->FindFunctionChecked(FName(TEXT("FillPrecacheStaticMeshesArray"), FNAME_Intrinsic)), nullptr);
        Viewport->Unknown18C = 1;
        const auto Pass = [&](INT Mode, UBOOL bMeshes, UBOOL bMaterials)
        {
            if (!Viewport->Lock(HitData, HitSize))
                return;
            FPlayerSceneNode Node(Viewport, &Viewport->RenderTarget, CameraActor, CameraLocation, CameraRotation, Viewport->Actor->FovAngle);
            Viewport->Unknown184 = reinterpret_cast<PTRINT>(&Node);
            Viewport->RI->SetPrecacheMode(Mode);
            Node.Render(Viewport->RI);
            if (bMeshes)
                PrecacheStaticMeshes(Viewport);
            if (bMaterials)
                PrecacheMaterials(Viewport);
            Viewport->Unknown184 = 0;
            Viewport->Unlock();
        };
        Pass(0, 1, 0);
        GLog->Logf(TEXT("Geometry precache time: %s"), *Timer.Lap());
        Pass(1, 0, 1);
        GLog->Logf(TEXT("Texture precache time: %s"), *Timer.Lap());
        const FFileStats FileStats = GFileManager->GetFileStats(1);
        if (FileStats.Reads != 0)
            GLog->Logf(TEXT("%s precache load stats: %s"), GLevel->GetOuter()->GetName(), *FileStats.Describe());
        Viewport->Unknown18C = 0;
        FramePresentPending = 0;
        Viewport->Actor->XLevel->UnknownE0 = 1;
        bPrecached = 1;
        FramesDrawn = 1;
    }

    // the menu is drawn at the display's own size, and the frame stats on top of it
    UBOOL bLocked = 0;
    const UBOOL bDrawMenu = bUseXInterface && Console && Console->CurMenu && Console->CurMenu->bFullscreenOnly;
    if (bDrawMenu)
    {
        const INT SavedUnknown88 = Viewport->Unknown88;
        const INT SavedUnknown8C = Viewport->Unknown8C;
        Viewport->Unknown88 = 0;
        Viewport->Unknown8C = 0;
        // pc (engine 0x10419230): the view keeps its own size. the xbox's (0x0011f6ab) sets it to the client's
        // windowed size (0xa0, 0xa4) first.
        Viewport->Canvas->Update();
        bLocked = Viewport->Lock(HitData, HitSize);
        if (bLocked)
        {
            Viewport->Canvas->PortWholeView([&] { Console->CurMenu->eventDrawMenu(Viewport->Canvas, 1); });
            Viewport->Canvas->Flush();
            Viewport->Unknown184 = 0;
        }
        Viewport->Unknown88 = SavedUnknown88;
        Viewport->Unknown8C = SavedUnknown8C;
        Viewport->Canvas->Update();
    }
    if (!bLocked)
        bLocked = Viewport->Lock(HitData, HitSize);
    if (bLocked)
    {
        GEngineStats.Render(Viewport, this);
        if (GStatGraph)
            GStatGraph->Render(Viewport, Viewport->RI);
        Viewport->Unlock();
    }

    LevelAction = SavedLevelAction;
    // the frame itself is presented at the start of the next draw (FramePresentPending)
    Viewport->RenDev->RenderMovie(Viewport);
    // pc (engine 0x10419230): resets only the loaders of the package LoadMap moved the level's objects out of, once.
    // the xbox's (0x0011f6ab) resets every loader on every frame.
    if (GLevel && GLevel != GEntry && Unknown47EE40)
    {
        UObject::ResetLoaders(Unknown47EE40, 0, 0);
        Unknown47EE40 = nullptr;
    }
    if (bAutoSaveStats && bPrecached)
    {
        // both builds label it LOAD
        const FString Label(TEXT("LOAD"));
        const FString MapName(GLevel->GetOutermostPackage()->GetName());
        GEngineStats.SaveMem(MapName, Label);
    }
}

// 0x0011dfd1. the connecting and precaching text on a loading frame.
void UGameEngine::PaintProgress()
{
    if (!GPendingLevel || !Client || Client->Viewports.Num() == 0)
        return;
    APlayerController* Player = Client->Viewports[0]->Actor;
    if (Player->Level->TimeSeconds <= Player->ProgressTimeOut)
        return;
    FString Status;
    FString Detail;
    if (!GPendingLevel->DemoRecDriver)
    {
        Status = LocalizeProgress(TEXT("ConnectingText"), TEXT("Engine"));
        Detail = FString::Printf(LocalizeProgress(TEXT("ConnectingURL"), TEXT("Engine")), *GPendingLevel->URL.Host, *GPendingLevel->URL.Map);
    }
    else
    {
        Detail = GPendingLevel->URL.Map;
    }
    SetProgress(*Status, *Detail, 60.f);
}

UBOOL UPlayer::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
    if (!Actor)
        return 0;
    if (ParseCommand(&Cmd, TEXT("AIMHELP")))
    {
        Actor->AimingHelp = static_cast<BYTE>(Clamp(appAtoi(Cmd), 0, 0xff));
        Ar.Logf(TEXT("Actor->AimingHelp  = %f"), (255.0 - Actor->AimingHelp) * 0.00392);
        return 1;
    }
    ULevel* XLevel = Actor->XLevel;
    if (XLevel->Exec(Cmd, Ar))
        return 1;
    if (Actor->Level && Actor->Level->Game && Actor->Level->Game->ScriptConsoleExec(Cmd, Ar, Actor->Pawn))
        return 1;
    if (Actor->myHUD && Actor->myHUD->ScriptConsoleExec(Cmd, Ar, Actor->Pawn))
        return 1;
    if (Actor->CheatManager && Actor->CheatManager->ScriptConsoleExec(Cmd, Ar, Actor->Pawn))
        return 1;
    if (Actor->ScriptConsoleExec(Cmd, Ar, Actor->Pawn))
        return 1;
    if (Actor->PlayerInput && Actor->PlayerInput->ScriptConsoleExec(Cmd, Ar, Actor->Pawn))
        return 1;
    APawn* Pawn = Actor->Pawn;
    if (Pawn)
    {
        if (Pawn->ScriptConsoleExec(Cmd, Ar, Pawn))
            return 1;
        if (Pawn->Weapon && Pawn->Weapon->ScriptConsoleExec(Cmd, Ar, Pawn))
            return 1;
        if (Pawn->PlayerReplicationInfo && Pawn->PlayerReplicationInfo->ScriptConsoleExec(Cmd, Ar, Pawn))
            return 1;
        if (ParseCommand(&Cmd, TEXT("LISTANIMS")))
        {
            while (*Cmd == TEXT(' '))
                Cmd++;
            UMesh* Mesh = Pawn->Mesh;
            if (*Cmd)
            {
                Mesh = static_cast<UMesh*>(UObject::StaticFindObject(UMesh::StaticClass(), ANY_PACKAGE, Cmd));
                if (!Mesh)
                {
                    Ar.Logf(TEXT("Mesh '%s' not found"), Cmd);
                    return 1;
                }
            }
            else if (!Mesh)
            {
                return 1;
            }
            const INT Count = Mesh->NumAnimSeqs();
            Ar.Logf(TEXT("%d anims for %s:"), Count, Mesh->GetFullName());
            for (INT i = 0; i < Count; i++)
                Ar.Logf(TEXT(" %s"), *Mesh->GetAnimSeq(i)->Name);
            return 1;
        }
    }
    return XLevel->Engine->Exec(Cmd, Ar);
}

// 0x0011d747. writes one input event to the replay being recorded.
static void RecordInputEvent(UInput::FInputReplay& Replay, INT State, INT Key, FLOAT Delta)
{
    INT Event[3];
    Event[0] = State;
    Event[1] = Key;
    *reinterpret_cast<FLOAT*>(&Event[2]) = Delta;
    Replay.ReadEvent(Event, 0);
}

// 0x0011d884
UBOOL UGameEngine::Key(UViewport* Viewport, BYTE iKey, TCHAR Unicode)
{
    if (!UEngine::Key(Viewport, iKey, Unicode))
        return 0;
    UInput::FInputReplay& Replay = Viewport->Input->Replay;
    if (Replay.Ar && Replay.bRecording)
        RecordInputEvent(Replay, 9, iKey, 0.f);
    return 1;
}

// 0x0011d8cc
void UGameEngine::MousePosition(UViewport* Viewport, DWORD Buttons, FLOAT X, FLOAT Y)
{
    UInput::FInputReplay& Replay = Viewport->Input->Replay;
    if (Replay.Ar && !Replay.bRecording && !Replay.bHasEvent)
        return;
    Viewport->WindowsMouseX = X;
    Viewport->WindowsMouseY = Y;
    if (Replay.Ar && Replay.bRecording)
    {
        RecordInputEvent(Replay, 9, 0xe4, X);
        RecordInputEvent(Replay, 9, 0xe5, Y);
    }
}

// 0x0011d93a. a playing movie takes the press; replays record or drive the rest.
UBOOL UGameEngine::InputEvent(UViewport* Viewport, INT iKey, INT State, FLOAT Delta)
{
    if (State != 0)
    {
        const UBOOL bMoviePlaying = Client && Client->IsMoviePlaying();
        if (bMoviePlaying && (State == 8 || State == 5))
            return 1;
        ElapsedInactiveTime = 0.f;
        ElapsedExitTime = 0.f;
        ElapsedAutoPauseTime = 0.f;
        ElapsedInactiveAttractTime = 0.f;
        if (bMoviePlaying)
        {
            if (!bMovieInterruptable)
                return 1;
            Client->StopMovie();
            if (bMovieDisassociatePads)
                Client->DisassociateViewportPads();
            return 1;
        }
    }

    UInput* Input = Viewport->Input;
    UInput::FInputReplay& Replay = Input->Replay;
    if (Replay.Ar)
    {
        if (!Replay.bRecording && !Replay.bHasEvent)
        {
            if (State != 1)
                return 1;
            if (iKey == 0x1b)
            {
                Replay.Stop();
                return 1;
            }
            if (iKey == 0x13)
            {
                // pause toggles; a paused single step resumes as paused.
                const UBOOL bWasPaused = Replay.bPaused && !Replay.Unknown18;
                Replay.bPaused = !bWasPaused;
                Replay.Unknown18 = 0;
                return 1;
            }
            if (iKey == 0x91 && Replay.bPaused && !Replay.Unknown18)
            {
                Replay.bPaused = 1;
                Replay.Unknown18 = 1;
            }
            return 1;
        }
        if (Replay.bRecording && State == 1 && iKey == 0xdc)
        {
            Replay.Stop();
            return 1;
        }
        if (Replay.bRecording)
            RecordInputEvent(Replay, State, iKey, Delta);
    }

    if (Replay.Ar && !Replay.bRecording && State == 9)
    {
        if (iKey == 0xe4)
            Viewport->WindowsMouseX = Delta;
        else if (iKey == 0xe5)
            Viewport->WindowsMouseY = Delta;
        else
            Key(Viewport, (BYTE)iKey, (TCHAR)iKey);
        return 1;
    }
    return UEngine::InputEvent(Viewport, iKey, State, Delta);
}

// 0x0011de3a. a full screen message drawn outside the normal frame.
void UGameEngine::DisplayError(const TCHAR* Message)
{
    static UBOOL bDrawing = 0;
    if (!Client || !Client->Viewports.Num())
        return;
    UViewport* Viewport = Client->Viewports[0];
    UCanvas* Canvas = Viewport->Canvas;
    if (!Viewport->RenDev || !Viewport->RI || !Canvas || bDrawing)
        return;

    bDrawing = 1;
    if (Viewport->Lock(nullptr, nullptr))
    {
        Viewport->RI->Clear(1, FColor(0, 0, 0, 255), 1, 1.f, 1, 0);
        Canvas->Update();

        const INT SavedX = Viewport->Unknown88;
        const INT SavedY = Viewport->Unknown8C;
        Viewport->Unknown88 = 0;
        Viewport->Unknown8C = 0;
        // the xbox also sizes the viewport to the full screen here; the pc (0x10415e20) leaves it
        Canvas->CurX = 0.f;
        Canvas->CurY = 100.f;
        // light blue: red 0x78, green 0xc8, blue 0xff (FColor takes blue first)
        Canvas->DrawColor = FColor(0xff, 0xc8, 0x78, 0xff);
        // with no message, the pc draws its string at 0xe48, which follows a 56 element array as
        // DiscReadError follows LevelMissionStartLevels
        Canvas->WrappedPrintf(Canvas->MedFont, 1, Message ? Message : *DiscReadError);
        Canvas->Flush();

        Viewport->Unknown88 = SavedX;
        Viewport->Unknown8C = SavedY;
        Canvas->Update();
        Viewport->Unlock();
        Viewport->Present();
    }
    bDrawing = 0;
}

// 0x0011e0f5
void UGameEngine::Serialize(FArchive& Ar)
{
    UEngine::Serialize(Ar);
    Ar << GLevel << GEntry << GPendingLevel;
}

// 0x0011ddb8. paused games and a visible windows mouse free the mouse unless forced.
void UGameEngine::UpdateMouseCapture(UBOOL bForce)
{
    UViewport* Viewport = Client ? Client->Viewports[0] : nullptr;
    if (!Viewport || !GLevel)
        return;
    const UBOOL bFree = GLevel->IsPaused() || Viewport->bShowWindowsMouse;
    if (!bForce)
    {
        if (bFree)
        {
            Viewport->SetMouseCapture(0, 0, 0);
            return;
        }
        if (!Client->CaptureMouse)
            return;
    }
    Viewport->SetMouseCapture(1, 1, 1);
}
