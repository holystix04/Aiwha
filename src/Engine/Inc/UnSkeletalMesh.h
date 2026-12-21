#pragma once

#include "UnRenderResource.h"

class FLevelSceneNode;
class UMeshAnimation;
class USkeletalMesh;

// ---------------------------------------------------------------------------------------------- lod meshes

// a triangle of wedges with its material
struct FMeshFace
{
    _WORD Wedges[3];
    _WORD MaterialIndex;

    // 0x0003fab0
    friend FArchive& operator<<(FArchive& Ar, FMeshFace& F)
    {
        return Ar << F.Wedges[0] << F.Wedges[1] << F.Wedges[2] << F.MaterialIndex;
    }
};

// a vertex index with a uv, so one vertex can carry several uvs
struct FMeshWedge
{
    _WORD VertexIndex;
    FLOAT U;
    FLOAT V;

    // 0x0003fa93. the uv uses the code FGenerationInfo's serializer folded into.
    friend FArchive& operator<<(FArchive& Ar, FMeshWedge& W)
    {
        return Ar << W.VertexIndex << W.U << W.V;
    }
};

struct FMeshMaterial
{
    DWORD PolyFlags;
    INT   TextureIndex;

    // 0x000c3165, the same code as FGenerationInfo's
    friend FArchive& operator<<(FArchive& Ar, FMeshMaterial& M)
    {
        return Ar << M.PolyFlags << M.TextureIndex;
    }
};

// stored by lod meshes from version 3 on
struct FLodMeshUnknownE8
{
    UObject* Unknown0;
    FVector  Unknown4;
    FVector  Unknown10;
    FVector  Unknown1C;
    FColor   Unknown28;
    INT      Unknown2C;
    INT      Unknown30;
    INT      Unknown34;

    // 0x0003faea
    friend FArchive& operator<<(FArchive& Ar, FLodMeshUnknownE8& U)
    {
        Ar << U.Unknown0 << U.Unknown1C << U.Unknown10 << U.Unknown4 << U.Unknown28;
        return Ar << U.Unknown2C << U.Unknown30 << U.Unknown34;
    }
};

// ---------------------------------------------------------------------------------------------- skeletal meshes

// two karma models whose collision is turned off, the higher address first (name invented)
struct FKModelPair
{
    struct McdModel* A;
    struct McdModel* B;

    bool operator==(const FKModelPair& Other) const { return A == Other.A && B == Other.B; }
};

// a bone of a ragdoll held up by a contact with the world, from KAddBoneLifter (names invented)
struct FKBoneLifter
{
    // the lift speed and contact softness over time
    FInterpCurve LiftVel;
    FInterpCurve Softness;
    INT          Bone;
    FLOAT        LateralFriction;
    FLOAT        CurrentTime;
    struct MdtContactGroup* LiftContact;

    FKBoneLifter() = default;
    // 0x0008f41e
    FKBoneLifter(INT InBone, const FInterpCurve& InLiftVel, FLOAT InLateralFriction, const FInterpCurve& InSoftness)
        : LiftVel(InLiftVel), Softness(InSoftness), Bone(InBone), LateralFriction(InLateralFriction), CurrentTime(0.f),
          LiftContact(nullptr)
    {
    }
};

// a director's bone: an index, or a name index with the top bit set until SetBonePlace looks it up (name invented)
struct FDirectorBone
{
    DWORD Value;

    // 0x00046bc0
    static FDirectorBone ByName(FName Name)
    {
        FDirectorBone Bone;
        Bone.Value = static_cast<DWORD>(Name.GetIndex()) | 0x80000000;
        return Bone;
    }
    static FDirectorBone ByIndex(INT Index)
    {
        FDirectorBone Bone;
        Bone.Value = static_cast<DWORD>(Index) & 0x7fffffff;
        return Bone;
    }
    UBOOL IsName() const { return (Value & 0x80000000) != 0; }
    // the low 31 bits, sign extended
    INT Index() const { return static_cast<INT>(Value << 1) >> 1; }
    // 0x00044479
    FName Name() const { return FName(static_cast<EName>(Index())); }
};

// a transform for a bone and which parts of it to use (name invented)
struct FBonePlace
{
    FMatrix Matrix;
    BYTE    bLocation;
    BYTE    bRotation;
    BYTE    bScale;

    FBonePlace() = default;
    // 0x000426b4. only the translation row is set; the xbox leaves the rest uninitialized.
    explicit FBonePlace(const FVector& Location) : bLocation(1), bRotation(0), bScale(0)
    {
        Matrix = FMatrix(FPlane(0.f, 0.f, 0.f, 0.f), FPlane(0.f, 0.f, 0.f, 0.f), FPlane(0.f, 0.f, 0.f, 0.f), FPlane(Location.X, Location.Y, Location.Z, 0.f));
    }
    // 0x000df046
    explicit FBonePlace(const FRotator& Rotation)
        : Matrix(FRotationTranslationMatrix(Rotation, FVector(0.f, 0.f, 0.f))), bLocation(0), bRotation(1), bScale(0)
    {
    }
    // 0x000df080. Scale is ignored: the rows come from a zero vector at 0x0047f014, so the bone always shrinks to nothing.
    explicit FBonePlace(FLOAT Scale) : bLocation(0), bRotation(0), bScale(1)
    {
        Matrix = FMatrix(FPlane(0.f, 0.f, 0.f, 0.f), FPlane(0.f, 0.f, 0.f, 0.f), FPlane(0.f, 0.f, 0.f, 0.f), FPlane(0.f, 0.f, 0.f, 0.f));
    }
};

// places one bone of a skeletal mesh over its animation (field names invented)
struct FBoneDirector
{
    FDirectorBone Bone;
    // with flag 2, the first bone of the chain the turn is spread over; the bone itself when unset
    FDirectorBone ChainStart;
    FBonePlace    Place;
    // 1: Place is in mesh space, else in world space. 2: Place turns the bone from its pose.
    DWORD         Flags;
    // the most the bone turns from its pose, negative for no limit
    FLOAT         MaxAngle;
    // how fast the bone may turn, per second; negative to turn at once
    FLOAT         TurnRate;

    FBoneDirector() = default;
    // 0x00041c83
    FBoneDirector(FDirectorBone InBone, const FBonePlace& InPlace, DWORD InFlags, FDirectorBone InChainStart, FLOAT InMaxAngle, FLOAT InTurnRate)
        : Bone(InBone), ChainStart(InChainStart), Place(InPlace), Flags(InFlags), MaxAngle(InMaxAngle), TurnRate(InTurnRate)
    {
    }
};

// a director as the mesh instance keeps it (field names invented)
struct FBoneDirectorTrack : FBoneDirector
{
    // the rotation given to the bone last time
    FQuat LastQuat;
    // how far the bone may still turn, from TurnRate
    FLOAT AllowedTurn;
    BYTE  bHaveLastQuat;

    FBoneDirectorTrack() = default;
    // 0x00041cc0
    explicit FBoneDirectorTrack(const FBoneDirector& Director)
        : FBoneDirector(Director), LastQuat(FQuat::Identity), AllowedTurn(0.f), bHaveLastQuat(0)
    {
    }
};

inline DWORD GetTypeHash(const FKModelPair& Pair)
{
    return static_cast<DWORD>(reinterpret_cast<UPTRINT>(Pair.B)) * 23 + static_cast<DWORD>(reinterpret_cast<UPTRINT>(Pair.A));
}

struct FMeshBone
{
    FName   Name;
    DWORD   Flags;
    FQuat   Orientation;
    FVector Position;
    FLOAT   Length;
    FLOAT   XSize;
    FLOAT   YSize;
    FLOAT   ZSize;
    INT     ParentIndex;
    // after USkeletalMesh::PostLoad: every bone below this one, which follow it in the array
    INT     NumChildren;
    // set by USkeletalMesh::PostLoad: how many parents the bone has
    INT     Depth;

    // 0x0004273e, the joint part 0x000426eb
    friend FArchive& operator<<(FArchive& Ar, FMeshBone& B)
    {
        Ar << B.Name << B.Flags;
        Ar << B.Orientation << B.Position << B.Length;
        // the xbox reads XSize twice and never YSize
        Ar << B.XSize << B.XSize << B.ZSize;
        return Ar << B.NumChildren << B.ParentIndex;
    }
};

// a triangle of a skeletal mesh's raw data
struct FSkelMeshFace
{
    _WORD Wedges[3];
    BYTE  MaterialIndex;
    BYTE  Unknown7;
    DWORD SmoothingGroups;

    // 0x00041da2
    friend FArchive& operator<<(FArchive& Ar, FSkelMeshFace& F)
    {
        Ar << F.Wedges[0] << F.Wedges[1] << F.Wedges[2] << F.MaterialIndex << F.Unknown7;
        return Ar << F.SmoothingGroups;
    }
};

// how much a bone moves a point
struct FVertInfluence
{
    FLOAT Weight;
    _WORD PointIndex;
    _WORD BoneIndex;

    // 0x00041df6
    friend FArchive& operator<<(FArchive& Ar, FVertInfluence& I)
    {
        return Ar << I.Weight << I.PointIndex << I.BoneIndex;
    }
};

// a point of a lod model and a value stored with it
struct FSkinPoint
{
    FVector Point;
    DWORD   Unknown0C;

    // 0x00042694
    friend FArchive& operator<<(FArchive& Ar, FSkinPoint& P)
    {
        return Ar << P.Point << P.Unknown0C;
    }
};

// a run of a lod model's triangles drawn with one material
struct FSkelMeshSection
{
    FSkelMeshSection() { memset(this, 0, sizeof(*this)); }

    friend FArchive& operator<<(FArchive& Ar, FSkelMeshSection& S);

    _WORD MaterialIndex;
    _WORD Unknown2;
    _WORD Unknown4;
    _WORD Unknown6;
    _WORD Unknown8;
    _WORD UnknownA;
    _WORD UnknownC;
    _WORD UnknownE;
    _WORD Unknown10;
    _WORD Unknown12;
    INT   Unknown14;
    INT   Unknown18;
};

class FSkinVertexStream : public FVertexStream
{
public:
    // 0x00047cb2
    FSkinVertexStream() { CacheId = MakeCacheId(RRT_VertexStream); Revision = 0; }

    INT GetStride() override { return sizeof(FUntransformedVertex); }
    // 0x000ab66d
    INT GetSize() override { return Vertices.Num() * sizeof(FUntransformedVertex); }
    // 0x00047d0d
    INT GetComponents(FVertexComponent* Components) override
    {
        Components[0] = { CT_Float3, FVF_Position };
        Components[1] = { CT_Float3, FVF_Normal };
        Components[2] = { CT_Float2, FVF_TexCoord0 };
        return 3;
    }
    // 0x00153a7a
    void GetStreamData(void* Dest) override { memcpy(Dest, Vertices.GetData(), GetSize()); }
    // 0x00153aa4
    void GetRawStreamData(void** Dest, INT FirstVertex) override { *Dest = &Vertices[FirstVertex]; }

    friend FArchive& operator<<(FArchive& Ar, FSkinVertexStream& S);

    TArray<FUntransformedVertex> Vertices;
};

// a vertex and normal kept for the normals debug draw
struct FSkelDebugVertex
{
    FVector Position;
    INT     Kind;   // how many bones move the vertex
    FVector Normal;
    INT     Kind2;
};

// 0x000454e8, vtable 0x003cc550. a mesh's vertices, or its instance skinning them on demand.
class FSkinnedVertexStream : public FVertexStream
{
public:
    FSkinnedVertexStream() { CacheId = MakeCacheId(RRT_VertexStream); Revision = 1; }

    INT GetStride() override { return sizeof(FUntransformedVertex); }
    // 0x00042f86
    INT GetSize() override;
    // 0x00045549
    INT GetComponents(FVertexComponent* Components) override
    {
        Components[0] = { CT_Float3, FVF_Position };
        Components[1] = { CT_Float3, FVF_Normal };
        Components[2] = { CT_Float2, FVF_TexCoord0 };
        return 3;
    }
    // 0x00042f21
    void GetStreamData(void* Dest) override;
    // 0x00042f64
    void GetRawStreamData(void** Dest, INT FirstVertex) override
    {
        *Dest = bFromInstance ? nullptr : &Vertices[FirstVertex];
    }

    class USkeletalMeshInstance* Owner = nullptr;
    UBOOL                        bFromInstance = 0;
    TArray<FUntransformedVertex> Vertices;
};

// one level of detail, ready to draw
struct FStaticLODModel
{
    // 0x000510e4
    FStaticLODModel() : Unknown0(0), Unknown14(0), UnknownC8(0), UnknownCC(0), UnknownD0(0), UnknownD4(0), UnknownD8(0), UnknownDC(0) {}

    friend FArchive& operator<<(FArchive& Ar, FStaticLODModel& M);
    // 0x0016626d. point normals from the faces, packed into each skin point.
    void CalcPointNormals();
    // 0x0016676c. reorders the faces so that neighbours draw together.
    void OptimizeFaceOrder();
    // 0x00166eb1. packs the influences and wedges for the skinning code and builds the sections.
    void BuildSkinData(USkeletalMesh* Mesh);
    // 0x001661e0
    void ClearRenderData();
    // 0x00166a38. drops unused points and wedges and trims the influences to the bone budget.
    void TrimUnused();

    // set when saved. the xbox also sets it once it has repacked SkinData
    INT                        Unknown0;
    // the influences and texture coordinates of each wedge, see SkinPoses
    TArray<DWORD>              SkinData;
    TArray<FSkinPoint>         SkinPoints;
    INT                        Unknown14;
    TArray<FSkelMeshSection>   Sections;
    TArray<FSkelMeshSection>   Sections2;
    FRawIndexBuffer            IndexBuffer;
    FRawIndexBuffer            IndexBuffer2;
    FSkinVertexStream          VertexStream;
    TArray<_WORD>              Unknown70;
    TLazyArray<FVertInfluence> Influences;
    TLazyArray<FMeshWedge>     Wedges;
    TLazyArray<FMeshFace>      Faces;
    TLazyArray<FVector>        Points;
    FLOAT                      UnknownC8;  // the screen size this lod starts at
    FLOAT                      UnknownCC;  // added to the screen size before leaving this lod
    INT                        UnknownD0;
    INT                        UnknownD4;
    INT                        UnknownD8;
    INT                        UnknownDC;
};

// which bone of an animation drives each bone of the mesh
struct FMeshAnimLinkup
{
    FMeshAnimLinkup() : Unknown0(0), Anim(nullptr) {}

    void Setup(USkeletalMesh* Mesh);

    friend FArchive& operator<<(FArchive& Ar, FMeshAnimLinkup& L);

    INT             Unknown0;
    UMeshAnimation* Anim;
    TArray<INT>     BoneMap;
};

// a named bone with an offset, for attaching things to the mesh
struct FAttachAlias
{
    FName   Alias;
    FName   BoneName;
    FMatrix Offset;

    // 0x000427e0
    friend FArchive& operator<<(FArchive& Ar, FAttachAlias& A)
    {
        return Ar << A.Alias << A.BoneName << A.Offset;
    }
};

// a vertex stream used by rigid parts, vtable 0x3ca308
class FRigidVertexStream : public FVertexStream
{
public:
    // 0x00038c01
    FRigidVertexStream() : Unknown18(0), Unknown1C(0), Unknown20(0) { CacheId = MakeCacheId(RRT_VertexStream); Revision = 0; }

    // 0x0003932e
    friend FArchive& operator<<(FArchive& Ar, FRigidVertexStream& S)
    {
        S.FRenderResource::Serialize(Ar);
        Ar << S.Vertices;
        return Ar << S.Revision;
    }

    INT GetStride() override { return sizeof(FUntransformedVertex); }
    // 0x00038c5f
    INT GetSize() override { return GetVertexCount() * sizeof(FUntransformedVertex); }
    // 0x00045549
    INT GetComponents(FVertexComponent* Components) override
    {
        Components[0] = { CT_Float3, FVF_Position };
        Components[1] = { CT_Float3, FVF_Normal };
        Components[2] = { CT_Float2, FVF_TexCoord0 };
        return 3;
    }
    // 0x00038cb1
    void GetStreamData(void* Dest) override { memcpy(Dest, Vertices.GetData(), GetSize()); }
    // 0x00153aa4
    void GetRawStreamData(void** Dest, INT FirstVertex) override { *Dest = &Vertices.GetData()[FirstVertex]; }

    // 0x00038c68, slot 0x2c
    virtual INT GetVertexCount()
    {
        const INT Count = Vertices.Num();
        return (Unknown18 && Count > Unknown20) ? Unknown20 : Count;
    }

    // 0x00038c81, slot 0x30. a negative limit turns it off. returns the count now in use.
    virtual INT SetVertexLimit(INT Limit)
    {
        if (Limit >= 0)
        {
            Unknown20 = Min(Limit, Vertices.Num());
            Unknown18 = 1;
            return Unknown20;
        }
        Unknown20 = 0;
        Unknown18 = 0;
        return Vertices.Num();
    }

    TArray<FUntransformedVertex> Vertices;
    INT                          Unknown18;
    INT                          Unknown1C;
    INT                          Unknown20;
};

// part of a mesh that one bone moves, drawn on its own
struct FSkelMeshRigidPart
{
    FSkelMeshRigidPart() { for (INT i = 0; i < 9; i++) Unknown0[i] = 0; }

    // 0x00039fa7
    friend FArchive& operator<<(FArchive& Ar, FSkelMeshRigidPart& P)
    {
        for (INT i = 0; i < 9; i++)
            Ar << P.Unknown0[i];
        if (!Ar.IsPersistent())
            Ar << P.VertexStream << P.IndexBuffer;
        return Ar;
    }

    _WORD              Unknown0[9];
    FRigidVertexStream VertexStream;
    FRawIndexBuffer    IndexBuffer;
};

// kept only in memory, never in packages
struct FSkeletalMeshUnknown1F0
{
    FSkeletalMeshUnknown1F0() : Unknown0(0) {}

    // 0x0003ab51
    friend FArchive& operator<<(FArchive& Ar, FSkeletalMeshUnknown1F0& U)
    {
        return Ar << U.Unknown0 << U.IndexBuffer << U.RigidParts;
    }

    INT                        Unknown0;
    FRawIndexBuffer            IndexBuffer;
    TArray<FSkelMeshRigidPart> RigidParts;
};

struct FSkeletalMeshUnknown1D8
{
    FSkeletalMeshUnknown1D8() : Unknown8(0) {}

    // 0x00047ebe
    friend FArchive& operator<<(FArchive& Ar, FSkeletalMeshUnknown1D8& U)
    {
        return Ar << U.Unknown0 << U.Unknown8;
    }

    TArray<_WORD> Unknown0;
    INT           Unknown8;
};

struct FSkeletalMeshUnknown1E0
{
    _WORD Unknown0;
    _WORD Unknown2;

    // 0x00041d82
    friend FArchive& operator<<(FArchive& Ar, FSkeletalMeshUnknown1E0& U)
    {
        return Ar << U.Unknown0 << U.Unknown2;
    }
};

struct FSkeletalMeshUnknown288
{
    _WORD Unknown0[8];

    // 0x00041cec
    friend FArchive& operator<<(FArchive& Ar, FSkeletalMeshUnknown288& U)
    {
        for (INT i = 0; i < 8; i++)
            Ar << U.Unknown0[i];
        return Ar;
    }
};

// ---------------------------------------------------------------------------------------------- mesh animations

// a bone an animation has tracks for
struct FNamedBone
{
    FName Name;
    DWORD Flags;
    INT   ParentIndex;

    // 0x00041d57
    friend FArchive& operator<<(FArchive& Ar, FNamedBone& B)
    {
        return Ar << B.Name << B.Flags << B.ParentIndex;
    }
};

// a rotation in 6 bytes: the three smallest components of the unit quaternion. the low bits of the first two
// words say which component was dropped and the low bit of the third gives its sign.
struct FPackedQuat
{
    FPackedQuat() = default;
    // 0x0004284b
    explicit FPackedQuat(const FQuat& Q);
    // 0x00042d41
    FQuat ToQuat() const;

    friend FArchive& operator<<(FArchive& Ar, FPackedQuat& P)
    {
        return Ar << P.X << P.Y << P.Z;
    }

    _WORD X;
    _WORD Y;
    _WORD Z;
};

// a position in 6 bytes, as a fraction of its track's PosScale
struct FPackedPos
{
    FPackedPos() = default;
    // 0x00041e23
    FPackedPos(const FVector& V, FLOAT InvScale);

    FVector ToVector(FLOAT PosScale) const;

    friend FArchive& operator<<(FArchive& Ar, FPackedPos& P)
    {
        return Ar << P.X << P.Y << P.Z;
    }

    SWORD X;
    SWORD Y;
    SWORD Z;
};

// the keys of one bone
struct AnalogTrack
{
    void Serialize(FArchive& Ar);
    // 0x00042ea2
    void UpdatePosScale(const FVector& Pos);

    friend FArchive& operator<<(FArchive& Ar, AnalogTrack& T)
    {
        T.Serialize(Ar);
        return Ar;
    }

    TArray<FPackedQuat> KeyQuat;
    TArray<FPackedPos>  KeyPos;
    // the largest position component, so packed positions span it
    FLOAT               PosScale;
    // frames from each key to the next
    TArray<BYTE>        KeyTime;
};

struct FMeshAnimNotify
{
    // 0x0007bcc7
    friend FArchive& operator<<(FArchive& Ar, FMeshAnimNotify& N)
    {
        Ar << N.Unknown0 << N.Unknown4;
        if (Ar.Ver() < 112)
            N.Notify = nullptr;
        else
            Ar << N.Notify;
        return Ar;
    }

    INT      Unknown0;
    FName    Unknown4;
    UObject* Notify;
};

struct FMeshAnimSeq
{
    // 0x000392f8
    FMeshAnimSeq()
        : Unknown0C(0), NumFrames(0), Rate(30.f), RateJitter(0.f), MinTweenTime(0.f), bRandomStart(0), Unknown2C(0), RandomWeight(1.f)
    {
    }

    void Serialize(FArchive& Ar);
    // 0x0007bdba. notifies saved as a function name become AnimNotify_Script objects.
    void UpdateOldNotifies(UObject* Outer);

    FName                   Name;
    TArray<FName>           Groups;
    INT                     Unknown0C;
    INT                     NumFrames;
    FLOAT                   Rate;
    // how far the play rate wanders at random, as a fraction (name invented)
    FLOAT                   RateJitter;
    // the shortest tween into this sequence (name invented)
    FLOAT                   MinTweenTime;
    // starts at a random frame (name invented)
    BYTE                    bRandomStart;
    TArray<FMeshAnimNotify> Notifys;
    INT                     Unknown2C;
    // how likely this sequence is picked from its group (name invented)
    FLOAT                   RandomWeight;
};

// a sequence with the bone tracks that play it
class FSkelAnimSeq : public FMeshAnimSeq
{
public:
    void Serialize(FArchive& Ar);

    friend FArchive& operator<<(FArchive& Ar, FSkelAnimSeq& S)
    {
        S.Serialize(Ar);
        return Ar;
    }

    // set by UMeshAnimation::PostLoad: the root bone's move and turn from the first key to the last (names invented)
    FVector             RootTranslation;
    FQuat               RootRotation;
    // nonzero skips the root motion setup
    INT                 Unknown50;
    // bit 0: the root bone moves or turns during the sequence
    INT                 Unknown54;
    FLOAT               Unknown58;
    TArray<AnalogTrack> Tracks;
    UMeshAnimation*     Owner;

    // 0x00044105. a track's rotation and position at a time in frames, between the keys around it.
    void GetRotPos(FQuat& Rot, FVector& Pos, INT Track, FLOAT Time) const;
};

// a request to play a sequence on a channel, as the anim natives build it
struct FPlayAnim
{
    // inlined on the xbox: UMeshInstance::GetActiveAnim builds one in place, leaving bNoEvents and BlendRate unset as here
    FPlayAnim()
        : Sequence(NAME_None), bLoop(0), Bone(NAME_None), Channel(0), BlendAlpha(1.f), Rate(1.f), Frame(-1.f)
    {
    }

    FName Sequence;
    BYTE  bLoop;
    // set on channels only: no notifies, end events or replication (name invented)
    BYTE  bNoEvents;
    // the bone the channel starts at; none means the root
    FName Bone;
    INT   Channel;
    FLOAT BlendAlpha;
    // how fast the channel's alpha moves to BlendAlpha; 0 jumps (names invented)
    FLOAT BlendRate;
    FLOAT Rate;
    // where to start; a negative frame keeps the current one. a channel keeps its current frame here.
    FLOAT Frame;
};

// a sequence playing on part of the skeleton. frames run from 0 to 1 over the sequence.
struct FAnimChannel : public FPlayAnim
{
    // names invented
    FLOAT               RateOffset;
    // the frame of the last key; a sequence that doesn't loop stops there
    FLOAT               LastFrame;
    FLOAT               TweenRate;
    FLOAT               TweenAlpha;
    FLOAT               StartFrame;
    FLOAT               StartTweenAlpha;
    FLOAT               Alpha;
    // the bones it animates: StartBone and its children up to EndBone
    INT                 StartBone;
    INT                 EndBone;
    const FMeshAnimSeq* AnimSeq;
};

// the sequences whose names differ only in trailing digits, picked from at random
struct FMeshMultiAnim
{
    // 0x00042ecd
    FMeshAnimSeq* SelectAnim() const;

    // names invented
    FName                 Name;
    TArray<FMeshAnimSeq*> Anims;
    FLOAT                 TotalWeight;
};
