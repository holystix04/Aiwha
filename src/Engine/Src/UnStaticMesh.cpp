#include <cmath>
#include "EngineClasses.h"
#include "PortProfile.h"
#include "UnPushBuffer.h"
#include "UnEngineGlobals.h"
#include "Karma.h"

#define CPP_PROPERTY(Name) static_cast<INT>(reinterpret_cast<BYTE*>(&this->Name) - reinterpret_cast<BYTE*>(static_cast<UObject*>(this)))

// ---------------------------------------------------------------------------------------------- primitives

// 0x000b2743, reached through the jump at 0x000a0a50
void UPrimitive::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    Ar << BoundingBox;
    // the sphere is copied as 16 raw bytes
    Ar << static_cast<FPlane&>(BoundingSphere);
}

FBox UPrimitive::GetCollisionBoundingBox(const AActor* Owner) const
{
    if (!Owner)
        return BoundingBox;
    const FLOAT Radius = Owner->CollisionRadius + 1.f;
    const FLOAT Height = Owner->CollisionHeight + 1.f;
    const FVector& Location = Owner->Location;
    FBox Box;
    Box.Min = FVector(Location.X - Radius, Location.Y - Radius, Location.Z - Height);
    Box.Max = FVector(Location.X + Radius, Location.Y + Radius, Location.Z + Height);
    Box.IsValid = 1;
    return Box;
}

UBOOL UPrimitive::PointCheck(FCheckResult& Result, AActor* Owner, const FVector& Location, const FVector& Extent, DWORD ExtraNodeFlags)
{
    if (!Owner)
        return 1;
    const FLOAT DeltaZ = Owner->Location.Z - Location.Z;
    const FLOAT Height = Owner->CollisionHeight + Extent.Z;
    if (Height * Height <= DeltaZ * DeltaZ)
        return 1;
    const FLOAT DeltaY = Owner->Location.Y - Location.Y;
    const FLOAT DeltaX = Owner->Location.X - Location.X;
    const FLOAT Radius = Owner->CollisionRadius + Extent.X;
    if (Radius * Radius <= DeltaY * DeltaY + DeltaX * DeltaX)
        return 1;

    Result.Actor = Owner;
    Result.Normal = (Location - Owner->Location).SafeNormal();
    // the xbox puts the hit at the bottom of the cylinder whether the point is above or below it
    if (Result.Normal.Z < -0.5f || Result.Normal.Z > 0.5f)
    {
        Result.Location = FVector(Location.X, Location.Y, Owner->Location.Z - Extent.Z);
    }
    else
    {
        const FVector Side = FVector(Result.Normal.X, Result.Normal.Y, Result.Normal.Z * 0.f).SafeNormal();
        Result.Location = FVector(Owner->Location.X - Side.X * Extent.X, Owner->Location.Y - Side.Y * Extent.X,
            Owner->Location.Z - Side.Z * Extent.X + Location.Z);
    }
    return 0;
}

// the line is clipped against the cylinder's top and bottom, then its side
UBOOL UPrimitive::LineCheck(FCheckResult& Result, AActor* Owner, const FVector& End, const FVector& Start, const FVector& Extent, DWORD ExtraNodeFlags, DWORD TraceFlags)
{
    FPortZone PortZone(PZ_LineCylinder);
    Result.Time = 1.f;
    if (!Owner)
        return 1;
    const FLOAT RadiusX = Extent.X + Owner->CollisionRadius;
    const FLOAT RadiusY = Extent.Y + Owner->CollisionRadius;
    const FLOAT Height = Extent.Z + Owner->CollisionHeight;
    const FVector& Center = Owner->Location;
    // both ends past the same side of the box miss
    if ((Start.X > Center.X + RadiusX && End.X > Center.X + RadiusX) || (Start.X < Center.X - RadiusX && End.X < Center.X - RadiusX)
        || (Start.Y > Center.Y + RadiusY && End.Y > Center.Y + RadiusY) || (Start.Y < Center.Y - RadiusY && End.Y < Center.Y - RadiusY))
        return 1;
    const FLOAT Top = Center.Z + Height;
    const FLOAT Bottom = Center.Z - Height;
    if ((Start.Z > Top && End.Z > Top) || (Start.Z < Bottom && End.Z < Bottom))
        return 1;

    FLOAT T0 = 0.f;
    FLOAT T1 = 1.f;
    if (Start.Z <= Top || End.Z >= Top)
    {
        if (Start.Z < Top && Top < End.Z)
        {
            const FLOAT T = (Top - Start.Z) / (End.Z - Start.Z);
            if (T < T1)
                T1 = T;
        }
    }
    else
    {
        const FLOAT T = (Top - Start.Z) / (End.Z - Start.Z);
        if (T > 0.f)
        {
            T0 = T;
            Result.Normal = FVector(0.f, 0.f, 1.f);
        }
    }
    if (Bottom <= Start.Z || End.Z <= Bottom)
    {
        if (Bottom < Start.Z && End.Z < Bottom)
        {
            const FLOAT T = (Bottom - Start.Z) / (End.Z - Start.Z);
            if (T < T1)
                T1 = T;
        }
    }
    else
    {
        const FLOAT T = (Bottom - Start.Z) / (End.Z - Start.Z);
        if (T > T0)
        {
            T0 = T;
            Result.Normal = FVector(0.f, 0.f, -1.f);
        }
    }
    if (T0 >= T1)
        return 1;

    // the side: solve |Start + Dir * T - Center| = RadiusX in 2D
    const FLOAT DirX = End.X - Start.X;
    const FLOAT DirY = End.Y - Start.Y;
    const FLOAT DX = Start.X - Center.X;
    const FLOAT DY = Start.Y - Center.Y;
    const FLOAT B = (DirY * DY + DirX * DX) * 2.f;
    const FLOAT C = (DY * DY + DX * DX) - RadiusX * RadiusX;
    const FLOAT A = DirY * DirY + DirX * DirX;
    const FLOAT Discriminant = B * B - C * A * 4.f;
    if (C < 1.f && Start.Z > Bottom && Start.Z < Top)
    {
        // starting inside counts when the line heads into the cylinder
        if ((End.Z - Start.Z) * 0.f * (Start.Z - Center.Z) + DirY * DY + DirX * DX < -0.1f)
        {
            Result.Time = 0.f;
            Result.Location = Start;
            Result.Normal = FVector(DX, DY, (Start.Z - Center.Z) * 0.f).SafeNormal();
            Result.Item = 0;
            Result.Actor = Owner;
            Result.Material = Owner->Skins.Num() ? Owner->Skins[0] : nullptr;
            return 0;
        }
        return 1;
    }
    if (Discriminant < 0.f)
        return 1;
    if (A >= 1e-8f)
    {
        const FLOAT Root = appSqrt(Discriminant);
        const FLOAT Exit = (Root - B) * static_cast<FLOAT>(0.5 / A);
        if (Exit < T1)
            T1 = Exit;
        const FLOAT Entry = 0.f - (Root + B) * static_cast<FLOAT>(0.5 / A);
        if (Entry > T0)
        {
            T0 = Entry;
            Result.Normal = Start + (End - Start) * Entry - Center;
            Result.Normal.Z = 0.f;
            Result.Normal = Result.Normal.SafeNormal();
        }
        if (T1 <= T0)
            return 1;
    }
    else if (C > 0.f)
    {
        return 1;
    }
    Result.Time = Clamp(T0 - 0.001f, 0.f, 1.f);
    Result.Item = 0;
    Result.Location = Start + (End - Start) * Result.Time;
    Result.Actor = Owner;
    return 0;
}

FVector UPrimitive::GetEncroachExtent(AActor* Owner)
{
    return FVector(Owner->CollisionRadius, Owner->CollisionRadius, Owner->CollisionHeight);
}

FVector UPrimitive::GetEncroachCenter(AActor* Owner)
{
    return Owner->Location;
}

void UConvexVolume::Serialize(FArchive& Ar)
{
    UPrimitive::Serialize(Ar);
    Ar << Faces << Edges << Unknown64;
}

// 0x00134fba. slab test of a box grown by Extent against the line. the start inside the box returns time 0, normal up.
static UBOOL LineExtentBoxIntersection(const FBox& Box, const FVector& Start, const FVector& End, const FVector& Extent, FVector& HitLocation, FVector& HitNormal, FLOAT& HitTime)
{
    const FVector Lo = Box.Min - Extent;
    const FVector Hi = Box.Max + Extent;
    const FVector Dir = End - Start;
    UBOOL bInside = 1;
    FLOAT NormalX = 1.f, NormalY = 1.f, NormalZ = 1.f;
    FLOAT TimeX = 0.f, TimeY = 0.f, TimeZ = 0.f;
    if (Lo.X < Start.X || Lo.X == Start.X)
    {
        if (Hi.X < Start.X)
        {
            if (0.f <= Dir.X)
                return 0;
            bInside = 0;
            TimeX = (Hi.X - Start.X) / Dir.X;
        }
    }
    else
    {
        if (Dir.X <= 0.f)
            return 0;
        NormalX = -1.f;
        bInside = 0;
        TimeX = (Lo.X - Start.X) / Dir.X;
    }
    if (Lo.Y < Start.Y || Lo.Y == Start.Y)
    {
        if (Hi.Y < Start.Y)
        {
            if (0.f <= Dir.Y)
                return 0;
            bInside = 0;
            TimeY = (Hi.Y - Start.Y) / Dir.Y;
        }
    }
    else
    {
        if (Dir.Y <= 0.f)
            return 0;
        NormalY = -1.f;
        bInside = 0;
        TimeY = (Lo.Y - Start.Y) / Dir.Y;
    }
    if (Lo.Z < Start.Z || Lo.Z == Start.Z)
    {
        if (Hi.Z < Start.Z)
        {
            if (0.f <= Dir.Z)
                return 0;
            TimeZ = (Hi.Z - Start.Z) / Dir.Z;
        }
        else if (bInside)
        {
            HitLocation = Start;
            HitNormal = FVector(0.f, 0.f, 1.f);
            HitTime = 0.f;
            return 1;
        }
    }
    else
    {
        if (Dir.Z <= 0.f)
            return 0;
        NormalZ = -1.f;
        TimeZ = (Lo.Z - Start.Z) / Dir.Z;
    }
    HitNormal.X = 0.f;
    if (TimeY <= TimeZ)
    {
        HitTime = TimeZ;
        HitNormal.Y = 0.f;
        HitNormal.Z = NormalZ;
    }
    else
    {
        HitTime = TimeY;
        HitNormal.Y = NormalY;
        HitNormal.Z = 0.f;
    }
    if (HitTime < TimeX)
    {
        HitTime = TimeX;
        HitNormal = FVector(NormalX, 0.f, 0.f);
    }
    if (HitTime < 0.f || 1.f < HitTime)
        return 0;
    HitLocation = Start + Dir * HitTime;
    const FLOAT Slop = 0.1f;
    return Lo.X - Slop < HitLocation.X && HitLocation.X < Hi.X + Slop && Lo.Y - Slop < HitLocation.Y && HitLocation.Y < Hi.Y + Slop && Lo.Z - Slop < HitLocation.Z && HitLocation.Z < Hi.Z + Slop;
}

UBOOL FluidCanSimulate(AFluidSurfaceInfo* Fluid);
void FluidPlingVertex(AFluidSurfaceInfo* Fluid, INT X, INT Y, FLOAT Strength);
void FluidPling(AFluidSurfaceInfo* Fluid, const FVector& Position, FLOAT Strength, FLOAT Radius);

// 0x000a28dc
void AFluidSurfaceInfo::RebuildBuffers()
{
    FluidXSize = Clamp(FluidXSize, 0, 255);
    FluidYSize = Clamp(FluidYSize, 0, 255);
    const INT Count = FluidXSize * FluidYSize;
    if (Count != Verts0.Num())
    {
        if (Verts0.Num() > 0)
        {
            Verts0.Empty();
            Verts1.Empty();
            ClampBitmap.Empty();
            VertAlpha.Empty();
        }
        Verts0.AddZeroed(Count);
        Verts1.AddZeroed(Count);
        VertAlpha.AddZeroed(Count);
        ClampBitmap.AddZeroed(appCeil(static_cast<FLOAT>(static_cast<DWORD>(Count) >> 2)));
        LatestVerts = 0;
    }
    const FLOAT HalfX = static_cast<FLOAT>(FluidXSize - 1) * FluidGridSpacing * 0.5f;
    const FLOAT HalfY = FluidGridType == 1
        ? static_cast<FLOAT>(FluidYSize - 1) * FluidGridSpacing * 0.8660249710083008f * 0.5f
        : static_cast<FLOAT>(FluidYSize - 1) * FluidGridSpacing * 0.5f;
    FluidOrigin = FVector(-HalfX, -HalfY, 0.f);
    FBox Box;
    Box += FVector(-HalfX, -HalfY, -5.f);
    Box += FVector(HalfX, HalfY, 5.f);
    FluidBoundingBox = Box;
    if (ActorRenderData)
        ClearRenderData();
}

// 0x000a33af
void AFluidSurfaceInfo::UpdateOscillatorList()
{
    if (!XLevel)
        return;
    for (INT i = 0; i < XLevel->Actors.Num(); i++)
    {
        AFluidSurfaceOscillator* Oscillator = Cast<AFluidSurfaceOscillator>(XLevel->Actors[i]);
        if (Oscillator && !Oscillator->bDeleteMe && Oscillator->FluidInfo == this)
            Oscillators.AddItem(Oscillator);
    }
}

// 0x000a2be4
void AFluidSurfaceInfo::UpdateSimulation(FLOAT DeltaTime)
{
    if (!FluidCanSimulate(this))
        return;
    for (INT i = 0; i < Touching.Num(); i++)
    {
        AActor* Other = Touching[i];
        if (Other && Other->bDisturbFluidSurface && !Other->bDeleteMe)
        {
            const FMatrix M = WorldToLocal();
            const FVector V = Other->Velocity;
            const FLOAT X = V.X * M.M[0][0] + V.Y * M.M[1][0] + V.Z * M.M[2][0];
            const FLOAT Y = V.X * M.M[0][1] + V.Y * M.M[1][1] + V.Z * M.M[2][1];
            const FLOAT Speed = appSqrt(X * X + Y * Y);
            FluidPling(this, Other->Location, RippleVelocityFactor * Speed, Other->CollisionRadius);
        }
    }
    const INT NoiseCount = static_cast<INT>(FluidNoiseFrequency * DeltaTime);
    for (INT i = 0; i < NoiseCount; i++)
    {
        const INT NoiseX = appRand() % (FluidXSize - 2) + 1;
        const INT NoiseY = appRand() % (FluidYSize - 2) + 1;
        const INT Index = FluidXSize * NoiseY + NoiseX;
        if (!(ClampBitmap[Index >> 5] & (1 << (Index & 31))))
            FluidPlingVertex(this, NoiseX, NoiseY, FluidNoiseStrength.GetRand());
    }
    for (INT i = 0; i < Oscillators.Num(); i++)
        if (Oscillators[i])
            Oscillators[i]->UpdateOscillation(DeltaTime);

    TArray<FLOAT>* Write;
    TArray<FLOAT>* Read;
    if (LatestVerts == 0)
    {
        LatestVerts = 1;
        Write = &Verts0;
        Read = &Verts1;
    }
    else
    {
        LatestVerts = 0;
        Write = &Verts1;
        Read = &Verts0;
    }
    const DWORD StartCycles = appCycles();
    const FLOAT Damp = 1.f - FluidDamping * DeltaTime;
    const FLOAT InvSpacingSq = 1.f / (FluidGridSpacing * FluidGridSpacing);
    const FLOAT SpeedSq = FluidSpeed * DeltaTime * FluidSpeed * DeltaTime;
    const auto StoreVertex = [&](INT Index, FLOAT Laplacian)
    {
        FLOAT& Out = (*Write)[Index];
        Out = ((*Read)[Index] * 2.f + Laplacian * SpeedSq) - Out;
        Out *= Damp;
        INT Alpha = appRound(Out * AlphaHeightScale + AlphaCurveScale * Laplacian);
        if (Alpha < 0)
            Alpha = 0;
        else if (Alpha >= AlphaMax)
            Alpha = AlphaMax;
        VertAlpha[Index] = static_cast<BYTE>(Alpha);
    };
    for (INT Y = 1; Y < FluidYSize - 1; Y++)
    {
        for (INT X = 1; X < FluidXSize - 1; X++)
        {
            const INT Index = X + Y * FluidXSize;
            if (ClampBitmap[Index >> 5] & (1 << (Index & 31)))
                continue;
            const INT Up = Index - FluidXSize;
            const INT Down = Index + FluidXSize;
            const TArray<FLOAT>& V = *Read;
            FLOAT Laplacian;
            if (FluidGridType == 1)
            {
                const INT Side = (Y & 1) ? 1 : -1;
                Laplacian = (V[Index - 1] + V[Index + 1] + V[Down + Side] + V[Up + Side] + V[Up] + V[Down] - V[Index] * 6.f) * InvSpacingSq;
            }
            else
            {
                Laplacian = (V[Up] + V[Down] + V[Index - 1] + V[Index + 1] - V[Index] * 4.f) * InvSpacingSq;
            }
            StoreVertex(Index, Laplacian);
        }
    }
    GEngineStats.StatPhysics_Fluid_Simulate.Pad1 += appCycles() - StartCycles;
}

void AFluidSurfaceInfo::PostEditChange()
{
    Super::PostEditChange();
    RebuildBuffers();
}

void AFluidSurfaceInfo::PostLoad()
{
    Super::PostLoad();
    RebuildBuffers();
}

void AFluidSurfaceInfo::PostEditMove()
{
    Super::PostEditMove();
    RebuildBuffers();
}

// 0x000a3914
UBOOL AFluidSurfaceInfo::Tick(FLOAT DeltaTime, ELevelTick TickType)
{
    if (!AActor::Tick(DeltaTime, TickType))
        return 0;
    if (bDeleteMe || TickType == LEVELTICK_ViewportsOnly || !FluidCanSimulate(this))
        return 1;
    const FLOAT Step = 1.f / UpdateRate;
    if (!bHasWarmedUp)
    {
        UpdateOscillatorList();
        for (FLOAT Time = 0.f; Time < WarmUpTime; Time += Step)
            UpdateSimulation(Step);
        bHasWarmedUp = 1;
    }
    if (Level->TimeSeconds - LastRenderTime <= 1.f)
    {
        TimeRollover += DeltaTime;
        while (Step < TimeRollover)
        {
            UpdateSimulation(Step);
            TimeRollover -= Step;
        }
    }
    return 1;
}

// 0x000a3384
void AFluidSurfaceOscillator::Destroy()
{
    Super::Destroy();
    if (FluidInfo)
        FluidInfo->Oscillators.RemoveItem(this);
}

// 0x000a3a42
void AFluidSurfaceOscillator::PostEditChange()
{
    if (!XLevel)
        return;
    for (INT i = 0; i < XLevel->Actors.Num(); i++)
    {
        AFluidSurfaceInfo* Info = Cast<AFluidSurfaceInfo>(XLevel->Actors[i]);
        if (Info && !Info->bDeleteMe)
            Info->Oscillators.RemoveItem(this);
    }
    if (FluidInfo)
        FluidInfo->Oscillators.AddItem(this);
}

// 0x000a275e
void AFluidSurfaceOscillator::UpdateOscillation(FLOAT DeltaTime)
{
    if (bDeleteMe || !FluidInfo || FluidInfo->bDeleteMe)
        return;
    OscTime += DeltaTime;
    FLOAT Wave;
    if (Frequency <= 9.999999747378752e-05f)
        Wave = Strength;
    else
        Wave = sinf((static_cast<FLOAT>(Phase) * 0.003921568859368563f + fmodf(OscTime, 1.f / Frequency) * Frequency) * 6.2831854820251465f) * Strength;
    FluidPling(FluidInfo, Location, Wave, Radius);
}

UBOOL UFluidSurfacePrimitive::PointCheck(FCheckResult& Result, AActor* Owner, const FVector& Location, const FVector& Extent, DWORD ExtraNodeFlags)
{
    FBox World;
    World.Min = Location - Extent;
    World.Max = Location + Extent;
    World.IsValid = 1;
    const FMatrix ToLocal = Owner->WorldToLocal();
    const FVector Corners[2] = { World.Min, World.Max };
    FBox Local;
    for (INT X = 0; X < 2; X++)
        for (INT Y = 0; Y < 2; Y++)
            for (INT Z = 0; Z < 2; Z++)
                Local += ToLocal.TransformFVector(FVector(Corners[X].X, Corners[Y].Y, Corners[Z].Z));
    if (!Info->FluidBoundingBox.Intersect(Local))
        return 1;
    Result.Actor = Info;
    Result.Normal = FVector(0.f, 0.f, 1.f);
    Result.Location = FVector(Location.X, Location.Y, Location.Z - Extent.Z);
    return 0;
}

// the owner is assumed to be a projector; the xbox dereferences the failed cast too
UBOOL UProjectorPrimitive::PointCheck(FCheckResult& Result, AActor* Owner, const FVector& Location, const FVector& Extent, DWORD ExtraNodeFlags)
{
    AProjector* Projector = Cast<AProjector>(Owner);

    for (INT i = 0; i < 6; i++)
    {
        const FPlane& Plane = Projector->FrustumPlanes[i];
        const FLOAT PushOut = fabsf(Extent.Z * Plane.Z) + fabsf(Extent.Y * Plane.Y) + fabsf(Extent.X * Plane.X);
        if ((Location | Plane) - Plane.W < -PushOut)
            return 1;
    }

    // the projector's box grown by the extent, as six inward facing planes
    const FBox Box = Projector->Box;
    const FPlane BoxPlanes[6] =
    {
        FPlane(0.f, 0.f, 1.f, Box.Min.Z - Extent.Z),
        FPlane(0.f, 0.f, -1.f, -(Extent.Z + Box.Max.Z)),
        FPlane(1.f, 0.f, 0.f, Box.Min.X - Extent.X),
        FPlane(-1.f, 0.f, 0.f, -(Extent.X + Box.Max.X)),
        FPlane(0.f, 1.f, 0.f, Box.Min.Y - Extent.Y),
        FPlane(0.f, -1.f, 0.f, -(Extent.Y + Box.Max.Y)),
    };
    for (INT i = 0; i < 6; i++)
    {
        if ((Location | BoxPlanes[i]) - BoxPlanes[i].W < 0.f)
            return 1;
    }

    Result.Actor = Projector;
    Result.Normal = Projector->Rotation.Vector();
    Result.Location = Location;
    return 0;
}

UBOOL UTerrainPrimitive::PointCheck(FCheckResult& Result, AActor* Owner, const FVector& Location, const FVector& Extent, DWORD ExtraNodeFlags)
{
    return Info->PointCheck(Result, Location, Extent, 0);
}

FBox UPrimitive::GetRenderBoundingBox(const AActor* Owner)
{
    if (!Owner)
        return BoundingBox;
    const FLOAT R = Owner->CollisionRadius + 1.f;
    const FLOAT H = Owner->CollisionHeight + 1.f;
    FBox Box;
    Box.Min = FVector(0.f - R, 0.f - R, 0.f - H);
    Box.Max = FVector(R, R, H);
    Box.IsValid = 1;
    return Box;
}

FSphere UPrimitive::GetRenderBoundingSphere(const AActor* Owner)
{
    if (!Owner)
        return BoundingSphere;
    return FSphere(FVector(0.f, 0.f, 0.f), appSqrt(Owner->CollisionHeight * Owner->CollisionHeight + Owner->CollisionRadius * Owner->CollisionRadius));
}

FBox UTerrainPrimitive::GetRenderBoundingBox(const AActor* Owner)
{
    FBox Box;
    Box.Min = Owner->Location;
    Box.Max = Owner->Location;
    Box.IsValid = 1;
    return Box;
}

FBox UFluidSurfacePrimitive::GetRenderBoundingBox(const AActor* Owner)
{
    return Info->FluidBoundingBox;
}

FSphere UFluidSurfacePrimitive::GetRenderBoundingSphere(const AActor* Owner)
{
    return FSphere(&Info->FluidBoundingBox.Min, 2);
}

FBox UFluidSurfacePrimitive::GetCollisionBoundingBox(const AActor* Owner) const
{
    return Info->FluidBoundingBox.TransformBy(Owner->ToWorld());
}

FBox UProjectorPrimitive::GetCollisionBoundingBox(const AActor* Owner) const
{
    return static_cast<const AProjector*>(Owner)->Box;
}

// ---------------------------------------------------------------------------------------------- old formats

namespace
{
    // the point where three planes meet, or zero when they nearly don't
    FVector IntersectPlanes(const FPlane& P1, const FPlane& P2, const FPlane& P3)
    {
        const FLOAT Det = P1 | (P2 ^ P3);
        if (Det * Det < 0x1.0c6f7cp-20f)
            return FVector(0.f, 0.f, 0.f);
        return ((P2 ^ P3) * P1.W + (P3 ^ P1) * P2.W + (P1 ^ P2) * P3.W) / Det;
    }

    // a node of the collision tree before version 112. leaves hold a triangle.
    struct FStaticMeshLegacyCollision
    {
        // 0x00095e4a
        FStaticMeshLegacyCollision() : Material(nullptr) {}

        // 0x000974c4
        friend FArchive& operator<<(FArchive& Ar, FStaticMeshLegacyCollision& C)
        {
            Ar << C.Children;
            Ar << C.Bounds;
            if (C.Children.Num() == 0)
            {
                Ar << C.Plane;
                FPlane SidePlanes[3];
                if (Ar.Ver() < 83)
                    Ar << SidePlanes[0] << SidePlanes[1] << SidePlanes[2];
                // before version 80 the corners are worked out from the triangle's plane and its edge planes
                if (Ar.Ver() < 80)
                {
                    C.Vertices[0] = IntersectPlanes(C.Plane, SidePlanes[2], SidePlanes[0]);
                    C.Vertices[1] = IntersectPlanes(C.Plane, SidePlanes[0], SidePlanes[1]);
                    C.Vertices[2] = IntersectPlanes(C.Plane, SidePlanes[1], SidePlanes[2]);
                }
                else
                {
                    Ar << C.Vertices[0] << C.Vertices[1] << C.Vertices[2];
                }
                if (Ar.Ver() > 94)
                    Ar << C.Material;
            }
            return Ar;
        }

        TArray<INT> Children;
        FBox        Bounds;
        FPlane      Plane;
        FVector     Vertices[3];
        UObject*    Material;
    };

    // collision triangles before version 133
    struct FStaticMeshLegacyCollisionTriangle
    {
        // 0x00095565
        friend FArchive& operator<<(FArchive& Ar, FStaticMeshLegacyCollisionTriangle& T)
        {
            Ar << T.Planes[0] << T.Planes[1] << T.Planes[2] << T.Planes[3];
            return Ar << AR_INDEX(T.Indices[0]) << AR_INDEX(T.Indices[1]) << AR_INDEX(T.Indices[2]) << AR_INDEX(T.Indices[3]);
        }

        FPlane Planes[4];
        INT    Indices[4];
    };

    // collision nodes before version 133
    struct FStaticMeshLegacyCollisionNode
    {
        // 0x00095e6e
        friend FArchive& operator<<(FArchive& Ar, FStaticMeshLegacyCollisionNode& N)
        {
            Ar << AR_INDEX(N.Indices[0]) << AR_INDEX(N.Indices[1]) << AR_INDEX(N.Indices[2]) << AR_INDEX(N.Indices[3]);
            return Ar << N.Bounds;
        }

        INT  Indices[4];
        FBox Bounds;
    };

}

// ---------------------------------------------------------------------------------------------- mesh data

// 0x00095312
void KCacheDefaultStaticMeshGeometry(UStaticMesh* Mesh);

namespace
{
    // poly flags stored by packages before InternalVersion 7
    enum
    {
        LegacyPF_Masked       = 0x00000002,
        LegacyPF_Translucent  = 0x00000004,
        LegacyPF_Modulated    = 0x00000040,
        LegacyPF_TwoSided     = 0x00000100,
        LegacyPF_AlphaTexture = 0x00001000,
        LegacyPF_Unlit        = 0x00400000,
    };

    const DWORD ShaderObjectFlags = 0x80004;

    UShader* FindShader(const FString& Name)
    {
        return static_cast<UShader*>(UObject::StaticFindObject(UShader::StaticClass(), ANY_PACKAGE, *Name, 0));
    }

    UShader* MakeShader(UObject* Outer, const FString& Name)
    {
        return static_cast<UShader*>(UObject::StaticConstructObject(UShader::StaticClass(), Outer, FName(*Name, FNAME_Add), ShaderObjectFlags));
    }

    // 0x000a03e9. name invented. the shader that stands for a material and poly flags from an old package.
    UObject* ConvertLegacyMaterial(UObject* Material, DWORD PolyFlags)
    {
        const UBOOL bTwoSided = (PolyFlags & LegacyPF_TwoSided) != 0;
        const TCHAR* TwoSidedText = bTwoSided ? TEXT("TwoSided") : TEXT("");

        UTexture* Texture = Cast<UTexture>(Material);
        if (Texture && Texture->EnvironmentMap)
        {
            const UBOOL bAlpha = (PolyFlags & LegacyPF_AlphaTexture) != 0;
            const FString MakeName = FString::Printf(TEXT("%s_%sShiny"), Texture->GetName(), bAlpha ? TEXT("Const") : TEXT(""));
            FString FindName = MakeName;
            if (bAlpha)
                FindName += TEXT("_Alpha");
            if (UShader* Found = FindShader(FindName))
                return Found;

            const FString CoordsName = FString::Printf(TEXT("%s_EnvMapCoords"), Texture->EnvironmentMap->GetName());
            UTexEnvMap* Coords = static_cast<UTexEnvMap*>(UObject::StaticFindObject(UTexEnvMap::StaticClass(), ANY_PACKAGE, *CoordsName, 0));
            if (!Coords)
            {
                Coords = static_cast<UTexEnvMap*>(UObject::StaticConstructObject(UTexEnvMap::StaticClass(), Texture->EnvironmentMap->GetOuter(), FName(*CoordsName, FNAME_Add), ShaderObjectFlags));
                if (Texture->EnvMapTransformType == 0)
                    Coords->EnvMapType = 5;
                else if (Texture->EnvMapTransformType == 1)
                    Coords->EnvMapType = 4;
                Coords->Material = Texture->EnvironmentMap;
            }

            // faithful: the alpha shader is looked up with the _Alpha suffix but made without it
            UShader* Shader = MakeShader(Texture->GetOuter(), MakeName);
            Shader->Diffuse = Texture;
            Shader->Specular = Coords;
            if (bAlpha)
                Shader->Opacity = Texture;
            else
                Shader->SpecularityMask = Texture;
            return Shader;
        }

        const TCHAR* Format;
        if (PolyFlags & LegacyPF_Unlit)
            Format = TEXT("%s_Unlit%s");
        else if (PolyFlags & LegacyPF_AlphaTexture)
            Format = TEXT("%s_Alpha%s");
        else if (PolyFlags & LegacyPF_Masked)
            Format = TEXT("%s_Masked%s");
        else if (PolyFlags & LegacyPF_Modulated)
            Format = TEXT("%s_Modulated%s");
        else if (PolyFlags & LegacyPF_Translucent)
            Format = TEXT("%s_Translucent%s");
        else if (bTwoSided)
            Format = TEXT("%s_TwoTwoSided%s"); // faithful: the Xbox name really says TwoTwoSided
        else
            return Material;

        const FString Name = FString::Printf(Format, Material->GetName(), (PolyFlags & (LegacyPF_Unlit | LegacyPF_AlphaTexture | LegacyPF_Masked | LegacyPF_Modulated | LegacyPF_Translucent)) ? TwoSidedText : TEXT(""));
        if (UShader* Found = FindShader(Name))
            return Found;

        UShader* Shader = MakeShader(Material->GetOuter(), Name);
        UMaterial* AsMaterial = static_cast<UMaterial*>(Material);
        if (PolyFlags & LegacyPF_Unlit)
            Shader->SelfIllumination = AsMaterial;
        else
        {
            if (PolyFlags & LegacyPF_AlphaTexture)
                Shader->Opacity = AsMaterial;
            else if (PolyFlags & LegacyPF_Masked)
            {
                Shader->Opacity = AsMaterial;
                Shader->OutputBlending = 1;
            }
            else if (PolyFlags & LegacyPF_Modulated)
                Shader->OutputBlending = 2;
            else if (PolyFlags & LegacyPF_Translucent)
                Shader->OutputBlending = 3;
            Shader->Diffuse = AsMaterial;
        }
        Shader->TwoSided = bTwoSided;
        return Shader;
    }

    // the old vertex and index objects hold 0x2c byte vertices at +0x38 and WORD indices at +0x2c.
    // their classes are unknown; only packages before version 81 reach this and the shipped ones are all 133 or later.
    const BYTE* LegacyVertexData(UObject*)
    {
        NOT_DECOMPILED(0x000987d9);
        return nullptr;
    }

    const _WORD* LegacyIndexData(UObject*)
    {
        NOT_DECOMPILED(0x000987d9);
        return nullptr;
    }

    void AddLegacyTriangle(UStaticMesh* Mesh, const BYTE* Vertices, const FStaticMeshSection& Section, const INT* Indices)
    {
        FStaticMeshTriangle& Triangle = Mesh->RawTriangles[Mesh->RawTriangles.AddZeroed()];
        new(&Triangle) FStaticMeshTriangle();
        Triangle.SmoothingMask = 0;
        Triangle.NumUVs = 1;
        Triangle.LegacyMaterial = reinterpret_cast<UObject*>(static_cast<PTRINT>(Section.Unknown0));
        for (INT i = 0; i < 3; i++)
        {
            const BYTE* Vertex = Vertices + Indices[i] * 0x2c;
            Triangle.Vertices[i] = *reinterpret_cast<const FVector*>(Vertex);
            Triangle.UVs[i][0].U = *reinterpret_cast<const FLOAT*>(Vertex + 0x1c);
            Triangle.UVs[i][0].V = *reinterpret_cast<const FLOAT*>(Vertex + 0x20);
            Triangle.Colors[i] = FColor(255, 255, 255, 255);
        }
    }
}

void UStaticMesh::PostLoad()
{
    Super::PostLoad();
    ShaderUsage = 0;

    if (InternalVersion == -1)
    {
        if (RawTriangles.Num() == 0)
            RawTriangles.Load();
        for (INT s = 0; s < Sections.Num(); s++)
        {
            const FStaticMeshSection& Section = Sections[s];
            const BYTE* Vertices = LegacyVertexData(Unknown188);
            const _WORD* Index = LegacyIndexData(Unknown18C);
            if (!Section.IsStrip)
            {
                for (INT t = 0; t < Section.NumTriangles; t++)
                {
                    const INT First = Section.FirstIndex + t * 3;
                    const INT Indices[3] = { Index[First], Index[First + 1], Index[First + 2] };
                    AddLegacyTriangle(this, Vertices, Section, Indices);
                }
            }
            else
            {
                for (INT t = 0; t < Section.NumPrimitives; t++)
                {
                    const INT First = Section.FirstIndex + t;
                    const INT Indices[3] =
                    {
                        (t & 1) ? Index[First + 1] : Index[First],
                        (t & 1) ? Index[First] : Index[First + 1],
                        Index[First + 2],
                    };
                    if (Indices[0] != Indices[1] && Indices[1] != Indices[2] && Indices[0] != Indices[2])
                        AddLegacyTriangle(this, Vertices, Section, Indices);
                }
            }
        }
    }

    Unknown188 = nullptr;
    Unknown18C = nullptr;
    Unknown190 = nullptr;

    if (InternalVersion < 7 && InternalVersion != -1)
    {
        if (RawTriangles.Num() == 0)
            RawTriangles.Load();
        UObject* LastMaterial = nullptr;
        DWORD LastFlags = 0;
        UObject* Converted = nullptr;
        for (INT i = 0; i < RawTriangles.Num(); i++)
        {
            FStaticMeshTriangle& Triangle = RawTriangles[i];
            if (!Triangle.LegacyMaterial)
                continue;
            if (Triangle.LegacyMaterial != LastMaterial || Triangle.LegacyPolyFlags != LastFlags)
            {
                Converted = ConvertLegacyMaterial(Triangle.LegacyMaterial, Triangle.LegacyPolyFlags);
                LastMaterial = Triangle.LegacyMaterial;
                LastFlags = Triangle.LegacyPolyFlags;
            }
            if (LastMaterial != Converted)
            {
                Triangle.LegacyPolyFlags = 0;
                Triangle.LegacyMaterial = Converted;
            }
        }
    }

    if (InternalVersion < 8)
    {
        if (RawTriangles.Num() == 0)
            RawTriangles.Load();
        INT MaterialIndex = -1;
        for (INT i = 0; i < RawTriangles.Num(); i++)
        {
            FStaticMeshTriangle& Triangle = RawTriangles[i];
            if (MaterialIndex == -1 || Triangle.LegacyMaterial != Materials[MaterialIndex].Material)
            {
                MaterialIndex = Materials.Add();
                Materials[MaterialIndex].Material = static_cast<UMaterial*>(Triangle.LegacyMaterial);
                Materials[MaterialIndex].EnableCollision = 0;
                Materials[MaterialIndex].Unknown8 = 0;
            }
            Triangle.MaterialIndex = MaterialIndex;
            Triangle.LegacyMaterial = nullptr;
        }
    }

    // InternalVersion < 9 called an empty function here (0x00052bf0)

    // 5 is the xbox triangle list. port: the pc (engine 0x105260a0) compiles no push buffer here. the port's is its
    // own copy of the section's indices, which its renderer reads back (FPortRenderInterface::SetupPushPasses), so it
    // draws the same triangles as the index buffer. it can go once the pc's mesh drawing (RenderStaticMesh,
    // 0x104c3510) is ported and the renderer draws from the index buffer.
    for (INT i = 0; i < Sections.Num(); i++)
    {
        FStaticMeshSection& Section = Sections[i];
        Section.Unknown14 = Section.NumPrimitives
            ? CompilePushBuffer(5, Section.NumPrimitives * 3, &IndexBuffer.Indices[Section.FirstIndex], 0)
            : nullptr;
    }

    KCacheDefaultStaticMeshGeometry(this);
}

FArchive& operator<<(FArchive& Ar, FStaticMeshSection& S)
{
    Ar << S.IsStrip << S.FirstIndex << S.MinVertexIndex << S.MaxVertexIndex << S.NumTriangles << S.NumPrimitives;
    if (S.Unknown14)
        static_cast<FCompiledPushBuffer*>(S.Unknown14)->Serialize(Ar);
    return Ar;
}

// 0x000990bb
FArchive& operator<<(FArchive& Ar, FStaticMeshVertexStream& S)
{
    S.FRenderResource::Serialize(Ar);
    SerializeStreamData(Ar, S.Vertices);
    return Ar << S.Revision;
}

// 0x00098e34
FArchive& operator<<(FArchive& Ar, FStaticMeshColorStream& S)
{
    S.FRenderResource::Serialize(Ar);
    SerializeStreamData(Ar, S.Colors);
    return Ar << S.Revision;
}

// 0x00098799
FArchive& operator<<(FArchive& Ar, FStaticMeshUVStream& S)
{
    S.FRenderResource::Serialize(Ar);
    SerializeStreamData(Ar, S.UVs);
    return Ar << S.CoordinateIndex << S.Revision;
}

// 0x00098e5d
FArchive& operator<<(FArchive& Ar, FStaticMeshTangentStream& S)
{
    S.FRenderResource::Serialize(Ar);
    Ar << S.Tangents;
    return Ar << S.Revision;
}

// 0x00095ea3
FArchive& operator<<(FArchive& Ar, FStaticMeshTriangle& T)
{
    if (Ar.Ver() < 111)
    {
        // one uv channel and white vertex colours
        FUntransformedVertex V[3];
        Ar << V[0] << V[1] << V[2];
        for (INT i = 0; i < 3; i++)
        {
            T.Vertices[i] = V[i].Position;
            T.UVs[i][0].U = V[i].U;
            T.UVs[i][0].V = V[i].V;
            T.Colors[i].R = T.Colors[i].G = T.Colors[i].B = T.Colors[i].A = 255;
        }
        T.NumUVs = 1;
    }
    else
    {
        Ar << T.Vertices[0] << T.Vertices[1] << T.Vertices[2];
        Ar << T.NumUVs;
        if (Ar.Ver() >= 124)
            Ar << T.Unknown24[0] << T.Unknown24[1] << T.Unknown24[2];
        for (INT i = 0; i < T.NumUVs; i++)
            Ar << T.UVs[0][i] << T.UVs[1][i] << T.UVs[2][i];
        Ar << T.Colors[0] << T.Colors[1] << T.Colors[2];
    }

    if (Ar.Ver() < 112)
    {
        BYTE Skipped[12];
        Ar.Serialize(Skipped, sizeof(Skipped));
        Ar << T.LegacyMaterial << T.LegacyPolyFlags;
    }
    else
    {
        Ar << T.MaterialIndex;
    }
    return Ar << T.SmoothingMask;
}

// ---------------------------------------------------------------------------------------------- static meshes

// 0x001937f7. the mesh's box turned with the actor, grown by the collision model and the actor's karma model.
FBox UStaticMesh::GetCollisionBoundingBox(const AActor* Owner) const
{
    FBox Box;
    if (!Owner->bUseCylinderCollision)
    {
        const FMatrix LocalToWorld = Owner->LocalToWorld();
        Box = FBox();
        for (INT X = 0; X < 2; X++)
            for (INT Y = 0; Y < 2; Y++)
                for (INT Z = 0; Z < 2; Z++)
                {
                    const FVector Corner(X ? BoundingBox.Max.X : BoundingBox.Min.X, Y ? BoundingBox.Max.Y : BoundingBox.Min.Y,
                        Z ? BoundingBox.Max.Z : BoundingBox.Min.Z);
                    Box += LocalToWorld.TransformFVector(Corner);
                }
        if (CollisionModel)
            Box += CollisionModel->GetCollisionBoundingBox(Owner);
    }
    else
    {
        Box = UPrimitive::GetCollisionBoundingBox(Owner);
    }
    if (Owner->bBlockKarma)
    {
        if (McdModel* Model = Owner->getKModel())
        {
            FLOAT KMin[3], KMax[3];
            McdModelGetAABB(Model, KMin, KMax);
            FBox KBox;
            KBox.Min = KME2UPosition(KMin);
            KBox.Max = KME2UPosition(KMax);
            KBox.IsValid = 1;
            Box += KBox;
        }
    }
    return Box;
}

// 0x00095a27
void UStaticMesh::StaticConstructor()
{
    UClass* Class = GetClass();
    new(Class, TEXT("TypeOfMaterial"), RF_Public) UByteProperty(CPP_PROPERTY(TypeOfMaterial), TEXT(""), CPF_Edit);
    new(Class, TEXT("UseSimpleLineCollision"), RF_Public) UBoolProperty(CPP_PROPERTY(UseSimpleLineCollision), TEXT(""), CPF_Edit);
    new(Class, TEXT("UseSimpleBoxCollision"), RF_Public) UBoolProperty(CPP_PROPERTY(UseSimpleBoxCollision), TEXT(""), CPF_Edit);
    new(Class, TEXT("UseSimpleKarmaCollision"), RF_Public) UBoolProperty(CPP_PROPERTY(UseSimpleKarmaCollision), TEXT(""), CPF_Edit);
    new(Class, TEXT("UseVertexColor"), RF_Public) UBoolProperty(CPP_PROPERTY(UseVertexColor), TEXT(""), CPF_Edit);
    new(Class, TEXT("ShaderUsage"), RF_Public) UByteProperty(CPP_PROPERTY(ShaderUsage), TEXT(""), CPF_Transient);
    new(Class, TEXT("UseCollisionForBakedShadowsOnly"), RF_Public) UBoolProperty(CPP_PROPERTY(UseCollisionForBakedShadowsOnly), TEXT(""), CPF_EditConst);
    new(Class, TEXT("LoadVertexColorInGame"), RF_Public) UBoolProperty(CPP_PROPERTY(LoadVertexColorInGame), TEXT(""), CPF_Edit);
    new(Class, TEXT("AlwaysBuildBumpData"), RF_Public) UBoolProperty(CPP_PROPERTY(AlwaysBuildBumpData), TEXT(""), CPF_Edit);

    // the Materials elements, described for script
    UStruct* MaterialStruct = new(Class, TEXT("StaticMeshMaterial")) UStruct(nullptr);
    new(MaterialStruct, TEXT("Material"), RF_Public) UObjectProperty(static_cast<INT>(offsetof(FStaticMeshMaterial, Material)), TEXT(""), CPF_Edit, UMaterial::StaticClass());
    new(MaterialStruct, TEXT("EnableCollision"), RF_Public) UBoolProperty(static_cast<INT>(offsetof(FStaticMeshMaterial, EnableCollision)), TEXT(""), CPF_Edit);
    MaterialStruct->PropertiesSize = sizeof(FStaticMeshMaterial);
    // port: the struct holds a pointer, which needs 8-byte alignment on 64-bit targets
    MaterialStruct->MinAlignment = alignof(FStaticMeshMaterial);
    FArchive ArDummy;
    MaterialStruct->Link(ArDummy, 0);

    UArrayProperty* MaterialsProperty = new(Class, TEXT("Materials"), RF_Public) UArrayProperty(CPP_PROPERTY(Materials), TEXT(""), CPF_Edit | CPF_EditConstArray);
    MaterialsProperty->Inner = new(MaterialsProperty, NAME_None, RF_Public) UStructProperty(0, TEXT(""), CPF_Edit, MaterialStruct);

    UseSimpleLineCollision = 1;
    UseSimpleBoxCollision = 1;
    UseSimpleKarmaCollision = 1;
    TypeOfMaterial = 0;
    UseVertexColor = 0;
    LoadVertexColorInGame = 0;
    AlwaysBuildBumpData = 0;
    ShaderUsage = 0;
}

void KTermStaticMeshKarma(UStaticMesh* StaticMesh);

// 0x0009546f. the xbox calls the empty 0x00052bf0 when something changed; the pc would rebuild the mesh here.
void UStaticMesh::PostEditChange()
{
    UObject::PostEditChange();
    for (INT i = 0; i < Materials.Num(); i++)
    {
        FStaticMeshMaterial& Entry = Materials[i];
        if (Entry.EnableCollision != Entry.Unknown8)
        {
            Entry.Unknown8 = Entry.EnableCollision;
            break;
        }
    }
}

// 0x00097474
void UStaticMesh::Rename(const TCHAR* NewName, UObject* NewOuter)
{
    if (NewOuter && CollisionModel && CollisionModel->GetOuter() == GetOuter())
        CollisionModel->Rename(CollisionModel->GetName(), NewOuter);
    UObject::Rename(NewName, NewOuter);
}

// 0x000954f8. the karma shapes are only freed outside the exit purge.
void UStaticMesh::Destroy()
{
    KTermStaticMeshKarma(this);
    if (KarmaProps && !GIsGarbageCollecting)
    {
        delete KarmaProps;
        KarmaProps = nullptr;
    }
    for (INT i = 0; i < Sections.Num(); i++)
    {
        delete static_cast<FCompiledPushBuffer*>(Sections[i].Unknown14);
        Sections[i].Unknown14 = nullptr;
    }
    UObject::Destroy();
}

// 0x00099217
void UStaticMesh::Serialize(FArchive& Ar)
{
    if (Ar.Ver() < 85)
        UObject::Serialize(Ar);
    else
        Super::Serialize(Ar);

    if (Ar.Ver() < 92)
        Ar << Unknown188 << Unknown18C;
    Ar << Sections;
    Ar << BoundingBox;
    if (Ar.Ver() < 74)
    {
        UObject* Skipped = nullptr;
        Ar << Skipped;
    }
    if (Ar.Ver() < 92)
    {
        TArray<FStaticMeshLegacyMaterial> OldMaterials;
        Ar << OldMaterials;
        BYTE Skipped[0x30];
        Ar.Serialize(Skipped, sizeof(Skipped));
    }
    if (Ar.Ver() >= 74)
    {
        if (Ar.Ver() < 112)
        {
            TArray<FStaticMeshLegacyCollision> OldCollision;
            Ar << OldCollision;
        }
        if (Ar.Ver() < 92)
        {
            INT Skipped;
            Ar << Skipped;
        }
    }

    if (Ar.Ver() >= 112)
    {
        Ar << VertexStream;
        if (Ar.Ver() >= 155)
            Ar << AlwaysBuildBumpData;
        if (Ar.Ver() >= 149)
            Ar << LoadVertexColorInGame;
        // vertex colours are read past unless the mesh asks for them
        if (!LoadVertexColorInGame)
        {
            FStaticMeshColorStream Skipped;
            Ar << Skipped;
        }
        else
        {
            Ar << ColorStream;
        }
        Ar << AlphaStream;
        Ar << UVStreams;
        Ar << IndexBuffer;
        Ar << WireframeIndexBuffer;
        Ar << CollisionModel;
        WireframeIndexBuffer.Indices.Empty();

        if (Ar.Ver() < 133)
        {
            TArray<FStaticMeshLegacyCollisionTriangle> OldTriangles;
            TArray<FStaticMeshLegacyCollisionNode> OldNodes;
            Ar << OldTriangles;
            Ar << OldNodes;
        }
        else
        {
            if (Ar.Ver() >= 150)
                Ar << UseCollisionForBakedShadowsOnly;
            UseCollisionForBakedShadowsOnly = 1;
            // from version 148 the collision data is read past
            const bool SkipCollision = Ar.Ver() >= 148;
            Ar.ArSkipObjectRefs = SkipCollision;
            Ar << CollisionTriangles;
            Ar.ArSkipObjectRefs = SkipCollision;
            Ar << CollisionNodes;
            Ar.ArSkipObjectRefs = SkipCollision;
            Ar.Serialize(&CollisionScale, sizeof(CollisionScale));
            Ar.ArSkipObjectRefs = false;
        }
        if (Ar.Ver() < 114)
            Ar << UseSimpleLineCollision << UseSimpleBoxCollision << UseVertexColor;
        if (Ar.LicenseeVer() >= 1)
            Ar << TangentStream;
    }

    if (Ar.Ver() >= 77 && Ar.Ver() < 92)
        Ar << Unknown190;

    if (Ar.Ver() >= 79)
    {
        if (Ar.Ver() < 97)
        {
            // stored as a plain array before version 97
            TArray<FStaticMeshTriangle> OldTriangles;
            OldTriangles = RawTriangles;
            Ar << OldTriangles;
            if (Ar.IsLoading())
            {
                const INT Count = OldTriangles.Num();
                RawTriangles.Empty(Count);
                RawTriangles.AddZeroed(Count);
                for (INT i = 0; i < Count; i++)
                    RawTriangles[i] = OldTriangles[i];
            }
        }
        else
        {
            // the raw triangles always stay in the file until asked for
            const UBOOL SavedLazyLoad = GLazyLoad;
            GLazyLoad = 1;
            RawTriangles.Serialize(Ar);
            GLazyLoad = SavedLazyLoad;
        }
    }

    if (Ar.Ver() < 81)
    {
        InternalVersion = -1;
    }
    else if (Ar.IsLoading())
    {
        Ar << InternalVersion;
    }
    else if (Ar.IsSaving())
    {
        InternalVersion = 9;
        Ar << InternalVersion;
    }
    if (Ar.Ver() >= 100)
        Ar << KarmaProps;
    if (Ar.Ver() >= 120)
        Ar << Unknown184;
    if (Ar.Ver() >= 145)
        Ar << TypeOfMaterial;
    if (Ar.Ver() >= 148 && Ar.Ver() < 150)
    {
        Ar << UseCollisionForBakedShadowsOnly;
        UseCollisionForBakedShadowsOnly = 1;
    }
}

// ---------------------------------------------------------------------------------------------- static mesh instance

// 0x000991b5
void UStaticMeshInstance::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    if (Ar.Ver() < 112)
    {
        TArray<FRawColorStream> OldStreams;
        Ar << OldStreams;
    }
    else
    {
        Ar << Unknown30;
    }
    if (Ar.Ver() >= 110)
        Ar << Unknown28;
    if (Ar.Ver() >= 147)
        Ar << Unknown48;
}

namespace
{
    // the per owner triangle and vertex cache the box and point checks keep in GCache
    struct FCollisionTriCache
    {
        INT    bValid;
        FPlane Plane;
        INT    QueryTag;
    };

    struct FCollisionVertCache
    {
        INT     bValid;
        FVector Position;
    };

    struct FCollisionCache
    {
        AActor*              Owner;
        UStaticMesh*         Mesh;
        FMatrix              LocalToWorld;
        FMatrix              WorldToLocal;
        FLOAT                Determinant;
        FCollisionTriCache*  Tris;
        FCollisionVertCache* Verts;
        INT                  QueryCount;

        // 0x00192710. the determinant is written out longhand on the xbox.
        void UpdateMatrices()
        {
            LocalToWorld = Owner->LocalToWorld();
            WorldToLocal = Owner->WorldToLocal();
            const FMatrix& M = LocalToWorld;
            const FLOAT A = M.M[2][2] * M.M[3][3] - M.M[3][2] * M.M[2][3];
            const FLOAT B = M.M[3][3] * M.M[1][2] - M.M[3][2] * M.M[1][3];
            const FLOAT C = M.M[2][3] * M.M[1][2] - M.M[2][2] * M.M[1][3];
            const FLOAT D = M.M[3][3] * M.M[0][2] - M.M[3][2] * M.M[0][3];
            const FLOAT E = M.M[2][3] * M.M[0][2] - M.M[2][2] * M.M[0][3];
            const FLOAT F = M.M[1][3] * M.M[0][2] - M.M[1][2] * M.M[0][3];
            Determinant = ((A * M.M[1][1] - M.M[2][1] * B) + M.M[3][1] * C) * M.M[0][0]
                - ((A * M.M[0][1] - M.M[2][1] * D) + M.M[3][1] * E) * M.M[1][0]
                + ((B * M.M[0][1] - D * M.M[1][1]) + M.M[3][1] * F) * M.M[2][0]
                - ((C * M.M[0][1] - E * M.M[1][1]) + M.M[2][1] * F) * M.M[3][0];
        }

        // 0x00192880
        void Init(AActor* InOwner, UStaticMesh* InMesh)
        {
            Owner = InOwner;
            Mesh = InMesh;
            UpdateMatrices();
            Tris = reinterpret_cast<FCollisionTriCache*>(this + 1);
            Verts = reinterpret_cast<FCollisionVertCache*>(Tris + Mesh->CollisionTriangles.Num());
            QueryCount = 0;
            for (INT i = 0; i < Mesh->CollisionTriangles.Num(); i++)
            {
                Tris[i].bValid = 0;
                Tris[i].QueryTag = 0;
            }
            for (INT i = 0; i < Mesh->VertexStream.Vertices.Num(); i++)
                Verts[i].bValid = 0;
        }

        const FVector& WorldVertex(INT Index)
        {
            FCollisionVertCache& Vert = Verts[Index];
            if (!Vert.bValid)
            {
                Vert.bValid = Owner->bStatic;
                Vert.Position = LocalToWorld.TransformFVector(Mesh->VertexStream.Vertices[Index].Position);
            }
            return Vert.Position;
        }
    };

    // 0x00192935
    INT CollisionCacheSize(UStaticMesh* Mesh)
    {
        return sizeof(FCollisionCache) + Mesh->VertexStream.Vertices.Num() * sizeof(FCollisionVertCache)
            + Mesh->CollisionTriangles.Num() * sizeof(FCollisionTriCache);
    }

    // what the box check moves through the triangle tests. 0x00192a2e fills it.
    struct FBoxSweep
    {
        FVector Start;
        FVector End;
        FVector Extent;
        FVector Normal;
        FLOAT   MinTime;
        FLOAT   MaxTime;
        INT     bHit;

        // 0x00192a8e. 0 once the box is known to miss.
        UBOOL ClipTo(const FPlane& Plane)
        {
            const FLOAT D0 = (Start | FVector(Plane.X, Plane.Y, Plane.Z)) - Plane.W;
            const FLOAT Radius = Abs(Extent.Z * Plane.Z) + Abs(Extent.Y * Plane.Y) + Abs(Plane.X * Extent.X);
            const FLOAT D1 = (End | FVector(Plane.X, Plane.Y, Plane.Z)) - Plane.W;
            if (!(D0 - D1 > 0.00001f))
            {
                if (D0 - D1 < -0.00001f)
                {
                    const FLOAT Time = (Radius - D0) / (D1 - D0);
                    if (Time < MaxTime)
                        MaxTime = Time;
                }
                else if (Radius < D0 && Radius < D1)
                {
                    return 0;
                }
            }
            else
            {
                const FLOAT Time = (Radius - D0) / (D1 - D0);
                if (MinTime < Time)
                {
                    MinTime = Time;
                    Normal = FVector(Plane.X, Plane.Y, Plane.Z);
                    bHit = 1;
                }
            }
            return MinTime < MaxTime && MaxTime > 0.f;
        }
    };

    // what the point check moves through the triangle tests. 0x00192958 fills it.
    struct FPointOverlap
    {
        FVector Location;
        FVector Extent;
        FVector Normal;
        FLOAT   Best;

        // 0x00192989
        UBOOL ClipTo(const FPlane& Plane)
        {
            const FVector N(Plane.X, Plane.Y, Plane.Z);
            const FLOAT Depth = (Abs(Extent.Z * N.Z) + Abs(Extent.Y * N.Y) + Abs(Extent.X * N.X)) - ((Location | N) - Plane.W);
            if (Depth < Best)
            {
                Normal = N;
                Best = Depth;
            }
            return Depth > 0.f;
        }
    };

    // 0x00192da4 and 0x00193066
    template <typename T>
    UBOOL ClipToBox(T& Test, const FBox& Box)
    {
        return Test.ClipTo(FPlane(-1.f, 0.f, 0.f, -Box.Min.X)) && Test.ClipTo(FPlane(1.f, 0.f, 0.f, Box.Max.X))
            && Test.ClipTo(FPlane(0.f, -1.f, 0.f, -Box.Min.Y)) && Test.ClipTo(FPlane(0.f, 1.f, 0.f, Box.Max.Y))
            && Test.ClipTo(FPlane(0.f, 0.f, -1.f, -Box.Min.Z)) && Test.ClipTo(FPlane(0.f, 0.f, 1.f, Box.Max.Z));
    }

    // 0x00192eee and 0x001931b0. the plane through Point holding Edge and Axis, turned to face Inside.
    template <typename T>
    UBOOL ClipToEdge(T& Test, const FVector& Point, const FVector& Edge, const FVector& Inside, const FVector& Axis)
    {
        FVector N(Edge.Z * Axis.Y - Edge.Y * Axis.Z, Edge.X * Axis.Z - Edge.Z * Axis.X, Edge.Y * Axis.X - Edge.X * Axis.Y);
        N = N * (1.f / appSqrt(N.X * N.X + N.Y * N.Y + N.Z * N.Z));
        if ((Inside | N) < 0.f)
            N = N * -1.f;
        return Test.ClipTo(FPlane(N.X, N.Y, N.Z, Point | N));
    }

    // 0x00193a26 and 0x00194217
    template <typename T>
    UBOOL ClipToTriangle(FCollisionCache* Cache, const FStaticMeshCollisionTriangle& Tri, INT TriIndex, T& Test)
    {
        FCollisionTriCache& Entry = Cache->Tris[TriIndex];
        if (!Entry.bValid)
        {
            Entry.bValid = Cache->Owner->bStatic;
            const FVector& V0 = Cache->WorldVertex(Tri.VertexIndices[0]);
            const FVector& V1 = Cache->WorldVertex(Tri.VertexIndices[1]);
            const FVector& V2 = Cache->WorldVertex(Tri.VertexIndices[2]);
            FVector N = (V1 - V2) ^ (V0 - V2);
            const FLOAT SizeSquared = N.X * N.X + N.Y * N.Y + N.Z * N.Z;
            if (SizeSquared != 0.f)
                N = N * (1.f / appSqrt(SizeSquared));
            Entry.Plane = FPlane(N.X, N.Y, N.Z, V2 | N);
            if (Cache->Determinant < 0.f)
                Entry.Plane = FPlane(-Entry.Plane.X, -Entry.Plane.Y, -Entry.Plane.Z, -Entry.Plane.W);
        }

        const FPlane Plane = Entry.Plane;
        FVector Verts[3] = { Cache->WorldVertex(Tri.VertexIndices[0]), Cache->WorldVertex(Tri.VertexIndices[1]),
            Cache->WorldVertex(Tri.VertexIndices[2]) };
        if (Cache->Determinant < 0.f)
        {
            const FVector Swap = Verts[0];
            Verts[0] = Verts[2];
            Verts[2] = Swap;
        }

        FBox Box(nullptr, 0);
        Box += Verts[0];
        Box += Verts[1];
        Box += Verts[2];
        if (!ClipToBox(Test, Box) || !Test.ClipTo(Plane) || !Test.ClipTo(FPlane(-Plane.X, -Plane.Y, -Plane.Z, -Plane.W)))
            return 0;

        const FVector N(Plane.X, Plane.Y, Plane.Z);
        for (INT i = 0; i < 3; i++)
        {
            const FVector Edge = Verts[(i + 1) % 3] - Verts[i];
            const FVector Inside = N ^ Edge;
            if ((Edge.Y != 0.f || Edge.Z != 0.f) && !ClipToEdge(Test, Verts[i], Edge, Inside, FVector(1.f, 0.f, 0.f)))
                return 0;
            if ((Edge.X != 0.f || Edge.Z != 0.f) && !ClipToEdge(Test, Verts[i], Edge, Inside, FVector(0.f, 1.f, 0.f)))
                return 0;
            if ((Edge.X != 0.f || Edge.Y != 0.f) && !ClipToEdge(Test, Verts[i], Edge, Inside, FVector(0.f, 0.f, 1.f)))
                return 0;
        }
        return 1;
    }

    UMaterial* TriangleMaterial(AActor* Owner, UStaticMesh* Mesh, INT Index)
    {
        UMaterial* Material = Owner->GetSkin(Index);
        if (!Material)
            Material = Mesh->Materials[Index].Material;
        if (!Material)
            Material = static_cast<UMaterial*>(UMaterial::StaticClass()->GetDefaultObject())->DefaultMaterial;
        return Material;
    }

    // one axis of the slab test against a node's bounds. false when the line leaves without reaching them.
    UBOOL SlabAxis(FLOAT Min, FLOAT Max, FLOAT Start, FLOAT Dir, FLOAT Inverse, FLOAT& Time, UBOOL& bInside)
    {
        Time = 0.f;
        if (Min <= Start)
        {
            if (Start <= Max)
                return 1;
            if (Dir >= 0.f)
                return 0;
            Time = (Max - Start) * Inverse;
        }
        else
        {
            if (Dir <= 0.f)
                return 0;
            Time = (Min - Start) * Inverse;
        }
        bInside = 0;
        return 1;
    }

    // whether a line can touch these bounds, shared by the line and box walks
    UBOOL LineTouchesBounds(const FVector& Min, const FVector& Max, const FVector& Start, const FVector& Dir, const FVector& Inverse)
    {
        UBOOL bInside = 1;
        FLOAT TimeX, TimeY, TimeZ;
        if (!SlabAxis(Min.X, Max.X, Start.X, Dir.X, Inverse.X, TimeX, bInside)
            || !SlabAxis(Min.Y, Max.Y, Start.Y, Dir.Y, Inverse.Y, TimeY, bInside)
            || !SlabAxis(Min.Z, Max.Z, Start.Z, Dir.Z, Inverse.Z, TimeZ, bInside))
        {
            return 0;
        }
        if (bInside)
            return 1;

        FLOAT Time = TimeZ > TimeY ? TimeZ : TimeY;
        if (TimeX > Time)
            Time = TimeX;
        if (Time < 0.f || Time > 1.f)
            return 0;
        const FVector P = Start + Dir * Time;
        return P.X > Min.X - 0.1f && P.X < Max.X + 0.1f && P.Y > Min.Y - 0.1f && P.Y < Max.Y + 0.1f
            && P.Z > Min.Z - 0.1f && P.Z < Max.Z + 0.1f;
    }

    FVector NodeBound(const _WORD* Bounds, const FVector& Scale)
    {
        return FVector(static_cast<FLOAT>(static_cast<SWORD>(Bounds[0])) * Scale.X,
            static_cast<FLOAT>(static_cast<SWORD>(Bounds[1])) * Scale.Y,
            static_cast<FLOAT>(static_cast<SWORD>(Bounds[2])) * Scale.Z);
    }

    struct FLineTreeCheck
    {
        FCheckResult* Result;
        AActor*       Owner;
        UStaticMesh*  Mesh;
        FVector       LocalStart;
        FVector       LocalEnd;
        FVector       Dir;
        FVector       Inverse;

        // 0x00192bb7
        FLineTreeCheck(FCheckResult& InResult, AActor* InOwner, UStaticMesh* InMesh, const FVector& Start, const FVector& End)
            : Result(&InResult), Owner(InOwner), Mesh(InMesh)
        {
            const FMatrix ToLocal = Owner->WorldToLocal();
            LocalStart = ToLocal.TransformFVector(Start);
            LocalEnd = ToLocal.TransformFVector(End);
            Dir = LocalEnd - LocalStart;
            Inverse = FVector(1.f / Dir.X, 1.f / Dir.Y, 1.f / Dir.Z);
        }

        // 0x00195518
        UBOOL Walk(_WORD NodeIndex)
        {
            while (NodeIndex != 0xffff)
            {
                const FStaticMeshCollisionNode& Node = Mesh->CollisionNodes[NodeIndex];
                const FStaticMeshCollisionTriangle& Tri = Mesh->CollisionTriangles[Node.TriangleIndex];
                if (!LineTouchesBounds(NodeBound(Node.BoundsMin, Mesh->CollisionScale), NodeBound(Node.BoundsMax, Mesh->CollisionScale), LocalStart, Dir, Inverse))
                    return 0;

                const FVector Verts[3] = { Mesh->VertexStream.Vertices[Tri.VertexIndices[0]].Position,
                    Mesh->VertexStream.Vertices[Tri.VertexIndices[1]].Position,
                    Mesh->VertexStream.Vertices[Tri.VertexIndices[2]].Position };
                const FVector Raw = (Verts[1] - Verts[2]) ^ (Verts[0] - Verts[2]);
                FVector N = Raw;
                const FLOAT SizeSquared = Raw.X * Raw.X + Raw.Y * Raw.Y + Raw.Z * Raw.Z;
                if (SizeSquared != 0.f)
                    N = Raw * (1.f / appSqrt(SizeSquared));
                const FLOAT W = N | Verts[0];
                const FLOAT D0 = (LocalStart | N) - W;
                const FLOAT D1 = (LocalEnd | N) - W;

                if (D0 > -0.001f && D1 > -0.001f)
                {
                    NodeIndex = Node.ChildIndices[1];
                    continue;
                }
                if (!(D0 >= 0.001f) && !(D1 >= 0.001f))
                {
                    NodeIndex = Node.ChildIndices[0];
                    continue;
                }

                const INT Near = D0 > -0.001f;
                if (Walk(Node.ChildIndices[Near]) || Walk(Node.CoplanarIndex))
                    return 1;

                const FLOAT Time = -D0 / (D1 - D0);
                const FVector Hit = LocalStart + Dir * Time;
                UBOOL bInside = 1;
                for (INT i = 0; i < 3 && bInside; i++)
                {
                    const FVector Edge = Verts[(i + 1) % 3] - Verts[i];
                    const FVector EdgeNormal = Raw ^ Edge;
                    if (((Hit | EdgeNormal) - (Verts[i] | EdgeNormal)) >= 0.f)
                        bInside = 0;
                }
                if (!bInside)
                {
                    NodeIndex = Node.ChildIndices[1 - Near];
                    continue;
                }

                const FMatrix ToWorld = Owner->LocalToWorld();
                Result->Normal = FVector(ToWorld.M[1][0] * N.Y + ToWorld.M[2][0] * N.Z + N.X * ToWorld.M[0][0],
                    ToWorld.M[0][1] * N.X + ToWorld.M[1][1] * N.Y + ToWorld.M[2][1] * N.Z,
                    ToWorld.M[0][2] * N.X + ToWorld.M[1][2] * N.Y + ToWorld.M[2][2] * N.Z);
                Result->Time = Time;
                Result->Item = Node.TriangleIndex;
                Result->Material = TriangleMaterial(Owner, Mesh, Tri.MaterialIndex);
                return 1;
            }
            return 0;
        }
    };

    // the setup shared by the box and point checks
    struct FCachedTreeCheck
    {
        FCheckResult*          Result;
        AActor*                Owner;
        UStaticMesh*           Mesh;
        FVector                Location;
        FVector                Extent;
        FVector                LocalLocation;
        FVector                LocalExtent;
        FLOAT                  Best;
        FMemCache::FCacheItem* Item;
        FCollisionCache*       Cache;

        // 0x00193328
        FCachedTreeCheck(FCheckResult& InResult, AActor* InOwner, UStaticMesh* InMesh, const FVector& InLocation, const FVector& InExtent)
            : Result(&InResult), Owner(InOwner), Mesh(InMesh), Location(InLocation), Extent(InExtent), Best(100000.f), Item(nullptr)
        {
            const QWORD OwnerIndex = Owner ? Owner->GetIndex() : 0;
            const QWORD MeshIndex = Mesh ? Mesh->GetIndex() : 0;
            const QWORD CacheId = (MeshIndex << 32) + OwnerIndex * 0x100 + 0xe3;
            Cache = reinterpret_cast<FCollisionCache*>(GCache.Get(CacheId, Item, 16));
            if (Cache && (Cache->Owner != Owner || Cache->Mesh != Mesh))
            {
                Item->Unlock();
                GCache.Flush(CacheId);
                Cache = nullptr;
            }
            if (!Cache)
            {
                Cache = reinterpret_cast<FCollisionCache*>(GCache.Create(CacheId, Item, CollisionCacheSize(Mesh), 16));
                if (Cache)
                    Cache->Init(Owner, Mesh);
            }
            else if (!Owner->bStatic)
            {
                Cache->UpdateMatrices();
            }
            Cache->QueryCount++;

            const FMatrix& M = Cache->WorldToLocal;
            LocalLocation = M.TransformFVector(Location);
            // the local box around the extent, from all eight corners
            FBox Box(nullptr, 0);
            for (INT X = -1; X <= 1; X += 2)
                for (INT Y = -1; Y <= 1; Y += 2)
                    for (INT Z = -1; Z <= 1; Z += 2)
                        Box += M.TransformFVector(FVector(Extent.X * X, Extent.Y * Y, Extent.Z * Z));
            LocalExtent = (Box.Max - Box.Min) * 0.5f;
        }

        ~FCachedTreeCheck()
        {
            if (Item)
                Item->Unlock();
        }

        // 0x00194a08
        UBOOL WalkPoint(_WORD NodeIndex)
        {
            UBOOL bHit = 0;
            while (NodeIndex != 0xffff)
            {
                const FStaticMeshCollisionNode& Node = Mesh->CollisionNodes[NodeIndex];
                const FStaticMeshCollisionTriangle& Tri = Mesh->CollisionTriangles[Node.TriangleIndex];
                const FVector Min = NodeBound(Node.BoundsMin, Mesh->CollisionScale) - LocalExtent;
                const FVector Max = NodeBound(Node.BoundsMax, Mesh->CollisionScale) + LocalExtent;
                if (LocalLocation.X < Min.X || Max.X < LocalLocation.X || LocalLocation.Y < Min.Y || Max.Y < LocalLocation.Y
                    || LocalLocation.Z < Min.Z || Max.Z < LocalLocation.Z)
                {
                    return bHit;
                }

                const FVector V0 = Mesh->VertexStream.Vertices[Tri.VertexIndices[0]].Position;
                const FVector V1 = Mesh->VertexStream.Vertices[Tri.VertexIndices[1]].Position;
                const FVector V2 = Mesh->VertexStream.Vertices[Tri.VertexIndices[2]].Position;
                const FVector N = (V1 - V2) ^ (V0 - V2);
                const FLOAT Dist = (LocalLocation | N) - (V0 | N);
                const FLOAT Radius = Abs(LocalExtent.Z * N.Z) + Abs(LocalExtent.Y * N.Y) + Abs(LocalExtent.X * N.X);
                if (!(-Radius < Dist))
                {
                    NodeIndex = Node.ChildIndices[0];
                    continue;
                }
                if (!(Dist < Radius))
                {
                    NodeIndex = Node.ChildIndices[1];
                    continue;
                }

                const INT Near = Dist > 0.f;
                if (WalkPoint(Node.ChildIndices[Near]) || WalkPoint(Node.CoplanarIndex))
                    bHit = 1;

                FPointOverlap Overlap;
                Overlap.Location = Location;
                Overlap.Extent = Extent;
                Overlap.Best = Best;
                Overlap.Normal = Result->Normal;
                if (ClipToTriangle(Cache, Tri, Node.TriangleIndex, Overlap))
                {
                    Result->Location = Location + Overlap.Normal * Overlap.Best;
                    Result->Normal = Overlap.Normal;
                    Result->Item = Node.TriangleIndex;
                    Result->Material = TriangleMaterial(Owner, Mesh, Tri.MaterialIndex);
                    bHit = 1;
                    Best = Overlap.Best;
                }
                NodeIndex = Node.ChildIndices[1 - Near];
            }
            return bHit;
        }
    };

    struct FBoxTreeCheck : FCachedTreeCheck
    {
        FVector WorldStart;
        FVector WorldEnd;
        FVector LocalStart;
        FVector LocalEnd;
        FVector Dir;
        FVector Inverse;

        // 0x001936a5
        FBoxTreeCheck(FCheckResult& InResult, AActor* InOwner, UStaticMesh* InMesh, const FVector& Start, const FVector& End, const FVector& InExtent)
            : FCachedTreeCheck(InResult, InOwner, InMesh, Start, InExtent), WorldStart(Start), WorldEnd(End)
        {
            LocalStart = LocalLocation;
            LocalEnd = Cache->WorldToLocal.TransformFVector(End);
            Dir = LocalEnd - LocalStart;
            Inverse = FVector(1.f / Dir.X, 1.f / Dir.Y, 1.f / Dir.Z);
        }

        // 0x00194db7
        UBOOL Walk(_WORD NodeIndex)
        {
            UBOOL bHit = 0;
            while (NodeIndex != 0xffff)
            {
                const FStaticMeshCollisionNode& Node = Mesh->CollisionNodes[NodeIndex];
                const FStaticMeshCollisionTriangle& Tri = Mesh->CollisionTriangles[Node.TriangleIndex];
                const FVector Min = NodeBound(Node.BoundsMin, Mesh->CollisionScale) - LocalExtent;
                const FVector Max = NodeBound(Node.BoundsMax, Mesh->CollisionScale) + LocalExtent;
                if (!LineTouchesBounds(Min, Max, LocalStart, Dir, Inverse))
                    return bHit;

                const FVector V0 = Mesh->VertexStream.Vertices[Tri.VertexIndices[0]].Position;
                const FVector V1 = Mesh->VertexStream.Vertices[Tri.VertexIndices[1]].Position;
                const FVector V2 = Mesh->VertexStream.Vertices[Tri.VertexIndices[2]].Position;
                FVector N = (V1 - V2) ^ (V0 - V2);
                const FLOAT SizeSquared = N.X * N.X + N.Y * N.Y + N.Z * N.Z;
                if (SizeSquared != 0.f)
                    N = N * (1.f / appSqrt(SizeSquared));
                const FLOAT W = N | V0;
                const FLOAT D0 = (LocalStart | N) - W;
                const FLOAT D1 = (LocalEnd | N) - W;
                const FLOAT Radius = Abs(LocalExtent.Z * N.Z) + Abs(LocalExtent.Y * N.Y) + Abs(LocalExtent.X * N.X);

                if (!(-Radius < D0) && !(-Radius < D1))
                {
                    NodeIndex = Node.ChildIndices[0];
                    continue;
                }
                if (!(D0 < Radius) && !(D1 < Radius))
                {
                    NodeIndex = Node.ChildIndices[1];
                    continue;
                }

                const INT Near = D1 <= D0;
                if (Walk(Node.ChildIndices[Near]))
                {
                    const FLOAT Dist = ((LocalStart + Dir * Result->Time) | N) - W;
                    bHit = 1;
                    if (Near == 0)
                    {
                        if (!(-Radius < Dist) && Dist != -Radius)
                            return 1;
                    }
                    else if (!(Dist < Radius) && Dist != Radius)
                    {
                        return 1;
                    }
                }
                if (Walk(Node.CoplanarIndex))
                    bHit = 1;

                FCollisionTriCache& Entry = Cache->Tris[Node.TriangleIndex];
                if (Entry.QueryTag != Cache->QueryCount)
                {
                    FBoxSweep Sweep;
                    Sweep.Start = WorldStart;
                    Sweep.End = WorldEnd;
                    Sweep.Extent = Extent;
                    Sweep.Normal = FVector(0.f, 0.f, 0.f);
                    Sweep.MinTime = -1.f;
                    Sweep.MaxTime = Result->Time;
                    Sweep.bHit = 0;
                    if (ClipToTriangle(Cache, Tri, Node.TriangleIndex, Sweep) && Sweep.bHit)
                    {
                        Result->Normal = Sweep.Normal;
                        Result->Time = Sweep.MinTime;
                        Result->Item = Node.TriangleIndex;
                        Result->Material = TriangleMaterial(Owner, Mesh, Tri.MaterialIndex);
                        bHit = 1;
                    }
                    Entry.QueryTag = Cache->QueryCount;
                }

                UBOOL bBelow = 1;
                UBOOL bAbove = 1;
                if (bHit)
                {
                    const FLOAT Dist = ((LocalStart + Dir * Result->Time) | N) - W;
                    bAbove = D0 <= Radius || Dist <= Radius;
                    bBelow = -Radius <= D0 || -Radius <= Dist;
                }
                if (!(Near == 0 ? bBelow : bAbove))
                    return bHit;
                NodeIndex = Node.ChildIndices[1 - Near];
            }
            return bHit;
        }
    };

    UBOOL LineCheckCollisionTree(FCheckResult& Result, AActor* Owner, UStaticMesh* Mesh, const FVector& Start, const FVector& End)
    {
        return FLineTreeCheck(Result, Owner, Mesh, Start, End).Walk(0);
    }

    UBOOL BoxCheckCollisionTree(FCheckResult& Result, AActor* Owner, UStaticMesh* Mesh, const FVector& Start, const FVector& End,
        const FVector& Extent)
    {
        FBoxTreeCheck Check(Result, Owner, Mesh, Start, End, Extent);
        return Check.Walk(0);
    }

    UBOOL PointCheckCollisionTree(FCheckResult& Result, AActor* Owner, UStaticMesh* Mesh, const FVector& Location,
        const FVector& Extent)
    {
        FCachedTreeCheck Check(Result, Owner, Mesh, Location, Extent);
        return Check.WalkPoint(0);
    }
}

UBOOL UStaticMesh::LineCheck(FCheckResult& Result, AActor* Owner, const FVector& End, const FVector& Start, const FVector& Extent, DWORD ExtraNodeFlags, DWORD TraceFlags)
{
    const UBOOL bZeroExtent = Extent == FVector(0.f, 0.f, 0.f);
    UBOOL bHit = 0;
    // 0x100 asks for the triangles even when the mesh has simple collision
    const UBOOL bSimple = bZeroExtent ? UseSimpleLineCollision : UseSimpleBoxCollision;
    if (Owner->bUseCylinderCollision)
    {
        bHit = UPrimitive::LineCheck(Result, Owner, End, Start, Extent, ExtraNodeFlags, TraceFlags) == 0;
    }
    else if (CollisionModel && bSimple && !(TraceFlags & 0x100))
    {
        bHit = CollisionModel->LineCheck(Result, Owner, End, Start, Extent, ExtraNodeFlags, TraceFlags) == 0;
    }
    else
    {
        // simple collision without a collision model never hits
        if (!CollisionNodes.Num() || (bSimple && !(TraceFlags & 0x100)))
            return 1;
        Result.Time = 1.f;
        FPortZone PortZone(PZ_LineStaticMesh, GetFName().GetIndex(), 0);
        if (bZeroExtent)
            bHit = LineCheckCollisionTree(Result, Owner, this, Start, End);
        else
            bHit = BoxCheckCollisionTree(Result, Owner, this, Start, End, Extent);
        if (!bHit)
            return 1;

        Result.Actor = Owner;
        Result.Primitive = this;
        // pull the hit back along the line by 0.1 units
        const FLOAT Length = (End - Start).Size();
        FLOAT PullBack = 0.1f / Length;
        if (PullBack <= 0.1f)
            PullBack = 1.f / Length > 0.1f ? 0.1f : 1.f / Length;
        const FLOAT Time = Result.Time - PullBack;
        Result.Time = Time < 0.f ? 0.f : (Time < 1.f ? Time : 1.f);
        Result.Location = Start + (End - Start) * Result.Time;
        if (Result.Normal.SizeSquared() != 0.f)
            Result.Normal = Result.Normal * (1.f / Result.Normal.Size());
    }
    if (bHit)
        Result.Material = Materials.Num() > 0 ? Materials[0].Material : nullptr;
    return !bHit;
}

UBOOL UFluidSurfacePrimitive::LineCheck(FCheckResult& Result, AActor* Owner, const FVector& End, const FVector& Start, const FVector& Extent, DWORD ExtraNodeFlags, DWORD TraceFlags)
{
    const FMatrix ToLocal = Owner->WorldToLocal();
    FVector LocalExtent(0.f, 0.f, 0.f);
    if (Extent.X != 0.f || Extent.Y != 0.f || Extent.Z != 0.f)
    {
        const FVector Corners[2] = { FVector(-Extent.X, -Extent.Y, -Extent.Z), Extent };
        FBox Box(nullptr, 0);
        for (INT X = 0; X < 2; X++)
            for (INT Y = 0; Y < 2; Y++)
                for (INT Z = 0; Z < 2; Z++)
                    Box += ToLocal.TransformFVector(FVector(Corners[X].X, Corners[Y].Y, Corners[Z].Z));
        LocalExtent = (Box.Max - Box.Min) * 0.5f;
    }
    FVector HitLocation, HitNormal;
    FLOAT HitTime;
    if (!LineExtentBoxIntersection(Info->FluidBoundingBox, ToLocal.TransformFVector(Start), ToLocal.TransformFVector(End), LocalExtent, HitLocation, HitNormal, HitTime))
        return 1;
    Result.Actor = Info;
    Result.Item = 0;
    Result.Location = Owner->LocalToWorld().TransformFVector(HitLocation);
    Result.Normal = HitNormal;
    Result.Time = HitTime;
    Result.Material = Info->Skins.Num() > 0 ? Info->Skins[0] : nullptr;
    return 0;
}

// 0x00076f9b. the swept box against the twelve planes around the projector.
UBOOL UProjectorPrimitive::LineCheck(FCheckResult& Result, AActor* Owner, const FVector& End, const FVector& Start, const FVector& Extent, DWORD ExtraNodeFlags, DWORD TraceFlags)
{
    if (!Owner)
        return 1;
    AProjector* Projector = Cast<AProjector>(Owner);

    // the frustum planes pushed out by the extent, then the projector's box grown by it
    const INT PlaneVertex[6] = { 0, 0, 1, 2, 3, 4 };
    FPlane Planes[12];
    for (INT i = 0; i < 6; i++)
    {
        const FPlane& Plane = Projector->FrustumPlanes[i];
        const FVector& Vertex = Projector->FrustumVertices[PlaneVertex[i]];
        const FLOAT PushOut = fabsf(Plane.Z * Extent.Z) + fabsf(Plane.Y * Extent.Y) + fabsf(Extent.X * Plane.X);
        Planes[i] = FPlane(Plane.X, Plane.Y, Plane.Z,
            Plane.X * (Vertex.X - Plane.X * PushOut) + Plane.Z * (Vertex.Z - Plane.Z * PushOut) + Plane.Y * (Vertex.Y - Plane.Y * PushOut));
    }
    const FBox& Box = Projector->Box;
    Planes[6] = FPlane(0.f, 0.f, 1.f, Box.Min.Z - Extent.Z);
    Planes[7] = FPlane(0.f, 0.f, -1.f, 0.f - (Extent.Z + Box.Max.Z));
    Planes[8] = FPlane(1.f, 0.f, 0.f, Box.Min.X - Extent.X);
    Planes[9] = FPlane(-1.f, 0.f, 0.f, 0.f - (Extent.X + Box.Max.X));
    Planes[10] = FPlane(0.f, 1.f, 0.f, Box.Min.Y - Extent.Y);
    Planes[11] = FPlane(0.f, -1.f, 0.f, 0.f - (Box.Max.Y + Extent.Y));

    const FVector Delta = End - Start;
    FVector Direction = Delta;
    const FLOAT SizeSquared = Delta.Z * Delta.Z + Delta.Y * Delta.Y + Delta.X * Delta.X;
    if (SizeSquared != 0.f)
        Direction = Delta * (1.f / appSqrt(SizeSquared));
    const FLOAT Length = SizeSquared != 0.f ? appSqrt(SizeSquared) : 0.f;

    FLOAT TimeIn = -3.4028235e38f;
    FLOAT TimeOut = Length;
    INT HitPlane = INDEX_NONE;
    for (INT i = 0; i < 12; i++)
    {
        const FVector Normal(0.f - Planes[i].X, 0.f - Planes[i].Y, 0.f - Planes[i].Z);
        const FLOAT Denominator = Direction.Z * Normal.Z + Direction.Y * Normal.Y + Normal.X * Direction.X;
        const FLOAT Distance = (Normal.Z * Start.Z + Start.X * Normal.X + Normal.Y * Start.Y) - (0.f - Planes[i].W);
        if (Denominator == 0.f)
        {
            if (0.f < Distance)
                return 1;
        }
        else
        {
            const FLOAT Time = 0.f - Distance / Denominator;
            if (0.f <= Denominator)
            {
                if (Time < 0.f)
                    return 1;
                if (Time < TimeOut)
                    TimeOut = Time;
            }
            else
            {
                if (TimeOut < Time)
                    return 1;
                if (TimeIn < Time)
                {
                    HitPlane = i;
                    TimeIn = Time;
                }
            }
        }
    }

    Result.Actor = Owner;
    Result.Primitive = nullptr;
    if (TimeIn < 0.f)
    {
        Result.Time = 0.f;
        Result.Location = Start;
        Result.Normal = Direction * -1.f;
    }
    else
    {
        const FLOAT Time = TimeIn / Length;
        Result.Time = Time;
        Result.Location = FVector(Start.X + Time * Delta.X, Delta.Y * Time + Start.Y, Delta.Z * Time + Start.Z);
        Result.Normal = FVector(Planes[HitPlane].X * -1.f, Planes[HitPlane].Y * -1.f, Planes[HitPlane].Z * -1.f);
    }
    return 0;
}

UBOOL UTerrainPrimitive::LineCheck(FCheckResult& Result, AActor* Owner, const FVector& End, const FVector& Start, const FVector& Extent, DWORD ExtraNodeFlags, DWORD TraceFlags)
{
    return Info->LineCheck(Result, End, Start, Extent, TraceFlags, 0);
}

// walks the collision tree with the sphere's box in the mesh's space. a node's triangle plane splits the walk; when
// the box straddles it, the node's coplanar triangles are tested against the box edge by edge.
void UStaticMesh::SphereQuery(AActor* Owner, const FSphere& Sphere, TArray<FStaticMeshCollisionTriangle*>& Triangles)
{
    if (!CollisionNodes.Num())
        return;
    const FMatrix WorldToLocal = Owner->WorldToLocal();
    const FVector Radius(Sphere.W, Sphere.W, Sphere.W);
    const FVector Corners[2] = { Sphere - Radius, Sphere + Radius };
    FBox LocalBox{};
    for (INT i = 0; i < 2; i++)
        for (INT j = 0; j < 2; j++)
            for (INT k = 0; k < 2; k++)
                LocalBox += WorldToLocal.TransformFVector(FVector(Corners[i].X, Corners[j].Y, Corners[k].Z));
    FVector Center, Extent;
    LocalBox.GetCenterAndExtents(Center, Extent);
    Unknown148++;

    TArray<_WORD> Stack;
    Stack.AddItem(0);
    while (Stack.Num())
    {
        const _WORD NodeIndex = Stack[Stack.Num() - 1];
        Stack.Remove(Stack.Num() - 1);
        const FStaticMeshCollisionNode& Node = CollisionNodes[NodeIndex];
        FBox NodeBox;
        NodeBox.Min = FVector(static_cast<SWORD>(Node.BoundsMin[0]) * CollisionScale.X,
            static_cast<SWORD>(Node.BoundsMin[1]) * CollisionScale.Y, static_cast<SWORD>(Node.BoundsMin[2]) * CollisionScale.Z);
        NodeBox.Max = FVector(static_cast<SWORD>(Node.BoundsMax[0]) * CollisionScale.X,
            static_cast<SWORD>(Node.BoundsMax[1]) * CollisionScale.Y, static_cast<SWORD>(Node.BoundsMax[2]) * CollisionScale.Z);
        NodeBox.IsValid = 1;
        if (!LocalBox.Intersect(NodeBox))
            continue;

        const FStaticMeshCollisionTriangle& Tri = CollisionTriangles[Node.TriangleIndex];
        const FVector V0 = VertexStream.Vertices[Tri.VertexIndices[0]].Position;
        const FVector V1 = VertexStream.Vertices[Tri.VertexIndices[1]].Position;
        const FVector V2 = VertexStream.Vertices[Tri.VertexIndices[2]].Position;
        const FVector Normal = (V1 - V2) ^ (V0 - V2);
        const FLOAT Dist = (Normal | Center) - (Normal | V0);
        const FLOAT PushOut = fabsf(Extent.Z * Normal.Z) + fabsf(Extent.Y * Normal.Y) + fabsf(Extent.X * Normal.X);
        if (-PushOut >= Dist)
        {
            if (Node.ChildIndices[0] != 0xffff)
                Stack.AddItem(Node.ChildIndices[0]);
            continue;
        }
        if (Dist >= PushOut)
        {
            if (Node.ChildIndices[1] != 0xffff)
                Stack.AddItem(Node.ChildIndices[1]);
            continue;
        }
        for (_WORD Index = NodeIndex; Index != 0xffff; Index = CollisionNodes[Index].CoplanarIndex)
        {
            FStaticMeshCollisionTriangle& Coplanar = CollisionTriangles[CollisionNodes[Index].TriangleIndex];
            if (Coplanar.UnknownC == Unknown148)
                continue;
            Coplanar.UnknownC = Unknown148;
            const FVector T[3] = { VertexStream.Vertices[Coplanar.VertexIndices[0]].Position,
                VertexStream.Vertices[Coplanar.VertexIndices[1]].Position,
                VertexStream.Vertices[Coplanar.VertexIndices[2]].Position };
            UBOOL bInside = 1;
            for (INT e = 0; e < 3 && bInside; e++)
            {
                const FVector EdgeNormal = Normal ^ (T[(e + 1) % 3] - T[e]);
                const FLOAT EdgePush = fabsf(EdgeNormal.Z * Extent.Z) + fabsf(EdgeNormal.Y * Extent.Y)
                    + fabsf(EdgeNormal.X * Extent.X);
                if ((EdgeNormal | Center) - (EdgeNormal | T[e]) > EdgePush)
                    bInside = 0;
            }
            if (bInside)
                Triangles.AddItem(&Coplanar);
        }
        if (Node.ChildIndices[0] != 0xffff)
            Stack.AddItem(Node.ChildIndices[0]);
        if (Node.ChildIndices[1] != 0xffff)
            Stack.AddItem(Node.ChildIndices[1]);
    }
}

// 0x001960bf. like LineCheck without the 0x100 flag, so simple box collision always wins when there is a model.
UBOOL UStaticMesh::PointCheck(FCheckResult& Result, AActor* Owner, const FVector& Location, const FVector& Extent, DWORD ExtraNodeFlags)
{
    if (Owner->bUseCylinderCollision)
        return UPrimitive::PointCheck(Result, Owner, Location, Extent, ExtraNodeFlags);
    if (CollisionModel && UseSimpleBoxCollision)
        return CollisionModel->PointCheck(Result, Owner, Location, Extent, ExtraNodeFlags);
    if (!CollisionNodes.Num() || !PointCheckCollisionTree(Result, Owner, this, Location, Extent))
        return 1;
    Result.Actor = Owner;
    Result.Primitive = this;
    if (Result.Normal.SizeSquared() != 0.f)
        Result.Normal = Result.Normal * (1.f / Result.Normal.Size());
    return 0;
}

void UStaticMesh::UpdateShaderUsage(AActor* Owner)
{
    ShaderUsage = 1;
    for (INT i = 0; i < Sections.Num(); i++)
    {
        UMaterial* Skin = Owner->GetSkin(i);
        if (!Skin)
            Skin = Materials[i].Material;
        if (!Skin)
            Skin = static_cast<UMaterial*>(UMaterial::StaticClass()->GetDefaultObject())->DefaultMaterial;
        UHardwareShader* Shader = Cast<UHardwareShader>(Skin);
        if (UHardwareShaderWrapper* Wrapper = Cast<UHardwareShaderWrapper>(Skin))
            Shader = Wrapper->ShaderImplementation;
        if (!Shader)
            continue;
        INT Index;
        if (Shader->StreamMapping.FindItem(FVF_Tangent, Index) || Shader->StreamMapping.FindItem(FVF_Binormal, Index))
        {
            ShaderUsage = 3;
            return;
        }
        ShaderUsage = 2;
    }
}
