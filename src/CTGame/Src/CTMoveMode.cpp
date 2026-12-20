#include "CTGamePrivate.h"

using namespace CTGame;

// ---------------------------------------------------------------------------------------------- shared by the modes

namespace
{
    // 0x002260eb. the bot's cover still protects from the enemy.
    UBOOL CoverStillValid(UStateAbstractAttack* State)
    {
        ACoverPoint* Cover = State->Bot->GetReservedCover();
        if (!Cover || Cover->referenceCount > 1)
            return 0;
        const APawn* P = State->Bot->Pawn;
        const FLOAT DX = P->Location.X - Cover->Location.X;
        const FLOAT DY = P->Location.Y - Cover->Location.Y;
        if (Cover->CollisionRadius * Cover->CollisionRadius <= DY * DY + DX * DX)
            return 0;
        return Cover->IsValidForTarget(State->Bot->Enemy->Location);
    }

    // 0x00225840. gives the cover up.
    void LeaveCover(UStateAbstractAttack* State)
    {
        State->Bot->ReserveNode(nullptr);
        State->ClearGoals();
        State->Bot->CanDodgeNow = 1;
    }

    // a grenade off a combat node that allows one, when other enemies are about. shared by 0x0022617b and 0x002262f7.
    void TryCoverGrenade(UStateAbstractAttack* State, ANavigationPoint* Node)
    {
        ACTBot* Bot = State->Bot;
        if (!Node->bUseGrenades || !Bot->bAutoGrenade || Node->bThrownGrenade || !Bot->Enemy || Bot->Situation->EnemiesICanDetect <= 1)
            return;
        // the squad near the enemy keeps the grenade back
        if (Bot->Pawn->Squad && !Bot->Pawn->Squad->IsClearOfPoint(Bot->Enemy->Location))
            return;
        Node->bThrownGrenade = 1;
        State->AddGoal(new(Bot->GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
        State->AddGoal(new(Bot->GetOuter()) UGOAL_ThrowGrenade(nullptr, NAME_ThrowGrenade));
    }
}

// ---------------------------------------------------------------------------------------------- the modes

class FMoveModeStandStill : public FMoveMode
{
public:
    // 0x002176ee
    void Begin(UStateAbstractAttack* State) override { State->Bot->Stop(); }
    const TCHAR* GetName() const override { return TEXT("StandStill"); }
    INT GetId() const override { return 1; }
};

class FMoveModeCircleStrafe : public FMoveMode
{
public:
    // 0x00225959
    void Update(UStateAbstractAttack* State, FLOAT DeltaTime) override
    {
        State->Bot->MoveWithinRangeOfPoint(State->Bot->Enemy->Location, State->ReadyDistance, State->SafeDistance + 1.f);
    }
    const TCHAR* GetName() const override { return TEXT("CircleStrafe"); }
    INT GetId() const override { return 4; }
};

class FMoveModeKeepDistance : public FMoveMode
{
public:
    // 0x002257cf
    void Update(UStateAbstractAttack* State, FLOAT DeltaTime) override
    {
        State->Bot->MoveWithinRangeOf(State->Bot->Enemy, State->ReadyDistance, State->SafeDistance, 0);
    }
    const TCHAR* GetName() const override { return TEXT("KeepDistance"); }
    INT GetId() const override { return 2; }
};

class FMoveModeFollow : public FMoveMode
{
public:
    // 0x00225f8e
    void Activate(UStateAbstractAttack* State) override
    {
        if (!State->FollowEnemyGoal)
        {
            State->FollowEnemyGoal = new(State->Bot->GetOuter()) UGOAL_Follow(State->Bot->Enemy, 50.f, 100);
            State->FollowEnemyGoal->Bot = State->Bot;
            State->FollowEnemyGoal->TopLevel = 1;
        }
        else
        {
            State->FollowEnemyGoal->Clear();
        }
        State->Bot->Run(1);
    }
    // 0x002257f5
    UBOOL IsValid(UStateAbstractAttack* State) const override
    {
        return !(!State->FollowEnemyGoal || (State->CanSeeEnemy && State->DistToEnemy <= State->ReadyDistance));
    }
    // 0x0022581a
    UBOOL CanChange(UStateAbstractAttack* State) const override { return !State->Bot->ExecutingCriticalGoal; }
    // 0x002259a3
    void Update(UStateAbstractAttack* State, FLOAT DeltaTime) override
    {
        if (State->FollowEnemyGoal)
            State->FollowEnemyGoal->Update(DeltaTime);
    }
    const TCHAR* GetName() const override { return TEXT("Follow"); }
    INT GetId() const override { return 0x800; }
};

class FMoveModeSnipe : public FMoveMode
{
public:
    // 0x0022617b
    void Begin(UStateAbstractAttack* State) override
    {
        ACTBot* Bot = State->Bot;
        if (!State->InOffensiveMode)
        {
            Bot->Pawn->bWantsToCrouch = 1;
            return;
        }
        Bot->Pawn->bWantsToCrouch = 0;
        State->AddGoal(new(Bot->GetOuter()) UGOAL_Sleep(0.5f));
        if (ACoverPoint* Cover = Bot->GetReservedCover())
            TryCoverGrenade(State, Cover);
    }
    // 0x00225864
    void Activate(UStateAbstractAttack* State) override { State->FinishedMovement = 1; }
    // 0x0022586f
    void Deactivate(UStateAbstractAttack* State) override { LeaveCover(State); }
    UBOOL IsValid(UStateAbstractAttack* State) const override { return CoverStillValid(State); }
    // 0x00225874
    void Update(UStateAbstractAttack* State, FLOAT DeltaTime) override
    {
        State->Bot->EnableTurning(1, 1, 0);
        State->Bot->Stop();
    }
    const TCHAR* GetName() const override { return TEXT("Snipe"); }
    INT GetId() const override { return 0x200; }
};

class FMoveModeAmbush : public FMoveMode
{
public:
    // 0x002266a2. out of the cover by a lean, a step or a walk along it.
    void Begin(UStateAbstractAttack* State) override
    {
        ACTBot* Bot = State->Bot;
        ACoverPoint* Cover = Bot->GetReservedCover();
        APawn* P = Bot->Pawn;
        if (!Cover)
        {
            State->ForceMoveModeDecision = 1;
            return;
        }
        Bot->Run(1);
        Bot->CanDodgeNow = 0;
        if (!State->InOffensiveMode)
        {
            // on the defensive it only goes back to the cover
            Bot->EnableTurning(1, 1, 0);
            State->MoveModePosition = Cover->Location;
            return;
        }
        // the cover's side axis
        const FVector Side(Cover->LookDir.Z * 0.f - Cover->LookDir.Y, Cover->LookDir.X - Cover->LookDir.Z * 0.f, Cover->LookDir.Y * 0.f - Cover->LookDir.X * 0.f);
        const FLOAT DoubleRadius = P->CollisionRadius * 2.f;
        const UBOOL bWalkRight = DoubleRadius < Cover->StrafeDistRight;
        const UBOOL bWalkLeft = DoubleRadius < Cover->StrafeDistLeft;
        const FLOAT StepDist = P->StepDistance + P->CollisionRadius;
        const UBOOL bStepRight = P->bCanSideStep && StepDist < Cover->StrafeDistRight;
        const UBOOL bStepLeft = P->bCanSideStep && StepDist < Cover->StrafeDistLeft;
        const UBOOL bCoin = appRand() * (1.f / 32767.f) > 0.5f;

        if (Cover->CanLeanLeft && (!Cover->CanLeanRight || bCoin))
        {
            State->MoveModePosition = Cover->Location;
            Bot->DoLean(3, nullptr);
        }
        else if (Cover->CanLeanRight && (!Cover->CanLeanLeft || !bCoin))
        {
            State->MoveModePosition = Cover->Location;
            Bot->DoLean(4, nullptr);
        }

        if (bStepLeft && (!bStepRight || bCoin))
        {
            State->MoveModePosition = Cover->Location - Side * P->StepDistance;
            Bot->DoStep(3, 1, nullptr);
        }
        else if (bStepRight && (!bStepLeft || !bCoin))
        {
            State->MoveModePosition = Cover->Location + Side * P->StepDistance;
            Bot->DoStep(4, 1, nullptr);
        }
        else if (bWalkRight && (!bWalkLeft || !bCoin))
        {
            Bot->EnableTurning(1, 1, 0);
            State->MoveModePosition = Cover->Location + Side * Cover->StrafeDistRight;
        }
        else if (bWalkLeft && (!bWalkRight || bCoin))
        {
            Bot->EnableTurning(1, 1, 0);
            State->MoveModePosition = Cover->Location - Side * Cover->StrafeDistLeft;
        }

        FCheckResult Hit(1.f);
        Bot->XLevel->SingleLineCheck(Hit, P, State->MoveModePosition, Cover->Location, 0x286, FVector(0.f, 0.f, 0.f));
        if (Hit.Actor)
        {
            State->ForceMoveModeDecision = 1;
            GLog->Logf(TEXT("Illegal StrafeDirection/StrafeDist combination on CoverPoint %s"), Cover->GetName());
        }
    }
    // 0x00225893
    UBOOL CanShoot(UStateAbstractAttack* State) const override { return State->FinishedMovement; }
    // 0x00225840
    void Deactivate(UStateAbstractAttack* State) override { LeaveCover(State); }
    UBOOL IsValid(UStateAbstractAttack* State) const override { return CoverStillValid(State); }
    // 0x002258a3
    void Update(UStateAbstractAttack* State, FLOAT DeltaTime) override
    {
        State->Bot->EnableTurning(1, 1, 0);
        State->Bot->Run(0);
        State->FinishedMovement = State->Bot->Pawn->moveToward(State->MoveModePosition, nullptr) ? 1 : 0;
    }
    const TCHAR* GetName() const override { return TEXT("Ambush"); }
    INT GetId() const override { return 0x1000; }
};

class FMoveModeDodgeLR : public FMoveMode
{
public:
    // 0x00225b27. a dodge along the side axis where there is room.
    void Begin(UStateAbstractAttack* State) override
    {
        ACTBot* Bot = State->Bot;
        APawn* P = Bot->Pawn;
        const FLOAT RightDist = P->GetAnimRootTranslation(NAME_DodgeRight).Size();
        const FLOAT LeftDist = P->GetAnimRootTranslation(NAME_DodgeLeft).Size();
        const FVector ToEnemy = (Bot->Enemy->Location - P->Location).SafeNormal();
        const FVector Side = FVector(ToEnemy.Z * 0.f - ToEnemy.Y, ToEnemy.X - ToEnemy.Z * 0.f, 0.f).SafeNormal();
        const FVector RightPos = P->Location + Side * RightDist;
        const FVector LeftPos = P->Location - Side * LeftDist;
        UBOOL bRight = Bot->CanMoveTo(RightPos, nullptr);
        UBOOL bLeft = Bot->CanMoveTo(LeftPos, nullptr);
        INT Dir;
        if (bRight)
        {
            if (bLeft && P->Squad)
            {
                bRight = !P->Squad->LineCrossesMemberFire(P->Location, RightPos, P);
                bLeft = !P->Squad->LineCrossesMemberFire(P->Location, LeftPos, P);
            }
        }
        if (bRight)
        {
            Dir = (!bLeft || 0.5f > appRand() * (1.f / 32767.f)) ? 4 : 3;
        }
        else
        {
            if (!bLeft)
                return;
            Dir = 3;
        }
        Bot->EnableTurning(1, 1, 0);
        State->AddGoal(new(Bot->GetOuter()) UGOAL_TurnTo(Bot->Enemy, 1));
        Bot->DoDodge(Dir, nullptr);
    }
    // 0x0022598f. when the goals have run out.
    UBOOL CanChange(UStateAbstractAttack* State) const override { return !State->Goals->Head; }
    const TCHAR* GetName() const override { return TEXT("DodgeLR"); }
    INT GetId() const override { return 0x20; }
};

class FMoveModeStack : public FMoveMode
{
public:
    // 0x002259d2. the point behind the squad member holding the combat role 2.
    void Begin(UStateAbstractAttack* State) override
    {
        ACTBot* Bot = State->Bot;
        ANavigationPoint* Node = Bot->GetReservedCombatNode();
        APawn* P = Bot->Pawn;
        if (!Node)
            State->ForceMoveModeDecision = 1;
        INT Role;
        if (!P->Squad || (Role = P->Squad->GetCombatRole(P)) == 2)
        {
            Bot->Crouch(1);
        }
        else
        {
            if (Role != 3)
                Role = P->Squad ? P->Squad->AssignStackingRole(P) : Bot->PickCombatRole();
            if (Role == 2)
            {
                Bot->Crouch(1);
            }
            else if (Role == 3)
            {
                Bot->Crouch(0);
                APawn* Leader = P->Squad->GetMemberWithCombatRole(2);
                Node = Bot->GetReservedCombatNode();
                if (Leader)
                {
                    const FVector Behind = Leader->Rotation.Vector() * (Leader->CollisionRadius * 2.3f);
                    State->MoveModePosition = Node->Location - Behind;
                    return;
                }
            }
        }
        State->MoveModePosition = Node->Location;
    }
    // 0x002262f7
    void Update(UStateAbstractAttack* State, FLOAT DeltaTime) override
    {
        ACTBot* Bot = State->Bot;
        Bot->EnableTurning(1, 1, 0);
        Bot->Run(0);
        if (!Bot->Pawn->Squad || Bot->Pawn->Squad->GetCombatRole(Bot->Pawn) != 3)
            return;
        Bot->Crouch(0);
        if (APawn* Leader = Bot->Pawn->Squad->GetMemberWithCombatRole(2))
        {
            // faithful: the node's direction is taken from the leader here, as the Xbox does
            State->MoveModePosition = Leader->Location - Leader->Rotation.Vector() * (Leader->CollisionRadius * 2.3f);
        }
        State->FinishedMovement = Bot->Pawn->moveToward(State->MoveModePosition, nullptr) ? 1 : 0;
        if (State->FinishedMovement)
        {
            if (ANavigationPoint* Node = Bot->GetReservedCombatNode())
                TryCoverGrenade(State, Node);
        }
    }
    const TCHAR* GetName() const override { return TEXT("Stack"); }
    INT GetId() const override { return 0x10000; }
};

class FMoveModeCorner : public FMoveMode
{
public:
    // 0x002258e7
    void Begin(UStateAbstractAttack* State) override
    {
        ACTBot* Bot = State->Bot;
        if (Bot->GetReservedCover())
        {
            Bot->Run(1);
            if (!Bot->DoCornerShot(7, nullptr) && !State->InOffensiveMode)
                return;
        }
        State->ForceMoveModeDecision = 1;
    }
    // 0x002264fd. against the wall, facing out of the cover.
    void Activate(UStateAbstractAttack* State) override
    {
        ACTBot* Bot = State->Bot;
        Bot->CanDodgeNow = 0;
        ACoverPoint* Cover = Bot->GetReservedCover();
        const FVector Dir = Cover->Rotation.Vector().SafeNormal();
        const FLOAT Dist = Cover->DistanceToCover - Bot->Pawn->CollisionRadius;
        State->MoveModePosition = Cover->Location + Dir * Dist;
        State->AddGoal(new(Bot->GetOuter()) UGOAL_ChangeAimTurn(Bot->Enemy, 0, 0, 0, 0));
        State->AddGoal(new(Bot->GetOuter()) UGOAL_ChangePhysics((BYTE)9, 1));
    }
    // 0x00225af6
    void Deactivate(UStateAbstractAttack* State) override
    {
        LeaveCover(State);
        State->Bot->CanDodgeNow = 1;
        State->Bot->SetPawnIdle(2);
        State->Bot->EnableTurning(1, 1, 0);
    }
    UBOOL IsValid(UStateAbstractAttack* State) const override { return CoverStillValid(State); }
    const TCHAR* GetName() const override { return TEXT("Corner"); }
    INT GetId() const override { return 0x20000; }
};

class FMoveModeMeleeAttack : public FMoveMode
{
public:
    // 0x00070cb0
    UBOOL CanShoot(UStateAbstractAttack* State) const override { return 0; }
    // 0x00225ff6
    void Activate(UStateAbstractAttack* State) override
    {
        ACTBot* Bot = State->Bot;
        AActor* Enemy = Bot->Enemy;
        FLOAT Range = 100.f;
        if (Bot->Pawn->Weapon)
            Range = Bot->Pawn->Weapon->MeleeRange;
        if (Enemy->IsA(ACTPawn::StaticClass()))
        {
            State->AddGoal(new(Bot->GetOuter()) UGOAL_Follow(Enemy, Range, 1));
            State->AddGoal(new(Bot->GetOuter()) UGOAL_FinishingMove(static_cast<ACTPawn*>(Enemy)));
        }
        else
        {
            State->AddGoal(new(Bot->GetOuter()) UGOAL_MeleeAttack(Enemy, 2, 5.f));
        }
        Bot->Run(1);
    }
    // 0x00225831
    void Deactivate(UStateAbstractAttack* State) override { State->ClearGoals(); }
    // 0x002259be. while it has goals.
    UBOOL IsValid(UStateAbstractAttack* State) const override { return State->Goals->Head != nullptr; }
    const TCHAR* GetName() const override { return TEXT("MeleeAttack"); }
    INT GetId() const override { return 0x100; }
};

FMoveMode* GetMoveMode(INT Id)
{
    static FMoveModeStandStill StandStill;
    static FMoveModeKeepDistance KeepDistance;
    static FMoveModeCircleStrafe CircleStrafe;
    static FMoveModeDodgeLR DodgeLR;
    static FMoveModeMeleeAttack MeleeAttack;
    static FMoveModeSnipe Snipe;
    static FMoveModeFollow Follow;
    static FMoveModeAmbush Ambush;
    static FMoveModeStack Stack;
    static FMoveModeCorner Corner;
    switch (Id)
    {
    case 1: return &StandStill;
    case 2: return &KeepDistance;
    case 4: return &CircleStrafe;
    case 0x20: return &DodgeLR;
    case 0x100: return &MeleeAttack;
    case 0x200: return &Snipe;
    case 0x800: return &Follow;
    case 0x1000: return &Ambush;
    case 0x10000: return &Stack;
    case 0x20000: return &Corner;
    }
    return nullptr;
}

// ---------------------------------------------------------------------------------------------- UStateAbstractAttack

void UStateAbstractAttack::SetMoveMode(INT Id)
{
    INT OldId = 0;
    if (CurMoveMode)
    {
        OldId = CurMoveMode->GetId();
        CurMoveMode->Unknown08(this);
    }
    if (OldId == Id)
        return;
    if (CurMoveMode)
        CurMoveMode->Deactivate(this);
    Bot->ExecutingCriticalGoal = 0;
    if (Bot->Enemy)
        Bot->SetFocus(Bot->Enemy);
    CurMoveMode = GetMoveMode(Id);
    if (CurMoveMode)
        CurMoveMode->Activate(this);
    MoveModeBegun = 0;
}

void UStateAbstractAttack::ClearMoveMode()
{
    if (CurMoveMode)
    {
        CurMoveMode->Unknown08(this);
        CurMoveMode->Deactivate(this);
        CurMoveMode = nullptr;
    }
    Bot->ExecutingCriticalGoal = 0;
}

void UStateAbstractAttack::EnterDefensiveMode()
{
    InOffensiveMode = 0;
    MoveModeBegun = 0;
    Bot->StopShooting();
    ForceMoveModeDecision = 1;
    NextToggleAttackTime = Bot->Level->TimeSeconds + 2.f;
}

void UStateAbstractAttack::EnterOffensiveMode()
{
    InOffensiveMode = 1;
    ForceMoveModeDecision = 1;
    MoveModeBegun = 0;
    NextToggleAttackTime = Bot->Level->TimeSeconds + 5.f;
}

void UStateAbstractAttack::UpdateOffensiveMode()
{
    const FLOAT Time = Bot->Level->TimeSeconds;
    if (!InOffensiveMode)
    {
        if (NextToggleAttackTime <= Time && Time != NextToggleAttackTime)
            EnterOffensiveMode();
    }
    else if (NextToggleAttackTime <= Time && Time != NextToggleAttackTime)
    {
        EnterDefensiveMode();
    }
}

void UStateAbstractAttack::UpdateEnemyInfo()
{
    AActor* Enemy = Bot->Enemy;
    DirToEnemy = Enemy->Location - Bot->Pawn->Location;
    const FLOAT DistSq = DirToEnemy.SizeSquared();
    FLOAT Dist = 0.f;
    if (DistSq != 0.f)
    {
        DirToEnemy = DirToEnemy * (1.f / appSqrt(DistSq));
        Dist = appSqrt(DistSq);
    }
    DistToEnemy = Dist - Enemy->CollisionRadius;
    CanSeeEnemy = Bot->LineOfSightTo(Enemy, 0) ? 1 : 0;
    if (!Bot->bEnemyIsPawn)
    {
        FallBackFromEnemy = 0;
    }
    else
    {
        // a healthy pawn doesn't fall back unless its squad does
        APawn* EnemyPawn = static_cast<APawn*>(Enemy);
        FallBackFromEnemy = !(!EnemyPawn->bSquadShouldFallBack && Bot->Pawn->HealthLevel > 1);
    }
    if (CanSeeEnemy)
        Bot->LastTimeEnemySeen = Bot->Level->TimeSeconds;
}

void UStateAbstractAttack::DebugOutputSelf(FOutputDevice& Ar)
{
    if (CurMoveMode)
        Ar.Logf(TEXT("MoveMode: %s\n"), CurMoveMode->GetName());
    Ar.Logf(TEXT("InOffensiveMode: %d\n"), (INT)InOffensiveMode);
    Ar.Logf(TEXT("Can See Enemy: %d\n"), (INT)CanSeeEnemy);
}

UBOOL UStateAbstractAttack::OnActivate()
{
    Bot->SetBestEnemy();
    Bot->InAttackState = 1;
    Bot->SetFocus(Bot->Enemy);
    Bot->SetPawnIdle(2);
    Bot->EnableTurning(1, 1, 0);
    return 1;
}

UBOOL UStateAbstractAttack::OnShutdown()
{
    if (Bot->Enemy && Bot->Enemy->IsValidEnemy())
        Bot->Enemy->PostStimulusToIndividual(4, Bot);
    if (CurMoveMode)
        ClearMoveMode();
    Bot->StopShooting();
    Bot->SetEnemy(nullptr);
    return 1;
}

FLOAT UStateAbstractAttack::EstimateUtility(ACTBot* InBot, const ULocalSituation* InSituation)
{
    // a pawn on a turret or a turret itself leaves this to the turret states
    if (!InSituation->BestTarget || !InSituation->BestTarget->IsValidEnemy())
        return 0.f;
    if (!IsActive() && !InBot->IsSquadInCombat())
        return 0.f;
    APawn* P = Bot->Pawn;
    if (!P->Weapon && !P->IsA(ATurret::StaticClass()))
        return 0.f;
    AActor* Target = InBot->GetBestEnemy();
    if (FollowEnemyGoal && FollowEnemyGoal->FollowTarget != Target)
    {
        FollowEnemyGoal->Clear();
        FollowEnemyGoal->FollowTarget = Target;
    }
    return 0.6f;
}

// ---------------------------------------------------------------------------------------------- ACTBot

INT ACTBot::MoveWithinRange(const FVector& Dest, const FVector& Unused, FLOAT MinDist, FLOAT MaxDist, UBOOL bUnused)
{
    Pawn->DestinationOffset = MinDist;
    Pawn->moveToward(Dest, nullptr);
    // faithful: the Y difference is the pawn's own, so it is always zero
    const FLOAT DX = Dest.X - Pawn->Location.X;
    const FLOAT DZ = Dest.Z - Pawn->Location.Z;
    const FLOAT DistSq = DZ * DZ + DX * DX;
    const FLOAT Dist = DistSq != 0.f ? appSqrt(DistSq) : 0.f;
    if (MinDist > Dist)
        return -1;
    return Dist > MaxDist ? 1 : 0;
}

INT ACTBot::MoveWithinRangeOf(AActor* Target, FLOAT MinDist, FLOAT MaxDist, UBOOL bUnused)
{
    if (!Target)
    {
        Stop();
        return 0;
    }
    FVector Unused(0.f, 0.f, 0.f);
    return MoveWithinRange(Target->Location, Unused, MinDist + Target->CollisionRadius, MaxDist + Target->CollisionRadius, bUnused);
}

INT ACTBot::MoveWithinRangeOfPoint(const FVector& Dest, FLOAT MinDist, FLOAT MaxDist)
{
    return MoveWithinRange(Dest, FVector(0.f, 0.f, 0.f), MinDist, MaxDist, 0);
}

AActor* ACTBot::GetBestEnemy()
{
    if (Level->TimeSeconds - Situation->LastUpdateTime > 0.5f)
        Situation->Update(this, Pawn->SightRadius);
    AActor* Commanded = Pawn->Squad ? Pawn->Squad->CommandedEnemy : nullptr;
    if (!Commanded)
        return Situation->BestTarget;
    AActor* Best = Situation->BestTarget;
    if (Best && Best->IsA(APawn::StaticClass()) && 62500.f > Situation->ClosestEnemyDistSqr)
    {
        // a pawn close by comes before the squad's order, unless it is the nearer one
        const FVector Delta = Pawn->Location - Commanded->Location;
        if (Delta.SizeSquared() > Situation->ClosestEnemyDistSqr)
            return Best;
    }
    return Commanded->IsValidEnemy() ? Commanded : Situation->BestTarget;
}

// a bot with no squad counts as in combat
UBOOL ACTBot::IsSquadInCombat() const
{
    return Pawn->Squad ? static_cast<ACTSquadNative*>(Pawn->Squad)->IsBattleRestricted() : 1;
}

void ACTBot::DoDodge(INT Dir, UGoalQueue* Queue)
{
    if (!Queue)
        Queue = CurrentState->Goals;
    if (GetReservedCover())
        Pawn->Rotation = ReservedNode->Rotation;
    SetDodgeStart(Pawn);
    Queue->AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Focus, 1, 0, 0, 0));
    Queue->AddGoal(new(GetOuter()) UGOAL_PlayAnim(Dir == 4 ? NAME_DodgeRight : NAME_DodgeLeft, NAME_None, 0, 1e10f, 0, 3));
    Queue->AddGoal(new(GetOuter()) UGOAL_Shoot(-2));
    Queue->AddGoal(new(GetOuter()) UGOAL_PlayAnim(Dir != 4 ? NAME_DodgeRight : NAME_DodgeLeft, NAME_None, 0, 1e10f, 0, 3));
    Queue->AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Focus, 1, 1, 0, 0));
}

void ACTBot::DoLean(INT Dir, UGoalQueue* Queue)
{
    if (!Queue)
        Queue = CurrentState->Goals;
    Queue->AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Focus, 1, 0, 0, 0));
    FName Anim;
    if (bShouldCrouch)
        Anim = Dir == 4 ? NAME_CrouchLeanRight : NAME_CrouchLeanLeft;
    else
        Anim = Dir == 4 ? NAME_LeanRight : NAME_LeanLeft;
    Queue->AddGoal(new(GetOuter()) UGOAL_PlayAnim(Anim, NAME_None, 0, 1e10f, 0, 3));
    Queue->AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Focus, 1, 1, 0, 0));
}

void ACTBot::DoStep(INT Dir, UBOOL bAimOnly, UGoalQueue* Queue)
{
    if (!Queue)
        Queue = CurrentState->Goals;
    if (GetReservedCover())
        Pawn->Rotation = ReservedNode->Rotation;
    SetDodgeStart(Pawn);
    if (bAimOnly)
        Queue->AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Focus, 1, 0, 0, 0));
    Queue->AddGoal(new(GetOuter()) UGOAL_PlayAnim(Dir == 4 ? NAME_StepRight : NAME_StepLeft, NAME_None, 0, 1e10f, 0, 3));
    Queue->AddGoal(new(GetOuter()) UGOAL_Shoot(-2));
    Queue->AddGoal(new(GetOuter()) UGOAL_PlayAnim(Dir != 4 ? NAME_StepRight : NAME_StepLeft, NAME_None, 0, 1e10f, 0, 3));
    if (bAimOnly)
        Queue->AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Focus, 1, 1, 0, 0));
    Queue->AddGoal(new(GetOuter()) UGOAL_ChangePhysics((BYTE)2));
    Queue->AddGoal(new(GetOuter()) UGOAL_WaitForLanding);
}

// 0x0020b9c7; the PC's is DoCornerOut, 0x1000d530
INT ACTBot::DoCornerStep(INT Dir, UGoalQueue* Queue)
{
    // the PC takes no queue as the state's own, as the other maneuvers do. the Xbox does not check.
    if (!Queue)
        Queue = CurrentState->Goals;
    if (ACoverPoint* Cover = GetReservedCover())
    {
        Pawn->Rotation = Cover->Rotation;
        Pawn->Rotation.Yaw += 0x8000;
        if (Dir == 7)
        {
            const UBOOL bCoin = appRand() * (1.f / 32767.f) > 0.5f;
            if (Cover->CanCornerLeft && (!Cover->CanCornerRight || bCoin))
                Dir = 3;
            else if (Cover->CanCornerRight && (!Cover->CanCornerLeft || !bCoin))
                Dir = 4;
        }
    }
    if (Dir != 3 && Dir != 4)
        return Dir;
    Queue->AddGoal(new(GetOuter()) UGOAL_Crouch(0));
    Queue->AddGoal(new(GetOuter()) UGOAL_ChangePhysics((BYTE)2, 1));
    // faithful: left plays the right animation's slot order, as the Xbox does
    Queue->AddGoal(new(GetOuter()) UGOAL_PlayAnim(Dir != 4 ? NAME_WallStandCornerRight : NAME_WallStandCornerLeft, NAME_None, 0, 1e10f, 0, 3));
    Queue->AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Focus, 1, 0, 0, 0));
    return Dir;
}

void ACTBot::DoCornerReturn(INT Dir, UGoalQueue* Queue)
{
    Queue->AddGoal(new(GetOuter()) UGOAL_ChangePhysics((BYTE)9, 1));
    Queue->AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Focus, 0, 0, 0, 0));
    Queue->AddGoal(new(GetOuter()) UGOAL_PlayAnim(Dir != 4 ? NAME_WallStandReturnRight : NAME_WallStandReturnLeft, NAME_None, 0, 1e10f, 0, 3));
}

UBOOL ACTBot::DoCornerShot(INT Dir, UGoalQueue* Queue)
{
    if (!Queue)
        Queue = CurrentState->Goals;
    const INT Side = DoCornerStep(Dir, Queue);
    if (Side != 3 && Side != 4)
        return 0;
    Queue->AddGoal(new(GetOuter()) UGOAL_Shoot(-2));
    DoCornerReturn(Side, Queue);
    return 1;
}

void ACTBot::DoMeleeAnim(AActor* Target, UGoalQueue* Queue)
{
    if (!Queue)
        Queue = CurrentState->Goals;
    Stop();
    Queue->AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Focus, 1, 0, 0, 0));
    Queue->AddGoal(new(GetOuter()) UGOAL_TurnTo(Target, 1));
    Queue->AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_MeleeAttack, NAME_None, 0, 1e10f, 0, 3));
    Queue->AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Focus, 1, 1, 0, 0));
}

void ACTBot::DoThrowGrenade(UGoalQueue* Queue)
{
    if (!Queue)
        Queue = CurrentState->Goals;
    Queue->AddGoal(new(GetOuter()) UGOAL_TurnTo(Enemy, 0));
    Queue->AddGoal(new(GetOuter()) UGOAL_ThrowGrenade(nullptr, NAME_ThrowGrenade));
    FPhysicsData Data{};
    Data.ShouldCrouch = 1;
    Queue->AddGoal(new(GetOuter()) UGOAL_ChangePhysics(0x20, Data));
    Queue->AddGoal(new(GetOuter()) UGOAL_Sleep(2.5f));
    Data.ShouldCrouch = bShouldCrouch;
    Queue->AddGoal(new(GetOuter()) UGOAL_ChangePhysics(0x20, Data));
    NextGrenadeTime = Level->TimeSeconds + MinGrenadeTime;
}

UBOOL UStateAbstractAttack::PerformManeuver(INT Maneuver)
{
    AActor* Enemy = Bot->Enemy;
    switch (Maneuver)
    {
    case 2:
        AddGoal(new(Bot->GetOuter()) UGOAL_Shoot(-2));
        break;
    case 4:
    {
        FPhysicsData Data{};
        Data.ShouldCrouch = 1;
        AddGoal(new(Bot->GetOuter()) UGOAL_ChangePhysics(0x20, Data));
        AddGoal(new(Bot->GetOuter()) UGOAL_Shoot(-2));
        Data.ShouldCrouch = 0;
        AddGoal(new(Bot->GetOuter()) UGOAL_ChangePhysics(0x20, Data));
        break;
    }
    case 8:
        if (Enemy->IsA(ACTPawn::StaticClass()))
            AddGoal(new(Bot->GetOuter()) UGOAL_FinishingMove(static_cast<ACTPawn*>(Enemy)));
        else
            Bot->DoMeleeAnim(Enemy, nullptr);
        break;
    case 0x10:
        Bot->DoStep(3, 1, nullptr);
        break;
    case 0x20:
        Bot->DoStep(4, 1, nullptr);
        break;
    case 0x40:
        Bot->DoDodge(3, nullptr);
        break;
    case 0x80:
        Bot->DoDodge(4, nullptr);
        break;
    case 0x100:
        Bot->Run(1);
        AddGoal(new(Bot->GetOuter()) UGOAL_Follow(Enemy, Enemy->CollisionRadius, 1));
        break;
    case 0x200:
        AddGoal(new(Bot->GetOuter()) UGOAL_Follow(Enemy, Bot->Pawn->Weapon->OptimalDist, 1));
        // faithful: the goal is added, but both builds answer 0 for this one
        return 0;
    case 0x1000:
        Bot->DoThrowGrenade(nullptr);
        break;
    case 0x8000:
        Bot->DoLean(3, nullptr);
        break;
    case 0x10000:
        Bot->DoLean(4, nullptr);
        break;
    default:
        return 0;
    }
    return 1;
}

UBOOL ACTSquadNative::IsBattleRestricted()
{
    const FLOAT Time = Level->TimeSeconds;
    if (Time < NextCantFireTime)
        return 1;
    const FLOAT Restriction = GetStanceParams()->BattleRestrictionTime;
    for (INT i = 0; i < SquadMembers.Num(); i++)
    {
        APawn* Member = SquadMembers[i].Pawn;
        if (!Member || !Member->Controller)
            continue;
        if (Member->Controller->bFire)
        {
            NextCantFireTime = Level->TimeSeconds + Restriction;
            return 1;
        }
        ACTBot* MemberBot = Cast<ACTBot>(Member->Controller);
        if (MemberBot && MemberBot->TimeOfLastBattleStimulus + Restriction > NextCantFireTime)
            NextCantFireTime = MemberBot->TimeOfLastBattleStimulus + Restriction;
    }
    return Level->TimeSeconds < NextCantFireTime;
}

void ACTBot::SetBestEnemy()
{
    SetEnemy(GetBestEnemy());
}

BYTE ACTBot::PickCombatRole()
{
    if (!Pawn->Squad)
        return 0;
    APawn* Holder = Pawn->Squad->GetMemberWithCombatRole(2);
    if (Holder && Holder->Controller)
    {
        // the member already on this node gets the stack's front; this bot lines up behind
        ACTBot* HolderBot = static_cast<ACTBot*>(Holder->Controller);
        if (HolderBot->GetReservedCombatNode() == GetReservedCombatNode())
        {
            SetCombatRole(Pawn->Squad, Pawn, 3);
            return 3;
        }
    }
    SetCombatRole(Pawn->Squad, Pawn, 2);
    return 2;
}

UBOOL ACTBot::CanSeeOrRemember(AActor* Other)
{
    UBOOL bSees = CanSee(Other, 0);
    if (Enemy == Other)
    {
        if (bSees)
            LastTimeEnemySeen = Level->TimeSeconds;
        else if (Enemy == Other && Level->TimeSeconds - LastTimeEnemySeen < EnemyMemoryTime)
            bSees = 1;
    }
    return bSees;
}

UBOOL InPlayersSquad(const APawn* Member)
{
    const APawn* Leader = Member->Squad ? Member->Squad->SquadLeader : nullptr;
    return Leader && Leader != Member && Leader->Controller && Leader->Controller->IsA(APlayerController::StaticClass());
}

UBOOL ACTBot::CanPerceive(APawn* Other)
{
    if (Level->Game->bBlindEnemies && !Pawn->GetRelationTowards(1))
        return 0;
    if (!Other->Visibility)
        return 0;
    // port: the xbox notices who hit it for 0.1 s, but decides only about once a second, so most hits went unnoticed and
    // an enemy out of view kept hitting. the player's squad remembers for 3 s.
    if (Other == Pawn->LastHitBy && Level->TimeSeconds - Pawn->LastHitLocalTime < (InPlayersSquad(Pawn) ? 3.f : 0.1f))
        return 1;
    const FLOAT DX = Other->Location.X - Pawn->Location.X;
    const FLOAT DY = Other->Location.Y - Pawn->Location.Y;
    const FLOAT DZ = Other->Location.Z - Pawn->Location.Z;
    if (DZ * DZ + DY * DY + DX * DX <= Pawn->AutoDetectRadius * Pawn->AutoDetectRadius
        && IsClearTo(Other->Location, 1, 0, FVector(0.f, 0.f, 0.f), nullptr))
        return 1;
    return CanSeeOrRemember(Other);
}

UBOOL ACTBot::HasPathTo(APawn* Other)
{
    ANavigationPoint* Start = Pawn->GetAnchor();
    ANavigationPoint* End = Other->GetAnchor();
    return Start && End && Level->Reachable(Start, End, Pawn, 0);
}

void ULocalSituation::Update(ACTBot* Bot, FLOAT Radius)
{
    const INT OldEnemies = EnemiesICanDetect;
    const FLOAT RadiusSq = Radius * Radius;
    AlliesNearby = 0;
    EnemiesICanDetect = 0;
    TotalAllies = 0;
    TotalEnemies = 0;
    BestTarget = nullptr;
    ClosestEnemyDistSqr = RadiusSq;
    APawn* P = Bot->Pawn;
    UBOOL bSuggestedInSight = 0;
    const UBOOL bOnTurret = Bot->Machine && Bot->Machine->IsA(ATurret::StaticClass());
    UBOOL bMeleeOnly = 0;
    if (P->Weapon && !bOnTurret && P->Weapon->ValidRange.Max == 0.f)
        bMeleeOnly = P->Weapon->MeleeRange > 0.f;
    if (!P)
        return;
    if (Bot->SuggestedEnemy && !Bot->SuggestedEnemy->IsValidEnemy())
        Bot->SuggestedEnemy = nullptr;
    const FVector Origin = Bot->GrenadeTarget ? Bot->GrenadeTarget->Location : P->Location;
    LastUpdateTime = Bot->Level->TimeSeconds;
    // a blind AI gets no target at all, not even the suggested one
    if (Bot->Level->Game->bBlindAI)
        return;
    {
        for (AController* C = Bot->Level->ControllerList; C; C = C->nextController)
        {
            APawn* Other = C->Pawn;
            if (!Other || Other == P || Other->bHidden || !Other->IsValidEnemy())
                continue;
            const FLOAT DistSq = (Origin - Other->Location).SizeSquared();
            if (DistSq > RadiusSq)
                continue;
            const BYTE Relation = P->GetRelationTowards(Other);
            if (Relation == 0)
            {
                if (!Other->bPerceivedAsThreat)
                    continue;
                TotalEnemies++;
                if (!Bot->CanPerceive(Other))
                    continue;
                EnemiesICanDetect++;
                // melee only bots skip who they can't get to
                if (Bot->Pawn->Weapon && bMeleeOnly && (Other->Physics == 4 || !Bot->HasPathTo(Other)))
                    continue;
                if (Other == Bot->SuggestedEnemy)
                    bSuggestedInSight = 1;
                if (DistSq < ClosestEnemyDistSqr)
                {
                    ClosestEnemyDistSqr = DistSq;
                    BestTarget = Other;
                }
                // the enemy is the one the stimulus names, at the bot's place
                if (!OldEnemies)
                    Other->PostStimulusToWorld(0x15, Bot->Pawn->Location);
            }
            else if (Relation == 2)
            {
                TotalAllies++;
                if (DistSq < 1000000.f)
                    AlliesNearby++;
            }
        }
        if (!BestTarget && Bot->bUseAdditionalTargets)
        {
            for (AActor* Target = Bot->Level->AdditionalTargetsList; Target; Target = Target->NextTargetActor)
            {
                if (Target->bHidden || !Target->IsValidEnemy())
                    continue;
                const FLOAT DistSq = (Origin - Target->Location).SizeSquared();
                if (DistSq > RadiusSq)
                    continue;
                TotalEnemies++;
                if (!Bot->CanSeeOrRemember(Target))
                    continue;
                EnemiesICanDetect++;
                if (Target == Bot->SuggestedEnemy)
                    bSuggestedInSight = 1;
                if (DistSq < ClosestEnemyDistSqr)
                {
                    ClosestEnemyDistSqr = DistSq;
                    BestTarget = Target;
                }
            }
        }
    }
    // a suggested enemy wins if it was seen, or if it's in view and isn't a CT pawn
    if (bSuggestedInSight)
    {
        BestTarget = Bot->SuggestedEnemy;
    }
    else if (AActor* Suggested = Bot->SuggestedEnemy)
    {
        if (Suggested->IsValidEnemy() && !Suggested->IsA(ACTPawn::StaticClass()) && Bot->CanSee(Suggested, 0))
            BestTarget = Suggested;
    }
}
