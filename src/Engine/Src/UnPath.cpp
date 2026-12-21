#include <cmath>
#include <cstdlib>
#include <map>
#include <string>

#include "UnPath.h"
#include "UnEngineGlobals.h"
#include "UnRender.h"

void FSortedPathList::addPath(ANavigationPoint* Node, INT NewDist)
{
    // long lists start the scan from the half or quarter point
    INT Pos = 0;
    if (numPoints > 8)
    {
        INT Probe = numPoints / 2;
        if (Dist[Probe] < NewDist)
        {
            Pos = Probe;
            if (numPoints >= 17)
            {
                Probe += numPoints / 4;
                if (Dist[Probe] < NewDist)
                    Pos = Probe;
            }
        }
        else if (numPoints >= 17)
        {
            Probe = numPoints / 4;
            if (Dist[Probe] < NewDist)
                Pos = Probe;
        }
    }
    while (Pos < numPoints && Dist[Pos] < NewDist)
        Pos++;
    if (Pos >= 32)
        return;
    if (numPoints < 32)
        numPoints++;
    for (INT i = numPoints - 1; i > Pos; i--)
    {
        Path[i] = Path[i - 1];
        // pc (engine 0x104e42e0): a distance that moves down passes through a float, which keeps 24 bits of it
        Dist[i] = appRound(static_cast<FLOAT>(Dist[i - 1]));
    }
    Path[Pos] = Node;
    Dist[Pos] = NewDist;
}

ANavigationPoint* FSortedPathList::findStartAnchor(APawn* Searcher)
{
    FCheckResult Hit(1.f);
    for (INT i = 0; i < numPoints; i++)
    {
        ANavigationPoint* Node = Path[i];
        Searcher->XLevel->SingleLineCheck(Hit, Searcher, Node->Location, Searcher->Location, 0x30286, FVector(0.f, 0.f, 0.f));
        if (!Hit.Actor)
            return Node;
        const FVector Top(Node->Location.X, Node->Location.Y, Node->Location.Z + Node->CollisionHeight);
        const FVector Eye(Searcher->Location.X, Searcher->Location.Y, Searcher->Location.Z + Searcher->CollisionHeight);
        Searcher->XLevel->SingleLineCheck(Hit, Searcher, Top, Eye, 0x30286, FVector(0.f, 0.f, 0.f));
        if (!Hit.Actor)
            return Node;
    }
    return nullptr;
}

ANavigationPoint* FSortedPathList::findBestEnd(APawn* Searcher, const FVector& Dest)
{
    FCheckResult Hit(1.f);
    for (INT i = 0; i < numPoints; i++)
    {
        ANavigationPoint* Node = Path[i];
        Searcher->XLevel->SingleLineCheck(Hit, Searcher, Dest, Node->Location, 0x286, FVector(0.f, 0.f, 0.f));
        if (!Hit.Actor)
        {
            const FVector Top(Node->Location.X, Node->Location.Y, Node->Location.Z + Node->CollisionHeight);
            Searcher->XLevel->SingleLineCheck(Hit, Searcher, Dest, Top, 0x286, FVector(0.f, 0.f, 0.f));
            if (!Hit.Actor)
                return Node;
        }
    }
    return nullptr;
}

UBOOL ALevelInfo::Reachable(ANavigationPoint* Start, ANavigationPoint* End, BYTE Type) const
{
    const UBitArray2D* Matrix = RegionConnection[Type];
    return !Matrix || Matrix->Get(Start->CCRegions[Type], End->CCRegions[Type]);
}

UBOOL ALevelInfo::Reachable(ANavigationPoint* Start, ANavigationPoint* End, APawn* P, UBOOL bIgnoreBlocked) const
{
    if (!Start || !End || !P)
        return 0;
    if (!bIgnoreBlocked && End->bBlocked)
        return 0;
    if (!Reachable(Start, End, 0) || !Reachable(Start, End, 6))
        return 0;
    if (bUseBottleneckRegions && !(P->CollisionRadius < 80.f) && !Reachable(Start, End, 5))
        return 0;
    if (!P->bCanJump && !Reachable(Start, End, 1))
        return 0;
    if (!P->bCanPerch && !Reachable(Start, End, 3))
        return 0;
    if (!P->bCanFly && !Reachable(Start, End, 4))
        return 0;
    return 1;
}

ANavigationPoint* ALevelInfo::GetReachableNeighbor(ANavigationPoint* Start, ANavigationPoint* End, APawn* P) const
{
    if (Reachable(Start, End, P, 0))
        return End;
    for (INT i = 0; i < End->PathList.Num(); i++)
        if (Reachable(Start, End->PathList[i]->End, P, 0))
            return End->PathList[i]->End;
    return nullptr;
}

ANavigationPoint* ALevelInfo::FindBestEndAnchor(APawn* P, const FVector& Dest, ANavigationPoint* StartAnchor)
{
    FSortedPathList List;
    for (ANavigationPoint* Node = Level->NavigationPointList; Node; Node = Node->nextNavigationPoint)
    {
        if (Node->bBlocked)
            continue;
        const FLOAT DistSq = (Node->Location - Dest).SizeSquared();
        // 1200 units
        if (DistSq < 1440000.f && (!StartAnchor || Reachable(StartAnchor, Node, P, 0)))
        {
            if (DistSq < Node->CollisionRadius * Node->CollisionRadius)
                return Node;
            List.addPath(Node, static_cast<INT>(DistSq));
        }
    }
    return List.numPoints > 0 ? List.findBestEnd(P, Dest) : nullptr;
}

INT FPathHeap::Session = 0;

// 0x000f623c. the links are stored from the end back, and the result is the end's cost. the xbox also keeps peak
// sizes in globals for nothing to read.
static FLOAT SearchPath(APawn* P, ANavigationPoint* Start, ANavigationPoint* End, TArray<UReachSpec*>& Path, UBOOL bIgnoreBlocked)
{
    static FPathHeap Heap;
    // the caller's path starts empty; Start empties the heap
    Path.Empty(0x32);
    if (Start == End)
        return 0.f;
    Heap.Start(End);
    Heap.Add(Start, nullptr);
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
                Heap.Add(Spec->End, Spec);
        }
        GPathBuilder.Stats.NoteOpenSize(Heap.Nodes.Num());
    }
    return -1.f;
}

// 0x000f651f, a wrapper for 0x000f64c0.
FLOAT APawn::FindPath(ANavigationPoint* Start, ANavigationPoint* End, TArray<UReachSpec*>& Path, UBOOL bIgnoreBlocked)
{
    if (SearchPath(this, Start, End, Path, bIgnoreBlocked) < 0.f)
        return -1.f;
    FLOAT Length = 0.f;
    for (INT i = 0; i < Path.Num(); i++)
        Length += static_cast<FLOAT>(Path[i]->Distance);
    return Length;
}

FLOAT UReachSpec::LocalWidth(const FVector& Point) const
{
    FLOAT Fraction;
    ClosestPointOnLinkLine(Point, Fraction);
    if (!(0.f < Fraction))
        return Start->CollisionRadius;
    if (!(Fraction < 1.f))
        return End->CollisionRadius;
    return Fraction * End->CollisionRadius + (1.f - Fraction) * Start->CollisionRadius;
}

FVector UReachSpec::ClosestPointOnLinkLine(const FVector& Point, FLOAT& Fraction) const
{
    const FVector Line = End->Location - Start->Location;
    const FLOAT Scale = 1.f / (Line.Z * Line.Z + Line.X * Line.X + Line.Y * Line.Y);
    Fraction = (Point.Z - Start->Location.Z) * Scale * Line.Z + (Point.Y - Start->Location.Y) * Scale * Line.Y +
        Scale * (Point.X - Start->Location.X) * Line.X;
    return FVector(Start->Location.X + Fraction * Line.X, Start->Location.Y + Fraction * Line.Y, Start->Location.Z + Line.Z * Fraction);
}

UBOOL UReachSpec::IsInsideFatLink(const FVector& Point) const
{
    FLOAT MaxHeight = Start->CollisionHeight;
    if (MaxHeight < End->CollisionHeight)
        MaxHeight = End->CollisionHeight;
    FLOAT Fraction;
    const FVector Closest = ClosestPointOnLinkLine(Point, Fraction);
    if (MaxHeight < std::fabs(Closest.Z - Point.Z))
        return 0;
    if (0.f < Fraction && Fraction < 1.f)
    {
        const FLOAT Width = (1.f - Fraction) * Start->CollisionRadius + End->CollisionRadius * Fraction;
        const FLOAT DX = Closest.X - Point.X;
        const FLOAT DY = Closest.Y - Point.Y;
        return DY * DY + DX * DX < Width * Width;
    }
    const ANavigationPoint* Node = 0.f < Fraction ? End : Start;
    const FLOAT DX = Node->Location.X - Point.X;
    const FLOAT DY = Node->Location.Y - Point.Y;
    return DY * DY + DX * DX < Node->CollisionRadius * Node->CollisionRadius;
}

void ANavigationPoint::ReleaseAnchor(APawn* P)
{
    ExtraCost -= 500;
    if (--referenceCount == 0 || P == MostRecentOccupant)
        MostRecentOccupant = nullptr;
}

void APlayerController::SetAnchor(ANavigationPoint* NewAnchor)
{
    // an anchor over twice the pawn's radius away reserves nothing
    if (NewAnchor)
    {
        const FLOAT Limit = Pawn->CollisionRadius * 2.f;
        const FLOAT DX = NewAnchor->Location.X - Pawn->Location.X;
        const FLOAT DY = NewAnchor->Location.Y - Pawn->Location.Y;
        if (Limit * Limit < DY * DY + DX * DX)
            NewAnchor = nullptr;
    }
    if (NewAnchor == OccupiedNode)
        return;
    if (NewAnchor)
        NewAnchor->ReserveAnchor(Pawn);
    if (OccupiedNode)
        OccupiedNode->ReleaseAnchor(Pawn);
    OccupiedNode = NewAnchor;
}

void APawn::SetAnchor(ANavigationPoint* NewAnchor)
{
    if (NewAnchor)
        LastValidAnchorTime = Level->TimeSeconds;
    if (Controller)
        Controller->SetAnchor(NewAnchor);
    if (NewAnchor != Anchor)
    {
        LastAnchor = Anchor;
        Anchor = NewAnchor;
    }
}

// dev aid: AIWHA_ANCHOR_TRACE=<pawn class>[,...] logs each anchor GetAnchor gives such a pawn (or a subclass's) that
// differs from the last it gave it: the branch that chose it, the node's flat distance and height against its cylinder,
// and the nearest node that could have been the anchor
static void PortTraceAnchor(APawn* P, INT Branch, ANavigationPoint* Node)
{
    static const char* Names = getenv("AIWHA_ANCHOR_TRACE");
    if (!Names)
        return;
    // the branch of GetAnchor that chose it
    static const char* Branches[] = { "inside the anchor's cylinder", "on a link out of the anchor, inside its end", "on a link out of the anchor",
                                      "on the link it is walking, its start", "the first node in the list whose cylinder it is inside", "findStartAnchor's pick" };
    const char* Why = Branches[Branch];
    const std::string List = std::string(",") + Names + ",";
    bool bMatch = false;
    for (UClass* Class = P->GetClass(); Class && !bMatch; Class = Class->GetSuperClass())
        bMatch = List.find("," + std::string(Class->GetName()) + ",") != std::string::npos;
    static std::map<APawn*, ANavigationPoint*> Last;
    if (!bMatch || (Last.count(P) && Last[P] == Node))
        return;
    Last[P] = Node;
    ANavigationPoint* Nearest = nullptr;
    FLOAT NearestSq = 0.f;
    for (ANavigationPoint* N = P->Level->NavigationPointList; N; N = N->nextNavigationPoint)
        if (!N->bBlocked && N->CanBeValidAnchorFor(P) && (!Nearest || (N->Location - P->Location).SizeSquared() < NearestSq))
            Nearest = N, NearestSq = (N->Location - P->Location).SizeSquared();
    const auto Describe = [P](ANavigationPoint* N) {
        if (!N)
            return std::string("none");
        char Text[256];
        snprintf(Text, sizeof(Text), "%s (%s) flat %.0f of radius %.0f, height %.0f of %.0f, links %d", N->GetName(),
                 N->GetClass()->GetName(), FVector(N->Location.X - P->Location.X, N->Location.Y - P->Location.Y, 0.f).Size(),
                 N->CollisionRadius, std::fabs(N->Location.Z - P->Location.Z), N->CollisionHeight, N->PathList.Num());
        return std::string(Text);
    };
    GLog->Logf(TEXT("ANC: %.2f %s (%s) at %.0f,%.0f,%.0f physics %d: %s -> %s; nearest %s"), P->Level->TimeSeconds, P->GetName(),
               P->GetClass()->GetName(), P->Location.X, P->Location.Y, P->Location.Z, (INT)P->Physics, Why,
               Describe(Node).c_str(), Describe(Nearest).c_str());
}

ANavigationPoint* APawn::GetAnchor()
{
    if (Level->TimeSeconds - LastValidAnchorTime < 0.25f)
        return Anchor;

    GPathBuilder.Stats.GetAnchorCalls++;
    if (Anchor)
    {
        const FLOAT DX = Location.X - Anchor->Location.X;
        const FLOAT DY = Location.Y - Anchor->Location.Y;
        if (DY * DY + DX * DX < Anchor->CollisionRadius * Anchor->CollisionRadius &&
            std::fabs(Anchor->Location.Z - Location.Z) < Anchor->CollisionHeight)
        {
            GPathBuilder.Stats.InCurrentAnchor++;
            SetAnchor(Anchor);
            PortTraceAnchor(this, 0, Anchor);
            return Anchor;
        }
        // still on a link out of the anchor, where the link's end may have taken over
        UReachSpec* Link = Anchor->GetLinkTowards(Location, this, 0.f);
        if (Link && Link->IsInsideFatLink(Location))
        {
            GPathBuilder.Stats.InLinkFromAnchor++;
            ANavigationPoint* LinkEnd = Link->End;
            const FLOAT EX = Location.X - LinkEnd->Location.X;
            const FLOAT EY = Location.Y - LinkEnd->Location.Y;
            if (EY * EY + EX * EX < LinkEnd->CollisionRadius * LinkEnd->CollisionRadius && LinkEnd->CanBeValidAnchorFor(this))
                SetAnchor(LinkEnd);
            else
                SetAnchor(Anchor);
            PortTraceAnchor(this, Anchor == LinkEnd ? 1 : 2, Anchor);
            return Anchor;
        }
    }

    if (CurrentLink && CurrentLink->IsInsideFatLink(Location))
    {
        GPathBuilder.Stats.InCurrentLink++;
        ANavigationPoint* LinkStart = CurrentLink->Start;
        SetAnchor(LinkStart);
        PortTraceAnchor(this, 3, LinkStart);
        return CurrentLink->Start;
    }

    GPathBuilder.Stats.AnchorSearches++;
    FSortedPathList List;
    for (ANavigationPoint* Node = Level->NavigationPointList; Node; Node = Node->nextNavigationPoint)
    {
        if (Node->bBlocked || !Node->CanBeValidAnchorFor(this))
            continue;
        const FLOAT DistSq = (Node->Location - Location).SizeSquared();
        // 1200 units
        if (!(DistSq < 1440000.f))
            continue;
        const FLOAT DX = Node->Location.X - Location.X;
        const FLOAT DY = Node->Location.Y - Location.Y;
        if (DY * DY + DX * DX < Node->CollisionRadius * Node->CollisionRadius &&
            std::fabs(Node->Location.Z - Location.Z) < Node->CollisionHeight)
        {
            GPathBuilder.Stats.AnchorSearchHits++;
            SetAnchor(Node);
            PortTraceAnchor(this, 4, Node);
            return Node;
        }
        List.addPath(Node, static_cast<INT>(DistSq));
    }
    ANavigationPoint* Best = List.numPoints > 0 ? List.findStartAnchor(this) : nullptr;
    SetAnchor(Best);
    PortTraceAnchor(this, 5, Best);
    if (!Best)
    {
        GPathBuilder.Stats.AnchorFailures++;
        FindAnchorFailedTime = Level->TimeSeconds;
    }
    return Anchor;
}

FLOAT APawn::GetMaxSpeed() const
{
    // PHYS_Flying, PHYS_Swimming
    if (Physics == 4)
        return AirSpeed;
    if (Physics == 3)
        return WaterSpeed;
    return GroundSpeed;
}

void APawn::setMoveTimer(FLOAT MoveSize)
{
    if (!Controller)
        return;
    FLOAT Scale = 2.f;
    if (bIsWalking || bIsCrouched)
    {
        const FLOAT Slow = 1.f / WalkSpeedRatio;
        if (2.f < Slow)
            Scale = Slow;
    }
    Controller->MoveTimer = Scale * MoveSize / (GetMaxSpeed() * 0.6f) + 0.5f;
    if (Controller->bPreparingMove && Controller->PendingMover)
        Controller->MoveTimer += 2.f;
}

UBOOL APawn::ReachedDestination(const FVector& Dir, AActor* GoalActor)
{
    const FLOAT DefaultHeight = static_cast<AActor*>(GetClass()->GetDefaultObject())->CollisionHeight;
    FLOAT Radius = CollisionRadius;
    FLOAT UpLimit;
    FLOAT DownLimit;
    // PHYS_Flying
    if (Physics == 4)
    {
        if (Radius < CollisionHeight)
            Radius = CollisionHeight;
        UpLimit = Radius;
        DownLimit = Radius;
    }
    else
    {
        UpLimit = DefaultHeight * 2.f - CollisionHeight;
        DownLimit = CollisionHeight;
    }

    if (GoalActor)
    {
        if (GoalActor->IsA(ANavigationPoint::StaticClass()))
        {
            // a teleporter is reached by touching it
            if (GoalActor->bCollideActors && GoalActor->IsA(ATeleporter::StaticClass()))
            {
                for (INT i = 0; i < GoalActor->Touching.Num(); i++)
                    if (GoalActor->Touching[i] == this)
                        return 1;
                return 0;
            }
            const FLOAT Up = GoalActor->CollisionHeight + 2.f - CollisionHeight + 35.f;
            if (UpLimit < Up)
                UpLimit = Up;
            const FLOAT Down = CollisionHeight + 2.f + 35.f - GoalActor->CollisionHeight;
            if (DownLimit < Down)
                DownLimit = Down;
        }
        else if (GoalActor->IsA(APawn::StaticClass()))
        {
            if (UpLimit < GoalActor->CollisionHeight)
                UpLimit = GoalActor->CollisionHeight;
            // PHYS_Falling
            if (GoalActor->Physics == 2)
                UpLimit += 192.f;
            if (DownLimit < GoalActor->CollisionHeight)
                DownLimit = GoalActor->CollisionHeight;
            Radius = CollisionRadius * 2.5f + GoalActor->CollisionRadius;
        }
        else
        {
            UpLimit += GoalActor->CollisionHeight;
            DownLimit += GoalActor->CollisionHeight;
            if (GoalActor->bBlockActors)
                Radius = GoalActor->CollisionRadius + CollisionRadius;
        }
        Radius += DestinationOffset;
    }

    if (Radius * Radius < Dir.Y * Dir.Y + Dir.X * Dir.X)
        return 0;
    const FLOAT AbsZ = std::fabs(Dir.Z);
    if (Dir.Z <= 0.f ? !(DownLimit < AbsZ) : !(UpLimit < Dir.Z))
        return 1;

    // out of range by height: within twice the range, a slope under the pawn can explain it
    if (Dir.Z <= 0.f ? !(AbsZ <= DownLimit * 2.f) : !(Dir.Z <= UpLimit * 2.f))
        return 0;
    FCheckResult Hit(1.f);
    XLevel->SingleLineCheck(Hit, this, Location - FVector(0.f, 0.f, 6.f), Location, 0x86,
        FVector(CollisionRadius, CollisionRadius, CollisionHeight));
    if (!(Hit.Normal.Z < 0.95f) || !(0.7 <= static_cast<double>(Hit.Normal.Z)))
        return 0;
    const FLOAT Slope = std::sqrt(1.f / (Hit.Normal.Z * Hit.Normal.Z) - 1.f);
    if (Dir.Z < 0.f && Dir.Z * -1.f < CollisionRadius * Slope + DefaultHeight)
        return 1;
    const FLOAT GoalRadius = GoalActor ? GoalActor->CollisionRadius
                                       : static_cast<AActor*>(ANavigationPoint::StaticClass()->GetDefaultObject())->CollisionRadius;
    if (CollisionRadius < GoalRadius && Dir.Z < (GoalRadius + 15.f - CollisionRadius) * Slope + DefaultHeight)
        return 1;
    return 0;
}

INT ASquad::GetMovementRole(const APawn* Member) const
{
    for (INT i = 0; i < SquadMembers.Num(); i++)
        if (SquadMembers[i].Pawn == Member)
            return SquadMembers[i].MovementRole;
    return 0;
}

// the time and squared miss distance of a pawn at Offset moving at RelVel from the origin.
static FLOAT ClosestApproach(const FVector& Offset, const FVector& RelVel, FLOAT& MissSq)
{
    const FLOAT SpeedSq = RelVel.X * RelVel.X + RelVel.Z * RelVel.Z + RelVel.Y * RelVel.Y;
    const FLOAT Time = SpeedSq != 0.f ? 0.f - (RelVel.X * Offset.X + RelVel.Z * Offset.Z + RelVel.Y * Offset.Y) / SpeedSq : 1e10f;
    const FVector Miss = Offset + RelVel * Time;
    MissSq = Miss.X * Miss.X + Miss.Z * Miss.Z + Miss.Y * Miss.Y;
    return Time;
}

UBOOL ASquad::AdjustVelocityForSquad(APawn* P, FVector& Dir, const FLOAT& Speed)
{
    if (!(P->NextAvoidanceTime <= Level->TimeSeconds))
    {
        Dir = P->AvoidanceDir;
        return 0;
    }
    P->NextAvoidanceTime = Level->TimeSeconds + 0.25f;

    const INT Role = GetMovementRole(P);
    const FLOAT RadiusSq = (P->CollisionRadius * 2.2f) * (P->CollisionRadius * 2.2f);
    const FVector Move = Dir * Speed;
    APawn* Nearest = nullptr;
    FLOAT NearestTime = 2.f;
    for (INT i = 0; i < SquadMembers.Num(); i++)
    {
        APawn* Other = SquadMembers[i].Pawn;
        if (!Other || Other == P || Other == P->Controller->MoveTarget)
            continue;
        if (SquadMembers[i].MovementRole > Role && Other->Velocity.SizeSquared() > 1.f)
            continue;
        const FVector ToOther = Other->Location - P->Location;
        if (!(0.f <= (Dir | ToOther)))
            continue;
        // members past the final destination are ignored
        AAIController* AI = P->Controller->IsA(AAIController::StaticClass()) ? static_cast<AAIController*>(P->Controller) : nullptr;
        if (AI && !(ToOther.SizeSquared() <= (P->Location - AI->FinalDestination).SizeSquared()))
            continue;
        FLOAT MissSq;
        const FLOAT Time = ClosestApproach(P->Location - Other->Location, Move - Other->Velocity, MissSq);
        if (0.f < Time && Time < NearestTime && MissSq < RadiusSq)
        {
            NearestTime = Time;
            Nearest = Other;
        }
    }

    // sidestep to either edge of the current link's end
    if (Nearest && P->CurrentLink)
    {
        UReachSpec* Link = P->CurrentLink;
        const FLOAT Scale = 1.f / static_cast<FLOAT>(Link->Distance);
        const FVector LinkDir = (Link->End->Location - Link->Start->Location) * Scale;
        const FLOAT SideX = (LinkDir.Y * 1.f - LinkDir.Z * 0.f) * Link->End->CollisionRadius;
        const FLOAT SideY = (LinkDir.Z * 0.f - LinkDir.X * 1.f) * Link->End->CollisionRadius;
        for (INT Side = 1; Side >= -1; Side -= 2)
        {
            FVector Try(Link->End->Location.X + SideX * Side - P->Location.X, Link->End->Location.Y + SideY * Side - P->Location.Y, 0.f);
            const FLOAT Inverse = 1.f / std::sqrt(Try.X * Try.X + Try.Y * Try.Y);
            Try = FVector(Try.X * Inverse, Try.Y * Inverse, Inverse * 0.f);
            if (0.f < (Dir | Try))
            {
                FLOAT MissSq;
                const FLOAT Time = ClosestApproach(P->Location - Nearest->Location, Try * Speed - Nearest->Velocity, MissSq);
                if (0.f > Time || MissSq > RadiusSq)
                {
                    P->AvoidanceDir = Try;
                    Dir = Try;
                    return 1;
                }
            }
        }
    }
    P->AvoidanceDir = Dir;
    return 0;
}

UBOOL APawn::moveToward(const FVector& Dest, AActor* GoalActor)
{
    if (!Controller)
        return 0;
    // ends the idle state 9
    if (CurrentIdleState == 9)
        CurrentIdleState = 2;
    if (Controller->bAdjusting)
        GoalActor = nullptr;

    FVector Direction = Dest - Location;
    const FLOAT DestZ = Direction.Z;

    if (NextFootstepTime < Level->TimeSeconds &&
        (!(std::fabs(Velocity.X) < 1e-4f) || !(std::fabs(Velocity.Y) < 1e-4f) || !(std::fabs(Velocity.Z) < 1e-4f)))
    {
        const BYTE Stimulus = (bIsWalking || bIsCrouched) ? WalkStimulus : RunStimulus;
        if (Stimulus)
            PostStimulusToWorld(Stimulus, Location);
        NextFootstepTime = Level->TimeSeconds + 0.25f;
    }

    // PHYS_Falling: steer in the air and tell the controller about a missed jump
    if (Physics == 2)
    {
        const FLOAT DefaultGravityZ = static_cast<APhysicsVolume*>(CurrentPhysicsVolume->GetClass()->GetDefaultObject())->Gravity.Z;
        if (Velocity.Z < 0.f && DefaultGravityZ * 0.9f < CurrentPhysicsVolume->Gravity.Z)
        {
            if (DestZ <= 0.f)
            {
                if (Velocity.X == 0.f && Velocity.Y == 0.f)
                {
                    Acceleration = FVector(0.f, 0.f, 0.f);
                }
                else
                {
                    const FLOAT DistXY = std::sqrt(Direction.X * Direction.X + Direction.Y * Direction.Y);
                    Acceleration = FVector(Direction.X, Direction.Y, 0.f);
                    const FLOAT SizeSq = Acceleration.SizeSquared();
                    if (SizeSq != 0.f)
                        Acceleration = Acceleration * (1.f / std::sqrt(SizeSq));
                    Acceleration = Acceleration * AccelRate;
                    // the xbox also slows down here when DistXY is under half of a z that is always 0, so never
                    FLOAT StopDist = CollisionRadius * 1.5f;
                    if (GoalActor && GoalActor->CollisionRadius <= StopDist)
                        StopDist = GoalActor->CollisionRadius;
                    if (DistXY < StopDist)
                    {
                        Velocity.X = 0.f;
                        Velocity.Y = 0.f;
                    }
                }
            }
            else if (192.f < DestZ)
            {
                Controller->MoveTimer = -1.f;
                Controller->eventNotifyMissedJump();
            }
        }
        return 0;
    }

    // PHYS_Walking
    if (Physics == 1)
        Direction.Z = 0.f;

    AActor* MoveTarget = Controller->MoveTarget;
    if (MoveTarget && MoveTarget->IsA(APickup::StaticClass()))
    {
        const FLOAT DX = Location.X - MoveTarget->Location.X;
        const FLOAT DY = Location.Y - MoveTarget->Location.Y;
        if (std::fabs(Location.Z - MoveTarget->Location.Z) < CollisionHeight && DY * DY + DX * DX < CollisionRadius * CollisionRadius)
            MoveTarget->eventTouch(this);
    }

    const FLOAT Dist = Direction.Size();
    // PHYS_Flying, PHYS_Swimming without strafing: move along the facing
    const UBOOL bFacing = !bCanStrafe && (Physics == 4 || Physics == 3);

    if (ReachedDestination(Dest - Location, GoalActor))
    {
        if (!bFacing)
            Acceleration = FVector(0.f, 0.f, 0.f);
        if (GoalActor && GoalActor->IsA(ANavigationPoint::StaticClass()))
            SetAnchor(static_cast<ANavigationPoint*>(GoalActor));
        return 1;
    }

    if (Physics == 1 && Dist < CollisionRadius)
    {
        if (!GoalActor)
            return 1;
        if (CollisionHeight + 70.f < DestZ)
        {
            FCheckResult Hit(1.f);
            if (!XLevel->SingleLineCheck(Hit, this, Dest, Location, 0x86, FVector(0.f, 0.f, 0.f)))
                return 1;
        }
    }

    FVector MoveDir;
    if (!bFacing)
    {
        MoveDir = Direction;
        if (0.f < Dist)
        {
            MoveDir = Direction * (1.f / Dist);
            if (Squad)
            {
                const FLOAT Speed = Velocity.Size();
                Squad->AdjustVelocityForSquad(this, MoveDir, Speed);
            }
        }
    }
    else
    {
        MoveDir = Rotation.Vector();
    }
    if (bEnableTurn || 0.f <= (Rotation.Vector() | MoveDir))
        Acceleration = MoveDir * AccelRate;
    else
        Acceleration = FVector(0.f, 0.f, 0.f);

    MaximumDesiredSpeed = 1e10f;
    if (bDecelerateOnArrival)
        MaximumDesiredSpeed = std::sqrt(Dist * DecelRate);
    if (bUseAnalogSpeed && !(MaximumDesiredSpeed <= AnalogSpeed))
        MaximumDesiredSpeed = AnalogSpeed;
    if (MaximumDesiredSpeed < MinCorrectedSpeed)
        MaximumDesiredSpeed = MinCorrectedSpeed;

    // a moving target pawn counts as reached on contact
    if (!Controller->bAdjusting && Controller->MoveTarget && Controller->MoveTarget->IsA(APawn::StaticClass()))
        return !(Controller->MoveTarget->CollisionRadius + CollisionRadius <= Dist);

    const FLOAT Speed = Velocity.Size();
    if (!bFacing && 100.f < Speed)
    {
        const FVector VelDir = Velocity * (1.f / Speed);
        const FLOAT Brake = (1.f - (VelDir | MoveDir)) * Speed * 0.2f;
        Acceleration = Acceleration - (VelDir - MoveDir) * Brake;
    }
    return !(AvgPhysicsTime * Speed * 1.4f <= Dist || !bFacing);
}

// 0x0002c19b
void APawn::execSetAnchor(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(ANavigationPoint, NewAnchor);
    P_FINISH;
    SetAnchor(NewAnchor);
}

// 0x000f064c
void APawn::execReachedDestination(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, Goal);
    P_FINISH;
    *static_cast<UBOOL*>(Result) = Goal ? ReachedDestination(Goal->Location - Location, Goal) : 0;
}

UBOOL AController::LineOfSightTo(AActor* Other, INT bUseLOSFlag)
{
    if (!Other)
        return 0;
    AActor* View = GetViewTarget();
    FVector ViewPoint = View->Location;
    if (View == Pawn)
        ViewPoint.Z += Pawn->BaseEyeHeight;

    // the target's own collision never blocks
    const FVector Zero(0.f, 0.f, 0.f);
    FCheckResult Hit(1.f);
    auto Clear = [&](const FVector& End)
    {
        const UBOOL bOldBlock = Other->bBlockZeroExtentTraces;
        Other->bBlockZeroExtentTraces = 0;
        XLevel->SingleLineCheck(Hit, this, End, ViewPoint, 0x20286, Zero);
        Other->bBlockZeroExtentTraces = bOldBlock;
        return !Hit.Actor || Hit.Actor == Other || Hit.Actor->Owner == Other;
    };
    if (Clear(Other->LOSTestLocation()))
        return 1;
    if (1e-4f > Other->CollisionRadius * Other->CollisionRadius / (Other->Location - View->Location).SizeSquared())
        return 0;

    // the corners of the target's cylinder. the xbox ranks them by size in world space and only tries the first three.
    const FLOAT R = Other->CollisionRadius;
    const FVector& L = Other->Location;
    const FVector Corners[4] = {FVector(L.X - R, L.Y + R, L.Z), FVector(L.X + R, L.Y + R, L.Z), FVector(L.X - R, L.Y - R, L.Z), FVector(L.X + R, L.Y - R, L.Z)};
    INT Nearest = 0;
    INT Farthest = 0;
    FLOAT MinSq = Corners[0].SizeSquared();
    FLOAT MaxSq = MinSq;
    for (INT i = 1; i < 4; i++)
    {
        const FLOAT SizeSq = Corners[i].SizeSquared();
        if (SizeSq <= MaxSq)
        {
            if (SizeSq < MinSq)
            {
                Nearest = i;
                MinSq = SizeSq;
            }
        }
        else
        {
            Farthest = i;
            MaxSq = SizeSq;
        }
    }
    for (INT i = 0; i < 3; i++)
        if (i != Nearest && i != Farthest && Clear(Corners[i]))
            return 1;
    return 0;
}

UBOOL AController::CanSee(AActor* Other, INT bUseLOSFlag)
{
    if (!Other || !Pawn)
        return 0;
    FVector Dir = Other->Location - Pawn->Location;
    const FLOAT SizeSq = Dir.SizeSquared();
    if (SizeSq > Pawn->SightRadius * Pawn->SightRadius)
        return 0;
    if (SizeSq != 0.f)
        Dir = Dir * (1.f / std::sqrt(SizeSq));
    if (!(Pawn->PeripheralVision <= (Pawn->Rotation.Vector() | Dir)))
        return 0;
    return LineOfSightTo(Other, bUseLOSFlag);
}

UBOOL AController::CrossesLineOfFire(const FVector& Start, const FVector& End)
{
    if (!bFire || !Enemy || !Enemy->IsValidEnemy())
        return 0;
    const FVector ToEnemy = Enemy->Location - Pawn->Location;
    const FVector ToStart = Start - Pawn->Location;
    const FVector ToEnd = End - Pawn->Location;
    if (!(0.f <= (ToStart | ToEnemy)) && !(0.f <= (ToEnd | ToEnemy)))
        return 0;
    // opposite sides of the line, seen from above
    return (ToEnd.Y * ToEnemy.X - ToEnemy.Y * ToEnd.X) * (ToStart.Y * ToEnemy.X - ToEnemy.Y * ToStart.X) < 0.f;
}

AActor* APlayerController::GetViewTarget()
{
    if (!RealViewTarget)
    {
        if (!ViewTarget)
            ViewTarget = (Pawn && !Pawn->bDeleteMe && !Pawn->bPendingDelete) ? static_cast<AActor*>(Pawn) : this;
        return ViewTarget;
    }
    AActor* OldTarget = ViewTarget;
    APawn* RealPawn = RealViewTarget->Pawn;
    if (RealPawn)
    {
        ViewTarget = RealPawn->bDeleteMe ? static_cast<AActor*>(RealViewTarget) : RealPawn;
    }
    else
    {
        APlayerController* RealPlayer = RealViewTarget->IsAPlayerController() ? static_cast<APlayerController*>(RealViewTarget) : nullptr;
        if (RealPlayer && RealPlayer->ViewTarget)
            ViewTarget = RealPlayer->ViewTarget;
        else if (!ViewTarget)
            ViewTarget = RealViewTarget;
    }
    if (OldTarget != ViewTarget && !LocalPlayerController())
        eventClientSetViewTarget(ViewTarget);
    return ViewTarget;
}

UBOOL ACoverPoint::IsValidForTarget(const FVector& Target)
{
    if (!bEnabled)
        return 0;
    if (bHadCoverProvider && (!CoverProvider || CoverProvider->bDeleteMe))
    {
        bEnabled = 0;
        return 0;
    }
    FVector Dir = Target - Location;
    const FLOAT SizeSq = Dir.SizeSquared();
    if (SizeSq != 0.f)
        Dir = Dir * (1.f / std::sqrt(SizeSq));
    return !((LookDir | Dir) <= minDotProduct);
}

UBOOL ASquad::LineCrossesMemberFire(const FVector& Start, const FVector& End, APawn* Ignore)
{
    for (INT i = 0; i < SquadMembers.Num(); i++)
    {
        APawn* Member = SquadMembers[i].Pawn;
        if (Member && Member != Ignore && Member->Controller && Member->Controller->CrossesLineOfFire(Start, End))
            return 1;
    }
    return 0;
}

// 0x00102254
void AController::execLineOfSightTo(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, Other);
    P_FINISH;
    *static_cast<UBOOL*>(Result) = LineOfSightTo(Other, 0);
}

AActor* AController::GetViewTarget()
{
    return Pawn ? static_cast<AActor*>(Pawn) : this;
}

// 0x000f3932
void ACoverPoint::execIsValidForTarget(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, Target);
    P_FINISH;
    *static_cast<UBOOL*>(Result) = IsValidForTarget(Target) & 0xff;
}

// 0x000fdb3f
void AController::execSetEnemy(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, NewEnemy);
    P_FINISH;
    SetEnemy(NewEnemy);
}

// 0x000fff77. the arguments are read and dropped, as CTGame's goals do the moving on the xbox.
void AController::execMoveToward(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, NewTarget);
    AActor* ViewFocus = NewTarget;
    Stack.Step(Stack.Object, &ViewFocus);
    P_GET_FLOAT_OPTX(DestinationOffset, 0.f);
    P_GET_UBOOL_OPTX(bUseStrafing, 0);
    P_GET_UBOOL_OPTX(bShouldWalk, 0);
    P_FINISH;
    if (Pawn)
        GetStateFrame()->LatentAction = EPOLL_MoveToward;
}

// 0x000ffef6
void AController::execPollMoveToward(FFrame& Stack, RESULT_DECL)
{
    if (Pawn && !ScriptedGoalsFinished())
        return;
    GetStateFrame()->LatentAction = 0;
}
IMPLEMENT_FUNCTION(AController, EPOLL_MoveToward, execPollMoveToward)

// 0x0010004d
void AController::execFinishRotation(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    GetStateFrame()->LatentAction = EPOLL_FinishRotation;
}

// 0x0010007c
void AController::execPollFinishRotation(FFrame& Stack, RESULT_DECL)
{
    if (Pawn)
    {
        // pc (engine 0x103f2350): sixteen bits throughout, so exactly half a turn negates to itself and passes as done
        short Diff = static_cast<short>(Pawn->DesiredRotation.Yaw - Pawn->Rotation.Yaw);
        if (Diff < 0)
            Diff = static_cast<short>(-Diff);
        if (Diff > 1999)
            return;
    }
    GetStateFrame()->LatentAction = 0;
}
IMPLEMENT_FUNCTION(AController, EPOLL_FinishRotation, execPollFinishRotation)

// 0x0002b9fb
void AController::execGetFocusRotation(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<FRotator*>(Result) = GetFocusRotation();
}

FVector AController::GetFocusLocation()
{
    if (!bRotateToDesired && Focus != Pawn)
        return Focus ? Focus->Location : FocalPoint;
    // pc (engine 0x103f0480): focused on its own pawn, the pawn's rotation; this took the desired one in both cases
    return Pawn->Location + (bRotateToDesired ? DesiredRotation : Pawn->Rotation).Vector() * 1000.f;
}

// 0x0002ba3c
void AController::execGetFocusLocation(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<FVector*>(Result) = GetFocusLocation();
}

// 0x000ff5d4
void AController::execWaitForLanding(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    LatentFloat = 4.f;
    // PHYS_Falling
    if (Pawn && Pawn->Physics == 2)
        GetStateFrame()->LatentAction = EPOLL_WaitForLanding;
}

// 0x000ff623
void AController::execPollWaitForLanding(FFrame& Stack, RESULT_DECL)
{
    if (!Pawn || Pawn->Physics == 2)
    {
        LatentFloat -= *static_cast<FLOAT*>(Result);
        if (LatentFloat < 0.f)
            eventLongFall();
    }
    else
    {
        GetStateFrame()->LatentAction = 0;
    }
}
IMPLEMENT_FUNCTION(AController, EPOLL_WaitForLanding, execPollWaitForLanding)

// 0x000fff1a
void AController::execInLatentExecution(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(LatentActionNumber);
    P_FINISH;
    *static_cast<UBOOL*>(Result) = GetStateFrame()->LatentAction == LatentActionNumber;
}

// 0x000ff4c8
void AController::execStopWaiting(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (GetStateFrame()->LatentAction == EPOLL_Sleep)
        LatentFloat = -1.f;
}

// 0x000ff509
void AController::execWeaponFired(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    WeaponFired();
}

// 0x00100227
UBOOL AController::SafeToShoot(AActor* Target, const FVector& Start)
{
    if (!Pawn)
        return 0;
    FCheckResult Hit(1.f);
    XLevel->SingleLineCheck(Hit, Pawn, Target->Location, Start, 1, FVector(0.f, 0.f, 0.f));
    if (!Hit.Actor || Hit.Actor == Target)
        return 1;
    return Pawn->GetRelationTowards(static_cast<APawn*>(Hit.Actor)) != 2;
}

UBOOL AController::SafeToShootFromPawn(AActor* Target)
{
    if (!Pawn)
        return 0;
    return SafeToShoot(Target, GetWeaponStart());
}

FVector AController::eventGetMuzzleLocation()
{
    static FName NAME_GetMuzzleLocation(TEXT("GetMuzzleLocation"), FNAME_Intrinsic);
    struct { FVector ReturnValue; } Parms{FVector(0.f, 0.f, 0.f)};
    Machine->ProcessEvent(Machine->FindFunctionChecked(NAME_GetMuzzleLocation), &Parms);
    return Parms.ReturnValue;
}

FVector AController::GetWeaponStart()
{
    if (Machine && Machine->IsA(ATurret::StaticClass()))
        return eventGetMuzzleLocation();
    if (!Pawn)
        return FVector(0.f, 0.f, 0.f);
    if (!Pawn->Weapon)
        return Pawn->Location;
    static FName NAME_GetFireStart(TEXT("GetFireStart"), FNAME_Intrinsic);
    const FMatrix Axes = FRotationTranslationMatrix(Pawn->Rotation, FVector(0.f, 0.f, 0.f));
    struct { FVector X; FVector Y; FVector Z; FVector ReturnValue; } Parms;
    Parms.X = FVector(Axes.M[0][0], Axes.M[0][1], Axes.M[0][2]);
    Parms.Y = FVector(Axes.M[1][0], Axes.M[1][1], Axes.M[1][2]);
    Parms.Z = FVector(Axes.M[2][0], Axes.M[2][1], Axes.M[2][2]);
    Parms.ReturnValue = FVector(0.f, 0.f, 0.f);
    Pawn->Weapon->ProcessEvent(Pawn->Weapon->FindFunctionChecked(NAME_GetFireStart), &Parms);
    return Parms.ReturnValue;
}

UBOOL ANavigationPoint::IsNodeFree()
{
    return !referenceCount;
}

// 0x00032258
UBOOL ACoverPoint::IsNodeFree()
{
    return !referenceCount && bEnabled;
}

void AActor::ResetCollisionSize()
{
    const AActor* Defaults = static_cast<AActor*>(GetClass()->GetDefaultObject());
    SetCollisionSize(Defaults->CollisionRadius, Defaults->CollisionHeight);
}

// 0x0002b832
void AActor::execResetCollisionSize(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    ResetCollisionSize();
}

// 0x000dfb69
void AActor::execSetCollisionSize(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(NewRadius);
    P_GET_FLOAT(NewHeight);
    P_FINISH;
    SetCollisionSize(NewRadius, NewHeight);
    *static_cast<UBOOL*>(Result) = 1;
}

// 0x000dfde2
void AActor::execGetAnchor(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<ANavigationPoint**>(Result) = GetAnchor();
}

// 0x0010a63c
void AActor::execPostStimulusAtLocation(FFrame& Stack, RESULT_DECL)
{
    P_GET_BYTE(Type);
    P_GET_STRUCT(FVector, InLocation);
    P_FINISH;
    PostStimulusToWorld(Type, InLocation);
}

// 0x000e10bc
void AActor::execFastTrace(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, TraceEnd);
    P_GET_STRUCT_OPTX(FVector, TraceStart, Location);
    P_FINISH;
    FCheckResult Hit(1.f);
    XLevel->SingleLineCheck(Hit, this, TraceEnd, TraceStart, 0x286, FVector(0.f, 0.f, 0.f));
    *static_cast<UBOOL*>(Result) = !Hit.Actor;
}

void APawn::SetTeamIndex(INT NewTeam)
{
    if (PlayerReplicationInfo && PlayerReplicationInfo->Team)
        PlayerReplicationInfo->Team = Level->GRI->Teams[NewTeam];
    else
        TeamIndex = NewTeam;
}

// 0x0002c216
void APawn::execSetTeamIndex(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(NewTeam);
    P_FINISH;
    SetTeamIndex(NewTeam);
}

// 0x000ebd4d
void APawn::execGetTeamIndex(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<INT*>(Result) = GetTeamIndex();
}

// 0x000ed784. 0 towards nobody, unlike the C++ function.
void APawn::execGetRelationTowards(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, Other);
    P_FINISH;
    *static_cast<BYTE*>(Result) = Other ? GetRelationTowards(Other) : 0;
}

// 0x000ebce3
void APawn::execIsWounded(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<UBOOL*>(Result) = HealthLevel < 2;
}

void ASquad::EnemyKilled(APawn* Victim, AController* Killer, UClass* DamageType)
{
    APawn* Speaker = GetClosestSquadMemberTo(Killer->Pawn, 1, 0, 1e10f);
    if (!Speaker)
        return;
    const BYTE Cue = Killer->Pawn == SquadLeader ? static_cast<UDamageType*>(DamageType->GetDefaultObject())->LeaderKilledOtherEvent : 0x5a;
    AddVoiceLine(Speaker, Cue, Victim, 90.f);
}

// 0x0002c028
void ASquad::execEnemyKilled(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, Victim);
    P_GET_OBJECT(AController, Killer);
    P_GET_OBJECT(UClass, DamageType);
    P_FINISH;
    EnemyKilled(Victim, Killer, DamageType);
}

void ASquad::PlayerShootingGhosts(APawn* Shooter)
{
    if (Shooter != SquadLeader)
        return;
    if (APawn* Speaker = GetClosestSquadMemberTo(Shooter->Location, nullptr, 0, 1, 1e10f))
        AddVoiceLineWithTimeout(Speaker, 0x61, nullptr, 1.f, 60.f);
}

// 0x000fab15
void ASquad::execPlayerShootingGhosts(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, Shooter);
    P_FINISH;
    PlayerShootingGhosts(Shooter);
}

// 0x000f84ec
void ASquad::execPlayerWentBerserk(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, Member);
    P_FINISH;
    PlayerWentBerserk(Member);
}

// 0x000f9ecc
void ASquad::execCountAliveMembers(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(bIncludeLeader);
    P_FINISH;
    *static_cast<INT*>(Result) = CountAliveMembers(bIncludeLeader != 0);
}

// 0x000f9f4e
void ASquadMarker::execGetMarkerUsability(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, Instigator);
    P_FINISH;
    *static_cast<BYTE*>(Result) = GetMarkerUsability(Instigator, 0);
}

// 0x000e50bb
void ASquadMarker::execInitiate(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, Instigator);
    P_FINISH;
    *static_cast<UBOOL*>(Result) = Initiate(Instigator);
}

// 0x000f8572
void ASquadMarker::execCancelMarker(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, Instigator);
    P_FINISH;
    *static_cast<UBOOL*>(Result) = CancelMarker(Instigator);
}

// 0x000f8542
void ASquadMarker::execUnderwayCallback(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    UnderwayCallback();
}

// the shared end of the trace natives: the name of the bone a skeletal pawn was hit on. bNullCheck is the check
// only Trace has; TraceColliding reads the mesh of any pawn it hits.
static void TraceHitBone(const FCheckResult& Hit, FName& BoneName, UBOOL bNullCheck)
{
    if (!Hit.Actor || !Hit.Actor->IsA(APawn::StaticClass()))
        return;
    USkeletalMesh* Mesh = Cast<USkeletalMesh>(Hit.Actor->Mesh);
    if (!Mesh && bNullCheck)
        return;
    USkeletalMeshInstance* Instance = static_cast<USkeletalMeshInstance*>(Mesh->MeshGetInstance(Hit.Actor));
    const INT Bone = Instance->LastHitBone;
    if (Bone > -1 && Bone < Mesh->RefSkeleton.Num())
        BoneName = Mesh->RefSkeleton[Bone].Name;
}

// 0x000e82ac
void AActor::execTrace(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT_REF(FVector, HitLocation);
    P_GET_STRUCT_REF(FVector, HitNormal);
    P_GET_STRUCT(FVector, TraceEnd);
    P_GET_STRUCT_OPTX(FVector, TraceStart, Location);
    P_GET_UBOOL_OPTX(bTraceActors, bCollideActors);
    P_GET_STRUCT_OPTX(FVector, Extent, FVector(0.f, 0.f, 0.f));
    P_GET_OBJECT_REF(UMaterial, OutMaterial);
    P_GET_REF(FName, BoneName, FName(NAME_None));
    P_GET_BYTE_REF(MaterialType);
    P_FINISH;

    // TRACE_World, plus the actors. the xbox always asks for the material, its out pointer falling back to a local.
    const DWORD Flags = (bTraceActors ? 0xbf : 0x86) | 0x1000;
    AActor* Source = this;
    if (IsA(AController::StaticClass()) && static_cast<AController*>(this)->Pawn)
        Source = static_cast<AController*>(this)->Pawn;
    FCheckResult Hit(1.f);
    XLevel->SingleLineCheck(Hit, Source, TraceEnd, TraceStart, Flags, Extent);
    TraceHitBone(Hit, *BoneName, 1);

    *static_cast<AActor**>(Result) = Hit.Actor;
    *HitLocation = Hit.Location;
    *HitNormal = Hit.Normal;
    *OutMaterial = Hit.Material;
    *MaterialType = Hit.Material ? Hit.Material->TypeOfMaterial : 0;
    if (!*MaterialType)
    {
        if (Hit.Actor)
        {
            *MaterialType = Hit.Actor->TypeOfMaterial;
            if (!*MaterialType && Hit.Actor != Hit.Actor->Level && Hit.Actor->Region.Zone)
                *MaterialType = Hit.Actor->Region.Zone->ZoneDefaultMaterial;
        }
        if (!*MaterialType && Level)
            *MaterialType = Level->ZoneDefaultMaterial;
    }
}

// 0x000e7fb7
void AActor::execTraceColliding(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT_REF(FVector, HitLocation);
    P_GET_STRUCT_REF(FVector, HitNormal);
    P_GET_STRUCT(FVector, TraceEnd);
    P_GET_STRUCT_OPTX(FVector, TraceStart, Location);
    P_GET_STRUCT_OPTX(FVector, Extent, FVector(0.f, 0.f, 0.f));
    P_GET_OBJECT_REF(UMaterial, OutMaterial);
    P_GET_REF(FName, BoneName, FName(NAME_None));
    P_FINISH;

    AActor* Source = this;
    if (IsA(AController::StaticClass()) && static_cast<AController*>(this)->Pawn)
        Source = static_cast<AController*>(this)->Pawn;
    FCheckResult Hit(1.f);
    XLevel->SingleLineCheck(Hit, Source, TraceEnd, TraceStart, 0x1093, Extent);
    TraceHitBone(Hit, *BoneName, 0);

    *static_cast<AActor**>(Result) = Hit.Actor;
    *HitLocation = Hit.Location;
    *HitNormal = Hit.Normal;
    *OutMaterial = Hit.Material;
}

// 0x000e3bcf
void AActor::execRadiusActors(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UClass, BaseClass);
    P_GET_OBJECT_REF(AActor, OutActor);
    P_GET_FLOAT(Radius);
    P_GET_STRUCT_OPTX(FVector, TraceLocation, Location);
    P_FINISH;
    if (!BaseClass)
        BaseClass = AActor::StaticClass();
    INT iActor = 0;
    PRE_ITERATOR;
    for (;;)
    {
        *OutActor = nullptr;
        while (iActor < XLevel->Actors.Num() && !*OutActor)
        {
            AActor* Test = XLevel->Actors[iActor++];
            if (Test && !Test->bDeleteMe && Test->IsA(BaseClass))
            {
                const FLOAT Reach = Test->CollisionRadius + Radius;
                if ((Test->Location - TraceLocation).SizeSquared() < Reach * Reach)
                    *OutActor = Test;
            }
        }
        if (!*OutActor)
            break;
        POST_ITERATOR;
    }
    END_ITERATOR;
}

// 0x000e3df6
void AActor::execVisibleActors(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UClass, BaseClass);
    P_GET_OBJECT_REF(AActor, OutActor);
    P_GET_FLOAT_OPTX(Radius, 0.f);
    P_GET_STRUCT_OPTX(FVector, TraceLocation, Location);
    P_FINISH;
    if (!BaseClass)
        BaseClass = AActor::StaticClass();
    INT iActor = 0;
    FCheckResult Hit(1.f);
    PRE_ITERATOR;
    for (;;)
    {
        *OutActor = nullptr;
        while (iActor < XLevel->Actors.Num() && !*OutActor)
        {
            AActor* Test = XLevel->Actors[iActor++];
            if (Test && !Test->bHidden && !Test->bDeleteMe && Test->IsA(BaseClass) &&
                (Radius == 0.f || (Test->Location - TraceLocation).SizeSquared() < Radius * Radius))
            {
                XLevel->SingleLineCheck(Hit, this, Test->Location, TraceLocation, 0x286, FVector(0.f, 0.f, 0.f));
                if (!Hit.Actor || Hit.Actor == Test)
                    *OutActor = Test;
            }
        }
        if (!*OutActor)
            break;
        POST_ITERATOR;
    }
    END_ITERATOR;
}

// 0x000e40bb. bIgnoreHidden skips hidden actors.
void AActor::execVisibleCollidingActors(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UClass, BaseClass);
    P_GET_OBJECT_REF(AActor, OutActor);
    P_GET_FLOAT(Radius);
    P_GET_STRUCT_OPTX(FVector, TraceLocation, Location);
    P_GET_UBOOL_OPTX(bIgnoreHidden, 0);
    P_FINISH;
    if (!BaseClass)
        BaseClass = AActor::StaticClass();
    FMemMark Mark(GMem);
    FCheckResult* Link = XLevel->Hash->ActorRadiusCheck(GMem, TraceLocation, Radius, 0, BaseClass);
    PRE_ITERATOR;
    for (;;)
    {
        *OutActor = nullptr;
        for (; Link; Link = Link->GetNext())
        {
            AActor* Test = Link->Actor;
            if (Test && !Test->bDeleteMe && (!bIgnoreHidden || !Test->bHidden))
            {
                FCheckResult Hit(1.f);
                XLevel->SingleLineCheck(Hit, this, Test->Location, TraceLocation, 0x86, FVector(0.f, 0.f, 0.f));
                if (!Hit.Actor || Hit.Actor == Test)
                    break;
            }
        }
        if (Link)
        {
            *OutActor = Link->Actor;
            Link = Link->GetNext();
        }
        if (!*OutActor)
        {
            END_ITERATOR;
            break;
        }
        // POST_ITERATOR without its return, so the mark is popped after a break too
        BYTE IterToken;
        while ((IterToken = *Stack.Code) != EX_IteratorPop && IterToken != EX_IteratorNext)
            Stack.Step(Stack.Object, IterBuffer);
        if (*Stack.Code++ == EX_IteratorNext)
            Stack.Code = StartCode;
        if (IterToken == EX_IteratorPop)
            break;
    }
    Mark.Pop();
}

// 0x000e380d
void AActor::execTraceActors(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UClass, BaseClass);
    P_GET_OBJECT_REF(AActor, OutActor);
    P_GET_STRUCT_REF(FVector, HitLoc);
    P_GET_STRUCT_REF(FVector, HitNorm);
    P_GET_STRUCT(FVector, End);
    P_GET_STRUCT_OPTX(FVector, Start, Location);
    P_GET_STRUCT_OPTX(FVector, Extent, FVector(0.f, 0.f, 0.f));
    P_GET_REF(FName, BoneName, FName(NAME_None));
    P_GET_BYTE_REF(MaterialType);
    P_FINISH;
    if (!BaseClass)
        BaseClass = AActor::StaticClass();
    FMemMark Mark(GMem);
    FCheckResult* Link = XLevel->MultiLineCheck(GMem, End, Start, Extent, Level, 0x9f, this);
    PRE_ITERATOR;
    for (;;)
    {
        if (!Link)
        {
            END_ITERATOR;
            *OutActor = nullptr;
            break;
        }
        // pc (engine 0x104f4a00): the class only decides whether the out values change. the loop body runs for every hit,
        // and one of another class (or already deleted) leaves the values of the hit before. the xbox does the same; this
        // skipped those hits.
        AActor* Test = Link->Actor;
        if (Test && !Test->bDeleteMe && Test->IsA(BaseClass))
        {
            *OutActor = Test;
            *HitLoc = Link->Location;
            *HitNorm = Link->Normal;
            *MaterialType = Link->TypeOfMaterial;
            TraceHitBone(*Link, *BoneName, 1);
        }
        Link = Link->GetNext();
        // POST_ITERATOR without its return, so the mark is popped after a break too
        BYTE IterToken;
        while ((IterToken = *Stack.Code) != EX_IteratorPop && IterToken != EX_IteratorNext)
            Stack.Step(Stack.Object, IterBuffer);
        if (*Stack.Code++ == EX_IteratorNext)
            Stack.Code = StartCode;
        if (IterToken == EX_IteratorPop)
            break;
    }
    Mark.Pop();
}

// color operators, alpha stays that of the color on the left, or the only color.
static FColor ScaleColor(FColor C, FLOAT Scale)
{
    C.R = static_cast<BYTE>(static_cast<INT>(C.R * Scale));
    C.G = static_cast<BYTE>(static_cast<INT>(C.G * Scale));
    C.B = static_cast<BYTE>(static_cast<INT>(C.B * Scale));
    return C;
}

// 0x000e47a3
void AActor::execMultiply_ColorFloat(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FColor, A);
    P_GET_FLOAT(B);
    P_FINISH;
    *static_cast<FColor*>(Result) = ScaleColor(A, B);
}

// 0x000e484d
void AActor::execMultiply_FloatColor(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(A);
    P_GET_STRUCT(FColor, B);
    P_FINISH;
    *static_cast<FColor*>(Result) = ScaleColor(B, A);
}

// 0x000e48f7
void AActor::execAdd_ColorColor(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FColor, A);
    P_GET_STRUCT(FColor, B);
    P_FINISH;
    A.R += B.R;
    A.G += B.G;
    A.B += B.B;
    *static_cast<FColor*>(Result) = A;
}

// 0x000e4968
void AActor::execSubtract_ColorColor(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FColor, A);
    P_GET_STRUCT(FColor, B);
    P_FINISH;
    A.R -= B.R;
    A.G -= B.G;
    A.B -= B.B;
    *static_cast<FColor*>(Result) = A;
}

UBOOL AActor::TestCanSeeMe(APlayerController* Player)
{
    if (!Player)
        return Level->TimeSeconds - LastRenderTime < 0.5f;
    if (Player->GetViewTarget() == this)
        return 1;
    AActor* View = Player->ViewTarget;
    const FVector Delta = Location - View->Location;
    const FLOAT DistSq = Delta.SizeSquared();
    if (!(DistSq < (CollisionRadius + 3.6) * 100000.0))
        return 0;
    if (!Player->bBehindView)
    {
        // pc (engine 0x10481650): the player's rotation, as on the xbox; this took the view target's
        const FLOAT Dot = Player->Rotation.Vector() | Delta;
        if (Dot * Dot < DistSq * 0.25f)
            return 0;
    }
    return Player->LineOfSightTo(this, 0);
}

// 0x000ed8b5
void AActor::execPlayerCanSeeMe(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APlayerController, PC);
    P_FINISH;
    // NM_Standalone, NM_Client
    if ((Level->NetMode == 0 || Level->NetMode == 3) && !bJustTeleported)
    {
        *static_cast<UBOOL*>(Result) = TestCanSeeMe(nullptr);
        return;
    }
    if (PC)
    {
        *static_cast<UBOOL*>(Result) = TestCanSeeMe(PC);
        return;
    }
    UBOOL bSeen = 0;
    for (AController* C = Level->ControllerList; C; C = C->nextController)
        if (C->IsAPlayerController() && TestCanSeeMe(static_cast<APlayerController*>(C)))
            bSeen = 1;
    *static_cast<UBOOL*>(Result) = bSeen;
}

FVector AActor::CalcTrajectoryVelocity(const FVector& Start, const FVector& Target, FLOAT Speed, UBOOL bAllowFlat)
{
    const FLOAT HalfGravity = CurrentPhysicsVolume->Gravity.Z * -0.5f;
    const FVector Delta = Target - Start;
    // pc (engine 0x103bc07f): half a second as well when neither the distance nor the speed is anything
    FLOAT Time = Max(std::sqrt(Delta.X * Delta.X + Delta.Y * Delta.Y) / Speed, 0.5f);
    auto Launch = [&]()
    {
        const FLOAT Scale = 1.f / Time;
        return FVector(Delta.X * Scale, Delta.Y * Scale, Delta.Z * Scale + Time * HalfGravity);
    };
    FVector Velocity = Launch();
    UBOOL bDown = 0;
    UBOOL bTooDirect = 0;
    if (Velocity.Z < 0.f)
    {
        bDown = 1;
    }
    else
    {
        if (bAllowFlat)
            return Velocity;
        if (!((Velocity.SafeNormal() | Delta.SafeNormal()) > 0.95f))
            return Velocity;
        bTooDirect = 1;
    }
    const FVector Dir = Delta.SafeNormal();
    for (INT i = 0; i < 4; i++)
    {
        Time *= 1.5f;
        Velocity = Launch();
        if (bDown && 0.f < Velocity.Z)
            break;
        if (bTooDirect && (Velocity.SafeNormal() | Dir) < 0.95f)
            break;
    }
    return Velocity;
}

// 0x0002b90d
void AActor::execCalcTrajectoryVelocity(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, InitialPosition);
    P_GET_STRUCT(FVector, TargetPosition);
    P_GET_FLOAT(HorizontalVelocity);
    P_GET_UBOOL_OPTX(AllowFlatArcs, 0);
    P_FINISH;
    *static_cast<FVector*>(Result) = CalcTrajectoryVelocity(InitialPosition, TargetPosition, HorizontalVelocity, AllowFlatArcs);
}

APawn* ASquad::GetClosestMemberWithViewOf(const FVector& Point, APawn* Exclude, UBOOL bIncludeLeader, UBOOL bAvailableOnly, FLOAT MaxDist)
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
        const FVector Delta = Point - Member->Location;
        const FLOAT DistSq = Delta.SizeSquared();
        const FVector Dir = DistSq != 0.f ? Delta * (1.f / std::sqrt(DistSq)) : Delta;
        if (Member->PeripheralVision <= (Member->Rotation.Vector() | Dir) && DistSq < BestDistSq)
        {
            BestDistSq = DistSq;
            Best = Member;
        }
    }
    return Best;
}

// 0x000f8d2b
void ASquad::execGetClosestMemberWithViewOf(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, Point);
    P_GET_FLOAT(CutoffDistance);
    P_GET_OBJECT(APawn, Exclude);
    P_GET_UBOOL(IncludeLeader);
    P_GET_UBOOL(MustBeAvailable);
    P_FINISH;
    *static_cast<APawn**>(Result) = GetClosestMemberWithViewOf(Point, Exclude, IncludeLeader != 0, MustBeAvailable != 0, CutoffDistance);
}

// 0x000fa803. a timeout of 0 or less means none.
void ASquad::execAddVoiceLine(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, Member);
    P_GET_BYTE(Cue);
    P_GET_OBJECT(UObject, Subject);
    P_GET_FLOAT_OPTX(TriggerInterval, -1.f);
    P_GET_FLOAT_OPTX(Timeout, -1.f);
    P_FINISH;
    if (Timeout <= 0.f)
        AddVoiceLine(Member, Cue, Subject, TriggerInterval);
    else
        AddVoiceLineWithTimeout(Member, Cue, Subject, Timeout, TriggerInterval);
}

// 0x000e9e72
void ALevelInfo::execGetLocalURL(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<FString*>(Result) = XLevel->URL.String(0);
}

// 0x000e9ec2
void ALevelInfo::execGetAddressURL(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<FString*>(Result) = FString::Printf(TEXT("%s:%i"), *XLevel->URL.Host, XLevel->URL.Port);
}

// 0x000ea8d5
void ALevelInfo::execGetLevelURL(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Option);
    P_FINISH;
    FURL Url(nullptr);
    Url.LoadURLConfig(TEXT("Engine.Engine"), TEXT("System"));
    *static_cast<FString*>(Result) = FString(Url.GetOption(*(Option + TEXT("=")), TEXT("")));
}

// 0x000f0364
void APawn::execGetConfigValue(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Section);
    P_GET_STR(Key);
    P_GET_STRUCT_REF(FString, Value);
    P_GET_STR(File);
    P_FINISH;
    *static_cast<UBOOL*>(Result) = GConfig->GetString(*Section, *Key, *Value, File.Len() ? *File : nullptr);
}

// 0x000e9f2c
void AActor::execGetMeshName(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<FString*>(Result) = Mesh ? FString(Mesh->GetName()) : FString(TEXT(""));
}

// 0x000e52d0
void AActor::execError(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Message);
    P_FINISH;
    Stack.Log(*Message);
    XLevel->DestroyActor(this, 0);
}

// 0x0002ba7d, with 0x001010a5
void APlayerController::execGetNumFriendRequests(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<INT*>(Result) = Cast<UGameEngine>(GEngine)->NumFriendRequests;
}

// 0x0002bab0, with 0x001010cb
void APlayerController::execSetNumFriendRequests(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Value);
    P_FINISH;
    Cast<UGameEngine>(GEngine)->NumFriendRequests = Value;
}

// 0x0002bafe, with 0x001010f7
void APlayerController::execGetNumGameInvites(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<INT*>(Result) = Cast<UGameEngine>(GEngine)->NumGameInvites;
}

// 0x0002bb31, with 0x0010111d
void APlayerController::execSetNumGameInvites(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Value);
    P_FINISH;
    Cast<UGameEngine>(GEngine)->NumGameInvites = Value;
}

// 0x0002bb7f, with 0x00101149
void APlayerController::execGetLastNumFriendRequests(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<INT*>(Result) = Cast<UGameEngine>(GEngine)->LastNumFriendRequests;
}

// 0x0002bbb2, with 0x0010116f
void APlayerController::execSetLastNumFriendRequests(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Value);
    P_FINISH;
    Cast<UGameEngine>(GEngine)->LastNumFriendRequests = Value;
}

// 0x0002bc00, with 0x0010119b
void APlayerController::execGetLastNumGameInvites(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<INT*>(Result) = Cast<UGameEngine>(GEngine)->LastNumGameInvites;
}

// 0x0002bc33, with 0x001011c1
void APlayerController::execSetLastNumGameInvites(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Value);
    P_FINISH;
    Cast<UGameEngine>(GEngine)->LastNumGameInvites = Value;
}

// 0x0002bc81, with 0x001011ed
void APlayerController::execGetFriendRequestTimeout(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<FLOAT*>(Result) = Cast<UGameEngine>(GEngine)->FriendRequestTimeout;
}

// 0x0002bcb4, with 0x00101213
void APlayerController::execSetFriendRequestTimeout(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(Value);
    P_FINISH;
    Cast<UGameEngine>(GEngine)->FriendRequestTimeout = Value;
}

// 0x0002bd06, with 0x00101243
void APlayerController::execGetGameInviteTimeout(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<FLOAT*>(Result) = Cast<UGameEngine>(GEngine)->GameInviteTimeout;
}

// 0x0002bd39, with 0x00101269
void APlayerController::execSetGameInviteTimeout(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(Value);
    P_FINISH;
    Cast<UGameEngine>(GEngine)->GameInviteTimeout = Value;
}

// 0x0002bd8b, with 0x00101299
void APlayerController::execGetNextMatchmakingQueryTime(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<FLOAT*>(Result) = Cast<UGameEngine>(GEngine)->NextMatchmakingQueryTime;
}

// 0x0002bdbe, with 0x001012bf
void APlayerController::execSetNextMatchmakingQueryTime(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(Value);
    P_FINISH;
    Cast<UGameEngine>(GEngine)->NextMatchmakingQueryTime = Value;
}

// 0x00101679. the first actor of the entry level.
void APlayerController::execGetEntryLevel(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<AActor**>(Result) = Cast<UGameEngine>(XLevel->Engine)->GEntry->Actors[0];
}

// 0x001016b9
void APlayerController::execSetViewTarget(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, NewViewTarget);
    P_FINISH;
    ViewTarget = NewViewTarget;
    if (NewViewTarget == this)
        RealViewTarget = nullptr;
    else
        RealViewTarget = Cast<AController>(NewViewTarget);
    GetViewTarget();
    if (ViewTarget == this)
        RealViewTarget = nullptr;
}

// 0x0002d923, with 0x001037df. progress only moves forward and is saved at once.
void APlayerController::execSetLevelProgress(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(LevelName);
    P_FINISH;
    const INT Index = Cast<UGameEngine>(GEngine)->eventGetLevelProgressIdx(LevelName);
    if (LevelProgress < Index)
    {
        LevelProgress = Index;
        SaveConfig(0x4000, nullptr);
    }
}

// 0x0002d984, with 0x0010382a
void APlayerController::execHasReachedLevel(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(LevelName);
    P_FINISH;
    *static_cast<UBOOL*>(Result) = Cast<UGameEngine>(GEngine)->eventHasReachedLevel(LevelName, LevelProgress) != 0;
}

// 0x0002d9ea, with 0x00103863
void APlayerController::execGetLevelIndex(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(LevelName);
    P_FINISH;
    *static_cast<INT*>(Result) = Cast<UGameEngine>(GEngine)->eventGetLevelProgressIdx(LevelName);
}

// 0x000ff349, with UHelmet 0x000cb7e8 inlined.
void APlayerController::execStartScreenFade(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(InFadeTime);
    P_GET_STRUCT(FColor, InFadeColor);
    P_FINISH;
    if (Helmet)
    {
        Helmet->FadeTime = InFadeTime;
        Helmet->bDoingFade = 1;
        Helmet->FadeColor = InFadeColor;
        Helmet->ElapsedFadeTime = 0.f;
    }
}

// 0x000ff49a
void APlayerController::execIsLevelLoading(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<UBOOL*>(Result) = GIsLoadingLevel;
}

// 0x000a860c. a shortest path pass out from the goal, with its own heap 0x000a79e2, 0x000a5e1b, 0x000a7812.
void ALevelInfo::CalculateCostsToGoal(ANavigationPoint* Goal)
{
    if (Goal == NavigationObjective || !Goal)
        return;
    NavigationObjective = Goal;
    const DOUBLE StartTime = appSeconds();
    for (ANavigationPoint* Node = NavigationPointList; Node; Node = Node->nextNavigationPoint)
        Node->DistanceToNextObjective = 1e20f;
    TArray<ANavigationPoint*> Open;
    auto Less = [](const ANavigationPoint* A, const ANavigationPoint* B) { return B->DistanceToNextObjective < A->DistanceToNextObjective; };
    Open.AddItem(Goal);
    Goal->DistanceToNextObjective = 0.f;
    while (Open.Num())
    {
        ANavigationPoint* Node = Open[0];
        const INT Rest = Open.Num() - 1;
        if (Rest > 0)
        {
            ANavigationPoint* Last = Open[Rest];
            INT Hole = 0;
            INT Child = 2;
            while (Child <= Rest)
            {
                if (Child == Rest || Less(Open[Child], Open[Child - 1]))
                    Child--;
                if (!Less(Last, Open[Child]))
                    break;
                Open[Hole] = Open[Child];
                Hole = Child;
                Child = Child * 2 + 2;
            }
            Open[Hole] = Last;
        }
        Open.Remove(Rest);
        for (INT i = 0; i < Node->PathList.Num(); i++)
        {
            UReachSpec* Spec = Node->PathList[i];
            const FLOAT Cost = static_cast<FLOAT>(Spec->Distance) + Node->DistanceToNextObjective;
            if (Spec->End->DistanceToNextObjective > Cost)
            {
                Spec->End->DistanceToNextObjective = Cost;
                INT Hole = Open.AddItem(Spec->End);
                while (Hole > 0)
                {
                    const INT Parent = (Hole - 1) / 2;
                    if (!Less(Open[Parent], Spec->End))
                        break;
                    Open[Hole] = Open[Parent];
                    Hole = Parent;
                }
                Open[Hole] = Spec->End;
            }
        }
    }
    GLog->Logf(TEXT("ALevelInfo::CalculateCostsToGoal:  Time = %f ms"), (appSeconds() - StartTime) * 1000.0);
}

// 0x000f6de5. the link with the steepest drop in distance to the objective.
UReachSpec* ANavigationPoint::GetLinkTowardsObjective()
{
    UReachSpec* Best = nullptr;
    FLOAT BestRate = 0.f;
    for (INT i = 0; i < PathList.Num(); i++)
    {
        const FLOAT Rate = (DistanceToNextObjective - PathList[i]->End->DistanceToNextObjective) / static_cast<FLOAT>(PathList[i]->Distance);
        if (BestRate < Rate)
        {
            Best = PathList[i];
            BestRate = Rate;
        }
    }
    return Best;
}

// 0x000f7107 (name invented). walks random paths for WalkLength and returns where it ends, when that is not this
// node and at least MinDist away. a node whose paths all lead back to the previous one retries forever, as on the xbox.
ANavigationPoint* ANavigationPoint::RandomWalk(FLOAT MinDist, FLOAT WalkLength)
{
    if (!(WalkLength > 0.f))
        return nullptr;
    ANavigationPoint* Nav = this;
    ANavigationPoint* Prev = nullptr;
    while (WalkLength > 0.f && Nav && Nav->PathList.Num())
    {
        UReachSpec* Spec = Nav->PathList[appRand() % Nav->PathList.Num()];
        if (Nav->PathList.Num() == 1 || Spec->End != Prev)
        {
            WalkLength -= Spec->Distance;
            Prev = Nav;
            Nav = Spec->End;
        }
    }
    if (Nav != this && (Location - Nav->Location).SizeSquared() >= MinDist * MinDist)
        return Nav;
    return nullptr;
}

// 0x000f6e40. walks towards the objective for Distance.
ANavigationPoint* ANavigationPoint::GetNodeCloserToObjective(FLOAT Distance)
{
    ANavigationPoint* Node = this;
    while (0.f < Distance && 0.f < Node->DistanceToNextObjective)
    {
        UReachSpec* Link = Node->GetLinkTowardsObjective();
        if (!Link)
            return Node;
        Distance -= static_cast<FLOAT>(Link->Distance);
        Node = Link->End;
    }
    return Node;
}

// 0x000f6e77. whether the cover still works against the node 768 units along the way to the objective.
UBOOL ACoverPoint::IsValidAlongPath()
{
    ANavigationPoint* Node = GetNodeCloserToObjective(768.f);
    if (!Node || Node == this)
        return 0;
    return IsValidForTarget(Node->Location);
}

// 0x00101fb5. the projectile target, not a pawn, nearest the fire direction within sight.
void AController::execPickAnyTarget(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT_REF(BestAim);
    P_GET_FLOAT_REF(BestDist);
    P_GET_STRUCT(FVector, FireDir);
    P_GET_STRUCT(FVector, ProjStart);
    P_FINISH;
    AActor* Best = nullptr;
    for (INT i = 0; i < XLevel->Actors.Num(); i++)
    {
        AActor* Test = XLevel->Actors[i];
        if (!Test || !Test->bProjTarget || Test->IsA(APawn::StaticClass()))
            continue;
        const FVector Delta = Test->Location - ProjStart;
        FLOAT Aim = FireDir | Delta;
        if (!(0.f < Aim))
            continue;
        const FLOAT DistSq = Delta.SizeSquared();
        // 2000 units
        if (!(DistSq < 4000000.f))
            continue;
        const FLOAT Dist = std::sqrt(DistSq);
        Aim /= Dist;
        if (*BestAim < Aim && LineOfSightTo(Test, 0))
        {
            *BestAim = Aim;
            *BestDist = Dist;
            Best = Test;
        }
    }
    *static_cast<AActor**>(Result) = Best;
}

// 0x00101892. the live pawn best lined up with the fire direction. a pawn past BestAim wins when seen from the eyes.
// a pawn just short of it counts when it lines up on the flat, but only when a trace to it is blocked: the xbox's tests
// are that way round, so it looks like a faithful bug.
void AController::execPickTarget(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT_REF(BestAim);
    P_GET_FLOAT_REF(BestDist);
    P_GET_STRUCT(FVector, FireDir);
    P_GET_STRUCT(FVector, ProjStart);
    P_GET_FLOAT(MaxRange);
    P_FINISH;
    // port: a wider cone for the player when the host asks for stronger aim help
    if (GPortAimAssist && IsAPlayerController() && *BestAim < 1.f)
        *BestAim = 1.f - (1.f - *BestAim) * GPortAimAssist->ConeScale;
    const FLOAT NearAim = *BestAim * 3.f - 2.f;
    const FLOAT RangeSq = MaxRange * MaxRange;
    APawn* Best = nullptr;
    const FLOAT FlatSq = FireDir.X * FireDir.X + FireDir.Y * FireDir.Y;
    FVector FlatDir(FireDir.X, FireDir.Y, 0.f);
    if (FlatSq != 0.f)
        FlatDir = FlatDir * (1.f / std::sqrt(FlatSq));
    // WantClear says which result ends the test early and which the second trace decides: a clear first trace for the
    // best aim, a blocked one for the near aim.
    auto TraceTest = [&](APawn* Target, UBOOL WantClear) -> UBOOL
    {
        FCheckResult Hit(1.f);
        const FVector Eyes(Pawn->Location.X, Pawn->Location.Y, Pawn->Location.Z + Pawn->EyeHeight);
        XLevel->SingleLineCheck(Hit, this, Target->Location, Eyes, 0x286, FVector(0.f, 0.f, 0.f));
        if ((Hit.Actor == nullptr) == (WantClear != 0))
            return 1;
        const FVector TargetEyes(Target->Location.X, Target->Location.Y, Target->Location.Z + Target->EyeHeight);
        XLevel->SingleLineCheck(Hit, this, TargetEyes, Eyes, 0x286, FVector(0.f, 0.f, 0.f));
        return (Hit.Actor == nullptr) == (WantClear != 0);
    };
    AGameInfo* Game = Level->Game;
    for (AController* C = static_cast<ALevelInfo*>(XLevel->Actors[0])->ControllerList; C; C = C->nextController)
    {
        APawn* Target = C->Pawn;
        if (C == this || !Target || !(0.f < Target->Health) || !Target->bProjTarget)
            continue;
        if (PlayerReplicationInfo && C->PlayerReplicationInfo && Game->bTeamGame && PlayerReplicationInfo->Team == C->PlayerReplicationInfo->Team)
            continue;
        const FVector Delta = Target->Location - ProjStart;
        FLOAT Aim = FireDir | Delta;
        const FLOAT FlatAim = FlatDir | Delta;
        if (!(0.f < Aim))
            continue;
        const FLOAT DistSq = Delta.SizeSquared();
        // a zoomed player reaches past the range
        const UBOOL bZoomed = IsAPlayerController() && FovAngle != static_cast<APlayerController*>(this)->DefaultFOV;
        if (!(DistSq < RangeSq) && !bZoomed)
            continue;
        const FLOAT Dist = std::sqrt(DistSq);
        Aim = (1.f / Dist) * Aim;
        if (*BestAim < Aim)
        {
            if (!TraceTest(Target, 1))
                continue;
            Best = Target;
            *BestAim = Aim;
            *BestDist = Dist;
        }
        else if (!Best && *BestAim < (1.f / Dist) * FlatAim && NearAim < Aim && TraceTest(Target, 0))
        {
            Best = Target;
            *BestDist = Dist;
        }
    }
    *static_cast<APawn**>(Result) = Best;
}

// port: the visible enemy nearest the crosshair within the pull cone, for hosts with stronger aim help
static APawn* PortPullTarget(APlayerController* PC, const FVector& Eye, const FVector& ViewDir, FLOAT MinDot, FVector& AimPoint)
{
    APawn* Best = nullptr;
    FLOAT BestDot = MinDot;
    for (AController* C = PC->Level->ControllerList; C; C = C->nextController)
    {
        APawn* Target = C->Pawn;
        if (!Target || Target == PC->Pawn || !(Target->Health > 0.f) || !Target->bProjTarget || Target->bHidden
            || PC->Pawn->GetRelationTowards(Target) != 0)
            continue;
        const FVector Point = Target->LOSTestLocation();
        const FVector Delta = Point - Eye;
        const FLOAT Dist = Delta.Size();
        if (Dist < 1.f || Dist > 3000.f)
            continue;
        const FLOAT Dot = (Delta | ViewDir) / Dist;
        if (Dot <= BestDot)
            continue;
        FCheckResult Hit(1.f);
        PC->XLevel->SingleLineCheck(Hit, PC->Pawn, Point, Eye, 0x286, FVector(0.f, 0.f, 0.f));
        if (Hit.Actor)
            continue;
        Best = Target;
        BestDot = Dot;
        AimPoint = Point;
    }
    return Best;
}

void APlayerController::UpdateRotation(FLOAT DeltaTime, FLOAT MaxPitch)
{
    if (bInterpolating || (Pawn && Pawn->bInterpolating))
    {
        eventViewShake(DeltaTime);
        return;
    }
    const UBOOL bBased = Pawn && Pawn->Base && Pawn->AttachmentBone != NAME_None;
    DesiredRotation = bBased ? RelativeRotation : Rotation;
    const UBOOL bLimit = bBriefing;
    bSetTurnRot = 0;
    TurnTarget = nullptr;
    // pc (engine 0x103f2eb0): the xbox slows the view on enemies, markers, panels, charges and props by XTurnSlowdown and
    // XLookUpSlowdown. the pc does not, and its ini files leave both at 0, which would hold the view still.
    if (GPortAimAssist && AimingHelp && TargetType == 7)
    {
        // port: the host's slowdown over an enemy
        aTurn *= GPortAimAssist->Slowdown;
        aLookUp *= GPortAimAssist->Slowdown;
    }
    const UBOOL bSticksMoved = aTurn != 0.f || aLookUp != 0.f;
    DesiredRotation.Yaw = static_cast<INT>(aTurn * DeltaTime * 32.0 + DesiredRotation.Yaw);
    DesiredRotation.Pitch = static_cast<INT>(aLookUp * DeltaTime * 32.0 + DesiredRotation.Pitch);
    // port: while the player aims with the stick, the view drifts onto a visible enemy near the crosshair
    if (GPortAimAssist && GPortAimAssist->PullRate > 0.f && AimingHelp && bSticksMoved && Pawn && !bBased && !bLimit)
    {
        const FVector Eye(Pawn->Location.X, Pawn->Location.Y, Pawn->Location.Z + Pawn->EyeHeight);
        FVector AimPoint(0.f, 0.f, 0.f);
        const FLOAT MinDot = std::cos(GPortAimAssist->PullDegrees * (3.14159265f / 180.f));
        if (PortPullTarget(this, Eye, DesiredRotation.Vector(), MinDot, AimPoint))
        {
            const FRotator Want = (AimPoint - Eye).Rotation();
            const FLOAT Step = Min(GPortAimAssist->PullRate * DeltaTime, 1.f);
            DesiredRotation.Yaw += static_cast<INT>(static_cast<SWORD>(Want.Yaw - DesiredRotation.Yaw) * Step);
            DesiredRotation.Pitch += static_cast<INT>(static_cast<SWORD>(Want.Pitch - DesiredRotation.Pitch) * Step);
        }
    }
    if (bLimit)
    {
        if (DesiredRotation.Yaw > MaxPlayerYaw)
            DesiredRotation.Yaw = MaxPlayerYaw;
        else if (DesiredRotation.Yaw < MinPlayerYaw)
            DesiredRotation.Yaw = MinPlayerYaw;
        if (DesiredRotation.Pitch > MaxPlayerPitch)
            DesiredRotation.Pitch = MaxPlayerPitch;
        else if (DesiredRotation.Pitch < MinPlayerPitch)
            DesiredRotation.Pitch = MinPlayerPitch;
    }

    AWeapon* Gun = Pawn ? Pawn->Weapon : nullptr;
    if (Gun && Gun->bApplyKick)
    {
        // pc (engine 0x103f2eb0): without the xbox's XRecoilMultiplier
        const FRotator Kick(static_cast<INT>(Gun->RecoilVelocity.Pitch * 0.04f), static_cast<INT>(Gun->RecoilVelocity.Yaw * 0.04f),
            static_cast<INT>(Gun->RecoilVelocity.Roll * 0.04f));
        DesiredRotation.Pitch += Kick.Pitch;
        DesiredRotation.Yaw += Kick.Yaw;
        DesiredRotation.Roll += Kick.Roll;

        // the spring back towards the rotation the kick started from
        const FLOAT Spring = 0.f - Gun->RecoilConstant / Gun->Mass;
        const FRotator Pull(static_cast<INT>(static_cast<short>(Rotation.Pitch - Gun->InitRotation.Pitch) * Spring),
            static_cast<INT>(static_cast<short>(Rotation.Yaw - Gun->InitRotation.Yaw) * Spring), static_cast<INT>(Spring * 0.f));
        if (Pull.Pitch || Pull.Yaw || Pull.Roll)
        {
            Gun->RecoilVelocity.Pitch += static_cast<INT>(Pull.Pitch * DeltaTime);
            Gun->RecoilVelocity.Yaw += static_cast<INT>(Pull.Yaw * DeltaTime);
            Gun->RecoilVelocity.Roll += static_cast<INT>(Pull.Roll * DeltaTime);
            Gun->RecoilVelocity = Gun->RecoilVelocity * (1.f - Gun->RecoilDampening);
        }
        const FLOAT TurnInput = aTurn * DeltaTime * 32.f;
        const FLOAT LookInput = aLookUp * DeltaTime * 32.f;
        Gun->InitRotation.Yaw = static_cast<INT>(Gun->InitRotation.Yaw + TurnInput);
        Gun->InitRotation.Pitch = static_cast<INT>(Gun->InitRotation.Pitch + LookInput);
        // looking away by more than the limit ends the kick
        if (Gun->DisableRecoil < TurnInput || Gun->DisableRecoil < LookInput)
            Gun->bApplyKick = 0;
    }

    if (DesiredRotation.Pitch < -0x4000)
        DesiredRotation.Pitch = -0x4000;
    else if (DesiredRotation.Pitch >= 18000)
        DesiredRotation.Pitch = 18000;
    if (bBased)
    {
        RelativeRotation = DesiredRotation;
        const FVector Origin(0.f, 0.f, 0.f);
        DesiredRotation = (FRotationTranslationMatrix(DesiredRotation, Origin) * FRotationTranslationMatrix(Pawn->Rotation, Origin)).Rotator();
    }
    SetRotation(DesiredRotation);
    bRotateToDesired = 1;
    if (Pawn)
        Pawn->DesiredRotation = DesiredRotation;
    eventViewShake(DeltaTime);
    eventViewFlash(DeltaTime);
}

// 0x0002beb6
void APlayerController::execUpdateRotation(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(DeltaTime);
    P_GET_FLOAT(MaxPitch);
    P_FINISH;
    UpdateRotation(DeltaTime, MaxPitch);
}

// 0x000ff6c2. the pitch to look at while walking, from traces ahead for stairs. slow frames keep the current pitch.
void APlayerController::execFindStairRotation(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(DeltaTime);
    P_FINISH;
    if (!Pawn || 0.33 < static_cast<DOUBLE>(DeltaTime))
    {
        *static_cast<INT*>(Result) = Rotation.Pitch;
        return;
    }
    if (Rotation.Pitch > 0x8000)
        Rotation.Pitch = (Rotation.Pitch & 0xffff) - 0x10000;

    FCheckResult Hit(1.f);
    // the view without its pitch
    const FVector Dir = FRotator(0, Rotation.Yaw, Rotation.Roll).Vector();
    const FVector View(Pawn->Location.X, Pawn->Location.Y, Pawn->Location.Z + Pawn->BaseEyeHeight);
    FLOAT Height = Pawn->CollisionHeight + Pawn->BaseEyeHeight;
    const FVector Extent(Pawn->CollisionRadius, Pawn->CollisionRadius, 1.f);
    XLevel->SingleLineCheck(Hit, this, View + Dir * (Height * 2.f), View, 0x86, Extent);
    INT StairPitch = 0;
    const FLOAT Reach = Hit.Time * Height + Hit.Time * Height;
    if (Height * 0.8 < Reach)
    {
        const FLOAT Drop = Height * 3.f;
        const FVector Half = View + Dir * (Reach * 0.5f);
        XLevel->SingleLineCheck(Hit, this, FVector(Half.X, Half.Y, Half.Z - Drop), Half, 0x86, Extent);
        if (Hit.Time < 1.f)
        {
            const FLOAT HalfFloor = Drop * Hit.Time;
            const FVector Far = View + Dir * Reach;
            if (Height * 0.7f - 6.f <= HalfFloor)
            {
                if (Height * 0.7f + 6.f < HalfFloor)
                {
                    // the floor ahead falls away, if the way there is clear and it keeps falling
                    const FLOAT Scaled = static_cast<FLOAT>(Reach * 0.9);
                    FCheckResult Way(1.f);
                    XLevel->SingleLineCheck(Way, this, Pawn->Location + Dir * Scaled, Pawn->Location, 0x286, FVector(0.f, 0.f, 0.f));
                    if (Way.Time == 1.f)
                    {
                        XLevel->SingleLineCheck(Way, this, FVector(Far.X, Far.Y, Far.Z - Drop), Far, 0x86, Extent);
                        if (HalfFloor + 10.f < Drop * Way.Time)
                            StairPitch = -4000;
                    }
                }
            }
            else
            {
                XLevel->SingleLineCheck(Hit, this, FVector(Far.X, Far.Y, Far.Z - Drop), Far, 0x86, Extent);
                StairPitch = Rotation.Pitch;
                if (StairPitch < 1)
                    StairPitch = 0;
                if (Drop * Hit.Time < HalfFloor - 10.f)
                    StairPitch = 3600;
            }
        }
    }

    const INT Pitch = Rotation.Pitch;
    INT Diff = Pitch - StairPitch;
    if (Diff < 0)
        Diff = -Diff;
    INT NewPitch = Pitch;
    if (Diff >= 1 && Level->TimeSeconds - GroundPitchTime > 0.25f)
    {
        const FLOAT Rate = Diff < 1000 ? static_cast<FLOAT>(4000 / Diff) : 4.f;
        FLOAT Blend = Rate * DeltaTime;
        if (1.f <= Blend)
            Blend = 1.f;
        // cvtss2si on both builds: halves round to even
        NewPitch = appRound((1.f - Blend) * Pitch + static_cast<FLOAT>(StairPitch) * Blend);
    }
    else if (Diff < 10)
    {
        const INT AbsStair = StairPitch < 0 ? -StairPitch : StairPitch;
        if (AbsStair < 10)
            GroundPitchTime = Level->TimeSeconds;
    }
    *static_cast<INT*>(Result) = NewPitch;
}


// 0x000fd82c. server side: moves running ahead of the server's clock past the margin are refused, and the pawn stops.
void APlayerController::execCheckSpeedHack(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(NewDeltaTime);
    P_FINISH;
    *static_cast<UBOOL*>(Result) = 1;
    if (ServerTimeStamp <= 0.f || Level->MaxTimeMargin <= 0.f)
        return;
    const FLOAT Elapsed = Level->TimeSeconds - ServerTimeStamp;
    if (0.3f < Elapsed)
    {
        TimeMargin = 0.f;
        MaxTimeMargin = Level->MaxTimeMargin;
        return;
    }
    if (MaxTimeMargin < TimeMargin && MaxTimeMargin < 0.2f)
    {
        if (MaxTimeMargin == 0.f)
        {
            MaxTimeMargin = Level->MaxTimeMargin;
            return;
        }
        if (Pawn)
            Pawn->Velocity = FVector(0.f, 0.f, 0.f);
        TimeMargin -= Elapsed * 0.5f;
        MaxTimeMargin = MaxTimeMargin <= TimeMargin ? 0.1f : Level->MaxTimeMargin;
        *static_cast<UBOOL*>(Result) = 0;
        return;
    }
    Level->TimeMarginSlack = 1.f;
    if (!(Level->MinTimeMargin <= TimeMargin))
    {
        TimeMargin = Level->MinTimeMargin * 0.7f;
    }
    else
    {
        FLOAT Margin = NewDeltaTime + TimeMargin;
        if (TimeMargin < -0.3f)
        {
            TimeMargin = Margin - Elapsed - 0.002f;
        }
        else
        {
            Margin -= Elapsed * Level->TimeMarginSlack;
            TimeMargin = Margin;
            if (0.f < Margin)
                TimeMargin = Margin - 0.002f;
        }
    }
    if (Level->TimeSeconds == ServerTimeStamp)
        return;
    MaxTimeMargin = MaxTimeMargin < TimeMargin ? 0.1f : Level->MaxTimeMargin;
}

// 0x00112d22
void AActor::execMoveSmooth(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, Delta);
    P_FINISH;
    bJustTeleported = 0;
    *static_cast<UBOOL*>(Result) = moveSmooth(Delta);
}

// 0x00103bc4
void AActor::execGetURLMap(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<FString*>(Result) = Cast<UGameEngine>(XLevel->Engine)->LastURL.Map;
}

// 0x00240c94, a stub on the xbox shared with other natives.
void AActor::execDebugClock(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
}

// 0x00240c94
void AActor::execDebugUnclock(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
}

// 0x000c5658
void UParticleEmitter::execSpawnParticle(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Amount);
    P_FINISH;
    // port: the worker's update reads and clears the count
    PortJoinParticlesFor(Owner);
    DeferredParticles += Amount;
}

// 0x000fc8e4
void AGameStats::execGetMapFileName(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<FString*>(Result) = XLevel->URL.Map;
}

void APawn::Crouch(UBOOL bClientSimulation)
{
    if (CollisionHeight == CrouchHeight && CollisionRadius == CrouchRadius)
        return;
    const FVector OldPrePivot = static_cast<AActor*>(GetClass()->GetDefaultObject())->PrePivot;
    const FLOAT OldHeight = CollisionHeight;
    const FLOAT OldRadius = CollisionRadius;
    SetCollisionSize(CrouchRadius, CrouchHeight);
    const FLOAT HeightAdjust = OldHeight - CrouchHeight;
    if (!bClientSimulation && (OldRadius < CrouchRadius || OldHeight < CrouchHeight))
    {
        FMemMark Mark(GMem);
        UBOOL bBlocked = 0;
        const FVector Test(Location.X, Location.Y, Location.Z - HeightAdjust);
        for (FCheckResult* Link = XLevel->Hash->ActorEncroachmentCheck(GMem, this, Test, Rotation, 0x13, 0); Link; Link = Link->GetNext())
            if (Link->Actor != this && IsBlockedBy(Link->Actor))
            {
                bBlocked = 1;
                break;
            }
        Mark.Pop();
        if (bBlocked)
        {
            PrePivot = OldPrePivot;
            SetCollisionSize(OldRadius, OldHeight);
            return;
        }
    }
    const FVector Lowered(Location.X, Location.Y, Location.Z - HeightAdjust);
    XLevel->FarMoveActor(this, Lowered, bClientSimulation, 0, 1);
    if (!bClientSimulation)
    {
        bNetDirty = 1;
        bIsCrouched = 1;
        PrePivot = FVector(OldPrePivot.X, OldPrePivot.Y, OldPrePivot.Z + HeightAdjust);
        eventStartCrouch(HeightAdjust);
    }
}

// 0x000f061d
void APawn::execForceCrouch(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    Crouch(0);
}

// 0x000fc958. the name's backslashes and dots become underscores.
void AFileLog::execOpenLog(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(LogName);
    P_FINISH;
    for (INT i = 0; i < LogName.Len(); i++)
        if ((*LogName)[i] == '\\' || (*LogName)[i] == '.')
            const_cast<TCHAR*>(*LogName)[i] = '_';
    LogName += TEXT(".txt");
    LogFileName = LogName;
    GLog->Logf(TEXT("Opening user log %s"), *LogFileName);
    LogAr = GFileManager->CreateFileWriter(*LogFileName, 0x14, GLogDetail);
}

// 0x000fc91d
void AFileLog::execCloseLog(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    delete LogAr;
    LogAr = nullptr;
}

// 0x000fca69. the xbox writes through a 1024 byte stack buffer with no length check, and no check that the log is open.
// both builds copy the line to ansi on the way, and a character above 0x7f becomes 0x7f.
void AFileLog::execLogf(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(LogString);
    P_FINISH;
    FString Line = LogString + TEXT("\r\n");
    for (INT i = 0; i < Line.Len(); i++)
        if ((BYTE)(*Line)[i] > 0x7f)
            const_cast<TCHAR*>(*Line)[i] = 0x7f;
    LogAr->Serialize(const_cast<TCHAR*>(*Line), Line.Len());
}

// 0x000e4758
void AGameInfo::execPreServerTravel(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (XLevel->NetDriver)
        XLevel->NetDriver->PreServerTravel();
    *static_cast<UBOOL*>(Result) = 1;
}

// 0x00103ec7. a url for travel, from the current one without its player and session options. Skin goes twice on the xbox.
void AActor::execExpandRelativeURL(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(URL);
    P_FINISH;
    FURL Expanded(&Cast<UGameEngine>(XLevel->Engine)->LastURL, *URL, TRAVEL_Relative);
    static const TCHAR* const Dropped[] = {TEXT("Listen"), TEXT("DedicatedServer"), TEXT("Name"), TEXT("Class"), TEXT("Character"), TEXT("Team"),
        TEXT("VoiceMask"), TEXT("Skin"), TEXT("Face"), TEXT("Skin"), TEXT("Restart"), TEXT("Mutators")};
    for (const TCHAR* Key : Dropped)
        Expanded.RemoveOption(Key);
    *static_cast<FString*>(Result) = Expanded.String(0);
}

// 0x00104009
void AActor::execRemoveURLOption(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(URL);
    P_GET_STR(Option);
    P_FINISH;
    FURL Parsed(*URL);
    Parsed.RemoveOption(*Option);
    *static_cast<FString*>(Result) = Parsed.String(0);
}

INT APawn::calcMoveFlags() const
{
    return bCanWalk | (bCanFly << 1) | (bCanSwim << 2) | (bCanJump << 3) | (Controller->bCanOpenDoors << 4)
        | (Controller->bCanDoSpecial << 5) | (bCanClimbLadders << 6) | 256 | (Controller->bIsPlayer << 9) | (bCanPerch << 11);
}

void AController::MoveToActor(AActor* Target, FLOAT Offset, UBOOL bWalk)
{
    Pawn->MaximumDesiredSpeed = 1e10f;
    Pawn->NextAvoidanceTime = 0.f;
    if (bWalk != Pawn->bIsWalking)
        Pawn->eventSetWalking(bWalk);
    const FVector Dir = Target->Location - Pawn->Location;
    MoveTarget = Target;
    if (Target->IsA(APawn::StaticClass()))
        MoveTimer = 1.2f;
    else
        Pawn->setMoveTimer(Dir.Size());
    Destination = MoveTarget->Location;
    // pc (engine 0x103f5900): bAdvancedTactics, not bPreparingMove, so a pawn waiting for a door or lift keeps waiting
    bAdjusting = 0;
    bAdvancedTactics = 0;
    AdjustLoc = Destination;
    if (ANavigationPoint* Nav = Cast<ANavigationPoint>(Target))
    {
        if (Nav->bSpecialMove)
            Nav->eventSuggestMovePreparation(Pawn);
        if (UReachSpec* Link = Pawn->CurrentLink)
        {
            const FLOAT Radius = static_cast<FLOAT>(static_cast<INT>(Pawn->CollisionRadius));
            const FLOAT Height = static_cast<FLOAT>(static_cast<INT>(Pawn->CollisionHeight));
            const INT MoveFlags = Pawn->calcMoveFlags();
            if (Link->Start->CollisionRadius < Radius || Link->End->CollisionRadius < Radius
                || Link->Start->CollisionHeight < Height || Link->End->CollisionHeight < Height
                || (Link->reachFlags & MoveFlags) != Link->reachFlags)
                eventPrepareForMove(Nav, Link);
        }
    }
    Pawn->DestinationOffset = Offset;
}

// 0x000f398f
UBOOL AScout::findStart(const FVector& Start)
{
    if (!XLevel->FarMoveActor(this, Start, 0, 0, 0))
        return 0;
    const FVector Down(0.f, 0.f, -100.f);
    FCheckResult Hit(1.f);
    INT Tries = 0;
    do
    {
        XLevel->MoveActor(this, Down, Rotation, Hit, 1, 1);
        if (Hit.Time < 1.f && Hit.Normal.Z < 0.7)
        {
            // too steep to stand on: slide down along it
            FVector Delta = (Down - Hit.Normal * (Down | Hit.Normal)) * (1.f - Hit.Time);
            const FVector OldHitNormal = Hit.Normal;
            if ((Delta | Down) >= 0.f)
            {
                XLevel->MoveActor(this, Delta, Rotation, Hit, 1, 1);
                if (Hit.Time < 1.f && Hit.Normal.Z < 0.7)
                {
                    TwoWallAdjust(Down.SafeNormal(), Delta, Hit.Normal, OldHitNormal, Hit.Time);
                    XLevel->MoveActor(this, Delta, Rotation, Hit, 1, 1);
                }
            }
        }
        if (++Tries > 9)
        {
            GLog->Logf(NAME_DevPath, TEXT("No valid start found"));
            return 0;
        }
    } while (Hit.Normal.Z < 0.7);
    return 1;
}

// 0x000f664e. closed doors get out of the path builder's way.
void ADoor::PrePath()
{
    if (bBlockedWhenClosed)
        bBlocked = bInitiallyClosed;
    for (AMover* Mover = MyDoor; Mover; Mover = Mover->Follower)
    {
        if (Mover->bBlockActors && Mover->bCollideActors)
        {
            Mover->SetCollision(0, Mover->bBlockActors, Mover->bBlockPlayers);
            bTempNoCollide = 1;
        }
    }
}

// 0x000f6722
void ADoor::PostPath()
{
    if (bTempNoCollide)
    {
        for (AMover* Mover = MyDoor; Mover; Mover = Mover->Follower)
            Mover->SetCollision(1, Mover->bBlockActors, Mover->bBlockPlayers);
    }
    bTempNoCollide = 0;
}

// 0x000f66ae
void ABlockedPath::PrePath()
{
    if (MyBlocker && MyBlocker->bBlockActors && MyBlocker->bCollideActors)
    {
        MyBlocker->SetCollision(0, MyBlocker->bBlockActors, MyBlocker->bBlockPlayers);
        bTempNoCollide = 1;
    }
}

// 0x000f66e8
void ABlockedPath::PostPath()
{
    if (bTempNoCollide && MyBlocker)
    {
        MyBlocker->SetCollision(1, MyBlocker->bBlockActors, MyBlocker->bBlockPlayers);
        bTempNoCollide = 0;
    }
}

// 0x000f69c4. CT's name.
UReachSpec* ANavigationPoint::GetReachSpecTo(ANavigationPoint* Nav)
{
    for (INT i = 0; i < PathList.Num(); i++)
    {
        if (PathList[i]->End == Nav)
            return PathList[i];
    }
    return nullptr;
}

// 0x000eda94. CT's name.
UBOOL APawn::HurtByVolume(AActor* P)
{
    for (INT i = 0; i < P->Touching.Num(); i++)
    {
        APhysicsVolume* Volume = Cast<APhysicsVolume>(P->Touching[i]);
        if (Volume && Volume->bPainCausing && 0.f < Volume->DamagePerSec)
            return 1;
    }
    return 0;
}

// 0x001431fc. CT's name.
UBOOL APawn::ValidAnchor()
{
    if (Anchor && !Anchor->bBlocked && ReachedDestination(Anchor->Location - Location, Anchor))
    {
        LastValidAnchorTime = Level->TimeSeconds;
        LastAnchor = Anchor;
        return 1;
    }
    return 0;
}

// 0x000ec06c. CT's name. only nav points need more than touching.
APawn::ETestMoveResult APawn::HitGoal(AActor* GoalActor)
{
    return GoalActor->IsA(ANavigationPoint::StaticClass()) ? TESTMOVE_Stopped : TESTMOVE_HitGoal;
}

// 0x000ec08d. CT's name. steps over what it hits, and reports a drop with nothing to land on.
APawn::ETestMoveResult APawn::walkMove(FVector Delta, FCheckResult& Hit, AActor* GoalActor, FLOAT threshold)
{
    Delta.Z = 0.f;
    const FVector StartLocation = Location;
    const FLOAT GravDir = CurrentPhysicsVolume->Gravity.Z > 0.f ? 1.f : -1.f;
    const FVector Down(0.f, 0.f, GravDir * 35.f);

    XLevel->MoveActor(this, Delta, Rotation, Hit, 1, 1, 0, 0, 0);
    if (GoalActor && Hit.Actor == GoalActor)
        return HitGoal(GoalActor);

    const FVector StepLocation = Location;
    if (Hit.Time < 1.f)
    {
        const FLOAT Rest = 1.f - Hit.Time;
        Delta = FVector(Delta.X * Rest, Delta.Y * Rest, Rest * Delta.Z);
        XLevel->MoveActor(this, Down * -1.f, Rotation, Hit, 1, 1, 0, 0, 0);
        XLevel->MoveActor(this, Delta, Rotation, Hit, 1, 1, 0, 0, 0);
        if (GoalActor && Hit.Actor == GoalActor)
            return HitGoal(GoalActor);
        XLevel->MoveActor(this, Down, Rotation, Hit, 1, 1, 0, 0, 0);
        if (Hit.Time < 1.f && Hit.Normal.Z < 0.7)
        {
            XLevel->FarMoveActor(this, StepLocation, 1, 1, 0);
            return TESTMOVE_Stopped;
        }
    }

    const FVector BeforeDrop = Location;
    XLevel->MoveActor(this, FVector(0.f, 0.f, GravDir * 37.f), Rotation, Hit, 1, 1, 0, 0, 0);
    if (Hit.Time == 1.f || Hit.Normal.Z < 0.7)
    {
        XLevel->FarMoveActor(this, BeforeDrop, 1, 1, 0);
        return TESTMOVE_Fell;
    }
    if (GoalActor && Hit.Actor == GoalActor)
        return HitGoal(GoalActor);
    return (Location - StartLocation).SizeSquared() < threshold * threshold ? TESTMOVE_Stopped : TESTMOVE_Moved;
}

// 0x000ec379. CT's name.
APawn::ETestMoveResult APawn::flyMove(FVector Delta, AActor* GoalActor, FLOAT threshold)
{
    const FVector StartLocation = Location;
    const FVector Up(-0.f, -0.f, 35.f);
    FCheckResult Hit(1.f);
    XLevel->MoveActor(this, Delta, Rotation, Hit, 1, 1, 0, 0, 0);
    if (GoalActor && Hit.Actor == GoalActor)
        return HitGoal(GoalActor);
    if (Hit.Time < 1.f)
    {
        const FLOAT Rest = 1.f - Hit.Time;
        Delta = Delta * Rest;
        XLevel->MoveActor(this, Up, Rotation, Hit, 1, 1, 0, 0, 0);
        XLevel->MoveActor(this, Delta, Rotation, Hit, 1, 1, 0, 0, 0);
        if (GoalActor && Hit.Actor == GoalActor)
            return HitGoal(GoalActor);
    }
    return threshold * threshold <= (Location - StartLocation).SizeSquared() ? TESTMOVE_Moved : TESTMOVE_Stopped;
}

// 0x000ec52f. CT's name. leaving the water stops the test at the surface.
APawn::ETestMoveResult APawn::swimMove(FVector Delta, AActor* GoalActor, FLOAT threshold)
{
    const FVector StartLocation = Location;
    const FVector Up(-0.f, -0.f, 35.f);
    FCheckResult Hit(1.f);
    XLevel->MoveActor(this, Delta, Rotation, Hit, 1, 1, 0, 0, 0);
    if (GoalActor && Hit.Actor == GoalActor)
        return HitGoal(GoalActor);
    if (!CurrentPhysicsVolume->bWaterVolume)
    {
        const FVector WaterLine = findWaterLine(StartLocation, Location);
        if (WaterLine != Location)
            XLevel->MoveActor(this, WaterLine - Location, Rotation, Hit, 1, 1, 0, 0, 0);
        return TESTMOVE_Stopped;
    }
    if (Hit.Time < 1.f)
    {
        const FLOAT Rest = 1.f - Hit.Time;
        Delta = Delta * Rest;
        XLevel->MoveActor(this, Up, Rotation, Hit, 1, 1, 0, 0, 0);
        XLevel->MoveActor(this, Delta, Rotation, Hit, 1, 1, 0, 0, 0);
        if (GoalActor && Hit.Actor == GoalActor)
            return HitGoal(GoalActor);
    }
    return threshold * threshold <= (Location - StartLocation).SizeSquared() ? TESTMOVE_Moved : TESTMOVE_Stopped;
}

// 0x000eebf7. CT's name.
APawn::ETestMoveResult APawn::FindJumpUp(FVector Delta)
{
    const FVector StartLocation = Location;
    FCheckResult Hit(1.f);
    XLevel->MoveActor(this, FVector(0.f, 0.f, 61.f), Rotation, Hit, 1, 1, 0, 0, 0);
    ETestMoveResult Result = walkMove(Delta, Hit, nullptr, 4.1f);
    FVector Reference(StartLocation.X, StartLocation.Y, Location.Z);
    if (Result == TESTMOVE_Stopped)
    {
        XLevel->FarMoveActor(this, Reference, 1, 1, 0);
    }
    else
    {
        XLevel->MoveActor(this, FVector(0.f, 0.f, -96.f), Rotation, Hit, 1, 1, 0, 0);
        // faithful: the z term is the new height less itself
        if ((Reference.Y - Location.Y) * (Reference.Y - Location.Y) + (Reference.X - Location.X) * (Reference.X - Location.X) < 16.81f)
            Result = TESTMOVE_Stopped;
    }
    return Result;
}

// 0x000ef0fa. CT's name.
FVector APawn::SuggestJumpVelocity(FVector Dest, FLOAT XYSpeed, FLOAT BaseZSpeed)
{
    const FVector Flight = Dest - Location;
    const FLOAT DistXY = appSqrt(Flight.Y * Flight.Y + Flight.X * Flight.X);
    const FLOAT GravZ = CurrentPhysicsVolume->Gravity.Z * 0.5f;
    if (DistXY == 0.f)
        return FVector(0.f, 0.f, JumpZ <= BaseZSpeed ? BaseZSpeed : JumpZ);

    const FLOAT Inverse = 1.f / DistXY;
    FLOAT ZSpeed;
    if (CurrentPhysicsVolume->Gravity.Z < 0.f)
    {
        const FLOAT Time = DistXY / GroundSpeed;
        const FLOAT Needed = Flight.Z / Time - Time * GravZ;
        ZSpeed = BaseZSpeed;
        if (BaseZSpeed < Needed)
        {
            ZSpeed = JumpZ * 0.5f + BaseZSpeed;
            if (ZSpeed < Needed)
                ZSpeed = JumpZ + BaseZSpeed;
        }
        const FLOAT Discriminant = ZSpeed * ZSpeed + Flight.Z * GravZ * 4.f;
        if (0.f <= Discriminant)
        {
            const FLOAT Root = Discriminant != 0.f ? appSqrt(Discriminant) : 0.f;
            XYSpeed = DistXY / ((ZSpeed * -1.f - Root) / (GravZ * 2.f));
            if (GroundSpeed <= XYSpeed)
                XYSpeed = GroundSpeed;
        }
    }
    else
    {
        ZSpeed = GroundSpeed * Inverse * 0.f;
        XYSpeed = GroundSpeed;
    }
    return FVector(XYSpeed * Inverse * Flight.X, Flight.Y * Inverse * XYSpeed, ZSpeed);
}

// 0x000ee730. CT's name. true when a jump at this velocity ends somewhere else.
UBOOL APawn::jumpLanding(FVector TestVel, UBOOL bMoveActor)
{
    const FVector StartLocation = Location;
    UBOOL bDone = 0;
    INT Iterations = 0;
    FVector Vel = TestVel;
    do
    {
        APhysicsVolume* Volume = CurrentPhysicsVolume;
        const FLOAT Friction = Volume->bWaterVolume ? Volume->FluidFriction : 0.f;
        const FLOAT Keep = 1.f - Friction * 0.1f;
        Vel = FVector(Vel.X * Keep + Volume->Gravity.X * 0.1f, Vel.Y * Keep + Volume->Gravity.Y * 0.1f, Keep * Vel.Z + Volume->Gravity.Z * 0.1f);
        const FVector Adjusted = (Volume->ZoneVelocity + Vel) * 0.1f;

        FCheckResult Hit(1.f);
        XLevel->MoveActor(this, Adjusted, Rotation, Hit, 1, 1, 0, 0, 0);

        if (CurrentPhysicsVolume->bWaterVolume)
        {
            bDone = 1;
        }
        else if (MaxFallSpeed * -1.f <= Vel.Z)
        {
            if (Hit.Time < 1.f)
            {
                if (0.7 <= Hit.Normal.Z)
                {
                    bDone = 1;
                }
                else
                {
                    const FVector OldHitNormal = Hit.Normal;
                    const FLOAT Dot = Hit.Normal | Adjusted;
                    const FLOAT Rest = 1.f - Hit.Time;
                    FVector Slide = (Adjusted - Hit.Normal * Dot) * Rest;
                    if (0.f <= (Slide | Adjusted))
                    {
                        XLevel->MoveActor(this, Slide, Rotation, Hit, 1, 1, 0, 0, 0);
                        if (Hit.Time < 1.f)
                        {
                            if (0.7 <= Hit.Normal.Z)
                                bDone = 1;
                            FVector Desired = Adjusted;
                            const FLOAT AdjustedSquared = Adjusted.SizeSquared();
                            if (AdjustedSquared != 0.f)
                                Desired = Adjusted * (1.f / appSqrt(AdjustedSquared));
                            TwoWallAdjust(Desired, Slide, Hit.Normal, OldHitNormal, Hit.Time);
                            XLevel->MoveActor(this, Slide, Rotation, Hit, 1, 1, 0, 0, 0);
                            if (0.7 <= Hit.Normal.Z)
                                bDone = 1;
                        }
                    }
                }
            }
        }
        else
        {
            bDone = 1;
            XLevel->FarMoveActor(this, StartLocation, 1, 1, 0);
        }

        Iterations++;
        if (Region.ZoneNumber == 0 || Iterations > 35)
        {
            XLevel->FarMoveActor(this, StartLocation, 1, 1, 0);
            bDone = 1;
        }
    } while (!bDone);

    if (AScout* Scout = Cast<AScout>(this))
    {
        const FLOAT Landing = Vel.Z * -1.f;
        Scout->MaxLandingVelocity = Scout->MaxLandingVelocity < Landing ? Landing : Scout->MaxLandingVelocity;
    }
    const FVector Landed = Location;
    if (!bMoveActor)
        XLevel->FarMoveActor(this, StartLocation, 1, 1, 0);
    return Landed != StartLocation;
}

// 0x000ef3b4. CT's name. whether a jump gets closer to Dest.
UBOOL APawn::FindBestJump(FVector Dest)
{
    const FVector Start = Location;
    const FVector Velocity2 = SuggestJumpVelocity(Dest, GroundSpeed, 0.f);
    if (jumpLanding(Velocity2, 1) && !HurtByVolume(this) && (bCanSwim || !CurrentPhysicsVolume->bWaterVolume))
    {
        const FLOAT Before = (Dest.Y - Start.Y) * (Dest.Y - Start.Y) + (Dest.X - Start.X) * (Dest.X - Start.X);
        const FLOAT After = (Dest.Y - Location.Y) * (Dest.Y - Location.Y) + (Dest.X - Location.X) * (Dest.X - Location.X);
        const FLOAT BeforeDist = Before != 0.f ? appSqrt(Before) : 0.f;
        const FLOAT AfterDist = After != 0.f ? appSqrt(After) : 0.f;
        if (0.f < BeforeDist - AfterDist)
            return 1;
    }
    return 0;
}

// the warp zone test the reach functions share when they fail
static UBOOL ReachedWarpZone(const APawn* Pawn, AActor* GoalActor)
{
    AWarpZoneMarker* Marker = GoalActor ? Cast<AWarpZoneMarker>(GoalActor) : nullptr;
    return Marker && Pawn->Region.Zone == Marker->markedWarpZone;
}

// 0x000f149a. CT's name.
INT APawn::walkReachable(const FVector& Dest, INT reachFlags, AActor* GoalActor)
{
    reachFlags |= 1;
    const FVector OriginalPos = Location;
    const FVector SavedVelocity = Velocity;
    INT Success = 0;
    FLOAT StepSize = bCanJump ? 128.f : 12.f;
    if (StepSize < CollisionRadius)
        StepSize = CollisionRadius;
    if (GoalActor && GoalActor->IsA(APerch::StaticClass()))
        return 0;

    FCheckResult Hit(1.f);
    const FLOAT StepSquared = StepSize * StepSize;
    INT Iterations = 100;
    INT Result;
    do
    {
        FVector Delta = Dest - Location;
        if (ReachedDestination(Delta, GoalActor))
        {
            Success = 1;
            break;
        }
        Delta.Z = 0.f;
        FLOAT Threshold = 8.f;
        if (StepSquared <= Delta.Y * Delta.Y + Delta.X * Delta.X)
        {
            FVector Direction(Delta.X, Delta.Y, 0.f);
            const FLOAT DeltaSquared = Delta.Y * Delta.Y + 0.f + Delta.X * Delta.X;
            if (DeltaSquared != 0.f)
                Direction = Direction * (1.f / appSqrt(DeltaSquared));
            Delta = Direction * StepSize;
            Threshold = 4.1f;
        }
        Result = walkMove(Delta, Hit, GoalActor, Threshold);
        if (Result != TESTMOVE_Moved)
        {
            if (Result == TESTMOVE_HitGoal)
            {
                Result = 0;
                Success = 1;
            }
            else if (Region.ZoneNumber == 0)
            {
                GLog->Logf(TEXT("Walked out of world!!!"));
                Result = 0;
                Success = 0;
            }
            else if (bCanFly)
            {
                Result = 0;
                reachFlags = flyReachable(Dest, reachFlags, GoalActor);
                Success = reachFlags;
            }
            else if (bCanJump)
            {
                reachFlags |= 8;
                if (Result == TESTMOVE_Fell)
                {
                    FVector JumpDest = Dest;
                    // pc (engine 0x10488170): a jump with no goal actor aims at Dest itself. the xbox reads the goal's height regardless.
                    if (GoalActor)
                        JumpDest.Z = (Dest.Z - GoalActor->CollisionHeight) + CollisionHeight;
                    Result = FindBestJump(JumpDest);
                }
                else if (Result == TESTMOVE_Stopped)
                {
                    Result = FindJumpUp(Delta);
                    if (Result == TESTMOVE_HitGoal)
                    {
                        Result = 0;
                        Success = 1;
                    }
                }
            }
            else if (Result == TESTMOVE_Fell && 35.0 < static_cast<DOUBLE>(StepSize))
            {
                Result = TESTMOVE_Moved;
                StepSize = 35.f;
            }
        }
        if (HurtByVolume(this))
        {
            Result = 0;
            Success = 0;
        }
        else if (CurrentPhysicsVolume->bWaterVolume)
        {
            Result = 0;
            if (bCanSwim)
            {
                reachFlags = swimReachable(Dest, reachFlags, GoalActor);
                Success = reachFlags;
            }
        }
        if (--Iterations < 0)
            Result = 0;
    } while (Result == TESTMOVE_Moved);

    if (!Success)
        Success = ReachedWarpZone(this, GoalActor);

    XLevel->FarMoveActor(this, OriginalPos, 1, 1, 0);
    Velocity = SavedVelocity;
    return Success ? reachFlags : 0;
}

// 0x000f11ce. CT's name.
INT APawn::flyReachable(const FVector& Dest, INT reachFlags, AActor* GoalActor)
{
    reachFlags |= 2;
    const FVector OriginalPos = Location;
    const FVector SavedVelocity = Velocity;
    INT Success = 0;
    FLOAT StepSize = 200.f < CollisionRadius ? CollisionRadius : 200.f;
    const FLOAT StepSquared = StepSize * StepSize;
    INT Iterations = 100;
    INT Result;
    do
    {
        const FVector Delta = Dest - Location;
        if (ReachedDestination(Delta, GoalActor))
        {
            Result = 0;
            Success = 1;
        }
        else
        {
            if (StepSquared <= Delta.Z * Delta.Z + Delta.Y * Delta.Y + Delta.X * Delta.X)
            {
                FVector Direction = Delta;
                const FLOAT DeltaSquared = Delta.Z * Delta.Z + Delta.Y * Delta.Y + Delta.X * Delta.X;
                if (DeltaSquared != 0.f)
                    Direction = Delta * (1.f / appSqrt(DeltaSquared));
                Result = flyMove(Direction * StepSize, GoalActor, 4.1f);
            }
            else
            {
                Result = flyMove(Delta, GoalActor, 8.f);
            }
            if (Result == TESTMOVE_HitGoal)
            {
                Result = 0;
                Success = 1;
            }
            if (Result != 0 && CurrentPhysicsVolume->bWaterVolume)
            {
                Result = 0;
                if (bCanSwim && !HurtByVolume(this))
                {
                    reachFlags = swimReachable(Dest, reachFlags, GoalActor);
                    Success = reachFlags;
                }
            }
        }
        if (--Iterations < 0)
            Result = 0;
    } while (Result != 0);

    if (!Success)
        Success = ReachedWarpZone(this, GoalActor);
    XLevel->FarMoveActor(this, OriginalPos, 1, 1, 0);
    Velocity = SavedVelocity;
    return Success ? reachFlags : 0;
}

// 0x000ee359. CT's name.
INT APawn::swimReachable(const FVector& Dest, INT reachFlags, AActor* GoalActor)
{
    reachFlags |= 4;
    INT Success = 0;
    const FVector OriginalPos = Location;
    const FVector SavedVelocity = Velocity;
    FLOAT StepSize = 200.f < CollisionRadius ? CollisionRadius : 200.f;
    const FLOAT StepSquared = StepSize * StepSize;
    INT Iterations = 100;
    INT Result;
    do
    {
        const FVector Delta = Dest - Location;
        if (ReachedDestination(Delta, GoalActor))
        {
            Result = 0;
            Success = 1;
        }
        else
        {
            if (StepSquared <= Delta.Z * Delta.Z + Delta.Y * Delta.Y + Delta.X * Delta.X)
            {
                FVector Direction = Delta;
                const FLOAT DeltaSquared = Delta.Z * Delta.Z + Delta.Y * Delta.Y + Delta.X * Delta.X;
                if (DeltaSquared != 0.f)
                    Direction = Delta * (1.f / appSqrt(DeltaSquared));
                Result = swimMove(Direction * StepSize, GoalActor, 4.1f);
            }
            else
            {
                Result = swimMove(Delta, GoalActor, 8.f);
            }
            if (Result == TESTMOVE_HitGoal)
            {
                Result = 0;
                Success = 1;
            }
            if (!CurrentPhysicsVolume->bWaterVolume)
            {
                Result = 0;
                if (bCanFly)
                {
                    reachFlags = flyReachable(Dest, reachFlags, GoalActor);
                    Success = reachFlags;
                }
                else if (bCanWalk && Dest.Z < Location.Z + 100.f + 35.f)
                {
                    // room to climb out above the surface
                    FLOAT Height = CollisionHeight + 35.f;
                    if (Height < Dest.Z - Location.Z)
                        Height = Dest.Z - Location.Z;
                    FCheckResult Hit(1.f);
                    XLevel->MoveActor(this, FVector(0.f, 0.f, Height), Rotation, Hit, 1, 1, 0, 0, 0);
                    if (Hit.Time == 1.f)
                    {
                        // faithful: the exit is tested with the flying function
                        Success = flyReachable(Dest, reachFlags, GoalActor);
                        reachFlags = 1;
                    }
                }
            }
            else if (HurtByVolume(this))
            {
                Result = 0;
                Success = 0;
            }
        }
        if (--Iterations < 0)
            Result = 0;
    } while (Result != 0);

    if (!Success && GoalActor)
        Success = ReachedWarpZone(this, GoalActor);
    XLevel->FarMoveActor(this, OriginalPos, 1, 1, 0);
    Velocity = SavedVelocity;
    return Success ? reachFlags : 0;
}

// 0x000f19fe. CT's name. a crouching pawn fits where a standing one would not.
INT APawn::Reachable(FVector Dest, AActor* GoalActor)
{
    INT Result = 0;
    UBOOL bCrouched = 0;
    if (bCanCrouch && !bIsCrouched)
    {
        bCrouched = 1;
        Crouch(1);
    }
    if (CurrentPhysicsVolume->bWaterVolume)
    {
        Result = swimReachable(Dest, 0, GoalActor);
    }
    else if (Physics == 1 || Physics == 3 || Physics == 11 || Physics == 2)
    {
        Result = walkReachable(Dest, 0, GoalActor);
    }
    else if (Physics == 4)
    {
        Result = flyReachable(Dest, 0, GoalActor);
    }
    if (bCrouched)
        UnCrouch(1);
    return Result;
}

// 0x000f203d. CT's name.
INT APawn::pointReachable(FVector Dest, INT bKnowVisible)
{
    if (!((Dest.Y - Location.Y) * (Dest.Y - Location.Y) + (Dest.X - Location.X) * (Dest.X - Location.X) <= 1440000.f))
        return 0;
    if (!bKnowVisible)
    {
        FCheckResult Hit(1.f);
        const FVector Eye(Location.X, Location.Y, BaseEyeHeight + Location.Z);
        XLevel->SingleLineCheck(Hit, this, Dest, Eye, 0x286, FVector(0.f, 0.f, 0.f));
        if (Hit.Actor)
            return 0;
    }
    const FVector Start = Location;
    FVector Target = Dest;
    if (XLevel->FarMoveActor(this, Dest, 1, 0, 0))
    {
        XLevel->FarMoveActor(this, Start, 1, 1, 0);
        Target = Location;
    }
    return Reachable(Target, nullptr);
}

// 0x000f1a98. CT's name.
INT APawn::actorReachable(AActor* Goal, UBOOL bKnowVisible, UBOOL bNoAnchorCheck)
{
    if (!Goal || Goal->bDeleteMe)
        return 0;
    if (Goal->Physics == 4 && !bCanFly)
        return 0;

    AActor* Original = nullptr;
    if (APickup* Pickup = Cast<APickup>(Goal))
    {
        if (Pickup->GetAnchor())
        {
            Original = Goal;
            Goal = Pickup->GetAnchor();
        }
    }

    if (ANavigationPoint* Nav = Goal ? Cast<ANavigationPoint>(Goal) : nullptr)
    {
        const FVector Dir = Goal->Location - Location;
        if (!bNoAnchorCheck)
        {
            if (ReachedDestination(Dir, Nav))
            {
                Anchor = Nav;
                return 1;
            }
            if (ValidAnchor())
            {
                UReachSpec* Spec = Anchor->GetReachSpecTo(Nav);
                if (!Spec
                    || Spec->Start->CollisionRadius < static_cast<FLOAT>(static_cast<INT>(CollisionRadius))
                    || Spec->End->CollisionRadius < static_cast<FLOAT>(static_cast<INT>(CollisionRadius))
                    || Spec->Start->CollisionHeight < static_cast<FLOAT>(static_cast<INT>(CollisionHeight))
                    || Spec->End->CollisionHeight < static_cast<FLOAT>(static_cast<INT>(CollisionHeight)))
                    return 0;
                return (calcMoveFlags() & Spec->reachFlags) == Spec->reachFlags;
            }
        }
        if (720000.f < (Dir | Dir))
            return 0;
    }

    if (Original)
        Goal = Original;

    const FLOAT DistSquared = (Goal->Location.Z - Location.Z) * (Goal->Location.Z - Location.Z)
        + (Goal->Location.Y - Location.Y) * (Goal->Location.Y - Location.Y)
        + (Goal->Location.X - Location.X) * (Goal->Location.X - Location.X);
    if (!(DistSquared <= 1440000.f) || HurtByVolume(Goal))
        return 0;
    if (!((Goal->CurrentPhysicsVolume && Goal->CurrentPhysicsVolume->bWaterVolume) ? bCanSwim : (bCanFly || bCanWalk)))
        return 0;

    if (!bKnowVisible)
    {
        FCheckResult Hit(1.f);
        const FVector Eye(Location.X, Location.Y, BaseEyeHeight + Location.Z);
        XLevel->SingleLineCheck(Hit, this, Goal->Location, Eye, 0x86, FVector(0.f, 0.f, 0.f));
        if (Hit.Time != 1.f && Hit.Actor != Goal)
            return 0;
    }

    if (Goal->IsA(APawn::StaticClass()))
    {
        const FLOAT Reach = CollisionRadius * 2.5f + Goal->CollisionRadius;
        if (DistSquared <= Reach * Reach)
            return 1;
    }

    const FVector Start = Location;
    FVector Destination = Goal->Location;
    if (Goal->Physics != 2)
    {
        if ((Goal->CollisionRadius < CollisionRadius || Goal->CollisionHeight < CollisionHeight)
            && XLevel->FarMoveActor(this, Destination, 1, 0, 0))
        {
            Destination = Location;
            XLevel->FarMoveActor(this, Start, 1, 1, 0);
        }
        return Reachable(Destination, Goal);
    }

    // a falling goal is tested from the floor below it
    FCheckResult Hit(1.f);
    XLevel->SingleLineCheck(Hit, this, FVector(Goal->Location.X, Goal->Location.Y, Goal->Location.Z - 400.f), Goal->Location, 0x86, FVector(0.f, 0.f, 0.f));
    if (Hit.Time != 1.f)
    {
        const FVector Floor(Hit.Location.X, Hit.Location.Y, Hit.Location.Z + CollisionRadius + 35.f);
        Destination = Floor;
        if (XLevel->FarMoveActor(this, Destination, 1, 0, 0))
        {
            Destination = Location;
            XLevel->FarMoveActor(this, Start, 1, 1, 0);
            const FVector Eye(Location.X, Location.Y, BaseEyeHeight + Location.Z);
            XLevel->SingleLineCheck(Hit, this, Destination, Eye, 0x86, FVector(0.f, 0.f, 0.f));
            if (Hit.Time == 1.f || Hit.Actor == Goal)
                return Reachable(Destination, Goal);
        }
    }
    return 0;
}

// 0x000f4c54
INT ANavigationPoint::AddMyMarker(AActor* Scout)
{
    if (!bOverrideCeilingHeight)
    {
        PrePath();
        FCheckResult Hit(1.f);
        const FVector Up(Location.X, Location.Y, Location.Z + 100000.f);
        XLevel->SingleLineCheck(Hit, this, Up, Location, 0x286, FVector(0.f, 0.f, 0.f));
        CeilingHeight = Hit.Actor ? Hit.Location.Z - Location.Z : 100000.f;
        PostPath();
    }
    return AActor::AddMyMarker(Scout) + 1;
}

// 0x000f4d2b. traces out the point's cover distance, strafe room, height, lean and corner values.
INT ACoverPoint::AddMyMarker(AActor* Scout)
{
    ANavigationPoint::AddMyMarker(Scout);

    const FLOAT MaxDistance = CollisionRadius * 2.f;
    if (CoverProvider)
        bHadCoverProvider = 1;

    const FVector Direction = Rotation.Vector();
    const FVector Sideways(0.f - Direction.Y, Direction.X, 0.f);
    const FVector NoExtent(0.f, 0.f, 0.f);
    FCheckResult Hit(1.f);

    const auto Trace = [&](const FVector& End, const FVector& Start, DWORD Flags)
    {
        XLevel->SingleLineCheck(Hit, this, End, Start, Flags, NoExtent);
        return Hit.Actor != nullptr;
    };
    const auto Distance = [](const FVector& A, const FVector& B)
    {
        const FLOAT SizeSquared = (A - B).SizeSquared();
        return SizeSquared != 0.f ? appSqrt(SizeSquared) : 0.f;
    };

    // the floor under the point, 500 down. pc (engine 0x1047c9e0): with nothing there, the trace's end.
    FVector Floor(Location.X, Location.Y, Location.Z - 500.f);
    if (Trace(Floor, Location, 0x86))
        Floor = Hit.Location;
    const FVector Base(Floor.X, Floor.Y, Floor.Z + 15.f);

    // how far ahead the cover is, along the floor if it is level ground
    const FVector Ahead(Direction.X * 300.f, Direction.Y * 300.f, Direction.Z * 300.f);
    UBOOL bLevelTrace = 0;
    if (Trace(Ahead + Base, Base, 0x86) && !Hit.Actor->IsA(ATerrainInfo::StaticClass()))
    {
        DistanceToCover = Distance(Base, Hit.Location);
        bLevelTrace = 1;
    }
    if (!bLevelTrace)
    {
        DistanceToCover = 300.f;
        if (Trace(Location + Ahead, Location, 0x86))
            DistanceToCover = Distance(Location, Hit.Location);
    }

    if (!bOverrideStrafe)
    {
        FVector Side = Sideways;
        const FLOAT SideSquared = Side.X * Side.X + Side.Z * Side.Z + Side.Y * Side.Y;
        if (SideSquared != 0.f)
            Side = Side * (1.f / appSqrt(SideSquared));
        Side = Side * 500.f;
        StrafeDistRight = 500.f;
        if (Trace(Location + Side, Location, 0x86))
            StrafeDistRight = Distance(Hit.Location, Location);
        StrafeDistLeft = 500.f;
        if (Trace(Location - Side, Location, 0x86))
            StrafeDistLeft = Distance(Hit.Location, Location);
    }

    if (!bOverrideHeight)
    {
        FLOAT Headroom = CeilingHeight < 400.f ? CeilingHeight : 400.f;
        const FLOAT Reach = (MaxDistance < DistanceToCover ? MaxDistance : DistanceToCover) + 15.f;
        if (Trace(FVector(Base.X, Base.Y, Base.Z + Headroom), Base, 0x86))
            Headroom = (Hit.Location.Z - Base.Z) - 5.f;
        // the top of the cover: step up along it until a trace misses
        FLOAT Step = 0.5f;
        FLOAT Probe = Reach;
        if (!Trace(Location + Direction * Reach, Location, 0x86))
        {
            Step = Location.Z - Floor.Z;
        }
        else
        {
            CoverHeight = Hit.Location.Z - Floor.Z;
            FVector From = Location;
            Probe = Distance(Hit.Location, From) + 10.f;
            Step = Headroom * 0.5f;
            FVector Start(Base.X, Base.Y, Base.Z + Step);
            if (Trace(Start + Direction * Probe, Start, 0x86))
            {
                CoverHeight = Hit.Location.Z - Floor.Z;
                Probe = Distance(Hit.Location, Start) + 10.f;
                Start.Z = Base.Z + Headroom;
                if (Trace(Start + Direction * Probe, Start, 0x86))
                {
                    CoverHeight = Hit.Location.Z - Floor.Z;
                    Probe = Distance(Hit.Location, Start) + 10.f;
                    Step = CoverHeight;
                }
                else
                {
                    Step = Headroom;
                }
            }
        }
        if (!Hit.Actor)
        {
            const FVector Top(Direction.X * Probe + Base.X, Direction.Y * Probe + Base.Y, Direction.Z * Probe + Base.Z);
            if (Trace(Top, FVector(Top.X, Top.Y, Top.Z + Step), 0x86))
                CoverHeight = Hit.Location.Z - Floor.Z;
            else
                CoverHeight = 0.f;
        }
    }

    const FVector Forward = Direction * MaxDistance;
    FVector Side = Sideways;
    const FLOAT SideSquared = Sideways.Z * Sideways.Z + Sideways.Y * Sideways.Y + Sideways.X * Sideways.X;
    if (SideSquared != 0.f)
        Side = Sideways * (1.f / appSqrt(SideSquared));

    if (!bOverrideLean)
    {
        if (!Trace(Location + Forward, Location, 0x86))
        {
            CanLeanLeft = 0;
            CanLeanRight = 0;
        }
        else
        {
            const FVector Offset = Side * 70.f;
            if (Trace(Location + Offset, Location, 0x286))
            {
                CanLeanRight = 0;
            }
            else
            {
                const FVector Start = Location + Offset;
                CanLeanRight = !Trace(Start + Forward, Start, 0x286);
            }
            if (Trace(Location - Offset, Location, 0x286))
            {
                CanLeanLeft = 0;
            }
            else
            {
                const FVector Start = Location - Offset;
                if (!Trace(Start + Forward, Start, 0x286))
                    CanLeanLeft = 1;
            }
        }
    }

    if (!bOverrideCorner)
    {
        if (CoverHeight >= 160.f)
        {
            if (!Trace(Location + Forward, Location, 0x286))
            {
                CanCornerRight = 0;
                CanCornerLeft = 0;
            }
            else
            {
                const FVector Offset = Side * 105.f;
                const FVector RightStart = Location + Offset;
                if (Trace(RightStart, Location, 0x286))
                    CanCornerRight = 0;
                else
                    CanCornerRight = !Trace(RightStart + Forward, RightStart, 0x286);
                const FVector LeftStart = Location - Offset;
                if (Trace(LeftStart, Location, 0x286))
                    CanCornerLeft = 0;
                else
                    CanCornerLeft = !Trace(LeftStart + Forward, LeftStart, 0x286);
            }
        }
        else
        {
            CanCornerLeft = 0;
            CanCornerRight = 0;
        }
    }
    return 1;
}

// 0x000f4458
INT AActor::AddMyMarker(AActor* S)
{
    if (!NavPtLocs.Num())
        return 0;
    AScout* Scout = Cast<AScout>(S);
    if (!Scout)
        return 0;
    if (NavPts.Num() < NavPtLocs.Num())
        NavPts.AddZeroed(NavPtLocs.Num() - NavPts.Num());
    for (INT i = 0; i < NavPtLocs.Num(); i++)
    {
        const FVector Spot = GetMarkerSpotLocation(i);
        if (!Scout->findStart(Spot) || Abs(Scout->Location.Z - Spot.Z) > Scout->CollisionHeight)
            XLevel->FarMoveActor(Scout, FVector(Spot.X, Spot.Y, Spot.Z + 50.f), 1, 1, 0);
        const INT Yaw = static_cast<INT>(Rotation.Yaw + NavPtLocs[i].Yaw);
        ANavigationPoint* Nav = NavPts[i];
        if (Nav && !Nav->bDeleteMe)
        {
            // only X and Y follow the scout
            Nav->Location.X = Scout->Location.X;
            Nav->Location.Y = Scout->Location.Y;
            Nav->Rotation.Yaw = Yaw;
            Nav->bMovedInEditor = 1;
            Nav->bRemoveMeOnRebuild = 0;
            Nav->PostEditMove();
            continue;
        }
        Nav = Cast<ANavigationPoint>(XLevel->SpawnActor(NavPtClass, NAME_None, Scout->Location, FRotator(0, Yaw, 0), nullptr, 1));
        if (Nav)
        {
            if (ASquadMarkerSpot* MarkerSpot = Cast<ASquadMarkerSpot>(Nav))
                MarkerSpot->MyAnchor = this;
            Nav->bDirectional = 1;
            Nav->bRemoveMeOnRebuild = 0;
        }
        else
        {
            const FVector& Offset = NavPtLocs[i].Offset;
            GWarn->MapCheck_Add(0, this, *FString::Printf(TEXT("AddMyMarker could not create %s at offset: %f, %f, %f"),
                NavPtClass->GetName(), Offset.X, Offset.Y, Offset.Z));
        }
        NavPts[i] = Nav;
    }
    return NavPts.Num();
}

// at 0x0047e770 on the xbox
// 0x0047e7c0. 64 colors, four levels of each channel from 63 to 252.
FColor GPathColors[64];

FPathBuilder::FPathBuilder()
    : Scout(nullptr), Level(nullptr), bBuildOnTheFly(0), Unknown4C(0), Unknown4E(1)
{
    INT Index = 0;
    for (FLOAT R = 63.f; R <= 255.f; R += 63.f)
        for (FLOAT G = 63.f; G <= 255.f; G += 63.f)
            for (FLOAT B = 63.f; B <= 255.f; B += 63.f)
                GPathColors[Index++] = FColor(static_cast<BYTE>(B), static_cast<BYTE>(G), static_cast<BYTE>(R), 0xff);
}

void FPathStats::Dump(FOutputDevice& Ar)
{
    Ar.Logf(TEXT("Path-Planning Statistics:\n"));
    Ar.Logf(TEXT("GetAnchor Calls: %d\n"), GetAnchorCalls);
    Ar.Logf(TEXT("\tIn Current Anchor: %d\n"), InCurrentAnchor);
    Ar.Logf(TEXT("\tIn Current Link: %d\n"), InCurrentLink);
    Ar.Logf(TEXT("\tIn Link From Anchor: %d\n"), InLinkFromAnchor);
    Ar.Logf(TEXT("\tAnchor Searches: %d\n"), AnchorSearches);
    Ar.Logf(TEXT("\tAnchor Failures: %d\n"), AnchorFailures);
    Ar.Logf(TEXT("Deepest Path: %d\n"), DeepestPath);
    Ar.Logf(TEXT("Peak Open Size: %d\n"), PeakOpenSize);
    Ar.Logf(TEXT("PeakExplored: %d\n"), PeakExplored);
}

FPathBuilder GPathBuilder;

AScout* FPathBuilder::getScout()
{
    if (!Scout)
    {
        if (!Level)
            return NULL;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            Scout = Cast<AScout>(Level->Actors[i]);
            if (Scout)
                break;
        }
        if (!Scout)
        {
            UClass* ScoutClass = (UClass*)UObject::StaticFindObjectChecked(UClass::StaticClass(), ANY_PACKAGE, TEXT("Scout"));
            Scout = Cast<AScout>(Level->SpawnActor(ScoutClass));
            UClass* ControllerClass = (UClass*)UObject::StaticFindObjectChecked(UClass::StaticClass(), ANY_PACKAGE, TEXT("AIController"));
            Scout->Controller = (AController*)Level->SpawnActor(ControllerClass);
        }
    }
    Scout->SetCollision(1, 1, 1);
    Scout->bCollideWorld = 1;
    Scout->SetZone(1, 1);
    Scout->CurrentPhysicsVolume = Scout->Level->GetDefaultPhysicsVolume();
    Scout->SetVolumes();
    return Scout;
}

static UReachSpec* NewReachSpec(ULevel* InLevel)
{
    return static_cast<UReachSpec*>(UObject::StaticConstructObject(UReachSpec::StaticClass(), InLevel->GetOuter(), NAME_None, 4, nullptr, GError));
}

// 0x000f6611
UBOOL ANavigationPoint::ShouldBeBased()
{
    return !CurrentPhysicsVolume->bWaterVolume && !bNotBased;
}

// 0x0019d54a
void UReachSpec::Init()
{
    bPruned = 0;
    bForced = 0;
    End = nullptr;
    Start = nullptr;
    Distance = 0;
    reachFlags = 0;
}

// 0x0019d55d
UBOOL UReachSpec::operator<=(const UReachSpec& Spec) const
{
    return (reachFlags | Spec.reachFlags) == Spec.reachFlags;
}

// 0x0019d573
void AScout::InitForPathing()
{
    JumpZ = 420.f;
    GroundSpeed = 600.f;
    Physics = 1;
    bCanWalk = 1;
    bCanClimbLadders = 1;
    bCanFly = 0;
    MaxFallSpeed = 2500.f;
}

// 0x0019d64a
UBOOL UReachSpec::IsPathClear()
{
    AScout* Scout = GPathBuilder.getScout();
    FCheckResult Hit(1.f);
    FVector Dir(-(End->Location.X - Start->Location.X), End->Location.Y - Start->Location.Y, 0.f);
    const FLOAT SizeSquared = Dir.X * Dir.X + Dir.Y * Dir.Y;
    if (SizeSquared < 1.f)
    {
        Scout->XLevel->SingleLineCheck(Hit, Scout, End->Location, Start->Location, 0x86, FVector(0.f, 0.f, 0.f));
        return Hit.Time == 1.f;
    }

    const FLOAT Scale = 1.f / appSqrt(SizeSquared);
    // x and y swap to give the side of the link
    const FVector Side(Dir.Y * Scale, Dir.X * Scale, 0.f);
    const FVector EndSide = Side * End->CollisionRadius;
    const FVector StartSide = Side * Start->CollisionRadius;
    Scout->XLevel->SingleLineCheck(Hit, Scout, Start->Location + StartSide, End->Location + EndSide, 0x86, FVector(0.f, 0.f, 0.f));
    if (Hit.Time != 1.f)
        return 0;
    Scout->XLevel->SingleLineCheck(Hit, Scout, Start->Location - StartSide, End->Location - EndSide, 0x86, FVector(0.f, 0.f, 0.f));
    return Hit.Time == 1.f;
}

// 0x0019d61c
UBOOL ANavigationPoint::ReduceRadius(FLOAT Amount)
{
    if (RadiusOverride <= 0.f)
    {
        CollisionRadius -= Amount;
        return 1;
    }
    return 0;
}

// 0x0019d947
void UReachSpec::AdjustRadii()
{
    if (Start->RadiusOverride > 0.f && End->RadiusOverride > 0.f)
        return;

    FVector Side(End->Location.Y - Start->Location.Y, -(End->Location.X - Start->Location.X), 0.f);
    const FLOAT SizeSquared = Side.X * Side.X + Side.Y * Side.Y;
    if (SizeSquared != 0.f)
        Side = Side * (1.f / appSqrt(SizeSquared));

    AScout* Scout = GPathBuilder.getScout();
    End->PrePath();
    UBOOL bStop = 0;
    while (Max(Start->CollisionRadius, End->CollisionRadius) > 48.f && !IsPathClear() && !bStop)
    {
        const FLOAT Radius = Min(Start->CollisionRadius, End->CollisionRadius);
        const FVector Offset = Side * Radius;
        FCheckResult Hit(1.f);
        Scout->XLevel->SingleLineCheck(Hit, Scout, End->Location + Offset, Start->Location + Offset, 0x86, FVector(0.f, 0.f, 0.f));
        UBOOL bClear = Hit.Time == 1.f;
        if (bClear)
        {
            Scout->XLevel->SingleLineCheck(Hit, Scout, End->Location - Offset, Start->Location - Offset, 0x86, FVector(0.f, 0.f, 0.f));
            bClear = Hit.Time == 1.f;
        }
        if (bClear || Radius >= 68.f)
        {
            ANavigationPoint* Larger = End->CollisionRadius > Start->CollisionRadius ? End : Start;
            bStop = !Larger->ReduceRadius(20.f);
        }
        else
        {
            bStop = 1;
        }
    }
    End->PostPath();
}

// 0x0019dd01
void UReachSpec::MarkObstructed()
{
    Start->PrePath();
    End->PrePath();
    reachFlags &= ~0x400;
    if (!IsPathClear() && !bForced)
    {
        reachFlags |= 0x400;
        bPruned = 1;
    }
    Start->PostPath();
    End->PostPath();
}

// 0x0019dd8e
UBOOL UReachSpec::PlaceScout(AScout* Scout)
{
    FCheckResult Hit(1.f);
    UBOOL bPlaced = 0;
    if (Start->Base)
    {
        FLOAT Up = Scout->CollisionRadius - Start->CollisionRadius;
        if (Up <= 0.f)
            Up = 0.f;
        Up = (Scout->CollisionHeight - Start->CollisionHeight) + Up;
        const FVector Location(Start->Location.X, Start->Location.Y, Start->Location.Z + Up);
        if (Scout->XLevel->FarMoveActor(Scout, Location))
        {
            Scout->XLevel->MoveActor(Scout, FVector(0.f, 0.f, -Up), Scout->Rotation, Hit, 0, 0, 0, 0, 0);
            bPlaced = 1;
        }
    }
    if (!bPlaced && !Scout->XLevel->FarMoveActor(Scout, Start->Location))
        return 0;

    if (Scout->Physics == 1 && !Scout->CurrentPhysicsVolume->bWaterVolume)
    {
        const FVector Down(0.f, 0.f, -Start->CollisionHeight);
        Scout->XLevel->MoveActor(Scout, Down, Scout->Rotation, Hit, 0, 0, 0, 0, 0);
    }
    return 1;
}

// 0x0019e08b
UBOOL UReachSpec::findBestReachable(AScout* Scout)
{
    Scout->SetCollisionSize(50.f, 60.f);
    if (!PlaceScout(Scout))
        return 0;

    FCheckResult Hit(1.f);
    Scout->MaxLandingVelocity = 0.f;
    const FVector Top(Start->Location.X, Start->Location.Y, Start->CollisionHeight + Start->Location.Z);
    Scout->XLevel->SingleLineCheck(Hit, Scout, End->Location, Top, 0x86, FVector(0.f, 0.f, 0.f));
    if (Hit.Time != 1.f)
    {
        Scout->XLevel->SingleLineCheck(Hit, Scout, End->Location, Scout->Location, 0x86, FVector(0.f, 0.f, 0.f));
        if (Hit.Time != 1.f)
            return 0;
    }

    const INT Flags = Scout->actorReachable(End, 1, 1);
    if (!Flags)
        return 0;
    reachFlags = Flags;
    Distance = static_cast<INT>((End->Location - Start->Location).Size());
    if (reachFlags & 4)
        Distance = static_cast<INT>(static_cast<FLOAT>(Distance) * 2.f);
    return 1;
}

// 0x0019e406
UBOOL UReachSpec::defineFor(ANavigationPoint* Begin, ANavigationPoint* Dest, APawn* Bot)
{
    Start = Begin;
    End = Dest;
    AScout* Scout = Cast<AScout>(Bot);
    Scout->InitForPathing();
    if (Cast<AFlyPoint>(End))
        Scout->Physics = 4;

    Start->PrePath();
    End->PrePath();
    const UBOOL bResult = findBestReachable(Scout);
    Start->PostPath();
    End->PostPath();
    return bResult;
}

// 0x000f6a15
UBOOL ANavigationPoint::ProscribedPathTo(ANavigationPoint* Nav)
{
    if (bOneWayPath && ((Nav->Location - Location) | Rotation.Vector()) <= 0.f)
        return 1;
    if ((Location - Nav->Location).SizeSquared() > 1440000.f)
        return 1;
    for (INT i = 0; i < PathList.Num(); i++)
    {
        if (PathList[i]->End == Nav)
            return 1;
    }
    return 0;
}

// 0x000f75c1
void ANavigationPoint::addReachSpecs(APawn* Scout, UBOOL bOnlyChanged)
{
    bPathsChanged = bPathsChanged || !bOnlyChanged;
    if (!Base && ShouldBeBased() && (GetClass()->ClassFlags & 0x200))
        GWarn->MapCheck_Add(1, this, TEXT("Navigation point not on valid base, or too close to steep slope"));
    if (Base && Base->bPathColliding)
        GWarn->MapCheck_Add(0, this, *FString::Printf(TEXT("This type of NavigationPoint cannot be based on %s"), Base->GetName()));
    if (Region.ZoneNumber == 0)
        GWarn->MapCheck_Add(0, this, TEXT("Navigation point imbedded in level geometry"));

    for (ANavigationPoint* Nav = Level->NavigationPointList; Nav; Nav = Nav->nextNavigationPoint)
    {
        if (!Nav->bDeleteMe && !Nav->bNoAutoConnect && !Nav->bSourceOnly && Nav != this
            && (bPathsChanged || Nav->bPathsChanged))
        {
            addReachSpecTo(Nav, Scout);
        }
    }
}

// 0x000f7a04
void ANavigationPoint::addReachSpecTo(ANavigationPoint* Nav, APawn* Scout)
{
    if (!Nav || Nav->bDeleteMe || Nav->bNoAutoConnect || Nav->bSourceOnly || Nav == this)
        return;
    if ((Nav->Location - Location).SizeSquared() < 100.f && (Nav->GetClass()->ClassFlags & 0x200))
        GWarn->MapCheck_Add(1, this, TEXT("May be too close to other navigation points"));

    UReachSpec* Spec = NewReachSpec(XLevel);
    const UBOOL Proscribed = ProscribedPathTo(Nav);
    Spec->Init();

    const UBOOL bThisFly = IsA(AFlyPoint::StaticClass());
    const UBOOL bNavFly = Nav->IsA(AFlyPoint::StaticClass());
    if (bThisFly || bNavFly)
        Spec->bFly = 1;
    else if (IsA(AJumpDest::StaticClass()) || Nav->IsA(AJumpDest::StaticClass()))
        Spec->bJump = 1;
    else if (IsA(APerch::StaticClass()) || Nav->IsA(APerch::StaticClass()))
        Spec->bPerch = 1;

    const FLOAT DX = Nav->Location.X - Location.X;
    const FLOAT DY = Nav->Location.Y - Location.Y;
    const FLOAT Dist2D = appSqrt(DX * DX + DY * DY);
    APerch* ThisPerch = Cast<APerch>(this);
    APerch* NavPerch = Cast<APerch>(Nav);
    if ((ThisPerch && ThisPerch->bCeiling && Dist2D > 100.f) || (NavPerch && NavPerch->bCeiling && Dist2D < 500.f))
    {
        delete Spec;
        return;
    }

    // a link between flying and walking nodes has to be forced
    INT ForcedIndex = 0;
    const UBOOL bForcedLink = ForcedLinks.FindItem(Nav, ForcedIndex);
    if (bThisFly != bNavFly && !bForcedLink)
    {
        delete Spec;
        return;
    }

    if (Proscribed == 2)
    {
        Spec->reachFlags = 0x80;
        Spec->Start = this;
        Spec->End = Nav;
        PathList.AddItem(Spec);
        return;
    }

    if (bForcedLink)
    {
        Spec->Init();
        Spec->reachFlags = 0x100;
        Spec->Start = this;
        Spec->End = Nav;
        Spec->bForced = 1;
        Spec->Distance = static_cast<INT>((Location - Nav->Location).Size());
        PathList.AddItem(Spec);
        Nav->SetupForcedPath(Scout, Spec);
        return;
    }

    if (bDestinationOnly || Proscribed || !Spec->defineFor(this, Nav, Scout))
    {
        delete Spec;
        return;
    }
    PathList.AddItem(Spec);
}

// 0x000f71ed
UBOOL ANavigationPoint::CanReach(ANavigationPoint* Dest, FLOAT Dist)
{
    if (this == Dest)
        return 1;
    if (!(Dist > 0.f))
        return 0;
    for (INT i = 0; i < PathList.Num(); i++)
    {
        UReachSpec* Spec = PathList[i];
        if (Spec->reachFlags & 0x80)
            continue;
        if (static_cast<FLOAT>(Spec->Distance) > 1.f)
        {
            if (Spec->End->CanReach(Dest, Dist - static_cast<FLOAT>(Spec->Distance)))
                return 1;
        }
        else
        {
            GLog->Logf(TEXT("%s negative or zero distance to %s!"), GetName(), Spec->End->GetName());
            GWarn->MapCheck_Add(0, this, *FString::Printf(TEXT("negative or zero distance to %s!"), Spec->End->GetName()));
        }
    }
    return 0;
}

// 0x000f7333
UBOOL ANavigationPoint::ReviewPath(APawn* Scout)
{
    for (INT i = 0; i < PathList.Num(); i++)
    {
        UReachSpec* Spec = PathList[i];
        if ((Spec->reachFlags & 0x188) || !(static_cast<FLOAT>(Spec->Distance) > 1000.f))
            continue;
        if (!(Abs(Spec->Start->Location.Z - Spec->End->Location.Z) < 500.f))
            continue;

        UBOOL bFound = 0;
        for (INT j = 0; j < PathList.Num() && !bFound; j++)
        {
            if (static_cast<FLOAT>(PathList[j]->Distance) < 700.f)
            {
                FLOAT Budget = static_cast<FLOAT>(Spec->Distance - PathList[j]->Distance) * 1.25f;
                if (Budget < 700.f)
                    Budget = 700.f;
                bFound = PathList[j]->End->CanReach(Spec->End, Budget);
            }
        }
        if (!bFound)
            GWarn->MapCheck_Add(1, this, *FString::Printf(TEXT("Path to %s is very long - add a pathnode in between."), Spec->End->GetName()));
    }
    return 1;
}

// 0x000f6ea7
void ANavigationPoint::AdjustRadius()
{
    if (RadiusOverride > 0.f)
    {
        CollisionRadius = RadiusOverride;
        return;
    }

    CollisionRadius = 420.f;
    AScout* Scout = GPathBuilder.getScout();
    Scout->CollisionHeight = CollisionHeight * 0.8f;
    const FVector OldLocation = Location;
    PrePath();

    UBOOL bFits = 0;
    while (CollisionRadius > 48.f && !bFits)
    {
        CollisionRadius -= 20.f;
        if (CollisionRadius < 48.f)
            CollisionRadius = 48.f;
        XLevel->FarMoveActor(Scout, Location, 1, 1, 0);
        Scout->CollisionRadius = CollisionRadius;
        FCheckResult Hit(1.f);
        const FVector Extent(CollisionRadius, CollisionRadius, Scout->CollisionHeight);
        bFits = XLevel->EncroachingWorldGeometry(Hit, Location, Extent, 0, Cast<ALevelInfo>(XLevel->Actors[0])) == 0;
    }

    if (!(Abs(OldLocation.X - Location.X) < 0.0001f) || !(Abs(OldLocation.Y - Location.Y) < 0.0001f)
        || !(Abs(OldLocation.Z - Location.Z) < 0.0001f))
    {
        GLog->Logf(TEXT("Navigation Point moved to fit radius"));
    }

    for (INT i = 0; i < PathList.Num(); i++)
        PathList[i]->AdjustRadii();
    PostPath();
    Scout->CollisionHeight = CollisionHeight;
}

// 0x000f6bee
UBOOL ANavigationPoint::FindAlternatePath(UReachSpec* StraightPath, INT AccumulatedDistance)
{
    ANavigationPoint* Dest = StraightPath->End;
    const FVector Dir = Dest->Location - StraightPath->Start->Location;
    const FLOAT Limit = static_cast<FLOAT>(StraightPath->Distance) * 1.2f;

    for (INT i = 0; i < PathList.Num(); i++)
    {
        UReachSpec* Spec = PathList[i];
        if (!Spec->bPruned && Spec->End == Dest && ((Dest->Location - Location) | Dir) >= 0.f)
        {
            if (Limit <= static_cast<FLOAT>(Spec->Distance + AccumulatedDistance))
                return 0;
            return *Spec <= *StraightPath;
        }
    }

    for (INT i = 0; i < PathList.Num(); i++)
    {
        UReachSpec* Spec = PathList[i];
        if (Spec->bPruned || !(static_cast<FLOAT>(Spec->Distance) > 0.f))
            continue;
        if (!(static_cast<FLOAT>(Spec->Distance + AccumulatedDistance) < Limit) || !(*Spec <= *StraightPath))
            continue;
        if (Spec->End != StraightPath->Start && ((Spec->End->Location - Location) | Dir) > 0.f
            && Spec->End->FindAlternatePath(StraightPath, Spec->Distance + AccumulatedDistance))
        {
            return 1;
        }
    }
    return 0;
}

// 0x000f6b20
UBOOL ANavigationPoint::IsIdentifiedAs(FName InName)
{
    return InName == GetFName();
}

// 0x000f6b67
void ADoor::PostaddReachSpecs(APawn* Scout)
{
    for (INT i = 0; i < PathList.Num(); i++)
        PathList[i]->reachFlags |= 0x10;
    for (ANavigationPoint* Nav = Level->NavigationPointList; Nav; Nav = Nav->nextNavigationPoint)
    {
        for (INT i = 0; i < Nav->PathList.Num(); i++)
        {
            if (Nav->PathList[i]->End == this)
                Nav->PathList[i]->reachFlags |= 0x10;
        }
    }
}

// 0x000f74c1
void ANavigationPoint::ClearNodeInfo()
{
    RadiusOverride = -1.f;
    ForcedLinks.Empty();
    IgnoredList.Empty();
    PathList.Empty();
}

// 0x000f7501. the cover settings go back to the class defaults.
void ACoverPoint::ClearNodeInfo()
{
    ANavigationPoint::ClearNodeInfo();
    const ACoverPoint* Default = static_cast<const ACoverPoint*>(GetClass()->GetDefaultObject());
    bOverrideStrafe = Default->bOverrideStrafe;
    bOverrideHeight = Default->bOverrideHeight;
    bOverrideLean = Default->bOverrideLean;
    bOverrideCorner = Default->bOverrideCorner;
    CanCornerLeft = 0;
    CanCornerRight = 0;
}

// 0x000f7571
void ANavigationPoint::CleanUpPruned()
{
    for (INT i = PathList.Num() - 1; i >= 0; i--)
    {
        if (PathList[i] && PathList[i]->bPruned)
            PathList.Remove(i);
    }
    PathList.Shrink();
}

// 0x000f76ec
void APlayerStart::addReachSpecs(APawn* Scout, UBOOL bOnlyChanged)
{
    ANavigationPoint::addReachSpecs(Scout, bOnlyChanged);
    Scout->SetCollisionSize(50.f, 100.f);
    if (!XLevel->FarMoveActor(Scout, Location, 1, 0, 0))
        GWarn->MapCheck_Add(0, this, TEXT("PlayerStart is not useable"));
}

// 0x000f7754
void ANavigationPoint::ClearPaths()
{
    nextNavigationPoint = nullptr;
    PathList.Empty();
}

// 0x000f776a
INT ANavigationPoint::PrunePaths()
{
    INT Pruned = 0;
    GLog->Logf(TEXT("Prune paths from %s"), GetName());
    for (INT i = 0; i < PathList.Num(); i++)
    {
        for (INT j = 0; j < PathList.Num(); j++)
        {
            if (i != j && !PathList[j]->bPruned && *PathList[j] <= *PathList[i]
                && PathList[j]->End->FindAlternatePath(PathList[i], PathList[j]->Distance))
            {
                PathList[i]->bPruned = 1;
                Pruned++;
                break;
            }
        }
    }
    CleanUpPruned();
    return Pruned;
}

// 0x000f7844
void ANavigationPoint::RemoveObstructed()
{
    for (INT i = 0; i < PathList.Num(); i++)
        PathList[i]->MarkObstructed();
    CleanUpPruned();
}

// 0x000f787f
void ANavigationPoint::FixupPostMoveOrSpawn()
{
    FindBase();
    AScout* Scout = GPathBuilder.getScout();
    if (!Scout)
        return;
    addReachSpecs(Scout, 0);
    PostaddReachSpecs(Scout);
    PrunePaths();
    if (GPathBuilder.Unknown4E)
        AdjustRadius();
    for (INT i = 0; i < PathList.Num(); i++)
    {
        ANavigationPoint* Other = PathList[i]->End;
        Other->addReachSpecTo(this, Scout);
        Other->PostaddReachSpecs(Scout);
        Other->PrunePaths();
        if (GPathBuilder.Unknown4E)
            Other->AdjustRadius();
    }
}

// 0x000f795e
void ANavigationPoint::Spawned()
{
    Level->bPathsRebuilt = 0;
    bPathsChanged = 1;
    if (GPathBuilder.Unknown4E)
        CollisionRadius = 400.f;
    if (GPathBuilder.bBuildOnTheFly && !GPathBuilder.Unknown4C)
    {
        PathList.Empty();
        nextNavigationPoint = Level->NavigationPointList;
        Level->NavigationPointList = this;
        FixupPostMoveOrSpawn();
    }
}

// 0x000f79c8
void ANavigationPoint::PostEditMove()
{
    AActor::PostEditMove();
    Level->bPathsRebuilt = 0;
    bPathsChanged = 1;
    if (bMovedInEditor && GPathBuilder.bBuildOnTheFly && !GPathBuilder.Unknown4C)
        FixupPostMoveOrSpawn();
    bMovedInEditor = 0;
}

// 0x000f7f30. the second object is made and dropped, as on the xbox.
void ATeleporter::addReachSpecs(APawn* Scout, UBOOL bOnlyChanged)
{
    UReachSpec* Spec = NewReachSpec(XLevel);
    bPathsChanged = bPathsChanged || !bOnlyChanged;
    for (INT i = 0; i < XLevel->Actors.Num(); i++)
    {
        ATeleporter* Other = Cast<ATeleporter>(XLevel->Actors[i]);
        if (Other && Other != this && Other->Tag != NAME_None && URL == *Other->Tag
            && (bPathsChanged || Other->bPathsChanged))
        {
            Spec->Init();
            Spec->End = Other;
            Spec->reachFlags = 0x20;
            Spec->Start = this;
            Spec->Distance = 100;
            PathList.AddItem(Spec);
            NewReachSpec(XLevel);
            break;
        }
    }
    ANavigationPoint::addReachSpecs(Scout, bOnlyChanged);
}

// 0x000f80a8. the second object is made and dropped, as on the xbox.
void AWarpZoneMarker::addReachSpecs(APawn* Scout, UBOOL bOnlyChanged)
{
    UReachSpec* Spec = NewReachSpec(XLevel);
    for (INT i = 0; i < XLevel->Actors.Num(); i++)
    {
        AWarpZoneMarker* Other = Cast<AWarpZoneMarker>(XLevel->Actors[i]);
        if (Other && Other != this && markedWarpZone->OtherSideURL == *Other->markedWarpZone->ThisTag
            && (bPathsChanged || Other->bPathsChanged))
        {
            Spec->Init();
            Spec->End = Other;
            Spec->reachFlags = 0x20;
            Spec->Start = this;
            Spec->Distance = 100;
            PathList.AddItem(Spec);
            NewReachSpec(XLevel);
            break;
        }
    }
    ANavigationPoint::addReachSpecs(Scout, bOnlyChanged);
}

// 0x000f475d. an auto door gets one door marker at the scout's spot; the rest is the actor's.
INT AMover::AddMyMarker(AActor* Scout)
{
    static FName NAME_Locked(TEXT("Locked"), FNAME_Intrinsic);
    if (!bAutoDoor)
        return AActor::AddMyMarker(Scout);

    AScout* S = Cast<AScout>(Scout);
    if (!S)
        return 0;

    FVector Spot(Location.X, Location.Y, Location.Z + 32.f);
    FLOAT Height = 0.f;
    UBOOL bFound = S->findStart(Spot);
    if (bFound)
    {
        Height = S->Location.Z - Location.Z;
        if (Height < 0.f)
            Height = -Height;
    }
    if (!bFound || !(Height <= S->CollisionHeight))
    {
        Spot = FVector(Location.X, Location.Y, Location.Z + 50.f);
        XLevel->FarMoveActor(S, Spot, 1, 1, 0);
    }

    UClass* AutoDoorClass = (UClass*)UObject::StaticFindObjectChecked(UClass::StaticClass(), ANY_PACKAGE, TEXT("AutoDoor"), 0);
    if (!MyMarker || MyMarker->bDeleteMe)
    {
        ADoor* Door = Cast<ADoor>(XLevel->SpawnActor(AutoDoorClass, NAME_None, S->Location));
        MyMarker = Door;
        Door->bRemoveMeOnRebuild = 0;
        Door->MyDoor = this;
    }
    else
    {
        MyMarker->Location = S->Location;
        MyMarker->bRemoveMeOnRebuild = 0;
    }
    if (MyMarker && InitialState == NAME_Locked)
        MyMarker->bBlocked = 1;
    return AActor::AddMyMarker(Scout) + 1;
}

// 0x000f6630
void ADoor::InitForPathFinding()
{
    if (!MyDoor)
        GWarn->MapCheck_Add(1, this, TEXT("No Mover attached to this Door node"));
}

// 0x000f6b30
UBOOL ADoor::IsIdentifiedAs(FName InName)
{
    return InName == GetFName() || (MyDoor && InName == MyDoor->GetFName());
}

// 0x000fb7d6
void ASceneManager::CheckForErrors()
{
    for (INT i = 0; i < Actions.Num(); i++)
    {
        if (!Actions[i]->IntPoint)
            GWarn->MapCheck_Add(0, this, TEXT("Action found with NULL InterpolationPoint"));
    }
}

// 0x000f3db4. a warp zone gets one marker where the scout can stand inside it.
INT AWarpZoneInfo::AddMyMarker(AActor* Scout)
{
    AScout* S = Cast<AScout>(Scout);
    if (!S)
        return 0;

    if (!S->findStart(Location) || S->Region.Zone != Region.Zone)
    {
        S->SetCollisionSize(50.f, S->CollisionHeight);
        if (!S->findStart(Location) || S->Region.Zone != Region.Zone)
            XLevel->FarMoveActor(S, Location, 1, 1, 0);
        S->SetCollisionSize(48.f, S->CollisionHeight);
    }

    if (!MyMarker || MyMarker->bDeleteMe)
    {
        UClass* MarkerClass = (UClass*)UObject::StaticFindObjectChecked(UClass::StaticClass(), ANY_PACKAGE, TEXT("WarpZoneMarker"), 0);
        AWarpZoneMarker* Marker = Cast<AWarpZoneMarker>(XLevel->SpawnActor(MarkerClass, NAME_None, S->Location));
        MyMarker = Marker;
        Marker->bRemoveMeOnRebuild = 0;
        Marker->markedWarpZone = this;
    }
    else
    {
        MyMarker->Location = S->Location;
        MyMarker->bRemoveMeOnRebuild = 0;
    }
    return 1;
}

UBOOL AFlyPoint::CanBeValidAnchorFor(APawn* P) { return P->bCanFly; }
UBOOL APerch::CanBeValidAnchorFor(APawn* P) { return P->bCanPerch; }
UBOOL AJumpDest::CanBeValidAnchorFor(APawn* P) { return P->bCanJump; }

INT APathNode::AddMyMarker(AActor* Scout)
{
    Level->bHasPathNodes = 1;
    return ANavigationPoint::AddMyMarker(Scout);
}

void ANavigationPoint::PostEditPaste()
{
    ClearPathReferences();
    ClearNodeInfo();
}
