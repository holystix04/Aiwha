#include "EngineClasses.h"
#include "UnAudio.h"
#include "UnRender.h"
#include "UnEngineGlobals.h"
#include "Karma.h"

void KTermActorKarma(AActor* Actor);
#include "FConfigCacheIni.h"
#include "UnPath.h"
#include "UnProfile.h"
#include "PortProfile.h"

void KSetActorListed(AActor* Actor, UBOOL bListed);
void KCloseActorPairs(AActor* Actor);

UPrimitive* AActor::GetPrimitive()
{
    if (Mesh)
        return Mesh;
    if (StaticMesh)
        return StaticMesh;
    if (AntiPortal)
        return AntiPortal;
    return XLevel->Engine ? XLevel->Engine->Cylinder : nullptr;
}

// 0x0007e27c
McdModel* AActor::getKModel() const
{
    return KParams ? KParams->KarmaData : nullptr;
}

void AActor::Destroy()
{
    if (GEngine && GEngine->Client && GEngine->Client->Viewports.Num() && GEngine->Client->Viewports[0])
    {
        APlayerController* Player = GEngine->Client->Viewports[0]->Actor;
        if (Player && Player->Helmet)
        {
            // 0x000cb85b
            UHelmet* Helmet = Player->Helmet;
            if (Helmet->ObjectiveActor == this)
            {
                Helmet->ObjectiveActor = nullptr;
                Helmet->bShowObjectiveTracker = 0;
                Helmet->mCachedObjectiveVisInfo.mfElapsedVisCheckTime = Helmet->VisCheckFrequency;
            }
            for (INT i = 0; i < 20; i++)
                if (Helmet->mCachedMarkerVisInfo[i].mpActor == this)
                    Helmet->mCachedMarkerVisInfo[i].mpActor = nullptr;
        }
    }
    if (bCorona)
        GCoronas.Remove(this);

    for (INT i = Projectors.Num(); i > 0; i = Projectors.Num())
    {
        FProjectorRenderInfo* Info = Projectors[i - 1];
        if (--Info->ReferenceCount == 0)
            delete Info;
        Projectors.Remove(i - 1);
    }
    for (INT i = 0; i < StaticMeshProjectors.Num(); i++)
    {
        FStaticMeshProjectorRenderInfo* Entry = StaticMeshProjectors[i];
        FProjectorRenderInfo* Info = Entry->RenderInfo;
        if (--Info->ReferenceCount == 0)
            delete Info;
        delete Entry;
    }
    StaticMeshProjectors.Empty();

    if (LightRenderData)
    {
        delete LightRenderData;
        LightRenderData = nullptr;
    }
    if (ActorRenderData)
    {
        delete ActorRenderData;
        ActorRenderData = nullptr;
    }
    KTermActorKarma(this);

    if (!GIsGarbageCollecting && KParams && GetClass())
    {
        AActor* Default = static_cast<AActor*>(GetClass()->DefaultsClass->GetDefaultObject());
        if (Default && KParams != Default->KParams)
        {
            delete KParams;
            KParams = nullptr;
        }
    }

    if (OctreeNodes.Num())
    {
        if (XLevel && XLevel->Hash)
            XLevel->Hash->RemoveActor(this);
        else
            GLog->Logf(TEXT("Destroying Actor (%s) that is in Octree - but can't find Octree."), GetName());
    }
    if (GEngine && GEngine->GRenDev)
        GEngine->GRenDev->ResourceMem(nullptr, this);
    Super::Destroy();
}

// 0x0010b947
void AActor::Serialize(FArchive& Ar)
{
    // tagged properties only hold LightRadius when it differs from the defaults, so a negative marker shows whether
    // it was loaded
    const FLOAT OldLightRadius = LightRadius;
    if (Ar.IsLoading())
        LightRadius = -1.f;
    if (Ar.IsSaving())
    {
        if (ULodMeshInstance* LodInstance = Cast<ULodMeshInstance>(MeshInstance))
        {
            // playing channels go into SimAnim in order; the slots left over are cleared.
            INT Used = 0;
            for (INT Channel = 0; Channel < LodInstance->Channels.Num(); Channel++)
            {
                if (LodInstance->Channels[Channel].Sequence != NAME_None)
                    ReplicateAnim(Used++, Channel, LodInstance->Channels[Channel], 0);
            }
            for (; Used < 6; Used++)
                SimAnim[Used].AnimSequence = NAME_None;
        }
    }
    Super::Serialize(Ar);
    if (!Ar.IsLoading())
    {
        if (!Ar.IsSaving())
            Ar << Projectors << StaticMeshProjectors;
    }
    else
    {
        if (LightRadius < 0.f)
            LightRadius = OldLightRadius;
        else if (Ar.Ver() < 129)
            LightRadius *= 25.f;
        // only LE_StaticSpot and LE_Spotlight keep their cone from older packages
        if (Ar.Ver() < 129 && LightEffect != 12 && LightEffect != 8)
            LightCone = 0;
    }
    if (ActorRenderData)
        Ar.CountBytes(ActorRenderData, 0x144);
    if (LightRenderData)
        Ar.CountBytes(LightRenderData, 0x4c);
}

void AActor::SetOwner(AActor* NewOwner)
{
    if (Owner)
        Owner->eventLostChild(this);
    Owner = NewOwner;
    if (NewOwner)
        NewOwner->eventGainedChild(this);
    bNetDirty = 1;
}

void AActor::ClearRenderData()
{
    RenderRevision++;
    if (AntiPortal)
    {
        for (INT i = 0; i < Leaves.Num(); i++)
            XLevel->Unknown1100[XLevel->Model->UnknownA4[Leaves[i]].Unknown0].RemoveItem(this);
    }
}

// 0x000dfe18
void AActor::execClearRenderData(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    ClearRenderData();
}

// 0x000dfce2
void AActor::execSetStaticMesh(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UStaticMesh, NewStaticMesh);
    P_FINISH;
    if (StaticMesh != NewStaticMesh)
        SetStaticMesh(NewStaticMesh);
}

void AActor::UpdateRelativeRotation()
{
    if (!Base || Base->bWorldGeometry || AttachmentBone != NAME_None)
        return;
    const FMatrix BaseMatrix = FRotationTranslationMatrix(Base->Rotation, FVector(0.f, 0.f, 0.f));
    FMatrix InvBase;
    for (INT i = 0; i < 4; i++)
        for (INT j = 0; j < 4; j++)
            InvBase.M[i][j] = BaseMatrix.M[j][i];
    RelativeRotation = (FRotationTranslationMatrix(Rotation, FVector(0.f, 0.f, 0.f)) * InvBase).Rotator();
}

UBOOL AActor::Move(const FVector& Delta)
{
    FCheckResult Hit(1.f);
    return XLevel->MoveActor(this, Delta, Rotation, Hit);
}

// the xbox builds the coordinates one rotation axis at a time; the rotation matrix gives the same axes
FCoords AActor::ToWorld() const
{
    const FMatrix M = FRotationTranslationMatrix(Rotation, FVector(0.f, 0.f, 0.f));
    const FVector Origin(-(M.M[0][0] * Location.X + M.M[0][1] * Location.Y + M.M[0][2] * Location.Z),
        -(M.M[1][0] * Location.X + M.M[1][1] * Location.Y + M.M[1][2] * Location.Z),
        -(M.M[2][0] * Location.X + M.M[2][1] * Location.Y + M.M[2][2] * Location.Z));
    return FCoords(Origin, FVector(M.M[0][0], M.M[1][0], M.M[2][0]), FVector(M.M[0][1], M.M[1][1], M.M[2][1]),
        FVector(M.M[0][2], M.M[1][2], M.M[2][2]));
}

UBOOL AActor::SetRotation(const FRotator& NewRotation)
{
    if (NewRotation == Rotation)
        return 1;
    FCheckResult Hit(1.f);
    return XLevel->MoveActor(this, FVector(0.f, 0.f, 0.f), NewRotation, Hit);
}

void APawn::NotifyBumpEx(AActor* Other)
{
    if (Controller)
    {
        Other->PostStimulusToIndividual(0x17, Controller);
        if (Controller->eventNotifyBump(Other))
            return;
    }
    eventBump(Other);
}

UPrimitive* ABrush::GetPrimitive()
{
    if (Brush)
        return Brush;
    return XLevel->Engine ? XLevel->Engine->Cylinder : nullptr;
}

UPrimitive* AFluidSurfaceInfo::GetPrimitive()
{
    if (!Primitive)
    {
        Primitive = static_cast<UFluidSurfacePrimitive*>(
            StaticConstructObject(UFluidSurfacePrimitive::StaticClass(), GetOuter(), NAME_None, 0, nullptr, GError));
        Primitive->Info = this;
    }
    return Primitive;
}

namespace
{
    // 0x00461d20. one primitive shared by every projector.
    UPrimitive* GProjectorPrimitive;
}

UPrimitive* AProjector::GetPrimitive()
{
    if (!GProjectorPrimitive)
        GProjectorPrimitive = static_cast<UPrimitive*>(StaticConstructObject(UProjectorPrimitive::StaticClass(), ANY_PACKAGE, NAME_None, 0, nullptr, GError));
    return GProjectorPrimitive;
}

void UProjectorPrimitive::Destroy()
{
    GProjectorPrimitive = nullptr;
    Super::Destroy();
}

UPrimitive* ATerrainInfo::GetPrimitive()
{
    if (!Sectors.Num())
        return AActor::GetPrimitive();
    if (!Primitive)
        Primitive = new(this) UTerrainPrimitive(this);
    return Primitive;
}

FLOAT UPawnAudioTable::LastCueTimes[193];

void UPawnAudioTable::Reset()
{
    for (INT i = 0; i < 193; i++)
        LastCueTimes[i] = -10000.f;
}

namespace
{
    // the zone part every SetZone version inlines; zone events only fire when not testing
    void UpdateZone(AActor* This, UBOOL bTest, UBOOL bForceRefresh)
    {
        if (bForceRefresh)
        {
            This->Region.Zone = This->Level;
            This->Region.iLeaf = INDEX_NONE;
            This->Region.ZoneNumber = 0;
        }

        const FPointRegion NewRegion = This->XLevel->Model->PointRegion(This->Level, This->Location);
        if (NewRegion.Zone == This->Region.Zone)
        {
            This->Region = NewRegion;
        }
        else
        {
            if (!bTest)
            {
                This->Region.Zone->eventActorLeaving(This);
                This->eventZoneChange(NewRegion.Zone);
            }
            This->Region = NewRegion;
            if (!bTest)
                This->Region.Zone->eventActorEntered(This);
        }
    }
}

void AActor::SetZone(UBOOL bTest, UBOOL bForceRefresh)
{
    if (bDeleteMe || !Level)
        return;
    UpdateZone(this, bTest, bForceRefresh);

    // the touch list only knows the volumes of a colliding actor that has been placed already
    const UBOOL bUseTouch = bCollideActors && !bTest && !bForceRefresh
        && FVector(CollisionRadius, CollisionRadius, CollisionHeight) != FVector(0.f, 0.f, 0.f);
    APhysicsVolume* NewVolume = Level->GetPhysicsVolume(Location, this, bUseTouch);
    if (bTest)
    {
        CurrentPhysicsVolume = NewVolume;
    }
    else if (NewVolume != CurrentPhysicsVolume)
    {
        if (CurrentPhysicsVolume)
        {
            CurrentPhysicsVolume->eventActorLeavingVolume(this);
            eventPhysicsVolumeChange(NewVolume);
        }
        CurrentPhysicsVolume = NewVolume;
        CurrentPhysicsVolume->eventActorEnteredVolume(this);
    }
}

void APhysicsVolume::SetZone(UBOOL bTest, UBOOL bForceRefresh)
{
    if (bDeleteMe)
        return;
    UpdateZone(this, bTest, bForceRefresh);
    // a physics volume is always in itself
    CurrentPhysicsVolume = this;
}

void ALevelInfo::SetZone(UBOOL bTest, UBOOL bForceRefresh)
{
    if (bDeleteMe)
        return;
    Region.Zone = Level;
    Region.iLeaf = INDEX_NONE;
    Region.ZoneNumber = 0;
}

void APawn::SetZone(UBOOL bTest, UBOOL bForceRefresh)
{
    if (bDeleteMe)
        return;
    UpdateZone(this, bTest, bForceRefresh);

    // the head volume is the one at eye height
    const UBOOL bUseTouch = bCollideActors && !bTest && !bForceRefresh;
    APhysicsVolume* NewVolume = Level->GetPhysicsVolume(Location, this, bUseTouch);
    APhysicsVolume* NewHeadVolume = Level->GetPhysicsVolume(Location + FVector(0.f, 0.f, BaseEyeHeight), this, bUseTouch);
    if (NewVolume != CurrentPhysicsVolume)
    {
        if (!bTest)
        {
            if (CurrentPhysicsVolume)
            {
                CurrentPhysicsVolume->eventPawnLeavingVolume(this);
                eventPhysicsVolumeChange(NewVolume);
            }
            if (Controller)
                Controller->eventNotifyPhysicsVolumeChange(NewVolume);
        }
        CurrentPhysicsVolume = NewVolume;
        if (!bTest)
            CurrentPhysicsVolume->eventPawnEnteredVolume(this);
    }
    if (NewHeadVolume != HeadVolume)
    {
        // the controller can take the head volume change instead
        if (!bTest && (!Controller || !Controller->eventNotifyHeadVolumeChange(NewHeadVolume)))
            eventHeadVolumeChange(NewHeadVolume);
        HeadVolume = NewHeadVolume;
    }
}

UBOOL AActor::IsEncroacher()
{
    if (!bCollideActors)
        return 0;
    // physics 14 is ragdoll, 13 is karma
    return (StaticMesh && IsAMover()) || Physics == 14 || (Physics == 13 && !IsA(AKConstraint::StaticClass()));
}

UBOOL AActor::IsJoinedTo(const AActor* Other) const
{
    for (const AActor* Test = this; Test; Test = Test->Base)
    {
        if (Test == Other || (Other && Test->JoinedTag == Other->JoinedTag && Test->JoinedTag != 0))
            return 1;
    }
    return 0;
}

UBOOL AActor::IsBlockedBy(const AActor* Other) const
{
    AActor* This = const_cast<AActor*>(this);
    AActor* Blocker = const_cast<AActor*>(Other);
    const UBOOL bIsPlayer = This->IsAPlayerController() || This->GetPlayerPawn();
    const UBOOL bOtherBlocks = bIsPlayer ? Other->bBlockPlayers : Other->bBlockActors;
    if (Other->bWorldGeometry && bOtherBlocks)
        return bCollideWorld;

    // an actor ignoring encroachers lets movers and karma bodies through, both ways round
    if (This->IsEncroacher() && Other->bIgnoreEncroachers)
        return 0;
    if (Blocker->IsEncroacher() && bIgnoreEncroachers)
        return 0;

    // brushes and encroachers block what collides with the world; movers let player controllers through
    if ((Other->Brush && Blocker->IsABrush()) || Blocker->IsEncroacher())
    {
        if (Other->StaticMesh && Blocker->IsAMover() && This->IsAPlayerController())
            return 0;
        return bCollideWorld && bOtherBlocks;
    }
    if ((Brush && This->IsABrush()) || This->IsEncroacher())
    {
        if ((StaticMesh && This->IsAMover() && This->IsAPlayerController()) || !Other->bCollideWorld)
            return 0;
        return bIsPlayer ? bBlockPlayers : bBlockActors;
    }
    if (!bOtherBlocks)
        return 0;
    return Blocker->GetPlayerPawn() ? bBlockPlayers : bBlockActors;
}

UBOOL AActor::IsOverlapping(AActor* Other, FCheckResult* Hit)
{
    if ((Brush && IsABrush() && Other->Brush && Other->IsABrush()) || Other == Level || Other == this)
        return 0;
    if (IsEncroacher() && Other->IsEncroacher())
        return 0;
    if (IsJoinedTo(Other) || Other->IsJoinedTo(this))
        return 0;
    if ((bOnlyAffectPawns && !Other->IsA(APawn::StaticClass())) || (Other->bOnlyAffectPawns && !IsA(APawn::StaticClass())))
        return 0;
    if (!bBlockNonZeroExtentTraces || !Other->bBlockNonZeroExtentTraces)
        return 0;

    // projectors, volumes, fluid surfaces and encroachers test the other actor against their own primitive
    AActor* Checker;
    if (IsA(AProjector::StaticClass()))
        Checker = this;
    else if (Other->IsA(AProjector::StaticClass()))
        Checker = Other;
    else if (Brush && IsAVolume())
        Checker = this;
    else if (IsA(AFluidSurfaceInfo::StaticClass()))
        Checker = this;
    else if (Other->Brush && Other->IsAVolume())
        Checker = Other;
    else if (Other->IsA(AFluidSurfaceInfo::StaticClass()))
        Checker = Other;
    else if (IsEncroacher())
        Checker = this;
    else if (Other->IsEncroacher())
        Checker = Other;
    else
    {
        // two cylinders
        const FLOAT Height = Other->CollisionHeight + CollisionHeight;
        const FLOAT DeltaZ = Location.Z - Other->Location.Z;
        if (Height * Height <= DeltaZ * DeltaZ)
            return 0;
        const FLOAT Radius = Other->CollisionRadius + CollisionRadius;
        const FLOAT DeltaY = Location.Y - Other->Location.Y;
        const FLOAT DeltaX = Location.X - Other->Location.X;
        return Radius * Radius > DeltaY * DeltaY + DeltaX * DeltaX;
    }

    AActor* Target = Checker == this ? Other : this;
    FCheckResult LocalHit(1.f);
    if (!Hit)
        Hit = &LocalHit;
    const FVector Extent = Target->GetPrimitive()->GetEncroachExtent(Target);
    const FVector Center = Target->GetPrimitive()->GetEncroachCenter(Target);
    return Checker->GetPrimitive()->PointCheck(*Hit, Checker, Center, Extent, 0) == 0;
}

namespace
{
    // adds Other to the actor's touch list and sends Touch; whether Other is still touching afterwards
    UBOOL AddTouch(AActor* Actor, AActor* Other)
    {
        INT Index = 0;
        if (Actor->Touching.FindItem(Other, Index))
            return 1;
        Actor->Touching.AddItem(Other);
        Actor->eventTouch(Other);
        Index = 0;
        return Actor->Touching.FindItem(Other, Index);
    }
}

void AActor::BeginTouch(AActor* Other)
{
    if (AddTouch(this, Other))
        AddTouch(Other, this);
}

void AActor::EndTouch(AActor* Other, UBOOL bNoNotifySelf)
{
    INT Index = 0;
    if (!bNoNotifySelf && Touching.FindItem(Other, Index))
        eventUnTouch(Other);
    Touching.RemoveItem(Other);
    if (Other->Touching.FindItem(this, Index))
    {
        Other->eventUnTouch(this);
        Other->Touching.RemoveItem(this);
    }
}

// 0x001109e0. CT's name. moves by Delta, sliding along what it hits (and a second wall after that), then tries to
// step up when the first wall was steep and the move was roughly level.
UBOOL AActor::moveSmooth(const FVector& Delta)
{
    const FVector Target = Location + Delta;
    FCheckResult Hit(1.f);
    const UBOOL bResult = XLevel->MoveActor(this, Delta, Rotation, Hit);
    if (!(Hit.Time < 1.f))
        return bResult;

    FVector Adjusted = (Delta - Hit.Normal * (Delta | Hit.Normal)) * (1.f - Hit.Time);
    if ((Delta | Adjusted) > 0.f)
    {
        const FVector OldHitNormal = Hit.Normal;
        const FVector DesiredDir = Delta.SafeNormal();
        FCheckResult Hit2(1.f);
        XLevel->MoveActor(this, Adjusted, Rotation, Hit2);
        if (Hit2.Time < 1.f)
        {
            SmoothHitWall(Hit2.Normal, Hit2.Actor, Hit2.TypeOfMaterial);
            TwoWallAdjust(DesiredDir, Adjusted, Hit2.Normal, OldHitNormal, Hit2.Time);
            XLevel->MoveActor(this, Adjusted, Rotation, Hit2);
        }
    }

    FVector Remaining = Target - Location;
    FVector GravDir(0.f, 0.f, -1.f);
    if (CurrentPhysicsVolume->Gravity.Z > 0.f)
        GravDir.Z = 1.f;
    const FVector DesiredDir = Remaining.SafeNormal();
    const FLOAT UpDown = GravDir | DesiredDir;
    if (Abs(Hit.Normal.Z) < 0.2f && UpDown < 0.5f && UpDown > -0.2f)
    {
        Remaining = Remaining * (1.f - Hit.Time);
        stepUp(GravDir, DesiredDir, Remaining, Hit);
    }
    return bResult;
}

FMatrix AActor::LocalToWorld() const
{
    return FTranslationMatrix(FVector(0.f - PrePivot.X, 0.f - PrePivot.Y, 0.f - PrePivot.Z))
        * FScaleMatrix(DrawScale3D * DrawScale) * FRotationTranslationMatrix(Rotation, Location);
}

FMatrix AActor::WorldToLocal() const
{
    const FLOAT InvDrawScale = 1.f / DrawScale;
    const FVector InvScale((1.f / DrawScale3D.X) * InvDrawScale, (1.f / DrawScale3D.Y) * InvDrawScale, (1.f / DrawScale3D.Z) * InvDrawScale);
    return FTranslationMatrix(FVector(0.f - Location.X, 0.f - Location.Y, 0.f - Location.Z)) * FInverseRotationMatrix(Rotation)
        * FScaleMatrix(InvScale) * FTranslationMatrix(PrePivot);
}

UBOOL AActor::ShouldTrace(AActor* SourceActor, DWORD TraceFlags)
{
    // trace flag 0x100 is for shadows
    if (Level && this != Level && !bShadowCast && (TraceFlags & 0x100))
        return 0;
    if ((SourceActor && SourceActor->bOnlyAffectPawns) || (bOnlyAffectPawns && SourceActor && !SourceActor->IsAPawn()))
        return 0;
    if (TraceFlags & 0x8000)
        return bAcceptsProjectors;
    // DrawType 8 is a static mesh, 2 a mesh
    if (((TraceFlags & 0x2000) && ((StaticMesh && DrawType == 8) || (Mesh && DrawType == 2))) || ((TraceFlags & 0x20000) && bImmobile))
        return 1;
    if (TraceFlags & 0x100)
        return bShadowCast;
    if (bWorldGeometry)
        return TraceFlags & 0x80;
    if (!(TraceFlags & 0x10))
        return 0;
    if (TraceFlags & 0x20)
        return bProjTarget || (bBlockActors && bBlockPlayers);
    if (!(TraceFlags & 0x40))
        return 1;
    if (!SourceActor)
        return 0;
    return SourceActor->IsBlockedBy(this);
}

UBOOL AVolume::ShouldTrace(AActor* SourceActor, DWORD TraceFlags)
{
    if (!bShadowCast && (TraceFlags & 0x100))
        return 0;
    if (SourceActor && SourceActor->bOnlyAffectPawns)
        return 0;
    if (bOnlyAffectPawns && SourceActor && !SourceActor->IsAPawn())
        return 0;
    const UBOOL bSourceIsPlayer = SourceActor && (SourceActor->IsAPlayerController() || SourceActor->GetPlayerPawn());
    if (bWorldGeometry && (bSourceIsPlayer ? bBlockPlayers : bBlockActors) && (TraceFlags & 0x80))
        return 1;
    // volumes need trace flag 8
    if (!(TraceFlags & 0x8))
        return 0;
    if (TraceFlags & 0x20)
        return bProjTarget || (bBlockActors && bBlockPlayers);
    if (!(TraceFlags & 0x40))
        return 1;
    if (!SourceActor)
        return 0;
    return SourceActor->IsBlockedBy(this);
}

UBOOL AVolume::Encompasses(FVector Point)
{
    if (!Brush)
        return 0;
    FCheckResult Hit(1.f);
    return Brush->PointCheck(Hit, this, Point, FVector(0.f, 0.f, 0.f), 0) == 0;
}

// 0x001366fd (name invented)
static UBOOL RangeIsZero(const FRange& Range)
{
    return Range.Min == 0.f && Range.Max == 0.f;
}

// builds the range from -Extent to Extent, whichever way round those are
static FRange SymmetricRange(FLOAT Extent)
{
    FRange Range;
    Range.Min = Extent < -Extent ? Extent : -Extent;
    Range.Max = -Extent < Extent ? Extent : -Extent;
    return Range;
}

// 0x00136721
void AVolume::PostBeginPlay()
{
    Super::PostBeginPlay();
    if (DecoList.Num() <= 0)
        return;

    // the box corners go through LocalToWorld here and the random points go through it again, as on the xbox
    FBox Box = Brush->GetRenderBoundingBox(nullptr);
    FVector Min = LocalToWorld().TransformFVector(Box.Min);
    FVector Max = LocalToWorld().TransformFVector(Box.Max);
    FVector Extent = (Max - Min) * 0.5f;

    for (INT i = 0; i < DecoList.Num(); i++)
    {
        FDecorationType& Type = DecoList[i];
        INT Count = static_cast<INT>(Type.Count.GetRand());
        for (INT j = 0; j < Count; j++)
        {
            // the xbox draws z, then y, then x
            FLOAT Z = SymmetricRange(Extent.Z).GetRand();
            FLOAT Y = SymmetricRange(Extent.Y).GetRand();
            FLOAT X = SymmetricRange(Extent.X).GetRand();
            FVector Location = LocalToWorld().TransformFVector(FVector(X, Y, Z));

            ADecoVolumeObject* Deco = Cast<ADecoVolumeObject>(
                XLevel->SpawnActor(ADecoVolumeObject::StaticClass(), NAME_None, Location, FRotator(0, 0, 0)));
            if (!Deco)
                continue;

            Deco->StaticMesh = Type.StaticMesh;
            if (!XLevel->ToFloor(Deco, Type.bAlign, this))
            {
                XLevel->DestroyActor(Deco);
                continue;
            }

            if (Type.bRandomPitch)
                Deco->Rotation.Pitch += appRand() % 0x10000;
            if (Type.bRandomYaw)
                Deco->Rotation.Yaw += appRand() % 0x10000;
            if (Type.bRandomRoll)
                Deco->Rotation.Roll += appRand() % 0x10000;
            if (!RangeIsZero(Type.DrawScale))
                Deco->SetDrawScale(Type.DrawScale.GetRand());
        }
    }
}

// 0x000e49d9
void AVolume::execEncompasses(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, Other);
    P_FINISH;
    *static_cast<UBOOL*>(Result) = Encompasses(Other->Location);
}

APawn* APawn::GetPlayerPawn() const
{
    if (Controller && Controller->IsAPlayerController() && static_cast<APlayerController*>(Controller)->Player)
        return const_cast<APawn*>(this);
    return nullptr;
}

void APawn::SmoothHitWall(FVector HitNormal, AActor* HitActor, BYTE MaterialHit)
{
    if (Controller)
    {
        // the xbox also works out the direction to the controller's destination and never uses it
        // PHYS_Walking
        if (Physics == 1)
            HitNormal.Z = 0.f;
        if (Controller->eventNotifyHitWall(HitNormal, HitActor))
            return;
    }
    eventHitWall(HitNormal, HitActor, MaterialHit);
}

UBOOL APawn::IsDead() const
{
    return Health <= 0.f && !bIncapacitated && !bIncapacitatedOnTurret;
}

INT APawn::GetTeamIndex() const
{
    if (!PlayerReplicationInfo)
        return TeamIndex;
    if (PlayerReplicationInfo->Team)
        return PlayerReplicationInfo->Team->TeamIndex;
    return 255;
}

BYTE APawn::GetRelationTowards(INT OtherTeam) const
{
    if (OtherTeam == 255 || GetTeamIndex() == 255)
        return 0;
    if (ATeamInfo* Team = Level->GRI->Teams[GetTeamIndex()])
        return Team->GetRelationTowards(OtherTeam);
    return 0;
}

BYTE APawn::GetRelationTowards(const APawn* Other) const
{
    if (!Other)
        return 1;
    return GetRelationTowards(Other->GetTeamIndex());
}

USound* APawn::GetSoundFromCue(BYTE Cue, FLOAT MinInterval, UBOOL bMarkPlayed)
{
    const FLOAT Time = Level->TimeSeconds;
    if (Time < MinInterval + UPawnAudioTable::LastCueTimes[Cue] || !GAudioSubsystem)
        return nullptr;
    // while voice cues are disabled only the first 8 play
    if (Cue > 7 && GAudioSubsystem->bVoiceCuesDisabled)
        return nullptr;
    if (!AudioTable)
        return nullptr;
    UPawnAudioTable* Table = static_cast<UPawnAudioTable*>(AudioTable->GetDefaultObject());
    if (Cue >= Table->Table.Num())
        return nullptr;
    USound* Sound = Table->Table[Cue];
    if (Sound && bMarkPlayed)
        UPawnAudioTable::LastCueTimes[Cue] = Time;
    return Sound;
}

UBOOL APawn::ShouldTrace(AActor* SourceActor, DWORD TraceFlags)
{
    if ((!bShadowCast && (TraceFlags & 0x100)) || (bOnlyAffectPawns && SourceActor && !SourceActor->IsAPawn()))
        return 0;
    if (TraceFlags & 0x8000)
        return bAcceptsProjectors;
    if ((TraceFlags & 0x2000) && StaticMesh && DrawType == 8)
        return 1;
    // pawns need trace flag 1
    return TraceFlags & 0x1;
}

// 0x00179c7f. the music forgets the pawn: the player's pawn is cleared, any other leaves the battle baddies.
void APawn::PostScriptDestroyed()
{
    if (!GIMuseStarted || !GIMuseLevelInfo || !GIMuseLevelInfo->MusicState)
        return;
    if (this == GIMusePlayerPawn)
    {
        GIMusePlayerPawn = nullptr;
        return;
    }
    TArray<APawn*>& Baddies = GIMuseLevelInfo->MusicState->mBattleBaddies;
    for (INT i = 0; i < Baddies.Num(); i++)
        if (Baddies[i] == this)
            Baddies.Remove(i--);
}

// movers need trace flag 2
UBOOL AMover::ShouldTrace(AActor* SourceActor, DWORD TraceFlags)
{
    return TraceFlags & 0x2;
}

UBOOL AProjector::ShouldTrace(AActor* SourceActor, DWORD TraceFlags)
{
    if (TraceFlags & 0x4000)
        return 1;
    return AActor::ShouldTrace(SourceActor, TraceFlags);
}

// 0x00077981
FProjectorRenderInfo::FProjectorRenderInfo(AProjector* InProjector, DOUBLE InExpires)
    : ReferenceCount(0)
    , Unknown8(0.0)
    , bUseHWOcclusionTests(InProjector->bUseHWOcclusionTests)
    , VisibleMask(0xff)
{
    Init(InProjector, InExpires);
}

// 0x000765a1
void FProjectorRenderInfo::Init(AProjector* InProjector, DOUBLE InExpires)
{
    Expires = InExpires;
    Projector = InProjector;
    Material = InProjector->GetProjTexture();
    MaterialBlending = InProjector->MaterialBlendingOp;
    FrameBufferBlending = InProjector->FrameBufferBlendingOp;
    Matrix = InProjector->Matrix;
    InverseMatrix = InProjector->Matrix.Inverse();
    BoxCenter = InProjector->Box.GetCenter();
    BoxExtent = (InProjector->Box.Max - InProjector->Box.Min) * 0.5f;
    for (INT i = 0; i < 6; i++)
        FrustumPlanes[i] = InProjector->FrustumPlanes[i];
    Unknown1C = InProjector->GradientTexture;
    GradientMatrix = InProjector->GradientMatrix;
    Flags = (InProjector->FOV != 0 ? 1 : 0)
        | (InProjector->bProjectOnUnlit ? 2 : 0)
        | (InProjector->bGradient && InProjector->GradientTexture ? 4 : 0)
        | (InProjector->bProjectOnAlpha ? 8 : 0)
        | (InProjector->bProjectOnBackfaces ? 16 : 0);
}

void AProjector::execAttachProjector(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    Attach();
}

UBOOL ATurret::ShouldTrace(AActor* SourceActor, DWORD TraceFlags)
{
    if (TraceFlags & 0x10000)
        return 1;
    return APawn::ShouldTrace(SourceActor, TraceFlags);
}

// 0x0012cf50. touches every volume it is inside when both collide with actors, and takes the physics volume of
// highest priority.
void AActor::SetVolumes()
{
    for (INT i = 0; i < XLevel->Actors.Num(); i++)
    {
        AVolume* Volume = Cast<AVolume>(XLevel->Actors[i]);
        if (!Volume || !Volume->Encompasses(Location))
            continue;
        if (bCollideActors && Volume->bCollideActors)
        {
            Volume->Touching.AddItem(this);
            Touching.AddItem(Volume);
        }
        APhysicsVolume* PhysicsVolume = Cast<APhysicsVolume>(Volume);
        if (PhysicsVolume && CurrentPhysicsVolume->Priority < PhysicsVolume->Priority)
            CurrentPhysicsVolume = PhysicsVolume;
    }
}

void AActor::Unknown14C()
{
    if (!Mesh)
        return;
    for (INT i = 0; i < 6; i++)
    {
        if (SimAnim[i].AnimSequence != NAME_None)
            PlayReplicatedAnim(i);
    }
}

void AActor::PlayReplicatedAnim(INT Channel)
{
    if (!Mesh)
        return;
    const FAnimRep& Rep = SimAnim[Channel];
    FName Bone = NAME_None;
    if (USkeletalMesh* SkelMesh = Cast<USkeletalMesh>(Mesh))
    {
        if (Rep.Bone < SkelMesh->RefSkeleton.Num())
            Bone = SkelMesh->RefSkeleton[Rep.Bone].Name;
    }
    Mesh->MeshGetInstance(this);
    FPlayAnim Anim;
    Anim.Sequence = Rep.AnimSequence;
    Anim.bLoop = Rep.Priority >> 7;
    Anim.Bone = Bone;
    Anim.Channel = Rep.Priority & 0x7f;
    Anim.Rate = (Rep.RateScale - 124.f) * (1.f / 31.f);
    Anim.Frame = (Rep.AnimFrame - 127.f) * (1.f / 127.f);
    MeshInstance->PlayAnim(Anim);
}

void AActor::ReplicateAnim(INT Index, INT Channel, const FAnimChannel& Anim, UBOOL bCheckChanged)
{
    // NM_Standalone is 0
    if (Index >= 6 || (bCheckChanged && (!bReplicateAnimations || Level->NetMode == 0 || Anim.Channel >= 3)))
        return;
    FName Sequence = NAME_None;
    if (ULodMeshInstance* Instance = Cast<ULodMeshInstance>(MeshInstance))
    {
        if (const FMeshAnimSeq* Seq = Instance->GetSequence(Channel))
            Sequence = Seq->Name;
    }
    // the rate is kept in -4..4 and the frame in -1..1, each as a byte
    FAnimRep Rep;
    Rep.AnimSequence = Sequence;
    Rep.Bone = static_cast<BYTE>(Anim.StartBone);
    Rep.Priority = (Anim.bLoop ? 0x80 : 0) | static_cast<BYTE>(Anim.Channel);
    const FLOAT Rate = Anim.LastFrame == 0.f ? 124.f : (Clamp(Anim.Rate, -4.f, 4.f) + 4.f) * 31.f;
    Rep.RateScale = static_cast<BYTE>(static_cast<INT>(Rate));
    Rep.AnimFrame = static_cast<BYTE>(static_cast<INT>((Clamp(Anim.Frame, -1.f, 1.f) + 1.f) * 127.f));
    if (bCheckChanged)
    {
        const FAnimRep& Old = SimAnim[Index];
        if (Old.AnimSequence == Rep.AnimSequence && Old.Bone == Rep.Bone && Old.Priority == Rep.Priority && Old.RateScale == Rep.RateScale)
            return;
        bNetDirty = 1;
    }
    SimAnim[Index] = Rep;
}

void AActor::PlayAnim(const FPlayAnim& Anim)
{
    if (!Mesh)
    {
        if (!bHidden)
            GLog->Logf(TEXT("%s playanim with no mesh!"), GetName());
        return;
    }
    Mesh->MeshGetInstance(this);
    MeshInstance->PlayAnim(Anim);
}

void APawn::NotifyAnimEnd(INT Channel)
{
    if (Controller && Controller->IsProbing(FName(NAME_AnimEnd)))
        Controller->AActor::NotifyAnimEnd(Channel);
    else
        AActor::NotifyAnimEnd(Channel);
}

void AActor::StartAnimPoll()
{
    if (!Mesh)
        return;
    Mesh->MeshGetInstance(this);
    const INT Channel = static_cast<INT>(LatentFloat);
    if (MeshInstance->IsAnimLooping(Channel))
        MeshInstance->AnimStopLooping(Channel);
    // EPOLL_FinishAnim
    if (IsAnimating(Channel) && !MeshInstance->IsAnimPastLastFrame(Channel))
        GetStateFrame()->LatentAction = EPOLL_FinishAnim;
}

UBOOL AActor::CheckAnimFinished(INT Channel)
{
    if (Mesh)
    {
        Mesh->MeshGetInstance(this);
        if (IsAnimating(Channel) && !MeshInstance->IsAnimPastLastFrame(Channel))
            return 0;
    }
    return 1;
}

void AController::StartAnimPoll()
{
    if (!Pawn || !Pawn->Mesh)
        return;
    Pawn->Mesh->MeshGetInstance(this);
    const INT Channel = static_cast<INT>(LatentFloat);
    if (Pawn->MeshInstance->IsAnimLooping(Channel))
        Pawn->MeshInstance->AnimStopLooping(Channel);
    // pc (engine 0x104e9330): the pawn's animation; this asked the controller, which has none
    if (Pawn->IsAnimating(Channel) && !Pawn->MeshInstance->IsAnimPastLastFrame(Channel))
        GetStateFrame()->LatentAction = EPOLL_FinishAnim;
}

UBOOL AController::CheckAnimFinished(INT Channel)
{
    if (Pawn && Pawn->Mesh)
    {
        Pawn->Mesh->MeshGetInstance(this);
        // pc (engine 0x104e9450): the pawn's animation, as above
        if (Pawn->IsAnimating(Channel) && !Pawn->MeshInstance->IsAnimPastLastFrame(Channel))
            return 0;
    }
    return 1;
}

UBOOL AActor::IsAnimating(INT Channel)
{
    // DT_Mesh
    if (DrawType != 2 || !Mesh)
        return 0;
    Mesh->MeshGetInstance(this);
    return MeshInstance->IsAnimating(Channel);
}

void AActor::StopAnimating(UBOOL ClearAllButBase)
{
    if (!Mesh)
        return;
    Mesh->MeshGetInstance(this);
    if (MeshInstance)
        MeshInstance->StopAnimating(ClearAllButBase);
}

UBOOL AActor::IsPlayingAnim(const FName& Sequence, const FName& Bone)
{
    if (!Mesh)
        return 0;
    Mesh->MeshGetInstance(this);
    return MeshInstance->IsPlayingAnim(Sequence, Bone);
}

// 0x000e5587
void AActor::execPlayAnim(FFrame& Stack, RESULT_DECL)
{
    P_GET_NAME(Sequence);
    P_GET_NAME_OPTX(Bone, NAME_None);
    P_GET_FLOAT_OPTX(Rate, 1.f);
    P_GET_FLOAT_OPTX(StartFrame, -1.f);
    P_GET_INT_OPTX(Channel, 0);
    P_FINISH;
    FPlayAnim Anim;
    Anim.Sequence = Sequence;
    Anim.Bone = Bone;
    Anim.Channel = Channel;
    Anim.Rate = Rate;
    Anim.Frame = StartFrame;
    PlayAnim(Anim);
}

// 0x000e89f7
void AActor::execLoopAnim(FFrame& Stack, RESULT_DECL)
{
    P_GET_NAME(Sequence);
    P_GET_NAME_OPTX(Bone, NAME_None);
    P_GET_FLOAT_OPTX(Rate, 1.f);
    P_GET_FLOAT_OPTX(StartFrame, -1.f);
    P_GET_INT_OPTX(Channel, 0);
    P_FINISH;
    FPlayAnim Anim;
    Anim.Sequence = Sequence;
    Anim.bLoop = 1;
    Anim.Bone = Bone;
    Anim.Channel = Channel;
    Anim.Rate = Rate;
    Anim.Frame = StartFrame;
    PlayAnim(Anim);
}

// 0x000df76e
void AActor::execIsAnimating(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT_OPTX(Channel, 0);
    P_FINISH;
    *static_cast<DWORD*>(Result) = IsAnimating(Channel);
}

// 0x000df52f
void AActor::execFinishAnim(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT_OPTX(Channel, 0);
    P_FINISH;
    LatentFloat = static_cast<FLOAT>(Channel);
    StartAnimPoll();
}

// 0x000df737
void AActor::execPollFinishAnim(FFrame& Stack, RESULT_DECL)
{
    if (CheckAnimFinished(static_cast<INT>(LatentFloat)))
        GetStateFrame()->LatentAction = 0;
}
IMPLEMENT_FUNCTION(AActor, EPOLL_FinishAnim, execPollFinishAnim)

// 0x000df7c6
void AActor::execStopAnimating(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL_OPTX(ClearAllButBase, 0);
    P_FINISH;
    StopAnimating(ClearAllButBase);
}

// 0x000e56f2
void AActor::execIsPlayingAnim(FFrame& Stack, RESULT_DECL)
{
    P_GET_NAME(Sequence);
    P_GET_NAME_OPTX(Bone, NAME_None);
    P_FINISH;
    *static_cast<DWORD*>(Result) = IsPlayingAnim(Sequence, Bone);
}

// world geometry bases don't track what stands on them
void AActor::SetBase(AActor* NewBase, const FVector& NewFloor, UBOOL bNotifyActor)
{
    for (AActor* A = NewBase; A; A = A->Base)
        if (A == this)
            return;

    if (NewBase != Base)
    {
        if (Base && !Base->bWorldGeometry)
        {
            Base->Attached.RemoveItem(this);
            Base->eventDetach(this);
        }
        Base = NewBase;
        // ROLE_Authority
        if (Base && !Base->bWorldGeometry && AttachmentBone == NAME_None && !bOnlyDrawIfAttached && Role == 4)
        {
            RelativeLocation = Location - Base->Location;
            UpdateRelativeRotation();
        }
        if (Base && !Base->bWorldGeometry)
        {
            Base->Attached.AddItem(this);
            Base->eventAttach(this);
        }
        if (bNotifyActor)
            eventBaseChange();
    }

    // NM_Client
    if ((!Base || Base->bWorldGeometry) && Level->NetMode != 3)
        AttachmentBone = NAME_None;
}

void AActor::FindBase()
{
    FCheckResult Hit(1.f);
    XLevel->SingleLineCheck(Hit, this, Location - FVector(0.f, 0.f, 8.f), Location, 0xdf,
        FVector(CollisionRadius, CollisionRadius, CollisionHeight));
    if (Base != Hit.Actor)
        SetBase(Hit.Actor, Hit.Normal, 1);
}

APhysicsVolume* ALevelInfo::GetPhysicsVolume(const FVector& Loc, AActor* A, UBOOL bUseTouch)
{
    APhysicsVolume* NewVolume = GetDefaultPhysicsVolume();
    // an actor attached to a bone of a skeletal mesh takes its base's volume
    if (A->Base && A->AttachmentBone != NAME_None && Cast<USkeletalMesh>(A->Base->Mesh))
        return A->Base->CurrentPhysicsVolume ? A->Base->CurrentPhysicsVolume : NewVolume;

    if (bUseTouch)
    {
        for (INT i = 0; i < A->Touching.Num(); i++)
        {
            APhysicsVolume* Volume = Cast<APhysicsVolume>(A->Touching[i]);
            if (Volume && Volume->Priority > NewVolume->Priority && Volume->Encompasses(Loc))
                NewVolume = Volume;
        }
    }
    else if (XLevel->Hash)
    {
        // trace flag 8 finds volumes
        FMemMark Mark(GMem);
        for (FCheckResult* Link = XLevel->Hash->ActorPointCheck(GMem, Loc, FVector(0.f, 0.f, 0.f), 8, 0, 0); Link; Link = Link->GetNext())
        {
            APhysicsVolume* Volume = Cast<APhysicsVolume>(Link->Actor);
            if (Volume && Volume->Priority > NewVolume->Priority)
                NewVolume = Volume;
        }
        Mark.Pop();
    }
    return NewVolume;
}

// pc (engine 0x10446370): never split screen. the xbox asks whether the client has more than one viewport.
UBOOL ALevelInfo::IsSplitScreen() const
{
    return 0;
}

// pc (engine 0x10446360): never a system link game. the xbox asks whether the last url has the LAN option.
UBOOL ALevelInfo::IsSystemLink()
{
    return 0;
}

void ALevelInfo::execIsSplitScreen(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<DWORD*>(Result) = IsSplitScreen();
}

void ALevelInfo::execIsEntry(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<DWORD*>(Result) = 0;
    if (!XLevel || !XLevel->Engine)
        return;
    UGameEngine* GameEngine = Cast<UGameEngine>(XLevel->Engine);
    if (GameEngine && GameEngine->GLevel == GameEngine->GEntry)
        *static_cast<DWORD*>(Result) = 1;
}

void ALevelInfo::execIsDedicatedServer(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<DWORD*>(Result) = 0;
    if (!XLevel || !XLevel->Engine)
        return;
    UGameEngine* GameEngine = Cast<UGameEngine>(XLevel->Engine);
    if (GameEngine)
        *static_cast<DWORD*>(Result) = GameEngine->GLevel->IsDedicatedServer();
}

void ALevelInfo::execIsSystemLink(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<DWORD*>(Result) = IsSystemLink();
}

void ALevelInfo::execIsDemoBuild(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<DWORD*>(Result) = 0;
}

UBOOL UReachSpec::CanPawnTravelLink(APawn* P) const
{
    if (End->CollisionRadius < P->CollisionRadius)
        return 0;
    if ((reachFlags & 8) && !P->bCanLedgeFall)
        return 0;
    if ((bJump && !P->bCanJump) || (bPerch && !P->bCanPerch) || (bFly && !P->bCanFly))
        return 0;
    return 1;
}

UReachSpec* UReachSpec::GetReturnLink() const
{
    for (INT i = 0; i < End->PathList.Num(); i++)
        if (End->PathList[i]->End == Start)
            return End->PathList[i];
    return nullptr;
}

namespace
{
    // 0x000f4958. gives every node a region number in its CCRegions[Index], flooding along links that leave
    // unblocked nodes and have an unblocked way back. returns the number of regions; the links left out are
    // collected in Boundaries, and one way links are marked with reachFlags 0x1000.
    INT GenerateRegions(ANavigationPoint* List, TArray<UReachSpec*>& Boundaries, INT Index)
    {
        INT NumRegions = 0;
        Boundaries.Empty(200);
        for (ANavigationPoint* Nav = List; Nav; Nav = Nav->nextNavigationPoint)
        {
            if (Nav->CCRegions[Index])
                continue;
            TArray<ANavigationPoint*> Open;
            Open.AddItem(Nav);
            Nav->CCRegions[Index] = static_cast<BYTE>(++NumRegions);
            while (Open.Num())
            {
                ANavigationPoint* Current = Open.Pop();
                for (INT i = 0; i < Current->PathList.Num(); i++)
                {
                    UReachSpec* Spec = Current->PathList[i];
                    if (Spec->Start->bBlocked)
                        continue;
                    UReachSpec* Return = Spec->GetReturnLink();
                    if (!Return)
                    {
                        Spec->reachFlags |= 0x1000;
                        Boundaries.AddItem(Spec);
                    }
                    else if (Return->Start->bBlocked)
                    {
                        Boundaries.AddItem(Spec);
                    }
                    else if (!Spec->End->CCRegions[Index])
                    {
                        Spec->End->CCRegions[Index] = static_cast<BYTE>(NumRegions);
                        Open.AddItem(Spec->End);
                    }
                }
            }
        }
        return NumRegions;
    }

    // 0x000f40bf. every region that reaches From now also reaches whatever To reaches.
    void ConnectRegions(UBitArray2D* Matrix, INT From, INT To)
    {
        const INT Size = Matrix->NumColumns;
        for (INT Row = 0; Row < Size; Row++)
        {
            if (!Matrix->Get(Row, From))
                continue;
            for (INT Column = 0; Column < Size; Column++)
                if (Matrix->Get(To, Column))
                    Matrix->Set(Row, Column, 1);
        }
    }

    // 0x000f413f. each region reaches itself (region 0 is unused), then the boundary links join regions one at a
    // time, so a chain is only followed in the order its links come.
    void BuildRegionMatrix(TArray<UReachSpec*>& Boundaries, UBitArray2D* Matrix, INT Index)
    {
        Matrix->Clear();
        for (INT i = 1; i < Matrix->NumColumns; i++)
            Matrix->Set(i, i, 1);
        for (INT i = 0; i < Boundaries.Num(); i++)
            ConnectRegions(Matrix, Boundaries[i]->Start->CCRegions[Index], Boundaries[i]->End->CCRegions[Index]);
    }
}

void ALevelInfo::RegenerateBlockedRegions()
{
    if (bDisableBlockedRegionRecompute)
        return;
    const DOUBLE StartTime = appSeconds();
    TArray<UReachSpec*> Boundaries;
    delete RegionConnection[6];
    for (ANavigationPoint* Nav = NavigationPointList; Nav; Nav = Nav->nextNavigationPoint)
        Nav->CCRegions[6] = 0;
    const INT NumRegions = GenerateRegions(NavigationPointList, Boundaries, 6);
    RegionConnection[6] = new(GetOuter()) UBitArray2D(NumRegions + 1, NumRegions + 1);
    BuildRegionMatrix(Boundaries, RegionConnection[6], 6);
    GLog->Logf(TEXT("ALevelInfo::RegenerateBlockedRegions:  Time = %f ms"), (appSeconds() - StartTime) * 1000.0);
}

// 0x0002c0e3
void ALevelInfo::execRegenerateBlockedRegions(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    RegenerateBlockedRegions();
}

void ANavigationPoint::SetBlocked(UBOOL bNewBlocked)
{
    if (bBlocked == bNewBlocked)
        return;
    if (bBlocked && !bNewBlocked)
    {
        if (UBitArray2D* Matrix = Level->RegionConnection[6])
        {
            for (INT i = 0; i < PathList.Num(); i++)
                ConnectRegions(Matrix, CCRegions[6], PathList[i]->End->CCRegions[6]);
        }
        bBlocked = 0;
    }
    else
    {
        bBlocked = bNewBlocked;
        Level->RegenerateBlockedRegions();
    }
}

// 0x0002c14d
void ANavigationPoint::execSetBlocked(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(bNewBlocked);
    P_FINISH;
    SetBlocked(bNewBlocked);
}

APhysicsVolume* ALevelInfo::GetDefaultPhysicsVolume()
{
    if (!CurrentPhysicsVolume)
    {
        CurrentPhysicsVolume = Cast<APhysicsVolume>(XLevel->SpawnActor(ADefaultPhysicsVolume::StaticClass()));
        CurrentPhysicsVolume->Priority = -1000000;
        CurrentPhysicsVolume->bNoDelete = 1;
    }
    return CurrentPhysicsVolume;
}

// ---------------------------------------------------------------------------------------------- natives

void AActor::execSpawn(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UClass, SpawnClass);
    P_GET_OBJECT(AActor, SpawnOwner);
    P_GET_NAME(SpawnTag);
    // location and rotation default to the spawner's
    FVector SpawnLocation = Location;
    Stack.Step(Stack.Object, &SpawnLocation);
    FRotator SpawnRotation = Rotation;
    Stack.Step(Stack.Object, &SpawnRotation);
    P_FINISH;

    AActor* Spawned = SpawnClass
        ? XLevel->SpawnActor(SpawnClass, NAME_None, SpawnLocation, SpawnRotation, nullptr, 0, 0, SpawnOwner, Instigator)
        : nullptr;
    if (Spawned && SpawnTag != NAME_None)
        Spawned->Tag = SpawnTag;
    *static_cast<AActor**>(Result) = Spawned;
}

void AActor::execAllActors(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UClass, BaseClass);
    P_GET_OBJECT_REF(AActor, OutActor);
    P_GET_NAME(MatchTag);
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
            AActor* TestActor = XLevel->Actors[iActor++];
            if (TestActor && !TestActor->bDeleteMe && TestActor->IsA(BaseClass) && (MatchTag == NAME_None || TestActor->Tag == MatchTag))
                *OutActor = TestActor;
        }
        if (!*OutActor)
            break;
        POST_ITERATOR;
    }
    END_ITERATOR;
}

// 0x000e434b. the actors of BaseClass whose collision box centre is within Radius of Loc, which defaults to this
// actor's location.
void AActor::execCollidingActors(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UClass, BaseClass);
    P_GET_OBJECT_REF(AActor, OutActor);
    P_GET_FLOAT(Radius);
    FVector Loc = Location;
    Stack.Step(Stack.Object, &Loc);
    P_FINISH;

    if (!BaseClass)
        BaseClass = AActor::StaticClass();
    FMemMark Mark(GMem);
    FCheckResult* Link = XLevel->Hash->ActorRadiusCheck(GMem, Loc, Radius, 0, BaseClass);
    PRE_ITERATOR;
    for (;;)
    {
        *OutActor = nullptr;
        while (Link && (!Link->Actor || Link->Actor->bDeleteMe))
            Link = Link->GetNext();
        if (!Link)
        {
            END_ITERATOR;
            break;
        }
        *OutActor = Link->Actor;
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

// the actors after the static ones whose tag or hidden tag matches
void AActor::execDynamicActors(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UClass, BaseClass);
    P_GET_OBJECT_REF(AActor, OutActor);
    P_GET_NAME(MatchTag);
    P_FINISH;

    if (!BaseClass)
        BaseClass = AActor::StaticClass();
    INT iActor = XLevel->iFirstDynamicActor;
    PRE_ITERATOR;
    for (;;)
    {
        *OutActor = nullptr;
        while (iActor < XLevel->Actors.Num() && !*OutActor)
        {
            AActor* TestActor = XLevel->Actors[iActor++];
            if (TestActor && !TestActor->bDeleteMe && TestActor->IsA(BaseClass)
                && (MatchTag == NAME_None || TestActor->Tag == MatchTag || TestActor->HiddenTag == MatchTag))
                *OutActor = TestActor;
        }
        if (!*OutActor)
            break;
        POST_ITERATOR;
    }
    END_ITERATOR;
}

// the actors this one owns, directly or further down; includes itself when it is a BaseClass
void AActor::execChildActors(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UClass, BaseClass);
    P_GET_OBJECT_REF(AActor, OutActor);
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
            AActor* TestActor = XLevel->Actors[iActor++];
            if (TestActor && !TestActor->bDeleteMe && TestActor->IsA(BaseClass))
            {
                for (AActor* Test = TestActor; Test; Test = Test->Owner)
                {
                    if (Test == this)
                    {
                        *OutActor = TestActor;
                        break;
                    }
                }
            }
        }
        if (!*OutActor)
            break;
        POST_ITERATOR;
    }
    END_ITERATOR;
}

void AActor::execBasedActors(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UClass, BaseClass);
    P_GET_OBJECT_REF(AActor, OutActor);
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
            AActor* TestActor = XLevel->Actors[iActor++];
            if (TestActor && !TestActor->bDeleteMe && TestActor->IsA(BaseClass) && TestActor->Base == this)
                *OutActor = TestActor;
        }
        if (!*OutActor)
            break;
        POST_ITERATOR;
    }
    END_ITERATOR;
}

void AActor::execTouchingActors(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UClass, BaseClass);
    P_GET_OBJECT_REF(AActor, OutActor);
    P_FINISH;

    if (!BaseClass)
        BaseClass = AActor::StaticClass();
    INT iTouching = 0;
    PRE_ITERATOR;
    for (;;)
    {
        *OutActor = nullptr;
        while (iTouching < Touching.Num() && !*OutActor)
        {
            AActor* TestActor = Touching[iTouching++];
            if (TestActor && !TestActor->bDeleteMe && TestActor->IsA(BaseClass))
                *OutActor = TestActor;
        }
        if (!*OutActor)
            break;
        POST_ITERATOR;
    }
    END_ITERATOR;
}

// ---------------------------------------------------------------------------------------------- ticking

UBOOL AActor::Tick(FLOAT DeltaSeconds, ELevelTick TickType)
{
    FPortZone PortZone(PZ_ActorTick, GetClass()->GetFName().GetIndex(), 0);
    // an actor in stasis rests while nobody has seen it for five seconds in a standalone game (physics 0 none,
    // 5 rotating)
    if (bStasis && (Physics == 0 || Physics == 5) && Level->TimeSeconds - LastRenderTime > 5.f && Level->NetMode == 0)
    {
        bTicked = XLevel->Ticked;
        return 1;
    }

    // the owner and base move first
    if (Owner && !Owner->bDeleteMe && Owner->bTicked != static_cast<UBOOL>(Owner->XLevel->Ticked))
        Owner->Tick(DeltaSeconds, TickType);
    if (Base && !Base->bDeleteMe && Base->bTicked != static_cast<UBOOL>(Base->XLevel->Ticked))
        Base->Tick(DeltaSeconds, TickType);
    bTicked = XLevel->Ticked;

    if (TickType == LEVELTICK_ViewportsOnly && !PlayerControlled())
        return 1;
    UpdateAnimation(DeltaSeconds);

    // roles: 2 simulated proxy, 3 autonomous proxy. physics 2 is falling, 13 karma.
    UBOOL bAuthoritative = 1;
    if (RemoteRole == 3)
    {
        // an actor owned by a remote player runs its script here, but its physics come from the client
        APlayerController* TopPC = GetTopPlayerController();
        if ((!TopPC || !TopPC->LocalPlayerController()) && Physics != 13)
        {
            eventTick(DeltaSeconds);
            ProcessState(DeltaSeconds);
            UpdateTimers(DeltaSeconds);
            bAuthoritative = 0;
        }
    }
    else if (Role < 3)
    {
        if (Role == 2)
        {
            TickSimulated(DeltaSeconds);
        }
        else
        {
            if (bDeleteMe)
                return 1;
            if (Physics == 2 || Physics == 5)
                performPhysics(DeltaSeconds);
        }
        bAuthoritative = 0;
    }
    if (bAuthoritative)
        TickAuthoritative(DeltaSeconds);

    if (!bDeleteMe)
    {
        { FPortZone PortSpecial(PZ_TickSpecial); TickSpecial(DeltaSeconds); }
        if (MeshInstance)
        {
            FPortZone PortAttach(PZ_Attachments);
            MeshInstance->UpdateAttachments();
        }
    }
    return 1;
}

void AActor::ProcessState(FLOAT DeltaSeconds)
{
    // state code runs on the authority, and on simulated proxies when the state allows it (role 4 is authority)
    FStateFrame* Frame = GetStateFrame();
    if (!Frame || !Frame->Code || (Role < 4 && !(Frame->StateNode->StateFlags & STATE_Simulated)) || IsPendingKill())
        return;
    FPortZone PortZone(PZ_StateCode, GetClass()->GetFName().GetIndex(), Frame->StateNode->GetFName().GetIndex());

    UState* OldStateNode = Frame->StateNode;
    if (Frame->LatentAction)
        (this->*GNatives[Frame->LatentAction])(*Frame, &DeltaSeconds);
    if (bDeleteMe)
        return;

    // run until the code ends or waits; give up after the fifth state change in one tick
    INT NumStateChanges = 0;
    while (GetStateFrame()->Code && !GetStateFrame()->LatentAction)
    {
        BYTE Buffer[16];
        GetStateFrame()->Step(this, Buffer);
        if (GetStateFrame()->StateNode != OldStateNode)
        {
            OldStateNode = GetStateFrame()->StateNode;
            if (++NumStateChanges > 4)
                return;
        }
        if (bDeleteMe)
            return;
    }
}

void AActor::UpdateAnimation(FLOAT DeltaSeconds)
{
    FPortZone PortZone(PZ_Animation);
    if (Mesh)
        Mesh->MeshGetInstance(this)->UpdateAnimation(DeltaSeconds);
}

void AActor::TickAuthoritative(FLOAT DeltaSeconds)
{
    eventTick(DeltaSeconds);
    ProcessState(DeltaSeconds);
    UpdateTimers(DeltaSeconds);

    // the actor is destroyed when its life span runs out
    if (LifeSpan != 0.f)
    {
        LifeSpan -= DeltaSeconds;
        if (LifeSpan <= 0.0001f)
        {
            XLevel->DestroyActor(this);
            return;
        }
    }
    // physics 0 is none; an autonomous proxy (role 3) moves itself
    if (!bDeleteMe && Physics != 0 && Role != 3)
        performPhysics(DeltaSeconds);
}

// 0x00116acc, pc (engine 0x10492930). movers have their own (AMover::performPhysics), so physics 8 is not handled here.
void AActor::performPhysics(FLOAT DeltaSeconds)
{
    FPortZone PortZone(PZ_Physics);
    // rotating actors nobody has seen for a second stop
    if (Physics == 5 && !bInterpolating && Level->TimeSeconds - LastRenderTime > 1.f)
        return;

    switch (Physics)
    {
    case 2:
        physFalling(DeltaSeconds, 0);
        break;
    case 5:
        break;
    case 6:
        physProjectile(DeltaSeconds, 0);
        break;
    case 10:
        physTrailer(DeltaSeconds);
        break;
    case 13:
        physKarma(DeltaSeconds);
        break;
    case 14:
        physKarmaRagDoll(DeltaSeconds);
        break;
    default:
        physRootMotion(DeltaSeconds);
        break;
    }

    if (!RotationRate.IsZero() && !bInterpolating)
        physicsRotation(DeltaSeconds);

    if (PendingTouch)
    {
        PendingTouch->eventPostTouch(this);
        AActor* Other = PendingTouch;
        PendingTouch = Other->PendingTouch;
        Other->PendingTouch = nullptr;
    }
}

void AActor::physFalling(FLOAT DeltaTime, INT Iterations)
{
    FLOAT KillZ = Region.Zone->KillZ;
    if (Region.Zone->bSoftKillZ)
        KillZ -= 2500.f;
    if (KillZ > Location.Z)
    {
        eventFellOutOfWorld(Region.Zone->KillZType);
        return;
    }
    if (!Region.ZoneNumber && !bIgnoreOutOfWorld)
    {
        // ROLE_Authority
        if (Role == 4 && IsA(APickup::StaticClass()))
            GLog->Logf(TEXT("%s fell out of the world at %f %f %f!"), GetFullName(), Location.X, Location.Y, Location.Z);
        eventFellOutOfWorld(0);
        return;
    }

    const FVector OldAcceleration = Acceleration;
    FCheckResult Hit(1.f);
    INT NumBounces = 0;
    FLOAT RemainingTime = DeltaTime;
    while (RemainingTime > 0.f && Iterations < 8)
    {
        Iterations++;
        FLOAT TimeTick = RemainingTime;
        if (RemainingTime > 0.05f)
            TimeTick = Min(0.05f, RemainingTime * 0.5f);
        RemainingTime -= TimeTick;
        bJustTeleported = 0;
        const FVector OldLocation = Location;
        FVector OldVelocity = Velocity;
        FLOAT NetBuoyancy = 0.f;
        FLOAT NetFluidFriction = 0.f;
        GetNetBuoyancy(NetBuoyancy, NetFluidFriction);
        APhysicsVolume* Volume = CurrentPhysicsVolume;
        Velocity = OldVelocity * (1.f - NetFluidFriction * TimeTick)
            + (Acceleration + Volume->Gravity * (1.f - NetBuoyancy / Mass)) * TimeTick;
        FVector Adjusted = (Volume->ZoneVelocity + Velocity) * TimeTick;
        XLevel->MoveActor(this, Adjusted, Rotation, Hit);
        if (bDeleteMe)
            return;
        if (Hit.Time < 1.f)
        {
            if (ShrinkCollision(Hit.Actor))
            {
                TimeTick = (1.f - Hit.Time) * TimeTick;
                Adjusted = (Velocity + CurrentPhysicsVolume->ZoneVelocity) * TimeTick;
                XLevel->MoveActor(this, Adjusted, Rotation, Hit);
            }
        }
        if (Hit.Time < 1.f)
        {
            if (bBounce)
            {
                eventHitWall(Hit.Normal, Hit.Actor, Hit.TypeOfMaterial);
                // PHYS_None
                if (Physics == 0)
                    return;
                if (NumBounces < 2)
                    RemainingTime += (1.f - Hit.Time) * TimeTick;
                NumBounces++;
            }
            else if (Hit.Normal.Z >= 0.7)
            {
                RemainingTime += (1.f - Hit.Time) * TimeTick;
                if (!bJustTeleported && Hit.Time > 0.1f && Hit.Time * TimeTick > 0.003f)
                    Velocity = (Location - OldLocation) / (Hit.Time * TimeTick);
                processLanded(Hit.Normal, Hit.Actor, RemainingTime, Iterations);
                return;
            }
            else
            {
                processHitWall(Hit.Normal, Hit.Actor, Hit.TypeOfMaterial);
                const FVector OldHitNormal = Hit.Normal;
                FVector Delta = (Adjusted - Hit.Normal * (Adjusted | Hit.Normal)) * (1.f - Hit.Time);
                if ((Delta | Adjusted) >= 0.f)
                {
                    if (Delta.Z > 0.f)
                        Delta = Delta * 0.5f;
                    XLevel->MoveActor(this, Delta, Rotation, Hit);
                    if (Hit.Time < 1.f)
                    {
                        if (Hit.Normal.Z >= 0.7)
                        {
                            processLanded(Hit.Normal, Hit.Actor, 0.f, Iterations);
                            return;
                        }
                        processHitWall(Hit.Normal, Hit.Actor, Hit.TypeOfMaterial);
                        TwoWallAdjust(Adjusted.SafeNormal(), Delta, Hit.Normal, OldHitNormal, Hit.Time);
                        // stuck between two slopes
                        const UBOOL bDitch = OldHitNormal.Z > 0.f && Hit.Normal.Z > 0.f && Delta.Z == 0.f
                            && (OldHitNormal | Hit.Normal) < 0.f;
                        XLevel->MoveActor(this, Delta, Rotation, Hit);
                        if (bDitch || Hit.Normal.Z >= 0.7)
                        {
                            processLanded(Hit.Normal, Hit.Actor, 0.f, Iterations);
                            return;
                        }
                    }
                }
                // only the horizontal part is taken from the move
                OldVelocity.X = (Location.X - OldLocation.X) / TimeTick;
                OldVelocity.Y = (Location.Y - OldLocation.Y) / TimeTick;
            }
        }
        if (!bJustTeleported && !bBounce)
        {
            Velocity = (Location - OldLocation) / TimeTick - CurrentPhysicsVolume->ZoneVelocity;
            if (OldVelocity.Z > Velocity.Z || OldVelocity.Z >= 0.f)
                Velocity = Velocity * 2.f - OldVelocity;
            const FLOAT TerminalVelocity = CurrentPhysicsVolume->TerminalVelocity;
            if (Velocity.SizeSquared() > TerminalVelocity * TerminalVelocity)
                Velocity = Velocity.SafeNormal() * CurrentPhysicsVolume->TerminalVelocity;
        }
    }
    Acceleration = OldAcceleration;
}

void AActor::GetNetBuoyancy(FLOAT& NetBuoyancy, FLOAT& NetFluidFriction)
{
    APhysicsVolume* Volume = CurrentPhysicsVolume;
    if (Volume->bWaterVolume)
    {
        // the part of the actor's height below the surface
        FLOAT Submerged = 1.f;
        if (CollisionHeight != 0.f && Buoyancy != 0.f)
        {
            FCheckResult Hit(1.f);
            if (Volume->Brush)
            {
                Volume->Brush->LineCheck(Hit, Volume, Location - FVector(0.f, 0.f, CollisionHeight),
                    Location + FVector(0.f, 0.f, CollisionHeight), FVector(0.f, 0.f, 0.f), 0, 0);
                if (Hit.Time != 1.f)
                    Submerged = 1.f - Hit.Time;
            }
        }
        NetBuoyancy = Buoyancy * Submerged;
        NetFluidFriction = Volume->FluidFriction * Submerged;
        return;
    }
    if (Volume->Gravity.Z != Level->GetDefaultPhysicsVolume()->Gravity.Z)
    {
        NetBuoyancy = Buoyancy * 0.5f;
        NetFluidFriction = CurrentPhysicsVolume->FluidFriction * 0.5f;
    }
}

UBOOL AActor::physRootMotion(FLOAT DeltaTime)
{
    FMatrix Root;
    if (!MeshInstance || !MeshInstance->GetMoveCoords(&Root, 1))
        return 0;
    SetRotation(Root.Rotator());
    moveSmooth(FVector(Root.M[3][0], Root.M[3][1], Root.M[3][2]) - Location);
    return 1;
}

void AActor::physProjectile(FLOAT DeltaTime, INT Iterations)
{
    FLOAT KillZ = Region.Zone->KillZ;
    if (Region.Zone->bSoftKillZ)
        KillZ -= 2500.f;
    if (KillZ > Location.Z)
    {
        eventFellOutOfWorld(Region.Zone->KillZType);
        return;
    }
    FLOAT RemainingTime = DeltaTime;
    INT NumBounces = 0;
    if (!Region.ZoneNumber && !bIgnoreOutOfWorld)
    {
        XLevel->DestroyActor(this);
        return;
    }
    bJustTeleported = 0;
    FCheckResult Hit(1.f);
    // a projectile that shrank against an actor gets its size back once it no longer touches it
    if (bCollideActors)
    {
        AProjectile* Proj = Cast<AProjectile>(this);
        INT Index;
        if (Proj && Proj->ZeroCollider && !Touching.FindItem(Proj->ZeroCollider, Index))
        {
            Proj->ZeroCollider = nullptr;
            AActor* Default = static_cast<AActor*>(GetClass()->GetDefaultObject());
            SetCollisionSize(Default->CollisionRadius, Default->CollisionHeight);
        }
    }
    if (!(DeltaTime > 0.f))
        return;
    // the move covers the whole DeltaTime on each pass
    do
    {
        Iterations++;
        if (Acceleration.X != 0.f || Acceleration.Y != 0.f || Acceleration.Z != 0.f)
        {
            Velocity = Velocity + Acceleration * RemainingTime;
            BoundProjectileVelocity();
        }
        const FLOAT TimeTick = RemainingTime;
        RemainingTime = 0.f;
        const FVector Adjusted = Velocity * DeltaTime;
        Hit.Time = 1.f;
        XLevel->MoveActor(this, Adjusted, Rotation, Hit, 0, 0, 0, 0, 0x1000);
        if (Hit.Time >= 1.f || bDeleteMe || bJustTeleported)
            return;
        if (ShrinkCollision(Hit.Actor))
        {
            RemainingTime = (1.f - Hit.Time) * TimeTick;
        }
        else
        {
            eventHitWall(Hit.Normal, Hit.Actor, Hit.TypeOfMaterial);
            if (!bBounce)
                return;
            if (NumBounces < 2)
                RemainingTime = (1.f - Hit.Time) * TimeTick;
            NumBounces++;
            // PHYS_Falling
            if (Physics == 2)
                physFalling(RemainingTime, Iterations);
        }
    } while (RemainingTime > 0.f);
}

void AActor::BoundProjectileVelocity()
{
    if ((Acceleration.X != 0.f || Acceleration.Y != 0.f || Acceleration.Z != 0.f)
        && Velocity.SizeSquared() > Acceleration.SizeSquared())
    {
        Velocity = Velocity.SafeNormal();
        Velocity = Velocity * Acceleration.Size();
    }
}

void AProjectile::BoundProjectileVelocity()
{
    if (Velocity.SizeSquared() > MaxSpeed * MaxSpeed)
    {
        Velocity = Velocity.SafeNormal();
        Velocity = Velocity * MaxSpeed;
    }
}

UBOOL AProjectile::ShrinkCollision(AActor* HitActor)
{
    if (!bSwitchToZeroCollision || (CollisionHeight == 0.f && CollisionRadius == 0.f))
        return 0;
    if (HitActor->bBlockZeroExtentTraces)
    {
        AStaticMeshActor* MeshActor = Cast<AStaticMeshActor>(HitActor);
        if (!MeshActor || !MeshActor->bExactProjectileCollision)
            return 0;
    }
    SetCollisionSize(0.f, 0.f);
    ZeroCollider = HitActor;
    return 1;
}

void AActor::SetCollisionSize(FLOAT NewRadius, FLOAT NewHeight)
{
    if (bCollideActors && XLevel && XLevel->Hash)
        XLevel->Hash->RemoveActor(this);
    CollisionRadius = NewRadius;
    CollisionHeight = NewHeight;
    if (bCollideActors && XLevel && XLevel->Hash)
        XLevel->Hash->AddActor(this);
    bNetDirty = 1;
}

// follows the owner while it has no base. a sprite can sit at its PrePivot from the owner or Mass behind it; anything
// else takes the owner's rotation or faces against its velocity.
void AActor::physTrailer(FLOAT DeltaTime)
{
    if (!Owner || Base)
        return;
    // DT_Sprite
    if (DrawType == 1)
    {
        if (bTrailerPrePivot)
            XLevel->FarMoveActor(this, Owner->Location + PrePivot, 0, 1, 0);
        else if (bTrailerSameRotation)
            XLevel->FarMoveActor(this, Owner->Location - Owner->Rotation.Vector() * Mass, 0, 1, 0);
        else
            XLevel->FarMoveActor(this, Owner->Location, 0, 1, 0);
        return;
    }
    XLevel->FarMoveActor(this, Owner->Location, 0, 1, 0);
    FCheckResult Hit(1.f);
    if (bTrailerAllowRotation)
        return;
    FRotator NewRotation;
    if (bTrailerSameRotation)
        NewRotation = Owner->Rotation;
    else if (fabsf(Owner->Velocity.X) < 0.0001f && fabsf(Owner->Velocity.Y) < 0.0001f
        && fabsf(Owner->Velocity.Z) < 0.0001f)
        NewRotation = FRotator(16384, 0, 0);
    else
        NewRotation = (-Owner->Velocity).Rotation();
    XLevel->MoveActor(this, FVector(0.f, 0.f, 0.f), NewRotation, Hit);
}

void AActor::physicsRotation(FLOAT DeltaTime)
{
    if (!bRotateToDesired && !bFixedRotationDir)
        return;
    if (bRotateToDesired && Rotation == DesiredRotation)
        return;

    FRotator NewRotation = Rotation;
    const FRotator DeltaRotation = RotationRate * DeltaTime;
    if (DeltaRotation.Yaw && (!bRotateToDesired || DesiredRotation.Yaw != NewRotation.Yaw))
        NewRotation.Yaw = fixedTurn(NewRotation.Yaw, DesiredRotation.Yaw, DeltaRotation.Yaw);
    if (DeltaRotation.Pitch && (!bRotateToDesired || DesiredRotation.Pitch != NewRotation.Pitch))
        NewRotation.Pitch = fixedTurn(NewRotation.Pitch, DesiredRotation.Pitch, DeltaRotation.Pitch);
    if (DeltaRotation.Roll && (!bRotateToDesired || DesiredRotation.Roll != NewRotation.Roll))
        NewRotation.Roll = fixedTurn(NewRotation.Roll, DesiredRotation.Roll, DeltaRotation.Roll);

    if (NewRotation != Rotation)
    {
        FCheckResult Hit(1.f);
        XLevel->MoveActor(this, FVector(0.f, 0.f, 0.f), NewRotation, Hit);
    }
    if (bRotateToDesired && Rotation == DesiredRotation)
        eventEndedRotation();
}

// a fixed direction turns one way (towards Desired only when rotating to it); otherwise it takes the short way
INT AActor::fixedTurn(INT Current, INT Desired, INT DeltaRate)
{
    if (DeltaRate == 0)
        return Current & 0xffff;
    Current &= 0xffff;
    Desired &= 0xffff;

    INT Result = Current;
    if (bFixedRotationDir)
    {
        if (!bRotateToDesired)
            Result = Current + DeltaRate;
        else if (DeltaRate > 0)
        {
            const INT Delta = (Current > Desired ? Desired + 0x10000 : Desired) - Current;
            Result = Current + (DeltaRate <= Delta ? DeltaRate : Delta);
        }
        else
        {
            const INT Delta = Desired - (Current < Desired ? Current + 0x10000 : Current);
            Result = Current + (DeltaRate >= Delta ? DeltaRate : Delta);
        }
    }
    else if (bRotateToDesired)
    {
        const INT Rate = Abs(DeltaRate);
        if (Current > Desired)
        {
            if (Current - Desired < 0x8000)
                Result = Current - Min(Current - Desired, Rate);
            else
                Result = Current + Min(Desired - Current + 0x10000, Rate);
        }
        else
        {
            if (Desired - Current < 0x8000)
                Result = Current + Min(Desired - Current, Rate);
            else
                Result = Current - Min(Current - Desired + 0x10000, Rate);
        }
    }
    return Result & 0xffff;
}

// 0x001101ce. CT's name. slides Delta along the second wall hit, or along the crease of both walls when they face apart.
void AActor::TwoWallAdjust(const FVector& DesiredDir, FVector& Delta, const FVector& HitNormal, const FVector& OldHitNormal, FLOAT HitTime)
{
    if ((OldHitNormal | HitNormal) > 0.f)
    {
        Delta = (Delta - HitNormal * (Delta | HitNormal)) * (1.f - HitTime);
        if ((Delta | DesiredDir) <= 0.f)
            Delta = FVector(0.f, 0.f, 0.f);
    }
    else
    {
        const FVector DesiredDirection = (HitNormal ^ OldHitNormal).SafeNormal();
        Delta = DesiredDirection * ((Delta | DesiredDirection) * (1.f - HitTime));
        if ((Delta | DesiredDir) < 0.f)
            Delta = Delta * -1.f;
    }
}

void APawn::UpdateSphyll()
{
    if (McdModel* Model = getKModel())
    {
        if (!McdModelGetBody(Model))
        {
            KU2METransform(McdModelGetTransformPtr(Model), Location, Rotation);
            if (static_cast<BYTE>(McdModelGetGeometry(Model)->TypeId))
                McdModelUpdate(Model);
        }
    }
}

// pawns are left to the pawn's own handling
void AActor::processHitWall(const FVector& HitNormal, AActor* HitActor, BYTE Unknown)
{
    if (HitActor->IsA(APawn::StaticClass()))
        return;
    eventHitWall(HitNormal, HitActor, Unknown);
}

// a bouncing volume throws the actor back up; otherwise a falling actor stops. the kill height is the actor's zone's,
// with no soft kill margin (xbox 0x00114cf8, pc 0x104906c0)
void AActor::processLanded(const FVector& HitNormal, AActor* HitActor, FLOAT RemainingTime, INT Iterations)
{
    if (Region.Zone->KillZ > Location.Z)
        eventFellOutOfWorld(Region.Zone->KillZType);
    if (bDeleteMe)
        return;
    if (CurrentPhysicsVolume->bBounceVelocity && !CurrentPhysicsVolume->ZoneVelocity.IsZero())
    {
        Velocity = CurrentPhysicsVolume->ZoneVelocity + FVector(0.f, 0.f, 80.f);
        return;
    }
    eventLanded(HitNormal);
    // PHYS_Falling
    if (Physics == 2)
    {
        setPhysics(0, HitActor, HitNormal);
        Velocity = FVector(0.f, 0.f, 0.f);
    }
    if (bOrientOnSlope && Physics == 0)
    {
        FCheckResult Hit(1.f);
        XLevel->MoveActor(this, FVector(0.f, 0.f, 0.f), FindSlopeRotation(HitNormal, Rotation), Hit);
    }
}

// a controlled pawn that runs into a wall while heading towards its destination tells the controller, and a walking
// pawn that can crouch tries to crouch under it or jumps
void APawn::processHitWall(const FVector& HitNormal, AActor* HitActor, BYTE Unknown)
{
    FVector Normal = HitNormal;
    if (!HitActor || HitActor->IsA(APawn::StaticClass()))
        return;
    if (!bDirectHitWall && Controller)
    {
        if (Acceleration.X == 0.f && Acceleration.Y == 0.f && Acceleration.Z == 0.f)
            return;
        FVector Dir = (Controller->Destination - Location).SafeNormal();
        // PHYS_Walking
        if (Physics == 1)
        {
            Normal.Z = 0.f;
            Normal = Normal.SafeNormal();
            Dir.Z = 0.f;
            Dir = Dir.SafeNormal();
        }
        if ((Normal | Dir) > Controller->MinHitWall)
            return;
        if (Controller->eventNotifyHitWall(Normal, HitActor))
            return;
        // PHYS_Falling
        if (Physics != 2)
        {
            UBOOL bTriedCrouch = 0;
            if (Physics == 1 && !IsHumanControlled() && bCanCrouch && !bIsCrouched)
            {
                if (CanCrouchWalk(Location, Location + Dir * CollisionRadius))
                    return;
                bTriedCrouch = 1;
            }
            // moved down onto the floor, then the crouch again from there
            FCheckResult Hit(1.f);
            XLevel->MoveActor(this, FVector(0.f, 0.f, -35.f), Rotation, Hit);
            if (bTriedCrouch && CanCrouchWalk(Location, Location + Dir * CollisionRadius))
                return;
            if (Controller)
                Controller->AdjustFromWall(Normal, HitActor);
        }
    }
    eventHitWall(Normal, HitActor, Unknown);
}

// tries a step to one side of the way to the destination, then the other, checking that the destination can be
// seen from beside the pawn and that the step and the way forward from it are clear. a walking pawn that can jump
// then tries jumping over the wall.
UBOOL APawn::PickWallAdjust(const FVector& WallHitNormal)
{
    // PHYS_Falling
    if (Physics == 2 || !Controller)
        return 0;
    // PHYS_Swimming, PHYS_Flying
    if (Physics == 4 || Physics == 3)
        return Pick3DWallAdjust(WallHitNormal);

    FCheckResult Hit(1.f);
    const FVector ViewPoint = Location + FVector(0.f, 0.f, BaseEyeHeight);
    FLOAT AdjustDist = CollisionRadius * 1.5f + 16.f;
    FVector Dir = Controller->Destination - Location;
    AActor* TargetGeometry = Controller->MoveTarget ? Controller->MoveTarget->AssociatedLevelGeometry() : nullptr;
    // already there
    if (CollisionHeight > Dir.Z && 0.f > Dir.Y * Dir.Y + Dir.X * Dir.X - CollisionRadius * CollisionRadius)
        return 0;
    Dir.Z = 0.f;
    const FLOAT DirLength = Dir.Size();
    if (DirLength == 0.f)
        return 0;
    Dir = Dir * (1.f / DirLength);

    XLevel->SingleLineCheck(Hit, this, Controller->Destination, ViewPoint, 0x286, FVector(0.f, 0.f, 0.f));
    if (Hit.Actor && Hit.Actor != TargetGeometry)
        AdjustDist += CollisionRadius;

    // the destination seen from beside the pawn, first on the left
    FVector Side(Dir.Y, Dir.X * -1.f, 0.f);
    FVector Check = Side * 1.4f * CollisionRadius;
    UBOOL bCheckedBoth = 0;
    XLevel->SingleLineCheck(Hit, this, Controller->Destination, ViewPoint + Check, 0x286, FVector(0.f, 0.f, 0.f));
    if (Hit.Actor && Hit.Actor != TargetGeometry)
    {
        Side = Side * -1.f;
        Check = Check * -1.f;
        bCheckedBoth = 1;
        XLevel->SingleLineCheck(Hit, this, Controller->Destination, ViewPoint + Check, 0x286, FVector(0.f, 0.f, 0.f));
    }
    if (Hit.Actor && Hit.Actor != TargetGeometry)
        return 0;

    const FVector Forward = Dir * 14.f;
    const FVector Extent(CollisionRadius, CollisionRadius, CollisionHeight);
    Side = Side * AdjustDist;
    XLevel->SingleLineCheck(Hit, this, Location + Side, Location, 0x286, Extent);
    if (Hit.Time == 1.f)
    {
        XLevel->SingleLineCheck(Hit, this, Location + Side + Forward, Location + Side, 0x286, Extent);
        if (Hit.Time == 1.f)
        {
            Controller->SetAdjustLocation(Location + Side);
            return 1;
        }
    }
    if (!bCheckedBoth)
    {
        XLevel->SingleLineCheck(Hit, this, Controller->Destination, ViewPoint + Check * -1.f, 0x286,
            FVector(0.f, 0.f, 0.f));
        if (1.f > Hit.Time)
            return 0;
        Side = Side * -1.f;
        XLevel->SingleLineCheck(Hit, this, Location + Side, Location, 0x286, Extent);
        if (Hit.Time == 1.f)
        {
            XLevel->SingleLineCheck(Hit, this, Location + Side + Forward, Location + Side, 0x286, Extent);
            if (Hit.Time == 1.f)
            {
                Controller->SetAdjustLocation(Location + Side);
                return 1;
            }
        }
    }

    // PHYS_Walking
    // pc (engine 0x10486f20): the jump is for pawns that may fall off ledges, as on the xbox; this read bCanJump
    if (Physics != 1 || !bCanLedgeFall)
        return 0;
    XLevel->SingleLineCheck(Hit, this, Location + FVector(0.f, 0.f, 96.f), Location, 0x86, Extent);
    const FLOAT UpTime = Hit.Time;
    if (!(UpTime > 0.5f))
        return 0;
    const FVector Up = FVector(0.f, 0.f, 96.f) * UpTime;
    XLevel->SingleLineCheck(Hit, this, Location + Up + Forward, Location + Up, 0x286, Extent);
    // a trace time is never above 1, so this second try never runs
    if (1.f > Hit.Time && UpTime > 1.f)
    {
        const FVector FullUp(0.f, 0.f, 96.f);
        XLevel->SingleLineCheck(Hit, this, Location + FullUp + Forward, Location + FullUp, 0x286, Extent);
    }
    if (Hit.Time != 1.f)
        return 0;

    // jumps towards the destination
    Dir = Controller->Destination - Location;
    Dir.Z = 0.f;
    Dir = Dir.SafeNormal();
    Velocity = Dir * GroundSpeed;
    bNoJumpAdjust = 1;
    Acceleration = Dir * AccelRate;
    Velocity.Z = JumpZ;
    Controller->bJumpOverWall = 1;
    Controller->bNotifyApex = 1;
    // PHYS_Falling
    setPhysics(2, nullptr, FVector(0.f, 0.f, 1.f));
    return 1;
}

// as PickWallAdjust, but a pawn close under or over its destination first tries a step straight up or down, and
// after the sides it tries up then down instead of a jump. a trace counts as blocked unless it hits the target's
// geometry, even when it hits nothing.
UBOOL APawn::Pick3DWallAdjust(const FVector& WallHitNormal)
{
    FCheckResult Hit(1.f);
    const FVector ViewPoint = Location + FVector(0.f, 0.f, BaseEyeHeight);
    const FLOAT AdjustDist = CollisionRadius * 1.5f + 16.f;
    FVector Dir = Controller->Destination - Location;
    const FLOAT DirZ = Dir.Z;
    Dir.Z = 0.f;
    AActor* TargetGeometry = Controller->MoveTarget ? Controller->MoveTarget->AssociatedLevelGeometry() : nullptr;
    const FVector Extent(CollisionRadius, CollisionRadius, CollisionHeight);
    // 1 when up was tried first, -1 when down was
    INT VerticalTried = 0;
    if (CollisionHeight > DirZ)
    {
        const FLOAT DistSquared = Dir.Y * Dir.Y + Dir.X * Dir.X;
        // already there
        if (0.f > DistSquared - CollisionRadius * CollisionRadius)
            return 0;
        if (CollisionHeight * CollisionHeight * 4.f > DistSquared)
        {
            FLOAT Up = CollisionHeight;
            VerticalTried = 1;
            if (Controller->Destination.Z > Location.Z)
            {
                Up = Up * -1.f;
                VerticalTried = -1;
            }
            XLevel->SingleLineCheck(Hit, this, Location + FVector(0.f, 0.f, Up), Location, 0x286, Extent);
            if (Hit.Time == 1.f)
            {
                const FVector Forward = Dir.SafeNormal() * CollisionRadius;
                const FVector Raised = Location + FVector(0.f, 0.f, Up);
                XLevel->SingleLineCheck(Hit, this, Raised + Forward, Raised, 0x286, Extent);
                if (Hit.Time == 1.f)
                {
                    Controller->SetAdjustLocation(Raised);
                    return 1;
                }
            }
        }
    }

    const FLOAT DirLength = Dir.Size();
    if (DirLength == 0.f)
        return 0;
    Dir = Dir * (1.f / DirLength);
    XLevel->SingleLineCheck(Hit, this, Controller->Destination, ViewPoint, 0x286, FVector(0.f, 0.f, 0.f));
    if (Hit.Actor != TargetGeometry && DirZ > 0.f)
    {
        // the destination is above: a step up by the full height
        XLevel->SingleLineCheck(Hit, this, Location + FVector(0.f, 0.f, CollisionHeight * 2.f), Location, 0x286,
            Extent);
        if (Hit.Time == 1.f)
        {
            Controller->SetAdjustLocation(Location + FVector(0.f, 0.f, CollisionHeight));
            return 1;
        }
    }

    // the destination seen from beside the pawn, first on the left
    FVector Side(Dir.Y, Dir.X * -1.f, 0.f);
    FVector Check = Side * 1.4f * CollisionRadius;
    UBOOL bCheckedBoth = 0;
    XLevel->SingleLineCheck(Hit, this, Controller->Destination, ViewPoint + Check, 0x286, FVector(0.f, 0.f, 0.f));
    if (Hit.Actor != TargetGeometry)
    {
        Side = Side * -1.f;
        Check = Check * -1.f;
        bCheckedBoth = 1;
        XLevel->SingleLineCheck(Hit, this, Controller->Destination, ViewPoint + Check, 0x286, FVector(0.f, 0.f, 0.f));
        if (Hit.Actor != TargetGeometry)
            return 0;
    }

    const FVector Forward = Dir * 14.f;
    Side = Side * AdjustDist;
    XLevel->SingleLineCheck(Hit, this, Location + Side, Location, 0x286, Extent);
    if (Hit.Time == 1.f)
    {
        XLevel->SingleLineCheck(Hit, this, Location + Side + Forward, Location + Side, 0x286, Extent);
        if (Hit.Time == 1.f)
        {
            Controller->SetAdjustLocation(Location + Side);
            return 1;
        }
    }
    if (!bCheckedBoth)
    {
        XLevel->SingleLineCheck(Hit, this, Controller->Destination, ViewPoint + Check * -1.f, 0x286,
            FVector(0.f, 0.f, 0.f));
        if (1.f > Hit.Time)
            return 0;
        Side = Side * -1.f;
        XLevel->SingleLineCheck(Hit, this, Location + Side, Location, 0x286, Extent);
        if (Hit.Time == 1.f)
        {
            XLevel->SingleLineCheck(Hit, this, Location + Side + Forward, Location + Side, 0x286, Extent);
            if (Hit.Time == 1.f)
            {
                Controller->SetAdjustLocation(Location + Side);
                return 1;
            }
        }
    }

    // straight up unless that was tried first, then straight down unless that was
    FLOAT Up = CollisionHeight;
    if (VerticalTried != 1)
    {
        XLevel->SingleLineCheck(Hit, this, Location + FVector(0.f, 0.f, Up), Location, 0x286, Extent);
        if (Hit.Time == 1.f)
        {
            XLevel->SingleLineCheck(Hit, this, Location + FVector(0.f, 0.f, Up) + Forward,
                Location + FVector(0.f, 0.f, Up), 0x286, Extent);
            if (Hit.Time == 1.f)
            {
                Controller->SetAdjustLocation(Location + FVector(0.f, 0.f, Up));
                return 1;
            }
        }
    }
    if (VerticalTried == -1)
        return 0;
    Up = Up * -1.f;
    XLevel->SingleLineCheck(Hit, this, Location + FVector(0.f, 0.f, Up), Location, 0x286, Extent);
    if (Hit.Time != 1.f)
        return 0;
    XLevel->SingleLineCheck(Hit, this, Location + FVector(0.f, 0.f, Up) + Forward, Location + FVector(0.f, 0.f, Up),
        0x286, Extent);
    if (Hit.Time != 1.f)
        return 0;
    Controller->SetAdjustLocation(Location + FVector(0.f, 0.f, Up));
    return 1;
}

// traces the crouched pawn's path, first as a line at crouched eye level, then with the crouched size
UBOOL APawn::CanCrouchWalk(const FVector& Start, const FVector& Dest)
{
    const FLOAT HeightAdjust = CrouchHeight - CollisionHeight;
    if (!bCanCrouch)
        return 0;
    FCheckResult Hit(1.f);
    XLevel->SingleLineCheck(Hit, this, Dest + FVector(0.f, 0.f, HeightAdjust), Start + FVector(0.f, 0.f, HeightAdjust),
        0x286, FVector(0.f, 0.f, 0.f));
    if (Hit.Actor)
        return 0;
    XLevel->SingleLineCheck(Hit, this, Dest + FVector(0.f, 0.f, HeightAdjust), Start + FVector(0.f, 0.f, HeightAdjust),
        0x86, FVector(CrouchRadius, CrouchRadius, CrouchHeight));
    if (Hit.Time != 1.f)
        return 0;
    bWantsToCrouch = 1;
    bTryToUncrouch = 1;
    UncrouchTime = 0.5f;
    return 1;
}

// a pawn with no ground under its middle is moved to a free spot nearby and pushed a little sideways
void APawn::processLanded(const FVector& HitNormal, AActor* HitActor, FLOAT RemainingTime, INT Iterations)
{
    FCheckResult Hit(1.f);
    XLevel->SingleLineCheck(Hit, this, Location - FVector(0.f, 0.f, CollisionHeight * 0.2f + 8.f), Location, 0x297,
        FVector(CollisionRadius * 0.9f, CollisionRadius * 0.9f, CollisionHeight * 0.9f));
    const BYTE TypeOfMaterial = Hit.TypeOfMaterial;
    if (Hit.Time == 1.f)
    {
        FVector Spot = Location;
        if (XLevel->FindSpot(FVector(CollisionRadius * 1.1f, CollisionRadius * 1.1f, CollisionHeight * 1.1f), Spot) &&
            Spot != Location)
        {
            XLevel->FarMoveActor(this, Spot, 0, 0, 0);
            Velocity.X += appRand() * (60.f / 32767.f) - 30.f;
            Velocity.Y += appRand() * (60.f / 32767.f) - 30.f;
            return;
        }
    }

    Floor = HitNormal;
    if (!Controller || !Controller->eventNotifyLanded(HitNormal))
        eventLanded(HitNormal);
    // PHYS_Falling
    if (Physics == 2)
    {
        // root motion starts again from here
        USkeletalMeshInstance* Instance = Cast<USkeletalMeshInstance>(MeshInstance);
        if (Instance && Instance->GetMoveCoords(&Instance->MoveStart, 0))
            Instance->MoveStart = Instance->MoveStart.Inverse() * LocalToWorld();
        setPhysics(1, HitActor, HitNormal);
        PlayOwnedFootstepSound(TypeOfMaterial, 9, nullptr);
    }
    // PHYS_Walking
    if (Physics == 1)
        Acceleration = Acceleration.SafeNormal();
    startNewPhysics(RemainingTime, Iterations);
    if (!Controller && Physics == 0)
    {
        FCheckResult SlopeHit(1.f);
        XLevel->MoveActor(this, FVector(0.f, 0.f, 0.f), FindSlopeRotation(HitNormal, Rotation), SlopeHit);
    }
}

// 0x00118f43
void APawn::startSwimming(const FVector& OldLocation, const FVector& OldVelocity, FLOAT TimeTick, FLOAT RemainingTime, INT Iterations)
{
    if (!bJustTeleported && !bBounce)
    {
        if (TimeTick > 0.f)
            Velocity = (Location - OldLocation) / TimeTick;
        // faithful: physWalking and physSpider pass Velocity itself as OldVelocity, which leaves it as it is
        Velocity = Velocity * 2.f - OldVelocity;
        const FLOAT Terminal = CurrentPhysicsVolume->TerminalVelocity;
        if (Velocity.SizeSquared() > Terminal * Terminal)
            Velocity = Velocity.SafeNormal() * Terminal;
    }
    // back to the surface, adding the time that was spent above it
    const FVector WaterLine = findWaterLine(Location, OldLocation);
    if (WaterLine != Location)
    {
        RemainingTime += (WaterLine - Location).Size() / (Location - OldLocation).Size() * TimeTick;
        FCheckResult Hit(1.f);
        XLevel->MoveActor(this, WaterLine - Location, Rotation, Hit);
    }
    // a slow entry sinks a little
    if (Velocity.Z > -160.f && Velocity.Z < 0.f)
        Velocity.Z = static_cast<FLOAT>(-80.0 - Velocity.Size2D() * 0.7);
    if (RemainingTime > 0.01f && Iterations < 8)
        physSwimming(RemainingTime, Iterations);
}

// air control steers within limits: a slow fall may speed up to 10 units, a fast one keeps its 2D speed
void APawn::physFalling(FLOAT DeltaTime, INT Iterations)
{
    FLOAT CurrentAirControl = AirControl;
    FVector OldAcceleration = Acceleration;
    FCheckResult Hit(1.f);
    FLOAT MaxSpeed2D = 0.f;
    Acceleration.Z = 0.f;
    if (CurrentAirControl > 0.05f)
    {
        // no air control when it would steer into something
        const FVector AccelDir = Acceleration.SafeNormal();
        const FVector Extent(CollisionRadius, CollisionRadius, CollisionHeight);
        FVector TestWalk = Location;
        TestWalk.X += (Velocity.X + AccelDir.X * AccelRate * CurrentAirControl) * DeltaTime;
        TestWalk.Y += (Velocity.Y + AccelDir.Y * AccelRate * CurrentAirControl) * DeltaTime;
        XLevel->SingleLineCheck(Hit, this, TestWalk, Location, 0x286, Extent);
        if (Hit.Actor)
            CurrentAirControl = 0.f;
    }
    FLOAT MaxAccel = CurrentAirControl * AccelRate;
    const FLOAT Speed2D = Velocity.Size2D();
    if (Speed2D < 10.f && CurrentAirControl > 0.f)
    {
        MaxAccel = (10.f - Speed2D) / DeltaTime + MaxAccel;
    }
    else if (Speed2D >= GroundSpeed)
    {
        if (CurrentAirControl > 0.05f)
            MaxSpeed2D = Speed2D;
        else
            MaxAccel = 1.f;
    }
    if (Acceleration.SizeSquared() > MaxAccel * MaxAccel)
        Acceleration = Acceleration.SafeNormal() * MaxAccel;

    FLOAT RemainingTime = DeltaTime;
    FVector OldLocation = Location;
    while (RemainingTime > 0.f && Iterations < 8)
    {
        Iterations++;
        FLOAT TimeTick = RemainingTime;
        if (RemainingTime > 0.05f)
            TimeTick = Min(0.05f, RemainingTime * 0.5f);
        bJustTeleported = 0;
        OldLocation = Location;
        const FVector OldVelocity = Velocity;
        RemainingTime -= TimeTick;
        Velocity = OldVelocity + (CurrentPhysicsVolume->Gravity + Acceleration) * TimeTick;
        eventModifyVelocity(TimeTick, OldVelocity);
        if (Controller && Controller->bNotifyApex && Velocity.Z <= 0.f)
        {
            bJustTeleported = 1;
            Controller->bNotifyApex = 0;
            Controller->eventNotifyJumpApex();
            Controller->bJumpOverWall = 0;
        }
        if (MaxSpeed2D != 0.f && Velocity.X * Velocity.X + Velocity.Y * Velocity.Y > MaxSpeed2D * MaxSpeed2D)
        {
            const FVector Velocity2D = FVector(Velocity.X, Velocity.Y, 0.f).SafeNormal() * MaxSpeed2D;
            Velocity.X = Velocity2D.X;
            Velocity.Y = Velocity2D.Y;
        }

        const FVector Adjusted = (Velocity + CurrentPhysicsVolume->ZoneVelocity) * TimeTick;
        XLevel->MoveActor(this, Adjusted, Rotation, Hit);
        if (bDeleteMe)
            return;
        // PHYS_Swimming
        if (Physics == 3)
        {
            startSwimming(OldLocation, OldVelocity, TimeTick, RemainingTime + TimeTick * (1.f - Hit.Time), Iterations);
            return;
        }
        if (Hit.Time < 1.f)
        {
            if (Hit.Normal.Z >= 0.7)
            {
                RemainingTime += TimeTick * (1.f - Hit.Time);
                if (!bJustTeleported && Hit.Time > 0.1f && Hit.Time * TimeTick > 0.003f)
                    Velocity = (Location - OldLocation) * (1.f / (Hit.Time * TimeTick));
                processLanded(Hit.Normal, Hit.Actor, RemainingTime, Iterations);
                return;
            }
            // a bot falling straight down keeps pushing the way it moves
            if (OldAcceleration.X == 0.f && OldAcceleration.Y == 0.f && OldAcceleration.Z == 0.f && Cast<AAIController>(Controller))
            {
                Acceleration = Velocity;
                Acceleration.Z = 0.f;
                Acceleration = Acceleration.SafeNormal() * AccelRate;
                OldAcceleration = Acceleration;
            }
            else
            {
                processHitWall(Hit.Normal, Hit.Actor, Hit.TypeOfMaterial);
            }
            const FVector OldHitNormal = Hit.Normal;
            FVector Delta = (Adjusted - Hit.Normal * (Adjusted | Hit.Normal)) * (1.f - Hit.Time);
            if ((Delta | Adjusted) >= 0.f)
            {
                XLevel->MoveActor(this, Delta, Rotation, Hit);
                if (Hit.Time < 1.f)
                {
                    if (Hit.Normal.Z < 0.7)
                    {
                        processHitWall(Hit.Normal, Hit.Actor, Hit.TypeOfMaterial);
                        TwoWallAdjust(Adjusted.SafeNormal(), Delta, Hit.Normal, OldHitNormal, Hit.Time);
                        // stuck between two slopes
                        const UBOOL bDitch = OldHitNormal.Z > 0.f && Hit.Normal.Z > 0.f && Delta.Z == 0.f && (OldHitNormal | Hit.Normal) < 0.f;
                        XLevel->MoveActor(this, Delta, Rotation, Hit);
                        if (!bDitch && Hit.Normal.Z < 0.7)
                            goto Limit;
                    }
                    processLanded(Hit.Normal, Hit.Actor, 0.f, Iterations);
                    return;
                }
            }
        }
    Limit:
        if (!bJustTeleported && Velocity.SizeSquared() > CurrentPhysicsVolume->TerminalVelocity * CurrentPhysicsVolume->TerminalVelocity)
            Velocity = Velocity.SafeNormal() * CurrentPhysicsVolume->TerminalVelocity;
    }
    Acceleration = OldAcceleration;
    if (Location != OldLocation)
        UpdateSphyll();
}

UBOOL APawn::physRootMotion(FLOAT DeltaTime)
{
    const UBOOL bMoved = AActor::physRootMotion(DeltaTime);
    if (bMoved)
        UpdateSphyll();
    return bMoved;
}

// without a base the constraint actor follows its karma position; with one the second frame is set again from
// KPos2 and the axes after PostEditMove.
void AKConstraint::physKarma(FLOAT DeltaTime)
{
    MdtConstraint* Constraint = getKConstraint();
    if (!Constraint)
        return;
    FCheckResult Hit(1.f);
    if (!Base)
    {
        FLOAT Position[3];
        MdtConstraintGetPosition(Constraint, Position);
        const FVector Delta(Position[0] * K_ME2UScale - Location.X, Position[1] * K_ME2UScale - Location.Y,
            Position[2] * K_ME2UScale - Location.Z);
        XLevel->MoveActor(this, Delta, FRotator(0, 0, 0), Hit);
    }
    else
    {
        PostEditMove();
        MdtConstraintBodySetAxesRel(Constraint, 1, KPriAxis2.X, KPriAxis2.Y, KPriAxis2.Z, KSecAxis2.X, KSecAxis2.Y, KSecAxis2.Z);
        MdtConstraintBodySetPositionRel(Constraint, 1, KPos2.X, KPos2.Y, KPos2.Z);
    }
    if (IsA(AKFixedPathJoint::StaticClass()))
    {
        const FVector Velocity = Base ? Base->Velocity * 0.02f : FVector(0.f, 0.f, 0.f);
        MdtFixedPathSetVelocity(MdtConstraintDCastFixedPath(Constraint), 1, Velocity.X, Velocity.Y, Velocity.Z);
    }
    static FName NAME_KForceExceed(TEXT("KForceExceed"));
    if (!IsProbing(NAME_KForceExceed))
        return;
    FLOAT Force[3];
    MdtConstraintGetForce(Constraint, 0, Force);
    // in double, rounded once (pc engine 0x10579700)
    const FLOAT ForceMag = static_cast<FLOAT>(sqrt(static_cast<DOUBLE>(Force[0]) * Force[0] + static_cast<DOUBLE>(Force[1]) * Force[1] + static_cast<DOUBLE>(Force[2]) * Force[2]));
    if (ForceMag > KForceThreshold)
        eventKForceExceed(ForceMag);
}

// 0x0010b263. the nav points follow their locators across, keeping their height; while paths build on the fly a
// changed number of nav points rebuilds them.
void AActor::PostEditMove()
{
    if (!GPathBuilder.bBuildOnTheFly || NavPts.Num() == NavPtLocs.Num())
    {
        for (INT i = 0; i < NavPts.Num(); i++)
        {
            if (!NavPts[i] || i >= NavPtLocs.Num())
                continue;
            const FVector Spot = GetMarkerSpotLocation(i);
            NavPts[i]->Location = FVector(Spot.X, Spot.Y, NavPts[i]->Location.Z);
            NavPts[i]->bMovedInEditor = 1;
            NavPts[i]->PostEditMove();
        }
    }
    else
    {
        ClearMarker();
        AddMyMarker(GPathBuilder.getScout());
    }
}

void KGetConstraintAxes(const FRotator& Rotation, FLOAT* Pri, FLOAT* Sec);

// 0x0007f3d9. stores the constraint's position and axes in each actor's karma frame; with one actor the second
// frame is the world.
void AKConstraint::PostEditMove()
{
    AActor* Actor1 = KConstraintActor1;
    AActor* Actor2 = KConstraintActor2;
    if (!Actor1)
    {
        if (!Actor2)
            return;
        Actor1 = Actor2;
        Actor2 = nullptr;
    }
    FMatrix TM1, TM2;
    KU2METransform(&TM1.M[0][0], Actor1->Location, Actor1->Rotation);
    if (Actor2)
        KU2METransform(&TM2.M[0][0], Actor2->Location, Actor2->Rotation);
    else
        TM2 = FMatrix::Identity;

    FVector PriAxis, SecAxis;
    KGetConstraintAxes(Rotation, &PriAxis.X, &SecAxis.X);
    const FVector Pos = Location * 0.02f;

    // world to body frame: the rotation rows are the body's axes. the terms in the pc's order (engine 0x1057a3f0)
    auto ToBody = [](const FMatrix& TM, const FVector& V)
    {
        return FVector(TM.M[0][2] * V.Z + TM.M[0][1] * V.Y + TM.M[0][0] * V.X,
                       TM.M[1][2] * V.Z + TM.M[1][1] * V.Y + TM.M[1][0] * V.X,
                       TM.M[2][2] * V.Z + TM.M[2][1] * V.Y + TM.M[2][0] * V.X);
    };
    KPos1 = ToBody(TM1, Pos - FVector(TM1.M[3][0], TM1.M[3][1], TM1.M[3][2]));
    KPriAxis1 = ToBody(TM1, PriAxis);
    KSecAxis1 = ToBody(TM1, SecAxis);
    KPos2 = ToBody(TM2, Pos - FVector(TM2.M[3][0], TM2.M[3][1], TM2.M[3][2]));
    KPriAxis2 = ToBody(TM2, PriAxis);
    KSecAxis2 = ToBody(TM2, SecAxis);
}

void KTermActorDynamics(AActor* Actor);
void KTermActorKarma(AActor* Actor);
void KTermConstraintKarma(AKConstraint* Constraint);
void KInitActorKarma(AActor* Actor);
void KInitConstraintKarma(AKConstraint* Constraint);

void AActor::setPhysics(BYTE NewPhysics, AActor* NewFloor, const FVector& NewFloorV)
{
    if (Physics == NewPhysics)
        return;
    const BYTE OldPhysics = Physics;
    Physics = NewPhysics;

    // PHYS_Karma, PHYS_KarmaRagDoll
    if (OldPhysics == 13)
    {
        if (AKConstraint* Constraint = Cast<AKConstraint>(this))
            KTermConstraintKarma(Constraint);
        else
            KTermActorDynamics(this);
    }
    else if (OldPhysics == 14)
    {
        KTermActorKarma(this);
    }
    if (Physics == 13 || Physics == 14)
    {
        if (IsA(AKConstraint::StaticClass()))
            PostEditMove();
        KInitActorKarma(this);
        // constraints on the actor are made again
        if (XLevel)
        {
            for (INT i = 0; i < XLevel->Actors.Num(); i++)
            {
                AKConstraint* Constraint = Cast<AKConstraint>(XLevel->Actors[i]);
                if (Constraint && (Constraint->KConstraintActor1 == this || Constraint->KConstraintActor2 == this))
                    KInitConstraintKarma(Constraint);
            }
        }
    }

    // PHYS_Walking, PHYS_None, PHYS_Rotating and PHYS_Spider keep a base
    if (Physics == 1 || Physics == 0 || Physics == 5 || Physics == 9)
    {
        if (!NewFloor)
            FindBase();
        else if (Base != NewFloor)
            SetBase(NewFloor, NewFloorV, 1);
    }
    else if (Base)
    {
        SetBase(nullptr, FVector(0.f, 0.f, 1.f), 1);
    }
    // PHYS_None, PHYS_Rotating, PHYS_RootMotion
    if (Physics == 0 || Physics == 5 || Physics == 12)
    {
        Velocity = FVector(0.f, 0.f, 0.f);
        Acceleration = FVector(0.f, 0.f, 0.f);
    }
    if (CurrentPhysicsVolume)
        CurrentPhysicsVolume->eventPhysicsChangedFor(this);
}

FRotator AActor::FindSlopeRotation(const FVector& FloorNormal, const FRotator& NewRotation)
{
    // the compare is in double
    if (!(FloorNormal.Z < 0.95) || (Abs(FloorNormal.X) < 0.0001f && Abs(FloorNormal.Y) < 0.0001f && Abs(FloorNormal.Z) < 0.0001f))
        return FRotator(0, NewRotation.Yaw, 0);

    const FVector YawDir = FRotator(0, NewRotation.Yaw, NewRotation.Roll).Vector();
    const FVector SlopeDir = YawDir - FloorNormal * (FloorNormal | YawDir);
    FRotator Result = NewRotation;
    Result.Pitch = SlopeDir.Rotation().Pitch;
    Result.Roll = (SlopeDir ^ FloorNormal).Rotation().Pitch;
    return Result;
}

FRotator APawn::FindSlopeRotation(const FVector& FloorNormal, const FRotator& NewRotation)
{
    // PHYS_Spider
    if (Physics == 9 && Controller)
        return FCoords(FVector(0.f, 0.f, 0.f), Controller->ViewY ^ Floor, Controller->ViewY, Floor).OrthoRotation();
    return AActor::FindSlopeRotation(FloorNormal, NewRotation);
}

UBOOL APawn::IsHumanControlled() const
{
    return Controller && Controller->IsAPlayerController();
}

void APawn::startNewPhysics(FLOAT DeltaTime, INT Iterations)
{
    if (DeltaTime < 0.00001f)
        return;
    switch (Physics)
    {
    case 2:
        physFalling(DeltaTime, Iterations);
        break;
    case 13:
        physKarma(DeltaTime);
        break;
    case 14:
        physKarmaRagDoll(DeltaTime);
        break;
    default:
        if (physRootMotion(DeltaTime))
            return;
        switch (Physics)
        {
        case 1:
            physWalking(DeltaTime, Iterations);
            break;
        case 3:
            physSwimming(DeltaTime, Iterations);
            break;
        case 4:
            physFlying(DeltaTime, Iterations);
            break;
        case 9:
            physSpider(DeltaTime, Iterations);
            break;
        }
        // a bot that faces the enemy it focuses on has acquired it
        if (Controller && !IsHumanControlled() && Controller->Enemy && Controller->Focus == Controller->Enemy &&
            Abs<INT>(static_cast<SWORD>(Rotation.Yaw - DesiredRotation.Yaw)) < 0x800)
            Controller->bEnemyAcquired = 1;
        break;
    }
}

// moves in steps of at most 0.05 seconds, stepping up what blocks it and keeping to the floor. without a walkable floor
// the pawn falls, or goes back when it may not.
void APawn::physWalking(FLOAT DeltaTime, INT Iterations)
{
    if (!Controller)
        return;
    if (bUseAnalogSpeed || GroundSpeed > MaximumDesiredSpeed)
    {
        const UBOOL bNewIsWalking = !(MaximumDesiredSpeed > WalkSpeedRatio * GroundSpeed * 1.33f);
        if (bNewIsWalking != bIsWalking)
            eventSetWalking(bNewIsWalking);
    }

    Velocity.Z = 0.f;
    Acceleration.Z = 0.f;
    const FVector AccelDir = Acceleration.SafeNormal();
    calcVelocity(AccelDir, DeltaTime, GroundSpeed, CurrentPhysicsVolume->GroundFriction, 0, 1, 0);

    FVector DesiredMove = Velocity;
    const FVector& ZoneVelocity = CurrentPhysicsVolume->ZoneVelocity;
    if (ZoneVelocity.SizeSquared() > 0.f && (IsHumanControlled() || ZoneVelocity.SizeSquared() > 10000.f))
        DesiredMove = DesiredMove + ZoneVelocity * 25.f * DeltaTime;

    const FVector GravDir(0.f, 0.f, CurrentPhysicsVolume->Gravity.Z > 0.f ? 1.f : -1.f);
    const FVector Down = GravDir * 37.f;
    FCheckResult Hit(1.f);
    AActor* OldBase = Base;
    bJustTeleported = 0;
    const FVector OldLocation = Location;
    const FVector OldFloor = Floor;
    INT bCheckedFall = 0;
    INT bMustJump = 0;
    FLOAT RemainingTime = DeltaTime;
    FLOAT TimeTick = 0.f;
    FVector Delta(0.f, 0.f, 0.f);
    FVector OldLoc(0.f, 0.f, 0.f);

    while (RemainingTime > 0.00001f)
    {
        if (Iterations >= 8 || !Controller)
            break;
        Iterations++;
        TimeTick = RemainingTime > 0.05f ? Min(0.05f, RemainingTime * 0.5f) : RemainingTime;
        RemainingTime -= TimeTick;
        OldLoc = Location;
        Delta = FVector(DesiredMove.X, DesiredMove.Y, 0.f) * TimeTick;

        // standing still only checks the floor, and only on a mover or with no base
        const UBOOL bZeroDelta = Abs(Delta.X) < 0.0001f && Abs(Delta.Y) < 0.0001f && Abs(Delta.Z) < 0.0001f;
        UBOOL bMove = !bZeroDelta;
        if (!bZeroDelta && Controller->WantsLedgeCheck())
        {
            Delta = CheckForLedges(AccelDir, Delta, GravDir, bCheckedFall, bMustJump);
            if (Controller->MoveTimer == -1.f)
            {
                RemainingTime = 0.f;
                if (Base && !Base->IsA(AMover::StaticClass()))
                    break;
            }
        }
        else if (bZeroDelta)
        {
            RemainingTime = 0.f;
            if (Base && !Base->IsA(AMover::StaticClass()))
                break;
        }

        if (bMove)
        {
            XLevel->MoveActor(this, Delta, Rotation, Hit);
            if (Hit.Time < 1.f)
            {
                const FLOAT DeltaSize = Delta.Size();
                const FVector DesiredDir = Delta * (1.f / DeltaSize);
                stepUp(GravDir, DesiredDir, Delta * (1.f - Hit.Time), Hit);
                // PHYS_Falling
                if (Physics == 2)
                {
                    const FLOAT ActualDist = (Location - OldLoc).Size2D();
                    RemainingTime += TimeTick * (1.f - Min(1.f, ActualDist / DeltaSize));
                    eventFalling();
                    // PHYS_Flying
                    if (Physics == 4)
                    {
                        Velocity = FVector(0.f, 0.f, AirSpeed);
                        Acceleration = FVector(0.f, 0.f, AccelRate);
                    }
                    startNewPhysics(RemainingTime, Iterations);
                    return;
                }
            }
            // PHYS_Swimming
            if (Physics == 3)
            {
                startSwimming(OldLocation, Velocity, TimeTick, RemainingTime, Iterations);
                return;
            }
        }

        // find the floor; the compares with 37 and 0.7 are in double
        XLevel->SingleLineCheck(Hit, this, Location + Down, Location, 0x9f, FVector(CollisionRadius, CollisionRadius, CollisionHeight));
        const FLOAT FloorDist = static_cast<FLOAT>(Hit.Time * 37.0);
        Floor = Hit.Normal;
        LastTouchedMaterialType = Hit.TypeOfMaterial;
        const UBOOL bNearlyZero = Abs(Delta.X) < 0.0001f && Abs(Delta.Y) < 0.0001f && Abs(Delta.Z) < 0.0001f;
        if (0.7 > Hit.Normal.Z && !bNearlyZero && (Delta | Hit.Normal) < 0.f)
        {
            // slide down a slope that is too steep
            const FVector Up(0.f, 0.f, 35.f);
            XLevel->MoveActor(this, (Up - Hit.Normal * (Hit.Normal | Up)) * -1.f, Rotation, Hit);
            if (Hit.Actor != Base && Physics == 1)
                SetBase(Hit.Actor, Hit.Normal, 1);
        }
        else if (Hit.Time < 1.f && (Hit.Actor != Base || FloorDist > 2.4f))
        {
            XLevel->MoveActor(this, Down, Rotation, Hit);
            if (Hit.Actor != Base && Physics == 1)
                SetBase(Hit.Actor, Hit.Normal, 1);
        }
        else if (FloorDist < 1.9f)
        {
            const FVector SavedNormal = Hit.Normal;
            XLevel->MoveActor(this, FVector(0.f, 0.f, 2.15f - FloorDist), Rotation, Hit);
            Hit.Time = 0.f;
            Hit.Normal = SavedNormal;
        }

        // PHYS_Swimming
        if (Physics == 3)
        {
            startSwimming(OldLocation, Velocity, TimeTick, RemainingTime, Iterations);
            return;
        }
        if (!bMustJump)
        {
            if (Hit.Time < 1.f && Hit.Normal.Z >= 0.7)
            {
                // gravity pulls along a slope the ground's friction cannot hold
                if (Hit.Normal.Z < 1.f && Hit.Normal.Z * CurrentPhysicsVolume->GroundFriction < 3.3f)
                {
                    const FLOAT Scale = 1.f / (Max(CurrentPhysicsVolume->GroundFriction, 0.5f) * 2.f);
                    const FVector Slide = CurrentPhysicsVolume->Gravity * DeltaTime * Scale * DeltaTime;
                    const FVector SlideAlong = Slide - Hit.Normal * (Slide | Hit.Normal);
                    Delta = SlideAlong;
                    if ((Slide | SlideAlong) >= 0.f)
                        XLevel->MoveActor(this, SlideAlong, Rotation, Hit);
                    // PHYS_Swimming
                    if (Physics == 3)
                    {
                        startSwimming(OldLocation, Velocity, TimeTick, RemainingTime, Iterations);
                        return;
                    }
                }
                continue;
            }
            if (bCanLedgeFall && !bCheckedFall && Controller)
                Controller->eventMayFall();
        }

        // no floor: go back when the pawn may not fall, else fall for the rest of the time
        if (!bJustTeleported && !bMustJump && (!bCanLedgeFall || (!bCanWalkOffLedges && bIsWalking)))
        {
            Velocity = FVector(0.f, 0.f, 0.f);
            Acceleration = FVector(0.f, 0.f, 0.f);
            XLevel->FarMoveActor(this, OldLocation, 0, 0, 0);
            if (OldBase && (OldBase->bWorldGeometry || OldBase->bStatic || !OldBase->bMovable))
                SetBase(OldBase, OldFloor, 1);
            if (Controller)
                Controller->MoveTimer = -1.f;
            return;
        }
        const FLOAT DeltaSize = Delta.Size();
        const FLOAT ActualDist = (Location - OldLoc).Size2D();
        if (DeltaSize == 0.f)
            RemainingTime = 0.f;
        else
            RemainingTime += TimeTick * (1.f - Min(1.f, ActualDist / DeltaSize));
        Velocity.Z = 0.f;
        eventFalling();
        // PHYS_Walking
        if (Physics == 1)
            setPhysics(2, nullptr, FVector(0.f, 0.f, 1.f));
        startNewPhysics(RemainingTime, Iterations);
        return;
    }

    if (!bJustTeleported && !bNoVelocityUpdate)
        Velocity = (Location - OldLocation) * (1.f / DeltaTime);
    bNoVelocityUpdate = 0;
    Velocity.Z = 0.f;
    if (Location != OldLocation)
        UpdateSphyll();
}

// a wall or walkable slope is climbed by moving up a step height first; a pawn that is not walking slides up other
// slopes. what still blocks is a wall to slide along, and the pawn steps back down at the end.
void APawn::stepUp(const FVector& GravDir, const FVector& DesiredDir, const FVector& Delta, FCheckResult& Hit)
{
    const FVector Down = GravDir * 35.f;
    FVector Move = Delta;
    // the 0.7 compare is in double
    if (0.08f > Abs(Hit.Normal.Z) || Hit.Normal.Z >= 0.7)
    {
        XLevel->MoveActor(this, Down * -1.f, Rotation, Hit);
        XLevel->MoveActor(this, Delta, Rotation, Hit);
    }
    // PHYS_Walking
    else if (Physics != 1)
    {
        XLevel->MoveActor(this, FVector(Delta.X, Delta.Y, Delta.Size() * Hit.Normal.Z + Delta.Z), Rotation, Hit);
    }

    if (Hit.Time < 1.f)
    {
        if (0.08f > Abs(Hit.Normal.Z) && Delta.SizeSquared() * Hit.Time > 144.f)
        {
            // another step
            XLevel->MoveActor(this, Down, Rotation, Hit);
            stepUp(GravDir, DesiredDir, Delta * (1.f - Hit.Time), Hit);
            return;
        }
        processHitWall(Hit.Normal, Hit.Actor, Hit.TypeOfMaterial);
        // PHYS_Falling
        if (Physics == 2)
            return;
        Hit.Normal.Z = 0.f;
        Hit.Normal = Hit.Normal.SafeNormal();
        const FVector OldHitNormal = Hit.Normal;
        Move = (Delta - Hit.Normal * (Delta | Hit.Normal)) * (1.f - Hit.Time);
        if ((Move | Delta) >= 0.f)
        {
            XLevel->MoveActor(this, Move, Rotation, Hit);
            if (Hit.Time < 1.f)
            {
                processHitWall(Hit.Normal, Hit.Actor, Hit.TypeOfMaterial);
                if (Physics == 2)
                    return;
                TwoWallAdjust(DesiredDir, Move, Hit.Normal, OldHitNormal, Hit.Time);
                XLevel->MoveActor(this, Move, Rotation, Hit);
            }
        }
    }
    XLevel->MoveActor(this, Down, Rotation, Hit);
}

// 0x001118cf. a slope is climbed along its surface and a wall by moving up a step height first. what still blocks
// is a wall to slide along, and the actor steps back down at the end.
void AActor::stepUp(const FVector& GravDir, const FVector& DesiredDir, const FVector& Delta, FCheckResult& Hit)
{
    const FVector Down = GravDir * 35.f;
    FVector Move = Delta;
    if (Abs(Hit.Normal.Z) >= 0.08f)
    {
        XLevel->MoveActor(this, FVector(Delta.X, Delta.Y, Delta.Size() * Hit.Normal.Z + Delta.Z), Rotation, Hit);
    }
    else
    {
        XLevel->MoveActor(this, Down * -1.f, Rotation, Hit);
        XLevel->MoveActor(this, Delta, Rotation, Hit);
    }

    if (Hit.Time < 1.f)
    {
        if (Abs(Hit.Normal.Z) < 0.08f && Delta.SizeSquared() * Hit.Time > 144.f)
        {
            // another step
            XLevel->MoveActor(this, Down, Rotation, Hit);
            stepUp(GravDir, DesiredDir, Delta * (1.f - Hit.Time), Hit);
            return;
        }
        processHitWall(Hit.Normal, Hit.Actor, Hit.TypeOfMaterial);
        // PHYS_Falling
        if (Physics == 2)
            return;
        Hit.Normal.Z = 0.f;
        Hit.Normal = Hit.Normal.SafeNormal();
        const FVector OldHitNormal = Hit.Normal;
        Move = (Delta - Hit.Normal * (Delta | Hit.Normal)) * (1.f - Hit.Time);
        if ((Move | Delta) >= 0.f)
        {
            XLevel->MoveActor(this, Move, Rotation, Hit);
            if (Hit.Time < 1.f)
            {
                processHitWall(Hit.Normal, Hit.Actor, Hit.TypeOfMaterial);
                if (Physics == 2)
                    return;
                TwoWallAdjust(DesiredDir, Move, Hit.Normal, OldHitNormal, Hit.Time);
                XLevel->MoveActor(this, Move, Rotation, Hit);
            }
        }
    }
    XLevel->MoveActor(this, Down, Rotation, Hit);
}

// with no acceleration a braking pawn slows by an eighth of gravity times friction; otherwise friction turns the velocity
// towards AccelDir
void APawn::calcVelocity(const FVector& AccelDir, FLOAT DeltaTime, FLOAT MaxSpeed, FLOAT Friction, INT bFluid, INT bBrake,
    INT bBuoyant)
{
    const FVector OldVelocity = Velocity;
    if (bBrake && Acceleration.IsZero())
    {
        const FLOAT Speed = Velocity.Size();
        if (Speed > 0.f)
        {
            FLOAT Scale = (Speed - CurrentPhysicsVolume->Gravity.Size() * DeltaTime * Friction * 0.125f) / Speed;
            if (!(Scale >= 0.f))
                Scale = 0.f;
            Velocity = Velocity * Scale;
        }
    }
    else
    {
        const FLOAT MaxAccel = SpeedFactor(AccelDir) * AccelRate;
        if (Acceleration.SizeSquared() > MaxAccel * MaxAccel)
            Acceleration = AccelDir * MaxAccel;
        const FLOAT Speed = Velocity.Size();
        Velocity = Velocity - (Velocity - AccelDir * Speed) * DeltaTime * Friction;
    }
    Velocity = Velocity * (1.f - bFluid * DeltaTime * Friction) + Acceleration * DeltaTime;

    MaxSpeed = SpeedFactor(Velocity) * MaxSpeed;
    if (bUseAnalogSpeed)
        MaxSpeed = MaxAnalogOverdriveRatio * MaxSpeed;
    if (!(MaximumDesiredSpeed >= MaxSpeed))
        MaxSpeed = MaximumDesiredSpeed;
    if (bBuoyant)
        Velocity = Velocity + CurrentPhysicsVolume->Gravity * DeltaTime * (1.f - Buoyancy / Mass);
    eventModifyVelocity(DeltaTime, OldVelocity);
    if (Velocity.SizeSquared() > MaxSpeed * MaxSpeed)
        Velocity = Velocity * (MaxSpeed / Velocity.Size());
}

FLOAT APawn::SpeedFactor(const FVector& Dir) const
{
    FLOAT Factor = 1.f;
    if (bIsCrouched)
        Factor = CrouchSpeedRatio;
    else if (UseWoundedAnims())
        Factor = bIsWalking ? WalkSpeedRatio * WoundedSpeedRatio : WoundedSpeedRatio;
    else if (bIsWalking)
        Factor = WalkSpeedRatio;
    Factor = GetWeaponSpeedModifier() * Factor;

    FVector LocalDir = WorldToLocal().TransformNormal(Dir).SafeNormal();
    if (0.f > LocalDir.X)
        LocalDir.X = BackSpeedRatio * LocalDir.X;
    LocalDir.Y = SideSpeedRatio * LocalDir.Y;
    return LocalDir.Size() * Factor;
}

FLOAT APawn::GetWeaponSpeedModifier() const
{
    return IsHumanControlled() && Weapon ? Weapon->PlayerSpeedModifier : 1.f;
}

// traces ahead and down for a floor. without one a pawn standing on nothing must jump, the controller may stop it, or it
// is told once that it may fall. the 0.7 compares are in double.
FVector APawn::CheckForLedges(const FVector& AccelDir, const FVector& Delta, const FVector& GravDir, INT& bCheckedFall,
    INT& bMustJump)
{
    FCheckResult Hit(1.f);
    const FVector Extent(CollisionRadius, CollisionRadius, CollisionHeight);
    if (!Base)
    {
        XLevel->SingleLineCheck(Hit, this, Location - FVector(0.f, 0.f, 4.f), Location, 0x2df, Extent);
        if (Hit.Time == 1.f)
        {
            bMustJump = 1;
            return Delta;
        }
    }
    FVector SideCheck = Delta + Location + AccelDir * CollisionRadius;
    XLevel->SingleLineCheck(Hit, this, SideCheck, Location, 0x2df, FVector(0.f, 0.f, 0.f));
    if (Hit.Time != 1.f)
        return Delta;

    const FLOAT DeltaSize = Delta.Size();
    FLOAT TestDown = CollisionRadius + DeltaSize;
    if (TestDown <= 35.f)
        TestDown = 35.f;
    TestDown = TestDown + CollisionHeight + 4.f;
    XLevel->SingleLineCheck(Hit, this, GravDir * TestDown + SideCheck, SideCheck, 0xdf, FVector(0.f, 0.f, 0.f));
    if (!bAvoidLedges)
        SideCheck = Location + Delta;

    UBOOL bRetrace = Hit.Time == 1.f || 0.7 > Hit.Normal.Z;
    if (!bRetrace)
    {
        // a slope deeper than the pawn could reach is checked again with the full extent
        FLOAT Height = (CollisionRadius + DeltaSize) / Hit.Normal.Z * appSqrt(1.f - Hit.Normal.Z * Hit.Normal.Z);
        if (35.f <= Height)
            Height = 35.f;
        bRetrace = Height + CollisionHeight + 4.f < TestDown * Hit.Time;
    }
    if (bRetrace)
    {
        XLevel->SingleLineCheck(Hit, this, SideCheck, Location, 0x2df, Extent);
        if (Hit.Time != 1.f)
            return Delta;
        XLevel->SingleLineCheck(Hit, this, GravDir * TestDown + SideCheck, SideCheck, 0xdf, Extent);
    }

    if (Hit.Time == 1.f || 0.7 > Hit.Normal.Z)
    {
        if (Controller && Controller->StopAtLedge())
            return FVector(0.f, 0.f, 0.f);
        if (!bCheckedFall && Controller && Controller->IsProbing(FName(NAME_MayFall)))
        {
            bCheckedFall = 1;
            Controller->eventMayFall();
            bMustJump = bCanLedgeFall;
        }
    }
    return Delta;
}

UBOOL APlayerController::WantsLedgeCheck()
{
    return Pawn && (Pawn->bIsWalking || Pawn->bIsCrouched);
}

UBOOL AController::StopAtLedge()
{
    if (Pawn->bCanLedgeFall && !Pawn->bStopAtLedges)
        return 0;
    MoveTimer = -1.f;
    return 1;
}

void AController::SetFocus(AActor* NewFocus)
{
    bRotateToDesired = 0;
    Focus = NewFocus;
    if (Pawn)
        Pawn->DesiredRotation = GetFocusRotation();
}

FRotator AController::GetFocusRotation()
{
    if (bRotateToDesired)
        return DesiredRotation;
    if (Focus == Pawn)
        return Pawn->Rotation;
    const FVector FocusLocation = Focus ? Focus->Location : FocalPoint;
    return (FocusLocation - Pawn->Location).Rotation();
}

// 0x000fdc2b
UBOOL AController::WantsLedgeCheck()
{
    if (!Pawn)
        return 0;
    // a pawn that may fall off ledges on a latent MoveToward (503) can drop when its target is down there
    if (Pawn->bCanLedgeFall && MoveTarget && GetStateFrame()->LatentAction == 503)
    {
        if (Pawn->CurrentLink && Pawn->CurrentLink->End == MoveTarget)
        {
            const FVector LinkStart = Pawn->CurrentLink->Start->Location;
            const FVector Offset = Pawn->Location - LinkStart;
            const FLOAT Along = (Pawn->CurrentLinkDir | Offset);
            const FVector Side = Pawn->Location - (LinkStart + Pawn->CurrentLinkDir * Along);
            if (Side.SizeSquared() < Pawn->CollisionRadius * 0.5f) // faithful: the squared distance against half the radius, not squared
                return 0;
        }
        if (MoveTarget->Physics != 2)
        {
            const FVector Jump = Pawn->SuggestFallVelocity(MoveTarget->Location, Pawn->Location, Pawn->GroundSpeed, 0.f, Pawn->JumpZ * 2.f, Pawn->GroundSpeed);
            if (Jump.Z < Pawn->JumpZ)
                return 0;
        }
    }
    return !Pawn->bCanFly;
}

// 0x0011309a
FVector APawn::findWaterLine(const FVector& InWater, const FVector& OutOfWater)
{
    FMemMark Mark(GMem);
    for (FCheckResult* Link = XLevel->MultiLineCheck(GMem, InWater, OutOfWater, FVector(0.f, 0.f, 0.f), Level, 0x8e, this);
         Link; Link = Link->Next)
    {
        AActor* Test = Link->Actor;
        UBOOL bOwned = 0;
        for (AActor* A = this; A; A = A->Owner)
        {
            if (A == Test)
            {
                bOwned = 1;
                break;
            }
        }
        if (bOwned)
            continue;
        // faithful: these two returns leave the mark unpopped
        if (Test->bWorldGeometry)
            return OutOfWater;
        APhysicsVolume* Volume = Cast<APhysicsVolume>(Test);
        if (Volume && Volume->bWaterVolume)
        {
            FVector Dir = InWater - OutOfWater;
            if (Dir.SizeSquared() != 0.f)
                Dir = Dir * appInvSqrt(Dir.SizeSquared());
            return Volume == CurrentPhysicsVolume ? Link->Location + Dir * 0.1f : Link->Location - Dir * 0.1f;
        }
    }
    Mark.Pop();
    return OutOfWater;
}

// 0x00115fe8
FLOAT APawn::Swim(const FVector& Delta, FCheckResult& Hit)
{
    const FVector Start = Location;
    FLOAT AirFraction = 0.f;
    XLevel->MoveActor(this, Delta, Rotation, Hit);
    if (!CurrentPhysicsVolume->bWaterVolume)
    {
        const FVector WaterLine = findWaterLine(Start, Location);
        if (WaterLine != Location)
        {
            AirFraction = (WaterLine - Location).Size() / Delta.Size();
            // a surface ahead of the move counts nothing as out of the water
            if (((Location - Start) | (WaterLine - Location)) > 0.f)
                AirFraction = 0.f;
            XLevel->MoveActor(this, WaterLine - Location, Rotation, Hit);
        }
    }
    return AirFraction;
}

// 0x00118446
void APawn::physSwimming(FLOAT DeltaTime, INT Iterations)
{
    FLOAT NetBuoyancy = 0.f;
    FLOAT NetFluidFriction = 0.f;
    GetNetBuoyancy(NetBuoyancy, NetFluidFriction);
    if (Velocity.Z > 100.f && Buoyancy != 0.f)
        Velocity.Z *= NetBuoyancy / Buoyancy;
    bJustTeleported = 0;
    Iterations++;
    const FVector OldLoc = Location;
    FLOAT OldLocZ = Location.Z;

    const FVector AccelDir = Acceleration.IsZero() ? Acceleration : Acceleration.SafeNormal();
    calcVelocity(AccelDir, DeltaTime, WaterSpeed, CurrentPhysicsVolume->FluidFriction * 0.5f, 1, 0, 1);
    // AI ignores slow zone velocity
    const FVector ZoneVel = IsHumanControlled() || CurrentPhysicsVolume->ZoneVelocity.SizeSquared() > 90000.f
        ? CurrentPhysicsVolume->ZoneVelocity * 25.f * DeltaTime : FVector(0.f, 0.f, 0.f);
    const FVector Adjusted = (Velocity + ZoneVel) * DeltaTime;
    FCheckResult Hit(1.f);
    FLOAT RemainingTime = Swim(Adjusted, Hit) * DeltaTime;
    if (Hit.Time >= 1.f)
    {
        Floor = FVector(0.f, 0.f, 1.f);
    }
    else
    {
        Floor = Hit.Normal;
        const FVector GravDir(0.f, 0.f, CurrentPhysicsVolume->Gravity.Z > 0.f ? 1.f : -1.f);
        const FVector DesiredDir = Adjusted.SafeNormal();
        const FVector VelDir = Velocity.SafeNormal();
        const FLOAT UpDown = VelDir | GravDir;
        if (Abs(Hit.Normal.Z) < 0.2f && UpDown < 0.5f && UpDown > -0.2f)
        {
            const FLOAT StepZ = Location.Z;
            stepUp(GravDir, DesiredDir, Adjusted * (1.f - Hit.Time), Hit);
            OldLocZ = OldLocZ - StepZ + Location.Z;
        }
        else
        {
            processHitWall(Hit.Normal, Hit.Actor, Hit.TypeOfMaterial);
            FVector Delta = (Adjusted - Hit.Normal * (Adjusted | Hit.Normal)) * (1.f - Hit.Time);
            const FVector OldHitNormal = Hit.Normal;
            if ((Delta | Adjusted) >= 0.f)
            {
                // faithful: the scale reads the Hit.Time this second move wrote
                RemainingTime = (1.f - Hit.Time) * Swim(Delta, Hit) * RemainingTime;
                if (Hit.Time < 1.f)
                {
                    processHitWall(Hit.Normal, Hit.Actor, Hit.TypeOfMaterial);
                    TwoWallAdjust(DesiredDir, Delta, Hit.Normal, OldHitNormal, Hit.Time);
                    RemainingTime = (1.f - Hit.Time) * Swim(Delta, Hit) * RemainingTime;
                }
            }
        }
    }

    if (!bJustTeleported && RemainingTime < DeltaTime)
    {
        // out of the water the vertical speed keeps its value from before this move
        const UBOOL bLeftWater = !CurrentPhysicsVolume->bWaterVolume;
        const FLOAT KeepVelZ = Velocity.Z;
        if (!bNoVelocityUpdate)
            Velocity = FVector(Location.X - OldLoc.X, Location.Y - OldLoc.Y, Location.Z - OldLocZ) * (1.f / (DeltaTime - RemainingTime));
        bNoVelocityUpdate = 0;
        if (bLeftWater)
            Velocity.Z = KeepVelZ;
    }

    if (!CurrentPhysicsVolume->bWaterVolume)
    {
        if (Physics == 3)
            setPhysics(2, nullptr, FVector(0.f, 0.f, 1.f));
        // a slow rise out of the water becomes a hop up onto the bank, worked out in double
        if (Velocity.Z < 160.f && Velocity.Z > 0.f)
            Velocity.Z = static_cast<FLOAT>(Velocity.Size2D() * 0.4 + 40.0);
    }
    if (Physics != 3)
        startNewPhysics(RemainingTime, Iterations);
}

// 0x00108692
void AActor::SnapToNavPt(ANavigationPoint* NavPt)
{
    const FVector Dest(NavPt->Location.X, NavPt->Location.Y, CollisionHeight - NavPt->CollisionHeight + NavPt->Location.Z);
    XLevel->FarMoveActor(this, Dest, 0, 1, 1);
    SetRotation(NavPt->Rotation);
    Velocity = FVector(0.f, 0.f, 0.f);
    Acceleration = FVector(0.f, 0.f, 0.f);
}

// 0x000ed7ea
void APawn::SnapToNavPt(ANavigationPoint* NavPt)
{
    AActor::SnapToNavPt(NavPt);
    eventChangeAnimation();
    for (INT Channel = 1; Channel <= 2; Channel++)
    {
        FPlayAnim Anim;
        Anim.Channel = Channel;
        PlayAnim(Anim);
    }
    SetAnchor(NavPt);
}

// 0x00115895
void APawn::physFlying(FLOAT DeltaTime, INT Iterations)
{
    if (bCollideWorld && Region.ZoneNumber == 0 && !bIgnoreOutOfWorld)
    {
        if (!Controller || !Controller->bIsPlayer)
        {
            GLog->Logf(TEXT("%s flew out of the world!"), GetName());
            XLevel->DestroyActor(this, 0);
        }
        return;
    }

    const FVector AccelDir = Acceleration.IsZero() ? Acceleration : Acceleration.SafeNormal();
    // as a fluid, so the volume's friction damps the flight (both builds pass bFluid 1)
    calcVelocity(AccelDir, DeltaTime, AirSpeed, CurrentPhysicsVolume->FluidFriction * 0.5f, 1, 0, 0);
    bJustTeleported = 0;
    const FVector OldLoc = Location;
    FLOAT OldLocZ = Location.Z;
    // AI ignores slow zone velocity
    const FVector ZoneVel = IsHumanControlled() || CurrentPhysicsVolume->ZoneVelocity.SizeSquared() > 90000.f
        ? CurrentPhysicsVolume->ZoneVelocity : FVector(0.f, 0.f, 0.f);
    const FVector Adjusted = (Velocity + ZoneVel) * DeltaTime;
    FCheckResult Hit(1.f);
    XLevel->MoveActor(this, Adjusted, Rotation, Hit);
    if (Hit.Time >= 1.f)
    {
        Floor = FVector(0.f, 0.f, 1.f);
    }
    else
    {
        Floor = Hit.Normal;
        const FVector GravDir(0.f, 0.f, CurrentPhysicsVolume->Gravity.Z > 0.f ? 1.f : -1.f);
        const FVector DesiredDir = Adjusted.SafeNormal();
        const FVector VelDir = Velocity.SafeNormal();
        const FLOAT UpDown = VelDir | GravDir;
        if (Abs(Hit.Normal.Z) < 0.2f && UpDown < 0.5f && UpDown > -0.2f)
        {
            const FLOAT StepZ = Location.Z;
            stepUp(GravDir, DesiredDir, Adjusted * (1.f - Hit.Time), Hit);
            OldLocZ = OldLocZ - StepZ + Location.Z;
        }
        else
        {
            processHitWall(Hit.Normal, Hit.Actor, Hit.TypeOfMaterial);
            FVector Delta = (Adjusted - Hit.Normal * (Adjusted | Hit.Normal)) * (1.f - Hit.Time);
            const FVector OldHitNormal = Hit.Normal;
            if ((Delta | Adjusted) >= 0.f)
            {
                XLevel->MoveActor(this, Delta, Rotation, Hit);
                if (Hit.Time < 1.f)
                {
                    processHitWall(Hit.Normal, Hit.Actor, Hit.TypeOfMaterial);
                    TwoWallAdjust(DesiredDir, Delta, Hit.Normal, OldHitNormal, Hit.Time);
                    XLevel->MoveActor(this, Delta, Rotation, Hit);
                }
            }
        }
    }
    if (!bJustTeleported && !bNoVelocityUpdate)
        Velocity = FVector(Location.X - OldLoc.X, Location.Y - OldLoc.Y, Location.Z - OldLocZ) * (1.f / DeltaTime);
    bNoVelocityUpdate = 0;
    // measured from the stepped-up height, as the velocity is
    if (Location.X != OldLoc.X || Location.Y != OldLoc.Y || Location.Z != OldLocZ)
        UpdateSphyll();
}

// 0x0011659b
UBOOL APawn::findNewFloor(const FVector& OldLocation, FLOAT DeltaTime, FLOAT RemainingTime, INT Iterations)
{
    const FVector Extent(CollisionRadius, CollisionRadius, CollisionHeight);
    static const FVector Offsets[6] = {
        FVector(0.f, 0.f, -35.f), FVector(0.f, -35.f, 0.f), FVector(0.f, 35.f, 0.f),
        FVector(-35.f, 0.f, 0.f), FVector(35.f, 0.f, 0.f), FVector(0.f, 0.f, 35.f),
    };
    FCheckResult Hit(1.f);
    for (INT i = 0; i < 6; i++)
    {
        XLevel->SingleLineCheck(Hit, nullptr, Location + Offsets[i], Location, 0x86, Extent);
        if (Hit.Time < 1.f)
        {
            SetBase(Hit.Actor, Hit.Normal, 1);
            return 1;
        }
    }
    eventFalling();
    // PHYS_Spider
    if (Physics == 9)
        setPhysics(2, nullptr, FVector(0.f, 0.f, 1.f));
    if (Physics == 2)
    {
        const FLOAT OldVelZ = Velocity.Z;
        if (!bJustTeleported && RemainingTime < DeltaTime)
            Velocity = (Location - OldLocation) / (DeltaTime - RemainingTime);
        Velocity.Z = OldVelZ;
        if (RemainingTime > 0.005f)
            physFalling(RemainingTime, Iterations);
    }
    return 0;
}

// 0x001121c7
void APawn::SpiderstepUp(const FVector& DesiredDir, const FVector& Delta, FCheckResult& Hit)
{
    FVector Down = Floor * -1.f * 35.f;
    FVector Move = Delta;
    if ((Hit.Normal | Floor) >= 0.1)
    {
        // close enough to the floor: take it as the new floor and climb along it
        Floor = Hit.Normal;
        Down = Floor * -1.f * 35.f;
        const FVector Step(Delta.X, Delta.Y, Hit.Normal.Z * Delta.Size() + Delta.Z);
        XLevel->MoveActor(this, Step, Rotation, Hit);
    }
    else
    {
        XLevel->MoveActor(this, Down * -1.f, Rotation, Hit);
        XLevel->MoveActor(this, Move, Rotation, Hit);
    }
    if (Hit.Time < 1.f)
    {
        if ((Hit.Normal | Floor) < 0.1 && Move.SizeSquared() * Hit.Time > 144.f)
        {
            XLevel->MoveActor(this, Down, Rotation, Hit);
            SpiderstepUp(DesiredDir, Move * (1.f - Hit.Time), Hit);
            return;
        }
        // climb onto the wall: turn the move from the old floor's plane into the wall's
        const FVector OldFloor = Floor;
        Floor = Hit.Normal;
        Down = Floor * -1.f * 35.f;
        Hit.Normal.Z = 0.f;
        if (!Hit.Normal.IsZero())
            Hit.Normal = Hit.Normal * appInvSqrt(Hit.Normal.SizeSquared());
        const FVector OldHitNormal = Hit.Normal;
        FVector Axis = Floor ^ OldFloor;
        if (!Axis.IsZero())
            Axis = Axis * appInvSqrt(Axis.SizeSquared());
        FVector Side = Axis ^ OldFloor;
        if (!Side.IsZero())
            Side = Side * appInvSqrt(Side.SizeSquared());
        const FVector Turned = (Axis ^ Floor) * (Side | Move) + Axis * (Axis | Move) + Floor * (OldFloor | Move);
        const UBOOL bForward = (Move | Turned) >= 0.f;
        Move = Turned;
        if (bForward)
        {
            XLevel->MoveActor(this, Move, Rotation, Hit);
            if (Hit.Time < 1.f)
            {
                processHitWall(Hit.Normal, Hit.Actor, Hit.TypeOfMaterial);
                if (Physics == 2)
                    return;
                TwoWallAdjust(DesiredDir, Move, Hit.Normal, OldHitNormal, Hit.Time);
                XLevel->MoveActor(this, Move, Rotation, Hit);
            }
        }
    }
    XLevel->MoveActor(this, Down, Rotation, Hit);
}

// 0x0011943e
void APawn::physSpider(FLOAT DeltaTime, INT Iterations)
{
    if (!Controller)
        return;
    if (Abs(Floor.X) < 0.0001f && Abs(Floor.Y) < 0.0001f && Abs(Floor.Z) < 0.0001f &&
        !findNewFloor(Location, DeltaTime, DeltaTime, Iterations))
        return;

    if (Acceleration.IsZero())
    {
        const FVector OldVel = Velocity;
        Velocity = Velocity - Velocity * 2.f * DeltaTime * CurrentPhysicsVolume->GroundFriction;
        // friction never reverses the move
        if ((Velocity | OldVel) < 0.f)
            Velocity = Acceleration;
    }
    else
    {
        const FVector AccelDir = Acceleration * appInvSqrt(Acceleration.SizeSquared());
        const FLOAT VelSize = Velocity.Size();
        if (Acceleration.SizeSquared() > AccelRate * AccelRate)
            Acceleration = AccelDir * AccelRate;
        Velocity = Velocity - (Velocity - AccelDir * VelSize) * DeltaTime * CurrentPhysicsVolume->GroundFriction;
    }
    Velocity = Velocity + Acceleration * DeltaTime;
    // stay in the floor's plane
    Velocity = Velocity - Floor * (Velocity | Floor);
    Iterations++;
    if (Velocity.SizeSquared() > GroundSpeed * GroundSpeed)
        Velocity = Velocity.SafeNormal() * GroundSpeed;
    bJustTeleported = 0;

    const FVector DesiredMove = Velocity;
    const FVector OldLocation = Location;
    FCheckResult Hit(1.f);
    FLOAT RemainingTime = DeltaTime;
    while (RemainingTime > 0.f && Iterations < 8)
    {
        Iterations++;
        // AI takes big steps only while each one stays within the collision radius (at most 35)
        FLOAT TimeTick = RemainingTime;
        if (RemainingTime > 0.05f &&
            (IsHumanControlled() || DesiredMove.SizeSquared() * RemainingTime * RemainingTime > Min(CollisionRadius * CollisionRadius, 1225.f)))
            TimeTick = Min(0.05f, RemainingTime * 0.5f);
        RemainingTime -= TimeTick;
        const FVector Delta = DesiredMove * TimeTick;
        if (Abs(Delta.X) < 0.0001f && Abs(Delta.Y) < 0.0001f && Abs(Delta.Z) < 0.0001f)
        {
            // not moving: done if still standing on the base
            const FVector Feet = Location - Floor * CollisionHeight;
            RemainingTime = 0.f;
            XLevel->SingleLineCheck(Hit, this, Feet - Floor * 20.f, Feet, 0x86, FVector(0.f, 0.f, 0.f));
            if (Hit.Actor == Base && Hit.Time * 20.f <= 4.6f && Hit.Time * 20.f >= 4.1f)
                break;
        }
        else
        {
            XLevel->MoveActor(this, Delta, Rotation, Hit);
            if (Hit.Time < 1.f)
            {
                FVector DesiredDir = Delta;
                if (DesiredDir.SizeSquared() != 0.f)
                    DesiredDir = DesiredDir * appInvSqrt(DesiredDir.SizeSquared());
                SpiderstepUp(DesiredDir, Delta * (1.f - Hit.Time), Hit);
            }
            if (Physics == 3)
            {
                startSwimming(OldLocation, Velocity, TimeTick, RemainingTime, Iterations);
                return;
            }
        }

        // keep hold of the floor
        XLevel->SingleLineCheck(Hit, this, Location - Floor * 37.f, Location, 0xdf, FVector(CollisionRadius, CollisionRadius, CollisionHeight));
        if (Hit.Time == 1.f)
        {
            XLevel->MoveActor(this, Floor * -8.f, Rotation, Hit);
            if (!findNewFloor(Location, DeltaTime, DeltaTime, Iterations))
                return;
        }
        else
        {
            Floor = Hit.Normal;
            XLevel->MoveActor(this, Floor * -1.f * 37.f, Rotation, Hit);
            if (Hit.Actor != Base)
                SetBase(Hit.Actor, Hit.Normal, 1);
        }
    }
    if (!bJustTeleported)
        Velocity = (Location - OldLocation) / DeltaTime;
}

APlayerController* AActor::GetTopPlayerController()
{
    AActor* Top = this;
    while (Top->Owner)
        Top = Top->Owner;
    return Top->IsAPlayerController() ? Cast<APlayerController>(Top) : nullptr;
}

void AActor::UpdateTimers(FLOAT DeltaSeconds)
{
    FPortZone PortZone(PZ_Timers);
    if (TimerRate <= 0.f)
        return;
    TimerCounter += DeltaSeconds;
    if (TimerCounter < TimerRate)
        return;
    // a timer that doesn't loop stops after firing; several elapsed periods still fire once
    const INT Elapsed = static_cast<INT>(TimerCounter / TimerRate);
    TimerCounter -= static_cast<FLOAT>(Elapsed) * TimerRate;
    if (Elapsed && !bTimerLoop)
        TimerRate = 0.f;
    eventTimer();
}

UBOOL APlayerController::LocalPlayerController()
{
    return Player && Player->IsA(UViewport::StaticClass());
}

void APlayerController::PostScriptDestroyed()
{
    delete PlayerInput;
    PlayerInput = nullptr;
    delete CheatManager;
    CheatManager = nullptr;
}

void AActor::execSleep(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(Seconds);
    P_FINISH;
    GetStateFrame()->LatentAction = EPOLL_Sleep;
    LatentFloat = Seconds;
}

void AActor::execPollSleep(FFrame& Stack, RESULT_DECL)
{
    // ends when less than half a tick is left
    const FLOAT DeltaSeconds = *static_cast<FLOAT*>(Result);
    LatentFloat -= DeltaSeconds;
    if (LatentFloat < DeltaSeconds * 0.5f)
        GetStateFrame()->LatentAction = 0;
}
IMPLEMENT_FUNCTION(AActor, EPOLL_Sleep, execPollSleep)

// 0x000df6c3. physics clears bInterpolating at the end of the path.
void AActor::execFinishInterpolation(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    GetStateFrame()->LatentAction = EPOLL_FinishInterpolation;
}

// 0x000df75d
void AActor::execPollFinishInterpolation(FFrame& Stack, RESULT_DECL)
{
    if (!bInterpolating)
        GetStateFrame()->LatentAction = 0;
}
IMPLEMENT_FUNCTION(AActor, EPOLL_FinishInterpolation, execPollFinishInterpolation)

// 0x000e04ef. never active without the audio subsystem.
void AActor::execIsSoundActive(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(USound, Sound);
    P_FINISH;
    UBOOL bActive = 0;
    if (Sound && GAudioSubsystem)
        bActive = GAudioSubsystem->IsSoundActive(this, Sound);
    *static_cast<UBOOL*>(Result) = bActive;
}

void AActor::execSetTimer(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(NewTimerRate);
    P_GET_UBOOL(bLoop);
    P_FINISH;
    TimerCounter = 0.f;
    bTimerLoop = bLoop;
    TimerRate = NewTimerRate;
}

void AActor::ProcessEvent(UFunction* Function, void* Parms, void* Result)
{
    if (Level->bBegunPlay && !GIsGarbageCollecting)
        UObject::ProcessEvent(Function, Parms, Result);
}

void AActor::SetCollision(UBOOL NewCollideActors, UBOOL NewBlockActors, UBOOL NewBlockPlayers)
{
    const UBOOL OldCollideActors = bCollideActors;
    if (OldCollideActors && XLevel->Hash)
        XLevel->Hash->RemoveActor(this);
    if (bCollideActors && !NewCollideActors)
    {
        for (INT i = 0; i < Touching.Num();)
        {
            if (Touching[i])
                Touching[i]->EndTouch(this, 0);
            else
                i++;
        }
    }
    bCollideActors = NewCollideActors;
    bBlockActors = NewBlockActors;
    bBlockPlayers = NewBlockPlayers;
    if (bCollideActors && XLevel->Hash)
        XLevel->Hash->AddActor(this);

    // touch what it overlaps now
    if (NewCollideActors && !OldCollideActors)
    {
        FMemMark Mark(GMem);
        FCheckResult* FirstHit = XLevel->Hash
            ? XLevel->Hash->ActorEncroachmentCheck(GMem, this, Location, Rotation, 0x9f, 0)
            : nullptr;
        for (FCheckResult* Test = FirstHit; Test; Test = Test->Next)
        {
            AActor* Other = Test->Actor;
            if (Other != this && !Other->IsJoinedTo(this) && Other != Level && !IsBlockedBy(Other))
                BeginTouch(Other);
        }
        Mark.Pop();
    }
    bNetDirty = 1;

    if (bBlockKarma)
    {
        // physics 14 is ragdoll, 13 is karma
        if (bCollideActors && !OldCollideActors && (Physics == 14 || Physics == 13))
            KSetActorListed(this, 1);
        else if (!bCollideActors && OldCollideActors)
        {
            KSetActorListed(this, 0);
            KCloseActorPairs(this);
        }
    }
}

void AActor::execSetCollision(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL_OPTX(NewCollideActors, bCollideActors);
    P_GET_UBOOL_OPTX(NewBlockActors, bBlockActors);
    P_GET_UBOOL_OPTX(NewBlockPlayers, bBlockPlayers);
    P_FINISH;
    SetCollision(NewCollideActors, NewBlockActors, NewBlockPlayers);
}

void AActor::execMove(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, Delta);
    P_FINISH;
    *static_cast<DWORD*>(Result) = Move(Delta);
}

namespace
{
    // 0x000df819. name invented. both meshes are skeletal with the same bone hierarchy.
    UBOOL SameSkeleton(UMesh* OldMesh, UMesh* NewMesh)
    {
        if (!NewMesh || !OldMesh)
            return 0;
        USkeletalMesh* Old = Cast<USkeletalMesh>(OldMesh);
        USkeletalMesh* New = Cast<USkeletalMesh>(NewMesh);
        if (!Old || !New || New->RefSkeleton.Num() != Old->RefSkeleton.Num())
            return 0;
        for (INT i = 0; i < Old->RefSkeleton.Num(); i++)
            if (Old->RefSkeleton[i].ParentIndex != New->RefSkeleton[i].ParentIndex)
                return 0;
        return 1;
    }
}

// a ragdoll only takes a skeletal mesh with the same bones. bKeepAnim hands the new mesh to the old instance.
void AActor::execLinkMesh(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UMesh, NewMesh);
    P_GET_UBOOL_OPTX(bKeepAnim, 0);
    P_FINISH;
    if (Mesh == NewMesh)
        return;
    if (NewMesh && NewMesh->IsA(USkeletalMesh::StaticClass()) && Mesh)
    {
        // the xbox reads the flag from any instance; the port only from skeletal ones
        USkeletalMeshInstance* Inst = Cast<USkeletalMeshInstance>(Mesh->MeshGetInstance(this));
        // PHYS_KarmaRagDoll
        if (Physics == 14 && Inst && Inst->Unknown178 && !SameSkeleton(Mesh, NewMesh))
            return;
        if (bKeepAnim)
            Mesh->MeshGetInstance(this)->SetMesh(NewMesh);
    }
    bNetDirty = 1;
    Mesh = NewMesh;
}

void AActor::execSetRotation(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FRotator, NewRotation);
    P_FINISH;
    *static_cast<DWORD*>(Result) = SetRotation(NewRotation);
}

// pushes the controller onto the level's list
void AController::execAddController(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    nextController = Level->ControllerList;
    Level->ControllerList = this;
}

void AController::execRemoveController(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (Level->ControllerList == this)
    {
        Level->ControllerList = nextController;
        return;
    }
    for (AController* C = Level->ControllerList; C; C = C->nextController)
    {
        if (C->nextController == this)
        {
            C->nextController = nextController;
            return;
        }
    }
}

// leaves the result unset without a pawn
void AController::execPickWallAdjust(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, HitNormal);
    P_FINISH;
    if (Pawn)
        *static_cast<DWORD*>(Result) = Pawn->PickWallAdjust(HitNormal);
}

// 0x0010266e
// a mover that belongs to the move target is left to the script, otherwise the pawn looks for a way around the wall
void AAIController::AdjustFromWall(const FVector& HitNormal, AActor* HitActor)
{
    if (!bAdjustFromWalls || !MoveTarget)
        return;
    if (Pawn && HitActor->IsAMover())
    {
        AMover* Mover = Cast<AMover>(HitActor);
        if (Mover && MoveTarget->HasAssociatedLevelGeometry(Mover))
        {
            ANavigationPoint* Nav = Cast<ANavigationPoint>(MoveTarget);
            if (Nav && Nav->bSpecialMove && Nav->eventSuggestMovePreparation(Pawn))
                return;
            eventNotifyHitMover(HitNormal, Mover);
            return;
        }
    }
    if (bAdjusting || !Pawn->PickWallAdjust(HitNormal))
        MoveTimer = -1.f;
}

AActor* ADoor::AssociatedLevelGeometry()
{
    return MyDoor;
}

UBOOL ADoor::HasAssociatedLevelGeometry(AActor* Other)
{
    if (!Other)
        return 0;
    for (AMover* M = MyDoor; M; M = M->Follower)
        if (M == Other)
            return 1;
    return 0;
}

// 0x001022ae
void AAIController::execAddReflexAnimGoal(FFrame& Stack, RESULT_DECL)
{
    P_GET_NAME(AnimName);
    P_GET_NAME_OPTX(BoneName, NAME_None);
    P_GET_UBOOL_OPTX(Loop, 0);
    P_GET_FLOAT_OPTX(MaxTime, 1e10f);
    P_GET_INT_OPTX(Channel, 3);
    P_FINISH;
    AddReflexAnimGoal(AnimName, BoneName, Loop, MaxTime, Channel);
}

// 0x000ffe98
void AAIController::execAddReflexSleepGoal(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(MaxTime);
    P_FINISH;
    AddReflexSleepGoal(MaxTime);
}

void AActor::execSetOwner(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, NewOwner);
    P_FINISH;
    SetOwner(NewOwner);
}

// 0x000f8319
void ASquadMarker::DebugOutputSelf(FOutputDevice& Ar)
{
    Ar.Logf(TEXT("Marker details:\n"));
    AActor::DebugOutputSelf(Ar);
    Ar.Logf(TEXT("Valid: %d, Active: %d, Setup: %d, Complete: %d\n"), bValidSetup, bMarkerActive, bSetupPhase, bComplete);
    Ar.Logf(TEXT("Stage: %d, Goals: %d"), MarkerStage, MarkerGoals);
}

UBOOL ASquadMarker::IsSetUpProperly()
{
    if (!Anchor)
        return 0;
    for (INT i = 0; i < Anchor->NavPts.Num(); i++)
    {
        if (!Anchor->NavPts[i])
            Anchor->NavPts.Remove(i--);
    }
    return Anchor->NavPtLocs.Num() <= Anchor->NavPts.Num();
}

void ASquadMarker::execIsSetUpProperly(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<DWORD*>(Result) = IsSetUpProperly();
}

void APawn::execUseWoundedAnims(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<DWORD*>(Result) = UseWoundedAnims();
}

BYTE APawn::CalcHealthLevel(FLOAT HealthRatio)
{
    if (!(HealthRatio > 0.f))
        return 0;
    if (HealthRatio < 0.5)
        return 1;
    if (HealthRatio < 0.91)
        return 2;
    return 3;
}

// 0x000ebd80
void APawn::execCalcHealthLevel(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(HealthRatio);
    P_FINISH;
    *static_cast<BYTE*>(Result) = CalcHealthLevel(HealthRatio);
}

// 0x000eda0d
void APawn::execGetSoundFromCue(FFrame& Stack, RESULT_DECL)
{
    P_GET_BYTE(Cue);
    P_GET_FLOAT_OPTX(MinInterval, -1.f);
    P_FINISH;
    *static_cast<USound**>(Result) = GetSoundFromCue(Cue, MinInterval, 1);
}

// 0x000eba6f
void APawn::StopTalking()
{
    // the audio subsystem stops the pawn's speech
    if (GAudioSubsystem)
        GAudioSubsystem->StopVoices(this);
}

// 0x0002c1e9
void APawn::execStopTalking(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    StopTalking();
}

// 0x000ebcb0
void APawn::execIsLocallyControlled(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<DWORD*>(Result) = IsLocallyControlled();
}

// 0x000e8781. scales the damage by the variance's multiplier for the damage type (the actor's MyDamageVariance
// unless one is passed); an excluded type does no damage.
void AActor::execCalculateDamageFrom(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UClass, DamType);
    P_GET_FLOAT(DamGiven);
    P_GET_OBJECT(UClass, DamVariance);
    P_FINISH;
    FLOAT Scale = 1.f;
    if ((MyDamageVariance || DamVariance) && DamType)
    {
        UClass* VarianceClass = DamVariance ? DamVariance : MyDamageVariance;
        if (UDamageVariance* Variance = Cast<UDamageVariance>(VarianceClass->GetDefaultObject()))
        {
            UObject* DamDefault = DamType->GetDefaultObject();
            UBOOL bFound = 0;
            for (INT i = 0; i < Variance->IncludeTypes.Num() && !bFound; i++)
            {
                UClass* Type = Variance->IncludeTypes[i].DamageTypeClass;
                if (DamDefault->IsA(Type) || !Type)
                {
                    Scale = Variance->IncludeTypes[i].Multiplier;
                    bFound = 1;
                }
            }
            for (INT i = 0; i < Variance->ExcludeTypes.Num() && !bFound; i++)
            {
                UClass* Type = Variance->ExcludeTypes[i];
                if (DamDefault->IsA(Type) || !Type)
                {
                    Scale = 0.f;
                    bFound = 1;
                }
            }
        }
    }
    *static_cast<FLOAT*>(Result) = Scale * DamGiven;
}

FLOAT ASceneManager::GetTotalSceneTime()
{
    FLOAT Total = 0.f;
    for (INT i = 0; i < Actions.Num(); i++)
        Total += Actions[i]->Duration;
    return Total;
}

// 0x000fb1b6
void ASceneManager::execGetTotalSceneTime(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<FLOAT*>(Result) = GetTotalSceneTime();
}

// takes the actor out of the collision hash while the flag changes
void AActor::execOnlyAffectPawns(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(B);
    P_FINISH;
    if (bCollideActors && B != bOnlyAffectPawns)
    {
        SetCollision(0, bBlockActors, bBlockPlayers);
        bOnlyAffectPawns = B;
        SetCollision(1, bBlockActors, bBlockPlayers);
    }
}

void AActor::execDestroy(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<DWORD*>(Result) = XLevel->DestroyActor(this);
}

void AActor::execLinkAnimToMesh(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UMeshAnimation, Anim);
    P_GET_OBJECT(UMesh, TargetMesh);
    P_FINISH;
    if (Anim && TargetMesh && TargetMesh->IsA(USkeletalMesh::StaticClass()))
        static_cast<USkeletalMesh*>(TargetMesh)->AddSkelAnim(Anim, 0);
}

// 0x000e576f
void AActor::execHasAnim(FFrame& Stack, RESULT_DECL)
{
    P_GET_NAME(Sequence);
    P_FINISH;
    if (Mesh)
        *static_cast<DWORD*>(Result) = Mesh->GetAnimNamed(Sequence, 1) != nullptr;
    else
        Stack.Logf(TEXT("HasAnim: No mesh"));
}

void AActor::execConsoleCommand(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Command);
    P_FINISH;
    FStringOutputDevice StrOut;
    XLevel->Engine->Exec(*Command, StrOut);
    *static_cast<FString*>(Result) = *StrOut;
}

void APlayerController::execConsoleCommand(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Command);
    P_FINISH;
    *static_cast<FString*>(Result) = TEXT("");
    FStringOutputDevice StrOut;
    if (Player)
        Player->Exec(*Command, StrOut);
    else
        XLevel->Engine->Exec(*Command, StrOut);
    *static_cast<FString*>(Result) = *StrOut;
}

// 0x00105694
FLOAT AActivateItem::DurationMultiplier()
{
    switch (Difficulty)
    {
    case 1: return 2.f;
    case 2: return 3.f;
    case 3: return 6.f;
    default: return 1.f;
    }
}

// 0x0002b9c8
void AActivateItem::execDurationMultiplier(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<FLOAT*>(Result) = DurationMultiplier();
}

// 0x000e0dbf
UBOOL AActor::SetLocation(const FVector& NewLocation, UBOOL bNoCheck)
{
    return XLevel->FarMoveActor(this, NewLocation, 0, bNoCheck, 0);
}

// 0x000e0ddf
void AActor::execSetLocation(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, NewLocation);
    P_GET_UBOOL_OPTX(bNoCheck, 0);
    P_FINISH;
    *static_cast<DWORD*>(Result) = SetLocation(NewLocation, bNoCheck);
}

// 0x000e57ee. leaves the result alone when the mesh is not skeletal.
void AActor::execGetBoneLocation(FFrame& Stack, RESULT_DECL)
{
    P_GET_NAME(BoneName);
    P_GET_INT_OPTX(Space, 0);
    P_FINISH;
    if (Mesh && Mesh->IsA(USkeletalMesh::StaticClass()))
    {
        Mesh->MeshGetInstance(this);
        *static_cast<FVector*>(Result) = static_cast<USkeletalMeshInstance*>(MeshInstance)->GetBonePosition(BoneName, Space);
    }
}

// 0x000e58a1. leaves the result alone when the mesh is not skeletal.
void AActor::execGetBoneRotation(FFrame& Stack, RESULT_DECL)
{
    P_GET_NAME(BoneName);
    P_GET_INT_OPTX(Space, 0);
    P_FINISH;
    if (Mesh && Mesh->IsA(USkeletalMesh::StaticClass()))
    {
        Mesh->MeshGetInstance(this);
        *static_cast<FRotator*>(Result) = static_cast<USkeletalMeshInstance*>(MeshInstance)->GetBoneCoords(BoneName, Space).Rotator();
    }
}

namespace
{
    // the shared body of SetBoneLocation and SetBoneRotation: SPACE_Clear drops the bone's director (name invented)
    void SetBonePlaceFromScript(AActor* Actor, FName BoneName, const FBonePlace& Place, INT Space)
    {
        USkeletalMeshInstance* Inst = Cast<USkeletalMeshInstance>(Actor->MeshInstance);
        if (!Inst)
            return;
        if (Space == 2)
        {
            for (INT i = 0; i < Inst->Directors.Num(); i++)
            {
                const FDirectorBone& Bone = Inst->Directors[i].Bone;
                if ((Bone.IsName() && Bone.Name() == BoneName) || Bone.Index() == Inst->MatchRefBone(BoneName))
                {
                    Inst->Directors.Remove(i);
                    return;
                }
            }
            return;
        }
        Inst->SetBonePlace(FBoneDirector(FDirectorBone::ByName(BoneName), Place, Space == 1, FDirectorBone::ByIndex(0), -1.f, -1.f));
    }
}

// 0x000e8bf8
void AActor::execSetBoneLocation(FFrame& Stack, RESULT_DECL)
{
    P_GET_NAME(BoneName);
    P_GET_STRUCT(FVector, BoneTrans);
    P_GET_INT_OPTX(Space, 0);
    P_FINISH;
    SetBonePlaceFromScript(this, BoneName, FBonePlace(BoneTrans), Space);
}

// 0x000e8d8d
void AActor::execSetBoneRotation(FFrame& Stack, RESULT_DECL)
{
    P_GET_NAME(BoneName);
    P_GET_STRUCT(FRotator, BoneTurn);
    P_GET_INT_OPTX(Space, 0);
    P_FINISH;
    SetBonePlaceFromScript(this, BoneName, FBonePlace(BoneTurn), Space);
}

// 0x000e8f22. the bone always shrinks to nothing (see FBonePlace), and its ragdoll parts and those below it go.
void AActor::execSetBoneScale(FFrame& Stack, RESULT_DECL)
{
    P_GET_NAME(BoneName);
    P_GET_FLOAT(BoneScale);
    P_FINISH;
    USkeletalMeshInstance* Inst = Cast<USkeletalMeshInstance>(MeshInstance);
    if (!Inst || BoneName == NAME_None)
        return;
    Inst->SetBonePlace(FBoneDirector(FDirectorBone::ByName(BoneName), FBonePlace(BoneScale), 0, FDirectorBone::ByIndex(0), -1.f, -1.f));
    KDestroyJointChain(Inst->MatchRefBone(BoneName));
}

// 0x0010c1bd
void AActor::SetDrawType(BYTE NewDrawType)
{
    if (bCollideActors && XLevel->Hash)
        XLevel->Hash->RemoveActor(this);
    DrawType = NewDrawType;
    if (bCollideActors && XLevel->Hash)
        XLevel->Hash->AddActor(this);
    bNetDirty = 1;
    ClearRenderData();
}

// 0x000dfd3b
void AActor::execSetDrawType(FFrame& Stack, RESULT_DECL)
{
    P_GET_BYTE(NewDrawType);
    P_FINISH;
    SetDrawType(NewDrawType);
}

// 0x000dfbf6
void AActor::execSetBase(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, NewBase);
    FVector NewFloor(0.f, 0.f, 1.f);
    Stack.Step(Stack.Object, &NewFloor);
    P_FINISH;
    SetBase(NewBase, NewFloor, 1);
}

// 0x0011089a
void AActor::execSetPhysics(FFrame& Stack, RESULT_DECL)
{
    P_GET_BYTE(NewPhysics);
    P_FINISH;
    setPhysics(NewPhysics, nullptr, FVector(0.f, 0.f, 1.f));
}

void AActor::SetDrawScale(FLOAT NewScale)
{
    if (bCollideActors && XLevel->Hash)
        XLevel->Hash->RemoveActor(this);
    DrawScale = NewScale;
    if (bCollideActors && XLevel->Hash)
        XLevel->Hash->AddActor(this);
    bNetDirty = 1;
    ClearRenderData();
}

// 0x0010c2d2
void AActor::SetDrawScale3D(const FVector& NewScale3D)
{
    if (bCollideActors && XLevel->Hash)
        XLevel->Hash->RemoveActor(this);
    DrawScale3D = NewScale3D;
    if (bCollideActors && XLevel->Hash)
        XLevel->Hash->AddActor(this);
    bNetDirty = 1;
    ClearRenderData();
}

void AActor::SetStaticMesh(UStaticMesh* NewStaticMesh)
{
    if (bCollideActors && XLevel->Hash)
        XLevel->Hash->RemoveActor(this);
    KTermActorKarma(this);
    StaticMesh = NewStaticMesh;
    KInitActorKarma(this);
    if (bCollideActors && XLevel->Hash)
        XLevel->Hash->AddActor(this);
    bNetDirty = 1;
    ClearRenderData();
}

// a client plays it through its own viewports; otherwise every player but the locally controlled owner pawn hears it
void AActor::PlayOwnedSound(USound* Sound, INT Flags)
{
    if (!Sound)
        return;
    // NM_Client
    if (Level->NetMode == 3)
    {
        if (UClient* Client = XLevel->Engine->Client)
        {
            for (INT i = 0; i < Client->Viewports.Num(); i++)
            {
                APlayerController* Actor = Client->Viewports[i]->Actor;
                if (Actor && Actor->XLevel == XLevel)
                    Actor->CheckHearSound(this, Sound, Flags);
            }
        }
        return;
    }
    APawn* OwnerPawn = nullptr;
    // NM_Standalone
    if (Level->NetMode != 0)
    {
        APawn* P = nullptr;
        if (IsAPawn())
            P = Cast<APawn>(this);
        else if (Owner && Owner->IsAPawn())
            P = Cast<APawn>(Owner);
        if (P && !P->IsLocallyControlled())
            OwnerPawn = P;
    }
    for (AController* C = Level->ControllerList; C; C = C->nextController)
        if (C->bIsPlayer && C->Pawn != OwnerPawn)
            C->CheckHearSound(this, Sound, Flags);
}

// 0x000e066c. only Sound, Attenuate and the sound's Looping are used: 0x100 marks a sound without attenuation and 2 a
// looping one. a client, or a simulated function, plays it through the local viewports; otherwise every player hears it.
void AActor::execPlaySound(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(USound, Sound);
    P_GET_BYTE_OPTX(Slot, 1);
    P_GET_FLOAT_OPTX(Volume, 1.f);
    P_GET_UBOOL_OPTX(bNoOverride, 0);
    P_GET_FLOAT_OPTX(Radius, 300.f);
    P_GET_FLOAT_OPTX(Pitch, 1.f);
    P_GET_UBOOL_OPTX(Attenuate, 1);
    P_FINISH;
    if (!Sound)
        return;
    INT Flags = Attenuate ? 0 : 0x100;
    if (Sound->Looping)
        Flags |= 2;
    UFunction* Function = Cast<UFunction>(Stack.Node);
    const FString Caller = Stack.Node ? Stack.Node->GetFullName() : TEXT("");
    GPortSoundCaller = *Caller;
    struct FClearCaller { ~FClearCaller() { GPortSoundCaller = nullptr; } } ClearCaller;
    // NM_Client
    if (Level->NetMode == 3 || (Function && (Function->FunctionFlags & FUNC_Simulated)))
    {
        if (UClient* Client = XLevel->Engine->Client)
        {
            for (INT i = 0; i < Client->Viewports.Num(); i++)
            {
                APlayerController* Actor = Client->Viewports[i]->Actor;
                if (Actor && Actor->XLevel == XLevel)
                    Actor->CheckHearSound(this, Sound, Flags);
            }
        }
        return;
    }
    for (AController* C = Level->ControllerList; C; C = C->nextController)
        if (C->bIsPlayer)
            C->CheckHearSound(this, Sound, Flags);
}

// 0x000e085e. 2 marks a looping sound and 0x2000 one played without bNoOverride; Slot, Volume and Attenuate are unused.
void AActor::execPlayOwnedSound(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(USound, Sound);
    P_GET_BYTE_OPTX(Slot, 1);
    P_GET_FLOAT_OPTX(Volume, 1.f);
    P_GET_UBOOL_OPTX(bNoOverride, 0);
    P_GET_UBOOL_OPTX(Attenuate, 0);
    P_FINISH;
    if (!Sound)
        return;
    INT Flags = Sound->Looping ? 2 : 0;
    if (!bNoOverride)
        Flags |= 0x2000;
    const FString Caller = Stack.Node ? Stack.Node->GetFullName() : TEXT("");
    GPortSoundCaller = *Caller;
    PlayOwnedSound(Sound, Flags);
    GPortSoundCaller = nullptr;
}

UBOOL APawn::IsLocallyControlled() const
{
    return Controller && Controller->LocalPlayerController();
}

// 0x000dfe45. distance test, shortened by the zones between when the source is not audible directly.
UBOOL APlayerController::CanHearSound(const FVector& ListenerLocation, AActor* Source, FLOAT Radius)
{
    FVector SourceLocation = Source->Location;
    if (Source->IsA(AWeapon::StaticClass()) && Source->Instigator)
        SourceLocation = Source->Instigator->Location;
    if (!XLevel->IsAudibleAt(SourceLocation, ListenerLocation, Source))
    {
        const FPointRegion ListenerRegion = XLevel->Model->PointRegion(Level, ListenerLocation);
        const FPointRegion SourceRegion = XLevel->Model->PointRegion(Level, SourceLocation);
        Radius *= XLevel->CalculateRadiusMultiplier(ListenerRegion.ZoneNumber, SourceRegion.ZoneNumber);
    }
    // the xbox reads the 100 from a global that nothing writes.
    return (SourceLocation - ListenerLocation).SizeSquared() < 100.f * Radius * 100.f * Radius;
}

// 0x000e526f
void APlayerController::eventClientHearSound(AActor* Actor, USound* Sound, const FVector& SoundLocation, INT Flags)
{
    struct { AActor* Actor; USound* Sound; FVector SoundLocation; INT Flags; } Parms{Actor, Sound, SoundLocation, Flags};
    ProcessEvent(FindFunctionChecked(FName(TEXT("ClientHearSound"), FNAME_Intrinsic)), &Parms);
}

void APlayerController::CheckHearSound(AActor* SoundMaker, USound* Sound, INT Flags)
{
    UAudioParams* Params = Sound->GetParams();
    AActor* Source = SoundMaker;
    if (Params->ActorTag != NAME_None && SoundMaker)
    {
        Source = UAudioSubsystem::FindActorByTag(Params->ActorTag, SoundMaker);
        if (!Source)
        {
            GLog->Logf(TEXT("Error! Unable to find actor tag %s to anchor floating sound %s"), *Params->ActorTag, Sound->GetName());
            Source = SoundMaker;
        }
        // category 1 sounds die with a pawn.
        if (Params->Category == 1)
        {
            if (APawn* Pawn = Cast<APawn>(Source))
            {
                if (Pawn->eventIsDeadOrIncapacitated())
                    return;
            }
        }
    }

    FVector SoundLocation = Source->Location;
    if (Source->Instigator && Source->IsA(AWeapon::StaticClass()))
        SoundLocation = Source->Instigator->Location;

    GetViewTarget();
    if (!Params->NonPositional && !CanHearSound(ViewTarget->Location, Source, Sound->GetRadius()))
        return;
    eventClientHearSound(Source, Sound, SoundLocation, Flags);
}

// 0x000dfc87
void AActor::execSetDrawScale(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(NewScale);
    P_FINISH;
    SetDrawScale(NewScale);
}

// 0x000dfd90
void AActor::execSetDrawScale3D(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, NewScale3D);
    P_FINISH;
    SetDrawScale3D(NewScale3D);
}

// 0x0010cafb. the attachment takes on this actor's scale and is based on it at the bone.
UBOOL AActor::AttachToBone(AActor* Attachment, FName BoneName)
{
    if (!Mesh || !Mesh->IsA(USkeletalMesh::StaticClass()))
        return 0;
    USkeletalMeshInstance* Instance = static_cast<USkeletalMeshInstance*>(Mesh->MeshGetInstance(this));
    if (Instance->MatchRefBone(BoneName) > -1)
    {
        if (Attachment && UObject::IsValid(Attachment))
        {
            Attachment->SetDrawScale(Attachment->DrawScale * DrawScale);
            Attachment->SetDrawScale3D(DrawScale3D * Attachment->DrawScale3D);
            Attachment->AttachmentBone = BoneName;
            Attachment->SetBase(this, FVector(0.f, 0.f, 1.f), 1);
            return 1;
        }
    }
    else if (Attachment && UObject::IsValid(Attachment))
    {
        GLog->Logf(TEXT("AttachToBone: no bone or socket named [%s] found in actor [%s]'s skeleton."), *BoneName, GetName());
        return 0;
    }
    GLog->Logf(TEXT("AttachToBone: Invalid attachment for bone [%s] in actor [%s]'s skeleton."), *BoneName, GetName());
    return 0;
}

// 0x000e7e9a
void AActor::execAttachToBone(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, Attachment);
    P_GET_NAME(BoneName);
    P_FINISH;
    *static_cast<DWORD*>(Result) = AttachToBone(Attachment, BoneName);
}

FVector AActor::GetAnimRootTranslation(FName Sequence)
{
    if (!Mesh)
        return FVector(0.f, 0.f, 0.f);
    // the xbox calls through a null mesh when it is not skeletal
    return Cast<USkeletalMesh>(Mesh)->GetAnimRootTranslation(Sequence);
}

// the attachment is not checked for null
UBOOL AActor::DetachFromBone(AActor* Attachment)
{
    if (!Mesh || !Mesh->IsA(USkeletalMesh::StaticClass()))
        return 0;
    Attachment->SetBase(nullptr, FVector(0.f, 0.f, 1.f), 1);
    Attachment->AttachmentBone = NAME_None;
    return 1;
}

// 0x000e0eed
void AActor::execDetachFromBone(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, Attachment);
    P_FINISH;
    *static_cast<DWORD*>(Result) = DetachFromBone(Attachment);
}

// 0x000e601b. relative to the base's rotation; with a bone it only stores the offset.
void AActor::execSetRelativeLocation(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, NewLocation);
    P_FINISH;
    if (AttachmentBone != NAME_None)
    {
        RelativeLocation = NewLocation;
        *static_cast<DWORD*>(Result) = 1;
    }
    else if (Base)
    {
        const FCoords Coords = GMath.UnitCoords / Base->Rotation;
        NewLocation = Base->Location + Coords.XAxis * NewLocation.X + Coords.YAxis * NewLocation.Y + Coords.ZAxis * NewLocation.Z;
        *static_cast<DWORD*>(Result) = XLevel->FarMoveActor(this, NewLocation, 0, 0, 1);
        if (Base)
            RelativeLocation = Location - Base->Location;
    }
}

// 0x000e69ee. relative to the base's rotation; with a bone it only stores the offset.
void AActor::execSetRelativeRotation(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FRotator, NewRotation);
    P_FINISH;
    if (AttachmentBone != NAME_None)
    {
        RelativeRotation = NewRotation;
        *static_cast<DWORD*>(Result) = 1;
        return;
    }
    if (Base)
    {
        const FCoords BaseCoords = GMath.UnitCoords / Base->Rotation;
        const FCoords Coords = (GMath.UnitCoords / NewRotation) * BaseCoords.Transpose();
        NewRotation = Coords.OrthoRotation();
    }
    FCheckResult Hit(1.f);
    *static_cast<DWORD*>(Result) = XLevel->MoveActor(this, FVector(0.f, 0.f, 0.f), NewRotation, Hit);
}

// 0x001090be
UMaterial* AActor::GetSkin(INT Index)
{
    if (Index < Skins.Num())
        return Skins[Index];
    return nullptr;
}

// 0x0010bfb9. Skins grows by the mesh's material count every call, but only its first entries are overwritten.
void AActor::execCopyMaterialsToSkins(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    // DT_Mesh
    if (DrawType == 2 && Mesh)
    {
        ULodMesh* LodMesh = static_cast<ULodMesh*>(Mesh);
        Skins.AddZeroed(LodMesh->Materials.Num());
        for (INT i = 0; i < LodMesh->Materials.Num(); i++)
            Skins[i] = LodMesh->Materials[i];
    }
    // DT_StaticMesh
    else if (DrawType == 8 && StaticMesh)
    {
        Skins.AddZeroed(StaticMesh->Materials.Num());
        for (INT i = 0; i < StaticMesh->Materials.Num(); i++)
        {
            UMaterial* Material = GetSkin(i);
            if (!Material)
                Material = StaticMesh->Materials[i].Material;
            if (!Material)
                Material = static_cast<UMaterial*>(UMaterial::StaticClass()->GetDefaultObject())->DefaultMaterial;
            Skins[i] = Material;
        }
    }
}

// 0x0010bacb
void AActor::execCopyMaterialsToPrecacheMaterials(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    // DT_Mesh
    if (DrawType == 2 && Mesh)
    {
        ULodMesh* LodMesh = static_cast<ULodMesh*>(Mesh);
        for (INT i = 0; i < LodMesh->Materials.Num(); i++)
            Level->PrecacheMaterials.AddItem(LodMesh->Materials[i]);
    }
    // DT_StaticMesh
    else if (DrawType == 8 && StaticMesh)
    {
        for (INT i = 0; i < StaticMesh->Materials.Num(); i++)
        {
            UMaterial* Material = GetSkin(i);
            if (!Material)
                Material = StaticMesh->Materials[i].Material;
            if (!Material)
                Material = static_cast<UMaterial*>(UMaterial::StaticClass()->GetDefaultObject())->DefaultMaterial;
            Level->PrecacheMaterials.AddItem(Material);
        }
    }
}

void AActor::AddToSquadInterest()
{
    NextSquadInterestActor = Level->SquadInterestList;
    Level->SquadInterestList = this;
    bOfSquadInterest = 1;
}

void AActor::RemoveFromSquadInterest()
{
    bOfSquadInterest = 0;
    if (Level->SquadInterestList == this)
    {
        Level->SquadInterestList = NextSquadInterestActor;
        return;
    }
    for (AActor* A = Level->SquadInterestList; A; A = A->NextSquadInterestActor)
    {
        if (A->NextSquadInterestActor == this)
        {
            A->NextSquadInterestActor = NextSquadInterestActor;
            return;
        }
    }
}

void AActor::AddToTargetList()
{
    NextTargetActor = Level->AdditionalTargetsList;
    Level->AdditionalTargetsList = this;
    bAdditionalTarget = 1;
}

void AActor::RemoveFromTargetList()
{
    bAdditionalTarget = 0;
    if (Level->AdditionalTargetsList == this)
    {
        Level->AdditionalTargetsList = NextTargetActor;
        return;
    }
    for (AActor* A = Level->AdditionalTargetsList; A; A = A->NextTargetActor)
    {
        if (A->NextTargetActor == this)
        {
            A->NextTargetActor = NextTargetActor;
            return;
        }
    }
}

// 0x0002b77e
void AActor::execAddToSquadInterest(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    AddToSquadInterest();
}

// 0x0002b7ab
void AActor::execRemoveFromSquadInterest(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    RemoveFromSquadInterest();
}

// 0x0002b7d8
void AActor::execAddToTargetList(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    AddToTargetList();
}

// 0x0002b805
void AActor::execRemoveFromTargetList(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    RemoveFromTargetList();
}

UBOOL AProjector::ExcludeActor(AActor* Actor)
{
    for (INT i = 0; i < 4; i++)
    {
        if (!ExclusionList[i])
        {
            ExclusionList[i] = Actor;
            return 1;
        }
    }
    return 0;
}

UBOOL AProjector::IsActorExcluded(AActor* Actor)
{
    for (INT i = 0; i < 4; i++)
        if (ExclusionList[i] == Actor)
            return 1;
    return 0;
}

namespace
{
    void ReleaseRenderInfo(FProjectorRenderInfo* Info)
    {
        if (--Info->ReferenceCount == 0)
            delete Info;
    }
}

void AProjector::Destroy()
{
    Detach(1);
    Super::Destroy();
}

void AProjector::Detach(UBOOL Force)
{
    if (!RenderInfo)
        return;
    RenderInfo->Projector = nullptr;
    // a time of 0 would mean never; -1 has already passed
    RenderInfo->Expires = Level->TimeSeconds != 0.f ? Level->TimeSeconds : -1.f;
    if (Force)
        RenderInfo->Unknown8 = 0.0;
    ReleaseRenderInfo(RenderInfo);
    RenderInfo = nullptr;
}

void AProjector::Abandon()
{
    if (!RenderInfo)
        return;
    RenderInfo->Projector = nullptr;
    ReleaseRenderInfo(RenderInfo);
    RenderInfo = nullptr;
}

// 0x000fdb3f
void AProjector::execDetachProjector(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL_OPTX(Force, 0);
    P_FINISH;
    Detach(Force);
}

// 0x0007676b. a LifeTime keeps the projection for that many seconds.
void AProjector::execAbandonProjector(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT_OPTX(LifeTime, 0.f);
    P_FINISH;
    if (RenderInfo && LifeTime != 0.f)
        RenderInfo->Expires = LifeTime + Level->TimeSeconds;
    Abandon();
}

// 0x000767f0
void AProjector::execExcludeActor(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, Actor);
    P_FINISH;
    *static_cast<UBOOL*>(Result) = ExcludeActor(Actor);
}

// 0x00076848
void AProjector::execIsActorExcluded(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, Actor);
    P_FINISH;
    *static_cast<UBOOL*>(Result) = IsActorExcluded(Actor);
}

UReachSpec* ANavigationPoint::GetLinkTowards(const FVector& Dest, APawn* P, FLOAT MinDot)
{
    if (!PathList.Num())
        return nullptr;
    // the xbox also works out the unit direction and never uses it, so each end's location is scored against the
    // full offset
    const FVector Dir = Dest - Location;
    UReachSpec* Best = nullptr;
    for (INT i = 0; i < PathList.Num(); i++)
    {
        UReachSpec* Spec = PathList[i];
        const FLOAT Dot = (Spec->End->Location | Dir) / static_cast<FLOAT>(Spec->Distance);
        if (Dot > MinDot && (!P || (!Spec->End->bBlocked && Spec->CanPawnTravelLink(P))))
        {
            Best = Spec;
            MinDot = Dot;
        }
    }
    return Best;
}

void ANavigationPoint::ReleaseNode(APawn* P)
{
    ExtraCost -= 200000;
    // the occupant is only forgotten when it leaves or nobody is left
    if (--referenceCount == 0 || P == MostRecentOccupant)
        MostRecentOccupant = nullptr;
}

// 0x000f679f
void ANavigationPoint::execReserveNode(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, P);
    P_FINISH;
    ReserveNode(P);
}

// 0x000f6801
void ANavigationPoint::execReleaseNode(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, P);
    P_FINISH;
    ReleaseNode(P);
}

void ASquadMarker::RemoveParticipant(INT Index)
{
    APawn* Member = Participants[Index].Member;
    Member->bDisallowPainAnims = 0;
    Member->bBlockActors = 1;
    Member->SquadMarker = nullptr;
}

UBOOL ASquadMarker::FinishMarker()
{
    bMarkerActive = 0;
    MarkerStage = 0;
    MarkerGoals = 0;
    for (INT i = 0; i < TotalParticipants; i++)
    {
        if (Participants[i].Member)
        {
            RemoveParticipant(i);
            Participants[i].Member = nullptr;
        }
    }
    return 1;
}

void UParticleEmitter::Reset()
{
    AllParticlesDead = 0;
    WarmedUp = 0;
    ActiveParticles = 0;
    ParticleIndex = 0;
    OtherIndex = 0;
    Owner = nullptr;
    InitialDelay = InitialDelayRange.GetRand();
    TimeTillReset = AutoResetTimeRange.GetRand();
    CurrentLocationRange = StartLocationRange;
    LocationSpentTime = 0.f;
}

// 0x000c56aa. toggles an emitter that triggering can disable, and resets one that resets on trigger.
void UParticleEmitter::execTrigger(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    PortJoinParticlesFor(Owner);
    if (TriggerDisabled)
        Disabled = !Disabled;
    if (ResetOnTrigger)
        Reset();
}

// 0x000e8b75
void AActor::execBoneRefresh(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (Cast<USkeletalMesh>(Mesh))
        static_cast<USkeletalMeshInstance*>(Mesh->MeshGetInstance(this))->ForceBoneRefresh();
    else
        GLog->Logf(TEXT("Actor %s has no valid skeletal mesh yet !!!"), GetName());
}

// 0x000e5a39
void AActor::execGetAnimParams(FFrame& Stack, RESULT_DECL)
{
    P_GET_NAME(BoneName);
    P_GET_REF(FName, OutSeqName, FName(NAME_None));
    P_GET_FLOAT_REF(OutAnimFrame);
    P_FINISH;
    *OutSeqName = NAME_None;
    *OutAnimFrame = 0.f;
    if (Mesh)
    {
        Mesh->MeshGetInstance(this);
        const FPlayAnim Anim = MeshInstance->GetActiveAnim(BoneName);
        *OutSeqName = Anim.Sequence;
        *OutAnimFrame = Anim.Frame;
    }
}

// 0x000e5b62
void AActor::execAnimIsInGroup(FFrame& Stack, RESULT_DECL)
{
    P_GET_NAME(BoneName);
    P_GET_NAME(GroupName);
    P_FINISH;
    *static_cast<DWORD*>(Result) = 0;
    if (Mesh)
    {
        // reads the instance without asking the mesh for it first, so it must already exist
        const FPlayAnim Anim = MeshInstance->GetActiveAnim(BoneName);
        if (Anim.Sequence != NAME_None)
        {
            const FMeshAnimSeq* Seq = Mesh->GetAnimNamed(Anim.Sequence, 1);
            INT Index;
            if (Seq)
                *static_cast<DWORD*>(Result) = Seq->Groups.FindItem(GroupName, Index);
        }
    }
}

// 0x000e4ebc
void AActor::execGetCollisionCenter(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    const FMatrix ToWorld = DrawType == 2 /* DT_Mesh */ && Mesh ? Mesh->MeshGetInstance(this)->MeshToWorld() : LocalToWorld();
    const FBox Local = GetPrimitive()->GetCollisionBoundingBox(this);
    FBox World{};
    for (INT X = 0; X < 2; X++)
        for (INT Y = 0; Y < 2; Y++)
            for (INT Z = 0; Z < 2; Z++)
                World += ToWorld.TransformFVector(FVector(
                    X ? Local.Max.X : Local.Min.X, Y ? Local.Max.Y : Local.Min.Y, Z ? Local.Max.Z : Local.Min.Z));
    *static_cast<FVector*>(Result) = World.GetCenter();
}

// 0x000eed67
FVector AActor::SuggestFallVelocity(const FVector& Dest, const FVector& Start, FLOAT XYSpeed, FLOAT BaseZ, FLOAT JumpZ, FLOAT MaxXYSpeed)
{
    const FLOAT DeltaZ = Dest.Z - Start.Z;
    const FLOAT DeltaX = Dest.X - Start.X;
    const FLOAT DeltaY = Dest.Y - Start.Y;
    const FLOAT XYDist = appSqrt(DeltaX * DeltaX + DeltaY * DeltaY);
    if (XYDist == 0.f || XYSpeed == 0.f)
        return FVector(0.f, 0.f, Max(BaseZ, JumpZ));

    const FLOAT InvDist = 1.f / XYDist;
    const FLOAT GravityZ = CurrentPhysicsVolume->Gravity.Z;
    if (!(GravityZ < 0.f))
        return FVector(InvDist * DeltaX * XYSpeed, InvDist * DeltaY * XYSpeed, 0.f);

    const FLOAT DefaultGravityZ = static_cast<APhysicsVolume*>(CurrentPhysicsVolume->GetClass()->GetDefaultObject())->Gravity.Z;
    const FLOAT HalfGravity = GravityZ * 0.5f;
    FLOAT Time = XYDist / XYSpeed;
    if (DeltaZ < 0.f && GravityZ > DefaultGravityZ)
        Time -= appSqrt(DeltaZ / HalfGravity);
    FLOAT NewZ = DeltaZ / Time - Time * HalfGravity;
    if (DeltaZ > 0.f && GravityZ <= DefaultGravityZ)
        NewZ += 50.f;
    if (!(BaseZ > NewZ))
    {
        const FLOAT MaxZ = BaseZ + JumpZ;
        if (MaxZ < NewZ)
        {
            XYSpeed = (MaxZ / NewZ) * XYSpeed;
            NewZ = MaxZ;
        }
    }
    else
    {
        // falling at BaseZ: how long until it reaches the destination's height
        const FLOAT FallTime = Max((appSqrt(HalfGravity * DeltaZ * 4.f + BaseZ * BaseZ) - BaseZ) / (HalfGravity * 2.f), 0.05f);
        XYSpeed = XYDist / FallTime >= MaxXYSpeed ? MaxXYSpeed : XYDist / FallTime;
        NewZ = BaseZ;
    }
    return FVector(InvDist * DeltaX * XYSpeed, InvDist * DeltaY * XYSpeed, NewZ);
}

// 0x000ffdbe
void AActor::execSuggestFallVelocity(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, Destination);
    P_GET_STRUCT(FVector, StartLoc);
    P_GET_FLOAT(MaxZ);
    P_GET_FLOAT(MaxXYSpeed);
    P_FINISH;
    *static_cast<FVector*>(Result) = SuggestFallVelocity(Destination, StartLoc, MaxXYSpeed, 0.f, MaxZ, MaxXYSpeed);
}

// 0x000e7f12
void AActor::execGetSocketBoneName(FFrame& Stack, RESULT_DECL)
{
    P_GET_NAME(SocketName);
    P_FINISH;
    // a miss leaves the result alone, and the last matching alias wins
    USkeletalMesh* SkelMesh = Cast<USkeletalMesh>(Mesh);
    if (SkelMesh)
        for (INT i = 0; i < SkelMesh->AttachAliases.Num(); i++)
            if (SkelMesh->AttachAliases[i].Alias == SocketName)
                *static_cast<FName*>(Result) = SkelMesh->AttachAliases[i].BoneName;
}

// 0x000e0f45
void AActor::execFindNearestBone(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, Target);
    P_FINISH;
    USkeletalMesh* SkelMesh = Cast<USkeletalMesh>(Mesh);
    if (!SkelMesh)
        return;
    USkeletalMeshInstance* Instance = static_cast<USkeletalMeshInstance*>(SkelMesh->MeshGetInstance(this));
    FLOAT BestDistSq = 1e10f;
    INT Best = -1;
    for (INT i = 0; i < Instance->SpaceBases.Num(); i++)
    {
        const FMatrix Coords = Instance->GetBoneCoords(i, 0);
        const FLOAT DX = Target.X - Coords.M[3][0];
        const FLOAT DY = Target.Y - Coords.M[3][1];
        const FLOAT DZ = Target.Z - Coords.M[3][2];
        const FLOAT DistSq = DZ * DZ + DY * DY + DX * DX;
        if (DistSq < BestDistSq)
        {
            Best = i;
            BestDistSq = DistSq;
        }
    }
    if (Best >= 0)
        *static_cast<FName*>(Result) = SkelMesh->RefSkeleton[Best].Name;
}

// 0x000ea61f
void AActor::execDrawDebugLine(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, LineStart);
    P_GET_STRUCT(FVector, LineEnd);
    P_GET_BYTE(R);
    P_GET_BYTE(G);
    P_GET_BYTE(B);
    P_FINISH;
    GTempLineBatcher->AddLine(LineStart, LineEnd, FColor{B, G, R, 255});
}

// 0x00110912, pc (engine 0x1048ad70): the acceleration keeps one decimal of precision, so client and server agree; it is
// what a client sends with a move. this rounded the velocity.
void AActor::execAutonomousPhysics(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(DeltaSeconds);
    P_FINISH;
    Acceleration.X = static_cast<FLOAT>(static_cast<INT>(Acceleration.X * 10.f)) * 0.1f;
    Acceleration.Y = static_cast<FLOAT>(static_cast<INT>(Acceleration.Y * 10.f)) * 0.1f;
    Acceleration.Z = static_cast<FLOAT>(static_cast<INT>(Acceleration.Z * 10.f)) * 0.1f;
    if (Physics != 0 /* PHYS_None */)
        performPhysics(DeltaSeconds);
}

// 0x000e4c83
void AActor::execGetRenderBoundingSphere(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    const FMatrix ToWorld = DrawType == 2 /* DT_Mesh */ && Mesh ? Mesh->MeshGetInstance(this)->MeshToWorld() : LocalToWorld();
    const FSphere Local = GetPrimitive()->GetRenderBoundingSphere(this);
    // scaled by the longest axis of the matrix
    const FLOAT ScaleSq = Max(Max(
        ToWorld.M[2][0] * ToWorld.M[2][0] + ToWorld.M[2][1] * ToWorld.M[2][1] + ToWorld.M[2][2] * ToWorld.M[2][2],
        ToWorld.M[1][0] * ToWorld.M[1][0] + ToWorld.M[1][1] * ToWorld.M[1][1] + ToWorld.M[1][2] * ToWorld.M[1][2]),
        ToWorld.M[0][0] * ToWorld.M[0][0] + ToWorld.M[0][1] * ToWorld.M[0][1] + ToWorld.M[0][2] * ToWorld.M[0][2]);
    *static_cast<FSphere*>(Result) = FSphere(ToWorld.TransformFVector(FVector(Local.X, Local.Y, Local.Z)), Local.W * appSqrt(ScaleSq));
}

// 0x00104378
void AActor::execGetMapName(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(NameEnding);
    P_GET_STR(MapName);
    P_GET_INT(Dir);
    P_FINISH;
    FString& Out = *static_cast<FString*>(Result);
    Out = TEXT("");

    TCHAR Wildcard[256];
    appSprintf(Wildcard, TEXT("*.%s"), *FURL::DefaultMapExt);
    TArray<FString> Maps;
    const INT Passes = GCdPath[0] ? 2 : 1;
    for (INT Pass = 0; Pass < Passes; Pass++)
    {
        for (INT i = 0; i < GSys->Paths.Num(); i++)
        {
            if (!appStrstr(*GSys->Paths[i], Wildcard))
                continue;
            TCHAR Search[256] = {};
            if (Pass)
            {
                appStrcat(Search, GCdPath);
                appStrcat(Search, TEXT("System\\"));
            }
            appStrcat(Search, *GSys->Paths[i]);
            *appStrstr(Search, Wildcard) = 0;
            appStrcat(Search, *NameEnding);
            appStrcat(Search, Wildcard);
            const TArray<FString> Files = GFileManager->FindFiles(Search, 1, 0);
            for (INT j = 0; j < Files.Num(); j++)
            {
                INT k = 0;
                for (; k < Maps.Num(); k++)
                    if (!appStricmp(*Maps[k], *Files[j]))
                        break;
                if (k == Maps.Num())
                    Maps.AddItem(Files[j]);
            }
        }
    }

    // bare names, with no directories
    const FString Separator = FString::Printf(TEXT("\\"));
    for (INT i = 0; i < Maps.Num(); i++)
        while (Maps[i].InStr(*Separator) >= 0)
            Maps[i] = Maps[i].Right(Maps[i].Len() - (Maps[i].InStr(*Separator) + 1));

    // the current map is found case-sensitively, though the list was made without regard to case
    for (INT i = 0; i < Maps.Num(); i++)
    {
        if (!appStrcmp(*Maps[i], *MapName))
        {
            INT Index = Dir + i;
            if (Index < 0)
                Index = Maps.Num() - 1;
            else if (Index >= Maps.Num())
                Index = 0;
            Out = Maps[Index];
            return;
        }
    }
    if (Maps.Num() > 0)
        Out = Maps[0];
}

// 0x001040d8
void AActor::execGetNextSkin(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Prefix);
    P_GET_STR(CurrentSkin);
    P_GET_INT(Dir);
    P_GET_STRUCT_REF(FString, SkinName);
    P_GET_STRUCT_REF(FString, SkinDesc);
    P_FINISH;
    TArray<FRegistryObjectInfo> List;
    UObject::GetRegistryObjects(List, UTexture::StaticClass(), nullptr, 0);

    // the skin after or before the current one among those with the prefix, wrapping around
    const INT PrefixLen = appStrlen(*Prefix);
    INT First = -1;
    INT Last = -1;
    INT Found = -1;
    UBOOL bPassedCurrent = 0;
    for (INT i = 0; i < List.Num(); i++)
    {
        if (appStrnicmp(*List[i].Object, *Prefix, PrefixLen))
            continue;
        if (bPassedCurrent)
        {
            Found = i;
            break;
        }
        if (First == -1)
            First = i;
        if (!appStricmp(*List[i].Object, *CurrentSkin))
        {
            if (Dir == -1)
            {
                Found = Last;
                break;
            }
            if (Dir == 0)
            {
                Found = i;
                break;
            }
            bPassedCurrent = 1;
        }
        Last = i;
    }
    if (Found == -1 && bPassedCurrent)
        Found = First;
    if (Found == -1)
        Found = Last;
    if (Found >= 0 && Found < List.Num())
    {
        *SkinName = List[Found].Object;
        *SkinDesc = List[Found].Description;
    }
    else
    {
        *SkinName = TEXT("");
        *SkinDesc = TEXT("");
    }
}

// 0x00103c02
void AActor::execGetNextInt(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(ClassName);
    P_GET_INT(Num);
    P_FINISH;
    UClass* MetaClass = Cast<UClass>(UObject::StaticFindObjectChecked(UClass::StaticClass(), ANY_PACKAGE, *ClassName, 0));
    TArray<FRegistryObjectInfo> List;
    UObject::GetRegistryObjects(List, UClass::StaticClass(), MetaClass, 0);
    *static_cast<FString*>(Result) = Num < List.Num() ? List[Num].Object : FString(TEXT(""));
}

// 0x00103cf2
void AActor::execGetNextIntDesc(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(ClassName);
    P_GET_INT(Num);
    P_GET_STRUCT_REF(FString, Entry);
    P_GET_STRUCT_REF(FString, Description);
    P_FINISH;
    UClass* MetaClass = Cast<UClass>(UObject::StaticFindObjectChecked(UClass::StaticClass(), ANY_PACKAGE, *ClassName, 0));
    TArray<FRegistryObjectInfo> List;
    UObject::GetRegistryObjects(List, UClass::StaticClass(), MetaClass, 0);
    *Entry = Num < List.Num() ? List[Num].Object : FString(TEXT(""));
    *Description = Num < List.Num() ? List[Num].Description : FString(TEXT(""));
}

void APawn::performPhysics(FLOAT DeltaSeconds)
{
    if (Physics == 0)
    {
        physRootMotion(DeltaSeconds);
        return;
    }
    AZoneInfo* Zone = Region.Zone;
    const FLOAT KillZ = Zone->bSoftKillZ && Physics != 1 ? Zone->KillZ - 2500.f : Zone->KillZ;
    if (KillZ > Location.Z && (Controller || Zone->KillZType != 2))
    {
        eventFellOutOfWorld(Zone->KillZType);
        if (bDeleteMe)
            return;
    }
    if (bCollideWorld && Region.ZoneNumber == 0 && !bIgnoreOutOfWorld)
    {
        GLog->Logf(TEXT("%s fell out of the world!"), GetName());
        eventFellOutOfWorld(0);
        return;
    }

    OldZ = Location.Z;
    if (Physics == 1)
    {
        if (bWantsToCrouch && bCanCrouch)
        {
            if (!bIsCrouched)
                Crouch(0);
            else if (bTryToUncrouch)
            {
                UncrouchTime -= DeltaSeconds;
                if (UncrouchTime <= 0.f)
                {
                    bWantsToCrouch = 0;
                    bTryToUncrouch = 0;
                }
            }
        }
    }
    else if (bIsCrouched)
    {
        UnCrouch(0);
    }
    startNewPhysics(DeltaSeconds, 0);
    bSimulateGravity = Physics == 2 || Physics == 1;
    if (bIsCrouched && (Physics != 1 || !bWantsToCrouch))
        UnCrouch(0);
    if (Controller)
    {
        Controller->MoveTimer -= DeltaSeconds;
        if (!bInterpolating && !bIncapacitated && Physics != 13 && Physics != 14)
            physicsPawnRotation(DeltaSeconds);
    }
    OldAcceleration = Acceleration;
    AvgPhysicsTime = AvgPhysicsTime * 0.8f + DeltaSeconds * 0.2f;
    if (PendingTouch)
    {
        PendingTouch->eventPostTouch(this);
        if (PendingTouch)
        {
            AActor* Touched = PendingTouch;
            PendingTouch = Touched->PendingTouch;
            Touched->PendingTouch = nullptr;
        }
    }
}

void APawn::physicsPawnRotation(FLOAT DeltaTime)
{
    if (MeshInstance && MeshInstance->GetMoveCoords(nullptr, 0))
        return;
    FRotator NewRotation = Rotation;
    bFixedRotationDir = 0;
    if (bRollToDesired)
    {
        if (DesiredRotation.Roll != NewRotation.Roll)
            NewRotation.Roll = fixedTurn(NewRotation.Roll, DesiredRotation.Roll, 0);
    }
    else if (bCrawler)
    {
        if (Physics == 1)
        {
            NewRotation = FindSlopeRotation(Floor, NewRotation);
        }
        else
        {
            const INT Rate = static_cast<INT>(static_cast<FLOAT>(RotationRate.Yaw) * DeltaTime);
            NewRotation.Pitch = fixedTurn(NewRotation.Pitch, 0, Rate);
            NewRotation.Roll = fixedTurn(NewRotation.Roll, 0, Rate);
        }
    }
    if (NewRotation != Rotation)
    {
        FCheckResult Hit(1.f);
        XLevel->MoveActor(this, FVector(0.f, 0.f, 0.f), NewRotation, Hit);
    }
}

void APawn::UnCrouch(UBOOL bClientSimulation)
{
    AActor* Default = static_cast<AActor*>(GetClass()->GetDefaultObject());
    const FLOAT HeightAdjust = Default->CollisionHeight - CollisionHeight;
    SetCollisionSize(Default->CollisionRadius, Default->CollisionHeight);
    UBOOL bBlocked = 0;
    if (!bClientSimulation)
    {
        FMemMark Mark(GMem);
        const FVector Test(Location.X, Location.Y, Location.Z + HeightAdjust);
        for (FCheckResult* Link = XLevel->Hash->ActorEncroachmentCheck(GMem, this, Test, Rotation, 0x13, 0); Link; Link = Link->GetNext())
        {
            if (Link->Actor != this && IsBlockedBy(Link->Actor))
            {
                bBlocked = 1;
                break;
            }
        }
        Mark.Pop();
    }
    if (!bBlocked)
    {
        const FVector Raised(Location.X, Location.Y, Location.Z + HeightAdjust);
        if (XLevel->FarMoveActor(this, Raised, bClientSimulation, 0, 1))
        {
            if (bClientSimulation)
                return;
            PrePivot = Default->PrePivot;
            bNetDirty = 1;
            bIsCrouched = 0;
            eventEndCrouch(HeightAdjust);
            return;
        }
    }
    SetCollisionSize(CrouchRadius, CrouchHeight);
}

// ---------------------------------------------------------------------------------------------- natives

// 0x001047c1. the Num'th entry with a file name in cache.ini's [Cache] section, read into a cache of its own.
void AActor::execGetCacheEntry(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Num);
    P_GET_STRUCT_REF(FString, Guid);
    P_GET_STRUCT_REF(FString, Filename);
    P_FINISH;
    *Guid = TEXT("");
    *Filename = TEXT("");
    FConfigCacheIni CacheIni;
    TCHAR IniName[256];
    appSprintf(IniName, TEXT("%s\\cache.ini"), *GSys->CachePath);
    if (FConfigSection* Sec = CacheIni.GetSectionPrivate(TEXT("Cache"), 0, 1, IniName))
    {
        INT Found = 0;
        for (INT i = 0; i < Sec->Num(); i++)
        {
            const TCHAR* Value = *Sec->ValueAt(i);
            if (!*Value)
                continue;
            if (Found == Num)
            {
                *Guid = *Sec->KeyAt(i);
                *Filename = Value;
                *(UBOOL*)Result = 1;
                return;
            }
            Found++;
        }
    }
    *(UBOOL*)Result = 0;
}

// 0x001049b3. moves a cached download into the folder of the search path for its extension, under NewFilename
// or the name cache.ini gives it, and clears its cache.ini entry.
void AActor::execMoveCacheEntry(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Guid);
    P_GET_STR(NewFilename);
    P_FINISH;
    *(UBOOL*)Result = 0;
    FConfigCacheIni CacheIni;
    TCHAR IniName[256];
    appSprintf(IniName, TEXT("%s\\cache.ini"), *GSys->CachePath);
    TCHAR CachedName[256];
    if (!CacheIni.GetString(TEXT("Cache"), *Guid, CachedName, ARRAY_COUNT(CachedName), IniName))
        return;
    if (!*NewFilename)
        NewFilename = CachedName;
    // keep only the last part of the path
    INT i;
    while ((i = NewFilename.InStr(TEXT("/"))) != -1)
        NewFilename = NewFilename.Mid(i + 1);
    while ((i = NewFilename.InStr(TEXT("\\"))) != -1)
        NewFilename = NewFilename.Mid(i + 1);
    while ((i = NewFilename.InStr(TEXT(":"))) != -1)
        NewFilename = NewFilename.Mid(i + 1);

    FString Ext = NewFilename;
    i = Ext.InStr(TEXT("."));
    if (i == -1)
    {
        GLog->Logf(TEXT("MoveCacheEntry: No extension: %s"), *NewFilename);
        return;
    }
    do
    {
        Ext = Ext.Mid(i + 1);
        i = Ext.InStr(TEXT("."));
    } while (i != -1);
    Ext = FString(TEXT(".")) + Ext;

    for (INT Path = 0; Path < GSys->Paths.Num(); Path++)
    {
        if (GSys->Paths[Path].Right(Ext.Len()) != Ext)
            continue;
        // the search path's folder, up to its last separator
        const FString& Search = GSys->Paths[Path];
        const TCHAR* Start = *Search;
        const TCHAR* End = Start + Search.Len() - 1;
        while (End >= Start && *End != '/' && *End != '\\' && *End != ':')
            End--;
        const FString Dir = Search.Left(static_cast<INT>(End + 1 - Start));
        const FString Src = GSys->CachePath + TEXT("\\") + Guid + GSys->CacheExt;
        const FString Dest = Dir + NewFilename;
        GLog->Logf(TEXT("MoveCacheEntry: %s -> %s"), *Src, *Dest);
        if (GFileManager->Move(*Dest, *Src, 1, 0, 0))
        {
            CacheIni.SetString(TEXT("Cache"), *Guid, TEXT(""), IniName);
            *(UBOOL*)Result = 1;
        }
        return;
    }
}

// 0x000fed20
void APlayerController::execGetCharacterLODLevel(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(INT*)Result = GEngine->Client->DropLODBy;
}

// 0x000fed56
void APlayerController::execSetCharacterLODLevel(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Level);
    P_FINISH;
    GEngine->Client->DropLODBy = Level;
}

// 0x000fedac
void APlayerController::execGetShadowsEnabled(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(UBOOL*)Result = GEngine->Client->Shadows;
}

// 0x000feddf
void APlayerController::execEnableShadows(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(bEnable);
    P_FINISH;
    GEngine->Client->Shadows = bEnable;
}

// 0x000fee32
void APlayerController::execGetBumpmappingQuality(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(INT*)Result = GEngine->Client->BumpmappingQuality;
}

// 0x000fee66
void APlayerController::execSetBumpmappingQuality(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Value);
    P_FINISH;
    GEngine->Client->BumpmappingQuality = static_cast<BYTE>(Value);
}

// 0x000feeb9
void APlayerController::execGetBlurEnabled(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(UBOOL*)Result = GEngine->Client->BlurEnabled;
}

// 0x000feeec
void APlayerController::execEnableBlur(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(bEnable);
    P_FINISH;
    GEngine->Client->BlurEnabled = bEnable;
}

// 0x000fef3f
void APlayerController::execGetBloomQuality(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(INT*)Result = GEngine->Client->BloomQuality;
}

// 0x000fef73
void APlayerController::execSetBloomQuality(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Quality);
    P_FINISH;
    GEngine->Client->BloomQuality = static_cast<BYTE>(Quality);
}

// 0x000fefc6
void APlayerController::execGetProjectorsEnabled(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(UBOOL*)Result = GEngine->Client->Projectors;
}

// 0x000feff9
void APlayerController::execEnableProjectors(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(bEnable);
    P_FINISH;
    GEngine->Client->Projectors = bEnable;
}

// 0x000ff146
void APlayerController::execGetFSAALevel(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(INT*)Result = GEngine->Client->FSAA;
}

// 0x000ff17c
void APlayerController::execSetFSAALevel(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Level);
    P_FINISH;
    GEngine->Client->FSAA = Level;
}

// 0x000fdee4
void APlayerController::execGetNormalizedGamma(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    // gamma runs from 0.5 to 2.5
    *(FLOAT*)Result = (GEngine->Client->Gamma - 0.5f) * 0.5f;
}

// 0x000fe65f
void APlayerController::execGetWindowedViewport(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT_REF(XSize);
    P_GET_INT_REF(YSize);
    P_FINISH;
    *XSize = GEngine->Client->WindowedViewportX;
    *YSize = GEngine->Client->WindowedViewportY;
}

// 0x000fe73b
void APlayerController::execSetWindowedViewport(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(XSize);
    P_GET_INT(YSize);
    P_FINISH;
    GEngine->Client->WindowedViewportX = XSize;
    GEngine->Client->WindowedViewportY = YSize;
}

// 0x000fe7bf
void APlayerController::execGetFullscreenViewport(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT_REF(XSize);
    P_GET_INT_REF(YSize);
    P_FINISH;
    *XSize = GEngine->Client->FullscreenViewportX;
    *YSize = GEngine->Client->FullscreenViewportY;
}

// 0x000fe89b
void APlayerController::execSetFullscreenViewport(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(XSize);
    P_GET_INT(YSize);
    P_FINISH;
    GEngine->Client->FullscreenViewportX = XSize;
    GEngine->Client->FullscreenViewportY = YSize;
}

// 0x000fe91f
void APlayerController::execGetTextureDetail(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT_REF(Interface);
    P_GET_INT_REF(Terrain);
    P_GET_INT_REF(WeaponSkin);
    P_GET_INT_REF(PlayerSkin);
    P_GET_INT_REF(World);
    P_GET_INT_REF(RenderMap);
    P_GET_INT_REF(LightMap);
    P_FINISH;
    *Interface = GEngine->Client->TextureLODSet[5];
    *Terrain = GEngine->Client->TextureLODSet[4];
    *WeaponSkin = GEngine->Client->TextureLODSet[3];
    *PlayerSkin = GEngine->Client->TextureLODSet[2];
    *World = GEngine->Client->TextureLODSet[1];
    *RenderMap = GEngine->Client->TextureLODSet[6];
    *LightMap = GEngine->Client->TextureLODSet[7];
}

// 0x000febb8
void APlayerController::execSetTextureDetail(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Interface);
    P_GET_INT(Terrain);
    P_GET_INT(WeaponSkin);
    P_GET_INT(PlayerSkin);
    P_GET_INT(World);
    P_GET_INT(RenderMap);
    P_GET_INT(LightMap);
    P_FINISH;
    GEngine->Client->TextureLODSet[5] = Interface;
    GEngine->Client->TextureLODSet[4] = Terrain;
    GEngine->Client->TextureLODSet[3] = WeaponSkin;
    GEngine->Client->TextureLODSet[2] = PlayerSkin;
    GEngine->Client->TextureLODSet[1] = World;
    GEngine->Client->TextureLODSet[6] = RenderMap;
    GEngine->Client->TextureLODSet[7] = LightMap;
}

// 0x00102c74
void APlayerController::execGetLanguage(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(FString*)Result = UObject::GetLanguage();
}

// 0x00076705
void AProjector::execGetProjTexture(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(UMaterial**)Result = GetProjTexture();
}

// 0x000ea1e1
void AGameInfo::execParseKillMessage(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(KillerName);
    P_GET_STR(VictimName);
    P_GET_STR(KillMessage);
    P_FINISH;
    // %k is the killer and %o the victim. faithful: a message with neither comes back empty.
    FString Message = KillMessage;
    FString Out;
    INT i = Message.InStr(TEXT("%k"));
    if (i != -1)
    {
        Out = Message.Left(i);
        Out += KillerName;
        Out += Message.Right(Message.Len() - i - 2);
        Message = Out;
    }
    i = Message.InStr(TEXT("%o"));
    if (i != -1)
    {
        Out = Message.Left(i);
        Out += VictimName;
        Out += Message.Right(Message.Len() - i - 2);
    }
    *(FString*)Result = Out;
}

// 0x000df414
void ALevelInfo::execDetailChange(FFrame& Stack, RESULT_DECL)
{
    P_GET_BYTE(NewDetailMode);
    P_FINISH;
    XLevel->DetailChange(NewDetailMode);
}

// 0x000e450a
void AZoneInfo::execZoneActors(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UClass, BaseClass);
    P_GET_OBJECT_REF(AActor, OutActor);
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
            AActor* TestActor = XLevel->Actors[iActor++];
            // faithful: actors in the level's own zone count as in every zone
            if (TestActor && !TestActor->bDeleteMe && TestActor->IsA(BaseClass) &&
                (TestActor->Region.Zone == TestActor->Level || TestActor->Region.Zone == this))
                *OutActor = TestActor;
        }
        if (!*OutActor)
            break;
        POST_ITERATOR;
    }
    END_ITERATOR;
}

namespace
{
    // a point or direction moved into the frame of Coords
    FVector PointInto(const FVector& Point, const FCoords& Coords)
    {
        const FVector P = Point - Coords.Origin;
        return FVector(P | Coords.XAxis, P | Coords.YAxis, P | Coords.ZAxis);
    }
    FVector VectorInto(const FVector& V, const FCoords& Coords)
    {
        return FVector(V | Coords.XAxis, V | Coords.YAxis, V | Coords.ZAxis);
    }
}

// 0x000e13ae
void AWarpZoneInfo::execWarp(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT_REF(FVector, Loc);
    P_GET_STRUCT_REF(FVector, Vel);
    P_GET_STRUCT_REF(FRotator, R);
    P_FINISH;
    const FCoords Coords = WarpCoords.Transpose();
    *Loc = PointInto(*Loc, Coords);
    *Vel = VectorInto(*Vel, Coords);
    *R = (GMath.UnitCoords / *R * Coords).OrthoRotation();
}

// 0x000e23a2
void AWarpZoneInfo::execUnWarp(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT_REF(FVector, Loc);
    P_GET_STRUCT_REF(FVector, Vel);
    P_GET_STRUCT_REF(FRotator, R);
    P_FINISH;
    *Loc = PointInto(*Loc, WarpCoords);
    *Vel = VectorInto(*Vel, WarpCoords);
    *R = (GMath.UnitCoords / *R * WarpCoords).OrthoRotation();
}

// 0x0007195d
void UPawnAudioTable::execGetSound(FFrame& Stack, RESULT_DECL)
{
    P_GET_BYTE(Event);
    P_FINISH;
    // no bounds check
    *(USound**)Result = Table.GetData()[Event];
}

// 0x000ed678
void APawn::execPlayJumpSoundOnCurrentMaterial(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    // footstep type 8 is the jump. pc (engine 0x10484b60), as the xbox: an owned sound, which a server sends to the other
    // players
    PlayOwnedFootstepSound(LastTouchedMaterialType, 8, nullptr);
}

// 0x000f4276
void AActor::ClearMarker()
{
    // no null test
    for (INT i = 0; i < NavPts.Num(); i++)
        NavPts[i]->bRemoveMeOnRebuild = 1;
    if (NavPtLocs.Num() > 0)
        NavPts.Empty();
}

// 0x000e5154
FVector AActor::GetMarkerSpotLocation(INT Index) const
{
    return Location + NavPtLocs.GetData()[Index].Offset.RotateAngleAxis(Rotation.Yaw, FVector(0.f, 0.f, 1.f));
}

// 0x000e8939
void ASquadMarker::execGetMarkerSpotLocation(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Index);
    P_FINISH;
    // the actor the marker is anchored to, not the marker (pc 0x104f8570)
    *(FVector*)Result = Anchor->GetMarkerSpotLocation(Index);
}

// 0x000e4b7d. the launch velocity along R at the class's Speed, plus 0.4 of P's speed along R and TossZ upwards.
void AProjectile::execGetTossVelocity(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(APawn, P);
    P_GET_STRUCT(FRotator, R);
    P_FINISH;
    const FVector Dir = R.Vector();
    // the xbox leaves this unset when there is no pawn
    FVector PawnVel(0.f, 0.f, 0.f);
    if (P)
        PawnVel = P->Velocity;
    const AProjectile* Default = static_cast<AProjectile*>(GetClass()->GetDefaultObject());
    FVector Toss = Dir * ((Dir | PawnVel) * 0.4f + Default->Speed);
    Toss.Z += Default->TossZ;
    *(FVector*)Result = Toss;
}

// 0x000fc82a. the xbox has no stats ids: a player's is empty and anyone else gets two tabs.
void AGameStats::execGetStatsIdentifier(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AController, C);
    P_FINISH;
    if (APlayerController* PC = Cast<APlayerController>(C))
    {
        if (PC->Player && (PC->Player->IsA(UNetConnection::StaticClass()) || PC->Player->IsA(UViewport::StaticClass())))
            return;
    }
    *(FString*)Result = TEXT("\t\t");
}

// 0x001031d0
void APlayerController::execGetCurrentMapName(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT_REF(FString, Name);
    P_FINISH;
    *Name = Cast<UGameEngine>(GEngine)->GLevel->URL.Map;
}

// 0x000ea78b. the value of Option in the url last travelled to.
void APlayerController::execGetUrlOption(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Option);
    P_FINISH;
    UGameEngine* GameEngine = CastChecked<UGameEngine>(XLevel->Engine);
    *(FString*)Result = FString(GameEngine->LastURL.GetOption(*(Option + TEXT("=")), TEXT("")));
}

// 0x001036d4. the value of Option in the user ini's default player url.
void APlayerController::execGetDefaultURL(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Option);
    P_FINISH;
    FURL URL(nullptr);
    URL.LoadURLConfig(TEXT("DefaultPlayer"), TEXT("User"));
    *(FString*)Result = FString(URL.GetOption(*(Option + TEXT("=")), TEXT("")));
}

// 0x00103515. sets an option in the url last travelled to, and in the user ini when bSaveDefault.
void APlayerController::execUpdateURL(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(NewOption);
    P_GET_STR(NewValue);
    P_GET_UBOOL(bSaveDefault);
    P_FINISH;
    UGameEngine* GameEngine = CastChecked<UGameEngine>(XLevel->Engine);
    GameEngine->LastURL.AddOption(*(NewOption + TEXT("=") + NewValue));
    if (bSaveDefault)
        GameEngine->LastURL.SaveURLConfig(TEXT("DefaultPlayer"), *NewOption, TEXT("User"));
}

// 0x000f0364, the same code as APawn's
void APlayerController::execGetConfigValue(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Section);
    P_GET_STR(Key);
    P_GET_STRUCT_REF(FString, Value);
    P_GET_STR(File);
    P_FINISH;
    *static_cast<UBOOL*>(Result) = GConfig->GetString(*Section, *Key, *Value, File.Len() ? *File : nullptr);
}

void AEmitter::Initialize()
{
    if (Initialized)
        return;
    ParticleMaterial = static_cast<UParticleMaterial*>(StaticConstructObject(UParticleMaterial::StaticClass()));
    const FLOAT OffsetZ = GlobalOffsetRange.Z.GetRand();
    const FLOAT OffsetY = GlobalOffsetRange.Y.GetRand();
    const FLOAT OffsetX = GlobalOffsetRange.X.GetRand();
    GlobalOffset = FVector(OffsetX, OffsetY, OffsetZ);
    TimeTillReset = TimeTillResetRange.GetRand();
    Initialized = 1;
    BoundingBox.Min = FVector(0.f, 0.f, 0.f);
    BoundingBox.Max = FVector(0.f, 0.f, 0.f);
    BoundingBox.IsValid = 0;
    if (SpawnSound && GEngine && GEngine->Audio && Emitters.Num() > 0)
        GEngine->Audio->PlayUSound(this, SpawnSound, Location, 0x400, -1.f, 0, 0);
}

INT AEmitter::UpdateParticleProjectors()
{
    INT Count = 0;
    if (FCollisionHashBase* Hash = Level->XLevel->Hash)
    {
        const FVector Extent = (BoundingBox.Max - BoundingBox.Min) * 0.5f;
        FMemMark Mark(GSceneMem);
        for (FCheckResult* Hit = Hash->ActorPointCheck(GSceneMem, Location, Extent, 0x4000, 0, 0); Hit; Hit = Hit->GetNext())
        {
            AProjector* Projector = Cast<AProjector>(Hit->Actor);
            if (Projector && Projector->bProjectParticles && (Projector->ProjectTag == NAME_None || Tag == Projector->ProjectTag))
            {
                // port: the pc (engine 0x10479cf0) has no test, and writes a ninth projector past the end of the material.
                // only the first four are drawn either way
                if (Count == ARRAY_COUNT(ParticleMaterial->Projectors))
                    break;
                Projector->FillParticleProjector(ParticleMaterial, Count++);
            }
        }
        Mark.Pop();
    }
    ParticleMaterial->NumProjectors = Clamp(Count, 0, 4);
    return ParticleMaterial->NumProjectors;
}

void AProjector::FillParticleProjector(UParticleMaterial* Material, INT Index)
{
    FParticleProjectorInfo& Info = Material->Projectors[Index];
    Info.BitmapMaterial = Cast<UBitmapMaterial>(GetProjTexture());
    Info.Matrix = Matrix;
    Info.Projected = FOV != 0;
    Info.BlendMode = FrameBufferBlendingOp;
}

void AEmitter::Kill()
{
    // port: not while the worker updates this tick's particles
    PortJoinParticlesFor(this);
    for (INT i = 0; i < Emitters.Num(); i++)
    {
        UParticleEmitter* Emitter = Emitters[i];
        if (!Emitter)
            continue;
        Emitter->RespawnDeadParticles = 0;
        Emitter->AutoDestroy = 0;
        Emitter->AutoReset = 0;
        Emitter->InitialParticlesPerSecond = 0.f;
        Emitter->ParticlesPerSecond = 0.f;
        Emitter->KillPending = 1;
    }
    AutoDestroy = 1;
    AutoReset = 0;
}

// 0x000fcc33
void AEmitter::execKill(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    Kill();
}

// ---------------------------------------------------------------------------------------------- menu classes
// the game engine's configured menu class names

static UGameEngine* LevelGameEngine(AActor* Actor)
{
    return Cast<UGameEngine>(Actor->XLevel->Engine);
}

// 0x00102ca5
void APlayerController::execGetInitialMenuClass(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(FString*)Result = LevelGameEngine(this)->InitialMenuClass;
}

// 0x00102d0f. standalone games use the single player pause menu.
void APlayerController::execGetPauseMenuClass(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    UGameEngine* GameEngine = LevelGameEngine(this);
    if (XLevel->GetLevelInfo()->NetMode == 0)
        *(FString*)Result = GameEngine->PauseMenuClass;
    else
        *(FString*)Result = GameEngine->MultiplayerPauseMenuClass;
}

// 0x00102da8
void APlayerController::execGetMultiplayerPauseMenuClass(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(FString*)Result = LevelGameEngine(this)->MultiplayerPauseMenuClass;
}

// 0x00102ee6
void APlayerController::execGetControllerLayoutMenuClass(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(FString*)Result = LevelGameEngine(this)->ControllerLayoutMenuClass;
}

// 0x00102f50
void APlayerController::execGetLoadingMenuClass(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(FString*)Result = LevelGameEngine(this)->LoadingMenuClass;
}

// 0x00102e12
void APlayerController::execGetTeamMenuClass(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(FString*)Result = LevelGameEngine(this)->TeamMenuClass;
}

// 0x00102e7c
void APlayerController::execGetProfileMenuClass(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(FString*)Result = LevelGameEngine(this)->ProfileMenuClass;
}

// 0x000e5350
void APlayerController::execClientTravel(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(URL);
    P_GET_BYTE(TravelType);
    P_GET_UBOOL(bItems);
    P_FINISH;
    if (Player)
    {
        eventPreClientTravel();
        XLevel->Engine->SetClientTravel(Player, *URL, bItems, TravelType);
    }
}

// 0x000ff3c9
void APlayerController::execNoHUDArms(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(bNoArms);
    P_FINISH;
    if (UViewport* Viewport = Cast<UViewport>(Player))
        Viewport->NoHUDArms = bNoArms;
}

// 0x000ff43e
void APlayerController::execPassOnTacticalIntensity(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    UViewport* Viewport = Cast<UViewport>(Player);
    if (Viewport && Viewport->GetOuter())
        ((UClient*)Viewport->GetOuter())->TacticalModeIntensity = TacticalModeIntensity;
}

void UParticleEmitter::SetStartLocationRange(FLOAT XMax, FLOAT XMin, FLOAT YMax, FLOAT YMin, FLOAT ZMax, FLOAT ZMin)
{
    StartLocationRange.X.Max = XMax;
    StartLocationRange.X.Min = XMin;
    StartLocationRange.Y.Max = YMax;
    StartLocationRange.Y.Min = YMin;
    StartLocationRange.Z.Max = ZMax;
    StartLocationRange.Z.Min = ZMin;
}

// 0x000c56ff
void UParticleEmitter::execSetStartLocationRange(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(XMax);
    P_GET_FLOAT(XMin);
    P_GET_FLOAT(YMax);
    P_GET_FLOAT(YMin);
    P_GET_FLOAT(ZMax);
    P_GET_FLOAT(ZMin);
    P_FINISH;
    PortJoinParticlesFor(Owner);
    SetStartLocationRange(XMax, XMin, YMax, YMin, ZMax, ZMin);
}

// 0x000ca738
void UInteraction::execInitialize(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    InitExecution();
    eventInitialized();
}

UBOOL UInteractionMaster::MasterProcessKeyType(UPlayer* Player, BYTE iKey, TCHAR Unicode)
{
    const INT Char = Unicode;
    if (eventProcess_KeyType(GlobalInteractions, iKey, FString::Printf(TEXT("%c"), Char)))
        return 1;
    if (Player)
        return eventProcess_KeyType(Player->LocalInteractions, iKey, FString::Printf(TEXT("%c"), Char));
    for (INT i = 0; i < GlobalInteractions.Num(); i++)
    {
        UInteraction* Interaction = GlobalInteractions[i];
        if (Interaction->bNativeEvents && Interaction->bActive && Interaction->NativeKeyType(iKey, Unicode))
            return 1;
    }
    for (INT i = 0; i < Client->Viewports.Num(); i++)
    {
        if (eventProcess_KeyType(Client->Viewports[i]->LocalInteractions, iKey, FString::Printf(TEXT("%c"), Char)))
            return 1;
    }
    return 0;
}

UBOOL UInteractionMaster::MasterProcessKeyEvent(UPlayer* Player, INT iKey, INT State, FLOAT Delta)
{
    BYTE Key = static_cast<BYTE>(iKey);
    BYTE Action = static_cast<BYTE>(State);
    if (eventProcess_KeyEvent(GlobalInteractions, Key, Action, Delta))
        return 1;
    if (Player)
        return eventProcess_KeyEvent(Player->LocalInteractions, Key, Action, Delta);
    for (INT i = 0; i < GlobalInteractions.Num(); i++)
    {
        UInteraction* Interaction = GlobalInteractions[i];
        if (Interaction->bNativeEvents && Interaction->bActive && Interaction->NativeKeyEvent(Key, Action, Delta))
            return 1;
    }
    for (INT i = 0; i < Client->Viewports.Num(); i++)
    {
        if (eventProcess_KeyEvent(Client->Viewports[i]->LocalInteractions, Key, Action, Delta))
            return 1;
    }
    return 0;
}

void UInteractionMaster::MasterProcessTick(FLOAT DeltaTime)
{
    eventProcess_Tick(GlobalInteractions, DeltaTime);
    for (INT i = 0; i < GlobalInteractions.Num(); i++)
    {
        UInteraction* Interaction = GlobalInteractions[i];
        if (Interaction->bNativeEvents && Interaction->bRequiresTick)
            Interaction->NativeTick(DeltaTime);
    }
    for (INT i = 0; i < Client->Viewports.Num(); i++)
        eventProcess_Tick(Client->Viewports[i]->LocalInteractions, DeltaTime);
}

void UInteractionMaster::MasterProcessPreRender(UCanvas* Canvas)
{
    for (INT i = 0; i < Client->Viewports.Num(); i++)
        eventProcess_PreRender(Client->Viewports[i]->LocalInteractions, Canvas);
    for (INT i = 0; i < GlobalInteractions.Num(); i++)
    {
        UInteraction* Interaction = GlobalInteractions[i];
        if (Interaction->bNativeEvents && Interaction->bVisible)
            Interaction->NativePreRender(Canvas);
    }
    eventProcess_PreRender(GlobalInteractions, Canvas);
}

void UInteractionMaster::MasterProcessPostRender(UCanvas* Canvas)
{
    for (INT i = 0; i < Client->Viewports.Num(); i++)
        eventProcess_PostRender(Client->Viewports[i]->LocalInteractions, Canvas);
    for (INT i = 0; i < GlobalInteractions.Num(); i++)
    {
        UInteraction* Interaction = GlobalInteractions[i];
        if (Interaction->bNativeEvents && Interaction->bVisible)
            Interaction->NativePostRender(Canvas);
    }
    eventProcess_PostRender(GlobalInteractions, Canvas);
}

void UInteractionMaster::MasterProcessMessage(const FString& Msg, FLOAT MsgLife)
{
    eventProcess_Message(Msg, MsgLife, GlobalInteractions);
    for (INT i = 0; i < Client->Viewports.Num(); i++)
        eventProcess_Message(Msg, MsgLife, Client->Viewports[i]->LocalInteractions);
    for (INT i = 0; i < GlobalInteractions.Num(); i++)
    {
        if (GlobalInteractions[i]->bNativeEvents)
            GlobalInteractions[i]->NativeMessage(Msg, MsgLife);
    }
}

// 0x000c9ab1. runs a command through the first viewport.
UBOOL UInteractionMaster::ConsoleCommand(const TCHAR* Cmd, FOutputDevice& Ar)
{
    if (Client && Client->Viewports.Num())
        return Client->Viewports[0]->Exec(Cmd, Ar);
    return 0;
}

// 0x000cabea
void UInteraction::execConsoleCommand(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(S);
    P_FINISH;
    if (!Master)
    {
        GWarn->Logf(TEXT("Attempt to execute a console command through an Interaction that is without a master"));
        return;
    }
    // the output goes to the owning viewport, or the master's first one
    UPlayer* Player = ViewportOwner ? ViewportOwner : Master->Client->Viewports[0];
    *(UBOOL*)Result = Master->ConsoleCommand(*S, *Player);
}

// 0x000c9de2. the first viewport travels on its next tick, without items.
void UInteractionMaster::execTravel(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(URL);
    P_FINISH;
    if (Client && Client->Viewports.Num())
    {
        Client->Viewports[0]->TravelURL = URL;
        Client->Viewports[0]->TravelType = 0;
        Client->Viewports[0]->bTravelItems = 0;
    }
}

// 0x000ea153
void AGameInfo::execGetNetworkNumber(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(FString*)Result = XLevel->NetDriver ? XLevel->NetDriver->LowLevelGetNetworkNumber() : FString(TEXT(""));
}

// ---------------------------------------------------------------------------------------------- platform settings

// 0x000ff04c
void APlayerController::execGetVSyncEnabled(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(DWORD*)Result = GEngine->GRenDev->VSyncEnabled();
}

// 0x000ff084
void APlayerController::execEnableVSync(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(bEnable);
    P_FINISH;
    GEngine->GRenDev->EnableVSync(bEnable != 0);
}

// 0x000ff0e1. true when the renderer supports the level itself.
void APlayerController::execSupportsFSAALevel(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Level);
    P_FINISH;
    *(DWORD*)Result = GEngine->GRenDev->DoesSupportFSAA(Level) == Level;
}

// 0x000e0cd8
void APlayerController::execSaveRenderDeviceConfig(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    GEngine->GRenDev->SaveConfig();
}

// 0x000e0a64
void APlayerController::execSavePlayerInputConfig(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    PlayerInput->SaveConfig();
}

// 0x000ff1d2. in 16 KB blocks.
void APlayerController::execGetSaveGameDiscBlocksRequired(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(INT*)Result = static_cast<INT>(static_cast<SQWORD>(GEngine->Client->GetSaveGameDiscSpaceRequired()) / 0x4000);
}

// 0x000ff218
void APlayerController::execGetProfileDiscBlocksRequired(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(INT*)Result = static_cast<INT>(static_cast<SQWORD>(GEngine->Client->GetProfileDiscSpaceRequired()) / 0x4000);
}

// 0x000ff25e
void APlayerController::execGetXboxLiveDiscBlocksRequired(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(INT*)Result = static_cast<INT>(static_cast<SQWORD>(GEngine->Client->GetXboxLiveDiscSpaceRequired()) / 0x4000);
}

// 0x000e5116
void APlayerController::execReleaseAllButtons(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (GEngine && GEngine->Client)
        GEngine->Client->ReleaseAllPadButtons();
}

// 0x000ff2fc
void APlayerController::execIsMoviePlaying(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    UEngine* Engine = XLevel->Engine;
    if (Engine && Engine->Client)
        *(DWORD*)Result = Engine->Client->IsMoviePlaying() & 0xff;
}

// 0x000e0a9e
void APlayerController::execDisassociateViewportPads(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    UViewport* Viewport = Cast<UViewport>(Player);
    if (Viewport)
        ((UClient*)Viewport->GetOuter())->DisassociateViewportPads();
}

// 0x000ffce4. with one viewport the global rumble setting counts, else this player's.
void APlayerController::execGetRumble(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(DWORD*)Result = GEngine->Client->Viewports.Num() != 1 ? bRumbleActive : bGlobalRumbleActive;
}

// 0x000e09b4
void APlayerController::execLeaveVoiceChat(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    UAudioSubsystem* Audio = XLevel->Engine->Audio;
    if (Audio)
        Audio->LeaveVoiceChat();
}

// ---------------------------------------------------------------------------------------------- console menus

// the console's loading menu lives in the entry level
static void DestroyLoadingMenu(UConsole* Console)
{
    if (!Console->LoadingMenu)
        return;
    ULevel* Entry = ((UGameEngine*)GEngine)->GEntry;
    Entry->DestroyActor(Console->LoadingMenu, 0);
    Entry->Tick(LEVELTICK_All, 0.f);
    Console->LoadingMenu = NULL;
}

// 0x000ca62c
void UConsole::execCreateLoadingMenu(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UClass, MenuClass);
    P_FINISH;
    ULevel* Entry = ((UGameEngine*)GEngine)->GEntry;
    DestroyLoadingMenu(this);
    LoadingMenu = (AMenu*)Entry->SpawnActor(MenuClass, NAME_None, FVector(0.f, 0.f, 0.f), FRotator(0, 0, 0), NULL, 0, 0, NULL, NULL);
}

// 0x000ca56b
void UConsole::execDestroyLoadingMenu(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    DestroyLoadingMenu(this);
}

// 0x000ca5cf
void UConsole::execCleanupMenus(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    UGameEngine* GameEngine = (UGameEngine*)GEngine;
    if (GameEngine->GEntry)
        GameEngine->GEntry->CleanupDestroyed(1);
    if (GameEngine->GLevel != GameEngine->GEntry)
        GameEngine->GLevel->CleanupDestroyed(1);
}

// 0x00240c94, shared with the other empty natives
void UConsole::execPauseLevelMusic(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
}

void UConsole::execResumeLevelMusic(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
}

// ---------------------------------------------------------------------------------------------- save games

// 0x000ea9ce
void APlayerController::execDeleteSaveGame(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(SaveName);
    P_FINISH;
    GEngine->Client->DeleteSaveAndContainer(SaveName);
}

// 0x000eaa3f
void APlayerController::execSaveGameExists(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(SaveName);
    P_FINISH;
    FString Container;
    *(DWORD*)Result = GEngine->Client->GetSaveContainer(SaveName, Container) != 0;
}

// 0x000e916a
void APlayerController::execChangeVoiceChatter(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FXboxAddr, xbAddr);
    P_GET_INT(Handle);
    P_GET_INT(VoiceChannels);
    P_GET_UBOOL(bAdd);
    P_FINISH;
    if (XLevel->Engine->Audio)
        XLevel->Engine->Audio->ChangeVoiceChatter(xbAddr, Handle, VoiceChannels, bAdd);
}

// 0x000c84de
void UMovie::execPlay(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Filename);
    P_GET_UBOOL(UseSound);
    P_GET_UBOOL(LoopMovie);
    P_GET_INT_OPTX(FrameRate, 30);
    P_FINISH;
    delete FMovie;
    FMovie = nullptr;

    const FString Extension = Filename.Right(4).Caps();
    INT Codec = 4;
    if (Extension == TEXT(".BIK"))
        Codec = 0;
    else if (Extension == TEXT(".ROQ"))
        Codec = 1;
    else if (Extension == TEXT(".XMV"))
    {
        // port: as the pc's 0x1046ce60. the xbox played .xmv as codec 2 and shipped its .avi movies as .xmv; the pc
        // ships them as .avi, or .mpg when there is no .avi, and plays both as codec 3
        Filename = Filename.Left(Filename.Len() - 4) + TEXT(".avi");
        FString Path(appBaseDir());
        Path *= TEXT("..\\Movies\\");
        if (GFileManager->FileSize(*(Path + Filename)) < 1)
            Filename = Filename.Left(Filename.Len() - 4) + TEXT(".mpg");
        Codec = 3;
    }
    else if (Extension == TEXT(".AVI"))
        Codec = 3;

    if (GEngine->GRenDev)
    {
        FString Path(appBaseDir());
        Path *= TEXT("..\\Movies\\");
        Path += Filename;
        FMovie = GEngine->GRenDev->GetNewMovie(Codec, Path, UseSound, FrameRate, 0);
    }
    if (FMovie)
        FMovie->Play(LoopMovie);
}

// 0x0007a931. forgets expired render infos while it is here, then adds this projector's.
void AProjector::execAttachActor(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, Actor);
    P_FINISH;
    if (!RenderInfo || !Actor)
        return;
    const FLOAT TimeSeconds = Level->TimeSeconds;
    for (INT i = 0; i < Actor->Projectors.Num(); i++)
    {
        FProjectorRenderInfo* Info = Actor->Projectors[i];
        UClient* Client = UTexture::__Client;
        const UBOOL bDisabled = !Client->Decals || !Client->Projectors || !Client->Engine->GRenDev->Unknown4C;
        if (Info->Expires != 0.0 && (bDisabled || static_cast<FLOAT>(Info->Expires) <= TimeSeconds
            || (Info->Unknown8 != 0.0 && TimeSeconds - static_cast<FLOAT>(Info->Unknown8) > 1.f)))
        {
            if (--Info->ReferenceCount == 0)
                delete Info;
            Actor->Projectors.Remove(i);
            i--;
        }
        else
        {
            Info->Unknown8 = TimeSeconds;
        }
    }
    RenderInfo->ReferenceCount++;
    Actor->Projectors.AddUniqueItem(RenderInfo);
}

// 0x0007a062
void AProjector::execDetachActor(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, Actor);
    P_FINISH;
    if (!RenderInfo || !Actor)
        return;
    INT Index = INDEX_NONE;
    for (INT i = 0; i < Actor->Projectors.Num() && Index == INDEX_NONE; i++)
        if (Actor->Projectors[i] == RenderInfo)
            Index = i;
    if (Index != INDEX_NONE)
    {
        if (--RenderInfo->ReferenceCount == 0)
            delete RenderInfo;
        Actor->Projectors.Remove(Index);
    }
}

// 16 bytes as 32 hex digits (0x000c4335, 0x0009c483)
static FString DigestToString(const BYTE* Digest)
{
    FString Result;
    for (INT i = 0; i < 16; i++)
        Result += FString::Printf(TEXT("%02x"), Digest[i]);
    return Result;
}

// 0x000fac28
void ASecurity::execNativePerform(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(SecType);
    P_GET_STR(Param1);
    P_GET_STR(Param2);
    P_FINISH;
    if (SecType == 0)
    {
        for (INT i = 0; i < GObjLoaders.Num(); i++)
        {
            if (!appStricmp(GObjLoaders[i]->LinkerRoot->GetName(), *Param1))
            {
                eventServerCallback(SecType, GObjLoaders[i]->QuickMD5()); // pc: core's ULinker::QuickMD5
                return;
            }
        }
        eventServerCallback(255, TEXT("Package Not Loaded"));
    }
    else if (SecType == 1)
    {
        const FString FullName = FString::Printf(TEXT("function %s"), *Param1);
        for (INT i = 0; i < GObjObjects.Num(); i++)
        {
            UFunction* Function = Cast<UFunction>(GObjObjects[i]);
            if (Function && !appStricmp(Function->GetFullName(), *FullName))
            {
                eventServerCallback(SecType, Function->FunctionMD5()); // pc: core's UStruct::FunctionMD5
                return;
            }
        }
        eventServerCallback(255, TEXT("Function Not Found"));
    }
    else if (SecType == 2)
    {
        FArchive* Reader = GFileManager->CreateFileReader(*Param1, 0);
        if (!Reader)
        {
            eventServerCallback(255, TEXT("File was not found"));
            return;
        }
        BYTE* Buffer = static_cast<BYTE*>(appMalloc(0x7fff));
        FMD5Context Context;
        appMD5Init(&Context);
        while (Reader->Tell() < Reader->TotalSize())
        {
            const INT Count = Min(Reader->TotalSize() - Reader->Tell(), 0x7fff);
            Reader->Serialize(Buffer, Count);
            appMD5Update(&Context, Buffer, Count);
        }
        BYTE Digest[16];
        appMD5Final(Digest, &Context);
        eventServerCallback(SecType, DigestToString(Digest));
        appFree(Buffer);
        delete Reader;
    }
    else if (SecType == 3)
    {
        FString Packages;
        for (INT i = 0; i < GObjLoaders.Num(); i++)
        {
            Packages += GObjLoaders[i]->LinkerRoot->GetName();
            if (i < GObjLoaders.Num() - 1)
                Packages += TEXT("|");
        }
        eventServerCallback(SecType, Packages);
    }
}

typedef TArray<FString> FStringList;

// 0x000eb1b8
void APlayerController::execGetSaveGames(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Prefix);
    P_GET_REF(FStringList, SaveGames, FStringList());
    P_GET_REF(FStringList, DateTime, FStringList());
    P_FINISH;
    TArray<FString> Containers;
    GEngine->Client->GetSavesAndContainers(Prefix, *SaveGames, Containers);
    for (INT i = 0; i < SaveGames->Num(); i++)
    {
        FString Path = GSys->SavePath;
        Path *= *Containers[i];
        Path *= *(*SaveGames)[i];
        Path += TEXT(".cts");
        const QWORD Time = GFileManager->GetFileTime(*Path);
        if (!Time)
        {
            DateTime->AddItem(FString::Printf(TEXT("XX-XX-XXXX XX:XX:XX")));
            continue;
        }
        INT Year, Month, DayOfWeek, Day, Hour, Min, Sec, MSec;
        appFileTimeToLocal(Time, Year, Month, DayOfWeek, Day, Hour, Min, Sec, MSec);
        DateTime->AddItem(FString::Printf(TEXT("%02i-%02i-%04i %02i:%02i:%02i"), Day, Month, Year, Hour, Min, Sec));
    }
}

// 0x000eaacf
void APlayerController::execCompareSaveGameTimes(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Save1);
    P_GET_STR(Save2);
    P_FINISH;
    FString Container1, Container2;
    GEngine->Client->GetSaveContainer(Save1, Container1);
    GEngine->Client->GetSaveContainer(Save2, Container2);
    const FString Saved = GFileManager->GetDefaultDirectory();
    GFileManager->SetDefaultDirectory(*GSys->SavePath);
    Container1 *= *Save1;
    Container1 += TEXT(".cts");
    const QWORD Time1 = GFileManager->GetFileTime(*Container1);
    Container2 *= *Save2;
    Container2 += TEXT(".cts");
    const QWORD Time2 = GFileManager->GetFileTime(*Container2);
    GFileManager->SetDefaultDirectory(*Saved);
    *(INT*)Result = Time1 == Time2 ? 0 : (Time1 < Time2 ? -1 : 1);
}

// 0x000eada7
void APlayerController::execGetMostRecentSaveGame(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Prefix);
    P_GET_REF(FString, SaveGame, FString());
    P_FINISH;
    TArray<FString> Saves, Containers;
    GEngine->Client->GetSavesAndContainers(Prefix, Saves, Containers);
    QWORD Best = 1;
    *SaveGame = TEXT("");
    for (INT i = 0; i < Saves.Num(); i++)
    {
        const FString Saved = GFileManager->GetDefaultDirectory();
        GFileManager->SetDefaultDirectory(*GSys->SavePath);
        FString Path = Containers[i];
        Path *= *Saves[i];
        Path += TEXT(".cts");
        const QWORD Time = GFileManager->GetFileTime(*Path);
        GFileManager->SetDefaultDirectory(*Saved);
        if (Best < Time)
        {
            Best = Time;
            *SaveGame = Saves[i];
        }
    }
}

// 0x000eb003
void APlayerController::execVerifySaveGame(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(SaveName);
    P_FINISH;
    *(DWORD*)Result = GEngine->Client->VerifySave(SaveName) != 0;
}

// 0x00101619. free space on the user drive, in 16 KB blocks.
void APlayerController::execGetFreeDiscBlocks(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(INT*)Result = static_cast<INT>(static_cast<SQWORD>(GEngine->Client->GetFreeDiscSpace(FString(TEXT("U:")))) / 0x4000);
}

// pc's GForceFeedbackAvailable. never set on the xbox.
static UBOOL GForceFeedbackAvailable = 0; // 0x004db4e8

// 0x0019d542. pc's InitForceFeedback and ExitForceFeedback share this; the xbox has no force feedback device.
static void ExitForceFeedback()
{
    GForceFeedbackAvailable = 0;
}

// 0x000e8680. the xbox plays no feedback effect; CopyToClipboard shares this body.
void AActor::execPlayFeedbackEffect(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(EffectName);
    P_FINISH;
}

// 0x000e86e8
void AActor::execStopFeedbackEffect(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR_OPTX(EffectName, TEXT("@#$%!"));
    P_FINISH;
    // the pc stops the named effect, or every effect for the default; the xbox has neither
}

// 0x000e9c66
void AActor::execForceFeedbackSupported(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL_OPTX(Enable, 1);
    P_FINISH;
    if (Enable)
    {
        UEngine* Engine = NULL;
        for (INT i = 0; i < GObjObjects.Num() && !Engine; i++)
            Engine = Cast<UEngine>(GObjObjects[i]);
        if (Engine && Engine->Client && Engine->Client->Viewports.Num())
            Engine->Client->Viewports[0]->GetWindow();
    }
    ExitForceFeedback();
    *(DWORD*)Result = GForceFeedbackAvailable;
}

// pc (engine 0x104e8e30): copies the text to the system clipboard. the xbox's (0x000e8680) does nothing.
void APlayerController::execCopyToClipboard(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Text);
    P_FINISH;
    appClipboardCopy(*Text);
}

// pc (engine 0x104e8f10): the system clipboard's text. the xbox's (0x000e9e06) is always empty.
void APlayerController::execPasteFromClipboard(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Unused);
    P_FINISH;
    *(FString*)Result = appClipboardPaste();
}

// 0x000ff2a4
void APlayerController::execResetKeyboard(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    UViewport* Viewport = Cast<UViewport>(Player);
    if (Viewport && Viewport->Input)
        Viewport->Input->GetClass()->ResetConfig();
}

// 0x0002da50
void APlayerController::execX_ClientValidate(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Challenge);
    P_FINISH;
    eventServerValidationResponse(GetCDKeyResponse(*Challenge));
}

// 0x0002dab1
void APlayerController::execX_ServerValidationResponse(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Response);
    P_FINISH;
    UNetConnection* Conn = Cast<UNetConnection>(Player);
    if (Conn)
        Conn->CDKeyResponse = Response;
}

// 0x000e9f97
void APlayerController::execGetCurrentProfileName(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(FString*)Result = GProfileManager->GetCurrentProfileName();
}

// 0x000e9fde
void APlayerController::execGetGlobalSettingsSaveName(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(FString*)Result = GGlobalSettingsSaveName;
}

// 0x000fdfac
void APlayerController::execIsFullscreen(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(DWORD*)Result = GEngine->Client->Viewports[0]->IsFullscreen();
}

// 0x000e0c7e. the viewport's client keeps the video settings.
void APlayerController::execSaveClientConfig(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    UViewport* Viewport = Cast<UViewport>(Player);
    if (Viewport)
        Viewport->GetOuter()->SaveConfig();
}

// 0x000e0b9f
void APlayerController::execIgnoringViewportInput(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    UViewport* Viewport = Cast<UViewport>(Player);
    *(DWORD*)Result = Viewport ? Viewport->IgnoringInput() : 0;
}

// 0x000e09f2. only a single player saves the bindings.
void APlayerController::execSaveInputConfig(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    UViewport* Viewport = Cast<UViewport>(Player);
    if (XLevel->Engine->Client->Viewports.Num() <= 1)
        Viewport->Input->SaveConfig();
}

// 0x000e0c02
void APlayerController::execIgnoreViewportInput(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(bIgnore);
    P_FINISH;
    UViewport* Viewport = Cast<UViewport>(Player);
    if (Viewport)
        Viewport->IgnoreInput(bIgnore != 0);
}

// 0x000fdf2e. 0 to 1 maps to a gamma of 0.5 to 2.5.
void APlayerController::execSetNormalizedGamma(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(Gamma);
    P_FINISH;
    GEngine->Client->Gamma = Gamma * 2.f + 0.5f;
    GEngine->Client->UpdateGamma();
}

// 0x000ffc65
void APlayerController::execSetRumble(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(bRumble);
    P_FINISH;
    if (GEngine->Client->Viewports.Num() == 1)
        bGlobalRumbleActive = bRumble;
    bRumbleActive = bRumble;
}

// 0x000ffd30. with one viewport the client checks the pad; with more, the pad's own viewport does.
void APlayerController::execControllerAttached(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Pad);
    P_FINISH;
    UClient* Client = GEngine->Client;
    const INT Num = Client->Viewports.Num();
    if (Num < 2)
    {
        *(DWORD*)Result = static_cast<BYTE>(Client->CheckPad(static_cast<BYTE>(Pad)));
    }
    else if (Pad >= Num)
    {
        *(DWORD*)Result = 0;
    }
    else
    {
        *(DWORD*)Result = Client->Viewports[Pad]->CheckPad();
    }
}

// 0x000e0af2
void APlayerController::execIgnoreOtherViewportInput(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(bIgnore);
    P_FINISH;
    UClient* Client = GEngine->Client;
    for (INT i = 0; i < Client->Viewports.Num(); i++)
    {
        UViewport* Viewport = Client->Viewports[i];
        if (Viewport != Cast<UViewport>(Player))
            Viewport->IgnoreInput(bIgnore != 0);
    }
}

// 0x000e5db4
void APlayerController::execGetAllButtonMappings(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Command);
    P_GET_STRUCT_REF(TArray<INT>, Keys);
    P_FINISH;
    UViewport* Viewport = Cast<UViewport>(Player);
    UBOOL Found = 0;
    if (Command.Len())
        Found = Viewport->Input->FindKeysForBinding(*Command, *Keys);
    *(DWORD*)Result = static_cast<BYTE>(Found);
}

// 0x000ea00e. binds the key, and clears the command from the other keys when asked.
void APlayerController::execChangeKeyBinding(FFrame& Stack, RESULT_DECL)
{
    P_GET_BYTE(Key);
    P_GET_STR(Command);
    P_GET_UBOOL(bClearOthers);
    P_FINISH;
    const UBOOL bSplitScreen = XLevel->Engine->Client->Viewports.Num() > 1;
    UInput* Input = Cast<UViewport>(Player)->Input;
    if (Key)
        Input->Bindings[Key] = Command;
    if (bClearOthers)
    {
        for (INT i = 0; i < 255; i++)
        {
            if (Input->Bindings[i] == Command && i != Key)
                Input->Bindings[i] = TEXT("");
        }
    }
    if (!bSplitScreen)
        Input->SaveConfig();
    *(DWORD*)Result = Key != 0;
}

// 0x00101432
void APlayerController::execUseControllerConfig(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(ConfigName);
    P_FINISH;
    UViewport* Viewport = Cast<UViewport>(Player);
    if (Viewport->Input)
        Viewport->Input->LoadConfig(1, NULL, *ConfigName);
}

// 0x000e5eb8
void APlayerController::execGetPadInput(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Pad);
    P_GET_STRUCT_REF(TArray<BYTE>, Buttons);
    P_GET_STRUCT_REF(FVector, LeftStick);
    P_GET_STRUCT_REF(FVector, RightStick);
    P_FINISH;
    UViewport* Viewport = Cast<UViewport>(Player);
    if (Viewport)
        static_cast<UClient*>(Viewport->GetOuter())->GetPadState(static_cast<BYTE>(Pad), *Buttons, *LeftStick, *RightStick);
}

// 0x000e9d09
void APlayerController::execGetPlayerNetworkAddress(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    UNetConnection* Conn = Cast<UNetConnection>(Player);
    if (Conn)
        *(FString*)Result = Conn->LowLevelGetRemoteAddress();
    else
        *(FString*)Result = TEXT("");
}

// 0x000e9d93
void APlayerController::execGetServerNetworkAddress(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (XLevel && XLevel->NetDriver && XLevel->NetDriver->ServerConnection)
        *(FString*)Result = XLevel->NetDriver->ServerConnection->LowLevelGetRemoteAddress();
    else
        *(FString*)Result = TEXT("");
}

// 0x00102999. split screen players share the flag.
void APlayerController::execPropagateBadCDKey(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (GEngine->Client->Viewports.Num() != 1)
        return;
    for (INT i = 0; i < GObjObjects.Num(); i++)
    {
        APlayerController* Other = Cast<APlayerController>(GObjObjects[i]);
        if (Other && Other != this)
            Other->bBadCDKey = bBadCDKey;
    }
}

// 0x00103375
void APlayerController::execPropagateMissingContent(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (GEngine->Client->Viewports.Num() != 1)
        return;
    for (INT i = 0; i < GObjObjects.Num(); i++)
    {
        APlayerController* Other = Cast<APlayerController>(GObjObjects[i]);
        if (Other && Other != this)
        {
            Other->bMissingContent = bMissingContent;
            Other->MissingContentName = MissingContentName;
        }
    }
}

// 0x00103a58
void APlayerController::execGetMissionStart(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(LevelName);
    P_FINISH;
    *(FString*)Result = Cast<UGameEngine>(XLevel->Engine)->eventGetLevelMissionStart(LevelName);
}

// 0x00103aef. the string parameter is not used.
void APlayerController::execGetNextLevel(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Index);
    P_GET_STRUCT_REF(FString, NextLevel);
    P_FINISH;
    *NextLevel = Cast<UGameEngine>(GEngine)->eventGetNextLevel(Index);
}

// 0x00103417. back to the entry level's front end menu.
void APlayerController::execExitLevel(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR_OPTX(Menu, TEXT("XInterfaceCTMenus.CTMenuMain"));
    P_FINISH;
    UGameEngine* GameEngine = Cast<UGameEngine>(XLevel->Engine);
    const FString URL = FString::Printf(TEXT("Entry.ctm?MENU=%s"), *Menu);
    GameEngine->SetClientTravel(GEngine->Client->Viewports[0], *URL, 0, 0);
    GameEngine->GEntry->GetLevelInfo()->NextURL = TEXT("");
}

// 0x00103088
void APlayerController::execGetCurrentDateTimeString(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT_REF(FString, Date);
    P_GET_STRUCT_REF(FString, Time);
    P_FINISH;
    INT Year, Month, DayOfWeek, Day, Hour, Min, Sec, MSec;
    appSystemTime(Year, Month, DayOfWeek, Day, Hour, Min, Sec, MSec);
    *Date = FString::Printf(TEXT("%02i-%02i-%04i"), Day, Month, Year);
    *Time = FString::Printf(TEXT("%02i.%02i.%02i"), Hour, Min, Sec);
}

// 0x001014c9
void APlayerController::execHaveAdequateDiscSpace(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(bSaveGame);
    P_GET_UBOOL(bProfile);
    P_GET_UBOOL(bXboxLive);
    P_GET_UBOOL(bSecondSaveGame);
    P_FINISH;
    UClient* Client = GEngine->Client;
    const SQWORD Free = static_cast<SQWORD>(Client->GetFreeDiscSpace(FString(TEXT("U:"))));
    SQWORD Needed = 0;
    if (bSaveGame)
    {
        Needed = static_cast<SQWORD>(Client->GetSaveGameDiscSpaceRequired());
        if (bSecondSaveGame)
            Needed += static_cast<SQWORD>(Client->GetSaveGameDiscSpaceRequired());
    }
    if (bProfile)
        Needed += static_cast<SQWORD>(Client->GetProfileDiscSpaceRequired());
    if (bXboxLive)
        Needed += static_cast<SQWORD>(Client->GetXboxLiveDiscSpaceRequired());
    *(DWORD*)Result = Free >= Needed;
}

// 0x001012ef
void APlayerController::execGetNewLoadingHint(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT_REF(FString, Title);
    P_GET_STRUCT_REF(FString, Text);
    P_GET_INT_REF(PicIndex);
    P_FINISH;
    Cast<UGameEngine>(GEngine)->GetNewLoadingHint(*Title, *Text, *PicIndex);
}

// 0x00101750
void APlayerController::execPlayMovie(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(bLoop);
    P_GET_UBOOL(bInterruptable);
    P_GET_UBOOL(bPauseMusic);
    P_GET_UBOOL(bPauseSound);
    P_GET_STR(MovieName);
    P_GET_UBOOL(bDisassociatePads);
    P_FINISH;
    if (XLevel->Engine)
        XLevel->Engine->PlayMovie(*MovieName, bLoop != 0, bInterruptable != 0, bPauseMusic != 0, bPauseSound != 0, bDisassociatePads != 0);
}

void APlayerController::ClientHearSound(AActor* Actor, USound* Sound, const FVector& Location, DWORD Flags)
{
    UAudioSubsystem* Audio = XLevel->Engine->Audio;
    if (!LocalPlayerController() || !Audio || !Sound)
        return;
    if (Actor && Actor->bDeleteMe)
        Actor = NULL;
    UViewport* Viewport = Cast<UViewport>(Player);
    INT ViewportIndex = INDEX_NONE;
    static_cast<UClient*>(Viewport->GetOuter())->Viewports.FindItem(Viewport, ViewportIndex);
    Audio->PlayUSound(Actor, Sound, Location, Flags, -1.f, ViewportIndex, 0.f);
}

// 0x0002be10
void APlayerController::execX_ClientHearSound(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, Actor);
    P_GET_OBJECT(USound, Sound);
    P_GET_STRUCT(FVector, Location);
    P_GET_INT(Flags);
    P_FINISH;
    ClientHearSound(Actor, Sound, Location, Flags);
}

// 0x001027d1. split screen players share the options.
void APlayerController::execPropagateSettings(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (GEngine->Client->Viewports.Num() != 1)
        return;
    for (INT i = 0; i < GObjObjects.Num(); i++)
    {
        APlayerController* Other = Cast<APlayerController>(GObjObjects[i]);
        if (!Other || Other == this)
            continue;
        if (Other->PlayerInput)
        {
            Other->PlayerInput->MouseSensitivity = PlayerInput->MouseSensitivity;
            Other->PlayerInput->bInvertLook = PlayerInput->bInvertLook;
            Other->PlayerInput->JoySensitivityUV = PlayerInput->JoySensitivityUV;
            Other->PlayerInput->JoySensitivityXY = PlayerInput->JoySensitivityXY;
        }
        if (Other->myHUD)
        {
            Other->myHUD->bShowSubtitles = myHUD->bShowSubtitles;
            Other->myHUD->bShowPromptText = myHUD->bShowPromptText;
        }
        Other->DifficultyDamageModifier = DifficultyDamageModifier;
        Other->DamageModifierEasy = DamageModifierEasy;
        Other->DamageModifierMedium = DamageModifierMedium;
        Other->DamageModifierHard = DamageModifierHard;
        Other->bVisor = bVisor;
        Other->bAutoPullManeuvers = bAutoPullManeuvers;
        Other->AimingHelp = AimingHelp;
        Other->bGlobalRumbleActive = bGlobalRumbleActive;
        Other->bRumbleActive = bRumbleActive;
    }
}

static void CallPawnHitEvent(APawn* Pawn, const TCHAR* Name, UClass* DamageType, const FVector& HitLocation)
{
    struct { UClass* DamageType; FVector HitLocation; } Parms = { DamageType, HitLocation };
    Pawn->ProcessEvent(Pawn->FindFunctionChecked(FName(Name, FNAME_Intrinsic)), &Parms);
}

// 0x000f2179
void APawn::UpdateMovementAnimation(FLOAT DeltaTime)
{
    if (Level->NetMode == 1)
        return;
    Mesh->MeshGetInstance(this);
    if (!Mesh->IsA(USkeletalMesh::StaticClass()))
        return;

    const auto StopChannel = [&](INT Channel)
    {
        FPlayAnim Anim;
        Anim.BlendAlpha = 1.f;
        Anim.Rate = 1.f;
        Anim.Frame = -1.f;
        Anim.Channel = Channel;
        PlayAnim(Anim);
    };

    if (bTearOff || bIncapacitated)
    {
        if (!bTearOff || bPlayedDeath)
        {
            if (bIncapacitated && Health <= 0.f && !bPlayedDeath)
                CallPawnHitEvent(this, TEXT("PlayIncapacitated"), HitDamageType, TakeHitLocation);
        }
        else
        {
            {
                struct { UClass* DamageType; FVector HitLocation; FName BoneName; } Parms = { HitDamageType, TakeHitLocation, FName(NAME_None) };
                ProcessEvent(FindFunctionChecked(FName(TEXT("PlayDying"), FNAME_Intrinsic)), &Parms);
            }
        }
        StopChannel(2);
        return;
    }

    UBOOL bChanged = 0;
    if (bIsCrouched != bWasCrouched || bIsWalking != bWasWalking)
    {
        bWasCrouched = bIsCrouched;
        bWasWalking = bIsWalking;
        bChanged = 1;
    }
    if ((OldPhysics == 2) != (Physics == 2) && Physics != 1)
    {
        if (bWasOnGround && Velocity.Z > 0.f)
            ProcessEvent(FindFunctionChecked(FName(TEXT("PlayJump"), FNAME_Intrinsic)), nullptr);
        else
            ProcessEvent(FindFunctionChecked(FName(TEXT("PlayFalling"), FNAME_Intrinsic)), nullptr);
    }
    if (Physics != OldPhysics && Physics != 2)
        bChanged = 1;
    else if (Acceleration.IsZero() != OldAcceleration.IsZero())
        bChanged = 1;
    if (bChanged)
        eventChangeAnimation();
    OldPhysics = Physics;
    bWasOnGround = Physics == 1;

    UBOOL bMoving = !Acceleration.IsZero() || Velocity.X * Velocity.X + Velocity.Y * Velocity.Y + Velocity.Z * Velocity.Z > 1.f;
    const UBOOL bAimTurned = UpdateAim(DeltaTime);

    if (Physics == 2 || Level->TimeSeconds < MovementBlendStartTime)
    {
        StopChannel(1);
    }
    else if (!bMoving)
    {
        if (!OldAcceleration.IsZero())
            eventChangeAnimation();
        StopChannel(2);
        if (Physics == 4)
        {
            if (bEnableTurn)
            {
                FRotator Delta(static_cast<SWORD>(DesiredRotation.Pitch - Rotation.Pitch), static_cast<SWORD>(DesiredRotation.Yaw - Rotation.Yaw), 0);
                if (!Delta.IsZero())
                {
                    // the yaw's rate limits both
                    const INT MaxStep = static_cast<INT>(RotationRate.Yaw * DeltaTime);
                    FRotator NewRotation = Rotation;
                    NewRotation.Pitch += Clamp(Delta.Pitch, -MaxStep, MaxStep);
                    NewRotation.Yaw += Clamp(Delta.Yaw, -MaxStep, MaxStep);
                    SetRotation(NewRotation);
                }
            }
        }
        // xbox vtable slot 0xe0: turns only while no root motion moves the pawn
        else if (bEnableTurn && !MeshInstance->GetMoveCoords(nullptr, 0))
        {
            INT Delta = static_cast<SWORD>(DesiredRotation.Yaw - Rotation.Yaw);
            const INT Limit = static_cast<INT>(MaxAimYaw * 145.63555908203125f);
            UBOOL bDone = 0;
            if (Limit < Abs(Delta))
            {
                static FName NAME_Turn180Right(TEXT("Turn180Right"), FNAME_Intrinsic);
                static FName NAME_Turn180Left(TEXT("Turn180Left"), FNAME_Intrinsic);
                FName TurnAnim;
                if (bHas180Turns && !bIsCrouched && 0x8012 - Limit < Abs(Delta))
                    TurnAnim = Delta > 0 ? NAME_Turn180Right : NAME_Turn180Left;
                else
                    TurnAnim = Delta > 0 ? TurnRightAnim : TurnLeftAnim;
                const FMeshAnimSeq* Seq = Mesh->GetAnimNamed(TurnAnim, 0);
                if (Seq && Seq->NumFrames >= 2 && static_cast<const FSkelAnimSeq*>(Seq)->RootRotation.RotationAngle() * Seq->Rate != 0.f)
                {
                    FPlayAnim Anim;
                    Anim.Sequence = TurnAnim;
                    Anim.BlendAlpha = 1.f;
                    Anim.Rate = 1.f;
                    Anim.Frame = -1.f;
                    Anim.Channel = 1;
                    bDone = MeshInstance->PlayAnim(Anim);
                }
                if (!bDone && !bRotateToDesired)
                    Delta += Delta > 0 ? -Limit : Limit;
            }
            if (!bDone && Delta != 0 && (bRotateToDesired || !bAimTurned))
            {
                const INT MaxYaw = static_cast<INT>(RotationRate.Yaw * DeltaTime);
                FRotator NewRotation = Rotation;
                NewRotation.Yaw += Clamp(Delta, -MaxYaw, MaxYaw);
                SetRotation(NewRotation);
            }
        }
        OldAcceleration = Acceleration;
        return;
    }
    else
    {
        StopChannel(1);
        FVector Direction = Velocity.IsZero() ? Acceleration : Velocity;
        const FLOAT SizeSquared = Direction.X * Direction.X + Direction.Y * Direction.Y + Direction.Z * Direction.Z;
        if (SizeSquared != 0.f)
            Direction = Direction * (1.f / appSqrt(SizeSquared));

        // 0 forward, 1 backward, 2 left, 3 right, 4 up, 5 down
        INT Dir = 0;
        // against the way it means to face, not the way it faces now
        const FVector Facing = DesiredRotation.Vector();
        const FLOAT Forward = Facing.X * Direction.X + Facing.Y * Direction.Y + Facing.Z * Direction.Z;
        if (!bEnableTurn || bEnableAim)
        {
            if (Forward < -0.5f)
            {
                Dir = 1;
            }
            else if (Forward <= 0.5f)
            {
                const FLOAT Side = Facing.Y * Direction.X - Facing.X * Direction.Y;
                if (Side > 0.5f)
                    Dir = 2;
                else if (Side < -0.5f)
                    Dir = 3;
                else
                    Dir = Direction.Z > 0.f ? 4 : 5;
            }
        }

        if (bEnableTurn && !MeshInstance->GetMoveCoords(nullptr, 0))
        {
            INT Pitch;
            INT Yaw;
            INT Roll;
            if (!bRotateToDesired && Physics != 4 && Level->NetMode == 0)
            {
                const FRotator ToDirection = Direction.Rotation();
                Pitch = static_cast<SWORD>(ToDirection.Pitch);
                Yaw = static_cast<SWORD>(ToDirection.Yaw);
                Roll = static_cast<SWORD>(ToDirection.Roll);
                if (Dir == 1)
                    Yaw = static_cast<SWORD>(Yaw - 0x8000);
            }
            else
            {
                Yaw = static_cast<SWORD>(DesiredRotation.Yaw);
                Pitch = static_cast<SWORD>(DesiredRotation.Pitch);
                Roll = Physics == 4 ? static_cast<SWORD>(static_cast<SWORD>(Yaw - Rotation.Yaw) * FlyingRollMult)
                    : static_cast<SWORD>(DesiredRotation.Roll);
            }
            const INT DeltaRoll = static_cast<SWORD>(Roll - Rotation.Roll);
            const INT DeltaPitch = static_cast<SWORD>(Pitch - Rotation.Pitch);
            INT DeltaYaw = static_cast<SWORD>(Yaw - Rotation.Yaw);
            if (bEnableAim)
            {
                const INT Reverse = static_cast<SWORD>(Rotation.Yaw - DesiredRotation.Yaw - 0x8000);
                if ((Reverse + DeltaYaw) * Reverse < 0)
                    DeltaYaw += DeltaYaw < 0 ? 0x10000 : -0x10000;
            }
            const INT MaxYaw = static_cast<INT>(static_cast<FLOAT>(RotationRate.Yaw << 1) * DeltaTime);
            const INT MaxPitch = static_cast<INT>(static_cast<FLOAT>(RotationRate.Pitch << 1) * DeltaTime);
            const INT MaxRoll = static_cast<INT>(static_cast<FLOAT>(RotationRate.Roll << 1) * DeltaTime);
            const INT StepYaw = Clamp(DeltaYaw, -MaxYaw, MaxYaw);
            const INT StepPitch = Clamp(DeltaPitch, -MaxPitch, MaxPitch);
            const INT StepRoll = Clamp(DeltaRoll, -MaxRoll, MaxRoll);
            if (Physics == 4)
            {
                if (StepYaw != 0 || StepPitch != 0 || StepRoll != 0)
                    SetRotation(FRotator(Rotation.Pitch + StepPitch, Rotation.Yaw + StepYaw, Rotation.Roll + StepRoll));
            }
            else if (StepYaw != 0)
            {
                SetRotation(FRotator(Rotation.Pitch, Rotation.Yaw + StepYaw, Rotation.Roll));
            }
        }

        FName AnimName = MovementAnim;
        if (Physics == 4 && bCanFly)
        {
            static const TCHAR* const FlyNames[6] = {TEXT("FlyForward"), TEXT("FlyBackward"), TEXT("FlyLeft"), TEXT("FlyRight"), TEXT("FlyUp"), TEXT("FlyDown")};
            AnimName = FName(bHasFullFlyAnims ? FlyNames[Dir] : FlyNames[0], FNAME_Add);
        }
        else if (Dir == 1)
        {
            FString BackwardName(*MovementAnim);
            const INT Found = BackwardName.InStr(TEXT("Forward"));
            if (Found >= 0)
                BackwardName = BackwardName.Left(Found) + TEXT("Backward") + BackwardName.Mid(Found + 7);
            const FName Backward(*BackwardName, FNAME_Add);
            if (Mesh->GetAnimNamed(Backward, 1))
                AnimName = Backward;
        }

        FLOAT Rate = 1.f;
        const FMeshAnimSeq* Seq = Mesh->GetAnimNamed(AnimName, 0);
        FLOAT GroundSpeed = 0.f;
        if (Seq && Seq->NumFrames >= 2)
            GroundSpeed = Seq->Rate / static_cast<FLOAT>(Seq->NumFrames - 1) * static_cast<const FSkelAnimSeq*>(Seq)->RootTranslation.Size();
        if (GroundSpeed > 0.f)
            Rate = Velocity.Size() / GroundSpeed;

        FPlayAnim Anim;
        Anim.Sequence = AnimName;
        Anim.bLoop = 1;
        Anim.BlendAlpha = 1.f;
        Anim.Rate = Rate;
        Anim.Frame = -1.f;
        Anim.Channel = 2;
        PlayAnim(Anim);
        OldAcceleration = Acceleration;
        return;
    }
    StopChannel(2);
    OldAcceleration = Acceleration;
}

UBOOL APawn::UpdateAim(FLOAT DeltaTime)
{
    static FName NAME_Aim(TEXT("Aim"), FNAME_Intrinsic);
    static FName NAME_AimStart(TEXT("AimStart"), FNAME_Intrinsic);
    USkeletalMeshInstance* Instance = Cast<USkeletalMeshInstance>(MeshInstance);
    if (!bEnableAim && !Instance)
        return 0;
    FBoneDirector Director(FDirectorBone::ByName(NAME_Aim), FBonePlace(bEnableAim ? DesiredRotation : Rotation), 2, FDirectorBone::ByName(NAME_AimStart),
        MaxAimYaw * 0.01745329238474369f, AimSpeed * DeltaTime);
    if (!Instance)
        return 0;
    const bool bPlaced = Instance->SetBonePlace(Director);
    return bEnableAim && bPlaced;
}

void APawn::TickSpecial(FLOAT DeltaSeconds)
{
    if (!bInterpolating && Mesh)
    {
        if (bPhysicsAnimUpdate)
            UpdateMovementAnimation(DeltaSeconds);
        else
            UpdateAim(DeltaSeconds);
    }
    if (Weapon && !Weapon->bDeleteMe)
    {
        const UBOOL bFirstPerson = IsLocallyControlled() && IsHumanControlled() && Controller->GetViewTarget() == this
            && !static_cast<APlayerController*>(Controller)->bBehindView;
        if (!bFirstPerson)
            XLevel->FarMoveActor(Weapon, Location, 0, 0, 1);
    }
    if (bUpdateEyeheight && IsProbing(FName(NAME_UpdateEyeHeight)))
    {
        struct { FLOAT DeltaTime; } Parms{DeltaSeconds};
        ProcessEvent(FindFunctionChecked(FName(NAME_UpdateEyeHeight)), &Parms);
    }
}

// 0x000f3015
void APawn::DrawTeamBeacon(FSceneNode* Node)
{
    if (!Node || !Node->Viewport)
        return;
    APlayerController* PC = Node->Viewport->Actor;
    if (!PC)
        return;

    UBOOL bTargeted = 0;
    UBOOL bTactical = 0;
    INT LocalTeam = -1;
    if (PC->Pawn && PC->Pawn->Squad && PC->Pawn->Squad->GetMemberIndex(this) >= 0)
    {
        if (PortInTacticalVisionMode(PC))
            bTactical = 1;
        else if (PC->Target == this)
            bTargeted = 1;
    }
    if (PC->PlayerReplicationInfo && PC->PlayerReplicationInfo->Team)
        LocalTeam = PC->PlayerReplicationInfo->Team->TeamIndex;
    if (!bTargeted && !bTactical && (LocalTeam < 0 || LocalTeam > 1))
        return;

    INT PawnTeam = -1;
    if (PlayerReplicationInfo && PlayerReplicationInfo->Team)
        PawnTeam = PlayerReplicationInfo->Team->TeamIndex;
    else if (!bTargeted && !bTactical)
        return;

    UTexture* Beacon = PC->TeamBeaconTexture;
    if (!bTargeted && !bTactical && !Beacon)
        return;

    const FMatrix& W2S = Node->WorldToScreen;
    const FLOAT Depth = Location.Z * W2S.M[2][2] + Location.Y * W2S.M[1][2] + Location.X * W2S.M[0][2] + W2S.M[3][2];
    if (Depth < 0.f || Depth > PC->TeamBeaconMaxDist)
        return;
    if (!bTargeted && !bTactical && PawnTeam != LocalTeam && Depth > PC->TeamBeaconPlayerInfoMaxDist)
        return;
    if (!PC->LineOfSightTo(this, 0))
        return;

    FPlane Color;
    FLOAT Alpha;
    if (bTargeted)
    {
        Color = FPlane(0.6431372761726379f, 0.7843137383460999f, 0.8156862854957581f, 0.8627451062202454f);
        Alpha = 0.8627451062202454f;
    }
    else if (bTactical)
    {
        const FLOAT Scale = 0.003921568859368563f;
        Color = FPlane(EnhancedVisionColor.R * Scale, EnhancedVisionColor.G * Scale, EnhancedVisionColor.B * Scale, EnhancedVisionColor.A * Scale);
        // faithful: 220, not 220 / 255
        Alpha = 220.f;
    }
    else
    {
        const FLOAT Scale = 0.003921568859368563f;
        const FColor& Team = PC->TeamBeaconTeamColors[PawnTeam];
        Color = FPlane(Team.R * Scale, Team.G * Scale, Team.B * Scale, Team.A * Scale);
        Alpha = Team.A * Scale;
    }

    const FLOAT InfoDist = PC->TeamBeaconPlayerInfoMaxDist;
    const FLOAT HeightScale = Clamp(1.f / InfoDist * 0.8500000238418579f * Depth + 0.8500000238418579f, 0.8500000238418579f, 1.850000023841858f);
    const FLOAT SideScale = Clamp(1.f - 1.f / InfoDist * Depth, 0.f, 1.f);
    const FVector Top(Location.X, Location.Y, Location.Z + CollisionHeight * HeightScale);
    FVector Camera = Node->WorldToCamera.TransformFVector(Top);
    Camera.X += CollisionRadius * SideScale;
    const FPlane Screen = Node->Project(Node->CameraToWorld.TransformFVector(Camera));

    UCanvas* Canvas = Node->Viewport->Canvas;
    FLOAT X = (Screen.X + 1.f) * Canvas->ClipX * 0.5f;
    FLOAT Y = (1.f - Screen.Y) * Canvas->ClipY * 0.5f;
    if (Beacon)
    {
        const FLOAT USize = static_cast<FLOAT>(Beacon->USize);
        const FLOAT VSize = static_cast<FLOAT>(Beacon->VSize);
        X -= USize * 0.125f;
        Y -= VSize * 0.125f;
        Canvas->Style = 9;
        Canvas->DrawTile(Beacon, X, Y, USize * 0.25f, VSize * 0.25f, 0.f, 0.f, USize, VSize, 0.f, FPlane(Color.X, Color.Y, Color.Z, Alpha), FPlane(0.f, 0.f, 0.f, 0.f));
    }
    if (!bTargeted && !bTactical && InfoDist <= Depth)
        return;

    struct { FString ReturnValue; } TextParms;
    if (bTargeted)
        ProcessEvent(FindFunctionChecked([]() { static const FName Name(TEXT("GetHudDescription"), FNAME_Add); return Name; }()), &TextParms);
    else if (bTactical)
        ProcessEvent(FindFunctionChecked([]() { static const FName Name(TEXT("GetHudNickname"), FNAME_Add); return Name; }()), &TextParms);
    else if (PlayerReplicationInfo)
        PlayerReplicationInfo->ProcessEvent(PlayerReplicationInfo->FindFunctionChecked([]() { static const FName Name(TEXT("GetPlayerName"), FNAME_Add); return Name; }()), &TextParms);
    FString Text = TextParms.ReturnValue;
    if (!bTargeted && !bTactical && PawnTeam == LocalTeam)
        Text += FString::Printf(TEXT(" (%d)"), static_cast<INT>(Health));

    INT XL = 0, YL = 0;
    Canvas->ClippedStrLen(Canvas->SmallFont, 1.f, 1.f, XL, YL, *Text);
    // port: the entry is zeroed in the array and filled there. a local one would start its FStringNoInit with
    // whatever was on the stack.
    FPlayerNameInfo& Info = PC->PlayerNameArray[PC->PlayerNameArray.AddZeroed()];
    Info.mInfo = Text;
    Info.mColor = FColor(FPlane(Color.X, Color.Y, Color.Z, Alpha));
    Info.mXPos = Beacon ? static_cast<FLOAT>(Beacon->USize) * 0.2750000059604645f + X : X;
    Info.mYPos = static_cast<FLOAT>(YL) * 0.25f + Y;
}

// 0x0008452b. karma setup mistakes the map check reports.
static void CheckKarmaErrors(AActor* Actor)
{
    AKConstraint* Constraint = Cast<AKConstraint>(Actor);
    if (Constraint && Constraint->KConstraintActor2 && !Constraint->KConstraintActor1)
        GWarn->MapCheck_Add(0, Actor, TEXT("Constraints to World must have second ConstraintActor as NULL."));
    if (Actor->Physics == 13 && !Actor->KParams && !Actor->IsA(AKConstraint::StaticClass()))
        GWarn->MapCheck_Add(0, Actor, TEXT("Actor using PHYS_Karma has no KParams."));
    if (Actor->Physics == 14 && !(Actor->KParams && Actor->KParams->IsA(UKarmaParamsSkel::StaticClass())))
        GWarn->MapCheck_Add(0, Actor, TEXT("Actor using PHYS_KarmaRagDoll has no KParams of type KarmaParamsSkel."));
}

// 0x001279f2
void AActor::CheckForErrors()
{
    AActor* Default = (AActor*)GetClass()->GetDefaultObject();
    if (Default->bStatic && !bStatic)
        GWarn->Logf(*FString::Printf(TEXT("%s bStatic false, but is bStatic by default - map will fail in netplay"), GetName()));
    if (Default->bNoDelete && !bNoDelete)
        GWarn->MapCheck_Add(1, this, *FString::Printf(TEXT("%s bNoDelete false, but is bNoDelete by default - map will fail in netplay"), GetName()));

    if (Event != NAME_None)
    {
        UBOOL bFound = 0;
        for (INT i = 0; i < XLevel->Actors.Num() && !bFound; i++)
        {
            AActor* Other = XLevel->Actors[i];
            bFound = Other && !Other->bDeleteMe && Other->Tag == Event;
        }
        if (!bFound)
            GWarn->Logf(TEXT("No Actor with Tag corresponding to this Actor's Event"));
    }

    if (AttachTag != NAME_None)
    {
        UBOOL bFound = 0;
        for (INT i = 0; i < XLevel->Actors.Num() && !bFound; i++)
        {
            AActor* Other = XLevel->Actors[i];
            bFound = Other && !Other->bDeleteMe && (Other->Tag == AttachTag || Other->GetFName() == AttachTag);
        }
        if (!bFound)
            GWarn->MapCheck_Add(0, this, TEXT("No Actor with Tag or Name corresponding to this Actor's AttachTag"));
    }

    if (GetClass()->ClassFlags & 0x200)
    {
        for (INT i = 0; i < XLevel->Actors.Num(); i++)
        {
            AActor* Other = XLevel->Actors[i];
            if (!Other || Other == this || (Other->Location - Location).SizeSquared() >= 1.f || Other->GetClass() != GetClass())
                continue;
            if (Rotation == Other->Rotation && Other->DrawType == DrawType && Other->DrawScale3D.X == DrawScale3D.X
                && Other->DrawScale3D.Y == DrawScale3D.Y && Other->DrawScale3D.Z == DrawScale3D.Z
                && (DrawType != 8 || StaticMesh == Other->StaticMesh))
            {
                GWarn->MapCheck_Add(1, this, *FString::Printf(TEXT("%s in same location as %s"), GetName(), Other->GetName()));
            }
        }
    }

    if (!bStatic && Mass == 0.f)
        GWarn->MapCheck_Add(1, this, *FString::Printf(TEXT("%s mass must be greater than zero!"), GetName()));
    if (DrawType == 8 && !StaticMesh)
        GWarn->MapCheck_Add(1, this, *FString::Printf(TEXT("%s : NULL static mesh reference (DT_StaticMesh)"), GetName()));
    if (DrawType == 1 && !Texture)
        GWarn->MapCheck_Add(1, this, *FString::Printf(TEXT("%s : NULL texture reference (DT_Sprite)"), GetName()));
    if (DrawType == 2 && !Mesh)
        GWarn->MapCheck_Add(1, this, *FString::Printf(TEXT("%s : NULL mesh reference (DT_Mesh)"), GetName()));
    if (DrawType == 11 && !AntiPortal)
        GWarn->MapCheck_Add(0, this, TEXT("This antiportal has no convex volume. Delete and rebuild the antiportal."));
    if (LightEffect == 3 || LightEffect == 2 || LightEffect == 1 || LightEffect == 7)
        GWarn->MapCheck_Add(1, this, *FString::Printf(TEXT("%s : Obsolete LightEffect"), GetName()));

    CheckKarmaErrors(this);
}

void ALevelInfo::CheckForErrors()
{
    if (!bPathsRebuilt)
        GWarn->MapCheck_Add(1, this, *FString::Printf(TEXT("Paths need to be rebuilt!")));
    if (Title.Len() == 0)
        GWarn->MapCheck_Add(1, this, *FString::Printf(TEXT("No title for this level!")));
}

// 0x00127f1e
void ANote::CheckForErrors()
{
    GWarn->MapCheck_Add(2, this, *Text);
    AActor::CheckForErrors();
}

// 0x0012791e. the level's builder brush, always the second actor.
static ABrush* LevelBuilderBrush(ULevel* Level)
{
    if (Level->Actors.Num() > 1 && Level->Actors[1] && Level->Actors[1]->Brush)
        return Cast<ABrush>(Level->Actors[1]);
    return nullptr;
}

// 0x00127f50
void ABrush::CheckForErrors()
{
    if (Brush && this != LevelBuilderBrush(XLevel) && !IsVolumeBrush())
    {
        for (INT i = 0; i < Brush->Polys->Polys.Num(); i++)
        {
            if (!Brush->Polys->Polys[i].Unknown40)
            {
                GWarn->MapCheck_Add(1, this, *FString::Printf(TEXT("%s : Brush has NULL material reference(s)"), GetName()));
                break;
            }
        }
    }
    AActor::CheckForErrors();
}

// 0x001281df
void ANavigationPoint::CheckForErrors()
{
    AActor::CheckForErrors();
    if (!((ALevelInfo*)XLevel->Actors[0])->bHasPathNodes)
        return;
    if (!PathList.Num() && !IsA(APerch::StaticClass()) && !IsA(AFlyPoint::StaticClass()))
        GWarn->MapCheck_Add(1, this, *FString::Printf(TEXT("No paths from %s"), GetName()));
    if (ExtraCost < 0)
    {
        GWarn->MapCheck_Add(0, this, TEXT("Extra Cost cannot be less than zero! Has been changed to zero."));
        ExtraCost = 0;
    }
}

// 0x001282a6
void APickup::CheckForErrors()
{
    AActor::CheckForErrors();
    ANavigationPoint* Anchor = GetAnchor();
    if (!Anchor)
    {
        if (bAddToNav)
            GWarn->MapCheck_Add(0, this, TEXT("Navigation point not built for this pickup!"));
        return;
    }

    FCheckResult Hit(1.f);
    XLevel->SingleLineCheck(Hit, this, Anchor->Location, Location, 0x286, FVector(0.f, 0.f, 0.f));
    if (!Hit.Actor)
    {
        XLevel->SingleLineCheck(Hit, this, Location, Anchor->Location, 0x286, FVector(2.f, 2.f, 2.f));
        if (!Hit.Actor)
            return;
    }
    GWarn->MapCheck_Add(0, this, TEXT("Pickup anchor embedded in collision geometry!"));
}

// 0x0010b7f5
void AActor::PostLoad()
{
    for (UClass* Cls = GetClass(); Cls; Cls = Cls->GetSuperClass())
    {
        if (Cls == AActivateItem::StaticClass())
        {
            SetFlags(RF_PerObjectLocalized);
            GetClass()->ClassFlags |= CLASS_Localized;
            break;
        }
    }

    Super::PostLoad();
    bSelected = 0;
    if (GetClass()->ClassFlags & CLASS_Localized)
        LoadLocalized();
    if (Brush)
        Brush->SetFlags(RF_Transactional);
    if (Brush && Brush->Polys)
        Brush->Polys->SetFlags(RF_Transactional);

    const FLOAT X = DrawScale3D.X * DrawScale;
    const FLOAT Y = DrawScale3D.Y * DrawScale;
    const FLOAT Z = DrawScale3D.Z * DrawScale;
    if (Abs(X) < 0.0001f && Abs(Y) < 0.0001f && Abs(Z) < 0.0001f)
    {
        GLog->Logf(TEXT("%s is has a scale of Zero! Fix Immediately."), GetFullName());
        // pc (engine 0x103c6f47): and in a message box when System.ini's [Warnings] DisplayZeroScaleWarning
        // is set (False as shipped). the pc first takes the game's first viewport out of fullscreen; the
        // port's message box shows over a fullscreen window, so that step is left out
        UBOOL Display = 0;
        GConfig->GetBool(TEXT("Warnings"), TEXT("DisplayZeroScaleWarning"), Display, TEXT("System.ini"));
        if (Display)
            appMsgf(0, TEXT("%s is has a scale of Zero! Fix Immediately."), GetFullName());
    }

    for (INT i = 0; i < Attached.Num(); i++)
    {
        if (!Attached[i] || Attached[i]->Base != this)
            Attached.Remove(i--, 1);
    }
    KInitActorKarma(this);
}

// 0x0010c127
void AActor::PostEditChange()
{
    Super::PostEditChange();
    for (INT i = 0; i < NavPts.Num(); i++)
    {
        if (!NavPts[i] && i < NavPtLocs.Num())
            NavPts.Remove(i--, 1);
    }
    for (INT i = 0; i < Attached.Num(); i++)
    {
        if (!Attached[i])
            Attached.Remove(i--, 1);
    }
    ClearRenderData();
}

// 0x0010ddf8
FString AActor::GetDescription() const
{
    FString Result;
    // an automatic name (the class's name and digits) stands alone (xbox 0x0009a96d, pc core's IsUselessName)
    if (GetClass()->IsUselessName(GetName()))
    {
        Result = GetName();
    }
    else
    {
        Result = GetClass()->GetName();
        if (GetFName() != NAME_None)
        {
            Result += TEXT(" Name=");
            Result += GetName();
        }
    }
    if (Tag != NAME_None && Tag != GetClass()->GetFName())
    {
        Result += TEXT(" Tag=");
        Result += *Tag;
    }
    if (Event != NAME_None)
    {
        Result += TEXT(" Event=");
        Result += *Event;
    }
    if (StaticMesh)
    {
        Result += TEXT(" Mesh=");
        Result += StaticMesh->GetName();
    }
    return Result;
}

// 0x00105668
void AActor::DebugOutputSelf(FOutputDevice& Ar)
{
    if (GetStateFrame() && GetStateFrame()->StateNode)
        Ar.Logf(TEXT("Unreal State: %s\n"), GetStateFrame()->StateNode->GetFullName());
}

// 0x00105644
void AActor::DebugOutput(FOutputDevice& Ar)
{
    DebugOutputSelf(Ar);
    if (SquadMarker)
        SquadMarker->DebugOutput(Ar);
}

void APawn::DebugOutput(FOutputDevice& Ar)
{
    AActor::DebugOutput(Ar);
    if (Controller)
        Controller->DebugOutput(Ar);
}

// 0x001092dc
void AActor::PreEditUndo()
{
    if (bCollideActors && XLevel && XLevel->Hash)
        XLevel->Hash->RemoveActor(this);
}

// 0x0010b937
static void ClearOctreeNodes(AActor* Actor)
{
    Actor->OctreeNodes.Empty();
}

// 0x0010bea4
void AActor::PostEditUndo()
{
    ClearOctreeNodes(this);
    if (bCollideActors && XLevel && XLevel->Hash)
        XLevel->Hash->AddActor(this);
}

// 0x0011b0f7. keeps the mover at the edited key; its base is rebuilt from where it now sits.
void AMover::PostEditChange()
{
    Super::PostEditChange();
    if (KeyNum > 0x16)
        KeyNum = 0x17;
    const INT Key = KeyNum;

    BasePos = Location - OldPos;
    BaseRot = Rotation - OldRot;
    OldPos = KeyPos[Key];
    OldRot = KeyRot[Key];
    Location = OldPos + BasePos;
    Rotation = BaseRot + OldRot;
    PostEditMove();
}

// 0x0011af50. dragging key 0 moves the base; any other key is stored relative to key 0.
void AMover::PostEditMove()
{
    Super::PostEditMove();
    if (KeyNum == 0)
    {
        BasePos = Location - OldPos;
        BaseRot = Rotation - OldRot;
    }
    else
    {
        KeyPos[KeyNum] = Location - (KeyPos[0] + BasePos);
        KeyRot[KeyNum] = Rotation - (BaseRot + KeyRot[0]);
        OldPos = KeyPos[KeyNum];
        OldRot = KeyRot[KeyNum];
    }
    Location = BasePos + KeyPos[KeyNum];
}

// 0x0012800c. alpha textures must come last, and alpha maps need a single mip.
void ATerrainInfo::CheckForErrors()
{
    UBOOL bAlphaBelow = 0;
    for (INT i = 0; i < 32; i++)
    {
        UTexture* Tex = Cast<UTexture>(Layers[i].Texture);
        if (bAlphaBelow && Tex && !Tex->bAlphaTexture)
            GWarn->MapCheck_Add(1, this, *FString::Printf(TEXT("Terrain layer %d (%s) is not an alpha texture, but a layer below it is.  Alpha textures must be last in the layer list."), i, Layers[i].Texture->GetPathName()));
        if (Tex && Tex->bAlphaTexture)
            bAlphaBelow = 1;
        if (Layers[i].AlphaMap && Layers[i].AlphaMap->Mips.Num() > 1)
            GWarn->MapCheck_Add(1, this, *FString::Printf(TEXT("Terrain alpha map %s has more than one mip level.  This will cause visual artifacts."), Layers[i].AlphaMap->GetPathName()));
    }
}

// the mover at one of its keys, with the collision hash kept in step.
static void MoveToKey(AMover* Mover, INT Key)
{
    if (Mover->bCollideActors && Mover->XLevel->Hash)
        Mover->XLevel->Hash->RemoveActor(Mover);
    Mover->Location = Mover->BasePos + Mover->KeyPos[Key];
    Mover->Rotation = Mover->BaseRot + Mover->KeyRot[Key];
    if (Mover->bCollideActors && Mover->XLevel->Hash)
        Mover->XLevel->Hash->AddActor(Mover);
}

// 0x0011b225
void AMover::PreRaytrace()
{
    SavedPos = FVector(0.f, 0.f, 0.f);
    SavedRot = FRotator(0, 0, 0);
    SetWorldRaytraceKey();
}

// 0x0011b424
void AMover::PostRaytrace()
{
    MoveToKey(this, KeyNum);
    SavedPos = FVector(0.f, 0.f, 0.f);
    SavedRot = FRotator(0, 0, 0);
}

// 0x0011b26e. 0xff means no key is chosen for lighting.
void AMover::SetWorldRaytraceKey()
{
    if (WorldRaytraceKey == 0xff)
        return;
    if (WorldRaytraceKey > 0x16)
        WorldRaytraceKey = 0x17;
    MoveToKey(this, WorldRaytraceKey);
}

// 0x0011b34e
void AMover::SetBrushRaytraceKey()
{
    if (BrushRaytraceKey > 0x16)
        BrushRaytraceKey = 0x17;
    MoveToKey(this, BrushRaytraceKey);
}

void ForgetShadowDrawnLight(UShadowBitmapMaterial* Texture);

// 0x0011b5a1
void UShadowBitmapMaterial::Destroy()
{
    ForgetShadowDrawnLight(this); // port: UnShadowBitmap.cpp
    if (TextureInterfaces)
    {
        delete TextureInterfaces;
        TextureInterfaces = nullptr;
    }
    Super::Destroy();
}

// the world position of a constraint's end: the bone when one is named, else the actor.
static FVector ConstraintEnd(AActor* Actor, FName Bone)
{
    if (Bone != NAME_None && Actor->MeshInstance)
    {
        if (USkeletalMeshInstance* Inst = Cast<USkeletalMeshInstance>(Actor->MeshInstance))
        {
            const INT Index = Inst->MatchRefBone(Bone, nullptr);
            if (Index != INDEX_NONE)
            {
                const FMatrix Coords = Inst->GetBoneCoords(Index, 0);
                return FVector(Coords.M[3][0], Coords.M[3][1], Coords.M[3][2]);
            }
        }
    }
    return Actor->Location;
}

// 0x0012e5e9. a line from the constraint to each actor it joins.
void AKConstraint::RenderEditorSelected(FLevelSceneNode* SceneNode, FRenderInterface* RI, FActorRenderData* Data)
{
    if (SceneNode->Viewport->Actor->ShowFlags & 0x10000)
    {
        UEngine* Engine = static_cast<UClient*>(SceneNode->Viewport->GetOuter())->Engine;
        FLineBatcher Lines(RI, 1);
        if (KConstraintActor1)
            Lines.DrawLine(Location, ConstraintEnd(KConstraintActor1, KConstraintBone1), Engine->C_ConstraintLine);
        if (KConstraintActor2)
            Lines.DrawLine(Location, ConstraintEnd(KConstraintActor2, KConstraintBone2), Engine->C_ConstraintLine);
    }
    AActor::RenderEditorSelected(SceneNode, RI, Data);
}

// 0x0012fdf6. links a pawn to its AI script.
void APawn::RenderEditorSelected(FLevelSceneNode* SceneNode, FRenderInterface* RI, FActorRenderData* Data)
{
    AActor::RenderEditorSelected(SceneNode, RI, Data);
    if (AIScriptTag != NAME_None && !bHiddenEd && !bHiddenEdGroup)
    {
        FLineBatcher Lines(RI, 0);
        for (INT i = 0; i < XLevel->Actors.Num(); i++)
        {
            AActor* Other = XLevel->Actors[i];
            if (Other && Other->Tag == AIScriptTag)
                Lines.DrawLine(Location, Other->Location, FColor(0x00, 0x00, 0xff, 0xff));
        }
    }
}

// 0x0011aeac. the saved transform starts as an impossible value so the first raytrace key differs.
void AMover::PostLoad()
{
    Super::PostLoad();
    SavedPos = FVector(-12345.0f, -12345.0f, -12345.0f);
    SavedRot = FRotator(0x7b, 0x1c8, 0x315);
    if (Brush && Brush->Polys)
    {
        for (INT i = 0; i < Brush->Polys->Polys.Num(); i++)
            Brush->Polys->Polys[i].Unknown48 = i;
    }
}

// 0x00128160
void APawn::CheckForErrors()
{
    AActor::CheckForErrors();
    if (AIScriptTag == NAME_None)
        return;
    for (INT i = 0; i < XLevel->Actors.Num(); i++)
    {
        AAIScript* Script = Cast<AAIScript>(XLevel->Actors[i]);
        if (Script && !Script->bDeleteMe && Script->Tag == AIScriptTag)
            return;
    }
    GWarn->MapCheck_Add(1, this, TEXT("No AIScript with Tag corresponding to this Pawn's AIScriptTag"));
}

// 0x000f8889
BYTE ASquad::GetCombatRole(const APawn* Member) const
{
    for (INT i = 0; i < SquadMembers.Num(); i++)
    {
        if (SquadMembers[i].Pawn == Member)
            return SquadMembers[i].CombatRole;
    }
    return 0;
}

// 0x000f18af
void APawn::DebugOutputSelf(FOutputDevice& Ar)
{
    AActor::DebugOutputSelf(Ar);

    static UProperty* CueProp = FindField<UProperty>(GetClass(), TEXT("MostRecentCue"));
    FName Cue = NAME_None;
    if (UByteProperty* Prop = Cast<UByteProperty>(CueProp))
        Cue = Prop->Enum->Names[MostRecentCue];
    Ar.Logf(TEXT("Recent cue: %s\n"), *Cue);

    if (Anchor)
        Ar.Logf(TEXT("Anchor: %s Occupant: %s\n"), Anchor->GetName(), Anchor->MostRecentOccupant ? Anchor->MostRecentOccupant->GetName() : TEXT("None"));
    Ar.Logf(TEXT("Physics: %d bAim: %d  bTurn: %d bRotToDes: %d\n"), Physics, bEnableAim, bEnableTurn, bRotateToDesired);
    if (Squad)
        Ar.Logf(TEXT("Squad Mvmt Role: %d, Combat role: %d\n"), Squad->GetMovementRole(this), Squad->GetCombatRole(this));
    Ar.Logf(TEXT("CurrentIdleState: %d\n"), CurrentIdleState);
}

// 0x00130522
void ACamera::RenderEditorInfo(FLevelSceneNode* SceneNode, FRenderInterface* RI, FActorRenderData* Data)
{
    AActor::RenderEditorInfo(SceneNode, RI, Data);
    UViewport* Viewport = SceneNode->Viewport;
    const INT Map = Viewport->Actor ? Viewport->Actor->RendMap : 0;
    if (Map == 13 || Map == 14 || Map == 15 || Map == 0x22)
    {
        RI->SetTransform(TT_LocalToWorld, FMatrix::Identity);
        FLineBatcher Lines(RI, 1);
        UEngine* Engine = static_cast<UClient*>(Viewport->GetOuter())->Engine;
        Lines.DrawDirectionalArrow(Location, Rotation, Engine->C_ActorArrow, DrawScale);
    }
}

// 0x0016659b. doubles the box about its centre, except the bottom, which only moves out by a tenth.
void USkeletalMeshInstance::MeshBuildBounds()
{
    USkeletalMesh* SkelMesh = static_cast<USkeletalMesh*>(Mesh);
    GWarn->StatusUpdatef(0, 0, TEXT("Bounding skeletal mesh"));
    SkelMesh->Points.Load();

    TArray<FVector> Verts;
    for (INT i = 0; i < SkelMesh->Points.Num(); i++)
        Verts.AddItem(SkelMesh->Points[i]);

    SkelMesh->BoundingBox = FBox(Verts.GetData(), Verts.Num());
    SkelMesh->BoundingSphere = FSphere(Verts.GetData(), Verts.Num());

    const FVector Min = SkelMesh->BoundingBox.Min;
    const FVector Max = SkelMesh->BoundingBox.Max;
    const FVector Center = (Min + Max) * 0.5f;
    SkelMesh->BoundingBox.Min = FVector(Min.X * 2.f - Center.X, Min.Y * 2.f - Center.Y, Min.Z + (Min.Z - Center.Z) * 0.1f);
    SkelMesh->BoundingBox.Max = FVector(Max.X * 2.f - Center.X, Max.Y * 2.f - Center.Y, Max.Z * 2.f - Center.Z);
    SkelMesh->BoundingSphere.W *= 1.4f;
}

// 0x0010534a
void ABrush::InitPosRotScale()
{
    MainScale = GMath.UnitScale;
    PostScale = GMath.UnitScale;
    Location = FVector(0.f, 0.f, 0.f);
    Rotation = FRotator(0, 0, 0);
    PrePivot = FVector(0.f, 0.f, 0.f);
}

// 0x001053c7. the receiver's own model is rebounded after the copy.
void ABrush::CopyPosRotScaleFrom(ABrush* Other)
{
    Location = Other->Location;
    Rotation = Other->Rotation;
    PrePivot = Other->PrePivot;
    MainScale = Other->MainScale;
    PostScale = Other->PostScale;
    Brush->BuildBound();
}

// 0x000fcb78
void AEmitter::PostScriptDestroyed()
{
    // port: the worker may still be updating these emitters
    PortJoinParticlesFor(this);
    for (INT i = 0; i < Emitters.Num(); i++)
    {
        delete Emitters[i];
        Emitters[i] = nullptr;
    }
    delete ParticleMaterial;
    ParticleMaterial = nullptr;
}

// 0x001055e5
FVector AActor::GetBoneLocation(FName Bone, INT Space)
{
    if (Mesh && Mesh->IsA(USkeletalMesh::StaticClass()))
        return static_cast<USkeletalMeshInstance*>(Mesh->MeshGetInstance(this))->GetBonePosition(Bone, Space);
    return FVector(0.f, 0.f, 0.f);
}

// 0x0010ac68
UBOOL ATurret::IsTargetInYawRange(const FVector& Target)
{
    const FRotator Delta = (Target - GetBoneLocation(YawJoint, 0)).Rotation() - Rotation;
    INT Yaw = Delta.Yaw & 0xffff;
    if (Yaw > 0x8000)
        Yaw -= 0x10000;
    return Yaw <= MaxYaw && Yaw >= MinYaw;
}

// 0x000f879f
UBOOL ASquad::IsClearOfPoint(const FVector& Point) const
{
    for (INT i = 0; i < SquadMembers.Num(); i++)
    {
        APawn* Member = SquadMembers[i].Pawn;
        if (Member && (Member->Location - Point).SizeSquared() < 589824.f)
            return 0;
    }
    return 1;
}

// 0x000f8459
APawn* ASquad::GetMemberWithCombatRole(BYTE Role) const
{
    for (INT i = 0; i < SquadMembers.Num(); i++)
    {
        if (SquadMembers[i].CombatRole == Role)
            return SquadMembers[i].Pawn;
    }
    return nullptr;
}

// 0x0004352e
INT USkeletalMesh::NumAnimSeqs()
{
    INT Count = 0;
    for (INT i = 0; i < AnimLinkups.Num(); i++)
    {
        if (AnimLinkups[i].Anim)
            Count += AnimLinkups[i].Anim->Moves.Num();
    }
    return Count;
}

// 0x00043567
const FMeshAnimSeq* USkeletalMesh::GetAnimSeq(INT Index)
{
    for (INT i = 0; i < AnimLinkups.Num(); i++)
    {
        UMeshAnimation* Anim = AnimLinkups[i].Anim;
        if (!Anim)
            continue;
        if (Index < Anim->Moves.Num())
            return &Anim->Moves[Index];
        Index -= Anim->Moves.Num();
    }
    return nullptr;
}

void ABrush::PostEditChange()
{
    AActor::PostEditChange();
    if (Brush)
        Brush->BuildBound();
}

void ANavigationPoint::PostEditChange()
{
    AActor::PostEditChange();
    if (RadiusOverride > 0.f)
        CollisionRadius = RadiusOverride;
}

ASceneManager::ASceneManager()
{
    CamOrientation.CamOrientation = 2;
    PrevOrientation.CamOrientation = 2;
    RotInterpolator.bDone = 1;
    RotInterpolator._value = 1.f;
}

void AKConstraint::CheckForErrors()
{
    AActor::CheckForErrors();
    if (!KConstraintActor1 && !KConstraintActor2)
        GWarn->MapCheck_Add(0, this, TEXT("KConstraint which does not point to any Actors."));
    if ((KConstraintActor1 && !KConstraintActor1->KParams) || (KConstraintActor2 && !KConstraintActor2->KParams))
        GWarn->MapCheck_Add(0, this, TEXT("KConstraint references Actor with no KParams."));
}

void AActor::NetDirty(UProperty* Property)
{
    if (Property && (Property->PropertyFlags & CPF_Net))
        bNetDirty = 1;
}

UBOOL AActor::IsRuntimeStatic()
{
    return UObject::IsRuntimeStatic() && bStatic;
}

void ALevelInfo::Destroy()
{
    // 0x000a5df1
    for (INT i = 0; i < 7; i++)
    {
        if (RegionConnection[i])
        {
            RegionConnection[i]->ConditionalDestroy();
            RegionConnection[i] = nullptr;
        }
    }
    AActor::Destroy();
}

ANavigationPoint* ATurret::GetAnchor()
{
    if (!Anchor)
        Anchor = NavPts.Num() > 0 ? NavPts[0] : APawn::GetAnchor();
    return Anchor;
}

void AMover::ClearMarker()
{
    AActor::ClearMarker();
    if (bAutoDoor && MyMarker)
    {
        MyMarker->bRemoveMeOnRebuild = 1;
        MyMarker = nullptr;
    }
}

void AMover::Spawned()
{
    BasePos = Location;
    BaseRot = Rotation;
}

UBOOL APawn::Unknown124(FLOAT LastUpdate)
{
    return LastUpdate != Level->TimeSeconds;
}

// pc (engine 0x1044a7a0): a pawn a local player controls. the xbox takes any pawn whose controller has bIsPlayer.
UBOOL APawn::PlayerControlled()
{
    return IsLocallyControlled();
}

// 0x0047ec34
static FLOAT GOldDefaultGravity;

void ALevelInfo::PreNetReceive()
{
    GOldDefaultGravity = DefaultGravity;
    AActor::PreNetReceive();
}

void ALevelInfo::PostNetReceive()
{
    if (DefaultGravity != GOldDefaultGravity)
        GetDefaultPhysicsVolume()->Gravity.Z = DefaultGravity;
    AActor::PostNetReceive();
}

void AActor::DebugAnim(FOutputDevice& Out)
{
    if (!Mesh)
        return;
    Mesh->MeshGetInstance(this);
    if (MeshInstance)
        MeshInstance->DebugAnim(Out);
}

void AWarpZoneInfo::ClearMarker()
{
    AActor::ClearMarker();
    if (MyMarker)
    {
        MyMarker->bRemoveMeOnRebuild = 1;
        MyMarker = nullptr;
    }
}

void AActor::ClearPathReferences()
{
    NavPts.Empty();
}

void AWarpZoneInfo::ClearPathReferences()
{
    AActor::ClearPathReferences();
    MyMarker = nullptr;
}

void AMover::ClearPathReferences()
{
    AActor::ClearPathReferences();
    MyMarker = nullptr;
}

void APawn::PostNetSend()
{
    if (bWasHit)
        bWasHitWasSent = 1;
}

void APawn::SetBase(AActor* NewBase, const FVector& NewFloor, UBOOL bNotifyActor)
{
    Floor = NewFloor;
    AActor::SetBase(NewBase, NewFloor, bNotifyActor);
}
