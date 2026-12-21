#include "CTGamePrivate.h"
#include "UnEngineGlobals.h"
#include "UnAudio.h"
#include "UnPath.h"

using namespace CTGame;

// ---------------------------------------------------------------------------------------------- goal queues

void UGoalQueue::AddGoal(UGoalObject* Goal)
{
    Goal->Bot = Bot;
    if (!Head)
    {
        Head = Goal;
    }
    else
    {
        Tail->NextGoal = Goal;
        Goal->PrevGoal = Tail;
    }
    Tail = Goal;
}

void UGoalQueue::InsertGoalByUtility(UGoalObject* Goal)
{
    Goal->Bot = Bot;
    if (Head)
    {
        if (Head->Utility < Goal->Utility)
        {
            Goal->NextGoal = Head;
            Head->PrevGoal = Goal;
            if (Head->Status == 3)
                Head->Deactivate();
            Head = Goal;
            return;
        }
        UGoalObject* Prev = Head;
        UGoalObject* Next = Prev->NextGoal;
        while (Next && Goal->Utility <= Next->Utility)
        {
            Prev = Next;
            Next = Next->NextGoal;
        }
        Prev->NextGoal = Goal;
        Goal->PrevGoal = Prev;
        Goal->NextGoal = Next;
        if (Next)
        {
            Next->PrevGoal = Goal;
            return;
        }
    }
    else
    {
        Head = Goal;
    }
    Tail = Goal;
}

UBOOL UGoalQueue::RemoveGoal(UGoalObject* Goal)
{
    UGoalObject* Prev = nullptr;
    UGoalObject* It = Head;
    for (; It && It != Goal; It = It->NextGoal)
        Prev = It;
    if (It == Head && It)
        Head = It->NextGoal;
    if (It == Tail)
        Tail = Prev;
    if (!It)
        return 0;
    if (It->PrevGoal)
        It->PrevGoal->NextGoal = It->NextGoal;
    if (It->NextGoal)
        It->NextGoal->PrevGoal = Prev;
    It->Deactivate();
    delete It;
    return 1;
}

void UGoalQueue::Suspend()
{
    if (Head && Head->Status != 0)
    {
        Head->Deactivate();
        if (Head->Status == 3)
            Head->Status = 0;
    }
}

void UGoalQueue::Clear()
{
    if (GIsGarbageCollecting)
        return;
    Suspend();
    while (Head)
        PopFront();
}

void UGoalObject::Deactivate()
{
    Clear();
    if (Status == 3)
        Status = 0;
}

// ---------------------------------------------------------------------------------------------- goal updates

void UGoalQueue::AddGoalToFront(UGoalObject* Goal)
{
    Goal->Bot = Bot;
    if (!Head)
    {
        Tail = Goal;
    }
    else
    {
        Goal->NextGoal = Head;
        Head->PrevGoal = Goal;
    }
    Head = Goal;
}

void UGoalQueue::PopFront()
{
    UGoalObject* Front = Head;
    if (!Front)
        return;
    UBOOL bActionChanged = 0;
    if (Front->Status != GS_Inactive)
    {
        Front->Deactivate();
        APawn* P = Bot->Pawn;
        INT Unknown1, Unknown2;
        if (P && P->Squad && Front->ModifySquadActionInfo(Unknown1, Unknown2, P->ActionString))
            bActionChanged = 1;
    }
    GoalDeletionCallback(Head);
    if (!Head->NextGoal)
    {
        Tail = nullptr;
        Head = nullptr;
    }
    else
    {
        Head->NextGoal->PrevGoal = nullptr;
        Head = Head->NextGoal;
    }
    if (bActionChanged)
        Bot->Pawn->Squad->UpdateSquadActionInfo(Bot->Pawn);
    delete Front;
}

BYTE UGoalQueue::UpdateSubgoals(FLOAT DeltaTime)
{
    UBOOL bLatent = 0;
    while (Head && !bLatent)
    {
        bLatent = Head->IsLatent();
        if (Head->Status == GS_Inactive)
        {
            Head->Status = GS_InProgress;
            Head->OnActivate();
        }
        BYTE Result = Head->Status;
        if (Result == GS_InProgress)
            Result = Head->Update(DeltaTime);
        switch (Result)
        {
        case GS_PlanFailure:
            Clear();
            return GS_PlanFailure;
        case GS_ExecutionFailure:
            Clear();
            if (--FailuresLeft > 0 && Replan())
                return GS_InProgress;
            return GS_ExecutionFailure;
        case GS_InProgress:
            return GS_InProgress;
        case GS_Success:
            PopFront();
            break;
        }
    }
    return Head ? GS_InProgress : GS_Success;
}

BYTE UGoalObject::Update(FLOAT DeltaTime)
{
    Status = PreUpdate(DeltaTime);
    if (Status == GS_InProgress)
    {
        Status = UpdateSubgoals(DeltaTime);
        if (Status == GS_Success)
            Status = UpdateSelf(DeltaTime);
    }
    return Status;
}

void UGoalQueue::Destroy()
{
    if (!GIsGarbageCollecting)
        Suspend();
    // port: a goal deleted while its bot is in another state stays in the squad assignments. the xbox reads it from
    // freed pool memory, here that is a crash.
    if (!GIsGarbageCollecting && IsGoal() && Bot && Bot->Pawn)
    {
        if (ACTSquadNative* Squad = Cast<ACTSquadNative>(Bot->Pawn->Squad))
            Squad->RemoveAssignmentsOfGoal(static_cast<UGoalObject*>(this));
    }
    for (UGoalObject* Goal = Head; Goal;)
    {
        UGoalObject* Next = Goal->NextGoal;
        delete Goal;
        Goal = Next;
    }
    UObject::Destroy();
}

void UGoalQueue::DebugOutput(FOutputDevice& Ar)
{
    DebugOutputSelf(Ar);
    if (!Head)
        return;
    Ar.Logf(TEXT("Goals:\n"));
    for (UGoalObject* Goal = Head; Goal; Goal = Goal->NextGoal)
        Goal->DebugOutputSelf(Ar);
}

void UGoalQueue::FixupSubObjectPointers()
{
    GetClass()->CleanupDestroyed(reinterpret_cast<BYTE*>(this));
    for (UGoalObject* Goal = Head; Goal; Goal = Goal->NextGoal)
        Goal->FixupSubObjectPointers();
}

void UGoalQueue::GoalDeletionCallback(UGoalObject* Goal)
{
    if (!GIsGarbageCollecting && !IsGoal() && Bot->CurrentState)
        Bot->CurrentState->GoalDeletionCallback(Goal);
}

void UGoalQueue::DebugDraw(FLineBatcher& Batcher)
{
    for (UGoalObject* Goal = Head; Goal; Goal = Goal->NextGoal)
        Goal->DebugDraw(Batcher);
}

UBOOL UGoalQueue::Replan()
{
    // faithful: the bot's current state is not checked for null
    if (!IsGoal())
        return Bot->CurrentState->Replan();
    return 0;
}

void UGoalObject::DebugOutputSelf(FOutputDevice& Ar)
{
    AActor* Subject = GetSubject();
    Ar.Logf(TEXT("%s %s\n"), GetClass()->GetName(), Subject ? Subject->GetName() : TEXT(""));
}

void UStateObject::AddGoal(UGoalObject* Goal)
{
    Goals->AddGoal(Goal);
    Goal->TopLevel = 1;
}

void UStateObject::AddGestureGoal(UGoalObject* Goal)
{
    Bot->GestureGoals->AddGoal(Goal);
    Goal->TopLevel = 1;
}

void UStateObject::Update(FLOAT DeltaTime)
{
    if (!UpdatePre(DeltaTime))
        return;
    const BYTE Result = Goals->UpdateSubgoals(DeltaTime);
    if (Result == UGoalQueue::GS_Success)
        UpdateSelf(DeltaTime);
    else if (Result != UGoalQueue::GS_InProgress)
        Replan();
}


// ---------------------------------------------------------------------------------------------- squads

UClass* ACTSquadNative::DefaultStanceClass()
{
    return UStanceSearchAndDestroy::StaticClass();
}

namespace
{
    struct FMemberDistance
    {
        INT Index;
        FLOAT DistSq;
    };
}

void ACTSquadNative::AssignMovementRoles(UBOOL bForce)
{
    if (!FormationFocus)
    {
        for (INT i = 1; i < SquadMembers.Num(); i++)
        {
            APawn* Member = SquadMembers[i].Pawn;
            if (Member && Member->Controller && Member->Controller->IsAvailable())
                SquadMembers[i].MovementRole = 2;
        }
        ResetTethers();
        return;
    }
    // members that move get roles 3 and up, nearest the focus first
    TArray<FMemberDistance> Movers;
    for (INT i = 0; i < SquadMembers.Num(); i++)
    {
        APawn* Member = SquadMembers[i].Pawn;
        if (!Member || !Member->Controller || Member->Controller->bIsPlayer || Member->AppearsDead()
            || !Member->Controller->IsAvailable())
        {
            SquadMembers[i].MovementRole = 0;
        }
        else if (SquadMembers[i].MovementRole != 2 || (bForce && !Member->Controller->InAttackState))
        {
            FMemberDistance& Entry = Movers[Movers.Add(1)];
            Entry.Index = i;
            Entry.DistSq = (Member->Location - FormationFocus->Location).SizeSquared();
            SquadMembers[i].MovementRole = 1;
        }
    }
    if (!Movers.Num())
        return;
    // pc (ctgame 0x10005e10): appQsort, whose comparer (0x100019c0) never answers equal
    appQsort(&Movers[0], Movers.Num(), sizeof(FMemberDistance), [](const void* A, const void* B)
    {
        return static_cast<const FMemberDistance*>(B)->DistSq < static_cast<const FMemberDistance*>(A)->DistSq ? 1 : -1;
    });
    for (INT i = 0; i < Movers.Num(); i++)
        SquadMembers[Movers[i].Index].MovementRole = static_cast<BYTE>(i + 3);
    ResetTethers();
}

BYTE ACTSquadNative::AssignStackingRole(APawn* Member)
{
    const INT Index = GetMemberIndex(Member);
    ACTBot* MyBot = static_cast<ACTBot*>(Member->Controller);
    for (INT i = 0; i < SquadMembers.Num(); i++)
    {
        APawn* OtherPawn = SquadMembers[i].Pawn;
        if (i == Index || !OtherPawn)
            continue;
        ACTBot* OtherBot = Cast<ACTBot>(OtherPawn->Controller);
        if (!OtherBot || OtherBot->ReservedNode != MyBot->ReservedNode)
            continue;
        // 1e20 with no enemy, further than any enemy is (pc: ctgame 0x100044b0).
        const FLOAT MyDist = MyBot->Enemy ? (MyBot->Enemy->Location - Member->Location).SizeSquared() : 1e20f;
        const FLOAT OtherDist = OtherBot->Enemy ? (OtherBot->Enemy->Location - OtherPawn->Location).SizeSquared() : 1e20f;
        if (OtherDist <= MyDist)
        {
            SquadMembers[i].CombatRole = 2;
            SquadMembers[Index].CombatRole = 3;
        }
        else
        {
            SquadMembers[Index].CombatRole = 2;
            SquadMembers[i].CombatRole = 3;
        }
        return SquadMembers[Index].CombatRole;
    }
    SquadMembers[Index].CombatRole = 2;
    return 2;
}

void ACTSquadNative::IncapMaintainOrders(APawn* Member)
{
    if (Member == SquadLeader && Member->SquadMarker && Member->SquadMarker->bMarkerActive)
        Member->SquadMarker->CancelMarker(Member);
}

// a member's active marker that may be cancelled once underway is cancelled
static void CancelCancellableMarker(APawn* Member)
{
    ASquadMarker* Marker = Member->SquadMarker;
    if (Marker && Marker->bMarkerActive && Marker->bCanCancelAfterUnderway)
        Marker->CancelMarker(nullptr);
}

void ACTSquadNative::IncapReviveSquadLeader(APawn* Member)
{
    if (Member != SquadLeader || !Member->SquadMarker)
        return;
    APawn* Closest = GetClosestSquadMemberTo(Member, 0, 0, 1e10f);
    ASquadMarker* Marker = Member->SquadMarker;
    if (Marker->bMarkerActive && Closest != Marker->Participants[0].Member)
    {
        Marker->CancelMarker(nullptr);
        // missing null check on the closest member, as on the Xbox
        CancelCancellableMarker(Closest);
    }
    if (!Member->SquadMarker->bMarkerActive)
    {
        Member->PlayOwnedCue(0xbd, -1.f);
        if (Closest)
            CancelCancellableMarker(Closest);
        static_cast<ACTMarker*>(Member->SquadMarker)->eventExecuteMarker(Member);
    }
}

void ACTSquadNative::PlayerWentBerserk(APawn* Player)
{
    static FName NAME_PlayerBerserk(TEXT("PlayerBerserk"), FNAME_Intrinsic);
    if (Player != SquadLeader)
        return;
    eventTriggerEvent(NAME_PlayerBerserk, Player, Player);
    APawn* Closest = GetClosestSquadMemberTo(Player->Location, nullptr, 0, 1, 1e10f);
    if (Closest)
        AddVoiceLine(Closest, 0x66, nullptr, -1.f);
    for (INT i = 0; i < SquadMembers.Num(); i++)
    {
        APawn* Member = SquadMembers[i].Pawn;
        if (Member != SquadLeader)
            Member->Controller->SetEnemy(SquadLeader);
    }
    SquadLeader = Closest;
    ChangeStance(UStanceFormUp::StaticClass(), 0, nullptr);
}

void ACTSquadNative::RemoveFromSquad(APawn* Member)
{
    ASquad::RemoveFromSquad(Member);
    if (ACTBot* Bot = Cast<ACTBot>(Member->Controller))
        Bot->ForceDecision();
}

void ACTSquadNative::MakeFreeAgent(APawn* Member)
{
    FMemberInfo& Info = SquadMembers[GetMemberIndex(Member)];
    if (Info.MovementRole != 2)
    {
        Info.MovementRole = 2;
        AssignMovementRoles(0);
    }
}

void ACTSquadNative::InitiateMarker(ASquadMarker* Marker, APawn* Instigator)
{
    if (Instigator == SquadLeader && Level->TimeSeconds - Marker->LastActivateTime > 2.f)
    {
        if (!Marker->CustomInitiateSound)
            AddVoiceLineWithTimeout(SquadLeader, Marker->InitiateCue, Marker, 2.f, 6.f);
        else
            AddVoiceLine(SquadLeader, Marker->CustomInitiateSound, nullptr, -1.f);
        AddVoiceLine(Marker->Participants[0].Member, Marker->ConfirmCue, Marker, -1.f);
    }
    if (Marker->InitiateStance)
        ChangeStance(Marker->InitiateStance, 0, nullptr);
    Marker->LastActivateTime = Level->TimeSeconds;
    AssignMovementRoles(0);
    Marker->IsLastStage();
}

void ACTSquadNative::AssignStanceIcon(APawn* Member)
{
    if (USquadStance* Params = GetHUDStanceParams())
        AssignMemberIcon(Member, Params->HUDIconX, Params->HUDIconY);
}

AActor* ACTSquadNative::GetFutureObjective()
{
    for (INT i = CurrentObjective + 1; i < Objectives.Num(); i++)
    {
        const BYTE Type = Objectives[i].ObjectiveType;
        if (Type == 0 || Type == 2)
            return Objectives[i].Actor;
    }
    return nullptr;
}

// 0x00205a59
void ACTSquadNative::execUpdate(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(DeltaTime);
    P_FINISH;
    Update(DeltaTime);
}

void ACTSquadNative::Update(FLOAT DeltaTime)
{
    if (!SquadMembers.Num() || CheckForSquadDeath())
        return;
    if (SquadLeader)
        SquadLeader->GetAnchor();

    // an engage order ends with its target
    // ST_EngageTarget
    if (StanceType == 4 && (!CommandedEnemy || !CommandedEnemy->IsValidEnemy()))
    {
        if (SquadLeader)
            if (APawn* Member = GetClosestSquadMemberTo(SquadLeader, 0, 0, 1e10f))
                AddVoiceLineWithTimeout(Member, 0x6f, CommandedEnemy, 2.f, 15.f);
        CommandedEnemy = nullptr;
        ChangeStance(UStancePreviousOrder::StaticClass(), 0, nullptr);
    }
    DetermineBattleStatus();
    if (!CountAliveMembers(0))
        return;

    if (bNonPlayersIncapacitated && !bInBattle && SquadLeader && !SquadLeader->AppearsDead()
        && Level->TimeSeconds - LastMemberKilledTime > 20.f && Level->TimeSeconds - LastBattleCueTime > 30.f)
    {
        LastBattleCueTime = Level->TimeSeconds + 60.f;
        PlayOwnedSound(SquadIncapSound, 0);
    }
    if (StanceType == 0)
    {
        ChangeStance(DefaultStanceClass(), 0, nullptr);
        return;
    }
    if (Level->TimeSeconds > GetStanceParams()->NextStanceTime + LastCommandTime)
        ChangeStance(GetStanceParams()->NextStance, 0, nullptr);
    while (!bObjectivePrepped)
        PrepareObjective();
    CheckGotoForCompletion(NextGoto);
    if (NextRequiredGoto != NextGoto)
        CheckGotoForCompletion(NextRequiredGoto);
    while (!bObjectivePrepped)
        PrepareObjective();

    // someone on a revive marker gets a medic: an existing heal assignment that can still reach them, or the closest
    // friendly member
    APawn* Incapacitated = GetIncapacitatedMember();
    if (Incapacitated && Cast<AMarkerReviveOther>(Incapacitated->SquadMarker))
    {
        UBOOL bAssigned = 0;
        for (INT i = FindAssignmentIndex(UGOAL_HealOther::StaticClass(), Incapacitated, 0); i >= 0 && !bAssigned;)
        {
            FSquadAssignment& Assignment = Assignments[i];
            AController* Controller = Assignment.Member->Controller;
            if (!Assignment.Member->IsIncapacitated()
                && WithinTetherLimits(Incapacitated->Location, static_cast<ACTBot*>(Controller)->TetherTarget, Assignment.Goal->Utility))
            {
                bAssigned = 1;
            }
            else
            {
                RemoveAssignment(i, 1);
                i = FindAssignmentIndex(UGOAL_HealOther::StaticClass(), Incapacitated, 0);
            }
        }
        if (!bAssigned)
        {
            APawn* Medic = GetClosestSquadMemberTo(Incapacitated, 0, 1, 1e10f);
            // 2 is friendly
            if (Medic && Medic->GetRelationTowards(Incapacitated) == 2)
            {
                if (WithinTetherLimits(Incapacitated->Location, static_cast<ACTBot*>(Medic->Controller)->TetherTarget, 0.5f))
                    AddSquadGoal(Medic, 0.5f, new(GetOuter()) UGOAL_HealOther(Incapacitated), SquadLeader, 0, 1);
                if (bSquadSeesEnemy && Incapacitated == SquadLeader)
                {
                    AddVoiceLine(Medic, 0x22, nullptr, 2.f);
                    AddVoiceLine(Medic, 0x5f, nullptr, 30.f);
                }
            }
        }
    }
    NextUpdateTime = Level->TimeSeconds + 0.5f;
}

// 0x001ff7bc
void ACTSquadNative::execUpdateVoice(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(DeltaTime);
    P_FINISH;
    UpdateVoice(DeltaTime);
}

void ACTSquadNative::UpdateVoice(FLOAT DeltaTime)
{
    if (CurrentSoundID)
    {
        // keep waiting while the source with that id has not finished
        if (GAudioSubsystem)
        {
            FAbstractSource* Found = nullptr;
            for (INT i = 0; i < GAudioSubsystem->GetSourceCount() && !Found; i++)
            {
                FAbstractSource* Source = GAudioSubsystem->GetSourceByIndex(i);
                if (Source->Id == CurrentSoundID)
                    Found = Source;
            }
            for (INT i = 0; i < GAudioSubsystem->QueuedSources.Num() && !Found; i++)
            {
                if (GAudioSubsystem->QueuedSources[i]->Id == CurrentSoundID)
                    Found = GAudioSubsystem->QueuedSources[i];
            }
            if (Found && !Found->IsFinished())
                goto NextLine;
        }
        CurrentSoundID = 0;
        CurrentSound = nullptr;
    }
NextLine:
    if (!CurrentSoundID && VoiceLines.Num())
    {
        FSquadVoiceLine& Line = VoiceLines[0];
        // cue 34 is a pause of TriggerInterval seconds
        if (Line.Cue == 34)
        {
            NextVoiceUpdateTime = Level->TimeSeconds + Line.TriggerInterval;
            VoiceLines.Remove(0, 1);
            return;
        }
        if (Line.Member && !Line.Member->AppearsDead() && Level->TimeSeconds < Line.TimeMustPlayBy)
        {
            USound* Sound;
            if (!Line.Sound)
            {
                Sound = Line.Member->PlayOwnedCue(Line.Cue, Line.TriggerInterval);
            }
            else
            {
                Sound = Line.Sound;
                Line.Member->PlayOwnedSound(Sound, 0);
            }
            if (Sound && GAudioSubsystem)
            {
                CurrentSound = Sound;
                FAbstractSource* Source = nullptr;
                const INT Index = GAudioSubsystem->GetSourceIndex(Line.Member, Sound);
                if (Index >= 0)
                {
                    Source = GAudioSubsystem->GetSourceByIndex(Index);
                }
                else
                {
                    for (INT i = 0; i < GAudioSubsystem->QueuedSources.Num() && !Source; i++)
                    {
                        if (GAudioSubsystem->QueuedSources[i]->Matches(Line.Member, Sound))
                            Source = GAudioSubsystem->QueuedSources[i];
                    }
                }
                if (Source)
                    CurrentSoundID = Source->Id;
            }
        }
        VoiceLines.Remove(0, 1);
    }
    NextVoiceUpdateTime = Level->TimeSeconds + 0.25f;
}

UBOOL ACTSquadNative::CheckForSquadDeath()
{
    bNonPlayersIncapacitated = 1;
    const UBOOL bLeaderDown = SquadLeader && SquadLeader->IsIncapacitated();
    UBOOL bAllDead = 1;
    UBOOL bLeaderReachable = 0;
    for (INT i = 0; i < SquadMembers.Num(); i++)
    {
        APawn* Member = SquadMembers[i].Pawn;
        if (!Member || Member->AppearsDead())
            continue;
        bAllDead = 0;
        AController* Controller = Member->Controller;
        if (Controller && !Controller->bIsPlayer)
        {
            bNonPlayersIncapacitated = 0;
            // the xbox does not check the cast before the call
            if (bLeaderDown && static_cast<ACTBot*>(Controller)->CanPathTo(SquadLeader))
                bLeaderReachable = 1;
        }
    }
    if (bLeaderDown && !bLeaderReachable && !SquadLeader->IsDead())
    {
        if (bAllDead)
            PlayOwnedSound(SquadDeathSound, 0);
        SquadLeader->eventBleedOut();
    }
    return bAllDead;
}

void ACTSquadNative::DetermineBattleStatus()
{
    bSquadSeesEnemy = 0;
    bEnemySeesSquad = 0;
    bEnemiesPresent = 0;
    for (INT i = 0; i < SquadMembers.Num(); i++)
    {
        APawn* Member = SquadMembers[i].Pawn;
        if (!Member || Member->AppearsDead())
            continue;
        if (Member->TargetedByCount)
            bEnemySeesSquad = 1;
        AController* Controller = Member->Controller;
        if (!Controller)
            continue;
        if (Controller->Enemy && Controller->Enemy->IsValidEnemy())
            bSquadSeesEnemy = 1;
        if (ACTBot* Bot = Cast<ACTBot>(Controller))
        {
            if (Bot->Situation->EnemiesICanDetect)
                bSquadSeesEnemy = 1;
            if (Bot->Situation->TotalEnemies)
                bEnemiesPresent = 1;
        }
    }
    const UBOOL bSeesEnemy = bSquadSeesEnemy;
    const FLOAT Time = Level->TimeSeconds;
    if (bSeesEnemy == bInBattle)
    {
        if (Time - LastBattleCueTime > 90.f && !VoiceLines.Num())
        {
            if (!bSeesEnemy)
            {
                // the battle is over
                APawn* Member;
                if (Time - WhenBattleEnded > 80.f && SquadLeader && (Member = GetClosestSquadMemberTo(SquadLeader, 0, 0, 768.f)) != nullptr)
                {
                    AddVoiceLine(Member, 0x33, nullptr, 300.f);
                    LastBattleCueTime = Level->TimeSeconds;
                }
            }
            else if (Time - WhenBattleBegun > 120.f && SquadLeader)
            {
                // two members talk about the fight
                APawn* First = GetClosestSquadMemberTo(SquadLeader, 0, 0, 1024.f);
                APawn* Second = First ? GetClosestSquadMemberTo(First, 0, 0, 768.f) : nullptr;
                if (Second && First->GetSoundFromCue(0x31, 360.f, 0))
                {
                    AddVoiceLine(First, 0x31, nullptr, -1.f);
                    AddVoiceLine(Second, 0x32, nullptr, -1.f);
                    LastBattleCueTime = Level->TimeSeconds;
                }
            }
        }
    }
    else if (!bSeesEnemy)
    {
        WhenBattleEnded = Time;
    }
    else if (Time - WhenBattleEnded > 3.f)
    {
        WhenBattleBegun = Time;
    }
    bInBattle = bSeesEnemy;
}

void ACTSquadNative::ChangeStance(UClass* NewStance, UBOOL bCommanded, AActor* Argument)
{
    USquadStance* Params = static_cast<USquadStance*>(NewStance->GetDefaultObject());
    UClass* StanceClass = NewStance;
    // 4 engage target, 7 the last commanded stance, 8 the default stance
    if (Params->StanceType == 4 && !Argument)
    {
        Argument = LastCommandedStanceArgument;
        StanceClass = LastCommandedStance;
        Params = static_cast<USquadStance*>(StanceClass->GetDefaultObject());
    }
    if (Params->StanceType == 8)
    {
        StanceClass = DefaultStanceClass();
        Params = static_cast<USquadStance*>(StanceClass->GetDefaultObject());
    }
    else if (Params->StanceType == 7)
    {
        Argument = LastCommandedStanceArgument;
        StanceClass = LastCommandedStance;
        Params = static_cast<USquadStance*>(StanceClass->GetDefaultObject());
    }
    const INT AliveCount = CountAliveMembers(0);
    if (!AliveCount && Params->StanceType != 4)
        return;
    // stances that never time out are the ones the HUD shows
    if (Params->NextStanceTime > 1e10f)
        HUDStance = StanceClass;
    if (Params->StanceType == 0)
        return;

    LastCommandTime = Level->TimeSeconds;
    UClass* OldStance = Stance;
    Stance = StanceClass;
    if (bCommanded && Params->StanceType != 4)
    {
        if (Level->TimeSeconds - LastDirectCommandTime >= 1.f)
            RecentDirectCommandCount = 0;
        else if (StanceClass != LastCommandedStance)
            RecentDirectCommandCount++;
        LastCommandedStance = StanceClass;
        LastCommandedStanceArgument = Argument;
        LastDirectCommandTime = Level->TimeSeconds;
    }
    StanceType = Params->StanceType;
    RemoveAssignmentsByOwner(OldStance, nullptr);
    NextCantFireTime = Level->TimeSeconds;
    RallyActor->bHidden = 1;

    switch (StanceType)
    {
    // form up
    case 1:
        FormationFocus = SquadLeader;
        CommandedEnemy = nullptr;
        break;
    case 2:
        FormationFocus = nullptr;
        CommandedEnemy = nullptr;
        break;
    // secure a position
    case 3:
        FormationFocus = Argument;
        RallyActor->SetStaticMesh(RallyPointMesh);
        RallyActor->SetDrawScale(1.f);
        // the xbox passes the argument on as a nav point unchecked
        SetRallyLocation(static_cast<ANavigationPoint*>(Argument), 0, nullptr);
        CommandedEnemy = nullptr;
        if (FormationFocus && bCommanded)
        {
            FVector Location = FormationFocus->Location;
            Location.Z -= FormationFocus->CollisionHeight;
            XLevel->SpawnActor(SecureAreaEffect, NAME_None, Location, FormationFocus->Rotation);
        }
        break;
    // engage a target
    case 4:
        CommandedEnemy = Argument;
        FormationFocus = Argument;
        if (Argument)
        {
            static FName NAME_root(TEXT("root"), FNAME_Intrinsic);
            AActor* Effect = XLevel->SpawnActor(EngageEffectClass, NAME_None, CommandedEnemy->Location, CommandedEnemy->Rotation,
                nullptr, 0, 0, CommandedEnemy);
            if (!CommandedEnemy->IsA(ATurret::StaticClass()))
                CommandedEnemy->AttachToBone(Effect, NAME_root);
            RemoveAssignmentsByOwner(SquadLeader, nullptr);
        }
        break;
    default:
        CommandedEnemy = nullptr;
        // search and destroy
        if (StanceType == 5)
        {
            FormationFocus = LatestGotoPoint;
            SetupSearchAndDestroyIcon();
        }
        break;
    }

    AssignMovementRoles(1);
    SetupTethers(Params);
    PurgeStanceOrderLines();
    if (SquadLeader)
    {
        APawn* Member = GetClosestSquadMemberTo(SquadLeader, 0, 0, 1e10f);
        if (bCommanded && Params->StanceChangeEvent != NAME_None)
            eventTriggerEvent(Params->StanceChangeEvent, this, SquadLeader);
        if (AliveCount && Member && bCommanded)
        {
            const BYTE Cue = static_cast<USquadStance*>(Stance->GetDefaultObject())->ActivateCue;
            AddVoiceLine(SquadLeader, Cue, Stance, 2.f);
            // the same order given too often gets an answer of its own
            if (RecentDirectCommandCount > 3)
                AddVoiceLineWithTimeout(Member, 0x62, Stance, 2.f, 15.f);
            else
                AddVoiceLineWithTimeout(Member, Cue, Stance, 2.f, -1.f);
        }
    }
}

void ACTSquadNative::PrepareObjective()
{
    bObjectivePrepped = 1;
    const INT Index = CurrentObjective;
    if (Index >= Objectives.Num())
    {
        if (StanceType == 5)
            ChangeStance(UStanceFormUp::StaticClass(), 0, nullptr);
        return;
    }
    if (Index == NextGoto)
    {
        LatestGotoPoint = Cast<ANavigationPoint>(Objectives[NextGoto].Actor);
        if (StanceType == 5)
        {
            FormationFocus = LatestGotoPoint;
            AssignMovementRoles(1);
            SetupTethers(GetStanceParams());
            LastSDChangeTime = Level->TimeSeconds;
            SetupSearchAndDestroyIcon();
        }
        return;
    }
    if (Index == NextWaitFor)
        return;
    FSquadObjective& Objective = Objectives[Index];
    // 1 wait for an event, 3 run a marker
    if (Objective.ObjectiveType == 1)
    {
        CurrentObjective = Index + 1;
        bObjectivePrepped = 0;
    }
    else if (Objective.ObjectiveType == 3)
    {
        ASquadMarker* Marker = Cast<ASquadMarker>(Objective.Actor);
        if (Marker && Marker->eventCurrentMarkerAction() == 1 && (Objective.bMarkerAllStances || StanceType == 5))
        {
            if (APawn* Member = GetClosestSquadMemberTo(Marker->Location, nullptr, 0, 0, 1e10f))
                Marker->eventExecuteMarker(Member);
            else
                GLog->Logf(TEXT("ACTSquadNative::PrepareObjective: trying to execute marker %s but no instigator"), Marker->GetName());
        }
        CurrentObjective++;
        bObjectivePrepped = 0;
    }
}

void ACTSquadNative::CheckGotoForCompletion(INT Index)
{
    if (Index >= Objectives.Num() || Index >= NextWaitFor)
        return;
    APawn* Checker = SquadLeader;
    // search and destroy measures from the member with movement role 3
    if (!bUsePlayerPosForObjectives && StanceType == 5)
        Checker = GetMember(static_cast<BYTE>(3));
    if (!Checker)
        return;
    const FSquadObjective& Objective = Objectives[Index];
    const FLOAT Radius = Objective.Radius > 1.f ? Objective.Radius : DefaultSearchAndDestroyRadius;
    if (!Objective.Actor || (Objective.Actor->Location - Checker->Location).SizeSquared() < Radius * Radius)
        CompleteGotoObjective(Index);
}

void ACTSquadNative::CompleteGotoObjective(INT Index)
{
    if (NextGoto == Index || NextRequiredGoto == Index)
    {
        CurrentObjective = Index;
        CompleteObjective(Index);
    }
}

void ACTSquadNative::CompleteObjective(INT Index)
{
    FSquadObjective& Objective = Objectives[Index];
    if (SquadLeader)
    {
        if (APlayerController* Player = Cast<APlayerController>(SquadLeader->Controller))
        {
            if (Player->Pawn && Objective.CompleteSound)
                Player->Pawn->PlayOwnedSound(Objective.CompleteSound, 0);
            // the hud shows the objective's text
            if (Player->myHUD && Objective.CompleteText.Len())
                HUDAddCriticalMessage(Player->myHUD, Objective.CompleteText, 3.f, RedText());
        }
    }
    // 0 and 2 are gotos, 1 and 2 wait for an event
    if (Objective.ObjectiveType == 0 || Objective.ObjectiveType == 2)
    {
        if (Index == NextRequiredGoto)
            NextGoto = NextRequiredGoto = NextRequiredGoto + 1;
        else
            NextGoto++;
        SetupNextGoto();
    }
    if (Objective.ObjectiveType == 1 || Objective.ObjectiveType == 2)
    {
        NextWaitFor++;
        SetupNextTrigger();
    }
    if (Index == CurrentObjective)
    {
        bObjectivePrepped = 0;
        CurrentObjective = Index + 1;
    }
}

// 0x00203d9a
void ACTSquadNative::DebugOutputSelf(FOutputDevice& Ar)
{
    AActor::DebugOutputSelf(Ar);
    Ar.Logf(TEXT("Num Assignments: %d\n"), Assignments.Num());
    Ar.Logf(TEXT("Num Objectives: %d\n"), Objectives.Num());
    if (bInBattle)
        Ar.Logf(TEXT("In Battle: %d   Time since battle begun: %.1f\n"), 1, (DOUBLE)(Level->TimeSeconds - WhenBattleBegun));
    else
        Ar.Logf(TEXT("In Battle: %d   Time since battle ended: %.1f\n"), 0, (DOUBLE)(Level->TimeSeconds - WhenBattleEnded));
    Ar.Logf(TEXT("Enemies can see us: %d\n"), (INT)bEnemySeesSquad);
    Ar.Logf(TEXT("We see enemies: %d\n"), (INT)bSquadSeesEnemy);
    Ar.Logf(TEXT("Enemies present: %d\n"), (INT)bEnemiesPresent);
    Ar.Logf(TEXT("Latest goto point: %s\n"), LatestGotoPoint ? LatestGotoPoint->GetName() : TEXT("None"));
    if (CurrentObjective >= Objectives.Num())
    {
        Ar.Logf(TEXT("All Objectives Completed\n"));
    }
    else
    {
        Ar.Logf(TEXT("CurrentObjective: %d\n"), CurrentObjective);
        const FSquadObjective& Objective = Objectives[CurrentObjective];
        switch (Objective.ObjectiveType)
        {
        case 0:
            Ar.Logf(TEXT("GotoNode: %s  Tag: %s\n"), Objective.Actor ? Objective.Actor->GetName() : TEXT("None!"), *Objective.Tag);
            break;
        case 1:
            Ar.Logf(TEXT("WaitForEvent: %s\n"), *Objective.Tag);
            break;
        case 2:
            Ar.Logf(TEXT("GotoUnlessEvent: Node: %s Event: %s\n"), Objective.Actor ? Objective.Actor->GetName() : TEXT("None!"), *Objective.Tag);
            break;
        }
    }
    if (NextWaitFor != CurrentObjective && NextWaitFor < Objectives.Num())
        Ar.Logf(TEXT("NextWaitEvent: %d, %s\n"), NextWaitFor, *Objectives[NextWaitFor].Tag);
    // faithful: the next goto's actor is not tested for null.
    if (NextGoto != CurrentObjective && NextGoto < Objectives.Num())
        Ar.Logf(TEXT("NextGoto: %d, %s\n"), NextGoto, Objectives[NextGoto].Actor->GetName());
    if (NextRequiredGoto != CurrentObjective && NextRequiredGoto < Objectives.Num() && Objectives[NextRequiredGoto].Actor)
        Ar.Logf(TEXT("NextRequiredGoto: %d, %s\n"), NextRequiredGoto, Objectives[NextRequiredGoto].Actor->GetName());
}

// 0x0020408b
void ACTSquadNative::PostBeginPlay()
{
    ASquad::PostBeginPlay();
    LastCommandedStance = DefaultStanceClass();
    FindObjectivePoints();
    SetupNextTrigger();
    SetupNextGoto();
    // the xbox also sets a flag bit in VoiceLines' max and reserves room for 10 lines; the port's TArray has neither.
}

// 0x00203c2a
void ACTSquadNative::FindObjectivePoints()
{
    for (INT i = 0; i < Objectives.Num(); i++)
    {
        FSquadObjective& Objective = Objectives[i];
        if (Objective.ObjectiveType != 0 || Objective.Actor)
            continue;
        ANavigationPoint* Found = nullptr;
        for (INT j = 0; j < XLevel->Actors.Num() && !Found; j++)
        {
            AActor* Actor = XLevel->Actors[j];
            if (Actor && Actor->IsA(ANavigationPoint::StaticClass()) && Actor->Tag == Objective.Tag)
                Found = static_cast<ANavigationPoint*>(Actor);
        }
        if (!Found)
            GLog->Logf(TEXT("LD ERROR! Squad Goto objective with invalid objective tag: %s. Please fix objectives list in %s\n"), *Objective.Tag, GetName());
        Objective.Actor = Found;
    }
}

void ACTSquadNative::SetupNextGoto()
{
    const INT Count = Objectives.Num();
    if (NextGoto >= Count)
        return;
    while (Objectives[NextGoto].ObjectiveType != 0 && Objectives[NextGoto].ObjectiveType != 2)
        if (++NextGoto >= Objectives.Num())
            return;
    FSquadObjective& Objective = Objectives[NextGoto];
    if (!Objective.Actor)
        return;
    if (Objective.bOptional)
    {
        // the next goto that has to be reached
        NextRequiredGoto = NextGoto;
        while (NextRequiredGoto < Count)
        {
            const FSquadObjective& Other = Objectives[NextRequiredGoto];
            if (Other.Actor && (Other.ObjectiveType == 0 || Other.ObjectiveType == 2) && !Other.bOptional)
                break;
            if (++NextRequiredGoto >= Objectives.Num())
                return;
        }
        return;
    }
    if (Objective.Actor->IsA(ANavigationPoint::StaticClass()))
    {
        NextGotoPoint = static_cast<ANavigationPoint*>(Objective.Actor);
        NextRequiredGoto = NextGoto;
    }
}

void ACTSquadNative::SetupNextTrigger()
{
    HiddenTag = NAME_None;
    while (NextWaitFor < Objectives.Num())
    {
        const FSquadObjective& Objective = Objectives[NextWaitFor];
        if (Objective.ObjectiveType == 1 || Objective.ObjectiveType == 2)
        {
            HiddenTag = Objective.Tag;
            return;
        }
        NextWaitFor++;
    }
}

APawn* ACTSquadNative::GetIncapacitatedMember(UBOOL bIncludeLeader)
{
    for (INT i = bIncludeLeader ? 0 : 1; i < SquadMembers.Num(); i++)
    {
        APawn* Member = SquadMembers[i].Pawn;
        // 0x00202719
        if (Member && Member->IsIncapacitated() && !Member->bBeingRevivedByPlayer)
            return Member;
    }
    return nullptr;
}

INT ACTSquadNative::FindAssignmentIndex(UClass* GoalClass, AActor* Subject, INT Start) const
{
    for (INT i = Start; i < Assignments.Num(); i++)
        if (Assignments[i].Goal->GetClass() == GoalClass && Assignments[i].Subject == Subject)
            return i;
    return -1;
}

INT ACTSquadNative::FindAssignmentIndexByOwner(UObject* Owner, APawn* Member, INT Start) const
{
    for (INT i = Start; i < Assignments.Num(); i++)
        if (Assignments[i].Owner == Owner && (!Member || Member == Assignments[i].Member))
            return i;
    return -1;
}

void ACTSquadNative::RemoveAssignment(INT Index, UBOOL bRemoveGoal)
{
    if (Index < 0)
        return;
    FSquadAssignment& Assignment = Assignments[Index];
    if (bRemoveGoal && Assignment.Goal)
    {
        ACTBot* Bot = Cast<ACTBot>(Assignment.Member->Controller);
        // faithful: an assignment of a member that is no longer a bot is left in the list
        if (!Bot)
            return;
        UGoalObject* Goal = Assignment.Goal;
        if (UStateObject* State = Bot->GetStateObject(Assignment.StateClass, 0))
            State->Goals->RemoveGoal(Goal);
        // port: deleting the goal already dropped its assignment through UGoalQueue::Destroy
        if (Index >= Assignments.Num() || Assignments[Index].Goal != Goal)
            return;
    }
    Assignments.Remove(Index, 1);
}

void ACTSquadNative::RemoveAssignmentsOfGoal(UGoalObject* Goal)
{
    for (INT i = Assignments.Num() - 1; i >= 0; i--)
    {
        if (Assignments[i].Goal == Goal)
            RemoveAssignment(i, 0);
    }
}

void ACTSquadNative::RemoveAssignmentsByOwner(UObject* Owner, APawn* Member)
{
    for (INT i; (i = FindAssignmentIndexByOwner(Owner, Member, 0)) >= 0;)
        RemoveAssignment(i, 1);
}

INT ACTSquadNative::FindAssignmentIndexByMember(const APawn* Member, INT Start) const
{
    for (INT i = Start; i < Assignments.Num(); i++)
        if (Assignments[i].Member == Member)
            return i;
    return -1;
}

void ACTSquadNative::RemoveAssignmentsByMember(APawn* Member)
{
    for (INT i; (i = FindAssignmentIndexByMember(Member, 0)) >= 0;)
        RemoveAssignment(i, 1);
}

FSquadAssignment& ACTSquadNative::AddAssignment(APawn* Member, UGoalObject* Goal, UObject* Owner, UClass* StateClass, UBOOL bParallelGoal)
{
    FSquadAssignment& Assignment = Assignments[Assignments.Add()];
    Assignment.Member = Member;
    Assignment.Subject = Goal->GetSubject();
    Assignment.Goal = Goal;
    Assignment.Owner = Owner;
    Assignment.bParallelGoal = bParallelGoal;
    Assignment.StateClass = StateClass;
    return Assignment;
}

UGoalObject* ACTSquadNative::AddSquadGoal(APawn* Member, FLOAT Utility, UGoalObject* Goal, UObject* Owner, UBOOL bParallelGoal, UBOOL bByUtility)
{
    ACTBot* Bot = Cast<ACTBot>(Member->Controller);
    if (!Bot)
        return nullptr;
    UStateObject* State = Bot->GetStateObject(UStateSquad::StaticClass(), 1);
    Goal->TopLevel = 1;
    Goal->Utility = Utility;
    if (bByUtility)
        State->Goals->InsertGoalByUtility(Goal);
    else
        State->Goals->AddGoal(Goal);
    AddAssignment(Member, Goal, Owner, UStateSquad::StaticClass(), bParallelGoal);
    return Goal;
}

void ACTSquadNative::SetRallyLocation(ANavigationPoint* Point, UBOOL bHidden, AActor* Marker)
{
    if (!Marker)
        Marker = RallyActor;
    if (!Point)
    {
        Marker->bHidden = 1;
        return;
    }
    FVector Location = Point->Location;
    Location.Z -= Point->CollisionHeight;
    XLevel->FarMoveActor(Marker, Location, 0, 1, 0);
    Marker->bHidden = bHidden;
}

void ACTSquadNative::SetupSDIcon(INT Index, AActor* Marker)
{
    if (Index >= Objectives.Num())
        return;
    const UBOOL bHideIcon = Level->Game->bHideSquadSDIcon;
    if (AActor* Actor = Objectives[Index].Actor)
        SetRallyLocation(Actor->GetAnchor(), bHideIcon, Marker);
    if (Level->Game->bHideSquadSDIcon)
        return;
    const FSquadObjective& Objective = Objectives[Index];
    const FLOAT Radius = Objective.Radius > 1.f ? Objective.Radius : DefaultSearchAndDestroyRadius;
    if (UStaticMesh* Mesh = Objective.bOptional ? OptionalSDMesh : SearchAndDestroyMesh)
    {
        Marker->SetStaticMesh(Mesh);
        Marker->SetDrawScale(Radius * (1.f / 512.f));
    }
}

void ACTSquadNative::SetupSearchAndDestroyIcon()
{
    SetupSDIcon(NextRequiredGoto, RallyActor);
    if (NextGoto == NextRequiredGoto)
        OptionalRallyActor->bHidden = 1;
    else
        SetupSDIcon(NextGoto, OptionalRallyActor);
}

void ACTSquadNative::SetupTethers(USquadStance* Params)
{
    TetherHighPriority = Params->TetherHighPriority;
    TetherLowPriority = Params->TetherLowPriority;
    TetherHPActivateRadiusSqr = Params->TetherHPActivateRadius * Params->TetherHPActivateRadius;
    TetherLPActivateRadiusSqr = Params->TetherLPActivateRadius * Params->TetherLPActivateRadius;
    TetherHPDeactivateRadiusSqr = Params->TetherHPDeactivateRadius * Params->TetherHPDeactivateRadius;
    TetherLPDeactivateRadiusSqr = Params->TetherLPDeactivateRadius * Params->TetherLPDeactivateRadius;
    for (INT i = 1; i < SquadMembers.Num(); i++)
        SetupMemberTether(SquadMembers[i].Pawn, Params);
}

void ACTSquadNative::SetupMemberTether(APawn* Member, USquadStance* Params)
{
    if (ACTBot* Bot = Cast<ACTBot>(Member->Controller))
    {
        Bot->SetPreventTether(GetTetherObject(Member, Params->PreventType), Params->PreventRange, Params->PreventTetherOneWayOnly);
        Bot->SetTetherTarget(GetTetherObject(Member, Params->TetherType));
        UBOOL bLeapFrog = Params->bLeapFrog;
        if (bLeapFrog && NextGoto < Objectives.Num())
            bLeapFrog = Objectives[NextGoto].bLeapFrog;
        Bot->bLeapFrog = bLeapFrog;
    }
    UpdateSquadActionInfo(Member);
}

AActor* ACTSquadNative::GetTetherObject(APawn* Member, BYTE Type)
{
    switch (Type)
    {
    case 1:
        return SquadLeader;
    case 2:
        return FormationFocus;
    case 3:
        return Member->GetAnchor();
    default:
        return nullptr;
    }
}

void ACTSquadNative::PurgeStanceOrderLines()
{
    for (INT i = 0; i < VoiceLines.Num(); i++)
    {
        UObject* Subject = VoiceLines[i].Subject;
        if (Subject && Subject->IsA(UClass::StaticClass()) && static_cast<UClass*>(Subject)->SuperField == USquadStance::StaticClass())
        {
            VoiceLines.Remove(i, 1);
            i--;
        }
    }
}

void ACTSquadNative::ReceiveStimulus(UStimulus* Stimulus)
{
    if (Stimulus->Responses)
        return;
    APawn* Closest = GetClosestSquadMemberTo(Stimulus->Location, nullptr, 0, 1, 1e10f);
    BYTE Cue;
    FLOAT TriggerInterval = 2.f;
    switch (Stimulus->StimType)
    {
    // ST_DemolitionExplode
    case 14:
        Cue = 0xaa;
        TriggerInterval = 0.f;
        break;
    // ST_ProxMineExplode
    case 15:
        Cue = 0x7a;
        break;
    // ST_JetpackExplosion
    case 17:
        Cue = 0x34;
        TriggerInterval = 60.f;
        break;
    default:
        return;
    }
    if (Closest)
        AddVoiceLineWithTimeout(Closest, Cue, nullptr, 4.f, TriggerInterval);
    Stimulus->Responses++;
}

// ---------------------------------------------------------------------------------------------- markers

void ACTMarker::RemoveParticipant(INT Index)
{
    ASquadMarker::RemoveParticipant(Index);
    ACTBot* Bot = static_cast<ACTBot*>(Participants[Index].Member->Controller);
    Bot->BestUtility = 0.f;
    Bot->SetMarkerStatePriority(0.f, 0);
    Bot->ForceDecision();
    Bot->ReserveNode(nullptr);
}

UBOOL ACTMarker::FinishMarker()
{
    ACTSquadNative* CTSquad = Cast<ACTSquadNative>(Squad);
    if (!ASquadMarker::FinishMarker())
        return 0;
    if (CTSquad)
        CTSquad->AssignMovementRoles(0);
    return 1;
}

void ACTMarker::MakeObsolete()
{
    static FName NAME_Disabled(TEXT("Disabled"), FNAME_Intrinsic);
    if (bMarkerActive)
        FinishMarker();
    GotoState(NAME_Disabled);
    if (Squad)
        static_cast<ACTSquadNative*>(Squad)->RemoveAssignmentsByOwnerAll(this);
}

// 0x001ffa66
void ACTMarker::execMakeObsolete(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    MakeObsolete();
}

// ---------------------------------------------------------------------------------------------- traps

void AActivateTrap::IncrementRadiusTrapReferences()
{
    if (bSetTrapReferences)
        return;
    bSetTrapReferences = 1;
    for (ANavigationPoint* Nav = Level->NavigationPointList; Nav; Nav = Nav->nextNavigationPoint)
    {
        if ((Location - Nav->Location).SizeSquared() < TriggerRadius * TriggerRadius)
        {
            Nav->TrapCount++;
            Nav->bSquadShouldCrouch = 1;
        }
    }
}

void AActivateTrap::DecrementRadiusTrapReferences()
{
    if (!bSetTrapReferences)
        return;
    bSetTrapReferences = 0;
    for (ANavigationPoint* Nav = Level->NavigationPointList; Nav; Nav = Nav->nextNavigationPoint)
    {
        if ((Location - Nav->Location).SizeSquared() < TriggerRadius * TriggerRadius && --Nav->TrapCount == 0)
            Nav->bSquadShouldCrouch = 0;
    }
}

// 0x001ff5d0
void AActivateTrap::execIncrementRadiusTrapReferences(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    IncrementRadiusTrapReferences();
}

// 0x001ff5fd
void AActivateTrap::execDecrementRadiusTrapReferences(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    DecrementRadiusTrapReferences();
}

INT AActivateTrap::AddMyMarker(AActor* Scout)
{
    const INT Result = Super::AddMyMarker(Scout);
    for (INT i = 0; i < NavPts.Num(); i++)
    {
        if (NavPts[i])
            NavPts[i]->bBlocked = 1;
    }
    return Result;
}

void AActivateTrap::PostNavListBuild()
{
    bSetTrapReferences = 0;
    IncrementRadiusTrapReferences();
}

INT AKnockoverProp::AddMyMarker(AActor* Scout)
{
    const INT Result = Super::AddMyMarker(Scout);
    if (NavPts.Num())
    {
        ACoverPoint* Cover = Cast<ACoverPoint>(NavPts[0]);
        if (Cover)
        {
            Cover->CoverProvider = this;
            Cover->bOverrideHeight = 1;
            Cover->bOverrideCorner = 1;
            Cover->CanCornerLeft = 0;
            Cover->CanCornerRight = 0;
            Cover->CoverHeight = 128.f;
        }
    }
    return Result;
}

// ---------------------------------------------------------------------------------------------- squad orders

// 0x00205471
void ACTSquadNative::execCompleteWaitFor(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    CompleteObjective(NextWaitFor);
}

// 0x00204ef5
void ACTSquadNative::execSetStance(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UClass, Type);
    P_GET_UBOOL_OPTX(DirectOrder, 1);
    P_GET_OBJECT(AActor, StanceObjective);
    P_FINISH;
    ChangeStance(Type, DirectOrder != 0, StanceObjective);
}

void ACTSquadNative::CancelAllMarkers(APawn* Instigator)
{
    LastRecallTime = Level->TimeSeconds;
    UBOOL bCalledOut = 0;
    for (INT i = 0; i < SquadMembers.Num(); i++)
    {
        APawn* Member = SquadMembers[i].Pawn;
        if (!Member || !Member->SquadMarker)
            continue;
        if (!bCalledOut && Instigator)
        {
            AddVoiceLine(Instigator, 0x6d, nullptr, 5.f);
            bCalledOut = 1;
        }
        static_cast<ACTMarker*>(Member->SquadMarker)->CancelMarker(Instigator);
    }
}

// 0x001ff85c
void ACTSquadNative::execCancelAllMarkers(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, Instigator);
    P_FINISH;
    CancelAllMarkers(Instigator);
}

// 0x001ff94f. CancelAllOrders is inlined: the instigator's assignments go.
void ACTSquadNative::execCancelAllOrders(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, Instigator);
    P_FINISH;
    RemoveAssignmentsByOwnerAll(Instigator);
}

void ACTSquadNative::EngageTarget(AActor* Target)
{
    ChangeStance(UStanceEngageTarget::StaticClass(), 1, Target);
}

// 0x001ff901
void ACTSquadNative::execEngageTarget(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, Target);
    P_FINISH;
    EngageTarget(Target);
}

// 0x0020325c. MaxDist is unused.
ANavigationPoint* ACTSquadNative::FindEngageLocation(const FVector& Location, FLOAT MaxDist)
{
    (void)MaxDist;
    ANavigationPoint* Start = SquadLeader->GetAnchor();
    FSortedPathList List;
    for (ANavigationPoint* Nav = Level->NavigationPointList; Nav; Nav = Nav->nextNavigationPoint)
    {
        if (!Nav->bBlocked && Nav->bValidSecurePosition && Level->Reachable(Start, Nav, SquadLeader, 0))
            List.addPath(Nav, static_cast<INT>((Location - Nav->Location).SizeSquared()));
    }
    return List.numPoints > 0 ? List.findStartAnchor(SquadLeader) : nullptr;
}

UBOOL ACTSquadNative::EngageLocation(const FVector& Location)
{
    if (!CountAliveMembers(0))
        return 0;
    if (ANavigationPoint* Point = FindEngageLocation(Location, 1024.f))
    {
        ChangeStance(UStanceSecurePosition::StaticClass(), 1, Point);
        return 1;
    }
    // nowhere to go: the nearest member says so
    if (APawn* Member = GetClosestSquadMemberTo(SquadLeader, 0, 1, 1e10f))
        AddVoiceLineWithTimeout(Member, 0x5e, nullptr, 2.f, 4.f);
    return 0;
}

// 0x001ff8aa
void ACTSquadNative::execEngageLocation(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, Location);
    P_FINISH;
    *static_cast<DWORD*>(Result) = EngageLocation(Location);
}

void ACTSquadNative::Recall(APawn* Instigator)
{
    LastRecallTime = Level->TimeSeconds;
    CancelAllMarkers(Instigator);
    RemoveAssignmentsByOwnerAll(Instigator);
    ChangeStance(UStanceFormUp::StaticClass(), 1, nullptr);
}

// 0x001ff99d
void ACTSquadNative::execRecall(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, Instigator);
    P_FINISH;
    Recall(Instigator);
}

void ACTSquadNative::ResetTethers()
{
    for (INT i = 1; i < SquadMembers.Num(); i++)
    {
        // port: the pc (ctgame 0x10004300) does not test the slot, and would crash when a member was destroyed while still
        // in the squad
        APawn* Member = SquadMembers[i].Pawn;
        ACTBot* Bot = Member ? Cast<ACTBot>(Member->Controller) : nullptr;
        if (!Bot)
            continue;
        UStateObject* State = Bot->GetStateObject(UStateTether::StaticClass(), 1);
        if (State && State->IsActive())
            State->Replan();
        else
            Bot->ForceDecision();
    }
}

void ACTSquadNative::ToggleCautious()
{
    BeCautious = !BeCautious;
    if (SquadLeader)
    {
        APlayerController* Player = Cast<APlayerController>(SquadLeader->Controller);
        if (Player && Player->myHUD)
            HUDAddCriticalMessage(Player->myHUD, BeCautious ? TEXT("Squad Cautious Mode") : TEXT("Squad Normal Mode"), 3.f, RedText());
    }
    // every member but the leader leapfrogs while cautious
    for (INT i = 1; i < SquadMembers.Num(); i++)
    {
        // port: the pc (ctgame 0x10004670) tests neither the slot nor the controller, as in ResetTethers
        APawn* Member = SquadMembers[i].Pawn;
        if (Member && Member->Controller)
            static_cast<ACTBot*>(Member->Controller)->bLeapFrog = BeCautious;
    }
    ResetTethers();
}

// 0x001ff9eb
void ACTSquadNative::execToggleCautious(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    ToggleCautious();
}

// 0x001ffa18
void ACTSquadNative::execSetCommandedEnemy(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, Target);
    P_FINISH;
    SetCommandedEnemy(Target);
}

INT ACTSquadNative::FindAssignmentIndex(const APawn* Member, const UClass* GoalClass, const AActor* Subject, INT Start) const
{
    for (INT i = Start; i < Assignments.Num(); i++)
    {
        const FSquadAssignment& Assignment = Assignments[i];
        if (Assignment.Member == Member && Assignment.Goal->GetClass() == GoalClass && (!Subject || Assignment.Subject == Subject))
            return i;
    }
    return -1;
}

void ACTSquadNative::ReviveOrder(APawn* Incapacitated)
{
    APawn* Medic = GetClosestSquadMemberTo(Incapacitated, 0, 1, 1e10f);
    if (!Medic)
        return;
    // already on it as a full priority order
    INT Index = FindAssignmentIndex(Medic, UGOAL_HealOther::StaticClass(), Incapacitated, 0);
    if (Index >= 0)
    {
        if (Assignments[Index].Goal->Utility == 1.f)
            return;
        RemoveAssignment(Index, 1);
    }
    RemoveAssignment(FindAssignmentIndex(Medic, UGOAL_HealOther::StaticClass(), nullptr, 0), 1);
    // faithful: another member's heal order at index 0 is kept
    Index = FindAssignmentIndex(UGOAL_HealOther::StaticClass(), Incapacitated, 0);
    if (Index > 0)
        RemoveAssignment(Index, 1);
    ANavigationPoint* End = Incapacitated->GetAnchor();
    if (!Level->Reachable(Medic->GetAnchor(), End, Medic, 0))
    {
        Medic->PlayOwnedCue(0x5d, 5.f);
        return;
    }
    Medic->PlayOwnedCue(0x68, 2.f);
    AddSquadGoal(Medic, 1.f, new(UObject::GetTransientPackage()) UGOAL_HealOther(Incapacitated), SquadLeader, 0, 1);
}

// 0x001ff80e
void ACTSquadNative::execReviveOrder(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, Incapacitated);
    P_FINISH;
    ReviveOrder(Incapacitated);
}

FSquadVoiceLine ACTSquadNative::GetMemberKilledLine(INT& Pass, APawn* Member, APawn* Victim, AController* Killer, UClass* DamageType)
{
    FSquadVoiceLine Line;
    Line.Member = Member;
    Line.Cue = 0;
    Line.TriggerInterval = 5.f;
    Line.Sound = nullptr;
    Line.Subject = Member;
    Line.TimeMustPlayBy = Level->TimeSeconds + 6.f;
    if (Member->Controller && Member->Controller->bIsPlayer && Member != SquadLeader)
        return Line;
    for (; Pass < 3 && !Line.Cue; Pass++)
    {
        if (Pass == 0)
        {
            Line.Cue = Victim->AllyDownCue;
        }
        else if (Pass == 1)
        {
            if (DamageType && (!Killer || Victim->GetRelationTowards(Killer->Pawn) == 0))
                Line.Cue = static_cast<UDamageType*>(DamageType->GetDefaultObject())->AllyDownedByEvent;
        }
        else if (Killer)
        {
            // a player that killed themselves gets cue 99; the killer's pawn is not checked for null
            if (Killer->Pawn == Victim && Killer->bIsPlayer)
                Line.Cue = 99;
            else
                Line.Cue = Killer->Pawn->DownedByCue;
        }
    }
    return Line;
}

void ACTSquadNative::MemberKilled(APawn* Victim, AController* Killer, UClass* DamageType)
{
    INT Pass = 0;
    NextUpdateTime = Level->TimeSeconds;
    LastMemberKilledTime = Level->TimeSeconds;
    const INT Count = SquadMembers.Num();
    const INT Start = appRand() % Count;
    for (INT i = 0; i < Count; i++)
    {
        APawn* Member = SquadMembers[(i + Start) % Count].Pawn;
        if (!Member || Member->eventIsDeadOrIncapacitated())
            continue;
        const FSquadVoiceLine Line = GetMemberKilledLine(Pass, Member, Victim, Killer, DamageType);
        if (Line.Cue)
            VoiceLines.AddItem(Line);
    }
    AssignMovementRoles(0);
}

// 0x00204f91
void ACTSquadNative::execMemberKilled(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, Victim);
    P_GET_OBJECT(AController, Killer);
    P_GET_OBJECT(UClass, DamageType);
    P_FINISH;
    MemberKilled(Victim, Killer, DamageType);
}

void ACTSquadNative::UpdateSquadActionInfo(APawn* Member)
{
    INT IconX = 0;
    INT IconY = 0;
    if (Member->IsIncapacitated())
    {
        AssignMemberIcon(Member, 1, 0);
        Member->ActionString = TEXT("Incapacitated");
        return;
    }
    ACTBot* Bot = Cast<ACTBot>(Member->Controller);
    UStateObject* State = Bot ? Bot->CurrentState : nullptr;
    UBOOL bSet = 0;
    if (State)
    {
        UGoalObject* Goal = State->Goals ? State->Goals->Head : nullptr;
        bSet = (Goal && Goal->ModifySquadActionInfo(IconX, IconY, Member->ActionString))
            || State->ModifySquadActionInfo(IconX, IconY, Member->ActionString);
    }
    if (!bSet)
    {
        if (USquadStance* Params = GetHUDStanceParams())
        {
            IconX = Params->HUDIconX;
            IconY = Params->HUDIconY;
            Member->ActionString = Params->StanceName;
        }
    }
    AssignMemberIcon(Member, IconX, IconY);
}

ANavigationPoint* ACTSquadNative::FindIdleSpot(ACTBot* Bot)
{
    const FLOAT Range = GetStanceParams()->IdlePreventRange;
    if (AActor* Objective = GetFutureObjective())
        Level->CalculateCostsToGoal(Objective->GetAnchor());
    ANavigationPoint* Reserved = Bot->ReservedNode;
    if (Reserved && (Reserved->bCombatNode || Reserved->bCoverPoint) && Reserved->referenceCount < 2 && !Bot->OutsidePreventTether(Reserved))
        return Reserved;
    AActor* CoverFocus = Bot->TetherTarget ? Bot->TetherTarget : Bot->Pawn;
    if (ANavigationPoint* Cover = Bot->FindBestIdleCover(CoverFocus->Location, Range, 1, 1))
        return Cover;
    AActor* CombatFocus = Bot->PreventTether ? Bot->PreventTether : Bot->Pawn;
    return Bot->FindSquadIdleCombatPoint(CombatFocus->Location, Range);
}

// 0x00204c4b
UGoalObject* ACTSquadNative::AddMarkerGoal(APawn* Member, FLOAT Priority, UGoalObject* Goal, ACTMarker* Marker, UBOOL bParallel)
{
    ACTBot* Bot = Cast<ACTBot>(Member->Controller);
    if (!Bot)
        return nullptr;
    UStateObject* State = Bot->GetStateObject(UStateMarker::StaticClass(), 1);
    Goal->TopLevel = 1;
    Goal->Utility = Priority;
    State->AddGoal(Goal);
    if (!bParallel)
        Marker->MarkerGoals++;
    AddAssignment(Member, Goal, Marker, UStateMarker::StaticClass(), bParallel);
    Goal->FailuresLeft = 100000;
    return Goal;
}
