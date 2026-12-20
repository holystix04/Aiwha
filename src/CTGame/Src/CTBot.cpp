#include "CTGamePrivate.h"
#include "PortProfile.h"

using namespace CTGame;

void ACTBot::Spawned()
{
    Situation = new(GetOuter()) ULocalSituation;
    MainGoals = new(GetOuter()) UGoalQueue;
    MainGoals->Bot = this;
    ScriptedGoals = new(GetOuter()) UGoalQueue;
    ScriptedGoals->Bot = this;
    ReflexGoals = new(GetOuter()) UGoalQueue;
    ReflexGoals->Bot = this;
    GestureGoals = new(GetOuter()) UGoalQueue;
    GestureGoals->Bot = this;
    for (INT i = 0; i < 8; i++)
    {
        if (RequiredStates[i])
            AddStateObject(RequiredStates[i]);
    }
}

// 0x0020f649
UStateObject* ACTBot::AddStateObject(UClass* Class)
{
    if (bDeleteMe)
        return nullptr;
    UStateObject* State = static_cast<UStateObject*>(StaticConstructObject(Class, GetOuter(), NAME_None, 0, nullptr, GError));
    States.AddItem(State);
    State->Setup(this);
    return State;
}

// 0x0020f6ad
UStateScriptWrapper* ACTBot::AddWrapperStateObject(FName WrappedState)
{
    if (bDeleteMe)
        return nullptr;
    UStateScriptWrapper* State = static_cast<UStateScriptWrapper*>(AddStateObject(UStateScriptWrapper::StaticClass()));
    State->WrappedState = WrappedState;
    return State;
}

// 0x0020f6cb
UStateObject* ACTBot::GetStateObject(UClass* Class, INT bCreate)
{
    for (INT i = 0; i < States.Num(); i++)
        if (States[i] && States[i]->GetClass() == Class)
            return States[i];
    return bCreate && !bDeleteMe ? AddStateObject(Class) : nullptr;
}

// 0x0020f817
UStateScriptWrapper* ACTBot::GetWrapperStateObject(FName WrappedState, INT bCreate)
{
    for (INT i = 0; i < States.Num(); i++)
    {
        // exact class match, subclasses are skipped
        if (States[i]->GetClass() == UStateScriptWrapper::StaticClass() && static_cast<UStateScriptWrapper*>(States[i])->WrappedState == WrappedState)
            return static_cast<UStateScriptWrapper*>(States[i]);
    }
    return bCreate ? AddWrapperStateObject(WrappedState) : nullptr;
}

// 0x0020f873
void ACTBot::SetScriptingPriority(FLOAT Priority)
{
    if (bDeleteMe)
        return;
    GetWrapperStateObject(NAME_Scripting, 1)->Priority = Priority;
    if (!StateWasForced)
        NextDecisionTime = 0.f;
}

// 0x001ff737
void ACTBot::execSetScriptingPriority(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(Priority);
    P_FINISH;
    SetScriptingPriority(Priority);
}

// 0x0020cef2. waits to land, then follows a pawn or goes to the actor's anchor. anything else sends the bot to
// its MoveTarget, which is not checked for null.
void ACTBot::execAddScriptedGotoGoal(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, SomeActor);
    P_GET_FLOAT(Tolerance);
    P_GET_UBOOL(OrientToPoint);
    P_FINISH;
    if (bDeleteMe)
        return;
    ScriptedGoals->AddGoal(new(GetOuter()) UGOAL_WaitForLanding);
    UGoalObject* Goal;
    if (SomeActor->IsA(APawn::StaticClass()))
    {
        Goal = new(GetOuter()) UGOAL_Follow(SomeActor, Tolerance, 1);
    }
    else if (ANavigationPoint* Anchor = SomeActor->GetAnchor())
    {
        ReserveNode(Anchor);
        Goal = new(GetOuter()) UGOAL_Goto(Anchor, static_cast<UBOOL>(OrientToPoint != 0));
    }
    else
    {
        Goal = new(GetOuter()) UGOAL_Goto(MoveTarget->Location, Tolerance);
    }
    Goal->FailuresLeft = 100000;
    ScriptedGoals->AddGoal(Goal);
}

void ACTBot::AddReflexAnimGoal(FName AnimName, FName BoneName, UBOOL bLoop, FLOAT MaxTime, INT Channel)
{
    if (!ReflexGoals)
        return;
    ReflexGoals->AddGoal(new(GetOuter()) UGOAL_WaitForLanding);
    ReflexGoals->AddGoal(new(GetOuter()) UGOAL_PlayAnim(AnimName, BoneName, bLoop, MaxTime, 1, Channel));
}

void ACTBot::AddReflexSleepGoal(FLOAT MaxTime)
{
    if (ReflexGoals)
        ReflexGoals->AddGoal(new(GetOuter()) UGOAL_Sleep(MaxTime));
}

// 0x0020f960. CreateIfNotFound defaults to true here.
void ACTBot::execGetState(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UClass, StateObjectClass);
    P_GET_UBOOL_OPTX(CreateIfNotFound, 1);
    P_FINISH;
    *static_cast<UStateObject**>(Result) = GetStateObject(StateObjectClass, CreateIfNotFound);
}

// 0x0020f9db. CreateIfNotFound defaults to true here.
void ACTBot::execGetWrapperState(FFrame& Stack, RESULT_DECL)
{
    P_GET_NAME(WrappedState);
    P_GET_UBOOL_OPTX(CreateIfNotFound, 1);
    P_FINISH;
    *static_cast<UStateScriptWrapper**>(Result) = GetWrapperStateObject(WrappedState, CreateIfNotFound);
}

// 0x002074fc
void UStateObject::Setup(ACTBot* InBot)
{
    Bot = InBot;
    OnSetup();
    SetupGoals();
}

// 0x00217696
void UStateObject::FixupSubObjectPointers()
{
    GetClass()->CleanupDestroyed(reinterpret_cast<BYTE*>(this));
}

// 0x002176a5
void UStateObject::DebugOutput(FOutputDevice& Ar)
{
    Ar.Logf(TEXT("%s\n"), GetClass()->GetName());
    DebugOutputSelf(Ar);
    if (Goals)
        Goals->DebugOutput(Ar);
}

// 0x00200185
FColor UStateObject::DebugColor() const
{
    FColor Color;
    Color.R = Color.G = Color.B = 0x80;
    Color.A = 0xff;
    return Color;
}

// 0x0020019b
void UStateObject::DebugDraw(FLineBatcher& Batcher)
{
    if (Goals)
        Goals->DebugDraw(Batcher);
}

// 0x002175fc
void UStateObject::OnSetup()
{
    Goals = Bot->MainGoals;
}

// 0x00222942
UBOOL UStateScriptWrapper::OnActivate()
{
    Bot->SetEnemy(nullptr);
    Bot->SetFocus(Bot->Pawn);
    if (Bot->Pawn && Bot->Pawn->bDebugAI)
        GLog->Logf(TEXT("Script state change: GotoState %s"), *WrappedState);
    if (Bot->GotoState(WrappedState) == GOTOSTATE_Success)
        Bot->GotoLabel(NAME_Begin);
    return 1;
}

// 0x002228c0
UBOOL UStateScriptWrapper::OnShutdown()
{
    static FName NAME_BotAI(TEXT("BotAI"), FNAME_Intrinsic);
    Goals->Clear();
    Bot->GotoState(NAME_BotAI);
    Bot->ScriptedFocus = nullptr;
    if (Bot->Pawn && Bot->Pawn->bDebugAI)
        GLog->Logf(TEXT("Script state change: GotoState BotAI"));
    return 1;
}

// 0x002228b3
void UStateScriptWrapper::OnSetup()
{
    Goals = Bot->ScriptedGoals;
}

// 0x00206cde
UBOOL ACTBot::CanPathTo(AActor* Other)
{
    ANavigationPoint* Start = Pawn->GetAnchor();
    ANavigationPoint* End = Other->GetAnchor();
    if (!Start || !End)
        return 0;
    return Level->Reachable(Start, End, Pawn, 0);
}

void ACTBot::ReceiveStimulus(UStimulus* Stimulus)
{
    if (bDeleteMe || !Pawn || Pawn->eventIsDeadOrIncapacitated())
        return;
    TimeOfLastStimulus = Level->TimeSeconds;
    switch (Stimulus->Group())
    {
    // SG_WeaponFire, SG_WeaponHit, SG_Explosion, SG_GrenadeBounce, SG_Died, SG_Damaged
    case 0:
    case 1:
    case 4:
    case 5:
    case 6:
    case 10:
        TimeOfLastBattleStimulus = Level->TimeSeconds;
        break;
    }
    if (Stimulus->Group() == 6)
        ClearStimuliFromInstigator(Stimulus->Instigator);
    // SF_PassToSquad
    if ((Stimulus->Flags() & 2) && Pawn && Pawn->Squad)
        Pawn->Squad->ReceiveStimulus(Stimulus);
    // SF_ProcessImmediately
    if ((Stimulus->Flags() & 1) && ProcessStimulus(Stimulus))
        return;
    UnprocessedStimuli.AddItem(Stimulus);
    Stimulus->RefCount++;
}

void ACTBot::ClearStimuliFromInstigator(APawn* StimInstigator)
{
    for (INT i = 0; i < UnprocessedStimuli.Num(); i++)
    {
        UStimulus* Stimulus = UnprocessedStimuli[i];
        if (Stimulus->Instigator == StimInstigator && Stimulus->Group() != 6)
            Stimulus->StimType = 0;
    }
}

UBOOL ACTBot::ProcessStimulus(UStimulus* Stimulus)
{
    if (!Stimulus)
        return 0;
    if (CurrentState && CurrentState->ProcessStimulus(Stimulus))
        return 1;
    const BYTE Response = GetStimulusResponse(Stimulus);
    switch (Response)
    {
    case 5:
        Pawn->bWantsToCrouch = 1;
        return 1;
    case 8:
    {
        // dodge to the left or right
        if (Pawn->Physics == 2)
            return 0;
        // the xbox crosses an uninitialised vector with up here, so the side it dodges to is garbage; the port uses
        // zero, which leaves both dodge points at the pawn
        const FVector Unset(0.f, 0.f, 0.f);
        const FVector Side = (Unset ^ FVector(0.f, 0.f, 1.f)) * Pawn->DodgeDistance;
        const UBOOL bLeft = CanMoveTo(Pawn->Location + Side, nullptr);
        const UBOOL bRight = CanMoveTo(Pawn->Location - Side, nullptr);
        if (!bLeft && !bRight)
            return 0;
        MainGoals->Clear();
        ReserveNode(nullptr);
        FName Anim = NAME_DodgeRight;
        if (bLeft && (!bRight || appRand() * (1.f / 32767.f) > 0.5f))
            Anim = NAME_DodgeLeft;
        ReflexGoals->AddGoal(new(GetOuter()) UGOAL_PlayAnim(Anim, NAME_None, 0, 1e10f, 0, 3));
        FPhysicsData Falling = {};
        // PHYS_Falling; the xbox leaves the rest unset
        Falling.Physics = 2;
        MainGoals->AddGoal(new(GetOuter()) UGOAL_ChangePhysics(1, Falling));
        return 1;
    }
    case 9:
    case 12:
    {
        if (!CanDodge() || ReflexGoals->Head || !Stimulus->Subject)
            return 0;
        AActor* Subject = Stimulus->Subject;
        if (Subject->bDeleteMe || Subject->Velocity.X * Subject->Velocity.X + Subject->Velocity.Y * Subject->Velocity.Y >= 65536.f)
            return 0;
        // ST 16 reacts from further away
        const FLOAT Range = Stimulus->StimType == 16 ? 640.f : 512.f;
        const FLOAT DX = Pawn->Location.X - Stimulus->Location.X;
        const FLOAT DY = Pawn->Location.Y - Stimulus->Location.Y;
        if (DY * DY + DX * DX < Range * Range)
            return DoGrenadeReaction(Stimulus, ReflexGoals);
        if (Response == 9)
            return 0;
        return DoShieldReaction(Stimulus, ReflexGoals);
    }
    case 11:
    {
        // bumped
        APawn* Instigator = Stimulus->Instigator;
        if (!Instigator || !Instigator->Controller)
            return 1;
        const FLOAT SinceLast = Level->TimeSeconds - LastBumpTime;
        if (SinceLast >= 3.f)
        {
            BumpCount = 0;
        }
        else if (Instigator->Controller->bIsPlayer && SinceLast > 0.5f)
        {
            BumpCount++;
            if (BumpCount % 4 == 0)
                Pawn->PlayOwnedCue(100, 10.f);
        }
        LastBumpTime = Level->TimeSeconds;
        // bumped from behind does nothing
        if ((Pawn->Velocity | (Instigator->Location - Pawn->Location)) < 0.f)
            return 1;
        if (!Instigator->Controller->bIsPlayer || !CanDodgeNow || ReflexGoals->Head)
            return 0;
        return DoBumpResponse(Stimulus, ReflexGoals);
    }
    case 14:
    {
        // melee
        APawn* Instigator = Stimulus->Instigator;
        if (!Instigator || Instigator->eventIsDeadOrIncapacitated() || !Instigator->bPerceivedAsThreat)
            return 1;
        if (!CanDodgeNow || ReflexGoals->Head || Instigator->bNeverMeleeMe)
            return 1;
        if (!Instigator->IsA(ACTPawn::StaticClass()))
        {
            DoMeleeAttack(Instigator, ReflexGoals);
            return 1;
        }
        ReflexGoals->AddGoal(new(GetOuter()) UGOAL_FinishingMove(static_cast<ACTPawn*>(Instigator)));
        return 1;
    }
    case 16:
        if (!CanDodgeNow || ReflexGoals->Head)
            return 0;
        return DoShieldReaction(Stimulus, ReflexGoals);
    default:
        // a weapon stimulus
        if (Stimulus->Group() != 8)
            return 0;
        ShotCounter = 0;
        if (CanReloadNow)
        {
            DoReload(ReflexGoals);
            return 1;
        }
        StopShooting();
        ShouldReloadSoon = 1;
        return 1;
    }
}

BYTE ACTBot::GetStimulusResponse(UStimulus* Stimulus)
{
    if (Stimulus->IsHostile(Pawn))
        return HostileStimuliResponses[Stimulus->Group()];
    return BenignStimuliResponses[Stimulus->Group()];
}

UBOOL ACTBot::CanDodge()
{
    return Pawn && Pawn->bCanDodge && CanDodgeNow && Level->TimeSeconds > NextDodgeTime;
}

void ACTBot::StopShooting()
{
    bWantsToFire = 0;
    bFire = 0;
    if (Pawn && Pawn->Weapon)
    {
        ShotCounter = 0;
        Pawn->Weapon->eventServerStopFire();
    }
}

void ACTBot::Stop()
{
    MoveTarget = nullptr;
    if (!Pawn)
        return;
    Pawn->Acceleration = FVector(0.f, 0.f, 0.f);
    // PHYS_Flying
    if (Pawn->Physics == 4)
        Pawn->Velocity = FVector(0.f, 0.f, 0.f);
}

void ACTBot::SnapRotationTo(const FVector& Dir)
{
    if (!Pawn)
        return;
    Pawn->Rotation = Dir.Rotation();
    Pawn->Acceleration = FVector(0.f, 0.f, 0.f);
    Pawn->Velocity = FVector(0.f, 0.f, 0.f);
}

UBOOL ACTBot::IsClearTo(const FVector& Dest, UBOOL bActors, UBOOL bLevel, const FVector& Extent, AActor* Ignore)
{
    DWORD TraceFlags = bActors ? 0x302c6 : 0x240;
    if (bLevel)
        TraceFlags |= 1;
    FCheckResult Hit(1.f);
    XLevel->SingleLineCheck(Hit, Pawn, Dest, Pawn->Location, TraceFlags, Extent);
    return !Hit.Actor || Hit.Actor == Ignore;
}

UBOOL ACTBot::CanMoveTo(const FVector& Dest, AActor* Ignore)
{
    if (!IsClearTo(Dest, 1, 1, FVector(0.f, 0.f, 0.f), Ignore))
        return 0;
    // PHYS_Flying needs no floor
    if (Pawn->Physics == 4)
        return 1;
    const FVector Below(Dest.X, Dest.Y, Dest.Z - Pawn->CollisionHeight * 1.5f);
    FCheckResult Hit(1.f);
    XLevel->SingleLineCheck(Hit, Pawn, Below, Dest, 0x286, FVector(0.f, 0.f, 0.f));
    return Hit.Actor && static_cast<double>(Hit.Normal.Z) > 0.7;
}

UBOOL ACTBot::FindLegalMoveDirectionAway(const FVector& From, FVector& OutDir, FLOAT Distance)
{
    if (!Pawn)
        return 0;
    const FVector Away2D(Pawn->Location.X - From.X, Pawn->Location.Y - From.Y, 0.f);
    const FVector Away = Away2D.SafeNormal();
    const FLOAT Dist2D = Away2D.Size();
    OutDir = Away;
    if (CanMoveTo(Pawn->Location + Away * Distance, nullptr))
        return 1;

    // along a path link from the pawn's anchor that heads away
    if (ANavigationPoint* Anchor = Pawn->GetAnchor())
    {
        UReachSpec* Spec = Anchor->GetLinkTowards(Pawn->Location + Away * 1000.f, Pawn, Dist2D <= 128.f ? -1.f : 0.f);
        if (Spec && !Spec->End->bBlocked && Spec->CanPawnTravelLink(Pawn))
        {
            OutDir = (Spec->End->Location - Pawn->Location).SafeNormal();
            const FVector Dest = Pawn->Location + OutDir * Distance;
            const FLOAT DX = Pawn->Location.X - Dest.X;
            const FLOAT DY = Pawn->Location.Y - Dest.Y;
            if (Dist2D * Dist2D < DY * DY + DX * DX && CanMoveTo(Dest, nullptr))
                return 1;
        }
    }

    // 45 and 90 degrees either way, starting at a random one
    static const INT Turns[4] = { 8192, -8192, 16384, -16384 };
    const INT Start = appRand() % 4;
    for (INT i = 0; i < 4; i++)
    {
        OutDir = Away.RotateAngleAxis(Turns[(i + Start) % 4], FVector(0.f, 0.f, 1.f));
        const FVector Dest = OutDir * Distance + Pawn->Location;
        const FLOAT DX = Pawn->Location.X - Dest.X;
        const FLOAT DY = Pawn->Location.Y - Dest.Y;
        if (Dist2D * Dist2D < DY * DY + DX * DX && CanMoveTo(Dest, nullptr))
            return 1;
    }
    return 0;
}

void ACTBot::DoMeleeAttack(APawn* Target, UGoalQueue* Queue)
{
    if (!Queue)
        Queue = CurrentState->Goals;
    Stop();
    Queue->AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Focus, 0, 1, 0, 0));
    Queue->AddGoal(new(GetOuter()) UGOAL_TurnTo(Target, 1));
    Queue->AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_MeleeAttack, NAME_None, 0, 1e10f, 0, 3));
    Queue->AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Focus, 1, 1, 0, 0));
}

UBOOL ACTBot::DoShieldReaction(UStimulus* Stimulus, UGoalQueue* Queue)
{
    if (!Queue)
        Queue = ReflexGoals;
    static FName NAME_shield(TEXT("shield"), FNAME_Intrinsic);
    const FVector Away = FVector(Pawn->Location.X - Stimulus->Location.X, Pawn->Location.Y - Stimulus->Location.Y, 0.f).SafeNormal();
    SnapRotationTo(Away);
    SetFocus(Pawn);
    if (Pawn->bIsCrouched)
        Queue->AddGoal(new(GetOuter()) UGOAL_Sleep(2.f));
    else
        Queue->AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_shield, NAME_None, 0, 1e10f, 1, 3));
    return 1;
}

UBOOL ACTBot::DoBumpResponse(UStimulus* Stimulus, UGoalQueue* Queue)
{
    if (!Queue)
        Queue = CurrentState->Goals;
    const FVector Away = FVector(Pawn->Location.X - Stimulus->Location.X, Pawn->Location.Y - Stimulus->Location.Y, 0.f).SafeNormal() * 96.f;
    FVector Side(0.f, 0.f, 0.f);
    APawn* Instigator = Stimulus->Instigator;
    if (Instigator && Instigator->Velocity.SizeSquared() > 1.f)
    {
        // across the way the bumper moves, on the side away from it
        Side = FVector(0.f, 0.f, 1.f) ^ (Instigator->Velocity.SafeNormal() * 96.f);
        if ((Side | Away) < 0.f)
            Side = FVector(0.f, 0.f, 0.f) - Side;
    }
    const FVector Dest = Pawn->Location + Away + Side;
    if (CanMoveTo(Dest, nullptr))
    {
        Queue->AddGoal(new(GetOuter()) UGOAL_GotoPointBlind(Dest, 10.f, 1));
        return 1;
    }
    if (CanMoveTo(Pawn->Location + Away, nullptr))
    {
        Queue->AddGoal(new(GetOuter()) UGOAL_GotoPointBlind(Pawn->Location + Away, 10.f, 1));
        return 1;
    }
    return 0;
}

UBOOL ACTBot::DoGrenadeReaction(UStimulus* Stimulus, UGoalQueue* Queue)
{
    if (!Queue)
        Queue = ReflexGoals;
    SetPawnIdle(2);
    StopShooting();
    // a grenade at its feet that it faces is picked up and thrown back
    AActor* Subject = Stimulus->Subject;
    if (Stimulus->Group() == 5 && Subject && !Subject->bDeleteMe && Subject->IsA(AProjectile::StaticClass()))
    {
        const FVector Delta = Subject->Location - Pawn->Location;
        const FLOAT Reach = Pawn->CollisionRadius * 3.f;
        if (Delta.Z > Pawn->CollisionHeight * -1.2f && Delta.Z < Pawn->CollisionHeight * -0.5f
            && Delta.X * Delta.X + Delta.Y * Delta.Y < Reach * Reach)
        {
            const FVector Dir = FVector(Delta.X, Delta.Y, 0.f).SafeNormal();
            if ((Pawn->Rotation.Vector() | Dir) > 0.75f)
            {
                static FName NAME_GrenadeReturn(TEXT("GrenadeReturn"), FNAME_Intrinsic);
                XLevel->DestroyActor(Subject, 0);
                Queue->AddGoal(new(GetOuter()) UGOAL_ThrowGrenade(Subject->GetClass(), NAME_GrenadeReturn));
                NextDodgeTime = Level->TimeSeconds + MinDodgeTime;
                return 1;
            }
        }
    }

    // dive away as far as the dive animation moves
    const FLOAT DiveLength = Pawn->GetAnimRootTranslation(NAME_GrenadeReaction).Size();
    FVector Dir;
    if (!FindLegalMoveDirectionAway(Stimulus->Location, Dir, DiveLength))
        return DoShieldReaction(Stimulus, Queue);
    if (Stimulus->IsHostile(Pawn) && Stimulus->Group() == 5)
        Pawn->PlayOwnedCue(0x15, 6.f);
    SnapRotationTo(Dir);
    Queue->AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_GrenadeReaction, NAME_None, 0, 1e10f, 1, 3));
    // PHYS_Falling
    Queue->AddGoal(new(GetOuter()) UGOAL_ChangePhysics(static_cast<BYTE>(2)));
    Queue->AddGoal(new(GetOuter()) UGOAL_WaitForLanding);
    NextDodgeTime = Level->TimeSeconds + MinDodgeTime;
    return 1;
}

void ACTBot::DoReload(UGoalQueue* Queue)
{
    static FName NAME_WallStandReload(TEXT("WallStandReload"), FNAME_Intrinsic);
    if (!Queue)
        Queue = CurrentState ? CurrentState->Goals : ReflexGoals;
    ShouldReloadSoon = 0;
    if (Pawn->Mesh->GetAnimNamed(NAME_Reload, 1))
    {
        // idle state 9 stands at a wall
        if (Pawn->CurrentIdleState == 9)
        {
            Queue->AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_WallStandReload, NAME_None, 0, 1e10f, 0, 3));
        }
        else if (Pawn->Velocity.X == 0.f && Pawn->Velocity.Y == 0.f && Pawn->Velocity.Z == 0.f && !Pawn->bIsCrouched)
        {
            Queue->AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_Reload, NAME_None, 0, 1e10f, 0, 3));
        }
        else
        {
            // on the upper body while moving or crouched
            FPlayAnim Anim;
            Anim.Sequence = NAME_Reload;
            Anim.Bone = FName(TEXT("spine1"), FNAME_Add);
            Anim.Channel = 3;
            // the xbox leaves these unset
            Anim.bNoEvents = 0;
            Anim.BlendRate = 0.f;
            Pawn->PlayAnim(Anim);
        }
        if (Pawn->Squad)
            Pawn->Squad->AddVoiceLineWithTimeout(Pawn, 0x1b, nullptr, 0.5f, 30.f);
        else
            Pawn->PlayOwnedCue(0x1b, 30.f);
    }
    StopShooting();
    Pawn->Weapon->eventForceReload();
}

void ACTBot::ForceState(UClass* StateClass, UBOOL bCreateIfNotFound, FLOAT TimeLength)
{
    StateWasForced = 1;
    NextDecisionTime = TimeLength;
    UStateObject* Found = nullptr;
    for (INT i = 0; i < States.Num(); i++)
    {
        if (States[i]->GetClass() == StateClass)
        {
            Found = States[i];
            break;
        }
    }
    if (Found)
        NextState = Found;
    else if (bCreateIfNotFound)
        NextState = AddStateObject(StateClass);
    if (!CurrentState)
    {
        CurrentState = NextState;
        // SP_Activate
        Phase = 1;
    }
    else
    {
        // SP_Shutdown
        Phase = 3;
    }
}

// 0x0020f8b9
void ACTBot::execForceState(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UClass, StateToForce);
    P_GET_UBOOL(bCreateIfNotFound);
    P_GET_FLOAT_OPTX(TimeLength, 1e10f);
    P_FINISH;
    if (!bDeleteMe)
        ForceState(StateToForce, bCreateIfNotFound, TimeLength);
}

// 0x002076a6
void ACTBot::execUnForceState(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (!bDeleteMe)
    {
        StateWasForced = 0;
        NextDecisionTime = 0.f;
    }
}

void ACTBot::SetTetherTarget(AActor* Target)
{
    if (Target != TetherTarget)
    {
        TetherTarget = Target;
        TetherPawn = Cast<APawn>(Target);
    }
    ResetTether();
}

void ACTBot::ResetTether()
{
    if (UStateTether* State = Cast<UStateTether>(CurrentState))
        State->Replan();
}

FLOAT ACTBot::PreventTetherDistSqr(AActor* Other) const
{
    ANavigationPoint* OtherAnchor = Other->GetAnchor();
    ANavigationPoint* TetherAnchor = OtherAnchor ? PreventTether->GetAnchor() : nullptr;
    const FLOAT DistSq = (Other->Location - PreventTether->Location).SizeSquared();
    if (!TetherAnchor)
        return DistSq;
    const FLOAT Separation = TetherAnchor->DistanceToNextObjective - OtherAnchor->DistanceToNextObjective;
    return Max(DistSq, Separation * Separation * 0.5f);
}

UBOOL ACTBot::OutsidePreventTether(AActor* Other, FLOAT Range) const
{
    return PreventTether && PreventTetherDistSqr(Other) > Range * Range;
}

ANavigationPoint* ACTBot::FindSquadCoverOrCombat(const FVector& Focus, const FVector& Location, const TArray<ANavigationPoint*>& BadNodes,
    FLOAT Radius, UBOOL bDistFromPawn, UBOOL bCheckCoverFit, UBOOL bFarSide, UBOOL bPreferTether, UBOOL bSameZone)
{
    ANavigationPoint* Start = Pawn->GetAnchor();
    if (!Start)
        return nullptr;
    const UBOOL bHasStacker = Pawn->Squad && Pawn->Squad->GetMemberWithCombatRole(3);
    const FLOAT RadiusSq = Radius * Radius;
    const FLOAT PawnToFocusSq = (Pawn->Location - Focus).SizeSquared();
    FLOAT BestScore = 1e10f;
    ANavigationPoint* Best = nullptr;
    for (ANavigationPoint* Nav = Level->NavigationPointList; Nav; Nav = Nav->nextNavigationPoint)
    {
        if ((!Nav->bCombatNode && !Nav->bCoverPoint) || !Nav->IsNodeFree())
            continue;
        if (bSameZone && Nav->Region.Zone != Pawn->Region.Zone)
            continue;
        const FLOAT LocationDistSq = (Location - Nav->Location).SizeSquared();
        INT BadIndex;
        if (LocationDistSq > RadiusSq || BadNodes.FindItem(Nav, BadIndex))
            continue;
        if (!Level->Reachable(Start, Nav, Pawn, 0))
            continue;
        if (AActor* Keep = TetherTarget ? TetherTarget : Enemy)
        {
            ANavigationPoint* KeepAnchor = Keep->GetAnchor();
            if (KeepAnchor && !Level->Reachable(KeepAnchor, Nav, 2))
                continue;
        }
        if (Nav->bCoverPoint)
        {
            ACoverPoint* Cover = static_cast<ACoverPoint*>(Nav);
            if (bCheckCoverFit && Cover->CoverHeight > Pawn->GunHeight && Pawn->StepDistance > Cover->StrafeDistLeft
                && Pawn->StepDistance > Cover->StrafeDistRight)
                continue;
            if (!Nav->IsValidForTarget(Focus))
                continue;
        }
        const FVector FromFocus = Nav->Location - Focus;
        const FLOAT FocusDistSq = FromFocus.SizeSquared();
        const FLOAT PawnDistSq = (Pawn->Location - Nav->Location).SizeSquared();
        if (((Pawn->Location - Focus) | FromFocus) <= 0.f)
            continue;
        FLOAT TetherDistSq = PawnDistSq;
        if (PreventTether)
        {
            TetherDistSq = PreventTetherDistSqr(Nav);
            if (PreventRange * PreventRange < TetherDistSq
                && (!bPreventTetherOneWay || TetherDistSq > (PreventTether->Location - Pawn->Location).SizeSquared()))
                continue;
        }
        FLOAT Score = TetherDistSq;
        if (!bPreferTether)
            Score = bDistFromPawn ? PawnDistSq : LocationDistSq;
        if (bFarSide && PawnToFocusSq < FocusDistSq && PawnDistSq > 40000.f)
            Score *= 4.f;
        if (Nav->bCombatNode)
        {
            FLOAT Scale = 4.f;
            // a node a teammate holds alone is cheap to share
            if (Nav->referenceCount == 1 && Nav->MostRecentOccupant && Nav->MostRecentOccupant->GetTeamIndex() == Pawn->GetTeamIndex())
                Scale = 0.9f;
            Score = Score * Scale + 360000.f;
            if (bHasStacker)
                Score *= 4.f;
        }
        if (Score < BestScore)
        {
            BestScore = Score;
            Best = Nav;
        }
    }
    return Best;
}

ANavigationPoint* ACTBot::FindBestCoverpoint(const FVector& Focus, const FVector& Location, FLOAT Radius, UBOOL bDistFromPawn, UBOOL bCheckCoverFit,
    UBOOL bFarSide, UBOOL bPreferTether, UBOOL bSameZone)
{
    ANavigationPoint* Start = Pawn->GetAnchor();
    if (!Start)
        return nullptr;
    const FLOAT RadiusSq = Radius * Radius;
    const FLOAT PawnToFocusSq = (Pawn->Location - Focus).SizeSquared();
    FLOAT BestScore = 1e20f;
    ANavigationPoint* Best = nullptr;
    for (ANavigationPoint* Nav = Level->NavigationPointList; Nav; Nav = Nav->nextNavigationPoint)
    {
        if (!Nav->IsNodeFree() || (bSameZone && Nav->Region.Zone != Pawn->Region.Zone) || !Nav->bCoverPoint)
            continue;
        if (!Level->Reachable(Start, Nav, Pawn, 0))
            continue;
        AActor* Keep = TetherTarget ? TetherTarget : Enemy;
        ANavigationPoint* KeepAnchor = Keep ? Keep->GetAnchor() : nullptr;
        if (KeepAnchor && !Level->Reachable(KeepAnchor, Nav, 2))
            continue;
        ACoverPoint* Cover = static_cast<ACoverPoint*>(Nav);
        if (bCheckCoverFit && Cover->CoverHeight > Pawn->GunHeight && Pawn->StepDistance > Cover->StrafeDistLeft
            && Pawn->StepDistance > Cover->StrafeDistRight)
            continue;
        const FLOAT LocationDistSq = (Location - Nav->Location).SizeSquared();
        if (!(LocationDistSq < RadiusSq) || !Nav->IsValidForTarget(Focus))
            continue;
        const FVector FromFocus = Nav->Location - Focus;
        const FLOAT PawnDistSq = (Pawn->Location - Nav->Location).SizeSquared();
        if (!(((Pawn->Location - Focus) | FromFocus) > 0.f))
            continue;
        FLOAT TetherDistSq = PawnDistSq;
        if (PreventTether)
        {
            TetherDistSq = PreventTetherDistSqr(Nav);
            if (PreventRange * PreventRange < TetherDistSq
                && (!bPreventTetherOneWay || TetherDistSq > (PreventTether->Location - Pawn->Location).SizeSquared()))
                continue;
        }
        FLOAT Score = TetherDistSq;
        if (!bPreferTether)
            Score = bDistFromPawn ? PawnDistSq : LocationDistSq;
        if (bFarSide && PawnToFocusSq < FromFocus.SizeSquared() && PawnDistSq > 40000.f)
            Score *= 4.f;
        if (Score < BestScore)
        {
            BestScore = Score;
            Best = Nav;
        }
    }
    return Best;
}

FLOAT ACTBot::GetStimulusPriority(UStimulus* Stimulus)
{
    if (!GetStimulusResponse(Stimulus))
        return 0.f;
    return StimulusPriority(Stimulus, Stimulus->IsHostile(Pawn));
}

void ACTBot::SetMarkerStatePriority(FLOAT Priority, UBOOL bCreate)
{
    if (UStateMarker* State = static_cast<UStateMarker*>(GetStateObject(UStateMarker::StaticClass(), bCreate)))
        State->PriorityNoGoals = Priority;
}

void ACTBot::ReserveNode(ANavigationPoint* Node)
{
    if (ReservedNode == Node)
        return;
    if (Pawn && Pawn->CurrentIdleState == 9)
        SetPawnIdle(2);
    if (ReservedNode)
    {
        ReservedNode->ReleaseNode(Pawn);
        ReservedNode = nullptr;
    }
    if (Node)
    {
        ReservedNode = Node;
        Node->ReserveNode(Pawn);
    }
}

void ACTBot::SetPawnIdle(BYTE IdleState)
{
    if (Pawn && Pawn->CurrentIdleState != IdleState)
    {
        Pawn->CurrentIdleState = IdleState;
        Pawn->eventChangeAnimation();
    }
}

FLOAT ACTBot::MaxAimError()
{
    return (1.f - Pawn->Accuracy) * 30.f * 0.017453292f;
}

// 0x001ff62a
void ACTBot::execMaxAimError(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<FLOAT*>(Result) = MaxAimError();
}

// 0x00207632
void ACTBot::execAssignToSquad(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(ACTBot, Bot);
    P_FINISH;
    if (!bDeleteMe)
        ASquad::AssignToSquad(Bot->Pawn);
}

void ACTBot::EnableState(UClass* StateClass, UBOOL bEnable, UBOOL bCreate)
{
    if (UStateObject* State = GetStateObject(StateClass, bCreate))
        State->Enabled = bEnable;
}

// 0x001ff65d
void ACTBot::execEnableState(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UClass, StateToDisable);
    P_GET_UBOOL(bEnable);
    P_GET_UBOOL_OPTX(CreateIfNotFound, 0);
    P_FINISH;
    EnableState(StateToDisable, bEnable, CreateIfNotFound);
}

void ACTBot::PauseShooting(UBOOL bPause)
{
    // only a change: pause while firing, resume while not
    if ((bPause != 0) != (bFire != 0))
        return;
    if (ATurret* Turret = Cast<ATurret>(Machine))
    {
        bFire = !bPause;
        Turret->bIsAuto = !bPause;
        return;
    }
    if (Pawn && Pawn->Weapon)
    {
        if (bPause)
        {
            bFire = 0;
            Pawn->Weapon->eventServerStopFire();
        }
        else
        {
            bFire = 1;
            WeaponServerFire(Pawn->Weapon);
        }
    }
}

// 0x0020a653. the ally and damage type are unused.
void ACTBot::execFriendlyFireCallback(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, Ally);
    P_GET_OBJECT(UClass, DamageType);
    P_GET_INT(ShotCount);
    P_FINISH;
    if (!bDeleteMe && bWantsToFire && !bIgnoreFF)
        PauseShooting(1);
}

// 0x001ff6e9
void ACTBot::execSuggestEnemy(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, NewEnemy);
    P_FINISH;
    SuggestEnemy(NewEnemy);
}

UBOOL ACTBot::SetEnemy(AActor* NewEnemy)
{
    if (NewEnemy == Enemy)
        return 0;
    NextGunSafetyCheck = 0.f;
    AController::SetEnemy(NewEnemy);
    Target = Enemy;
    SetFocus(Enemy ? Enemy : Pawn);
    return 1;
}

// 0x0020d07c. waits to land, then aims at the actor, draws, shoots and holsters.
void ACTBot::execAddScriptedShootGoal(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, SomeActor);
    P_GET_FLOAT(Duration);
    P_GET_INT_OPTX(NumShots, -1);
    P_FINISH;
    if (bDeleteMe)
        return;
    ScriptedGoals->AddGoal(new(GetOuter()) UGOAL_WaitForLanding);
    if (!SomeActor)
        return;
    SetEnemy(SomeActor);
    ScriptedGoals->AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(SomeActor, 1, 1, 0, 0));
    ScriptedGoals->AddGoal(new(GetOuter()) UGOAL_TurnTo(SomeActor, 0));
    ScriptedGoals->AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_Load, NAME_None, 0, 1e10f, 0, 3));
    ScriptedGoals->AddGoal(new(GetOuter()) UGOAL_Shoot(Duration, NumShots));
    ScriptedGoals->AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_Holster, NAME_None, 0, 1e10f, 0, 3));
    // back to the pawn's own aim and turn settings
    ScriptedGoals->AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(SomeActor, Pawn->bEnableAim, Pawn->bEnableTurn, 0, 0));
}

// 0x00207f92. the pawn is unused; the bot drops gesture suite 3 and its gestures.
void ACTBot::execBeginPawnRevive(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, P);
    P_FINISH;
    if (GestureSuite == 3)
        GestureSuite = 0;
    if (GestureGoals)
        GestureGoals->Clear();
}

// 0x00208276. aims at the target, through the point a ballistic projectile needs, with an error that grows as
// accuracy falls. the weapon's own rotation is kept when the target is more than 30 degrees off it.
void ACTBot::execAdjustAim(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AAmmunition, FiredAmmunition);
    P_GET_STRUCT(FVector, ProjStart);
    P_GET_FLOAT(AimError);
    P_GET_INT_REF(ShouldFire);
    P_FINISH;
    if (!Target)
        Target = ScriptedFocus;
    const FRotator WeaponRotation = PawnWeaponRotation(Pawn);
    FRotator& Out = *static_cast<FRotator*>(Result);
    if (!Target)
    {
        Out = WeaponRotation;
        return;
    }
    AActor* Projectile = FiredAmmunition->ProjectileClass ? static_cast<AActor*>(FiredAmmunition->ProjectileClass->GetDefaultObject()) : nullptr;
    const FLOAT Accuracy = Pawn->Accuracy;
    FVector AimSpot = Target->Location;
    FLOAT ZOffset = 0.f;
    if (Target->IsA(APawn::StaticClass()))
    {
        APawn* P = static_cast<APawn*>(Target);
        // a pawn that just dodged is still aimed at where it was
        if (Level->TimeSeconds - P->LastDodgeTime < DodgeErrorTime)
            AimSpot = P->PreDodgeLocation;
        ZOffset = P->AutoAimOffset;
        if (!bSmartShot)
        {
            ZOffset += appRand() * (P->EyeHeight - P->AutoAimOffset) * (1.f / 32767.f);
        }
        else if (ACoverPoint* Cover = Cast<ACoverPoint>(P->Anchor))
        {
            // the head, when the pawn shelters behind low cover facing the bot
            if (P->CollisionHeight + P->AutoAimOffset < Cover->CoverHeight && Cover->CoverHeight < P->CollisionHeight * 2.f)
            {
                if (Cover->IsValidForTarget(Pawn->Location))
                    ZOffset = P->EyeHeight;
            }
        }
    }
    AimSpot.Z += ZOffset;
    const FVector AimDir = (AimSpot - ProjStart).SafeNormal();
    if ((WeaponRotation.Vector() | AimDir) < cos(0.5235987901687622))
    {
        if (ShouldFire)
            *ShouldFire = 0;
        Out = WeaponRotation;
        return;
    }
    FRotator Aim = AimDir.Rotation();
    if (Projectile && Projectile->Physics == 2)
    {
        // PHYS_Falling: the launch pitch that reaches the spot at the projectile's mean speed
        AProjectile* Proj = static_cast<AProjectile*>(Projectile);
        const FLOAT DX = ProjStart.X - AimSpot.X;
        const FLOAT DY = ProjStart.Y - AimSpot.Y;
        const FLOAT Dist2D = appSqrt(DY * DY + DX * DX);
        const FLOAT Speed = (Proj->MaxSpeed + Proj->Speed) * 0.5f;
        const FLOAT SpeedSq = Speed * Speed;
        const FLOAT GravityTerm = Pawn->CurrentPhysicsVolume->Gravity.Z * Dist2D * Dist2D;
        const FLOAT Ratio = 1.f / SpeedSq * GravityTerm;
        const FLOAT Disc = (Dist2D * Dist2D - Ratio * Ratio) + (AimSpot.Z - ProjStart.Z) * (1.f / SpeedSq) * GravityTerm * 2.f;
        FLOAT Pitch = 0.f;
        if (Disc > 0.f)
        {
            if (ShouldFire)
                *ShouldFire = 1;
            Pitch = atan2f((appSqrt(Disc) - Dist2D) / GravityTerm * SpeedSq, 1.f);
        }
        else if (ShouldFire)
        {
            *ShouldFire = 0;
        }
        Aim.Pitch = static_cast<INT>(Pitch * 10430.378f);
    }
    // up to half the error each way in yaw and a fifth of that in pitch
    const FLOAT Error = (1.f - Accuracy) * 60.f * static_cast<FLOAT>(182.04);
    Aim.Yaw += static_cast<INT>((appRand() * (1.f / 32767.f) - 0.5f) * Error);
    Aim.Pitch += static_cast<INT>((appRand() * (1.f / 32767.f) - 0.5f) * Error * 0.2f);
    Out = Aim;
}

// 0x0020aa07. CT's name (controller slot 0x1f0). whether a shot from Start at Target misses every friendly pawn,
// leading each by its speed unless the ammunition is instant hit.
UBOOL ACTBot::SafeToShoot(AActor* Target, const FVector& Start)
{
    if (!Pawn || !Pawn->Weapon)
        return 0;
    AllyInWay = nullptr;
    ClosestAllyAngle = 1e10f;
    const FVector ToTargetTop(Start.X - Target->Location.X, Start.Y - Target->Location.Y, Start.Z - (Target->Location.Z + Target->CollisionHeight));
    const FLOAT TargetDistSq = ToTargetTop.SizeSquared();
    const FLOAT AimError = MaxAimError();
    for (AController* C = Level->ControllerList; C; C = C->nextController)
    {
        if (C == this || !C->Pawn || Pawn->GetRelationTowards(C->Pawn) != 2)
            continue;
        APawn* Ally = C->Pawn;
        if (Ally->AppearsDead())
            continue;
        FVector ToAlly = Ally->Location - Start;
        // the height outside the ally's cylinder
        ToAlly.Z = ToAlly.Z < 0.f ? Min(ToAlly.Z + Ally->CollisionHeight, 0.f) : Max(ToAlly.Z - Ally->CollisionHeight, 0.f);
        const FLOAT ScaledRadius = Ally->CollisionRadius * 1.25f;
        if (Abs(ToAlly.Z) < 1.f && ToAlly.SizeSquared() < ScaledRadius * ScaledRadius)
        {
            AllyInWay = Ally;
            return 0;
        }
        FLOAT LeadTime = 0.f;
        AWeapon* Weapon = Pawn->Weapon;
        if (Weapon->AmmoType && !Weapon->AmmoType->bInstantHit)
            LeadTime = ToAlly.Size() / static_cast<AProjectile*>(Weapon->AmmoType->ProjectileClass->GetDefaultObject())->Speed;
        ToAlly = ToAlly + Ally->Velocity * LeadTime;
        const FLOAT LeadDistance = Ally->Velocity.Size() * LeadTime;
        const FLOAT AllyDistSq = ToAlly.SizeSquared();
        if (!(TargetDistSq > AllyDistSq))
            continue;
        const FLOAT AllyDist = ToAlly.Size();
        const FVector AllyDir = ToAlly.SafeNormal();
        const FVector ToTarget = Target->Location - Start;
        const FLOAT TargetDist = ToTarget.Size();
        const FVector TargetDir = ToTarget.SafeNormal();
        // faithful: the xbox divides the already normalized Z by the distance once more
        const FLOAT PitchDifference = Abs(asinf(TargetDir.Z / TargetDist) + asinf(AllyDir.Z));
        if (!(AimError > PitchDifference))
            continue;
        FLOAT AllyRadius = Ally->CollisionRadius * 1.25f + LeadDistance;
        if (C->Machine && AllyRadius < C->Machine->CollisionRadius)
            AllyRadius = C->Machine->CollisionRadius;
        const FLOAT Angle = acosf(TargetDir | AllyDir);
        if (AimError > Angle - atan2f(AllyRadius, AllyDist))
        {
            bLastSafeToShoot = 0;
            ClosestAllyAngle = Angle;
            AllyInWay = Ally;
            AllyInWayRadius = AllyRadius;
            return 0;
        }
        if (ClosestAllyAngle > Angle)
            ClosestAllyAngle = Angle;
    }
    bLastSafeToShoot = 1;
    return 1;
}

UBOOL ACTBot::InsidePreventTether(AActor* Other) const
{
    if (!PreventTether)
        return 1;
    const FLOAT DistSq = PreventTetherDistSqr(Other);
    if (bPreventTetherOneWay && DistSq < (PreventTether->Location - Pawn->Location).SizeSquared())
        return 1;
    return DistSq < PreventRange * PreventRange;
}

ABactaDispenser* ACTBot::FindClosestBactaDispenser(const FVector& Location, FLOAT Range)
{
    ANavigationPoint* Start = Pawn->GetAnchor();
    if (!Start)
        return nullptr;
    ABactaDispenser* Best = nullptr;
    FLOAT BestDistSq = Range * Range;
    for (ABactaDispenser* Item = static_cast<ABactaDispenser*>(Level->BactaDispenserList); Item; Item = Item->NextDispenser)
    {
        if (!Item->bIsUsable || !Item->NavPts.Num() || Item->User)
            continue;
        ANavigationPoint* Spot = Item->NavPts[0];
        if (!Level->Reachable(Start, Spot, Pawn, 0) || !Level->Reachable(Start, Spot, 2) || Spot->referenceCount)
            continue;
        if (Spot->SquadMarker && Spot->SquadMarker->eventCurrentMarkerAction() != 1)
            continue;
        if (OutsidePreventTether(Spot, Range))
            continue;
        const FLOAT DistSq = (Location - Spot->Location).SizeSquared();
        if (DistSq < BestDistSq)
        {
            Best = Item;
            BestDistSq = DistSq;
        }
    }
    return Best;
}

ANavigationPoint* ACTBot::FindBestIdleCover(const FVector& Focus, FLOAT Radius, UBOOL bDistFromPawn, UBOOL bCheckCoverFit)
{
    ANavigationPoint* Start = Pawn->GetAnchor();
    if (!Start)
        return nullptr;
    const FLOAT RadiusSq = Radius * Radius;
    FLOAT BestScore = 1e10f;
    ANavigationPoint* Best = nullptr;
    for (ANavigationPoint* Nav = Level->NavigationPointList; Nav; Nav = Nav->nextNavigationPoint)
    {
        if (!Nav->IsNodeFree() || !Nav->IsA(ACoverPoint::StaticClass()))
            continue;
        if (!Level->Reachable(Start, Nav, Pawn, 0) || !Level->Reachable(Start, Nav, 2))
            continue;
        // the radius is tested on the pawn, not the node
        if ((Focus - Pawn->Location).SizeSquared() > RadiusSq)
            continue;
        ACoverPoint* Cover = static_cast<ACoverPoint*>(Nav);
        if (bCheckCoverFit && Cover->CoverHeight > Pawn->GunHeight && Pawn->StepDistance > Cover->StrafeDistLeft
            && Pawn->StepDistance > Cover->StrafeDistRight)
            continue;
        if (!Cover->IsValidAlongPath())
            continue;
        FLOAT Score = 0.f;
        if (PreventTether)
        {
            Score = PreventTetherDistSqr(Nav);
            if (Score > PreventRange * PreventRange)
                continue;
        }
        if (bDistFromPawn || !PreventTether)
            Score += (Pawn->Location - Nav->Location).SizeSquared();
        if (BestScore > Score)
        {
            BestScore = Score;
            Best = Nav;
        }
    }
    return Best;
}

// 0x0020a204. distance from Location without a prevent tether, else nodes outside the tether are out; held nodes too.
static FLOAT IdleCombatPointCost(const ACTBot* Bot, const ANavigationPoint* Nav, const FVector& Location)
{
    FLOAT Cost = 0.f;
    if (!Bot->PreventTether)
        Cost = (Nav->Location - Location).SizeSquared();
    else if ((Nav->Location - Bot->PreventTether->Location).SizeSquared() > Bot->PreventRange * Bot->PreventRange)
        return 1e10f;
    return Nav->referenceCount ? 1e10f : Cost;
}

ANavigationPoint* ACTBot::FindClosestIdleCombatPoint(const FVector& Location, FLOAT Radius)
{
    ANavigationPoint* Start = Pawn->GetAnchor();
    if (!Start)
        return nullptr;
    FLOAT BestCost = 1e10f;
    ANavigationPoint* Best = nullptr;
    for (ANavigationPoint* Nav = Level->NavigationPointList; Nav; Nav = Nav->nextNavigationPoint)
    {
        if (!Nav->bCombatNode || !Level->Reachable(Start, Nav, Pawn, 0) || !Level->Reachable(Start, Nav, 2))
            continue;
        if (!((Location - Nav->Location).SizeSquared() < Radius * Radius))
            continue;
        const FLOAT Cost = IdleCombatPointCost(this, Nav, Location);
        if (BestCost > Cost)
        {
            BestCost = Cost;
            Best = Nav;
        }
    }
    return Best;
}

ANavigationPoint* ACTBot::FindClosestCombatPoint(const FVector& Focus, const FVector& Location, FLOAT Radius, UBOOL bCloser)
{
    ANavigationPoint* Start = Pawn->GetAnchor();
    if (!Start)
        return nullptr;
    FLOAT BestCost = 1e10f;
    ANavigationPoint* Best = nullptr;
    const FVector PawnFromFocus = Pawn->Location - Focus;
    const FLOAT PawnDistSq = PawnFromFocus.SizeSquared();
    for (ANavigationPoint* Nav = Level->NavigationPointList; Nav; Nav = Nav->nextNavigationPoint)
    {
        if (!Nav->bCombatNode || !Level->Reachable(Start, Nav, Pawn, 0) || !Level->Reachable(Start, Nav, 2))
            continue;
        if (!((Location - Nav->Location).SizeSquared() < Radius * Radius))
            continue;
        const FVector NavFromFocus = Nav->Location - Focus;
        const FLOAT NavDistSq = NavFromFocus.SizeSquared();
        if (bCloser && NavDistSq > PawnDistSq && NavDistSq > 200.f)
            continue;
        if (!((PawnFromFocus | NavFromFocus) > 0.f))
            continue;
        // 0x0020a1ac
        const FLOAT Cost = !Nav->referenceCount && InsidePreventTether(Nav) ? (Nav->Location - Location).SizeSquared() : 1e10f;
        if (Cost < BestCost)
        {
            BestCost = Cost;
            Best = Nav;
        }
    }
    return Best;
}

ANavigationPoint* ACTBot::FindRandomNavNode(const FVector& Location, UClass* Class, FLOAT Radius, UBOOL bCheckClear, UBOOL bReachable, UBOOL bSameZone)
{
    ANavigationPoint* Start = nullptr;
    if (bReachable)
    {
        Start = Pawn->GetAnchor();
        if (!Start)
            return nullptr;
    }
    TArray<ANavigationPoint*> Candidates;
    for (ANavigationPoint* Nav = Level->NavigationPointList; Nav; Nav = Nav->nextNavigationPoint)
    {
        if (!Nav->IsNodeFree() || Nav->bDontIdleHere)
            continue;
        if (bSameZone && Nav->Region.Zone != Pawn->Region.Zone)
            continue;
        if (Class && !Nav->IsA(Class))
            continue;
        if (!((Nav->Location - Location).SizeSquared() < Radius * Radius))
            continue;
        if (bReachable && !Level->Reachable(Start, Nav, Pawn, 0))
            continue;
        if (bCheckClear && !IsClearTo(Nav->Location, 1, 0, FVector(0.f, 0.f, 0.f), nullptr))
            continue;
        Candidates.AddItem(Nav);
    }
    return Candidates.Num() > 0 ? Candidates[appRand() % Candidates.Num()] : nullptr;
}

UBOOL ACTBot::CanStep(INT Dir, ACoverPoint* Cover)
{
    if (!Pawn || !Pawn->bCanSideStep)
        return 0;
    const FVector Forward = (Cover ? Cover->Rotation : Pawn->Rotation).Vector();
    const FVector Right = FVector(Forward.Y, -Forward.X, 0.f).SafeNormal();
    const FLOAT StepY = Pawn->GetAnimRootTranslation(FName(Dir == 3 ? NAME_StepLeft : NAME_StepRight)).Y;
    const FVector Dest = Pawn->Location + Right * -StepY;
    if (!Cover)
        return CanMoveTo(Dest, nullptr);
    const FLOAT Side = Dir == 3 ? Cover->StrafeDistLeft : Cover->StrafeDistRight;
    const FLOAT Reach = Dir == 3 ? -StepY : StepY;
    if (!(Side > Pawn->CollisionRadius + Reach))
        return 0;
    FCheckResult Hit(1.f);
    XLevel->SingleLineCheck(Hit, Pawn, Enemy->LOSTestLocation(), Dest, 0x286, FVector(0.f, 0.f, 0.f));
    return !Hit.Actor;
}

ANavigationPoint* ACTBot::FindNearestNavNode(const FVector& Location, UClass* Class, FLOAT Radius, UBOOL bCheckClear, UBOOL bReachable, UBOOL bSameZone)
{
    ANavigationPoint* Start = nullptr;
    if (bReachable)
    {
        Start = Pawn->GetAnchor();
        if (!Start)
            return nullptr;
    }
    ANavigationPoint* Best = nullptr;
    FLOAT BestDist = 1e10f;
    const FLOAT RadiusSq = Radius * Radius;
    for (ANavigationPoint* Nav = Level->NavigationPointList; Nav; Nav = Nav->nextNavigationPoint)
    {
        if (!Nav->bEnabled || !Nav->IsNodeFree())
            continue;
        if (bSameZone && Nav->Region.Zone != Pawn->Region.Zone)
            continue;
        if (Class && !Nav->IsA(Class))
            continue;
        const FLOAT DistSq = (Nav->Location - Location).SizeSquared();
        if (!(DistSq < RadiusSq) || !(DistSq < BestDist))
            continue;
        if (bReachable && !Level->Reachable(Start, Nav, Pawn, 0))
            continue;
        if (bCheckClear && !IsClearTo(Nav->Location, 1, 0, FVector(0.f, 0.f, 0.f), nullptr))
            continue;
        Best = Nav;
        BestDist = DistSq;
    }
    return Best;
}

UBOOL ACTBot::CanJumpTo(const FVector& Dest)
{
    APawn* P = Pawn;
    if (!P->bCanJump)
        return 0;
    FVector Dir(Dest.X - P->Location.X, Dest.Y - P->Location.Y, 0.f);
    const FLOAT LenSq = Dir.X * Dir.X + Dir.Y * Dir.Y;
    if (LenSq != 0.f)
        Dir = Dir * (1.f / appSqrt(LenSq));
    const FVector Side(-Dir.Y, Dir.X, 0.f);
    const FVector Root = P->GetAnimRootTranslation(FName(NAME_TakeOff));
    const FVector Start = P->Location + Side * Root.Y + Dir * Root.X + FVector(0.f, 0.f, Root.Z);
    const FVector Speed = P->CalcTrajectoryVelocity(Start, Dest, P->AirSpeed, 1);
    const FLOAT Time = appSqrt(Speed.Z / P->CurrentPhysicsVolume->Gravity.Z * -2.f);
    const FVector Apex = P->Location + Speed * Time;
    FCheckResult Hit(1.f);
    XLevel->SingleLineCheck(Hit, P, Apex, P->Location, 0x10086, FVector(0.f, 0.f, 0.f));
    if (Hit.Actor)
        return 0;
    XLevel->SingleLineCheck(Hit, P, Dest, Apex, 0x10086, FVector(0.f, 0.f, 0.f));
    return !Hit.Actor;
}

// 0x0020a624
void ACTBot::ResetMovement()
{
    EnableTurning(0, 1, 0);
    Crouch(0);
    Run(1);
    Pawn->bDecelerateOnArrival = 0;
}

// 0x0020db08
void ACTBot::StateChanged()
{
    InAttackState = 0;
    // faithful: the Xbox stores UStateObject's class itself, not the old state's class.
    LastStateClass = CurrentState ? UStateObject::StaticClass() : nullptr;
    LastStateLength = Level->TimeSeconds - StateActivationTime;
    StateActivationTime = Level->TimeSeconds;
    MainGoals->Clear();
    bLookDirectorEnabled = 0;
    SetGestureSuite(0);
    ResetMovement();
    Stop();
    bAutoSelectRunOrWalk = 0;
    StopShooting();
    if (Pawn)
        Pawn->bDisableFireAnims = 0;
    // faithful: no null test on the pawn here.
    if (Pawn->Squad)
        Pawn->Squad->AssignStanceIcon(Pawn);
}

// 0x0020f294
void ACTBot::DecideNextState()
{
    if (ReflexGoals->Head)
        return;
    StateWasForced = 0;
    BestUtility = -1.f;
    UStateObject* Best = nullptr;
    CacheStrongestStimulus();
    Situation->Update(this, Pawn->SightRadius);
    for (INT i = 0; i < States.Num(); i++)
    {
        // 0x0020751c is inlined here: a disabled state scores -1.
        UStateObject* State = States[i];
        const FLOAT Utility = State->Enabled ? State->EstimateUtility(this, Situation) : -1.f;
        if (Utility > BestUtility)
        {
            BestUtility = Utility;
            Best = State;
        }
    }
    if (Best == CurrentState)
        return;
    NextState = Best;
    if (Pawn && Pawn->bDebugAI)
        GLog->Logf(TEXT("StateChange: Next state for Pawn %s is '%s'"), Pawn->GetName(), Best->GetClass()->GetName());
    if (CurrentState)
        Phase = 3;
}

// 0x0020f3ba
void ACTBot::PostDiedOrIncapacitatedCleanup()
{
    if (CurrentState)
    {
        if (Pawn)
            CurrentState->OnShutdown();
        CurrentState = nullptr;
    }
    if (Pawn)
    {
        Pawn->CurrentLink = nullptr;
        SetFocus(Pawn);
        StopShooting();
        if (Pawn->Squad)
            Pawn->Squad->AssignMemberIcon(Pawn, 1, 0);
        Pawn->ActionString = Pawn->IsIncapacitated() ? TEXT("Incapacitated") : TEXT("Dead");
        // an empty sequence stops the animation on channel 3.
        FPlayAnim Anim;
        Anim.Channel = 3;
        Pawn->PlayAnim(Anim);
    }
    bLookDirectorEnabled = 0;
    ReserveNode(nullptr);
    ClearUnprocessedStimuli();
    if (StrongestStimulus && --StrongestStimulus->RefCount < 1)
        delete StrongestStimulus;
    StrongestStimulus = nullptr;
    WaitForEventGoal = nullptr;
    CurrentShootGoal = nullptr;
    SetGestureSuite(0);
    SetEnemy(nullptr);
    CanDodgeNow = 0;
    if (!Pawn || !Pawn->bIncapacitatedOnTurret)
        ReflexGoals->Clear();
    GestureGoals->Clear();
    MainGoals->Clear();
}

// 0x0020e4c9
void ACTBot::UpdateCombat(FLOAT DeltaSeconds)
{
    if (!Enemy || !Enemy->IsValidEnemy())
        SelectEnemy();
    if (Enemy && IsSquadInCombat())
    {
        FVector Dir = Enemy->Location - Pawn->Location;
        Dir = Dir * (1.f / appSqrt(Dir.SizeSquared()));
        const FLOAT Dot = Dir | Pawn->Rotation.Vector();
        if (!(0.4 > Dot))
        {
            // faithful: the enemy is read as a pawn with no type check before the IsA below.
            if (bBotCombatAllowsMelee && !Machine && bEnemyIsPawn && !static_cast<APawn*>(Enemy)->bNeverMeleeMe
                && 22500.f > (Pawn->Location - Enemy->Location).SizeSquared())
            {
                StopShooting();
                if (Enemy->IsA(ACTPawn::StaticClass()))
                    ReflexGoals->AddGoal(new(GetOuter()) UGOAL_FinishingMove(static_cast<ACTPawn*>(Enemy)));
                else
                    DoMeleeAnim(Enemy, ReflexGoals);
                return;
            }
            SetFocus(Enemy);
            EnableTurning(1, 1, 0);
            SetShotCounter(BurstCount);
            return;
        }
    }
    EnableTurning(0, 1, 0);
    StopShooting();
}

// 0x0020a84f
void ACTBot::UpdateGunSafety(FLOAT DeltaSeconds)
{
    UBOOL bClear = bFire;
    if (!Enemy)
        bClear = 0;
    else if (Level->TimeSeconds > NextGunSafetyCheck)
    {
        const FVector Start = GetWeaponStart();
        NextGunSafetyCheck = Level->TimeSeconds + 0.5f;
        if (!bIgnoreFF && !SafeToShoot(Enemy, Start))
            bClear = 0;
        else
        {
            const FVector End = Enemy->LOSTestLocation();
            FCheckResult Hit(1.f);
            UBOOL bMachineBlocks = 1;
            if (Machine)
            {
                bMachineBlocks = Machine->bBlockZeroExtentTraces;
                Machine->bBlockZeroExtentTraces = 0;
            }
            XLevel->SingleLineCheck(Hit, Pawn, End, Start, 0x10286, FVector(0.f, 0.f, 0.f));
            if (Machine)
                Machine->bBlockZeroExtentTraces = bMachineBlocks;
            ATurret* Turret = Cast<ATurret>(Hit.Actor);
            if (Hit.Actor == Enemy || !Hit.Actor || (Turret && Turret->Gunner == Enemy))
            {
                LastClearShotTime = Level->TimeSeconds;
                bClear = 1;
            }
            else
                bClear = Level->TimeSeconds >= LastClearShotTime + PostWorldCheckFireDuration ? 0 : 1;
        }
    }
    bLastSafeToShoot = bClear;
    if (bClear != bFire)
        PauseShooting(!bClear);
}

// 0x002078b3
AActor* ACTBot::FindLocalActorOfInterest()
{
    const FVector Forward = Pawn->Rotation.Vector();
    AActor* Best = nullptr;
    for (AActor* A = Level->SquadInterestList; A; A = A->NextSquadInterestActor)
    {
        if (15.f > Level->TimeSeconds - A->LastTimeLookedAt)
            continue;
        FVector Dir = A->Location - Pawn->Location;
        const FLOAT DistSq = Dir.SizeSquared();
        if (DistSq > 1048576.f)
            continue;
        Dir = Dir * (1.f / appSqrt(DistSq));
        if (!(0.5f > (Dir | Forward)) && (!Best || (Best->bSquadExamined && !A->bSquadExamined)))
            Best = A;
    }
    if (Best)
        Best->LastTimeLookedAt = Level->TimeSeconds;
    return Best;
}

// 0x00209317
UBOOL ACTBot::GetLookDirectorGestures()
{
    static FName NAME_LookPointBody(TEXT("LookPointBody"), FNAME_Intrinsic);
    if (Enemy || !(Level->TimeSeconds > NextLookDirectorTime))
        return 0;
    ASquad* Squad = Pawn->Squad;
    if (Squad && !(Level->TimeSeconds - Squad->LastExamineTime > 5.f))
        return 0;
    AActor* Interest = FindLocalActorOfInterest();
    NextLookDirectorTime = Level->TimeSeconds + 0.5f;
    if (!Interest)
        return 0;
    SetFocus(Interest);
    if (Squad)
        Squad->LastExamineTime = Level->TimeSeconds;
    EnableTurning(1, 0, 1);
    if (!Interest->bSquadExamined)
    {
        GestureGoals->AddGoal(new(GetOuter()) UGOAL_Sleep(0.5f, 1.f));
        GestureGoals->AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_LookPointBody, FName(TEXT("spine1"), FNAME_Intrinsic), 0, 1e10f, 0, 3));
        GestureGoals->AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Pawn, 1, 0, 1, 0));
        GestureGoals->AddGoal(new(GetOuter()) UGOAL_Sleep(3.f, 8.f));
        Interest->bSquadExamined = 1;
    }
    else
    {
        GestureGoals->AddGoal(new(GetOuter()) UGOAL_Sleep(3.f, 5.f));
        GestureGoals->AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Pawn, 1, 0, 1, 0));
    }
    GestureGoals->AddGoal(new(GetOuter()) UGOAL_Sleep(3.f, 5.f));
    return 1;
}

// 0x0020dbb2
void ACTBot::AddNextAutoIdleSequence()
{
    static FName NAME_LookDown(TEXT("LookDown"), FNAME_Intrinsic);
    static FName NAME_LookUp(TEXT("LookUp"), FNAME_Intrinsic);
    static FName NAME_LookRight(TEXT("LookRight"), FNAME_Intrinsic);
    static FName NAME_LookLeft(TEXT("LookLeft"), FNAME_Intrinsic);
    static FName NAME_LookDownRelax(TEXT("LookDownRelax"), FNAME_Intrinsic);
    static FName NAME_LookUpRelax(TEXT("LookUpRelax"), FNAME_Intrinsic);
    static FName NAME_LookRightRelax(TEXT("LookRightRelax"), FNAME_Intrinsic);
    static FName NAME_LookLeftRelax(TEXT("LookLeftRelax"), FNAME_Intrinsic);
    static FName NAME_RelaxBreatheIdle(TEXT("RelaxBreatheIdle"), FNAME_Intrinsic);
    static FName NAME_WoundedBreatheIdle(TEXT("WoundedBreatheIdle"), FNAME_Intrinsic);
    const UBOOL bWounded = Pawn && Pawn->UseWoundedAnims();
    if (Pawn->bIsCrouched)
        return;
    // 3 and 4 are the squad's left and right sides, 5 anywhere else.
    INT Side = 5;
    if (Pawn->Squad)
    {
        const INT Role = Pawn->Squad->GetMovementRole(Pawn);
        if (Role == 4)
            Side = 4;
        else if (Role == 5)
            Side = 3;
    }
    FName Sequence = NAME_None;
    UBOOL bOnSpine = 1;
    switch (Pawn->CurrentIdleState)
    {
    case 1:
    {
        NextIdleGestureTime = appRand() * (1.f / 32767.f) * 6.f + Level->TimeSeconds + 5.f;
        if (bWounded)
        {
            Sequence = NAME_WoundedBreatheIdle;
            bOnSpine = 0;
            break;
        }
        const FLOAT R = appRand() * (1.f / 32767.f);
        if (Side == 5)
        {
            if (R > 0.8f)
                Sequence = NAME_LookRightRelax;
            else if (R > 0.6f)
                Sequence = NAME_LookLeftRelax;
            else if (0.05f > R)
                Sequence = NAME_LookDownRelax;
            else if (0.15f > R)
                Sequence = NAME_LookUpRelax;
            else
                Sequence = NAME_RelaxBreatheIdle;
        }
        else if (R > 0.9f)
            Sequence = NAME_LookDownRelax;
        else if (0.3f > R)
            Sequence = Side == 3 ? NAME_LookLeftRelax : NAME_LookRightRelax;
        else if (0.8f > R)
            Sequence = NAME_RelaxBreatheIdle;
        else
            Sequence = NAME_LookUpRelax;
        if (Sequence == NAME_RelaxBreatheIdle)
            bOnSpine = 0;
        break;
    }
    case 2:
    {
        NextIdleGestureTime = (appRand() * (1.f / 32767.f) + 1.f) * 6.f + Level->TimeSeconds;
        if (bWounded)
            return;
        const FLOAT R = appRand() * (1.f / 32767.f);
        if (Side == 5)
        {
            if (R > 0.9f)
                Sequence = NAME_LookDown;
            else if (0.3f > R)
                Sequence = NAME_LookLeft;
            else if (0.6f > R)
                Sequence = NAME_LookRight;
            else
                Sequence = NAME_LookUp;
        }
        else if (0.7f > R)
            Sequence = Side == 3 ? NAME_LookLeft : NAME_LookRight;
        else if (0.9f > R)
            Sequence = NAME_LookUp;
        else
            Sequence = NAME_LookDown;
        break;
    }
    case 9:
    {
        NextIdleGestureTime = appRand() * (1.f / 32767.f) * 8.f + Level->TimeSeconds + 10.f;
        SetFocus(Pawn);
        const INT Dir = DoCornerStep(7, GestureGoals);
        if (Dir == 3 || Dir == 4)
        {
            GestureGoals->AddGoal(new(GetOuter()) UGOAL_Sleep(2.5f));
            DoCornerReturn(Dir, GestureGoals);
        }
        return;
    }
    default:
        return;
    }
    GestureGoals->AddGoal(new(GetOuter()) UGOAL_PlayAnim(Sequence, bOnSpine ? FName(TEXT("spine1"), FNAME_Intrinsic) : FName(NAME_None), 0, 1e10f, 0, bOnSpine ? 3 : 0));
}

// 0x0020e164
void ACTBot::UpdateGestures(FLOAT DeltaSeconds)
{
    static FName NAME_ImmobileBreatheIdle(TEXT("ImmobileBreatheIdle"), FNAME_Intrinsic);
    if (!GestureGoals)
        return;
    if (GestureGoals->Head)
    {
        GestureGoals->UpdateSubgoals(DeltaSeconds);
        return;
    }
    if (bFire)
        return;
    if (bLookDirectorEnabled && GetLookDirectorGestures())
        return;
    if (NextIdleGestureTime > Level->TimeSeconds)
        return;
    switch (GestureSuite)
    {
    case 1:
        CurrentState->UpdateGestures(DeltaSeconds);
        break;
    case 2:
        AddNextAutoIdleSequence();
        break;
    case 3:
        GestureGoals->AddGoal(new(GetOuter()) UGOAL_PlaySound(0x23, 12.f, 0));
        GestureGoals->AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_ImmobileBreatheIdle, NAME_None, 0, 1e10f, 0, 3));
        NextIdleGestureTime = (appRand() * (1.f / 32767.f) + 1.f) * 4.f + Level->TimeSeconds;
        break;
    }
}

UBOOL InPlayersSquad(const APawn* Member);

// port: the player's squad answers melee. on the xbox a mate may not notice who hits him, and a marker job turns his
// combat off until it is done (UnderwayCallback), so he stood there until he went down. a hit now makes him decide again
// at once, and a second within 8 s cancels his job as the player can. reviving and bacta are left alone.
static void AnswerMelee(ACTBot* Bot)
{
    struct FHits { FLOAT Last, First; INT Count; };
    static TMap<ACTBot*, FHits> Hits;
    APawn* P = Bot->Pawn;
    const FLOAT Now = Bot->Level->TimeSeconds;
    if (!P->LastHitBy || Now - P->LastHitLocalTime > 0.5f || P->LastHitLocalTime > Now || !InPlayersSquad(P))
        return;
    FHits* Found = Hits.Find(Bot);
    if (!Found)
    {
        const FHits New = { -1.f, -1.f, 0 };
        Found = &Hits.Set(Bot, New);
    }
    // the same hit is seen over several updates
    if (Found->Last == P->LastHitLocalTime)
        return;
    Found->Last = P->LastHitLocalTime;
    APawn* Attacker = P->LastHitBy;
    if (Attacker->bDeleteMe || !Attacker->IsValidEnemy() || P->GetRelationTowards(Attacker) != 0
        || (Attacker->Location - P->Location).SizeSquared() > 300.f * 300.f)
        return;
    Bot->TimeOfLastBattleStimulus = Now;

    ASquadMarker* Marker = P->SquadMarker;
    if (Marker && Marker->bMarkerActive)
    {
        // a level change starts the clock over
        if (Found->Count == 0 || Now - Found->First > 8.f || Found->First > Now)
        {
            Found->First = Now;
            Found->Count = 0;
        }
        if (++Found->Count < 2)
            return;
        Found->Count = 0;
        if (Marker->IsA(AMarkerReviveOther::StaticClass()) || Marker->IsA(AMarkerGetBactaNative::StaticClass()))
            return;
        const UBOOL bCancelled = Marker->eventCurrentMarkerAction() == 2 && Marker->CancelMarker(nullptr);
        GLog->Logf(TEXT("squad melee: %s hit by %s (%.0f away) at %s, job %s"), P->GetName(), Attacker->GetName(),
            (Attacker->Location - P->Location).Size(), Marker->GetClass()->GetName(), bCancelled ? TEXT("dropped") : TEXT("kept, it can't be cancelled"));
        if (!bCancelled)
            return;
        P->bDisallowPainAnims = 0;
        Bot->EnableBotCombat(1);
    }
    else if (Bot->Enemy)
        return;
    Bot->SuggestedEnemy = Attacker;
    Bot->NextDecisionTime = -1.f;
}

// 0x0020fb6b
void ACTBot::Update(FLOAT DeltaSeconds)
{
    if (!Pawn || Pawn->eventIsDeadOrIncapacitated() || bDeleteMe)
    {
        if (CurrentState)
        {
            PostDiedOrIncapacitatedCleanup();
            GestureSuite = 3;
            return;
        }
        if (!Pawn)
            return;
        if (Pawn->bIncapacitatedOnTurret && ReflexGoals->Head)
        {
            ReflexGoals->UpdateSubgoals(DeltaSeconds);
            bWasProcessingReflexes = 1;
            return;
        }
        if (Pawn->IsIncapacitated())
            UpdateGestures(DeltaSeconds);
        return;
    }
    AnswerMelee(this);
    NextDecisionTime -= DeltaSeconds;
    if (ReflexGoals->Head)
    {
        FPortZone ReflexZone(PZ_ReflexGoals);
        ReflexGoals->UpdateSubgoals(DeltaSeconds);
        bWasProcessingReflexes = 1;
        return;
    }
    if (bWasProcessingReflexes)
    {
        if (CurrentState)
            CurrentState->OnResume();
        bWasProcessingReflexes = 0;
    }
    if (!CurrentState || (0.f > NextDecisionTime && !ExecutingCriticalGoal && CurrentState->CanShutdown()))
    {
        FPortZone DecideZone(PZ_BotDecide);
        DecideNextState();
        NextDecisionTime = (appRand() * (0.4f / 32767.f) + 0.8f) * DecisionInterval;
    }
    else if (StateWasForced && (UnprocessedStimuli.Num() >= 10 || Level->TimeSeconds - TimeOfLastStimulus > 2.f))
        ClearUnprocessedStimuli();
    if (!CurrentState && NextState)
    {
        StateChanged();
        CurrentState = NextState;
        Phase = 1;
    }
    if (CurrentState)
    {
        if (Phase == 1 && CurrentState->OnActivate())
        {
            if (Pawn->Squad)
                Pawn->Squad->UpdateSquadActionInfo(Pawn);
            Phase = 2;
        }
        if (Phase == 2)
        {
            FPortZone StateZone(PZ_BotState);
            CurrentState->Update(DeltaSeconds);
        }
        else if (Phase == 3 && CurrentState->OnShutdown())
        {
            Phase = 0;
            StateChanged();
            CurrentState = NextState;
            Phase = 1;
            if (!ReflexGoals->Head && CurrentState->OnActivate())
            {
                if (Pawn->Squad)
                    Pawn->Squad->UpdateSquadActionInfo(Pawn);
                Phase = 2;
            }
        }
    }
    if (bBotCombatEnabled)
    {
        FPortZone CombatZone(PZ_BotCombat);
        UpdateCombat(DeltaSeconds);
    }
    if (bWantsToFire)
        UpdateGunSafety(DeltaSeconds);
    FPortZone GestureZone(PZ_BotGestures);
    UpdateGestures(DeltaSeconds);
}

// 0x002100ea
void ACTBot::TickAuthoritative(FLOAT DeltaSeconds)
{
    Update(DeltaSeconds);
    AActor::TickAuthoritative(DeltaSeconds);
}

// 0x0020f536
void ACTBot::Destroy()
{
    if (!GIsGarbageCollecting)
        PostDiedOrIncapacitatedCleanup();
    SetEnemy(nullptr);
    CurrentState = nullptr;
    NextState = nullptr;
    delete Situation;
    Situation = nullptr;
    delete MainGoals;
    MainGoals = nullptr;
    delete ScriptedGoals;
    ScriptedGoals = nullptr;
    delete SquadGoals;
    SquadGoals = nullptr;
    delete ReflexGoals;
    ReflexGoals = nullptr;
    delete GestureGoals;
    GestureGoals = nullptr;
    for (INT i = 0; i < States.Num(); i++)
    {
        UStateObject* State = States[i];
        States[i] = nullptr;
        delete State;
    }
    ClearUnprocessedStimuli();
    if (StrongestStimulus && --StrongestStimulus->RefCount < 1)
        delete StrongestStimulus;
    StrongestStimulus = nullptr;
    States.Empty();
    // faithful: goes straight to UObject's, past AActor's.
    UObject::Destroy();
}

// 0x0020e959
void ACTBot::DebugOutputSelf(FOutputDevice& Ar)
{
    UObject::DebugOutputSelf(Ar);
    if (Enemy)
        Ar.Logf(TEXT("Enemy: %s\n"), Enemy->GetName());
    else
        Ar.Logf(TEXT("Enemy: NULL\n"));
    Ar.Logf(TEXT("Wants to Fire: %d  Firing: %d\n"), (INT)bWantsToFire, (INT)bFire);
    if (Target)
        Ar.Logf(TEXT("Target: %s\n"), Target->GetName());
    else
        Ar.Logf(TEXT("Target: NULL\n"));
    if (Focus == Pawn)
        Ar.Logf(TEXT("Focus: Self\n"));
    else if (Focus)
        Ar.Logf(TEXT("Focus: %s\n"), Focus->GetClass()->GetName());
    else
        Ar.Logf(TEXT("Focus: NULL\n"));
    const FLOAT AnalogSpeed = Pawn->bUseAnalogSpeed ? Pawn->AnalogSpeed : 0.f;
    Ar.Logf(TEXT("Speed: %.2f\t Analog Speed: %.2f\t Acceleration: %.2f,%.2f,%.2f\n"), (DOUBLE)Pawn->Velocity.Size(), (DOUBLE)AnalogSpeed,
        (DOUBLE)Pawn->Acceleration.X, (DOUBLE)Pawn->Acceleration.Y, (DOUBLE)Pawn->Acceleration.Z);
    Ar.Logf(TEXT("MoveTarget: %s MoveTimer: %.2f\n"), MoveTarget ? MoveTarget->GetName() : TEXT("NULL"), (DOUBLE)MoveTimer);
    if (ReflexGoals && ReflexGoals->Head)
    {
        Ar.Logf(TEXT("Reflex Goals:\n"));
        ReflexGoals->DebugOutput(Ar);
    }
    if (CurrentState)
    {
        Ar.Logf(TEXT("Utility: %f\n"), (DOUBLE)BestUtility);
        CurrentState->DebugOutput(Ar);
    }
}

// 0x00207533
void ACTBot::FixupSubObjectPointers()
{
    if (Situation)
        Situation->GetClass()->CleanupDestroyed(reinterpret_cast<BYTE*>(Situation));
    for (INT i = 0; i < States.Num(); i++)
        States[i]->FixupSubObjectPointers();
    for (INT i = 0; i < UnprocessedStimuli.Num(); i++)
        UnprocessedStimuli[i]->GetClass()->CleanupDestroyed(reinterpret_cast<BYTE*>(UnprocessedStimuli[i]));
    if (StrongestStimulus)
        StrongestStimulus->GetClass()->CleanupDestroyed(reinterpret_cast<BYTE*>(StrongestStimulus));
    if (MainGoals)
        MainGoals->FixupSubObjectPointers();
    if (ScriptedGoals)
        ScriptedGoals->FixupSubObjectPointers();
    if (SquadGoals)
        SquadGoals->FixupSubObjectPointers();
    if (ReflexGoals)
        ReflexGoals->FixupSubObjectPointers();
    if (GestureGoals)
        GestureGoals->FixupSubObjectPointers();
}

// 0x00207de3
void ACTBot::WeaponFired()
{
    if (bCheckFavoriteWeapon && ReservedNode && Pawn->Weapon)
    {
        if (Pawn->Weapon->InventoryGroup == 2)
            ReservedNode->bSniperUsed = 1;
        else if (Pawn->Weapon->InventoryGroup == 3)
            ReservedNode->bAntiArmorUsed = 1;
        bCheckFavoriteWeapon = 0;
    }
    if (ShotCounter > 0 && --ShotCounter == 0)
        Pawn->Weapon->eventServerStopFire();
}

// 0x00207ff8
void ACTBot::DebugDraw(FLineBatcher& Batcher)
{
    const FColor Magenta{ 0xff, 0x00, 0xff, 0xff };
    const FColor Green{ 0x00, 0xff, 0x00, 0xff };
    if (Pawn && Pawn->Weapon)
    {
        const FVector Start = GetWeaponStart();
        if (AllyInWay && Enemy)
        {
            const FVector Dir = Enemy->Location + FVector(0.f, 0.f, Enemy->CollisionHeight) - Start;
            Batcher.DrawCone(Start, Dir, Magenta, AllyInWayRadius, Dir.Size(), 8);
            Batcher.DrawLine(AllyInWay->Location, Start, Magenta);
        }
        else if (Enemy)
            Batcher.DrawLine(Enemy->Location, Start, Green);
    }
    if (CurrentState)
        CurrentState->DebugDraw(Batcher);
}

// 0x0020768f
UBOOL ACTBot::ScriptedGoalsFinished()
{
    return !ScriptedGoals || !ScriptedGoals->Head;
}

// 0x00207a33
FVector ACTBot::GetOffsetLocation(const AActor* Target) const
{
    FLOAT Offset = Target->CollisionRadius - Pawn->CollisionRadius;
    if (60.f <= Offset)
        Offset = 60.f;
    return Target->Location + Pawn->MovementOffsetDir * Offset;
}
