#pragma once

#include "Core.h"
#include "UnMath.h"

// at 0x0045a770 on the xbox. every render resource takes the next number for its cache id.
extern QWORD GRenderResourceCount;

// data the renderer caches by id. the vtable order matches the xbox.
class FRenderResource
{
public:
    FRenderResource() : CacheId(0), Revision(1) {}
    virtual ~FRenderResource() {}
    virtual INT GetRevision() { return Revision; }
    virtual UBOOL IsUMA() { return 0; }
    virtual UBOOL bPersistentCache() { return 0; }

    // the low byte of a cache id is the resource type
    static QWORD MakeCacheId(BYTE Type)
    {
        return GRenderResourceCount++ * 0x100 + Type;
    }

    QWORD GetCacheId() { return CacheId; }
    void Serialize(FArchive& Ar);

    QWORD CacheId;
    INT   Revision;
};

// render resource types in the low byte of a cache id
enum ERenderResourceType
{
    RRT_Texture      = 0xe0,
    RRT_VertexStream = 0xe1,
    RRT_IndexBuffer  = 0xe2,
    RRT_Shader       = 0xe4,
};

enum EComponentType
{
    CT_Float4,
    CT_Float3,
    CT_Float2,
    CT_Float1,
    CT_Color,
    // 11, 11 and 10 bit signed fractions in a DWORD; xbox only
    CT_PackedNormal = 6,
};

enum EFixedVertexFunction
{
    FVF_Position,
    FVF_Normal,
    FVF_Diffuse,
    FVF_Specular,
    FVF_TexCoord0,
    FVF_TexCoord1,
    FVF_TexCoord2,
    FVF_TexCoord3,
    FVF_TexCoord4,
    FVF_TexCoord5,
    FVF_TexCoord6,
    FVF_TexCoord7,
    FVF_Tangent,
    FVF_Binormal,
};

struct FVertexComponent
{
    BYTE Type;     // EComponentType
    BYTE Function; // EFixedVertexFunction
};

// vertices the renderer reads
class FVertexStream : public FRenderResource
{
public:
    virtual INT GetStride() = 0;
    virtual INT GetSize() = 0;
    virtual UBOOL HintDynamic() { return 0; }
    virtual UBOOL UseNPatches() { return 0; }
    virtual INT GetComponents(FVertexComponent* Components) = 0;
    virtual void GetStreamData(void* Dest) = 0;
    virtual void GetRawStreamData(void** Dest, INT FirstVertex) { *Dest = NULL; }
};

// indices the renderer reads
class FIndexBuffer : public FRenderResource
{
public:
    virtual INT GetSize() = 0;
    virtual void GetContents(void* Data) = 0;
    virtual INT GetIndexSize() = 0;
};

class FCubemap;
class FTexture;
class FCompositeTexture;
class FRenderTarget;

// anything the renderer can use as a texture
class FBaseTexture : public FRenderResource
{
public:
    virtual FBaseTexture* GetBaseTextureInterface() { return this; }
    virtual FCubemap* GetCubemapInterface() { return NULL; }
    virtual FTexture* GetTextureInterface() { return NULL; }
    virtual FCompositeTexture* GetCompositeTextureInterface() { return NULL; }
    virtual FRenderTarget* GetRenderTargetInterface() { return NULL; }
    virtual INT GetWidth() = 0;
    virtual INT GetHeight() = 0;
    virtual INT GetFirstMip() = 0;
    virtual INT GetNumMips() = 0;
    virtual BYTE GetFormat() = 0;
    virtual BYTE GetUClamp() = 0;
    virtual BYTE GetVClamp() = 0;
};

class UTexture;

// a texture with six faces
class FCubemap : public FBaseTexture
{
public:
    FCubemap* GetCubemapInterface() override { return this; }
    virtual UBOOL UnknownCubemap40() { return 0; }
    // the frame of a face at the moment the cubemap was last updated
    virtual FBaseTexture* GetFace(INT Face) = 0;
};

// a texture whose texels the renderer reads. the xbox order of these slots differs from the pc.
class FTexture : public FBaseTexture
{
public:
    FTexture* GetTextureInterface() override { return this; }
    virtual void* GetRawTextureData(INT MipIndex) = 0;
    virtual UBOOL GetTextureData(INT MipIndex, void* Dest, INT DestStride, BYTE DestFormat, UBOOL ColoredMips, UBOOL UnloadMip) = 0;
    virtual void UnloadRawTextureData(INT MipIndex) = 0;
    virtual UTexture* GetUTexture() = 0;
};

// a texture the renderer pieces together from child textures
class FCompositeTexture : public FBaseTexture
{
public:
    FCompositeTexture* GetCompositeTextureInterface() override { return this; }
    virtual INT GetNumChildren() = 0;
    virtual FTexture* GetChild(INT ChildIndex, INT* OutChildX, INT* OutChildY) = 0;
};

// a texture the renderer draws into
class FRenderTarget : public FBaseTexture
{
public:
    FRenderTarget* GetRenderTargetInterface() override { return this; }
};

// a unit vector packed as 11, 11 and 10 bit signed fractions. packages store it as a full FVector.
struct FPackedNormal
{
    DWORD Packed;

    FPackedNormal() = default;
    // 0x00061ce7
    FPackedNormal(FLOAT X, FLOAT Y, FLOAT Z)
    {
        const FVector N = FVector(X, Y, Z).SafeNormal();
        Packed = (static_cast<DWORD>(appRound(N.X * 1023.f)) & 0x7ff)
            | ((static_cast<DWORD>(appRound(N.Y * 1023.f)) << 11) & 0x3ff800)
            | (static_cast<DWORD>(appRound(N.Z * 511.f)) << 22);
    }

    FVector Unpack() const
    {
        return FVector(
            static_cast<FLOAT>(static_cast<INT>(Packed << 21) >> 21) * (1.f / 1023.f),
            static_cast<FLOAT>(static_cast<INT>(Packed << 10) >> 21) * (1.f / 1023.f),
            static_cast<FLOAT>(static_cast<INT>(Packed) >> 22) * (1.f / 511.f));
    }

    // 0x0006688c
    friend FArchive& operator<<(FArchive& Ar, FPackedNormal& N)
    {
        FVector V;
        if (Ar.IsLoading())
        {
            Ar << V;
            N = FPackedNormal(V.X, V.Y, V.Z);
        }
        else if (Ar.IsSaving())
        {
            V = N.Unpack();
            Ar << V;
        }
        else
        {
            Ar << N.Packed;
        }
        return Ar;
    }
};

// a vertex with a normal and one uv
struct FUntransformedVertex
{
    FVector Position;
    FVector Normal;
    FLOAT   U;
    FLOAT   V;

    // 0x000383bb
    friend FArchive& operator<<(FArchive& Ar, FUntransformedVertex& Vert)
    {
        return Ar << Vert.Position << Vert.Normal << Vert.U << Vert.V;
    }
};

// 16-bit vertex indices
class FRawIndexBuffer : public FIndexBuffer
{
public:
    FRawIndexBuffer() { CacheId = MakeCacheId(RRT_IndexBuffer); Revision = 0; }

    // FIndexBuffer interface
    // 0x0015645e
    INT GetSize() override { return Indices.Num() * sizeof(_WORD); }
    // 0x0015646a
    void GetContents(void* Data) override { memcpy(Data, Indices.GetData(), Indices.Num() * sizeof(_WORD)); }
    INT GetIndexSize() override { return sizeof(_WORD); }

    // neither does anything on the xbox
    virtual INT Stripify() { return 0; }
    virtual void CacheOptimize() {}

    // 0x00039b44
    friend FArchive& operator<<(FArchive& Ar, FRawIndexBuffer& B)
    {
        B.FRenderResource::Serialize(Ar);
        Ar << B.Indices;
        Ar << B.Revision;
        return Ar;
    }

    TArray<_WORD> Indices;
};

// vertex colours stored as a plain array, in old terrain sectors and static mesh instances (name invented)
class FRawColorStream : public FRenderResource
{
public:
    // 0x0006674e
    FRawColorStream() { CacheId = MakeCacheId(RRT_VertexStream); Revision = 0; }

    // 0x0006b384
    friend FArchive& operator<<(FArchive& Ar, FRawColorStream& S)
    {
        S.FRenderResource::Serialize(Ar);
        return Ar << S.Colors << S.Revision;
    }

    TArray<FColor> Colors;
};

// 0x0009869b for static mesh vertices, 0x0009833a for colours, 0x00097f43 for uvs and 0x00044d09 for skin vertices.
// the xbox keeps these arrays in memory the gpu reads and locks it around the load; the port uses plain arrays.
template<typename T>
void SerializeStreamData(FArchive& Ar, TArray<T>& Data)
{
    if (Ar.IsLoading())
    {
        if (Ar.ArSkipObjectRefs)
        {
            Ar << Data;
            return;
        }
        INT Count;
        Ar << AR_INDEX(Count);
        // an empty stream leaves the array as it was
        if (Count > 0)
        {
            Data.Empty(Count);
            Data.AddZeroed(Count);
            for (INT i = 0; i < Count; i++)
                Ar << Data[i];
        }
    }
    else if (Ar.IsSaving())
    {
        Ar << Data;
    }
    if (Ar.IsCountingMem())
        Data.CountBytes(Ar);
}

// what the renderer keeps for an actor and for a light (names from CT's FActorRenderDataPtr and FLightRenderDataPtr).
// layouts unknown; 0x144 and 0x4c bytes on the xbox.
template <class T> struct TMemLink;
class UMaterial;
struct FActorRenderData;
class FLevelSceneNode;
class FRenderInterface;
class FDynamicLight;
typedef FDynamicLight FLightRenderData;

class AProjector;
class UViewport;

// a projector's render data, shared by everything it projects onto. only the fields serializers and the projector
// touch are known; 0x18c bytes or more on the xbox.
struct FProjectorRenderInfo
{
    // cleared when the projector detaches
    AProjector* Projector;
    // freed when the last receiver lets go of it
    INT         ReferenceCount;
    // cleared by a detach that asks for it
    DOUBLE      Unknown8;
    // the level time the projection ends
    DOUBLE      Expires;
    UObject*    Material;   // 0x18
    // the gradient texture
    UObject*    Unknown1C;
    BYTE        MaterialBlending;     // 0x20
    BYTE        FrameBufferBlending;  // 0x21
    FMatrix     Matrix;     // 0x24, world to projected texture
    FMatrix     InverseMatrix;  // 0x64
    FVector     BoxCenter;  // 0xa4
    FVector     BoxExtent;  // 0xb0
    FPlane      FrustumPlanes[6]; // 0xbc
    FMatrix     GradientMatrix;  // 0x11c
    DWORD       Flags;      // 0x15c, the UProjectorMaterial bits: 1 projected, 2 on unlit, 4 gradient, 8 on alpha, 16 on backfaces
    class FFrustumLineStream* FrustumStream = nullptr;  // 0x160
    UBOOL       bUseHWOcclusionTests = 0;  // 0x164
    // per viewport slot, as in FActorRenderData
    BYTE        VisibleMask = 0;  // 0x168
    UViewport*  Viewports[4] = {};  // 0x16c
    struct FOcclusionQuery* Queries[4] = {}; // 0x17c

    // 0x00077981
    FProjectorRenderInfo(AProjector* InProjector, DOUBLE InExpires);
    // 0x000765a1. copies the projector's state.
    void Init(AProjector* InProjector, DOUBLE InExpires);
    // 0x00042643
    ~FProjectorRenderInfo();
    // 0x00076404. false once the projector has detached.
    UBOOL DrawFrustum(FRenderInterface* RI);
    // 0x0007a62c. the shared material set up for this projector.
    class UProjectorMaterial* GetMaterial(UMaterial* BaseMaterial);
};

// 0x00061e8c
inline FArchive& operator<<(FArchive& Ar, FProjectorRenderInfo* Info)
{
    return Ar << Info->Material << Info->Unknown1C;
}

// a clipped vertex of a static projector
struct FStaticProjectorVertex
{
    FVector Position;
    FLOAT   Attenuation;
};

struct FProjectorBaseUV
{
    FLOAT U;
    FLOAT V;
};

// a projector attached to a static mesh or terrain sector (name from CT's FStaticMeshProjectorRenderInfoPtr)
struct FStaticMeshProjectorRenderInfo
{
    FProjectorRenderInfo*         RenderInfo;   // 0x00
    UObject*                      BaseMaterial; // 0x04
    TArray<FStaticProjectorVertex> Vertices;    // 0x08
    TArray<FProjectorBaseUV>      BaseUVs;      // 0x10
    TArray<_WORD>                 Indices;      // 0x18
    UBOOL                         bTwoSided;    // 0x20
};

// 0x00061ea5
inline FArchive& operator<<(FArchive& Ar, FStaticMeshProjectorRenderInfo* Info)
{
    return Ar << Info->RenderInfo << Info->BaseMaterial;
}

// 0x0003efdc, vtable 0x003cb8e8, 0x18 bytes. name invented. the compiled form of a hardware shader's text.
class FHardwareShaderResource : public FRenderResource
{
public:
    FHardwareShaderResource(class UHardwareShader* InOwner, INT InUnknown14) : Owner(InOwner), Unknown14(InUnknown14)
    {
        CacheId = MakeCacheId(RRT_Shader);
        Revision = 1;
    }

    class UHardwareShader* Owner;
    INT Unknown14;
};
