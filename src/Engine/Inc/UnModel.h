#pragma once

#include "UnRenderResource.h"

class AActor;

// ---------------------------------------------------------------------------------------------- bsp

struct FBspNode
{
    friend FArchive& operator<<(FArchive& Ar, FBspNode& N);

    FPlane Plane;
    // a bit for each zone at or below this node
    QWORD  ZoneMask;
    // the first of the node's entries in the model's verts
    INT    iVertPool;
    INT    iSurf;
    // the nodes behind and in front of the plane
    INT    iChild[2];
    // the next coplanar node
    INT    iPlane;
    // a sphere around the node's polygon, its radius in W
    FPlane Unknown2C;
    INT    iCollisionBound;
    INT    iRenderBound;
    // the zones behind and in front
    BYTE   iZone[2];
    BYTE   NumVertices;
    // only the low 5 bits survive loading
    BYTE   NodeFlags;
    // the leaves behind and in front
    INT    iLeaf[2];
    // the render section and its first vertex, set by BuildRenderData
    INT    iSection;
    INT    iFirstVertex;
    INT    iLightMap;
    // static projectors on this node, released by the model when it empties; never serialized
    TArray<FStaticMeshProjectorRenderInfo*> Projectors;

    // 0x0007ee66. a node with polygons that is part of the csg (0x01 not csg, 0x20 new, plus ExtraFlags).
    UBOOL IsCsg(DWORD ExtraFlags = 0) const { return NumVertices > 0 && !(NodeFlags & (ExtraFlags | 0x21)); }
    // 0x0007ee7d. whether the child on that side is outside, given whether this node is.
    UBOOL ChildOutside(UBOOL IsFront, UBOOL Outside, DWORD ExtraFlags = 0) const
    {
        return IsFront ? (Outside || IsCsg(ExtraFlags)) : (Outside && !IsCsg(ExtraFlags));
    }
};

struct FBspSurf
{
    friend FArchive& operator<<(FArchive& Ar, FBspSurf& S);

    UMaterial*  Material;
    DWORD       PolyFlags;
    // the texture origin in the model's points, then the normal and texture axes in its vectors
    INT         pBase;
    INT         vNormal;
    INT         vTextureU;
    INT         vTextureV;
    INT         Unknown18;
    // the brush that made the surface
    AActor*     Actor;
    // only counted, never serialized
    TArray<INT> Unknown20;
    FPlane      Plane;
    FLOAT       Unknown38;
};

// a vertex of a bsp node
struct FVert
{
    // index into the model's points
    INT pVertex;
    INT iSide;

    // 0x000aaf5c
    friend FArchive& operator<<(FArchive& Ar, FVert& V)
    {
        return Ar << AR_INDEX(V.pVertex) << AR_INDEX(V.iSide);
    }
};

struct FZoneProperties
{
    UObject* ZoneActor;
    INT      Unknown4;
    // a bit for each zone this one connects to
    QWORD    Connectivity;
    QWORD    Unknown10;

    // 0x000aa79f
    friend FArchive& operator<<(FArchive& Ar, FZoneProperties& Z)
    {
        return Ar << Z.ZoneActor << Z.Connectivity << Z.Unknown10 << Z.Unknown4;
    }
};

struct FModelUnknownA4
{
    INT   Unknown0;
    INT   Unknown4;
    QWORD Unknown8;

    // 0x000aacd9. packages before version 156 have a third index, dropped here.
    friend FArchive& operator<<(FArchive& Ar, FModelUnknownA4& U)
    {
        Ar << AR_INDEX(U.Unknown0) << AR_INDEX(U.Unknown4);
        if (Ar.Ver() < 156)
        {
            INT Unused;
            Ar << AR_INDEX(Unused);
        }
        return Ar << U.Unknown8;
    }
};

// a polygon of a brush or of the polys a model was built from
struct FPoly
{
    // 0x00084610
    FPoly() = default;

    void Serialize(FArchive& Ar);

    friend FArchive& operator<<(FArchive& Ar, FPoly& P)
    {
        P.Serialize(Ar);
        return Ar;
    }

    // 0x0009cce7
    void Init();
    // 0x0009d023. 0 coplanar, 1 in front, 2 behind, 3 split into Front and Back when they are given.
    INT SplitWithPlaneFast(const FPlane& Plane, FPoly* Front, FPoly* Back) const;
    // 0x0009c879. flips the facing.
    void Reverse();
    // 0x0009c929
    FLOAT Area() const;
    // 0x0009d34d. keeps the part in front of the plane; returns the vertices left, 0 when all of it is behind.
    INT Split(const FVector& InNormal, const FVector& InBase, INT NoOverflow = 0);

    FVector         Base;
    FVector         Normal;
    FVector         TextureU;
    FVector         TextureV;
    TArray<FVector> Vertices;
    DWORD           Unknown38;
    UObject*        Unknown3C;
    UObject*        Unknown40;
    FName           Unknown44;
    INT             Unknown48;
    INT             Unknown4C;
    INT             Unknown50[4];
    FVector         Unknown60[3];
    INT             Unknown84;
    FLOAT           Unknown88;
};

// ---------------------------------------------------------------------------------------------- render data

// as the pc's, 0x28 bytes (engine 0x10377090)
struct FBspVertex
{
    FVector Position;
    // the node's plane. the xbox packs it into 32 bits.
    FVector Normal;
    // texture and light map coordinates
    FLOAT   U;
    FLOAT   V;
    FLOAT   U2;
    FLOAT   V2;

    // 0x000ab555, pc 0x103631d0. the normal is stored from version 109 on.
    friend FArchive& operator<<(FArchive& Ar, FBspVertex& V)
    {
        Ar << V.Position << V.U << V.V << V.U2 << V.V2;
        if (Ar.Ver() > 108)
            Ar << V.Normal;
        return Ar;
    }
};

class FBspVertexStream : public FVertexStream
{
public:
    // 0x00217721
    INT GetStride() override { return sizeof(FBspVertex); }
    // 0x000ab66d
    INT GetSize() override { return Vertices.Num() * sizeof(FBspVertex); }
    // 0x000ab63f
    INT GetComponents(FVertexComponent* Components) override;
    // 0x00153a7a
    void GetStreamData(void* Dest) override;
    // 0x00153aa4
    void GetRawStreamData(void** Dest, INT FirstVertex) override { *Dest = &Vertices[FirstVertex]; }

    // 0x000ab5e7
    FBspVertexStream() { CacheId = MakeCacheId(RRT_VertexStream); Revision = 0; }

    // 0x000ae52a
    friend FArchive& operator<<(FArchive& Ar, FBspVertexStream& S)
    {
        S.FRenderResource::Serialize(Ar);
        Ar << S.Vertices;
        return Ar << S.Revision;
    }

    TArray<FBspVertex> Vertices;
};

// the bsp surfaces drawn with one material
struct FBspSection
{
    // 0x000abc11
    FBspSection() : NumNodes(0), Material(nullptr), PolyFlags(0), iLightMapTexture(INDEX_NONE) {}

    friend FArchive& operator<<(FArchive& Ar, FBspSection& S);

    FBspVertexStream VertexStream;
    INT              NumNodes;
    UMaterial*       Material;
    DWORD            PolyFlags;
    INT              iLightMapTexture;
};

// a static light's shadow bits on one light map
struct FModelUnknown30
{
    friend FArchive& operator<<(FArchive& Ar, FModelUnknown30& U);

    UObject*     Actor;
    // one bit per texel, Rows rows of Stride bytes
    TArray<BYTE> Visibility;
    INT          UnknownC;
    INT          Rows;
    INT          MinX;
    INT          MinY;
    INT          MaxX;
    INT          MaxY;
    INT          Unknown24;
    INT          Unknown28;
    INT          Stride;
};

// a light map built on demand from the static and dynamic lights touching one surface. xbox vtable 0x003d61e8.
class FLightMap : public FTexture
{
public:
    // 0x000ade51
    FLightMap() : Level(nullptr) {}

    friend FArchive& operator<<(FArchive& Ar, FLightMap& L);

    // FBaseTexture interface
    INT GetWidth() override { return SizeX; }
    INT GetHeight() override { return SizeY; }
    INT GetFirstMip() override { return 0; }
    INT GetNumMips() override { return 1; }
    // TEXF_RGBA8
    BYTE GetFormat() override { return 5; }
    BYTE GetUClamp() override { return 1; }
    BYTE GetVClamp() override { return 1; }

    // FTexture interface
    void* GetRawTextureData(INT MipIndex) override { return nullptr; }
    // 0x00164d30
    UBOOL GetTextureData(INT MipIndex, void* Dest, INT DestStride, BYTE DestFormat, UBOOL ColoredMips, UBOOL UnloadMip) override;
    void UnloadRawTextureData(INT MipIndex) override {}
    UTexture* GetUTexture() override { return nullptr; }

    // set when its light map texture hands it out
    UObject*                Level;
    // index into the model's light map textures
    INT                     iTexture;
    INT                     iSurf;
    INT                     iZone;
    // where it sits in its texture
    INT                     OffsetX;
    INT                     OffsetY;
    INT                     SizeX;
    INT                     SizeY;
    FMatrix                 WorldToLightMap;
    // the world position of texel 0,0 and the step per texel
    FVector                 Origin;
    FVector                 XAxis;
    FVector                 YAxis;
    TArray<FModelUnknown30> StaticLights;
    // the dynamic lights touching it this frame
    TArray<AActor*>         DynamicLights; // 0x9c
};

// a light map page baked into two mips. xbox vtable 0x003d6240.
class FStaticLightMapTexture : public FTexture
{
public:
    // 0x000ae78d
    FStaticLightMapTexture() : Format(0), Width(0), Height(0) { CacheId = MakeCacheId(RRT_Texture); Revision = 0; }

    friend FArchive& operator<<(FArchive& Ar, FStaticLightMapTexture& T);

    // FBaseTexture interface
    INT GetWidth() override { return Width; }
    INT GetHeight() override { return Height; }
    // 0x00160697
    INT GetFirstMip() override;
    INT GetNumMips() override { return 2; }
    BYTE GetFormat() override { return Format; }
    BYTE GetUClamp() override { return 0; }
    BYTE GetVClamp() override { return 0; }

    // FTexture interface
    // 0x00160a4e
    void* GetRawTextureData(INT MipIndex) override;
    // 0x00160a02
    UBOOL GetTextureData(INT MipIndex, void* Dest, INT DestStride, BYTE DestFormat, UBOOL ColoredMips, UBOOL UnloadMip) override;
    // 0x00160684
    void UnloadRawTextureData(INT MipIndex) override { Mips[MipIndex].Unload(); }
    UTexture* GetUTexture() override { return nullptr; }

    TLazyArray<BYTE> Mips[2];
    BYTE             Format;
    INT              Width;
    INT              Height;
};

// a 512 square page of light maps. xbox vtable 0x003d6290.
class FLightMapTexture : public FCompositeTexture
{
public:
    // 0x000ae81b
    FLightMapTexture() : Level(nullptr) {}

    friend FArchive& operator<<(FArchive& Ar, FLightMapTexture& T);

    // FBaseTexture interface
    INT GetWidth() override { return 512; }
    INT GetHeight() override { return 512; }
    INT GetFirstMip() override { return 0; }
    INT GetNumMips() override { return 1; }
    // TEXF_RGBA8
    BYTE GetFormat() override { return 5; }
    BYTE GetUClamp() override { return 0; }
    BYTE GetVClamp() override { return 0; }

    // FCompositeTexture interface
    INT GetNumChildren() override { return LightMaps.Num(); }
    // 0x001609c9
    FTexture* GetChild(INT ChildIndex, INT* OutChildX, INT* OutChildY) override;

    UObject*               Level;
    // indices into the model's light maps
    TArray<INT>            LightMaps;
    FStaticLightMapTexture StaticTexture;
};

// ---------------------------------------------------------------------------------------------- old formats

// read and dropped by packages before version 105
struct FModelLegacyC0
{
    friend FArchive& operator<<(FArchive& Ar, FModelLegacyC0& L);

    INT     Unknown0;
    INT     Unknown4;
    FMatrix Unknown8;
    FMatrix Unknown48;
    FVector Unknown88;
    FVector Unknown94;
    FVector UnknownA0;
    BYTE    UnknownAC;
    BYTE    UnknownAD;
    INT     UnknownB0;
    INT     UnknownB4;
    INT     UnknownB8;
    INT     UnknownBC;
};
