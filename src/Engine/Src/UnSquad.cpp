#include <cfloat>

#include "EngineClasses.h"
#include "UnAudio.h"

UBOOL AController::AppearsDead() const
{
    return Pawn->AppearsDead();
}

UBOOL AController::IsAvailable() const
{
    return Pawn->IsAvailable();
}

UBOOL AController::InCombat() const
{
    return Pawn->TargetedByCount || (Enemy && Enemy->IsValidEnemy());
}

USound* APawn::PlayOwnedCue(BYTE Cue, FLOAT MinInterval)
{
    USound* Sound = GetSoundFromCue(Cue, MinInterval, 1);
    const INT Flags = Controller && Controller->InCombat() ? 0x200 : 0;
    if (Sound)
    {
        MostRecentCue = Cue;
        const FString Caller = FString::Printf(TEXT("cue %d of %s"), Cue, GetName());
        GPortSoundCaller = *Caller;
        PlayOwnedSound(Sound, Flags);
        GPortSoundCaller = nullptr;
    }
    return Sound;
}

// 0x000ed988
void APawn::execPlayOwnedCue(FFrame& Stack, RESULT_DECL)
{
    P_GET_BYTE(Cue);
    P_GET_FLOAT_OPTX(MinTriggerInterval, -1.f);
    P_FINISH;
    *static_cast<USound**>(Result) = PlayOwnedCue(Cue, MinTriggerInterval);
}

USquadStance* ASquad::GetStanceParams() const
{
    return static_cast<USquadStance*>(Stance->GetDefaultObject());
}

APawn* ASquad::GetMember(UClass* Class) const
{
    for (INT i = 0; i < SquadMembers.Num(); i++)
    {
        APawn* Pawn = SquadMembers[i].Pawn;
        if (Pawn && (Pawn->IsA(Class) || !Class))
            return Pawn;
    }
    return nullptr;
}

APawn* ASquad::GetMember(BYTE MovementRole) const
{
    for (INT i = 0; i < SquadMembers.Num(); i++)
        if (SquadMembers[i].MovementRole == MovementRole)
            return SquadMembers[i].Pawn;
    return nullptr;
}

namespace
{
    // 0x000f81ec. name invented.
    UBOOL IsMemberAlive(APawn* Pawn)
    {
        return Pawn && !Pawn->IsDead();
    }
}

INT ASquad::CountAliveMembers(UBOOL bIncludeLeader) const
{
    INT Count = 0;
    for (INT i = bIncludeLeader ? 0 : 1; i < SquadMembers.Num(); i++)
        if (IsMemberAlive(SquadMembers[i].Pawn))
            Count++;
    return Count;
}

APawn* ASquad::GetClosestSquadMemberTo(const FVector& Location, APawn* Exclude, UBOOL bIncludeLeader, UBOOL bAvailableOnly, FLOAT MaxDist)
{
    APawn* Best = nullptr;
    FLOAT BestDistSq = MaxDist * MaxDist;
    for (INT i = bIncludeLeader ? 0 : 1; i < SquadMembers.Num(); i++)
    {
        APawn* Pawn = SquadMembers[i].Pawn;
        if (!Pawn || Pawn == Exclude || Pawn->AppearsDead())
            continue;
        if (bAvailableOnly && !Pawn->Controller->IsAvailable())
            continue;
        const FLOAT DistSq = (Pawn->Location - Location).SizeSquared();
        if (DistSq < BestDistSq)
        {
            BestDistSq = DistSq;
            Best = Pawn;
        }
    }
    return Best;
}

UBOOL ASquad::WithinTetherLimits(const FVector& Location, AActor* Anchor, FLOAT Priority)
{
    if (!Anchor)
        return 1;
    const FLOAT DistSq = (Anchor->Location - Location).SizeSquared();
    if (Priority <= TetherHighPriority && (Priority <= TetherLowPriority || TetherHPActivateRadiusSqr <= DistSq))
        return DistSq < TetherLPActivateRadiusSqr;
    return 1;
}

UBOOL ASquad::IsRedundantCue(APawn* Member, BYTE Cue, UObject* Subject)
{
    if (Subject)
    {
        for (INT i = 0; i < VoiceLines.Num(); i++)
        {
            const FSquadVoiceLine& Line = VoiceLines[i];
            if (Line.Member == Member && Line.Cue == Cue && Line.Subject == Subject && Level->TimeSeconds < Line.TimeMustPlayBy)
                return 1;
        }
    }
    if (CurrentSound && Member->GetSoundFromCue(Cue, -1.f, 0) == CurrentSound)
        return 1;
    return 0;
}

USoundBanter* ASquad::FindBanter(APawn* Member, BYTE Cue)
{
    for (INT i = 0; i < PotentialBanter.Num(); i++)
    {
        USoundBanter* Banter = PotentialBanter[i];
        if (!Banter || Banter->Used || Banter->Cue != Cue || !Member->GetClass()->IsChildOf(Banter->PawnClass))
            continue;
        // battle context 1 only plays in battle, 2 only out of it
        if (Banter->BattleContext == 2 && bInBattle)
            continue;
        if (!bInBattle && Banter->BattleContext == 1)
            continue;
        if (appRand() * (1.f / 32767.f) < Banter->Likelihood)
            return Banter;
    }
    return nullptr;
}

UBOOL ASquad::AddBanter(USoundBanter* Banter, UObject* Subject)
{
    for (INT i = 0; i < Banter->Lines.Num(); i++)
    {
        if (Banter->Lines[i].PawnClass)
        {
            APawn* Speaker = GetMember(Banter->Lines[i].PawnClass);
            if (!Speaker || Speaker->eventIsDeadOrIncapacitated())
                return 0;
        }
    }
    Banter->Used = 1;
    for (INT i = 0; i < Banter->Lines.Num(); i++)
    {
        const FBanterLine& Line = Banter->Lines[i];
        AddVoiceLine(Line.PawnClass ? GetMember(Line.PawnClass) : nullptr, Line.Sound, Subject, -1.f);
    }
    return 1;
}

void ASquad::AddCueLine(APawn* Member, BYTE Cue, UObject* Subject, FLOAT TriggerInterval, FLOAT TimeMustPlayBy)
{
    FSquadVoiceLine& Line = VoiceLines[VoiceLines.Add()];
    Line.Member = Member;
    Line.Cue = Cue;
    Line.TriggerInterval = TriggerInterval;
    Line.Sound = nullptr;
    Line.Subject = Subject;
    Line.TimeMustPlayBy = TimeMustPlayBy;
    if (!CurrentSoundID)
        NextVoiceUpdateTime = Level->TimeSeconds;
}

void ASquad::AddVoiceLine(APawn* Member, USound* Sound, UObject* Subject, FLOAT Delay)
{
    FSquadVoiceLine& Line = VoiceLines[VoiceLines.Add()];
    Line.Member = Member;
    Line.Cue = 0;
    // port: the xbox leaves TriggerInterval as whatever was on the stack
    Line.TriggerInterval = 0.f;
    Line.Sound = Sound;
    Line.Subject = Subject;
    Line.TimeMustPlayBy = Delay >= 0.f ? Level->TimeSeconds + Delay : FLT_MAX;
}

UBOOL ASquad::AddVoiceLine(APawn* Member, BYTE Cue, UObject* Subject, FLOAT TriggerInterval)
{
    if (IsRedundantCue(Member, Cue, Subject))
        return 0;
    USoundBanter* Banter = FindBanter(Member, Cue);
    if (!Banter || !AddBanter(Banter, Subject))
        AddCueLine(Member, Cue, Subject, TriggerInterval, FLT_MAX);
    return 1;
}

UBOOL ASquad::AddVoiceLineWithTimeout(APawn* Member, BYTE Cue, UObject* Subject, FLOAT Timeout, FLOAT TriggerInterval)
{
    if (IsRedundantCue(Member, Cue, Subject))
        return 0;
    USoundBanter* Banter = FindBanter(Member, Cue);
    if (!Banter || !AddBanter(Banter, Subject))
        AddCueLine(Member, Cue, Subject, TriggerInterval, Level->TimeSeconds + Timeout);
    return 1;
}

// every squad in the level, 0x0047e8e0.
static TArray<ASquad*> GAllSquads;

void ASquad::PostBeginPlay()
{
    GAllSquads.AddItem(this);
}

void ASquad::Destroy()
{
    GAllSquads.RemoveItem(this);
    Super::Destroy();
}

USquadStance* ASquad::GetHUDStanceParams() const
{
    return static_cast<USquadStance*>(HUDStance->GetDefaultObject());
}

INT ASquad::GetMemberIndex(const APawn* Member) const
{
    for (INT i = 0; i < SquadMembers.Num(); i++)
        if (SquadMembers[i].Pawn == Member)
            return i;
    return -1;
}

void ASquad::AssignMemberIcon(APawn* Member, INT IconX, INT IconY)
{
    const INT Index = GetMemberIndex(Member);
    if (Index > -1)
    {
        SquadMembers[Index].HUDIconX = IconX;
        SquadMembers[Index].HUDIconY = IconY;
    }
}

// the line's time to play has passed, so UpdateVoice drops it unplayed (pc: engine 0x10329900).
void ASquad::RemoveVoiceLinesRegardingSubject(UObject* Subject)
{
    for (INT i = 0; i < VoiceLines.Num(); i++)
        if (VoiceLines[i].Subject == Subject)
            VoiceLines[i].TimeMustPlayBy = 0.f;
}

FVector ASquad::GetFormationOffset(APawn* Member, APawn* Leader)
{
    const INT Role = GetMovementRole(Member);
    if (Role == 0 || Role == 3)
        return FVector(0.f, 0.f, 0.f);

    FLOAT Width = 170.f;
    if (!Leader->CurrentLink)
    {
        ANavigationPoint* LeaderAnchor = Leader->GetAnchor();
        const FLOAT AnchorRadius = LeaderAnchor ? LeaderAnchor->CollisionRadius : 0.f;
        if (!(170.f < AnchorRadius))
            Width = AnchorRadius;
    }
    else
    {
        const FLOAT MemberWidth = Leader->CurrentLink->LocalWidth(Member->Location);
        if (MemberWidth <= Width)
            Width = MemberWidth;
        const FLOAT LeaderWidth = Leader->CurrentLink->LocalWidth(Leader->Location);
        if (LeaderWidth <= Width)
            Width = LeaderWidth;
    }
    ANavigationPoint* MemberAnchor = Member->GetAnchor();
    if (MemberAnchor && MemberAnchor->CollisionRadius <= Width)
        Width = MemberAnchor->CollisionRadius;

    const FLOAT Side = Width - Member->CollisionRadius;
    const FLOAT Room = Member->CollisionRadius * 2.5f;
    if (Role == 4)
        return Room < Side ? FVector(-192.f, Side, 0.f) : FVector(-192.f, 0.f, 0.f);
    if (Role == 5)
        return FVector(Side <= Room ? -384.f : -192.f, 0.f - Side, 0.f);
    return FVector(0.f, 0.f, 0.f);
}

void ASquad::AddToSquad(APawn* Member)
{
    Member->bCannotDie = 1;
    Member->Squad = this;
    const USquadStance* Defaults = GetHUDStanceParams();
    FMemberInfo Info;
    Info.Pawn = Member;
    Info.MovementRole = Member->Controller->bIsPlayer ? 0 : 3;
    Info.CombatRole = 0;
    Info.HUDIconX = Defaults->HUDIconX;
    Info.HUDIconY = Defaults->HUDIconY;
    SquadMembers.AddItem(Info);
    AssignMovementRoles(0);
}

ASquad* ASquad::AssignToSquad(APawn* P)
{
    if (P->Squad)
        return P->Squad;
    ASquad* Best = nullptr;
    FLOAT BestDistSq = 1e20f;
    for (INT i = 0; i < GAllSquads.Num(); i++)
    {
        ASquad* Candidate = GAllSquads[i];
        APawn* Leader = Candidate->SquadLeader;
        if (Leader && P->GetRelationTowards(Leader) == 2)
        {
            const FLOAT DistSq = (Leader->Location - P->Location).SizeSquared();
            if (DistSq < BestDistSq)
            {
                BestDistSq = DistSq;
                Best = Candidate;
            }
        }
    }
    if (Best)
        Best->AddToSquad(P);
    return Best;
}

UBOOL AController::SetEnemy(AActor* NewEnemy)
{
    if (NewEnemy == Enemy)
        return 0;
    WhenEnemyChangedLast = Level->TimeSeconds;
    if (Enemy && bEnemyIsPawn)
        static_cast<APawn*>(Enemy)->TargetedByCount--;
    Enemy = NewEnemy;
    if (NewEnemy && NewEnemy->IsA(APawn::StaticClass()))
    {
        static_cast<APawn*>(NewEnemy)->TargetedByCount++;
        bEnemyIsPawn = 1;
    }
    else
    {
        bEnemyIsPawn = 0;
    }
    return 1;
}

void AController::SetFocalPoint(const FVector& Point)
{
    FocalPoint = Point;
    Focus = nullptr;
    bRotateToDesired = 0;
    if (Pawn)
        Pawn->DesiredRotation = GetFocusRotation();
}

void AController::SetFocalRotation(const FRotator& NewRotation)
{
    DesiredRotation = NewRotation;
    bRotateToDesired = 1;
    if (Pawn)
        Pawn->DesiredRotation = GetFocusRotation();
}

void AController::EnableTurning(UBOOL bAim, UBOOL bTurn, UBOOL bExact)
{
    if (Pawn->Base && Pawn->Base->IsA(ATurret::StaticClass()))
        bAim = 0;
    Pawn->bEnableAim = bAim ? 1 : 0;
    Pawn->bEnableTurn = bTurn ? 1 : 0;
    Pawn->bRotateToDesired = bExact ? 1 : 0;
}

APawn* ASquad::GetClosestMemberWithCue(const FVector& Location, BYTE Cue, APawn* Exclude, UBOOL bIncludeLeader, UBOOL bAvailableOnly, FLOAT MaxDist)
{
    APawn* Best = nullptr;
    FLOAT BestDistSq = MaxDist * MaxDist;
    // the leader is member 0
    for (INT i = bIncludeLeader ? 0 : 1; i < SquadMembers.Num(); i++)
    {
        APawn* Member = SquadMembers[i].Pawn;
        if (!Member || Member == Exclude || Member->AppearsDead())
            continue;
        if (bAvailableOnly && !Member->Controller->IsAvailable())
            continue;
        if (!Member->HasCue(Cue))
            continue;
        const FLOAT DistSq = (Member->Location - Location).SizeSquared();
        if (DistSq < BestDistSq)
        {
            BestDistSq = DistSq;
            Best = Member;
        }
    }
    return Best;
}

void ASquadMarker::SwapParticipants(INT A, INT B)
{
    APawn* Member = Participants[A].Member;
    Participants[A].Member = Participants[B].Member;
    Participants[B].Member = Member;
}

FLOAT ASquadMarker::CalculateSetupDistance() const
{
    FLOAT Total = 0.f;
    for (INT i = 0; i < TotalParticipants; i++)
        Total += (Anchor->NavPts[i]->Location - Participants[i].Member->Location).Size();
    return Total;
}

void ASquadMarker::MinimizeSetupDistance()
{
    if (TotalParticipants <= 1)
        return;
    const FLOAT Original = CalculateSetupDistance();
    SwapParticipants(0, 1);
    FLOAT Best = CalculateSetupDistance();
    if (Original <= Best)
    {
        SwapParticipants(0, 1);
        Best = Original;
    }
    if (TotalParticipants > 2)
    {
        SwapParticipants(1, 2);
        if (Best < CalculateSetupDistance())
            SwapParticipants(1, 2);
        SwapParticipants(0, 2);
        if (Best < CalculateSetupDistance())
            SwapParticipants(0, 2);
    }
}

void ASquadMarker::EnableAlternates(UBOOL bEnable)
{
    for (INT i = 0; i < 3; i++)
        if (AlternateMarkers[i])
            AlternateMarkers[i]->bDisabledByAlternate = !bEnable;
}

FLOAT ASquadMarker::ParticipantScore(APawn* Member) const
{
    FLOAT Score = (Member->Location - Location).SizeSquared();
    // hurt members are worse picks, the preferred class a better one
    if (Member->HealthLevel == 1)
        Score *= 1.4f;
    else if (Member->HealthLevel == 2)
        Score *= 1.2f;
    if (PreferredPawnClass && Member->GetClass() == PreferredPawnClass)
        Score *= 0.7f;
    return Score;
}

UBOOL ASquadMarker::SortParticipants(INT Count, INT Sorted)
{
    for (INT i = 0; i < Sorted; i++)
    {
        INT Best = i;
        FLOAT BestScore = ParticipantScore(Participants[i].Member);
        for (INT j = i + 1; j < Count; j++)
        {
            const FLOAT Score = ParticipantScore(Participants[j].Member);
            if (Score < BestScore)
            {
                Best = j;
                BestScore = Score;
            }
        }
        if (Best != i)
            SwapParticipants(i, Best);
    }
    return 1;
}

void ASquadMarker::CompleteMarker()
{
    static FName NAME_Completed(TEXT("Completed"), FNAME_Intrinsic);
    FinishMarker();
    GotoState(NAME_Completed);
}

void ASquadMarker::FillParticipants(INT& Available, INT& Busy, INT& Dead, UBOOL bCheckInitiate, UBOOL bAllowCancel)
{
    Available = 0;
    Busy = 0;
    Dead = 0;
    for (INT i = 0; i < Squad->SquadMembers.Num(); i++)
    {
        APawn* Member = Squad->SquadMembers[i].Pawn;
        if (!Member->bCanPerformSquadMarkers || !Member->Controller || Member->Controller->bIsPlayer)
            continue;
        if (!IsRelevantFor(Member) || (bCheckInitiate && !CanInitiateFor(Member)))
            continue;
        if (Member->AppearsDead())
            Dead++;
        else if (!Member->SquadMarker)
            Participants[Available++].Member = Member;
        else
            // the xbox also lists members of cancelable markers when bAllowCancel, in a local array it never reads
            Busy++;
    }
}

BYTE ASquadMarker::GetMarkerUsability(APawn* Instigator, UBOOL bCheckInitiate)
{
    if (bMarkerActive)
        return 4;
    Squad = Instigator->Squad;
    if (!bValidSetup)
        return 0;
    if (!Squad || !Anchor || Anchor->bDeleteMe || Instigator != Squad->SquadLeader)
        return 1;
    INT Others = 0;
    for (INT i = 0; i < Squad->SquadMembers.Num(); i++)
        if (Squad->SquadMembers[i].Pawn && Squad->SquadMembers[i].Pawn != Squad->SquadLeader)
            Others++;
    if (!Others)
        return 1;

    for (INT i = 0; i < 3; i++)
        Participants[i].Member = nullptr;
    TotalParticipants = 0;
    INT Available = 0;
    INT Busy = 0;
    INT Dead = 0;
    FillParticipants(Available, Busy, Dead, bCheckInitiate, Level->eventGetLocalPlayerController()->bAutoPullManeuvers);
    TotalParticipants = Available < MaxMembers ? Available : MaxMembers;

    INT Result = 4;
    if (Available < MembersRequired)
    {
        if (Busy + Available < MembersRequired)
        {
            if (Dead == 0)
                return 1;
            Result = 2;
        }
        else
        {
            Result = 3;
        }
    }
    for (INT i = 0; i < TotalParticipants; i++)
        Participants[i].IconActor->CurrentColor = EnabledColor;
    for (INT i = Available; i < MaxMembers; i++)
    {
        if (Busy)
        {
            Participants[i].IconActor->CurrentColor = OccupiedColor;
            Busy--;
        }
        else if (Dead)
        {
            Participants[i].IconActor->CurrentColor = OmitColor;
            Dead--;
        }
    }
    if (Result != 4)
        return Result;
    if (bCheckInitiate && !SortParticipants(Available, TotalParticipants))
        return 1;
    return 4;
}

UBOOL ASquadMarker::Initiate(APawn* Instigator)
{
    static FName NAME_Setup(TEXT("Setup"), FNAME_Intrinsic);
    const BYTE Usability = GetMarkerUsability(Instigator, 1);
    if (Usability == 1)
    {
        if (!IrrelevantCue || !Squad)
            return 0;
        APawn* Speaker = Squad->GetClosestMemberWithCue(Squad->SquadLeader->Location, 0xaf, nullptr, 0, 0, 1e10f);
        if (!Speaker)
            return 0;
        Squad->AddVoiceLineWithTimeout(Speaker, 0xaf, this, 1.f, 30.f);
    }
    if (Usability != 4)
        return 0;

    // members leave the markers they are on
    for (INT i = 0; i < TotalParticipants; i++)
        if (Participants[i].Member->SquadMarker)
            Participants[i].Member->SquadMarker->CancelMarker(Instigator);
    eventTriggerEvent(Event, this, Instigator);
    bFailed = 0;
    bMarkerActive = 1;
    MarkerGoals = 0;
    MarkerStage = 0;
    if (Anchor->IsA(AActivateItem::StaticClass()))
        static_cast<AActivateItem*>(Anchor)->bUsed = 1;
    MinimizeSetupDistance();
    for (INT i = 0; i < TotalParticipants; i++)
    {
        APawn* Member = Participants[i].Member;
        Member->bBlockActors = 0;
        Member->SquadMarker = this;
        Member->ActionString = ActionString;
    }
    EnableAlternates(0);
    Squad->InitiateMarker(this, Instigator);
    GotoState(NAME_Setup);
    return 1;
}

UBOOL APawn::HasCue(BYTE Cue) const
{
    if (!AudioTable)
        return 0;
    const UPawnAudioTable* Defaults = static_cast<UPawnAudioTable*>(AudioTable->GetDefaultObject());
    return Cue < Defaults->Table.Num() && Defaults->Table[Cue] != nullptr;
}

void ASquad::RemoveFromSquad(APawn* Member)
{
    Member->Squad = nullptr;
    for (INT i = 0; i < SquadMembers.Num(); i++)
        if (SquadMembers[i].Pawn == Member)
        {
            SquadMembers.Remove(i);
            RemoveAssignmentsByMember(Member);
            return;
        }
    AssignMovementRoles(0);
}

// 0x0002bfda
void ASquad::execAddToSquad(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, Member);
    P_FINISH;
    AddToSquad(Member);
}

// 0x000f83cb
void ASquad::execRemoveFromSquad(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, Member);
    P_FINISH;
    RemoveFromSquad(Member);
}
