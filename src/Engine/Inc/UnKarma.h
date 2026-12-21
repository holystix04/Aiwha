#pragma once

#include "Core.h"
#include "Karma.h"

class UMaterial;

// karma works in metres; one is 50 unreal units
const FLOAT K_ME2UScale = 50.f;

// rotator units to radians and back. karma's own constants, a little off PI / 32768 (9.58738e-05):
// the xbox and the pc load these two in the ragdoll spin, the hinge and the cone limit
const FLOAT K_U2Rad = 0.000095875262f;
const FLOAT K_Rad2U = 10430.2192f;

// 0x0007ea38. a karma transform: the rotation and the position in metres.
inline void KU2METransform(FLOAT* TM, const FVector& Position, const FRotator& Rotation)
{
    FMatrix& M = *reinterpret_cast<FMatrix*>(TM);
    M = FRotationTranslationMatrix(Rotation, Position);
    M.M[3][0] *= 1.f / K_ME2UScale;
    M.M[3][1] *= 1.f / K_ME2UScale;
    M.M[3][2] *= 1.f / K_ME2UScale;
    M.M[3][3] = 1.f;
}

// 0x0007ea9f. the position in unreal units and the rotation of a karma transform.
inline void KME2UTransform(FVector* Position, FRotator* Rotation, const FLOAT* TM)
{
    FMatrix M = *reinterpret_cast<const FMatrix*>(TM);
    M.M[3][0] *= K_ME2UScale;
    M.M[3][1] *= K_ME2UScale;
    M.M[3][2] *= K_ME2UScale;
    M.M[3][3] = 1.f;
    *Position = FVector(M.M[3][0], M.M[3][1], M.M[3][2]);
    *Rotation = M.Rotator();
}

// 0x0007eb49
inline FVector KME2UPosition(const FLOAT* V)
{
    return FVector(V[0] * K_ME2UScale, V[1] * K_ME2UScale, V[2] * K_ME2UScale);
}

// 0x0007eb18
inline FVector KU2MEPosition(const FVector& V)
{
    return FVector(V.X * 0.02f, V.Y * 0.02f, V.Z * 0.02f);
}

// what each triangle's contacts point at (name invented)
struct FKTriangleData
{
    // scale the touching actor's KFriction and KRestitution (names invented)
    FLOAT      Friction;
    FLOAT      Restitution;
    UMaterial* Material;
};

// level triangles for karma to collide with (PC name _KarmaTriListData): a ragdoll keeps its own, everything else
// shares one filled for each test
struct KarmaTriListData
{
    McdUserTriangle Triangles[1024];
    INT             TriangleCount;
    FVector         Vertices[3072];
    INT             VertexCount;
    FVector         Normals[1024];
    FKTriangleData  Data[1024];
    INT             NormalCount;
};

// inlined. empties the lists.
inline void KarmaTriListDataInit(KarmaTriListData* Data)
{
    Data->TriangleCount = 0;
    Data->VertexCount = 0;
    Data->NormalCount = 0;
}

// each element's sizes are in karma units and TM places it in the mesh (names invented)
struct FKSphereElem
{
    FMatrix TM;
    FLOAT   Radius;

    // 0x0008efbe
    friend FArchive& operator<<(FArchive& Ar, FKSphereElem& E)
    {
        return Ar << E.TM << E.Radius;
    }
};

struct FKBoxElem
{
    FMatrix TM;
    // the size along each axis
    FLOAT   X;
    FLOAT   Y;
    FLOAT   Z;

    // 0x0008f17d
    friend FArchive& operator<<(FArchive& Ar, FKBoxElem& E)
    {
        return Ar << E.TM << E.X << E.Y << E.Z;
    }
};

struct FKCylinderElem
{
    FMatrix TM;
    FLOAT   Radius;
    FLOAT   Height;

    // 0x0008f1b7
    friend FArchive& operator<<(FArchive& Ar, FKCylinderElem& E)
    {
        return Ar << E.TM << E.Radius << E.Height;
    }
};

// a capsule; Length is that of the cylinder between the end caps
struct FKSphylElem
{
    FMatrix TM;
    FLOAT   Radius;
    FLOAT   Length;

    // 0x0008f1b7, shared with the cylinder
    friend FArchive& operator<<(FArchive& Ar, FKSphylElem& E)
    {
        return Ar << E.TM << E.Radius << E.Length;
    }
};

struct FKConvexElem
{
    // 0x0008f3b2
    FKConvexElem() = default;

    // 0x0008f3c3
    friend FArchive& operator<<(FArchive& Ar, FKConvexElem& E)
    {
        return Ar << E.TM << E.VertexData;
    }

    FMatrix         TM;
    // the hull's points (names invented)
    TArray<FVector> VertexData;
    // never serialized
    TArray<FPlane>  Unknown48;
};

// the collision shapes of a mesh
struct FKAggregateGeom
{
    friend FArchive& operator<<(FArchive& Ar, FKAggregateGeom& G);

    TArray<FKSphereElem>   SphereElems;
    TArray<FKBoxElem>      BoxElems;
    TArray<FKCylinderElem> CylinderElems;
    TArray<FKConvexElem>   ConvexElems;
    TArray<FKSphylElem>    SphylElems;
};

// 0x00084474. name invented. the number of elements of every kind.
inline INT KAggregateGeomCount(const FKAggregateGeom& G)
{
    return G.SphereElems.Num() + G.BoxElems.Num() + G.CylinderElems.Num() + G.ConvexElems.Num() + G.SphylElems.Num();
}

// 0x0008af8a
void KDrawLevelConstraints(ULevel* Level);
// 0x000811fb with the debug flags set by the karma console commands, and with only the shape
void KDrawModelDebug(struct McdModel* Model);
void KDrawModelShape(struct McdModel* Model);
