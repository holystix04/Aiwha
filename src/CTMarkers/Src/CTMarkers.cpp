#include "../../CTGame/Src/CTGamePrivate.h"
#include "CTMarkersClasses.h"

using namespace CTGame;

static void PlayMarkerChannel(APawn* Member, FName Sequence, BYTE bLoop)
{
    FPlayAnim Anim;
    Anim.Sequence = Sequence;
    Anim.bLoop = bLoop;
    Anim.Channel = 3;
    Anim.BlendAlpha = 1.f;
    Anim.BlendRate = 0.f;
    Anim.Rate = 1.f;
    Anim.Frame = -1.f;
    Member->PlayAnim(Anim);
}

// 0x00227bda
bool UStateMarkerAttack::ModifySquadActionInfo(INT& IconX, INT& IconY, FString& Info)
{
    if (!Marker)
        return false;
    IconX = Marker->HUDIconX;
    IconY = Marker->HUDIconY;
    Info = Marker->ActionString;
    return true;
}

// 0x00226e53
UBOOL UStateMarkerAttack::OnActivate()
{
    NumKills = 0;
    Bot->ClearEnemyInfo();
    Bot->CanDodgeNow = 1;
    Bot->GrenadeTarget = Marker->WeaponTarget;
    Bot->ReserveNode(Marker->Anchor->NavPts[0]);
    Bot->EnableTurning(1, 1, 1);
    Bot->Pawn->bDisallowPainAnims = 0;
    Bot->Pawn->bBlockActors = 1;
    if (ASquadMarker* PawnMarker = Bot->Pawn->SquadMarker)
        StartRotation = PawnMarker->Anchor->NavPts[0]->Rotation;
    bNormalRifle = 1;
    AWeapon* Weapon = WeaponChange(Bot->Pawn->Inventory, (BYTE)WeaponGroup, 1);
    if (Weapon != Bot->Pawn->Weapon)
    {
        bNormalRifle = WeaponGroup == 1;
        AddGoal(new(GetOuter()) UGOAL_ChangeWeapon(Weapon));
    }
    return 1;
}

// 0x00226f77
UBOOL UStateMarkerAttack::OnShutdown()
{
    Bot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_ChangeWeapon(1));
    Bot->GrenadeTarget = nullptr;
    APawn* P = Bot->Pawn;
    const APawn* Default = static_cast<const APawn*>(P->GetClass()->GetDefaultObject());
    P->Accuracy = Default->Accuracy;
    P->PeripheralVision = Default->PeripheralVision;
    P->SightRadius = Default->SightRadius;
    Bot->StopShooting();
    return 1;
}

// 0x00227030
void UStateMarkerAttack::SelectWeapon()
{
    AActor* Enemy = Bot->Enemy;
    APawn* P = Bot->Pawn;
    if (!Enemy)
    {
        if (!P || !P->Weapon || P->Weapon->InventoryGroup == WeaponGroup)
            return;
        AddGoal(new(GetOuter()) UGOAL_ChangeWeapon(WeaponGroup));
        bNormalRifle = WeaponGroup == 1;
    }
    else
    {
        const FLOAT DistSq = (P->Location - Enemy->Location).SizeSquared();
        if (!(Bot->Level->TimeSeconds - LastWeaponChange > 5.f))
            return;
        if (P->Weapon)
            bNormalRifle = P->Weapon->InventoryGroup == 1;
        BYTE Group;
        if (bNormalRifle)
        {
            if (!(DistSq > 1440000.f))
                return;
            bNormalRifle = WeaponGroup == 1;
            Group = (BYTE)WeaponGroup;
        }
        else
        {
            if (!(722500.f > DistSq))
                return;
            bNormalRifle = 1;
            Group = 1;
        }
        AWeapon* Weapon = WeaponChange(P->Inventory, Group, 1);
        if (Weapon == P->Weapon)
            return;
        AddGoal(new(GetOuter()) UGOAL_ChangeWeapon(Weapon));
    }
    LastWeaponChange = Bot->Level->TimeSeconds;
}

// 0x0022720c
void UStateMarkerAttack::ChooseEnemy()
{
    Bot->SetBestEnemy();
    SelectWeapon();
}

// 0x0022721f
void UStateMarkerAttack::DoReload()
{
    static FName NAME_Aim(TEXT("Aim"), FNAME_Intrinsic);
    FPhysicsData Data{};
    Data.ShouldCrouch = 1;
    AddGoal(new(GetOuter()) UGOAL_ChangePhysics(0x20, Data));
    AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_Reload), NAME_Aim, 0, 1e10f, 0, 3));
    Data.ShouldCrouch = 0;
    AddGoal(new(GetOuter()) UGOAL_ChangePhysics(0x20, Data));
    Bot->Pawn->Weapon->eventForceReload();
}

// 0x00227315
UBOOL UStateMarkerAttack::ProcessStimulus(UStimulus* Stimulus)
{
    const INT Group = Stimulus->Group();
    if (Group == 5)
    {
        UGoalQueue* Reflex = Bot->ReflexGoals;
        if (Reflex->Head)
            return 1;
        AActor* Subject = Stimulus->Subject;
        if (!Subject || !(65536.f > Subject->Velocity.SizeSquared()))
            return 1;
        const FLOAT DX = Bot->Pawn->Location.X - Stimulus->Location.X;
        const FLOAT DY = Bot->Pawn->Location.Y - Stimulus->Location.Y;
        if (!(262144.f > DY * DY + DX * DX))
            return 1;
        if (!Bot->DoGrenadeReaction(Stimulus, Reflex))
            return 1;
        ClearGoals();
        return 1;
    }
    if (Group == 8)
    {
        ClearGoals();
        DoReload();
        return 1;
    }
    if (Group == 10)
    {
        if (Stimulus->IsHostile(Bot->Pawn))
        {
            if (Bot->Enemy && !(160000.f > (Bot->Pawn->Location - Stimulus->Instigator->Location).SizeSquared()))
                return 1;
            Bot->Enemy = Stimulus->Instigator;
            return 1;
        }
        Bot->Crouch(1);
        ClearGoals();
        return 1;
    }
    if (Group != 0x10)
        return 0;

    if (++NumKills == 4)
        Marker->CancelConfirmCue = Marker->CompleteCue;
    if (!(appRand() * (1.f / 32767.f) > 0.5f))
        return 1;
    ClearGoals();
    FPhysicsData Data{};
    Data.ShouldCrouch = 1;
    AddGoal(new(GetOuter()) UGOAL_Sleep(1.f));
    AddGoal(new(GetOuter()) UGOAL_ChangePhysics(0x20, Data));
    AddGoal(new(GetOuter()) UGOAL_Sleep(0.5f));
    AWeapon* Weapon = Bot->Pawn->Weapon;
    if (Weapon && Weapon->ReloadCount <= 2)
    {
        AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_Reload), FName(TEXT("aim"), FNAME_Add), 0, 1e10f, 0, 3));
        Bot->Pawn->Weapon->eventForceReload();
    }
    AddGoal(new(GetOuter()) UGOAL_Sleep(1.5f));
    Data.ShouldCrouch = 0;
    AddGoal(new(GetOuter()) UGOAL_ChangePhysics(0x20, Data));
    AddGoal(new(GetOuter()) UGOAL_Sleep(0.5f));
    return 1;
}

// 0x002276da
void UStateMarkerAttack::UpdateSelf(FLOAT DeltaTime)
{
    ChooseEnemy();
    if (!Bot->Enemy)
    {
        Bot->InAttackState = 0;
        if (Bot->Pawn->SquadMarker)
            Bot->SetFocalRotation(StartRotation);
    }
    else
    {
        Bot->InAttackState = 1;
    }

    APawn* P = Bot->Pawn;
    if (P->SquadMarker && (StartLocation - P->Location).SizeSquared() > 2500.f)
    {
        Bot->Run(0);
        AddGoal(new(GetOuter()) UGOAL_MoveAndRotate(StartLocation, StartRotation, 1));
        return;
    }

    INT Mask = 0;
    if (P->Weapon && P->Weapon->ReloadCount == 0)
        Mask = 0x4000000;
    if (1.f > Bot->Level->TimeSeconds - Bot->LastFriendlyFireTime)
        Mask |= 1;
    if (Bot->Enemy)
    {
        Bot->GestureGoals->Clear();
        Bot->SetFocus(Bot->Enemy);
        Bot->Target = Bot->Enemy;
        UpdateEnemyInfo();
        if (CanSeeEnemy && Bot->Pawn->Weapon && Bot->Pawn->Weapon->AmmoType->Range > DistToEnemy)
            Mask |= 2;
        if (Marker && Marker->MarkerWeaponType == 2 && Marker->WeaponTarget
            && Marker->WeaponTargetRadius * Marker->WeaponTargetRadius
                > (Marker->WeaponTarget->Location - Bot->Enemy->Location).SizeSquared())
            Mask |= 0x1000;
    }
    else
    {
        Mask |= 0x400000;
    }

    if (Mask & 0x4000000)
    {
        DoReload();
    }
    else if (Mask & 1)
    {
        FPhysicsData Data{};
        Data.ShouldCrouch = 1;
        AddGoal(new(GetOuter()) UGOAL_Sleep(1.f));
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics(0x20, Data));
        AddGoal(new(GetOuter()) UGOAL_Sleep(1.f, 2.f));
        Data.ShouldCrouch = 0;
        AddGoal(new(GetOuter()) UGOAL_ChangePhysics(0x20, Data));
        AddGoal(new(GetOuter()) UGOAL_Sleep(0.5f, 1.f));
    }
    else if (Mask & 0x1000)
    {
        Bot->Crouch(0);
        AddGoal(new(GetOuter()) UGOAL_ThrowGrenade(FName(NAME_ThrowGrenade)));
        AddGoal(new(GetOuter()) UGOAL_Sleep(2.f));
    }
    else if (Mask & 2)
    {
        Bot->StopShooting();
        Bot->Crouch(0);
        AddGoal(new(GetOuter()) UGOAL_Sleep(0.2f));
        AddGoal(new(GetOuter()) UGOAL_Shoot(5.f));
        AddGoal(new(GetOuter()) UGOAL_Sleep(ShotInterval));
    }
    else if (Mask & 0x400000)
    {
        Bot->Crouch(0);
        Bot->SetGestureSuite(2);
        AddGoal(new(GetOuter()) UGOAL_Sleep(0.5f));
    }
    else
    {
        AddGoal(new(GetOuter()) UGOAL_Sleep(1.f));
    }
}

// 0x00227c7b
UBOOL AMarkerDemolitionNative::IsLastStage()
{
    APawn* Member = Participants[0].Member;
    if (!Member)
        return 0;
    AExplosiveCharge* Charge = Cast<AExplosiveCharge>(Anchor);
    if (!Charge)
        return 1;
    Charge->Instigator = Member;
    // the nav point is read only by the stages that use it: once the charge has gone off its list is empty
    switch (MarkerStage)
    {
    case 0:
        AddMarkerGoal(Member, 1.f, new(GetOuter()) UGOAL_Goto(Anchor->NavPts[0], 1));
        return 0;
    case 1:
    {
        HiddenTag = PlaceEvent;
        GotoState(FName(NAME_Executed));
        SnapActorToNavPt(Member, Anchor->NavPts[0]);
        ACTBot* Bot = static_cast<ACTBot*>(Member->Controller);
        Bot->SetFocus(Member);
        Bot->EnableTurning(0, 0, 0);
        AddMarkerCue(Member, 0xa7, 1.f);
        AddMarkerGoal(Member, 1.f, new(GetOuter()) UGOAL_PlayAnim(MarkerAnims[0], NAME_None, 0, 1e10f, 0, 3));
        return 0;
    }
    case 2:
    {
        PlayMarkerChannel(Member, MarkerAnims[1], 1);
        // the member taps the charge until it is armed
        AddMarkerGoal(Member, 1.f, new(GetOuter()) UGOAL_WaitForScriptState(Anchor, FName(TEXT("Armed"), FNAME_Add)));
        Charge->eventDefaultDuration();
        const FLOAT Duration = Charge->DurationRemaining;
        if (Duration > 8.f)
        {
            ACTBot* Bot = static_cast<ACTBot*>(Member->Controller);
            Bot->GestureGoals->AddGoal(new(GetOuter()) UGOAL_Sleep((FLOAT)(Duration * 0.5 - 2.0)));
            Bot->GestureGoals->AddGoal(new(GetOuter()) UGOAL_PlaySound(0xa8, this, 5.f, 1.f));
        }
        return 0;
    }
    case 3:
    {
        bComplete = 1;
        if (ACTBot* Bot = static_cast<ACTBot*>(Member->Controller))
            Bot->CanDodgeNow = 1;
        AddMarkerCue(Member, 0xa9, 1.f);
        AddMarkerGoal(Member, 1.f, new(GetOuter()) UGOAL_PlayAnim(MarkerAnims[2], NAME_None, 0, 1e10f, 0, 3));
        return 0;
    }
    }
    return 1;
}

// 0x0022908a. one function on the Xbox, shared by the demolition and hack markers.
static UBOOL FinishSetupMarker(ACTMarker* Marker)
{
    APawn* Member = Marker->Participants[0].Member;
    if (!Marker->ACTMarker::FinishMarker())
        return 0;
    if (Member)
    {
        static_cast<ACTBot*>(Member->Controller)->DefaultStance();
        PlayMarkerChannel(Member, NAME_None, 0);
    }
    return 1;
}

// 0x00227c45. shared like 0x0022908a.
static void CancelSetupMarker(ACTMarker* Marker)
{
    if (Marker->MarkerStage <= 0)
        return;
    if (APawn* Member = Marker->Participants[0].Member)
        static_cast<ACTBot*>(Member->Controller)->GestureGoals->Clear();
    AbortSetup(static_cast<AActivateItem*>(Marker->Anchor));
}

// 0x0022908a
UBOOL AMarkerDemolitionNative::FinishMarker()
{
    return FinishSetupMarker(this);
}

// 0x00227c45
void AMarkerDemolitionNative::OnCancel(APawn* Instigator)
{
    CancelSetupMarker(this);
}

// 0x0022821f
UBOOL AMarkerDisarmTrapNative::IsLastStage()
{
    static FName NAME_DisarmTrap(TEXT("DisarmTrap"), FNAME_Intrinsic);
    APawn* Member = Participants[0].Member;
    if (!Member)
        return 0;
    if (!Anchor || Anchor->bDeleteMe)
        return 1;
    AActivateTrap* Trap = Cast<AActivateTrap>(Anchor);
    if (!Trap)
        return 1;
    switch (MarkerStage)
    {
    case 0:
    {
        ACTBot* Bot = static_cast<ACTBot*>(Member->Controller);
        UGOAL_Goto* Goto = new(GetOuter()) UGOAL_Goto(Anchor->NavPts[0], 1);
        Goto->bOverrideBlocked = 1;
        AddMarkerGoal(Member, 1.f, Goto);
        Bot->GestureGoals->Clear();
        Bot->GestureGoals->AddGoal(new(GetOuter()) UGOAL_WaitUntilNear(Anchor->NavPts[0], Trap->TriggerRadius + 256.f));
        Bot->GestureGoals->AddGoal(new(GetOuter()) UGOAL_Crouch(1));
        return 0;
    }
    case 1:
        GotoState(FName(NAME_Executed));
        SnapActorToNavPt(Member, Anchor->NavPts[0]);
        static_cast<ACTBot*>(Member->Controller)->Stop();
        StartSetup(Trap, Member->Controller);
        Trap->eventDefaultDuration();
        if (Trap->DurationRemaining > 3.f)
            AddMarkerCue(Member, 0x86, 1.f);
        PlayMarkerChannel(Member, MarkerAnims[1], 1);
        AddMarkerGoal(Member, 1.f, new(GetOuter()) UGOAL_WaitForScriptState(Anchor, NAME_DisarmTrap));
        return 0;
    case 2:
        bComplete = 1;
        HiddenTag = RemoveEvent;
        static_cast<ACTBot*>(Member->Controller)->DefaultStance();
        AddMarkerCue(Member, 0x87, 1.f);
        AddMarkerGoal(Member, 1.f, new(GetOuter()) UGOAL_PlayAnim(MarkerAnims[2], NAME_None, 0, 1e10f, 0, 3));
        return 0;
    }
    return 1;
}

// 0x00227fff
UBOOL AMarkerDisarmTrapNative::Initiate(APawn* Instigator)
{
    return ACTMarker::Initiate(Instigator) != 0;
}

// 0x00228541
UBOOL AMarkerDisarmTrapNative::FinishMarker()
{
    APawn* Member = Participants[0].Member;
    if (!ACTMarker::FinishMarker())
        return 0;
    if (Member)
        PlayMarkerChannel(Member, NAME_None, 0);
    return 1;
}

// 0x002281ad
void AMarkerDisarmTrapNative::OnCancel(APawn* Instigator)
{
    if (MarkerStage <= 0)
        return;
    if (APawn* Member = Participants[0].Member)
    {
        ACTBot* Bot = static_cast<ACTBot*>(Member->Controller);
        Bot->GestureGoals->Clear();
        Bot->GestureGoals->AddGoal(new(GetOuter()) UGOAL_ChangePhysics(UGOAL_ChangePhysics::CrouchOnly, 1));
    }
    if (Anchor && !Anchor->bDeleteMe)
        AbortSetup(static_cast<AActivateItem*>(Anchor));
}

// 0x00228031
void AMarkerDisarmTrapNative::ParticipantResume(APawn* Member, UGoalObject* Goal)
{
    if (MarkerStage != 0)
        return;
    AActivateTrap* Trap = Cast<AActivateTrap>(Anchor);
    INT i = 0;
    for (; i < TotalParticipants; i++)
        if (Participants[i].Member == Member)
            break;
    if (i >= TotalParticipants)
        return;
    ACTBot* Bot = static_cast<ACTBot*>(Member->Controller);
    if (!Bot)
        return;
    // faithful: a null trap is read here.
    const FLOAT Radius = Trap->TriggerRadius + 256.f;
    if (Radius * Radius > (Trap->Location - Member->Location).SizeSquared())
    {
        Bot->Crouch(1);
        return;
    }
    Bot->GestureGoals->Clear();
    Bot->GestureGoals->AddGoal(new(GetOuter()) UGOAL_WaitUntilNear(Anchor->NavPts[0], Radius));
    Bot->GestureGoals->AddGoal(new(GetOuter()) UGOAL_Crouch(1));
}

// 0x002285ed
UBOOL AMarkerDoorBreachNative::IsLastStage()
{
    APawn* Leader = Participants[0].Member;
    APawn* Second = Participants[1].Member;
    APawn* Third = Participants[2].Member;
    if (!Leader)
        return 0;
    switch (MarkerStage)
    {
    case 0:
        AddMarkerGoal(Leader, 1.f, new(GetOuter()) UGOAL_Goto(Anchor->NavPts[0], 1));
        AddMarkerGoal(Leader, 1.f, new(GetOuter()) UGOAL_ChangeAimTurn(Anchor, 1, 1, 0, 0));
        if (Second || Third)
        {
            ACTBot* Bot = static_cast<ACTBot*>(Leader->Controller);
            Bot->GestureGoals->Clear();
            Bot->GestureGoals->AddGoal(new(GetOuter()) UGOAL_WaitUntilNear(Anchor->NavPts[0], 512.f));
            Bot->GestureGoals->AddGoal(new(GetOuter()) UGOAL_PlaySound(0x8c, -1.f, 0));
            Bot->GestureGoals->AddGoal(new(GetOuter()) UGOAL_PlayAnim(MarkerAnims[0], FName(NAME_spine1), 0, 1e10f, 0, 3));
            if (Second)
                AddMarkerGoal(Second, 1.f, new(GetOuter()) UGOAL_Goto(Anchor->NavPts[1], 1));
            if (Third)
                AddMarkerGoal(Third, 1.f, new(GetOuter()) UGOAL_Goto(Anchor->NavPts[2], 1));
        }
        return 0;
    case 1:
    {
        GotoState(FName(NAME_Executed));
        SnapActorToNavPt(Leader, Anchor->NavPts[0]);
        ACTBot* Bot = static_cast<ACTBot*>(Leader->Controller);
        Bot->SetFocus(Leader);
        AddMarkerGoal(Leader, 1.f, new(GetOuter()) UGOAL_PlayAnim(MarkerAnims[1], NAME_None, 0, 1e10f, 0, 3));
        Bot->SetMarkerStatePriority(0.f, 0);
        APawn* Others[2] = { Second, Third };
        for (INT i = 0; i < 2; i++)
        {
            APawn* Member = Others[i];
            if (!Member)
                continue;
            ACTBot* MemberBot = static_cast<ACTBot*>(Member->Controller);
            MemberBot->SetFocus(Member);
            MemberBot->EnableTurning(0, 0, 0);
            SnapActorToNavPt(Member, Anchor->NavPts[i + 1]);
            AddMarkerGoal(Member, 1.f, new(GetOuter()) UGOAL_PlayAnim(MarkerAnims[i + 2], NAME_None, 0, 1e10f, 0, 3));
            MemberBot->SetMarkerStatePriority(0.f, 0);
        }
        return 0;
    }
    }
    return 1;
}

// 0x002285b9
UBOOL AMarkerDoorBreachNative::Initiate(APawn* Instigator)
{
    if (!ACTMarker::Initiate(Instigator))
        return 0;
    SetMarkerNoGoalPriority(0.95f);
    HiddenTag = DestroySwitchEvent;
    return 1;
}

// 0x00228a00
void AMarkerDoorBreachNative::ParticipantResume(APawn* Member, UGoalObject* Goal)
{
    if (MarkerStage != 0)
        return;
    INT i = 0;
    for (; i < TotalParticipants; i++)
        if (Participants[i].Member == Member)
            break;
    if (i >= TotalParticipants)
        return;
    if (Goal && Goal->GetClass() == UGOAL_Goto::StaticClass())
        return;
    AddMarkerGoal(Member, 1.f, new(GetOuter()) UGOAL_Goto(Anchor->NavPts[i], 1));
}

// stages 1 to 3 of the hack markers' Update, the same code in 0x00228a8f and 0x00228d60.
static UBOOL HackMarkerStage(ACTMarker* Marker, APawn* Member, FName DoneState, BYTE ProgressCue, BYTE DoneCue)
{
    AActivateItem* Item = static_cast<AActivateItem*>(Marker->Anchor);
    switch (Marker->MarkerStage)
    {
    case 1:
        Marker->GotoState(FName(NAME_Executed));
        ACTMarker::SnapActorToNavPt(Member, Marker->Anchor->NavPts[0]);
        Marker->AddMarkerGoal(Member, 1.f, new(Marker->GetOuter()) UGOAL_PlayAnim(Marker->MarkerAnims[0], NAME_None, 0, 1e10f, 0, 3));
        return 0;
    case 2:
    {
        StartSetup(Item, Member->Controller);
        PlayMarkerChannel(Member, Marker->MarkerAnims[1], 1);
        Marker->AddMarkerGoal(Member, 1.f, new(Marker->GetOuter()) UGOAL_WaitForScriptState(Marker->Anchor, DoneState));
        Item->eventDefaultDuration();
        const FLOAT Duration = Item->DurationRemaining;
        if (Duration > 6.f)
        {
            ACTBot* Bot = static_cast<ACTBot*>(Member->Controller);
            Bot->GestureGoals->AddGoal(new(Marker->GetOuter()) UGOAL_Sleep((FLOAT)(Duration * 0.5)));
            Bot->GestureGoals->AddGoal(new(Marker->GetOuter()) UGOAL_PlaySound(ProgressCue, Marker, 2.f, 2.f));
        }
        return 0;
    }
    case 3:
        Marker->bComplete = 1;
        Marker->AddMarkerCue(Member, DoneCue, 1.f);
        Marker->AddMarkerGoal(Member, 1.f, new(Marker->GetOuter()) UGOAL_PlayAnim(Marker->MarkerAnims[2], NAME_None, 0, 1e10f, 0, 3));
        return 0;
    }
    return 1;
}

// 0x00228a8f
UBOOL AMarkerHackDoorNative::IsLastStage()
{
    static FName NAME_Unlocked(TEXT("Unlocked"), FNAME_Intrinsic);
    APawn* Member = Participants[0].Member;
    if (!Member || !Anchor)
        return 1;
    if (MarkerStage == 0)
    {
        AddMarkerGoal(Member, 1.f, new(GetOuter()) UGOAL_Goto(Anchor->NavPts[0], 1));
        return 0;
    }
    return HackMarkerStage(this, Member, NAME_Unlocked, 0x95, 0x96);
}

// 0x0022908a
UBOOL AMarkerHackDoorNative::FinishMarker()
{
    return FinishSetupMarker(this);
}

// 0x00227c45
void AMarkerHackDoorNative::OnCancel(APawn* Instigator)
{
    CancelSetupMarker(this);
}

// 0x00228d60
UBOOL AMarkerHackTerminalNative::IsLastStage()
{
    static FName NAME_Hacked(TEXT("Hacked"), FNAME_Intrinsic);
    APawn* Member = Participants[0].Member;
    if (!Member || !Anchor)
        return 1;
    if (MarkerStage == 0)
    {
        AddMarkerGoal(Member, 1.f, new(GetOuter()) UGOAL_Goto(Anchor->NavPts[0], 1));
        AddMarkerGoal(Member, 1.f, new(GetOuter()) UGOAL_ChangeAimTurn(Member, 0, 0, 0, 0));
        return 0;
    }
    return HackMarkerStage(this, Member, NAME_Hacked, 0xa1, 0xa2);
}

// 0x0022908a
UBOOL AMarkerHackTerminalNative::FinishMarker()
{
    return FinishSetupMarker(this);
}

// 0x00227c45
void AMarkerHackTerminalNative::OnCancel(APawn* Instigator)
{
    CancelSetupMarker(this);
}

// 0x0022910e
UBOOL AMarkerSetProximityMineNative::IsLastStage()
{
    APawn* Member = Participants[0].Member;
    if (!Member || !Anchor)
        return 1;
    // faithful: the cast is not tested.
    AExplosiveCharge* Charge = Cast<AExplosiveCharge>(Anchor);
    Charge->Instigator = Member;
    AProp* Prop = Charge->PropToDestroy;
    if (!Prop || Prop->LifeSpan > 0.f || Prop->bDeleteMe)
        return 1;
    switch (MarkerStage)
    {
    case 0:
        AddMarkerGoal(Member, 1.f, new(GetOuter()) UGOAL_Goto(Anchor->NavPts[0], 1));
        return 0;
    case 1:
        HiddenTag = PlaceEvent;
        GotoState(FName(NAME_Executed));
        SnapActorToNavPt(Member, Anchor->NavPts[0]);
        AddMarkerGoal(Member, 1.f, new(GetOuter()) UGOAL_PlayAnim(MarkerAnims[0], NAME_None, 0, 1e10f, 0, 3));
        return 0;
    case 2:
        bComplete = 1;
        AddMarkerCue(Member, 0x79, 1.f);
        return 1;
    }
    return 1;
}

// 0x00229395
UBOOL AMarkerTriggerLoop::IsLastStage()
{
    APawn* Member = Participants[0].Member;
    if (!Member || !Anchor)
        return 1;
    switch (MarkerStage)
    {
    case 0:
        AddMarkerGoal(Member, 1.f, new(GetOuter()) UGOAL_Goto(Anchor->NavPts[0], 1));
        return 0;
    case 1:
        GotoState(FName(NAME_Executed));
        SnapActorToNavPt(Member, Anchor->NavPts[0]);
        AddMarkerGoal(Member, 1.f, new(GetOuter()) UGOAL_PlayAnim(MarkerAnims[0], NAME_None, 0, 1e10f, 0, 3));
        return 0;
    case 2:
        if (DirectTrigger)
            Trigger(DirectTrigger, Member, Member);
        AddMarkerGoal(Member, 1.f, new(GetOuter()) UGOAL_PlayAnim(MarkerAnims[1], NAME_None, 1, 1e10f, 0, 3));
        return 0;
    }
    return 1;
}

// 0x00229272
UBOOL AMarkerTriggerLoop::CanInitiateFor(APawn* P)
{
    if (!Cast<ACTBot>(P->Controller))
        return 0;
    ANavigationPoint* Start = static_cast<ANavigationPoint*>(P->GetAnchor());
    ANavigationPoint* End = Anchor->NavPts[0];
    if (!Start || !End || !Level->Reachable(Start, End, P, 0))
        return 0;
    TArray<UReachSpec*> Path;
    return P->FindPath(Start, End, Path, 0) >= 0.f;
}

// 0x002294bf
UBOOL AMarkerTriggerLoop::FinishMarker()
{
    APawn* Member = Participants[0].Member;
    const UBOOL bWasUnderway = MarkerStage > 1;
    if (!ACTMarker::FinishMarker())
        return 0;
    if (Member)
    {
        ACTBot* Bot = static_cast<ACTBot*>(Member->Controller);
        Bot->DefaultStance();
        Bot->GestureGoals->Clear();
        PlayMarkerChannel(Member, NAME_None, 0);
        if (bWasUnderway && DirectTrigger)
            UnTrigger(DirectTrigger, Member, Member);
    }
    return 1;
}

// IsAvailableFor event on the turret, a CTMarkers copy at 0x002295ca.
static UBOOL IsAvailableFor(AActor* Turret, APawn* P)
{
    static FName NAME_IsAvailableFor(TEXT("IsAvailableFor"), FNAME_Intrinsic);
    struct { APawn* P; UBOOL ReturnValue; } Parms{P, 0};
    Turret->ProcessEvent(Turret->FindFunctionChecked(NAME_IsAvailableFor), &Parms);
    return Parms.ReturnValue;
}

// 0x00229618
UBOOL AMarkerTurretNative::IsLastStage()
{
    APawn* Member = Participants[0].Member;
    if (!Member)
        return 1;
    ACTBot* Bot = Cast<ACTBot>(Member->Controller);
    if (!Bot || !Anchor)
        return 1;
    switch (MarkerStage)
    {
    case 0:
        AddMarkerGoal(Member, 1.f, new(GetOuter()) UGOAL_Goto(Anchor->NavPts[0], 1));
        return 0;
    case 1:
        Member->SetLocation(Anchor->NavPts[0]->Location, 0);
        AddMarkerGoal(Member, 1.f, new(GetOuter()) UGOAL_Sleep(0.1f));
        return 0;
    case 2:
        if (IsAvailableFor(Anchor, Bot->Pawn))
        {
            Bot->Machine = Anchor;
            Bot->ForceState(UStateTurretAttack::StaticClass(), 1, 1e10f);
            GotoState(FName(NAME_Executed));
        }
        else
        {
            bFailed = 1;
        }
        return 0;
    }
    return 0;
}

// 0x00229580
UBOOL AMarkerTurretNative::Initiate(APawn* Instigator)
{
    if (!ACTMarker::Initiate(Instigator))
        return 0;
    CancelConfirmCue = 0x9a;
    return 1;
}

// 0x0022959e
UBOOL AMarkerTurretNative::FinishMarker()
{
    APawn* Member = Participants[0].Member;
    if (!ACTMarker::FinishMarker())
        return 0;
    if (Member && Member->Controller)
        static_cast<ACTBot*>(Member->Controller)->UnForceState();
    return 1;
}

// 0x002297d1
UBOOL AMarkerWeapon::IsLastStage()
{
    static FName NAME_MSknockOver(TEXT("MSknockOver"), FNAME_Intrinsic);
    APawn* Member = Participants[0].Member;
    if (!Member)
        return 1;
    ACTBot* Bot = Cast<ACTBot>(Member->Controller);
    if (!Bot)
        return 1;
    switch (MarkerStage)
    {
    case 0:
        AddMarkerGoal(Member, 1.f, new(GetOuter()) UGOAL_Goto(Anchor->NavPts[0], 1));
        return 0;
    case 1:
    {
        GotoState(FName(NAME_Executed));
        AKnockoverProp* Prop = Cast<AKnockoverProp>(Anchor);
        UGoalObject* Goal;
        if (!Prop)
        {
            Goal = new(GetOuter()) UGOAL_Sleep(0.01f);
        }
        else if (!Prop->KnockedOver)
        {
            HiddenTag = NAME_MSknockOver;
            Goal = new(GetOuter()) UGOAL_PlayAnim(Prop->KnockoverAnim, NAME_None, 0, 1e10f, 0, 3);
        }
        else
        {
            // the end of the knockover animation's root motion, turned by the spot's yaw.
            ANavigationPoint* Spot = Prop->NavPts[0];
            FVector Dest = Spot->Location;
            const FRotator Rot = Spot->Rotation;
            const FVector Offset = Member->GetAnimRootTranslation(Prop->KnockoverAnim);
            Dest = Dest + Offset.RotateAngleAxis(Rot.Yaw, FVector(0.f, 0.f, 1.f));
            Goal = new(GetOuter()) UGOAL_GotoPointBlind(Dest, 0.f, 1);
        }
        AddMarkerGoal(Member, 1.f, Goal);
        return 0;
    }
    case 2:
    {
        AddMarkerCue(Member, 0x7d, 1.f);
        Bot->ForceState(UStateMarkerAttack::StaticClass(), 1, 1e10f);
        UStateMarkerAttack* State = static_cast<UStateMarkerAttack*>(Bot->GetStateObject(UStateMarkerAttack::StaticClass(), 1));
        State->Marker = this;
        State->StartLocation = Member->Location;
        State->StartRotation = Anchor->NavPts[0]->Rotation;
        switch (MarkerWeaponType)
        {
        case 0:
            AddMarkerCue(Member, 0x7d, 1.f);
            State->WeaponGroup = 2;
            Member->Accuracy = 1.f;
            Member->SightRadius = 75000.f;
            break;
        case 1:
            AddMarkerCue(Member, 0xb2, 1.f);
            State->WeaponGroup = 3;
            break;
        case 2:
            AddMarkerCue(Member, 0xb8, 1.f);
            Member->CurrentGrenade = WeaponChangeClass(Member->Inventory, GrenadeClass);
            State->WeaponGroup = 1;
            break;
        }
        return 0;
    }
    }
    return 0;
}

// 0x0022977c
UBOOL AMarkerWeapon::Initiate(APawn* Instigator)
{
    if (!ACTMarker::Initiate(Instigator))
        return 0;
    CancelConfirmCue = static_cast<AMarkerWeapon*>(AMarkerWeapon::StaticClass()->GetDefaultObject())->CancelConfirmCue;
    APawn* Member = Participants[0].Member;
    if (!Member)
        return 0;
    static_cast<ACTBot*>(Member->Controller)->ReserveNode(Anchor->NavPts[0]);
    return 1;
}

// 0x0022974e
UBOOL AMarkerWeapon::FinishMarker()
{
    APawn* Member = Participants[0].Member;
    if (!ACTMarker::FinishMarker())
        return 0;
    if (Member && Member->Controller)
        static_cast<ACTBot*>(Member->Controller)->UnForceState();
    return 1;
}
