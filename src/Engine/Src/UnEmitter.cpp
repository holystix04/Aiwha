#include <cstring>
#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include "UnRender.h"
#include "PortProfile.h"

namespace
{
    // 0x000c5149
    FVector RandVector(const FRangeVector& Range)
    {
        const FLOAT Z = Range.Z.GetRand();
        const FLOAT Y = Range.Y.GetRand();
        const FLOAT X = Range.X.GetRand();
        return FVector(X, Y, Z);
    }

    // 0x000c511d, with the min and max sorted the way the range operators sort them
    FRange SortedRange(FLOAT A, FLOAT B)
    {
        FRange Result;
        Result.Min = B < A ? B : A;
        Result.Max = A < B ? B : A;
        return Result;
    }

    // 0x000c54df
    FRangeVector RangeSub(const FRangeVector& A, const FRangeVector& B)
    {
        FRangeVector Result;
        Result.X = SortedRange(A.X.Min - B.X.Min, A.X.Max - B.X.Max);
        Result.Y = SortedRange(A.Y.Min - B.Y.Min, A.Y.Max - B.Y.Max);
        Result.Z = SortedRange(A.Z.Min - B.Z.Min, A.Z.Max - B.Z.Max);
        return Result;
    }

    // 0x000c559d, pc FRangeVector::operator* (core 0x1011f4d0). both builds make Z out of Y's range.
    FRangeVector RangeScale(const FRangeVector& A, FLOAT Scale)
    {
        FRangeVector Result;
        Result.X = SortedRange(A.X.Min * Scale, A.X.Max * Scale);
        Result.Y = SortedRange(A.Y.Min * Scale, A.Y.Max * Scale);
        Result.Z = SortedRange(A.Y.Min * Scale, A.Y.Max * Scale);
        return Result;
    }

    // 0x000c5421
    FRangeVector RangeAdd(const FRangeVector& A, const FRangeVector& B)
    {
        FRangeVector Result;
        Result.X = SortedRange(A.X.Min + B.X.Min, B.X.Max + A.X.Max);
        Result.Y = SortedRange(A.Y.Min + B.Y.Min, B.Y.Max + A.Y.Max);
        Result.Z = SortedRange(A.Z.Min + B.Z.Min, B.Z.Max + A.Z.Max);
        return Result;
    }

    // the xbox rounds down here by switching the sse rounding mode around the conversion
    FLOAT Frac(FLOAT Value)
    {
        return Value - static_cast<FLOAT>(static_cast<INT>(floorf(Value)));
    }

    const FLOAT RandScale = 1.f / 32767.f;

    // pc (engine 0x10476d70): UpdateParticles makes the particle colour with FColor(FPlane) (0x1035ec80), each channel
    // times 255 rounded down (mxcsr 0x3f80) and clamped to 0..255. the xbox's (0x000c5ac7) clamps the four channels and
    // rounds them to nearest in sse (cvtps2pi at 0x000c6a08).
    FColor PlaneToColor(FLOAT R, FLOAT G, FLOAT B, FLOAT A)
    {
        const auto Byte = [](FLOAT V) { return static_cast<BYTE>(Clamp(appFloor(V * 255.f), 0, 255)); };
        return FColor(Byte(B), Byte(G), Byte(R), Byte(A));
    }

    FPlane ColorToPlane(FColor C)
    {
        return FPlane(C.R / 255.f, C.G / 255.f, C.B / 255.f, C.A / 255.f);
    }
}

// 0x0004acaa. CT's name is unknown. each bone's position, with a fixed normal, as pairs of vectors.
INT USkeletalMeshInstance::GetMeshJointsAndNormals(AActor* Owner, TArray<FVector>* Result, INT)
{
    USkeletalMesh* SkelMesh = static_cast<USkeletalMesh*>(Mesh);
    if (SkelMesh->LODModels.Num() == 0)
    {
        // pc (engine 0x10509c10): the last mesh's joints are dropped, so no particle spawns on them
        Result->Empty();
        GLog->Logf(TEXT("Error - no prepared LOD model data available to extract joint positions from."));
        return 0;
    }

    INT LODRequest = 0;
    GetFrame(Owner, nullptr, nullptr, 0, LODRequest, 1);

    INT Count = SkelMesh->RefSkeleton.Num();
    if (SpaceBases.Num() < Count)
        Count = SpaceBases.Num();
    const INT FirstBone = Count > 1 ? 1 : 0;
    if (Count > 1)
        Count--;

    Result->Empty();
    Result->AddZeroed(Count * 2);
    for (INT i = 0; i < Count; i++)
    {
        const FMatrix Coords = GetBoneCoords(i + FirstBone, 0);
        (*Result)[i * 2] = FVector(Coords.M[3][0], Coords.M[3][1], Coords.M[3][2]);
        (*Result)[i * 2 + 1] = FVector(1.f, 0.f, 0.f);
    }
    return Count;
}

// 0x000c5829
void UParticleEmitter::PostEditChange()
{
    UObject::PostEditChange();
    if (Particles.Num() != MaxParticles || ResetAfterChange)
    {
        CleanUp();
        Initialize(MaxParticles);
    }
    if (UseCollisionPlanes)
    {
        for (INT i = 0; i < CollisionPlanes.Num(); i++)
        {
            FPlane& Plane = CollisionPlanes[i];
            const FLOAT SizeSquared = Plane.X * Plane.X + Plane.Y * Plane.Y + Plane.Z * Plane.Z;
            if (SizeSquared != 0.f)
            {
                const FLOAT Inverse = 1.f / appSqrt(SizeSquared);
                Plane.X *= Inverse;
                Plane.Y *= Inverse;
                Plane.Z *= Inverse;
            }
        }
    }
}

// 0x000c6eef, slot 0x7c
void UParticleEmitter::CleanUp()
{
    Particles.Empty();
    ActiveParticles = 0;
    ParticleIndex = 0;
    Initialized = 0;
}

// 0x000c7b2d, slot 0x78
void UParticleEmitter::Initialize(INT InMaxParticles)
{
    Particles.Empty();
    SkeletalBoneIndices.Empty();
    if (UseSkeletalLocationAs != 0 && Owner && Owner->SkeletalMeshActor && Owner->SkeletalMeshActor->Mesh)
    {
        USkeletalMesh* SkelMesh = Cast<USkeletalMesh>(Owner->SkeletalMeshActor->Mesh);
        if (SkelMesh)
        {
            INT Count = SkelMesh->RefSkeleton.Num();
            if (Count > 1)
                Count--;
            for (INT i = 0; i < SkeletalBoneNames.Num(); i++)
            {
                INT Bone = SkelMesh->MatchRefBone(SkeletalBoneNames[i]);
                if (Bone == INDEX_NONE)
                    Bone = appRand() % Count + 1;
                SkeletalBoneIndices.AddItem(Bone - 1);
            }
        }
    }
    Reset();
    Initialized = 1;
    RealExtentMultiplier = ExtentMultiplier;
    MaxActiveParticles = InMaxParticles;
}

// 0x000c5247, slot 0x84
void UParticleEmitter::Scale(FLOAT Factor)
{
    const auto ScaleRange = [Factor](FRangeVector& Range)
    {
        Range.X.Min *= Factor;
        Range.X.Max *= Factor;
        Range.Y.Min *= Factor;
        Range.Y.Max *= Factor;
        Range.Z.Min *= Factor;
        Range.Z.Max *= Factor;
    };
    ScaleRange(StartLocationRange);
    ScaleRange(StartSizeRange);
    ScaleRange(StartVelocityRange);
    MaxAbsVelocity.X *= Factor;
    MaxAbsVelocity.Y *= Factor;
    MaxAbsVelocity.Z *= Factor;
    StartLocationPolarRange.Z.Min *= Factor;
    StartLocationPolarRange.Z.Max *= Factor;
}

// 0x000c5951, slot 0x8c. returns the fraction of a particle left over for the next tick.
FLOAT UParticleEmitter::SpawnParticles(FLOAT OldLeftover, FLOAT Rate, FLOAT DeltaTime)
{
    if (!(0.f < Rate) || !Owner)
        return 0.f;

    const FLOAT Total = Rate * DeltaTime + OldLeftover;
    // pc (engine 0x10476ad0): rounded down, as on the xbox, so no particle starts before its time
    INT Number = appFloor(Total);
    const FLOAT Leftover = Total - static_cast<FLOAT>(Number);
    const FLOAT Increment = 1.f / Rate;
    const FLOAT StartTime = (Increment * OldLeftover + DeltaTime) - Increment;
    if (Number < 0)
        Number = 0;
    else if (Number >= MaxActiveParticles)
        Number = MaxActiveParticles;

    FMatrix Rotation = FRotationTranslationMatrix(Owner->Rotation, FVector(0.f, 0.f, 0.f));
    for (INT i = 0; i < Number; i++)
    {
        SpawnParticle(ParticleIndex, StartTime - static_cast<FLOAT>(i) * Increment, 4, 0, FVector(0.f, 0.f, 0.f), Rotation);
        const INT Next = ParticleIndex + 1;
        if (ActiveParticles < Next)
            ActiveParticles = Next;
        ParticleIndex = Next % MaxActiveParticles;
    }
    return Leftover;
}

// 0x000c6f18, slot 0x90
void UParticleEmitter::SpawnParticle(INT Index, FLOAT SpawnTime, INT Flags, INT SpawnFlags, const FVector& LocalLocationOffset, const FMatrix& Rotation)
{
    if (MaxParticles == 0 || !Owner || KillPending != 0 || LifetimeRange.Max <= 0.f)
        return;

    // 0x000c6e9b
    if (Particles.Num() != MaxActiveParticles)
    {
        const INT OldNum = Particles.Num();
        Particles.Set(MaxActiveParticles);
        if (Particles.Num() > OldNum)
            memset(&Particles[OldNum], 0, (Particles.Num() - OldNum) * sizeof(FParticle));
    }

    FParticle& Particle = Particles[Index];
    Particle.Location = StartLocationOffset;
    Particle.Velocity = RandVector(StartVelocityRange);

    const auto AddLocal = [&](const FVector& Offset)
    {
        if (CoordinateSystem == 0)
            Particle.Location = Particle.Location + Rotation.TransformNormal(Offset);
        else
            Particle.Location = Particle.Location + Offset;
    };

    const BYTE Shape = StartLocationShape;
    const UBOOL bAll = Shape == 4;
    if (bAll || Shape == 0)
        AddLocal(RandVector(StartLocationRange));
    if (bAll || Shape == 1)
        AddLocal(RandVector(CurrentLocationRange));
    if (bAll || Shape == 2)
    {
        // a random direction inside the shell
        FVector Direction;
        FLOAT Length;
        do
        {
            do
            {
                const FLOAT RandY = appRand() * RandScale;
                Direction.X = 1.f - appRand() * RandScale * 2.f;
                Direction.Y = 1.f - RandY * 2.f;
                Direction.Z = 1.f - appRand() * (2.f / 32767.f);
                const FLOAT SizeSquared = Direction.Z * Direction.Z + Direction.Y * Direction.Y + Direction.X * Direction.X;
                Length = SizeSquared != 0.f ? appSqrt(SizeSquared) : 0.f;
            } while (Length > 1.f);
        } while (Length < 0.1f);
        const FLOAT Inverse = 1.f / Length;
        Direction = FVector(Inverse * Direction.X, Direction.Y * Inverse, Direction.Z * Inverse);
        const FLOAT Radius = SphereRadiusRange.GetRand();
        Particle.Location = Particle.Location + Direction * Radius;
    }
    if (bAll || Shape == 3)
    {
        const FVector Polar = RandVector(StartLocationPolarRange);
        const FLOAT Pi32768 = 9.58738019107841e-05f;
        const FLOAT ToAngle = 65536.f * 0.15915493667125702f;
        const FLOAT Yaw = Polar.X * Pi32768;
        const FLOAT Pitch = Polar.Y * Pi32768;
        const FLOAT PitchSin = GMath.SinTab(static_cast<INT>(Pitch * ToAngle));
        // 0x000c5184. cos of the angle in radians through the table.
        const auto TableCos = [ToAngle](FLOAT Angle) { return GMath.SinTab(0x4000 - static_cast<INT>(Angle * ToAngle)); };
        const FVector Offset(TableCos(Yaw) * PitchSin * Polar.Z, GMath.SinTab(static_cast<INT>(Yaw * ToAngle)) * PitchSin * Polar.Z, 0.f);
        Particle.Location.Y += Offset.Y;
        Particle.Location.X += Offset.X;
        Particle.Location.Z = TableCos(Pitch) * Polar.Z + Particle.Location.Z;
    }

    Particle.ColorMultiplier = FVector(1.f, 1.f, 1.f);

    const INT NumBones = static_cast<INT>(MeshVertsAndNormals.Num() * 0.5f);
    if (UseSkeletalLocationAs != 0 && NumBones != 0)
    {
        INT Bone;
        const INT NumIndices = SkeletalBoneIndices.Num();
        if (NumIndices < 1)
        {
            // pc (engine 0x10478140): the range is a share of the bones, as on the xbox (0x000c74cb)
            Bone = static_cast<INT>(NumBones * RelativeBoneIndexRange.GetRand());
            if (Bone < 0)
                Bone = 0;
            else if (Bone >= NumBones - 1)
                Bone = NumBones - 1;
        }
        else
        {
            Bone = SkeletalBoneIndices[appRand() % NumIndices];
        }
        Particle.BoneIndex = Bone;
        if (Bone >= 0)
        {
            Particle.OldMeshLocation = MeshVertsAndNormals[Bone * 2];
            Particle.Location = Particle.OldMeshLocation + Particle.Location - Owner->Location;
        }
    }

    OtherIndex++;
    if (AddLocationFromOtherEmitter >= 0)
    {
        UParticleEmitter* Other = Owner->Emitters[AddLocationFromOtherEmitter];
        if (Other->ActiveParticles > 0)
        {
            const FParticle& OtherParticle = Other->Particles[OtherIndex % Other->ActiveParticles];
            Particle.Location = OtherParticle.Location - Owner->Location + Particle.Location;
        }
    }

    Particle.RevolutionCenter = RandVector(RevolutionCenterOffsetRange);
    Particle.RevolutionsPerSecond = RandVector(RevolutionsPerSecondRange);

    if (CoordinateSystem == 0)
    {
        if (!(SpawnFlags & 2))
            Particle.Location = Owner->Location + Owner->Velocity * SpawnTime + Particle.Location;
        Particle.RevolutionCenter = Owner->Location + Particle.RevolutionCenter;
        Particle.Velocity = Rotation.TransformNormal(Particle.Velocity);
    }
    if (!(SpawnFlags & 1))
        Particle.Location = GlobalOffset + Particle.Location;
    Particle.Location = LocalLocationOffset + Particle.Location;
    Particle.OldLocation = Particle.Location;
    Particle.StartLocation = Particle.Location;

    const FVector ColorRand = RandVector(ColorMultiplierRange);
    Particle.ColorMultiplier = FVector(ColorRand.X * Particle.ColorMultiplier.X, ColorRand.Y * Particle.ColorMultiplier.Y, ColorRand.Z * Particle.ColorMultiplier.Z);

    Particle.MaxLifetime = LifetimeRange.GetRand();
    Particle.HitCount = 0;
    Particle.Time = InitialTimeRange.GetRand() + SpawnTime;
    Particle.Flags = Flags | 1;

    Particle.StartSize = RandVector(StartSizeRange);
    if (UniformSize)
    {
        Particle.StartSize.Y = Particle.StartSize.X;
        Particle.StartSize.Z = Particle.StartSize.X;
    }
    Particle.Size = Particle.StartSize;

    Particle.Velocity = Acceleration * SpawnTime + Particle.Velocity;
    Particle.RevolutionsMultiplier = FVector(1.f, 1.f, 1.f);
    Particle.Location = Particle.Velocity * SpawnTime + Particle.Location;

    Particle.StartSpin = RandVector(StartSpinRange);
    Particle.SpinsPerSecond = RandVector(SpinsPerSecondRange);
    if (appRand() * RandScale < SpinCCWorCW.X)
        Particle.SpinsPerSecond.X *= -1.f;
    if (appRand() * RandScale < SpinCCWorCW.Y)
        Particle.SpinsPerSecond.Y *= -1.f;
    if (appRand() * RandScale < SpinCCWorCW.Z)
        Particle.SpinsPerSecond.Z *= -1.f;
    Particle.StartSpin = Particle.StartSpin * 65535.f;
    Particle.SpinsPerSecond = Particle.SpinsPerSecond * 65535.f;

    if (UseRandomSubdivision)
    {
        if (SubdivisionEnd == 0)
            Particle.Subdivision = static_cast<INT>(appRand() * static_cast<FLOAT>(TextureVSubdivisions) * static_cast<FLOAT>(TextureUSubdivisions) * RandScale);
        else
            Particle.Subdivision = static_cast<INT>(static_cast<FLOAT>(SubdivisionEnd - SubdivisionStart) * appRand() * RandScale + static_cast<FLOAT>(SubdivisionStart));
    }
    else
    {
        Particle.Subdivision = -1;
    }

    if (Particle.Time > Particle.MaxLifetime && Particle.MaxLifetime != 0.f)
        SpawnParticle(Index, fmodf(Particle.Time, Particle.MaxLifetime), 0, 0, FVector(0.f, 0.f, 0.f), Rotation);

    AllParticlesDead = 0;
}

// 0x000c5ac7, slot 0x94. returns how many particles are alive.
INT UParticleEmitter::UpdateParticles(FLOAT DeltaTime)
{
    BoundingBox.Min = FVector(0.f, 0.f, 0.f);
    BoundingBox.Max = FVector(0.f, 0.f, 0.f);
    BoundingBox.IsValid = 0;
    if (!Owner)
        return 0;

    const INT LastEmitter = Owner->Emitters.Num() - 1;
    if (AddLocationFromOtherEmitter > -1 && AddLocationFromOtherEmitter >= LastEmitter)
        AddLocationFromOtherEmitter = LastEmitter;
    if (SpawnFromOtherEmitter > -1 && SpawnFromOtherEmitter >= LastEmitter)
        SpawnFromOtherEmitter = LastEmitter;

    FMatrix Rotation = FRotationTranslationMatrix(Owner->Rotation, FVector(0.f, 0.f, 0.f));

    INT NumBones = 0;
    if (UseSkeletalLocationAs != 0 && Owner->SkeletalMeshActor)
    {
        AActor* MeshActor = Owner->SkeletalMeshActor;
        if (!MeshActor->bDeleteMe && MeshActor->Mesh && MeshActor->Mesh->IsA(USkeletalMesh::StaticClass()))
        {
            if (UMeshInstance* Instance = MeshActor->Mesh->MeshGetInstance(MeshActor))
                NumBones = static_cast<USkeletalMeshInstance*>(Instance)->GetMeshJointsAndNormals(MeshActor, &MeshVertsAndNormals, 0);
        }
    }

    FLOAT Rate;
    if (ActiveParticles < MaxActiveParticles)
        Rate = AutomaticInitialSpawning ? static_cast<FLOAT>(MaxActiveParticles) / ((LifetimeRange.Max + LifetimeRange.Min) * 0.5f) : InitialParticlesPerSecond;
    else
        Rate = ParticlesPerSecond;

    if (StartLocationShape == 1)
    {
        if (LocationChangeTime < LocationSpentTime)
        {
            CurrentLocationRange = EndLocationRange;
        }
        else
        {
            LocationSpentTime += DeltaTime;
            const FLOAT Fraction = LocationSpentTime / LocationChangeTime;
            CurrentLocationRange = RangeAdd(StartLocationRange, RangeScale(RangeSub(EndLocationRange, StartLocationRange), Fraction));
        }
    }

    const FVector Zero(0.f, 0.f, 0.f);
    if (KillPending == 0)
    {
        if (0.f < Rate)
            PPSFraction = SpawnParticles(PPSFraction, Rate, DeltaTime);
        INT Deferred = DeferredParticles;
        if (Deferred < 0)
            Deferred = 0;
        else if (MaxActiveParticles <= Deferred)
            Deferred = MaxActiveParticles;
        for (; Deferred > 0; Deferred--)
        {
            SpawnParticle(ParticleIndex, 0.f, 0, 0, Zero, Rotation);
            const INT Next = ParticleIndex + 1;
            if (ActiveParticles < Next)
                ActiveParticles = Next;
            ParticleIndex = Next % MaxActiveParticles;
        }
        DeferredParticles = 0;
    }

    INT NumDead = 0;
    for (INT i = 0; i < (ActiveParticles < MaxActiveParticles ? ActiveParticles : MaxActiveParticles); i++)
    {
        FParticle& Particle = Particles[i];
        if (!(Particle.Flags & 1))
        {
            NumDead++;
            continue;
        }

        UBOOL bMove = !(Particle.Flags & 2) || CoordinateSystem == 1;
        if (Particle.Flags & 4)
        {
            bMove = 0;
            Particle.Flags &= ~4;
        }
        else
        {
            Particle.Time += DeltaTime;
        }

        if (Particle.Time > Particle.MaxLifetime)
        {
            if (!RespawnDeadParticles)
            {
                Particle.Flags &= ~1;
                NumDead++;
                continue;
            }
            const FLOAT InitialTime = InitialTimeRange.GetRand();
            const FLOAT SpawnTime = Particle.MaxLifetime == 0.f ? 0.f : fmodf((Particle.Time - Particle.MaxLifetime) + InitialTime, Particle.MaxLifetime);
            SpawnParticle(i, SpawnTime, 0, 0, Zero, Rotation);
        }
        else if (bMove)
        {
            Particle.Velocity = Acceleration * DeltaTime + Particle.Velocity;
            Particle.OldLocation = Particle.Location;
            Particle.Location = Particle.Velocity * DeltaTime + Particle.Location;
            if (NumBones != 0 && UseSkeletalLocationAs == 2)
            {
                const FVector NewBone = MeshVertsAndNormals[Particle.BoneIndex * 2];
                const FVector OldBone = Particle.OldMeshLocation;
                Particle.OldMeshLocation = NewBone;
                Particle.Location = (NewBone - OldBone) + Particle.Location;
            }
            if (UseRevolution)
            {
                const FVector Offset = Particle.Location - Particle.RevolutionCenter;
                const FVector Rate3 = Particle.RevolutionsPerSecond;
                const FVector Mult = Particle.RevolutionsMultiplier;
                const INT Angle1 = static_cast<INT>(Mult.X * Rate3.X * DeltaTime * 65535.f);
                const FLOAT S1 = GMath.SinTab(Angle1), C1 = GMath.CosTab(Angle1);
                const FVector A(Offset.X, C1 * Offset.Y - S1 * Offset.Z, S1 * Offset.Y + C1 * Offset.Z);
                const INT Angle2 = static_cast<INT>(Mult.Y * Rate3.Y * DeltaTime * 65535.f);
                const FLOAT S2 = GMath.SinTab(Angle2), C2 = GMath.CosTab(Angle2);
                const FVector B(S2 * A.Z + C2 * A.X, A.Y, C2 * A.Z - S2 * A.X);
                const INT Angle3 = static_cast<INT>(Mult.Z * Rate3.Z * DeltaTime * 65535.f);
                const FLOAT S3 = GMath.SinTab(Angle3), C3 = GMath.CosTab(Angle3);
                const FVector C(C3 * B.X - S3 * B.Y, S3 * B.X + C3 * B.Y, B.Z);
                Particle.Location = C + Particle.RevolutionCenter;
            }
        }

        const FLOAT Time = Particle.Time;
        FLOAT LifeFraction = 0.f;
        if (Particle.MaxLifetime != 0.f)
        {
            const FLOAT Ratio = Time / Particle.MaxLifetime;
            if (!(Ratio < 0.f))
                LifeFraction = Ratio < 1.f ? Ratio : 1.f;
        }

        FLOAT SizeFactor = 1.f;
        if (UseSizeScale)
        {
            if (UseRegularSizeScale)
            {
                SizeFactor = 1.f / (Particle.Time + 1.f);
            }
            else if (Particle.MaxLifetime != 0.f)
            {
                const FLOAT Scaled = Frac((SizeScaleRepeats + 1.f) * LifeFraction);
                for (INT j = 0; j < SizeScale.Num(); j++)
                {
                    if (Scaled <= SizeScale[j].RelativeTime)
                    {
                        FLOAT Start = 0.f;
                        FLOAT StartSize = 1.f;
                        if (j != 0)
                        {
                            Start = SizeScale[j - 1].RelativeTime;
                            StartSize = SizeScale[j - 1].RelativeSize;
                        }
                        const FLOAT Blend = SizeScale[j].RelativeTime != 0.f ? (Scaled - Start) / (SizeScale[j].RelativeTime - Start) : 1.f;
                        SizeFactor = (SizeScale[j].RelativeSize - StartSize) * Blend + StartSize;
                        break;
                    }
                }
            }
        }
        Particle.Size = Particle.StartSize * SizeFactor;

        FPlane Color(1.f, 1.f, 1.f, 1.f);
        if (UseColorScale && Particle.MaxLifetime != 0.f)
        {
            const FLOAT Scaled = Frac((ColorScaleRepeats + 1.f) * LifeFraction);
            for (INT j = 0; j < ColorScale.Num(); j++)
            {
                if (Scaled <= ColorScale[j].RelativeTime)
                {
                    const FLOAT Time1 = ColorScale[j].RelativeTime;
                    const FPlane End = ColorToPlane(ColorScale[j].Color);
                    FLOAT Start = 0.f;
                    FPlane Begin(1.f, 1.f, 1.f, 1.f);
                    if (j != 0)
                    {
                        Begin = ColorToPlane(ColorScale[j - 1].Color);
                        Start = ColorScale[j - 1].RelativeTime;
                    }
                    const FLOAT Blend = Time1 != 0.f ? (Scaled - Start) / (Time1 - Start) : 1.f;
                    Color.X = (End.X - Begin.X) * Blend + Begin.X;
                    Color.Y = (End.Y - Begin.Y) * Blend + Begin.Y;
                    Color.Z = (End.Z - Begin.Z) * Blend + Begin.Z;
                    Color.W = 1.f;
                    if (DrawStyle == 1)
                        Color.W = (End.W - Begin.W) * Blend + Begin.W;
                    break;
                }
            }
        }
        Color.X *= Particle.ColorMultiplier.X;
        Color.Y *= Particle.ColorMultiplier.Y;
        Color.Z *= Particle.ColorMultiplier.Z;

        const UBOOL bFadeOut = FadeOut && Time > FadeOutStartTime && Particle.MaxLifetime != FadeOutStartTime;
        const UBOOL bFadeIn = FadeIn && Time < FadeInEndTime && FadeInEndTime != 0.f;
        if (bFadeOut || bFadeIn)
        {
            FLOAT Fade;
            FPlane Factor;
            if (!FadeOut || !(Time > FadeOutStartTime))
            {
                Fade = (FadeInEndTime - Time) / FadeInEndTime;
                Factor = FadeInFactor;
            }
            else
            {
                Fade = (Time - FadeOutStartTime) / (Particle.MaxLifetime - FadeOutStartTime);
                Factor = FadeOutFactor;
            }
            if (DrawStyle == 2)
            {
                Color = FPlane(0.5f, 0.5f, 0.5f, 1.f - Factor.W * Fade);
            }
            else if (DrawStyle == 1)
            {
                Color.W -= Factor.W * Fade;
            }
            else
            {
                Color.X -= Factor.X * Fade;
                Color.Y -= Factor.Y * Fade;
                Color.Z -= Factor.Z * Fade;
                Color.W -= Factor.W * Fade;
            }
        }

        if (Opacity < 1.f && DrawStyle != 0)
        {
            if (DrawStyle == 1 || DrawStyle == 2 || DrawStyle == 4)
            {
                Color.W *= Opacity;
            }
            else
            {
                Color.X *= Opacity;
                Color.Y *= Opacity;
                Color.Z *= Opacity;
            }
        }
        Particle.Color = PlaneToColor(Color.X, Color.Y, Color.Z, Color.W);

        if (CoordinateSystem == 1)
            BoundingBox += Rotation.TransformNormal(Particle.Location) + Owner->Location;
        else if (CoordinateSystem == 0 || CoordinateSystem == 2)
            BoundingBox += Particle.Location;

        const auto ClampAxis = [](FLOAT Limit, FLOAT& Value)
        {
            if (Limit != 0.f)
                Value = Value < -Limit ? -Limit : (Limit <= Value ? Limit : Value);
        };
        ClampAxis(MaxAbsVelocity.X, Particle.Velocity.X);
        ClampAxis(MaxAbsVelocity.Y, Particle.Velocity.Y);
        ClampAxis(MaxAbsVelocity.Z, Particle.Velocity.Z);

        const FVector Loss = RandVector(VelocityLossRange);
        Particle.Velocity.X -= Loss.X * Particle.Velocity.X * DeltaTime;
        Particle.Velocity.Y -= Loss.Y * Particle.Velocity.Y * DeltaTime;
        Particle.Velocity.Z -= Loss.Z * Particle.Velocity.Z * DeltaTime;

        UpdateParticle(DeltaTime, i);
    }

    FLOAT MaxScale = 1.f;
    if (UseSizeScale && !UseRegularSizeScale)
    {
        for (INT j = 0; j < SizeScale.Num(); j++)
        {
            if (MaxScale <= SizeScale[j].RelativeSize)
                MaxScale = SizeScale[j].RelativeSize;
        }
    }
    MaxSizeScale = MaxScale;

    if ((NumDead < MaxActiveParticles && ActiveParticles != NumDead) || Rate != 0.f || RespawnDeadParticles)
        AllParticlesDead = 0;
    else
        AllParticlesDead = 1;
    return ActiveParticles - NumDead;
}

namespace
{
    // port: every 30 s, the emitter classes that updated the most particles, to see where the emitter tick goes
    void PortCountParticles(AEmitter* Owner, INT Particles)
    {
        // keyed by the class's name, which outlives the class across level changes
        static TMap<INT, INT> Counts;
        static TMap<INT, INT> Ticks;
        static DOUBLE Next = 0.0;
        const INT Key = Owner->GetClass()->GetFName().GetIndex();
        if (INT* Count = Counts.Find(Key))
            *Count += Particles;
        else
            Counts.Set(Key, Particles);
        if (INT* Tick = Ticks.Find(Key))
            (*Tick)++;
        else
            Ticks.Set(Key, 1);
        // reading the clock can be a system call, so it is read every 256 calls
        static INT Calls = 0;
        if ((++Calls & 255) != 0)
            return;
        const DOUBLE Now = appSeconds();
        if (Now < Next)
            return;
        const UBOOL bFirst = Next == 0.0;
        Next = Now + 30.0;
        if (!bFirst)
        {
            INT Total = 0;
            for (INT i = 0; i < Counts.Num(); i++)
                Total += Counts.ValueAt(i);
            FString Line;
            TArray<INT> Used;
            for (INT n = 0; n < 10; n++)
            {
                INT Best = INDEX_NONE;
                for (INT i = 0; i < Counts.Num(); i++)
                {
                    INT Seen;
                    if (!Used.FindItem(i, Seen) && (Best == INDEX_NONE || Counts.ValueAt(i) > Counts.ValueAt(Best)))
                        Best = i;
                }
                if (Best == INDEX_NONE)
                    break;
                Used.AddItem(Best);
                const INT Name = Counts.KeyAt(Best);
                const INT* Tick = Ticks.Find(Name);
                Line += FString::Printf(TEXT("%s %d (%d emitter ticks), "), FName::GetEntry(Name) ? FName::GetEntry(Name)->Name : TEXT("?"),
                    Counts.ValueAt(Best), Tick ? *Tick : 0);
            }
            GLog->Logf(TEXT("particles updated in 30 s: %d; %s"), Total, *Line);
        }
        Counts.Empty();
        Ticks.Empty();
    }
}

// port: particle updates on the backend's worker. an emitter actor whose emitters neither trace (beams), read bones
// (skeletal locations) nor shape a ribbon from its owner hands its UpdateParticles calls to the worker as one job, in
// emitter order, while the rest of the level ticks; PortJoinParticles waits for them and adds the emitters' bounds to
// the actor's as the tick would have. nothing else in the update touches shared state but appRand.
void (*GPortParticleRun)(void (*Fn)(void*), void* Arg) = nullptr;
void (*GPortParticleWait)() = nullptr;

namespace
{
    constexpr INT PortJobEmitters = 16;
    struct FPortParticleJob
    {
        AEmitter* Owner;
        FLOAT DeltaTime;
        INT NumUpdates, NumBounds;
        UParticleEmitter* Updates[PortJobEmitters];
        UParticleEmitter* Bounds[PortJobEmitters];
    };
    constexpr INT PortMaxJobs = 512;
    FPortParticleJob GPortJobs[PortMaxJobs];
    INT GPortNumJobs = 0;
    UBOOL GPortJoining = 0;

    void PortRunParticleJob(void* Arg)
    {
        FPortParticleJob& Job = *static_cast<FPortParticleJob*>(Arg);
        for (INT i = 0; i < Job.NumUpdates; i++)
            Job.Updates[i]->UpdateParticles(Job.DeltaTime);
    }

    // whether this tick's updates can go to the worker
    UBOOL PortCanDefer(AEmitter* Owner)
    {
        if (!GPortParticleRun || GPortNumJobs >= PortMaxJobs || Owner->Emitters.Num() > PortJobEmitters)
            return 0;
        for (INT i = 0; i < Owner->Emitters.Num(); i++)
        {
            UParticleEmitter* Emitter = Owner->Emitters[i];
            if (!Emitter)
                continue;
            if (Emitter->IsA(UBeamEmitter::StaticClass()) || Emitter->IsA(URibbonEmitter::StaticClass()) || Emitter->UseSkeletalLocationAs != 0)
                return 0;
            // a warmup runs updates here first, which must not overtake an earlier emitter's job
            if (!Emitter->WarmedUp && Emitter->WarmupTicksPerSecond != 0.f && Emitter->RelativeWarmupTime != 0.f)
                return 0;
        }
        return 1;
    }
}

void PortJoinParticlesFor(AEmitter* Owner)
{
    for (INT j = 0; j < GPortNumJobs; j++)
    {
        if (GPortJobs[j].Owner == Owner)
        {
            PortJoinParticles();
            return;
        }
    }
}

void PortJoinParticles()
{
    if (!GPortNumJobs || GPortJoining)
        return;
    GPortJoining = 1;
    if (GPortParticleWait)
        GPortParticleWait();
    for (INT j = 0; j < GPortNumJobs; j++)
    {
        FPortParticleJob& Job = GPortJobs[j];
        for (INT i = 0; i < Job.NumBounds; i++)
        {
            if (Job.Bounds[i]->BoundingBox.IsValid)
                Job.Owner->BoundingBox += Job.Bounds[i]->BoundingBox;
        }
    }
    GPortNumJobs = 0;
    GPortJoining = 0;
}

// 0x000fcfbc
UBOOL AEmitter::Tick(FLOAT DeltaTime, ELevelTick TickType)
{
    if (!AActor::Tick(DeltaTime, TickType))
        return 0;
    FPortZone PortZone(PZ_EmitterTick, GetClass()->GetFName().GetIndex(), 0);
    if (!Initialized)
        Initialize();
    if (bDeleteMe || TickType == LEVELTICK_ViewportsOnly)
        return 1;

    BoundingBox.Min = FVector(0.f, 0.f, 0.f);
    BoundingBox.Max = FVector(0.f, 0.f, 0.f);
    BoundingBox.IsValid = 0;
    UseParticleProjectors = 0;
    UBOOL bAllFinished = 1;
    UBOOL bNoEmitters = 1;
    FPortParticleJob* PortJob = PortCanDefer(this) ? &GPortJobs[GPortNumJobs] : nullptr;
    if (PortJob)
    {
        PortJob->Owner = this;
        PortJob->DeltaTime = DeltaTime;
        PortJob->NumUpdates = PortJob->NumBounds = 0;
    }
    for (INT i = 0; i < Emitters.Num(); i++)
    {
        UParticleEmitter* Emitter = Emitters[i];
        if (!Emitter || Emitter->Disabled)
            continue;

        bNoEmitters = 0;
        UseParticleProjectors |= Emitter->AcceptsProjectors;
        Emitter->Owner = this;
        if (!Emitter->Initialized)
            Emitter->Initialize(Emitter->MaxParticles);
        Emitter->Owner = this;
        Emitter->RealDisableFogging = Emitter->DisableFogging || DisableFogging;

        if (Emitter->InitialDelay != 0.f)
        {
            Emitter->InitialDelay -= DeltaTime;
            if (0.f < Emitter->InitialDelay)
            {
                bAllFinished = 0;
                continue;
            }
            Emitter->InitialDelay = 0.f;
        }

        Emitter->GlobalOffset = GlobalOffset;

        if (!Emitter->WarmedUp && Emitter->WarmupTicksPerSecond != 0.f && Emitter->RelativeWarmupTime != 0.f)
        {
            const FLOAT Step = 1.f / Emitter->WarmupTicksPerSecond;
            const FLOAT Warmup = (Emitter->LifetimeRange.Max + Emitter->LifetimeRange.Min) * Emitter->RelativeWarmupTime * 0.5f;
            for (INT Tick = 0; Tick < static_cast<INT>(Emitter->WarmupTicksPerSecond * Warmup); Tick++)
                Emitter->UpdateParticles(Step);
            Emitter->WarmedUp = 1;
        }

        if (!Emitter->AllParticlesDead)
        {
            if (Emitter->Inactive)
            {
                LightType = 0;
                Emitter->InactiveTime += DeltaTime;
            }
            else
            {
                Emitter->InactiveTime = 0.f;
            }
            if (Emitter->SecondsBeforeInactive == 0.f || Emitter->InactiveTime <= Emitter->SecondsBeforeInactive)
            {
                if (PortJob)
                    PortJob->Updates[PortJob->NumUpdates++] = Emitter;
                else
                    Emitter->UpdateParticles(DeltaTime);
                if (GPortProfileOn)
                    PortCountParticles(this, Min(Emitter->ActiveParticles, Emitter->MaxActiveParticles));
            }
            Emitter->Inactive = 1;
            bAllFinished = 0;
        }
        else if (Emitter->AutoReset && !AutoReset)
        {
            if (Emitter->TimeTillReset - DeltaTime <= 0.f)
            {
                Emitter->TimeTillReset = Emitter->AutoResetTimeRange.GetRand();
                Emitter->Reset();
            }
            else
            {
                Emitter->TimeTillReset -= DeltaTime;
            }
        }
        else if (Emitter->AutoDestroy && !AutoDestroy)
        {
            Emitter->Disabled = 1;
        }

        if (PortJob)
            PortJob->Bounds[PortJob->NumBounds++] = Emitter;
        else if (Emitter->BoundingBox.IsValid)
            BoundingBox += Emitter->BoundingBox;
    }
    if (PortJob && PortJob != &GPortJobs[GPortNumJobs])
    {
        // a join during the loop moved the list: this tick's updates run here instead
        PortRunParticleJob(PortJob);
        for (INT i = 0; i < PortJob->NumBounds; i++)
            if (PortJob->Bounds[i]->BoundingBox.IsValid)
                BoundingBox += PortJob->Bounds[i]->BoundingBox;
    }
    else if (PortJob)
    {
        if (PortJob->NumUpdates)
        {
            GPortNumJobs++;
            GPortParticleRun(PortRunParticleJob, PortJob);
        }
        else
        {
            // nothing to update: the bounds are added now, as without a job
            for (INT i = 0; i < PortJob->NumBounds; i++)
                if (PortJob->Bounds[i]->BoundingBox.IsValid)
                    BoundingBox += PortJob->Bounds[i]->BoundingBox;
        }
    }

    if (Emitters.Num() > 0)
    {
        if (!bAllFinished)
        {
            ClearRenderData();
            return 1;
        }
        if (!bNoEmitters && AutoDestroy)
        {
            XLevel->DestroyActor(this, 0);
            return 1;
        }
    }

    if (AutoReset && !AutoDestroy)
    {
        if (TimeTillReset - DeltaTime <= 0.f)
        {
            GlobalOffset = RandVector(GlobalOffsetRange);
            TimeTillReset = TimeTillResetRange.GetRand();
            for (INT i = 0; i < Emitters.Num(); i++)
                Emitters[i]->Reset();
            if (SpawnSound && GEngine && GEngine->Audio && Emitters.Num() > 0)
                GEngine->Audio->PlayUSound(this, SpawnSound, Location, 0x400, -1.f, 0, 0);
        }
        else
        {
            TimeTillReset -= DeltaTime;
        }
    }
    LightType = 0;
    ClearRenderData();
    return 1;
}

// 0x0014666b
void UBeamEmitter::Scale(FLOAT Factor)
{
    UParticleEmitter::Scale(Factor);
    for (INT i = 0; i < BeamEndPoints.Num(); i++)
    {
        FRangeVector& Offset = BeamEndPoints[i].Offset;
        Offset.X.Min *= Factor;
        Offset.X.Max *= Factor;
        Offset.Y.Min *= Factor;
        Offset.Y.Max *= Factor;
        Offset.Z.Min *= Factor;
        Offset.Z.Max *= Factor;
    }
    BeamDistanceRange.Min *= Factor;
    BeamDistanceRange.Max *= Factor;
    const auto ScaleNoise = [Factor](FRangeVector& Range)
    {
        Range.X.Min *= Factor;
        Range.X.Max *= Factor;
        Range.Y.Min *= Factor;
        Range.Y.Max *= Factor;
        Range.Z.Min *= Factor;
        Range.Z.Max *= Factor;
    };
    ScaleNoise(LowFrequencyNoiseRange);
    ScaleNoise(HighFrequencyNoiseRange);
}

// 0x0014664d
void UBeamEmitter::PostEditChange()
{
    UParticleEmitter::PostEditChange();
    CleanUp();
    Initialize(MaxParticles);
}

// 0x00147b1d
void UBeamEmitter::Initialize(INT InMaxParticles)
{
    UParticleEmitter::Initialize(InMaxParticles);
    SheetsUsed = RotatingSheets == 0 ? 1 : RotatingSheets;
    VerticesPerParticle = HighFrequencyPoints * SheetsUsed * 2;
    const INT Segments = (HighFrequencyPoints - 1) * SheetsUsed;
    PrimitivesPerParticle = Segments * 2;
    IndicesPerParticle = Segments * 6;
    HFPoints.AddZeroed(HighFrequencyPoints * InMaxParticles);
    LFPoints.AddZeroed(LowFrequencyPoints * InMaxParticles);
    FindBeamEndActors();
}

// 0x00147bf9
void UBeamEmitter::CleanUp()
{
    HFPoints.Empty();
    LFPoints.Empty();
    UParticleEmitter::CleanUp();
}

// 0x00147a9d
static void TriggerActor(AActor* Actor, AActor* Other)
{
    static FName NAME_Trigger(TEXT("Trigger"), FNAME_Intrinsic);
    if (!Actor->IsProbing(NAME_Trigger))
        return;
    struct { AActor* Other; APawn* EventInstigator; } Parms = { Other, nullptr };
    Actor->ProcessEvent(Actor->FindFunctionChecked(NAME_Trigger), &Parms);
}

// 0x00147d21
void UBeamEmitter::SpawnParticle(INT Index, FLOAT SpawnTime, INT Flags, INT SpawnFlags, const FVector& LocalLocationOffset, const FMatrix& Rotation)
{
    UParticleEmitter::SpawnParticle(Index, SpawnTime, Flags, SpawnFlags, LocalLocationOffset, Rotation);
    FParticle& Particle = Particles[Index];

    // pick an end point by weight
    INT EndPoint = INDEX_NONE;
    if (DetermineEndPointBy > 1 && DetermineEndPointBy < 6)
    {
        UBOOL bPicked = 0;
        if (BeamValueSum != 0.f)
        {
            const FLOAT Pick = appRand() * BeamValueSum * RandScale;
            FLOAT Total = 0.f;
            for (INT i = 0; i < BeamEndPoints.Num(); i++)
            {
                if (Total < Pick && Pick <= BeamEndPoints[i].Weight + Total)
                {
                    EndPoint = i;
                    bPicked = 1;
                    break;
                }
                Total += BeamEndPoints[i].Weight;
            }
        }
        if (!bPicked && BeamEndPoints.Num() != 0)
            EndPoint = 0;
    }

    if (DetermineEndPointBy == 4 && CoordinateSystem == 1)
        GLog->Logf(TEXT("PTCS_Relative is not supported in conjunction with PTEP_TraceOffset"));

    FVector Direction(0.f, 0.f, 0.f);
    FVector EndLocation(0.f, 0.f, 0.f);
    UBOOL bHasEnd = 0;
    switch (DetermineEndPointBy)
    {
    case 0:
        Direction = Particle.Velocity * Particle.MaxLifetime;
        break;
    case 1:
    {
        const FLOAT SizeSquared = Particle.Velocity.Z * Particle.Velocity.Z + Particle.Velocity.X * Particle.Velocity.X + Particle.Velocity.Y * Particle.Velocity.Y;
        if (SizeSquared != 0.f)
        {
            const FLOAT Inverse = 1.f / appSqrt(SizeSquared);
            Particle.Velocity = FVector(Inverse * Particle.Velocity.X, Particle.Velocity.Y * Inverse, Particle.Velocity.Z * Inverse);
        }
        Direction = Particle.Velocity * BeamDistanceRange.GetRand();
        break;
    }
    case 2:
        if (EndPoint != INDEX_NONE)
        {
            Direction = RandVector(BeamEndPoints[EndPoint].Offset);
            EndLocation = Direction + Particle.Location;
            bHasEnd = 1;
        }
        break;
    case 3:
        if (EndPoint != INDEX_NONE && EndPoint < HitActors.Num() && HitActors[EndPoint])
        {
            AActor* Target = HitActors[EndPoint];
            Direction = Target->Location - Particle.Location;
            EndLocation = Target->Location;
            bHasEnd = 1;
            if (TriggerEndpoint)
                TriggerActor(Target, Owner);
        }
        break;
    case 4:
        if (EndPoint != INDEX_NONE)
        {
            const FVector Offset = RandVector(BeamEndPoints[EndPoint].Offset);
            EndLocation = Offset + Particle.Location;
            Direction = Offset;
            bHasEnd = 1;
            FCheckResult Hit(1.f);
            if (!Owner->XLevel->SingleLineCheck(Hit, Owner, EndLocation, Particle.Location, 0xdf, FVector(0.f, 0.f, 0.f)))
            {
                EndLocation = Hit.Location;
                Direction = Hit.Location - Particle.Location;
            }
        }
        break;
    case 5:
        if (EndPoint != INDEX_NONE)
        {
            EndLocation = RandVector(BeamEndPoints[EndPoint].Offset);
            Direction = EndLocation - Particle.Location;
            bHasEnd = 1;
        }
        break;
    default:
        break;
    }
    if (NoiseDeterminesEndPoint)
        bHasEnd = 0;

    // the first scale factor before position 0 is 1
    const auto ScaleAt = [](const TArray<FParticleBeamScale>& Scales, FLOAT Position, FVector& Result)
    {
        const FLOAT Scaled = Frac(Position);
        for (INT i = 0; i < Scales.Num(); i++)
        {
            if (Scaled <= Scales[i].RelativeLength)
            {
                FVector Begin(1.f, 1.f, 1.f);
                FLOAT Start = 0.f;
                if (i != 0)
                {
                    Begin = Scales[i - 1].FrequencyScale;
                    Start = Scales[i - 1].RelativeLength;
                }
                const FLOAT Blend = Scales[i].RelativeLength != 0.f ? (Scaled - Start) / (Scales[i].RelativeLength - Start) : 1.f;
                Result = (Scales[i].FrequencyScale - Begin) * Blend + Begin;
                return 1;
            }
        }
        return 0;
    };

    const INT NumHigh = HighFrequencyPoints;
    const INT NumLow = LowFrequencyPoints;
    const FLOAT HighStep = 1.f / static_cast<FLOAT>(NumHigh - 1);
    const FLOAT LowStep = 1.f / static_cast<FLOAT>(NumLow - 1);
    const FLOAT HighScale = 1.f / static_cast<FLOAT>(NumHigh);
    const FLOAT LowScale = 1.f / static_cast<FLOAT>(NumLow);

    FVector* Low = &LFPoints[NumLow * Index];
    Low[0] = Particle.Location;
    FVector Noise(0.f, 0.f, 0.f);
    for (INT i = 1; i < NumLow; i++)
    {
        if (!UseLowFrequencyScale)
        {
            Noise = RandVector(LowFrequencyNoiseRange);
        }
        else
        {
            FVector Scale;
            // faithful: the scaled form draws from the high frequency range
            if (ScaleAt(LFScaleFactors, (LFScaleRepeats + 1.f) * static_cast<FLOAT>(i) * LowScale, Scale))
            {
                const FVector Rand = RandVector(HighFrequencyNoiseRange);
                Noise = FVector(Rand.X * Scale.X, Rand.Y * Scale.Y, Rand.Z * Scale.Z);
            }
        }
        const FLOAT Along = static_cast<FLOAT>(i) * LowStep;
        Low[i] = Direction * Along + Particle.Location + Noise;
    }
    if (bHasEnd)
        Low[NumLow - 1] = EndLocation;

    FParticleBeamData* High = &HFPoints[NumHigh * Index];
    High[0].Location = Low[0];
    High[0].T = 0.f;

    FLOAT Blend = HighStep;
    const FVector* LowA = Low;
    Noise = FVector(0.f, 0.f, 0.f);
    for (INT i = 1; i < NumHigh; i++)
    {
        if (!UseHighFrequencyScale)
        {
            Noise = RandVector(HighFrequencyNoiseRange);
        }
        else
        {
            FVector Scale;
            if (ScaleAt(HFScaleFactors, (HFScaleRepeats + 1.f) * static_cast<FLOAT>(i) * HighScale, Scale))
            {
                const FVector Rand = RandVector(HighFrequencyNoiseRange);
                Noise = FVector(Rand.X * Scale.X, Rand.Y * Scale.Y, Rand.Z * Scale.Z);
            }
        }
        const FLOAT Weight = static_cast<FLOAT>(NumLow - 1) * Blend;
        const FLOAT Inverse = 1.f - Weight;
        const FVector& A = LowA[0];
        const FVector& B = LowA[1];
        High[i].Location = FVector(Inverse * A.X + B.X * Weight + Noise.X, A.Y * Inverse + B.Y * Weight + Noise.Y, A.Z * Inverse + B.Z * Weight + Noise.Z);
        High[i].T = static_cast<FLOAT>(i) * HighStep;

        if (UseBranching && BranchHFPointsRange.Min <= static_cast<FLOAT>(i) && static_cast<FLOAT>(i) <= BranchHFPointsRange.Max)
        {
            const FLOAT Roll = appRand() * RandScale;
            if (Roll <= BranchProbability.GetRand() && BranchEmitter > -1)
            {
                UParticleEmitter* Branch = Owner->Emitters[BranchEmitter];
                if (Branch->Initialized && Branch != this)
                {
                    Branch->Owner = Owner;
                    for (INT Count = static_cast<INT>(BranchSpawnAmountRange.GetRand()); Count > 0; Count--)
                    {
                        Branch->SpawnParticle(Branch->ParticleIndex, SpawnTime, 0, 3, High[i].Location, Rotation);
                        if (LinkupLifetime)
                        {
                            Branch->Particles[Branch->ParticleIndex].Time = Particle.Time;
                            Branch->Particles[Branch->ParticleIndex].MaxLifetime = Particle.MaxLifetime;
                        }
                        const INT Next = Branch->ParticleIndex + 1;
                        if (Branch->ActiveParticles < Next)
                            Branch->ActiveParticles = Next;
                        Branch->ParticleIndex = Next % Branch->MaxActiveParticles;
                    }
                }
            }
        }

        Blend += HighStep;
        if (LowStep <= Blend)
        {
            LowA++;
            Blend -= LowStep;
        }
    }
    if (bHasEnd)
        High[NumHigh - 1].Location = EndLocation;
}

// 0x00146eaa
INT UBeamEmitter::UpdateParticles(FLOAT DeltaTime)
{
    BeamValueSum = 0.f;
    for (INT i = 0; i < BeamEndPoints.Num(); i++)
        BeamValueSum += BeamEndPoints[i].Weight;
    if (HitActors.Num() != BeamEndPoints.Num())
        FindBeamEndActors();
    if (!Owner)
        return 0;

    if (BranchEmitter > -1)
    {
        const INT LastEmitter = Owner->Emitters.Num() - 1;
        BranchEmitter = BranchEmitter < LastEmitter ? BranchEmitter : LastEmitter;
    }

    const INT Alive = UParticleEmitter::UpdateParticles(DeltaTime);
    TimeSinceLastDynamicNoise += DeltaTime;

    // the beam's two ends bound it, whatever the particles did
    BoundingBox.Min = FVector(0.f, 0.f, 0.f);
    BoundingBox.Max = FVector(0.f, 0.f, 0.f);
    BoundingBox.IsValid = 0;
    for (INT i = 0; i < ActiveParticles; i++)
    {
        if (!(Particles[i].Flags & 1))
            continue;
        const FVector& Start = HFPoints[HighFrequencyPoints * i].Location;
        const FVector& End = HFPoints[(i + 1) * HighFrequencyPoints - 1].Location;
        if (CoordinateSystem == 1)
        {
            BoundingBox += Owner->Location + Start;
            BoundingBox += Owner->Location + End;
        }
        else
        {
            BoundingBox += Start;
            BoundingBox += End;
        }
    }

    // 0x00146e6d is a range's width
    const auto Width = [](const FRange& Range)
    {
        return (Range.Min < Range.Max ? Range.Max : Range.Min) - (Range.Max < Range.Min ? Range.Max : Range.Min);
    };
    const auto Widest = [&](const FRangeVector& Range)
    {
        FLOAT Result = Width(Range.Z);
        if (Result < Width(Range.Y))
            Result = Width(Range.Y);
        if (Result < Width(Range.X))
            Result = Width(Range.X);
        return Result;
    };
    const FLOAT Size = StartSizeRange.X.Min < StartSizeRange.X.Max ? StartSizeRange.X.Max : StartSizeRange.X.Min;
    BoundingBox = BoundingBox.ExpandBy(MaxSizeScale * Size * (Widest(LowFrequencyNoiseRange) + Widest(HighFrequencyNoiseRange)));

    if (CoordinateSystem == 1)
    {
        const FVector Inverse(0.f - Owner->Location.X, 0.f - Owner->Location.Y, 0.f - Owner->Location.Z);
        const FMatrix Transform = FTranslationMatrix(Inverse) * FRotationTranslationMatrix(Owner->Rotation, FVector(0.f, 0.f, 0.f)) * FTranslationMatrix(Owner->Location);
        FBox Result;
        Result.Min = FVector(0.f, 0.f, 0.f);
        Result.Max = FVector(0.f, 0.f, 0.f);
        Result.IsValid = 0;
        const FVector Corners[2] = { BoundingBox.Min, BoundingBox.Max };
        for (INT X = 0; X < 2; X++)
        {
            for (INT Y = 0; Y < 2; Y++)
            {
                for (INT Z = 0; Z < 2; Z++)
                    Result += Transform.TransformFVector(FVector(Corners[X].X, Corners[Y].Y, Corners[Z].Z));
            }
        }
        BoundingBox = Result;
    }
    return Alive;
}

// 0x001494d3
void UMeshEmitter::Initialize(INT InMaxParticles)
{
    UParticleEmitter::Initialize(InMaxParticles);
    if (StaticMesh)
    {
        const FBox& Box = StaticMesh->BoundingBox;
        MeshExtent = FVector(Max(Box.Min.X, Box.Max.X), Max(Box.Min.Y, Box.Max.Y), Max(Box.Min.Z, Box.Max.Z));
        MeshExtent = MeshExtent - Box.GetCenter();
        WorldDistortion = 0;
        // the xbox counts sections and indexes materials with it
        for (INT i = 0; i < StaticMesh->Sections.Num(); i++)
        {
            UHsWorldDistortion* Distortion = Cast<UHsWorldDistortion>(StaticMesh->Materials[i].Material);
            if (Distortion && !Distortion->VortexEffect)
                WorldDistortion = 1;
        }
    }
    RealExtentMultiplier = FVector(MeshExtent.X * ExtentMultiplier.X, MeshExtent.Y * ExtentMultiplier.Y, MeshExtent.Z * ExtentMultiplier.Z);
}

// 0x0014964c
INT UMeshEmitter::UpdateParticles(FLOAT DeltaTime)
{
    const INT Alive = UParticleEmitter::UpdateParticles(DeltaTime);
    if (!BoundingBox.IsValid)
        return Alive;

    FLOAT Size;
    if (!UniformSize)
    {
        const FLOAT Z = StartSizeRange.Z.Min < StartSizeRange.Z.Max ? StartSizeRange.Z.Max : StartSizeRange.Z.Min;
        const FLOAT Y = StartSizeRange.Y.Min < StartSizeRange.Y.Max ? StartSizeRange.Y.Max : StartSizeRange.Y.Min;
        FLOAT X = StartSizeRange.X.Min < StartSizeRange.X.Max ? StartSizeRange.X.Max : StartSizeRange.X.Min;
        if (X < Y)
            X = Y;
        Size = X < Z ? Z : X;
    }
    else
    {
        Size = StartSizeRange.X.Max <= StartSizeRange.X.Min ? StartSizeRange.X.Min : StartSizeRange.X.Max;
    }
    const FLOAT Scaled = Size * MaxSizeScale;
    FLOAT Largest = MeshExtent.X < MeshExtent.Y ? MeshExtent.Y : MeshExtent.X;
    if (Largest < MeshExtent.Z)
        Largest = MeshExtent.Z;
    BoundingBox = BoundingBox.ExpandBy(Largest * Scaled * 2.f);
    if (Owner)
    {
        const FVector& Pivot = Owner->PrePivot;
        BoundingBox = BoundingBox.ExpandBy(appSqrt(Pivot.X * Pivot.X + Pivot.Y * Pivot.Y + Pivot.Z * Pivot.Z) * Scaled);
    }
    return Alive;
}

// 0x0015125e
void USparkEmitter::Initialize(INT InMaxParticles)
{
    UParticleEmitter::Initialize(InMaxParticles);
    const FLOAT Largest = LineSegmentsRange.Max <= LineSegmentsRange.Min ? LineSegmentsRange.Min : LineSegmentsRange.Max;
    NumSegments = static_cast<INT>(2.f < Largest ? Largest : 2.f);
    PrimitivesPerParticle = NumSegments;
    VerticesPerParticle = NumSegments * 2;
    IndicesPerParticle = NumSegments * 2;
    SparkData.AddZeroed(InMaxParticles);
}

// 0x001512e9
void USparkEmitter::CleanUp()
{
    UParticleEmitter::CleanUp();
    SparkData.Empty();
}

// 0x0015119d
void USparkEmitter::SpawnParticle(INT Index, FLOAT SpawnTime, INT Flags, INT SpawnFlags, const FVector& LocalLocationOffset, const FMatrix& Rotation)
{
    UParticleEmitter::SpawnParticle(Index, SpawnTime, Flags, SpawnFlags, LocalLocationOffset, Rotation);
    SparkData[Index].TimeBeforeVisible = TimeBeforeVisibleRange.GetRand();
    SparkData[Index].TimeBetweenSegments = TimeBetweenSegmentsRange.GetRand();
    SparkData[Index].StartLocation = Particles[Index].Location;
    SparkData[Index].StartVelocity = Particles[Index].Velocity;
}

// 0x00151150
INT USparkEmitter::UpdateParticles(FLOAT DeltaTime)
{
    const INT Alive = UParticleEmitter::UpdateParticles(DeltaTime);
    if (BoundingBox.IsValid)
        BoundingBox = BoundingBox.ExpandBy(MaxSizeScale);
    return Alive;
}

// 0x00151779
void USpriteEmitter::Initialize(INT InMaxParticles)
{
    UParticleEmitter::Initialize(InMaxParticles);
    FVector Normal = ProjectionNormal;
    const FLOAT SizeSquared = Normal.Z * Normal.Z + Normal.Y * Normal.Y + Normal.X * Normal.X;
    if (SizeSquared != 0.f)
    {
        const FLOAT Inverse = 1.f / appSqrt(SizeSquared);
        Normal = FVector(Inverse * Normal.X, Normal.Y * Inverse, Normal.Z * Inverse);
    }
    RealProjectionNormal = Normal;
    UniformSize = UniformSize || UseDirectionAs == 0;
}

// 0x001518fc
INT USpriteEmitter::UpdateParticles(FLOAT DeltaTime)
{
    const INT Alive = UParticleEmitter::UpdateParticles(DeltaTime);
    if (!BoundingBox.IsValid)
        return Alive;
    FLOAT Size;
    if (!UniformSize)
    {
        const FLOAT Y = StartSizeRange.Y.Min < StartSizeRange.Y.Max ? StartSizeRange.Y.Max : StartSizeRange.Y.Min;
        const FLOAT X = StartSizeRange.X.Min < StartSizeRange.X.Max ? StartSizeRange.X.Max : StartSizeRange.X.Min;
        Size = X < Y ? Y : X;
    }
    else
    {
        Size = StartSizeRange.X.Max <= StartSizeRange.X.Min ? StartSizeRange.X.Min : StartSizeRange.X.Max;
    }
    BoundingBox = BoundingBox.ExpandBy(Size * MaxSizeScale);
    return Alive;
}

// 0x001542e1
void UTrailEmitter::Initialize(INT InMaxParticles)
{
    UParticleEmitter::Initialize(InMaxParticles);
    TrailData.AddZeroed(MaxPointsPerTrail * InMaxParticles);
    TrailInfo.AddZeroed(InMaxParticles);
}

// 0x00154367
void UTrailEmitter::CleanUp()
{
    UParticleEmitter::CleanUp();
    TrailData.Empty();
    TrailInfo.Empty();
}

// 0x00153dce. the first two points of a new trail are the spawn point.
void UTrailEmitter::SpawnParticle(INT Index, FLOAT SpawnTime, INT Flags, INT SpawnFlags, const FVector& LocalLocationOffset, const FMatrix& Rotation)
{
    UParticleEmitter::SpawnParticle(Index, SpawnTime, Flags, SpawnFlags, LocalLocationOffset, Rotation);
    FParticle& Particle = Particles[Index];
    FParticleTrailInfo& Info = TrailInfo[Index];
    Info.TrailIndex = 1;
    Info.NumPoints = 2;
    Info.LastLocation = Particle.Location;
    const DOUBLE Time = Particle.Time;
    for (INT i = 0; i < 2; i++)
    {
        FParticleTrailData& Data = TrailData[MaxPointsPerTrail * Index + i];
        Data.Location = Particle.Location;
        Data.Color = Particle.Color;
        Data.Size = Particle.Size.X;
        memcpy(&Data.DoubleDummy1, &Time, sizeof(DOUBLE));
    }
}

// 0x00153f41
INT UTrailEmitter::UpdateParticles(FLOAT DeltaTime)
{
    const INT Alive = UParticleEmitter::UpdateParticles(DeltaTime);
    BoundingBox = BoundingBox.ExpandBy(MaxSizeScale);
    return Alive;
}

// 0x00153fac. a new point goes down once the particle is far enough from the last one.
void UTrailEmitter::UpdateParticle(FLOAT DeltaTime, INT Index)
{
    FParticle& Particle = Particles[Index];
    FParticleTrailInfo& Info = TrailInfo[Index];
    INT NumPoints = Info.NumPoints;
    INT TrailIndex = Info.TrailIndex;
    if (DistanceThreshold * DistanceThreshold <= (Info.LastLocation - Particle.Location).SizeSquared())
    {
        if (++TrailIndex == MaxPointsPerTrail)
            TrailIndex = 0;
        if (MaxPointsPerTrail < ++NumPoints)
            NumPoints = MaxPointsPerTrail;
        Info.LastLocation = Particle.Location;
    }
    FParticleTrailData& Data = TrailData[TrailIndex + MaxPointsPerTrail * Index];
    Data.Location = Particle.Location;
    Data.Color = Particle.Color;
    Data.Size = Particle.Size.X;
    const DOUBLE Time = Owner->Level->TimeSeconds;
    memcpy(&Data.DoubleDummy1, &Time, sizeof(DOUBLE));
    Info.NumPoints = NumPoints;
    Info.TrailIndex = TrailIndex;
}

// 0x0014eb78
INT URibbonEmitter::UpdateParticles(FLOAT DeltaTime)
{
    const INT Alive = UParticleEmitter::UpdateParticles(DeltaTime);
    if (!Owner || Particles.Num() == 0 || !(Particles[0].Flags & 1))
        return Alive;

    Particles[0].Location = Owner->Location;

    if (BoundingBox.IsValid)
    {
        for (INT i = 0; i < RibbonPoints.Num(); i++)
        {
            const FRibbonPoint& Point = RibbonPoints[i];
            if (CoordinateSystem == 0 || CoordinateSystem == 2)
            {
                BoundingBox += Point.Location + Point.AxisNormal * Point.Width * (1.f - PointOriginOffset);
                BoundingBox += Point.Location - Point.AxisNormal * Point.Width * PointOriginOffset;
            }
            else if (CoordinateSystem == 1)
            {
                BoundingBox += Point.Location + Owner->Location + Point.AxisNormal * Point.Width * (1.f - PointOriginOffset);
                BoundingBox += (Owner->Location + Point.Location) - Point.AxisNormal * Point.Width * PointOriginOffset;
            }
        }
    }

    UBOOL bDecay = 0;
    if (!bSamplePoints || KillPending != 0)
    {
        if (KillPending != 0)
        {
            if (!bKilled)
            {
                bKilled = 1;
                if (bSyncDecayWhenKilled)
                    RealSampleRate = (Particles[0].MaxLifetime - Particles[0].Time) / static_cast<FLOAT>(RibbonPoints.Num() - 1);
            }
        }
        if (bDecayPointsWhenStopped && RibbonPoints.Num() != 0)
        {
            bDecaying = 1;
            SampleTimer += DeltaTime;
            if (SampleTimer >= RealSampleRate)
            {
                SampleTimer = 0.f;
                bDecay = 1;
            }
        }
    }
    else
    {
        FVector Location(0.f, 0.f, 0.f);
        FVector Axis(0.f, 0.f, 0.f);
        FLOAT Width = RibbonWidth;
        GetNewRibbonPoint(&Location, &Axis, &Width);
        if (Axis.X == 0.f && Axis.Y == 0.f && Axis.Z == 0.f)
            return RibbonPoints.Num();

        const UBOOL bFirstPoint = RibbonPoints.Num() == 0;
        if (bFirstPoint)
        {
            RibbonPoints.AddZeroed();
        }
        RibbonPoints[0].Location = Location;
        RibbonPoints[0].AxisNormal = Axis;
        RibbonPoints[0].Width = Width;

        // the particle's velocity, in the emitter's own space
        const FVector Velocity = Particles[0].Velocity;
        const auto Inverse = [&](FVector Axis2)
        {
            const INT Yaw = Owner->Rotation.Yaw, Pitch = Owner->Rotation.Pitch, Roll = Owner->Rotation.Roll;
            const FLOAT SY = GMath.SinTab(Yaw), CY = GMath.CosTab(Yaw);
            const FVector A(Axis2.X * CY + Axis2.Y * SY, Axis2.Y * CY - Axis2.X * SY, Axis2.Z);
            const FLOAT SP = GMath.SinTab(Pitch), CP = GMath.CosTab(Pitch);
            const FVector B(A.Z * SP + A.X * CP, A.Y, A.Z * CP - A.X * SP);
            const FLOAT SR = GMath.SinTab(Roll), CR = GMath.CosTab(Roll);
            return FVector(B.X, B.Y * CR - B.Z * SR, B.Z * CR + B.Y * SR);
        };
        const FVector X = Inverse(FVector(1.f, 0.f, 0.f));
        const FVector Y = Inverse(FVector(0.f, 1.f, 0.f));
        const FVector Z = Inverse(FVector(0.f, 0.f, 1.f));
        const FVector Moved(Velocity.Z * X.Z + Velocity.Y * X.Y + Velocity.X * X.X,
            Velocity.Z * Y.Z + Velocity.Y * Y.Y + Velocity.X * Y.X,
            Velocity.Z * Z.Z + Velocity.Y * Z.Y + Velocity.X * Z.X);

        for (INT i = 1; i < RibbonPoints.Num(); i++)
            RibbonPoints[i].Location = Moved * DeltaTime + RibbonPoints[i].Location;
        LastSampledPoint.Location = Moved * DeltaTime + LastSampledPoint.Location;

        SampleTimer += DeltaTime;
        UBOOL bTooClose = 0;
        if (RealSampleRate <= SampleTimer)
        {
            UBOOL bAdd = 1;
            if (!bFirstPoint)
            {
                const FLOAT SizeSquared = (Location - LastSampledPoint.Location).SizeSquared();
                const FLOAT Distance = SizeSquared != 0.f ? appSqrt(SizeSquared) : 0.f;
                if (Distance < MinSampleDist && MinSampleDot < (Axis | LastSampledPoint.AxisNormal))
                {
                    SampleTimer = RealSampleRate;
                    bTooClose = 1;
                    bAdd = 0;
                }
            }
            if (bAdd)
            {
                bDecaying = 0;
                RibbonPoints.AddZeroed();
                memmove(&RibbonPoints[2], &RibbonPoints[1], (RibbonPoints.Num() - 2) * sizeof(FRibbonPoint));
                memset(&RibbonPoints[1], 0, sizeof(FRibbonPoint));
                SampleTimer = 0.f;
                RibbonPoints[1].Location = Location;
                RibbonPoints[1].AxisNormal = Axis;
                RibbonPoints[1].Width = Width;
                LastSampledPoint = RibbonPoints[1];
            }
        }
        if (bDecayPoints && bTooClose)
        {
            bDecaying = 1;
            if (RibbonPoints.Num() > 1)
                RibbonPoints.Remove(RibbonPoints.Num() - 1);
            SampleTimer = 0.f;
        }
        if (RibbonPoints.Num() > NumPoints)
            bDecay = 1;
    }
    if (bDecay)
        RibbonPoints.Remove(RibbonPoints.Num() - 1);
    return RibbonPoints.Num();
}

// 0x0014eb22
void URibbonEmitter::SpawnParticle(INT Index, FLOAT SpawnTime, INT Flags, INT SpawnFlags, const FVector& LocalLocationOffset, const FMatrix& Rotation)
{
    UParticleEmitter::SpawnParticle(Index, SpawnTime, Flags, SpawnFlags, LocalLocationOffset, Rotation);
    if (bSamplePoints)
        RibbonPoints.Empty();
    RealSampleRate = SampleRate;
    RealDecayRate = DecayRate;
}

// 0x0014d3f5
void URibbonEmitter::PostLoad()
{
    MaxParticles = 1;
    UParticleEmitter::PostLoad();
}

// 0x0014d431
void URibbonEmitter::Initialize(INT InMaxParticles)
{
    UParticleEmitter::Initialize(InMaxParticles);
    bKilled = 0;
    RealDecayRate = DecayRate;
    RealSampleRate = SampleRate;
    SampleTimer = SampleRate;
    SheetsUsed = NumSheets < 1 ? 1 : NumSheets;
}

void UTrailEmitter::PostEditChange()
{
    UParticleEmitter::PostEditChange();
    if (MaxPointsPerTrail < 4)
        MaxPointsPerTrail = 3;
    CleanUp();
    Initialize(MaxParticles);
}

// the xbox does not check Owner
FString UParticleEmitter::GetDescription() const
{
    return FString(GetClass()->GetName()) + TEXT(" ( ") + Owner->GetFullName() + TEXT(")");
}

void UParticleEmitter::PostLoad()
{
    UObject::PostLoad();
    Initialize(MaxParticles);
}

void UParticleEmitter::Destroy()
{
    CleanUp();
    UObject::Destroy();
}

void URibbonEmitter::PostEditChange()
{
    MaxParticles = 1;
    UParticleEmitter::PostEditChange();
}

void URibbonEmitter::CleanUp()
{
    UParticleEmitter::CleanUp();
    if (bSamplePoints)
        RibbonPoints.Empty();
}
