#include <csignal>
#include <cctype>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <new>

#include "EngineClasses.h"
#include "Karma.h"
#include "UnEngineGlobals.h"
#include "UnRenderUtil.h"
#include "PortProfile.h"

// 0x0008ee9e
FArchive& operator<<(FArchive& Ar, FKAggregateGeom& G)
{
    if (Ar.Ver() < 113)
    {
        // the sphere array is read twice; the second read replaces the first
        Ar << G.SphereElems << G.BoxElems << G.SphereElems << G.CylinderElems;
    }
    else
    {
        Ar << G.SphereElems << G.BoxElems << G.CylinderElems << G.ConvexElems;
        if (Ar.Ver() > 156)
            Ar << G.SphylElems;
    }
    return Ar;
}

// 0x0008ee27
void UKMeshProps::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    for (INT i = 0; i < 6; i++)
        Ar << InertiaTensor[i];
    Ar << CenterOfMass << AggGeom;
}

void KSetActorListed(AActor* Actor, UBOOL bListed);

// ---------------------------------------------------------------------------------------------- karma globals

namespace
{
    // memory counted against karma: blocks and bytes. the xbox adds each size to both size fields; the pc does it
    // through FMalloc::AddStat (core 0x101013f0), which counts the requested size into the first, or the block's own
    // when none is given, as karma's hooks never do.
    struct FKarmaMemStat
    {
        INT Count;
        INT Size;
        INT Size2;

        void Add(void* Ptr, INT Sign)
        {
            const INT Bytes = static_cast<INT>(appMallocSize(Ptr));
            Size2 += Sign * Bytes;
            Count += Sign;
            Size += Sign * Bytes;
        }
    };

    // the game's karma state. most of it is not known yet.
    struct KarmaGlobals
    {
        // 0x000845e4
        KarmaGlobals()
        {
            MemStat = { 0, 0, 0 };
            MemStat2 = { 0, 0, 0 };
        }

        // the triangles shared by everything but ragdolls
        KarmaTriListData TriList;
        McdFramework* Framework;
        MeAssetDB*      AssetDB;
        MeAssetFactory* AssetFactory;
        // set by UGameEngine::Destroy; KTermGameKarma only ends karma once it is
        UBOOL         bGameEnding;
        // the length of the current karma step
        FLOAT         TimeStep;
        // debug drawing flags toggled by KDRAW
        DWORD         Unknown15020;
        // steps the world this tick. toggled by KSTEP, set by each tick that is not stopped and cleared after it.
        UBOOL         Unknown15024;
        // toggled by KSTOP; each karma tick sets it to whether the level is not players only
        UBOOL         Unknown15028;
        // set by KSAFETIME
        UBOOL         UseSafeTime;
        // counts karma memory in the second stat instead of the first
        UBOOL         UseMemStat2;
        INT           Unknown15034;
        INT           Unknown15038;
        FKarmaMemStat MemStat;
        FKarmaMemStat MemStat2;
        McdModelPairContainer* Unknown15054;
        // the static mesh triangles KBuildTriList found near the sphere
        TArray<FStaticMeshCollisionTriangle*> Unknown15058;
    };

    // 0x004722a0
    KarmaGlobals* KGData;

    FKarmaMemStat& KarmaMemStat()
    {
        return KGData->UseMemStat2 ? KGData->MemStat2 : KGData->MemStat;
    }

    // ------------------------------------------------------------------------------------------ memory

    // 0x0007e6cf
    void* KMemCreate(INT Size)
    {
        void* Ptr = appMalloc(Size);
        KarmaMemStat().Add(Ptr, 1);
        return Ptr;
    }

    // 0x0007e717
    void* KMemCreateZeroed(INT Size)
    {
        void* Ptr = KMemCreate(Size);
        memset(Ptr, 0, Size);
        return Ptr;
    }

    // 0x00084136. rounds the size up to the alignment but does not align the block.
    void* KMemCreateAligned(INT Size, INT Alignment)
    {
        return KMemCreate((Size + Alignment - 1) & ~(Alignment - 1));
    }

    // 0x0007e741
    void KMemDestroy(void* Ptr)
    {
        KarmaMemStat().Add(Ptr, -1);
        appFree(Ptr);
    }

    // 0x0007e781. the xbox counts the new size from the old block; the port asks the new one.
    void* KMemResize(void* Ptr, INT Size)
    {
        if (!Ptr)
            return KMemCreate(Size);
        KarmaMemStat().Add(Ptr, -1);
        void* NewPtr = appRealloc(Ptr, Size);
        KarmaMemStat().Add(NewPtr, 1);
        return NewPtr;
    }

    // ------------------------------------------------------------------------------------------ pools

    // 0x0007e829. every struct is allocated on its own.
    void KPoolInit(MePool* Pool, INT MaxStructs, INT StructSize, INT Alignment)
    {
        Pool->PoolType = 2;
        Pool->Malloc.Used = 0;
        Pool->Malloc.MaxStructs = MaxStructs;
        Pool->Malloc.StructSize = StructSize;
        Pool->Malloc.Alignment = Alignment;
    }

    // 0x0007e84f
    void KPoolDestroy(MePool* Pool)
    {
        if (Pool->Malloc.Used)
            MeFatalError(0, "MePoolMallocDestroy(): %d structs still allocated", Pool->Malloc.Used);
    }

    // 0x0007e812
    void KPoolReset(MePool* Pool)
    {
        MeWarning(1, "%s\n", "MePoolMallocReset() not implemented");
    }

    // 0x0007e86d
    void* KPoolGetStruct(MePool* Pool)
    {
        void* Struct = Pool->Malloc.Alignment == 0 ? MeMemory.Create(Pool->Malloc.StructSize)
                                                    : MeMemory.CreateAligned(Pool->Malloc.StructSize, Pool->Malloc.Alignment);
        if (Struct)
            Pool->Malloc.Used++;
        return Struct;
    }

    // 0x0007e899
    void KPoolPutStruct(MePool* Pool, void* Struct)
    {
        if (Pool->Malloc.Used == 0)
            MeWarning(0, "%s\n", "MePoolMallocPutStruct: Putting structure back into pool 0x%08x with no allocated structs.", &Pool->Malloc.Used);
        if (Struct)
        {
            if (Pool->Malloc.Alignment == 0)
                MeMemory.Destroy(Struct);
            else
                MeMemory.DestroyAligned(Struct);
            if (Pool->Malloc.Used > 0)
                Pool->Malloc.Used--;
        }
    }

    // 0x0007e8e7
    INT KPoolGetUsed(MePool* Pool)
    {
        return Pool->Malloc.Used;
    }

    // 0x0007e8f1
    INT KPoolGetUnused(MePool* Pool)
    {
        return Pool->Malloc.MaxStructs - Pool->Malloc.Used;
    }

    // ------------------------------------------------------------------------------------------ messages

    // 0x0007e8fe. the xbox passes the text as the format string.
    void KMessageOutput(INT Level, const char* Text)
    {
        GLog->Log(Text);
    }

    void KFormatMessage(char* Text, INT Size, const char* Fmt, va_list Args)
    {
        strncpy(Text, "(Karma): ", Size);
        const size_t Prefix = strlen("(Karma): ");
        vsnprintf(Text + Prefix, Size - Prefix, Fmt, Args);
        const size_t Len = strlen(Text);
        if (Len && Text[Len - 1] == '\n')
            Text[Len - 1] = 0;
    }

    // 0x0007e912. every kind of message goes to the info output at the info level.
    void KMessageHandler(INT Level, const char* Fmt, va_list Args)
    {
        if (Level <= MeInfoLevel)
        {
            char Text[5000];
            KFormatMessage(Text, sizeof(Text), Fmt, Args);
            MeMessages.InfoOutput(Level, Text);
        }
    }

    // 0x0007e99e. also stops in the debugger, which on the xbox build is never attached.
    // pc (engine 0x10577f80): asks core's appIsDebuggerPresent, then breaks.
    void KFatalHandler(INT Level, const char* Fmt, va_list Args)
    {
        if (Level <= MeInfoLevel)
        {
            char Text[5000];
            KFormatMessage(Text, sizeof(Text), Fmt, Args);
            MeMessages.InfoOutput(Level, Text);
            if (appIsDebuggerPresent())
            {
#if defined(_MSC_VER)
                __debugbreak();
#else
                raise(SIGTRAP);
#endif
            }
        }
    }

    // 0x000920fa. loads every karma asset file in ..\KarmaData into a new asset database.
    void KCreateAssetDB(MeAssetDB** AssetDB, MeAssetFactory** AssetFactory)
    {
        GLog->Log(TEXT("(Karma): Creating MeAssetDB."));
        *AssetDB = MeAssetDBCreate();
        MeAssetDBXMLInput* Input = MeAssetDBXMLInputCreate(*AssetDB, nullptr);
        if (*AssetDB)
        {
            *AssetFactory = MeAssetFactoryCreate(KGData->Framework);
            TArray<FString> Files = GFileManager->FindFiles(TEXT("..\\KarmaData\\*.ka"), 1, 0);
            for (INT i = 0; i < Files.Num(); i++)
            {
                const FString Name(*Files[i]);
                GLog->Logf(TEXT("(Karma): Loading: %s"), *Name);
                const FString Copy(Name);
                char* FileName = static_cast<char*>(MeMemory.Create(0x200));
                strncpy(FileName, *Copy, 0x200);
                const FString Folder = FString(appBaseDir()) + TEXT("..\\KarmaData\\");
                // the xbox allows the file name plus 32 bytes, too short for the port's base directory
                char* Path = static_cast<char*>(MeMemory.Create(static_cast<INT>(strlen(*Folder) + strlen(FileName)) + 1));
                Path[0] = 0;
                strcat(Path, *Folder);
                strcat(Path, FileName);
                // port: the original opened the file with fopen. the port reads it through the file manager into one of
                // karma's memory files.
                MeFile* File = nullptr;
                TArray<BYTE> Bytes;
                if (appLoadFileToArray(Bytes, Path))
                {
                    File = static_cast<MeFile*>(MeMemory.Create(sizeof(MeFile)));
                    memset(File, 0, sizeof(MeFile));
                    File->Type = 1;
                    File->Buffer = static_cast<BYTE*>(MeMemory.Create(Bytes.Num() ? Bytes.Num() : 1));
                    memcpy(File->Buffer, Bytes.GetData(), Bytes.Num());
                    File->Capacity = File->Size = Bytes.Num();
                }
                if (File)
                {
                    File->Name = Path;
                    if (!MeAssetDBXMLInputRead(Input, File))
                        GLog->Log(TEXT("(Karma): Non-fatal error in MeFileLoad."));
                    MeFileDestroy(File);
                }
                MeMemory.Destroy(Path);
                MeMemory.Destroy(FileName);
            }
        }
        MeAssetDBXMLInputDestroy(Input);
        if (*AssetDB)
            GLog->Logf(TEXT("(Karma): Finished Creating MeAssetDB (%d Assets)."), MeAssetDBGetAssetCount(*AssetDB));
    }
}

// 0x00092356
void KInitGameKarma()
{
    if (KGData)
    {
        GLog->Log(TEXT("(Karma): KInitGameKarma: Already Initialised!"));
        return;
    }
    GLog->Log(TEXT("(Karma): Beginning Karma for game."));
    KGData = new(appMalloc(sizeof(KarmaGlobals))) KarmaGlobals;
    memset(static_cast<void*>(KGData), 0, sizeof(KarmaGlobals));
    KGData->MemStat.Add(KGData, 1);
    KGData->Unknown15028 = 1;
    KGData->Unknown15024 = 1;
    KGData->UseSafeTime = 1;

    MeMemory = { KMemCreate, KMemCreateZeroed, KMemCreateAligned, KMemDestroy, KMemDestroy, KMemResize };
    MePools = { KPoolInit, KPoolDestroy, KPoolReset, KPoolGetStruct, KPoolPutStruct, KPoolGetUsed, KPoolGetUnused };
    MeSetInfoOutput(KMessageOutput);
    MeSetWarningOutput(KMessageOutput);
    MeSetFatalOutput(KMessageOutput);
    MeSetDebugOutput(KMessageOutput);
    MeSetInfoHandler(KMessageHandler);
    MeSetWarningHandler(KMessageHandler);
    MeSetFatalHandler(KFatalHandler);
    MeSetDebugHandler(KMessageHandler);

    McdFramework* Framework = McdInit(3, 2500, 1, 0.95f);
    KGData->Framework = Framework;
    McdPrimitivesRegisterTypes(Framework);
    McdConvexMeshRegisterType(Framework);
    McdAggregateRegisterType(Framework);
    McdNullRegisterType(Framework);
    McdPrimitivesRegisterInteractions(Framework);
    McdConvexMeshRegisterInteractions(Framework);
    McdAggregateRegisterInteractions(Framework);
    KGData->Unknown15054 = McdModelPairContainerCreate(1024);
    KGData->Unknown15034 = 0;
    KGData->Unknown15038 = 0;
    KCreateAssetDB(&KGData->AssetDB, &KGData->AssetFactory);
}

// name invented; inlined in UGameEngine::Destroy on the xbox.
void KSetGameEnding()
{
    KGData->bGameEnding = 1;
}

// 0x00086ac8. ends karma once the game is ending and the last model and geometry are gone.
void KTermGameKarma()
{
    if (!KGData || !KGData->bGameEnding || !KGData->AssetFactory)
        return;
    if (MeAssetFactoryGetGeometryCount(KGData->AssetFactory) > 0 || KGData->Unknown15038 > 0 || KGData->Unknown15034 > 0)
        return;
    if (MeAssetFactoryGetGeometryCount(KGData->AssetFactory) < 0)
        GLog->Log(TEXT("(Karma): Negative GeometryManager Geometry Count on Shutdown."));
    if (KGData->Unknown15038 < 0)
        GLog->Log(TEXT("(Karma): Negative Geometry Count on Shutdown."));
    if (KGData->Unknown15034 < 0)
        GLog->Log(TEXT("(Karma): Negative Model Count on Shutdown."));
    GLog->Log(TEXT("(Karma): Ending Karma for game."));
    if (KGData->Unknown15054)
    {
        McdModelPairContainerDestroy(KGData->Unknown15054);
        KGData->Unknown15054 = nullptr;
    }
    if (KGData->AssetFactory)
    {
        GLog->Log(TEXT("(Karma): Destroying Geometry Manager."));
        MeAssetFactoryDestroy(KGData->AssetFactory);
        KGData->AssetFactory = nullptr;
    }
    if (KGData->AssetDB)
    {
        GLog->Log(TEXT("(Karma): Destroying Asset Database."));
        MeAssetDBDestroy(KGData->AssetDB);
        KGData->AssetDB = nullptr;
    }
    if (KGData->Framework)
    {
        GLog->Log(TEXT("(Karma): Destroying Framework."));
        McdTerm(KGData->Framework);
        KGData->Framework = nullptr;
    }
    KGData->~KarmaGlobals();
    appFree(KGData);
    KGData = nullptr;
}

// ---------------------------------------------------------------------------------------------- level karma

namespace
{
    // 0x00431130. the [Karma] settings of System.ini, read again when each level starts.
    struct KarmaSettings
    {
        FLOAT UnitLength           = 0.95f;
        FLOAT UnitMass             = 0.95f;
        FLOAT GammaPerSec          = 6.f;
        FLOAT GammaMin             = 0.1f;
        FLOAT GammaMax             = 0.5f;
        FLOAT Epsilon              = 0.001f;
        FLOAT PenOffset            = 0.015f;
        FLOAT PenScale             = 1.f;
        FLOAT ContactSoft          = 0.01f;
        FLOAT FrictionScale        = 0.5f;
        FLOAT MaxTimestep          = 0.04f;
        FLOAT DoDoubleTickTimestep = 0.025f;
        FLOAT MaxPenetration       = 0.1f;
    } KSettings;

    // what a karma model's user data points at (name invented)
    struct KModelData
    {
        AActor* Actor = nullptr;
        // the models this one has an open collision pair with (name invented)
        TArray<McdModel*> PairedModels;
        // during a contact update, the pairs not found touching yet; what is left is closed (name invented)
        TArray<McdModel*> StalePairedModels;
    };

    // 0x0007ee4d (name invented)
    AActor* KModelGetActor(McdModel* Model)
    {
        if (!Model)
            return nullptr;
        return static_cast<KModelData*>(Model->UserData)->Actor;
    }

    // 0x000842d4 (name invented)
    AActor* KBodyGetActor(MdtBody* Body)
    {
        if (!Body)
            return nullptr;
        return KModelGetActor(Body->Model);
    }

    // 0x0008bc6b. an enabled body's actor that blocks karma goes on its level's list.
    void KBodyEnableCB(void* Body)
    {
        AActor* Actor = KBodyGetActor(static_cast<MdtBody*>(Body));
        if (Actor && Actor->getKModel() && !Actor->bDeleteMe && Actor->bBlockKarma && Actor->bCollideActors)
            KSetActorListed(Actor, 1);
    }

    // 0x0008bc28
    void KBodyDisableCB(void* Body)
    {
        AActor* Actor = KBodyGetActor(static_cast<MdtBody*>(Body));
        if (Actor && Actor->getKModel() && !Actor->bDeleteMe)
            Actor->XLevel->Unknown1148.RemoveItem(Actor);
    }

    // 0x0007d4c6. name invented. the pair no longer has a group.
    void KContactGroupDestroyCB(MdtContactGroup* Group)
    {
        if (Group->Pair)
            Group->Pair->ContactGroup = nullptr;
    }

    // 0x00082f5b. a model for the part, with a body unless the part's model is geometry only. TM places it.
    McdModel* KModelCreateFromMeFPart(MeFPart* Part, McdGeometry* Geometry, MdtWorld* World, const FLOAT* TM)
    {
        MeFModel* Source = MeFPartGetModel(Part);
        const INT Type = Source->Type;
        McdModel* Model = McdModelCreate(Geometry);
        MdtBody* Body = nullptr;
        FLOAT* ModelTM;
        if (Type == 2)
        {
            ModelTM = static_cast<FLOAT*>(MeMemory.CreateAligned(16 * sizeof(FLOAT), 0x10));
            McdModelSetTransformPtr(Model, ModelTM);
        }
        else
        {
            Body = MdtBodyCreate(World);
            ModelTM = MdtBodyGetTransformPtr(Body);
        }
        const FLOAT* PartTM = MeFPartGetTransformPtr(Part);
        if (!TM)
        {
            for (INT i = 0; i < 16; i++)
                ModelTM[i] = PartTM[i];
        }
        else
        {
            MeMatrix4MultiplyMatrix(ModelTM, PartTM, TM);
        }
        if (Type == 0 || Type == 1)
        {
            MdtBodyEnable(Body);
            MdtBodySetTransform(Body, ModelTM);
            MdtBodySetMass(Body, Source->Mass);
            MdtBodySetCenterOfMassRelativePosition(Body, Source->MassOffset);
            MdtBodySetFlag4(Body);
            MdtBodySetFlag8(Body);
            FLOAT Inertia[9];
            MeFModelGetInertiaTensor(Source, Inertia);
            MdtBodySetInertiaTensorEngine(Body, Inertia);
            MdtBodySetLinearVelocityDamping(Body, Source->LinearDamping);
            MdtBodySetAngularVelocityDamping(Body, Source->AngularDamping);
            if (Source->UseFastSpin)
                MdtBodySetFastSpinAxis(Body, Source->FastSpin[0], Source->FastSpin[1], Source->FastSpin[2]);
            McdModelSetBody(Model, Body);
        }
        return Model;
    }

    // corners (X, Y) of a terrain quad's two triangles, with and without the turned diagonal
    const INT KTerrainCorners[2][6][2] = {
        { { 0, 0 }, { 1, 1 }, { 0, 1 }, { 0, 0 }, { 1, 0 }, { 1, 1 } },
        { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 0 }, { 1, 1 }, { 0, 1 } },
    };

    // 0x000839ab. name invented. adds the terrain's triangles over heightmap points Min to Max, every other point when
    // bKCollisionHalfRes. lists that fill up mid way keep none of this terrain's additions.
    void KAddTerrainTriangles(ATerrainInfo* Terrain, INT* Min, INT* Max, KarmaTriListData* Data)
    {
        INT AddedVertices = 0;
        INT AddedTriangles = 0;
        INT Step = 1;
        INT Width;
        if (Terrain->bKCollisionHalfRes)
        {
            // an even span, widened at the edge that has room
            for (INT i = 0; i < 2; i++)
            {
                const INT Size = i == 0 ? Terrain->HeightmapX : Terrain->HeightmapY;
                if ((Max[i] - Min[i]) & 1)
                {
                    if (Min[i] > 0)
                        Min[i]--;
                    else if (Max[i] < Size - 1)
                        Max[i]++;
                }
            }
            Step = 2;
            Width = (Max[0] - Min[0]) / 2;
        }
        else
            Width = Max[0] - Min[0];
        const INT RowSize = Width + 1;

        for (INT Y = Min[1]; Y <= Max[1]; Y += Step)
        {
            for (INT X = Min[0]; X <= Max[0]; X += Step)
            {
                if (Data->VertexCount + AddedVertices >= 0xc00)
                    return;
                const FVector& P = Terrain->Vertices.Num() > 0 ? Terrain->Vertices[Terrain->GetGlobalVertex(X, Y)]
                                                               : Terrain->GetVertexFromStreamData(X, Y)->Position;
                Data->Vertices[Data->VertexCount + AddedVertices] = P * 0.02f;
                AddedVertices++;
            }
        }

        INT Row = 0;
        for (INT Y = Min[1]; Y < Max[1]; Y += Step, Row++)
        {
            INT Column = 0;
            for (INT X = Min[0]; X < Max[0]; X += Step, Column++)
            {
                if (!Terrain->bKCollisionHalfRes && !Terrain->GetQuadVisibilityBitmap(X, Y))
                    continue;
                UMaterial* Material = Terrain->GetQuadDomMaterialBitmap(X, Y);
                for (INT t = 0; t < 2; t++)
                {
                    const INT TriIndex = Data->TriangleCount + AddedTriangles;
                    if (TriIndex >= 0x400)
                        return;
                    McdUserTriangle* Tri = &Data->Triangles[TriIndex];
                    const UBOOL bTurned = Terrain->bKCollisionHalfRes ? 0 : Terrain->GetEdgeTurnBitmap(X, Y);
                    for (INT c = 0; c < 3; c++)
                    {
                        const INT* Corner = KTerrainCorners[bTurned ? 1 : 0][t * 3 + c];
                        const INT Index = (Corner[1] + Row) * RowSize + Corner[0] + Column;
                        Tri->Vertices[c] = &Data->Vertices[Data->VertexCount + Index].X;
                    }
                    const FVector& V0 = *reinterpret_cast<FVector*>(Tri->Vertices[0]);
                    const FVector& V1 = *reinterpret_cast<FVector*>(Tri->Vertices[1]);
                    const FVector& V2 = *reinterpret_cast<FVector*>(Tri->Vertices[2]);
                    const INT NormalIndex = Data->NormalCount + AddedTriangles;
                    if (NormalIndex >= 0x400)
                        return;
                    FVector& N = Data->Normals[NormalIndex];
                    N = (V1 - V0) ^ (V2 - V1);
                    const FLOAT SizeSquared = N.X * N.X + N.Y * N.Y + N.Z * N.Z;
                    if (SizeSquared > 0.f)
                    {
                        // the inverse root stays a double (pc engine 0x1057f3a0)
                        const DOUBLE Inv = 1.0 / sqrt(static_cast<DOUBLE>(SizeSquared));
                        N = FVector(static_cast<FLOAT>(Inv * N.X), static_cast<FLOAT>(Inv * N.Y), static_cast<FLOAT>(Inv * N.Z));
                    }
                    else
                        N = FVector(1.f, 0.f, 0.f);
                    AddedTriangles++;
                    Tri->Normal = &N.X;
                    Tri->Flags = 0x1d;
                    FKTriangleData& TriData = Data->Data[NormalIndex];
                    TriData.Friction = 1.f;
                    TriData.Restitution = 1.f;
                    TriData.Material = Material;
                    Tri->Data = &TriData;
                }
            }
        }
        Data->TriangleCount += AddedTriangles;
        Data->NormalCount += AddedTriangles;
        Data->VertexCount += AddedVertices;
    }

    // 0x00083d9a. name invented. adds the polygons of the bsp nodes from iNode down whose bounds touch the sphere, each
    // as a fan of triangles sharing one normal. non-solid surfaces (flag 8) are skipped. a full list ends this call
    // only; the caller's search goes on.
    void KAddBspTriangles(UModel* Model, INT iNode, const FSphere& Sphere, KarmaTriListData* Data)
    {
        while (iNode != -1)
        {
            const FBspNode& Node = Model->Nodes[iNode];
            // the terms in the pc's order here and in Offset's size below (engine 0x1057f4d0)
            const FLOAT Dist = Node.Plane.Z * Sphere.Z + Node.Plane.Y * Sphere.Y + Node.Plane.X * Sphere.X - Node.Plane.W;
            if (-Sphere.W > Dist)
            {
                iNode = Node.iChild[0];
                continue;
            }
            if (Dist > Sphere.W)
            {
                iNode = Node.iChild[1];
                continue;
            }
            for (INT i = iNode; i != -1; i = Model->Nodes[i].iPlane)
            {
                const FBspNode& Poly = Model->Nodes[i];
                const FBspSurf& Surf = Model->Surfs[Poly.iSurf];
                const FVector Offset = Sphere - Poly.Unknown2C;
                const FLOAT Reach = Poly.Unknown2C.W + Sphere.W;
                if (!(Reach * Reach > Offset.Z * Offset.Z + Offset.Y * Offset.Y + Offset.X * Offset.X) || Poly.NumVertices == 0 || (Surf.PolyFlags & 8))
                    continue;
                for (INT v = 0; v < Poly.NumVertices; v++)
                {
                    if (Data->VertexCount + v >= 0xc00)
                        return;
                    Data->Vertices[Data->VertexCount + v] = Model->Points[Model->Verts[Poly.iVertPool + v].pVertex] * 0.02f;
                }
                if (Data->NormalCount >= 0x400)
                    return;
                Data->Normals[Data->NormalCount] = Poly.Plane;
                for (INT t = 0; t < Poly.NumVertices - 2; t++)
                {
                    if (Data->TriangleCount >= 0x400)
                        return;
                    McdUserTriangle* Tri = &Data->Triangles[Data->TriangleCount];
                    Tri->Vertices[0] = &Data->Vertices[Data->VertexCount].X;
                    Tri->Vertices[1] = &Data->Vertices[Data->VertexCount + t + 1].X;
                    Tri->Vertices[2] = &Data->Vertices[Data->VertexCount + t + 2].X;
                    const FVector& V0 = Data->Vertices[Data->VertexCount];
                    const FVector& V1 = Data->Vertices[Data->VertexCount + t + 1];
                    const FVector& V2 = Data->Vertices[Data->VertexCount + t + 2];
                    // slivers are dropped
                    if (1e-4f > ((V1 - V0) ^ (V2 - V1)).SizeSquared())
                        continue;
                    Tri->Normal = &Data->Normals[Data->NormalCount].X;
                    // the fan's outer edges collide: the first edge on the first triangle and each triangle's far one. pc:
                    // the edge back to the first corner was to get 0x10 on the last triangle, but the engine tests for
                    // one past it (0x1057f7f5), so that edge never collides as an edge
                    Tri->Flags = t == 0 ? 0xd : 9;
                    FKTriangleData& TriData = Data->Data[Data->TriangleCount];
                    TriData.Friction = 1.f;
                    TriData.Restitution = 1.f;
                    TriData.Material = Surf.Material;
                    Tri->Data = &TriData;
                    Data->TriangleCount++;
                }
                Data->VertexCount += Poly.NumVertices;
                Data->NormalCount++;
            }
            if (Node.iChild[0] != -1)
                KAddBspTriangles(Model, Node.iChild[0], Sphere, Data);
            iNode = Node.iChild[1];
        }
    }

    // 0x0008aecb. name invented. a debug line between two points in metres, coloured from R, G and B (0 to 1).
    void KDrawLine(const FVector& Start, const FVector& End, FLOAT R, FLOAT G, FLOAT B)
    {
        if (!GTempLineBatcher)
            return;
        FColor Color;
        Color.B = static_cast<BYTE>(static_cast<INT>(B * 255.f));
        Color.G = static_cast<BYTE>(static_cast<INT>(G * 255.f));
        Color.R = static_cast<BYTE>(static_cast<INT>(R * 255.f));
        Color.A = 0xff;
        GTempLineBatcher->AddLine(Start * 50.f, End * 50.f, Color);
    }

    // a static mesh corner in the world, in metres. pc: the engine adds each sum's terms in an order of its own
    // (engine 0x1058db99 to 0x1058e49e); Last has the term each of X, Y and Z adds last before the position.
    FVector KMeshCorner(const FMatrix& TM, const FVector& P, const BYTE (&Last)[3])
    {
        FVector Out;
        for (INT i = 0; i < 3; i++)
        {
            const FLOAT Terms[3] = { P.X * TM.M[0][i], P.Y * TM.M[1][i], P.Z * TM.M[2][i] };
            const INT L = Last[i];
            (&Out.X)[i] = (Terms[L == 0 ? 1 : 0] + Terms[L == 2 ? 1 : 2] + Terms[L] + TM.M[3][i]) * 0.02f;
        }
        return Out;
    }

    // 0x0008d6d4. name invented. fills the list with the level's triangles touching the sphere: terrain, bsp and
    // static meshes that block karma without simple karma collision. a static mesh triangle that does not fit ends
    // the search, leaving the memory mark unpopped. the xbox also points three globals at each static mesh's arrays at 0xfc, 0x108 and 0x114 (0x47f008
    // to 0x47f010); nothing here reads them.
    void KBuildTriList(ULevel* Level, const FSphere& Sphere, KarmaTriListData* Data)
    {
        Data->TriangleCount = 0;
        Data->NormalCount = 0;
        Data->VertexCount = 0;

        // port: the xbox walks all 64 slots; the ones past the level's zones only give the level info again,
        // whose own terrain list ListZoneTerrains always leaves empty
        for (INT iZone = 0; iZone < Level->Model->NumZones; iZone++)
        {
            AZoneInfo* Zone = static_cast<AZoneInfo*>(Level->GetZoneActor(iZone));
            if (!Zone || !Zone->bTerrainZone)
                continue;
            for (INT i = 0; i < Zone->Terrains.Num(); i++)
            {
                ATerrainInfo* Terrain = Zone->Terrains[i];
                // the difference and the sums in double (pc engine 0x1058d21b)
                const FVector* ToMap = Terrain->ToHeightmap; // the origin, then the axes
                const DOUBLE DX = static_cast<DOUBLE>(Sphere.X) - ToMap[0].X;
                const DOUBLE DY = static_cast<DOUBLE>(Sphere.Y) - ToMap[0].Y;
                const DOUBLE DZ = static_cast<DOUBLE>(Sphere.Z) - ToMap[0].Z;
                const FVector Local(static_cast<FLOAT>(DX * ToMap[1].X + DY * ToMap[1].Y + DZ * ToMap[1].Z),
                    static_cast<FLOAT>(DX * ToMap[2].X + DY * ToMap[2].Y + DZ * ToMap[2].Z),
                    static_cast<FLOAT>(DX * ToMap[3].X + DY * ToMap[3].Y + DZ * ToMap[3].Z));
                const FLOAT RadiusX = fabsf(Sphere.W / Terrain->TerrainScale.X);
                const FLOAT RadiusY = fabsf(Sphere.W / Terrain->TerrainScale.Y);
                INT Min[2], Max[2];
                Min[0] = Clamp(appFloor(Local.X - RadiusX), 0, Terrain->HeightmapX - 1);
                Max[0] = Clamp(appCeil(Local.X + RadiusX), 0, Terrain->HeightmapX - 1);
                Min[1] = Clamp(appFloor(Local.Y - RadiusY), 0, Terrain->HeightmapY - 1);
                Max[1] = Clamp(appCeil(Local.Y + RadiusY), 0, Terrain->HeightmapY - 1);
                if (Max[0] > Min[0] || Max[1] > Min[1])
                    KAddTerrainTriangles(Terrain, Min, Max, Data);
            }
        }

        KAddBspTriangles(Level->Model, 0, Sphere, Data);

        const FVector Radius(Sphere.W, Sphere.W, Sphere.W);
        FBox Box;
        Box.Min = Sphere - Radius;
        Box.Max = Sphere + Radius;
        Box.IsValid = 1;
        FMemMark Mark(GMem);
        for (FCheckResult* Hit = Level->Hash->ActorOverlapCheck(GMem, nullptr, &Box, 1); Hit; Hit = Hit->Next)
        {
            AActor* Actor = Hit->Actor;
            if (!Actor || !Actor->StaticMesh || !Actor->bBlockKarma || Actor->StaticMesh->UseSimpleKarmaCollision)
                continue;
            UStaticMesh* Mesh = Actor->StaticMesh;
            KGData->Unknown15058.Empty();
            Mesh->SphereQuery(Actor, Sphere, KGData->Unknown15058);
            const FMatrix LocalToWorld = Actor->LocalToWorld();
            const FLOAT Determinant = LocalToWorld.Determinant();
            const FMatrix NormalToWorld = LocalToWorld.TransposeAdjoint();
            for (INT i = 0; i < KGData->Unknown15058.Num(); i++)
            {
                if (Data->TriangleCount >= 0x400 || Data->VertexCount + 2 >= 0xc00 || Data->NormalCount >= 0x400)
                    return;
                McdUserTriangle* Tri = &Data->Triangles[Data->TriangleCount];
                FVector* V = &Data->Vertices[Data->VertexCount];
                Tri->Vertices[0] = &V[0].X;
                Tri->Vertices[1] = &V[1].X;
                Tri->Vertices[2] = &V[2].X;
                FVector& Normal = Data->Normals[Data->NormalCount];
                Tri->Normal = &Normal.X;
                const FStaticMeshCollisionTriangle* Source = KGData->Unknown15058[i];
                const FVector P0 = Mesh->VertexStream.Vertices[Source->VertexIndices[0]].Position;
                const FVector P1 = Mesh->VertexStream.Vertices[Source->VertexIndices[1]].Position;
                const FVector P2 = Mesh->VertexStream.Vertices[Source->VertexIndices[2]].Position;
                // both normalised with the root's estimate, their terms added in the pc's order (engine 0x1058da4d, 0x1058de64)
                FVector LocalNormal = (P1 - P2) ^ (P0 - P2);
                const FLOAT LocalSize = LocalNormal.Z * LocalNormal.Z + LocalNormal.Y * LocalNormal.Y + LocalNormal.X * LocalNormal.X;
                if (LocalSize != 0.f)
                    LocalNormal = LocalNormal * appInvSqrtEst(LocalSize);
                FVector WorldNormal(
                    LocalNormal.X * NormalToWorld.M[0][0] + LocalNormal.Z * NormalToWorld.M[2][0] + LocalNormal.Y * NormalToWorld.M[1][0],
                    LocalNormal.X * NormalToWorld.M[0][1] + LocalNormal.Z * NormalToWorld.M[2][1] + LocalNormal.Y * NormalToWorld.M[1][1],
                    LocalNormal.X * NormalToWorld.M[0][2] + LocalNormal.Z * NormalToWorld.M[2][2] + LocalNormal.Y * NormalToWorld.M[1][2]);
                const FLOAT WorldSize = WorldNormal.X * WorldNormal.X + WorldNormal.Z * WorldNormal.Z + WorldNormal.Y * WorldNormal.Y;
                if (WorldSize != 0.f)
                    WorldNormal = WorldNormal * appInvSqrtEst(WorldSize);
                const FVector Facing = Determinant < 0.f ? WorldNormal * -1.f : WorldNormal;
                // the corners are swapped unless the transform mirrors
                if (Determinant <= 0.f)
                {
                    V[0] = KMeshCorner(LocalToWorld, P0, { 0, 1, 2 });
                    V[1] = KMeshCorner(LocalToWorld, P1, { 1, 0, 0 });
                    V[2] = KMeshCorner(LocalToWorld, P2, { 0, 0, 0 });
                    Normal = Facing * -1.f;
                }
                else
                {
                    V[0] = KMeshCorner(LocalToWorld, P0, { 1, 1, 2 });
                    V[1] = KMeshCorner(LocalToWorld, P2, { 0, 0, 0 });
                    V[2] = KMeshCorner(LocalToWorld, P1, { 0, 1, 2 });
                    Normal = Facing;
                }
                Tri->Flags = 0x1d;
                FKTriangleData& TriData = Data->Data[Data->TriangleCount];
                TriData.Friction = 1.f;
                TriData.Restitution = 1.f;
                UMaterial* Material = Actor->GetSkin(Source->MaterialIndex);
                if (!Material)
                    Material = Mesh->Materials[Source->MaterialIndex].Material;
                if (!Material)
                    Material = static_cast<UMaterial*>(UMaterial::StaticClass()->GetDefaultObject())->DefaultMaterial;
                TriData.Material = Material;
                Tri->Data = &TriData;
                Data->TriangleCount++;
                Data->VertexCount += 3;
                // the xbox steps the normals by three though each triangle writes one
                Data->NormalCount += 3;
            }
        }
        Mark.Pop();

        // KDRAW TRIANGLES: each triangle's edges and normal, shading from red to blue through the list
        if ((KGData->Unknown15020 & 0x200) && Data->TriangleCount > 0)
        {
            for (INT i = 0; i < Data->TriangleCount; i++)
            {
                const McdUserTriangle& Tri = Data->Triangles[i];
                const FVector& V0 = *reinterpret_cast<const FVector*>(Tri.Vertices[0]);
                const FVector& V1 = *reinterpret_cast<const FVector*>(Tri.Vertices[1]);
                const FVector& V2 = *reinterpret_cast<const FVector*>(Tri.Vertices[2]);
                const FLOAT Fraction = static_cast<FLOAT>(i) / static_cast<FLOAT>(Data->TriangleCount);
                const FVector Center = (V0 + V1 + V2) * 0.333333f;
                const FVector Tip = Center + *reinterpret_cast<const FVector*>(Tri.Normal);
                KDrawLine(V0, V1, Fraction, 0.f, 1.f - Fraction);
                KDrawLine(V1, V2, Fraction, 0.f, 1.f - Fraction);
                KDrawLine(V2, V0, Fraction, 0.f, 1.f - Fraction);
                KDrawLine(Center, Tip, Fraction, 0.f, 1.f - Fraction);
            }
        }
    }

    // 0x0008ec55. hands the collision the level triangles near the model touching the level: a ragdoll's own list,
    // or the shared one filled now. Position and Radius are in metres; the list's MaxTriangles is not checked.
    INT KTriListGenerator(McdModelPair* Pair, McdUserTriangle* Triangles, FLOAT* Position, FLOAT Radius, INT MaxTriangles)
    {
        const FSphere Sphere(FVector(Position[0], Position[1], Position[2]) * K_ME2UScale, Radius * K_ME2UScale);
        McdModel* Model1;
        McdModel* Model2;
        McdModelPairGetModels(Pair, &Model1, &Model2);
        McdGeometry* Geometry1 = McdModelGetGeometry(Model1);
        McdGeometry* Geometry2 = McdModelGetGeometry(Model2);
        AActor* Actor = nullptr;
        ULevel* Level = nullptr;
        McdTriangleList* List = nullptr;
        if (static_cast<BYTE>(Geometry1->TypeId) == 6)
        {
            List = reinterpret_cast<McdTriangleList*>(Geometry1);
            Level = static_cast<ULevel*>(McdTriangleListGetUserData(List));
            Actor = KModelGetActor(Model2);
        }
        else if (static_cast<BYTE>(Geometry2->TypeId) == 6)
        {
            List = reinterpret_cast<McdTriangleList*>(Geometry2);
            Level = static_cast<ULevel*>(McdTriangleListGetUserData(List));
            Actor = KModelGetActor(Model1);
        }
        // not checked for null
        KarmaTriListData* Data = nullptr;
        if (UKarmaParams* KParams = Cast<UKarmaParams>(Actor->KParams))
            Data = KParams->KTriList;
        if (!Data)
        {
            Data = &KGData->TriList;
            KBuildTriList(Level, Sphere, Data);
        }
        // port: a ragdoll's list covers the whole ragdoll, and the shared one takes whole terrain squares and polygons;
        // the xbox tested the part against all of it. only the triangles that can reach the part are handed out, in the
        // same order, through the caller's own array. a convex hull takes contacts up to the root of the padding away.
        const FVector Center(Position[0], Position[1], Position[2]);
        const FLOAT Padding = McdModelGetPadding(Model1) + McdModelGetPadding(Model2);
        const FLOAT Reach = Radius + Max(Padding, appSqrt(Padding)) + 0.01f;
        const FLOAT ReachSquared = Reach * Reach;
        INT Count = 0;
        for (INT i = 0; i < Data->TriangleCount && Count < MaxTriangles; i++)
        {
            const McdUserTriangle& Tri = Data->Triangles[i];
            const FLOAT* V0 = Tri.Vertices[0];
            const FLOAT* V1 = Tri.Vertices[1];
            const FLOAT* V2 = Tri.Vertices[2];
            const FLOAT* N = Tri.Normal;
            const FLOAT Plane = (Center.X - V0[0]) * N[0] + (Center.Y - V0[1]) * N[1] + (Center.Z - V0[2]) * N[2];
            if (Plane > Reach || Plane < -Reach)
                continue;
            // the squared distance from the centre to the triangle's box
            FLOAT Outside = 0.f;
            for (INT k = 0; k < 3; k++)
            {
                const FLOAT Low = Min(V0[k], Min(V1[k], V2[k])) - Position[k];
                const FLOAT High = Position[k] - Max(V0[k], Max(V1[k], V2[k]));
                const FLOAT Gap = Max(Low, High);
                if (Gap > 0.f)
                    Outside += Gap * Gap;
            }
            if (Outside > ReachSquared)
                continue;
            Triangles[Count++] = Tri;
        }
        return Count;
    }

    // 0x00086311. sets up each new contact from the actors' karma params and sends KImpact to actors probing it.
    // returning 0 drops the contact.
    UBOOL KPerContactCB(McdIntersectResult* Result, McdContact* Contact, MdtContact* DynamicContact)
    {
        McdModel* Model1;
        McdModel* Model2;
        McdModelPairGetModels(Result->Pair, &Model1, &Model2);
        AActor* Actor1 = KModelGetActor(Model1);
        AActor* Actor2 = KModelGetActor(Model2);

        FLOAT Penetration = MdtContactGetPenetration(DynamicContact) - KSettings.PenOffset;
        if (Penetration < 0.f)
            Penetration = 0.f;
        MdtContactSetPenetration(DynamicContact, KSettings.PenScale * Penetration);
        FVector Position, Normal;
        MdtContactGetPosition(DynamicContact, &Position.X);
        MdtContactGetNormal(DynamicContact, &Normal.X);
        // the lower bound sees the length in double, the upper one its float (pc engine 0x1057fe23)
        const DOUBLE NormalRoot = sqrt(static_cast<DOUBLE>(Normal.X) * Normal.X + static_cast<DOUBLE>(Normal.Y) * Normal.Y + static_cast<DOUBLE>(Normal.Z) * Normal.Z);
        const FLOAT NormalLength = static_cast<FLOAT>(NormalRoot);
        if (NormalRoot < 0.98f || NormalLength > 1.02f)
        {
            GLog->Logf(TEXT("(Karma:) Bad Normal Length: %f"), NormalLength);
            return 0;
        }

        const INT Type1 = static_cast<BYTE>(McdModelGetGeometry(Model1)->TypeId);
        const INT Type2 = static_cast<BYTE>(McdModelGetGeometry(Model2)->TypeId);
        if ((Actor1 && !Actor1->KParams) || (Actor2 && !Actor2->KParams))
        {
            GLog->Logf(TEXT("(Karma:) Contact with Actor with no KParams."));
            return 1;
        }

        MdtBody* Body1 = MdtConstraintGetBody(&DynamicContact->Base, 0);
        MdtBody* Body2 = MdtConstraintGetBody(&DynamicContact->Base, 1);
        // the surface velocity of something without a body pushing a karma body, in metres
        FVector Velocity(0.f, 0.f, 0.f);
        FLOAT Friction;
        FLOAT Restitution;
        ULevel* Level;
        if (!Actor1 || !Actor2)
        {
            // one side is the level's triangles
            if (!Actor1 && !Actor2)
            {
                GLog->Logf(TEXT("(Karma): Contact with 2 Triangle Lists!"));
                return 1;
            }
            AActor* Actor = Actor1 ? Actor1 : Actor2;
            const FKTriangleData* Data = static_cast<FKTriangleData*>(Actor1 ? Contact->Element2 : Contact->Element1);
            Level = Actor->XLevel;
            Friction = Actor->KParams->KFriction * Data->Friction;
            Restitution = Actor->KParams->KRestitution * Data->Restitution;
            Actor->KParams->bContactingLevel = 1;
        }
        else
        {
            Level = Actor1->XLevel;
            if (Actor1 == Actor2)
            {
                Friction = 0.f;
                Restitution = 0.f;
            }
            else if (!McdModelGetBody(Model1))
            {
                Friction = Actor2->KParams->KFriction;
                Restitution = Actor2->KParams->KRestitution;
                if (!Actor1->bStatic)
                {
                    Velocity = Actor1->Velocity * 0.02f;
                    MdtBodyEnable(McdModelGetBody(Model2));
                }
                Actor2->KParams->bContactingLevel = 1;
            }
            else if (!McdModelGetBody(Model2))
            {
                Friction = Actor1->KParams->KFriction;
                Restitution = Actor1->KParams->KRestitution;
                if (!Actor2->bStatic)
                {
                    Velocity = Actor2->Velocity * 0.02f;
                    MdtBodyEnable(McdModelGetBody(Model1));
                }
                Actor1->KParams->bContactingLevel = 1;
            }
            else
            {
                Friction = Actor1->KParams->KFriction * Actor2->KParams->KFriction;
                Restitution = Actor1->KParams->KRestitution * Actor2->KParams->KRestitution;
            }
        }

        MdtContactParams* Params = MdtContactGetParams(DynamicContact);
        if (Friction < 0.01f)
            MdtContactParamsSetType(Params, 0);
        else if (Level->GetLevelInfo()->bKStaticFriction)
        {
            MdtContactParamsSetType(Params, 2);
            MdtContactParamsSetFrictionModel(Params, 1);
            MdtContactParamsSetFrictionCoefficient(Params, KSettings.FrictionScale * Friction);
            MdtContactParamsSetSlip(Params, 0.f);
        }
        else
        {
            // unlimited friction that slips more the lower the friction is
            MdtContactParamsSetType(Params, 2);
            MdtContactParamsSetFrictionModel(Params, 0);
            MdtContactParamsSetFrictionCoefficient(Params, FLT_MAX);
            MdtContactParamsSetFriction(Params, FLT_MAX);
            FLOAT Slip = 1.f / Friction - 1.f;
            if (!(Slip > KSettings.Epsilon))
                Slip = KSettings.Epsilon;
            MdtContactParamsSetSlip(Params, Slip);
        }
        MdtContactParamsSetRestitution(Params, Restitution);
        MdtContactParamsSetSoftness(Params, KSettings.ContactSoft);
        MdtContactSetVelocity(DynamicContact, Velocity.X, Velocity.Y, Velocity.Z);

        if (Body1 && Body2)
        {
            if (Penetration > KSettings.MaxPenetration)
                MdtContactSetPenetration(DynamicContact, KSettings.MaxPenetration);
        }
        else if ((Body1 || Body2) && Type1 != 1 && Type2 != 1 && Type1 != 5 && Type2 != 5)
        {
            // a box or cylinder against something fixed may sink no further than it moves in a step
            MdtBody* Body = Body1 ? Body1 : Body2;
            if (!Body)
                GError->Logf(TEXT("(Karma): Contact with no bodies!"));
            FVector BodyVel;
            MdtBodyGetLinearVelocity(Body, &BodyVel.X);
            BodyVel = BodyVel * KGData->TimeStep;
            const FLOAT Limit = appSqrt(BodyVel.X * BodyVel.X + BodyVel.Y * BodyVel.Y + BodyVel.Z * BodyVel.Z)
                + KSettings.MaxPenetration;
            if (Penetration > Limit)
                MdtContactSetPenetration(DynamicContact, Limit);
        }

        // Body1 is not checked for null
        FVector Vel1;
        FVector Vel2(0.f, 0.f, 0.f);
        MdtBodyGetVelocityAtPoint(Body1, &Position.X, &Vel1.X);
        if (Body2)
            MdtBodyGetVelocityAtPoint(Body2, &Position.X, &Vel2.X);
        const FVector RelVel = Vel2 - Vel1;

        const UBOOL Impact1 = Actor1 && Actor1->IsProbing(FName(TEXT("KImpact")));
        const UBOOL Impact2 = Actor2 && Actor2->IsProbing(FName(TEXT("KImpact")));
        if (!Impact1 && !Impact2)
            return 1;
        // in double, rounded once (pc engine 0x1058047f)
        const FLOAT Speed = static_cast<FLOAT>(sqrt(static_cast<DOUBLE>(RelVel.X) * RelVel.X + static_cast<DOUBLE>(RelVel.Y) * RelVel.Y + static_cast<DOUBLE>(RelVel.Z) * RelVel.Z));
        const FVector ImpactPos = Position * K_ME2UScale;
        const FVector ImpactVel = RelVel * K_ME2UScale;
        // both actors get the same velocity and normal
        if (Impact1 && Speed * K_ME2UScale > Actor1->KParams->KImpactThreshold)
            Actor1->eventKImpact(Actor2, ImpactPos, ImpactVel, Normal, Actor1->LastTouchedMaterialType);
        if (Impact2 && Speed * K_ME2UScale > Actor2->KParams->KImpactThreshold)
            Actor2->eventKImpact(Actor1, ImpactPos, ImpactVel, Normal, Actor2->LastTouchedMaterialType);
        return 1;
    }

    // 0x000b3c92, which the xbox shares with UMapProperty::Identical. keeps every pair's contacts.
    UBOOL KPerPairCB(McdIntersectResult* Result, MdtContactGroup* Group)
    {
        return 1;
    }
}

// 0x0008f45a. makes the level's dynamics world, its collision bridge and a model for the level's own triangles.
void KInitLevelKarma(ULevel* Level)
{
    if (!KGData || Level->KarmaWorld || !KGData->Framework)
        return;
    GLog->Log(TEXT("(Karma): Initialising Karma for Level."));
    GConfig->GetFloat(TEXT("Karma"), TEXT("ME_UNIT_LENGTH"), KSettings.UnitLength, TEXT("System.ini"));
    GConfig->GetFloat(TEXT("Karma"), TEXT("ME_UNIT_MASS"), KSettings.UnitMass, TEXT("System.ini"));
    GConfig->GetFloat(TEXT("Karma"), TEXT("ME_GAMMA_PERSEC"), KSettings.GammaPerSec, TEXT("System.ini"));
    GConfig->GetFloat(TEXT("Karma"), TEXT("ME_GAMMA_MIN"), KSettings.GammaMin, TEXT("System.ini"));
    GConfig->GetFloat(TEXT("Karma"), TEXT("ME_GAMMA_MAX"), KSettings.GammaMax, TEXT("System.ini"));
    GConfig->GetFloat(TEXT("Karma"), TEXT("ME_EPSILON"), KSettings.Epsilon, TEXT("System.ini"));
    GConfig->GetFloat(TEXT("Karma"), TEXT("ME_PENOFFSET"), KSettings.PenOffset, TEXT("System.ini"));
    GConfig->GetFloat(TEXT("Karma"), TEXT("ME_PENSCALE"), KSettings.PenScale, TEXT("System.ini"));
    GConfig->GetFloat(TEXT("Karma"), TEXT("ME_CONTACTSOFT"), KSettings.ContactSoft, TEXT("System.ini"));
    GConfig->GetFloat(TEXT("Karma"), TEXT("ME_FRICTIONSCALE"), KSettings.FrictionScale, TEXT("System.ini"));
    GConfig->GetFloat(TEXT("Karma"), TEXT("ME_MAX_TIMESTEP"), KSettings.MaxTimestep, TEXT("System.ini"));
    GConfig->GetFloat(TEXT("Karma"), TEXT("ME_DO_DOUBLETICK_TIMESTEP"), KSettings.DoDoubleTickTimestep, TEXT("System.ini"));
    GConfig->GetFloat(TEXT("Karma"), TEXT("ME_MAX_PENETRATION"), KSettings.MaxPenetration, TEXT("System.ini"));

    MdtWorld* World = MdtWorldCreate(1, 1, KSettings.UnitLength, KSettings.UnitMass);
    Level->KarmaWorld = World;
    MdtWorldSetUnknown22C(World, 1);
    MdtWorldSetAutoDisable(Level->KarmaWorld, 1);
    MdtWorldSetEpsilon(Level->KarmaWorld, KSettings.Epsilon);
    FLOAT LinearVelocity = 0.02f;
    FLOAT LinearAcceleration = 0.05f;
    FLOAT AngularVelocity = 0.001f;
    FLOAT AngularAcceleration = 0.05f;
    FLOAT AliveTime = 1.f;
    GConfig->GetFloat(TEXT("Karma"), TEXT("AutoDisableLinearVelocityThreshold"), LinearVelocity, TEXT("System.ini"));
    GConfig->GetFloat(TEXT("Karma"), TEXT("AutoDisableLinearAccelerationThreshold"), LinearAcceleration, TEXT("System.ini"));
    GConfig->GetFloat(TEXT("Karma"), TEXT("AutoDisableAngularVelocityThreshold"), AngularVelocity, TEXT("System.ini"));
    GConfig->GetFloat(TEXT("Karma"), TEXT("AutoDisableAngularAccelerationThreshold"), AngularAcceleration, TEXT("System.ini"));
    GConfig->GetFloat(TEXT("Karma"), TEXT("AutoDisableAliveTime"), AliveTime, TEXT("System.ini"));
    MdtWorldSetAutoDisableVelocityThreshold(Level->KarmaWorld, LinearVelocity);
    MdtWorldSetAutoDisableAccelerationThreshold(Level->KarmaWorld, LinearAcceleration);
    MdtWorldSetAutoDisableAngularVelocityThreshold(Level->KarmaWorld, AngularVelocity);
    MdtWorldSetAutoDisableAngularAccelerationThreshold(Level->KarmaWorld, AngularAcceleration);
    MdtWorldSetAutoDisableAliveWindow(Level->KarmaWorld, AliveTime);
    Level->KarmaWorld->BodyDisableCB = KBodyDisableCB;
    Level->KarmaWorld->BodyEnableCB = KBodyEnableCB;
    Level->KarmaWorld->ContactGroupDestroyCB = KContactGroupDestroyCB;

    Level->KarmaBridge = MstBridgeCreate(KGData->Framework, 2);
    MstBridgeSetModelPairBufferSize(Level->KarmaBridge, 0x400);

    Level->KarmaFactory = static_cast<MeAssetInstanceFactory*>(appMalloc(sizeof(MeAssetInstanceFactory)));
    Level->KarmaFactory->Factory = KGData->AssetFactory;
    Level->KarmaFactory->GeometryPostCreate = nullptr;
    Level->KarmaFactory->GeometryContext = nullptr;
    Level->KarmaFactory->CreateModel = KModelCreateFromMeFPart;
    Level->KarmaFactory->ModelPostCreate = nullptr;
    Level->KarmaFactory->ModelContext = nullptr;
    Level->KarmaFactory->CreateJoint = MdtConstraintCreateFromMeFJoint;
    Level->KarmaFactory->JointPostCreate = nullptr;
    Level->KarmaFactory->JointContext = nullptr;

    // the level model sits at the origin and its list covers everything
    FLOAT* TM = static_cast<FLOAT*>(MeMemory.CreateAligned(16 * sizeof(FLOAT), 0x10));
    for (INT i = 0; i < 16; i++)
        TM[i] = i % 5 == 0 ? 1.f : 0.f;
    const FLOAT Max[3] = { 524288.f, 524288.f, 524288.f };
    const FLOAT Min[3] = { -524288.f, -524288.f, -524288.f };
    McdTriangleList* TriList = McdTriangleListCreate(KGData->Framework, Min, Max, 0x400, KTriListGenerator);
    KGData->Unknown15038++;
    McdTriangleListSetUserData(TriList, Level);
    Level->KarmaLevelModel = McdModelCreate(&TriList->Base);
    KGData->Unknown15034++;
    McdModelSetTransformPtr(Level->KarmaLevelModel, TM);
    McdModelUpdate(Level->KarmaLevelModel);
    KModelData* Data = new(KMemCreate(sizeof(KModelData))) KModelData;
    Data->Actor = nullptr;
    McdModelSetUserData(Level->KarmaLevelModel, Data);

    INT* Request = McdFrameworkGetDefaultRequestPtr(KGData->Framework);
    Request[1] = 1;
    Request[0] = 10;
    MstBridgeSetPerContactCB(Level->KarmaBridge, 0, 0, KPerContactCB);
    MstBridgeSetPerPairCB(Level->KarmaBridge, 0, 0, KPerPairCB);
    MdtContactParams* Params = MstBridgeGetContactParams(Level->KarmaBridge, 0, 0);
    MdtContactParamsSetType(Params, 2);
    MdtContactParamsSetFrictionModel(Params, 1);
    MdtContactParamsSetFrictionCoefficient(Params, 0.5f);
    MdtContactParamsSetSoftness(Params, KSettings.ContactSoft);
    MdtContactParamsSetFriction(Params, 10.f);
}

namespace
{
    // 0x000905e9. refreshes the level triangles a ragdoll collides with; the name is from its log lines. a ragdoll
    // that does not block karma gets empty lists.
    void KUpdateRagdollTrilist(AActor* Actor)
    {
        ULevel* Level = Actor->XLevel;
        UKarmaParams* KParams = Cast<UKarmaParams>(Actor->KParams);
        if (!KParams)
        {
            GLog->Logf(TEXT("(Karma:) UpdateRagdollTrilist: No KarmaParams."));
            return;
        }
        USkeletalMeshInstance* Inst = nullptr;
        // PHYS_KarmaRagDoll
        if (Actor->Physics == 14)
            if (USkeletalMesh* SkelMesh = Cast<USkeletalMesh>(Actor->Mesh))
                Inst = Cast<USkeletalMeshInstance>(SkelMesh->MeshGetInstance(Actor));
        if (!Level || !Inst || !Inst->Unknown178 || Actor->bDeleteMe)
            return;
        KarmaTriListData* TriList = KParams->KTriList;
        if (!TriList)
        {
            GLog->Logf(TEXT("(Karma:) UpdateRagdollTrilist: No Tri-list found for ragdoll."));
            return;
        }
        if (!Actor->bBlockKarma)
        {
            KarmaTriListDataInit(TriList);
            return;
        }
        const FBox Box = Actor->GetPrimitive()->GetCollisionBoundingBox(Actor);
        const DOUBLE WorldMax = 262144.0;
        if (!Box.IsValid || Box.Max.X > WorldMax || Box.Min.X < -WorldMax || Box.Max.Y > WorldMax || Box.Min.Y < -WorldMax
            || Box.Max.Z > WorldMax || Box.Min.Z < -WorldMax)
        {
            GLog->Logf(TEXT("(Karma:) Ragdoll Bounding Box invalid or outside world."));
            return;
        }
        KBuildTriList(Level, FSphere(&Box.Min, 2), TriList);
    }

    void KCloseModelPair(McdModel* Model1, McdModel* Model2, ULevel* Level);
    void KGetActorModels(AActor* Actor, McdModel*& Model, USkeletalMeshInstance*& Inst);

    // 0x00084631. CT's name (from its log line). finds the contacts of each pending pair and keeps its contact group
    // up to date.
    void KHandleCollisions(McdModelPairContainer* Pairs, ULevel* Level)
    {
        MdtWorld* World = Level->KarmaWorld;
        MstBridge* Bridge = Level->KarmaBridge;
        if (Pairs->HelloFirst == Pairs->StayingEnd)
            return;
        // the xbox allocates both on the stack
        TArray<McdIntersectResult> Results;
        Results.Add(Pairs->Size);
        TArray<McdContact> Contacts;
        Contacts.Add(1000);
        MstBridgeBuffersReset(Bridge->Buffers);
        UBOOL Finished;
        do
        {
            INT ResultCount;
            INT ContactCount;
            Finished = McdBatchIntersect(Bridge->Buffers, Pairs, &Results[0], &ResultCount, Pairs->Size, &Contacts[0], &ContactCount, 1000);
            for (INT i = 0; i < ResultCount; i++)
            {
                McdIntersectResult* Result = &Results[i];
                McdModelPair* Pair = Result->Pair;
                McdModel* Model1 = Pair->Model1;
                McdModel* Model2 = Pair->Model2;
                const INT Material1 = McdModelGetMaterial(Model1);
                const INT Material2 = McdModelGetMaterial(Model2);
                if (Result->Touch)
                {
                    MstIntersectCB IntersectCB = MstBridgeGetIntersectCB(Bridge, Material1, Material2);
                    if (Model1->Unknown38)
                        Model1->Unknown38(Model1, Result);
                    if (Model2->Unknown38)
                        Model2->Unknown38(Model2, Result);
                    if (IntersectCB)
                        IntersectCB(Result);
                }
                MdtContactGroup* Group = Pair->ContactGroup;
                if (!Group && !(Group = MstContactGroupCreate(World, Pair)))
                    continue;
                // the group's contacts from last time are reused before new ones are made
                MdtContact* DynamicContact = MdtContactGroupGetFirstContact(Group);
                const MdtContactParams* Params = MstBridgeGetContactParams(Bridge, Material1, Material2);
                MstPerContactCB PerContactCB = MstBridgeGetPerContactCB(Bridge, Material1, Material2);
                McdContact* Contact = Result->Contacts;
                for (INT j = 0; j < Result->ContactCount; j++, Contact++)
                {
                    if (!DynamicContact)
                        DynamicContact = MdtContactGroupCreateContact(Group);
                    if (!DynamicContact)
                    {
                        GLog->Logf(TEXT("KHandleCollisions: Could not create contact"));
                        continue;
                    }
                    MstSetContact(DynamicContact, Contact, Params, MdtContactGroupIsSwapped(Group));
                    if (!PerContactCB || PerContactCB(Result, Contact, DynamicContact))
                        DynamicContact = MdtContactGroupGetNextContact(Group, DynamicContact);
                }
                while (DynamicContact)
                {
                    MdtContact* Next = MdtContactGroupGetNextContact(Group, DynamicContact);
                    MdtContactGroupDestroyContact(Group, DynamicContact);
                    DynamicContact = Next;
                }
                MstPerPairCB PerPairCB = MstBridgeGetPerPairCB(Bridge, Material1, Material2);
                if (PerPairCB && !PerPairCB(Result, Group))
                {
                    for (MdtContact* Each = MdtContactGroupGetFirstContact(Group); Each;)
                    {
                        MdtContact* Next = MdtContactGroupGetNextContact(Group, Each);
                        MdtContactGroupDestroyContact(Group, Each);
                        Each = Next;
                    }
                }
                if (Group->Count > 0)
                {
                    if (!MdtConstraintIsEnabled(&Group->Base))
                        MdtConstraintEnable(&Group->Base);
                }
                else if (MdtConstraintIsEnabled(&Group->Base))
                    MdtConstraintDisable(&Group->Base);
            }
        } while (!Finished);
    }

    // 0x0007dd91. name invented. whether karma should look for contacts between the two actors.
    UBOOL KShouldCollide(AActor* Actor, AActor* Other)
    {
        // physics 14 is ragdoll, 13 is karma
        if (Actor->Physics != 14 && Other->Physics != 14)
            return (Actor->bBlockActors || Other->bWorldGeometry) && (Other->bBlockActors || Actor->bWorldGeometry);
        if (Actor->Physics == 13 || Other->Physics == 13 || (Actor->Physics == 14 && Other->Physics == 14))
            return 0;
        // a skeletal mesh with its own karma collision is skipped when the actor uses the alternative one
        USkeletalMesh* ActorMesh = static_cast<USkeletalMesh*>(Actor->Mesh);
        if (ActorMesh && ActorMesh->KarmaProps && Actor->bUseAltKarmaPrim)
            return 0;
        USkeletalMesh* OtherMesh = static_cast<USkeletalMesh*>(Other->Mesh);
        if (OtherMesh && OtherMesh->KarmaProps && Other->bUseAltKarmaPrim)
            return 0;
        if (Actor->bNoRagdollPawnCollision && Other->IsAPawn())
            return 0;
        if (Other->bNoRagdollPawnCollision && Actor->IsAPawn())
            return 0;
        return 1;
    }

    // 0x0007dd1e. name invented.
    UBOOL KModelBoxesOverlap(McdModel* Model1, McdModel* Model2)
    {
        FVector Min1, Max1, Min2, Max2;
        McdModelGetAABB(Model1, &Min1.X, &Max1.X);
        McdModelGetAABB(Model2, &Min2.X, &Max2.X);
        return !(Max1.X < Min2.X || Max2.X < Min1.X || Max1.Y < Min2.Y || Max2.Y < Min1.Y || Max1.Z < Min2.Z || Max2.Z < Min1.Z);
    }

    FKModelPair KMakeModelPair(McdModel* Model1, McdModel* Model2)
    {
        FKModelPair Pair;
        Pair.A = Model1 < Model2 ? Model2 : Model1;
        Pair.B = Model1 < Model2 ? Model1 : Model2;
        return Pair;
    }

    // inlined. queues a pair of models to be checked for contacts.
    void KAddModelPair(McdModel* Model1, McdModel* Model2, TArray<McdModel*>& Pairs1, TArray<McdModel*>& Pairs2)
    {
        Pairs1.AddItem(Model1);
        Pairs2.AddItem(Model2);
    }

    // 0x00088ad0. name invented. queues the pairs of models between two actors, each a single model or a ragdoll's
    // parts. pairs in DisabledPairs are left out, and bCheckBoxes leaves out parts whose boxes do not overlap.
    void KAddActorModelPairs(McdModel* Model1, USkeletalMeshInstance* Inst1, McdModel* Model2, USkeletalMeshInstance* Inst2,
        TArray<McdModel*>& Pairs1, TArray<McdModel*>& Pairs2, UBOOL bCheckBoxes, TMap<FKModelPair, INT>& DisabledPairs)
    {
        // a ragdoll against a single model is handled from the model's side
        if (Inst1 && Model2)
        {
            Exchange(Model1, Model2);
            Exchange(Inst1, Inst2);
        }
        if (Model1)
        {
            if (static_cast<BYTE>(McdModelGetGeometry(Model1)->TypeId) && Model2 && static_cast<BYTE>(McdModelGetGeometry(Model2)->TypeId))
            {
                // two single models skip the box check
                if (!DisabledPairs.Find(KMakeModelPair(Model1, Model2)))
                    KAddModelPair(Model1, Model2, Pairs1, Pairs2);
                return;
            }
            if (static_cast<BYTE>(McdModelGetGeometry(Model1)->TypeId) && Inst2)
            {
                const INT First = Max(Inst2->KSkelFirstBone, 0);
                const INT Last = Min(Inst2->KSkelLastBone, Inst2->KSkelJoints.Num() - 1);
                for (INT i = First; i <= Last; i++)
                {
                    McdModel* Part = Inst2->KSkelModels[i];
                    if (!Part || !static_cast<BYTE>(McdModelGetGeometry(Part)->TypeId))
                        continue;
                    if (!DisabledPairs.Find(KMakeModelPair(Model1, Part)) && (!bCheckBoxes || KModelBoxesOverlap(Model1, Part)))
                        KAddModelPair(Model1, Part, Pairs1, Pairs2);
                }
                return;
            }
        }
        if (!Inst1 || !Inst2)
            return;
        const INT First1 = Max(Inst1->KSkelFirstBone, 0);
        const INT Last1 = Min(Inst1->KSkelLastBone, Inst1->KSkelJoints.Num() - 1);
        for (INT i = First1; i <= Last1; i++)
        {
            McdModel* Part1 = Inst1->KSkelModels[i];
            if (!Part1 || !static_cast<BYTE>(McdModelGetGeometry(Part1)->TypeId))
                continue;
            const INT First2 = Max(Inst2->KSkelFirstBone, 0);
            const INT Last2 = Min(Inst2->KSkelLastBone, Inst2->KSkelJoints.Num() - 1);
            for (INT j = First2; j <= Last2; j++)
            {
                McdModel* Part2 = Inst2->KSkelModels[j];
                if (!Part2 || !static_cast<BYTE>(McdModelGetGeometry(Part2)->TypeId))
                    continue;
                if (!DisabledPairs.Find(KMakeModelPair(Part1, Part2)) && (!bCheckBoxes || KModelBoxesOverlap(Part1, Part2)))
                    KAddModelPair(Part1, Part2, Pairs1, Pairs2);
            }
        }
    }

    // 0x00088984. name invented. queues the pairs of a ragdoll's own parts whose boxes overlap.
    void KAddRagdollSelfPairs(USkeletalMeshInstance* Inst, TArray<McdModel*>& Pairs1, TArray<McdModel*>& Pairs2)
    {
        const INT First = Max(Inst->KSkelFirstBone, 0);
        const INT Last = Min(Inst->KSkelLastBone, Inst->KSkelJoints.Num() - 1);
        for (INT i = First; i <= Last - 1; i++)
        {
            McdModel* Part1 = Inst->KSkelModels[i];
            if (!Part1 || !static_cast<BYTE>(McdModelGetGeometry(Part1)->TypeId))
                continue;
            // the inner loop runs to KSkelLastBone itself
            for (INT j = i + 1; j <= Inst->KSkelLastBone; j++)
            {
                McdModel* Part2 = Inst->KSkelModels[j];
                if (!Part2 || !static_cast<BYTE>(McdModelGetGeometry(Part2)->TypeId))
                    continue;
                if (!Inst->KSkelDisabledPairs.Find(KMakeModelPair(Part1, Part2)) && KModelBoxesOverlap(Part1, Part2))
                    KAddModelPair(Part1, Part2, Pairs1, Pairs2);
            }
        }
    }

    // 0x0008a565. name invented. marks every open pair of the model, or of each part of the ragdoll, as stale.
    void KMarkPairsStale(McdModel* Model, USkeletalMeshInstance* Inst)
    {
        if (Model)
        {
            KModelData* Data = static_cast<KModelData*>(McdModelGetUserData(Model));
            Data->StalePairedModels.Empty();
            Data->StalePairedModels = Data->PairedModels;
            return;
        }
        const INT First = Max(Inst->KSkelFirstBone, 0);
        const INT Last = Min(Inst->KSkelLastBone, Inst->KSkelJoints.Num() - 1);
        for (INT i = First; i <= Last; i++)
            if (Inst->KSkelModels[i])
                KMarkPairsStale(Inst->KSkelModels[i], nullptr);
    }

    // 0x0008a5da. name invented. closes the pairs still marked stale.
    void KCloseStalePairs(McdModel* Model, USkeletalMeshInstance* Inst, ULevel* Level)
    {
        if (Model)
        {
            KModelData* Data = static_cast<KModelData*>(McdModelGetUserData(Model));
            for (INT i = 0; i < Data->StalePairedModels.Num(); i++)
                KCloseModelPair(Model, Data->StalePairedModels[i], Level);
            return;
        }
        const INT First = Max(Inst->KSkelFirstBone, 0);
        const INT Last = Min(Inst->KSkelLastBone, Inst->KSkelJoints.Num() - 1);
        for (INT i = First; i <= Last; i++)
            if (Inst->KSkelModels[i])
                KCloseStalePairs(Inst->KSkelModels[i], nullptr, Level);
    }

    // 0x0008c443. name invented. starts tracking a new pair: both models list each other and the level keeps it.
    void KRegisterModelPair(McdModelPair* Pair, ULevel* Level)
    {
        const INT Key1 = static_cast<SWORD>(McdModelGetSortKey(Pair->Model1));
        const INT Key2 = static_cast<SWORD>(McdModelGetSortKey(Pair->Model2));
        if (static_cast<BYTE>(McdModelGetGeometry(Pair->Model1)->TypeId) == static_cast<BYTE>(McdModelGetGeometry(Pair->Model2)->TypeId)
            && Key2 < Key1)
            Exchange(Pair->Model1, Pair->Model2);
        McdHello(Pair);
        static_cast<KModelData*>(McdModelGetUserData(Pair->Model1))->PairedModels.AddItem(Pair->Model2);
        static_cast<KModelData*>(McdModelGetUserData(Pair->Model2))->PairedModels.AddItem(Pair->Model1);
        Level->Unknown1150.Set(KMakeModelPair(Pair->Model1, Pair->Model2), Pair);
    }

    // 0x0008f98a. name invented. each queued pair stays open, opening it first if it is new, and goes on the list
    // KHandleCollisions works through. Seen stops a pair being listed twice in one update.
    void KOpenModelPairs(TArray<McdModel*>& Pairs1, TArray<McdModel*>& Pairs2, TMap<FKModelPair, McdModelPair*>& Open,
        TMap<FKModelPair, INT>& Seen, McdModelPairContainer* Pending, ULevel* Level)
    {
        for (INT i = 0; i < Pairs1.Num(); i++)
        {
            static_cast<KModelData*>(McdModelGetUserData(Pairs1[i]))->StalePairedModels.RemoveItem(Pairs2[i]);
            static_cast<KModelData*>(McdModelGetUserData(Pairs2[i]))->StalePairedModels.RemoveItem(Pairs1[i]);
            const FKModelPair Key = KMakeModelPair(Pairs1[i], Pairs2[i]);
            if (Seen.Find(Key))
                continue;
            McdModelPair* Pair;
            if (McdModelPair** Found = Open.Find(Key))
                Pair = *Found;
            else
            {
                Pair = McdModelPairCreate(Pairs1[i], Pairs2[i]);
                KRegisterModelPair(Pair, Level);
            }
            McdModelPairContainerInsertStayingPair(Pending, Pair);
            Seen.Set(Key, 0);
        }
    }

    // 0x0008fa66. collides the listed actors with each other and the level (name invented).
    void KUpdateContacts(TArray<AActor*>& Actors, ULevel* Level)
    {
        if (!Level->Hash)
            return;
        FMemMark Mark(GMem);
        TMap<FKModelPair, INT> Seen;
        McdModelPairContainerReset(KGData->Unknown15054);
        for (INT i = 0; i < Actors.Num(); i++)
        {
            AActor* Actor = Actors[i];
            // not checked for null
            Cast<UKarmaParams>(Actor->KParams)->bContactingLevel = 0;
            Actor->preContactUpdate();
            McdModel* Model;
            USkeletalMeshInstance* Inst;
            KGetActorModels(Actor, Model, Inst);
            if (!Model && !Inst)
                continue;
            KMarkPairsStale(Model, Inst);
            const FBox Box = Actor->GetPrimitive()->GetCollisionBoundingBox(Actor);
            TArray<McdModel*> Pairs1;
            TArray<McdModel*> Pairs2;
            for (FCheckResult* Hit = Level->Hash->ActorOverlapCheck(GMem, Actor, &Box, 1); Hit; Hit = Hit->Next)
            {
                AActor* Other = Hit->Actor;
                if (Actor == Other || !KShouldCollide(Actor, Other))
                    continue;
                McdModel* OtherModel;
                USkeletalMeshInstance* OtherInst;
                KGetActorModels(Other, OtherModel, OtherInst);
                if (OtherModel || OtherInst)
                    KAddActorModelPairs(Model, Inst, OtherModel, OtherInst, Pairs1, Pairs2, 1, Level->Unknown1160);
            }
            KAddActorModelPairs(Model, Inst, Level->KarmaLevelModel, nullptr, Pairs1, Pairs2, 0, Level->Unknown1160);
            if (Inst)
                KAddRagdollSelfPairs(Inst, Pairs1, Pairs2);
            KOpenModelPairs(Pairs1, Pairs2, Level->Unknown1150, Seen, KGData->Unknown15054, Level);
            KCloseStalePairs(Model, Inst, Level);
        }
        Mark.Pop();
        if (McdModelPairContainerGetStayingCount(KGData->Unknown15054) + McdModelPairContainerGetHelloCount(KGData->Unknown15054) > 0)
            KHandleCollisions(KGData->Unknown15054, Level);
    }

    // 0x00081dec. moving or accelerating past the world's thresholds, or younger than its alive window unless the
    // partitioner woke it (name invented)
    UBOOL KBodyIsAwake(const MdtBody* Body, const MdtWorld* World)
    {
        auto LengthSquared = [](const FLOAT* V) { return V[0] * V[0] + V[1] * V[1] + V[2] * V[2]; };
        if (LengthSquared(Body->LinearVelocity) > World->AutoDisableVelocityThreshold
            || LengthSquared(Body->AngularVelocity) > World->AutoDisableAngularVelocityThreshold
            || LengthSquared(Body->Acceleration) > World->AutoDisableAccelerationThreshold
            || LengthSquared(Body->AngularAcceleration) > World->AutoDisableAngularAccelerationThreshold)
            return 1;
        return World->AutoDisableAliveWindow > Body->AliveTime && !(Body->EnabledFlags & 4);
    }

    // 0x00081efa. called after each partition is built; Karma's MdtAutoDisableLastPartition does the same. a partition
    // with no awake body is disabled and taken back out; an awake one with too many rows is split. the xbox is passed
    // the world's auto disable settings, the port the world.
    void KAutoDisableLastPartition(MdtPartitionOutput* Output, void* Params)
    {
        const MdtWorld* World = static_cast<const MdtWorld*>(Params);
        const INT P = Output->NumPartitions - 1;
        UBOOL Awake = !World->AutoDisable;
        for (INT i = Output->BodiesStart[P]; !Awake && i < Output->BodiesStart[P] + Output->BodiesSize[P]; i++)
            if (KBodyIsAwake(static_cast<MdtBody*>(Output->Bodies[i]), World))
                Awake = 1;
        if (Awake)
        {
            if (Output->Info[P].RowCount > World->MaxPartitionRows)
                MdtSplitLastPartition(Output, World);
            return;
        }
        for (INT i = Output->BodiesStart[P]; i < Output->BodiesStart[P] + Output->BodiesSize[P]; i++)
        {
            MdtBody* Body = static_cast<MdtBody*>(Output->Bodies[i]);
            MdtBodyDisable(Body);
            MdtBodyResetForces(Body);
            MdtBodyResetImpulses(Body);
        }
        Output->NumPartitions--;
        Output->TotalBodies -= Output->BodiesSize[P];
        Output->TotalConstraints -= Output->ConstraintsSize[P];
        const MdtPartitionInfo& Info = Output->Info[P];
        Output->TotalRows -= Info.RowCount;
        Output->TotalJoints -= Info.JointCount;
        Output->TotalContacts -= Info.ContactCount;
    }

    // 0x0007d8e9. the node, or the first after it, whose body is not in a partition yet.
    MeDictNode* KNextUnpartitionedBody(MeDict* Bodies, MeDictNode* Node)
    {
        while (Node && (static_cast<MdtBody*>(Node->Data)->EnabledFlags & 2))
            Node = MeDictNext(Bodies, Node);
        return Node;
    }

    // a body goes into the partition being built (inlined twice in KBuildPartitions)
    void KAddPartitionBody(MdtPartitionOutput* Output, INT Slot, MdtBody* Body)
    {
        const INT P = Output->NumPartitions;
        Output->Bodies[Slot] = Body;
        Body->Unknown1E8 = Output->BodiesSize[P];
        Body->Unknown1E4 = Output->BodiesSize[P] + Output->BodiesStart[P];
        Body->EnabledFlags |= 2;
        Body->Unknown1E0 = P;
        Output->TotalBodies++;
        Output->BodiesSize[P]++;
    }

    // 0x0007d90a. splits the enabled bodies into partitions of bodies joined by constraints, enabling any disabled
    // body reached (flagged 4); the name is from its error messages. EndCB runs after each partition. the xbox passes
    // Output in ESI and keeps the visited lists on the stack.
    void KBuildPartitions(MeDict* Bodies, void (*EndCB)(MdtPartitionOutput* Output, void* Params), void* Params,
        MdtPartitionOutput* Output)
    {
        TArray<MdtBody*> Visited;
        TArray<MdtConstraint*> Joined;
        Output->NumPartitions = 0;
        Output->TotalBodies = 0;
        Output->TotalConstraints = 0;
        Output->TotalContacts = 0;
        Output->TotalJoints = 0;
        Output->TotalRows = 0;
        for (MeDictNode* Node = KNextUnpartitionedBody(Bodies, MeDictFirst(Bodies)); Node;)
        {
            const INT P = Output->NumPartitions;
            Output->BodiesSize[P] = 0;
            Output->ConstraintsSize[P] = 0;
            MdtPartitionInfoReset(&Output->Info[P]);
            Output->BodiesStart[P] = Output->TotalBodies;
            Output->ConstraintsStart[P] = Output->TotalConstraints;
            INT Next = Output->BodiesStart[P];
            MdtBody* First = static_cast<MdtBody*>(Node->Data);
            Visited.AddItem(First);
            KAddPartitionBody(Output, Next++, First);
            // every body reached is walked in turn for its constraints
            for (INT i = Output->BodiesStart[P]; i < Output->BodiesSize[P] + Output->BodiesStart[P];)
            {
                MdtBody* Body = static_cast<MdtBody*>(Output->Bodies[i++]);
                for (MeDictNode* Entry = MeDictFirst(&Body->Constraints); Entry; Entry = MeDictNext(&Body->Constraints, Entry))
                {
                    MdtConstraint* Constraint = static_cast<MdtConstraint*>(Entry->Data);
                    if (Constraint->Flags & 2)
                        continue;
                    if (Output->TotalConstraints >= Output->MaxConstraints)
                        MeFatalError(1, "KBuildPartitions: Adding too many constraints.");
                    Output->Constraints[Output->TotalConstraints] = Constraint;
                    Joined.AddItem(Constraint);
                    Output->TotalConstraints++;
                    Output->ConstraintsSize[P]++;
                    MdtPartitionInfoAddConstraint(&Output->Info[P], Constraint);
                    Constraint->Flags |= 2;
                    for (INT k = 0; k < 2; k++)
                    {
                        MdtBody* Other = Constraint->Body[k];
                        if (!Other)
                            continue;
                        if (Other->Tag != 100)
                            MeFatalError(0, "KBuildPartitions: Constraint found with invalid or destroyed MdtBody.");
                        if (Other == Body || (Other->EnabledFlags & 2))
                            continue;
                        if (Output->TotalBodies >= Output->MaxBodies)
                            MeFatalError(1, "KBuildPartitions: Adding too many constraints.");
                        Visited.AddItem(Other);
                        KAddPartitionBody(Output, Next++, Other);
                    }
                }
                if (!MdtBodyIsEnabled(Body))
                {
                    MdtBodyEnable(Body);
                    Body->EnabledFlags |= 4;
                }
                else
                    Body->EnabledFlags &= ~4u;
            }
            MdtPartitionInfo& Info = Output->Info[P];
            if (Info.RowCount % 4)
                Info.RowCount = Info.RowCount - Info.RowCount % 4 + 4;
            Output->TotalRows += Info.RowCount;
            Output->TotalJoints += Info.JointCount;
            Output->TotalContacts += Info.ContactCount;
            if (Output->NumPartitions >= Output->MaxPartitions)
                MeFatalError(1, "KBuildPartitions: Adding too many partitions.");
            Output->NumPartitions++;
            Node = KNextUnpartitionedBody(Bodies, Node);
            if (EndCB)
                EndCB(Output, Params);
        }
        for (INT i = 0; i < Joined.Num(); i++)
            Joined[i]->Flags &= ~2u;
        for (INT i = 0; i < Visited.Num(); i++)
            Visited[i]->EnabledFlags &= ~2u;
    }

    // 0x004722a4. a pass over a partition's actors marks each one it has visited with this (name invented)
    INT KStepTag;

    // 0x00089aaf. name invented. a nan or infinity in a body's force, torque or accelerations or a constraint's
    // force zeroes them all and stops the bodies; the actors that destroy on a sim error are listed. the xbox
    // passes the constraints in ECX.
    UBOOL KCheckSimError(MdtKeaConstraints* Constraints, MdtBody* const* Bodies, INT NumBodies, TArray<AActor*>& Destroy)
    {
        auto Bad = [](FLOAT F)
        {
            DWORD D;
            memcpy(&D, &F, sizeof(D));
            return (D & 0x7f800000) == 0x7f800000;
        };
        UBOOL Error = 0;
        for (INT i = 0; i < NumBodies && !Error; i++)
        {
            const MdtBody* Body = Bodies[i];
            for (INT k = 0; k < 3; k++)
                if (Bad(Body->Acceleration[k]) || Bad(Body->AngularAcceleration[k]) || Bad(Body->Force[k]) || Bad(Body->Torque[k]))
                    Error = 1;
        }
        for (INT i = 0; i < Constraints->NumConstraints && !Error; i++)
        {
            const FLOAT* F = Constraints->Forces + i * 16;
            for (INT k = 0; k < 3; k++)
                if (Bad(F[k]) || Bad(F[4 + k]) || Bad(F[8 + k]) || Bad(F[12 + k]))
                    Error = 1;
        }
        if (!Error)
            return 0;
        for (INT i = 0; i < NumBodies; i++)
        {
            MdtBody* Body = Bodies[i];
            for (INT k = 0; k < 3; k++)
            {
                Body->Force[k] = 0.f;
                Body->Torque[k] = 0.f;
                Body->Acceleration[k] = 0.f;
                Body->AngularAcceleration[k] = 0.f;
                Body->LinearVelocity[k] = 0.f;
                Body->AngularVelocity[k] = 0.f;
            }
        }
        for (INT i = 0; i < Constraints->NumConstraints; i++)
            for (INT v = 0; v < 4; v++)
                for (INT k = 0; k < 3; k++)
                    Constraints->Forces[i * 16 + v * 4 + k] = 0.f;
        GLog->Logf(TEXT("(Karma:) SimError!"));
        for (INT i = 0; i < NumBodies; i++)
        {
            AActor* Actor = KBodyGetActor(Bodies[i]);
            INT Index;
            // not checked for null
            if (Cast<UKarmaParams>(Actor->KParams)->bDestroyOnSimError && !Destroy.FindItem(Actor, Index))
                Destroy.AddItem(Actor);
        }
        return 1;
    }

    // 0x00082535. name invented. where the centre of mass transform ComTM goes in a step of h: moved by V and turned
    // by W from the quaternion Q, ignoring any fast spin axis. the xbox passes Q, W, Out and V in registers.
    void KPredictComTransform(FLOAT* Out, const FLOAT* Q, const FLOAT* W, const FLOAT* V, const FLOAT* ComTM, FLOAT h)
    {
        for (INT i = 0; i < 16; i++)
            Out[i] = (i % 5) ? 0.f : 1.f;
        for (INT i = 0; i < 3; i++)
            Out[12 + i] = V[i] * h + ComTM[12 + i];
        FLOAT Q0 = (((0.f - W[0] * Q[1]) - W[1] * Q[2]) - W[2] * Q[3]) * 0.5f * h + Q[0];
        FLOAT Q1 = ((Q[0] * W[0] + W[1] * Q[3]) - W[2] * Q[2]) * 0.5f * h + Q[1];
        FLOAT Q2 = ((Q[1] * W[2] - W[0] * Q[3]) + Q[0] * W[1]) * 0.5f * h + Q[2];
        FLOAT Q3 = ((W[0] * Q[2] - Q[1] * W[1]) + Q[0] * W[2]) * 0.5f * h + Q[3];
        // the length is summed and rooted in double and only its inverse rounded (pc engine 0x1057d448)
        const FLOAT Inv = static_cast<FLOAT>(1.0 / sqrt(static_cast<DOUBLE>(Q3) * Q3 + static_cast<DOUBLE>(Q2) * Q2 + static_cast<DOUBLE>(Q1) * Q1 + static_cast<DOUBLE>(Q0) * Q0));
        Q0 *= Inv;
        Q1 *= Inv;
        Q2 *= Inv;
        Q3 *= Inv;
        Out[0] = ((Q0 * Q0 + Q1 * Q1) - Q2 * Q2) - Q3 * Q3;
        Out[4] = Q2 * Q1 * 2.f - Q3 * Q0 * 2.f;
        Out[1] = Q3 * Q0 * 2.f + Q2 * Q1 * 2.f;
        Out[8] = Q2 * Q0 * 2.f + Q3 * Q1 * 2.f;
        Out[5] = ((Q0 * Q0 - Q1 * Q1) + Q2 * Q2) - Q3 * Q3;
        Out[9] = Q3 * Q2 * 2.f - Q1 * Q0 * 2.f;
        Out[2] = Q3 * Q1 * 2.f - Q2 * Q0 * 2.f;
        Out[6] = Q1 * Q0 * 2.f + Q3 * Q2 * 2.f;
        Out[10] = ((Q0 * Q0 - Q1 * Q1) - Q2 * Q2) + Q3 * Q3;
    }

    // 0x0007dc6c. name invented. the radius of a ball inside the geometry, scaled by 1/sqrt 2; 0 for the types it
    // does not know. the xbox passes the geometry in ESI.
    FLOAT KGeometryInnerRadius(McdGeometry* Geometry)
    {
        switch (static_cast<BYTE>(Geometry->TypeId))
        {
        case 1:
            return McdSphereGetRadius(reinterpret_cast<McdSphere*>(Geometry)) * 0.70710677f;
        case 2:
        {
            FLOAT X, Y, Z;
            McdBoxGetDimensions(reinterpret_cast<McdBox*>(Geometry), &X, &Y, &Z);
            FLOAT Min = Y > X ? X : Y;
            if (Z > Min)
                Z = Min;
            return Z * 0.5f * 0.70710677f;
        }
        case 4:
        {
            // the radius through the shared sphere getter
            const FLOAT Radius = McdSphereGetRadius(reinterpret_cast<McdSphere*>(Geometry));
            const FLOAT HalfHeight = McdCylinderGetHalfHeight(reinterpret_cast<McdCylinder*>(Geometry));
            return (HalfHeight > Radius ? Radius : HalfHeight) * 0.70710677f;
        }
        default:
            return 0.f;
        }
    }

    // 0x000896ce. name invented. the fraction of the step an aggregate's parts can move from OldTM to NewTM before
    // their inner balls hit the level or terrain, 1 for anything else. the xbox passes NewTM in EBX.
    FLOAT KSafeTimeFraction(McdModel* Model, const FLOAT* OldTM, AActor* Actor, const FLOAT* NewTM)
    {
        FLOAT Min = 1.f;
        McdGeometry* Geometry = McdModelGetGeometry(Model);
        // the type is the low byte, the reference count is above it (pc engine 0x10587427)
        if (static_cast<BYTE>(Geometry->TypeId) != 8)
            return 1.f;
        McdAggregate* Aggregate = reinterpret_cast<McdAggregate*>(Geometry);
        // the count through the shared "+0x14" getter
        for (INT i = 0; i < Aggregate->UsedCount; i++)
        {
            FMemMark Mark(GMem);
            const FLOAT Radius = KGeometryInnerRadius(McdAggregateGetElementGeometry(Aggregate, i)) * 50.f;
            const FVector Extent(Radius, Radius, Radius);
            const FLOAT* P = McdAggregateGetElementTransformPtr(Aggregate, i) + 12;
            // the terms in the pc's order: Z, Y, X, then the position
            const FVector Start((OldTM[8] * P[2] + OldTM[4] * P[1] + OldTM[0] * P[0] + OldTM[12]) * 50.f,
                (OldTM[9] * P[2] + OldTM[5] * P[1] + OldTM[1] * P[0] + OldTM[13]) * 50.f,
                (OldTM[10] * P[2] + OldTM[6] * P[1] + OldTM[2] * P[0] + OldTM[14]) * 50.f);
            const FVector End((NewTM[8] * P[2] + NewTM[4] * P[1] + NewTM[0] * P[0] + NewTM[12]) * 50.f,
                (NewTM[9] * P[2] + NewTM[5] * P[1] + NewTM[1] * P[0] + NewTM[13]) * 50.f,
                (NewTM[10] * P[2] + NewTM[6] * P[1] + NewTM[2] * P[0] + NewTM[14]) * 50.f);
            FCheckResult* Hits = Actor->XLevel->MultiLineCheck(GMem, End, Start, Extent, Actor->Level, 0x86, Actor);
            if (KGData && (KGData->Unknown15020 & 0x800))
            {
                const FColor Color = { 255, 255, 0, 255 };
                GTempLineBatcher->AddLine(Start, End, Color);
                FBox Box;
                Box.Min = Start - Extent;
                Box.Max = Start + Extent;
                Box.IsValid = 1;
                GTempLineBatcher->AddBox(Box, Color);
                Box.Min = End - Extent;
                Box.Max = End + Extent;
                Box.IsValid = 1;
                GTempLineBatcher->AddBox(Box, Color);
            }
            FLOAT Time = 1.f;
            for (FCheckResult* Hit = Hits; Hit; Hit = Hit->GetNext())
                if (Hit->Actor == Actor->Level || Hit->Actor->IsA(ATerrainInfo::StaticClass()))
                {
                    Time = Hit->Time;
                    break;
                }
            Mark.Pop();
            if (Time < Min)
                Min = Time;
        }
        return Min;
    }

    // 0x0008201f. name invented. KarmaIntegrate's position half for a step of h, for when the velocities are
    // already stepped. the xbox passes the transforms in EAX.
    void KIntegrateTransforms(MdtBody* const* Bodies, INT NumBodies, FLOAT h, FLOAT* Transforms)
    {
        for (INT b = 0; b < NumBodies; b++)
        {
            MdtBody* Body = Bodies[b];
            FLOAT* T = Transforms + b * 16;
            for (INT i = 0; i < 3; i++)
                T[12 + i] = Body->LinearVelocity[i] * h + T[12 + i];
            T[15] = 1.f;
            FLOAT W[3] = { Body->AngularVelocity[0], Body->AngularVelocity[1], Body->AngularVelocity[2] };
            if (Body->Flags & 1)
            {
                const FLOAT* Axis = Body->FastSpinAxis;
                const FLOAT Spin = Axis[2] * W[2] + Axis[1] * W[1] + Axis[0] * W[0];
                MeQuaternionFiniteRotation(Body->Quaternion, Axis, Spin * h);
                for (INT i = 0; i < 3; i++)
                    W[i] = W[i] - Axis[i] * Spin;
            }
            FLOAT* Q = Body->Quaternion;
            const FLOAT Q1 = ((Q[3] * W[1] + Q[0] * W[0]) - W[2] * Q[2]) * 0.5f;
            const FLOAT Q2 = ((Q[1] * W[2] - Q[3] * W[0]) + Q[0] * W[1]) * 0.5f;
            const FLOAT Q3 = ((W[0] * Q[2] - Q[1] * W[1]) + Q[0] * W[2]) * 0.5f;
            Q[0] = (((0.f - Q[1] * W[0]) - W[1] * Q[2]) - Q[3] * W[2]) * 0.5f * h + Q[0];
            Q[1] = Q1 * h + Q[1];
            Q[2] = Q2 * h + Q[2];
            Q[3] = Q3 * h + Q[3];
            FLOAT Length = 0.f;
            for (INT i = 0; i < 4; i++)
                Length = Q[i] * Q[i] + Length;
            T[3] = 0.f;
            T[7] = 0.f;
            T[11] = 0.f;
            // the inverse root of the float sum stays a double, and each product is rounded on store (pc engine 0x1057d01f)
            const DOUBLE Inv = 1.0 / sqrt(static_cast<DOUBLE>(Length));
            for (INT i = 0; i < 4; i++)
                Q[i] = static_cast<FLOAT>(Inv * Q[i]);
            T[0] = ((Q[0] * Q[0] + Q[1] * Q[1]) - Q[2] * Q[2]) - Q[3] * Q[3];
            T[4] = Q[2] * Q[1] * 2.f - Q[3] * Q[0] * 2.f;
            T[8] = (Q[3] * Q[1] + Q[2] * Q[0]) * 2.f;
            T[1] = (Q[2] * Q[1] + Q[3] * Q[0]) * 2.f;
            T[5] = ((Q[0] * Q[0] - Q[1] * Q[1]) + Q[2] * Q[2]) - Q[3] * Q[3];
            T[9] = Q[3] * Q[2] * 2.f - Q[1] * Q[0] * 2.f;
            T[2] = Q[3] * Q[1] * 2.f - Q[2] * Q[0] * 2.f;
            T[6] = (Q[3] * Q[2] + Q[1] * Q[0]) * 2.f;
            T[10] = ((Q[0] * Q[0] - Q[1] * Q[1]) - Q[2] * Q[2]) + Q[3] * Q[3];
        }
    }

    // 0x00089d21. steps the world's dynamics by TimeStep (name invented). each partition gets its actors'
    // preKarmaStep, the solve, then either Karma's integration or, with safe time on, one cut short so no karma
    // aggregate with a safe time mode passes through the level; postKarmaStep and the sim error destroys come at
    // the end.
    // port: partitions, bodies, constraints and rows solved since the last karma line, and its biggest partition
    INT GPortKarmaSolved[4] = {};
    INT GPortKarmaBiggestRows = 0, GPortKarmaBiggestBodies = 0;
    FName GPortKarmaBiggestActor = NAME_None;

    void KWorldStep(MdtWorld* World, FLOAT TimeStep, ULevel* Level)
    {
        TArray<AActor*> Destroy;
        TArray<AActor*> Stepped;
        MdtPartitionOutput* Partitions = MdtPartitionOutputCreateInChunk(&World->Unknown14C, World->BodyCount, World->EnabledConstraintCount);
        KBuildPartitions(&World->EnabledBodies, KAutoDisableLastPartition, World, Partitions);
        for (INT p = 0; p < Partitions->NumPartitions; p++)
        {
            MdtBody* const* Bodies = reinterpret_cast<MdtBody* const*>(Partitions->Bodies + Partitions->BodiesStart[p]);
            const INT NumBodies = Partitions->BodiesSize[p];
            MdtConstraint* const* Constraints = reinterpret_cast<MdtConstraint* const*>(Partitions->Constraints + Partitions->ConstraintsStart[p]);
            const INT NumConstraints = Partitions->ConstraintsSize[p];
            // a partition with a ragdoll runs at the ragdoll time scale
            FLOAT Step = TimeStep;
            for (INT i = 0; i < NumBodies; i++)
            {
                // PHYS_KarmaRagDoll
                if (KBodyGetActor(Bodies[i])->Physics == 14)
                {
                    Step = Level->GetLevelInfo()->RagdollTimeScale * TimeStep;
                    break;
                }
            }
            KStepTag++;
            for (INT i = 0; i < NumBodies; i++)
            {
                AActor* Actor = KBodyGetActor(Bodies[i]);
                if (Actor->KStepTag != KStepTag)
                {
                    Actor->KStepTag = KStepTag;
                    Actor->preKarmaStep(Step);
                }
            }
            KStepTag++;
            for (INT i = 0; i < NumConstraints; i++)
            {
                AActor* Actor = static_cast<AActor*>(Constraints[i]->UserData);
                if (Actor && Actor->KStepTag != KStepTag)
                {
                    Actor->KStepTag = KStepTag;
                    Actor->preKarmaStep(Step);
                }
            }
            FLOAT* Transforms = static_cast<FLOAT*>(MeChunkGetMem(&World->UnknownDC, NumBodies * 16 * sizeof(FLOAT)));
            const MdtPartitionInfo& Info = Partitions->Info[p];
            MdtKeaConstraints* Kea = MdtKeaConstraintsCreateInChunk(&World->Unknown134, 1, Info.ContactCount + Info.JointCount, Info.RowCount);
            MdtKeaParameters& Parameters = World->KeaParameters;
            const INT Rows = MdtPackPartition(Partitions, p, Step, World, &Parameters, Transforms, Kea);
            // port: what each step solves, and the biggest partition's first actor, for the karma line
            GPortKarmaSolved[0]++;
            GPortKarmaSolved[1] += NumBodies;
            GPortKarmaSolved[2] += NumConstraints;
            GPortKarmaSolved[3] += Rows;
            if (Rows > GPortKarmaBiggestRows)
            {
                GPortKarmaBiggestRows = Rows;
                GPortKarmaBiggestBodies = NumBodies;
                GPortKarmaBiggestActor = KBodyGetActor(Bodies[0])->GetClass()->GetFName();
            }
            Parameters.Gamma = World->Gamma;
            Parameters.StepSize = Step;
            const INT PoolSize = MdtKeaMemoryRequired(Kea->NumRowsExcPaddingPartition, Kea->NumPartitions, Rows, NumBodies);
            Parameters.MemoryPool = MeChunkGetMem(&World->Unknown9C, PoolSize);
            Parameters.MemoryPoolSize = PoolSize;
            // 0x001f01a0, an empty function, is called here with 0
            MdtKeaAddConstraintForces(*Kea, Bodies, Transforms, NumBodies, Parameters);
            UBOOL SimError = 0;
            if (World->Unknown22C)
                SimError = KCheckSimError(Kea, Bodies, NumBodies, Destroy);
            if (!KGData->UseSafeTime)
                MdtKeaIntegrateSystem(Bodies, Transforms, NumBodies, Parameters);
            else
            {
                FLOAT SafeStep = Step;
                for (INT i = 0; i < NumBodies; i++)
                {
                    MdtBody* Body = Bodies[i];
                    for (INT k = 0; k < 3; k++)
                        Body->LinearVelocity[k] = Body->Acceleration[k] * Step + Body->LinearVelocity[k];
                    for (INT k = 0; k < 3; k++)
                        Body->AngularVelocity[k] = Body->AngularAcceleration[k] * Step + Body->AngularVelocity[k];
                    McdModel* Model = Body->Model;
                    if (!static_cast<BYTE>(McdModelGetGeometry(Model)->TypeId))
                        continue;
                    AActor* Actor = KModelGetActor(Model);
                    // PHYS_Karma with a safe time mode
                    if (Actor->Physics != 13 || !static_cast<UKarmaParams*>(Actor->KParams)->SafeTimeMode)
                        continue;
                    FLOAT OldTM[16];
                    memcpy(OldTM, Body->TM, sizeof(OldTM));
                    FLOAT NewTM[16];
                    KPredictComTransform(NewTM, Body->Quaternion, Body->AngularVelocity, Body->LinearVelocity, Transforms + i * 16, Step);
                    if (Body->HasComOffset)
                    {
                        const FLOAT X = Body->ComOffset[0] * -1.f;
                        const FLOAT Y = Body->ComOffset[1] * -1.f;
                        const FLOAT Z = Body->ComOffset[2] * -1.f;
                        const FLOAT P[3] = { NewTM[0] * X + NewTM[8] * Z + NewTM[4] * Y + NewTM[12],
                            NewTM[1] * X + NewTM[9] * Z + NewTM[5] * Y + NewTM[13],
                            NewTM[2] * X + NewTM[10] * Z + NewTM[6] * Y + NewTM[14] };
                        for (INT k = 0; k < 3; k++)
                            NewTM[12 + k] = P[k];
                    }
                    const FLOAT Safe = KSafeTimeFraction(Model, OldTM, Actor, NewTM) * Step;
                    if (!(Safe > SafeStep))
                        SafeStep = Safe;
                }
                if (World->MinSafeTime > SafeStep)
                    SafeStep = World->MinSafeTime;
                KIntegrateTransforms(Bodies, NumBodies, SafeStep, Transforms);
            }
            MeChunkPutMem(&World->Unknown9C, Parameters.MemoryPool);
            MdtUnpackBodies(Transforms, p, Partitions);
            const INT Count = MdtUnpackForces(Kea->Forces, p, Partitions);
            if (Count != Kea->NumConstraints)
                GLog->Logf(TEXT("(Karma): conCount (%d) != keaCon->num_constraints (%d)"), Count, Kea->NumConstraints);
            if (!SimError)
            {
                KStepTag++;
                for (INT i = 0; i < NumBodies; i++)
                {
                    AActor* Actor = KBodyGetActor(Bodies[i]);
                    if (Actor->KStepTag != KStepTag)
                    {
                        Actor->KStepTag = KStepTag;
                        Stepped.AddUniqueItem(Actor);
                    }
                }
                KStepTag++;
                for (INT i = 0; i < NumConstraints; i++)
                {
                    AActor* Actor = static_cast<AActor*>(Constraints[i]->UserData);
                    if (Actor && Actor->KStepTag != KStepTag)
                    {
                        Actor->KStepTag = KStepTag;
                        Stepped.AddItem(Actor);
                    }
                }
            }
            MeChunkPutMem(&World->Unknown134, Kea);
            MeChunkPutMem(&World->UnknownDC, Transforms);
        }
        MeChunkPutMem(&World->Unknown14C, Partitions);
        for (MeDictNode* Node = MeDictFirst(&World->EnabledBodies); Node; Node = MeDictNext(&World->EnabledBodies, Node))
        {
            MdtBody* Body = static_cast<MdtBody*>(Node->Data);
            MdtBodyResetForces(Body);
            Body->Unknown238 = FLT_MAX;
        }
        for (INT i = 0; i < Stepped.Num(); i++)
            if (Stepped[i] && !Stepped[i]->bDeleteMe)
                Stepped[i]->postKarmaStep();
        for (INT i = 0; i < Destroy.Num(); i++)
            if (Destroy[i] && !Destroy[i]->bDeleteMe)
                Level->DestroyActor(Destroy[i], 0);
    }
}

// 0x00090a71. steps the level's karma world, twice when the frame is long.
void KTickLevelKarma(ULevel* Level, FLOAT DeltaSeconds)
{
    if (!KGData || !Level->KarmaWorld)
        return;

    INT Steps = 1;
    if (Level->GetLevelInfo())
        KGData->Unknown15028 = !Level->GetLevelInfo()->bPlayersOnly;
    FLOAT Time = 0.03f;
    if (KGData->Unknown15028)
    {
        KGData->Unknown15024 = 1;
        Time = Level->GetLevelInfo()->KarmaTimeScale * DeltaSeconds;
    }
    if (KSettings.DoDoubleTickTimestep <= Time)
        Steps = 2;

    const FLOAT StepTime = Time / Steps;
    // port: every 30 s, karma's steps a frame (two past DoDoubleTickTimestep, as on the xbox at 30 fps), ragdolls and
    // enabled bodies and constraints
    {
        static INT Frames = 0, StepCount = 0, Ragdolls = 0, Bodies = 0, Constraints = 0;
        static DOUBLE Next = 0.0;
        Frames++;
        StepCount += Steps;
        Ragdolls += Level->Ragdolls.Num();
        if (Level->KarmaWorld)
        {
            Bodies += Level->KarmaWorld->EnabledBodyCount;
            Constraints += Level->KarmaWorld->EnabledConstraintCount;
        }
        if (GPortProfileOn && (Frames & 63) == 0)
        {
            const DOUBLE Now = appSeconds();
            if (Now >= Next)
            {
                if (Next != 0.0)
                {
                    const INT Steps30 = Max(StepCount, 1);
                    GLog->Logf(TEXT("karma in 30 s: %.2f steps a frame, %.1f ragdolls, %.1f enabled bodies, %.1f enabled constraints; ")
                               TEXT("solved a step: %.2f partitions, %.1f bodies, %.1f constraints, %.1f rows; biggest %d rows, %d bodies, first actor class %s"),
                        StepCount / static_cast<FLOAT>(Frames), Ragdolls / static_cast<FLOAT>(Frames), Bodies / static_cast<FLOAT>(Frames),
                        Constraints / static_cast<FLOAT>(Frames), GPortKarmaSolved[0] / static_cast<FLOAT>(Steps30), GPortKarmaSolved[1] / static_cast<FLOAT>(Steps30),
                        GPortKarmaSolved[2] / static_cast<FLOAT>(Steps30), GPortKarmaSolved[3] / static_cast<FLOAT>(Steps30), GPortKarmaBiggestRows,
                        GPortKarmaBiggestBodies, *GPortKarmaBiggestActor);
                    // the bodies still awake, with where they are and how fast they move (a body falling or resting on nothing never sleeps)
                    FString Awake;
                    INT Listed = 0;
                    for (MeDictNode* Node = MeDictFirst(&Level->KarmaWorld->EnabledBodies); Node && Listed < 8; Node = MeDictNext(&Level->KarmaWorld->EnabledBodies, Node))
                    {
                        MdtBody* Body = static_cast<MdtBody*>(Node->Data);
                        AActor* Owner = Body->Model ? KBodyGetActor(Body) : nullptr;
                        if (!Owner || Owner->Physics != 13)
                            continue;
                        FLOAT V[3];
                        MdtBodyGetLinearVelocity(Body, V);
                        Awake += FString::Printf(TEXT(" [%s (%s) at %.0f %.0f %.0f velocity %.0f %.0f %.0f touching level %d alive %.1f]"), Owner->GetName(), Owner->GetClass()->GetName(),
                            Owner->Location.X, Owner->Location.Y, Owner->Location.Z, V[0] * K_ME2UScale, V[1] * K_ME2UScale, V[2] * K_ME2UScale,
                            Cast<UKarmaParams>(Owner->KParams) ? static_cast<INT>(Cast<UKarmaParams>(Owner->KParams)->bContactingLevel) : -1, Body->AliveTime);
                        Listed++;
                    }
                    if (Listed)
                        GLog->Logf(TEXT("karma awake:%s"), *Awake);
                }
                GPortKarmaSolved[0] = GPortKarmaSolved[1] = GPortKarmaSolved[2] = GPortKarmaSolved[3] = 0;
                GPortKarmaBiggestRows = GPortKarmaBiggestBodies = 0;
                GPortKarmaBiggestActor = NAME_None;
                Next = Now + 30.0;
                Frames = StepCount = Ragdolls = Bodies = Constraints = 0;
            }
        }
    }
    for (; Steps; Steps--)
    {
        const FLOAT TimeStep = KSettings.MaxTimestep >= StepTime ? StepTime : KSettings.MaxTimestep;
        const FLOAT Gamma = KSettings.GammaPerSec * TimeStep;
        const FLOAT Capped = KSettings.GammaMax > Gamma ? Gamma : KSettings.GammaMax;
        MdtWorldSetGamma(Level->KarmaWorld, KSettings.GammaMin > Capped ? KSettings.GammaMin : Capped);
        KGData->TimeStep = TimeStep;
        {
            FPortZone Zone(PZ_KarmaTrilist);
            for (INT i = 0; i < Level->Ragdolls.Num(); i++)
                KUpdateRagdollTrilist(Level->Ragdolls[i]);
        }
        { FPortZone Zone(PZ_KarmaContacts); KUpdateContacts(Level->Unknown1148, Level); }
        if (KGData->Unknown15024)
        {
            FPortZone Zone(PZ_KarmaWorld);
            KWorldStep(Level->KarmaWorld, TimeStep, Level);
        }
    }
}

// ULevel::Tick clears this inline once its actors have ticked
void KEndLevelTick()
{
    if (KGData)
        KGData->Unknown15024 = 0;
}

// 0x0007ebd9. the karma debugging commands; the real name is not known.
UBOOL KExec(const TCHAR* Cmd, FOutputDevice& Ar)
{
    if (ParseCommand(&Cmd, TEXT("KDRAW")))
    {
        if (!KGData)
        {
            Ar.Log(TEXT("Cannot execute Karma debugging options (No KGData)."));
            return 0;
        }
        if (ParseCommand(&Cmd, TEXT("COLLISION")))
            KGData->Unknown15020 ^= 0x1;
        else if (ParseCommand(&Cmd, TEXT("CONTACTS")))
            KGData->Unknown15020 ^= 0x100;
        else if (ParseCommand(&Cmd, TEXT("JOINTS")))
            KGData->Unknown15020 ^= 0x30;
        else if (ParseCommand(&Cmd, TEXT("TRIANGLES")))
            KGData->Unknown15020 ^= 0x200;
        else if (ParseCommand(&Cmd, TEXT("COM")))
            KGData->Unknown15020 ^= 0x2;
        else if (ParseCommand(&Cmd, TEXT("ORIGIN")))
            KGData->Unknown15020 ^= 0x4;
        else if (ParseCommand(&Cmd, TEXT("WHEEL")))
            KGData->Unknown15020 ^= 0x400;
        else if (ParseCommand(&Cmd, TEXT("SAFETIME")))
            KGData->Unknown15020 ^= 0x800;
        else if (ParseCommand(&Cmd, TEXT("REPULSORS")))
            KGData->Unknown15020 ^= 0x1000;
        else
            return 0;
        Ar.Log(TEXT("Karma debugging option recognized"));
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("KSTEP")))
    {
        if (!KGData)
        {
            Ar.Log(TEXT("Cannot execute Karma debugging options (No KGData)."));
            return 0;
        }
        KGData->Unknown15024 = !KGData->Unknown15024;
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("KSTOP")))
    {
        if (!KGData)
        {
            Ar.Log(TEXT("Cannot execute Karma debugging options (No KGData)."));
            return 0;
        }
        KGData->Unknown15028 = !KGData->Unknown15028;
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("KSAFETIME")))
    {
        if (!KGData)
        {
            Ar.Log(TEXT("Cannot execute Karma debugging options (No KGData)."));
            return 0;
        }
        if (ParseCommand(&Cmd, TEXT("0")))
            KGData->UseSafeTime = 0;
        else if (ParseCommand(&Cmd, TEXT("1")))
            KGData->UseSafeTime = 1;
        Ar.Log(KGData->UseSafeTime ? TEXT("Karma Safe-Time Enabled.") : TEXT("Karma Safe-Time Disabled."));
        return 1;
    }
    return 0;
}

// 0x0008946f. name invented. adds the actor to its level's Unknown1148 list once, or takes it out.
void KSetActorListed(AActor* Actor, UBOOL bListed)
{
    TArray<AActor*>& List = Actor->XLevel->Unknown1148;
    if (!bListed)
    {
        List.RemoveItem(Actor);
        return;
    }
    INT Index = 0;
    if (!List.FindItem(Actor, Index))
        List.AddItem(Actor);
}

namespace
{
    // 0x004723b4. bumped for each new group of joined actors.
    INT KJoinedTagCount = 0;

    // 0x00085a73. name invented. gives the actor and everything joined to it by non-contact constraints the same
    // JoinedTag, starting a new tag when bNewTag is set.
    void KTagJoinedActors(AActor* Actor, UBOOL bNewTag)
    {
        if (bNewTag)
            KJoinedTagCount++;
        if (Actor->JoinedTag == KJoinedTagCount)
            return;
        Actor->JoinedTag = KJoinedTagCount;
        McdModel* Model = Actor->getKModel();
        if (!Model)
            return;
        MdtBody* Body = McdModelGetBody(Model);
        if (!Body)
            return;
        for (MeDictNode* Node = MeDictFirst(&Body->Constraints); Node;)
        {
            MdtConstraint* Constraint = static_cast<MdtConstraint*>(Node->Data);
            Node = MeDictNext(&Body->Constraints, Node);
            if (MdtConstraintDCastContact(Constraint) || MdtConstraintDCastContactGroup(Constraint))
                continue;
            AActor* Actor0 = KBodyGetActor(MdtConstraintGetBody(Constraint, 0));
            AActor* Actor1 = KBodyGetActor(MdtConstraintGetBody(Constraint, 1));
            if (Actor0 && Actor0 != Actor && !Actor0->bDeleteMe)
                KTagJoinedActors(Actor0, 0);
            else if (Actor1 && Actor1 != Actor && !Actor1->bDeleteMe)
                KTagJoinedActors(Actor1, 0);
        }
    }
}

// 0x00086ca0. name invented. destroys the constraint's MdtConstraint and retags what its first actor is joined to.
void KTermConstraintKarma(AKConstraint* Constraint)
{
    if (!KGData)
        return;
    MdtConstraint* MdtCon = Constraint->getKConstraint();
    if (!MdtCon)
        return;
    // PHYS_Karma
    if (Constraint->Physics == 13)
        Constraint->Physics = 0;
    else
        GLog->Logf(TEXT("(Karma:) KConstraint with Physics != Karma but an MdtConstraint."));
    AActor* Actor1 = Constraint->KConstraintActor1;
    MdtConstraintDisable(MdtCon);
    MdtConstraintDestroy(MdtCon);
    Constraint->KConstraintData = nullptr;
    if (Actor1 && !Actor1->bDeleteMe)
        KTagJoinedActors(Actor1, 1);
}

namespace
{
    // 0x000874d3. name invented. terminates every KConstraint actor's constraint on the body.
    void KTermBodyConstraints(MdtBody* Body)
    {
        for (MeDictNode* Node = MeDictFirst(&Body->Constraints); Node;)
        {
            MdtConstraint* Constraint = static_cast<MdtConstraint*>(Node->Data);
            Node = MeDictNext(&Body->Constraints, Node);
            if (AKConstraint* Actor = Cast<AKConstraint>(static_cast<UObject*>(Constraint->UserData)))
                KTermConstraintKarma(Actor);
        }
    }
}

// 0x00089546. the actor keeps its collision model, which takes a copy of the body's transform, and loses its body and
// stay-upright constraint.
void KTermActorDynamics(AActor* Actor)
{
    if (!KGData)
        return;
    ULevel* Level = Actor->XLevel;
    McdModel* Model = Actor->getKModel();
    if (!Model || !Level)
        return;
    MdtBody* Body = McdModelGetBody(Model);
    if (!Body)
        return;
    UKarmaParams* KParams = Cast<UKarmaParams>(Actor->KParams);
    if (KParams && KParams->KAng3)
    {
        // 0x00184560 is the identity cast to the Angular3 constraint
        MdtConstraintDisable(KParams->KAng3);
        MdtConstraintDestroy(KParams->KAng3);
        KParams->KAng3 = nullptr;
        KParams->bKStayUpright = 0;
    }
    KTermBodyConstraints(Body);
    FLOAT* TM = static_cast<FLOAT*>(MeMemory.CreateAligned(0x40, 0x10));
    MdtBodyGetTransform(Body, TM);
    MdtBodyDisable(Body);
    McdModelSetBody(Model, nullptr);
    McdModelSetTransformPtr(Model, TM);
    MdtBodyDestroy(Body);
    if (static_cast<BYTE>(McdModelGetGeometry(Model)->TypeId))
        McdModelUpdate(Model);
    Level->Unknown1148.RemoveItem(Actor);
}

void KTermActorCollision(AActor* Actor);
void KTermSkeletonKarma(USkeletalMeshInstance* Inst);

// 0x000907b2. name invented. undoes KInitActorKarma.
void KTermActorKarma(AActor* Actor)
{
    if (!KGData)
        return;
    if (McdModel* Model = Actor->getKModel())
    {
        if (McdModelGetBody(Model))
            KTermActorDynamics(Actor);
        KTermActorCollision(Actor);
    }
    if (Actor->MeshInstance && Actor->MeshInstance->IsA(USkeletalMeshInstance::StaticClass()))
    {
        KTermSkeletonKarma(static_cast<USkeletalMeshInstance*>(Actor->MeshInstance));
        return;
    }
    if (AKConstraint* Constraint = Cast<AKConstraint>(Actor))
        if (Constraint->getKConstraint())
            KTermConstraintKarma(Constraint);
}

namespace
{
    // 0x0007e6a0. a copy made with karma's allocator.
    char* KStrdup(const char* Str)
    {
        char* Copy = static_cast<char*>(MeMemory.Create(static_cast<INT>(strlen(Str)) + 1));
        strcpy(Copy, Str);
        return Copy;
    }

    // 0x0008c6b4. the game's copy of MeAssetInstanceCreate (name invented): it also records the pairs of models
    // the asset keeps from colliding.
    MeAssetInstance* KAssetInstanceCreate(MeAssetInstanceFactory* Factory, MeFAsset* Asset, const FLOAT* TM, MdtWorld* World,
        TMap<FKModelPair, INT>* DisabledPairs, UBOOL OwnsParts)
    {
        MeAssetInstance* Instance = static_cast<MeAssetInstance*>(MeMemory.Create(sizeof(MeAssetInstance)));
        const char* AssetId = MeFAssetGetId(Asset);
        Instance->Space = nullptr;
        Instance->Factory = Factory;
        Instance->Asset = Asset;
        Instance->OwnsParts = OwnsParts;
        Instance->World = World;
        Instance->Geometries = MeHashCreate(17);
        Instance->Models = MeHashCreate(17);
        Instance->Joints = MeHashCreate(17);
        MeHashSetKeyFreeFunction(Instance->Geometries, MeMemory.Destroy);
        MeHashSetKeyFreeFunction(Instance->Models, MeMemory.Destroy);
        MeHashSetKeyFreeFunction(Instance->Joints, MeMemory.Destroy);

        MeFAssetIterator It;
        MeFAssetGetGeometryIterator(Asset, &It);
        while (MeFGeometry* Source = static_cast<MeFGeometry*>(MeFAssetIteratorGetNext(&It)))
        {
            McdGeometry* Geometry = McdGMCreateGeometry(Factory->Factory, Source, AssetId);
            if (OwnsParts)
                McdGeometryIncrementReferenceCount(Geometry);
            if (Factory->GeometryPostCreate)
                Factory->GeometryPostCreate(Geometry, Source, Factory->GeometryContext);
            MeHashInsert(KStrdup(Source->Name), Geometry, Instance->Geometries);
        }

        // parts in name order
        const INT PartCount = MeFAssetGetPartCount(Asset);
        TArray<MeFPart*> Parts;
        Parts.AddZeroed(PartCount);
        MeFAssetGetPartsSortedByName(Asset, &Parts[0]);
        for (INT i = 0; i < PartCount; i++)
        {
            MeFPart* Part = Parts[i];
            McdModel* Model = nullptr;
            MeFModel* Source = MeFPartGetModel(Part);
            MeFGeometry* SourceGeometry = MeFModelGetGeometry(Source);
            McdGeometry* Geometry;
            if (Source->Type == 1 || !SourceGeometry)
                Geometry = Factory->Factory->NullGeometry;
            else
                Geometry = static_cast<McdGeometry*>(MeHashLookup(SourceGeometry->Name, Instance->Geometries));
            char* Name = KStrdup(Part->Name);
            if (Factory->CreateModel)
                Model = Factory->CreateModel(Part, Geometry, World, TM);
            if (Factory->ModelPostCreate)
                Factory->ModelPostCreate(Model, Part, Factory->ModelContext);
            MeHashInsert(Name, Model, Instance->Models);
        }

        for (INT i = 0; i < PartCount; i++)
        {
            for (INT j = i + 1; j < PartCount; j++)
            {
                if (MeFPartIsCollisionEnabled(Parts[i], Parts[j]))
                    continue;
                McdModel* Model1 = static_cast<McdModel*>(MeHashLookup(Parts[i]->Name, Instance->Models));
                McdModel* Model2 = static_cast<McdModel*>(MeHashLookup(Parts[j]->Name, Instance->Models));
                if (Model1 && Model2 && (McdModelGetGeometry(Model1)->TypeId & 0xff) && (McdModelGetGeometry(Model2)->TypeId & 0xff))
                {
                    FKModelPair Pair;
                    Pair.A = Model1 < Model2 ? Model2 : Model1;
                    Pair.B = Model1 < Model2 ? Model1 : Model2;
                    DisabledPairs->Set(Pair, 0);
                }
            }
        }

        // a joint needs a body on at least one end
        MeFAssetGetJointIterator(Asset, &It);
        while (MeFJoint* Joint = static_cast<MeFJoint*>(MeFAssetIteratorGetNext(&It)))
        {
            MeFPart* Part1 = MeFJointGetPart(Joint, 0);
            MeFPart* Part2 = MeFJointGetPart(Joint, 1);
            McdModel* Model1 = Part1 ? static_cast<McdModel*>(MeHashLookup(Part1->Name, Instance->Models)) : nullptr;
            McdModel* Model2 = Part2 ? static_cast<McdModel*>(MeHashLookup(Part2->Name, Instance->Models)) : nullptr;
            if ((!Model1 || !McdModelGetBody(Model1)) && (!Model2 || !McdModelGetBody(Model2)))
                continue;
            MdtConstraint* Constraint = nullptr;
            if (Factory->CreateJoint)
            {
                Constraint = Factory->CreateJoint(Joint, World, Model1, Model2, TM);
                if (Constraint)
                    MdtConstraintEnable(Constraint);
            }
            // the xbox checks the context, not the callback
            if (Factory->JointContext)
                Factory->JointPostCreate(Constraint, Joint, Factory->JointContext);
            MeHashInsert(KStrdup(Joint->Name), Constraint, Instance->Joints);
        }
        return Instance;
    }

    // 0x0007f133. McdGMDestroyGeometry for geometry the factory may not have made, which is counted against the
    // second memory stat when freed.
    void KGMDestroyGeometry(MeAssetFactory* Factory, McdGeometry* Geometry)
    {
        if (McdGeometryGetReferenceCount(Geometry) > 0)
            return;
        if ((Geometry->TypeId & 0xff) == 8)
        {
            McdAggregate* Aggregate = reinterpret_cast<McdAggregate*>(Geometry);
            const INT Count = Aggregate->UsedCount;
            for (INT i = 0; i < Count; i++)
            {
                if (McdGeometry* Element = McdAggregateGetElementGeometry(Aggregate, i))
                {
                    McdAggregateRemoveElement(Aggregate, i);
                    KGMDestroyGeometry(Factory, Element);
                }
            }
        }
        if (!(Geometry->TypeId & 0xff))
            return;
        if (void* Name = MeHashLookup(Geometry, Factory->NameByGeometry))
        {
            MeHashRemove(Name, Factory->GeometryByName);
            MeHashRemove(Geometry, Factory->NameByGeometry);
            McdGeometryDestroy(Geometry);
        }
        else
        {
            KGData->UseMemStat2 = 1;
            McdGeometryDestroy(Geometry);
            KGData->Unknown15038--;
            KGData->UseMemStat2 = 0;
        }
    }
}

// 0x000875b4. name invented. destroys the karma geometry made for each scale of the mesh, counted against the second
// memory stat.
void KTermStaticMeshKarma(UStaticMesh* StaticMesh)
{
    if (KGData)
        KGData->UseMemStat2 = 1;
    for (INT i = 0; i < StaticMesh->KarmaGeometries.Num(); i++)
    {
        if (McdGeometry* Geometry = StaticMesh->KarmaGeometries[i])
        {
            McdGeometryDecrementReferenceCount(Geometry);
            KGMDestroyGeometry(KGData->AssetFactory, Geometry);
            StaticMesh->KarmaGeometries[i] = nullptr;
        }
    }
    if (KGData)
        KGData->UseMemStat2 = 0;
    KTermGameKarma();
}

// 0x0008ca26. builds the ragdoll of an actor whose karma params are UKarmaParamsSkel, once: a model for each bone
// with a part of the same name in the KSkeleton asset, and the joint named after it. the bodies start disabled.
void KInitSkeletonKarma(USkeletalMeshInstance* Instance)
{
    if (Instance->KSkelModels.Num() || !KGData)
        return;
    AActor* Actor = Instance->GetActor();
    if (!Actor)
        return;
    ULevel* Level = Actor->XLevel;
    if (!Level)
        return;
    USkeletalMesh* Mesh = static_cast<USkeletalMesh*>(Instance->Mesh);
    UKarmaParamsSkel* Params = Cast<UKarmaParamsSkel>(Actor->KParams);
    if (!Params || Params->KSkeleton == TEXT(""))
        return;
    MdtWorld* World = Level->KarmaWorld;
    if (!World)
    {
        GLog->Log(TEXT("(Karma): KInitSkeletonKarma: Framework, but no world."));
        return;
    }
    const INT NumBones = Mesh->RefSkeleton.Num();
    INT NumJoints = 0;
    INT NumModels = 0;
    MeFAsset* Asset = MeAssetDBLookupAsset(KGData->AssetDB, *Params->KSkeleton);
    if (!Asset)
    {
        // the xbox carries on with no asset
        Params->KSkeleton = TEXT("");
        GLog->Log(TEXT("(Karma): KInitSkeletonKarma: Asset not found."));
    }
    Instance->KSkelModels.AddZeroed(NumBones);
    Instance->KSkelJoints.AddZeroed(NumBones);
    MeAssetInstance* AssetInstance = KAssetInstanceCreate(Level->KarmaFactory, Asset, nullptr, World, &Instance->KSkelDisabledPairs, 0);
    Instance->KSkelFirstBone = -1;
    Instance->KSkelLastBone = -1;
    for (INT i = 0; i < NumBones; i++)
    {
        char Name[512];
        strncpy(Name, *Mesh->RefSkeleton[i].Name, sizeof(Name));
        for (char* Ch = Name; *Ch; Ch++)
            *Ch = static_cast<char>(tolower(static_cast<unsigned char>(*Ch)));
        McdModel* Model = MeAssetInstanceGetModel(AssetInstance, Name);
        MdtConstraint* Joint = MeAssetInstanceGetJoint(AssetInstance, Name);
        if (!Model)
            continue;
        NumModels++;
        KModelData* Data = new(KMemCreate(sizeof(KModelData))) KModelData;
        Data->Actor = Actor;
        McdModelSetUserData(Model, Data);
        if (Instance->KSkelFirstBone == -1)
            Instance->KSkelFirstBone = i;
        Instance->KSkelLastBone = i;
        if (MdtBody* Body = McdModelGetBody(Model))
        {
            MdtBodySetFlag4(Body);
            MdtBodyClearFlag8(Body);
            MdtBodySetLinearVelocityDamping(Body, Params->KLinearDamping);
            MdtBodySetAngularVelocityDamping(Body, Params->KAngularDamping);
            MdtBodyDisable(Body);
        }
        if (Joint)
        {
            if (!MdtConstraintIsEnabled(Joint))
                MdtConstraintEnable(Joint);
            if (MdtHinge* Hinge = MdtConstraintDCastHinge(Joint))
                Hinge->Limit.OffsetSet = 1;
            NumJoints++;
            Instance->KSkelJoints[i] = Joint;
        }
        Instance->KSkelModels[i] = Model;
    }
    if (NumModels != MeFAssetGetPartCount(Asset))
        GLog->Log(TEXT("(Karma): Not All Physics Parts Have Graphics Bones!"));
    if (NumJoints != MeFAssetGetJointCount(Asset))
        GLog->Log(TEXT("(Karma): Not All Physics Joints Have Graphics Bones!"));
    KGData->Unknown15034 += NumModels;

    // the instance only held the parts; geometry nothing uses is freed with it
    TArray<McdGeometry*> Unused;
    MeHashIterator It;
    MeAssetInstanceGetGeometryIterator(AssetInstance, &It);
    while (McdGeometry* Geometry = static_cast<McdGeometry*>(MeHashIteratorGetNext(&It)))
    {
        if (!McdGeometryGetReferenceCount(Geometry))
            Unused.AddItem(Geometry);
    }
    MeAssetInstanceDestroy(AssetInstance);
    for (INT i = 0; i < Unused.Num(); i++)
        KGMDestroyGeometry(KGData->AssetFactory, Unused[i]);
}

void KInitActorKarma(AActor* Actor);

namespace
{
    // 0x00084150. name invented. the body a constraint at Pos joins on the actor: a ragdoll's part for the bone, or
    // the part nearest Pos without one; otherwise the actor's own body.
    void KGetConstraintBody(AActor* Actor, const FVector& Pos, FName BoneName, MdtBody*& Body, McdModel*& Model)
    {
        // PHYS_KarmaRagDoll
        USkeletalMesh* SkelMesh = Actor->Physics == 14 ? Cast<USkeletalMesh>(Actor->Mesh) : nullptr;
        if (!SkelMesh)
        {
            Model = Actor->getKModel();
            Body = Model ? McdModelGetBody(Model) : nullptr;
            return;
        }
        USkeletalMeshInstance* Inst = Cast<USkeletalMeshInstance>(SkelMesh->MeshGetInstance(Actor));
        if (BoneName == NAME_None)
        {
            FLOAT BestDist = FLT_MAX;
            Model = nullptr;
            Body = nullptr;
            for (INT i = 0; i < Inst->KSkelModels.Num(); i++)
            {
                if (!Inst->KSkelModels[i])
                    continue;
                MdtBody* PartBody = McdModelGetBody(Inst->KSkelModels[i]);
                // in double all through; the best is kept as a float (pc engine 0x1057fa26)
                const DOUBLE X = static_cast<DOUBLE>(Pos.X) - PartBody->ComTM[12];
                const DOUBLE Y = static_cast<DOUBLE>(Pos.Y) - PartBody->ComTM[13];
                const DOUBLE Z = static_cast<DOUBLE>(Pos.Z) - PartBody->ComTM[14];
                const DOUBLE Dist = sqrt(X * X + Y * Y + Z * Z);
                if (Dist < BestDist)
                {
                    Model = Inst->KSkelModels[i];
                    BestDist = static_cast<FLOAT>(Dist);
                    Body = PartBody;
                }
            }
            return;
        }
        // an unknown bone is not checked for
        Model = Inst->KSkelModels[Inst->MatchRefBone(BoneName)];
        Body = Model ? McdModelGetBody(Model) : nullptr;
    }

    // 0x00088e37. name invented. forgets an open pair, destroys its contact group and the pair, and takes it out of
    // the pairs waiting for KHandleCollisions.
    void KClosePair(McdModelPair* Pair, ULevel* Level)
    {
        Level->Unknown1150.Remove(KMakeModelPair(Pair->Model1, Pair->Model2));
        if (MdtContactGroup* Group = Pair->ContactGroup)
        {
            MdtContactGroupReset(Group);
            MdtContactGroupDestroy(Group);
            Pair->ContactGroup = nullptr;
        }
        McdGoodbye(Pair);
        static_cast<KModelData*>(McdModelGetUserData(Pair->Model1))->PairedModels.RemoveItem(Pair->Model2);
        static_cast<KModelData*>(McdModelGetUserData(Pair->Model2))->PairedModels.RemoveItem(Pair->Model1);
        McdModelPairContainer* Pending = KGData->Unknown15054;
        for (INT i = Pending->HelloFirst; i < Pending->StayingEnd; i++)
        {
            if (Pending->Array[i] == Pair)
            {
                McdModelPairContainerRemovePair(Pending, &Pending->Array[i]);
                break;
            }
        }
        McdModelPairDestroy(Pair);
    }

    // 0x00088eea. name invented. closes the collision bridge's pair for the two models, if it has one open.
    void KCloseModelPair(McdModel* Model1, McdModel* Model2, ULevel* Level)
    {
        if (McdModelPair** Pair = Level->Unknown1150.Find(KMakeModelPair(Model1, Model2)))
            KClosePair(*Pair, Level);
    }

    // 0x0008c548. name invented. turns off collision between the two models.
    void KDisablePairCollision(McdModel* Model1, McdModel* Model2, ULevel* Level)
    {
        FKModelPair Pair;
        Pair.A = Model1 < Model2 ? Model2 : Model1;
        Pair.B = Model1 < Model2 ? Model1 : Model2;
        if (Level->Unknown1160.Find(Pair))
            return;
        Level->Unknown1160.Set(Pair, 0);
        KCloseModelPair(Model1, Model2, Level);
    }

    // 0x00088f24. name invented. closes every collision pair the model has open.
    void KCloseModelPairs(McdModel* Model, ULevel* Level)
    {
        KModelData* Data = static_cast<KModelData*>(McdModelGetUserData(Model));
        while (Data->PairedModels.Num() > 0)
            KCloseModelPair(Model, Data->PairedModels[0], Level);
    }

    // 0x000827f8. name invented. the actor's karma model, or else the instance of its ragdoll once that has started.
    void KGetActorModels(AActor* Actor, McdModel*& Model, USkeletalMeshInstance*& Inst)
    {
        Inst = nullptr;
        Model = Actor->getKModel();
        if (Model)
            return;
        if (USkeletalMesh* SkelMesh = Cast<USkeletalMesh>(Actor->Mesh))
            Inst = Cast<USkeletalMeshInstance>(SkelMesh->MeshGetInstance(Actor));
        if (Inst && !Inst->Unknown178)
            Inst = nullptr;
    }
}

// 0x00088f50. name invented. closes the collision pairs of the actor's model, or of each part of its ragdoll.
namespace
{
    // 0x000894d8. name invented. destroys a model with its user data, transform and geometry, then ends karma if
    // that was the last.
    void KDestroyModel(McdModel* Model)
    {
        FLOAT* TM = McdModelGetTransformPtr(Model);
        McdGeometry* Geometry = McdModelGetGeometry(Model);
        KModelData* Data = static_cast<KModelData*>(McdModelGetUserData(Model));
        Data->~KModelData();
        KMemDestroy(Data);
        McdModelDestroy(Model);
        KGData->Unknown15034--;
        MeMemory.DestroyAligned(TM);
        if (static_cast<BYTE>(Geometry->TypeId))
            KGMDestroyGeometry(KGData->AssetFactory, Geometry);
        KTermGameKarma();
    }

    // 0x0008ad41. name invented. destroys a ragdoll part's model and its body; the transform is the body's when it has one.
    void KDestroyRagdollModel(McdModel* Model, ULevel* Level)
    {
        if (!Model)
            return;
        FLOAT* TM = nullptr;
        KCloseModelPairs(Model, Level);
        if (MdtBody* Body = McdModelGetBody(Model))
        {
            KTermBodyConstraints(Body);
            MdtBodyDisable(Body);
            MdtBodyDestroy(Body);
        }
        else
            TM = McdModelGetTransformPtr(Model);
        McdGeometry* Geometry = McdModelGetGeometry(Model);
        KModelData* Data = static_cast<KModelData*>(McdModelGetUserData(Model));
        Data->~KModelData();
        KMemDestroy(Data);
        McdModelDestroy(Model);
        KGData->Unknown15034--;
        if (TM)
            MeMemory.DestroyAligned(TM);
        if (static_cast<BYTE>(Geometry->TypeId))
            KGMDestroyGeometry(KGData->AssetFactory, Geometry);
    }
}

void KCloseActorPairs(AActor* Actor)
{
    McdModel* Model;
    USkeletalMeshInstance* Inst;
    KGetActorModels(Actor, Model, Inst);
    if (!Inst)
    {
        if (Model)
            KCloseModelPairs(Model, Actor->XLevel);
        return;
    }
    if (!Inst->Unknown178)
        return;
    const INT First = Max(Inst->KSkelFirstBone, 0);
    const INT Last = Min(Inst->KSkelLastBone, Inst->KSkelJoints.Num() - 1);
    // the last bone's part is left open, unlike the other loops over the parts
    for (INT i = First; i < Last; i++)
        if (Inst->KSkelModels[i])
            KCloseModelPairs(Inst->KSkelModels[i], Actor->XLevel);
}

// 0x0008964d. CT's name (from its log lines). takes the actor's collision model away, and its body first if it has one.
void KTermActorCollision(AActor* Actor)
{
    if (!KGData)
        return;
    if (!Actor->getKModel())
    {
        GLog->Logf(TEXT("(Karma): KTermActorCollision: Actor has no collision."));
        return;
    }
    McdModel* Model = Actor->getKModel();
    if (McdModelGetBody(Model))
    {
        GLog->Logf(TEXT("(Karma): KTermActorCollision: Actor still has dynamics. Automatic KTermActorDynamics."));
        KTermActorDynamics(Actor);
    }
    KCloseModelPairs(Model, Actor->XLevel);
    KDestroyModel(Model);
    Actor->KParams->KarmaData = nullptr;
}

// 0x00090393. name invented. undoes KInitSkeletonKarma: the lifters, joints and part models go.
void KTermSkeletonKarma(USkeletalMeshInstance* Inst)
{
    if (!KGData || !Inst || (!Inst->KSkelJoints.Num() && !Inst->KSkelModels.Num()))
        return;
    AActor* Actor = Inst->GetActor();
    if (!Actor)
        return;
    ULevel* Level = Actor->XLevel;
    UKarmaParamsSkel* Params = Cast<UKarmaParamsSkel>(Actor->KParams);
    if (!Params)
        return;
    if (Actor->bCollideActors && Level && Level->Hash && Actor->OctreeNodes.Num() > 0)
        Level->Hash->RemoveActor(Actor);
    if (Params->KTriList)
    {
        KMemDestroy(Params->KTriList);
        Params->KTriList = nullptr;
    }
    for (INT i = 0; i < Inst->KBoneLifters.Num(); i++)
    {
        MdtContactGroup* Group = Inst->KBoneLifters[i].LiftContact;
        MdtConstraintDisable(&Group->Base);
        MdtContactGroupDestroy(Group);
    }
    Inst->KBoneLifters.Empty();
    INT First = Max(Inst->KSkelFirstBone, 0);
    INT Last = Min(Inst->KSkelLastBone, Inst->KSkelJoints.Num() - 1);
    for (INT i = First; i <= Last; i++)
    {
        if (MdtConstraint* Joint = Inst->KSkelJoints[i])
        {
            MdtConstraintDisable(Joint);
            MdtConstraintDestroy(Joint);
            Inst->KSkelJoints[i] = nullptr;
        }
    }
    First = Max(Inst->KSkelFirstBone, 0);
    Last = Min(Inst->KSkelLastBone, Inst->KSkelJoints.Num() - 1);
    for (INT i = First; i <= Last; i++)
    {
        if (McdModel* Model = Inst->KSkelModels[i])
        {
            KDestroyRagdollModel(Model, Level);
            Inst->KSkelModels[i] = nullptr;
            KTermGameKarma();
        }
    }
    Inst->KSkelJoints.Empty();
    Inst->KSkelModels.Empty();
    Inst->KSkelLastBone = -1;
    Inst->KSkelFirstBone = -1;
    Inst->Unknown178 = 0;
    // added back even when it was not taken out above
    if (Actor->bCollideActors && Level && Level->Hash)
        Level->Hash->AddActor(Actor);
    if (Actor->XLevel)
        Actor->XLevel->Ragdolls.RemoveItem(Actor);
    if (Actor->bCollideActors)
        Actor->XLevel->Unknown1148.RemoveItem(Actor);
}

namespace
{
    // 0x0007d5aa. name invented. logs what kind of constraint was left in the world.
    void KLogConstraintType(MdtConstraint* Constraint, void* Context)
    {
        const TCHAR* Type;
        if (MdtConstraintDCastHinge(Constraint))
            Type = TEXT("(Karma:) Hinge");
        else if (MdtConstraintDCastSkeletal(Constraint))
            Type = TEXT("(Karma:) Skeletal");
        else if (MdtConstraintDCastContactGroup(Constraint))
            Type = TEXT("(Karma:) Contact Group");
        else if (MdtConstraintDCastBSJoint(Constraint))
            Type = TEXT("(Karma:) Ball and Socket");
        else
            Type = TEXT("(Karma:) Other Constraint");
        GLog->Log(Type);
    }
}

// 0x0009085e. CT's name (from its log lines). undoes KInitLevelKarma. the bodies left are all reported as the first one.
void KTermLevelKarma(ULevel* Level)
{
    if (!KGData || !Level->KarmaWorld || !Level->KarmaBridge)
        return;
    GLog->Log(TEXT("(Karma): Terminating Karma for Level."));
    for (INT i = 0; i < Level->Actors.Num(); i++)
        if (Level->Actors[i])
            KTermActorKarma(Level->Actors[i]);
    if (McdModel* Model = Level->KarmaLevelModel)
    {
        KCloseModelPairs(Model, Level);
        McdGeometry* Geometry = McdModelGetGeometry(Model);
        FLOAT* TM = McdModelGetTransformPtr(Model);
        KModelData* Data = static_cast<KModelData*>(McdModelGetUserData(Model));
        Data->~KModelData();
        KMemDestroy(Data);
        McdModelDestroy(Model);
        KGData->Unknown15034--;
        Level->KarmaLevelModel = nullptr;
        McdGeometryDestroy(Geometry);
        KGData->Unknown15038--;
        MeMemory.DestroyAligned(TM);
    }
    if (Level->KarmaBridge)
    {
        MstBridgeDestroy(Level->KarmaBridge);
        Level->KarmaBridge = nullptr;
    }
    if (MdtWorld* World = Level->KarmaWorld)
    {
        const INT Bodies = MdtWorldGetTotalBodies(World);
        MdtWorldGetEnabledBodies(World);
        if (Bodies)
        {
            for (INT i = 0; i < Bodies; i++)
            {
                MdtBody* Body = MdtWorldGetFirstBody(World);
                if (Body)
                    if (AActor* Actor = KBodyGetActor(Body))
                        GLog->Logf(TEXT("(Karma:) KTermLevelKarma: Body %d owed by %s"), i, Actor->GetName());
            }
            GLog->Logf(TEXT("(Karma:) KTermLevelKarma: %d Bodies left in MdtWorld."), Bodies);
        }
        const INT Constraints = MdtWorldGetTotalConstraints(World);
        MdtWorldGetEnabledConstraints(World);
        if (Constraints)
        {
            GLog->Logf(TEXT("(Karma:) KTermLevelKarma: %d Constraints left in MdtWorld."), Constraints);
            MdtWorldForAllConstraints(World, KLogConstraintType, nullptr);
        }
        MdtWorldDestroy(World);
        Level->KarmaWorld = nullptr;
    }
    if (Level->KarmaFactory)
    {
        appFree(Level->KarmaFactory);
        Level->KarmaFactory = nullptr;
    }
    KTermGameKarma();
    GLog->Log(TEXT("(Karma): Level Karma Terminated."));
}

// 0x00089095. name invented. adds the point unless one within 0.01 is already there.
static void KAddUniqueVertex(TArray<FVector>& Vertices, const FVector& Point)
{
    for (INT i = 0; i < Vertices.Num(); i++)
    {
        if ((Point - Vertices[i]).SizeSquared() < 0.0001f)
            return;
    }
    Vertices.AddItem(Point);
}

// 0x0008afd1. name invented. one convex element bounded by every plane on the stack: each plane's huge quad is
// clipped by all the others, the corners are snapped to nearby model points and scaled to karma units.
static void KAddLeafHull(FKAggregateGeom* Geom, const TArray<FPlane>& Planes, UModel* Model, const FVector& Prepivot)
{
    const INT ElemIndex = Geom->ConvexElems.AddZeroed();
    FKConvexElem& Elem = Geom->ConvexElems[ElemIndex];
    Elem.Unknown48 = Planes;
    Elem.TM = FMatrix::Identity;
    for (INT i = 0; i < Planes.Num(); i++)
    {
        FPoly Poly;
        Poly.Normal = Planes[i];
        Poly.Vertices.Set(4);
        FVector Axis1, Axis2;
        Poly.Normal.FindBestAxisVectors(Axis1, Axis2);
        const FVector Base = Planes[i] * Planes[i].W;
        Poly.Vertices[0] = Base + Axis1 * 262144.f + Axis2 * 262144.f;
        Poly.Vertices[1] = Base - Axis1 * 262144.f + Axis2 * 262144.f;
        Poly.Vertices[2] = Base - Axis1 * 262144.f - Axis2 * 262144.f;
        Poly.Vertices[3] = Base + Axis1 * 262144.f - Axis2 * 262144.f;
        for (INT j = 0; j < Planes.Num(); j++)
        {
            if (i == j)
                continue;
            if (!Poly.Split(-Planes[j], Planes[j] * Planes[j].W))
            {
                Poly.Vertices.Empty();
                break;
            }
        }
        for (INT k = 0; k < Poly.Vertices.Num(); k++)
        {
            const FVector& Vertex = Poly.Vertices[k];
            // the closest model point, used when within 0.1
            INT Best = INDEX_NONE;
            FLOAT BestDistSquared = FLT_MAX;
            for (INT v = 0; v < Model->Verts.Num(); v++)
            {
                const INT pVertex = Model->Verts[v].pVertex;
                if (pVertex >= 0 && pVertex < Model->Points.Num())
                {
                    const FLOAT DistSquared = (Vertex - Model->Points[pVertex]).SizeSquared();
                    if (DistSquared < BestDistSquared)
                    {
                        Best = v;
                        BestDistSquared = DistSquared;
                    }
                }
            }
            FVector Point;
            if (Best != INDEX_NONE && BestDistSquared < 0.01f)
                Point = (Model->Points[Model->Verts[Best].pVertex] - Prepivot) * 0.02f;
            else
                Point = (Vertex - Prepivot) * 0.02f;
            KAddUniqueVertex(Elem.VertexData, Point);
        }
    }
    // keep it only when it has volume: four points, not on one line, not on one plane
    if (Elem.VertexData.Num() >= 4)
    {
        const TArray<FVector>& V = Elem.VertexData;
        const FVector Dir1 = (V[1] - V[0]).SafeNormal();
        FVector Dir2(0.f, 0.f, 0.f);
        UBOOL bFound = 0;
        for (INT i = 2; i < V.Num() && !bFound; i++)
        {
            Dir2 = (V[i] - V[0]).SafeNormal();
            if ((Dir2 | Dir1) < 0.99f)
                bFound = 1;
        }
        if (bFound)
        {
            const FVector PlaneNormal = (Dir1 ^ Dir2).SafeNormal();
            // only points in front of the plane count
            for (INT i = 2; i < V.Num(); i++)
            {
                if ((V[i] | PlaneNormal) - (V[0] | PlaneNormal) > 0.01f)
                    return;
            }
        }
    }
    Geom->ConvexElems.Remove(ElemIndex);
}

// 0x0008b90e. name invented. walks the bsp keeping a stack of the planes passed, adding a hull at each solid leaf.
static void KModelToHullsNode(FKAggregateGeom* Geom, UModel* Model, INT iNode, UBOOL Outside, TArray<FPlane>& Planes, const FVector& Prepivot)
{
    const FBspNode& Node = Model->Nodes[iNode];
    if (Node.iChild[0] != INDEX_NONE)
    {
        Planes.AddItem(Node.Plane);
        KModelToHullsNode(Geom, Model, Node.iChild[0], Node.ChildOutside(0, Outside), Planes, Prepivot);
        Planes.Remove(Planes.Num() - 1);
    }
    else if (!Node.ChildOutside(0, Outside))
    {
        Planes.AddItem(Node.Plane);
        KAddLeafHull(Geom, Planes, Model, Prepivot);
        Planes.Remove(Planes.Num() - 1);
    }
    const FPlane Flipped(-Node.Plane, 0.f - Node.Plane.W);
    if (Node.iChild[1] != INDEX_NONE)
    {
        Planes.AddItem(Flipped);
        KModelToHullsNode(Geom, Model, Node.iChild[1], Node.ChildOutside(1, Outside), Planes, Prepivot);
        Planes.Remove(Planes.Num() - 1);
    }
    else if (!Node.ChildOutside(1, Outside))
    {
        Planes.AddItem(Flipped);
        KAddLeafHull(Geom, Planes, Model, Prepivot);
        Planes.Remove(Planes.Num() - 1);
    }
}

// 0x0008bb57. CT's name. the convex hulls of a brush's solid leaves, for blocking volumes.
void KModelToHulls(FKAggregateGeom* Geom, UModel* Model, const FVector& Prepivot)
{
    Geom->ConvexElems.Empty();
    TArray<FPlane> Planes;
    KModelToHullsNode(Geom, Model, 0, Model->RootOutside, Planes, Prepivot);
}

// 0x0007f2f4. name invented.
inline UBOOL KIsUniformScale(const FVector& Scale)
{
    return Abs(Scale.X - Scale.Y) < 0.0001f && Abs(Scale.Y - Scale.Z) < 0.0001f;
}

// 0x00085b4a. CT's name. one aggregate geometry of every element, scaled; primitives only when the scale is uniform.
McdGeometry* KAggregateGeomInstance(FKAggregateGeom* Geom, const FVector& Scale3D, MeAssetFactory* Factory, const TCHAR* Name)
{
    if (KGData)
        KGData->UseMemStat2 = 1;
    const UBOOL bUniform = KIsUniformScale(Scale3D);
    const INT Count = bUniform ? KAggregateGeomCount(*Geom) : Geom->ConvexElems.Num();
    if (!Count)
    {
        if (!bUniform && KAggregateGeomCount(*Geom) > 0)
            GLog->Logf(TEXT("(Karma:) (%s) Cannot 3D-Scale Karma primitives (sphere, box, cylinder)."), Name);
        else
            GLog->Logf(TEXT("(Karma:) (%s) No geometries in FKAggregateGeom."), Name);
        if (KGData)
            KGData->UseMemStat2 = 0;
        return nullptr;
    }

    McdAggregate* Aggregate = McdAggregateCreate(Factory->Framework, Count);
    if (KGData)
        KGData->Unknown15038++;
    // each element's transform with its position scaled
    auto AddElement = [&](McdGeometry* Element, const FMatrix& ElemTM)
    {
        if (KGData)
            KGData->Unknown15038++;
        FMatrix TM = ElemTM;
        TM.M[3][0] *= Scale3D.X;
        TM.M[3][1] *= Scale3D.Y;
        TM.M[3][2] *= Scale3D.Z;
        McdAggregateAddElement(Aggregate, Element, &TM.M[0][0]);
    };
    if (bUniform)
    {
        for (INT i = 0; i < Geom->SphereElems.Num(); i++)
        {
            const FKSphereElem& E = Geom->SphereElems[i];
            AddElement(&McdSphereCreate(Factory->Framework, E.Radius * Scale3D.X)->Base, E.TM);
        }
        for (INT i = 0; i < Geom->BoxElems.Num(); i++)
        {
            const FKBoxElem& E = Geom->BoxElems[i];
            AddElement(&McdBoxCreate(Factory->Framework, E.X * Scale3D.X, E.Y * Scale3D.X, E.Z * Scale3D.X)->Base, E.TM);
        }
        for (INT i = 0; i < Geom->CylinderElems.Num(); i++)
        {
            const FKCylinderElem& E = Geom->CylinderElems[i];
            AddElement(&McdCylinderCreate(Factory->Framework, E.Radius * Scale3D.X, E.Height * Scale3D.X)->Base, E.TM);
        }
        for (INT i = 0; i < Geom->SphylElems.Num(); i++)
        {
            const FKSphylElem& E = Geom->SphylElems[i];
            AddElement(&McdSphylCreate(Factory->Framework, E.Radius * Scale3D.X, E.Length * Scale3D.X)->Base, E.TM);
        }
    }
    for (INT i = 0; i < Geom->ConvexElems.Num(); i++)
    {
        const FKConvexElem& E = Geom->ConvexElems[i];
        FLOAT* Vertices = static_cast<FLOAT*>(MeMemory.CreateAligned(E.VertexData.Num() * 3 * sizeof(FLOAT), 0x10));
        for (INT j = 0; j < E.VertexData.Num(); j++)
        {
            const FVector V = E.VertexData[j];
            Vertices[j * 3 + 0] = Scale3D.X * V.X;
            Vertices[j * 3 + 1] = Scale3D.Y * V.Y;
            Vertices[j * 3 + 2] = Scale3D.Z * V.Z;
        }
        McdGeometry* Hull = McdConvexMeshCreateHull(Factory->Framework, Vertices, E.VertexData.Num(), 0.f);
        if (!Hull)
        {
            GLog->Logf(TEXT("(Karma:) (%s) Could not create Convex geometry. Memory Leak detected."), Name);
        }
        else
        {
            FLOAT Center[3], Radius;
            McdGeometryGetBSphere(Hull, Center, &Radius);
            if (Radius > 640.f)
            {
                GLog->Logf(TEXT("(Karma:) (%s) Bad convex hull geometry"), Name);
                McdGeometryDestroy(Hull);
            }
            else
            {
                AddElement(Hull, E.TM);
            }
        }
        MeMemory.DestroyAligned(Vertices);
    }

    McdGeometry* Result = &Aggregate->Base;
    if (McdAggregateGetElementCount(Aggregate) <= 0)
    {
        McdGeometryDestroy(Result);
        if (KGData)
            KGData->Unknown15038--;
        Result = nullptr;
    }
    if (KGData)
        KGData->UseMemStat2 = 0;
    return Result;
}

// 0x000860ae. name invented. works out the props' inertia and centre of mass from their shapes, in a framework of its
// own.
void KUpdateMassProps(UKMeshProps* Props, const TCHAR* Name)
{
    const INT Count = KAggregateGeomCount(Props->AggGeom);
    if (Count + 1 == 1)
        return;
    McdFramework* Framework = McdInit(0, 1, Count + 1, 1.f);
    MeAssetFactory* Factory = MeAssetFactoryCreate(Framework);
    McdPrimitivesRegisterTypes(Framework);
    McdPrimitivesRegisterInteractions(Framework);
    McdAggregateRegisterType(Framework);
    McdAggregateRegisterInteractions(Framework);
    McdConvexMeshRegisterType(Framework);
    McdConvexMeshRegisterInteractions(Framework);
    McdConvexMeshConvexMeshRegisterInteraction(Framework);
    McdNullRegisterType(Framework);
    if (!Name)
        Name = TEXT("UpdateMeshProps");
    McdGeometry* Geometry = KAggregateGeomInstance(&Props->AggGeom, FVector(1.f, 1.f, 1.f), Factory, Name);
    FMatrix TM;
    FLOAT Inertia[9];
    FLOAT Mass;
    // the xbox does not check for a failed geometry
    McdGeometryGetMassProperties(Geometry, &TM.M[0][0], Inertia, &Mass);
    McdGMDestroyGeometry(Factory, Geometry);
    MeAssetFactoryDestroy(Factory);
    McdTerm(Framework);
    Props->InertiaTensor[0] = Inertia[0];
    Props->InertiaTensor[1] = Inertia[1];
    Props->InertiaTensor[2] = Inertia[2];
    Props->InertiaTensor[3] = Inertia[4];
    Props->InertiaTensor[4] = Inertia[5];
    Props->InertiaTensor[5] = Inertia[8];
    Props->CenterOfMass = FVector(TM.M[3][0], TM.M[3][1], TM.M[3][2]);
}

// 0x0008bcab. name invented. the collision geometry for the actor: from its static mesh (made once per scale), its
// skeletal mesh, or the brush of a blocking volume. a pawn whose class blocks karma gets a capsule from its cylinder.
McdGeometry* KGetActorGeometry(AActor* Actor)
{
    USkeletalMesh* SkelMesh = Cast<USkeletalMesh>(Actor->Mesh);
    const FVector Scale = Actor->DrawScale3D * Actor->DrawScale;
    AActor* Default = static_cast<AActor*>(Actor->GetClass()->GetDefaultObject());
    if (SkelMesh && !SkelMesh->KarmaProps && Default->bBlockKarma && Actor->IsA(APawn::StaticClass()))
    {
        SkelMesh->KarmaProps = static_cast<UKMeshProps*>(
            UObject::StaticConstructObject(UKMeshProps::StaticClass(), SkelMesh, NAME_None, 0, nullptr, GError));
        if (UKMeshProps* Props = SkelMesh->KarmaProps)
        {
            const INT Index = Props->AggGeom.SphylElems.AddZeroed(1);
            FKSphylElem& Elem = Props->AggGeom.SphylElems[Index];
            Elem.TM = FMatrix::Identity;
            if (!Actor->bUseAltKarmaPrim)
            {
                // the capsule fills the cylinder, raised a little when it has length
                static const FLOAT CapsuleScale = 0.018f;
                const FLOAT Radius = Min(Actor->CollisionRadius, Actor->CollisionHeight);
                Elem.Length = (Actor->CollisionHeight * 2.f - Radius * 2.f) * CapsuleScale;
                if (Elem.Length > 0.f)
                {
                    Elem.TM.M[3][2] = Elem.Length * 0.2f;
                    Elem.Length *= 0.8f;
                }
                Elem.Radius = CapsuleScale * Radius;
            }
            else
            {
                Elem.Radius = Actor->CollisionRadius * 0.02f;
                Elem.Length = Actor->CollisionHeight * 0.04f - Elem.Radius;
                if (Elem.Length < 0.f)
                {
                    // the offset keeps the negative length (pc engine 0x1058ab27)
                    Elem.TM.M[3][2] = Elem.Length;
                    Elem.Length = 0.f;
                }
                else
                {
                    Elem.TM.M[3][2] = Elem.Radius * -0.5f;
                }
            }
            KUpdateMassProps(Props, SkelMesh->GetName());
        }
    }

    UStaticMesh* StaticMesh = Actor->StaticMesh;
    if (StaticMesh && StaticMesh->KarmaProps && StaticMesh->UseSimpleKarmaCollision)
    {
        if (!KAggregateGeomCount(StaticMesh->KarmaProps->AggGeom))
        {
            GLog->Logf(TEXT("(Karma): StaticMesh (%s) with empty Karma KAggregateGeometry."), StaticMesh->GetFullName());
            return nullptr;
        }
        // the last cached geometry made at this scale
        McdGeometry* Found = nullptr;
        for (INT i = 0; i < StaticMesh->KarmaScales.Num(); i++)
        {
            const FVector& Cached = StaticMesh->KarmaScales[i];
            if (Abs(Cached.X - Scale.X) < 0.0001f && Abs(Cached.Y - Scale.Y) < 0.0001f && Abs(Cached.Z - Scale.Z) < 0.0001f)
                Found = StaticMesh->KarmaGeometries[i];
        }
        if (Found)
            return Found;
        McdGeometry* Geometry = KAggregateGeomInstance(&StaticMesh->KarmaProps->AggGeom, Scale, KGData->AssetFactory, StaticMesh->GetFullName());
        if (!Geometry)
            return nullptr;
        StaticMesh->KarmaScales.AddItem(Scale);
        StaticMesh->KarmaGeometries.AddItem(Geometry);
        McdGeometryIncrementReferenceCount(Geometry);
        return Geometry;
    }

    if (SkelMesh && SkelMesh->KarmaProps)
    {
        if (!KIsUniformScale(Scale))
        {
            GLog->Logf(TEXT("(Karma): Actor (%s) with non uniform scale factor cannot use skeletal mesh karma collision."), Actor->GetFullName());
            return nullptr;
        }
        if (!KAggregateGeomCount(SkelMesh->KarmaProps->AggGeom))
        {
            GLog->Logf(TEXT("(Karma): SkeletalMesh (%s) with empty Karma KAggregateGeometry."), SkelMesh->GetFullName());
            return nullptr;
        }
        return KAggregateGeomInstance(&SkelMesh->KarmaProps->AggGeom, Scale, KGData->AssetFactory, SkelMesh->GetName());
    }

    if (Actor->IsA(APawn::StaticClass()) || !Actor->IsA(ABlockingVolume::StaticClass()) || !Actor->Brush)
        return nullptr;
    FKAggregateGeom Hulls;
    KModelToHulls(&Hulls, Actor->Brush, Actor->PrePivot);
    if (!Hulls.ConvexElems.Num())
    {
        GLog->Logf(TEXT("(Karma): Could not create Karma collision from blocking volume: %s"), Actor->GetFullName());
        return nullptr;
    }
    // the brush is already at the actor's scale
    return KAggregateGeomInstance(&Hulls, FVector(1.f, 1.f, 1.f), KGData->AssetFactory, Actor->GetFullName());
}

// 0x0008c235. name invented. gives the actor a karma collision model at its location: its own geometry, or the null
// geometry when bNullGeometry.
void KInitActorCollision(AActor* Actor, UBOOL bNullGeometry)
{
    if (!KGData || Actor->bDeleteMe || !KGData->Framework || !Actor->XLevel || Actor->getKModel())
        return;
    McdGeometry* Geometry = bNullGeometry ? KGData->AssetFactory->NullGeometry : KGetActorGeometry(Actor);
    if (!Geometry)
        return;
    McdModel* Model = McdModelCreate(Geometry);
    KGData->Unknown15034++;
    FLOAT* TM = static_cast<FLOAT*>(MeMemory.CreateAligned(16 * sizeof(FLOAT), 0x10));
    KU2METransform(TM, Actor->Location, Actor->Rotation);
    McdModelSetTransformPtr(Model, TM);
    if (static_cast<BYTE>(Geometry->TypeId))
        McdModelUpdate(Model);
    KModelData* Data = new(KMemCreate(sizeof(KModelData))) KModelData;
    Data->Actor = Actor;
    McdModelSetUserData(Model, Data);
    Actor->KParams->KarmaData = Model;
}

// 0x000848c4. hands the params to the body: the inertia and centre of mass of RBFull params, the mass, damping and the
// joint that keeps the body upright.
void UKarmaParams::PostEditChange()
{
    UObject::PostEditChange();
    if (!KarmaData)
        return;
    MdtBody* Body = McdModelGetBody(KarmaData);
    if (!Body)
        return;
    if (UKarmaParamsRBFull* Full = Cast<UKarmaParamsRBFull>(this))
    {
        const FLOAT SX = KScale3D.X * KScale, SY = KScale3D.Y * KScale, SZ = KScale3D.Z * KScale;
        const FLOAT* I = Full->KInertiaTensor;
        FLOAT Inertia[9];
        Inertia[0] = I[0] * KMass * SZ * SY;
        Inertia[1] = Inertia[3] = I[1] * KMass * SX * SY;
        Inertia[2] = Inertia[6] = I[2] * KMass * SX * SZ;
        Inertia[4] = I[3] * KMass * SX * SZ;
        Inertia[5] = Inertia[7] = I[4] * KMass * SZ * SY;
        Inertia[8] = I[5] * KMass * SX * SY;
        const FVector Com(Full->KCOMOffset.X * SX, Full->KCOMOffset.Y * SY, Full->KCOMOffset.Z * SZ);
        if (!MeDictFirst(&Body->Constraints))
            MdtBodySetCenterOfMassRelativePosition(Body, &Com.X);
        MdtBodySetInertiaTensorEngine(Body, Inertia);
    }
    MdtBodySetMass(Body, KMass);
    if (bKNonSphericalInertia)
        MdtBodySetFlag4(Body);
    else
        MdtBodyClearFlag4(Body);
    MdtBodySetAngularVelocityDamping(Body, KAngularDamping);
    MdtBodySetLinearVelocityDamping(Body, KLinearDamping);

    if (!bKStayUpright)
    {
        if (KAng3)
        {
            MdtConstraintDisable(KAng3);
            MdtConstraintDestroy(KAng3);
            KAng3 = nullptr;
        }
        return;
    }
    MdtAngular3* Upright = reinterpret_cast<MdtAngular3*>(KAng3);
    if (!Upright)
    {
        Upright = MdtAngular3Create(MdtBodyGetWorld(Body));
        MdtConstraintSetBodies(&Upright->Base, Body, nullptr);
        MdtConstraintBodySetAxesRel(&Upright->Base, 0, 0.f, 0.f, 1.f, 1.f, 0.f, 0.f);
        MdtConstraintBodySetAxesRel(&Upright->Base, 1, 0.f, 0.f, 1.f, 1.f, 0.f, 0.f);
        MdtConstraintEnable(&Upright->Base);
        KAng3 = &Upright->Base;
    }
    if (MdtAngular3RotationIsEnabled(Upright) && !bKAllowRotate)
        MdtAngular3EnableRotation(Upright, 0);
    else if (!MdtAngular3RotationIsEnabled(Upright) && bKAllowRotate)
        MdtAngular3EnableRotation(Upright, 1);
    MdtAngular3SetStiffness(Upright, StayUprightStiffness);
    MdtAngular3SetDamping(Upright, StayUprightDamping);
}

// 0x00090c0f. CT's name (from its log lines). gives a PHYS_Karma actor's collision model a body, with the mass
// properties of its mesh at the actor's scale and the starting velocities of its params.
void KInitActorDynamics(AActor* Actor)
{
    if (!KGData || Actor->bDeleteMe || !KGData->Framework || !Actor->XLevel)
        return;
    if (Actor->bStatic)
        GLog->Logf(TEXT("(Karma): KInitActorDynamics: bStatic is true."));
    if (!Actor->KParams)
    {
        GLog->Logf(TEXT("(Karma): KInitActorDynamics: No KParams."));
        return;
    }
    McdModel* Model = Actor->getKModel();
    if (!Model)
    {
        GLog->Logf(TEXT("(Karma): KInitActorDynamics: No Model."));
        return;
    }
    if (McdModelGetBody(Model))
        return;
    // PHYS_Karma
    if (Actor->Physics != 13)
    {
        GLog->Logf(TEXT("(Karma): KInitActorDynamics: Not in a Karma PHYS mode."));
        return;
    }
    UKarmaParams* KParams = Cast<UKarmaParams>(Actor->KParams);
    if (!KParams)
    {
        GLog->Logf(TEXT("(Karma): KInitActorDynamics: No KarmaParams."));
        return;
    }
    MdtWorld* World = Actor->XLevel->KarmaWorld;
    if (!World)
    {
        GLog->Logf(TEXT("(Karma): KInitActorDynamics: No Karma World"));
        return;
    }
    UKMeshProps* Props = Actor->StaticMesh ? Actor->StaticMesh->KarmaProps : nullptr;
    if (!Props)
    {
        if (USkeletalMesh* SkelMesh = Cast<USkeletalMesh>(Actor->Mesh))
            Props = SkelMesh->KarmaProps;
        if (!Props && !KParams->IsA(UKarmaParamsRBFull::StaticClass()))
        {
            GLog->Logf(TEXT("(Karma): KInitActorDynamics: (%s) No StaticMesh or KarmaParamsRBFull"), Actor->GetName());
            KTermActorKarma(Actor);
            Actor->setPhysics(0, nullptr, FVector(0.f, 0.f, 1.f));
            return;
        }
    }

    // the body takes over the transform the model had
    FLOAT* OldTM = McdModelGetTransformPtr(Model);
    MdtBody* Body = MdtBodyCreate(World);
    FMatrix TM;
    KU2METransform(&TM.M[0][0], Actor->Location, Actor->Rotation);
    MdtBodySetTransform(Body, &TM.M[0][0]);
    McdModelSetBody(Model, Body);
    KParams->KScale = Actor->DrawScale;
    KParams->KScale3D = Actor->DrawScale3D;
    if (Props)
    {
        const FLOAT SX = KParams->KScale * KParams->KScale3D.X;
        const FLOAT SY = KParams->KScale3D.Y * KParams->KScale;
        const FLOAT SZ = KParams->KScale3D.Z * KParams->KScale;
        const FLOAT* I = Props->InertiaTensor;
        const FLOAT Mass = KParams->KMass;
        // the scales in the pc's order, not that of UKarmaParams::PostEditChange (engine 0x1058f3c0)
        FLOAT Inertia[9];
        Inertia[0] = I[0] * Mass * SY * SZ;
        Inertia[1] = Inertia[3] = I[1] * Mass * SY * SX;
        Inertia[2] = Inertia[6] = I[2] * Mass * SZ * SX;
        Inertia[4] = I[3] * Mass * SZ * SX;
        Inertia[5] = Inertia[7] = I[4] * Mass * SY * SZ;
        Inertia[8] = I[5] * Mass * SY * SX;
        MdtBodySetInertiaTensorEngine(Body, Inertia);
        MdtBodySetMass(Body, Mass);
        const FVector Com(Props->CenterOfMass.X * SX, Props->CenterOfMass.Y * SY, Props->CenterOfMass.Z * SZ);
        if (!MeDictFirst(&Body->Constraints))
            MdtBodySetCenterOfMassRelativePosition(Body, &Com.X);
    }
    KParams->PostEditChange();
    MeMemory.DestroyAligned(OldTM);
    if (KParams->KStartEnabled)
        MdtBodyEnable(Body);
    else
        MdtBodyDisable(Body);

    // the start velocities are in the actor's frame; the angular one is scaled like a distance too
    const FMatrix Rot = FRotationTranslationMatrix(Actor->Rotation, FVector(0.f, 0.f, 0.f));
    // the sums' terms in the pc's order, which differs between the two (engine 0x1058f560, 0x1058f630)
    const FVector& L = KParams->KStartLinVel;
    const FVector& A = KParams->KStartAngVel;
    const FVector StartLin((L.Z * Rot.M[2][0] + L.Y * Rot.M[1][0] + L.X * Rot.M[0][0]) * 0.02f,
        (L.Z * Rot.M[2][1] + L.X * Rot.M[0][1] + L.Y * Rot.M[1][1]) * 0.02f,
        (L.Z * Rot.M[2][2] + L.X * Rot.M[0][2] + L.Y * Rot.M[1][2]) * 0.02f);
    const FVector StartAng((A.Z * Rot.M[2][0] + A.Y * Rot.M[1][0] + A.X * Rot.M[0][0]) * 0.02f,
        (A.Z * Rot.M[2][1] + A.Y * Rot.M[1][1] + A.X * Rot.M[0][1]) * 0.02f,
        (A.Z * Rot.M[2][2] + A.Y * Rot.M[1][2] + A.X * Rot.M[0][2]) * 0.02f);
    const FVector Vel = Actor->Velocity * 0.02f;
    MdtBodySetLinearVelocity(Body, Vel.X + StartLin.X, Vel.Y + StartLin.Y, Vel.Z + StartLin.Z);
    MdtBodySetAngularVelocity(Body, StartAng.X, StartAng.Y, StartAng.Z);
}

namespace
{
    // 0x0008c321. name invented. puts the actor's karma collision in line with bBlock: its model and level list
    // entry are made or taken away.
    void KSetBlockKarma(AActor* Actor, UBOOL bBlock)
    {
        if (Actor->IsA(AKConstraint::StaticClass()) || Actor->bDeleteMe)
            return;
        ULevel* Level = Actor->XLevel;
        // physics 14 is ragdoll, 13 is karma
        if (!bBlock)
            Level->Unknown1148.RemoveItem(Actor);
        else if (Actor->bCollideActors && (Actor->Physics == 14 || Actor->Physics == 13))
            KSetActorListed(Actor, 1);
        if (Actor->Physics == 14)
        {
            if (!bBlock)
                KCloseActorPairs(Actor);
            return;
        }
        McdModel* Model = Actor->getKModel();
        if (!Model)
        {
            if (bBlock)
                KInitActorCollision(Actor, 0);
            return;
        }
        if (!McdModelGetBody(Model) && !bBlock)
        {
            KTermActorCollision(Actor);
            return;
        }
        McdGeometry* Geometry = McdModelGetGeometry(Model);
        if (!static_cast<BYTE>(Geometry->TypeId))
        {
            // a body with null geometry gets the actor's real collision
            if (bBlock)
            {
                if (McdGeometry* Real = KGetActorGeometry(Actor))
                    McdModelSetGeometry(Model, Real);
            }
            return;
        }
        if (bBlock)
            return;
        // a body that stops blocking keeps moving with null geometry
        KCloseModelPairs(Model, Level);
        McdModelSetGeometry(Model, KGData->AssetFactory->NullGeometry);
        Model->Instance.Child = nullptr;
        KGMDestroyGeometry(KGData->AssetFactory, Geometry);
    }

    // 0x00083151. name invented. Unknown180 becomes the box around the ragdoll's parts, in unreal units.
    void KUpdateRagdollBox(USkeletalMeshInstance* Inst)
    {
        Inst->Unknown180.Min = FVector(0.f, 0.f, 0.f);
        Inst->Unknown180.Max = FVector(0.f, 0.f, 0.f);
        Inst->Unknown180.IsValid = 0;
        const INT First = Max(Inst->KSkelFirstBone, 0);
        const INT Last = Min(Inst->KSkelLastBone, Inst->KSkelJoints.Num() - 1);
        for (INT i = First; i <= Last; i++)
        {
            McdModel* Model = Inst->KSkelModels[i];
            if (!Model || !static_cast<BYTE>(McdModelGetGeometry(Model)->TypeId))
                continue;
            McdModelUpdate(Model);
            FVector Min, Max;
            McdModelGetAABB(Model, &Min.X, &Max.X);
            Inst->Unknown180 += Min * K_ME2UScale;
            Inst->Unknown180 += Max * K_ME2UScale;
        }
    }

}

// 0x0008326e. name invented. poses the bones, and the first time puts each part's body on its bone.
void KPlaceRagdollBodies(USkeletalMeshInstance* Inst)
{
    INT LODRequest;
    Inst->GetFrame(Inst->GetActor(), nullptr, nullptr, 0, LODRequest, 2);
    if (Inst->Unknown179)
        return;
    const INT First = Max(Inst->KSkelFirstBone, 0);
    const INT Last = Min(Inst->KSkelLastBone, Inst->KSkelJoints.Num() - 1);
    for (INT i = First; i <= Last; i++)
    {
        if (!Inst->KSkelModels[i])
            continue;
        MdtBody* Body = McdModelGetBody(Inst->KSkelModels[i]);
        if (!Body)
            continue;
        FMatrix TM = Inst->GetBoneCoords(i, 0);
        TM.M[3][0] *= 1.f / K_ME2UScale;
        TM.M[3][1] *= 1.f / K_ME2UScale;
        TM.M[3][2] *= 1.f / K_ME2UScale;
        TM.M[3][3] = 1.f;
        MdtBodySetTransform(Body, &TM.M[0][0]);
    }
    KUpdateRagdollBox(Inst);
    Inst->Unknown179 = 1;
}

namespace
{

    // 0x00083384. name invented. starts each part of a started ragdoll moving.
    void KSetRagdollVelocity(USkeletalMeshInstance* Inst, const FVector& LinVel, const FVector& AngVel)
    {
        // PHYS_KarmaRagDoll
        if (Inst->GetActor()->Physics != 14 || !Inst->Unknown178)
            return;
        // unreal angle units to radians
        const FVector Lin = LinVel * (1.f / K_ME2UScale);
        const FVector Ang = AngVel * K_U2Rad;
        const INT First = Max(Inst->KSkelFirstBone, 0);
        const INT Last = Min(Inst->KSkelLastBone, Inst->KSkelJoints.Num() - 1);
        for (INT i = First; i <= Last; i++)
        {
            if (!Inst->KSkelModels[i])
                continue;
            if (MdtBody* Body = McdModelGetBody(Inst->KSkelModels[i]))
            {
                MdtBodySetLinearVelocity(Body, Lin.X, Lin.Y, Lin.Z);
                MdtBodySetAngularVelocity(Body, Ang.X, Ang.Y, Ang.Z);
            }
        }
    }

    // 0x0008ce3c. name invented. turns the actor's skeleton into a ragdoll: makes its parts, puts them on the bones
    // and starts them moving, then applies the shot that killed it.
    void KStartRagdoll(USkeletalMeshInstance* Inst)
    {
        Inst->Unknown17A = 0;
        if (Inst->Unknown178)
            return;
        KInitSkeletonKarma(Inst);
        AActor* Actor = Inst->GetActor();
        Actor->SetCollision(0, 0, 0);
        KPlaceRagdollBodies(Inst);
        // not checked for null
        UKarmaParamsSkel* KParams = Cast<UKarmaParamsSkel>(Actor->KParams);
        KParams->KLastVel = FLT_MAX;
        if (KParams->KStartEnabled)
        {
            const INT First = Max(Inst->KSkelFirstBone, 0);
            const INT Last = Min(Inst->KSkelLastBone, Inst->KSkelJoints.Num() - 1);
            for (INT i = First; i <= Last; i++)
            {
                if (!Inst->KSkelModels[i])
                    continue;
                if (MdtBody* Body = McdModelGetBody(Inst->KSkelModels[i]))
                    MdtBodyEnable(Body);
            }
        }
        Actor->SetCollision(1, 0, 0);
        Actor->bCollideWorld = 0;
        Actor->bProjTarget = 1;
        KSetBlockKarma(Actor, Actor->bBlockKarma);
        Actor->XLevel->Ragdolls.AddItem(Actor);
        KParams->KTriList = nullptr;
        KParams->KTriList = static_cast<KarmaTriListData*>(KMemCreate(sizeof(KarmaTriListData)));
        KarmaTriListDataInit(KParams->KTriList);
        Inst->Unknown178 = 1;
        KSetRagdollVelocity(Inst, KParams->KStartLinVel, KParams->KStartAngVel);

        if (KParams->KShotStrength > 0.f)
        {
            FCheckResult Hit;
            UBOOL bMissed;
            if (KParams->bKApplyToRoot)
            {
                Hit.Item = Inst->KSkelFirstBone;
                bMissed = 0;
            }
            else
            {
                bMissed = Inst->LineCheck(Hit, Actor, KParams->KShotEnd, KParams->KShotStart, FVector(0.f, 0.f, 0.f), 0, 0);
            }
            if (!bMissed && Hit.Item != INDEX_NONE)
            {
                if (MdtBody* Body = McdModelGetBody(Inst->KSkelModels[Hit.Item]))
                {
                    FVector Dir = KParams->KShotEnd - KParams->KShotStart;
                    const FLOAT SizeSquared = Dir.Z * Dir.Z + Dir.Y * Dir.Y + Dir.X * Dir.X;
                    if (SizeSquared != 0.f)
                        Dir = Dir * appInvSqrtEst(SizeSquared);
                    const FVector Impulse = Dir * KParams->KShotStrength * (1.f / K_ME2UScale);
                    MdtBodyAddImpulse(Body, Impulse.X, Impulse.Y, Impulse.Z);
                    MdtBodyEnable(Body);
                }
            }
        }
        KParams->KShotStrength = 0.f;
        Inst->Unknown1BC = 0.f;
        if (KParams->bKDoConvulsions)
            Inst->Unknown1C8 = KParams->KConvulseSpacing.GetRand() + Inst->Unknown1BC + 1.f;
    }

    // 0x000838a8. name invented. scales every ragdoll joint's limits by Scale and gives them this stiffness.
    void KScaleRagdollLimits(USkeletalMeshInstance* Inst, FLOAT Scale, FLOAT Stiffness)
    {
        for (INT i = 0; i < Inst->KSkelJoints.Num(); i++)
        {
            MdtConstraint* Joint = Inst->KSkelJoints[i];
            if (!Joint)
                continue;
            MdtHinge* Hinge = MdtConstraintDCastHinge(Joint);
            MdtSkeletal* Skeletal = MdtConstraintDCastSkeletal(Joint);
            if (Hinge)
            {
                MdtLimit* Limit = MdtHingeGetLimit(Hinge);
                MdtSingleLimitSetStop(MdtLimitGetUpperLimit(Limit), MdtSingleLimitGetStop(MdtLimitGetUpperLimit(Limit)) * Scale);
                MdtSingleLimitSetStiffness(MdtLimitGetUpperLimit(Limit), Stiffness);
                MdtSingleLimitSetStop(MdtLimitGetLowerLimit(Limit), MdtSingleLimitGetStop(MdtLimitGetLowerLimit(Limit)) * Scale);
                MdtSingleLimitSetStiffness(MdtLimitGetLowerLimit(Limit), Stiffness);
            }
            else if (Skeletal)
            {
                MdtSkeletalSetConeHalfAngleX(Skeletal, MdtSkeletalGetConeHalfAngleX(Skeletal) * Scale);
                MdtSkeletalSetConeHalfAngleY(Skeletal, MdtSkeletalGetConeHalfAngleY(Skeletal) * Scale);
                MdtSkeletalSetConeStiffness(Skeletal, Stiffness);
            }
        }
    }
}

// 0x0008d209. starts the ragdoll if needed, runs its convulsions (joints halved and loosened for a tenth of a
// second, every KConvulseSpacing) and drives its bone lifters.
void AActor::physKarmaRagDoll(FLOAT DeltaTime)
{
    if (getKModel())
        KTermActorCollision(this);
    USkeletalMesh* SkelMesh = Cast<USkeletalMesh>(Mesh);
    if (!SkelMesh)
    {
        GLog->Logf(TEXT("postKarmaStep_skeletal: No skelMesh."));
        return;
    }
    USkeletalMeshInstance* Inst = static_cast<USkeletalMeshInstance*>(SkelMesh->MeshGetInstance(this));
    if (!Inst)
    {
        GLog->Logf(TEXT("postKarmaStep_skeletal: No USkeletalMeshInstance."));
        return;
    }
    if (Inst->Unknown17A)
        return;
    KStartRagdoll(Inst);
    if (!Inst->Unknown178)
        return;
    UKarmaParamsSkel* SkelParams = Cast<UKarmaParamsSkel>(KParams);
    if (!SkelParams)
    {
        GLog->Logf(TEXT("(Karma:) physKarmaRagDoll_internal: No KarmaParamsSkel."));
        return;
    }
    // pc (engine 0x1058cb34): the inlined FVector::Size
    SkelParams->KLastVel = appSqrtEst(Velocity.SizeSquared());

    Inst->Unknown1BC += DeltaTime;
    if (Inst->Unknown1BC > Inst->Unknown1C0 && Inst->Unknown1C4)
    {
        KScaleRagdollLimits(Inst, 2.f, FLT_MAX);
        Inst->Unknown1C4 = 0;
        if (SkelParams->bKDoConvulsions)
            Inst->Unknown1C8 = SkelParams->KConvulseSpacing.GetRand() + Inst->Unknown1BC;
    }
    if (SkelParams->bKDoConvulsions && !Inst->Unknown1C4 && Inst->Unknown1BC > Inst->Unknown1C8)
    {
        static FName NAME_KSkelConvulse(TEXT("KSkelConvulse"), FNAME_Intrinsic);
        ProcessEvent(FindFunctionChecked(NAME_KSkelConvulse), nullptr);
        // wakes the first part with a body
        const INT Last = Min(Inst->KSkelLastBone, Inst->KSkelJoints.Num() - 1);
        UBOOL Woken = 0;
        for (INT i = Max(Inst->KSkelFirstBone, 0); i <= Last && !Woken; i++)
        {
            if (!Inst->KSkelModels[i])
                continue;
            if (MdtBody* Body = McdModelGetBody(Inst->KSkelModels[i]))
            {
                MdtBodyEnable(Body);
                Woken = 1;
            }
        }
        KScaleRagdollLimits(Inst, 0.5f, 1000.f);
        Inst->Unknown1C0 = Inst->Unknown1BC + 0.1f;
        Inst->Unknown1C4 = 1;
    }

    if (!KGData->Unknown15024)
        return;
    for (INT i = 0; i < Inst->KBoneLifters.Num(); i++)
    {
        FKBoneLifter& Lifter = Inst->KBoneLifters[i];
        McdModel* Model = Inst->KSkelModels[Lifter.Bone];
        if (!Model)
            continue;
        MdtBody* Body = McdModelGetBody(Model);
        if (!Body)
            continue;
        Lifter.CurrentTime += DeltaTime;
        const FLOAT Lift = Lifter.LiftVel.Eval(Lifter.CurrentTime) * (1.f / K_ME2UScale);
        const FLOAT Softness = Lifter.Softness.Eval(Lifter.CurrentTime);
        MdtBodyEnable(Body);
        MdtContactGroup* Group = Lifter.LiftContact;
        if (!MdtContactGroupGetCount(Group))
            MdtContactGroupCreateContact(Group);
        MdtContact* Contact = MdtContactGroupGetFirstContact(Group);
        const FLOAT Epsilon = MdtWorldGetEpsilon(Group->Base.World);
        FLOAT Position[3];
        MdtBodyGetCenterOfMassPosition(Body, Position);
        MdtContactSetPosition(Contact, Position[0], Position[1], Position[2]);
        MdtContactSetNormal(Contact, 0.f, 0.f, 1.f);
        MdtContactSetPenetration(Contact, 0.f);
        MdtContactParams* Params = MdtContactGetParams(Contact);
        MdtContactParamsSetMaxAdhesiveForce(Params, FLT_MAX);
        MdtContactParamsSetSoftness(Params, Softness > Epsilon ? Softness : Epsilon);
        if (Lifter.LateralFriction >= 0.0001f)
        {
            MdtContactParamsSetType(Params, 2);
            MdtContactParamsSetFrictionModel(Params, 0);
            MdtContactParamsSetFrictionCoefficient(Params, FLT_MAX);
            MdtContactParamsSetFriction(Params, FLT_MAX);
            const FLOAT Slip = 1.f / Lifter.LateralFriction - 1.f;
            MdtContactParamsSetSlip(Params, Slip > Epsilon ? Slip : Epsilon);
        }
        else
            MdtContactParamsSetType(Params, 0);
        MdtContactSetVelocity(Contact, 0.f, 0.f, Lift);
    }
}

// name invented. the first two axes of a constraint's frame. pc (engine 0x10579a91, 0x105906a0): the frame is turned by
// yaw, pitch and roll in turn, each sum in double and each stage rounded.
void KGetConstraintAxes(const FRotator& Rotation, FLOAT* Pri, FLOAT* Sec)
{
    const FLOAT SY = GMath.SinTab(Rotation.Yaw), CY = GMath.CosTab(Rotation.Yaw);
    const FLOAT SP = GMath.SinTab(Rotation.Pitch), CP = GMath.CosTab(Rotation.Pitch);
    const FLOAT SR = GMath.SinTab(Rotation.Roll), CR = GMath.CosTab(Rotation.Roll);
    Pri[0] = CY * CP;
    Pri[1] = SY * CP;
    Pri[2] = SP;
    // the third axis after the pitch
    const FLOAT ZX = -SP * CY, ZY = -SP * SY;
    Sec[0] = static_cast<FLOAT>(static_cast<DOUBLE>(ZX) * -SR - static_cast<DOUBLE>(SY) * CR);
    Sec[1] = static_cast<FLOAT>(static_cast<DOUBLE>(ZY) * -SR + static_cast<DOUBLE>(CY) * CR);
    Sec[2] = CP * -SR;
}

// 0x000912a5. CT's name (from its log lines). joins the bodies of KConstraintActor1 and KConstraintActor2, or the
// first to the world, at the constraint's location.
void KInitConstraintKarma(AKConstraint* Constraint)
{
    if (!KGData || Constraint->bDeleteMe)
        return;
    ULevel* Level = Constraint->XLevel;
    MdtWorld* World = Level->KarmaWorld;
    MdtBody* Body1 = nullptr;
    MdtBody* Body2 = nullptr;
    McdModel* Model1 = nullptr;
    McdModel* Model2 = nullptr;
    // PHYS_Karma
    if (Constraint->Physics != 13)
        return;
    AActor* Actor1 = Constraint->KConstraintActor1;
    AActor* Actor2 = Constraint->KConstraintActor2;
    if (!Actor1)
    {
        if (Actor2)
            GLog->Logf(TEXT("(Karma): KInitConstraintKarma: If joint is to world, second actor must be NULL."));
        Constraint->Physics = 0;
        return;
    }
    if (Actor1->bDeleteMe || (Actor2 && Actor2->bDeleteMe))
    {
        GLog->Logf(TEXT("(Karma): KInitConstraintKarma: Creating constraint to destroyed actors."));
        Constraint->Physics = 0;
        return;
    }
    if (Constraint->getKConstraint())
    {
        GLog->Logf(TEXT("(Karma): KInitConstraintKarma: Already initiaslised."));
        return;
    }
    if (!Level->KarmaWorld)
    {
        GLog->Logf(TEXT("(Karma): KInitConstraintKarma: No MdtWorld."));
        return;
    }
    // the xbox also casts both actors' KParams to UKarmaParams here and ignores the results
    const FVector Pos = Constraint->Location * 0.02f;
    KInitActorKarma(Actor1);
    KGetConstraintBody(Actor1, Pos, Constraint->KConstraintBone1, Body1, Model1);
    if (Actor2)
    {
        KInitActorKarma(Actor2);
        KGetConstraintBody(Actor2, Pos, Constraint->KConstraintBone2, Body2, Model2);
    }
    if (!Body1)
    {
        GLog->Logf(TEXT("(Karma): KInitConstraintKarma: KConstraint with no valid bodies."));
        return;
    }
    if (Body1 == Body2)
    {
        GLog->Logf(TEXT("(Karma): KInitConstraintKarma: KConstraint with both bodies the same."));
        return;
    }

    MdtConstraint* MdtCon = nullptr;
    if (Constraint->IsA(AKBSJoint::StaticClass()))
        MdtCon = reinterpret_cast<MdtConstraint*>(MdtBSJointCreate(World));
    else if (Constraint->IsA(AKHinge::StaticClass()))
        MdtCon = reinterpret_cast<MdtConstraint*>(MdtHingeCreate(World));
    else if (Constraint->IsA(AKConeLimit::StaticClass()))
        MdtCon = reinterpret_cast<MdtConstraint*>(MdtConeLimitCreate(World));
    else if (Constraint->IsA(AKRPROJoint::StaticClass()))
        MdtCon = reinterpret_cast<MdtConstraint*>(MdtRPROJointCreate(World));
    else if (Constraint->IsA(AKAngularJoint::StaticClass()))
        MdtCon = reinterpret_cast<MdtConstraint*>(MdtAngular3Create(World));
    else if (Constraint->IsA(AKFixedPathJoint::StaticClass()))
        MdtCon = reinterpret_cast<MdtConstraint*>(MdtFixedPathCreate(World));
    if (!MdtCon)
    {
        GLog->Logf(TEXT("(Karma): KInitConstraintKarma: Could not create MdtConstraint."));
        return;
    }
    MdtConstraintSetBodies(MdtCon, Body1, Body2);

    // a forced update or a ragdoll end takes the frames from the constraint's location and rotation
    const UBOOL bRagdoll1 = Actor1->Physics == 14;
    const UBOOL bRagdoll2 = Actor2 && Actor2->Physics == 14;
    if (Constraint->bKForceFrameUpdate || bRagdoll1 || bRagdoll2)
    {
        FLOAT PriAxis[3], SecAxis[3];
        KGetConstraintAxes(Constraint->Rotation, PriAxis, SecAxis);
        const FLOAT WorldPos[3] = { Pos.X, Pos.Y, Pos.Z };
        if (Constraint->bKForceFrameUpdate || bRagdoll1)
        {
            MdtConvertPoint(nullptr, WorldPos, Body1, &Constraint->KPos1.X);
            MdtConvertVector(nullptr, PriAxis, Body1, &Constraint->KPriAxis1.X);
            MdtConvertVector(nullptr, SecAxis, Body1, &Constraint->KSecAxis1.X);
        }
        if (Constraint->bKForceFrameUpdate || bRagdoll2)
        {
            MdtConvertPoint(nullptr, WorldPos, Body2, &Constraint->KPos2.X);
            MdtConvertVector(nullptr, PriAxis, Body2, &Constraint->KPriAxis2.X);
            MdtConvertVector(nullptr, SecAxis, Body2, &Constraint->KSecAxis2.X);
        }
        Constraint->bKForceFrameUpdate = 0;
    }
    MdtConstraintBodySetPositionRel(MdtCon, 0, Constraint->KPos1.X, Constraint->KPos1.Y, Constraint->KPos1.Z);
    MdtConstraintBodySetAxesRel(MdtCon, 0, Constraint->KPriAxis1.X, Constraint->KPriAxis1.Y, Constraint->KPriAxis1.Z,
        Constraint->KSecAxis1.X, Constraint->KSecAxis1.Y, Constraint->KSecAxis1.Z);
    MdtConstraintBodySetPositionRel(MdtCon, 1, Constraint->KPos2.X, Constraint->KPos2.Y, Constraint->KPos2.Z);
    MdtConstraintBodySetAxesRel(MdtCon, 1, Constraint->KPriAxis2.X, Constraint->KPriAxis2.Y, Constraint->KPriAxis2.Z,
        Constraint->KSecAxis2.X, Constraint->KSecAxis2.Y, Constraint->KSecAxis2.Z);
    Constraint->KConstraintData = MdtCon;
    // 0x00165b70
    MdtCon->UserData = Constraint;
    Constraint->KUpdateConstraintParams();
    MdtConstraintEnable(Constraint->getKConstraint());

    if (Constraint->bKDisableCollision)
    {
        // a joint to the world stops the body colliding with the level
        if (!Actor2)
            Model2 = Level->KarmaLevelModel;
        if (Model1 && Model2 && Model1 != Model2)
            KDisablePairCollision(Model1, Model2, Level);
    }
    KTagJoinedActors(Actor1, 1);
}

// 0x00091192. sets up the karma parts of an actor in a level with karma.
void KInitActorKarma(AActor* Actor)
{
    if (!KGData || Actor->bDeleteMe || !Actor->XLevel || !KGData->Framework)
        return;
    // physics 14 is ragdoll, 13 is karma
    if (Actor->Physics == 14)
    {
        if (Actor->Mesh)
            KStartRagdoll(Cast<USkeletalMeshInstance>(Actor->Mesh->MeshGetInstance(Actor)));
        return;
    }
    if (AKConstraint* Constraint = Cast<AKConstraint>(Actor))
    {
        if (!Constraint->KConstraintActor1 && !Constraint->KConstraintActor2)
            Constraint->Physics = 0;
        else if (Constraint->Physics == 13)
            KInitConstraintKarma(Constraint);
        return;
    }
    // an actor that blocks karma gets its real collision, with params made for it if it has none
    if (Actor->bBlockKarma)
    {
        if (!Actor->KParams)
            Actor->KParams = static_cast<UKarmaParamsCollision*>(UObject::StaticConstructObject(UKarmaParamsCollision::StaticClass(),
                Actor->GetOuter(), NAME_None, 0, nullptr, GError));
        KInitActorCollision(Actor, 0);
    }
    if (Actor->Physics == 13)
    {
        // a karma actor that does not block karma still needs a model to carry its body
        if (!Actor->bBlockKarma)
            KInitActorCollision(Actor, 1);
        KInitActorDynamics(Actor);
    }
}

void AActor::preContactUpdate()
{
    // PHYS_Karma
    if (Physics != 13)
        return;
    if (!KParams)
    {
        GLog->Logf(TEXT("preContactUpdate on Actor with no KParams"));
        return;
    }
    // the xbox looks up the body and does nothing with it
}

// port: the xbox tests the kill height in every physics mode but karma's, so a body that slips through the floor falls
// (and is collided and solved) for the rest of the level. the same test as physFalling.
static UBOOL KFellOutOfWorld(AActor* Actor)
{
    const AZoneInfo* Zone = Actor->Region.Zone;
    if (!Zone || Actor->bStatic || Actor->bNoDelete)
        return 0;
    const FLOAT KillZ = Zone->bSoftKillZ ? Zone->KillZ - 2500.f : Zone->KillZ;
    if (!(KillZ > Actor->Location.Z))
        return 0;
    GLog->Logf(TEXT("karma: %s (%s) fell out of the world at %.0f %.0f %.0f"), Actor->GetName(), Actor->GetClass()->GetName(),
        Actor->Location.X, Actor->Location.Y, Actor->Location.Z);
    Actor->eventFellOutOfWorld(Zone->KillZType);
    return 1;
}

// 0x000871bc. the simulation moves the body; this applies a state the script hands over in KUpdateState, easing the
// body towards a close position. the velocity stays only while the body is awake and karma runs.
void AActor::physKarma(FLOAT DeltaTime)
{
    if (KFellOutOfWorld(this))
        return;
    if (!XLevel->KarmaWorld)
    {
        GLog->Logf(TEXT("(Karma:) AActor::physKarma: No Karma MdtWorld found."));
        return;
    }
    McdModel* Model = getKModel();
    if (!Model)
        return;
    MdtBody* Body = McdModelGetBody(Model);
    if (!Body)
        return;

    FKRigidBodyState NewState;
    if (eventKUpdateState(NewState))
    {
        const FQuat& Q = NewState.Quaternion;
        const FLOAT QuatSize = Q.W * Q.W + Q.X * Q.X + Q.Y * Q.Y + Q.Z * Q.Z;
        if (0.001f > Abs(QuatSize))
        {
            GLog->Logf(TEXT("Invalid zero quaternion set for body. (%s)"), GetName());
            return;
        }
        if (!(Abs(QuatSize - 1.f) < 0.001f))
        {
            GLog->Logf(TEXT("Quaternion (%f %f %f %f) with non-unit magnitude detected. (%s)"), Q.W, Q.X, Q.Y, Q.Z, GetName());
            return;
        }
        if (!MdtBodyIsEnabled(Body))
            MdtBodyEnable(Body);

        FVector BodyPos;
        MdtBodyGetPosition(Body, &BodyPos.X);
        const FVector NewPos(NewState.Position.X * 0.02f, NewState.Position.Y * 0.02f, NewState.Position.Z * 0.02f);
        FVector SetPos = NewPos;
        FVector Correction(0.f, 0.f, 0.f);
        if ((NewPos - BodyPos).SizeSquared() < 0.35f)
        {
            SetPos = BodyPos * 0.8f + NewPos * 0.2f;
            Correction = NewPos - SetPos;
        }
        MdtBodySetPosition(Body, SetPos.X, SetPos.Y, SetPos.Z);
        MdtBodySetQuaternion(Body, Q.W, Q.X, Q.Y, Q.Z);
        MdtBodySetLinearVelocity(Body, NewState.LinVel.X * 0.02f + Correction.X, NewState.LinVel.Y * 0.02f + Correction.Y,
            NewState.LinVel.Z * 0.02f + Correction.Z);
        MdtBodySetAngularVelocity(Body, NewState.AngVel.X, NewState.AngVel.Y, NewState.AngVel.Z);
    }
    if (!MdtBodyIsEnabled(Body) || !KGData->Unknown15024)
        Velocity = FVector(0.f, 0.f, 0.f);
}

// gravity in karma units, as each step adds it
static FVector KVolumeGravity(APhysicsVolume* Volume)
{
    return Volume ? Volume->Gravity * (1.f / K_ME2UScale) : FVector(0.f, 0.f, 0.f);
}

void AActor::preKarmaStep(FLOAT DeltaTime)
{
    // PHYS_KarmaRagDoll
    if (Physics == 14)
    {
        preKarmaStep_skeletal(DeltaTime);
        return;
    }
    // PHYS_Karma
    if (Physics != 13)
        return;
    McdModel* Model = getKModel();
    if (!Model)
        return;
    MdtBody* Body = McdModelGetBody(Model);
    if (!Body)
        return;
    const FLOAT Mass = MdtBodyGetMass(Body);
    const FVector Gravity = KVolumeGravity(CurrentPhysicsVolume);
    UKarmaParams* Params = Cast<UKarmaParams>(KParams);
    if (!Params)
    {
        GLog->Logf(TEXT("(Karma:) preKarmaStep: Actor has no KParams."));
        return;
    }
    FLOAT GravScale = Params->KActorGravScale;
    if (Level)
        GravScale = Level->KarmaGravScale * GravScale;
    FLOAT AngularDamping = Params->KAngularDamping;
    FLOAT Buoyancy = 0.f;
    FLOAT LinearDamping = Params->KLinearDamping;
    // not checked for null
    if (CurrentPhysicsVolume->bWaterVolume)
    {
        Buoyancy = CurrentPhysicsVolume->KBuoyancy * Params->KBuoyancy;
        LinearDamping = CurrentPhysicsVolume->KExtraLinearDamping + LinearDamping;
        AngularDamping = CurrentPhysicsVolume->KExtraAngularDamping + AngularDamping;
    }
    const FLOAT Lift = 1.f - Buoyancy;
    MdtBodySetLinearVelocityDamping(Body, LinearDamping);
    MdtBodySetAngularVelocityDamping(Body, AngularDamping);
    FVector Torque(0.f, 0.f, 0.f);
    FVector Force(0.f, 0.f, 0.f);
    KApplyForce(Force, Torque);
    MdtBodyAddForce(Body, Force.X + GravScale * Gravity.X * Mass, Force.Y + GravScale * Gravity.Y * Mass,
        Force.Z + Lift * Gravity.Z * GravScale * Mass);
    MdtBodyAddTorque(Body, Torque.X, Torque.Y, Torque.Z);
}

void AActor::preKarmaStep_skeletal(FLOAT DeltaTime)
{
    USkeletalMesh* SkelMesh = Cast<USkeletalMesh>(Mesh);
    if (!SkelMesh)
    {
        GLog->Logf(TEXT("No skelMesh."));
        return;
    }
    USkeletalMeshInstance* Inst = static_cast<USkeletalMeshInstance*>(SkelMesh->MeshGetInstance(this));
    if (!Inst)
    {
        GLog->Logf(TEXT("No USkeletalMeshInstance."));
        return;
    }
    UKarmaParamsSkel* Params = Cast<UKarmaParamsSkel>(KParams);
    if (!Params)
    {
        GLog->Logf(TEXT("(Karma:) preKarmaStep_skeletal: No KarmaParamsSkel."));
        return;
    }
    const FVector Gravity = KVolumeGravity(CurrentPhysicsVolume);
    FLOAT GravScale = Params->KActorGravScale;
    if (Level)
        GravScale = Level->KarmaGravScale * GravScale;
    const INT First = Max(Inst->KSkelFirstBone, 0);
    const INT Last = Min(Inst->KSkelLastBone, Inst->KSkelJoints.Num() - 1);
    for (INT i = First; i <= Last; i++)
    {
        if (!Inst->KSkelModels[i])
            continue;
        MdtBody* Body = McdModelGetBody(Inst->KSkelModels[i]);
        const FLOAT Mass = MdtBodyGetMass(Body);
        FLOAT AngularDamping = Params->KAngularDamping;
        FLOAT Buoyancy = 0.f;
        FLOAT LinearDamping = Params->KLinearDamping;
        // not checked for null
        if (CurrentPhysicsVolume->bWaterVolume)
        {
            Buoyancy = Params->KBuoyancy;
            LinearDamping = CurrentPhysicsVolume->KExtraLinearDamping + LinearDamping;
            AngularDamping = CurrentPhysicsVolume->KExtraAngularDamping + AngularDamping;
        }
        MdtBodySetLinearVelocityDamping(Body, LinearDamping);
        MdtBodySetAngularVelocityDamping(Body, AngularDamping);
        const FLOAT Scale = Mass * GravScale;
        MdtBodyAddForce(Body, Scale * Gravity.X, Scale * Gravity.Y, (1.f - Buoyancy) * Gravity.Z * Mass * GravScale);
    }
}

void AActor::postKarmaStep()
{
    if (bDeleteMe)
        return;
    // PHYS_KarmaRagDoll
    if (Physics == 14)
    {
        postKarmaStep_skeletal();
        return;
    }
    // PHYS_Karma
    if (Physics != 13)
        return;
    McdModel* Model = getKModel();
    if (!Model)
        return;
    MdtBody* Body = McdModelGetBody(Model);
    if (!Body)
        return;
    FLOAT TM[16];
    MdtBodyGetTransform(Body, TM);
    FCheckResult Hit(1.f);
    FVector NewLocation;
    FRotator NewRotation;
    KME2UTransform(&NewLocation, &NewRotation, TM);
    const FVector Delta = NewLocation - Location;
    // karma did the colliding
    bCollideWorld = 0;
    if (static_cast<BYTE>(McdModelGetGeometry(Model)->TypeId))
        McdModelUpdate(Model);
    XLevel->MoveActor(this, Delta, NewRotation, Hit, 0, 0, 0, 0, 0);
    if (bDeleteMe || getKModel() != Model || McdModelGetBody(Model) != Body)
        return;
    FLOAT V[3];
    MdtBodyGetLinearVelocity(Body, V);
    if (MaxKarmaSpeed * MaxKarmaSpeed < V[0] * V[0] + V[1] * V[1] + V[2] * V[2])
    {
        // a float sum, its inverse root in double (pc engine 0x10580c98)
        const FLOAT SizeSquared = V[0] * V[0] + V[1] * V[1] + V[2] * V[2];
        if (SizeSquared > 0.f)
        {
            const DOUBLE Inv = 1.0 / sqrt(static_cast<DOUBLE>(SizeSquared));
            for (INT i = 0; i < 3; i++)
                V[i] = static_cast<FLOAT>(Inv * V[i]);
        }
        else
        {
            V[0] = 1.f;
            V[1] = V[2] = 0.f;
        }
        for (INT i = 0; i < 3; i++)
            V[i] = MaxKarmaSpeed * V[i];
        MdtBodySetLinearVelocity(Body, V[0], V[1], V[2]);
    }
    Velocity = FVector(V[0] * K_ME2UScale, V[1] * K_ME2UScale, V[2] * K_ME2UScale);
}

void AActor::postKarmaStep_skeletal()
{
    USkeletalMesh* SkelMesh = Cast<USkeletalMesh>(Mesh);
    if (!SkelMesh)
    {
        GLog->Logf(TEXT("postKarmaStep_skeletal: No skelMesh."));
        return;
    }
    USkeletalMeshInstance* Inst = static_cast<USkeletalMeshInstance*>(SkelMesh->MeshGetInstance(this));
    if (!Inst)
    {
        GLog->Logf(TEXT("postKarmaStep_skeletal: No USkeletalMeshInstance."));
        return;
    }
    Inst->IgnoreMeshOffset(1);
    UBOOL bFirst = 1;
    const INT First = Max(Inst->KSkelFirstBone, 0);
    const INT Last = Min(Inst->KSkelLastBone, Inst->KSkelJoints.Num() - 1);
    for (INT i = First; i <= Last; i++)
    {
        if (!Inst->KSkelModels[i])
            continue;
        MdtBody* Body = McdModelGetBody(Inst->KSkelModels[i]);
        FLOAT TM[16];
        MdtBodyGetTransform(Body, TM);
        FMatrix BoneTM;
        memcpy(&BoneTM, TM, sizeof(BoneTM));
        BoneTM.M[3][0] *= K_ME2UScale;
        BoneTM.M[3][1] *= K_ME2UScale;
        BoneTM.M[3][2] *= K_ME2UScale;
        BoneTM.M[3][3] = 1.f;
        // the first part with a body carries the actor
        if (bFirst)
        {
            FCheckResult Hit(1.f);
            const FVector Delta = FVector(BoneTM.M[3][0], BoneTM.M[3][1], BoneTM.M[3][2]) - Location;
            XLevel->MoveActor(this, Delta, FRotator(0, 0, 0), Hit, 0, 0, 0, 0, 0);
            if (!Inst->Actor || Inst->Actor->bDeleteMe || !Inst->Unknown178)
                return;
            FVector V;
            MdtBodyGetLinearVelocity(Body, &V.X);
            Velocity = V * K_ME2UScale;
        }
        FBonePlace Place;
        Place.Matrix = BoneTM;
        Place.bLocation = 1;
        Place.bRotation = 1;
        Place.bScale = 0;
        Inst->SetBonePlace(FBoneDirector(FDirectorBone::ByIndex(i), Place, 0, FDirectorBone::ByIndex(0), -1.f, -1.f));
        FLOAT V[3];
        MdtBodyGetLinearVelocity(Body, V);
        if (MaxKarmaSpeed * MaxKarmaSpeed < V[0] * V[0] + V[1] * V[1] + V[2] * V[2])
        {
            // all in float here, unlike a single body's (pc engine 0x1057ed1f)
            const FLOAT SizeSquared = V[0] * V[0] + V[1] * V[1] + V[2] * V[2];
            if (SizeSquared > 0.f)
            {
                const FLOAT Inv = 1.f / appSqrt(SizeSquared);
                for (INT k = 0; k < 3; k++)
                    V[k] = Inv * V[k];
            }
            else
            {
                V[0] = 1.f;
                V[1] = V[2] = 0.f;
            }
            MdtBodySetLinearVelocity(Body, MaxKarmaSpeed * V[0], MaxKarmaSpeed * V[1], MaxKarmaSpeed * V[2]);
        }
        bFirst = 0;
    }
    if (bCollideActors && XLevel && XLevel->Hash)
    {
        XLevel->Hash->RemoveActor(this);
        KUpdateRagdollBox(Inst);
        XLevel->Hash->AddActor(this);
    }
}

void AActor::KDestroyJointChain(INT Bone)
{
    USkeletalMesh* SkelMesh = static_cast<USkeletalMesh*>(Mesh);
    USkeletalMeshInstance* Inst = static_cast<USkeletalMeshInstance*>(MeshInstance);
    if (!SkelMesh || !Inst || Bone < 0 || Bone >= SkelMesh->RefSkeleton.Num())
        return;
    // NumChildren counts every bone below, so the deeper ones are visited more than once
    for (INT i = 0; i < SkelMesh->RefSkeleton[Bone].NumChildren; i++)
        KDestroyJointChain(Bone + 1 + i);
    if (Bone >= Inst->KSkelJoints.Num())
        return;
    if (MdtConstraint* Joint = Inst->KSkelJoints[Bone])
    {
        MdtConstraintDisable(Joint);
        MdtConstraintDestroy(Joint);
        Inst->KSkelJoints[Bone] = nullptr;
    }
    if (McdModel* Model = Inst->KSkelModels[Bone])
    {
        KDestroyRagdollModel(Model, XLevel);
        Inst->KSkelModels[Bone] = nullptr;
    }
}

// in this file for KGData. DestroyChildren also moves the bone's place to the origin.
void UAnimNotify_BreakJoint::Notify(UMeshInstance* Instance, AActor* Owner)
{
    if (!KGData || Bone == NAME_None || !Instance || !Owner)
        return;
    USkeletalMeshInstance* Inst = Cast<USkeletalMeshInstance>(Instance);
    if (!Inst)
        return;
    const INT BoneIndex = Inst->MatchRefBone(Bone);
    if (BoneIndex < 0)
        return;
    if (DestroyChildren)
    {
        Inst->SetBonePlace(FBoneDirector(FDirectorBone::ByName(Bone), FBonePlace(FVector(0.f, 0.f, 0.f)), 0, FDirectorBone::ByIndex(0), -1.f, -1.f));
        Owner->KDestroyJointChain(BoneIndex);
        return;
    }
    if (BoneIndex >= Inst->KSkelJoints.Num() || !Inst->KSkelJoints[BoneIndex])
        return;
    MdtConstraintDisable(Inst->KSkelJoints[BoneIndex]);
    MdtConstraintDestroy(Inst->KSkelJoints[BoneIndex]);
    Inst->KSkelJoints[BoneIndex] = nullptr;
}

void AKHinge::KUpdateConstraintParams()
{
    if (!KConstraintData)
        return;
    MdtHinge* Hinge = MdtConstraintDCastHinge(getKConstraint());
    if (!Hinge)
        return;
    MdtLimit* Limit = MdtHingeGetLimit(Hinge);
    // unreal angle units to radians
    const FLOAT Angle = (KUseAltDesired ? KAltDesiredAngle : KDesiredAngle) * K_U2Rad;
    MdtSingleLimitSetStop(MdtLimitGetLowerLimit(Limit), Angle);
    MdtSingleLimitSetStiffness(MdtLimitGetLowerLimit(Limit), KStiffness);
    MdtSingleLimitSetDamping(MdtLimitGetLowerLimit(Limit), KDamping);
    MdtSingleLimitSetStop(MdtLimitGetUpperLimit(Limit), Angle);
    MdtSingleLimitSetStiffness(MdtLimitGetUpperLimit(Limit), KStiffness);
    MdtSingleLimitSetDamping(MdtLimitGetUpperLimit(Limit), KDamping);
    switch (KHingeType)
    {
    case 0:
    case 3:
        MdtLimitSetLimited(Limit, 0);
        break;
    case 1:
        MdtLimitSetLimited(Limit, 1);
        break;
    case 2:
        MdtLimitSetLimited(Limit, 0);
        MdtLimitSetLimitedForceMotor(Limit, KDesiredAngVel * K_U2Rad, KMaxTorque);
        break;
    }
}

void AKHinge::preKarmaStep(FLOAT DeltaTime)
{
    MdtConstraint* Constraint = getKConstraint();
    if (!Constraint)
        return;
    MdtHinge* Hinge = MdtConstraintDCastHinge(Constraint);
    if (!Hinge)
        return;
    MdtLimit* Limit = MdtHingeGetLimit(Hinge);
    const FLOAT Desired = KUseAltDesired ? KAltDesiredAngle : KDesiredAngle;
    // HT_Controlled
    if (KHingeType == 3)
        MdtLimitDriveToPosition(Limit, Desired * K_U2Rad, KProportionalGap * K_U2Rad,
            KDesiredAngVel * K_U2Rad, KMaxTorque);
    // the limit's position is not rounded before it is scaled (pc engine 0x10574ce5)
    KCurrentAngle = static_cast<FLOAT>((static_cast<DOUBLE>(Limit->PositionOffset) + Limit->Position) * K_Rad2U);
}

void AKConeLimit::KUpdateConstraintParams()
{
    if (bDeleteMe || !KConstraintData)
        return;
    MdtConeLimit* Cone = MdtConstraintDCastConeLimit(getKConstraint());
    if (!Cone)
        return;
    // unreal angle units to radians
    MdtConeLimitSetConeHalfAngle(Cone, KHalfAngle * K_U2Rad);
    MdtConeLimitSetStiffness(Cone, KStiffness);
    MdtConeLimitSetDamping(Cone, KDamping);
}

// ---------------------------------------------------------------------------------------------- script natives

namespace
{
    // 0x00082bbd. name invented. a karma actor's body, or any part of a ragdoll, is enabled.
    UBOOL KIsAwake(AActor* Actor)
    {
        // PHYS_Karma
        if (Actor->Physics == 13)
        {
            McdModel* Model = Actor->getKModel();
            MdtBody* Body = Model ? McdModelGetBody(Model) : nullptr;
            return Body && MdtBodyIsEnabled(Body);
        }
        // PHYS_KarmaRagDoll
        if (Actor->Physics != 14)
            return 0;
        USkeletalMeshInstance* Inst = Cast<USkeletalMeshInstance>(Actor->MeshInstance);
        if (!Inst)
            return 0;
        for (INT i = 0; i < Inst->KSkelModels.Num(); i++)
        {
            McdModel* Model = Inst->KSkelModels[i];
            if (Model && McdModelGetBody(Model) && MdtBodyIsEnabled(McdModelGetBody(Model)))
                return 1;
        }
        return 0;
    }

    // 0x00082c6a. name invented. the level has room for another ragdoll, or this one has priority.
    UBOOL KIsRagdollAvailable(AActor* Actor)
    {
        return Actor->XLevel && Actor->Level
            && (Actor->bPriorityRagdoll || Actor->XLevel->Ragdolls.Num() < Actor->Level->MaxRagdolls);
    }

    // 0x0008a669. name invented. stops the ragdoll: its parts lose their pairs and are disabled, and it waits to
    // start again (Unknown17A) off the ragdoll list.
    void KFreezeRagdoll(AActor* Actor)
    {
        USkeletalMeshInstance* Inst = Cast<USkeletalMeshInstance>(Actor->MeshInstance);
        if (!Inst)
        {
            GLog->Logf(TEXT("(Karma:) KFreezeRagdoll: No skeletal mesh."));
            return;
        }
        if (!Inst->Unknown178)
        {
            GLog->Logf(TEXT("(Karma:) KFreezeRagdoll: Ragdoll not initialised."));
            return;
        }
        ULevel* Level = Actor->XLevel;
        if (!KGData)
            return;
        UKarmaParamsSkel* KParams = Cast<UKarmaParamsSkel>(Actor->KParams);
        if (!KParams)
            return;
        if (KParams->KTriList)
        {
            KMemDestroy(KParams->KTriList);
            KParams->KTriList = nullptr;
        }
        const INT First = Max(Inst->KSkelFirstBone, 0);
        const INT Last = Min(Inst->KSkelLastBone, Inst->KSkelModels.Num() - 1);
        for (INT i = First; i <= Last; i++)
        {
            McdModel* Model = Inst->KSkelModels[i];
            if (!Model)
                continue;
            KCloseModelPairs(Model, Level);
            if (MdtBody* Body = McdModelGetBody(Model))
                MdtBodyDisable(Body);
        }
        if (Actor->XLevel)
            Actor->XLevel->Ragdolls.RemoveItem(Actor);
        if (Actor->bCollideActors)
            Actor->XLevel->Unknown1148.RemoveItem(Actor);
        Inst->Unknown178 = 0;
        if (Actor->bCollideActors && Level && Level->Hash)
            Level->Hash->RemoveActor(Actor);
        Inst->Unknown17A = 1;
        if (Actor->bCollideActors && Level && Level->Hash)
            Level->Hash->AddActor(Actor);
    }

    // 0x0008a812. name invented. with the level's ragdolls at MaxRagdolls, freezes one that has gone to sleep, or
    // for a priority ragdoll the one with the least life left.
    void KMakeRagdollAvailable(AActor* Actor)
    {
        if (!Actor->Level || !Actor->XLevel || !Actor->Level->MaxRagdolls || Actor->XLevel->Ragdolls.Num() < Actor->Level->MaxRagdolls)
            return;
        AActor* Oldest = nullptr;
        FLOAT Least = 1e10f;
        for (INT i = 0; i < Actor->XLevel->Ragdolls.Num(); i++)
        {
            AActor* Ragdoll = Actor->XLevel->Ragdolls[i];
            if (!KIsAwake(Ragdoll))
            {
                KFreezeRagdoll(Ragdoll);
                return;
            }
            if (Ragdoll->LifeSpan < Least)
            {
                Least = Ragdoll->LifeSpan;
                Oldest = Ragdoll;
            }
        }
        if (Actor->bPriorityRagdoll && Oldest)
        {
            KFreezeRagdoll(Oldest);
            Actor->bPriorityRagdoll = 0;
        }
    }

    // 0x0008fcc3. name invented. enables the actor's body, or the root part of its ragdoll, starting a frozen
    // ragdoll again if there is room.
    void KWake(AActor* Actor)
    {
        McdModel* Model = Actor->getKModel();
        if (Model && McdModelGetBody(Model))
        {
            if (MdtBodyIsEnabled(McdModelGetBody(Model)))
                return;
        }
        else
        {
            // PHYS_KarmaRagDoll
            if (Actor->Physics != 14)
                return;
            USkeletalMeshInstance* Inst = Cast<USkeletalMeshInstance>(Actor->MeshInstance);
            if (!Inst)
                return;
            if (Inst->Unknown17A)
            {
                KMakeRagdollAvailable(Actor);
                if (!KIsRagdollAvailable(Actor))
                    return;
                KStartRagdoll(Inst);
            }
            if (!Inst->Unknown178)
                return;
            Model = Inst->KSkelModels[Inst->KSkelFirstBone];
            if (!Model || !McdModelGetBody(Model))
                return;
        }
        MdtBodyEnable(McdModelGetBody(Model));
    }

    // 0x0007e28b. name invented. the body's state in unreal units, all zero with an identity rotation without one.
    void KGetRigidBodyState(AActor* Actor, FKRigidBodyState* State)
    {
        McdModel* Model = Actor->getKModel();
        MdtBody* Body = Model ? McdModelGetBody(Model) : nullptr;
        if (!Body)
        {
            memset(State, 0, sizeof(FKRigidBodyState));
            State->Quaternion.W = 1.f;
            return;
        }
        FLOAT V[3];
        MdtBodyGetPosition(Body, V);
        State->Position.X = V[0] * K_ME2UScale;
        State->Position.Y = V[1] * K_ME2UScale;
        State->Position.Z = V[2] * K_ME2UScale;
        FLOAT Q[4];
        MdtBodyGetQuaternion(Body, Q);
        State->Quaternion.W = Q[0];
        State->Quaternion.X = Q[1];
        State->Quaternion.Y = Q[2];
        State->Quaternion.Z = Q[3];
        MdtBodyGetLinearVelocity(Body, V);
        State->LinVel.X = V[0] * K_ME2UScale;
        State->LinVel.Y = V[1] * K_ME2UScale;
        State->LinVel.Z = V[2] * K_ME2UScale;
        MdtBodyGetAngularVelocity(Body, V);
        State->AngVel.X = V[0];
        State->AngVel.Y = V[1];
        State->AngVel.Z = V[2];
    }

    // 0x0008a8dd. name invented. the state's three axes as debug lines from its position, paler and shorter for
    // AltColour.
    void KDrawRigidBodyState(const FKRigidBodyState& State, UBOOL AltColour)
    {
        const FVector Pos(State.Position.X, State.Position.Y, State.Position.Z);
        const FLOAT X = State.Quaternion.X, Y = State.Quaternion.Y, Z = State.Quaternion.Z, W = State.Quaternion.W;
        const FVector AxisX = FVector(W * W + X * X - Y * Y - Z * Z, 2.f * X * Y + 2.f * W * Z, 2.f * X * Z - 2.f * W * Y) * K_ME2UScale;
        const FVector AxisY = FVector(2.f * X * Y - 2.f * W * Z, W * W - X * X + Y * Y - Z * Z, 2.f * Z * Y + 2.f * W * X) * K_ME2UScale;
        const FVector AxisZ = FVector(2.f * X * Z + 2.f * W * Y, 2.f * Z * Y - 2.f * W * X, W * W - X * X - Y * Y + Z * Z) * K_ME2UScale;
        // colours are B, G, R, A
        const FLOAT Length = AltColour ? 1.44f : 1.8f;
        const BYTE Pale = AltColour ? 0x80 : 0x00;
        GTempLineBatcher->AddLine(Pos, Pos + AxisX * Length, FColor{ Pale, Pale, 0xff, 0xff });
        GTempLineBatcher->AddLine(Pos, Pos + AxisY * Length, FColor{ Pale, 0xff, Pale, 0xff });
        GTempLineBatcher->AddLine(Pos, Pos + AxisZ * Length, FColor{ 0xff, Pale, Pale, 0xff });
    }

    // 0x00088fdf. name invented. lets the two models collide again.
    void KEnablePairCollision(McdModel* Model1, McdModel* Model2, ULevel* Level)
    {
        FKModelPair Pair;
        Pair.A = Model1 < Model2 ? Model2 : Model1;
        Pair.B = Model1 < Model2 ? Model1 : Model2;
        Level->Unknown1160.Remove(Pair);
    }
}

// 0x0007e3c5. w last, identity without a body.
void AActor::execKGetRBQuaternion(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    FQuat Quat(0.f, 0.f, 0.f, 1.f);
    McdModel* Model = getKModel();
    if (Model)
    {
        if (MdtBody* Body = McdModelGetBody(Model))
        {
            FLOAT Q[4];
            MdtBodyGetQuaternion(Body, Q);
            Quat.W = Q[0];
            Quat.X = Q[1];
            Quat.Y = Q[2];
            Quat.Z = Q[3];
        }
    }
    *static_cast<FQuat*>(Result) = Quat;
}

// 0x00082c9f
void AActor::execKGetRigidBodyState(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT_REF(FKRigidBodyState, RBstate);
    P_FINISH;
    KGetRigidBodyState(this, RBstate);
}

// 0x0008ac75
void AActor::execKDrawRigidBodyState(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FKRigidBodyState, RBstate);
    P_GET_UBOOL(AltColour);
    P_FINISH;
    KDrawRigidBodyState(RBstate, AltColour);
}

// 0x0007e466, shared with KRBVecFromVector
void AActor::execKRBVecToVector(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FKRBVec, RBvec);
    P_FINISH;
    *static_cast<FVector*>(Result) = FVector(RBvec.X, RBvec.Y, RBvec.Z);
}

// 0x0007e466
void AActor::execKRBVecFromVector(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, V);
    P_FINISH;
    FKRBVec RBvec;
    RBvec.X = V.X;
    RBvec.Y = V.Y;
    RBvec.Z = V.Z;
    *static_cast<FKRBVec*>(Result) = RBvec;
}

// 0x00084e71
void AActor::execKSetMass(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(Mass);
    P_FINISH;
    if (UKarmaParams* KP = Cast<UKarmaParams>(KParams))
    {
        KP->KMass = Mass;
        KP->PostEditChange();
    }
}

// 0x00084ef0
void AActor::execKGetMass(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (UKarmaParams* KP = Cast<UKarmaParams>(KParams))
        *static_cast<FLOAT*>(Result) = KP->KMass;
}

// 0x000850ab. the first vector is xx, xy, xz and the second yy, yz, zz.
void AActor::execKSetInertiaTensor(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, it1);
    P_GET_STRUCT(FVector, it2);
    P_FINISH;
    if (UKarmaParamsRBFull* KP = Cast<UKarmaParamsRBFull>(KParams))
    {
        KP->KInertiaTensor[0] = it1.X;
        KP->KInertiaTensor[1] = it1.Y;
        KP->KInertiaTensor[2] = it1.Z;
        KP->KInertiaTensor[3] = it2.X;
        KP->KInertiaTensor[4] = it2.Y;
        KP->KInertiaTensor[5] = it2.Z;
        KParams->PostEditChange();
    }
}

// 0x00084f42. from the full params, or else the static mesh's karma props.
void AActor::execKGetInertiaTensor(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT_REF(FVector, it1);
    P_GET_STRUCT_REF(FVector, it2);
    P_FINISH;
    if (!KParams)
        return;
    const FLOAT* Tensor;
    if (UKarmaParamsRBFull* KP = Cast<UKarmaParamsRBFull>(KParams))
        Tensor = KP->KInertiaTensor;
    else if (StaticMesh && StaticMesh->KarmaProps)
        Tensor = StaticMesh->KarmaProps->InertiaTensor;
    else
        return;
    *it2 = FVector(Tensor[0], Tensor[1], Tensor[2]);
    *it1 = FVector(Tensor[3], Tensor[4], Tensor[5]);
}

// 0x000852c0
void AActor::execKSetDampingProps(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(lindamp);
    P_GET_FLOAT(angdamp);
    P_FINISH;
    if (UKarmaParams* KP = Cast<UKarmaParams>(KParams))
    {
        KP->KLinearDamping = lindamp;
        KP->KAngularDamping = angdamp;
        KP->PostEditChange();
    }
}

// 0x0008536a
void AActor::execKGetDampingProps(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT_REF(lindamp);
    P_GET_FLOAT_REF(angdamp);
    P_FINISH;
    if (UKarmaParams* KP = Cast<UKarmaParams>(KParams))
    {
        *lindamp = KP->KLinearDamping;
        *angdamp = KP->KAngularDamping;
    }
}

// 0x0007e56c
void AActor::execKSetFriction(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(friction);
    P_FINISH;
    if (KParams)
        KParams->KFriction = friction;
}

// 0x0007e5cd
void AActor::execKGetFriction(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (KParams)
        *static_cast<FLOAT*>(Result) = KParams->KFriction;
}

// 0x0007e4d2
void AActor::execKSetRestitution(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(rest);
    P_FINISH;
    if (KParams)
        KParams->KRestitution = rest;
}

// 0x0007e533
void AActor::execKGetRestitution(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (KParams)
        *static_cast<FLOAT*>(Result) = KParams->KRestitution;
}

// 0x00085188
void AActor::execKSetCOMOffset(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, Offset);
    P_FINISH;
    if (UKarmaParamsRBFull* KP = Cast<UKarmaParamsRBFull>(KParams))
    {
        KP->KCOMOffset = Offset;
        KParams->PostEditChange();
    }
}

// 0x0008520b. from the full params, or else the static mesh's karma props.
void AActor::execKGetCOMOffset(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT_REF(FVector, Offset);
    P_FINISH;
    if (!KParams)
        return;
    if (UKarmaParamsRBFull* KP = Cast<UKarmaParamsRBFull>(KParams))
        *Offset = KP->KCOMOffset;
    else if (StaticMesh && StaticMesh->KarmaProps)
        *Offset = StaticMesh->KarmaProps->CenterOfMass;
}

// 0x00082d1a
void AActor::execKGetCOMPosition(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT_REF(FVector, pos);
    P_FINISH;
    McdModel* Model = getKModel();
    if (!Model)
        return;
    if (MdtBody* Body = McdModelGetBody(Model))
    {
        FLOAT Com[3];
        MdtBodyGetCenterOfMassPosition(Body, Com);
        *pos = FVector(Com[0] * K_ME2UScale, Com[1] * K_ME2UScale, Com[2] * K_ME2UScale);
    }
}

// 0x0007e606
void AActor::execKSetImpactThreshold(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(thresh);
    P_FINISH;
    if (KParams)
        KParams->KImpactThreshold = thresh;
}

// 0x0007e667
void AActor::execKGetImpactThreshold(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (KParams)
        *static_cast<FLOAT*>(Result) = KParams->KImpactThreshold;
}

// 0x0008fd70
void AActor::execKWake(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    KWake(this);
}

// 0x00082de0
void AActor::execKIsAwake(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<DWORD*>(Result) = KIsAwake(this) != 0;
}

// 0x0008fd9d. a karma actor's body takes the impulse at the position. on a ragdoll it goes to the named bone, or
// else the bone the last line check hit, at the part's centre of mass; a frozen ragdoll starts again first.
void AActor::execKAddImpulse(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, Impulse);
    P_GET_STRUCT(FVector, Position);
    P_GET_NAME_OPTX(BoneName, NAME_None);
    P_FINISH;
    UBOOL bRagdoll = 0;
    MdtBody* Body = nullptr;
    if (KGData && !KGData->Unknown15028)
        return;
    USkeletalMeshInstance* Inst = Cast<USkeletalMeshInstance>(MeshInstance);
    // PHYS_Karma, then PHYS_KarmaRagDoll
    if (getKModel() && Physics == 13)
    {
        Body = McdModelGetBody(getKModel());
    }
    else if (Physics == 14 && Inst && Inst->KSkelModels.Num())
    {
        INT Bone;
        if (BoneName != NAME_None)
        {
            Bone = Inst->MatchRefBone(BoneName, nullptr);
            if (Bone == INDEX_NONE)
                return;
        }
        else
        {
            Bone = Inst->LastHitBone;
            if (Bone == INDEX_NONE || Bone >= Inst->KSkelModels.Num() || Bone < 0)
                Bone = INDEX_NONE;
        }
        if (Bone != INDEX_NONE && Inst->KSkelModels[Bone])
            Body = McdModelGetBody(Inst->KSkelModels[Bone]);
        Inst->LastHitBone = INDEX_NONE;
        bRagdoll = 1;
    }
    const FVector KImpulse = Impulse * 0.02f;
    const FVector KPosition = Position * 0.02f;
    if (!Body)
        return;
    if (bRagdoll)
    {
        if (Inst->Unknown17A)
        {
            KMakeRagdollAvailable(this);
            if (!KIsRagdollAvailable(this))
                return;
            KStartRagdoll(Inst);
        }
        if (!Inst->Unknown178)
            return;
        MdtBodyAddImpulse(Body, KImpulse.X, KImpulse.Y, KImpulse.Z);
    }
    else
    {
        MdtBodyAddImpulseAtPosition(Body, KImpulse.X, KImpulse.Y, KImpulse.Z, KPosition.X, KPosition.Y, KPosition.Z);
    }
    MdtBodyEnable(Body);
}

// 0x000856c4
void AActor::execKSetStayUpright(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(stayUpright);
    P_GET_UBOOL(allowRotate);
    P_FINISH;
    if (UKarmaParams* KP = Cast<UKarmaParams>(KParams))
    {
        KP->bKStayUpright = stayUpright;
        KP->bKAllowRotate = allowRotate;
        KP->PostEditChange();
    }
}

// 0x00085780
void AActor::execKSetStayUprightParams(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(stiffness);
    P_GET_FLOAT(damping);
    P_FINISH;
    if (UKarmaParams* KP = Cast<UKarmaParams>(KParams))
    {
        KP->StayUprightStiffness = stiffness;
        KP->StayUprightDamping = damping;
        KP->PostEditChange();
    }
}

// 0x0008c5a2. constraints are left alone.
void AActor::execKSetBlockKarma(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(newBlock);
    P_FINISH;
    if (bBlockKarma == newBlock || IsA(AKConstraint::StaticClass()))
        return;
    bBlockKarma = newBlock;
    KSetBlockKarma(this, newBlock);
}

// 0x00085465
void AActor::execKSetActorGravScale(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(ActorGravScale);
    P_FINISH;
    if (UKarmaParams* KP = Cast<UKarmaParams>(KParams))
        KP->KActorGravScale = ActorGravScale;
}

// 0x000854e2
void AActor::execKGetActorGravScale(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (UKarmaParams* KP = Cast<UKarmaParams>(KParams))
        *static_cast<FLOAT*>(Result) = KP->KActorGravScale;
}

// 0x0008c629
void AActor::execKDisableCollision(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, Other);
    P_FINISH;
    if (!Other || !XLevel)
        return;
    McdModel* Model1 = getKModel();
    McdModel* Model2 = Other->getKModel();
    if (Model1 && Model2 && Model1 != Model2)
        KDisablePairCollision(Model1, Model2, XLevel);
}

// 0x0008900a
void AActor::execKEnableCollision(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, Other);
    P_FINISH;
    if (!Other || !XLevel)
        return;
    McdModel* Model1 = getKModel();
    McdModel* Model2 = Other->getKModel();
    if (Model1 && Model2 && Model1 != Model2)
        KEnablePairCollision(Model1, Model2, XLevel);
}

// 0x00085537. the parts take the actor's Velocity, not LinVelocity. AddToCurrent adds LinVelocity to that and the
// root part's spin to AngVelocity.
void AActor::execKSetSkelVel(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, LinVelocity);
    P_GET_STRUCT_OPTX(FVector, AngVelocity, FVector(0.f, 0.f, 0.f));
    P_GET_UBOOL_OPTX(AddToCurrent, 0);
    P_FINISH;
    USkeletalMeshInstance* Inst = Cast<USkeletalMeshInstance>(MeshInstance);
    if (!Inst)
    {
        GLog->Logf(TEXT("(Karma:) execKSetSkelVel: No skeletal mesh."));
        return;
    }
    if (!AddToCurrent)
    {
        KSetRagdollVelocity(Inst, Velocity, AngVelocity);
        return;
    }
    // not checked for a started ragdoll
    FLOAT Spin[3];
    MdtBodyGetAngularVelocity(McdModelGetBody(Inst->KSkelModels[Inst->KSkelFirstBone]), Spin);
    // radians to unreal angle units
    const FVector Ang(Spin[0] * K_Rad2U + AngVelocity.X, Spin[1] * K_Rad2U + AngVelocity.Y,
        Spin[2] * K_Rad2U + AngVelocity.Z);
    KSetRagdollVelocity(Inst, Velocity + LinVelocity, Ang);
}

// 0x00082e19
void AActor::execKGetSkelMass(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<FLOAT*>(Result) = 0.f;
    USkeletalMeshInstance* Inst = Cast<USkeletalMeshInstance>(MeshInstance);
    if (!Inst)
    {
        GLog->Logf(TEXT("(Karma:) execKGetSkelMass: No skeletal mesh."));
        return;
    }
    if (!Inst->Unknown178)
    {
        GLog->Logf(TEXT("(Karma:) execKGetSkelMass: Ragdoll not initialised."));
        return;
    }
    FLOAT Mass = 0.f;
    const INT First = Max(Inst->KSkelFirstBone, 0);
    const INT Last = Min(Inst->KSkelLastBone, Inst->KSkelJoints.Num() - 1);
    for (INT i = First; i <= Last; i++)
    {
        McdModel* Model = Inst->KSkelModels[i];
        if (!Model)
            continue;
        if (MdtBody* Body = McdModelGetBody(Model))
            Mass += MdtBodyGetMass(Body);
    }
    if (Mass == 0.f)
    {
        GLog->Logf(TEXT("(Karma:) execKGetSkelMass: Total mass of zero."));
        return;
    }
    *static_cast<FLOAT*>(Result) = Mass;
}

// 0x0008ace7
void AActor::execKFreezeRagdoll(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    KFreezeRagdoll(this);
}

// 0x0008ffe7. the lifter pushes the bone's part up through a contact group of its own.
void AActor::execKAddBoneLifter(FFrame& Stack, RESULT_DECL)
{
    P_GET_NAME(BoneName);
    P_GET_STRUCT(FInterpCurve, LiftVel);
    P_GET_FLOAT(LateralFriction);
    P_GET_STRUCT(FInterpCurve, Softness);
    P_FINISH;
    USkeletalMeshInstance* Inst = Cast<USkeletalMeshInstance>(MeshInstance);
    if (!Inst)
    {
        GLog->Logf(TEXT("(Karma:) execKAddBoneLifter: No skeletal mesh."));
        return;
    }
    if (!Inst->Unknown178)
    {
        GLog->Logf(TEXT("(Karma:) execKAddBoneLifter: Ragdoll not initialised."));
        return;
    }
    const INT Bone = Inst->MatchRefBone(BoneName, nullptr);
    if (Bone == INDEX_NONE)
    {
        GLog->Logf(TEXT("(Karma:) execKAddBoneLifter: Bone not found."));
        return;
    }
    McdModel* Model = Inst->KSkelModels[Bone];
    if (!Model)
    {
        GLog->Logf(TEXT("(Karma:) execKAddBoneLifter: Bone has no Karma model."));
        return;
    }
    MdtBody* Body = McdModelGetBody(Model);
    if (!Body)
    {
        GLog->Logf(TEXT("(Karma:) execKAddBoneLifter: Bone has no dynamics."));
        return;
    }
    FKBoneLifter* Lifter = new(&Inst->KBoneLifters[Inst->KBoneLifters.Add()]) FKBoneLifter(Bone, LiftVel, LateralFriction, Softness);
    MdtContactGroup* Group = MdtContactGroupCreate(XLevel->KarmaWorld);
    MdtConstraintSetBodies(&Group->Base, Body, nullptr);
    MdtConstraintEnable(&Group->Base);
    Lifter->LiftContact = Group;
}

// 0x000901b9
void AActor::execKRemoveLifterFromBone(FFrame& Stack, RESULT_DECL)
{
    P_GET_NAME(BoneName);
    P_FINISH;
    USkeletalMeshInstance* Inst = Cast<USkeletalMeshInstance>(MeshInstance);
    if (!Inst)
    {
        GLog->Logf(TEXT("(Karma:) execKRemoveLifterFromBone: No skeletal mesh."));
        return;
    }
    const INT Bone = Inst->MatchRefBone(BoneName, nullptr);
    if (Bone == INDEX_NONE)
    {
        GLog->Logf(TEXT("(Karma:) execKRemoveLifterFromBone: Bone not found."));
        return;
    }
    for (INT i = 0; i < Inst->KBoneLifters.Num();)
    {
        if (Inst->KBoneLifters[i].Bone == Bone)
        {
            MdtContactGroup* Group = Inst->KBoneLifters[i].LiftContact;
            MdtConstraintDisable(&Group->Base);
            MdtContactGroupDestroy(Group);
            Inst->KBoneLifters.Remove(i);
        }
        else
        {
            i++;
        }
    }
}

// 0x000902cd
void AActor::execKRemoveAllBoneLifters(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    USkeletalMeshInstance* Inst = Cast<USkeletalMeshInstance>(MeshInstance);
    if (!Inst)
    {
        GLog->Logf(TEXT("(Karma:) execKRemoveAllBoneLifters: No skeletal mesh."));
        return;
    }
    for (INT i = 0; i < Inst->KBoneLifters.Num(); i++)
    {
        MdtContactGroup* Group = Inst->KBoneLifters[i].LiftContact;
        MdtConstraintDisable(&Group->Base);
        MdtContactGroupDestroy(Group);
    }
    Inst->KBoneLifters.Empty();
}

// 0x0008ad14
void AActor::execKMakeRagdollAvailable(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    KMakeRagdollAvailable(this);
}

// 0x00082f28
void AActor::execKIsRagdollAvailable(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<DWORD*>(Result) = KIsRagdollAvailable(this);
}

// 0x000e595d. DestroyChain takes the joints below the bone too.
void AActor::execKBreakRagdollJoint(FFrame& Stack, RESULT_DECL)
{
    P_GET_NAME(BoneName);
    P_GET_UBOOL_OPTX(DestroyChain, 0);
    P_FINISH;
    USkeletalMeshInstance* Inst = Cast<USkeletalMeshInstance>(MeshInstance);
    if (!Inst)
        return;
    const INT Bone = Inst->MatchRefBone(BoneName, nullptr);
    if (Bone < 0)
        return;
    if (DestroyChain)
    {
        KDestroyJointChain(Bone);
    }
    else if (MdtConstraint* Joint = Inst->KSkelJoints[Bone])
    {
        MdtConstraintDisable(Joint);
        MdtConstraintDestroy(Inst->KSkelJoints[Bone]);
        Inst->KSkelJoints[Bone] = nullptr;
    }
}

// 0x000802a4
void AKConstraint::execKUpdateConstraintParams(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    KUpdateConstraintParams();
}

// 0x0008012a
void AKConstraint::execKGetConstraintForce(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT_REF(FVector, Force);
    P_FINISH;
    if (MdtConstraint* Constraint = getKConstraint())
    {
        FLOAT F[3];
        MdtConstraintGetForce(Constraint, 0, F);
        *Force = FVector(F[0] * K_ME2UScale, F[1] * K_ME2UScale, F[2] * K_ME2UScale);
    }
}

// 0x000801e7
void AKConstraint::execKGetConstraintTorque(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT_REF(FVector, Torque);
    P_FINISH;
    if (MdtConstraint* Constraint = getKConstraint())
    {
        FLOAT T[3];
        MdtConstraintGetTorque(Constraint, 0, T);
        *Torque = FVector(T[0] * K_ME2UScale, T[1] * K_ME2UScale, T[2] * K_ME2UScale);
    }
}

namespace
{
    static const FLOAT GKWireSphere[24][6] =
    {
        { 0.f, 0.f, -1.f, 0.f, 0.7071f, -0.7071f },
        { 0.f, 0.7071f, -0.7071f, 0.f, 1.f, 0.f },
        { 0.f, 1.f, 0.f, 0.f, 0.7071f, 0.7071f },
        { 0.f, 0.7071f, 0.7071f, 0.f, 0.f, 1.f },
        { 0.f, 0.f, 1.f, 0.f, -0.7071f, 0.7071f },
        { 0.f, -0.7071f, 0.7071f, 0.f, -1.f, 0.f },
        { 0.f, -1.f, 0.f, 0.f, -0.7071f, -0.7071f },
        { 0.f, -0.7071f, -0.7071f, 0.f, 0.f, -1.f },
        { 0.f, 0.f, -1.f, 0.7071f, 0.f, -0.7071f },
        { 0.7071f, 0.f, -0.7071f, 1.f, 0.f, 0.f },
        { 1.f, 0.f, 0.f, 0.7071f, 0.f, 0.7071f },
        { 0.7071f, 0.f, 0.7071f, 0.f, 0.f, 1.f },
        { 0.f, 0.f, 1.f, -0.7071f, 0.f, 0.7071f },
        { -0.7071f, 0.f, 0.7071f, -1.f, 0.f, 0.f },
        { -1.f, 0.f, 0.f, -0.7071f, 0.f, -0.7071f },
        { -0.7071f, 0.f, -0.7071f, 0.f, 0.f, -1.f },
        { 0.f, -1.f, 0.f, 0.7071f, -0.7071f, 0.f },
        { 0.7071f, -0.7071f, 0.f, 1.f, 0.f, 0.f },
        { 1.f, 0.f, 0.f, 0.7071f, 0.7071f, 0.f },
        { 0.7071f, 0.7071f, 0.f, 0.f, 1.f, 0.f },
        { 0.f, 1.f, 0.f, -0.7071f, 0.7071f, 0.f },
        { -0.7071f, 0.7071f, 0.f, -1.f, 0.f, 0.f },
        { -1.f, 0.f, 0.f, -0.7071f, -0.7071f, 0.f },
        { -0.7071f, -0.7071f, 0.f, 0.f, -1.f, 0.f },
    };

    static const FLOAT GKWireBox[12][6] =
    {
        { 1.f, -1.f, -1.f, 1.f, 1.f, -1.f },
        { 1.f, 1.f, -1.f, 1.f, 1.f, 1.f },
        { 1.f, 1.f, 1.f, 1.f, -1.f, 1.f },
        { 1.f, -1.f, 1.f, 1.f, -1.f, -1.f },
        { -1.f, -1.f, -1.f, -1.f, 1.f, -1.f },
        { -1.f, 1.f, -1.f, -1.f, 1.f, 1.f },
        { -1.f, 1.f, 1.f, -1.f, -1.f, 1.f },
        { -1.f, -1.f, 1.f, -1.f, -1.f, -1.f },
        { -1.f, -1.f, -1.f, 1.f, -1.f, -1.f },
        { -1.f, 1.f, -1.f, 1.f, 1.f, -1.f },
        { -1.f, 1.f, 1.f, 1.f, 1.f, 1.f },
        { -1.f, -1.f, 1.f, 1.f, -1.f, 1.f },
    };

    static const FLOAT GKWireCylinder[20][6] =
    {
        { 0.f, -1.f, -1.f, 0.7071f, -0.7071f, -1.f },
        { 0.7071f, -0.7071f, -1.f, 1.f, 0.f, -1.f },
        { 1.f, 0.f, -1.f, 0.7071f, 0.7071f, -1.f },
        { 0.7071f, 0.7071f, -1.f, 0.f, 1.f, -1.f },
        { 0.f, 1.f, -1.f, -0.7071f, 0.7071f, -1.f },
        { -0.7071f, 0.7071f, -1.f, -1.f, 0.f, -1.f },
        { -1.f, 0.f, -1.f, -0.7071f, -0.7071f, -1.f },
        { -0.7071f, -0.7071f, -1.f, 0.f, -1.f, -1.f },
        { 0.f, -1.f, 1.f, 0.7071f, -0.7071f, 1.f },
        { 0.7071f, -0.7071f, 1.f, 1.f, 0.f, 1.f },
        { 1.f, 0.f, 1.f, 0.7071f, 0.7071f, 1.f },
        { 0.7071f, 0.7071f, 1.f, 0.f, 1.f, 1.f },
        { 0.f, 1.f, 1.f, -0.7071f, 0.7071f, 1.f },
        { -0.7071f, 0.7071f, 1.f, -1.f, 0.f, 1.f },
        { -1.f, 0.f, 1.f, -0.7071f, -0.7071f, 1.f },
        { -0.7071f, -0.7071f, 1.f, 0.f, -1.f, 1.f },
        { 0.f, -1.f, -1.f, 0.f, -1.f, 1.f },
        { 0.f, 1.f, -1.f, 0.f, 1.f, 1.f },
        { 1.f, 0.f, -1.f, 1.f, 0.f, 1.f },
        { -1.f, 0.f, -1.f, -1.f, 0.f, 1.f },
    };

    typedef void (*KLineFunc)(const FVector& Start, const FVector& End, FLOAT R, FLOAT G, FLOAT B);

    FVector KTransformPoint(const FLOAT* TM, const FVector& P)
    {
        return FVector(P.X * TM[0] + P.Y * TM[4] + P.Z * TM[8] + TM[12],
            P.X * TM[1] + P.Y * TM[5] + P.Z * TM[9] + TM[13],
            P.X * TM[2] + P.Y * TM[6] + P.Z * TM[10] + TM[14]);
    }

    void KDrawTable(const FLOAT (*Table)[6], INT First, INT Count, const FLOAT* TM, const FVector& Scale, KLineFunc Line)
    {
        for (INT i = First; i < First + Count; i++)
        {
            const FVector From(Table[i][0] * Scale.X, Table[i][1] * Scale.Y, Table[i][2] * Scale.Z);
            const FVector To(Table[i][3] * Scale.X, Table[i][4] * Scale.Y, Table[i][5] * Scale.Z);
            Line(KTransformPoint(TM, From), KTransformPoint(TM, To), 0.f, 0.5f, 1.f);
        }
    }

    // 0x000811a2, with the shape drawers 0x000802d4, 0x00080ab6, 0x00080cb2, 0x000804e6, 0x00080e7b and 0x000810e2
    void KDrawGeometry(McdGeometry* Geometry, const FLOAT* TM, KLineFunc Line)
    {
        switch (Geometry->TypeId & 0xff)
        {
        case 0:
            break;
        case 1:
        {
            const FLOAT Radius = McdSphereGetRadius(reinterpret_cast<McdSphere*>(Geometry));
            KDrawTable(GKWireSphere, 0, 24, TM, FVector(Radius, Radius, Radius), Line);
            break;
        }
        case 2:
        {
            FLOAT X, Y, Z;
            McdBoxGetDimensions(reinterpret_cast<McdBox*>(Geometry), &X, &Y, &Z);
            KDrawTable(GKWireBox, 0, 12, TM, FVector(X * 0.5f, Y * 0.5f, Z * 0.5f), Line);
            break;
        }
        case 4:
        {
            McdCylinder* Cylinder = reinterpret_cast<McdCylinder*>(Geometry);
            const FLOAT Radius = McdSphereGetRadius(reinterpret_cast<McdSphere*>(Geometry));
            // 0x00186e80 is twice the half height, and this halves it again
            const FLOAT HalfHeight = McdCylinderGetHalfHeight(Cylinder);
            KDrawTable(GKWireCylinder, 0, 20, TM, FVector(Radius, Radius, HalfHeight), Line);
            break;
        }
        case 5:
        {
            McdCylinder* Sphyl = reinterpret_cast<McdCylinder*>(Geometry);
            const FLOAT Radius = McdSphereGetRadius(reinterpret_cast<McdSphere*>(Geometry));
            const FLOAT HalfHeight = McdCylinderGetHalfHeight(Sphyl);
            // the sphere's lower half below the body and upper half above it, then the sides
            for (INT i = 0; i < 24; i++)
            {
                if (GKWireSphere[i][2] <= 0.f && GKWireSphere[i][5] <= 0.f)
                {
                    const FVector From(GKWireSphere[i][0] * Radius, GKWireSphere[i][1] * Radius, GKWireSphere[i][2] * Radius - HalfHeight);
                    const FVector To(GKWireSphere[i][3] * Radius, GKWireSphere[i][4] * Radius, GKWireSphere[i][5] * Radius - HalfHeight);
                    Line(KTransformPoint(TM, From), KTransformPoint(TM, To), 0.f, 0.5f, 1.f);
                }
            }
            KDrawTable(GKWireCylinder, 16, 4, TM, FVector(Radius, Radius, HalfHeight), Line);
            for (INT i = 0; i < 24; i++)
            {
                if (GKWireSphere[i][2] >= 0.f && GKWireSphere[i][5] >= 0.f)
                {
                    const FVector From(GKWireSphere[i][0] * Radius, GKWireSphere[i][1] * Radius, GKWireSphere[i][2] * Radius + HalfHeight);
                    const FVector To(GKWireSphere[i][3] * Radius, GKWireSphere[i][4] * Radius, GKWireSphere[i][5] * Radius + HalfHeight);
                    Line(KTransformPoint(TM, From), KTransformPoint(TM, To), 0.f, 0.5f, 1.f);
                }
            }
            break;
        }
        case 7:
        {
            McdConvexMesh* Mesh = reinterpret_cast<McdConvexMesh*>(Geometry);
            // each mesh gets a colour from its own address
            const DWORD Tint = static_cast<DWORD>(reinterpret_cast<PTRINT>(Geometry));
            const FLOAT R = ((Tint >> 16) & 0xff) * (1.f / 255.f);
            const FLOAT G = ((Tint >> 8) & 0xff) * (1.f / 255.f);
            const FLOAT B = (Tint & 0xff) * (1.f / 255.f);
            for (INT f = 0; f < Mesh->Hull.NumFaces; f++)
            {
                const INT Count = McdConvexHullGetFaceEdgeCount(&Mesh->Hull, f);
                for (INT e = 0; e < Count; e++)
                {
                    const FLOAT* A = McdConvexHullGetFaceVertex(&Mesh->Hull, f, e);
                    const FLOAT* C = McdConvexHullGetFaceVertex(&Mesh->Hull, f, (e + 1) % Count);
                    Line(KTransformPoint(TM, FVector(A[0], A[1], A[2])), KTransformPoint(TM, FVector(C[0], C[1], C[2])), R, G, B);
                }
            }
            break;
        }
        case 8:
        {
            McdAggregate* Aggregate = reinterpret_cast<McdAggregate*>(Geometry);
            for (INT i = 0; i < McdAggregateGetElementCount(Aggregate); i++)
            {
                const FLOAT* Element = McdAggregateGetElementTransformPtr(Aggregate, i);
                FLOAT Combined[16];
                for (INT r = 0; r < 4; r++)
                {
                    for (INT c = 0; c < 4; c++)
                    {
                        Combined[r * 4 + c] = TM[c] * Element[r * 4] + TM[4 + c] * Element[r * 4 + 1]
                            + TM[8 + c] * Element[r * 4 + 2] + TM[12 + c] * Element[r * 4 + 3];
                    }
                }
                KDrawGeometry(McdAggregateGetElementGeometry(Aggregate, i), Combined, Line);
            }
            break;
        }
        default:
            MeWarning(0, "KModelDraw: Don't know how to draw this geometry type!\n");
            break;
        }
    }

    // 0x000811fb. the model's shape (1), body axes (2) and transform axes (4).
    void KModelDraw(McdModel* Model, DWORD Flags, KLineFunc Line)
    {
        if (Flags & 1)
            KDrawGeometry(McdModelGetGeometry(Model), McdModelGetTransformPtr(Model), Line);
        if (Flags & 2)
        {
            if (MdtBody* Body = McdModelGetBody(Model))
            {
                const FLOAT* TM = MdtBodyGetTransformPtr(Body);
                const FVector Origin(TM[12], TM[13], TM[14]);
                for (INT i = 0; i < 3; i++)
                {
                    const FVector Axis = FVector(TM[i * 4], TM[i * 4 + 1], TM[i * 4 + 2]) * 0.25f;
                    Line(Origin + Axis, Origin - Axis, 1.f, 0.f, 1.f);
                }
            }
        }
        if (Flags & 4)
        {
            const FLOAT* TM = McdModelGetTransformPtr(Model);
            const FVector Origin(TM[12], TM[13], TM[14]);
            for (INT i = 0; i < 3; i++)
            {
                const FVector Axis = FVector(TM[i * 4], TM[i * 4 + 1], TM[i * 4 + 2]) * 0.25f;
                Line(Origin, Origin + Axis, i == 0 ? 1.f : 0.f, i == 1 ? 1.f : 0.f, i == 2 ? 1.f : 0.f);
            }
        }
    }
}

void KDrawModelDebug(McdModel* Model)
{
    KModelDraw(Model, KGData->Unknown15020, KDrawLine);
}

void KDrawModelShape(McdModel* Model)
{
    KModelDraw(Model, 1, KDrawLine);
}

// 0x0008763d. the collision shapes (show flag 0x8000000) and the mass properties (0x2000).
void UKMeshProps::DrawDebug(FRenderInterface* RI, DWORD ShowFlags)
{
    FLineBatcher Lines(RI, 1);
    const FLOAT Scale = 50.f;
    // the xbox passes a stale pointer as the convex colour; this uses the colour of the other shapes
    const FColor ShapeColor(0xff, 0x7f, 0x00, 0xff);
    const auto ScaledTM = [&](FMatrix TM)
    {
        TM.M[3][0] *= Scale;
        TM.M[3][1] *= Scale;
        TM.M[3][2] *= Scale;
        return TM;
    };
    const auto DrawTable = [&](const FLOAT (*Table)[6], INT Count, const FMatrix& TM, const FVector& Size, const FVector& Offset, FColor Color)
    {
        for (INT i = 0; i < Count; i++)
        {
            const FVector From(Table[i][0] * Size.X + Offset.X, Table[i][1] * Size.Y + Offset.Y, Table[i][2] * Size.Z + Offset.Z);
            const FVector To(Table[i][3] * Size.X + Offset.X, Table[i][4] * Size.Y + Offset.Y, Table[i][5] * Size.Z + Offset.Z);
            Lines.DrawLine(TM.TransformFVector(From), TM.TransformFVector(To), Color);
        }
    };

    if (ShowFlags & 0x8000000)
    {
        const FVector Zero(0.f, 0.f, 0.f);
        for (INT i = 0; i < AggGeom.BoxElems.Num(); i++)
        {
            const FKBoxElem& Box = AggGeom.BoxElems[i];
            DrawTable(GKWireBox, 12, ScaledTM(Box.TM), FVector(Box.X * 0.5f * Scale, Box.Y * 0.5f * Scale, Box.Z * 0.5f * Scale), Zero, ShapeColor);
        }
        for (INT i = 0; i < AggGeom.SphereElems.Num(); i++)
        {
            const FKSphereElem& Sphere = AggGeom.SphereElems[i];
            const FLOAT Radius = Sphere.Radius * Scale;
            DrawTable(GKWireSphere, 24, ScaledTM(Sphere.TM), FVector(Radius, Radius, Radius), Zero, ShapeColor);
        }
        for (INT i = 0; i < AggGeom.CylinderElems.Num(); i++)
        {
            const FKCylinderElem& Cylinder = AggGeom.CylinderElems[i];
            const FLOAT Radius = Cylinder.Radius * Scale;
            DrawTable(GKWireCylinder, 20, ScaledTM(Cylinder.TM), FVector(Radius, Radius, Cylinder.Height * 0.5f * Scale), Zero, ShapeColor);
        }
        for (INT i = 0; i < AggGeom.ConvexElems.Num(); i++)
        {
            const FKConvexElem& Convex = AggGeom.ConvexElems[i];
            const FMatrix TM = ScaledTM(Convex.TM);
            if (Convex.Unknown48.Num() == 0)
            {
                // no planes yet: a small cross on each vertex
                for (INT v = 0; v < Convex.VertexData.Num(); v++)
                {
                    const FVector Point = Convex.VertexData[v] * Scale;
                    Lines.DrawLine(TM.TransformFVector(Point - FVector(5.f, 0.f, 0.f)), TM.TransformFVector(Point + FVector(5.f, 0.f, 0.f)), ShapeColor);
                    Lines.DrawLine(TM.TransformFVector(Point - FVector(0.f, 0.f, 5.f)), TM.TransformFVector(Point + FVector(0.f, 0.f, 5.f)), ShapeColor);
                }
                continue;
            }
            for (INT p = 0; p < Convex.Unknown48.Num(); p++)
            {
                const FPlane& Plane = Convex.Unknown48[p];
                FVector AxisX, AxisY;
                FVector(Plane).FindBestAxisVectors(AxisX, AxisY);
                const FVector Center = FVector(Plane) * Plane.W;
                const FVector X = AxisX * 262144.f;
                const FVector Y = AxisY * 262144.f;
                FPoly Poly;
                Poly.Vertices.AddZeroed(4);
                Poly.Vertices[0] = Center + X + Y;
                Poly.Vertices[1] = Center - X + Y;
                Poly.Vertices[2] = Center - X - Y;
                Poly.Vertices[3] = Center + X - Y;
                for (INT c = 0; c < Convex.Unknown48.Num(); c++)
                {
                    if (c == p)
                        continue;
                    const FPlane& Other = Convex.Unknown48[c];
                    if (!Poly.Split(FVector(0.f, 0.f, 0.f) - FVector(Other), FVector(Other) * Other.W, 0))
                    {
                        Poly.Vertices.Empty();
                        break;
                    }
                }
                const INT Count = Poly.Vertices.Num();
                for (INT v = 0; v < Count; v++)
                    Lines.DrawLine(TM.TransformFVector(Poly.Vertices[v]), TM.TransformFVector(Poly.Vertices[(v + 1) % Count]), ShapeColor);
            }
        }
    }

    if (ShowFlags & 0x2000)
    {
        const FColor MassColor(0xff, 0x00, 0xff, 0xff);
        const FVector Center = CenterOfMass * Scale;
        const FVector Axes[3] = { FVector(12.5f, 0.f, 0.f), FVector(0.f, 12.5f, 0.f), FVector(0.f, 0.f, 12.5f) };
        for (INT a = 0; a < 3; a++)
            Lines.DrawLine(Center + Axes[a], Center - Axes[a], MassColor);
        const FLOAT XX = InertiaTensor[0];
        const FLOAT YY = InertiaTensor[3];
        const FLOAT ZZ = InertiaTensor[5];
        const FVector Size(appSqrt(((ZZ + YY) - XX) * 1.5f) * Scale, appSqrt(((ZZ + XX) - YY) * 1.5f) * Scale, appSqrt(((XX + YY) - ZZ) * 1.5f) * Scale);
        DrawTable(GKWireBox, 12, FMatrix::Identity, Size, Center, MassColor);
    }
}

// the two memory stat sizes FEngineMemStats::Update reads from the karma globals
void KGetMemStatSizes(INT& Size, INT& Size2)
{
    Size = KGData ? KGData->MemStat.Size : 0;
    Size2 = KGData ? KGData->MemStat2.Size : 0;
}

// 0x0007f342. both constraint actors tick before the constraint, once each per level tick.
UBOOL AKConstraint::Tick(FLOAT DeltaTime, ELevelTick TickType)
{
    if (KConstraintActor1 && !KConstraintActor1->bDeleteMe && KConstraintActor1->bTicked != (DWORD)XLevel->Ticked)
        KConstraintActor1->Tick(DeltaTime, TickType);
    if (KConstraintActor2 && !KConstraintActor2->bDeleteMe && KConstraintActor2->bTicked != (DWORD)XLevel->Ticked)
        KConstraintActor2->Tick(DeltaTime, TickType);
    return Super::Tick(DeltaTime, TickType);
}

// 0x00082b7b
void AKActor::Spawned()
{
    if (!KParams && !IsA(AKConstraint::StaticClass()))
    {
        UKarmaParams* Params = static_cast<UKarmaParams*>(StaticConstructObject(UKarmaParams::StaticClass(), GetOuter(), NAME_None, 0, nullptr, GError));
        KParams = Params;
        Params->bHighDetailOnly = 0;
    }
}

// the tail of UStaticMesh::PostLoad 0x000987d9, here because KGData is private to this file. name invented.
void KCacheDefaultStaticMeshGeometry(UStaticMesh* Mesh)
{
    if (!Mesh->KarmaProps || !KAggregateGeomCount(Mesh->KarmaProps->AggGeom) || !KGData || !KGData->Framework || Mesh->KarmaGeometries.Num() != 0)
        return;
    const FVector Scale(1.f, 1.f, 1.f);
    McdGeometry* Geometry = KAggregateGeomInstance(&Mesh->KarmaProps->AggGeom, Scale, KGData->AssetFactory, Mesh->GetName());
    if (!Geometry)
        return;
    Mesh->KarmaScales.AddItem(Scale);
    Mesh->KarmaGeometries.AddItem(Geometry);
    McdGeometryIncrementReferenceCount(Geometry);
}

namespace
{
    typedef void (*FKDrawLineFn)(const FVector& Start, const FVector& End, FLOAT R, FLOAT G, FLOAT B);

    FVector KConstraintPos(MdtConstraint* C, INT Body)
    {
        FVector Out;
        MdtConvertPositionVector(C->Body[Body], C->Frame[Body].Pos, nullptr, &Out.X);
        return Out;
    }

    FVector KConstraintPrimary(MdtConstraint* C, INT Body)
    {
        FVector Out;
        MdtConvertVector(C->Body[Body], C->Frame[Body].Primary, nullptr, &Out.X);
        return Out;
    }

    FVector KConstraintOrthogonal(MdtConstraint* C, INT Body)
    {
        FVector Out;
        MdtConvertVector(C->Body[Body], C->Frame[Body].Orthogonal, nullptr, &Out.X);
        return Out;
    }

    FVector KRotateAbout(const FVector& V, const FVector& Axis, FLOAT Angle)
    {
        const FLOAT S = sinf(Angle * 0.5f);
        const FLOAT C = cosf(Angle * 0.5f);
        const FVector Q(Axis.X * S, Axis.Y * S, Axis.Z * S);
        const FLOAT Scale = C * C - (Q.X * Q.X + Q.Y * Q.Y + Q.Z * Q.Z);
        const FLOAT Dot = (Q.Z * V.Z + Q.Y * V.Y + Q.X * V.X) * 2.f;
        const FLOAT C2 = C * 2.f;
        return FVector(
            Q.X * Dot + Scale * V.X + (Q.Y * V.Z - Q.Z * V.Y) * C2,
            Q.Y * Dot + Scale * V.Y + (Q.Z * V.X - Q.X * V.Z) * C2,
            Q.Z * Dot + Scale * V.Z + (Q.X * V.Y - Q.Y * V.X) * C2);
    }

    // 0x0008140c. name invented. Flags are KGData->Unknown15020.
    void KDrawConstraint(MdtConstraint* Constraint, DWORD Flags, FKDrawLineFn Draw)
    {
        if (MdtConstraintDCastBSJoint(Constraint) && (Flags & 0x10))
        {
            for (INT Body = 1; Body >= 0; Body--)
            {
                const FVector P = KConstraintPos(Constraint, Body);
                const FLOAT R = Body ? 1.f : 0.5f;
                Draw(FVector(P.X + 0.25f, P.Y, P.Z), FVector(P.X - 0.25f, P.Y, P.Z), R, R, 1.f);
                Draw(FVector(P.X, P.Y, P.Z + 0.25f), FVector(P.X, P.Y, P.Z - 0.25f), R, R, 1.f);
            }
        }

        if (MdtHinge* Hinge = MdtConstraintDCastHinge(Constraint))
        {
            FVector Pos;
            MdtConstraintGetPosition(Constraint, &Pos.X);
            const FVector Axis = KConstraintPrimary(Constraint, 1);
            if (Flags & 0x10)
            {
                Draw(FVector(Axis.X * 0.25f + Pos.X, Axis.Y * 0.25f + Pos.Y, Axis.Z * 0.25f + Pos.Z),
                     FVector(Pos.X - Axis.X * 0.25f, Pos.Y - Axis.Y * 0.25f, Pos.Z - Axis.Z * 0.25f), 1.f, 1.f, 1.f);
            }
            MdtLimit* Limit = MdtHingeGetLimit(Hinge);
            if ((Flags & 0x20) && Limit->Limited)
            {
                const FVector Ortho1 = KConstraintOrthogonal(Constraint, 1) * 0.5f;
                const FVector Ortho0 = KConstraintOrthogonal(Constraint, 0) * 0.5f;
                Draw(Pos, FVector(Ortho0.X + Pos.X, Ortho0.Y + Pos.Y, Ortho0.Z + Pos.Z), 1.f, 0.f, 1.f);
                const FLOAT Upper = MdtSingleLimitGetStop(MdtLimitGetUpperLimit(Limit));
                Draw(Pos, KRotateAbout(Ortho1, Axis, Upper) + Pos, 1.f, 0.f, 0.f);
                const FLOAT Lower = MdtSingleLimitGetStop(MdtLimitGetLowerLimit(Limit));
                Draw(Pos, KRotateAbout(Ortho1, Axis, Lower) + Pos, 0.f, 0.f, 1.f);
            }
        }

        if (MdtConstraint* Group = MdtConstraintDCastContactGroup(Constraint))
        {
            if (Flags & 0x100)
            {
                MdtContactGroup* ContactGroup = reinterpret_cast<MdtContactGroup*>(Group);
                for (MdtContact* C = MdtContactGroupGetFirstContact(ContactGroup); C; C = MdtContactGroupGetNextContact(ContactGroup, C))
                    KDrawConstraint(&C->Base, Flags, Draw);
            }
        }

        if (MdtConstraint* AsContact = MdtConstraintDCastContact(Constraint))
        {
            if (Flags & 0x100)
            {
                MdtContact* Contact = reinterpret_cast<MdtContact*>(AsContact);
                const FVector P(Contact->Position[0], Contact->Position[1], Contact->Position[2]);
                const FLOAT Length = Contact->Penetration * 40.f;
                Draw(P, FVector(Contact->Normal[0] * Length + P.X, Contact->Normal[1] * Length + P.Y, Contact->Normal[2] * Length + P.Z), 1.f, 0.f, 0.f);
                if (Contact->Params.Options & 1)
                    Draw(FVector(Contact->Direction[0] * 0.5f + P.X, Contact->Direction[1] * 0.5f + P.Y, Contact->Direction[2] * 0.5f + P.Z), P, 1.f, 1.f, 0.f);
            }
        }

        if (MdtConeLimit* Cone = MdtConstraintDCastConeLimit(Constraint))
        {
            if (Flags & 0x20)
            {
                const FVector Primary = KConstraintPrimary(Constraint, 1);
                const FVector Ortho = KConstraintOrthogonal(Constraint, 1);
                const FVector Third(Primary.Y * Ortho.Z - Primary.Z * Ortho.Y, Primary.Z * Ortho.X - Primary.X * Ortho.Z, Primary.X * Ortho.Y - Primary.Y * Ortho.X);
                FVector Pos;
                MdtConstraintGetPosition(Constraint, &Pos.X);
                const FVector Body0 = KConstraintPrimary(Constraint, 0);
                Draw(Pos, FVector(Body0.X + Pos.X, Body0.Y + Pos.Y, Body0.Z + Pos.Z), 1.f, 0.f, 1.f);

                const FLOAT SinAngle = sinf(Cone->ConeAngle);
                FVector Last(0.f, 0.f, 0.f);
                for (INT i = 0; i < 0x3e; i += 2)
                {
                    const FLOAT A = cosf(i * 0.10471967f) * SinAngle * 0.5f;
                    const FLOAT B = sinf(i * 0.10471967f) * SinAngle * 0.5f;
                    const FVector Ring(Third.X * B + Ortho.X * A + Primary.X * 0.5f + Pos.X,
                                       Third.Y * B + Ortho.Y * A + Primary.Y * 0.5f + Pos.Y,
                                       Third.Z * B + Ortho.Z * A + Primary.Z * 0.5f + Pos.Z);
                    Draw(Pos, Ring, 0.f, 1.f, 1.f);
                    if (i != 0)
                        Draw(Last, Ring, 0.f, 1.f, 1.f);
                    Last = Ring;
                }
            }
        }
    }
}

// 0x0008af8a. name invented. draws every enabled constraint of the level's karma world.
void KDrawLevelConstraints(ULevel* Level)
{
    if (!Level->KarmaWorld)
        return;
    // port: with no debug draw flags nothing is drawn, so the walk over every enabled constraint is skipped
    if (!KGData->Unknown15020)
        return;
    MeDict* Dict = &Level->KarmaWorld->EnabledConstraints;
    for (MeDictNode* Node = MeDictFirst(Dict); Node; Node = MeDictNext(Dict, Node))
        KDrawConstraint(static_cast<MdtConstraint*>(Node->Data), KGData->Unknown15020, KDrawLine);
}
