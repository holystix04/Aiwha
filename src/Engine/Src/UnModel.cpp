#include <cmath>
#include <unordered_map>
#include <vector>

#include "EngineClasses.h"
#include "PortProfile.h"

// ---------------------------------------------------------------------------------------------- bsp

// 0x000ab6c2
FArchive& operator<<(FArchive& Ar, FBspNode& N)
{
    Ar << N.Plane << N.ZoneMask << N.NodeFlags;
    Ar << AR_INDEX(N.iVertPool) << AR_INDEX(N.iSurf) << AR_INDEX(N.iChild[0]) << AR_INDEX(N.iChild[1]) << AR_INDEX(N.iPlane);
    Ar << AR_INDEX(N.iCollisionBound) << AR_INDEX(N.iRenderBound);
    Ar << N.Unknown2C;
    if (Ar.Ver() < 135)
    {
        FPlane Unused(0.f, 0.f, 0.f, 0.f);
        Ar << Unused;
    }
    Ar << N.iZone[0] << N.iZone[1] << N.NumVertices << N.iLeaf[0] << N.iLeaf[1];

    if (Ar.Ver() < 92)
    {
        N.iSection = N.iFirstVertex = N.iLightMap = INDEX_NONE;
    }
    else if (Ar.Ver() < 101)
    {
        // one dropped value at version 92, two up to 100
        INT Unused = INDEX_NONE;
        if (Ar.Ver() >= 93)
            Ar << Unused;
        Ar << Unused;
        N.iSection = N.iFirstVertex = N.iLightMap = INDEX_NONE;
    }
    else
    {
        Ar << N.iSection << N.iFirstVertex << N.iLightMap;
        if (Ar.IsLoading() && Ar.Ver() < 108)
            N.iLightMap = INDEX_NONE;
    }

    // both builds serialize the projector list (0x00066f4f) for archives that neither load nor save, so
    // reference collectors see each projector's material, actor and base material
    if (!Ar.IsSaving() && !Ar.IsLoading())
        Ar << N.Projectors;
    if (Ar.IsLoading())
        N.NodeFlags &= 0x1f;
    return Ar;
}

// 0x000ab204
FArchive& operator<<(FArchive& Ar, FBspSurf& S)
{
    Ar << S.Material << S.PolyFlags;
    Ar << AR_INDEX(S.pBase) << AR_INDEX(S.vNormal) << AR_INDEX(S.vTextureU) << AR_INDEX(S.vTextureV);
    if (Ar.Ver() < 101)
    {
        INT Unused = INDEX_NONE;
        Ar << AR_INDEX(Unused);
    }
    Ar << AR_INDEX(S.Unknown18);
    if (Ar.Ver() < 78)
    {
        _WORD Unused1 = 0;
        _WORD Unused2 = 0;
        Ar << Unused1 << Unused2;
    }
    Ar << S.Actor;
    if (Ar.Ver() > 86)
        Ar << S.Plane;
    if (Ar.Ver() >= 106)
        Ar << S.Unknown38;
    else if (Ar.IsLoading())
        S.Unknown38 = 32.f;
    S.Unknown20.CountBytes(Ar);
    return Ar;
}

// 0x000abd6a
void FPoly::Serialize(FArchive& Ar)
{
    // before version 139 the vertex count comes first and the vertices after the texture axes
    if (Ar.Ver() < 139)
    {
        INT NumVertices = Vertices.Num();
        Ar << AR_INDEX(NumVertices);
        Vertices.Set(NumVertices);
        Vertices.CountBytes(Ar);
    }
    else
    {
        Ar << Vertices;
    }
    Ar << Base << Normal << TextureU << TextureV;
    if (Ar.Ver() < 139)
    {
        for (INT i = 0; i < Vertices.Num(); i++)
            Ar << Vertices[i];
    }
    Ar << Unknown38 << Unknown3C << Unknown40 << Unknown44;
    Ar << AR_INDEX(Unknown48) << AR_INDEX(Unknown4C);
    if (Ar.Ver() < 78)
    {
        // texture pans, folded into the texture origin
        SWORD PanU = 0;
        SWORD PanV = 0;
        Ar << PanU << PanV;
        if (Ar.IsLoading())
        {
            Base = Base - TextureU / TextureU.SizeSquared() * PanU;
            Base = Base - TextureV / TextureV.SizeSquared() * PanV;
        }
    }
    if (Ar.Ver() >= 106)
        Ar << Unknown88;
    else if (Ar.IsLoading())
        Unknown88 = 32.f;
}

void FPoly::Init()
{
    Base = FVector(0.f, 0.f, 0.f);
    Normal = FVector(0.f, 0.f, 0.f);
    TextureU = FVector(0.f, 0.f, 0.f);
    TextureV = FVector(0.f, 0.f, 0.f);
    Unknown48 = INDEX_NONE;
    Unknown4C = INDEX_NONE;
    Unknown50[0] = INDEX_NONE;
    Unknown50[1] = 0;
    Unknown50[2] = 0;
    Unknown50[3] = 0;
    Unknown38 = 0;
    Unknown3C = nullptr;
    Unknown40 = nullptr;
    Unknown44 = NAME_None;
    Unknown84 = 0;
    Unknown88 = 32.f;
    // only the first two of the three vectors
    Unknown60[0] = FVector(0.f, 0.f, 0.f);
    Unknown60[1] = FVector(0.f, 0.f, 0.f);
    Vertices.Empty();
}

INT FPoly::SplitWithPlaneFast(const FPlane& Plane, FPoly* Front, FPoly* Back) const
{
    TArray<INT> Sides;
    Sides.Set(Vertices.Num());
    UBOOL bFront = 0;
    UBOOL bBack = 0;
    for (INT i = 0; i < Vertices.Num(); i++)
    {
        const FLOAT Dist = (Vertices[i] | Plane) - Plane.W;
        if (Dist < 0.f)
        {
            Sides[i] = 1;
            if (Dist < -0.25f)
                bBack = 1;
        }
        else
        {
            Sides[i] = 0;
            if (Dist > 0.25f)
                bFront = 1;
        }
    }
    if (!bFront)
        return bBack ? 2 : 0;
    if (!bBack)
        return 1;
    if (Front)
    {
        INT PrevSide = Sides[Vertices.Num() - 1];
        const FVector* Prev = &Vertices[Vertices.Num() - 1];
        Front->Vertices.Empty();
        Back->Vertices.Empty();
        for (INT i = 0; i < Vertices.Num(); i++)
        {
            const FVector& Cur = Vertices[i];
            const INT Side = Sides[i];
            if (Side != PrevSide)
            {
                // the edge crosses the plane: both halves get the crossing point
                const FVector Edge = Cur - *Prev;
                const FLOAT Time = (Plane.W - (*Prev | Plane)) / (Plane | Edge);
                const FVector Cross = *Prev + Edge * Time;
                Front->Vertices.AddItem(Cross);
                Back->Vertices.AddItem(Cross);
            }
            (Side == 0 ? Front : Back)->Vertices.AddItem(Cur);
            PrevSide = Side;
            Prev = &Cur;
        }
        Front->Base = Base;
        Front->Normal = Normal;
        Front->Unknown38 = Unknown38;
        Back->Base = Base;
        Back->Normal = Normal;
        Back->Unknown38 = Unknown38;
    }
    return 3;
}

INT FPoly::Split(const FVector& InNormal, const FVector& InBase, INT NoOverflow)
{
    const FPlane Plane(InNormal, InNormal | InBase);
    if (NoOverflow && Vertices.Num() >= 16)
        return SplitWithPlaneFast(Plane, nullptr, nullptr) != 2 ? Vertices.Num() : 0;
    FPoly Front;
    FPoly Back;
    Front.Init();
    Back.Init();
    const INT Result = SplitWithPlaneFast(Plane, &Front, &Back);
    if (Result == 2)
        return 0;
    if (Result == 3)
        *this = Front;
    return Vertices.Num();
}

// ---------------------------------------------------------------------------------------------- render data

// 0x000ae870
FArchive& operator<<(FArchive& Ar, FBspSection& S)
{
    Ar << S.VertexStream << S.Material << S.NumNodes << S.PolyFlags << S.iLightMapTexture;
    if (Ar.Ver() < 107 && Ar.IsLoading())
        S.iLightMapTexture = INDEX_NONE;
    return Ar;
}

// 0x000abb8e
FArchive& operator<<(FArchive& Ar, FModelUnknown30& U)
{
    Ar << U.Actor << U.Visibility << U.UnknownC << U.Rows;
    if (Ar.Ver() > 90)
        Ar << U.Stride;
    if (Ar.Ver() > 106)
        Ar << U.MinX << U.MinY << U.MaxX << U.MaxY;
    return Ar;
}

// 0x000ade7f
FArchive& operator<<(FArchive& Ar, FLightMap& L)
{
    Ar << AR_INDEX(L.iTexture) << AR_INDEX(L.iSurf) << AR_INDEX(L.iZone) << AR_INDEX(L.OffsetX);
    Ar << AR_INDEX(L.OffsetY) << AR_INDEX(L.SizeX) << AR_INDEX(L.SizeY);
    Ar << L.WorldToLightMap << L.Origin << L.XAxis << L.YAxis;
    if (Ar.Ver() >= 107)
    {
        Ar << L.StaticLights;
        if (Ar.Ver() < 108)
        {
            INT Unused = 0;
            Ar << Unused;
        }
    }
    if (Ar.Ver() >= 110)
    {
        Ar << L.Level << L.Revision;
    }
    else if (Ar.IsLoading())
    {
        L.Level = nullptr;
        L.Revision = 0;
    }
    return Ar;
}

// 0x000ac7b3
FArchive& operator<<(FArchive& Ar, FStaticLightMapTexture& T)
{
    T.FRenderResource::Serialize(Ar);
    T.Mips[0].Serialize(Ar);
    T.Mips[1].Serialize(Ar);
    return Ar << T.Format << T.Width << T.Height << T.Revision;
}

// 0x000adf7d
FArchive& operator<<(FArchive& Ar, FLightMapTexture& T)
{
    T.FRenderResource::Serialize(Ar);
    Ar << T.Level << T.LightMaps << T.CacheId << T.Revision;
    if (Ar.Ver() >= 116)
        Ar << T.StaticTexture;
    return Ar;
}

// ---------------------------------------------------------------------------------------------- old formats

// 0x000aad21
FArchive& operator<<(FArchive& Ar, FModelLegacyC0& L)
{
    if (Ar.Ver() < 92)
    {
        INT Unused1;
        FVector Unused2;
        Ar << Unused1 << Unused2;
    }
    else
    {
        Ar << L.Unknown0 << L.Unknown4 << L.Unknown8 << L.Unknown48 << L.UnknownAC << L.UnknownAD;
    }
    if (Ar.Ver() >= 96)
    {
        Ar << L.Unknown88 << L.Unknown94 << L.UnknownA0;
    }
    else if (Ar.IsLoading())
    {
        // the origin and the first two axes of the second matrix
        const FMatrix& M = L.Unknown48;
        const FVector X(M.M[0][0], M.M[0][1], M.M[0][2]);
        const FVector Y(M.M[1][0], M.M[1][1], M.M[1][2]);
        const FVector Z(M.M[2][0], M.M[2][1], M.M[2][2]);
        const FVector W(M.M[3][0], M.M[3][1], M.M[3][2]);
        L.Unknown88 = (Z + Y + X) * 0.f + W;
        L.Unknown94 = (Z + Y) * 0.f + X;
        L.UnknownA0 = (Z + X) * 0.f + Y;
    }
    Ar << AR_INDEX(L.UnknownB0) << AR_INDEX(L.UnknownB4);
    if (Ar.Ver() < 92)
    {
        INT Unused1, Unused2, Unused3 = 0;
        Ar << Unused1 << Unused2 << Unused3;
    }
    else
    {
        Ar << AR_INDEX(L.UnknownB8) << AR_INDEX(L.UnknownBC);
    }
    return Ar;
}

// ---------------------------------------------------------------------------------------------- models

// 0x000aeda2
void UModel::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    // transactions leave the geometry alone
    if (!Ar.IsTrans())
        Ar << Vectors << Points << Nodes << Surfs << Verts;
    Ar << UnknownE0 << NumZones;
    for (INT i = 0; i < NumZones; i++)
        Ar << Zones[i];
    Ar << Polys;
    if (Polys && !Ar.IsTrans())
        Ar.Preload(Polys);

    if (Ar.Ver() < 92)
    {
        TArray<FModelLegacyC0> Skipped1;
        TArray<BYTE> Skipped2;
        Ar << Skipped1 << Skipped2;
    }
    else if (Ar.Ver() < 105)
    {
        TArray<FModelLegacyC0> Skipped1;
        TArray<FModelUnknown30> Skipped2;
        Ar << Skipped1 << Skipped2;
    }
    Ar << Unknown94 << LeafHulls << UnknownA4 << UnknownAC << RootOutside << UnknownD8;

    if (Ar.Ver() >= 92)
    {
        if (Ar.Ver() < 93)
        {
            FBspVertexStream Skipped;
            Ar << Skipped;
        }
        else if (Ar.Ver() < 105)
        {
            TArray<FBspVertexStream> Skipped;
            Ar << Skipped;
        }
        else
        {
            Ar << Sections;
        }
    }
    if (Ar.Ver() >= 105 && Ar.Ver() < 107)
    {
        TArray<UObject*> Skipped;
        Ar << Skipped;
    }
    if (Ar.Ver() >= 105)
    {
        Ar << LightMaps;
        // light maps before version 107 are thrown away
        if (Ar.Ver() < 107 && Ar.IsLoading())
            LightMaps.Empty();
    }
    if (Ar.Ver() >= 107 && Ar.Ver() < 110)
    {
        INT Unused = 0;
        Ar << Unused;
    }
    if (Ar.Ver() >= 110)
        Ar << LightMapTextures;
}

// 0x000aece3
UModel::UModel()
{
    Nodes.Owner = this;
    Verts.Owner = this;
    Vectors.Owner = this;
    Points.Owner = this;
    Surfs.Owner = this;
    RootOutside = 1;
    EmptyModel(1, 0);
}

// 0x000ae9c5. CT's name.
void UModel::EmptyModel(INT EmptySurfInfo, INT EmptyPolys)
{
    for (INT n = 0; n < Nodes.Num(); n++)
    {
        FBspNode& Node = Nodes[n];
        for (INT i = Node.Projectors.Num(); i > 0; i = Node.Projectors.Num())
        {
            FStaticMeshProjectorRenderInfo* Entry = Node.Projectors[i - 1];
            if (--Entry->RenderInfo->ReferenceCount == 0)
                delete Entry->RenderInfo;
            delete Entry;
            Node.Projectors.Remove(i - 1);
        }
    }

    Nodes.Empty();
    Unknown94.Empty();
    LeafHulls.Empty();
    UnknownA4.Empty();
    Verts.Empty();
    UnknownAC.Empty();
    LightMaps.Empty();
    UnknownCC.Empty();
    LightMapTextures.Empty();
    Sections.Empty();

    if (EmptySurfInfo)
    {
        Vectors.Empty();
        Points.Empty();
        Surfs.Empty();
    }
    if (EmptyPolys)
        Polys = new (GetOuter(), NAME_None, RF_Transactional) UPolys;

    UnknownE0 = 4;
    NumZones = 0;
    for (INT i = 0; i < 64; i++)
    {
        Zones[i].ZoneActor = nullptr;
        Zones[i].Connectivity = static_cast<QWORD>(1) << i;
        Zones[i].Unknown10 = ~static_cast<QWORD>(0);
    }
}

// 0x000ac0ea. CT's name. the empty case leaves the sphere as it was.
void UModel::BuildBound()
{
    if (!Polys || Polys->Polys.Num() == 0)
    {
        BoundingBox = FBox(nullptr, 0);
        return;
    }
    TArray<FVector> Pts;
    for (INT i = 0; i < Polys->Polys.Num(); i++)
        for (INT j = 0; j < Polys->Polys[i].Vertices.Num(); j++)
            Pts.AddItem(Polys->Polys[i].Vertices[j]);
    BoundingBox = FBox(Pts.GetData(), Pts.Num());
    BoundingSphere = FSphere(Pts.GetData(), Pts.Num());
}

// 0x000abfe7. each surface lists the nodes built from it.
void UModel::PostLoad()
{
    for (INT i = 0; i < Nodes.Num(); i++)
        Surfs[Nodes[i].iSurf].Unknown20.AddItem(i);
    Super::PostLoad();
}

// 0x000ac054
void UModel::Destroy()
{
    for (INT n = 0; n < Nodes.Num(); n++)
    {
        FBspNode& Node = Nodes[n];
        for (INT i = Node.Projectors.Num(); i > 0; i = Node.Projectors.Num())
        {
            FStaticMeshProjectorRenderInfo* Entry = Node.Projectors[i - 1];
            if (--Entry->RenderInfo->ReferenceCount == 0)
                delete Entry->RenderInfo;
            delete Entry;
            Node.Projectors.Remove(i - 1);
        }
    }
    Super::Destroy();
}

void UModel::ClearRenderData(URenderDevice* RenDev)
{
    if (Sections.Num() == 0)
        return;
    if (RenDev)
        for (INT i = 0; i < Sections.Num(); i++)
            RenDev->FlushResource(Sections[i].VertexStream.CacheId);
    for (INT i = 0; i < Nodes.Num(); i++)
    {
        Nodes[i].iSection = INDEX_NONE;
        Nodes[i].iFirstVertex = INDEX_NONE;
    }
    Sections.Empty();
}

void UModel::BuildRenderData()
{
    ClearRenderData(nullptr);
    for (INT iNode = 0; iNode < Nodes.Num(); iNode++)
    {
        FBspNode& Node = Nodes[iNode];
        FBspSurf& Surf = Surfs[Node.iSurf];
        FLightMap* LightMap = Node.iLightMap != INDEX_NONE ? &LightMaps[Node.iLightMap] : nullptr;
        UMaterial* Material = Surf.Material;
        if (!Material)
            Material = static_cast<UMaterial*>(UMaterial::StaticClass()->GetDefaultObject())->DefaultMaterial;
        const DWORD PolyFlags = Surf.PolyFlags & 0x2400100;
        const INT iLightMapTexture = LightMap ? LightMap->iTexture : INDEX_NONE;
        if (Node.NumVertices == 0)
            continue;

        // a section with the same state and room for the vertices, else a new one
        FBspSection* Section = nullptr;
        for (INT i = 0; i < Sections.Num(); i++)
        {
            FBspSection& Other = Sections[i];
            if (Other.Material == Material && Other.PolyFlags == PolyFlags && Other.iLightMapTexture == iLightMapTexture
                && Other.VertexStream.Vertices.Num() + Node.NumVertices < 0xffff)
            {
                Section = &Other;
                break;
            }
        }
        if (!Section)
        {
            Section = new (&Sections[Sections.Add()]) FBspSection;
            Section->Material = Material;
            Section->PolyFlags = PolyFlags;
            Section->iLightMapTexture = iLightMapTexture;
        }
        Node.iSection = static_cast<INT>(Section - &Sections[0]);

        TArray<FBspVertex>& Vertices = Section->VertexStream.Vertices;
        Vertices.AddZeroed(Node.NumVertices);
        Node.iFirstVertex = Vertices.Num() - Node.NumVertices;

        const FMatrix M = FCoords(Points[Surf.pBase], Vectors[Surf.vTextureU], Vectors[Surf.vTextureV], Vectors[Surf.vNormal]).Matrix();
        // pc (engine 0x104605e0): divides the texture coordinates by the material's size. the xbox's (0x000ae0bd)
        // multiplies them by its reciprocal.
        const FLOAT USize = static_cast<FLOAT>(Material->MaterialUSize());
        const FLOAT VSize = static_cast<FLOAT>(Material->MaterialVSize());
        FLOAT SumU = 0.f;
        FLOAT SumV = 0.f;
        for (INT i = 0; i < Node.NumVertices; i++)
        {
            FBspVertex& Vertex = Vertices[Node.iFirstVertex + i];
            const FVector P = Points[Verts[Node.iVertPool + i].pVertex];
            Vertex.Position = P;
            Vertex.U = (M.M[2][0] * P.Z + M.M[1][0] * P.Y + M.M[0][0] * P.X + M.M[3][0]) / USize;
            Vertex.V = (M.M[2][1] * P.Z + M.M[1][1] * P.Y + M.M[0][1] * P.X + M.M[3][1]) / VSize;
            SumU += Vertex.U;
            SumV += Vertex.V;
            if (LightMap)
            {
                // light map textures are 512 texels square
                const FMatrix& L = LightMap->WorldToLightMap;
                Vertex.U2 = (static_cast<FLOAT>(LightMap->OffsetX) + (L.M[2][0] * P.Z + L.M[1][0] * P.Y + P.X * L.M[0][0] + L.M[3][0])) * (1.f / 512.f);
                Vertex.V2 = (static_cast<FLOAT>(LightMap->OffsetY) + (L.M[0][1] * P.X + L.M[2][1] * P.Z + L.M[1][1] * P.Y + L.M[3][1])) * (1.f / 512.f);
            }
            Vertex.Normal = FPackedNormal(Node.Plane.X, Node.Plane.Y, Node.Plane.Z);
        }

        // shift the texture coordinates by whole tiles so the node's average sits near 0
        const FLOAT OffsetU = static_cast<FLOAT>(appRound(SumU / Node.NumVertices));
        const FLOAT OffsetV = static_cast<FLOAT>(appRound(SumV / Node.NumVertices));
        for (INT i = 0; i < Node.NumVertices; i++)
        {
            Vertices[Node.iFirstVertex + i].U -= OffsetU;
            Vertices[Node.iFirstVertex + i].V -= OffsetV;
        }
        Section->NumNodes++;
        Section->VertexStream.Revision++;
    }
}

FPointRegion UModel::PointRegion(AZoneInfo* Zone, const FVector& Location) const
{
    FPortZone PortZone(PZ_PointRegion);
    FPointRegion Result{ Zone, INDEX_NONE, 0 };
    if (Nodes.Num())
    {
        INT iNode = 0;
        INT iParent;
        INT IsFront;
        do
        {
            iParent = iNode;
            const FPlane& Plane = Nodes[iNode].Plane;
            IsFront = (Plane.Z * Location.Z + Plane.Y * Location.Y + Plane.X * Location.X) - Plane.W >= 0.f;
            iNode = Nodes[iNode].iChild[IsFront];
        } while (iNode != INDEX_NONE);
        Result.iLeaf = Nodes[iParent].iLeaf[IsFront];
        Result.ZoneNumber = NumZones ? Nodes[iParent].iZone[IsFront] : 0;
        Result.Zone = static_cast<AZoneInfo*>(Zones[Result.ZoneNumber].ZoneActor);
        if (!Result.Zone)
            Result.Zone = Zone;
    }
    return Result;
}

// 0x0017b9a0. the model's box turned with the owner.
FBox UModel::GetCollisionBoundingBox(const AActor* Owner) const
{
    if (!Owner)
        return BoundingBox;
    const FMatrix LocalToWorld = Owner->LocalToWorld();
    FBox Box = FBox();
    for (INT X = 0; X < 2; X++)
        for (INT Y = 0; Y < 2; Y++)
            for (INT Z = 0; Z < 2; Z++)
            {
                const FVector Corner(X ? BoundingBox.Max.X : BoundingBox.Min.X, Y ? BoundingBox.Max.Y : BoundingBox.Min.Y,
                    Z ? BoundingBox.Max.Z : BoundingBox.Min.Z);
                Box += LocalToWorld.TransformFVector(Corner);
            }
    return Box;
}

namespace
{
    // a model's plane moved to where the owner is (inlined on the xbox)
    // port: bMirror is ToWorld.Determinant() < 0, worked out once per check instead of once per plane
    FPlane TransformPlane(const FMatrix& ToWorld, const FMatrix& ToWorldTA, bool bMirror, const FPlane& Plane)
    {
        FVector Normal = ToWorldTA.TransformNormal(Plane).SafeNormal();
        if (bMirror)
            Normal = Normal * -1.f;
        const FVector Base = ToWorld.TransformFVector(Plane * Plane.W);
        return FPlane(Normal, Base | Normal);
    }

    // port: what a static owner's checks move to it, kept while its matrix stays the same. every value is the one the
    // checks would compute again, so nothing changes but the time: a node's plane, and a leaf's hull with its faces
    // and the edge planes TestHullEdges tests, in its order.
    struct FOwnedHull
    {
        INT                 NumPlanes = 0;
        FPlane              Planes[64];
        DWORD               Flags[64];
        UBOOL               bFaces = 0;
        FPlane              Faces[6];
        UBOOL               bEdges = 0;
        std::vector<FPlane> Edges;
    };
    struct FOwnedModel
    {
        const UModel*                       Model = nullptr;
        FMatrix                             ToWorld;
        std::vector<FPlane>                 Planes;
        std::vector<BYTE>                   HavePlane;
        std::unordered_map<INT, FOwnedHull> Hulls;
    };
    std::unordered_map<const AActor*, FOwnedModel> GOwnedModels;

    FOwnedModel* OwnedModelFor(const AActor* Owner, const UModel* Model, const FMatrix& ToWorld)
    {
        if (!Owner || !Owner->bStatic)
            return nullptr;
        if (GOwnedModels.size() > 4096)
            GOwnedModels.clear();
        FOwnedModel& Entry = GOwnedModels[Owner];
        if (Entry.Model != Model || memcmp(&Entry.ToWorld, &ToWorld, sizeof(FMatrix)) != 0)
        {
            Entry.Model = Model;
            Entry.ToWorld = ToWorld;
            Entry.Planes.assign(Model->Nodes.Num(), FPlane(0.f, 0.f, 0.f, 0.f));
            Entry.HavePlane.assign(Model->Nodes.Num(), 0);
            Entry.Hulls.clear();
        }
        return &Entry;
    }

    // the surface type of a hit on the actor with the material: the actor's own, its static mesh's, the material's,
    // its zone's, then its level's (inlined on the xbox; name invented)
    BYTE HitTypeOfMaterial(AActor* Actor, UMaterial* Material)
    {
        if (!Actor)
            return Material ? Material->TypeOfMaterial : 0;
        if (Actor->TypeOfMaterial)
            return Actor->TypeOfMaterial;
        if (Actor->StaticMesh && Actor->StaticMesh->TypeOfMaterial)
            return Actor->StaticMesh->TypeOfMaterial;
        if (Material && Material->TypeOfMaterial)
            return Material->TypeOfMaterial;
        if (Actor->Region.Zone && Actor->Region.Zone->ZoneDefaultMaterial)
            return Actor->Region.Zone->ZoneDefaultMaterial;
        return Actor->Level ? Actor->Level->ZoneDefaultMaterial : 0;
    }

    // 0x0017bb20. what box checks and box line checks against a model share: the owner's transform and the hull of
    // the leaf being tested (names invented)
    struct FPointCheckInfoBase
    {
        FCheckResult* Hit;
        UModel*       Model;
        AActor*       Owner;
        FMatrix       ToWorld;
        FVector       Extent;
        DWORD         ExtraNodeFlags;
        INT           NumHullPlanes;
        FBox          HullBox;
        FMatrix       ToWorldTA;
        bool          bMirror;
        FPlane        HullPlanes[64];
        // which side of zero each component of a hull plane's normal is: bits 0-1 X, 2-3 Y, 4-5 Z
        DWORD         HullFlags[64];
        const INT*    HullNodes;
        // port: the static owner's cache and the hull gathered last from it
        FOwnedModel*  Owned;
        FOwnedHull*   OwnedHull;

        FPointCheckInfoBase(FCheckResult& InHit, UModel* InModel, AActor* InOwner, const FVector& InExtent, FLOAT InFlags)
            : Hit(&InHit), Model(InModel), Owner(InOwner), ToWorld(InOwner ? InOwner->LocalToWorld() : FMatrix::Identity), Extent(InExtent),
              // the xbox passes the flags through a float
              ExtraNodeFlags(static_cast<DWORD>(static_cast<INT>(InFlags))), NumHullPlanes(0), HullBox(), ToWorldTA(ToWorld.TransposeAdjoint()),
              bMirror(ToWorld.Determinant() < 0.f), HullNodes(nullptr), Owned(OwnedModelFor(InOwner, InModel, ToWorld)), OwnedHull(nullptr)
        {
        }

        // a node's plane, moved to the owner when there is one
        FPlane NodePlane(INT iNode, const FBspNode& Node)
        {
            if (!Owner)
                return Node.Plane;
            if (!Owned)
                return TransformPlane(ToWorld, ToWorldTA, bMirror, Node.Plane);
            if (!Owned->HavePlane[iNode])
            {
                Owned->Planes[iNode] = TransformPlane(ToWorld, ToWorldTA, bMirror, Node.Plane);
                Owned->HavePlane[iNode] = 1;
            }
            return Owned->Planes[iNode];
        }

        // 0x0017a7fa. the hull planes of a leaf, moved to the owner, with their sign flags.
        void GatherHull(const FBspNode& Node)
        {
            OwnedHull = nullptr;
            if (Owned)
            {
                auto Found = Owned->Hulls.find(Node.iCollisionBound);
                if (Found != Owned->Hulls.end())
                {
                    OwnedHull = &Found->second;
                    NumHullPlanes = OwnedHull->NumPlanes;
                    memcpy(HullPlanes, OwnedHull->Planes, NumHullPlanes * sizeof(FPlane));
                    memcpy(HullFlags, OwnedHull->Flags, NumHullPlanes * sizeof(DWORD));
                    HullNodes = &Model->LeafHulls[Node.iCollisionBound];
                    const FLOAT* Bounds = reinterpret_cast<const FLOAT*>(&HullNodes[NumHullPlanes + 1]);
                    HullBox.Min = FVector(Bounds[0], Bounds[1], Bounds[2]);
                    HullBox.Max = FVector(Bounds[3], Bounds[4], Bounds[5]);
                    return;
                }
            }
            NumHullPlanes = 0;
            HullNodes = &Model->LeafHulls[Node.iCollisionBound];
            while (HullNodes[NumHullPlanes] != INDEX_NONE && NumHullPlanes < 64)
            {
                FPlane& Plane = HullPlanes[NumHullPlanes];
                Plane = Model->Nodes[HullNodes[NumHullPlanes] & ~0x40000000].Plane;
                if (Owner)
                    Plane = TransformPlane(ToWorld, ToWorldTA, bMirror, Plane);
                if (HullNodes[NumHullPlanes] & 0x40000000)
                    Plane = FPlane(0.f - Plane.X, 0.f - Plane.Y, 0.f - Plane.Z, 0.f - Plane.W);
                DWORD Flags = Plane.X < 0.f ? 1 : Plane.X > 0.f ? 2 : 0;
                Flags |= Plane.Y < 0.f ? 4 : Plane.Y > 0.f ? 8 : 0;
                Flags |= Plane.Z < 0.f ? 0x10 : Plane.Z > 0.f ? 0x20 : 0;
                HullFlags[NumHullPlanes] = Flags;
                NumHullPlanes++;
            }
            const FLOAT* Bounds = reinterpret_cast<const FLOAT*>(&HullNodes[NumHullPlanes + 1]);
            HullBox.Min = FVector(Bounds[0], Bounds[1], Bounds[2]);
            HullBox.Max = FVector(Bounds[3], Bounds[4], Bounds[5]);
            if (Owned)
            {
                OwnedHull = &Owned->Hulls[Node.iCollisionBound];
                OwnedHull->NumPlanes = NumHullPlanes;
                memcpy(OwnedHull->Planes, HullPlanes, NumHullPlanes * sizeof(FPlane));
                memcpy(OwnedHull->Flags, HullFlags, NumHullPlanes * sizeof(DWORD));
            }
        }

        // the faces of the hull's box, moved to the owner. the 0.1 offsets are doubles on the xbox.
        void GetHullFaces(FPlane* Faces)
        {
            if (OwnedHull && OwnedHull->bFaces)
            {
                memcpy(Faces, OwnedHull->Faces, sizeof(OwnedHull->Faces));
                return;
            }
            Faces[0] = FPlane(0.f, 0.f, -1.f, static_cast<FLOAT>(0.1 - HullBox.Min.Z));
            Faces[1] = FPlane(0.f, 0.f, 1.f, static_cast<FLOAT>(HullBox.Max.Z + 0.1));
            Faces[2] = FPlane(-1.f, 0.f, 0.f, static_cast<FLOAT>(0.1 - HullBox.Min.X));
            Faces[3] = FPlane(1.f, 0.f, 0.f, static_cast<FLOAT>(HullBox.Max.X - 0.1));
            Faces[4] = FPlane(0.f, -1.f, 0.f, static_cast<FLOAT>(0.1 - HullBox.Min.Y));
            Faces[5] = FPlane(0.f, 1.f, 0.f, static_cast<FLOAT>(HullBox.Max.Y - 0.1));
            if (Owner)
                for (INT i = 0; i < 6; i++)
                    Faces[i] = TransformPlane(ToWorld, ToWorldTA, bMirror, Faces[i]);
            if (OwnedHull)
            {
                memcpy(OwnedHull->Faces, Faces, sizeof(OwnedHull->Faces));
                OwnedHull->bFaces = 1;
            }
        }

        // a separating axis made from a world axis and the edge where two hull planes meet
        static FPlane EdgePlane(const FPlane& A, const FPlane& B, const FVector& Axis)
        {
            const FVector Edge = A ^ B;
            const FLOAT EdgeSizeSquared = Edge.SizeSquared();
            FVector Point(0.f, 0.f, 0.f);
            FVector Dir(0.f, 0.f, 0.f);
            if (EdgeSizeSquared >= 1.0000001e-6f)
            {
                // a point on both planes
                Point = ((B ^ Edge) * A.W + (Edge ^ A) * B.W) * (1.f / EdgeSizeSquared);
                Dir = Edge.SafeNormal();
            }
            FVector Normal = Axis ^ Dir;
            Normal = Normal * appInvSqrt(Normal.SizeSquared());
            if ((Normal | A) < 0.f)
                Normal = Normal * -1.f;
            return FPlane(Normal, Normal | Point);
        }

        // the edges between pairs of hull planes whose normals face opposite ways on an axis, each tested until one
        // separates
        template<typename TTest>
        UBOOL TestHullEdges(TTest Test)
        {
            if (OwnedHull)
            {
                if (!OwnedHull->bEdges)
                {
                    // every edge plane the loop below would test, in its order
                    for (INT i = 0; i < NumHullPlanes; i++)
                        for (INT j = 0; j < i; j++)
                        {
                            const DWORD Flags = HullFlags[j] | HullFlags[i];
                            const FPlane& A = HullPlanes[i];
                            const FPlane& B = HullPlanes[j];
                            if ((Flags & 3) == 3 && (A.Y * B.Y + A.Z * B.Z) > 0.001f)
                                OwnedHull->Edges.push_back(EdgePlane(A, B, FVector(1.f, 0.f, 0.f)));
                            if ((Flags & 0xc) == 0xc && (A.X * B.X + A.Z * B.Z) > 0.001f)
                                OwnedHull->Edges.push_back(EdgePlane(A, B, FVector(0.f, 1.f, 0.f)));
                            if ((Flags & 0x30) == 0x30 && (A.X * B.X + A.Y * B.Y) > 0.001f)
                                OwnedHull->Edges.push_back(EdgePlane(A, B, FVector(0.f, 0.f, 1.f)));
                        }
                    OwnedHull->bEdges = 1;
                }
                for (const FPlane& Plane : OwnedHull->Edges)
                    if (!Test(Plane))
                        return 0;
                return 1;
            }
            for (INT i = 0; i < NumHullPlanes; i++)
                for (INT j = 0; j < i; j++)
                {
                    const DWORD Flags = HullFlags[j] | HullFlags[i];
                    const FPlane& A = HullPlanes[i];
                    const FPlane& B = HullPlanes[j];
                    if ((Flags & 3) == 3 && (A.Y * B.Y + A.Z * B.Z) > 0.001f && !Test(EdgePlane(A, B, FVector(1.f, 0.f, 0.f))))
                        return 0;
                    if ((Flags & 0xc) == 0xc && (A.X * B.X + A.Z * B.Z) > 0.001f && !Test(EdgePlane(A, B, FVector(0.f, 1.f, 0.f))))
                        return 0;
                    if ((Flags & 0x30) == 0x30 && (A.X * B.X + A.Y * B.Y) > 0.001f && !Test(EdgePlane(A, B, FVector(0.f, 0.f, 1.f))))
                        return 0;
                }
            return 1;
        }
    };

    // 0x0017bbab. a box check against a model: separating axes between the box and each leaf's convex hull
    // (names invented).
    struct FPointCheckInfo : FPointCheckInfoBase
    {
        FVector       Location;
        FLOAT         BestDist;

        FPointCheckInfo(FCheckResult& InHit, UModel* InModel, AActor* InOwner, const FVector& InLocation, const FVector& InExtent, FLOAT InFlags)
            : FPointCheckInfoBase(InHit, InModel, InOwner, InExtent, InFlags), Location(InLocation), BestDist(100000.f)
        {
        }

        // 0x0017acca. false when the plane separates the box from the hull; the nearest touching plane is the hit.
        UBOOL TestPlane(const FPlane& Plane, INT Item)
        {
            const FLOAT PushOut = Abs(Extent.X * Plane.X) + Abs(Extent.Y * Plane.Y) + Abs(Extent.Z * Plane.Z);
            const FLOAT Dist = (Location | Plane) - Plane.W;
            if (Dist > 0.f && Dist < BestDist)
            {
                if (PushOut <= Dist)
                    return 0;
                BestDist = Dist;
                Hit->Location = Location + FVector(Plane.X, Plane.Y, Plane.Z) * 1.02f * (PushOut - Dist);
                Hit->Normal = Plane;
                Hit->Actor = Owner;
                Hit->Primitive = Model;
                Hit->Item = Item;
                Hit->Time = 0.f;
            }
            return PushOut > Dist;
        }

        // 0x0017bbf4. false when the box touches solid space below iNode.
        UBOOL BoxCheck(INT iParent, INT iNode, UBOOL Outside)
        {
            UBOOL Result = 1;
            for (;;)
            {
                if (iNode == INDEX_NONE)
                {
                    if (Outside)
                        return Result;
                    const FBspNode& Leaf = Model->Nodes[iParent];
                    if (Leaf.iCollisionBound == INDEX_NONE)
                        return Result;
                    GatherHull(Leaf);
                    for (INT i = 0; i < NumHullPlanes; i++)
                        if (!TestPlane(HullPlanes[i], HullNodes[i] & ~0x40000000))
                            return Result;
                    FPlane Faces[6];
                    GetHullFaces(Faces);
                    for (INT i = 0; i < 6; i++)
                        if (!TestPlane(Faces[i], INDEX_NONE))
                            return Result;
                    if (!TestHullEdges([this](const FPlane& Plane) { return TestPlane(Plane, INDEX_NONE); }))
                        return Result;
                    return 0;
                }

                const FBspNode& Node = Model->Nodes[iNode];
                const FPlane Plane = NodePlane(iNode, Node);
                const FLOAT PushOut = Abs(Plane.X * Extent.X * 1.1f) + Abs(Plane.Y * Extent.Y * 1.1f) + Abs(Plane.Z * Extent.Z * 1.1f);
                const FLOAT Dist = (Location | Plane) - Plane.W;
                if (Dist > 0.f - PushOut && !BoxCheck(iNode, Node.iChild[1], Node.ChildOutside(1, Outside, ExtraNodeFlags)))
                    Result = 0;
                Outside = Node.ChildOutside(0, Outside, ExtraNodeFlags);
                iParent = iNode;
                iNode = Node.iChild[0];
                if (Dist > PushOut)
                    return Result;
            }
        }
    };

    // 0x0017e8eb. a box moving along a line against a model: the same separating axes, each clipping the part of the
    // line the box can travel (names invented).
    struct FLineCheckInfo : FPointCheckInfoBase
    {
        // the time the box enters and leaves the hull, and the plane it enters through
        FVector       HitNormal;
        FLOAT         T0;
        FLOAT         T1;
        FVector       End;
        FVector       Start;
        FVector       Dir;
        FLOAT         Length;
        UBOOL         bHit;

        FLineCheckInfo(FCheckResult& InHit, UModel* InModel, AActor* InOwner, const FVector& InEnd, const FVector& InStart, const FVector& InExtent, DWORD InFlags)
            : FPointCheckInfoBase(InHit, InModel, InOwner, InExtent, static_cast<FLOAT>(InFlags)), HitNormal(0.f, 0.f, 0.f), T0(0.f), T1(0.f),
              End(InEnd), Start(InStart), Dir(InEnd - InStart), Length(Dir.Size()), bHit(0)
        {
        }

        // 0x0017b60b. narrows the times the box is behind the plane; false once none are left.
        UBOOL ClipPlane(const FPlane& Plane)
        {
            const FLOAT PushOut = Abs(Extent.Z * Plane.Z) + Abs(Extent.Y * Plane.Y) + Abs(Plane.X * Extent.X);
            const FLOAT DistStart = (Start | Plane) - Plane.W;
            const FLOAT DistEnd = (End | Plane) - Plane.W;
            FLOAT Dist = DistStart - PushOut;
            // starting just inside, moving in
            if (DistEnd < DistStart && 0.f - PushOut <= Dist && Dist < 0.f)
                Dist = 0.f;
            const FLOAT Denom = DistStart - DistEnd;
            const FLOAT T = Dist / Denom;
            if (Denom >= -1e-5f)
            {
                if (Denom > 1e-5f)
                {
                    if (T > T0)
                    {
                        T0 = T;
                        HitNormal = Plane;
                    }
                }
                else if (PushOut < DistStart && PushOut < DistEnd)
                {
                    // parallel and outside
                    return 0;
                }
            }
            else if (T < T1)
            {
                T1 = T;
            }
            return T0 < T1;
        }

        // 0x0017e9f5. walks the nodes the swept box touches, nearer side first, and clips against each solid leaf's hull.
        void BoxLineCheck(INT iParent, INT iNode, UBOOL Outside)
        {
            while (iNode != INDEX_NONE)
            {
                const FBspNode& Node = Model->Nodes[iNode];
                const FPlane Plane = NodePlane(iNode, Node);
                const FLOAT DistStart = (Start | Plane) - Plane.W;
                const FLOAT DistEnd = (End | Plane) - Plane.W;
                const FLOAT PushOut = Abs(Extent.X * 1.1f * Plane.X) + Abs(Extent.Y * 1.1f * Plane.Y) + Abs(Extent.Z * 1.1f * Plane.Z);
                const UBOOL bTouches[2] = { DistStart <= PushOut || DistEnd <= PushOut, 0.f - PushOut <= DistStart || 0.f - PushOut <= DistEnd };
                const INT Near = DistEnd <= DistStart;
                if (bTouches[Near])
                    BoxLineCheck(iNode, Node.iChild[Near], Node.ChildOutside(Near, Outside));
                if (!bTouches[1 - Near])
                    return;
                Outside = Node.ChildOutside(1 - Near, Outside);
                iParent = iNode;
                iNode = Node.iChild[1 - Near];
            }

            const FBspNode& Leaf = Model->Nodes[iParent];
            if (Outside || Leaf.iCollisionBound == INDEX_NONE)
                return;
            GatherHull(Leaf);
            T0 = -1.f;
            T1 = Hit->Time;
            HitNormal = FVector(0.f, 0.f, 0.f);
            for (INT i = 0; i < NumHullPlanes; i++)
                if (!ClipPlane(HullPlanes[i]))
                    return;
            FPlane Faces[6];
            GetHullFaces(Faces);
            for (INT i = 0; i < 6; i++)
                if (!ClipPlane(Faces[i]))
                    return;
            if (!TestHullEdges([this](const FPlane& Plane) { return ClipPlane(Plane); }))
                return;
            if (T0 <= -1.f || T1 <= T0 || T1 <= 0.f)
                return;
            Hit->Time = T0;
            Hit->Normal = HitNormal;
            Hit->Actor = Owner;
            Hit->Primitive = Model;
            Hit->Material = Model->Surfs[Leaf.iSurf].Material;
            Hit->TypeOfMaterial = HitTypeOfMaterial(Hit->Actor, Hit->Material);
            bHit = 1;
        }
    };

    // 0x004ab46c. set once a line check has crossed solid space (name invented).
    UBOOL GLineCheckHitSolid = 0;

    // 0x0017afbf. a line against the model's planes, moved to the owner when it has matrices: splits the line at each
    // plane it crosses and stops at the first solid leaf. iParent is the last plane crossed (name invented).
    UBOOL LineCheckPoint(FCheckResult& Result, UModel* Model, const FMatrix* ToWorld, const FMatrix* ToWorldTA, INT iParent, INT iNode,
        const FVector& End, const FVector& Start, UBOOL Outside, DWORD ExtraNodeFlags, FOwnedModel* Owned = nullptr, bool bMirror = false)
    {
        FVector Mid = Start;
        while (iNode != INDEX_NONE)
        {
            const FBspNode& Node = Model->Nodes[iNode];
            FLOAT DistStart;
            FLOAT DistEnd;
            if (!ToWorld || !ToWorldTA)
            {
                DistStart = (Mid | Node.Plane) - Node.Plane.W;
                DistEnd = (End | Node.Plane) - Node.Plane.W;
            }
            else
            {
                // port: a static owner's planes come from its cache
                FPlane Plane;
                if (!Owned)
                    Plane = TransformPlane(*ToWorld, *ToWorldTA, bMirror, Node.Plane);
                else
                {
                    if (!Owned->HavePlane[iNode])
                    {
                        Owned->Planes[iNode] = TransformPlane(*ToWorld, *ToWorldTA, bMirror, Node.Plane);
                        Owned->HavePlane[iNode] = 1;
                    }
                    Plane = Owned->Planes[iNode];
                }
                DistStart = (Mid | Plane) - Plane.W;
                DistEnd = (End | Plane) - Plane.W;
            }
            if (DistStart > -0.001f && DistEnd > -0.001f)
            {
                Outside = Outside || Node.IsCsg(ExtraNodeFlags & ~0x10);
                iNode = Node.iChild[1];
            }
            else if (DistStart < 0.001f && DistEnd < 0.001f)
            {
                Outside = Outside && !Node.IsCsg(ExtraNodeFlags & ~0x10);
                iNode = Node.iChild[0];
            }
            else
            {
                const FVector Middle = Mid + (Mid - End) * (DistStart / (DistEnd - DistStart));
                const INT IsFront = DistStart > 0.f;
                if (!LineCheckPoint(Result, Model, ToWorld, ToWorldTA, iParent, Node.iChild[IsFront], Middle, Mid,
                        Node.ChildOutside(IsFront, Outside, ExtraNodeFlags), ExtraNodeFlags, Owned, bMirror))
                    return 0;
                Outside = Node.ChildOutside(1 - IsFront, Outside, ExtraNodeFlags);
                Mid = Middle;
                iParent = iNode;
                iNode = Node.iChild[1 - IsFront];
            }
        }
        if (Outside)
        {
            GLineCheckHitSolid = 1;
            return Outside;
        }
        if (!GLineCheckHitSolid && (ExtraNodeFlags & 0x10))
            return 1;
        Result.Location = Mid;
        Result.Primitive = Model;
        Result.Item = iParent;
        // port: the xbox reads the node before this check
        if (iParent == INDEX_NONE)
            return 0;
        const FBspNode& Node = Model->Nodes[iParent];
        Result.Normal = Node.Plane;
        const FBspSurf& Surf = Model->Surfs[Node.iSurf];
        Result.Material = Surf.Material;
        Result.TypeOfMaterial = HitTypeOfMaterial(Surf.Actor, Surf.Material);
        return 0;
    }

    // 0x0017b754. the node, from iNode along its coplanar list, whose polygon holds the point (name invented).
    INT FindNodeAt(UModel* Model, INT iNode, const FVector& Point)
    {
        for (; iNode != INDEX_NONE; iNode = Model->Nodes[iNode].iPlane)
        {
            const FBspNode& Node = Model->Nodes[iNode];
            if (!Node.NumVertices)
                continue;
            const FVector Normal = Model->Surfs[Node.iSurf].Plane;
            FVector Prev = Model->Points[Model->Verts[Node.iVertPool + Node.NumVertices - 1].pVertex];
            FLOAT PrevSide = 0.f;
            INT i = 0;
            for (; i < Node.NumVertices; i++)
            {
                const FVector& Vertex = Model->Points[Model->Verts[Node.iVertPool + i].pVertex];
                const FVector SideNormal = Normal ^ (Vertex - Prev);
                const FLOAT Side = (Point | SideNormal) - (SideNormal | Vertex);
                if ((Side < 0.f && PrevSide > 0.f) || (Side > 0.f && PrevSide < 0.f))
                    break;
                Prev = Vertex;
                PrevSide = Side;
            }
            if (i >= Node.NumVertices)
                return iNode;
        }
        return INDEX_NONE;
    }
}

// returns 0 when the point or box is inside the model's solid space
UBOOL UModel::PointCheck(FCheckResult& Result, AActor* Owner, const FVector& Location, const FVector& Extent, DWORD ExtraNodeFlags)
{
    Result.Normal = FVector(0, 0, 0);
    Result.Location = Location;
    Result.Primitive = this;
    Result.Actor = Owner;
    Result.Time = 0.f;
    UBOOL Outside = RootOutside;
    if (Nodes.Num() == 0)
        return Outside;

    if (!Extent.IsZero())
    {
        FPointCheckInfo Info(Result, this, Owner, Location, Extent, static_cast<FLOAT>(ExtraNodeFlags));
        return Info.BoxCheck(0, 0, Outside);
    }

    // walk down the tree with the planes moved to where the owner is
    const FMatrix ToWorld = Owner ? Owner->LocalToWorld() : FMatrix::Identity;
    const FMatrix ToWorldTA = ToWorld.TransposeAdjoint();
    const FLOAT Det = ToWorld.Determinant();
    INT iNode = 0;
    INT IsFront = 0;
    INT iPrevNode;
    do
    {
        const FBspNode& Node = Nodes[iNode];
        FVector Normal = ToWorldTA.TransformNormal(Node.Plane).SafeNormal();
        if (Det < 0.f)
            Normal = Normal * -1.f;
        const FVector Base = ToWorld.TransformFVector(Node.Plane * Node.Plane.W);
        IsFront = ((Location | Normal) - (Base | Normal)) > 0.f;
        Outside = Node.ChildOutside(IsFront, Outside);
        iPrevNode = iNode;
        iNode = Node.iChild[IsFront];
    } while (iNode != INDEX_NONE);
    Result.Item = IsFront + iPrevNode * 2;
    return Outside;
}

// returns 0 when the line or swept box hits the model's solid space
UBOOL UModel::LineCheck(FCheckResult& Result, AActor* Owner, const FVector& End, const FVector& Start, const FVector& Extent, DWORD ExtraNodeFlags, DWORD TraceFlags)
{
    // the level's own bsp has no owner
    FPortZone PortZone(Owner ? PZ_LineModel : PZ_LineBsp);
    if (!Nodes.Num())
        return RootOutside;

    if (!Extent.IsZero())
    {
        Result.Time = 2.f;
        FLineCheckInfo Info(Result, this, Owner, End, Start, Extent, ExtraNodeFlags);
        Info.BoxLineCheck(0, 0, RootOutside);
        if (Info.bHit)
        {
            // back off 0.1 units, or up to 4 on short moves
            const FLOAT Inverse = 1.f / Info.Length;
            FLOAT BackOff = Inverse * 0.1f;
            if (BackOff <= 0.1f)
                BackOff = Min(Inverse * 4.f, 0.1f);
            Result.Time = Clamp(Result.Time - BackOff, 0.f, 1.f);
            Result.Location = Start + (End - Start) * Result.Time;
            if (Result.Time != 1.f)
                return 0;
        }
        return 1;
    }

    GLineCheckHitSolid = 0;
    FMatrix ToWorld;
    FMatrix ToWorldTA;
    if (Owner)
    {
        ToWorld = Owner->LocalToWorld();
        ToWorldTA = ToWorld.TransposeAdjoint();
    }
    if (const UBOOL Clear = LineCheckPoint(Result, this, Owner ? &ToWorld : nullptr, Owner ? &ToWorldTA : nullptr, 0, 0, End, Start, RootOutside,
            ExtraNodeFlags, Owner ? OwnedModelFor(Owner, this, ToWorld) : nullptr, Owner && ToWorld.Determinant() < 0.f))
        return Clear;

    // back off half a unit
    const FVector Dir = End - Start;
    const FLOAT DirSizeSquared = Dir.SizeSquared();
    Result.Time = ((Result.Location - Start) | Dir) / DirSizeSquared;
    Result.Time = Clamp(Result.Time - 0.5f / Dir.Size(), 0.f, 1.f);
    Result.Location = Start + Dir * Result.Time;
    Result.Actor = Owner;
    // TRACE_Material
    if (TraceFlags & 0x1000)
    {
        Result.Material = nullptr;
        Result.Item = FindNodeAt(this, Result.Item, Result.Location);
        if (Result.Item != INDEX_NONE)
            Result.Material = Surfs[Nodes[Result.Item].iSurf].Material;
        Result.TypeOfMaterial = HitTypeOfMaterial(Owner, Result.Material);
    }
    if (Owner)
    {
        Result.Normal = ToWorldTA.TransformNormal(Result.Normal);
        if (Owner->DrawScale != 1.f || Owner->DrawScale3D != FVector(1.f, 1.f, 1.f))
            Result.Normal = Result.Normal.SafeNormal();
    }
    if ((Result.Normal | (FVector(0.f, 0.f, 0.f) - Dir)) < 0.f)
        Result.Normal = FVector(0.f, 0.f, 0.f) - Result.Normal;
    return 0;
}

// ---------------------------------------------------------------------------------------------- polys

// 0x0009d490
void UPolys::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    if (Ar.IsTrans())
        return;
    if (Ar.Ver() >= 139)
    {
        Ar << Polys;
        return;
    }
    // older packages store the count twice as plain ints and load into zeroed polys
    Polys.CountBytes(Ar);
    INT Num = Polys.Num();
    INT Max = Num;
    Ar << Num << Max;
    if (Ar.IsLoading())
        Polys.Set(Num);
    for (INT i = 0; i < Polys.Num(); i++)
        Ar << Polys[i];
}

namespace
{
    // 0x004ab470. the nodes of the model FastLineCheck is walking.
    FBspNode* GFastLineNodes;

    // 0x0017ae2e. walks the side of Start; where the line crosses a plane, the far part is checked first in the
    // child on End's side. a sign bit set counts as behind, so -0 is behind.
    BYTE FastLineCheckNode(INT iNode, const FVector& End, const FVector& Start, BYTE Outside)
    {
        FVector Point = End;
        while (iNode != INDEX_NONE)
        {
            const FBspNode& Node = GFastLineNodes[iNode];
            const FLOAT DistStart = (Node.Plane | Start) - Node.Plane.W;
            const BYTE bNotCsg = Node.NodeFlags & 1;
            const INT StartFront = !std::signbit(DistStart);
            const FLOAT DistPoint = (Node.Plane | Point) - Node.Plane.W;
            const INT PointFront = !std::signbit(DistPoint);
            if (StartFront != PointFront)
            {
                const FVector Middle = Start + (Point - Start) * (DistStart / (DistStart - DistPoint));
                if (!FastLineCheckNode(Node.iChild[PointFront], Middle, Point, ((PointFront ^ Outside) & bNotCsg) ^ PointFront))
                    return 0;
                Point = Middle;
            }
            Outside = ((StartFront ^ Outside) & bNotCsg) ^ StartFront;
            iNode = Node.iChild[StartFront];
        }
        return Outside;
    }
}

// 0x0017af88
UBOOL UModel::FastLineCheck(const FVector& End, const FVector& Start)
{
    GFastLineNodes = static_cast<FBspNode*>(Nodes.GetData());
    if (!Nodes.Num())
        return RootOutside;
    return FastLineCheckNode(0, End, Start, static_cast<BYTE>(RootOutside));
}

// 0x000ab8a2
void UModel::ShrinkModel()
{
    Vectors.Shrink();
    Points.Shrink();
    Verts.Shrink();
    Nodes.Shrink();
    Surfs.Shrink();
    if (Polys)
        Polys->Polys.Shrink();
    Unknown94.Shrink();
    LeafHulls.Shrink();
}

void FPoly::Reverse()
{
    Normal = Normal * -1.f;
    const INT Count = Vertices.Num();
    for (INT i = 0; i < Count / 2; i++)
    {
        const FVector Temp = Vertices[i];
        Vertices[i] = Vertices[Count - i - 1];
        Vertices[Count - i - 1] = Temp;
    }
}

FLOAT FPoly::Area() const
{
    FLOAT Total = 0.f;
    if (Vertices.Num() > 2)
    {
        FVector Side = Vertices[1] - Vertices[0];
        for (INT i = 2; i < Vertices.Num(); i++)
        {
            const FVector Next = Vertices[i] - Vertices[0];
            const FVector Cross = Side ^ Next;
            Total += sqrtf(Cross | Cross);
            Side = Next;
        }
    }
    return Total;
}

INT FBspVertexStream::GetComponents(FVertexComponent* Components)
{
    Components[0].Type = CT_Float3;
    Components[0].Function = FVF_Position;
    Components[1].Type = CT_PackedNormal;
    Components[1].Function = FVF_Normal;
    Components[2].Type = CT_Float2;
    Components[2].Function = FVF_TexCoord0;
    Components[3].Type = CT_Float2;
    Components[3].Function = FVF_TexCoord1;
    return 4;
}

void FBspVertexStream::GetStreamData(void* Dest)
{
    memcpy(Dest, Vertices.GetData(), Vertices.Num() * sizeof(FBspVertex));
}

// 0x000ab858
void UModel::Rename(const TCHAR* NewName, UObject* NewOuter)
{
    if (NewOuter && Polys && Polys->GetOuter() == GetOuter())
        Polys->Rename(*Polys->GetFName(), NewOuter);
    Super::Rename(NewName, NewOuter);
}

// 0x0002df5e
FCoords AActor::ToLocal() const
{
    FCoords Result = GMath.UnitCoords / Rotation;
    Result.Origin = Result.Origin + Location;
    return Result;
}

// 0x000300af
FCoords ABrush::ToLocal() const
{
    FCoords Result = GMath.UnitCoords;
    Result.Origin = Result.Origin - PrePivot;
    Result = Result / Rotation;
    Result.Origin = Result.Origin + Location;
    return Result;
}

// 0x0003099f
FCoords ABrush::ToWorld() const
{
    FCoords Result = AActor::ToWorld();
    Result.Origin = Result.Origin + PrePivot;
    return Result;
}

// port: forgets the static owners' collision caches, before a level change frees their models
void PortFlushOwnedModels()
{
    GOwnedModels.clear();
}
