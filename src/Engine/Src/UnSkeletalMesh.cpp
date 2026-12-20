#include <cfloat>

#include "EngineClasses.h"
#include "UnPushBuffer.h"
#include "UnRender.h"
#include "Karma.h"
#include "UnEngineGlobals.h"
#include "PortProfile.h"

// ---------------------------------------------------------------------------------------------- old formats

namespace
{
    // faces before lod mesh version 2, with a uv per corner
    struct FLodMeshLegacyFace
    {
        _WORD Wedges[3];
        FLOAT UVs[3][2];
        INT   Unknown20;
        INT   Unknown24;

        // 0x0003fa26
        friend FArchive& operator<<(FArchive& Ar, FLodMeshLegacyFace& F)
        {
            Ar << F.Wedges[0] << F.Wedges[1] << F.Wedges[2];
            for (INT i = 0; i < 3; i++)
                Ar << F.UVs[i][0] << F.UVs[i][1];
            return Ar << F.Unknown20 << F.Unknown24;
        }
    };

    // read and dropped by packages before version 138
    struct FSkeletalMeshLegacy14
    {
        FName   Name;
        FVector Unknown4;
        INT     Unknown10;

        // 0x00042782
        friend FArchive& operator<<(FArchive& Ar, FSkeletalMeshLegacy14& L)
        {
            return Ar << L.Name << L.Unknown4 << L.Unknown10;
        }
    };

    struct FSkeletalMeshLegacy1C
    {
        FName   Name;
        FVector Unknown4;
        FVector Unknown10;

        // 0x000427b1
        friend FArchive& operator<<(FArchive& Ar, FSkeletalMeshLegacy1C& L)
        {
            return Ar << L.Name << L.Unknown4 << L.Unknown10;
        }
    };

    // influence dwords of a skin entry, at most 3
    DWORD SkinInfluenceCount(DWORD Tag)
    {
        const DWORD Num = (Tag & 7) + 1;
        return Num > 3 ? 3 : Num;
    }

    // a group of skin entries with the same number of influences in PackSkinData
    struct FSkinGroup
    {
        INT Count;
        INT Start;
        INT Next;
        INT NextOrder;
        INT Size;
    };

    // the entries that refer back to one weighted entry in PackSkinData
    struct FSkinLink
    {
        SWORD        Count;
        SWORD        Indices[15];
        const DWORD* Entries[15];
    };

    // 0x00050be9. rewrites a lod model's skin data into groups by influence count, each group headed by its
    // count, and puts the points in the order of the new entries. an entry is a header dword with the
    // influence count in bits 28 to 30, more influence dwords, and two dwords of data. a top nibble of 15
    // marks a link to an earlier entry instead, by its position in the data divided by 6.
    // port: the xbox's two counting passes step over at most 3 influences of an entry while its writing pass steps
    // over all of them, so an entry with more made them count entries that are not there. that wrote past the end of
    // the points. every pass here steps over all of them.
    void PackSkinData(TArray<DWORD>& SkinData, TArray<FSkinPoint>* Points)
    {
        FSkinGroup Groups[10];
        memset(Groups, 0, sizeof(Groups));
        for (INT g = 0; g < 10; g++)
            Groups[g].Next = -1;

        TArray<FSkinLink> Links;
        Links.AddZeroed(3000);

        // count the entries in each group and gather the links
        const DWORD* Data = SkinData.GetData();
        const DWORD* P = Data;
        INT Entry = 0;
        INT MaxLinks = 0;
        while (*P != 0xffffffff)
        {
            const DWORD Tag = *P >> 28;
            if (Tag == 15)
            {
                FSkinLink& Link = Links[(*P & 0x0fffffff) / 6];
                Link.Indices[Link.Count] = static_cast<SWORD>(Entry);
                Link.Entries[Link.Count] = P;
                Link.Count++;
                if (MaxLinks < Link.Count)
                    MaxLinks = Link.Count;
                P += 1;
            }
            else
            {
                const DWORD Num = SkinInfluenceCount(Tag);
                Groups[Num].Count++;
                P += (Tag & 7) + 1;
            }
            P += 2;
            Entry++;
        }

        // the size of each group
        INT NumOut = 0;
        const FSkinLink* Link = Links.GetData();
        for (P = Data; *P != 0xffffffff; P += 2)
        {
            const DWORD Value = *P;
            const DWORD Tag = Value >> 28;
            INT Group;
            INT Size;
            if (Tag == 15)
            {
                Group = 9;
                Size = 0;
                P += 1;
            }
            else
            {
                const DWORD Num = SkinInfluenceCount(Tag);
                Size = (Num >> 1) * 4 + 4;
                if (static_cast<INT>(Value) < 0)
                {
                    Size += Link->Count * 12 + 4;
                    Link++;
                }
                Size += 8;
                NumOut++;
                P += (Tag & 7) + 1;
                Group = Num;
            }
            Groups[Group].Size += Size;
        }

        // place the groups after the two header dwords
        DWORD Offset = 8;
        INT First = 0;
        for (INT g = 0; g < 10; g++)
        {
            if (Groups[g].Count)
            {
                Groups[g].Size += 4;
                Groups[g].NextOrder = First;
                First += Groups[g].Count;
                Groups[g].Start = Offset >> 2;
                Groups[g].Next = Offset >> 2;
                Offset += Groups[g].Size;
            }
        }
        const DWORD TotalBytes = Offset + 4;
        const INT TotalDwords = TotalBytes >> 2;
        TArray<DWORD> Out;
        Out.AddZeroed(TotalDwords);

        for (INT g = 0; g < 10; g++)
        {
            if (Groups[g].Count)
            {
                const DWORD Header = g == 9 ? (Groups[9].Count & 0xffff) : ((Groups[g].Count & 0xffff) | (g << 16));
                Out[Groups[g].Next++] = Header;
            }
        }

        // write each entry into its group
        TArray<INT> Order;
        Order.AddZeroed(NumOut);
        INT OutIndex = 0;
        Entry = 0;
        Link = Links.GetData();
        P = Data;
        while (*P != 0xffffffff)
        {
            DWORD Value = *P;
            const DWORD Tag = Value >> 28;
            if (Tag == 15)
            {
                P += 1;
                Entry++;
            }
            else
            {
                const DWORD FullNum = (Tag & 7) + 1;
                const DWORD Num = SkinInfluenceCount(Tag);
                FSkinGroup& Group = Groups[Num];
                BYTE* Dest = reinterpret_cast<BYTE*>(&Out[Group.Next]);
                const UBOOL Linked = static_cast<INT>(Value) < 0;
                *reinterpret_cast<_WORD*>(Dest) = static_cast<_WORD>(Entry) | (Linked ? 0x8000 : 0);
                Order[Group.NextOrder++] = OutIndex;

                // each influence becomes a byte of its bits 20 and up and a byte of its low 12 bits over 6
                _WORD* W = reinterpret_cast<_WORD*>(Dest + 2);
                for (DWORD i = 0; i < Num; i++)
                {
                    P++;
                    *W++ = static_cast<_WORD>((((Value & 0xfff) / 6) << 8) | ((Value >> 20) & 0xff));
                    Value = *P;
                }
                P += FullNum - Num;
                if (!(Num & 1))
                    *W++ = 0;

                DWORD* D = reinterpret_cast<DWORD*>(W);
                D[0] = P[0];
                D[1] = P[1];
                D += 2;
                if (Linked)
                {
                    *D++ = Link->Count;
                    for (INT i = 0; i < Link->Count; i++)
                    {
                        D[0] = Link->Indices[i];
                        D[1] = Link->Entries[i][1];
                        D[2] = Link->Entries[i][2];
                        D += 3;
                    }
                    Link++;
                }
                Group.Next += static_cast<INT>((reinterpret_cast<BYTE*>(D) - Dest) >> 2);
                Entry++;
                OutIndex++;
            }
            P += 2;
        }

        if (Points)
        {
            TArray<FSkinPoint> Sorted;
            Sorted.AddZeroed(NumOut);
            for (INT i = 0; i < NumOut; i++)
                Sorted[i] = (*Points)[Order[i]];
            memcpy(Points->GetData(), Sorted.GetData(), NumOut * sizeof(FSkinPoint));
        }

        Out[0] = TotalBytes;
        Out[1] = Entry;
        Out[Out.Num() - 1] = 0x12345678;
        SkinData.Empty();
        SkinData.AddZeroed(TotalDwords);
        memcpy(SkinData.GetData(), Out.GetData(), Out.Num() * sizeof(DWORD));
    }
}

// ---------------------------------------------------------------------------------------------- mesh data

// 0x001675b5. the lazy array at 0x13c on the xbox is also loaded here; the repo does not declare it.
void USkeletalMesh::ConvertLegacyData()
{
    Points.Load();
    RawFaces.Load();
    RawWedges.Load();
    RawInfluences.Load();
    Unknown18C.Load();
    Unknown1A0.Load();
    Points.Empty();
    RawFaces.Empty();
    RawWedges.Empty();
    RawInfluences.Empty();
    Unknown18C.Empty();
    Unknown1A0.Empty();

    const INT NumLevels = Min(Unknown1D8.Num(), 7);
    for (INT Level = 0; Level < NumLevels; Level++)
    {
        FSkeletalMeshUnknown1D8& Entry = Unknown1D8[Level];
        INT Source = Entry.Unknown8;
        for (INT Point = 0; Point < Entry.Unknown0.Num(); Point++)
        {
            for (INT Influence = 0; Influence <= Level; Influence++)
            {
                const FSkeletalMeshUnknown1E0& From = Unknown1E0[Source++];
                FVertInfluence Out;
                Out.PointIndex = Entry.Unknown0[Point];
                Out.BoneIndex = From.Unknown2;
                Out.Weight = Level == 0 ? 1.f : static_cast<FLOAT>(From.Unknown0) * 1.5259021893143654e-05f;
                if (Out.BoneIndex >= RefSkeleton.Num())
                {
                    if (Level == 0)
                        GLog->Logf(TEXT("Spurious bone index on single influence bone: %i weight %f "), Out.BoneIndex, 1.0);
                    else
                        GLog->Logf(TEXT("Spurious bone index on %i th influence bone: %i weight %f "), Point, Out.BoneIndex, static_cast<DOUBLE>(Out.Weight));
                    Out.BoneIndex = 0;
                    Out.Weight = 0.f;
                }
                RawInfluences.AddItem(Out);
            }
        }
    }

    for (INT i = 0; i < Faces.Num(); i++)
    {
        FSkelMeshFace Face;
        Face.Wedges[0] = Faces[i].Wedges[0];
        Face.Wedges[1] = Faces[i].Wedges[1];
        Face.Wedges[2] = Faces[i].Wedges[2];
        Face.MaterialIndex = static_cast<BYTE>(Faces[i].MaterialIndex);
        Face.Unknown7 = 0;
        Face.SmoothingGroups = 1;
        RawFaces.AddItem(Face);
    }
    for (INT i = 0; i < Wedges.Num(); i++)
        RawWedges.AddItem(Wedges[i]);
    for (INT i = 0; i < Unknown1D0.Num(); i++)
        Points.AddItem(Unknown1D0[i]);
    for (INT i = 0; i < UnknownA4.Num(); i++)
        Unknown18C.AddItem(UnknownA4[i]);
    for (INT i = 0; i < Unknown94.Num(); i++)
        Unknown1A0.AddItem(Unknown94[i]);

    Faces.Empty();
    Wedges.Empty();
    Unknown1D0.Empty();
    UnknownA4.Empty();
    Unknown1D8.Empty();
    Unknown1E0.Empty();
    Unknown288.Empty();
}

// 0x00041bfd
FArchive& operator<<(FArchive& Ar, FSkelMeshSection& S)
{
    Ar << S.MaterialIndex << S.Unknown2 << S.Unknown4 << S.Unknown6 << S.Unknown8;
    Ar << S.UnknownC << S.UnknownE << S.Unknown10 << S.Unknown12;
    if (S.Unknown1C)
        static_cast<FCompiledPushBuffer*>(S.Unknown1C)->Serialize(Ar);
    return Ar;
}

// 0x00047dfd
FArchive& operator<<(FArchive& Ar, FSkinVertexStream& S)
{
    S.FRenderResource::Serialize(Ar);
    if (!Ar.IsPersistent())
    {
        UObject* Skipped = nullptr;
        Ar << Skipped;
    }
    Ar << S.Revision;
    INT Skipped1 = 0;
    INT Skipped2 = 0;
    Ar << Skipped1 << Skipped2;
    SerializeStreamData(Ar, S.Vertices);
    return Ar;
}

// 0x0005132d
FArchive& operator<<(FArchive& Ar, FStaticLODModel& M)
{
    if (Ar.IsSaving())
        M.Unknown0 = 1;
    if (Ar.Ver() < 146)
    {
        if (Ar.IsLoading())
            M.Unknown0 = 0;
    }
    else
    {
        Ar << M.Unknown0;
        if (Ar.Ver() < 150)
            M.Unknown0 = 0;
    }

    Ar << M.SkinData;
    Ar << M.SkinPoints;
    Ar << M.Unknown14;
    Ar << M.Sections;
    Ar << M.Sections2;
    Ar << M.IndexBuffer;
    Ar << M.IndexBuffer2;
    Ar << M.VertexStream;
    M.Influences.Serialize(Ar);
    M.Wedges.Serialize(Ar);
    M.Faces.Serialize(Ar);
    M.Points.Serialize(Ar);
    // with lazy loading on, the raw data is never loaded at all
    if (Ar.IsLoading() && !Ar.ArUnknown16 && GLazyLoad)
    {
        Ar.DetachLazyLoader(&M.Influences);
        Ar.DetachLazyLoader(&M.Wedges);
        Ar.DetachLazyLoader(&M.Faces);
        Ar.DetachLazyLoader(&M.Points);
    }
    Ar << M.UnknownC8 << M.UnknownCC << M.UnknownD0 << M.UnknownD4 << M.UnknownD8 << M.UnknownDC;
    if (!Ar.IsPersistent())
        Ar << M.Unknown70;

    if (Ar.IsLoading() && !Ar.ArUnknown16 && M.SkinData.Num())
    {
        PackSkinData(M.SkinData, &M.SkinPoints);
        M.Unknown0 = 1;
    }
    return Ar;
}

// 0x00047e62
FArchive& operator<<(FArchive& Ar, FMeshAnimLinkup& L)
{
    if (Ar.Ver() < 152)
        L.Unknown0 = 1;
    else
        Ar << L.Unknown0;
    // a cleared flag drops the animation reference
    if (!L.Unknown0)
    {
        Ar.ArSkipObjectRefs = true;
        Ar << L.Anim;
        Ar.ArSkipObjectRefs = false;
    }
    else
    {
        Ar << L.Anim;
    }
    if (!Ar.IsPersistent())
        Ar << L.BoneMap;
    return Ar;
}

// 0x0004a812
void FMeshAnimLinkup::Setup(USkeletalMesh* Mesh)
{
    const INT NumBones = Mesh->RefSkeleton.Num();
    if (BoneMap.Num() == NumBones || !Anim)
        return;

    INT Matched = 0;
    BoneMap.Empty(NumBones);
    BoneMap.AddZeroed(NumBones);
    for (INT i = 0; i < NumBones; i++)
    {
        BoneMap[i] = INDEX_NONE;
        for (INT j = 0; j < Anim->RefBones.Num(); j++)
        {
            if (Mesh->RefSkeleton[i].Name == Anim->RefBones[j].Name)
            {
                Matched++;
                BoneMap[i] = j;
                break;
            }
        }
    }
    if (Matched == 0)
        GLog->Logf(TEXT("Warning: Unable to match any animation tracks from [%s] to skeletal mesh [%s]."), Anim->GetName(), Mesh->GetName());
}

// ---------------------------------------------------------------------------------------------- meshes

// 0x0007bca3
void UMesh::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    if (!Ar.IsPersistent())
        Ar << *reinterpret_cast<UObject**>(&DefMeshInstance);
}

UClass* ULodMesh::MeshGetInstanceClass()
{
    return ULodMeshInstance::StaticClass();
}

// 0x000412e8
void ULodMesh::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    if (Ar.IsSaving())
        LodMeshVersion = 8;
    Ar << LodMeshVersion << Unknown5C;
    Ar << Unknown60;
    if (LodMeshVersion < 2)
    {
        TArray<FLodMeshLegacyFace> OldFaces;
        Ar << OldFaces;
    }
    Ar << Materials;
    Ar << Scale << Origin << RotOrigin;
    if (LodMeshVersion < 2)
    {
        TArray<_WORD> Skipped;
        Ar << Skipped;
    }
    Ar << Unknown94;
    Ar << Faces;
    Ar << UnknownA4;
    Ar << Wedges;
    Ar << MeshMaterials;
    Ar << UnknownBC << UnknownD0 << UnknownC0 << UnknownC4 << UnknownC8 << UnknownCC;
    if (LodMeshVersion > 2)
        Ar << UnknownE4 << UnknownE8;
    if (LodMeshVersion > 3)
        Ar << Unknown120;
    if (LodMeshVersion > 6)
        Ar << UnknownD4 << UnknownD8 << UnknownDC << UnknownE0;
}

// 0x0004ab2c
void USkeletalMesh::AddSkelAnim(UMeshAnimation* Anim, INT Flag)
{
    if (!Anim)
        return;
    for (INT i = 0; i < AnimLinkups.Num(); i++)
    {
        if (AnimLinkups[i].Anim == Anim)
            return;
    }
    FMeshAnimLinkup* Linkup = new(&AnimLinkups[AnimLinkups.AddZeroed()]) FMeshAnimLinkup;
    Linkup->Anim = Anim;
    Linkup->Unknown0 = Flag;
    Linkup->Setup(this);
}

UClass* USkeletalMesh::MeshGetInstanceClass()
{
    return USkeletalMeshInstance::StaticClass();
}

// 0x0004aa60
void USkeletalMesh::ActualizeAnimLinkups()
{
    for (INT i = 0; i < AnimLinkups.Num(); i++)
        AnimLinkups[i].Setup(this);
}

// 0x00045672
INT USkeletalMesh::MatchRefBone(FName Name, FMatrix* AliasOffset)
{
    if (Name == NAME_None)
        return -1;
    for (INT i = 0; i < AttachAliases.Num(); i++)
    {
        if (AttachAliases[i].Alias == Name)
        {
            Name = AttachAliases[i].BoneName;
            if (AliasOffset)
                *AliasOffset = AttachAliases[i].Offset;
            break;
        }
    }
    for (INT i = 0; i < RefSkeleton.Num(); i++)
    {
        if (RefSkeleton[i].Name == Name)
            return i;
    }
    return -1;
}

// 0x00051a68
void USkeletalMesh::PostLoad()
{
    UObject::PostLoad();
    MoveBone = RefSkeleton.Num() >= 1 && RefSkeleton[0].Name == FName(TEXT("Move")) ? 0 : -1;
    if (RefSkeleton.Num())
        RefSkeleton[0].ParentIndex = -1;
    // bones follow their parents, so each bone's counts are cleared before its children add to them
    for (INT i = 0; i < RefSkeleton.Num(); i++)
    {
        RefSkeleton[i].Depth = 0;
        RefSkeleton[i].NumChildren = 0;
        for (INT Parent = RefSkeleton[i].ParentIndex; Parent >= 0; Parent = RefSkeleton[Parent].ParentIndex)
        {
            RefSkeleton[i].Depth++;
            RefSkeleton[Parent].NumChildren++;
        }
    }
    if (LodMeshVersion < 2)
        ConvertLegacyData();
    if (!LODModels.Num())
    {
        GLog->Logf(TEXT("Postload-generating LOD models for mesh [%s]"), GetName());
        GenerateLodModel(0, 1.f, 1.f, 4, 0);
        GenerateLodModel(1, 0.699999988079071f, 0.5f, 1, 0);
        GenerateLodModel(2, 0.3499999940395355f, 0.30000001192092896f, 1, 0);
        GenerateLodModel(3, 0.10000000149011612f, 0.17000000178813934f, 1, 0);
    }
    // the client's skeletal detail setting drops the finest lod models
    if (GEngine && GEngine->Client && Unknown1C4 < GEngine->Client->DropLODBy && LODModels.Num() > 1)
    {
        const INT Drop = Min(GEngine->Client->DropLODBy - Unknown1C4, LODModels.Num() - 1);
        if (Drop > 0)
            LODModels.Remove(0, Drop);
        Unknown1C4 += Drop;
    }
    // both section lists of each lod model. 5 is the xbox triangle list
    for (INT Pass = 0; Pass < 2; Pass++)
    {
        for (INT i = 0; i < LODModels.Num(); i++)
        {
            FStaticLODModel& Model = LODModels[i];
            TArray<FSkelMeshSection>& List = Pass == 0 ? Model.Sections : Model.Sections2;
            FRawIndexBuffer& Buffer = Pass == 0 ? Model.IndexBuffer : Model.IndexBuffer2;
            INT First = 0;
            for (INT j = 0; j < List.Num(); j++)
            {
                FSkelMeshSection& Section = List[j];
                if (Section.Unknown12)
                {
                    // port: the pc (engine 0x10512860) compiles no push buffer here. the port's is its own copy of
                    // the section's indices, which its renderer reads back, so it draws the same triangles. it can
                    // go once the pc's USkeletalMeshInstance::Render (0x1050eaa0) is ported.
                    Section.Unknown1C = CompilePushBuffer(5, Section.Unknown12 * 3, &Buffer.Indices[First], 0);
                    First += Section.Unknown12 * 3;
                }
                else
                    Section.Unknown1C = nullptr;
            }
        }
    }
}

// 0x000455a6
const FMeshAnimSeq* USkeletalMesh::GetAnimNamed(FName Name, UBOOL bRandom)
{
    if (Name == NAME_None)
        return nullptr;
    for (INT i = 0; i < AnimLinkups.Num(); i++)
    {
        UMeshAnimation* Anim = AnimLinkups[i].Anim;
        if (!Anim)
            continue;
        if (bRandom)
        {
            for (INT j = 0; j < Anim->MultiAnims.Num(); j++)
            {
                if (Anim->MultiAnims[j].Name == Name)
                    return Anim->MultiAnims[j].SelectAnim();
            }
        }
        for (INT j = 0; j < Anim->Moves.Num(); j++)
        {
            if (Anim->Moves[j].Name == Name)
                return &Anim->Moves[j];
        }
    }
    return nullptr;
}

FVector USkeletalMesh::GetAnimRootTranslation(FName Sequence)
{
    for (INT i = 0; i < AnimLinkups.Num(); i++)
    {
        UMeshAnimation* Anim = AnimLinkups[i].Anim;
        if (!Anim)
            continue;
        for (INT j = 0; j < Anim->Moves.Num(); j++)
        {
            if (Anim->Moves[j].Name == Sequence)
                return Anim->Moves[j].RootTranslation;
        }
    }
    return FVector(0.f, 0.f, 0.f);
}

// 0x000522f6
void USkeletalMesh::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    Ar << Unknown1D0;
    Ar << RefSkeleton;
    // before version 142 every bone but the root has its rotation inverted
    if (Ar.Ver() < 142)
    {
        for (INT i = 1; i < RefSkeleton.Num(); i++)
        {
            FQuat& Q = RefSkeleton[i].Orientation;
            Q = FQuat(0.f - Q.X, 0.f - Q.Y, 0.f - Q.Z, Q.W);
        }
    }

    if (!Ar.IsLoading() || LodMeshVersion >= 5)
    {
        Ar << AnimLinkups;
        for (INT i = 0; i < AnimLinkups.Num(); i++)
        {
            if (!AnimLinkups[i].Anim)
            {
                AnimLinkups.Remove(i, 1);
                i--;
            }
        }
    }
    else
    {
        // older meshes name a single animation
        UMeshAnimation* Anim = nullptr;
        Ar << Anim;
        AddSkelAnim(Anim, 1);
    }
    Ar << Unknown1BC;
    Ar << Unknown1D8;
    Ar << Unknown1E0;

    if (Ar.Ver() < 140)
    {
        // attach aliases were three separate arrays
        TArray<FName> Aliases;
        TArray<FName> BoneNames;
        TArray<FMatrix> Offsets;
        Ar << Aliases << BoneNames << Offsets;
        const INT Count = Aliases.Num();
        if (Count < AttachAliases.Num())
            AttachAliases.Remove(Count, AttachAliases.Num() - Count);
        else
            AttachAliases.AddZeroed(Count - AttachAliases.Num());
        for (INT i = 0; i < AttachAliases.Num(); i++)
        {
            AttachAliases[i].Alias = Aliases[i];
            AttachAliases[i].BoneName = BoneNames[i];
            AttachAliases[i].Offset = Offsets[i];
        }
    }
    else
    {
        Ar << AttachAliases;
    }

    if (LodMeshVersion < 2)
    {
        TArray<FSkelMeshRigidPart> Skipped1;
        TArray<FSkelMeshRigidPart> Skipped2;
        TArray<_WORD> Skipped3;
        Ar << Skipped1 << Skipped2 << Skipped3;
    }
    else
    {
        // the raw mesh data always stays in the file until asked for
        const UBOOL SavedLazyLoad = GLazyLoad;
        GLazyLoad = 1;
        if (LodMeshVersion < 6)
            Unknown1C4 = 0;
        else
            Ar << Unknown1C4;
        Ar << LODModels;
        if (LodMeshVersion < 5)
        {
            UObject* Skipped = nullptr;
            Ar << Skipped;
        }
        Points.Serialize(Ar);
        RawWedges.Serialize(Ar);
        RawFaces.Serialize(Ar);
        RawInfluences.Serialize(Ar);
        Unknown18C.Serialize(Ar);
        Unknown1A0.Serialize(Ar);
        GLazyLoad = SavedLazyLoad;
    }

    if (LodMeshVersion > 7)
        Ar << BoundsMinPad << BoundsMaxPad;
    if (!Ar.IsPersistent())
    {
        Ar << Unknown288;
        for (INT i = 0; i < 4; i++)
            Ar << Unknown1F0[i];
        Ar << RefBasesInverse;
    }
    if (Ar.Ver() >= 120)
        Ar << Unknown124;
    // from version 133 in both builds (pc engine 0x10514080)
    if (Ar.Ver() >= 133)
    {
        Ar << KarmaProps;
        if (Ar.Ver() < 138)
        {
            TArray<FSkeletalMeshLegacy14> Skipped1;
            TArray<FSkeletalMeshLegacy1C> Skipped2;
            TArray<UObject*> Skipped3;
            Ar << Skipped1 << Skipped2 << Skipped3;
        }
    }
}

FBox USkeletalMesh::GetRenderBoundingBox(const AActor* Owner)
{
    USkeletalMeshInstance* Instance = static_cast<USkeletalMeshInstance*>(MeshGetInstance(Owner));
    FBox Box = Instance->GetRenderBoundingBox(Owner);
    if (Box.Min.X == 0.f && Box.Min.Y == 0.f && Box.Min.Z == 0.f && Box.Max.X == 0.f && Box.Max.Y == 0.f && Box.Max.Z == 0.f)
    {
        Instance->ApplyAnimation(Owner, 0);
        Box = Instance->GetRenderBoundingBox(Owner);
    }
    return Box;
}

FSphere USkeletalMesh::GetRenderBoundingSphere(const AActor* Owner)
{
    return MeshGetInstance(Owner)->GetRenderBoundingSphere(Owner);
}

FBox USkeletalMesh::GetCollisionBoundingBox(const AActor* Owner) const
{
    // a skeletal instance can keep its own box
    if (Owner->MeshInstance && Owner->MeshInstance->IsA(USkeletalMeshInstance::StaticClass()))
    {
        const USkeletalMeshInstance* Instance = static_cast<const USkeletalMeshInstance*>(Owner->MeshInstance);
        if (Instance->Unknown17A || (Instance->KSkelModels.Num() && Instance->Unknown178))
            return Instance->Unknown180;
    }
    return UPrimitive::GetCollisionBoundingBox(Owner);
}

UBOOL USkeletalMesh::PointCheck(FCheckResult& Result, AActor* Owner, const FVector& Location, const FVector& Extent, DWORD ExtraNodeFlags)
{
    // the instance is fetched and cast but not used
    MeshGetInstance(Owner);
    return UPrimitive::PointCheck(Result, Owner, Location, Extent, ExtraNodeFlags);
}

// 0x00048cfe. moves each actor attached to a bone to the bone, offset by its relative location and rotation. only
// critical attachments move while the owner has not been rendered for half a second.
void USkeletalMeshInstance::UpdateAttachments()
{
    AActor* Owner = Actor;
    for (INT i = 0; i < Owner->Attached.Num(); i++)
    {
        AActor* Other = Owner->Attached[i];
        if (!Other || Other->AttachmentBone == NAME_None)
            continue;
        if (!Other->bCriticalAttachment && !(Owner->Level->TimeSeconds - Owner->LastRenderTime < 0.5f))
            continue;
        const FMatrix World = FRotationTranslationMatrix(Other->RelativeRotation, Other->RelativeLocation) * GetBoneCoords(Other->AttachmentBone, 0);
        Other->XLevel->FarMoveActor(Other, FVector(World.M[3][0], World.M[3][1], World.M[3][2]), 0, 1, 1);
        Other->SetRotation(World.Rotator());
    }
}

// ---------------------------------------------------------------------------------------------- mesh instances

void KInitSkeletonKarma(USkeletalMeshInstance* Instance);

// 0x0007bd00. an instance still being updated is told to delete itself instead of being deleted.
UMeshInstance* UMesh::MeshGetInstance(const AActor* Owner)
{
    UMeshInstance** Instance;
    if (!Owner || Owner->bDeleteMe)
    {
        Instance = &DefMeshInstance;
        if (*Instance)
            return *Instance;
    }
    else
    {
        Instance = &const_cast<AActor*>(Owner)->MeshInstance;
        if (*Instance)
        {
            if ((*Instance)->GetActor() == Owner && (*Instance)->Mesh == this)
                return *Instance;
            if ((*Instance)->GetStatus() & 1)
                (*Instance)->SetStatus(2);
            else
                delete *Instance;
        }
    }
    UClass* InstanceClass = MeshGetInstanceClass();
    if (!InstanceClass)
        InstanceClass = UMeshInstance::StaticClass();
    *Instance = static_cast<UMeshInstance*>(StaticConstructObject(InstanceClass, GetOuter(), NAME_None, RF_Transient | RF_Public | 0x80000, nullptr, GError));
    (*Instance)->SetActor(const_cast<AActor*>(Owner));
    (*Instance)->SetMesh(this);
    return *Instance;
}

// 0x000407ee
void ULodMeshInstance::SetMesh(UMesh* InMesh)
{
    Mesh = Cast<ULodMesh>(InMesh);
}

// 0x00040811
UBOOL ULodMeshInstance::PlayAnim(const FPlayAnim& Anim)
{
    const FMeshAnimSeq* Seq = Mesh->GetAnimNamed(Anim.Sequence, 1);
    if (!Seq && Anim.Sequence != NAME_None)
    {
        // pc (engine 0x10451100): warns once for each mesh and missing sequence, keyed by the mesh's name index
        // shifted up 16 bits xor the sequence's. the xbox's (0x00040811) returns without a word.
        static TMap<DWORD, BYTE> Warned;
        const DWORD Key = (static_cast<DWORD>(Mesh->GetFName().GetIndex()) << 16) ^ static_cast<DWORD>(Anim.Sequence.GetIndex());
        if (!Warned.Find(Key))
        {
            Warned.Set(Key, 0);
            GLog->Logf(NAME_Warning, TEXT("PlayAnim: Sequence '%s' not found for mesh '%s'"), *Anim.Sequence, Mesh->GetName());
        }
        return 0;
    }
    if (!GetActor())
        return 0;
    AActor* Owner = GetActor();
    FAnimChannel* Channel = GetChannel(Anim);
    if (!Channel)
        return 0;

    // a quarter second, or half a sequence that doesn't loop, but never shorter than the sequence asks
    FLOAT TweenTime = 0.25f;
    if (Seq)
    {
        if (!Anim.bLoop)
        {
            const FLOAT Half = (Seq->NumFrames / Seq->Rate) * 0.5f;
            if (Half < 0.25f)
                TweenTime = Half;
        }
        if (TweenTime < Seq->MinTweenTime)
            TweenTime = Seq->MinTweenTime;
    }

    UBOOL bStarted = 0;
    if (Channel->Sequence == Anim.Sequence && (Channel->Rate != 0.f || Anim.Rate == 0.f))
    {
        // already playing: only jump to the frame asked for
        if (Anim.Frame >= 0.f)
            Channel->StartFrame = Channel->Frame = Anim.Frame;
    }
    else
    {
        Channel->Sequence = Anim.Sequence;
        Channel->AnimSeq = Seq;
        if (!Seq)
        {
            // stopping a channel tweens the channels before it at its rate
            Channel->LastFrame = 0.f;
            for (INT i = 0; i < Channels.Num() && &Channels[i] != Channel; i++)
            {
                Channels[i].TweenRate = Channel->TweenRate;
                const FLOAT Alpha = Channel->TweenRate == 0.f ? 1.f : 0.f;
                Channels[i].StartTweenAlpha = Alpha;
                Channels[i].TweenAlpha = Alpha;
            }
        }
        else
        {
            Channel->Alpha = 0.f;
            Channel->LastFrame = 1.f - 1.f / Seq->NumFrames;
            if (Anim.Frame < 0.f)
            {
                if (Seq->bRandomStart)
                    Channel->StartFrame = Channel->Frame = appRand() * (1.f / 32767.f);
                else if (Channel->Rate <= 0.f || !Channel->bLoop || !Anim.bLoop)
                    Channel->StartFrame = Channel->Frame = 0.f;
            }
            else
            {
                Channel->StartFrame = Channel->Frame = Anim.Frame;
            }
        }
        Channel->RateOffset = 0.f;
        if (TweenTime == 0.f || !bTween || (Anim.Sequence != NAME_None && Anim.Frame >= 0.f))
        {
            Channel->TweenRate = 0.f;
            Channel->TweenAlpha = 1.f;
        }
        else
        {
            Channel->TweenRate = 1.f / TweenTime;
            Channel->TweenAlpha = 0.f;
        }
        Channel->StartTweenAlpha = Channel->TweenAlpha;
        bStarted = 1;
    }

    Channel->bLoop = Anim.bLoop;
    Channel->Rate = Anim.Rate;
    Channel->BlendAlpha = Seq ? Anim.BlendAlpha : 0.f;
    if (Channel->BlendRate == 0.f)
        Channel->Alpha = Channel->BlendAlpha;
    if (TweenTime == 0.f)
        Channel->TweenAlpha = 1.f;
    if (bStarted)
    {
        PostInitAnim(*Channel);
        const INT Index = static_cast<INT>(Channel - &Channels[0]);
        Owner->ReplicateAnim(Index, Index, *Channel, 1);
    }
    Unknown61 = 0;
    return 1;
}

// 0x00040b00
void ULodMeshInstance::UpdateAnimation(FLOAT DeltaSeconds)
{
    SetStatus(1);
    if (DeltaSeconds != 0.f && !(GetStatus() & 2))
    {
        for (INT i = 0; i < Channels.Num(); i++)
        {
            FAnimChannel* Channel = &Channels[i];
            Channel->TweenAlpha = Channel->TweenRate * DeltaSeconds + Channel->TweenAlpha;
            if (Channel->TweenAlpha > 1.f)
                Channel->TweenAlpha = 1.f;
            // the blend alpha moves to its target at BlendRate
            if (Channel->BlendAlpha > Channel->Alpha)
                Channel->Alpha = Min(Channel->BlendRate * DeltaSeconds + Channel->Alpha, Channel->BlendAlpha);
            else if (Channel->Alpha > Channel->BlendAlpha)
                Channel->Alpha = Max(Channel->Alpha - Channel->BlendRate * DeltaSeconds, Channel->BlendAlpha);

            // the time left is used up across notifies, loops and the end, at most four times
            FLOAT TimeLeft = DeltaSeconds;
            INT Steps = 0;
            while (Channel->Sequence != NAME_None && Channel->Rate != 0.f && TimeLeft > 0.f && ++Steps <= 4)
            {
                const FMeshAnimSeq* Seq = Channel->AnimSeq;
                const FLOAT OldFrame = Channel->Frame;
                if (!Seq)
                    continue;
                if (Seq->RateJitter > 0.f)
                {
                    Channel->RateOffset += (appRand() * (1.f / 16383.5f) - 1.f) * Seq->RateJitter * TimeLeft * 10.f;
                    Channel->RateOffset = Clamp(Channel->RateOffset, 0.f - Seq->RateJitter, Seq->RateJitter);
                }
                Channel->Frame += ((Channel->RateOffset + 1.f) / Seq->NumFrames) * Seq->Rate * Channel->Rate * TimeLeft;

                // stop at the nearest notify passed, then carry on with the time after it
                if (Seq->Notifys.Num() && GetActor()->Mesh && !Channel->bNoEvents)
                {
                    INT Best = -1;
                    FLOAT BestDistance = 100000.f;
                    for (INT j = 0; j < Seq->Notifys.Num(); j++)
                    {
                        const FLOAT Time = *reinterpret_cast<const FLOAT*>(&Seq->Notifys[j].Unknown0);
                        if (OldFrame < Time && Time <= Channel->Frame && (Best == -1 || Time - OldFrame < BestDistance))
                        {
                            Best = j;
                            BestDistance = Time - OldFrame;
                        }
                    }
                    if (Best >= 0)
                    {
                        const FMeshAnimNotify& Notify = Seq->Notifys[Best];
                        const FLOAT NewFrame = Channel->Frame;
                        const FLOAT Time = *reinterpret_cast<const FLOAT*>(&Notify.Unknown0);
                        Channel->Frame = Time;
                        TimeLeft = ((NewFrame - Time) * TimeLeft) / (NewFrame - OldFrame);
                        if (UAnimNotify* Object = static_cast<UAnimNotify*>(Notify.Notify))
                        {
                            Object->Notify(this, GetActor());
                            if (Channels.Num() <= i)
                                return;
                            Channel = &Channels[i];
                        }
                        continue;
                    }
                }

                if (Channel->Frame < Channel->LastFrame)
                    break;
                if (!Channel->bLoop)
                {
                    TimeLeft = ((Channel->Frame - Channel->LastFrame) * TimeLeft) / (Channel->Frame - OldFrame);
                    Channel->Frame = Channel->LastFrame;
                    if (Channel->Rate <= 0.f)
                        continue;
                    // a finished channel other than the base one is stopped
                    if (Channel->StartBone > 0 || Channel->Channel > 0)
                    {
                        FPlayAnim Stop = *Channel;
                        Stop.Sequence = NAME_None;
                        PlayAnim(Stop);
                    }
                    Channel->Rate = 0.f;
                }
                else
                {
                    if (Channel->Frame >= 1.f)
                    {
                        TimeLeft = ((Channel->Frame - 1.f) * TimeLeft) / (Channel->Frame - OldFrame);
                        Channel->Frame = 0.f;
                    }
                    else
                    {
                        TimeLeft = 0.f;
                    }
                    if (Channel->LastFrame <= OldFrame)
                        continue;
                }
                if (!Channel->bNoEvents)
                    GetActor()->NotifyAnimEnd(Channel->Channel);
            }
            GetActor()->ReplicateAnim(i, i, *Channel, 1);
        }
    }

    Unknown61 = 0;
    if (GetStatus() & 2)
        delete this;
    else
        SetStatus(0);
}

// 0x00040f4b
UBOOL ULodMeshInstance::IsAnimating(INT Channel)
{
    if (Channel >= Channels.Num() || Channel < 0)
        return 0;
    return Channels[Channel].Sequence != NAME_None && Channels[Channel].Rate != 0.f;
}

// 0x0004126a
void ULodMeshInstance::DebugAnim(FOutputDevice& Out)
{
    for (INT i = 0; i < Channels.Num(); i++)
    {
        const FAnimChannel& C = Channels[i];
        if (C.Sequence != NAME_None)
            Out.Logf(TEXT("Sequence: %s Channel: %d Bone: %s Time: %.2f Alpha: %.2f Tween Alpha: %.2f Rate: %.2f\n"), *C.Sequence,
                     C.Channel, *C.Bone, C.Frame, C.Alpha, C.TweenAlpha, C.Rate);
    }
}

// 0x00040f8e
void ULodMeshInstance::StopAnimating(UBOOL ClearAllButBase)
{
    for (INT i = 0; i < Channels.Num(); i++)
        Channels[i].Rate = 0.f;
    if (ClearAllButBase)
    {
        for (INT i = 1; i < Channels.Num(); i++)
        {
            Channels[i].Alpha = 0.f;
            Channels[i].BlendAlpha = 0.f;
            Channels[i].Sequence = NAME_None;
            Channels[i].AnimSeq = nullptr;
        }
        Unknown61 = 0;
    }
}

// 0x0004100c
UBOOL ULodMeshInstance::IsPlayingAnim(FName Sequence, FName Bone)
{
    for (INT i = 0; i < Channels.Num(); i++)
    {
        if (Channels[i].Sequence == Sequence && (Bone == NAME_None || Channels[i].Bone == Bone) && Channels[i].Rate != 0.f)
            return 1;
    }
    return 0;
}

// 0x000404d0
UBOOL ULodMeshInstance::IsAnimLooping(INT Channel)
{
    if (Channel >= Channels.Num() || Channel < 0)
        return 0;
    return Channels[Channel].bLoop;
}

// 0x000404f6
UBOOL ULodMeshInstance::IsAnimPastLastFrame(INT Channel)
{
    if (Channel >= Channels.Num() || Channel < 0)
        return 0;
    return !(Channels[Channel].Frame < Channels[Channel].LastFrame);
}

// 0x0004052d
UBOOL ULodMeshInstance::AnimStopLooping(INT Channel)
{
    if (Channel >= Channels.Num() || Channel < 0)
        return 0;
    Channels[Channel].bLoop = 0;
    return 1;
}

// 0x0004105a. GetChannel makes the channel when there is none on the bone yet.
FPlayAnim ULodMeshInstance::GetActiveAnim(FName Bone)
{
    FPlayAnim Anim;
    Anim.Bone = Bone;
    Anim.Rate = 1.f;
    if (FAnimChannel* Channel = GetChannel(Anim))
        Anim = *Channel;
    return Anim;
}

void KTermSkeletonKarma(USkeletalMeshInstance* Inst);

// 0x00041f58. the xbox calls UObject's version directly
void USkeletalMeshInstance::Destroy()
{
    KTermSkeletonKarma(this);
    UObject::Destroy();
}

USkeletalMeshInstance::USkeletalMeshInstance()
    : LastHitBone(-1)
{
}

// 0x00160478, in UnRenderLevel.cpp
extern void SerializeDynamicVertexBuffers(FArchive& Ar);

// 0x00047ede
void USkeletalMeshInstance::Serialize(FArchive& Ar)
{
    UPrimitive::Serialize(Ar);
    if (!Ar.IsPersistent())
    {
        Ar.Serialize(&UnknownE8, 4);
        Ar.Serialize(&UnknownEC, 4);
        Ar << CachedQuats << CachedPositions << Unknown108 << SpaceBases;
    }
    if (Ar.GetResourceObject())
        SerializeDynamicVertexBuffers(Ar);
}

// 0x0004aa9c
void USkeletalMeshInstance::SetMesh(UMesh* InMesh)
{
    USkeletalMesh* NewMesh = Cast<USkeletalMesh>(InMesh);
    if (Mesh == NewMesh)
        return;
    Mesh = NewMesh;
    CachedQuats.Empty();
    CachedPositions.Empty();
    SpaceBases.Empty();
    Directors.Empty();
    NewMesh->ActualizeAnimLinkups();
    // the old ragdoll's models are dropped, not destroyed
    KSkelModels.Empty();
    KSkelJoints.Empty();
    KInitSkeletonKarma(this);
    Unknown61 = 0;
}

// 0x000434c9
void USkeletalMeshInstance::UpdateAnimation(FLOAT DeltaSeconds)
{
    FPortZone PortZone(PZ_Animation);
    ULodMeshInstance::UpdateAnimation(DeltaSeconds);
    for (INT i = 0; i < Directors.Num(); i++)
        if (Directors[i].TurnRate >= 0.f)
            Directors[i].AllowedTurn += Directors[i].TurnRate * DeltaSeconds;
}

// 0x00047f6b. clearing also drops every director but the scaling ones.
void USkeletalMeshInstance::StopAnimating(UBOOL ClearAllButBase)
{
    ULodMeshInstance::StopAnimating(ClearAllButBase);
    if (!ClearAllButBase)
        return;
    for (INT i = 0; i < Directors.Num();)
    {
        if (!Directors[i].Place.bScale)
            Directors.Remove(i);
        else
            i++;
    }
}

// 0x0004a914
FAnimChannel* USkeletalMeshInstance::GetChannel(const FPlayAnim& Anim)
{
    USkeletalMesh* SkelMesh = static_cast<USkeletalMesh*>(Mesh);
    const FName Bone = Anim.Bone == NAME_None || Channels.Num() < 1 ? SkelMesh->RefSkeleton[0].Name : Anim.Bone;
    for (INT i = 0; i < Channels.Num(); i++)
    {
        if (Channels[i].Bone == Bone && Channels[i].Channel == Anim.Channel)
            return &Channels[i];
    }

    const INT BoneIndex = SkelMesh ? SkelMesh->MatchRefBone(Bone) : -1;
    if (BoneIndex < 0)
        return nullptr;
    // channels stay sorted by channel number, then by bone
    INT Index = 0;
    for (; Index < Channels.Num(); Index++)
    {
        if (Anim.Channel < Channels[Index].Channel || (Channels[Index].Channel == Anim.Channel && BoneIndex < Channels[Index].StartBone))
            break;
    }
    Channels.InsertZeroed(Index);
    FAnimChannel* Channel = &Channels[Index];
    Channel->Bone = Bone;
    Channel->StartBone = BoneIndex;
    Channel->EndBone = SkelMesh->RefSkeleton[BoneIndex].NumChildren + 1 + BoneIndex;
    Channel->Channel = Anim.Channel;
    return Channel;
}

// 0x000430f4. undoes the root's pose so far from where the actor stands.
void USkeletalMeshInstance::PostInitAnim(FAnimChannel& Channel)
{
    if (GetMoveCoords(&MoveStart, 0))
        MoveStart = MoveStart.Inverse() * GetActor()->LocalToWorld();
}

// 0x00043af1
UBOOL USkeletalMeshInstance::IsChannelActive(INT Channel, INT Bone)
{
    if (Channel < 0 || Channel >= Channels.Num())
        return 0;
    const FAnimChannel& C = Channels[Channel];
    if (Channel != 0 && !(C.Alpha > 0.f))
        return 0;
    if (Bone >= 0 && (C.StartBone > Bone || C.EndBone <= Bone))
        return 0;
    for (INT i = Channel + 1; i < Channels.Num(); i++)
    {
        const FAnimChannel& Later = Channels[i];
        if (Later.Alpha * Later.TweenAlpha != 1.f)
            continue;
        if (Bone >= 0)
        {
            if (Later.StartBone <= Bone && Bone < Later.EndBone)
                return 0;
        }
        else if (C.StartBone >= Later.StartBone && C.EndBone <= Later.EndBone)
        {
            return 0;
        }
    }
    return 1;
}

// 0x00043bb3. root motion comes from base channels on the move bone whose sequence moves the root.
UBOOL USkeletalMeshInstance::GetMoveCoords(FMatrix* Out, UBOOL bWorld)
{
    USkeletalMesh* SkelMesh = static_cast<USkeletalMesh*>(Mesh);
    INT Count = 0;
    for (INT i = 0; i < Channels.Num(); i++)
    {
        const FAnimChannel& C = Channels[i];
        if (C.bLoop || C.StartBone != SkelMesh->MoveBone || !IsChannelActive(i, -1) || C.Rate == 0.f)
            continue;
        const FSkelAnimSeq* Seq = static_cast<const FSkelAnimSeq*>(GetSequence(i));
        if (!Seq || !(Seq->Unknown54 & 1))
            continue;
        if (Out)
        {
            INT LODRequest;
            GetFrame(GetActor(), nullptr, nullptr, 0, LODRequest, 3);
            *Out = SpaceBases[0];
            if (bWorld)
                *Out = *Out * MoveStart;
        }
        Count++;
    }
    return Count > 0;
}

// 0x0004c082
void USkeletalMeshInstance::GetFrame(AActor* Owner, FLevelSceneNode* SceneNode, FVector* Verts, INT Size, INT& LODRequest, DWORD TaskFlag)
{
    ApplyAnimation(Owner, TaskFlag == 3);
}

namespace
{
    // 0x0045fbdc and 0x0045fbe4: the pose the channels blend into
    TArray<FQuat>   GAnimQuats;
    TArray<FVector> GAnimPositions;

    // 0x0004442f. twice the angle between two rotations.
    FLOAT FQuatError(const FQuat& A, const FQuat& B)
    {
        DOUBLE Cosine = A.W * B.W + A.Z * B.Z + A.Y * B.Y + A.X * B.X;
        if (Cosine < 0.0)
            Cosine = -Cosine;
        if (Cosine > 1.0)
            Cosine = 1.0;
        return static_cast<FLOAT>(acos(Cosine) * 2.0);
    }

    // eases a tween in and out (name invented)
    FLOAT TweenCurve(FLOAT Alpha)
    {
        if (static_cast<DOUBLE>(Alpha) > 0.5)
            return 1.f - (1.f - Alpha) * (1.f - Alpha) * 2.f;
        return Alpha * Alpha * 2.f;
    }
}

// 0x00044105
void FSkelAnimSeq::GetRotPos(FQuat& Rot, FVector& Pos, INT TrackIndex, FLOAT Time) const
{
    const AnalogTrack& Track = Tracks[TrackIndex];
    const INT NumKeys = Track.KeyTime.Num();
    if (NumKeys < 2)
    {
        Rot = Track.KeyQuat[0].ToQuat();
        Pos = Track.KeyPos[0].ToVector(Track.PosScale);
        return;
    }

    // find the key the time falls after
    INT Key = 0;
    FLOAT Remaining = Time;
    FLOAT KeyLength = 0.f;
    UBOOL bFound = 0;
    for (; Key < NumKeys; Key++)
    {
        KeyLength = Track.KeyTime[Key];
        if (Remaining - KeyLength < 0.f)
        {
            bFound = 1;
            break;
        }
        Remaining -= KeyLength;
    }
    if (!bFound)
    {
        // past the last key: wraps to the first
        Key = 0;
        KeyLength = Track.KeyTime[0];
    }

    if (Remaining > 0.f)
    {
        INT Next = Key + 1;
        if (Next >= NumKeys)
            Next = 0;
        const FLOAT Alpha = Remaining / KeyLength;
        if (Track.KeyQuat.Num() == 1)
            Rot = Track.KeyQuat[0].ToQuat();
        else
            Rot = FQuat::Slerp(Track.KeyQuat[Key].ToQuat(), Track.KeyQuat[Next].ToQuat(), Alpha);
        if (Track.KeyPos.Num() == 1)
            Pos = Track.KeyPos[0].ToVector(Track.PosScale);
        else
        {
            const FVector A = Track.KeyPos[Key].ToVector(Track.PosScale);
            const FVector B = Track.KeyPos[Next].ToVector(Track.PosScale);
            Pos = FVector((B.X - A.X) * Alpha + A.X, (B.Y - A.Y) * Alpha + A.Y, (B.Z - A.Z) * Alpha + A.Z);
        }
    }
    else
    {
        Rot = Track.KeyQuat[Track.KeyQuat.Num() == 1 ? 0 : Key].ToQuat();
        Pos = Track.KeyPos[Track.KeyPos.Num() == 1 ? 0 : Key].ToVector(Track.PosScale);
    }
}

// 0x0004366c
FMeshAnimLinkup* USkeletalMesh::GetLinkupFromSeq(const FSkelAnimSeq* Seq)
{
    if (!Seq)
        return nullptr;
    for (INT i = 0; i < AnimLinkups.Num(); i++)
        if (AnimLinkups[i].Anim == Seq->Owner)
            return &AnimLinkups[i];
    return nullptr;
}

// 0x000456f9
UBOOL USkeletalMeshInstance::ApplyAnimChannel(INT ChannelIndex)
{
    USkeletalMesh* SkelMesh = static_cast<USkeletalMesh*>(Mesh);
    FAnimChannel& Channel = Channels[ChannelIndex];
    UBOOL Result = 0;
    const FSkelAnimSeq* Seq = static_cast<const FSkelAnimSeq*>(GetSequence(ChannelIndex));
    if (Seq && Seq->Tracks.Num())
    {
        const FLOAT Blend = ChannelIndex == 0 ? 1.f : Channel.Alpha;
        const FLOAT Time = Clamp(Channel.Frame, 0.f, 1.f) * static_cast<FLOAT>(Seq->NumFrames);
        const FLOAT StartTime = Clamp(Channel.StartFrame, 0.f, 1.f) * static_cast<FLOAT>(Seq->NumFrames);
        // how much of the remaining tween this update covers
        FLOAT TweenStep;
        if (Channel.TweenAlpha == 1.f)
            TweenStep = 1.f;
        else
        {
            const FLOAT Start = TweenCurve(Channel.StartTweenAlpha);
            TweenStep = (TweenCurve(Channel.TweenAlpha) - Start) / (1.f - Start);
        }
        Result = 1;
        const FMeshAnimLinkup* Linkup = SkelMesh->GetLinkupFromSeq(Seq);
        for (INT Bone = Channel.StartBone; Bone < Channel.EndBone; Bone++)
        {
            const INT Track = Linkup->BoneMap[Bone];
            if (Track < 0)
            {
                GAnimQuats[Bone] = SkelMesh->RefSkeleton[Bone].Orientation;
                GAnimPositions[Bone] = SkelMesh->RefSkeleton[Bone].Position;
                continue;
            }
            if (Channel.TweenAlpha == 0.f)
            {
                GAnimQuats[Bone] = CachedQuats[Bone];
                GAnimPositions[Bone] = CachedPositions[Bone];
                continue;
            }
            FQuat Rot;
            FVector Pos;
            Seq->GetRotPos(Rot, Pos, Track, Time);
            if (Channel.TweenAlpha < 1.f && SkelMesh->MoveBone < Bone)
            {
                // while tweening, move from the last pose towards the new one by at most the step
                FQuat StartRot;
                FVector StartPos;
                Seq->GetRotPos(StartRot, StartPos, Track, StartTime);
                const FQuat Current = CachedQuats[Bone];
                const FLOAT Angle = FQuatError(Current, Rot);
                const FLOAT Allowed = Angle * TweenStep + FQuatError(Rot, StartRot);
                if (Allowed < Angle)
                    Rot = FQuat::Slerp(Current, Rot, Allowed / Angle);
                const FVector CurrentPos = CachedPositions[Bone];
                const FVector Delta = Pos - CurrentPos;
                const FLOAT Distance = Delta.Size();
                const FLOAT AllowedDistance = Distance * TweenStep + (StartPos - Pos).Size();
                if (AllowedDistance < Distance)
                    Pos = CurrentPos + Delta * (AllowedDistance / Distance);
            }
            if (Blend >= 1.f)
            {
                GAnimQuats[Bone] = Rot;
                GAnimPositions[Bone] = Pos;
            }
            else
            {
                // the rotation blends by the eased tween times the blend, the position by the blend alone
                GAnimQuats[Bone] = FQuat::Slerp(GAnimQuats[Bone], Rot, TweenCurve(Channel.TweenAlpha) * Blend);
                FVector& Out = GAnimPositions[Bone];
                Out = FVector(Out.X + (Pos.X - Out.X) * Blend, (Pos.Y - Out.Y) * Blend + Out.Y, (Pos.Z - Out.Z) * Blend + Out.Z);
            }
        }
    }
    Channel.StartFrame = Channel.Frame;
    Channel.StartTweenAlpha = Channel.TweenAlpha;
    return Result;
}

// 0x0004adcb
// port: skeletons posed, for the level render line's per frame count (UnRenderLevel.cpp)
INT GPortPoses = 0;

void USkeletalMeshInstance::ApplyAnimation(const AActor* Owner, UBOOL bRootOnly)
{
    USkeletalMesh* SkelMesh = static_cast<USkeletalMesh*>(Mesh);
    FPortZone PortZone(PZ_Pose, SkelMesh ? SkelMesh->GetFName().GetIndex() : 0, 0);
    GPortPoses++;
    const INT NumBones = SkelMesh->RefSkeleton.Num();
    if (CachedQuats.Num() != NumBones || CachedPositions.Num() != NumBones)
    {
        Unknown61 = 0;
        CachedQuats.Set(NumBones);
        CachedPositions.Set(NumBones);
    }
    if (SpaceBases.Num() != NumBones)
    {
        Unknown61 = 0;
        SpaceBases.Set(NumBones);
    }
    CachedMeshToWorld = MeshToWorld();

    if (SkelMesh->RefBasesInverse.Num() == 0)
    {
        // the reference pose in mesh space, inverted
        Unknown61 = 0;
        TArray<FMatrix> RefBases;
        RefBases.Set(NumBones);
        SkelMesh->RefBasesInverse.Set(NumBones);
        for (INT i = 0; i < SkelMesh->RefSkeleton.Num(); i++)
        {
            const FMeshBone& Bone = SkelMesh->RefSkeleton[i];
            RefBases[i] = FQuatRotationTranslationMatrix(Bone.Orientation, Bone.Position);
            if (i > 0)
                RefBases[i] = RefBases[i] * RefBases[Bone.ParentIndex];
            SkelMesh->RefBasesInverse[i] = RefBases[i].Inverse();
        }
    }
    SkelMesh->ActualizeAnimLinkups();

    if (bRootOnly)
    {
        CachedQuats[0] = SkelMesh->RefSkeleton[0].Orientation;
        CachedPositions[0] = SkelMesh->RefSkeleton[0].Position;
        for (INT i = 0; i < Channels.Num(); i++)
        {
            const FAnimChannel& Channel = Channels[i];
            if (!IsChannelActive(i, -1) || Unknown11C || Channel.StartBone != 0 || Channel.EndBone <= 0)
                continue;
            const FSkelAnimSeq* Seq = static_cast<const FSkelAnimSeq*>(GetSequence(i));
            if (!Seq || !Seq->Tracks.Num())
                continue;
            const INT Track = SkelMesh->GetLinkupFromSeq(Seq)->BoneMap[0];
            if (Track >= 0)
                Seq->GetRotPos(CachedQuats[0], CachedPositions[0], Track, static_cast<FLOAT>(Seq->NumFrames) * Clamp(Channel.Frame, 0.f, 1.f));
        }
        SpaceBases[0] = FQuatRotationTranslationMatrix(CachedQuats[0], CachedPositions[0]);
        return;
    }
    if (Unknown61)
        return;

    if (GAnimQuats.Num() < NumBones)
    {
        GAnimQuats.Set(NumBones);
        GAnimPositions.Set(NumBones);
    }
    UBOOL bAnimated = 0;
    PortZoneEnter(PZ_PoseChannels);
    if (!Unknown11C)
    {
        for (INT i = 0; i < Channels.Num(); i++)
            if (IsChannelActive(i, -1) && ApplyAnimChannel(i))
                bAnimated = 1;
    }
    if (bAnimated)
    {
        for (INT i = 0; i < CachedQuats.Num(); i++)
            CachedQuats[i] = GAnimQuats[i];
        for (INT i = 0; i < CachedPositions.Num(); i++)
            CachedPositions[i] = GAnimPositions[i];
    }
    else
    {
        for (INT i = 0; i < SkelMesh->RefSkeleton.Num(); i++)
        {
            CachedQuats[i] = SkelMesh->RefSkeleton[i].Orientation;
            CachedPositions[i] = SkelMesh->RefSkeleton[i].Position;
        }
    }

    PortZoneLeave();
    // bones to mesh space, and the box around the bones below the root motion bone
    FPortZone PortBones(PZ_PoseBones);
    const INT FirstBoxBone = SkelMesh->MoveBone + 1;
    for (INT i = 0; i < SkelMesh->RefSkeleton.Num(); i++)
    {
        FMatrix& Base = SpaceBases[i];
        Base = FQuatRotationTranslationMatrix(CachedQuats[i], CachedPositions[i]);
        const INT Parent = SkelMesh->RefSkeleton[i].ParentIndex;
        // children of the root motion bone stay where they are
        if (i > 0 && Parent != SkelMesh->MoveBone)
            Base = Base * SpaceBases[Parent];
        // the first director of this bone that uses any part of its place
        for (INT j = 0; j < Directors.Num(); j++)
        {
            FBoneDirectorTrack& Track = Directors[j];
            if (Track.Bone.Index() == i && (Track.Place.bLocation || Track.Place.bRotation || Track.Place.bScale))
            {
                ApplyDirector(Track);
                break;
            }
        }
        const FVector Origin(Base.M[3][0], Base.M[3][1], Base.M[3][2]);
        if (i == FirstBoxBone)
        {
            BoundingBox.Max = Origin;
            BoundingBox.Min = Origin;
        }
        else if (i > FirstBoxBone)
        {
            if (Origin.X < BoundingBox.Min.X) BoundingBox.Min.X = Origin.X; else if (Origin.X > BoundingBox.Max.X) BoundingBox.Max.X = Origin.X;
            if (Origin.Y < BoundingBox.Min.Y) BoundingBox.Min.Y = Origin.Y; else if (Origin.Y > BoundingBox.Max.Y) BoundingBox.Max.Y = Origin.Y;
            if (Origin.Z < BoundingBox.Min.Z) BoundingBox.Min.Z = Origin.Z; else if (Origin.Z > BoundingBox.Max.Z) BoundingBox.Max.Z = Origin.Z;
        }
    }

    // 0x003cc720 and 0x004321dc: the box is scaled up and padded
    const FLOAT BoxScale = 1.2f;
    const FVector BoxPad(1.f, 1.f, 1.f);
    BoundingBox.Min = BoundingBox.Min * BoxScale;
    BoundingBox.Max = BoundingBox.Max * BoxScale;
    BoundingBox.Min = BoundingBox.Min - (SkelMesh->BoundsMinPad + BoxPad);
    BoundingBox.Max = SkelMesh->BoundsMaxPad + BoxPad + BoundingBox.Max;
    const FVector Extent = BoundingBox.Max - BoundingBox.Min;
    const FVector Center = (BoundingBox.Min + BoundingBox.Max) * 0.5f;
    BoundingSphere.X = Center.X;
    BoundingSphere.Y = Center.Y;
    BoundingSphere.Z = Center.Z;
    BoundingSphere.W = Extent.Size() * 0.5f;

    if (FActorRenderData* Data = Owner->ActorRenderData)
    {
        const FMatrix& M = Data->LocalToWorld;
        const FVector Corners[2] = { BoundingBox.Min, BoundingBox.Max };
        FBox WorldBox;
        for (INT X = 0; X < 2; X++)
            for (INT Y = 0; Y < 2; Y++)
                for (INT Z = 0; Z < 2; Z++)
                    WorldBox += M.TransformFVector(FVector(Corners[X].X, Corners[Y].Y, Corners[Z].Z));
        Data->BoundingBox = WorldBox;
        const FVector WorldCenter = M.TransformFVector(FVector(BoundingSphere.X, BoundingSphere.Y, BoundingSphere.Z));
        FLOAT MaxScale = M.M[2][0] * M.M[2][0] + M.M[2][1] * M.M[2][1] + M.M[2][2] * M.M[2][2];
        MaxScale = Max(MaxScale, M.M[1][0] * M.M[1][0] + M.M[1][1] * M.M[1][1] + M.M[1][2] * M.M[1][2]);
        MaxScale = Max(MaxScale, M.M[0][0] * M.M[0][0] + M.M[0][1] * M.M[0][1] + M.M[0][2] * M.M[0][2]);
        Data->BoundingSphere.X = WorldCenter.X;
        Data->BoundingSphere.Y = WorldCenter.Y;
        Data->BoundingSphere.Z = WorldCenter.Z;
        Data->BoundingSphere.W = BoundingSphere.W * appSqrt(MaxScale);
    }

    bTween = 1;
    Unknown61 = 1;
    Unknown179 = 0;
}

// 0x0004c37f
bool USkeletalMeshInstance::SetBonePlace(const FBoneDirector& Director)
{
    FBoneDirector D = Director;
    if (D.Bone.IsName())
        D.Bone = FDirectorBone::ByIndex(MatchRefBone(D.Bone.Name()));
    const INT BoneIndex = D.Bone.Index();
    if (BoneIndex < 0 || BoneIndex >= static_cast<USkeletalMesh*>(Mesh)->RefSkeleton.Num())
        return false;
    Unknown61 = 0;
    if (D.ChainStart.IsName())
        D.ChainStart = FDirectorBone::ByIndex(MatchRefBone(D.ChainStart.Name()));
    if (D.ChainStart.Index() < 0)
        D.ChainStart = FDirectorBone::ByIndex(BoneIndex);
    for (INT i = 0; i < Directors.Num(); i++)
    {
        if (Directors[i].Bone.Index() == BoneIndex)
        {
            static_cast<FBoneDirector&>(Directors[i]) = D;
            return true;
        }
    }
    Directors.AddItem(FBoneDirectorTrack(D));
    return true;
}

// 0x00045d17. a place in world space is moved into mesh space with the pose's MeshToWorld; the scale applies per column.
void USkeletalMeshInstance::ApplyDirector(FBoneDirectorTrack& Track)
{
    FVector Scale(1.f, 1.f, 1.f);
    if (Actor)
        Scale = Actor->DrawScale3D * Actor->DrawScale;
    const INT BoneIndex = Track.Bone.Index();
    FMatrix& Base = SpaceBases[BoneIndex];
    FMatrix M = Track.Place.Matrix;
    if (!(Track.Flags & 1))
        M = M * CachedMeshToWorld.Inverse();
    if (Track.Place.bRotation)
    {
        if (!Track.bHaveLastQuat)
        {
            Track.LastQuat = FQuat(Base);
            Track.bHaveLastQuat = 1;
        }
        FQuat Q(M);
        // a turn cut short also drops the actor's scale
        if (Track.TurnRate >= 0.f)
        {
            const FLOAT Angle = FQuatError(Track.LastQuat, Q);
            if (Angle > Track.AllowedTurn)
            {
                Q = FQuat::Slerp(Track.LastQuat, Q, Track.AllowedTurn / Angle);
                M = FQuatRotationTranslationMatrix(Q, FVector(M.M[3][0], M.M[3][1], M.M[3][2]));
                Scale = FVector(1.f, 1.f, 1.f);
            }
            Track.AllowedTurn = 0.f;
        }
        if (Track.MaxAngle >= 0.f)
        {
            const FLOAT Angle = Q.RotationAngleFast();
            if (Angle > Track.MaxAngle)
            {
                Q = Q ^ (Track.MaxAngle / Angle);
                M = FQuatRotationTranslationMatrix(Q, FVector(M.M[3][0], M.M[3][1], M.M[3][2]));
                Scale = FVector(1.f, 1.f, 1.f);
            }
        }
        Track.LastQuat = Q;
        if (Track.Flags & 2)
            M = Base * M;
        for (INT i = 0; i < 3; i++)
        {
            Base.M[i][0] = Scale.X * M.M[i][0];
            Base.M[i][1] = Scale.Y * M.M[i][1];
            Base.M[i][2] = Scale.Z * M.M[i][2];
            Base.M[i][3] = M.M[i][3] * 0.f;
        }
        // the bones from ChainStart up to the bone each take a growing share of the turn
        const INT Start = Track.ChainStart.Index();
        if (Start < BoneIndex && (Track.Flags & 2))
        {
            const FLOAT Shares = static_cast<FLOAT>(BoneIndex - Start + 1);
            for (INT j = BoneIndex - 1; j >= Start; j--)
            {
                const FMatrix Turn = FQuatRotationTranslationMatrix(Q ^ (static_cast<FLOAT>(j - Start + 1) / Shares), FVector(0.f, 0.f, 0.f));
                FMatrix& Other = SpaceBases[j];
                for (INT r = 0; r < 3; r++)
                {
                    const FLOAT Row[4] = { Other.M[r][0], Other.M[r][1], Other.M[r][2], Other.M[r][3] };
                    for (INT c = 0; c < 4; c++)
                        Other.M[r][c] = Row[0] * Turn.M[0][c] + Row[1] * Turn.M[1][c] + Row[2] * Turn.M[2][c] + Row[3] * Turn.M[3][c];
                }
            }
        }
    }
    if (Track.Place.bLocation)
        for (INT c = 0; c < 4; c++)
            Base.M[3][c] = M.M[3][c];
    if (Track.Place.bScale)
        for (INT r = 0; r < 3; r++)
            for (INT c = 0; c < 4; c++)
                Base.M[r][c] *= M.M[r][c];
}

// 0x000436a3
FMatrix USkeletalMeshInstance::GetBoneCoords(INT BoneIndex, INT Space)
{
    // pose the bones first when they are stale
    if (SpaceBases.Num() == 0 || !Unknown61)
    {
        if (BoneIndex < 0)
            return Space == 0 ? MeshToWorld() : FMatrix::Identity;
        if (Actor)
            GetFrame(Actor, nullptr, nullptr, 0, BoneIndex, 2);
    }
    if (BoneIndex >= 0 && BoneIndex < SpaceBases.Num())
        return Space == 0 ? SpaceBases[BoneIndex] * MeshToWorld() : SpaceBases[BoneIndex];
    return Space == 0 ? MeshToWorld() : FMatrix::Identity;
}

// 0x00047fc8
FMatrix USkeletalMeshInstance::GetBoneCoords(FName BoneName, INT Space)
{
    FMatrix Offset = FMatrix::Identity;
    const INT BoneIndex = Mesh ? static_cast<USkeletalMesh*>(Mesh)->MatchRefBone(BoneName, &Offset) : -1;
    return Offset * GetBoneCoords(BoneIndex, Space);
}

// 0x00048391
FVector USkeletalMeshInstance::GetBonePosition(FName BoneName, INT Space)
{
    const FMatrix Coords = GetBoneCoords(BoneName, Space);
    return FVector(Coords.M[3][0], Coords.M[3][1], Coords.M[3][2]);
}

// 0x0003fbee
FMatrix ULodMeshInstance::MeshToWorld()
{
    ULodMesh* LodMesh = static_cast<ULodMesh*>(Mesh);
    FVector Location = GetActor()->Location;
    // both builds scale DrawScale3D by DrawScale first, then the mesh's scale by that
    const FVector Scale = LodMesh->Scale * (GetActor()->DrawScale3D * GetActor()->DrawScale);
    FMatrix Result = FScaleMatrix(Scale);
    if (!bIgnoreMeshOffset)
    {
        if (!Unknown74)
        {
            const FVector Origin = -LodMesh->Origin;
            Result.M[3][0] = Origin.X;
            Result.M[3][1] = Origin.Y;
            Result.M[3][2] = Origin.Z;
        }
        if (!LodMesh->RotOrigin.IsZero())
            Result = Result * FRotationTranslationMatrix(LodMesh->RotOrigin, FVector(0.f, 0.f, 0.f));
        if (!GetActor()->bAlignBottom)
            Location = Location + GetActor()->PrePivot;
        else
        {
            // sits the mesh on the bottom of the collision cylinder
            const FMatrix Rotation = FRotationTranslationMatrix(GetActor()->Rotation, FVector(0.f, 0.f, 0.f));
            const FLOAT Height = static_cast<FLOAT>(GetActor()->CollisionHeight + 5.85);
            Location = Location - FVector(Rotation.M[2][0], Rotation.M[2][1], Rotation.M[2][2]) * Height;
        }
    }
    return Result * FRotationTranslationMatrix(GetActor()->Rotation, Location);
}

UBOOL UMeshInstance::PointCheck(FCheckResult& Result, AActor* Owner, const FVector& Location, const FVector& Extent, DWORD ExtraNodeFlags)
{
    return Mesh->PointCheck(Result, Owner, Location, Extent, ExtraNodeFlags);
}

UBOOL UMeshInstance::LineCheck(FCheckResult& Result, AActor* Owner, const FVector& End, const FVector& Start, const FVector& Extent, DWORD ExtraNodeFlags, DWORD TraceFlags)
{
    FPortZone PortZone(PZ_LineMesh, Mesh ? Mesh->GetFName().GetIndex() : 0, 0);
    return Mesh->LineCheck(Result, Owner, End, Start, Extent, ExtraNodeFlags, TraceFlags);
}

FBox UMeshInstance::GetCollisionBoundingBox(const AActor* Owner) const
{
    return Mesh->GetCollisionBoundingBox(Owner);
}

// ---------------------------------------------------------------------------------------------- mesh animations

namespace
{
    // 0x0045f80c, 0x0045f810 and 0x0045f814, set at startup. no packed component is larger than sqrt(0.5).
    const FLOAT GQuatPackMax = static_cast<FLOAT>(sqrt(0.5));
    const INT GQuatPackScale = static_cast<INT>(32767.f / GQuatPackMax);
    const FLOAT GQuatUnpackScale = 1.f / static_cast<FLOAT>(GQuatPackScale);

    // 0x0045f808. the frame count of the sequence being loaded, for the last key of its old tracks.
    INT GOldSeqNumFrames;

    FLOAT Largest(FLOAT A, FLOAT B, FLOAT C)
    {
        const FLOAT BC = B >= C ? B : C;
        return A >= BC ? A : BC;
    }

    // 0x00042b99. rotations before version 151 are a rotation axis scaled by the angle, pi per 32767.
    FQuat UnpackOldQuat(const FPackedQuat& P)
    {
        const FLOAT Scale = 3.14159265f / 32767.f;
        FVector V(static_cast<SWORD>(P.X) * Scale, static_cast<SWORD>(P.Y) * Scale, static_cast<SWORD>(P.Z) * Scale);
        const FLOAT Angle = V.Size();
        if (Angle > 0.f)
            V = V * static_cast<FLOAT>(sin(0.5 * Angle) / Angle);
        FLOAT WSquared = 1.f - V.X * V.X - V.Y * V.Y - V.Z * V.Z;
        if (WSquared < 0.f)
            WSquared = 0.f;
        return FQuat(V.X, V.Y, V.Z, appSqrt(WSquared));
    }
}

// 0x0004284b. the largest component is dropped after the rotation is turned towards the identity.
FPackedQuat::FPackedQuat(const FQuat& InQ)
{
    FQuat Q = InQ;
    Q.AlignWith(FQuat(0.f, 0.f, 0.f, 1.f));
    Q.Normalize();
    const FLOAT AbsX = fabsf(Q.X), AbsY = fabsf(Q.Y), AbsZ = fabsf(Q.Z), AbsW = fabsf(Q.W);
    const FLOAT Scale = static_cast<FLOAT>(GQuatPackScale);
    _WORD Sign;
    if (AbsW >= Largest(AbsX, AbsY, AbsZ))
    {
        X = appRound(Scale * Q.X) & ~1;
        Y = appRound(Scale * Q.Y) & ~1;
        Z = appRound(Scale * Q.Z) & ~1;
        Sign = Q.W < 0.f;
    }
    else if (AbsZ >= Largest(AbsW, AbsX, AbsY))
    {
        X = (appRound(Scale * Q.W) & ~1) | 1;
        Y = appRound(Scale * Q.X) & ~1;
        Z = appRound(Scale * Q.Y) & ~1;
        Sign = Q.Z < 0.f;
    }
    else if (AbsY >= Largest(AbsZ, AbsW, AbsX))
    {
        X = appRound(Scale * Q.Z) & ~1;
        Y = (appRound(Scale * Q.W) & ~1) | 1;
        Z = appRound(Scale * Q.X) & ~1;
        Sign = Q.Y < 0.f;
    }
    else if (AbsX >= Largest(AbsY, AbsZ, AbsW))
    {
        X = (appRound(Scale * Q.Y) & ~1) | 1;
        Y = (appRound(Scale * Q.Z) & ~1) | 1;
        Z = appRound(Scale * Q.W) & ~1;
        Sign = Q.X < 0.f;
    }
    else
    {
        // only reached with a nan; the words are left as they were
        return;
    }
    Z |= Sign;
}

// 0x00042d41
FQuat FPackedQuat::ToQuat() const
{
    const FLOAT A = static_cast<SWORD>(X & ~1) * GQuatUnpackScale;
    const FLOAT B = static_cast<SWORD>(Y & ~1) * GQuatUnpackScale;
    const FLOAT C = static_cast<SWORD>(Z & ~1) * GQuatUnpackScale;
    FLOAT D = appSqrt(1.f - A * A - B * B - C * C);
    if (Z & 1)
        D = 0.f - D;
    if (Y & 1)
        return (X & 1) ? FQuat(D, A, B, C) : FQuat(C, D, A, B);
    return (X & 1) ? FQuat(B, C, D, A) : FQuat(A, B, C, D);
}

// 0x00041e23
FPackedPos::FPackedPos(const FVector& V, FLOAT InvScale)
{
    const FLOAT Scale = InvScale * 32767.f;
    X = static_cast<SWORD>(appRound(V.X * Scale));
    Y = static_cast<SWORD>(appRound(V.Y * Scale));
    Z = static_cast<SWORD>(appRound(V.Z * Scale));
}

// inlined by AnalogTrack::Serialize
FVector FPackedPos::ToVector(FLOAT PosScale) const
{
    const FLOAT Scale = PosScale * (1.f / 32767.f);
    return FVector(X * Scale, Y * Scale, Z * Scale);
}

// 0x00042ea2
void AnalogTrack::UpdatePosScale(const FVector& Pos)
{
    const FLOAT AbsMax = Pos.GetAbsMax();
    if (PosScale < AbsMax)
        PosScale = AbsMax;
}

// 0x0004a330
void AnalogTrack::Serialize(FArchive& Ar)
{
    if (Ar.Ver() >= 141)
    {
        Ar << PosScale << KeyPos << KeyQuat << KeyTime;
        if (Ar.Ver() < 151)
        {
            for (INT i = 0; i < KeyQuat.Num(); i++)
                KeyQuat[i] = FPackedQuat(UnpackOldQuat(KeyQuat[i]));
        }
        return;
    }

    // older tracks have full keys and float frame times, packed here
    INT Unused;
    TArray<FQuat> OldQuats;
    TArray<FVector> OldPositions;
    TArray<FLOAT> OldTimes;
    Ar << Unused << OldQuats << OldPositions << OldTimes;
    KeyQuat.Set(OldQuats.Num());
    KeyPos.Set(OldPositions.Num());
    const INT NumTimes = OldTimes.Num();
    KeyTime.Set(NumTimes > 1 ? NumTimes : 0);

    for (INT i = 0; i < KeyQuat.Num(); i++)
        KeyQuat[i] = FPackedQuat(OldQuats[i]);
    PosScale = 0.f;
    for (INT i = 0; i < KeyPos.Num(); i++)
        UpdatePosScale(OldPositions[i]);
    const FLOAT InvScale = 1.f / (PosScale + FLT_MIN);
    for (INT i = 0; i < KeyPos.Num(); i++)
        KeyPos[i] = FPackedPos(OldPositions[i], InvScale);

    // times become byte deltas; a gap over 255 frames gets keys inserted, blended between its neighbours
    INT Old = 0;
    for (INT i = 0; i < KeyTime.Num(); i++, Old++)
    {
        const FLOAT Next = Old < NumTimes - 1 ? OldTimes[Old + 1] : static_cast<FLOAT>(GOldSeqNumFrames);
        INT Delta = appRound(Next - OldTimes[Old]);
        while (Delta > 255)
        {
            KeyTime.InsertZeroed(i);
            KeyTime[i] = 255;
            if (KeyQuat.Num() > 1)
            {
                KeyQuat.InsertZeroed(i + 1);
                KeyQuat[i + 1] = FPackedQuat(FQuat::Slerp(KeyQuat[i].ToQuat(), KeyQuat[i + 2].ToQuat(), 255.f / Delta));
            }
            if (KeyPos.Num() > 1)
            {
                KeyPos.InsertZeroed(i + 1);
                const FVector Prev = KeyPos[i].ToVector(PosScale);
                const FVector Next = KeyPos[i + 2].ToVector(PosScale);
                KeyPos[i + 1] = FPackedPos((Next - Prev) * (255.f / Delta) + Prev, InvScale);
            }
            Delta -= 255;
            i++;
        }
        KeyTime[i] = static_cast<BYTE>(Delta);
    }
}

// 0x0007bf13
void FMeshAnimSeq::Serialize(FArchive& Ar)
{
    Ar << Unknown2C << Name << Groups << Unknown0C << NumFrames << Notifys << Rate;
    Ar << RateJitter << MinTweenTime << bRandomStart;
    if (Ar.Ver() < 143 && MinTweenTime < 0.f)
        MinTweenTime = 0.f;
    if (Ar.Ver() < 144)
        RandomWeight = 1.f;
    else
        Ar << RandomWeight;
}

// 0x000512a8
void FSkelAnimSeq::Serialize(FArchive& Ar)
{
    FMeshAnimSeq::Serialize(Ar);
    if (Ar.Ver() < 143 && Ar.IsLoading())
    {
        INT Unused;
        Ar << Unused;
    }
    Ar << Unknown50 << Unknown54;
    if (Ar.Ver() < 143)
        Unknown58 = 0.f;
    else
        Ar << Unknown58;
    if (Ar.Ver() < 141)
        GOldSeqNumFrames = NumFrames;
    Ar << Tracks;
}

// 0x000522c4
void UMeshAnimation::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    Ar << Version << RefBones << Moves;
}

// 0x00051f89
void UMeshAnimation::PostLoad()
{
    Super::PostLoad();
    for (INT i = 0; i < Moves.Num(); i++)
    {
        FSkelAnimSeq& Move = Moves[i];
        Move.Owner = this;
        Move.UpdateOldNotifies(GetOuter());
        if (RefBones[0].Name != FName(TEXT("Move")) || Move.Unknown50 != 0)
            continue;

        const AnalogTrack& Root = Move.Tracks[0];
        Move.RootTranslation = Root.KeyPos[Root.KeyPos.Num() - 1].ToVector(Root.PosScale) - Root.KeyPos[0].ToVector(Root.PosScale);
        // the last key's rotation times the inverse of the first
        const FQuat A = Root.KeyQuat[Root.KeyQuat.Num() - 1].ToQuat();
        const FQuat First = Root.KeyQuat[0].ToQuat();
        const FQuat B(0.f - First.X, 0.f - First.Y, 0.f - First.Z, First.W);
        Move.RootRotation = FQuat(
            (A.Y * B.Z + A.W * B.X + B.W * A.X) - A.Z * B.Y,
            (A.W * B.Y - B.Z * A.X) + A.Y * B.W + A.Z * B.X,
            ((A.W * B.Z + B.Y * A.X) - A.Y * B.X) + A.Z * B.W,
            ((A.W * B.W - A.X * B.X) - A.Y * B.Y) - A.Z * B.Z);

        for (INT j = 1; j < Root.KeyPos.Num(); j++)
        {
            const FPackedPos& P = Root.KeyPos[j];
            if (P.X != Root.KeyPos[0].X || P.Y != Root.KeyPos[0].Y || P.Z != Root.KeyPos[0].Z)
            {
                Move.Unknown54 |= 1;
                break;
            }
        }
        if (Move.Unknown54 & 1)
            continue;
        for (INT j = 1; j < Root.KeyQuat.Num(); j++)
        {
            const FQuat Q0 = Root.KeyQuat[0].ToQuat();
            const FQuat Q = Root.KeyQuat[j].ToQuat();
            if (Q.X != Q0.X || Q.Y != Q0.Y || Q.Z != Q0.Z || Q.W != Q0.W)
            {
                Move.Unknown54 |= 1;
                break;
            }
        }
    }
    ConstructMultiAnims();
}

// 0x000517b9. a group holds every move named like another move plus trailing digits ("Idle", "Idle1", "Idle2"),
// and replaces the groups the moves were saved with.
void UMeshAnimation::ConstructMultiAnims()
{
    MultiAnims.Empty();
    for (INT i = 0; i < Moves.Num(); i++)
        Moves[i].Groups.Empty();

    for (INT i = 0; i < Moves.Num(); i++)
    {
        FMeshMultiAnim Multi;
        Multi.Name = Moves[i].Name;
        for (INT j = 0; j < Moves.Num(); j++)
        {
            FString Base(*Moves[j].Name);
            while (Base.Len() && appIsDigit((*Base)[Base.Len() - 1]))
                Base = Base.Left(Base.Len() - 1);
            if (FString(*Multi.Name) == Base)
            {
                Multi.Anims.AddItem(&Moves[j]);
                Moves[j].Groups.AddUniqueItem(Multi.Name);
            }
        }
        if (Multi.Anims.Num() > 1)
            MultiAnims.AddItem(Multi);
        else
            Moves[i].Groups.Empty();
    }

    for (INT i = 0; i < MultiAnims.Num(); i++)
    {
        FMeshMultiAnim& Multi = MultiAnims[i];
        Multi.TotalWeight = 0.f;
        for (INT j = 0; j < Multi.Anims.Num(); j++)
            Multi.TotalWeight += Multi.Anims[j]->RandomWeight;
    }
}

// 0x00042ecd. the last sequence takes whatever weight the others leave.
FMeshAnimSeq* FMeshMultiAnim::SelectAnim() const
{
    const FLOAT Pick = appRand() * TotalWeight * (1.f / 32767.f);
    FLOAT Sum = 0.f;
    INT i = 0;
    for (; i < Anims.Num() - 1; i++)
    {
        Sum += Anims[i]->RandomWeight;
        if (Pick < Sum)
            break;
    }
    return Anims[i];
}

// 0x0007bdba
void FMeshAnimSeq::UpdateOldNotifies(UObject* Outer)
{
    for (INT i = 0; i < Notifys.Num(); i++)
    {
        FMeshAnimNotify& N = Notifys[i];
        if (N.Unknown4 == NAME_None)
            continue;
        UAnimNotify_Script* Script = static_cast<UAnimNotify_Script*>(
            UObject::StaticConstructObject(UAnimNotify_Script::StaticClass(), Outer, NAME_None, RF_Public, nullptr, GError));
        Script->NotifyName = N.Unknown4;
        N.Notify = Script;
        N.Unknown4 = NAME_None;
    }
}

// ---------------------------------------------------------------------------------------------- anim notifies

// 0x0004452d. the loop start as a fraction of the playing animation's frames.
void UAnimNotify_AnimLoopEnd::Notify(UMeshInstance* Instance, AActor* Owner)
{
    FLOAT Start = 0.f;
    if (!Owner)
        return;
    if (Instance)
    {
        FPlayAnim Anim = Instance->GetActiveAnim(NAME_None);
        if (Anim.Sequence != NAME_None)
        {
            if (const FMeshAnimSeq* Seq = Instance->Mesh->GetAnimNamed(Anim.Sequence, 1))
                Start = LoopStart / (FLOAT)Seq->NumFrames;
        }
    }
    Owner->eventAnimLoopEnd(Start);
}

// spawns the projectile at the owner moved by the offset, plus the bone's place and turn when there is a bone
void UAnimNotify_CreateProjectile::Notify(UMeshInstance* Instance, AActor* Owner)
{
    if (!ProjectileClass)
        return;
    FVector Location = Owner->Location;
    FRotator Rotation = Owner->Rotation;
    USkeletalMeshInstance* SkelInstance = Cast<USkeletalMeshInstance>(Instance);
    if (Bone == NAME_None || !SkelInstance)
    {
        Location = Location + OffsetLocation;
        Rotation = Rotation + OffsetRotation;
    }
    else
    {
        FMatrix BoneCoords = SkelInstance->GetBoneCoords(SkelInstance->MatchRefBone(Bone), 1);
        Location = Location + OffsetLocation + FVector(BoneCoords.M[3][0], BoneCoords.M[3][1], BoneCoords.M[3][2]);
        Rotation = Rotation + (OffsetRotation + BoneCoords.Rotator());
    }
    AActor* Projectile = Owner->XLevel->SpawnActor(ProjectileClass, NAME_None, Location, Rotation, NULL, 0, 0, Owner, NULL);
    if (Projectile)
    {
        Projectile->DrawScale3D = DrawScale3D;
        Projectile->LifeSpan = LifeSpan;
    }
}

// 0x00046bdf. the owner's effects with the tag go; emitters can be left to die out.
void UAnimNotify_DestroyEffect::Notify(UMeshInstance* Instance, AActor* Owner)
{
    if (DestroyTag == NAME_None)
        return;
    for (INT i = Owner->XLevel->Actors.Num() - 1; i >= 0; i--)
    {
        AActor* Actor = Owner->XLevel->Actors[i];
        if (!Actor || Actor->Owner != Owner || Actor->Tag != DestroyTag)
            continue;
        if (bExpireParticles)
        {
            if (AEmitter* Emitter = Cast<AEmitter>(Actor))
            {
                Emitter->Kill();
                continue;
            }
        }
        Owner->XLevel->DestroyActor(Actor, 0);
    }
}

// spawns EffectClass at the bone, or at the owner without one, and can attach it
void UAnimNotify_Effect::Notify(UMeshInstance* Instance, AActor* Owner)
{
    if (!EffectClass)
        return;
    USkeletalMeshInstance* SkelInst = Cast<USkeletalMeshInstance>(Instance);
    FVector SpawnLocation;
    FRotator SpawnRotation;
    if (Bone == NAME_None || !SkelInst)
    {
        SpawnLocation = Owner->Location;
        SpawnRotation = Owner->Rotation;
    }
    else
    {
        const FMatrix M = SkelInst->GetBoneCoords(Bone, 0);
        SpawnRotation = M.Rotator() - OffsetRotation;
        SpawnLocation = FVector(OffsetLocation.X * M.M[0][0] + OffsetLocation.Y * M.M[1][0] + OffsetLocation.Z * M.M[2][0] + M.M[3][0],
                                OffsetLocation.X * M.M[0][1] + OffsetLocation.Y * M.M[1][1] + OffsetLocation.Z * M.M[2][1] + M.M[3][1],
                                OffsetLocation.X * M.M[0][2] + OffsetLocation.Y * M.M[1][2] + OffsetLocation.Z * M.M[2][2] + M.M[3][2]);
    }
    AActor* Effect = Owner->XLevel->SpawnActor(EffectClass, NAME_None, SpawnLocation, SpawnRotation, nullptr, 0, 0, Owner);
    if (!Effect)
        return;
    if (Tag != NAME_None)
        Effect->Tag = Tag;
    Effect->DrawScale = DrawScale;
    Effect->DrawScale3D = DrawScale3D;
    if (!Attach || !SkelInst)
        return;
    if (Bone != NAME_None)
        Owner->AttachToBone(Effect, Bone);
    else
        Effect->SetBase(Owner, FVector(0.f, 0.f, 1.f), 1);
    Effect->RelativeLocation = OffsetLocation;
    Effect->RelativeRotation = OffsetRotation;
    // the xbox stores this without checking the effect is an emitter
    if (AEmitter* Emitter = Cast<AEmitter>(Effect))
        Emitter->SkeletalMeshActor = Owner;
}

void UAnimNotify_Footstep::Notify(UMeshInstance* Instance, AActor* Owner)
{
    if (Owner)
        Owner->PlayFootstepSound(Owner->LastTouchedMaterialType, TypeOfWalk, DefaultSound);
}

// 0x0004966e. the impulse and velocity directions are in the pawn's frame. a live pawn is killed with a million
// damage carrying the impulse (and loses god mode); a dead one goes straight to ragdoll with it as tear off momentum.
void UAnimNotify_GoRagdoll::Notify(UMeshInstance* Instance, AActor* Owner)
{
    APawn* Pawn = Cast<APawn>(Owner);
    if (!Pawn || !Pawn->MeshInstance || Pawn->RagdollOverride == TEXT(""))
        return;
    const FMatrix Frame = FRotationTranslationMatrix(Pawn->Rotation, FVector(0.f, 0.f, 0.f));
    const FVector ImpulseDir = Frame.TransformNormal(InitialImpulse.SafeNormal());
    const FVector VelocityDir = Frame.TransformNormal(InitialVelocity.SafeNormal());
    FVector HitLocation = Pawn->Location;
    if (Bone != NAME_None)
    {
        const FMatrix Coords = static_cast<USkeletalMeshInstance*>(Pawn->MeshInstance)->GetBoneCoords(Bone, 0);
        HitLocation = FVector(Coords.M[3][0], Coords.M[3][1], Coords.M[3][2]);
    }
    Pawn->bDisallowPainAnims = 1;
    Pawn->Velocity = Pawn->Velocity + VelocityDir * VelocityMagnitude;
    if (PriorityRagdoll)
        Pawn->bPriorityRagdoll = 1;
    if (Pawn->Health > 0.f)
    {
        Pawn->ArmorFactor = 0.f;
        if (Pawn->Controller)
            Pawn->Controller->bGodMode = 0;
        Pawn->eventTakeDamage(1000000.f, nullptr, HitLocation, ImpulseDir * ImpulseMagnitude, ImpulseDamageType, Bone);
        return;
    }
    Pawn->TearOffMomentum = ImpulseDir * ImpulseMagnitude;
    Pawn->eventGoRagDoll(ImpulseDamageType, HitLocation);
}

// 0x00044600. only a player's weapon holsters its attachment.
void UAnimNotify_HolsterAttachment::Notify(UMeshInstance* Instance, AActor* Owner)
{
    AWeapon* Weapon = Cast<AWeapon>(Owner);
    if (!Weapon)
        return;
    APawn* Holder = Cast<APawn>(Weapon->Owner);
    if (Holder && Cast<APlayerController>(Holder->Controller))
        Weapon->eventHolsterAttachment();
}

// only a player's weapon loads its attachment
void UAnimNotify_LoadAttachment::Notify(UMeshInstance* Instance, AActor* Owner)
{
    AWeapon* Weapon = Cast<AWeapon>(Owner);
    if (!Weapon)
        return;
    APawn* P = Cast<APawn>(Weapon->Owner);
    if (P && Cast<APlayerController>(P->Controller))
        Weapon->eventLoadAttachment();
}

// 0x0005059d. adds the subaction to the running scene from the current time on.
void UAnimNotify_MatSubAction::Notify(UMeshInstance* Instance, AActor* Owner)
{
    if (!SubAction)
        return;
    for (INT i = 0; i < Owner->XLevel->Actors.Num(); i++)
    {
        AActor* Actor = Owner->XLevel->Actors[i];
        if (!Actor || Actor->bDeleteMe)
            continue;
        ASceneManager* Scene = Cast<ASceneManager>(Actor);
        if (!Scene || !Scene->bIsRunning)
            continue;
        Scene->SubActions.AddItem(SubAction);
        SubAction->PctStarting = Scene->CurrentTime / Scene->TotalSceneTime;
        SubAction->PctEnding = (SubAction->Duration + Scene->CurrentTime) / Scene->TotalSceneTime;
        SubAction->PctDuration = SubAction->PctEnding - SubAction->PctStarting;
        SubAction->Status = 1;
        GLog->Logf(NAME_Log, TEXT("AnimNotify_MatSubAction %s: attached subaction %s to scene %s"), GetName(), SubAction->GetName(), Scene->GetName());
        return;
    }
    GLog->Logf(NAME_Log, TEXT("AnimNotify_MatSubAction %s: unable to find current SceneManager"), GetName());
}

// 0x00046d0f
void UAnimNotify_MeleeHit::Notify(UMeshInstance* Instance, AActor* Owner)
{
    if (APawn* Pawn = Cast<APawn>(Owner))
        Pawn->eventDoMeleeAttack(BoneName, Offset);
    else if (AWeapon* Weapon = Cast<AWeapon>(Owner))
        Weapon->eventDoMeleeAttack();
}

// 0x00049a9b. a weapon releases its own; a bot's pawn spawns its grenade at the bone and throws it at its enemy,
// or along the release direction without one.
void UAnimNotify_ReleaseGrenade::Notify(UMeshInstance* Instance, AActor* Owner)
{
    if (!Owner)
        return;
    if (AWeapon* Weapon = Cast<AWeapon>(Owner))
    {
        Weapon->eventReleaseGrenade();
        return;
    }
    APawn* Pawn = Cast<APawn>(Owner);
    if (!Pawn)
        return;
    AAIController* Bot = Cast<AAIController>(Pawn->Controller);
    if (!Bot || !Pawn->CurrentGrenade || !Pawn->Mesh || !Pawn->MeshInstance)
        return;
    FMatrix BoneCoords = static_cast<USkeletalMeshInstance*>(Pawn->MeshInstance)->GetBoneCoords(Bone, 0);
    FVector Start(BoneCoords.M[3][0], BoneCoords.M[3][1], BoneCoords.M[3][2]);
    UClass* GrenadeClass = Pawn->ReturnGrenadeClass ? Pawn->ReturnGrenadeClass : Pawn->CurrentGrenade->AmmoType->ProjectileClass;
    AActor* Grenade = Pawn->XLevel->SpawnActor(GrenadeClass, NAME_None, Start, FRotator(0, 0, 0), NULL, 0, 0, NULL, Pawn);
    if (!Grenade)
        return;
    if (!Bot->Enemy)
    {
        FVector Throw = ReleaseDirection.SafeNormal() * ReleaseSpeed;
        Grenade->Velocity = FRotationTranslationMatrix(Pawn->Rotation, FVector(0.f, 0.f, 0.f)).TransformNormal(Throw);
    }
    else
        Grenade->Velocity = Pawn->CalcTrajectoryVelocity(Start, Bot->Enemy->Location, 1200.f, UseFlatTrajectory);
}

// 0x000495d0. calls NotifyName on the owner, through its delegate property when the function is a delegate.
void UAnimNotify_Script::Notify(UMeshInstance* Instance, AActor* Owner)
{
    if (NotifyName == NAME_None)
        return;
    UFunction* Function = Owner->FindFunction(NotifyName);
    if (!Function)
        return;
    if (!(Function->FunctionFlags & FUNC_Delegate))
    {
        Owner->ProcessEvent(Function, nullptr);
        return;
    }
    // faithful: no test that the property exists
    UDelegateProperty* Delegate = FindField<UDelegateProperty>(Owner->GetClass(), *FString::Printf(TEXT("__%s__Delegate"), *NotifyName));
    Owner->ProcessDelegate(NotifyName, reinterpret_cast<FScriptDelegate*>(reinterpret_cast<BYTE*>(Owner) + Delegate->Offset), nullptr);
}

void UAnimNotify_Scripted::Notify(UMeshInstance* Instance, AActor* Owner)
{
    eventNotifyScript(Owner);
}

// played by the audio subsystem, so a server without one hears nothing
void UAnimNotify_Sound::Notify(UMeshInstance* Instance, AActor* Owner)
{
    if (Sound && Owner && Owner->XLevel->Engine->Audio)
        Owner->XLevel->Engine->Audio->CheckHearSound(Owner, Sound);
}

// 0x00046c8a. the pawn's sound for the cue, played where it stands.
void UAnimNotify_SoundCue::Notify(UMeshInstance* Instance, AActor* Owner)
{
    APawn* Pawn = Cast<APawn>(Owner);
    if (!Pawn)
        return;
    USound* Sound = Pawn->GetSoundFromCue(Cue, MinInterval, 1);
    if (Sound && Owner && Owner->XLevel->Engine->Audio)
        Owner->XLevel->Engine->Audio->PlayUSound(Owner, Sound, Owner->Location, 0, -1.f, 0, 0.f);
}

// 0x00044499. a pawn's controller throws and the pawn goes to idle state 2; a weapon's holder's controller throws.
void UAnimNotify_ThrowScav::Notify(UMeshInstance* Instance, AActor* Owner)
{
    if (APawn* Pawn = Cast<APawn>(Owner))
    {
        Pawn->Controller->eventThrowScav();
        Pawn->CurrentIdleState = 2;
    }
    else if (Cast<AWeapon>(Owner) && Owner->Owner)
        ((APawn*)Owner->Owner)->Controller->eventThrowScav();
}

// 0x000444f1
void UAnimNotify_ToggleFlashlight::Notify(UMeshInstance* Instance, AActor* Owner)
{
    APawn* Pawn = Cast<APawn>(Owner);
    if (!Pawn || !Pawn->Flashlight)
        return;
    if (TurnLightOn)
        Pawn->Flashlight->eventTurnOn();
    else
        Pawn->Flashlight->eventTurnOff();
}

// 0x00044660
void UAnimNotify_TurretFire::Notify(UMeshInstance* Instance, AActor* Owner)
{
    if (AWeapon* Weapon = Cast<AWeapon>(Owner))
        Weapon->eventTurretFire();
}

void KPlaceRagdollBodies(USkeletalMeshInstance* Inst);

// 0x001680e8. a line against a ragdoll tests each part and reports the nearest hit, or the first with
// TRACE_StopAtFirstHit; the bone hit is kept in LastHitBone.
UBOOL USkeletalMesh::LineCheck(FCheckResult& Result, AActor* Owner, const FVector& End, const FVector& Start, const FVector& Extent, DWORD ExtraNodeFlags, DWORD TraceFlags)
{
    FPortZone PortZone(PZ_LineMesh, GetFName().GetIndex(), 0);
    USkeletalMeshInstance* Instance = Cast<USkeletalMeshInstance>(MeshGetInstance(Owner));
    if (!Instance)
        return 1;
    if (Extent != FVector(0.f, 0.f, 0.f) || !Instance->KSkelModels.Num())
        return UPrimitive::LineCheck(Result, Owner, End, Start, Extent, ExtraNodeFlags, TraceFlags);
    KPlaceRagdollBodies(Instance);
    const FVector KStart = KU2MEPosition(Start);
    const FVector KEnd = KU2MEPosition(End);
    McdLineSegResult Best;
    Best.Distance = FLT_MAX;
    INT BestBone = INDEX_NONE;
    const INT First = Max(Instance->KSkelFirstBone, 0);
    const INT Last = Min(Instance->KSkelLastBone, Instance->KSkelJoints.Num() - 1);
    for (INT i = First; i <= Last; i++)
    {
        McdModel* Model = Instance->KSkelModels[i];
        if (!Model)
            continue;
        INT (*Test)(McdModel*, const FLOAT*, const FLOAT*, McdLineSegResult*) = McdGeometryGetLineSegIntersect(McdModelGetGeometry(Model));
        McdLineSegResult Hit;
        if (!Test || !Test(Model, &KStart.X, &KEnd.X, &Hit))
            continue;
        if (BestBone == INDEX_NONE || Hit.Distance < Best.Distance)
        {
            Best = Hit;
            BestBone = i;
        }
        // TRACE_StopAtFirstHit
        if (BestBone != INDEX_NONE && (TraceFlags & 0x200))
            break;
    }
    if (BestBone == INDEX_NONE)
    {
        Instance->LastHitBone = INDEX_NONE;
        return 1;
    }
    Result.Location = KME2UPosition(Best.Position);
    Result.Normal = FVector(Best.Normal[0], Best.Normal[1], Best.Normal[2]);
    Result.Primitive = this;
    Result.Item = BestBone;
    Result.Actor = Owner;
    Result.Time = Best.Distance / (KEnd - KStart).Size();
    if (Materials.Num() > 0)
        Result.Material = Materials[0];
    Result.TypeOfMaterial = Owner->TypeOfMaterial;
    Instance->LastHitBone = BestBone;
    return 0;
}

// 0x00041f69
void USkeletalMeshInstance::ForceBoneRefresh()
{
    AActor* Owner = GetActor();
    if (Owner)
    {
        INT LODRequest;
        GetFrame(Owner, nullptr, nullptr, 0, LODRequest, 2);
    }
}

INT FSkinnedVertexStream::GetSize()
{
    return (bFromInstance ? Owner->GetSkinnedVertexCount() : Vertices.Num()) * sizeof(FUntransformedVertex);
}

void FSkinnedVertexStream::GetStreamData(void* Dest)
{
    if (bFromInstance && Owner)
        Owner->SkinVertices(static_cast<FUntransformedVertex*>(Dest));
    else
        memcpy(Dest, Vertices.GetData(), Vertices.Num() * sizeof(FUntransformedVertex));
}

void FStaticLODModel::CalcPointNormals()
{
    if (Faces.Num() == 0)
        return;
    TArray<FVector> Normals;
    Normals.AddZeroed(SkinPoints.Num());
    for (INT FaceIndex = 0; FaceIndex < Faces.Num(); FaceIndex++)
    {
        const FMeshFace& Face = Faces[FaceIndex];
        const INT Index0 = Wedges[Face.Wedges[0]].VertexIndex;
        const INT Index1 = Wedges[Face.Wedges[1]].VertexIndex;
        const INT Index2 = Wedges[Face.Wedges[2]].VertexIndex;
        const FVector& P0 = SkinPoints[Index0].Point;
        const FVector& P1 = SkinPoints[Index1].Point;
        const FVector& P2 = SkinPoints[Index2].Point;
        const FVector Normal((P0.Y - P1.Y) * (P2.Z - P0.Z) - (P0.Z - P1.Z) * (P2.Y - P0.Y),
            (P0.Z - P1.Z) * (P2.X - P0.X) - (P2.Z - P0.Z) * (P0.X - P1.X),
            (P2.Y - P0.Y) * (P0.X - P1.X) - (P0.Y - P1.Y) * (P2.X - P0.X));
        Normals[Index0] = Normals[Index0] + Normal;
        Normals[Index1] = Normals[Index1] + Normal;
        Normals[Index2] = Normals[Index2] + Normal;
    }
    for (INT Index = 0; Index < Normals.Num(); Index++)
    {
        FVector& Normal = Normals[Index];
        const FLOAT Size = appSqrt(Normal.X * Normal.X + Normal.Y * Normal.Y + Normal.Z * Normal.Z + 9.999999747378752e-05f);
        Normal = Normal * (1.f / Size);
        const INT X = appRound((Normal.X + 1.f) * 511.f);
        const INT Y = appRound((Normal.Y + 1.f) * 511.f);
        const INT Z = appRound((Normal.Z + 1.f) * 511.f);
        SkinPoints[Index].Unknown0C = static_cast<DWORD>(X & 0x3ff) | static_cast<DWORD>(Y & 0x3ff) << 10 | static_cast<DWORD>(Z & 0x3ff) << 20;
    }
}

void FStaticLODModel::OptimizeFaceOrder()
{
    TArray<INT> WedgeUsed;
    WedgeUsed.AddZeroed(Wedges.Num());
    TArray<INT> FaceUsed;
    FaceUsed.AddZeroed(Faces.Num());
    TArray<INT> Order;
    Order.AddItem(0);
    INT Current = 0;
    for (INT Step = 0; Step < Faces.Num() - 1; Step++)
    {
        FaceUsed[Current] = 1;
        const FMeshFace& Last = Faces[Current];
        INT Previous[3];
        for (INT Corner = 0; Corner < 3; Corner++)
        {
            Previous[Corner] = Last.Wedges[Corner];
            WedgeUsed[Previous[Corner]] = 1;
        }
        INT Best = -1;
        INT BestScore = -1;
        for (INT Candidate = 0; Candidate < Faces.Num(); Candidate++)
        {
            if (FaceUsed[Candidate])
                continue;
            const FMeshFace& Face = Faces[Candidate];
            INT Score = 0;
            for (INT Corner = 0; Corner < 3; Corner++)
            {
                const INT Used = WedgeUsed[Face.Wedges[Corner]];
                for (INT Other = 0; Other < 3; Other++)
                {
                    if (Previous[Other] == Face.Wedges[Corner])
                        Score += 0x10;
                    Score += Used;
                }
            }
            if (Face.MaterialIndex != Last.MaterialIndex)
                Score = 0;
            if (BestScore < Score || Best == -1)
            {
                Best = Candidate;
                BestScore = Score;
            }
        }
        Order.AddItem(Best);
        Current = Best;
    }
    TArray<FMeshFace> Sorted;
    for (INT Index = 0; Index < Faces.Num(); Index++)
        Sorted.AddItem(Faces[Order[Index]]);
    for (INT Index = 0; Index < Faces.Num(); Index++)
        Faces[Index] = Sorted[Index];
}

// 0x0016619b. by point, heaviest first, then by bone.
static int CompareInfluences(const void* A, const void* B)
{
    const FVertInfluence& X = *static_cast<const FVertInfluence*>(A);
    const FVertInfluence& Y = *static_cast<const FVertInfluence*>(B);
    if (X.PointIndex != Y.PointIndex)
        return X.PointIndex < Y.PointIndex ? -1 : 1;
    if (X.Weight != Y.Weight)
        return Y.Weight < X.Weight ? -1 : 1;
    return X.BoneIndex < Y.BoneIndex ? -1 : (X.BoneIndex > Y.BoneIndex ? 1 : 0);
}

void FStaticLODModel::TrimUnused()
{
    TArray<INT> PointRemap;
    PointRemap.AddZeroed(Points.Num());
    TArray<INT> WedgeRemap;
    WedgeRemap.AddZeroed(Wedges.Num());
    TArray<FMeshWedge> NewWedges;
    TArray<FVector> NewPoints;
    INT NumWedges = 0;
    INT NumPoints = 0;
    for (INT FaceIndex = 0; FaceIndex < Faces.Num(); FaceIndex++)
    {
        FMeshFace& Face = Faces[FaceIndex];
        for (INT Corner = 0; Corner < 3; Corner++)
        {
            const INT Wedge = Face.Wedges[Corner];
            if (WedgeRemap[Wedge] == 0)
            {
                WedgeRemap[Wedge] = ++NumWedges;
                const INT Point = Wedges[Wedge].VertexIndex;
                if (PointRemap[Point] == 0)
                {
                    PointRemap[Point] = ++NumPoints;
                    NewPoints.AddItem(Points[Point]);
                }
                FMeshWedge Remapped = Wedges[Wedge];
                Remapped.VertexIndex = static_cast<_WORD>(PointRemap[Point] - 1);
                NewWedges.AddItem(Remapped);
            }
            Face.Wedges[Corner] = static_cast<_WORD>(WedgeRemap[Wedge] - 1);
        }
    }
    Wedges.Empty();
    for (INT Index = 0; Index < NewWedges.Num(); Index++)
        Wedges.AddItem(NewWedges[Index]);
    Points.Empty();
    for (INT Index = 0; Index < NewPoints.Num(); Index++)
        Points.AddItem(NewPoints[Index]);

    for (INT Index = 0; Index < Influences.Num(); Index++)
        Influences[Index].PointIndex = static_cast<_WORD>(PointRemap[Influences[Index].PointIndex] - 1);
    qsort(&Influences[0], Influences.Num(), sizeof(FVertInfluence), CompareInfluences);

    INT LastPoint = -1;
    INT InPoint = 0;
    for (INT Index = 0; Index < Influences.Num(); Index++)
    {
        FVertInfluence& Influence = Influences[Index];
        if (LastPoint != Influence.PointIndex)
            InPoint = 0;
        InPoint++;
        if (UnknownD4 < InPoint || Points.Num() <= Influence.PointIndex)
            Influence.Weight = 0.f;
        LastPoint = Influence.PointIndex;
    }
    for (INT Index = Influences.Num() - 1; Index >= 0; Index--)
    {
        if (Influences[Index].Weight < 0.009999999776482582f)
            Influences.Remove(Index, 1);
    }
    LastPoint = -1;
    INT Run = 0;
    FLOAT Total = 0.f;
    // the xbox only rescales a run when the next one starts, so the last point's weights stay as they are
    for (INT Index = 0; Index < Influences.Num(); Index++)
    {
        if (LastPoint != Influences[Index].PointIndex)
        {
            if (Run != 0 && Total != 1.f)
            {
                for (INT Back = 1; Back <= Run; Back++)
                    Influences[Index - Back].Weight *= 1.f / Total;
            }
            Run = 0;
            Total = 0.f;
            LastPoint = Influences[Index].PointIndex;
        }
        Run++;
        Total += Influences[Index].Weight;
    }
}

void FStaticLODModel::BuildSkinData(USkeletalMesh* Mesh)
{
    Sections.Empty();
    SkinPoints.Empty();
    SkinData.Empty();
    IndexBuffer.Indices.Empty();
    SkinPoints.AddZeroed(Points.Num());
    for (INT Index = 0; Index < Points.Num(); Index++)
        SkinPoints[Index].Point = Points[Index];
    CalcPointNormals();

    TArray<INT> PointUses;
    PointUses.AddZeroed(SkinPoints.Num());
    TArray<INT> PointSeen;
    PointSeen.AddZeroed(SkinPoints.Num());
    TArray<INT> WedgeShare;
    WedgeShare.AddZeroed(Wedges.Num());
    for (INT Index = 0; Index < Wedges.Num(); Index++)
    {
        if (++PointUses[Wedges[Index].VertexIndex] == 1)
            WedgeShare[Index] = -1;
    }
    INT NumShared = 0;
    for (INT Index = 0; Index < Wedges.Num(); Index++)
    {
        INT& Uses = PointUses[Wedges[Index].VertexIndex];
        if (Uses > 1)
        {
            if (WedgeShare[Index] == -1)
            {
                WedgeShare[Index] = 0;
                Uses = ++NumShared;
            }
            else if (WedgeShare[Index] == 0)
            {
                WedgeShare[Index] = Uses;
            }
        }
    }
    PointUses.Empty();
    UnknownD0 = NumShared;

    INT Cursor = 0;
    for (INT Index = 0; Index < Wedges.Num(); Index++)
    {
        const FMeshWedge& Wedge = Wedges[Index];
        const INT Share = WedgeShare[Index];
        if (Share < 1)
        {
            INT Next = Cursor;
            INT Count = 0;
            for (; Next < Influences.Num() && Influences[Next].PointIndex == Wedge.VertexIndex; Next++)
                Count++;
            if (Count == 0)
                GLog->Logf(TEXT("NULL VERTEX INFLUENCE DETECTED."));
            if (Count > 7)
            {
                GLog->Logf(TEXT("INFLUENCES OVERFLOW: [%i]"), Count);
                Count = 7;
            }
            DWORD Head = static_cast<DWORD>(Min(Count, 8) - 1) << 28;
            if (Share == 0)
                Head |= 0x80000000;
            for (INT Slot = 0; Slot < Count; Slot++)
            {
                const FVertInfluence& Influence = Influences[Cursor + Slot];
                const DWORD Bone = Influence.BoneIndex < Mesh->RefSkeleton.Num() ? Influence.BoneIndex : 0;
                SkinData.AddItem(static_cast<DWORD>(static_cast<INT>(Influence.Weight * 65535.f)) << 12 | Bone * 6 | Head);
                Head = 0;
            }
            if (Count == 0)
                SkinData.AddItem(0xffff000);
            Cursor = Next;
            SkinData.AddItem(*reinterpret_cast<const DWORD*>(&Wedge.U));
            SkinData.AddItem(*reinterpret_cast<const DWORD*>(&Wedge.V));
            PointSeen[Wedge.VertexIndex] = -1;
        }
        else
        {
            SkinData.AddItem(static_cast<DWORD>((Share * 3 - 3) * 2) | 0xf0000000);
            SkinData.AddItem(*reinterpret_cast<const DWORD*>(&Wedge.U));
            SkinData.AddItem(*reinterpret_cast<const DWORD*>(&Wedge.V));
        }
    }
    SkinData.AddItem(0xffffffff);

    for (INT FaceIndex = 0; FaceIndex < Faces.Num(); FaceIndex++)
    {
        for (INT Corner = 0; Corner < 3; Corner++)
            IndexBuffer.Indices.AddItem(Faces[FaceIndex].Wedges[Corner]);
    }
    IndexBuffer.Revision++;
    if (IndexBuffer.Revision < 1)
        IndexBuffer.Revision = 1;

    Unknown14 = Wedges.Num();
    FSkelMeshSection* Section = nullptr;
    for (INT FaceIndex = 0; FaceIndex < Faces.Num(); FaceIndex++)
    {
        const FMeshFace& Face = Faces[FaceIndex];
        if (!Section || Section->MaterialIndex != Face.MaterialIndex)
        {
            const INT NewIndex = Sections.AddZeroed(1);
            Section = &Sections[NewIndex];
            Section->Unknown10 = static_cast<_WORD>(FaceIndex);
            Section->MaterialIndex = Face.MaterialIndex;
            Section->Unknown12 = 0;
            Section->Unknown4 = static_cast<_WORD>(Wedges.Num());
            Section->Unknown6 = 0;
        }
        Section->Unknown12++;
        for (INT Corner = 0; Corner < 3; Corner++)
        {
            Section->Unknown4 = Min(Section->Unknown4, Face.Wedges[Corner]);
            Section->Unknown6 = Max(Section->Unknown6, Face.Wedges[Corner]);
        }
    }
    for (INT Index = 0; Index < Sections.Num(); Index++)
        Sections[Index].Unknown8 = static_cast<_WORD>(Sections[Index].Unknown6 - Sections[Index].Unknown4 + 1);
}

void FStaticLODModel::ClearRenderData()
{
    SkinData.Empty();
    SkinPoints.Empty();
    Sections.Empty();
    Sections2.Empty();
    IndexBuffer.Indices.Empty();
    IndexBuffer2.Indices.Empty();
    // pc (engine 0x105165d0) and xbox: the skin vertex stream is emptied as well
    VertexStream.Vertices.Empty();
    Unknown70.Empty();
    Faces.Empty();
    Points.Empty();
    Influences.Empty();
    Wedges.Empty();
}

void USkeletalMesh::GenerateLodModel(INT Index, FLOAT Rate, FLOAT ScreenSize, INT MaxInfluences, UBOOL bReorder)
{
    if (Index >= 9 || Index < 0)
        return;
    Points.Load();
    RawWedges.Load();
    RawFaces.Load();
    RawInfluences.Load();
    Unknown18C.Load();
    Unknown1A0.Load();
    if (Rate == 0.f)
    {
        if (Index == LODModels.Num() - 1)
            LODModels.Remove(Index, 1);
        return;
    }
    while (LODModels.Num() <= Index)
        new (&LODModels[LODModels.AddZeroed(1)]) FStaticLODModel();
    FStaticLODModel& Model = LODModels[Index];
    Model.ClearRenderData();
    Model.UnknownC8 = ScreenSize;
    if (Rate == 1.f)
    {
        Model.Faces.AddZeroed(RawFaces.Num());
        for (INT Face = 0; Face < RawFaces.Num(); Face++)
        {
            Model.Faces[Face].MaterialIndex = RawFaces[Face].MaterialIndex;
            for (INT Corner = 0; Corner < 3; Corner++)
                Model.Faces[Face].Wedges[Corner] = RawFaces[Face].Wedges[Corner];
        }
    }
    else if (Unknown1A0.Num())
    {
        const INT Kept = Min(appRound(Max(Points.Num() * Rate, static_cast<FLOAT>(Unknown124))), Points.Num());
        for (INT Face = 0; Face < RawFaces.Num(); Face++)
        {
            if (static_cast<INT>(Unknown1A0[Face]) > Kept)
                continue;
            FMeshFace Collapsed;
            for (INT Corner = 0; Corner < 3; Corner++)
            {
                INT Wedge = RawFaces[Face].Wedges[Corner];
                while (Kept <= static_cast<INT>(RawWedges[Wedge].VertexIndex) && Wedge != 0)
                {
                    Wedge = Unknown18C[Wedge];
                    if (RawWedges.Num() <= Wedge)
                    {
                        GLog->Logf(TEXT("WrongCollapse.. wedgeIdx %i"), Wedge);
                        Wedge = 0;
                    }
                }
                Collapsed.Wedges[Corner] = static_cast<_WORD>(Wedge);
            }
            if (Collapsed.Wedges[0] != Collapsed.Wedges[1] && Collapsed.Wedges[0] != Collapsed.Wedges[2])
            {
                Collapsed.MaterialIndex = RawFaces[Face].MaterialIndex;
                Model.Faces.AddItem(Collapsed);
            }
        }
    }
    Model.Wedges.AddZeroed(RawWedges.Num());
    for (INT Wedge = 0; Wedge < RawWedges.Num(); Wedge++)
        Model.Wedges[Wedge] = RawWedges[Wedge];
    Model.Points.AddZeroed(Points.Num());
    for (INT Point = 0; Point < Points.Num(); Point++)
        Model.Points[Point] = Points[Point];
    Model.Influences.AddZeroed(RawInfluences.Num());
    for (INT Influence = 0; Influence < RawInfluences.Num(); Influence++)
        Model.Influences[Influence] = RawInfluences[Influence];
    Model.UnknownCC = 0.019999999552965164f;
    Model.UnknownD4 = Clamp(MaxInfluences, 1, 7);
    if (bReorder)
        Model.OptimizeFaceOrder();
    Model.TrimUnused();
    Model.BuildSkinData(this);
}

// 0x00042fa6
void USkeletalMesh::Destroy()
{
    for (INT Pass = 0; Pass < 2; Pass++)
    {
        for (INT i = 0; i < LODModels.Num(); i++)
        {
            TArray<FSkelMeshSection>& List = Pass == 0 ? LODModels[i].Sections : LODModels[i].Sections2;
            for (INT j = 0; j < List.Num(); j++)
            {
                delete static_cast<FCompiledPushBuffer*>(List[j].Unknown1C);
                List[j].Unknown1C = nullptr;
            }
        }
    }
    if (!GIsGarbageCollecting && KarmaProps)
    {
        delete KarmaProps;
        KarmaProps = nullptr;
    }
    Super::Destroy();
}

// 0x00049515. the cue is stored by name so enum changes keep the same cue.
void UAnimNotify_SoundCue::PostLoad()
{
    Super::PostLoad();
    UByteProperty* Prop = Cast<UByteProperty>(FindField<UProperty>(GetClass(), TEXT("Cue")));
    if (!Prop)
        return;
    INT Index = INDEX_NONE;
    if (Prop->Enum->Names.FindItem(EnumName, Index))
        Cue = static_cast<BYTE>(Index);
    else if (Cue < Prop->Enum->Names.Num())
        EnumName = Prop->Enum->Names[Cue];
}

// 0x00046d56
void USkeletalMeshInstance::DebugAnim(FOutputDevice& Out)
{
    ULodMeshInstance::DebugAnim(Out);
    for (INT i = 0; i < Directors.Num(); i++)
    {
        const FBoneDirectorTrack& Director = Directors[i];
        if (Director.MaxAngle >= 0.f)
        {
            const INT Bone = static_cast<INT>(Director.Bone.Value << 1) >> 1;
            const FName BoneName = Mesh ? static_cast<USkeletalMesh*>(Mesh)->RefSkeleton[Bone].Name : FName(NAME_None);
            Out.Logf(TEXT("BoneDirector: %s Angle: %.2f AngleLimit: %.2f\n"), *BoneName,
                static_cast<DOUBLE>(Director.LastQuat.RotationAngleFast() * 57.295776f),
                static_cast<DOUBLE>(Director.MaxAngle * 57.295776f));
        }
    }
}

// 0x00049591
void UAnimNotify_SoundCue::PostEditChange()
{
    Revision++;
    UByteProperty* Prop = Cast<UByteProperty>(FindField<UProperty>(GetClass(), TEXT("Cue")));
    if (Prop)
        EnumName = Prop->Enum->Names[Cue];
}

// 0x0004c097. CT's name for the class: loads the level's custom animation sets into their meshes.
void ALevelInfo::PostLoad()
{
    Super::PostLoad();
    for (INT i = 0; i < CustomMeshSets.Num(); i++)
    {
        USkeletalMesh* Mesh = Cast<USkeletalMesh>(CustomMeshSets[i].Mesh);
        if (Mesh)
            Mesh->AddSkelAnim(CustomMeshSets[i].Set, 0);
    }
}

// 0x000eb4eb. FSkelAnimSeq::TranslationSpeed: the root's travel per second.
static FLOAT TranslationSpeed(const FSkelAnimSeq& Seq)
{
    if (Seq.NumFrames < 2)
        return 0.f;
    return Seq.Rate / static_cast<FLOAT>(Seq.NumFrames - 1) * Seq.RootTranslation.Size();
}

// 0x000eb5b5. FSkelAnimSeq::RotationSpeed: the root's turn per second.
static FLOAT RotationSpeed(const FSkelAnimSeq& Seq)
{
    if (Seq.NumFrames < 2)
        return 0.f;
    return Seq.Rate / static_cast<FLOAT>(Seq.NumFrames - 1) * Seq.RootRotation.RotationAngle();
}

// 0x000eb5e9
FLOAT USkeletalMesh::GetAnimTranslationSpeed(FName Name)
{
    const FMeshAnimSeq* Seq = GetAnimNamed(Name, 0);
    return Seq ? TranslationSpeed(*static_cast<const FSkelAnimSeq*>(Seq)) : 0.f;
}

// 0x000eb615
FLOAT USkeletalMesh::GetAnimRotationSpeed(FName Name)
{
    const FMeshAnimSeq* Seq = GetAnimNamed(Name, 0);
    return Seq ? RotationSpeed(*static_cast<const FSkelAnimSeq*>(Seq)) : 0.f;
}

// 0x0004306c
void USkeletalMeshInstance::SetScale(const FVector& NewScale)
{
    if (!Mesh)
        return;
    ULodMesh* LodMesh = static_cast<ULodMesh*>(Mesh);
    LodMesh->Scale = NewScale;
    const FLOAT Largest = Max(Abs(LodMesh->Scale.X), Max(Abs(LodMesh->Scale.Y), Abs(LodMesh->Scale.Z)));
    LodMesh->UnknownBC = LodMesh->BoundingSphere.W * Largest * 0.0390625f;
    Unknown61 = 0;
}

// 0x0004abd8
void USkeletalMeshInstance::GetMeshVerts(AActor* Owner, FVector* Verts, INT Size, INT& Count)
{
    USkeletalMesh* SkelMesh = static_cast<USkeletalMesh*>(Mesh);
    if (SkelMesh->LODModels.Num() == 0)
    {
        Count = 0;
        GLog->Logf(TEXT("Error - no prepared LOD model data available to extract vertices from."));
        return;
    }
    const INT NumVerts = SkelMesh->LODModels[0].Unknown14;
    TArray<FUntransformedVertex> Data;
    Data.AddZeroed(NumVerts);
    INT LODRequest = 0;
    GetFrame(Owner, nullptr, nullptr, 0, LODRequest, 1);
    if (Count > NumVerts)
        Count = NumVerts;
    CurrentLOD = 0;
    SkinVertices(Data.GetData());
    BYTE* Dest = reinterpret_cast<BYTE*>(Verts);
    for (INT i = 0; i < Count; i++)
    {
        *reinterpret_cast<FVector*>(Dest) = Data[i].Position;
        Dest += Size;
    }
}
