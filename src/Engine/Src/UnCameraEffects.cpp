#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include "UnRender.h"
#include "UnRenderUtil.h"

// 0x00034a85
void UCameraOverlay::PostRender(UViewport* Viewport, FRenderInterface* RI)
{
    if (!OverlayMaterial)
        return;

    FColor Color = OverlayColor;
    Color.A = static_cast<BYTE>(static_cast<INT>(OverlayColor.A * Alpha));
    const FLOAT V2 = static_cast<FLOAT>(OverlayMaterial->MaterialVSize());
    const FLOAT U2 = static_cast<FLOAT>(OverlayMaterial->MaterialUSize());
    FCanvasUtil Canvas(&Viewport->RenderTarget, RI);
    Canvas.DrawTile(0.f, 0.f, static_cast<FLOAT>(Viewport->SizeX), static_cast<FLOAT>(Viewport->SizeY),
        0.f, 0.f, U2, V2, 0.f, OverlayMaterial, Color);
}

// 0x0003472e
void UMotionBlur::Destroy()
{
    Super::Destroy();
    for (INT i = 0; i < 2; i++)
    {
        delete RenderTargets[i];
        RenderTargets[i] = nullptr;
    }
}

// 0x0003480c
static UBOOL IsRendMap8(UViewport* Viewport)
{
    return Viewport->Actor && Viewport->Actor->RendMap == 8;
}

// 0x00034964. the final PushState has no PopState here; PostRender pops it.
// pc (engine 0x103e1e30): the two targets are the viewport's size, and the states are pushed with 0x80000000.
// the xbox's makes them 512 by 512 and pushes 0x8000000e.
void UMotionBlur::PreRender(UViewport* Viewport, FRenderInterface* RI)
{
    const INT TargetX = Viewport->SizeX;
    const INT TargetY = Viewport->SizeY;
    for (INT i = 0; i < 2; i++)
    {
        UBOOL bClear = 0;
        if (!RenderTargets[i])
        {
            RenderTargets[i] = new FAuxRenderTarget(TargetX, TargetY, 5, 1, 0);
            bClear = 1;
        }
        else if (RenderTargets[i]->Width != TargetX || RenderTargets[i]->Height != TargetY)
        {
            RenderTargets[i]->Width = TargetX;
            RenderTargets[i]->Height = TargetY;
            RenderTargets[i]->Revision++;
            bClear = 1;
        }
        if (bClear)
        {
            RI->PushState(0x80000000);
            RI->SetRenderTarget(RenderTargets[i], 1);
            RI->Clear(1, FColor(0, 0, 0, 255), 1, 1.f, 1, 0);
            RI->PopState(0);
        }
    }

    RI->PushState(0x80000000);
    RI->SetRenderTarget(RenderTargets[0], 1);
    RI->SetViewport(0, 0, TargetX, TargetY);
    RI->Clear(1, FColor(0, 0, 0, 255), 1, 1.f, 1, IsRendMap8(Viewport) ? 0xfffffff0 : 0xffffffff);
}

// 0x00034c0e
// pc (engine 0x103e2150): the targets are the viewport's size (see PreRender), so the viewport and both tiles'
// texture extents are SizeX by SizeY. the xbox's uses 512 by 512.
void UMotionBlur::PostRender(UViewport* Viewport, FRenderInterface* RI)
{
    static UProxyBitmapMaterial* FrontProxy = nullptr;
    static UVertexColor* VertexColor = nullptr;
    static UShader* BlurShader = nullptr;
    static UProxyBitmapMaterial* BackProxy = nullptr;

    if (!FrontProxy)
    {
        FrontProxy = static_cast<UProxyBitmapMaterial*>(UObject::StaticConstructObject(UProxyBitmapMaterial::StaticClass()));
        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&FrontProxy));
        FrontProxy->SetTextureInterface(RenderTargets[0]);
    }
    if (!VertexColor)
    {
        VertexColor = static_cast<UVertexColor*>(UObject::StaticConstructObject(UVertexColor::StaticClass()));
        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&VertexColor));
    }
    if (!BlurShader)
    {
        BlurShader = static_cast<UShader*>(UObject::StaticConstructObject(UShader::StaticClass()));
        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&BlurShader));
        BlurShader->Diffuse = FrontProxy;
        BlurShader->Opacity = VertexColor;
    }

    RI->SetRenderTarget(RenderTargets[1], 1);
    RI->SetViewport(0, 0, Viewport->SizeX, Viewport->SizeY);

    const FLOAT Time = Viewport->Actor->Level->TimeSeconds;
    FLOAT Blend = (1.f - (Time - LastFrameTime) * 10.f) * Alpha;
    if (0.f > Blend)
        Blend = 0.f;
    else if (!(1.f > Blend))
        Blend = 1.f;

    {
        const BYTE TileAlpha = static_cast<BYTE>(static_cast<INT>(BlurAlpha * Blend + (1.f - Blend) * 255.f));
        FCanvasUtil Canvas(&Viewport->RenderTarget, RI);
        Canvas.DrawTile(0.f, 0.f, static_cast<FLOAT>(Viewport->SizeX), static_cast<FLOAT>(Viewport->SizeY),
            0.f, 0.f, static_cast<FLOAT>(Viewport->SizeX), static_cast<FLOAT>(Viewport->SizeY), 0.f, BlurShader, FColor(255, 255, 255, TileAlpha));
    }

    RI->PopState(0);

    if (!BackProxy)
    {
        BackProxy = static_cast<UProxyBitmapMaterial*>(UObject::StaticConstructObject(UProxyBitmapMaterial::StaticClass()));
        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&BackProxy));
        BackProxy->SetTextureInterface(RenderTargets[1]);
    }

    {
        FCanvasUtil Canvas(&Viewport->RenderTarget, RI);
        Canvas.DrawTile(0.f, 0.f, static_cast<FLOAT>(Viewport->SizeX), static_cast<FLOAT>(Viewport->SizeY),
            0.f, 0.f, static_cast<FLOAT>(Viewport->SizeX), static_cast<FLOAT>(Viewport->SizeY), 1.f, BackProxy, FColor(255, 255, 255, 255));
    }

    LastFrameTime = Viewport->Actor->Level->TimeSeconds;
}
