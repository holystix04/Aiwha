#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include "UnRenderUtil.h"
#include "UnRender.h"
#include "UnNetBunch.h"
#include "FConfigCacheIni.h"

// port: the position corrections a client has received, for the test aids (PortNetTest.cpp)
INT GPortPositionAdjusts = 0;

static const DWORD MAX_NET_CHANNELS = 1023;

// 0x000c1c37
static UActorChannel* FindActorChannel(UNetConnection* Connection, AActor* Actor)
{
    UActorChannel** Found = Connection->ActorChannels.Find(Actor);
    return Found ? *Found : nullptr;
}

// 0x000541b6
UBOOL UPackageMapLevel::CanSerializeObject(UObject* Obj)
{
    AActor* Actor = Cast<AActor>(Obj);
    if (Actor && !Actor->bStatic && !Actor->bNoDelete)
        return FindActorChannel(Connection, Actor) != nullptr;
    return 1;
}

// 0x00054203
UBOOL UPackageMapLevel::SerializeObject(FArchive& Ar, UClass* Class, UObject*& Obj)
{
    DWORD Index = 0;
    if (Ar.IsLoading())
    {
        Obj = nullptr;
        BYTE bActor = 0;
        Ar.SerializeBits(&bActor, 1);
        if (bActor)
        {
            Ar.SerializeInt(Index, MAX_NET_CHANNELS);
            if (!Index)
            {
                Obj = nullptr;
                return 1;
            }
            if (!Ar.IsError() && Index < MAX_NET_CHANNELS)
            {
                UChannel* Channel = Connection->Channels[Index];
                if (Channel && Channel->ChType == 2 && !Channel->Closing)
                    Obj = ((UActorChannel*)Channel)->Actor;
            }
        }
        else
        {
            Ar.SerializeInt(Index, GetMaxObjectIndex());
            if (!Ar.IsError())
                Obj = IndexToObject(Index, 1);
        }
        if (Obj && Class && !Obj->IsA(Class))
        {
            GLog->Logf(TEXT("Forged object: got %s, expecting %s"), Obj->GetFullName(), Class->GetFullName());
            Obj = nullptr;
        }
        return 1;
    }

    AActor* Actor = Cast<AActor>(Obj);
    if (Actor && !Actor->bStatic && !Actor->bNoDelete)
    {
        BYTE bActor = 1;
        Ar.SerializeBits(&bActor, 1);
        UActorChannel* Channel = FindActorChannel(Connection, Actor);
        UBOOL bMapped = 0;
        if (Channel)
        {
            Index = Channel->ChIndex;
            bMapped = Channel->OpenAcked;
        }
        Ar.SerializeInt(Index, MAX_NET_CHANNELS);
        return bMapped;
    }
    if (Obj && (Index = ObjectToIndex(Obj)) != (DWORD)INDEX_NONE)
    {
        BYTE bActor = 0;
        Ar.SerializeBits(&bActor, 1);
        Ar.SerializeInt(Index, GetMaxObjectIndex());
        return 1;
    }
    // an unmapped object writes the failed index truncated to the channel range, as the xbox does
    BYTE bActor = 1;
    Ar.SerializeBits(&bActor, 1);
    Ar.SerializeInt(Index, MAX_NET_CHANNELS);
    return 1;
}

// 0x00058bdd
FString UChannel::Describe()
{
    return FString(TEXT("State=")) + (Closing ? TEXT("closing") : TEXT("open"));
}

// 0x00058c4b
FString UControlChannel::Describe()
{
    return FString(TEXT("Text ")) + UChannel::Describe();
}

// 0x00058cce
FString UActorChannel::Describe()
{
    if (!Closing && Actor)
        return FString::Printf(TEXT("Actor=%s (Role=%i RemoteRole=%i) "), Actor->GetFullName(), Actor->Role, Actor->RemoteRole) + UChannel::Describe();
    return FString(TEXT("Actor=None ")) + UChannel::Describe();
}

// 0x00058df6
FString UFileChannel::Describe()
{
    const FPackageInfo& Info = Connection->PackageMap->List[PackageIndex];
    const INT Transferred = !OpenedLocally ? SentData : (Download ? Download->Transfered : 0);
    const TCHAR* Filename = !OpenedLocally ? SrcFilename : (Download ? Download->TempFilename : TEXT(""));
    return FString::Printf(TEXT("File='%s', %s=%i/%i "), Filename, OpenedLocally ? TEXT("Received") : TEXT("Sent"), Transferred, Info.FileSize) + UChannel::Describe();
}

UBOOL GetShadowDrawnLight(UShadowBitmapMaterial* Texture, INT& FOV, FVector& Direction, FLOAT& Distance);

// 0x0011b911
static void UpdateShadowProjector(AShadowProjector* Shadow)
{
    // port: a projector already destroyed is left alone. a pawn whose shadows are turned off destroys its projector
    // but keeps the reference until the level's cleanup; turned on again before that, its script sets the dead
    // projector up again, and the attach below would put it back in the level's projector list, which still points
    // at it once the cleanup frees it. the xbox and the pc (engine 0x104fc230) have no such test.
    if (Shadow->bDeleteMe)
        return;
    AActor* ShadowActor = Shadow->ShadowActor;
    if (!ShadowActor || ShadowActor->bHidden)
        return;
    UShadowBitmapMaterial* Texture = Shadow->ShadowTexture;
    if (!Texture || !Shadow->bShadowActive || !(Shadow->LightDistance > 0.f))
        return;

    APawn* Pawn = Cast<APawn>(ShadowActor);
    if (Texture->Invalid || (Pawn && Pawn->IsDead()))
    {
        // the xbox calls the virtual Destroy on the live projector here, then detaches
        Shadow->Destroy();
        Shadow->Detach(1);
        return;
    }

    const INT ShadowLength = GEngine->Client->ShadowLength;
    if (ShadowLength > 0)
        Shadow->MaxTraceDistance = ShadowLength;

    // the matrix is computed and never read on the xbox
    if (ShadowActor->DrawType == 2 && ShadowActor->MeshInstance)
        ShadowActor->MeshInstance->MeshToWorld();
    else
        ShadowActor->LocalToWorld();

    const FSphere Bounds = ShadowActor->GetPrimitive()->GetRenderBoundingSphere(ShadowActor);
    if (!(Shadow->LightDistance >= 300.f))
        Shadow->LightDistance = 300.f;
    const INT NewFOV = (INT)(atan2(Bounds.W + Bounds.W, Shadow->LightDistance) * 57.29577791868205 + 5.0);

    // port: the projector takes the light its current image was drawn from (GetShadowDrawnLight); the newest goes to
    // the texture for its next drawing. the xbox projected with the newest at once.
    INT DrawnFOV = NewFOV;
    FVector DrawnDirection = Shadow->LightDirection;
    FLOAT DrawnDistance = Shadow->LightDistance;
    GetShadowDrawnLight(Texture, DrawnFOV, DrawnDirection, DrawnDistance);
    Shadow->FOV = DrawnFOV;
    Shadow->SetLocation(ShadowActor->Location, 0);
    Shadow->SetRotation((-DrawnDirection).Rotation());
    Shadow->SetDrawScale((FLOAT)(tan(DrawnFOV * 0.008726646192371845f) * DrawnDistance / (Texture->USize * 0.5f)));

    Texture->Dirty = 1;
    Texture->CullDistance = Shadow->CullDistance;
    Texture->ShadowActor = ShadowActor;
    Texture->LightDirection = Shadow->LightDirection.SafeNormal();
    Texture->LightDistance = Shadow->LightDistance;
    Texture->LightFOV = (FLOAT)NewFOV;
    Texture->ShadowDarkness = (BYTE)(INT)(Shadow->ShadowIntensity * 255.f);

    if (!Shadow->RenderInfo)
        Shadow->Attach();
    Shadow->UpdateAttachment();
}

// 0x0002c264
void AShadowProjector::execUpdateShadow(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    UpdateShadowProjector(this);
}

UBOOL FluidCanSimulate(AFluidSurfaceInfo* Fluid)
{
    if (!Fluid->XLevel)
        return 1;
    ALevelInfo* LevelInfo = static_cast<ALevelInfo*>(Fluid->XLevel->Actors[0]);
    return !LevelInfo || LevelInfo->PhysicsDetailLevel != 0;
}

// 0x000a0db9. a hex grid offsets odd columns by half a cell and squeezes the rows.
static FVector FluidGetVertexPosLocal(AFluidSurfaceInfo* Fluid, INT X, INT Y)
{
    FVector Result;
    if (Fluid->FluidGridType == 1)
    {
        Result.X = X * Fluid->FluidGridSpacing + Fluid->FluidOrigin.X;
        if (X & 1)
            Result.X += Fluid->FluidGridSpacing * 0.5f;
        Result.Y = Y * Fluid->FluidGridSpacing * 0.8660249710083008f + Fluid->FluidOrigin.Y;
    }
    else
    {
        Result.X = X * Fluid->FluidGridSpacing + Fluid->FluidOrigin.X;
        Result.Y = Y * Fluid->FluidGridSpacing + Fluid->FluidOrigin.Y;
    }
    Result.Z = Fluid->FluidOrigin.Z;
    return Result;
}

// 0x000a0e5e
static void FluidGetNearestIndex(AFluidSurfaceInfo* Fluid, const FVector& Position, INT& X, INT& Y)
{
    const FVector Local = Fluid->WorldToLocal().TransformFVector(Position);
    X = appRound((Local.X - Fluid->FluidOrigin.X) / Fluid->FluidGridSpacing);
    if (X < 0)
        X = 0;
    else if (Fluid->FluidXSize - 1 <= X)
        X = Fluid->FluidXSize - 1;

    const FLOAT RowSpacing = Fluid->FluidGridType == 1 ? Fluid->FluidGridSpacing * 0.8660249710083008f : Fluid->FluidGridSpacing;
    Y = appRound((Local.Y - Fluid->FluidOrigin.Y) / RowSpacing);
    if (Y < 0)
        Y = 0;
    else if (Fluid->FluidYSize - 1 <= Y)
        Y = Fluid->FluidYSize - 1;
}

// 0x000a235b. border vertices and clamped vertices do not move.
void FluidPlingVertex(AFluidSurfaceInfo* Fluid, INT X, INT Y, FLOAT Strength)
{
    if (!FluidCanSimulate(Fluid))
        return;
    if (X <= 0 || X > Fluid->FluidXSize - 2 || Y <= 0 || Y > Fluid->FluidYSize - 2)
        return;
    const INT Index = X + Fluid->FluidXSize * Y;
    if (Fluid->ClampBitmap[Index >> 5] & (1 << (Index & 31)))
        return;
    TArray<FLOAT>& Verts = Fluid->LatestVerts ? Fluid->Verts0 : Fluid->Verts1;
    Verts[Index] += (1.f / Fluid->UpdateRate) * Strength;
}

// 0x000a251a
void FluidPling(AFluidSurfaceInfo* Fluid, const FVector& Position, FLOAT Strength, FLOAT Radius)
{
    if (!FluidCanSimulate(Fluid))
        return;

    INT CenterX, CenterY;
    FluidGetNearestIndex(Fluid, Position, CenterX, CenterY);
    const FVector Local = Fluid->WorldToLocal().TransformFVector(Position);
    if (!(Radius > 0.01f))
    {
        FluidPlingVertex(Fluid, CenterX, CenterY, Strength);
        return;
    }

    const INT ReachX = appCeil(Radius / Fluid->FluidGridSpacing);
    const FLOAT RowSpacing = Fluid->FluidGridType == 1 ? Fluid->FluidGridSpacing * 0.8660249710083008f : Fluid->FluidGridSpacing;
    const INT ReachY = appCeil(Radius / RowSpacing);
    const FLOAT RadiusSquared = Radius * Radius;
    for (INT Y = CenterY - ReachY; Y <= CenterY + ReachY; Y++)
    {
        for (INT X = CenterX - ReachX; X <= CenterX + ReachX; X++)
        {
            const FVector Vertex = FluidGetVertexPosLocal(Fluid, X, Y);
            const FLOAT DistSquared = (Vertex.X - Local.X) * (Vertex.X - Local.X) + (Vertex.Y - Local.Y) * (Vertex.Y - Local.Y);
            if (RadiusSquared > DistSquared)
                FluidPlingVertex(Fluid, X, Y, (appSqrt(RadiusSquared - DistSquared) / Radius) * Strength);
        }
    }
}

// 0x000a2839
void AFluidSurfaceInfo::execPling(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, Position);
    P_GET_FLOAT(Strength);
    P_GET_FLOAT(Radius);
    P_FINISH;
    FluidPling(this, Position, Strength, Radius);
}

// 0x000af666
static void PlayerCalcView(APlayerController* Player, AActor*& ViewActor, FVector& CameraLocation, FRotator& CameraRotation)
{
    struct { AActor* ViewActor; FVector CameraLocation; FRotator CameraRotation; } Parms;
    static FName NAME_PlayerCalcView(TEXT("PlayerCalcView"), FNAME_Intrinsic);
    Parms.ViewActor = ViewActor;
    Parms.CameraLocation = CameraLocation;
    Parms.CameraRotation = CameraRotation;
    Player->ProcessEvent(Player->FindFunctionChecked(NAME_PlayerCalcView), &Parms);
    ViewActor = Parms.ViewActor;
    CameraLocation = Parms.CameraLocation;
    CameraRotation = Parms.CameraRotation;
}

// 0x000dc9c0
static void CanvasDrawActor(UCanvas* Canvas, AActor* Actor, UBOOL Wireframe, UBOOL ClearZ, FLOAT DisplayFOV)
{
    if (Canvas->pCanvasUtil)
        Canvas->pCanvasUtil->Flush();
    if (!Actor)
        return;

    UViewport* Viewport = Canvas->Viewport;
    AActor* ViewActor = Viewport->Actor;
    FVector CameraLocation = Viewport->Actor->Location;
    FRotator CameraRotation = Viewport->Actor->Rotation;
    PlayerCalcView(Viewport->Actor, ViewActor, CameraLocation, CameraRotation);

    const INT OldRendMap = Viewport->Actor->RendMap;
    if (Wireframe)
        Viewport->Actor->RendMap = 1;
    if (ClearZ)
        Viewport->RI->Clear(0, FColor(0, 0, 0, 255), 1, 1.f, 0, 0);

    FActorSceneNode Node(Viewport, &Viewport->RenderTarget, Actor, ViewActor, CameraLocation, CameraRotation, DisplayFOV, 0);
    Node.Render(Viewport->RI);
    Viewport->Actor->RendMap = OldRendMap;
}

// 0x000dcada
void UCanvas::execDrawActor(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, Actor);
    P_GET_UBOOL(Wireframe);
    P_GET_UBOOL_OPTX(ClearZ, 0);
    P_GET_FLOAT_OPTX(DisplayFOV, Viewport->Actor->FovAngle);
    P_FINISH;
    CanvasDrawActor(this, Actor, Wireframe, ClearZ, DisplayFOV);
}

// 0x000db457. the last parameter is read and not used.
void UCanvas::execDrawPortal(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(X);
    P_GET_INT(Y);
    P_GET_INT(Width);
    P_GET_INT(Height);
    P_GET_OBJECT(AActor, CamActor);
    P_GET_STRUCT(FVector, CamLocation);
    P_GET_STRUCT(FRotator, CamRotation);
    P_GET_INT_OPTX(FOV, 90);
    P_GET_UBOOL_OPTX(Unused, 1);
    P_FINISH;

    FRenderInterface* RI = Viewport->RI;
    RI->PushState(0x8000000e);
    const FLOAT OldFovAngle = Viewport->Actor->FovAngle;
    {
        FCanvasUtil CanvasUtil(&Viewport->RenderTarget, RI);
        CanvasUtil.DrawTile((FLOAT)X, (FLOAT)Y, (FLOAT)(X + Width), (FLOAT)(Y + Height), 0.f, 0.f, 0.f, 0.f, 1.f, nullptr, FColor(0, 0, 0, 255));
    }
    RI->SetViewport(X, Y, Width, Height);
    FCameraSceneNode Node(Viewport, &Viewport->RenderTarget, CamActor, CamLocation, CamRotation, (FLOAT)FOV, 0);
    Viewport->Actor->FovAngle = (FLOAT)FOV;
    Node.Render(RI);
    Viewport->Actor->FovAngle = OldFovAngle;
    RI->PopState(0);
}

// a camera view for a scripted texture. xbox vtable 0x003d8c3c.
class FScriptedTextureSceneNode : public FCameraSceneNode
{
public:
    // 0x000c8e2f
    FScriptedTextureSceneNode(UViewport* InViewport, FRenderTarget* InRenderTarget, AActor* CameraActor, const FVector& CameraLocation,
        const FRotator& CameraRotation, FLOAT CameraFOV)
        : FCameraSceneNode(InViewport, InRenderTarget, CameraActor, CameraLocation, CameraRotation, CameraFOV, 0)
    {
    }
    // 0x000c8e5f
    FSceneNode* GetLodSceneNode() override
    {
        return Viewport->Unknown184 ? reinterpret_cast<FSceneNode*>(static_cast<PTRINT>(Viewport->Unknown184)) : this;
    }
};

// xbox vtable 0x003d8c88. takes its size and revision from the texture it draws.
class FScriptedTextureTarget : public FAuxRenderTarget
{
public:
    UScriptedTexture* Owner; // 0x14

    // 0x000c8ec4
    explicit FScriptedTextureTarget(UScriptedTexture* InOwner)
        : FAuxRenderTarget(InOwner->USize, InOwner->VSize, 5, 0, 0), Owner(InOwner)
    {
        Revision = Owner->Revision;
    }

    // 0x000c8f28
    INT GetRevision() override { return Owner->Revision; }
    // 0x000c8f32
    INT GetWidth() override { return Owner->USize; }
    // 0x000c8f39
    INT GetHeight() override { return Owner->VSize; }
    // TC_Wrap on the xbox table
    BYTE GetUClamp() override { return 0; }
    BYTE GetVClamp() override { return 0; }
};

// 0x000c91f7
UBitmapMaterial* UScriptedTexture::Get(DOUBLE Time, UViewport* Viewport)
{
    if (!RenderTarget)
        RenderTarget = new FScriptedTextureTarget(this);

    if (!Viewport->RenDev->ResourceCached(RenderTarget->CacheId))
        Revision++;

    if (Revision != OldRevision && USize > 0 && VSize > 0)
    {
        RenderViewport = Viewport;
        OldRevision = Revision;
        FRenderInterface* RI = RenderViewport->RI;
        RI->PushState(0x8000000e);
        RI->SetRenderTarget(RenderTarget, 1);
        RI->Clear(1, FColor(0, 0, 0, 0), 1, 1.f, 1, 0);
        if (Client)
        {
            // 0x000c8e6f. script event RenderTexture on the client.
            UScriptedTexture* Parms = this;
            static FName NAME_RenderTexture(TEXT("RenderTexture"), FNAME_Intrinsic);
            Client->ProcessEvent(Client->FindFunctionChecked(NAME_RenderTexture), &Parms);
        }
        else
        {
            FCanvasUtil Canvas(RenderTarget, RI);
            const FLOAT V2 = static_cast<FLOAT>(DefaultMaterial->MaterialVSize());
            const FLOAT U2 = static_cast<FLOAT>(DefaultMaterial->MaterialUSize());
            Canvas.DrawTile(0.f, 0.f, static_cast<FLOAT>(USize), static_cast<FLOAT>(VSize), 0.f, 0.f, U2, V2, 0.f,
                DefaultMaterial, FColor(255, 255, 255, 128));
            UFont* Font = static_cast<UFont*>(UObject::StaticFindObjectChecked(UFont::StaticClass(), ANY_PACKAGE, TEXT("DefaultFont"), 0));
            const INT TextWidth = Canvas.DrawString(0, 0, TEXT("Detached client"), Font, FColor(0, 0, 0, 0));
            Canvas.DrawString(static_cast<INT>(USize * 0.5f - TextWidth * 0.5f), static_cast<INT>(VSize * 0.5f - 8.f),
                TEXT("Detached client"), Font, FColor(0, 0, 0, 255));
        }
        RI->PopState(0);
        RenderViewport = nullptr;
    }
    return this;
}

// 0x000c974b. the last parameter is read and not used.
void UScriptedTexture::execDrawPortal(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(X);
    P_GET_INT(Y);
    P_GET_INT(Width);
    P_GET_INT(Height);
    P_GET_OBJECT(AActor, CamActor);
    P_GET_STRUCT(FVector, CamLocation);
    P_GET_STRUCT(FRotator, CamRotation);
    P_GET_INT_OPTX(FOV, 90);
    P_GET_UBOOL_OPTX(Unused, 1);
    P_FINISH;

    static UProxyBitmapMaterial* BlackProxy = nullptr;
    static UFinalBlend* BlackBlend = nullptr;

    FRenderInterface* RI = RenderViewport->RI;
    RI->PushState(0x8000000e);
    FLOAT& FovAngle = RenderViewport->Actor->FovAngle;
    const FLOAT OldFovAngle = FovAngle;
    FovAngle = (FLOAT)FOV;

    if (!BlackProxy)
    {
        BlackProxy = static_cast<UProxyBitmapMaterial*>(UObject::StaticConstructObject(UProxyBitmapMaterial::StaticClass()));
        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&BlackProxy));
        static FSolidColorTexture BlackTexture(FColor(0, 0, 0, 255));
        BlackProxy->SetTextureInterface(&BlackTexture);
    }
    if (!BlackBlend)
    {
        BlackBlend = static_cast<UFinalBlend*>(UObject::StaticConstructObject(UFinalBlend::StaticClass()));
        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&BlackBlend));
        BlackBlend->Material = BlackProxy;
        BlackBlend->FrameBufferBlending = 7;
        BlackBlend->ZWrite = 1;
        BlackBlend->ZTest = 0;
    }

    {
        FCanvasUtil CanvasUtil(RenderTarget, RI);
        CanvasUtil.DrawTile((FLOAT)X, (FLOAT)Y, (FLOAT)(X + Width), (FLOAT)(Y + Height), 0.f, 0.f, 0.f, 0.f, 1.f, BlackBlend, FColor(0, 0, 0, 255));
    }
    RI->SetViewport(X, Y, Width, Height);
    FScriptedTextureSceneNode Node(RenderViewport, RenderTarget, CamActor, CamLocation, CamRotation, (FLOAT)FOV);
    Node.Render(RI);
    FovAngle = OldFovAngle;
    RI->PopState(0);
}

static UViewport* InteractionViewport(UInteraction* Interaction)
{
    if (Interaction->ViewportOwner)
        return static_cast<UViewport*>(Interaction->ViewportOwner);
    return Interaction->Master->Client->Viewports[0];
}

// 0x000ca76c
void UInteraction::execWorldToScreen(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, WorldLoc);
    UViewport* Viewport = InteractionViewport(this);
    APlayerController* Player = Viewport->Actor;
    P_GET_STRUCT_OPTX(FVector, CamLoc, Player->Location);
    P_GET_STRUCT_OPTX(FRotator, CamRot, Player->Rotation);
    P_FINISH;

    AActor* ViewActor = nullptr;
    PlayerCalcView(Player, ViewActor, CamLoc, CamRot);
    FCameraSceneNode Node(Viewport, &Viewport->RenderTarget, ViewActor, CamLoc, CamRot, Player->FovAngle, 0);
    FCanvasUtil CanvasUtil(&Viewport->RenderTarget, Viewport->RI);
    const FPlane Projected = Node.Project(WorldLoc);
    *(FVector*)Result = CanvasUtil.ScreenToCanvas.TransformFVector(FVector(Projected.X, Projected.Y, Projected.Z));
}

// 0x000ca943. returns the offset from the camera to the canvas point deprojected onto the near plane.
void UInteraction::execScreenToWorld(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, ScreenLoc);
    UViewport* Viewport = InteractionViewport(this);
    APlayerController* Player = Viewport->Actor;
    P_GET_STRUCT_OPTX(FVector, CamLoc, Player->Location);
    P_GET_STRUCT_OPTX(FRotator, CamRot, Player->Rotation);
    P_FINISH;

    AActor* ViewActor = nullptr;
    PlayerCalcView(Player, ViewActor, CamLoc, CamRot);
    FCameraSceneNode Node(Viewport, &Viewport->RenderTarget, ViewActor, CamLoc, CamRot, Player->FovAngle, 0);
    FCanvasUtil CanvasUtil(&Viewport->RenderTarget, Viewport->RI);
    const FVector Screen = CanvasUtil.CanvasToScreen.TransformFVector(ScreenLoc);
    // pc (engine 0x1043cef0): w is the NEAR_CLIPPING_PLANE global, 10 unless the d3d driver's NEARCLIP command
    // changed it. the xbox's (0x000ca943) is the constant 10.
    const FVector World = Node.Deproject(FPlane(Screen.X, Screen.Y, Screen.Z, 10.f));
    // both builds work out the offset's normal and throw it away: the offset is returned as it is.
    *(FVector*)Result = World - CamLoc;
}

// package still has to be fetched
static const DWORD PKG_Need = 0x8000;

static void PendingClientMessage(APlayerController* Player, const FString& Message, FName Type);

// 0x00058771
UPendingLevel::UPendingLevel(UEngine* InEngine, const FURL& InURL)
{
    Engine = InEngine;
    URL = InURL;
}

// 0x000587b2
UNetPendingLevel::UNetPendingLevel(UEngine* InEngine, const FURL& InURL)
    : UPendingLevel(InEngine, InURL)
{
    Error = TEXT("");

    NetDriver = nullptr;
    UClass* DriverClass = StaticLoadClass(UNetDriver::StaticClass(), nullptr, TEXT("ini:Engine.Engine.NetworkDevice"), nullptr, LOAD_NoFail, nullptr);
    NetDriver = static_cast<UNetDriver*>(StaticConstructObject(DriverClass, GetTransientPackage(), NAME_None, 0, nullptr, GError, nullptr));
    if (NetDriver->InitConnect(this, URL, Error))
    {
        UNetConnection* Connection = NetDriver->ServerConnection;
        if (URL.HasOption(TEXT("GETMAPFILE")))
            Connection->Logf(TEXT("GETMAPFILE"));
        else
            Connection->Logf(TEXT("HELLO REVISION=0 MINVER=%i VER=%i"), ENGINE_MIN_NET_VERSION, ENGINE_VERSION);
        Connection->FlushNet();
    }
    else
    {
        delete NetDriver;
        NetDriver = nullptr;
    }
}

// 0x00052eb0
void UNetPendingLevel::Destroy()
{
    ULevelBase::Destroy();
    Engine->Client->PendingToBeDestroyed(this);
}

// 0x00052e81
void UNetPendingLevel::SendJoin()
{
    SentJoin = 1;
    NetDriver->ServerConnection->Logf(TEXT("JOIN"));
    NetDriver->ServerConnection->FlushNet();
}

// 0x00052e2c
UBOOL UNetPendingLevel::TrySkipFile()
{
    UDownload* Download = NetDriver->ServerConnection->Download;
    return Download && Download->TrySkipFile();
}

// 0x00052e57
UBOOL UNetPendingLevel::NotifySendingFile(UNetConnection* Connection, FGuid GUID)
{
    GLog->Logf(NAME_DevNet, LocalizeError(TEXT("RequestDenied"), TEXT("Engine")));
    return 0;
}

// 0x000588da
void UNetPendingLevel::NotifyReceivedFile(UNetConnection* Connection, INT PackageIndex, const TCHAR* InError, UBOOL Skipped)
{
    FPackageInfo& Info = Connection->PackageMap->List[PackageIndex];
    if (*InError)
    {
        if (Connection->DownloadInfo.Num() < 2)
        {
            if (Error == TEXT(""))
                Error = FString::Printf(LocalizeError(TEXT("DownloadFailed"), TEXT("Engine")), Info.Parent->GetName(), InError);
            return;
        }
        Connection->DownloadInfo.Remove(0, 1);
    }
    else
    {
        Info.PackageFlags &= ~PKG_Need;
        FilesNeeded--;
        if (Skipped)
            Connection->PackageMap->RemovePackage(PackageIndex);
    }
    Connection->ReceiveFile();
}

// 0x00055359
void UNetPendingLevel::Tick(FLOAT DeltaTime)
{
    if (NetDriver)
    {
        if (NetDriver->ServerConnection->State == UNetConnection::USOCK_Closed && Error == TEXT(""))
        {
            Error = LocalizeError(TEXT("ConnectionFailed"), TEXT("Engine"));
            return;
        }
        NetDriver->TickDispatch(DeltaTime);
        NetDriver->TickFlush();
    }
    // pc (engine 0x10567fa0): no more. the xbox then made a new net driver and connected again, up to five
    // times, when the connection asked for it with RETRY_CONNECTION; the pc has no retry.
}

// 0x00058064
void UDemoPlayPendingLevel::NotifyReceivedText(UNetConnection* Connection, const TCHAR* Text)
{
    GLog->Logf(TEXT("DemoPlayPendingLevel received: %s"), Text);
    if (ParseCommand(&Text, TEXT("USES")))
    {
        FPackageInfo& Info = Connection->PackageMap->AddNewPackage();
        TCHAR PackageName[NAME_SIZE] = TEXT("");
        Parse(Text, TEXT("GUID="), Info.Guid);
        Parse(Text, TEXT("GEN="), Info.RemoteGeneration);
        Parse(Text, TEXT("SIZE="), Info.FileSize);
        Info.Unknown20 = Info.FileSize;
        Parse(Text, TEXT("FLAGS="), Info.PackageFlags); // core's Parse for a DWORD (xbox 0x000353ae, pc core)
        Parse(Text, TEXT("PKG="), PackageName, NAME_SIZE);
        Info.Parent = CreatePackage(nullptr, PackageName);
        return;
    }
    if (ParseCommand(&Text, TEXT("WELCOME")))
    {
        FURL DemoURL;
        Parse(Text, TEXT("LEVEL="), DemoURL.Map);

        UBOOL bMissing = 0;
        for (INT i = 0; i < Connection->PackageMap->List.Num(); i++)
        {
            FPackageInfo& Info = Connection->PackageMap->List[i];
            TCHAR Filename[256];
            if (appFindPackageFile(Info.Parent->GetName(), &Info.Guid, Filename))
                continue;

            if (Engine->Client->Viewports.Num())
            {
                FString Message = FString::Printf(TEXT("Warning: missing package '%s' for demo playback"), Info.Parent->GetName());
                PendingClientMessage(Engine->Client->Viewports[0]->Actor, Message, NAME_None);
            }
            if (!bMissing)
            {
                Error = FString::Printf(TEXT("Missing package '%s' for demo playback"), Info.Parent->GetName());
                Connection->State = UNetConnection::USOCK_Closed;
                bMissing = 1;
            }
        }
        if (!bMissing)
        {
            DemoRecDriver->Time = 0;
            Success = 1;
        }
    }
}

// 0x000563b8
static void PendingClientMessage(APlayerController* Player, const FString& Message, FName Type)
{
    static FName NAME_ClientMessage(TEXT("ClientMessage"), FNAME_Intrinsic);
    struct { FString S; FName Type; } Parms;
    Parms.S = Message;
    Parms.Type = Type;
    Player->ProcessEvent(Player->FindFunctionChecked(NAME_ClientMessage), &Parms);
}

// 0x00056485
static void ClientShowSingularMenu(APlayerController* Player, const FString& Menu, const FString& Param)
{
    static FName NAME_ClientShowSingularMenu(TEXT("ClientShowSingularMenu"), FNAME_Intrinsic);
    struct { FString Menu; FString Param; } Parms;
    Parms.Menu = Menu;
    Parms.Param = Param;
    Player->ProcessEvent(Player->FindFunctionChecked(NAME_ClientShowSingularMenu), &Parms);
}

// 0x0005641b
static void ClientSetMissingContent(APlayerController* Player, UBOOL bMissing, const FString& Package)
{
    static FName NAME_ClientSetMissingContent(TEXT("ClientSetMissingContent"), FNAME_Intrinsic);
    struct { UBOOL bMissing; FString Package; } Parms;
    Parms.bMissing = bMissing;
    Parms.Package = Package;
    Player->ProcessEvent(Player->FindFunctionChecked(NAME_ClientSetMissingContent), &Parms);
}

// 0x0005a98f
void UNetPendingLevel::NotifyReceivedText(UNetConnection* Connection, const TCHAR* Text)
{
    if (ParseCommand(&Text, TEXT("UPGRADE")))
    {
        INT RemoteMinVer = 0;
        INT RemoteVer = 0;
        Parse(Text, TEXT("MINVER="), RemoteMinVer);
        Parse(Text, TEXT("VER="), RemoteVer);
        if (ENGINE_VERSION < RemoteMinVer)
            Engine->SetProgress(TEXT(""), TEXT(""), -1.f);
        else
            Engine->SetProgress(LocalizeError(TEXT("ConnectionFailed"), TEXT("Engine")), LocalizeError(TEXT("ServerOutdated"), TEXT("Engine")), 6.f);
    }
    else if (ParseCommand(&Text, TEXT("FAILURE")))
    {
        Engine->SetProgress(TEXT("Rejected By Server"), Text, 10.f);
    }
    else if (ParseCommand(&Text, TEXT("FAILCODE")))
    {
        if (Engine->Client && Engine->Client->Viewports[0] && Engine->Client->Viewports[0]->Console)
        {
            // the xbox strips PASSWORD= from a copy of the url that is then thrown away
            FURL PartialURL(URL);
            for (INT i = PartialURL.Op.Num() - 1; i >= 0; i--)
                if (PartialURL.Op[i].Left(9).Caps() == TEXT("PASSWORD="))
                    PartialURL.Op.Remove(i, 1);
        }
    }
    else if (ParseCommand(&Text, TEXT("USES")))
    {
        FPackageInfo& Info = Connection->PackageMap->AddNewPackage();
        TCHAR PackageName[NAME_SIZE] = TEXT("");
        Parse(Text, TEXT("GUID="), Info.Guid);
        Parse(Text, TEXT("GEN="), Info.RemoteGeneration);
        Parse(Text, TEXT("SIZE="), Info.FileSize);
        Info.Unknown20 = Info.FileSize;
        Parse(Text, TEXT("FLAGS="), Info.PackageFlags); // core's Parse for a DWORD (xbox 0x000353ae, pc core)
        Parse(Text, TEXT("PKG="), PackageName, NAME_SIZE);
        Parse(Text, TEXT("FNAME="), Info.URL);
        Info.Parent = CreatePackage(nullptr, PackageName);
    }
    else if (ParseCommand(&Text, TEXT("USERFLAG")))
    {
        Connection->UserFlags = appAtoi(Text);
    }
    else if (ParseCommand(&Text, TEXT("BADCDKEY")))
    {
        GLog->Logf(TEXT("Got BADCDKEY"));
    }
    else if (ParseCommand(&Text, TEXT("CHALLENGE")))
    {
        INT Stats = 0;
        INT Sec = 1;
        Parse(Text, TEXT("VER="), Connection->NegotiatedVer);
        Parse(Text, TEXT("CHALLENGE="), Connection->Challenge);
        Parse(Text, TEXT("STATS="), Stats);
        Parse(Text, TEXT("SEC="), Sec);
        UGameEngine* GameEngine = CastChecked<UGameEngine>(Engine);
        GameEngine->bCheatProtection = Sec & 1;

        // pc (engine 0x105738b0): without the server's address, so the login line starts at the map
        FURL PartialURL(URL);
        PartialURL.Host = TEXT("");
        // copies of the url have a game= option removed from the original
        for (INT i = URL.Op.Num() - 1; i >= 0; i--)
            if (URL.Op[i].Left(5) == TEXT("game="))
                URL.Op.Remove(i, 1);

        APlayerController* Player = Engine->Client->Viewports[0]->Actor;
        if (UNetDriver::GetNetworkState() == 2)
        {
            FString Tag(Player->Gamertag);
            for (TCHAR* C = const_cast<TCHAR*>(*Tag); *C; C++)
                if (*C == TEXT(' '))
                    *C = TEXT('_');
            PartialURL.AddOption(*FString::Printf(TEXT("XGAMERTAG=%s"), *Tag));
            PartialURL.AddOption(*FString::Printf(TEXT("XUID=%s"), *Player->xuid));
            PartialURL.AddOption(*FString::Printf(TEXT("SKILL=%d"), Player->Skill));
            GLog->Logf(TEXT("Adding gamertag/xuid to CHALLENGE response: %s/%s"), *Tag, *Player->xuid);
        }
        if (Player->CustomizedClass != TEXT(""))
            PartialURL.AddOption(*FString::Printf(TEXT("CLASS=%s"), *Player->CustomizedClass));

        NetDriver->ServerConnection->Logf(TEXT("NETSPEED %i"), Connection->CurrentNetSpeed);
        NetDriver->ServerConnection->Logf(TEXT("LOGIN RESPONSE=%i URL=%s"), CastChecked<UGameEngine>(Engine)->ChallengeResponse(Connection->Challenge), *PartialURL.String());
        NetDriver->ServerConnection->FlushNet();
    }
    else if (ParseCommand(&Text, TEXT("MAPFILE")))
    {
        FString MapFile;
        Parse(Text, TEXT("FILE="), MapFile);
        Engine->Client->Exec(*FString::Printf(TEXT("XLIVE PROCESS_MAPFILE %s"), *MapFile), *GLog);
    }
    else if (ParseCommand(&Text, TEXT("DLMGR")))
    {
        INT Index = Connection->DownloadInfo.AddZeroed(1);
        UNetConnection::FDownloadInfo& Info = Connection->DownloadInfo[Index];
        Parse(Text, TEXT("CLASS="), Info.ClassName);
        Parse(Text, TEXT("PARAMS="), Info.Params);
        ParseBool(Text, TEXT("COMPRESSION="), Info.Compression);
        Info.Class = StaticLoadClass(UDownload::StaticClass(), nullptr, *Info.ClassName, nullptr, 0x2002, nullptr);
        if (!Info.Class)
            Connection->DownloadInfo.Remove(Index, 1);
    }
    else if (ParseCommand(&Text, TEXT("WELCOME")))
    {
        GLog->Logf(NAME_DevNet, TEXT("Welcomed by server: %s"), Text);
        Parse(Text, TEXT("LEVEL="), URL.Map);
        ParseBool(Text, TEXT("LONE="), LonePlayer);
        Parse(Text, TEXT("CHALLENGE="), Connection->Challenge);
        Parse(Text, TEXT("GAMETYPE="), GameType);

        for (INT i = 0; i < Connection->PackageMap->List.Num(); i++)
        {
            FPackageInfo& Info = Connection->PackageMap->List[i];
            TCHAR Filename[256];
            if (appFindPackageFile(Info.Parent->GetName(), &Info.Guid, Filename))
                continue;
            // also accept a dll of the package's name
            appSprintf(Filename, TEXT("%s%s"), Info.Parent->GetName(), TEXT(".dll"));
            if (GFileManager->FileSize(Filename) > 0)
                continue;

            FilesNeeded++;
            Info.PackageFlags |= PKG_Need;
            if (!NetDriver->AllowDownloads || !(Info.PackageFlags & PKG_AllowDownload))
            {
                Error = FString::Printf(TEXT("Downloading '%s' not allowed"), Info.Parent->GetName());
                NetDriver->ServerConnection->State = UNetConnection::USOCK_Closed;
                APlayerController* Player = Engine->Client->Viewports[0]->Actor;
                ClientShowSingularMenu(Player, FString(TEXT("XInterfaceCTMenus.CTMissingContentMenu")), FString(Info.Parent->GetName()));
                ClientSetMissingContent(Player, 1, FString(Info.Parent->GetName()));
                return;
            }
        }
        Connection->ReceiveFile();
        Success = 1;
    }
    // pc (engine 0x105738b0): there is no RETRY_CONNECTION; the xbox's asked Tick to connect again
}

// 0x0005530f
void UNetConnection::ReceiveFile()
{
    for (INT i = 0; i < PackageMap->List.Num(); i++)
    {
        if (PackageMap->List[i].PackageFlags & PKG_Need)
        {
            ReceiveFile(i);
            return;
        }
    }
    delete Download;
}

// 0x000551d0
void UNetConnection::ReceiveFile(INT PackageIndex)
{
    if (!DownloadInfo.Num())
    {
        INT Index = DownloadInfo.AddZeroed(1);
        DownloadInfo[Index].Class = UChannelDownload::StaticClass();
        DownloadInfo[Index].ClassName = TEXT("Engine.UChannelDownload");
        DownloadInfo[Index].Params = TEXT("");
        DownloadInfo[Index].Compression = 0;
    }
    delete Download;
    Download = static_cast<UDownload*>(StaticConstructObject(DownloadInfo[0].Class, GetTransientPackage(), NAME_None, 0, nullptr, GError));
    Download->ReceiveFile(this, PackageIndex, *DownloadInfo[0].Params, DownloadInfo[0].Compression);
}

// 0x00054a81
void UDemoPlayPendingLevel::Tick(FLOAT DeltaTime)
{
    UDemoRecDriver* Driver = static_cast<UDemoRecDriver*>(DemoRecDriver);
    Driver->UpdateDemoTime(&DeltaTime);
    Driver->TickDispatch(DeltaTime);
    Driver->TickFlush();
}

// 0x00053d7b
UBOOL UDemoRecDriver::UpdateDemoTime(FLOAT* DeltaTime)
{
    UBOOL bTick = 0;
    if (!ServerConnection)
    {
        // recording: write a frame header once enough time passed
        ULevel* Level = Notify->NotifyGetLevel();
        BYTE NetMode = static_cast<ALevelInfo*>(Level->Actors[0])->NetMode;
        Accumulator += *DeltaTime;
        // pc (engine 0x1056b4d8): the interval is not rounded to a float
        if (NetMode != 1 && appSeconds() - LastDemoFrameTime < 1.0 / NetServerMaxTickRate)
            return 0;

        FrameNum++;
        LastDemoFrameTime = appSeconds();
        ServerDeltaTime = Accumulator;
        Accumulator = 0.f;
        INT Zero = 0;
        bTick = 1;
        FileAr->Serialize(&ServerDeltaTime, sizeof(ServerDeltaTime));
        FileAr->Serialize(&FrameNum, sizeof(FrameNum));
        FileAr->Serialize(&Zero, sizeof(Zero));
        return bTick;
    }

    const DOUBLE Now = appSeconds();
    DOUBLE Bound = appSeconds() - 1.0;
    if (!(Bound > LastRealTime))
        Bound = !(Now > LastRealTime) ? Now : LastRealTime;
    LastRealTime = Bound;
    FrameNum++;
    ULevel* Level = Notify->NotifyGetLevel();
    if (Level && Level->UnknownE0 && !PlaybackStartFrame)
    {
        PlaybackStartTime = appSeconds();
        PlaybackStartFrame = FrameNum;
    }
    if (ServerConnection->State == UNetConnection::USOCK_Open && !FileAr->AtEnd() && !FileAr->IsError())
    {
        FLOAT FrameDelta;
        INT   FrameIndex;
        FileAr->Serialize(&FrameDelta, sizeof(FrameDelta));
        FileAr->Serialize(&FrameIndex, sizeof(FrameIndex));
        FileAr->Seek(FileAr->Tell() - 8);
        if (!NoFrameCap)
        {
            while (appSeconds() < FrameDelta + LastRealTime)
                ;
        }
        *DeltaTime = FrameDelta;
    }
    ServerDeltaTime = *DeltaTime;
    LastRealTime = appSeconds();
    return bTick;
}

UClass* UChannel::ChannelClasses[8] = {};

// 0x000529d8
UBOOL UChannel::IsKnownChannelType(INT Type)
{
    return Type >= 0 && Type < CHTYPE_MAX && ChannelClasses[Type];
}

// 0x00053a88
FOutBunch::FOutBunch(UChannel* InChannel, UBOOL bInClose)
    : FBitWriter(InChannel->Connection->MaxPacket * 8 - MAX_BUNCH_HEADER_BITS)
{
    Channel = InChannel;
    ChIndex = InChannel->ChIndex;
    ChType = InChannel->ChType;
    bClose = (BYTE)bInClose;
    bOpen = 0;
    bReliable = 0;
    // reserve room for a close when the reliable buffer is nearly full
    if (bClose + RELIABLE_BUFFER - 1 <= InChannel->NumOutRec)
        SetOverflowed();
}

// 0x00052789
FArchive& FOutBunch::operator<<(UObject*& Object)
{
    Channel->Connection->PackageMap->SerializeObject(*this, UObject::StaticClass(), Object);
    return *this;
}

// 0x000530f9
FArchive& FOutBunch::operator<<(FName& Name)
{
    Channel->Connection->PackageMap->SerializeName(*this, Name);
    return *this;
}

// 0x000547a3
FInBunch::FInBunch(UNetConnection* InConnection) : Connection(InConnection)
{
}

// 0x0005276a
FArchive& FInBunch::operator<<(UObject*& Object)
{
    Connection->PackageMap->SerializeObject(*this, UObject::StaticClass(), Object);
    return *this;
}

// 0x000530d8
FArchive& FInBunch::operator<<(FName& Name)
{
    Connection->PackageMap->SerializeName(*this, Name);
    return *this;
}

// 0x0005285a
UBOOL UChannel::ReceivedSequencedBunch(FInBunch& Bunch)
{
    if (Bunch.bReliable)
        Connection->InReliable[ChIndex] = Bunch.ChSequence;
    if (!Closing)
        ReceivedBunch(Bunch);
    if (!Bunch.bClose)
        return 0;

    if (InRec)
        GLog->Logf(TEXT("Close Anomaly %i / %i"), Bunch.ChSequence, InRec->ChSequence);
    GLog->Logf(NAME_DevNetTraffic, TEXT("      Channel %i got close-notify"), ChIndex);
    delete this;
    return 1;
}

// 0x00052849
void UChannel::AssertInSequenced()
{
    for (FInBunch* In = InRec; In; In = In->Next)
    {
    }
}

// 0x00053a23
void UControlChannel::StaticConstructor()
{
    ChannelClasses[CHTYPE_Control] = GetClass();
    ChType = CHTYPE_Control;
}

// 0x00053a3e
void UActorChannel::StaticConstructor()
{
    ChannelClasses[CHTYPE_Actor] = GetClass();
    ChType = CHTYPE_Actor;
}

// 0x00053a59
void UFileChannel::StaticConstructor()
{
    ChannelClasses[CHTYPE_File] = GetClass();
    ChType = CHTYPE_File;
}

// 0x00059033
void UChannel::ReceivedRawBunch(FInBunch& Bunch)
{
    if (Bunch.bReliable && Bunch.ChSequence != Connection->InReliable[ChIndex] + 1)
    {
        GLog->Logf(NAME_DevNetTraffic, TEXT("      Queuing bunch with unreceived dependency"));
        FInBunch** Link = &InRec;
        for (FInBunch* Cur = *Link; Cur; Cur = *Link)
        {
            if (Bunch.ChSequence == Cur->ChSequence)
                return;
            if (Bunch.ChSequence < Cur->ChSequence)
                break;
            Link = &Cur->Next;
        }
        FInBunch* Queued = new FInBunch(Bunch);
        Queued->Next = *Link;
        *Link = Queued;
        NumInRec++;
        AssertInSequenced();
        return;
    }

    if (ReceivedSequencedBunch(Bunch))
        return;
    while (InRec && InRec->ChSequence == Connection->InReliable[ChIndex] + 1)
    {
        GLog->Logf(NAME_DevNetTraffic, TEXT("      Unleashing queued bunch"));
        FInBunch* Release = InRec;
        NumInRec--;
        InRec = Release->Next;
        UBOOL bClosed = ReceivedSequencedBunch(*Release);
        delete Release;
        if (bClosed)
            return;
        AssertInSequenced();
    }
}

// 0x000527ea
void UChannel::ReceivedAcks()
{
    UBOOL bDoClose = 0;
    while (OutRec && OutRec->ReceivedAck)
    {
        bDoClose |= OutRec->bClose;
        FOutBunch* Release = OutRec;
        OutRec = OutRec->Next;
        delete Release;
        NumOutRec--;
    }
    if (bDoClose || (OpenTemporary && OpenAcked))
        delete this;
}

// 0x00059134
INT UChannel::SendBunch(FOutBunch* Bunch, UBOOL Merge)
{
    if (OpenPacketId == INDEX_NONE && OpenedLocally)
    {
        Bunch->bOpen = 1;
        OpenTemporary = !Bunch->bReliable;
    }

    FOutBunch* OutBunch = nullptr;
    if (Merge && Connection->LastOut->ChIndex == Bunch->ChIndex && Connection->AllowMerge &&
        Connection->LastEnd.GetNumBits() && Connection->LastEnd.GetNumBits() == Connection->Out.GetNumBits() &&
        Connection->Out.GetNumBytes() + Bunch->GetNumBytes() + 9 <= Connection->MaxPacket)
    {
        OutBunch = Connection->LastOutBunch;
        Connection->LastOut->SerializeBits(Bunch->GetData(), Bunch->GetNumBits());
        Connection->LastOut->bReliable |= Bunch->bReliable;
        Connection->LastOut->bOpen |= Bunch->bOpen;
        Connection->LastOut->bClose |= Bunch->bClose;
        OutBunch = Connection->LastOutBunch;
        Bunch = Connection->LastOut;
        Connection->LastStart.Pop(Connection->Out);
        Connection->OutBunches--;
    }

    if (Bunch->bReliable)
    {
        if (!OutBunch)
        {
            Bunch->Next = nullptr;
            Bunch->ChSequence = ++Connection->OutReliable[ChIndex];
            NumOutRec++;
            OutBunch = new FOutBunch(*Bunch);
            FOutBunch** Tail = &OutRec;
            while (*Tail)
                Tail = &(*Tail)->Next;
            *Tail = OutBunch;
        }
        else
        {
            Bunch->Next = OutBunch->Next;
            *OutBunch = *Bunch;
        }
        Connection->LastOutBunch = OutBunch;
    }
    else
    {
        OutBunch = Bunch;
        Connection->LastOutBunch = nullptr;
    }

    OutBunch->ReceivedAck = 0;
    INT PacketId = Connection->SendRawBunch(*OutBunch, 1);
    if (OpenPacketId == INDEX_NONE && OpenedLocally)
        OpenPacketId = PacketId;
    if (OutBunch->bClose)
        SetClosingFlag();

    *Connection->LastOut = *OutBunch;
    Connection->LastEnd = FBitWriterMark(Connection->Out);
    return PacketId;
}

// 0x0005b42b
void UChannel::Close()
{
    if (!Closing && (Connection->State == UNetConnection::USOCK_Open || Connection->State == UNetConnection::USOCK_Pending))
    {
        FOutBunch Bunch(this, 1);
        Bunch.bReliable = 1;
        SendBunch(&Bunch, 0);
    }
}

// 0x00053be3
INT UNetConnection::SendRawBunch(FOutBunch& Bunch, UBOOL InAllowMerge)
{
    OutBunches++;
    TimeSensitive = 1;

    FBitWriter Header(MAX_BUNCH_HEADER_BITS);
    Header.WriteBit(0);
    Header.WriteBit(Bunch.bOpen || Bunch.bClose);
    if (Bunch.bOpen || Bunch.bClose)
    {
        Header.WriteBit(Bunch.bOpen);
        Header.WriteBit(Bunch.bClose);
    }
    Header.WriteBit(Bunch.bReliable);
    Header.WriteInt(Bunch.ChIndex, 1023);
    if (Bunch.bReliable)
        Header.WriteInt(Bunch.ChSequence, MAX_CHSEQUENCE);
    if (Bunch.bReliable || Bunch.bOpen)
        Header.WriteInt(Bunch.ChType, CHTYPE_MAX);
    Header.WriteInt(Bunch.GetNumBits(), MaxPacket * 8);

    PreSend(Header.GetNumBits() + Bunch.GetNumBits());
    AllowMerge = InAllowMerge;
    Bunch.PacketId = OutPacketId;
    Bunch.Time = Driver->Time;

    LastStart = FBitWriterMark(Out);
    Out.SerializeBits(Header.GetData(), Header.GetNumBits());
    Out.SerializeBits(Bunch.GetData(), Bunch.GetNumBits());
    PostSend();
    return Bunch.PacketId;
}

// 0x00052b3b
void UNetConnection::PreSend(INT SizeBits)
{
    if (MaxPacket * 8 < Out.GetNumBits() + 1 + SizeBits)
        FlushNet();
    if (Out.GetNumBits() == 0)
        Out.WriteInt(OutPacketId, MAX_PACKETID);
    if (MaxPacket * 8 < Out.GetNumBits() + 1 + SizeBits)
        GError->Logf(TEXT("PreSend overflowed: %i+%i>%i"), Out.GetNumBits(), SizeBits, MaxPacket * 8);
}

// 0x00052bc4
void UNetConnection::PostSend()
{
    if (Out.GetNumBits() == MaxPacket * 8)
        FlushNet();
}

// 0x0005326a
void UNetConnection::ReceivedNak(INT NakPacketId)
{
    for (INT i = OpenChannels.Num() - 1; i >= 0; i--)
    {
        UChannel* Channel = OpenChannels[i];
        Channel->ReceivedNak(NakPacketId);
        if (Channel->OpenPacketId == NakPacketId)
            Channel->ReceivedAcks();
    }
}

// 0x000576b3
void UNetConnection::FlushNet()
{
    LastEnd = FBitWriterMark();
    TimeSensitive = 0;
    if (Out.GetNumBits() != 0 ||
        ((Driver->ServerConnection || Unknown_F8) && (DOUBLE)Driver->KeepAliveTime < Driver->Time - LastSendTime))
    {
        if (Out.GetNumBits() == 0)
            PreSend(0);

        // tail the packet with a stop bit, then pad to a byte
        BYTE Bit = 1;
        do
        {
            Out.WriteBit(Bit);
            Bit = 0;
        } while (Out.GetNumBits() & 7);

        const auto AddDelayed = [&]() -> FDelayedPacket&
        {
            FDelayedPacket& Packet = Delayed[Delayed.AddZeroed(1)];
            Packet.Data.Add(Out.GetNumBytes());
            memcpy(Packet.Data.GetData(), Out.GetData(), Out.GetNumBytes());
            return Packet;
        };

        if (PktOrder)
        {
            AddDelayed();
            for (INT i = Delayed.Num() - 1; i >= 0; i--)
            {
                if (appRand() * 3.0518509e-05f > 0.5f)
                {
                    if (!PktLoss || (FLOAT)PktLoss < appRand() * 0.0030518509f)
                        LowLevelSend(Delayed[i].Data.GetData(), Delayed[i].Data.Num());
                    Delayed.Remove(i);
                }
            }
        }
        else if (PktLag)
        {
            if (!PktLoss || (FLOAT)PktLoss < appRand() * 0.0030518509f)
                AddDelayed().SendTime = PktLag * 0.001 + appSeconds();
        }
        else if (!PktLoss || !(appRand() * 0.0030518509f < (FLOAT)PktLoss))
        {
            LowLevelSend(Out.GetData(), Out.GetNumBytes());
            if (PktDup && appRand() * 0.0030518509f < (FLOAT)PktDup)
                LowLevelSend(Out.GetData(), Out.GetNumBytes());
        }

        const DWORD Index = OutPacketId & 255;
        OutLagPacketId[Index] = OutPacketId;
        OutLagTime[Index] = Driver->Time;
        OutPacketId++;
        OutPackets++;
        LastSendTime = Driver->Time;
        QueuedBytes += Out.GetNumBytes() + PacketOverhead;
        OutBytes += Out.GetNumBytes() + PacketOverhead;
        InitOut();
    }

    for (INT i = 0; i < QueuedAcks.Num(); i++)
        ResendAcks.AddItem(QueuedAcks[i]);
    QueuedAcks.Empty(32);
}

// 0x0005a22a
void UNetConnection::ReceivedPacket(FBitReader& Reader)
{
    AssertValid();
    if (Reader.IsError())
    {
        GLog->Logf(TEXT("Packet too small"));
        return;
    }

    LastReceiveTime = Driver->Time;
    const INT PrevInId = InPacketId;
    const INT PacketId = ((Reader.ReadInt(MAX_PACKETID) - MAX_PACKETID / 2 - PrevInId) & (MAX_PACKETID - 1)) - MAX_PACKETID / 2 + PrevInId;
    if (PacketId > InPacketId)
    {
        InPacketsLost += PacketId - InPacketId - 1;
        InPacketId = PacketId;
    }
    else
    {
        InOrder++;
    }
    SendAck(PacketId, 1);

    while (!Reader.AtEnd() && State != USOCK_Closed)
    {
        const INT StartPos = Reader.GetPosBits();
        const BYTE bIsAck = Reader.ReadBit();
        if (Reader.IsError())
        {
            GLog->Logf(TEXT("Bunch missing ack flag"));
            return;
        }

        if (bIsAck)
        {
            const INT AckId = ((Reader.ReadInt(MAX_PACKETID) - MAX_PACKETID / 2 - OutAckPacketId) & (MAX_PACKETID - 1)) - MAX_PACKETID / 2 + OutAckPacketId;
            if (Reader.IsError())
            {
                GLog->Logf(TEXT("Bunch missing ack"));
                return;
            }
            if (OutAckPacketId < AckId)
            {
                for (INT Nak = OutAckPacketId + 1; Nak < AckId; Nak++, OutPacketsLost++)
                {
                    GLog->Logf(NAME_DevNetTraffic, TEXT("   Received virtual nak %i (%.1f)"), Nak, (Reader.GetPosBits() - StartPos) * 0.125f);
                    ReceivedNak(Nak);
                }
                OutAckPacketId = AckId;
            }
            if (OutLagPacketId[AckId & 255] == AckId)
            {
                LagCount++;
                LagAcc += (FLOAT)(Driver->Time - OutLagTime[AckId & 255] - FrameTime * 0.5);
            }
            GLog->Logf(NAME_DevNetTraffic, TEXT("   Received ack %i (%.1f)"), AckId, (Reader.GetPosBits() - StartPos) * 0.125f);
            for (INT i = OpenChannels.Num() - 1; i >= 0; i--)
            {
                UChannel* Channel = OpenChannels[i];
                for (FOutBunch* Out = Channel->OutRec; Out; Out = Out->Next)
                {
                    if (Out->PacketId == AckId)
                    {
                        Out->ReceivedAck = 1;
                        if (Out->bOpen)
                            Channel->OpenAcked = 1;
                    }
                }
                if (Channel->OpenPacketId == AckId)
                    Channel->OpenAcked = 1;
                Channel->ReceivedAcks();
            }
            continue;
        }

        FInBunch Bunch(this);
        Bunch.PacketId = PacketId;
        const BYTE bControl = Reader.ReadBit();
        Bunch.bOpen = bControl ? Reader.ReadBit() : 0;
        Bunch.bClose = bControl ? Reader.ReadBit() : 0;
        Bunch.bReliable = Reader.ReadBit();
        Bunch.ChIndex = Reader.ReadInt(1023);
        if (Bunch.bReliable)
        {
            const INT Prev = InReliable[Bunch.ChIndex];
            Bunch.ChSequence = ((Reader.ReadInt(MAX_CHSEQUENCE) - MAX_CHSEQUENCE / 2 - Prev) & (MAX_CHSEQUENCE - 1)) - MAX_CHSEQUENCE / 2 + Prev;
        }
        Bunch.ChType = (Bunch.bReliable || Bunch.bOpen) ? Reader.ReadInt(CHTYPE_MAX) : 0;
        const INT BunchDataBits = Reader.ReadInt(MaxPacket * 8);
        const INT HeaderPos = Reader.GetPosBits();
        if (Reader.IsError())
        {
            GLog->Logf(TEXT("Bunch header overflowed"));
            return;
        }
        Bunch.SetData(Reader, BunchDataBits);
        if (Reader.IsError())
        {
            GLog->Logf(TEXT("Bunch data overflowed (%i %i+%i/%i)"), StartPos, HeaderPos, BunchDataBits, Reader.GetNumBits());
            return;
        }
        if (Bunch.bReliable)
            GLog->Logf(NAME_DevNetTraffic, TEXT("   Reliable Bunch, Channel %i Sequence %i: Size %.1f+%.1f"), Bunch.ChIndex, Bunch.ChSequence,
                (HeaderPos - StartPos) / 8.f, (Reader.GetPosBits() - HeaderPos) / 8.f);
        else
            GLog->Logf(NAME_DevNetTraffic, TEXT("   Unreliable Bunch, Channel %i: Size %.1f+%.1f"), Bunch.ChIndex,
                (HeaderPos - StartPos) / 8.f, (Reader.GetPosBits() - HeaderPos) / 8.f);

        UChannel* Channel = Channels[Bunch.ChIndex];
        if (!Channel && !Channels[0] && (Bunch.ChIndex != 0 || Bunch.ChType != 1))
        {
            GLog->Logf(NAME_DevNetTraffic, TEXT("Received bunch before connected"));
            return;
        }
        if (Bunch.bReliable)
        {
            if (Bunch.ChSequence <= InReliable[Bunch.ChIndex])
            {
                GLog->Logf(NAME_DevNetTraffic, TEXT("      Received outdated bunch (Current Sequence %i)"), InReliable[Bunch.ChIndex]);
                continue;
            }
        }
        else if ((!Bunch.bOpen || !Bunch.bClose) && (!Channel || Channel->OpenPacketId == INDEX_NONE))
        {
            GLog->Logf(NAME_DevNetTraffic, TEXT("      Received unreliable bunch before open (Current Sequence %i)"), InReliable[Bunch.ChIndex]);
            continue;
        }

        if (!Channel)
        {
            if (!UChannel::IsKnownChannelType(Bunch.ChType))
            {
                GLog->Logf(TEXT("Connection unknown channel type (%i)"), Bunch.ChType);
                return;
            }
            GLog->Logf(NAME_DevNetTraffic, TEXT("      Bunch Create %i: ChType %i"), Bunch.ChIndex, Bunch.ChType);
            Channel = CreateChannel(Bunch.ChType, 0, Bunch.ChIndex);
            if (!Driver->Notify->NotifyAcceptingChannel(Channel))
            {
                FOutBunch CloseBunch(Channel, 1);
                CloseBunch.bReliable = 1;
                Channel->SendBunch(&CloseBunch, 0);
                FlushNet();
                delete Channel;
                if (Bunch.ChIndex == 0)
                {
                    GLog->Logf(NAME_DevNetTraffic, TEXT("Channel 0 create failed"));
                    State = USOCK_Closed;
                }
                continue;
            }
        }

        if (Bunch.bOpen)
        {
            Channel->OpenAcked = 1;
            Channel->OpenPacketId = PacketId;
        }
        Channel->ReceivedRawBunch(Bunch);
        InBunches++;

        // 0x0005a76f tests the critical error at +0x1c; the control channel always reads its bunch to the plain error
        if (!Driver->ServerConnection && Bunch.IsCriticalError())
        {
            GLog->Logf(NAME_DevNet, TEXT("Received corrupted packet data from client %s.  Disconnecting."), *LowLevelGetRemoteAddress());
            State = USOCK_Closed;
        }
    }
}

// 0x00055aa5
UChannel* UNetConnection::CreateChannel(INT Type, UBOOL bOpenedLocally, INT ChannelIndex)
{
    AssertValid();
    if (ChannelIndex == INDEX_NONE)
    {
        ChannelIndex = (Type != 1) ? 1 : 0;
        while (ChannelIndex < 1023 && Channels[ChannelIndex])
            ChannelIndex++;
        if (ChannelIndex == 1023)
            return nullptr;
    }
    UChannel* Channel = static_cast<UChannel*>(StaticConstructObject(UChannel::ChannelClasses[Type], GetTransientPackage(), NAME_None, 0, nullptr, GError));
    Channel->Init(this, ChannelIndex, bOpenedLocally);
    Channels[ChannelIndex] = Channel;
    OpenChannels.AddItem(Channel);
    return Channel;
}

// 0x000527bd
void UChannel::Init(UNetConnection* InConnection, INT InChIndex, UBOOL InOpenedLocally)
{
    OpenPacketId = INDEX_NONE;
    ChIndex = InChIndex;
    Connection = InConnection;
    OpenedLocally = InOpenedLocally;
    Unknown50 = InConnection->NegotiatedVer;
}

// 0x000527e2
void UChannel::SetClosingFlag()
{
    Closing = 1;
}

void UChannel::ReceivedBunch(FInBunch& Bunch) { NOT_DECOMPILED(0x278e3f); }

// 0x00054e68
void UChannel::Destroy()
{
    for (FOutBunch* Bunch = OutRec; Bunch;)
    {
        FOutBunch* Next = Bunch->Next;
        delete Bunch;
        Bunch = Next;
    }
    for (FInBunch* Bunch = InRec; Bunch;)
    {
        FInBunch* Next = Bunch->Next;
        delete Bunch;
        Bunch = Next;
    }
    Connection->OpenChannels.RemoveItem(this);
    Connection->Channels[ChIndex] = nullptr;
    Connection = nullptr;
    UObject::Destroy();
}

// 0x0005311d. true when the unreachable connection took this object down with it.
static UBOOL ChannelDestroyedWithConnection(UObject* Self, UNetConnection* Connection)
{
    if (Connection && (Connection->GetFlags() & RF_Unreachable))
    {
        Self->ClearFlags(RF_Destroyed);
        if (Connection->ConditionalDestroy())
            return 1;
        Self->SetFlags(RF_Destroyed);
    }
    return 0;
}

// 0x00052a13
void UActorChannel::Init(UNetConnection* InConnection, INT InChIndex, UBOOL InOpenedLocally)
{
    UChannel::Init(InConnection, InChIndex, InOpenedLocally);
    Level = Connection->Driver->Notify->NotifyGetLevel();
    RelevantTime = Connection->Driver->Time;
    Unknown8C = 0;
    Unknown90 = 0;
    Unknown78 = Connection->Driver->Time - Connection->Driver->SpawnPrioritySeconds;
    Unknown94 = 0;
    Unknown80 = -1.0;
}

// 0x00054ee4
void UActorChannel::SetClosingFlag()
{
    if (Actor)
        Connection->ActorChannels.Remove(Actor);
    UChannel::SetClosingFlag();
}

// 0x0005b471
void UActorChannel::Close()
{
    UChannel::Close();
    Actor = nullptr;
}

// 0x00054f9a
void UActorChannel::ReceivedNak(INT NakPacketId)
{
    UChannel::ReceivedNak(NakPacketId);
    if (ActorClass)
    {
        for (INT i = Retirement.Num() - 1; i >= 0; i--)
        {
            if (Retirement[i].OutPacketId == NakPacketId && !Retirement[i].bReliable)
                UnknownA8.AddUniqueItem(i);
        }
    }
    Unknown8C = 1;
}

// 0x0005489c
void UActorChannel::Serialize(FArchive& Ar)
{
    UObject::Serialize(Ar);
    if (Ar.IsCountingMem())
    {
        Ar << Recent << RepEval << UnknownA8;
        Ar.CountBytes(Retirement.GetData(), Retirement.Num() * sizeof(FPropertyRetirement));
    }
}

// 0x00054f07
void UActorChannel::Destroy()
{
    if (ChannelDestroyedWithConnection(this, Connection))
        return;
    SetClosingFlag();
    if (Recent.Num())
        UObject::ExitProperties(Recent.GetData(), ActorClass);
    if (!Connection->Driver->ServerConnection)
    {
        if (Actor && !OpenAcked)
            Connection->SentTemporaries.RemoveItem(Actor);
    }
    else if (Actor)
    {
        if (Actor->bTearOff)
        {
            Actor->Role = 4;
            Actor->RemoteRole = 0;
        }
        else if (!Actor->bNetTemporary)
        {
            Actor->XLevel->DestroyActor(Actor, 1);
        }
    }
    UChannel::Destroy();
}

// 0x00056792
void UActorChannel::SetChannelActor(AActor* InActor)
{
    Actor = InActor;
    ActorClass = Actor->GetClass();
    FClassNetCache* Cache = Connection->PackageMap->GetClassNetCache(ActorClass);
    Connection->ActorChannels.Set(Actor, this);
    RepEval.AddZeroed(Cache->RepConditionCount);
    if (!Actor->bNetTemporary)
    {
        const INT DefaultCount = ActorClass->Defaults.Num();
        Recent.AddZeroed(DefaultCount);
        UObject::InitProperties(Recent.GetData(), DefaultCount, ActorClass->DefaultsClass, nullptr, 0, nullptr, nullptr);

        // config values are not replicated, so they count as unset
        for (UClass* Cur = ActorClass; Cur; Cur = (UClass*)Cur->GetInheritanceSuper())
        {
            for (UProperty* P = Cur->PropertyLink; P; P = (UProperty*)P->Next)
            {
                if (!(P->PropertyFlags & CPF_Config))
                    continue;
                if (P->PropertyFlags & CPF_NeedCtorLink)
                    P->DestroyValue(Recent.GetData() + P->Offset);
                if (UBoolProperty* B = Cast<UBoolProperty>(P))
                    *(DWORD*)(Recent.GetData() + P->Offset) &= ~B->BitMask();
                else
                    memset(Recent.GetData() + P->Offset, 0, P->GetSize());
            }
        }
    }
    while (Retirement.Num() < ActorClass->ClassReps.Num())
    {
        FPropertyRetirement& R = Retirement[Retirement.Add()];
        R.InPacketId = -1;
        R.OutPacketId = -1;
    }
}

// the replicated fields as they were before a bunch. 0x47ec38 to 0x47ecc8.
FVector    SavedLocation;
static FRotator   SavedRotation;
static FVector    SavedRelativeLocation;
static FRotator   SavedRelativeRotation;
static AActor*    SavedBase;
static FLOAT      SavedCollisionRadius;
static FLOAT      SavedCollisionHeight;
static DWORD      bSavedCollideActors;
static FAnimRep   SavedSimAnim[6];
static FLOAT      SavedDrawScale;
static FVector    SavedDrawScale3D;
static BYTE       SavedDrawType;
static UMaterial* SavedRepSkin;

// 0x00109164
void AActor::PreNetReceive()
{
    SavedLocation = Location;
    SavedRotation = Rotation;
    SavedRelativeLocation = RelativeLocation;
    SavedRelativeRotation = RelativeRotation;
    SavedBase = Base;
    SavedCollisionRadius = CollisionRadius;
    bSavedCollideActors = bCollideActors;
    SavedCollisionHeight = CollisionHeight;
    for (INT i = 0; i < 6; i++)
        SavedSimAnim[i] = SimAnim[i];
    SavedDrawScale = DrawScale;
    SavedDrawScale3D = DrawScale3D;
    SavedDrawType = DrawType;
    SavedRepSkin = RepSkin;
    if (bCollideActors)
        XLevel->Hash->RemoveActor(this);
}

static FName                SavedAnimAction;
static FCompressedPosition  SavedPawnPosition;
static FVector              SavedSimInterpolate;

// 0x00109249
void APawn::PreNetReceive()
{
    SavedPawnPosition = PawnPosition;
    SavedAnimAction = AnimAction;
    Super::PreNetReceive();
}

// 0x00109272
void AMover::PreNetReceive()
{
    SavedSimInterpolate = SimInterpolate;
    Super::PreNetReceive();
}

// 0x0010929e
void AActor::PostNetReceiveLocation()
{
    XLevel->FarMoveActor(this, SavedLocation, 0, 1, 1);
}

// 0x0010e340. each field is swapped with its saved copy, so the actor holds the old value
// and the setters below see a real change.
void AActor::PostNetReceive()
{
    Exchange(Location, SavedLocation);
    Exchange(Rotation, SavedRotation);
    Exchange(RelativeLocation, SavedRelativeLocation);
    Exchange(RelativeRotation, SavedRelativeRotation);
    Exchange(Base, SavedBase);
    const DWORD bNewCollide = bCollideActors;
    bCollideActors = bSavedCollideActors;
    bSavedCollideActors = bNewCollide;
    Exchange(CollisionRadius, SavedCollisionRadius);
    Exchange(CollisionHeight, SavedCollisionHeight);
    Exchange(DrawScale, SavedDrawScale);
    Exchange(DrawScale3D, SavedDrawScale3D);
    Exchange(DrawType, SavedDrawType);
    Exchange(RepSkin, SavedRepSkin);

    if (bCollideActors)
        XLevel->Hash->AddActor(this);

    for (INT i = 0; i < 6; i++)
    {
        // AnimFrame is not compared
        if (Mesh && SimAnim[i].AnimSequence != NAME_None
            && (SimAnim[i].AnimSequence != SavedSimAnim[i].AnimSequence
                || SimAnim[i].Bone != SavedSimAnim[i].Bone
                || SimAnim[i].Priority != SavedSimAnim[i].Priority
                || SimAnim[i].RateScale != SavedSimAnim[i].RateScale))
            PlayReplicatedAnim(i);
    }

    if (CollisionRadius != SavedCollisionRadius || CollisionHeight != SavedCollisionHeight)
        SetCollisionSize(SavedCollisionRadius, SavedCollisionHeight);
    if (bCollideActors != bSavedCollideActors)
        SetCollision(bSavedCollideActors, bBlockActors, bBlockPlayers);
    if (Location != SavedLocation)
        PostNetReceiveLocation();
    if (Rotation != SavedRotation)
    {
        FCheckResult Hit(1.f);
        XLevel->MoveActor(this, FVector(0.f, 0.f, 0.f), SavedRotation, Hit, 0, 0, 0, 1, 0);
    }
    if (DrawScale != SavedDrawScale)
        SetDrawScale(SavedDrawScale);
    if (DrawScale3D != SavedDrawScale3D)
        SetDrawScale3D(SavedDrawScale3D);
    if (DrawType != SavedDrawType)
        SetDrawType(SavedDrawType);

    const UBOOL bNewBase = Base != SavedBase;
    if (bNewBase)
    {
        if (SavedBase)
        {
            eventBump(SavedBase);
            SavedBase->eventBump(this);
        }
        const UBOOL bRelLocChanged = SavedRelativeLocation != RelativeLocation;
        const UBOOL bRelRotChanged = RelativeRotation != SavedRelativeRotation;
        SetBase(SavedBase, FVector(0.f, 0.f, 1.f), 1);
        // setbase recomputes the relative values, keep them unless the server sent new ones
        if (!bRelLocChanged)
            SavedRelativeLocation = RelativeLocation;
        if (!bRelRotChanged)
            SavedRelativeRotation = RelativeRotation;
    }

    if (Base && !Base->bWorldGeometry)
    {
        if (bAlwaysZeroBoneOffset && Base->Mesh && Base->Mesh->IsA(USkeletalMesh::StaticClass()))
            SavedRelativeLocation = FVector(0.f, 0.f, 0.f);

        if (AttachmentBone != NAME_None)
        {
            RelativeLocation = SavedRelativeLocation;
            RelativeRotation = SavedRelativeRotation;
        }
        else
        {
            if (bNewBase || RelativeLocation != SavedRelativeLocation)
            {
                XLevel->FarMoveActor(this, Base->Location + SavedRelativeLocation, 0, 1, 1);
                RelativeLocation = SavedRelativeLocation;
            }
            if (bNewBase || RelativeRotation != SavedRelativeRotation)
            {
                const FCoords BaseToWorld = (GMath.UnitCoords / Base->Rotation).Transpose();
                const FCoords NewCoords = (GMath.UnitCoords / SavedRelativeRotation) * BaseToWorld;
                const FRotator NewRotation = NewCoords.OrthoRotation();
                FCheckResult Hit(1.f);
                XLevel->MoveActor(this, FVector(0.f, 0.f, 0.f), NewRotation, Hit, 0, 0, 0, 1, 0);
            }
        }
    }

    bJustTeleported = 0;
    if (RepSkin != SavedRepSkin)
    {
        if (Skins.Num() == 0)
        {
            if (SavedRepSkin)
                Skins.AddItem(SavedRepSkin);
        }
        else
            Skins[0] = SavedRepSkin;
        RepSkin = SavedRepSkin;
    }
    if (bNetNotify)
        eventPostNetworkReceive();
}

// 0x0010acfd
void APawn::eventSetAnimAction(FName NewAction)
{
    struct { FName NewAction; } Parms;
    Parms.NewAction = NewAction;
    ProcessEvent(FindFunctionChecked(FName(TEXT("SetAnimAction"), FNAME_Add)), &Parms);
}

// 0x0010fd2b. a replicated position is applied before the base class compares it against the saved one.
void APawn::PostNetReceive()
{
    if (!(SavedPawnPosition.Location == PawnPosition.Location
          && !(SavedPawnPosition.Rotation != PawnPosition.Rotation)
          && SavedPawnPosition.Velocity == PawnPosition.Velocity))
    {
        Location = PawnPosition.Location;
        Rotation = PawnPosition.Rotation;
        Velocity = PawnPosition.Velocity;
    }
    Super::PostNetReceive();

    if (SavedAnimAction != AnimAction && AnimAction != NAME_None)
        eventSetAnimAction(AnimAction);

    bRotateToDesired = 1;
    // pitch is left alone
    if (DesiredRotation.Roll != Rotation.Roll || DesiredRotation.Yaw != Rotation.Yaw)
    {
        DesiredRotation.Roll = Rotation.Roll;
        DesiredRotation.Yaw = Rotation.Yaw;
    }
}

// 0x0010fe3b. SimInterpolate packs alpha and rate times 100, and both key numbers in Z.
void AMover::PostNetReceive()
{
    Super::PostNetReceive();

    if (!(SavedSimInterpolate == SimInterpolate))
    {
        OldRot = FRotator(SimOldRotPitch, SimOldRotYaw, SimOldRotRoll);
        OldPos = SimOldPos;
        PhysAlpha = SimInterpolate.X * 0.01f;
        const INT Keys = (INT)SimInterpolate.Z;
        KeyNum = (BYTE)Keys;
        PrevKeyNum = (BYTE)(Keys >> 8);
        PhysRate = SimInterpolate.Y * 0.01f;
        setPhysics(8, nullptr, FVector(0.f, 0.f, 1.f));
        bInterpolating = 1;
    }
}
// 0x00052ee9
static void ActorEventTornOff(AActor* Actor)
{
    static FName NAME_TornOff(TEXT("TornOff"), FNAME_Intrinsic);
    Actor->ProcessEvent(Actor->FindFunctionChecked(NAME_TornOff), nullptr);
}

// runs a replication condition with the actor's roles swapped, as the sending side saw them.
static DWORD RunRepCondition(AActor* Actor, UClass* Class, INT RepOffset)
{
    Exchange(Actor->Role, Actor->RemoteRole);
    DWORD Val = 0;
    FFrame Frame(Actor, Class, RepOffset, nullptr);
    Frame.Step(Actor, &Val);
    Exchange(Actor->Role, Actor->RemoteRole);
    return Val;
}

// 0x00056994
void UActorChannel::ReceivedBunch(FInBunch& Bunch)
{
    if (Unknown5C || Unknown60)
        return;

    UBOOL bSpawned = 0;
    if (!Actor)
    {
        if (!Bunch.bOpen)
        {
            GLog->Logf(TEXT("New actor channel received non-open packet: %i/%i/%i"), 0, Bunch.bClose, Bunch.bReliable);
            Unknown5C = 1;
            return;
        }
        UObject* Object = nullptr;
        Bunch << Object;
        AActor* InActor = Cast<AActor>(Object);
        if (!InActor)
        {
            UClass* Class = Cast<UClass>(Object);
            if (!Class || !Class->IsChildOf(AActor::StaticClass()))
            {
                GLog->Logf(TEXT("Received actor or class %s"), Object ? *Object->GetFName() : TEXT("(none)"));
                Unknown5C = 1;
                return;
            }
            AActor* Default = (AActor*)Class->GetDefaultObject();
            const UBOOL bReadRotation = Default->bNetInitialRotation;

            DWORD Bits = 0;
            Bunch.SerializeInt(Bits, 20);
            const INT Bias = 1 << (Bits + 1);
            const DWORD Max = 1u << (Bits + 2);
            DWORD DX = 0, DY = 0, DZ = 0;
            Bunch.SerializeInt(DX, Max);
            Bunch.SerializeInt(DY, Max);
            Bunch.SerializeInt(DZ, Max);
            const FVector InLocation((FLOAT)((INT)DX - Bias), (FLOAT)((INT)DY - Bias), (FLOAT)((INT)DZ - Bias));

            FRotator InRotation(0, 0, 0);
            if (bReadRotation)
            {
                BYTE Pitch = 0, Yaw = 0, Roll = 0;
                BYTE B = 0;
                Bunch.SerializeBits(&B, 1);
                if (B)
                    Bunch.Serialize(&Pitch, 1);
                B = 0;
                Bunch.SerializeBits(&B, 1);
                if (B)
                    Bunch.Serialize(&Yaw, 1);
                B = 0;
                Bunch.SerializeBits(&B, 1);
                if (B)
                    Bunch.Serialize(&Roll, 1);
                InRotation = FRotator(Pitch << 8, Yaw << 8, Roll << 8);
            }

            InActor = Level->SpawnActor(Class, NAME_None, InLocation, InRotation, nullptr, 1, 1, nullptr, nullptr);
            bSpawned = 1;
            if (!InActor)
            {
                GLog->Logf(TEXT("Couldn't spawn %s high detail %d"), *Class->GetFName(), Default->bHighDetail);
                // the log names bHighDetail, but the xbox retries with this bit cleared
                if (Default->bNoDelete)
                {
                    Default->bNoDelete = 0;
                    InActor = Level->SpawnActor(Class, NAME_None, InLocation, InRotation, nullptr, 1, 1, nullptr, nullptr);
                }
                ALevelInfo* Info = Level->GetLevelInfo();
                if (!InActor && Default->bHighDetail && (Info->DetailMode == 0 || Info->bDropDetail))
                {
                    const UBOOL OldDrop = Info->bDropDetail;
                    const BYTE OldDetail = Info->DetailMode;
                    Info->bDropDetail = 0;
                    Info->DetailMode = 1;
                    InActor = Level->SpawnActor(Class, NAME_None, InLocation, InRotation, nullptr, 1, 1, nullptr, nullptr);
                    Info->bDropDetail = OldDrop;
                    Info->DetailMode = OldDetail;
                }
            }
        }
        // the xbox has no null check here; a failed spawn crashes the same way
        GLog->Logf(NAME_DevNetTraffic, TEXT("      Spawn %s:"), InActor->GetFullName());
        SetChannelActor(InActor);
    }
    else
    {
        GLog->Logf(NAME_DevNetTraffic, TEXT("      Actor %s:"), Actor->GetFullName());
    }

    FClassNetCache* Cache = Connection->PackageMap->GetClassNetCache(ActorClass);
    Actor->bNetOwner = 0;
    APlayerController* TopPC = Actor->GetTopPlayerController();
    UPlayer* Player = TopPC ? TopPC->Player : nullptr;
    if (!Connection->Driver->ServerConnection)
    {
        if (Player == Connection)
            Actor->bNetOwner = 1;
    }
    else if (Player && Player->IsA(UViewport::StaticClass()))
    {
        Actor->bNetOwner = 1;
    }

    INT RepIndex = Bunch.ReadInt(Cache->GetMaxIndex());
    FFieldNetCache* FieldCache = Bunch.IsError() ? nullptr : Cache->GetFromIndex(RepIndex);
    while (FieldCache)
    {
        Actor->PreNetReceive();

        // the properties in this run
        for (;;)
        {
            UProperty* It = Cast<UProperty>(FieldCache->Field);
            if (!It)
                break;
            BYTE Element = 0;
            if (It->ArrayDim != 1)
                Bunch.Serialize(&Element, 1);

            BYTE* Data = (BYTE*)Actor;
            BYTE* RecentData = Recent.Num() ? Recent.GetData() : nullptr;
            if (!Connection->Driver->ServerConnection)
            {
                const DWORD Val = RunRepCondition(Actor, It->GetOwnerClass(), It->RepOffset);
                if (!Val || !Actor->bNetOwner)
                {
                    GLog->Logf(NAME_DevNet, TEXT("Received unwanted property value %s in %s"), *It->GetFName(), Actor->GetFullName());
                    Data = nullptr;
                    RecentData = nullptr;
                }
            }

            FPropertyRetirement& Retire = Retirement[It->RepIndex + Element];
            if (Bunch.PacketId < Retire.InPacketId)
            {
                GLog->Logf(NAME_DevNet, TEXT("Received out-of-date %s"), *It->GetFName());
                Data = nullptr;
                RecentData = nullptr;
            }
            else
            {
                Retire.InPacketId = Bunch.PacketId;
            }

            FMemMark Mark(GMem);
            const INT Offset = It->GetElementSize() * Element + It->Offset;
            BYTE* Dest;
            if (Data)
            {
                Dest = Data + Offset;
            }
            else
            {
                const INT Size = It->GetElementSize();
                Dest = GMem.PushBytes(Size, 16);
                memset(Dest, 0, Size);
            }
            It->NetSerializeItem(Bunch, Connection->PackageMap, Dest);
            if (RecentData)
                It->CopySingleValue(RecentData + Offset, Dest, nullptr);
            Mark.Pop();
            GLog->Logf(NAME_DevNetTraffic, TEXT("         %s"), *It->GetFName());

            RepIndex = Bunch.ReadInt(Cache->GetMaxIndex());
            FieldCache = Bunch.IsError() ? nullptr : Cache->GetFromIndex(RepIndex);
            if (!FieldCache)
                break;
        }

        Actor->PostNetReceive();
        if (bSpawned)
        {
            bSpawned = 0;
            Actor->eventPostNetBeginPlay();
        }
        if (!FieldCache)
            break;

        // an rpc follows
        UFunction* Function = Cast<UFunction>(FieldCache->Field);
        if (!Function)
        {
            GLog->Logf(TEXT("Invalid replicated field %i in %s"), RepIndex, Actor->GetFullName());
            return;
        }
        const FName Message = FieldCache->Field->GetFName();
        Function = Actor->FindFunctionGlobal(Message, 0);
        UFunction* RepFunction = Function;
        while (UFunction* Super = (UFunction*)RepFunction->SuperField)
            RepFunction = Super;

        UBOOL bIgnore = 0;
        if (!Connection->Driver->ServerConnection)
        {
            const DWORD Val = RunRepCondition(Actor, RepFunction->GetOwnerClass(), RepFunction->RepOffset);
            if (!Val || !Actor->bNetOwner)
                bIgnore = 1;
        }

        GLog->Logf(NAME_DevNetTraffic, TEXT("      Received RPC: %s"), *Message);
        FMemMark Mark(GMem);
        BYTE* Parms = GMem.PushBytes(Function->ParmsSize, 16);
        memset(Parms, 0, Function->ParmsSize);
        for (TFieldIterator<UProperty> Itr(Function); Itr && (Itr->PropertyFlags & (CPF_Parm | CPF_ReturnParm)) == CPF_Parm; ++Itr)
        {
            if (Connection->PackageMap->ObjectToIndex(*Itr) != INDEX_NONE)
                if (Cast<UBoolProperty>(*Itr) || Bunch.ReadBit())
                    Itr->NetSerializeItem(Bunch, Connection->PackageMap, Parms + Itr->Offset);
        }
        if (!bIgnore)
        {
            Actor->bClientDemoNetFunc = 1;
            // port: the test aids count the server's corrections of this client's position, and with AIWHA_NET_SOUNDLOG
            // log the sounds a server sends (PlayOwnedSound reaches the other players this way)
            if (appStrstr(*Function->GetFName(), TEXT("AdjustPosition")))
                GPortPositionAdjusts++;
            static const UBOOL bSoundLog = getenv("AIWHA_NET_SOUNDLOG") != nullptr;
            if (bSoundLog)
                for (TFieldIterator<UProperty> Itr(Function); Itr && (Itr->PropertyFlags & CPF_Parm); ++Itr)
                    if (UObjectProperty* Object = Cast<UObjectProperty>(*Itr))
                        if (Object->PropertyClass && Object->PropertyClass->IsChildOf(USound::StaticClass()))
                            if (UObject* Sound = *reinterpret_cast<UObject**>(Parms + Object->Offset))
                                GLog->Logf(TEXT("NT: net sound %s %s from %s"), *Function->GetFName(), Sound->GetPathName(), Actor->GetName());
            Actor->ProcessEvent(Function, Parms, nullptr);
        }
        for (UProperty* P = Function->PropertyLink; P; P = (UProperty*)P->Next)
        {
            if ((P->PropertyFlags & CPF_NeedCtorLink) && P->Offset < Function->ParmsSize)
                P->DestroyValue(Parms + P->Offset);
        }
        Mark.Pop();

        RepIndex = Bunch.ReadInt(Cache->GetMaxIndex());
        if (Bunch.IsError())
            break;
        FieldCache = Cache->GetFromIndex(RepIndex);
    }

    if (Actor->bTearOff && Actor->Level->NetMode == 3)
    {
        Actor->Role = 4;
        Actor->RemoteRole = 0;
        Unknown60 = 1;
        Connection->ActorChannels.Remove(Actor);
        ActorEventTornOff(Actor);
        Actor = nullptr;
    }
    else if (Connection->Driver && Connection == Connection->Driver->ServerConnection
        && Connection->State == UNetConnection::USOCK_Pending
        && Actor->bNetOwner && Actor->IsAPlayerController())
    {
        Connection->HandleClientPlayer((APlayerController*)Actor);
    }
}

// 0x001051b9. the vectors and rotators of the replication lists are compared as three ints, so a float that changes
// only its sign bit, 0 to -0, is sent too. the same as UnActorNet.cpp's.
static UBOOL NetTripleChanged(const void* A, const void* B)
{
    const INT* X = static_cast<const INT*>(A);
    const INT* Y = static_cast<const INT*>(B);
    return X[0] != Y[0] || X[1] != Y[1] || X[2] != Y[2];
}
#define DOREP3(Cls, Name) if (NetTripleChanged(&Name, &((Cls*)Recent)->Name)) REP_PROP(Cls, Name, 0)

// 0x001051d9. an object the client can't map counts as null and marks the channel.
UBOOL NetObjectChanged(UObject* Obj, UObject* RecentObj, UPackageMap* Map, UActorChannel* Channel)
{
    if (Map->CanSerializeObject(Obj))
        return Obj != RecentObj;
    Channel->Unknown90 = 1;
    return RecentObj != nullptr;
}


// 0x00105896
INT* AActor::GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel)
{
    AActor* R = (AActor*)Recent;
    if (!(AActor::StaticClass()->ClassFlags & CLASS_NativeReplication))
        return Ptr;
    if (bSkipActorPropertyReplication && !bNetInitial)
        return Ptr;
    if (Role != 4)
        return Ptr;

    if (bReplicateMovement)
    {
        if (RemoteRole == 3)
        {
            if (bNetInitial && (DrawType == 2 || DrawType == 8))
            {
                DOREP3(AActor, Rotation)
                DOREP3(AActor, DesiredRotation)
            }
        }
        else
        {
            UBOOL bLocationSent = 0;
            if (!bCompressedPosition && !Base && R->Base)
            {
                REP_PROP(AActor, Location, 0)
                bLocationSent = 1;
            }
            DOREPO(AActor, Base)
            DOREP(AActor, bOnlyDrawIfAttached)
            if (!Base || Base->bWorldGeometry)
            {
                if (!bCompressedPosition)
                {
                    if ((RemoteRole < 2 || (!bNetInitial && bUpdateSimulatedPosition)) && !bNetInitial && !bLocationSent
                        && NetTripleChanged(&Location, &R->Location))
                        REP_PROP(AActor, Location, 0)
                    if ((RemoteRole < 2 || bNetInitial || bUpdateSimulatedPosition)
                        && (DrawType == 2 || DrawType == 8 || DrawType == 10) && (!bNetInitial || !bNetInitialRotation))
                    {
                        DOREP3(AActor, Rotation)
                        DOREP3(AActor, DesiredRotation)
                    }
                }
            }
            else
            {
                DOREP3(AActor, RelativeLocation)
                DOREP3(AActor, RelativeRotation)
                DOREP(AActor, AttachmentBone)
                if (!bCompressedPosition && !R->Base && NetTripleChanged(&Location, &R->Location))
                    REP_PROP(AActor, Location, 0)
            }
            if (Physics == 5)
            {
                DOREP(AActor, bFixedRotationDir)
                DOREP(AActor, bRotateToDesired)
                DOREP3(AActor, RotationRate)
            }
            if (RemoteRole == 2)
            {
                if (!bCompressedPosition && (bNetInitial || bUpdateSimulatedPosition))
                {
                    DOREP3(AActor, Velocity)
                    DOREP3(AActor, Acceleration)
                    DOREP(AActor, Physics)
                }
            }
            else
            {
                DOREP(AActor, Physics)
                if (Physics == 2)
                    DOREP3(AActor, Velocity)
            }
        }
    }

    if (!bNetOwner || !bClientAnim || bDemoRecording)
    {
        DOREPO(AActor, AmbientSound)
        if (AmbientSound)
            DOREP(AActor, SoundOcclusion)
    }

    if (bNetDirty)
    {
        DOREP(AActor, DrawScale)
        DOREP(AActor, DrawType)
        DOREP(AActor, bCollideActors)
        DOREP(AActor, bCollideWorld)
        DOREP(AActor, bOnlyOwnerSee)
        DOREPO(AActor, Texture)
        DOREPO(AActor, RepSkin)
        DOREP(AActor, Style)
        if (DrawType == 2 || DrawType == 8)
            DOREP3(AActor, PrePivot)
        if (bCollideActors || bCollideWorld)
        {
            DOREP(AActor, bProjTarget)
            DOREP(AActor, bBlockActors)
            DOREP(AActor, bBlockPlayers)
            DOREP(AActor, CollisionRadius)
            DOREP(AActor, CollisionHeight)
        }
        if (!bSkipActorPropertyReplication)
        {
            if (!bNetOwner)
            {
                if (Physics == 10)
                    DOREPO(AActor, Owner)
            }
            else
            {
                DOREPO(AActor, Owner)
                DOREPO(AActor, Inventory)
            }
            if (bReplicateInstigator)
                DOREPO(AActor, Instigator)
        }
        if (DrawType == 2)
        {
            DOREP(AActor, AmbientGlow)
            DOREP(AActor, ScaleGlow)
            DOREP(AActor, bUnlit)
            if (!bNoRepMesh)
                DOREPO(AActor, Mesh)
            if (bReplicateAnimations)
            {
                for (INT i = 0; i < 6; i++)
                {
                    if (SimAnim[i].AnimSequence != R->SimAnim[i].AnimSequence || SimAnim[i].Bone != R->SimAnim[i].Bone
                        || SimAnim[i].Priority != R->SimAnim[i].Priority || SimAnim[i].RateScale != R->SimAnim[i].RateScale)
                        REP_PROP(AActor, SimAnim, i)
                }
            }
        }
        else if (DrawType == 8)
            DOREPO(AActor, StaticMesh)
        DOREP(AActor, LightType)
        if (LightType != 0)
        {
            DOREP(AActor, LightEffect)
            DOREP(AActor, LightBrightness)
            DOREP(AActor, LightHue)
            DOREP(AActor, LightSaturation)
            DOREP(AActor, LightRadius)
            DOREP(AActor, LightPeriod)
            DOREP(AActor, LightPhase)
            DOREP(AActor, bSpecialLit)
        }
    }

    DOREP(AActor, bHidden)
    DOREP(AActor, Role)
    if (!bClientDemoRecording || !bTearOff)
        DOREP(AActor, RemoteRole)
    DOREP(AActor, bNetOwner)
    DOREP(AActor, bTearOff)
    return Ptr;
}

// the event functions at 0x10576a, 0x105733, 0x1057a1, 0x1057d8, 0x105846, 0x10580f have no probe check
// and call by name.
static void CallEventByName(UObject* Obj, const TCHAR* Name)
{
    Obj->ProcessEvent(Obj->FindFunctionChecked(FName(Name, FNAME_Add)), nullptr);
}


// 0x00106c02
INT* APawn::GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel)
{
    APawn* R = (APawn*)Recent;
    bCompressedPosition = 0;
    if (!bNetOwner || bDemoRecording)
    {
        if (bUseCompressedPosition && (Base ? Base->bWorldGeometry : R->Base == nullptr))
        {
            UBOOL bMoving = !(Velocity == R->Velocity);
            if (bMoving || (Level->TimeSeconds - LastLocTime > 1.0f && Physics == 1 && Location == R->Location))
            {
                bCompressedPosition = 1;
                PawnPosition.Location = Location;
                PawnPosition.Rotation = Rotation;
                LastLocTime = Level->TimeSeconds;
                if (bMoving)
                {
                    PawnPosition.Velocity = Velocity;
                }
                else
                {
                    // a stationary pawn alternates the Z value so the property still differs on each send.
                    FLOAT Z = (PawnPosition.Velocity.X == 0.0f && PawnPosition.Velocity.Y == 0.0f && PawnPosition.Velocity.Z == -1.0f) ? -2.0f : -1.0f;
                    PawnPosition.Velocity = FVector(0.0f, 0.0f, Z);
                }
                REP_PROP(APawn, PawnPosition, 0)
                R->Location = Location;
                R->Rotation = Rotation;
                R->Velocity = PawnPosition.Velocity;
            }
        }
        if (!bTearOff && !bNetOwner && Level->TimeSeconds - Channel->Unknown80 < 0.09)
        {
            DOREPO(APawn, PlayerReplicationInfo)
            return Ptr;
        }
    }
    Channel->Unknown80 = Level->TimeSeconds;
    if (bTearOff && NATIVE_REP(APawn) && Role == 4 && bNetDirty)
    {
        DOREP3(APawn, TearOffMomentum)
    }
    Ptr = AActor::GetOptimizedRepList(Recent, Retire, Ptr, Map, Channel);
    if (NATIVE_REP(APawn) && Role == 4 && bNetDirty)
    {
        DOREPO(APawn, PlayerReplicationInfo)
        DOREP(APawn, Health)
        DOREP(APawn, Shields)
        DOREP(APawn, bWasHit)
        DOREP(APawn, TeamIndex)
        if ((bNetOwner || R->Controller) && (!Controller || Map->CanSerializeObject(Controller)))
            DOREPO(APawn, Controller)
        if (bNetOwner)
        {
            DOREPO(APawn, SelectedItem)
            DOREP(APawn, GroundSpeed)
            DOREP(APawn, WaterSpeed)
            DOREP(APawn, AirSpeed)
            DOREP(APawn, AccelRate)
            DOREP(APawn, JumpZ)
            DOREP(APawn, AirControl)
            DOREPO(APawn, CurrentGrenade)
            DOREPO(APawn, LastHitBy)
        }
        DOREP(APawn, bDidDamageThisFrame)
        DOREPO(APawn, HitDamageType)
        DOREP3(APawn, TakeHitLocation)
        DOREP(APawn, AnimAction)
        DOREP(APawn, bSimulateGravity)
        DOREP(APawn, bIsCrouched)
        DOREP(APawn, bIsWalking)
        DOREP(APawn, bIncapacitated)
        DOREP(APawn, bEnableTurn)
        DOREP(APawn, bEnableAim)
        DOREP(APawn, HealthLevel)
        if (!bTearOff)
            DOREP3(APawn, TearOffMomentum)
    }
    return Ptr;
}

// 0x00107882
INT* AController::GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel)
{
    Ptr = AActor::GetOptimizedRepList(Recent, Retire, Ptr, Map, Channel);
    if (NATIVE_REP(AController))
    {
        if (bNetDirty && Role == 4)
        {
            DOREPO(AController, PlayerReplicationInfo)
            DOREPO(AController, Pawn)
            if (bNetOwner)
                DOREPO(AController, PawnClass)
        }
        if (bDemoRecording)
        {
            DOREP3(AActor, Rotation)
            DOREPO(AController, Pawn)
            if (RemoteRole == 3)
                DOREP3(AActor, Location)
        }
    }
    return Ptr;
}

// 0x00107b02
INT* APlayerController::GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel)
{
    Ptr = AController::GetOptimizedRepList(Recent, Retire, Ptr, Map, Channel);
    if (NATIVE_REP(APlayerController) && bNetOwner && bNetDirty && Role == 4)
    {
        DOREPO(APlayerController, GameReplicationInfo)
        // getviewtarget always leaves ViewTarget set
        if (GetViewTarget() != Pawn && ViewTarget->IsA(APawn::StaticClass()))
        {
            DOREP3(APlayerController, TargetViewRotation)
            DOREP(APlayerController, TargetEyeHeight)
            DOREP3(APlayerController, TargetWeaponViewOffset)
        }
    }
    return Ptr;
}

// 0x00107fa4
INT* APhysicsVolume::GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel)
{
    Ptr = AActor::GetOptimizedRepList(Recent, Retire, Ptr, Map, Channel);
    if (NATIVE_REP(APhysicsVolume) && Role == 4)
    {
        if (bSkipActorPropertyReplication && !bNetInitial)
        {
            DOREP3(AActor, Location)
            DOREP3(AActor, Rotation)
            DOREPO(AActor, Base)
            if (Base && !Base->bWorldGeometry)
            {
                DOREP3(AActor, RelativeLocation)
                DOREP3(AActor, RelativeRotation)
                DOREP(AActor, AttachmentBone)
            }
        }
        if (Role == 4 && bNetDirty)
            DOREP3(APhysicsVolume, Gravity)
    }
    return Ptr;
}

// 0x001084d4
INT* AReplicationInfo::GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel)
{
    if (!bSkipActorPropertyReplication)
        Ptr = AActor::GetOptimizedRepList(Recent, Retire, Ptr, Map, Channel);
    return Ptr;
}

// 0x001084fb
INT* ATeamInfo::GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel)
{
    Ptr = AReplicationInfo::GetOptimizedRepList(Recent, Retire, Ptr, Map, Channel);
    if (NATIVE_REP(ATeamInfo) && Role == 4)
    {
        if (bNetDirty)
        {
            DOREP(ATeamInfo, Score)
            DOREPO(ATeamInfo, HomeBase)
            DOREP(ATeamInfo, TeamIndex)
        }
        if (bNetInitial)
            DOREPO(ATeamInfo, TeamIcon)
    }
    return Ptr;
}

// 0x00108711
INT* APickup::GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel)
{
    if (NATIVE_REP(APickup))
    {
        if (!bOnlyReplicateHidden)
            Ptr = AActor::GetOptimizedRepList(Recent, Retire, Ptr, Map, Channel);
        else
            DOREP(AActor, bHidden)
    }
    return Ptr;
}

// 0x00108791
INT* AInventory::GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel)
{
    Ptr = AActor::GetOptimizedRepList(Recent, Retire, Ptr, Map, Channel);
    if (NATIVE_REP(AInventory) && bNetOwner && Role == 4 && bNetDirty)
    {
        DOREPO(AInventory, ThirdPersonActor)
        DOREP(AInventory, Charge)
    }
    return Ptr;
}

// 0x0010888d
INT* AWeapon::GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel)
{
    Ptr = AInventory::GetOptimizedRepList(Recent, Retire, Ptr, Map, Channel);
    if (NATIVE_REP(AWeapon) && bNetOwner && Role == 4 && bNetDirty)
    {
        DOREPO(AWeapon, AmmoType)
        DOREPO(AWeapon, Affector)
        DOREP(AWeapon, ReloadCount)
    }
    return Ptr;
}

// 0x001089de
INT* AWeaponAttachment::GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel)
{
    Ptr = AActor::GetOptimizedRepList(Recent, Retire, Ptr, Map, Channel);
    if (NATIVE_REP(AWeaponAttachment))
    {
        if (bNetDirty && (!bNetOwner || bDemoRecording || bRepClientDemo) && Role == 4)
        {
            DOREP(AWeaponAttachment, FlashCount)
            DOREP(AWeaponAttachment, ThrowCount)
            DOREP(AWeaponAttachment, ReloadCount)
            DOREP(AWeaponAttachment, MeleeCount)
            DOREP(AWeaponAttachment, HolsterCount)
            DOREP(AWeaponAttachment, LoadCount)
            DOREP(AWeaponAttachment, StopFireCount)
            DOREP(AWeaponAttachment, bPlayingFireSound)
            DOREPO(AWeaponAttachment, LastLoopingSound)
        }
        if (bNetInitial && !bNetOwner && Role == 4)
            DOREPO(AWeaponAttachment, ProjectileClass)
    }
    return Ptr;
}

// 0x00108d31
INT* AAmmunition::GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel)
{
    Ptr = AInventory::GetOptimizedRepList(Recent, Retire, Ptr, Map, Channel);
    if (NATIVE_REP(AAmmunition) && bNetOwner && Role == 4 && bNetDirty)
        DOREP(AAmmunition, AmmoAmount)
    return Ptr;
}

// 0x00108dbe
INT* APowerups::GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel)
{
    Ptr = AInventory::GetOptimizedRepList(Recent, Retire, Ptr, Map, Channel);
    if (NATIVE_REP(APowerups) && bNetOwner && Role == 4 && bNetDirty)
    {
        DOREP(APowerups, bActivatable)
        DOREP(APowerups, bActive)
        DOREP(APowerups, NumCopies)
    }
    return Ptr;
}

// 0x0010a506
INT* AStationaryWeapons::GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel)
{
    Ptr = APickup::GetOptimizedRepList(Recent, Retire, Ptr, Map, Channel);
    if (NATIVE_REP(AStationaryWeapons) && Role == 4)
    {
        DOREP(AStationaryWeapons, bActive)
        DOREP(AStationaryWeapons, TeamIndex)
    }
    return Ptr;
}

// 0x0010cca1
INT* APlayerReplicationInfo::GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel)
{
    Ptr = AReplicationInfo::GetOptimizedRepList(Recent, Retire, Ptr, Map, Channel);
    if (NATIVE_REP(APlayerReplicationInfo) && Role == 4 && bNetDirty)
    {
        DOREP(APlayerReplicationInfo, Score)
        DOREP(APlayerReplicationInfo, Deaths)
        if (!bNetOwner || bDemoRecording)
            DOREP(APlayerReplicationInfo, Ping)
        DOREPO(APlayerReplicationInfo, PlayerVolume)
        DOREPO(APlayerReplicationInfo, PlayerZone)
        DOREP(APlayerReplicationInfo, PlayerName)
        DOREPO(APlayerReplicationInfo, Team)
        DOREP(APlayerReplicationInfo, TeamID)
        DOREPO(APlayerReplicationInfo, VoiceType)
        DOREP(APlayerReplicationInfo, bAdmin)
        DOREP(APlayerReplicationInfo, bIsSpectator)
        DOREP(APlayerReplicationInfo, bOnlySpectator)
        DOREP(APlayerReplicationInfo, bWaitingPlayer)
        DOREP(APlayerReplicationInfo, bReadyToPlay)
        DOREP(APlayerReplicationInfo, CharacterName)
        DOREP(APlayerReplicationInfo, xuid)
        DOREP(APlayerReplicationInfo, Gamertag)
        DOREP(APlayerReplicationInfo, bHasVoice)
        DOREP(APlayerReplicationInfo, bIsGuest)
        DOREP(APlayerReplicationInfo, Skill)
        if (bNetInitial)
        {
            DOREP(APlayerReplicationInfo, bBot)
            DOREP(APlayerReplicationInfo, StartTime)
            DOREP(APlayerReplicationInfo, bDedicatedServerSpectator)
        }
    }
    return Ptr;
}

// 0x0010d488
INT* AGameReplicationInfo::GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel)
{
    Ptr = AReplicationInfo::GetOptimizedRepList(Recent, Retire, Ptr, Map, Channel);
    if (NATIVE_REP(AGameReplicationInfo) && Role == 4 && bNetDirty)
    {
        AGameReplicationInfo* R = (AGameReplicationInfo*)Recent;
        DOREP(AGameReplicationInfo, bMatchEnded)
        DOREP(AGameReplicationInfo, bMatchHasBegun)
        DOREP(AGameReplicationInfo, bStopCountDown)
        DOREP3(AGameReplicationInfo, FlagPos)
        DOREP(AGameReplicationInfo, RemainingMinute)
        for (INT i = 0; i < 10; i++)
        {
            if (NetObjectChanged(Teams[i], R->Teams[i], Map, Channel))
                REP_PROP(AGameReplicationInfo, Teams, i)
        }
        DOREPO(AGameReplicationInfo, Winner)
        DOREP(AGameReplicationInfo, bJoinable)
        DOREP(AGameReplicationInfo, bInvitable)
        if (bNetInitial)
        {
            DOREP(AGameReplicationInfo, bTeamGame)
            DOREP(AGameReplicationInfo, AdminEmail)
            DOREP(AGameReplicationInfo, AdminName)
            DOREP(AGameReplicationInfo, ElapsedTime)
            DOREP(AGameReplicationInfo, GameClass)
            DOREP(AGameReplicationInfo, GameName)
            DOREP(AGameReplicationInfo, GoalScore)
            DOREP(AGameReplicationInfo, MOTDLine1)
            DOREP(AGameReplicationInfo, MOTDLine2)
            DOREP(AGameReplicationInfo, MOTDLine3)
            DOREP(AGameReplicationInfo, MOTDLine4)
            DOREP(AGameReplicationInfo, RemainingTime)
            DOREP(AGameReplicationInfo, ServerName)
            DOREP(AGameReplicationInfo, ServerRegion)
            DOREP(AGameReplicationInfo, ShortName)
            DOREP(AGameReplicationInfo, TimeLimit)
        }
    }
    return Ptr;
}

// 0x0010ff3d
void APlayerReplicationInfo::PostNetReceive()
{
    AActor::PostNetReceive();
    if (Level->NetMode == 3)
    {
        if (XLevel->NetDriver && XLevel->Engine->Client->Viewports[0]->Actor->PlayerReplicationInfo == this)
            Ping += (BYTE)(INT)(XLevel->NetDriver->ServerConnection->AverageFrameTime * 1000.0 * -0.5);
        if (PreviousName != PlayerName)
        {
            OldName = PreviousName;
            PreviousName = PlayerName;
            CallEventByName(this, TEXT("ClientNameChange"));
        }
        if (OldCharacterName != CharacterName)
        {
            OldCharacterName = CharacterName;
            CallEventByName(this, TEXT("UpdateCharacter"));
        }
    }
}

// 0x0010fffe
void AWeaponAttachment::PostNetReceive()
{
    AActor::PostNetReceive();
    if (Instigator && Instigator == Base && !Instigator->bDeleteMe
        && (!Instigator->IsLocallyControlled() || (Instigator->Controller && Instigator->Controller->bDemoOwner)))
    {
        if (PrivateFlashCount != FlashCount || PrivateThrowCount != ThrowCount || PrivateReloadCount != ReloadCount
            || PrivateMeleeCount != MeleeCount || PrivateHolsterCount != HolsterCount || PrivateLoadCount != LoadCount)
            CallEventByName(this, TEXT("ThirdPersonEffects"));
        if (!bNetOwner && PrivateStopFireCount != StopFireCount)
        {
            CallEventByName(Instigator, TEXT("PawnStopFiring"));
            PrivateStopFireCount = StopFireCount;
        }
        UAudioSubsystem* Audio = XLevel->Engine->Audio;
        if (Audio && !bPlayingFireSound && Audio->IsSoundActive(this, LastLoopingSound))
            Audio->StopSound(this, LastLoopingSound, -1.f);
    }
}

// 0x0011011d
void AStationaryWeapons::PostNetReceive()
{
    AActor::PostNetReceive();
    if (bActive != bLastActive)
    {
        CallEventByName(this, bActive ? TEXT("Activated") : TEXT("Deactivated"));
        bLastActive = bActive;
    }
}


// 0x0005939b
void UActorChannel::ReplicateActor()
{
    FOutBunch Bunch(this, 0);
    if (Bunch.IsError())
        return;

    if (OpenPacketId == INDEX_NONE)
    {
        Actor->bNetInitial = 1;
        Bunch.bClose = Actor->bNetTemporary;
        Bunch.bReliable = !Actor->bNetTemporary;
    }
    else
    {
        Actor->bNetInitial = 0;
        if (!Unknown88 && OpenAcked)
        {
            Unknown88 = 1;
            for (INT i = Retirement.Num() - 1; i >= 0; i--)
            {
                if (Retirement[i].OutPacketId != INDEX_NONE && !Retirement[i].bReliable)
                    UnknownA8.AddUniqueItem(i);
            }
        }
    }

    FClassNetCache* ClassCache = Connection->PackageMap->GetClassNetCache(Actor->GetClass());
    Actor->bNetOwner = 0;
    APlayerController* TopPC = Actor->GetTopPlayerController();
    UPlayer* Player = TopPC ? TopPC->Player : nullptr;
    const UBOOL bIsDemo = Connection->Driver->IsDemoDriver();
    const UBOOL bClientDemo = bIsDemo && Actor->Level->NetMode == 3;
    UBOOL bDemoOwner = 0;
    if (!bIsDemo)
    {
        if (!Connection->Driver->ServerConnection)
            Actor->bNetOwner = (Player == Connection);
        else
            Actor->bNetOwner = Player && Player->IsA(UViewport::StaticClass());
    }
    else
    {
        Actor->bNetOwner = 1;
        if (bClientDemo)
            bDemoOwner = Player && Player->IsA(UViewport::StaticClass());
        else
            bDemoOwner = Actor->bDemoOwner;
    }
    Actor->bRepClientDemo = Actor->bNetOwner && TopPC && TopPC->bClientDemo;

    if (Actor->bNetInitial && OpenedLocally)
    {
        if (!Actor->bStatic && !Actor->bNoDelete)
        {
            UObject* ClassObject = ActorClass;
            Bunch << ClassObject;

            const INT IntX = appRound(Actor->Location.X);
            const INT IntY = appRound(Actor->Location.Y);
            const INT IntZ = appRound(Actor->Location.Z);
            DWORD Bits = Clamp<DWORD>(appCeilLogTwo(1 + Max(Max(Abs(IntX), Abs(IntY)), Abs(IntZ))), 1, 20) - 1;
            Bunch.SerializeInt(Bits, 20);
            const INT Bias = 1 << (Bits + 1);
            const DWORD MaxDelta = 1u << (Bits + 2);
            DWORD DX = IntX + Bias, DY = IntY + Bias, DZ = IntZ + Bias;
            Bunch.SerializeInt(DX, MaxDelta);
            Bunch.SerializeInt(DY, MaxDelta);
            Bunch.SerializeInt(DZ, MaxDelta);
            if (Recent.Num())
                ((AActor*)Recent.GetData())->Location = Actor->Location;

            if (Actor->bNetInitialRotation)
            {
                const BYTE Pitch = (BYTE)(Actor->Rotation.Pitch >> 8);
                const BYTE Yaw = (BYTE)(Actor->Rotation.Yaw >> 8);
                const BYTE Roll = (BYTE)(Actor->Rotation.Roll >> 8);
                BYTE Value = Pitch;
                BYTE B = Value != 0;
                Bunch.SerializeBits(&B, 1);
                if (B)
                    Bunch.Serialize(&Value, 1);
                Value = Yaw;
                B = Value != 0;
                Bunch.SerializeBits(&B, 1);
                if (B)
                    Bunch.Serialize(&Value, 1);
                Value = Roll;
                B = Value != 0;
                Bunch.SerializeBits(&B, 1);
                if (B)
                    Bunch.Serialize(&Value, 1);
                if (Recent.Num())
                    ((AActor*)Recent.GetData())->Rotation = Actor->Rotation;
            }
        }
        else
        {
            UObject* ActorObject = Actor;
            Bunch << ActorObject;
        }
    }

    const BYTE OldRemoteRole = Actor->RemoteRole;
    if (OldRemoteRole == 3 && ((Actor->Instigator && !Actor->Instigator->bNetOwner && !Actor->bNetOwner) || (bIsDemo && !bDemoOwner)))
        Actor->RemoteRole = 2;

    Actor->bNetDirty = Unknown8C || Actor->bNetInitial || Actor->bDemoRecording;
    Actor->bNetInitial = Actor->bNetInitial || Unknown94;
    Unknown90 = 0;
    Unknown94 = 0;

    FMemMark Mark(GMem);
    if (RepEval.Num())
        memset(RepEval.GetData(), 0, RepEval.Num());
    INT* Reps = (INT*)GMem.PushBytes(Retirement.Num() * sizeof(INT), 16);
    BYTE* Base = Recent.Num() ? Recent.GetData() : ActorClass->DefaultsClass->Defaults.GetData();
    UBOOL bFilled = 0;

    const INT NumProps = ClassCache->RepProperties.Num();
    INT* RepEnd = Actor->GetOptimizedRepList(Base, Retirement.GetData(), Reps, Connection->PackageMap, this);
    if (Actor->bNetDirty)
    {
        if (Actor->Unknown124((FLOAT)Unknown80))
        {
            Unknown90 = 1;
        }
        else
        {
            for (INT i = 0; i < NumProps; i++)
            {
                FFieldNetCache* FieldCache = ClassCache->RepProperties[i];
                UProperty* Prop = (UProperty*)FieldCache->Field;
                BYTE& Eval = RepEval[FieldCache->ConditionIndex];
                if (Eval == 2)
                    continue;
                const UBOOL bObject = Cast<UObjectProperty>(Prop) != nullptr;
                for (INT Index = 0; Index < Prop->ArrayDim; Index++)
                {
                    const INT Offset = Prop->GetElementSize() * Index + Prop->Offset;
                    void* Src = (BYTE*)Actor + Offset;
                    if (bObject && !Connection->PackageMap->CanSerializeObject(*(UObject**)Src))
                    {
                        Src = nullptr;
                        Unknown90 = 1;
                    }
                    if (Prop->Identical(Base + Offset, Src))
                        continue;
                    if (!(Eval & 2))
                    {
                        DWORD Val = 0;
                        FFrame Frame(Actor, Prop->RepOwner->GetOwnerClass(), Prop->RepOwner->RepOffset, nullptr);
                        Frame.Step(Actor, &Val);
                        Eval = (BYTE)Val | 2;
                    }
                    if (Eval & 1)
                        *RepEnd++ = Prop->RepIndex + Index;
                }
            }
        }
    }

    // indices lost in transit go again
    for (INT i = UnknownA8.Num() - 1; i >= 0; i--)
    {
        const INT Rep = UnknownA8[i];
        INT* It = Reps;
        while (It < RepEnd && *It != Rep)
            It++;
        if (It == RepEnd)
            *RepEnd++ = Rep;
    }

    TArray<INT> Retry;
    for (INT* It = Reps; It < RepEnd; It++)
    {
        FRepRecord& Record = ActorClass->ClassReps[*It];
        UProperty* Prop = Record.Property;
        const INT Element = Record.Index;
        const INT Offset = Prop->GetElementSize() * Element + Prop->Offset;
        UProperty* Key = Prop;
        // the receiver sees the two roles the other way around
        if (Prop->GetFName() == NAME_Role)
            Key = Connection->Driver->RemoteRoleProperty;
        else if (Prop->GetFName() == NAME_RemoteRole)
            Key = Connection->Driver->RoleProperty;
        FFieldNetCache* FieldCache = ClassCache->GetFromField(Key);

        FBitWriterMark WriteMark(Bunch);
        Bunch.WriteInt(FieldCache->FieldNetIndex, ClassCache->GetMaxIndex());
        if (Prop->ArrayDim != 1)
        {
            BYTE ElementByte = (BYTE)Element;
            Bunch.Serialize(&ElementByte, 1);
        }
        const UBOOL bSerialized = Prop->NetSerializeItem(Bunch, Connection->PackageMap, (BYTE*)Actor + Offset);
        if (Bunch.IsError())
        {
            WriteMark.Pop(Bunch);
            RepEnd = It;
            bFilled = 1;
            break;
        }
        if (Recent.Num())
        {
            if (!bSerialized)
                Retry.AddUniqueItem(*It);
            else
                Prop->CopySingleValue(Recent.GetData() + Offset, (BYTE*)Actor + Offset, nullptr);
        }
        GEngineStats.StatNet_Reps.Count++;
    }

    if (Bunch.GetNumBits())
    {
        const INT PacketId = SendBunch(&Bunch, 1);
        for (INT* It = Reps; It < RepEnd; It++)
        {
            UnknownA8.RemoveItem(*It);
            Retirement[*It].OutPacketId = PacketId;
            Retirement[*It].bReliable = Bunch.bReliable;
        }
        if (Actor->bNetTemporary)
            Connection->SentTemporaries.AddItem(Actor);
    }
    for (INT i = 0; i < Retry.Num(); i++)
        UnknownA8.AddUniqueItem(Retry[i]);

    if (!bFilled)
        Unknown78 = Connection->Driver->Time;
    else
        GLog->Logf(NAME_DevNetTraffic, TEXT("Filled packet up before finishing %s still initial %d"), *Actor->GetFName(), Unknown94);

    Unknown94 = Actor->bNetInitial && (bFilled || (!Actor->bNetTemporary && Unknown90));
    Unknown8C = Unknown90 || bFilled;
    Actor->bNetOwner = 0;
    Actor->RemoteRole = OldRemoteRole;
    Actor->bNetDirty = 0;
    Actor->PostNetSend();
    Mark.Pop();
}

// 0x0005b761
UDemoRecConnection::UDemoRecConnection(UNetDriver* InDriver, const FURL& InURL)
    : UNetConnection(InDriver, InURL)
{
    MaxPacket = 0x200;
    InternalAck = 1;
}

// 0x00052bf1
void UDemoRecConnection::LowLevelSend(void* Data, INT Count)
{
    if (Driver->ServerConnection)
        return;
    UDemoRecDriver* Demo = static_cast<UDemoRecDriver*>(Driver);
    Demo->FileAr->Serialize(&Demo->ServerDeltaTime, 4);
    Demo->FileAr->Serialize(&Demo->FrameNum, 4);
    Demo->FileAr->Serialize(&Count, 4);
    Demo->FileAr->Serialize(Data, Count);
}

// 0x000582c9
void UDemoRecConnection::FlushNet()
{
    if (!Driver->ServerConnection)
        UNetConnection::FlushNet();
}

// 0x00054ab3
void UDemoRecConnection::HandleClientPlayer(APlayerController* PC)
{
    UNetConnection::HandleClientPlayer(PC);
    PC->bDemoOwner = 1;
}

// 0x00055b53
UBOOL UDemoRecDriver::InitBase(UBOOL bConnect, FNetworkNotify* InNotify, FURL& URL, FString& Error)
{
    DemoFilename = URL.Map;
    FrameNum = 0;
    Time = 0.0;
    Unknown_AC = 0;
    return 1;
}

// 0x0005b79f
UBOOL UDemoRecDriver::InitConnect(FNetworkNotify* InNotify, FURL& ConnectURL, FString& Error)
{
    Notify = InNotify;
    if (!InitBase(1, InNotify, ConnectURL, Error))
        return 0;
    ServerConnection = new(UObject::GetTransientPackage()) UDemoRecConnection(this, ConnectURL);
    ServerConnection->CurrentNetSpeed = 1000000;
    ServerConnection->State = UNetConnection::USOCK_Pending;
    FileAr = GFileManager->CreateFileReader(*DemoFilename, 0, GLog);
    if (!FileAr)
    {
        Error = FString::Printf(TEXT("Couldn't open demo file %s for reading"), *DemoFilename);
        return 0;
    }
    DemoURL = ConnectURL;
    NoFrameCap = ConnectURL.HasOption(TEXT("timedemo"));
    bLoop = ConnectURL.HasOption(TEXT("loop"));
    LastRealTime = appSeconds();
    return 1;
}

// 0x000532ad
void UDemoRecDriver::StaticConstructor()
{
    UClass* Class = GetClass();
    new(Class, TEXT("DemoSpectatorClass"), RF_Public) UStrProperty(static_cast<INT>(reinterpret_cast<BYTE*>(&SpectatorClass) - reinterpret_cast<BYTE*>(static_cast<UObject*>(this))), TEXT("Client"), CPF_Config);
}

// 0x00052c51
void UDemoRecDriver::LowLevelDestroy()
{
    GLog->Logf(TEXT("Closing down demo driver."));
    if (FileAr)
    {
        delete FileAr;
        FileAr = NULL;
    }
}

// 0x0005b8c1
UBOOL UDemoRecDriver::InitListen(FNetworkNotify* InNotify, FURL& ListenURL, FString& Error)
{
    Notify = InNotify;
    if (!InitBase(0, InNotify, ListenURL, Error))
        return 0;
    UDemoRecConnection* Connection = new(UObject::GetTransientPackage()) UDemoRecConnection(this, ListenURL);
    Connection->CurrentNetSpeed = 1000000;
    Connection->State = UNetConnection::USOCK_Open;
    Connection->InitOut();
    FileAr = GFileManager->CreateFileWriter(*DemoFilename, 0, GLog);
    ClientConnections.AddItem(Connection);
    if (!FileAr)
    {
        Error = FString::Printf(TEXT("Couldn't open demo file %s for writing"), *DemoFilename);
        return 0;
    }

    ULevel* Level = Notify->NotifyGetLevel();
    UGameEngine* GameEngine = CastChecked<UGameEngine>(Level->Engine);
    const UBOOL bClient = Level->GetLevelInfo()->NetMode == 3;
    if (bClient)
        MasterMap->CopyLinkers(Level->NetDriver->ServerConnection->PackageMap);
    else
        GameEngine->BuildServerMasterMap(this, Level);
    Connection->CreateChannel(1, 1, 0);

    FString WelcomeMessage;
    if (bClient)
        WelcomeMessage = TEXT("NETCLIENTDEMO");
    else if (Level->GetLevelInfo()->NetMode == 0)
        WelcomeMessage = TEXT("CLIENTDEMO");
    else
        WelcomeMessage = TEXT("SERVERDEMO");
    const FLOAT TickRate = Level->GetLevelInfo()->NetMode == 1 ? GameEngine->GetMaxTickRate() : (FLOAT)NetServerMaxTickRate;
    WelcomeMessage += FString::Printf(TEXT(" TICKRATE=%d"), appRound(TickRate));
    Level->WelcomePlayer(Connection, const_cast<TCHAR*>(*WelcomeMessage));

    if (bClient)
    {
        // 0x00052fea, eventStartClientDemoRec
        static FName NAME_StartClientDemoRec(TEXT("StartClientDemoRec"), FNAME_Intrinsic);
        AActor* DemoActor = Level->NetDriver->ServerConnection->Actor;
        DemoActor->ProcessEvent(DemoActor->FindFunctionChecked(NAME_StartClientDemoRec), nullptr);
    }
    else
        SpawnDemoRecSpectator(Connection);
    return 1;
}

// 0x00054ac9
void UDemoRecDriver::SpawnDemoRecSpectator(UNetConnection* Connection)
{
    ULevel* Level = Notify->NotifyGetLevel();
    UClass* Class = StaticLoadClass(AActor::StaticClass(), nullptr, *SpectatorClass, nullptr, LOAD_NoFail, nullptr);
    APlayerController* Spectator = CastChecked<APlayerController>(Level->SpawnActor(Class));
    for (INT i = 0; i < Level->Actors.Num(); i++)
    {
        if (Level->Actors[i] && Level->Actors[i]->IsA(APlayerStart::StaticClass()))
        {
            Spectator->Location = Level->Actors[i]->Location;
            Spectator->Rotation = Level->Actors[i]->Rotation;
            return;
        }
    }
}

// 0x0005bbf0
void UDemoRecDriver::TickDispatch(FLOAT DeltaTime)
{
    UNetDriver::TickDispatch(DeltaTime);
    if (!ServerConnection || (ServerConnection->State != UNetConnection::USOCK_Pending && ServerConnection->State != UNetConnection::USOCK_Open))
        return;

    INT ServerFrameNum = 0;
    for (;;)
    {
        UBOOL bEnded = FileAr->AtEnd() || FileAr->IsError();
        if (!bEnded)
        {
            FLOAT PacketDeltaTime;
            FileAr->Serialize(&PacketDeltaTime, 4);
            FileAr->Serialize(&ServerFrameNum, 4);
            if (FrameNum < ServerFrameNum)
            {
                FileAr->Seek(FileAr->Tell() - 8);
                return;
            }
            INT PacketBytes = 0;
            FileAr->Serialize(&PacketBytes, 4);
            if (PacketBytes)
            {
                BYTE Data[520];
                FileAr->Serialize(Data, PacketBytes);
                if (FileAr->IsError())
                {
                    GLog->Logf(NAME_DevNet, TEXT("Failed to read demo file packet"));
                    bEnded = 1;
                }
                else
                {
                    ServerConnection->ReceivedRawPacket(Data, PacketBytes);
                }
            }
        }
        if (bEnded)
        {
            ServerConnection->State = UNetConnection::USOCK_Closed;
            Unknown_AC = 1;
            const DOUBLE Seconds = appSeconds() - PlaybackStartTime;
            const INT Frames = FrameNum - PlaybackStartFrame;
            FString Message;
            if (!NoFrameCap)
                Message = FString::Printf(TEXT("Demo %s ended: %d frames in %lf seconds"), *DemoFilename, Frames, Seconds);
            else
                Message = FString::Printf(TEXT("Demo %s ended: %d frames in %lf seconds (%.3f fps)"), *DemoFilename, Frames, Seconds, Frames / Seconds);
            ((APlayerController*)ServerConnection->Actor)->eventClientMessage(Message, NAME_None);
            if (bLoop)
            {
                ULevel* Level = Notify->NotifyGetLevel();
                Level->Exec(*(FString(TEXT("DEMOPLAY ")) + DemoURL.String()), *GLog);
            }
            return;
        }
        if (ServerConnection->State == UNetConnection::USOCK_Pending)
            break;
    }
    FrameNum = ServerFrameNum;
}

// 0x000549ad
void UNetConnection::HandleClientPlayer(APlayerController* PC)
{
    UViewport* Viewport = PC->XLevel->Engine->Client->Viewports[0];
    Viewport->Actor->Player = nullptr;
    Viewport->CurrentNetSpeed = CurrentNetSpeed;
    PC->Role = 3;
    PC->ShowFlags = 0x334cc80c;
    PC->RendMap = 5;
    PC->SetPlayer(Viewport);
    GLog->Logf(TEXT("%s setplayer %s"), *PC->GetFName(), *Viewport->GetFName());
    Viewport->Input->ResetInput();
    PC->XLevel->Engine->Flush(1);
    PC->Level->LevelAction = 0;
    State = USOCK_Open;
    Actor = PC;
    PC->eventClientCloseXMenu(1, 0);
}

// 0x0005b6b1
void UNetConnection::ReceivedRawPacket(void* Data, INT Count)
{
    GLog->Logf(NAME_DevNetTraffic, TEXT("%03i: Received %i"), (INT)(appSeconds() * 1000.0) % 1000, Count);
    InBytes += Count + PacketOverhead;
    InPackets++;
    if (Count < 1)
    {
        GLog->Logf(TEXT("Received zero-size packet"));
        return;
    }
    BYTE Last = ((BYTE*)Data)[Count - 1];
    if (!Last)
    {
        GLog->Logf(TEXT("Packet missing trailing 1"));
        return;
    }
    INT Bits = Count * 8 - 1;
    while (!(Last & 0x80))
    {
        Last <<= 1;
        Bits--;
    }
    FBitReader Reader((BYTE*)Data, Bits);
    ReceivedPacket(Reader);
}

// 0x00055045
void UNetConnection::Destroy()
{
    GLog->Logf(NAME_NetComeGo, TEXT("Close %s %s %s"), *GetFName(), *LowLevelGetRemoteAddress(), appTimestamp(1, 1));
    if (Channels[0])
        Channels[0]->Close();
    FlushNet();
    if (!Driver->ServerConnection)
        Driver->ClientConnections.RemoveItem(this);
    else
        Driver->ServerConnection = nullptr;
    State = USOCK_Closed;
    for (INT i = OpenChannels.Num() - 1; i >= 0; i--)
    {
        if (OpenChannels[i])
            delete OpenChannels[i];
    }
    if (PackageMap)
        delete PackageMap;
    if (Download)
        delete Download;
    // the xbox holds LastOut inline, so it has no such step
    delete LastOut;
    LastOut = nullptr;

    // 0x000a90ae, UPlayer::Destroy, which has no engine member yet
    if (GIsRunning && Actor)
    {
        Actor->Player = nullptr;
        if (Actor->RendMap != 20 && Actor->RendMap != 21 && Actor->RendMap != 35)
            Actor->XLevel->DestroyActor(Actor, 1);
        Actor = nullptr;
    }
    UObject::Destroy();
}

// 0x0005484a
void UChannel::ReceivedNak(INT NakPacketId)
{
    for (FOutBunch* Out = OutRec; Out; Out = Out->Next)
    {
        if (Out->PacketId == NakPacketId && !Out->ReceivedAck)
        {
            GLog->Logf(NAME_DevNetTraffic, TEXT("      Channel %i nak; resending %i..."), Out->ChIndex, Out->ChSequence);
            Connection->SendRawBunch(*Out, 0);
        }
    }
}

// 0x000547cc. resends bunches left unacked for over a second, only on channel 0 while its open is unacked.
void UChannel::Tick()
{
    if (ChIndex != 0 || OpenAcked != 0)
        return;

    INT Unacked = 0;
    for (FOutBunch* Out = OutRec; Out; Out = Out->Next)
        if (!Out->ReceivedAck)
            Unacked++;
    if (Unacked > 8)
        return;

    for (FOutBunch* Out = OutRec; Out; Out = Out->Next)
    {
        if (!Out->ReceivedAck && Connection->Driver->Time - Out->Time > 1.0)
        {
            GLog->Logf(NAME_DevNetTraffic, TEXT("Channel %i ack timeout; resending %i..."), ChIndex, Out->ChSequence);
            Connection->SendRawBunch(*Out, 0);
        }
    }
}

// 0x000529c2
UBOOL UChannel::IsNetReady(UBOOL Saturate)
{
    if (NumOutRec >= RELIABLE_BUFFER - 1)
        return 0;
    return Connection->IsNetReady(Saturate);
}

// 0x00053147
INT UChannel::MaxSendBytes()
{
    INT Bits = Connection->MaxPacket * 8 - (Connection->Out.GetNumBits() ? 0 : 16) - Connection->Out.GetNumBits() - 65;
    return Max(Bits / 8, 0);
}

// 0x00053ae3
void UControlChannel::ReceivedBunch(FInBunch& Bunch)
{
    for (;;)
    {
        FString Text;
        Bunch << Text;
        if (Bunch.IsError())
            break;
        Connection->Driver->Notify->NotifyReceivedText(Connection, *Text);
    }
}

// 0x00059327
void UControlChannel::FControlOutput::Serialize(const TCHAR* Text, EName Event)
{
    FOutBunch Bunch(Channel, 0);
    Bunch.bReliable = 1;
    FString Copy(Text);
    Bunch << Copy;
    if (!Bunch.IsError())
        Channel->SendBunch(&Bunch, 1);
    else
        GLog->Logf(NAME_DevNet, TEXT("Control channel bunch overflowed"));
}

// 0x00054ece
void UControlChannel::Destroy()
{
    if (ChannelDestroyedWithConnection(this, Connection))
        return;
    UChannel::Destroy();
}

// 0x00054ffc
void UFileChannel::Destroy()
{
    if (ChannelDestroyedWithConnection(this, Connection))
        return;
    if (SendFileAr)
    {
        delete SendFileAr;
        SendFileAr = nullptr;
    }
    if (OpenedLocally && Download)
    {
        Download->DownloadDone();
        delete Download;
    }
    UChannel::Destroy();
}

// 0x00059df0. the side that opened the channel downloads; the other side sends.
void UFileChannel::ReceivedBunch(FInBunch& Bunch)
{
    if (OpenedLocally)
    {
        Download->ReceiveData(Bunch.GetData(), Bunch.GetNumBytes());
        return;
    }

    if (Connection->Driver->AllowDownloads)
    {
        if (!SendFileAr)
        {
            FGuid Guid;
            Bunch << Guid;
            if (!Bunch.IsError())
            {
                UPackageMap* Map = Connection->PackageMap;
                for (INT i = 0; i < Map->List.Num(); i++)
                {
                    FPackageInfo& Info = Map->List[i];
                    if (Info.Guid == Guid && Info.URL != TEXT(""))
                    {
                        INT MaxSize = Connection->Driver->MaxDownloadSize;
                        if (MaxSize > 0 && GFileManager->FileSize(*Info.URL) > MaxSize)
                            break;
                        appStrncpy(SrcFilename, *Info.URL, 256);
                        if (Connection->Driver->Notify->NotifySendingFile(Connection, Guid))
                        {
                            SendFileAr = GFileManager->CreateFileReader(SrcFilename, 0, GLogDetail);
                            if (SendFileAr)
                            {
                                GLog->Logf(NAME_DevNet, LocalizeProgress(TEXT("NetSend"), TEXT("Engine")), SrcFilename);
                                PackageIndex = i;
                                return;
                            }
                        }
                    }
                }
            }
        }
        else
        {
            FString Text;
            Bunch << Text;
            if (!Bunch.IsError() && Text == TEXT("SKIP"))
            {
                GLog->Logf(TEXT("User skipped download of '%s'"), SrcFilename);
                Connection->PackageMap->RemovePackage(PackageIndex);
                return;
            }
        }
    }

    GLog->Logf(NAME_DevNet, LocalizeError(TEXT("NetInvalid"), TEXT("Engine")));
    FOutBunch CloseBunch(this, 1);
    SendBunch(&CloseBunch, 0);
}

// 0x0005a096. the sending side streams the file a bunch at a time.
void UFileChannel::Tick()
{
    UChannel::Tick();
    Connection->TimeSensitive = 1;

    static UBOOL LanPlay = ParseParam(appCmdLine(), TEXT("lanplay"));
    while (!OpenedLocally && SendFileAr && IsNetReady(LanPlay))
    {
        INT Size = MaxSendBytes();
        if (!Size)
            break;
        INT Remaining = Connection->PackageMap->List[PackageIndex].FileSize - SentData;
        FOutBunch Bunch(this, Remaining <= Size);
        Size = Min(Remaining, Size);
        TArray<BYTE> Buffer;
        Buffer.Add(Size);
        SendFileAr->Serialize(Buffer.GetData(), Size);
        SentData += Size;
        Bunch.Serialize(Buffer.GetData(), Size);
        Bunch.bReliable = 1;
        SendBunch(&Bunch, 0);
        Connection->FlushNet();
        if (Bunch.bClose)
        {
            delete SendFileAr;
            SendFileAr = nullptr;
        }
    }
}

// 0x00057602
void UNetConnection::Serialize(FArchive& Ar)
{
    UObject::Serialize(Ar);
    Ar << (UObject*&)PackageMap;
    for (INT i = 0; i < ARRAY_COUNT(Channels); i++)
        Ar << (UObject*&)Channels[i];
    Ar << (UObject*&)Download;
    if (Ar.IsCountingMem())
    {
        Ar << QueuedAcks << ResendAcks;
        // 0x5554e, 0x54d4e and the block at 0x3e84 only count memory and have no effect on the game
    }
}

// 0x00052ae2
void UNetConnection::Serialize(const TCHAR* Text, EName Event)
{
    UControlChannel* Control = (UControlChannel*)Channels[0];
    if (Control && !Control->Closing)
        Control->Output.Serialize(Text, Event);
}

// 0x00055628. the welcome lines that list the packages and download managers for the client.
void UNetConnection::SendPackageMap()
{
    for (INT i = 0; i < PackageMap->List.Num(); i++)
    {
        FPackageInfo& Info = PackageMap->List[i];
        FString Filename = *Info.URL;
        // strips directory and drive parts
        INT Pos;
        while ((Pos = Filename.InStr(TEXT("\\"))) != -1)
            Filename = Filename.Mid(Pos + 1);
        while ((Pos = Filename.InStr(TEXT(":"))) != -1)
            Filename = Filename.Mid(Pos + 1);
        while ((Pos = Filename.InStr(TEXT("/"))) != -1) // pc (engine 0x10569970): the xbox has no "/"
            Filename = Filename.Mid(Pos + 1);
        while ((Pos = Filename.InStr(TEXT("\\"))) != -1)
            Filename = Filename.Mid(Pos + 1);
        Logf(TEXT("USES GUID=%s PKG=%s FLAGS=%i SIZE=%i GEN=%i FNAME=%s"), Info.Guid.String(), Info.Parent->GetName(),
            Info.PackageFlags, Info.FileSize, Info.LocalGeneration, *Filename);
    }
    for (INT i = 0; i < Driver->DownloadManagers.Num(); i++)
    {
        UClass* DownloadClass = UObject::StaticLoadClass(UDownload::StaticClass(), nullptr, *Driver->DownloadManagers[i], nullptr, 2, nullptr);
        if (DownloadClass)
        {
            UDownload* Default = CastChecked<UDownload>(DownloadClass->GetDefaultObject());
            const FString Params = Default->DownloadParams;
            if ((*Params)[0])
                Logf(TEXT("DLMGR CLASS=%s PARAMS=%s COMPRESSION=%d"), DownloadClass->GetPathName(), *Params, Default->UseCompression);
        }
    }
}

// 0x000531e8
UBOOL UNetConnection::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
    if (ParseCommand(&Cmd, TEXT("GETPING")))
    {
        Ar.Logf(TEXT(" %i"), Max((INT)(BestLag * 1000.f), 5));
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("GETLOSS")))
    {
        Ar.Logf(TEXT(" %i"), (INT)InLossPct);
        return 1;
    }
    return UPlayer::Exec(Cmd, Ar);
}

// 0x00052b00
UBOOL UNetConnection::IsNetReady(UBOOL Saturate)
{
    if (Saturate)
        QueuedBytes = -Out.GetNumBytes();
    return Out.GetNumBytes() + QueuedBytes <= 0;
}

// 0x00052ca7
void UDownload::Serialize(FArchive& Ar)
{
    UObject::Serialize(Ar);
    Ar << (UObject*&)Connection;
}

// 0x00052cf3
void UDownload::Destroy()
{
    if (FileAr)
    {
        delete FileAr;
        FileAr = nullptr;
        GFileManager->Delete(TempFilename);
    }
    if (Connection && Connection->Download == this)
        Connection->Download = nullptr;
    Connection = nullptr;
    UObject::Destroy();
}

// 0x00052cc5. only optional packages can be skipped.
UBOOL UDownload::TrySkipFile()
{
    if (FileAr && (Info->PackageFlags & 2))
    {
        Skipped = 1;
        return 1;
    }
    return 0;
}

// pc (engine 0x10567240)
void UDownload::StaticConstructor()
{
    DownloadParams = TEXT("");
    UseCompression = 0;
}

// 0x00053f9b
void UDownload::ReceiveFile(UNetConnection* InConnection, INT InPackageIndex, const TCHAR* Params, UBOOL InCompression)
{
    PackageIndex = InPackageIndex;
    Connection = InConnection;
    Info = &InConnection->PackageMap->List[InPackageIndex];
}

// 0x00052ce1
void UDownload::DownloadError(const TCHAR* Message)
{
    appStrcpy(Error, Message);
}

// 0x000359ae. picks an unused numbered name in the directory.
static void MakeTempFilename(const TCHAR* Path, TCHAR* Result)
{
    static INT TempIndex = 0; // 0x00452318
    do
        appSprintf(Result, TEXT("%s%04X.tmp"), Path, TempIndex++);
    while (GFileManager->FileSize(Result) > 0);
}

// 0x00053fbb
void UDownload::ReceiveData(BYTE* Data, INT Count)
{
    if (Transfered == 0 && !FileAr)
    {
        GLog->Logf(NAME_DevNet, TEXT("Receiving package '%s'"), Info->Parent->GetName());
        GFileManager->MakeDirectory(*GSys->CachePath, 0);
        MakeTempFilename(*GSys->CachePath, TempFilename);
        FileAr = GFileManager->CreateFileWriter(TempFilename, 0, GLogDetail);
    }

    if (!FileAr)
    {
        DownloadError(LocalizeError(TEXT("NetOpen"), TEXT("Engine")));
        return;
    }

    if (Count > 0)
        FileAr->Serialize(Data, Count);

    if (!FileAr->IsError())
    {
        Transfered += Count;
        TCHAR Str1[256];
        TCHAR Str2[256];
        appSprintf(Str1, LocalizeProgress((Info->PackageFlags & 2) ? TEXT("ReceiveOptionalFile") : TEXT("ReceiveFile"), TEXT("Engine")), Info->Parent->GetName());
        appSprintf(Str2, LocalizeProgress(TEXT("ReceiveSize"), TEXT("Engine")), Info->FileSize / 1024, Transfered * 100.f / Info->FileSize);
        Connection->Driver->Notify->NotifyProgress(Str1, Str2, 4.0f);
    }
    else
    {
        DownloadError(*FString::Printf(LocalizeError(TEXT("NetWrite"), TEXT("Engine")), TempFilename));
    }
}

// the package compression chain. the classes only exist in this file on the xbox too.
class FCodec
{
public:
    virtual ~FCodec() {}
    virtual UBOOL Encode(FArchive& In, FArchive& Out) = 0;
    virtual UBOOL Decode(FArchive& In, FArchive& Out) = 0;
};

// vtable 0x003ccd80
class FBufferWriter : public FArchive
{
public:
    // 0x00052a74
    explicit FBufferWriter(TArray<BYTE>& InBytes) : Bytes(InBytes), Pos(0) { ArIsSaving = 1; }

    // 0x000548e5, pc (engine 0x1056c060). the bytes it adds are zeroed first.
    void Serialize(void* V, INT Length) override
    {
        if (Pos + Length > Bytes.Num())
            Bytes.AddZeroed(Pos + Length - Bytes.Num());
        memcpy(Bytes.GetData() + Pos, V, Length);
        Pos += Length;
    }
    // 0x00052a97
    INT Tell() override { return Pos; }
    // 0x000531c4
    INT TotalSize() override { return Bytes.Num(); }
    // 0x00052a9b
    void Seek(INT InPos) override { Pos = InPos; }

    TArray<BYTE>& Bytes;
    INT Pos;
};

// vtable 0x003ccde8
class FBufferReader : public FArchive
{
public:
    // 0x00052aa5
    explicit FBufferReader(TArray<BYTE>& InBytes) : Bytes(InBytes), Pos(0)
    {
        ArIsLoading = 1;
        ArIsPersistent = 1;
    }

    // 0x00053196
    void Serialize(void* V, INT Length) override
    {
        memcpy(V, Bytes.GetData() + Pos, Length);
        Pos += Length;
    }
    // 0x00052a97
    INT Tell() override { return Pos; }
    // 0x000531c4
    INT TotalSize() override { return Bytes.Num(); }
    // 0x000531d1
    UBOOL AtEnd() override { return Pos >= Bytes.Num(); }
    // 0x00052a9b
    void Seek(INT InPos) override { Pos = InPos; }

    TArray<BYTE>& Bytes;
    INT Pos;
};

// vtable 0x003cd17c
class FCodecRLE : public FCodec
{
public:
    static void EmitRun(FArchive& Out, BYTE Char, BYTE Count);
    UBOOL Encode(FArchive& In, FArchive& Out) override;
    UBOOL Decode(FArchive& In, FArchive& Out) override;
};

// 0x000533f2
void FCodecRLE::EmitRun(FArchive& Out, BYTE Char, BYTE Count)
{
    for (INT i = 0; i < Min<INT>(Count, 5); i++)
        Out.Serialize(&Char, 1);
    if (Count >= 5)
        Out.Serialize(&Count, 1);
}

// 0x00053382
UBOOL FCodecRLE::Encode(FArchive& In, FArchive& Out)
{
    BYTE PrevChar = 0, PrevCount = 0, B;
    while (!In.AtEnd())
    {
        In.Serialize(&B, 1);
        if (B != PrevChar || PrevCount == 255)
        {
            EmitRun(Out, PrevChar, PrevCount);
            PrevChar = B;
            PrevCount = 0;
        }
        PrevCount++;
    }
    EmitRun(Out, PrevChar, PrevCount);
    return 0;
}

// 0x000532f2
UBOOL FCodecRLE::Decode(FArchive& In, FArchive& Out)
{
    INT Count = 0;
    BYTE PrevChar = 0, B, C;
    while (!In.AtEnd())
    {
        In.Serialize(&B, 1);
        Out.Serialize(&B, 1);
        if (B != PrevChar)
        {
            PrevChar = B;
            Count = 1;
        }
        else if (++Count == 5)
        {
            In.Serialize(&C, 1);
            for (; C > 5; C--)
                Out.Serialize(&B, 1);
            Count = 0;
        }
    }
    return 1;
}

static INT    GCompressLength;  // 0x0045fd60
static BYTE*  GCompressBuffer;  // 0x0045fd64

// 0x00055ce0
static int CompareCompressPosition(const void* A, const void* B)
{
    const INT Left = *(const INT*)A;
    const INT Right = *(const INT*)B;
    const BYTE* P1 = GCompressBuffer + Left;
    const BYTE* P2 = GCompressBuffer + Right;
    for (INT Count = GCompressLength - Max(Left, Right); Count > 0; Count--, P1++, P2++)
    {
        if (*P1 < *P2)
            return -1;
        if (*P1 > *P2)
            return 1;
    }
    return Left - Right;
}

// vtable 0x003cd184
class FCodecBWT : public FCodec
{
public:
    UBOOL Encode(FArchive& In, FArchive& Out) override;
    UBOOL Decode(FArchive& In, FArchive& Out) override;
};

// 0x00055b83
UBOOL FCodecBWT::Encode(FArchive& In, FArchive& Out)
{
    TArray<BYTE> Buffer;
    Buffer.Add(0x40000);
    TArray<INT> Position;
    Position.Add(0x40001);
    GCompressBuffer = Buffer.GetData();
    INT First = 0, Last = 0;
    while (!In.AtEnd())
    {
        GCompressLength = Min(In.TotalSize() - In.Tell(), 0x40000);
        In.Serialize(GCompressBuffer, GCompressLength);
        for (INT i = 0; i < GCompressLength + 1; i++)
            Position[i] = i;
        qsort(Position.GetData(), GCompressLength + 1, sizeof(INT), CompareCompressPosition);
        for (INT i = 0; i < GCompressLength + 1; i++)
        {
            if (Position[i] == 1)
                First = i;
            else if (Position[i] == 0)
                Last = i;
        }
        Out.Serialize(&GCompressLength, 4);
        Out.Serialize(&First, 4);
        Out.Serialize(&Last, 4);
        for (INT i = 0; i < GCompressLength + 1; i++)
            Out.Serialize(GCompressBuffer + (Position[i] ? Position[i] - 1 : 0), 1);
    }
    return 0;
}

// 0x00055d57
UBOOL FCodecBWT::Decode(FArchive& In, FArchive& Out)
{
    TArray<BYTE> Buffer;
    Buffer.Add(0x40001);
    TArray<INT> Temp;
    Temp.Add(0x40001);
    INT Counts[257], Starts[257];
    while (!In.AtEnd())
    {
        INT Length, First, Last;
        In.Serialize(&Length, 4);
        In.Serialize(&First, 4);
        In.Serialize(&Last, 4);
        Length++;
        In.Serialize(Buffer.GetData(), Length);

        for (INT i = 0; i < 257; i++)
            Counts[i] = 0;
        for (INT i = 0; i < Length; i++)
            Counts[i == Last ? 256 : Buffer[i]]++;
        INT Sum = 0;
        for (INT i = 0; i < 257; i++)
        {
            Starts[i] = Sum;
            Sum += Counts[i];
            Counts[i] = 0;
        }
        for (INT i = 0; i < Length; i++)
        {
            const INT Index = i == Last ? 256 : Buffer[i];
            Temp[Starts[Index] + Counts[Index]++] = i;
        }
        INT Pos = First;
        for (INT i = 0; i < Length - 1; i++)
        {
            Out.Serialize(Buffer.GetData() + Pos, 1);
            Pos = Temp[Pos];
        }
    }
    // pc (engine 0x105707e0): 1. nothing reads it.
    return 1;
}

// vtable 0x003cd18c
class FCodecMTF : public FCodec
{
public:
    UBOOL Encode(FArchive& In, FArchive& Out) override;
    UBOOL Decode(FArchive& In, FArchive& Out) override;
};

// 0x00053435
UBOOL FCodecMTF::Encode(FArchive& In, FArchive& Out)
{
    BYTE List[256], B, C;
    for (INT i = 0; i < 256; i++)
        List[i] = (BYTE)i;
    while (!In.AtEnd())
    {
        In.Serialize(&B, 1);
        INT i = 0;
        while (i < 256 && List[i] != B)
            i++;
        C = (BYTE)i;
        Out.Serialize(&C, 1);
        for (; i > 0; i--)
            List[i] = List[i - 1];
        List[0] = B;
    }
    return 0;
}

// 0x000534c9
UBOOL FCodecMTF::Decode(FArchive& In, FArchive& Out)
{
    BYTE List[256], B, C;
    for (INT i = 0; i < 256; i++)
        List[i] = (BYTE)i;
    while (!In.AtEnd())
    {
        In.Serialize(&B, 1);
        C = List[B];
        Out.Serialize(&C, 1);
        for (INT i = B; i > 0; i--)
            List[i] = List[i - 1];
        List[0] = C;
    }
    // pc (engine 0x1056a2f0): 1. nothing reads it.
    return 1;
}

// 0x18 bytes on the xbox
struct FHuffman
{
    INT             Ch;
    INT             Count;
    TArray<FHuffman*> Child;
    TArray<BYTE>    Bits;

    // 0x00055f95
    explicit FHuffman(INT InCh) : Ch(InCh), Count(0) {}
    // 0x00055fc2
    ~FHuffman()
    {
        for (INT i = 0; i < Child.Num(); i++)
            delete Child[i];
    }
    // 0x00056011
    void ReadTable(FBitReader& Reader)
    {
        if (Reader.ReadBit())
        {
            Child.Add(2);
            for (INT i = 0; i < Child.Num(); i++)
            {
                Child[i] = new FHuffman(-1);
                Child[i]->ReadTable(Reader);
            }
        }
        else
        {
            BYTE B;
            Reader.Serialize(&B, 1);
            Ch = B;
        }
    }
    // 0x00058674
    void WriteTable(FBitWriter& Writer)
    {
        Writer.WriteBit(Child.Num() != 0);
        if (Child.Num())
        {
            for (INT i = 0; i < Child.Num(); i++)
                Child[i]->WriteTable(Writer);
        }
        else
        {
            BYTE B = (BYTE)Ch;
            Writer.Serialize(&B, 1);
        }
    }
    // 0x000586d7
    void PrependBit(BYTE B)
    {
        Bits.FArray::Insert(0, 1, sizeof(BYTE));
        Bits[0] = B;
        for (INT i = 0; i < Child.Num(); i++)
            Child[i]->PrependBit(B);
    }
};

// vtable 0x003cd194
class FCodecHuffman : public FCodec
{
public:
    UBOOL Encode(FArchive& In, FArchive& Out) override;
    UBOOL Decode(FArchive& In, FArchive& Out) override;
};

// 0x00058369. the xbox never sorts the node list, so the tree is not optimal and only trailing
// unused symbols are dropped. faithful.
UBOOL FCodecHuffman::Encode(FArchive& In, FArchive& Out)
{
    const INT SavedPos = In.Tell();
    INT Total = 0;
    TArray<FHuffman*> Nodes;
    Nodes.Add(256);
    for (INT i = 0; i < 256; i++)
        Nodes[i] = new FHuffman(i);
    TArray<FHuffman*> Index(Nodes);

    while (!In.AtEnd())
    {
        BYTE B;
        In.Serialize(&B, 1);
        Nodes[B]->Count++;
        Total++;
    }
    In.Seek(SavedPos);
    Out.Serialize(&Total, 4);

    while (Nodes.Num() > 1 && Nodes.Last()->Count == 0)
    {
        delete Nodes.Pop();
    }

    INT BitCount = Nodes.Num() * 9;
    while (Nodes.Num() > 1)
    {
        FHuffman* Node = new FHuffman(-1);
        Node->Child.Add(2);
        Node->Child[0] = Node->Child[1] = nullptr;
        for (INT i = 0; i < Node->Child.Num(); i++)
        {
            Node->Child[i] = Nodes.Pop();
            Node->Child[i]->PrependBit((BYTE)i);
            Node->Count += Node->Child[i]->Count;
        }
        INT Where = 0;
        while (Where < Nodes.Num() && Nodes[Where]->Count >= Node->Count)
            Where++;
        Nodes.FArray::Insert(Where, 1, sizeof(FHuffman*));
        Nodes[Where] = Node;
        BitCount++;
    }

    FHuffman* Root = Nodes.Pop();
    while (!In.AtEnd())
    {
        BYTE B;
        In.Serialize(&B, 1);
        BitCount += Index[B]->Bits.Num();
    }
    In.Seek(SavedPos);

    FBitWriter Writer(BitCount);
    Root->WriteTable(Writer);
    while (!In.AtEnd())
    {
        BYTE B;
        In.Serialize(&B, 1);
        FHuffman* P = Index[B];
        for (INT i = 0; i < P->Bits.Num(); i++)
            Writer.WriteBit(P->Bits[i]);
    }
    Out.Serialize(Writer.GetData(), Writer.GetNumBytes());
    delete Root;
    return 0;
}

// 0x00055eb7
UBOOL FCodecHuffman::Decode(FArchive& In, FArchive& Out)
{
    INT Total;
    In.Serialize(&Total, 4);
    TArray<BYTE> Bytes;
    Bytes.Add(In.TotalSize() - In.Tell());
    In.Serialize(Bytes.GetData(), Bytes.Num());
    FBitReader Reader(Bytes.GetData(), Bytes.Num() * 8);
    FHuffman Root(-1);
    Root.ReadTable(Reader);
    while (Total > 0)
    {
        Total--;
        FHuffman* Node = &Root;
        while (Node->Ch == -1)
            Node = Node->Child[Reader.ReadBit()];
        BYTE B = (BYTE)Node->Ch;
        Out.Serialize(&B, 1);
    }
    // pc (engine 0x10570a40): 1. nothing reads it.
    return 1;
}

// vtable 0x003cd3c8
class FCodecFull : public FCodec
{
public:
    // 0x00053f5c
    ~FCodecFull() override
    {
        for (INT i = 0; i < Codecs.Num(); i++)
            delete Codecs[i];
    }
    // 0x000561bd
    void AddCodec(FCodec* Codec) { Codecs.AddItem(Codec); }

    // 0x00056179
    UBOOL Encode(FArchive& In, FArchive& Out) override
    {
        Code(In, Out, 1, 0, &FCodec::Encode);
        // pc (engine 0x105711a0): 0. nothing reads it.
        return 0;
    }
    // 0x00056198
    UBOOL Decode(FArchive& In, FArchive& Out) override
    {
        Code(In, Out, -1, Codecs.Num() - 1, &FCodec::Decode);
        return 1;
    }

private:
    // 0x000560b8
    void Code(FArchive& In, FArchive& Out, INT Step, INT First, UBOOL (FCodec::*Func)(FArchive&, FArchive&))
    {
        TArray<BYTE> InData, OutData;
        for (INT i = 0; i < Codecs.Num(); i++)
        {
            FBufferReader Reader(InData);
            FBufferWriter Writer(OutData);
            (Codecs[i * Step + First]->*Func)(i == 0 ? In : Reader, i == Codecs.Num() - 1 ? Out : Writer);
            if (i < Codecs.Num() - 1)
            {
                InData = OutData;
                OutData.Empty();
            }
        }
    }

    TArray<FCodec*> Codecs;
};

// the decode step of UDownload::DownloadDone (0x0005be93), inline there: rle, bwt, mtf, rle, huffman
static void DecodeCompressedPackage(FArchive* Reader, FArchive* Writer)
{
    FCodecFull Codec;
    Codec.AddCodec(new FCodecRLE);
    Codec.AddCodec(new FCodecBWT);
    Codec.AddCodec(new FCodecMTF);
    Codec.AddCodec(new FCodecRLE);
    Codec.AddCodec(new FCodecHuffman);
    Codec.Decode(*Reader, *Writer);
}

// 0x0005be93
void UDownload::DownloadDone()
{
    if (FileAr)
    {
        delete FileAr;
        FileAr = nullptr;
    }

    FNetworkNotify* Notify = Connection->Driver->Notify;
    if (Skipped)
    {
        GLog->Logf(TEXT("Skipped download of '%s'"), Info->Parent->GetName());
        GFileManager->Delete(TempFilename);
        TCHAR Msg[256];
        appSprintf(Msg, TEXT("Skipped '%s'"), Info->Parent->GetName());
        Notify->NotifyProgress(TEXT("Success"), Msg, 4.0f);
        Notify->NotifyReceivedFile(Connection, PackageIndex, TEXT(""), 1);
        return;
    }

    TCHAR Dest[256];
    appSprintf(Dest, TEXT("%s\\%s.uxx"), *GSys->CachePath, Info->Guid.String());

    if (!Error[0] && Transfered == 0)
        DownloadError(*FString::Printf(LocalizeError(TEXT("NetRefused"), TEXT("Engine")), Info->Parent->GetName()));

    if (!Error[0] && Compression)
    {
        // the file received is compressed: expand it to a second temp file
        TCHAR Compressed[256];
        appStrcpy(Compressed, TempFilename);
        MakeTempFilename(*GSys->CachePath, TempFilename);

        FArchive* Reader = GFileManager->CreateFileReader(Compressed, 0, GLogDetail);
        FArchive* Writer = GFileManager->CreateFileWriter(TempFilename, 0, GLogDetail);
        if (!Reader || !Writer)
        {
            DownloadError(LocalizeError(TEXT("NetOpen"), TEXT("Engine")));
        }
        else
        {
            INT Magic = 0;
            Reader->Serialize(&Magic, 4);
            if (Magic == 0x162e)
            {
                FString EmbeddedName;
                *Reader << EmbeddedName;
                DecodeCompressedPackage(Reader, Writer);
            }
            else
            {
                DownloadError(LocalizeError(TEXT("NetSize"), TEXT("Engine")));
            }
        }
        if (Reader)
        {
            GFileManager->Delete(Compressed);
            delete Reader;
        }
        if (Writer)
            delete Writer;
    }

    if (!Error[0])
    {
        if (GFileManager->FileSize(TempFilename) != Info->FileSize)
            DownloadError(LocalizeError(TEXT("NetSize"), TEXT("Engine")));
        if (!Error[0] && !GFileManager->Move(Dest, TempFilename, 1, 0, 0))
            DownloadError(LocalizeError(TEXT("NetMove"), TEXT("Engine")));
    }

    if (!Error[0])
    {
        FConfigCacheIni CacheIni;
        TCHAR IniName[256];
        appSprintf(IniName, TEXT("%s\\cache.ini"), *GSys->CachePath);
        CacheIni.SetString(TEXT("Cache"), Info->Guid.String(), *Info->URL ? *Info->URL : Info->Parent->GetName(), IniName);
        TCHAR Msg[256];
        appSprintf(Msg, TEXT("Received '%s'"), Info->Parent->GetName());
        Notify->NotifyProgress(TEXT("Success"), Msg, 4.0f);
        Notify->NotifyReceivedFile(Connection, PackageIndex, Error, 0);
    }
    else
    {
        GFileManager->Delete(TempFilename);
        Notify->NotifyReceivedFile(Connection, PackageIndex, Error, 0);
    }
}

// 0x00052d38
void UChannelDownload::Serialize(FArchive& Ar)
{
    UDownload::Serialize(Ar);
    Ar << (UObject*&)Ch;
}

// 0x00052d59
void UChannelDownload::Destroy()
{
    if (Ch && Ch->Download == this)
        Ch->Download = nullptr;
    Ch = nullptr;
    UDownload::Destroy();
}

// 0x0005a86d
UBOOL UChannelDownload::TrySkipFile()
{
    if (Ch && UDownload::TrySkipFile())
    {
        FOutBunch Bunch(Ch, 1);
        FString Text(TEXT("SKIP"));
        Bunch << Text;
        Bunch.bReliable = 1;
        Ch->SendBunch(&Bunch, 0);
        return 1;
    }
    return 0;
}

// pc (engine 0x105677f0)
void UChannelDownload::StaticConstructor()
{
    DownloadParams = TEXT("Enabled");
}

// 0x0005a8e2
void UChannelDownload::ReceiveFile(UNetConnection* InConnection, INT InPackageIndex, const TCHAR* Params, UBOOL InCompression)
{
    UDownload::ReceiveFile(InConnection, InPackageIndex, Params, InCompression);
    Ch = (UFileChannel*)Connection->CreateChannel(3, 1, INDEX_NONE);
    if (!Ch)
    {
        DownloadError(LocalizeError(TEXT("ChAllocate"), TEXT("Engine")));
        DownloadDone();
        return;
    }
    Ch->Download = this;
    Ch->PackageIndex = PackageIndex;
    FOutBunch Bunch(Ch, 0);
    Bunch << Info->Guid;
    Bunch.bReliable = 1;
    Ch->SendBunch(&Bunch, 0);
}

// 0x0005754f
UNetConnection::UNetConnection()
    : URL(nullptr)
    , LastOut(new FOutBunch())
    , Out(0)
{
}

// 0x0005b47f
UNetConnection::UNetConnection(UNetDriver* InDriver, const FURL& InURL)
    : Driver(InDriver)
    , State(USOCK_Invalid)
    , URL(InURL)
    , ProtocolVersion(1)
    , MaxPacket(0)
    , NegotiatedVer(ENGINE_MIN_NET_VERSION)
    , LastReceiveTime(Driver->Time)
    , LastSendTime(Driver->Time)
    , LastTickTime(Driver->Time)
    , UnknownE8(0.0)
    , QueuedBytes(0)
    , LastOut(new FOutBunch())
    , StatUpdateTime(Driver->Time)
    , StatPeriod(1.0f)
    , BestLag(9999.f)
    , AvgLag(9999.f)
    , LagAcc(9999.f)
    , BestLagAcc(9999.f)
    , Out(0)
    , InPacketId(INDEX_NONE)
    , OutAckPacketId(INDEX_NONE)
    , CDKeyLocalID(INDEX_NONE)
{
    Parse(appCmdLine(), TEXT("PktLoss="), PktLoss);
    Parse(appCmdLine(), TEXT("PktOrder="), PktOrder);
    Parse(appCmdLine(), TEXT("PktDup="), PktDup);
    Parse(appCmdLine(), TEXT("PktLag="), PktLag);

    UPlayer* Defaults = (UPlayer*)UPlayer::StaticClass()->GetDefaultObject();
    INT Speed = InURL.HasOption(TEXT("LAN")) ? Defaults->ConfiguredLanSpeed : Defaults->ConfiguredInternetSpeed;
    CurrentNetSpeed = Speed ? Max(Speed, 1800) : 2600;

    // the package map is a subobject of this connection
    PackageMap = new(this) UPackageMapLevel(this);
}

// 0x00055a73
void UNetConnection::InitOut()
{
    Out = FBitWriter(MaxPacket * 8);
}

// 0x00054962
void UNetConnection::PurgeAcks()
{
    for (INT i = 0; i < ResendAcks.Num(); i++)
        SendAck(ResendAcks[i], 0);
    ResendAcks.Empty(32);
}

// 0x00055139
void UNetConnection::SendAck(INT AckPacketId, UBOOL FirstTime)
{
    if (InternalAck)
        return;

    if (FirstTime)
    {
        PurgeAcks();
        QueuedAcks.AddItem(AckPacketId);
    }
    PreSend(appCeilLogTwo(MAX_PACKETID) + 1);
    Out.WriteBit(1);
    Out.WriteInt(AckPacketId, MAX_PACKETID);
    AllowMerge = 0;
    PostSend();
}

// 0x00057ae7
void UNetConnection::Tick()
{
    AssertValid();

    // the -PktLag test option holds packets back
    if (PktLag)
    {
        for (INT i = 0; i < Delayed.Num(); i++)
        {
            if (appSeconds() > Delayed[i].SendTime)
            {
                LowLevelSend(Delayed[i].Data.GetData(), Delayed[i].Data.Num());
                Delayed.Remove(i);
                i--;
            }
        }
    }

    DOUBLE Now = appSeconds();
    CountedFrames++;
    FrameTime = Now - LastTime;
    LastTime = Now;
    INT Frames = CountedFrames;
    CumulativeTime += FrameTime;
    if (CumulativeTime > 1.0)
    {
        CountedFrames = 0;
        AverageFrameTime = CumulativeTime / Frames;
        CumulativeTime = 0.0;
    }

    if (InternalAck)
    {
        LastReceiveTime = Driver->Time;
        for (INT i = OpenChannels.Num() - 1; i >= 0; i--)
        {
            UChannel* It = OpenChannels[i];
            for (FOutBunch* Bunch = It->OutRec; Bunch; Bunch = Bunch->Next)
                Bunch->ReceivedAck = 1;
            It->OpenAcked = 1;
            It->ReceivedAcks();
        }
    }

    // update the per-second stats
    FLOAT DeltaStat = (FLOAT)(Driver->Time - StatUpdateTime);
    if (DeltaStat > StatPeriod)
    {
        FLOAT Scale = 1.0f / DeltaStat;
        InBunchesPerSec = InBunches * Scale;
        InRate = InBytes * Scale;
        OutBunchesPerSec = OutBunches * Scale;
        OutRate = OutBytes * Scale;
        InOrderPerSec = InOrder * Scale;
        FLOAT InPps = InPackets * Scale;
        FLOAT OutPps = OutPackets * Scale;
        InPacketsPerSec = InPps;
        OutPacketsPerSec = OutPps;
        OutOrderPerSec = OutOrder * Scale;

        FLOAT OutDiv = OutPps < 1.0f ? 1.0f : OutPps;
        FLOAT InDiv = InPacketsLost + InPps;
        OutLossPct = (OutPacketsLost / OutDiv) * 100.0f;
        if (InDiv < 1.0f)
            InDiv = 1.0f;
        InLossPct = (InPacketsLost / InDiv) * 100.0f;

        if (LagCount)
            AvgLag = LagAcc / LagCount;
        BestLag = AvgLag;

        if (OutLossPct > 20.0f || InLossPct > 20.0f)
            BadLossPeriods++;
        else
            BadLossPeriods = 0;

        if (Actor)
        {
            FLOAT Loss = (OutLossPct < InLossPct ? InLossPct : OutLossPct) * 0.01f;
            AHUD* HUD = Actor->myHUD;
            if (HUD)
            {
                UBOOL Bad = 0;
                if (!InternalAck
                    && (Loss * 1.2 + AvgLag > 0.8 || (1.0f - Loss) * CurrentNetSpeed < 2000.0f)
                    && ActorChannels.Find(Actor) && *ActorChannels.Find(Actor))
                    Bad = 1;
                else if (InPps < 2.0f)
                    Bad = 1;
                HUD->bBadConnectionAlert = Bad ? 1 : 0;
            }
        }

        LagAcc = 0.f;
        BestLagAcc = 9999.f;
        InBytes = 0;
        OutBytes = 0;
        InPackets = 0;
        OutPackets = 0;
        InBunches = 0;
        OutBunches = 0;
        InPacketsLost = 0;
        OutPacketsLost = 0;
        InOrder = 0;
        OutOrder = 0;
        LagCount = 0;
        StatUpdateTime = Driver->Time;
    }

    FLOAT Refill = CurrentNetSpeed * (FLOAT)(Driver->Time - LastTickTime);
    LastTickTime = Driver->Time;
    QueuedBytes -= (INT)Refill;
    FLOAT MinQueued = 0.f - Refill * 2.0f;
    if (MinQueued > (FLOAT)QueuedBytes)
        QueuedBytes = (INT)MinQueued;

    FLOAT Timeout = Driver->InitialConnectTimeout;
    if (State != USOCK_Pending && Actor && (Actor->bPendingDestroy || Actor->bShortConnectTimeOut))
        Timeout = Actor->bPendingDestroy ? 2.0f : Driver->ConnectionTimeout;

    FLOAT Elapsed = (FLOAT)(Driver->Time - LastReceiveTime);
    if (Elapsed > Timeout)
    {
        if (State != USOCK_Closed)
            GLog->Logf(NAME_DevNet, TEXT("Connection timed out after %f seconds (%f)"), Timeout, Elapsed);
        State = USOCK_Closed;
    }
    else
    {
        for (INT i = OpenChannels.Num() - 1; i >= 0; i--)
            OpenChannels[i]->Tick();
        if (!Channels[0] && (OutReliable[0] || InReliable[0]))
            State = USOCK_Closed;
    }

    // pc (engine 0x10571df0): a client whose connection is still pending after 15 seconds is not retried; the xbox
    // sent itself RETRY_CONNECTION once

    PurgeAcks();
    if (TimeSensitive || Driver->Time - LastSendTime > Driver->KeepAliveTime)
        FlushNet();

    if (Download)
        Download->Tick();
}

// 0x000aeffa
UBOOL UPackageCheckInfo::VerifyID(FString ID)
{
    for (INT i = 0; i < Unknown30.Num(); i++)
    {
        if (Unknown30[i] == ID)
            return 1;
    }
    return 0;
}

// 0x000af043
void UPackageCheckInfo::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    if (Ar.IsLoading())
    {
        Ar << Unknown28 << Unknown30;
        if (Ar.Ver() > 0x78)
        {
            Ar << Unknown38 << Unknown3C;
        }
        else
        {
            Unknown38 = 0;
            Unknown3C = 0;
        }
    }
    else if (Ar.IsSaving())
    {
        Ar << Unknown28 << Unknown30 << Unknown38 << Unknown3C;
    }
}
