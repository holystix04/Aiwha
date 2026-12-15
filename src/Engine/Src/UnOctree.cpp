#include <cfloat>
#include <cmath>

#include "EngineClasses.h"

namespace
{
    // 0x004329f8. the root node's centre and half size.
    const FPlane RootNodeBounds(0.f, 0.f, 0.f, 262144.f);

    // a node holds this many actors before it splits, unless its children would be this small
    const INT   MaxActorsPerNode = 3;
    const FLOAT MinNodeSize = 100.f;

    UBOOL IsNan(const FVector& V)
    {
        return std::isnan(V.X) || std::isnan(V.Y) || std::isnan(V.Z);
    }

    // children are numbered by side: 4 for +X, 2 for +Y, 1 for +Z
    FPlane ChildBounds(const FPlane& Bounds, INT Child)
    {
        const FLOAT HalfSize = Bounds.W * 0.5f;
        return FPlane(static_cast<FLOAT>(((Child >> 1) & 2) - 1) * HalfSize + Bounds.X,
                      static_cast<FLOAT>((Child & 2) - 1) * HalfSize + Bounds.Y,
                      static_cast<FLOAT>((Child & 1) * 2 - 1) * HalfSize + Bounds.Z,
                      HalfSize);
    }

    // the child that holds the whole box, or INDEX_NONE when it crosses a centre plane
    INT FindChild(const FPlane& Bounds, const FBox& Box)
    {
        INT Child = 0;
        if (Box.Min.X > Bounds.X)
            Child |= 4;
        else if (Box.Max.X > Bounds.X)
            return INDEX_NONE;
        if (Box.Min.Y > Bounds.Y)
            Child |= 2;
        else if (Box.Max.Y > Bounds.Y)
            return INDEX_NONE;
        if (Box.Min.Z > Bounds.Z)
            Child |= 1;
        else if (Box.Max.Z > Bounds.Z)
            return INDEX_NONE;
        return Child;
    }

    // 0x001cfaf0. touching counts.
    UBOOL BoxesIntersect(const FBox& A, const FBox& B)
    {
        return A.Min.X <= B.Max.X && B.Min.X <= A.Max.X && A.Min.Y <= B.Max.Y && B.Min.Y <= A.Max.Y
            && A.Min.Z <= B.Max.Z && B.Min.Z <= A.Max.Z;
    }

    UBOOL ChildOverlaps(const FPlane& Bounds, const FBox& Box, INT Child)
    {
        return ((Child & 4) ? Box.Max.X > Bounds.X : Box.Min.X < Bounds.X)
            && ((Child & 2) ? Box.Max.Y > Bounds.Y : Box.Min.Y < Bounds.Y)
            && ((Child & 1) ? Box.Max.Z > Bounds.Z : Box.Min.Z < Bounds.Z);
    }

    // 0x001cfb37. the time a ray parallel to an axis takes to reach a plane Delta away.
    FLOAT SignedInfinity(FLOAT Delta)
    {
        return Delta > 0.f ? FLT_MAX : -FLT_MAX;
    }

    // one axis of LineBoxIntersect: narrows the times the segment is inside the box's slab
    UBOOL ClipSlab(FLOAT Offset, FLOAT Dir, FLOAT OneOverDir, FLOAT HalfSize, FLOAT& MinTime, FLOAT& MaxTime)
    {
        if (Dir == 0.f)
            return Abs(Offset) <= HalfSize;
        const FLOAT Mid = OneOverDir * Offset;
        const FLOAT Half = Abs(OneOverDir) * HalfSize;
        MinTime = Max(MinTime, -Mid - Half);
        MaxTime = Min(MaxTime, Half - Mid);
        return MinTime <= MaxTime;
    }

    // 0x001cfb51. whether the segment from Start along Dir (times 0 to 1) passes through the box.
    UBOOL LineBoxIntersect(const FVector& Center, const FVector& Start, const FVector& Dir, const FVector& OneOverDir,
        const FVector& HalfSize)
    {
        const FVector Offset = Start - Center;
        FLOAT MinTime = 0.f;
        FLOAT MaxTime = 1.f;
        return ClipSlab(Offset.X, Dir.X, OneOverDir.X, HalfSize.X, MinTime, MaxTime)
            && ClipSlab(Offset.Y, Dir.Y, OneOverDir.Y, HalfSize.Y, MinTime, MaxTime)
            && ClipSlab(Offset.Z, Dir.Z, OneOverDir.Z, HalfSize.Z, MinTime, MaxTime);
    }

    // 0x001cfcf2. cuts the list down to its earliest hit.
    FCheckResult* FindFirstResult(FCheckResult* Results)
    {
        FCheckResult* First = nullptr;
        FLOAT FirstTime = FLT_MAX;
        for (FCheckResult* Hit = Results; Hit; Hit = Hit->Next)
        {
            if (Hit->Time < FirstTime)
            {
                FirstTime = Hit->Time;
                First = Hit;
            }
        }
        if (First)
            First->Next = nullptr;
        return First;
    }

    // the child the ray goes into when it leaves through the nearest of three planes, 8 for none
    INT NextChild(FLOAT X, INT XNext, FLOAT Y, INT YNext, FLOAT Z, INT ZNext)
    {
        if (X < Y)
            return X < Z ? XNext : ZNext;
        return Y < Z ? YNext : ZNext;
    }

    // port: actors a line check visited, how many passed the box test, and checks, for the 30 s line
    INT GPortOctreeChecks = 0, GPortOctreeVisited = 0, GPortOctreeBoxed = 0;

    // whether a line check should test the actor, in two halves inlined in both line check walks: the tag and
    // blocking flag first, then (port: only once the actor's box is known to meet the line, which gives the same
    // answer for less) the owner chain and ShouldTrace
    UBOOL ShouldLineCheckFirst(AActor* Actor, FCollisionOctree* Octree, UBOOL bZeroExtent)
    {
        GPortOctreeVisited++;
        if (Actor->CollisionTag == static_cast<INT>(Octree->CollisionTag))
            return 0;
        Actor->CollisionTag = Octree->CollisionTag;
        return bZeroExtent ? Actor->bBlockZeroExtentTraces : Actor->bBlockNonZeroExtentTraces;
    }

    UBOOL ShouldLineCheckRest(AActor* Actor, FCollisionOctree* Octree)
    {
        GPortOctreeBoxed++;
        // the source actor and its owners are never hit
        for (AActor* Owner = Octree->ChkActor; Owner; Owner = Owner->Owner)
        {
            if (Owner == Actor)
                return 0;
        }
        return Actor->ShouldTrace(Octree->ChkActor, Octree->ChkTraceFlags);
    }

    // traces the actor's primitive and pushes a hit onto the results
    FCheckResult* LineCheckActor(AActor* Actor, FCollisionOctree* Octree)
    {
        FCheckResult TestHit(0.f);
        if (Actor->GetPrimitive()->LineCheck(TestHit, Actor, Octree->ChkEnd, Octree->ChkStart, Octree->ChkExtent,
                Octree->ChkExtraNodeFlags, Octree->ChkTraceFlags) != 0)
            return nullptr;
        FCheckResult* NewResult = new (Octree->ChkMem->PushBytes(sizeof(FCheckResult), 16)) FCheckResult(TestHit);
        NewResult->Next = Octree->ChkResult;
        Octree->ChkResult = NewResult;
        return NewResult;
    }
}

FCollisionHashBase* GNewCollisionHash()
{
    return new FCollisionOctree;
}

// ---------------------------------------------------------------------------------------------- nodes

FOctreeNode::~FOctreeNode()
{
    delete[] Children;
    Children = nullptr;
}

void FOctreeNode::SingleNodeFilter(AActor* Actor, FCollisionOctree* Octree, const FPlane* Bounds)
{
    const INT Child = FindChild(*Bounds, Actor->OctreeBox);
    if (!Children || Child == INDEX_NONE)
    {
        StoreActor(Actor, Octree, Bounds);
        return;
    }
    const FPlane Sub = ChildBounds(*Bounds, Child);
    Children[Child].SingleNodeFilter(Actor, Octree, &Sub);
}

void FOctreeNode::MultiNodeFilter(AActor* Actor, FCollisionOctree* Octree, const FPlane* Bounds)
{
    if (Children)
    {
        // the part of the box inside this node, against the node's volume
        const FBox& Box = Actor->OctreeBox;
        const FLOAT MaxZ = Min(Box.Max.Z, Bounds->Z + Bounds->W);
        const FLOAT MaxY = Min(Box.Max.Y, Bounds->W + Bounds->Y);
        const FLOAT MaxX = Min(Box.Max.X, Bounds->X + Bounds->W);
        const FLOAT MinZ = Max(Box.Min.Z, Bounds->Z - Bounds->W);
        const FLOAT MinY = Max(Box.Min.Y, Bounds->Y - Bounds->W);
        const FLOAT MinX = Max(Box.Min.X, Bounds->X - Bounds->W);
        const FLOAT W = Bounds->W;
        if ((MaxZ - MinZ) * (MaxY - MinY) * (MaxX - MinX) / (W * W * W * 8.f) < 0.125f)
        {
            for (INT Child = 7; Child >= 0; Child--)
            {
                if (ChildOverlaps(*Bounds, Box, Child))
                {
                    const FPlane Sub = ChildBounds(*Bounds, Child);
                    Children[Child].MultiNodeFilter(Actor, Octree, &Sub);
                }
            }
            return;
        }
    }
    StoreActor(Actor, Octree, Bounds);
}

void FOctreeNode::StoreActor(AActor* Actor, FCollisionOctree* Octree, const FPlane* Bounds)
{
    if (Actors.Num() < MaxActorsPerNode || Children || Bounds->W * 0.5f <= MinNodeSize)
    {
        Actors.AddItem(Actor);
        Actor->OctreeNodes.AddItem(this);
        return;
    }

    // split, then filter this node's actors and the new one into the children
    Children = new FOctreeNode[8];
    TArray<AActor*> PendingActors(Actors);
    PendingActors.AddItem(Actor);
    Actors.Empty();
    for (INT i = 0; i < PendingActors.Num(); i++)
    {
        AActor* Pending = PendingActors[i];
        Pending->OctreeNodes.RemoveItem(this);
        if (Pending->bWasSNFiltered)
            SingleNodeFilter(Pending, Octree, Bounds);
        else
            MultiNodeFilter(Pending, Octree, Bounds);
    }
}

void FOctreeNode::RemoveAllActors(FCollisionOctree* Octree)
{
    while (Actors.Num())
    {
        AActor* Actor = Actors[0];
        if (Actor->OctreeNodes.Num() < 1)
        {
            Actors.RemoveItem(Actor);
            GLog->Logf(TEXT("Actor (%s) in Octree, but Actor->OctreeNodes empty."), Actor->GetName());
        }
        else
        {
            Octree->RemoveActor(Actor);
        }
    }
    if (Children)
    {
        for (INT i = 0; i < 8; i++)
            Children[i].RemoveAllActors(Octree);
    }
}

void FOctreeNode::CheckIsEmpty()
{
    for (INT i = 0; i < Actors.Num(); i++)
        GLog->Logf(TEXT("Octree Warning (~FOctreeNode): %s Still In Node."), Actors[i]->GetName());
    if (Children)
    {
        for (INT i = 0; i < 8; i++)
            Children[i].CheckIsEmpty();
    }
}

void FOctreeNode::Serialize(FArchive& Ar)
{
    Actors.CountBytes(Ar);
    if (Children)
    {
        Ar.CountBytes(Children, 8 * sizeof(FOctreeNode));
        for (INT i = 0; i < 8; i++)
            Children[i].Serialize(Ar);
    }
}

void FOctreeNode::ActorPointCheck(FCollisionOctree* Octree, const FPlane* Bounds)
{
    for (INT i = 0; i < Actors.Num(); i++)
    {
        AActor* Actor = Actors[i];
        // each actor is tested once per check, however many nodes hold it
        if (!Actor->bBlockNonZeroExtentTraces || Actor->CollisionTag == static_cast<INT>(Octree->CollisionTag)
            || !Actor->ShouldTrace(nullptr, Octree->ChkTraceFlags))
            continue;
        Actor->CollisionTag = Octree->CollisionTag;
        if (!BoxesIntersect(Actor->OctreeBox, Octree->ChkBox))
            continue;
        FCheckResult TestHit(1.f);
        if (Actor->GetPrimitive()->PointCheck(TestHit, Actor, Octree->ChkStart, Octree->ChkExtent, 0) == 0)
        {
            FCheckResult* NewResult = new (Octree->ChkMem->PushBytes(sizeof(FCheckResult), 16)) FCheckResult(TestHit);
            NewResult->Next = Octree->ChkResult;
            Octree->ChkResult = NewResult;
            // 0x200 asks for one hit
            if (Octree->ChkTraceFlags & 0x200)
                return;
        }
    }
    if (Children)
    {
        for (INT Child = 7; Child >= 0; Child--)
        {
            if (ChildOverlaps(*Bounds, Octree->ChkBox, Child))
            {
                const FPlane Sub = ChildBounds(*Bounds, Child);
                Children[Child].ActorPointCheck(Octree, &Sub);
            }
        }
    }
}

void FOctreeNode::ActorRadiusCheck(FCollisionOctree* Octree, const FPlane* Bounds, UClass* Class)
{
    for (INT i = 0; i < Actors.Num(); i++)
    {
        AActor* Actor = Actors[i];
        if (Actor->CollisionTag == static_cast<INT>(Octree->CollisionTag) || (Class && !Actor->IsA(Class)))
            continue;
        Actor->CollisionTag = Octree->CollisionTag;
        // only the box centre has to be in range
        if ((Actor->OctreeBox.GetCenter() - Octree->ChkStart).SizeSquared() < Octree->ChkRadiusSquared)
        {
            FCheckResult* NewResult = new (Octree->ChkMem->PushBytes(sizeof(FCheckResult), 16)) FCheckResult();
            NewResult->Actor = Actor;
            NewResult->Next = Octree->ChkResult;
            Octree->ChkResult = NewResult;
        }
    }
    if (Children)
    {
        for (INT Child = 7; Child >= 0; Child--)
        {
            if (ChildOverlaps(*Bounds, Octree->ChkBox, Child))
            {
                const FPlane Sub = ChildBounds(*Bounds, Child);
                Children[Child].ActorRadiusCheck(Octree, &Sub, Class);
            }
        }
    }
}

void FOctreeNode::ActorOverlapCheck(FCollisionOctree* Octree, const FPlane* Bounds)
{
    for (INT i = 0; i < Actors.Num(); i++)
    {
        AActor* Actor = Actors[i];
        if (Actor == Octree->ChkActor || Actor->CollisionTag == static_cast<INT>(Octree->CollisionTag))
            continue;
        Actor->CollisionTag = Octree->CollisionTag;
        if (Octree->ChkBlockKarma && !Actor->bBlockKarma)
            continue;
        if (BoxesIntersect(Actor->OctreeBox, Octree->ChkBox))
        {
            FCheckResult* NewResult = new (Octree->ChkMem->PushBytes(sizeof(FCheckResult), 16)) FCheckResult();
            NewResult->Actor = Actor;
            NewResult->Next = Octree->ChkResult;
            Octree->ChkResult = NewResult;
        }
    }
    if (Children)
    {
        for (INT Child = 7; Child >= 0; Child--)
        {
            if (ChildOverlaps(*Bounds, Octree->ChkBox, Child))
            {
                const FPlane Sub = ChildBounds(*Bounds, Child);
                Children[Child].ActorOverlapCheck(Octree, &Sub);
            }
        }
    }
}

void FOctreeNode::ActorEncroachmentCheck(FCollisionOctree* Octree, const FPlane* Bounds)
{
    for (INT i = 0; i < Actors.Num(); i++)
    {
        AActor* Actor = Actors[i];
        if (Actor->CollisionTag == static_cast<INT>(Octree->CollisionTag) || Actor->IsJoinedTo(Octree->ChkActor)
            || !Actor->ShouldTrace(Octree->ChkActor, Octree->ChkTraceFlags))
            continue;
        // world geometry never stops an encroacher, and is left for a later node to skip again
        if (Octree->ChkActor->IsEncroacher() && Actor->bWorldGeometry)
            continue;
        Actor->CollisionTag = Octree->CollisionTag;
        if (!BoxesIntersect(Actor->OctreeBox, Octree->ChkBox))
            continue;
        FCheckResult TestHit(1.f);
        if (Octree->ChkActor->IsOverlapping(Actor, &TestHit))
        {
            TestHit.Actor = Actor;
            TestHit.Primitive = nullptr;
            FCheckResult* NewResult = new (Octree->ChkMem->PushBytes(sizeof(FCheckResult), 16)) FCheckResult(TestHit);
            NewResult->Next = Octree->ChkResult;
            Octree->ChkResult = NewResult;
        }
    }
    if (Children)
    {
        for (INT Child = 7; Child >= 0; Child--)
        {
            if (ChildOverlaps(*Bounds, Octree->ChkBox, Child))
            {
                const FPlane Sub = ChildBounds(*Bounds, Child);
                Children[Child].ActorEncroachmentCheck(Octree, &Sub);
            }
        }
    }
}

void FOctreeNode::ActorZeroExtentLineCheck(FCollisionOctree* Octree, FLOAT tx0, FLOAT ty0, FLOAT tz0, FLOAT tx1, FLOAT ty1,
    FLOAT tz1, const FPlane* Bounds)
{
    // the node is behind the start, or after the end or the nearest hit when only that is wanted
    if (tx1 < 0.f || ty1 < 0.f || tz1 < 0.f)
        return;
    FLOAT MaxTime = 1.f;
    if ((Octree->ChkTraceFlags & 0x400) && Octree->ChkFirstResult)
        MaxTime = Octree->ChkFirstResult->Time;
    if (tx0 > MaxTime || ty0 > MaxTime || tz0 > MaxTime)
        return;

    for (INT i = 0; i < Actors.Num(); i++)
    {
        AActor* Actor = Actors[i];
        if (!ShouldLineCheckFirst(Actor, Octree, 1))
            continue;
        if (!LineBoxIntersect(Actor->OctreeBox.GetCenter(), Octree->ChkStart, Octree->ChkDir, Octree->ChkOneOverDir,
                Actor->OctreeBox.GetExtent()))
            continue;
        if (!ShouldLineCheckRest(Actor, Octree))
            continue;
        FCheckResult* NewResult = LineCheckActor(Actor, Octree);
        if (!NewResult)
            continue;
        if (!Octree->ChkFirstResult || NewResult->Time < Octree->ChkFirstResult->Time)
            Octree->ChkFirstResult = NewResult;
        if (Octree->ChkTraceFlags & 0x200)
            return;
    }
    if (!Children)
        return;

    // the times the ray crosses this node's centre planes; a parallel ray crosses never, on one side or the other
    FLOAT txm = (tx0 + tx1) * 0.5f;
    FLOAT tym = (ty0 + ty1) * 0.5f;
    FLOAT tzm = (tz0 + tz1) * 0.5f;
    const INT Parallel = Octree->ParallelAxes;
    if (Parallel)
    {
        if (Parallel & 4)
            txm = Bounds->X > Octree->RayOrigin.X ? FLT_MAX : -FLT_MAX;
        if (Parallel & 2)
            tym = Bounds->Y > Octree->RayOrigin.Y ? FLT_MAX : -FLT_MAX;
        if (Parallel & 1)
            tzm = Bounds->Z > Octree->RayOrigin.Z ? FLT_MAX : -FLT_MAX;
    }

    // the first child is picked by the plane the ray entered through
    INT Child = 0;
    if (tx0 > ty0 && tx0 > tz0)
    {
        if (tx0 > tym)
            Child = 2;
        if (tx0 > tzm)
            Child |= 1;
    }
    else if (tx0 <= ty0 && ty0 > tz0)
    {
        if (ty0 > txm)
            Child = 4;
        if (ty0 > tzm)
            Child |= 1;
    }
    else
    {
        if (tz0 > txm)
            Child = 4;
        if (tz0 > tym)
            Child |= 2;
    }

    // child numbers are in the mirrored space; NodeTransform turns them back
    const INT Transform = Octree->NodeTransform;
    while (Child < 8)
    {
        const INT Real = Transform ^ Child;
        const FPlane Sub = ChildBounds(*Bounds, Real);
        FOctreeNode& Node = Children[Real];
        switch (Child)
        {
        case 0:
            Node.ActorZeroExtentLineCheck(Octree, tx0, ty0, tz0, txm, tym, tzm, &Sub);
            Child = NextChild(txm, 4, tym, 2, tzm, 1);
            break;
        case 1:
            Node.ActorZeroExtentLineCheck(Octree, tx0, ty0, tzm, txm, tym, tz1, &Sub);
            Child = NextChild(txm, 5, tym, 3, tz1, 8);
            break;
        case 2:
            Node.ActorZeroExtentLineCheck(Octree, tx0, tym, tz0, txm, ty1, tzm, &Sub);
            Child = NextChild(txm, 6, ty1, 8, tzm, 3);
            break;
        case 3:
            Node.ActorZeroExtentLineCheck(Octree, tx0, tym, tzm, txm, ty1, tz1, &Sub);
            Child = NextChild(txm, 7, ty1, 8, tz1, 8);
            break;
        case 4:
            Node.ActorZeroExtentLineCheck(Octree, txm, ty0, tz0, tx1, tym, tzm, &Sub);
            Child = NextChild(tx1, 8, tym, 6, tzm, 5);
            break;
        case 5:
            Node.ActorZeroExtentLineCheck(Octree, txm, ty0, tzm, tx1, tym, tz1, &Sub);
            Child = NextChild(tx1, 8, tym, 7, tz1, 8);
            break;
        case 6:
            Node.ActorZeroExtentLineCheck(Octree, txm, tym, tz0, tx1, ty1, tzm, &Sub);
            Child = NextChild(tx1, 8, ty1, 8, tzm, 7);
            break;
        case 7:
            Node.ActorZeroExtentLineCheck(Octree, txm, tym, tzm, tx1, ty1, tz1, &Sub);
            Child = 8;
            break;
        }
    }
}

void FOctreeNode::ActorNonZeroExtentLineCheck(FCollisionOctree* Octree, const FPlane* Bounds)
{
    for (INT i = 0; i < Actors.Num(); i++)
    {
        AActor* Actor = Actors[i];
        if (!ShouldLineCheckFirst(Actor, Octree, 0))
            continue;
        // the actor's box grown by the extent, against the line
        if (!LineBoxIntersect(Actor->OctreeBox.GetCenter(), Octree->ChkStart, Octree->ChkDir, Octree->ChkOneOverDir,
                Actor->OctreeBox.GetExtent() + Octree->ChkExtent))
            continue;
        if (!ShouldLineCheckRest(Actor, Octree))
            continue;
        if (LineCheckActor(Actor, Octree) && (Octree->ChkTraceFlags & 0x200))
            return;
    }
    if (!Children)
        return;

    for (INT Child = 7; Child >= 0; Child--)
    {
        if (!ChildOverlaps(*Bounds, Octree->ChkBox, Child))
            continue;
        const FPlane Sub = ChildBounds(*Bounds, Child);
        const FVector HalfSize = Octree->ChkExtent + FVector(Sub.W, Sub.W, Sub.W);
        if (!LineBoxIntersect(Sub, Octree->ChkStart, Octree->ChkDir, Octree->ChkOneOverDir, HalfSize))
            continue;
        Children[Child].ActorNonZeroExtentLineCheck(Octree, &Sub);
        if (Octree->ChkResult && (Octree->ChkTraceFlags & 0x200))
            return;
    }
}

// ---------------------------------------------------------------------------------------------- octree

FCollisionOctree::FCollisionOctree()
    : RootNode(new FOctreeNode)
    , CollisionTag(0x1fffffff)
    , UnknownA4()
{
}

FCollisionOctree::~FCollisionOctree()
{
    RootNode->RemoveAllActors(this);
    delete RootNode;
}

void FCollisionOctree::AddActor(AActor* Actor)
{
    if (!Actor || Actor->bDeleteMe || Actor->bPendingDelete)
        return;
    if (IsNan(Actor->Location))
    {
        GLog->Logf(TEXT("Octree Warning (AddActor): %s Has Invalid Location."), Actor->GetName());
        return;
    }
    if (Actor->OctreeNodes.Num() > 0)
    {
        GLog->Logf(TEXT("Octree Warning (AddActor): %s Already In Octree."), Actor->GetName());
        RemoveActor(Actor);
    }

    Actor->OctreeBox = Actor->GetPrimitive()->GetCollisionBoundingBox(Actor);
    Actor->OctreeBox = Actor->OctreeBox.ExpandBy(4.2f);
    const FBox& Box = Actor->OctreeBox;
    const FLOAT WorldMax = RootNodeBounds.W;
    // actors entirely outside the world are left out
    if (Box.Max.X >= -WorldMax && Box.Min.X <= WorldMax && Box.Max.Y >= -WorldMax && Box.Min.Y <= WorldMax
        && Box.Max.Z >= -WorldMax && Box.Min.Z <= WorldMax)
    {
        if (Box.Max.X - Box.Min.X > 100000.f || Box.Max.Y - Box.Min.Y > 100000.f || Box.Max.Z - Box.Min.Z > 100000.f)
        {
            GLog->Logf(TEXT("Collision Geometry Warning: %s Has Bad Geometry."), *Actor->GetDescription());
            return;
        }
        // static actors go in every node they touch, others in one node
        if (!Actor->bStatic)
        {
            Actor->bWasSNFiltered = 1;
            RootNode->SingleNodeFilter(Actor, this, &RootNodeBounds);
        }
        else
        {
            Actor->bWasSNFiltered = 0;
            RootNode->MultiNodeFilter(Actor, this, &RootNodeBounds);
        }
    }
    Actor->ColLocation = Actor->Location;
}

void FCollisionOctree::RemoveActor(AActor* Actor)
{
    if (!Actor)
        return;
    if (!Actor->bDeleteMe && Actor->Location != Actor->ColLocation)
    {
        if (IsNan(Actor->ColLocation))
            GLog->Logf(TEXT("Octree Warning (RemoveActor): %s has invalid ColLocation"), Actor->GetName());
        GLog->Logf(TEXT("Octree Warning (RemoveActor): %s moved without proper hashing"), Actor->GetName());
    }
    for (INT i = 0; i < Actor->OctreeNodes.Num(); i++)
    {
        if (Actor->OctreeNodes[i])
            Actor->OctreeNodes[i]->Actors.RemoveItem(Actor);
    }
    Actor->OctreeNodes.Empty();
}

FCheckResult* FCollisionOctree::ActorLineCheck(FMemStack& Mem, const FVector& End, const FVector& Start, const FVector& Extent, DWORD TraceFlags, DWORD ExtraNodeFlags, AActor* SourceActor)
{
    // port: every 30 s, what a line check walks
    if (GPortProfileOn && (++GPortOctreeChecks & 1023) == 0)
    {
        static DOUBLE Next = 0.0;
        const DOUBLE Now = appSeconds();
        if (Now >= Next)
        {
            if (Next != 0.0)
                GLog->Logf(TEXT("octree line checks in 30 s: %d, %.1f actors visited and %.1f boxes met per check"), GPortOctreeChecks,
                    GPortOctreeVisited / static_cast<FLOAT>(GPortOctreeChecks), GPortOctreeBoxed / static_cast<FLOAT>(GPortOctreeChecks));
            Next = Now + 30.0;
            GPortOctreeChecks = GPortOctreeVisited = GPortOctreeBoxed = 0;
        }
    }
    CollisionTag++;
    ChkResult = nullptr;
    ChkMem = &Mem;
    ChkEnd = End;
    ChkStart = Start;
    ChkExtent = Extent;
    ChkTraceFlags = TraceFlags;
    ChkExtraNodeFlags = ExtraNodeFlags;
    ChkActor = SourceActor;
    ChkDir = End - Start;
    ChkOneOverDir = FVector(1.f / ChkDir.X, 1.f / ChkDir.Y, 1.f / ChkDir.Z);
    ChkFirstResult = nullptr;

    if (Extent.X == 0.f && Extent.Y == 0.f && Extent.Z == 0.f)
    {
        // mirror the ray so it runs along +X, +Y and +Z, then walk it in order
        FVector Dir = ChkDir;
        RayOrigin = ChkStart;
        NodeTransform = 0;
        ParallelAxes = 0;
        if (Dir.X < 0.f)
        {
            RayOrigin.X = -RayOrigin.X;
            Dir.X = -Dir.X;
            NodeTransform = 4;
        }
        if (Dir.Y < 0.f)
        {
            NodeTransform |= 2;
            RayOrigin.Y = -RayOrigin.Y;
            Dir.Y = -Dir.Y;
        }
        if (Dir.Z < 0.f)
        {
            NodeTransform |= 1;
            RayOrigin.Z = -RayOrigin.Z;
            Dir.Z = -Dir.Z;
        }

        // the times the ray enters and leaves the root on each axis
        const FPlane& Root = RootNodeBounds;
        FLOAT tx0, tx1, ty0, ty1, tz0, tz1;
        if (Dir.X > 0.f)
        {
            tx0 = (Root.X - Root.W - RayOrigin.X) * (1.f / Dir.X);
            tx1 = (Root.W + Root.X - RayOrigin.X) * (1.f / Dir.X);
        }
        else
        {
            tx0 = SignedInfinity(Root.X - Root.W - RayOrigin.X);
            tx1 = SignedInfinity(Root.W + Root.X - RayOrigin.X);
            ParallelAxes = 4;
        }
        if (Dir.Y > 0.f)
        {
            ty0 = (Root.Y - Root.W - RayOrigin.Y) * (1.f / Dir.Y);
            ty1 = (Root.Y + Root.W - RayOrigin.Y) * (1.f / Dir.Y);
        }
        else
        {
            ty0 = SignedInfinity(Root.Y - Root.W - RayOrigin.Y);
            ty1 = SignedInfinity(Root.Y + Root.W - RayOrigin.Y);
            ParallelAxes |= 2;
        }
        if (Dir.Z > 0.f)
        {
            tz0 = (Root.Z - Root.W - RayOrigin.Z) * (1.f / Dir.Z);
            tz1 = (Root.Z + Root.W - RayOrigin.Z) * (1.f / Dir.Z);
        }
        else
        {
            tz0 = SignedInfinity(Root.Z - Root.W - RayOrigin.Z);
            tz1 = SignedInfinity(Root.Z + Root.W - RayOrigin.Z);
            ParallelAxes |= 1;
        }

        // the Xbox takes the largest exit time, not the smallest
        if (Max(Max(tx1, ty1), tz1) > Max(Max(tx0, ty0), tz0))
            RootNode->ActorZeroExtentLineCheck(this, tx0, ty0, tz0, tx1, ty1, tz1, &RootNodeBounds);
        // 0x400 asks for the nearest hit only
        if (TraceFlags & 0x400)
        {
            ChkResult = ChkFirstResult;
            if (ChkResult)
                ChkResult->Next = nullptr;
        }
    }
    else
    {
        ChkBox.Min = ChkBox.Max = FVector(0.f, 0.f, 0.f);
        ChkBox.IsValid = 0;
        ChkBox += Start;
        ChkBox += End;
        ChkBox.Min = ChkBox.Min - Extent;
        ChkBox.Max = ChkBox.Max + Extent;
        RootNode->ActorNonZeroExtentLineCheck(this, &RootNodeBounds);
    }

    if (ChkResult && (TraceFlags & 0x400))
        return FindFirstResult(ChkResult);
    return ChkResult;
}

FCheckResult* FCollisionOctree::ActorPointCheck(FMemStack& Mem, const FVector& Location, const FVector& Extent, DWORD TraceFlags,
    DWORD ExtraNodeFlags, UBOOL bSingleResult)
{
    CollisionTag++;
    ChkResult = nullptr;
    ChkMem = &Mem;
    ChkStart = Location;
    ChkExtent = Extent;
    ChkTraceFlags = TraceFlags;
    ChkExtraNodeFlags = ExtraNodeFlags;
    if (bSingleResult)
        ChkTraceFlags |= 0x200;
    ChkBox.Min = ChkStart - ChkExtent;
    ChkBox.Max = ChkExtent + ChkStart;
    ChkBox.IsValid = 1;
    RootNode->ActorPointCheck(this, &RootNodeBounds);
    return ChkResult;
}

FCheckResult* FCollisionOctree::ActorRadiusCheck(FMemStack& Mem, const FVector& Location, FLOAT Radius, DWORD ExtraNodeFlags, UClass* Class)
{
    CollisionTag++;
    ChkResult = nullptr;
    ChkMem = &Mem;
    ChkStart = Location;
    ChkExtraNodeFlags = ExtraNodeFlags;
    ChkRadiusSquared = Radius * Radius;
    ChkBox.Min = Location - FVector(Radius, Radius, Radius);
    ChkBox.Max = Location + FVector(Radius, Radius, Radius);
    ChkBox.IsValid = 1;
    RootNode->ActorRadiusCheck(this, &RootNodeBounds, Class);
    return ChkResult;
}

FCheckResult* FCollisionOctree::ActorEncroachmentCheck(FMemStack& Mem, AActor* Actor, const FVector& Location, const FRotator& Rotation,
    DWORD TraceFlags, DWORD ExtraNodeFlags)
{
    CollisionTag++;
    ChkResult = nullptr;
    ChkMem = &Mem;
    ChkTraceFlags = TraceFlags;
    ChkExtraNodeFlags = ExtraNodeFlags;
    ChkActor = Actor;

    // the actor's box at the test position
    const FVector OldLocation = Actor->Location;
    const FRotator OldRotation = Actor->Rotation;
    Actor->Location = Location;
    Actor->Rotation = Rotation;
    ChkBox = Actor->GetPrimitive()->GetCollisionBoundingBox(Actor);
    if (ChkBox.IsValid)
        RootNode->ActorEncroachmentCheck(this, &RootNodeBounds);
    Actor->Location = OldLocation;
    Actor->Rotation = OldRotation;
    return ChkResult;
}

FCheckResult* FCollisionOctree::ActorOverlapCheck(FMemStack& Mem, AActor* Actor, const FBox* Box, UBOOL bBlockKarma)
{
    CollisionTag++;
    ChkResult = nullptr;
    ChkBox = *Box;
    ChkActor = Actor;
    ChkMem = &Mem;
    ChkBlockKarma = bBlockKarma;
    if (ChkBox.IsValid)
        RootNode->ActorOverlapCheck(this, &RootNodeBounds);
    return ChkResult;
}

// 0x001d215d. multi node actors are looked for in every child the box does not cover.
void FOctreeNode::FindNodes(const FBox& Box, UBOOL bMultiNode, TArray<FOctreeNode*>& Nodes, const FPlane* Bounds)
{
    if (bMultiNode)
    {
        if (Children
            && (Box.Min.X > Bounds->X - Bounds->W || Bounds->X + Bounds->W > Box.Max.X
                || Box.Min.Y > Bounds->Y - Bounds->W || Bounds->Y + Bounds->W > Box.Max.Y
                || Box.Min.Z > Bounds->Z - Bounds->W || Bounds->Z + Bounds->W > Box.Max.Z))
        {
            for (INT Child = 0; Child < 8; Child++)
            {
                const FPlane Sub = ChildBounds(*Bounds, Child);
                Children[Child].FindNodes(Box, 1, Nodes, &Sub);
            }
            return;
        }
    }
    else if (Children && FindChild(*Bounds, Box) != INDEX_NONE)
    {
        for (INT Child = 7; Child >= 0; Child--)
        {
            if (ChildOverlaps(*Bounds, Box, Child))
            {
                const FPlane Sub = ChildBounds(*Bounds, Child);
                Children[Child].FindNodes(Box, 0, Nodes, &Sub);
            }
        }
        return;
    }
    Nodes.AddItem(this);
}

// 0x001d24d4
void FCollisionOctree::CheckActorLocations(ULevel* Level)
{
    for (INT i = 0; i < Level->Actors.Num(); i++)
    {
        AActor* Actor = Level->Actors[i];
        if (!Actor || !Actor->bCollideActors || Actor->bDeleteMe)
            continue;
        TArray<FOctreeNode*> Nodes;
        RootNode->FindNodes(Actor->OctreeBox, !Actor->bWasSNFiltered, Nodes, &RootNodeBounds);
        // 0x001d18bc
        UBOOL bInSync = 1;
        for (INT n = 0; n < Nodes.Num() && bInSync; n++)
        {
            bInSync = 0;
            for (INT m = 0; m < Actor->OctreeNodes.Num() && !bInSync; m++)
                bInSync = Nodes[n] == Actor->OctreeNodes[m];
        }
        if (!bInSync)
            GLog->Logf(TEXT("Octree Warning: Actor %s not in sync with Octree."), Actor->GetName());
    }
}

void FCollisionOctree::Serialize(FArchive& Ar)
{
    Ar.CountBytes(this, sizeof(FCollisionOctree));
    if (!Ar.IsLoading() && !Ar.IsSaving() && RootNode)
    {
        Ar.CountBytes(RootNode, sizeof(FOctreeNode));
        RootNode->Serialize(Ar);
    }
}
