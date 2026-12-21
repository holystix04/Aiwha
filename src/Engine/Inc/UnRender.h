#pragma once

#include "UnRenderResource.h"

class UViewport;
class AActor;
class FRenderInterface;
class ULevel;
class UModel;
class AProjector;
class FLevelSceneNode;
class FCameraSceneNode;
class FActorSceneNode;
class FSkySceneNode;
class FMirrorSceneNode;
class FWarpZoneSceneNode;

// pc (engine 0x103dea20): UViewport::IsWire, in UnRender.cpp. the xbox's returns 0.
UBOOL ViewportIsWire(UViewport* Viewport);

// planes bounding a volume. 0x204 bytes on the xbox.
class FConvexVolume
{
public:
    enum { MAX_VOLUME_PLANES = 32 };
    FPlane BoundingPlanes[MAX_VOLUME_PLANES];
    INT    NumPlanes = 0;

    BYTE SphereCheck(const FPlane& Sphere) const;
    BYTE BoxCheck(const FVector& Origin, const FVector& Extent) const;
};

// a view to render: where it goes and the camera transforms. xbox vtable 0x003dcb54, members in the pc order.
// 0x001605f9
void ReleaseAgedDynamicVertexBuffers(UViewport* Viewport);

class FSceneNode
{
public:
    UViewport*     Viewport;      // 0x04
    FRenderTarget* RenderTarget;  // 0x08
    FSceneNode*    Parent;        // 0x0c
    INT            Recursion;     // 0x10
    FMatrix        WorldToCamera;  // 0x14
    FMatrix        CameraToWorld;  // 0x54
    FMatrix        CameraToScreen; // 0x94
    FMatrix        ScreenToCamera; // 0xd4
    FMatrix        WorldToScreen;  // 0x114
    FMatrix        ScreenToWorld;  // 0x154
    FVector        ViewOrigin;     // 0x194
    FVector        CameraX;        // 0x1a0
    FVector        CameraY;        // 0x1ac
    FLOAT          Determinant;    // 0x1b8

    // 0x001371d6
    FSceneNode(UViewport* InViewport, FRenderTarget* InRenderTarget)
        : Viewport(InViewport), RenderTarget(InRenderTarget), Parent(NULL), Recursion(0)
    {
    }

    // 0x001371f7. a child view; it starts with its parent's transforms.
    explicit FSceneNode(FSceneNode* InParent);

    // 0x001373d5. a world point on the screen; W keeps the depth before the divide.
    FPlane Project(const FVector& World) const;
    // 0x001374f9. a point from the screen into the world.
    FVector Deproject(const FPlane& P) const;

    virtual ~FSceneNode() {}
    virtual FSceneNode* GetLodSceneNode() { return this; }
    virtual void Render(FRenderInterface* RI) = 0;
    virtual FLevelSceneNode* GetLevelSceneNode() { return NULL; }
    virtual FCameraSceneNode* GetCameraSceneNode() { return NULL; }
    virtual FActorSceneNode* GetActorSceneNode() { return NULL; }
    virtual FSkySceneNode* GetSkySceneNode() { return NULL; }
    virtual FMirrorSceneNode* GetMirrorSceneNode() { return NULL; }
    virtual FWarpZoneSceneNode* GetWarpZoneSceneNode() { return NULL; }
    virtual UBOOL CanUseHardwareOcclusion() { return 0; }
};

// a view of the level. xbox vtable 0x003dcbc0; the constructor is not written yet.
class FLevelSceneNode : public FSceneNode
{
public:
    ULevel* Level;          // 0x1bc
    UModel* Model;          // 0x1c0
    AActor* ViewActor;      // 0x1c4
    INT     ViewZone;       // 0x1c8
    INT     InvisibleZone;  // 0x1cc
    DWORD   StencilMask;    // 0x1d0

    // 0x0013771a. the top level view of the viewport's level.
    FLevelSceneNode(UViewport* InViewport, FRenderTarget* InRenderTarget);
    // 0x00137799. a child view through LocalToParent, such as a mirror or a portal.
    FLevelSceneNode(FLevelSceneNode* InParent, INT InViewZone, const FMatrix& LocalToParent);

    // 0x00141186
    void Render(FRenderInterface* RI) override;
    FLevelSceneNode* GetLevelSceneNode() override { return this; }
    // 0x00139dcb. the planes of what this view can see.
    virtual FConvexVolume GetViewFrustum();
    // 0x000c8ebb. only for a top level view.
    UBOOL CanUseHardwareOcclusion() override { return Parent == NULL; }
    // 0x0013a460. whether the actor shows in this view.
    virtual UBOOL FilterActor(AActor* Actor);
    // 0x000c8eb5
    virtual UBOOL FilterAttachment(AActor* AttachedActor) { return 1; }
    // 0x00138b02
    virtual UBOOL FilterProjector(AProjector* Projector);
};

// a view from a camera. xbox vtable 0x003dccd4.
class FCameraSceneNode : public FLevelSceneNode
{
public:
    FRotator ViewRotation; // 0x1d4
    FLOAT    ViewFOV;      // 0x1e0
    INT      Unknown1E4;   // 0x1e4, set for views that ignore the client's widescreen fov scaling

    // 0x0013cfab
    FCameraSceneNode(UViewport* InViewport, FRenderTarget* InRenderTarget, AActor* CameraActor, const FVector& CameraLocation,
        const FRotator& CameraRotation, FLOAT CameraFOV, INT InUnknown1E4);

    // 0x0014188d
    void Render(FRenderInterface* RI) override;
    FCameraSceneNode* GetCameraSceneNode() override { return this; }
    // 0x0013a64a
    virtual void UpdateMatrices();
};

// the view a player's viewport draws. xbox vtable 0x003dcd10.
class FPlayerSceneNode : public FCameraSceneNode
{
public:
    // 0x0013d059
    FPlayerSceneNode(UViewport* InViewport, FRenderTarget* InRenderTarget, AActor* CameraActor, const FVector& CameraLocation,
        const FRotator& CameraRotation, FLOAT CameraFOV)
        : FCameraSceneNode(InViewport, InRenderTarget, CameraActor, CameraLocation, CameraRotation, CameraFOV, 0)
    {
    }

    // 0x001427e6
    void Render(FRenderInterface* RI) override;
};

// a camera view that draws one actor. xbox vtable 0x003dcd4c.
class FActorSceneNode : public FCameraSceneNode
{
public:
    AActor* RenderActor; // 0x1e8
    // lights added to the ones its leaves see. only ever null in this build's callers.
    TArray<AActor*>* ExtraLights; // 0x1ec

    // 0x0013d089
    FActorSceneNode(UViewport* InViewport, FRenderTarget* InRenderTarget, AActor* InActor, AActor* CameraActor, const FVector& CameraLocation,
        const FRotator& CameraRotation, FLOAT CameraFOV, INT InUnknown1E4)
        : FCameraSceneNode(InViewport, InRenderTarget, CameraActor, CameraLocation, CameraRotation, CameraFOV, InUnknown1E4)
        , RenderActor(InActor)
        , ExtraLights(nullptr)
    {
    }

    // 0x001421bf
    void Render(FRenderInterface* RI) override;
    FActorSceneNode* GetActorSceneNode() override { return this; }
};

// xbox vtable 0x003dcc9c
class FSkySceneNode : public FLevelSceneNode
{
public:
    // 0x0013c801
    FSkySceneNode(FLevelSceneNode* InParent, INT InViewZone);
    FSkySceneNode* GetSkySceneNode() override { return this; }
};

// xbox vtable 0x003dcbf8
class FMirrorSceneNode : public FLevelSceneNode
{
public:
    INT MirrorSurface; // 0x1d4

    // 0x00138b90
    FMirrorSceneNode(FLevelSceneNode* InParent, const FPlane& MirrorPlane, INT InViewZone, INT InMirrorSurface);
    FMirrorSceneNode* GetMirrorSceneNode() override { return this; }
};

// xbox vtable 0x003dcc30
class FWarpZoneSceneNode : public FLevelSceneNode
{
public:
    // 0x00138bc8
    FWarpZoneSceneNode(FLevelSceneNode* InParent, class AWarpZoneInfo* WarpZone);
    FWarpZoneSceneNode* GetWarpZoneSceneNode() override { return this; }
};

// the renderer's copy of an actor's transform and bounds; the pc calls it FDynamicActor. 0x144 bytes on the xbox.
struct FActorRenderData
{
    AActor* Actor;          // 0x00
    INT     Revision;       // 0x04
    FMatrix LocalToWorld;   // 0x08
    FMatrix WorldToLocal;   // 0x48
    FLOAT   Determinant;    // 0x88
    FBox    BoundingBox;    // 0x8c
    FSphere BoundingSphere; // 0xa8
    FColor  AmbientColor;   // 0xb8
    BYTE    bTranslucent;   // 0xbc
    BYTE    bDistortion;    // 0xbd
    INT     RenderTag;      // 0xc0, the render that last handled this actor
    FBox    LightingBox;    // 0xc4
    FVector AmbientVector;  // 0xe0
    FLOAT   Unknown0EC[7];  // 0xec, starts as 1,0,0,1,0,0,1
    FVector Location;       // 0x108
    INT     Unknown114;
    FLOAT   Unknown118;
    DWORD   Flags;          // 0x11c
    // per viewport slot: whether the last occlusion query saw it, and whether to query it this frame
    BYTE    VisibleMask;    // 0x120
    BYTE    QueryMask;      // 0x121
    UViewport* Viewports[4]; // 0x124
    struct FOcclusionQuery* Queries[4]; // 0x134

    // 0x001394ed
    explicit FActorRenderData(AActor* InActor);
    // port only: a query can outlive the actor, and the xbox reads freed memory there
    ~FActorRenderData();
    // 0x001397a5
    void Update();
};

// a light the renderer lights with. 0x4c bytes on the xbox; the members after SortKey are not known.
// 0x0005c6db
FPlane FGetHSV(BYTE Hue, BYTE Saturation, BYTE Brightness);
// 0x001606b3
FLOAT PaletteBrightness(FColor C);

class FDynamicLight
{
public:
    AActor* Actor = nullptr;   // 0x00
    INT     Revision = -1;     // 0x04
    FPlane  Color{};           // 0x08
    FVector Position{};        // 0x18
    FVector Direction{};       // 0x24
    FLOAT   Radius = 0.f;      // 0x30
    FLOAT   InnerRadius = 0.f; // 0x34
    UBOOL   Dynamic = 0;       // 0x38
    UBOOL   Changed = 0;       // 0x3c
    INT     Priority = 0;      // 0x40
    INT     SortKey = -1;      // 0x44
    FLOAT   Alpha = 1.f;       // 0x48

    FDynamicLight() = default;
    // 0x00164d07
    explicit FDynamicLight(AActor* InActor) : Actor(InActor) { Update(); }
    // 0x00160aac
    void Update();
    // 0x001613e0. the light reaching a point with this surface normal, bShadowed cutting direct light.
    FLOAT SampleIntensity(const FVector& Point, const FVector& Normal, UBOOL bShadowed) const;
};

// port: set by a renderer while it fills a vertex stream it can wait for. SkinVertices then copies its bones into
// memory from GPortSkinAlloc and hands its vertex loop to GPortSkinRun, which finishes it before the frame is drawn.
extern void* (*GPortSkinAlloc)(INT Bytes);
extern void (*GPortSkinRun)(void (*Fn)(void*), void* Arg);
// port: the backend's worker for particle updates and the wait for it; null runs them at once (UnEmitter.cpp)
extern void (*GPortParticleRun)(void (*Fn)(void*), void* Arg);
extern void (*GPortParticleWait)();
// finishes the particle updates handed to the worker this tick; anything that reads, changes or deletes an
// emitter's particles first calls it
void PortJoinParticles();
// forgets the static owners' model collision caches (UnModel.cpp)
void PortFlushOwnedModels();
// the same, only when this emitter actor has an update on the worker; for script changing one emitter mid tick
void PortJoinParticlesFor(class AEmitter* Owner);
// port: width over height of the screen a view is on (UnRender.cpp)
FLOAT PortScreenAspect(class UViewport* Viewport);
