#include "CTGamePrivate.h"

using namespace CTGame;

// ---------------------------------------------------------------------------------------------- squad goal tracking

void ACTSquadNative::GoalDeletionCallback(UGoalObject* Goal)
{
    // the assignment holding the goal (0x00202c0d, inlined here)
    INT Index = -1;
    for (INT i = 0; i < Assignments.Num(); i++)
    {
        if (Assignments[i].Goal == Goal)
        {
            Index = i;
            break;
        }
    }
    if (Index == -1)
        return;
    FSquadAssignment& Assignment = Assignments[Index];
    if (Assignment.StateClass == UStateMarker::StaticClass())
    {
        if (Goal->Status == UGoalQueue::GS_PlanFailure)
            GLog->Logf(TEXT("Error! Marker goal %s failed"), Goal->GetName());
        ASquadMarker* Marker = static_cast<ASquadMarker*>(Assignment.Owner);
        if (!Assignment.bParallelGoal)
        {
            Marker->MarkerGoals--;
            if (Marker->bMarkerActive)
            {
                if (Goal->Status == UGoalQueue::GS_PlanFailure || Goal->Status == UGoalQueue::GS_ExecutionFailure)
                {
                    Marker->bFailed = 1;
                    if (Assignment.Member->Controller)
                        static_cast<ACTBot*>(Assignment.Member->Controller)->SetMarkerStatePriority(1.f, 0);
                    if (Assignment.Member == Marker->Participants[0].Member)
                        Marker->bFailed = 1;
                }
                else if (!Marker->MarkerGoals && !Marker->bFailed)
                {
                    // every participant is done with this stage
                    Marker->MarkerStage++;
                    if (static_cast<ACTMarker*>(Marker)->IsLastStage())
                    {
                        static_cast<ACTMarker*>(Marker)->CompleteMarker();
                        if (Marker->FinishStance && StanceType != 4)
                            ChangeStance(Marker->FinishStance, 0, nullptr);
                    }
                }
            }
        }
    }
    else if (Assignment.Owner == SquadLeader && Goal->Status == UGoalQueue::GS_PlanFailure)
    {
        AddVoiceLine(Assignment.Member, 0x5d, nullptr, 5.f);
    }
    RemoveAssignment(Index, 0);
}

// ---------------------------------------------------------------------------------------------- marker and squad states

void UStateMarker::Destroy()
{
    delete Goals;
    Goals = nullptr;
    UObject::Destroy();
}

void UStateMarker::FixupSubObjectPointers()
{
    Goals->FixupSubObjectPointers();
    UStateObject::FixupSubObjectPointers();
}

void UStateMarker::GoalDeletionCallback(UGoalObject* Goal)
{
    if (Bot->Pawn->Squad)
        static_cast<ACTSquadNative*>(Bot->Pawn->Squad)->GoalDeletionCallback(Goal);
}

void UStateMarker::OnResume()
{
    APawn* P = Bot->Pawn;
    if (P && P->SquadMarker)
        static_cast<ACTMarker*>(P->SquadMarker)->ParticipantResume(P, Goals->Head);
}

UBOOL UStateMarker::OnActivate()
{
    Bot->Pawn->CurrentIdleState = 2;
    Bot->SetFocus(Bot->Pawn);
    Bot->bAutoSelectRunOrWalk = 1;
    Bot->EnableBotCombat(1);
    return 1;
}

UBOOL UStateMarker::OnShutdown()
{
    Bot->EnableBotCombat(0);
    Goals->Suspend();
    return 1;
}

void UStateMarker::OnSetup()
{
    Goals = new(GetOuter()) UGoalQueue;
    Goals->Bot = Bot;
}

FLOAT UStateMarker::EstimateUtility(ACTBot* InBot, const ULocalSituation* Situation)
{
    return Goals->Head ? 1.f : PriorityNoGoals;
}

void UStateMarker::UpdateSelf(FLOAT DeltaTime)
{
    APawn* P = Bot->Pawn;
    if (P && P->SquadMarker && P->SquadMarker->bFailed)
        static_cast<ACTMarker*>(P->SquadMarker)->FailMarker(P);
}

// 0x00221fb5
bool UStateMarker::ModifySquadActionInfo(INT& IconX, INT& IconY, FString& Info)
{
    ASquadMarker* Marker = Bot->Pawn->SquadMarker;
    if (!Marker)
        return 0;
    IconX = Marker->HUDIconX;
    IconY = Marker->HUDIconY;
    Info = Marker->ActionString;
    return 1;
}

UBOOL UStateSquad::OnActivate()
{
    Bot->EnableBotCombat(1);
    Bot->CanDodgeNow = 1;
    return 1;
}

void UStateSquad::OnSetup()
{
    if (!Bot->SquadGoals)
    {
        Bot->SquadGoals = new(GetOuter()) UGoalQueue;
        Bot->SquadGoals->Bot = Bot;
    }
    Goals = Bot->SquadGoals;
}

// pc (ctgame 0x10041460): as the marker state's. the xbox linker keeps one copy for both.
UBOOL UStateSquad::OnShutdown()
{
    Bot->EnableBotCombat(0);
    Goals->Suspend();
    return 1;
}

// pc (ctgame 0x10041480): as the marker state's. a finished heal, bacta or tether goal leaves the squad's assignments.
void UStateSquad::GoalDeletionCallback(UGoalObject* Goal)
{
    if (Bot->Pawn->Squad)
        static_cast<ACTSquadNative*>(Bot->Pawn->Squad)->GoalDeletionCallback(Goal);
}

FLOAT UStateSquad::EstimateUtility(ACTBot* InBot, const ULocalSituation* Situation)
{
    return Goals->Head ? Goals->Head->Utility : PriorityNoGoals;
}

FColor UStateTether::DebugColor() const
{
    FColor Color;
    Color.B = 0;
    Color.G = 0xff;
    Color.R = 0;
    Color.A = 0xff;
    return Color;
}

UBOOL UStateTether::OnShutdown()
{
    Bot->EnableBotCombat(0);
    return 1;
}

// 0x00223368. the leader signals a stance change; everyone runs and fights.
UBOOL UStateTether::OnActivate()
{
    static FName NAME_GestureSignalRoundUp(TEXT("GestureSignalRoundUp"), FNAME_Intrinsic);
    static FName NAME_GestureSignalFast(TEXT("GestureSignalFast"), FNAME_Intrinsic);
    ASquad* Squad = Bot->Pawn->Squad;
    Bot->GestureGoals->Clear();
    if (Squad)
    {
        const BYTE Role = Squad->GetMovementRole(Bot->Pawn);
        if (Role == 0 || Role == 1 || Role == 2)
        {
            Squad->SquadMembers[Squad->GetMemberIndex(Bot->Pawn)].MovementRole = 1;
            Squad->AssignMovementRoles(0);
        }
        if (Role == 3)
        {
            const FLOAT Now = Bot->Level->TimeSeconds;
            if (1.f > Now - Squad->LastDirectCommandTime && (Squad->StanceType == 1 || Squad->StanceType == 3))
            {
                AddGestureGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_GestureSignalRoundUp, FName(NAME_spine1), 0, 1e10f, 0, 3));
            }
            else if (Squad->StanceType == 5 && 1.f > Now - Squad->LastSDChangeTime)
            {
                Squad->AddVoiceLineWithTimeout(Bot->Pawn, 0x36, nullptr, 1.f, 300.f);
                AddGestureGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_GestureSignalFast, FName(NAME_spine1), 0, 1e10f, 0, 3));
            }
        }
    }
    Bot->CanDodgeNow = 1;
    Bot->SetPawnIdle(2);
    Bot->Run(1);
    // faithful: Squad was tested above but not here.
    Bot->bAutoSelectRunOrWalk = Squad->StanceType != 4;
    if (Bot->TetherTarget)
        Bot->EnableBotCombat(1);
    return 1;
}

FLOAT UStateTether::EstimateUtility(ACTBot* InBot, const ULocalSituation* Situation)
{
    AActor* Target = Bot->TetherTarget;
    if (!Target)
        return 0.f;
    ASquad* Squad = InBot->Pawn->Squad;
    if (!Squad)
        return 0.f;
    UBOOL bFollowing = !Target->Velocity.IsZero();
    const BYTE Role = Bot->Pawn->Squad->GetMovementRole(Bot->Pawn);
    if (Role == 1 || Role == 0)
        return 0.f;

    const FLOAT DistSq = (InBot->Pawn->Location - Target->Location).SizeSquared();
    const FLOAT Now = InBot->Level->TimeSeconds;
    if (1.f > Now - Squad->LastSDChangeTime)
        return Squad->TetherHighPriority;

    if (IsActive() || 1.f > Now - Squad->LastDirectCommandTime)
    {
        if (Role != 3 && Goals->Head)
        {
            UGoalObject* Head = Goals->Head;
            UGOAL_Follow* Follow = Head->IsA(UGOAL_Follow::StaticClass()) ? static_cast<UGOAL_Follow*>(Head) : nullptr;
            APawn* Leader = Bot->Pawn->Squad->GetMember((BYTE)3);
            if (Leader && Follow)
            {
                UStateObject* LeaderState = Follow->NeedsToMove() ? static_cast<ACTBot*>(Leader->Controller)->CurrentState : nullptr;
                bFollowing = LeaderState && LeaderState->IsA(UStateTether::StaticClass());
            }
            else
            {
                bFollowing = !Head->IsA(UGOAL_Sleep::StaticClass());
            }
        }
        if (DistSq > Squad->TetherHPDeactivateRadiusSqr)
            return Squad->TetherHighPriority;
        if (bFollowing || (Role == 3 && DistSq > Squad->TetherLPDeactivateRadiusSqr))
            return Squad->TetherLowPriority;
    }
    else if (DistSq > Squad->TetherHPActivateRadiusSqr)
    {
        return Squad->TetherHighPriority;
    }
    // 0x0022332a inline.
    if (DistSq > Squad->TetherLPActivateRadiusSqr && !Bot->ReservedNode)
        return Squad->TetherLowPriority;
    return 0.05f;
}

// 0x0022357f. the point man follows the tether pawn or goes to the tether target; the others follow the member with
// movement role 3 in formation (GetMemberWithRole, 0x000f841c).
void UStateTether::Plan()
{
    ASquad* Squad = Bot->Pawn->Squad;
    const INT Role = Squad->GetMovementRole(Bot->Pawn);
    if (Role == 3)
    {
        if (!Bot->bLeapFrog)
            Bot->SetGestureSuite(2);
        if (Bot->TetherPawn)
        {
            AddGoal(new(GetOuter()) UGOAL_Follow(Bot->TetherPawn, 192.f, 384.f));
        }
        else if (AActor* TetherTarget = Bot->TetherTarget)
        {
            if (Bot->bLeapFrog)
                AddGoal(new(GetOuter()) UGOAL_GotoCautious(TetherTarget->GetAnchor(), 0.f));
            else if (ANavigationPoint* Anchor = TetherTarget->GetAnchor())
                AddGoal(new(GetOuter()) UGOAL_Goto(Anchor, 0.f));
        }
    }
    else if (Role == 4 || Role == 5)
    {
        if (!Bot->bLeapFrog || Bot->TetherPawn)
        {
            UGOAL_SquadFollow* Follow = new(GetOuter()) UGOAL_SquadFollow(Squad->GetMember(static_cast<BYTE>(3)), 128.f, 384.f);
            AddGoal(Follow);
            Follow->FollowOffsetForward = -192.f;
            Bot->SetGestureSuite(2);
            Follow->Formation = 1;
            Follow->FollowOffsetRight = Role == 4 ? 128.f : -128.f;
        }
        else if (Bot->TetherTarget)
        {
            AddGoal(new(GetOuter()) UGOAL_GotoCautious(Bot->TetherTarget->GetAnchor(), 256.f));
        }
    }
    AddGoal(new(GetOuter()) UGOAL_Sleep(1.f));
}

UBOOL UStateTether::Replan()
{
    if (!IsActive())
        return 0;
    ClearGoals();
    Bot->GestureGoals->Clear();
    Plan();
    return 1;
}

void UStateTether::UpdateSelf(FLOAT DeltaTime)
{
    Plan();
}

// ---------------------------------------------------------------------------------------------- idle states

UBOOL UStateWander::OnActivate()
{
    if (Bot->Pawn->bCanWalk)
        Bot->Run(0);
    Bot->EnableTurning(0, 1, 0);
    Bot->Pawn->CurrentIdleState = 1;
    ChangeAnimation(Bot->Pawn);
    return 1;
}

UBOOL UStateWander::OnShutdown()
{
    Bot->EnableTurning(1, 1, 0);
    return 1;
}

UBOOL UStateIdle::OnActivate()
{
    Bot->SetPawnIdle(1);
    ResetIdleTime();
    return 1;
}

// 0x00220791
void UStateIdle::UpdateSelf(FLOAT DeltaTime)
{
    TimeUntilNextIdle -= DeltaTime;
    if (!(TimeUntilNextIdle < 0.f))
        return;
    UClass* InfoClass = static_cast<ACTPawn*>(Bot->Pawn)->IdleInfoClass;
    if (InfoClass)
    {
        UIdleInfo* Info = Cast<UIdleInfo>(InfoClass->GetDefaultObject());
        if (Info)
        {
            FLOAT Total = 0.f;
            for (INT i = 0; i < Info->IdleAnimations.Num(); i++)
                Total += Info->IdleAnimations[i].RelativeWeight;
            FLOAT Pick = appRand() * Total * (1.f / 32767.f);
            // the Xbox leaves this unset (its slot still holds Total) when no entry is picked.
            FName Anim = NAME_None;
            for (INT i = 0; i < Info->IdleAnimations.Num(); i++)
            {
                if (Pick < 0.f)
                    break;
                const FIdleAnimInfo& Entry = Info->IdleAnimations[i];
                if (Entry.RelativeWeight > Pick)
                    Anim = Entry.AnimationName;
                Pick -= Entry.RelativeWeight;
            }
            if (Anim != NAME_None)
                AddGoal(new(GetOuter()) UGOAL_PlayAnim(Anim, NAME_None, 0, 1e10f, 0, 3));
        }
    }
    ResetIdleTime();
}

// 0x00223b67
void UStateWander::UpdateSelf(FLOAT DeltaTime)
{
    ANavigationPoint* Node = Bot->FindRandomNavNode(Bot->Pawn->Location, ANavigationPoint::StaticClass(), 2048.f, 0, 1, 0);
    if (!Node)
        return;
    Bot->SetFocus(Node);
    AddGoal(new(GetOuter()) UGOAL_Goto(Node, 0.f));
    AddGoal(new(GetOuter()) UGOAL_Sleep(appRand() * (5.f / 32767.f)));
}

void UStateIdle::ResetIdleTime()
{
    TimeUntilNextIdle = 1000.f;
    UClass* InfoClass = static_cast<ACTPawn*>(Bot->Pawn)->IdleInfoClass;
    if (!InfoClass)
        return;
    UIdleInfo* Info = Cast<UIdleInfo>(InfoClass->GetDefaultObject());
    if (!Info)
        return;
    if (Info->MaxTimeUntilNextCheck <= Info->MinTimeUntilNextCheck)
        TimeUntilNextIdle = Info->MinTimeUntilNextCheck;
    else
        TimeUntilNextIdle = appRand() * (Info->MaxTimeUntilNextCheck - Info->MinTimeUntilNextCheck) * (1.f / 32767.f) + Info->MinTimeUntilNextCheck;
}

// 0x00220adb. a stimulus to look at, when nothing more urgent holds the bot and it is not idling in state 9.
UBOOL UStateIdleSquad::ProcessStimulus(UStimulus* Stimulus)
{
    if (Bot->GetStimulusResponse(Stimulus) != 4)
        return 0;
    const FLOAT Priority = StimulusPriority(Stimulus, Stimulus->IsHostile(Bot->Pawn));
    if ((!Goals->Head || Goals->Head->Utility < Priority) && Bot->Pawn->CurrentIdleState != 9)
        Bot->SetFocalPoint(Stimulus->Location);
    return 1;
}

void UStateIdleSquad::DebugOutputSelf(FOutputDevice& Ar)
{
    if (Bot->ReservedNode)
        Ar.Logf(TEXT("ReservedNode: %s\n"), Bot->ReservedNode->GetName());
}

UBOOL UStateIdleSquad::OnShutdown()
{
    Bot->SetGestureSuite(0);
    Bot->SetPawnIdle(2);
    return 1;
}

ABactaDispenser* UStateIdleSquad::FindUsefulActor()
{
    APawn* P = Bot->Pawn;
    // full health
    if (P->HealthLevel == 3)
        return nullptr;
    FLOAT Range = 1024.f;
    if (P->Squad && Bot->PreventTether)
        Range = P->Squad->GetStanceParams()->BactaPreventRange;
    return Bot->FindClosestBactaDispenser(P->Location, Range);
}

FLOAT UStateIdleSquad::EstimateUtility(ACTBot* InBot, const ULocalSituation* Situation)
{
    UsefulActor = nullptr;
    if (IsActive() && Goals->Head && Goals->Head->Utility > 0.f)
        return Goals->Head->Utility;
    if (InBot->BestUtility > TetherUtility || !Bot->Pawn->Squad)
        return 0.1f;
    if (!(0.1f > Bot->Pawn->Squad->GetStanceParams()->TimeBeforeSeekingCover) || IsActive() || InBot->bLeapFrog)
        return 0.1f;
    const FLOAT Now = InBot->Level->TimeSeconds;
    if (!(Now - LastCoverCheck > 0.5f))
        return 0.1f;
    LastCoverCheck = Now;
    UsefulActor = FindUsefulActor();
    if (!UsefulActor && InBot->Pawn->Squad)
        UsefulActor = static_cast<ACTSquadNative*>(Bot->Pawn->Squad)->FindIdleSpot(Bot);
    return UsefulActor ? TetherUtility : 0.1f;
}

UBOOL UStateIdleSquad::OnActivate()
{
    static FName NAME_GestureSignalHold(TEXT("GestureSignalHold"), FNAME_Intrinsic);
    Bot->CanDodgeNow = 1;
    Bot->bAutoSelectRunOrWalk = 1;
    ASquad* Squad = Bot->Pawn->Squad;
    Bot->Stop();
    if (Squad && Squad->GetMovementRole(Bot->Pawn) == 3 && Bot->LastStateClass == UStateTether::StaticClass()
        && Bot->LastStateLength > 3.f && !Bot->GestureGoals->Head)
        AddGestureGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_GestureSignalHold, FName(NAME_spine1), 0, 1e10f, 0, 3));
    if (!UsefulActor)
    {
        ANavigationPoint* Reserved = Bot->ReservedNode;
        if (Reserved && (Reserved->bCombatNode || Reserved->bCoverPoint) && (Reserved->Location - Bot->Pawn->Location).SizeSquared() < 16384.f)
            UsefulActor = Reserved;
    }
    if (UsefulActor)
    {
        Bot->ReserveNode(UsefulActor->GetAnchor());
        UGoalObject* Goal;
        if (UsefulActor->IsA(ABactaDispenser::StaticClass()))
            Goal = new(GetOuter()) UGOAL_GetBacta(static_cast<ABactaDispenser*>(UsefulActor));
        else
            Goal = new(GetOuter()) UGOAL_GotoSpecial(Bot->ReservedNode, 0.f);
        Goal->Utility = TetherUtility;
        AddGoal(Goal);
    }
    if (Bot->ReservedNode && Squad)
        Squad->MakeFreeAgent(Bot->Pawn);
    FLOAT SeekTime = 6.f;
    if (Bot->Pawn->Squad)
        SeekTime = Bot->Pawn->Squad->GetStanceParams()->TimeBeforeSeekingCover;
    AWeapon* Best = WeaponChange(Bot->Pawn->Inventory, 1, 1);
    if (Best != Bot->Pawn->Weapon)
        AddGoal(new(GetOuter()) UGOAL_ChangeWeapon(Best));
    AddGoal(new(GetOuter()) UGOAL_Sleep(SeekTime, SeekTime * 1.33f));
    Bot->SetGestureSuite(2);
    return 1;
}

UBOOL UStateIdleSquad::AddBactaGoal()
{
    ABactaDispenser* Dispenser = FindUsefulActor();
    if (!Dispenser)
        return 0;
    Bot->ReserveNode(Dispenser->GetAnchor());
    UGoalObject* Goal = new(GetOuter()) UGOAL_GetBacta(Dispenser);
    Goal->Utility = TetherUtility;
    AddGoal(Goal);
    return 1;
}

UBOOL UStateIdleSquad::AddCoverGoal()
{
    ANavigationPoint* Reserved = Bot->ReservedNode;
    if (Reserved && (Reserved->bCombatNode || Reserved->bCoverPoint) && (Reserved->Location - Bot->Pawn->Location).SizeSquared() < 16384.f)
        return 1;
    Bot->ReserveNode(nullptr);
    if (Bot->Pawn->Squad)
    {
        ANavigationPoint* Spot = static_cast<ACTSquadNative*>(Bot->Pawn->Squad)->FindIdleSpot(Bot);
        Bot->ReserveNode(Spot);
        if (Spot && Bot->Pawn->GetAnchor() != Spot)
        {
            UGoalObject* Goal = new(GetOuter()) UGOAL_GotoSpecial(Spot, 0.f);
            Goal->Utility = TetherUtility;
            if (Spot->bCoverPoint)
                Bot->Pawn->PlayOwnedCue(0x5c, 60.f);
            AddGoal(Goal);
        }
    }
    return Bot->ReservedNode != nullptr;
}

void UStateIdleSquad::UpdateSelf(FLOAT DeltaTime)
{
    if (!AddBactaGoal())
        AddCoverGoal();
    // standing on a node nobody may idle at: wander off to a free one
    ANavigationPoint* Anchor = Bot->Pawn->GetAnchor();
    if (Anchor && (Anchor->bDontIdleHere || Anchor->referenceCount) && Bot->ReservedNode != Anchor && !Goals->Head)
    {
        AActor* Around = Bot->TetherTarget ? Bot->TetherTarget : Bot->Pawn;
        ANavigationPoint* Spot = Bot->FindRandomNavNode(Around->Location, ANavigationPoint::StaticClass(), 512.f, 0, 1, 0);
        if (Spot)
            AddGoal(new(GetOuter()) UGOAL_Goto(Spot, 0.f));
    }
    Bot->SetGestureSuite(2);
    APawn* P = Bot->Pawn;
    if (P->Squad && Bot->Level->TimeSeconds - Bot->StateActivationTime > 60.f)
    {
        APawn* Leader = P->Squad->SquadLeader;
        if (Leader && Leader->Controller && Leader->Controller->bIsPlayer && (Leader->Location - P->Location).SizeSquared() < 1048576.f)
            P->Squad->AddVoiceLineWithTimeout(P, 0x60, nullptr, 1.f, 150.f);
    }
    if (!Goals->Head)
    {
        if (Bot->Pawn->CurrentIdleState != 9)
            Bot->SetPawnIdle(1);
        AddGoal(new(GetOuter()) UGOAL_Sleep(appRand() * (1.f / 32767.f) + 1.f));
    }
}

UBOOL UStateDispensing::ProcessStimulus(UStimulus* Stimulus)
{
    if (Stimulus->Group() == 12)
    {
        Bot->StateWasForced = 0;
        Bot->ForceDecision();
    }
    return 1;
}

UBOOL UStateAsleep::ProcessStimulus(UStimulus* Stimulus)
{
    const INT Group = Stimulus->Group();
    if (Group == 12 || Group == 10 || Group == 13)
    {
        Bot->StateWasForced = 0;
        Bot->ForceDecision();
    }
    return 1;
}

UBOOL UStatePerched::UpdatePre(FLOAT DeltaTime)
{
    if (NextDetachTime != 0.f && NextDetachTime < Bot->Level->TimeSeconds)
    {
        Bot->StateWasForced = 0;
        Bot->ForceDecision();
    }
    return 1;
}

// 0x0022248a
UBOOL UStateRetreat::OnActivate()
{
    Bot->SetBestEnemy();
    Bot->SetFocus(Bot->Enemy);
    Bot->EnableTurning(1, 1, 0);
    ANavigationPoint* Start = Bot->Pawn->GetAnchor();
    const FVector Away = (Bot->Pawn->Location - Bot->Enemy->Location).SafeNormal();
    const FVector Dest = Bot->Pawn->Location + Away * 1000.f;
    ANavigationPoint* Cover = Bot->FindBestCoverpoint(Bot->Enemy->Location, Dest, Bot->Pawn->Weapon->AmmoType->Range, 0, 0, 0, 0, 0);
    if (!Cover || Cover == Start)
        return 1;
    if (!Bot->Level->Reachable(Start, Cover, Bot->Pawn, 0) || !Bot->Level->Reachable(Start, Cover, 2))
        return 1;
    static FName NAME_Retreat(TEXT("Retreat"), FNAME_Intrinsic);
    Bot->ReserveNode(Cover);
    AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_Retreat, NAME_None, 0, 1e10f, 0, 3));
    AddGoal(new(GetOuter()) UGOAL_Shoot(-1));
    AddGoal(new(GetOuter()) UGOAL_Goto(Cover, 0.f));
    AddGoal(new(GetOuter()) UGOAL_Shoot(0));
    AddGoal(new(GetOuter()) UGOAL_ChangePhysics(UGOAL_ChangePhysics::CrouchOnly, 1));
    return 1;
}

// 0x002227c1
FLOAT UStateRetreat::EstimateUtility(ACTBot* InBot, const ULocalSituation* Situation)
{
    AActor* Target = Situation->BestTarget;
    if (!Target)
        return 0.f;
    const FLOAT DistSq = (Bot->Pawn->Location - Target->Location).SizeSquared();
    if (!InBot)
        return 0.f;
    if (!(InBot->Pawn->MaxHealth * HealthThreshold > InBot->Pawn->Health))
        return 0.f;
    if (!(EnemyDist.Max * EnemyDist.Max > DistSq))
        return 0.f;
    if (Bot->GetReservedCover() && Bot->Pawn->GetAnchor() == Bot->GetReservedCover() && EnemyDist.Min * EnemyDist.Min < DistSq)
        return 0.f;
    return 0.8f;
}

// 0x00222a45
UBOOL UStateShutdown::OnActivate()
{
    APawn* P = Bot->Pawn;
    OldPhysics = P->Physics;
    OldIdleState = P->CurrentIdleState;
    Bot->SetPawnIdle(0);
    Bot->EnableTurning(0, 0, 0);
    if (Bot->Pawn->Flashlight)
        FlashlightTurnOff(Bot->Pawn->Flashlight);
    SetShields(Bot->Pawn, 0.f);
    Bot->Pawn->bPerceivedAsThreat = 0;
    StartedShutdown = 0;
    AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_Shutdown), NAME_None, 0, 1e10f, 0, 3));
    AddGoal(new(GetOuter()) UGOAL_ChangePhysics(BYTE(0)));
    return 1;
}

// 0x00222a18
UBOOL UStateShutdown::ProcessStimulus(UStimulus* Stimulus)
{
    if (Stimulus->Group() == 12)
    {
        Bot->StateWasForced = 0;
        Bot->ForceDecision();
    }
    return 1;
}

// 0x00222b33
UBOOL UStateShutdown::OnShutdown()
{
    if (!StartedShutdown)
    {
        Bot->Pawn->setPhysics(OldPhysics, nullptr, FVector(0.f, 0.f, 1.f));
        UGoalQueue* Reflex = Bot->ReflexGoals;
        Reflex->AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_Startup), NAME_None, 0, 1e10f, 0, 3));
        // faithful: the old idle state goes to the crouch-only constructor, so only its low bit is restored as ShouldCrouch.
        Bot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_ChangePhysics(UGOAL_ChangePhysics::CrouchOnly, OldIdleState));
        Bot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(Bot->Pawn, 0, 1, 0, 0));
        StartedShutdown = 1;
    }
    if (Bot->ReflexGoals->Head)
        return 0;
    APawn* P = Bot->Pawn;
    if (P->Flashlight)
        FlashlightTurnOn(P->Flashlight);
    SetShields(Bot->Pawn, Bot->Pawn->MaxShields);
    P = Bot->Pawn;
    P->TeamIndex = static_cast<APawn*>(P->GetClass()->GetDefaultObject())->TeamIndex;
    Bot->Pawn->bPerceivedAsThreat = 1;
    return 1;
}

// 0x00222d3b
UBOOL UStatePerched::OnActivate()
{
    MyPerch = static_cast<APerch*>(Bot->FindNearestNavNode(Bot->Pawn->Location, APerch::StaticClass(), 300.f, 0, 0, 0));
    Bot->SetFocus(Bot->Pawn);
    if (Bot->Pawn->Flashlight)
        FlashlightTurnOff(Bot->Pawn->Flashlight);
    OldPhysics = Bot->Pawn->Physics;
    Bot->Pawn->setPhysics(0xc, nullptr, FVector(0.f, 0.f, 1.f));
    if (MyPerch)
    {
        Bot->SetPawnIdle((!MyPerch->bCeiling || OldPhysics == 4) ? 5 : 4);
        Bot->Pawn->SetLocation(MyPerch->Location, 0);
        Bot->Pawn->SetRotation(MyPerch->Rotation);
        Bot->ReserveNode(MyPerch);
    }
    else
    {
        Bot->SetPawnIdle((Bot->Pawn->StartState == 2 || OldPhysics == 4) ? 5 : 4);
    }
    Bot->Pawn->bPerceivedAsThreat = 0;
    Bot->Pawn->AutoAimOffset = 0.f;
    StartedShutdown = 0;
    return 1;
}

// 0x00222e89
UBOOL UStatePerched::ProcessStimulus(UStimulus* Stimulus)
{
    const INT Group = Stimulus->Group();
    if (Group == 12 || Group == 9 || Group == 10 || Group == 4 || Group == 1)
    {
        Bot->StateWasForced = 0;
        Bot->ForceDecision();
    }
    else
    {
        if (Group != 14 || NextDetachTime != 0.f)
            return 0;
        NextDetachTime = Bot->Level->TimeSeconds + DetachDelayTime;
    }
    StimInstigator = Stimulus->Instigator;
    return 1;
}

// 0x00222f10
UBOOL UStatePerched::OnShutdown()
{
    if (!StartedShutdown)
    {
        ACTPawn* P = static_cast<ACTPawn*>(Bot->Pawn);
        UGoalObject* Last;
        if (P->PatrolRoute.Num() > 0 && P->PatrolRoute[0].Node)
        {
            if (OldPhysics == 4)
            {
                Bot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_WallDetach), NAME_None, 0, 1e10f, 0, 3));
                FPhysicsData Data;
                Data.Physics = 4;
                Data.IdleState = 2;
                Bot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_ChangePhysics(5, Data));
                Last = new(GetOuter()) UGOAL_GotoPointBlind(static_cast<ACTPawn*>(Bot->Pawn)->PatrolRoute[0].Node->Location, 100.f, 1);
            }
            else
            {
                Last = new(GetOuter()) UGOAL_JumpTo(static_cast<ACTPawn*>(Bot->Pawn)->PatrolRoute[0].Node);
            }
        }
        else
        {
            const FName Anim(P->CurrentIdleState == 5 ? NAME_WallDetach : NAME_CeilingDetach);
            Bot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_PlayAnim(Anim, NAME_None, 0, 1e10f, 0, 3));
            FPhysicsData Data;
            Data.Physics = OldPhysics == 4 ? 4 : 2;
            Data.IdleState = 2;
            Bot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_ChangePhysics(5, Data));
            Last = new(GetOuter()) UGOAL_WaitForLanding;
        }
        Bot->ReflexGoals->AddGoal(Last);
        if (StimInstigator)
            Bot->ReflexGoals->AddGoal(new(GetOuter()) UGOAL_TurnTo(StimInstigator, 0));
        StartedShutdown = 1;
    }
    if (Bot->ReflexGoals->Head)
        return 0;
    if (Bot->Pawn->Flashlight)
        FlashlightTurnOn(Bot->Pawn->Flashlight);
    APawn* P = Bot->Pawn;
    APawn* Default = static_cast<APawn*>(P->GetClass()->GetDefaultObject());
    P->AmbientGlow = Default->AmbientGlow;
    P = Bot->Pawn;
    P->AutoAimOffset = static_cast<APawn*>(P->GetClass()->GetDefaultObject())->AutoAimOffset;
    Bot->Pawn->bPerceivedAsThreat = 1;
    return 1;
}

UBOOL UStatePatrol::OnShutdown()
{
    APawn* P = Bot->Pawn;
    // patrol mode 3 runs once
    if (static_cast<ACTPawn*>(P)->PatrolMode == 3)
        GoalIndex = -1;
    if (ChangedGodStatus)
        Bot->bGodMode = InitialGodStatus;
    // PHYS_Flying keeps exact turning
    Bot->EnableTurning(1, 1, P->Physics == 4);
    Bot->EnableBotCombat(0);
    Bot->SetFocus(P);
    Bot->FullStop();
    return 1;
}

FLOAT UStatePatrol::EstimateUtility(ACTBot* InBot, const ULocalSituation* Situation)
{
    ACTPawn* P = static_cast<ACTPawn*>(Bot->Pawn);
    if (GoalIndex != -1 && P->PatrolRoute.Num())
        return P->PatrolPriority;
    return 0.f;
}

// 0x00222098
UBOOL UStatePatrol::OnActivate()
{
    APawn* P = Bot->Pawn;
    const UBOOL bFlying = P->Physics == 4;
    Bot->EnableTurning(bFlying, 1, bFlying);
    Bot->SetFocus(Bot->Pawn);
    const BYTE IdleState = static_cast<ACTPawn*>(Bot->Pawn)->CurrentIdleState;
    if (IdleState != 5 && IdleState != 4)
        Bot->SetPawnIdle(1);
    ChangedGodStatus = 0;
    InitialGodStatus = Bot->bGodMode;
    AddGoal(new(GetOuter()) UGOAL_Sleep(0.2f));
    return 1;
}

// 0x0022213c
void UStatePatrol::UpdateSelf(FLOAT DeltaTime)
{
    if (GoalIndex > 0)
    {
        ACTPawn* P = static_cast<ACTPawn*>(Bot->Pawn);
        const FName Event = P->PatrolRoute[GoalIndex - 1].Event;
        if (Event != NAME_None)
            Bot->eventTriggerEvent(Event, Bot, P);
    }
    ACTPawn* P = static_cast<ACTPawn*>(Bot->Pawn);
    if (GoalIndex >= P->PatrolRoute.Num() || GoalIndex == -1)
    {
        GoalIndex = -1;
        return;
    }
    const FPatrolPoint Point = P->PatrolRoute[GoalIndex];
    if (Point.Node)
    {
        ANavigationPoint* Dest = Point.Node->GetAnchor();
        ANavigationPoint* Current = Bot->Pawn->GetAnchor();
        if (Dest && Dest != Current)
        {
            Bot->SetFocus(Point.Node);
            if (!(Current && Current->IsA(APerch::StaticClass())))
            {
                APawn* Pawn = Bot->Pawn;
                if (Pawn->Physics != 1 && Pawn->Physics != 4)
                    Pawn->setPhysics(1, nullptr, FVector(0.f, 0.f, 1.f));
                Bot->Run(Bot->Pawn->bCanRun && Point.RunToNode);
            }
            AddGoal(new(GetOuter()) UGOAL_Goto(Dest, 0.f));
        }
    }
    if (Point.OrientToNode && Point.Node)
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Point.Node->Rotation, 1));
    if (Point.PauseTime > 0.f)
        AddGoal(new(GetOuter()) UGOAL_Sleep(Point.PauseTime));
    if (Point.Animation != NAME_None)
    {
        for (INT i = 0; i < Max(Point.NumAnimLoops, 1); i++)
            AddGoal(new(GetOuter()) UGOAL_PlayAnim(Point.Animation, NAME_None, 0, 0.f, 1, 3));
    }
    Bot->EnableBotCombat(Point.ShootWhileMoving);
    if (Point.PatrolPriorityOverride > 0.f)
        static_cast<ACTPawn*>(Bot->Pawn)->PatrolPriority = Point.PatrolPriorityOverride;
    if (Point.MakeInvulnerable)
    {
        Bot->bGodMode = 1;
        ChangedGodStatus = 1;
    }
    else if (ChangedGodStatus)
    {
        Bot->bGodMode = InitialGodStatus;
    }
    P = static_cast<ACTPawn*>(Bot->Pawn);
    const INT Num = P->PatrolRoute.Num();
    switch (P->PatrolMode)
    {
    case 0:
        if (++GoalIndex == Num)
            GoalIndex -= Num;
        break;
    case 1:
        if (GoalIndex == Num - 1)
            Step = -1;
        else if (GoalIndex == 0)
            Step = 1;
        GoalIndex += Step;
        break;
    case 2:
        GoalIndex = Num == 1 ? 0 : appRand() % (Num - 1);
        break;
    case 3:
        GoalIndex++;
        break;
    }
}

// ---------------------------------------------------------------------------------------------- investigating

void UStateInvestigate::ReleaseStimulus()
{
    if (CurrentStimulus && --CurrentStimulus->RefCount < 1)
        delete CurrentStimulus;
    CurrentStimulus = nullptr;
}

void UStateInvestigate::Destroy()
{
    ReleaseStimulus();
    UObject::Destroy();
}

UBOOL UStateInvestigate::OnActivate()
{
    APawn* P = Bot->Pawn;
    if (CurrentStimulus && UStimulus::Params[CurrentStimulus->StimType].Volume > 0.f && Bot->bPlayEmoteHear && P->Physics != 4
        && CurrentStimulus->IsHostile(P))
    {
        AddGoal(new(GetOuter()) UGOAL_TurnTo(CurrentStimulus->Location, 0));
        if (P->bIsSquadLeader && Bot->bCanGesture)
        {
            static FName NAME_GestureSignalHold(TEXT("GestureSignalHold"), FNAME_Intrinsic);
            AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_GestureSignalHold, NAME_None, 0, 1e10f, 0, 3));
        }
        else
        {
            AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(NAME_EmoteHearEnemy), NAME_None, 0, 1e10f, 0, 3));
            P->PlayOwnedCue(0x12, 5.f);
        }
    }
    if (CurrentStimulus)
        Plan();
    return 1;
}

FLOAT UStateInvestigate::EstimateUtility(ACTBot* InBot, const ULocalSituation* Situation)
{
    UStimulus* Strongest = InBot->StrongestStimulus;
    UBOOL bNew = 0;
    if (!IsActive())
        CurrentStimulusPriority = 0.f;
    if (Strongest)
    {
        const FLOAT Priority = InBot->GetStimulusPriority(Strongest);
        if (CurrentStimulusPriority < Priority)
        {
            if (CurrentStimulus)
            {
                if (--CurrentStimulus->RefCount < 1)
                    delete CurrentStimulus;
                if (IsActive())
                    ClearGoals();
            }
            CurrentStimulus = Strongest;
            Strongest->RefCount++;
            bInvestigating = 0;
            CurrentStimulusPriority = Priority;
            bNew = 1;
        }
    }
    return bInvestigating || bNew ? CurrentStimulusPriority : 0.f;
}

void UStateInvestigate::UpdateSelf(FLOAT DeltaTime)
{
    if (!bInvestigating && CurrentStimulus)
    {
        Plan();
    }
    else if (!Goals->Head && CurrentStimulus)
    {
        ReleaseStimulus();
        CurrentStimulus = nullptr;
        CurrentStimulusPriority = 0.f;
    }
}

// 0x002213c5. the goals for the stimulus's response.
void UStateInvestigate::Plan()
{
    INT Response = Bot->GetStimulusResponse(CurrentStimulus);
    APawn* P = Bot->Pawn;
    const FVector Loc = CurrentStimulus->Location;
    APawn* Inst = CurrentStimulus->Instigator;
    if (P->Squad && !P->Squad->WithinTetherLimits(Loc, Bot->TetherTarget, CurrentStimulusPriority) && Response == 13)
        Response = 4;
    switch (Response)
    {
    case 1:
    case 2:
        // a stimulus of type 1 is walked to when the pawn can walk; anything else is run to
        Bot->Run(!(Response == 1 && P->bCanWalk));
        Bot->SetFocalPoint(Loc);
        AddGoal(new(GetOuter()) UGOAL_Goto(Loc, 256.f));
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Loc, 0));
        AddGoal(new(GetOuter()) UGOAL_Sleep(2.f, 5.f));
        if (CurrentStimulus->IsHostile(P))
        {
            AddGoal(new(GetOuter()) UGOAL_PlaySound(0x13, 15.f, 0));
            if (Bot->bPlayEmoteHear)
                AddGoal(new(GetOuter()) UGOAL_PlayAnim(FName(TEXT("EmoteCuriousToRelax"), FNAME_Add), NAME_None, 0, 1e10f, 0, 3));
        }
        break;
    case 3:
    {
        ANavigationPoint* Anchor = P->GetAnchor();
        if (Anchor && (Loc - P->Location).SizeSquared() < 1048576.f)
        {
            // a node about 1024 units on, away from the stimulus
            const FVector Away = P->Location + (P->Location - Loc).SafeNormal() * 1024.f;
            FLOAT BestDistSq = 1e20f;
            ANavigationPoint* Best = nullptr;
            for (ANavigationPoint* Nav = Bot->Level->NavigationPointList; Nav; Nav = Nav->nextNavigationPoint)
            {
                if (!Bot->Level->Reachable(Anchor, Nav, 0))
                    continue;
                const FLOAT DistSq = (Nav->Location - Away).SizeSquared();
                if (DistSq < 4000000.f && DistSq < BestDistSq)
                {
                    BestDistSq = DistSq;
                    Best = Nav;
                }
            }
            if (Best)
                AddGoal(new(GetOuter()) UGOAL_Goto(Best, 0.f));
        }
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Loc, 0));
        break;
    }
    case 4:
        Bot->SetFocalPoint(Loc);
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Loc, 0));
        AddGoal(new(GetOuter()) UGOAL_Sleep(2.f));
        AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(P, 1, 1, 0, 0));
        break;
    case 5:
        P->bWantsToCrouch = 1;
        break;
    case 6:
        if (ANavigationPoint* Cover = Bot->FindBestCoverpoint(Loc, P->Location, 1000.f, 1, 1, 1, 0, 0))
            AddGoal(new(GetOuter()) UGOAL_Goto(Cover, 0.f));
        AddGoal(new(GetOuter()) UGOAL_TurnTo(static_cast<AActor*>(Inst), 0));
        AddGoal(new(GetOuter()) UGOAL_Sleep(2.f));
        break;
    case 11:
        bInvestigating = Bot->DoBumpResponse(CurrentStimulus, nullptr);
        return;
    case 13:
        if (CurrentStimulus->Responses != 0 || !Inst || Inst->bDismembered)
            return;
        if (P->Squad && !P->Squad->GetStanceParams()->bCheckCorpses)
            return;
        CurrentStimulus->Responses++;
        AddGoal(new(GetOuter()) UGOAL_CheckCorpse(Inst));
        break;
    case 17:
        if (!Inst)
            return;
        Bot->SetFocalPoint(Inst->Location);
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Inst->Location, 0));
        AddGoal(new(GetOuter()) UGOAL_Sleep(2.f));
        AddGoal(new(GetOuter()) UGOAL_ChangeAimTurn(P, 1, 1, 0, 0));
        break;
    case 18:
    {
        Bot->Run(1);
        ANavigationPoint* Anchor = P->GetAnchor();
        ANavigationPoint* InstAnchor = Inst ? Inst->GetAnchor() : nullptr;
        if (InstAnchor && Anchor && Bot->Level->Reachable(Anchor, InstAnchor, P, 0))
        {
            AddGoal(new(GetOuter()) UGOAL_Goto(InstAnchor, 256.f));
            AddGoal(new(GetOuter()) UGOAL_TurnTo(Loc, 0));
            AddGoal(new(GetOuter()) UGOAL_Sleep(2.f, 5.f));
            bInvestigating = 1;
        }
        if (bInvestigating || !Anchor)
            return;
        UReachSpec* Link = Anchor->GetLinkTowards(Loc, P, -1.f);
        if (!Link)
            return;
        AddGoal(new(GetOuter()) UGOAL_FollowLink(Link, 1));
        break;
    }
    default:
        return;
    }
    bInvestigating = 1;
}

void UStateInvestigate::DebugOutputSelf(FOutputDevice& Ar)
{
    if (CurrentStimulus)
    {
        const FString& Name = UStimulus::Params[CurrentStimulus->StimType].DebugString;
        Ar.Logf(TEXT("Stimulus Type: %s\n"), Name.Len() ? *Name : TEXT(""));
    }
}

void UStateInvestigate::FixupSubObjectPointers()
{
    if (CurrentStimulus)
        CurrentStimulus->GetClass()->CleanupDestroyed(reinterpret_cast<BYTE*>(CurrentStimulus));
    UStateObject::FixupSubObjectPointers();
}

void UStateInvestigate::OnResume()
{
    ClearGoals();
    bInvestigating = 0;
    CurrentStimulusPriority = 0.f;
    if (CurrentStimulus)
        ReleaseStimulus();
}

UBOOL UStateInvestigate::OnShutdown()
{
    if (CurrentStimulus)
        ReleaseStimulus();
    Bot->SetFocus(Bot->Pawn);
    CurrentStimulusPriority = 0.f;
    ClearGoals();
    if (Bot->Pawn->bCanRun)
        Bot->Run(1);
    return 1;
}

// ---------------------------------------------------------------------------------------------- attack states

void UStateAbstractAttack::Destroy()
{
    delete FollowEnemyGoal;
    FollowEnemyGoal = nullptr;
    UObject::Destroy();
}

void UStateAbstractAttack::FixupSubObjectPointers()
{
    UStateObject::FixupSubObjectPointers();
    if (FollowEnemyGoal)
        FollowEnemyGoal->FixupSubObjectPointers();
}

FColor UStateAbstractAttack::DebugColor() const
{
    FColor Color;
    Color.B = Color.G = 0;
    Color.R = Color.A = 0xff;
    return Color;
}

FColor UStateDispensing::DebugColor() const
{
    return FColor(0, 0, 0xff, 0xff);
}

FColor UStateShutdown::DebugColor() const
{
    return FColor(0, 0, 0xff, 0xff);
}

bool UStateTurretAttack::ModifySquadActionInfo(INT& IconX, INT& IconY, FString& Info)
{
    ASquadMarker* Marker = Bot->Pawn->SquadMarker;
    if (Marker)
    {
        IconX = Marker->HUDIconX;
        IconY = Marker->HUDIconY;
        Info = Marker->ActionString;
    }
    return Marker != nullptr;
}

void UStateHeavyAttack::OnResume()
{
    ClearGoals();
    Bot->Pawn->ArmorFactor = 0.f;
    LastManuver = 0;
}

UBOOL UStateHeavyAttack::UpdatePre(FLOAT DeltaTime)
{
    if (NextManuverTime != 0.f && NextManuverTime < Bot->Level->TimeSeconds)
        ClearGoals();
    return 1;
}

UBOOL UStateFlyingAttack::UpdatePre(FLOAT DeltaTime)
{
    if (Victim && Victim->AppearsDead())
    {
        ClearGoals();
        Victim = nullptr;
    }
    return 1;
}

UBOOL UStateTrandoshanAttack::ProcessStimulus(UStimulus* Stimulus)
{
    if (Stimulus->Group() != 10)
        return 0;
    if (Goals->Head && Goals->Head->IsA(UGOAL_Sleep::StaticClass()))
        ClearGoals();
    return 1;
}

// --------------------------------------------------------------------------------------------- squad attack

void UStateSquadAttack::OnResume()
{
    ClearGoals();
    if (Bot->Enemy)
        Bot->SetFocus(Bot->Enemy);
    ForceMoveModeDecision = 1;
}

void UStateSquadAttack::UpdateSelf(FLOAT DeltaTime)
{
    AActor* OldEnemy = Bot->Enemy;
    Bot->SetBestEnemy();
    AActor* NewEnemy = Bot->Enemy;
    if (!NewEnemy || !NewEnemy->IsValidEnemy())
    {
        Bot->SetEnemy(nullptr);
        Bot->SetFocus(Bot->Pawn);
        Bot->ExecutingCriticalGoal = 0;
        ClearGoals();
        Bot->StopShooting();
        Bot->ForceDecision();
        return;
    }
    if (NewEnemy != OldEnemy && Bot->bEnemyIsPawn && static_cast<APawn*>(NewEnemy)->BestGrenadeAgainst)
        Bot->Pawn->CurrentGrenade = WeaponChangeClass(Bot->Pawn->Inventory, static_cast<APawn*>(NewEnemy)->BestGrenadeAgainst);
    if (!SelectWeapon() && Bot->ShouldReloadSoon)
    {
        Bot->DoReload(Goals);
        return;
    }
    UpdateEnemyInfo();
    UpdateOffensiveMode();
    const FLOAT Now = Bot->Level->TimeSeconds;
    INT Excluded = 0;
    if (CurMoveMode)
    {
        Excluded = CurMoveMode->ExcludedModes();
        if (CurMoveMode->CanChange(this) && !CurMoveMode->IsValid(this))
            ClearMoveMode();
    }
    if (!CurMoveMode || ((Now > NextMoveModeTime || ForceMoveModeDecision) && CurMoveMode->CanChange(this)))
    {
        SetMoveMode(ComputeMoveMode(~Excluded));
        ForceMoveModeDecision = 0;
        NextMoveModeTime = Now + 3.f;
        if (Goals->Head)
        {
            Bot->StopShooting();
            return;
        }
    }
    if (!CurMoveMode)
    {
        Bot->Stop();
    }
    else
    {
        if (!MoveModeBegun)
        {
            CurMoveMode->Begin(this);
            MoveModeBegun = 1;
        }
        if (!Goals->Head)
            CurMoveMode->Update(this, DeltaTime);
    }
    // CurMoveMode is not checked again here, as on the Xbox
    // a burst is started only when none is being fired.
    if (InOffensiveMode && !Bot->bWantsToFire && CurMoveMode->CanShoot(this) && !Goals->Head)
        Bot->StartShooting(Bot->BurstCount);
}

UBOOL UStateSquadAttack::OnActivate()
{
    Bot->SetBestEnemy();
    Bot->CanDodgeNow = 1;
    Bot->CanReloadNow = 0;
    Bot->InAttackState = 1;
    Bot->SetPawnIdle(2);
    Bot->SetFocus(Bot->Enemy);
    Bot->EnableTurning(1, 1, 0);
    // the gestures stop (pc: ctgame 0x10041570)
    Bot->GestureGoals->Clear();
    APawn* P = Bot->Pawn;
    // squad slot 0x1f0
    if (ACTSquadNative* Squad = Cast<ACTSquadNative>(P->Squad))
        Squad->MakeFreeAgent(P);
    if (P && Bot->Enemy && Bot->bEnemyIsPawn)
    {
        P->PlayOwnedCue(static_cast<APawn*>(Bot->Enemy)->EnemySpottedCue, 60.f);
        AddGoal(new(GetOuter()) UGOAL_TurnTo(Bot->Enemy, 1));
        if (appRand() * (1.f / 32767.f) > 0.3f)
            AddGoal(new(GetOuter()) UGOAL_PlayAnim(NAME_EmoteSeeEnemy, NAME_None, 0, 1e10f, 0, 3));
    }
    AWeapon* Weapon = WeaponChange(P->Inventory, 1, 1);
    AddGoal(new(GetOuter()) UGOAL_ChangeWeapon(Weapon));
    return 1;
}

UBOOL UStateSquadAttack::OnShutdown()
{
    APawn* P = Bot->Pawn;
    if (P && P->Weapon && P->Weapon->InventoryGroup != 1)
    {
        P->PendingWeapon = WeaponChange(P->Inventory, 1, 1);
        ChangedWeapon(Bot->Pawn);
    }
    Bot->bCheckFavoriteWeapon = 0;
    UStateAbstractAttack::OnShutdown();
    Bot->CanReloadNow = 1;
    Bot->EnableTurning(0, 1, 0);
    BadCombatPts.Empty();
    P = Bot->Pawn;
    if (P && P->Squad)
        SetCombatRole(P->Squad, P, 0);
    return 1;
}

UBOOL UStateSquadAttack::SelectWeapon()
{
    BYTE Group = 1;
    ANavigationPoint* Node = Bot->ReservedNode;
    if (Node && Bot->Enemy && DistToEnemy > 768.f)
    {
        if (Node->bUseAntiArmor && !Node->bAntiArmorUsed && Bot->bAutoAntiArmor)
        {
            Group = 3;
            Bot->bCheckFavoriteWeapon = 1;
        }
        else if (Node->bUseSniper && !Node->bSniperUsed && Bot->bAutoSnipe)
        {
            Group = 2;
            Bot->bCheckFavoriteWeapon = 1;
        }
    }
    AWeapon* Current = Bot->Pawn->Weapon;
    if (Current && Group == Current->InventoryGroup)
        return 0;
    AddGoal(new(GetOuter()) UGOAL_ChangeWeapon(WeaponChange(Bot->Pawn->Inventory, Group, 1)));
    return 1;
}

INT UStateSquadAttack::ComputeMoveMode(INT Excluded)
{
    (void)Excluded;
    APawn* P = Bot->Pawn;
    if (DistToEnemy < 250.f && Bot->bEnemyIsPawn && !FallBackFromEnemy && !static_cast<APawn*>(Bot->Enemy)->bNeverMeleeMe
        && Bot->CanMoveTo(Bot->Enemy->Location, Bot->Enemy))
        return 0x100;
    UBOOL bPreferTether = 0;
    if (P->Squad && Bot->PreventTether)
        bPreferTether = P->Squad->GetStanceParams()->FavorCombatNearestTether;
    ANavigationPoint* Old = Bot->ReservedNode;
    UBOOL bKeep = 0;
    if (Old)
        bKeep = Old->IsValidForTarget(Bot->Enemy->Location) && !Old->bCombatNode;
    if (!bKeep)
    {
        if (P->Squad)
            SetCombatRole(P->Squad, P, 4);
        ANavigationPoint* Node = nullptr;
        if (P->Weapon)
        {
            const AActor* From = Bot->PreventTether ? Bot->PreventTether : static_cast<AActor*>(P);
            Node = Bot->FindSquadCoverOrCombat(Bot->Enemy->Location, From->Location, BadCombatPts, P->Weapon->AmmoType->Range, 1, 1,
                !FallBackFromEnemy, bPreferTether, 0);
        }
        if (Node != Old)
        {
            ClearGoals();
            if (Node)
            {
                Bot->EnableTurning(0, 1, 0);
                Bot->Run(1);
                AddGoal(new(GetOuter()) UGOAL_GotoSpecial(Node, Node->bCombatNode ? 120.f : 0.f));
                Bot->StopShooting();
                InOffensiveMode = 0;
                NextToggleAttackTime = Bot->Level->TimeSeconds + 0.1f;
                Bot->ReserveNode(Node);
            }
        }
    }
    if (ANavigationPoint* Node = Bot->ReservedNode)
    {
        if (!Node->MostRecentOccupant)
            Node->MostRecentOccupant = Bot->Pawn;
        if (Node->bCombatNode)
        {
            if (Bot->Pawn->Squad)
                SetCombatRole(Bot->Pawn->Squad, Bot->Pawn, 1);
            return 0x10000;
        }
        if (Node->bCoverPoint)
        {
            if (Bot->Pawn->Squad)
                SetCombatRole(Bot->Pawn->Squad, Bot->Pawn, 4);
            ACoverPoint* Cover = static_cast<ACoverPoint*>(Node);
            if (Cover->CanCornerLeft || Cover->CanCornerRight)
                return 0x20000;
            return Bot->Pawn->GunHeight > Cover->CoverHeight ? 0x200 : 0x1000;
        }
    }
    Bot->ReserveNode(nullptr);
    if (Bot->Pawn->Squad)
        SetCombatRole(Bot->Pawn->Squad, Bot->Pawn, 4);
    if (InOffensiveMode && !Bot->SafeToShootFromPawn(Bot->Enemy))
    {
        InOffensiveMode = 0;
        NextToggleAttackTime = Bot->Level->TimeSeconds + 0.25f;
        return 4;
    }
    if (Bot->Pawn->Squad)
        SetCombatRole(Bot->Pawn->Squad, Bot->Pawn, 4);
    const FLOAT Range = SafeDistance + (Melee ? 500.f : 100.f);
    if ((DistToEnemy <= Range && CanSeeEnemy) || Bot->OutsidePreventTether(Bot->Enemy, Bot->PreventRange))
        return 0x20;
    return 0x800;
}
