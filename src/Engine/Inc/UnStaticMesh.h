#pragma once

#include "UnRenderResource.h"

class UMaterial;

// a run of the index buffer drawn with one material
struct FStaticMeshSection
{
    // 0x00095034
    FStaticMeshSection()
        : Unknown0(0), IsStrip(0), FirstIndex(0), MinVertexIndex(0xffff), MaxVertexIndex(0xffff)
        , NumTriangles(0), NumPrimitives(0), Unknown14(nullptr)
    {}

    friend FArchive& operator<<(FArchive& Ar, FStaticMeshSection& S);

    INT   Unknown0;
    INT   IsStrip;
    _WORD FirstIndex;
    _WORD MinVertexIndex;
    _WORD MaxVertexIndex;
    _WORD NumTriangles;
    _WORD NumPrimitives;
    // an object with a vtable that serializes itself; null after loading
    void* Unknown14;
};

struct FStaticMeshVertex
{
    FVector       Position;
    FPackedNormal Normal;

    // 0x000959eb
    friend FArchive& operator<<(FArchive& Ar, FStaticMeshVertex& V)
    {
        return Ar << V.Position << V.Normal;
    }
};

struct FStaticMeshUV
{
    FLOAT U;
    FLOAT V;

    // 0x000952ee
    friend FArchive& operator<<(FArchive& Ar, FStaticMeshUV& UV)
    {
        return Ar << UV.U << UV.V;
    }
};

struct FStaticMeshTangentBinormal
{
    FPackedNormal Tangent;
    FPackedNormal Binormal;

    // 0x00095a0b
    friend FArchive& operator<<(FArchive& Ar, FStaticMeshTangentBinormal& T)
    {
        return Ar << T.Tangent << T.Binormal;
    }
};

class FStaticMeshVertexStream : public FVertexStream
{
public:
    // 0x00097d52
    FStaticMeshVertexStream() { CacheId = MakeCacheId(RRT_VertexStream); Revision = 0; }

    INT GetStride() override { return sizeof(FStaticMeshVertex); }
    // 0x00097dc3
    INT GetSize() override { return Vertices.Num() * sizeof(FStaticMeshVertex); }
    // 0x00097daa
    INT GetComponents(FVertexComponent* Components) override
    {
        Components[0] = { CT_Float3, FVF_Position };
        Components[1] = { CT_PackedNormal, FVF_Normal };
        return 2;
    }
    // 0x00156894
    void GetStreamData(void* Dest) override { memcpy(Dest, Vertices.GetData(), GetSize()); }
    // 0x00097dd0
    void GetRawStreamData(void** Dest, INT FirstVertex) override { *Dest = &Vertices[FirstVertex]; }

    friend FArchive& operator<<(FArchive& Ar, FStaticMeshVertexStream& S);

    TArray<FStaticMeshVertex> Vertices;
};

class FStaticMeshColorStream : public FVertexStream
{
public:
    // 0x00097de3
    FStaticMeshColorStream() { CacheId = MakeCacheId(RRT_VertexStream); Revision = 0; }

    INT GetStride() override { return sizeof(FColor); }
    // 0x00097ebd
    INT GetSize() override { return Colors.Num() * sizeof(FColor); }
    // 0x00097e3b
    INT GetComponents(FVertexComponent* Components) override
    {
        Components[0] = { CT_Color, FVF_Specular };
        return 1;
    }
    // 0x00097edb
    void GetStreamData(void* Dest) override { memcpy(Dest, Colors.GetData(), GetSize()); }
    // 0x00097f05
    void GetRawStreamData(void** Dest, INT FirstVertex) override { *Dest = &Colors[FirstVertex]; }

    friend FArchive& operator<<(FArchive& Ar, FStaticMeshColorStream& S);

    TArray<FColor> Colors;
};

// a static mesh instance's baked lighting: the same stream, read as the diffuse colour (vtable 0x003d46a0)
class FStaticMeshInstanceColorStream : public FStaticMeshColorStream
{
public:
    // 0x00097e65
    FStaticMeshInstanceColorStream() {}

    // 0x00097eca
    INT GetComponents(FVertexComponent* Components) override
    {
        Components[0] = { CT_Color, FVF_Diffuse };
        return 1;
    }
};

class FStaticMeshUVStream : public FVertexStream
{
public:
    // 0x000984d3
    FStaticMeshUVStream() : CoordinateIndex(0) { CacheId = MakeCacheId(RRT_VertexStream); Revision = 0; }

    INT GetStride() override { return sizeof(FStaticMeshUV); }
    // 0x00097d32
    INT GetSize() override { return UVs.Num() * sizeof(FStaticMeshUV); }
    // 0x000984e9
    INT GetComponents(FVertexComponent* Components) override
    {
        Components[0] = { CT_Float2, static_cast<BYTE>(FVF_TexCoord0 + CoordinateIndex) };
        return 1;
    }
    // 0x00096db3
    void GetStreamData(void* Dest) override { memcpy(Dest, UVs.GetData(), GetSize()); }
    // 0x00097d3f
    void GetRawStreamData(void** Dest, INT FirstVertex) override { *Dest = &UVs[FirstVertex]; }

    friend FArchive& operator<<(FArchive& Ar, FStaticMeshUVStream& S);

    TArray<FStaticMeshUV> UVs;
    INT                   CoordinateIndex;
};

// only in packages saved with a licensee version
class FStaticMeshTangentStream : public FVertexStream
{
public:
    // 0x00096d42
    FStaticMeshTangentStream() { CacheId = MakeCacheId(RRT_VertexStream); Revision = 0; }

    INT GetStride() override { return sizeof(FStaticMeshTangentBinormal); }
    // 0x00097d32
    INT GetSize() override { return Tangents.Num() * sizeof(FStaticMeshTangentBinormal); }
    // 0x00096d9a
    INT GetComponents(FVertexComponent* Components) override
    {
        Components[0] = { CT_PackedNormal, FVF_Tangent };
        Components[1] = { CT_PackedNormal, FVF_Binormal };
        return 2;
    }
    // 0x00096db3
    void GetStreamData(void* Dest) override { memcpy(Dest, Tangents.GetData(), GetSize()); }
    // 0x00097d3f
    void GetRawStreamData(void** Dest, INT FirstVertex) override { *Dest = &Tangents[FirstVertex]; }

    friend FArchive& operator<<(FArchive& Ar, FStaticMeshTangentStream& S);

    TArray<FStaticMeshTangentBinormal> Tangents;
};

// the mesh as imported, kept in the package and only loaded on demand
struct FStaticMeshTriangle
{
    // 0x0009537a
    FStaticMeshTriangle()
    {
        for (INT i = 0; i < 3; i++)
            Unknown24[i] = FVector(0.f, 0.f, 0.f);
    }

    friend FArchive& operator<<(FArchive& Ar, FStaticMeshTriangle& T);

    FVector       Vertices[3];
    FVector       Unknown24[3];
    FStaticMeshUV UVs[3][8];
    FColor        Colors[3];
    INT           MaterialIndex;
    DWORD         SmoothingMask;
    INT           NumUVs;
    // packages before version 112 store the material and poly flags here instead of MaterialIndex
    UObject*      LegacyMaterial;
    DWORD         LegacyPolyFlags;
};

struct FStaticMeshCollisionTriangle
{
    FStaticMeshCollisionTriangle() : VertexIndices{0, 0, 0}, Unknown6(0), MaterialIndex(0), UnknownC(0) {}

    // 0x000953ec
    friend FArchive& operator<<(FArchive& Ar, FStaticMeshCollisionTriangle& T)
    {
        return Ar << T.VertexIndices[0] << T.VertexIndices[1] << T.VertexIndices[2] << AR_INDEX(T.MaterialIndex);
    }

    _WORD VertexIndices[3];
    _WORD Unknown6;
    INT   MaterialIndex;
    INT   UnknownC;
};

// a node of the collision tree. the bounds are 16-bit.
struct FStaticMeshCollisionNode
{
    FStaticMeshCollisionNode() : TriangleIndex(0), CoplanarIndex(0), ChildIndices{0, 0}, BoundsMin{0, 0, 0}, BoundsMax{0, 0, 0} {}

    // 0x00095422
    friend FArchive& operator<<(FArchive& Ar, FStaticMeshCollisionNode& N)
    {
        Ar << N.TriangleIndex << N.CoplanarIndex << N.ChildIndices[0] << N.ChildIndices[1];
        // 0x0009506d for each corner
        Ar << N.BoundsMin[0] << N.BoundsMin[1] << N.BoundsMin[2];
        return Ar << N.BoundsMax[0] << N.BoundsMax[1] << N.BoundsMax[2];
    }

    _WORD TriangleIndex;
    _WORD CoplanarIndex;
    _WORD ChildIndices[2];
    _WORD BoundsMin[3];
    _WORD BoundsMax[3];
};

// an element of the Materials array, described to script by the static constructor
struct FStaticMeshMaterial
{
    UMaterial* Material;
    UBOOL      EnableCollision;
    // PostEditChange compares it with EnableCollision and keeps it in step
    UBOOL      Unknown8;
};

// materials of static meshes before version 92, and of static mesh instances
struct FStaticMeshLegacyMaterial
{
    UObject* Material;
    INT      Unknown4;

    // 0x0009741b
    friend FArchive& operator<<(FArchive& Ar, FStaticMeshLegacyMaterial& M)
    {
        Ar << M.Material;
        if (Ar.Ver() < 147)
        {
            TArray<BYTE> Skipped;
            Ar << Skipped;
        }
        return Ar << M.Unknown4;
    }
};
