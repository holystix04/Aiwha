#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include "UnIMuse.h"
#include "UnAudio.h"

// the library's table of streamed sounds, and the glue that picks what plays from the game's state. nothing starts
// it but the audio subsystem. function names here are invented; the pc build keeps the same code (engine 0x103aa360
// to 0x103acf70), without names.

USound* USound::GetBattleWonMusic()
{
    GLog->Logf(TEXT("BattleWonMusic %s is NOT a MULTISOUND!!! "), GetName());
    return this;
}

USound* USound::GetBattleLostMusic()
{
    GLog->Logf(TEXT("BattleLostMusic %s is NOT a MULTISOUND!!! "), GetName());
    return this;
}

UBOOL USound::CanSelect(UBOOL bInBattle, BYTE Campaign) const
{
    if (BattleContext == (bInBattle ? 2 : 1))
        return 0;
    return MinCampaign <= Campaign && Campaign <= MaxCampaign;
}

USound* USoundMultiple::SelectSound(BYTE Campaign, INT Flags)
{
    const INT Count = Sounds.Num();
    if (Count < 1)
    {
        GLog->Logf(TEXT("SoundMultiple %s has no members!"), GetName());
        return nullptr;
    }
    // SelectionStyle 1 plays them in order
    if (SelectionStyle == 1)
    {
        RenderedSound = Sounds[WhichSound];
        if (++WhichSound == Count)
            WhichSound = 0;
        return RenderedSound;
    }
    if (FirstSound && bFirstTime)
    {
        bFirstTime = 0;
        RenderedSound = FirstSound;
        return FirstSound;
    }
    const UBOOL bInBattle = (Flags & 0x200) != 0;
    if (!bCheckedRestrictions)
    {
        TotalLikelihood = 0.f;
        bCheckedRestrictions = 1;
        bAccurateTotalLikelihood = 1;
        for (INT i = 0; i < Sounds.Num(); i++)
        {
            USound* Sound = Sounds[i];
            if (!Sound)
                continue;
            TotalLikelihood += Sound->Likelihood;
            if (Sound->BattleContext || Sound->MinCampaign || Sound->MaxCampaign != 0xff)
                bAccurateTotalLikelihood = 0;
        }
    }
    if (!bAccurateTotalLikelihood)
    {
        TotalLikelihood = 0.f;
        for (INT i = 0; i < Count; i++)
            if (Sounds[i] && Sounds[i]->CanSelect(bInBattle, Campaign))
                TotalLikelihood += Sounds[i]->Likelihood;
    }
    // both builds roll the pick with the seeded generator, appSRand (pc engine 0x103d1f80).
    const FLOAT Pick = appSRand() * TotalLikelihood;
    FLOAT Sum = 0.f;
    RenderedSound = Sounds[0];
    for (INT i = 0; i < Sounds.Num(); i++)
    {
        if (Sounds[i] && Sounds[i]->CanSelect(bInBattle, Campaign))
        {
            Sum += Sounds[i]->Likelihood;
            if (Pick < Sum)
            {
                RenderedSound = Sounds[i];
                break;
            }
        }
    }
    return RenderedSound;
}

// 0x004df590
static FIMuseLibrary* GIMuseLibrary;
// 0x004df594
static void (*GIMuseDoneCallback)(USound*);
// 0x004df598
static INT GIMuseNumPaths;
// 0x004db590
static ANSICHAR GIMusePaths[16][1024];

// 0x001a6577
void IMuseSetDoneCallback(void (*Callback)(USound*))
{
    GIMuseDoneCallback = Callback;
}

// 0x001a657e
void IMuseClearPaths()
{
    GIMuseNumPaths = 0;
}

// 0x001a6586
static void IMuseLog(const TCHAR* Message)
{
    GLog->Logf(TEXT("%s"), Message);
}

// port: a dev aid, AIWHA_IMUSE_TRACE=1 logs what the music is switched to and why, with the game time
static void IMuseTrace(const TCHAR* What, UObject* Object, INT Value = 0)
{
    static const char* Trace = getenv("AIWHA_IMUSE_TRACE");
    if (!Trace || !*Trace || *Trace == '0')
        return;
    GLog->Logf(TEXT("IMT: %.1f %s %s %d"), GIMuseLevelInfo ? GIMuseLevelInfo->TimeSeconds : -1.f, What, Object ? Object->GetPathName() : TEXT("none"), Value);
}

// 0x001a66d4. each path ends in a backslash.
void IMuseAddPath(const ANSICHAR* Path)
{
    ANSICHAR* Dest = GIMusePaths[GIMuseNumPaths];
    std::snprintf(Dest, 1024, "%s", Path);
    const size_t Length = std::strlen(Dest);
    if (Length == 0 || Dest[Length - 1] != '\\')
        std::strcat(Dest, "\\");
    if (++GIMuseNumPaths > 15)
    {
        IMuseLog(TEXT("Warning: PathUtil MAX_NUM_PATHS must be increased.\n"));
        GIMuseNumPaths = 15;
    }
}

// finds a playing or queued source by id
static FAbstractSource* IMuseFindSource(INT Id)
{
    UAudioSubsystem* Audio = GAudioSubsystem;
    for (INT i = 0; i < Audio->GetSourceCount(); i++)
    {
        FAbstractSource* Source = Audio->GetSourceByIndex(i);
        if (Source->Id == Id)
            return Source;
    }
    for (INT i = 0; i < Audio->QueuedSources.Num(); i++)
        if (Audio->QueuedSources[i]->Id == Id)
            return Audio->QueuedSources[i];
    return nullptr;
}

// 0x001a6672
static INT IMusePlay(USound* Sound, UBOOL bStartSilent)
{
    if (!Sound)
        return 0;
    return GAudioSubsystem->PlayUSound(nullptr, Sound, FVector(0.f, 0.f, 0.f), 0x4102, bStartSilent ? 0.f : -1.f, 0, 0.f);
}

// 0x001a6752
static void IMuseStopChannel(INT Handle)
{
    FAbstractSource* Source = IMuseFindSource(Handle);
    if (Source && Source->Sound)
        GAudioSubsystem->StopSound(nullptr, Source->Sound, 0.f);
}

// 0x001a67d2
static void IMusePauseChannel(INT Handle, UBOOL bPause)
{
    FAbstractSource* Source = IMuseFindSource(Handle);
    if (Source && Source->Sound)
        GAudioSubsystem->PauseSound(nullptr, Source->Sound, bPause);
}

// 0x001a6857
static void IMuseRestartChannel(INT Handle)
{
    FAbstractSource* Source = IMuseFindSource(Handle);
    if (Source && Source->Sound)
        GAudioSubsystem->PlayUSound(nullptr, Source->Sound, FVector(0.f, 0.f, 0.f), 0x4102, -1.f, 0, 0.f);
}

// 0x001a6905
static void IMuseFadeChannel(INT Handle)
{
    FAbstractSource* Source = IMuseFindSource(Handle);
    if (Source && Source->Sound)
    {
        FLOAT FadeTime = -1.f;
        if (Source->Sound->Parent)
            FadeTime = Source->Sound->Parent->GetFadeOutTime();
        GAudioSubsystem->StopSound(nullptr, Source->Sound, FadeTime);
    }
}

// 0x001a69aa
static UBOOL IMuseChannelDone(INT Handle)
{
    FAbstractSource* Source = IMuseFindSource(Handle);
    return Source ? Source->IsFinished() : 1;
}

// 0x001a6a17
static UBOOL IMuseChannelPaused(INT Handle)
{
    FAbstractSource* Source = IMuseFindSource(Handle);
    return Source ? Source->IsPaused() : 0;
}

// 0x001a65de
FIMuseState::FIMuseState(const ANSICHAR* InName, USound* InSound, FIMuseState* InNext, const ANSICHAR* Type)
    : Sound(InSound), Volume(0.f), FadeMode(0), Handle(0), Next(InNext)
{
    std::snprintf(Name, sizeof(Name), "%s", InName);
    bEpisode = appStricmp(Type, "episode") == 0;
    bOverlay = appStricmp(Type, "overlay") == 0;
    bState = !bEpisode && !bOverlay;
}

// 0x001a6a83
void FIMuseState::Stop()
{
    if (!Handle)
        return;
    FadeMode = 0;
    Volume = 0.f;
    IMusePauseChannel(Handle, 1);
    IMuseStopChannel(Handle);
    Handle = 0;
}

// 0x001a6e02. a state for every streamed sound; the file name's _ suffix gives its type.
FIMuseLibrary::FIMuseLibrary() : First(nullptr), bValid(0)
{
    for (INT i = 0; i < GObjObjects.Num(); i++)
    {
        USoundStreamed* Sound = Cast<USoundStreamed>(GObjObjects[i]);
        if (!Sound)
            continue;
        const TCHAR* Name = Sound->GetFilename();
        if (!Name)
            Name = TEXT("");
        const ANSICHAR* Suffix = std::strrchr(Name, '_');
        const ANSICHAR* Type = "state";
        if (Suffix)
        {
            if (appStricmp(Suffix, "_ep") == 0)
                Type = "episode";
            else if (appStricmp(Suffix, "_ol") == 0)
                Type = "overlay";
        }
        First = new FIMuseState(Name, Sound, First, Type);
    }
    if (First)
        bValid = 1;
}

// 0x001a6abf
void FIMuseLibrary::StopAll()
{
    if (bValid)
        for (FIMuseState* State = First; State; State = State->Next)
            State->Stop();
}

// 0x001a6d99, with the deleting form 0x001a6dc8.
FIMuseLibrary::~FIMuseLibrary()
{
    StopAll();
    while (First)
    {
        FIMuseState* Next = First->Next;
        delete First;
        First = Next;
    }
    bValid = 0;
}

// 0x001a65bf
static FIMuseState* IMuseFindState(USound* Sound)
{
    if (!GIMuseLibrary)
        return nullptr;
    FIMuseState* State = GIMuseLibrary->First;
    while (State && State->Sound != Sound)
        State = State->Next;
    return State;
}

// 0x001a6add
static UBOOL IMuseStart(USound* Sound, UBOOL bStartSilent)
{
    FIMuseState* State = IMuseFindState(Sound);
    if (!State)
        return 0;
    if (!State->Handle)
    {
        State->Handle = IMusePlay(State->Sound, bStartSilent);
        if (State->Handle)
            State->FadeMode = 1;
        return !IMuseChannelDone(State->Handle);
    }
    if (IMuseChannelDone(State->Handle))
    {
        State->FadeMode = 1;
        IMuseRestartChannel(State->Handle);
    }
    return 1;
}

// 0x001a6b49
static void IMuseFadeOthers(USound* Sound)
{
    for (FIMuseState* State = GIMuseLibrary->First; State; State = State->Next)
        if (State->Sound != Sound && State->Handle && State->FadeMode != 2)
        {
            State->FadeMode = 2;
            IMuseFadeChannel(State->Handle);
        }
}

// 0x001a6b8b. the sound takes over from everything else.
UBOOL IMuseSwitchTo(USound* Sound, UBOOL bStartSilent)
{
    IMuseTrace(TEXT("switch"), Sound, bStartSilent);
    if (!GIMuseLibrary)
        return 0;
    IMuseFadeOthers(Sound);
    return IMuseStart(Sound, bStartSilent);
}

// 0x001a6bad. the sound joins what plays.
UBOOL IMuseAdd(USound* Sound, UBOOL bStartSilent)
{
    return GIMuseLibrary ? IMuseStart(Sound, bStartSilent) : 0;
}

// 0x001a6bc0
void IMuseUpdate()
{
    if (!GIMuseLibrary)
        return;
    for (FIMuseState* State = GIMuseLibrary->First; State; State = State->Next)
    {
        if (!State->Handle)
            continue;
        State->Volume = 1.f;
        if (IMuseChannelDone(State->Handle))
        {
            State->Stop();
            if (GIMuseDoneCallback)
                GIMuseDoneCallback(State->Sound);
        }
    }
}

// 0x001a6c15
void IMusePauseAll()
{
    if (!GIMuseLibrary)
        return;
    for (FIMuseState* State = GIMuseLibrary->First; State; State = State->Next)
        if (State->Handle && !IMuseChannelDone(State->Handle) && !IMuseChannelPaused(State->Handle))
            IMusePauseChannel(State->Handle, 1);
}

// 0x001a6c62
void IMuseResumeAll()
{
    if (!GIMuseLibrary)
        return;
    for (FIMuseState* State = GIMuseLibrary->First; State; State = State->Next)
        if (State->Handle && IMuseChannelPaused(State->Handle))
            IMusePauseChannel(State->Handle, 0);
}

// 0x001a6ca0
void IMuseStopAll()
{
    if (GIMuseLibrary)
        GIMuseLibrary->StopAll();
}

// 0x001a6cb0. seconds played, -1 when it is not playing. the channel's clock is the audio subsystem's.
FLOAT IMuseGetPosition(USound* Sound)
{
    FIMuseState* State = IMuseFindState(Sound);
    if (!State || !State->Handle)
        return -1.f;
    FAbstractSource* Source = IMuseFindSource(State->Handle);
    return Source ? static_cast<FLOAT>(Source->StartTime) : -1.f;
}

// 0x001a6de9
void IMuseShutdown()
{
    delete GIMuseLibrary;
    GIMuseLibrary = nullptr;
}

// 0x001a6f04. the xbox reads the new object even when its allocation failed.
UBOOL IMuseInit()
{
    if (GIMuseLibrary)
        return 0;
    GIMuseLibrary = new FIMuseLibrary();
    if (GIMuseLibrary->bValid)
        return 1;
    delete GIMuseLibrary;
    GIMuseLibrary = nullptr;
    return 0;
}

// glue: the level's music state decides what plays. every entry point checks that iMUSE runs and the level has a state.
UBOOL GIMuseBlockStart;       // 0x004ab454
static UBOOL GIMuseRestartBattle;    // 0x004ab455
static FLOAT GIMuseBattleEndTime;    // 0x004ab468

static UIMuseStateInfo* MusicState()
{
    return GIMuseStarted && GIMuseLevelInfo ? GIMuseLevelInfo->MusicState : nullptr;
}

// 0x00179126. fades the room in again ahead of its end when it isn't playing already.
void IMuseCheckRoomEnd()
{
    UIMuseStateInfo* State = MusicState();
    if (!State || !State->mCurrentEpisode || State->mCurrentEpisode->GetFadeOutTime() == 0.f || !State->mCurrentRoom)
        return;
    const FLOAT Position = IMuseGetPosition(State->mCurrentEpisode);
    if (0.f < Position && State->mCurrentEpisode->GetDuration() - Position < State->mCurrentEpisode->GetFadeOutTime() &&
        IMuseGetPosition(State->mCurrentRoom) < 0.f)
        IMuseSwitchTo(State->mCurrentRoom, 0);
}

// 0x001791f3
void IMusePause()
{
    if (GIMuseStarted)
        IMusePauseAll();
}

// 0x00179202
void IMuseResume()
{
    if (GIMuseStarted)
        IMuseResumeAll();
}

// 0x00179211
static void ClearOverlay()
{
    UIMuseStateInfo* State = MusicState();
    if (State && State->mCurrentOverlay)
    {
        State->mCurrentOverlay->Parent = nullptr;
        State->mCurrentOverlay = nullptr;
    }
}

// 0x00179247
void IMuseSetOverlayParams(USound* Overlay, INT MinTime, INT MaxTime, INT StartupDelay)
{
    if (UIMuseStateInfo* State = MusicState())
    {
        State->CurrentOverlayMultiSound = Overlay;
        State->mMinOverlayTime = MinTime;
        State->mMaxOverlayTime = MaxTime;
        State->mOverlayStartupDelay = StartupDelay;
    }
}

// 0x0017929b
void IMuseSetBattleMusic(USound* Music)
{
    if (GIMuseLevelInfo)
        GIMuseLevelInfo->BattleMusic = Music;
}

// 0x001792ab
void IMuseSetBattleBaddieThreshold(INT Threshold)
{
    if (GIMuseLevelInfo)
        GIMuseLevelInfo->BattleBaddieThreshold = Threshold;
}

// 0x001792bb
void IMuseSetBattleCriteria(BYTE Criteria)
{
    if (GIMuseLevelInfo)
        GIMuseLevelInfo->BattleCriteria = Criteria;
}

// 0x001792cb
void IMuseSetBattleRadiusInner(INT Radius)
{
    if (GIMuseLevelInfo)
        GIMuseLevelInfo->BattleRadiusInner = static_cast<FLOAT>(Radius);
}

// 0x001792e1
void IMuseSetBattleRadiusOuter(INT Radius)
{
    if (GIMuseLevelInfo)
        GIMuseLevelInfo->BattleRadiusOuter = static_cast<FLOAT>(Radius);
}

// 0x001792f7. the first player's pawn.
static void FindPlayerPawn()
{
    if (!GIMuseLevelInfo)
        return;
    for (AController* C = GIMuseLevelInfo->ControllerList; C; C = C->nextController)
        if (C->bIsPlayer)
        {
            GIMusePlayerPawn = C->Pawn;
            return;
        }
}

// 0x00179328
void IMuseSetOverlaySound(USound* Overlay)
{
    if (UIMuseStateInfo* State = MusicState())
        State->CurrentOverlayMultiSound = Overlay;
}

// 0x00179348
static void UpdatePlayerDownLoop()
{
    UIMuseStateInfo* State = MusicState();
    if (!State)
        return;
    State->mPlayerDownLoopID = nullptr;
    if (GIMuseLevelInfo->BattleMusic && GIMuseLevelInfo->BattleMusic->GetBattleLostMusic())
        State->mPlayerDownLoopID = GIMuseLevelInfo->BattleMusic->GetBattleLostMusic();
}

// 0x0017943c
static void ScheduleOverlay(UBOOL bStartupDelay)
{
    UIMuseStateInfo* State = MusicState();
    if (!State || !State->CurrentOverlayMultiSound || State->mCurrentEpisode || State->CurrentBattleTrio || !GIMusePlayerPawn ||
        GIMusePlayerPawn->AppearsDead())
        return;
    // both builds roll the wait with appSRand (pc engine 0x103ab5e0).
    const FLOAT Spread = appSRand() * static_cast<FLOAT>(State->mMaxOverlayTime - State->mMinOverlayTime);
    State->mNextOverlayTime = static_cast<INT>(appSeconds() + static_cast<DOUBLE>(State->mMinOverlayTime) + Spread);
    if (bStartupDelay)
        State->mNextOverlayTime += State->mOverlayStartupDelay;
    ClearOverlay();
}

// 0x001794ec
static void ResetBattleTimer()
{
    if (!GIMuseLevelInfo || !GIMuseLevelInfo->MusicState)
        return;
    // both builds put the next battle update a second ahead.
    GIMuseLevelInfo->MusicState->mNextBattleUpdateTime = static_cast<INT>(appSeconds() + 1.0);
    UpdatePlayerDownLoop();
}

// 0x00179523
static UBOOL BaddiesAllDead()
{
    UIMuseStateInfo* State = MusicState();
    if (!State)
        return 1;
    for (INT i = 0; i < State->mBattleBaddies.Num(); i++)
        if (State->mBattleBaddies[i] && !State->mBattleBaddies[i]->AppearsDead())
            return 0;
    return !State->BattleZone || State->BattleZone->eventAreFactoriesExhausted();
}

// 0x0017959b
void IMuseSetRoom(USound* Room, UBOOL bStartSilent)
{
    IMuseTrace(TEXT("room"), Room, bStartSilent);
    UIMuseStateInfo* State = MusicState();
    if (!State)
        return;
    if (!State->mCurrentEpisode && !State->CurrentBattleTrio)
    {
        const UBOOL bNewRoom = State->mCurrentRoom != Room;
        if (bNewRoom)
        {
            IMuseSwitchTo(Room, bStartSilent);
            if (State->mCurrentRoom)
                State->mCurrentRoom->DoneFadeOverrides();
        }
        // pc (engine 0x103ab870): a new room's first overlay also waits the environment's startup delay.
        ScheduleOverlay(bNewRoom);
    }
    State->mCurrentRoom = Room;
}

// 0x00179611. multisounds are followed down to a real sound.
static void StartOverlay()
{
    UIMuseStateInfo* State = MusicState();
    if (!State || !State->CurrentOverlayMultiSound || State->mCurrentEpisode || State->mCurrentOverlay)
        return;
    USound* Sound = State->CurrentOverlayMultiSound->SelectSound(0, 0);
    while (Sound && Sound->IsA(USoundMultiple::StaticClass()))
        Sound = Sound->SelectSound(0, 0);
    if (!IMuseAdd(Sound, 0))
    {
        ScheduleOverlay(0);
        return;
    }
    State->mCurrentOverlay = Sound;
    if (Sound && State->mCurrentRoom)
        Sound->Parent = State->mCurrentRoom;
}

// 0x001796c9. the xbox passes -1 as NextRoom to keep the room, here bKeepRoom.
void IMuseStartEpisode(USound* Episode, USound* NextRoom, UBOOL bKeepRoom)
{
    UIMuseStateInfo* State = MusicState();
    if (!State || State->mCurrentEpisode)
        return;
    State->mCurrentEpisode = Episode;
    IMuseSwitchTo(Episode, 0);
    if (!bKeepRoom)
        IMuseSetRoom(NextRoom, 0);
    ClearOverlay();
    State->CurrentBattleTrio = nullptr;
}

// 0x0017971c
void IMuseEndEpisode(UBOOL bRestartRoom)
{
    UIMuseStateInfo* State = MusicState();
    if (!State || !State->mCurrentEpisode)
        return;
    USound* Episode = State->mCurrentEpisode;
    State->mCurrentEpisode = nullptr;
    if (bRestartRoom)
    {
        IMuseSwitchTo(State->mCurrentRoom, 0);
        ScheduleOverlay(0);
    }
    if (Episode)
        Episode->DoneFadeOverrides();
}

// 0x0017977a
void IMuseStopMusic()
{
    UIMuseStateInfo* State = MusicState();
    if (!State)
        return;
    State->mCurrentRoom = nullptr;
    IMuseEndEpisode(0);
    ClearOverlay();
    State->CurrentBattleTrio = nullptr;
    State->mbPlayerDown = 0;
    IMuseStopAll();
}

// 0x001797ca
static void CheckOverlayTime()
{
    UIMuseStateInfo* State = MusicState();
    if (!State || !State->mNextOverlayTime || !(static_cast<DOUBLE>(State->mNextOverlayTime) <= appSeconds()))
        return;
    State->mNextOverlayTime = 0;
    if (!State->mCurrentEpisode && !State->CurrentBattleTrio)
        StartOverlay();
}

// 0x00179820
static void FindBattleZone()
{
    UIMuseStateInfo* State = MusicState();
    if (!State)
        return;
    State->BattleZone = nullptr;
    if (!GIMusePlayerPawn)
        return;
    for (INT i = 0; i < GIMusePlayerPawn->Touching.Num(); i++)
    {
        AActor* Touched = GIMusePlayerPawn->Touching[i];
        if (Touched && Touched->IsA(AEngineBattleVolume::StaticClass()))
        {
            State->BattleZone = static_cast<AEngineBattleVolume*>(Touched);
            return;
        }
    }
}

// 0x001799e3. starts everything over on a new level; the battle restarts on the next update.
static void ResetMusic()
{
    ResetBattleTimer();
    if (!GIMuseLevelInfo || !GIMuseLevelInfo->MusicState)
        return;
    UIMuseStateInfo* State = GIMuseLevelInfo->MusicState;
    if (State->mCurrentEpisode)
    {
        USound* Episode = State->mCurrentEpisode;
        State->mCurrentEpisode = nullptr;
        IMuseStartEpisode(Episode, nullptr, 1);
    }
    if (State->mCurrentOverlay && State->CurrentOverlayMultiSound)
    {
        State->mCurrentOverlay = nullptr;
        StartOverlay();
    }
    if (State->mCurrentRoom)
    {
        USound* Room = State->mCurrentRoom;
        State->mCurrentRoom = nullptr;
        IMuseSetRoom(Room, 1);
    }
    if (State->CurrentBattleTrio)
        GIMuseRestartBattle = 1;
}

// 0x00179a6c
void IMuseStop()
{
    if (GIMuseStarted)
    {
        IMuseStopMusic();
        IMuseShutdown();
        IMuseClearPaths();
        GIMuseStarted = 0;
    }
    GIMuseLevelInfo = nullptr;
}

// 0x00179a93. Result 0 back to the room, 1 won, 2 lost.
static void EndBattle(INT Result)
{
    IMuseTrace(TEXT("endbattle"), nullptr, Result);
    UIMuseStateInfo* State = MusicState();
    if (!State || !State->CurrentBattleTrio || State->mCurrentEpisode)
        return;
    if (Result == 2)
    {
        if (USound* Lost = State->CurrentBattleTrio->GetBattleLostMusic())
        {
            IMuseStartEpisode(Lost, nullptr, 0);
        }
        else
        {
            IMuseSetRoom(nullptr, 0);
            Result = 0;
        }
    }
    else if (Result == 1)
    {
        // both builds keep the room under the won music (NextRoom -1); only the lost music clears it.
        if (USound* Won = State->CurrentBattleTrio->GetBattleWonMusic())
            IMuseStartEpisode(Won, nullptr, 1);
        else
            Result = 0;
    }
    State->CurrentBattleTrio = nullptr;
    if (Result == 0)
    {
        if (State->mActiveBattleCueID)
            State->mActiveBattleCueID->SetFadeOverrides(5.f, 0, 5.f, 0);
        IMuseSwitchTo(State->mCurrentRoom, 0);
        ScheduleOverlay(0);
        if (State->mActiveBattleCueID)
            State->mActiveBattleCueID->DoneFadeOverrides();
    }
    State->mBattleBaddies.Empty();
    State->BattleZone = nullptr;
}

// 0x00179c01
static void PruneBaddies()
{
    UIMuseStateInfo* State = MusicState();
    if (!State)
        return;
    for (INT i = 0; i < State->mBattleBaddies.Num(); i++)
    {
        APawn* Baddie = State->mBattleBaddies[i];
        if (!Baddie || Baddie->AppearsDead() || Baddie->bDeleteMe)
            State->mBattleBaddies.Remove(i--);
    }
}

// 0x00179ced. what plays now, last added first.
static void GetActiveSounds(TArray<USound*>& Sounds)
{
    UIMuseStateInfo* State = MusicState();
    if (!State)
        return;
    if (State->CurrentBattleTrio && State->mActiveBattleCueID)
        Sounds.Insert(0, 1, sizeof(USound*)), Sounds[0] = State->mActiveBattleCueID;
    if (State->mCurrentEpisode)
        Sounds.Insert(0, 1, sizeof(USound*)), Sounds[0] = State->mCurrentEpisode;
    if (State->mCurrentRoom)
        Sounds.Insert(0, 1, sizeof(USound*)), Sounds[0] = State->mCurrentRoom;
    if (State->mCurrentOverlay)
        Sounds.Insert(0, 1, sizeof(USound*)), Sounds[0] = State->mCurrentOverlay;
}

// 0x00179e81
static void PlayerWentDown()
{
    UIMuseStateInfo* State = MusicState();
    if (!State)
        return;
    if (!State->mPlayerDownLoopID)
        UpdatePlayerDownLoop();
    if (!State->mPlayerDownLoopID)
        return;
    TArray<USound*> Sounds;
    GetActiveSounds(Sounds);
    for (INT i = 0; i < Sounds.Num(); i++)
        Sounds[i]->SetFadeOverrides(0.f, 0, State->mPlayerDownLoopID->GetFadeInTime(), 0);
    IMuseSwitchTo(State->mPlayerDownLoopID, 0);
    for (INT i = 0; i < Sounds.Num(); i++)
        Sounds[i]->DoneFadeOverrides();
    IMuseEndEpisode(0);
    ClearOverlay();
    State->mbPlayerDown = 1;
}

// 0x00179f8a. pc (engine 0x103ac1c0): ends the battle as won, so the battle's won music plays.
void IMuseEndBattleWon()
{
    EndBattle(1);
}

// 0x00179f92
void IMuseEnableBattleEngine(UBOOL bEnable)
{
    IMuseTrace(TEXT("battleengine"), GIMuseLevelInfo ? GIMuseLevelInfo->BattleMusic : nullptr, bEnable);
    UIMuseStateInfo* State = MusicState();
    if (!State)
        return;
    if (bEnable)
    {
        State->mbBattleEngineEnabled = 1;
        return;
    }
    EndBattle(0);
    State->mbBattleEngineEnabled = 0;
}

// 0x001799a1
static void OnSoundDone(USound* Sound)
{
    UIMuseStateInfo* State = MusicState();
    if (!State)
        return;
    if (Sound == State->mCurrentEpisode)
    {
        IMuseEndEpisode(1);
    }
    else if (Sound == State->mCurrentOverlay)
    {
        ScheduleOverlay(0);
        if (Sound)
            Sound->Parent = nullptr;
    }
}

// 0x00179fd0, over the object iterators 0x0017989f, 0x001798f5 and 0x0017994b.
static void ClearMusicUsedUp()
{
    for (INT i = 0; i < GObjObjects.Num(); i++)
    {
        UObject* Object = GObjObjects[i];
        UClass* AudioClass = nullptr;
        if (UAudioEnvironment* Environment = Cast<UAudioEnvironment>(Object))
            Environment->bMusicUsedUp = 0;
        else if (AZoneInfo* Zone = Cast<AZoneInfo>(Object))
            AudioClass = Zone->ZoneAudioClass;
        else if (APhysicsVolume* Volume = Cast<APhysicsVolume>(Object))
            AudioClass = Volume->AudioClass;
        if (AudioClass)
            if (UAudioEnvironment* Defaults = Cast<UAudioEnvironment>(AudioClass->GetDefaultObject()))
                Defaults->bMusicUsedUp = 0;
    }
}

// 0x0017a09e
void IMuseStartLevel(ALevelInfo* Level)
{
    IMuseTrace(TEXT("startlevel"), Level, GIMuseBlockStart);
    if (GIMuseBlockStart)
        return;
    if (GIMuseStarted)
        IMuseStop();
    IMuseAddPath("data\\");
    if (!IMuseInit())
    {
        IMuseLog(TEXT("ERROR: iMUSE init failed!!\n"));
        IMuseClearPaths();
        return;
    }
    IMuseSetDoneCallback(OnSoundDone);
    ClearMusicUsedUp();
    GIMusePlayerPawn = nullptr;
    if (GIMuseLevelInfo != Level)
    {
        GIMuseLevelInfo = Level;
        FindPlayerPawn();
    }
    GIMuseStarted = 1;
    ResetMusic();
}

// 0x0017a11a. whether the battle criteria hold, noting who counts as a baddie. bInBattle is the caller's flag.
static UBOOL CheckBattle(UBOOL bForce)
{
    UIMuseStateInfo* State = MusicState();
    if (!State)
        return 0;
    const UBOOL bBattle = State->CurrentBattleTrio || bForce;
    FLOAT Radius = GIMuseLevelInfo->BattleRadiusOuter;
    if (!State->CurrentBattleTrio)
        Radius = GIMuseLevelInfo->BattleRadiusInner;
    INT InCombat = 0;
    INT InRange = 0;
    for (AController* C = GIMuseLevelInfo->ControllerList; C; C = C->nextController)
    {
        if (!C->IsA(AAIController::StaticClass()) || !C->Pawn || !GIMusePlayerPawn || GIMusePlayerPawn->GetRelationTowards(C->Pawn) != 0)
            continue;
        // both builds ask the pawns whether they touch the zone (Actor.IsInVolume), and while the player is in the
        // zone during a battle only the baddies in it count.
        AEngineBattleVolume* Zone = State->BattleZone;
        if (Zone && bBattle && GIMusePlayerPawn->eventIsInVolume(Zone))
        {
            if (C->Pawn->eventIsInVolume(Zone))
            {
                InCombat++;
                InRange++;
                State->mBattleBaddies.AddUniqueItem(C->Pawn);
            }
            continue;
        }
        if (Zone && !bBattle && !C->Pawn->eventIsInVolume(Zone))
            continue;
        const BYTE Criteria = GIMuseLevelInfo->BattleCriteria;
        UBOOL bCombat = 0;
        if ((Criteria == 0 || Criteria == 2) && C->InAttackState)
        {
            InCombat++;
            bCombat = 1;
        }
        UBOOL bNear = 0;
        if ((Criteria == 1 || (Criteria == 2 && bCombat)) && !C->Pawn->AppearsDead() &&
            (C->Pawn->Location - GIMusePlayerPawn->Location).SizeSquared() < Radius * Radius)
        {
            InRange++;
            bNear = 1;
        }
        if ((GIMuseLevelInfo->BattleCriteria == 0 && bCombat) || (GIMuseLevelInfo->BattleCriteria == 1 && bNear) || (bCombat && bNear))
            State->mBattleBaddies.AddUniqueItem(C->Pawn);
    }
    const INT Threshold = bBattle ? 1 : GIMuseLevelInfo->BattleBaddieThreshold;
    if (!GIMusePlayerPawn || GIMusePlayerPawn->AppearsDead())
        return 0;
    if (State->BattleZone && bBattle && GIMusePlayerPawn->eventIsInVolume(State->BattleZone))
        return InCombat > 0 || !State->BattleZone->eventAreFactoriesExhausted();
    if (GIMuseLevelInfo->BattleCriteria == 0)
        return InCombat >= Threshold;
    if (GIMuseLevelInfo->BattleCriteria == 1)
        return InRange >= Threshold;
    return InCombat >= Threshold && InRange >= Threshold;
}

// 0x0017a412
static void PlayerGotUp(UBOOL bToRoom)
{
    UIMuseStateInfo* State = MusicState();
    if (!State)
        return;
    if (!bToRoom)
    {
        if (!State->CurrentBattleTrio)
        {
            IMuseSwitchTo(State->mCurrentRoom, 0);
            ScheduleOverlay(0);
        }
        else if (CheckBattle(0))
        {
            IMuseSwitchTo(State->mActiveBattleCueID, 0);
        }
        else
        {
            // pc (engine 0x103acba0): the player got up again, so the battle was not lost: back to the room.
            EndBattle(0);
        }
    }
    else
    {
        IMuseSetRoom(nullptr, 0);
        if (State->CurrentBattleTrio)
            EndBattle(2);
    }
    State->mbPlayerDown = 0;
}

// 0x0017a4a7
static void StartBattle(UBOOL bForce)
{
    UIMuseStateInfo* State = MusicState();
    if (!State || !GIMuseLevelInfo->BattleMusic || State->mCurrentEpisode || State->CurrentBattleTrio)
        return;
    FindBattleZone();
    if (State->BattleZone)
    {
        State->mBattleBaddies.Empty();
        if (!CheckBattle(bForce))
        {
            State->BattleZone = nullptr;
            return;
        }
    }
    State->CurrentBattleTrio = GIMuseLevelInfo->BattleMusic->SelectSound(0, 0);
    IMuseTrace(TEXT("startbattle"), State->CurrentBattleTrio, bForce);
    if (State->CurrentBattleTrio)
    {
        State->mActiveBattleCueID = State->CurrentBattleTrio->SelectSound(0, 0);
        IMuseSwitchTo(State->mActiveBattleCueID, 0);
        ClearOverlay();
    }
}

// 0x0017a5a1
UBOOL IMuseStartBattleInZone()
{
    UIMuseStateInfo* State = MusicState();
    if (!State)
        return 0;
    FindBattleZone();
    if (!State->BattleZone)
        return 0;
    StartBattle(1);
    if (State->CurrentBattleTrio)
        return 1;
    State->BattleZone = nullptr;
    return 0;
}

// 0x0017a5f7. once a second.
static void UpdateBattle()
{
    UIMuseStateInfo* State = MusicState();
    if (!State || !GIMuseLevelInfo->BattleMusic)
        return;
    if (!GIMusePlayerPawn)
        FindPlayerPawn();
    const INT Now = static_cast<INT>(appSeconds());
    if (Now < State->mNextBattleUpdateTime)
        return;
    State->mNextBattleUpdateTime = Now + 1;
    if (GIMusePlayerPawn)
    {
        const UBOOL bIncapacitated = GIMusePlayerPawn->bIncapacitated;
        if (bIncapacitated && !State->mbPlayerDown)
            PlayerWentDown();
        else if (State->mbPlayerDown && !bIncapacitated)
            PlayerGotUp(GIMusePlayerPawn->AppearsDead());
    }
    if (State->mbPlayerDown || !State->mbBattleEngineEnabled)
        return;
    const UBOOL bInBattle = State->CurrentBattleTrio != nullptr;
    if (bInBattle)
        PruneBaddies();
    const UBOOL bCriteria = CheckBattle(0);
    static INT LastBaddies = -1;
    if (State->mBattleBaddies.Num() != LastBaddies)
    {
        LastBaddies = State->mBattleBaddies.Num();
        IMuseTrace(bCriteria ? TEXT("baddies, battle") : TEXT("baddies"), GIMuseLevelInfo->BattleMusic, LastBaddies);
    }
    if (!bInBattle)
    {
        if (bCriteria)
            StartBattle(0);
        else
            State->mBattleBaddies.Empty();
        return;
    }
    if (bCriteria)
    {
        GIMuseBattleEndTime = 0.f;
        return;
    }
    INT Outcome = 0;
    if (BaddiesAllDead())
    {
        Outcome = 1;
        EndBattle(1);
    }
    else if (!GIMusePlayerPawn || GIMusePlayerPawn->AppearsDead())
    {
        Outcome = 2;
    }
    const FLOAT Seconds = static_cast<FLOAT>(appSeconds());
    if (GIMuseBattleEndTime == 0.f)
    {
        if (Outcome == 0)
            GIMuseBattleEndTime = Seconds + 2.f;
        else if (Outcome == 1)
            GIMuseBattleEndTime = Seconds;
    }
    if (GIMuseBattleEndTime < Seconds)
        EndBattle(Outcome);
}

// 0x0017a7af
void IMuseTick()
{
    if (!GIMuseStarted)
        return;
    if (GIMuseRestartBattle && GIMuseLevelInfo && GIMuseLevelInfo->MusicState)
    {
        GIMuseRestartBattle = 0;
        GIMuseLevelInfo->MusicState->CurrentBattleTrio = nullptr;
        // pc (engine 0x103acf70): forced, as the battle was already on in the saved game.
        StartBattle(1);
    }
    IMuseUpdate();
    CheckOverlayTime();
    IMuseCheckRoomEnd();
    UpdateBattle();
}

// the script natives; each runs only with an audio subsystem. the wrappers 0x00070889 to 0x000708d2 are inlined.

// 0x000dff54
void AActor::execPlayMusic(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(USound, Song);
    P_GET_UBOOL_OPTX(OverrideFadeDefaults, 0);
    P_GET_FLOAT_OPTX(FadeInTime, -1.f);
    P_GET_BYTE_OPTX(FadeInType, 0);
    P_GET_FLOAT_OPTX(FadeOutTime, -1.f);
    P_GET_BYTE_OPTX(FadeOutType, 0);
    P_FINISH;
    if (!XLevel->Engine->Audio)
        return;
    if (OverrideFadeDefaults && Song)
        Song->SetFadeOverrides(FadeInTime, FadeInType, FadeOutTime, FadeOutType);
    if (Song)
        IMuseStartEpisode(Song, nullptr, 1);
}

// 0x000e008b
void AActor::execSetImuseState(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(USound, State);
    P_GET_UBOOL_OPTX(OverrideFadeDefaults, 0);
    P_GET_FLOAT_OPTX(FadeInTime, -1.f);
    P_GET_BYTE_OPTX(FadeInType, 0);
    P_GET_FLOAT_OPTX(FadeOutTime, -1.f);
    P_GET_BYTE_OPTX(FadeOutType, 0);
    P_FINISH;
    if (!XLevel->Engine->Audio)
        return;
    if (OverrideFadeDefaults && State)
        State->SetFadeOverrides(FadeInTime, FadeInType, FadeOutTime, FadeOutType);
    IMuseSetRoom(State, 0);
    IMuseSetOverlaySound(nullptr);
}

// 0x000e03ba
void AActor::execEnableBattleEngine(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(OnOff);
    P_FINISH;
    if (XLevel->Engine->Audio)
        IMuseEnableBattleEngine(OnOff);
}

// 0x000e041b
void AActor::execSetBattleEngineParams(FFrame& Stack, RESULT_DECL)
{
    P_GET_BYTE(Criteria);
    P_GET_INT(BaddieCount);
    P_GET_FLOAT(RadiusInner);
    P_GET_FLOAT(RadiusOuter);
    P_FINISH;
    if (XLevel->Engine->Audio)
    {
        IMuseSetBattleCriteria(Criteria);
        IMuseSetBattleBaddieThreshold(BaddieCount);
        IMuseSetBattleRadiusInner(static_cast<INT>(RadiusInner));
        IMuseSetBattleRadiusOuter(static_cast<INT>(RadiusOuter));
    }
}

// 0x000e01c2
void AActor::execSetBattleMusicMulti(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(USound, MultiSound);
    P_FINISH;
    if (XLevel->Engine->Audio)
        IMuseSetBattleMusic(MultiSound);
}

// 0x000e0223
void AActor::execForceBattleMusic(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (XLevel->Engine->Audio)
        IMuseStartBattleInZone();
}

// 0x000e025e
void AActor::execForceBattleFlourish(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (XLevel->Engine->Audio)
        IMuseEndBattleWon();
}
