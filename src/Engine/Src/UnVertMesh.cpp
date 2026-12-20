#include "EngineClasses.h"
#include "UnRender.h"
#include "UnRenDev.h"
#include "UnEngineGlobals.h"
#include "UnRenderLevel.h"
#include <cmath>
#include <cstring>

static FArchive& operator<<(FArchive& Ar, FMeshAnimSeq& Seq)
{
    Seq.Serialize(Ar);
    return Ar;
}

namespace
{
    // 0x00038273
    UBOOL ViewportHasDynamicLights(UViewport* Viewport)
    {
        APlayerController* Actor = Viewport->Actor;
        return Actor && (Actor->RendMap == 5 || Actor->RendMap == 7 || Actor->RendMap == 8 || Actor->RendMap == 30
            || (Actor->RendMap == 16 && Actor->Misc1 != 0));
    }

    // the three shared shaders 0x00452b20, 0x00452b24, 0x00452b28
    UShader* GetTempShader(UShader*& Slot, UBOOL bWireframe)
    {
        if (!Slot)
        {
            Slot = Cast<UShader>(UObject::StaticConstructObject(UShader::StaticClass()));
            GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&Slot));
            if (bWireframe)
                Slot->Wireframe = 1;
        }
        return Slot;
    }

    UShader* GSectionWireShader;
    UShader* GLightingOnlyShader;
    UShader* GMeshWireShader;
}

// 0x000383f5
void UVertMesh::PostLoad()
{
    Super::PostLoad();
    for (INT i = 0; i < AnimSeqs.Num(); i++)
        AnimSeqs[i].UpdateOldNotifies(GetOuter());
}

// 0x0003ab84
void UVertMesh::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    Ar << VertexStream;
    Ar << Unknown128;
    Ar << Unknown138;
    Ar << AnimSeqs;
    Ar << Normals;
    Ar << FrameVerts << AnimFrames;
    Ar << BoundingBoxes;
    Ar << BoundingSpheres;
    if (!Ar.IsPersistent())
    {
        for (INT i = 0; i < 4; i++)
            Ar << Unknown184[i];
    }
}

// 0x0003813a
FBox UVertMesh::GetRenderBoundingBox(const AActor* Owner)
{
    return MeshGetInstance(Owner)->GetRenderBoundingBox(Owner);
}

// 0x00041f95
FSphere UVertMesh::GetRenderBoundingSphere(const AActor* Owner)
{
    return MeshGetInstance(Owner)->GetRenderBoundingSphere(Owner);
}

// 0x0003aab2
UClass* UVertMesh::MeshGetInstanceClass()
{
    return UVertMeshInstance::StaticClass();
}

// 0x00038f1a
const FMeshAnimSeq* UVertMesh::GetAnimNamed(FName Name, UBOOL bRandom)
{
    if (Name != NAME_None)
    {
        for (INT i = 0; i < AnimSeqs.Num(); i++)
        {
            if (AnimSeqs[i].Name == Name)
                return &AnimSeqs[i];
        }
    }
    return nullptr;
}

// 0x00039db4
UBOOL UVertMesh::RenderPreProcess()
{
    TArray<FSkelMeshRigidPart>& Sections = Unknown184[0].RigidParts;
    if (Sections.Num())
        return 0;

    VertexStream.Vertices.Empty();
    VertexStream.Vertices.Add(Wedges.Num());
    VertexStream.Revision++;
    for (INT i = 0; i < Wedges.Num(); i++)
    {
        VertexStream.Vertices[i].U = Wedges[i].U;
        VertexStream.Vertices[i].V = Wedges[i].V;
    }
    GLog->Logf(TEXT("Preprocessing:  Vertex stream total vertices: %i Orig wedges: %i"), VertexStream.Vertices.Num(), Wedges.Num());

    FSkelMeshRigidPart* Section = nullptr;
    for (INT i = 0; i < Faces.Num(); i++)
    {
        const _WORD Material = Faces[i].MaterialIndex;
        if (!Section || Material != Section->Unknown0[0])
        {
            const INT Index = Sections.Add();
            Section = new (&Sections[Index]) FSkelMeshRigidPart();
            Section->Unknown0[2] = 0;
            Section->Unknown0[0] = Material;
            Section->Unknown0[7] = static_cast<_WORD>(i);
            Section->Unknown0[8] = 0;
            Section->Unknown0[3] = static_cast<_WORD>(Wedges.Num() - 1);
        }
        Section->Unknown0[8]++;
    }
    return 1;
}

// 0x00039361. the base class is serialized twice on archives that are not package files.
void UVertMeshInstance::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    if (!Ar.IsPersistent())
    {
        Super::Serialize(Ar);
        Ar << CachedVerts;
        Ar << CachedNormals;
        Ar << Unknown8C;
        Ar << Unknown90;
        UObject* MeshObject = CachedMesh;
        Ar << MeshObject;
        CachedMesh = static_cast<UVertMesh*>(MeshObject);
        Ar << Unknown9C;
        Ar << UnknownA0;
    }
}

// 0x00038ef7
void UVertMeshInstance::SetMesh(UMesh* InMesh)
{
    Mesh = Cast<UVertMesh>(InMesh);
}

// 0x00038f58. two frames' boxes joined. the frame number is offset by one whole loop, as on the xbox.
FBox UVertMeshInstance::GetRenderBoundingBox(const AActor* Owner)
{
    UVertMesh* VertMesh = static_cast<UVertMesh*>(Mesh);
    const FMeshAnimSeq* Seq = GetSequence(0);
    if (!Seq)
        return VertMesh->BoundingBox;
    const INT Frame = appFloor((Channels[0].Frame + 1.f) * Seq->NumFrames);
    FBox Result = VertMesh->BoundingBoxes[Frame % Seq->NumFrames + Seq->Unknown0C];
    Result += VertMesh->BoundingBoxes[(Frame + 1) % Seq->NumFrames + Seq->Unknown0C];
    return Result;
}

// 0x0003815f
FSphere UVertMeshInstance::GetRenderBoundingSphere(const AActor* Owner)
{
    return Mesh->BoundingSphere;
}

// 0x0003a03a
FAnimChannel* UVertMeshInstance::GetChannel(const FPlayAnim& Anim)
{
    Channels.Set(1);
    return &Channels[0];
}

// 0x00038455
void UVertMeshInstance::SetScale(const FVector& NewScale)
{
    UVertMesh* VertMesh = static_cast<UVertMesh*>(Mesh);
    VertMesh->Scale = NewScale;
    VertMesh->UnknownBC = VertMesh->BoundingSphere.W * Max(Max(Abs(NewScale.X), Abs(NewScale.Y)), Abs(NewScale.Z)) * 0.0078125f;
}

// 0x00039508. TaskFlag 1 asks for bare positions by model vertex; anything else writes one position and normal per wedge.
void UVertMeshInstance::GetFrame(AActor* Owner, FLevelSceneNode* SceneNode, FVector* Verts, INT Size, INT& LODRequest, DWORD TaskFlag)
{
    UVertMesh* VertMesh = static_cast<UVertMesh*>(Mesh);
    const INT ModelVerts = VertMesh->Unknown5C;
    const INT Count = Min(LODRequest, ModelVerts);

    if (!CachedVerts.Num() || CachedMesh != VertMesh)
    {
        if (CachedMesh != VertMesh)
        {
            CachedVerts.Empty();
            CachedNormals.Empty();
        }
        CachedVerts.Add(ModelVerts);
        CachedNormals.Add(ModelVerts);
        Unknown90 = NAME_None;
        Unknown9C = 1.f;
        CachedMesh = VertMesh;
        Unknown8C = 0;
    }

    const FMeshAnimSeq* Seq = GetSequence(0);
    LODRequest = Count;
    CachedLOD = Count;

    INT FrameStart = 0;
    FLOAT Alpha = 0.f;
    if (Seq)
    {
        FLOAT Time = Channels[0].Frame;
        if (Time < 0.f)
            Time = 0.f;
        Time *= Seq->NumFrames;
        const INT Frame = appFloor(Time);
        Alpha = Time - Frame;
        FrameStart = (Frame % Seq->NumFrames + Seq->Unknown0C) * ModelVerts;
        if (Alpha > 0.f)
        {
            const INT NextStart = ((Frame + 1) % Seq->NumFrames + Seq->Unknown0C) * ModelVerts;
            for (INT i = 0; i < Count; i++)
            {
                const INT Pos0 = VertMesh->Unknown60[FrameStart + i];
                const INT Pos1 = VertMesh->Unknown60[NextStart + i];
                const FLOAT X0 = static_cast<FLOAT>((Pos0 << 21) >> 21);
                const FLOAT Y0 = static_cast<FLOAT>((Pos0 << 10) >> 21);
                const FLOAT Z0 = static_cast<FLOAT>(Pos0 >> 22);
                CachedVerts[i].X = (static_cast<FLOAT>((Pos1 << 21) >> 21) - X0) * Alpha + X0;
                CachedVerts[i].Y = (static_cast<FLOAT>((Pos1 << 10) >> 21) - Y0) * Alpha + Y0;
                CachedVerts[i].Z = (static_cast<FLOAT>(Pos1 >> 22) - Z0) * Alpha + Z0;

                const DWORD Norm0 = VertMesh->Normals[FrameStart + i];
                const DWORD Norm1 = VertMesh->Normals[NextStart + i];
                const FLOAT NX0 = static_cast<FLOAT>(Norm0 & 0x3ff) - 512.f;
                const FLOAT NY0 = static_cast<FLOAT>((Norm0 >> 10) & 0x3ff) - 512.f;
                const FLOAT NZ0 = static_cast<FLOAT>((Norm0 >> 20) & 0x3ff) - 512.f;
                CachedNormals[i].X = ((static_cast<FLOAT>(Norm1 & 0x3ff) - 512.f) - NX0) * Alpha + NX0;
                CachedNormals[i].Y = ((static_cast<FLOAT>((Norm1 >> 10) & 0x3ff) - 512.f) - NY0) * Alpha + NY0;
                CachedNormals[i].Z = ((static_cast<FLOAT>((Norm1 >> 20) & 0x3ff) - 512.f) - NZ0) * Alpha + NZ0;
            }
        }
    }
    if (!(Alpha > 0.f))
    {
        for (INT i = 0; i < Count; i++)
        {
            const INT Pos = VertMesh->Unknown60[FrameStart + i];
            CachedVerts[i] = FVector(static_cast<FLOAT>((Pos << 21) >> 21), static_cast<FLOAT>((Pos << 10) >> 21), static_cast<FLOAT>(Pos >> 22));
            const DWORD Norm = VertMesh->Normals[FrameStart + i];
            CachedNormals[i] = FVector(static_cast<FLOAT>(Norm & 0x3ff) - 512.f, static_cast<FLOAT>((Norm >> 10) & 0x3ff) - 512.f,
                static_cast<FLOAT>((Norm >> 20) & 0x3ff) - 512.f);
        }
    }

    BYTE* Out = reinterpret_cast<BYTE*>(Verts);
    if (TaskFlag == 1)
    {
        for (INT i = 0; i < LODRequest; i++, Out += Size)
            *reinterpret_cast<FVector*>(Out) = CachedVerts[i];
    }
    else
    {
        for (INT i = 0; i < VertMesh->Wedges.Num(); i++, Out += Size)
        {
            const INT Vert = VertMesh->Wedges[i].VertexIndex;
            if (Vert < Count)
            {
                reinterpret_cast<FVector*>(Out)[0] = CachedVerts[Vert];
                reinterpret_cast<FVector*>(Out)[1] = CachedNormals[Vert];
            }
        }
    }
    Unknown61 = 1;
    bTween = 1;
}

// 0x000393e3
void UVertMeshInstance::GetMeshVerts(AActor* Owner, FVector* Verts, INT Size, INT& Count)
{
    TArray<FVector> ModelVerts;
    ModelVerts.Add(static_cast<UVertMesh*>(Mesh)->Unknown5C);
    GetFrame(Owner, nullptr, ModelVerts.GetData(), sizeof(FVector), Count, 1);

    const FMatrix M = MeshToWorld();
    const FMatrix Inv = M.Inverse();
    const FVector Origin(Inv.M[3][0], Inv.M[3][1], Inv.M[3][2]);
    const FVector XAxis(M.M[0][0], M.M[1][0], M.M[2][0]);
    const FVector YAxis(M.M[0][1], M.M[1][1], M.M[2][1]);
    const FVector ZAxis(M.M[0][2], M.M[1][2], M.M[2][2]);

    BYTE* Out = reinterpret_cast<BYTE*>(Verts);
    for (INT i = 0; i < Count; i++, Out += Size)
    {
        const FVector Delta = ModelVerts[i] - Origin;
        FVector& Result = *reinterpret_cast<FVector*>(Out);
        Result.X = Delta | XAxis;
        Result.Y = Delta | YAxis;
        Result.Z = Delta | ZAxis;
    }
}

// 0x00039b6d
void UVertMeshInstance::MeshBuildBounds()
{
    UVertMesh* VertMesh = static_cast<UVertMesh*>(Mesh);
    GWarn->StatusUpdatef(0, 0, TEXT("Bounding mesh"));

    TArray<FVector> AllVerts;
    for (INT Frame = 0; Frame < VertMesh->AnimFrames; Frame++)
    {
        TArray<FVector> FrameVerts;
        for (INT i = 0; i < VertMesh->FrameVerts; i++)
        {
            const INT Pos = VertMesh->Unknown60[VertMesh->FrameVerts * Frame + i];
            const FVector Vert(static_cast<FLOAT>((Pos << 21) >> 21), static_cast<FLOAT>((Pos << 10) >> 21), static_cast<FLOAT>(Pos >> 22));
            FrameVerts.AddItem(Vert);
            AllVerts.AddItem(Vert);
        }
        VertMesh->BoundingBoxes[Frame] = FBox(FrameVerts.GetData(), FrameVerts.Num());
        VertMesh->BoundingSpheres[Frame] = FSphere(FrameVerts.GetData(), FrameVerts.Num());
    }

    VertMesh->BoundingBox = FBox(AllVerts.GetData(), AllVerts.Num());
    VertMesh->BoundingSphere = FSphere(AllVerts.GetData(), AllVerts.Num());
    GLog->Logf(NAME_Log, TEXT("Mesh: %s BoundingBox (%f,%f,%f)-(%f,%f,%f) BoundingSphere (%f,%f,%f) %f  animframes: %i"), VertMesh->GetName(),
        VertMesh->BoundingBox.Min.X, VertMesh->BoundingBox.Min.Y, VertMesh->BoundingBox.Min.Z,
        VertMesh->BoundingBox.Max.X, VertMesh->BoundingBox.Max.Y, VertMesh->BoundingBox.Max.Z,
        VertMesh->BoundingSphere.X, VertMesh->BoundingSphere.Y, VertMesh->BoundingSphere.Z, VertMesh->BoundingSphere.W, VertMesh->AnimFrames);
}

// 0x0003a111
void UVertMeshInstance::Render(FActorRenderData* Data, FLevelSceneNode* SceneNode, TMemLink<FDynamicLight*>* Lights, TMemLink<FProjectorRenderInfo*>* Projectors, FRenderInterface* RI)
{
    AActor* Owner = Data->Actor;
    UVertMesh* VertMesh = static_cast<UVertMesh*>(Mesh);
    TArray<FSkelMeshRigidPart>& Sections = VertMesh->Unknown184[0].RigidParts;
    UViewport* Viewport = SceneNode->Viewport;

    if (!Sections.Num())
        VertMesh->RenderPreProcess();

    RI->SetTransform(TT_LocalToWorld, MeshToWorld());

    // the lod comes from screen size: distance, field of view, viewport width and the mesh's own scale
    const FLOAT ModelVerts = static_cast<FLOAT>(VertMesh->Unknown5C);
    const FLOAT VertFactor = ModelVerts * 0.003f + 0.25f;
    const FLOAT WidthFactor = Viewport->SizeX * 0.00109375f + 0.3f;
    const FLOAT TanFov = tanf(Viewport->Actor->FovAngle * 0.0087266462f);
    FLOAT Depth = SceneNode->Project(Owner->Location).W - VertMesh->UnknownCC;
    if (1.f >= Depth)
        Depth = 1.f;
    const FLOAT Distance = VertMesh->UnknownC0 * Depth * VertFactor * TanFov;
    FLOAT Scale = Owner->DrawScale;
    if (Scale < 0.f)
        Scale = 0.f - Scale;
    FLOAT LODVerts = ModelVerts * (Owner->LODBias / Distance * Owner->DrawScale3D.GetAbsMax() * VertMesh->UnknownBC * Scale * WidthFactor * 530.f);
    const FLOAT MinVerts = static_cast<FLOAT>(VertMesh->UnknownC4);
    if (MinVerts >= LODVerts)
        LODVerts = MinVerts;
    INT LOD = appRound(LODVerts);
    if (LOD > VertMesh->Unknown5C)
        LOD = VertMesh->Unknown5C;

    if (!Sections.Num())
        return;
    if (!Owner->Texture && (!Owner->Region.Zone || !Owner->Region.Zone->EnvironmentMap) && !Owner->Level->EnvironmentMap)
        return;

    // pc (engine 0x10560100): UViewport::IsWire. the xbox's always returns 0.
    const UBOOL bWireframe = ViewportIsWire(Viewport);
    INT LODRequest = LOD;
    GetFrame(Owner, SceneNode, reinterpret_cast<FVector*>(VertMesh->VertexStream.Vertices.GetData()), sizeof(FUntransformedVertex), LODRequest, 0);

    // collapse to the wedges this lod keeps, one index list per section
    FRawIndexBuffer IndexBuffer;
    IndexBuffer.Indices.Empty(VertMesh->Faces.Num() * 3);
    TArray<INT> SectionFaces;
    for (INT s = 0; s < Sections.Num(); s++)
    {
        FSkelMeshRigidPart& Section = Sections[s];
        Section.Unknown0[1] = static_cast<_WORD>(IndexBuffer.Indices.Num());
        const INT FirstFace = Section.Unknown0[7];
        INT NumFaces = 0;
        for (INT f = 0; f < Section.Unknown0[8]; f++)
        {
            if (VertMesh->Unknown94[FirstFace + f] > LOD)
                continue;
            const FMeshFace& Face = VertMesh->Faces[FirstFace + f];
            for (INT w = 2; w >= 0; w--)
            {
                INT Wedge = Face.Wedges[w];
                while (LOD <= VertMesh->Wedges[Wedge].VertexIndex)
                    Wedge = VertMesh->UnknownA4[Wedge];
                IndexBuffer.Indices.AddItem(static_cast<_WORD>(Wedge));
            }
            NumFaces++;
        }
        SectionFaces.AddItem(NumFaces);
    }

    APlayerController* ViewActor = Viewport->Actor;
    const UBOOL bLightingOnly = ViewActor->RendMap == 7;
    const UBOOL bSelectedView = Owner->bSelected && (ViewActor->ShowFlags & 0x20000);
    const FSphere NoSphere(FVector(0.f, 0.f, 0.f), 0.f);
    FColor Ambient(0xff, 0xff, 0xff, 0xff);
    if (bWireframe)
    {
        RI->EnableLighting(1, 0, 0, nullptr, bLightingOnly, Data->BoundingSphere, 0);
        if (bSelectedView)
            Ambient = FColor(0x4b, 0xff, 0x78, 0xff);
        else
        {
            const FColor Wire = Cast<UClient>(Viewport->GetOuter())->Engine->C_AnimMesh;
            Ambient = FColor(FPlane(Wire.R / 255.f, Wire.G / 255.f, Wire.B / 255.f, Wire.A / 255.f));
        }
    }
    else if (bSelectedView)
    {
        RI->EnableLighting(1, 0, 0, nullptr, 1, NoSphere, 0);
        Ambient = FColor(0x80, 0xff, 0x80, 0xff);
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
            RI->EnableLighting(1, 0, 1, nullptr, bLightingOnly, Data->BoundingSphere, 0);
            INT NumLights = 0;
            for (TMemLink<FDynamicLight*>* Link = Lights; Link && NumLights < 4; Link = Link->Next, NumLights++)
                RI->SetLight(NumLights, Link->Value, 1.f);
            Ambient = Data->AmbientColor;
        }
    }
    RI->SetAmbientLight(Ambient);

    FRigidVertexStream& Stream = VertMesh->VertexStream;
    const INT BaseVertex = RI->SetDynamicStream(VS_FixedFunction, &Stream);
    const INT BaseIndex = RI->SetDynamicIndexBuffer(&IndexBuffer, BaseVertex);

    if (bWireframe)
        RI->SetMaterial(GetTempShader(GMeshWireShader, 1));
    else if (bLightingOnly)
        RI->SetMaterial(GetTempShader(GLightingOnlyShader, 0));

    for (INT s = 0; s < Sections.Num(); s++)
    {
        const FSkelMeshRigidPart& Section = Sections[s];
        if (!SectionFaces[s] || !Section.Unknown0[8])
            continue;
        const INT MaterialIndex = Section.Unknown0[0];
        ULodMeshInstance* Instance = static_cast<ULodMeshInstance*>(VertMesh->MeshGetInstance(Owner));
        UMaterial* Material = Instance->GetMaterial(VertMesh->MeshMaterials[MaterialIndex].TextureIndex, Owner);
        if (bWireframe || Unknown6C[0])
            RI->SetMaterial(GetTempShader(GSectionWireShader, 1));
        else if (MaterialIndex < Owner->Skins.Num())
            RI->SetMaterial(Owner->GetSkin(MaterialIndex));
        else
            RI->SetMaterial(Material);
        RI->DrawPrimitive(PT_TriangleList, Section.Unknown0[1] + BaseIndex, SectionFaces[s], Section.Unknown0[2], Section.Unknown0[3]);
    }
}
