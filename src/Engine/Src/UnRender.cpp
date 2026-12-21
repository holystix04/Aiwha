#include <cmath>

#include "EngineClasses.h"
#include "UnRender.h"
#include "PortProfile.h"
#include "UnRenderLevel.h"
#include "UnEngineGlobals.h"
#include "UnRenderUtil.h"
#include "UnAudio.h"
#include "UnKarma.h"

FSceneNode::FSceneNode(FSceneNode* InParent)
    : Viewport(InParent->Viewport)
    , RenderTarget(InParent->RenderTarget)
    , Parent(InParent)
    , Recursion(InParent->Recursion + 1)
    , WorldToCamera(InParent->WorldToCamera)
    , CameraToWorld(InParent->CameraToWorld)
    , CameraToScreen(InParent->CameraToScreen)
    , ScreenToCamera(InParent->ScreenToCamera)
    , WorldToScreen(InParent->WorldToScreen)
    , ScreenToWorld(InParent->ScreenToWorld)
    , ViewOrigin(InParent->ViewOrigin)
    , CameraX(InParent->CameraX)
    , CameraY(InParent->CameraY)
    , Determinant(WorldToScreen.Determinant())
{
}

FLevelSceneNode::FLevelSceneNode(UViewport* InViewport, FRenderTarget* InRenderTarget)
    : FSceneNode(InViewport, InRenderTarget)
    , Level(InViewport->Actor->XLevel)
    , Model(Level->Model)
    , ViewActor(nullptr)
    , ViewZone(-1)
    , InvisibleZone(-1)
    , StencilMask(0)
{
    if (!Model->Sections.Num())
        Model->BuildRenderData();
    if (!Level->Unknown1118)
        Level->BuildRenderData();
}

FLevelSceneNode::FLevelSceneNode(FLevelSceneNode* InParent, INT InViewZone, const FMatrix& LocalToParent)
    : FSceneNode(InParent)
    , Level(InParent->Level)
    , Model(InParent->Model)
    , ViewActor(nullptr)
    , ViewZone(InViewZone)
    , InvisibleZone(-1)
    , StencilMask(Viewport->Unknown188)
{
    Viewport->Unknown188 <<= 1;
    const FMatrix ParentToLocal = LocalToParent.Inverse();
    WorldToCamera = LocalToParent * Parent->WorldToCamera;
    CameraToWorld = Parent->CameraToWorld * ParentToLocal;
    WorldToScreen = WorldToCamera * CameraToScreen;
    ScreenToWorld = ScreenToCamera * CameraToWorld;
    Determinant = WorldToScreen.Determinant();
    ViewOrigin = ParentToLocal.TransformFVector(Parent->ViewOrigin);
    const FLOAT ScaleX = 2.f / Viewport->SizeX;
    const FLOAT ScaleY = 2.f / Viewport->SizeY;
    CameraX = ScreenToWorld.TransformNormal(FVector(ScaleX, 0.f, 0.f));
    CameraY = ScreenToWorld.TransformNormal(FVector(0.f, ScaleY, 0.f));
}

// 0x00136cb1
static FMatrix PerspectiveMatrix(FLOAT FovX, FLOAT FovY, FLOAT MultFovX, FLOAT MultFovY, FLOAT MinZ, FLOAT MaxZ)
{
    const FLOAT Q = MaxZ / (MaxZ - MinZ);
    return FMatrix(
        FPlane(MultFovX / tanf(FovX), 0.f, 0.f, 0.f),
        FPlane(0.f, MultFovY / tanf(FovY), 0.f, 0.f),
        FPlane(0.f, 0.f, Q, 1.f),
        FPlane(0.f, 0.f, -Q * MinZ, 0.f));
}

// 0x00136d77
static FMatrix OrthoMatrix(FLOAT Width, FLOAT Height, FLOAT ZScale, FLOAT ZOffset)
{
    return FMatrix(
        FPlane(1.f / Width, 0.f, 0.f, 0.f),
        FPlane(0.f, 1.f / Height, 0.f, 0.f),
        FPlane(0.f, 0.f, ZScale, 0.f),
        FPlane(0.f, 0.f, ZScale * ZOffset, 1.f));
}

// 0x00136e23. reflects through the plane.
static FMatrix MirrorMatrix(const FPlane& Plane)
{
    FMatrix Result(
        FPlane(1.f - 2.f * Plane.X * Plane.X, -2.f * Plane.X * Plane.Y, -2.f * Plane.X * Plane.Z, 0.f),
        FPlane(-2.f * Plane.Y * Plane.X, 1.f - 2.f * Plane.Y * Plane.Y, -2.f * Plane.Y * Plane.Z, 0.f),
        FPlane(-2.f * Plane.Z * Plane.X, -2.f * Plane.Z * Plane.Y, 1.f - 2.f * Plane.Z * Plane.Z, 0.f),
        FPlane(0.f, 0.f, 0.f, 1.f));
    const FVector Offset = Result.TransformNormal(FVector(-2.f * Plane.W * Plane.X, -2.f * Plane.W * Plane.Y, -2.f * Plane.W * Plane.Z));
    Result.M[3][0] = Offset.X;
    Result.M[3][1] = Offset.Y;
    Result.M[3][2] = Offset.Z;
    return Result;
}

// REN_OrthXY, REN_OrthXZ, REN_OrthYZ and the 3d ortho view
static UBOOL IsOrtho(UViewport* Viewport)
{
    return Viewport->Actor && (Viewport->Actor->RendMap == 13 || Viewport->Actor->RendMap == 14 || Viewport->Actor->RendMap == 15
        || Viewport->Actor->RendMap == 34);
}

// port: the shape of the screen a view is on. a lone view fills the window or the full screen, whose size is its own and
// need not be the client's windowed one; split views share that.
FLOAT PortScreenAspect(UViewport* Viewport)
{
    UClient* Client = Cast<UClient>(Viewport->GetOuter());
    if (Client && Client->Viewports.Num() > 1 && Client->WindowedViewportY > 0)
        return static_cast<FLOAT>(Client->WindowedViewportX) / Client->WindowedViewportY;
    return Viewport->SizeY > 0 ? static_cast<FLOAT>(Viewport->SizeX) / Viewport->SizeY : 4.f / 3.f;
}

FCameraSceneNode::FCameraSceneNode(UViewport* InViewport, FRenderTarget* InRenderTarget, AActor* CameraActor, const FVector& CameraLocation,
    const FRotator& CameraRotation, FLOAT CameraFOV, INT InUnknown1E4)
    : FLevelSceneNode(InViewport, InRenderTarget)
    , ViewRotation(CameraRotation)
    , ViewFOV(CameraFOV)
    , Unknown1E4(InUnknown1E4)
{
    ViewOrigin = CameraLocation;
    ViewActor = CameraActor;
    ViewZone = Viewport->Unknown18C ? 0 : Model->PointRegion(CameraActor->Level, ViewOrigin).ZoneNumber;
    UpdateMatrices();
}

void FCameraSceneNode::UpdateMatrices()
{
    WorldToCamera = FTranslationMatrix(-ViewOrigin);
    const INT RendMap = Viewport->Actor->RendMap;
    if (!IsOrtho(Viewport) || RendMap == 34)
        WorldToCamera = WorldToCamera * FInverseRotationMatrix(ViewRotation);

    const FLOAT ScaleX = Viewport->ScaleX;
    const FLOAT ScaleY = Viewport->ScaleY;
    if (RendMap == 13)
    {
        WorldToCamera = WorldToCamera * FMatrix(FPlane(ScaleX, 0.f, 0.f, 0.f), FPlane(0.f, -ScaleY, 0.f, 0.f), FPlane(0.f, 0.f, -1.f, 0.f),
            FPlane(0.f, 0.f, -ViewOrigin.Z, 1.f));
    }
    else if (RendMap == 14)
    {
        WorldToCamera = WorldToCamera * FMatrix(FPlane(ScaleX, 0.f, 0.f, 0.f), FPlane(0.f, 0.f, -1.f, 0.f), FPlane(0.f, ScaleY, 0.f, 0.f),
            FPlane(0.f, 0.f, -ViewOrigin.Y, 1.f));
    }
    else if (RendMap == 15)
    {
        WorldToCamera = WorldToCamera * FMatrix(FPlane(0.f, 0.f, 1.f, 0.f), FPlane(ScaleX, 0.f, 0.f, 0.f), FPlane(0.f, ScaleY, 0.f, 0.f),
            FPlane(0.f, 0.f, ViewOrigin.X, 1.f));
    }
    else
    {
        WorldToCamera = WorldToCamera * FMatrix(FPlane(0.f, 0.f, 1.f, 0.f), FPlane(ScaleX, 0.f, 0.f, 0.f), FPlane(0.f, ScaleY, 0.f, 0.f),
            FPlane(0.f, 0.f, 0.f, 1.f));
    }
    CameraToWorld = WorldToCamera.Inverse();

    if (!IsOrtho(Viewport))
    {
        // pc (engine 0x104a64a0): one field of view for both axes, and the near and far planes from
        // NEAR_CLIPPING_PLANE and FAR_CLIPPING_PLANE (10 and 65536). the xbox scaled each axis by the render
        // target's share of a 640x480 full-screen viewport when a client flag was set; the pc has no such step.
        const FLOAT FovX = ViewFOV * 0.0087266462f;
        const FLOAT FovY = FovX;
        const FLOAT Width = static_cast<FLOAT>(RenderTarget->GetWidth());
        const FLOAT Height = static_cast<FLOAT>(RenderTarget->GetHeight());
        // port: a screen wider than the xbox's 4:3 keeps the 4:3 view's height and shows more at the sides.
        // a split view keeps the share of that height the xbox gave it. the helmet (Unknown1E4) stays the xbox's
        // 4:3 view stretched across the screen.
        FLOAT MultX = 1.f, MultY = Width / Height;
        if (!Unknown1E4)
        {
            const FLOAT ScreenAspect = PortScreenAspect(Viewport);
            if (ScreenAspect > 4.f / 3.f)
            {
                MultX = (4.f / 3.f) / ScreenAspect;
                MultY *= MultX;
            }
        }
        CameraToScreen = PerspectiveMatrix(FovX, FovY, MultX, MultY, 10.f, 65536.f);
    }
    else
    {
        const FLOAT Zoom = Viewport->Actor->OrthoZoom / (Viewport->SizeX * 15.f);
        const FLOAT HalfHeight = RenderTarget->GetHeight() * Zoom * 0.5f;
        const FLOAT HalfWidth = RenderTarget->GetWidth() * Zoom * 0.5f;
        CameraToScreen = OrthoMatrix(HalfWidth, HalfHeight, 1.9073486328125e-06f, 262144.f);
    }
    ScreenToCamera = CameraToScreen.Inverse();
    WorldToScreen = WorldToCamera * CameraToScreen;
    ScreenToWorld = ScreenToCamera * CameraToWorld;
    Determinant = WorldToScreen.Determinant();

    const FLOAT PixelX = 2.f / Viewport->SizeX;
    const FLOAT PixelY = 2.f / Viewport->SizeY;
    CameraX = ScreenToWorld.TransformNormal(FVector(PixelX, 0.f, 0.f));
    CameraY = ScreenToWorld.TransformNormal(FVector(0.f, PixelY, 0.f));
}

FMirrorSceneNode::FMirrorSceneNode(FLevelSceneNode* InParent, const FPlane& MirrorPlane, INT InViewZone, INT InMirrorSurface)
    : FLevelSceneNode(InParent, InViewZone, MirrorMatrix(MirrorPlane))
    , MirrorSurface(InMirrorSurface)
{
}

FWarpZoneSceneNode::FWarpZoneSceneNode(FLevelSceneNode* InParent, AWarpZoneInfo* WarpZone)
    : FLevelSceneNode(InParent, WarpZone->OtherSideActor->Region.ZoneNumber,
          WarpZone->OtherSideActor->WarpCoords.Matrix() * WarpZone->WarpCoords.Transpose().Matrix())
{
    InvisibleZone = ViewZone;
}

FSkySceneNode::FSkySceneNode(FLevelSceneNode* InParent, INT InViewZone)
    : FLevelSceneNode(InParent, InViewZone,
          FTranslationMatrix(-InParent->Level->GetZoneActor(InViewZone)->Location)
              * FInverseRotationMatrix(InParent->Level->GetZoneActor(InViewZone)->Rotation)
              * FTranslationMatrix(InParent->ViewOrigin))
{
}

FPlane FSceneNode::Project(const FVector& World) const
{
    const FLOAT W = WorldToScreen.M[0][3] * World.X + WorldToScreen.M[1][3] * World.Y + WorldToScreen.M[2][3] * World.Z + WorldToScreen.M[3][3];
    const FLOAT Inv = 1.f / W;
    return FPlane((WorldToScreen.M[0][0] * World.X + WorldToScreen.M[1][0] * World.Y + WorldToScreen.M[2][0] * World.Z + WorldToScreen.M[3][0]) * Inv,
        (WorldToScreen.M[0][1] * World.X + WorldToScreen.M[1][1] * World.Y + WorldToScreen.M[2][1] * World.Z + WorldToScreen.M[3][1]) * Inv,
        (WorldToScreen.M[0][2] * World.X + WorldToScreen.M[1][2] * World.Y + WorldToScreen.M[2][2] * World.Z + WorldToScreen.M[3][2]) * Inv, W);
}

FVector FSceneNode::Deproject(const FPlane& P) const
{
    const FLOAT X = P.X * P.W;
    const FLOAT Y = P.Y * P.W;
    const FLOAT Z = P.Z * P.W;
    const FMatrix& M = ScreenToWorld;
    return FVector(M.M[0][0] * X + M.M[1][0] * Y + M.M[2][0] * Z + M.M[3][0] * P.W,
        M.M[0][1] * X + M.M[1][1] * Y + M.M[2][1] * Z + M.M[3][1] * P.W,
        M.M[0][2] * X + M.M[1][2] * Y + M.M[2][2] * Z + M.M[3][2] * P.W);
}

// 0x000617ed. the plane through three points.
static FPlane PlaneThrough(const FVector& A, const FVector& B, const FVector& C)
{
    FVector Normal = (B - A) ^ (C - A);
    const FLOAT SizeSquared = Normal | Normal;
    if (SizeSquared != 0.f)
        Normal = Normal * (1.f / sqrtf(SizeSquared));
    return FPlane(Normal, A | Normal);
}

FConvexVolume FLevelSceneNode::GetViewFrustum()
{
    FConvexVolume Frustum;
    const UBOOL bFlipped = WorldToScreen.Determinant() < 0.f;
    static const FLOAT Signs[2] = { -1.f, 1.f };
    if (!IsOrtho(Viewport))
    {
        // the near plane's corners, seen from the view origin
        FVector C[4];
        for (INT X = 0; X < 2; X++)
            for (INT Y = 0; Y < 2; Y++)
                C[X * 2 + Y] = Deproject(FPlane(Signs[X], Signs[Y], 0.f, 10.f));
        if (!bFlipped)
        {
            Frustum.BoundingPlanes[0] = PlaneThrough(ViewOrigin, C[0], C[1]);
            Frustum.BoundingPlanes[1] = PlaneThrough(ViewOrigin, C[2], C[0]);
            Frustum.BoundingPlanes[2] = PlaneThrough(ViewOrigin, C[3], C[2]);
            Frustum.BoundingPlanes[3] = PlaneThrough(ViewOrigin, C[1], C[3]);
        }
        else
        {
            Frustum.BoundingPlanes[0] = PlaneThrough(ViewOrigin, C[1], C[0]);
            Frustum.BoundingPlanes[1] = PlaneThrough(ViewOrigin, C[0], C[2]);
            Frustum.BoundingPlanes[2] = PlaneThrough(ViewOrigin, C[2], C[3]);
            Frustum.BoundingPlanes[3] = PlaneThrough(ViewOrigin, C[3], C[1]);
        }

        // pc (engine 0x104a9930): a wireframe view has no far plane
        if (ViewportIsWire(Viewport))
        {
            Frustum.NumPlanes = 4;
            return Frustum;
        }

        // nothing past the fog is visible
        AZoneInfo* Zone = reinterpret_cast<AZoneInfo*>(Level->GetZoneActor(ViewZone));
        FLOAT FarDistance = 65536.f;
        if (Zone->bDistanceFog && (Viewport->Actor->ShowFlags & 0x80000))
            FarDistance = Max(Viewport->Actor->CurrentDistanceFogEnd, Zone->DistanceFogEnd);
        FVector Dir = Deproject(FPlane(0.f, 0.f, 0.f, 10.f)) - ViewOrigin;
        const FLOAT SizeSquared = Dir | Dir;
        if (SizeSquared != 0.f)
            Dir = Dir * (1.f / sqrtf(SizeSquared));
        Frustum.BoundingPlanes[4] = FPlane(Dir, (Dir * FarDistance + ViewOrigin) | Dir);
        Frustum.NumPlanes = 5;
        return Frustum;
    }

    FVector C[8];
    for (INT X = 0; X < 2; X++)
        for (INT Y = 0; Y < 2; Y++)
            for (INT Z = 0; Z < 2; Z++)
                C[X * 4 + Y * 2 + Z] = Deproject(FPlane(Signs[X], Signs[Y], Signs[Z], 1.f));
    if (!bFlipped)
    {
        Frustum.BoundingPlanes[0] = PlaneThrough(C[0], C[5], C[1]);
        Frustum.BoundingPlanes[1] = PlaneThrough(C[4], C[7], C[5]);
        Frustum.BoundingPlanes[2] = PlaneThrough(C[6], C[3], C[7]);
        Frustum.BoundingPlanes[3] = PlaneThrough(C[2], C[1], C[3]);
    }
    else
    {
        Frustum.BoundingPlanes[0] = PlaneThrough(C[0], C[1], C[5]);
        Frustum.BoundingPlanes[1] = PlaneThrough(C[4], C[5], C[7]);
        Frustum.BoundingPlanes[2] = PlaneThrough(C[6], C[7], C[3]);
        Frustum.BoundingPlanes[3] = PlaneThrough(C[2], C[3], C[1]);
    }
    Frustum.NumPlanes = 4;
    return Frustum;
}

// 0x00038176
static FBox ZeroBox()
{
    FBox Box;
    Box.Min = FVector(0.f, 0.f, 0.f);
    Box.Max = FVector(0.f, 0.f, 0.f);
    Box.IsValid = 0;
    return Box;
}

FActorRenderData::FActorRenderData(AActor* InActor)
    : Actor(InActor)
    , Revision(-1)
    , LightingBox(ZeroBox())
    , Unknown0EC{ 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f }
    , Location(InActor->Location)
    , Unknown114(-1)
    , Unknown118(-1.f)
    , Flags((InActor->bUseHWOcclusionTests ? 1 : 0) | 2)
    , VisibleMask(0xff)
    , QueryMask(0)
{
    for (INT i = 0; i < 4; i++)
    {
        Viewports[i] = 0;
        Queries[i] = 0;
    }

    UMaterial* Material = nullptr;
    if (InActor->DrawType == 8)
    {
        if (InActor->StaticMesh)
        {
            Material = InActor->GetSkin(0);
            if (!Material)
                Material = InActor->StaticMesh->Materials[0].Material;
            if (!Material)
                Material = static_cast<UMaterial*>(UMaterial::StaticClass()->GetDefaultObject())->DefaultMaterial;
        }
    }
    else if (InActor->DrawType == 10)
    {
        if (AEmitter* Emitter = Cast<AEmitter>(InActor))
        {
            for (INT i = 0; i < Emitter->Emitters.Num(); i++)
            {
                if (Emitter->Emitters[i] && Emitter->Emitters[i]->WorldDistortion)
                {
                    bDistortion = 1;
                    return;
                }
            }
        }
    }
    else if (InActor->DrawType == 12)
    {
        if (AFluidSurfaceInfo* Fluid = Cast<AFluidSurfaceInfo>(InActor))
            Material = Fluid->Skins[0];
    }
    else if (InActor->DrawType == 2)
    {
        // a skeletal mesh instance answers for its first material; that virtual is not written yet (slot 0xd8)
        Material = InActor->GetSkin(0);
        if (!Material)
            if (USkeletalMesh* Mesh = Cast<USkeletalMesh>(InActor->Mesh))
                Material = Mesh->Materials[0];
    }

    bDistortion = 0;
    if (UHsWorldDistortion* Distortion = Cast<UHsWorldDistortion>(Material))
        bDistortion = !Distortion->VortexEffect;
}

// 0x00139320
static UBOOL ActorIsTranslucent(AActor* Actor)
{
    if (Actor->bDisableSorting || Actor->bHidden)
        return 0;
    if (Actor->DrawType == 8 && Actor->StaticMesh)
    {
        for (INT i = 0; i < Actor->StaticMesh->Materials.Num(); i++)
        {
            UMaterial* Material = Actor->GetSkin(i);
            if (!Material)
                Material = Actor->StaticMesh->Materials[i].Material;
            if (!Material)
                Material = static_cast<UMaterial*>(UMaterial::StaticClass()->GetDefaultObject())->DefaultMaterial;
            if (Material && Material->RequiresSorting())
                return 1;
        }
    }
    else if (Actor->DrawType == 2 && Cast<ULodMesh>(Actor->Mesh))
    {
        ULodMesh* Mesh = static_cast<ULodMesh*>(Actor->Mesh);
        for (INT i = 0; i < Mesh->Materials.Num(); i++)
            if (Mesh->Materials[i] && Mesh->Materials[i]->RequiresSorting())
                return 1;
    }
    else if (Actor->DrawType == 3 || Actor->DrawType == 11 || Actor->DrawType == 10 || Actor->DrawType == 1)
    {
        return 1;
    }

    if (Actor->DrawType == 2 || Actor->DrawType == 12)
        for (INT i = 0; i < Actor->Skins.Num(); i++)
            if (Actor->Skins[i] && Actor->Skins[i]->RequiresSorting())
                return 1;
    for (INT i = 0; i < Actor->Attached.Num(); i++)
        if (Actor->Attached[i] && !Actor->Attached[i]->bCriticalAttachment && ActorIsTranslucent(Actor->Attached[i]))
            return 1;
    return 0;
}

void FActorRenderData::Update()
{
    if (Actor->DrawType == 2 && Actor->Mesh)
        LocalToWorld = Actor->Mesh->MeshGetInstance(Actor)->MeshToWorld();
    else
        LocalToWorld = Actor->LocalToWorld();
    WorldToLocal = LocalToWorld.Inverse();
    Determinant = LocalToWorld.Determinant();

    if (Actor->DrawType == 10)
    {
        BoundingBox = Cast<AEmitter>(Actor)->BoundingBox;
        BoundingSphere = FSphere(&BoundingBox.Min, 2);
    }
    else if (UPrimitive* Primitive = Actor->GetPrimitive())
    {
        const FBox LocalBox = Primitive->GetRenderBoundingBox(Actor);
        BoundingBox = ZeroBox();
        for (INT X = 0; X < 2; X++)
            for (INT Y = 0; Y < 2; Y++)
                for (INT Z = 0; Z < 2; Z++)
                    BoundingBox += LocalToWorld.TransformFVector(FVector(X ? LocalBox.Max.X : LocalBox.Min.X,
                        Y ? LocalBox.Max.Y : LocalBox.Min.Y, Z ? LocalBox.Max.Z : LocalBox.Min.Z));
        const FSphere LocalSphere = Primitive->GetRenderBoundingSphere(Actor);
        const FVector Center = LocalToWorld.TransformFVector(LocalSphere);
        const FLOAT Scale = appSqrt(Max(Max(FVector(LocalToWorld.M[0][0], LocalToWorld.M[0][1], LocalToWorld.M[0][2]).SizeSquared(),
            FVector(LocalToWorld.M[1][0], LocalToWorld.M[1][1], LocalToWorld.M[1][2]).SizeSquared()),
            FVector(LocalToWorld.M[2][0], LocalToWorld.M[2][1], LocalToWorld.M[2][2]).SizeSquared()));
        BoundingSphere = FSphere(Center, LocalSphere.W * Scale);
    }
    else
    {
        BoundingBox = ZeroBox();
        BoundingBox += Actor->Location;
    }

    AmbientColor = FColor(0, 0, 0, 255);
    bTranslucent = ActorIsTranslucent(Actor);
    Revision = Actor->RenderRevision;
    if (Flags & 1)
    {
        const FVector Extent = BoundingBox.Max - BoundingBox.Min;
        // pc (engine 0x104a91f0): up to and including the limit
        if (Extent.SizeSquared() <= 9000000.f)
            Flags = (Flags & ~1u) | (Actor->bUseHWOcclusionTests ? 1 : 0);
        else
            Flags &= ~1u;
    }
}

// 0x0010c3d5 helper: the glow added to the zones' ambient light
static FLOAT ActorAmbientGlow(AActor* Actor)
{
    AActor* LightActor = Actor;
    if (Actor->bUseLightingFromBase && Actor->Base)
        while (LightActor->bUseLightingFromBase && LightActor->Base)
            LightActor = LightActor->Base;
    if (LightActor->AmbientGlow == 255)
        return sinf(Actor->Level->TimeSeconds * 8.f) * 0.2f + 0.25f;
    return LightActor->AmbientGlow * (1.f / 255.f);
}

void AActor::UpdateRenderData()
{
    if (bDeleteMe)
        return;
    ActorRenderData->Update();

    const FBox& Box = ActorRenderData->BoundingBox;
    FBox& Light = ActorRenderData->LightingBox;
    if (Light.IsValid && Light.Min.X <= Box.Min.X && Box.Min.X <= Light.Max.X && Light.Min.Y <= Box.Min.Y && Box.Min.Y <= Light.Max.Y
        && Light.Min.Z <= Box.Min.Z && Box.Min.Z <= Light.Max.Z && Light.Min.X <= Box.Max.X && Box.Max.X <= Light.Max.X
        && Light.Min.Y <= Box.Max.Y && Box.Max.Y <= Light.Max.Y && Light.Min.Z <= Box.Max.Z && Box.Max.Z <= Light.Max.Z)
    {
        // still inside the box its leaves were found for
    }
    else
    {
        if (Physics == 5)
        {
            FVector Center, Extent;
            Box.GetCenterAndExtents(Center, Extent);
            Light.IsValid = 1;
            Light.Max = Center;
            Light.Min = Center;
            Light = Light.ExpandBy(Extent.Size() * 1.2f);
        }
        else
        {
            Light = Box;
            if (Physics != 0)
                Light = Light.ExpandBy(128.f);
        }

        Leaves.Empty();
        UModel* Model = XLevel->Model;
        Model->BoxLeaves(Light, Leaves);
        if (ForcedVisibilityZoneTag != NAME_None)
        {
            for (INT i = 0; i < Leaves.Num(); i++)
            {
                if (XLevel->GetZoneActor(Model->UnknownA4[Leaves[i]].Unknown0)->Tag != ForcedVisibilityZoneTag)
                {
                    Leaves.Remove(i);
                    i--;
                }
            }
        }
        FVector Ambient(0.f, 0.f, 0.f);
        for (INT i = 0; i < Leaves.Num(); i++)
        {
            AZoneInfo* Zone = static_cast<AZoneInfo*>(XLevel->GetZoneActor(Model->UnknownA4[Leaves[i]].Unknown0));
            Ambient.X = Max(Ambient.X, Zone->AmbientVector.X);
            Ambient.Y = Max(Ambient.Y, Zone->AmbientVector.Y);
            Ambient.Z = Max(Ambient.Z, Zone->AmbientVector.Z);
        }
        ActorRenderData->AmbientVector = Ambient;
    }

    const FLOAT Glow = ActorAmbientGlow(this);
    const FVector& Ambient = ActorRenderData->AmbientVector;
    ActorRenderData->AmbientColor = FColor(FPlane(Ambient.X + Glow, Ambient.Y + Glow, Ambient.Z + Glow, 0.f));
    if (DrawType == 11 && AntiPortal)
    {
        UModel* Model = XLevel->Model;
        for (INT i = 0; i < Leaves.Num(); i++)
            XLevel->Unknown1100[Model->UnknownA4[Leaves[i]].Unknown0].AddUniqueItem(this);
    }
}

// 0x000ac216. walks the bsp without recursing, the stack shared between calls.
void UModel::BoxLeaves(const FBox& Box, TArray<INT>& OutLeaves)
{
    if (!Nodes.Num())
        return;
    FVector Center, Extent;
    Box.GetCenterAndExtents(Center, Extent);
    static TArray<INT> Stack; // 0x004780d4
    if (Stack.Num() < Nodes.Num())
        Stack.AddZeroed(Nodes.Num() - Stack.Num());
    Stack[0] = 0;

    const FLOAT MinExtent = Min(Min(Extent.X, Extent.Y), Extent.Z);
    const FLOAT MaxExtent = Max(Max(Extent.X, Extent.Y), Extent.Z);
    const UBOOL bUseBox = MinExtent * 2.f <= MaxExtent;
    const FLOAT Radius = bUseBox ? 0.f : Extent.Size();
    INT Top = 0;
    do
    {
        const FBspNode& Node = Nodes[Stack[Top]];
        Top--;
        const FLOAT Reach = bUseBox ? Abs(Extent.Z * Node.Plane.Z) + Abs(Node.Plane.X * Extent.X) + Abs(Extent.Y * Node.Plane.Y) : Radius;
        const FLOAT Dist = (Node.Plane | Center) - Node.Plane.W;
        if (Dist < Reach)
        {
            if (Node.iChild[0] == INDEX_NONE)
            {
                if (Node.iLeaf[0] != INDEX_NONE)
                    OutLeaves.AddItem(Node.iLeaf[0]);
            }
            else
            {
                Stack[++Top] = Node.iChild[0];
            }
        }
        if (-Dist < Reach)
        {
            if (Node.iChild[1] == INDEX_NONE)
            {
                if (Node.iLeaf[1] != INDEX_NONE)
                    OutLeaves.AddItem(Node.iLeaf[1]);
            }
            else
            {
                Stack[++Top] = Node.iChild[1];
            }
        }
    } while (Top >= 0);
}

// 0x0005c6db
FPlane FGetHSV(BYTE Hue, BYTE Saturation, BYTE Brightness)
{
    const FLOAT Scaled = Brightness * 0.0054901959f;
    FLOAT Bright = (Scaled / (appSqrt(Scaled) + 0.01f)) * 0.7f;
    Bright = Clamp(Bright, 0.f, 1.f);
    FLOAT R, G, B;
    if (Hue < 0x56)
    {
        R = (0x55 - Hue) * 0.011764706f;
        G = Hue * 0.011764706f;
        B = 0.f;
    }
    else if (Hue < 0xab)
    {
        G = (0xaa - Hue) * 0.011764706f;
        B = (Hue - 0x55) * 0.011764706f;
        R = 0.f;
    }
    else
    {
        R = (Hue - 0xaa) * 0.011764706f;
        B = (0xff - Hue) * 0.011904762f;
        G = 0.f;
    }
    const FLOAT Sat = Saturation * (1.f / 255.f);
    return FPlane(((1.f - R) * Sat + R) * Bright, ((1.f - G) * Sat + G) * Bright, ((1.f - B) * Sat + B) * Bright, 1.f);
}

// 0x001606b3
FLOAT PaletteBrightness(FColor C)
{
    return (C.G * 1.5f + C.R + C.R + C.B) * 0.00065104169f;
}

static FPlane NormalizedRGB(FColor C)
{
    FVector V(C.R, C.G, C.B);
    const FLOAT SizeSquared = V.SizeSquared();
    if (SizeSquared != 0.f)
        V = V * (1.f / appSqrt(SizeSquared));
    return FPlane(V, 0.f);
}

void FDynamicLight::Update()
{
    if (!Actor)
        return;
    if (Actor->LightEffect == 0x13)
    {
        Direction = Actor->Rotation.Vector();
    }
    else
    {
        Position = Actor->Location;
        if (Actor->LightCone)
            Direction = Actor->Rotation.Vector();
    }
    Radius = Max(Actor->LightRadius, 1.f);
    InnerRadius = Actor->LightRadiusInner * 0.00390625f * Radius;
    FPlane Base = FGetHSV(Actor->LightHue, Actor->LightSaturation, 255);

    const FLOAT TimeSeconds = Actor->Level->TimeSeconds;
    const INT Phase = static_cast<INT>(Actor->LightPhase) << 8;
    FLOAT Scale = 1.f;
    UTexture* Texture = Actor->Skins.Num() ? Cast<UTexture>(Actor->Skins[0]) : nullptr;
    switch (Actor->LightType)
    {
    case 1:
        break;
    case 2:
        Scale = GMath.SinTab(static_cast<INT>(TimeSeconds * 2293760.f / Max<BYTE>(Actor->LightPeriod, 1) + Phase)) * 0.39f + 0.6f;
        break;
    case 11:
    {
        const INT Period = Max<INT>(Actor->LightPeriod, 1);
        const INT PhaseOffset = Phase;
        const FLOAT Time = Period * (GUnknown462110 - static_cast<INT>(GUnknown462110 * 0.1f) * 10.f);
        FLOAT Amount = (GMath.SinTab(static_cast<INT>(Time * 151.f) % 0xffff + PhaseOffset) * 2.f
            + GMath.SinTab(static_cast<INT>(Time * 357.f) % 0xffff + PhaseOffset)) * 0.33333334f;
        if (Amount < 0.f)
            Amount *= -0.3f;
        const FLOAT Mix = Actor->LightPeriod * (1.f / 255.f);
        Scale = (appRand() * 3.0518509e-05f * Amount + (1.f - Amount)) * Mix + (1.f - Mix);
        const FLOAT Jitter = (1.f - Scale) * 20.f;
        Position.X += appRand() * Jitter * 3.0518509e-05f - 20.f;
        Position.Y += appRand() * Jitter * 3.0518509e-05f - 20.f;
        Position.Z += appRand() * Jitter * 3.0518509e-05f - 20.f;
        break;
    }
    case 3:
        Scale = (static_cast<INT>(TimeSeconds * 2293760.f / (Actor->LightPeriod + 1) + Phase) & 1) ? 0.f : 1.f;
        break;
    case 4:
    {
        const FLOAT Random = appRand() * 3.0518509e-05f;
        Scale = Random < 0.5f ? 0.f : Random;
        break;
    }
    case 5:
    {
        // one blink state shared by every such light, flipped once a frame
        static INT Blink = 0;          // 0x004a9140
        static FLOAT LastTime = 0.f;   // 0x004a9144
        if (LastTime != TimeSeconds)
        {
            LastTime = TimeSeconds;
            Blink ^= 1;
        }
        Scale = Blink ? 0.f : 1.f;
        break;
    }
    case 7:
        Scale = GMath.SinTab(static_cast<INT>(TimeSeconds * 2293760.f / Max<BYTE>(Actor->LightPeriod, 1) + Phase)) * 0.09f + 0.9f;
        break;
    case 8:
        Scale = 0.f;
        if (Texture && Texture->Palette)
        {
            const FLOAT DefaultSize = static_cast<AActor*>(Actor->GetClass()->GetDefaultObject())->LifeSpan;
            const FLOAT Ratio = DefaultSize > 0.f ? Actor->LifeSpan / DefaultSize : 1.f;
            const FColor C = Texture->Palette->Colors[appRound(Ratio * 255.f)];
            Base = NormalizedRGB(C);
            Scale = PaletteBrightness(C) * 2.8f;
        }
        break;
    case 9:
        Scale = 0.f;
        if (Texture && Texture->Palette)
        {
            const INT Index = (static_cast<INT>((TimeSeconds * 35.f / Max<BYTE>(Actor->LightPeriod, 1) + Actor->LightPhase) * 256.f) & 0xff) % 0xff;
            const FColor C = Texture->Palette->Colors[Index];
            Base = NormalizedRGB(C);
            Scale = PaletteBrightness(C) * 2.8f;
        }
        break;
    case 10:
    {
        const FLOAT DefaultPeriod = static_cast<AActor*>(Actor->GetClass()->GetDefaultObject())->LightPeriod;
        if (DefaultPeriod > 0.f)
        {
            const FLOAT Ratio = Actor->LightPeriod / DefaultPeriod;
            Scale = Ratio * Ratio;
        }
        break;
    }
    default:
        Scale = 0.f;
        break;
    }

    const FLOAT Brightness = Actor->LightBrightness * (1.f / 255.f);
    const FLOAT LevelBrightness = Actor->Level->Brightness;
    Color = FPlane(Base.X * Brightness * Scale * LevelBrightness, Base.Y * Brightness * Scale * LevelBrightness,
        Base.Z * Brightness * Scale * LevelBrightness, Base.W * Brightness * Scale * LevelBrightness);
    Alpha = 1.f;
    Dynamic = Actor->bDynamicLight;
    Changed = !Actor->bDynamicLight && (Actor->bLightChanged || Actor->bDeleteMe);
    Revision = Actor->RenderRevision;
}

UBOOL UHardwareShaderWrapper::RequiresSorting()
{
    return ShaderImplementation ? ShaderImplementation->RequiresSorting() : 0;
}

void FTempLineBatcher::Render(FRenderInterface* RI, UBOOL bZTest)
{
    FLineBatcher Batcher(RI, bZTest);
    for (INT i = 0; i < LineStart.Num(); i++)
        Batcher.DrawLine(LineStart[i], LineEnd[i], LineColor[i]);
    for (INT i = 0; i < Unknown28.Num(); i++)
        Batcher.DrawLine(Unknown28[i], Unknown30[i], Unknown38[i]);
    for (INT i = 0; i < BoxArray.Num(); i++)
        Batcher.DrawBox(BoxArray[i], BoxColor[i]);
    Batcher.Flush(0);
    LineStart.Empty();
    LineEnd.Empty();
    LineColor.Empty();
    BoxArray.Empty();
    BoxColor.Empty();
}

void RenderLevel(FLevelSceneNode* SceneNode, FRenderInterface* RI);

// the invisible full screen tile that writes a child view's stencil mask and depth
static UFinalBlend* GetStencilBlend()
{
    static FSolidColorTexture Texture(FColor(0, 0, 0, 255)); // 0x0049f114
    static UProxyBitmapMaterial* Proxy = nullptr;            // 0x0049f12c
    static UFinalBlend* Blend = nullptr;                     // 0x0049f110
    if (!Proxy)
    {
        Proxy = static_cast<UProxyBitmapMaterial*>(UObject::StaticConstructObject(UProxyBitmapMaterial::StaticClass()));
        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&Proxy));
        Proxy->SetTextureInterface(&Texture);
    }
    if (!Blend)
    {
        Blend = static_cast<UFinalBlend*>(UObject::StaticConstructObject(UFinalBlend::StaticClass()));
        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&Blend));
        Blend->Material = Proxy;
        Blend->FrameBufferBlending = 7;
        Blend->ZWrite = 1;
        Blend->ZTest = 0;
    }
    return Blend;
}

void FLevelSceneNode::Render(FRenderInterface* RI)
{
    UFinalBlend* StencilBlend = GetStencilBlend();
    RI->PushState(0x8000000e);
    const UBOOL bStencilChild = StencilMask && Viewport->RenDev->UseStencil;
    if (bStencilChild)
    {
        RI->SetStencilOp(6, StencilMask, StencilMask, 1, 1, 7, (Viewport->Actor && Viewport->Actor->RendMap == 8) ? 15 : 0);
        FCanvasUtil Canvas(&Viewport->RenderTarget, RI);
        Canvas.DrawTile(0.f, 0.f, Viewport->SizeX, Viewport->SizeY, 0.f, 0.f, 0.f, 0.f, 1.f, StencilBlend, FColor(0, 0, 0, 255));
    }

    APlayerController* Actor = Viewport->Actor;
    AZoneInfo* Zone = reinterpret_cast<AZoneInfo*>(Level->GetZoneActor(ViewZone));
    UBOOL bFog = 0;
    INT FogZone = 0;
    FColor FogColor(0, 0, 0, 0);
    FLOAT FogStart = 65536.f;
    FLOAT FogEnd = 65536.f;

    UVisionMode* Vision = (Viewport->Unknown120 && Actor->FrameFX) ? Actor->FrameFX->VisionMode : nullptr;
    if (Vision && Vision->OverideFog)
    {
        FogStart = Vision->DistanceFogStart;
        FogColor = Vision->DistanceFogColor;
        FogEnd = Vision->DistanceFogEnd;
        FogZone = 1000;
        bFog = 1;
    }
    else if (!Parent)
    {
        APhysicsVolume* Volume = nullptr;
        if (Actor)
        {
            Volume = Actor->GetViewTarget()->CurrentPhysicsVolume;
            if (APawn* Pawn = Cast<APawn>(Actor->ViewTarget))
                Volume = Pawn->HeadVolume;
        }
        if (Volume && Volume->bDistanceFog)
        {
            FogStart = Volume->DistanceFogStart;
            FogColor = Volume->DistanceFogColor;
            FogEnd = Volume->DistanceFogEnd;
            FogZone = 1000;
            bFog = 1;
        }
        else if (Zone)
        {
            FogZone = ViewZone;
            bFog = Zone->bDistanceFog != 0;
            if (bFog)
            {
                FogStart = Zone->DistanceFogStart;
                FogColor = Zone->DistanceFogColor;
                FogEnd = Zone->DistanceFogEnd;
            }
            if (!FogZone)
            {
                Actor->LastDistanceFogStart = FogStart;
                Actor->LastDistanceFogEnd = FogEnd;
                Actor->LastDistanceFogColor = FogColor;
                Actor->TimeSinceLastFogChange = 1000000.f;
            }
        }
    }

    if (!Parent && Actor && Viewport->IsRealtime())
    {
        // fades to the new zone's fog over the zone's blend time
        if (Actor->LastZone != FogZone)
        {
            Actor->TimeSinceLastFogChange = Actor->LastZone ? 0.f : 1000000.f;
            Actor->LastZone = FogZone;
        }
        FLOAT Alpha = 1.f;
        if (Zone->DistanceFogBlendTime != 0.f)
            Alpha = Actor->TimeSinceLastFogChange / Zone->DistanceFogBlendTime;
        Alpha = Min(Alpha, 1.f);
        const FColor Last = Actor->LastDistanceFogColor;
        const FColor Target = FogColor;
        FLOAT Start = (FogStart - Actor->LastDistanceFogStart) * Alpha + Actor->LastDistanceFogStart;
        FLOAT End = (FogEnd - Actor->LastDistanceFogEnd) * Alpha + Actor->LastDistanceFogEnd;
        FColor Color(static_cast<BYTE>((static_cast<INT>(Target.B) - Last.B) * Alpha + Last.B),
            static_cast<BYTE>((static_cast<INT>(Target.G) - Last.G) * Alpha + Last.G),
            static_cast<BYTE>((static_cast<INT>(Target.R) - Last.R) * Alpha + Last.R), 0);
        if (Alpha == 1.f)
        {
            Start = FogStart;
            Actor->LastDistanceFogStart = FogStart;
            End = FogEnd;
            Actor->LastDistanceFogEnd = FogEnd;
            Actor->LastDistanceFogColor = Target;
            Actor->TimeSinceLastFogChange = 1000000.f;
            Color = Target;
        }
        Actor->CurrentDistanceFogEnd = End;
        const UBOOL bEnable = (bFog || Alpha < 1.f) && (Actor->ShowFlags & 0x80000);
        Actor->CurrentDistanceFogColor = Color;
        RI->SetDistanceFog(bEnable, Start, End, Color);
    }
    else
    {
        RI->SetDistanceFog(Actor->ShowFlags & 0x80000, FogStart, FogEnd, FogColor);
    }

    RenderLevel(this, RI);
    if (!Parent && Level->KarmaWorld)
        KDrawLevelConstraints(Level);

    if (bStencilChild)
    {
        FCanvasUtil Canvas(&Viewport->RenderTarget, RI);
        Canvas.DrawTile(0.f, 0.f, Viewport->SizeX, Viewport->SizeY, 0.f, 0.f, 0.f, 0.f, 1.f, StencilBlend, FColor(0, 0, 0, 255));
    }

    if (GTempLineBatcher && GTempLineBatcher->HasLines())
    {
        RI->PushState(0x8000000e);
        RI->SetTransform(TT_WorldToCamera, WorldToCamera);
        RI->SetTransform(TT_CameraToScreen, CameraToScreen);
        GTempLineBatcher->Render(RI, 1);
        RI->PopState(0);
    }
    if (Viewport->Actor->myHUD)
        Viewport->Actor->myHUD->eventWorldSpaceOverlays();
    RI->PopState(0);
}

// the view actor owns the actor, or it is seen only by its owner, or it needs more detail than the level draws
static UBOOL HiddenFromView(FLevelSceneNode* SceneNode, AActor* Actor, UBOOL& bOwnerChecked)
{
    bOwnerChecked = 0;
    for (AActor* A = Actor; A; A = A->Owner)
    {
        if (A == SceneNode->ViewActor)
        {
            if (Actor->bOwnerNoSee && !SceneNode->Viewport->Actor->bBehindView)
                return 1;
            bOwnerChecked = 1;
            break;
        }
    }
    if (!bOwnerChecked && Actor->bOnlyOwnerSee)
        return 1;
    if ((Actor->bHighDetail && Actor->Level->DetailMode == 0) || (Actor->bSuperHighDetail && Actor->Level->DetailMode != 2))
        return 1;
    return 0;
}

UBOOL FLevelSceneNode::FilterActor(AActor* Actor)
{
    const DWORD ShowFlags = Viewport->Actor->ShowFlags;
    // SHOW_Actors leaves only brushes when clear
    if (!(ShowFlags & 0x8) && !Actor->IsA(ABrush::StaticClass()))
        return 0;
    if (!(ShowFlags & 0x8000) && Actor->StaticMesh)
        return 0;
    if (!(ShowFlags & 0x10000000) && Actor->IsA(AFluidSurfaceInfo::StaticClass()))
        return 0;
    if ((ShowFlags & 0x80000000) && Actor->IsA(ABlockingVolume::StaticClass()))
        return 1;
    // DT_StaticMesh and DT_Mesh with nothing to draw
    if (Actor->DrawType == 8 && !Actor->StaticMesh)
        return 0;
    if (Actor->DrawType == 2 && !Actor->Mesh)
        return 0;
    if (Actor->bCorona)
    {
        Actor->DrawType = 0;
        return 1;
    }
    UBOOL bCheckVolume = 1;
    if (ShowFlags & 0x800000)
    {
        if (!Actor->Brush)
            bCheckVolume = 0;
        else if (Actor->IsVolumeBrush())
            return 1;
    }
    if (bCheckVolume && Actor->Brush && Actor->IsVolumeBrush())
    {
        if (Viewport->bShowBlockingVolumes && Actor->IsA(ABlockingVolume::StaticClass()))
            return 1;
        if (!Viewport->bShowPhysicsVolumes)
            return 0;
        return Actor->IsA(APhysicsVolume::StaticClass());
    }
    if (Actor->bHidden || (Actor->bOnlyDrawIfAttached && !Actor->Base))
        return 0;
    UBOOL bOwnerChecked;
    if (HiddenFromView(this, Actor, bOwnerChecked))
        return 0;
    // an attachment to a skeletal mesh bone is drawn with the mesh
    if (!Actor->bCriticalAttachment && Actor->Base && Actor->AttachmentBone != NAME_None && Cast<USkeletalMesh>(Actor->Base->Mesh))
        return 0;
    return 1;
}

// pc (engine 0x103dea20): UViewport::IsWire. a view drawn as wireframe: one of the wire, polygon or zone modes,
// or a level with no bsp, unless the mode is one of the lit or textured ones. the xbox's (0x00070cad) returns 0.
UBOOL ViewportIsWire(UViewport* Viewport)
{
    APlayerController* Actor = Viewport->Actor;
    if (!Actor)
        return 0;
    const INT RendMap = Actor->RendMap;
    if (Actor->XLevel->Model->Nodes.Num() && RendMap != 13 && RendMap != 14 && RendMap != 15 && RendMap != 1)
        return 0;
    switch (RendMap)
    {
    case 0x10: case 0x12: case 0x13: case 0x14: case 0x15: case 0x1a: case 0x1e: case 0x1f: case 0x22: case 0x23:
        return 0;
    default:
        return 1;
    }
}

UBOOL FLevelSceneNode::FilterProjector(AProjector* Projector)
{
    if (!Projector)
        return 1;
    // the viewport's IsWire in both builds (pc engine 0x104a6400, xbox 0x00138b02), not the projector's
    // IsPendingKill
    if (ViewportIsWire(Viewport))
        return 0;
    UBOOL bOwnerChecked;
    return !HiddenFromView(this, Projector, bOwnerChecked);
}

void UCubemapManager::Destroy()
{
    Super::Destroy();
    GCubemapManager = NULL;
}

void UCubemapManager::Reset()
{
    SetFlags(RF_Native);
    Unknown28 |= 1;
    CurrentActor = NULL;
    Unknown30 = 1.f;
    StaticEnvmaps[0] = StaticLoadObject(UTexture::StaticClass(), NULL, TEXT("BumpTex.StaticEnvmaps.StaticDiffuse"), NULL, 0x2002, NULL);
    StaticEnvmaps[1] = StaticLoadObject(UTexture::StaticClass(), NULL, TEXT("BumpTex.StaticEnvmaps.StaticSpecularMatte"), NULL, 0x2002, NULL);
    StaticEnvmaps[2] = StaticLoadObject(UTexture::StaticClass(), NULL, TEXT("BumpTex.StaticEnvmaps.StaticSpecularDull"), NULL, 0x2002, NULL);
    StaticEnvmaps[3] = StaticLoadObject(UTexture::StaticClass(), NULL, TEXT("BumpTex.StaticEnvmaps.StaticSpecularPolished"), NULL, 0x2002, NULL);
    StaticEnvmaps[4] = StaticLoadObject(UTexture::StaticClass(), NULL, TEXT("BumpTex.StaticEnvmaps.StaticSpecularShiny"), NULL, 0x2002, NULL);
}

void UCubemapManager::Release()
{
    GCubemapManager = NULL;
}

void UCubemapManager::SetActor(AActor* Actor, INT Unused)
{
    for (AActor* Top = Actor; Top; Top = Top->Owner)
    {
    }
    CurrentActor = Actor;
}

void UCubemapManager::SetView(const FVector& Location, const FRotator& Rotation)
{
    ViewLocation = Location;
    ViewRotation = Rotation;
}

// the overdraw view's bars: one material for all of them
static UFinalBlend* GetOverdrawBlend()
{
    static FSolidColorTexture Texture(FColor(255, 255, 255, 255)); // 0x0049f134
    static UProxyBitmapMaterial* Proxy = nullptr;                  // 0x0049f14c
    static UFinalBlend* Blend = nullptr;                           // 0x0049f130
    if (!Proxy)
    {
        Proxy = static_cast<UProxyBitmapMaterial*>(UObject::StaticConstructObject(UProxyBitmapMaterial::StaticClass()));
        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&Proxy));
        Proxy->SetTextureInterface(&Texture);
    }
    if (!Blend)
    {
        Blend = static_cast<UFinalBlend*>(UObject::StaticConstructObject(UFinalBlend::StaticClass()));
        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&Blend));
        Blend->ZTest = 0;
        Blend->Material = Proxy;
    }
    return Blend;
}

void FCameraSceneNode::Render(FRenderInterface* RI)
{
    RI->PushState(0x8000000e);
    const UBOOL bOverdraw = Viewport->Actor->RendMap == 8;
    const DWORD Mask = bOverdraw ? 15 : 0;
    if (bOverdraw)
        RI->SetStencilOp(8, 0, 0, 1, 1, 7, Mask);
    // pc (engine 0x104b0240): a wireframe view starts from black, with depth and stencil cleared
    if (ViewportIsWire(Viewport))
        RI->Clear(1, FColor(0, 0, 0, 255), 1, 1.f, 1, 0);
    FLevelSceneNode::Render(RI);
    if (bOverdraw)
    {
        UFinalBlend* Blend = GetOverdrawBlend();
        const FLOAT Step = Viewport->SizeY * 0.0625f;
        const auto DrawBar = [&](INT Index, FColor Fill, FColor Bar) {
            const INT Level = Index + 1;
            RI->SetStencilOp(3, ~Mask | Level, Mask, 1, 1, 1, 0);
            const FLOAT W = Viewport->SizeX;
            {
                FCanvasUtil Canvas(&Viewport->RenderTarget, RI);
                Canvas.DrawTile(0.f, 0.f, W - 32.f, Viewport->SizeY, 0.f, 0.f, 0.f, 0.f, 0.f, Blend, Fill);
            }
            RI->SetStencilOp(8, 0, 0, 1, 1, 1, 0);
            FCanvasUtil Canvas(&Viewport->RenderTarget, RI);
            Canvas.DrawTile(W - 32.f, Index * Step, W, Level * Step, 0.f, 0.f, 0.f, 0.f, 0.f, Blend, Bar);
        };
        for (INT i = 0; i < 4; i++)
        {
            const FColor C(0, 255, static_cast<BYTE>(i << 6), 255);
            DrawBar(i, C, C);
        }
        for (INT i = 4; i < 16; i++)
        {
            const FColor C(0, static_cast<BYTE>((11 - (i - 4)) * 0x15), 255, 255);
            DrawBar(i, C, C);
        }
    }
    ReleaseAgedDynamicVertexBuffers(Viewport);
    Viewport->Canvas->Flush();
    RI->PopState(0);
}

void APlayerController::DrawPlayerNames(FPlayerSceneNode* SceneNode)
{
    UCanvas* Canvas = SceneNode->Viewport->Canvas;
    for (INT i = 0; i < PlayerNameArray.Num(); i++)
    {
        const auto& Entry = PlayerNameArray[i];
        Canvas->DrawColor = Entry.mColor;
        Canvas->CurX = Entry.mXPos;
        Canvas->CurY = Entry.mYPos;
        Canvas->ClippedPrint(Canvas->Font, 1.f, 1.f, 0, *Entry.mInfo);
    }
    PlayerNameArray.Empty();
}

// ---------------------------------------------------------------------------------------------- frame fx

namespace
{
    // 0x0049f180, 0x0049f184 and 0x0049f188. the scene, the work target and the anti aliased scene.
    FAuxRenderTarget* GFrameScene = nullptr;
    FAuxRenderTarget* GFrameWork = nullptr;
    FAuxRenderTarget* GFrameSceneAA = nullptr;
    // 0x0049f18c to 0x0049f1a0. the glow chain, each smaller than the last.
    FAuxRenderTarget* GFrameGlow[6] = {};

    UProxyBitmapMaterial* GFrameSceneProxy = nullptr; // 0x0049f3bc
    UTexMatrix*           GFrameSplitMatrix = nullptr; // 0x0049f3b8
    UTexPanner2D*         GFrameFullPanner = nullptr;  // 0x0049f3b4
    UShader*              GFrameHelmetGlass = nullptr; // 0x0049f3b0
    UProxyBitmapMaterial* GFrameWorkProxy = nullptr;  // 0x0049f3ac

    // the rippling sheet drawn over the frame while distortion is on. a copy of the fluid surface simulation.
    // xbox vtable 0x003dce70.
    class FDistortionGrid
    {
    public:
        struct FVertex
        {
            FVector Position;
            FVector Normal;
            FColor  Color;
            FLOAT   U;
            FLOAT   V;
        };

        BYTE          GridType;
        FLOAT         Spacing;
        INT           SizeX;
        INT           SizeY;
        FLOAT         ZScale;
        FLOAT         Speed;
        FLOAT         Damp;
        FLOAT         DropRate;
        FRange        DropForce;
        FLOAT         UScale;
        FLOAT         UOffset;
        FLOAT         VScale;
        FLOAT         VOffset;
        FLOAT         AlphaCurve;
        FLOAT         AlphaHeight;
        BYTE          AlphaMax;
        FLOAT         Unknown48;
        FLOAT         UpdateRate;
        FColor        Color;
        TArray<FLOAT> Heights[2];
        TArray<BYTE>  Alpha;
        UBOOL         bFlip;
        FVector       Origin;
        FLOAT         Accumulator;
        DWORD         Unknown80;
        FLOAT         WaveSpeed;
        FLOAT         WaveForce;
        FLOAT         WaveRadius;
        FLOAT         WaveAngle;
        FLOAT         Unknown94;

        // 0x001a2f5f
        FDistortionGrid()
        {
            Unknown80 = 0;
            Spacing = 6.451613f;
            Speed = 90.14f;
            Damp = 0.5f;
            DropRate = 60.f;
            ZScale = 1.f;
            UScale = 1.f;
            VScale = 1.f;
            Unknown48 = 1.f;
            DropForce.Min = -0.7f;
            DropForce.Max = 0.7f;
            UpdateRate = 50.f;
            SizeX = 32;
            SizeY = 32;
            Color = FColor(0, 0, 0, 0);
            GridType = 0;
            UOffset = 0.f;
            VOffset = 0.f;
            AlphaCurve = 0.f;
            AlphaHeight = 10.f;
            AlphaMax = 0x80;
            bFlip = 0;
            Accumulator = 0.f;
            WaveSpeed = 62000.f;
            WaveForce = 5000.f;
            WaveRadius = 10.f;
            WaveAngle = 0.f;
            Unknown94 = 0.f;
            Heights[0].AddZeroed(0x400);
            Heights[1].AddZeroed(0x400);
            Alpha.AddZeroed(0x400);
            Origin = FVector(-100.f, -100.f, 0.9f);
        }

        // 0x001a1d32
        void Pling(INT X, INT Y, FLOAT Force)
        {
            if (X > 0 && X <= SizeX - 2 && Y > 0 && Y <= SizeY - 2)
                Heights[bFlip ? 0 : 1][SizeX * Y + X] += Force * (1.f / UpdateRate);
        }

        // 0x001a1e09
        void WorldToGrid(const FVector& P, INT& OutX, INT& OutY) const
        {
            OutX = Clamp(appRound((P.X - Origin.X) / Spacing), 0, SizeX - 1);
            const FLOAT StepY = GridType == 1 ? Spacing * 0.866025f : Spacing;
            OutY = Clamp(appRound((P.Y - Origin.Y) / StepY), 0, SizeY - 1);
        }

        // 0x001a1d8f
        FVector GridToWorld(INT X, INT Y) const
        {
            FLOAT WorldX = X * Spacing + Origin.X;
            FLOAT OffsetY;
            if (GridType == 1)
            {
                if (X & 1)
                    WorldX += Spacing * 0.5f;
                OffsetY = Y * Spacing * 0.866025f;
            }
            else
            {
                OffsetY = Y * Spacing;
            }
            return FVector(WorldX, OffsetY + Origin.Y, Origin.Z);
        }

        // 0x001a2840
        void Wave(const FVector& P, FLOAT Force, FLOAT Radius)
        {
            INT X, Y;
            WorldToGrid(P, X, Y);
            if (Radius <= 0.01f)
            {
                Pling(X, Y, Force);
                return;
            }
            const INT ReachX = appCeil(Radius / Spacing);
            const INT ReachY = appCeil(Radius / (GridType == 1 ? Spacing * 0.866025f : Spacing));
            for (INT GY = Y - ReachY; GY <= Y + ReachY; GY++)
            {
                for (INT GX = X - ReachX; GX <= X + ReachX; GX++)
                {
                    const FVector World = GridToWorld(GX, GY);
                    const FLOAT DX = World.X - P.X;
                    const FLOAT DY = World.Y - P.Y;
                    const FLOAT Left = Radius * Radius - (DY * DY + DX * DX);
                    if (Left > 0.f)
                        Pling(GX, GY, appSqrt(Left) / Radius * Force);
                }
            }
        }

        // 0x001a29ea
        void Simulate(FLOAT Delta)
        {
            for (INT Drops = appRound(DropRate * Delta); Drops > 0; Drops--)
            {
                const INT X = appRand() % (SizeX - 2) + 1;
                const INT Y = appRand() % (SizeY - 2) + 1;
                Pling(X, Y, DropForce.GetRand());
            }

            if (appRand() % 100 > 0x28)
            {
                WaveAngle = static_cast<FLOAT>(WaveSpeed * Delta * 9.5875262e-05 + WaveAngle);
                FLOAT Reach = (SizeX - 1) * Spacing * 0.3f;
                const FLOAT ReachY = (SizeY - 1) * Spacing * (GridType == 1 ? 0.2598075f : 0.3f);
                if (Reach < ReachY)
                    Reach = ReachY;
                Wave(FVector(static_cast<FLOAT>(sin(WaveAngle) * Reach), static_cast<FLOAT>(cos(WaveAngle) * Reach), 0.f), WaveForce, WaveRadius);
            }

            TArray<FLOAT>* Write;
            TArray<FLOAT>* Read;
            if (!bFlip)
            {
                Write = &Heights[0];
                Read = &Heights[1];
                bFlip = 1;
            }
            else
            {
                bFlip = 0;
                Write = &Heights[1];
                Read = &Heights[0];
            }

            const FLOAT Decay = 1.f - Damp * Delta;
            const FLOAT Step = Speed * Delta;
            const FLOAT InvSpacing = 1.f / (Spacing * Spacing);
            const FLOAT StepSquared = Step * Step;
            const auto Finish = [&](INT Index, FLOAT Curve)
            {
                FLOAT& Height = (*Write)[Index];
                Height = (((*Read)[Index] * 2.f + Curve * StepSquared) - Height) * Decay;
                Alpha[Index] = static_cast<BYTE>(Clamp(appRound(Height * AlphaHeight + AlphaCurve * Curve), 0, static_cast<INT>(AlphaMax)));
            };
            for (INT Y = 1; Y < SizeY - 1; Y++)
            {
                for (INT X = 1; X < SizeX - 1; X++)
                {
                    const INT Index = SizeX * Y + X;
                    const INT Above = Index - SizeX;
                    const INT Below = Index + SizeX;
                    const TArray<FLOAT>& H = *Read;
                    FLOAT Curve;
                    if (GridType == 1)
                    {
                        const INT Side = (Y & 1) ? 1 : -1;
                        Curve = ((H[Index - 1] + H[Index + 1] + H[Below + Side] + H[Above + Side] + H[Above] + H[Below]) - H[Index] * 6.f) * InvSpacing;
                    }
                    else
                    {
                        Curve = ((H[Below] + H[Above] + H[Index - 1] + H[Index + 1]) - H[Index] * 4.f) * InvSpacing;
                    }
                    Finish(Index, Curve);
                }
            }
        }

        // 0x001a2f0c
        void Update(FLOAT Delta)
        {
            const FLOAT Step = 1.f / UpdateRate;
            Accumulator += Delta;
            Simulate(Step);
            Accumulator -= Step;
        }

        // 0x001a1eaf
        void FillVertices(FVertex* Out) const
        {
            const TArray<FLOAT>& H = Heights[bFlip ? 1 : 0];
            FColor Edge = Color;
            Edge.A = 0;
            const auto Write = [&](FLOAT X, FLOAT Y, FLOAT Z, const FVector& Normal, FColor C, FLOAT U, FLOAT V)
            {
                Out->Position = FVector(X, Y, Z);
                Out->Normal = Normal;
                Out->Color = C;
                Out->U = U;
                Out->V = V;
                Out++;
            };
            const auto Inner = [&](INT X, INT Y)
            {
                FColor C = Color;
                C.A = Alpha[SizeX * Y + X];
                return C;
            };

            if (GridType == 1)
            {
                const FLOAT Half = Spacing * 0.5f;
                const FLOAT RowStep = Spacing * 0.866025f;
                const FLOAT Last = SizeX - 0.5f;
                const FLOAT InvLast = 1.f / Last;
                const FLOAT Bottom = (SizeY - 1) * RowStep + Origin.Y;
                const FLOAT NormalZ = Spacing * RowStep * 4.f;
                const FVector Up(0.f, 0.f, 1.f);
                for (INT X = 0; X < SizeX; X++)
                    Write(Spacing * X + Origin.X, Origin.Y, Origin.Z, Up, Edge, UScale * X * InvLast + UOffset, VOffset);
                for (INT Y = 1; Y < SizeY - 1; Y++)
                {
                    const FLOAT V = Y * VScale / (SizeY - 1) + VOffset;
                    const FLOAT WorldY = Spacing * Y * 0.866025f + Origin.Y;
                    if (!(Y & 1))
                    {
                        Write(Origin.X, WorldY, Origin.Z, Up, Edge, UOffset, V);
                        for (INT X = 1; X < SizeX - 1; X++)
                        {
                            const INT I = SizeX * Y + X;
                            const FLOAT C0 = H[I];
                            const FLOAT LB = (H[I + SizeX - 1] - C0) * ZScale;
                            const FLOAT RB = (H[I + SizeX] - C0) * ZScale;
                            const FLOAT LT = (H[I - SizeX - 1] - C0) * ZScale;
                            const FLOAT RT = (H[I - SizeX] - C0) * ZScale;
                            const FVector Normal(
                                ((H[I - 1] - C0) * ZScale * RowStep * 2.f - (H[I + 1] - C0) * ZScale * RowStep * 2.f) + LB * RowStep - RB * RowStep + LT * RowStep - RT * RowStep,
                                ((LT - (RB + LB)) + RT) * Spacing * 1.5f, NormalZ);
                            Write(Spacing * X + Origin.X, WorldY, H[I] * ZScale + Origin.Z, Normal, Inner(X, Y), UScale * X * InvLast + UOffset, V);
                        }
                        Write((SizeX - 1) * Spacing + Origin.X, WorldY, Origin.Z, Up, Edge, (SizeX - 1) * UScale * InvLast + UOffset, V);
                    }
                    else
                    {
                        Write(Half + Origin.X, WorldY, Origin.Z, Up, Edge, UScale * InvLast * 0.5f + UOffset, V);
                        for (INT X = 1; X < SizeX - 1; X++)
                        {
                            const INT I = SizeX * Y + X;
                            FLOAT WorldX = Spacing * (X + 0.5f) + Origin.X;
                            WorldX += H[I] - H[I + 1];
                            const FLOAT LocalY = (H[I] - H[I + SizeX]) + WorldY;
                            Write(WorldX, LocalY, Origin.Z, Up, Inner(X, Y), UScale * (X + 0.5f) * InvLast + UOffset, V);
                        }
                        Write(Spacing * Last + Origin.X, WorldY, Origin.Z, Up, Edge, UOffset + UScale, V);
                    }
                }
                const UBOOL bOffset = (SizeY - 1) & 1;
                for (INT X = 0; X < SizeX; X++)
                {
                    const FLOAT XF = X + (bOffset ? 0.5f : 0.f);
                    Write(Spacing * XF + Origin.X, Bottom, Origin.Z, Up, Edge, UScale * XF * InvLast + UOffset, VOffset + VScale);
                }
                return;
            }

            const FLOAT InvX = 1.f / (SizeX - 1.f);
            const FVector Down(0.f, 0.f, -1.f);
            for (INT X = 0; X < SizeX; X++)
                Write(Spacing * X + Origin.X, Origin.Y, Origin.Z, Down, Edge, UScale * InvX * X + UOffset, 1.f - VOffset);
            for (INT Y = 1; Y < SizeY - 1; Y++)
            {
                const FLOAT WorldY = Spacing * Y + Origin.Y;
                const FLOAT V = 1.f - (Y * VScale / (SizeY - 1) + VOffset);
                Write(Origin.X, WorldY, Origin.Z, Down, Edge, UOffset, V);
                for (INT X = 1; X < SizeX - 1; X++)
                {
                    const INT I = SizeX * Y + X;
                    const FLOAT PX = (H[I] - H[I + 1]) * 0.01f + (Spacing * X + Origin.X);
                    const FLOAT PY = (H[I] - H[I + SizeX]) * 0.01f + WorldY;
                    Write(PX, PY, Origin.Z, Down, Inner(X, Y), UScale * InvX * X + UOffset, V);
                }
                Write((SizeX - 1) * Spacing + Origin.X, WorldY, Origin.Z, Down, Edge, UOffset + UScale, V);
            }
            for (INT X = 0; X < SizeX; X++)
                Write(Spacing * X + Origin.X, (SizeY - 1) * Spacing + Origin.Y, Origin.Z, Down, Edge, UScale * InvX * X + UOffset, 1.f - (VOffset + VScale));
        }

        // 0x001a1aca
        void FillIndices(_WORD* Out) const
        {
            for (INT Y = 0; Y < SizeY - 1; Y++)
            {
                for (INT X = 0; X < SizeX - 1; X++)
                {
                    const _WORD A = static_cast<_WORD>(SizeX * Y + X);
                    const _WORD B = static_cast<_WORD>(SizeX * (Y + 1) + X);
                    if (GridType == 1 && !(Y & 1))
                    {
                        *Out++ = A;
                        *Out++ = B;
                        *Out++ = A + 1;
                        *Out++ = B;
                        *Out++ = B + 1;
                        *Out++ = A + 1;
                    }
                    else
                    {
                        *Out++ = A;
                        *Out++ = B + 1;
                        *Out++ = A + 1;
                        *Out++ = A;
                        *Out++ = B;
                        *Out++ = B + 1;
                    }
                }
            }
        }

        // xbox vtable 0x003dfab0
        class FStream : public FVertexStream
        {
        public:
            // 0x001a1cd7
            explicit FStream(const FDistortionGrid* InGrid) : Grid(InGrid)
            {
                CacheId = MakeCacheId(RRT_VertexStream);
                Revision = 0;
            }
            INT GetStride() override { return sizeof(FVertex); }
            INT GetSize() override { return Grid->SizeY * Grid->SizeX * sizeof(FVertex); }
            INT GetComponents(FVertexComponent* Components) override
            {
                Components[0].Type = CT_Float3;
                Components[0].Function = FVF_Position;
                Components[1].Type = CT_Float3;
                Components[1].Function = FVF_Normal;
                Components[2].Type = CT_Color;
                Components[2].Function = FVF_Diffuse;
                Components[3].Type = CT_Float2;
                Components[3].Function = FVF_TexCoord0;
                return 4;
            }
            void GetStreamData(void* Dest) override { Grid->FillVertices(static_cast<FVertex*>(Dest)); }
            const FDistortionGrid* Grid;
        };

        // xbox vtable 0x003dfadc
        class FIndices : public FIndexBuffer
        {
        public:
            // 0x001a27e8
            explicit FIndices(const FDistortionGrid* InGrid) : Grid(InGrid) { CacheId = MakeCacheId(RRT_IndexBuffer); }
            INT GetSize() override { return (Grid->SizeY - 1) * (Grid->SizeX - 1) * 12; }
            void GetContents(void* Data) override { Grid->FillIndices(static_cast<_WORD*>(Data)); }
            INT GetIndexSize() override { return 2; }
            const FDistortionGrid* Grid;
        };

        // 0x001a317b
        void Render(UMaterial* Material, FRenderInterface* RI)
        {
            if (SizeX <= 0 || SizeY <= 0 || !Heights[0].Num())
                return;
            FStream Stream(this);
            FIndices Indices(this);
            RI->PushState(0x8000000e);
            FMatrix Projection = FScaleMatrix(FVector(0.01f, 0.01f, 1.f)) * FTranslationMatrix(FVector(0.f, 0.f, 0.f));
            RI->SetDistanceFog(0, 0.f, 0.f, FColor(0, 0, 0, 255));
            RI->SetTransform(TT_LocalToWorld, FMatrix::Identity);
            RI->SetTransform(TT_WorldToCamera, FMatrix::Identity);
            RI->SetTransform(TT_CameraToScreen, Projection);
            RI->EnableLighting(0, 0, 0, nullptr, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
            RI->SetCullMode(static_cast<ECullMode>(2));
            const INT BaseVertex = RI->SetDynamicStream(VS_FixedFunction, &Stream);
            const INT BaseIndex = RI->SetDynamicIndexBuffer(&Indices, BaseVertex);
            RI->SetMaterial(Material);
            RI->DrawPrimitive(PT_TriangleList, BaseIndex, (SizeY * 2 - 2) * (SizeX - 1), 0, SizeX * SizeY - 1);
            RI->PopState(0);
        }
    };

    // 0x0049f1a4
    FDistortionGrid* GDistortionGrid = nullptr;

    template <class T>
    T* MakeFrameObject(T*& Object)
    {
        if (!Object)
        {
            Object = static_cast<T*>(UObject::StaticConstructObject(T::StaticClass()));
            GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&Object));
        }
        return Object;
    }

    void SetFrameTarget(FRenderInterface* RI, FAuxRenderTarget* Target)
    {
        RI->SetRenderTarget(Target, Target->Unknown10);
    }

    DWORD ColorBits(FColor C)
    {
        return (static_cast<DWORD>(C.A) << 24) | (static_cast<DWORD>(C.R) << 16) | (static_cast<DWORD>(C.G) << 8) | C.B;
    }

    void SetShaderTextureSizes(UHardwareShader* Shader)
    {
        for (INT i = 0; i < 8; i++)
        {
            UMaterial* Texture = Shader->Textures[i];
            if (Texture)
            {
                Shader->VSConstants[i].Value.X = static_cast<UBitmapMaterial*>(Texture)->USize;
                Shader->VSConstants[i].Value.Y = static_cast<UBitmapMaterial*>(Texture)->VSize;
            }
        }
    }

    // 0x00143e3b, pc (engine 0x104122e0): the pc takes the viewport's size, where the xbox took the client's windowed
    // one, which full screen need not have. makes or resizes a target at a fraction of it; true when its contents are new.
    UBOOL UpdateFrameTarget(UFrameFX* FX, FAuxRenderTarget*& Target, UViewport* Viewport, FRenderInterface* RI, FLOAT Scale, UBOOL Flag)
    {
        INT Width = Viewport->SizeX;
        INT Height = Viewport->SizeY;
        if (Scale != 1.f)
        {
            Width = static_cast<INT>(Width * Scale);
            Height = static_cast<INT>(Height * Scale);
        }
        if (!Target)
        {
            Target = new FAuxRenderTarget(Width, Height, 0xd, FX->FSAA > 0, static_cast<BYTE>(Flag));
        }
        else
        {
            if (Target->Width == Width && Target->Height == Height)
                return 0;
            Target->Width = Width;
            Target->Height = Height;
            Target->Revision++;
        }
        RI->PushState(0x8000000e);
        SetFrameTarget(RI, Target);
        RI->Clear(1, FColor(0, 0, 0, 255), 1, 1.f, 1, 0);
        RI->PopState(0);
        return 1;
    }

    // 0x00143796. the part of the shared target a split screen view reads.
    void SetSplitMatrix(UViewport* Viewport, UTexMatrix* Modifier)
    {
        UClient* Client = GEngine->Client;
        const FLOAT W = Client->WindowedViewportX;
        const FLOAT H = Client->WindowedViewportY;
        FMatrix M = FMatrix::Identity;
        M.M[0][0] = W;
        M.M[1][1] = H;
        switch (Viewport->UnknownDC)
        {
        case 2: M.M[1][1] = H * 0.5f; M.M[2][1] = H * 0.5f; M.M[2][2] = 1.f; break;
        case 3: M.M[0][0] = W * 0.5f; M.M[1][1] = H * 0.5f; break;
        case 4: M.M[0][0] = W * 0.5f; M.M[1][1] = H * 0.5f; M.M[2][0] = W * 0.5f; break;
        case 5: M.M[1][1] = H; M.M[2][1] = H * 0.25f; break;
        case 6: M.M[0][0] = W * 0.5f; M.M[1][1] = H * 0.5f; M.M[2][1] = H * 0.5f; M.M[2][2] = 0.f; break;
        case 7: M.M[0][0] = W * 0.5f; M.M[1][1] = H * 0.5f; M.M[2][0] = W * 0.5f; M.M[2][1] = H * 0.5f; M.M[2][2] = 0.f; break;
        case 8: M.M[1][1] = H * 0.5f; M.M[2][2] = 0.f; break;
        case 9: M.M[1][1] = H * 0.5f; M.M[2][0] = W * 0.25f; M.M[2][2] = 0.f; break;
        }
        Modifier->Matrix = M;
    }

    // 0x001436a2
    void BeginFrameScene(FRenderInterface* RI)
    {
        RI->PushState(0x8000000e);
        SetFrameTarget(RI, GFrameScene);
    }

    // 0x001436c9
    void EndFrameScene(FRenderInterface* RI)
    {
        RI->PopState(0);
    }

    // 0x001436d7. the anti aliased frame goes to its own target.
    void ResolveFrameSceneAA(FRenderInterface* RI)
    {
        if (GFrameSceneAA)
            RI->CopyBackBufferToTarget(GFrameSceneAA);
    }

    // 0x001442ef. makes the targets and materials this frame needs.
    void UpdateFrameFX(UFrameFX* FX, UViewport* Viewport, FRenderInterface* RI, AZoneInfo* Zone, INT FSAA)
    {
        UClient* Client = GEngine->Client;
        FX->ViewZone = Zone;
        FX->FSAA = FSAA;
        UBOOL bDistort = !Client->NoDistort;
        const UBOOL bSplit = !(Viewport->UnknownDC == 1 || Viewport->UnknownDC == 0);
        if (bSplit)
            bDistort = 0;

        MakeFrameObject(GFrameSceneProxy);
        const FLOAT Width = Viewport->SizeX;
        const FLOAT Height = Viewport->SizeY;
        if (!GFrameSplitMatrix)
        {
            MakeFrameObject(GFrameSplitMatrix);
            FMatrix M = FMatrix::Identity;
            M.M[0][0] = Width;
            M.M[1][1] = Height;
            GFrameSplitMatrix->Matrix = M;
            GFrameSplitMatrix->TexCoordSource = 0;
            GFrameSplitMatrix->TexCoordCount = 0;
            GFrameSplitMatrix->TexCoordProjected = 0;
            GFrameSplitMatrix->Material = nullptr;
        }
        if (!GFrameFullPanner)
        {
            MakeFrameObject(GFrameFullPanner);
            GFrameFullPanner->SpeedU = 0.f;
            GFrameFullPanner->SpeedV = 0.f;
            GFrameFullPanner->OffsetU = 0.f;
            GFrameFullPanner->OffsetV = 0.f;
            GFrameFullPanner->TexCoordSource = 0;
            GFrameFullPanner->TexCoordCount = 0;
            GFrameFullPanner->TexCoordProjected = 0;
            GFrameFullPanner->SetValidated(0);
            GFrameSplitMatrix->Material = nullptr;
        }
        // port: the viewport's size can change, so these follow it
        if (GFrameFullPanner->ScaleU != Width || GFrameFullPanner->ScaleV != Height)
        {
            GFrameFullPanner->ScaleU = Width;
            GFrameFullPanner->ScaleV = Height;
            GFrameFullPanner->ClampedSizeU = Width;
            GFrameFullPanner->ClampedSizeV = Height;
            GFrameFullPanner->SetValidated(0);
        }
        MakeFrameObject(GFrameHelmetGlass);

        const UBOOL bResized = UpdateFrameTarget(FX, GFrameScene, Viewport, RI, 1.f, 0);
        UpdateFrameTarget(FX, GFrameWork, Viewport, RI, 1.f, 0);
        if (FX->FSAA)
            UpdateFrameTarget(FX, GFrameSceneAA, Viewport, RI, 1.f, 1);

        const BYTE Quality = Client->BloomQuality;
        FLOAT GlowScale = Quality > 1 ? 2.f : 1.f;
        if (Quality || Client->BlurEnabled)
        {
            UpdateFrameTarget(FX, GFrameGlow[0], Viewport, RI, GlowScale * 0.5f, 0);
            UpdateFrameTarget(FX, GFrameGlow[1], Viewport, RI, GlowScale * 0.25f, 0);
            UpdateFrameTarget(FX, GFrameGlow[2], Viewport, RI, GlowScale * 0.125f, 0);
            GlowScale *= 0.0625f;
            UpdateFrameTarget(FX, GFrameGlow[3], Viewport, RI, GlowScale, 0);
            UpdateFrameTarget(FX, GFrameGlow[4], Viewport, RI, GlowScale, 0);
            if (Client->BloomQuality > 1)
                UpdateFrameTarget(FX, GFrameGlow[5], Viewport, RI, GlowScale, 0);
        }

        GFrameSceneProxy->SetTextureInterface(GFrameScene);
        GFrameSplitMatrix->Material = GFrameSceneProxy;
        GFrameFullPanner->Material = GFrameSceneProxy;

        if (bResized && GFrameScene)
        {
            GFrameHelmetGlass = Cast<UShader>(UObject::StaticFindObject(UShader::StaticClass(), ANY_PACKAGE, TEXT("HUDTextures.Helmet.HelmetGlassShader")));
            UHardwareShader* Distortion = Cast<UHardwareShader>(UObject::StaticFindObject(UHardwareShader::StaticClass(), ANY_PACKAGE, TEXT("FrameFX.FBFX.WorldDistortion")));
            if (Distortion)
            {
                MakeFrameObject(GFrameWorkProxy);
                // port: set at each new size, where both builds set it once
                GFrameWorkProxy->USize = GFrameWork->Width;
                GFrameWorkProxy->VSize = GFrameWork->Height;
                GFrameWorkProxy->SetTextureInterface(GFrameWork);
                Distortion->Textures[0] = GFrameWorkProxy;
                Distortion->VSConstants[9].Value.X = GFrameWorkProxy->USize;
                Distortion->VSConstants[9].Value.Y = GFrameWorkProxy->VSize;
            }
        }

        if (GFrameHelmetGlass)
        {
            UMaterial* Modifier = bSplit ? static_cast<UMaterial*>(GFrameSplitMatrix) : static_cast<UMaterial*>(GFrameFullPanner);
            if (GFrameHelmetGlass->Diffuse != Modifier)
            {
                UFinalBlend* Blend = Cast<UFinalBlend>(UObject::StaticFindObject(UFinalBlend::StaticClass(), ANY_PACKAGE, TEXT("HUDTextures.Helmet.HelmetFinalBlend")));
                GFrameHelmetGlass->Diffuse = Modifier;
                GFrameHelmetGlass->Specular = Modifier;
                GFrameHelmetGlass->Opacity = Modifier;
                if (Blend)
                    Blend->AlphaRef = 2.f;
            }
        }

        if (GFrameScene && bSplit)
            SetSplitMatrix(Viewport, GFrameSplitMatrix);

        if (bDistort && !GDistortionGrid)
            GDistortionGrid = new FDistortionGrid;
    }

    // 0x001448fa. one blur pass from Source into Dest.
    void FrameBlurPass(UFrameFX* FX, UViewport* Viewport, FRenderInterface* RI, FAuxRenderTarget* Source, FAuxRenderTarget* Dest)
    {
        static UProxyBitmapMaterial* SourceProxy = nullptr; // 0x0049f55c
        static UVertexColor* FallbackAlpha = nullptr; // 0x0049f48c
        static UShader* Fallback = nullptr; // 0x0049f488

        SetFrameTarget(RI, Dest);
        RI->SetViewport(0, 0, Dest->Width, Dest->Height);
        const BYTE Keep = static_cast<BYTE>(-FX->Blur - 1);
        // both builds fade the tile's alpha from opaque to Keep over the second after LastFrameTime (pc engine
        // 0x10412d80, xbox 0x001448fa); ours used Keep as it is
        FLOAT Fade = 1.f - (Viewport->Actor->Level->TimeSeconds - FX->LastFrameTime);
        if (0.f > Fade)
            Fade = 0.f;
        else if (!(1.f > Fade))
            Fade = 1.f;
        const BYTE TileAlpha = static_cast<BYTE>(static_cast<INT>(static_cast<FLOAT>(Keep) * Fade + (1.f - Fade) * 255.f));
        const FLOAT X1 = Viewport->Unknown88;
        const FLOAT Y1 = Viewport->Unknown8C;
        const FLOAT X2 = Dest->Width + Viewport->Unknown88;
        const FLOAT Y2 = Dest->Height + Viewport->Unknown8C;
        const FLOAT SourceW = Source->Width;
        const FLOAT SourceH = Source->Height;

        MakeFrameObject(SourceProxy);
        SourceProxy->SetTextureInterface(Source);
        SourceProxy->USize = Source->Width;
        SourceProxy->VSize = Source->Height;

        if (!FX->ShaderBlur)
        {
            MakeFrameObject(FallbackAlpha);
            if (!Fallback)
            {
                MakeFrameObject(Fallback);
                Fallback->Diffuse = SourceProxy;
                Fallback->Opacity = FallbackAlpha;
            }
            const FLOAT WorkW = GFrameWork->Width;
            const FLOAT WorkH = GFrameWork->Height;
            static FCanvasUtil Canvas(WorkW, WorkH, RI);
            Canvas.SetupCanvas(WorkW, WorkH, RI);
            Canvas.DrawTile(X1, Y1, X2, Y2, WorkW * 0.f, WorkH * 0.f, WorkW * SourceW, WorkH * SourceH, 0.f, Fallback,
                FColor(255, 255, 255, TileAlpha));
            Canvas.Flush();
            return;
        }

        UHardwareShader* Shader = FX->ShaderBlur;
        for (INT i = 0; i < 4; i++)
            Shader->Textures[i] = SourceProxy;
        Shader->VSConstants[4].Value.X = -1.f;
        Shader->VSConstants[4].Value.Y = -1.f;
        Shader->VSConstants[5].Value.X = 1.f;
        Shader->VSConstants[5].Value.Y = -1.f;
        Shader->VSConstants[6].Value.X = 1.f;
        Shader->VSConstants[6].Value.Y = 1.f;
        Shader->VSConstants[7].Value.X = -1.f;
        Shader->VSConstants[7].Value.Y = 1.f;
        Shader->PSConstants[0].Value.W = Keep * 0.003921569f;
        SetShaderTextureSizes(Shader);

        static FCanvasUtil Canvas(static_cast<FLOAT>(Dest->Width), static_cast<FLOAT>(Dest->Height), RI);
        Canvas.SetupCanvas(static_cast<FLOAT>(Dest->Width), static_cast<FLOAT>(Dest->Height), RI);
        Canvas.DrawTile(X1, Y1, X2, Y2, 0.f, 0.f, SourceW, SourceH, 0.f, Shader, FColor(255, 255, 255, TileAlpha));
        Canvas.Flush();
    }

    // 0x00144dbc. the pass that keeps only the bright parts.
    void FrameGlowPass(UFrameFX* FX, UViewport* Viewport, FRenderInterface* RI, FAuxRenderTarget* Source, FAuxRenderTarget* Dest)
    {
        static UProxyBitmapMaterial* SourceProxy = nullptr; // 0x0049f6fc
        static UVertexColor* FallbackAlpha = nullptr; // 0x0049f62c
        static UShader* Fallback = nullptr; // 0x0049f628

        SetFrameTarget(RI, Dest);
        RI->SetViewport(0, 0, Dest->Width, Dest->Height);
        const FLOAT X1 = Viewport->Unknown88;
        const FLOAT Y1 = Viewport->Unknown8C;
        const FLOAT X2 = Dest->Width + Viewport->Unknown88;
        const FLOAT Y2 = Dest->Height + Viewport->Unknown8C;
        FLOAT U1 = 0.f;
        FLOAT V1 = 0.f;
        FLOAT U2 = Source->Width;
        FLOAT V2 = Source->Height;

        MakeFrameObject(SourceProxy);
        SourceProxy->SetTextureInterface(Source);
        SourceProxy->USize = Source->Width;
        SourceProxy->VSize = Source->Height;

        UHardwareShader* Shader = FX->ShaderGlow;
        if (!Shader)
        {
            const FLOAT WorkW = GFrameWork->Width;
            const FLOAT WorkH = GFrameWork->Height;
            U1 = WorkW * 0.f;
            V1 = WorkH * 0.f;
            U2 = WorkW * Source->Width;
            V2 = WorkH * Source->Height;
            MakeFrameObject(FallbackAlpha);
            if (!Fallback)
            {
                MakeFrameObject(Fallback);
                Fallback->Diffuse = SourceProxy;
                Fallback->Opacity = FallbackAlpha;
            }
            static FCanvasUtil Canvas(WorkW, WorkH, RI);
            Canvas.SetupCanvas(WorkW, WorkH, RI);
            Canvas.DrawTile(X1, Y1, X2, Y2, U1, V1, U2, V2, 0.f, Fallback, FColor(255, 255, 255, 255));
            Canvas.Flush();
            return;
        }

        SetShaderTextureSizes(Shader);
        Shader->Textures[0] = SourceProxy;
        FLOAT Target = GEngine->Client->BloomFilter;
        if (FX->ViewZone && FX->ViewZone->BloomEnable)
            Target = FX->ViewZone->BloomFilter;
        if (FX->VisionMode && FX->VisionMode->BloomOveride)
            Target = FX->VisionMode->BloomOverideFilter * 0.003921569f;
        if (FX->CurrentBloomFilter != Target)
        {
            FX->CurrentBloomFilter += (Target - FX->CurrentBloomFilter) * GUnknown462114;
            if (Abs(FX->CurrentBloomFilter - Target) < 1.f)
                FX->CurrentBloomFilter = Target;
        }
        FLOAT Filter = FX->CurrentBloomFilter;
        if (APlayerController* Player = Cast<APlayerController>(Viewport->Actor))
            Filter = Max(Filter - Player->Bloom, 0.f);
        Filter *= 0.003921569f;
        Shader->PSConstants[1].Value.X = Filter;
        Shader->PSConstants[1].Value.Y = Filter;
        Shader->PSConstants[1].Value.Z = Filter;

        static FCanvasUtil Canvas(static_cast<FLOAT>(Dest->Width), static_cast<FLOAT>(Dest->Height), RI);
        Canvas.SetupCanvas(static_cast<FLOAT>(Dest->Width), static_cast<FLOAT>(Dest->Height), RI);
        Canvas.DrawTile(X1, Y1, X2, Y2, U1, V1, U2, V2, 0.f, Shader, FColor(255, 255, 255, 255));
        Canvas.Flush();
    }

    // 0x00146514. walks the scene down the glow chain.
    void MipFrameFX(UFrameFX* FX, UViewport* Viewport, FRenderInterface* RI)
    {
        RI->PushState(0x8000000e);
        FAuxRenderTarget* Source = (FX->FSAA && GFrameSceneAA) ? GFrameSceneAA : GFrameScene;
        FX->BloomEnabled = 0;
        FX->BlurMip = 0xff;
        UClient* Client = GEngine->Client;
        UVisionMode* Mode = FX->VisionMode;
        if (Mode && (Client->BlurEnabled || Client->BloomQuality))
        {
            INT Bloom = Client->Bloom;
            if (FX->ViewZone && FX->ViewZone->BloomEnable)
                Bloom = FX->ViewZone->Bloom;
            if (Mode->BloomOveride)
                Bloom = Mode->BloomOverideValue;
            if (Bloom)
            {
                FX->BloomEnabled = 1;
                const BYTE Quality = Client->BloomQuality;
                INT Passes = Quality + 3;
                UBOOL bExtract = Mode->ExtractGlow;
                if (!Quality)
                {
                    Passes = 1;
                    bExtract = 0;
                }
                FrameBlurPass(FX, Viewport, RI, Source, GFrameGlow[0]);
                for (INT i = 0; i < Passes; i++)
                {
                    if (bExtract && i == Mode->BlurPasses)
                        FrameGlowPass(FX, Viewport, RI, GFrameGlow[i], GFrameGlow[i + 1]);
                    else
                        FrameBlurPass(FX, Viewport, RI, GFrameGlow[i], GFrameGlow[i + 1]);
                }
                FX->BlurMip = static_cast<BYTE>(Passes - 1);
            }
        }
        RI->PopState(0);
    }

    // 0x0014526c. accumulates the scene into the work target for this frame.
    void AccumulateFrameFX(UFrameFX* FX, UViewport* Viewport, FRenderInterface* RI)
    {
        static UProxyBitmapMaterial* LastProxy = nullptr; // 0x0049f7d8
        static UProxyBitmapMaterial* BlurProxy = nullptr; // 0x0049f7d4
        static UVertexColor* Alpha = nullptr; // 0x0049f7d0
        static UShader* Fallback = nullptr; // 0x0049f7cc

        RI->PushState(0x8000000e);
        SetFrameTarget(RI, GFrameWork);
        FAuxRenderTarget* Scene = (FX->FSAA && GFrameSceneAA) ? GFrameSceneAA : GFrameScene;
        const INT SceneW = Scene->Width;
        const INT SceneH = Scene->Height;
        const INT WorkW = GFrameWork->Width;
        const INT WorkH = GFrameWork->Height;
        RI->SetViewport(0, 0, SceneW, SceneH);

        BYTE Keep = static_cast<BYTE>(-FX->Blur - 1);
        if (APlayerController* Player = Cast<APlayerController>(Viewport->Actor))
            Keep = static_cast<BYTE>(Keep - Player->Blur);
        if (FX->VisionMode && FX->VisionMode->MotionBlur)
            Keep = static_cast<BYTE>(Keep - FX->VisionMode->MotionBlur);
        // both builds fade the canvas tile's alpha from opaque to Keep over the second after LastFrameTime (pc
        // engine 0x10413690, xbox 0x0014526c); ours used Keep as it is
        FLOAT Fade = 1.f - (Viewport->Actor->Level->TimeSeconds - FX->LastFrameTime);
        if (0.f > Fade)
            Fade = 0.f;
        else if (!(1.f > Fade))
            Fade = 1.f;
        const BYTE TileAlpha = static_cast<BYTE>(static_cast<INT>(static_cast<FLOAT>(Keep) * Fade + (1.f - Fade) * 255.f));

        const FLOAT X1 = Viewport->Unknown88;
        const FLOAT Y1 = Viewport->Unknown8C;
        const FLOAT X2 = Viewport->Unknown88 + WorkW;
        const FLOAT Y2 = Viewport->Unknown8C + WorkH;
        FLOAT U1 = 0.f;
        FLOAT V1 = 0.f;
        FLOAT U2 = SceneW;
        FLOAT V2 = SceneH;

        MakeFrameObject(LastProxy);
        LastProxy->SetTextureInterface(Scene);
        LastProxy->USize = WorkW;
        LastProxy->VSize = WorkH;
        MakeFrameObject(BlurProxy);

        UClient* Client = GEngine->Client;
        INT BlurIndex = FX->BlurMip;
        if (FX->VisionMode)
            BlurIndex = FX->VisionMode->BlurPasses;
        if (!Client->BlurEnabled && !Client->BloomQuality)
            BlurIndex = 0;
        FAuxRenderTarget* BlurSource = (BlurIndex < 1 || FX->BlurMip == 0xff) ? Scene : GFrameGlow[BlurIndex - 1];
        BlurProxy->SetTextureInterface(BlurSource);
        BlurProxy->USize = BlurSource->Width;
        BlurProxy->VSize = BlurSource->Height;

        MakeFrameObject(Alpha);
        if (!Fallback)
        {
            MakeFrameObject(Fallback);
            Fallback->Diffuse = LastProxy;
            Fallback->Opacity = Alpha;
        }

        UMaterial* Material = nullptr;
        if (UVisionMode* Mode = FX->VisionMode)
        {
            UHardwareShader* Shader = Mode->VisionShader;
            UVisionModeDistort* Distort = Cast<UVisionModeDistort>(Mode);
            if (Distort)
            {
                if (!GEngine->GRenDev->Unknown60 && Distort->AltVisionShader)
                    Shader = Distort->AltVisionShader;
            }
            else if (UVisionModeScavDrill* Drill = Cast<UVisionModeScavDrill>(Mode))
            {
                if (!GEngine->GRenDev->Unknown60 && Drill->AltVisionShader)
                    Shader = Drill->AltVisionShader;
            }
            if (Shader)
            {
                Shader->VSConstants[18].Value.X = LastProxy->USize;
                Shader->VSConstants[18].Value.Y = LastProxy->VSize;
                Shader->VSConstants[19].Value.X = BlurProxy->USize;
                Shader->VSConstants[19].Value.Y = BlurProxy->VSize;
                Shader->VSConstants[0].Value = FPlane(FX->VisionModeFade, FX->VisionModeFade, FX->VisionModeFade, FX->VisionModeFade);
                Shader->PSConstants[0].Value = FPlane(FX->VisionModeFade, FX->VisionModeFade, FX->VisionModeFade, FX->VisionModeFade);
                Shader->VSConstants[1].Value.X = WorkW * 0.0078125f;
                Shader->VSConstants[1].Value.Y = WorkH * 0.0078125f;

                INT Alpha255 = 0;
                if (Viewport->Actor->myHUD)
                    Alpha255 = Clamp(Viewport->Actor->myHUD->StaticAlpha, 0, 255);
                if (Mode->Noise)
                    Alpha255 = Clamp(Alpha255 + Mode->Noise, 0, 255);
                const FLOAT NoiseValue = Alpha255 * 0.003921569f;
                Shader->PSConstants[1].Value.X = NoiseValue;
                Shader->PSConstants[1].Value.Y = NoiseValue;
                Shader->PSConstants[1].Value.Z = NoiseValue;
                Shader->PSConstants[1].Value.W = Keep * 0.003921569f;

                UHardwareShader* Result = Mode->GetVisionShader(Viewport, LastProxy, BlurProxy, WorkW, WorkH, FX->VisionModeFade);
                if (Result)
                    Result->AlphaBlending = !(Result->PSConstants[1].Value.W >= 1.f || !Client->BlurEnabled);
                Material = Result;
            }
        }
        if (!Material)
            Material = Fallback;

        if (!Cast<UHardwareShader>(Material))
        {
            V2 = static_cast<FLOAT>(SceneH) * Y2;
            U1 = static_cast<FLOAT>(SceneW) * X1;
            V1 = static_cast<FLOAT>(SceneH) * Y1;
            U2 = static_cast<FLOAT>(SceneW) * X2;
        }

        const FLOAT MaterialW = Material->MaterialUSize();
        const FLOAT MaterialH = Material->MaterialVSize();
        if (Material->MaterialUSize() != WorkW || Material->MaterialVSize() != WorkH)
        {
            U1 = (MaterialW * U1) / WorkW;
            V1 = (MaterialH * Y1) / WorkH;
            U2 = (MaterialW * X2) / WorkW;
            V2 = (MaterialH * Y2) / WorkH;
        }

        if (!Client->NoDistort && GDistortionGrid && Cast<UHardwareShader>(Material))
        {
            GDistortionGrid->Origin.Z = 0.f;
            GDistortionGrid->Update(GUnknown462114);
            GDistortionGrid->Render(Material, RI);
        }
        else
        {
            static FCanvasUtil Canvas(static_cast<FLOAT>(WorkW), static_cast<FLOAT>(WorkH), RI);
            Canvas.SetupCanvas(static_cast<FLOAT>(WorkW), static_cast<FLOAT>(WorkH), RI);
            Canvas.DrawTile(X1, Y1, X2, Y2, U1, V1, U2, V2, 0.f, Material, FColor(255, 255, 255, TileAlpha));
            Canvas.Flush();
        }

        FX->LastFrameTime = Viewport->Actor->Level->TimeSeconds;
        RI->PopState(0);
    }

    // 0x001459f5. draws the work target to the screen.
    void PresentFrameFX(UFrameFX* FX, UViewport* Viewport, FRenderInterface* RI)
    {
        static UProxyBitmapMaterial* WorkProxy = nullptr; // 0x0049f8b0
        static UProxyBitmapMaterial* GlowProxy = nullptr; // 0x0049f8ac

        APlayerController* Player = Cast<APlayerController>(Viewport->Actor);
        DWORD Add = 0;
        DWORD Multiply = 0xffffffff;
        if (Viewport->Actor->myHUD)
        {
            Add = ColorBits(Player->ColorAdd);
            Multiply = ColorBits(Player->ColorMultiply);
        }

        MakeFrameObject(WorkProxy);
        WorkProxy->SetTextureInterface(GFrameWork);
        MakeFrameObject(GlowProxy);
        FAuxRenderTarget* Glow = FX->BlurMip == 0xff ? GFrameWork : GFrameGlow[FX->BlurMip];
        GlowProxy->SetTextureInterface(Glow);
        GlowProxy->USize = Glow->Width;
        GlowProxy->VSize = Glow->Height;
        WorkProxy->USize = GFrameWork->Width;
        WorkProxy->VSize = GFrameWork->Height;

        FLOAT U1 = 0.f;
        FLOAT V1 = 0.f;
        FLOAT U2 = GFrameWork->Width;
        FLOAT V2 = GFrameWork->Height;
        UMaterial* Material = WorkProxy;
        if (UHardwareShader* Shader = FX->ShaderDraw)
        {
            Shader->Textures[0] = WorkProxy;
            Shader->Textures[1] = GlowProxy;
            FLOAT Target = GEngine->Client->Bloom;
            if (FX->ViewZone && FX->ViewZone->BloomEnable)
                Target = FX->ViewZone->Bloom;
            if (FX->CurrentBloom != Target)
                FX->CurrentBloom += (Target - FX->CurrentBloom) * GUnknown462114;
            FLOAT Bloom = FX->CurrentBloom;
            if (FX->VisionMode && FX->VisionMode->BloomOveride)
                Bloom = FX->VisionMode->BloomOverideValue;
            Bloom *= 0.003921569f;
            if (!GEngine->Client->BloomQuality)
                Bloom = 0.f;
            Shader->PSConstants[0].Value.X = Bloom;
            Shader->PSConstants[0].Value.Y = Bloom;
            Shader->PSConstants[0].Value.Z = Bloom;
            Shader->PSConstants[0].Value.W = Bloom;
            const FLOAT Scale = 0.003921569f;
            Shader->PSConstants[1].Value.X = ((Multiply >> 16) & 0xff) * Scale;
            Shader->PSConstants[1].Value.Y = ((Multiply >> 8) & 0xff) * Scale;
            Shader->PSConstants[1].Value.Z = (Multiply & 0xff) * Scale;
            Shader->PSConstants[1].Value.W = (Multiply >> 24) * Scale;
            Shader->PSConstants[2].Value.X = ((Add >> 16) & 0xff) * Scale;
            Shader->PSConstants[2].Value.Y = ((Add >> 8) & 0xff) * Scale;
            Shader->PSConstants[2].Value.Z = (Add & 0xff) * Scale;
            Shader->PSConstants[2].Value.W = (Add >> 24) * Scale;
            SetShaderTextureSizes(Shader);
            Material = Shader;
        }
        else
        {
            U1 = U2 * 0.f;
            V1 = V2 * 0.f;
            U2 = U2 * U2;
            V2 = V2 * V2;
        }

        static FCanvasUtil Canvas(&Viewport->RenderTarget, RI);
        Canvas.SetupCanvas(&Viewport->RenderTarget, RI);
        Canvas.DrawTile_TriHack(static_cast<FLOAT>(-Viewport->SizeX), 0.f, static_cast<FLOAT>(Viewport->SizeX),
            static_cast<FLOAT>(Viewport->SizeY * 2), U1 - (U2 - U1), V1, U2, (V2 - V1) + V2, 0.f, Material,
            FColor(static_cast<BYTE>(Multiply), static_cast<BYTE>(Multiply >> 8), static_cast<BYTE>(Multiply >> 16), static_cast<BYTE>(Multiply >> 24)));
        Canvas.Flush();
    }

    // 0x00141d7f. the overdraw legend, one bar per stencil count.
    void DrawOverdrawLegend(UViewport* Viewport, FRenderInterface* RI)
    {
        static UProxyBitmapMaterial* White = nullptr; // 0x0049f16c
        static UFinalBlend* Blend = nullptr; // 0x0049f150
        if (!White)
        {
            MakeFrameObject(White);
            static FSolidColorTexture WhiteTexture(FColor(255, 255, 255, 255));
            White->SetTextureInterface(&WhiteTexture);
        }
        if (!Blend)
        {
            MakeFrameObject(Blend);
            Blend->ZTest = 0;
            Blend->Material = White;
        }

        const FLOAT Step = Viewport->SizeY * 0.0625f;
        const auto DrawBar = [&](FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, FColor Color)
        {
            FCanvasUtil Canvas(&Viewport->RenderTarget, RI);
            Canvas.DrawTile(X1, Y1, X2, Y2, 0.f, 0.f, 0.f, 0.f, 0.f, Blend, Color);
        };
        const auto Band = [&](DWORD Count, FColor Color)
        {
            RI->SetStencilOp(3, Count, 0xf, 1, 1, 1, 0);
            DrawBar(0.f, 0.f, static_cast<FLOAT>(Viewport->SizeX - 0x20), static_cast<FLOAT>(Viewport->SizeY), Color);
            RI->SetStencilOp(8, 0, 0, 1, 1, 1, 0);
            DrawBar(static_cast<FLOAT>(Viewport->SizeX - 0x20), (Count - 1) * Step, static_cast<FLOAT>(Viewport->SizeX), Count * Step, Color);
        };
        for (DWORD i = 0; i < 4; i++)
            Band(i + 1, FColor(0, 0xff, static_cast<BYTE>(i << 6), 0xff));
        for (DWORD i = 4; i < 16; i++)
            Band(i + 1, FColor(0, static_cast<BYTE>((11 - (i - 4)) * 0x15), 0xff, 0xff));
    }
}

// ---------------------------------------------------------------------------------------------- helmet

namespace
{
    void SetPannerOffsetU(UTexPanner2D* Panner, FLOAT Value)
    {
        if (Panner && Panner->OffsetU != Value)
        {
            Panner->OffsetU = Value;
            Panner->CachedType = 0x40000000;
        }
    }

    // 0x000cd620. keeps the weapon's ammo counter textures up to date.
    void UpdateHelmetAmmo(UHelmet* Helmet, UViewport* Viewport)
    {
        AHUD* HUD = Viewport->Actor->myHUD;
        if (!HUD || !HUD->PlayerOwner->Pawn)
            return;
        APawn* Pawn = HUD->PlayerOwner->Pawn;
        AWeapon* Weapon = Pawn->Weapon;
        if (!Weapon || !Weapon->AmmoType)
            return;
        AAmmunition* Ammo = Weapon->AmmoType;

        INT Whole = 0;
        INT Count = Ammo->AmmoAmount;
        INT Current;
        INT Maximum;
        FLOAT Fill;
        if (!Ammo->bIsRecharge)
        {
            Current = Weapon->ReloadCount;
            Maximum = static_cast<AWeapon*>(Weapon->GetClass()->GetDefaultObject())->ReloadCount;
            if (Maximum == 0)
            {
                Whole = 1;
                Fill = 1.f;
            }
            else
            {
                // both builds count the clips left, rounded: the ammo less the shots fired from this clip (unless it is
                // empty or the weapon is index 2), plus half a clip, over the clip size, in x87
                INT Left = Count;
                if (Left > 0 && Weapon->WeaponIndex != 2)
                    Left += 1 - Current;
                Whole = static_cast<INT>((Maximum * 0.5 + Left) / Maximum);
                Fill = 1.f - static_cast<FLOAT>(Current) / static_cast<FLOAT>(Maximum);
            }
        }
        else
        {
            const FLOAT Charge = Weapon->AmmoType->Charge;
            const FLOAT MaxAmmo = Weapon->AmmoType->MaxAmmo;
            Current = static_cast<INT>(Charge);
            Maximum = static_cast<INT>(MaxAmmo);
            Fill = 1.f - Charge / MaxAmmo;
        }

        const FLOAT Time = Viewport->Actor->Level->TimeSeconds;
        if (Helmet->LastWeapon != Pawn->Weapon)
        {
            if (Helmet->LastLastWeapon != Pawn->Weapon)
                Helmet->TimeWeaponChanged = Time;
            Helmet->LastLastWeapon = Helmet->LastWeapon;
            Helmet->LastWeapon = Pawn->Weapon;
        }

        const FLOAT Since = Time - Helmet->TimeWeaponChanged - 0.5f;
        FLOAT Spin = 1.f;
        if (Since > 0.f)
        {
            Spin = Fill;
            if (Since < Helmet->AmmoSpinupTime && Helmet->AmmoSpinupTime > 0.f)
            {
                if (!Weapon->AmmoType->bIsRecharge)
                {
                    if (Maximum > 0)
                        Spin = 1.f - static_cast<FLOAT>(static_cast<INT>(Current * (Since / Helmet->AmmoSpinupTime))) / Maximum;
                }
                else
                {
                    Spin = 1.f - (Weapon->AmmoType->Charge / Weapon->AmmoType->MaxAmmo) * (Since / Helmet->AmmoSpinupTime);
                }
            }
        }

        if (Weapon->WeaponIndex == 8 && Weapon->Charge > 0.f)
            Count = static_cast<INT>(Count - Weapon->Charge * 3.f);

        // 2/11 and 1/11 as floats, as both builds have them
        const FLOAT DigitBase = 0.181818187f;
        const FLOAT DigitStep = 0.0909090936f;
        Ammo = Weapon->AmmoType;
        SetPannerOffsetU(Ammo->PannerDigit1, (Count % 10) * DigitStep + DigitBase);
        SetPannerOffsetU(Ammo->PannerDigit10, ((Count / 10) % 10) * DigitStep + DigitBase);
        SetPannerOffsetU(Ammo->PannerDigit100, (Count / 100) * DigitStep + DigitBase);
        // pc (engine 0x1042a910): an offset of 0 is set as 0.000001 instead. the xbox's (0x000cd620) sets 0.
        FLOAT ChargeOffset = Spin * -0.5f;
        if (ChargeOffset == 0.f)
            ChargeOffset = 0.000001f;
        SetPannerOffsetU(Ammo->PannerCharge, ChargeOffset);

        UTexPanner2D* Clip = Ammo->PannerClip;
        if (Ammo->bIsRecharge || !Clip)
            return;
        if (Weapon->WeaponIndex == 10)
        {
            if (Weapon->NextShotTime <= Time)
                Clip->OffsetV = 0.f;
            else
                Clip->OffsetV = static_cast<FLOAT>(appSRand() * 0.0625 + 0.5);
        }
        else if (Weapon->WeaponIndex == 8)
        {
            Clip->OffsetU = (1.f - Weapon->Charge) * 0.5f;
        }
        else if (!Ammo->DigitalClipDisplay)
        {
            const INT Reload = static_cast<AWeapon*>(Weapon->GetClass()->GetDefaultObject())->ReloadCount;
            if (!Reload)
                return;
            SetPannerOffsetU(Clip, (1.f / (static_cast<AAmmunition*>(Ammo->GetClass()->GetDefaultObject())->AmmoAmount / Reload + 1)) * (Whole + 1.f));
        }
        else
        {
            SetPannerOffsetU(Clip, Whole * DigitStep + DigitBase);
        }
    }

    // 0x000cc02c. picks the vision mode for this frame and its fade.
    void UpdateHelmetVision(UHelmet* Helmet, UViewport* Viewport)
    {
        APlayerController* Player = Viewport->Actor;
        AHUD* HUD = Player->myHUD;
        UFrameFX* FX = Helmet->FrameFX;
        FLOAT Fade = 1.f;
        if (Player->bBehindView || !HUD)
        {
            FX->VisionMode = FX->DefaultVisionMode;
            FX->VisionModeFade = Fade;
            return;
        }

        APlayerController* Owner = HUD->PlayerOwner;
        APawn* Pawn = Owner->Pawn;
        if (!Pawn)
        {
            FX->VisionMode = FX->DefaultVisionMode;
            FX->VisionModeFade = Fade;
            return;
        }
        if (!FX)
            return;

        UBOOL bFade = 1;
        UVisionMode* Mode = nullptr;
        if (Pawn->IsIncapacitated())
            Mode = Pawn->VisionPawnIncap;
        if (HUD->bScavangerHead)
            Mode = Pawn->VisionPawnScavDrill;
        if (!Mode && Pawn->Weapon)
        {
            AWeapon* Weapon = Pawn->Weapon;
            if (!Weapon->VisionWeaponZoom || 85.f <= Owner->FovAngle)
            {
                Mode = Weapon->VisionWeapon;
            }
            else
            {
                const FLOAT Zoomed = Weapon->ZoomFOVs[Weapon->CurrentZoomFOVIndex];
                Mode = Weapon->VisionWeaponZoom;
                Fade = 1.f - (Owner->FovAngle - Zoomed) / (85.f - Zoomed);
                bFade = 0;
            }
            if (Mode && Pawn->CurrentUserVisionMode == 2)
                Owner->PlayerSpotLight->LightBrightness = 1.f;
        }

        const INT UserMode = Pawn->CurrentUserVisionMode;
        if (UserMode > 1 && (!Mode || Mode == Pawn->VisionPawnScavDrill))
            Mode = Pawn->VisionPawnUser[UserMode];
        if (!Mode)
        {
            AZoneInfo* Zone = FX->ViewZone;
            if (Zone)
                Mode = Zone->ZoneVisionMode;
            if (!Mode && UserMode == 0)
                Mode = Pawn->VisionPawnUser[0];
        }
        if (UserMode == 1)
            Helmet->bInTacticalVisionMode = 1;
        if (!Mode)
            Mode = FX->DefaultVisionMode;

        if (bFade)
        {
            if (!Helmet->bFadeOut)
            {
                if (Mode == Helmet->LastVisionMode)
                {
                    Helmet->TimeSinceVisionChange += GUnknown462114;
                    if (0.f < Mode->FadeInTime)
                        Fade = Helmet->TimeSinceVisionChange / Mode->FadeInTime;
                    if (1.f < Fade)
                        Fade = 1.f;
                }
                else
                {
                    if (!Helmet->LastVisionMode || Helmet->LastVisionMode->FadeOutTime <= 0.f || GUnknown462110 <= 1.f)
                    {
                        Fade = 0.f;
                        Helmet->LastVisionMode = Mode;
                    }
                    else
                    {
                        Helmet->bFadeOut = 1;
                        Fade = 1.f;
                        Mode = Helmet->LastVisionMode;
                    }
                    Helmet->TimeSinceVisionChange = 0.f;
                }
            }
            else
            {
                Helmet->TimeSinceVisionChange += GUnknown462114;
                FLOAT Out = Helmet->LastVisionMode->FadeOutTime;
                Out = (Out <= 0.f || Mode == Pawn->VisionPawnUser[2]) ? 1.f : Helmet->TimeSinceVisionChange / Out;
                UVisionMode* Drawn = Helmet->LastVisionMode;
                if (1.f <= Out)
                {
                    Helmet->LastVisionMode = Mode;
                    Helmet->TimeSinceVisionChange = 0.f;
                    Helmet->bFadeOut = 0;
                    Drawn = Mode;
                    Out = 0.f < Mode->FadeInTime ? 0.f : 1.f;
                }
                Fade = 1.f - Out;
                Mode = Drawn;
            }
        }
        FX->VisionMode = Mode;
        FX->VisionModeFade = Fade;
    }
}

namespace
{
    template <class T>
    T CallScript(UObject* Object, const TCHAR* Name)
    {
        T Result = T();
        Object->ProcessEvent(Object->FindFunctionChecked(FName(Name, FNAME_Intrinsic)), &Result);
        return Result;
    }

    FColor ArgbColor(DWORD Bits)
    {
        return FColor(static_cast<BYTE>(Bits), static_cast<BYTE>(Bits >> 8), static_cast<BYTE>(Bits >> 16), static_cast<BYTE>(Bits >> 24));
    }

    // 0x000cacef
    void HelmetStopSound(AHUD* HUD, USound* Sound, FLOAT FadeTime)
    {
        if (GEngine->Audio)
            GEngine->Audio->StopSound(HUD, Sound, FadeTime);
    }

    // 0x000cacb2
    void HelmetPlaySound(AHUD* HUD, USound* Sound, DWORD Flags)
    {
        if (GEngine->Audio)
            GEngine->Audio->PlayUSound(HUD, Sound, FVector(0.f, 0.f, 0.f), Flags | 0x100, -1.f, 0, 0.f);
    }

    // 0x000cb817
    void SetSquadCommandPrompt(UHelmet* Helmet, UBOOL bShow)
    {
        if (!Helmet->bShowSquadCommandPrompt)
        {
            Helmet->SelectedSquadCommand = -1;
            Helmet->ElapsedSquadCommandPromptTime = 0.f;
            Helmet->ElapsedSelectedSquadCommandTime = 0.f;
        }
        Helmet->bShowSquadCommandPrompt = bShow;
    }

    // 0x000cb70f. the uvs of a 40 pixel icon cell, counted from the far corner of the sheet.
    UBOOL GetIconUVs(ASquadMarker* Marker, UMaterial* Sheet, FLOAT& U1, FLOAT& V1, FLOAT& U2, FLOAT& V2, INT CellX, INT CellY)
    {
        if (!Sheet)
            return 0;
        const INT Width = Sheet->MaterialUSize();
        const INT Height = Sheet->MaterialVSize();
        if (Marker)
        {
            CellX = Marker->HUDIconX;
            CellY = Marker->HUDIconY;
        }
        else if (CellX < 0 || CellY < 0)
        {
            return 0;
        }
        const FLOAT InvW = 1.f / Width;
        const FLOAT InvH = 1.f / Height;
        U1 = (2 - CellX) * 40 * InvW;
        V1 = (9 - CellY) * 40 * InvH;
        U2 = (3 - CellX) * 40 * InvW;
        V2 = (10 - CellY) * 40 * InvH;
        return 1;
    }

    // 0x000cad13. a ring of twelve segments, the first Fraction of them lit.
    void DrawProgressRing(UHelmet* Helmet, FCanvasUtil* Canvas, INT X, INT Y, FColor Back, FColor Fill, FLOAT Fraction, FLOAT Scale)
    {
        UBitmapMaterial* Ring = static_cast<UBitmapMaterial*>(Helmet->EventTimer);
        Canvas->SetIconColor(Back);
        const FLOAT CX = X;
        const FLOAT CY = Y;
        Canvas->DrawRotatedIcon(0.f, Ring, CX, CY, 0.f, 0.f, 0.f, 0.f, 1.f, 1.f, Scale, Scale);
        Canvas->SetIconColor(Fill);
        const FLOAT W = Ring->USize * 0.25f * Scale;
        const FLOAT H = Ring->VSize * 0.25f * Scale;
        const FLOAT HW = W * 0.5f;
        const FLOAT HH = H * 0.5f;
        if (Fraction >= 1.f)
        {
            Canvas->DrawRotatedIcon(0.f, Ring, CX, CY, 0.f, 0.f, 0.f, 0.f, 1.f, 1.f, Scale, Scale);
            return;
        }
        struct FSegment { FLOAT Limit, X, Y, U1, V1, U2, V2; };
        // the limits are twelfths as floats, as both builds have them
        const FSegment Segments[] =
        {
            { 0.0833333358f, CX - HW, CY - HH * 3.f, 0.25f, 0.f, 0.5f, 0.25f },
            { 0.166666672f, CX - HW * 3.f, CY - HH * 3.f, 0.f, 0.f, 0.25f, 0.25f },
            { 0.166666672f, CX - HW, CY - HH, 0.25f, 0.25f, 0.5f, 0.5f },
            { 0.25f, CX - HW * 3.f, CY - HH, 0.f, 0.25f, 0.25f, 0.5f },
            { 0.333333343f, CX - HW * 3.f, CY + HH, 0.f, 0.5f, 0.25f, 0.75f },
            { 0.416666687f, CX - HW * 3.f, HH * 3.f + CY, 0.f, 0.75f, 0.25f, 1.f },
            { 0.416666687f, CX - HW, CY + HH, 0.25f, 0.5f, 0.5f, 0.75f },
            { 0.5f, CX - HW, HH * 3.f + CY, 0.25f, 0.75f, 0.5f, 1.f },
            { 0.583333373f, CX + HW, HH * 3.f + CY, 0.5f, 0.75f, 0.75f, 1.f },
            { 0.666666687f, HW * 3.f + CX, HH * 3.f + CY, 0.75f, 0.75f, 1.f, 1.f },
            { 0.666666687f, CX + HW, CY + HH, 0.5f, 0.5f, 0.75f, 0.75f },
            { 0.75f, HW * 3.f + CX, CY + HH, 0.75f, 0.5f, 1.f, 0.75f },
            { 0.833333373f, HW * 3.f + CX, CY - HH, 0.75f, 0.25f, 1.f, 0.5f },
            { 0.916666687f, HW * 3.f + CX, CY - HH * 3.f, 0.75f, 0.f, 1.f, 0.25f },
            { 0.916666687f, CX + HW, CY - HH, 0.5f, 0.25f, 0.75f, 0.5f },
            { 1.f, CX + HW, CY - HH * 3.f, 0.5f, 0.f, 0.75f, 0.25f },
        };
        for (const FSegment& S : Segments)
            if (S.Limit <= Fraction)
                Canvas->DrawRotatedIcon(0.f, Ring, S.X, S.Y, W, H, S.U1, S.V1, S.U2, S.V2, 1.f, 1.f);
    }

    // 0x000cd395. the bowcaster's charge bar.
    void DrawBowcasterCharge(UHelmet* Helmet, FCanvasUtil* Canvas, AWeapon* Weapon)
    {
        UBitmapMaterial* Bar = static_cast<UBitmapMaterial*>(Helmet->TexBowcasterRecharge);
        const FLOAT MaxU = 42.f / Bar->USize;
        FLOAT MaxV = 215.f / Bar->VSize;
        const FColor Back(0x50, 0x73, 0x28, 0xe6);
        const FColor Fill(0xa0, 0xff, 0x50, 0xe6);
        Canvas->SetIconColor(Back);
        Canvas->DrawIconCenter(Bar, 670.f, 300.f, 42.f, 215.f, 0.f, 0.f, MaxU, MaxV);
        Canvas->SetIconColor(Fill);
        Canvas->DrawIconCenter(Bar, 691.f, 195.f, 21.f, 5.f, 0.f, 0.f, MaxU, 5.f / Bar->VSize);
        Canvas->DrawIconCenter(Bar, 691.f, 405.f, 21.f, 5.f, 0.f, MaxV - 5.f / Bar->VSize, MaxU, MaxV);

        FLOAT Top;
        FLOAT Bottom;
        FLOAT Height;
        if (CallScript<UBOOL>(Weapon, TEXT("IsTargetLocked")))
        {
            Top = 0.f;
            Bottom = MaxV;
            Height = 215.f;
        }
        else
        {
            if (!CallScript<UBOOL>(Weapon, TEXT("IsTargeting")))
                return;
            const FLOAT Elapsed = CallScript<FLOAT>(Weapon, TEXT("GetElapsedTargetLockTime"));
            const FLOAT Total = CallScript<FLOAT>(Weapon, TEXT("GetTargetLockTime"));
            MaxV *= 0.5f;
            Canvas->SetIconColor(Fill);
            const FLOAT Span = MaxV * (Elapsed / Total);
            Bottom = Span + MaxV;
            Top = MaxV - Span;
            Height = (Elapsed / Total) * 215.f;
        }
        Canvas->DrawIconCenter(Bar, 670.f, 300.f, 42.f, Height, 0.f, Top, MaxU, Bottom);
    }

    void CallScriptVoid(UObject* Object, const TCHAR* Name, UObject* Arg)
    {
        Object->ProcessEvent(Object->FindFunctionChecked(FName(Name, FNAME_Intrinsic)), &Arg);
    }

    void CallPlayerCalcView(APlayerController* Player, AActor*& ViewActor, FVector& Location, FRotator& Rotation)
    {
        struct { AActor* ViewActor; FVector Location; FRotator Rotation; } Parms = { ViewActor, Location, Rotation };
        Player->ProcessEvent(Player->FindFunctionChecked([]() { static const FName Name(TEXT("PlayerCalcView"), FNAME_Intrinsic); return Name; }()), &Parms);
        ViewActor = Parms.ViewActor;
        Location = Parms.Location;
        Rotation = Parms.Rotation;
    }

    // 0x000cde73. the subtitle line, faded in from when it first showed.
    UBOOL DrawHelmetSubtitle(UHelmet* Helmet, UViewport* Viewport, FLOAT ScaleX, FLOAT ScaleY, UBOOL bShownLastFrame)
    {
        if (!(Helmet->SubtitleText == TEXT("")))
        {
            UCanvas* Canvas = Viewport->Canvas;
            Canvas->OrgX = ScaleX * 218.f;
            Canvas->OrgY = ScaleY * 45.f;
            Canvas->ClipX = ScaleX * 364.f;
            Canvas->ClipY = ScaleY * 390.f;
            const FLOAT Now = Viewport->Actor->Level->TimeSeconds;
            if (!bShownLastFrame || !(Helmet->SubtitleText == *Helmet->LastSubtitleText))
                Helmet->fSubtitleStartTime = Now;
            const FLOAT Elapsed = Now - Helmet->fSubtitleStartTime;
            if (Elapsed <= Helmet->SubtitleDisplayTime)
            {
                const FLOAT Alpha = Elapsed < Helmet->PromptFadeInTime ? Elapsed / Helmet->PromptFadeInTime * 220.f : 220.f;
                Canvas->DrawColor = FColor(0x40, 0xc8, 0xc8, static_cast<BYTE>(static_cast<INT>(Alpha)));
                // both builds scale by the double 0.8
                Canvas->WrappedPrintf(Helmet->Orbit15Font, static_cast<FLOAT>(ScaleX * 0.8), static_cast<FLOAT>(ScaleY * 0.8), 0, TEXT("%s"), *Helmet->SubtitleText);
                Helmet->LastSubtitleText = Helmet->SubtitleText;
                return 1;
            }
            Helmet->SubtitleText = TEXT("");
        }
        // both builds forget the last line whenever none is shown
        Helmet->LastSubtitleText = TEXT("");
        return 0;
    }
}

namespace
{
    // one wandering arc of the sniper scope
    struct FScopeArc
    {
        FLOAT Angle;
        FLOAT Speed;
        FLOAT BaseTime;
        FLOAT RandomTime;
        FLOAT TurnTime;
        FLOAT Elapsed;
        FColor Color;
    };

    const FColor GScopeArcColor(0xff, 0xc0, 0xc0, 0xa0);
    // 0x0047e458
    FScopeArc GScopeOuter[3] =
    {
        { 32767.f, 1500.f, 4.f, 3.5f, 3.f, 0.f, GScopeArcColor },
        { 25100.f, 5000.f, 4.f, 2.f, 1.f, 0.f, GScopeArcColor },
        { 40400.f, 2500.f, 4.f, 3.5f, 1.f, 0.f, GScopeArcColor },
    };
    // 0x0047e400
    FScopeArc GScopeInner[3] =
    {
        { 0.f, 2750.f, 4.f, 3.5f, 4.f, 0.f, GScopeArcColor },
        { 7700.f, 1550.f, 4.f, 2.f, 2.f, 0.f, GScopeArcColor },
        { -7700.f, 5250.f, 4.f, 3.5f, 2.f, 0.f, GScopeArcColor },
    };
    // 0x0047e3f8, 0x0047e3fc, 0x0047e3f4, 0x0047e3f0, 0x0047e3ec, 0x00431eac
    FLOAT GScopeTextTime = 0.f;
    FLOAT GScopeTextDelay = 4.f;
    FLOAT GScopeTextScroll = 0.f;
    FLOAT GScopeTextStart = 0.f;
    UBOOL GScopeTextRight = 0;
    UBOOL GScopeTextLeft = 1;

    void DrawScopeArc(FCanvasUtil* Canvas, UMaterial* Texture, FScopeArc& Arc, FLOAT Home, FLOAT Low, FLOAT High, BYTE TargetType, BYTE Tint,
        FLOAT Delta, FLOAT ScaleX, FLOAT ScaleY, FLOAT TileW, FLOAT TileH)
    {
        if (TargetType == 7 || TargetType == 1)
        {
            if (Arc.Angle < Home)
            {
                Arc.Angle = Min(Arc.Angle + Delta * 20000.f, Home);
            }
            else if (Arc.Angle > Home)
            {
                Arc.Angle = Max(Arc.Angle - Delta * 20000.f, Home);
            }
        }
        else
        {
            Arc.Elapsed += Delta;
            if (Arc.TurnTime <= Arc.Elapsed)
            {
                Arc.Speed = 0.f - Arc.Speed;
                Arc.Elapsed = 0.f;
                Arc.TurnTime = appSRand() * Arc.RandomTime - Arc.RandomTime * 0.5f + Arc.BaseTime;
            }
            Arc.Angle += Arc.Speed * Delta;
            if (High < Arc.Angle || Arc.Angle < Low)
            {
                Arc.Speed = 0.f - Arc.Speed;
                Arc.Angle += Arc.Speed * Delta;
            }
        }

        const INT Angle = static_cast<INT>(Arc.Angle);
        const FLOAT X = (GMath.SinTab(Angle) * 230.f + 400.f) * ScaleX;
        const FLOAT Y = (GMath.SinTab(Angle + 0x4000) * 230.f + 300.f) * ScaleY;
        FColor Color = Arc.Color;
        if (TargetType == 7)
            Color = FColor(Tint, Tint, 0xff, 0xdc);
        else if (TargetType == 1)
            Color = FColor(Tint, 0xff, Tint, 0xdc);
        Canvas->DrawRotatedTile(static_cast<FLOAT>(static_cast<INT>(65535.f - Arc.Angle)), X, Y, TileW + X, TileH + Y, 5.f, 96.f, 5.f, 96.f, 0.f, Texture, Color);
    }

    // 0x000cc30f. the zoomed sniper scope.
    void DrawSniperScope(UHelmet* Helmet, UViewport* Viewport, APlayerController* Owner, FLOAT Time, FLOAT Delta, FLOAT ScaleX, FLOAT ScaleY, BYTE Tint)
    {
        UCanvas* Canvas = Viewport->Canvas;
        FCanvasUtil* Util = Canvas->pCanvasUtil;
        UMaterial* Recharge = Helmet->TexSniperRecharge;
        AWeapon* Weapon = Owner->Pawn->Weapon;

        FLOAT V2 = 192.f / Recharge->MaterialVSize();
        Util->SetIconColor(FColor(0xff, 0xff, 0xff, 0x5c));
        Util->DrawIcon(Recharge, 144.f, 204.f, 32.f, 192.f, 0.f, 0.f, 1.f, V2);
        Util->DrawIcon(Recharge, 656.f, 204.f, -32.f, 192.f, 0.f, 0.f, 1.f, V2);

        FLOAT Top = 0.f;
        FLOAT Height = 192.f;
        if (Time < Weapon->NextShotTime)
        {
            Top = (Weapon->NextShotTime - Time) / Weapon->ShotDelay * 192.f;
            Height = 192.f - Top;
        }
        Util->SetIconColor(FColor(0xff, 0xff, 0xff, 0xff));
        const FLOAT Y = Top + 204.f;
        const FLOAT V1 = Top / Recharge->MaterialVSize();
        Util->DrawIcon(Recharge, 144.f, Y, 32.f, Height, 0.f, V1, 1.f, V2);
        Util->DrawIcon(Recharge, 656.f, Y, -32.f, Height, 0.f, V1, 1.f, V2);

        const BYTE TargetType = Owner->TargetType;
        const FLOAT TileW = ScaleX * 4.f;
        const FLOAT TileH = ScaleY * 10.f;
        for (FScopeArc& Arc : GScopeOuter)
            DrawScopeArc(Util, Recharge, Arc, 32767.f, 25075.f, 40459.f, TargetType, Tint, Delta, ScaleX, ScaleY, TileW, TileH);
        for (FScopeArc& Arc : GScopeInner)
            DrawScopeArc(Util, Recharge, Arc, 0.f, -7792.f, 7792.f, TargetType, Tint, Delta, ScaleX, ScaleY, TileW, TileH);

        const INT Zoom = Weapon->CurrentZoomFOVIndex * 10;
        INT Angle = 0;
        if (Zoom < 11)
            Angle = 0x6b1f;
        else if (Zoom == 20)
            Angle = 0x7fff;
        else if (Zoom > 29)
            Angle = 0x94df;
        const FColor NeedleColor = ArgbColor(0x80c0c0c0);
        const FLOAT NeedleW = ScaleX * 32.f;
        const FLOAT NeedleH = ScaleY * 96.f;
        FLOAT X = (GMath.SinTab(Angle) * 220.f + 400.f) * ScaleX;
        FLOAT NY = (GMath.SinTab(Angle + 0x4000) * 220.f + 300.f) * ScaleY;
        Util->DrawRotatedTile(static_cast<FLOAT>(0x1bffe - Angle), X, NY, NeedleW + X, NeedleH + NY, 0.f, 48.f, 32.f, 144.f, 0.f, Recharge, NeedleColor);
        Angle = 0;
        if (Zoom == 10)
            Angle = -0x160c;
        else if (Zoom == 30)
            Angle = 0x160c;
        NY = (GMath.SinTab(Angle + 0x4000) * 220.f + 300.f) * ScaleY;
        X = (GMath.SinTab(Angle) * 220.f + 400.f) * ScaleX;
        Util->DrawRotatedTile(static_cast<FLOAT>(0x1bffe - Angle), X, NY, NeedleW + X, NeedleH + NY, 0.f, 48.f, 32.f, 144.f, 0.f, Recharge, NeedleColor);

        FColor TextColor(0xff, 0xff, 0xff, 0xff);
        UBOOL bLocked = 0;
        if (TargetType == 7)
        {
            TextColor = FColor(Tint, Tint, 0xff, 0xdc);
            bLocked = 1;
        }
        else if (TargetType == 1)
        {
            TextColor = FColor(Tint, 0xff, Tint, 0xdc);
            bLocked = 1;
        }

        GScopeTextTime += Delta;
        if (bLocked || (GScopeTextDelay <= GScopeTextTime && GScopeTextTime < GScopeTextDelay + 4.f))
        {
            UBitmapMaterial* Line = static_cast<UBitmapMaterial*>(Helmet->TexTextLine01);
            UBitmapMaterial* Text = static_cast<UBitmapMaterial*>(Helmet->TexText01);
            const FLOAT LineW = Line->USize * ScaleX;
            const FLOAT LineH = Line->VSize * ScaleY;
            if (GScopeTextLeft)
            {
                const FLOAT LX = ScaleX * 560.f;
                const FLOAT LY = ScaleY * 90.f;
                Util->DrawTile(LX, LY, LineW + LX, LineH + LY, 0.f, 0.f, static_cast<FLOAT>(Line->USize - 1), static_cast<FLOAT>(Line->VSize - 1), 0.f, Line, TextColor);
            }
            if (GScopeTextRight)
            {
                const FLOAT LX = static_cast<FLOAT>(0xf0 - Line->USize) * ScaleX;
                const FLOAT LY = ScaleY * 90.f;
                Util->DrawTile(LX, LY, LineW + LX, LineH + LY, 0.f, 0.f, static_cast<FLOAT>(1 - Line->USize), static_cast<FLOAT>(Line->VSize - 1), 0.f, Line, TextColor);
            }

            GScopeTextScroll += Delta;
            INT Rows = static_cast<INT>(GScopeTextScroll * 8.f) * 8;
            FLOAT Scroll = GScopeTextStart;
            if (Rows > 0x28)
            {
                Rows = 0x28;
                if (bLocked)
                {
                    Scroll = static_cast<FLOAT>(static_cast<INT>(GScopeTextScroll * 8.f) * 8 - 0x28) + GScopeTextStart;
                    const FLOAT Wrap = static_cast<FLOAT>(Text->VSize + 0x28);
                    if (Wrap < Scroll)
                        Scroll -= Wrap;
                }
            }
            const FLOAT TextW = Text->USize * ScaleX;
            const FLOAT TextH = Rows * ScaleY;
            if (GScopeTextLeft)
            {
                const FLOAT TX = ScaleX * 585.f;
                const FLOAT TY = ScaleY * 100.f;
                Util->DrawTile(TX, TY, TextW + TX, TextH + TY, 0.f, Scroll, static_cast<FLOAT>(Text->USize), Rows + Scroll, 0.f, Text, TextColor);
            }
            if (GScopeTextRight)
            {
                const FLOAT TX = static_cast<FLOAT>(0xdc - Line->USize) * ScaleX;
                const FLOAT TY = ScaleY * 100.f;
                Util->DrawTile(TX, TY, TextW + TX, TextH + TY, 0.f, Scroll, static_cast<FLOAT>(Text->USize), Rows + Scroll, 0.f, Text, TextColor);
            }
        }
        else if (GScopeTextDelay + 4.f < GScopeTextTime)
        {
            GScopeTextTime = 0.f;
            GScopeTextScroll = 0.f;
            const FLOAT Random = appSRand();
            GScopeTextDelay = (Random + Random + 4.f) - 1.f;
            GScopeTextStart = static_cast<FLOAT>(static_cast<INT>(appSRand() * 59.f) << 3);
            GScopeTextRight = 0.5f < appSRand();
            GScopeTextLeft = !GScopeTextRight;
        }

        const FLOAT OrgX = Canvas->OrgX;
        const FLOAT OrgY = Canvas->OrgY;
        const FLOAT ClipX = Canvas->ClipX;
        const FLOAT ClipY = Canvas->ClipY;
        Canvas->OrgX = ScaleX * 517.f;
        Canvas->OrgY = ScaleY * 286.f;
        Canvas->DrawColor = ArgbColor(0xc0c8f0ff);
        Canvas->ClipX = ScaleX * 90.f;
        Canvas->ClipY = ScaleY * 90.f;
        Canvas->WrappedPrintf(Helmet->Orbit15Font, ScaleX, ScaleY, 1, TEXT("%iX"), Zoom);
        Canvas->ClipX = static_cast<FLOAT>(static_cast<INT>(ClipX));
        Canvas->ClipY = static_cast<FLOAT>(static_cast<INT>(ClipY));
        Canvas->OrgX = static_cast<FLOAT>(static_cast<INT>(OrgX));
        Canvas->OrgY = static_cast<FLOAT>(static_cast<INT>(OrgY));
    }
}

namespace
{
    // 0x0019cede. splats stay grouped by material, new ones go before the first of the same material.
    void AddSplat(UHelmet* Helmet, UMaterial* Decal, FLOAT X, FLOAT Y, FLOAT Scale, FLOAT Rotation, FLOAT WipeDelay, FLOAT Time)
    {
        INT Index = 0;
        for (; Index < Helmet->Splatters.Num(); Index++)
        {
            if (Helmet->Splatters[Index].SplatDecal == Decal)
                break;
        }
        Helmet->Splatters.Insert(Index, 1, sizeof(FSplatInfo));
        FSplatInfo& Splat = Helmet->Splatters[Index];
        Splat.SplatDecal = Decal;
        Splat.SplatPosition = FVector(X, Y, Scale);
        Splat.SplatRotation = Rotation;
        if (!Helmet->Dirty || WipeDelay + Time < Helmet->NextWipeTime)
            Helmet->NextWipeTime = WipeDelay + Time;
        Helmet->Dirty = 1;
    }

    // 0x0019cc80. the wiper sweeping across and the splats still on the visor.
    void DrawSplats(UHelmet* Helmet, UViewport* Viewport)
    {
        const FLOAT WiperX = (1.f - Helmet->WipeProgress) * 864.f - 64.f;
        FCanvasUtil* Util = Viewport->Canvas->pCanvasUtil;
        if (Helmet->bWiping && Helmet->HSWiper)
        {
            Helmet->HSWiper->VSConstants[4].Value.W = appRand() * 3.0518509447574615e-05f;
            Helmet->HSWiper->VSConstants[4].Value.Y = 1.f;
            Util->DrawIcon(Helmet->HSWiper, WiperX, 0.f, 64.f, 600.f, 0.f, 0.f, 1.f, 1.f);
        }
        if (!Helmet->Dirty)
            return;
        UMaterial* LastBitmap = nullptr;
        const INT Count = Helmet->Splatters.Num();
        for (INT Index = 0; Index < Count; Index++)
        {
            const FSplatInfo& Splat = Helmet->Splatters[Index];
            UBitmapMaterial* Bitmap = Cast<UBitmapMaterial>(Splat.SplatDecal);
            if (!Bitmap)
                continue;
            if (Bitmap != LastBitmap)
                Util->Flush();
            UHardwareShader* Effect = Helmet->HSHitEffect;
            Effect->Textures[0] = Bitmap;
            Effect->VSConstants[6].Value.X = 6.f;
            Effect->VSConstants[6].Value.Y = Util->InvIconCanvasHeight * 3.125f;
            Effect->VSConstants[6].Value.Z = (WiperX + 4.f) * 0.0012499999720603228f * -6.f;
            Effect->VSConstants[6].Value.W = appRand() * 3.0518509447574615e-05f;
            Util->DrawRotatedIcon(Splat.SplatRotation, Effect, Splat.SplatPosition.X, Splat.SplatPosition.Y, 0.f, 0.f, 0.f, 0.f, 1.f, 1.f,
                Splat.SplatPosition.Z, Splat.SplatPosition.Z);
            LastBitmap = Bitmap;
        }
    }

    // 0x0019cfb1. adds blood and hit splats, rain from the zone, runs the wiper, then draws.
    void UpdateSplats(UHelmet* Helmet, UViewport* Viewport)
    {
        static FLOAT LastSplatTime = Viewport->Actor->Level->TimeSeconds;
        const FLOAT Time = Viewport->Actor->Level->TimeSeconds;
        if (Time != LastSplatTime)
        {
            LastSplatTime = Time;
            AHUD* HUD = Viewport->Actor->myHUD;
            if (!HUD)
                return;
            APawn* Pawn = HUD->PlayerOwner->Pawn;
            if (!Helmet->bWiping)
            {
                APawn* Killed = Pawn->EnemyKilledThisFrame;
                if (Killed && (Killed->Location - Pawn->Location).SizeSquared() < 300.f * 300.f && Killed->VisorBloodSplatters.Num())
                {
                    UMaterial* Decal = Killed->VisorBloodSplatters[appRand() % Killed->VisorBloodSplatters.Num()];
                    if (Decal)
                    {
                        const FLOAT X = appRand() * 0.012207403779029846f + 200.f;
                        const FLOAT Y = appRand() * 0.012207403779029846f + 100.f;
                        const FLOAT Scale = appRand() * 6.103701889514923e-05f + 1.7999999523162842f;
                        const INT Rotation = appRand();
                        HelmetPlaySound(HUD, HUD->BloodSplatter, 0);
                        AddSplat(Helmet, Decal, X, Y, Scale, static_cast<FLOAT>(Rotation), Helmet->BloodWipeDelay, Time);
                    }
                }
                if (!Helmet->bWiping && Pawn->LastHitDamageType && Time - Pawn->LastHitLocalTime <= 0.f)
                {
                    UDamageType* Damage = static_cast<UDamageType*>(Pawn->LastHitDamageType->GetDefaultObject());
                    UBOOL bSplat = Pawn->Health < Helmet->HitLowHealth;
                    if (Pawn->MaxHealth > 0.f && Helmet->HitLargeDamage / Pawn->MaxHealth <= Helmet->LastHealth - Pawn->Health / Pawn->MaxHealth)
                        bSplat = 1;
                    if (Time < Damage->VisorHitDelayNeed + Helmet->HitLastTime)
                        bSplat = 0;
                    if (bSplat && Damage->VisorHitDecals.Num())
                    {
                        UMaterial* Decal = Damage->VisorHitDecals[appRand() % Damage->VisorHitDecals.Num()];
                        if (Decal)
                        {
                            const FLOAT Scale = appRand() * (Damage->VisorHitScaleMax - Damage->VisorHitScaleMin) * 3.0518509447574615e-05f
                                + Damage->VisorHitScaleMin;
                            const FLOAT X = appRand() * 0.012207403779029846f + 200.f;
                            const FLOAT Y = appRand() * 0.012207403779029846f + 100.f;
                            const INT Rotation = appRand();
                            AddSplat(Helmet, Decal, X, Y, Scale, static_cast<FLOAT>(Rotation), Helmet->HitWipeDelay, Time);
                            if (Damage->VisorHitSound)
                                HelmetPlaySound(HUD, Damage->VisorHitSound, 0);
                            Helmet->HitLastTime = Time;
                        }
                    }
                }
            }
            if (Helmet->FrameFX && Helmet->FrameFX->ViewZone)
            {
                AZoneInfo* Zone = Helmet->FrameFX->ViewZone;
                if (Zone->SplattersPerMinute != 0.f)
                {
                    const FLOAT Chance = Zone->SplattersPerMinute * GUnknown462114 * 0.01666666753590107f;
                    if (appRand() * 3.0518509447574615e-05f < Chance && Zone->SplatterTextures.Num())
                    {
                        UMaterial* Decal = Zone->SplatterTextures[appRand() % Zone->SplatterTextures.Num()];
                        if (Decal)
                        {
                            const FLOAT Scale = appRand() * (Zone->SplatterScaleMax - Zone->SplatterScaleMin) * 3.0518509447574615e-05f
                                + Zone->SplatterScaleMin;
                            const FLOAT X = appRand() * 0.024414807558059692f;
                            const FLOAT Y = appRand() * 0.01831110566854477f;
                            const INT Rotation = appRand();
                            AddSplat(Helmet, Decal, X, Y, Scale, static_cast<FLOAT>(Rotation), Zone->SplatterWiperDelay, Time);
                            if (Zone->SplatterSound)
                                HelmetPlaySound(HUD, Zone->SplatterSound, 0);
                        }
                    }
                }
            }
            if (Helmet->Dirty && !Helmet->bWiping && Helmet->NextWipeTime <= Time)
            {
                Helmet->bWiping = 1;
                HelmetPlaySound(HUD, HUD->Wiper, 2);
                Helmet->WipeProgress = 0.f;
            }
            if (Helmet->bWiping)
            {
                if (Helmet->WipeTime > 0.f)
                    Helmet->WipeProgress += GUnknown462114 / Helmet->WipeTime;
                else
                    Helmet->WipeProgress = 1.f;
                if (Helmet->WipeProgress >= 1.f)
                {
                    Helmet->Dirty = 0;
                    Helmet->bWiping = 0;
                    HelmetStopSound(HUD, HUD->Wiper, 0.5f);
                    Helmet->WipeProgress = 0.f;
                    // 0x0019ced1
                    Helmet->Splatters.Empty();
                }
            }
        }
        DrawSplats(Helmet, Viewport);
    }
}

namespace
{
    // the box prompts are written in
    void SetPromptArea(UCanvas* Canvas, FLOAT ScaleX, FLOAT ScaleY)
    {
        Canvas->OrgX = ScaleX * 218.f;
        Canvas->OrgY = ScaleY * 45.f;
        Canvas->ClipX = ScaleX * 364.f;
        Canvas->ClipY = ScaleY * 390.f;
    }

    // 0x000a4b66. first key bound to the command, 0 if there is none.
    INT FindBoundKey(UInput* Input, const TCHAR* Command)
    {
        for (INT Key = 0; Key < 255; Key++)
        {
            if (appStricmp(*Input->Bindings[Key], Command) == 0)
                return Key;
        }
        return 0;
    }

    // 0x000cf6cd (pc 0x1042ba60, UHelmet::DrawPromptText). each @ in the text becomes the quoted name of the key
    // bound to the next function. the pc writes the name for every key; the xbox drew its pad's button icon
    // (0x000cb934) for keys 200 to 205.
    void DrawButtonPrompt(UHelmet* Helmet, UViewport* Viewport, FLOAT ScaleX, FLOAT ScaleY, FColor Color, const FString& Text, TArray<FString>& Funcs)
    {
        UCanvas* Canvas = Viewport->Canvas;
        SetPromptArea(Canvas, ScaleX, ScaleY);
        Canvas->DrawColor = Color;
        FString Out;
        INT NextFunc = 0;
        for (INT Index = 0; Index < Text.Len(); Index++)
        {
            TCHAR Char[2] = { (*Text)[Index], 0 };
            if (Char[0] != '@')
            {
                Out += Char;
                continue;
            }
            const FString& Func = Funcs[NextFunc++];
            const INT Key = Func.Len() ? FindBoundKey(Viewport->Input, *Func) : 0;
            Out += FString(TEXT("'")) + FString(Viewport->GetLocalizedKeyName(static_cast<BYTE>(Key))).Caps() + TEXT("'");
        }
        Canvas->WrappedPrintf(Helmet->Orbit15Font, ScaleX, ScaleY, 1, TEXT("%s"), *Out);
    }

    // restarts the fade when the prompt is new or its text changed, and gives the text alpha
    FColor PromptColor(UHelmet* Helmet, const FString& Text, FString& LastText, FLOAT& StartTime, FLOAT Now, UBOOL bShownLastFrame)
    {
        if (!bShownLastFrame || !(Text == *LastText))
            StartTime = Now;
        const FLOAT Elapsed = Now - StartTime;
        const FLOAT Alpha = Elapsed < Helmet->PromptFadeInTime ? Elapsed / Helmet->PromptFadeInTime * 220.f : 220.f;
        return ArgbColor(0xa4c8d0 | (static_cast<DWORD>(static_cast<INT>(Alpha)) << 24));
    }

    // 0x000d033e
    UBOOL DrawGenericPrompt(UHelmet* Helmet, UViewport* Viewport, FLOAT ScaleX, FLOAT ScaleY, UBOOL bShownLastFrame)
    {
        if (!(Helmet->GenericPromptText == TEXT("")))
        {
            const FLOAT Now = Viewport->Actor->Level->TimeSeconds;
            if (!bShownLastFrame || !(Helmet->GenericPromptText == *Helmet->LastGenericPromptText))
                Helmet->fGenericPromptStartTime = Now;
            const FLOAT Elapsed = Now - Helmet->fGenericPromptStartTime;
            if (Elapsed < Helmet->GenericPromptTime)
            {
                FLOAT Alpha;
                if (Elapsed < Helmet->PromptFadeInTime)
                    Alpha = Elapsed / Helmet->PromptFadeInTime * 220.f;
                else if (Helmet->GenericPromptFlash)
                    Alpha = static_cast<FLOAT>((sin(Now * 10.0) + 1.0) * 128.0);
                else
                    Alpha = 220.f;
                FColor Color = ArgbColor(0xa4c8d0 | (static_cast<DWORD>(static_cast<INT>(Alpha)) << 24));
                Helmet->LastGenericPromptText = Helmet->GenericPromptText;
                DrawButtonPrompt(Helmet, Viewport, ScaleX, ScaleY, Color, Helmet->GenericPromptText, Helmet->GenericPromptButtonFuncs);
                return 1;
            }
            Helmet->GenericPromptText = TEXT("");
            Helmet->GenericPromptButtonFuncs.Empty();
        }
        return 0;
    }

    // 0x000d07d5
    UBOOL DrawRemoveScavPrompt(UHelmet* Helmet, UViewport* Viewport, FLOAT ScaleX, FLOAT ScaleY, UBOOL bShownLastFrame)
    {
        if (!Viewport->Actor->myHUD->bScavangerHead)
            return 0;
        const FColor Color = PromptColor(Helmet, Helmet->RemoveScavPromptText, Helmet->LastRemoveScavPromptText, Helmet->fRemoveScavPromptStartTime,
            Viewport->Actor->Level->TimeSeconds, bShownLastFrame);
        Helmet->LastRemoveScavPromptText = Helmet->RemoveScavPromptText;
        DrawButtonPrompt(Helmet, Viewport, ScaleX, ScaleY, Color, Helmet->RemoveScavPromptText, Helmet->RemoveScavPromptButtonFuncs);
        return 1;
    }

    // 0x000d0c45, 0x000d0d2e and 0x000d0e17. the prompt for one kind of target under the crosshair.
    UBOOL DrawTargetPrompt(UHelmet* Helmet, UViewport* Viewport, APlayerController* Owner, BYTE TargetType, FLOAT ScaleX, FLOAT ScaleY,
        const FString& Text, FString& LastText, FLOAT& StartTime, TArray<FString>& Funcs, UBOOL bShownLastFrame)
    {
        if (!Owner->Target || Owner->TargetType != TargetType)
            return 0;
        const FColor Color = PromptColor(Helmet, Text, LastText, StartTime, Viewport->Actor->Level->TimeSeconds, bShownLastFrame);
        LastText = Text;
        DrawButtonPrompt(Helmet, Viewport, ScaleX, ScaleY, Color, Text, Funcs);
        return 1;
    }

    // 0x000cda9a
    FColor GetTeamColor(UObject* Team)
    {
        FColor Result(0, 0, 0, 0);
        Team->ProcessEvent(Team->FindFunctionChecked([]() { static const FName Name(TEXT("GetTeamColor"), FNAME_Intrinsic); return Name; }()), &Result);
        return Result;
    }

    // 0x000cf661
    FString GetHudDescription(UObject* Object)
    {
        FString Result;
        Object->ProcessEvent(Object->FindFunctionChecked([]() { static const FName Name(TEXT("GetHudDescription"), FNAME_Intrinsic); return Name; }()), &Result);
        return Result;
    }

    // 0x000cbeda. the checkpoint saved message. port: as the pc's 0x1042bcd0, without the xbox's second line about not
    // turning off the console.
    void DrawCheckpointSave(UHelmet* Helmet, UViewport* Viewport, APlayerController* Owner, FLOAT DeltaTime, FLOAT ScaleX, FLOAT ScaleY)
    {
        if (!Helmet->bCheckpointSave)
            return;
        Helmet->ElapsedCheckpointSaveTime += DeltaTime;
        if (Helmet->ElapsedCheckpointSaveTime > Helmet->CheckpointSaveTime || (Owner->Level && Owner->Level->Pauser))
        {
            Helmet->bCheckpointSave = 0;
            Helmet->ElapsedCheckpointSaveTime = 0.f;
            return;
        }
        FCanvasUtil* Util = Viewport->Canvas->pCanvasUtil;
        const INT X = static_cast<INT>(ScaleX * 400.f);
        const FColor Color = ArgbColor(0xff78c8ff);
        Util->DrawString(X, static_cast<INT>(ScaleY * 350.f), *Helmet->Checkpoint, Helmet->Orbit15Font, Color, ScaleX, ScaleX, true);
    }
}

namespace
{
    // 0x000cbd2a. the incapacitated warning, or that the squad is unavailable when dead.
    UBOOL DrawIncapacitatedMessage(UHelmet* Helmet, UViewport* Viewport, APlayerController* Owner, FLOAT ScaleX, FLOAT ScaleY)
    {
        UCanvas* Canvas = Viewport->Canvas;
        APawn* Pawn = Owner->Pawn;
        if (Pawn->bIncapacitated)
        {
            const BYTE Alpha = static_cast<BYTE>(static_cast<INT>(appSRand() * 135.f + 120.f));
            Canvas->OrgX = appSRand() * 3.f - 1.5f;
            Canvas->DrawColor = ArgbColor(0x00872323 | (static_cast<DWORD>(Alpha) << 24));
            Canvas->CurX = 0.f;
            Canvas->CurY = 0.f;
            Canvas->OrgY = ScaleY * 490.f + appSRand() * 3.f - 1.5f;
            Canvas->WrappedPrintf(Helmet->Orbit15Font, ScaleX, ScaleY, 1, TEXT("%s"), *Helmet->IncapacitatedText);
            return 1;
        }
        if (Owner->Pawn->Health > 0.f || Pawn->bIncapacitatedOnTurret || Viewport->Actor->myHUD->GameTypeMaterial)
            return 0;
        Canvas->OrgX = appSRand() * 3.f - 1.5f;
        Canvas->DrawColor = ArgbColor(0xff872323);
        Canvas->CurX = 0.f;
        Canvas->CurY = 0.f;
        Canvas->OrgY = ScaleY * 300.f + appSRand() * 3.f - 1.5f;
        Canvas->WrappedPrintf(Helmet->Orbit15Font, ScaleX * 1.25f, ScaleY * 1.25f, 1, TEXT("%s"), *Helmet->SquadUnavailableText);
        return 1;
    }

    // 0x000cdb91. the squad stance name, and the target's health when engaging.
    UBOOL DrawSquadStance(UHelmet* Helmet, UViewport* Viewport, APlayerController* Owner, FLOAT ScaleX, FLOAT ScaleY)
    {
        ASquad* Squad = Owner->Pawn->Squad;
        if (!Squad || !Squad->SquadMembers.Num())
            return 0;
        UCanvas* Canvas = Viewport->Canvas;
        UBOOL bEngaging = 0;
        // the stance's type (+0x7b), 4 engaging a target
        if (Squad->GetHUDStanceParams()->StanceType == 4 && Squad->CommandedEnemy && Squad->CommandedEnemy->IsA(APawn::StaticClass()))
        {
            APawn* Enemy = static_cast<APawn*>(Squad->CommandedEnemy);
            bEngaging = Enemy->Shields + Enemy->Health > 0.f;
        }
        if (Helmet->StanceGlowTime <= 0.f && !bEngaging)
            return 0;
        Canvas->OrgX = 0.f;
        Canvas->OrgY = 0.f;
        const FString Text = Squad->Level->TimeSeconds - Squad->LastRecallTime >= 1.f ? Squad->GetHUDStanceParams()->StanceName.Caps()
            : FString(*Helmet->CancelManeuverText);
        const UBOOL bVisorLayout = static_cast<UClient*>(Viewport->GetOuter())->Viewports.Num() <= 1 && Owner->bVisor && Viewport->Actor->Level->NetMode == 0;
        Canvas->CurX = ScaleX * (bVisorLayout ? 65.f : 75.f);
        Canvas->CurY = ScaleY * (bVisorLayout ? 365.f : 400.f);
        const FLOAT Glow = Helmet->StanceGlowTime * 85.f;
        Canvas->DrawColor = bEngaging ? ArgbColor(0xc0ff8080) : ArgbColor(0xa4c8d0 | (static_cast<DWORD>(static_cast<INT>(Glow)) << 24));
        // both builds pass the stance and health texts as the format
        if (Squad->SquadMembers.Num() > 1)
            Canvas->WrappedPrintf(Helmet->Orbit8Font, ScaleX, ScaleY, 0, *Text, 0);
        if (bEngaging)
        {
            Canvas->CurX = ScaleX * (bVisorLayout ? 65.f : 75.f);
            Canvas->CurY = ScaleY * (bVisorLayout ? 345.f : 380.f);
            Canvas->WrappedPrintf(Helmet->Orbit8Font, ScaleX, ScaleY, 0, *Helmet->EngageTargetHealthText, 0);
        }
        return 1;
    }

    // 0x000ce4ab
    UBOOL DrawCurrentObjective(UHelmet* Helmet, UViewport* Viewport, APlayerController* Owner, FLOAT ScaleX, FLOAT ScaleY, UBOOL bShownLastFrame)
    {
        if (!Owner->Objectives)
            return 0;
        UCanvas* Canvas = Viewport->Canvas;
        SetPromptArea(Canvas, ScaleX, ScaleY);
        for (INT Index = 0; Index < Owner->Objectives->NumObjectives; Index++)
        {
            FSingleObjective& Objective = Owner->Objectives->MissionObj[Index];
            if (Objective.Stat != 1)
                continue;
            const FString Text = Objective.Objective.Caps();
            const FColor Color = PromptColor(Helmet, Text, Helmet->LastCurrentObjectiveText, Helmet->fCurrentObjectiveStartTime,
                Viewport->Actor->Level->TimeSeconds, bShownLastFrame);
            Canvas->DrawColor = Color;
            Canvas->WrappedPrintf(Helmet->Orbit15Font, ScaleX, ScaleY, 1, TEXT("%s"), *Text);
            Helmet->LastCurrentObjectiveText = Text;
            return 1;
        }
        return 0;
    }

    // 0x000ce659. the name of the pickup just taken, fading in then out over two seconds.
    UBOOL DrawLastPickup(UHelmet* Helmet, UViewport* Viewport, FLOAT ScaleX, FLOAT ScaleY, UBOOL bShownLastFrame)
    {
        AHUD* HUD = Viewport->Actor->myHUD;
        const FLOAT Now = Viewport->Actor->Level->TimeSeconds;
        if (!HUD || !HUD->LastPickup || HUD->LastPickupTime <= Now - 2.f)
            return 0;
        const UBOOL bEnglish = FString(UObject::GetLanguage()).Caps() == TEXT("INT");
        UCanvas* Canvas = Viewport->Canvas;
        SetPromptArea(Canvas, ScaleX, ScaleY);
        FString Text;
        if (!bEnglish)
            Text = HUD->LastPickup->PickupMessage.Caps();
        if (bEnglish || Text == TEXT(""))
            Text = static_cast<APickup*>(HUD->LastPickup->GetClass()->GetDefaultObject())->PickupMessage.Caps();
        if (!bShownLastFrame || !(Text == *Helmet->LastPickupText))
            Helmet->fPickupStartTime = Now;
        FLOAT Fade = (Now - HUD->LastPickupTime) * 255.5f;
        if (Fade > 255.f)
            Fade = 511.f - Fade;
        Canvas->DrawColor = ArgbColor(0xa4c8d0 | (static_cast<DWORD>(static_cast<INT>(Fade)) << 24));
        Canvas->WrappedPrintf(Helmet->Orbit15Font, ScaleX, ScaleY, 1, TEXT("%s"), *Text);
        Helmet->LastPickupText = Text;
        return 1;
    }

    // 0x000d0467. only some languages use the level's own pickup name.
    UBOOL DrawPickupPrompt(UHelmet* Helmet, UViewport* Viewport, APlayerController* Owner, FLOAT ScaleX, FLOAT ScaleY, UBOOL bShownLastFrame)
    {
        const UBOOL bEnglish = FString(UObject::GetLanguage()).Caps() == TEXT("INT");
        APickup* Pickup = nullptr;
        for (INT Index = 0; Index < Owner->Pawn->Touching.Num() && !Pickup; Index++)
        {
            AActor* Other = Owner->Pawn->Touching[Index];
            if (Other && !Other->bDeleteMe && Other->IsA(APickup::StaticClass()) && Owner->TargetType == 6 && Owner->Target == Other
                && static_cast<APickup*>(Other)->PickupType == 2 && !Other->bHidden)
                Pickup = static_cast<APickup*>(Other);
        }
        if (!Pickup)
            return 0;
        const FString Default = static_cast<APickup*>(Pickup->GetClass()->GetDefaultObject())->PickupMessage.Caps();
        const FString Own = Pickup->PickupMessage.Caps();
        const FString Text = Helmet->PickupPromptText + ((bEnglish || Own == TEXT("")) ? *Default : *Own);
        const FColor Color = PromptColor(Helmet, Text, Helmet->LastPickupPromptText, Helmet->fPickupPromptStartTime,
            Viewport->Actor->Level->TimeSeconds, bShownLastFrame);
        Helmet->LastPickupPromptText = Text;
        DrawButtonPrompt(Helmet, Viewport, ScaleX, ScaleY, Color, Text, Helmet->PickupPromptButtonFuncs);
        return 1;
    }
}

namespace
{
    // 0x000d08b8
    UBOOL DrawMarkerPrompt(UHelmet* Helmet, UViewport* Viewport, APlayerController* Owner, FLOAT ScaleX, FLOAT ScaleY, UBOOL bShownLastFrame)
    {
        if ((Owner->TargetType != 4 && Owner->TargetType != 5) || !Owner->TargetMarker)
            return 0;
        ASquadMarker* Marker = Owner->TargetMarker;
        TArray<FString> NoFuncs;
        TArray<FString>* Funcs = &NoFuncs;
        FString Text;
        UBOOL bCancel = Owner->TargetType == 5;
        if (!bCancel)
        {
            switch (Marker->GetMarkerUsability(Owner->Pawn, 0))
            {
            case 0:
                Text = TEXT("MARKER NOT SET UP PROPERLY");
                break;
            case 1:
                if (Owner->Pawn && Owner->Pawn->Squad && Owner->Pawn->Squad->CountAliveMembers(0))
                    Text = Marker->IrrelevantPromptText;
                if (Text.Len() == 0)
                    return 0;
                break;
            case 2:
                Text = Helmet->SquadIncapacitatedText;
                break;
            case 3:
                Text = Helmet->SquadOccupiedText;
                break;
            case 4:
                switch (Marker->eventCurrentMarkerAction())
                {
                case 1:
                    Text = Marker->ActivatePromptText.Caps();
                    Funcs = &Marker->ActivatePromptButtonFuncs;
                    break;
                case 2:
                    bCancel = 1;
                    break;
                default:
                    return 0;
                }
                break;
            default:
                break;
            }
        }
        if (bCancel)
        {
            Text = Marker->CancelPromptText.Caps();
            Funcs = &Marker->CancelPromptButtonFuncs;
        }
        const FColor Color = PromptColor(Helmet, Text, Helmet->LastMarkerText, Helmet->fMarkerStartTime,
            Viewport->Actor->Level->TimeSeconds, bShownLastFrame);
        Helmet->LastMarkerText = Text;
        DrawButtonPrompt(Helmet, Viewport, ScaleX, ScaleY, Color, Text, *Funcs);
        return 1;
    }

    // 0x000d0b0c
    UBOOL DrawActivatePrompt(UHelmet* Helmet, UViewport* Viewport, APlayerController* Owner, FLOAT ScaleX, FLOAT ScaleY, UBOOL bShownLastFrame)
    {
        if (!Owner->Target || Owner->TargetType != 8)
            return 0;
        AActivateItem* Item = static_cast<AActivateItem*>(Owner->Target);
        FString Text = Item->ActivatePromptText;
        if (Item->ActivateItemType == 7 && Owner->Pawn->Health / Owner->Pawn->MaxHealth >= 1.f)
            Text = Helmet->FullHealthText;
        const FColor Color = PromptColor(Helmet, Text, Helmet->LastActivateText, Helmet->fActivateStartTime,
            Viewport->Actor->Level->TimeSeconds, bShownLastFrame);
        Helmet->LastActivateText = Text;
        DrawButtonPrompt(Helmet, Viewport, ScaleX, ScaleY, Color, Text, Item->ActivatePromptButtonFuncs);
        return 1;
    }

    // the text prompt shown last frame, one bit per kind
    void SetPromptShownFlags(UHelmet* Helmet, DWORD Bits)
    {
        Helmet->bSubtitleTextLastFrame = (Bits >> 17) & 1;
        Helmet->bGenericPromptTextLastFrame = (Bits >> 18) & 1;
        Helmet->bCurrentObjectiveTextLastFrame = (Bits >> 19) & 1;
        Helmet->bMarkerTextLastFrame = (Bits >> 20) & 1;
        Helmet->bActivateTextLastFrame = (Bits >> 21) & 1;
        Helmet->bDetonateTextLastFrame = (Bits >> 22) & 1;
        Helmet->bPickupTextLastFrame = (Bits >> 23) & 1;
        Helmet->bTurretTextLastFrame = (Bits >> 24) & 1;
        Helmet->bReviveTextLastFrame = (Bits >> 25) & 1;
        Helmet->bPickupPromptTextLastFrame = (Bits >> 26) & 1;
        Helmet->bRemoveScavPromptTextLastFrame = (Bits >> 27) & 1;
    }

    // 0x000d0f00. only the highest priority prompt is written each frame.
    void DrawHelmetPrompts(UHelmet* Helmet, UViewport* Viewport, APlayerController* Owner, FLOAT ScaleX, FLOAT ScaleY)
    {
        AHUD* HUD = Viewport->Actor->myHUD;
        const BYTE TargetType = Owner->TargetType;
        if (TargetType == 9 || TargetType == 12 || TargetType == 3 || TargetType == 8 || TargetType == 4 || TargetType == 5)
            SetSquadCommandPrompt(Helmet, 0);
        const FLOAT Now = Viewport->Actor->Level->TimeSeconds;
        if (Helmet->LastTime < 0.f)
            Helmet->LastTime = Now;
        if (Now < Helmet->LastTime)
            Helmet->LastTime = Now;

        UCanvas* Canvas = Viewport->Canvas;
        const FLOAT SavedClipX = Canvas->ClipX;
        const FLOAT SavedClipY = Canvas->ClipY;
        const FLOAT SavedOrgX = Canvas->OrgX;
        const FLOAT SavedOrgY = Canvas->OrgY;
        const FLOAT PromptOrgX = ScaleX * 218.f;
        SetPromptArea(Canvas, ScaleX, ScaleY);

        const auto RestoreCanvas = [&]()
        {
            Canvas->ClipX = static_cast<FLOAT>(static_cast<INT>(SavedClipX));
            Canvas->ClipY = static_cast<FLOAT>(static_cast<INT>(SavedClipY));
            Canvas->OrgX = static_cast<FLOAT>(static_cast<INT>(SavedOrgX));
            Canvas->OrgY = static_cast<FLOAT>(static_cast<INT>(SavedOrgY));
        };
        const auto FinishTop = [&](DWORD Bits)
        {
            SetPromptShownFlags(Helmet, Bits);
            RestoreCanvas();
            DrawSquadStance(Helmet, Viewport, Owner, ScaleX, ScaleY);
            DrawIncapacitatedMessage(Helmet, Viewport, Owner, ScaleX, ScaleY);
        };

        if (DrawGenericPrompt(Helmet, Viewport, ScaleX, ScaleY, Helmet->bGenericPromptTextLastFrame))
        {
            FinishTop(1u << 18);
            return;
        }
        if (HUD->bShowPromptText && DrawRemoveScavPrompt(Helmet, Viewport, ScaleX, ScaleY, Helmet->bRemoveScavPromptTextLastFrame))
        {
            FinishTop((1u << 18) | (1u << 27));
            return;
        }
        if (DrawHelmetSubtitle(Helmet, Viewport, ScaleX, ScaleY, Helmet->bSubtitleTextLastFrame))
        {
            FinishTop((1u << 17) | (static_cast<DWORD>(Helmet->bRemoveScavPromptTextLastFrame) << 27));
            return;
        }

        UBOOL bNoMessages = 1;
        Canvas->OrgY = 45.f;
        for (INT Index = 0; Index < HUD->CriticalMessageDisplayCount; Index++)
        {
            FConsoleMessage& Message = HUD->CriticalMessages[Index];
            if (!(Message.Text == TEXT("")) && !(Message.MessageLife + 1.f <= Now))
            {
                FColor Color = Message.TextColor;
                // the xbox scales alpha by a negative time here, so the low byte wraps
                if (Message.MessageLife <= Now)
                    Color.A = static_cast<BYTE>(static_cast<INT>((Message.MessageLife - Now) * Color.A));
                Canvas->OrgX = PromptOrgX;
                Canvas->DrawColor = Color;
                SetPromptShownFlags(Helmet, 0);
                bNoMessages = 0;
                Canvas->WrappedPrintf(Helmet->Orbit15Font, ScaleX, ScaleY, 1, TEXT("%s"), *Message.Text);
            }
            if (Message.MessageLife + 1.f < Now && Index < HUD->CriticalMessageCount - 1)
            {
                for (INT Next = Index; Next < HUD->CriticalMessageCount - 1; Next++)
                {
                    HUD->CriticalMessages[Next].Text = HUD->CriticalMessages[Next + 1].Text;
                    HUD->CriticalMessages[Next].TextColor = HUD->CriticalMessages[Next + 1].TextColor;
                    HUD->CriticalMessages[Next].MessageLife = HUD->CriticalMessages[Next + 1].MessageLife;
                    HUD->CriticalMessages[Next].PRI = HUD->CriticalMessages[Next + 1].PRI;
                    if (Next == HUD->CriticalMessageDisplayCount - 1)
                        HUD->CriticalMessages[Next].MessageLife += Now + 1.f;
                }
                HUD->CriticalMessages[HUD->CriticalMessageCount - 1].Text = TEXT("");
            }
        }

        DWORD Shown = 0;
        UBOOL bAny = 0;
        if (bNoMessages && HUD->LastPickup && !(HUD->LastPickupTime <= Now - 2.f))
        {
            DrawLastPickup(Helmet, Viewport, ScaleX, ScaleY, Helmet->bPickupTextLastFrame);
            Shown = 1u << 23;
            bAny = 1;
        }
        else if (bNoMessages)
        {
            // the kinds are chosen by target type alone, what they draw does not change which flag is kept
            const UBOOL bPrompts = HUD->bShowPromptText;
            UBOOL bPickupPrompt = 0;
            if (TargetType == 9 && bPrompts)
            {
                DrawTargetPrompt(Helmet, Viewport, Owner, 9, ScaleX, ScaleY, Helmet->DemolitionReadyPromptText, Helmet->LastDetonateText,
                    Helmet->fDetonateStartTime, Helmet->DemolitionReadyPromptButtonFuncs, Helmet->bDetonateTextLastFrame);
                Shown = 1u << 22;
                bAny = 1;
            }
            else if (TargetType == 12 && bPrompts)
            {
                DrawTargetPrompt(Helmet, Viewport, Owner, 12, ScaleX, ScaleY, Helmet->MountTurretPromptText, Helmet->LastTurretText,
                    Helmet->fTurretStartTime, Helmet->MountTurretPromptButtonFuncs, Helmet->bTurretTextLastFrame);
                Shown = 1u << 24;
                bAny = 1;
            }
            else if (TargetType == 3 && bPrompts)
            {
                DrawTargetPrompt(Helmet, Viewport, Owner, 3, ScaleX, ScaleY, Helmet->ReviveSquadmatePromptText, Helmet->LastReviveText,
                    Helmet->fReviveStartTime, Helmet->ReviveSquadmatePromptButtonFuncs, Helmet->bReviveTextLastFrame);
                Shown = 1u << 25;
                bAny = 1;
            }
            else if (TargetType == 8 && bPrompts)
            {
                DrawActivatePrompt(Helmet, Viewport, Owner, ScaleX, ScaleY, Helmet->bActivateTextLastFrame);
                Shown = 1u << 21;
                bAny = 1;
            }
            else if ((TargetType == 4 || TargetType == 5) && bPrompts)
            {
                DrawMarkerPrompt(Helmet, Viewport, Owner, ScaleX, ScaleY, Helmet->bMarkerTextLastFrame);
                Shown = 1u << 20;
                bAny = 1;
            }
            else
            {
                bPickupPrompt = DrawPickupPrompt(Helmet, Viewport, Owner, ScaleX, ScaleY, Helmet->bPickupPromptTextLastFrame);
                if (bPickupPrompt)
                    SetSquadCommandPrompt(Helmet, 0);
                if (bPickupPrompt && bPrompts)
                {
                    Shown = 1u << 26;
                    bAny = 1;
                }
                else if (HUD->bShowCurrentObjective)
                {
                    DrawCurrentObjective(Helmet, Viewport, Owner, ScaleX, ScaleY, Helmet->bCurrentObjectiveTextLastFrame);
                    Shown = 1u << 19;
                    bAny = 1;
                }
            }
        }
        if (bAny)
            SetPromptShownFlags(Helmet, Shown);
        RestoreCanvas();
        DrawIncapacitatedMessage(Helmet, Viewport, Owner, ScaleX, ScaleY);
        DrawSquadStance(Helmet, Viewport, Owner, ScaleX, ScaleY);
    }
}

namespace
{
    // 0x000cf955. squad members behind the player and the tactical frame.
    void DrawTacticalOverlay(UHelmet* Helmet, UViewport* Viewport, APlayerController* Owner, FLOAT DeltaTime, FLOAT ScaleX, FLOAT ScaleY, UBOOL bFirstFrame)
    {
        static FLOAT OpenTime = 0.f;
        static FLOAT SpinAngle = 0.f;
        FCanvasUtil* Util = Viewport->Canvas->pCanvasUtil;
        APawn* Pawn = Owner->Pawn;
        FColor Color = ArgbColor(0x5cffffff);
        UMaterial* Icons = Helmet->LargeVisorIcons;
        const FLOAT V1 = 321.f / Icons->MaterialVSize();
        const FLOAT U2 = 39.f / Icons->MaterialUSize();
        const FLOAT V2 = 359.f / Icons->MaterialVSize();
        Util->SetIconColor(Color);
        if (Pawn->Squad && Pawn->Squad->SquadMembers.Num() > 1)
        {
            INT LeftCount = 0;
            INT RightCount = 0;
            const INT Count = Pawn->Squad->SquadMembers.Num();
            for (INT Index = 1; Index < Count; Index++)
            {
                APawn* Member = Owner->Pawn->Squad->SquadMembers[Index].Pawn;
                if (!Member)
                    continue;
                if (Member == Owner->Target)
                    Color = FColor(Member->EnhancedVisionColor.R, Member->EnhancedVisionColor.G, Member->EnhancedVisionColor.B, 0x5c);
                const AActor* Facing = (Pawn->IsA(APawn::StaticClass()) && Pawn->Controller) ? static_cast<AActor*>(Pawn->Controller) : Pawn;
                const FRotator ToMember = (Member->Location - Pawn->Location).Rotation();
                INT Yaw = Facing->Rotation.Yaw % 0xffff;
                if (Yaw < 0)
                    Yaw += 0xffff;
                INT Dir = ToMember.Yaw % 0xffff;
                if (Dir < 0)
                    Dir += 0xffff;
                INT Diff = Yaw - Dir;
                if (Diff < 0)
                    Diff += 0xffff;
                if (Diff >= 0xe000 || Diff <= 0x2000)
                    continue;
                const FColor TextColor(Member->EnhancedVisionColor.R, Member->EnhancedVisionColor.G, Member->EnhancedVisionColor.B, 0x5c);
                INT& Side = Diff < 0x8000 ? LeftCount : RightCount;
                Side++;
                const FLOAT Offset = Side == 2 ? -40.f : (Side == 3 ? 40.f : 0.f);
                const FLOAT Y = Offset + 274.260009765625f;
                const UBOOL bLeft = Diff < 0x8000;
                Util->DrawRotatedIcon(bLeft ? 16535.f : -16535.f, Icons, bLeft ? 100.f : 700.f, Y, bLeft ? 19.5f : -19.5f, 25.740001678466797f, 0.f,
                    V1, U2, V2, 1.f, 1.f);
                const FString Description = GetHudDescription(Member);
                Util->DrawString(static_cast<INT>(ScaleX * (bLeft ? 129.5f : 670.5f)), static_cast<INT>(Y * ScaleY), *Description, Helmet->Orbit15Font,
                    TextColor, ScaleX, ScaleY, true);
            }
        }

        if (bFirstFrame)
            OpenTime = 0.f;
        else if (OpenTime < 2.f)
            OpenTime += DeltaTime;

        UMaterial* Line = Helmet->TexTacticalLine;
        const FLOAT LineW = static_cast<FLOAT>(Line->MaterialUSize());
        const FLOAT LineH = static_cast<FLOAT>(Line->MaterialVSize());
        const FLOAT X = 63.f - LineW * 0.5f;
        const FLOAT Half = LineH * 0.5f;
        const FLOAT TopY = 182.f - Half;
        const FLOAT Hidden = OpenTime < 2.f ? LineH - OpenTime * 0.5f * LineH : 0.f;
        const FLOAT V = 1.f - Hidden / Line->MaterialVSize();
        Util->SetIconColor(Color);
        const FLOAT Shown = LineH - Hidden;
        const FLOAT MirrorX = 800.f - X;
        Util->DrawIcon(Line, X, TopY, LineW, Shown, 1.f, 0.f, 0.f, V);
        Util->DrawIcon(Line, MirrorX, TopY, -LineW, Shown, 1.f, 0.f, 0.f, V);
        const FLOAT BottomY = Half + 352.f;
        Util->DrawIcon(Line, X, BottomY, LineW, Hidden - LineH, 1.f, 0.f, 0.f, V);
        Util->DrawIcon(Line, MirrorX, BottomY, -LineW, Hidden - LineH, 1.f, 0.f, 0.f, V);

        UMaterial* Graphic = Helmet->TexTacticalGraphic;
        const FLOAT GraphicW = static_cast<FLOAT>(Graphic->MaterialUSize());
        const FLOAT GraphicH = static_cast<FLOAT>(Graphic->MaterialVSize());
        SpinAngle += DeltaTime * 32768.f;
        if (SpinAngle >= 65535.f)
            SpinAngle -= 65535.f;
        Util->DrawRotatedIcon(SpinAngle, Graphic, 100.f, 140.f, GraphicW, GraphicH, 0.f, 0.f, 1.f, 1.f, 1.f, 1.f);
    }
}

namespace
{
    // 0x00042244. each channel added and saturated.
    FColor AddColors(FColor A, FColor B)
    {
        const auto Add = [](BYTE X, BYTE Y) { const INT Sum = X + Y; return static_cast<BYTE>(Sum > 255 ? 255 : Sum); };
        return FColor(Add(A.B, B.B), Add(A.G, B.G), Add(A.R, B.R), Add(A.A, B.A));
    }

    // 0x000ce8be. the menu shown when dead and waiting for the squad.
    void DrawIncapacitatedMenu(UHelmet* Helmet, UViewport* Viewport, FLOAT ScaleX, FLOAT ScaleY, UBOOL bShownLastFrame)
    {
        static INT ChosenItem = -1;
        static UBOOL bUpHeld = 0;
        static UBOOL bDownHeld = 0;
        static UBOOL bSelectHeld = 0;
        const UBOOL bFrench = FString(UObject::GetLanguage()).Caps() == TEXT("FRT");
        FCanvasUtil* Util = Viewport->Canvas->pCanvasUtil;
        AHUD* HUD = Viewport->Actor->myHUD;
        const FLOAT Time = Viewport->Actor->Level->TimeSeconds;
        if (!bShownLastFrame)
            ChosenItem = -1;
        const UBOOL bHasSaves = Viewport->Actor->CachedNumSaves > 0;
        const INT LastItem = (bHasSaves ? 1 : 0) + 1;

        // pc (engine 0x1042f2c0): the up and down arrows (0x26, 0x28) and enter (0x0d), KeyDown inlined. the xbox's
        // (0x000ce8be) reads the dpad (0xd0, 0xd1) and a (200). port: the pad's keys still work, for a controller.
        UInput* Input = Viewport->Input;
        const UBOOL bUp = Input->KeyDown(0x26) || Input->KeyDown(0xd0);
        const UBOOL bDown = Input->KeyDown(0x28) || Input->KeyDown(0xd1);
        const UBOOL bSelect = Input->KeyDown(0x0d) || Input->KeyDown(200);
        if (!bUp)
        {
            bUpHeld = 0;
        }
        else if (!bUpHeld)
        {
            if (--Helmet->IncapMenuSelectedItem < 0)
                Helmet->IncapMenuSelectedItem = LastItem;
            HelmetPlaySound(HUD, HUD->IncapMenuChange, 0);
            bUpHeld = 1;
        }
        if (!bDown)
        {
            bDownHeld = 0;
        }
        else if (!bDownHeld)
        {
            if (LastItem < ++Helmet->IncapMenuSelectedItem)
                Helmet->IncapMenuSelectedItem = 0;
            HelmetPlaySound(HUD, HUD->IncapMenuChange, 0);
            bDownHeld = 1;
        }
        if (!bSelect)
        {
            bSelectHeld = 0;
        }
        else if (!bSelectHeld)
        {
            bSelectHeld = 1;
            HelmetPlaySound(HUD, HUD->IncapMenuSelect, 0);
            if (HUD->PlayerOwner && HUD->PlayerOwner->Pawn && HUD->PlayerOwner->Pawn->Squad)
            {
                APawn* Pawn = HUD->PlayerOwner->Pawn;
                if (Helmet->IncapMenuSelectedItem == 0)
                {
                    Pawn->Squad->IncapMaintainOrders(Pawn);
                    ChosenItem = 0;
                }
                else if (Helmet->IncapMenuSelectedItem == 1)
                {
                    Pawn->Squad->IncapReviveSquadLeader(Pawn);
                    ChosenItem = 1;
                }
                else if (Helmet->IncapMenuSelectedItem == 2)
                {
                    HUD->PlayerOwner->eventClientShowSingularMenu(FString(TEXT("XInterfaceCTMenus.CTIncapLoadConfirmMenu")), FString(TEXT("")));
                }
            }
        }

        const FLOAT Width = bFrench ? 377.5f : 357.5f;
        const FLOAT CapLeft = ((Width - 70.f) * 0.5f + 70.f) - 10.f;
        const FLOAT CapX1 = CapLeft * ScaleX;
        const FLOAT CapX2 = (CapLeft + 20.f) * ScaleX;
        UMaterial* Icons = Helmet->CloneVisorIcons;
        const FColor CapColor = ArgbColor(0xc0a4c8d0);
        Util->DrawTile(CapX1, ScaleY * 207.5f, CapX2, ScaleY * 217.5f, 243.f, 222.f, 255.f, 207.f, 0.f, Icons, CapColor);

        const FLOAT ItemX1 = ScaleX * 70.f;
        const FLOAT ItemX2 = Width * ScaleX;
        const INT TextX = static_cast<INT>(ScaleX * 80.f);
        const FLOAT TextScaleX = ScaleX * 0.699999988079071f;
        const FLOAT TextScaleY = ScaleY * 0.699999988079071f;
        const auto DrawItem = [&](INT Item, FLOAT Y1, FLOAT Y2, FLOAT TextY, const FString& Text)
        {
            const UBOOL bSelected = Helmet->IncapMenuSelectedItem == Item;
            DWORD TileBits = bSelected ? 0xc0ffffff : 0x5c808080;
            DWORD TextBits = bSelected ? 0xc0000000 : 0x5cffffff;
            if (ChosenItem == Item)
            {
                const DWORD Alpha = static_cast<BYTE>(static_cast<INT>((sin(Time * 10.0) + 1.0) * 128.0));
                TileBits = (TileBits & 0xffffff) | (Alpha << 24);
                TextBits = (TextBits & 0xffffff) | (Alpha << 24);
            }
            Util->DrawTile(ItemX1, ScaleY * Y1, ItemX2, ScaleY * Y2, 5.f, 96.f, 5.f, 96.f, 0.f, Helmet->IncapMenuButton, ArgbColor(TileBits));
            Util->DrawString(TextX, static_cast<INT>(ScaleY * TextY), *Text, Helmet->Orbit15Font, ArgbColor(TextBits), TextScaleX, TextScaleY, false);
        };
        DrawItem(0, 222.5f, 247.5f, 226.5f, Helmet->IncapMenuMaintainText);
        DrawItem(1, 252.5f, 277.5f, 256.5f, Helmet->IncapMenuRecallText);
        FLOAT BottomY = 277.5f;
        if (bHasSaves)
        {
            BottomY = 307.5f;
            DrawItem(2, 282.5f, 307.5f, 286.5f, Helmet->IncapMenuReloadPCText);
        }
        Util->DrawTile(CapX1, (BottomY + 5.f) * ScaleY, CapX2, (BottomY + 5.f + 10.f) * ScaleY, 243.f, 207.f, 255.f, 222.f, 0.f, Icons, CapColor);
    }

    // 0x000d0085. the scrolling text columns while incapacitated.
    void DrawIncapacitatedScreen(UHelmet* Helmet, FLOAT DeltaTime, UViewport* Viewport, FLOAT ScaleX, FLOAT ScaleY, UBOOL bShownLastFrame)
    {
        static FLOAT Scroll = 0.f;
        Scroll += DeltaTime;
        INT Height = static_cast<INT>(Scroll * 8.f) * 8;
        FLOAT Offset = 0.f;
        UTexture* Column = Helmet->TexText01;
        if (Height > 0x90)
        {
            Offset = static_cast<FLOAT>(Height - 0x90);
            const FLOAT Wrap = static_cast<FLOAT>(Column->VSize + 0x90);
            Height = 0x90;
            if (Wrap < Offset)
                Offset -= Wrap;
        }
        FCanvasUtil* Util = Viewport->Canvas->pCanvasUtil;
        const FLOAT Width = static_cast<FLOAT>(Column->USize);
        const FLOAT Top = ScaleY * 100.f;
        const FLOAT Bottom = static_cast<FLOAT>(Height) * ScaleY + Top;
        const FColor Color = ArgbColor(0x5cffffff);
        // the xbox also has a right hand column behind a flag nothing sets
        const FLOAT Left = ScaleX * 585.f;
        Util->DrawTile(Left, Top, Width * ScaleX + Left, Bottom, 0.f, Offset, Width, static_cast<FLOAT>(Height) + Offset, 0.f, Column, Color);
        if (Viewport->Actor->Pawn->Health <= 0.f)
            DrawIncapacitatedMenu(Helmet, Viewport, ScaleX, ScaleY, bShownLastFrame);
    }
}

// 0x000d1672. the status display for split screen and the views without the full visor.
static void DrawHelmetStatus(UHelmet* Helmet, UViewport* Viewport)
{
    const FString Language = FString(UObject::GetLanguage()).Caps();
    const UBOOL bFrench = Language == TEXT("FRT");
    const UBOOL bGerman = Language == TEXT("DET");
    const UBOOL bItalian = Language == TEXT("ITT");
    const UBOOL bSpanish = Language == TEXT("EST");

    APlayerController* Actor = Viewport->Actor;
    AHUD* HUD = Actor->myHUD;
    if (HUD && HUD->PlayerOwner && (!HUD->PlayerOwner->Pawn || HUD->PlayerOwner->Pawn->eventIsDeadOrIncapacitated()) && GEngine->Audio)
    {
        if (Helmet->PlayingShieldChargeSound)
        {
            HelmetStopSound(HUD, HUD->ShieldRecharging, 0.f);
            Helmet->PlayingShieldChargeSound = 0;
        }
        if (Helmet->PlayingHealthChargeSound)
        {
            HelmetStopSound(HUD, HUD->HealthRecharging, 0.f);
            Helmet->PlayingHealthChargeSound = 0;
        }
    }
    if (Actor->bBehindView || !HUD)
        return;
    APlayerController* Owner = HUD->PlayerOwner;
    APawn* Pawn = Owner->Pawn;
    if (!Pawn || !Owner->XLevel)
        return;

    const FLOAT Time = Actor->Level->TimeSeconds;
    if (Helmet->LastTime < 0.f)
        Helmet->LastTime = Time;
    if (Time < Helmet->LastTime)
        Helmet->LastTime = Time;
    const FLOAT DeltaTime = Time - Helmet->LastTime;
    const UBOOL bSplit = static_cast<UClient*>(Viewport->GetOuter())->Viewports.Num() > 1;
    const UBOOL bVisor = !bSplit && Owner->bVisor && Actor->Level->NetMode == 0;

    UpdateSplats(Helmet, Viewport);

    UBOOL bSniper = 0;
    UBOOL bBowcaster = 0;
    UBOOL bZoomed = 0;
    if (Pawn->Weapon)
    {
        const FString WeaponName(Pawn->Weapon->GetClass()->GetName());
        if (WeaponName == TEXT("DC17mSniper") || WeaponName == TEXT("DC17mSniperMP"))
        {
            bSniper = 1;
            if (Owner->FovAngle < 85.f)
            {
                bZoomed = 1;
                SetSquadCommandPrompt(Helmet, 0);
            }
        }
        else if ((WeaponName == TEXT("Bowcaster") || WeaponName == TEXT("BowcasterMP")) && Owner->FovAngle < 85.f)
        {
            bBowcaster = 1;
            bZoomed = 1;
            SetSquadCommandPrompt(Helmet, 0);
        }
    }

    Helmet->bInTacticalVisionMode = 0;
    if (Pawn->CurrentUserVisionMode == 1)
        Helmet->bInTacticalVisionMode = 1;

    UCanvas* Canvas = Viewport->Canvas;
    if (!Canvas->pCanvasUtil)
        Canvas->pCanvasUtil = new FCanvasUtil(&Viewport->RenderTarget, Viewport->RI);
    FCanvasUtil* Util = Canvas->pCanvasUtil;
    if (!bVisor)
        Util->bCurvedSurface = 1;
    // port: the canvas width, which is the 4:3 layout width on a wide screen. the visor status goes to the target the
    // helmet glass maps across its whole width, so it keeps the full width as on the xbox, without re-anchoring.
    const FLOAT LayoutW = bVisor ? static_cast<FLOAT>(Viewport->SizeX) : static_cast<FLOAT>(Viewport->Canvas->SizeX);
    if (bVisor)
        Util->PortSetLayout(LayoutW, static_cast<FLOAT>(Viewport->SizeX));
    const FLOAT CanvasW = 800.0f / LayoutW;
    const FLOAT CanvasH = 600.0f / Viewport->SizeY;
    const FLOAT ScaleX = 1.f / CanvasW;
    const FLOAT ScaleY = 1.f / CanvasH;
    Util->SetIconCanvasScale(CanvasW, CanvasH);
    Util->IconZ = 0.f;
    FLOAT TextScaleX = ScaleX;
    if (bFrench || bGerman || bItalian)
        TextScaleX = ScaleX * 0.75f;

    UMaterial* Icons = Helmet->CloneVisorIcons;
    UMaterial* MPIcons = Helmet->MPVisorIcons;
    const auto SinAlpha = [&](FLOAT Freq) { return static_cast<BYTE>(static_cast<INT>(sin(Time * static_cast<DOUBLE>(Freq)) * 200.0 + 55.0)); };
    const auto PulseAlpha = [&](FLOAT Freq) { return static_cast<BYTE>(static_cast<INT>((sin(Time * static_cast<DOUBLE>(Freq)) + 1.0) * 128.0)); };
    const auto WithAlpha = [](DWORD Rgb, BYTE Alpha) { return ArgbColor((Rgb & 0xffffff) | (static_cast<DWORD>(Alpha) << 24)); };
    const auto DrawCenteredText = [&](const FString& Text, FLOAT Y, FColor Color)
    {
        Util->DrawString(static_cast<INT>(ScaleX * 400.f), static_cast<INT>(ScaleY * Y), *Text, Helmet->Orbit15Font, Color, TextScaleX, ScaleY, true);
    };

    static INT LastVisionMode = Pawn->CurrentUserVisionMode;
    UBOOL bShowVisionText = 0;
    if (Pawn->CurrentUserVisionMode != 0)
    {
        if (Pawn->CurrentUserVisionMode == LastVisionMode)
        {
            if (Helmet->ElapsedVisorModeSwitchTime <= Helmet->VisorModeTextTime)
            {
                Helmet->ElapsedVisorModeSwitchTime += DeltaTime;
                if (Helmet->ElapsedVisorModeSwitchTime <= Helmet->VisorModeTextTime)
                    bShowVisionText = !Owner->Pawn->bIncapacitated;
            }
        }
        else
        {
            Helmet->ElapsedVisorModeSwitchTime = 0.f;
            bShowVisionText = 1;
        }
    }
    LastVisionMode = Pawn->CurrentUserVisionMode;
    if (bShowVisionText)
    {
        const FLOAT Alpha = Helmet->ElapsedVisorModeSwitchTime < Helmet->PromptFadeInTime
            ? Helmet->ElapsedVisorModeSwitchTime / Helmet->PromptFadeInTime * 220.f : 220.f;
        const FColor Color = WithAlpha(0xa4c8d0, static_cast<BYTE>(static_cast<INT>(Alpha)));
        if (LastVisionMode == 1)
            DrawCenteredText(Helmet->TacticalVisionModeText, 503.0f, Color);
        else if (LastVisionMode == 2)
            DrawCenteredText(Helmet->LowLightVisionModeText, 503.0f, Color);
    }

    UBOOL bInitSequence = Helmet->bDoInitSequence;
    if (HUD->GameTypeMaterial)
        bInitSequence = 0;
    UBOOL bInitRunning = 0;
    if (Helmet->InitTime < Helmet->ShieldInitEnd || Helmet->InitTime < Helmet->HealthInitEnd || Helmet->InitTime < Helmet->SquadInitEnd)
    {
        Helmet->InitTime += DeltaTime;
        bInitRunning = 1;
    }

    // health
    FLOAT Health = Pawn->Health / Pawn->MaxHealth;
    if (Health < 0.f)
        Health = 0.f;
    if (bInitSequence)
    {
        const FLOAT Init = Helmet->InitTime;
        if (Init <= Helmet->HealthInitStart)
            Health = 0.f;
        else if (Init < Helmet->HealthInitEnd && !bShowVisionText)
        {
            Health = (Init - Helmet->HealthInitStart) / (Helmet->HealthInitEnd - Helmet->HealthInitStart) * Health;
            DrawCenteredText(Helmet->HealthInitText, 503.0f, WithAlpha(0xa4c8d0, PulseAlpha(10.f)));
        }
    }
    const INT Level = Pawn->CalcHealthLevel(Health);
    if (Level < Helmet->LastHealthLevel)
        Helmet->HealthFlashTime = Helmet->HealthFlashDuration;
    if (Helmet->HealthFlashTime > 0.f)
    {
        Helmet->HealthFlashTime -= GUnknown462114;
        if (Helmet->HealthFlashTime < 0.f)
            Helmet->HealthFlashTime = 0.f;
    }
    DWORD HealthRgb = 0;
    switch (Level)
    {
    case 0: HealthRgb = 0xffff5e48; break;
    case 1: HealthRgb = 0xfff68b1f; break;
    case 2: HealthRgb = 0xfffffa6e; break;
    case 3: HealthRgb = 0xff48ff48; break;
    }
    FColor HealthColor = ArgbColor(HealthRgb);
    if (Helmet->HealthFlashTime > 0.f)
    {
        // both builds work this out in x87, unrounded
        const BYTE Flash = static_cast<BYTE>(static_cast<INT>(static_cast<DOUBLE>(Helmet->HealthFlashTime) / Helmet->HealthFlashDuration * -15.0));
        HealthColor = AddColors(HealthColor, FColor(Flash, Flash, Flash, 0));
    }
    if (Helmet->bBlinkHealth)
    {
        Helmet->ElapsedHealthBlinkTime += DeltaTime;
        if (Helmet->ElapsedHealthBlinkTime <= Helmet->HealthBlinkTime)
            HealthColor.A = SinAlpha(5.f);
        else
            Helmet->bBlinkHealth = 0;
    }
    if (Level == 1)
    {
        if (!bInitRunning && !Owner->Pawn->bIncapacitated)
        {
            HealthColor.A = SinAlpha(2.5f);
            if (!bShowVisionText)
                DrawCenteredText(Helmet->HealthCriticalText, bVisor ? 503.0f : 523.0f, HealthColor);
        }
    }
    else if (Level == 0 && !bInitRunning)
    {
        HealthColor.A = SinAlpha(5.f);
    }
    if (bVisor)
    {
        const INT Flash = static_cast<INT>(Helmet->HealthFlashTime * 10.f);
        Util->SetIconColor(ArgbColor(0x82ffffff));
        const FLOAT OuterH = static_cast<FLOAT>(Flash + 0x50);
        const FLOAT LeftW = static_cast<FLOAT>(Flash + 0x4b);
        const FLOAT RightW = static_cast<FLOAT>(Flash - 0x4b);
        Util->DrawIcon(Icons, 171.0f, 517.0f, LeftW, OuterH, 0.70703125f, 0.185546875f, 1.f, 0.34765625f);
        Util->DrawIcon(Icons, 629.0f, 517.0f, RightW, OuterH, 0.70703125f, 0.185546875f, 1.f, 0.34765625f);
        Util->SetIconColor(HealthColor);
        const FLOAT InnerH = static_cast<FLOAT>(Flash + 0x38);
        Util->DrawIcon(Icons, 171.0f, 458.0f, LeftW, InnerH, 0.70703125f, 0.0703125f, 1.f, 0.185546875f);
        Util->DrawIcon(Icons, 629.0f, 458.0f, RightW, InnerH, 0.70703125f, 0.0703125f, 1.f, 0.185546875f);
        FLOAT Empty = static_cast<FLOAT>(static_cast<INT>((1.f - Health) * 11.0f)) * 0.09090909361839294f * 55.0f;
        if (Empty == 0.f && Health < 1.f)
            Empty = 5.f;
        const FLOAT FillY = static_cast<FLOAT>(static_cast<INT>(Empty + 460.0f));
        const FLOAT FillV = (Empty + 181.0f) * 0.001953125f;
        const FLOAT FillH = static_cast<FLOAT>(Flash + 0x36) - Empty;
        Util->DrawIcon(Icons, 171.0f, FillY, static_cast<FLOAT>(Flash + 0x3b), FillH, 0.70703125f, FillV, 0.9375f, 0.4609375f);
        Util->DrawIcon(Icons, 629.0f, FillY, static_cast<FLOAT>(Flash - 0x3b), FillH, 0.70703125f, FillV, 0.9375f, 0.4609375f);
    }
    else
    {
        const INT BarX = bSplit ? 0x49 : 0x35;
        const INT BarY = bSplit ? 0x1b5 : 0x1e7;
        Util->SetIconColor(WithAlpha(0xffffff, Helmet->bBlinkHealth ? SinAlpha(5.f) : 0xff));
        Util->DrawIcon(MPIcons, static_cast<FLOAT>(BarX), static_cast<FLOAT>(BarY), 178.0f, 62.0f, 0.f, 0.328125f, 0.78515625f, 0.609375f);
        FLOAT Empty = static_cast<FLOAT>(static_cast<INT>((1.f - Health) * 23.0f)) * 0.043478261679410934f * 165.0f;
        if (Empty == 0.f && Health < 1.f)
            Empty = 7.17391300201416f;
        const FLOAT SplitU = (Empty * 0.6969696879386902f + 68.0f) * 0.00390625f;
        const BYTE BackAlpha = Helmet->bBlinkHealth ? static_cast<BYTE>(static_cast<INT>((sin(Time * 5.0) + 1.0) * 100.0)) : 200;
        Util->SetIconColor(WithAlpha(0x646464, BackAlpha));
        if (Empty > 0.f)
            Util->DrawIcon(Icons, static_cast<FLOAT>(BarX + 8), static_cast<FLOAT>(BarY + 0x24), Empty, 21.0f, 0.265625f, 0.9609375f, SplitU, 0.982421875f);
        Util->SetIconColor(HealthColor);
        if (Health > 0.f)
            Util->DrawIcon(Icons, static_cast<FLOAT>(BarX + 8) + Empty, static_cast<FLOAT>(BarY + 0x24), 165.0f - Empty, 21.0f, SplitU, 0.9609375f, 0.7109375f,
                0.982421875f);
    }

    // health charge sounds
    if (Health < 1.f && Health > Helmet->LastHealth)
    {
        if (GEngine->Audio && !Helmet->PlayingHealthChargeSound)
        {
            HelmetPlaySound(HUD, HUD->HealthRecharging, 2);
            Helmet->PlayingHealthChargeSound = 1;
        }
    }
    else if (Health == 1.f || Health < Helmet->LastHealth)
    {
        if (GEngine->Audio && Helmet->PlayingHealthChargeSound)
        {
            HelmetStopSound(HUD, HUD->HealthRecharging, 0.5f);
            Helmet->PlayingHealthChargeSound = 0;
            HelmetPlaySound(HUD, HUD->HealthCharged, 0);
        }
    }
    else if (GEngine->Audio && Helmet->PlayingHealthChargeSound)
    {
        HelmetStopSound(HUD, HUD->HealthRecharging, 0.f);
        Helmet->PlayingHealthChargeSound = 0;
    }
    Helmet->LastHealth = Health;
    Helmet->LastHealthLevel = Level;

    // visor only: the compass strip
    if (bVisor)
    {
        if (Pawn->HealthLevel < 3 || Helmet->HealthFlashTime > 0.f)
        {
            if (Pawn->HealthLevel < 2)
            {
                // pc (engine 0x10430b60): the sine of the angle rounded to a float times the sine of the unrounded
                // angle, in x87. the xbox's (0x000d1672) squares the sine of the unrounded angle.
                const FLOAT Angle = GUnknown462110 * 2.5f;
                HealthColor.A = static_cast<BYTE>(static_cast<INT>(sin(Angle) * sin(GUnknown462110 * 2.5) * 105.0 + 150.0));
            }
            else
                HealthColor.A = 0xa5;
            Util->SetIconColor(HealthColor);
        }
        else
            Util->SetIconColor(ArgbColor(0x82ffffff));
        Util->DrawIcon(Icons, 5.f, 22.0f, 112.0f, 432.0f, 0.f, 0.f, 0.5546875f, 0.86328125f);
        Util->DrawIcon(Icons, 795.0f, 22.0f, -112.0f, 432.0f, 0.f, 0.f, 0.5546875f, 0.86328125f);
        Util->DrawIcon(Icons, 106.0f, 22.0f, 86.0f, 19.0f, 0.55859375f, 0.f, 0.89453125f, 0.037109375f);
        Util->DrawIcon(Icons, 694.0f, 22.0f, -86.0f, 19.0f, 0.55859375f, 0.f, 0.89453125f, 0.037109375f);

        const AActor* Facing = (Pawn->IsA(APawn::StaticClass()) && Pawn->Controller) ? static_cast<AActor*>(Pawn->Controller) : Pawn;
        const FLOAT Heading = static_cast<FLOAT>(Facing->Rotation.Yaw % 0xffff) * 9.999999747378752e-05f;
        static FLOAT SmoothHeading = Heading;
        if (Heading > SmoothHeading)
        {
            SmoothHeading += DeltaTime * 3.f;
            if (SmoothHeading >= Heading)
                SmoothHeading = Heading;
        }
        else if (Heading < SmoothHeading)
        {
            SmoothHeading -= DeltaTime * 3.f;
            if (SmoothHeading <= Heading)
                SmoothHeading = Heading;
        }
        Util->DrawIcon(Helmet->TexCompassGraphic, 194.0f, 25.0f, 414.0f, 11.0f, SmoothHeading, 0.f,
            414.0f / static_cast<FLOAT>(Helmet->TexCompassGraphic->USize) + SmoothHeading, 1.f);
    }

    // shields
    FLOAT Shield = Pawn->Shields / Pawn->MaxShields;
    if (bInitSequence)
    {
        const FLOAT Init = Helmet->InitTime;
        if (Init <= Helmet->ShieldInitStart)
            Shield = 0.f;
        else if (Init < Helmet->ShieldInitEnd && !bShowVisionText)
        {
            Shield = (Init - Helmet->ShieldInitStart) / (Helmet->ShieldInitEnd - Helmet->ShieldInitStart) * Shield;
            DrawCenteredText(Helmet->ShieldInitText, 503.0f, WithAlpha(0xa4c8d0, PulseAlpha(10.f)));
        }
    }
    if (Shield < Helmet->LastShield)
        Helmet->ShieldFlashTime = Helmet->ShieldFlashDuration;
    if (Helmet->ShieldFlashTime > 0.f)
    {
        Helmet->ShieldFlashTime -= GUnknown462114;
        if (Helmet->ShieldFlashTime < 0.f)
            Helmet->ShieldFlashTime = 0.f;
    }
    FColor ShieldColor = ArgbColor(0xffffffff);
    if (Helmet->bBlinkShields)
    {
        Helmet->ElapsedShieldsBlinkTime += DeltaTime;
        if (Helmet->ElapsedShieldsBlinkTime <= Helmet->ShieldsBlinkTime)
            ShieldColor.A = SinAlpha(5.f);
        else
            Helmet->bBlinkShields = 0;
    }
    if (Helmet->ShieldFlashTime > 0.f && Shield <= Helmet->LastShield)
    {
        // both builds work this out in x87, unrounded
        const BYTE Flash = static_cast<BYTE>(-1 - static_cast<INT>(static_cast<DOUBLE>(Helmet->ShieldFlashTime) / Helmet->ShieldFlashDuration * 155.0));
        ShieldColor.B = Flash;
        ShieldColor.G = Flash;
    }
    const FColor ShieldFill = ShieldColor;
    if (!bVisor)
    {
        const INT BarX = bSplit ? 0x49 : 0x35;
        const INT BarY = bSplit ? 0x1ba : 0x1ec;
        const BYTE FrameAlpha = Helmet->bBlinkShields ? SinAlpha(5.f) : 0xff;
        Util->SetIconColor(WithAlpha(0xffffff, FrameAlpha));
        const FLOAT Left = static_cast<FLOAT>(static_cast<INT>(static_cast<FLOAT>(BarX) + 17.0f));
        const FLOAT Filled = Shield * 154.0f;
        const FLOAT Unfilled = 154.0f - Filled;
        if (Unfilled > 0.f)
            Util->SetIconColor(ShieldColor);
        if (Filled > 0.f)
        {
            Util->SetIconColor(ShieldFill);
            const FLOAT Y = static_cast<FLOAT>(static_cast<INT>(static_cast<FLOAT>(BarY + 4)));
            const FLOAT X = Left + Unfilled;
            Util->DrawIcon(Icons, X, Y, Filled, 21.0f, 0.6171875f, 0.13671875f, 0.6328125f, 0.171875f);
            Util->DrawIcon(Icons, X - 8.f, Y, 8.f, 21.0f, 0.5859375f, 0.13671875f, 0.6171875f, 0.171875f);
        }
    }
    else
    {
        const INT Flash = static_cast<INT>(Helmet->ShieldFlashTime * 6.f);
        const FLOAT Filled = Shield * 163.0f;
        const FLOAT Unfilled = 163.0f - Filled;
        const INT Y = -Flash;
        const FLOAT BarH = static_cast<FLOAT>(Flash * 2 + 0x12);
        const FLOAT BarTop = static_cast<FLOAT>(Y + 0x1ca);
        Util->SetIconColor(ShieldColor);
        Util->DrawIcon(Icons, 0.f, BarTop, 163.0f, BarH, 0.64453125f, 0.298828125f, 0.66015625f, 0.33984375f);
        Util->DrawIcon(Icons, 163.0f, BarTop, 13.0f, BarH, 0.640625f, 0.298828125f, 0.69921875f, 0.33984375f);
        const FLOAT MiddleY = static_cast<FLOAT>(Y + 0x1dd);
        Util->DrawIcon(Icons, 163.0f, MiddleY, 13.0f, 9.0f, 0.640625f, 0.34375f, 0.69921875f, 0.35546875f);
        Util->SetIconColor(ShieldColor);
        Util->DrawIcon(Icons, 800.0f, BarTop, -163.0f, BarH, 0.64453125f, 0.298828125f, 0.66015625f, 0.33984375f);
        Util->DrawIcon(Icons, 637.0f, BarTop, -13.0f, BarH, 0.640625f, 0.298828125f, 0.69921875f, 0.33984375f);
        Util->DrawIcon(Icons, 637.0f, MiddleY, -13.0f, 9.0f, 0.640625f, 0.34375f, 0.69921875f, 0.35546875f);
        FColor Fill = ArgbColor(0xffffffff);
        if (Helmet->bBlinkShields)
            Fill.A = SinAlpha(5.f);
        if (Filled > 0.f)
        {
            Util->SetIconColor(Fill);
            const FLOAT FillH = static_cast<FLOAT>(Flash * 2 + 0x10);
            const FLOAT A = Filled - 4.f;
            Util->DrawIcon(Icons, Unfilled, BarTop, A, FillH, 0.64453125f, 0.359375f, 0.66015625f, 0.3984375f);
            const FLOAT B = Unfilled - 18.0f;
            Util->DrawIcon(Icons, B, BarTop, 18.0f, FillH, 0.5859375f, 0.359375f, 0.640625f, 0.3984375f);
            Util->DrawIcon(Icons, 159.0f, BarTop, 13.0f, FillH, 0.640625f, 0.359375f, 0.69921875f, 0.3984375f);
            const FLOAT MirrorA = 4.f - Filled;
            const FLOAT MirrorX = 800.0f - Unfilled;
            Util->DrawIcon(Icons, MirrorX, BarTop, MirrorA, FillH, 0.64453125f, 0.359375f, 0.66015625f, 0.3984375f);
            const FLOAT MirrorB = MirrorX + 18.0f;
            Util->DrawIcon(Icons, MirrorB, BarTop, -18.0f, FillH, 0.5859375f, 0.359375f, 0.640625f, 0.3984375f);
            Util->DrawIcon(Icons, 641.0f, BarTop, -13.0f, FillH, 0.640625f, 0.359375f, 0.69921875f, 0.3984375f);
            Util->SetIconColor(ShieldFill);
            const FLOAT GlowH = static_cast<FLOAT>(Flash * 2 + 9);
            const FLOAT GlowTop = static_cast<FLOAT>(Y + 0x1d1);
            Util->DrawIcon(Icons, Unfilled + 2.f, GlowTop, A, GlowH, 0.64453125f, 0.373046875f, 0.66015625f, 0.3984375f);
            Util->DrawIcon(Icons, B + 2.f, GlowTop, 18.0f, GlowH, 0.5859375f, 0.373046875f, 0.640625f, 0.3984375f);
            Util->DrawIcon(Icons, 161.0f, GlowTop, 13.0f, GlowH, 0.640625f, 0.373046875f, 0.69921875f, 0.3984375f);
            Util->DrawIcon(Icons, MirrorX - 2.f, GlowTop, MirrorA, GlowH, 0.64453125f, 0.373046875f, 0.66015625f, 0.3984375f);
            Util->DrawIcon(Icons, MirrorB - 2.f, GlowTop, -18.0f, GlowH, 0.5859375f, 0.373046875f, 0.640625f, 0.3984375f);
            Util->DrawIcon(Icons, 639.0f, GlowTop, -13.0f, GlowH, 0.640625f, 0.373046875f, 0.69921875f, 0.3984375f);
        }
    }

    // shield charge sounds
    if (Shield < 1.f && Shield > Helmet->LastShield)
    {
        if (GEngine->Audio && !Helmet->PlayingShieldChargeSound)
        {
            HelmetPlaySound(HUD, HUD->ShieldRecharging, 2);
            Helmet->PlayingShieldChargeSound = 1;
        }
    }
    else if (Shield == 1.f || Shield < Helmet->LastShield)
    {
        if (GEngine->Audio && Helmet->PlayingShieldChargeSound)
        {
            HelmetStopSound(HUD, HUD->ShieldRecharging, 0.5f);
            Helmet->PlayingShieldChargeSound = 0;
            HelmetPlaySound(HUD, HUD->ShieldCharged, 0);
        }
    }
    else if (GEngine->Audio && Helmet->PlayingShieldChargeSound)
    {
        HelmetStopSound(HUD, HUD->ShieldRecharging, 0.f);
        Helmet->PlayingShieldChargeSound = 0;
    }
    Helmet->LastShield = Shield;
    if (bVisor)
    {
        Util->SetIconColor(ShieldColor);
        Util->DrawIcon(Icons, 0.f, 14.0f, 381.0f, 10.f, 0.58203125f, 0.05078125f, 0.61328125f, 0.072265625f);
        Util->DrawIcon(Icons, 381.0f, 14.0f, 9.0f, 10.f, 0.68359375f, 0.05078125f, 0.71484375f, 0.072265625f);
        Util->DrawIcon(Icons, 800.0f, 14.0f, -381.0f, 10.f, 0.58203125f, 0.05078125f, 0.61328125f, 0.072265625f);
        Util->DrawIcon(Icons, 419.0f, 14.0f, -9.0f, 10.f, 0.68359375f, 0.05078125f, 0.71484375f, 0.072265625f);
    }

    // squad members
    const INT SquadBaseY = bVisor ? 0x194 : 0x1b2;
    if (Pawn->Squad)
    {
        const INT MemberCount = Pawn->Squad->SquadMembers.Num();
        if (bInitSequence && Helmet->InitTime > Helmet->SquadInitStart && MemberCount != 0 && Helmet->InitTime < Helmet->SquadInitEnd && !bShowVisionText)
            DrawCenteredText(Helmet->SquadInitText, 503.0f, WithAlpha(0xa4c8d0, PulseAlpha(10.f)));

        // true while this slot has not faded in yet
        const auto SlotHidden = [&](INT Index)
        {
            return (Helmet->InitTime - Helmet->SquadInitStart) / Index < (Helmet->SquadInitEnd - Helmet->SquadInitStart) * 0.25f * (Index - 1);
        };

        for (INT Index = 1; Index < MemberCount; Index++)
        {
            APawn* Member = Owner->Pawn->Squad->SquadMembers[Index].Pawn;
            INT Slot = Member ? Member->SquadHUDSlot : -1;
            if (Slot < 1)
                Slot = Index;
            FLOAT Alpha = 240.0f;
            if (Helmet->InitTime <= Helmet->SquadInitStart)
            {
                if (bInitSequence)
                    continue;
            }
            else if (bInitSequence && Helmet->InitTime < Helmet->SquadInitEnd)
            {
                if (SlotHidden(Index))
                    continue;
                Alpha = static_cast<FLOAT>(sin(Time * 5.0) * 200.0 + 55.0);
            }
            if (Helmet->bBlinkSquad)
            {
                Helmet->ElapsedSquadBlinkTime += DeltaTime;
                if (Helmet->ElapsedSquadBlinkTime <= Helmet->SquadBlinkTime)
                    Alpha = static_cast<FLOAT>(sin(Time * 5.0) * 200.0 + 55.0);
                else
                    Helmet->bBlinkSquad = 0;
            }
            FLOAT V1 = 0.69140625f;
            FLOAT V2 = 0.7734375f;
            if (Owner->Target == Member || (Owner->TargetMarker && Member->SquadMarker == Owner->TargetMarker))
            {
                Util->SetIconColor(WithAlpha(0xffffff, static_cast<BYTE>(static_cast<INT>(sin(Time * 10.0) * 10.0 + 240.0))));
                V1 = 0.78125f;
                V2 = 0.861328125f;
            }
            else
            {
                Util->SetIconColor(WithAlpha(0xffffff, static_cast<BYTE>(static_cast<INT>(Alpha))));
            }
            Util->DrawIcon(Icons, static_cast<FLOAT>(Slot * 0x28 + 0x23), static_cast<FLOAT>(SquadBaseY + 10), 43.0f, 40.0f, 0.578125f, V1, 0.75f, V2);
        }

        for (INT Index = 1; Index < MemberCount; Index++)
        {
            APawn* Member = Owner->Pawn->Squad->SquadMembers[Index].Pawn;
            INT Slot = Member ? Member->SquadHUDSlot : -1;
            if (Slot < 1)
                Slot = Index;
            FLOAT Alpha = 200.f;
            if (Helmet->InitTime > Helmet->SquadInitStart)
            {
                if (bInitSequence && Helmet->InitTime < Helmet->SquadInitEnd)
                {
                    if (SlotHidden(Index))
                        continue;
                    Alpha = static_cast<FLOAT>(sin(Time * 5.0) * 200.0 + 55.0);
                }
            }
            else if (bInitSequence)
            {
                continue;
            }
            if (Helmet->bBlinkSquad)
                Alpha = static_cast<FLOAT>(sin(Time * 5.0) * 200.0 + 55.0);
            if (!Member)
                continue;
            const BYTE IconAlpha = static_cast<BYTE>(static_cast<INT>(Alpha));
            switch (Member->HealthLevel)
            {
            case 0: Util->SetIconColor(WithAlpha(0xff492b, IconAlpha)); break;
            case 1: Util->SetIconColor(WithAlpha(0xf68b1f, IconAlpha)); break;
            case 2: Util->SetIconColor(WithAlpha(0xfffb2c, IconAlpha)); break;
            case 3: Util->SetIconColor(WithAlpha(0x51d543, IconAlpha)); break;
            }
            const FMemberInfo& Info = Member->Squad->SquadMembers[Index];
            const INT CellU = Info.HUDIconX * -0x1b;
            const INT CellV = Info.HUDIconY * -0x1b;
            const FLOAT U1 = static_cast<FLOAT>(CellU + 0xe5) * 0.00390625f;
            const FLOAT V1 = static_cast<FLOAT>(CellV + 0x1e5) * 0.001953125f;
            const FLOAT U2 = static_cast<FLOAT>(CellU + 0xfe) * 0.00390625f;
            const FLOAT V2 = static_cast<FLOAT>(CellV + 0x1fe) * 0.001953125f;
            if (Member->eventIsDeadOrIncapacitated())
                Util->SetIconColor(WithAlpha(0xff492b, SinAlpha(5.f)));
            if (Member->SquadMarker && Member->SquadMarker->bSetupPhase)
                Util->IconColor.A = SinAlpha(5.f);
            const INT SlotX = Slot * 0x28;
            const FLOAT LabelX = static_cast<FLOAT>(SlotX - 0x28);
            Util->DrawIcon(Icons, static_cast<FLOAT>(SlotX + 0x2f), static_cast<FLOAT>(SquadBaseY + 0x15), 20.f, 20.f, U1, V1, U2, V2);
            const UBOOL bQuiet = (Member->EndTalkTime <= Time && Owner->Target != Member
                    && (!Owner->TargetMarker || Member->SquadMarker != Owner->TargetMarker))
                || GUnknown462114 <= 0.f;
            const FColor TextColor = WithAlpha(bQuiet ? 0xdca4c8d0 : 0xffffffff, IconAlpha);
            Util->SetIconColor(TextColor);
            const FString Description = GetHudDescription(Member);
            Util->DrawString(static_cast<INT>(static_cast<FLOAT>(SlotX + 0x29) * ScaleX), static_cast<INT>(static_cast<FLOAT>(SquadBaseY - 0x10) * ScaleY),
                *Description, Helmet->Orbit15Font, TextColor, ScaleX, ScaleY, false);

            UBOOL bRing = 0;
            FLOAT Remaining = 0.f;
            FLOAT Duration = 0.f;
            ASquadMarker* Marker = Member->SquadMarker;
            if (Marker && !Marker->bSetupPhase && Marker->Anchor && Marker->Anchor->IsA(AActivateItem::StaticClass()))
            {
                AActivateItem* Item = static_cast<AActivateItem*>(Marker->Anchor);
                Remaining = Item->DurationRemaining;
                Duration = Item->eventDefaultDuration();
                bRing = Remaining != 0.f;
            }
            if (bRing)
            {
                DrawProgressRing(Helmet, Util, SlotX + 0x39, SquadBaseY + 0x1f, ArgbColor(0x5cc8f0ff), ArgbColor(0xffc8f0ff),
                    (Duration - Remaining) / Duration, 0.30000001192092896f);
            }
            else
            {
                const AActor* Facing = (Pawn->IsA(APawn::StaticClass()) && Pawn->Controller) ? static_cast<AActor*>(Pawn->Controller) : Pawn;
                const INT Turn = (Member->Location - Pawn->Location).Rotation().Yaw - Facing->Rotation.Yaw;
                const FColor ArrowColor = Member->HealthLevel == 0 ? WithAlpha(0xffffff, SinAlpha(5.f)) : ArgbColor(0xaaffffff);
                const FLOAT ArrowX = (GMath.SinTab(Turn) * 10.f + LabelX + 97.0f) * ScaleX;
                const FLOAT ArrowY = (GMath.SinTab(Turn + 0x4000) * -10.0f + static_cast<FLOAT>(SquadBaseY + 0xd) + 8.f) * ScaleY;
                Util->DrawRotatedTile(static_cast<FLOAT>(Turn + 0x1fff), ArrowX, ArrowY + 10.f, ScaleX * 9.0f + ArrowX, ScaleY * 9.0f + ArrowY + 10.f,
                    189.0f, 447.0f, 197.0f, 456.0f, 0.f, Icons, ArrowColor);
            }

            if (Time < Member->EndTalkTime && GUnknown462114 > 0.f)
            {
                Util->SetIconColor(WithAlpha(0xffffff, PulseAlpha(30.f)));
                const FLOAT MouthX = static_cast<FLOAT>(static_cast<INT>(LabelX) + 0x4e);
                const FLOAT TopY = static_cast<FLOAT>(SquadBaseY + 1 + 10);
                const FLOAT RightX = static_cast<FLOAT>(static_cast<INT>(MouthX) + 0x27);
                Util->DrawIcon(Icons, MouthX, TopY, 8.f, 8.f, 0.69140625f, 0.873046875f, 0.72265625f, 0.888671875f);
                Util->DrawIcon(Icons, RightX, TopY, -8.0f, 8.f, 0.69140625f, 0.873046875f, 0.72265625f, 0.888671875f);
                const FLOAT BottomY = static_cast<FLOAT>(SquadBaseY + 1 + 0x33);
                Util->DrawIcon(Icons, RightX, BottomY, -8.0f, -8.0f, 0.69140625f, 0.873046875f, 0.72265625f, 0.888671875f);
                Util->DrawIcon(Icons, MouthX, BottomY, 8.f, -8.0f, 0.69140625f, 0.873046875f, 0.72265625f, 0.888671875f);
            }
        }

        // the stance's type (+0x7b): 1 form up, 2 hold, 5 search and destroy, 4 engage target
        const BYTE Cue = Pawn->Squad->GetHUDStanceParams()->StanceType;
        if (GEngine->Audio && Helmet->LastStance != Cue)
        {
            Helmet->LastStance = Cue;
            Helmet->StanceGlowTime = 3.f;
            if (Cue == 1)
                HelmetPlaySound(HUD, HUD->ActivateStanceDefense, 0);
            else if (Cue == 2)
                HelmetPlaySound(HUD, HUD->ActivateStanceHold, 0);
            else if (Cue == 5)
                HelmetPlaySound(HUD, HUD->ActivateStanceOffense, 0);
        }
        Helmet->StanceGlowTime -= GUnknown462114;
        if (Cue == 4 && Pawn->Squad->CommandedEnemy && Pawn->Squad->CommandedEnemy->IsA(APawn::StaticClass()))
        {
            APawn* Enemy = static_cast<APawn*>(Pawn->Squad->CommandedEnemy);
            if (Enemy->IsA(ATurret::StaticClass()) && static_cast<ATurret*>(Enemy)->Gunner)
                Enemy = static_cast<ATurret*>(Enemy)->Gunner;
            FLOAT Fraction = (Enemy->Shields + Enemy->Health) / (Enemy->MaxShields + Enemy->MaxHealth);
            if (Fraction >= 0.f)
            {
                if (Fraction > 1.f)
                    Fraction = 1.f;
                if (Fraction > 0.f)
                {
                    const FLOAT BarX = bVisor ? 65.f : 75.f;
                    const FLOAT BarY = bVisor ? 335.0f : 370.f;
                    Util->SetIconColor(ArgbColor(0xc0804040));
                    Util->DrawIcon(Icons, BarX, BarY, 120.f, 8.f, 0.6953125f, 0.875f, 0.6953125f, 0.875f);
                    Util->SetIconColor(ArgbColor(0xc0ff8080));
                    Util->DrawIcon(Icons, BarX, BarY, Fraction * 120.f, 8.f, 0.6953125f, 0.875f, 0.6953125f, 0.875f);
                }
            }
        }
    }

    // the grenade in hand
    if (Pawn->CurrentGrenade)
    {
        if (Helmet->bBlinkGrenade)
        {
            Helmet->ElapsedGrenadeBlinkTime += DeltaTime;
            if (Helmet->ElapsedGrenadeBlinkTime > Helmet->GrenadeBlinkTime)
                Helmet->bBlinkGrenade = 0;
        }
        Util->SetIconColor(WithAlpha(0xffffff, Helmet->bBlinkGrenade ? SinAlpha(5.f) : 0xff));
        if (!bVisor)
        {
            Util->DrawIcon(MPIcons, bSplit ? 727.0f : 747.0f, bSplit ? 446.0f : 496.0f, -72.0f, 65.0f, 0.f, 0.0078125f, 0.3125f, 0.2890625f);
            Util->DrawIcon(MPIcons, bSplit ? 717.0f : 737.0f, bSplit ? 455.0f : 505.0f, -56.0f, 51.0f, 0.33984375f, 0.0390625f, 0.56640625f, 0.234375f);
        }
        else
        {
            Util->DrawIcon(Icons, 725.0f, static_cast<FLOAT>(SquadBaseY + 10), -43.0f, 40.0f, 0.578125f, 0.69140625f, 0.75f, 0.7734375f);
        }

        const FString GrenadeName(Pawn->CurrentGrenade->GetClass()->GetName());
        FLOAT U1 = 0.f, V1 = 0.f, U2 = 0.f, V2 = 0.f;
        USound* SwitchSound = nullptr;
        UBOOL bNeedsAudio = 0;
        if (GrenadeName == TEXT("ThermalDetonator") || GrenadeName == TEXT("ThermalDetonatorMP"))
        {
            U1 = 0.578125f; V1 = 0.630859375f; U2 = 0.67578125f; V2 = 0.6796875f;
            SwitchSound = HUD->SwitchToThermalGrenade;
            bNeedsAudio = 1;
        }
        else if (GrenadeName == TEXT("EMPGrenade") || GrenadeName == TEXT("EMPGrenadeMP"))
        {
            U1 = 0.578125f; V1 = 0.578125f; U2 = 0.67578125f; V2 = 0.626953125f;
            SwitchSound = HUD->SwitchToEMPGrenade;
            bNeedsAudio = 1;
        }
        else if (GrenadeName == TEXT("SonicDetonator") || GrenadeName == TEXT("SonicDetonatorMP"))
        {
            U1 = 0.578125f; V1 = 0.525390625f; U2 = 0.67578125f; V2 = 0.57421875f;
            SwitchSound = HUD->SwitchToSonicGrenade;
        }
        else if (GrenadeName == TEXT("FlashBang") || GrenadeName == TEXT("FlashBangMP"))
        {
            U1 = 0.578125f; V1 = 0.47265625f; U2 = 0.67578125f; V2 = 0.521484375f;
            SwitchSound = HUD->SwitchToFlashBang;
        }
        if (SwitchSound && !(Helmet->LastGrenade == TEXT("")) && !(Helmet->LastGrenade == *GrenadeName) && (!bNeedsAudio || GEngine->Audio))
            HelmetPlaySound(HUD, SwitchSound, 0);
        Helmet->LastGrenade = GrenadeName;

        Util->SetIconColor(WithAlpha(0xffffff, Helmet->bBlinkGrenade ? SinAlpha(5.f) : 0xff));
        if (!bVisor)
            // both builds move the icon left to 671 in split screen
            Util->DrawIcon(Icons, bSplit ? 671.0f : 691.0f, bSplit ? 459.0f : 509.0f, 40.0f, 40.0f, U1, V1, U2, V2);
        else
            Util->DrawIcon(Icons, 690.0f, static_cast<FLOAT>(SquadBaseY + 0x12), 26.0f, 26.0f, U1, V1, U2, V2);

        const INT GrenadeCount = Pawn->CurrentGrenade->AmmoType ? Pawn->CurrentGrenade->AmmoType->AmmoAmount : 0;
        const FString CountText = FString::Printf(TEXT("%i"), GrenadeCount);
        FColor CountColor = ArgbColor(0xc0c8f0ff);
        if (GrenadeCount == 0 && !Owner->bBriefing)
            CountColor = WithAlpha(0xff8080, SinAlpha(5.f));
        if (Helmet->bBlinkGrenade)
            CountColor.A = SinAlpha(5.f);
        if (bVisor)
            Util->DrawString(static_cast<INT>(ScaleX * 703.0f), static_cast<INT>(static_cast<FLOAT>(SquadBaseY - 2) * ScaleY), *CountText, Helmet->Orbit15Font,
                CountColor, ScaleX, ScaleY, true);
        else
            // both builds scale by the double 1.47, in x87
            Util->DrawString(static_cast<INT>(ScaleX * (bSplit ? 694.0f : 714.0f)), static_cast<INT>(ScaleY * (bSplit ? 439.0f : 489.0f)), *CountText,
                Helmet->Orbit15Font, CountColor, static_cast<FLOAT>(ScaleX * 1.47), static_cast<FLOAT>(ScaleY * 1.47), true);
    }

    // multiplayer game type icon
    if (HUD->GameTypeMaterial)
    {
        FColor TeamColor = ArgbColor(0xffffffff);
        if (Owner->GameReplicationInfo && Owner->GameReplicationInfo->bTeamGame && Owner->PlayerReplicationInfo && Owner->PlayerReplicationInfo->Team)
            TeamColor = GetTeamColor(Owner->PlayerReplicationInfo->Team);
        Util->SetIconColor(ArgbColor(0xffffffff));
        Util->DrawIcon(MPIcons, bSplit ? 251.0f : 231.0f, bSplit ? 437.0f : 487.0f, 72.0f, 65.0f, 0.f, 0.0078125f, 0.3125f, 0.2890625f);
        Util->SetIconColor(ArgbColor(0xffffffff));
        Util->DrawIcon(MPIcons, bSplit ? 261.0f : 241.0f, bSplit ? 448.0f : 498.0f, 56.0f, 48.0f, 0.33984375f, 0.0390625f, 0.56640625f, 0.234375f);
        Util->SetIconColor(TeamColor);
        Util->DrawIcon(HUD->GameTypeMaterial, bSplit ? 265.0f : 245.0f, bSplit ? 449.0f : 499.0f, 44.0f, 44.0f, 0.f, 0.f, 1.f, 1.f);
        Util->SetIconColor(TeamColor);
        if (!bSplit)
        {
            Util->DrawIcon(MPIcons, 40.0f, 549.0f, 12.0f, -62.0f, 0.60546875f, 0.0390625f, 0.65625f, 0.25f);
            Util->DrawIcon(MPIcons, 760.0f, 561.0f, -12.0f, -65.0f, 0.60546875f, 0.0390625f, 0.65625f, 0.25f);
        }
        else
        {
            Util->DrawIcon(MPIcons, 60.0f, 499.0f, 12.0f, -62.0f, 0.60546875f, 0.0390625f, 0.65625f, 0.25f);
            Util->DrawIcon(MPIcons, 740.0f, 511.0f, -12.0f, -65.0f, 0.60546875f, 0.0390625f, 0.65625f, 0.25f);
        }
        Util->DrawIcon(MPIcons, bSplit ? 740.0f : 760.0f, bSplit ? 443.0f : 493.0f, -12.0f, -16.0f, 0.60546875f, 0.0390625f, 0.65625f, 0.14453125f);
    }

    // the pickup just taken, as an icon
    if (HUD->LastPickup && Time - 2.f < HUD->LastPickupTime)
    {
        const FLOAT IconX = bVisor ? 130.0f : 70.0f;
        const FLOAT IconY = bVisor ? 31.0f : 51.0f;
        INT Fade = static_cast<INT>((Time - HUD->LastPickupTime) * 255.5f);
        if (Fade > 0xff)
            Fade = 0x1ff - Fade;
        Util->SetIconColor(WithAlpha(0xffffff, static_cast<BYTE>(Fade)));
        Util->DrawIcon(Icons, IconX, IconY, 43.0f, 40.0f, 0.578125f, 0.69140625f, 0.75f, 0.7734375f);
        INT CellX = 0;
        INT CellY = 0;
        switch (HUD->LastPickup->PickupType)
        {
        case 0: CellY = 7; CellX = 1; break;
        case 1: CellY = 6; CellX = 1; break;
        case 2: CellY = 8; break;
        case 3: CellY = 4; break;
        }
        Util->SetIconColor(WithAlpha(0xa4c8d0, static_cast<BYTE>(Fade)));
        Util->DrawIcon(Icons, IconX + 10.f, IconY + 9.f, 22.0f, 22.0f, static_cast<FLOAT>(CellX * -0x1b + 0xe5) * 0.00390625f,
            static_cast<FLOAT>(CellY * -0x1b + 0x1e5) * 0.001953125f, static_cast<FLOAT>(CellX * -0x1b + 0xfe) * 0.00390625f,
            static_cast<FLOAT>(CellY * -0x1b + 0x1fe) * 0.001953125f);
    }

    // 0x000cbd13. the flashlight indicator.
    if (Pawn->Flashlight && Pawn->Flashlight->bIsOn)
    {
        const FLOAT IconY = bVisor ? 31.0f : 51.0f;
        const FLOAT IconX = bVisor ? 627.0f : 687.0f;
        Util->SetIconColor(ArgbColor(0xffffffff));
        Util->DrawIcon(Icons, IconX + 43.0f, IconY, -43.0f, 40.0f, 0.578125f, 0.69140625f, 0.75f, 0.7734375f);
        Util->SetIconColor(ArgbColor(0xffa4c8d0));
        Util->DrawIcon(Icons, IconX + 10.f, IconY + 9.f, 22.0f, 22.0f, 0.68359375f, 0.630859375f, 0.78125f, 0.6796875f);
    }

    // ammo for the weapon in hand
    if (AWeapon* Weapon = Pawn->Weapon)
    {
        AAmmunition* Ammo = Weapon->AmmoType;
        INT Total = Ammo ? Ammo->AmmoAmount : 0;
        INT ClipCount = 0;
        INT InClip = 0;
        INT ClipSize = 0;
        FLOAT Used = 0.f;
        if (!Ammo || !Ammo->bIsRecharge)
        {
            InClip = Weapon->ReloadCount;
            ClipSize = static_cast<AWeapon*>(Weapon->GetClass()->GetDefaultObject())->ReloadCount;
            if (ClipSize == 0)
            {
                ClipCount = 1;
                Used = 1.f;
            }
            else
            {
                if (Total > 0 && Weapon->WeaponIndex != 2)
                    Total += 1 - InClip;
                ClipCount = static_cast<INT>((0.5 * ClipSize + Total) / ClipSize);
                Used = 1.f - static_cast<FLOAT>(InClip) / static_cast<FLOAT>(ClipSize);
            }
        }
        else
        {
            InClip = static_cast<INT>(Ammo->Charge);
            ClipSize = Ammo->MaxAmmo;
            Used = 1.f - Ammo->Charge / static_cast<FLOAT>(Ammo->MaxAmmo);
        }
        if (Total > 0 && ClipSize > 1)
            ClipCount++;

        if (bZoomed || bSplit)
        {
            UBOOL bDraw = 1;
            FString Text;
            INT TextX = 0;
            INT TextY = 0;
            FColor TextColor = ArgbColor(0xc859bef8);
            FLOAT TextScaleW = ScaleX;
            FLOAT TextScaleH = ScaleY;
            FLOAT CenterX = 0.f;
            INT CharW = 0;
            INT CharH = 0;
            const auto MeasureChar = [&]()
            {
                Helmet->Orbit15Font->GetCharSize(Text.Len() ? (*Text)[0] : TCHAR(0), CharW, CharH);
            };
            if (bSplit)
            {
                if (Weapon->WeaponType == 0)
                {
                    bDraw = 0;
                }
                else
                {
                    CenterX = 583.0f;
                    if (Ammo && Ammo->bIsRecharge)
                    {
                        CenterX = 643.0f;
                        Text = FString::Printf(TEXT("%d"), InClip);
                    }
                    else
                    {
                        Text = FString::Printf(TEXT("%d / %d"), InClip, Ammo ? Ammo->AmmoAmount : 0);
                    }
                    MeasureChar();
                    TextX = static_cast<INT>(static_cast<FLOAT>(CharW) * 1.4700000286102295f) * 2;
                    TextY = static_cast<INT>(ScaleY * 362.0f - static_cast<FLOAT>(static_cast<INT>(static_cast<FLOAT>(CharH) * 1.4700000286102295f) / 2));
                    TextScaleW = ScaleX * 1.4700000286102295f;
                    TextScaleH = ScaleY * 1.4700000286102295f;
                }
            }
            else if (!bBowcaster)
            {
                const FLOAT BarY = bVisor ? 415.0f : 512.0f;
                const FLOAT BarLeft = bVisor ? 580.0f : 575.0f;
                const FLOAT SheetW = static_cast<FLOAT>(ClipSize << 4);
                const FLOAT Y1 = BarY * ScaleY;
                const FLOAT Mid = (Used * 65.f + BarLeft) * ScaleX;
                const FLOAT Y2 = (BarY + 40.f) * ScaleY;
                const FLOAT SheetU = SheetW * Used;
                Util->DrawTile(BarLeft * ScaleX, Y1, Mid, Y2, 0.f, 0.f, SheetU, 64.f, 0.f, Helmet->TexAmmo, ArgbColor(0xbe4e4e4e));
                const FLOAT Right = BarLeft + 65.f;
                Util->DrawTile(Mid, Y1, Right * ScaleX, Y2, SheetU, 0.f, SheetW, 64.f, 0.f, Helmet->TexAmmo, ArgbColor(0xe650a0e6));
                Text = FString::Printf(TEXT("x%d"), ClipCount);
                MeasureChar();
                TextX = CharW * 2;
                TextY = static_cast<INT>((BarY + 20.f) * ScaleY - static_cast<FLOAT>(CharH / 2));
                CenterX = Right + 2.f + 15.f;
            }
            else
            {
                const INT Amount = Ammo ? Ammo->AmmoAmount : 0;
                INT FullClips = Amount / ClipSize;
                if (Amount % ClipSize != 0)
                    FullClips++;
                const FLOAT ClipY = Owner->bVisor ? 420.0f : 517.0f;
                FLOAT ClipX = Owner->bVisor ? 641.0f : 636.0f;
                const FLOAT Y1 = ClipY * ScaleY;
                const FLOAT ClipW = ScaleX * 13.0f;
                const FLOAT Y2 = (ClipY + 32.f) * ScaleY;
                for (INT Index = 0; Index < 2; Index++)
                {
                    const FLOAT X1 = (static_cast<FLOAT>(Index) * 17.0f + ClipX) * ScaleX;
                    Util->DrawTile(X1, Y1, X1 + ClipW, Y2, 0.f, 0.f, 13.0f, 32.f, 0.f, Helmet->TexBowcasterClip,
                        ArgbColor(2 - FullClips <= Index ? 0xe650ffa0 : 0xe6287350));
                }
                ClipX -= 6.5f;
                Text = FString::Printf(TEXT("%d"), Amount);
                MeasureChar();
                TextX = CharW * 2;
                TextY = static_cast<INT>((ClipY + 16.f) * ScaleY - static_cast<FLOAT>(CharH / 2));
                CenterX = ClipX - 15.f;
                TextColor = ArgbColor(0xe650ffa0);
            }
            if (bDraw)
                Util->DrawString(static_cast<INT>(CenterX * ScaleX - static_cast<FLOAT>(TextX / 2)), TextY, *Text, Helmet->Orbit15Font, TextColor, TextScaleW,
                    TextScaleH, false);
        }
    }

    DrawCheckpointSave(Helmet, Viewport, Owner, DeltaTime, ScaleX, ScaleY);

    if (!bSniper || Owner->FovAngle >= 85.f || HUD->GameTypeMaterial)
    {
        DrawHelmetPrompts(Helmet, Viewport, Owner, ScaleX, ScaleY);
        FLOAT Delay = Helmet->SquadCommandPromptDelay;
        if (!HUD->bShowPromptText)
            Delay *= 3.f;
        const UBOOL bBlink = Helmet->bBlinkSquadCommandPrompt;
        const UBOOL bWanted = bBlink || (Helmet->bShowSquadCommandPrompt && Owner->Pawn->Squad && Owner->Pawn->Squad->SquadMembers.Num() > 1);
        UBOOL bVisible = 0;
        if (bWanted)
        {
            if (bBlink)
                bVisible = 1;
            else
            {
                Helmet->ElapsedSquadCommandPromptTime += DeltaTime;
                bVisible = Delay <= Helmet->ElapsedSquadCommandPromptTime;
            }
        }
        if (bVisible)
        {
            FLOAT Alpha = 200.f;
            if (!bBlink)
            {
                const FLOAT Shown = Helmet->ElapsedSquadCommandPromptTime - Delay;
                if (Shown < Helmet->SquadCommandPromptFadeInTime)
                    Alpha = Shown / Helmet->SquadCommandPromptFadeInTime * 200.f;
            }
            else
            {
                Helmet->ElapsedSquadCommandPromptBlinkTime += DeltaTime;
                if (Helmet->ElapsedSquadCommandPromptBlinkTime <= Helmet->SquadCommandPromptBlinkTime)
                    Alpha = static_cast<FLOAT>(sin(Time * 2.5) * 200.0 + 55.0);
                else
                    Helmet->bBlinkSquadCommandPrompt = 0;
            }
            if (Helmet->SelectedSquadCommand >= 0)
            {
                Helmet->ElapsedSelectedSquadCommandTime += DeltaTime;
                if (Helmet->ElapsedSelectedSquadCommandTime > Helmet->SelectedSquadCommandPulseTime)
                {
                    Helmet->SelectedSquadCommand = -1;
                    Helmet->ElapsedSelectedSquadCommandTime = 0.f;
                }
            }

            UTexture* DPad = Helmet->TexDPadBlue;
            const BYTE PadAlpha = static_cast<BYTE>(static_cast<INT>(Alpha));
            Util->SetIconColor(WithAlpha(0xffffff, PadAlpha));
            const FLOAT PadX = static_cast<FLOAT>(DPad->USize << 1) + 65.f;
            const FLOAT PadY = 300.f - static_cast<FLOAT>(DPad->VSize / 2);
            Util->DrawRotatedIcon(0.f, DPad, PadX, PadY, 0.f, 0.f, 0.f, 0.f, 1.f, 1.f, 1.f, 1.f);

            const FLOAT SavedClipX = static_cast<FLOAT>(static_cast<INT>(Canvas->ClipX));
            const FLOAT SavedClipY = static_cast<FLOAT>(static_cast<INT>(Canvas->ClipY));
            const FLOAT SavedOrgX = static_cast<FLOAT>(static_cast<INT>(Canvas->OrgX));
            const FLOAT SavedOrgY = static_cast<FLOAT>(static_cast<INT>(Canvas->OrgY));
            const FLOAT TextWidth = PadX - static_cast<FLOAT>(DPad->USize * 2) - 65.f;
            const auto DrawCommand = [&](INT Command, const FString& Text)
            {
                FLOAT Value = Alpha;
                if (Helmet->SelectedSquadCommand == Command)
                    Value = sin(Time * 30.0) < 0.0 ? 255.f : 128.f;
                Canvas->DrawColor = WithAlpha(0xa4c8d0, static_cast<BYTE>(static_cast<INT>(Value)));
                Canvas->WrappedPrintf(Helmet->Orbit8Font, ScaleX, ScaleY, 1, TEXT("%s"), *Text);
            };
            const UBOOL bLong = bGerman || bFrench || bItalian || bSpanish;

            const INT VSize0 = DPad->VSize;
            const INT TopY = static_cast<INT>(300.f - static_cast<FLOAT>(VSize0) * 0.8f);
            Canvas->OrgY = static_cast<FLOAT>(TopY) * ScaleY;
            Canvas->ClipX = static_cast<FLOAT>(static_cast<INT>(TextWidth) + 0x50) * ScaleX;
            Canvas->ClipY = static_cast<FLOAT>(VSize0 + TopY) * ScaleY;
            Canvas->CurY = 0.f;
            Canvas->CurX = 0.f;
            Canvas->OrgX = ScaleX * 80.f;
            if (bLong)
                Canvas->OrgX = ScaleX * 80.f - 10.f;
            DrawCommand(0, Helmet->SearchAndDestroy);

            const INT Right = static_cast<INT>(PadX - static_cast<FLOAT>(DPad->USize / 4));
            const INT FormY = static_cast<INT>((300.f - static_cast<FLOAT>(DPad->VSize) * 0.6666666865348816f) + 5.f);
            const INT FormClip = Right + static_cast<INT>(TextWidth);
            const FLOAT FormOrgX = static_cast<FLOAT>(Right) * ScaleX;
            Canvas->OrgY = static_cast<FLOAT>(FormY) * ScaleY;
            Canvas->ClipX = static_cast<FLOAT>(FormClip) * ScaleX;
            Canvas->ClipY = static_cast<FLOAT>(DPad->VSize + FormY) * ScaleY;
            Canvas->CurY = 0.f;
            Canvas->CurX = 0.f;
            Canvas->OrgX = FormOrgX;
            if (bLong)
            {
                Canvas->OrgX = FormOrgX + ((bGerman || bFrench || bSpanish) ? 15.f : 30.f);
                Canvas->ClipX = static_cast<FLOAT>(FormClip - 0x14) * ScaleX;
            }
            DrawCommand(1, Helmet->FormUp);

            const INT SecureX = static_cast<INT>(PadX - static_cast<FLOAT>(DPad->USize));
            const INT SecureY = static_cast<INT>(300.0 - static_cast<FLOAT>(DPad->VSize) * 1.25);
            Canvas->ClipX = static_cast<FLOAT>(static_cast<INT>(TextWidth) + SecureX) * ScaleX;
            Canvas->OrgX = static_cast<FLOAT>(SecureX) * ScaleX;
            Canvas->ClipY = static_cast<FLOAT>(DPad->VSize + SecureY) * ScaleY;
            Canvas->CurY = 0.f;
            Canvas->CurX = 0.f;
            Canvas->OrgY = static_cast<FLOAT>(SecureY) * ScaleY;
            if (bLong)
                Canvas->OrgY = static_cast<FLOAT>(SecureY) * ScaleY - 15.f;
            DrawCommand(2, Helmet->SecurePosition);

            Canvas->OrgX = static_cast<FLOAT>(SecureX) * ScaleX;
            Canvas->OrgY = ScaleY * 310.f;
            Canvas->ClipX = static_cast<FLOAT>(static_cast<INT>(TextWidth) + SecureX) * ScaleX;
            Canvas->ClipY = static_cast<FLOAT>(DPad->VSize + 0x136) * ScaleY;
            Canvas->CurY = 0.f;
            Canvas->CurX = 0.f;
            DrawCommand(3, Helmet->Cancel);

            Canvas->ClipX = SavedClipX;
            Canvas->ClipY = SavedClipY;
            Canvas->OrgX = SavedOrgX;
            Canvas->OrgY = SavedOrgY;
        }
    }
    else
    {
        Helmet->bSubtitleTextLastFrame = DrawHelmetSubtitle(Helmet, Viewport, ScaleX, ScaleY, Helmet->bSubtitleTextLastFrame);
    }

    static UBOOL bLastTactical = 0;
    if (Helmet->bInTacticalVisionMode)
        DrawTacticalOverlay(Helmet, Viewport, Owner, DeltaTime, ScaleX, ScaleY, !bLastTactical);
    bLastTactical = Helmet->bInTacticalVisionMode;

    INT StaticAlpha = HUD->StaticAlpha;
    static UBOOL bLastIncapacitated = 0;
    const UBOOL bIncapacitated = Owner->Pawn->bIncapacitated;
    if (bIncapacitated)
    {
        StaticAlpha = 0xb4;
        DrawIncapacitatedScreen(Helmet, DeltaTime, Viewport, ScaleX, ScaleY, bLastIncapacitated);
    }
    bLastIncapacitated = bIncapacitated;
    USound* WantedStatic = nullptr;
    if (StaticAlpha > 0)
    {
        if (StaticAlpha > 0xfe)
            StaticAlpha = 0xff;
        if (Owner->Pawn->bIncapacitated)
        {
            WantedStatic = HUD->StaticIncapacitated;
        }
        else
        {
            WantedStatic = HUD->StaticScavenger;
            if (WantedStatic == Helmet->StaticSound && GEngine->Audio)
            {
                UAudioSubsystem* Audio = GEngine->Audio;
                FAbstractSource* Source = nullptr;
                const INT SourceIndex = Audio->GetSourceIndex(HUD, WantedStatic);
                if (SourceIndex >= 0)
                {
                    Source = Audio->GetSourceByIndex(SourceIndex);
                }
                else
                {
                    for (INT Index = 0; Index < Audio->QueuedSources.Num() && !Source; Index++)
                    {
                        if (Audio->QueuedSources[Index]->Matches(HUD, WantedStatic))
                            Source = Audio->QueuedSources[Index];
                    }
                }
                if (Source)
                    Source->Fade.Set(static_cast<FLOAT>(StaticAlpha) * 0.003921568859368563f, 0.10000000149011612f, 0);
            }
        }
    }
    if (WantedStatic != Helmet->StaticSound)
    {
        if (Helmet->StaticSound)
            HelmetStopSound(HUD, Helmet->StaticSound, 0.5f);
        if (WantedStatic)
            HelmetPlaySound(HUD, WantedStatic, 2);
        Helmet->StaticSound = WantedStatic;
    }

    Util->Flush();
    Util->bCurvedSurface = 0;
    if (bVisor)
        Util->PortSetLayout(static_cast<FLOAT>(Viewport->Canvas->SizeX), static_cast<FLOAT>(Viewport->SizeX));
    Viewport->RI->KickPushBuffer();
}

namespace
{
    // 0x000ce136. appends one named group's lines. the keys of a later group carry on from StartIndex.
    void LoadSubtitleGroup(UHelmet* Helmet, const FString& Name, INT NumGroups, INT StartIndex, INT& NextEntry)
    {
        for (INT Group = 1; Group < NumGroups; Group++)
        {
            FSubtitleGroup& Info = Helmet->SubtitleGroupInfo[Group];
            if (appStrnicmp(*Name, *Info.GroupName, Info.GroupName.Len()) != 0)
                continue;
            Helmet->SubtitleEntries.AddZeroed(Info.NumEntries);
            const FString Section = Info.GroupName.Len() == 0 ? FString(TEXT("Subtitles_")) : FString::Printf(TEXT("Subtitles_%s"), *Info.GroupName);
            for (INT Line = 0; Line < Info.NumEntries; Line++)
            {
                const INT KeyIndex = StartIndex + 1 + Line;
                const FString Sound = Localize(*Section, *FString::Printf(TEXT("SubtitleSound[%i]"), KeyIndex), *Section, 0, 0);
                const FString Text = Localize(*Section, *FString::Printf(TEXT("SubtitleText[%i]"), KeyIndex), *Section, 0, 0);
                NextEntry++;
                Helmet->SubtitleEntries[NextEntry].SoundID = Sound;
                Helmet->SubtitleEntries[NextEntry].Text = Text;
            }
            GConfig->UnloadLocalizedFiles(*Section);
            return;
        }
    }

    // 0x000cf05f. the shared group, then the groups for this map.
    void LoadSubtitles(UHelmet* Helmet, const FString& MapName)
    {
        // 0x000ce45f and 0x0022db5d
        for (INT Index = 0; Index < Helmet->SubtitleGroupInfo.Num(); Index++)
            Helmet->SubtitleGroupInfo[Index].GroupName = TEXT("");
        Helmet->SubtitleGroupInfo.Empty();
        for (INT Index = 0; Index < Helmet->SubtitleEntries.Num(); Index++)
        {
            Helmet->SubtitleEntries[Index].SoundID = TEXT("");
            Helmet->SubtitleEntries[Index].Text = TEXT("");
        }
        Helmet->SubtitleEntries.Empty();

        INT NumGroups = 0;
        GConfig->GetInt(TEXT("Subtitles_Info"), TEXT("NumSubtitleGroups"), NumGroups, TEXT("Subtitles.ini"));
        if (NumGroups <= 0)
            return;
        Helmet->SubtitleGroupInfo.AddZeroed(NumGroups);
        for (INT Index = 0; Index < NumGroups; Index++)
        {
            INT Count = 0;
            const FString Group = GConfig->GetStr(TEXT("Subtitles_Info"), *FString::Printf(TEXT("SubtitleGroup[%i]"), Index), TEXT("Subtitles.ini"));
            GConfig->GetInt(TEXT("Subtitles_Info"), *FString::Printf(TEXT("SubtitleGroupCount[%i]"), Index), Count, TEXT("Subtitles.ini"));
            Helmet->SubtitleGroupInfo[Index].GroupName = Group;
            Helmet->SubtitleGroupInfo[Index].NumEntries = Count;
        }
        GConfig->UnloadFile(TEXT("Subtitles.ini"));

        const FSubtitleGroup& Shared = Helmet->SubtitleGroupInfo[0];
        Helmet->SubtitleEntries.AddZeroed(Shared.NumEntries);
        const FString Section = Shared.GroupName.Len() == 0 ? FString(TEXT("Subtitles_")) : FString::Printf(TEXT("Subtitles_%s"), *Shared.GroupName);
        for (INT Line = 0; Line < Shared.NumEntries; Line++)
        {
            Helmet->SubtitleEntries[Line].SoundID = Localize(*Section, *FString::Printf(TEXT("SubtitleSound[%i]"), Line), *Section, 0, 0);
            Helmet->SubtitleEntries[Line].Text = Localize(*Section, *FString::Printf(TEXT("SubtitleText[%i]"), Line), *Section, 0, 0);
        }
        const INT SharedLast = Shared.NumEntries - 1;
        INT NextEntry = SharedLast;
        GConfig->UnloadLocalizedFiles(*Section);

        const auto MapIs = [&](const FString& Map, const TCHAR* Key) { return appStrnicmp(*Map, Key, appStrlen(Key)) == 0; };
        FString Map = MapName;
        if (MapIs(Map, TEXT("YYY_35")))
            Map = TEXT("YYY_03");
        LoadSubtitleGroup(Helmet, Map, NumGroups, NextEntry, NextEntry);
        if (MapIs(Map, TEXT("YYY_04B")))
            LoadSubtitleGroup(Helmet, FString(TEXT("YYY_04Briefing")), NumGroups, SharedLast, NextEntry);
        if (MapIs(Map, TEXT("YYY07Briefing")))
            LoadSubtitleGroup(Helmet, FString(TEXT("YYY_06")), NumGroups, SharedLast, NextEntry);
    }
}

void UHelmet::Destroy()
{
    Super::Destroy();
    if (InteriorHealthLight)
    {
        InteriorHealthLight->Destroy();
        InteriorHealthLight = nullptr;
    }
    if (InteriorShieldLight)
    {
        InteriorShieldLight->Destroy();
        InteriorShieldLight = nullptr;
    }
    Splatters.Empty();
}

AActor* UHelmet::GetTargetedIconActor()
{
    for (INT Index = 0; Index < 20; Index++)
    {
        FCachedMarkerVisInfo& Info = mCachedMarkerVisInfo[Index];
        if (!Info.mpActor || !Info.mbVisible)
            continue;
        const FLOAT HalfW = Info.mfScreenXSize * 0.5f;
        const FLOAT HalfH = Info.mfScreenYSize * 0.5f;
        if (Info.mfScreenX - HalfW <= 400.f && 400.f <= HalfW + Info.mfScreenX && Info.mfScreenY - HalfH <= 300.f && 300.f <= HalfH + Info.mfScreenY)
        {
            Info.mbTargeted = 1;
            return Info.mpActor;
        }
        Info.mbTargeted = 0;
    }
    return nullptr;
}

// 0x000d02b4
void UHelmet::execLoadSubtitles(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    // the map's package names its groups: the game engine's level (+0x118), not the helmet, which is transient
    UGameEngine* GameEngine = Cast<UGameEngine>(GEngine);
    if (GameEngine && GameEngine->GLevel)
        LoadSubtitles(this, FString(GameEngine->GLevel->GetOutermostPackage()->GetName()));
}

// 0x000cdfd9
void UHelmet::execPotentialSubtitledSoundPlayed(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(SoundID);
    P_GET_FLOAT(Duration);
    P_GET_INT(Priority);
    P_FINISH;
    if (SubtitleText == TEXT("") || SubtitlePriority <= Priority)
    {
        for (INT Index = 0; Index < SubtitleEntries.Num(); Index++)
        {
            if (appStricmp(*SoundID, *SubtitleEntries[Index].SoundID) == 0)
            {
                SubtitleText = SubtitleEntries[Index].Text;
                SubtitleDisplayTime = Duration < 3.f ? 3.f : Duration;
                SubtitlePriority = Priority;
                break;
            }
        }
    }
}

// 0x000cb9c5
void UHelmet::execShowSquadCommandPrompt(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(bShow);
    P_FINISH;
    SetSquadCommandPrompt(this, bShow != 0);
}

// 0x000d660e. draws the helmet over the finished frame.
static void DrawHelmetHUD(UHelmet* Helmet, UViewport* Viewport, FRenderInterface* RI)
{
    APlayerController* Player = Viewport->Actor;
    AHUD* HUD = Player->myHUD;
    if (!HUD)
        return;
    APlayerController* Owner = HUD->PlayerOwner;
    APawn* Pawn = Owner->Pawn;
    if (!Pawn || Player->bBehindView)
        return;
    ULevel* XLevel = Owner->XLevel;
    if (!XLevel)
        return;

    const FLOAT Time = Player->Level->TimeSeconds;
    if (Helmet->LastTime < 0.f)
        Helmet->LastTime = Time;
    if (Time < Helmet->LastTime)
        Helmet->LastTime = Time;

    if (!Helmet->bDraw)
    {
        // port: the canvas width, which is the 4:3 layout width on a wide screen
        const FLOAT ScaleX = 1.f / (800.f / Viewport->Canvas->SizeX);
        const FLOAT ScaleY = 1.f / (600.f / Viewport->SizeY);
        Viewport->Canvas->eventReset();
        Helmet->bSubtitleTextLastFrame = DrawHelmetSubtitle(Helmet, Viewport, ScaleX, ScaleY, Helmet->bSubtitleTextLastFrame);
        Helmet->LastTime = Time;
        return;
    }

    UClient* Client = static_cast<UClient*>(Viewport->GetOuter());
    const UBOOL bSplit = Client->Viewports.Num() > 1;
    if (bSplit || !Owner->bVisor || Player->Level->NetMode != 0)
    {
        FVector HeadPos = Pawn->Location;
        HeadPos.Z += Pawn->EyeHeight;
        HUD->SetLocation(HeadPos, 0);
        const AActor* Facing = (Pawn->IsA(APawn::StaticClass()) && Pawn->Controller) ? static_cast<AActor*>(Pawn->Controller) : Pawn;
        HUD->SetRotation(Facing->Rotation);
        DrawHelmetStatus(Helmet, Viewport);
    }
    else
    {
        CallScriptVoid(HUD, TEXT("PreRender"), Viewport->Canvas);
        const auto MakeInterior = [&](BYTE Saturation, FLOAT Radius, BYTE Inner) -> ALight*
        {
            ALight* Light = Cast<ALight>(XLevel->SpawnActor(ADynamicLight::StaticClass()));
            if (Light)
            {
                Light->LightSaturation = Saturation;
                Light->LightRadius = Radius;
                Light->LightRadiusInner = Inner;
            }
            return Light;
        };
        if (!Helmet->InteriorHealthLight)
            Helmet->InteriorHealthLight = MakeInterior(100, 40.f, 0xaa);
        if (!Helmet->InteriorShieldLight)
        {
            Helmet->InteriorShieldLight = MakeInterior(0xa0, 140.f, 0x46);
            if (Helmet->InteriorShieldLight && Helmet->InteriorHealthLight)
                Helmet->InteriorHealthLight->LightHue = 200;
        }
        if (ALight* Light = Helmet->InteriorHealthLight)
        {
            if (Helmet->LastHealthLevel == 0 || Helmet->LastHealthLevel == 1)
                Light->LightHue = 7;
            else if (Helmet->LastHealthLevel == 2)
                Light->LightHue = 0x3a;
            else if (Helmet->LastHealthLevel == 3)
                Light->LightHue = 0x6b;
            FLOAT Bright = 80.f;
            if (Helmet->HealthFlashTime > 0.f)
                Bright = static_cast<FLOAT>((static_cast<DWORD>(static_cast<INT>(Helmet->HealthFlashTime / Helmet->HealthFlashDuration * -45.f)) & 0xff) + 0x50);
            Light->LightBrightness = Bright;
            Light->SetLocation(FVector(Helmet->LastHealth * 10.f + HUD->Location.X + 5.f, HUD->Location.Y, HUD->Location.Z), 0);
        }
        if (ALight* Light = Helmet->InteriorShieldLight)
        {
            Light->LightBrightness = Helmet->LastShield * 70.f;
            Light->SetLocation(FVector(Helmet->LastShield * 10.f + HUD->Location.X, HUD->Location.Y, HUD->Location.Z), 0);
        }

        UCanvas* Canvas = Viewport->Canvas;
        if (!Canvas->pCanvasUtil)
            Canvas->pCanvasUtil = new FCanvasUtil(&Viewport->RenderTarget, Viewport->RI);

        AActor* ViewActor = Player;
        FVector ViewLocation = Player->Location;
        FRotator ViewRotation = Player->Rotation;
        CallPlayerCalcView(Player, ViewActor, ViewLocation, ViewRotation);
        // the viewport reads 640x480 while the node is made, so the helmet is a 4:3 view stretched across the screen.
        // the helmet is the hud actor's own static mesh
        const INT SavedSizeX = Viewport->SizeX;
        const INT SavedSizeY = Viewport->SizeY;
        Viewport->SizeX = 640;
        Viewport->SizeY = 480;
        FActorSceneNode Node(Viewport, &Viewport->RenderTarget, HUD, ViewActor, ViewLocation, ViewRotation, 84.0f, 1);
        Viewport->SizeX = SavedSizeX;
        Viewport->SizeY = SavedSizeY;
        if (Helmet->InteriorHealthLight)
            Helmet->InteriorHealthLight->LightType = 1;
        if (Helmet->InteriorShieldLight)
            Helmet->InteriorShieldLight->LightType = 1;
        if (Helmet->LightArray.Num() < 1)
        {
            if (Helmet->InteriorHealthLight)
                Helmet->LightArray.AddItem(Helmet->InteriorHealthLight);
            if (Helmet->InteriorShieldLight)
                Helmet->LightArray.AddItem(Helmet->InteriorShieldLight);
        }
        Node.ExtraLights = reinterpret_cast<TArray<AActor*>*>(&Helmet->LightArray);
        Node.Render(RI);
        if (Helmet->InteriorHealthLight)
            Helmet->InteriorHealthLight->LightType = 0;
        if (Helmet->InteriorShieldLight)
            Helmet->InteriorShieldLight->LightType = 0;
    }

    // port: the canvas width, which is the 4:3 layout width on a wide screen
    const FLOAT CanvasW = 800.f / Viewport->Canvas->SizeX;
    const FLOAT CanvasH = 600.f / Viewport->SizeY;
    const FLOAT ScaleX = 1.f / CanvasW;
    const FLOAT ScaleY = 1.f / CanvasH;
    const FLOAT DeltaTime = Time - Helmet->LastTime;
    UCanvas* Canvas = Viewport->Canvas;
    if (!Canvas->pCanvasUtil)
        Canvas->pCanvasUtil = new FCanvasUtil(&Viewport->RenderTarget, Viewport->RI);
    FCanvasUtil* Util = Canvas->pCanvasUtil;
    Util->SetIconCanvasScale(CanvasW, CanvasH);
    Util->IconZ = 0.f;

    static const FLOAT MarkerRangeSquared = 9e+06f;
    static const FLOAT MarkerCone = static_cast<FLOAT>(cos(0.7853981573134661));
    static const FLOAT MarkerFarSquared = 9e+06f;
    static const FLOAT MarkerNearSquared = 90000.f;

    FVector PawnEye = Pawn->Location;
    PawnEye.Z += Pawn->BaseEyeHeight;

    AActor* CalcActor = nullptr;
    FVector CalcLocation = Player->Location;
    FRotator CalcRotation = Player->Rotation;
    CallPlayerCalcView(Player, CalcActor, CalcLocation, CalcRotation);
    FCameraSceneNode Camera(Viewport, &Viewport->RenderTarget, CalcActor, CalcLocation, CalcRotation, Player->FovAngle, 0);

    // port: projected spots come back in the 4:3 layout's pixels, so the aim test against the centre holds on a wide
    // screen; PortOnScreen draws them back at the spot
    const FLOAT LayoutPad = Util->PortLayoutPad();
    const auto ProjectToCanvas = [&](const FVector& World)
    {
        FVector Spot = Util->ScreenToCanvas.TransformFVector(Camera.Project(World));
        Spot.X -= LayoutPad;
        return Spot;
    };

    for (INT i = 0; i < 20; i++)
    {
        FCachedMarkerVisInfo& Info = Helmet->mCachedMarkerVisInfo[i];
        if (Info.mpActor)
        {
            Info.mbUsedThisFrame = 0;
            Info.mfElapsedVisCheckTime += DeltaTime;
        }
    }

    UBOOL bIncapMarker = 0;
    for (INT iActor = 0; iActor < XLevel->Actors.Num(); iActor++)
    {
        AActor* Actor = XLevel->Actors[iActor];
        if (!Actor || !Actor->bDrawHUDMarkerIcon || !Actor->SquadMarker)
            continue;
        ASquadMarker* Marker = Actor->SquadMarker;
        FLOAT IconX = -1.f;
        FLOAT IconY = -1.f;
        AActivateItem* Item = nullptr;
        if (AActivateItem* Activate = Cast<AActivateItem>(Actor))
        {
            IconX = Activate->HUDIconX;
            IconY = Activate->HUDIconY;
            if (Activate->ActivateItemType == 6)
                Item = Activate;
        }
        UBOOL bIncapacitated = 0;
        if (!Marker->eventCurrentMarkerAction() && !Item)
            continue;
        if (Actor->IsA(APawn::StaticClass()))
        {
            if (Actor->IsA(ATurret::StaticClass()))
            {
            }
            else
            {
                APawn* Other = Cast<APawn>(Actor);
                if (!Other || Other->Squad != Pawn->Squad || !Other->eventIsDeadOrIncapacitated())
                    continue;
                bIncapMarker = 1;
                bIncapacitated = 1;
            }
        }
        INT Slot = -1;
        INT FreeSlot = -1;
        UBOOL bFound = 0;
        if (Marker == Owner->TargetMarker)
        {
            for (INT i = 0; i < 20; i++)
            {
                if (Helmet->mCachedMarkerVisInfo[i].mpActor == Actor)
                {
                    Slot = i;
                    break;
                }
                if (FreeSlot < 0 && !Helmet->mCachedMarkerVisInfo[i].mpActor)
                    FreeSlot = i;
            }
            bFound = 1;
            if (Slot < 0 || !Helmet->mCachedMarkerVisInfo[Slot].mbTargeted)
                continue;
        }
        const FVector MarkerPos(Actor->Location.X, Actor->Location.Y, Actor->HUDMarkerIconZOffset + Actor->Location.Z);
        const FVector ToMarker = MarkerPos - PawnEye;
        const FLOAT DistSquared = ToMarker.SizeSquared();
        UBOOL bShow = 0;
        if (DistSquared <= MarkerRangeSquared)
        {
            const FVector Dir = ToMarker.SafeNormal();
            // the view's rotation (the viewport's controller, +0x144), not the pawn's: a pawn that lags the view let
            // markers behind through, which project to the middle of the screen
            if ((Viewport->Actor->Rotation.Vector() | Dir) >= MarkerCone)
            {
                bShow = 1;
                if (!bFound)
                {
                    for (INT i = 0; i < 20; i++)
                    {
                        if (Helmet->mCachedMarkerVisInfo[i].mpActor == Actor)
                        {
                            Slot = i;
                            break;
                        }
                        if (FreeSlot < 0 && !Helmet->mCachedMarkerVisInfo[i].mpActor)
                            FreeSlot = i;
                    }
                }
                UBOOL bVisible;
                if (Slot < 0 || Helmet->VisCheckFrequency <= Helmet->mCachedMarkerVisInfo[Slot].mfElapsedVisCheckTime)
                {
                    const UBOOL bOldBlockZero = Actor->bBlockZeroExtentTraces;
                    Actor->bBlockZeroExtentTraces = 0;
                    FCheckResult Hit;
                    // both builds trace pawns too (0x20087), so a marker behind another pawn is hidden; the objective
                    // trace below is the one that uses 0x286
                    XLevel->SingleLineCheck(Hit, Pawn, MarkerPos - Dir * 32.f, PawnEye, 0x20087);
                    bVisible = !Hit.Actor || (Hit.Actor->SquadMarker && Hit.Actor->SquadMarker == Marker);
                    Actor->bBlockZeroExtentTraces = bOldBlockZero;
                    if (Slot >= 0)
                    {
                        FCachedMarkerVisInfo& Info = Helmet->mCachedMarkerVisInfo[Slot];
                        Info.mbVisible = bVisible;
                        if (!bVisible)
                            Info.mbTargeted = 0;
                        Info.mfElapsedVisCheckTime = 0.f;
                        Info.mbUsedThisFrame = 1;
                    }
                    else if (FreeSlot >= 0)
                    {
                        FCachedMarkerVisInfo& Info = Helmet->mCachedMarkerVisInfo[FreeSlot];
                        Info.mpActor = Actor;
                        Slot = FreeSlot;
                        Info.mbVisible = bVisible;
                        Info.mbTargeted = 0;
                        Info.mfElapsedVisCheckTime = 0.f;
                        Info.mbUsedThisFrame = 1;
                    }
                }
                else
                {
                    FCachedMarkerVisInfo& Info = Helmet->mCachedMarkerVisInfo[Slot];
                    Info.mbUsedThisFrame = 1;
                    bVisible = Info.mbVisible;
                }
                if (!bVisible)
                    continue;

                FLOAT U1, V1, U2, V2;
                const UBOOL bUVs = Item ? GetIconUVs(nullptr, Helmet->LargeVisorIcons, U1, V1, U2, V2, 2, 9)
                                        : GetIconUVs(Marker, Helmet->LargeVisorIcons, U1, V1, U2, V2, static_cast<INT>(IconX), static_cast<INT>(IconY));
                if (!bUVs)
                    continue;

                const FVector Screen = ProjectToCanvas(MarkerPos);
                const FLOAT ScreenX = Screen.X * CanvasW;
                const FLOAT ScreenY = Screen.Y * CanvasH;
                FLOAT Size = 0.125f;
                if (DistSquared < MarkerFarSquared)
                {
                    Size = 1.f;
                    if (MarkerNearSquared < DistSquared)
                    {
                        // pc (engine 0x10435f60): divides by the range 3000 - 300 in single precision. the xbox's
                        // (0x000d660e) multiplies by a stored 1/2700 in x87 precision.
                        const FLOAT Scaled = ((3000.f - 300.f) - (appSqrt(DistSquared) - 300.f)) / (3000.f - 300.f) * (1.f - 0.125f) + 0.125f;
                        Size = Scaled < 0.125f ? 0.125f : (1.f < Scaled ? 1.f : Scaled);
                    }
                }

                if (Slot < 0 || !Helmet->mCachedMarkerVisInfo[Slot].mbTargeted)
                {
                    FColor Color(0, 0, 0, 0);
                    UBOOL bDraw = 1;
                    if (!bIncapacitated && !Item)
                    {
                        const BYTE Action = Marker->eventCurrentMarkerAction();
                        if (Action == 2)
                            Color = FColor(0x84, 0x86, 0xeb, 0x80);
                        else if (Action == 1)
                            Color = FColor(0xfe, 0xfa, 0xc5, 0x80);
                        else
                            bDraw = 0;
                    }
                    else
                    {
                        const INT Pulse = static_cast<INT>(sin(Time * 5.f) * 200.0 + 55.0);
                        Color = FColor(0x84, 0x86, 0xeb, static_cast<BYTE>(Pulse));
                    }
                    if (bDraw)
                    {
                        Util->SetIconColor(Color);
                        const FLOAT OldZ = Util->IconZ;
                        Util->IconZ = 1.f;
                        // port: drawn where the marker is on screen, not re-anchored as layout 2D
                        Util->PortOnScreen([&]()
                        {
                            const FLOAT DrawX = ScreenX + LayoutPad * CanvasW;
                            Util->DrawRotatedIcon(0.f, Helmet->LargeVisorIcons, DrawX, ScreenY, 40.f, 40.f, U1, V1, U2, V2, Size, Size);
                            Color.A = 0x20;
                            Util->SetIconColor(Color);
                            Util->DrawRotatedIcon(0.f, Helmet->LargeVisorIcons, DrawX, ScreenY, 40.f, 40.f, U1, V1, U2, V2, Size * 1.25f, Size * 1.25f);
                            Util->DrawRotatedIcon(0.f, Helmet->LargeVisorIcons, DrawX, ScreenY, 40.f, 40.f, U1, V1, U2, V2, Size * 0.75f, Size * 0.75f);
                        });
                        Util->IconZ = OldZ;
                    }
                }
                if (Slot >= 0)
                {
                    FCachedMarkerVisInfo& Info = Helmet->mCachedMarkerVisInfo[Slot];
                    Info.mfScreenX = ScreenX;
                    Info.mfScreenY = ScreenY;
                    Info.mfScreenXSize = Size * 40.f;
                    Info.mfScreenYSize = Size * 40.f;
                }
            }
        }
        if (!bShow && Slot > 0)
        {
            FCachedMarkerVisInfo& Info = Helmet->mCachedMarkerVisInfo[Slot];
            Info.mbVisible = 0;
            Info.mbTargeted = 0;
            Info.mfElapsedVisCheckTime = 0.f;
        }
    }

    for (INT i = 0; i < 20; i++)
    {
        FCachedMarkerVisInfo& Info = Helmet->mCachedMarkerVisInfo[i];
        if (Info.mpActor && !Info.mbUsedThisFrame)
        {
            Info.mpActor = nullptr;
            Info.mbTargeted = 0;
        }
    }
    // hit direction chevrons
    if (!Pawn->LastHitBy || Time - Pawn->LastHitLocalTime >= 0.5f)
    {
        Helmet->BlurCurrent = Helmet->BlurNormal;
        if (HUD->bScavangerHead)
            Helmet->BlurCurrent = 200;
    }
    else
    {
        const FLOAT Since = Time - Pawn->LastHitLocalTime;
        const FLOAT HitAlpha = 215.f - Since * 426.f;
        const BYTE FullAlpha = static_cast<BYTE>(static_cast<INT>(HitAlpha));
        // both builds compare against the floats nearest 1/3 and 1/6
        const INT Tier = 0.5f - Since <= 0.333333343f ? (0.5f - Since <= 0.166666672f ? 2 : 1) : 0;
        const AActor* Facing = (Pawn->IsA(APawn::StaticClass()) && Pawn->Controller) ? static_cast<AActor*>(Pawn->Controller) : Pawn;
        const FRotator ToHit = (Pawn->LastHitBy->Location - Pawn->Location).Rotation();
        INT EyeYaw = Facing->Rotation.Yaw % 0xffff;
        if (EyeYaw < 0)
            EyeYaw += 0xffff;
        INT HitYaw = ToHit.Yaw % 0xffff;
        if (HitYaw < 0)
            HitYaw += 0xffff;
        INT Delta = EyeYaw - HitYaw;
        if (Delta < 0)
            Delta += 0xffff;

        if (Delta < 0xe000 && Delta > 0x2000)
        {
            const UBOOL bLeft = Delta < 0x8000;
            const UBOOL bRight = Delta >= 0x8000;
            const FLOAT Edge = ScaleX * 800.f;
            const FLOAT Half = HitAlpha * 0.5f;
            const FLOAT Quarter = HitAlpha * 0.25f;
            const auto Chevron = [&](FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, BYTE Alpha)
            {
                const FColor Color(0x40, 0x40, 0xff, Alpha);
                if (bLeft)
                    Util->DrawTile(X1, Y1, X2, Y2, 0.f, 0.f, 64.f, 256.f, 0.f, Helmet->TexHit, Color);
                if (bRight)
                    Util->DrawTile(Edge - X1, Y1, Edge - X2, Y2, 0.f, 0.f, 64.f, 256.f, 0.f, Helmet->TexHit, Color);
            };
            const FLOAT TileW = ScaleX * 64.f;
            FLOAT X1 = ScaleX * 50.f;
            FLOAT Y1 = ScaleY * 167.f;
            FLOAT X2 = TileW + X1;
            Chevron(X1, Y1, X2, ScaleY * 256.f + Y1, Tier == 0 ? FullAlpha : static_cast<BYTE>(static_cast<INT>(Tier == 1 ? Half : Quarter)));

            X1 = X2 - TileW * 0.65f;
            const FLOAT Mid = ScaleY * 295.f;
            Y1 = Mid - ScaleY * 102.4f;
            X2 = ScaleX * 51.2f + X1;
            Chevron(X1, Y1, X2, ScaleY * 204.8f + Y1, Tier == 1 ? FullAlpha : static_cast<BYTE>(static_cast<INT>(Half)));

            X1 = X2 - TileW * 0.5f;
            Y1 = Mid - ScaleY * 76.8f;
            X2 = ScaleX * 38.4f + X1;
            Chevron(X1, Y1, X2, ScaleY * 153.6f + Y1, Tier == 2 ? FullAlpha : static_cast<BYTE>(static_cast<INT>(Tier == 0 ? Quarter : Half)));
        }
        Helmet->BlurCurrent = Helmet->BlurHit;
    }

    // the objective tracker
    if (Helmet->bShowObjectiveTracker)
    {
        const AActor* Facing = (Pawn->IsA(APawn::StaticClass()) && Pawn->Controller) ? static_cast<AActor*>(Pawn->Controller) : Pawn;
        const FRotator FacingRot = Facing->Rotation;
        AActor* Objective = Helmet->ObjectiveActor;
        FLOAT Radius = 0.f;
        if (Objective)
        {
            Helmet->ObjectivePosition = Objective->Location;
            if (Objective->StaticMesh)
                Radius = Objective->StaticMesh->GetRenderBoundingSphere(Objective).W;
        }
        const FVector ToObjective = (Helmet->ObjectivePosition - PawnEye).SafeNormal();

        // both builds test the cone against the view's rotation (the viewport's controller, +0x144), as the markers do;
        // the pawn's facing only turns the arrow
        UBOOL bArrow = (Viewport->Actor->Rotation.Vector() | ToObjective) < MarkerCone;
        if (!bArrow)
        {
            FCachedObjectiveVisInfo& Vis = Helmet->mCachedObjectiveVisInfo;
            Vis.mfElapsedVisCheckTime += DeltaTime;
            if (Vis.mfElapsedVisCheckTime < Helmet->VisCheckFrequency)
            {
                bArrow = !Vis.mbVisible;
            }
            else
            {
                FCheckResult Hit;
                const UBOOL bClear = XLevel->SingleLineCheck(Hit, Pawn, Helmet->ObjectivePosition - ToObjective * 250.f, PawnEye, 0x286);
                Vis.mfElapsedVisCheckTime = 0.f;
                Vis.mbVisible = bClear;
                bArrow = !bClear;
            }
        }

        if (bArrow)
        {
            Helmet->mCachedObjectiveVisInfo.mfElapsedVisCheckTime = Helmet->VisCheckFrequency;
            const FRotator ToRot = (Helmet->ObjectivePosition - Pawn->Location).Rotation();
            const FLOAT TextX = ScaleX * 400.f;
            const FLOAT TextY = ScaleY * 463.f;
            FLOAT RingX1 = TextX;
            FLOAT RingX2 = ScaleX * 656.f;
            FLOAT RingY1 = TextY;
            FLOAT RingY2 = ScaleY * 719.f;
            if (Owner->myHUD && Owner->myHUD->GameTypeMaterial)
            {
                RingX1 += ScaleX * 100.f;
                RingX2 += ScaleX * 100.f;
                RingY1 += ScaleY * 10.f;
                RingY2 += ScaleY * 10.f;
            }
            if (bSplit)
            {
                RingY1 -= ScaleY * 20.f;
                RingY2 -= ScaleY * 20.f;
            }
            const FLOAT Yaw = static_cast<FLOAT>(0xffff - (FacingRot.Yaw - ToRot.Yaw));
            const FLOAT Lift = ScaleY * 5.f;
            Util->DrawRotatedTile(Yaw, 12288.f, 0.f, RingX1, RingY1 + Lift, RingX2, RingY2 + Lift, 0.f, 0.f, 256.f, 256.f, 0.f,
                Helmet->TexObjectiveRing, ArgbColor(0x3fc8f0ff));
            Util->DrawRotatedTile(Yaw, 12288.f, 0.f, RingX1, RingY1, RingX2, RingY2, 0.f, 0.f, 256.f, 256.f, 0.f,
                Helmet->TexObjectiveRing, ArgbColor(0xffc8f0ff));

            const FLOAT Distance = (Helmet->ObjectivePosition - Pawn->Location).Size();
            // both builds pass the product in double precision
            const FString Text = FString::Printf(TEXT("%.1f"), static_cast<DOUBLE>(Distance) * static_cast<DOUBLE>(0.01f));
            FLOAT DrawX = TextX;
            FLOAT DrawY = TextY;
            if (Owner->myHUD && Owner->myHUD->GameTypeMaterial)
            {
                DrawX = ScaleX * 500.f;
                DrawY = ScaleY * (bSplit ? 453.f : 473.f);
            }
            Util->DrawString(static_cast<INT>(DrawX), static_cast<INT>(DrawY), *Text, Helmet->Orbit8Font, ArgbColor(0xffc8f0ff), ScaleX, ScaleY, true);
        }
        else if (Helmet->bBracketVisibleObjective)
        {
            FMatrix Rotation = FRotationTranslationMatrix(ToObjective.Rotation(), FVector(0.f, 0.f, 0.f));
            const FLOAT H = Radius * 0.5f;
            FVector Corners[4] = { FVector(0.f, H, -H), FVector(0.f, H, H), FVector(0.f, -H, H), FVector(0.f, -H, -H) };
            for (INT i = 0; i < 4; i++)
            {
                const FVector World = Rotation.TransformFVector(Corners[i]) + Helmet->ObjectivePosition;
                Corners[i] = ProjectToCanvas(World);
            }
            if (Abs(Corners[0].X - Corners[2].X) < 78.f)
            {
                const FLOAT Center = Abs(Corners[0].X - Corners[2].X) * 0.5f + Corners[2].X;
                Corners[0].X = Center + 39.f;
                Corners[1].X = Corners[0].X;
                Corners[2].X = Center - 39.f;
                Corners[3].X = Corners[2].X;
            }
            if (Abs(Corners[3].Y - Corners[1].Y) < 78.f)
            {
                const FLOAT Center = Abs(Corners[3].Y - Corners[1].Y) * 0.5f + Corners[1].Y;
                Corners[0].Y = Center + 39.f;
                Corners[1].Y = Center - 39.f;
                Corners[2].Y = Corners[1].Y;
                Corners[3].Y = Corners[0].Y;
            }
            UMaterial* Sheet = Helmet->LargeVisorIcons;
            const FLOAT InvW = 1.f / Sheet->MaterialUSize();
            const FLOAT InvH = 1.f / Sheet->MaterialVSize();
            // both builds keep the pulse as a byte, and take the faint copies' quarter of that byte
            const BYTE Alpha = static_cast<BYTE>(static_cast<INT>(sin(Time * 2.5f) * 200.0 + 55.0));
            FLOAT Angle = 24575.f;
            Util->PortOnScreen([&]()
            {
                for (INT i = 0; i < 4; i++)
                {
                    const FLOAT X = (Corners[i].X + LayoutPad) * CanvasW;
                    const FLOAT Y = Corners[i].Y * CanvasH;
                    Util->SetIconColor(FColor(0xff, 0xf0, 0xc8, static_cast<BYTE>(Alpha)));
                    Util->DrawRotatedIcon(Angle, Sheet, X, Y, 39.f, 39.f, InvW * 0.f, InvH * 360.f, InvW * 39.f, InvH * 399.f, 1.f, 1.f);
                    Util->SetIconColor(FColor(0xff, 0xf0, 0xc8, static_cast<BYTE>(static_cast<INT>(Alpha * 0.25f))));
                    Util->DrawRotatedIcon(Angle, Sheet, X, Y, 39.f, 39.f, InvW * 0.f, InvH * 360.f, InvW * 39.f, InvH * 399.f, 1.25f, 1.25f);
                    Util->DrawRotatedIcon(Angle, Sheet, X, Y, 39.f, 39.f, InvW * 0.f, InvH * 360.f, InvW * 39.f, InvH * 399.f, 0.75f, 0.75f);
                    Angle -= 16384.f;
                }
            });
        }
    }

    UBOOL bReticle = !Owner->bBriefing;
    UMaterial* Sheet = Helmet->LargeVisorIcons;
    const auto DrawSheetIcon = [&](FLOAT U1, FLOAT V1, FLOAT U2, FLOAT V2)
    {
        Util->DrawRotatedIcon(0.f, Sheet, 400.f, 300.f, 40.f, 40.f, U1, V1, U2, V2, 1.f, 1.f);
    };
    const auto TargetColor = [](FLOAT Fraction)
    {
        return FColor(0xb4, static_cast<BYTE>(static_cast<INT>(Fraction * 115.f + 140.f)), static_cast<BYTE>(static_cast<INT>((1.f - Fraction) * 115.f + 140.f)), 0xf0);
    };
    ASquadMarker* TargetMarker = Owner->TargetMarker;
    if (!TargetMarker && Owner->Target)
        TargetMarker = Owner->Target->SquadMarker;

    if (Owner->TargetType != 3 || Owner->TotalTimeToRevive <= Owner->HealingTime)
    {
        if (Helmet->PlayingHealSound)
        {
            HelmetStopSound(HUD, HUD->HealingTarget, 0.5f);
            Helmet->PlayingHealSound = 0;
        }
    }
    else
    {
        SetSquadCommandPrompt(Helmet, 0);
        const FLOAT Fraction = Owner->HealingTime / Owner->TotalTimeToRevive;
        bReticle = 0;
        DrawProgressRing(Helmet, Util, 400, 300, ArgbColor(0x5cc8f0ff), ArgbColor(0xffc8f0ff), Fraction, 1.f);
        Util->SetIconColor(TargetColor(Fraction));
        FLOAT U1, V1, U2, V2;
        if (!GetIconUVs(TargetMarker, Sheet, U1, V1, U2, V2, -1, -1))
        {
            const FLOAT InvW = 1.f / Sheet->MaterialUSize();
            const FLOAT InvH = 1.f / Sheet->MaterialVSize();
            U1 = InvW * 40.f;
            U2 = InvW * 79.f;
            V1 = InvH * 80.f;
            V2 = InvH * 119.f;
        }
        DrawSheetIcon(U1, V1, U2, V2);
        if (GEngine->Audio)
        {
            if (!Helmet->PlayingHealSound && Owner->HealingTime > 0.f)
            {
                HelmetPlaySound(HUD, HUD->HealingTarget, 2);
                Helmet->PlayingHealSound = 1;
            }
            else if (Helmet->PlayingHealSound && Owner->HealingTime == 0.f)
            {
                HelmetStopSound(HUD, HUD->HealingTarget, 0.5f);
                Helmet->PlayingHealSound = 0;
            }
        }
    }

    if (Owner->TargetType == 8 && Owner->Target)
    {
        AActivateItem* Item = Cast<AActivateItem>(Owner->Target);
        FLOAT Fraction = Item->FractionComplete;
        bReticle = 0;
        APawn* OwnerPawn = Owner->Pawn;
        if (Item->ActivateItemType != 7 || (Fraction = OwnerPawn->Health / OwnerPawn->MaxHealth) < 1.f)
        {
            DrawProgressRing(Helmet, Util, 400, 300, ArgbColor(0x5cc8f0ff), ArgbColor(0xffc8f0ff), Fraction, 1.f);
            Util->SetIconColor(TargetColor(Fraction));
            if (Item->DurationRemaining > 0.f)
            {
                // both builds round the seconds and never show :00, as the marker countdown below does, and scale the
                // text by a double 0.8
                INT Seconds = static_cast<INT>(Item->DurationRemaining + 0.5f) % 60;
                if (Seconds == 0)
                    Seconds = 1;
                const FString Text = FString::Printf(TEXT("%02i:%02i"), static_cast<INT>(Item->DurationRemaining) / 60, Seconds);
                Util->DrawString(static_cast<INT>(ScaleX * 400.f), static_cast<INT>(ScaleY * 240.f), *Text, Helmet->Orbit15Font, ArgbColor(0xffc8f0ff),
                    static_cast<FLOAT>(ScaleX * 0.8), static_cast<FLOAT>(ScaleY * 0.8), true);
            }
        }
        FLOAT U1, V1, U2, V2;
        if (GetIconUVs(TargetMarker, Sheet, U1, V1, U2, V2, -1, -1))
        {
            Util->SetIconColor(TargetColor(Fraction));
            DrawSheetIcon(U1, V1, U2, V2);
        }
    }

    if (Owner->TargetType == 12 || Owner->TargetType == 9)
    {
        bReticle = 0;
        Util->SetIconColor(ArgbColor(0xc8ff7878));
        Util->DrawRotatedIcon(0.f, Helmet->EventTimer, 400.f, 300.f, 0.f, 0.f, 0.f, 0.f, 1.f, 1.f, 1.f, 1.f);
        INT CellX = -1;
        INT CellY = -1;
        ASquadMarker* Icon = TargetMarker;
        if (!Icon)
        {
            if (Owner->TargetType == 12)
            {
                CellX = 0;
                CellY = 0;
            }
            else
            {
                CellX = 2;
                CellY = 9;
            }
        }
        else if (Owner->TargetType == 9)
        {
            Icon = nullptr;
            CellX = 2;
            CellY = 9;
        }
        FLOAT U1, V1, U2, V2;
        if (GetIconUVs(Icon, Sheet, U1, V1, U2, V2, CellX, CellY))
            DrawSheetIcon(U1, V1, U2, V2);
    }

    DWORD ColorBitsNow = 0x6ec8f0ff;
    UBOOL bDrawTargetIcon = 0;
    switch (Owner->TargetType)
    {
    case 1:
    case 2:
    case 3:
        ColorBitsNow = 0xdc82ff82;
        break;
    case 4:
        ColorBitsNow = 0xdcc5fafe;
        bDrawTargetIcon = 1;
        break;
    case 5:
        ColorBitsNow = 0xdceb8684;
        bDrawTargetIcon = 1;
        break;
    case 7:
    case 9:
    case 11:
        ColorBitsNow = 0xdcff8282;
        break;
    case 8:
    case 12:
        ColorBitsNow = 0xdcc5fafe;
        break;
    default:
        break;
    }
    if (bDrawTargetIcon)
    {
        FLOAT U1, V1, U2, V2;
        if (GetIconUVs(TargetMarker, Sheet, U1, V1, U2, V2, -1, -1))
        {
            bReticle = 0;
            Util->SetIconColor(ArgbColor(ColorBitsNow));
            DrawSheetIcon(U1, V1, U2, V2);
        }
    }

    if (Pawn->bDidDamageThisFrame)
        Helmet->TargetHitBlipTime = Helmet->TargetHitBlipDuration;
    if (Helmet->TargetHitBlipTime > 0.f)
    {
        const FLOAT Left = Helmet->TargetHitBlipTime - GUnknown462114;
        Helmet->TargetHitBlipTime = Left;
        if (Left >= 0.f)
        {
            Util->SetIconColor(FColor(0x80, 0x80, 0xff, static_cast<BYTE>(static_cast<INT>(Left / Helmet->TargetHitBlipDuration * 255.f))));
            Util->DrawRotatedIcon(0.f, Helmet->TexTargetBlip, 400.f, 300.f, 0.f, 0.f, 0.f, 0.f, 1.f, 1.f, 1.f, 1.f);
        }
        else
        {
            Helmet->TargetHitBlipTime = 0.f;
        }
    }

    if (Owner->TargetType > 3 && Owner->TargetType < 6)
    {
        Util->SetIconColor(ArgbColor(ColorBitsNow));
        const BYTE BaseAlpha = static_cast<BYTE>(ColorBitsNow >> 24);
        const INT Faded = static_cast<INT>((cos(Owner->TargetDuration * 3.f) * 0.25 + 0.699999988079071) * BaseAlpha);
        ColorBitsNow = (ColorBitsNow & 0xffffff) | (static_cast<DWORD>(Faded) << 24);
        Util->SetIconColor(ArgbColor(ColorBitsNow));
        FLOAT Size = 98.f;
        if (Owner->TargetDuration < 0.3f)
            Size = (1.f - Owner->TargetDuration * 3.33333325f) * 400.f + 98.f; // both builds: the float nearest 10/3
        Util->DrawRotatedIcon(0.f, Helmet->TexMarkerArrows, 400.f, 300.f, Size, Size, 0.f, 0.f, 1.f, 1.f, 1.f, 1.f);
        if (Owner->TargetMarker)
        {
            if (AActivateItem* Item = Cast<AActivateItem>(Owner->TargetMarker->Anchor))
            {
                if (Item->DurationRemaining > 0.f)
                {
                    INT Seconds = static_cast<INT>(Item->DurationRemaining + 0.5f) % 60;
                    if (Seconds == 0)
                        Seconds = 1;
                    const FString Text = FString::Printf(TEXT("%02i:%02i"), static_cast<INT>(Item->DurationRemaining) / 60, Seconds);
                    // both builds scale the text by a double 0.8
                    Util->DrawString(static_cast<INT>(ScaleX * 400.f), static_cast<INT>(ScaleY * 240.f), *Text, Helmet->Orbit15Font, ArgbColor(ColorBitsNow),
                        static_cast<FLOAT>(ScaleX * 0.8), static_cast<FLOAT>(ScaleY * 0.8), true);
                }
            }
        }
    }

    if (bReticle)
    {
        UMaterial* Reticle = nullptr;
        FColor ReticleColor = ArgbColor(ColorBitsNow);
        if (AWeapon* Weapon = Pawn->Weapon)
        {
            Reticle = Weapon->Reticle;
            const FString ClassName = Weapon->GetClass()->GetName();
            const UBOOL bSniper = ClassName == TEXT("DC17mSniper") || ClassName == TEXT("DC17mSniperMP");
            const UBOOL bRocket = ClassName == TEXT("RocketLauncher") || ClassName == TEXT("RocketLauncherMP");
            const UBOOL bMissile = ClassName == TEXT("MissileTurret") || ClassName == TEXT("MissileTurretMP");
            const UBOOL bBowcaster = ClassName == TEXT("Bowcaster") || ClassName == TEXT("BowcasterMP");
            if (bSniper)
            {
                if (Owner->FovAngle < 85.f)
                    DrawSniperScope(Helmet, Viewport, Owner, Time, DeltaTime, ScaleX, ScaleY, 0x82);
                else
                    Reticle = Helmet->TexSniperNonZoomReticle;
            }
            else if (bRocket)
            {
                // both builds draw the lock in the reticle colour at half its alpha; a held lock turns it red at the
                // reticle's own alpha, and the weapon's reticle below keeps the lock's colour
                const BYTE ReticleAlpha = ReticleColor.A;
                FColor LockColor = ReticleColor;
                LockColor.A = static_cast<BYTE>(ReticleAlpha >> 1);
                FLOAT Scale = 2.f;
                if (CallScript<UBOOL>(Weapon, TEXT("IsSecondaryTargetLocked")))
                {
                    LockColor = sin(Time * 20.f) < 0.0 ? ArgbColor(0x91ff8282) : ArgbColor(0xffff8282);
                    Scale = 1.25f;
                }
                else if (CallScript<UBOOL>(Weapon, TEXT("IsTargetLocked")))
                {
                    LockColor = ArgbColor(0xdcff8282);
                    LockColor.A = ReticleAlpha;
                    Scale = 1.25f;
                }
                else if (CallScript<UBOOL>(Weapon, TEXT("IsTargeting")))
                {
                    const FLOAT Total = CallScript<FLOAT>(Weapon, TEXT("GetTargetLockTime"));
                    const FLOAT Done = CallScript<FLOAT>(Weapon, TEXT("GetElapsedTargetLockTime"));
                    Scale = (Total - Done) / Total * 0.75f + 1.25f;
                }
                Util->SetIconColor(LockColor);
                Util->DrawRotatedIcon(0.f, CallScript<UMaterial*>(Weapon, TEXT("GetLockReticle")), 400.f, 300.f, 0.f, 0.f, 0.f, 0.f, 1.f, 1.f, Scale, Scale);
                LockColor.A = ReticleAlpha;
                ReticleColor = LockColor;
            }
            else if (bMissile)
            {
                if (Owner->Target && (Owner->TargetType == 7 || Owner->TargetType == 1))
                    Reticle = Helmet->TexTrandoRollReticle;
            }
            else if (bBowcaster)
            {
                if (Owner->FovAngle < 85.f)
                    DrawBowcasterCharge(Helmet, Util, Weapon);
            }
            else if (Owner->FovAngle < 85.f)
            {
                bReticle = 0;
            }
        }
        if (bReticle && Reticle)
        {
            Util->SetIconColor(ReticleColor);
            Util->DrawRotatedIcon(0.f, Reticle, 400.f, 300.f, 0.f, 0.f, 0.f, 0.f, 1.f, 1.f, 1.f, 1.f);
        }
    }

    if (Helmet->bDoingFade)
    {
        BYTE FadeAlpha = 0xff;
        if (Helmet->FadeTime != 0.f)
        {
            Helmet->ElapsedFadeTime += DeltaTime;
            if (Helmet->FadeTime <= 0.f)
            {
                if (Helmet->ElapsedFadeTime < 0.f - Helmet->FadeTime)
                    FadeAlpha = static_cast<BYTE>(0xff - static_cast<INT>(-(Helmet->ElapsedFadeTime / Helmet->FadeTime) * 255.f));
                else
                    Helmet->bDoingFade = 0;
            }
            else if (Helmet->ElapsedFadeTime < Helmet->FadeTime)
            {
                FadeAlpha = static_cast<BYTE>(static_cast<INT>(Helmet->ElapsedFadeTime / Helmet->FadeTime * 255.f));
            }
            else
            {
                Helmet->FadeTime = 0.f;
            }
        }
        if (Helmet->bDoingFade)
        {
            FColor FadeColor = Helmet->FadeColor;
            FadeColor.A = FadeAlpha;
            Util->SetIconColor(FadeColor);
            UBitmapMaterial* Clone = static_cast<UBitmapMaterial*>(Helmet->CloneVisorIcons);
            const FLOAT U = 241.f / Clone->USize;
            const FLOAT V = 503.f / Clone->VSize;
            Util->DrawRotatedIcon(0.f, Clone, 400.f, 300.f, 800.f, 600.f, U, V, U, V, 1.f, 1.f);
        }
    }

    if (GEngine->Audio && Helmet->LastTargetType != Owner->TargetType)
    {
        Helmet->LastTargetType = Owner->TargetType;
        USound* Sound;
        switch (Owner->TargetType)
        {
        case 1: Sound = HUD->TargetFriend; break;
        case 2: Sound = HUD->TargetFriendInjured; break;
        case 3: Sound = HUD->TargetFriendToHeal; break;
        case 4: Sound = HUD->TargetMarker; break;
        case 5: Sound = HUD->TargetMarkerCancel; break;
        case 6: Sound = HUD->TargetPickup; break;
        case 7:
        case 11: Sound = HUD->TargetEnemy; break;
        case 8: Sound = HUD->TargetPanel; break;
        default: Sound = HUD->TargetNormal; break;
        }
        HelmetPlaySound(HUD, Sound, 0);
    }

    Helmet->LastTime = Time;
    Util->Flush();
}

// port: frames rendered, for the level render counts in UnRenderLevel.cpp
INT GPortPlayerFrames = 0;

void FPlayerSceneNode::Render(FRenderInterface* RI)
{
    FPortZone PAll(PZ_PlayerNode);
    GPortPlayerFrames++;
    Viewport->BeginRenderEvent(TEXT("===PlayerSceneNode::Render==="), 0x7f, 0, 0xff, 0xff);
    if (GIsLoadingLevel)
        return;
    UClient* Client = GEngine->Client;
    const INT FSAA = Client->FSAA;
    ALevelInfo* Info = Level->GetLevelInfo();
    AGameReplicationInfo* GRI = Info ? Info->GRI : nullptr;
    if (GRI && GRI->bDedicatedServer)
    {
        // a dedicated server's own view is only its menus
        RI->PushState(0x8000000e);
        RI->Clear(1, FColor(0, 0, 0, 255), 1, 1.f, 1, 0);
        Viewport->Canvas->Update();
        Viewport->Canvas->Flush();
        if (Viewport->InteractionMaster)
            Viewport->InteractionMaster->MasterProcessPreRender(Viewport->Canvas);
        Viewport->Canvas->Flush();
        // pc (engine 0x104b14a0): the hud is drawn only while the view shows actors (ShowFlags bit 3)
        if (Viewport->Actor->ShowFlags & 8)
        {
            GUglyHackFlags |= 1;
            if (Viewport->Actor->myHUD)
            {
                Viewport->Actor->myHUD->eventPostRender(Viewport->Canvas);
                Viewport->Actor->myHUD->eventPostRenderMenus(Viewport->Canvas);
            }
            Viewport->Canvas->Flush();
            GUglyHackFlags &= ~1;
        }
        if (Viewport->InteractionMaster)
            Viewport->InteractionMaster->MasterProcessPostRender(Viewport->Canvas);
        Viewport->Canvas->Flush();
        RI->PopState(0);
        Viewport->EndRenderEvent();
        return;
    }

    APlayerController* Actor = Viewport->Actor;
    RI->PushState(0x8000000e);
    const UBOOL bSplitScreen = Client->Viewports.Num() > 1;
    const UBOOL bNoHUD = Client->NoHUD != 0;
    const INT NoHUDArms = Viewport->NoHUDArms;
    const UBOOL bHelmetHUD = !bNoHUD && !bSplitScreen && Actor->bVisor && Actor->Level->NetMode == 0;
    UFrameFX* FrameFX = nullptr;
    UHelmet* Helmet = nullptr;
    UBOOL bUseFrameFX = 0;
    if (Viewport->Unknown120 && Actor->RendMap == 5)
    {
        Helmet = Actor->Helmet;
        if (!bSplitScreen)
        {
            bUseFrameFX = !Client->FrameFXDisabled;
            FrameFX = Actor->FrameFX;
            if (!FrameFX)
                bUseFrameFX = 0;
            else
                UpdateFrameFX(FrameFX, Viewport, RI, static_cast<AZoneInfo*>(Level->GetZoneActor(ViewZone)), FSAA);
        }
    }
    RI->SetAntiAliasing(FSAA != 0);
    Viewport->BeginRenderEvent(TEXT("Draw World"), 0xff, 0xff, 0, 0xff);
    if (bUseFrameFX && !FSAA)
        BeginFrameScene(RI);
    RI->Clear(1, Actor->CurrentDistanceFogColor, 1, 1.f, 0, 0);
    if (Actor->RendMap == 8)
        RI->SetStencilOp(8, 0, 0, 1, 1, 7, 15);
    ResetShadowBitmaps();
    FLevelSceneNode::Render(RI);
    if (Actor->myHUD && !bNoHUD && !NoHUDArms)
    {
        if (Helmet)
            UpdateHelmetAmmo(Helmet, Viewport);
        // the distortion pass at the end of the level still needs the scene's depth
        if (!LevelHasDistortion())
            RI->Clear(0, FColor(0, 0, 0, 255), 1, 1.f, 0, ~static_cast<DWORD>(Actor->RendMap == 8 ? 15 : 0));
        Actor->myHUD->eventPostRender(Viewport->Canvas);
    }
    if (Actor->myHUD)
        Actor->myHUD->eventPostRenderMenus(Viewport->Canvas);
    if (Actor->RendMap == 8)
        DrawOverdrawLegend(Viewport, RI);
    if (bUseFrameFX && !FSAA)
        EndFrameScene(RI);
    Viewport->EndRenderEvent();
    if (bUseFrameFX)
    {
        if (FSAA)
            ResolveFrameSceneAA(RI);
        Viewport->BeginRenderEvent(TEXT("Accumulate WorkingTarget"), 0xff, 0xff, 0, 0xff);
        PortZoneEnter(PZ_FrameFX);
        AccumulateFrameFX(FrameFX, Viewport, RI);
        PortZoneLeave();
        Viewport->EndRenderEvent();
        Viewport->BeginRenderEvent(TEXT("Mip WorkingTarget"), 0xff, 0xff, 0, 0xff);
        PortZoneEnter(PZ_FrameFX);
        MipFrameFX(FrameFX, Viewport, RI);
        PortZoneLeave();
        Viewport->EndRenderEvent();
    }

    const DWORD StencilKeep = ~static_cast<DWORD>(Actor->RendMap == 8 ? 15 : 0);
    Viewport->BeginRenderEvent(TEXT("Draw To Front Buffer"), 0xff, 0xff, 0, 0xff);
    PortZoneEnter(PZ_FrameFX);
    if (bUseFrameFX)
    {
        PresentFrameFX(FrameFX, Viewport, RI);
        EndLevelRender();
        RI->Clear(0, FColor(0, 0, 0, 255), 1, 1.f, 0, StencilKeep);
    }
    PortZoneLeave();
    Viewport->EndRenderEvent();
    if (Viewport->InteractionMaster)
        Viewport->InteractionMaster->MasterProcessPreRender(Viewport->Canvas);
    // port: the helmet's three parts are told apart in the profile's "time by helmet" line. the names are native, or
    // the level change's name purge would delete them, as nothing else refers to them
    const auto PortNativeName = [](const TCHAR* Text)
    {
        const FName Name(Text, FNAME_Add);
        FName::GetEntry(Name.GetIndex())->Flags |= RF_Native;
        return Name;
    };
    static const FName NAME_PortHelmetVision = PortNativeName(TEXT("HelmetVision")), NAME_PortHelmetStatus = PortNativeName(TEXT("HelmetStatus")),
        NAME_PortHelmetHUD = PortNativeName(TEXT("HelmetHUD"));
    if (Helmet)
    {
        FPortZone PortVision(PZ_Helmet, NAME_PortHelmetVision.GetIndex(), 0);
        UpdateHelmetVision(Helmet, Viewport);
    }
    // the status display goes to the scene target, which the helmet's interior shows
    if (bHelmetHUD && FrameFX)
    {
        Viewport->BeginRenderEvent(TEXT("Draw HUD To WorkingTarget"), 0xff, 0xff, 0, 0xff);
        PortZoneEnterTagged(PZ_Helmet, NAME_PortHelmetStatus.GetIndex(), 0);
        BeginFrameScene(RI);
        RI->Clear(1, FColor(0, 0, 0, 0), 1, 1.f, 0, StencilKeep);
        if (!bNoHUD && Helmet)
            DrawHelmetStatus(Helmet, Viewport);
        EndFrameScene(RI);
        PortZoneLeave();
        Viewport->EndRenderEvent();
    }
    Viewport->BeginRenderEvent(TEXT("Draw Helmet To Back Buffer"), 0xff, 0xff, 0, 0xff);
    PortZoneEnterTagged(PZ_Helmet, NAME_PortHelmetHUD.GetIndex(), 0);
    if (!bNoHUD && Helmet)
    {
        RI->Clear(0, FColor(0, 0, 0, 255), 1, 1.f, 0, StencilKeep);
        DrawHelmetHUD(Helmet, Viewport, RI);
    }
    PortZoneLeave();
    Viewport->EndRenderEvent();

    Viewport->BeginRenderEvent(TEXT("Draw Additional UI"), 0xff, 0xff, 0, 0xff);
    PortZoneEnter(PZ_UI);
    if (Viewport->InteractionMaster)
        Viewport->InteractionMaster->MasterProcessPostRender(Viewport->Canvas);
    Viewport->Canvas->Update();
    Viewport->Canvas->Flush();
    if (Actor)
    {
        Actor->DrawPlayerNames(this);
        Viewport->Canvas->Flush();
    }
    if (GAudioSubsystem)
        GAudioSubsystem->Render(0);
    PortZoneLeave();
    Viewport->EndRenderEvent();

    Viewport->BeginRenderEvent(TEXT("Render Shadows"), 0xff, 0xff, 0, 0xff);
    { FPortZone P9(PZ_ShadowBitmaps); RenderShadowBitmaps(Viewport); }
    Viewport->EndRenderEvent();
    if (FSAA)
        RI->SetAntiAliasing(0);

    Viewport->BeginRenderEvent(TEXT("Update EnvMaps"), 0xff, 0xff, 0, 0xff);
    if (Client->BumpmappingQuality)
    {
        if (!GCubemapManager)
            GCubemapManager = static_cast<UCubemapManager*>(UObject::StaticConstructObject(UCubemapManager::StaticClass(), UObject::GetTransientPackage(),
                FName(TEXT("CubemapManager"), FNAME_Add), 0x4000004, nullptr, GError));
        GCubemapManager->Unknown28 |= 1;
    }
    else if (GCubemapManager)
    {
        GCubemapManager->Unknown28 &= ~1u;
    }
    Viewport->EndRenderEvent();
    ReleaseAgedDynamicVertexBuffers(Viewport);
    RI->PopState(0);
    Viewport->EndRenderEvent();
}

// ---------------------------------------------------------------------------------------------- light maps

namespace
{
    // 0x004a0140 and 0x004a1940. a fast 1/sqrt from the exponent and mantissa bits.
    FLOAT GInvSqrtExponent[0x200];
    FLOAT GInvSqrtMantissa[0x400];
    // 0x004a2940. a fast sqrt from the low exponent bit and the mantissa; odd exponents use the first half.
    DWORD GSqrtTable[0x800];
    // 0x004a4940. the falloff over 4096 steps of squared distance.
    FLOAT GLightFalloff[0x1000];
    // 0x004a8940. blur weights of seven shadow bits for four texels, one DWORD per row.
    DWORD GShadowBlur[0x80][4];

    DWORD FloatBits(FLOAT F)
    {
        DWORD Bits;
        memcpy(&Bits, &F, sizeof(Bits));
        return Bits;
    }

    FLOAT BitsFloat(DWORD Bits)
    {
        FLOAT F;
        memcpy(&F, &Bits, sizeof(F));
        return F;
    }

    // 0x00161cef, the static initializer of the tables above
    struct FLightTables
    {
        FLightTables()
        {
            for (INT i = 0; i < 0x1000; i++)
                GLightFalloff[i] = Clamp(1.f - i * 0.000244140625f, 0.f, 1.f);

            // 0x001606e6
            for (DWORD i = 0; i < 0x200; i++)
            {
                const FLOAT Value = powf(fabsf(BitsFloat(i << 23)), -0.5f);
                GInvSqrtExponent[i] = std::isfinite(Value) ? Value : 0.f;
            }
            for (DWORD i = 0; i < 0x400; i++)
            {
                const FLOAT Value = powf(fabsf(BitsFloat(0x3f800000 + i * 0x2000)), -0.5f);
                GInvSqrtMantissa[i] = std::isfinite(Value) ? Value : 0.f;
            }

            const FLOAT Root2 = sqrtf(2.f);
            for (DWORD i = 0; i < 0x400; i++)
            {
                const FLOAT Root = BitsFloat(FloatBits(sqrtf(BitsFloat(0x3f800000 + i * 0x2000))) + 0xe0000000);
                GSqrtTable[i] = FloatBits(Root * Root2);
                GSqrtTable[0x400 + i] = FloatBits(Root + Root);
            }

            static const INT Kernel[3][3] = { { 0x18, 0x28, 0x18 }, { 0x28, 0x40, 0x28 }, { 0x18, 0x28, 0x18 } };
            INT Total = 0;
            for (INT Y = 0; Y < 3; Y++)
                for (INT X = 0; X < 3; X++)
                    Total += Kernel[Y][X];
            for (INT Bits = 0; Bits < 0x80; Bits++)
            {
                for (INT Row = 0; Row < 3; Row++)
                {
                    DWORD Packed = 0;
                    for (INT Texel = 0; Texel < 4; Texel++)
                    {
                        INT Sum = 0;
                        for (INT Column = 0; Column < 3; Column++)
                            if (Bits & (1 << (Texel + Column + 1)))
                                Sum += Kernel[Row][Column];
                        Packed += static_cast<DWORD>(Sum * 0xff / Total) << (Texel * 8);
                    }
                    GShadowBlur[Bits][Row] = Packed;
                }
            }
        }
    } GLightTables;

    FLOAT FastInvSqrt(FLOAT F)
    {
        const DWORD Bits = FloatBits(F);
        return GInvSqrtMantissa[(Bits >> 13) & 0x3ff] * GInvSqrtExponent[Bits >> 23];
    }

    FLOAT FastSqrt(FLOAT F)
    {
        const DWORD Bits = FloatBits(F);
        return BitsFloat(GSqrtTable[(Bits >> 13) & 0x7ff] + ((Bits & 0x7f000000) >> 1));
    }

    // 0x000c5184
    FLOAT TableCos(FLOAT Radians)
    {
        return GMath.SinTab(0x4000 - static_cast<INT>(Radians * 65536.f * 0.15915494f));
    }

    FDynamicLight* GetDynamicLight(AActor* Actor)
    {
        if (!Actor->LightRenderData)
            Actor->LightRenderData = new FDynamicLight(Actor);
        if (Actor->LightRenderData->Revision != Actor->RenderRevision)
            Actor->LightRenderData->Update();
        return Actor->LightRenderData;
    }

    // what a light map keeps in the cache, followed by its texels and light flags
    struct FLightMapCache
    {
        FColor* Pixels;
        INT*    LightFlags;
        INT     SizeX;
        INT     SizeY;
        INT     NumLights;
        UBOOL   bDynamic;

        // 0x00160656
        void Init(INT InSizeX, INT InSizeY, INT InNumLights)
        {
            bDynamic = 0;
            SizeX = InSizeX;
            NumLights = InNumLights;
            SizeY = InSizeY;
            Pixels = reinterpret_cast<FColor*>(this + 1);
            LightFlags = reinterpret_cast<INT*>(Pixels + InSizeX * InSizeY);
        }
    };

    // 0x00162031. a light's shadow bits blurred up to one byte per texel over its rectangle.
    BYTE* BuildShadowMask(const FModelUnknown30* Entry, INT MinX, INT MinY, INT MaxX, INT MaxY)
    {
        if (!Entry || MaxY == MinY)
        {
            const INT Size = (MaxX - MinX + 1) * (MaxY - MinY + 1);
            BYTE* Mask = static_cast<BYTE*>(GMem.PushBytes(Size, 16));
            memset(Mask, 0xff, Size);
            return Mask;
        }

        const INT Stride = Entry->Stride;
        const INT Size = Entry->Rows * Stride * 8;
        DWORD* Mask = reinterpret_cast<DWORD*>(GMem.PushBytes(Size, 16));
        memset(Mask, 0, Size);

        const BYTE* Row = &Entry->Visibility[0];
        DWORD* Above = Mask;
        DWORD* Center = Mask;
        DWORD* Below = Mask + Stride * 2;
        for (INT Y = 0; Y < Entry->Rows; Y++)
        {
            const BYTE* Source = Row + 1;
            DWORD Bits = static_cast<DWORD>(Row[0]) << 10;
            if (Bits & 0x400)
                Bits |= 0x300;
            for (INT X = 0; X < Entry->Stride; X++)
            {
                DWORD Next;
                if (X < Entry->Stride - 1)
                    Next = static_cast<DWORD>(*Source++) << 10;
                else
                    Next = ((Bits >> 8) & 0x200) ? 0xc00 : 0;
                Bits = (Bits >> 8) + Next;

                const DWORD* Blur = GShadowBlur[Bits & 0x7f];
                Above[0] += Blur[0];
                Center[0] += Blur[1];
                Below[0] += Blur[2];
                Blur = GShadowBlur[(Bits >> 4) & 0x7f];
                Above[1] += Blur[0];
                Center[1] += Blur[1];
                Below[1] += Blur[2];
                Above += 2;
                Center += 2;
                Below += 2;
            }
            Row += Entry->Stride;
            if (Y == 0)
                Above -= Stride * 2;
            if (Y == Entry->Rows - 2)
                Below -= Stride * 2;
        }
        return reinterpret_cast<BYTE*>(Mask);
    }

    // walks a rectangle of texels, handing each its offset from the light and its mask byte
    template <typename FEffect>
    void WalkTexels(BYTE* Out, const BYTE* Mask, INT Width, INT Height, INT MaskSkip, FVector V,
        const FVector& XAxis, const FVector& YAxis, FEffect Effect)
    {
        for (INT Y = 0; Y < Height; Y++)
        {
            for (INT X = 0; X < Width; X++)
            {
                *Out++ = Effect(V, *Mask++);
                V = V + XAxis;
            }
            Mask += MaskSkip;
            V = V + YAxis - XAxis * static_cast<FLOAT>(Width);
        }
    }

    // 0x001621cf. one light's brightness over a rectangle of a light map.
    BYTE* LightMapBrightness(const BYTE* Mask, const FBspSurf& Surf, const FLightMap& LightMap, const FModelUnknown30* Entry,
        INT MinX, INT MinY, INT MaxX, INT MaxY, const FDynamicLight& Light)
    {
        const INT Width = MaxX - MinX + 1;
        const INT Height = MaxY - MinY + 1;
        const INT MaskStride = Entry ? Entry->Stride * 8 : Width;
        BYTE* Result = static_cast<BYTE*>(GMem.PushBytes(Width * Height, 16));
        AActor* Actor = Light.Actor;
        const FVector Normal(Surf.Plane.X, Surf.Plane.Y, Surf.Plane.Z);

        if (Actor->LightEffect == 0x13)
        {
            // the xbox walks the whole light map here. sunlight's rectangle is the whole map.
            FLOAT Intensity = (FVector(0.f, 0.f, 0.f) - Light.Direction) | Normal;
            if (Surf.PolyFlags & 0x100)
                Intensity = Abs(Intensity);
            else if (Intensity < 0.f)
                Intensity = 0.f;
            BYTE* Out = Result;
            const BYTE* Source = Mask;
            for (INT Y = 0; Y < Height; Y++)
            {
                for (INT X = 0; X < Width; X++)
                    *Out++ = static_cast<BYTE>(appRound(Source[X] * Intensity));
                Source += MaskStride;
            }
            return Result;
        }

        const FLOAT Inner = Light.InnerRadius;
        const FLOAT InnerSquared = Inner * Inner;
        const FLOAT Scale = 4093.f / (Light.Radius * Light.Radius - InnerSquared);
        const FLOAT InvRadius = 1.f / Max(Light.Radius, 1.f);
        const FLOAT Time = Actor->Level->TimeSeconds;
        const FVector XAxis = LightMap.XAxis;
        const FVector YAxis = LightMap.YAxis;
        const FVector Start = LightMap.Origin - Light.Position
            + XAxis * (static_cast<FLOAT>(MinX) + 0.5f) + YAxis * (static_cast<FLOAT>(MinY) + 0.5f);
        const INT MaskSkip = MaskStride - Width;

        const auto Falloff = [&](FLOAT DistSquared)
        {
            return GLightFalloff[appRound(Clamp((DistSquared - InnerSquared) * Scale, 0.f, 4095.f))];
        };
        const auto Incidence = [&](const FVector& V, FLOAT InvDist) { return Abs((Normal | V) * InvDist); };
        const auto ToByte = [](FLOAT F) { return static_cast<BYTE>(appRound(F)); };
        const auto Walk = [&](auto Effect) { WalkTexels(Result, Mask, Width, Height, MaskSkip, Start, XAxis, YAxis, Effect); };
        const auto LinearFade = [&](FLOAT DistSquared)
        {
            return Max(1.f - Clamp((FastSqrt(DistSquared) - Inner) / (Light.Radius - Inner), 0.f, 1.f), 0.f);
        };

        switch (Actor->LightEffect)
        {
        case 0x4:
        {
            const FLOAT Spin = Actor->LightPeriod ? Time * 35.0 / Actor->LightPeriod : 0.f;
            const FLOAT Base = Actor->LightPhase * 0.09817477315664291 + Spin + 6.2831854820251465;
            Walk([&](const FVector& V, BYTE M) -> BYTE
            {
                const FLOAT DistSquared = V.SizeSquared();
                if (!M)
                    return 0;
                const FLOAT Inc = Incidence(V, FastInvSqrt(DistSquared));
                const FLOAT Angle = fmod(atan2(V.X, V.Y) * 4.0 + Base, 25.132741928100586);
                if (Angle < 3.1415927f || Angle > 9.42477822303772)
                    return 0;
                FLOAT Value = (TableCos(Angle) + 1.0) * 0.5;
                const FLOAT Planar = (V.X * V.X + V.Y * V.Y) * 6e-5;
                if (Planar < 1.f)
                    Value *= Planar;
                return ToByte(M * Falloff(DistSquared) * Value * Inc);
            });
            return Result;
        }
        case 0x12:
            Walk([&](const FVector& V, BYTE M) -> BYTE
            {
                const FLOAT DistSquared = V.SizeSquared();
                if (!M)
                    return 0;
                const FLOAT Inc = Incidence(V, FastInvSqrt(DistSquared));
                FLOAT Value = (TableCos(Time * 3.5 + atan2(V.X, V.Y) * 6.0) + 1.0) * 0.5;
                const FLOAT Planar = (V.X * V.X + V.Y * V.Y) * 0.0001f;
                if (Planar < 1.f)
                    Value = (1.0 - Planar) + Value * Planar;
                return ToByte(M * Falloff(DistSquared) * Value * Inc);
            });
            return Result;
        case 0x5:
        case 0x6:
        {
            const UBOOL bFast = Actor->LightEffect == 0x6;
            Walk([&](const FVector& V, BYTE M) -> BYTE
            {
                const FLOAT DistSquared = V.SizeSquared();
                if (!M)
                    return 0;
                const FLOAT Inc = Incidence(V, FastInvSqrt(DistSquared));
                const INT Dist = static_cast<INT>(FastSqrt(DistSquared));
                const DOUBLE Wave = ((bFast ? Dist >> 2 : Dist) - Time * 35.0) * (bFast ? 2048.0 : 1024.0);
                const FLOAT Value = GMath.SinTab(static_cast<INT>(Wave)) * 0.3 + 0.7;
                return ToByte(Value * Falloff(DistSquared) * M * Inc);
            });
            return Result;
        }
        case 0x9:
            Walk([&](const FVector& V, BYTE M) -> BYTE
            {
                const FLOAT DistSquared = V.SizeSquared();
                if (!M)
                    return 0;
                const FLOAT Inc = Incidence(V, FastInvSqrt(DistSquared));
                const INT A = static_cast<INT>(FastSqrt(DistSquared) * 8.0);
                const DOUBLE T = Time * 4000.0;
                const DOUBLE P1 = GMath.SinTab(0x4000 - static_cast<INT>((A + T) * -16.0)) * 0.1 + 0.9;
                const DOUBLE P2 = GMath.SinTab(static_cast<INT>((A * 2 - T) * 16.0)) * 0.1 + 0.9;
                const DOUBLE P3 = GMath.SinTab(static_cast<INT>(((A >> 1) - T) * 16.0)) * 0.1 + 0.9;
                return ToByte(P1 * P2 * P3 * Falloff(DistSquared) * M * Inc);
            });
            return Result;
        case 0xa:
            Walk([&](const FVector& V, BYTE M) -> BYTE
            {
                const FLOAT DistSquared = V.SizeSquared();
                if (!M)
                    return 0;
                const FLOAT Inc = Incidence(V, FastInvSqrt(DistSquared));
                const FLOAT Planar = V.X * V.X + V.Y * V.Y;
                const FLOAT Root = Planar != 0.f ? appSqrt(Planar) : 0.f;
                const DOUBLE T = Time * 5.0;
                const DOUBLE A = (TableCos(atan2(V.X, V.Y) * 11.0 + T) + 1.0) * 0.5;
                const DOUBLE B = (TableCos(atan2(Root, V.Z) * 11.0 + T) + 1.0) * 0.5;
                FLOAT Value = (A + B) - B * A;
                if (Planar * 5e-5 < 1.0)
                    Value *= Planar * 5e-5;
                return ToByte(M * (1.0 - Value) * Falloff(DistSquared) * Inc);
            });
            return Result;
        case 0x11:
            Walk([&](const FVector& V, BYTE M) -> BYTE
            {
                const INT Value = appRound(M * (1.0 - (V.X * V.X + V.Y * V.Y) * InvRadius * InvRadius));
                return static_cast<BYTE>(Max(Value, 0));
            });
            return Result;
        case 0x10:
            Walk([&](const FVector& V, BYTE M) -> BYTE
            {
                const FLOAT DistSquared = V.SizeSquared();
                if (!M)
                    return 0;
                const FLOAT Inc = Incidence(V, FastInvSqrt(DistSquared));
                const FLOAT Root = FastSqrt(V.X * V.X + V.Y * V.Y);
                const DOUBLE Value = (TableCos(Time * 5.0 + atan2(Root, V.Z) * 11.0) + 1.0) * 0.5;
                return ToByte(Value * Falloff(DistSquared) * M * Inc);
            });
            return Result;
        }

        const BYTE Ambient = Actor->ShadowAmbient;
        if (!Actor->LightCone)
        {
            if (Actor->LightEffect == 0xd || Actor->LightEffect == 0x14)
            {
                if (!Ambient)
                {
                    Walk([&](const FVector& V, BYTE M) -> BYTE
                    {
                        return M ? ToByte(M * LinearFade(V.SizeSquared())) : 0;
                    });
                    return Result;
                }
                Walk([&](const FVector& V, BYTE M) -> BYTE
                {
                    const FLOAT Fade = LinearFade(V.SizeSquared());
                    if (M >= 0xfe)
                        return ToByte(M * Fade);
                    const INT Top = appRound(Fade * 254.f) & 0xff;
                    const INT Floor = Min(M + Ambient, Top);
                    return static_cast<BYTE>(static_cast<INT>((Top - Floor) * (1.f - Clamp(Fade, 0.f, 1.f)) + Floor));
                });
                return Result;
            }
            if (Actor->LightEffect == 0xe)
            {
                Walk([&](const FVector& V, BYTE M) -> BYTE
                {
                    const FLOAT Dist = FastSqrt(V.SizeSquared()) * InvRadius;
                    if (!M || Dist >= 1.f || Dist <= 0.8)
                        return 0;
                    return ToByte(M * (1.0 - Abs(Dist - 0.9) * 10.0));
                });
                return Result;
            }
            if (!Ambient)
            {
                Walk([&](const FVector& V, BYTE M) -> BYTE
                {
                    const FLOAT DistSquared = V.SizeSquared();
                    if (!M)
                        return 0;
                    return ToByte(M * Falloff(DistSquared) * Incidence(V, FastInvSqrt(DistSquared)));
                });
                return Result;
            }
            const FLOAT Lit = 1.f - Ambient * 0.003921569f;
            Walk([&](const FVector& V, BYTE M) -> BYTE
            {
                const FLOAT DistSquared = V.SizeSquared();
                const FLOAT Inc = Incidence(V, FastInvSqrt(DistSquared));
                return ToByte((M * Inc * Lit + Ambient) * Falloff(DistSquared));
            });
            return Result;
        }

        // a cone. the xbox aims a pawn's light along its controller.
        const APawn* Pawn = Cast<APawn>(Actor);
        const FRotator Aim = Pawn && Pawn->Controller ? Pawn->Controller->Rotation : Actor->Rotation;
        const FVector Direction = Aim.Vector();
        const FLOAT Cone = 1.f - Actor->LightCone * 0.00390625f;
        const FLOAT InvCone = 1.f / (1.f - Cone);
        Walk([&](const FVector& V, BYTE M) -> BYTE
        {
            const FLOAT DistSquared = V.SizeSquared();
            if (!Ambient && !M)
                return 0;
            const FLOAT Spot = Direction | V;
            if (Spot <= 0.f || Spot * Spot <= DistSquared * Cone * Cone)
                return 0;
            const FLOAT InvDist = FastInvSqrt(DistSquared);
            const FLOAT Fade = Spot * InvCone * InvDist - InvCone * Cone;
            const FLOAT Soft = Fade * Fade;
            const BYTE Lit = ToByte(M * Falloff(DistSquared) * Soft * Incidence(V, InvDist));
            return Ambient ? Max(Lit, ToByte(Ambient * Falloff(DistSquared) * Soft)) : Lit;
        });
        return Result;
    }

    // 0x001607d7. adds a light's color over a rectangle of texels, scaled by the brightness bytes.
    void AddLightColor(const BYTE* Brightness, INT MinX, INT MinY, INT MaxX, INT MaxY, const FDynamicLight& Light,
        FColor* Dest, INT DestStride)
    {
        // the xbox masks shifts to five bits, so a channel of zero wraps its shift
        const auto Shift = [](FLOAT Channel) { return (32 - appCeilLogTwo(static_cast<DWORD>(static_cast<INT>(Channel * 256.f)))) & 31; };
        const INT ShiftR = Shift(Light.Color.X);
        const INT ShiftG = Shift(Light.Color.Y);
        const INT ShiftB = Shift(Light.Color.Z);
        const INT StepR = appRound(static_cast<FLOAT>(1 << ShiftR) * Light.Color.X);
        const INT StepG = appRound(static_cast<FLOAT>(1 << ShiftG) * Light.Color.Y);
        const INT StepB = appRound(static_cast<FLOAT>(1 << ShiftB) * Light.Color.Z);

        FColor Table[256];
        DWORD R = 0, G = 0, B = 0;
        for (INT i = 0; i < 256; i++)
        {
            Table[i] = FColor(static_cast<BYTE>(Min<DWORD>(B >> ShiftB, 0xff)), static_cast<BYTE>(Min<DWORD>(G >> ShiftG, 0xff)),
                static_cast<BYTE>(Min<DWORD>(R >> ShiftR, 0xff)), 0xff);
            R += StepR;
            G += StepG;
            B += StepB;
        }

        for (INT Y = MinY; Y <= MaxY; Y++)
        {
            FColor* Out = Dest + Y * DestStride + MinX;
            for (INT X = MinX; X <= MaxX; X++, Out++)
            {
                const FColor& Add = Table[*Brightness++];
                // 0x00042244
                Out->B = static_cast<BYTE>(Min<INT>(Out->B + Add.B, 0xff));
                Out->G = static_cast<BYTE>(Min<INT>(Out->G + Add.G, 0xff));
                Out->R = static_cast<BYTE>(Min<INT>(Out->R + Add.R, 0xff));
                Out->A = static_cast<BYTE>(Min<INT>(Out->A + Add.A, 0xff));
            }
        }
    }
}

// 0x00164d30
UBOOL FLightMap::GetTextureData(INT MipIndex, void* Dest, INT DestStride, BYTE DestFormat, UBOOL ColoredMips, UBOOL UnloadMip)
{
    ULevel* LightLevel = static_cast<ULevel*>(Level);
    UModel* Model = LightLevel->Model;
    const FBspSurf& Surf = Model->Surfs[iSurf];
    const UBOOL bUpdateDynamic = GEngine && GEngine->UpdateDynamicLightmaps;
    const INT NumStatic = StaticLights.Num();
    const INT Index = this - &Model->LightMaps[0];
    const QWORD Id = (static_cast<QWORD>(Model->GetIndex()) << 32) + static_cast<QWORD>((Index * 0x100 + iZone) * 0x100 + 0x18);

    FMemCache::FCacheItem* Item = nullptr;
    FLightMapCache* Cached = reinterpret_cast<FLightMapCache*>(GCache.Get(Id, Item));
    if (Cached && (Cached->SizeX != SizeX || Cached->SizeY != SizeY || Cached->NumLights != NumStatic))
    {
        Cached = nullptr;
        Item->Unlock();
        GCache.Flush(Id);
    }

    UBOOL bRebuild = 0;
    if (!Cached)
    {
        Cached = reinterpret_cast<FLightMapCache*>(GCache.Create(Id, Item, (SizeY * SizeX + NumStatic) * 4 + sizeof(FLightMapCache)));
        bRebuild = 1;
        if (Cached)
            Cached->Init(SizeX, SizeY, NumStatic);
    }

    for (INT i = 0; i < NumStatic && !bRebuild; i++)
        if (Cached->LightFlags[i] == (bUpdateDynamic ? 1 : 0))
            bRebuild = 1;

    if (bRebuild)
    {
        AZoneInfo* Zone = static_cast<AZoneInfo*>(LightLevel->GetZoneActor(iZone));
        FPlane Hsv = FGetHSV(Zone->AmbientHue, Zone->AmbientSaturation, Zone->AmbientBrightness);
        const FColor Ambient(FPlane(Hsv.X * 0.5f, Hsv.Y * 0.5f, Hsv.Z * 0.5f, Hsv.W * 0.5f));
        for (INT i = 0; i < SizeY * SizeX; i++)
            Cached->Pixels[i] = Ambient;

        for (INT i = 0; i < NumStatic; i++)
        {
            FModelUnknown30& Entry = StaticLights[i];
            FMemMark Mark(GMem);
            AActor* Actor = static_cast<AActor*>(Entry.Actor);
            if (!Actor || Actor->bDeleteMe || (bUpdateDynamic && Actor->bDynamicLight))
            {
                Cached->LightFlags[i] = 0;
            }
            else
            {
                FDynamicLight* Light = GetDynamicLight(Actor);
                const BYTE* Mask = BuildShadowMask(&Entry, Entry.MinX, Entry.MinY, Entry.MaxX, Entry.MaxY);
                const BYTE* Brightness = LightMapBrightness(Mask, Surf, *this, &Entry, Entry.MinX, Entry.MinY, Entry.MaxX, Entry.MaxY, *Light);
                AddLightColor(Brightness, Entry.MinX, Entry.MinY, Entry.MaxX, Entry.MaxY, *Light, Cached->Pixels, SizeX);
                Cached->LightFlags[i] = 1;
            }
            Mark.Pop();
        }
    }

    BYTE* OutRow = static_cast<BYTE*>(Dest);
    for (INT Y = 0; Y < SizeY; Y++)
    {
        memcpy(OutRow, Cached->Pixels + Y * SizeX, SizeX * sizeof(FColor));
        OutRow += DestStride;
    }

    Cached->bDynamic = 0;
    for (INT i = 0; i < DynamicLights.Num(); i++)
    {
        FMemMark Mark(GMem);
        FDynamicLight* Light = GetDynamicLight(DynamicLights[i]);
        if (bUpdateDynamic && Light->Dynamic)
        {
            INT MinX, MinY, MaxX, MaxY;
            if (Light->Actor->LightEffect == 0x13)
            {
                MinX = 0;
                MinY = 0;
                MaxX = SizeX - 1;
                MaxY = SizeY - 1;
            }
            else
            {
                const FVector Normal(Surf.Plane.X, Surf.Plane.Y, Surf.Plane.Z);
                const FLOAT Height = (Light->Position | Normal) - Surf.Plane.W;
                const FLOAT Reach = appSqrt(Max(Light->Radius * Light->Radius * 1.05f - Height * Height, 0.f));
                const FVector OnPlane = Light->Position - Normal * Height;
                const FLOAT X = WorldToLightMap.M[2][0] * OnPlane.Z + WorldToLightMap.M[1][0] * OnPlane.Y
                    + WorldToLightMap.M[0][0] * OnPlane.X + WorldToLightMap.M[3][0];
                const FLOAT Y = WorldToLightMap.M[0][1] * OnPlane.X + WorldToLightMap.M[2][1] * OnPlane.Z
                    + WorldToLightMap.M[1][1] * OnPlane.Y + WorldToLightMap.M[3][1];
                const FLOAT ReachX = Reach / XAxis.Size();
                const FLOAT ReachY = Reach / YAxis.Size();
                MinX = Clamp(static_cast<INT>(X - ReachX), 0, SizeX - 1);
                MaxX = Clamp(static_cast<INT>(X + ReachX), 0, SizeX - 1);
                MinY = Clamp(static_cast<INT>(Y - ReachY), 0, SizeY - 1);
                MaxY = Clamp(static_cast<INT>(Y + ReachY), 0, SizeY - 1);
            }
            const INT MaskSize = (MaxY - MinY + 1) * (MaxX - MinX + 1);
            BYTE* Mask = static_cast<BYTE*>(GMem.PushBytes(MaskSize, 16));
            memset(Mask, 0xff, MaskSize);
            const BYTE* Brightness = LightMapBrightness(Mask, Surf, *this, nullptr, MinX, MinY, MaxX, MaxY, *Light);
            AddLightColor(Brightness, MinX, MinY, MaxX, MaxY, *Light, static_cast<FColor*>(Dest), DestStride >> 2);
            Cached->bDynamic = 1;
        }
        Mark.Pop();
    }

    Item->Unlock();
    return 1;
}

// 0x00160697
INT FStaticLightMapTexture::GetFirstMip()
{
    return UTexture::__Client && UTexture::__Client->GetTextureLODBias(7) > 0 ? 1 : 0;
}

// 0x00160a4e
void* FStaticLightMapTexture::GetRawTextureData(INT MipIndex)
{
    TLazyArray<BYTE>& Mip = Mips[MipIndex];
    if (Mip.Num() == 0)
        Mip.Load();
    return Mip.GetData();
}

// 0x00160a02
UBOOL FStaticLightMapTexture::GetTextureData(INT MipIndex, void* Dest, INT DestStride, BYTE DestFormat, UBOOL ColoredMips, UBOOL UnloadMip)
{
    TLazyArray<BYTE>& Mip = Mips[MipIndex];
    if (Mip.Num() == 0)
        Mip.Load();
    memcpy(Dest, Mip.GetData(), Mip.Num());
    Mip.Unload();
    return 1;
}

// 0x001609c9
FTexture* FLightMapTexture::GetChild(INT ChildIndex, INT* OutChildX, INT* OutChildY)
{
    FLightMap& LightMap = static_cast<ULevel*>(Level)->Model->LightMaps[LightMaps[ChildIndex]];
    *OutChildX = LightMap.OffsetX;
    *OutChildY = LightMap.OffsetY;
    LightMap.Level = Level;
    return &LightMap;
}

// 0x0011d29a
UHardwareShader* UVisionModeDistort::GetVisionShader(UViewport* Viewport, UBitmapMaterial* Scene, UBitmapMaterial* Blur, INT Width, INT Height, FLOAT Fade)
{
    UHardwareShader* Shader = (GEngine->GRenDev->Unknown60 || !AltVisionShader) ? VisionShader : AltVisionShader;
    Shader->Textures[0] = Scene;
    Shader->Textures[2] = Blur;
    Shader->BumpSettings[2].BumpSize = BumpSize * Fade;
    Shader->VSConstants[5].Value.X = PanSpeedX;
    Shader->VSConstants[5].Value.Y = PanSpeedY;
    Shader->VSConstants[7].Value.X = BumpScaleX;
    Shader->VSConstants[7].Value.Y = BumpScaleY;
    return Shader;
}

// 0x0011d27a
UHardwareShader* UVisionModeEnhance::GetVisionShader(UViewport* Viewport, UBitmapMaterial* Scene, UBitmapMaterial* Blur, INT Width, INT Height, FLOAT Fade)
{
    VisionShader->Textures[0] = Scene;
    VisionShader->Textures[2] = Blur;
    return VisionShader;
}

// 0x0011d27a
UHardwareShader* UVisionModeNormal::GetVisionShader(UViewport* Viewport, UBitmapMaterial* Scene, UBitmapMaterial* Blur, INT Width, INT Height, FLOAT Fade)
{
    VisionShader->Textures[0] = Scene;
    VisionShader->Textures[2] = Blur;
    return VisionShader;
}

// 0x0011d3cf
UHardwareShader* UVisionModeHit::GetVisionShader(UViewport* Viewport, UBitmapMaterial* Scene, UBitmapMaterial* Blur, INT Width, INT Height, FLOAT Fade)
{
    if (!VisionShader)
        return nullptr;
    VisionShader->Textures[0] = Scene;
    APawn* Pawn = Viewport->Actor->Pawn;
    if (!Pawn)
    {
        VisionShader->PSConstants[0].Value.X = 0.f;
        VisionShader->PSConstants[1].Value.W = 0.f;
        return VisionShader;
    }
    const DOUBLE Pulse = sin(GUnknown462110 * 2.5f);
    VisionShader->PSConstants[0].Value.X = Clamp(Fade * 0.3f + 0.5f, 0.f, 1.f);
    VisionShader->PSConstants[1].Value.W = static_cast<FLOAT>((Pulse * Pulse * 0.1f + 0.9f) * (1.0 - Pawn->Health / Pawn->MaxHealth)) * 0.5f;
    return VisionShader;
}

// 0x0011d332
UHardwareShader* UVisionModeScavDrill::GetVisionShader(UViewport* Viewport, UBitmapMaterial* Scene, UBitmapMaterial* Blur, INT Width, INT Height, FLOAT Fade)
{
    UHardwareShader* Shader = (GEngine->GRenDev->Unknown60 || !AltVisionShader) ? VisionShader : AltVisionShader;
    Shader->Textures[0] = Scene;
    Shader->Textures[2] = Blur;
    Shader->BumpSettings[2].BumpSize = GEngine->GRenDev->Unknown60 ? MaxBumpSize * Fade : 0.f;
    Shader->VSConstants[11].Value.X = MaxSpinSpeed * Fade;
    const FLOAT Pan = (MaxTextureScale - MinTextureScale) * Fade + MinTextureScale;
    Shader->VSConstants[15].Value.X = Pan;
    Shader->VSConstants[15].Value.Y = Pan;
    return Shader;
}

// 0x0011d312
UHardwareShader* UVisionModeSniper::GetVisionShader(UViewport* Viewport, UBitmapMaterial* Scene, UBitmapMaterial* Blur, INT Width, INT Height, FLOAT Fade)
{
    VisionShader->Textures[0] = Scene;
    VisionShader->Textures[1] = Blur;
    return VisionShader;
}
// 0x0016936e. the stat records, as a tree under Main.
FEngineStats::FEngineStats()
    : StatRender(TEXT("Render"), &FStatRecord::Main()),
    StatStats(TEXT("Stats"), &FStatRecord::Ignore()),
    StatRender_Node(TEXT("Node"), &StatRender),
    StatRender_BSP(TEXT("BSP"), &StatRender),
    StatRender_BSP_Sections(TEXT("Sections"), &StatRender_BSP),
    StatRender_BSP_Nodes(TEXT("Nodes"), &StatRender_BSP),
    StatRender_BSP_Triangles(TEXT("Triangles"), &StatRender_BSP),
    StatRender_BSP_DynamicLighting(TEXT("DynamicLighting"), &StatRender_BSP),
    StatRender_LightMap(TEXT("LightMap"), &StatRender),
    StatRender_Projector(TEXT("Projector"), &StatRender),
    StatRender_Projector_Render(TEXT("Render"), &StatRender_Projector),
    StatRender_Projector_Attach(TEXT("Attach"), &StatRender_Projector),
    StatRender_Projector_Projectors(TEXT("Projectors"), &StatRender_Projector),
    StatRender_Projector_Triangles(TEXT("Triangles"), &StatRender_Projector),
    StatRender_Stencil(TEXT("Stencil"), &StatRender),
    StatRender_Stencil_Nodes(TEXT("Nodes"), &StatRender_Stencil),
    StatRender_Stencil_Triangles(TEXT("Triangles"), &StatRender_Stencil),
    StatRender_Visibility(TEXT("Visibility"), &StatRender),
    StatRender_Visibility_Setup(TEXT("Setup"), &StatRender_Visibility),
    StatRender_Visibility_Traverse(TEXT("Traverse"), &StatRender_Visibility),
    StatRender_Visibility_MeshLight(TEXT("MeshLight"), &StatRender_Visibility),
    StatRender_Visibility_MaskTests(TEXT("MaskTests"), &StatRender_Visibility),
    StatRender_Visibility_MaskRejects(TEXT("MaskRejects"), &StatRender_Visibility),
    StatRender_Visibility_BoxTests(TEXT("BoxTests"), &StatRender_Visibility),
    StatRender_Visibility_BoxRejects(TEXT("BoxRejects"), &StatRender_Visibility),
    StatRender_Visibility_ScratchBytes(TEXT("ScratchBytes"), &StatRender_Visibility),
    StatRender_HWCull(TEXT("HWCull"), &StatRender),
    StatRender_HWCull_Queries(TEXT("Queries"), &StatRender_HWCull),
    StatRender_HWCull_Drawn(TEXT("Drawn"), &StatRender_HWCull),
    StatRender_HWCull_Skipped(TEXT("Skipped"), &StatRender_HWCull),
    StatRender_Terrain(TEXT("Terrain"), &StatRender),
    StatRender_Terrain_Sectors(TEXT("Sectors"), &StatRender_Terrain),
    StatRender_Terrain_Triangles(TEXT("Triangles"), &StatRender_Terrain),
    StatRender_Terrain_DrawPrimitives(TEXT("DrawPrimitives"), &StatRender_Terrain),
    StatRender_DecoLayer(TEXT("DecoLayer"), &StatRender),
    StatRender_DecoLayer_Triangles(TEXT("Triangles"), &StatRender_DecoLayer),
    StatRender_DecoLayer_Decorations(TEXT("Decorations"), &StatRender_DecoLayer),
    StatRender_SkelMesh(TEXT("SkelMesh"), &StatRender),
    StatRender_SkelMesh_Result(TEXT("Result"), &StatRender_SkelMesh),
    StatRender_SkelMesh_LOD(TEXT("LOD"), &StatRender_SkelMesh),
    StatRender_SkelMesh_Pose(TEXT("Pose"), &StatRender_SkelMesh),
    StatRender_SkelMesh_Rigid(TEXT("Rigid"), &StatRender_SkelMesh),
    StatRender_SkelMesh_Draw(TEXT("Draw"), &StatRender_SkelMesh),
    StatRender_SkelMesh_Skin(TEXT("Skin"), &StatRender_SkelMesh),
    StatRender_SkelMesh_BumpEnvMaps(TEXT("Bump Env Maps"), &StatRender_SkelMesh),
    StatRender_SkelMesh_NumBumpEnvMaps(TEXT("Num Bump Env Maps"), &StatRender_SkelMesh),
    StatRender_StaticMesh(TEXT("StaticMesh"), &StatRender),
    StatRender_StaticMesh_Triangles(TEXT("Triangles"), &StatRender_StaticMesh),
    StatRender_StaticMesh_Batches(TEXT("Batches"), &StatRender_StaticMesh),
    StatRender_StaticMesh_BatchedSortedSections(TEXT("BatchedSortedSections"), &StatRender_StaticMesh),
    StatRender_StaticMesh_BatchedSortedTriangles(TEXT("BatchedSortedTriangles"), &StatRender_StaticMesh),
    StatRender_StaticMesh_BatchedSort(TEXT("BatchedSort"), &StatRender_StaticMesh),
    StatRender_StaticMesh_BatchedUnsortedSections(TEXT("BatchedUnsortedSections"), &StatRender_StaticMesh),
    StatRender_StaticMesh_BatchedUnsortedTriangles(TEXT("BatchedUnsortedTriangles"), &StatRender_StaticMesh),
    StatRender_StaticMesh_BatchedRender(TEXT("BatchedRender"), &StatRender_StaticMesh),
    StatRender_StaticMesh_UnbatchedSortedSections(TEXT("UnbatchedSortedSections"), &StatRender_StaticMesh),
    StatRender_StaticMesh_UnbatchedSortedTriangles(TEXT("UnbatchedSortedTriangles"), &StatRender_StaticMesh),
    StatRender_StaticMesh_UnbatchedSort(TEXT("UnbatchedSort"), &StatRender_StaticMesh),
    StatRender_StaticMesh_UnbatchedUnsortedSections(TEXT("UnbatchedUnsortedSections"), &StatRender_StaticMesh),
    StatRender_StaticMesh_UnbatchedUnsortedTriangles(TEXT("UnbatchedUnsortedTriangles"), &StatRender_StaticMesh),
    StatRender_StaticMesh_UnbatchedRender(TEXT("UnbatchedRender"), &StatRender_StaticMesh),
    StatRender_Particles(TEXT("Particles"), &StatRender),
    StatRender_Particles_SpriteSetup(TEXT("SpriteSetup"), &StatRender_Particles),
    StatRender_Particles_Render(TEXT("Render"), &StatRender_Particles),
    StatRender_Particles_NumParticles(TEXT("Num Particles"), &StatRender_Particles),
    StatRender_Particles_NumTicked(TEXT("Num Ticked"), &StatRender_Particles),
    StatRender_Batch(TEXT("Batch"), &StatRender),
    StatRender_Batch_Batches(TEXT("Batches"), &StatRender_Batch),
    StatRender_Batch_Primitives(TEXT("Primitives"), &StatRender_Batch),
    StatRender_PushBuffer(TEXT("PushBuffer"), &StatRender),
    StatRender_PushBuffer_Runnable(TEXT("Runnable"), &StatRender_PushBuffer),
    StatRender_PushBuffer_RunnableMem(TEXT("RunnableMem"), &StatRender_PushBuffer),
    StatRender_PushBuffer_RunAsCopy(TEXT("RunAsCopy"), &StatRender_PushBuffer),
    StatRender_PushBuffer_RunAsCopyMem(TEXT("RunAsCopyMem"), &StatRender_PushBuffer),
    StatRender_MaterialsSetup(TEXT("Materials Setup"), &StatRender),
    StatRender_MaterialsCached(TEXT("Materials Cached"), &StatRender),
    StatRender_CameraEffects(TEXT("Camera Effects"), &StatRender),
    StatRender_MISC(TEXT("MISC"), &StatRender),
    StatPhysics(TEXT("Physics"), &FStatRecord::Main()),
    StatPhysics_Move(TEXT("Move"), &StatPhysics),
    StatPhysics_MLChecks(TEXT("MLChecks"), &StatPhysics),
    StatPhysics_MPChecks(TEXT("MPChecks"), &StatPhysics),
    StatPhysics_Collision(TEXT("Collision"), &StatPhysics),
    StatPhysics_Collision_StaticMesh(TEXT("StaticMesh"), &StatPhysics_Collision),
    StatPhysics_Collision_StaticmeshCacheHits(TEXT("StaticMesh Cache Hits"), &StatPhysics_Collision),
    StatPhysics_Collision_StaticmeshCacheMisses(TEXT("StaticMesh Cache Misses"), &StatPhysics_Collision),
    StatPhysics_Collision_StaticmeshCacheFlushes(TEXT("StaticMesh Cache Flushes"), &StatPhysics_Collision),
    StatPhysics_Collision_BSP(TEXT("BSP"), &StatPhysics_Collision),
    StatPhysics_Collision_Terrain(TEXT("Terrain"), &StatPhysics_Collision),
    StatPhysics_Collision_Corona(TEXT("Corona"), &StatPhysics_Collision),
    StatPhysics_Karma(TEXT("Karma"), &StatPhysics),
    StatPhysics_Karma_Collision(TEXT("Collision"), &StatPhysics_Karma),
    StatPhysics_Karma_Contactgen(TEXT("  ContactGen"), &StatPhysics_Karma),
    StatPhysics_Karma_Trilistgen(TEXT("  TrilistGen"), &StatPhysics_Karma),
    StatPhysics_Karma_RagdollTrilist(TEXT("RagdollTrilist"), &StatPhysics_Karma),
    StatPhysics_Karma_Dynamics(TEXT("Dynamics"), &StatPhysics_Karma),
    StatPhysics_Karma_physKarma(TEXT("physKarma"), &StatPhysics_Karma),
    StatPhysics_Karma_PhyskarmaConstraint(TEXT("physKarma Constraint"), &StatPhysics_Karma),
    StatPhysics_Karma_physKarmaRagdoll(TEXT("physKarmaRagdoll"), &StatPhysics_Karma),
    StatPhysics_Karma_Temp(TEXT("Temp"), &StatPhysics_Karma),
    StatPhysics_Fluid(TEXT("Fluid"), &StatPhysics),
    StatPhysics_Fluid_Simulate(TEXT("Simulate"), &StatPhysics_Fluid),
    StatPhysics_Fluid_VertexGen(TEXT("VertexGen"), &StatPhysics_Fluid),
    StatPhysics_Fluid_Render(TEXT("Render"), &StatPhysics_Fluid),
    StatGame(TEXT("Game"), &FStatRecord::Main()),
    StatGame_Actor(TEXT("Actor"), &StatGame),
    StatGame_Path(TEXT("Path"), &StatGame),
    StatGame_See(TEXT("See"), &StatGame),
    StatGame_Spawning(TEXT("Spawning"), &StatGame),
    StatGame_Audio(TEXT("Audio"), &StatGame),
    StatGame_CleanupDestroyed(TEXT("CleanupDestroyed"), &StatGame),
    StatGame_Unused(TEXT("Unused"), &StatGame),
    StatGame_Net(TEXT("Net"), &StatGame),
    StatGame_Particle(TEXT("Particle"), &StatGame),
    StatGame_Canvas(TEXT("Canvas"), &StatGame),
    StatGame_RenderData(TEXT("RenderData"), &StatGame),
    StatGame_HudPostrender(TEXT("HUD PostRender"), &StatGame),
    StatGame_InteractionPre(TEXT("Interaction Pre"), &StatGame),
    StatGame_InteractionPost(TEXT("Interaction Post"), &StatGame),
    StatGame_ScriptDebug(TEXT("ScriptDebug"), &StatGame),
    StatGame_Matinee(TEXT("Matinee"), &StatGame),
    StatNet(TEXT("Net"), &FStatRecord::Main()),
    StatNet_Ping(TEXT("Ping"), &StatNet),
    StatNet_Channels(TEXT("Channels"), &StatNet),
    StatNet_Unorderd(TEXT("Unorderd"), &StatNet),
    StatNet_Unordered(TEXT("Unordered"), &StatNet),
    StatNet_PacketLoss(TEXT("PacketLoss"), &StatNet),
    StatNet_PacketLoss_13e0(TEXT("PacketLoss"), &StatNet),
    StatNet_Packets(TEXT("Packets"), &StatNet),
    StatNet_Packets_1430(TEXT("Packets"), &StatNet),
    StatNet_Bunches(TEXT("Bunches"), &StatNet),
    StatNet_Bunches_1480(TEXT("Bunches"), &StatNet),
    StatNet_Bytes(TEXT("Bytes"), &StatNet),
    StatNet_Bytes_14d0(TEXT("Bytes"), &StatNet),
    StatNet_Speed(TEXT("Speed"), &StatNet),
    StatNet_Reps(TEXT("Reps"), &StatNet),
    StatNet_RPC(TEXT("RPC"), &StatNet),
    StatNet_PV(TEXT("PV"), &StatNet)
{
}

// 0x00169cbd. green at Good, through yellow at Ok, to red at Bad; Value above Ok runs on towards Bad.
static FColor StatRangeColor(FLOAT Value, FLOAT Ok, FLOAT Good, FLOAT Bad)
{
    const FPlane Red(1.f, 0.2f, 0.2f, 1.f);
    const FPlane Yellow(0.7f, 0.7f, 0.f, 1.f);
    const FPlane Green(0.f, 1.f, 0.f, 1.f);
    FPlane Result;
    if (Ok < Value)
    {
        const FLOAT T = Min((Value - Ok) / (Bad - Ok), 1.f);
        Result = FPlane((Red.X - Yellow.X) * T + Yellow.X, (Red.Y - Yellow.Y) * T + Yellow.Y, (Red.Z - Yellow.Z) * T + Yellow.Z, (Red.W - Yellow.W) * T + Yellow.W);
    }
    else
    {
        const FLOAT T = Max((Value - Good) / (Ok - Good), 0.f);
        Result = FPlane(T * (Yellow.X - Green.X) + Green.X, T * (Yellow.Y - Green.Y) + Green.Y, T * (Yellow.Z - Green.Z) + Green.Z, (Yellow.W - Green.W) * T + Green.W);
    }
    return FColor(Result);
}

// 0x0016ab87. a stat and its children, those over the threshold staying lit for 100 frames.
static void DrawStatTree(FStatRecord* Stat, INT Depth, DWORD Threshold, UViewport* Viewport)
{
    if (Threshold != 0 && Threshold <= Stat->Pad1)
        Stat->DWORD20 = 100;
    if (Stat->DWORD20 == 0 && !(Stat->Parent && static_cast<INT>(Stat->Parent->DWORD20) < 0) && !Stat->ChildrenShown)
        return;
    if (static_cast<INT>(Stat->DWORD20) > 0)
        Stat->DWORD20--;
    UCanvas* Canvas = Viewport->Canvas;
    if (static_cast<FLOAT>(Viewport->SizeY) <= Canvas->CurY + 32.f)
    {
        Canvas->CurX += 240.f;
        Canvas->CurY = 80.f;
    }
    FString Text;
    for (INT Index = 0; Index < Depth; Index++)
        Text += TEXT("-");
    Text += Stat->ToString();
    if (Text.Len() == Depth && !Stat->ChildrenShown)
        return;
    Canvas->DrawColor = ArgbColor(0xff00ffff);
    Canvas->WrappedPrintf(Canvas->TinyFont, 0, TEXT("%s %s"), *Text, Stat->Tag);
    for (FStatRecord* Child = Stat->Children; Child; Child = Child->NextChild)
    {
        if (Child->Tag[0] != 0)
            DrawStatTree(Child, Depth + 1, Threshold, Viewport);
    }
}

// 0x0016bdc4. the stat overlays.
void FEngineStats::Render(UViewport* Viewport, UEngine* Engine)
{
    if (Viewport->Unknown88 > 0 || Viewport->Unknown8C > 0)
        return;
    UCanvas* Canvas = Viewport->Canvas;
    const auto Ms = [](DWORD Cycles) { return static_cast<DOUBLE>(Cycles) * GSecondsPerCycle * 1000.0; };
    const auto Wrap = [&]()
    {
        if (static_cast<FLOAT>(Canvas->Viewport->SizeY) <= Canvas->CurY + 32.f)
        {
            Canvas->CurX += 200.f;
            Canvas->CurY = 20.f;
        }
    };
    const auto Print = [&](UFont* Font, INT Center, const TCHAR* Text) { Canvas->WrappedPrintf(Font, Center, TEXT("%s"), Text); };
    Canvas->CurY = 80.f;
    UGameEngine* GameEngine = static_cast<UGameEngine*>(Engine);
    INT Alarm = GameEngine->FPSAlarm;
    if (Unknown2 || Alarm != 0)
    {
        const DWORD FrameCycles = FStatRecord::Main().Pad1;
        const FLOAT Seconds = static_cast<FLOAT>(static_cast<DOUBLE>(FrameCycles) * GSecondsPerCycle);
        const INT Fps = appRound(1.f / Seconds);
        if (Unknown2 || Fps < Alarm)
        {
            if (Alarm < 1)
                Alarm = 1;
            Canvas->DrawColor = StatRangeColor(Seconds, 0.03333333507180214f, 0.02222222276031971f, 1.f / Alarm);
            Canvas->CurX = 12.f;
            Canvas->WrappedPrintf(Canvas->MedFont, 2, TEXT("%u FPS"), Fps);
            Canvas->WrappedPrintf(Canvas->SmallFont, 2, TEXT("%s avg over %g s"), GStats.Unknown1 ? TEXT("Peak,") : TEXT(""), GStats.Unknown4);
        }
        static FStatRecord* FileStat = FStatRecord::Main().FindStat(TEXT("File"), true);
        static FLOAT DiskFade = 0.f;
        FLOAT Level = 1.f;
        UBOOL bShowDisk = 1;
        if (!FileStat || FileStat->DWORD0 == 0)
        {
            const FLOAT Step = Min(Seconds * 0.5f, DiskFade);
            DiskFade -= Step;
            Level = DiskFade;
            bShowDisk = DiskFade > 0.f;
        }
        if (bShowDisk)
        {
            DiskFade = Level;
            Canvas->DrawColor = FColor(FPlane(1.f, 0.2f, 0.2f, appSqrt(Level)));
            Print(Canvas->MedFont, 2, TEXT("DISK LOAD"));
        }
    }

    if (Unknown3)
    {
        Canvas->DrawColor = ArgbColor(0xff808080);
        Canvas->CurX = 12.f;
        ULevel* Level = GameEngine->GLevel;
        DWORD Pawns = 0;
        for (INT Index = 0; Index < Level->Actors.Num(); Index++)
        {
            AActor* Actor = Level->Actors[Index];
            if (Actor && Actor->IsA(APawn::StaticClass()) && !Actor->bDeleteMe)
            {
                // both builds list each pawn by its class's name
                Canvas->WrappedPrintf(Canvas->SmallFont, 2, TEXT("%s"), Actor->GetClass()->GetName());
                Pawns++;
            }
        }
        Print(Canvas->MedFont, 2, TEXT(""));
        Canvas->WrappedPrintf(Canvas->MedFont, 2, TEXT("%u Pawns"), Pawns);
    }

    APlayerController* Player = Viewport->Actor;
    if (Player->ShowFlags & 0x10)
    {
        AActor* ViewActor = Player->Pawn ? static_cast<AActor*>(Player->Pawn) : Player;
        Canvas->DrawColor = ArgbColor(0xff64ffff);
        Canvas->CurX = 12.f;
        Canvas->WrappedPrintf(Canvas->MedFont, 2, TEXT("%s"), Player->GetOutermostPackage()->GetName());
        Canvas->WrappedPrintf(Canvas->MedFont, 2, TEXT("Loc: %.0f,%.0f,%.0f  Rot: %.0f,%.0f"), ViewActor->Location.X, ViewActor->Location.Y, ViewActor->Location.Z,
            static_cast<FLOAT>(static_cast<SWORD>(Player->Rotation.Yaw)) * 0.0054931640625f,
            static_cast<FLOAT>(static_cast<SWORD>(Player->Rotation.Pitch)) * 0.0054931640625f);
    }

    Canvas->CurX = 12.f;
    Canvas->CurY = 32.f;
    const auto Heading = [&](const TCHAR* Text)
    {
        Canvas->CurY += 4.f;
        Canvas->DrawColor = ArgbColor(0xff00ffff);
        Wrap();
        Print(Canvas->TinyFont, 0, Text);
        Canvas->DrawColor = ArgbColor(0xff00ff00);
        Wrap();
    };
    const auto Line = [&](const FString& Text)
    {
        Print(Canvas->TinyFont, 0, *Text);
        Wrap();
    };
    if (Unknown1)
    {
        Canvas->CurY = 36.f;
        Canvas->DrawColor = ArgbColor(0xff00ffff);
        Wrap();
        Print(Canvas->TinyFont, 0, TEXT("   ===== MAIN ====="));
        Canvas->DrawColor = ArgbColor(0xff00ff00);
        Wrap();
        Line(FStatRecord::Main().ToString());
        Heading(TEXT("- Render -------"));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatRender.Pad1), StatRender.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatRender_Node.Pad1), StatRender_Node.Tag));
        Line(FString::Printf(TEXT("%u %s"), StatRender_MaterialsSetup.Pad2, StatRender_MaterialsSetup.Tag));
        Line(FString::Printf(TEXT("%u %s"), StatRender_MaterialsCached.Pad2, StatRender_MaterialsCached.Tag));
        Heading(TEXT("HUD"));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatGame_HudPostrender.Pad1), StatGame_HudPostrender.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatGame_InteractionPre.Pad1), StatGame_InteractionPre.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatGame_InteractionPost.Pad1), StatGame_InteractionPost.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatRender_CameraEffects.Pad1), StatRender_CameraEffects.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatStats.Pad1), StatStats.Tag));
        Heading(TEXT("BSP"));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatRender_BSP.Pad1), StatRender_BSP.Tag));
        Heading(TEXT("Mesh"));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatRender_SkelMesh.Pad1), StatRender_SkelMesh.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatRender_SkelMesh_BumpEnvMaps.Pad1), StatRender_SkelMesh_BumpEnvMaps.Tag));
        Line(FString::Printf(TEXT("%u %s"), StatRender_SkelMesh_NumBumpEnvMaps.Pad2, StatRender_SkelMesh_NumBumpEnvMaps.Tag));
        Heading(TEXT("StaticMesh"));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatRender_StaticMesh.Pad1), StatRender_StaticMesh.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatRender_Visibility_MeshLight.Pad1), StatRender_Visibility_MeshLight.Tag));
        Line(FString::Printf(TEXT("%u %s"), StatRender_StaticMesh_Triangles.Pad2, StatRender_StaticMesh_Triangles.Tag));
        Heading(TEXT("Terrain"));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatRender_Terrain.Pad1), StatRender_Terrain.Tag));
        Heading(TEXT("DecoLayer"));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatRender_DecoLayer.Pad1), StatRender_DecoLayer.Tag));
        Line(FString::Printf(TEXT("%u %s"), StatRender_DecoLayer_Triangles.Pad2, StatRender_DecoLayer_Triangles.Tag));
        Line(FString::Printf(TEXT("%u %s"), StatRender_DecoLayer_Decorations.Pad2, StatRender_DecoLayer_Decorations.Tag));
        Heading(TEXT("Misc"));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatRender_Visibility_Setup.Pad1), StatRender_Visibility_Setup.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatRender_Visibility_Traverse.Pad1), StatRender_Visibility_Traverse.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatRender_Stencil.Pad1), StatRender_Stencil.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatGame_Audio.Pad1), StatGame_Audio.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatRender_MISC.Pad1), StatRender_MISC.Tag));
        Heading(TEXT("- Projector ----"));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatRender_Projector_Render.Pad1), StatRender_Projector_Render.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatRender_Projector_Attach.Pad1), StatRender_Projector_Attach.Tag));
        Line(FString::Printf(TEXT("%u %s"), StatRender_Projector_Projectors.Pad2, StatRender_Projector_Projectors.Tag));
        Line(FString::Printf(TEXT("%u %s"), StatRender_Projector_Triangles.Pad2, StatRender_Projector_Triangles.Tag));
        Heading(TEXT("- Game ---------"));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatGame_Actor.Pad1), StatGame_Actor.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatGame_Path.Pad1), StatGame_Path.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatGame_See.Pad1), StatGame_See.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatGame_Audio.Pad1), StatGame_Audio.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatGame_CleanupDestroyed.Pad1), StatGame_CleanupDestroyed.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatGame_Particle.Pad1), StatGame_Particle.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatGame_Canvas.Pad1), StatGame_Canvas.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatPhysics.Pad1), StatPhysics.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatGame_RenderData.Pad1), StatGame_RenderData.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatPhysics_Move.Pad1), StatPhysics_Move.Tag));
        Line(FString::Printf(TEXT("%u %s"), StatPhysics_Move.Pad2, StatPhysics_Move.Tag));
        Heading(TEXT("- Particle -----"));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatRender_Particles_SpriteSetup.Pad1), StatRender_Particles_SpriteSetup.Tag));
        Line(FString::Printf(TEXT("%2.2f %s ms"), Ms(StatRender_Particles_Render.Pad1), StatRender_Particles_Render.Tag));
        Heading(TEXT("- PushBuffer ---"));
        Line(FString::Printf(TEXT("%u %s"), StatRender_PushBuffer_Runnable.Pad2, StatRender_PushBuffer_Runnable.Tag));
        Line(FString::Printf(TEXT("%u %s"), StatRender_PushBuffer_RunnableMem.Pad2, StatRender_PushBuffer_RunnableMem.Tag));
        Line(FString::Printf(TEXT("%u %s"), StatRender_PushBuffer_RunAsCopy.Pad2, StatRender_PushBuffer_RunAsCopy.Tag));
        Line(FString::Printf(TEXT("%u %s"), StatRender_PushBuffer_RunAsCopyMem.Pad2, StatRender_PushBuffer_RunAsCopyMem.Tag));
    }

    DrawStatTree(&FStatRecord::Main(), 0, Unknown4 ? FStatRecord::Main().Pad1 >> 7 : 0, Viewport);
    if (Unknown0)
    {
        CurrentMem.Update(bMemTableWasOff);
        if (PeakMem.TotalMemory < CurrentMem.TotalMemory)
            PeakMem = CurrentMem;
        Canvas->CurY += 10.f;
        Canvas->CurY += 4.f;
        Canvas->DrawColor = ArgbColor(0xff00ffff);
        const UBOOL bShowPeak = CurrentMem.TotalMemory < PeakMem.TotalMemory;
        const FString Title(bShowPeak ? TEXT(" Memory      Budget  Current  Peak") : TEXT(" Memory      Budget  Current"));
        Wrap();
        Print(Canvas->TinyFont, 0, *Title);
        Canvas->DrawColor = ArgbColor(0xff00ff00);
        // 0x0016acd7
        const auto MemRow = [&](const TCHAR* Label, INT Budget, INT Current, INT Peak)
        {
            Wrap();
            const FLOAT BudgetF = static_cast<FLOAT>(Budget);
            Canvas->DrawColor = StatRangeColor(static_cast<FLOAT>(Peak), BudgetF, BudgetF - 1048576.f, BudgetF + 1048576.f);
            FString Text = FString::Printf(TEXT("%s%2.0f  %6.2f"), Label, static_cast<DOUBLE>(BudgetF * 9.5367431640625e-07f), static_cast<DOUBLE>(static_cast<FLOAT>(Current) * 9.5367431640625e-07f));
            if (bShowPeak)
                Text += FString::Printf(TEXT("  %6.2f"), static_cast<DOUBLE>(static_cast<FLOAT>(Peak) * 9.5367431640625e-07f));
            Print(Canvas->TinyFont, 0, *Text);
        };
        const FEngineMemStats& B = Unknown1598;
        const FEngineMemStats& C = CurrentMem;
        const FEngineMemStats& P = PeakMem;
        const auto Content = [&](const TCHAR* Label, INT Index) { MemRow(Label, B.Unknown38[Index].Budget, C.Unknown38[Index].Budget, P.Unknown38[Index].Budget); };
        const auto EngineRow = [&](const TCHAR* Label, INT Index) { MemRow(Label, B.Unknown118[Index].Budget, C.Unknown118[Index].Budget, P.Unknown118[Index].Budget); };
        MemRow(TEXT(" TOTAL           "), B.TotalMemory, C.TotalMemory, P.TotalMemory);
        MemRow(TEXT("  CONTENT        "), B.Unknown28.Budget, C.Unknown28.Budget, P.Unknown28.Budget);
        Content(TEXT("    Texture      "), CM_Texture);
        Content(TEXT("    StaticMesh   "), CM_StaticMesh);
        Content(TEXT("      Instance   "), CM_StaticMeshInstance);
        Content(TEXT("      Karma      "), CM_StaticMeshKarma);
        Content(TEXT("    Animation    "), CM_Animation);
        Content(TEXT("    SkeletalMesh "), CM_SkeletalMesh);
        Content(TEXT("    BSP          "), CM_BSP);
        Content(TEXT("    Terrain      "), CM_Terrain);
        Content(TEXT("    Particle     "), CM_Particle);
        Content(TEXT("    Sound        "), CM_Sound);
        Content(TEXT("    Actor        "), CM_Actor);
        Content(TEXT("    UI           "), CM_UI);
        Content(TEXT("    Misc Object  "), CM_MiscObject);
        MemRow(TEXT("  ENGINE         "), B.Unknown108.Budget, C.Unknown108.Budget, P.Unknown108.Budget);
        EngineRow(TEXT("    Executable   "), EM_Executable);
        EngineRow(TEXT("    Rendering    "), EM_Rendering);
        EngineRow(TEXT("    Audio        "), EM_Audio);
        EngineRow(TEXT("    Script       "), EM_Script);
        EngineRow(TEXT("    Karma        "), EM_Karma);
        EngineRow(TEXT("    File, Loader "), EM_File);
        EngineRow(TEXT("    Network      "), EM_Network);
        EngineRow(TEXT("    Misc Engine  "), EM_MiscEngine);
        MemRow(TEXT("  SYSTEM         "), B.Unknown198, C.Unknown198, P.Unknown198);
        MemRow(TEXT("    Misc OS      "), B.Unknown1B0, C.Unknown1B0, P.Unknown1B0);
        MemRow(TEXT("    Mem Overhead "), B.Unknown19C.Budget, C.Unknown19C.Budget, P.Unknown19C.Budget);
        MemRow(TEXT("    Mem Freed    "), B.Unknown1AC, C.Unknown1AC, P.Unknown1AC);
    }
    bMemTableWasOff = !Unknown0;

    if (Unknown5 && GameEngine->GLevel && GameEngine->GLevel->NetDriver)
    {
        UNetDriver* Driver = GameEngine->GLevel->NetDriver;
        UNetConnection* Server = Driver->ServerConnection;
        INT Sums[10] = {0};
        INT Ping = 0;
        INT Channels = 0;
        INT Speed = 0;
        const auto AddConnection = [&](UNetConnection* Conn, INT* Into)
        {
            Into[0] += static_cast<INT>(Conn->InOrderPerSec);
            Into[1] += static_cast<INT>(Conn->OutOrderPerSec);
            Into[2] += static_cast<INT>(Conn->InLossPct);
            Into[3] += static_cast<INT>(Conn->OutLossPct);
            Into[4] += static_cast<INT>(Conn->InPacketsPerSec);
            Into[5] += static_cast<INT>(Conn->OutPacketsPerSec);
            Into[6] += static_cast<INT>(Conn->InBunchesPerSec);
            Into[7] += static_cast<INT>(Conn->OutBunchesPerSec);
            Into[8] += static_cast<INT>(Conn->InRate);
            Into[9] += static_cast<INT>(Conn->OutRate);
        };
        const auto CountChannels = [](UNetConnection* Conn)
        {
            INT Count = 0;
            for (INT Index = 0; Index < 1023; Index++)
                Count += Conn->Channels[Index] != nullptr;
            return Count;
        };
        Canvas->DrawColor = ArgbColor(0xff00ffff);
        Canvas->CurY += 4.f;
        if (!Server)
        {
            const INT Count = Driver->ClientConnections.Num();
            FLOAT PingSum = 0.f;
            FLOAT ChannelSum = 0.f;
            FLOAT SpeedSum = 0.f;
            for (INT Index = 0; Index < Count; Index++)
            {
                UNetConnection* Conn = Driver->ClientConnections[Index];
                PingSum += Conn->BestLag * 1000.f;
                ChannelSum += static_cast<FLOAT>(CountChannels(Conn));
                SpeedSum += static_cast<FLOAT>(Conn->CurrentNetSpeed);
                AddConnection(Conn, Sums);
            }
            const FLOAT Inverse = 1.f / static_cast<FLOAT>(Count);
            Ping = static_cast<INT>(Inverse * PingSum);
            Channels = static_cast<INT>(Inverse * ChannelSum);
            Speed = static_cast<INT>(Inverse * SpeedSum);
            Wrap();
            Print(Canvas->TinyFont, 0, *FString::Printf(TEXT("--- Network Stats / Server - %d connected ---"), Count));
        }
        else
        {
            Ping = static_cast<INT>(Server->BestLag * 1000.f);
            Channels = CountChannels(Server);
            AddConnection(Server, Sums);
            Speed = Server->CurrentNetSpeed;
            Wrap();
            Print(Canvas->TinyFont, 0, TEXT("--- Network Stats / Client ---"));
        }
        Canvas->DrawColor = ArgbColor(0xff00ff00);
        Wrap();
        const auto NetLine = [&](INT Value, const TCHAR* Label)
        {
            Canvas->WrappedPrintf(Canvas->MedFont, 0, TEXT("%8u, %s"), Value, Label);
            Wrap();
        };
        NetLine(Ping, TEXT("Ping           "));
        NetLine(Channels, TEXT("Channels       "));
        NetLine(Sums[0], TEXT("InUnordered    "));
        NetLine(Sums[1], TEXT("OutUnordered   "));
        NetLine(Sums[2], TEXT("InPacketLoss   "));
        NetLine(Sums[3], TEXT("OutPacketLoss  "));
        NetLine(Sums[4], TEXT("InPackets      "));
        NetLine(Sums[5], TEXT("OutPackets     "));
        NetLine(Sums[6], TEXT("InBunches      "));
        NetLine(Sums[7], TEXT("OutBunches     "));
        NetLine(Sums[8], TEXT("InBytes        "));
        NetLine(Sums[9], TEXT("OutBytes       "));
        NetLine(Speed, TEXT("Speed          "));
    }

    if (Unknown6)
    {
        static const FColor SafeColor = ArgbColor(0xffff0000);
        static const FLOAT Right = static_cast<FLOAT>(Viewport->SizeX - 0x11);
        static const FLOAT Bottom = static_cast<FLOAT>(Viewport->SizeY - 0x24);
        if (FCanvasUtil* Util = Canvas->pCanvasUtil)
        {
            Util->DrawLine(17.f, 36.f, 17.f, Bottom, SafeColor);
            Util->DrawLine(17.f, Bottom, Right, Bottom, SafeColor);
            Util->DrawLine(Right, Bottom, Right, 36.f, SafeColor);
            Util->DrawLine(Right, 36.f, 17.f, 36.f, SafeColor);
        }
    }
    if (Viewport->Canvas->pCanvasUtil)
        Viewport->Canvas->pCanvasUtil->Flush();
}

#define CPP_PROPERTY(Name) static_cast<INT>(reinterpret_cast<BYTE*>(&this->Name) - reinterpret_cast<BYTE*>(static_cast<UObject*>(this)))

// 0x000af264
void URenderDevice::StaticConstructor()
{
    UClass* Class = GetClass();
    new(Class, TEXT("HighDetailActors"), RF_Public) UBoolProperty(CPP_PROPERTY(HighDetailActors), TEXT("Client"), CPF_Config);
    new(Class, TEXT("SuperHighDetailActors"), RF_Public) UBoolProperty(CPP_PROPERTY(SuperHighDetailActors), TEXT("Client"), CPF_Config);
    new(Class, TEXT("DetailTextures"), RF_Public) UBoolProperty(CPP_PROPERTY(DetailTextures), TEXT("Client"), CPF_Config);
    new(Class, TEXT("UseCompressedLightmaps"), RF_Public) UBoolProperty(CPP_PROPERTY(UseCompressedLightmaps), TEXT("Client"), CPF_Config);
    new(Class, TEXT("UseStencil"), RF_Public) UBoolProperty(CPP_PROPERTY(UseStencil), TEXT("Client"), CPF_Config);
    new(Class, TEXT("Use16bit"), RF_Public) UBoolProperty(CPP_PROPERTY(Use16bit), TEXT("Client"), CPF_Config);
    new(Class, TEXT("Use16bitTextures"), RF_Public) UBoolProperty(CPP_PROPERTY(Use16bitTextures), TEXT("Client"), CPF_Config);
    new(Class, TEXT("LowQualityTerrain"), RF_Public) UBoolProperty(CPP_PROPERTY(LowQualityTerrain), TEXT("Client"), CPF_Config);
    new(Class, TEXT("SkyboxHack"), RF_Public) UBoolProperty(CPP_PROPERTY(SkyboxHack), TEXT("Client"), CPF_Config);
    new(Class, TEXT("TerrainLOD"), RF_Public) UIntProperty(CPP_PROPERTY(TerrainLOD), TEXT("Client"), CPF_Config);
    Unknown2C = 0;
}

// 0x00143f35. only archives that count render resources reach the targets.
void UFrameFX::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    if (!Ar.GetResourceObject())
        return;
    for (INT i = 0; i < 6; i++)
    {
        if (GFrameGlow[i])
            GFrameGlow[i]->FRenderResource::Serialize(Ar);
    }
    // the xbox hands these non objects to the object overload; counting archives only look at the pointer.
    if (GFrameScene)
        Ar << *reinterpret_cast<UObject**>(&GFrameScene);
    if (GFrameWork)
        Ar << *reinterpret_cast<UObject**>(&GFrameWork);
    if (GFrameSceneAA)
        Ar << *reinterpret_cast<UObject**>(&GFrameSceneAA);
}

// 0x00144201. proxies that still show a frame target are cleared before the targets go.
static void ReleaseFrameTargets()
{
    for (INT Index = 0; Index < GObjObjects.Num(); Index++)
    {
        UProxyBitmapMaterial* Proxy = Cast<UProxyBitmapMaterial>(GObjObjects[Index]);
        if (!Proxy)
            continue;
        FBaseTexture* Texture = Proxy->GetRenderInterface();
        UBOOL bFrameTarget = Texture == GFrameScene || Texture == GFrameSceneAA || Texture == GFrameWork;
        for (INT i = 0; i < 6 && !bFrameTarget; i++)
            bFrameTarget = Texture == GFrameGlow[i];
        if (bFrameTarget)
            Proxy->SetTextureInterface(nullptr);
    }
    delete GFrameScene;
    GFrameScene = nullptr;
    delete GFrameWork;
    GFrameWork = nullptr;
    delete GFrameSceneAA;
    GFrameSceneAA = nullptr;
    for (INT i = 0; i < 6; i++)
    {
        delete GFrameGlow[i];
        GFrameGlow[i] = nullptr;
    }
}

// 0x00145e63
void UFrameFX::Destroy()
{
    Super::Destroy();
    ReleaseFrameTargets();
}

UBOOL PortInTacticalVisionMode(APlayerController* Player)
{
    static FName NAME_InTacticalVisionMode(TEXT("InTacticalVisionMode"), FNAME_Intrinsic);
    static FName NAME_CTPlayer(TEXT("CTPlayer"), FNAME_Add);
    UFunction* const Function = Player->FindFunctionChecked(NAME_InTacticalVisionMode);
    if (Function && Function->GetOuter() && Function->GetOuter()->GetFName() == NAME_CTPlayer)
        return Player->Helmet && Player->Helmet->bInTacticalVisionMode;
    struct { UBOOL ReturnValue; } Parms{0};
    Player->ProcessEvent(Function, &Parms);
    return Parms.ReturnValue;
}
