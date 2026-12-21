#include "CTGamePrivate.h"

using namespace CTGame;

// the enemy is gone or no longer valid.
#define ENEMY_LOST() \
    (!Bot->Enemy || !Bot->Enemy->IsValidEnemy())

static FLOAT UnitRand()
{
    return appRand() * (1.f / 32767.f);
}

void UGOAL_ChangePhysics::OnActivate()
{
    APawn* P = Bot->Pawn;
    if (ChangeFlags & 1)
        P->setPhysics(NewPhysicsData.Physics, nullptr, FVector(0.f, 0.f, 1.f));
    if (ChangeFlags & 4)
        P->CurrentIdleState = NewPhysicsData.IdleState;
    if (ChangeFlags & 8)
        P->Acceleration = NewPhysicsData.Acceleration;
    if (ChangeFlags & 0x10)
        P->Velocity = NewPhysicsData.Velocity;
    if (ChangeFlags & 0x20)
        P->bWantsToCrouch = NewPhysicsData.ShouldCrouch;
    if ((ChangeFlags & 1) && NewPhysicsData.Physics == 2)
        P->SetRotation(FRotator(0, P->Rotation.Yaw, P->Rotation.Roll));
    P->eventChangeAnimation();
}

void UStateAttack::UpdateSelf(FLOAT DeltaTime)
{
    Bot->SetBestEnemy();
}

// ---------------------------------------------------------------------------------------------- battle droid

UBOOL UStateBattleDroidAttack::ProcessStimulus(UStimulus* Stimulus)
{
    if (Stimulus->Group() != 5 || !Stimulus->Subject)
        return 0;
    const FVector& Speed = Stimulus->Subject->Velocity;
    if (!(Speed.X * Speed.X + Speed.Y * Speed.Y < 65536.f))
        return 0;
    const APawn* P = Bot->Pawn;
    const FLOAT DX = P->Location.X - Stimulus->Location.X;
    const FLOAT DY = P->Location.Y - Stimulus->Location.Y;
    if (!(DY * DY + DX * DX < 262144.f))
        return 0;
    Bot->Pawn->PlayOwnedCue(0x15, 6.f);
    return 1;
}

UBOOL UStateBattleDroidAttack::OnActivate()
{
    Bot->SetBestEnemy();
    if (Bot->Enemy)
    {
        Bot->InAttackState = 1;
        Bot->SetFocus(Bot->Enemy);
        Bot->SetPawnIdle(2);
        Bot->EnableTurning(1, 1, 0);
        PlaySpottedCue(Bot->Pawn, Bot->Enemy);
    }
    NextManuverTime = MaxManuverTime * UnitRand() + Bot->Level->TimeSeconds;
    return 1;
}

void UStateBattleDroidAttack::UpdateSelf(FLOAT DeltaTime)
{
    Bot->SetBestEnemy();
    if (ENEMY_LOST())
    {
        ClearGoals();
        Bot->ExecutingCriticalGoal = 0;
        Bot->ForceDecision();
        Bot->StopShooting();
        return;
    }
    Bot->EnableTurning(1, 1, 0);
    Bot->SetFocus(Bot->Enemy);
    UpdateEnemyInfo();

    ANavigationPoint* CombatNode = nullptr;
    if (!Bot->GetReservedCombatNode())
        CombatNode = Bot->FindClosestCombatPoint(Bot->Enemy->Location, Bot->Pawn->Location, Bot->Pawn->Weapon->OptimalDist, 1);
    AWeapon* Weapon = Bot->Pawn->Weapon;
    const UBOOL bMelee = LastManuver != 8 && Weapon->MeleeRange > DistToEnemy;
    const UBOOL bApproach = DistToEnemy > Weapon->OptimalDist && Bot->CanPathTo(Bot->Enemy);
    UBOOL bCrouched = 0;
    UBOOL bStand = 0;
    UBOOL bStepLeft = 0;
    UBOOL bStepRight = 0;
    if (CanSeeEnemy && Weapon->ValidRange.Max > DistToEnemy)
    {
        bCrouched = !(UnitRand() > 0.5f);
        bStand = !bCrouched;
        if (Bot->Level->TimeSeconds > NextManuverTime)
        {
            bStepLeft = Bot->CanStep(3, nullptr);
            bStepRight = Bot->CanStep(4, nullptr);
        }
    }

    INT Maneuver = 0x200;
    if (bMelee)
        Maneuver = 8;
    else if (CombatNode)
        Maneuver = 0x800000;
    else if (!bApproach)
    {
        if (bStepRight || bStepLeft)
        {
            if (bStepRight && bStepLeft)
                Maneuver = UnitRand() > 0.5f ? 0x20 : 0x10;
            else
                Maneuver = bStepLeft ? 0x10 : 0x20;
        }
        else if (bStand)
            Maneuver = 2;
        else
            Maneuver = bCrouched ? 4 : 0;
    }
    LastManuver = Maneuver;

    AddGoal(new(GetOuter()) UGOAL_ChangePhysics(UGOAL_ChangePhysics::CrouchOnly, Maneuver == 4));
    switch (Maneuver)
    {
    case 2:
    case 4:
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
        AddGoal(new(GetOuter()) UGOAL_Shoot((UnitRand() + 1.f) * Weapon->BurstCount * Weapon->ShotDelay, -2));
        AddGoal(new(GetOuter()) UGOAL_Sleep(0.5f));
        break;
    case 8:
        Bot->FullStop();
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 1));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_MeleeAttack), NAME_None, 0, 1e10f, 0, 3));
        break;
    case 0x10:
    case 0x20:
        Bot->CanReloadNow = 0;
        Bot->ReserveNode(nullptr);
        AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Focus, 1, 0, 0, 0));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(Maneuver == 0x10 ? NAME_StepLeft : NAME_StepRight), NAME_None, 0, 1e10f, 0, 3));
        AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Focus, 1, 1, 0, 0));
        NextManuverTime = Bot->Level->TimeSeconds + MaxManuverTime;
        break;
    case 0x200:
        Bot->ReserveNode(nullptr);
        if (Weapon->ValidRange.Max > DistToEnemy)
            AddGoal(new(GetOuter()) UGOAL_Shoot(-1));
        AddGoal(new(GetOuter()) UGOAL_Follow(Bot->Enemy, Weapon->OptimalDist, 1));
        AddGoal(new(GetOuter()) UGOAL_Shoot(0));
        break;
    case 0x800000:
        Bot->ReserveNode(CombatNode);
        if (Weapon->ValidRange.Max > DistToEnemy)
            AddGoal(new(GetOuter()) UGOAL_Shoot(-1));
        AddGoal(new(GetOuter()) UGOAL_Goto(CombatNode, 0.f));
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
        AddGoal(new(GetOuter()) UGOAL_Shoot(0));
        break;
    default:
        AddGoal(new(GetOuter()) UGOAL_Sleep(0.5f));
        break;
    }
}

// ---------------------------------------------------------------------------------------------- droideka

UBOOL UStateDroidekaAttack::OnActivate()
{
    Bot->SetBestEnemy();
    Bot->InAttackState = 1;
    Bot->SetFocus(Bot->Enemy);
    Bot->EnableTurning(1, 1, 0);
    Bot->SetPawnIdle(2);
    return 1;
}

void UStateDroidekaAttack::UpdateSelf(FLOAT DeltaTime)
{
    Bot->SetBestEnemy();
    if (ENEMY_LOST())
    {
        ClearGoals();
        Bot->ExecutingCriticalGoal = 0;
        Bot->StopShooting();
        Bot->ForceDecision();
        return;
    }
    Bot->SetFocus(Bot->Enemy);
    UpdateEnemyInfo();
    if (CanSeeEnemy)
        AddGoal(new(GetOuter()) UGOAL_Shoot(5.f, Bot->BurstCount));
    AddGoal(new(GetOuter()) UGOAL_Sleep(1.f));
}

// ---------------------------------------------------------------------------------------------- simple

UBOOL UStateSimpleAttack::OnActivate()
{
    Bot->SetBestEnemy();
    Bot->InAttackState = 1;
    Bot->SetFocus(Bot->Enemy);
    Bot->SetPawnIdle(2);
    return 1;
}

void UStateSimpleAttack::UpdateSelf(FLOAT DeltaTime)
{
    if (ENEMY_LOST())
    {
        Bot->StopShooting();
        ClearGoals();
        Bot->ExecutingCriticalGoal = 0;
        Bot->ForceDecision();
        return;
    }
    // PHYS_Falling
    if (Bot->Pawn->Physics == 2)
        return;
    Bot->SetFocus(Bot->Enemy);
    Bot->EnableTurning(1, 1, 0);
    UpdateEnemyInfo();
    const UBOOL bPath = Bot->CanPathTo(Bot->Enemy);
    AWeapon* Weapon = Bot->Pawn->Weapon;
    const UBOOL bMelee = Weapon && Weapon->MeleeRange + Bot->Enemy->CollisionRadius > DistToEnemy;
    // a null weapon with the enemy in sight faults on the xbox
    const UBOOL bShoot = CanSeeEnemy && Weapon->AmmoType->Range > DistToEnemy;
    INT Maneuver = 0;
    if (bMelee && UnitRand() > 0.2f)
        Maneuver = 8;
    else if (bShoot && UnitRand() > 0.5f)
        Maneuver = 2;
    else if (bPath)
        Maneuver = 0x200;
    switch (Maneuver)
    {
    case 2:
        Bot->FullStop();
        AddGoal(new(GetOuter()) UGOAL_Shoot(10.f, static_cast<INT>(Weapon->BurstCount * 1.5f)));
        break;
    case 8:
        Bot->FullStop();
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_MeleeAttack), NAME_None, 0, 1e10f, 0, 3));
        break;
    case 0x200:
        AddGoal(new(GetOuter()) UGOAL_Follow(Bot->Enemy, (Bot->Enemy->Location - Bot->Pawn->Location).Size() * 0.6f, 1));
        break;
    default:
        AddGoal(new(GetOuter()) UGOAL_Sleep(0.5f));
        break;
    }
}

// ---------------------------------------------------------------------------------------------- wookiee

void ACTBot::DoStandingDodge(AActor* Attacker, UGoalQueue* Queue)
{
    if (!Queue)
        Queue = ReflexGoals;
    // the length is taken with Z, then Z is dropped
    FVector Dir = Pawn->Location - Attacker->Location;
    const FLOAT SizeSq = Dir.SizeSquared();
    if (SizeSq != 0.f)
    {
        const FLOAT Scale = 1.f / appSqrt(SizeSq);
        Dir.X *= Scale;
        Dir.Y *= Scale;
    }
    Dir.Z = 0.f;
    const FRotator ToBot = Dir.Rotation();
    const AActor* Aimer = Attacker;
    if (const APawn* P = Cast<APawn>(Attacker))
        if (P->Controller && P->Controller->IsA(APlayerController::StaticClass()))
            Aimer = P->Controller;
    const SWORD YawOff = (SWORD)(Aimer->Rotation.Yaw - ToBot.Yaw);
    const SWORD PitchOff = (SWORD)(Aimer->Rotation.Pitch - ToBot.Pitch);
    // faithful: either axis being within the angle is enough
    // both sizes stay 16 bits wide: an aim exactly the other way round is -32768 and counts as within the angle
    if (Abs<SWORD>(YawOff) >= MaxDodgeAngle && Abs<SWORD>(PitchOff) >= MaxDodgeAngle)
        return;
    if (!(-0.5f > (Pawn->Rotation.Vector() | Dir)))
        return;
    const FVector Back = -Dir;
    const FVector Side = (Back ^ FVector(0.f, 0.f, 1.f)) * Pawn->DodgeDistance;
    const UBOOL bFirst = CanMoveTo(Pawn->Location + Side, nullptr);
    const UBOOL bSecond = CanMoveTo(Pawn->Location - Side, nullptr);
    if (!bFirst && !bSecond)
        return;
    Queue->Clear();
    Stop();
    NextDodgeTime = Level->TimeSeconds + MinDodgeTime;
    Pawn->SetRotation(Back.Rotation());
    StopShooting();
    SetDodgeStart(Pawn);
    Queue->AddGoal(new(GetOuter()) UGOAL_ChangePhysics((BYTE)2));
    const UBOOL bRight = !bFirst || (bSecond && YawOff >= 0);
    Queue->AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(bRight ? NAME_DodgeRight : NAME_DodgeLeft), NAME_None, 0, 1e10f, 0, 3));
    Queue->AddGoal(new(GetOuter()) UGOAL_WaitForLanding);
}

void ACTBot::DoFlyingDodge(AActor* Attacker, UGoalQueue* Queue)
{
    if (!Queue)
        Queue = CurrentState->Goals;
    // the length is taken with Z, then Z is dropped
    FVector Dir = Pawn->Location - Attacker->Location;
    const FLOAT SizeSq = Dir.SizeSquared();
    if (SizeSq != 0.f)
    {
        const FLOAT Scale = 1.f / appSqrt(SizeSq);
        Dir.X *= Scale;
        Dir.Y *= Scale;
    }
    Dir.Z = 0.f;
    const FRotator ToBot = Dir.Rotation();
    const AActor* Aimer = Attacker;
    // the Xbox takes Attacker for a pawn without a test.
    AController* AttackerController = static_cast<APawn*>(Attacker)->Controller;
    if (AttackerController && AttackerController->IsA(APlayerController::StaticClass()))
        Aimer = AttackerController;
    const SWORD YawOff = (SWORD)(Aimer->Rotation.Yaw - ToBot.Yaw);
    const SWORD PitchOff = (SWORD)(Aimer->Rotation.Pitch - ToBot.Pitch);
    if (Abs<SWORD>(YawOff) >= MaxDodgeAngle && Abs<SWORD>(PitchOff) >= MaxDodgeAngle)
        return;
    if (!(-0.5f > (Pawn->Rotation.Vector() | Dir)))
        return;
    const FVector Back = -Dir;
    const FVector Side = (Back ^ FVector(0.f, 0.f, 1.f)) * Pawn->DodgeDistance;
    const UBOOL bFirst = IsClearTo(Pawn->Location + Side, 1, 1, FVector(0.f, 0.f, 0.f), nullptr);
    const UBOOL bSecond = IsClearTo(Pawn->Location - Side, 1, 1, FVector(0.f, 0.f, 0.f), nullptr);
    if (!bFirst && !bSecond)
        return;
    Queue->Clear();
    Stop();
    Pawn->SetRotation(Back.Rotation());
    SetDodgeStart(Pawn);
    const UBOOL bLeft = bFirst && (!bSecond || YawOff < 0);
    Queue->AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(bLeft ? NAME_DodgeLeft : NAME_DodgeRight), NAME_None, 0, 1e10f, 0, 3));
    NextDodgeTime = Level->TimeSeconds + MinDodgeTime;
}

UBOOL UStateFlyingAttack::ProcessStimulus(UStimulus* Stimulus)
{
    static FName NAME_RearBack(TEXT("RearBack"), FNAME_Intrinsic);
    const INT Group = Stimulus->Group();
    if (Group == 10)
    {
        APawn* P = Bot->Pawn;
        if (!CanKamikaze || !(KamikazeThreshold >= P->Health / P->MaxHealth))
            return 0;
        Bot->bGodMode = 1;
        Bot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
        Bot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_RearBack, NAME_None, 0, 1e10f, 0, 3));
        return 1;
    }
    if (Group != 0 && Group != 14)
        return 0;
    APawn* Instigator = Stimulus->Instigator;
    if (Bot->Pawn->Physics != 4 || !Instigator || !Bot->CanDodge())
        return 0;
    if (!((Instigator->Location - Bot->Pawn->Location).SizeSquared() >= MinDodgeDist * MinDodgeDist))
        return 0;
    Bot->DoFlyingDodge(Instigator, nullptr);
    return 1;
}

UBOOL UStateFlyingAttack::OnActivate()
{
    Bot->SetBestEnemy();
    Bot->InAttackState = 1;
    Bot->SetPawnIdle(2);
    APawn* P = Bot->Pawn;
    if (P->Flashlight)
    {
        // 0x000423b1. the flashlight's script TurnOn.
        static FName NAME_TurnOn(TEXT("TurnOn"), FNAME_Intrinsic);
        P->Flashlight->ProcessEvent(P->Flashlight->FindFunctionChecked(NAME_TurnOn), nullptr);
    }
    if (P->Physics == 1)
    {
        Bot->CanDodgeNow = 0;
        Bot->SetFocus(Bot->Enemy);
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_EmoteSeeEnemy), NAME_None, 0, 1e10f, 0, 3));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_TakeOff), NAME_None, 0, 1e10f, 0, 3));
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics((BYTE)4));
        AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Enemy, 0, 1, 1, 0));
    }
    return 1;
}

UBOOL UStateFlyingAttack::OnShutdown()
{
    APawn* Enemy = Cast<APawn>(Bot->Enemy);
    if (Enemy && Enemy->Controller && Enemy->Controller->Machine == Bot->Pawn)
        Enemy->Controller->Machine = nullptr;
    UStateAbstractAttack::OnShutdown();
    return 1;
}

void UStateFlyingAttack::UpdateSelf(FLOAT DeltaTime)
{
    static FName NAME_weaponAttach_L(TEXT("weaponAttach_L"), FNAME_Intrinsic);
    static FName NAME_HeadAttachBreathe(TEXT("HeadAttachBreathe"), FNAME_Intrinsic);
    static FName NAME_ScavHeadThrow(TEXT("ScavHeadThrow"), FNAME_Intrinsic);
    static FName NAME_ChargeUp(TEXT("ChargeUp"), FNAME_Intrinsic);

    Bot->SetBestEnemy();
    APawn* Enemy = Cast<APawn>(Bot->Enemy);
    if (!Enemy || !Enemy->IsValidEnemy())
    {
        ClearGoals();
        Bot->ExecutingCriticalGoal = 0;
        Bot->ForceDecision();
        Bot->StopShooting();
        return;
    }
    UpdateEnemyInfo();
    Bot->SetFocus(Enemy);
    Bot->Target = Enemy;
    Bot->EnableTurning(1, 1, 1);
    Bot->CanDodgeNow = 1;

    APawn* P = Bot->Pawn;
    P->TeamIndex = static_cast<APawn*>(P->GetClass()->GetDefaultObject())->TeamIndex;
    CanKamikaze = static_cast<UStateFlyingAttack*>(GetClass()->GetDefaultObject())->CanKamikaze;

    // the pawn's own anchor is made expensive while it looks for a point to fly to.
    ANavigationPoint* Anchor = P->GetAnchor();
    if (Anchor)
    {
        Anchor->referenceCount++;
        Anchor->ExtraCost += 200000;
        Anchor->MostRecentOccupant = P;
    }
    ANavigationPoint* FlyNode = Bot->FindNearestNavNode(Enemy->Location, AFlyPoint::StaticClass(), 10000.f, 1, 1, 0);
    if (Anchor)
        Anchor->ReleaseNode(P);

    INT Mask = 0;
    if (CanSeeEnemy && P->Weapon->AmmoType->Range > DistToEnemy && LastManuver != 2)
        Mask = 2;
    if (FlyNode)
    {
        if (LastManuver != 0x20000)
            Mask |= 0x20000;
        if (LastManuver != 0x2000)
            Mask |= 0x2000;
    }

    if (CanHeadAttach)
    {
        AController* EnemyController = Enemy->Controller;
        if (EnemyController->Machine && EnemyController->Machine->bDeleteMe)
            EnemyController->Machine = nullptr;
        if (!EnemyController->Machine || EnemyController->Machine == P)
        {
            UBOOL bSeen = 0;
            if (EnemyController->IsA(APlayerController::StaticClass()))
            {
                // a player only gets landed on by a droid inside its field of view.
                const FVector Eye = Enemy->Location + FVector(0.f, 0.f, Enemy->BaseEyeHeight);
                const FLOAT Dot = (P->Location - Eye).SafeNormal() | EnemyController->Rotation.Vector();
                bSeen = (FLOAT)cos(EnemyController->FovAngle * 0.008726646f) > Dot;
            }
            if (!bSeen && static_cast<APawn*>(Enemy->GetClass()->GetDefaultObject())->TypeOfMaterial == 0x13)
            {
                if (AttachDist >= DistToEnemy && Enemy->Weapon && EnemyController)
                {
                    // 0x0021957e. the weapon's script CanSwitchWeapon.
                    static FName NAME_CanSwitchWeapon(TEXT("CanSwitchWeapon"), FNAME_Intrinsic);
                    UBOOL bCanSwitch = 0;
                    Enemy->Weapon->ProcessEvent(Enemy->Weapon->FindFunctionChecked(NAME_CanSwitchWeapon), &bCanSwitch);
                    // both builds read ExecutingCriticalGoal from any controller. in a player's, that place holds the first
                    // number of RenderWorldToCamera (pc APlayerController + 0x4c0), and what counts is its second lowest bit.
                    UBOOL bBusy = 0;
                    if (APlayerController* Player = Cast<APlayerController>(EnemyController))
                    {
                        DWORD Bits;
                        memcpy(&Bits, &Player->RenderWorldToCamera.M[0][0], sizeof(Bits));
                        bBusy = (Bits & 2) != 0;
                    }
                    else if (ACTBot* EnemyBot = Cast<ACTBot>(EnemyController))
                    {
                        bBusy = EnemyBot->ExecutingCriticalGoal;
                    }
                    if (bCanSwitch && !bBusy)
                        Mask |= 0x200000;
                }
                if (Bot->Level->Reachable(P->GetAnchor(), Bot->Enemy->GetAnchor(), P, 0))
                    Mask |= 0x200;
            }
        }
    }

    INT Maneuver = 0;
    if (Mask & 0x200000)
        Maneuver = 0x200000;
    else if (Mask & 0x200)
        Maneuver = 0x200;
    else if (Mask & 0x2000)
        Maneuver = 0x2000;
    else if (Mask & 0x20000)
        Maneuver = 0x20000;
    else if (Mask & 2)
        Maneuver = 2;
    LastManuver = Maneuver;
    if (FlyNode)
        Bot->ReserveNode(FlyNode);

    switch (Maneuver)
    {
    case 2:
        Bot->CanDodgeNow = 0;
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_ChargeUp, NAME_None, 0, 1e10f, 1, 3));
        AddGoal(new(GetOuter()) UGOAL_Shoot(3.f, -1));
        AddGoal(new(GetOuter()) UGOAL_Sleep(PostFirePauseTime));
        break;
    case 0x200:
        Enemy->Controller->Machine = P;
        AddGoal(new(GetOuter()) UGOAL_Follow(Enemy, AttachDist * 0.75f, (UBOOL)1));
        break;
    case 0x2000:
    {
        Bot->CanDodgeNow = 0;
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_ChargeUp, NAME_None, 0, 1e10f, 1, 3));
        AddGoal(new(GetOuter()) UGOAL_Shoot(-1));
        AddGoal(new(GetOuter()) UGOAL_Goto(FlyNode, 0.f));
        const FLOAT Left = 3.f - (FlyNode->Location - P->Location).Size() / P->AirSpeed;
        AddGoal(new(GetOuter()) UGOAL_Sleep(Left > 0.f ? Left : 0.f));
        AddGoal(new(GetOuter()) UGOAL_Shoot(0));
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Enemy, 1));
        AddGoal(new(GetOuter()) UGOAL_Sleep(PostFirePauseTime));
        break;
    }
    case 0x20000:
        AddGoal(new(GetOuter()) UGOAL_Goto(FlyNode, 0.f));
        AddGoal(new(GetOuter()) UGOAL_Sleep(PostFirePauseTime));
        break;
    case 0x200000:
    {
        Bot->CanDodgeNow = 0;
        P->SetCollision(1, 0, 0);
        if (P->Flashlight)
        {
            // 0x00042409. the flashlight's script TurnOff.
            static FName NAME_TurnOff(TEXT("TurnOff"), FNAME_Intrinsic);
            P->Flashlight->ProcessEvent(P->Flashlight->FindFunctionChecked(NAME_TurnOff), nullptr);
        }
        P->setPhysics(0xc, nullptr, FVector(0.f, 0.f, 1.f));
        Enemy->Acceleration = FVector(0.f, 0.f, 0.f);
        Enemy->Velocity = FVector(0.f, 0.f, 0.f);
        Enemy->Controller->Machine = P;

        USkeletalMeshInstance* Instance = static_cast<USkeletalMeshInstance*>(Enemy->MeshInstance);
        const FMatrix Attach = Instance->GetBoneCoords(NAME_weaponAttach_L, 0);
        P->SetLocation(FVector(Attach.M[3][0], Attach.M[3][1], Attach.M[3][2]), 1);
        P->SetRotation(Instance->GetBoneCoords(NAME_weaponAttach_L, 0).Rotator());
        Enemy->AttachToBone(P, NAME_weaponAttach_L);
        P->RelativeLocation = FVector(0.f, 0.f, 0.f);
        P->RelativeRotation = FRotator(0, 0, 0);

        // stops channel 1, then loops the breathing on channel 3.
        FPlayAnim Anim;
        Anim.Channel = 1;
        Anim.BlendAlpha = 1.f;
        Anim.BlendRate = 0.f;
        Anim.Rate = 1.f;
        Anim.Frame = -1.f;
        P->PlayAnim(Anim);
        Anim.Sequence = NAME_HeadAttachBreathe;
        Anim.bLoop = 1;
        Anim.Channel = 3;
        P->PlayAnim(Anim);

        AController* EnemyController = Enemy->Controller;
        if (EnemyController->IsA(APlayerController::StaticClass()))
        {
            EnemyController->GotoState(FName(TEXT("PlayerPossessed"), FNAME_Add));
            P->bCriticalAttachment = 0;
        }
        else
        {
            ACTBot* EnemyBot = static_cast<ACTBot*>(EnemyController);
            EnemyBot->MainGoals->Clear();
            EnemyBot->SetEnemy(nullptr);
            EnemyBot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(P, 0, 0, 0, 0));
            EnemyBot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_ScavHeadThrow, NAME_None, 0, 1e10f, 1, 3));
            EnemyBot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(P, 1, 1, 0, 0));
            Enemy->PlayOwnedCue(0x1c, -1.f);
            EnemyBot->GestureGoals->Clear();
            EnemyBot->SetGestureSuite(0);
        }
        Victim = Enemy;
        AddGoal(new(GetOuter()) UGOAL_Sleep(1e10f));
        Bot->CanDodgeNow = 0;
        Bot->ExecutingCriticalGoal = 1;
        P->TeamIndex = 4;
        CanKamikaze = 0;
        break;
    }
    default:
        AddGoal(new(GetOuter()) UGOAL_Sleep(0.5f));
        break;
    }
}

UBOOL UStateWookieeAttack::ProcessStimulus(UStimulus* Stimulus)
{
    const INT Group = Stimulus->Group();
    if ((Group != 0 && Group != 14) || Bot->Pawn->Physics == 2 || !Bot->CanDodge())
        return 0;
    APawn* Instigator = Stimulus->Instigator;
    if (!Instigator || Bot->Pawn->GetRelationTowards(Instigator) != 0)
        return 0;
    if (!((Instigator->Location - Bot->Pawn->Location).SizeSquared() < 4000000.f))
        return 0;
    Bot->DoStandingDodge(Instigator, nullptr);
    return 1;
}

UBOOL UStateWookieeAttack::OnActivate()
{
    Bot->SetBestEnemy();
    Bot->InAttackState = 1;
    Bot->SetFocus(Bot->Enemy);
    Bot->SetPawnIdle(2);
    Bot->EnableTurning(1, 1, 0);
    AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
    if (Bot->EmoteProbability < UnitRand())
        PlaySpottedCue(Bot->Pawn, Bot->Enemy);
    else
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_EmoteSeeEnemy), NAME_None, 0, 1e10f, 0, 3));
    return 1;
}

UBOOL UStateWookieeAttack::OnShutdown()
{
    Bot->ReserveNode(nullptr);
    UStateAbstractAttack::OnShutdown();
    return 1;
}

void UStateWookieeAttack::UpdateSelf(FLOAT DeltaTime)
{
    Bot->SetBestEnemy();
    if (ENEMY_LOST())
    {
        ClearGoals();
        Bot->ExecutingCriticalGoal = 0;
        Bot->ForceDecision();
        Bot->StopShooting();
        return;
    }
    UpdateEnemyInfo();
    Bot->EnableTurning(1, 1, 0);
    Bot->SetFocus(Bot->Enemy);
    Bot->CanDodgeNow = 1;

    INT Mask = 0;
    ANavigationPoint* CombatNode = nullptr;
    AWeapon* Weapon = Bot->Pawn->Weapon;
    if (CanSeeEnemy && Weapon->ValidRange.Max > DistToEnemy && DistToEnemy > Weapon->ValidRange.Min)
    {
        Mask = 2;
        if (!Bot->GetReservedCombatNode())
        {
            CombatNode = Bot->FindClosestCombatPoint(Bot->Enemy->Location, Bot->Pawn->Location, Weapon->OptimalDist, 1);
            if (CombatNode)
                Mask |= 0x800000;
        }
    }
    if (Bot->HasPathTo(static_cast<APawn*>(Bot->Enemy)))
    {
        if (LastManuver != 8)
            Mask |= 8;
        if (LastManuver != 0x200000 && Weapon->MeleeDamage > static_cast<APawn*>(Bot->Enemy)->Health)
            Mask |= 0x200000;
        Mask |= 0x200;
    }

    // 8 is overridden by the others, and 0x200 is never picked
    INT Maneuver = 0;
    if (Mask & 8)
        Maneuver = 8;
    if (Mask & 0x800000)
        Maneuver = 0x800000;
    else if (Mask & 2)
        Maneuver = 2;
    else if (Mask & 0x200000)
        Maneuver = 0x200000;
    LastManuver = Maneuver;

    switch (Maneuver)
    {
    case 2:
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
        AddGoal(new(GetOuter()) UGOAL_Shoot((UnitRand() + 1.f) * Weapon->BurstCount * Weapon->ShotDelay, -2));
        break;
    case 8:
        AddGoal(new(GetOuter()) UGOAL_Follow(Bot->Enemy, Weapon->MeleeRange, 1));
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 1));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_MeleeAttack), NAME_None, 0, 1e10f, 0, 3));
        break;
    case 0x200000:
        Bot->CanDodgeNow = 0;
        AddGoal(new(GetOuter()) UGOAL_Follow(Bot->Enemy, 200.f, 1));
        AddGoal(new(GetOuter()) UGOAL_FinishingMove(static_cast<ACTPawn*>(Bot->Enemy)));
        break;
    case 0x800000:
        Bot->ReserveNode(CombatNode);
        if (Weapon->ValidRange.Max > DistToEnemy)
            AddGoal(new(GetOuter()) UGOAL_Shoot(-1));
        AddGoal(new(GetOuter()) UGOAL_Goto(CombatNode, 0.f));
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
        AddGoal(new(GetOuter()) UGOAL_Shoot(0));
        break;
    default:
        if (0.2f > UnitRand())
        {
            AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
            AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_EmoteSeeEnemy), NAME_None, 0, 1e10f, 0, 3));
        }
        AddGoal(new(GetOuter()) UGOAL_Sleep(0.5f));
        break;
    }
}

// ---------------------------------------------------------------------------------------------- stationary

void ACTBot::ClearEnemyInfo()
{
    SetEnemy(nullptr);
    if (Situation)
        Situation->LastUpdateTime = 0.f;
}

void ACTBot::ClearUnprocessedStimuli()
{
    while (UnprocessedStimuli.Num())
    {
        UStimulus* Stimulus = UnprocessedStimuli.Pop();
        if (--Stimulus->RefCount < 1)
            delete Stimulus;
    }
}

void ACTBot::CacheStrongestStimulus()
{
    if (StrongestStimulus && --StrongestStimulus->RefCount < 1)
        delete StrongestStimulus;
    StrongestStimulus = nullptr;
    FLOAT Best = 0.f;
    for (INT i = 0; i < UnprocessedStimuli.Num(); i++)
    {
        UStimulus* Stimulus = UnprocessedStimuli[i];
        const FLOAT Priority = GetStimulusPriority(Stimulus);
        if (Best < Priority)
        {
            StrongestStimulus = Stimulus;
            Best = Priority;
        }
    }
    if (StrongestStimulus)
        StrongestStimulus->RefCount++;
    ClearUnprocessedStimuli();
}

UBOOL ACTBot::CanThrowGrenadeTo(const FVector& Dest)
{
    AWeapon* Grenade = Pawn->CurrentGrenade;
    if (!Grenade)
        return 0;
    if (ACoverPoint* Cover = GetReservedCover())
        if (!(Pawn->CollisionHeight * 2.f > Cover->CoverHeight))
            return 0;
    const FLOAT Dist = (Dest - Pawn->Location).Size();
    return Dist > Grenade->ValidRange.Min && Dist < Grenade->ValidRange.Max && Level->TimeSeconds > NextGrenadeTime
        && UnitRand() < GrenadeProbability;
}

UBOOL UStateStationaryAttack::OnActivate()
{
    Bot->SetBestEnemy();
    Bot->InAttackState = 1;
    Bot->CanDodgeNow = 1;
    Bot->SetFocus(Bot->Enemy);
    Bot->SetPawnIdle(2);
    Bot->EnableTurning(1, 1, 0);
    ANavigationPoint* Best = nullptr;
    FLOAT BestDist = 1e20f;
    for (ANavigationPoint* Nav = Bot->Level->NavigationPointList; Nav; Nav = Nav->nextNavigationPoint)
    {
        if (!Nav->IsA(ACoverPoint::StaticClass()))
            continue;
        const FLOAT Dist = (Nav->Location - Bot->Pawn->Location).SizeSquared();
        if (Dist < 10000.f && Dist < BestDist)
        {
            Best = Nav;
            BestDist = Dist;
        }
    }
    if (Best)
        Bot->ReserveNode(Best);
    return 1;
}

UBOOL UStateStationaryAttack::OnShutdown()
{
    Bot->ReserveNode(nullptr);
    UStateAbstractAttack::OnShutdown();
    return 1;
}

void UStateStationaryAttack::UpdateSelf(FLOAT DeltaTime)
{
    Bot->SetBestEnemy();
    if (ENEMY_LOST())
    {
        ClearGoals();
        Bot->StopShooting();
        return;
    }
    Bot->EnableTurning(1, 1, 0);
    Bot->SetFocus(Bot->Enemy);
    UpdateEnemyInfo();
    AWeapon* Weapon = Bot->Pawn->Weapon;
    if (Bot->ShouldReloadSoon)
    {
        Bot->FullStop();
        Bot->ShouldReloadSoon = 0;
        const FName Bone = Bot->Pawn->bIsCrouched ? FName(NAME_Fire) : FName(NAME_None);
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_Reload), Bone, 0, 1e10f, 0, 3));
        Weapon->eventForceReload();
        return;
    }

    INT Mask = Weapon->MeleeRange > DistToEnemy ? 8 : 0;
    const FVector& EnemyLoc = Bot->Enemy->Location;
    ACoverPoint* Cover = Bot->GetReservedCover();
    if (Cover && Cover->IsValidForTarget(EnemyLoc))
    {
        if (!(Cover->CoverHeight < Bot->Pawn->CrouchHeight))
            Mask |= 1;
        if (Bot->Pawn->GunHeight > Cover->CoverHeight && CanSeeEnemy && UnitRand() > 0.3f)
            Mask |= 2;
        if (CanSeeEnemy && Bot->CanThrowGrenadeTo(EnemyLoc))
            Mask |= 0x1000;
        if (LastManuver != 0x10 && LastManuver != 0x20)
        {
            if (Bot->CanStep(3, Cover))
                Mask |= 0x10;
            if (Bot->CanStep(4, Cover))
                Mask |= 0x20;
        }
    }
    else
    {
        if (CanSeeEnemy)
        {
            if (Weapon->AmmoType && Weapon->AmmoType->Range > DistToEnemy && UnitRand() > 0.2f)
                Mask |= UnitRand() > 0.5f ? 4 : 2;
            if (Bot->CanThrowGrenadeTo(EnemyLoc))
                Mask |= 0x1000;
        }
        if (Bot->CanStep(3, nullptr))
            Mask |= 0x10;
        if (Bot->CanStep(4, nullptr))
            Mask |= 0x20;
    }

    INT Maneuver = 0;
    if (Mask & 8)
        Maneuver = 8;
    else if (Mask & 0x1000)
        Maneuver = 0x1000;
    else if (Mask & 2)
        Maneuver = 2;
    else if (Mask & 4)
        Maneuver = 4;
    else if ((Mask & 0x30) == 0x30)
        Maneuver = UnitRand() > 0.5f ? 0x20 : 0x10;
    else if (Mask & 0x20)
        Maneuver = 0x20;
    else if (Mask & 0x10)
        Maneuver = 0x10;
    else if (Mask & 1)
        Maneuver = 1;
    LastManuver = Maneuver;

    const FLOAT Shots = Weapon->BurstCount * 1.5f;
    switch (Maneuver)
    {
    case 1:
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics(UGOAL_ChangePhysics::CrouchOnly, 1));
        AddGoal(new(GetOuter()) UGOAL_Sleep(2.f));
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics(UGOAL_ChangePhysics::CrouchOnly, 0));
        break;
    case 2:
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
        AddGoal(new(GetOuter()) UGOAL_Shoot(Weapon->ShotDelay * Shots, (INT)Shots));
        break;
    case 4:
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics(UGOAL_ChangePhysics::CrouchOnly, 1));
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
        AddGoal(new(GetOuter()) UGOAL_Shoot(Weapon->ShotDelay * Shots, (INT)Shots));
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics(UGOAL_ChangePhysics::CrouchOnly, 0));
        break;
    case 8:
        Bot->FullStop();
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_MeleeAttack), NAME_None, 0, 1e10f, 0, 3));
        break;
    case 0x10:
    case 0x20:
        Bot->CanReloadNow = 0;
        Bot->DoStep(Maneuver == 0x10 ? 3 : 4, Bot->GetReservedCover() != nullptr, nullptr);
        break;
    case 0x1000:
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
        AddGoal(new(GetOuter()) UGOAL_ThrowGrenade(FName(NAME_ThrowGrenade)));
        break;
    default:
        AddGoal(new(GetOuter()) UGOAL_Sleep(0.5f));
        break;
    }
}

// ---------------------------------------------------------------------------------------------- turret

UBOOL UStateTurretAttack::ProcessStimulus(UStimulus* Stimulus)
{
    if (!MountedTurret)
        return 0;
    const INT Group = Stimulus->Group();
    if (Group < 0)
        return 0;
    if (Group < 2 || Group == 4)
    {
        if (!Bot->Enemy && Stimulus->IsHostile(Bot->Pawn))
        {
            LastFocusChange = Bot->Level->TimeSeconds;
            Bot->SetFocalPoint(Stimulus->Instigator->Location);
            return 1;
        }
        return 0;
    }
    if (Group != 0x10)
        return 0;
    NumKills++;
    Bot->SetFocus(Bot->Pawn);
    LastFocusChange = Bot->Level->TimeSeconds - 1.5f;
    if (NumKills == 4 && Bot->Pawn->SquadMarker)
        Bot->Pawn->SquadMarker->CancelConfirmCue = 0x9c;
    return 1;
}

UBOOL UStateTurretAttack::OnActivate()
{
    NumKills = 0;
    Bot->Pawn->SetCollision(0, 0, 0);
    Bot->ClearEnemyInfo();
    if (Bot->Pawn->Squad)
        Bot->Pawn->Squad->UpdateSquadActionInfo(Bot->Pawn);
    Bot->CanDodgeNow = 0;
    MountedTurret = 0;
    Bot->StopShooting();
    if (ATurret* Turret = Cast<ATurret>(Bot->Machine))
    {
        AddGoal(new(GetOuter()) UGOAL_ManTurret(Turret, 1));
        AddGoal(new(GetOuter()) UGOAL_PlaySound(0x9b, nullptr, 3.f, 3.f));
    }
    return 1;
}

UBOOL UStateTurretAttack::OnShutdown()
{
    if (ATurret* Turret = Cast<ATurret>(Bot->Machine))
    {
        Bot->ReflexGoals->Clear();
        Bot->CanDodgeNow = 0;
        Bot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_ManTurret(Turret, 0));
    }
    MountedTurret = 0;
    return 1;
}

void UStateTurretAttack::UpdateSelf(FLOAT DeltaTime)
{
    if (!Bot->bBotCombatEnabled)
        Bot->EnableBotCombat(1);
    MountedTurret = 1;
    if (!Bot->Enemy || !Bot->Enemy->IsValidEnemy() || Bot->Level->TimeSeconds - LastSetEnemyTime > 3.f)
    {
        Bot->SetBestEnemy();
        LastSetEnemyTime = Bot->Level->TimeSeconds;
    }
    Bot->InAttackState = Bot->Enemy != nullptr;
    if (Bot->Enemy || !(Bot->Level->TimeSeconds - LastFocusChange > 3.f))
        return;
    Bot->CacheStrongestStimulus();
    if (UStimulus* Stimulus = Bot->StrongestStimulus)
    {
        if ((Bot->Pawn->Location - Stimulus->Location).SizeSquared() > 640000.f)
            Bot->SetFocalPoint(Stimulus->Location);
        return;
    }
    AActor* Look = Bot->Machine->GetAnchor()->RandomWalk(1024.f, 2048.f);
    Bot->SetFocus(Look ? Look : Bot->Pawn);
    LastFocusChange = Bot->Level->TimeSeconds;
}

// ---------------------------------------------------------------------------------------------- geonosian warrior

UBOOL UStateGeonosianWarriorAttack::ProcessStimulus(UStimulus* Stimulus)
{
    const INT Group = Stimulus->Group();
    if (Group == 5)
    {
        if ((Bot->CanDodgeNow || IsMeleeAttacking) && DefensiveJumpProbability > 0.f)
            DoDefensiveJump();
        return 0;
    }
    if (Group == 0 || Group == 14)
    {
        APawn* Instigator = Stimulus->Instigator;
        // the dodge time and CanDodgeNow are read here, without the pawn's bCanDodge that CanDodge asks.
        if (Bot->Pawn->Physics == 2 || !(Bot->Level->TimeSeconds > Bot->NextDodgeTime) || !Bot->CanDodgeNow
            || !Instigator || Bot->Pawn->GetRelationTowards(Instigator) != 0)
            return 0;
        if (!((Instigator->Location - Bot->Pawn->Location).SizeSquared() < 4000000.f))
            return 0;
        Bot->DoStandingDodge(Instigator, nullptr);
        return 1;
    }
    if (Group != 16 || Stimulus->Instigator != Bot->Enemy)
        return 0;
    Bot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_EmoteSeeEnemy), NAME_None, 0, 1e10f, 0, 3));
    return 1;
}

UBOOL UStateGeonosianWarriorAttack::OnActivate()
{
    Bot->SetBestEnemy();
    if (Bot->Enemy)
    {
        Bot->InAttackState = 1;
        Bot->SetFocus(Bot->Enemy);
        Bot->SetPawnIdle(2);
        Bot->EnableTurning(1, 1, 0);
        if (Bot->EmoteProbability < UnitRand())
            PlaySpottedCue(Bot->Pawn, Bot->Enemy);
        else
            AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_EmoteSeeEnemy), NAME_None, 0, 1e10f, 0, 3));
    }
    MustDoDefensiveJump = 0;
    return 1;
}

UBOOL UStateGeonosianWarriorAttack::OnShutdown()
{
    UStateAbstractAttack::OnShutdown();
    return 1;
}

void UStateGeonosianWarriorAttack::DoDefensiveJump()
{
    MustDoDefensiveJump = 0;
    APawn* P = Bot->Pawn;
    ANavigationPoint* Perch = Bot->FindNearestNavNode(P->Location, APerch::StaticClass(), 10000.f, 0, 1, 1);
    ANavigationPoint* JumpDest = Bot->FindNearestNavNode(P->Location, AJumpDest::StaticClass(), 10000.f, 0, 1, 1);
    if (!Perch && !JumpDest)
        return;
    ANavigationPoint* Goal;
    UBOOL bPerch;
    if (Perch && (!JumpDest || (JumpDest->Location - P->Location).SizeSquared() > (Perch->Location - P->Location).SizeSquared()))
    {
        Goal = Perch;
        bPerch = 1;
    }
    else
    {
        Goal = JumpDest;
        bPerch = 0;
    }
    Bot->ReserveNode(Goal);
    AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Goal, 1, 1, 0, 0));
    if (Bot->IsClearTo(Goal->Location, 1, 1, FVector(0.f, 0.f, 0.f), nullptr))
        AddGoal(new(GetOuter()) UGOAL_JumpTo(Goal));
    else
        AddGoal(new(GetOuter()) UGOAL_Goto(Goal, 0.f));
    if (!bPerch)
    {
        AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Enemy, 1, 1, 0, 0));
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
    }
    AddGoal(new(GetOuter()) UGOAL_Sleep(0.5f));
    if (Bot->Level->Reachable(Goal, Bot->Enemy->GetAnchor(), P, 0))
    {
        AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Enemy, 1, 1, 0, 0));
        AddGoal(new(GetOuter()) UGOAL_Follow(Bot->Enemy, 500.f, 1));
    }
    else if (P->GetAnchor())
    {
        AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(P->GetAnchor(), 1, 1, 0, 0));
        AddGoal(new(GetOuter()) UGOAL_Goto(P->GetAnchor(), 0.f));
        AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Enemy, 1, 1, 0, 0));
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
    }
    Bot->CanDodgeNow = 0;
    IsMeleeAttacking = 0;
}

void UStateGeonosianWarriorAttack::UpdateSelf(FLOAT DeltaTime)
{
    Bot->SetBestEnemy();
    if (ENEMY_LOST())
    {
        Bot->StopShooting();
        ClearGoals();
        Bot->ExecutingCriticalGoal = 0;
        Bot->ForceDecision();
        return;
    }
    APawn* P = Bot->Pawn;
    if (P->Physics == 2)
        return;
    if (MustDoDefensiveJump)
    {
        DoDefensiveJump();
        return;
    }
    Bot->EnableTurning(1, 1, 0);
    Bot->SetFocus(Bot->Enemy);
    Bot->CanDodgeNow = 1;
    IsMeleeAttacking = 0;
    Bot->ExecutingCriticalGoal = 0;
    AController* EnemyController = static_cast<APawn*>(Bot->Enemy)->Controller;
    const UBOOL bEnemyIsPlayer = EnemyController && EnemyController->IsA(APlayerController::StaticClass());
    UpdateEnemyInfo();

    INT Mask = 0;
    if (Bot->CanPathTo(Bot->Enemy))
    {
        Mask = 0x200;
        if (JumpDist > DistToEnemy)
            Mask = 0x208;
    }
    if (DistToEnemy > LungeDist && JumpDist > DistToEnemy && Bot->CanJumpTo(Bot->Enemy->Location))
        Mask |= 0x800;
    if (LungeDist >= DistToEnemy)
    {
        const FVector Root = P->GetAnimRootTranslation(FName(NAME_Lunge));
        const FVector Dest = P->Location + FRotationTranslationMatrix(P->Rotation, FVector(0.f, 0.f, 0.f)).TransformNormal(Root);
        if (Bot->CanMoveTo(Dest, Bot->Enemy))
            Mask |= 0x400;
    }
    if (Bot->CanThrowGrenadeTo(Bot->Enemy->Location))
        Mask |= 0x1000;

    INT Maneuver = 0;
    if (Mask & 0x1000)
        Maneuver = 0x1000;
    else if ((Mask & 0x800) && OffensiveJumpProbability > UnitRand())
        Maneuver = 0x800;
    else if ((Mask & 0x400) && UnitRand() > 0.8f)
        Maneuver = 0x400;
    else if (Mask & 8)
        Maneuver = 8;
    else if (Mask & 0x200)
        Maneuver = 0x200;
    LastManuver = Maneuver;

    switch (Maneuver)
    {
    case 8:
    {
        IsMeleeAttacking = 1;
        const INT Attacks = Bot->BurstCount;
        AddGoal(new(GetOuter()) UGOAL_MeleeAttack(Bot->Enemy, Attacks, Attacks * 2.f));
        const FLOAT Prob = bEnemyIsPlayer ? DefensiveJumpProbabilityForPlayer : DefensiveJumpProbability;
        if (!(Prob < UnitRand()))
            MustDoDefensiveJump = 1;
        break;
    }
    case 0x200:
        AddGoal(new(GetOuter()) UGOAL_Follow(Bot->Enemy, JumpDist, 1));
        break;
    case 0x400:
        Bot->FullStop();
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics((BYTE)2));
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 1));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_Lunge), NAME_None, 0, 1e10f, 0, 3));
        Bot->CanDodgeNow = 0;
        break;
    case 0x800:
        AddGoal(new(GetOuter()) UGOAL_JumpTo(Bot->Enemy));
        Bot->CanDodgeNow = 0;
        break;
    case 0x1000:
        Bot->CanDodgeNow = 0;
        Bot->ExecutingCriticalGoal = 1;
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 1));
        AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Focus, 0, 0, 0, 0));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_FireRockets), NAME_None, 0, 1e10f, 0, 3));
        AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Focus, 1, 1, 0, 0));
        break;
    default:
        if (P->CurrentIdleState != 5 && P->CurrentIdleState != 4 && 0.5f > UnitRand())
        {
            AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
            AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_EmoteSeeEnemy), NAME_None, 0, 1e10f, 0, 3));
        }
        AddGoal(new(GetOuter()) UGOAL_Sleep(0.5f));
        break;
    }
}

// ---------------------------------------------------------------------------------------------- drone

UBOOL UStateDroneAttack::ProcessStimulus(UStimulus* Stimulus)
{
    const INT Group = Stimulus->Group();
    if (Group == 0 || Group == 5 || Group == 14)
    {
        APawn* Instigator = Stimulus->Instigator;
        // CanDodge inlined without its pawn and bCanDodge tests
        if (Bot->Pawn->Physics == 2 || !Instigator || Bot->Pawn->GetRelationTowards(Instigator) != 0
            || !(Bot->Level->TimeSeconds > Bot->NextDodgeTime) || !Bot->CanDodgeNow)
            return 0;
        if (!((Instigator->Location - Bot->Pawn->Location).SizeSquared() < 4000000.f))
            return 0;
        Bot->DoStandingDodge(Instigator, nullptr);
        return 1;
    }
    if (Group != 16 || Stimulus->Instigator != Bot->Enemy)
        return 0;
    Bot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_EmoteSeeEnemy), NAME_None, 0, 1e10f, 0, 3));
    return 1;
}

UBOOL UStateDroneAttack::OnActivate()
{
    Bot->SetBestEnemy();
    if (Bot->Enemy)
    {
        Bot->InAttackState = 1;
        Bot->SetFocus(Bot->Enemy);
        Bot->SetPawnIdle(2);
        Bot->EnableTurning(1, 1, 0);
        if (Bot->EmoteProbability < UnitRand())
            PlaySpottedCue(Bot->Pawn, Bot->Enemy);
        else
            AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_EmoteSeeEnemy), NAME_None, 0, 1e10f, 0, 3));
    }
    return 1;
}

UBOOL UStateDroneAttack::OnShutdown()
{
    UStateAbstractAttack::OnShutdown();
    return 1;
}

void UStateDroneAttack::UpdateSelf(FLOAT DeltaTime)
{
    Bot->SetBestEnemy();
    if (ENEMY_LOST())
    {
        Bot->StopShooting();
        ClearGoals();
        Bot->ExecutingCriticalGoal = 0;
        Bot->ForceDecision();
        return;
    }
    APawn* P = Bot->Pawn;
    if (P->Physics == 2)
        return;
    Bot->SetFocus(Bot->Enemy);
    Bot->CanDodgeNow = 1;
    IsMeleeAttacking = 0;
    Bot->ExecutingCriticalGoal = 0;
    UpdateEnemyInfo();

    INT Mask = 0;
    if (Bot->CanPathTo(Bot->Enemy))
    {
        // no weapon check on the xbox either.
        if (DistToEnemy > P->Weapon->OptimalDist)
            Mask = 0x200;
        Mask |= 0x100;
    }
    if (P->Weapon->MeleeRange > DistToEnemy)
        Mask |= 8;
    if (!(DistToEnemy > LungeDist))
    {
        const FVector Dest = P->Location + P->Rotation.Vector() * 386.f;
        if (LastManuver != 0x400 && Bot->CanMoveTo(Dest, Bot->Enemy))
            Mask |= 0x400;
    }

    INT Maneuver = 0;
    if (Bot->CanThrowGrenadeTo(Bot->Enemy->Location))
        Mask |= 0x1000;
    else if ((Mask & 0x400) && UnitRand() > 0.8f)
        Maneuver = 0x400;
    else if (Mask & 8)
        Maneuver = 8;
    // a path overrides the lunge and the melee chosen above.
    if (Mask & 0x1000)
        Maneuver = 0x1000;
    else if (Mask & 0x100)
        Maneuver = 0x100;
    else if (Mask & 0x200)
        Maneuver = 0x200;
    LastManuver = Maneuver;

    switch (Maneuver)
    {
    case 0x100:
        AddGoal(new(GetOuter()) UGOAL_Follow(Bot->Enemy, P->Weapon->MeleeRange, 1));
        // fall through
    case 8:
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 1));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_MeleeAttack), NAME_None, 0, 1e10f, 0, 3));
        break;
    case 0x200:
        // no grenade check on the xbox either.
        AddGoal(new(GetOuter()) UGOAL_Follow(Bot->Enemy, P->CurrentGrenade->ValidRange.Max, 1));
        break;
    case 0x400:
        Bot->FullStop();
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics((BYTE)2));
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 1));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_Lunge), NAME_None, 0, 1e10f, 0, 3));
        Bot->CanDodgeNow = 0;
        break;
    case 0x1000:
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
        AddGoal(new(GetOuter()) UGOAL_ThrowGrenade(FName(NAME_ThrowGrenade)));
        break;
    default:
        AddGoal(new(GetOuter()) UGOAL_Sleep(0.5f));
        break;
    }
}

// ---------------------------------------------------------------------------------------------- spider droid

UBOOL UStateSpiderDroidAttack::ProcessStimulus(UStimulus* Stimulus)
{
    if (Stimulus->Group() != 5 || !bCanBlockNow || Bot->Level->TimeSeconds < NextDefenseTime)
        return 0;
    APawn* P = Bot->Pawn;
    const FVector ToStim = Stimulus->Location - P->Location;
    if (!(ToStim.Size() < 500.f))
        return 0;
    const FVector Dir = ToStim.SafeNormal();
    const FVector Forward = P->Rotation.Vector();
    if (!((Forward | Dir) > 0.f))
        return 0;
    ClearGoals();
    AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(nullptr, 0, 0, 0, 0));
    AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_EnterDefensiveBreathe), NAME_None, 0, 1e10f, 0, 3));
    if (Scanner)
    {
        Scanner->Invulnerable = 0;
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_ScanArea), NAME_None, 0, 1e10f, 0, 3));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_FireRockets), NAME_None, 0, 1e10f, 0, 3));
    }
    else
    {
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_DefensiveBreathe), NAME_None, 0, 1e10f, 0, 3));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_DefensiveBreathe), NAME_None, 0, 1e10f, 0, 3));
    }
    AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_ExitDefensiveBreathe), NAME_None, 0, 1e10f, 0, 3));
    AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Enemy, 1, 1, 0, 0));
    NextDefenseTime = Bot->Level->TimeSeconds + MinDefenseInterval;
    return 1;
}

UBOOL UStateSpiderDroidAttack::OnActivate()
{
    Bot->SetBestEnemy();
    Bot->InAttackState = 1;
    Bot->SetFocus(Bot->Enemy);
    Bot->EnableTurning(1, 1, 0);
    Bot->SetPawnIdle(2);
    Bot->ReserveNode(Bot->Pawn->GetAnchor());
    APawn* P = Bot->Pawn;
    if (P->Flashlight)
    {
        // 0x00042409. the flashlight's script TurnOff.
        static FName NAME_TurnOff(TEXT("TurnOff"), FNAME_Intrinsic);
        P->Flashlight->ProcessEvent(P->Flashlight->FindFunctionChecked(NAME_TurnOff), nullptr);
    }
    static FName NAME_scanner(TEXT("scanner"), FNAME_Intrinsic);
    for (INT i = 0; i < P->Attached.Num(); i++)
    {
        AActor* Child = P->Attached[i];
        if (Child && !Child->bDeleteMe && Child->AttachmentBone == NAME_scanner && Child->IsA(AAccessory::StaticClass()))
        {
            Scanner = static_cast<AAccessory*>(Child);
            break;
        }
    }
    return 1;
}

UBOOL UStateSpiderDroidAttack::OnShutdown()
{
    UStateAbstractAttack::OnShutdown();
    Bot->ReserveNode(nullptr);
    return 1;
}

UBOOL UStateSpiderDroidAttack::UpdatePre(FLOAT DeltaTime)
{
    if (Bot->Level->TimeSeconds > NextBlinkTime)
    {
        FPlayAnim Anim;
        Anim.Sequence = FName(NAME_EyeBlink);
        Anim.Bone = FName(NAME_eyelid);
        Anim.Channel = 4;
        Bot->Pawn->PlayAnim(Anim);
        NextBlinkTime = BlinkInterval.GetRand() + Bot->Level->TimeSeconds;
    }
    return 1;
}

void UStateSpiderDroidAttack::UpdateSelf(FLOAT DeltaTime)
{
    Bot->SetBestEnemy();
    if (ENEMY_LOST())
    {
        ClearGoals();
        Bot->ExecutingCriticalGoal = 0;
        Bot->ForceDecision();
        Bot->StopShooting();
        return;
    }
    Bot->SetFocus(Bot->Enemy);
    Bot->EnableTurning(1, 1, 0);
    UpdateEnemyInfo();
    bCanBlockNow = bCanBlock;
    Bot->ExecutingCriticalGoal = 0;
    if (Scanner)
        Scanner->Invulnerable = 1;

    INT Mask = 0;
    APawn* P = Bot->Pawn;
    if (CanSeeEnemy && (P->Rotation.Vector() | DirToEnemy) > ShotRange)
        Mask = 2;
    AWeapon* Grenade = P->CurrentGrenade;
    const FLOAT Now = Bot->Level->TimeSeconds;
    if (Grenade && Scanner && DistToEnemy >= Grenade->ValidRange.Min && Grenade->ValidRange.Max >= DistToEnemy
        && Now > Bot->NextGrenadeTime && Bot->GrenadeProbability >= UnitRand())
        Mask |= bCanBlock ? 0x1000 : 0x8000000;
    if (Bot->CanStep(3, nullptr) && UnitRand() > 0.95f)
        Mask |= 0x10;
    if (Bot->CanStep(4, nullptr) && UnitRand() > 0.95f)
        Mask |= 0x20;
    if (Bot->Level->TimeSeconds >= NextProxDefTime)
    {
        INT Count = 0;
        for (AController* C = Bot->Level->ControllerList; C; C = C->nextController)
        {
            APawn* Other = C->Pawn;
            if (!Other || Other == P || Other->bHidden || !Other->IsValidEnemy())
                continue;
            if (!((P->Location - Other->Location).SizeSquared() < ProxDefRange * ProxDefRange))
                continue;
            if (C->IsA(APlayerController::StaticClass()))
                Count = ProxDefNPCThreshold;
            else
                Count++;
        }
        if (Count >= ProxDefNPCThreshold)
            Mask |= 0x1000000;
    }

    INT Maneuver = 0;
    if (Mask & 0x1000000)
        Maneuver = 0x1000000;
    else if (Mask & 0x30)
    {
        if ((Mask & 0x30) == 0x30)
            Maneuver = UnitRand() > 0.5f ? 0x10 : 0x20;
        else
            Maneuver = (Mask & 0x10) ? 0x10 : 0x20;
    }
    else if (Mask & 0x1000)
        Maneuver = 0x1000;
    else if (Mask & 0x8000000)
        Maneuver = 0x8000000;
    else if (Mask & 2)
        Maneuver = 2;
    LastManuver = Maneuver;

    switch (Maneuver)
    {
    case 2:
    {
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
        AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Focus, 1, 0, 0, 0));
        for (INT Shots = appCeil(UnitRand() * (FLOAT)Bot->BurstCount); Shots > 0; Shots--)
            AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_Fire), NAME_None, 0, 1e10f, 0, 3));
        break;
    }
    case 0x10:
    case 0x20:
        AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Focus, 1, 0, 0, 0));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(Maneuver == 0x10 ? NAME_StepLeft : NAME_StepRight), NAME_None, 0, 1e10f, 0, 3));
        AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Focus, 1, 1, 0, 0));
        return;
    case 0x1000:
    case 0x8000000:
    {
        bCanBlockNow = 0;
        Bot->ExecutingCriticalGoal = 1;
        if (Scanner)
            Scanner->Invulnerable = 0;
        Bot->NextGrenadeTime = Bot->Level->TimeSeconds + Bot->MinGrenadeTime;
        AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Focus, 0, 0, 0, 0));
        const UBOOL bBlock = Maneuver == 0x1000;
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(bBlock ? NAME_EnterDefensiveBreathe : NAME_EnterStandRocketBreathe), NAME_None, 0, 1e10f, 0, 3));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(bBlock ? NAME_ScanArea : NAME_StandScanArea), NAME_None, 0, 1e10f, 0, 3));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(bBlock ? NAME_FireRockets : NAME_StandRocketFire), NAME_None, 0, 1e10f, 0, 3));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(bBlock ? NAME_ExitDefensiveBreathe : NAME_ExitStandRocketBreathe), NAME_None, 0, 1e10f, 0, 3));
        break;
    }
    case 0x1000000:
        NextProxDefTime = Bot->Level->TimeSeconds + ProxDefMinInterval;
        AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Focus, 0, 0, 0, 0));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_ProximityDefense), NAME_None, 0, 1e10f, 0, 3));
        AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Focus, 1, 1, 0, 0));
        return;
    default:
        AddGoal(new(GetOuter()) UGOAL_Sleep(0.5f));
        return;
    }
    AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Focus, 1, 1, 0, 0));
    AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
    AddGoal(new(GetOuter()) UGOAL_Sleep(1.5f));
}

// ---------------------------------------------------------------------------------------------- berserk

UBOOL UStateBerserk::OnActivate()
{
    Bot->SetBestEnemy();
    AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
    Bot->InAttackState = 1;
    Bot->SetPawnIdle(3);
    APawn* P = Bot->Pawn;
    P->GroundSpeed = 495.f;
    for (INT i = 0; i < Bot->States.Num(); i++)
    {
        UStateObject* Other = Bot->States[i];
        if (Other && Other->IsA(UStateAbstractAttack::StaticClass()) && Other != this)
            Other->Enabled = 0;
    }
    if (P->FinishingMoves.Num() > 0)
        P->FinishingMoves[0].Animation = FName(TEXT("CommandoFinishBerserkFront"), FNAME_Add);
    AWeapon* Knives = WeaponChange(P->Inventory, 0, 1);
    if (Knives && Knives != P->Weapon)
    {
        static FName NAME_EmoteDrawKnives(TEXT("EmoteDrawKnives"), FNAME_Intrinsic);
        FPlayAnim Anim;
        Anim.Sequence = NAME_EmoteDrawKnives;
        Anim.Bone = FName(NAME_Fire);
        Anim.Channel = 3;
        P->PlayAnim(Anim);
        if (P->bTossWeaponOnDeath)
            TossWeapon(P, P->Weapon, FVector(0.f, 0.f, 0.f));
        P->PendingWeapon = Knives;
        ChangedWeapon(P);
    }
    P->ArmorFactor = BerserkDamageFactor;
    return 1;
}

UBOOL UStateBerserk::OnShutdown()
{
    UStateAbstractAttack::OnShutdown();
    return 1;
}

FLOAT UStateBerserk::EstimateUtility(ACTBot* InBot, const ULocalSituation* Situation)
{
    AActor* Target = Situation->BestTarget;
    if (!Target || !Target->IsValidEnemy())
        return 0.f;
    APawn* P = InBot->Pawn;
    if (InBot->Level->Reachable(P->GetAnchor(), Target->GetAnchor(), Bot->Pawn, 0)
        && InBot->Level->Reachable(P->GetAnchor(), Target->GetAnchor(), (BYTE)2)
        && MaxBerserkRange * MaxBerserkRange > Situation->ClosestEnemyDistSqr
        && P->MaxHealth * BerserkThreshold > P->Health)
        return 0.9f;
    return 0.59f;
}

void UStateBerserk::UpdateSelf(FLOAT DeltaTime)
{
    Bot->SetBestEnemy();
    if (ENEMY_LOST())
    {
        ClearGoals();
        Bot->ExecutingCriticalGoal = 0;
        Bot->ForceDecision();
        Bot->StopShooting();
        return;
    }
    Bot->EnableTurning(1, 1, 0);
    Bot->SetFocus(Bot->Enemy);
    Bot->CanDodgeNow = 1;
    if (Bot->Level->Reachable(Bot->Pawn->GetAnchor(), Bot->Enemy->GetAnchor(), Bot->Pawn, 0))
    {
        AddGoal(new(GetOuter()) UGOAL_MeleeAttack(Bot->Enemy, -1, 10.f));
        return;
    }
    AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
    AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_EmoteSeeEnemy), NAME_None, 0, 1e10f, 0, 3));
    AddGoal(new(GetOuter()) UGOAL_Sleep(1.f));
}

// ---------------------------------------------------------------------------------------------- freak out

UBOOL UStateFreakOut::OnActivate()
{
    Bot->Run(1);
    Bot->EnableTurning(1, 1, 0);
    Bot->SetFocus(Bot->Pawn);
    EndTime = Bot->Level->TimeSeconds + Time;
    Bot->bCanDecelerate = 0;
    APawn* P = Bot->Pawn;
    if (P->Weapon)
    {
        WeaponServerFire(P->Weapon);
        Bot->bFire = 1;
    }
    // written directly: no SetRotation, so no collision check.
    P->Rotation = FRotator(0, appRand() % 0xffff, 0);
    return 1;
}

void UStateFreakOut::UpdateSelf(FLOAT DeltaTime)
{
    APawn* P = Bot->Pawn;
    P->moveToward(P->Location + P->Rotation.Vector() * 1000.f, nullptr);
}

// ---------------------------------------------------------------------------------------------- heavy

UBOOL UStateHeavyAttack::ProcessStimulus(UStimulus* Stimulus)
{
    APawn* P = Bot->Pawn;
    const INT Group = Stimulus->Group();
    if (Group == 5)
    {
        if (NextShieldTime == -1.f || !(Bot->Level->TimeSeconds > NextShieldTime) || Bot->ReflexGoals->Head)
            return 0;
        FVector Dir(Stimulus->Location.X - P->Location.X, Stimulus->Location.Y - P->Location.Y, 0.f);
        const FLOAT Dist = Dir.Size2D();
        if (Dist != 0.f)
            Dir = Dir * (1.f / Dist);
        if (!(Dist < 500.f))
            return 0;
        // subject is read here before the null test below, as on the xbox.
        const FVector& SubjectVel = Stimulus->Subject->Velocity;
        if (!(SubjectVel.X * SubjectVel.X + SubjectVel.Y * SubjectVel.Y < 65536.f))
            return 0;
        if ((P->Rotation.Vector() | Dir) > 0.5f)
        {
            static FName NAME_shield(TEXT("shield"), FNAME_Intrinsic);
            Bot->FullStop();
            Bot->StopShooting();
            Bot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(nullptr, 0, 0, 0, 0));
            Bot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_shield, NAME_None, 0, 1e10f, 0, 3));
            Bot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Enemy, 1, 1, 0, 0));
            P->ArmorFactor = Clamp(ShieldFactor, 0.f, 1.f);
            // NextShieldTime is added to itself, not MinShieldTime.
            NextShieldTime = Bot->Level->TimeSeconds + NextShieldTime;
            return 1;
        }
        if (!Stimulus->Subject)
            return 1;
        const UBOOL bSavedDodge = Bot->CanDodgeNow;
        Bot->CanDodgeNow = 1;
        if (Bot->CanDodge())
        {
            const FVector Local = P->WorldToLocal().TransformFVector(Stimulus->Subject->Location);
            const FName Anim(Local.Y > 0.f ? NAME_DodgeLeft : NAME_DodgeRight);
            const FVector Forward = P->Rotation.Vector();
            const FVector Right(Forward.Y, -Forward.X, 0.f);
            const FVector Root = P->GetAnimRootTranslation(Anim);
            if (Bot->CanMoveTo(P->Location + Right * Root.Y, nullptr))
            {
                Bot->StopShooting();
                Bot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_PlayAnim(Anim, NAME_None, 0, 1e10f, 0, 3));
                Bot->NextDodgeTime = Bot->Level->TimeSeconds + Bot->MinDodgeTime;
            }
        }
        Bot->CanDodgeNow = bSavedDodge;
        return 1;
    }
    if (Group == 13)
    {
        APawn* Droid = Stimulus->Instigator;
        if (LastManuver == 0x8000000 || !HatesDroids || Bot->ReflexGoals->Head || !Droid || Droid->bDeleteMe)
            return 0;
        const FName NAME_BattleDroid(TEXT("BattleDroid"), FNAME_Add);
        UClass* C = Droid->GetClass();
        while (C && C->GetFName() != NAME_BattleDroid)
            C = C->GetSuperClass();
        if (!C || !(Droid->Health > 0.f))
            return 0;
        const FVector Dir = (Droid->Location - P->Location).SafeNormal();
        if (!((P->Rotation.Vector() | Dir) > 0.5f))
            return 0;
        Bot->StopShooting();
        Bot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_TurnTo(Droid, 1));
        Bot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_MeleeAttack), NAME_None, 0, 1e10f, 0, 3));
        return 1;
    }
    if (Group != 0 && Group != 14)
        return 0;
    APawn* Instigator = Stimulus->Instigator;
    if (P->Physics == 2 || !Bot->CanDodge() || !Instigator || P->GetRelationTowards(Instigator) != 0)
        return 0;
    if (!((Instigator->Location - P->Location).SizeSquared() < 4000000.f))
        return 0;
    Bot->DoStandingDodge(Instigator, nullptr);
    return 1;
}

UBOOL UStateHeavyAttack::OnActivate()
{
    Bot->SetBestEnemy();
    if (Bot->Enemy)
    {
        Bot->InAttackState = 1;
        Bot->SetFocus(Bot->Enemy);
        Bot->SetPawnIdle(2);
        Bot->EnableTurning(1, 1, 0);
        if (Bot->EmoteProbability < UnitRand())
            PlaySpottedCue(Bot->Pawn, Bot->Enemy);
        else
            AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_EmoteSeeEnemy), NAME_None, 0, 1e10f, 0, 3));
    }
    Bot->Pawn->bCanRun = 0;
    Bot->Pawn->eventSetWalking(1);
    return 1;
}

UBOOL UStateHeavyAttack::OnShutdown()
{
    APawn* P = Bot->Pawn;
    P->bCanRun = static_cast<APawn*>(P->GetClass()->GetDefaultObject())->bCanRun;
    UStateAbstractAttack::OnShutdown();
    return 1;
}

void UStateHeavyAttack::UpdateSelf(FLOAT DeltaTime)
{
    Bot->SetBestEnemy();
    if (ENEMY_LOST())
    {
        ClearGoals();
        Bot->ExecutingCriticalGoal = 0;
        Bot->ForceDecision();
        Bot->StopShooting();
        return;
    }
    NextManuverTime = 0.f;
    Bot->EnableTurning(1, 1, 0);
    Bot->SetFocus(Bot->Enemy);
    Bot->CanDodgeNow = 1;
    Bot->CanReloadNow = 1;
    UpdateEnemyInfo();
    APawn* P = Bot->Pawn;
    if (Bot->ShouldReloadSoon)
    {
        Bot->FullStop();
        Bot->ShouldReloadSoon = 0;
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_Reload), P->bIsCrouched ? FName(NAME_Fire) : FName(NAME_None), 0, 1e10f, 0, 3));
        P->Weapon->eventForceReload();
        return;
    }

    AWeapon* Weapon = P->Weapon;
    const FLOAT EnemyRadius = Bot->Enemy->CollisionRadius;
    const FLOAT CloseDist = (P->CollisionRadius + EnemyRadius) * 1.2f;
    INT Mask = 0;
    if (Weapon->MeleeRange + EnemyRadius > DistToEnemy)
        Mask = 8;
    if (LastManuver != 0x200 && DistToEnemy > Weapon->OptimalDist)
        Mask |= 0x200;
    if (CanSeeEnemy && Weapon->OptimalDist > DistToEnemy)
    {
        if (LastManuver != 2)
            Mask |= 2;
        else if (DistToEnemy > CloseDist)
            Mask |= 0x100;
    }
    if (Bot->CanStep(3, nullptr))
        Mask |= 0x10;
    if (Bot->CanStep(4, nullptr))
        Mask |= 0x20;
    AWeapon* Grenade = P->CurrentGrenade;
    if (CanSeeEnemy && Grenade && DistToEnemy > Grenade->ValidRange.Min && Grenade->ValidRange.Max > DistToEnemy
        && Bot->Level->TimeSeconds > Bot->NextGrenadeTime && Bot->GrenadeProbability > UnitRand()
        && Bot->IsClearTo(Bot->Enemy->Location, 1, 0, FVector(0.f, 0.f, 0.f), nullptr))
        Mask |= 0x8000000;

    INT Maneuver = 0;
    if (Mask & 8)
        Maneuver = 8;
    else if (Mask & 0x8000000)
        Maneuver = 0x8000000;
    else if (Mask & 0x200)
        Maneuver = 0x200;
    else if (Mask & 0x100)
        Maneuver = 0x100;
    else if (Mask & 2)
        Maneuver = 2;
    else if ((Mask & 0x30) == 0x30)
        Maneuver = UnitRand() > 0.5f ? 0x20 : 0x10;
    else if (Mask & 0x20)
        Maneuver = 0x20;
    else if (Mask & 0x10)
        Maneuver = 0x10;
    LastManuver = Maneuver;

    switch (Maneuver)
    {
    case 2:
        Bot->FullStop();
        Bot->CanDodgeNow = 0;
        P->bDisallowPainAnims = 1;
        if (P->Weapon && P->Weapon->ReloadCount > 0 && P->Weapon->ReloadCount < Bot->BurstCount)
        {
            AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_Reload), NAME_None, 0, 1e10f, 0, 3));
            P->Weapon->eventForceReload();
        }
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_Load), NAME_None, 0, 1e10f, 0, 3));
        AddGoal(new(GetOuter()) UGOAL_Shoot((INT)-2));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_Holster), NAME_None, 0, 1e10f, 0, 3));
        break;
    case 8:
        Bot->FullStop();
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 1));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_MeleeAttack), NAME_None, 0, 1e10f, 0, 3));
        break;
    case 0x10:
    case 0x20:
        Bot->CanReloadNow = 0;
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(Maneuver == 0x10 ? NAME_StepLeft : NAME_StepRight), NAME_None, 0, 1e10f, 0, 3));
        AddGoal(new(GetOuter()) UGOAL_Shoot(5.f, -2));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(Maneuver == 0x10 ? NAME_StepRight : NAME_StepLeft), NAME_None, 0, 1e10f, 0, 3));
        break;
    case 0x100:
    {
        const FLOAT Keep = DistToEnemy - MoveIntervalDist;
        AddGoal(new(GetOuter()) UGOAL_Follow(Bot->Enemy, Keep >= CloseDist ? Keep : CloseDist, 1));
        NextManuverTime = Bot->Level->TimeSeconds + MaxManuverTime;
        break;
    }
    case 0x200:
        if (P->Weapon->ValidRange.Max >= DistToEnemy)
        {
            AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
            AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_Load), NAME_None, 0, 1e10f, 0, 3));
            AddGoal(new(GetOuter()) UGOAL_Shoot((INT)-1));
            AddGoal(new(GetOuter()) UGOAL_Follow(Bot->Enemy, P->Weapon->OptimalDist * 0.8f, 1));
            AddGoal(new(GetOuter()) UGOAL_Shoot((INT)0));
        }
        else
            AddGoal(new(GetOuter()) UGOAL_Follow(Bot->Enemy, P->Weapon->ValidRange.Max * 0.8f, 1));
        break;
    case 0x8000000:
        Bot->FullStop();
        P->bDisallowPainAnims = 1;
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
        AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Focus, 1, 0, 0, 0));
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics(UGOAL_ChangePhysics::CrouchOnly, 1));
        AddGoal(new(GetOuter()) UGOAL_Sleep(1.5f));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(TEXT("CrouchFire"), FNAME_Add), NAME_None, 0, 1e10f, 0, 3));
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics(UGOAL_ChangePhysics::CrouchOnly, 0));
        AddGoal(new(GetOuter()) UGOAL_Sleep(1.5f));
        AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Focus, 1, 1, 0, 0));
        Bot->NextGrenadeTime = Bot->Level->TimeSeconds + Bot->MinGrenadeTime;
        NextShieldTime = Bot->Level->TimeSeconds + 4.5f;
        break;
    default:
        AddGoal(new(GetOuter()) UGOAL_Sleep(0.5f));
        break;
    }
}

// ---------------------------------------------------------------------------------------------- trandoshan

void UStateTrandoshanAttack::OnResume()
{
    ClearGoals();
    ANavigationPoint* Cover = Bot->GetReservedCover();
    if (!Cover)
        return;
    const FLOAT Radius = Bot->Pawn->CollisionRadius;
    if ((Cover->Location - Bot->Pawn->Location).SizeSquared() > Radius * Radius)
        Bot->ReserveNode(nullptr);
}

UBOOL UStateTrandoshanAttack::OnActivate()
{
    Bot->SetBestEnemy();
    if (!Bot->Enemy)
        return 1;
    Bot->InAttackState = 1;
    Bot->SetFocus(Bot->Enemy);
    Bot->SetPawnIdle(2);
    Bot->EnableTurning(1, 1, 0);
    AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 1));
    if (Bot->Pawn->bIsSquadLeader && Bot->bCanGesture)
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(AttackGesture, NAME_None, 0, 1e10f, 0, 3));
    else if (Bot->EmoteProbability < UnitRand())
        PlaySpottedCue(Bot->Pawn, Bot->Enemy);
    else
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_EmoteSeeEnemy), NAME_None, 0, 1e10f, 0, 3));
    NextToggleAttackTime = MinStepInterval * UnitRand() + Bot->Level->TimeSeconds;
    Bot->NextGrenadeTime = Bot->MinGrenadeTime * UnitRand() + Bot->Level->TimeSeconds;
    return 1;
}

UBOOL UStateTrandoshanAttack::OnShutdown()
{
    Bot->ReserveNode(nullptr);
    Bot->Pawn->bWantsToCrouch = 0;
    UStateAbstractAttack::OnShutdown();
    return 1;
}

void UStateTrandoshanAttack::UpdateSelf(FLOAT DeltaTime)
{
    Bot->SetBestEnemy();
    if (!Bot->Enemy || !Bot->Pawn || !Bot->Pawn->Weapon || !Bot->Enemy->IsValidEnemy())
    {
        ClearGoals();
        Bot->ExecutingCriticalGoal = 0;
        Bot->ForceDecision();
        Bot->StopShooting();
        return;
    }
    UpdateEnemyInfo();
    Bot->EnableTurning(1, 1, 0);
    Bot->SetFocus(Bot->Enemy);
    Bot->CanReloadNow = 1;
    Bot->CanDodgeNow = 1;
    APawn* P = Bot->Pawn;
    if (Bot->ShouldReloadSoon)
    {
        Bot->FullStop();
        Bot->ShouldReloadSoon = 0;
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_Reload), P->bIsCrouched ? FName(NAME_Fire) : FName(NAME_None), 0, 1e10f, 0, 3));
        P->Weapon->eventForceReload();
        return;
    }

    INT Mask = 0;
    UBOOL bHighCover = 0;
    ANavigationPoint* Anchor = P->GetAnchor();
    ANavigationPoint* NewCover = nullptr;
    ACoverPoint* Reserved = Bot->GetReservedCover();
    const UBOOL bKeepCover = Reserved
        && !((P->Location - Reserved->Location).SizeSquared() > 10000.f)
        && Reserved->IsValidForTarget(Bot->Enemy->Location);
    if (!bKeepCover)
    {
        if (Reserved)
            Bot->ReserveNode(nullptr);
        NextMoveModeTime = Bot->Level->TimeSeconds + Bot->CoverBoredomTime;
        if (Anchor)
        {
            const FLOAT Optimal = P->Weapon->OptimalDist;
            const FVector Origin = DistToEnemy > Optimal ? Bot->Enemy->Location + DirToEnemy * Optimal : P->Location;
            NewCover = Bot->FindBestCoverpoint(Bot->Enemy->Location, Origin, P->Weapon->AmmoType->Range, FavorDefensiveCover, 1, 1, 0, 0);
            if (NewCover && Bot->Level->Reachable(Anchor, NewCover, (BYTE)0))
            {
                Mask = 0x800000;
                const FLOAT NewHeight = static_cast<ACoverPoint*>(NewCover)->CoverHeight;
                if (NewHeight >= P->CrouchHeight * 1.5f
                    && static_cast<APawn*>(P->GetClass()->GetDefaultObject())->CollisionHeight * 2.f > NewHeight)
                    bHighCover = 1;
            }
        }
    }
    if (LastManuver != 8 && P->Weapon && P->Weapon->MeleeRange > DistToEnemy)
        Mask |= 8;

    Reserved = Bot->GetReservedCover();
    if (!Reserved)
    {
        if (Bot->Level->Reachable(Anchor, Bot->Enemy->GetAnchor(), P, 0))
        {
            Mask |= 0x100;
            if (DistToEnemy > P->Weapon->OptimalDist)
                Mask |= 0x200;
        }
        if (CanSeeEnemy)
        {
            Mask |= UnitRand() > 0.5f ? 4 : 2;
            if (Bot->Level->TimeSeconds >= NextToggleAttackTime && (P->Rotation.Vector() | DirToEnemy) > 0.5f)
            {
                if (LastManuver != 0x10 && Bot->CanStep(3, nullptr))
                    Mask |= 0x10;
                if (LastManuver != 0x20 && Bot->CanStep(4, nullptr))
                    Mask |= 0x20;
            }
        }
        if (LastManuver != 0x1000 && CanSeeEnemy && Bot->CanThrowGrenadeTo(Bot->Enemy->Location))
            Mask |= 0x1000;
    }
    else
    {
        if (Reserved->CoverHeight >= P->CrouchHeight * 1.5f
            && static_cast<APawn*>(P->GetClass()->GetDefaultObject())->CollisionHeight * 2.f > Reserved->CoverHeight)
            bHighCover = 1;
        if (LastManuver != 2 && P->GunHeight > Reserved->CoverHeight)
            Mask |= 2;
        if (LastManuver != 0x1000 && Bot->CanThrowGrenadeTo(Bot->Enemy->Location))
            Mask |= 0x1000;
        // the enemy offset is not normalized here.
        const FVector CoverDir = Reserved->Rotation.Vector();
        if ((CoverDir | (Bot->Enemy->Location - P->Location)) > 0.2f)
        {
            if (P->bCanLean && LastManuver != 0x8000 && LastManuver != 0x10000)
            {
                const FVector Lean = FVector(-CoverDir.Y, CoverDir.X, 0.f) * P->LeanDistance;
                FCheckResult Hit(1.f);
                if (LastManuver != 0x10000 && Reserved->CanLeanRight)
                {
                    Bot->XLevel->SingleLineCheck(Hit, P, Bot->Enemy->LOSTestLocation(), P->Location + Lean, 0x286, FVector(0.f, 0.f, 0.f));
                    if (!Hit.Actor || Hit.Actor == Bot->Enemy)
                        Mask |= 0x10000;
                }
                if (LastManuver != 0x8000 && Reserved->CanLeanLeft)
                {
                    Bot->XLevel->SingleLineCheck(Hit, P, Bot->Enemy->LOSTestLocation(), P->Location - Lean, 0x286, FVector(0.f, 0.f, 0.f));
                    if (!Hit.Actor || Hit.Actor == Bot->Enemy)
                        Mask |= 0x8000;
                }
            }
            if (P->bCanSideStep && LastManuver != 0x10 && LastManuver != 0x20 && Bot->Level->TimeSeconds >= NextToggleAttackTime)
            {
                if (Bot->CanStep(4, Reserved))
                    Mask |= 0x20;
                if (LastManuver != 0x10 && Bot->CanStep(3, Reserved))
                    Mask |= 0x10;
            }
        }
    }

    INT Maneuver = 0;
    if (Mask & 8)
        Maneuver = 8;
    else if (Mask & 0x800000)
        Maneuver = 0x800000;
    else if (Mask & 0x200)
        Maneuver = 0x200;
    else if (Mask & 0x1000)
        Maneuver = 0x1000;
    else if ((Mask & 0x18000) == 0x18000)
        Maneuver = UnitRand() > 0.5f ? 0x10000 : 0x8000;
    else if (Mask & 0x10000)
        Maneuver = 0x10000;
    else if (Mask & 0x8000)
        Maneuver = 0x8000;
    else if ((Mask & 0x30) == 0x30)
        Maneuver = UnitRand() > 0.5f ? 0x20 : 0x10;
    else if (Mask & 0x20)
        Maneuver = 0x20;
    else if (Mask & 0x10)
        Maneuver = 0x10;
    else if (Mask & 2)
        Maneuver = 2;
    else if (Mask & 4)
        Maneuver = 4;
    else if (Mask & 0x100)
        Maneuver = 0x100;
    LastManuver = Maneuver;

    switch (Maneuver)
    {
    case 2:
    case 4:
    {
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics(UGOAL_ChangePhysics::CrouchOnly, Maneuver == 4));
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
        AWeapon* Weapon = P->Weapon;
        AddGoal(new(GetOuter()) UGOAL_Shoot(Weapon->ShotDelay * Weapon->BurstCount * 1.5f, (INT)(Weapon->BurstCount * 1.5f)));
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics(UGOAL_ChangePhysics::CrouchOnly, bHighCover));
        break;
    }
    case 8:
        Bot->FullStop();
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics(UGOAL_ChangePhysics::CrouchOnly, 0));
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 1));
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_MeleeAttack), NAME_None, 0, 1e10f, 0, 3));
        break;
    case 0x10:
    case 0x20:
        if (P->Weapon && P->Weapon->ReloadCount < Bot->BurstCount)
        {
            AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_Reload), NAME_None, 0, 1e10f, 0, 3));
            P->Weapon->eventForceReload();
        }
        Bot->CanReloadNow = 0;
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics(UGOAL_ChangePhysics::CrouchOnly, 0));
        Bot->DoStep(Maneuver == 0x20 ? 4 : 3, Bot->GetReservedCover() != nullptr, nullptr);
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics(UGOAL_ChangePhysics::CrouchOnly, bHighCover));
        NextToggleAttackTime = Bot->Level->TimeSeconds + MinStepInterval;
        break;
    case 0x100:
    case 0x200:
    {
        const FLOAT MinDist = Maneuver == 0x100 ? P->Weapon->MeleeRange : P->Weapon->OptimalDist * 0.9f;
        if (P->Weapon && P->Weapon->ValidRange.Max >= DistToEnemy)
            AddGoal(new(GetOuter()) UGOAL_Shoot((INT)-1));
        AddGoal(new(GetOuter()) UGOAL_Follow(Bot->Enemy, MinDist, 1));
        AddGoal(new(GetOuter()) UGOAL_Shoot((INT)0));
        break;
    }
    case 0x1000:
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics(UGOAL_ChangePhysics::CrouchOnly, 0));
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 0));
        AddGoal(new(GetOuter()) UGOAL_ThrowGrenade(FName(NAME_ThrowGrenade)));
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics(UGOAL_ChangePhysics::CrouchOnly, bHighCover));
        break;
    case 0x8000:
    case 0x10000:
    {
        Bot->CanReloadNow = 0;
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics(UGOAL_ChangePhysics::CrouchOnly, bHighCover));
        AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Focus, 1, 0, 0, 0));
        EName Anim;
        if (Maneuver == 0x10000)
            Anim = bHighCover ? NAME_CrouchLeanRight : NAME_LeanRight;
        else
            Anim = bHighCover ? NAME_CrouchLeanLeft : NAME_LeanLeft;
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(Anim), NAME_None, 0, 1e10f, 0, 3));
        AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Focus, 1, 1, 0, 0));
        break;
    }
    case 0x800000:
    {
        Bot->ReserveNode(NewCover);
        AWeapon* Weapon = P->Weapon;
        if (Weapon && static_cast<AWeapon*>(Weapon->GetClass()->GetDefaultObject())->ReloadCount * 0.2f > (FLOAT)Weapon->ReloadCount)
        {
            AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_Reload), NAME_None, 0, 1e10f, 0, 3));
            P->Weapon->eventForceReload();
        }
        AddGoal(new(GetOuter()) UGOAL_Shoot((INT)-1));
        AddGoal(new(GetOuter()) UGOAL_Goto(NewCover, 0.f));
        AddGoal(new(GetOuter()) UGOAL_Shoot((INT)0));
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics(UGOAL_ChangePhysics::CrouchOnly, bHighCover));
        break;
    }
    default:
        AddGoal(new(GetOuter()) UGOAL_Sleep(0.5f));
        LastManuver = 0;
        break;
    }

    if (LastManuver == 0x800000)
        return;
    Reserved = Bot->GetReservedCover();
    if (!Reserved)
        return;
    if (!bHighCover && (CanSeeEnemy || !(Reserved->CoverHeight >= Bot->Pawn->CollisionHeight * 1.9f)))
        return;
    AddGoal(new(GetOuter()) UGOAL_Sleep(CoverHideTime.Min, CoverHideTime.Max));
}
