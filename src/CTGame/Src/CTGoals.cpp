#include "CTGamePrivate.h"

using namespace CTGame;

// ---------------------------------------------------------------------------------------------- bot helpers

void ACTBot::Run(UBOOL bRun)
{
    Pawn->bUseAnalogSpeed = 0;
    Pawn->bUseSpeedScaler = 0;
    bShouldWalk = !(Pawn->bCanRun && bRun);
    Pawn->eventSetWalking(bShouldWalk);
}

// ---------------------------------------------------------------------------------------------- goals

void UGOAL_ChangeAimTurn::OnActivate()
{
    // AimTurnGoal 0 an actor, 1 a point, 2 a direction
    switch (AimTurnGoal)
    {
    case 0:
        if (Focus)
            Bot->SetFocus(Focus);
        break;
    case 1:
        Bot->SetFocalPoint(FocalPoint);
        break;
    case 2:
        Bot->SetFocalRotation(FocalDir);
        break;
    }
    Bot->EnableTurning(EnableAim, EnableTurn, TurnExact);
}

void UGOAL_ChangeWeapon::OnActivate()
{
    if (!Weapon)
        Weapon = WeaponChange(Bot->Pawn->Inventory, static_cast<BYTE>(WeaponSlot), 1);
    if (Weapon != Bot->Pawn->Weapon)
    {
        Bot->StopShooting();
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_Holster, NAME_None, 0, 1e10f, 0, 3));
    }
}

BYTE UGOAL_ChangeWeapon::UpdateSelf(FLOAT DeltaTime)
{
    if (Bot->Pawn->Weapon != Weapon)
    {
        Bot->Pawn->PendingWeapon = Weapon;
        ChangedWeapon(Bot->Pawn);
    }
    return GS_Success;
}

void UGOAL_CheckCorpse::Destroy()
{
    if (!GIsGarbageCollecting && Corpse)
        Corpse->bSaveMyCorpse = OriginalSaveMyCorpse;
    UGoalQueue::Destroy();
}

void UGOAL_CheckCorpse::Deactivate()
{
    Bot->Target = Bot->Enemy;
    Bot->SetFocus(Bot->Pawn);
    UGoalObject::Deactivate();
}

void UGOAL_CheckCorpse::OnActivate()
{
    static FName NAME_DeadBodyShoot(TEXT("DeadBodyShoot"), FNAME_Intrinsic);
    static FName NAME_DeadBodyKick(TEXT("DeadBodyKick"), FNAME_Intrinsic);
    if (!Corpse)
        return;
    if (Bot->Pawn->bCanWalk)
        Bot->Run(0);
    AddGoal(new(GetOuter()) UGOAL_Follow(Corpse, 60.f, 1));
    AddGoal(new(GetOuter()) UGOAL_PlayAnim(Bot->bCheckCorpseFire ? NAME_DeadBodyShoot : NAME_DeadBodyKick, NAME_None, 0, 1e10f, 0, 3));
    AddGoal(new(GetOuter()) UGOAL_PlaySound(Bot->bCheckCorpseFire ? 0x3a : 0x39, Corpse, 1.f, 2.f));
    AddGoal(new(GetOuter()) UGOAL_Sleep(2.f));
    Bot->Target = Corpse;
    Bot->SetFocus(Corpse);
}

BYTE UGOAL_CheckCorpse::UpdateSelf(FLOAT DeltaTime)
{
    if (Corpse && Corpse->bIncapacitated)
        Corpse->eventBleedOut();
    return GS_Success;
}

void UGOAL_Crouch::OnActivate()
{
    Bot->Crouch(Crouch);
}

void UGOAL_ExecuteMarker::OnActivate()
{
    if (!Marker)
        return;
    const BYTE Action = Marker->eventCurrentMarkerAction();
    if (Action == 1 || (Action == 2 && bCancelIfUnderway))
        Marker->eventExecuteMarker(Bot->Pawn);
}

void ACTBot::SetGestureSuite(BYTE Suite)
{
    if (Suite != 1 && Suite != GestureSuite)
        NextIdleGestureTime = (appRand() * (1.f / 32767.f) + 1.f) * 4.f + Level->TimeSeconds;
    GestureSuite = Suite;
}

// ---------------------------------------------------------------------------------------------- follow

// 0x00212427
void UGOAL_Follow::DebugOutputSelf(FOutputDevice& Ar)
{
    if (!bNoPath)
    {
        UGoalObject::DebugOutputSelf(Ar);
        return;
    }
    ANavigationPoint* MyAnchor = Bot->Pawn->GetAnchor();
    ANavigationPoint* HisAnchor = FollowTarget ? FollowTarget->GetAnchor() : nullptr;
    Ar.Logf(TEXT("Last can move direct: %d"), (INT)bCanMoveDirect);
    Ar.Logf(TEXT("%s %s: NO PATH Anchor: %s His Anchor %s!"), GetClass()->GetName(), GetSubject() ? GetSubject()->GetName() : TEXT(""),
        MyAnchor ? MyAnchor->GetName() : TEXT("None"), HisAnchor ? HisAnchor->GetName() : TEXT("None"));
}

ANavigationPoint* UGOAL_Follow::GetFollowAnchor()
{
    if (FollowTarget->IsA(APawn::StaticClass()))
    {
        if (UReachSpec* Link = static_cast<APawn*>(FollowTarget)->CurrentLink)
            return Link->End;
    }
    return FollowTarget->GetAnchor();
}

FVector UGOAL_Follow::GetFollowDirection(FVector& Location)
{
    const FVector Facing = FollowTarget->Rotation.Vector();
    const FVector Dir = FVector(Facing.X, Facing.Y, 0.f).SafeNormal();
    if (Formation)
    {
        const FVector Offset = GetFollowOffset();
        Location = Location + Dir * Offset.X - (Dir ^ FVector(0.f, 0.f, 1.f)) * Offset.Y;
    }
    return Dir;
}

FVector UGOAL_Follow::GetFollowLocation()
{
    FVector Location = FollowTarget->Location + FollowTarget->Velocity * 0.25f;
    GetFollowDirection(Location);
    return Location;
}

UBOOL UGOAL_Follow::NeedsToMove()
{
    if (!FollowTarget)
        return 0;
    if (!Formation)
    {
        if ((Bot->Pawn->Location - FollowTarget->Location).SizeSquared() <= MaximumDistance * MaximumDistance)
            return 0;
    }
    else if (FollowTarget->Velocity.IsZero())
    {
        if ((Bot->Pawn->Location - GetFollowLocation()).SizeSquared() <= 10000.f)
            return 0;
    }
    return 1;
}

void UGOAL_Follow::Deactivate()
{
    Bot->MoveTarget = nullptr;
    Bot->SetFocus(Bot->Pawn);
    UGoalObject::Deactivate();
}

void UGOAL_Follow::OnActivate()
{
    bNoPath = 0;
    if (Bot->Pawn)
        PreviousLocation = Bot->Pawn->Location;
}

BYTE UGOAL_Follow::PreUpdate(FLOAT DeltaTime)
{
    if (!FollowTarget)
        return GS_PlanFailure;
    if (SucceedOnApproach && (Bot->Pawn->Location - FollowTarget->Location).SizeSquared() <= MinimumDistance * MinimumDistance)
        return GS_Success;
    return GS_InProgress;
}

void UGOAL_LaunchMissiles::OnActivate()
{
    Bot->StartLaunchMissiles();
}

BYTE UGOAL_LaunchMissiles::UpdateSelf(FLOAT DeltaTime)
{
    if (Bot->Enemy && Bot->Pawn)
    {
        APawn* P = Bot->Pawn;
        const FRotator Aim = (Bot->Enemy->Location - P->Location).Rotation();
        const FVector Dir = P->Rotation.Vector();
        // one missile leaves on each side, up and at 500. a failed spawn is not tested.
        for (FLOAT Up = 1.f; Up >= -1.f; Up -= 2.f)
        {
            UClass* Class = static_cast<AWeapon*>(P->CurrentGrenade)->AmmoType->ProjectileClass;
            AProjectile* Missile = static_cast<AProjectile*>(Bot->XLevel->SpawnActor(Class, NAME_None, P->Location, Aim, nullptr, 0, 0, P, P));
            Missile->DesiredRotation = Aim;
            Missile->Velocity = Dir ^ FVector(0.f, 0.f, Up);
            Missile->Velocity.Z += 2.f;
            Missile->Velocity = Missile->Velocity * 500.f;
            Missile->Target = Bot->Enemy;
        }
    }
    return GS_Success;
}

void ACTBot::StartLaunchMissiles()
{
    Pawn->PlayOwnedCue(0x14, 5.f);
    ReflexGoals->AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_ThrowGrenade, NAME_None, 0, 1e10f, 0, 3));
    NextGrenadeTime = Level->TimeSeconds + MinGrenadeTime;
}

void UGOAL_FinishingMove::Deactivate()
{
    Bot->bGodMode = bWasGodMode;
    Bot->ExecutingCriticalGoal = 0;
    if (!ExecutedMove || !Bot)
        return;
    APawn* P = Bot->Pawn;
    if (!P || Bot->bDeleteMe || P->bDeleteMe || !(P->Health > 0.f))
        return;

    const FVector Down(P->Location.X, P->Location.Y, P->Location.Z - P->CollisionHeight * 1.5f);
    FCheckResult Hit;
    Bot->XLevel->SingleLineCheck(Hit, P, Down, P->Location, 0x86, FVector(0.f, 0.f, 0.f));
    if (Hit.Actor)
    {
        FVector Spot = Hit.Location;
        Spot.Z += P->CollisionHeight;
        if (Bot->XLevel->FindSpot(FVector(P->CollisionRadius, P->CollisionRadius, P->CollisionHeight), Spot))
        {
            P->SetLocation(Spot, 0);
            return;
        }
    }
    P->SetLocation(StartPos, 0);
}

void UGOAL_FinishingMove::OnActivate()
{
    ExecutedMove = 0;
    APawn* Victim = Target && Target->IsA(APawn::StaticClass()) ? Target : nullptr;
    bWasGodMode = Bot->bGodMode;
    if (!TryFinishingMove(Victim))
    {
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Victim, 1));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_MeleeAttack, NAME_None, 0, 1e10f, 0, 3));
    }
}

UBOOL UGOAL_FinishingMove::TryFinishingMove(APawn* Victim)
{
    if (!Victim || Victim->bDeleteMe || !(Victim->Health > 0.f) || Victim->Physics != 1)
        return 0;
    AController* VictimController = Victim->Controller;
    if (!VictimController || VictimController->bDeleteMe || VictimController->bGodMode
        || VictimController->IsA(APlayerController::StaticClass()))
        return 0;
    // the Xbox reads the goal lists of any controller that is not a player's.
    ACTBot* VictimBot = static_cast<ACTBot*>(VictimController);
    if (!VictimBot->ReflexGoals || VictimBot->ReflexGoals->Head)
        return 0;

    APawn* P = Bot->Pawn;
    FVector VictimFeet = Victim->Location;
    VictimFeet.Z -= Victim->CollisionHeight;
    const FVector MyFeet(P->Location.X, P->Location.Y, P->Location.Z - P->CollisionHeight);
    const FLOAT HeightDiff = MyFeet.Z - VictimFeet.Z;
    if (!(25.f >= Abs(HeightDiff)))
        return 0;

    // which side of the victim the pawn stands on: 3 and 4 along its Y axis, 5 and 6 along its X axis.
    const FVector Local = Victim->WorldToLocal().TransformFVector(P->Location);
    const FMatrix Facing = FRotationTranslationMatrix(Victim->Rotation, FVector(0.f, 0.f, 0.f));
    BYTE Side;
    FVector Axis;
    if (Abs(Local.X) > Abs(Local.Y))
    {
        Side = Local.X > 0.f ? 5 : 6;
        Axis = FVector(Facing.M[0][0], Facing.M[0][1], Facing.M[0][2]);
    }
    else
    {
        Side = Local.Y > 0.f ? 4 : 3;
        Axis = FVector(Facing.M[1][0], Facing.M[1][1], Facing.M[1][2]);
    }
    if (Side == 4 || Side == 5)
        Axis = Axis * -1.f;

    const FFinishingMove* Move = nullptr;
    for (INT i = 0; i < Victim->FinishingMoves.Num() && !Move; i++)
    {
        if (Victim->FinishingMoves[i].DirectionFromEnemy != Side)
            continue;
        for (UClass* Class = P->GetClass(); Class; Class = Class->GetSuperClass())
        {
            if (Class->GetFName() == Victim->FinishingMoves[i].EnemyClass)
            {
                Move = &Victim->FinishingMoves[i];
                break;
            }
        }
    }
    if (!Move)
        return 0;
    if (!P->Mesh->GetAnimNamed(Move->Animation, 1) || !Victim->Mesh->GetAnimNamed(Move->Animation, 1))
        return 0;

    FVector Spot = VictimFeet + Facing.TransformNormal(Move->OffsetFromEnemy);
    Spot.Z += P->CollisionHeight;
    if ((MyFeet - VictimFeet).SizeSquared() > (Move->OffsetFromEnemy | Move->OffsetFromEnemy) * 2.f)
        return 0;
    if (!Bot->XLevel->FindSpot(FVector(P->CollisionRadius, P->CollisionRadius, P->CollisionHeight), Spot))
        return 0;
    if (!Bot->IsClearTo(Victim->Location, 1, 1, FVector(0.f, 0.f, 0.f), Victim))
        return 0;

    Victim->SetCollision(0, 0, 0);
    if (Victim->Weapon)
        Victim->Weapon->eventServerStopFire();
    Victim->Velocity = FVector(0.f, 0.f, 0.f);
    Victim->Acceleration = FVector(0.f, 0.f, 0.f);
    VictimBot->Tag = NAME_None;
    Victim->Tag = VictimBot->Tag;
    VictimBot->MainGoals->Clear();
    VictimBot->ReflexGoals->Clear();
    VictimBot->ScriptedGoals->Clear();
    static FName NAME_BotAI(TEXT("BotAI"), FNAME_Intrinsic);
    VictimBot->GotoState(NAME_BotAI);

    // stops whatever plays on channel 3, then on the fire channel.
    FPlayAnim Stop;
    Stop.Channel = 3;
    Stop.BlendAlpha = 1.f;
    Stop.BlendRate = 0.f;
    Stop.Rate = 1.f;
    Stop.Frame = -1.f;
    Victim->PlayAnim(Stop);
    Stop.Bone = NAME_Fire;
    Victim->PlayAnim(Stop);

    VictimBot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_PlayAnim(Move->Animation, NAME_None, 0, 1e10f, 1, 0));
    VictimBot->bControlAnimations = 1;
    VictimBot->CanDodgeNow = 0;
    VictimBot->ExecutingCriticalGoal = 1;
    VictimBot->Pawn->bPerceivedAsThreat = 0;

    StartPos = P->Location;
    Bot->bGodMode = 1;
    FRotator Turn = Axis.Rotation();
    Turn.Pitch = 0;
    Turn.Roll = 0;
    Bot->StopShooting();
    Bot->FullStop();
    P->SetRotation(Turn);
    P->SetLocation(Spot, 0);
    AddGoal(new(GetOuter()) UGOAL_PlayAnim(Move->Animation, NAME_None, 0, 1e10f, 0, 3));
    Bot->ExecutingCriticalGoal = 1;
    Bot->CanDodgeNow = 0;
    ExecutedMove = 1;
    return 1;
}

static void RestoreDefaultCollision(APawn* P)
{
    const AActor* Default = static_cast<AActor*>(P->GetClass()->GetDefaultObject());
    P->SetCollision(Default->bCollideActors, Default->bBlockActors, Default->bBlockPlayers);
}

// the pawn stands level again.
static void LevelPawnRotation(APawn* P)
{
    FRotator Level = P->Rotation;
    Level.Pitch = 0;
    Level.Roll = 0;
    P->SetRotation(Level);
}

void UGOAL_JumpTo::OnActivate()
{
    APawn* P = Bot->Pawn;
    FLOAT Tolerance = P->CollisionRadius;
    if (Goal)
    {
        Destination = Goal->Location;
        if (Goal->IsA(APawn::StaticClass()))
            Tolerance = (P->CollisionRadius + Goal->CollisionRadius) * 1.2f;
    }
    ToleranceSquared = Tolerance * Tolerance;
    Bot->FullStop();

    const UBOOL bToPerch = Goal && Goal->IsA(APerch::StaticClass());
    FPhysicsData Data;
    Data.Physics = 2;
    Data.IdleState = 2;
    if (P->CurrentIdleState == 4)
    {
        Data.Velocity = FVector(0.f, 0.f, 0.f);
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_CeilingDetach, NAME_None, 0, 1e10f, 0, 3));
    }
    else if (P->CurrentIdleState == 5)
    {
        const FVector Root = P->GetAnimRootTranslation(NAME_WallDetach);
        const FVector Offset = FRotationTranslationMatrix(P->Rotation, FVector(0.f, 0.f, 0.f)).TransformNormal(Root);
        Data.Velocity = P->CalcTrajectoryVelocity(P->Location + Offset, Destination, P->AirSpeed, bToPerch);
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_WallDetach, NAME_None, 0, 1e10f, 0, 3));
    }
    else
    {
        const FVector Dir = FVector(Destination.X - P->Location.X, Destination.Y - P->Location.Y, 0.f).SafeNormal();
        const FVector Up(0.f, 0.f, 1.f);
        const FVector Side = Up ^ Dir;
        const FVector Root = P->GetAnimRootTranslation(NAME_TakeOff);
        const FVector Start = P->Location + Dir * Root.X + Side * Root.Y + Up * Root.Z;
        Data.Velocity = P->CalcTrajectoryVelocity(Start, Destination, P->AirSpeed, bToPerch);
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Destination, 1));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_TakeOff, NAME_None, 0, 1e10f, 0, 3));
    }
    // flags 1, 4 and 0x10: physics, idle state and velocity.
    AddGoal(new(GetOuter()) UGOAL_ChangePhysics(0x15, Data));
    if (bToPerch)
        Bot->ReserveNode(static_cast<ANavigationPoint*>(Goal));
}

BYTE UGOAL_JumpTo::PreUpdate(FLOAT DeltaTime)
{
    APawn* P = Bot->Pawn;
    const UBOOL bToPerch = Goal && Goal->IsA(APerch::StaticClass());
    if (P->Physics == 2)
    {
        if (!StartedJump)
        {
            if (bToPerch || (Goal && Goal->IsA(AJumpDest::StaticClass())))
                P->SetCollision(1, 0, 0);
            else
                RestoreDefaultCollision(P);
        }
        StartedJump = 1;

        FRotator Want = P->Rotation;
        if (bToPerch)
        {
            Want = Goal->Rotation;
        }
        else
        {
            Want = FVector(Destination.X - P->Location.X, Destination.Y - P->Location.Y, 0.f).Rotation();
            Want.Roll = 0;
        }
        if (Want != P->Rotation)
        {
            // each axis takes the short way round, at most RotationRate.
            const FRotator Limit = P->RotationRate * DeltaTime;
            const INT Pitch = Clamp<INT>((SWORD)(Want.Pitch - P->Rotation.Pitch), -Limit.Pitch, Limit.Pitch);
            const INT Yaw = Clamp<INT>((SWORD)(Want.Yaw - P->Rotation.Yaw), -Limit.Yaw, Limit.Yaw);
            const INT Roll = Clamp<INT>((SWORD)(Want.Roll - P->Rotation.Roll), -Limit.Roll, Limit.Roll);
            P->SetRotation(P->Rotation + FRotator(Pitch, Yaw, Roll));
        }
    }

    const FLOAT DistSq = (Destination - P->Location).SizeSquared();
    const UBOOL bNear = ToleranceSquared > DistSq;
    const UBOOL bLanded = StartedJump && P->Physics == 1 && bNear && !bToPerch;
    const UBOOL bReachedPerch = bToPerch && bNear;
    if (!CompletedJump && (bLanded || bReachedPerch))
    {
        if (bToPerch)
        {
            FPhysicsData Data;
            Data.Physics = 0xc;
            AddGoal(new(GetOuter()) UGOAL_ChangePhysics(1, Data));
            const UBOOL bCeiling = static_cast<APerch*>(Goal)->bCeiling;
            AddGoal(new(GetOuter()) UGOAL_PlayAnim(bCeiling ? NAME_CeilingAttach : NAME_WallAttach, NAME_None, 0, 1e10f, 0, 3));
            Bot->SetPawnIdle(bCeiling ? 4 : 5);
            Bot->SetFocus(P);
            P->SetAnchor(static_cast<ANavigationPoint*>(Goal));
        }
        else
        {
            LevelPawnRotation(P);
            AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_Land, NAME_None, 0, 1e10f, 0, 3));
            Bot->SetPawnIdle(2);
            Bot->ReserveNode(nullptr);
        }
        Bot->FullStop();
        CompletedJump = 1;
        RestoreDefaultCollision(P);
    }

    // landed short of the goal.
    if (StartedJump && !CompletedJump && P->Physics == 1 && DistSq > ToleranceSquared)
    {
        LevelPawnRotation(P);
        Bot->FullStop();
        Bot->ReserveNode(nullptr);
        Bot->SetPawnIdle(2);
        RestoreDefaultCollision(P);
        return GS_PlanFailure;
    }
    return GS_InProgress;
}

BYTE UGOAL_Follow::UpdateSelf(FLOAT DeltaTime)
{
    APawn* P = Bot->Pawn;
    FVector Loc = FollowTarget->Location;
    const FVector Dir = GetFollowDirection(Loc);

    // lead a moving target by the time to its closest point to the pawn, within a quarter to five seconds.
    const FVector TargetVel = FollowTarget->Velocity;
    const FLOAT VelSq = TargetVel | TargetVel;
    const FLOAT Lead = VelSq == 0.f ? 1e10f : -(((Loc - P->Location) | TargetVel) / VelSq);
    Loc = Loc + TargetVel * (0.25f > Lead ? 0.25f : (5.f > Lead ? Lead : 5.f));
    Bot->FinalDestination = Loc;

    const FLOAT Dist = (P->Location - Loc).Size();
    ANavigationPoint* Anchor = P->GetAnchor();
    if (Bot->ReservedNode && Bot->ReservedNode != Anchor)
        Bot->ReserveNode(nullptr);

    const UBOOL bMove = Formation
        || (Anchor && (Anchor->IsA(AJumpDest::StaticClass()) || Anchor->IsA(APerch::StaticClass())))
        || Dist > MaximumDistance
        || (!P->Velocity.IsZero() && Dist > MinimumDistance)
        || (SucceedOnApproach && Dist >= MinimumDistance);

    if (bMove)
    {
        const FLOAT Moved = (P->Location - PreviousLocation).Size();
        if (10.f > Moved / DeltaTime)
            StuckTime += DeltaTime;
        else
            StuckTime = 0.f;
        PreviousLocation = P->Location;

        ANavigationPoint* GoalAnchor = GetFollowAnchor();
        if (Anchor && GoalAnchor && Anchor != GoalAnchor && P->CollisionRadius > GoalAnchor->CollisionRadius)
            GoalAnchor = Bot->Level->GetReachableNeighbor(Anchor, GoalAnchor, P);

        const UBOOL bTryDirect = (Formation ? 512.f > Dist : Anchor == GoalAnchor) || P->Physics == 4;
        if (bTryDirect && Bot->Level->TimeSeconds >= LastCanMoveToCheck + 0.5f)
        {
            LastCanMoveToCheck = Bot->Level->TimeSeconds;
            bCanMoveDirect = Bot->CanMoveTo(Loc, FollowTarget) ? 1 : 0;
        }
        if (!(bTryDirect && bCanMoveDirect))
        {
            bFollowAnchor = GoalAnchor != nullptr;
            bAnchor = Anchor != nullptr;
            if (!Anchor || !GoalAnchor || !Bot->Level->Reachable(Anchor, GoalAnchor, P, 0))
            {
                if (SucceedOnApproach)
                    return GS_PlanFailure;
                bNoPath = 1;
                Bot->Stop();
                AddGoal(new(GetOuter()) UGOAL_Sleep(2.f));
                return GS_InProgress;
            }
            if (Anchor != GoalAnchor)
            {
                TArray<UReachSpec*> Path;
                const FLOAT Length = P->FindPath(Anchor, GoalAnchor, Path, 0);
                // a failed search returns below zero.
                if (!(Length >= 0.f))
                {
                    bNoPath = 1;
                    Bot->Stop();
                    if (SucceedOnApproach)
                        return GS_PlanFailure;
                    AddGoal(new(GetOuter()) UGOAL_Sleep(2.f));
                    return GS_InProgress;
                }
                bNoPath = 0;
                if (MatchSpeed)
                {
                    if (Length > 512.f)
                        Bot->Run(1);
                    else
                        Bot->ComputeDesiredSpeed(Loc - P->Location, 0.f, FollowTarget->Velocity, 0);
                }
                ACTBot::GenerateGoalsFromPath(Path, this, Length, Length * (1.f / 3.f));
                bMovedDirectLastTime = 0;
                return GS_InProgress;
            }
        }
    }

    if (Formation)
        Bot->SetFocalPoint(FollowTarget->Location + Dir * 3000.f);
    else
        Bot->SetFocus(FollowTarget);

    if (!bMove)
    {
        if (!SucceedOnApproach)
            return GS_InProgress;
        Bot->FullStop();
        return GS_Success;
    }

    if (P->Anchor && P->Anchor->IsA(APerch::StaticClass()) && P->bCanJump)
    {
        AddGoal(new(GetOuter()) UGOAL_JumpTo(FollowTarget));
        return GS_InProgress;
    }

    if (bCanMoveDirect)
    {
        Bot->MoveTarget = FollowTarget;
        if (MatchSpeed)
            Bot->ComputeDesiredSpeed(Loc - P->Location, 0.f, FollowTarget->Velocity, 0);
        Bot->Destination = Loc;
        const UBOOL bReached = P->moveToward(Loc, nullptr);
        bMovedDirectLastTime = 1;
        if (SucceedOnApproach && (bReached || (StuckTime > 1.f && MaximumDistance > Dist)))
        {
            Bot->FullStop();
            return GS_Success;
        }
        return GS_InProgress;
    }

    Bot->Stop();
    if (SucceedOnApproach && MaximumDistance > Dist)
    {
        Bot->FullStop();
        return GS_Success;
    }
    return GS_InProgress;
}

FLOAT ACTBot::ComputeDesiredSpeed(const FVector& Offset, FLOAT Distance, const FVector& Velocity, UBOOL bAllowNegative)
{
    Pawn->bDecelerateOnArrival = 0;
    const FLOAT Size = Offset.Size();
    FLOAT Speed = (Velocity | Offset) / Size + (Size - Distance) * 0.75f;
    if (!bAllowNegative && !(Speed >= 0.f))
        Speed = 0.f;
    SetDesiredSpeed(Speed);
    return Pawn->AnalogSpeed;
}

FVector UGOAL_SquadFollow::GetFollowOffset()
{
    return Bot->Pawn->Squad->GetFormationOffset(Bot->Pawn, static_cast<APawn*>(FollowTarget));
}

AActor* UGOAL_FollowLink::GetSubject() const
{
    return Link->End;
}

void UGOAL_FollowLink::DebugDraw(FLineBatcher& Batcher)
{
    const FVector Dir = Destination - Link->Start->Location;
    Batcher.DrawCone(Link->Start->Location, Dir, FColor{ 0x00, 0xff, 0x00, 0xff }, Bot->Pawn->CollisionRadius * 0.25f, Dir.Size(), 30);
}

void UGOAL_FollowLink::Deactivate()
{
    if (APawn* P = Bot->Pawn)
    {
        if (bCheatedCollision)
        {
            P->SetCollision(1, bOldBlockActors, bOldBlockPlayers);
            const APawn* Default = static_cast<const APawn*>(P->GetClass()->GetDefaultObject());
            P->SetCollisionSize(P->bIsCrouched ? Default->CrouchRadius : Default->CollisionRadius, P->CollisionHeight);
            GLog->Logf(TEXT("Returned cheated collision for Pawn %s\n"), P->GetName());
            bCheatedCollision = 0;
        }
        P->CurrentLink = nullptr;
        P->bDecelerateOnArrival = 0;
        P->bStopAtLedges = 1;
    }
    Bot->MoveTarget = nullptr;
    UGoalObject::Deactivate();
}

void UGOAL_FollowLink::OnActivate()
{
    APawn* P = Bot->Pawn;
    ANavigationPoint* End = Link->End;
    if (P->bMustStopToTurn)
        AddGoal(new(GetOuter()) UGOAL_TurnTo(End, 1));
    if (!Bot->bBotCombatEnabled && !P->bIsCrouched && P->bHas180Turns && P->CurrentIdleState != 5 && P->CurrentIdleState != 4 && Bot->Focus == End)
    {
        const FRotator ToEnd = (End->Location - P->Location).Rotation();
        INT Delta = static_cast<SWORD>(ToEnd.Yaw - P->Rotation.Yaw);
        if (Delta < 0)
            Delta = -Delta;
        if (Delta > 0x8012 - static_cast<INT>(P->MaxAimYaw * 145.63556f))
            AddGoal(new(GetOuter()) UGOAL_TurnTo(End, 0));
    }
    if (End)
    {
        P->CurrentLink = Link;
        FVector Dir = End->Location - Link->Start->Location;
        const FLOAT SizeSq = Dir.SizeSquared();
        if (SizeSq != 0.f)
            Dir = Dir * (1.f / appSqrt(SizeSq));
        P->CurrentLinkDir = Dir;
        P->AvoidanceDir = Dir;
        Bot->MoveToActor(End, 0.f, Bot->bShouldWalk || !P->bCanRun);
        Destination = Bot->GetOffsetLocation(End);
    }
    if (Link->bJump || Link->bPerch)
    {
        AddGoal(new(GetOuter()) UGOAL_JumpTo(End));
        Bot->CanDodgeNow = 0;
    }
    else if (bLastLink && P->Physics != 4 && Bot->bCanDecelerate)
        P->bDecelerateOnArrival = 1;
    const UBOOL bCrossesFire = P->Squad ? P->Squad->LineCrossesMemberFire(P->Location, End->Location, P) : 0;
    P->bWantsToCrouch = Bot->bShouldCrouch || bCrossesFire || P->CollisionHeight * 2.f > End->CeilingHeight + End->CollisionHeight
        || (P->GetTeamIndex() == 2 && (End->bSquadShouldCrouch || Link->Start->bSquadShouldCrouch));
}

BYTE UGOAL_FollowLink::UpdateSelf(FLOAT DeltaTime)
{
    APawn* P = Bot->Pawn;
    if (!Link)
        return GS_PlanFailure;
    if (Link->bJump)
        return GS_Success;
    ANavigationPoint* End = Link->End;
    P->bStopAtLedges = !(P->Location.Z - P->CollisionHeight > End->Location.Z - End->CollisionHeight || P->Physics == 4);
    if (!Bot->MoveTarget)
    {
        P->SetAnchor(End);
        return GS_Success;
    }
    if (Bot->bPreparingMove)
        return GS_InProgress;
    if (!bLastLink)
    {
        const FLOAT Reach = End->CollisionRadius - P->CollisionRadius;
        if (Reach * Reach > (P->Location - Destination).SizeSquared())
        {
            P->SetAnchor(End);
            return GS_Success;
        }
    }
    if (Bot->bAdjusting)
    {
        Bot->bAdjusting = !P->moveToward(Bot->AdjustLoc, Bot->MoveTarget);
        return GS_InProgress;
    }
    Bot->Destination = Destination;
    if (P->Physics == 4 && Bot->MoveTarget->IsA(APawn::StaticClass()))
        Bot->Destination.Z += Bot->MoveTarget->CollisionHeight * 0.7f;
    if (P->moveToward(Bot->Destination, Bot->MoveTarget))
        return GS_Success;
    if (0.f > Bot->MoveTimer && P->Physics != 2)
    {
        if (P->bOnPathFailNoCollision && !bCheatedCollision && !End->IsA(ADoor::StaticClass()))
        {
            P->SetCollisionSize(P->CollisionRadius * 0.5f, P->CollisionHeight);
            bCheatedCollision = 1;
            bOldBlockActors = P->bBlockActors;
            bOldBlockPlayers = P->bBlockPlayers;
            P->SetCollision(1, 0, 0);
            P->setMoveTimer((End->Location - P->Location).Size());
            return GS_InProgress;
        }
        if (!P->bOnPathFailTeleport)
            return GS_ExecutionFailure;
        FVector Spot = End->Location;
        if (Bot->XLevel->FindSpot(FVector(P->CollisionRadius, P->CollisionRadius, P->CollisionHeight), Spot))
        {
            GLog->Logf(TEXT("Follow link %s failed for Pawn %s, pawn teleported near: %.2f, %.2f, %.2f   at: %.2f, %.2f, %.2f"), Link->GetName(), P->GetName(),
                (DOUBLE)End->Location.X, (DOUBLE)End->Location.Y, (DOUBLE)End->Location.Z, (DOUBLE)Spot.X, (DOUBLE)Spot.Y, (DOUBLE)Spot.Z);
            P->SetLocation(Spot, 0);
        }
        return GS_InProgress;
    }
    if (Bot->MoveTarget && P->Physics == 1)
    {
        const FVector Off = P->Location - Bot->Destination;
        if (P->CollisionRadius * P->CollisionRadius > Off.X * Off.X + Off.Y * Off.Y)
        {
            Bot->MoveTimer -= P->AvgPhysicsTime;
            if (Off.Z > P->CollisionRadius + 70.0)
            {
                FCheckResult Hit(1.f);
                Bot->XLevel->SingleLineCheck(Hit, P, Bot->Destination, P->Location, 0x286, FVector(0.f, 0.f, 0.f));
                if (1.f > Hit.Time && Hit.Actor != Bot->MoveTarget)
                    return GS_ExecutionFailure;
            }
        }
    }
    return GS_InProgress;
}

// ---------------------------------------------------------------------------------------------- bacta and doors

AActor* UGOAL_GetBacta::GetSubject() const
{
    return Dispenser;
}

UBOOL UGOAL_GetBacta::Replan()
{
    Clear();
    Stage = 0;
    ANavigationPoint* Spot = Dispenser->NavPts[0];
    Bot->ReserveNode(Spot);
    AddGoal(new(GetOuter()) UGOAL_Goto(Spot, static_cast<UBOOL>(1)));
    Bot->SetGestureSuite(0);
    Bot->GestureGoals->Clear();
    return 1;
}

void UGOAL_GetBacta::Deactivate()
{
    if (Bot)
    {
        Bot->ExecutingCriticalGoal = 0;
        Bot->ReserveNode(nullptr);
        // stops the upper body channel
        FPlayAnim Anim;
        Anim.Channel = 3;
        // the xbox leaves these unset
        Anim.bNoEvents = 0;
        Anim.BlendRate = 0.f;
        Bot->Pawn->PlayAnim(Anim);
        Bot->Machine = nullptr;
        if (Stage < 3)
            AbortSetup(Dispenser);
        Bot->CanDodgeNow = 1;
    }
    UGoalObject::Deactivate();
}

// 0x002133a7
BYTE UGOAL_GetBacta::UpdateSelf(FLOAT DeltaTime)
{
    static FName NAME_BactaDispenserStart(TEXT("BactaDispenserStart"), FNAME_Intrinsic);
    static FName NAME_BactaDispenserLoop(TEXT("BactaDispenserLoop"), FNAME_Intrinsic);
    static FName NAME_BactaDispenserStop(TEXT("BactaDispenserStop"), FNAME_Intrinsic);
    static FName NAME_Recharging(TEXT("Recharging"), FNAME_Intrinsic);
    switch (Stage)
    {
    case 0:
        Bot->Machine = Dispenser;
        if (Bot->Pawn->SquadMarker)
            Bot->Pawn->SquadMarker->GotoState(FName(NAME_Executed));
        Utility = 1.f;
        Bot->ExecutingCriticalGoal = 1;
        Bot->Pawn->SnapToNavPt(Dispenser->NavPts[0]);
        Bot->CanDodgeNow = 0;
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_BactaDispenserStart, NAME_None, 0, 1e10f, 0, 3));
        break;
    case 1:
    {
        FPlayAnim Anim;
        Anim.Sequence = NAME_BactaDispenserLoop;
        Anim.bLoop = 1;
        Anim.Channel = 3;
        // the xbox leaves these unset
        Anim.bNoEvents = 0;
        Anim.BlendRate = 0.f;
        Bot->Pawn->PlayAnim(Anim);
        StartSetup(Dispenser, Bot);
        AddGoal(new(GetOuter()) UGOAL_WaitForScriptState(Dispenser, NAME_Recharging));
        break;
    }
    case 2:
    {
        APawn* P = Bot->Pawn;
        if (P && P->Squad)
            P->Squad->AddVoiceLineWithTimeout(P, 0x52, nullptr, 2.f, -1.f);
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_BactaDispenserStop, NAME_None, 0, 1e10f, 0, 3));
        Stage++;
        return GS_Success;
    }
    default:
        return GS_InProgress;
    }
    Stage++;
    return GS_InProgress;
}

bool UGOAL_GetBacta::ModifySquadActionInfo(INT& IconX, INT& IconY, FString& Info)
{
    IconX = 1;
    IconY = 7;
    Info = TEXT("Obtaining Bacta");
    return true;
}

void UGOAL_GetBacta::OnActivate()
{
    static FName NAME_BactaDispenserStart(TEXT("BactaDispenserStart"), FNAME_Intrinsic);
    Replan();
    if (Bot->Pawn->Squad)
        Bot->Pawn->Squad->UpdateSquadActionInfo(Bot->Pawn);
}

BYTE UGOAL_GetBacta::PreUpdate(FLOAT DeltaTime)
{
    if (!Dispenser)
        return GS_PlanFailure;
    ASquadMarker* Marker = Dispenser->SquadMarker;
    if (Marker && Marker->bMarkerActive && Bot->Pawn->SquadMarker != Marker)
        return GS_PlanFailure;
    if (Dispenser->User && Dispenser->User != Bot)
        return GS_PlanFailure;
    ANavigationPoint* Spot = Dispenser->NavPts[0];
    if (Spot->referenceCount < 2 && (Spot->referenceCount == 0 || Bot->ReservedNode == Spot))
        return GS_InProgress;
    return GS_PlanFailure;
}

UBOOL UGOAL_GoThroughDoor::Replan()
{
    AddGoal(new(GetOuter()) UGOAL_Goto(Link->Start, 0.f));
    AddGoal(new(GetOuter()) UGOAL_FollowLink(Link, 0));
    return 1;
}

void UGOAL_GoThroughDoor::OnActivate()
{
    if (Link)
        Replan();
}

// ---------------------------------------------------------------------------------------------- goto

void ACTBot::FullStop()
{
    Stop();
    if (Pawn)
        Pawn->Velocity = FVector(0.f, 0.f, 0.f);
}

FLOAT ACTBot::GeneratePathingGoals(ANavigationPoint* Start, ANavigationPoint* End, UGoalQueue* Queue, UBOOL bIgnoreBlocked)
{
    FLOAT Length = -1.f;
    if (Level->Reachable(Start, End, Pawn, bIgnoreBlocked))
    {
        TArray<UReachSpec*> Path;
        Length = Pawn->FindPath(Start, End, Path, bIgnoreBlocked);
        if (Length > 0.f)
            GenerateGoalsFromPath(Path, Queue, Length, 1e20f);
    }
    return Length;
}

void ACTBot::GenerateGoalsFromPath(TArray<UReachSpec*>& Path, UGoalQueue* Queue, FLOAT Length, FLOAT MaxDist)
{
    INT i = 0;
    for (; i < Path.Num(); i++)
    {
        const FLOAT Remaining = Length - static_cast<FLOAT>(Path[i]->Distance);
        if (Remaining <= MaxDist)
            break;
        Length = Remaining;
    }
    // the path runs from the end back, so each link goes to the front
    for (; i < Path.Num(); i++)
        Queue->AddGoalToFront(new(Queue->GetOuter()) UGOAL_FollowLink(Path[i], i == 0 && Length < MaxDist));
}

// port: dev aid. AIWHA_PLAN_TRACE logs each plan UGOAL_Goto::Replan gives up on, with what it was given: the pawn's
// place and physics, its anchor, and for the nodes within 1200 units of the destination what FindBestEndAnchor asks
// of each (blocked, a region reachable from the anchor, a clear line from its base and from its top); or, with no
// anchor, what GetAnchor asks of the nodes by the pawn
// the goals that hold Wanted, outermost first, found from the queue Queue down
static bool PortGoalChain(UGoalQueue* Queue, UGoalObject* Wanted, FString& Chain, INT Depth)
{
    for (UGoalObject* G = Queue && Depth < 16 ? Queue->Head : nullptr; G; G = G->NextGoal)
    {
        FString Inner;
        if (G == Wanted || PortGoalChain(G, Wanted, Inner, Depth + 1))
        {
            Chain = FString(G->GetClass()->GetName()) + (Inner.Len() ? FString(TEXT(" > ")) + Inner : FString());
            return true;
        }
    }
    return false;
}

static void PortTracePlanFailure(AController* Bot, const FVector& Destination, ANavigationPoint* Anchor, ANavigationPoint* Goal, FLOAT PathLength, UGoalObject* Failing)
{
    static const bool bTrace = getenv("AIWHA_PLAN_TRACE") != nullptr;
    if (!bTrace)
        return;
    APawn* P = Bot->Pawn;
    // the same failure again, frame after frame, once each five seconds
    static APawn* LastPawn = nullptr;
    static ANavigationPoint *LastAnchor = nullptr, *LastGoal = nullptr;
    static FLOAT LastAt = -100.f;
    if (P == LastPawn && Anchor == LastAnchor && Goal == LastGoal && Bot->Level->TimeSeconds - LastAt < 5.f && Bot->Level->TimeSeconds >= LastAt)
        return;
    LastPawn = P, LastAnchor = Anchor, LastGoal = Goal, LastAt = Bot->Level->TimeSeconds;
    GLog->Logf(TEXT("PLAN: %.2f %s (%s) failed: pawn %s (%s) at %.0f,%.0f,%.0f physics %d, to %.0f,%.0f,%.0f (%.0f away), anchor %s, end %s, path %.0f"), Bot->Level->TimeSeconds,
               Bot->GetName(), Bot->GetClass()->GetName(), P->GetName(), P->GetClass()->GetName(), P->Location.X, P->Location.Y, P->Location.Z, (INT)P->Physics, Destination.X, Destination.Y, Destination.Z,
               (Destination - P->Location).Size(), Anchor ? Anchor->GetName() : TEXT("none"), Goal ? Goal->GetName() : TEXT("none"), PathLength);
    // which of the bot's queues asked for the walk, and through which goals
    if (ACTBot* CTBot = Cast<ACTBot>(Bot))
    {
        UGoalQueue* Queues[] = { CTBot->ScriptedGoals, CTBot->SquadGoals, CTBot->MainGoals, CTBot->ReflexGoals, CTBot->GestureGoals };
        const TCHAR* Names[] = { TEXT("scripted"), TEXT("squad"), TEXT("main"), TEXT("reflex"), TEXT("gesture") };
        FString Chain;
        INT Which = 0;
        while (Which < 5 && !PortGoalChain(Queues[Which], Failing, Chain, 0))
            Which++;
        GLog->Logf(TEXT("PLAN:   asked by the %s goals: %s, in the state %s"), Which < 5 ? Names[Which] : TEXT("(none found)"), *Chain,
                   CTBot->CurrentState ? CTBot->CurrentState->GetClass()->GetName() : TEXT("none"));
        ACTSquadNative* Squad = P->Squad ? Cast<ACTSquadNative>(P->Squad) : nullptr;
        GLog->Logf(TEXT("PLAN:   tether target %s (%s) at %s; squad stance %d, objective %d, next goto %d, latest goto point %s"),
                   CTBot->TetherTarget ? CTBot->TetherTarget->GetName() : TEXT("none"), CTBot->TetherTarget ? CTBot->TetherTarget->GetClass()->GetName() : TEXT("-"),
                   CTBot->TetherTarget && CTBot->TetherTarget->GetAnchor() ? CTBot->TetherTarget->GetAnchor()->GetName() : TEXT("none"),
                   Squad ? (INT)Squad->StanceType : -1, Squad ? Squad->CurrentObjective : -1, Squad ? Squad->NextGoto : -1,
                   Squad && Squad->LatestGotoPoint ? Squad->LatestGotoPoint->GetName() : TEXT("none"));
    }
    const FVector Around = Anchor ? Destination : P->Location;
    TArray<ANavigationPoint*> Near;
    for (ANavigationPoint* Node = Bot->Level->NavigationPointList; Node; Node = Node->nextNavigationPoint)
        if ((Node->Location - Around).SizeSquared() < 1440000.f)
            Near.AddItem(Node);
    // nearest first, at most a dozen
    for (INT Shown = 0; Shown < 12 && Near.Num(); Shown++)
    {
        INT Best = 0;
        for (INT i = 1; i < Near.Num(); i++)
            if ((Near[i]->Location - Around).SizeSquared() < (Near[Best]->Location - Around).SizeSquared())
                Best = i;
        ANavigationPoint* Node = Near[Best];
        Near.Remove(Best);
        if (Anchor)
        {
            FCheckResult Base(1.f), Top(1.f);
            P->XLevel->SingleLineCheck(Base, P, Destination, Node->Location, 0x286, FVector(0.f, 0.f, 0.f));
            P->XLevel->SingleLineCheck(Top, P, Destination, Node->Location + FVector(0.f, 0.f, Node->CollisionHeight), 0x286, FVector(0.f, 0.f, 0.f));
            GLog->Logf(TEXT("PLAN:   end? %s (%s) %.0f from the destination: blocked %d, reachable %d, line from its base %s, from its top %s"), Node->GetName(),
                       Node->GetClass()->GetName(), (Node->Location - Destination).Size(), (INT)Node->bBlocked, (INT)Bot->Level->Reachable(Anchor, Node, P, 0),
                       Base.Actor ? Base.Actor->GetName() : TEXT("clear"), Top.Actor ? Top.Actor->GetName() : TEXT("clear"));
        }
        else
            GLog->Logf(TEXT("PLAN:   anchor? %s (%s) flat %.0f of radius %.0f, height %.0f of %.0f, blocked %d, valid %d"), Node->GetName(), Node->GetClass()->GetName(),
                       FVector(Node->Location.X - P->Location.X, Node->Location.Y - P->Location.Y, 0.f).Size(), Node->CollisionRadius,
                       std::fabs(Node->Location.Z - P->Location.Z), Node->CollisionHeight, (INT)Node->bBlocked, (INT)Node->CanBeValidAnchorFor(P));
    }
}

UBOOL UGOAL_Goto::Replan()
{
    FLOAT PathLength = -1.f;
    Bot->FinalDestination = Destination;
    ANavigationPoint* Anchor = Bot->Pawn->GetAnchor();
    if (!Goal)
        Goal = Bot->Level->FindBestEndAnchor(Bot->Pawn, Destination, Anchor);
    UBOOL bPathed = 0;
    if (Anchor && Goal)
    {
        PathLength = Bot->GeneratePathingGoals(Anchor, Goal, this, bOverrideBlocked);
        bPathed = PathLength >= 0.f;
    }
    // 4 goes straight without a path
    if (!bPathed && Bot->Pawn->Physics != 4)
    {
        PortTracePlanFailure(Bot, Destination, Anchor, Goal, PathLength, this);
        Status = GS_PlanFailure;
        return 0;
    }
    if (Bot->bAutoSelectRunOrWalk)
        Bot->Run(400.0 < static_cast<double>(PathLength));
    if (Goal != Bot->ReservedNode)
        Bot->ReserveNode(nullptr);
    return 1;
}

void UGOAL_Goto::Deactivate()
{
    Bot->MoveTarget = nullptr;
    Bot->Stop();
    UGoalObject::Deactivate();
}

BYTE UGOAL_Goto::PreUpdate(FLOAT DeltaTime)
{
    if (!Goal)
        return GS_PlanFailure;
    if (ToleranceSquared <= 0.f || ToleranceSquared <= (Bot->Pawn->Location - ToleranceCheckLocation).SizeSquared())
        return GS_InProgress;
    Bot->Stop();
    Clear();
    return GS_Success;
}

BYTE UGOAL_Goto::UpdateSelf(FLOAT DeltaTime)
{
    APawn* P = Bot->Pawn;
    const UBOOL bOnPerch = P->GetAnchor() && P->Anchor->IsA(APerch::StaticClass());
    const UBOOL bSpecialGoal = Goal && (Goal->IsA(AJumpDest::StaticClass()) || Goal->IsA(APerch::StaticClass()));
    if (P->Anchor != Goal && P->bCanJump && (bSpecialGoal || bOnPerch))
    {
        AddGoal(new(GetOuter()) UGOAL_JumpTo(Goal));
        return GS_InProgress;
    }
    // the squad leader stands on the goal: say so and wait a second
    APawn* Leader = P->Squad ? P->Squad->SquadLeader : nullptr;
    if (Leader && P != Leader && (Goal->Location - Leader->Location).SizeSquared() < P->CollisionRadius * P->CollisionRadius)
    {
        P->Squad->AddVoiceLineWithTimeout(P, 100, nullptr, 1.f, 15.f);
        Bot->Stop();
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Goal, 0));
        AddGoal(new(GetOuter()) UGOAL_Sleep(1.f));
        return GS_InProgress;
    }
    if (!P->moveToward(Destination, nullptr))
        return GS_InProgress;
    Bot->Stop();
    if (bMatchOrientation)
    {
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Goal->Rotation, 1));
        bMatchOrientation = 0;
        return GS_InProgress;
    }
    return GS_Success;
}

void UGOAL_GotoPointBlind::OnActivate()
{
    Bot->MoveTarget = nullptr;
    Bot->Destination = Goal;
    Bot->Pawn->setMoveTimer((Goal - Bot->Pawn->Location).Size());
}

BYTE UGOAL_GotoPointBlind::PreUpdate(FLOAT DeltaTime)
{
    if ((Bot->Pawn->Location - Goal).SizeSquared() >= ToleranceSquared)
        return GS_InProgress;
    if (StopUponCompletion)
        Bot->FullStop();
    return GS_Success;
}

BYTE UGOAL_GotoPointBlind::UpdateSelf(FLOAT DeltaTime)
{
    Bot->MoveTimer -= Bot->Pawn->AvgPhysicsTime;
    // 2 keeps going
    if (!Bot->Pawn->moveToward(Goal, nullptr) && (Bot->MoveTimer >= 0.f || Bot->Pawn->Physics == 2))
        return GS_InProgress;
    if (StopUponCompletion)
        Bot->FullStop();
    return GS_Success;
}

// ---------------------------------------------------------------------------------------------- animation and sound

void UGOAL_PlayAnim::OnActivate()
{
    APawn* P = Bot->Pawn;
    if (UMesh* Mesh = P->Mesh)
    {
        if (Bone != NAME_None)
        {
            if (USkeletalMesh* Skel = Cast<USkeletalMesh>(Mesh))
                for (INT i = 0; i < Skel->AttachAliases.Num(); i++)
                    if (Skel->AttachAliases[i].Alias == Bone)
                        Bone = Skel->AttachAliases[i].BoneName;
        }
        if (P->Mesh->GetAnimNamed(Sequence, 1))
        {
            FPlayAnim Anim;
            Anim.Sequence = Sequence;
            Anim.bLoop = bLoop;
            Anim.Bone = Bone;
            Anim.Channel = Channel;
            // the xbox leaves these unset
            Anim.bNoEvents = 0;
            Anim.BlendRate = 0.f;
            P->PlayAnim(Anim);
        }
    }
    if (DisableImpactAnims)
    {
        P->MinImpactInterval = -1.f;
        P->bDisallowPainAnims = 1;
    }
    if (Bone == NAME_None && Channel == 3 && !bLoop && P->GetAnimRootTranslation(Sequence).SizeSquared() > 100.f)
        IsADodge = 1;
    if (IsADodge)
        SetDodgeStart(P);
}

void UGOAL_PlayAnim::Deactivate()
{
    if (APawn* P = Bot->Pawn)
    {
        if (Sequence != NAME_None && P->IsPlayingAnim(Sequence, Bone))
        {
            // stops the channel
            FPlayAnim Anim;
            Anim.Bone = Bone;
            Anim.Channel = 3;
            Anim.bNoEvents = 0;
            Anim.BlendRate = 0.f;
            P->PlayAnim(Anim);
        }
        Sequence = NAME_None;
        ChangeAnimation(P);
        if (DisableImpactAnims)
        {
            APawn* Default = static_cast<APawn*>(P->GetClass()->GetDefaultObject());
            P->MinImpactInterval = Default->MinImpactInterval;
            P->bDisallowPainAnims = Default->bDisallowPainAnims;
        }
    }
    UGoalObject::Deactivate();
}

BYTE UGOAL_PlayAnim::UpdateSelf(FLOAT DeltaTime)
{
    Time -= DeltaTime;
    APawn* P = Bot->Pawn;
    if ((!bLoop || Time >= 0.f) && P->Mesh && P->Mesh->GetAnimNamed(Sequence, 1))
    {
        if (P->IsPlayingAnim(Sequence, Bone))
            return GS_InProgress;
        return GS_Success;
    }
    return GS_Success;
}

void UGOAL_PlaySound::OnActivate()
{
    APawn* P = Bot->Pawn;
    if (Sound)
    {
        P->PlayOwnedSound(Sound, 0);
    }
    else if (AudioCue)
    {
        if (UseSquadQueue && P->Squad)
            P->Squad->AddVoiceLineWithTimeout(P, AudioCue, CueSubject, CueTimeout, CueInterval);
        else
            Sound = P->PlayOwnedCue(AudioCue, CueInterval);
    }
    if (WaitToFinish)
        AddGoal(new(GetOuter()) UGOAL_Sleep(0.1f));
}

BYTE UGOAL_PlaySound::UpdateSelf(FLOAT DeltaTime)
{
    if (WaitToFinish && Sound && IsSoundPlaying(Bot->Pawn, Sound))
        return GS_InProgress;
    return GS_Success;
}

// ---------------------------------------------------------------------------------------------- shooting

void UGOAL_Shoot::OnActivate()
{
    APawn* P = Bot->Pawn;
    if (NumShots == -2)
    {
        if (!P->Weapon)
        {
            NumShots = 0;
        }
        else
        {
            NumShots = P->Weapon->BurstCount;
            if (P->Squad && P->Squad->StanceType == 4)
                NumShots = P->Weapon->ReloadCount;
        }
    }
    // faithful: the weapon is not checked for null here
    if (Time < -1.f)
        Time = NumShots * P->Weapon->ShotDelay * 1.5f + 0.5f;
    if (NumShots)
        Bot->StartShooting(NumShots);
    if (Time != -1.f)
        Bot->CurrentShootGoal = this;
}

void UGOAL_Shoot::Deactivate()
{
    if (Time != -1.f)
        Bot->StopShooting();
    if (Bot)
        Bot->CurrentShootGoal = nullptr;
    UGoalObject::Deactivate();
}

BYTE UGOAL_Shoot::UpdateSelf(FLOAT DeltaTime)
{
    if (Time == -1.f || !Bot->Enemy || !Bot->Enemy->IsValidEnemy())
        return GS_Success;
    Time -= DeltaTime;
    if (Time >= 0.f && Bot->ShotCounter && Bot->Pawn->Weapon)
        return GS_InProgress;
    return GS_Success;
}

void UGOAL_ThrowGrenade::OnActivate()
{
    if (GrenadeType)
        Bot->Pawn->ReturnGrenadeClass = GrenadeType;
    Bot->Pawn->PlayOwnedCue(0x14, 5.f);
    AddGoal(new(GetOuter()) UGOAL_PlayAnim(ThrowAnimation, NAME_None, 0, 1e10f, 1, 3));
    Bot->NextGrenadeTime = Bot->Level->TimeSeconds + Bot->MinGrenadeTime;
}

BYTE UGOAL_ThrowGrenade::UpdateSelf(FLOAT DeltaTime)
{
    Bot->Pawn->ReturnGrenadeClass = nullptr;
    return GS_Success;
}

// ---------------------------------------------------------------------------------------------- turning and waiting

void UGOAL_Trigger::OnActivate()
{
    if (Other)
        Trigger(Other, Bot, Bot->Pawn);
}

void UGOAL_TurnTo::OnActivate()
{
    Bot->FullStop();
    OldFocus = Bot->Focus;
    if (Other)
        Bot->SetFocus(Other);
    else if (bUseRotation)
        Bot->SetFocalRotation(Rotation);
    else
        Bot->SetFocalPoint(Location);
    Bot->Pawn->bRotateToDesired = bExact;
}

void UGOAL_TurnTo::Deactivate()
{
    if (Bot && Bot->Pawn)
    {
        if (OldFocus)
            Bot->SetFocus(OldFocus);
        Bot->Pawn->bRotateToDesired = 0;
    }
    UGoalObject::Deactivate();
}

BYTE UGOAL_TurnTo::UpdateSelf(FLOAT DeltaTime)
{
    APawn* P = Bot->Pawn;
    if (!P->bEnableTurn)
        return GS_PlanFailure;
    FLOAT Tolerance = 1024.f;
    if (!P->bRotateToDesired && P->bEnableAim && P->MaxAimYaw != 0.f)
        Tolerance = P->MaxAimYaw * 182.04445f;
    // the yaw difference as a signed 16-bit angle, its size as well: exactly half a turn stays -32768 and passes
    SWORD Delta = static_cast<SWORD>(P->Rotation.Yaw - P->DesiredRotation.Yaw);
    if (Delta < 0)
        Delta = static_cast<SWORD>(-Delta);
    return Delta < static_cast<INT>(Tolerance) ? GS_Success : GS_InProgress;
}

bool UGOAL_UseActor::ModifySquadActionInfo(INT& IconX, INT& IconY, FString& Info)
{
    IconX = 1;
    IconY = 7;
    Info = TEXT("Retrieving Bacta");
    return true;
}

void UGOAL_UseActor::OnActivate()
{
    AddGoal(new(GetOuter()) UGOAL_Goto(Other->GetAnchor(), 0.f));
    if (Bot->Pawn->Squad && Other->IsA(APickup::StaticClass()))
        Bot->Pawn->Squad->UpdateSquadActionInfo(Bot->Pawn);
}

BYTE UGOAL_UseActor::UpdateSelf(FLOAT DeltaTime)
{
    UsedBy(Other, Bot->Pawn);
    return GS_Success;
}

void UGOAL_WaitForEvent::OnActivate()
{
    Bot->WaitForEventGoal = this;
    Bot->HiddenTag = Event;
}

void UGOAL_WaitForEvent::Deactivate()
{
    if (Bot)
    {
        Bot->WaitForEventGoal = nullptr;
        Bot->HiddenTag = NAME_None;
    }
    UGoalObject::Deactivate();
}

BYTE UGOAL_WaitForLanding::UpdateSelf(FLOAT DeltaTime)
{
    if (!Bot->Pawn)
        return GS_PlanFailure;
    // 2
    return Bot->Pawn->Physics != 2 ? GS_Success : GS_InProgress;
}

BYTE UGOAL_WaitForScriptState::UpdateSelf(FLOAT DeltaTime)
{
    if (!Other || !Other->GetStateFrame())
        return GS_PlanFailure;
    if (State == NAME_Auto)
    {
        if (Other->GetStateFrame()->StateNode->StateFlags & STATE_Auto)
            return GS_Success;
    }
    else if (Other->IsInState(State))
    {
        return GS_Success;
    }
    return Other->bDeleteMe ? GS_PlanFailure : GS_InProgress;
}

BYTE UGOAL_WaitUntilNear::UpdateSelf(FLOAT DeltaTime)
{
    return DistanceSqr <= (Bot->Pawn->Location - Actor->Location).SizeSquared() ? GS_InProgress : GS_Success;
}

// ---------------------------------------------------------------------------------------------- moving, melee, turrets

void UGOAL_MoveAndRotate::OnActivate()
{
    if (bUseRotator)
        Bot->SetFocalRotation(Rotation);
    else
        Bot->SetFocalPoint(LookAt);
    Bot->Pawn->bRotateToDesired = bExact;
    Bot->Pawn->setMoveTimer((Location - Bot->Pawn->Location).Size());
}

void UGOAL_MoveAndRotate::Deactivate()
{
    if (Bot && Bot->Pawn)
        Bot->Pawn->bRotateToDesired = 0;
    UGoalObject::Deactivate();
}

BYTE UGOAL_MoveAndRotate::UpdateSelf(FLOAT DeltaTime)
{
    APawn* P = Bot->Pawn;
    if (!P->bEnableTurn)
        return GS_PlanFailure;
    const UBOOL bArrived = P->moveToward(Location, nullptr);
    FLOAT Tolerance = 1024.f;
    if (!P->bRotateToDesired && P->bEnableAim && P->MaxAimYaw != 0.f)
        Tolerance = P->MaxAimYaw * 182.04445f;
    // 16 bits throughout, as in UGOAL_TurnTo
    SWORD Delta = static_cast<SWORD>(P->Rotation.Yaw - P->DesiredRotation.Yaw);
    if (Delta < 0)
        Delta = static_cast<SWORD>(-Delta);
    if (static_cast<INT>(Tolerance) <= Delta || (!bArrived && Bot->MoveTimer >= -2.f))
        return GS_InProgress;
    Bot->Stop();
    return GS_Success;
}

void UGOAL_MeleeAttack::OnActivate()
{
    const FLOAT Range = Bot->Pawn->Weapon->MeleeRange;
    UGOAL_Follow* Follow = new(GetOuter()) UGOAL_Follow(Target, Range * 0.75f, Range);
    Follow->MatchSpeed = 0;
    AddGoal(Follow);
    CompletionTime = Bot->Level->TimeSeconds + MaxAttackTime;
    NextReachabilityCheckTime = Bot->Level->TimeSeconds + 1.f;
}

BYTE UGOAL_MeleeAttack::PreUpdate(FLOAT DeltaTime)
{
    if (!Target || Target->bDeleteMe)
        return GS_Success;
    if (Target->IsA(APawn::StaticClass()) && static_cast<APawn*>(Target)->Health <= 0.f)
        return GS_Success;
    APawn* P = Bot->Pawn;
    const FLOAT Now = Bot->Level->TimeSeconds;
    if (NextReachabilityCheckTime < Now)
    {
        NextReachabilityCheckTime = Now + 1.f;
        if (P->Weapon->MeleeRange * P->Weapon->MeleeRange < (Target->Location - P->Location).SizeSquared())
        {
            ANavigationPoint* Start = P->GetAnchor();
            ANavigationPoint* End = Target->GetAnchor();
            if (Start && End && Start != End && End->CollisionRadius < P->CollisionRadius)
                End = Bot->Level->GetReachableNeighbor(Start, End, P);
            if (!Bot->Level->Reachable(Start, End, P, 0))
                return GS_Success;
        }
    }
    // idle state 3 is berserk
    const FName Anim = P->CurrentIdleState == 3 ? NAME_BerserkAttack : NAME_MeleeAttack;
    const FVector Delta = Target->Location - P->Location;
    const FLOAT DistSq = Delta.SizeSquared();
    if (!NumAttacks || P->Weapon->MeleeRange * P->Weapon->MeleeRange < DistSq)
    {
        Bot->CanDodgeNow = 1;
    }
    else
    {
        Bot->CanDodgeNow = 0;
        // swings only while facing the target
        if ((P->Rotation.Vector() | Delta * appInvSqrt(DistSq)) > 0.5f && !P->IsPlayingAnim(Anim, NAME_Fire))
        {
            FPlayAnim Play;
            Play.Sequence = Anim;
            Play.Bone = NAME_Fire;
            Play.Channel = 3;
            // the xbox leaves these unset
            Play.bNoEvents = 0;
            Play.BlendRate = 0.f;
            P->PlayAnim(Play);
            NumAttacks--;
        }
    }
    if ((CompletionTime <= Bot->Level->TimeSeconds || !NumAttacks) && !P->IsPlayingAnim(Anim, NAME_Fire))
        return GS_Success;
    return GS_InProgress;
}

void UGOAL_ManTurret::OnActivate()
{
    static FName NAME_Resetting(TEXT("Resetting"), FNAME_Intrinsic);
    APawn* P = Bot->Pawn;
    Bot->ReserveNode(Turret->GetAnchor());
    P->bBlockActors = 0;
    P->bBlockPlayers = 0;
    if (P->SquadMarker)
        P->SquadMarker->bCanCancelAfterUnderway = 0;
    if (P->bCannotDie)
    {
        bWasGodMode = Bot->bGodMode;
        Bot->bGodMode = 1;
    }
    if (!Activate)
    {
        if (Turret->Gunner == P && !Turret->bResetTurret)
            Turret->GotoState(NAME_Resetting);
    }
    else if (!Turret->Gunner)
    {
        ReserveFor(Turret, P);
        if (!Turret->bResetTurret)
            Turret->GotoState(NAME_Resetting);
        Bot->EnableTurning(0, 1, 0);
    }
}

void UGOAL_ManTurret::Deactivate()
{
    if (APawn* P = Bot->Pawn)
    {
        if (!P->bIncapacitatedOnTurret)
        {
            P->bBlockActors = 1;
            P->bBlockPlayers = 1;
        }
        if (P->SquadMarker)
            P->SquadMarker->bCanCancelAfterUnderway = 1;
        Bot->ReserveNode(nullptr);
    }
    UGoalObject::Deactivate();
}

BYTE UGOAL_ManTurret::PreUpdate(FLOAT DeltaTime)
{
    APawn* P = Bot->Pawn;
    if (Activate && Turret->Gunner && Turret->Gunner != P)
        return GS_PlanFailure;
    if (!Turret->bResetTurret || InitiatedSequence)
        return GS_InProgress;
    const TCHAR* Sequence;
    if (!Activate)
    {
        // waits while others hold the spot, unless stuck on the turret
        if (Turret->GetAnchor()->referenceCount > 1 && !P->bIncapacitatedOnTurret)
            return GS_InProgress;
        P->SetBase(nullptr, FVector(0.f, 0.f, 1.f), 1);
        if (Turret->SitToUse)
            Sequence = P->bIncapacitatedOnTurret ? TEXT("TurretSitImmobile") : TEXT("TurretSitDismount");
        else
            Sequence = P->bIncapacitatedOnTurret ? TEXT("TurretStandImmobile") : TEXT("TurretStandDismount");
    }
    else
    {
        Bot->CanDodgeNow = 0;
        Bot->ReserveNode(nullptr);
        if (!Turret->NavPts.Num() || !Turret->NavPts[0])
            AddGoal(new(GetOuter()) UGOAL_TurnTo(Turret, 1));
        else
            AddGoal(new(GetOuter()) UGOAL_TurnTo(Turret->NavPts[0]->Rotation, 1));
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics(static_cast<BYTE>(12)));
        Sequence = Turret->SitToUse ? TEXT("TurretSitMount") : TEXT("TurretStandMount");
    }
    AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(Sequence, FNAME_Add), NAME_None, 0, 1e10f, 0, 3));
    InitiatedSequence = 1;
    return GS_InProgress;
}

BYTE UGOAL_ManTurret::UpdateSelf(FLOAT DeltaTime)
{
    if (!InitiatedSequence)
        return GS_InProgress;
    APawn* P = Bot->Pawn;
    UsedBy(Turret, P);
    if (P->bCannotDie)
        Bot->bGodMode = bWasGodMode;
    if (Activate)
    {
        Bot->EnableTurning(0, 0, 0);
    }
    else
    {
        Bot->Machine = nullptr;
        if (P->bIncapacitatedOnTurret)
            DieAgain(P);
    }
    return GS_Success;
}

// ---------------------------------------------------------------------------------------------- healing

void UGOAL_HealOther::Destroy()
{
    APawn* P = Bot ? Bot->Pawn : nullptr;
    // stance 5 tethers squad members away from the patient
    if (!GIsGarbageCollecting && P && P->Squad && Bot->PreventTether == Other && P->Squad->StanceType == 5)
        static_cast<ACTSquadNative*>(P->Squad)->SetupMemberTether(P, P->Squad->GetStanceParams());
    UGoalQueue::Destroy();
}

UBOOL UGOAL_HealOther::Replan()
{
    if (!Other || !Other->IsIncapacitated())
        return 0;
    Stage = 0;
    UGOAL_Follow* Follow = new(GetOuter()) UGOAL_Follow(Other, 120.f, 1);
    Follow->MaximumDistance = 300.f;
    AddGoal(Follow);
    APawn* P = Bot->Pawn;
    if (P->Squad)
        P->Squad->UpdateSquadActionInfo(P);
    if (Bot->PreventTether != Other && P->Squad && P->Squad->StanceType == 5)
    {
        USquadStance* Params = P->Squad->GetStanceParams();
        Bot->SetPreventTether(Other, Params->PreventRange, Params->PreventTetherOneWayOnly);
    }
    return 1;
}

void UGOAL_HealOther::Deactivate()
{
    static FName NAME_weaponAttach_L(TEXT("weaponAttach_L"), FNAME_Add);
    if (Bot && Bot->Pawn)
    {
        APawn* P = Bot->Pawn;
        if (bChangedCommandedEnemy && P->Squad && P->Squad->SquadLeader == Other)
            P->Squad->CommandedEnemy = nullptr;
        Bot->Crouch(0);
        DestroyAttachment(P, NAME_weaponAttach_L);
        Bot->SetFocus(P);
        Bot->CanDodgeNow = 1;
        // stopped before the heal started: the medic says it could not help
        if (Stage < 1 && P->Squad && Other && Other->SquadMarker && !Other->bBeingRevivedByPlayer && !Other->SquadMarker->bMarkerActive)
            P->Squad->AddVoiceLineWithTimeout(P, 0x55, Other, 2.f, 30.f);
        Bot->ExecutingCriticalGoal = 0;
    }
    UGoalObject::Deactivate();
}

bool UGOAL_HealOther::ModifySquadActionInfo(INT& IconX, INT& IconY, FString& Info)
{
    IconX = 1;
    IconY = 7;
    Info = TEXT("Reviving Ally");
    return true;
}

void UGOAL_HealOther::OnActivate()
{
    if (Other && Other->IsIncapacitated())
    {
        APawn* P = Bot->Pawn;
        BYTE Cue = Other->AssistingAllyCue;
        // cue 190 for the player while the squad is busy on a marker and sees the enemy
        if (Other->Controller->bIsPlayer && P->SquadMarker && P->Squad->bSquadSeesEnemy)
            Cue = 0xbe;
        P->Squad->AddVoiceLineWithTimeout(P, Cue, P->SquadMarker, 2.f, 4.f);
    }
    Replan();
}

BYTE UGOAL_HealOther::PreUpdate(FLOAT DeltaTime)
{
    if (!Other || Other->IsDead())
        return GS_PlanFailure;
    APawn* P = Bot->Pawn;
    if (!Other->IsIncapacitated() || (Other->bBeingRevivedByPlayer && !P->SquadMarker))
        return GS_Success;
    // whoever just downed the leader is the squad's target
    if (P->Squad && P->Squad->SquadLeader == Other && P->Level->TimeSeconds - P->LastHitLocalTime < 2.f && P->LastHitBy
        && P->LastHitBy->GetRelationTowards(P) == 0)
    {
        P->Squad->CommandedEnemy = P->LastHitBy;
        bChangedCommandedEnemy = 1;
    }
    return GS_InProgress;
}

BYTE UGOAL_HealOther::UpdateSelf(FLOAT DeltaTime)
{
    static FName NAME_HealImmobile(TEXT("HealImmobile"), FNAME_Intrinsic);
    static FName NAME_HealImmobileStart(TEXT("HealImmobileStart"), FNAME_Intrinsic);
    static FName NAME_HealImmobileLoop(TEXT("HealImmobileLoop"), FNAME_Intrinsic);
    static FName NAME_HealImmobileStop(TEXT("HealImmobileStop"), FNAME_Intrinsic);
    static FName NAME_weaponAttach_L(TEXT("weaponAttach_L"), FNAME_Intrinsic);
    static FName NAME_DeathCamera(TEXT("DeathCamera"), FNAME_Intrinsic);
    static FName NAME_root(TEXT("root"), FNAME_Intrinsic);
    APawn* P = Bot->Pawn;
    switch (Stage)
    {
    case 0:
    {
        Utility = 0.9f;
        Bot->ExecutingCriticalGoal = 1;
        Bot->Stop();
        Bot->EnableBotCombat(0);
        Bot->CanDodgeNow = 0;
        AMarkerReviveOther* Marker = Cast<AMarkerReviveOther>(Other->SquadMarker);
        Bot->EnableTurning(1, 1, 1);
        if (P->Location.Z - 5.f > Other->Location.Z)
            Bot->Crouch(1);
        if (P->SquadMarker == Marker && Marker->bMarkerActive)
            Marker->GotoState(NAME_Executed);
        // a player is faced by the camera bone
        const UBOOL bPlayer = Other->Controller && Other->Controller->bIsPlayer;
        const FVector Spot = Other->GetBoneLocation(bPlayer ? NAME_DeathCamera : NAME_root, 0);
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Spot, 1));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_HealImmobileStart, NAME_Fire, 0, 1e10f, 0, 3));
        // faithful: a marker that is not a revive marker is read through null
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_HealImmobileLoop, NAME_Fire, 1, Marker->Duration, 0, 3));
        UClass* Healer = Cast<UClass>(StaticLoadObject(UClass::StaticClass(), nullptr, TEXT("CTInventory.BactaHealerAttachment"), nullptr, LOAD_Unknown2, nullptr));
        SpawnAttachment(P, NAME_weaponAttach_L, Healer, nullptr);
        Stage++;
        return GS_InProgress;
    }
    case 1:
    {
        UClass* Zap = Cast<UClass>(StaticLoadObject(UClass::StaticClass(), nullptr, TEXT("CTEffects.BactaZap"), nullptr, LOAD_Unknown2, nullptr));
        SpawnAttachment(P, NAME_weaponAttach_L, Zap, nullptr);
        Revive(Other);
        // faithful: the goal succeeds below, so this subgoal never runs
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_HealImmobileStop, NAME_Fire, 0, 1e10f, 0, 3));
        Stage++;
        [[fallthrough]];
    }
    case 2:
        Bot->EnableTurning(1, 0, 0);
        Stage++;
        return GS_Success;
    default:
        return GS_InProgress;
    }
}

// ------------------------------------------------------------------------------------------------ GotoCautious

// 0x00223fc8. cost so far over the link: free combat nodes at 0.3 of the distance, usable cover at 0.1.
static INT CoverLinkCost(ANavigationPoint* Node, UReachSpec* Spec)
{
    const INT StartCost = Spec->Start->cost;
    if (Node->bCombatNode && Node->referenceCount < 2)
        return static_cast<INT>(StartCost + Spec->Distance * 0.3);
    if (Node->IsA(ACoverPoint::StaticClass()) && Node->IsNodeFree() && static_cast<ACoverPoint*>(Node)->IsValidAlongPath())
        return static_cast<INT>(static_cast<FLOAT>(StartCost) + static_cast<FLOAT>(Spec->Distance) * 0.1f);
    return StartCost + Spec->Distance;
}

// 0x002242f5. FPathHeap::Add with the cost above.
static void AddCoverWeighted(FPathHeap& Heap, ANavigationPoint* Node, UReachSpec* Spec)
{
    if (Node->PathSession == FPathHeap::Session)
    {
        const INT NewCost = Node->ExtraCost + CoverLinkCost(Node, Spec);
        if (Node->cost <= NewCost)
            return;
        Node->cost = NewCost;
        Node->prevLink = Spec;
        if (Node->bOpen)
        {
            Heap.Update(Node);
            return;
        }
    }
    else
    {
        Node->PathSession = FPathHeap::Session;
        const FLOAT ToGoal = (Node->Location - Heap.Goal->Location).Size();
        Node->bOpen = 1;
        Node->FutureCost = static_cast<INT>(static_cast<FLOAT>(Heap.Goal->ExtraCost) + ToGoal);
        Node->prevLink = Spec;
        Node->cost = Spec ? Node->ExtraCost + CoverLinkCost(Node, Spec) : 0;
    }
    Heap.Push(Node);
}

// 0x00224461. APawn::FindPath's search with those costs; links are in order end to start.
static FLOAT SearchCoverWeighted(APawn* P, ANavigationPoint* Start, ANavigationPoint* End, TArray<UReachSpec*>& Path, UBOOL bIgnoreBlocked)
{
    static FPathHeap Heap;
    Path.Empty(0x32);
    if (Start == End)
        return 0.f;
    Heap.Start(End);
    AddCoverWeighted(Heap, Start, nullptr);
    INT Explored = 0;
    while (Heap.Nodes.Num())
    {
        ANavigationPoint* Node = Heap.Pop();
        Explored++;
        if (Node == End)
        {
            ANavigationPoint* Cur = End;
            while (Cur->prevLink)
            {
                Path.AddItem(Cur->prevLink);
                Cur = Cur->prevLink->Start;
                if (Cur == Start)
                    break;
            }
            GPathBuilder.Stats.NoteFound(Explored, Path.Num());
            Heap.Nodes.Empty(Heap.Nodes.Num());
            return static_cast<FLOAT>(End->cost);
        }
        for (INT i = 0; i < Node->PathList.Num(); i++)
        {
            UReachSpec* Spec = Node->PathList[i];
            if (Node->prevLink && Node->prevLink->Start == Spec->End)
                continue;
            if (Spec->End->bBlocked && !(Spec->End == End && bIgnoreBlocked))
                continue;
            if (Spec->CanPawnTravelLink(P))
                AddCoverWeighted(Heap, Spec->End, Spec);
        }
        GPathBuilder.Stats.NoteOpenSize(Heap.Nodes.Num());
    }
    return -1.f;
}

// 0x0022463f. the path's real length, -1 for none.
static FLOAT CoverWeightedPath(APawn* P, ANavigationPoint* Start, ANavigationPoint* End, TArray<UReachSpec*>& Path)
{
    if (!(SearchCoverWeighted(P, Start, End, Path, 0) >= 0.f))
        return -1.f;
    FLOAT Length = 0.f;
    for (INT i = 0; i < Path.Num(); i++)
        Length += static_cast<FLOAT>(Path[i]->Distance);
    return Length;
}

UBOOL UGOAL_GotoCautious::Replan()
{
    CoverPts.Empty();
    Index = 0;
    ANavigationPoint* Anchor = Bot->Pawn->GetAnchor();
    if (!Goal)
        Goal = Bot->Level->FindBestEndAnchor(Bot->Pawn, Destination, Anchor);
    if (AActor* Objective = Bot->Pawn->Squad->GetFutureObjective())
        Bot->Level->CalculateCostsToGoal(Objective->GetAnchor());
    if (Anchor && Goal)
    {
        TArray<UReachSpec*> Path;
        const FLOAT Length = CoverWeightedPath(Bot->Pawn, Anchor, Goal, Path);
        for (INT i = Path.Num() - 1; i >= 0; i--)
        {
            ANavigationPoint* Node = Path[i]->End;
            const UBOOL bCover = Node->IsA(ACoverPoint::StaticClass()) ? static_cast<ACoverPoint*>(Node)->IsValidAlongPath() : Node->bCombatNode;
            if (bCover)
                CoverPts.AddItem(Node);
        }
        if (Length >= 0.f)
            return 1;
    }
    Status = GS_PlanFailure;
    return 0;
}

// pc (ctgame 0x1002f510): as Goto's.
void UGOAL_GotoCautious::Deactivate()
{
    Bot->MoveTarget = nullptr;
    Bot->Stop();
    UGoalObject::Deactivate();
}

BYTE UGOAL_GotoCautious::PreUpdate(FLOAT DeltaTime)
{
    if (!Goal)
        return GS_PlanFailure;
    if (ToleranceSquared <= 0.f || ToleranceSquared <= (Bot->Pawn->Location - ToleranceCheckLocation).SizeSquared())
        return GS_InProgress;
    Bot->Stop();
    Clear();
    return GS_Success;
}

BYTE UGOAL_GotoCautious::UpdateSelf(FLOAT DeltaTime)
{
    if (CoverPts.Num() < Index)
        return GS_Success;
    if (Index < CoverPts.Num())
    {
        // only one bot at a time runs for cover
        if (UGOAL_GotoSpecial::LiveCount > 1)
        {
            AddGoal(new(GetOuter()) UGOAL_Sleep(0.25f));
            return GS_InProgress;
        }
        ANavigationPoint* Node = CoverPts[Index];
        if (Node->IsNodeFree() && (Bot->Pawn->Location - Node->Location).SizeSquared() > 90000.f)
        {
            Bot->ReserveNode(Node);
            AddGoal(new(GetOuter()) UGOAL_GotoSpecial(Node, 0));
            AddGoal(new(GetOuter()) UGOAL_Sleep(1.4f, 1.8f));
        }
    }
    else
    {
        Bot->Crouch(0);
        AddGoal(new(GetOuter()) UGOAL_Goto(Goal, appSqrt(ToleranceSquared)));
    }
    Index++;
    return GS_InProgress;
}

// ------------------------------------------------------------------------------------------------- GotoSpecial

INT UGOAL_GotoSpecial::LiveCount = 0;

void UGOAL_GotoSpecial::Destroy()
{
    LiveCount--;
    UGoalQueue::Destroy();
}

UBOOL UGOAL_GotoSpecial::Replan()
{
    static FName NAME_SlowDownCrouch(TEXT("SlowDownCrouch"), FNAME_Intrinsic);
    static FName NAME_SlowDownStand(TEXT("SlowDownStand"), FNAME_Intrinsic);
    if (!Goal)
        return 0;
    APawn* P = Bot->Pawn;
    if ((Goal->Location - P->Location).SizeSquared() < 250000.f)
    {
        AddGoal(new(GetOuter()) UGOAL_Goto(Goal, Tolerance));
    }
    else
    {
        const FName SlowDown = bEndInCrouch ? NAME_SlowDownCrouch : NAME_SlowDownStand;
        Bot->bCanDecelerate = 0;
        Bot->Run(1);
        AddGoal(new(GetOuter()) UGOAL_Goto(Goal, Tolerance + P->GetAnimRootTranslation(SlowDown).Size()));
        if (bEndInCrouch)
            AddGoal(new(GetOuter()) UGOAL_Crouch(1));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(SlowDown, NAME_None, 0, 1e10f, 0, 3));
    }
    if (bEndInCrouch)
        AddGoal(new(GetOuter()) UGOAL_Crouch(1));
    if (bKnockoverCover)
    {
        static FName NAME_MSknockOver(TEXT("MSknockOver"), FNAME_Intrinsic);
        AKnockoverProp* Prop = static_cast<AKnockoverProp*>(static_cast<ACoverPoint*>(Goal)->CoverProvider);
        if (!Prop)
            return 1;
        if (!Prop->KnockedOver)
        {
            AddGoal(new(GetOuter()) UGOAL_TurnTo(Goal->Rotation, 0));
            AddGoal(new(GetOuter()) UGOAL_PlayAnim(Prop->KnockoverAnim, NAME_None, 0, 1e10f, 0, 3));
            Bot->GestureGoals->Clear();
            Bot->SetGestureSuite(0);
            Bot->GestureGoals->AddGoal(new(GetOuter()) UGOAL_WaitForEvent(NAME_MSknockOver));
            Bot->GestureGoals->AddGoal(new(GetOuter()) UGOAL_Trigger(Prop));
        }
        else
        {
            // the prop is down already: go to where the knockover animation would have ended
            const FVector Root = P->GetAnimRootTranslation(Prop->KnockoverAnim);
            const FLOAT Sin = GMath.SinTab(Goal->Rotation.Yaw);
            const FLOAT Cos = GMath.CosTab(Goal->Rotation.Yaw);
            const FVector End(Goal->Location.X + Root.X * Cos - Root.Y * Sin, Goal->Location.Y + Root.X * Sin + Root.Y * Cos, Goal->Location.Z + Root.Z);
            AddGoal(new(GetOuter()) UGOAL_GotoPointBlind(End, 0.f, 1));
        }
    }
    else if (bBackToWall)
    {
        const FVector Dir = Goal->Rotation.Vector().SafeNormal();
        const FLOAT Dist = static_cast<ACoverPoint*>(Goal)->DistanceToCover - P->CollisionRadius;
        AddGoal(new(GetOuter()) UGOAL_MoveAndRotate(Goal->Location + Dir * Dist, Goal->Location - Dir * 100000.f, 1));
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics(static_cast<BYTE>(9), static_cast<UBOOL>(0)));
    }
    else if (Goal->bCoverPoint)
    {
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Goal->Rotation, 0));
    }
    return 1;
}

void UGOAL_GotoSpecial::Deactivate()
{
    if (bReleaseNodeOnFinish)
        Bot->ReserveNode(nullptr);
    Bot->FullStop();
    Bot->bCanDecelerate = 1;
    UGoalObject::Deactivate();
}

void UGOAL_GotoSpecial::OnActivate()
{
    Bot->Crouch(0);
    if (Bot->ReservedNode != Goal)
    {
        if (Goal->bCoverPoint && Goal->referenceCount != 0)
        {
            Goal = nullptr;
            return;
        }
        Bot->ReserveNode(Goal);
    }
    if (Goal->bCoverPoint)
    {
        ACoverPoint* Cover = static_cast<ACoverPoint*>(Goal);
        AActor* Provider = Cover->CoverProvider;
        if (Provider && !Provider->bDeleteMe && Provider->IsA(AKnockoverProp::StaticClass()))
            bKnockoverCover = 1;
        else if (Cover->CanCornerLeft || Cover->CanCornerRight)
            bBackToWall = 1;
        else
            bEndInCrouch = Cover->StrafeDistLeft < 64.f && Cover->StrafeDistRight < 64.f;
    }
    else if (Goal->bCombatNode)
    {
        if (Bot->Pawn->Squad)
            SetCombatRole(Bot->Pawn->Squad, Bot->Pawn, 1);
        if (Bot->PickCombatRole() == 2)
            bEndInCrouch = 1;
    }
    Replan();
}
