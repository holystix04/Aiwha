#include "CTGamePrivate.h"

using namespace CTGame;

// 0x00202463
void ACTMarker::DebugOutputSelf(FOutputDevice& Ar)
{
    // ASquadMarker's own override 0x000f8319 is not written yet; this reaches the nearest written base.
    ASquadMarker::DebugOutputSelf(Ar);
    for (INT i = 0; i < TotalParticipants; i++)
        Ar.Logf(TEXT("Participant: %s\n"), Participants[i].Member ? Participants[i].Member->GetName() : TEXT("None"));
}

// 0x00201e55
void ACTMarker::SetMarkerNoGoalPriority(FLOAT Priority)
{
    for (INT i = 0; i < TotalParticipants; i++)
        if (APawn* Member = Participants[i].Member)
            static_cast<ACTBot*>(Member->Controller)->SetMarkerStatePriority(Priority, 1);
}

// 0x00201f11
UBOOL ACTMarker::Initiate(APawn* Instigator)
{
    if (!Super::Initiate(Instigator))
        return 0;
    for (INT i = 0; i < TotalParticipants; i++)
    {
        if (APawn* Member = Participants[i].Member)
        {
            ACTBot* Bot = static_cast<ACTBot*>(Member->Controller);
            Bot->GestureGoals->Clear();
            Bot->SetMarkerStatePriority(1.f, 0);
        }
    }
    return 1;
}

void ACTMarker::MemberKilled(APawn* Victim, AController* Killer, UClass* DamageType)
{
    if (!bMarkerActive)
        return;
    if (Participants[0].Member == Victim)
    {
        if (bComplete)
            CompleteMarker();
        else
            CancelMarker(nullptr);
        return;
    }
    if (!Squad)
        return;
    for (INT i = 1; i < TotalParticipants; i++)
    {
        if (Participants[i].Member == Victim)
        {
            RemoveParticipant(i);
            Participants[i].Member = nullptr;
        }
    }
    if (ACTBot* Bot = Cast<ACTBot>(Victim->Controller))
        Bot->GetStateObject(UStateMarker::StaticClass(), 1)->ClearGoals();
}

// 0x00202273
void ACTMarker::execMemberKilled(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, Victim);
    P_GET_OBJECT(AController, Killer);
    P_GET_OBJECT(UClass, DamageType);
    P_FINISH;
    MemberKilled(Victim, Killer, DamageType);
}

UBOOL ACTMarker::CancelMarker(APawn* Instigator)
{
    static FName NAME_Disabled(TEXT("Disabled"), FNAME_Intrinsic);
    static FName NAME_Enabled(TEXT("Enabled"), FNAME_Intrinsic);
    // a player cancels only while the marker is underway (action 2)
    if (!bMarkerActive || (eventCurrentMarkerAction() != 2 && Instigator))
        return 0;
    ACTSquadNative* CTSquad = static_cast<ACTSquadNative*>(Squad);
    if (InitiateStance)
        CTSquad->ChangeStance(UStancePreviousOrder::StaticClass(), 0, nullptr);
    OnCancel(Instigator);
    if (Instigator)
    {
        Squad->RemoveVoiceLinesRegardingSubject(this);
        if (Level->TimeSeconds - Squad->LastRecallTime > 0.05f)
            Squad->AddVoiceLineWithTimeout(Squad->SquadLeader, CancelCue, this, 2.f, 4.f);
    }
    APawn* Leader = Participants[0].Member;
    if (!Leader->AppearsDead())
    {
        // cue 98 for a cancel within a second of activating
        const BYTE Cue = !Instigator || Level->TimeSeconds - LastActivateTime >= 1.f ? CancelConfirmCue : 98;
        Squad->AddVoiceLine(Leader, Cue, this, -1.f);
    }
    FinishMarker();
    CTSquad->RemoveAssignmentsByOwnerAll(this);
    if (!IsInState(NAME_Disabled))
        GotoState(NAME_Enabled);
    EnableAlternates(1);
    return 1;
}

UBOOL ACTMarker::FailMarker(APawn* Instigator)
{
    static FName NAME_Enabled(TEXT("Enabled"), FNAME_Intrinsic);
    if (!bMarkerActive)
        return 0;
    if (eventCurrentMarkerAction() != 2 && Instigator)
        return 0;
    OnCancel(Instigator);
    Squad->RemoveVoiceLinesRegardingSubject(this);
    // the squad member that failed says so; the cue's speaker is the instigator, null for none
    Squad->AddVoiceLine(Instigator, 0x5e, nullptr, -1.f);
    FinishMarker();
    static_cast<ACTSquadNative*>(Squad)->RemoveAssignmentsByOwnerAll(this);
    GotoState(NAME_Enabled);
    EnableAlternates(1);
    return 1;
}

void ACTMarker::UnderwayCallback()
{
    for (INT i = 0; i < TotalParticipants; i++)
    {
        APawn* Member = Participants[i].Member;
        if (!Member)
            continue;
        ACTBot* Bot = static_cast<ACTBot*>(Member->Controller);
        Bot->CanDodgeNow = 0;
        Bot->EnableBotCombat(0);
        Bot->SetFocus(Bot->Pawn);
        Member->bDisallowPainAnims = 1;
    }
}

void ACTBot::EnableBotCombat(UBOOL bEnable)
{
    if (!bEnable)
    {
        if (bBotCombatEnabled)
            StopShooting();
    }
    else
    {
        CanReloadNow = 1;
    }
    bBotCombatEnabled = bEnable;
}

// 0x00225239
UGoalObject* ACTMarker::AddMarkerGoal(APawn* Member, FLOAT Priority, UGoalObject* Goal)
{
    if (!Member)
        return nullptr;
    return static_cast<ACTSquadNative*>(Squad)->AddMarkerGoal(Member, Priority, Goal, this, 0);
}

// 0x00227c1b
void ACTMarker::AddMarkerCue(APawn* Member, BYTE Cue, FLOAT Timeout)
{
    Squad->AddVoiceLineWithTimeout(Member, Cue, this, Timeout, -1.f);
}

// 0x0020230a
void ACTMarker::SnapActorToNavPt(AActor* Other, ANavigationPoint* Nav)
{
    Other->SnapToNavPt(Nav);
    if (Other->IsA(APawn::StaticClass()))
    {
        if (ACTBot* Bot = Cast<ACTBot>(static_cast<APawn*>(Other)->Controller))
            Bot->ReserveNode(Nav);
    }
}

// 0x00225265
UBOOL AMarkerGetBactaNative::SortParticipants(INT Count, INT Sorted)
{
    if (Count <= 0)
        return 0;
    INT Best = -1;
    FLOAT BestRatio = 0.999f;
    for (INT i = 0; i < Count; i++)
    {
        APawn* Member = Participants[i].Member;
        const FLOAT Ratio = Member->Health / Member->MaxHealth;
        if (BestRatio > Ratio)
        {
            BestRatio = Ratio;
            Best = i;
        }
    }
    // only the member pointers swap, not the rest of the entries.
    if (Best > 0)
    {
        APawn* Swap = Participants[0].Member;
        Participants[0].Member = Participants[Best].Member;
        Participants[Best].Member = Swap;
    }
    return Best >= 0 && Participants[0].Member->HealthLevel != 3;
}

// 0x002252dd
UBOOL AMarkerGetBactaNative::IsLastStage()
{
    APawn* Member = Participants[0].Member;
    if (!Member)
        return 1;
    switch (MarkerStage)
    {
    case 0:
        static_cast<ACTBot*>(Member->Controller)->ReserveNode(Anchor->NavPts[0]);
        AddMarkerGoal(Member, 1.f, new(GetOuter()) UGOAL_GetBacta(static_cast<ABactaDispenser*>(Anchor)));
        return 0;
    case 1:
        return 1;
    }
    return 0;
}

// 0x00225350. the Xbox builds a "Reviving" name here when there is an anchor and never uses it.
void AMarkerReviveOther::CompleteMarker()
{
    ASquadMarker::CompleteMarker();
}

// 0x00225385
UBOOL AMarkerReviveOther::IsLastStage()
{
    APawn* Member = Participants[0].Member;
    if (!Member)
        return 1;
    switch (MarkerStage)
    {
    case 0:
    {
        ACTSquadNative* CTSquad = static_cast<ACTSquadNative*>(Squad);
        const INT Index = CTSquad->FindAssignmentIndex(UGOAL_HealOther::StaticClass(), Anchor, 0);
        if (Index >= 0)
            CTSquad->RemoveAssignment(Index, 1);
        AddMarkerGoal(Member, 1.f, new(GetOuter()) UGOAL_HealOther(static_cast<APawn*>(Anchor)));
        return 0;
    }
    case 1:
        bComplete = !static_cast<APawn*>(Anchor)->AppearsDead();
        return 1;
    }
    return 0;
}
