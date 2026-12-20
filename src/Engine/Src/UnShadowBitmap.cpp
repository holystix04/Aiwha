// shadow bitmaps: an actor drawn from its light into a render target, then blurred into the material.
#include "EngineClasses.h"
#include "UnRender.h"
#include "UnEngineGlobals.h"
#include "UnRenderUtil.h"
#include <cmath>

// 0x0047ee30. materials asked for this frame.
static TArray<UShadowBitmapMaterial*> GShadowBitmaps;
// 0x0047ee2c. the shared target the actor is drawn into before the blur.
static FAuxRenderTarget* GShadowDrawTarget = nullptr;
// port: the light each shadow's current image was drawn from. images are drawn after the frame's scene and only one
// a frame (ShadowsPerFrame, 1 on the xbox), but the projector took the caster's newest size each tick, so a stale image
// was stretched to a size it was not drawn at: shadows grew and shrank while their caster animated in place.
struct FShadowDrawnLight
{
    INT FOV;
    FVector Direction;
    FLOAT Distance;
};
static TMap<UShadowBitmapMaterial*, FShadowDrawnLight> GShadowDrawnLights;

namespace
{
// xbox vtable 0x003db2f0. draws everything in one flat colour, passing only geometry and state through.
class FShadowRenderInterface : public FRenderInterface
{
public:
    BYTE Darkness;           // 0x04
    FRenderInterface* Inner; // 0x08

    // 0x0011b731
    FShadowRenderInterface(FRenderInterface* InInner, BYTE InDarkness)
        : Darkness(InDarkness), Inner(InInner)
    {
        Inner->PushState(0x8000000e);
        Inner->EnableLighting(0, 0, 0, nullptr, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
    }
    ~FShadowRenderInterface() { Inner->PopState(0); }

    void PushState(DWORD Flags) override { Inner->PushState(Flags); }
    void PopState(DWORD Flags) override { Inner->PopState(Flags); }
    UBOOL SetRenderTarget(FRenderTarget* RenderTarget, UBOOL bOwnDepthBuffer) override { return Inner->SetRenderTarget(RenderTarget, bOwnDepthBuffer); }
    UBOOL SetCubeRenderTarget(FDynamicCubemap* Cubemap, INT Face, INT Unknown) override { return 0; }
    void SetViewport(INT X, INT Y, INT Width, INT Height) override { Inner->SetViewport(X, Y, Width, Height); }
    void Clear(UBOOL UseColor, FColor Color, UBOOL UseDepth, FLOAT Depth, UBOOL UseStencil, DWORD Stencil) override { Inner->Clear(UseColor, Color, UseDepth, Depth, UseStencil, Stencil); }
    void PushHit(const BYTE* Data, INT Count) override { Inner->PushHit(Data, Count); }
    void PopHit(INT Count, UBOOL Force) override { Inner->PopHit(Count, Force); }
    void SetCullMode(ECullMode CullMode) override {}
    void SetAmbientLight(FColor Color) override {}
    void EnableLighting(UBOOL UseDynamic, UBOOL UseStatic, UBOOL Modulate2X, FBaseTexture* Lightmap, UBOOL LightingOnly, const FSphere& LitSphere, INT Unknown) override {}
    void SetLight(INT LightIndex, FDynamicLight* Light, FLOAT Scale) override {}
    void SetShaderLight(INT LightIndex, FDynamicLight* Light, FLOAT Scale) override {}
    void SetNPatchTesselation(FLOAT Tesselation) override {}
    void SetDistanceFog(UBOOL Enable, FLOAT FogStart, FLOAT FogEnd, FColor Color) override {}
    UBOOL EnableFog(UBOOL Enable) override { return 0; }
    UBOOL IsFogEnabled() override { return 0; }
    void SetGlobalColor(FColor Color) override {}
    void SetTransform(ETransformType Type, const FMatrix& Matrix) override { Inner->SetTransform(Type, Matrix); }
    UBOOL SetHardwareShaderMaterial(UHardwareShader* Material, FString* ErrorString, UMaterial** ErrorMaterial) override { return 0; }
    UBOOL ShowAlpha(UMaterial* Material) override { return 0; }
    UBOOL IsShadowInterface() override { return 1; }
    void SetAntiAliasing(INT Level) override {}
    void CopyBackBufferToTarget(FAuxRenderTarget* Target) override {}
    void SetLODDiffuseFade(FLOAT Distance) override {}
    void SetLODSpecularFade(FLOAT Distance) override {}
    void SetStencilOp(INT Test, DWORD Ref, DWORD Mask, INT FailOp, INT ZFailOp, INT PassOp, DWORD WriteMask) override { Inner->SetStencilOp(Test, Ref, Mask, FailOp, ZFailOp, PassOp, WriteMask); }
    void EnableStencil(UBOOL Enable) override { Inner->EnableStencil(Enable); }
    void EnableDepth(UBOOL Enable) override { Inner->EnableDepth(Enable); }
    void SetPrecacheMode(INT PrecacheMode) override { Inner->SetPrecacheMode(PrecacheMode); }
    void SetZBias(INT ZBias) override { Inner->SetZBias(ZBias); }
    INT SetVertexStreams(EVertexShader Shader, FVertexStream** Streams, INT NumStreams) override { return Inner->SetVertexStreams(Shader, Streams, NumStreams); }
    INT SetDynamicStream(EVertexShader Shader, FVertexStream* Stream) override { return Inner->SetDynamicStream(Shader, Stream); }
    INT SetIndexBuffer(FIndexBuffer* IndexBuffer, INT BaseIndex) override { return Inner->SetIndexBuffer(IndexBuffer, BaseIndex); }
    INT SetDynamicIndexBuffer(FIndexBuffer* IndexBuffer, INT BaseIndex) override { return Inner->SetDynamicIndexBuffer(IndexBuffer, BaseIndex); }
    void DrawPrimitive(EPrimitiveType PrimitiveType, INT FirstIndex, INT NumPrimitives, INT MinIndex, INT MaxIndex) override { Inner->DrawPrimitive(PrimitiveType, FirstIndex, NumPrimitives, MinIndex, MaxIndex); }
    void PixoSetHint(DWORD Hint) override {}
    void PixoResetHint(DWORD Hint) override {}
    UTexture* PixoCreateTexture(FRenderTarget* RenderTarget, UBOOL CreateMips) override { return NULL; }
    UBOOL PixoIsVisible(FBox& Box) override { return 1; }
    UBOOL IsVertexBufferBusy(FVertexStream* Stream) override { return Inner->IsVertexBufferBusy(Stream); }
    void SetFillMode(INT FillMode) override { Inner->SetFillMode(FillMode); }
    INT SetUserStream(EVertexShader Shader, FVertexStream* Stream) override { return Inner->SetUserStream(Shader, Stream); }
    INT BeginPushPrimitives(INT NumPrimitives, INT Stride, void** Data, EPrimitiveType PrimitiveType) override { return Inner->BeginPushPrimitives(NumPrimitives, Stride, Data, PrimitiveType); }
    UBOOL EndPushPrimitives() override { return Inner->EndPushPrimitives(); }
    UBOOL DrawPrimitiveUP(INT NumPrimitives, INT Stride, void* Data, EPrimitiveType PrimitiveType) override { return Inner->DrawPrimitiveUP(NumPrimitives, Stride, Data, PrimitiveType); }
    DWORD* BeginPush(DWORD Size, UBOOL SetupMaterial, UBOOL ResetTexCoords) override { return Inner->BeginPush(Size, SetupMaterial, ResetTexCoords); }
    void EndPush(DWORD* Push) override { Inner->EndPush(Push); }
    void SetupPushPasses(INT* Passes, UBOOL Unknown) override { Inner->SetupPushPasses(Passes, Unknown); }
    UBOOL CopyBackBufferTo(void* Surface) override { return Inner->CopyBackBufferTo(Surface); }
    void KickPushBuffer() override { Inner->KickPushBuffer(); }
    DWORD InsertFence() override { return Inner->InsertFence(); }
    UBOOL BeginOcclusionQuery() override { return Inner->BeginOcclusionQuery(); }
    UBOOL EndOcclusionQuery(DWORD QueryNum) override { return Inner->EndOcclusionQuery(QueryNum); }
    UBOOL GetOcclusionQueryResults(DWORD QueryNum, DWORD& Pixels) override { return Inner->GetOcclusionQueryResults(QueryNum, Pixels); }
    FMatrix GetTransform(ETransformType Type) const override { return FMatrix::Identity; }

    // 0x0011bcc4. a shader keeps its opacity; everything else becomes the flat colour.
    void SetMaterial(UMaterial* Material, FString* ErrorString, UMaterial** ErrorMaterial, INT* NumPasses) override
    {
        UShader* Shader = Cast<UShader>(Material);

        static UConstantColor* Flat = nullptr;
        if (!Flat)
        {
            Flat = static_cast<UConstantColor*>(UObject::StaticConstructObject(UConstantColor::StaticClass()));
            GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&Flat));
        }
        const BYTE Grey = (BYTE)(0x7f - (Darkness >> 1));
        Flat->Color = FColor(Grey, Grey, Grey, 255);

        if (!Shader)
        {
            Inner->SetMaterial(Flat, nullptr, nullptr, nullptr);
            Flat->MaterialCacheFlags = 0x80000000;
        }
        else
        {
            static UShader* FlatShader = nullptr;
            if (!FlatShader)
            {
                FlatShader = static_cast<UShader*>(UObject::StaticConstructObject(UShader::StaticClass()));
                GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&FlatShader));
            }
            FlatShader->Diffuse = Flat;
            FlatShader->Opacity = Shader->Opacity;
            FlatShader->MaterialCacheFlags = 0x80000000;
            Inner->SetMaterial(FlatShader, nullptr, nullptr, nullptr);
        }
    }
};

// xbox vtable 0x003db3d4. the shadow caster's view; attachments are left out.
class FShadowSceneNode : public FActorSceneNode
{
public:
    // 0x0011b789
    FShadowSceneNode(UViewport* InViewport, FRenderTarget* InTarget, AActor* InActor, AActor* Camera,
        const FVector& CameraLocation, const FRotator& CameraRotation, FLOAT CameraFOV)
        : FActorSceneNode(InViewport, InTarget, InActor, Camera, CameraLocation, CameraRotation, CameraFOV, 0)
    {
    }

    // 0x000c8e5f
    FSceneNode* GetLodSceneNode() override
    {
        FSceneNode* Lod = reinterpret_cast<FSceneNode*>(Viewport->Unknown184);
        return Lod ? Lod : this;
    }
    // pc (engine 0x104fbdf0): an attachment that casts actor shadows is drawn into the caster's shadow; the xbox
    // (0x00070cb0) leaves every attachment out.
    UBOOL FilterAttachment(AActor* AttachedActor) override { return !AttachedActor || AttachedActor->bActorShadows; }
};

// 0x0011bdde. fills a target with one colour, drawn so depth is left alone.
void ClearShadowTarget(FAuxRenderTarget* Target, FRenderInterface* RI, FColor Color)
{
    static UProxyBitmapMaterial* Proxy = nullptr;
    if (!Proxy)
    {
        Proxy = static_cast<UProxyBitmapMaterial*>(UObject::StaticConstructObject(UProxyBitmapMaterial::StaticClass()));
        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&Proxy));
        static FSolidColorTexture White(FColor(0xff, 0xff, 0xff, 0xff));
        Proxy->SetTextureInterface(&White);
    }
    static UFinalBlend* Blend = nullptr;
    if (!Blend)
    {
        Blend = static_cast<UFinalBlend*>(UObject::StaticConstructObject(UFinalBlend::StaticClass()));
        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&Blend));
        Blend->Material = Proxy;
        Blend->FrameBufferBlending = 0;
        Blend->ZWrite = 0;
        Blend->ZTest = 0;
        Blend->TwoSided = 1;
        Blend->OverrideAlpha = 1;
        Blend->AlphaEnable = 0;
    }
    FLOAT Height = (FLOAT)Target->GetHeight();
    FLOAT Width = (FLOAT)Target->GetWidth();
    FCanvasUtil Canvas(Target, RI);
    Canvas.DrawTile(0.f, 0.f, Width, Height, 0.f, 0.f, 0.f, 0.f, 1.f, Blend, Color);
}
}

// 0x0011bc6e
FBaseTexture* UShadowBitmapMaterial::GetRenderInterface()
{
    static FSolidColorTexture Grey(FColor(0x7f, 0x7f, 0x7f, 0xff));
    return Invalid ? (FBaseTexture*)&Grey : (FBaseTexture*)TextureInterfaces;
}

// 0x0011c942. asks for an update when dirty; a failed or blob shadow shows the blob.
UBitmapMaterial* UShadowBitmapMaterial::Get(DOUBLE Time, UViewport* Viewport)
{
    // the xbox also tests 0x0045a77c, which nothing sets.
    if (!Invalid && !bBlobShadow && !GSwapRedBlue)
    {
        if (Dirty && ShadowActor)
            GShadowBitmaps.AddUniqueItem(this);
        if (bReady && !Invalid)
            return this;
    }
    return BlobShadow;
}

// 0x0011bf59. copies Source into Target, through the mip shader when there is one.
void UShadowBitmapMaterial::BlurShadow(UViewport* Viewport, FRenderInterface* RI, FAuxRenderTarget* Source, FAuxRenderTarget* Target)
{
    RI->SetRenderTarget(Target, 0);
    // pc (engine 0x104fbb90, UShadowBitmapMaterial::ClearShadowBitmap): the target's colour is cleared to black, depth
    // and stencil left alone. the xbox drew a black tile over it.
    RI->Clear(1, FColor(0, 0, 0, 255), 0, 1.f, 0, 0xff);
    RI->SetViewport(0, 0, Target->Width, Target->Height);

    const FLOAT X1 = (FLOAT)Viewport->Unknown88;
    const FLOAT Y1 = (FLOAT)Viewport->Unknown8C;
    const FLOAT X2 = (FLOAT)(Target->Width + Viewport->Unknown88);
    const FLOAT Y2 = (FLOAT)(Target->Height + Viewport->Unknown8C);
    const INT SourceWidth = Source->Width;
    const INT SourceHeight = Source->Height;

    static UProxyBitmapMaterial* Proxy = nullptr;
    if (!Proxy)
    {
        Proxy = static_cast<UProxyBitmapMaterial*>(UObject::StaticConstructObject(UProxyBitmapMaterial::StaticClass()));
        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&Proxy));
    }
    Proxy->SetTextureInterface(Source);
    Proxy->USize = Source->Width;
    Proxy->VSize = Source->Height;

    if (!HSMip)
    {
        static UVertexColor* VertexColor = nullptr;
        if (!VertexColor)
        {
            VertexColor = static_cast<UVertexColor*>(UObject::StaticConstructObject(UVertexColor::StaticClass()));
            GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&VertexColor));
        }
        static UShader* Shader = nullptr;
        if (!Shader)
        {
            Shader = static_cast<UShader*>(UObject::StaticConstructObject(UShader::StaticClass()));
            GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&Shader));
            Shader->Diffuse = Proxy;
            Shader->Opacity = VertexColor;
        }
        const FLOAT W = (FLOAT)Source->Width;
        const FLOAT H = (FLOAT)Source->Height;
        FCanvasUtil Canvas(W, H, RI);
        Canvas.DrawTile(X1, Y1, X2, Y2, W * 0.f, H * 0.f, W * (FLOAT)SourceWidth, H * (FLOAT)SourceHeight, 0.f, Shader,
            FColor(0xff, 0xff, 0xff, 0x80));
    }
    else
    {
        for (INT i = 0; i < 4; i++)
            HSMip->Textures[i] = Proxy;
        // pc (engine 0x104fc8a0): four taps one source texel away, in texture coordinates, and the texture sizes
        // are not written into the vertex constants. the xbox's taps were 0.6 texels away, in the texel units of its
        // linear render targets, with each texture's size in its vertex constant.
        // port: the port's renderer still addresses render targets in texels, as the xbox's linear textures were,
        // since the frame effects rely on it until the pc's are ported (docs/pc-renderer.md). so the shader's scale
        // constants get the source's size and the taps are one texel in texel units, which samples where the pc's
        // normalised taps do. without this the renderer scales the pc's coordinates a second time and the blur reads
        // one corner of the shadow.
        for (INT i = 0; i < 4; i++)
        {
            HSMip->VSConstants[i].Value.X = (FLOAT)Source->Width;
            HSMip->VSConstants[i].Value.Y = (FLOAT)Source->Height;
        }
        const FLOAT TexelU = 1.f;
        const FLOAT TexelV = 1.f;
        HSMip->VSConstants[4].Value.X = -TexelU;
        HSMip->VSConstants[4].Value.Y = -TexelV;
        HSMip->VSConstants[5].Value.X = TexelU;
        HSMip->VSConstants[5].Value.Y = -TexelV;
        HSMip->VSConstants[6].Value.X = TexelU;
        HSMip->VSConstants[6].Value.Y = TexelV;
        HSMip->VSConstants[7].Value.X = -TexelU;
        HSMip->VSConstants[7].Value.Y = TexelV;
        HSMip->PSConstants[0].Value.W = 0.5f;
        FCanvasUtil Canvas((FLOAT)Target->Width, (FLOAT)Target->Height, RI);
        Canvas.DrawTile(X1, Y1, X2, Y2, 0.f, 0.f, (FLOAT)SourceWidth, (FLOAT)SourceHeight, 0.f, HSMip, FColor(0xff, 0xff, 0xff, 0));
    }
}

// 0x0011c35d. moves the player's view to the light, draws the caster and restores the view.
void UShadowBitmapMaterial::UpdateShadow(UViewport* Viewport)
{
    const FLOAT SavedRenderTime = ShadowActor->LastRenderTime;
    FRenderInterface* RI = Viewport->RI;
    const INT SavedSizeX = Viewport->SizeX;
    const INT SavedSizeY = Viewport->SizeY;
    const FLOAT SavedScaleX = Viewport->ScaleX;
    const FLOAT SavedScaleY = Viewport->ScaleY;
    const INT SavedUnknown158 = Viewport->Unknown158;
    APlayerController* Player = Viewport->Actor;
    const FVector SavedLocation = Player->Location;
    const FRotator SavedRotation = Player->Rotation;
    const INT SavedShowFlags = Player->ShowFlags;

    FVector CameraLocation(0.f, 0.f, 0.f);
    FLOAT TanHalfFOV = 1.f;
    AActor* ViewActor = Player;
    if (Player)
    {
        CameraLocation = Player->Location;
        FRotator CameraRotation = Player->Rotation;
        TanHalfFOV = (FLOAT)tan(Player->FovAngle * 0.008726646192371845);
        struct { AActor* ViewActor; FVector Location; FRotator Rotation; } Parms = { ViewActor, CameraLocation, CameraRotation };
        Player->ProcessEvent(Player->FindFunctionChecked([]() { static const FName Name(TEXT("PlayerCalcView"), FNAME_Intrinsic); return Name; }()), &Parms);
        ViewActor = Parms.ViewActor;
        CameraLocation = Parms.Location;
    }

    const FVector ShadowOrigin = ShadowActor->Location;
    Player->Location = ShadowOrigin + LightDirection * LightDistance;
    Player->Rotation = FVector(-LightDirection.X, -LightDirection.Y, -LightDirection.Z).Rotation();
    Viewport->Unknown158 = 0;
    Viewport->ScaleX = 1.f;
    Viewport->ScaleY = 1.f;
    Player->ShowFlags &= ~0x20000000;

    RI->PushState(0x8000000e);
    if (!GShadowDrawTarget)
    {
        GShadowDrawTarget = new FAuxRenderTarget(USize, VSize, Format, 0, 0);
        // the xbox registers this non object pointer with the temp list too.
        if (GShadowDrawTarget)
            GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&GShadowDrawTarget));
    }

    if (!RI->SetRenderTarget(GShadowDrawTarget, 0))
    {
        Invalid = 1;
    }
    else
    {
        FLOAT Fade = 1.f;
        if (ViewActor && CullDistance > 0.f)
        {
            FVector ToCamera = ShadowOrigin - CameraLocation;
            FLOAT Dist = appSqrt(ToCamera.SizeSquared());
            DOUBLE Curve = pow((DOUBLE)(Dist * TanHalfFOV / CullDistance), 2.0);
            if (Curve < 0.0)
                Curve = 0.0;
            else if (Curve > 1.0)
                Curve = 1.0;
            Fade = (FLOAT)(1.0 - Curve);
        }

        {
            FShadowRenderInterface Wrapper(RI, (BYTE)(INT)((FLOAT)ShadowDarkness * Fade));
            FShadowSceneNode Node(Viewport, GShadowDrawTarget, ShadowActor, Player, Player->Location, Player->Rotation, LightFOV);
            ClearShadowTarget(GShadowDrawTarget, RI, FColor(0x80, 0x80, 0x80, 0xff));
            Node.Render(&Wrapper);
            RI->PopState(1);
            RI->PushState(0x8000000e);
            if (!TextureInterfaces)
                TextureInterfaces = new FAuxRenderTarget(USize, VSize, Format, 0, 0);
            BlurShadow(Viewport, RI, GShadowDrawTarget, TextureInterfaces);
            FShadowDrawnLight Drawn;
            Drawn.FOV = appRound(LightFOV);
            Drawn.Direction = LightDirection;
            Drawn.Distance = LightDistance;
            GShadowDrawnLights.Set(this, Drawn);
        }
    }
    RI->PopState(1);

    Player->Location = SavedLocation;
    Player->Rotation = SavedRotation;
    Viewport->SizeX = SavedSizeX;
    Viewport->SizeY = SavedSizeY;
    Viewport->ScaleX = SavedScaleX;
    Viewport->ScaleY = SavedScaleY;
    Viewport->Unknown158 = SavedUnknown158;
    Player->ShowFlags = SavedShowFlags;
    bReady = 1;
    Dirty = 0;
    LastUpdateTime = GUnknown462110;
    ShadowActor->LastRenderTime = SavedRenderTime;
}


UBOOL GetShadowDrawnLight(UShadowBitmapMaterial* Texture, INT& FOV, FVector& Direction, FLOAT& Distance)
{
    if (!Texture || !Texture->bReady)
        return 0;
    const FShadowDrawnLight* Found = GShadowDrawnLights.Find(Texture);
    if (!Found)
        return 0;
    FOV = Found->FOV;
    Direction = Found->Direction;
    Distance = Found->Distance;
    return 1;
}

void ForgetShadowDrawnLight(UShadowBitmapMaterial* Texture)
{
    GShadowDrawnLights.Remove(Texture);
}

// 0x0011bc5f
void ResetShadowBitmaps()
{
    GShadowBitmaps.Empty();
}

// 0x0011c89f. updates the oldest requested shadows, up to the per frame limit.
void RenderShadowBitmaps(UViewport* Viewport)
{
    if (!GShadowBitmaps.Num())
        return;

    FRenderInterface* RI = Viewport->RI;
    RI->PushState(0x8000000e);
    RI->EnableDepth(0);
    RI->EnableStencil(0);

    // 0x0011bc4f wraps the sort at 0x0011b7bc.
    Sort(&GShadowBitmaps[0], GShadowBitmaps.Num(), [](UShadowBitmapMaterial* A, UShadowBitmapMaterial* B)
    {
        return A->LastUpdateTime < B->LastUpdateTime ? -1 : (A->LastUpdateTime > B->LastUpdateTime ? 1 : 0);
    });

    const INT Count = Min(Cast<UClient>(Viewport->GetOuter())->ShadowsPerFrame, GShadowBitmaps.Num());
    for (INT i = 0; i < Count; i++)
        GShadowBitmaps[i]->UpdateShadow(Viewport);

    GShadowBitmaps.Empty();
    RI->PopState(2);
    RI->EnableStencil(1);
    RI->EnableDepth(1);
}
