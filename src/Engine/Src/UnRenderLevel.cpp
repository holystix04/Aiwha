#include <cmath>

#include "EngineClasses.h"
#include "UnRender.h"
#include "UnEngineGlobals.h"
#include "UnRenderUtil.h"
#include "UnRenderLevel.h"
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif
#include "PortProfile.h"
#include "PCSort.h"


// 0x004aacac: wraps at 0x1000, which marks a query that was never issued
static DWORD GNextQueryIndex = 0;

static FProjectorBatch* FindProjectorBatch(UMaterial* BaseMaterial, UMaterial* Material, DWORD MaterialBlending, DWORD FrameBufferBlending, UBOOL bTwoSided);

static inline FLOAT PlaneDot(const FPlane& P, const FVector& V)
{
    return (P | V) - P.W;
}

// 0x00155417. bit 0: not outside any plane, bit 1: crosses or is outside a plane.
BYTE FConvexVolume::SphereCheck(const FPlane& Sphere) const
{
    BYTE Result = 1;
    for (INT i = 0; i < NumPlanes; i++)
    {
        const FLOAT Distance = PlaneDot(BoundingPlanes[i], Sphere);
        if (-Sphere.W < Distance)
        {
            Result |= 2;
            if (Sphere.W < Distance)
                return Result & 0xfe;
        }
    }
    return Result;
}

// 0x00155631. same result bits as SphereCheck.
BYTE FConvexVolume::BoxCheck(const FVector& Origin, const FVector& Extent) const
{
    BYTE Result = 1;
    for (INT i = 0; i < NumPlanes; i++)
    {
        const FPlane& P = BoundingPlanes[i];
        const FLOAT Distance = PlaneDot(P, Origin);
        const FLOAT PushOut = Abs(Extent.X * P.X) + Abs(Extent.Y * P.Y) + Abs(Extent.Z * P.Z);
        if (-PushOut < Distance)
        {
            Result |= 2;
            if (PushOut < Distance)
                return Result & 0xfe;
        }
    }
    return Result;
}

// 0x0016fb0f. inside a view volume and not wholly hidden by an anti portal.
UBOOL FZoneVisibility::SphereVisible(const FPlane& Sphere)
{
    TMemLink<FConvexVolume*>* Link = Volumes;
    for (; Link; Link = Link->Next)
        if (Link->Value->SphereCheck(Sphere) & 1)
            break;
    if (!Link)
        return 0;
    for (Link = AntiPortals; Link; Link = Link->Next)
        if (!(Link->Value->SphereCheck(Sphere) & 2))
            return 0;
    return 1;
}

// 0x0016fb64
UBOOL FZoneVisibility::BoxVisible(const FBox& Box)
{
    const FVector Origin = Box.GetCenter();
    const FVector Extent = Box.Max - Origin;
    TMemLink<FConvexVolume*>* Link = Volumes;
    for (; Link; Link = Link->Next)
        if (Link->Value->BoxCheck(Origin, Extent) & 1)
            break;
    if (!Link)
        return 0;
    for (Link = AntiPortals; Link; Link = Link->Next)
        if (!(Link->Value->BoxCheck(Origin, Extent) & 2))
            return 0;
    return 1;
}

namespace
{
    // port: every 30 s, how many times a frame the level is drawn and gathered, and the dynamic actors each gather walks
    INT GPortLevelRenders = 0, GPortGathers = 0, GPortGatherActors = 0, GPortGatherLights = 0, GPortChildRenders = 0;
    // visible actors filed for drawing, and those the xbox's occlusion queries could have hidden
    INT GPortFiledActors = 0, GPortQueryableActors = 0;
    // bsp nodes the walks visited
    INT GPortBspNodes = 0;
}

namespace
{
    // 0x004ab42c and 0x004ab428: the free queries and the blocks they came from
    FOcclusionQuery* GFreeQueries = nullptr;
    TMemLink<FOcclusionQuery*>* GQueryBlocks = nullptr;

    // 0x001704ca. a block of 0x100 queries.
    void AllocateQueries()
    {
        FOcclusionQuery* Block = static_cast<FOcclusionQuery*>(appMalloc(sizeof(FOcclusionQuery) * 256));
        memset(Block, 0, sizeof(FOcclusionQuery) * 256);
        for (INT i = 0; i < 255; i++)
            Block[i].Next = &Block[i + 1];
        auto* Link = static_cast<TMemLink<FOcclusionQuery*>*>(appMalloc(sizeof(TMemLink<FOcclusionQuery*>)));
        Link->Value = Block;
        Link->Next = GQueryBlocks;
        GQueryBlocks = Link;
        GFreeQueries = Block;
    }

    // the inlined search: the key's slot, or the first free one, or -1.
    template <class T>
    INT FindSlot(T** Slots, T* Key)
    {
        for (INT i = 0; i < 4; i++)
            if (Slots[i] == Key)
                return i;
        for (INT i = 0; i < 4; i++)
            if (!Slots[i])
            {
                Slots[i] = Key;
                return i;
            }
        return -1;
    }

    inline void SetMaskBit(BYTE& Mask, INT Slot, UBOOL Value)
    {
        if (Slot >= 0 && Slot < 4)
            Mask = (Mask & ~(1 << Slot)) | ((Value ? 1 : 0) << Slot);
    }

    inline UBOOL MaskVisible(BYTE Mask, INT Slot)
    {
        return Slot == -1 || (Mask & (1 << Slot));
    }

    // 0x0016fc54. drops the queries already answered or never issued.
    void DiscardFinishedQueries(FOcclusionTracker& Tracker, UViewport* Viewport, INT Slot)
    {
        FOcclusionQuery* Query = Tracker.Issued[Slot];
        Tracker.Issued[Slot] = nullptr;
        while (Query)
        {
            FOcclusionQuery* Next = Query->Next;
            DWORD Pixels = 0;
            if (Query->Index < 0x1000 && !Viewport->RI->GetOcclusionQueryResults(Query->Index, Pixels))
            {
                Query->Next = Tracker.Issued[Slot];
                Tracker.Issued[Slot] = Query;
            }
            else
            {
                Query->Next = GFreeQueries;
                GFreeQueries = Query;
            }
            Query = Next;
        }
    }

    FOcclusionQuery* AllocateQuery()
    {
        if (!GFreeQueries)
            AllocateQueries();
        FOcclusionQuery* Query = GFreeQueries;
        GFreeQueries = Query->Next;
        return Query;
    }

    // 0x004aac78
    FOcclusionTracker GOcclusion;
    // 0x004aac74: the render state of a top level view, kept between frames
    FLevelRenderState* GTopLevelState = nullptr;
    // 0x004aac68: the render state of the view that gathered this frame's actors
    FLevelRenderState* GGatherState = nullptr;
    // 0x004aac64: counts level renders; 0 restarts it after clearing stale marks
    INT GRenderTag = 0;
    // 0x004aac6c and 0x004aac70, with their counts at 0x004aac5c and 0x004aac58
    FDynamicLight** GGatherLights = nullptr;
    FProjectorRenderInfo** GGatherProjectors = nullptr;
    INT GGatherLightCount = 0;
    INT GGatherProjectorCount = 0;

    // 0x00038273. the render map shows dynamic lights.
    UBOOL ViewportHasDynamicLights(UViewport* Viewport)
    {
        APlayerController* Actor = Viewport->Actor;
        return Actor && (Actor->RendMap == 5 || Actor->RendMap == 7 || Actor->RendMap == 8 || Actor->RendMap == 30
            || (Actor->RendMap == 16 && Actor->Misc1 != 0));
    }

    // the actor's render data, made or refreshed
    FActorRenderData* GetRenderData(AActor* Actor)
    {
        if (!Actor->ActorRenderData)
            Actor->ActorRenderData = new FActorRenderData(Actor);
        if (Actor->ActorRenderData->Revision != Actor->RenderRevision)
            Actor->UpdateRenderData();
        return Actor->ActorRenderData;
    }

    FDynamicLight* GetLightData(AActor* Actor)
    {
        if (!Actor->LightRenderData)
            Actor->LightRenderData = new FDynamicLight(Actor);
        if (Actor->LightRenderData->Revision != Actor->RenderRevision)
            Actor->LightRenderData->Update();
        return Actor->LightRenderData;
    }

    // 0x000617ed
    FPlane PlaneFromPoints(const FVector& A, const FVector& B, const FVector& C)
    {
        const FVector Normal = ((B - A) ^ (C - A)).SafeNormal();
        return FPlane(Normal, A | Normal);
    }

    // inside the actor's cull distance, scaled by how zoomed the view is
    UBOOL WithinCullDistance(FLevelSceneNode* SceneNode, FActorRenderData* Data)
    {
        const FLOAT Cull = Data->Actor->CullDistance;
        UViewport* Viewport = SceneNode->Viewport;
        if (Cull == 0.f || Viewport->Unknown18C == 1)
            return 1;
        FLOAT DistanceSquared = 0.f;
        for (INT i = 0; i < 3; i++)
        {
            const FLOAT V = (&SceneNode->ViewOrigin.X)[i];
            const FLOAT Min = (&Data->BoundingBox.Min.X)[i];
            const FLOAT Max = (&Data->BoundingBox.Max.X)[i];
            if (V < Min)
                DistanceSquared += (V - Min) * (V - Min);
            else if (V > Max)
                DistanceSquared += (V - Max) * (V - Max);
        }
        const FLOAT Tan = tanf(Viewport->Actor->FovAngle * 0.008726646f);
        const FLOAT Scaled = DistanceSquared * Tan * Tan;
        return Cull > 0.f ? Scaled <= Cull * Cull : -(Cull * Cull) <= Scaled;
    }

    // 0x00170ac7. the volume an anti portal hides, seen from Origin.
    FConvexVolume* BuildAntiPortalVolume(const FVector& Origin, FActorRenderData* Data)
    {
        UConvexVolume* Mesh = Data->Actor->AntiPortal;
        FConvexVolume* Volume = new (GMem.PushBytes(sizeof(FConvexVolume), 16)) FConvexVolume;
        FLOAT* FaceDots = reinterpret_cast<FLOAT*>(GMem.PushBytes(Mesh->Faces.Num() * sizeof(FLOAT), 16));
        const FMatrix& M = Data->LocalToWorld;
        const FLOAT Flip = M.Determinant() < 0.f ? -1.f : 1.f;
        for (INT i = 0; i < Mesh->Faces.Num(); i++)
        {
            if (Volume->NumPlanes >= 32)
                break;
            const FPlane& Face = Mesh->Faces[i].Plane;
            const FVector Normal = M.TransposeAdjoint().TransformNormal(Face).SafeNormal() * Flip;
            const FPlane Plane(Normal, M.TransformFVector(Face * Face.W) | Normal);
            const FLOAT Dot = PlaneDot(Plane, Origin);
            if (Dot > 0.f)
                Volume->BoundingPlanes[Volume->NumPlanes++] = Plane;
            FaceDots[i] = Dot;
        }
        // the silhouette edges, where the view passes from one side to the other
        for (INT i = 0; i < Mesh->Edges.Num(); i++)
        {
            if (Volume->NumPlanes >= 32)
                return Volume;
            const UConvexVolume::FEdge& Edge = Mesh->Edges[i];
            if (FaceDots[Edge.Face[0]] * FaceDots[Edge.Face[1]] < 0.f)
            {
                const INT Facing = FaceDots[Edge.Face[1]] > 0.f ? 1 : 0;
                const FVector End = M.TransformFVector(Mesh->Faces[Edge.Face[1 - Facing]].Vertices[Edge.Vertex[1 - Facing]]);
                const FVector Start = M.TransformFVector(Mesh->Faces[Edge.Face[Facing]].Vertices[Edge.Vertex[Facing]]);
                Volume->BoundingPlanes[Volume->NumPlanes++] = PlaneFromPoints(Origin, Start, End);
            }
        }
        return Volume;
    }

    // 0x00171129. a zone just became visible: its anti portals start hiding things.
    void AddZoneAntiPortals(FLevelRenderState* State, INT Zone)
    {
        FLevelSceneNode* SceneNode = State->SceneNode;
        ULevel* Level = State->Level;
        if (SceneNode->Viewport->Unknown18C != 0 || Zone >= Level->Unknown1100.Num())
            return;
        for (INT i = 0; i < Level->Unknown1100[Zone].Num(); i++)
        {
            FActorRenderData* Data = GetRenderData(Level->Unknown1100[Zone][i]);
            if (Data->RenderTag == GRenderTag || !WithinCullDistance(SceneNode, Data))
                continue;
            if (!State->Zones[Zone].BoxVisible(Data->BoundingBox))
                continue;
            PushLink(State->Zones[Zone].AntiPortals, BuildAntiPortalVolume(SceneNode->ViewOrigin, Data));
            if (SceneNode->Viewport->Actor->ShowFlags & 0x800000)
                PushLink(State->VisibleActors, Data);
            Data->RenderTag = GRenderTag;
        }
    }

    // 0x0016facc
    FBspFrame* NewBspFrame(INT NumLights, INT NumProjectors)
    {
        FBspFrame* Frame = reinterpret_cast<FBspFrame*>(
            GMem.PushBytes(sizeof(FBspFrame) + (NumLights + NumProjectors) * sizeof(void*), 16));
        Frame->Lights = reinterpret_cast<FDynamicLight**>(Frame + 1);
        Frame->NumProjectors = NumProjectors;
        Frame->NumLights = NumLights;
        Frame->Projectors = reinterpret_cast<FProjectorRenderInfo**>(Frame->Lights + NumLights);
        return Frame;
    }

    // a null terminated copy of a leaf's list
    template <class T>
    T** CopyLeafList(T* const* Source, INT Count)
    {
        T** Copy = reinterpret_cast<T**>(GMem.PushBytes((Count + 1) * sizeof(T*), 16));
        memcpy(Copy, Source, Count * sizeof(T*));
        Copy[Count] = nullptr;
        return Copy;
    }

    // 0x004aacb0: the actors with coronas seen this frame; the renderer at 0x0013d0ec reads them

    // the back to front walk: an actor goes before the first entry it is closer than
    void InsertTranslucentActor(FLevelRenderState* State, FActorRenderData* Data)
    {
        const FVector& Origin = State->SceneNode->ViewOrigin;
        const FVector Sphere(Data->BoundingSphere.X, Data->BoundingSphere.Y, Data->BoundingSphere.Z);
        const FLOAT DistanceSquared = (Sphere - Origin).SizeSquared();
        FTranslucentDraw** Insert = &State->Translucents;
        while (*Insert)
        {
            FTranslucentDraw* Draw = *Insert;
            if (!Draw->bBspNode)
            {
                const FSphere& Other = Draw->Actor->BoundingSphere;
                const FVector OtherCenter(Other.X, Other.Y, Other.Z);
                if ((OtherCenter - Origin).SizeSquared() <= DistanceSquared)
                    break;
            }
            else
            {
                const FBspNode& Node = State->Model->Nodes[Draw->iNode];
                if (PlaneDot(Node.Plane, Origin) * PlaneDot(Node.Plane, Sphere) <= 0.f)
                    break;
            }
            Insert = &Draw->Next;
        }
        FTranslucentDraw* Draw = reinterpret_cast<FTranslucentDraw*>(GMem.PushBytes(sizeof(FTranslucentDraw), 16));
        memset(Draw, 0, sizeof(FTranslucentDraw));
        Draw->Actor = Data;
        Draw->Next = *Insert;
        *Insert = Draw;
    }

    // a visible corona actor near enough to matter
    void AddActorCorona(FLevelRenderState* State, FActorRenderData* Data, FZoneVisibility& Zone)
    {
        AActor* Actor = Data->Actor;
        FLevelSceneNode* SceneNode = State->SceneNode;
        if (!State->Client->Coronas || !Actor->bCorona)
            return;
        const FLOAT Radius = Actor->LightRadius;
        if ((Actor->Location - SceneNode->ViewOrigin).SizeSquared() >= Radius * Radius && Radius != 0.f)
            return;
        FBox Point;
        Point.Min = Point.Max = Actor->Location;
        Point.IsValid = 1;
        if (Zone.BoxVisible(Point) && WithinCullDistance(SceneNode, Data))
            GCoronas.Add(Actor);
    }

    // the occlusion bookkeeping after a test; marks the actor as handled this render
    void UpdateActorOcclusion(FLevelRenderState* State, FActorRenderData* Data, INT OcclusionMode)
    {
        FLevelSceneNode* SceneNode = State->SceneNode;
        UViewport* Viewport = SceneNode->Viewport;
        if (!OcclusionMode)
            return;
        if (!SceneNode->CanUseHardwareOcclusion())
        {
            if (SceneNode->Parent)
                Data->Flags &= ~1u;
            return;
        }
        const FVector& V = SceneNode->ViewOrigin;
        const FBox& B = Data->BoundingBox;
        const FLOAT Slop = 64.f;
        if (!(Data->Flags & 1)
            || (B.Min.X - Slop <= V.X && V.X <= B.Max.X + Slop && B.Min.Y - Slop <= V.Y && V.Y <= B.Max.Y + Slop
                && B.Min.Z - Slop <= V.Z && V.Z <= B.Max.Z + Slop))
        {
            // never queried, or the camera is inside it
            SetMaskBit(Data->QueryMask, FindSlot(Data->Viewports, Viewport), 0);
            SetMaskBit(Data->VisibleMask, FindSlot(Data->Viewports, Viewport), 1);
            return;
        }
        if (MaskVisible(Data->VisibleMask, FindSlot(Data->Viewports, Viewport)) && (Data->Flags & 2))
        {
            SetMaskBit(Data->QueryMask, FindSlot(Data->Viewports, Viewport), 1);
            return;
        }
        SetMaskBit(Data->QueryMask, FindSlot(Data->Viewports, Viewport), 0);
        // hidden last frame: a query with no draw decides when it comes back
        const INT TrackerSlot = FindSlot(GOcclusion.Viewports, Viewport);
        FOcclusionQuery* Query = AllocateQuery();
        Query->Next = GOcclusion.Pending[TrackerSlot];
        Query->Actor = Data;
        Query->Projector = nullptr;
        Query->Index = 0x1001;
        GOcclusion.Pending[TrackerSlot] = Query;
        Data->Queries[FindSlot(Data->Viewports, Viewport)] = Query;
    }

    // the skin a one section static mesh draws with, for grouping by material
    UMaterial* SingleSkin(AActor* Actor)
    {
        UMaterial* Skin = Actor->GetSkin(0);
        if (!Skin)
            Skin = Actor->StaticMesh->Materials[0].Material;
        if (!Skin)
            Skin = static_cast<UMaterial*>(UMaterial::StaticClass()->GetDefaultObject())->DefaultMaterial;
        return Skin;
    }

    // keeps single material static meshes together: same material neighbours, then same mesh
    void AddGroupedStaticMesh(FLevelRenderState* State, FActorRenderData* Data, UMaterial* Skin)
    {
        TMemLink<FActorRenderData*>* Link = State->LeafVisibleActors;
        while (Link)
        {
            if (SingleSkin(Link->Value->Actor) != Skin)
            {
                Link = Link->Next;
                continue;
            }
            UStaticMesh* Mesh = Data->Actor->StaticMesh;
            while (Link->Next && SingleSkin(Link->Next->Value->Actor) == Skin && Link->Value->Actor->StaticMesh != Mesh)
                Link = Link->Next;
            PushLink(Link->Next, Data);
            return;
        }
        PushLink(State->LeafVisibleActors, Data);
    }

    // 0x0019e9f4. files a batched static mesh's sections and its projectors.
    void AddStaticMeshToBatches(FStaticMeshBatchList* Batches, FActorRenderData* Data, FLevelSceneNode* SceneNode, FRenderInterface* RI)
    {
        AActor* Actor = Data->Actor;
        UStaticMesh* Mesh = Actor->StaticMesh;
        if (!Mesh)
            return;
        if (Actor->StaticSectionBatches.Num() == Mesh->Sections.Num())
        {
            for (INT i = 0; i < Mesh->Sections.Num(); i++)
            {
                const FBatchReference& Reference = Actor->StaticSectionBatches[i];
                if (Reference.ElementIndex == INDEX_NONE)
                    continue;
                const INT iBatch = Reference.BatchIndex;
                if (!Batches->BatchElements[iBatch])
                {
                    Batches->BatchElements[iBatch] = reinterpret_cast<INT*>(GMem.PushBytes(SceneNode->Level->StaticMeshBatches[iBatch].Elements.Num() * sizeof(INT), 16));
                    Batches->NumElements[iBatch] = 0;
                    Batches->Batches[Batches->NumBatches++] = iBatch;
                }
                Batches->BatchElements[iBatch][Batches->NumElements[iBatch]] = Reference.ElementIndex;
                Batches->NumElements[iBatch]++;
            }
        }

        const DWORD ShowFlags = SceneNode->Viewport->Actor->ShowFlags;
        if (ShowFlags & 0x20000000)
        {
            AActor* ProjectorBase = Actor->GetProjectorBase();
            const FLOAT TimeSeconds = Actor->Level->TimeSeconds;
            for (INT i = 0; i < ProjectorBase->StaticMeshProjectors.Num(); i++)
            {
                FStaticMeshProjectorRenderInfo* Entry = ProjectorBase->StaticMeshProjectors[i];
                FProjectorRenderInfo* Info = Entry->RenderInfo;
                UClient* Client = UTexture::__Client;
                const UBOOL bDisabled = !Client->Decals || !Client->Projectors || !Client->Engine->GRenDev->Unknown4C;
                if (Info->Expires != 0.0 && (bDisabled || Info->Expires <= TimeSeconds
                    || (Info->Unknown8 != 0.0 && TimeSeconds - Info->Unknown8 > 1.0)))
                {
                    if (--Info->ReferenceCount == 0)
                        delete Info;
                    delete Entry;
                    ProjectorBase->StaticMeshProjectors.Remove(i);
                    i--;
                    continue;
                }
                Info->Unknown8 = TimeSeconds;
                FProjectorBatch* Batch = FindProjectorBatch(static_cast<UMaterial*>(Entry->BaseMaterial), static_cast<UMaterial*>(Info->Material),
                    Info->MaterialBlending, Info->FrameBufferBlending, Entry->bTwoSided);
                Batch->AddPrimitive(new (GMem.PushBytes(sizeof(FStaticProjectorPrimitive), 16)) FStaticProjectorPrimitive(Entry));
            }
        }

        if (Mesh->KarmaProps && Actor->bBlockKarma)
        {
            McdModel* Model = Actor->getKModel();
            if (!Model)
                Mesh->KarmaProps->DrawDebug(RI, ShowFlags);
            else
                KDrawModelDebug(Model);
        }

        if ((ShowFlags & 0x80000000) && Mesh->CollisionModel
            && (Mesh->UseSimpleBoxCollision || Mesh->UseSimpleLineCollision || Mesh->UseSimpleKarmaCollision))
        {
            RI->PushState(0x8000000e);
            RI->SetTransform(TT_LocalToWorld, Data->LocalToWorld);
            UEngine* Engine = Cast<UClient>(SceneNode->Viewport->GetOuter())->Engine;
            UModel* Model = Mesh->CollisionModel;
            for (INT n = 0; n < Model->Nodes.Num(); n++)
            {
                const FBspNode& Node = Model->Nodes[n];
                for (INT v = 0; v < Node.NumVertices; v++)
                {
                    const FVector& From = Model->Points[Model->Verts[Node.iVertPool + v].pVertex];
                    const FVector& To = Model->Points[Model->Verts[Node.iVertPool + (v + 1) % Node.NumVertices].pVertex];
                    FLineBatcher Lines(RI, 1);
                    Lines.DrawLine(From, To, Engine->C_ScaleBoxHi);
                }
            }
            RI->PopState(0);
        }
    }

    // files a visible actor by how it draws
    void FileLeafActor(FLevelRenderState* State, FActorRenderData* Data, INT iLeaf, FZoneVisibility& Zone, UBOOL bStaticList)
    {
        UViewport* Viewport = State->SceneNode->Viewport;
        AActor* Actor = Data->Actor;
        UBOOL bSort = 1;
        if (Viewport->Unknown120 && Data->bDistortion)
        {
            auto* Link = static_cast<TMemLink<FActorRenderData*>*>(appMalloc(sizeof(TMemLink<FActorRenderData*>)));
            Link->Value = Data;
            Link->Next = State->DistortionActors;
            State->DistortionActors = Link;
            bSort = !bStaticList && Actor->DrawType == 10;
        }
        if (bSort)
        {
            if (Data->bTranslucent)
                InsertTranslucentActor(State, Data);
            else if (!bStaticList)
                PushLink(State->VisibleActors, Data);
            else if (Actor->DrawType == 8 && Actor->bStatic && !Actor->Projectors.Num()
                && (!State->LeafLights[iLeaf] || !Actor->bUseDynamicLights) && !State->LeafProjectors[iLeaf]
                // pc (engine 0x104d51d0): a wireframe view draws each static mesh on its own
                && !ViewportIsWire(Viewport)
                && State->Level->Engine->UseStaticMeshBatching && !Actor->bDontBatch && Actor->StaticSectionBatches.Num())
                AddStaticMeshToBatches(&State->Batches, Data, State->SceneNode, State->RI);
            else if (Actor->DrawType == 8 && Actor->StaticMesh && Actor->StaticMesh->Sections.Num() == 1)
                AddGroupedStaticMesh(State, Data, SingleSkin(Actor));
            else
                PushLink(State->VisibleActors, Data);
        }
        AddActorCorona(State, Data, Zone);
    }

    UBOOL ActorPassesViewTests(FLevelRenderState* State, FActorRenderData* Data, FZoneVisibility& Zone)
    {
        // a view with Unknown18C set keeps what the tests would drop
        if (Zone.BoxVisible(Data->BoundingBox) && WithinCullDistance(State->SceneNode, Data))
            return 1;
        return State->SceneNode->Viewport->Unknown18C != 0;
    }

    void ProcessLeafActor(FLevelRenderState* State, FActorRenderData* Data, INT iLeaf, FZoneVisibility& Zone, INT OcclusionMode, UBOOL bStaticList)
    {
        if (Data->RenderTag == GRenderTag || !ActorPassesViewTests(State, Data, Zone))
            return;
        UViewport* Viewport = State->SceneNode->Viewport;
        if (!bStaticList && Data->Actor->DrawType == 11 && (Viewport->Actor->ShowFlags & 0x800))
            return;
        const UBOOL bTested = OcclusionMode != 0 && OcclusionMode != 3;
        GPortFiledActors++;
        if (OcclusionMode && (Data->Flags & 1) && State->SceneNode->CanUseHardwareOcclusion())
            GPortQueryableActors++;
        if (!bTested || MaskVisible(Data->VisibleMask, FindSlot(Data->Viewports, Viewport)))
            FileLeafActor(State, Data, iLeaf, Zone, bStaticList);
        Data->RenderTag = GRenderTag;
        UpdateActorOcclusion(State, Data, OcclusionMode);
    }

    // 0x00172c24. a bsp leaf was reached: its actors can now be filed.
    void AddLeafToRender(FLevelRenderState* State, INT iLeaf)
    {
        FLevelSceneNode* SceneNode = State->SceneNode;
        const INT Zone = SceneNode->ViewZone ? State->Model->UnknownA4[iLeaf].Unknown0 : 0;
        const INT OcclusionMode = SceneNode->CanUseHardwareOcclusion() ? State->Client->HWCull : 0;
        if (Zone == SceneNode->InvisibleZone)
            return;
        // the leaf's static actors, whose filter result is kept on the actor
        TArray<AActor*>& LeafStatics = State->Level->Unknown10F8[iLeaf];
        for (INT i = 0; i < LeafStatics.Num(); i++)
        {
            AActor* Actor = LeafStatics[i];
            if (Actor->StaticFilterState == 0)
                Actor->StaticFilterState = SceneNode->FilterActor(Actor) ? 1 : 2;
            if (Actor->StaticFilterState == 1)
                ProcessLeafActor(State, GetRenderData(Actor), iLeaf, State->Zones[Zone], OcclusionMode, 1);
        }
        for (TMemLink<FActorRenderData*>* Link = State->LeafActors[iLeaf]; Link; Link = Link->Next)
            ProcessLeafActor(State, Link->Value, iLeaf, State->Zones[Zone], OcclusionMode, 0);
    }

    // 0x001727e4. the view volume through a portal polygon, seen from the camera.
    FConvexVolume* BuildPortalVolume(FLevelRenderState* State, FPoly& Poly, UBOOL bClipFog)
    {
        FLevelSceneNode* SceneNode = State->SceneNode;
        FConvexVolume* Volume = new (GMem.PushBytes(sizeof(FConvexVolume), 16)) FConvexVolume;
        Volume->BoundingPlanes[Volume->NumPlanes++] = FPlane(Poly.Normal, Poly.Normal | Poly.Vertices[0]);
        for (INT i = 0; i < Poly.Vertices.Num() && Volume->NumPlanes <= 30; i++)
            Volume->BoundingPlanes[Volume->NumPlanes++] = PlaneFromPoints(SceneNode->ViewOrigin, Poly.Vertices[i],
                Poly.Vertices[(i + 1) % Poly.Vertices.Num()]);
        if (bClipFog)
        {
            AZoneInfo* Zone = static_cast<AZoneInfo*>(State->Level->GetZoneActor(SceneNode->ViewZone));
            if (Zone->bDistanceFog && (SceneNode->Viewport->Actor->ShowFlags & 0x80000))
            {
                const FLOAT FogEnd = Zone->DistanceFogEnd;
                const FVector Forward = (SceneNode->Deproject(FPlane(0.f, 0.f, 0.f, 10.f)) - SceneNode->ViewOrigin).SafeNormal();
                Volume->BoundingPlanes[Volume->NumPlanes++] = FPlane(Forward, (SceneNode->ViewOrigin + Forward * FogEnd) | Forward);
            }
        }
        return Volume;
    }

    // 0x0015d50a. the part of the polygon inside the volume; empty when none is.
    FPoly ClipPolygon(const FConvexVolume& Volume, const FPoly& Source)
    {
        FPoly Result = Source;
        for (INT i = 0; i < Volume.NumPlanes; i++)
        {
            const FPlane& P = Volume.BoundingPlanes[i];
            if (!Result.Split(-P, P * P.W, 1))
            {
                Result.Vertices.Empty();
                break;
            }
        }
        return Result;
    }

    // a copy of the surface's brush polygon in world space, or none
    UBOOL GetWorldBrushPoly(const FBspSurf& Surf, FPoly& Poly)
    {
        AActor* Actor = Surf.Actor;
        Poly = Actor->Brush->Polys->Polys[Surf.Unknown18];
        const FActorRenderData* Data = GetRenderData(Actor);
        Poly.Normal = Data->LocalToWorld.TransformNormal(Poly.Normal);
        for (INT i = 0; i < Poly.Vertices.Num(); i++)
            Poly.Vertices[i] = Data->LocalToWorld.TransformFVector(Poly.Vertices[i]);
        return 1;
    }

    inline UBOOL SurfHasBrushPoly(const FBspSurf& Surf)
    {
        return Surf.Actor && Surf.Actor->Brush && Surf.Actor->Brush->Polys;
    }

    inline UBOOL SurfVisited(FLevelRenderState* State, INT iSurf)
    {
        return State->SurfVisited[iSurf >> 3] & (1 << (iSurf & 7));
    }

    inline void MarkSurfVisited(FLevelRenderState* State, INT iSurf)
    {
        State->SurfVisited[iSurf >> 3] |= 1 << (iSurf & 7);
    }

    template <class T>
    void AddChildNode(FLevelRenderState* State, T* Node)
    {
        PushLink(State->ChildNodes, static_cast<FLevelSceneNode*>(Node));
    }

    // a portal into another zone: the far zone's view is this one clipped by the portal
    void AddZonePortal(FLevelRenderState* State, const FBspNode& Node, FPoly& Poly, INT OtherZone, INT IsFront, FLOAT Distance)
    {
        FLevelSceneNode* SceneNode = State->SceneNode;
        ULevel* Level = State->Level;
        AZoneInfo* Other = static_cast<AZoneInfo*>(Level->GetZoneActor(OtherZone));
        AZoneInfo* ViewZone = static_cast<AZoneInfo*>(Level->GetZoneActor(SceneNode->ViewZone));
        if (Other->bLonelyZone || ViewZone->bLonelyZone)
            return;
        for (INT i = 0; i < ViewZone->ManualExcludes.Num(); i++)
            if (ViewZone->ManualExcludes[i] == Other)
                return;

        const FLOAT PortalArea = Poly.Area();
        const INT NearZone = Node.iZone[IsFront];
        for (TMemLink<FConvexVolume*>* Link = State->Zones[NearZone].AntiPortals; Link; Link = Link->Next)
        {
            const FLOAT Area = ClipPolygon(*Link->Value, Poly).Area();
            if (PortalArea <= Area)
                return;
            if (Area > 0.f)
                PushLink(State->Zones[OtherZone].AntiPortals, Link->Value);
        }
        for (TMemLink<FConvexVolume*>* Link = State->Zones[NearZone].Volumes; Link; Link = Link->Next)
        {
            if (Distance > 1.f || Distance < -1.f)
            {
                FPoly Clipped = ClipPolygon(*Link->Value, Poly);
                if (Clipped.Vertices.Num())
                    PushLink(State->Zones[OtherZone].Volumes, BuildPortalVolume(State, Clipped, 1));
            }
            else
                PushLink(State->Zones[OtherZone].Volumes, Link->Value);
        }
        const QWORD Bit = QWORD(1) << OtherZone;
        if (!(State->ZoneMask & Bit))
        {
            PushLink(State->ActiveZones, OtherZone);
            State->ZoneMask |= Bit;
            AddZoneAntiPortals(State, OtherZone);
        }
    }

    // files the dynamic lights touching a node's lightmap for this frame's update
    void AddLightMapLights(FLevelRenderState* State, INT iLightMap, FDynamicLight** Lights, INT NumLights)
    {
        UModel* Model = State->Model;
        FLightMap& LightMap = Model->LightMaps[iLightMap];
        for (INT i = 0; i < NumLights; i++)
        {
            FDynamicLight* Light = Lights[i];
            if (!Light->Dynamic)
                continue;
            UBOOL bFound = 0;
            for (INT j = 0; j < LightMap.DynamicLights.Num() && !bFound; j++)
                bFound = LightMap.DynamicLights[j] == Light->Actor;
            if (bFound)
                continue;
            if (!LightMap.DynamicLights.Num())
                Model->UnknownCC.AddItem(iLightMap);
            LightMap.DynamicLights.AddItem(Light->Actor);
            LightMap.Revision++;
            Model->LightMapTextures[LightMap.iTexture].Revision++;
        }
    }

    // 0x0017482d. the coplanar polygons of a node: portals, mirrors and draw lists.
    void RenderBspNode(FLevelRenderState* State, INT iNode, FDynamicLight** Lights, INT NumLights,
        FProjectorRenderInfo** Projectors, INT NumProjectors)
    {
        FLevelSceneNode* SceneNode = State->SceneNode;
        UModel* Model = State->Model;
        ULevel* Level = State->Level;
        UViewport* Viewport = SceneNode->Viewport;
        const DWORD ShowFlags = Viewport->Actor->ShowFlags;
        const UBOOL bCanRecurse = SceneNode->Recursion < 3 && Viewport->Unknown188;

        for (; iNode != INDEX_NONE; iNode = Model->Nodes[iNode].iPlane)
        {
            const FBspNode& Node = Model->Nodes[iNode];
            const FBspSurf& Surf = Model->Surfs[Node.iSurf];
            const FLOAT Distance = PlaneDot(Node.Plane, SceneNode->ViewOrigin);
            const INT IsFront = Distance > 0.f ? 1 : 0;
            if (!IsFront && !(Surf.PolyFlags & 0x4000100) && SceneNode->ViewZone)
                continue;
            if (!State->Zones[SceneNode->ViewZone ? Node.iZone[IsFront] : 0].SphereVisible(Node.Unknown2C))
                continue;

            DWORD StencilMask = 0;
            UBOOL bDraw = 0;
            if (Surf.PolyFlags & 0x80)
            {
                // a sky surface: it only opens a view of the sky zone
                if ((ShowFlags & 4) && bCanRecurse)
                {
                    ASkyZoneInfo* Sky = static_cast<AZoneInfo*>(Level->GetZoneActor(Node.iZone[IsFront]))->SkyZone;
                    if (Sky && !static_cast<AZoneInfo*>(Level->GetZoneActor(SceneNode->ViewZone))->bLonelyZone)
                    {
                        Sky->LastRenderTime = Sky->Level->TimeSeconds;
                        FLevelSceneNode* Child = nullptr;
                        for (TMemLink<FLevelSceneNode*>* Link = State->ChildNodes; Link; Link = Link->Next)
                            if (Link->Value->ViewZone == Sky->Region.ZoneNumber)
                                Child = Link->Value;
                        if (!Child)
                        {
                            Child = new FSkySceneNode(SceneNode, Sky->Region.ZoneNumber);
                            AddChildNode(State, Child);
                        }
                        State->StencilMasks = Child->StencilMask;
                    }
                }
                continue;
            }
            else if (Surf.PolyFlags & 0x20000000)
            {
                // a mirror
                if (bCanRecurse)
                {
                    FMirrorSceneNode* Mirror = nullptr;
                    for (TMemLink<FLevelSceneNode*>* Link = State->ChildNodes; Link; Link = Link->Next)
                    {
                        FMirrorSceneNode* Found = Link->Value->GetMirrorSceneNode();
                        if (Found && Found->MirrorSurface == Node.iSurf && Found->ViewZone == Node.iZone[IsFront])
                            Mirror = Found;
                    }
                    if (!Mirror)
                    {
                        Mirror = new FMirrorSceneNode(SceneNode, Node.Plane, Node.iZone[IsFront], Node.iSurf);
                        AddChildNode(State, Mirror);
                    }
                    StencilMask = Mirror->StencilMask;
                }
                bDraw = 1;
            }
            else if (SceneNode->ViewZone && (Surf.PolyFlags & 0x4000000))
            {
                // a portal
                const INT OtherZone = Node.iZone[1 - IsFront];
                AWarpZoneInfo* Warp = Cast<AWarpZoneInfo>(Level->GetZoneActor(OtherZone));
                bDraw = 1;
                if (SurfHasBrushPoly(Surf))
                {
                    if (SurfVisited(State, Node.iSurf) || Node.iZone[0] == Node.iZone[1])
                        bDraw = 0;
                    else
                    {
                        FPoly Poly;
                        GetWorldBrushPoly(Surf, Poly);
                        if (!IsFront)
                            Poly.Reverse();
                        if (!Warp)
                        {
                            AddZonePortal(State, Node, Poly, OtherZone, IsFront, Distance);
                            bDraw = 0;
                        }
                        else
                        {
                            if (!Warp->OtherSideLevel || !Warp->OtherSideActor)
                            {
                                Warp->OtherSideLevel = nullptr;
                                Warp->ProcessEvent(Warp->FindFunctionChecked(FName(TEXT("Generate"))), nullptr);
                            }
                            if (Warp->OtherSideLevel && Warp->OtherSideActor && bCanRecurse)
                            {
                                FLevelSceneNode* Child = nullptr;
                                for (TMemLink<FLevelSceneNode*>* Link = State->ChildNodes; Link; Link = Link->Next)
                                    if (Link->Value->ViewZone == Warp->iWarpZone)
                                        Child = Link->Value;
                                if (!Child)
                                {
                                    Child = new FWarpZoneSceneNode(SceneNode, Warp);
                                    AddChildNode(State, Child);
                                }
                                StencilMask = Child->StencilMask;
                            }
                        }
                        MarkSurfVisited(State, Node.iSurf);
                    }
                }
                if (!(Surf.PolyFlags & 1))
                    bDraw = 1;
            }
            else if (Surf.PolyFlags & 0x8000000)
            {
                // an anti portal polygon hides what is behind it in its zone
                if (SurfHasBrushPoly(Surf) && !SurfVisited(State, Node.iSurf))
                {
                    FPoly Poly;
                    GetWorldBrushPoly(Surf, Poly);
                    if (((SceneNode->ViewOrigin - Poly.Vertices[0]) | Poly.Normal) < 0.f)
                        Poly.Reverse();
                    PushLink(State->Zones[Node.iZone[IsFront]].AntiPortals, BuildPortalVolume(State, Poly, 0));
                    MarkSurfVisited(State, Node.iSurf);
                }
                bDraw = !(Surf.PolyFlags & 1);
            }
            else
                bDraw = !(Surf.PolyFlags & 1) || !(ShowFlags & 0x800);

            if (!bDraw || Node.iZone[IsFront] == SceneNode->InvisibleZone || Node.iSection == INDEX_NONE || !(ShowFlags & 0x2000000))
                continue;

            if (StencilMask)
            {
                FBspStencilDrawList* List = nullptr;
                for (TMemLink<FBspStencilDrawList*>* Link = State->StencilDrawLists; Link && !List; Link = Link->Next)
                    if (Link->Value->StencilMask == StencilMask && Link->Value->iSection == Node.iSection)
                        List = Link->Value;
                if (!List)
                {
                    List = new (GMem.PushBytes(sizeof(FBspStencilDrawList), 16)) FBspStencilDrawList(Model, Node.iSection, StencilMask);
                    PushLink(State->StencilDrawLists, List);
                }
                List->AddNode(iNode);
            }

            if ((Surf.PolyFlags & 0x20000000) && (Surf.PolyFlags & 1))
                continue;

            if (Surf.Material && Surf.Material->RequiresSorting())
            {
                FTranslucentDraw* Draw = reinterpret_cast<FTranslucentDraw*>(GMem.PushBytes(sizeof(FTranslucentDraw), 16));
                Draw->bBspNode = 1;
                Draw->iNode = iNode;
                Draw->NumLights = NumLights;
                Draw->Lights = nullptr;
                if (NumLights)
                {
                    Draw->Lights = reinterpret_cast<FDynamicLight**>(GMem.PushBytes(NumLights * sizeof(void*), 16));
                    memcpy(Draw->Lights, Lights, NumLights * sizeof(void*));
                }
                Draw->NumProjectors = NumProjectors;
                Draw->Projectors = nullptr;
                if (NumProjectors)
                {
                    Draw->Projectors = reinterpret_cast<FProjectorRenderInfo**>(GMem.PushBytes(NumProjectors * sizeof(void*), 16));
                    memcpy(Draw->Projectors, Projectors, NumProjectors * sizeof(void*));
                }
                Draw->Actor = nullptr;
                Draw->Next = State->Translucents;
                State->Translucents = Draw;
                continue;
            }

            FBspSectionDrawList*& List = State->SectionDrawLists[Node.iSection];
            if (!List)
            {
                List = new (GMem.PushBytes(sizeof(FBspSectionDrawList), 16)) FBspSectionDrawList(Model, Node.iSection);
                PushLink(State->DrawSections, Node.iSection);
            }
            List->AddLitNode(iNode, Lights, NumLights, Projectors, NumProjectors, SceneNode);
            if (Node.iLightMap != INDEX_NONE && GEngine && GEngine->UpdateDynamicLightmaps)
                AddLightMapLights(State, Node.iLightMap, Lights, NumLights);
        }
    }

    // gathers the actors, lights and projectors a top level view can see
    void GatherFrameObjects(FLevelRenderState* State, UViewport* Viewport, INT OcclusionMode,
        FDynamicLight** Lights, INT& NumLights, FProjectorRenderInfo** Projectors, INT& NumProjectors)
    {
        FLevelSceneNode* SceneNode = State->SceneNode;
        ULevel* Level = State->Level;
        UModel* Model = State->Model;
        State->Actors = nullptr;
        State->LeafActors = reinterpret_cast<TMemLink<FActorRenderData*>**>(GMem.PushBytes(Model->UnknownA4.Num() * sizeof(void*), 16));
        memset(State->LeafActors, 0, Model->UnknownA4.Num() * sizeof(void*));

        const UBOOL bDynamicLights = ViewportHasDynamicLights(Viewport);
        UClient* ViewClient = State->Client;
        const UBOOL bTrackLights = !ViewClient->NoDynamicLights;

        auto AddActor = [&](AActor* Actor)
        {
            FActorRenderData* Data = GetRenderData(Actor);
            if (SceneNode->ViewZone && Actor->Leaves.Num())
            {
                for (INT i = 0; i < Actor->Leaves.Num(); i++)
                    PushLink(State->LeafActors[Actor->Leaves[i]], Data);
            }
            else if (!SceneNode->ViewZone)
                PushLink(State->Actors, Data);
        };

        GPortGathers++;
        GPortGatherActors += Level->Actors.Num() - Level->iFirstDynamicActor;
        for (INT i = Level->iFirstDynamicActor; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (!Actor || Actor->bStatic)
                continue;
            if (SceneNode->FilterActor(Actor))
                AddActor(Actor);
            if (bDynamicLights && Actor->LightType != 0)
            {
                FDynamicLight* Light = GetLightData(Actor);
                if (!SceneNode->Parent && (Actor->bDynamicLight || Light->Dynamic || Actor->bDeleteMe || Actor->bLightChanged || Light->Changed))
                {
                    GPortGatherLights++;
                    FPortZone PortLight(PZ_LightUpdate, Actor->GetClass()->GetFName().GetIndex(), 0);
                    Light->Update();
                }
                if ((Light->Dynamic || Light->Changed) && NumLights < 256 && bTrackLights)
                    Lights[NumLights++] = Light;
            }
        }

        if (Viewport->bShowBlockingVolumes || Viewport->bShowPhysicsVolumes)
        {
            for (INT i = 2; i < Level->iFirstDynamicActor; i++)
            {
                AActor* Actor = Level->Actors[i];
                if (Actor && Actor->Brush && Actor->IsVolumeBrush() && SceneNode->FilterActor(Actor))
                    AddActor(Actor);
            }
        }

        if (OcclusionMode)
            GOcclusion.Flush(SceneNode);

        UClient* Client = UTexture::__Client;
        for (INT i = 0; i < Level->Unknown1108.Num(); i++)
        {
            FProjectorRenderInfo* Info = static_cast<FProjectorRenderInfo*>(Level->Unknown1108[i]);
            const UBOOL bClientRefuses = !Client->Decals || !Client->Projectors || !Client->Engine->GRenDev->Unknown4C;
            const DOUBLE LevelTime = GUnknown462110;
            if ((Info->Expires != 0.0 && bClientRefuses)
                || (Info->Expires != 0.0 && (Info->Expires <= LevelTime || (Info->Unknown8 != 0.0 && LevelTime - Info->Unknown8 > 1.0))))
            {
                if (--Info->ReferenceCount == 0)
                    delete Info;
                Level->Unknown1108[i] = Level->Unknown1108.Last();
                Level->Unknown1108.Remove(Level->Unknown1108.Num() - 1);
                i--;
                continue;
            }
            Info->Unknown8 = LevelTime;

            UBOOL bTest = 1;
            if (OcclusionMode)
            {
                const INT Slot = FindSlot(Info->Viewports, Viewport);
                bTest = MaskVisible(Info->VisibleMask, Slot);
            }
            if (bTest)
            {
                AProjector* Projector = Info->Projector;
                if (Projector && Projector->LightType > 1 && (Projector->LightType < 6 || Projector->LightType == 11))
                {
                    FDynamicLight* Light = GetLightData(Projector);
                    if (Light->Color.X == 0.f && Light->Color.Y == 0.f && Light->Color.Z == 0.f)
                        continue;
                }
                if (Projector && SceneNode->FilterProjector(Projector))
                {
                    Projectors[NumProjectors++] = Info;
                    if (NumProjectors == 256)
                        break;
                }
            }
            if (OcclusionMode)
            {
                if (SceneNode->CanUseHardwareOcclusion())
                {
                    // the xbox reads through the projector unchecked; a detached one has none
                    if (Info->Projector && Info->Projector->bUseHWOcclusionTests)
                    {
                        const INT Slot = FindSlot(GOcclusion.Viewports, Viewport);
                        FOcclusionQuery* Query = AllocateQuery();
                        Query->Next = GOcclusion.Pending[Slot];
                        Query->Actor = nullptr;
                        Query->Projector = Info;
                        Query->Index = 0x1001;
                        GOcclusion.Pending[Slot] = Query;
                        Info->Queries[FindSlot(Info->Viewports, Viewport)] = Query;
                    }
                }
                // the xbox also clears a flag through a null actor here (0x176049), which the port leaves out
            }
        }

        if (!SceneNode->Parent && bDynamicLights)
        {
            for (INT i = 0; i < Model->UnknownCC.Num(); i++)
            {
                FLightMap& LightMap = Model->LightMaps[Model->UnknownCC[i]];
                LightMap.DynamicLights.Empty();
                LightMap.Revision++;
                Model->LightMapTextures[LightMap.iTexture].Revision++;
            }
            Model->UnknownCC.Empty();
        }
        GGatherLights = Lights;
        GGatherProjectors = Projectors;
        GGatherLightCount = NumLights;
        GGatherState = State;
        GGatherProjectorCount = NumProjectors;
    }

    // walks the bsp front to back, filing the lights and projectors at each leaf
    void TraverseBsp(FLevelRenderState* State, FBspFrame* Frame)
    {
        FLevelSceneNode* SceneNode = State->SceneNode;
        UModel* Model = State->Model;
        FDynamicLight* FrontLights[256];
        FDynamicLight* BackLights[256];
        FProjectorRenderInfo* FrontProjectors[256];
        FProjectorRenderInfo* BackProjectors[256];

        while (Frame)
        {
            GPortBspNodes++;
            const FBspNode& Node = Model->Nodes[Frame->iNode];
            if (!Frame->bVisited)
            {
                if (SceneNode->ViewZone && !(Node.ZoneMask & State->ZoneMask))
                {
                    Frame = Frame->Parent;
                    continue;
                }
                if (Node.iRenderBound != INDEX_NONE)
                {
                    const FBox& Bound = Model->Unknown94[Node.iRenderBound];
                    UBOOL bVisible = 0;
                    if (SceneNode->ViewZone)
                    {
                        for (TMemLink<INT>* Zone = State->ActiveZones; Zone && !bVisible; Zone = Zone->Next)
                            if ((Node.ZoneMask & (QWORD(1) << Zone->Value)) && State->Zones[Zone->Value].BoxVisible(Bound))
                                bVisible = 1;
                    }
                    else
                        bVisible = State->Zones[0].BoxVisible(Bound);
                    if (!bVisible)
                    {
                        Frame = Frame->Parent;
                        continue;
                    }
                }

                INT NumFrontLights = 0, NumBackLights = 0;
                for (INT i = 0; i < Frame->NumLights; i++)
                {
                    FDynamicLight* Light = Frame->Lights[i];
                    if (Light->Actor->LightEffect == 19)
                    {
                        FrontLights[NumFrontLights++] = Light;
                        BackLights[NumBackLights++] = Light;
                        continue;
                    }
                    const FLOAT Distance = PlaneDot(Node.Plane, Light->Position);
                    if (Distance > -Light->Radius)
                        FrontLights[NumFrontLights++] = Light;
                    if (Distance < Light->Radius)
                        BackLights[NumBackLights++] = Light;
                }

                INT NumFrontProjectors = 0, NumBackProjectors = 0;
                for (INT i = 0; i < Frame->NumProjectors; i++)
                {
                    FProjectorRenderInfo* Info = Frame->Projectors[i];
                    const FLOAT PushOut = Abs(Info->BoxExtent.X * Node.Plane.X) + Abs(Info->BoxExtent.Y * Node.Plane.Y) + Abs(Info->BoxExtent.Z * Node.Plane.Z);
                    const FLOAT Distance = PlaneDot(Node.Plane, Info->BoxCenter);
                    if (Distance > -PushOut)
                        FrontProjectors[NumFrontProjectors++] = Info;
                    if (Distance < PushOut)
                        BackProjectors[NumBackProjectors++] = Info;
                }

                const INT IsFront = PlaneDot(Node.Plane, SceneNode->ViewOrigin) > 0.f ? 1 : 0;
                FDynamicLight* const* NearLights = IsFront ? FrontLights : BackLights;
                FProjectorRenderInfo* const* NearProjectors = IsFront ? FrontProjectors : BackProjectors;
                const INT NumNearLights = IsFront ? NumFrontLights : NumBackLights;
                const INT NumNearProjectors = IsFront ? NumFrontProjectors : NumBackProjectors;

                Frame->bVisited = 1;
                Frame->iFar = Node.iChild[1 - IsFront];
                Frame->bFarOutside = Node.ChildOutside(1 - IsFront, Frame->bOutside);
                Frame->iFarLeaf = Node.iLeaf[1 - IsFront];

                // the frame keeps the far side's lists for when it comes back to this node
                Frame->NumLights = IsFront ? NumBackLights : NumFrontLights;
                memcpy(Frame->Lights, IsFront ? BackLights : FrontLights, Frame->NumLights * sizeof(void*));
                Frame->NumProjectors = IsFront ? NumBackProjectors : NumFrontProjectors;
                memcpy(Frame->Projectors, IsFront ? BackProjectors : FrontProjectors, Frame->NumProjectors * sizeof(void*));

                if (Node.iChild[IsFront] != INDEX_NONE)
                {
                    FBspFrame* Child = NewBspFrame(NumNearLights, NumNearProjectors);
                    memcpy(Child->Lights, NearLights, NumNearLights * sizeof(void*));
                    memcpy(Child->Projectors, NearProjectors, NumNearProjectors * sizeof(void*));
                    Child->iNode = Node.iChild[IsFront];
                    Child->bOutside = Node.ChildOutside(IsFront, Frame->bOutside);
                    Child->bVisited = 0;
                    Child->Parent = Frame;
                    Frame = Child;
                }
                else if (Node.iLeaf[IsFront] != INDEX_NONE)
                {
                    const INT iLeaf = Node.iLeaf[IsFront];
                    if (NumNearLights)
                        State->LeafLights[iLeaf] = CopyLeafList(NearLights, NumNearLights);
                    if (NumNearProjectors)
                        State->LeafProjectors[iLeaf] = CopyLeafList(NearProjectors, NumNearProjectors);
                    AddLeafToRender(State, iLeaf);
                }
            }
            else
            {
                RenderBspNode(State, Frame->iNode, Frame->Lights, Frame->NumLights, Frame->Projectors, Frame->NumProjectors);
                if (Frame->iFar != INDEX_NONE)
                {
                    Frame->bVisited = 0;
                    Frame->iNode = Frame->iFar;
                    Frame->bOutside = Frame->bFarOutside;
                    continue;
                }
                if (Frame->iFarLeaf != INDEX_NONE)
                {
                    if (Frame->NumLights)
                        State->LeafLights[Frame->iFarLeaf] = CopyLeafList(Frame->Lights, Frame->NumLights);
                    if (Frame->NumProjectors)
                        State->LeafProjectors[Frame->iFarLeaf] = CopyLeafList(Frame->Projectors, Frame->NumProjectors);
                    AddLeafToRender(State, Frame->iFarLeaf);
                }
                Frame = Frame->Parent;
            }
        }
    }
}

void UViewport::PushHit(const void* Data, INT Count)
{
    HitSizes.AddItem(Count);
    RI->PushHit(static_cast<const BYTE*>(Data), Count);
}

void UViewport::PopHit(UBOOL bForce)
{
    const INT Count = HitSizes.Last();
    HitSizes.Remove(HitSizes.Num() - 1);
    RI->PopHit(Count, bForce);
}

FBspDrawList::FBspDrawList(UModel* InModel, INT InSection)
    : Model(InModel), iSection(InSection), NumNodes(0), NumTriangles(0)
{
    Nodes = reinterpret_cast<INT*>(GMem.PushBytes(InModel->Sections[InSection].NumNodes * sizeof(INT), 16));
}

void FBspDrawList::AddNode(INT iNode)
{
    const FBspNode& Node = Model->Nodes[iNode];
    if (Node.iFirstVertex != INDEX_NONE)
    {
        Nodes[NumNodes++] = iNode;
        NumTriangles += Node.NumVertices - 2;
    }
}

// 0x004aac60: the projector batches to draw at the end of the current pass
static TMemLink<FProjectorBatch*>* GProjectorBatches = nullptr;

FStaticProjectorPrimitive::FStaticProjectorPrimitive(FStaticMeshProjectorRenderInfo* InInfo) : Info(InInfo)
{
    NumVertices = InInfo->Vertices.Num();
    NumIndices = InInfo->Indices.Num();
}

void FStaticProjectorPrimitive::GetIndices(_WORD* Dest, _WORD BaseVertex)
{
    for (INT i = 0; i < Info->Indices.Num(); i++)
        *Dest++ = static_cast<_WORD>(Info->Indices[i] + BaseVertex);
}

// a projector's fade: all the way in, or the seconds it has left
static FLOAT ProjectorFade(const FProjectorRenderInfo* Info)
{
    const DOUBLE Fade = Info->Expires == 0.0 ? 1.0 : Info->Expires - Info->Unknown8;
    if (Fade < 0.0)
        return 0.f;
    return Fade >= 1.0 ? 1.f : static_cast<FLOAT>(Fade);
}

// both builds round down (pc engine 0x104b54a1, 0x104b5954)
static DWORD ProjectorColor(FLOAT Alpha)
{
    INT Value = appFloor(Alpha * 255.f);
    if (Value < 0)
        Value = 0;
    else if (Value > 254)
        Value = 255;
    const DWORD Byte = static_cast<DWORD>(Value);
    return Byte | (Byte << 8) | (Byte << 16) | (Byte << 24);
}

void FStaticProjectorPrimitive::GetVertices(void* Dest)
{
    FLOAT* Out = static_cast<FLOAT*>(Dest);
    const FProjectorRenderInfo* RenderInfo = Info->RenderInfo;
    for (INT i = 0; i < Info->Vertices.Num(); i++)
    {
        const FStaticProjectorVertex& Vertex = Info->Vertices[i];
        const FVector Tex = RenderInfo->Matrix.TransformFVector(Vertex.Position);
        Out[0] = Vertex.Position.X;
        Out[1] = Vertex.Position.Y;
        Out[2] = Vertex.Position.Z;
        *reinterpret_cast<DWORD*>(&Out[3]) = ProjectorColor(Vertex.Attenuation * ProjectorFade(RenderInfo));
        Out[4] = Tex.X;
        Out[5] = Tex.Y;
        Out[6] = (RenderInfo->Flags & 1) ? Tex.Z : 1.f;
        Out += 7;
        if (Info->BaseMaterial)
        {
            Out[0] = Info->BaseUVs[i].U;
            Out[1] = Info->BaseUVs[i].V;
            Out += 2;
        }
    }
}

static void FillFanIndices(_WORD* Dest, _WORD BaseVertex, INT NumVertices)
{
    for (INT i = 2; i < NumVertices; i++)
    {
        *Dest++ = BaseVertex;
        *Dest++ = static_cast<_WORD>(BaseVertex + i - 1);
        *Dest++ = static_cast<_WORD>(BaseVertex + i);
    }
}

FBspStaticProjectorPrimitive::FBspStaticProjectorPrimitive(FStaticMeshProjectorRenderInfo* InInfo) : FStaticProjectorPrimitive(InInfo)
{
    NumIndices = (InInfo->Vertices.Num() - 2) * 3;
}

void FBspStaticProjectorPrimitive::GetIndices(_WORD* Dest, _WORD BaseVertex)
{
    FillFanIndices(Dest, BaseVertex, Info->Vertices.Num());
}

FBspDynamicProjectorPrimitive::FBspDynamicProjectorPrimitive(UMaterial* InBase, const FVector& InNormal, FProjectorRenderInfo* InInfo, FVector* InPoints, INT NumPoints)
    : BaseMaterial(InBase), Info(InInfo), Points(InPoints), Normal(InNormal)
{
    NumVertices = NumPoints;
    NumIndices = NumPoints * 3 - 6;
}

void FBspDynamicProjectorPrimitive::GetIndices(_WORD* Dest, _WORD BaseVertex)
{
    FillFanIndices(Dest, BaseVertex, NumVertices);
}

void FBspDynamicProjectorPrimitive::GetVertices(void* Dest)
{
    AProjector* Projector = Info->Projector;
    const FVector Direction = Projector->Rotation.Vector();
    const FLOAT InvDistance = 1.f / static_cast<FLOAT>(Projector->MaxTraceDistance);
    FLOAT* Out = static_cast<FLOAT*>(Dest);
    for (INT i = 0; i < NumVertices; i++)
    {
        const FVector& Point = Points[i];
        const FVector Tex = Info->Matrix.TransformFVector(Point);
        FLOAT Gradient = 1.f;
        if (Info->Flags & 4)
        {
            const FLOAT Along = Direction | (Point - Projector->Location);
            Gradient = 1.f - Along * Along * InvDistance * InvDistance;
            if (Gradient < 0.f)
                Gradient = 0.f;
            else if (Gradient >= 1.f)
                Gradient = 1.f;
        }
        Out[0] = Point.X;
        Out[1] = Point.Y;
        Out[2] = Point.Z;
        *reinterpret_cast<DWORD*>(&Out[3]) = ProjectorColor(Gradient * ProjectorFade(Info));
        Out[4] = Tex.X;
        Out[5] = Tex.Y;
        Out[6] = Tex.Z;
        Out += 7;
        if (BaseMaterial)
        {
            Out[0] = 0.f;
            Out[1] = 0.f;
            Out += 2;
        }
    }
}

FProjectorBatch::FProjectorBatch(UMaterial* InBase, UMaterial* InMaterial, DWORD InMaterialBlending, DWORD InFrameBufferBlending, UBOOL InTwoSided)
    : BaseMaterial(InBase), Material(InMaterial), MaterialBlending(InMaterialBlending), FrameBufferBlending(InFrameBufferBlending),
      bTwoSided(InTwoSided), Stride(InBase ? 0x24 : 0x1c)
{
}

void FProjectorBatch::AddPrimitive(FProjectorPrimitive* Primitive)
{
    // 0x000666ad
    if (!Last || NumPrimitives - Last->FirstIndex == FProjectorPrimitiveChunk::MaxItems)
    {
        auto* Chunk = reinterpret_cast<FProjectorPrimitiveChunk*>(GMem.PushBytes(sizeof(FProjectorPrimitiveChunk), 16));
        Chunk->Next = nullptr;
        if (!Last)
        {
            Chunk->FirstIndex = 0;
            First = Chunk;
        }
        else
        {
            Chunk->FirstIndex = Last->FirstIndex + FProjectorPrimitiveChunk::MaxItems;
            Last->Next = Chunk;
        }
        Last = Chunk;
    }
    Last->Items[NumPrimitives - Last->FirstIndex] = Primitive;
    NumPrimitives++;
    VertexBytes += Stride * Primitive->NumVertices;
    IndexBytes += Primitive->NumIndices * sizeof(_WORD);
}

// the last batch that matches and still has room, or a new one
static FProjectorBatch* FindProjectorBatch(UMaterial* BaseMaterial, UMaterial* Material, DWORD MaterialBlending, DWORD FrameBufferBlending, UBOOL bTwoSided)
{
    FProjectorBatch* Found = nullptr;
    for (TMemLink<FProjectorBatch*>* Link = GProjectorBatches; Link; Link = Link->Next)
    {
        FProjectorBatch* Batch = Link->Value;
        if (Batch->Material == Material && Batch->FrameBufferBlending == FrameBufferBlending
            && Batch->MaterialBlending == MaterialBlending && Batch->BaseMaterial == BaseMaterial
            && Batch->bTwoSided == bTwoSided && Batch->VertexBytes < 100000)
            Found = Batch;
    }
    if (!Found)
    {
        Found = new (GMem.PushBytes(sizeof(FProjectorBatch), 16)) FProjectorBatch(BaseMaterial, Material, MaterialBlending, FrameBufferBlending, bTwoSided);
        PushLink(GProjectorBatches, Found);
    }
    return Found;
}

// 0x001a50b3. adds a node with the dynamic lights and projectors on it.
void FBspSectionDrawList::AddLitNode(INT iNode, FDynamicLight** Lights, INT NumLights, FProjectorRenderInfo** InProjectors, INT NumProjectors, FLevelSceneNode* SceneNode)
{
    FBspNode& Node = Model->Nodes[iNode];
    const FBspSurf& Surf = Model->Surfs[Node.iSurf];
    const FBspSection& Section = Model->Sections[iSection];
    const UBOOL bUnlit = (Section.PolyFlags & 0x400000) != 0;
    AddNode(iNode);

    if (!bUnlit && Section.iLightMapTexture != INDEX_NONE)
    {
        for (INT i = 0; i < NumLights; i++)
        {
            FDynamicLight* Light = Lights[i];
            if ((GEngine && GEngine->UpdateDynamicLightmaps) || !Light->Dynamic)
                continue;
            UBOOL bTouches;
            if (Light->Actor->LightEffect == 19)
            {
                const FLOAT Dot = (-Light->Direction) | Node.Plane;
                bTouches = Dot > 0.f || (Dot < 0.f && (Surf.PolyFlags & 0x100));
            }
            else
            {
                const FVector Delta = Light->Position - Node.Unknown2C;
                const FLOAT Reach = Light->Radius + Node.Unknown2C.W;
                bTouches = (Delta | Delta) <= Reach * Reach;
            }
            if (!bTouches)
                continue;
            FBspLightDrawList* LightList = nullptr;
            for (TMemLink<FBspLightDrawList*>* Link = LightLists; Link; Link = Link->Next)
            {
                if (Link->Value->Light == Light)
                {
                    LightList = Link->Value;
                    break;
                }
            }
            if (!LightList)
            {
                LightList = new (GMem.PushBytes(sizeof(FBspLightDrawList), 16)) FBspLightDrawList(*this, Light);
                PushLink(LightLists, LightList);
            }
            LightList->AddNode(iNode);
        }
    }

    for (INT i = 0; i < Node.Projectors.Num(); i++)
    {
        const FLOAT TimeSeconds = SceneNode->Viewport->Actor->GetViewTarget()->Level->TimeSeconds;
        FStaticMeshProjectorRenderInfo* Entry = Node.Projectors[i];
        FProjectorRenderInfo* Info = Entry->RenderInfo;
        UClient* Client = UTexture::__Client;
        const UBOOL bDisabled = !Client->Decals || !Client->Projectors || !Client->Engine->GRenDev->Unknown4C;
        if (Info->Expires != 0.0 && (bDisabled || Info->Expires <= TimeSeconds
            || (Info->Unknown8 != 0.0 && TimeSeconds - Info->Unknown8 > 1.0)))
        {
            if (--Info->ReferenceCount == 0)
                delete Info;
            delete Entry;
            Node.Projectors.Remove(i);
            i--;
        }
        else
        {
            Info->Unknown8 = TimeSeconds;
        }
    }

    for (INT i = 0; i < Node.Projectors.Num(); i++)
    {
        FStaticMeshProjectorRenderInfo* Entry = Node.Projectors[i];
        FProjectorRenderInfo* Info = Entry->RenderInfo;
        if (bUnlit && !(Info->Flags & 2))
            continue;
        FProjectorBatch* Batch = FindProjectorBatch(static_cast<UMaterial*>(Entry->BaseMaterial), static_cast<UMaterial*>(Info->Material),
            Info->MaterialBlending, Info->FrameBufferBlending, Entry->bTwoSided);
        Batch->AddPrimitive(new (GMem.PushBytes(sizeof(FBspStaticProjectorPrimitive), 16)) FBspStaticProjectorPrimitive(Entry));
    }

    for (INT i = 0; i < NumProjectors; i++)
    {
        FProjectorRenderInfo* Info = InProjectors[i];
        if (bUnlit && !(Info->Flags & 2))
            continue;

        FPoly Poly;
        Poly.Init();
        Poly.Vertices.Set(Node.NumVertices);
        for (INT v = 0; v < Node.NumVertices; v++)
            Poly.Vertices[v] = Model->Points[Model->Verts[Node.iVertPool + v].pVertex];
        Poly.Normal = Node.Plane;

        for (INT p = 0; p < 6; p++)
        {
            const FPlane& Plane = Info->FrustumPlanes[p];
            const FVector Base(Plane.X * Plane.W, Plane.Y * Plane.W, Plane.Z * Plane.W);
            if (!Poly.Split(Plane, Base, 1))
            {
                Poly.Vertices.Empty();
                break;
            }
        }
        if (Poly.Vertices.Num() <= 0)
            continue;

        UMaterial* SectionMaterial = Section.Material;
        UMaterial* BaseMaterial = SectionMaterial;
        UBOOL bTwoSided = 0;
        if (Info->MaterialBlending == 0)
        {
            UShader* Shader = Cast<UShader>(SectionMaterial);
            UTexture* Texture = Cast<UTexture>(SectionMaterial);
            UFinalBlend* FinalBlend = Cast<UFinalBlend>(SectionMaterial);
            if (!Texture || !(Texture->bMasked || Texture->bAlphaTexture))
            {
                if (Shader)
                {
                    BaseMaterial = Shader->Opacity ? SectionMaterial : nullptr;
                    bTwoSided = Shader->TwoSided;
                }
                else if (FinalBlend && FinalBlend->FrameBufferBlending == 2)
                {
                    bTwoSided = FinalBlend->TwoSided;
                }
                else
                {
                    BaseMaterial = nullptr;
                }
            }
        }

        FProjectorBatch* Batch = FindProjectorBatch(BaseMaterial, static_cast<UMaterial*>(Info->Material), Info->MaterialBlending, Info->FrameBufferBlending, bTwoSided);

        // the polygon's winding is flipped
        const INT NumPoints = Poly.Vertices.Num();
        FVector* Points = reinterpret_cast<FVector*>(GMem.PushBytes(NumPoints * sizeof(FVector), 16));
        for (INT v = 0; v < NumPoints; v++)
            Points[v] = Poly.Vertices[NumPoints - v - 1];
        Batch->AddPrimitive(new (GMem.PushBytes(sizeof(FBspDynamicProjectorPrimitive), 16))
            FBspDynamicProjectorPrimitive(BaseMaterial, Node.Plane, Info, Points, NumPoints));
    }
}

FStaticMeshBatchVertexStream::FStaticMeshBatchVertexStream(UMaterial* Material) : Stride(0x1c)
{
    CacheId = MakeCacheId(RRT_VertexStream);
    const BYTE UsedUVs = Material->RequiredUVStreams();
    BYTE Mask = 0xff;
    for (INT i = 0; i < 8; i++, Mask <<= 1)
    {
        if (!(UsedUVs & Mask))
        {
            NumUVs = i;
            break;
        }
    }
    Stride = NumUVs * 8 + 0x1c;
    Revision = 1;
}

// 0x0019a7dc
INT FStaticMeshBatchVertexStream::GetComponents(FVertexComponent* Components)
{
    INT Num = 0;
    Components[Num++] = { CT_Float3, FVF_Position };
    if (HasNormal)
        Components[Num++] = { CT_Float3, FVF_Normal };
    Components[Num++] = { CT_Color, FVF_Diffuse };
    for (INT i = 0; i < NumUVs; i++)
        Components[Num++] = { CT_Float2, static_cast<BYTE>(FVF_TexCoord0 + i) };
    return Num;
}

// 0x000960a3
static void UpdateStaticMeshInstanceLighting(UStaticMeshInstance* Instance, AActor* Actor, UBOOL bChangedOnly)
{
    UStaticMesh* Mesh = Actor->StaticMesh;
    if (!Mesh)
        return;

    FColor* OutColor = Instance->Unknown30.Colors.GetData();
    FColor* OutTangentLight = nullptr;
    if ((Mesh->AlwaysBuildBumpData || Mesh->ShaderUsage == 3) && Instance->Unknown48.Colors.Num() > 0)
        OutTangentLight = Instance->Unknown48.Colors.GetData();

    FActorRenderData* Data = GetRenderData(Actor);
    const INT NumVertices = Mesh->VertexStream.Vertices.Num();
    const INT NumLights = Instance->Unknown28.Num();
    memset(OutColor, 0, NumVertices * sizeof(FColor));
    if (OutTangentLight)
        memset(OutTangentLight, 0, NumVertices * sizeof(FColor));

    for (INT v = 0; v < NumVertices; v++, OutColor++)
    {
        const FStaticMeshVertex& Vertex = Mesh->VertexStream.Vertices[v];
        const FVector Point = Data->LocalToWorld.TransformFVector(Vertex.Position);
        FVector Normal = Data->LocalToWorld.TransformNormal(Vertex.Normal.Unpack());
        if ((Normal | Normal) != 0.f)
            Normal = Normal * (1.f / appSqrt(Normal | Normal));

        FVector TangentLight(0.f, 0.f, 0.f);
        for (INT l = 0; l < NumLights; l++)
        {
            FStaticMeshLegacyMaterial& Entry = Instance->Unknown28[l];
            AActor* LightActor = static_cast<AActor*>(Entry.Material);
            const FVector SunDirection = LightActor->Rotation.Vector();
            FDynamicLight* Light = GetLightData(LightActor);
            if (bChangedOnly && (LightActor->bLightChanged || Light->Changed))
            {
                Entry.Unknown4 = 0;
                continue;
            }

            const UBOOL bSun = LightActor->LightEffect == 0x13;
            UBOOL bFacing = bSun ? (SunDirection | Normal) <= 0.f : ((LightActor->Location - Point) | Normal) >= 0.f;
            if (bFacing && Actor->bStaticLighting)
            {
                FCheckResult Hit;
                if (bSun)
                    bFacing = Actor->XLevel->SingleLineCheck(Hit, nullptr, Point - SunDirection * 262144.f, Point - SunDirection * 4.f, 0x197);
                else
                {
                    const FVector ToLight = (LightActor->Location - Point).SafeNormal();
                    bFacing = Actor->XLevel->SingleLineCheck(Hit, nullptr, Point + ToLight * 4.f, LightActor->Location, 0x197);
                }
            }

            // a blocked or back facing light still adds its shadow ambient
            if (bFacing || LightActor->ShadowAmbient)
            {
                const FLOAT Intensity = Light->SampleIntensity(Point, Normal, !bFacing);
                if (Intensity > 0.f)
                {
                    const FLOAT Scale = Actor->ScaleGlow * 0.5f * Intensity;
                    const FColor Add = FColor(FPlane(Light->Color.X * Scale, Light->Color.Y * Scale, Light->Color.Z * Scale, Light->Color.W * Scale));
                    OutColor->B = static_cast<BYTE>(Min<INT>(OutColor->B + Add.B, 255));
                    OutColor->G = static_cast<BYTE>(Min<INT>(OutColor->G + Add.G, 255));
                    OutColor->R = static_cast<BYTE>(Min<INT>(OutColor->R + Add.R, 255));
                    OutColor->A = static_cast<BYTE>(Min<INT>(OutColor->A + Add.A, 255));
                    if (OutTangentLight)
                    {
                        FVector ToLight = Light->Position - Point;
                        FLOAT Distance = 0.f;
                        if ((ToLight | ToLight) != 0.f)
                        {
                            Distance = appSqrt(ToLight | ToLight);
                            ToLight = ToLight * (1.f / Distance);
                        }
                        FLOAT Falloff = 1.f - (Distance - Light->InnerRadius) / (Light->Radius - Light->InnerRadius);
                        Falloff = Clamp(Falloff, 0.0001f, 1.f);
                        TangentLight = TangentLight + Data->WorldToLocal.TransformNormal(ToLight * Falloff);
                    }
                }
            }
            Entry.Unknown4 = 1;
        }

        if (OutTangentLight)
        {
            FLOAT Length = 0.f;
            if ((TangentLight | TangentLight) != 0.f)
            {
                Length = appSqrt(TangentLight | TangentLight);
                TangentLight = TangentLight * (1.f / Length);
            }
            if (Length >= 1.f)
                Length = 1.f;
            if (Length > 0.f)
            {
                OutTangentLight->B = static_cast<BYTE>(static_cast<INT>((TangentLight.Z + 1.f) * 127.f));
                OutTangentLight->G = static_cast<BYTE>(static_cast<INT>((TangentLight.Y + 1.f) * 127.f));
                OutTangentLight->R = static_cast<BYTE>(static_cast<INT>((TangentLight.X + 1.f) * 127.f));
                OutTangentLight->A = static_cast<BYTE>(static_cast<INT>(Length * 255.f));
            }
            OutTangentLight++;
        }
    }

    FColor* Out = Instance->Unknown30.Colors.GetData();
    const FColor* MeshColor = Mesh->ColorStream.Colors.GetData();
    for (INT v = 0; v < NumVertices; v++, Out++, MeshColor++)
    {
        if (Mesh->UseVertexColor)
        {
            Out->R = static_cast<BYTE>(MeshColor->R * Out->R / 0xff);
            Out->G = static_cast<BYTE>(MeshColor->G * Out->G / 0xff);
            Out->B = static_cast<BYTE>(MeshColor->B * Out->B / 0xff);
        }
        Out->A = MeshColor->A;
    }
    Instance->Unknown30.Revision++;
    if (OutTangentLight)
        Instance->Unknown48.Revision++;
}

// 0x00042244. each channel added and saturated.
static FColor AddColors(FColor A, FColor B)
{
    const auto Add = [](BYTE X, BYTE Y) { const INT Sum = X + Y; return static_cast<BYTE>(Sum > 255 ? 255 : Sum); };
    return FColor(Add(A.B, B.B), Add(A.G, B.G), Add(A.R, B.R), Add(A.A, B.A));
}

// half the actor's ambient, as a vertex color
static FColor HalfAmbient(const FColor& Ambient)
{
    const FLOAT Scale = 1.f / 255.f;
    return FColor(FPlane(Ambient.R * Scale * 0.5f, Ambient.G * Scale * 0.5f, Ambient.B * Scale * 0.5f, Ambient.A * Scale * 0.5f));
}

// 0x0019b000. the batch's vertices in world space, lit by the actors' ambient.
void FStaticMeshBatchVertexStream::GetStreamData(void* Dest)
{
    BYTE* Out = static_cast<BYTE*>(Dest);
    for (INT e = 0; e < Batch->Elements.Num(); e++)
    {
        const FStaticMeshBatchElement& Element = Batch->Elements[e];
        AActor* Actor = Element.Actor;
        FActorRenderData* RenderData = GetRenderData(Actor);
        UStaticMesh* Mesh = Actor->StaticMesh;
        const FStaticMeshSection& Section = Mesh->Sections[Element.iSection];

        UStaticMeshInstance* Instance = Actor->StaticMeshInstance;
        if (Instance && Instance->Unknown30.Colors.Num() == Mesh->VertexStream.Vertices.Num())
            UpdateStaticMeshInstanceLighting(Instance, Actor, 0);
        else
            Instance = nullptr;

        const INT NumStreams = Mesh->UVStreams.Num() < NumUVs ? Mesh->UVStreams.Num() : NumUVs;
        for (INT v = Section.MinVertexIndex; v <= Section.MaxVertexIndex; v++, Out += Stride)
        {
            const FStaticMeshVertex& Vertex = Mesh->VertexStream.Vertices[v];
            FLOAT* Floats = reinterpret_cast<FLOAT*>(Out);
            const FVector Position = RenderData->LocalToWorld.TransformFVector(Vertex.Position);
            Floats[0] = Position.X;
            Floats[1] = Position.Y;
            Floats[2] = Position.Z;
            if (HasNormal)
            {
                const FVector Normal = RenderData->LocalToWorld.TransformNormal(Vertex.Normal.Unpack());
                Floats[3] = Normal.X;
                Floats[4] = Normal.Y;
                Floats[5] = Normal.Z;
                Floats += 3;
            }
            FColor* OutColor = reinterpret_cast<FColor*>(Floats + 3);
            if (Actor->bUnlit)
                *reinterpret_cast<DWORD*>(OutColor) = 0xff7f7f7f;
            else if (Instance)
                *OutColor = AddColors(Instance->Unknown30.Colors[v], HalfAmbient(RenderData->AmbientColor));
            else
                *OutColor = HalfAmbient(RenderData->AmbientColor);

            FLOAT* UVs = Floats + 4;
            INT s = 0;
            for (; s < NumStreams; s++)
            {
                UVs[s * 2] = Mesh->UVStreams[s].UVs[v].U;
                UVs[s * 2 + 1] = Mesh->UVStreams[s].UVs[v].V;
            }
            for (; s < NumUVs; s++)
            {
                UVs[s * 2] = 0.f;
                UVs[s * 2 + 1] = 0.f;
            }
        }
    }
}

FStaticMeshBatchIndexBuffer::FStaticMeshBatchIndexBuffer()
{
    CacheId = MakeCacheId(RRT_IndexBuffer);
}

// 0x0019a9d8. backwards for a mirrored actor.
void FStaticMeshBatchIndexBuffer::GetContents(void* Data)
{
    _WORD* Out = static_cast<_WORD*>(Data);
    _WORD BaseVertex = 0;
    for (INT e = 0; e < Batch->Elements.Num(); e++)
    {
        const FStaticMeshBatchElement& Element = Batch->Elements[e];
        AActor* Actor = Element.Actor;
        FActorRenderData* RenderData = GetRenderData(Actor);
        const FStaticMeshSection& Section = Actor->StaticMesh->Sections[Element.iSection];
        const _WORD* In = &Actor->StaticMesh->IndexBuffer.Indices[Section.FirstIndex];
        for (INT t = 0; t < Section.NumPrimitives; t++, In += 3, Out += 3)
        {
            const _WORD Base = static_cast<_WORD>(BaseVertex - Section.MinVertexIndex);
            if (RenderData->Determinant >= 0.f)
            {
                Out[0] = In[0] + Base;
                Out[1] = In[1] + Base;
                Out[2] = In[2] + Base;
            }
            else
            {
                Out[0] = In[2] + Base;
                Out[1] = In[1] + Base;
                Out[2] = In[0] + Base;
            }
        }
        BaseVertex = static_cast<_WORD>(BaseVertex + 1 + Section.MaxVertexIndex - Section.MinVertexIndex);
    }
}

AActor* AActor::GetProjectorBase()
{
    if (!bCollideActors && bAcceptsProjectors && Base)
        return Base->GetProjectorBase();
    return this;
}

FStaticMeshBatch::FStaticMeshBatch(UMaterial* InMaterial, UBOOL bNoSort)
    : Material(InMaterial), Vertices(InMaterial)
{
    bSorted = InMaterial->RequiresSorting() && !bNoSort;
    Vertices.Batch = this;
    Indices.Batch = this;
}

// 0x00076404
UBOOL FProjectorRenderInfo::DrawFrustum(FRenderInterface* RI)
{
    if (!Projector)
        return 0;
    if (!FrustumStream)
        FrustumStream = new FFrustumLineStream(RI);
    FrustumStream->Draw(Projector->FrustumVertices);
    return 1;
}

namespace
{
    // 0x004ab404 and 0x004ab400: the depth-only material the queries draw with
    UShader* GQueryShader = nullptr;
    UFinalBlend* GQueryMaterial = nullptr;

    // 0x00174075
    UStaticMesh* GetQueryMesh(FOcclusionTracker& Tracker)
    {
        if (!Tracker.QueryMesh)
        {
            Tracker.QueryMesh = Cast<UStaticMesh>(UObject::StaticLoadObject(UStaticMesh::StaticClass(), nullptr, TEXT("BumpMesh.Rendering.CubeOfDeath"), nullptr, 0x2002, nullptr));
            GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&Tracker.QueryMesh));
        }
        return Tracker.QueryMesh;
    }
}

void FOcclusionTracker::IssueQueries(FSceneNode* SceneNode)
{
    UViewport* Viewport = SceneNode->Viewport;
    const INT Slot = FindSlot(Viewports, Viewport);
    DiscardFinishedQueries(*this, Viewport, Slot);
    FRenderInterface* RI = Viewport->RI;
    RI->PushState(0x8000000e);

    UStaticMesh* Cube = GetQueryMesh(*this);
    FVertexStream* Stream = &Cube->VertexStream;
    RI->SetVertexStreams(VS_FixedFunction, &Stream, 1);
    RI->SetIndexBuffer(&Cube->IndexBuffer, 0);
    RI->SetStencilOp(8, 1, 0xff, 1, 1, 1, 0xff);

    if (!GQueryShader)
    {
        GQueryShader = static_cast<UShader*>(UObject::StaticConstructObject(UShader::StaticClass()));
        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GQueryShader));
        GQueryShader->Wireframe = 1;
    }
    if (!GQueryMaterial)
    {
        GQueryMaterial = static_cast<UFinalBlend*>(UObject::StaticConstructObject(UFinalBlend::StaticClass()));
        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GQueryMaterial));
        GQueryMaterial->Material = GQueryShader;
        GQueryMaterial->AlphaTest = 1;
        GQueryMaterial->ZTest = 1;
        GQueryMaterial->ZWrite = 0;
        GQueryMaterial->FrameBufferBlending = 0;
    }

    const INT Mode = SceneNode->CanUseHardwareOcclusion() ? Cast<UClient>(Viewport->GetOuter())->HWCull : 0;
    const UBOOL bWrite = Mode == 2;
    if (GQueryMaterial->AlphaWriteEnable != bWrite)
    {
        GQueryMaterial->AlphaWriteEnable = bWrite;
        GQueryMaterial->ColorWriteEnable = bWrite;
        GQueryMaterial->MaterialCacheFlags = 0x40000000;
    }
    RI->SetMaterial(GQueryMaterial, nullptr, nullptr, nullptr);

    const FStaticMeshSection& CubeSection = Cube->Sections[0];
    TArray<FOcclusionQuery*> ProjectorQueries;
    for (FOcclusionQuery* Query = Pending[Slot]; Query; Query = Query->Next)
    {
        if (Query->Projector)
        {
            ProjectorQueries.AddItem(Query);
            continue;
        }
        if (Query->Index <= 0x1000 || !Query->Actor)
            continue;
        const FBox& Box = Query->Actor->BoundingBox;
        const FVector Extent = (Box.Max - Box.Min) * 0.5f;
        const FVector Center = Box.GetCenter();
        if (RI->BeginOcclusionQuery())
        {
            RI->SetTransform(TT_LocalToWorld, FScaleMatrix(Extent) * FTranslationMatrix(Center));
            RI->DrawPrimitive(CubeSection.IsStrip ? PT_TriangleStrip : PT_TriangleList, CubeSection.FirstIndex, CubeSection.NumPrimitives,
                CubeSection.MinVertexIndex, CubeSection.MaxVertexIndex);
            const _WORD Index = static_cast<_WORD>(GNextQueryIndex);
            GNextQueryIndex = (GNextQueryIndex + 1) % 0x1000;
            Query->Index = Index;
            RI->EndOcclusionQuery(Index);
        }
    }

    RI->SetTransform(TT_LocalToWorld, FMatrix::Identity);
    RI->SetIndexBuffer(nullptr, 0);
    for (INT i = 0; i < ProjectorQueries.Num(); i++)
    {
        // 0x0016fbfc
        FOcclusionQuery* Query = ProjectorQueries[i];
        if (RI->BeginOcclusionQuery())
        {
            Query->Projector->DrawFrustum(RI);
            const _WORD Index = static_cast<_WORD>(GNextQueryIndex);
            GNextQueryIndex = (GNextQueryIndex + 1) % 0x1000;
            Query->Index = Index;
            RI->EndOcclusionQuery(Index);
        }
    }
    RI->PopState(0);
}

// 0x00461e14
static UProjectorMaterial* GProjectorInfoMaterial = nullptr;

UProjectorMaterial* FProjectorRenderInfo::GetMaterial(UMaterial* BaseMaterial)
{
    if (!GProjectorInfoMaterial)
    {
        GProjectorInfoMaterial = static_cast<UProjectorMaterial*>(UObject::StaticConstructObject(UProjectorMaterial::StaticClass()));
        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GProjectorInfoMaterial));
    }
    UProjectorMaterial* Out = GProjectorInfoMaterial;
    if (UShader* Shader = Cast<UShader>(BaseMaterial))
        Out->bTwoSided = Shader->TwoSided;
    else if (UFinalBlend* FinalBlend = Cast<UFinalBlend>(BaseMaterial))
        Out->bTwoSided = FinalBlend->TwoSided;
    else
        Out->bTwoSided = 0;
    Out->Gradient = static_cast<UBitmapMaterial*>(Unknown1C);
    Out->Projected = static_cast<UMaterial*>(Material);
    Out->BaseMaterial = BaseMaterial;
    Out->BaseMaterialBlending = MaterialBlending;
    Out->FrameBufferBlending = FrameBufferBlending;
    Out->Matrix = Matrix;
    Out->GradientMatrix = GradientMatrix;
    Out->bProjected = Flags & 1;
    Out->bProjectOnUnlit = (Flags >> 1) & 1;
    Out->bGradient = (Flags >> 2) & 1;
    Out->bProjectOnAlpha = (Flags >> 3) & 1;
    Out->bProjectOnBackfaces = (Flags >> 4) & 1;
    Out->bStaticProjector = 0;
    return Out;
}

// 0x0016fcbd. reads back the viewport's queries from the last frame.
void FOcclusionTracker::Flush(FSceneNode* SceneNode)
{
    UViewport* Viewport = SceneNode->Viewport;
    const INT Slot = FindSlot(Viewports, Viewport);
    DiscardFinishedQueries(*this, Viewport, Slot);
    FOcclusionQuery* Query = Pending[Slot];
    Pending[Slot] = nullptr;
    while (Query)
    {
        FOcclusionQuery* Next = Query->Next;
        DWORD Pixels = 1;
        const UBOOL bFinished = Viewport->RI->GetOcclusionQueryResults(Query->Index, Pixels);
        if (Query->Actor)
        {
            FActorRenderData* Data = Query->Actor;
            SetMaskBit(Data->VisibleMask, FindSlot(Data->Viewports, Viewport), Pixels != 0);
            Data->Queries[FindSlot(Data->Viewports, Viewport)] = nullptr;
            Query->Actor = nullptr;
        }
        else if (Query->Projector)
        {
            FProjectorRenderInfo* Info = Query->Projector;
            SetMaskBit(Info->VisibleMask, FindSlot(Info->Viewports, Viewport), Pixels != 0);
            Info->Queries[FindSlot(Info->Viewports, Viewport)] = nullptr;
            Query->Projector = nullptr;
        }
        if (bFinished)
        {
            Query->Next = GFreeQueries;
            GFreeQueries = Query;
        }
        else
        {
            Query->Next = Issued[Slot];
            Issued[Slot] = Query;
        }
        Query = Next;
    }
}

namespace
{
    // 0x004ab3fc: stamps the lights already considered for the current actor
    INT GLightTag = 0;

    // what an actor remembers about a light between frames. 0x34 bytes on the xbox.
    struct FActorLightState
    {
        AActor* Actor;          // 0x00
        INT     ActorIndex;     // 0x04
        UClass* ActorClass;     // 0x08
        DOUBLE  NextTraceTime;  // 0x0c
        UBOOL   bInRange;       // 0x14
        UBOOL   bFading;        // 0x18
        UBOOL   bVisible;       // 0x1c
        UBOOL   bWasVisible;    // 0x20
        FVector LastPosition;   // 0x24
        FLOAT   FadeDistance;   // 0x30
    };

    // the cached light states of one actor. 0x684 bytes on the xbox.
    struct FActorLightCache
    {
        enum { MaxLights = 32 };

        FActorLightState States[MaxLights];
        INT              Num;  // 0x680
    };

    // 0x0016ff99. how much a light matters to a sphere; 0 means not at all.
    void UpdateLightPriority(const FSphere& Sphere, FDynamicLight* Light)
    {
        AActor* Actor = Light->Actor;
        if (Actor->LightEffect == 19 || Actor->bLightPriorityOverride)
        {
            Light->Priority = 0x7ffffffe;
            return;
        }
        const FVector Center(Sphere.X, Sphere.Y, Sphere.Z);
        const FLOAT Reach = Light->Radius + Sphere.W;
        const FVector Delta = Center - Light->Position;
        const FLOAT DistanceSquared = Delta | Delta;
        const INT Falloff = appRound((1.f - DistanceSquared / (Reach * Reach)) * Actor->LightBrightness * 1024.f);
        if (!Actor->LightCone)
        {
            Light->Priority = Falloff;
            return;
        }
        if (DistanceSquared < Sphere.W * Sphere.W)
        {
            Light->Priority = static_cast<INT>(Actor->LightBrightness * 1024.f);
            return;
        }
        const FLOAT Scale = DistanceSquared != 0.f ? 1.f / appSqrt(DistanceSquared) : 1.f;
        const FLOAT Dot = (Light->Direction | Delta) * Scale;
        const FLOAT Cone = 1.f - Actor->LightCone * 0.00390625f;
        if (Dot <= 0.f || Dot <= Cone * Cone)
        {
            const FLOAT Spread = (Sphere.W / appSqrt(DistanceSquared) + Dot) * 1.4f;
            if (!(Spread > 0.f) || !(Spread > Cone * Cone))
            {
                Light->Priority = 0;
                return;
            }
        }
        Light->Priority = Falloff;
    }

    // 0x00171385. fades the actor's lights in and out as they become visible; returns up to four lights on it.
    TMemLink<FDynamicLight*>* BuildActorLighting(FLevelSceneNode* SceneNode, FActorRenderData* Data, const FSphere& Sphere, FDynamicLight** Lights, INT NumLights)
    {
        FPortZone PortZone(PZ_ActorLighting);
        AActor* DataActor = Data->Actor;
        const INT ActorIndex = DataActor ? DataActor->GetIndex() : 0;
        const QWORD CacheId = static_cast<QWORD>(ActorIndex) * 0x100 + 0x30;
        FMemCache::FCacheItem* Item = nullptr;
        auto* Cache = reinterpret_cast<FActorLightCache*>(GCache.Get(CacheId, Item));
        if (!Cache)
        {
            Cache = reinterpret_cast<FActorLightCache*>(GCache.Create(CacheId, Item, sizeof(FActorLightCache)));
            Cache->Num = 0;
            Data->Unknown114 = -1;
        }

        const FVector Center(Sphere.X, Sphere.Y, Sphere.Z);
        TMemLink<FDynamicLight*>* Result = nullptr;
        INT NumResult = 0;

        // pc (engine 0x104d6b10): the lights are worked out on every call. the xbox kept the frame's result in
        // Unknown118 and returned it again when the actor was drawn twice in a frame.
        const UBOOL bFirstUpdate = Data->Unknown114 == 0;

        INT NumKept = 0;
        for (INT i = 0; i < Cache->Num; i++)
        {
            FActorLightState& State = Cache->States[i];
            AActor* Actor = State.Actor;
            if (!Actor || Actor != GObjObjects[State.ActorIndex] || State.ActorClass != Actor->GetClass() || Actor->bDeleteMe)
                continue;
            FDynamicLight* Light = GetLightData(Actor);
            if (!Light)
                continue;
            UpdateLightPriority(Sphere, Light);
            if (Light->Priority <= 0)
                continue;
            if (NumKept != i)
                Cache->States[NumKept] = State;
            Cache->States[NumKept].bInRange = bFirstUpdate && Light->Actor->bStatic;
            NumKept++;
        }
        Cache->Num = NumKept;
        Sort(Cache->States, Cache->Num, [](const FActorLightState& A, const FActorLightState& B)
        {
            return GetLightData(B.Actor)->Priority - GetLightData(A.Actor)->Priority;
        });

        for (INT i = 0; i < NumLights; i++)
            UpdateLightPriority(Sphere, Lights[i]);
        if (NumLights)
            Sort(Lights, NumLights, [](FDynamicLight* A, FDynamicLight* B) { return B->Priority - A->Priority; });

        for (INT i = 0; i < NumLights; i++)
        {
            FDynamicLight* Light = Lights[i];
            INT Slot = INDEX_NONE;
            for (INT j = 0; j < Cache->Num && Slot == INDEX_NONE; j++)
                if (Cache->States[j].Actor == Light->Actor)
                    Slot = j;
            if (Slot != INDEX_NONE)
            {
                Cache->States[Slot].bInRange = 1;
                continue;
            }
            if (Light->Priority <= 0)
                continue;
            if (Cache->Num < FActorLightCache::MaxLights)
                Slot = Cache->Num++;
            else
            {
                INT Lowest = Light->Priority;
                for (INT j = 0; j < Cache->Num; j++)
                {
                    FDynamicLight* Other = GetLightData(Cache->States[j].Actor);
                    if ((!Other->Actor->bStatic || Light->Actor->bStatic) && Other->Priority < Lowest)
                    {
                        Slot = j;
                        Lowest = Other->Priority;
                    }
                }
            }
            if (Slot == INDEX_NONE)
                continue;
            FActorLightState& State = Cache->States[Slot];
            State.Actor = Light->Actor;
            State.ActorIndex = Light->Actor->GetIndex();
            State.ActorClass = Light->Actor->GetClass();
            State.NextTraceTime = 0.0;
            State.bVisible = 0;
            State.bWasVisible = 0;
            State.bFading = 0;
            State.bInRange = 1;
        }

        UViewport* Viewport = SceneNode->Viewport;
        const FLOAT Radius = Sphere.W;
        for (INT i = 0; i < Cache->Num; i++)
        {
            FActorLightState& State = Cache->States[i];
            FDynamicLight* Light = GetLightData(State.Actor);
            if (State.NextTraceTime > Viewport->LockTime)
                continue;
            State.bWasVisible = State.bVisible;
            if (!State.bInRange)
                State.bVisible = 0;
            else if (!DataActor->bLightingVisibility || !State.Actor->bStatic)
                State.bVisible = 1;
            else
            {
                const FVector LightPosition = State.Actor->LightEffect == 19 ? Center - Light->Direction * 65536.f : Light->Position;
                FVector ToLight = LightPosition - Center;
                const FLOAT DistanceSquared = ToLight | ToLight;
                FLOAT Distance = 0.f;
                if (DistanceSquared != 0.f)
                {
                    Distance = appSqrt(DistanceSquared);
                    ToLight = ToLight * (1.f / Distance);
                }
                if (Sphere.W <= Distance)
                {
                    FCheckResult Hit;
                    State.bVisible = Viewport->Actor->XLevel->SingleLineCheck(Hit, DataActor, LightPosition, Center + ToLight * Sphere.W, 0x304, FVector(0.f, 0.f, 0.f));
                }
                else
                    State.bVisible = 1;
                if (State.bVisible != State.bWasVisible)
                {
                    State.LastPosition = Center;
                    if (State.NextTraceTime == 0.0)
                    {
                        State.bFading = 0;
                        Light->Alpha = State.bVisible ? 1.f : 0.f;
                    }
                    else
                    {
                        State.FadeDistance = State.bFading ? Radius - State.FadeDistance : 0.f;
                        State.bFading = 1;
                    }
                }
            }
            State.NextTraceTime = (appSRand() + 1.0) * 0.1f + Viewport->LockTime;
        }

        FLOAT TotalWeight = 0.f;
        FLOAT DistanceSum = 0.f;
        FVector DirectionSum(0.f, 0.f, 0.f);
        for (INT i = 0; i < Cache->Num; i++)
        {
            FActorLightState& State = Cache->States[i];
            FDynamicLight* Light = GetLightData(State.Actor);
            State.Actor->bLightObstructed = 0;
            UBOOL bFadeOut = 0;
            if (!State.bVisible && State.bInRange && State.Actor->ShadowAmbient)
            {
                State.Actor->bLightObstructed = 1;
                bFadeOut = 1;
            }
            if (!State.bVisible && !State.bWasVisible && !bFadeOut && !State.bFading)
                continue;

            FLOAT Alpha;
            if (State.bFading)
            {
                const FVector Moved = State.LastPosition - Center;
                State.LastPosition = Center;
                State.FadeDistance += appSqrt(Moved | Moved);
                if (State.FadeDistance <= Radius)
                    Alpha = State.FadeDistance / Radius;
                else
                {
                    State.bFading = 0;
                    Alpha = 1.f;
                }
                if (!State.bVisible)
                    Alpha = 1.f - Alpha;
            }
            else
                Alpha = State.bVisible ? 1.f : 0.f;

            if (State.Actor->bLightObstructed && State.bFading)
                State.Actor->bLightObstructed = 0;
            Light->Alpha = Alpha;
            if (Alpha <= 0.f && !State.bFading && !bFadeOut)
                continue;

            if (NumResult < 4)
            {
                PushLink(Result, Light);
                NumResult++;
            }

            FVector Direction;
            FLOAT Distance;
            FLOAT Weight = 1.f;
            if (State.Actor->LightEffect == 19)
            {
                Direction = -Light->Direction;
                Distance = 100.f;
            }
            else
            {
                Direction = Light->Position - Center;
                const FLOAT DistanceSquared = Direction | Direction;
                Distance = 0.f;
                if (DistanceSquared != 0.f)
                {
                    Distance = appSqrt(DistanceSquared);
                    Direction = Direction * (1.f / Distance);
                }
                if (Light->Radius < Distance)
                    Weight = 0.f;
                else
                {
                    Weight = Clamp(1.f - (Distance - Light->InnerRadius) / (Light->Radius - Light->InnerRadius), 0.f, 1.f) * 2.f;
                }
                if (Weight <= 0.f)
                    continue;
            }
            Weight = State.Actor->LightBrightness * Light->Alpha * Weight;
            if (TotalWeight == 0.f && Weight == 0.f)
                Weight = 1e-05f;
            TotalWeight += Weight;
            DistanceSum += Distance * Weight;
            DirectionSum = DirectionSum + Direction * Weight;
        }

        if (NumResult > 0 && TotalWeight > 0.f)
        {
            const FLOAT LengthSquared = DirectionSum | DirectionSum;
            FLOAT Concentration = (1.f / TotalWeight) * appSqrt(LengthSquared);
            if (Concentration < 0.f)
                Concentration = 0.f;
            else if (Concentration >= 1.f)
                Concentration = 1.f;
            const FLOAT AverageDistance = (1.f / TotalWeight) * DistanceSum;
            Data->Unknown0EC[6] = Concentration;
            if (LengthSquared != 0.f)
                DirectionSum = DirectionSum * (1.f / appSqrt(LengthSquared));
            Data->Unknown0EC[0] = DirectionSum.X * AverageDistance;
            Data->Unknown0EC[1] = DirectionSum.Y * AverageDistance;
            Data->Unknown0EC[2] = DirectionSum.Z * AverageDistance;
            Data->Unknown0EC[3] = DirectionSum.X;
            Data->Unknown0EC[4] = DirectionSum.Y;
            Data->Unknown0EC[5] = DirectionSum.Z;
        }

        Item->Unlock();
        return Result;
    }

    struct FSortedTriangle
    {
        INT   Key;
        INT   Index[3];
    };

    // 0x0019ba1b
    int CompareSortedTriangles(const void* A, const void* B)
    {
        return static_cast<const FSortedTriangle*>(B)->Key - static_cast<const FSortedTriangle*>(A)->Key;
    }

    // 0x0019e494 and 0x0019e519, pc (engine 0x104c1300). the xbox ran a section's push buffer when it had one, the
    // second copy with the sorted pass flag; the pc's sections have no push buffer and always draw their primitives.
    void DrawStaticMeshSection(UStaticMesh* Mesh, INT iSection, UMaterial* Material, FRenderInterface* RI)
    {
        const FStaticMeshSection& Section = Mesh->Sections[iSection];
        if (!Section.NumPrimitives)
            return;
        RI->SetMaterial(Material, nullptr, nullptr, nullptr);
        RI->DrawPrimitive(Section.IsStrip ? PT_TriangleStrip : PT_TriangleList, Section.FirstIndex, Section.NumPrimitives,
            Section.MinVertexIndex, Section.MaxVertexIndex);
    }

    // 0x0019e59f, vtable 0x003df9c8. one section's triangles, back to front from a local space view point.
    class FStaticMeshSectionSortedIndices : public FIndexBuffer
    {
    public:
        FStaticMeshSectionSortedIndices(UStaticMesh* InMesh, INT InSection, const FVector& InView, _WORD InBaseVertex, UBOOL bInFlip)
            : Mesh(InMesh), iSection(InSection), View(InView), BaseVertex(InBaseVertex), bFlip(bInFlip)
        {
            CacheId = 0;
            Revision = 1;
        }

        // 0x0019e5e4
        INT GetSize() override { return Mesh->Sections[iSection].NumTriangles * 3 * sizeof(_WORD); }
        INT GetIndexSize() override { return sizeof(_WORD); }

        // 0x0019e5fb
        void GetContents(void* Data) override
        {
            const FStaticMeshSection& Section = Mesh->Sections[iSection];
            const _WORD* In = &Mesh->IndexBuffer.Indices[Section.FirstIndex];
            FMemMark Mark(GMem);
            auto* Triangles = reinterpret_cast<FSortedTriangle*>(GMem.PushBytes(Section.NumTriangles * sizeof(FSortedTriangle), 16));
            const auto DistanceKey = [&](INT iVertex)
            {
                const FVector Delta = Mesh->VertexStream.Vertices[iVertex].Position - View;
                return appRound(Delta | Delta);
            };
            for (INT t = 0; t < Section.NumTriangles; t++, In += 3)
            {
                FSortedTriangle& Triangle = Triangles[t];
                Triangle.Index[0] = In[0];
                Triangle.Index[1] = In[1];
                Triangle.Index[2] = In[2];
                Triangle.Key = Max(Max(DistanceKey(In[2]), DistanceKey(In[1])), DistanceKey(In[0]));
            }
            // 0x0019e85f. pc (engine 0x104c1540): the engine's sort (0x104c1850), not qsort
            Sort(Triangles, Section.NumTriangles, [](const FSortedTriangle& A, const FSortedTriangle& B) { return CompareSortedTriangles(&A, &B); });
            _WORD* Out = static_cast<_WORD*>(Data);
            const _WORD Offset = static_cast<_WORD>(BaseVertex - Section.MinVertexIndex);
            for (INT t = 0; t < Section.NumTriangles; t++, Out += 3)
            {
                const FSortedTriangle& Triangle = Triangles[t];
                Out[0] = static_cast<_WORD>(Triangle.Index[bFlip ? 2 : 0] + Offset);
                Out[1] = static_cast<_WORD>(Triangle.Index[1] + Offset);
                Out[2] = static_cast<_WORD>(Triangle.Index[bFlip ? 0 : 2] + Offset);
            }
            Mark.Pop();
        }

    private:
        UStaticMesh* Mesh;
        INT          iSection;
        FVector      View;
        _WORD        BaseVertex;
        UBOOL        bFlip;
    };

    // 0x00461e18, one material per frame buffer blending mode
    UProjectorMultiMaterial* GProjectorMultiMaterials[5];

    // 0x0007a7c9. the pool for a blending mode; mode 4 shares mode 1's.
    UProjectorMultiMaterial* GetProjectorMultiMaterial(INT Blending)
    {
        if (!GProjectorMultiMaterials[0])
        {
            for (INT i = 0; i < 5; i++)
            {
                GProjectorMultiMaterials[i] = static_cast<UProjectorMultiMaterial*>(UObject::StaticConstructObject(UProjectorMultiMaterial::StaticClass()));
                GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GProjectorMultiMaterials[i]));
            }
            for (INT i = 0; i < 5; i++)
                GProjectorMultiMaterials[i]->FrameBufferBlending = static_cast<BYTE>(i);
        }
        return GProjectorMultiMaterials[Blending == 4 ? 1 : Blending];
    }

    // 0x0007a850
    void ResetProjectorMultiMaterials(UMaterial* BaseMaterial)
    {
        for (INT i = 0; i < 5; i++)
        {
            UProjectorMultiMaterial* Pool = GetProjectorMultiMaterial(i);
            Pool->BaseMaterial = BaseMaterial;
            Pool->RenderEntries.Empty();
            Pool->RemainingEntries = 0;
        }
    }

    // 0x0007a87d
    void AddProjectorMultiMaterialEntry(FProjectorRenderInfo* Info)
    {
        UProjectorMultiMaterial* Pool = GetProjectorMultiMaterial(Info->FrameBufferBlending ? Info->FrameBufferBlending : 1);
        FProjectorRenderEntry& Entry = Pool->RenderEntries[Pool->RenderEntries.AddZeroed(1)];
        Entry.ProjectedTexture = static_cast<UMaterial*>(Info->Material);
        Entry.Matrix = Info->Matrix;
        Entry.Direction = FVector(Info->FrustumPlanes[0].X, Info->FrustumPlanes[0].Y, Info->FrustumPlanes[0].Z);
        Entry.bProjectOnBackfaces = Info->Projector->bProjectOnBackfaces;
        Entry.InvMaxTraceDist = 1.f / static_cast<FLOAT>(Info->Projector->MaxTraceDistance);
        Entry.Origin = Info->Projector->Location;
        Pool->RemainingEntries++;
    }

    UBOOL ProjectorInfoExpired(FProjectorRenderInfo* Info, FLOAT TimeSeconds)
    {
        if (Info->Expires == 0.0)
            return 0;
        UClient* Client = UTexture::__Client;
        if (!Client->Decals || !Client->Projectors || !Client->Engine->GRenDev->Unknown4C)
            return 1;
        return Info->Expires <= TimeSeconds || (Info->Unknown8 != 0.0 && TimeSeconds - Info->Unknown8 > 1.0);
    }

    UMaterial* StaticMeshSkin(AActor* Actor, UStaticMesh* Mesh, INT iSection)
    {
        UMaterial* Skin = Actor->GetSkin(iSection);
        if (!Skin)
            Skin = Mesh->Materials[iSection].Material;
        if (!Skin)
            Skin = static_cast<UMaterial*>(UMaterial::StaticClass()->GetDefaultObject())->DefaultMaterial;
        return Skin;
    }

    // a bitmap, or a chain of modifiers ending in one
    UBOOL IsBitmapProjection(UObject* Material)
    {
        if (Cast<UBitmapMaterial>(Material))
            return 1;
        UBitmapMaterial* Bitmap = nullptr;
        for (UModifier* Modifier = Cast<UModifier>(Material); Modifier; Modifier = Cast<UModifier>(Modifier->Material))
            Bitmap = Cast<UBitmapMaterial>(Modifier->Material);
        return Bitmap != nullptr;
    }

    UBOOL SortsNearView(FActorRenderData* Data, FLevelSceneNode* SceneNode, UMaterial* Material)
    {
        if (!Material->RequiresSorting())
            return 0;
        const FVector Delta = FVector(Data->BoundingSphere.X, Data->BoundingSphere.Y, Data->BoundingSphere.Z) - SceneNode->ViewOrigin;
        return (Delta | Delta) < 67108864.f;
    }

    void ApproachValue(FLOAT& Value, FLOAT Target, FLOAT Step)
    {
        if (Value < Target)
            Value = Min(Value + Step, Target);
        else if (Value > Target)
            Value = Max(Value - Step, Target);
    }

    // 0x0019ee6c. updates a squad marker's look; 0 hides the actor, 2 means the lighting is already set.
    INT SetupMarkerDraw(FActorRenderData* Data, FLevelSceneNode* SceneNode, FRenderInterface* RI)
    {
        // 0x004db4ec
        static UHardwareShader* Hologram = nullptr;
        AActor* Actor = Data->Actor;
        ASquadMarker* Marker = Cast<ASquadMarker>(Actor);
        AMarkerIconActor* Icon = Cast<AMarkerIconActor>(Actor);
        AActor* Tracked = (!Icon || (Marker && Marker->AlwaysVisible)) ? Actor : nullptr;
        if (!Marker)
        {
            Marker = Cast<ASquadMarker>(Actor->SquadMarker);
            if (!Marker)
                return 1;
        }

        INT Mode = 0;
        UBOOL bTargeted = 0;
        if (APlayerController* PC = Cast<APlayerController>(SceneNode->Viewport->Actor))
        {
            bTargeted = PC->TargetMarker == Marker && (PC->TargetType == 4 || PC->TargetType == 5);
            if (PC->myHUD && Tracked)
            {
                INT i = 0;
                while (i < 4 && PC->myHUD->Markers[i] && PC->myHUD->Markers[i] != Tracked)
                    i++;
                if (i < 4 && !PC->myHUD->Markers[i])
                    PC->myHUD->Markers[i] = Tracked;
            }
        }
        if (bTargeted || Marker->bSetupPhase)
            Mode = 3;
        else if (GCubemapManager)
        {
            if (Marker->AlwaysVisible)
                Mode = 1;
            else
            {
                if (!Tracked)
                    Tracked = Marker->Anchor ? Marker->Anchor : Marker;
                FVector Delta = Tracked->Location - GCubemapManager->ViewLocation;
                const FLOAT DistanceSquared = Delta | Delta;
                FLOAT Distance = 0.f;
                if (DistanceSquared != 0.f)
                {
                    Distance = appSqrt(DistanceSquared);
                    Delta = Delta * (1.f / Distance);
                }
                if (Distance < Marker->TargetingDistance)
                {
                    const FVector Forward = (GMath.UnitCoords / GCubemapManager->ViewRotation).XAxis;
                    const FLOAT Cosine = Forward | Delta;
                    if (Cosine > 0.f && acosf(Cosine) <= atan2f(Marker->TargetingRadius / Distance, 1.f))
                        Mode = 2;
                }
            }
        }

        if (!Icon)
        {
            if (Mode != 1 && Mode != 3)
                return 1;
            RI->EnableLighting(1, 1, 0, nullptr, SceneNode->Viewport->Actor->RendMap == 7, Data->BoundingSphere, 0);
            // a pulse that rises and falls every second
            const DWORD Tick = static_cast<DWORD>(static_cast<INT>(Actor->Level->TimeSeconds * 2000.f)) % 2000;
            FLOAT Pulse = static_cast<FLOAT>(Tick) * 0.001f;
            if (Pulse > 1.f)
                Pulse = 2.f - Pulse;
            Pulse = Pulse * 0.2f + 0.4f;
            const FColor Base = Marker->CurrentColor;
            const FLOAT Grey = PaletteBrightness(Base) * 255.f * 0.7f;
            const BYTE B = static_cast<BYTE>(static_cast<INT>(Base.B * 0.3f + Grey));
            const BYTE G = static_cast<BYTE>(static_cast<INT>(Base.G * 0.3f + Grey));
            const BYTE R = static_cast<BYTE>(static_cast<INT>(Base.R * 0.3f + Grey));
            RI->SetAmbientLight(FColor(static_cast<BYTE>(static_cast<INT>(B * Pulse)), static_cast<BYTE>(static_cast<INT>(G * Pulse)),
                static_cast<BYTE>(static_cast<INT>(R * Pulse)), Base.A));
            return 2;
        }

        if (!Hologram)
        {
            Hologram = Cast<UHardwareShader>(UObject::StaticLoadObject(UHardwareShader::StaticClass(), nullptr, TEXT("Hologram.DynamicHologram"), TEXT("HardwareShaders"), 0x2002, nullptr));
            GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&Hologram));
            if (!Hologram)
                return 1;
        }
        Hologram->PSConstants[1].Value.X = Icon->CurrentColor.R / 255.f;
        Hologram->PSConstants[1].Value.Y = Icon->CurrentColor.G / 255.f;
        Hologram->PSConstants[1].Value.Z = Icon->CurrentColor.B / 255.f;

        FLOAT TargetAlpha = 1.f;
        FLOAT TargetMorph = 1.f;
        if (Mode == 0)
        {
            Icon->CurrentAlpha = 0.f;
            TargetAlpha = 0.f;
            TargetMorph = 0.f;
        }
        else if (Mode == 2)
            TargetAlpha = Max(Icon->CurrentColor.A / 255.f, 0.3f);
        const FLOAT Step = GUnknown462114 * 0.7f;
        ApproachValue(Icon->CurrentAlpha, TargetAlpha, Step);
        ApproachValue(Icon->CurrentMorph, TargetMorph, Step);

        if (Icon->CurrentAlpha <= 0.f)
        {
            Icon->bHidden = 1;
            Icon->CurrentMorph = 0.f;
            return 0;
        }
        Hologram->PSConstants[1].Value.W = Icon->CurrentAlpha;
        FLOAT Remainder = 1.f;
        if (Icon->CurrentMorph > 0.4f)
        {
            Hologram->VSConstants[27].Value.X = 15.f;
            Hologram->VSConstants[27].Value.Y = 100.f;
            Hologram->VSConstants[29].Value.X = 0.f;
            Hologram->VSConstants[28].Value.X = (Icon->CurrentMorph - 0.4f) * 1.6666666f;
            Remainder = 1.f - Hologram->VSConstants[28].Value.X;
        }
        else
        {
            Hologram->VSConstants[27].Value.X = Icon->CurrentMorph * 0.f + 15.f;
            Hologram->VSConstants[27].Value.Y = Icon->CurrentMorph * 250.f;
            Hologram->VSConstants[29].Value.X = Icon->CurrentMorph * 0.f;
            Hologram->VSConstants[28].Value.X = 0.f;
        }
        Hologram->VSConstants[28].Value.Y = Remainder;
        const FLOAT Scale = Icon->CurrentMorph * 300.f;
        Hologram->VSConstants[31].Value.X = Scale;
        Hologram->VSConstants[30].Value.Y = 0.f;
        Hologram->VSConstants[18].Value.X = Scale - 15.f;
        Hologram->VSConstants[18].Value.Y = Scale;
        return 1;
    }

    // the part of a light that becomes ambient on this actor, taken out of the light when it still casts
    void AddLightShadowAmbient(FDynamicLight* Light, const FVector& Location, FColor& Ambient, FPlane& SavedColor, UBOOL& bRestore)
    {
        AActor* LightActor = Light->Actor;
        const FVector Delta = LightActor->Location - Location;
        FColor Shadow;
        if (LightActor->LightEffect == 13 || LightActor->LightEffect == 20)
        {
            const FLOAT Intensity = Light->SampleIntensity(Location, Delta, 1);
            Shadow = FColor(FPlane(Intensity * Light->Color.X * 0.5f, Light->Color.Y * Intensity * 0.5f,
                Light->Color.Z * Intensity * 0.5f, Light->Color.W * Intensity * 0.5f));
        }
        else
        {
            const FLOAT Distance = appSqrt(Delta | Delta);
            FLOAT Falloff = 0.f;
            if (Distance <= LightActor->LightRadius)
            {
                const FLOAT Inner = static_cast<FLOAT>(LightActor->LightRadiusInner);
                Falloff = Clamp(1.f - (Distance - Inner) / (LightActor->LightRadius - Inner), 0.f, 1.f) * 2.f;
            }
            const FLOAT Amount = LightActor->ShadowAmbient / 255.f;
            Shadow = FColor(FPlane(Amount * Light->Color.X * Falloff * 0.5f, Falloff * Light->Color.Y * Amount * 0.5f,
                Falloff * Light->Color.Z * Amount * 0.5f, Falloff * Light->Color.W * Amount * 0.5f));
        }

        // 0x00042244, adds with each channel saturating
        Ambient.B = static_cast<BYTE>(Min<INT>(Ambient.B + Shadow.B, 255));
        Ambient.G = static_cast<BYTE>(Min<INT>(Ambient.G + Shadow.G, 255));
        Ambient.R = static_cast<BYTE>(Min<INT>(Ambient.R + Shadow.R, 255));
        Ambient.A = static_cast<BYTE>(Min<INT>(Ambient.A + Shadow.A, 255));

        if (!LightActor->bLightObstructed)
        {
            SavedColor = Light->Color;
            bRestore = 1;
            Light->Color.X = Max(Light->Color.X - Shadow.R / 255.f, 0.f);
            Light->Color.Y = Max(Light->Color.Y - Shadow.G / 255.f, 0.f);
            Light->Color.Z = Max(Light->Color.Z - Shadow.B / 255.f, 0.f);
        }
    }

    // the light loop of 0x0019fe7c. static lights are skipped when a static mesh instance has them baked in.
    void SetStaticMeshLights(FActorRenderData* Data, TMemLink<FDynamicLight*>* Lighting, FRenderInterface* RI,
        UStaticMeshInstance* Instance, UBOOL bHardwareShader, FColor& Ambient)
    {
        AActor* Actor = Data->Actor;
        const FVector Location = Actor->Location;
        INT iLight = 0;
        for (TMemLink<FDynamicLight*>* Link = Lighting; Link; Link = Link->Next)
        {
            FDynamicLight* Light = Link->Value;
            if (Instance && !Light->Dynamic && !Light->Changed && !bHardwareShader)
                continue;

            AActor* LightActor = Light->Actor;
            UBOOL bRestore = 0;
            FPlane SavedColor;
            if (LightActor->ShadowAmbient)
                AddLightShadowAmbient(Light, Location, Ambient, SavedColor, bRestore);

            if (!LightActor->bLightObstructed)
            {
                UBOOL bShaderLight = 0;
                if (Actor->DrawType == 8)
                {
                    AMover* Mover = Cast<AMover>(Actor);
                    const UBOOL bMoved = (!Mover || Mover->bDynamicLightMover) && (!Actor->bStatic || Actor->bLightChanged || Actor->bDontBatch);
                    bShaderLight = !bMoved && !Light->Changed && !Light->Dynamic;
                }
                if (bShaderLight)
                    RI->SetShaderLight(iLight, Light, 1.f);
                else
                    RI->SetLight(iLight, Light, 1.f);
                iLight++;
            }

            if (bRestore)
                Light->Color = SavedColor;
        }
    }

    void DrawBatchedStaticMesh(FActorRenderData* Data, FLevelSceneNode* SceneNode, TMemLink<FProjectorRenderInfo*>* Projectors, FRenderInterface* RI)
    {
        AActor* Actor = Data->Actor;
        UStaticMesh* Mesh = Actor->StaticMesh;
        UViewport* Viewport = SceneNode->Viewport;
        const DWORD ShowFlags = Viewport->Actor->ShowFlags;
        RI->SetCullMode(CM_CW);
        for (INT Pass = 0; Pass < 2; Pass++)
        {
            for (INT iSection = 0; iSection < Mesh->Sections.Num(); iSection++)
            {
                const FBatchReference& Reference = Actor->StaticSectionBatches[iSection];
                if (Reference.ElementIndex == INDEX_NONE)
                    continue;
                FStaticMeshBatch& Batch = SceneNode->Level->StaticMeshBatches[Reference.BatchIndex];
                UMaterial* Skin = StaticMeshSkin(Actor, Mesh, iSection);
                const UBOOL bSort = SortsNearView(Data, SceneNode, Skin);
                RI->SetMaterial(Skin, nullptr, nullptr, nullptr);
                FVertexStream* Stream = &Batch.Vertices;
                const UBOOL bReport = !Viewport->Unknown18C && Cast<UClient>(Viewport->GetOuter())->ReportDynamicUploads;
                const INT Uploaded = RI->SetVertexStreams(VS_FixedFunction, &Stream, 1);
                if (Uploaded && bReport)
                    GLog->Logf(TEXT("Uploading Batched StaticMesh: Actor=[%s] StaticMesh=[%s], Size=[%i]"), Actor->GetPathName(), Mesh->GetPathName(), Uploaded);

                const FStaticMeshBatchElement& Element = Batch.Elements[Reference.ElementIndex];
                if (Element.NumTriangles <= 0)
                    continue;
                INT FirstIndex;
                if (Pass == 0)
                {
                    if (bSort)
                        continue;
                    RI->SetIndexBuffer(&Batch.Indices, 0);
                    FirstIndex = Element.FirstIndex;
                }
                else
                {
                    if (!bSort)
                        continue;
                    FStaticMeshSectionSortedIndices Sorted(Mesh, iSection, Data->WorldToLocal.TransformFVector(SceneNode->ViewOrigin),
                        Element.MinIndex, Data->Determinant < 0.f);
                    FirstIndex = RI->SetDynamicIndexBuffer(&Sorted, 0);
                }
                RI->DrawPrimitive(PT_TriangleList, FirstIndex, Element.NumTriangles, Element.MinIndex, Element.MaxIndex);

                const FLOAT TimeSeconds = Actor->Level->TimeSeconds;
                const FSphere NoSphere(FVector(0.f, 0.f, 0.f), 0.f);
                AActor* ProjectorBase = Actor->GetProjectorBase();
                if (ProjectorBase->Projectors.Num() && !ViewportIsWire(Viewport) && (ShowFlags & 0x20000000))
                {
                    RI->PushState(0x8000000e);
                    for (INT i = 0; i < ProjectorBase->Projectors.Num(); i++)
                    {
                        FProjectorRenderInfo* Info = ProjectorBase->Projectors[i];
                        if (ProjectorInfoExpired(Info, TimeSeconds))
                        {
                            if (--Info->ReferenceCount == 0)
                                delete Info;
                            ProjectorBase->Projectors.Remove(i);
                            i--;
                            continue;
                        }
                        Info->Unknown8 = TimeSeconds;
                        RI->EnableLighting(0, 0, 0, nullptr, 0, NoSphere, 0);
                        RI->SetMaterial(Info->GetMaterial(Skin), nullptr, nullptr, nullptr);
                        RI->DrawPrimitive(PT_TriangleList, FirstIndex, Element.NumTriangles, Element.MinIndex, Element.MaxIndex);
                    }
                    RI->PopState(0);
                }
                if (!ViewportIsWire(Viewport) && (ShowFlags & 0x20000000))
                {
                    RI->PushState(0x8000000e);
                    for (TMemLink<FProjectorRenderInfo*>* Link = Projectors; Link; Link = Link->Next)
                    {
                        FProjectorRenderInfo* Info = Link->Value;
                        if (ProjectorInfoExpired(Info, TimeSeconds))
                        {
                            if (--Info->ReferenceCount == 0)
                                delete Info;
                            continue;
                        }
                        Info->Unknown8 = TimeSeconds;
                        RI->EnableLighting(0, 0, 0, nullptr, 0, NoSphere, 0);
                        RI->SetMaterial(Info->GetMaterial(Skin), nullptr, nullptr, nullptr);
                        RI->DrawPrimitive(PT_TriangleList, FirstIndex, Element.NumTriangles, Element.MinIndex, Element.MaxIndex);
                    }
                    RI->PopState(0);
                }
            }
        }
    }

    void DrawUnbatchedStaticMesh(FActorRenderData* Data, FLevelSceneNode* SceneNode, TMemLink<FProjectorRenderInfo*>* Projectors, FRenderInterface* RI,
        UStaticMeshInstance* Instance, UBOOL bHardwareShader, UBOOL bTangents)
    {
        AActor* Actor = Data->Actor;
        UStaticMesh* Mesh = Actor->StaticMesh;
        UViewport* Viewport = SceneNode->Viewport;
        const DWORD ShowFlags = Viewport->Actor->ShowFlags;

        RI->SetTransform(TT_LocalToWorld, Data->LocalToWorld);
        BYTE UVMask = 0;
        for (INT i = 0; i < Mesh->Materials.Num(); i++)
            UVMask |= StaticMeshSkin(Actor, Mesh, i)->RequiredUVStreams();

        FVertexStream* Streams[16];
        INT NumStreams = 0;
        Streams[NumStreams++] = &Mesh->VertexStream;
        if (Mesh->LoadVertexColorInGame && !(bTangents && Instance))
            Streams[NumStreams++] = Mesh->UseVertexColor ? &Mesh->ColorStream : &Mesh->AlphaStream;
        if (Instance)
            Streams[NumStreams++] = &Instance->Unknown30;
        for (INT i = 0; i < Mesh->UVStreams.Num(); i++)
        {
            if (UVMask & static_cast<BYTE>(0xff << i))
                Streams[NumStreams++] = &Mesh->UVStreams[i];
        }
        if (bTangents)
        {
            if (Mesh->TangentStream.Tangents.Num() > 0)
                Streams[NumStreams++] = &Mesh->TangentStream;
            if (Instance && Instance->Unknown48.Colors.Num() > 0)
                Streams[NumStreams++] = &Instance->Unknown48;
        }

        const UBOOL bReport = !Viewport->Unknown18C && Cast<UClient>(Viewport->GetOuter())->ReportDynamicUploads;
        const INT Uploaded = RI->SetVertexStreams(static_cast<EVertexShader>(bHardwareShader != 0), Streams, NumStreams);
        if (Uploaded && bReport)
            GLog->Logf(TEXT("Uploading StaticMesh: Actor=[%s] StaticMesh=[%s], Size=[%i]"), Actor->GetPathName(), Mesh->GetPathName(), Uploaded);
        // pc (engine 0x104c3510): the mesh's own indices. our source left whatever index buffer was set last.
        RI->SetIndexBuffer(&Mesh->IndexBuffer, 0);

        // the skins, sorted skins, then each frame effect over the top
        UFrameFX* FrameFX = Viewport->Actor->FrameFX;
        const INT NumPasses = (FrameFX ? FrameFX->ActorShaderFX.Num() : 0) + 2;
        for (INT Pass = 0; Pass < NumPasses; Pass++)
        {
            for (INT iSection = 0; iSection < Mesh->Sections.Num(); iSection++)
            {
                UMaterial* Material;
                if (Pass < 2)
                {
                    if (FrameFX && !FrameFX->DrawRegularWorld)
                        continue;
                    Material = StaticMeshSkin(Actor, Mesh, iSection);
                }
                else
                    Material = FrameFX->ActorShaderFX[Pass - 2];
                const UBOOL bSort = SortsNearView(Data, SceneNode, Material);
                if (Pass == 0)
                {
                    if (!bSort)
                        DrawStaticMeshSection(Mesh, iSection, Material, RI);
                }
                else if (Pass == 1)
                {
                    if (bSort)
                        DrawStaticMeshSection(Mesh, iSection, Material, RI);
                }
                else
                    DrawStaticMeshSection(Mesh, iSection, Material, RI);
            }
        }

        const FLOAT TimeSeconds = Actor->Level->TimeSeconds;
        const FSphere NoSphere(FVector(0.f, 0.f, 0.f), 0.f);
        ResetProjectorMultiMaterials(nullptr);

        AActor* ProjectorBase = Actor->GetProjectorBase();
        if (ProjectorBase->Projectors.Num() && (ShowFlags & 0x20000000))
        {
            RI->PushState(0x8000000e);
            RI->EnableLighting(0, 0, 0, nullptr, 0, NoSphere, 0);
            for (INT i = 0; i < ProjectorBase->Projectors.Num(); i++)
            {
                FProjectorRenderInfo* Info = ProjectorBase->Projectors[i];
                if (ProjectorInfoExpired(Info, TimeSeconds))
                {
                    if (--Info->ReferenceCount == 0)
                        delete Info;
                    ProjectorBase->Projectors.Remove(i);
                    i--;
                    continue;
                }
                Info->Unknown8 = TimeSeconds;
                for (INT iSection = 0; iSection < Mesh->Sections.Num(); iSection++)
                {
                    if (!Mesh->Sections[iSection].NumPrimitives)
                        continue;
                    // the xbox builds the projector material here but draws with the bare projected texture
                    Info->GetMaterial(StaticMeshSkin(Actor, Mesh, iSection));
                    if (IsBitmapProjection(Info->Material) && Info->Projector)
                    {
                        if (iSection == 0)
                            AddProjectorMultiMaterialEntry(Info);
                    }
                    else
                        DrawStaticMeshSection(Mesh, iSection, static_cast<UMaterial*>(Info->Material), RI);
                }
            }
            RI->PopState(0);
        }

        if ((ShowFlags & 0x20000000) && Projectors)
        {
            RI->PushState(0x50000);
            RI->EnableLighting(0, 0, 0, nullptr, 0, NoSphere, 0);
            for (TMemLink<FProjectorRenderInfo*>* Link = Projectors; Link; Link = Link->Next)
            {
                FProjectorRenderInfo* Info = Link->Value;
                if (ProjectorInfoExpired(Info, TimeSeconds))
                {
                    if (--Info->ReferenceCount == 0)
                        delete Info;
                    continue;
                }
                Info->Unknown8 = TimeSeconds;
                for (INT iSection = 0; iSection < Mesh->Sections.Num(); iSection++)
                {
                    if (!Mesh->Sections[iSection].NumPrimitives)
                        continue;
                    if (IsBitmapProjection(Info->Material) && Info->Projector)
                    {
                        if (iSection == 0)
                            AddProjectorMultiMaterialEntry(Info);
                    }
                    else
                        DrawStaticMeshSection(Mesh, iSection, Info->GetMaterial(StaticMeshSkin(Actor, Mesh, iSection)), RI);
                }
            }
            for (INT iSection = 0; iSection < Mesh->Sections.Num(); iSection++)
            {
                if (!Mesh->Sections[iSection].NumPrimitives)
                    continue;
                for (INT Blending = 0; Blending < 5; Blending++)
                {
                    UProjectorMultiMaterial* Pool = GetProjectorMultiMaterial(Blending);
                    if (!Pool || Pool->RenderEntries.Num() <= 0)
                        continue;
                    // setting the material consumes entries, so draw until none are left
                    const INT Saved = Pool->RemainingEntries;
                    for (INT Remaining = Saved; Remaining; )
                    {
                        DrawStaticMeshSection(Mesh, iSection, Pool, RI);
                        if (Remaining == Pool->RemainingEntries)
                            break;
                        Remaining = Pool->RemainingEntries;
                    }
                    Pool->RemainingEntries = Saved;
                }
            }
            RI->PopState(0);
        }
    }

    // port: a batched static mesh drawn with its baked colours alone or with dynamic lights on top; logs each switch
    // with the lights behind it, at most once a second per mesh, to find meshes that flash bright
    void PortLogStaticLightSwitch(AActor* Actor, TMemLink<FDynamicLight*>* Lighting, const FSphere& Sphere, UBOOL bDynamic, UBOOL bInstance)
    {
        // a mesh not drawn here last frame came from the level's batches, drawn with its baked colours
        struct FSwitch { UBOOL bDynamic; DOUBLE LastLog; INT Count; QWORD LastFrame; };
        static TMap<AActor*, FSwitch> Last;
        FSwitch* Found = Last.Find(Actor);
        if (!Found)
        {
            FSwitch New = { 0, 0.0, 0, GFrameCounter };
            Found = &Last.Set(Actor, New);
        }
        else if (Found->LastFrame + 1 < GFrameCounter)
            Found->bDynamic = 0;
        Found->LastFrame = GFrameCounter;
        if (Found->bDynamic == bDynamic)
            return;
        Found->bDynamic = bDynamic;
        Found->Count++;
        const DOUBLE Now = appSeconds();
        if (Now - Found->LastLog < 1.0)
            return;
        FString Lights;
        for (TMemLink<FDynamicLight*>* Link = Lighting; Link; Link = Link->Next)
        {
            const FDynamicLight* L = Link->Value;
            const FLOAT Distance = (L->Position - FVector(Sphere.X, Sphere.Y, Sphere.Z)).Size();
            Lights += FString::Printf(TEXT(" [%s%s%s col %.2f %.2f %.2f a %.2f r %.0f in %.0f d %.0f effect %d type %d]"), L->Actor ? L->Actor->GetName() : TEXT("?"),
                L->Dynamic ? TEXT(" dyn") : TEXT(""), L->Changed ? TEXT(" chg") : TEXT(""), L->Color.X, L->Color.Y, L->Color.Z, L->Alpha,
                L->Radius, L->InnerRadius, Distance, L->Actor ? L->Actor->LightEffect : -1, L->Actor ? L->Actor->LightType : -1);
        }
        GLog->Logf(TEXT("static light switch: %s (%s) now %s, %d switches, instance %d, sphere r %.0f;%s"), Actor->GetName(),
            Actor->StaticMesh ? Actor->StaticMesh->GetName() : TEXT("?"), bDynamic ? TEXT("dynamic") : TEXT("baked"), Found->Count, bInstance, Sphere.W, *Lights);
        Found->LastLog = Now;
        Found->Count = 0;
    }

    // pc (engine 0x104c3510, its wire view branch): the mesh's edges in the colour of the actor's kind, at half strength
    // unless it is selected. the xbox has no wire views.
    void DrawWireStaticMesh(FActorRenderData* Data, FLevelSceneNode* SceneNode, FRenderInterface* RI)
    {
        AActor* Actor = Data->Actor;
        UStaticMesh* Mesh = Actor->StaticMesh;
        UViewport* Viewport = SceneNode->Viewport;
        RI->SetTransform(TT_LocalToWorld, Data->LocalToWorld);
        UEngine* Engine = Cast<UClient>(Viewport->GetOuter())->Engine;
        FColor Color = Engine->C_StaticMesh;
        if (Cast<AMover>(Actor))
            Color = Engine->C_Mover;
        else if (Cast<APickup>(Actor))
            Color = Engine->C_Pickup;
        else if (Cast<AKActor>(Actor))
            Color = Engine->C_KActor;
        else if (Cast<AKarmaProp>(Actor))
            Color = Engine->C_KarmaProp;
        else if (Cast<AProp>(Actor))
            Color = Engine->C_Prop;
        RI->EnableLighting(1, 0, 0, nullptr, 0, Data->BoundingSphere, 0);
        if (!Actor->bSelected || !(Viewport->Actor->ShowFlags & 0x20000))
            Color = FColor(FPlane(Color.R / 255.f * 0.5f, Color.G / 255.f * 0.5f, Color.B / 255.f * 0.5f, Color.A / 255.f * 0.5f));
        RI->SetAmbientLight(Color);

        static FSolidColorTexture White(FColor(0xff, 0xff, 0xff, 0xff));
        static UProxyBitmapMaterial* Proxy = nullptr;
        static UFinalBlend* Blend = nullptr;
        if (!Proxy)
        {
            Proxy = static_cast<UProxyBitmapMaterial*>(UObject::StaticConstructObject(UProxyBitmapMaterial::StaticClass()));
            GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&Proxy));
            Proxy->SetTextureInterface(&White);
        }
        if (!Blend)
        {
            Blend = static_cast<UFinalBlend*>(UObject::StaticConstructObject(UFinalBlend::StaticClass()));
            GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&Blend));
            // port: the pc calls SetFillMode(0) after SetMaterial. our renderer takes the fill from the material, as for the
            // other wire views
            UShader* WireShader = static_cast<UShader*>(UObject::StaticConstructObject(UShader::StaticClass()));
            WireShader->Diffuse = Proxy;
            WireShader->Wireframe = 1;
            Blend->Material = WireShader;
        }
        RI->SetMaterial(Blend);
        FVertexStream* Stream = &Mesh->VertexStream;
        RI->SetVertexStreams(VS_FixedFunction, &Stream, 1);
        RI->SetIndexBuffer(&Mesh->IndexBuffer, 0);
        RI->SetCullMode(CM_None);
        for (INT i = 0; i < Mesh->Sections.Num(); i++)
        {
            const FStaticMeshSection& Section = Mesh->Sections[i];
            RI->DrawPrimitive(Section.IsStrip ? PT_TriangleStrip : PT_TriangleList, Section.FirstIndex, Section.NumPrimitives,
                Section.MinVertexIndex, Section.MaxVertexIndex);
        }
    }

    // 0x0019fe7c
    void RenderStaticMeshActor(FActorRenderData* Data, FLevelSceneNode* SceneNode, TMemLink<FDynamicLight*>* Lighting, TMemLink<FProjectorRenderInfo*>* Projectors, FRenderInterface* RI)
    {
        FPortZone PortZone(PZ_StaticMeshActor, Data->Actor && Data->Actor->StaticMesh ? Data->Actor->StaticMesh->GetFName().GetIndex() : 0, 0);
        // 0x004db4f0
        static UHardwareShader* ResetHologram = nullptr;
        AActor* Actor = Data->Actor;
        UStaticMesh* Mesh = Actor->StaticMesh;
        UViewport* Viewport = SceneNode->Viewport;
        if (!Mesh->VertexStream.Vertices.Num() || Mesh->TangentStream.Tangents.Num() < 0)
            return;

        if (!Mesh->ShaderUsage)
            Mesh->UpdateShaderUsage(Actor);
        const UBOOL bTangents = Mesh->ShaderUsage == 3;
        const UBOOL bHardwareShader = Mesh->ShaderUsage == 2 || bTangents;

        UStaticMeshInstance* Instance = nullptr;
        const UBOOL bMarker = Cast<AMarkerIconActor>(Actor) || Actor->SquadMarker;
        UBOOL bLightingSet = 0;
        if (bMarker)
        {
            const INT Result = SetupMarkerDraw(Data, SceneNode, RI);
            if (Result == 0)
                return;
            bLightingSet = Result == 2;
        }

        const UBOOL bBatched = Actor->StaticSectionBatches.Num() == Mesh->Sections.Num();
        if (!bLightingSet)
        {
            const UBOOL bLightingOnly = Viewport->Actor->RendMap == 7;
            if (Actor->bSelected && (Viewport->Actor->ShowFlags & 0x20000))
            {
                RI->EnableLighting(1, 1, 0, nullptr, bLightingOnly, Data->BoundingSphere, 0);
                RI->SetAmbientLight(FColor(0x66, 0xff, 0x66, 0xff));
            }
            else
            {
                AActor* LitActor = Actor;
                if (Actor->bUseLightingFromBase && Actor->Base)
                {
                    while (LitActor && LitActor->bUseLightingFromBase)
                        LitActor = LitActor->Base;
                }
                if (LitActor->bUnlit || !ViewportHasDynamicLights(Viewport))
                {
                    RI->EnableLighting(1, 1, 0, nullptr, bLightingOnly, Data->BoundingSphere, 0);
                    RI->SetAmbientLight(FColor(0xff, 0xff, 0xff, 0xff));
                }
                else if (!ViewportIsWire(Viewport))
                {
                    if (Actor->StaticMeshInstance && Actor->StaticMeshInstance->Unknown30.Colors.Num() == Mesh->VertexStream.Vertices.Num())
                        Instance = Actor->StaticMeshInstance;

                    FSphere Sphere = Data->BoundingSphere;
                    if (Actor->bSpecialLit && !Actor->bStaticLighting)
                        Sphere.W = -1.f;
                    FColor Ambient(0, 0, 0, 0xff);
                    if (bBatched)
                    {
                        UBOOL bDynamic = 0;
                        for (TMemLink<FDynamicLight*>* Link = Lighting; Link; Link = Link->Next)
                        {
                            if (!Instance || Link->Value->Dynamic || Link->Value->Changed)
                            {
                                bDynamic = 1;
                                break;
                            }
                        }
                        RI->EnableLighting(bDynamic, 1, 1, nullptr, bLightingOnly, Sphere, 0);
                        if (GPortProfileOn)
                            PortLogStaticLightSwitch(Actor, Lighting, Sphere, bDynamic, Instance != nullptr);
                    }
                    else
                    {
                        RI->EnableLighting(1, 1, 1, nullptr, bLightingOnly, Sphere, 0);
                        const FColor Base = Data->AmbientColor;
                        Ambient = FColor(FPlane(Base.R / 255.f * 0.5f, Base.G / 255.f * 0.5f, Base.B / 255.f * 0.5f, Base.A / 255.f * 0.5f));
                    }
                    SetStaticMeshLights(Data, Lighting, RI, Instance, bHardwareShader, Ambient);
                    RI->SetAmbientLight(Ambient);
                }
            }
        }

        if (ViewportIsWire(Viewport))
            DrawWireStaticMesh(Data, SceneNode, RI);
        else if (bBatched)
            DrawBatchedStaticMesh(Data, SceneNode, Projectors, RI);
        else
            DrawUnbatchedStaticMesh(Data, SceneNode, Projectors, RI, Instance, bHardwareShader, bTangents);

        const DWORD ShowFlags = Viewport->Actor->ShowFlags;
        if (!ViewportIsWire(Viewport) && (ShowFlags & 0x20000000))
        {
            const FLOAT TimeSeconds = Actor->Level->TimeSeconds;
            for (INT i = 0; i < Actor->StaticMeshProjectors.Num(); i++)
            {
                FStaticMeshProjectorRenderInfo* Entry = Actor->StaticMeshProjectors[i];
                FProjectorRenderInfo* Info = Entry->RenderInfo;
                if (ProjectorInfoExpired(Info, TimeSeconds))
                {
                    if (--Info->ReferenceCount == 0)
                        delete Info;
                    delete Entry;
                    Actor->StaticMeshProjectors.Remove(i);
                    i--;
                    continue;
                }
                Info->Unknown8 = TimeSeconds;
                FProjectorBatch* Batch = FindProjectorBatch(static_cast<UMaterial*>(Entry->BaseMaterial), static_cast<UMaterial*>(Info->Material),
                    Info->MaterialBlending, Info->FrameBufferBlending, Entry->bTwoSided);
                Batch->AddPrimitive(new (GMem.PushBytes(sizeof(FStaticProjectorPrimitive), 16)) FStaticProjectorPrimitive(Entry));
            }
        }

        // puts back the constants the marker path changed
        if (bMarker)
        {
            if (!ResetHologram)
            {
                ResetHologram = Cast<UHardwareShader>(UObject::StaticLoadObject(UHardwareShader::StaticClass(), nullptr, TEXT("Hologram.DynamicHologram"), TEXT("HardwareShaders"), 0x2002, nullptr));
                GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&ResetHologram));
            }
            if (ResetHologram)
            {
                ResetHologram->VSConstants[31].Value.X = 60000.f;
                ResetHologram->PSConstants[1].Value = FPlane(0.47843137f, 0.80784315f, 1.f, 1.f);
                ResetHologram->VSConstants[18].Value.X = 60000.f;
                ResetHologram->VSConstants[18].Value.Y = 60000.f;
            }
        }

        if (Viewport->Unknown134)
        {
            FLineBatcher Lines(RI, 1);
            for (INT i = 0; i < Mesh->VertexStream.Vertices.Num(); i++)
            {
                const FStaticMeshVertex& Vertex = Mesh->VertexStream.Vertices[i];
                Lines.DrawLine(Vertex.Position, Vertex.Position + Vertex.Normal.Unpack() * 8.f, FColor(0, 0xff, 0xff, 0xff));
            }
        }

        if (Mesh->KarmaProps && Actor->bBlockKarma)
        {
            McdModel* Model = Actor->getKModel();
            if (!Model)
                Mesh->KarmaProps->DrawDebug(RI, ShowFlags);
            else
                KDrawModelDebug(Model);
        }

        if ((ShowFlags & 0x80000000) && Mesh->CollisionModel
            && (Mesh->UseSimpleBoxCollision || Mesh->UseSimpleLineCollision || Mesh->UseSimpleKarmaCollision))
        {
            UEngine* Engine = Cast<UClient>(Viewport->GetOuter())->Engine;
            UModel* Model = Mesh->CollisionModel;
            for (INT n = 0; n < Model->Nodes.Num(); n++)
            {
                const FBspNode& Node = Model->Nodes[n];
                for (INT v = 0; v < Node.NumVertices; v++)
                {
                    const FVector& From = Model->Points[Model->Verts[Node.iVertPool + v].pVertex];
                    const FVector& To = Model->Points[Model->Verts[Node.iVertPool + (v + 1) % Node.NumVertices].pVertex];
                    FLineBatcher Lines(RI, 1);
                    Lines.DrawLine(From, To, Engine->C_ScaleBoxHi);
                }
            }
        }
    }

    // what a hit test reports for a brush and for one of its vertices
    struct HBrush
    {
        void*   VTable = nullptr;
        INT     Size = 0;
        INT     Unknown8 = 0;
        AActor* Actor;
    };

    struct HBrushVertex : HBrush
    {
        FVector Location;
    };

    // 0x00477fe4 and 0x00477fe0
    UShader*     GBrushWireShader = nullptr;
    UFinalBlend* GBrushVertexBlend = nullptr;

    // 0x000ac98d. the wireframe of a builder brush, volume or moving brush.
    void RenderBrushActor(FActorRenderData* Data, FLevelSceneNode* SceneNode, FRenderInterface* RI)
    {
        ABrush* Brush = Cast<ABrush>(Data->Actor);
        UModel* Model = Brush->Brush;
        UViewport* Viewport = SceneNode->Viewport;
        if (Model && Brush->IsABrush() && Brush->bStatic && !Brush->IsAVolume() && !ViewportIsWire(Viewport) && !Brush->bSelected)
            return;

        UEngine* Engine = Cast<UClient>(Viewport->GetOuter())->Engine;
        // the xbox leaves the colour as whatever was in the register when no case below applies
        FColor Color(0, 0, 0, 0);
        if (Model)
        {
            if (Brush->IsABrush() && Brush->bStatic && !Brush->IsAVolume())
            {
                if (Brush->bColored)
                    Color = Brush->BrushColor;
                else if (Brush->CsgOper == 2)
                    Color = Engine->C_SubtractWire;
                else if (Brush->CsgOper == 1)
                {
                    if (Brush->PolyFlags & 0x4000000)
                        Color = Engine->C_SemiSolidWire;
                    else if (Brush->PolyFlags & 8)
                        Color = Engine->C_NonSolidWire;
                    else if (Brush->PolyFlags & 0x20)
                        Color = Engine->C_ScaleBoxHi;
                    else
                        Color = Engine->C_AddWire;
                }
                else
                    Color = Engine->C_GreyWire;
            }
            else if (Brush->IsAVolume())
                Color = Engine->C_VolumeBrush;
        }
        // both builds scale the bytes by 1/255 as a float multiply, which rounds differently from dividing by 255
        const FLOAT ByteScale = 0.003921568859368563f;
        if (!Brush->bSelected || !(Viewport->Actor->ShowFlags & 0x20000))
            Color = FColor(FPlane(Color.R * ByteScale * 0.5f, Color.G * ByteScale * 0.5f, Color.B * ByteScale * 0.5f, Color.A * ByteScale * 0.5f));
        const FColor Bright(FPlane(Color.R * ByteScale * 1.2f, Color.G * ByteScale * 1.2f, Color.B * ByteScale * 1.2f, Color.A * ByteScale * 1.2f));

        const FMatrix LocalToWorld = Brush->LocalToWorld();
        RI->SetTransform(TT_LocalToWorld, LocalToWorld);
        RI->EnableLighting(0, 1, 0, nullptr, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
        if (!GBrushWireShader)
        {
            GBrushWireShader = static_cast<UShader*>(UObject::StaticConstructObject(UShader::StaticClass()));
            GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GBrushWireShader));
        }
        RI->SetMaterial(GBrushWireShader, nullptr, nullptr, nullptr);

        FLineBatcher Lines(RI, 0);
        if (Viewport->bHitTesting)
        {
            HBrush Hit;
            Hit.Actor = Brush;
            Viewport->PushHit(&Hit, sizeof(Hit));
        }
        TTransArray<FPoly>& Polys = Model->Polys->Polys;
        for (INT p = 0; p < Polys.Num(); p++)
        {
            const FPoly& Poly = Polys[p];
            const INT NumVertices = Poly.Vertices.Num();
            for (INT v = 0; v < NumVertices; v++)
                Lines.DrawLine(Poly.Vertices[v], Poly.Vertices[(v + 1) % NumVertices], Color);
        }
        Lines.Flush(0);
        if (Viewport->bHitTesting)
            Viewport->PopHit(0);

        if (Brush->bSelected)
        {
            if (!GBrushVertexBlend)
            {
                GBrushVertexBlend = static_cast<UFinalBlend*>(UObject::StaticConstructObject(UFinalBlend::StaticClass()));
                GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GBrushVertexBlend));
            }
            GBrushVertexBlend->Material = Cast<UTexture>(UObject::StaticFindObject(UTexture::StaticClass(), nullptr, TEXT("Engine.LargeVertex")));
            GBrushVertexBlend->TwoSided = 0;
            GBrushVertexBlend->ZTest = 0;

            FCanvasUtil Canvas(&Viewport->RenderTarget, RI);
            const auto DrawVertex = [&](const FVector& World, FColor PointColor, UBOOL bIcon)
            {
                const FPlane Screen = SceneNode->Project(World);
                const FVector Spot = Canvas.ScreenToCanvas.TransformFVector(FVector(Screen.X, Screen.Y, Screen.Z));
                if (Viewport->bHitTesting)
                {
                    HBrushVertex Hit;
                    Hit.Actor = Brush;
                    Hit.Location = World;
                    Viewport->PushHit(&Hit, sizeof(Hit));
                }
                if (!bIcon)
                    Canvas.DrawPoint(Spot.X - 1.f, Spot.Y - 1.f, Spot.X + 1.f, Spot.Y + 1.f, Spot.Z, PointColor);
                else
                {
                    const FLOAT USize = static_cast<FLOAT>(GBrushVertexBlend->MaterialUSize());
                    const FLOAT VSize = static_cast<FLOAT>(GBrushVertexBlend->MaterialVSize());
                    const INT HalfU = GBrushVertexBlend->MaterialUSize() / 2;
                    const INT HalfV = GBrushVertexBlend->MaterialVSize() / 2;
                    Canvas.DrawTile(Spot.X - HalfU, Spot.Y - HalfV, Spot.X + HalfU, Spot.Y + HalfV, 0.f, 0.f, USize, VSize, Spot.Z, GBrushVertexBlend, Bright);
                }
            };
            for (INT p = 0; p < Polys.Num(); p++)
            {
                const FPoly& Poly = Polys[p];
                for (INT v = 0; v < Poly.Vertices.Num(); v++)
                {
                    DrawVertex(LocalToWorld.TransformFVector(Poly.Vertices[v]), Bright, Viewport->Unknown11C && Brush->bSelected);
                    if (Viewport->bHitTesting)
                    {
                        Canvas.Flush();
                        Viewport->PopHit(0);
                    }
                }
            }
            Canvas.Flush();
            DrawVertex(LocalToWorld.TransformFVector(Brush->PrePivot), Color, Viewport->Unknown11C);
            Canvas.Flush();
            if (Viewport->bHitTesting)
                Viewport->PopHit(0);
        }

        if (Brush->bBlockKarma && Brush->getKModel())
            KDrawModelDebug(Brush->getKModel());
    }

    // 0x001390fb. the four corners of a sprite. vtable 0x003dcc68.
    class FSpriteVertexStream : public FVertexStream
    {
    public:
        struct FVertex
        {
            FVector Position;
            FColor  Color;
            FLOAT   U;
            FLOAT   V;
        };

        FVertex Vertices[4];

        FSpriteVertexStream() { CacheId = MakeCacheId(RRT_VertexStream); }

        INT GetStride() override { return sizeof(FVertex); }
        INT GetSize() override { return sizeof(Vertices); }
        // 0x00139164
        INT GetComponents(FVertexComponent* Components) override
        {
            Components[0] = { CT_Float3, FVF_Position };
            Components[1] = { CT_Color, FVF_Diffuse };
            Components[2] = { CT_Float2, FVF_TexCoord0 };
            return 3;
        }
        // 0x00139185
        void GetStreamData(void* Dest) override { memcpy(Dest, Vertices, sizeof(Vertices)); }
        // 0x0013919a
        void GetRawStreamData(void** Dest, INT FirstVertex) override { *Dest = &Vertices[FirstVertex]; }
    };

    // 0x0049f10c: the material a texture sprite draws with
    UFinalBlend* GSpriteBlend = nullptr;

    // 0x00140109. a camera facing quad.
    void RenderSpriteActor(AActor* Actor, FLevelSceneNode* SceneNode, FRenderInterface* RI)
    {
        const UBOOL bIconScale = !(Actor->IconScale == 1.f || Actor->IconScale <= 0.f);
        UMaterial* Material = Actor->Texture;
        const FLOAT USize = static_cast<FLOAT>(Material->MaterialUSize());
        const auto AxisScale = [&](FLOAT Scale3D) { return bIconScale ? Actor->IconScale : Actor->DrawScale * Scale3D; };

        const FVector HalfX = SceneNode->CameraX.SafeNormal() * AxisScale(Actor->DrawScale3D.X) * USize * 0.5f;
        const FVector HalfY = (-SceneNode->CameraY.SafeNormal()) * AxisScale(Actor->DrawScale3D.Y) * USize * 0.5f;

        const FColor White{ FPlane(1.f, 1.f, 1.f, 1.f) };
        const FVector Location = Actor->Location;

        UTexture* Texture = Cast<UTexture>(Material);
        if (Texture)
        {
            if (!GSpriteBlend)
            {
                GSpriteBlend = static_cast<UFinalBlend*>(UObject::StaticConstructObject(UFinalBlend::StaticClass()));
                GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GSpriteBlend));
            }
            if (GSpriteBlend->Material != Texture)
            {
                GSpriteBlend->MaterialCacheFlags = 0x40000000;
                GSpriteBlend->Material = Texture;
            }
            GSpriteBlend->TwoSided = 1;
            if (Texture->bMasked || Actor->Style == 2)
            {
                GSpriteBlend->FrameBufferBlending = 0;
                GSpriteBlend->ZWrite = 1;
                GSpriteBlend->ZTest = 1;
                GSpriteBlend->AlphaTest = 1;
                GSpriteBlend->AlphaRef = 0x7f;
            }
            else if (Texture->bAlphaTexture)
            {
                GSpriteBlend->FrameBufferBlending = 2;
                GSpriteBlend->ZWrite = 0;
                GSpriteBlend->ZTest = 1;
                GSpriteBlend->AlphaTest = 1;
                GSpriteBlend->AlphaRef = 0;
            }
            else
            {
                UBOOL bBlend = 1;
                switch (Actor->Style)
                {
                case 3: GSpriteBlend->FrameBufferBlending = 4; break;
                case 4: GSpriteBlend->FrameBufferBlending = 1; break;
                case 6: GSpriteBlend->FrameBufferBlending = 6; break;
                case 7: GSpriteBlend->FrameBufferBlending = 5; break;
                default: bBlend = 0; break;
                }
                if (bBlend)
                {
                    GSpriteBlend->ZWrite = 0;
                    GSpriteBlend->ZTest = 1;
                    GSpriteBlend->AlphaTest = 0;
                }
            }
            Material = GSpriteBlend;
        }

        FSpriteVertexStream Stream;
        Stream.Vertices[0] = { Location - HalfX - HalfY, White, 0.f, 0.f };
        Stream.Vertices[1] = { Location + HalfX - HalfY, White, 1.f, 0.f };
        Stream.Vertices[2] = { Location + HalfX + HalfY, White, 1.f, 1.f };
        Stream.Vertices[3] = { Location - HalfX + HalfY, White, 0.f, 1.f };

        const INT FirstVertex = RI->SetDynamicStream(VS_FixedFunction, &Stream);
        RI->SetTransform(TT_LocalToWorld, FMatrix::Identity);
        RI->EnableLighting(0, 1, 0, nullptr, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
        RI->SetMaterial(Material, nullptr, nullptr, nullptr);
        RI->SetIndexBuffer(nullptr, 0);
        RI->DrawPrimitive(PT_TriangleFan, FirstVertex, 2, INDEX_NONE, INDEX_NONE);
    }

    // 0x0016f9d7. set while the world distortion pass draws.
    BYTE IsWorldDistortionPass()
    {
        return GTopLevelState ? GTopLevelState->bDistortionPass : 0;
    }

    // 0x000fcc63
    void RenderEmitterActor(FActorRenderData* Data, FLevelSceneNode* SceneNode, TMemLink<FDynamicLight*>* Lighting, FRenderInterface* RI)
    {
        FPortZone PortZone(PZ_EmitterActor, Data->Actor ? Data->Actor->GetClass()->GetFName().GetIndex() : 0, 0);
        AEmitter* Emitter = static_cast<AEmitter*>(Data->Actor);
        if (!Emitter->Initialized)
        {
            if (Emitter->Level && !Emitter->Level->Pauser)
                Emitter->Initialize();
            return;
        }
        if (Emitter->bDeleteMe)
            return;
        if (Emitter->UseParticleProjectors)
            Emitter->UpdateParticleProjectors();
        UViewport* Viewport = SceneNode->Viewport;
        const BYTE bDistortionPass = IsWorldDistortionPass();
        for (INT i = 0; i < Emitter->Emitters.Num(); i++)
        {
            UParticleEmitter* Particles = Emitter->Emitters[i];
            if (!Particles)
                continue;
            Particles->Owner = Emitter;
            RI->PushState(0x8000000e);
            if (!Particles->Disabled && (Viewport->Actor->ShowFlags & 0x1000000) && bDistortionPass == static_cast<BYTE>(Particles->WorldDistortion))
                Particles->RenderParticles(Data, SceneNode, Lighting, RI);
            RI->PopState(0);
        }
        if (Viewport->Unknown124)
        {
            FLineBatcher Lines(RI, 1);
            RI->SetTransform(TT_LocalToWorld, FMatrix::Identity);
            Lines.DrawBox(Emitter->BoundingBox, FColor(0, 0xff, 0xff, 0xff));
        }
    }

    // whether the level's physics detail leaves a fluid surface as one flat quad
    UBOOL FluidIsFlatQuad(AFluidSurfaceInfo* Fluid)
    {
        if (!Fluid->XLevel || !Fluid->XLevel->Actors.Num() || !Fluid->XLevel->Actors[0])
            return 0;
        return static_cast<ALevelInfo*>(Fluid->XLevel->Actors[0])->PhysicsDetailLevel == 0;
    }

    // 0x000a0d31, vtable 0x003d5100
    class FFluidSurfaceVertexStream : public FVertexStream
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

        explicit FFluidSurfaceVertexStream(AFluidSurfaceInfo* InFluid) : Fluid(InFluid)
        {
            CacheId = MakeCacheId(RRT_VertexStream);
            Revision = 0;
        }

        INT GetStride() override { return sizeof(FVertex); }
        // 0x000a243a
        INT GetSize() override { return FluidIsFlatQuad(Fluid) ? 4 * sizeof(FVertex) : Fluid->FluidYSize * Fluid->FluidXSize * sizeof(FVertex); }
        // 0x001a1a8c
        INT GetComponents(FVertexComponent* Components) override
        {
            Components[0] = { CT_Float3, FVF_Position };
            Components[1] = { CT_Float3, FVF_Normal };
            Components[2] = { CT_Color, FVF_Diffuse };
            Components[3] = { CT_Float2, FVF_TexCoord0 };
            return 4;
        }
        // 0x000a2476
        void GetStreamData(void* Dest) override
        {
            if (FluidIsFlatQuad(Fluid))
                FillQuad(static_cast<FVertex*>(Dest));
            else
                FillGrid(static_cast<FVertex*>(Dest));
        }

    private:
        static void SetFlat(FVertex& V, FLOAT X, FLOAT Y, FLOAT Z, FColor Color, FLOAT U, FLOAT Tex)
        {
            V.Position = FVector(X, Y, Z);
            V.Normal = FVector(0.f, 0.f, 1.f);
            V.Color = Color;
            V.U = U;
            V.V = Tex;
        }

        // 0x000a0f65
        void FillQuad(FVertex* V)
        {
            FColor Edge = RenderColor(Fluid->FluidColor);
            Edge.A = 0;
            const FBox& Box = Fluid->FluidBoundingBox;
            const FLOAT Z = Fluid->FluidOrigin.Z;
            const FLOAT U0 = Fluid->UOffset;
            const FLOAT U1 = Fluid->UOffset + Fluid->UTiles;
            const FLOAT V0 = Fluid->VOffset;
            const FLOAT V1 = Fluid->VOffset + Fluid->VTiles;
            SetFlat(V[0], Box.Min.X, Box.Min.Y, Z, Edge, U0, V0);
            SetFlat(V[1], Box.Max.X, Box.Min.Y, Z, Edge, U1, V0);
            SetFlat(V[2], Box.Min.X, Box.Max.Y, Z, Edge, U0, V1);
            SetFlat(V[3], Box.Max.X, Box.Max.Y, Z, Edge, U1, V1);
        }

        // 0x000a10f3. edge vertices stay flat and clear, inner ones take their height and alpha.
        void FillGrid(FVertex* V)
        {
            const TArray<FLOAT>& Heights = Fluid->LatestVerts ? Fluid->Verts1 : Fluid->Verts0;
            FColor Edge = RenderColor(Fluid->FluidColor);
            Edge.A = 0;
            const INT XSize = Fluid->FluidXSize;
            const INT YSize = Fluid->FluidYSize;
            const FLOAT Spacing = Fluid->FluidGridSpacing;
            const FLOAT Scale = Fluid->FluidHeightScale;
            const FVector& Origin = Fluid->FluidOrigin;
            const FLOAT UTiles = Fluid->UTiles;
            const FLOAT UOffset = Fluid->UOffset;
            const FLOAT VOffset = Fluid->VOffset;
            const FLOAT LastV = VOffset + Fluid->VTiles;
            const auto RowV = [&](INT Row) { return Row * Fluid->VTiles / static_cast<FLOAT>(YSize - 1) + VOffset; };
            const auto Height = [&](INT Index) { return Heights[Index] * Scale + Origin.Z; };
            const auto Delta = [&](INT Index, INT Center) { return (Heights[Index] - Heights[Center]) * Scale; };
            const auto InnerColor = [&](INT Index)
            {
                FColor Color = RenderColor(Fluid->FluidColor);
                Color.A = Fluid->VertAlpha[Index];
                return Color;
            };

            if (Fluid->FluidGridType == 1)
            {
                // staggered rows
                const FLOAT InvU = 1.f / (static_cast<FLOAT>(XSize) - 0.5f);
                const FLOAT RowStep = Spacing * 0.866025f;
                const FLOAT NormalZ = Spacing * RowStep * 4.f;
                const FLOAT LastY = (YSize - 1) * Spacing * 0.866025f + Origin.Y;
                for (INT x = 0; x < XSize; x++)
                    SetFlat(*V++, Spacing * x + Origin.X, Origin.Y, Origin.Z, Edge, x * UTiles * InvU + UOffset, VOffset);
                for (INT y = 1; y < YSize - 1; y++)
                {
                    const FLOAT Tex = RowV(y);
                    const FLOAT RowY = Spacing * y * 0.866025f + Origin.Y;
                    const FLOAT Stagger = (y & 1) ? 0.5f : 0.f;
                    SetFlat(*V++, Spacing * Stagger + Origin.X, RowY, Origin.Z, Edge, UTiles * InvU * Stagger + UOffset, Tex);
                    for (INT x = 1; x < XSize - 1; x++)
                    {
                        const INT Center = XSize * y + x;
                        const FLOAT Column = x + Stagger;
                        V->Position = FVector(Spacing * Column + Origin.X, RowY, Height(Center));
                        V->Color = InnerColor(Center);
                        V->U = Column * UTiles * InvU + UOffset;
                        V->V = Tex;
                        // the neighbours on the rows above and below shift with the stagger
                        const INT Shift = y & 1;
                        const FLOAT UpLeft = Delta(XSize * (y + 1) + x - 1 + Shift, Center);
                        const FLOAT UpRight = Delta(XSize * (y + 1) + x + Shift, Center);
                        const FLOAT DownLeft = Delta(XSize * (y - 1) + x - 1 + Shift, Center);
                        const FLOAT DownRight = Delta(XSize * (y - 1) + x + Shift, Center);
                        V->Normal.X = Delta(Center - 1, Center) * RowStep * 2.f - Delta(Center + 1, Center) * RowStep * 2.f
                            + UpLeft * RowStep - UpRight * RowStep + DownLeft * RowStep - DownRight * RowStep;
                        V->Normal.Y = (DownLeft - (UpRight + UpLeft) + DownRight) * Spacing * 1.5f;
                        V->Normal.Z = NormalZ;
                        V++;
                    }
                    if (y & 1)
                        SetFlat(*V++, Spacing * (static_cast<FLOAT>(XSize) - 0.5f) + Origin.X, RowY, Origin.Z, Edge, UOffset + UTiles, Tex);
                    else
                        SetFlat(*V++, (XSize - 1) * Spacing + Origin.X, RowY, Origin.Z, Edge, (XSize - 1) * UTiles * InvU + UOffset, Tex);
                }
                const FLOAT Stagger = ((YSize - 1) & 1) ? 0.5f : 0.f;
                for (INT x = 0; x < XSize; x++)
                {
                    const FLOAT Column = x + Stagger;
                    SetFlat(*V++, Spacing * Column + Origin.X, LastY, Origin.Z, Edge, Column * UTiles * InvU + UOffset, LastV);
                }
                return;
            }

            const FLOAT InvU = 1.f / (static_cast<FLOAT>(XSize) - 1.f);
            const FLOAT NormalZ = Spacing * Spacing * -4.f;
            for (INT x = 0; x < XSize; x++)
                SetFlat(*V++, Spacing * x + Origin.X, Origin.Y, Origin.Z, Edge, x * UTiles * InvU + UOffset, VOffset);
            for (INT y = 1; y < YSize - 1; y++)
            {
                const FLOAT Tex = RowV(y);
                const FLOAT RowY = Spacing * y + Origin.Y;
                SetFlat(*V++, Origin.X, RowY, Origin.Z, Edge, UOffset, Tex);
                for (INT x = 1; x < XSize - 1; x++)
                {
                    const INT Center = XSize * y + x;
                    V->Position = FVector(Spacing * x + Origin.X, RowY, Height(Center));
                    V->Color = InnerColor(Center);
                    V->U = x * UTiles * InvU + UOffset;
                    V->V = Tex;
                    V->Normal.X = (Delta(Center - 1, Center) - Delta(Center + 1, Center)) * Spacing * 2.f;
                    V->Normal.Y = (Delta(Center - XSize, Center) - Delta(Center + XSize, Center)) * Spacing * 2.f;
                    V->Normal.Z = NormalZ;
                    V++;
                }
                SetFlat(*V++, (XSize - 1) * Spacing + Origin.X, RowY, Origin.Z, Edge, UOffset + UTiles, Tex);
            }
            const FLOAT LastY = (YSize - 1) * Spacing + Origin.Y;
            for (INT x = 0; x < XSize; x++)
                SetFlat(*V++, Spacing * x + Origin.X, LastY, Origin.Z, Edge, x * UTiles * InvU + UOffset, LastV);
        }

        AFluidSurfaceInfo* Fluid;
    };

    // 0x000a1d29, vtable 0x003d51d4
    class FFluidSurfaceIndexBuffer : public FIndexBuffer
    {
    public:
        explicit FFluidSurfaceIndexBuffer(AFluidSurfaceInfo* InFluid) : Fluid(InFluid)
        {
            CacheId = MakeCacheId(RRT_IndexBuffer);
            Revision = 1;
        }

        // 0x000a249f
        INT GetSize() override { return FluidIsFlatQuad(Fluid) ? 6 * sizeof(_WORD) : (Fluid->FluidYSize - 1) * (Fluid->FluidXSize - 1) * 6 * sizeof(_WORD); }
        INT GetIndexSize() override { return sizeof(_WORD); }

        // 0x000a24dd
        void GetContents(void* Data) override
        {
            _WORD* Out = static_cast<_WORD*>(Data);
            if (FluidIsFlatQuad(Fluid))
            {
                // 0x000a0a5a
                static const _WORD Quad[6] = { 0, 3, 1, 0, 2, 3 };
                memcpy(Out, Quad, sizeof(Quad));
                return;
            }
            // 0x000a0a88
            const INT XSize = Fluid->FluidXSize;
            const UBOOL bStaggered = Fluid->FluidGridType == 1;
            for (INT y = 0; y < Fluid->FluidYSize - 1; y++)
            {
                for (INT x = 0; x < XSize - 1; x++, Out += 6)
                {
                    const _WORD A = static_cast<_WORD>(XSize * y + x);
                    const _WORD B = static_cast<_WORD>(XSize * (y + 1) + x);
                    const _WORD C = static_cast<_WORD>(XSize * y + 1 + x);
                    const _WORD D = static_cast<_WORD>(XSize * (y + 1) + 1 + x);
                    if (bStaggered && !(y & 1))
                    {
                        Out[0] = A; Out[1] = B; Out[2] = C;
                        Out[3] = B; Out[4] = D; Out[5] = C;
                    }
                    else
                    {
                        Out[0] = A; Out[1] = D; Out[2] = C;
                        Out[3] = A; Out[4] = B; Out[5] = D;
                    }
                }
            }
        }

    private:
        AFluidSurfaceInfo* Fluid;
    };

    // 0x0047760c
    UShader* GFluidWireShader = nullptr;

    // 0x000a346c
    void RenderFluidSurfaceActor(FActorRenderData* Data, FLevelSceneNode* SceneNode, TMemLink<FDynamicLight*>* Lighting, FRenderInterface* RI)
    {
        AFluidSurfaceInfo* Fluid = static_cast<AFluidSurfaceInfo*>(Data->Actor);
        if (Fluid->bUseNoRenderZ && Fluid->NoRenderZ > SceneNode->CameraToWorld.M[3][2])
            return;

        UViewport* Viewport = SceneNode->Viewport;
        if (Fluid->FluidXSize > 0 && Fluid->FluidYSize > 0 && Fluid->Verts0.Num() > 0)
        {
            FFluidSurfaceVertexStream Vertices(Fluid);
            FFluidSurfaceIndexBuffer Indices(Fluid);
            RI->PushState(0x8000000e);
            RI->SetTransform(TT_LocalToWorld, Fluid->LocalToWorld());

            AActor* LitActor = Fluid;
            if (Fluid->bUseLightingFromBase && Fluid->Base)
            {
                while (LitActor && LitActor->bUseLightingFromBase)
                    LitActor = LitActor->Base;
            }
            if (!LitActor->bUnlit && ViewportHasDynamicLights(Viewport))
            {
                const FLOAT Radius = Max((Fluid->FluidBoundingBox.Max.Y - Fluid->FluidBoundingBox.Min.Y) * 0.5f,
                    (Fluid->FluidBoundingBox.Max.X - Fluid->FluidBoundingBox.Min.X) * 0.5f);
                RI->EnableLighting(1, 1, 1, nullptr, Viewport->Actor->RendMap == 7, FSphere(FVector(0.f, 0.f, 0.f), Radius), 0);
                INT iLight = 0;
                for (TMemLink<FDynamicLight*>* Link = Lighting; Link; Link = Link->Next)
                    RI->SetLight(iLight++, Link->Value, 1.f);
            }
            else
                RI->EnableLighting(0, 0, 0, nullptr, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);

            const INT BaseVertex = RI->SetDynamicStream(VS_FixedFunction, &Vertices);
            const INT FirstIndex = RI->SetDynamicIndexBuffer(&Indices, BaseVertex);
            if (!ViewportIsWire(Viewport))
                RI->SetMaterial(Fluid->Skins.Num() ? Fluid->Skins[0] : nullptr, nullptr, nullptr, nullptr);
            else
            {
                if (!GFluidWireShader)
                {
                    GFluidWireShader = static_cast<UShader*>(UObject::StaticConstructObject(UShader::StaticClass()));
                    GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GFluidWireShader));
                    GFluidWireShader->Wireframe = 1;
                }
                RI->SetMaterial(GFluidWireShader, nullptr, nullptr, nullptr);
            }
            if (FluidIsFlatQuad(Fluid))
                RI->DrawPrimitive(PT_TriangleList, FirstIndex, 2, 0, 3);
            else
                RI->DrawPrimitive(PT_TriangleList, FirstIndex, (Fluid->FluidYSize * 2 - 2) * (Fluid->FluidXSize - 1), 0, Fluid->FluidXSize * Fluid->FluidYSize - 1);
            RI->PopState(0);
        }

        if (Fluid->bShowBoundingBox)
        {
            FLineBatcher Lines(RI, 1);
            const FMatrix LocalToWorld = Fluid->LocalToWorld();
            const FBox& Local = Fluid->FluidBoundingBox;
            FBox World;
            World.Min = FVector(0.f, 0.f, 0.f);
            World.Max = FVector(0.f, 0.f, 0.f);
            World.IsValid = 0;
            for (INT i = 0; i < 8; i++)
            {
                World += LocalToWorld.TransformFVector(FVector((i & 4) ? Local.Max.X : Local.Min.X, (i & 2) ? Local.Max.Y : Local.Min.Y,
                    (i & 1) ? Local.Max.Z : Local.Min.Z));
            }
            Lines.DrawBox(World, FColor(0xff, 0xff, 0xff, 0xff));
        }
    }

    // 0x001436ed, pc (engine 0x10338390): each channel from A at 0 to B at 1, worked out unrounded and cut to a whole
    // number. in float two equal colours could come out one level lower.
    FColor LerpColor(const FColor& A, const FColor& B, FLOAT Alpha)
    {
        const DOUBLE Inv = 1.0 - Alpha;
        const BYTE R = static_cast<BYTE>(static_cast<INT>(A.R * Inv + static_cast<DOUBLE>(B.R) * Alpha));
        const BYTE G = static_cast<BYTE>(static_cast<INT>(A.G * Inv + static_cast<DOUBLE>(B.G) * Alpha));
        const BYTE Blue = static_cast<BYTE>(static_cast<INT>(A.B * Inv + static_cast<DOUBLE>(B.B) * Alpha));
        const BYTE Al = static_cast<BYTE>(static_cast<INT>(A.A * Inv + static_cast<DOUBLE>(B.A) * Alpha));
        return FColor(Blue, G, R, Al);
    }

    // 0x00143faa. the enhanced vision outline, pulsing on the player's target.
    UHardwareShader* GetTacticalActorShader(UViewport* Viewport, AActor* Actor, FLOAT Fade)
    {
        APlayerController* PC = Cast<APlayerController>(Viewport->Actor);
        if (!PC || !PC->Pawn)
            return nullptr;
        UHardwareShader* Shader = PC->Pawn->VisionPawnUser[PC->Pawn->CurrentUserVisionMode]->OrganicShader;
        const FColor Color = Actor->EnhancedVisionColor;
        if (!Shader || Color.B + Color.G + Color.R == 0)
            return nullptr;
        const UBOOL bTarget = PC->Target == Actor && PC->TargetType == 6;
        FLOAT Pulse = 1.f;
        FLOAT PulseOn = 0.f;
        if (bTarget)
        {
            Pulse = (sinf(GUnknown462110 * 15.f) + 1.f) * 0.5f;
            PulseOn = 1.f;
        }
        Shader->PSConstants[1].Value = FPlane(Color.R * Pulse * Fade * (1.f / 255.f), Color.G * Pulse * Fade * (1.f / 255.f),
            Color.B * Pulse * Fade * (1.f / 255.f), 1.f);
        Shader->VSConstants[28].Value.X = 0.f;
        Shader->VSConstants[28].Value.Y = 0.f;
        Shader->VSConstants[29].Value.X = 0.f;
        Shader->VSConstants[29].Value.Y = 0.f;
        Shader->VSConstants[29].Value.Z = 0.f;
        Shader->VSConstants[15].Value.W = PulseOn * Pulse + 1.f;
        Shader->VSConstants[15].Value.Y = bTarget ? Pulse : 2.f;
        return Shader;
    }

    // 0x00145e73. builds the list of shader passes drawn over this actor.
    void UpdateFrameFXActor(UFrameFX* FrameFX, AActor* Actor, UViewport* Viewport)
    {
        // 0x0049f8bc and 0x0049f8b8
        static AActor* EngagedActor = nullptr;
        static FLOAT EngagedTime = 0.f;

        if (!Actor)
        {
            FrameFX->ActorShaderFX.Empty();
            FrameFX->DrawRegularWorld = 1;
            return;
        }
        FrameFX->DrawRegularWorld = FrameFX->VisionMode ? FrameFX->VisionMode->DrawRegularWorld : 1;

        APlayerController* PC = Cast<APlayerController>(Viewport->Actor);
        if (PC && PC->Pawn && PC->Pawn->Squad && PC->Pawn->Squad->CommandedEnemy == Actor)
        {
            if (EngagedActor != Actor)
            {
                EngagedActor = Actor;
                EngagedTime = 0.f;
            }
            UHardwareShader* Engage = FrameFX->ShaderEngage;
            Engage->VSConstants[15].Value.Y = Min(EngagedTime * 1.5f, 2.f);
            FPlane Color(0.5f, 0.13f, 0.05f, 0.f);
            if (EngagedTime < 0.4f)
                Color = FPlane(EngagedTime, EngagedTime * 0.3f, EngagedTime * 0.3f, 0.f);
            else if (EngagedTime < 0.8f)
            {
                const FLOAT F = (EngagedTime - 0.4f) / (0.8f - 0.4f);
                const FLOAT Inv = (1.f - F) * 0.3f;
                Color = FPlane((1.f - F) + F * 0.5f, Inv + F * 0.13f, Inv + F * 0.05f, 0.f);
            }
            Engage->PSConstants[1].Value = FPlane(Color.X, Color.Y, Color.Z, 1.f);
            EngagedTime += GUnknown462114;
            FrameFX->ActorShaderFX.AddItem(Engage);
        }

        UHardwareShader* VisionShader = nullptr;
        if (FrameFX->VisionMode)
        {
            VisionShader = FrameFX->VisionMode->GetActorShader(Viewport, Actor, 1.f);
            if (!VisionShader)
            {
                UBOOL bTactical = 0;
                if (PC)
                    bTactical = PortInTacticalVisionMode(PC);
                if (bTactical)
                {
                    FLOAT Fade = FrameFX->VisionModeFade;
                    if (Actor->EnhancedVisionFade)
                        Fade *= Cast<UClient>(Viewport->GetOuter())->TacticalModeIntensity;
                    VisionShader = GetTacticalActorShader(Viewport, Actor, Fade);
                }
            }
            if (VisionShader)
                FrameFX->ActorShaderFX.AddItem(VisionShader);
        }

        UHardwareShader* ShieldHit = FrameFX->ShaderShieldHit;
        APawn* Pawn = Cast<APawn>(Actor);
        if (!ShieldHit || !Pawn || Pawn->Shields <= 0.f || Pawn->bIncapacitated || Pawn->Health <= 0.f)
            return;
        const FLOAT SinceHit = Viewport->Actor->Level->TimeSeconds - Pawn->LastHitLocalTime;
        const FColor Shield = Pawn->ShieldColor;
        if (SinceHit >= 1.5f || Shield.B + Shield.G + Shield.R == 0)
            return;

        const FLOAT T = SinceHit / 1.5f;
        const FLOAT Fade = 1.f - T * T;
        FColor Tint = Shield;
        FLOAT TintScale = Fade;
        if (ShieldHit == VisionShader)
        {
            // already in use by the vision pass, so blend toward half strength instead of fading. both builds (pc
            // engine 0x104142a0, xbox 0x00145e73) blend from the actor's enhanced vision colour, or the shield colour
            // when that is black, and truncate the halves; ours blended from the shield colour and rounded
            const FColor Vision = Actor->EnhancedVisionColor;
            const FColor From = Vision.B + Vision.G + Vision.R ? Vision : Shield;
            const FColor Half(static_cast<BYTE>(static_cast<INT>(Shield.B * 0.5f)), static_cast<BYTE>(static_cast<INT>(Shield.G * 0.5f)),
                static_cast<BYTE>(static_cast<INT>(Shield.R * 0.5f)), Shield.A);
            Tint = LerpColor(From, Half, Fade);
            TintScale = 1.f;
        }
        const FLOAT ToUnit = 1.f / 255.f;
        ShieldHit->PSConstants[1].Value = FPlane(Tint.R * TintScale * ToUnit, Tint.G * TintScale * ToUnit, Tint.B * TintScale * ToUnit, 1.f);
        ShieldHit->VSConstants[29].Value.X = Shield.R * Fade * ToUnit;
        ShieldHit->VSConstants[29].Value.Y = Shield.G * Fade * ToUnit;
        ShieldHit->VSConstants[29].Value.Z = Shield.B * Fade * ToUnit;

        const FMatrix Bone = static_cast<USkeletalMeshInstance*>(Pawn->MeshInstance)->GetBoneCoords(Pawn->LastHitBone, 0);
        const FVector HitPoint = Bone.TransformFVector(Pawn->LastHitLocation);
        ShieldHit->VSConstants[27].Value = FPlane(HitPoint.X, HitPoint.Y, HitPoint.Z, 0.f);
        // the xbox adds a float at 0x0049f8b4 that nothing writes
        ShieldHit->VSConstants[28].Value.X = 1.f / (20.f * Fade);
        ShieldHit->VSConstants[28].Value.Y = Fade;
        ShieldHit->VSConstants[15].Value.W = 2.f * Fade + 1.f;
        if (ShieldHit != VisionShader)
            FrameFX->ActorShaderFX.AddItem(ShieldHit);
    }

    // 0x000aa7f7. what a hit test reports for an actor.
    struct HActor
    {
        void*   VTable = nullptr;
        INT     Size = 0;
        INT     Unknown8 = 0;
        AActor* Actor;
    };

    // port: a pawn's shadow light that is level with or below its middle, or close, throws the shadow sideways, up onto
    // ceilings or small; logs entering that state with the lights it was averaged from, at most once a second a pawn
    void PortLogShadowLight(APawn* Pawn, const FVector& Direction, FLOAT Distance, FLOAT Concentration, TMemLink<FDynamicLight*>* Lighting, const FSphere& Sphere)
    {
        struct FState { UBOOL bOdd; DOUBLE LastLog; };
        static TMap<APawn*, FState> Last;
        const UBOOL bOdd = Direction.Z < 0.25f || Distance < 300.f;
        FState* Found = Last.Find(Pawn);
        if (!Found)
        {
            FState New = { 0, 0.0 };
            Found = &Last.Set(Pawn, New);
        }
        const UBOOL bWas = Found->bOdd;
        Found->bOdd = bOdd;
        if (!bOdd || bWas)
            return;
        const DOUBLE Now = appSeconds();
        if (Now - Found->LastLog < 1.0)
            return;
        Found->LastLog = Now;
        const FVector Center(Sphere.X, Sphere.Y, Sphere.Z);
        FString Lights;
        for (TMemLink<FDynamicLight*>* Link = Lighting; Link; Link = Link->Next)
        {
            const FDynamicLight* L = Link->Value;
            const FVector To = L->Position - Center;
            Lights += FString::Printf(TEXT(" [%s at %.0f %.0f %.0f a %.2f bright %.0f r %.0f effect %d]"), L->Actor ? L->Actor->GetName() : TEXT("?"),
                To.X, To.Y, To.Z, L->Alpha, L->Actor ? L->Actor->LightBrightness : 0.f, L->Radius, L->Actor ? L->Actor->LightEffect : -1);
        }
        GLog->Logf(TEXT("shadow light: %s at %.0f %.0f %.0f dir %.2f %.2f %.2f dist %.0f conc %.2f phys %d speed %.0f; lights (offset from middle)%s"), Pawn->GetName(),
            Pawn->Location.X, Pawn->Location.Y, Pawn->Location.Z, Direction.X, Direction.Y, Direction.Z, Distance, Concentration, Pawn->Physics,
            Pawn->Velocity.Size(), *Lights);
    }

    // 0x001409a7. draws an actor by its draw type.
    void RenderActorToScene(FActorRenderData* Data, FLevelSceneNode* SceneNode, TMemLink<FDynamicLight*>* Lighting, TMemLink<FProjectorRenderInfo*>* Projectors, FRenderInterface* RI)
    {
        UViewport* Viewport = SceneNode->Viewport;
        AActor* Actor = Data->Actor;
        if (Viewport->bHitTesting)
        {
            HActor Hit;
            Hit.Actor = Actor;
            Viewport->PushHit(&Hit, sizeof(Hit));
        }

        if ((Actor->DrawType == 8 || Actor->DrawType == 2) && GCubemapManager)
            GCubemapManager->SetActor(Actor, 0);

        UBOOL bFogChanged = 0;
        UBOOL bSavedFog = 0;
        if (Actor->bDisableFog && RI->IsFogEnabled())
        {
            bSavedFog = RI->EnableFog(0);
            bFogChanged = 1;
        }

        UFrameFX* FrameFX = Viewport->Actor->FrameFX;
        if (FrameFX && Actor->AttachmentBone == NAME_None)
            UpdateFrameFXActor(FrameFX, Actor, Viewport);

        Actor->LastRenderTime = Actor->Level->TimeSeconds;

        if (Actor->DrawType == 8 && Actor->StaticMesh)
            RenderStaticMeshActor(Data, SceneNode, Lighting, Projectors, RI);
        else if (Actor->DrawType == 2 && Actor->Mesh)
        {
            Actor->Mesh->MeshGetInstance(Actor)->Render(Data, SceneNode, Lighting, Projectors, RI);
            if (Cast<USkeletalMesh>(Actor->Mesh))
            {
                for (INT Pass = 0; Pass < 2; Pass++)
                {
                    for (INT i = 0; i < Actor->Attached.Num(); i++)
                    {
                        AActor* Attached = Actor->Attached[i];
                        if (!Attached || Attached->bCriticalAttachment)
                            continue;
                        const UBOOL bTranslucent = Attached->Style == 5 || Attached->Style == 8;
                        if (bTranslucent != Pass || Attached->bDeleteMe)
                            continue;
                        const FName SavedBone = Attached->AttachmentBone;
                        if (SavedBone == NAME_None)
                            continue;
                        Attached->AttachmentBone = NAME_None;
                        const UBOOL bShow = SceneNode->FilterActor(Attached);
                        Attached->AttachmentBone = SavedBone;
                        if (!bShow || !SceneNode->FilterAttachment(Attached))
                            continue;
                        Attached->ClearRenderData();
                        RenderActorToScene(GetRenderData(Attached), SceneNode, Lighting, Projectors, RI);
                    }
                }
            }
        }
        else if (Actor->DrawType == 3 && Cast<ABrush>(Actor) && Actor->Brush)
            RenderBrushActor(Data, SceneNode, RI);
        else if (Actor->DrawType == 1 && Actor->Texture && Viewport->Actor->RendMap != 0x1e)
            RenderSpriteActor(Actor, SceneNode, RI);
        else if (Actor->DrawType == 10 && Cast<AEmitter>(Actor))
            RenderEmitterActor(Data, SceneNode, Lighting, RI);
        else if (Actor->DrawType == 12 && Cast<AFluidSurfaceInfo>(Actor))
            RenderFluidSurfaceActor(Data, SceneNode, Lighting, RI);

        if (GCubemapManager)
            GCubemapManager->SetActor(nullptr, 0);
        if (FrameFX && Actor->AttachmentBone == NAME_None)
            UpdateFrameFXActor(FrameFX, nullptr, nullptr);

        APawn* Pawn = Cast<APawn>(Actor);
        if (Pawn && Pawn->Shadow && Lighting)
        {
            // the projector follows the actor's averaged light
            AShadowProjector* Shadow = static_cast<AShadowProjector*>(Pawn->Shadow);
            FVector Direction(Data->Unknown0EC[0], Data->Unknown0EC[1], Data->Unknown0EC[2]);
            FLOAT Distance = 0.f;
            const FLOAT LengthSquared = Direction | Direction;
            if (LengthSquared != 0.f)
            {
                Distance = appSqrt(LengthSquared);
                Direction = Direction * (1.f / Distance);
            }
            const FLOAT UnitSquared = Direction | Direction;
            if (UnitSquared != 0.f)
                Direction = Direction * (1.f / appSqrt(UnitSquared));
            // port: the averaged light is stale once every light is out of reach, and a light below the pawn throws its
            // shadow onto walls and ceilings. the shadow light stays at least 30 degrees above the ground.
            const FLOAT Flat = appSqrt(Direction.X * Direction.X + Direction.Y * Direction.Y);
            if (Direction.Z < 0.5f)
            {
                const FLOAT Keep = Flat > 0.f ? 0.8660254f / Flat : 0.f;
                Direction = Flat > 0.f ? FVector(Direction.X * Keep, Direction.Y * Keep, 0.5f) : FVector(0.f, 0.f, 1.f);
            }
            // port: lights entering and leaving range, or a muzzle flash, swing the averaged light in one frame. the
            // shadow follows it over about a quarter of a second.
            FLOAT Intensity = Data->Unknown0EC[6];
            if (Shadow->LightDistance > 0.f)
            {
                const FLOAT Follow = 1.f - static_cast<FLOAT>(exp(-Max(GUnknown462114, 0.f) / 0.25f));
                const FVector Eased = Shadow->LightDirection + (Direction - Shadow->LightDirection) * Follow;
                const FLOAT EasedSize = appSqrt(Eased | Eased);
                if (EasedSize > 0.01f)
                    Direction = Eased * (1.f / EasedSize);
                Distance = Shadow->LightDistance + (Max(Distance, 300.f) - Shadow->LightDistance) * Follow;
                Intensity = Shadow->ShadowIntensity + (Intensity - Shadow->ShadowIntensity) * Follow;
            }
            Shadow->LightDistance = Distance;
            Shadow->LightDirection = Direction;
            Shadow->ShadowIntensity = Intensity;
            if (GPortProfileOn)
                PortLogShadowLight(Pawn, Direction, Distance, Data->Unknown0EC[6], Lighting, Data->BoundingSphere);
        }

        if (Actor->DrawType == 11 && Actor->AntiPortal && (Viewport->Actor->ShowFlags & 0x800000))
        {
            FLineBatcher Lines(RI, 0);
            const FColor Color = Actor->bSelected ? FColor(0x00, 0x80, 0xff, 0xff) : FColor(0x00, 0x40, 0x80, 0xff);
            RI->SetTransform(TT_LocalToWorld, Data->LocalToWorld);
            for (INT f = 0; f < Actor->AntiPortal->Faces.Num(); f++)
            {
                const UConvexVolume::FFace& Face = Actor->AntiPortal->Faces[f];
                const INT Count = Face.Vertices.Num();
                for (INT v = 0; v < Count; v++)
                    Lines.DrawLine(Face.Vertices[v], Face.Vertices[(v + 1) % Count], Color);
            }
        }

        if (bFogChanged)
            RI->EnableFog(bSavedFog);

        // pc (engine 0x104af040): the actor's PostRender, when the scene node takes the default actor as an attachment (the
        // shadow pass does not). APawn's draws the team and squad beacon; AActor's does nothing. the xbox (0x00141066) asks
        // about a field of the default actor instead.
        if (SceneNode->FilterAttachment(static_cast<AActor*>(AActor::StaticClass()->GetDefaultObject())))
            if (APawn* BeaconPawn = Cast<APawn>(Actor))
                BeaconPawn->DrawTeamBeacon(SceneNode);
        if (Viewport->bHitTesting)
            Viewport->PopHit(0);

        if (!Cast<UClient>(Viewport->GetOuter())->LightOpt)
        {
            Data->Unknown114 = 1;
            return;
        }
        if ((Actor->DrawType == 8 && Actor->StaticMesh) || (Actor->DrawType == 2 && Actor->Mesh))
        {
            Data->Unknown114 = Data->Unknown114 == -1 ? 1 : 0;
            if (!Actor->bStatic && (Data->Location - Actor->Location).SizeSquared() > 3.f)
            {
                Data->Location = Actor->Location;
                Data->Unknown114 = -1;
            }
        }
    }

    // 0x0003825e. the actor whose lighting this one borrows.
    AActor* FindLightingActor(AActor* Actor)
    {
        AActor* Result = Actor;
        while (Result->bUseLightingFromBase)
        {
            Result = Result->Base;
            if (!Result)
                break;
        }
        return Result;
    }

    // 0x001721df. picks the actor's lights and projectors and draws it.
    void RenderActorData(FLevelRenderState* State, FActorRenderData* Data)
    {
        FLevelSceneNode* SceneNode = State->SceneNode;
        FRenderInterface* RI = State->RI;
        UModel* Model = State->Model;
        AActor* Actor = Data->Actor;
        UBOOL bLitAny = Data->bTranslucent;
        TMemLink<FDynamicLight*>* Lighting = nullptr;
        TMemLink<FProjectorRenderInfo*>* ActorProjectors = nullptr;
        const FSphere Sphere = Data->BoundingSphere;

        do
        {
            if (Actor->DrawType == 0 || Actor->DrawType == 3 || Actor->DrawType == 1)
                break;
            AActor* LightActor = Actor;
            if (Actor->bUseLightingFromBase && Actor->Base)
                LightActor = FindLightingActor(Actor);
            if (LightActor->bUnlit)
                break;

            // static meshes that keep their lightmap skip the static lights
            UBOOL bSkipStaticLights = 0;
            if (Actor->DrawType == 8)
            {
                AMover* Mover = Cast<AMover>(Actor);
                if ((!Mover || Mover->bDynamicLightMover) && Actor->bStatic && !Actor->bLightChanged && !Actor->bDontBatch)
                    bSkipStaticLights = 1;
                else if (Mover && !Mover->bDynamicLightMover)
                    bSkipStaticLights = 1;
            }

            // port: a still actor skips its static lights because its light cache remembers them. when that item was
            // thrown out of the memory cache the lights are picked again, or the actor is drawn one frame without them.
            if (!Data->Unknown114)
            {
                FMemCache::FCacheItem* Item = nullptr;
                if (GCache.Get(static_cast<QWORD>(Actor->GetIndex()) * 0x100 + 0x30, Item))
                    Item->Unlock();
                else
                    Data->Unknown114 = -1;
            }

            GLightTag++;
            FDynamicLight* Picked[32];
            INT NumPicked = 0;
            FLOAT Nearest = 4096000000.f;
            FVector NearestDir(1.f, 0.f, 0.f);

            for (INT LeafIndex = 0; LeafIndex < Actor->Leaves.Num(); LeafIndex++)
            {
                const INT iLeaf = Actor->Leaves[LeafIndex];
                const FModelUnknownA4& Leaf = Model->UnknownA4[iLeaf];
                UObject** StaticLights = Leaf.Unknown4 == INDEX_NONE ? nullptr : &Model->UnknownAC[Leaf.Unknown4];
                FDynamicLight** DynamicLights = State->LeafLights[iLeaf];

                PortZoneEnter(PZ_ActorLights);
                for (INT Pass = 0; Pass < 2; Pass++)
                {
                    if (Pass == 0 && Leaf.Unknown4 == INDEX_NONE)
                        continue;
                    if (Pass == 1 && (!DynamicLights || !Actor->bUseDynamicLights))
                        continue;
                    while (NumPicked < 32)
                    {
                        AActor* LightOwner;
                        FDynamicLight* Light;
                        if (Pass == 0)
                        {
                            LightOwner = static_cast<AActor*>(*StaticLights++);
                            if (!LightOwner)
                                break;
                            Light = GetLightData(LightOwner);
                            if (!Data->Unknown114)
                                break;
                        }
                        else
                        {
                            Light = *DynamicLights++;
                            if (!Light)
                                break;
                            LightOwner = Light->Actor;
                        }
                        if (State->Client->LightEnvFlag)
                        {
                            const UBOOL bAllowed = Actor->Mesh ? LightOwner->bLightDynamicEnv : LightOwner->bLightStaticEnv;
                            if (!bAllowed)
                                continue;
                        }
                        if (Light->SortKey == GLightTag || (bSkipStaticLights && Pass != 1))
                            continue;
                        Light->SortKey = GLightTag;
                        bLitAny = 1;
                        if (LightOwner->bSpecialLit != Actor->bSpecialLit)
                            continue;
                        const FVector Delta = Light->Position - FVector(Sphere.X, Sphere.Y, Sphere.Z);
                        const FLOAT DistanceSquared = Delta | Delta;
                        const FLOAT Reach = Light->Radius + Sphere.W;
                        if (LightOwner->LightEffect == 19 || DistanceSquared <= Reach * Reach)
                            Picked[NumPicked++] = Light;
                        else if (NumPicked == 0 && DistanceSquared < Nearest)
                        {
                            Nearest = DistanceSquared;
                            NearestDir = Delta;
                        }
                    }
                }

                PortZoneLeave();
                if (Actor->bAcceptsProjectors)
                {
                    FPortZone PortProjectors(PZ_ActorProjectors);
                    for (FProjectorRenderInfo** Link = State->LeafProjectors[iLeaf]; Link && *Link; Link++)
                    {
                        FProjectorRenderInfo* Info = *Link;
                        bLitAny = 1;
                        AProjector* Projector = Info->Projector;
                        if ((!Projector->bProjectActor && Actor->Mesh) || (!Projector->bProjectStaticMesh && Actor->StaticMesh)
                            || Projector->IsActorExcluded(Actor))
                            continue;
                        UBOOL bListed = 0;
                        for (TMemLink<FProjectorRenderInfo*>* L = ActorProjectors; L && !bListed; L = L->Next)
                            bListed = L->Value == Info;
                        if (bListed)
                            continue;
                        const FVector Center = Data->BoundingBox.GetCenter();
                        const FVector Half = (Data->BoundingBox.Max - Data->BoundingBox.Min) * 0.5f;
                        UBOOL bInside = 1;
                        for (INT i = 0; i < 6 && bInside; i++)
                        {
                            const FPlane& P = Info->FrustumPlanes[i];
                            const FLOAT PushOut = Abs(Half.X * P.X) + Abs(Half.Y * P.Y) + Abs(Half.Z * P.Z);
                            bInside = PlaneDot(P, Center) >= -PushOut;
                        }
                        if (bInside)
                            PushLink(ActorProjectors, Info);
                    }
                }
            }

            Lighting = BuildActorLighting(SceneNode, Data, Sphere, Picked, NumPicked);
            if (!Lighting)
            {
                Data->Unknown0EC[0] = NearestDir.X;
                Data->Unknown0EC[1] = NearestDir.Y;
                Data->Unknown0EC[2] = NearestDir.Z;
            }
        } while (0);

        // pc (engine 0x104d95a0): not in a wireframe view
        const UBOOL bBatch = bLitAny && Actor->DrawType == 8 && Actor->bStatic && !Actor->Projectors.Num()
            && !ViewportIsWire(SceneNode->Viewport)
            && !ActorProjectors && !Lighting && State->Level->Engine->UseStaticMeshBatching && Actor->StaticSectionBatches.Num();
        if (bBatch)
            AddStaticMeshToBatches(&State->Batches, Data, SceneNode, RI);
        else
        {
            RI->PushState(0x8000000e);
            RI->SetCullMode(static_cast<ECullMode>(SceneNode->Determinant * Data->Determinant < 0.f ? 1 : 0));
            RenderActorToScene(Data, SceneNode, Lighting, ActorProjectors, RI);
            RI->PopState(0);
        }
    }


    // 0x0019ab6a. a batch's indices sorted back to front for this frame, vtable 0x003df8f0.
    class FSortedBatchIndices : public FIndexBuffer
    {
    public:
        FSortedBatchIndices(FStaticMeshBatch* InBatch, INT* InElements, INT InNumElements, const FVector& InViewOrigin)
            : Batch(InBatch), Elements(InElements), NumElements(InNumElements), ViewOrigin(InViewOrigin), Size(0)
        {
            for (INT i = 0; i < NumElements; i++)
                Size += Batch->Elements[Elements[i]].NumTriangles * 6;
        }

        INT GetSize() override { return Size; }
        void GetContents(void* Data) override;
        INT GetIndexSize() override { return sizeof(_WORD); }

    private:
        FStaticMeshBatch* Batch;
        INT* Elements;
        INT NumElements;
        FVector ViewOrigin;
        INT Size;
    };

    // 0x0019b531. far actors keep their order, near ones sort back to front.
    void FSortedBatchIndices::GetContents(void* Data)
    {
        _WORD* Out = static_cast<_WORD*>(Data);
        for (INT e = 0; e < NumElements; e++)
        {
            const FStaticMeshBatchElement& Element = Batch->Elements[Elements[e]];
            FActorRenderData* RenderData = GetRenderData(Element.Actor);
            UStaticMesh* Mesh = Element.Actor->StaticMesh;
            const FStaticMeshSection& Section = Mesh->Sections[Element.iSection];
            const _WORD* In = &Mesh->IndexBuffer.Indices[Section.FirstIndex];
            const _WORD Base = static_cast<_WORD>(Element.MinIndex - Section.MinVertexIndex);
            const UBOOL bFront = RenderData->Determinant >= 0.f;
            const FVector ToSphere = FVector(RenderData->BoundingSphere.X, RenderData->BoundingSphere.Y, RenderData->BoundingSphere.Z) - ViewOrigin;
            if ((ToSphere | ToSphere) >= 67108864.f)
            {
                for (INT t = 0; t < Section.NumPrimitives; t++, In += 3, Out += 3)
                {
                    Out[0] = In[bFront ? 0 : 2] + Base;
                    Out[1] = In[1] + Base;
                    Out[2] = In[bFront ? 2 : 0] + Base;
                }
                continue;
            }

            FMemMark Mark(GMem);
            const FVector LocalView = RenderData->WorldToLocal.TransformFVector(ViewOrigin);
            auto* Triangles = reinterpret_cast<FSortedTriangle*>(GMem.PushBytes(Section.NumTriangles * sizeof(FSortedTriangle), 16));
            const auto DistanceKey = [&](INT iVertex)
            {
                const FVector Delta = Mesh->VertexStream.Vertices[iVertex].Position - LocalView;
                return appRound(Delta | Delta);
            };
            for (INT t = 0; t < Section.NumTriangles; t++, In += 3)
            {
                FSortedTriangle& Triangle = Triangles[t];
                Triangle.Index[0] = In[0];
                Triangle.Index[1] = In[1];
                Triangle.Index[2] = In[2];
                INT Key = DistanceKey(In[2]);
                const INT Middle = DistanceKey(In[1]);
                if (Key <= Middle)
                    Key = Middle;
                const INT First = DistanceKey(In[0]);
                if (Key <= First)
                    Key = First;
                Triangle.Key = Key;
            }
            // pc (engine 0x104b28c0): the C library's qsort, called directly
            PCQsort(Triangles, Section.NumTriangles, sizeof(FSortedTriangle), CompareSortedTriangles);
            for (INT t = 0; t < Section.NumTriangles; t++, Out += 3)
            {
                const FSortedTriangle& Triangle = Triangles[t];
                Out[0] = static_cast<_WORD>(Triangle.Index[bFront ? 0 : 2]) + Base;
                Out[1] = static_cast<_WORD>(Triangle.Index[1]) + Base;
                Out[2] = static_cast<_WORD>(Triangle.Index[bFront ? 2 : 0]) + Base;
            }
            Mark.Pop();
        }
    }

    // 0x0019abd5. draws the frame's batches, unsorted ones first.
    void RenderStaticMeshBatches(FLevelRenderState* State, FLevelSceneNode* SceneNode, FRenderInterface* RI)
    {
        FStaticMeshBatchList& List = State->Batches;
        UViewport* Viewport = SceneNode->Viewport;
        RI->SetTransform(TT_LocalToWorld, FMatrix::Identity);
        RI->SetCullMode(CM_CW);
        const UBOOL bReportUploads = !Viewport->Unknown18C && State->Client->ReportDynamicUploads;

        for (INT i = 0; i < List.NumBatches; i++)
        {
            const INT iBatch = List.Batches[i];
            FStaticMeshBatch& Batch = List.Level->StaticMeshBatches[iBatch];
            if (Batch.bSorted)
                continue;
            RI->EnableLighting(0, ViewportHasDynamicLights(Viewport), 1, nullptr, Viewport->Actor->RendMap == 7, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
            RI->SetMaterial(Batch.Material, nullptr, nullptr, nullptr);
            FVertexStream* Stream = &Batch.Vertices;
            const INT Uploaded = RI->SetVertexStreams(VS_FixedFunction, &Stream, 1);
            if (Uploaded && bReportUploads)
                GLog->Logf(TEXT("Uploading Unsorted Batch: Index=[%u] Size=[%u]"), i, Uploaded);
            RI->SetIndexBuffer(&Batch.Indices, 0);
            for (INT e = 0; e < List.NumElements[iBatch]; e++)
            {
                const FStaticMeshBatchElement& Element = Batch.Elements[List.BatchElements[iBatch][e]];
                RI->DrawPrimitive(PT_TriangleList, Element.FirstIndex, Element.NumTriangles, Element.MinIndex, Element.MaxIndex);
            }
        }

        for (INT i = 0; i < List.NumBatches; i++)
        {
            const INT iBatch = List.Batches[i];
            FStaticMeshBatch& Batch = List.Level->StaticMeshBatches[iBatch];
            if (!Batch.bSorted)
                continue;
            RI->EnableLighting(0, ViewportHasDynamicLights(Viewport), 1, nullptr, Viewport->Actor->RendMap == 7, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
            RI->SetMaterial(Batch.Material, nullptr, nullptr, nullptr);
            FVertexStream* Stream = &Batch.Vertices;
            FSortedBatchIndices Indices(&Batch, List.BatchElements[iBatch], List.NumElements[iBatch], SceneNode->ViewOrigin);
            const INT Uploaded = RI->SetVertexStreams(VS_FixedFunction, &Stream, 1);
            if (Uploaded && bReportUploads)
                GLog->Logf(TEXT("Uploading Sorted Batch: Index=[%u] Size=[%u]"), i, Uploaded);
            INT FirstIndex = RI->SetDynamicIndexBuffer(&Indices, 0);
            for (INT e = 0; e < List.NumElements[iBatch]; e++)
            {
                const FStaticMeshBatchElement& Element = Batch.Elements[List.BatchElements[iBatch][e]];
                RI->DrawPrimitive(PT_TriangleList, FirstIndex, Element.NumTriangles, Element.MinIndex, Element.MaxIndex);
                FirstIndex += Element.NumTriangles * 3;
            }
        }

        List.NumBatches = 0;
        memset(List.BatchElements, 0, List.Level->StaticMeshBatches.Num() * sizeof(INT*));
    }

    // what a hit test reports for a bsp surface. 0x10 bytes on the xbox, with a vtable where the first field is.
    struct FBspSurfHit
    {
        INT Unknown0;
        INT Unknown4;
        INT Unknown8;
        INT iSurf;
    };

    // the triangle fans of a draw list's nodes. xbox vtable 0x003dfb38.
    class FBspIndexBuffer : public FIndexBuffer
    {
    public:
        FBspDrawList* List;
        _WORD MinIndex;
        _WORD MaxIndex;

        // 0x001a479f
        explicit FBspIndexBuffer(FBspDrawList* InList) : List(InList), MinIndex(0x7fff), MaxIndex(0)
        {
            CacheId = MakeCacheId(RRT_IndexBuffer);
        }
        // 0x001a4801
        INT GetSize() override { return List->NumTriangles * 3 * sizeof(_WORD); }
        // 0x001a4811
        void GetContents(void* Data) override
        {
            _WORD* Out = static_cast<_WORD*>(Data);
            for (INT i = 0; i < List->NumNodes; i++)
            {
                const FBspNode& Node = List->Model->Nodes[List->Nodes[i]];
                if (!Node.NumVertices)
                    continue;
                for (INT v = 2; v < Node.NumVertices; v++)
                {
                    *Out++ = static_cast<_WORD>(Node.iFirstVertex);
                    *Out++ = static_cast<_WORD>(Node.iFirstVertex + v);
                    *Out++ = static_cast<_WORD>(Node.iFirstVertex + v - 1);
                }
                MinIndex = Min<_WORD>(MinIndex, static_cast<_WORD>(Node.iFirstVertex));
                MaxIndex = Max<_WORD>(MaxIndex, static_cast<_WORD>(Node.iFirstVertex + Node.NumVertices - 1));
            }
        }
        // 0x001a480d
        INT GetIndexSize() override { return sizeof(_WORD); }
    };

    // the solid colour material the lighting view modes draw with
    UShader* GLightingModeShader = nullptr;
    // pc (engine 0x108adae0)
    UShader* GBspWireShader = nullptr;

    // 0x001a48b2. the 2D falloff of a dynamic light on a surface: white in the middle, black at the edge. vtable 0x003dfb58.
    class FLightAttenuationTexture : public FTexture
    {
    public:
        explicit FLightAttenuationTexture(INT InSize) : Size(InSize) { CacheId = MakeCacheId(RRT_Texture); }

        INT GetWidth() override { return Size; }
        INT GetHeight() override { return Size; }
        INT GetFirstMip() override { return 0; }
        INT GetNumMips() override { return 1; }
        BYTE GetFormat() override { return 5; }
        BYTE GetUClamp() override { return 1; }
        BYTE GetVClamp() override { return 1; }
        void* GetRawTextureData(INT MipIndex) override { return nullptr; }
        // 0x001a4916
        UBOOL GetTextureData(INT MipIndex, void* Dest, INT DestStride, BYTE DestFormat, UBOOL ColoredMips, UBOOL UnloadMip) override
        {
            DWORD* Out = static_cast<DWORD*>(Dest);
            const FLOAT Center = (Size - 1) * 0.5f;
            const FLOAT Radius = (Size - 2) - Center;
            for (INT y = 0; y < Size; y++)
            {
                const FLOAT DY = (y - Center) * (y - Center);
                for (INT x = 0; x < Size; x++, Out++)
                {
                    const FLOAT DX = x - Center;
                    const FLOAT Distance = appSqrt(DX * DX + DY);
                    if (Distance >= Radius)
                        *Out = 0;
                    else
                    {
                        const FLOAT Value = (1.f - Distance / Radius) * 0.5f;
                        const FColor Color{ FPlane(Value, Value, Value, Value) };
                        memcpy(Out, &Color, sizeof(DWORD));
                    }
                }
            }
            return 1;
        }
        void UnloadRawTextureData(INT MipIndex) override {}
        UTexture* GetUTexture() override { return nullptr; }

    private:
        INT Size;
    };

    // 0x001a4a85. the polygons a light touches, with the falloff in texture 1. vtable 0x003dfba8.
    class FBspLightStream : public FVertexStream
    {
    public:
        FBspLightStream(FBspLightDrawList* InList, FDynamicLight* InLight) : List(InList), Light(InLight)
        {
            CacheId = MakeCacheId(RRT_VertexStream);
            if (Light->Actor->LightCone)
                BuildSpotMatrix();
        }

        INT GetStride() override { return 0x24; }
        INT GetSize() override { return List->NumTriangles * 0x6c; }
        // 0x001a4b03
        INT GetComponents(FVertexComponent* Components) override
        {
            Components[0] = { CT_Float3, FVF_Position };
            Components[1] = { CT_Color, FVF_Diffuse };
            Components[2] = { CT_Float2, FVF_TexCoord0 };
            Components[3] = { CT_Float3, FVF_TexCoord1 };
            return 4;
        }
        // 0x001a4b50
        void GetStreamData(void* Dest) override;

    private:
        // 0x001a3a2f. world space to the cone's projected texture coordinates.
        void BuildSpotMatrix()
        {
            AActor* Actor = Light->Actor;
            const FLOAT Tangent = tanf(Actor->LightCone * 0.008726646f);
            const FCoords Axes = GMath.UnitCoords / Actor->Rotation;
            FCoords View;
            View.Origin = Actor->Location - Axes.XAxis * (32.f / Tangent);
            View.XAxis = Axes.YAxis;
            View.YAxis = FVector(0.f, 0.f, 0.f) - Axes.ZAxis;
            View.ZAxis = Axes.XAxis;
            ViewMatrix = View.Matrix();

            const FLOAT Scale = 0.5f / Tangent;
            FMatrix Projection;
            memset(&Projection, 0, sizeof(Projection));
            Projection.M[0][0] = Scale;
            Projection.M[1][1] = Scale;
            Projection.M[2][0] = 0.5f;
            Projection.M[2][1] = 0.5f;
            Projection.M[2][2] = 1.f;
            Projection.M[3][3] = 1.f;
            SpotMatrix = ViewMatrix * Projection;
        }

        FBspLightDrawList* List;
        FDynamicLight* Light;
        FMatrix SpotMatrix{};  // 0x18
        FMatrix ViewMatrix{};  // 0x58
    };

    void FBspLightStream::GetStreamData(void* Dest)
    {
        FLOAT* Out = static_cast<FLOAT*>(Dest);
        UModel* Model = List->Model;
        const FBspVertex* Vertices = &Model->Sections[List->iSection].VertexStream.Vertices[0];
        const FLOAT RadiusSquared = Light->Radius * Light->Radius;
        for (INT n = 0; n < List->NumNodes; n++)
        {
            const FBspNode& Node = Model->Nodes[List->Nodes[n]];
            const FLOAT Distance = Node.Plane | Light->Position;
            const FLOAT Height = Distance - Node.Plane.W;
            const FLOAT Extent = appSqrt(RadiusSquared - Height * Height);
            const FLOAT Fade = appSqrt(1.f - Abs(Height) / Light->Radius);
            FColor Color{ FPlane(Light->Color.X * Fade, Light->Color.Y * Fade, Light->Color.Z * Fade, Light->Color.W * Fade) };
            Color.A = 0xff;
            Color = RenderColor(Color);
            FVector AxisX, AxisY;
            FVector(Node.Plane).FindBestAxisVectors(AxisX, AxisY);

            const auto Emit = [&](const FBspVertex& Vertex)
            {
                Out[0] = Vertex.Position.X;
                Out[1] = Vertex.Position.Y;
                Out[2] = Vertex.Position.Z;
                memcpy(&Out[3], &Color, sizeof(DWORD));
                Out[4] = Vertex.U;
                Out[5] = Vertex.V;
                if (Light->Actor->LightCone)
                {
                    const FVector T = SpotMatrix.TransformFVector(Vertex.Position);
                    Out[6] = T.X;
                    Out[7] = T.Y;
                    Out[8] = T.Z;
                }
                else
                {
                    const FVector Delta = Vertex.Position - Light->Position;
                    const FLOAT Scale = Extent * 2.f;
                    Out[6] = (AxisX | Delta) / Scale + 0.5f;
                    Out[7] = (AxisY | Delta) / Scale + 0.5f;
                    Out[8] = 1.f;
                }
                Out += 9;
            };
            const INT First = Node.iFirstVertex;
            for (INT t = 0; t < Node.NumVertices - 2; t++)
            {
                Emit(Vertices[First]);
                Emit(Vertices[First + t + 2]);
                Emit(Vertices[First + t + 1]);
            }
        }
    }

    // 0x004db528, 0x004db524, 0x004db50c: the materials the pass draws with
    UFinalBlend* GLightPassBlend = nullptr;
    UProxyBitmapMaterial* GLightPassWhite = nullptr;
    UCombiner* GLightPassCombiner = nullptr;
    // 0x004db510: a white texture for the lighting view
    FSolidColorTexture GLightPassWhiteTexture(FColor(0xff, 0xff, 0xff, 0xff));
    // 0x004db52c
    FLightAttenuationTexture GLightAttenuation(0x40);

    // 0x001a5817. adds a dynamic light on top of a section's surfaces.
    void RenderBspLightPass(FBspLightDrawList* List, FLevelSceneNode* SceneNode, FRenderInterface* RI)
    {
        if (List->NumTriangles < 1)
            return;
        const FBspSection& Section = List->Model->Sections[List->iSection];
        RI->PushState(0x8000000e);
        FDynamicLight* Light = List->Light;
        const BYTE LightEffect = Light->Actor->LightEffect;
        if (LightEffect == 0 || LightEffect == 13 || LightEffect == 20)
        {
            if (!GLightPassBlend)
            {
                GLightPassBlend = static_cast<UFinalBlend*>(UObject::StaticConstructObject(UFinalBlend::StaticClass()));
                GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GLightPassBlend));
                GLightPassBlend->ZWrite = 0;
            }
            GLightPassBlend->AlphaTest = 0;
            GLightPassBlend->AlphaRef = 0;

            if (SceneNode->Viewport->Actor->RendMap == 7)
            {
                if (!GLightPassWhite)
                {
                    GLightPassWhite = static_cast<UProxyBitmapMaterial*>(UObject::StaticConstructObject(UProxyBitmapMaterial::StaticClass()));
                    GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GLightPassWhite));
                    GLightPassWhite->SetTextureInterface(&GLightPassWhiteTexture);
                }
                GLightPassBlend->FrameBufferBlending = 4;
                GLightPassBlend->Material = GLightPassWhite;
            }
            else
            {
                UMaterial* Material = Section.Material;
                UShader* Shader = Cast<UShader>(Material);
                UTexture* Texture = Cast<UTexture>(Material);
                UFinalBlend* FinalBlend = Cast<UFinalBlend>(Material);
                UMaterial* Diffuse = Material;
                UMaterial* Mask = nullptr;
                if (Shader)
                {
                    Diffuse = Shader->Diffuse;
                    if (Shader->Opacity)
                    {
                        GLightPassBlend->FrameBufferBlending = 6;
                        Mask = Shader->Opacity;
                    }
                    else
                        GLightPassBlend->FrameBufferBlending = 4;
                    if (Shader->OutputBlending == 1)
                        GLightPassBlend->FrameBufferBlending = 4;
                }
                else if (Texture)
                {
                    if (Texture->bAlphaTexture)
                    {
                        GLightPassBlend->FrameBufferBlending = 6;
                        Mask = Texture;
                    }
                    else
                    {
                        if (Texture->bMasked)
                        {
                            GLightPassBlend->AlphaTest = 1;
                            GLightPassBlend->AlphaRef = 0x7f;
                            Mask = Texture;
                        }
                        GLightPassBlend->FrameBufferBlending = 4;
                    }
                }
                else if (FinalBlend)
                {
                    Diffuse = FinalBlend->Material;
                    if (FinalBlend->FrameBufferBlending == 2)
                    {
                        GLightPassBlend->FrameBufferBlending = 6;
                        Mask = Diffuse;
                    }
                    else
                        GLightPassBlend->FrameBufferBlending = 4;
                    GLightPassBlend->AlphaTest = FinalBlend->AlphaTest;
                    GLightPassBlend->AlphaRef = FinalBlend->AlphaRef;
                }
                else if (!Material)
                    Diffuse = static_cast<UMaterial*>(UMaterial::StaticClass()->GetDefaultObject())->DefaultMaterial;

                GLightPassBlend->MaterialCacheFlags = 0;
                if (GLightPassBlend->Material != Diffuse)
                {
                    GLightPassBlend->MaterialCacheFlags = 0x40000000;
                    GLightPassBlend->Material = Diffuse;
                }
                if (Mask && Mask != Diffuse)
                {
                    if (!GLightPassCombiner)
                    {
                        GLightPassCombiner = static_cast<UCombiner*>(UObject::StaticConstructObject(UCombiner::StaticClass()));
                        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GLightPassCombiner));
                    }
                    if (GLightPassCombiner->Material1 != Diffuse)
                    {
                        GLightPassBlend->MaterialCacheFlags = 0x40000000;
                        GLightPassCombiner->Material1 = Diffuse;
                    }
                    if (GLightPassCombiner->Mask != Mask)
                    {
                        GLightPassBlend->MaterialCacheFlags = 0x40000000;
                        GLightPassCombiner->Mask = Mask;
                    }
                    GLightPassCombiner->CombineOperation = 0;
                    GLightPassCombiner->AlphaOperation = 0;
                    GLightPassBlend->Material = GLightPassCombiner;
                }
            }

            FBspLightStream Stream(List, Light);
            if (!Light->Actor->LightCone)
                RI->EnableLighting(0, 1, 1, &GLightAttenuation, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
            else
                RI->EnableLighting(0, 1, 1, &GLightAttenuation, 0, FSphere(nullptr, 0), 1);
            GLightPassBlend->MaterialCacheFlags |= 0x20000000;
            RI->SetMaterial(GLightPassBlend, nullptr, nullptr, nullptr);
            const INT FirstVertex = RI->SetDynamicStream(VS_FixedFunction, &Stream);
            RI->SetIndexBuffer(nullptr, 0);
            RI->DrawPrimitive(PT_TriangleList, FirstVertex, List->NumTriangles, INDEX_NONE, INDEX_NONE);
        }
        RI->PopState(0);
    }

    // a hue for the debug colour views: the 8 bit id, three ways
    FPlane DebugHue(INT Id)
    {
        const FLOAT Scale = 1.f / 256.f;
        return FPlane((Id * 0x43 & 0xff) * Scale, (Id * 0x5b & 0xff) * Scale, (Id * -0x39 & 0xff) * Scale, 0.f);
    }

    // the debug colour of one node in rendmap 2, 3 and 4
    FPlane NodeDebugColor(FBspDrawList* List, FLevelSceneNode* SceneNode, const FBspSection& Section, INT iNode, const FBspNode& Node, INT RendMap)
    {
        if (RendMap == 3)
            return DebugHue(Section.Material ? Section.Material->GetIndex() : 0);
        if (RendMap != 2 || !SceneNode->Model->NumZones)
            return FPlane(1.f, 1.f, 1.f, 0.f);
        const BYTE Zone = Node.iZone[PlaneDot(List->Model->Surfs[Node.iSurf].Plane, SceneNode->ViewOrigin) >= 0.f ? 1 : 0];
        const FPlane Hue = Zone ? DebugHue(Zone) : FPlane(1.f, 1.f, 1.f, 0.f);
        const FLOAT Brightness = (iNode & 7) * 0.0625f + 0.5f;
        return FPlane(Hue.X * Brightness, Hue.Y * Brightness, Hue.Z * Brightness, 0.f);
    }

    // 0x001a5ec9, pc (engine 0x104b7ca0). draws a section's nodes, then its light passes and selection.
    void RenderBspDrawList(FBspSectionDrawList* List, FLevelSceneNode* SceneNode, FRenderInterface* RI)
    {
        if (List->NumTriangles <= 0)
            return;
        UModel* Model = List->Model;
        UViewport* Viewport = SceneNode->Viewport;
        FBspSection& Section = Model->Sections[List->iSection];
        RI->PushState(0x8000000e);
        UBOOL bBatched = !Viewport->bHitTesting;
        const INT RendMap = Viewport->Actor->RendMap;

        FBaseTexture* LightMap = nullptr;
        if (ViewportHasDynamicLights(Viewport) && !(Section.PolyFlags & 0x400000)
            && Section.iLightMapTexture != INDEX_NONE && Section.iLightMapTexture < Model->LightMapTextures.Num())
        {
            FLightMapTexture& Texture = Model->LightMapTextures[Section.iLightMapTexture];
            LightMap = &Texture;
            if (Viewport->RenDev->UseCompressedLightmaps && Texture.StaticTexture.Revision == Texture.Revision)
                LightMap = &Texture.StaticTexture;
        }

        FVertexStream* Stream = &Section.VertexStream;
        RI->SetVertexStreams(VS_FixedFunction, &Stream, 1);

        if (ViewportIsWire(Viewport))
        {
            // pc (engine 0x104b7ca0) and xbox: a wire view draws the nodes with a wireframe shader and no lighting. only
            // the pc's IsWire can be true.
            if (!GBspWireShader)
            {
                GBspWireShader = static_cast<UShader*>(UObject::StaticConstructObject(UShader::StaticClass()));
                GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GBspWireShader));
                GBspWireShader->Wireframe = 1;
            }
            RI->SetMaterial(GBspWireShader);
        }
        else if (RendMap == 2 || RendMap == 3 || RendMap == 4)
        {
            if (!GLightingModeShader)
            {
                GLightingModeShader = static_cast<UShader*>(UObject::StaticConstructObject(UShader::StaticClass()));
                GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GLightingModeShader));
            }
            RI->EnableLighting(1, 0, 0, nullptr, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
            RI->SetMaterial(GLightingModeShader);
            bBatched = 0;
        }
        else
        {
            RI->EnableLighting(0, 0, 1, LightMap, RendMap == 7, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
            Section.Material->CachedType = 0x80000000;
            RI->SetMaterial(Section.Material);
        }

        FBspIndexBuffer Indices(List);
        const INT BaseIndex = RI->SetDynamicIndexBuffer(&Indices, 0);
        if (Section.PolyFlags & 0x4000100)
            RI->SetCullMode(CM_None);

        if (bBatched)
            RI->DrawPrimitive(PT_TriangleList, BaseIndex, List->NumTriangles, Indices.MinIndex, Indices.MaxIndex);
        else
        {
            INT Offset = 0;
            for (INT i = 0; i < List->NumNodes; i++)
            {
                const INT iNode = List->Nodes[i];
                const FBspNode& Node = Model->Nodes[iNode];
                if (RendMap == 2 || RendMap == 3 || RendMap == 4)
                    RI->SetAmbientLight(FColor(NodeDebugColor(List, SceneNode, Section, iNode, Node, RendMap)));
                if (Viewport->bHitTesting)
                {
                    const FBspSurfHit Hit{ 0, 0, 0, Node.iSurf };
                    Viewport->PushHit(&Hit, sizeof(Hit));
                }
                RI->DrawPrimitive(PT_TriangleList, BaseIndex + Offset, Node.NumVertices - 2, Indices.MinIndex, Indices.MaxIndex);
                if (Viewport->bHitTesting)
                    Viewport->PopHit(0);
                Offset += (Node.NumVertices - 2) * 3;
            }
        }

        if (!Viewport->bHitTesting)
        {
            if (ViewportHasDynamicLights(Viewport) && !(Section.PolyFlags & 0x400000))
                for (TMemLink<FBspLightDrawList*>* Link = List->LightLists; Link; Link = Link->Next)
                    RenderBspLightPass(Link->Value, SceneNode, RI);

            if ((Section.PolyFlags & 0x2000000) && (Viewport->Actor->ShowFlags & 0x20000))
            {
                static FSolidColorTexture Texture(FColor(0x0a, 0x05, 0x3c, 0xff));
                static UProxyBitmapMaterial* Proxy = nullptr;
                static UFinalBlend* Blend = nullptr;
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
                    Blend->FrameBufferBlending = 6;
                    Blend->ZWrite = 0;
                }
                RI->EnableLighting(0, 0, 0, nullptr, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
                RI->SetMaterial(Blend);
                RI->DrawPrimitive(PT_TriangleList, BaseIndex, List->NumTriangles, Indices.MinIndex, Indices.MaxIndex);
            }
        }
        RI->PopState(0);
    }

    // 0x001a5cb1. marks where a child view shows through this section.
    void RenderBspStencilList(FBspStencilDrawList* List, FLevelSceneNode* SceneNode, FRenderInterface* RI)
    {
        if (List->NumTriangles <= 0)
            return;
        RI->PushState(0x8000000e);
        static FSolidColorTexture Texture(FColor(0x80, 0x80, 0x80, 0xff));
        static UProxyBitmapMaterial* Proxy = nullptr;
        static UFinalBlend* Blend = nullptr;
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
            Blend->FrameBufferBlending = 0;
            Blend->ZWrite = 1;
            Blend->TwoSided = 1;
        }
        RI->EnableLighting(0, 0, 0, nullptr, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
        RI->SetMaterial(Blend);
        if (SceneNode->StencilMask)
            RI->SetStencilOp(6, SceneNode->StencilMask, SceneNode->StencilMask, 1, 1, 3, List->StencilMask);
        else
        {
            const DWORD WriteMask = List->StencilMask;
            const DWORD Depth = SceneNode->Viewport->Actor && SceneNode->Viewport->Actor->RendMap == 8 ? 0xf : 0;
            RI->SetStencilOp(3, ~Depth & ~WriteMask, ~Depth & ~WriteMask, 1, 1, 3, WriteMask);
        }
        FVertexStream* Stream = &List->Model->Sections[List->iSection].VertexStream;
        RI->SetVertexStreams(VS_FixedFunction, &Stream, 1);
        FBspIndexBuffer Indices(List);
        const INT BaseIndex = RI->SetDynamicIndexBuffer(&Indices, 0);
        RI->DrawPrimitive(PT_TriangleList, BaseIndex, List->NumTriangles, Indices.MinIndex, Indices.MaxIndex);
        RI->PopState(0);
    }

    // 0x0019a824. the vertices of a projector batch.
    class FProjectorBatchVertices : public FVertexStream
    {
    public:
        FProjectorBatchVertices(FProjectorBatch* InBatch, INT InSize)
            : Batch(InBatch), Size(InSize), Stride(InBatch->BaseMaterial ? 0x24 : 0x1c) {}

        INT GetStride() override { return Stride; }
        INT GetSize() override { return Size; }
        // 0x0019a85e
        INT GetComponents(FVertexComponent* Components) override
        {
            Components[0] = { CT_Float3, FVF_Position };
            Components[1] = { CT_Color, FVF_Diffuse };
            Components[2] = { CT_Float3, FVF_TexCoord0 };
            if (!Batch->BaseMaterial)
                return 3;
            Components[3] = { CT_Float2, FVF_TexCoord1 };
            return 4;
        }
        // 0x0019a893
        void GetStreamData(void* Dest) override
        {
            BYTE* Out = static_cast<BYTE*>(Dest);
            FProjectorPrimitiveChunk* Chunk = Batch->First;
            INT Slot = 0;
            for (INT i = 0; i < Batch->NumPrimitives; i++)
            {
                FProjectorPrimitive* Primitive = Chunk->Items[Slot];
                Primitive->GetVertices(Out);
                Out += Primitive->NumVertices * Stride;
                if (++Slot >= FProjectorPrimitiveChunk::MaxItems)
                {
                    Chunk = Chunk->Next;
                    Slot = 0;
                }
            }
        }

    private:
        FProjectorBatch* Batch;
        INT Size;
        INT Stride;
    };

    // 0x0019af66. the indices of a projector batch.
    class FProjectorBatchIndices : public FIndexBuffer
    {
    public:
        FProjectorBatchIndices(FProjectorBatch* InBatch, INT InSize) : Batch(InBatch), Size(InSize) {}

        INT GetSize() override { return Size; }
        // 0x0019af92
        void GetContents(void* Data) override
        {
            _WORD* Out = static_cast<_WORD*>(Data);
            FProjectorPrimitiveChunk* Chunk = Batch->First;
            INT Slot = 0;
            _WORD BaseVertex = 0;
            for (INT i = 0; i < Batch->NumPrimitives; i++)
            {
                FProjectorPrimitive* Primitive = Chunk->Items[Slot];
                Primitive->GetIndices(Out, BaseVertex);
                Out += Primitive->NumIndices;
                BaseVertex = static_cast<_WORD>(BaseVertex + Primitive->NumVertices);
                if (++Slot >= FProjectorPrimitiveChunk::MaxItems)
                {
                    Chunk = Chunk->Next;
                    Slot = 0;
                }
            }
        }
        INT GetIndexSize() override { return sizeof(_WORD); }

    private:
        FProjectorBatch* Batch;
        INT Size;
    };

    // 0x004db4dc: the material a batch draws with
    UProjectorMaterial* GProjectorBatchMaterial = nullptr;

    // 0x0019ba28
    void RenderProjectorBatch(FProjectorBatch* Batch, FLevelSceneNode* SceneNode, FRenderInterface* RI)
    {
        if (!GProjectorBatchMaterial)
        {
            GProjectorBatchMaterial = static_cast<UProjectorMaterial*>(UObject::StaticConstructObject(UProjectorMaterial::StaticClass()));
            GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GProjectorBatchMaterial));
            GProjectorBatchMaterial->bStaticProjector = 1;
        }
        UProjectorMaterial* Material = GProjectorBatchMaterial;
        if (Material->Projected != Batch->Material)
        {
            Material->MaterialCacheFlags = 0x40000000;
            Material->Projected = Batch->Material;
        }
        if (Material->BaseMaterial != Batch->BaseMaterial)
        {
            Material->MaterialCacheFlags = 0x40000000;
            Material->BaseMaterial = Batch->BaseMaterial;
        }
        if (Material->BaseMaterialBlending != Batch->MaterialBlending)
        {
            Material->MaterialCacheFlags = 0x40000000;
            Material->BaseMaterialBlending = static_cast<BYTE>(Batch->MaterialBlending);
        }
        if (Material->FrameBufferBlending != Batch->FrameBufferBlending)
        {
            Material->MaterialCacheFlags = 0x40000000;
            Material->FrameBufferBlending = static_cast<BYTE>(Batch->FrameBufferBlending);
        }
        UShadowBitmapMaterial* Shadow = Cast<UShadowBitmapMaterial>(Batch->Material);
        if (Shadow && Shadow->Dirty)
            Material->MaterialCacheFlags = 0x40000000;
        Material->bStaticProjector = 1;
        Material->bTwoSided = Batch->bTwoSided ? 1 : 0;

        RI->PushState(0x8000000e);
        RI->EnableLighting(0, 1, 0, nullptr, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
        RI->SetMaterial(Material, nullptr, nullptr, nullptr);
        RI->SetZBias(1);
        FProjectorBatchVertices Vertices(Batch, Batch->VertexBytes);
        FProjectorBatchIndices Indices(Batch, Batch->IndexBytes);
        const INT BaseVertex = RI->SetDynamicStream(VS_FixedFunction, &Vertices);
        const INT FirstIndex = RI->SetDynamicIndexBuffer(&Indices, BaseVertex);
        RI->DrawPrimitive(PT_TriangleList, FirstIndex, static_cast<DWORD>(Batch->IndexBytes) / 6, 0, Batch->VertexBytes / Batch->Stride - 1);
        RI->PopState(0);
    }

    // starts or ends the actor's occlusion query around its draw
    void BeginActorQuery(FLevelSceneNode* SceneNode, FActorRenderData* Data)
    {
        if (!SceneNode->CanUseHardwareOcclusion())
            return;
        UViewport* Viewport = SceneNode->Viewport;
        if (MaskVisible(Data->QueryMask, FindSlot(Data->Viewports, Viewport)))
            Viewport->RI->BeginOcclusionQuery();
    }

    void EndActorQuery(FLevelSceneNode* SceneNode, FActorRenderData* Data)
    {
        UViewport* Viewport = SceneNode->Viewport;
        if (!SceneNode->CanUseHardwareOcclusion() || !MaskVisible(Data->QueryMask, FindSlot(Data->Viewports, Viewport)))
        {
            SetMaskBit(Data->VisibleMask, FindSlot(Data->Viewports, Viewport), 1);
            return;
        }
        const INT TrackerSlot = FindSlot(GOcclusion.Viewports, Viewport);
        const _WORD Index = static_cast<_WORD>(GNextQueryIndex);
        GNextQueryIndex = (GNextQueryIndex + 1) % 0x1000;
        FOcclusionQuery* Query = AllocateQuery();
        Query->Next = GOcclusion.Pending[TrackerSlot];
        Query->Actor = Data;
        Query->Projector = nullptr;
        Query->Index = Index;
        GOcclusion.Pending[TrackerSlot] = Query;
        Data->Queries[FindSlot(Data->Viewports, Viewport)] = Query;
        Viewport->RI->EndOcclusionQuery(Index);
    }

    // as 0x001a50b3 and 0x001a5ec9, with a one node list
    void RenderTranslucentNode(FLevelRenderState* State, FTranslucentDraw* Draw, FLevelSceneNode* SceneNode, FRenderInterface* RI)
    {
        FBspSectionDrawList List(State->Model);
        List.iSection = State->Model->Nodes[Draw->iNode].iSection;
        List.Nodes = &Draw->iNode;
        List.AddLitNode(Draw->iNode, Draw->Lights, Draw->NumLights, Draw->Projectors, Draw->NumProjectors, SceneNode);
        RenderBspDrawList(&List, SceneNode, RI);
    }

    void RenderActorWithQuery(FLevelRenderState* State, FActorRenderData* Data)
    {
        // port: each actor's whole render by class, for the profile's "time by actors" line
        FPortZone PortZone(PZ_Actors, Data->Actor ? Data->Actor->GetClass()->GetFName().GetIndex() : 0, 0);
        BeginActorQuery(State->SceneNode, Data);
        RenderActorData(State, Data);
        EndActorQuery(State->SceneNode, Data);
    }

    // decides whether a visible actor is drawn, and whether it is queried this frame
    void FileVisibleActor(FLevelRenderState* State, FActorRenderData* Data, INT OcclusionMode)
    {
        UViewport* Viewport = State->SceneNode->Viewport;
        GPortFiledActors++;
        if (OcclusionMode && (Data->Flags & 1) && State->SceneNode->CanUseHardwareOcclusion())
            GPortQueryableActors++;
        if (OcclusionMode == 0 || OcclusionMode == 3 || MaskVisible(Data->VisibleMask, FindSlot(Data->Viewports, Viewport)))
            PushLink(State->VisibleActors, Data);
        UpdateActorOcclusion(State, Data, OcclusionMode);
    }

    // renders the child views (mirrors, warp zones) and frees them
    void RenderChildNodes(FLevelRenderState* State, FRenderInterface* RI)
    {
        for (TMemLink<FLevelSceneNode*>* Link = State->ChildNodes; Link; Link = Link->Next)
        {
            Link->Value->Render(RI);
            delete Link->Value;
        }
    }

    UFrameFX* FindFrameFX(APlayerController* Actor)
    {
        // the xbox walks the whole array, so the first entry decides
        UFrameFX* Result = nullptr;
        for (INT i = Actor->CameraEffects.Num() - 1; i >= 0; i--)
            Result = Cast<UFrameFX>(Actor->CameraEffects[i]);
        return Result;
    }
}

namespace
{
    // 0x0049f180: the target frame effects draw into
    FAuxRenderTarget* GFrameFXTarget = nullptr;
    // 0x004ab2b4 and 0x004ab3c4, cleared by each top level view
    INT GUnknown4AB2B4[64];
    INT GUnknown4AB3C4 = 0;

    void ResetFrameLeafList()
    {
        GUnknown4AB3C4 = 0;
        memset(GUnknown4AB2B4, 0, sizeof(GUnknown4AB2B4));
    }

    template <class T>
    T* PushZeroed(INT Count)
    {
        T* Data = reinterpret_cast<T*>(GMem.PushBytes(Count * sizeof(T), 16));
        memset(Data, 0, Count * sizeof(T));
        return Data;
    }

    // 0x176190 to 0x176375: the per-render lists
    void InitRenderLists(FLevelRenderState* State)
    {
        UModel* Model = State->Model;
        ULevel* Level = State->Level;
        State->LeafLights = PushZeroed<FDynamicLight**>(Model->UnknownA4.Num());
        State->LeafProjectors = PushZeroed<FProjectorRenderInfo**>(Model->UnknownA4.Num());
        State->SurfVisited = PushZeroed<BYTE>((Model->Surfs.Num() + 7) / 8);
        State->VisibleActors = nullptr;
        State->LeafVisibleActors = nullptr;
        State->Translucents = nullptr;
        State->DistortionActors = nullptr;
        State->bDistortionPass = 0;
        State->Batches.Level = Level;
        State->Batches.Batches = reinterpret_cast<INT*>(GMem.PushBytes(Level->StaticMeshBatches.Num() * sizeof(INT), 16));
        State->Batches.BatchElements = PushZeroed<INT*>(Level->StaticMeshBatches.Num());
        State->Batches.NumElements = reinterpret_cast<INT*>(GMem.PushBytes(Level->StaticMeshBatches.Num() * sizeof(INT), 16));
        State->Batches.NumBatches = 0;
        State->SectionDrawLists = PushZeroed<FBspSectionDrawList*>(Model->Sections.Num());
        State->DrawSections = nullptr;
        State->StencilDrawLists = nullptr;
        State->StencilMasks = 0;
        State->ChildNodes = nullptr;
    }

    // 0x00065da9. the quads of a sector a projector falls on. 0x38 bytes on the xbox, vtable 0x003cff18.
    class FTerrainProjectorIndices : public FIndexBuffer
    {
    public:
        FTerrainProjectorIndices(UTerrainSector* InSector, FProjectorRenderInfo* InInfo, INT InMinX, INT InMinY, INT InMaxX, INT InMaxY, FTerrainProjectorIndices* InNext)
            : Sector(InSector), Info(InInfo), Next(InNext), MinX(InMinX), MinY(InMinY), MaxX(InMaxX), MaxY(InMaxY) {}

        // 0x00065dfe
        INT GetSize() override { return (MaxY - MinY + 1) * (MaxX - MinX + 1) * 0xc; }
        // 0x00065e16
        void GetContents(void* Data) override;
        INT GetIndexSize() override { return sizeof(_WORD); }

        UTerrainSector* Sector;
        FProjectorRenderInfo* Info;
        FTerrainProjectorIndices* Next;
        INT MinX, MinY, MaxX, MaxY;
        INT NumTriangles = 0;     // 0x2c
        INT MinIndex = 0xffff;    // 0x30
        INT MaxIndex = 0;         // 0x34
    };

    void FTerrainProjectorIndices::GetContents(void* Data)
    {
        _WORD* Out = static_cast<_WORD*>(Data);
        ATerrainInfo* Terrain = Sector->Info;
        const auto Outcode = [&](const FVector& P)
        {
            DWORD Code = 0;
            for (INT i = 0; i < 6; i++)
                if (PlaneDot(Info->FrustumPlanes[i], P) <= 0.f)
                    Code |= 1 << i;
            return Code;
        };
        const auto AddTriangle = [&](INT A, INT B, INT C, INT Low, INT High)
        {
            *Out++ = static_cast<_WORD>(A);
            *Out++ = static_cast<_WORD>(B);
            *Out++ = static_cast<_WORD>(C);
            NumTriangles++;
            if (Low < MinIndex)
                MinIndex = Low;
            if (High > MaxIndex)
                MaxIndex = High;
        };

        for (INT y = MinY; y <= MaxY; y++)
        {
            for (INT x = MinX; x <= MaxX; x++)
            {
                const INT Stride = Sector->Unknown58 + 1;
                const INT V0 = Stride * y + Sector->Unknown84 + x;
                const INT V1 = V0 + 1;
                const INT V2 = (y + 1) * Stride + Sector->Unknown84 + 1 + x;
                const INT V3 = V2 - 1;
                const INT GX = x + Sector->Unknown60;
                const INT GY = y + Sector->Unknown64;
                const DWORD C0 = Outcode(Terrain->GetVertexFromStreamData(GX, GY)->Position);
                const DWORD C1 = Outcode(Terrain->GetVertexFromStreamData(GX + 1, GY)->Position);
                const DWORD C2 = Outcode(Terrain->GetVertexFromStreamData(GX + 1, GY + 1)->Position);
                const DWORD C3 = Outcode(Terrain->GetVertexFromStreamData(GX, GY + 1)->Position);
                if (!Terrain->GetEdgeTurnBitmap(GX, GY))
                {
                    if (!(C0 & C3 & C2))
                        AddTriangle(V0, V3, V2, V0, V2);
                    if (!(C0 & C2 & C1))
                        AddTriangle(V0, V2, V1, V0, V2);
                }
                else
                {
                    if (!(C0 & C3 & C1))
                        AddTriangle(V0, V3, V1, V0, V3);
                    if (!(C3 & C2 & C1))
                        AddTriangle(V3, V2, V1, V1, V2);
                }
            }
        }
    }

    // one sector's pass, sorted to share state. 0x24 bytes on the xbox.
    struct FTerrainPass
    {
        INT PassKey;                   // 0x00
        INT NumLayers;                 // 0x04
        FTerrainSectorUnknown28* Pass; // 0x08
        FTerrainVertexStream* Stream;  // 0x0c
        FLOAT Distance;                // 0x10
        FDynamicLight* Lights[4];      // 0x14
    };

    // 0x00069219. the triangles of several sector passes drawn at once, vtable 0x003d0030.
    class FTerrainPassIndices : public FIndexBuffer
    {
    public:
        explicit FTerrainPassIndices(INT MaxPasses)
        {
            CacheId = MakeCacheId(RRT_IndexBuffer);
            Passes = reinterpret_cast<FTerrainPass**>(GSceneMem.PushBytes(MaxPasses * sizeof(FTerrainPass*), 16));
        }

        // 0x00065d1f
        void Reset()
        {
            CacheId = MakeCacheId(RRT_IndexBuffer);
            NumPasses = 0;
            MinIndex = 0x7fffffff;
            MaxIndex = 0;
            NumTriangles = 0;
        }
        // 0x00065d69
        void AddPass(FTerrainPass* Pass)
        {
            Passes[NumPasses++] = Pass;
            if (Pass->Pass->Unknown18 < MinIndex)
                MinIndex = Pass->Pass->Unknown18;
            if (Pass->Pass->Unknown1C > MaxIndex)
                MaxIndex = Pass->Pass->Unknown1C;
            NumTriangles += Pass->Pass->Unknown10;
        }

        // 0x0006924e
        INT GetSize() override
        {
            INT Total = 0;
            for (INT i = 0; i < NumPasses; i++)
                Total += Passes[i]->Pass->Unknown8.Num();
            return Total * sizeof(_WORD);
        }
        // 0x00069276
        void GetContents(void* Data) override
        {
            BYTE* Out = static_cast<BYTE*>(Data);
            for (INT i = 0; i < NumPasses; i++)
            {
                const TArray<_WORD>& Indices = Passes[i]->Pass->Unknown8;
                memcpy(Out, Indices.GetData(), Indices.Num() * sizeof(_WORD));
                Out += Indices.Num() * sizeof(_WORD);
            }
        }
        INT GetIndexSize() override { return sizeof(_WORD); }

        FTerrainPass** Passes;
        INT NumPasses = 0;          // 0x14
        INT MinIndex = 0x7fffffff;  // 0x18
        INT MaxIndex = 0;           // 0x1c
        INT NumTriangles = 0;       // 0x20
    };

    // 0x00061c6a
    INT CompareTerrainPasses(const FTerrainPass& A, const FTerrainPass& B)
    {
        if (A.Stream < B.Stream)
            return 1;
        if (B.Stream < A.Stream)
            return -1;
        if (B.PassKey != A.PassKey)
            return B.PassKey - A.PassKey;
        if (B.NumLayers != A.NumLayers)
            return A.NumLayers - B.NumLayers;
        if (A.Pass->Unknown4 < B.Pass->Unknown4)
            return 1;
        if (B.Pass->Unknown4 < A.Pass->Unknown4)
            return -1;
        return static_cast<INT>(B.Distance - A.Distance);
    }

    // what a hit test reports for terrain. vtable 0x003cfee8.
    struct HTerrain
    {
        void* VTable = nullptr;
        INT   Size = 0;
        INT   Unknown8 = 0;
        ATerrainInfo* Terrain;
    };

    // 0x00461668, 0x00461664, 0x00461660
    UConstantColor* GTerrainWireColor = nullptr;
    UShader* GTerrainWireShader = nullptr;
    UTerrainMaterial* GTerrainMaterial = nullptr;

    // 0x0006ce7d
    void RenderTerrain(ATerrainInfo* Terrain, FLevelSceneNode* SceneNode, FRenderInterface* RI, FZoneVisibility* Visibility,
        FDynamicLight** Lights, INT NumLights, FProjectorRenderInfo** Projectors, INT NumProjectors)
    {
        // 0x0006ce56
        if (Terrain->JustLoaded)
        {
            Terrain->Update(0.f);
            Terrain->JustLoaded = 0;
        }
        UViewport* Viewport = SceneNode->Viewport;
        RI->PushState(0x8000000e);
        RI->SetTransform(TT_LocalToWorld, FMatrix::Identity);
        if (Viewport->bHitTesting)
        {
            HTerrain Hit;
            Hit.Terrain = Terrain;
            Viewport->PushHit(&Hit, sizeof(Hit));
        }

        const auto IsVisible = [&](UTerrainSector* Sector) { return !Visibility || Visibility->BoxVisible(Sector->BoundingBox); };
        const auto DrawSolid = [&](UMaterial* Material)
        {
            for (INT i = 0; i < Terrain->Sectors.Num(); i++)
            {
                UTerrainSector* Sector = Terrain->Sectors[i];
                if (!IsVisible(Sector) || !Sector->UnknownA0)
                    continue;
                FVertexStream* Stream = &Terrain->VertexStreams[Sector->Unknown80];
                RI->SetVertexStreams(VS_FixedFunction, &Stream, 1);
                RI->EnableLighting(0, 0, 0, nullptr, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
                RI->SetMaterial(Material, nullptr, nullptr, nullptr);
                RI->SetIndexBuffer(&Sector->Unknown88, 0);
                RI->DrawPrimitive(PT_TriangleList, 0, Sector->UnknownA0, Sector->UnknownA8, Sector->UnknownAC);
            }
        };

        if (Viewport->Actor->RendMap == 1)
        {
            if (!GTerrainWireColor)
            {
                GTerrainWireColor = static_cast<UConstantColor*>(UObject::StaticConstructObject(UConstantColor::StaticClass()));
                GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GTerrainWireColor));
            }
            if (!GTerrainWireShader)
            {
                GTerrainWireShader = static_cast<UShader*>(UObject::StaticConstructObject(UShader::StaticClass()));
                GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GTerrainWireShader));
                GTerrainWireShader->Diffuse = GTerrainWireColor;
                GTerrainWireShader->Wireframe = 1;
            }
            GTerrainWireColor->Color = GEngine->C_TerrainWire;
            DrawSolid(GTerrainWireShader);
        }
        else if (Terrain->CollapsedLayers && Viewport->RenDev->LowQualityTerrain)
            DrawSolid(Terrain->CollapsedLayers);
        else
        {
            FMemMark Mark(GSceneMem);
            INT* VisibleSectors = reinterpret_cast<INT*>(GSceneMem.PushBytes(Terrain->Sectors.Num() * sizeof(INT), 16));
            INT NumVisible = 0;
            INT NumPasses = 0;
            for (INT i = 0; i < Terrain->Sectors.Num(); i++)
            {
                UTerrainSector* Sector = Terrain->Sectors[i];
                if (IsVisible(Sector))
                {
                    VisibleSectors[NumVisible++] = i;
                    NumPasses += Sector->Unknown28.Num();
                }
            }

            auto** SectorProjectors = reinterpret_cast<FTerrainProjectorIndices**>(GSceneMem.PushBytes(Terrain->Sectors.Num() * sizeof(void*), 16));
            memset(SectorProjectors, 0, Terrain->Sectors.Num() * sizeof(void*));

            const FCoords ToHeightmap(Terrain->ToHeightmap[0], Terrain->ToHeightmap[1], Terrain->ToHeightmap[2], Terrain->ToHeightmap[3]);
            const INT SectorSize = Terrain->TerrainSectorSize;
            for (INT p = 0; p < NumProjectors; p++)
            {
                FProjectorRenderInfo* Info = Projectors[p];
                if (!Info->Projector->bProjectTerrain)
                    continue;
                const FBox Box = Info->Projector->Box.TransformBy(ToHeightmap);
                // the corners round down in both builds (pc engine 0x10543a09)
                const INT MinX = appFloor(Box.Min.X);
                const INT MaxX = appFloor(Box.Max.X);
                const INT MinY = appFloor(Box.Min.Y);
                const INT MaxY = appFloor(Box.Max.Y);
                const auto Clamp = [](INT V, INT High) { return V < 0 ? 0 : (V >= High ? High : V); };
                for (INT sy = MinY / SectorSize; sy <= MaxY / SectorSize; sy++)
                {
                    if (sy < 0 || sy >= Terrain->SectorsY)
                        continue;
                    for (INT sx = MinX / SectorSize; sx <= MaxX / SectorSize; sx++)
                    {
                        if (sx < 0 || sx >= Terrain->SectorsX)
                            continue;
                        const INT iSector = Terrain->SectorsX * sy + sx;
                        UTerrainSector* Sector = Terrain->Sectors[iSector];
                        // 0x00061bb8
                        const FBox& A = Info->Projector->Box;
                        const FBox& B = Sector->BoundingBox;
                        if (B.Max.X < A.Min.X || A.Max.X < B.Min.X || B.Max.Y < A.Min.Y || A.Max.Y < B.Min.Y || B.Max.Z < A.Min.Z || A.Max.Z < B.Min.Z)
                            continue;
                        const INT LastX = Sector->Unknown58 - 1;
                        const INT LastY = Sector->Unknown5C - 1;
                        const INT OffsetX = SectorSize * sx;
                        const INT OffsetY = SectorSize * sy;
                        SectorProjectors[iSector] = new (GSceneMem.PushBytes(sizeof(FTerrainProjectorIndices), 16)) FTerrainProjectorIndices(Sector, Info,
                            Clamp(MinX - OffsetX, LastX), Clamp(MinY - OffsetY, LastY), Clamp(MaxX - OffsetX, LastX), Clamp(MaxY - OffsetY, LastY), SectorProjectors[iSector]);
                    }
                }
            }

            auto* Passes = reinterpret_cast<FTerrainPass*>(GSceneMem.PushBytes(NumPasses * sizeof(FTerrainPass), 16));
            INT NumOut = 0;
            for (INT v = 0; v < NumVisible; v++)
            {
                UTerrainSector* Sector = Terrain->Sectors[VisibleSectors[v]];
                const FVector ToView = Sector->Location - SceneNode->ViewOrigin;
                const FLOAT Distance = appSqrt(ToView | ToView);

                FDynamicLight* Touching[8] = {};
                INT NumTouching = 0;
                for (INT l = 0; l < NumLights; l++)
                {
                    FDynamicLight* Light = Lights[l];
                    if (!Light->Dynamic && !Light->Changed)
                        continue;
                    const FBox Reach = Sector->BoundingBox.ExpandBy(Light->Radius);
                    if (Reach.Min.X <= Light->Position.X && Light->Position.X <= Reach.Max.X
                        && Reach.Min.Y <= Light->Position.Y && Light->Position.Y <= Reach.Max.Y
                        && Reach.Min.Z <= Light->Position.Z && Light->Position.Z <= Reach.Max.Z)
                    {
                        Touching[NumTouching++] = Light;
                        if (NumTouching >= 8)
                            break;
                    }
                }

                for (INT i = 0; i < Sector->Unknown28.Num(); i++)
                {
                    FTerrainSectorUnknown28& SectorPass = Sector->Unknown28[i];
                    FTerrainRenderCombination& Combination = Terrain->RenderCombinations[SectorPass.Unknown4];
                    FTerrainPass& Pass = Passes[NumOut++];
                    Pass.PassKey = (i == 0 || Combination.Unknown8 == 2) ? i : 1;
                    Pass.NumLayers = Combination.Unknown0.Num();
                    Pass.Pass = &SectorPass;
                    Pass.Stream = &Terrain->VertexStreams[Sector->Unknown80];
                    Pass.Distance = Distance;
                    for (INT l = 0; l < 4; l++)
                        Pass.Lights[l] = Touching[l];
                }
            }

            // 0x00066a40
            Sort(Passes, NumOut, [](const FTerrainPass& Item, const FTerrainPass& Best) { return CompareTerrainPasses(Best, Item); });

            FTerrainPassIndices Indices(NumOut);
            for (INT p = 0; p < NumOut; p++)
            {
                Indices.Reset();
                Indices.AddPass(&Passes[p]);
                if (GEngine->GRenDev->GetRenderCaps()->HardwareTL)
                {
                    INT Next = p + 1;
                    for (; Next < NumOut; Next++)
                    {
                        const FTerrainPass& A = Passes[Next - 1];
                        const FTerrainPass& B = Passes[Next];
                        // 0x00061c43
                        if (A.PassKey != B.PassKey || A.Stream != B.Stream || A.Pass->Unknown4 != B.Pass->Unknown4 || memcmp(A.Lights, B.Lights, sizeof(A.Lights)))
                            break;
                        Indices.AddPass(&Passes[Next]);
                        p = Next;
                    }
                }

                FTerrainPass& Pass = Passes[p];
                FTerrainRenderCombination& Combination = Terrain->RenderCombinations[Pass.Pass->Unknown4];
                FVertexStream* Stream = Pass.Stream;
                RI->SetVertexStreams(VS_FixedFunction, &Stream, 1);
                const INT FirstIndex = RI->SetDynamicIndexBuffer(&Indices, 0);

                if (!GTerrainMaterial)
                {
                    GTerrainMaterial = static_cast<UTerrainMaterial*>(UObject::StaticConstructObject(UTerrainMaterial::StaticClass()));
                    GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GTerrainMaterial));
                }
                GTerrainMaterial->UseFallback = 0;
                GTerrainMaterial->FirstPass = Pass.PassKey == 0;
                GTerrainMaterial->RenderMethod = Combination.Unknown8;
                GTerrainMaterial->Layers.Set(Combination.Unknown0.Num());
                for (INT l = 0; l < Combination.Unknown0.Num(); l++)
                {
                    const FTerrainLayer& Layer = Terrain->Layers[Combination.Unknown0[l]];
                    FTerrainMaterialLayer& Out = GTerrainMaterial->Layers[l];
                    Out.Texture = Layer.Texture;
                    if (Combination.Unknown8 == 0)
                        Out.AlphaWeight = Layer.LayerWeightMap;
                    else if (Combination.Unknown8 == 1)
                        Out.AlphaWeight = l == 0 ? static_cast<UBitmapMaterial*>(Combination.UnknownC) : nullptr;
                    else if (Combination.Unknown8 == 2)
                        Out.AlphaWeight = Layer.AlphaMap;
                    Out.TextureMatrix = Layer.TerrainMatrix;
                }

                const FVector ViewLocation = SceneNode->ViewActor ? SceneNode->ViewActor->Location : FVector(0.f, 0.f, 0.f);
                if (Viewport->Actor->RendMap == 6)
                    RI->EnableLighting(0, 0, 0, nullptr, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
                else
                    RI->EnableLighting(1, 1, 1, nullptr, 0, FSphere(ViewLocation, Terrain->TerrainScale.Size()), 0);
                RI->SetMaterial(GTerrainMaterial, nullptr, nullptr, nullptr);
                for (INT l = 0; l < 4; l++)
                    RI->SetLight(l, Pass.Lights[l], 1.f);
                RI->DrawPrimitive(PT_TriangleList, FirstIndex, Indices.NumTriangles, Indices.MinIndex, Indices.MaxIndex);
            }

            // pc (engine 0x10543500): no projectors in a wire view, as with the meshes'
            if (!ViewportIsWire(Viewport) && (Viewport->Actor->ShowFlags & 0x20000000))
            {
                for (INT v = 0; v < NumVisible; v++)
                {
                    UTerrainSector* Sector = Terrain->Sectors[VisibleSectors[v]];
                    if (Sector->Projectors.Num())
                    {
                        RI->PushState(0x8000000e);
                        for (INT i = 0; i < Sector->Projectors.Num(); i++)
                        {
                            const FLOAT TimeSeconds = Terrain->Level->TimeSeconds;
                            FStaticMeshProjectorRenderInfo* Entry = Sector->Projectors[i];
                            FProjectorRenderInfo* Info = Entry->RenderInfo;
                            UClient* Client = UTexture::__Client;
                            const UBOOL bDisabled = !Client->Decals || !Client->Projectors || !Client->Engine->GRenDev->Unknown4C;
                            if (Info->Expires != 0.0 && (bDisabled || Info->Expires <= TimeSeconds
                                || (Info->Unknown8 != 0.0 && TimeSeconds - Info->Unknown8 > 1.0)))
                            {
                                if (--Info->ReferenceCount == 0)
                                    delete Info;
                                delete Entry;
                                Sector->Projectors.Remove(i);
                                i--;
                                continue;
                            }
                            Info->Unknown8 = TimeSeconds;
                            FProjectorBatch* Batch = FindProjectorBatch(static_cast<UMaterial*>(Entry->BaseMaterial), static_cast<UMaterial*>(Info->Material),
                                Info->MaterialBlending, Info->FrameBufferBlending, Entry->bTwoSided);
                            Batch->AddPrimitive(new (GMem.PushBytes(sizeof(FStaticProjectorPrimitive), 16)) FStaticProjectorPrimitive(Entry));
                        }
                        RI->PopState(0);
                    }
                    FTerrainProjectorIndices* Dynamic = SectorProjectors[VisibleSectors[v]];
                    if (Dynamic)
                    {
                        RI->PushState(0x8000000e);
                        for (; Dynamic; Dynamic = Dynamic->Next)
                        {
                            RI->EnableLighting(0, 0, 0, nullptr, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
                            RI->SetMaterial(Dynamic->Info->GetMaterial(nullptr), nullptr, nullptr, nullptr);
                            FVertexStream* Stream = &Terrain->VertexStreams[Sector->Unknown80];
                            RI->SetVertexStreams(VS_FixedFunction, &Stream, 1);
                            const INT FirstIndex = RI->SetDynamicIndexBuffer(Dynamic, 0);
                            if (Dynamic->NumTriangles)
                                RI->DrawPrimitive(PT_TriangleList, FirstIndex, Dynamic->NumTriangles, Dynamic->MinIndex, Dynamic->MaxIndex);
                        }
                        RI->PopState(0);
                    }
                }
            }
            Mark.Pop();
        }

        if (Viewport->bHitTesting)
            Viewport->PopHit(0);
        RI->PopState(0);
        RI->SetTransform(TT_LocalToWorld, FMatrix::Identity);
    }

    // 0x00461670, 0x0046166c. the xbox also held the sort signs in globals (0x00431128 and 0x0043112c); here the sort
    // calls capture them.
    UColorModifier* GDecoModifier = nullptr;
    // pc (engine 0x108b8db4)
    UShader* GDecoWireShader = nullptr;

    // 0x0006dfc3. static meshes scattered over the terrain, far sectors first.
    void RenderTerrainDecoLayers(ATerrainInfo* Terrain, FLevelSceneNode* SceneNode, FRenderInterface* RI, FZoneVisibility* Visibility)
    {
        if (!Terrain->DecoLayers.Num())
            return;
        // 0x0006ce56
        if (Terrain->JustLoaded)
        {
            Terrain->Update(0.f);
            Terrain->JustLoaded = 0;
        }

        FLOAT MaxMeshRadius = 0.f;
        for (INT l = 0; l < Terrain->DecoLayers.Num(); l++)
        {
            FDecorationLayer& Layer = Terrain->DecoLayers[l];
            if (!Layer.StaticMesh)
                continue;
            const FVector Half = (Layer.StaticMesh->BoundingBox.Max - Layer.StaticMesh->BoundingBox.Min) * 0.5f;
            const FLOAT Extent = Max(Max(Half.X, Half.Y), Half.Z);
            // 0x0006435b
            const auto RangeMax = [](const FRange& R) { return R.Min < R.Max ? R.Max : R.Min; };
            const FLOAT Scale = Max(Max(RangeMax(Layer.ScaleMultiplier.X), RangeMax(Layer.ScaleMultiplier.Y)), RangeMax(Layer.ScaleMultiplier.Z));
            if (MaxMeshRadius < Scale * Extent)
                MaxMeshRadius = Scale * Extent;
        }

        INT* SectorOrder = reinterpret_cast<INT*>(appMalloc(Terrain->Sectors.Num() * sizeof(INT)));
        for (INT i = Terrain->Sectors.Num() - 1; i >= 0; i--)
        {
            const FVector Delta = Terrain->DecoLayerData[0].Sectors[i].Location - SceneNode->ViewOrigin;
            SectorOrder[i] = static_cast<INT>(appSqrt(Delta | Delta)) * 0x10000 + i;
        }
        const BYTE FirstOrder = Terrain->DecoLayers[0].DrawOrder;
        if (FirstOrder)
        {
            // 0x00066c1e
            const INT Sign = FirstOrder != 2 ? 1 : -1;
            Sort(SectorOrder, Terrain->Sectors.Num(), [Sign](INT Item, INT Best) { return (Item - Best) * Sign; });
        }
        for (INT i = Terrain->Sectors.Num() - 1; i >= 0; i--)
        {
            const INT iSector = SectorOrder[i] & 0xffff;
            UTerrainSector* Sector = Terrain->Sectors[iSector];
            if (!Visibility->BoxVisible(Sector->BoundingBox.ExpandBy(MaxMeshRadius)))
                continue;
            for (INT l = 0; l < Terrain->DecoLayers.Num(); l++)
            {
                FDecorationLayer& Layer = Terrain->DecoLayers[l];
                if (!Layer.StaticMesh || !Layer.ShowOnTerrain)
                    continue;
                FDecoSectorInfo& Data = Terrain->DecoLayerData[l].Sectors[iSector];
                const INT Count = Data.DecoInfo.Num();
                if (!Count)
                    continue;
                const FVector ToSector = Data.Location - SceneNode->ViewOrigin;
                const FLOAT Reach = Layer.FadeoutRadius.Max + Data.Radius + MaxMeshRadius;
                if ((ToSector | ToSector) > Reach * Reach)
                    continue;

                const FLOAT FadeRange = Layer.FadeoutRadius.Max - Layer.FadeoutRadius.Min;
                const FLOAT InvFade = FadeRange != 0.f ? 1.f / FadeRange : 1.f;
                INT NumVisible = 0;
                for (INT d = 0; d < Count; d++)
                {
                    FDecoInfo& Info = Data.DecoInfo[d];
                    const FVector Delta = Info.Location - SceneNode->ViewOrigin;
                    const FLOAT Distance = appSqrt(Delta | Delta);
                    Info.TempScale.Y = Distance;
                    if (Distance <= Layer.FadeoutRadius.Max)
                    {
                        Info.TempScale.X = Distance > Layer.FadeoutRadius.Min ? 1.f - (Distance - Layer.FadeoutRadius.Min) * InvFade : 1.f;
                        Info.Distance = (static_cast<INT>(Distance) << 19) | (Info.Distance & 0xffff);
                        NumVisible++;
                    }
                    else
                        Info.TempScale.X = -1.f;
                }
                if (!NumVisible)
                    continue;

                if (Layer.LitDirectional)
                {
                    INT Used = 0;
                    TArray<FDynamicLight> SunLights;
                    SunLights.Empty(Sector->Unknown30.Num());
                    for (INT s = 0; s < Sector->Unknown30.Num(); s++)
                    {
                        AActor* Actor = static_cast<AActor*>(Sector->Unknown30[s].Unknown0);
                        if (Actor->LightEffect != 19)
                            continue;
                        const INT Index = SunLights.Add();
                        new (&SunLights[Index]) FDynamicLight(Actor);
                        SunLights[Index].Color = FPlane(0.572f, 0.572f, 0.572f, 1.f);
                        RI->SetLight(Used++, &SunLights[Index], 1.f);
                    }
                    for (; Used < 8; Used++)
                        RI->SetLight(Used, nullptr, 1.f);
                }
                // pc (engine 0x10545230): no directional lighting in a wireframe view (UViewport::IsWire, 0 on the xbox)
                RI->EnableLighting(Layer.LitDirectional && !ViewportIsWire(SceneNode->Viewport) ? 1 : 0, 0, 1, nullptr,
                    SceneNode->Viewport->Actor->RendMap == 7, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);

                UStaticMesh* Mesh = Layer.StaticMesh;
                FVertexStream* Streams[9] = { &Mesh->VertexStream };
                INT NumStreams = 1;
                for (INT u = 0; u < Mesh->UVStreams.Num(); u++)
                    Streams[NumStreams++] = &Mesh->UVStreams[u];
                RI->SetVertexStreams(VS_FixedFunction, Streams, NumStreams);
                RI->SetIndexBuffer(&Mesh->IndexBuffer, 0);

                for (INT s = 0; s < Mesh->Sections.Num(); s++)
                {
                    const FStaticMeshSection& Section = Mesh->Sections[s];
                    if (!Section.NumPrimitives)
                        continue;
                    UMaterial* Material = Mesh->Materials[s].Material;
                    if (!Material)
                    {
                        UViewport* Viewport = SceneNode->Viewport;
                        Material = Viewport->Actor->Level->DefaultTexture->Get(Viewport->LockTime, Viewport);
                    }
                    if (!GDecoModifier)
                    {
                        GDecoModifier = static_cast<UColorModifier*>(UObject::StaticConstructObject(UColorModifier::StaticClass()));
                        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GDecoModifier));
                    }
                    if (!ViewportIsWire(SceneNode->Viewport))
                    {
                        if (GDecoModifier->Material != Material)
                        {
                            GDecoModifier->MaterialCacheFlags = 0x80000000;
                            GDecoModifier->Material = Material;
                            GDecoModifier->CachedType = 0;
                        }
                    }
                    else
                    {
                        // pc (engine 0x10545230): a wireframe view draws the decorations with a wireframe shader
                        if (!GDecoWireShader)
                        {
                            GDecoWireShader = static_cast<UShader*>(UObject::StaticConstructObject(UShader::StaticClass()));
                            GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GDecoWireShader));
                            GDecoWireShader->Wireframe = 1;
                        }
                        if (GDecoModifier->Material != GDecoWireShader)
                        {
                            GDecoModifier->MaterialCacheFlags = 0x40000000;
                            GDecoModifier->Material = GDecoWireShader;
                        }
                    }
                    RI->SetMaterial(GDecoModifier, nullptr, nullptr, nullptr);

                    if (Layer.DrawOrder)
                    {
                        // 0x00066d77
                        const INT Sign = Layer.DrawOrder == 2 ? 1 : -1;
                        Sort(Data.DecoInfo.GetData(), Count, [Sign](const FDecoInfo& Item, const FDecoInfo& Best) { return (Item.Distance - Best.Distance) * Sign; });
                    }
                    for (INT d = 0; d < Count; d++)
                    {
                        const FDecoInfo& Info = Data.DecoInfo[d];
                        if (Info.TempScale.X < 0.f)
                            continue;
                        const FMatrix Transform = FScaleMatrix(Info.Scale) * FRotationTranslationMatrix(Info.Rotation, FVector(0.f, 0.f, 0.f)) * FTranslationMatrix(Info.Location);
                        RI->SetTransform(TT_LocalToWorld, Transform);
                        FColor Color = Info.Color;
                        Color.A = static_cast<BYTE>(static_cast<INT>(Color.A * Info.TempScale.X));
                        RI->SetGlobalColor(Color);
                        RI->DrawPrimitive(Section.IsStrip ? PT_TriangleStrip : PT_TriangleList, Section.FirstIndex, Section.NumPrimitives, Section.MinVertexIndex, Section.MaxVertexIndex);
                    }
                }
            }
        }
        appFree(SectorOrder);
    }

    // 0x0049f108: the additive material coronas draw with
    UFinalBlend* GCoronaBlend = nullptr;
}

void FCoronaRender::Add(AActor* Actor)
{
    INT i = 0;
    while (i < Count && Added[i] != Actor)
        i++;
    if (i == Count)
        Added[Count++] = Actor;
    Count %= 64;
}

void FCoronaRender::Remove(AActor* Actor)
{
    for (INT i = 0; i < Count; i++)
    {
        if (Added[i] == Actor)
        {
            Added[i] = nullptr;
            break;
        }
    }
    for (INT i = 0; i < 64; i++)
    {
        if (Entries[i].Actor == Actor)
        {
            Entries[i].Actor = nullptr;
            return;
        }
    }
}

    // 0x0013761f. traces to the light every so often and keeps the answer between.
    UBOOL FCoronaRender::IsOccluded(FLevelSceneNode* SceneNode, AActor* Actor)
    {
        INT Slot = 0;
        while (Slot < 64 && Entries[Slot].Actor != Actor)
            Slot++;
        if (Slot < 64 && Time - Entries[Slot].LastTrace < (appRand() * 3.0518509447574615e-05 + 1.0) * 0.33f)
            return Entries[Slot].bOccluded;

        FCheckResult Hit;
        AActor* Source = SceneNode->Viewport->Actor->bBehindView ? nullptr : SceneNode->ViewActor;
        const UBOOL bOccluded = !Actor->XLevel->SingleLineCheck(Hit, Source, Actor->Location, SceneNode->ViewOrigin, 0x2287, FVector(0.f, 0.f, 0.f));
        if (Slot < 64)
        {
            Entries[Slot].bOccluded = bOccluded;
            Entries[Slot].LastTrace = Time;
        }
        return bOccluded;
    }

    // 0x001391ae. fades a visible light's corona in, adding it if it is new.
    void FCoronaRender::Update(FLevelSceneNode* SceneNode, AActor* Actor, FLOAT DeltaTime)
    {
        if (!Actor || !Actor->bCorona || !Actor->Skins.Num() || !Cast<UTexture>(Actor->Skins[0]) || Actor->bDeleteMe)
            return;
        if (IsOccluded(SceneNode, Actor))
            return;
        INT Slot = 0;
        while (Slot < 64 && Entries[Slot].Actor != Actor)
            Slot++;
        const FLOAT Step = Actor->ScaleGlow * DeltaTime * 2.f;
        if (Slot < 64)
        {
            const FLOAT Bright = Step + Entries[Slot].Bright;
            Entries[Slot].Bright = Bright >= 1.f ? 1.f : Bright;
            return;
        }
        while (NextFree < 64 && Entries[NextFree].Actor)
            NextFree++;
        if (NextFree >= 64)
            return;
        FCoronaEntry& Entry = Entries[NextFree];
        Entry.Actor = Actor;
        Entry.ActorIndex = Actor->XLevel->GetActorIndex(Actor);
        Entry.Bright = Step >= 1.f ? 1.f : Step;
        Entry.bOccluded = 0;
        Entry.LastTrace = Time;
    }

void FCoronaRender::Render(FLevelSceneNode* SceneNode, FRenderInterface* RI)
{
        FSpriteVertexStream Stream;
        UViewport* Viewport = SceneNode->Viewport;
        const FLOAT Elapsed = static_cast<FLOAT>((Viewport->LockTime - GCoronas.Time) * 3.0);
        GCoronas.Delta = Elapsed < 1.f ? Elapsed : 1.f;
        GCoronas.Time = Viewport->LockTime;

        for (INT i = 0; i < 64; i++)
        {
            FCoronaEntry& Entry = GCoronas.Entries[i];
            if (!Entry.Actor)
                continue;
            Entry.Bright -= Entry.Actor->ScaleGlow * GCoronas.Delta;
            if (Entry.Bright < 0.f)
                Entry.Actor = nullptr;
        }
        for (INT i = 0; i < 64; i++)
            if (GCoronas.Added[i])
                GCoronas.Update(SceneNode, GCoronas.Added[i], GCoronas.Delta);
        GCoronas.NextFree = 0;
        RI->SetDistanceFog(0, 0.f, 0.f, FColor(0, 0, 0, 0));
        RI->SetTransform(TT_LocalToWorld, FMatrix::Identity);

        for (INT i = 0; i < 64; i++)
        {
            FCoronaEntry& Entry = GCoronas.Entries[i];
            AActor* Actor = Entry.Actor;
            ALight* Light = Cast<ALight>(Actor);
            ULevel* Level = Viewport->Actor->XLevel;
            if (!Actor || Level->Actors.Num() < Entry.ActorIndex || Level->Actors[Entry.ActorIndex] != Actor || Actor->bDeleteMe || !Actor->Skins.Num())
            {
                Entry.Actor = nullptr;
                continue;
            }

            if (Viewport->bHitTesting)
            {
                HActor Hit;
                Hit.Actor = Actor;
                Viewport->PushHit(&Hit, sizeof(Hit));
            }

            const FVector Center = SceneNode->Deproject(FPlane(0.f, 0.f, 0.f, 1.f));
            FVector Up = SceneNode->Deproject(FPlane(0.f, -1.f, 0.f, 1.f)) - Center;
            FVector Right = SceneNode->Deproject(FPlane(1.f, 0.f, 0.f, 1.f)) - Center;
            FVector Normal = Right ^ Up;
            Up = Up.SafeNormal();
            Right = Right.SafeNormal();
            Normal = Normal.SafeNormal();

            const BYTE Hue = Actor->LightHue;
            FPlane Tint(0.f, 0.f, 0.f, 0.f);
            if (Hue < 0x56)
                Tint = FPlane((0x55 - Hue) * 0.011764706f, Hue * 0.011764706f, 0.f, 0.f);
            else if (Hue < 0xab)
                Tint = FPlane(0.f, (0xaa - Hue) * 0.011764706f, (Hue - 0x55) * 0.011764706f, 0.f);
            else
                Tint = FPlane((Hue - 0xaa) * 0.011764706f, 0.f, (0xff - Hue) * 0.011904762f, 0.f);
            const FLOAT Saturation = Actor->LightSaturation * (1.f / 255.f);
            FPlane Color(((1.f - Tint.X) * Saturation + Tint.X) * Entry.Bright,
                ((1.f - Tint.Y) * Saturation + Tint.Y) * Entry.Bright,
                ((1.f - Tint.Z) * Saturation + Tint.Z) * Entry.Bright, 0.f);

            const FVector ToActor = Actor->Location - SceneNode->ViewOrigin;
            FLOAT DistanceScale = appSqrt(ToActor | ToActor) * 0.001f;
            if (DistanceScale < 0.01f)
                DistanceScale = 0.01f;
            else if (DistanceScale >= 10.f)
                DistanceScale = 10.f;

            FVector XAxis = Right;
            FVector YAxis = Up;
            if (Actor->DrawScale3D.X == Actor->DrawScale3D.Y || Actor->DrawScale3D.Z <= 0.f)
            {
                if (Light && (Light->CoronaRotation != 0.f || Light->CoronaRotationOffset != 0.f))
                {
                    const INT Angle = static_cast<INT>(DistanceScale * Light->CoronaRotation * 16384.f + Light->CoronaRotationOffset);
                    const FLOAT S = GMath.SinTab(Angle);
                    const FLOAT C = GMath.CosTab(Angle);
                    const FLOAT T = 1.f - C;
                    const auto Rotate = [&](const FVector& V)
                    {
                        return FVector((T * Normal.X * Normal.X + C) * V.X + (T * Normal.X * Normal.Y - S * Normal.Z) * V.Y + (S * Normal.Y + T * Normal.X * Normal.Z) * V.Z,
                            (T * Normal.Y * Normal.Y + C) * V.Y + (T * Normal.Y * Normal.Z - S * Normal.X) * V.Z + (S * Normal.Z + T * Normal.X * Normal.Y) * V.X,
                            (T * Normal.Z * Normal.Z + C) * V.Z + (T * Normal.X * Normal.Z - S * Normal.Y) * V.X + (S * Normal.X + T * Normal.Y * Normal.Z) * V.Y);
                    };
                    XAxis = Rotate(Right);
                    YAxis = Rotate(Up);
                }
            }
            else
            {
                const auto Apply = [&](FVector V)
                {
                    const FLOAT YawS = GMath.SinTab(Actor->Rotation.Yaw);
                    const FLOAT YawC = GMath.CosTab(Actor->Rotation.Yaw);
                    V = FVector(V.X * YawC + V.Y * YawS, V.Y * YawC - V.X * YawS, V.Z);
                    const FLOAT PitchS = GMath.SinTab(Actor->Rotation.Pitch);
                    const FLOAT PitchC = GMath.CosTab(Actor->Rotation.Pitch);
                    V = FVector(V.Z * PitchS + V.X * PitchC, V.Y, V.Z * PitchC - V.X * PitchS);
                    const FLOAT RollS = GMath.SinTab(Actor->Rotation.Roll);
                    const FLOAT RollC = GMath.CosTab(Actor->Rotation.Roll);
                    return FVector(V.X, V.Y * RollC - V.Z * RollS, V.Y * RollS + V.Z * RollC);
                };
                const FVector RowX = Apply(FVector(1.f, 0.f, 0.f));
                const FVector RowY = Apply(FVector(0.f, 1.f, 0.f));
                const FVector RowZ = Apply(FVector(0.f, 0.f, 1.f));
                const FVector AxisA(RowX.X, RowY.X, RowZ.X);
                const FVector AxisB(RowX.Y, RowY.Y, RowZ.Y);
                const FLOAT Facing = (1.f - Abs(AxisA | Normal)) * (1.f - Abs(AxisB | Normal));
                const FLOAT Scale = appSqrt(Facing);
                const FColor Faded{ FPlane(Color.X * Scale, Color.Y * Scale, Color.Z * Scale, 0.f) };
                const FLOAT ToUnit = 1.f / 255.f;
                Color = FPlane(Faded.R * ToUnit, Faded.G * ToUnit, Faded.B * ToUnit, Faded.A * ToUnit);
                // pc (engine 0x104aaf10): the corona lies in the plane of the light's own x and y axes, the two that
                // Facing is measured on
                XAxis = AxisA;
                YAxis = AxisB;
            }

            FLOAT SizeX = Actor->DrawScale * Actor->DrawScale3D.X * DistanceScale * 512.f;
            FLOAT SizeY = Actor->DrawScale3D.Y * Actor->DrawScale * DistanceScale * 512.f;
            if (Light)
            {
                const auto Limit = [&](FLOAT V) { return V < Light->MinCoronaSize ? Light->MinCoronaSize : (V >= Light->MaxCoronaSize ? Light->MaxCoronaSize : V); };
                SizeX = Limit(SizeX);
                SizeY = Limit(SizeY);
            }
            const FVector HalfX = XAxis * SizeX;
            const FVector HalfY = YAxis * SizeY;

            FColor Vertex = RenderColor(FColor(Color));
            Vertex.A = 0xff;
            const FVector Location = Actor->Location;
            Stream.Vertices[0] = { Location - HalfX - HalfY, Vertex, 0.f, 0.f };
            Stream.Vertices[1] = { Location + HalfX - HalfY, Vertex, 1.f, 0.f };
            Stream.Vertices[2] = { Location + HalfX + HalfY, Vertex, 1.f, 1.f };
            Stream.Vertices[3] = { Location - HalfX + HalfY, Vertex, 0.f, 1.f };

            UMaterial* Skin = Actor->Skins[0];
            UTexture* Texture = Cast<UTexture>(Skin);
            const UBOOL bAlpha = Texture && Texture->bAlphaTexture;
            if (!GCoronaBlend)
            {
                GCoronaBlend = static_cast<UFinalBlend*>(UObject::StaticConstructObject(UFinalBlend::StaticClass()));
                GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GCoronaBlend));
            }
            if (GCoronaBlend->Material != Skin)
            {
                GCoronaBlend->MaterialCacheFlags = 0x40000000;
                GCoronaBlend->Material = Skin;
            }
            GCoronaBlend->TwoSided = 1;
            GCoronaBlend->FrameBufferBlending = 4;
            GCoronaBlend->ZWrite = 0;
            GCoronaBlend->ZTest = 0;
            GCoronaBlend->AlphaTest = bAlpha;
            GCoronaBlend->AlphaRef = 0;

            RI->EnableLighting(0, 1, 0, nullptr, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
            RI->SetMaterial((Light && Light->UseOwnFinalBlend) ? Skin : static_cast<UMaterial*>(GCoronaBlend), nullptr, nullptr, nullptr);
            const INT FirstVertex = RI->SetDynamicStream(VS_FixedFunction, &Stream);
            RI->SetIndexBuffer(nullptr, 0);
            RI->DrawPrimitive(PT_TriangleFan, FirstVertex, 2, INDEX_NONE, INDEX_NONE);

            if (Viewport->bHitTesting)
                Viewport->PopHit(0);
        }
    }

namespace
{
    // whether the zone can show terrain to this view
    UBOOL ZoneDrawsTerrain(FLevelRenderState* State, INT Zone, AZoneInfo* ZoneActor)
    {
        FLevelSceneNode* SceneNode = State->SceneNode;
        return ZoneActor->bTerrainZone
            && (!SceneNode->ViewZone || (State->ZoneMask & (QWORD(1) << Zone)))
            && Zone != SceneNode->InvisibleZone;
    }

    void RenderLevelTerrain(FLevelRenderState* State, FLevelSceneNode* SceneNode, FRenderInterface* RI,
        FDynamicLight** Lights, INT NumLights, FProjectorRenderInfo** Projectors, INT NumProjectors)
    {
        UViewport* Viewport = SceneNode->Viewport;
        if (!(Viewport->Actor->ShowFlags & 0x40000))
            return;
        for (INT Zone = 0; Zone < State->Model->NumZones; Zone++)
        {
            AZoneInfo* ZoneActor = static_cast<AZoneInfo*>(State->Level->GetZoneActor(Zone));
            if (!ZoneDrawsTerrain(State, Zone, ZoneActor))
                continue;
            for (INT i = 0; i < ZoneActor->Terrains.Num(); i++)
            {
                ATerrainInfo* Terrain = ZoneActor->Terrains[i];
                // 0x1773fc to 0x177ab7 bakes the terrain's layers for a flag at 0x0045a77c that nothing ever sets; left out
                RI->PushState(0x8000000e);
                if (Terrain->Inverted)
                    RI->SetCullMode(static_cast<ECullMode>(SceneNode->Determinant < 0.f ? 0 : 1));
                RenderTerrain(Terrain, SceneNode, RI, &State->Zones[SceneNode->ViewZone ? Zone : 0], Lights, NumLights, Projectors, NumProjectors);
                RI->PopState(0);
            }
        }
    }

    void RenderDecoLayers(FLevelRenderState* State, FLevelSceneNode* SceneNode, FRenderInterface* RI)
    {
        UViewport* Viewport = SceneNode->Viewport;
        if (!State->Client->DecoLayers || !(Viewport->Actor->ShowFlags & 0x40000))
            return;
        RI->PushState(0x8000000e);
        for (INT Zone = 0; Zone < State->Model->NumZones; Zone++)
        {
            AZoneInfo* ZoneActor = static_cast<AZoneInfo*>(State->Level->GetZoneActor(Zone));
            if (!ZoneDrawsTerrain(State, Zone, ZoneActor))
                continue;
            for (INT i = 0; i < ZoneActor->Terrains.Num(); i++)
            {
                ATerrainInfo* Terrain = ZoneActor->Terrains[i];
                if (Terrain->Inverted)
                    RI->SetCullMode(static_cast<ECullMode>(SceneNode->Determinant < 0.f ? 0 : 1));
                RenderTerrainDecoLayers(Terrain, SceneNode, RI, &State->Zones[SceneNode->ViewZone ? Zone : 0]);
                if (Terrain->Inverted)
                    RI->SetCullMode(static_cast<ECullMode>(SceneNode->Determinant < 0.f ? 1 : 0));
            }
        }
        RI->PopState(0);
    }

    // 0x004ab424, 0x004ab408, 0x004ab40c: the tile that darkens outside the child views' stencil
    UProxyBitmapMaterial* GStencilProxy = nullptr;
    UFinalBlend* GStencilBlend = nullptr;

    void DrawStencilComposite(FLevelRenderState* State, UViewport* Viewport, FRenderInterface* RI)
    {
        RI->PushState(0x8000000e);
        if (!GStencilProxy)
        {
            static FSolidColorTexture Texture(FColor(0, 0, 0, 255));
            GStencilProxy = static_cast<UProxyBitmapMaterial*>(UObject::StaticConstructObject(UProxyBitmapMaterial::StaticClass()));
            GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GStencilProxy));
            GStencilProxy->SetTextureInterface(&Texture);
        }
        if (!GStencilBlend)
        {
            GStencilBlend = static_cast<UFinalBlend*>(UObject::StaticConstructObject(UFinalBlend::StaticClass()));
            GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GStencilBlend));
            GStencilBlend->Material = GStencilProxy;
            GStencilBlend->FrameBufferBlending = 7;
            GStencilBlend->ZWrite = 0;
            GStencilBlend->TwoSided = 1;
        }
        RI->SetStencilOp(8, ~State->StencilMasks, 0xffffffff, 1, 1, 3, State->StencilMasks);
        const FLOAT SizeX = static_cast<FLOAT>(Viewport->SizeX);
        const FLOAT SizeY = static_cast<FLOAT>(Viewport->SizeY);
        FCanvasUtil Canvas(&Viewport->RenderTarget, RI);
        Canvas.DrawTile(0.f, 0.f, SizeX, SizeY, 0.f, 0.f, 0.f, 0.f, 1.f, GStencilBlend, FColor(0, 0, 0, 255));
        RI->PopState(0);
    }

    void FlushProjectedShadows(FLevelSceneNode* SceneNode, FRenderInterface* RI)
    {
        if (!SceneNode->Viewport->bHitTesting)
            for (TMemLink<FProjectorBatch*>* Link = GProjectorBatches; Link; Link = Link->Next)
                RenderProjectorBatch(Link->Value, SceneNode, RI);
        GProjectorBatches = nullptr;
    }

    void RenderTranslucents(FLevelRenderState* State, FLevelSceneNode* SceneNode, FRenderInterface* RI, TMemLink<FProjectorBatch*>* SavedShadows)
    {
        TArray<FActorRenderData*> Particles;
        for (FTranslucentDraw* Draw = State->Translucents; Draw; Draw = Draw->Next)
        {
            if (Draw->bBspNode)
            {
                RI->PushState(0x8000000e);
                RenderTranslucentNode(State, Draw, SceneNode, RI);
                RI->PopState(0);
            }
            else if (Draw->Actor->Actor->DrawType == 10)
                Particles.AddItem(Draw->Actor);
            else
            {
                RenderActorData(State, Draw->Actor);
                if (State->Batches.NumBatches)
                    { FPortZone P6(PZ_StaticMeshActor); RenderStaticMeshBatches(State, SceneNode, RI); }
            }
            FlushProjectedShadows(SceneNode, RI);
        }
        GProjectorBatches = SavedShadows;
        for (INT i = 0; i < Particles.Num(); i++)
            RenderActorWithQuery(State, Particles[i]);
    }
}

extern INT GPortPlayerFrames;
extern INT GPortPoses;

namespace
{
    void PortCountLevelRender(FLevelSceneNode* SceneNode)
    {
        GPortLevelRenders++;
        if (SceneNode->Parent)
            GPortChildRenders++;
        static DOUBLE Next = 0.0;
        static INT FramesAtStart = 0;
        if ((GPortLevelRenders & 63) != 0)
            return;
        const DOUBLE Now = appSeconds();
        if (Now < Next)
            return;
        const INT Frames = GPortPlayerFrames - FramesAtStart;
        if (Next != 0.0 && Frames > 0)
            GLog->Logf(TEXT("level renders in 30 s: %.2f a frame (%.2f child scenes), %.2f gathers a frame walking %.0f dynamic actors each, %.1f lights updated a frame; ")
                       TEXT("%.1f visible actors filed a frame, %.1f of them occlusion query candidates; %.1f skeletons posed a frame; %.0f bsp nodes walked a frame"),
                GPortLevelRenders / static_cast<FLOAT>(Frames), GPortChildRenders / static_cast<FLOAT>(Frames), GPortGathers / static_cast<FLOAT>(Frames),
                GPortGathers ? GPortGatherActors / static_cast<FLOAT>(GPortGathers) : 0.f, GPortGatherLights / static_cast<FLOAT>(Frames),
                GPortFiledActors / static_cast<FLOAT>(Frames), GPortQueryableActors / static_cast<FLOAT>(Frames), GPortPoses / static_cast<FLOAT>(Frames),
                GPortBspNodes / static_cast<FLOAT>(Frames));
            GPortFiledActors = GPortQueryableActors = GPortPoses = GPortBspNodes = 0;
        Next = Now + 30.0;
        FramesAtStart = GPortPlayerFrames;
        GPortLevelRenders = GPortGathers = GPortGatherActors = GPortGatherLights = GPortChildRenders = 0;
    }
}

// 0x0017578d. gathers what the view can see and draws it.
void RenderLevel(FLevelSceneNode* SceneNode, FRenderInterface* RI)
{
    FPortZone PAll(PZ_Level);
    if (GPortProfileOn)
        PortCountLevelRender(SceneNode);
    // a scene drawn during the tick (a shadow or target view) must not read particles the worker is updating
    PortJoinParticles();
    ULevel* Level = SceneNode->Level;
    UModel* Model = SceneNode->Model;
    UViewport* Viewport = SceneNode->Viewport;
    FMemMark Mark(GMem);

    if (GTopLevelState && !GGatherState)
    {
        delete GTopLevelState;
        GTopLevelState = nullptr;
    }
    if (!GTopLevelState)
        GTopLevelState = new FLevelRenderState;

    // a child view rendered during the top level one gathers nothing of its own
    FLevelRenderState LocalState;
    FLevelRenderState* State = GGatherState ? &LocalState : GTopLevelState;

    if (++GRenderTag == 0)
    {
        GRenderTag = 1;
        for (INT i = 0; i < Level->Actors.Num(); i++)
            if (Level->Actors[i] && Level->Actors[i]->ActorRenderData)
                Level->Actors[i]->ActorRenderData->RenderTag = 0;
    }
    State->SceneNode = SceneNode;
    State->RI = RI;
    State->Level = Level;
    State->Model = Model;
    State->Client = Cast<UClient>(Viewport->GetOuter());

    if (!SceneNode->Parent)
        ResetFrameLeafList();

    if (Viewport->Actor->UseFixedVisibility)
        RI->SetTransform(TT_WorldToCamera, Viewport->Actor->RenderWorldToCamera);
    else
        RI->SetTransform(TT_WorldToCamera, SceneNode->WorldToCamera);
    RI->SetTransform(TT_CameraToScreen, SceneNode->CameraToScreen);
    RI->SetCullMode(static_cast<ECullMode>(SceneNode->Determinant < 0.f ? 1 : 0));

    FDynamicLight* Lights[256];
    FProjectorRenderInfo* Projectors[256];
    INT NumLights = 0;
    INT NumProjectors = 0;
    const INT OcclusionMode = SceneNode->CanUseHardwareOcclusion() ? State->Client->HWCull : 0;

    if (!GGatherState)
    {
        { FPortZone P1(PZ_Gather); GatherFrameObjects(State, Viewport, OcclusionMode, Lights, NumLights, Projectors, NumProjectors); }
    }
    else
    {
        State->LeafActors = GGatherState->LeafActors;
        State->Actors = GGatherState->Actors;
        NumLights = GGatherLightCount;
        NumProjectors = GGatherProjectorCount;
        memcpy(Lights, GGatherLights, NumLights * sizeof(FDynamicLight*));
        memcpy(Projectors, GGatherProjectors, NumProjectors * sizeof(FProjectorRenderInfo*));
    }
    GGatherProjectorCount = NumProjectors;
    GGatherLightCount = NumLights;

    InitRenderLists(State);
    TMemLink<FProjectorBatch*>* SavedShadows = GProjectorBatches;
    GProjectorBatches = nullptr;

    // the zones this view can look into
    if (Viewport->Unknown18C == 0)
    {
        auto* Volume = new (GMem.PushBytes(sizeof(FConvexVolume), 16)) FConvexVolume(SceneNode->GetViewFrustum());
        auto* Link = reinterpret_cast<TMemLink<FConvexVolume*>*>(GMem.PushBytes(sizeof(TMemLink<FConvexVolume*>), 16));
        Link->Value = Volume;
        Link->Next = nullptr;
        State->Zones[SceneNode->ViewZone].Volumes = Link;
        State->ActiveZones = nullptr;
        PushLink(State->ActiveZones, SceneNode->ViewZone);
        State->ZoneMask = QWORD(1) << SceneNode->ViewZone;
    }
    else
    {
        State->ActiveZones = nullptr;
        for (INT i = 1; i < Model->NumZones; i++)
            PushLink(State->ActiveZones, i);
        State->ZoneMask = (QWORD(1) << Model->NumZones) - 1;
        for (INT i = 0; i < Model->NumZones; i++)
        {
            auto* Link = reinterpret_cast<TMemLink<FConvexVolume*>*>(GMem.PushBytes(sizeof(TMemLink<FConvexVolume*>), 16));
            Link->Value = new (GMem.PushBytes(sizeof(FConvexVolume), 16)) FConvexVolume;
            Link->Next = nullptr;
            State->Zones[i].Volumes = Link;
        }
    }
    AddZoneAntiPortals(State, SceneNode->ViewZone);

    FBspFrame* Root = nullptr;
    if (Model->Nodes.Num())
    {
        Root = NewBspFrame(NumLights, NumProjectors);
        memcpy(Root->Lights, Lights, NumLights * sizeof(void*));
        memcpy(Root->Projectors, Projectors, NumProjectors * sizeof(void*));
        Root->bVisited = 0;
        Root->iNode = 0;
        Root->bOutside = Model->RootOutside;
        Root->Parent = nullptr;
    }

    // anti portals in the root zone hide the bsp as it is walked
    for (TMemLink<FActorRenderData*>* Link = State->Actors; Link; Link = Link->Next)
    {
        FActorRenderData* Data = Link->Value;
        if (Data->Actor->DrawType == 11 && Data->Actor->AntiPortal && (Viewport->Actor->ShowFlags & 0x800)
            && State->Zones[0].BoxVisible(Data->BoundingBox) && WithinCullDistance(SceneNode, Data))
            PushLink(State->Zones[0].AntiPortals, BuildAntiPortalVolume(SceneNode->ViewOrigin, Data));
    }

    { FPortZone P2(PZ_BspWalk); TraverseBsp(State, Root); }

    // the actors that are not anti portals
    for (TMemLink<FActorRenderData*>* Link = State->Actors; Link; Link = Link->Next)
    {
        FActorRenderData* Data = Link->Value;
        if (Data->Actor->DrawType == 11 && Data->Actor->AntiPortal && (Viewport->Actor->ShowFlags & 0x800))
            continue;
        if (State->Zones[0].BoxVisible(Data->BoundingBox) && WithinCullDistance(SceneNode, Data))
            FileVisibleActor(State, Data, OcclusionMode);
    }

    URenderDevice* RenDev = Viewport->RenDev;
    // the first clause tests the never set 0x0045a77c, so it always passes
    if (!RenDev->UseStencil && State->ChildNodes)
    {
        RenderChildNodes(State, RI);
        UFrameFX* FrameFX = FindFrameFX(Viewport->Actor);
        if (FrameFX && GFrameFXTarget)
            RI->SetViewport(0, 0, GFrameFXTarget->GetWidth(), GFrameFXTarget->GetHeight());
        RI->Clear(0, FColor(0, 0, 0, 255), 1, 1.f, 0, 0);
        if (FrameFX && GFrameFXTarget)
            RI->SetViewport(Viewport->Unknown88, Viewport->Unknown8C, Viewport->SizeX, Viewport->SizeY);
    }

    { FPortZone P3(PZ_Terrain); RenderLevelTerrain(State, SceneNode, RI, Lights, NumLights, Projectors, NumProjectors); }

    RI->PushState(0x8000000e);
    RI->SetTransform(TT_LocalToWorld, FMatrix::Identity);
    { FPortZone P4(PZ_BspDraw);
    for (TMemLink<INT>* Link = State->DrawSections; Link; Link = Link->Next)
        RenderBspDrawList(State->SectionDrawLists[Link->Value], SceneNode, RI);
    }
    { FPortZone P5(PZ_Actors);
    for (TMemLink<FActorRenderData*>* Link = State->VisibleActors; Link; Link = Link->Next)
        RenderActorWithQuery(State, Link->Value);
    for (TMemLink<FActorRenderData*>* Link = State->LeafVisibleActors; Link; Link = Link->Next)
        RenderActorWithQuery(State, Link->Value);
    }

    RenderStaticMeshBatches(State, SceneNode, RI);
    { FPortZone PortShadows(PZ_ProjectedShadows); FlushProjectedShadows(SceneNode, RI); }
    RI->PopState(0);

    if (RenDev->UseStencil)
    {
        for (TMemLink<FBspStencilDrawList*>* Link = State->StencilDrawLists; Link; Link = Link->Next)
            RenderBspStencilList(Link->Value, SceneNode, RI);
        if (State->StencilMasks)
            DrawStencilComposite(State, Viewport, RI);
        { FPortZone PortChildren(PZ_ChildScenes); RenderChildNodes(State, RI); }
    }

    // child views have mode 0: their queries would be drawn with the wrong camera
    if (OcclusionMode)
        GOcclusion.IssueQueries(SceneNode);
    { FPortZone PortDeco(PZ_DecoLayers); RenderDecoLayers(State, SceneNode, RI); }
    { FPortZone P7(PZ_Translucent); RenderTranslucents(State, SceneNode, RI, SavedShadows); }

    if (!SceneNode->Parent && (Viewport->Actor->ShowFlags & 0x400000))
    {
        RI->PushState(0x8000000e);
        GCoronas.Render(SceneNode, RI);
        RI->PopState(0);
    }

    if (GGatherState == State)
        GGatherState = nullptr;
    Mark.Pop();
}

// 0x0003fb56. the actor's skin, then the mesh's material for the slot.
UMaterial* ULodMeshInstance::GetMaterial(INT Index, AActor* Owner)
{
    if (Owner && Owner->GetSkin(Index))
        return Owner->GetSkin(Index);
    ULodMesh* LodMesh = static_cast<ULodMesh*>(Mesh);
    if (Index != 0 && Index < LodMesh->Materials.Num())
        return LodMesh->Materials[Index];
    if (Owner && Owner->Skins.Num())
        return Owner->Skins[0];
    if (Index >= 0 && Index < LodMesh->Materials.Num())
        return LodMesh->Materials[Index];
    if (Index < LodMesh->Materials.Num() || LodMesh->Materials.Num() < 1)
        return nullptr;
    return LodMesh->Materials[0];
}

static FPlane TransformPlane(const FMatrix& M, const FPlane& P)
{
    return FPlane(P.X * M.M[0][0] + P.Y * M.M[1][0] + P.Z * M.M[2][0] + P.W * M.M[3][0],
        P.X * M.M[0][1] + P.Y * M.M[1][1] + P.Z * M.M[2][1] + P.W * M.M[3][1],
        P.X * M.M[0][2] + P.Y * M.M[1][2] + P.Z * M.M[2][2] + P.W * M.M[3][2],
        P.X * M.M[0][3] + P.Y * M.M[1][3] + P.Z * M.M[2][3] + P.W * M.M[3][3]);
}

static FVector BoneOrigin(const FMatrix& M)
{
    return FVector(M.M[3][0], M.M[3][1], M.M[3][2]);
}

// 0x0045b800, the bone matrices the skinner works with
// port: the bones as the 3x4 part the pose uses. the xbox transforms each vertex by every bone with a full 4x4 and
// sums the weighted results; blending the bones first and transforming once gives the same pose up to float rounding
// with far less work.
struct alignas(16) FBone34
{
    FLOAT M[4][4]; // the rows padded to four for neon
};
static FBone34 GSkinBones34[256];

#if defined(__ARM_NEON)
static inline void BlendBones34(FBone34& Out, const FBone34& Bone, FLOAT Weight)
{
    for (INT Row = 0; Row < 4; Row++)
        vst1q_f32(Out.M[Row], vmulq_n_f32(vld1q_f32(Bone.M[Row]), Weight));
}

static inline void AddBone34(FBone34& Out, const FBone34& Bone, FLOAT Weight)
{
    for (INT Row = 0; Row < 4; Row++)
        vst1q_f32(Out.M[Row], vmlaq_n_f32(vld1q_f32(Out.M[Row]), vld1q_f32(Bone.M[Row]), Weight));
}

static inline void SkinPose34(FPlane Out[2], const FVector& P, const FVector& N, const FBone34& B)
{
    const float32x4_t R0 = vld1q_f32(B.M[0]), R1 = vld1q_f32(B.M[1]), R2 = vld1q_f32(B.M[2]), R3 = vld1q_f32(B.M[3]);
    const float32x4_t Pos = vmlaq_n_f32(vmlaq_n_f32(vmlaq_n_f32(R3, R0, P.X), R1, P.Y), R2, P.Z);
    const float32x4_t Nrm = vmlaq_n_f32(vmlaq_n_f32(vmulq_n_f32(R0, N.X), R1, N.Y), R2, N.Z);
    Out[0] = FPlane(vgetq_lane_f32(Pos, 0), vgetq_lane_f32(Pos, 1), vgetq_lane_f32(Pos, 2), 1.f);
    Out[1] = FPlane(vgetq_lane_f32(Nrm, 0), vgetq_lane_f32(Nrm, 1), vgetq_lane_f32(Nrm, 2), 0.f);
}
#else
static inline void BlendBones34(FBone34& Out, const FBone34& Bone, FLOAT Weight)
{
    for (INT Row = 0; Row < 4; Row++)
        for (INT Col = 0; Col < 4; Col++)
            Out.M[Row][Col] = Bone.M[Row][Col] * Weight;
}

static inline void AddBone34(FBone34& Out, const FBone34& Bone, FLOAT Weight)
{
    for (INT Row = 0; Row < 4; Row++)
        for (INT Col = 0; Col < 4; Col++)
            Out.M[Row][Col] += Bone.M[Row][Col] * Weight;
}

static inline void SkinPose34(FPlane Out[2], const FVector& P, const FVector& N, const FBone34& B)
{
    for (INT Col = 0; Col < 3; Col++)
    {
        (&Out[0].X)[Col] = P.X * B.M[0][Col] + P.Y * B.M[1][Col] + P.Z * B.M[2][Col] + B.M[3][Col];
        (&Out[1].X)[Col] = N.X * B.M[0][Col] + N.Y * B.M[1][Col] + N.Z * B.M[2][Col];
    }
    Out[0].W = 1.f;
    Out[1].W = 0.f;
}
#endif

static FVector UnpackSkinNormal(DWORD Packed)
{
    return FVector(static_cast<FLOAT>(static_cast<INT>(Packed & 0x3ff) - 0x1ff),
        static_cast<FLOAT>(static_cast<INT>((Packed >> 10) & 0x3ff) - 0x1ff),
        static_cast<FLOAT>(static_cast<INT>((Packed >> 20) & 0x3ff) - 0x1ff));
}

// 0x000443d8
INT USkeletalMeshInstance::GetSkinnedVertexCount()
{
    return static_cast<USkeletalMesh*>(Mesh)->LODModels[CurrentLOD].Unknown14;
}

void* (*GPortSkinAlloc)(INT Bytes) = nullptr;
void (*GPortSkinRun)(void (*Fn)(void*), void* Arg) = nullptr;

namespace {

// a posed vertex that later wedges share
struct FSharedPose
{
    FVector Position;
    FVector Normal;
};

// port: the vertex loop of SkinVertices, apart so it can run on another core. reads only the lod's skin stream and the
// bones given.
// pc (engine 0x1050bc00): the skin stream as the mesh file stores it. an entry's first dword has the influence count
// less one in bits 28 to 30, and the top bit when later wedges share the pose. each influence is a weight in bits 12 to
// 27 over the bone times 6, and the pc keeps the bone's bits in the weight. a top nibble of 15 marks a wedge with an
// earlier pose, numbered by its position in the pc's array of vectors: twice the pose, times 3. two dwords of texture
// coordinates end every entry. the xbox (0x000483bb) skins from runs it packs at load, with 8 bit weights.
void SkinPoses(const FBone34* Bones, const FSkinPoint* Point, const DWORD* Data, FSharedPose* Shared, FUntransformedVertex* Dest)
{
    const auto Weight = [](DWORD Influence) { return static_cast<FLOAT>(Influence & 0x0fffffff) * (1.f / 268435456.f); };
    const auto Bone = [&](DWORD Influence) -> const FBone34& { return Bones[(Influence & 0xfff) / 6]; };
    INT NumShared = 0;
    for (; *Data != 0xffffffff; Data += 2, Dest++)
    {
        const DWORD First = *Data;
        if (First >> 28 == 15)
        {
            const FSharedPose& Pose = Shared[(First & 0x0fffffff) / 6];
            Dest->Position = Pose.Position;
            Dest->Normal = Pose.Normal;
            Data++;
        }
        else
        {
            const INT Count = static_cast<INT>((First >> 28) & 7) + 1;
            FPlane Pose[2];
            const FVector Normal = UnpackSkinNormal(Point->Unknown0C);
            if (Count == 1)
                SkinPose34(Pose, Point->Point, Normal, Bone(First));
            else
            {
                FBone34 Blend;
                BlendBones34(Blend, Bone(First), Weight(First));
                for (INT i = 1; i < Count; i++)
                    AddBone34(Blend, Bone(Data[i]), Weight(Data[i]));
                SkinPose34(Pose, Point->Point, Normal, Blend);
            }
            const FSharedPose Posed = { FVector(Pose[0].X, Pose[0].Y, Pose[0].Z), FVector(Pose[1].X, Pose[1].Y, Pose[1].Z) };
            Dest->Position = Posed.Position;
            Dest->Normal = Posed.Normal;
            if (First & 0x80000000)
                Shared[NumShared++] = Posed;
            Point++;
            Data += Count;
        }
        memcpy(&Dest->U, &Data[0], sizeof(FLOAT));
        memcpy(&Dest->V, &Data[1], sizeof(FLOAT));
    }
}

// the 3x4 bone matrices the loop blends: the reference pose's inverse times the posed bone
void MakeSkinBones(FBone34* Bones, const FMatrix* RefBasesInverse, const FMatrix* SpaceBases, INT NumBones)
{
    for (INT i = 0; i < NumBones; i++)
    {
        const FMatrix Bone = RefBasesInverse[i] * SpaceBases[i];
        for (INT Row = 0; Row < 4; Row++)
        {
            for (INT Col = 0; Col < 3; Col++)
                Bones[i].M[Row][Col] = Bone.M[Row][Col];
            Bones[i].M[Row][3] = 0.f;
        }
    }
}

// port: a vertex loop left to GPortSkinRun, with its own copy of the posed bones; the mesh's reference pose and stream
// do not change while it runs
struct FSkinJob
{
    FUntransformedVertex* Dest;
    const FSkinPoint* Points;
    const DWORD* SkinData;
    const FMatrix* RefBasesInverse;
    INT NumBones;
    FBone34* Bones;       // NumBones, after the posed bones
    FSharedPose* Shared;  // the lod's UnknownD0, after those
    FMatrix SpaceBases[1]; // NumBones of them
};

void RunSkinJob(void* Arg)
{
    FPortZone PortZone(PZ_Skinning);
    FSkinJob* Job = static_cast<FSkinJob*>(Arg);
    MakeSkinBones(Job->Bones, Job->RefBasesInverse, Job->SpaceBases, Job->NumBones);
    SkinPoses(Job->Bones, Job->Points, Job->SkinData, Job->Shared, Job->Dest);
}

}

// 0x000483bb. poses the current lod's vertices into Dest.
void USkeletalMeshInstance::SkinVertices(FUntransformedVertex* Dest)
{
    FPortZone PortZone(PZ_Skinning);
    USkeletalMesh* SkelMesh = static_cast<USkeletalMesh*>(Mesh);
    FStaticLODModel& LOD = SkelMesh->LODModels[CurrentLOD];
    const INT NumBones = Min(SpaceBases.Num(), 256);
    // port: the bones and the loop go to another core when the renderer allows it and nothing reads the result here
    if (GPortSkinRun && GPortSkinAlloc && !bDebugNormals && NumBones > 0 && LOD.SkinData.Num())
    {
        const INT PosedBytes = static_cast<INT>(sizeof(FSkinJob) + sizeof(FMatrix) * (NumBones - 1));
        const INT BonesAt = (PosedBytes + 15) & ~15;
        const INT SharedAt = BonesAt + static_cast<INT>(sizeof(FBone34)) * NumBones;
        if (BYTE* Memory = static_cast<BYTE*>(GPortSkinAlloc(SharedAt + static_cast<INT>(sizeof(FSharedPose)) * LOD.UnknownD0)))
        {
            FSkinJob* Job = reinterpret_cast<FSkinJob*>(Memory);
            Job->Dest = Dest;
            Job->Points = LOD.SkinPoints.GetData();
            Job->SkinData = LOD.SkinData.GetData();
            Job->RefBasesInverse = SkelMesh->RefBasesInverse.GetData();
            Job->NumBones = NumBones;
            Job->Bones = reinterpret_cast<FBone34*>(Memory + BonesAt);
            Job->Shared = reinterpret_cast<FSharedPose*>(Memory + SharedAt);
            memcpy(Job->SpaceBases, SpaceBases.GetData(), sizeof(FMatrix) * NumBones);
            GPortSkinRun(RunSkinJob, Job);
            return;
        }
    }
    MakeSkinBones(GSkinBones34, SkelMesh->RefBasesInverse.GetData(), SpaceBases.GetData(), NumBones);
    static TArray<FSharedPose> SharedPoses;
    if (SharedPoses.Num() < LOD.UnknownD0)
        SharedPoses.Add(LOD.UnknownD0 - SharedPoses.Num());
    if (LOD.SkinData.Num())
        SkinPoses(GSkinBones34, LOD.SkinPoints.GetData(), LOD.SkinData.GetData(), SharedPoses.GetData(), Dest);

    if (!bDebugNormals)
        return;
    if (LOD.SkinPoints.Num() != DebugVerts.Num())
    {
        LOD.Influences.Load();
        LOD.Wedges.Load();
        DebugVerts.Empty();
        DebugVerts.AddZeroed(LOD.SkinPoints.Num());
        TArray<INT> Counts;
        Counts.AddZeroed(LOD.SkinPoints.Num());
        for (INT i = 0; i < LOD.Influences.Num(); i++)
        {
            const FVertInfluence& Influence = LOD.Influences[i];
            if (++Counts[Influence.PointIndex] == 0)
                Counts[Influence.PointIndex] = Influence.BoneIndex + 1;
        }
        for (INT i = 0; i < DebugVerts.Num(); i++)
        {
            if (i < LOD.Wedges.Num() && LOD.Wedges[i].VertexIndex < LOD.SkinPoints.Num())
            {
                const INT Count = Counts[LOD.Wedges[i].VertexIndex];
                DebugVerts[i].Kind = Count;
                DebugVerts[i].Kind2 = Count - 1;
            }
        }
    }
    if (Dest)
    {
        for (INT i = 0; i < LOD.SkinPoints.Num(); i++)
        {
            DebugVerts[i].Position = Dest[i].Position;
            DebugVerts[i].Normal = Dest[i].Normal;
        }
    }
}

// 0x00160496, vtable 0x003dd64c. pool entries put a stable cache identity in front of an instance's skin stream.
class FDynamicVertexBufferEntry : public FVertexStream
{
public:
    // 0x00160496
    FDynamicVertexBufferEntry(INT InSize, FDynamicVertexBufferEntry* InNext) : Size(InSize), Next(InNext)
    {
        CacheId = MakeCacheId(RRT_VertexStream);
        Revision = 0;
    }

    // 0x00160461
    void Attach(FVertexStream* InStream)
    {
        Stream = InStream;
        if (InStream)
        {
            Revision++;
            BaseRevision = Revision;
        }
    }

    // 0x0016044c
    INT GetRevision() override { return Stream->GetRevision() + BaseRevision; }
    INT GetStride() override { return Stream->GetStride(); }
    INT GetSize() override { return Size; }
    UBOOL HintDynamic() override { return 1; }
    INT GetComponents(FVertexComponent* Components) override { return Stream->GetComponents(Components); }
    void GetStreamData(void* Dest) override { Stream->GetStreamData(Dest); }
    void GetRawStreamData(void** Dest, INT FirstVertex) override { Stream->GetRawStreamData(Dest, FirstVertex); }

    INT                         Size;
    INT                         BaseRevision = 0;
    FVertexStream*              Stream = nullptr;
    FDynamicVertexBufferEntry*  Next;
    INT                         Flags = 0;
};

// 0x0049f938
static FDynamicVertexBufferEntry* GDynamicVertexBuffers = nullptr;

// 0x001605f9. each entry's age counts down once a frame; an entry at zero is freed.
void ReleaseAgedDynamicVertexBuffers(UViewport* Viewport)
{
    FDynamicVertexBufferEntry* Prev = nullptr;
    FDynamicVertexBufferEntry* Entry = GDynamicVertexBuffers;
    while (Entry)
    {
        FDynamicVertexBufferEntry* Next = Entry->Next;
        Entry->Stream = nullptr;
        if (--Entry->Flags < 1)
        {
            if (Prev)
                Prev->Next = Next;
            else
                GDynamicVertexBuffers = Next;
            Entry->Next = nullptr;
            Viewport->RenDev->FlushResource(Entry->CacheId);
            delete Entry;
        }
        else
        {
            Prev = Entry;
        }
        Entry = Next;
    }
}

// 0x00160478. declared by its callers; UnSkeletalMesh.cpp is the only one.
void SerializeDynamicVertexBuffers(FArchive& Ar)
{
    for (FDynamicVertexBufferEntry* Entry = GDynamicVertexBuffers; Entry; Entry = Entry->Next)
        Entry->FRenderResource::Serialize(Ar);
}

// 0x0016055d. the entry already holding Stream, or the free one closest in size, or a new one.
static FDynamicVertexBufferEntry* GetDynamicVertexBuffer(FVertexStream* Stream)
{
    const INT Size = Stream->GetSize();
    FDynamicVertexBufferEntry* Best = nullptr;
    INT BestWaste = 0x7fffffff;
    for (FDynamicVertexBufferEntry* Entry = GDynamicVertexBuffers; Entry; Entry = Entry->Next)
    {
        const INT EntrySize = Entry->GetSize();
        if (Size > EntrySize)
            continue;
        if (Entry->Stream == Stream)
            return Entry;
        if (!Entry->Stream && (!Best || EntrySize - Size < BestWaste))
        {
            BestWaste = EntrySize - Size;
            Best = Entry;
        }
    }
    if (Best)
        return Best;
    GDynamicVertexBuffers = new FDynamicVertexBufferEntry(Size, GDynamicVertexBuffers);
    return GDynamicVertexBuffers;
}

// 0x0045fcac
static UFinalBlend* GImpostorBlend = nullptr;
// 0x0045fcdc and 0x0045fcb0
static UShader* GSkelWireframeShader = nullptr;

static UShader* GetSkelWireframeShader()
{
    if (!GSkelWireframeShader)
    {
        GSkelWireframeShader = static_cast<UShader*>(UObject::StaticConstructObject(UShader::StaticClass()));
        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GSkelWireframeShader));
        GSkelWireframeShader->Wireframe = 1;
    }
    return GSkelWireframeShader;
}

// 0x000453dd, vtable 0x003cc524. the four corners of an impostor.
class FImpostorVertexStream : public FVertexStream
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

    FVertex Vertices[4];

    FImpostorVertexStream() { CacheId = MakeCacheId(RRT_VertexStream); }

    INT GetStride() override { return sizeof(FVertex); }
    INT GetSize() override { return sizeof(Vertices); }
    // 0x001a1a8c
    INT GetComponents(FVertexComponent* Components) override
    {
        Components[0] = { CT_Float3, FVF_Position };
        Components[1] = { CT_Float3, FVF_Normal };
        Components[2] = { CT_Color, FVF_Diffuse };
        Components[3] = { CT_Float2, FVF_TexCoord0 };
        return 4;
    }
    // 0x00045444
    void GetStreamData(void* Dest) override { memcpy(Dest, Vertices, sizeof(Vertices)); }
    // 0x00045459
    void GetRawStreamData(void** Dest, INT FirstVertex) override { *Dest = &Vertices[FirstVertex]; }
};

// 0x0004c577. the flat card drawn when the actor is too small for any lod.
void USkeletalMeshInstance::DrawImpostor(FActorRenderData* Data, FLevelSceneNode* SceneNode, FRenderInterface* RI, TMemLink<FDynamicLight*>* Lights)
{
    AActor* Owner = Data->Actor;
    ULodMesh* LodMesh = static_cast<ULodMesh*>(Owner->Mesh);
    const FLodMeshUnknownE8& Info = LodMesh->UnknownE8;
    const FLOAT DrawScale = Owner->DrawScale;
    const FVector Center = Owner->Location + Info.Unknown1C * DrawScale;
    const FMatrix Rotation = FRotationTranslationMatrix(*reinterpret_cast<const FRotator*>(&Info.Unknown10), FVector(0.f, 0.f, 0.f));
    FVector AxisX(1.f, 0.f, 0.f);
    FVector AxisY(0.f, 1.f, 0.f);

    const INT TextureSize = Owner->Texture ? Owner->Texture->MaterialUSize() : 0;
    const FVector UprightX = FVector(0.f, DrawScale * Owner->DrawScale3D.X, 0.f) * static_cast<FLOAT>(TextureSize);
    const FVector UprightY = FVector(0.f, 0.f, -DrawScale * Owner->DrawScale3D.Y) * static_cast<FLOAT>(TextureSize);
    const FVector FacingX = SceneNode->CameraX.SafeNormal() * DrawScale * Owner->DrawScale3D.X * static_cast<FLOAT>(TextureSize);
    const FVector FacingY = (FVector(0.f, 0.f, 0.f) - SceneNode->CameraY.SafeNormal()) * DrawScale * Owner->DrawScale3D.Y * static_cast<FLOAT>(TextureSize);
    const FLOAT HalfX = Info.Unknown4.X * 0.5f;
    const FLOAT HalfY = Info.Unknown4.Y * 0.5f;
    switch (Info.Unknown2C)
    {
    case 0:
        AxisX = Rotation.TransformNormal(FacingX) * HalfX;
        AxisY = Rotation.TransformNormal(FacingY) * HalfY;
        break;
    case 1:
        AxisX = Rotation.TransformNormal(UprightX) * HalfX;
        AxisY = Rotation.TransformNormal(UprightY) * HalfY;
        break;
    case 2:
        AxisX = FacingX * HalfX;
        AxisY = Rotation.TransformNormal(UprightY) * HalfY;
        break;
    case 3:
        AxisX = Rotation.TransformNormal(UprightX) * HalfX;
        AxisY = FacingY * HalfY;
        break;
    }

    FImpostorVertexStream Stream;
    const FColor Color = FColor(FPlane(Info.Unknown28.R / 255.f, Info.Unknown28.G / 255.f, Info.Unknown28.B / 255.f, 1.f));

    UMaterial* Material = static_cast<UMaterial*>(Info.Unknown0);
    if (!Material)
        Material = Owner->Texture;
    if (UTexture* Texture = Cast<UTexture>(Material))
    {
        if (!GImpostorBlend)
        {
            GImpostorBlend = static_cast<UFinalBlend*>(UObject::StaticConstructObject(UFinalBlend::StaticClass()));
            GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GImpostorBlend));
        }
        GImpostorBlend->Material = Texture;
        GImpostorBlend->TwoSided = 1;
        const BYTE Style = Owner->Style;
        if (Texture->bMasked || Style == 2)
        {
            GImpostorBlend->FrameBufferBlending = 0;
            GImpostorBlend->ZWrite = 1;
            GImpostorBlend->ZTest = 1;
            GImpostorBlend->AlphaTest = 1;
            GImpostorBlend->AlphaRef = 0x7f;
        }
        else if (Texture->bAlphaTexture)
        {
            GImpostorBlend->FrameBufferBlending = 2;
            GImpostorBlend->ZWrite = 0;
            GImpostorBlend->ZTest = 1;
            GImpostorBlend->AlphaTest = 1;
            GImpostorBlend->AlphaRef = 0;
        }
        else if (Style == 3 || Style == 4)
        {
            GImpostorBlend->FrameBufferBlending = Style == 3 ? 4 : 1;
            GImpostorBlend->ZWrite = 0;
            GImpostorBlend->ZTest = 1;
            GImpostorBlend->AlphaTest = 0;
        }
        Material = GImpostorBlend;
    }

    FImpostorVertexStream::FVertex* V = Stream.Vertices;
    V[0].Position = Center - AxisX - AxisY;
    V[1].Position = Center + AxisX - AxisY;
    V[2].Position = Center + AxisX + AxisY;
    V[3].Position = Center - AxisX + AxisY;
    if (Info.Unknown34 == 1)
    {
        const FVector N0 = (V[0].Position - V[2].Position) * 0.5f;
        const FVector N1 = (V[1].Position - V[3].Position) * 0.5f;
        V[0].Normal = N0;
        V[1].Normal = N1;
        V[2].Normal = FVector(0.f, 0.f, 0.f) - N0;
        V[3].Normal = FVector(0.f, 0.f, 0.f) - N1;
    }
    else
    {
        const FVector Normal = (AxisX ^ AxisY).SafeNormal();
        for (INT i = 0; i < 4; i++)
            V[i].Normal = Normal;
    }
    const FLOAT U[4] = { 0.f, 1.f, 1.f, 0.f };
    const FLOAT Vs[4] = { 0.f, 0.f, 1.f, 1.f };
    for (INT i = 0; i < 4; i++)
    {
        V[i].Color = Color;
        V[i].U = U[i];
        V[i].V = Vs[i];
    }

    const INT FirstVertex = RI->SetDynamicStream(VS_FixedFunction, &Stream);
    RI->SetTransform(TT_LocalToWorld, FMatrix::Identity);
    if (Info.Unknown34 == 0)
        RI->EnableLighting(0, 1, 0, nullptr, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
    else
    {
        RI->EnableLighting(1, 1, 1, nullptr, SceneNode->Viewport->Actor->RendMap == 7, Data->BoundingSphere, 0);
        INT iLight = 0;
        for (TMemLink<FDynamicLight*>* Link = Lights; Link && iLight < 4; Link = Link->Next, iLight++)
            RI->SetLight(iLight, Link->Value, 1.f);
        const FColor Base = Data->AmbientColor;
        RI->SetAmbientLight(FColor(FPlane(Base.R / 255.f * 0.5f, Base.G / 255.f * 0.5f, Base.B / 255.f * 0.5f, Base.A / 255.f * 0.5f)));
    }
    RI->SetMaterial(Material, nullptr, nullptr, nullptr);
    RI->SetIndexBuffer(nullptr, 0);
    RI->DrawPrimitive(PT_TriangleFan, FirstVertex, 2, INDEX_NONE, INDEX_NONE);
}

// the lod bias colour of a debug normal, by how many bones move the vertex
static FColor SkelNormalColor(INT Kind)
{
    switch (Kind)
    {
    case 1: return FColor(FPlane(0.f, 0.8f, 0.f, 0.f));
    case 2: return FColor(FPlane(0.8f, 0.2f, 0.f, 0.f));
    case 3: return FColor(FPlane(0.8f, 0.f, 1.f, 0.f));
    case 4: return FColor(FPlane(0.15f, 0.75f, 1.f, 0.f));
    default: break;
    }
    return Kind > 4 ? FColor(FPlane(0.9f, 0.9f, 0.9f, 0.f)) : FColor(0, 0, 0, 0);
}

// pc (engine 0x1050eaa0): a section's triangles from the bound index buffer. the xbox replays a push buffer.
static void DrawSkelSection(FRenderInterface* RI, const FSkelMeshSection& Section, INT FirstIndex)
{
    RI->DrawPrimitive(PT_TriangleList, FirstIndex, Section.Unknown12, Section.Unknown4, Section.Unknown6);
}

// projectors over a section, on one bound pose
static void DrawSkelSectionProjectors(FActorRenderData* Data, AActor* ProjectorBase, TMemLink<FProjectorRenderInfo*>* Projectors, FRenderInterface* RI,
    UMaterial* Base, const FSkelMeshSection& Section, INT FirstIndex, DWORD PushFlags)
{
    const FLOAT TimeSeconds = Data->Actor->Level->TimeSeconds;
    RI->PushState(PushFlags);
    RI->SetZBias(1);
    RI->EnableLighting(0, 0, 0, nullptr, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
    for (INT i = 0; i < ProjectorBase->Projectors.Num(); i++)
    {
        FProjectorRenderInfo* Info = ProjectorBase->Projectors[i];
        if (ProjectorInfoExpired(Info, TimeSeconds))
        {
            if (--Info->ReferenceCount == 0)
                delete Info;
            ProjectorBase->Projectors.Remove(i);
            i--;
            continue;
        }
        Info->Unknown8 = TimeSeconds;
        RI->SetMaterial(Info->GetMaterial(Base), nullptr, nullptr, nullptr);
        DrawSkelSection(RI, Section, FirstIndex);
    }
    for (TMemLink<FProjectorRenderInfo*>* Link = Projectors; Link; Link = Link->Next)
    {
        FProjectorRenderInfo* Info = Link->Value;
        if (ProjectorInfoExpired(Info, TimeSeconds))
        {
            if (--Info->ReferenceCount == 0)
                delete Info;
            continue;
        }
        Info->Unknown8 = TimeSeconds;
        RI->SetMaterial(Info->GetMaterial(Base), nullptr, nullptr, nullptr);
        DrawSkelSection(RI, Section, FirstIndex);
    }
    RI->PopState(0);
}

void USkeletalMeshInstance::Render(FActorRenderData* Data, FLevelSceneNode* SceneNode, TMemLink<FDynamicLight*>* Lights, TMemLink<FProjectorRenderInfo*>* Projectors, FRenderInterface* RI)
{
    FPortZone PortZone(PZ_SkeletalActor, Mesh ? Mesh->GetFName().GetIndex() : 0, 0);
    USkeletalMesh* SkelMesh = static_cast<USkeletalMesh*>(Mesh);
    AActor* Owner = Data->Actor;
    if (!SkelMesh->LODModels.Num())
    {
        GLog->Logf(TEXT("No renderable data available for mesh [%s]"), SkelMesh->GetPathName());
        return;
    }
    UViewport* Viewport = SceneNode->Viewport;
    bDebugNormals = SceneNode && Viewport->Unknown134;
    const FMatrix LocalMeshToWorld = MeshToWorld();

    // the bounding sphere's size on screen picks the lod
    FRenderTarget* Target = SceneNode->GetLodSceneNode()->RenderTarget;
    const FLOAT HalfWidth = Target->GetWidth() * 0.5f;
    const FPlane View = TransformPlane(SceneNode->WorldToCamera, FPlane(Owner->Location.X, Owner->Location.Y, Owner->Location.Z, 1.f));
    const FPlane Clip = TransformPlane(SceneNode->CameraToScreen, View);
    FLOAT ScreenSize = (SceneNode->CameraToScreen.M[0][0] * Data->BoundingSphere.W + SceneNode->CameraToScreen.M[3][0] * View.W
        + SceneNode->CameraToScreen.M[2][0] * View.Z) * (1.f / Clip.W) * HalfWidth;
    if (ScreenSize < 0.f)
        ScreenSize = 1024.f;
    ScreenLODSize = ScreenSize;

    INT NewLOD = 0;
    if (ForcedLOD < 1 || ForcedLOD > SkelMesh->LODModels.Num())
    {
        const INT NumLODs = SkelMesh->LODModels.Num();
        if (NumLODs > 1)
        {
            INT PickedLOD = 0;
            // pc (engine 0x1050f1f0): by size alone, for each view of a split screen too
            while (PickedLOD < NumLODs && SkelMesh->LODModels[PickedLOD].UnknownC8 > ScreenSize)
                PickedLOD++;
            const FStaticLODModel& Current = SkelMesh->LODModels[CurrentLOD];
            if (CurrentLOD < PickedLOD && Current.UnknownC8 <= Current.UnknownCC + ScreenSize)
                PickedLOD = CurrentLOD;

            UBOOL bImpostor = 0;
            if (PickedLOD >= NumLODs)
            {
                if (SkelMesh->UnknownE4)
                    bImpostor = 1;
                else
                    PickedLOD = NumLODs - 1;
            }
            if (!bImpostor)
            {
                FLOAT DiffuseFade = 0.f;
                if (ScreenSize > SkelMesh->UnknownE0)
                    DiffuseFade = ScreenSize <= SkelMesh->UnknownDC ? (ScreenSize - SkelMesh->UnknownE0) / (SkelMesh->UnknownDC - SkelMesh->UnknownE0) : 1.f;
                FLOAT SpecularFade = 0.f;
                if (ScreenSize > SkelMesh->UnknownD8)
                    SpecularFade = ScreenSize <= SkelMesh->UnknownD4 ? (ScreenSize - SkelMesh->UnknownD8) / (SkelMesh->UnknownD4 - SkelMesh->UnknownD8) : 1.f;
                RI->SetLODDiffuseFade(DiffuseFade);
                RI->SetLODSpecularFade(SpecularFade);
            }
            if (!RI->IsShadowInterface())
                NewLOD = PickedLOD;
            if (bImpostor)
            {
                DrawImpostor(Data, SceneNode, RI, Lights);
                return;
            }
        }
    }
    else
        CurrentLOD = ForcedLOD - 1;

    INT LODRequest = 0;
    GetFrame(Owner, SceneNode, nullptr, 0, LODRequest, 0);
    // pc (engine 0x1050eaa0): UViewport::IsWire. the xbox's always returns 0.
    const UBOOL bWireframe = ViewportIsWire(Viewport) || Unknown6C[0] != 0;
    const UBOOL bDrawBones = Viewport->Unknown12C && SpaceBases.Num();
    // pc (engine 0x1050f3d8): drawn in the precache views too, which loads the skins. the xbox leaves them out.
    const UBOOL bDrawSkin = !Viewport->Unknown130;
    RI->SetTransform(TT_LocalToWorld, LocalMeshToWorld);

    INT NumLights = 0;
    FSphere LitSphere(FVector(0.f, 0.f, 0.f), 0.f);
    UFrameFX* FrameFX = Viewport->Actor->FrameFX;
    FStaticLODModel& LOD = SkelMesh->LODModels[CurrentLOD];
    const UBOOL bLightingOnly = Viewport->Actor->RendMap == 7;
    if (bDrawSkin && (LOD.Sections.Num() > 0 || LOD.Sections2.Num() > 0))
    {
        if (bWireframe)
        {
            RI->EnableLighting(1, 0, 0, nullptr, bLightingOnly, Data->BoundingSphere, 0);
            UEngine* Engine = Cast<UClient>(Viewport->GetOuter())->Engine;
            FColor Wire = Engine->C_AnimMesh;
            if (Cast<APawn>(Owner))
                Wire = Engine->C_Pawn;
            else if (Cast<ARagdoll>(Owner))
                Wire = Engine->C_Ragdoll;
            else if (Cast<AAnimProp>(Owner))
                Wire = Engine->C_AnimProp;
            if (Owner->bSelected && (Viewport->Actor->ShowFlags & 0x20000))
                RI->SetAmbientLight(FColor(0x4b, 0xff, 0x78, 0xff));
            else
                RI->SetAmbientLight(FColor(FPlane(Wire.R / 255.f, Wire.G / 255.f, Wire.B / 255.f, Wire.A / 255.f)));
        }
        else if (Owner->bSelected && (Viewport->Actor->ShowFlags & 0x20000))
        {
            RI->EnableLighting(1, 0, 0, nullptr, bLightingOnly, Data->BoundingSphere, 0);
            RI->SetAmbientLight(FColor(0x80, 0xff, 0x80, 0xff));
        }
        else
        {
            AActor* LitActor = Owner;
            if (Owner->bUseLightingFromBase && Owner->Base)
            {
                while (LitActor && LitActor->bUseLightingFromBase)
                    LitActor = LitActor->Base;
            }
            if (!LitActor->bUnlit && ViewportHasDynamicLights(Viewport))
            {
                LitSphere = Data->BoundingSphere;
                FColor Ambient(0, 0, 0, 1);
                RI->EnableLighting(1, 0, 1, nullptr, bLightingOnly, LitSphere, 0);
                for (TMemLink<FDynamicLight*>* Link = Lights; Link && NumLights < 4; Link = Link->Next)
                {
                    FDynamicLight* Light = Link->Value;
                    FPlane Saved;
                    UBOOL bRestore = 0;
                    if (Light->Actor->ShadowAmbient)
                        AddLightShadowAmbient(Light, Owner->Location, Ambient, Saved, bRestore);
                    if (!Light->Actor->bLightObstructed)
                    {
                        RI->SetLight(NumLights, Light, 1.f);
                        NumLights++;
                    }
                    if (bRestore)
                        Light->Color = Saved;
                }
                const FColor Base = Data->AmbientColor;
                const FColor Half(FPlane(Base.R / 255.f * 0.5f, Base.G / 255.f * 0.5f, Base.B / 255.f * 0.5f, Base.A / 255.f * 0.5f));
                Ambient.B = static_cast<BYTE>(Min<INT>(Ambient.B + Half.B, 255));
                Ambient.G = static_cast<BYTE>(Min<INT>(Ambient.G + Half.G, 255));
                Ambient.R = static_cast<BYTE>(Min<INT>(Ambient.R + Half.R, 255));
                Ambient.A = static_cast<BYTE>(Min<INT>(Ambient.A + Half.A, 255));
                RI->SetAmbientLight(Ambient);
            }
            else
                RI->EnableLighting(0, 0, 0, nullptr, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
        }
    }

    AActor* ProjectorBase = Owner->GetProjectorBase();
    const UBOOL bProjected = (ProjectorBase->Projectors.Num() || Projectors) && !ViewportIsWire(Viewport)
        && (Viewport->Actor->ShowFlags & 0x20000000);

    if (bDrawSkin)
    {
        if (LOD.Sections.Num() > 0)
        {
            SkinnedStream.Owner = this;
            SkinnedStream.bFromInstance = 1;
            FDynamicVertexBufferEntry* Buffer = GetDynamicVertexBuffer(&SkinnedStream);
            if (Buffer->Stream != &SkinnedStream)
                Buffer->Attach(&SkinnedStream);
            Buffer->Flags = 0x40;
            FVertexStream* Stream = Buffer;
            RI->SetVertexStreams(VS_FixedFunction, &Stream, 1);
            if (SkelMesh->Unknown120 > 1.f)
                RI->SetNPatchTesselation(SkelMesh->Unknown120);
            if (LOD.IndexBuffer.Revision < 1)
                LOD.IndexBuffer.Revision = 1;
            RI->SetIndexBuffer(&LOD.IndexBuffer, 0);

            const INT NumPasses = (FrameFX ? FrameFX->ActorShaderFX.Num() : 0) + 2;
            for (INT Pass = 0; Pass < NumPasses; Pass++)
            {
                UMaterial* FXMaterial = nullptr;
                if (Pass < 2)
                {
                    if (FrameFX && !FrameFX->DrawRegularWorld)
                        continue;
                }
                else
                    FXMaterial = FrameFX->ActorShaderFX[Pass - 2];

                // the sections lie one after another in the index buffer
                INT NextIndex = 0;
                for (INT s = 0; s < LOD.Sections.Num(); s++)
                {
                    const FSkelMeshSection& Section = LOD.Sections[s];
                    const INT FirstIndex = NextIndex;
                    NextIndex += Section.Unknown12 * 3;
                    if (!Section.Unknown12)
                        continue;
                    UMaterial* Skin = nullptr;
                    if (!FXMaterial)
                    {
                        Skin = GetMaterial(SkelMesh->MeshMaterials[Section.MaterialIndex].TextureIndex, Owner);
                        const UBOOL bSort = Skin && SortsNearView(Data, SceneNode, Skin);
                        if ((Pass == 0 && bSort) || (Pass == 1 && !bSort))
                            continue;
                        RI->SetMaterial(bWireframe ? GetSkelWireframeShader() : Skin, nullptr, nullptr, nullptr);
                    }
                    else
                        RI->SetMaterial(FXMaterial, nullptr, nullptr, nullptr);
                    DrawSkelSection(RI, Section, FirstIndex);
                    if (bProjected)
                        DrawSkelSectionProjectors(Data, ProjectorBase, Projectors, RI, Skin, Section, FirstIndex, 0x50000);
                }
            }
        }

        if (LOD.Sections2.Num())
        {
            if (bWireframe)
            {
                UEngine* Engine = Cast<UClient>(Viewport->GetOuter())->Engine;
                if (Owner->bSelected && (Viewport->Actor->ShowFlags & 0x20000))
                    RI->SetAmbientLight(FColor(0x4b, 0xff, 0x78, 0xff));
                else
                    RI->SetAmbientLight(FColor(FPlane(Engine->C_BrushWire.R / 255.f, Engine->C_BrushWire.G / 255.f, Engine->C_BrushWire.B / 255.f, Engine->C_BrushWire.A / 255.f)));
            }
            RI->SetIndexBuffer(&LOD.IndexBuffer2, 0);
            FVertexStream* Stream = &LOD.VertexStream;
            RI->SetVertexStreams(VS_FixedFunction, &Stream, 1);
            INT LastBone = INDEX_NONE;
            INT LastMaterial = INDEX_NONE;
            UMaterial* Skin = nullptr;
            for (INT s = 0; s < LOD.Sections2.Num(); s++)
            {
                const FSkelMeshSection& Section = LOD.Sections2[s];
                if (!Section.Unknown12)
                    continue;
                const INT Bone = Section.UnknownC;
                if (LastBone != Bone && Bone < SpaceBases.Num())
                {
                    LastBone = Bone;
                    RI->SetTransform(TT_LocalToWorld, (SkelMesh->RefBasesInverse[Bone] * SpaceBases[Bone]) * LocalMeshToWorld);
                }
                if ((!FrameFX || FrameFX->DrawRegularWorld) && Section.MaterialIndex != LastMaterial)
                {
                    LastMaterial = Section.MaterialIndex;
                    Skin = GetMaterial(SkelMesh->MeshMaterials[LastMaterial].TextureIndex, Owner);
                    RI->SetMaterial(bWireframe ? GetSkelWireframeShader() : Skin, nullptr, nullptr, nullptr);
                }
                DrawSkelSection(RI, Section, Section.Unknown2);
                if (FrameFX && FrameFX->ActorShaderFX.Num() > 0)
                {
                    LastMaterial = INDEX_NONE;
                    for (INT f = 0; f < FrameFX->ActorShaderFX.Num(); f++)
                    {
                        RI->SetMaterial(FrameFX->ActorShaderFX[f], nullptr, nullptr, nullptr);
                        DrawSkelSection(RI, Section, Section.Unknown2);
                    }
                }
                if (bProjected)
                {
                    LastMaterial = INDEX_NONE;
                    DrawSkelSectionProjectors(Data, ProjectorBase, Projectors, RI, Skin, Section, Section.Unknown2, 0x8000000e);
                }
            }
        }
    }

    RI->SetLODDiffuseFade(1.f);
    RI->SetLODSpecularFade(1.f);
    RI->SetTransform(TT_LocalToWorld, LocalMeshToWorld);

    if (bDrawBones)
    {
        FLineBatcher Lines(RI, 1);
        const FColor BoneColor = Owner->bSelected ? FColor(FPlane(0.3f, 1.2f, 0.3f, 0.f)) : FColor(FPlane(2.f, 2.f, 2.f, 0.f));
        for (INT i = 0; i < SpaceBases.Num(); i++)
        {
            const INT Parent = SkelMesh->RefSkeleton[i].ParentIndex;
            if (Parent >= 0)
                Lines.DrawLine(BoneOrigin(SpaceBases[i]), BoneOrigin(SpaceBases[Parent]), BoneColor);
        }
        if (SpaceBases.Num())
            Lines.DrawLine(FVector(0.f, 0.f, 0.f), BoneOrigin(SpaceBases[0]), FColor(0xf5, 0x00, 0xdc, 0x00));
        Lines.Flush(0);
        for (INT i = 0; i < SpaceBases.Num(); i++)
        {
            if (SkelMesh->RefSkeleton[i].ParentIndex < 0)
                continue;
            const FMatrix& Base = SpaceBases[i];
            const FVector Origin = BoneOrigin(Base);
            const auto Axis = [&](INT Row) { return FVector(Base.M[Row][0], Base.M[Row][1], Base.M[Row][2]).SafeNormal() * 7.f; };
            Lines.DrawLine(Origin, Origin + Axis(0), FColor(0, 0, 0xff, 0xff));
            Lines.DrawLine(Origin, Origin + Axis(1), FColor(0, 0xff, 0, 0xff));
            Lines.DrawLine(Origin, Origin + Axis(2), FColor(0xff, 0, 0, 0xff));
        }
        Lines.Flush(0);
    }

    if (Viewport->Unknown128)
    {
        if (KSkelModels.Num())
        {
            const INT First = Max(KSkelFirstBone, 0);
            const INT Last = Min(KSkelLastBone, KSkelJoints.Num() - 1);
            for (INT i = First; i <= Last; i++)
            {
                if (KSkelModels[i])
                    KDrawModelShape(KSkelModels[i]);
            }
        }
        if (SkelMesh->KarmaProps)
        {
            McdModel* Model = Owner->getKModel();
            if (!Model)
            {
                if (Viewport && Viewport->Actor)
                {
                    RI->SetTransform(TT_LocalToWorld, Owner->LocalToWorld());
                    SkelMesh->KarmaProps->DrawDebug(RI, Viewport->Actor->ShowFlags);
                }
            }
            else
                KDrawModelShape(Model);
        }
    }

    const INT RendMap = Viewport->Actor ? Viewport->Actor->RendMap : 0;
    if (bDebugNormals && DebugVerts.Num() && !(Viewport->Actor && (RendMap == 13 || RendMap == 14 || RendMap == 15 || RendMap == 34)))
    {
        if (!bDrawSkin && SkelMesh->LODModels.Num() && LOD.Unknown14 > 0)
        {
            // nothing else posed the vertices this frame, so do it for the normals
            TArray<FUntransformedVertex> Temp;
            Temp.AddZeroed(LOD.Unknown14);
            SkinVertices(Temp.GetData());
        }
        FLineBatcher Lines(RI, 1);
        RI->SetTransform(TT_LocalToWorld, LocalMeshToWorld);
        for (INT i = 0; i < DebugVerts.Num(); i++)
        {
            const FSkelDebugVertex& Vertex = DebugVerts[i];
            FVector Normal = Vertex.Normal;
            const FLOAT SizeSquared = Normal | Normal;
            if (SizeSquared >= 1e-8f)
                Normal = Normal * (3.35f / appSqrt(SizeSquared));
            Lines.DrawLine(Vertex.Position, Vertex.Position + Normal, SkelNormalColor(Vertex.Kind));
        }
        Lines.Flush(0);
    }

    if (Viewport->Unknown13C && NumLights > 0 && SkelMesh->RefSkeleton.Num() > 30 && Channels.Num() && Viewport->Canvas)
    {
        UCanvas* Canvas = Viewport->Canvas;
        const TCHAR* MeshName = SkelMesh->GetName();
        const TCHAR* ActorName = Owner->GetName();
        Canvas->CurY += 16.f;
        const auto Line = [&](FColor Color, const FString& Text)
        {
            Canvas->DrawColor = Color;
            Canvas->CurX = 4.f;
            Canvas->WrappedPrintf(Canvas->Font, 0, TEXT("%s"), *Text);
        };
        Line(FColor(0, 0xff, 0xff, 0xff), FString::Printf(TEXT(" Lighting - mesh:%s actor:%s sphereradius %f "), MeshName, ActorName, static_cast<DOUBLE>(LitSphere.W)));
        Canvas->CurY += 3.f;
        INT iLine = 0;
        for (TMemLink<FDynamicLight*>* Link = Lights; Link; Link = Link->Next, iLine++)
        {
            FDynamicLight* Light = Link->Value;
            if (!Light)
                continue;
            const FVector Center(LitSphere.X, LitSphere.Y, LitSphere.Z);
            const FLOAT Distance = appSqrt((Center - Light->Position) | (Center - Light->Position));
            if (!Light->Actor)
            {
                Line(FColor(0xff, 0xff, 0, 0xff), FString::Printf(TEXT("[%i]{S+}(Summed  ) Rad %4.4f Col %3.2f %3.2f %3.2f Alph %4.4f Dst %4.5f Ky %i"), iLine,
                    static_cast<DOUBLE>(Light->Radius), static_cast<DOUBLE>(Light->Color.X), static_cast<DOUBLE>(Light->Color.Y), static_cast<DOUBLE>(Light->Color.Z),
                    static_cast<DOUBLE>(Light->Alpha), static_cast<DOUBLE>(Distance), Light->Priority));
            }
            else
            {
                Line(FColor(0, 0xff, 0xff, 0xff), FString::Printf(TEXT("[%i]{%2i}(%8s) Rad %4.4f Col %3.2f %3.2f %3.2f Alph %4.4f Dst %4.5f Ky %i br %3.2f"), iLine,
                    static_cast<INT>(Light->Actor->LightEffect), Light->Actor->GetName(), static_cast<DOUBLE>(Light->Radius), static_cast<DOUBLE>(Light->Color.X),
                    static_cast<DOUBLE>(Light->Color.Y), static_cast<DOUBLE>(Light->Color.Z), static_cast<DOUBLE>(Light->Alpha), static_cast<DOUBLE>(Distance),
                    Light->Priority, static_cast<DOUBLE>(Light->Actor->LightBrightness)));
            }
        }
        const FColor Glow = Data->AmbientColor;
        Line(FColor(0xff, 0xff, 0, 0xff), FString::Printf(TEXT("    (AmbientGlow)              Col %3.2f %3.2f %3.2f"),
            static_cast<DOUBLE>(Glow.R / 255.f), static_cast<DOUBLE>(Glow.G / 255.f), static_cast<DOUBLE>(Glow.B / 255.f)));
    }

    if (!RI->IsShadowInterface())
        CurrentLOD = NewLOD;
}

UHardwareShader* UVisionModeSniper::GetActorShader(UViewport* Viewport, AActor* Actor, FLOAT Fade)
{
    // 0x0047ee3c and 0x0047ee38
    static AActor* TargetActor = nullptr;
    static FLOAT TargetTime = 0.f;

    if (!TargetedOrganicShader)
        return nullptr;
    APlayerController* PC = Viewport->Actor;
    if (!PC || !PC->Target || PC->Target != Actor || PC->TargetType == 0 || (PC->TargetType > 3 && PC->TargetType != 7))
        return nullptr;
    if (TargetActor != Actor)
    {
        TargetActor = Actor;
        TargetTime = 0.f;
    }
    UHardwareShader* Shader = TargetedOrganicShader;
    Shader->VSConstants[15].Value.Y = Min(TargetTime * 1.5f, 2.f);
    const FLOAT Scale = TargetTime * 200.f;
    Shader->VSConstants[18].Value.X = Scale - 15.f;
    Shader->VSConstants[18].Value.Y = Scale;

    const UBOOL bLocked = PC->TargetType == 7;
    const FLOAT FromR = bLocked ? 1.f : 0.3f;
    const FLOAT FromG = bLocked ? 0.3f : 1.f;
    // pc (engine 0x105617f0, GetSkelMeshShader): a locked target ends at full red; the xbox's ends at 0.7
    const FLOAT ToR = bLocked ? 1.f : 0.13f;
    const FLOAT ToG = bLocked ? 0.13f : 0.5f;
    FPlane Color(ToR, ToG, 0.05f, 0.f);
    if (TargetTime < 0.4f)
        Color = FPlane(TargetTime * FromR, FromG * TargetTime, 0.3f * TargetTime, 0.f);
    else if (TargetTime < 0.8f)
    {
        const FLOAT F = (TargetTime - 0.4f) / (0.8f - 0.4f);
        const FLOAT Inv = 1.f - F;
        Color = FPlane(FromR * Inv + ToR * F, FromG * Inv + ToG * F, 0.3f * Inv + 0.05f * F, 0.f);
    }
    Shader->PSConstants[1].Value = FPlane(Color.X, Color.Y, Color.Z, 1.f);
    TargetTime += GUnknown462114;
    return Shader;
}

// 0x001421bf
void FActorSceneNode::Render(FRenderInterface* RI)
{
    FMemMark Mark(GMem);
    RI->PushState(0x8000000e);
    APlayerController* Player = Viewport->Actor;
    RI->SetTransform(TT_WorldToCamera, Player->UseFixedVisibility ? Player->RenderWorldToCamera : WorldToCamera);
    RI->SetTransform(TT_CameraToScreen, CameraToScreen);

    FActorRenderData* Data = GetRenderData(RenderActor);
    RI->SetCullMode(static_cast<ECullMode>(Determinant * Data->Determinant < 0.f ? 1 : 0));

    TMemLink<FDynamicLight*>* Lighting = nullptr;
    TMemLink<FProjectorRenderInfo*>* ActorProjectors = nullptr;
    if (!RI->IsShadowInterface())
    {
        if (ViewportHasDynamicLights(Viewport))
        {
            FDynamicLight* Lights[128];
            INT NumLights = 0;
            const UBOOL bEnvFilter = static_cast<UClient*>(Viewport->GetOuter())->LightEnvFlag;
            for (INT i = 0; i < RenderActor->Leaves.Num(); i++)
            {
                const INT iList = Model->UnknownA4[RenderActor->Leaves[i]].Unknown4;
                if (iList == INDEX_NONE || NumLights >= 256)
                    continue;
                for (UObject** Entry = &Model->UnknownAC[iList]; *Entry; Entry++)
                {
                    AActor* LightActor = static_cast<AActor*>(*Entry);
                    FDynamicLight* Light = GetLightData(LightActor);
                    if (bEnvFilter && !(RenderActor->Mesh ? LightActor->bLightDynamicEnv : LightActor->bLightStaticEnv))
                        continue;
                    if (RenderActor->DrawType == 8 && RenderActor->bStatic && !RenderActor->bLightChanged && !Light->Dynamic && !Light->Changed)
                        continue;
                    if (Light->Actor->bSpecialLit != RenderActor->bSpecialLit)
                        continue;
                    if (LightActor->LightEffect != 0x13)
                    {
                        const FLOAT Reach = Light->Radius + Data->BoundingSphere.W;
                        if ((Light->Position - Data->BoundingSphere).SizeSquared() > Reach * Reach)
                            continue;
                    }
                    INT Found = 0;
                    while (Found < NumLights && Lights[Found] != Light)
                        Found++;
                    if (Found < NumLights)
                        continue;
                    Lights[NumLights++] = Light;
                    if (NumLights >= 128)
                        break;
                }
            }
            if (ExtraLights)
            {
                for (INT i = 0; i < ExtraLights->Num() && NumLights < 128; i++)
                    if (AActor* LightActor = (*ExtraLights)[i])
                        Lights[NumLights++] = GetLightData(LightActor);
            }
            Lighting = BuildActorLighting(this, Data, Data->BoundingSphere, Lights, NumLights);
        }

        if (RenderActor->bAcceptsProjectors)
        {
            for (INT i = 0; i < Level->Unknown1108.Num(); i++)
            {
                FProjectorRenderInfo* Info = static_cast<FProjectorRenderInfo*>(Level->Unknown1108[i]);
                UClient* Client = UTexture::__Client;
                const UBOOL bClientRefuses = !Client->Decals || !Client->Projectors || !Client->Engine->GRenDev->Unknown4C;
                const DOUBLE LevelTime = GUnknown462110;
                if ((Info->Expires != 0.0 && bClientRefuses)
                    || (Info->Expires != 0.0 && (static_cast<FLOAT>(Info->Expires) <= GUnknown462110
                        || (Info->Unknown8 != 0.0 && GUnknown462110 - static_cast<FLOAT>(Info->Unknown8) > 1.f))))
                {
                    if (--Info->ReferenceCount == 0)
                        delete Info;
                    Level->Unknown1108[i] = Level->Unknown1108.Last();
                    Level->Unknown1108.Remove(Level->Unknown1108.Num() - 1);
                    i--;
                    continue;
                }
                Info->Unknown8 = LevelTime;
                AProjector* Projector = Info->Projector;
                if (!Projector || !FilterProjector(Projector) || !(Projector->bProjectActor || !RenderActor->Mesh)
                    || !(Projector->bProjectStaticMesh || !RenderActor->StaticMesh) || Projector->IsActorExcluded(RenderActor))
                    continue;

                const FVector Center = Data->BoundingBox.GetCenter();
                const FVector Extent = (Data->BoundingBox.Max - Data->BoundingBox.Min) * 0.5f;
                UBOOL bOutside = 0;
                for (INT Plane = 0; Plane < 6 && !bOutside; Plane++)
                {
                    const FPlane& P = Info->FrustumPlanes[Plane];
                    const FLOAT Push = Abs(P.Z * Extent.Z) + Abs(P.Y * Extent.Y) + Abs(P.X * Extent.X);
                    bOutside = PlaneDot(P, Center) < 0.f - Push;
                }
                if (!bOutside)
                {
                    auto* Link = reinterpret_cast<TMemLink<FProjectorRenderInfo*>*>(GMem.PushBytes(sizeof(TMemLink<FProjectorRenderInfo*>), 16));
                    Link->Value = Info;
                    Link->Next = ActorProjectors;
                    ActorProjectors = Link;
                }
            }
        }
    }

    RenderActorToScene(Data, this, Lighting, ActorProjectors, RI);
    RI->PopState(0);
    Mark.Pop();
}

// ---------------------------------------------------------------------------------------------- attaching projectors

namespace
{
    UBOOL ProjectorInfoExpired(const FProjectorRenderInfo* Info, FLOAT Time)
    {
        UClient* Client = UTexture::__Client;
        const UBOOL bClientRefuses = !Client->Decals || !Client->Projectors || !Client->Engine->GRenDev->Unknown4C;
        return Info->Expires != 0.0 && (bClientRefuses || static_cast<FLOAT>(Info->Expires) <= Time
            || (Info->Unknown8 != 0.0 && Time - static_cast<FLOAT>(Info->Unknown8) > 1.f));
    }

    // drops the records whose projection has ended and marks the rest as still in use
    void PurgeProjectorRecords(TArray<FStaticMeshProjectorRenderInfo*>& Records, FLOAT Time)
    {
        for (INT i = 0; i < Records.Num(); i++)
        {
            FProjectorRenderInfo* Info = Records[i]->RenderInfo;
            if (ProjectorInfoExpired(Info, Time))
            {
                if (--Info->ReferenceCount == 0)
                    delete Info;
                delete Records[i];
                Records.Remove(i--);
            }
            else
            {
                Info->Unknown8 = Time;
            }
        }
    }

    // picks the base material a projection is modulated by
    void PickProjectorBaseMaterial(FStaticMeshProjectorRenderInfo* Record, UMaterial* Material)
    {
        UTexture* Texture = Cast<UTexture>(Material);
        UShader* Shader = Cast<UShader>(Material);
        UFinalBlend* Blend = Cast<UFinalBlend>(Material);
        if (Texture && (Texture->bMasked || Texture->bAlphaTexture))
        {
            Record->BaseMaterial = Material;
        }
        else if (Shader)
        {
            if (Shader->Opacity)
                Record->BaseMaterial = Material;
            Record->bTwoSided = Shader->TwoSided;
        }
        else if (Blend && Blend->FrameBufferBlending == 2)
        {
            Record->BaseMaterial = Material;
            Record->bTwoSided = Blend->TwoSided;
        }
    }

    FStaticMeshProjectorRenderInfo* NewProjectorRecord()
    {
        FStaticMeshProjectorRenderInfo* Record = new FStaticMeshProjectorRenderInfo;
        Record->RenderInfo = nullptr;
        Record->BaseMaterial = nullptr;
        Record->bTwoSided = 0;
        return Record;
    }

    // 0x000eb08f
    void AttachProjectorToActor(AActor* Actor, AProjector* Projector)
    {
        const FLOAT Time = Actor->Level->TimeSeconds;
        for (INT i = 0; i < Actor->Projectors.Num(); i++)
        {
            FProjectorRenderInfo* Info = Actor->Projectors[i];
            if (ProjectorInfoExpired(Info, Time))
            {
                if (--Info->ReferenceCount == 0)
                    delete Info;
                Actor->Projectors.Remove(i--);
            }
            else
            {
                Info->Unknown8 = Time;
            }
        }
        Projector->RenderInfo->ReferenceCount++;
        Actor->Projectors.AddUniqueItem(Projector->RenderInfo);
    }

    // clips and collects a static mesh's triangles for a projector. 0x28 bytes on the xbox.
    struct FStaticMeshProjectorBuilder
    {
        struct FVertex
        {
            FVector Position;
            FVector UVW;
            FLOAT   Attenuation;
            BYTE    OutCode;
        };

        // a vertex made by clipping. the xbox also records its two parents and the plane.
        typedef FVertex FClipped;

        TArray<FVertex>  Source;
        TArray<FClipped> Clipped;
        // what each output vertex comes from: -1 - source index, or a clipped index
        TArray<INT>      Refs;
        FProjectorRenderInfo* Info;
        FLOAT            Near;
        FLOAT            Far;

        // 0x00076ab3
        const FVertex& Get(INT Ref) const { return Ref < 0 ? Source[-1 - Ref] : Clipped[Ref]; }

        // 0x000764ca
        void SetOutCode(FVertex& V) const
        {
            V.OutCode = 0;
            if (V.UVW.X < -0.001f)
                V.OutCode |= 1;
            if (V.UVW.Z + 0.001f < V.UVW.X)
                V.OutCode |= 2;
            if (V.UVW.Y < -0.001f)
                V.OutCode |= 4;
            if (V.UVW.Z + 0.001f < V.UVW.Y)
                V.OutCode |= 8;
            if (V.UVW.Z < Near - 0.001f)
                V.OutCode |= 16;
            if (Far + 0.001f < V.UVW.Z)
                V.OutCode |= 32;
        }

        // 0x0007a0f0. the point between two vertices on a clip plane, as a new clipped vertex.
        INT Clip(INT RefA, INT RefB, BYTE Bit)
        {
            FPlane Plane(0.f, 0.f, 0.f, 0.f);
            switch (Bit)
            {
            case 1: Plane = FPlane(-1.f, 0.f, 0.f, 0.f); break;
            case 2: Plane = FPlane(1.f, 0.f, -1.f, 0.f); break;
            case 4: Plane = FPlane(0.f, -1.f, 0.f, 0.f); break;
            case 8: Plane = FPlane(0.f, 1.f, -1.f, 0.f); break;
            case 16: Plane = FPlane(0.f, 0.f, -1.f, -Near); break;
            case 32: Plane = FPlane(0.f, 0.f, 1.f, Far); break;
            }
            const FVertex A = Get(RefA);
            const FVertex B = Get(RefB);
            const FLOAT DistA = PlaneDot(Plane, A.UVW);
            const FLOAT T = -1.f / (PlaneDot(Plane, B.UVW) - DistA) * DistA;

            const INT Result = Clipped.Add();
            FVertex& V = Clipped[Result];
            V.Position = (B.Position - A.Position) * T + A.Position;
            V.UVW = (B.UVW - A.UVW) * T + A.UVW;
            V.Attenuation = (B.Attenuation - A.Attenuation) * T + A.Attenuation;
            SetOutCode(V);
            return Result;
        }

        // 0x0007aa7b. clips a triangle to the frustum and adds the fan that is left.
        void AddClippedTriangle(TArray<_WORD>& Indices, INT A, INT B, INT C)
        {
            if (Get(A).OutCode & Get(B).OutCode & Get(C).OutCode)
                return;

            INT Polys[2][16] = { { A, B, C } };
            INT Counts[2] = { 3, 0 };
            INT Current = 0;
            for (INT PlaneIndex = 0; PlaneIndex < 6; PlaneIndex++)
            {
                const BYTE Bit = static_cast<BYTE>(1 << PlaneIndex);
                const INT Next = 1 - Current;
                Counts[Next] = 0;
                INT Previous = Polys[Current][Counts[Current] - 1];
                for (INT i = 0; i < Counts[Current]; i++)
                {
                    const INT Vertex = Polys[Current][i];
                    const UBOOL bVertexOut = (Get(Vertex).OutCode & Bit) != 0;
                    const UBOOL bPreviousOut = (Get(Previous).OutCode & Bit) != 0;
                    if (!bVertexOut)
                    {
                        if (bPreviousOut)
                            Polys[Next][Counts[Next]++] = Clip(Previous, Vertex, Bit);
                        Polys[Next][Counts[Next]++] = Vertex;
                    }
                    else if (!bPreviousOut)
                    {
                        Polys[Next][Counts[Next]++] = Clip(Previous, Vertex, Bit);
                    }
                    Previous = Vertex;
                }
                Current = Next;
                if (!Counts[Current])
                    return;
            }

            const _WORD First = static_cast<_WORD>(Refs.AddUniqueItem(Polys[Current][0]));
            _WORD Last = static_cast<_WORD>(Refs.AddUniqueItem(Polys[Current][1]));
            for (INT i = 2; i < Counts[Current]; i++)
            {
                Indices.AddItem(First);
                Indices.AddItem(Last);
                Last = static_cast<_WORD>(Refs.AddUniqueItem(Polys[Current][i]));
                Indices.AddItem(Last);
            }
        }

        // 0x0007ad2d
        void Build(AActor* Actor, FProjectorRenderInfo* InInfo)
        {
            Info = InInfo;
            AProjector* Projector = Info->Projector;
            FActorRenderData* Data = GetRenderData(Actor);
            UStaticMesh* Mesh = Actor->StaticMesh;
            const FVector Direction = Projector->Rotation.Vector();
            const FLOAT InvTrace = 1.f / Projector->MaxTraceDistance;
            const UMaterial* ProjTexture = static_cast<UMaterial*>(Info->Material);

            // tan of half the fov
            const FLOAT Tangent = tanf(Projector->FOV * 0.008726646f);
            Near = const_cast<UMaterial*>(ProjTexture)->MaterialUSize() * Projector->DrawScale * 0.5f / Tangent;
            Far = Projector->MaxTraceDistance + Near;

            const INT NumVertices = Mesh->VertexStream.Vertices.Num();
            Source.AddZeroed(NumVertices);
            for (INT i = 0; i < NumVertices; i++)
            {
                FVertex& V = Source[i];
                V.Position = Data->LocalToWorld.TransformFVector(Mesh->VertexStream.Vertices[i].Position);
                V.UVW = Info->Matrix.TransformFVector(V.Position);
                SetOutCode(V);
                V.Attenuation = 1.f;
                if (Info->Flags & 4)
                {
                    const FLOAT Along = (V.Position - Projector->Location) | Direction;
                    V.Attenuation = Clamp(1.f - Along * Along * InvTrace * InvTrace, 0.f, 1.f);
                }
            }

            for (INT iSection = 0; iSection < Mesh->Sections.Num(); iSection++)
            {
                const FStaticMeshSection& Section = Mesh->Sections[iSection];
                FStaticMeshProjectorRenderInfo* Record = NewProjectorRecord();
                for (INT Tri = 0; Tri < Section.NumPrimitives; Tri++)
                {
                    const _WORD* Index = &Mesh->IndexBuffer.Indices[Section.FirstIndex + Tri * 3];
                    INT A = Index[0];
                    const INT B = Index[1];
                    INT C = Index[2];
                    const FVertex& VA = Source[A];
                    const FVertex& VB = Source[B];
                    const FVertex& VC = Source[C];
                    if ((VA.OutCode & VB.OutCode & VC.OutCode) || VA.Attenuation + VB.Attenuation + VC.Attenuation == 0.f)
                        continue;
                    if (Data->Determinant < 0.f)
                    {
                        const INT Swap = A;
                        A = C;
                        C = Swap;
                    }
                    if (!Projector->bClipStaticMesh || !(VA.OutCode | VB.OutCode | VC.OutCode))
                    {
                        Record->Indices.AddItem(static_cast<_WORD>(Refs.AddUniqueItem(-1 - A)));
                        Record->Indices.AddItem(static_cast<_WORD>(Refs.AddUniqueItem(-1 - B)));
                        Record->Indices.AddItem(static_cast<_WORD>(Refs.AddUniqueItem(-1 - C)));
                    }
                    else
                    {
                        AddClippedTriangle(Record->Indices, -1 - A, -1 - B, -1 - C);
                    }
                }

                if (!Record->Indices.Num())
                {
                    delete Record;
                    continue;
                }

                Record->Vertices.AddZeroed(Refs.Num());
                for (INT i = 0; i < Refs.Num(); i++)
                {
                    const FVertex& V = Get(Refs[i]);
                    Record->Vertices[i].Position = V.Position;
                    Record->Vertices[i].Attenuation = V.Attenuation;
                }

                UMaterial* Material = Actor->GetSkin(iSection);
                if (!Material)
                    Material = Mesh->Materials[iSection].Material;
                if (!Material)
                    Material = static_cast<UMaterial*>(UMaterial::StaticClass()->GetDefaultObject())->DefaultMaterial;
                if (Info->MaterialBlending == 0)
                    PickProjectorBaseMaterial(Record, Material);
                else
                    Record->BaseMaterial = Material;

                if (Record->BaseMaterial)
                {
                    Record->BaseUVs.AddZeroed(Refs.Num());
                    for (INT i = 0; i < Refs.Num(); i++)
                    {
                        // vertices made by clipping keep a zero uv
                        if (Mesh->UVStreams.Num() && Refs[i] < 0)
                        {
                            const FStaticMeshUV& UV = Mesh->UVStreams[0].UVs[-1 - Refs[i]];
                            Record->BaseUVs[i].U = UV.U;
                            Record->BaseUVs[i].V = UV.V;
                        }
                    }
                }

                Info->ReferenceCount++;
                Record->RenderInfo = Info;
                Actor->StaticMeshProjectors.AddUniqueItem(Record);
                Refs.Empty();
            }
        }
    };
}

// 0x001819b7. nodes the box touches and whose normal faces against Normal.
void UModel::ConvexVolumeNodes(INT iNode, const FVector& Center, const FVector& Extent, const FVector& Normal, TArray<INT>& Result)
{
    while (iNode != INDEX_NONE)
    {
        const FBspNode& Node = Nodes[iNode];
        const FLOAT Push = Abs(Extent.Z * Node.Plane.Z) + Abs(Node.Plane.Y * Extent.Y) + Abs(Node.Plane.X * Extent.X);
        const FLOAT Dist = PlaneDot(Node.Plane, Center);
        if (Dist > Push)
        {
            iNode = Node.iChild[1];
            continue;
        }
        if (0.f - Push <= Dist)
        {
            for (INT iCoplanar = iNode; iCoplanar != INDEX_NONE; iCoplanar = Nodes[iCoplanar].iPlane)
            {
                const FBspNode& Coplanar = Nodes[iCoplanar];
                if (Normal.Z * Coplanar.Plane.Z + Normal.Y * Coplanar.Plane.Y + Normal.X * Coplanar.Plane.X < -0.0001f)
                    Result.AddItem(iCoplanar);
            }
            ConvexVolumeNodes(Node.iChild[1], Center, Extent, Normal, Result);
        }
        iNode = Node.iChild[0];
    }
}

// 0x00181b3c. the nodes inside a convex volume that face against Normal.
INT UModel::ConvexVolumeMultiCheck(const FBox& Box, const FPlane* Planes, INT NumPlanes, const FVector& Normal, TArray<INT>& Result)
{
    Result.Empty();
    if (!Nodes.Num())
        return 0;

    const FVector Extent = (Box.Max - Box.Min) * 0.5f * 1.1f;
    ConvexVolumeNodes(0, Box.GetCenter(), Extent, Normal, Result);
    for (INT i = 0; i < Result.Num(); i++)
    {
        const FBspNode& Node = Nodes[Result[i]];
        if (Surfs[Node.iSurf].PolyFlags & 1)
            continue;
        UBOOL bOutside = 0;
        for (INT Plane = 0; Plane < NumPlanes && !bOutside; Plane++)
        {
            bOutside = 1;
            for (INT Vertex = 0; Vertex < Node.NumVertices && bOutside; Vertex++)
                bOutside = PlaneDot(Planes[Plane], Points[Verts[Node.iVertPool + Vertex].pVertex]) <= 0.f;
        }
        if (bOutside)
            Result.Remove(i--);
    }
    return Result.Num();
}

// 0x000ad53f. projects onto one node's polygon, clipped to the frustum when Planes is given.
void UModel::AttachProjector(INT iNode, FProjectorRenderInfo* Info, const FPlane* Planes)
{
    FBspNode& Node = Nodes[iNode];
    FBspSurf& Surf = Surfs[Node.iSurf];
    AProjector* Projector = Info->Projector;
    const FVector Direction = Projector->Rotation.Vector();
    const FLOAT InvTrace = 1.f / Projector->MaxTraceDistance;
    PurgeProjectorRecords(Node.Projectors, Projector->Level->TimeSeconds);

    FStaticMeshProjectorRenderInfo* Record = NewProjectorRecord();
    for (INT i = 0; i < Node.NumVertices; i++)
    {
        const INT iVertex = Record->Vertices.Add();
        FStaticProjectorVertex& Vertex = Record->Vertices[iVertex];
        Vertex.Position = Points[Verts[Node.iVertPool + Node.NumVertices - 1 - i].pVertex];

        FLOAT Facing = 1.f;
        // both builds negate the direction and sum z, then y, then x
        if (!(Info->Flags & 16))
            Facing = Max(Node.Plane.Z * (0.f - Direction.Z) + Node.Plane.Y * (0.f - Direction.Y) + Node.Plane.X * (0.f - Direction.X), 0.f);
        FLOAT Fade = 1.f;
        if (Info->Flags & 4)
            Fade = Clamp(1.f - ((Vertex.Position - Projector->Location) | Direction) * InvTrace, 0.f, 1.f);
        Vertex.Attenuation = Fade * Facing;
    }

    if (Info->MaterialBlending == 0)
        PickProjectorBaseMaterial(Record, Surf.Material);
    else
        Record->BaseMaterial = Surf.Material;

    if (Record->BaseMaterial)
    {
        // both builds scale the axes by the material's size first, then sum z, then y, then x
        const FVector Base = Points[Surf.pBase];
        const FVector AxisU = Vectors[Surf.vTextureU] / static_cast<FLOAT>(static_cast<UMaterial*>(Record->BaseMaterial)->MaterialUSize());
        const FVector AxisV = Vectors[Surf.vTextureV] / static_cast<FLOAT>(static_cast<UMaterial*>(Record->BaseMaterial)->MaterialVSize());
        Record->BaseUVs.AddZeroed(Record->Vertices.Num());
        for (INT i = 0; i < Record->Vertices.Num(); i++)
        {
            const FVector Offset = Record->Vertices[i].Position - Base;
            Record->BaseUVs[i].U = Offset.Z * AxisU.Z + Offset.Y * AxisU.Y + Offset.X * AxisU.X;
            Record->BaseUVs[i].V = Offset.Z * AxisV.Z + Offset.Y * AxisV.Y + Offset.X * AxisV.X;
        }
    }

    if (Planes)
    {
        for (INT iPlane = 0; iPlane < 6; iPlane++)
        {
            TArray<FLOAT> Dists;
            Dists.AddZeroed(Record->Vertices.Num());
            // both builds sum z, then y, then x here
            const FPlane& Plane = Planes[iPlane];
            for (INT i = 0; i < Record->Vertices.Num(); i++)
            {
                const FVector& P = Record->Vertices[i].Position;
                Dists[i] = Plane.Z * P.Z + Plane.Y * P.Y + Plane.X * P.X - Plane.W;
            }

            for (INT i = 0; i < Record->Vertices.Num(); i++)
            {
                const INT iPrevious = i ? i - 1 : Record->Vertices.Num() - 1;
                const FLOAT DistPrevious = Dists[iPrevious];
                const FLOAT DistCurrent = Dists[i];
                if (DistPrevious * DistCurrent >= 0.f)
                    continue;

                const FLOAT T = 0.f - DistPrevious / (DistCurrent - DistPrevious);
                const FStaticProjectorVertex Previous = Record->Vertices[iPrevious];
                const FStaticProjectorVertex Current = Record->Vertices[i];
                Record->Vertices.InsertZeroed(i);
                Record->Vertices[i].Position = (Current.Position - Previous.Position) * T + Previous.Position;
                Record->Vertices[i].Attenuation = (Current.Attenuation - Previous.Attenuation) * T + Previous.Attenuation;
                if (Record->BaseMaterial)
                {
                    // as on the xbox: this lerps from the zeroed new slot, so clipped uvs are wrong there too
                    Record->BaseUVs.InsertZeroed(i);
                    const FProjectorBaseUV UVPrevious = Record->BaseUVs[iPrevious];
                    Record->BaseUVs[i].U = (0.f - UVPrevious.U) * T;
                    Record->BaseUVs[i].V = (0.f - UVPrevious.V) * T;
                }
                Dists.InsertZeroed(i);
                Dists[i] = 0.f;
                i++;
            }

            INT Write = 0;
            for (INT i = 0; i < Dists.Num(); i++)
            {
                if (Dists[i] >= 0.f)
                {
                    Write++;
                }
                else
                {
                    // the xbox leaves the uvs as they are
                    Record->Vertices.Remove(Write);
                }
            }
        }
    }

    if (Record->Vertices.Num() < 1)
    {
        delete Record;
        return;
    }
    Info->ReferenceCount++;
    Record->RenderInfo = Info;
    Node.Projectors.AddItem(Record);
}

// 0x0006f0f1. projects onto a rectangle of the sector's quads.
void UTerrainSector::AttachProjector(AProjector* Projector, FProjectorRenderInfo* Info, INT MinX, INT MinY, INT MaxX, INT MaxY)
{
    // 0x0006ce56
    if (this->Info->JustLoaded)
    {
        this->Info->Update(0.f);
        this->Info->JustLoaded = 0;
    }
    PurgeProjectorRecords(Projectors, Projector->Level->TimeSeconds);

    ATerrainInfo* Terrain = this->Info;
    FStaticMeshProjectorRenderInfo* Record = NewProjectorRecord();
    const FVector Direction = Info->Projector->Rotation.Vector();
    const FLOAT InvTrace = 1.f / Info->Projector->MaxTraceDistance;

    for (INT Y = MinY; Y <= MaxY + 1; Y++)
    {
        for (INT X = MinX; X <= MaxX + 1; X++)
        {
            const INT iVertex = Record->Vertices.Add();
            FStaticProjectorVertex& Vertex = Record->Vertices[iVertex];
            Vertex.Position = Terrain->GetVertexFromStreamData(Unknown60 + X, Unknown64 + Y)->Position;
            Vertex.Attenuation = 1.f;
            if (Info->Flags & 4)
            {
                const FLOAT Along = (Vertex.Position - Info->Projector->Location) | Direction;
                Vertex.Attenuation = Clamp(1.f - Along * Along * InvTrace * InvTrace, 0.f, 1.f);
            }
        }
    }

    const auto OutCode = [&](const FVector& P)
    {
        DWORD Code = 0;
        for (INT i = 0; i < 6; i++)
            if (PlaneDot(Projector->FrustumPlanes[i], P) <= 0.f)
                Code |= 1u << i;
        return Code;
    };
    const INT Stride = MaxX - MinX + 2;
    const auto Index = [&](INT X, INT Y) { return static_cast<_WORD>(Stride * (Y - MinY) - MinX + X); };
    const auto AddTriangle = [&](DWORD CodeA, DWORD CodeB, DWORD CodeC, _WORD A, _WORD B, _WORD C)
    {
        if (CodeA & CodeB & CodeC)
            return;
        Record->Indices.AddItem(A);
        Record->Indices.AddItem(Terrain->Inverted ? C : B);
        Record->Indices.AddItem(Terrain->Inverted ? B : C);
    };

    for (INT Y = MinY; Y <= MaxY; Y++)
    {
        for (INT X = MinX; X <= MaxX; X++)
        {
            const INT GlobalX = X + Unknown60;
            const INT GlobalY = Y + Unknown64;
            if (!Terrain->GetQuadVisibilityBitmap(GlobalX, GlobalY))
                continue;
            const DWORD A = OutCode(Terrain->GetVertexFromStreamData(GlobalX, GlobalY)->Position);
            const DWORD B = OutCode(Terrain->GetVertexFromStreamData(GlobalX + 1, GlobalY)->Position);
            const DWORD C = OutCode(Terrain->GetVertexFromStreamData(GlobalX + 1, GlobalY + 1)->Position);
            const DWORD D = OutCode(Terrain->GetVertexFromStreamData(GlobalX, GlobalY + 1)->Position);
            if (Terrain->GetEdgeTurnBitmap(GlobalX, GlobalY))
            {
                AddTriangle(A, D, B, Index(X, Y), Index(X, Y + 1), Index(X + 1, Y));
                AddTriangle(D, C, B, Index(X, Y + 1), Index(X + 1, Y + 1), Index(X + 1, Y));
            }
            else
            {
                AddTriangle(A, D, C, Index(X, Y), Index(X, Y + 1), Index(X + 1, Y + 1));
                AddTriangle(A, C, B, Index(X, Y), Index(X + 1, Y + 1), Index(X + 1, Y));
            }
        }
    }

    if (!Record->Indices.Num())
    {
        delete Record;
        return;
    }
    Record->BaseMaterial = nullptr;
    Record->bTwoSided = 0;
    Info->ReferenceCount++;
    Record->RenderInfo = Info;
    Projectors.AddItem(Record);
}

// 0x00077a92
void AProjector::CalcMatrix()
{
    if (!GetProjTexture())
        return;

    const FCoords Axes = GMath.UnitCoords / Rotation;
    const FVector Forward = Axes.XAxis;
    const FVector Up = Axes.ZAxis;
    const FVector Left = FVector(0.f, 0.f, 0.f) - Axes.YAxis;
    const FVector Back = FVector(0.f, 0.f, 0.f) - Forward;
    const FVector Down = FVector(0.f, 0.f, 0.f) - Up;
    const FVector Right = Axes.YAxis;

    const FLOAT SizeU = GetProjTexture()->MaterialUSize() * DrawScale;
    const FLOAT SizeV = GetProjTexture()->MaterialVSize() * DrawScale;
    const FLOAT Radius = appSqrt(SizeV * SizeV * 0.25f + SizeU * SizeU * 0.25f);

    const FVector CornerDirs[4] = { Up + Left, Up - Left, Down - Left, Down + Left };
    for (INT i = 0; i < 4; i++)
    {
        // a rotating projector keeps the longer unnormalized diagonals
        const FVector Dir = Physics == 5 ? CornerDirs[i] : CornerDirs[i].SafeNormal();
        FrustumVertices[i] = Location + Dir * Radius;
    }

    FrustumPlanes[0] = FPlane(Forward, Location | Forward);
    if (FOV == 0)
    {
        for (INT i = 0; i < 4; i++)
        {
            const FVector Normal = FVector(0.f, 0.f, 0.f) - CornerDirs[i].SafeNormal();
            FrustumPlanes[i + 1] = FPlane(Normal, FrustumVertices[i] | Normal);
        }

        FCoords Projection;
        Projection.Origin = Left * 0.5f * SizeU + Location + Up * 0.5f * SizeV;
        Projection.XAxis = Right * (1.f / SizeU);
        Projection.YAxis = Down * (1.f / SizeV);
        Projection.ZAxis = Forward;
        Matrix = Projection.Matrix();
        for (INT i = 0; i < 4; i++)
            FrustumVertices[i + 4] = FrustumVertices[i] + Forward * static_cast<FLOAT>(MaxTraceDistance);
    }
    else
    {
        const DOUBLE HalfAngle = FOV * 0.008726646192371845;
        const FLOAT Tangent = static_cast<FLOAT>(tan(HalfAngle));
        const FLOAT Cosine = static_cast<FLOAT>(cos(HalfAngle));
        const FVector Apex = Location - Forward * static_cast<FLOAT>(SizeU * 0.5 / Tangent);
        FrustumPlanes[1] = PlaneFromPoints(Apex, FrustumVertices[1], FrustumVertices[0]);
        FrustumPlanes[2] = PlaneFromPoints(Apex, FrustumVertices[2], FrustumVertices[1]);
        FrustumPlanes[3] = PlaneFromPoints(Apex, FrustumVertices[3], FrustumVertices[2]);
        FrustumPlanes[4] = PlaneFromPoints(Apex, FrustumVertices[0], FrustumVertices[3]);

        FCoords View;
        View.Origin = Apex;
        View.XAxis = Right;
        View.YAxis = Down;
        View.ZAxis = Forward;

        FMatrix Projection;
        memset(&Projection, 0, sizeof(Projection));
        Projection.M[0][0] = 0.5f / Tangent;
        Projection.M[1][1] = 0.5f / Tangent;
        Projection.M[2][0] = 0.5f;
        Projection.M[2][1] = 0.5f;
        Projection.M[2][2] = 1.f;
        Projection.M[3][3] = 1.f;
        Matrix = View.Matrix() * Projection;

        const FLOAT Reach = 1.f / Cosine;
        for (INT i = 0; i < 4; i++)
            FrustumVertices[i + 4] = FrustumVertices[i] + (FrustumVertices[i] - Apex).SafeNormal() * Reach * static_cast<FLOAT>(MaxTraceDistance);
    }

    FrustumPlanes[5] = FPlane(Back, FrustumVertices[7] | Back);

    if (bGradient && GradientTexture)
    {
        const INT Height = GradientTexture->VSize;
        FCoords Gradient;
        Gradient.Origin = Location - Forward * static_cast<FLOAT>(MaxTraceDistance / Height);
        Gradient.XAxis = FVector(0.f, 0.f, 0.f);
        Gradient.YAxis = Forward * (1.f / (static_cast<FLOAT>(MaxTraceDistance * Height) / static_cast<FLOAT>(Height - 2)));
        Gradient.ZAxis = FVector(0.f, 0.f, 0.f);
        GradientMatrix = Gradient.Matrix();
    }

    Box = FBox(nullptr, 0);
    for (INT i = 0; i < 8; i++)
        Box += FrustumVertices[i];

    if (RenderInfo)
    {
        RenderInfo->Matrix = Matrix;
        RenderInfo->InverseMatrix = Matrix.Inverse();
    }
}

// 0x0007bc4e
void AProjector::UpdateAttachment()
{
    if (bDynamicAttach)
    {
        CalcMatrix();
        // port: attaching was refused while projectors are off; the xbox lists the null all the same
        if (!RenderInfo)
            return;
        RenderInfo->Init(this, 0.0);
        XLevel->Unknown1108.AddUniqueItem(RenderInfo);
        return;
    }
    Detach(1);
    Attach();
}

// 0x0007b7be
void AProjector::Attach()
{
    UClient* Client = UTexture::__Client;
    if (Client && !(Client->Projectors && Client->Engine->GRenDev->Unknown4C))
        return;
    if (!GetProjTexture() || Level->NetMode == 1)
        return;

    CalcMatrix();
    RenderInfo = new FProjectorRenderInfo(this, 0.0);
    RenderInfo->ReferenceCount++;

    if (bDynamicAttach)
    {
        RenderInfo->ReferenceCount++;
        XLevel->Unknown1108.AddUniqueItem(RenderInfo);
        return;
    }

    if (bProjectTerrain)
    {
        AZoneInfo* Zone = Region.Zone;
        for (INT i = 0; i < Zone->Terrains.Num(); i++)
        {
            ATerrainInfo* Terrain = Zone->Terrains[i];
            const FBox Local = Box.TransformBy(FCoords(Terrain->ToHeightmap[0], Terrain->ToHeightmap[1], Terrain->ToHeightmap[2], Terrain->ToHeightmap[3]));
            // pc (engine 0x104a0de0): all four are rounded down
            const INT BoxMinX = appFloor(Local.Min.X);
            const INT BoxMaxX = appFloor(Local.Max.X);
            const INT BoxMinY = appFloor(Local.Min.Y);
            const INT BoxMaxY = appFloor(Local.Max.Y);
            const INT Size = Terrain->TerrainSectorSize;
            for (INT SectorY = BoxMinY / Size; SectorY <= BoxMaxY / Size; SectorY++)
            {
                if (SectorY < 0 || SectorY >= Terrain->SectorsY)
                    continue;
                for (INT SectorX = BoxMinX / Size; SectorX <= BoxMaxX / Size; SectorX++)
                {
                    if (SectorX < 0 || SectorX >= Terrain->SectorsX)
                        continue;
                    UTerrainSector* Sector = Terrain->Sectors[Terrain->SectorsX * SectorY + SectorX];
                    if (!Box.Intersect(Sector->BoundingBox))
                        continue;
                    const INT QuadsX = Sector->Unknown58 - 1;
                    const INT QuadsY = Sector->Unknown5C - 1;
                    Sector->AttachProjector(this, RenderInfo,
                        Clamp(BoxMinX - Size * SectorX, 0, QuadsX), Clamp(BoxMinY - Size * SectorY, 0, QuadsY),
                        Clamp(BoxMaxX - Size * SectorX, 0, QuadsX), Clamp(BoxMaxY - Size * SectorY, 0, QuadsY));
                }
            }
        }
    }

    if (bProjectBSP)
    {
        TArray<INT> Nodes;
        XLevel->Model->ConvexVolumeMultiCheck(Box, FrustumPlanes, 6, Rotation.Vector(), Nodes);
        for (INT i = 0; i < Nodes.Num(); i++)
            XLevel->Model->AttachProjector(Nodes[i], RenderInfo, bClipBSP ? FrustumPlanes : nullptr);
    }

    if ((bProjectStaticMesh || bProjectActor) && XLevel->Hash)
    {
        FMemMark Mark(GSceneMem);
        for (FCheckResult* Link = XLevel->Hash->ActorEncroachmentCheck(GSceneMem, this, Location, Rotation, 0x8000, 0); Link; Link = Link->GetNext())
        {
            AActor* Actor = Link->Actor;
            if (!Actor->bAcceptsProjectors || (ProjectTag != NAME_None && Actor->Tag != ProjectTag) || IsActorExcluded(Actor))
                continue;
            if (bProjectStaticMesh && Actor->StaticMesh)
            {
                if (Actor->bStatic)
                {
                    FStaticMeshProjectorBuilder Builder;
                    Builder.Build(Actor, RenderInfo);
                }
                else
                {
                    AttachProjectorToActor(Actor, this);
                }
            }
            else if (bProjectActor && !Actor->StaticMesh)
            {
                AttachProjectorToActor(Actor, this);
            }
        }
        Mark.Pop();
    }
}

// 0x0012e48e
void AActor::RenderEditorSelected(FLevelSceneNode* SceneNode, FRenderInterface* RI, FActorRenderData* Data)
{
    FLineBatcher Lines(RI, 1);
    UEngine* Engine = static_cast<UClient*>(SceneNode->Viewport->GetOuter())->Engine;
    const FColor Color = Engine->C_ActorArrow;
    if (bDirectional)
    {
        RI->SetTransform(TT_LocalToWorld, FMatrix::Identity);
        Lines.DrawDirectionalArrow(Location, Rotation, Color, DrawScale);
    }
    RI->SetTransform(TT_LocalToWorld, FMatrix::Identity);
    if (StaticMesh && IsAMover())
        Lines.DrawBox(Data->BoundingBox, Color);
    if (AmbientSound)
        // -1 sides: as many as its size on screen calls for
        Lines.DrawSphere(Location, Color, AmbientSound->GetRadius(), -1);
    if ((SceneNode->Viewport->Actor->ShowFlags & 0x10000) && Event != NAME_None && !bHiddenEd && !bHiddenEdGroup)
    {
        for (INT i = 0; i < XLevel->Actors.Num(); i++)
        {
            AActor* Other = XLevel->Actors[i];
            if (Other && Other->Tag == Event)
                Lines.DrawLine(Location, Other->Location, Color);
        }
    }
}

// 0x0012fea5
void AActor::RenderEditorInfo(FLevelSceneNode* SceneNode, FRenderInterface* RI, FActorRenderData* Data)
{
    if (bSelected)
        RenderEditorSelected(SceneNode, RI, Data);

    UViewport* Viewport = SceneNode->Viewport;
    if (DrawType == 11 && AntiPortal && !(Viewport->Actor->ShowFlags & 0x800))
    {
        FLineBatcher Lines(RI, 0);
        const FColor Color = bSelected ? FColor(0xff, 0x80, 0x00, 0xff) : FColor(0x80, 0x40, 0x00, 0xff);
        RI->SetTransform(TT_LocalToWorld, Data->LocalToWorld);
        for (INT i = 0; i < AntiPortal->Faces.Num(); i++)
        {
            UConvexVolume::FFace& Face = AntiPortal->Faces[i];
            for (INT j = 0; j < Face.Vertices.Num(); j++)
                Lines.DrawLine(Face.Vertices[j], Face.Vertices[(j + 1) % Face.Vertices.Num()], Color);
        }
    }

    if ((Viewport->Actor->ShowFlags & 0x4000000) && DrawType == 1)
    {
        FCanvasUtil Util(&Viewport->RenderTarget, Viewport->RI);
        const FLOAT Size = (FLOAT)Texture->MaterialUSize();
        const FVector Top(Location.X + Size * DrawScale3D.X * DrawScale * 0.5f,
            Location.Y + Size * DrawScale3D.Y * DrawScale * -0.5f,
            Location.Z + Size * DrawScale3D.Z * DrawScale * 0.5f);
        const FPlane Screen = SceneNode->Project(Top);
        const FVector Label = Util.ScreenToCanvas.TransformFVector(FVector(Screen.X, Screen.Y, Screen.Z));

        UCanvas* Canvas = Viewport->Canvas;
        INT XL = 0, YL = 0;
        Canvas->WrappedStrLenf(Canvas->SmallFont, XL, YL, TEXT("M"));
        Canvas->DrawColor = bSelected ? FColor(0x80, 0xe6, 0x80, 0xff) : FColor(0xff, 0xff, 0xff, 0xff);

        Canvas->SetClip((INT)Label.X, (INT)Label.Y, (INT)((FLOAT)Viewport->SizeX - Label.X), (INT)((FLOAT)Viewport->SizeY - Label.Y));
        Canvas->WrappedPrintf(Canvas->SmallFont, 0, GetName());
        Canvas->SetClip((INT)Label.X, (INT)((FLOAT)YL + Label.Y), (INT)((FLOAT)Viewport->SizeX - Label.X), (INT)((FLOAT)Viewport->SizeY - Label.Y));
        Canvas->WrappedPrintf(Canvas->SmallFont, 0, *FString::Printf(TEXT("E:%s"), *Event));
        Canvas->SetClip((INT)Label.X, (INT)((FLOAT)YL * 2.f + Label.Y), (INT)((FLOAT)Viewport->SizeX - Label.X), (INT)((FLOAT)Viewport->SizeY - Label.Y));
        Canvas->WrappedPrintf(Canvas->SmallFont, 0, *FString::Printf(TEXT("T:%s"), *Tag));
    }

    if (Viewport->Actor->ShowFlags & 0x20)
    {
        static UTexture* ActorIcon = Cast<UTexture>(UObject::StaticFindObject(UTexture::StaticClass(), ANY_PACKAGE, TEXT("Engine.S_Actor")));
        FCanvasUtil Util(&Viewport->RenderTarget, Viewport->RI);
        const FPlane Screen = SceneNode->Project(Location);
        const FVector Pos = Util.ScreenToCanvas.TransformFVector(FVector(Screen.X, Screen.Y, Screen.Z));
        const FColor Color = bSelected ? FColor(0x80, 0xe6, 0x80, 0xff) : FColor(0xff, 0xff, 0xff, 0xff);
        const FLOAT HalfV = (FLOAT)(ActorIcon->VSize / 2);
        const FLOAT HalfU = (FLOAT)(ActorIcon->USize / 2);
        Util.DrawTile(Pos.X - HalfU, Pos.Y - HalfV, Pos.X + HalfU, Pos.Y + HalfV, 0.f, 0.f, (FLOAT)ActorIcon->UClamp, (FLOAT)ActorIcon->VClamp,
            Pos.Z, ActorIcon, Color);
    }
}

void AEmitter::RenderEditorInfo(FLevelSceneNode* SceneNode, FRenderInterface* RI, FActorRenderData* Data)
{
    AActor::RenderEditorInfo(SceneNode, RI, Data);
    if (Texture)
        RenderSpriteActor(this, SceneNode, RI);
}

// 0x00172aee. draws the distortion list at the end of a level and frees the top level state.
void EndLevelRender()
{
    FLevelRenderState* State = GTopLevelState;
    if (State->DistortionActors)
    {
        FRenderInterface* RI = State->RI;
        State->bDistortionPass = 1;
        RI->PushState(0x8000000e);
        RI->SetTransform(TT_WorldToCamera, State->SceneNode->WorldToCamera);
        RI->SetTransform(TT_CameraToScreen, State->SceneNode->CameraToScreen);
        for (TMemLink<FActorRenderData*>* Link = State->DistortionActors; Link; Link = Link->Next)
        {
            AActor* Actor = Link->Value->Actor;
            const UBOOL bWasUnlit = Actor->bUnlit;
            Actor->bUnlit = 1;
            RenderActorData(State, Link->Value);
            Actor->bUnlit = bWasUnlit;
        }
        RI->PopState(0);
        for (TMemLink<FActorRenderData*>* Link = State->DistortionActors; Link;)
        {
            TMemLink<FActorRenderData*>* Next = Link->Next;
            appFree(Link);
            Link = Next;
        }
        State->DistortionActors = nullptr;
    }
    delete GTopLevelState;
    GTopLevelState = nullptr;
}

// 0x0016f9ea. the top level view still has actors for the distortion pass.
UBOOL LevelHasDistortion()
{
    return GTopLevelState->DistortionActors != nullptr;
}
