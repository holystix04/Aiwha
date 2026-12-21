// matinee playback: the scene manager, its actions and sub actions, and the camera path. names follow the
// script classes where there is one; the rest are invented.
#include "EngineClasses.h"
#include "UnRender.h"
#include "UnEngineGlobals.h"

// 0x00472290. the number of scenes playing.
INT GNumActiveScenes = 0;

// 0x000fb06c (name invented)
static UBOOL StartInterpolator(FInterpolator& Interp, FLOAT Duration)
{
    Interp.bDone = 0;
    if (Duration > 0.f)
    {
        Interp._value = 0.f;
        Interp._speed = 0.f;
        Interp._acceleration = 1.f / (Duration * Duration * 0.25f);
        Interp._totalTime = Duration;
        Interp._remainingTime = Duration;
        return 1;
    }
    Interp.bDone = 1;
    return 0;
}

// 0x000fb73c (name invented). speeds up for the first half and slows down for the second.
static void TickInterpolator(FInterpolator& Interp, FLOAT DeltaTime)
{
    if (Interp.bDone)
        return;
    const FLOAT Half = Interp._totalTime * 0.5f;
    Interp._remainingTime -= DeltaTime;
    if (Interp._remainingTime >= Half)
        Interp._speed += Interp._acceleration * DeltaTime;
    else
        Interp._speed -= Interp._acceleration * DeltaTime;
    Interp._value += DeltaTime * Interp._speed;
    Interp.bDone = Interp._remainingTime < 0.f;
}

// 0x00183b26, pc (engine 0x104565b0). -1 for an action that is not in the scene, so the next one is the first; this
// answered 0.
static INT GetActionIndex(ASceneManager* SM, UMatAction* Action)
{
    if (SM)
    {
        for (INT i = 0; i < SM->Actions.Num(); i++)
        {
            if (SM->Actions[i] == Action)
                return i;
        }
    }
    return INDEX_NONE;
}

// 0x00183b5e (name invented)
static UMatAction* GetNextAction(ASceneManager* SM, UMatAction* Action)
{
    if (!SM)
        return nullptr;
    const INT Index = GetActionIndex(SM, Action);
    return Index < SM->Actions.Num() - 1 ? SM->Actions[Index + 1] : SM->Actions[0];
}

// 0x00183b9e (name invented)
static UMatAction* GetPrevAction(ASceneManager* SM, UMatAction* Action)
{
    if (!SM)
        return nullptr;
    INT Index = GetActionIndex(SM, Action);
    if (Index < 1)
        Index = SM->Actions.Num();
    return SM->Actions[Index - 1];
}

// 0x00183bd3 (name invented). a pause never curves. anything else is assumed to be a move, as on the xbox.
static BYTE GetPathStyle(UMatAction* Action)
{
    if (Cast<UActionPause>(Action))
        return 0;
    return Cast<UActionMoveCamera>(Action)->PathStyle;
}

// 0x00183c1c (name invented). steps a cubic bezier by forward differences and returns the length walked.
static FLOAT EvalBezier(const FVector* Points, INT NumPoints, TArray<FVector>& Out)
{
    const FLOAT Step = 1.f / static_cast<FLOAT>(NumPoints - 1);
    const FLOAT Step2 = Step * Step;
    const FLOAT Step3 = Step2 * Step;

    const FVector A = (Points[0] + (Points[2] - Points[1] * 2.f)) * 3.f;
    const FVector B = (Points[3] - Points[2] * 3.f + Points[1] * 3.f) - Points[0];
    const FVector B6 = B * 6.f;

    FVector First = (Points[1] - Points[0]) * 3.f * Step + A * Step2 + B * Step3;
    FVector Second = A * 2.f * Step2 + B6 * Step3;
    const FVector Third = B6 * Step3;

    FLOAT Length = 0.f;
    FVector Point = Points[0];
    FVector Prev = Point;
    Out.AddItem(Point);
    for (INT i = 1; i < NumPoints; i++)
    {
        Point = Point + First;
        First = First + Second;
        Second = Second + Third;
        Length += (Prev - Point).Size();
        Out.AddItem(Point);
        Prev = Point;
    }
    return Length;
}

// 0x001840d2 (name invented). samples the path from Action to the action after it.
static void SamplePathSegment(ASceneManager* SM, UMatAction* Action, TArray<FVector>& Out)
{
    UMatAction* Next = GetNextAction(SM, Action);
    if (!Action || !Next || Action == Next || !Action->IntPoint || !Next->IntPoint)
        return;

    FVector Points[4];
    Points[0] = Action->IntPoint->Location;
    Points[3] = Next->IntPoint->Location;
    if (GetPathStyle(Next) == 0)
    {
        FVector Dir = Points[3] - Points[0];
        const FLOAT Third = Dir.Size() * (1.f / 3.f);
        if (!Dir.IsZero())
            Dir = Dir.SafeNormal();
        Points[1] = Points[0] + Dir * Third;
        Points[2] = Points[3] - Dir * Third;
    }
    else
    {
        Points[1] = Points[0] + Action->StartControlPoint;
        Points[2] = Points[3] + Next->EndControlPoint;
    }
    Next->PathLength = EvalBezier(Points, 100, Out);
}

// 0x000fb0bf
UMatAction* ASceneManager::GetActionFromPct(FLOAT InScenePct)
{
    for (INT i = 0; i < Actions.Num(); i++)
    {
        if (InScenePct <= Actions[i]->PctEnding)
            return Actions[i];
    }
    return nullptr;
}

// 0x000fb0fd
FLOAT ASceneManager::GetActionPctFromScenePct(FLOAT InScenePct)
{
    if (!CurrentAction)
        CurrentAction = GetActionFromPct(InScenePct);
    const FLOAT Duration = CurrentAction->PctDuration != 0.f ? CurrentAction->PctDuration : 1.f;
    FLOAT Pct = (InScenePct - CurrentAction->PctStarting) / Duration;
    if (Pct < 0.0001f)
        Pct = 0.0001f;
    if (Pct > 100.f)
        Pct = 100.f;
    return Pct;
}

// 0x000fb1e9
FVector ASceneManager::GetLocation(TArray<FVector>& InSamples, FLOAT InScenePct)
{
    if (InSamples.Num() == 0)
        return Viewer->Location;
    const FLOAT Pos = static_cast<FLOAT>(InSamples.Num() - 1) * GetActionPctFromScenePct(InScenePct);
    const INT Index = static_cast<INT>(Pos);
    const FLOAT Frac = Pos - static_cast<FLOAT>(Index);
    FVector Result = InSamples[Index];
    if (Frac != 0.f)
        Result = Result + (InSamples[Index + 1] - Result) * Frac;
    return Result;
}

namespace
{
    struct FPathSample
    {
        INT Index;
        UMatAction* Action;
    };

    // 0x000fb2b5 (name invented). sample 99 and past run on into the next action, except off the end of the scene.
    FPathSample GetPathSample(ASceneManager* SM, INT Sample, UMatAction* Action)
    {
        FPathSample Result;
        Result.Index = Sample;
        Result.Action = Action;
        if (Sample > 98)
        {
            Result.Index = Sample - 99;
            Result.Action = GetNextAction(SM, Action);
        }
        if (Result.Action == SM->Actions[0])
        {
            Result.Action = Action;
            Result.Index = 99;
        }
        return Result;
    }
}

// 0x000fb302
void ASceneManager::ChangeOrientation(FOrientation InOrientation)
{
    CamOrientation = InOrientation;
    CamOrientation.StartingRotation = Viewer->Rotation;
    StartInterpolator(RotInterpolator, CamOrientation.EaseIntime);
}

// 0x000fb81f. InSamples and bIsRuntime are passed by the caller and never read.
FRotator ASceneManager::GetRotation(TArray<FVector>& InSamples, FLOAT InScenePct, const FVector& InViewerLocation,
    const FRotator& InViewerRotation, UMatAction* InAction, UBOOL bIsRuntime)
{
    FVector Wanted(static_cast<FLOAT>(InViewerRotation.Pitch), static_cast<FLOAT>(InViewerRotation.Yaw),
        static_cast<FLOAT>(InViewerRotation.Roll));
    const FLOAT ActionPct = GetActionPctFromScenePct(InScenePct);

    const INT Style = CamOrientation.CamOrientation;
    if (Style == 2)
    {
        // face along the path
        const FLOAT Pos = ActionPct * 99.f;
        const INT Index = static_cast<INT>(Pos);
        const FPathSample A = GetPathSample(this, Index, InAction);
        const FPathSample B = GetPathSample(this, Index + 1, InAction);
        const FPathSample C = GetPathSample(this, Index + 2, InAction);
        const FVector& P0 = A.Action->SampleLocations[A.Index];
        const FVector& P1 = B.Action->SampleLocations[B.Index];
        const FVector& P2 = C.Action->SampleLocations[C.Index];
        const FLOAT Frac = Pos - static_cast<FLOAT>(Index);
        const FVector Dir = (P1 - P0) * (1.f - Frac) + (P2 - P1) * Frac;
        const FRotator Rot = Dir.Rotation();
        Wanted = FVector(static_cast<FLOAT>(Rot.Pitch), static_cast<FLOAT>(Rot.Yaw), static_cast<FLOAT>(Rot.Roll));
    }
    else if (Style == 1 && CamOrientation.LookAt)
    {
        const FRotator Rot = (CamOrientation.LookAt->Location - InViewerLocation).Rotation();
        Wanted = FVector(static_cast<FLOAT>(Rot.Pitch), static_cast<FLOAT>(Rot.Yaw), static_cast<FLOAT>(Rot.Roll));
    }
    else if (Style == 3)
    {
        // turn from the last point's rotation to this one's
        UMatAction* Prev = GetPrevAction(this, InAction);
        if (InAction && Prev)
        {
            AInterpolationPoint* Point = Prev->IntPoint;
            const FRotator Delta = InAction->IntPoint->Rotation - Point->Rotation;
            Wanted = FVector(static_cast<FLOAT>(Delta.Pitch) * ActionPct + static_cast<FLOAT>(Point->Rotation.Pitch),
                static_cast<FLOAT>(Delta.Yaw) * ActionPct + static_cast<FLOAT>(Point->Rotation.Yaw),
                static_cast<FLOAT>(Delta.Roll) * ActionPct + static_cast<FLOAT>(Point->Rotation.Roll));
        }
    }

    const FRotator& Start = CamOrientation.StartingRotation;
    Wanted.X -= static_cast<FLOAT>(Start.Pitch);
    Wanted.Y -= static_cast<FLOAT>(Start.Yaw);
    Wanted.Z -= static_cast<FLOAT>(Start.Roll);
    if (CamOrientation.bReversePitch)
        Wanted.X += Wanted.X >= 0.f ? -65535.f : 65535.f;
    if (CamOrientation.bReverseYaw)
        Wanted.Y += Wanted.Y >= 0.f ? -65535.f : 65535.f;
    if (CamOrientation.bReverseRoll)
        Wanted.Z += Wanted.Z >= 0.f ? -65535.f : 65535.f;

    const FLOAT Alpha = RotInterpolator._value;
    FRotator Result;
    Result.Pitch = static_cast<INT>(CameraShake.X + Wanted.X * Alpha + static_cast<FLOAT>(Start.Pitch));
    Result.Yaw = static_cast<INT>(CameraShake.Y + static_cast<FLOAT>(Start.Yaw) + Wanted.Y * Alpha);
    Result.Roll = static_cast<INT>(CameraShake.Z + static_cast<FLOAT>(Start.Roll) + Wanted.Z * Alpha);
    return Result;
}

// 0x000fb7aa
void ASceneManager::eventSceneStarted()
{
    ProcessEvent(FindFunctionChecked(FName(TEXT("SceneStarted"), FNAME_Intrinsic)), nullptr);
}

// 0x000fb7c0
void ASceneManager::eventSceneEnded()
{
    ProcessEvent(FindFunctionChecked(FName(TEXT("SceneEnded"), FNAME_Intrinsic)), nullptr);
}

// 0x000fbe8c (name invented). works out where each action and sub action falls in the scene.
void ASceneManager::RefreshSceneTimes()
{
    TotalSceneTime = GetTotalSceneTime();
    CurrentTime = 0.f;
    FLOAT Elapsed = 0.f;
    SubActions.Empty();
    for (INT i = 0; i < Actions.Num(); i++)
    {
        UMatAction* Action = Actions[i];
        Action->PctStarting = Elapsed / TotalSceneTime;
        Action->PctEnding = (Action->Duration + Elapsed) / TotalSceneTime;
        Action->PctDuration = Action->PctEnding - Action->PctStarting;
        for (INT j = 0; j < Action->SubActions.Num(); j++)
        {
            UMatSubAction* Sub = Action->SubActions[j];
            Sub->Status = 0;
            Sub->PctStarting = (Sub->Delay + Elapsed) / TotalSceneTime;
            Sub->PctEnding = (Sub->Duration + Sub->Delay + Elapsed) / TotalSceneTime;
            Sub->PctDuration = Sub->PctEnding - Sub->PctStarting;
            if (USubActionOrientation* Orient = Cast<USubActionOrientation>(Sub))
            {
                // the xbox stores the pointer in this int. nothing reads it back.
                Orient->CamOrientation.MA = static_cast<INT>(reinterpret_cast<uintptr_t>(Sub));
                Orient->CamOrientation.PctInStart = Sub->PctStarting;
                Orient->CamOrientation.PctInEnd = Orient->CamOrientation.EaseIntime / TotalSceneTime + Sub->PctStarting;
                Orient->CamOrientation.PctInDuration = Orient->CamOrientation.PctInEnd - Sub->PctStarting;
            }
            SubActions.AddItem(Sub);
        }
        Elapsed += Action->Duration;
    }
}

// 0x000fbe11
void ASceneManager::SceneEnded()
{
    bIsRunning = 0;
    bIsSceneStarted = 0;
    PrevOrientation.MA = 0;
    eventSceneEnded();
    SampleLocations.Empty();
    GNumActiveScenes--;
    APlayerController* PC = Cast<APlayerController>(Viewer);
    if (bCinematicView && PC)
    {
        if (UViewport* Viewport = Cast<UViewport>(PC->Player))
            Viewport->Unknown158 = 0;
    }
}

// 0x000fc032 (name invented). rebuilds the sampled path and any durations set from a path velocity.
void ASceneManager::PreparePath()
{
    SampleLocations.Empty();
    for (INT i = 0; i < Actions.Num(); i++)
    {
        Actions[i]->SampleLocations.Empty();
        SamplePathSegment(this, GetPrevAction(this, Actions[i]), SampleLocations);
        SamplePathSegment(this, GetPrevAction(this, Actions[i]), Actions[i]->SampleLocations);
        if (Actions[i]->bConstantPathVelocity && Actions[i]->PathVelocity != 0.f)
            Actions[i]->Duration = Actions[i]->PathLength / Actions[i]->PathVelocity;
    }
}

// 0x000fc10a
void ASceneManager::PostEditChange()
{
    Super::PostEditChange();
    PreparePath();
}

// 0x000fc11a
void ASceneManager::SceneStarted()
{
    bIsRunning = 1;
    RefreshSceneTimes();
    eventSceneStarted();
    SceneSpeed = 1.f;
    FOrientation Orientation = {};
    Orientation.CamOrientation = 2;
    CurrentAction = nullptr;
    ChangeOrientation(Orientation);
    GNumActiveScenes++;
    APlayerController* PC = Cast<APlayerController>(Viewer);
    if (bCinematicView && PC)
    {
        if (UViewport* Viewport = Cast<UViewport>(PC->Player))
            Viewport->Unknown158 = 1;
    }
}

// 0x000fc1e7
void ASceneManager::PostBeginPlay()
{
    Super::PostBeginPlay();
    PreparePath();
}

// 0x000fc1f7
void ASceneManager::UpdateViewerFromPct(FLOAT InScenePct)
{
    if (InScenePct < 0.0001f)
        InScenePct = 0.0001f;
    if (InScenePct > 100.f)
        InScenePct = 100.f;

    CurrentAction = GetActionFromPct(InScenePct);
    if (!CurrentAction || CurrentAction->SampleLocations.Num() == 0)
        return;

    const FVector Location = GetLocation(CurrentAction->SampleLocations, InScenePct);
    XLevel->FarMoveActor(Viewer, Location, 0, 1, 1);

    CameraShake = FVector(0.f, 0.f, 0.f);
    for (INT i = 0; i < SubActions.Num(); i++)
    {
        if (SubActions[i]->Status != 3)
            SubActions[i]->Update(InScenePct, this);
    }

    const FRotator Rotation = GetRotation(SampleLocations, InScenePct, Viewer->Location, Viewer->Rotation, CurrentAction, 1);
    FCheckResult Hit(1.f);
    XLevel->MoveActor(Viewer, FVector(0.f, 0.f, 0.f), Rotation, Hit, 0, 0, 0, 0, 0);
}

// 0x000fc5fc
UBOOL ASceneManager::Tick(FLOAT DeltaTime, ELevelTick TickType)
{
    if (!Super::Tick(DeltaTime, TickType) && !bIsRunning)
        return 0;
    if (!bIsRunning)
        return 1;

    if (!bIsSceneStarted)
    {
        bIsSceneStarted = 1;
        SceneStarted();
        if (Actions.Num())
        {
            FCheckResult Hit(1.f);
            XLevel->MoveActor(Viewer, FVector(0.f, 0.f, 0.f), Actions[0]->IntPoint->Rotation, Hit, 0, 0, 0, 0, 0);
        }
    }
    else
    {
        if (!RotInterpolator.bDone)
            TickInterpolator(RotInterpolator, DeltaTime);
        CurrentTime += SceneSpeed * DeltaTime;
    }

    const FLOAT Pct = CurrentTime / TotalSceneTime;
    PctSceneComplete = Pct;
    // pc (engine 0x104e8880): only a value above 1 ends the scene, as on the xbox. a scene of no length has 0 / 0 in its
    // first tick, which is not above 1, so it ends (and triggers what follows) a tick later.
    if (!(Pct > 1.f))
    {
        if (Viewer)
        {
            const FVector OldLocation = Viewer->Location;
            UpdateViewerFromPct(Pct);
            if (DeltaTime > 0.f)
            {
                const FLOAT OneOver = 1.f / DeltaTime;
                Viewer->Velocity = (Viewer->Location - OldLocation) * OneOver;
            }
        }
        return 1;
    }

    SceneEnded();
    if (NextSceneTag != NAME_None)
        eventTriggerEvent(NextSceneTag, Viewer, OldPawn);
    else if (bLooping)
        eventTriggerEvent(Tag, Viewer, OldPawn);
    return 1;
}

// 0x000fafde
void UMatAction::PostLoad()
{
    Super::PostLoad();
    if (IntPoint && IntPoint->bDeleteMe)
        IntPoint = nullptr;
}

// 0x000fb01e. 0 once the sub action has finished.
UBOOL UMatSubAction::Update(FLOAT InScenePct, ASceneManager* InSM)
{
    if (Status == 2)
    {
        Status = 3;
        return 0;
    }
    if (InScenePct > PctStarting && !(PctEnding < InScenePct))
        Status = 1;
    else if (InScenePct > PctEnding)
        Status = 2;
    return 1;
}

// 0x000fb055, and 0x000fb067 for orientations
UBOOL UMatSubAction::IsRunning()
{
    return Status == 1 || Status == 2;
}

// how far through its time the sub action is. an ending one is always all the way.
static FLOAT SubActionAlpha(const UMatSubAction* Sub, FLOAT InScenePct)
{
    FLOAT Alpha = (InScenePct - Sub->PctStarting) / Sub->PctDuration;
    // pc (engine 0x104e5523): the start as well for an action that takes no time, where the sum is not a number
    if (!(Alpha >= 0.0001f))
        Alpha = 0.0001f;
    else if (Alpha > 1.f)
        Alpha = 1.f;
    if (Sub->Status == 2)
        Alpha = 1.f;
    return Alpha;
}

// 0x000fbc96
FString UMatSubAction::GetStatusDesc()
{
    switch (Status)
    {
    case 0: return TEXT("SASTATUS_Waiting");
    case 1: return TEXT("SASTATUS_Running");
    case 2: return TEXT("SASTATUS_Ending");
    case 3: return TEXT("SASTATUS_Expired");
    }
    return TEXT("Unknown");
}

// 0x000fbd5b
FString UMatSubAction::GetStatString()
{
    return FString::Printf(TEXT("TYPE : %s, Status : %s, Delay : %1.1f, Duration : %1.1f"), *Desc, *GetStatusDesc(),
        static_cast<DOUBLE>(Delay), static_cast<DOUBLE>(Duration));
}

// 0x000fb344
UBOOL USubActionFOV::Update(FLOAT InScenePct, ASceneManager* InSM)
{
    if (!UMatSubAction::Update(InScenePct, InSM))
        return 0;
    if (IsRunning())
    {
        APlayerController* PC = Cast<APlayerController>(InSM->Viewer);
        if (FOV.Min == 0.f && PC)
            FOV.Min = PC->FovAngle;
        const FLOAT Alpha = SubActionAlpha(this, InScenePct);
        if (PC)
            PC->FovAngle = (FOV.Max - FOV.Min) * Alpha + FOV.Min;
    }
    return 1;
}

// 0x000fc40e
FString USubActionFOV::GetStatString()
{
    FString Result = UMatSubAction::GetStatString();
    Result += *FString::Printf(TEXT(", Start : %1.1f, End : %1.1f\n"), static_cast<DOUBLE>(FOV.Min), static_cast<DOUBLE>(FOV.Max));
    return Result;
}

// 0x000fb430
UBOOL USubActionCameraShake::Update(FLOAT InScenePct, ASceneManager* InSM)
{
    if (!UMatSubAction::Update(InScenePct, InSM))
        return 0;
    if (IsRunning())
    {
        // 0x000c5149. the xbox draws z, then y, then x.
        const FLOAT Z = Shake.Z.GetRand();
        const FLOAT Y = Shake.Y.GetRand();
        const FLOAT X = Shake.X.GetRand();
        InSM->CameraShake = InSM->CameraShake + FVector(X, Y, Z);
    }
    return 1;
}

// 0x000fb4a1
UBOOL USubActionOrientation::Update(FLOAT InScenePct, ASceneManager* InSM)
{
    if (!UMatSubAction::Update(InScenePct, InSM))
        return 0;
    if (!IsRunning())
        return 1;
    InSM->ChangeOrientation(CamOrientation);
    Status = 3;
    return 0;
}

// 0x000faff9
void USubActionOrientation::PostLoad()
{
    Super::PostLoad();
    if (CamOrientation.LookAt && CamOrientation.LookAt->bDeleteMe)
        CamOrientation.LookAt = nullptr;
}

// 0x00184400 (name invented)
static FString GetOrientationDesc(INT Orientation)
{
    switch (Orientation)
    {
    case 1: return TEXT("Look at Actor");
    case 2: return TEXT("Face Path");
    case 3: return TEXT("Interpolation");
    case 4: return TEXT("Dolly");
    }
    return TEXT("None");
}

// 0x000fc482
FString USubActionOrientation::GetStatString()
{
    FString Result = UMatSubAction::GetStatString();
    FString ActorDesc;
    if (CamOrientation.CamOrientation == 1)
        ActorDesc = FString::Printf(TEXT(" Actor : %s,"), CamOrientation.LookAt ? CamOrientation.LookAt->GetName() : TEXT("NULL"));
    Result += *FString::Printf(TEXT(", Orientation : %s,%s EaseInTime : %1.1f\n"), *GetOrientationDesc(CamOrientation.CamOrientation),
        *ActorDesc, static_cast<DOUBLE>(CamOrientation.EaseIntime));
    return Result;
}

// 0x000fb4ee
UBOOL USubActionGameSpeed::Update(FLOAT InScenePct, ASceneManager* InSM)
{
    if (!UMatSubAction::Update(InScenePct, InSM))
        return 0;
    if (IsRunning())
    {
        if (GameSpeed.Min == 0.f)
            GameSpeed.Min = InSM->Level->TimeDilation;
        InSM->Level->TimeDilation = (GameSpeed.Max - GameSpeed.Min) * SubActionAlpha(this, InScenePct) + GameSpeed.Min;
    }
    return 1;
}

// 0x000fc40e
FString USubActionGameSpeed::GetStatString()
{
    FString Result = UMatSubAction::GetStatString();
    Result += *FString::Printf(TEXT(", Start : %1.1f, End : %1.1f\n"), static_cast<DOUBLE>(GameSpeed.Min), static_cast<DOUBLE>(GameSpeed.Max));
    return Result;
}

// 0x000fb59d
UBOOL USubActionSceneSpeed::Update(FLOAT InScenePct, ASceneManager* InSM)
{
    if (!UMatSubAction::Update(InScenePct, InSM))
        return 0;
    if (IsRunning())
    {
        if (SceneSpeed.Min == 0.f)
            SceneSpeed.Min = InSM->SceneSpeed;
        InSM->SceneSpeed = (SceneSpeed.Max - SceneSpeed.Min) * SubActionAlpha(this, InScenePct) + SceneSpeed.Min;
    }
    return 1;
}

// 0x000fc40e
FString USubActionSceneSpeed::GetStatString()
{
    FString Result = UMatSubAction::GetStatString();
    Result += *FString::Printf(TEXT(", Start : %1.1f, End : %1.1f\n"), static_cast<DOUBLE>(SceneSpeed.Min), static_cast<DOUBLE>(SceneSpeed.Max));
    return Result;
}

// 0x000fb640
UBOOL USubActionFade::Update(FLOAT InScenePct, ASceneManager* InSM)
{
    if (!UMatSubAction::Update(InScenePct, InSM))
        return 0;
    if (!IsRunning())
        return 1;
    if (APlayerController* PC = Cast<APlayerController>(InSM->Viewer))
    {
        PC->FlashFog = FVector(FadeColor.R * (1.f / 255.f), FadeColor.G * (1.f / 255.f), FadeColor.B * (1.f / 255.f));
        const FLOAT Alpha = SubActionAlpha(this, InScenePct);
        // only x is written
        PC->FlashScale.X = bFadeOut ? 1.f - Alpha : Alpha;
    }
    return 0;
}

// 0x000fc578
FString USubActionFade::GetStatString()
{
    FString Result = UMatSubAction::GetStatString();
    Result += *FString::Printf(TEXT("Fade [%s], Color : %d,%d,%d\n"), bFadeOut ? TEXT("Out") : TEXT("In"), FadeColor.R, FadeColor.G, FadeColor.B);
    return Result;
}

// 0x000fbcdf
UBOOL USubActionTrigger::Update(FLOAT InScenePct, ASceneManager* InSM)
{
    if (!UMatSubAction::Update(InScenePct, InSM))
        return 0;
    if (!IsRunning())
        return 1;
    InSM->eventTriggerEvent(EventName, InSM->Viewer, InSM->OldPawn);
    return 0;
}

// 0x000fc398
FString USubActionTrigger::GetStatString()
{
    FString Result = UMatSubAction::GetStatString();
    Result += *FString::Printf(TEXT(", Event : %s\n"), *EventName);
    return Result;
}

// 0x0012e7a6. a wire camera shape showing where the point looks.
void AInterpolationPoint::RenderEditorSelected(FLevelSceneNode* SceneNode, FRenderInterface* RI, FActorRenderData* Data)
{
    FLineBatcher Lines(RI, 1);
    const FCoords Axes = GMath.UnitCoords / Rotation;
    const FVector Up = Axes.YAxis;
    const FVector Side = Axes.ZAxis;
    const FVector Dirs[4] =
    {
        (Side - Up).SafeNormal(),
        (Side + Up).SafeNormal(),
        (FVector(0.f, 0.f, 0.f) - Side + Up).SafeNormal(),
        (FVector(0.f, 0.f, 0.f) - Side - Up).SafeNormal(),
    };

    FVector Near[4], Far[4];
    for (INT i = 0; i < 4; i++)
    {
        Near[i] = Location + Axes.XAxis * 24.f + Dirs[i] * 32.f;
        Far[i] = Location + Axes.XAxis * 128.f + Dirs[i] * 64.f;
    }

    const FColor White(0xff, 0xff, 0xff, 0xff);
    for (INT i = 0; i < 4; i++)
        Lines.DrawLine(Near[i], Near[(i + 1) % 4], White);
    for (INT i = 0; i < 4; i++)
        Lines.DrawLine(Far[i], Far[(i + 1) % 4], White);
    for (INT i = 0; i < 4; i++)
        Lines.DrawLine(Near[i], Far[i], White);

    AActor::RenderEditorSelected(SceneNode, RI, Data);
}
