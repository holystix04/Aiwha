#include "EngineClasses.h"
#include "PortProfile.h"
#include "UnEngineGlobals.h"
#include "UnAudio.h"
#include "UnRender.h"
#include "UnRenderUtil.h"
#include "UnIMuse.h"
#include <cmath>
#include <cstring>

// 0x00074d57
void USound::Serialize(FArchive& Ar)
{
    UObject::Serialize(Ar);
    Ar << FileType;
    Data.Serialize(Ar);
    // a sound already handed to the audio system counts its original size
    if (Data.Num() == 0 && Handle >= 0)
    {
        const FMemCount Count = { 1, static_cast<DWORD>(OriginalSize), static_cast<DWORD>(OriginalSize) };
        Ar.CountBytes('A', Count);
    }
    Streaming = 0;
}

FLOAT USound::GetDuration()
{
    if (Duration < 0.f)
    {
        Duration = 0.f;
        // the xbox asks its audio library at 0x247e35; the port asks its audio subsystem
        if (GAudioSubsystem)
            Duration = GAudioSubsystem->GetSoundDuration(this);
    }
    return Duration;
}

// 0x00072ed1
void USoundMultiple::Serialize(FArchive& Ar)
{
    UObject::Serialize(Ar);
    Ar << Sounds << SelectionStyle;
    if (Ar.IsLoading())
    {
        WhichSound = 0;
        TotalLikelihood = -1.f;
        for (INT i = 0; i < Sounds.Num(); i++)
        {
            if (Sounds[i] == this)
            {
                GWarn->Logf(NAME_Warning, TEXT("%s sound %i references self"), GetFullName(), i);
                Sounds.Remove(i--);
            }
        }
    }
    Streaming = 0;
}

FLOAT USoundMultiple::GetDuration()
{
    if (RenderedSound)
        RenderedSound->GetDuration();
    // not checked for an empty list
    return Sounds[0]->GetDuration();
}

// 0x00071039
void USoundStreamed::Serialize(FArchive& Ar)
{
    UObject::Serialize(Ar);
    Ar << Filename;
    Streaming = 1;
}

// 0x000e0305. stops the sound on the actor; only the audio subsystem plays sounds.
void AActor::execStopSound(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, Actor);
    P_GET_OBJECT(USound, Sound);
    P_GET_FLOAT(FadeOut);
    P_FINISH;
    if (XLevel->Engine->Audio && Actor && Sound)
        XLevel->Engine->Audio->StopSound(Actor, Sound, FadeOut);
}

// 0x000e094f
void AActor::execGetSoundDuration(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(USound, Sound);
    P_FINISH;
    *static_cast<FLOAT*>(Result) = Sound ? Sound->GetDuration() : 0.f;
}

INT FAbstractSource::CurrentUniqueID = 0;

// ---------------------------------------------------------------------------------------------- fades

// 0x00070cf9. the sine curve's inverse.
static FLOAT FadeInverseSine(FLOAT X)
{
    if (X >= 1.f)
        return 1.f;
    if (!(0.f < X))
        return 0.f;
    return (FLOAT)(asin(X) * 0.63661975f);
}

// 0x00070d32
static FLOAT FadeSine(FLOAT X)
{
    if (X >= 1.f)
        return 1.f;
    if (!(0.f < X))
        return 0.f;
    return (FLOAT)sin(X * 1.5707964f);
}

// 0x00070d68. from 0 to 1 over 100 decibels.
static FLOAT FadeDecibel(FLOAT X)
{
    if (X >= 1.f)
        return 1.f;
    if (!(0.f < X))
        return 0.f;
    return (FLOAT)pow(10.0, (X * 100.f - 100.f) * 0.05f);
}

// 0x00070db3
static FLOAT FadeDecibelMirrored(FLOAT X)
{
    if (X >= 1.f)
        return 1.f;
    if (!(0.f < X))
        return 0.f;
    return (X + X) - FadeDecibel(X);
}

void FSoundFade::Set(FLOAT InTargetValue, FLOAT Time, BYTE InCurve)
{
    TargetValue = InTargetValue;
    Curve = InCurve;
    if (Time == 0.f)
    {
        TargetPosition = -1.f;
        Value = InTargetValue;
        Position = -1.f;
        LastPosition = -1.f;
        Rate = 0.f;
        return;
    }
    // the xbox maps sine fades back through the inverse but decibel fades through the curve itself
    switch (InCurve)
    {
    case 1:
        TargetPosition = FadeInverseSine(InTargetValue);
        Position = FadeInverseSine(Value);
        break;
    case 2:
        TargetPosition = FadeDecibel(InTargetValue);
        Position = FadeDecibel(Value);
        break;
    case 3:
        TargetPosition = FadeDecibelMirrored(InTargetValue);
        Position = FadeDecibelMirrored(Value);
        break;
    default:
        TargetPosition = InTargetValue;
        Position = Value;
    }
    LastPosition = -1.f;
    Rate = (TargetPosition - Position) / Time;
}

UBOOL FSoundFade::Update(FLOAT DeltaTime)
{
    if (Value == TargetValue)
        return 0;
    Position += Rate * DeltaTime;
    UBOOL bShort = Rate <= 0.f ? TargetPosition < Position : Position < TargetPosition;
    if (!bShort && Position != TargetPosition)
        Position = TargetPosition;
    return 1;
}

FLOAT FSoundFade::GetValue()
{
    if (Position == LastPosition)
        return Value;
    switch (Curve)
    {
    case 1:
        Value = FadeSine(Position);
        break;
    case 2:
        Value = FadeDecibel(Position);
        break;
    case 3:
        Value = FadeDecibelMirrored(Position);
        break;
    default:
        Value = Position;
    }
    LastPosition = Position;
    UBOOL bShort = Rate <= 0.f ? TargetValue < Value : Value < TargetValue;
    if (!bShort && Value != TargetValue)
        Value = TargetValue;
    return Value;
}

// ---------------------------------------------------------------------------------------------- sources

FAbstractSource::FAbstractSource(UAudioSubsystem* InAudio)
{
    Fade.Rate = 0.f;
    Fade.Value = 0.f;
    Fade.TargetPosition = 0.f;
    Fade.Position = 0.f;
    Fade.TargetValue = 0.f;
    Fade.LastPosition = 0.f;
    Fade.Curve = 0;
    Clear();
    Id = ++CurrentUniqueID;
    Audio = InAudio;
}

void FAbstractSource::Clear()
{
    Priority = 0.f;
    bInUse = 0;
    Sound = NULL;
    OriginalSound = NULL;
    Actor = NULL;
    bPaused = 0;
    Unknown34 = 0;
    SlotFlags = 0;
    Flags = 0;
    VolumeMultiplier = 1.f;
}

FLOAT FAbstractSource::GetFadeMultiplier(FLOAT DeltaTime)
{
    FLOAT Result = 1.f;
    if (FadeState && DeltaTime < 1.f)
    {
        FadeElapsed += DeltaTime;
        Fade.Update(DeltaTime);
        Result = Fade.GetValue();
        if (FadeTime <= FadeElapsed)
        {
            FLOAT Target = FadeState == 1 ? 1.f : 0.f;
            Fade.Set(Target, 0.f, 0);
            FadeState = 0;
            if (Target == 0.f)
                return 0.f;
        }
    }
    return Result;
}

// ---------------------------------------------------------------------------------------------- subsystem

UAudioSubsystem::FAudioStats::FAudioStats()
    : Audio(TEXT("Audio"), &FStatRecord::Main())
    , PlaySound(TEXT("PlaySound"), &Audio)
    , Occlusion(TEXT("Occlusion"), &Audio)
    , Update(TEXT("Update"), &Audio)
    , Streaming(TEXT("Streaming"), &Audio)
    , Regular(TEXT("Regular"), &Audio)
    , StoppedSounds(TEXT("StoppedSounds"), &Audio)
{
}

UAudioSubsystem::UAudioSubsystem()
{
    PawnEnvironment = nullptr;
    Environment = nullptr;
    PreAmbientSourceId = 0;
    NextRandomOneShotTime = 0.f;
    AmbientActors = TArray<AActor*>();

    // the config values arrive before the constructor runs
    VoiceVolume = Clamp(VoiceVolume, 0.f, 1.f);
    MusicVolume = Clamp(MusicVolume, 0.f, 1.f);
    SoundVolume = Clamp(SoundVolume, 0.f, 1.f);
    for (INT i = 0; i < 3; i++)
        DuckLevels[i] = Clamp(DuckLevels[i], 0.01f, 1.f);
    DuckAttackTime = Clamp(DuckAttackTime, 0.f, 1.f);
    DuckReleaseTime = Clamp(DuckReleaseTime, 0.f, 1.f);

    bDucking = 0;
    for (INT i = 0; i < 3; i++)
        Ducks[i].Current = Ducks[i].Start = Ducks[i].Target = 1.f;
    DuckDirection = 0.f;
    DuckTimeLeft = 0.f;
    NumDuckingVoicesPlaying = 0;
    bVoiceCuesDisabledManually = 0;
    bVoiceCuesDisabled = 0;
}

FAbstractSource* UAudioSubsystem::GetNewQueuedSource()
{
    FAbstractSource* Source = new FAbstractSource(this);
    QueuedSources.AddItem(Source);
    return QueuedSources[QueuedSources.Num() - 1];
}

void UAudioSubsystem::EmptyQueuedSources()
{
    for (INT i = 0; i < QueuedSources.Num(); i++)
    {
        delete QueuedSources[i];
    }
    QueuedSources.Empty();
}

FLOAT UAudioSubsystem::GetMasterVolumeMultiplier(INT Type)
{
    if (Type == 0)
        return MusicVolume;
    if (Type == 1)
        return VoiceVolume;
    return SoundVolume;
}

INT UAudioSubsystem::NumDuckingVoicesPlaying = 0;

// 0x00071059. another viewport of the same client by index, else the given one.
static UViewport* ViewportForIndex(UViewport* Viewport, INT Index)
{
    UClient* Client = (UClient*)Viewport->GetOuter();
    if (Index >= 0 && Index < Client->Viewports.Num())
        return Client->Viewports[Index];
    return Viewport;
}

FLOAT FAbstractSource::GetDuckMultiplier()
{
    UAudioParams* Params = Sound->GetParams();
    ULevel* Level = Audio->Viewport->Actor->GetViewTarget()->XLevel;
    if (!Level->IsPaused() && (SlotFlags & 0xe) != 10 && Id != Audio->PreAmbientSourceId)
    {
        if (Params->Category == 0)
            return Audio->Ducks[0].Current;
        if (Params->Category != 1)
            return Audio->Ducks[2].Current;
        if (!bDisableVoiceCues)
            return Audio->Ducks[1].Current;
    }
    return 1.f;
}

void FAbstractSource::UpdateRadii(FLOAT DeltaTime)
{
    UViewport* Viewport = ViewportForIndex(Audio->Viewport, ViewportIndex);
    ULevel* Level = Viewport->Actor->GetViewTarget()->XLevel;
    FVector ListenerLocation = Audio->GetListener(ViewportIndex)->Location;
    FLOAT NewRadius = BaseRadius;
    if (!(Flags & 0x100) && !Level->IsAudibleAt(Location, ListenerLocation, Actor))
    {
        // heard through other zones: smaller, and smaller again for the smoothing
        FPointRegion Region = Level->Model->PointRegion(Viewport->Actor->Level, Location);
        FLOAT Multiplier = Level->CalculateRadiusMultiplier(Region.ZoneNumber, Audio->GetListener(ViewportIndex)->Region.ZoneNumber);
        Radius = Multiplier * NewRadius;
        Audio->Stats.Occlusion.Count++;
        NewRadius = Multiplier * NewRadius * 0.35f;
    }
    else
        Radius = NewRadius;
    if (RadiusChangeTime > 0.0 || GUnknown462110 - RadiusChangeTime < 1.0)
        SmoothedRadius = (FLOAT)((GUnknown462110 - RadiusChangeTime) * (NewRadius - SmoothedRadius) + SmoothedRadius);
    else
        SmoothedRadius = NewRadius;
    if (TargetRadius != NewRadius)
    {
        TargetRadius = NewRadius;
        RadiusChangeTime = GUnknown462110;
    }
}

void UAudioSubsystem::UpdateDuckVolume(FLOAT DeltaTime)
{
    UBOOL bNowDucking = NumDuckingVoicesPlaying > 0;
    if ((UBOOL)bDucking != bNowDucking)
    {
        bDucking = (BYTE)bNowDucking;
        if (bNowDucking)
        {
            DuckTimeLeft = DuckAttackTime;
            Ducks[0].Target = DuckLevels[0];
            Ducks[1].Target = DuckLevels[1];
            DuckDirection = 1.f;
            Ducks[2].Target = DuckLevels[2];
        }
        else
        {
            DuckDirection = -1.f;
            DuckTimeLeft = DuckReleaseTime;
            Ducks[0].Target = 1.f;
            Ducks[1].Target = 1.f;
            Ducks[2].Target = 1.f;
        }
        for (INT i = 0; i < 3; i++)
            Ducks[i].Start = Ducks[i].Current;
    }
    DuckTimeLeft -= DeltaTime;
    if (DuckTimeLeft < 0.f)
        DuckTimeLeft = 0.f;
    if (DuckDirection != 0.f)
    {
        // the xbox takes the release time whenever the direction is at most 1, dipping included
        FLOAT Alpha = DuckDirection <= 1.f ? 1.f - DuckTimeLeft / DuckReleaseTime : DuckTimeLeft / DuckAttackTime;
        for (INT i = 0; i < 3; i++)
            Ducks[i].Current = (Ducks[i].Target - Ducks[i].Start) * Alpha + Ducks[i].Start;
    }
    if (DuckTimeLeft < 1e-4f && DuckDirection != 0.f)
        DuckDirection = 0.f;
}

UAudioParams* USound::GetParams()
{
    if (Params)
        return Params;
    return Cast<UAudioParams>(UAudioParams::StaticClass()->GetDefaultObject());
}

UBOOL FAbstractSource::UpdateBase(FLOAT DeltaTime)
{
    if (!bInUse || IsPaused())
        return 0;
    if (Actor && !UObject::IsValid(Actor))
    {
        GLog->Logf(TEXT("WARNING: Sound %s is attached to a Destroyed Actor!"), Sound->GetName());
        Actor = NULL;
    }
    if (!ViewportForIndex(Audio->Viewport, ViewportIndex))
        return 0;
    FListener* Listener = Audio->GetListener(ViewportIndex);
    if (!SlotFlags || IsPaused())
        return 1;
    if (!(Flags & 4))
        Audio->Stats.Regular.Count++;
    if (!(Flags & 0x100))
    {
        if (Actor)
        {
            Location = Actor->Location;
            Velocity = Actor->Velocity - Listener->Velocity;
        }
    }
    else
    {
        // a sound without a place sits on the listener
        Velocity = FVector(0.f, 0.f, 0.f);
        Location = Velocity;
    }
    UpdateVolume(DeltaTime);
    UpdateRadii(DeltaTime);
    if ((SlotFlags & 0xe) != 6)
        UpdatePriority();
    return 1;
}

void FAbstractSource::UpdateVolume(FLOAT DeltaTime)
{
    Volume = BaseVolume;
    FLOAT Duck = GetDuckMultiplier();
    INT WasFading = FadeState;
    Volume = Duck * Volume;
    FLOAT FadeMultiplier = GetFadeMultiplier(DeltaTime);
    if (WasFading)
        VolumeMultiplier = FadeMultiplier;
    if (!(Flags & 0x4000) && VolumeMultiplier <= 1e-4f && FadeState != 1 && !IsQueued())
    {
        Stop();
        return;
    }
    Volume = VolumeMultiplier * Volume;
}

void FAbstractSource::UpdatePriority()
{
    DWORD Type = (SlotFlags >> 1) & 7;
    if (Type == 3)
        return;
    FLOAT Attenuation = 1.f;
    if (Radius != 0.f && !(Flags & 0x100))
    {
        FListener* Listener = Audio->GetListener(ViewportIndex);
        FLOAT Distance = (Listener->Location - Location).Size();
        Attenuation = 1.f - Distance / (Radius * 100.f);
    }
    Attenuation = Clamp(Attenuation, 0.01f, 1.f);
    FLOAT Loudness;
    if (BaseVolume < 0.f)
        Loudness = 0.f;
    else
    {
        FLOAT V = BaseVolume < 1.f ? BaseVolume : 1.f;
        Loudness = V == 0.f ? 0.f : V * 0.15f + 0.85f;
    }
    INT TypeBonus = Type == 7 ? 3 : Type == 5 ? 2 : 0;
    Priority = (FLOAT)((Flags >> 8) & 1) + (FLOAT)((Flags >> 2) & 1) + Loudness * Attenuation + (FLOAT)(Type == 0) + (FLOAT)TypeBonus;
}

void USound::Destroy()
{
    if (GAudioSubsystem)
        GAudioSubsystem->UnregisterSound(this);
    Super::Destroy();
}

void UI3DL2Listener::PostEditChange()
{
    Super::PostEditChange();
    Updated = 1;
}

void USoundMultiple::PostEditChange()
{
    Super::PostEditChange();
    if (!Params)
        return;
    for (INT i = 0; i < Sounds.Num(); i++)
    {
        USound* Member = Sounds[i];
        if (Member && Member->Params != Params)
        {
            Member->Params = Params;
            Member->PostEditChange();
        }
    }
}

void USoundBanter::PostLoad()
{
    Super::PostLoad();
    UByteProperty* CueProp = Cast<UByteProperty>(FindField<UProperty>(GetClass(), TEXT("Cue")));
    if (!CueProp)
        return;
    UEnum* Enum = CueProp->Enum;
    INT Index = -1;
    if (Enum->Names.FindItem(EnumName, Index))
        Cue = (BYTE)Index;
    else if (Cue < Enum->Names.Num())
        EnumName = Enum->Names[Cue];
}

void USoundBanter::PostEditChange()
{
    Super::PostEditChange();
    UByteProperty* CueProp = Cast<UByteProperty>(FindField<UProperty>(GetClass(), TEXT("Cue")));
    if (CueProp)
        EnumName = CueProp->Enum->Names[Cue];
}

void UAudioSubsystem::StopAllMusic(FLOAT FadeTime)
{
    IMuseStopMusic();
}

void UAudioSubsystem::PauseMusic()
{
    IMusePause();
}

void UAudioSubsystem::ResumeMusic()
{
    IMuseResume();
}

UBOOL UAudioSubsystem::TryForceBattleZone()
{
    return IMuseStartBattleInZone();
}

void UAudioSubsystem::TryForceBattleVictory()
{
    IMuseEndBattleToRoom();
}

void UAudioSubsystem::PauseSound(AActor* Actor, USound* Sound, UBOOL bPause)
{
    for (INT i = 0; i < GetSourceCount(); i++)
    {
        FAbstractSource* Source = GetSourceByIndex(i);
        if (Source->SlotFlags && ((!Actor && !Sound) || Source->Matches(Actor, Sound)))
            Source->Pause(bPause);
    }
}

UBOOL UAudioSubsystem::FindSource()
{
    FAbstractSource* Transient = GetTransientSource();
    FLOAT Lowest = Transient->Priority;
    FAbstractSource* Found = NULL;
    INT Count = GetSourceCount();
    if (Count <= 0)
        return 0;
    for (INT i = 0; i < GetSourceCount(); i++)
    {
        FAbstractSource* Source = GetSourceByIndex(i);
        // a free voice, or one of the same kind unless that kind is exclusive
        if (!Source->bInUse)
        {
            Found = Source;
            break;
        }
        if (((Source->SlotFlags ^ Transient->SlotFlags) & ~1u) == 0)
        {
            if (Source->SlotFlags & 1)
                return 0;
            Found = Source;
            break;
        }
        if (Source->Priority < Lowest)
        {
            Lowest = Source->Priority;
            Found = Source;
        }
    }
    if (!Found)
        return 0;
    Found->Stop();
    SetTransientSource(Found);
    return 1;
}

// port: the pc's 0x103d2f90 reads NonPositional without the xbox's override
INT UAudioSubsystem::GetSourceIndex(AActor* Actor, USound* Sound)
{
    if (!Actor)
    {
        if (!Sound->GetParams()->NonPositional || !Sound->Streaming)
            return -1;
        Actor = Viewport->Actor;
        if (!Actor)
            return -1;
    }
    if (Sound)
        for (INT i = 0; i < GetSourceCount(); i++)
            if (GetSourceByIndex(i)->Matches(Actor, Sound))
                return i;
    return -1;
}

void UAudioSubsystem::PauseAllSounds(UBOOL bPause, DWORD ExceptFlags)
{
    if (!bPause)
        IMuseResume();
    else
        IMusePause();
    for (INT i = 0; i < GetSourceCount(); i++)
    {
        FAbstractSource* Source = GetSourceByIndex(i);
        // pc (engine 0x103d30a0): a resumed source plays on at once. the xbox's (0x00071818) faded streamed
        // sounds back in over three seconds.
        if (!(Source->Flags & ExceptFlags) || !bPause)
            Source->Pause(bPause);
    }
    for (INT i = 0; i < QueuedSources.Num(); i++)
    {
        FAbstractSource* Source = QueuedSources[i];
        if (!(Source->Flags & ExceptFlags) || !bPause)
            Source->Pause(bPause);
    }
}

// ---------------------------------------------------------------------------------------------- listeners

FListener::FListener()
    : CameraToWorld(FMatrix::Identity), WorldToCamera(FMatrix::Identity)
{
    LastUpdateTime = 0.0;
    Audio = NULL;
    ViewportIndex = 0;
    DeltaTime = 0.0;
    Location = FVector(0.f, 0.f, 0.f);
    Velocity = FVector(0.f, 0.f, 0.f);
    Region.iLeaf = -1;
    Region.Zone = NULL;
    Region.ZoneNumber = 0;
    Effect = NULL;
    EffectXbox = NULL;
    UnknownD8 = 0;
}

void FListener::Init(UAudioSubsystem* InAudio, INT InViewportIndex)
{
    Audio = InAudio;
    ViewportIndex = InViewportIndex;
    LastUpdateTime = GUnknown462110;
    DeltaTime = 0.0;
    Location = FVector(0.f, 0.f, 0.f);
    Velocity = FVector(0.f, 0.f, 0.f);
    CameraToWorld = FMatrix::Identity;
    WorldToCamera = FMatrix::Identity;
    Region.Zone = NULL;
    Region.iLeaf = -1;
    Region.ZoneNumber = 0;
    EnvironmentClass = NULL;
    EnvironmentZone = NULL;
    PawnEnvironmentClass = NULL;
    EnvironmentPawn = NULL;
    Effect = NULL;
    EffectXbox = NULL;
    UnknownD8 = 0;
}

void FListener::Update(FSceneNode* Frame)
{
    UViewport* Viewport = ViewportForIndex(Audio->Viewport, ViewportIndex);
    // the region is found at the location from the last update
    ULevel* Level = Viewport->Actor->GetViewTarget()->XLevel;
    Region = Level->Model->PointRegion(Viewport->Actor->GetViewTarget()->Level, Location);
    // x87: the float time less the double last update time, stored as a float
    const FLOAT Delta = static_cast<FLOAT>(GUnknown462110 - LastUpdateTime);
    DeltaTime = Delta <= 0.f ? 0.0 : static_cast<DOUBLE>(Delta);
    LastUpdateTime = GUnknown462110;
    const FLOAT InvDelta = 1.f / Delta;
    Velocity = FVector(InvDelta * (Frame->ViewOrigin.X - Location.X), (Frame->ViewOrigin.Y - Location.Y) * InvDelta,
        (Frame->ViewOrigin.Z - Location.Z) * InvDelta);
    Location = Frame->ViewOrigin;
    WorldToCamera = Frame->WorldToCamera;
    CameraToWorld = Frame->CameraToWorld;

    APlayerController* Player = Viewport->Actor;
    if (!Player || !Player->Pawn || !Player->Pawn->CurrentPhysicsVolume || !Player->Pawn->CurrentPhysicsVolume->AudioClass)
    {
        EnvironmentPawn = NULL;
        PawnEnvironmentClass = NULL;
    }
    else
    {
        EnvironmentPawn = Player->Pawn->CurrentPhysicsVolume;
        PawnEnvironmentClass = Cast<UClass>(Player->Pawn->CurrentPhysicsVolume->AudioClass);
    }
    AZoneInfo* Zone = Region.Zone;
    if (!Cast<UClass>(Zone->ZoneAudioClass))
    {
        EnvironmentZone = NULL;
        EnvironmentClass = NULL;
    }
    else
    {
        EnvironmentZone = Zone;
        EnvironmentClass = Cast<UClass>(Zone->ZoneAudioClass);
    }
    UAudioEnvironment* ZoneEnvironment = EnvironmentClass ? Cast<UAudioEnvironment>(EnvironmentClass->GetDefaultObject()) : NULL;
    if (Player && Player->FrameFX && Player->FrameFX->VisionMode && Player->FrameFX->VisionMode->EAXEffect)
    {
        Effect = Player->FrameFX->VisionMode->EAXEffect;
        EffectXbox = Player->FrameFX->VisionMode->EAXEffectXbox;
    }
    else if (ZoneEnvironment)
    {
        Effect = ZoneEnvironment->Effect;
        EffectXbox = ZoneEnvironment->EffectXBox;
    }
    else
    {
        Effect = NULL;
        EffectXbox = NULL;
    }
}

AActor* UAudioSubsystem::FindActorByTag(FName Tag, AActor* Start)
{
    if (Start->HiddenTag == Tag)
        return Start;
    ULevel* Level = Start->XLevel;
    for (INT i = Level->iFirstDynamicActor; i < Level->Actors.Num(); i++)
    {
        AActor* Actor = Level->Actors[i];
        if (Actor && Actor->HiddenTag == Tag)
            return Actor;
    }
    return NULL;
}

void FAbstractSource::Init(INT Unused, AActor* InActor, USound* InSound, USound* InOriginalSound, DWORD InFlags, DWORD InSlotFlags,
    INT InViewportIndex, const FVector* InLocation, FLOAT InBaseVolume, FLOAT InVolume, FLOAT InPitch,
    FLOAT InFadeTime, FLOAT InRadius, FLOAT InPriority)
{
    if (!ViewportForIndex(Audio->Viewport, ViewportIndex))
        return;
    OriginalSound = InOriginalSound;
    Actor = InActor;
    Sound = InSound;
    Flags = InFlags;
    SlotFlags = InSlotFlags;
    Priority = (InSlotFlags & 0xe) == 6 ? InPriority : -1.f;
    Unknown34 = 0;
    ViewportIndex = InViewportIndex;
    bDisableVoiceCues = InSound->GetParams()->bDisableVoiceCues & 1;
    Location = (InFlags & 0x100) ? FVector(0.f, 0.f, 0.f) : *InLocation;
    FadeTime = InFadeTime;
    FadeState = 0.f < InFadeTime;
    FadeElapsed = 0.f;
    Fade.Set(0.f, 0.f, 0);
    Fade.Set(1.f, FadeTime, InSound->GetFadeInType());
    Pitch = InPitch;
    BaseVolume = InBaseVolume;
    Volume = InVolume;
    // a radius beyond the subsystem's limit for the type is cut back; type 3 is cut to type 0's limit
    switch ((SlotFlags >> 1) & 7)
    {
    case 0:
        if (1.f < Audio->MaxRadius[0] && Audio->MaxRadius[0] < InRadius)
            InRadius = Audio->MaxRadius[0];
        break;
    case 3:
        if (1.f < Audio->MaxRadius[1] && Audio->MaxRadius[1] < InRadius)
            InRadius = Audio->MaxRadius[0];
        break;
    case 5:
        if (1.f < Audio->MaxRadius[2] && Audio->MaxRadius[2] < InRadius)
            InRadius = Audio->MaxRadius[2];
        break;
    }
    if (InRadius == 0.f)
        InRadius = 10.f;
    BaseRadius = InRadius;
    Radius = InRadius;
    SmoothedRadius = InRadius < 1.f ? 1.f : InRadius;
    RadiusChangeTime = -1.0;
    TargetRadius = InRadius;
    VolumeMultiplier = 1.f;
    StartTime = 0.0;
    bInUse = 1;
}

INT UAudioSubsystem::LastFreeSlot = 0;

// whether the actor is the player or the player's pawn, or is owned by either
static UBOOL IsPlayers(AActor* Actor, APlayerController* Player)
{
    for (AActor* A = Actor; A; A = A->Owner)
        if (A == Player)
            return 1;
    for (AActor* A = Actor; A; A = A->Owner)
        if (A == Player->Pawn)
            return 1;
    return 0;
}

// port: as the pc's 0x103d5950, the params are read as they are. the xbox flipped NonPositional and the 3d flags by
// their XBox overrides and took the XBox volumes, pitches and radius when they were set.
INT UAudioSubsystem::PlayUSound(AActor* Actor, USound* Sound, const FVector& Location, DWORD Flags, FLOAT FadeTime, INT InViewportIndex, FLOAT Priority)
{
    if (!Viewport || !Sound)
        return 0;
    if (Viewport->Actor->XLevel->IsDedicatedServer())
        return 0;
    if (bDisablePlaySound)
        return 0;
    // port: as the pc, any viewport past the first is the second; the xbox kept up to four. the pc's editor took the
    // first, and the port has no editor.
    INT Index = InViewportIndex > 0 ? 1 : 0;
    UViewport* ListenerViewport = ViewportForIndex(Viewport, Index);
    if (!ListenerViewport->Actor)
        return 0;
    // a multisound picks the sound to play, possibly through more multisounds
    USound* Rendered = Sound;
    while (USoundMultiple* Multiple = Cast<USoundMultiple>(Rendered))
    {
        BYTE Campaign = Actor ? Actor->Level->Campaign : 0;
        Rendered = Multiple->SelectSound(Campaign, Flags);
        if (!Rendered)
            return 0;
    }
    // in a net game a mover's sound beyond its radius is not played
    if (Actor && Actor->bIsMover)
    {
        AActor* ViewTarget = ListenerViewport->Actor->GetViewTarget();
        ALevelInfo* Info = ViewTarget->XLevel ? (ALevelInfo*)ViewTarget->XLevel->Actors[0] : NULL;
        if (Info && Info->NetMode)
        {
            FLOAT Reach = Rendered->GetParams()->Radius * 100.f;
            if (Reach * Reach < (Location - GetListener(Index)->Location).SizeSquared())
                return 0;
        }
    }
    FAbstractSource* Existing = NULL;
    for (INT i = 0; i < QueuedSources.Num(); i++)
    {
        if (QueuedSources[i]->Matches(Actor, Rendered))
        {
            Existing = QueuedSources[i];
            break;
        }
    }
    // split screen: the same sound plays once, for the nearer player, unless it belongs to this player
    if (((UClient*)Viewport->GetOuter())->Viewports.Num() > 1 && Existing)
    {
        UBOOL bOwn = 0;
        for (AActor* A = Actor; A && !bOwn; A = A->Owner)
            bOwn = A == ListenerViewport->Actor;
        for (AActor* A = Actor; A && !bOwn; A = A->Owner)
            bOwn = A == ListenerViewport->Actor->Pawn;
        if (!bOwn)
        {
            if (Existing->ViewportIndex == Index)
                return 0;
            FListener* Listener = GetListener(Index);
            if ((Actor->Location - Listener->Location).SizeSquared() < (Existing->Actor->Location - Listener->Location).SizeSquared())
                Existing->Stop();
        }
    }
    if (!Rendered->GetHandle())
        RegisterSound(Rendered);
    UAudioParams* Params = Rendered->GetParams();
    if (Params->NonPositional)
        Index = 0;
    if (!Actor && (Flags & 8) && Rendered->Streaming && Params->NonPositional)
        Actor = Viewport->Actor;
    FLOAT MaxVolume = Params->MaxVolume;
    FLOAT MinVolume = Params->MinVolume;
    // both builds roll the volume and the pitch with the seeded generator, appSRand.
    FLOAT BaseVolume = (MaxVolume - MinVolume) * appSRand() + MinVolume;
    if (BaseVolume < 0.f)
        return 0;
    if (BaseVolume >= 1.f)
        BaseVolume = 1.f;
    if (!(1e-4f < BaseVolume))
        return 0;
    FLOAT Volume = BaseVolume >= 1.f ? 1.f : BaseVolume;
    if (!(1e-4f < Volume))
        return 0;
    FLOAT MaxPitch = Params->MaxPitch;
    FLOAT MinPitch = Params->MinPitch;
    FLOAT Pitch = (MaxPitch - MinPitch) * appSRand() + MinPitch;
    if (Pitch < 0.5f)
        Pitch = 0.5f;
    else if (2.f <= Pitch)
        Pitch = 2.f;
    if (FadeTime == -1.f)
        FadeTime = Rendered->GetFadeInTime();
    DWORD NewFlags = Flags;
    if (Params->NonPositional)
        NewFlags = Flags | 0x100;
    if (Rendered->Streaming)
        NewFlags |= 4;
    if (!Rendered->Looping)
        NewFlags &= ~2u;
    if (Params->bDisable3DOcclusion)
        NewFlags |= 0x800;
    if (Params->bDisable3DFalloff)
        NewFlags |= 0x1000;
    // port: as the pc, the player's own sounds have no position. the pc asks the listening viewport's player.
    if (IsPlayers(Actor, ListenerViewport->Actor))
        NewFlags |= 0x100;
    DWORD Slot = 0;
    if (Params->Category == 0)
    {
        NewFlags |= 0x10;
        Slot = 0xe;
    }
    else if (Params->Category == 1)
    {
        NewFlags |= 0x20;
        Slot = 10;
    }
    else
        NewFlags |= 0x40;
    if (NewFlags & 8)
        NewFlags &= ~0x70u;
    if (Actor)
    {
        if (Sound == Actor->AmbientSound)
        {
            Slot |= 6;
            NewFlags |= 0x80;
        }
        Slot |= Actor->GetIndex() << 4;
        if (!(NewFlags & 0x2000))
            Slot |= 1;
    }
    DWORD Type = ((INT)Slot >> 1) & 7;
    if (Type == 0 || Type == 7)
        Slot = --LastFreeSlot * 16;
    FAbstractSource* Source = GetNewQueuedSource();
    if (!Source)
        return 0;
    FLOAT Radius = Params->Radius;
    Source->Init(0, Actor, Rendered, Sound, NewFlags, Slot, Index, &Location, BaseVolume, Volume, Pitch, FadeTime, Radius, Priority);
    // port: a voice line's request, to tell a line asked for twice from one played twice
    if (Params->Category == 1)
        GLog->Logf(TEXT("voice line: queue %s (%s) id %d on %s flags %x slot %x from %s"), Rendered->GetName(), Sound->GetName(), Source->Id,
            Actor ? Actor->GetName() : TEXT("none"), NewFlags, Slot, GPortSoundCaller ? GPortSoundCaller : TEXT("native"));
    return Source->Id;
}

// the source with the id among the voices, then the queue
static FAbstractSource* FindSourceWithId(UAudioSubsystem* Audio, INT Id)
{
    for (INT i = 0; i < Audio->GetSourceCount(); i++)
        if (Audio->GetSourceByIndex(i)->Id == Id)
            return Audio->GetSourceByIndex(i);
    for (INT i = 0; i < Audio->QueuedSources.Num(); i++)
        if (Audio->QueuedSources[i]->Id == Id)
            return Audio->QueuedSources[i];
    return NULL;
}

void UAudioSubsystem::StopAllSounds(DWORD ExceptFlags)
{
    if (!(ExceptFlags & 0x10))
        IMuseStopMusic();
    DWORD KeepVoice = ExceptFlags & 0x80;
    FAbstractSource* Voice = NULL;
    if (KeepVoice && PreAmbientSourceId)
        Voice = FindSourceWithId(this, PreAmbientSourceId);
    for (INT i = 0; i < GetSourceCount(); i++)
    {
        FAbstractSource* Source = GetSourceByIndex(i);
        if (!(Source->Flags & ExceptFlags) && (!KeepVoice || Source != Voice) && Source->Sound)
        {
            Source->Stop();
            Source->bDisableVoiceCues = 0;
        }
    }
    for (INT i = 0; i < QueuedSources.Num(); i++)
    {
        FAbstractSource* Source = QueuedSources[i];
        if (!(Source->Flags & ExceptFlags) && (!KeepVoice || Source != Voice) && Source->Sound)
            Source->Stop();
    }
}

FLOAT UAudioSubsystem::SoundPriority(const FVector& SourceLocation, const FVector& ListenerLocation, FLOAT Volume, FLOAT Radius, DWORD Flags, DWORD SlotFlags)
{
    FLOAT Attenuation = 1.f;
    if (Radius != 0.f && !(Flags & 0x100))
        Attenuation = 1.f - (SourceLocation - ListenerLocation).SizeSquared() / (100.f * Radius * 100.f * Radius);
    Attenuation = Clamp(Attenuation, 0.01f, 1.f);
    Volume = Clamp(Volume, 0.f, 1.f);
    DWORD Type = (SlotFlags >> 1) & 7;
    FLOAT Loudness = Volume == 0.f ? 0.f : Volume * 0.15f + 0.85f;
    INT TypeBonus = Type == 7 ? 3 : Type == 5 ? 2 : 0;
    return Loudness * Attenuation + (FLOAT)((Flags >> 8) & 1) + (FLOAT)((Flags >> 2) & 1) + (FLOAT)(Type == 0) + (FLOAT)TypeBonus;
}

// port: the pc's 0x103d6640 reads NonPositional without the xbox's override
void UAudioSubsystem::CheckHearSound(AActor* Actor, USound* Sound)
{
    if (!Viewport || !Sound || !Actor)
        return;
    UAudioParams* Params = Sound->GetParams();
    APlayerController* Player = Viewport->Actor;
    if (!Params->NonPositional && Player)
    {
        UBOOL bOwn = 0;
        for (AActor* A = Actor; A && !bOwn; A = A->Owner)
            bOwn = A == Player;
        for (AActor* A = Actor; A && !bOwn; A = A->Owner)
            bOwn = A == Player->Pawn;
        if (!bOwn)
        {
            Player->CheckHearSound(Actor, Sound, 0);
            return;
        }
    }
    PlayUSound(Actor, Sound, Actor->Location, 0, -1.f, 0, 0.f);
}

void UAudioSubsystem::ClearAudioEnvironment()
{
    if (PreAmbientSourceId)
    {
        if (FAbstractSource* Voice = FindSourceWithId(this, PreAmbientSourceId))
            Voice->Stop();
    }
    GIMusePlayerPawn = NULL;
    IMuseSetRoom(NULL, 0);
    IMuseSetOverlaySound(NULL);
    PawnEnvironment = NULL;
    Environment = NULL;
    PreAmbientSourceId = 0;
    NextRandomOneShotTime = 0.f;
}

// the source playing Sound for Actor: by its voice, else in the queue
static FAbstractSource* FindPlayingSource(UAudioSubsystem* Audio, AActor* Actor, USound* Sound)
{
    INT Index = Audio->GetSourceIndex(Actor, Sound);
    if (Index >= 0)
        return Audio->GetSourceByIndex(Index);
    for (INT i = 0; i < Audio->QueuedSources.Num(); i++)
        if (Audio->QueuedSources[i]->Matches(Actor, Sound))
            return Audio->QueuedSources[i];
    return NULL;
}

UBOOL UAudioSubsystem::IsSoundActive(AActor* Actor, USound* Sound)
{
    FAbstractSource* Source = FindPlayingSource(this, Actor, Sound);
    if (Source)
        return !Source->IsFinished();
    for (INT i = 0; i < QueuedSources.Num(); i++)
        if (QueuedSources[i]->Matches(Actor, Sound))
            return 1;
    return 0;
}

UBOOL UAudioSubsystem::IsSoundPaused(AActor* Actor, USound* Sound)
{
    FAbstractSource* Source = FindPlayingSource(this, Actor, Sound);
    if (Source)
        return Source->IsPaused();
    for (INT i = 0; i < QueuedSources.Num(); i++)
        if (QueuedSources[i]->Sound == Sound && QueuedSources[i]->Actor == Actor)
            return 1;
    return 0;
}

UBOOL UAudioSubsystem::StopSound(AActor* Actor, USound* Sound, FLOAT FadeOutTime)
{
    UBOOL bStopped = 0;
    if (!Actor && !Sound)
    {
        IMuseStopMusic();
        for (INT i = 0; i < GetSourceCount(); i++)
        {
            FAbstractSource* Source = GetSourceByIndex(i);
            Source->Stop();
            Source->bDisableVoiceCues = 0;
        }
        return 1;
    }
    for (INT i = 0; i < GetSourceCount(); i++)
    {
        FAbstractSource* Source = GetSourceByIndex(i);
        if (!Source->Matches(Actor, Sound))
            continue;
        FLOAT Time = FadeOutTime;
        UBOOL bFade;
        if (Time == -1.f)
        {
            bFade = Sound != NULL;
            if (bFade)
                Time = Sound->GetFadeOutTime();
        }
        else
            bFade = 1;
        if (bFade && Time > 0.f)
        {
            Source->FadeElapsed = 0.f;
            Source->FadeTime = Time;
            Source->FadeState = 2;
            USoundStreamed* Streamed = Cast<USoundStreamed>(Sound);
            Source->Fade.Set(0.f, Time, Streamed ? Streamed->GetFadeOutType() : 0);
        }
        else
        {
            Source->bDisableVoiceCues = 0;
            Source->Stop();
        }
        bStopped = 1;
    }
    for (INT i = 0; i < QueuedSources.Num(); i++)
    {
        if (QueuedSources[i]->Matches(Actor, Sound))
        {
            QueuedSources[i]->Stop();
            bStopped = 1;
        }
    }
    return bStopped;
}

void UAudioSubsystem::PlayEnvironmentalAudio(FListener& Listener)
{
    AActor* Hearer = (AActor*)Listener.EnvironmentZone;
    if (!Hearer || !Environment || !(NextRandomOneShotTime < GUnknown462110) || !Environment->RandomOneShot)
        return;
    if (IsSoundActive(Hearer, Environment->RandomOneShot))
        return;
    FLOAT Min = Environment->ROSintervalMin;
    FLOAT Max = Environment->ROSintervalMax;
    // both builds roll the time, angle and distance with the seeded generator, appSRand.
    NextRandomOneShotTime = (FLOAT)((Max - Min) * appSRand() + GUnknown462110 + Min);
    if (0.f < Environment->ROSradiusMax)
    {
        FLOAT Angle = appSRand() * 6.2831855f;
        FLOAT Distance = (Environment->ROSradiusMax - Environment->ROSradiusMin) * appSRand() + Environment->ROSradiusMin;
        FVector Location(cos(Angle) * Distance + ListenerLocation.X, sin(Angle) * Distance + ListenerLocation.Y, ListenerLocation.Z);
        PlayUSound(Hearer, Environment->RandomOneShot, Location, 0, -1.f, 0, 0.f);
    }
    else
        PlayUSound(Hearer, Environment->RandomOneShot, Hearer->Location, 0x100, -1.f, 0, 0.f);
}

void UAudioSubsystem::UpdateAudioEnvData(FListener& Listener)
{
    AActor* Zone = (AActor*)Listener.EnvironmentZone;
    UAudioEnvironment* ZoneEnvironment = Listener.EnvironmentClass
        ? Cast<UAudioEnvironment>(Listener.EnvironmentClass->GetDefaultObject()) : NULL;
    if (Environment != ZoneEnvironment)
    {
        if (PreAmbientSourceId)
        {
            FAbstractSource* PreAmbient = FindSourceWithId(this, PreAmbientSourceId);
            if (PreAmbient && (!ZoneEnvironment || PreAmbient->Sound != ZoneEnvironment->PreAmbient))
            {
                StopSound(PreAmbient->Actor, PreAmbient->Sound, 2.f);
                PreAmbientSourceId = 0;
            }
        }
        if (!ZoneEnvironment)
            PreAmbientSourceId = 0;
        else if (ZoneEnvironment->PreAmbient && !PreAmbientSourceId)
            PreAmbientSourceId = PlayUSound(Zone, ZoneEnvironment->PreAmbient, Zone->Location, 0x102, 2.f, 0, 0.f);
        Environment = ZoneEnvironment;
    }
    UAudioEnvironment* NewPawnEnvironment = Listener.PawnEnvironmentClass
        ? Cast<UAudioEnvironment>(Listener.PawnEnvironmentClass->GetDefaultObject()) : NULL;
    if (NewPawnEnvironment != PawnEnvironment)
    {
        if (NewPawnEnvironment && !NewPawnEnvironment->bMusicUsedUp)
        {
            UBOOL bMusic = NewPawnEnvironment->iMuseState || NewPawnEnvironment->iMuseOverlays;
            if (bMusic)
            {
                if (NewPawnEnvironment->bDoMusicOnceOnly)
                    NewPawnEnvironment->bMusicUsedUp = 1;
                IMuseSetOverlayParams(NewPawnEnvironment->iMuseOverlays, NewPawnEnvironment->OverlayMinSpacing,
                    NewPawnEnvironment->OverlayMaxSpacing, NewPawnEnvironment->OverlayStartupDelay);
                IMuseSetRoom(NewPawnEnvironment->iMuseState, 0);
            }
        }
        PawnEnvironment = NewPawnEnvironment;
    }
}

void UAudioSubsystem::StopVoices(AActor* Actor)
{
    for (INT i = 0; i < GetSourceCount(); i++)
    {
        FAbstractSource* Source = GetSourceByIndex(i);
        if (Source->Actor == Actor && Source->Sound->GetParams()->Category == 1)
        {
            Source->bDisableVoiceCues = 0;
            Source->Stop();
        }
    }
}

void UAudioSubsystem::UpdateVoiceCueStatus()
{
    bVoiceCuesDisabled = bVoiceCuesDisabledManually;
    for (INT i = 0; i < GetSourceCount(); i++)
    {
        FAbstractSource* Source = GetSourceByIndex(i);
        if (Source->IsPlaying())
            bVoiceCuesDisabled |= (Source->IsPlaying() && Source->bDisableVoiceCues) ? 1 : 0;
    }
}

void UAudioSubsystem::DisableVoiceCuesManually(UBOOL bDisable)
{
    if (bVoiceCuesDisabledManually == bDisable)
        return;
    bVoiceCuesDisabledManually = bDisable;
    if (!bDisable)
        UpdateVoiceCueStatus();
    else
        bVoiceCuesDisabled = 1;
}

void UAudioSubsystem::SetViewport(UViewport* InViewport)
{
    if (Viewport == InViewport)
        return;
    Viewport = InViewport;
    EmptyQueuedSources();
    ClearAudioEnvironment();
    SetEnvironmentEffect(NULL, NULL);
    StopSound(NULL, NULL, -1.f);
    for (INT i = 0; i < Listeners.Num(); i++)
        GetListener(i)->Init(this, i);
    AmbientActors.Empty();
    if (InViewport && InViewport->Actor && InViewport->Actor->GetViewTarget())
    {
        ULevel* Level = InViewport->Actor->GetViewTarget()->XLevel;
        if (Level)
            for (INT i = 0; i < Level->iFirstDynamicActor; i++)
                if (Level->Actors[i] && Level->Actors[i]->AmbientSound)
                    AmbientActors.AddItem(Level->Actors[i]);
    }
    UClient* Client = Viewport ? (UClient*)Viewport->GetOuter() : NULL;
    if (!Client)
    {
        IMuseStop();
        return;
    }
    if (UGameEngine* GameEngine = Cast<UGameEngine>(Client->Engine))
        IMuseStartLevel((ALevelInfo*)GameEngine->GLevel->Actors[0]);
}

void UAudioSubsystem::Start(UViewport* InViewport)
{
    SetViewport(InViewport);
    StartTime = GUnknown462110;
    bStarted = 1;
    bWasPaused = 0;
    // pc (engine 0x103d8720): outside the editor, every loaded sound but a multisound's group and
    // the music (category 0) is registered now, so none loads in the middle of play; the xbox
    // (0x00070b64) does not
    for (INT i = 0; i < GObjObjects.Num(); i++)
    {
        USound* Sound = Cast<USound>(GObjObjects[i]);
        if (!Sound || Sound->IsA(USoundMultiple::StaticClass()) || !Sound->GetParams()->Category)
            continue;
        GWarn->StatusUpdatef(Sound->GetIndex(), GObjObjects.Num(), nullptr);
        RegisterSound(Sound);
    }
    PawnEnvironment = NULL;
    Environment = NULL;
    PreAmbientSourceId = 0;
    NextRandomOneShotTime = 0.f;
}

UBOOL UAudioSubsystem::Stop()
{
    SetViewport(NULL);
    EmptyQueuedSources();
    bStarted = 0;
    bVoiceCuesDisabledManually = 0;
    PawnEnvironment = NULL;
    Environment = NULL;
    PreAmbientSourceId = 0;
    NextRandomOneShotTime = 0.f;
    AmbientActors = TArray<AActor*>();
    return 1;
}

UBOOL UAudioSubsystem::Init()
{
    PawnEnvironment = NULL;
    Environment = NULL;
    PreAmbientSourceId = 0;
    bWasRealtime = 0;
    bStarted = 0;
    CurrentEffect = NULL;
    // the xbox also sets the top flag bit of the queue's count word; the port's arrays have no flag bits
    return 1;
}

// port: the pc's 0x103d1e50 takes the radius as it is; the xbox took RadiusXBox when it was set
FLOAT USound::GetRadius()
{
    return GetParams()->Radius;
}

// port: the pc's 0x103ba770 takes MaxVolume as it is; the xbox took MaxVolumeXBox when it was set
FLOAT AActor::GetAmbientVolume(FLOAT Scale)
{
    return AmbientSound->GetParams()->MaxVolume * Scale;
}

void UAudioSubsystem::UpdateAmbientList(TArray<FAmbient>& Ambients, AActor* Actor, ULevel* Level, const FVector& InListenerLocation, INT ViewportIndex)
{
    DWORD Slot = Actor->GetIndex() * 16 + 6;
    INT i = 0;
    for (; i < GetSourceCount(); i++)
        if (GetSourceByIndex(i)->SlotFlags == Slot)
            break;
    UViewport* ListenerViewport = ((UClient*)Viewport->GetOuter())->Viewports[ViewportIndex];
    if (i != GetSourceCount())
        return;
    FAmbient* Ambient = NULL;
    for (AActor* A = Actor; A; A = A->Owner)
    {
        if (A == ListenerViewport->Actor->ViewTarget)
        {
            Ambient = &Ambients[Ambients.AddZeroed(1)];
            Ambient->Actor = Actor;
            FLOAT Radius = Actor->AmbientSound->GetRadius();
            FLOAT Volume = Actor->GetAmbientVolume(1.f);
            Ambient->Priority = SoundPriority(InListenerLocation, Actor->Location, Volume, Radius, 0x102, Slot);
            Ambient->Flags = 0x102;
            break;
        }
    }
    if (!Ambient)
    {
        FLOAT Multiplier = 1.f;
        if (!Level->IsAudibleAt(Actor->Location, InListenerLocation, Actor))
        {
            FPointRegion Region = Level->Model->PointRegion(Actor->Level, Actor->Location);
            Multiplier = Level->CalculateRadiusMultiplier(Region.ZoneNumber, GetListener(ViewportIndex)->Region.ZoneNumber);
        }
        FLOAT Reach = Actor->AmbientSound->GetParams()->Radius * 100.f * Multiplier;
        if (Reach * Reach < (Actor->Location - InListenerLocation).SizeSquared())
            return;
        Ambient = &Ambients[Ambients.AddZeroed(1)];
        Ambient->Actor = Actor;
        FLOAT Volume = Actor->GetAmbientVolume(1.f);
        Ambient->Priority = SoundPriority(InListenerLocation, Actor->Location, Volume, Reach, 2, Slot);
        Ambient->Flags = 2;
    }
    Ambient->SlotFlags = Slot;
    Ambient->ViewportIndex = ViewportIndex;
}

void UAudioSubsystem::NoteDestroy(AActor* Actor)
{
    if (Actor->Inventory)
        NoteDestroy(Actor->Inventory);
    for (INT i = 0; i < GetSourceCount(); i++)
    {
        FAbstractSource* Source = GetSourceByIndex(i);
        if (Source->Actor != Actor)
            continue;
        if ((Source->SlotFlags & 0xe) == 6 || Source->Sound->Looping)
            Source->Stop();
        else
            Source->Actor = NULL;
    }
    for (INT i = 0; i < QueuedSources.Num(); i++)
        if (QueuedSources[i]->Actor == Actor)
            QueuedSources[i]->Actor = NULL;
    APawn* Pawn = Cast<APawn>(Actor);
    if (Pawn && Pawn->Level && Pawn->Level->MusicState)
        Pawn->Level->MusicState->mBattleBaddies.RemoveItem(Pawn);
}

UBOOL UAudioSubsystem::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
    const TCHAR* Str = Cmd;
    if (ParseCommand(&Str, TEXT("PAUSESOUNDS")))
    {
        PauseAllSounds(1, 0);
        return 1;
    }
    if (ParseCommand(&Str, TEXT("UNPAUSESOUNDS")))
    {
        PauseAllSounds(0, 0);
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("STOPSOUNDS")))
    {
        for (INT i = 0; i < GetSourceCount(); i++)
        {
            FAbstractSource* Source = GetSourceByIndex(i);
            if ((Source->SlotFlags & 0xe) == 0xe)
                Source->Stop();
        }
        return 1;
    }
    // each SHOW command toggles one debug display
    static const struct { const TCHAR* Command; DWORD Flag; } Toggles[] =
    {
        { TEXT("SHOWASTAT"), 0x100 }, { TEXT("SHOWENV"), 0x20 }, { TEXT("SHOWSFX"), 0x40 }, { TEXT("SHOWCHANNELS"), 0x200 },
        { TEXT("SHOWQMEM"), 0x80 }, { TEXT("SHOWSOUNDS"), 0x1 }, { TEXT("SHOWDUCK"), 0x2 }, { TEXT("SHOWVOICE"), 0x4 },
        { TEXT("SHOWAMBIENT"), 0x8 }, { TEXT("SHOWSTREAMED"), 0x10 },
    };
    for (INT i = 0; i < ARRAY_COUNT(Toggles); i++)
    {
        if (ParseCommand(&Cmd, Toggles[i].Command))
        {
            DebugFlags ^= Toggles[i].Flag;
            return 1;
        }
    }
    if (ParseCommand(&Cmd, TEXT("CHECKSOUNDPLAYING")))
    {
        for (INT i = 0; i < GetSourceCount(); i++)
        {
            FAbstractSource* Source = GetSourceByIndex(i);
            if (Source->Sound && !appStrcmp(Source->Sound->GetName(), Cmd))
            {
                Ar.Logf(TEXT("1"));
                return 1;
            }
        }
        Ar.Logf(TEXT("0"));
        return 1;
    }
    return 0;
}

// 0x00070b26. the more important first.
static INT CompareAmbients(const FAmbient& A, const FAmbient& B)
{
    return B.Priority - A.Priority < 0.f ? -1 : 1;
}

// how far the source's ambient sound reaches from where it is heard, occlusion included
static FLOAT AmbientReach(UAudioSubsystem* Audio, ULevel* Level, FAbstractSource* Source, const FVector& ListenerLocation)
{
    AActor* Actor = Source->Actor;
    FLOAT Multiplier = 1.f;
    if (!Level->IsAudibleAt(Actor->Location, ListenerLocation, Actor))
    {
        FPointRegion Region = Level->Model->PointRegion(Actor->Level, Actor->Location);
        Multiplier = Level->CalculateRadiusMultiplier(Region.ZoneNumber, Audio->GetListener(Source->ViewportIndex)->Region.ZoneNumber);
    }
    return Source->Sound->GetParams()->Radius * 100.f * Multiplier;
}

void UAudioSubsystem::UpdateAmbients(UBOOL bFindNew)
{
    ULevel* Level = Viewport->Actor->GetViewTarget()->XLevel;
    UClient* Client = (UClient*)Viewport->GetOuter();
    if (bFindNew)
    {
        TArray<FAmbient> Ambients;
        // each actor is heard by the nearest player, and both builds list it under that player's viewport
        auto Consider = [&](AActor* Actor)
        {
            if (!Actor || !Actor->AmbientSound)
                return;
            INT Nearest = 0;
            FLOAT NearestDistSq = (Actor->Location - GetListener(0)->Location).SizeSquared();
            for (INT v = 1; v < Client->Viewports.Num(); v++)
            {
                FLOAT DistSq = (Actor->Location - GetListener(v)->Location).SizeSquared();
                if (DistSq < NearestDistSq)
                {
                    Nearest = v;
                    NearestDistSq = DistSq;
                }
            }
            UpdateAmbientList(Ambients, Actor, Level, GetListener(Nearest)->Location, Nearest);
        };
        for (INT i = Level->iFirstDynamicActor; i < Level->Actors.Num(); i++)
            Consider(Level->Actors[i]);
        for (INT i = 0; i < AmbientActors.Num(); i++)
            Consider(AmbientActors[i]);
        if (Ambients.Num())
        {
            // 0x00071b1f
            Sort(&Ambients[0], Ambients.Num(), CompareAmbients);
            for (INT i = 0; i < Ambients.Num(); i++)
            {
                FAmbient& Ambient = Ambients[i];
                if (!IsSoundActive(Ambient.Actor, Ambient.Actor->AmbientSound)
                    && !PlayUSound(Ambient.Actor, Ambient.Actor->AmbientSound, Ambient.Actor->Location, Ambient.Flags, 0.4f,
                        Ambient.ViewportIndex, Ambient.Priority))
                    break;
            }
        }
    }
    for (INT i = 0; i < GetSourceCount(); i++)
    {
        FAbstractSource* Source = GetSourceByIndex(i);
        if (!Source->bInUse || (Source->SlotFlags & 0xe) != 6 || !Source->Actor)
            continue;
        FVector ListenerAt = GetListener(Source->ViewportIndex)->Location;
        FLOAT Reach = Source->Actor->AmbientSound ? AmbientReach(this, Level, Source, ListenerAt) : 0.f;
        if (!Source->Actor->AmbientSound)
            Source->Stop();
        else if ((Reach + 10.f) * (Reach + 10.f) < (Source->Actor->Location - ListenerAt).SizeSquared() && Source->FadeState != 2)
            StopSound(Source->Actor, Source->Actor->AmbientSound, 0.3f);
    }
    for (INT i = 0; i < QueuedSources.Num(); i++)
    {
        FAbstractSource* Source = QueuedSources[i];
        if (!Source->bInUse || (Source->SlotFlags & 0xe) != 6 || !Source->Actor)
            continue;
        FVector ListenerAt = GetListener(Source->ViewportIndex)->Location;
        FLOAT Reach = Source->Actor->AmbientSound ? AmbientReach(this, Level, Source, ListenerAt) : 0.f;
        // the queue compares against the reach squared plus ten
        if (!Source->Actor->AmbientSound || Reach * Reach + 10.f < (Source->Actor->Location - ListenerAt).SizeSquared())
            Source->Stop();
    }
}

void UAudioSubsystem::DebugOutputSelf(FOutputDevice& Ar)
{
    // pc (engine 0x103d15a0): the object's own lines come first. the xbox's (0x00073891) starts with the sources.
    UObject::DebugOutputSelf(Ar);
    Ar.Logf(TEXT("Sources: %d\n"), GetSourceCount());
    Ar.Logf(TEXT("Voice cues disabled manually: %d\n"), bVoiceCuesDisabledManually);
    Ar.Logf(TEXT("Voice cues disabled: %d\n"), bVoiceCuesDisabled);
    Ar.Logf(TEXT("NumDuckingVoicesPlaying: %d\n"), NumDuckingVoicesPlaying);
    for (INT i = 0; i < GetSourceCount(); i++)
    {
        FAbstractSource* Source = GetSourceByIndex(i);
        if (!Source->Sound)
            continue;
        const TCHAR* ActorName = Source->Actor ? Source->Actor->GetName() : TEXT("");
        Ar.Logf(Source->Sound->Streaming ? TEXT("$ %s %s %.2f\n") : TEXT("%s %s %.2f\n "), Source->Sound->GetName(), ActorName, (DOUBLE)Source->Volume);
    }
}

// ---------------------------------------------------------------------------------------------- settings natives
// each asks the engine's audio subsystem; without one they answer 0

// 0x000fdfe9
void APlayerController::execGetVoiceVolume(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(FLOAT*)Result = GEngine->Audio ? GEngine->Audio->GetVoiceVolume() : 0.f;
}

// 0x000fe03a
void APlayerController::execSetVoiceVolume(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(Volume);
    P_FINISH;
    if (GEngine->Audio)
        GEngine->Audio->SetVoiceVolume(Volume);
}

// 0x000fe0a2
void APlayerController::execGetSoundVolume(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(FLOAT*)Result = GEngine->Audio ? GEngine->Audio->GetSoundVolume() : 0.f;
}

// 0x000fe0f3
void APlayerController::execSetSoundVolume(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(Volume);
    P_FINISH;
    if (GEngine->Audio)
        GEngine->Audio->SetSoundVolume(Volume);
}

// 0x000fe15b
void APlayerController::execGetMusicVolume(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(FLOAT*)Result = GEngine->Audio ? GEngine->Audio->GetMusicVolume() : 0.f;
}

// 0x000fe1ac
void APlayerController::execSetMusicVolume(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(Volume);
    P_FINISH;
    if (GEngine->Audio)
        GEngine->Audio->SetMusicVolume(Volume);
}

// 0x000fe214
void APlayerController::execGetUseLowQualitySound(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(DWORD*)Result = GEngine->Audio ? (BYTE)GEngine->Audio->GetUseLowQualitySound() : 0;
}

// 0x000fe25b
void APlayerController::execSetUseLowQualitySound(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(bLowQuality);
    P_FINISH;
    if (GEngine->Audio)
        GEngine->Audio->SetUseLowQualitySound(bLowQuality != 0);
}

// 0x000fe2c0
void APlayerController::execGet3DSoundSupported(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(DWORD*)Result = GEngine->Audio ? GEngine->Audio->GetCapsHasDirectSound3D() : 0;
}

// 0x000fe304
void APlayerController::execGetUse3DSound(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(DWORD*)Result = GEngine->Audio ? (BYTE)GEngine->Audio->GetUse3DSound() : 0;
}

// 0x000fe34b
void APlayerController::execSetUse3DSound(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(bUse);
    P_FINISH;
    if (GEngine->Audio)
        GEngine->Audio->SetUse3DSound(bUse != 0);
}

// 0x000fe3b0
void APlayerController::execGetUseEAX(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(DWORD*)Result = GEngine->Audio ? (BYTE)GEngine->Audio->GetUseEAX() : 0;
}

// 0x000fe3f7. whether there was a subsystem to set.
void APlayerController::execSetUseEAX(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(bUse);
    P_FINISH;
    if (!GEngine->Audio)
    {
        *(DWORD*)Result = 0;
        return;
    }
    GEngine->Audio->SetUseEAX(bUse != 0);
    *(DWORD*)Result = 1;
}

// 0x000fe46c
void APlayerController::execGetMaxSupportedEAXVersion(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(INT*)Result = GEngine->Audio ? GEngine->Audio->GetMaxSupportedEAXVersion() : 0;
}

// 0x000fe4b0
void APlayerController::execGetMaxCapsSupportedEAXVersion(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(INT*)Result = GEngine->Audio ? GEngine->Audio->GetCapsMaxEAXVersion() : 0;
}

// 0x000fe4f4
void APlayerController::execSetUseEAXVersion(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Version);
    P_FINISH;
    *(INT*)Result = GEngine->Audio ? GEngine->Audio->SetUseEAXVersion(Version) : 0;
}

// 0x000fe561
void APlayerController::execGetUseEAXVersion(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(INT*)Result = GEngine->Audio ? GEngine->Audio->GetUseEAXVersion() : 0;
}

// 0x000fe5aa
void APlayerController::execGetNumAudioChannels(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(INT*)Result = GEngine->Audio ? GEngine->Audio->GetNumChannels() : 0;
}

// 0x000fe5ee. whether there was a subsystem to set.
void APlayerController::execSetNumAudioChannels(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Channels);
    P_FINISH;
    if (!GEngine->Audio)
    {
        *(DWORD*)Result = 0;
        return;
    }
    GEngine->Audio->SetNumChannels(Channels);
    *(DWORD*)Result = 1;
}

// 0x000e0299
void AActor::execStopAllMusic(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(FadeOutTime);
    P_FINISH;
    if (XLevel->Engine->Audio)
        XLevel->Engine->Audio->StopAllMusic(FadeOutTime);
}

// 0x000e05d8
void AActor::execPauseSound(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(USound, Sound);
    P_GET_UBOOL(bPause);
    P_FINISH;
    if (Sound && GAudioSubsystem->IsSoundActive(this, Sound))
        GAudioSubsystem->PauseSound(this, Sound, bPause);
}

// 0x000e055c
void AActor::execIsSoundPaused(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(USound, Sound);
    P_FINISH;
    *(DWORD*)Result = Sound && GAudioSubsystem->IsSoundActive(this, Sound) && GAudioSubsystem->IsSoundPaused(this, Sound);
}

// 0x000e0d10
void APlayerController::execSaveAudioConfig(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (GEngine->Audio)
        GEngine->Audio->SaveConfig(0x4000, NULL, NULL);
}

void APlayerController::SetNetSpeed(INT NewSpeed)
{
    UNetDriver* Driver = XLevel->NetDriver;
    if (!Player || NewSpeed <= 1800 || !Driver || !Driver->ServerConnection)
        return;
    if (Driver->MaxClientRate <= NewSpeed)
        NewSpeed = Driver->MaxClientRate;
    if (NewSpeed < Player->CurrentNetSpeed)
        GEngine->Audio->SetVoiceNetRate(GEngine->Audio->GetVoiceNetRate() * NewSpeed / Player->CurrentNetSpeed);
    Driver->ServerConnection->CurrentNetSpeed = NewSpeed;
    Player->CurrentNetSpeed = NewSpeed;
}

void APlayerController::SetPlayer(UPlayer* InPlayer)
{
    if (InPlayer->Actor)
        InPlayer->Actor->Player = NULL;
    Player = InPlayer;
    InPlayer->Actor = this;
    SetNetSpeed(ClientCap);
    if (Cast<UViewport>(InPlayer))
        eventInitInputSystem();
    BYTE NetMode = Level->NetMode;
    if ((NetMode == 3 || NetMode == 2) && XLevel->Engine->Audio && !XLevel->IsDedicatedServer())
    {
        ALevelInfo* Info = (ALevelInfo*)XLevel->Actors[0];
        if (!Info->IsSplitScreen() && !Info->IsSystemLink())
            XLevel->Engine->Audio->EnterVoiceChat();
    }
}

// 0x000fde91
void APlayerController::execSetNetSpeed(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(NewSpeed);
    P_FINISH;
    SetNetSpeed(NewSpeed);
}

// ---------------------------------------------------------------------------------------------- console music

// the audio subsystem of the console's viewport's level, if any
static UAudioSubsystem* ConsoleAudio(UConsole* Console)
{
    APlayerController* Player = Console->ViewportOwner->Actor;
    if (!Player || !Player->XLevel || !Player->XLevel->Engine)
        return NULL;
    return Player->XLevel->Engine->Audio;
}

UBOOL UConsole::IsMenuBackgroundMusicPlaying(USound* Sound)
{
    UAudioSubsystem* Audio = ConsoleAudio(this);
    return Audio ? Audio->IsSoundActive(NULL, Sound) : 0;
}

void UConsole::StartMenuBackgroundMusic(USound* Sound)
{
    if (UAudioSubsystem* Audio = ConsoleAudio(this))
        Audio->PlayUSound(NULL, Sound, FVector(0.f, 0.f, 0.f), 0x10a, 0.f, 0, 0.f);
}

void UConsole::StopMenuBackgroundMusic(USound* Sound)
{
    if (UAudioSubsystem* Audio = ConsoleAudio(this))
        Audio->StopSound(NULL, Sound, 0.f);
}

// 0x000ca45e
void UConsole::execIsMenuBackgroundMusicPlaying(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(USound, Sound);
    P_FINISH;
    *(DWORD*)Result = (BYTE)IsMenuBackgroundMusicPlaying(Sound);
}

// 0x000ca4b9
void UConsole::execStartMenuBackgroundMusic(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(USound, Sound);
    P_FINISH;
    if (Sound)
        StartMenuBackgroundMusic(Sound);
}

// 0x000ca512
void UConsole::execStopMenuBackgroundMusic(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(USound, Sound);
    P_FINISH;
    if (Sound)
        StopMenuBackgroundMusic(Sound);
}

// 0x000e5c47. pc (engine 0x104f7540): the queue is four sounds long when the audio device has more than 16 channels
// and two otherwise, and the sound already in the slot is stopped before the new one starts. the xbox kept five and
// stopped the oldest after starting the new one.
void AWeapon::execPlayOwnedSoundOnQueue(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(USound, Sound);
    P_FINISH;
    if (!Sound)
        return;
    const INT Slot = Sound->Looping ? 2 : 0;
    UAudioSubsystem* Audio = GEngine->Audio;
    if (soundQ[CurrIndex] && Audio)
    {
        if (FAbstractSource* Source = FindSourceWithId(Audio, soundQ[CurrIndex]))
            Source->Stop();
        soundQ[CurrIndex] = 0;
    }
    PlayOwnedSound(Sound, Slot);
    Audio = GEngine->Audio;
    if (Audio)
    {
        USound* Rendered = Sound->GetRenderedSound();
        FAbstractSource* Queued = NULL;
        for (INT i = 0; i < Audio->QueuedSources.Num(); i++)
        {
            if (Audio->QueuedSources[i]->Matches(this, Rendered))
            {
                Queued = Audio->QueuedSources[i];
                break;
            }
        }
        soundQ[CurrIndex] = Queued ? Queued->Id : 0;
    }
    const INT Length = GEngine->Audio && GEngine->Audio->GetNumChannels() > 16 ? 4 : 2;
    CurrIndex = (CurrIndex + 1) % Length;
}

// 0x000719b5. the sources by priority, the most important first.
static void SortSourcesByPriority(FAbstractSource** Sources, INT Num)
{
    Sort(Sources, Num, [](FAbstractSource* A, FAbstractSource* B) { return B->Priority - A->Priority >= 0.f ? 1 : -1; });
}

// 0x00075b00. once a frame for each viewport: ducking, the listener, pausing with the level, the environment and
// ambient sounds, then for the first viewport every source by priority: those past the voice count stop and the
// rest start or carry on.
void UAudioSubsystem::Update(FSceneNode* SceneNode)
{
    FPortZone PortZone(PZ_AudioUpdate);
    if (!Viewport)
        return;
    DOUBLE StartUpdate = 0.0;
    if (DebugFlags & 0x100)
        StartUpdate = appSeconds();
    UClient* Client = (UClient*)Viewport->GetOuter();
    INT ViewportIndex = INDEX_NONE;
    Client->Viewports.FindItem(SceneNode->Viewport, ViewportIndex);
    UViewport* SceneViewport = Client->Viewports[ViewportIndex];
    ULevel* Level = SceneViewport->Actor->GetViewTarget()->XLevel;
    FLOAT DeltaTime = static_cast<FLOAT>(GUnknown462110 - StartTime);
    StartTime = GUnknown462110;
    if (DeltaTime < 0.0001f)
        DeltaTime = 0.0001f;
    else if (1.f <= DeltaTime)
        DeltaTime = 1.f;
    UpdateDuckVolume(DeltaTime);
    { FPortZone PortListener(PZ_AudioListener); GetListener(ViewportIndex)->Update(SceneNode); }
    const UBOOL bRealtime = SceneViewport->IsRealtime();
    if (!bRealtime && bWasRealtime)
    {
        ClearAudioEnvironment();
        StopAllSounds(0);
    }
    bWasRealtime = bRealtime;
    const UBOOL bPaused = Level->IsPaused();
    if (bPaused != bWasPaused)
    {
        PauseCaching(bPaused);
        StopAllSounds(0xb8);
        PauseAllSounds(bPaused, 8);
        bWasPaused = bPaused;
    }
    if (!Level->IsPaused())
    {
        if (ViewportIndex == 0)
        {
            FListener* Listener = GetListener(0);
            FPortZone PortListener(PZ_AudioListener);
            UpdateListener(Listener);
            SetEnvironmentEffect(Listener->Effect, Listener->EffectXbox);
            UpdateAudioEnvData(*Listener);
            PlayEnvironmentalAudio(*Listener);
            DOUBLE StartAmbients = 0.0;
            if (DebugFlags & 0x100)
                StartAmbients = appSeconds();
            {
                FPortZone PortAmbients(PZ_AudioAmbients);
                UpdateAmbients(bRealtime);
            }
            if (DebugFlags & 0x100)
                AmbientTime = appSeconds() - StartAmbients;
        }
        FPortZone PortMusic(PZ_AudioMusic);
        IMuseTick();
    }
    PlatformTick(static_cast<FLOAT>(GetListener(ViewportIndex)->DeltaTime));

    // a new view target cuts off the old one's sounds of type 3
    if (LastViewTarget != Viewport->Actor->GetViewTarget())
    {
        for (INT i = 0; i < GetSourceCount(); i++)
        {
            if ((GetSourceByIndex(i)->SlotFlags & 0xe) == 6)
                GetSourceByIndex(i)->Stop();
        }
    }
    LastViewTarget = Viewport->Actor->GetViewTarget();
    if (ViewportIndex >= 1)
        return;

    PortZoneEnter(PZ_AudioPriority);
    TArray<FAbstractSource*> Sources = QueuedSources;
    for (INT i = 0; i < GetSourceCount(); i++)
    {
        FAbstractSource* Source = GetSourceByIndex(i);
        if (Source->Sound && Source->IsPlaying())
            Sources.AddItem(Source);
    }
    DOUBLE StartPriority = 0.0;
    if (DebugFlags & 0x100)
        StartPriority = appSeconds();
    const INT NumSources = Sources.Num();
    for (INT i = 0; i < NumSources; i++)
        Sources[i]->UpdateBase(static_cast<FLOAT>(GetListener(Sources[i]->ViewportIndex)->DeltaTime));
    if (DebugFlags & 0x100)
        SourceBaseUpdateTime = appSeconds() - StartPriority;
    if (NumSources)
        SortSourcesByPriority(Sources.GetData(), NumSources);
    PortZoneLeave();

    // the priority of the first source that gets no voice. both builds cut it to a whole number (cvttss2si) and
    // compare the sources against that.
    const INT Cutoff = static_cast<INT>(NumSources < GetSourceCount() + 1 ? 0.f : Sources[GetSourceCount()]->Priority);
    // pc (engine 0x103d9160): the voices not kept playing are counted. the xbox's (0x00075b00) does not count them.
    INT FreeVoices = GetSourceCount();
    for (INT i = 0; i < GetSourceCount(); i++)
    {
        FAbstractSource* Source = GetSourceByIndex(i);
        if (!Source->IsPlaying())
            continue;
        if (Source->Priority <= static_cast<FLOAT>(Cutoff) && !(GetSourceByIndex(i)->SlotFlags & 1))
            Source->Stop();
        else
            FreeVoices--;
    }
    // pc (engine 0x103d9160): with ImpactNumChannelThreshold or fewer voices free, queued positional effects named
    // imp_* or exp_GEN_proxMine_01 are dropped when no voice is free or their priority is under 1.88; one waiting past
    // the voices takes the dropped one's place. the xbox (0x00075b00) has no such pass.
    if (FreeVoices <= ImpactNumChannelThreshold)
    {
        INT Next = GetSourceCount();
        for (INT i = 0; i < Sources.Num(); i++)
        {
            FAbstractSource* Source = Sources[i];
            if (!Source->IsQueued() || !(Source->Flags & 0x40) || (Source->Flags & 0x100))
                continue;
            const TCHAR* Name = Source->Sound->GetName();
            if (appStrncmp(Name, TEXT("imp_"), 4) != 0 && appStrcmp(Name, "exp_GEN_proxMine_01") != 0)
                continue;
            if (FreeVoices > 0 && !(Source->Priority < 1.88))
                continue;
            if (i < GetSourceCount() && Next < Sources.Num())
                Exchange(Sources[i], Sources[Next++]);
            Source->Stop();
        }
    }

    DOUBLE StartPlay = 0.0;
    if (DebugFlags & 0x100)
        StartPlay = appSeconds();
    for (INT i = 0; i < Min(GetSourceCount(), NumSources); i++)
    {
        FAbstractSource* Source = Sources[i];
        // port: only queued sources start. a voice the mixer finished since the list was made would play again.
        if (!Source->bInUse || !(static_cast<FLOAT>(Cutoff) < Source->Priority) || !Source->IsQueued())
            continue;
        // pc (engine 0x103d9160): a sound over two seconds long that is out of hearing (radius under 0.001) and has
        // none of the flags 0xb3e is stopped, not started. the xbox (0x00075b00) starts it.
        if (!(Source->Flags & 0xb3e) && Source->Sound->GetDuration() > 2.f && Source->SmoothedRadius < 0.001f)
        {
            Source->Stop();
            continue;
        }
        const INT QueuedId = Source->Id;
        USound* QueuedSound = Source->Sound;
        PlaySource(Source);
        // port: which queued voice line got a voice
        if (QueuedSound && QueuedSound->GetParams()->Category == 1)
            GLog->Logf(TEXT("voice line: start %s id %d %s"), QueuedSound->GetName(), QueuedId, Source->Sound ? TEXT("playing") : TEXT("dropped"));
        // category 1 sounds may be subtitled
        if (!Source->Sound || Source->Sound->GetParams()->Category != 1)
            continue;
        if (Source->Actor && UObject::IsValid(Source->Actor))
        {
            APawn* Pawn = Cast<APawn>(Source->Actor);
            if (Pawn)
                Pawn->EndTalkTime = Source->Sound->GetDuration() + SceneViewport->Actor->Level->TimeSeconds;
        }
        UGameEngine* GameEngine = Cast<UGameEngine>(GEngine);
        if (GameEngine)
        {
            const INT bDisableVoiceCues = (Source->Sound->GetParams()->bDisableVoiceCues & 1) != 0;
            GameEngine->eventPotentialSubtitledSoundPlayed(FString(Source->Sound->GetName()), Source->Sound->GetDuration(),
                SceneViewport->Actor, bDisableVoiceCues);
        }
    }
    if (DebugFlags & 0x100)
        PlayTime = appSeconds() - StartPlay;

    DOUBLE StartSources = 0.0;
    if (DebugFlags & 0x100)
        StartSources = appSeconds();
    NumDuckingVoicesPlaying = 0;
    bVoiceCuesDisabled = bVoiceCuesDisabledManually;
    FPortZone PortSources(PZ_AudioSources);
    for (INT i = 0; i < GetSourceCount(); i++)
    {
        FAbstractSource* Source = GetSourceByIndex(i);
        if (!Source->IsPlaying())
            continue;
        Source->Update(static_cast<FLOAT>(GetListener(Source->ViewportIndex)->DeltaTime));
        bVoiceCuesDisabled |= (Source->Unknown34 && Source->bDisableVoiceCues) ? 1 : 0;
        if (Source->Sound->GetParams()->bDisableVoiceCues & 1)
            NumDuckingVoicesPlaying++;
    }
    if (DebugFlags & 0x100)
        SourceUpdateTime = appSeconds() - StartSources;
    EmptyQueuedSources();
    FPortZone PortPlatform(PZ_AudioPlatform);
    PlatformUpdate(SceneNode, DeltaTime);
    if (DebugFlags & 0x100)
        UpdateTime = appSeconds() - StartUpdate;
}

const TCHAR* GPortSoundCaller = nullptr;

static const TCHAR* NameOrNone(UObject* Object)
{
    return Object ? Object->GetName() : TEXT("None");
}

// one line per source with how much occlusion has shrunk its radius
static void DrawOcclusionList(UAudioSubsystem* Audio, UCanvas* Canvas, UBOOL bUntypedOnly)
{
    Canvas->CurX = 10.f;
    Canvas->CurY = 10.f;
    Canvas->DrawColor = FColor(255, 0, 255, 255);
    for (INT i = 0; i < Audio->GetSourceCount(); i++)
    {
        FAbstractSource* Source = Audio->GetSourceByIndex(i);
        if (static_cast<FLOAT>(Canvas->SizeY) < Canvas->CurY)
        {
            Canvas->CurX += 280.f;
            Canvas->CurY = 10.f;
        }
        if (!Source->SlotFlags || !Source->Sound || (bUntypedOnly && (Source->SlotFlags & 0xe)))
            Canvas->WrappedPrintf(Canvas->TinyFont, 0, TEXT("%s"), TEXT("-----"));
        else
        {
            const FLOAT Open = 1.f - Source->SmoothedRadius / Source->BaseRadius;
            FLOAT Occlusion = Open < 1e-5f || Open != Open ? 1e-5f : Open;
            Occlusion = Occlusion * Occlusion * Occlusion * Occlusion * Occlusion;
            if (0.f > Occlusion)
                Occlusion = 0.f;
            else if (!(1.f > Occlusion))
                Occlusion = 1.f;
            if (Source->Flags & 0x100)
                Canvas->DrawColor = FColor(0, 0, 255, 255);
            else
                Canvas->DrawColor = FColor(255, static_cast<BYTE>(static_cast<INT>(Occlusion * 255.f)), 0, 255);
            if (!(Source->Flags & 0x100))
                Canvas->WrappedPrintf(Canvas->TinyFont, 0, TEXT("%s : Occ:%f"), Source->Sound->GetName(), static_cast<DOUBLE>(Occlusion));
            else
                Canvas->WrappedPrintf(Canvas->TinyFont, 0, TEXT("%s"), Source->Sound->GetName());
        }
        Canvas->CurY += 5.f;
    }
}

// the names of the sources of one type, those with flag 0x100 in red on the left
static void DrawSourceTypeList(UAudioSubsystem* Audio, UCanvas* Canvas, DWORD Type)
{
    Canvas->CurX = 20.f;
    Canvas->CurY = 20.f;
    Canvas->DrawColor = FColor(255, 0, 255, 255);
    for (INT i = 0; i < Audio->GetSourceCount(); i++)
    {
        FAbstractSource* Source = Audio->GetSourceByIndex(i);
        if (!Source->SlotFlags || !Source->Sound || (Source->SlotFlags & 0xe) != Type)
            continue;
        if (!(Source->Flags & 0x100))
        {
            Canvas->CurX = 320.f;
            Canvas->DrawColor = FColor(255, 0, 255, 255);
        }
        else
        {
            Canvas->CurX = 20.f;
            Canvas->DrawColor = FColor(0, 0, 255, 255);
        }
        Canvas->CurY += 10.f;
        Canvas->WrappedPrintf(Canvas->TinyFont, 0, TEXT("%s"), Source->Sound->GetName());
    }
}

void UAudioSubsystem::Render(INT Unused)
{
    UCanvas* Canvas = Viewport->Canvas;
    const FColor Yellow(0, 255, 255, 255);
    const FColor Red(0, 0, 255, 255);
    const FColor Green(0, 255, 0, 255);
    const FColor Blue(255, 0, 0, 255);
    if (DebugFlags & 0x100)
    {
        Canvas->Style = 1;
        Canvas->CurX = 20.f;
        Canvas->CurY = 320.f;
        Canvas->DrawColor = Yellow;
        Canvas->WrappedPrintf(Canvas->TinyFont, 0, TEXT("Audio DT_Update: %f"), UpdateTime);
        Canvas->WrappedPrintf(Canvas->TinyFont, 0, TEXT("-Audio DT_SourceBaseUpdate: %f"), SourceBaseUpdateTime);
        Canvas->WrappedPrintf(Canvas->TinyFont, 0, TEXT("-Audio DT_SourceUpdate: %f"), SourceUpdateTime);
        Canvas->WrappedPrintf(Canvas->TinyFont, 0, TEXT("-Audio DT_AmbientUpdate: %f"), AmbientTime);
        Canvas->WrappedPrintf(Canvas->TinyFont, 0, TEXT("-Audio DT_SourcePlay: %f"), PlayTime);
    }
    else if (DebugFlags & 0x20)
    {
        Canvas->CurX = 0.f;
        Canvas->CurY = static_cast<FLOAT>(Viewport->SizeY - 20);
        FListener* Listener = GetListener(0);
        const FString PawnEnvironmentName(NameOrNone(Listener->PawnEnvironmentClass));
        const FString PawnEnvironmentCause(NameOrNone(Listener->EnvironmentPawn));
        const FString ZoneEnvironmentName(NameOrNone(Listener->EnvironmentClass));
        const FString ZoneEnvironmentCause(NameOrNone(Listener->EnvironmentZone));
        const TCHAR* const Labels[4] = { TEXT("Physics Environment Name: %s"), TEXT("Physics Environment Cause: %s"),
            TEXT("Zone Environment Name: %s"), TEXT("Zone Environment Cause: %s") };
        const FString* const Values[4] = { &PawnEnvironmentName, &PawnEnvironmentCause, &ZoneEnvironmentName, &ZoneEnvironmentCause };
        Canvas->Style = 1;
        for (INT i = 0; i < 4; i++)
        {
            Canvas->CurX = 20.f;
            Canvas->CurY = 320.f + 20.f * i;
            Canvas->DrawColor = Yellow;
            Canvas->WrappedPrintf(Canvas->TinyFont, 0, Labels[i], **Values[i]);
        }
    }
    if (DebugFlags & 1)
    {
        // a grid of the voices: playing ones by name, red when they have an actor
        Canvas->DrawColor = Red;
        Canvas->Style = 1;
        INT X = 0;
        INT Y = 100;
        FLineBatcher LineBatcher(Viewport->RI, 0);
        for (INT i = 0; i < GetSourceCount(); i++)
        {
            FAbstractSource* Source = GetSourceByIndex(i);
            Canvas->CurX = static_cast<FLOAT>(X);
            Canvas->CurY = static_cast<FLOAT>(Y);
            if (!Source->SlotFlags || !Source->Sound)
            {
                INT XL, YL;
                Canvas->WrappedStrLenf(Canvas->TinyFont, XL, YL, TEXT("NONE"));
            }
            else
            {
                Canvas->DrawColor = Source->Actor ? Red : Green;
                Canvas->WrappedPrintf(Canvas->TinyFont, 0, TEXT("%s"), Source->Sound->GetName());
            }
            X += 120;
            if (Viewport->SizeX - 120 < X)
            {
                Y += 60;
                X = 0;
            }
        }
    }
    if (DebugFlags & 0x80)
    {
        Canvas->Style = 1;
        Canvas->CurX = 20.f;
        Canvas->CurY = 440.f;
        Canvas->DrawColor = Yellow;
        // the xbox also reads 0 for an array whose memory it does not own; the port's arrays always own theirs
        const DWORD Size = QueuedSources.GetData() ? static_cast<DWORD>(appMallocSize(QueuedSources.GetData())) : 0;
        Canvas->WrappedPrintf(Canvas->TinyFont, 0, TEXT("Queued Source Array Memory : %d"), (Size >> 2) * 0xac);
    }
    if (DebugFlags & 2)
    {
        // bars for how far each duck has dipped
        Canvas->CurX = 0.f;
        Canvas->CurY = static_cast<FLOAT>(Viewport->SizeY - 20);
        FString Music(TEXT("")), Sfx(TEXT("")), Voice(TEXT(""));
        const INT MusicBars = static_cast<INT>(Ducks[0].Current * 30.f);
        const INT SfxBars = static_cast<INT>(Ducks[2].Current * 30.f);
        const INT VoiceBars = static_cast<INT>(Ducks[1].Current * 30.f);
        for (INT n = MusicBars; n != 0; n--)
            Music += TEXT("I");
        for (INT n = SfxBars; n != 0; n--)
            Sfx += TEXT("I");
        for (INT n = VoiceBars; n != 0; n--)
            Voice += TEXT("I");
        Canvas->Style = 1;
        Canvas->CurX = 20.f;
        Canvas->CurY = 400.f;
        Canvas->DrawColor = Red;
        Canvas->WrappedPrintf(Canvas->TinyFont, 0, TEXT("MUSIC Duck: %s"), *Music);
        Canvas->CurX = 20.f;
        Canvas->CurY = 420.f;
        Canvas->DrawColor = Green;
        Canvas->WrappedPrintf(Canvas->TinyFont, 0, TEXT("SFX   Duck: %s"), *Sfx);
        Canvas->CurX = 20.f;
        Canvas->CurY = 440.f;
        Canvas->DrawColor = Blue;
        Canvas->WrappedPrintf(Canvas->TinyFont, 0, TEXT("VOICE Duck: %s"), *Voice);
    }
    if (DebugFlags & 4)
        DrawSourceTypeList(this, Canvas, 10);
    if (DebugFlags & 0x40)
        DrawOcclusionList(this, Canvas, 1);
    if (DebugFlags & 0x200)
        DrawOcclusionList(this, Canvas, 0);
    if (DebugFlags & 8)
        DrawSourceTypeList(this, Canvas, 6);
    if (DebugFlags & 0x10)
    {
        // streamed sounds and their volume
        Canvas->CurX = 20.f;
        Canvas->CurY = 20.f;
        Canvas->DrawColor = FColor(255, 0, 255, 255);
        for (INT i = 0; i < GetSourceCount(); i++)
        {
            FAbstractSource* Source = GetSourceByIndex(i);
            if (!Source->SlotFlags || !Source->Sound || !Source->Sound->Streaming)
                continue;
            Canvas->CurX = 20.f;
            Canvas->DrawColor = Red;
            Canvas->CurY += 10.f;
            Canvas->WrappedPrintf(Canvas->TinyFont, 0, TEXT("%s : %f"), Source->Sound->GetName(), static_cast<DOUBLE>(Source->VolumeMultiplier));
        }
    }
}

// --- the pc's wave data: its length, and the low quality option's downsampling ----------------

// pc 0x103d2240
UBOOL FWaveModInfo::ReadWaveInfo(TArray<BYTE>& WavData)
{
    // port: the pc reads the header of an empty array too
    if (WavData.Num() < 12)
        return 0;
    BYTE* Base = WavData.GetData();
    WaveDataEnd = Base + WavData.Num();
    if (*reinterpret_cast<DWORD*>(Base + 8) != 0x45564157) // WAVE
        return 0;
    pMasterSize = reinterpret_cast<DWORD*>(Base + 4);

    // each search walks the chunks from the first; a chunk's length is padded to an even size
    auto Find = [&](DWORD Id) -> BYTE*
    {
        BYTE* Chunk = Base + 12;
        if (Base + 20 < WaveDataEnd)
        {
            do
            {
                if (*reinterpret_cast<DWORD*>(Chunk) == Id)
                    return Chunk;
                Chunk += ((*reinterpret_cast<DWORD*>(Chunk + 4) + 1) & ~1u) + 8;
            } while (Chunk + 8 < WaveDataEnd);
        }
        return Chunk;
    };
    // port: the pc reads the id at the walk's end even past the data
    auto Is = [&](BYTE* Chunk, DWORD Id) { return Chunk + 4 <= WaveDataEnd && *reinterpret_cast<DWORD*>(Chunk) == Id; };

    BYTE* Format = Find(0x20746d66); // fmt
    if (!Is(Format, 0x20746d66))
        return 0;
    pSamplesPerSec = reinterpret_cast<DWORD*>(Format + 12);
    pAvgBytesPerSec = reinterpret_cast<DWORD*>(Format + 16);
    pFormat = Format + 8;
    pBlockAlign = reinterpret_cast<_WORD*>(Format + 20);
    pChannels = reinterpret_cast<_WORD*>(Format + 10);
    pBitsPerSample = reinterpret_cast<_WORD*>(Format + 22);

    BYTE* Data = Find(0x61746164); // data
    if (!Is(Data, 0x61746164))
        return 0;
    SampleDataStart = Data + 8;
    pWaveDataSize = reinterpret_cast<DWORD*>(Data + 4);
    SampleDataSize = *pWaveDataSize;
    OldBitsPerSample = *pBitsPerSample;
    SampleDataEnd = SampleDataStart + SampleDataSize;
    NewDataSize = SampleDataSize;

    // the sample loops, whose points UpdateWaveData moves
    BYTE* Sampler = Find(0x6c706d73); // smpl
    if (Sampler + 4 < WaveDataEnd && *reinterpret_cast<DWORD*>(Sampler) == 0x6c706d73)
    {
        SampleLoopsNum = reinterpret_cast<INT*>(Sampler + 8)[7];
        pSampleLoop = reinterpret_cast<FSampleLoop*>(Sampler + 44);
    }
    return 1;
}

// pc 0x103d70e0
UBOOL FWaveModInfo::UpdateWaveData(TArray<BYTE>& WavData)
{
    if (NewDataSize < SampleDataSize)
    {
        *pWaveDataSize = NewDataSize;
        const INT Shrink = static_cast<INT>(((SampleDataSize + 1) & ~1u) - ((NewDataSize + 1) & ~1u));
        *pMasterSize -= Shrink;
        *pBlockAlign = static_cast<_WORD>((*pBitsPerSample >> 3) * *pChannels);
        *pAvgBytesPerSec = *pBlockAlign * *pSamplesPerSec;
        if (SampleLoopsNum)
        {
            const DWORD Scale = (*pBitsPerSample * SampleDataSize) / NewDataSize;
            FSampleLoop* Loop = pSampleLoop;
            for (INT i = 0; i < SampleLoopsNum; i++, Loop++)
            {
                Loop->dwStart = (OldBitsPerSample * Loop->dwStart) / Scale;
                Loop->dwEnd = (OldBitsPerSample * Loop->dwEnd) / Scale;
            }
        }
        // the chunks after the samples move down over what was freed
        for (INT i = 0; i < WaveDataEnd - SampleDataEnd; i++)
            SampleDataEnd[i - Shrink] = SampleDataEnd[i];
        WavData.Remove(WavData.Num() - Shrink, Shrink);
        ReadWaveInfo(WavData);
    }
    return 1;
}

// pc 0x103d0a30. each pair of 16 bit samples becomes one 8 bit sample, the error carried on.
void FWaveModInfo::HalveReduce16to8()
{
    SWORD* Samples = reinterpret_cast<SWORD*>(SampleDataStart);
    const DWORD Count = SampleDataSize >> 2;
    INT Previous = Samples[0];
    INT Error = 0;
    for (DWORD i = 0; i < Count; i++)
    {
        const INT Next = Samples[i * 2 + 1];
        Error += Next + 0x20000 + Samples[i * 2] * 2 + Previous;
        INT Out = (Error + 0x200) & static_cast<INT>(0xfffffc00);
        if (Out > 0x3fc00)
            Out = 0x3fc00;
        Error -= Out;
        SampleDataStart[i] = static_cast<BYTE>(Out >> 10);
        Previous = Next;
    }
    NewDataSize = Count;
    *pBitsPerSample = 8;
    *pSamplesPerSec >>= 1;
    NoiseGate = 1;
}

// pc 0x103d0ab0. 16 bit samples to 8 bit, the error carried on.
void FWaveModInfo::Reduce16to8()
{
    SWORD* Samples = reinterpret_cast<SWORD*>(SampleDataStart);
    const DWORD Count = SampleDataSize >> 1;
    INT Error = 0;
    for (DWORD i = 0; i < Count; i++)
    {
        Error = Samples[i] + 0x8000 + Error;
        INT Out = (Error + 0x7f) & static_cast<INT>(0xffffff00);
        if (Out > 0xff00)
            Out = 0xff00;
        Error -= Out;
        SampleDataStart[i] = static_cast<BYTE>(static_cast<DWORD>(Out) >> 8);
    }
    NewDataSize = Count;
    *pBitsPerSample = 8;
    NoiseGate = 1;
}

// pc 0x103d0b20. half the rate, each new sample from a pair of old ones.
void FWaveModInfo::HalveData()
{
    if (*pBitsPerSample == 16)
    {
        SWORD* Samples = reinterpret_cast<SWORD*>(SampleDataStart);
        const DWORD Count = SampleDataSize >> 2;
        INT Previous = Samples[0];
        INT Error = 0;
        for (DWORD i = 0; i < Count; i++)
        {
            const INT Next = Samples[i * 2 + 1];
            Error += Next + 0x20000 + Samples[i * 2] * 2 + Previous;
            DWORD Out = static_cast<DWORD>(Error + 2) & 0x3fffc;
            if (Out > 0x3fffc)
                Out = 0x3fffc;
            Error -= static_cast<INT>(Out);
            Samples[i] = static_cast<SWORD>(static_cast<SWORD>(static_cast<INT>(Out) >> 2) - 0x8000);
            Previous = Next;
        }
        NewDataSize = Count * 2;
        *pSamplesPerSec >>= 1;
    }
    else if (*pBitsPerSample == 8)
    {
        BYTE* Samples = SampleDataStart;
        const DWORD Count = SampleDataSize >> 1;
        INT Error = 0;
        DWORD Previous = Samples[0];
        for (DWORD i = 0; i < Count; i++)
        {
            const DWORD Next = Samples[i * 2 + 1];
            Error += static_cast<INT>(Next + Samples[i * 2] * 2 + Previous);
            DWORD Out = static_cast<DWORD>(Error + 2) & 0x3fc;
            if (Out > 0x3fc)
                Out = 0x3fc;
            Error -= static_cast<INT>(Out);
            Samples[i] = static_cast<BYTE>(Out >> 2);
            Previous = Next;
        }
        NewDataSize = Count;
        *pSamplesPerSec >>= 1;
    }
}

// pc 0x103d8880
void FSoundData::Load()
{
    if (SavedPos > 0)
    {
        TLazyArray<BYTE>::Load();
        Owner->Duration = GetPeriod();
        CheckForDownSample();
    }
}

// pc 0x103d7c20. with the low quality option, 16 bit data becomes 8 bit and rates of 22050 and up
// are halved. the editor keeps its sounds whole.
void FSoundData::CheckForDownSample()
{
    UBOOL bReduce = 0;
    UBOOL bHalve = 0;
    // the pc also tests GIsEditor; the port has no editor
    if (GAudioSubsystem && GAudioSubsystem->GetUseLowQualitySound())
        bReduce = bHalve = 1;
    if (!bReduce && !bHalve)
        return;
    FWaveModInfo Info;
    if (Info.ReadWaveInfo(*this) && Info.SampleDataSize > 4)
    {
        bReduce = bReduce && *Info.pBitsPerSample == 16;
        bHalve = bHalve && *Info.pSamplesPerSec > 22049;
        if (bReduce)
        {
            if (bHalve)
                Info.HalveReduce16to8();
            else
                Info.Reduce16to8();
        }
        else if (bHalve)
        {
            Info.HalveData();
        }
        Info.UpdateWaveData(*this);
    }
}

// pc 0x103d7e20
FLOAT FSoundData::GetPeriod()
{
    TLazyArray<BYTE>::Load();
    FWaveModInfo Info;
    if (!Info.ReadWaveInfo(*this))
        return 0.f;
    const INT Rate = static_cast<INT>(*Info.pChannels * *Info.pBitsPerSample * *Info.pSamplesPerSec);
    if (!Rate)
        return 0.f;
    return static_cast<FLOAT>(*Info.pWaveDataSize) * 8.f / static_cast<FLOAT>(Rate);
}

USound::USound()
    : Data(this)
{
    Looping = 0;
    Streaming = 0;
    Handle = 0;
    Parent = nullptr;
    Duration = -1.f;
    Likelihood = 1.f;
}
