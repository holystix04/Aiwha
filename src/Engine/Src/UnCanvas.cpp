#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include "UnRenderUtil.h"
#include "UnRender.h"

#include <cstdarg>
#include <cstdio>

// the draw colour as the colour plane the tile functions take
static FPlane ColorPlane(FColor C)
{
    return FPlane(C.R * (1.f / 255.f), C.G * (1.f / 255.f), C.B * (1.f / 255.f), C.A * (1.f / 255.f));
}

// sets up the blend a canvas style draws a plain texture with. returns whether the style needs the blend; the
// others draw the texture itself.
static UBOOL SetStyleBlend(UFinalBlend* Blend, BYTE Style)
{
    Blend->TwoSided = 0;
    Blend->ZWrite = 0;
    Blend->ZTest = 0;
    switch (Style)
    {
    case 2: // STY_Masked
        Blend->FrameBufferBlending = 0; // FB_Overwrite
        Blend->AlphaTest = 1;
        Blend->AlphaRef = 127;
        return 1;
    case 3: // STY_Translucent
        Blend->FrameBufferBlending = 4; // FB_Translucent
        Blend->AlphaTest = 0;
        return 1;
    case 4: // STY_Modulated
        Blend->FrameBufferBlending = 1; // FB_Modulate
        Blend->AlphaTest = 0;
        return 1;
    case 5: // STY_Alpha
        Blend->FrameBufferBlending = 2; // FB_AlphaBlend
        Blend->AlphaTest = 1;
        Blend->AlphaRef = 0;
        return 1;
    case 6: // STY_Additive
        Blend->FrameBufferBlending = 6; // FB_Brighten
        Blend->AlphaTest = 1;
        Blend->AlphaRef = 0;
        return 1;
    case 7: // STY_Subtractive
        Blend->FrameBufferBlending = 5; // FB_Darken
        Blend->AlphaTest = 0;
        return 1;
    case 9: // STY_AlphaZ
        Blend->ZWrite = 1;
        Blend->FrameBufferBlending = 2; // FB_AlphaBlend
        Blend->AlphaTest = 1;
        Blend->AlphaRef = 0;
        return 1;
    }
    return 0;
}

// materials that already say how they blend
static UBOOL HasOwnBlend(UMaterial* Material)
{
    return Material->IsA(UCombiner::StaticClass()) || Material->IsA(UShader::StaticClass())
        || Material->IsA(UFinalBlend::StaticClass());
}

static UFinalBlend* NewStyleBlend(UFinalBlend*& Blend)
{
    Blend = static_cast<UFinalBlend*>(UObject::StaticConstructObject(UFinalBlend::StaticClass()));
    GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&Blend));
    return Blend;
}

// 0x000d9ab9
void UCanvas::DrawPattern(UMaterial* Material, FLOAT X, FLOAT Y, FLOAT XL, FLOAT YL, FLOAT Scale, FLOAT InOrgX, FLOAT InOrgY, FLOAT InZ,
    const FPlane& Color, const FPlane& Fog)
{
    DrawTile(Material, X, Y, XL, YL, (X - InOrgX) * Scale + Material->MaterialUSize(), (Y - InOrgY) * Scale + Material->MaterialVSize(),
        XL * Scale, YL * Scale, InZ, Color, Fog);
}

// 0x000d9b71
void UCanvas::DrawIcon(UMaterial* Material, FLOAT ScreenX, FLOAT ScreenY, FLOAT XSize, FLOAT YSize, FLOAT InZ, const FPlane& Color,
    const FPlane& Fog)
{
    DrawTile(Material, ScreenX, ScreenY, XSize, YSize, 0.f, 0.f, Material->MaterialUSize(), Material->MaterialVSize(), InZ, Color, Fog);
}

// 0x000d9bed
void UCanvas::SetClip(INT X, INT Y, INT XL, INT YL)
{
    CurX = 0.f;
    CurY = 0.f;
    OrgX = static_cast<FLOAT>(X);
    OrgY = static_cast<FLOAT>(Y);
    ClipX = static_cast<FLOAT>(XL);
    ClipY = static_cast<FLOAT>(YL);
}

// 0x000d9c29
void UCanvas::Destroy()
{
    if (pCanvasUtil)
        delete pCanvasUtil;
    Super::Destroy();
}

// 0x000d9c44
void UCanvas::Init(UViewport* InViewport)
{
    Viewport = InViewport;
}

// 0x000d9c51
void UCanvas::Flush()
{
    if (pCanvasUtil)
        pCanvasUtil->Flush();
}

// 0x000d9c61. the text is placed in the box from (X1, Y1) to (X2, Y2), centred down and justified across.
void UCanvas::DrawTextJustified(BYTE Justification, FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, const TCHAR* Fmt, ...)
{
    TCHAR Text[4096];
    va_list Args;
    va_start(Args, Fmt);
    vsnprintf(Text, sizeof(Text), Fmt, Args);
    va_end(Args);

    CurX = 0.f;
    CurY = 0.f;
    INT XL, YL;
    ClippedStrLen(Font, 1.f, 1.f, XL, YL, Text);
    CurY = (Y2 - Y1) * 0.5f - static_cast<FLOAT>(YL / 2);
    if (Justification == 0)
        CurX = 0.f;
    else if (Justification == 1)
        CurX = X2 - X1 < static_cast<FLOAT>(XL) ? 0.f : (X2 - X1) * 0.5f - static_cast<FLOAT>(XL / 2);
    else if (Justification == 2)
        CurX = (X2 - X1) - static_cast<FLOAT>(XL);
    const INT OldOrgX = static_cast<INT>(OrgX);
    const INT OldClipX = static_cast<INT>(ClipX);
    const INT OldClipY = static_cast<INT>(ClipY);
    const INT OldOrgY = static_cast<INT>(OrgY);
    OrgX = X1;
    OrgY = Y1;
    ClipX = X2 - X1;
    ClipY = Y2 - Y1;
    ClippedPrint(Font, 1.f, 1.f, 0, Text);
    ClipX = static_cast<FLOAT>(OldClipX);
    ClipY = static_cast<FLOAT>(OldClipY);
    OrgX = static_cast<FLOAT>(OldOrgX);
    OrgY = static_cast<FLOAT>(OldOrgY);
}

// port: see the header
void UCanvas::PortWholeView(const std::function<void()>& Draw)
{
    const INT LayoutX = SizeX;
    // before the first Update there is no util, and nothing draws
    if (!pCanvasUtil || LayoutX >= Viewport->SizeX)
    {
        Draw();
        return;
    }
    const FLOAT OldClipX = ClipX;
    SizeX = Viewport->SizeX;
    ClipX = static_cast<FLOAT>(SizeX);
    pCanvasUtil->PortOnScreen(Draw);
    SizeX = LayoutX;
    ClipX = OldClipX;
}

// 0x000d9dc8. sizes the canvas to the viewport and points the canvas util at its render target.
void UCanvas::Update()
{
    eventReset();
    // port: on a screen wider than 4:3 the 2D lays out in the share of the view a 4:3 screen gives it, like the
    // camera's Hor+ view, and the canvas util re-anchors it across the real width. the pc (engine 0x103e5500) lays out
    // over the whole view at every size, which the menus still do (PortWholeView).
    INT LayoutW = Viewport->SizeX;
    const FLOAT ScreenAspect = PortScreenAspect(Viewport);
    if (ScreenAspect > 4.f / 3.f + 0.01f)
        LayoutW = appRound(Viewport->SizeX * (4.f / 3.f) / ScreenAspect);
    ClipX = static_cast<FLOAT>(LayoutW);
    SizeX = static_cast<INT>(ClipX);
    ClipY = static_cast<FLOAT>(Viewport->SizeY);
    SizeY = static_cast<INT>(ClipY);
    if (!pCanvasUtil)
        pCanvasUtil = new FCanvasUtil(&Viewport->RenderTarget, Viewport->RI);
    pCanvasUtil->PortSetLayout(static_cast<FLOAT>(LayoutW), static_cast<FLOAT>(Viewport->SizeX));
    const INT Width = Viewport->SizeX;
    const INT Height = Viewport->SizeY;
    const FVector Scale(2.f / static_cast<FLOAT>(Width), -2.f / static_cast<FLOAT>(Height), 1.f);
    FMatrix CanvasToScreen;
    if (!GSwapRedBlue)
    {
        // pixel centres on texel centres
        CanvasToScreen = FTranslationMatrix(FVector(static_cast<FLOAT>(-Width) * 0.5f - 0.5f, static_cast<FLOAT>(-Height) * 0.5f - 0.5f, 0.f))
            * FScaleMatrix(Scale);
    }
    else
    {
        CanvasToScreen = FTranslationMatrix(FVector(static_cast<FLOAT>(-Width) * 0.5f, static_cast<FLOAT>(-Height) * 0.5f, 0.f))
            * FScaleMatrix(Scale);
    }
    pCanvasUtil->CanvasToScreen = CanvasToScreen;
    pCanvasUtil->ScreenToCanvas = CanvasToScreen.Inverse();
    pCanvasUtil->RI = Viewport->RI;
}

// 0x000da6b5
void UCanvas::execDrawTile(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UMaterial, Mat);
    P_GET_FLOAT(XL);
    P_GET_FLOAT(YL);
    P_GET_FLOAT(U);
    P_GET_FLOAT(V);
    P_GET_FLOAT(UL);
    P_GET_FLOAT(VL);
    P_FINISH;
    if (!Mat)
    {
        Stack.Logf(TEXT("DrawTile: Missing Material"));
        return;
    }
    if (Style)
        DrawTile(Mat, CurX + OrgX, CurY + OrgY, XL, YL, U, V, UL, VL, Z, ColorPlane(DrawColor), FPlane(0.f, 0.f, 0.f, 0.f));
    CurX = SpaceX + CurX + XL;
    CurYL = Max(CurYL, YL);
}

// 0x000da8dc
void UCanvas::execDrawRotatedTile(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(Angle);
    P_GET_OBJECT(UMaterial, Mat);
    P_GET_FLOAT(XL);
    P_GET_FLOAT(YL);
    P_GET_FLOAT(U);
    P_GET_FLOAT(V);
    P_GET_FLOAT(UL);
    P_GET_FLOAT(VL);
    P_FINISH;
    if (!Mat)
    {
        Stack.Logf(TEXT("DrawRotatedTile: Missing Material"));
        return;
    }
    if (Style)
        DrawRotatedTile(Angle, Mat, CurX + OrgX, CurY + OrgY, XL, YL, U, V, UL, VL, Z, ColorPlane(DrawColor), FPlane(0.f, 0.f, 0.f, 0.f));
    CurX = SpaceX + CurX + XL;
    CurYL = Max(CurYL, YL);
}

// 0x000db094
void UCanvas::execFlush(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    Flush();
}

// 0x000db0c1. returns the old setting.
void UCanvas::execSetCurvedSurface(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(NewSetting);
    P_FINISH;
    UBOOL Old = 0;
    if (pCanvasUtil)
    {
        Old = pCanvasUtil->bCurvedSurface;
        pCanvasUtil->bCurvedSurface = NewSetting;
    }
    *static_cast<DWORD*>(Result) = Old;
}

// 0x000db129. like DrawTile, but the part outside the clip region is cut off.
void UCanvas::execDrawTileClipped(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UMaterial, Mat);
    P_GET_FLOAT(XL);
    P_GET_FLOAT(YL);
    P_GET_FLOAT(U);
    P_GET_FLOAT(V);
    P_GET_FLOAT(UL);
    P_GET_FLOAT(VL);
    P_FINISH;
    if (!Mat)
    {
        Stack.Logf(TEXT("DrawTileClipped: Missing Material"));
        return;
    }
    if (XL <= 0.f || YL <= 0.f)
        return;
    if (CurX < 0.f)
    {
        const FLOAT Cut = (CurX / XL) * UL;
        U -= Cut;
        UL = Cut + UL;
        XL = CurX + XL;
        CurX = 0.f;
    }
    if (CurY < 0.f)
    {
        const FLOAT Cut = (VL / YL) * CurY;
        YL = YL + CurY;
        V -= Cut;
        VL = Cut + VL;
        CurY = 0.f;
    }
    const FLOAT RoomX = ClipX - CurX;
    if (RoomX < XL)
    {
        UL = ((RoomX - XL) / XL + 1.f) * UL;
        XL = RoomX;
    }
    const FLOAT RoomY = ClipY - CurY;
    if (RoomY < YL)
    {
        VL = ((RoomY - YL) / YL + 1.f) * VL;
        YL = RoomY;
    }
    if (Style)
        DrawTile(Mat, OrgX + CurX, OrgY + CurY, XL, YL, U, V, UL, VL, Z, ColorPlane(DrawColor), FPlane(0.f, 0.f, 0.f, 0.f));
    CurX = SpaceX + CurX + XL;
    CurYL = Max(CurYL, YL);
}

// 0x000db6f9
void UCanvas::execDrawTileStretched(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UMaterial, Mat);
    P_GET_FLOAT(XL);
    P_GET_FLOAT(YL);
    P_FINISH;
    DrawTileStretched(Mat, CurX, CurY, XL, YL);
}

// 0x000db7b0. the material's quarters go in the corners and its middle row and column are stretched between them.
void UCanvas::DrawTileStretched(UMaterial* Material, FLOAT Left, FLOAT Top, FLOAT AWidth, FLOAT AHeight)
{
    CurX = Left;
    CurY = Top;
    if (!Material)
    {
        GLog->Logf(TEXT("DrawTile: Missing Material"));
        return;
    }
    if (!Style)
        return;
    const FLOAT MatWidth = static_cast<FLOAT>(Material->MaterialUSize());
    const FLOAT MatHeight = static_cast<FLOAT>(Material->MaterialVSize());
    const FLOAT HalfU = static_cast<FLOAT>(static_cast<INT>(MatWidth * 0.5f));
    const FLOAT HalfV = static_cast<FLOAT>(static_cast<INT>(MatHeight * 0.5f));
    const FLOAT FillWidth = AWidth - MatWidth;
    const FLOAT FillHeight = AHeight - MatHeight;
    const FPlane Fog(0.f, 0.f, 0.f, 0.f);

    // port: the nine pieces move as one when the 2D is re-anchored
    if (!pCanvasUtil)
        return;
    pCanvasUtil->PortGroup([&] {
        FLOAT CornerW;
        if (AWidth <= MatWidth)
            CornerW = AWidth * 0.5f;
        else
        {
            CornerW = HalfU;
            const FLOAT EdgeH = AHeight < MatHeight ? AHeight * 0.5f : HalfV;
            // top and bottom edges
            DrawTile(Material, CornerW + CurX, CurY, FillWidth, EdgeH, HalfU, 0.f, 1.f, EdgeH, 0.f, ColorPlane(DrawColor), Fog);
            DrawTile(Material, HalfU + CurX, (CurY + AHeight) - EdgeH, FillWidth, EdgeH, HalfU, MatHeight - EdgeH, 1.f, EdgeH, 0.f,
                ColorPlane(DrawColor), Fog);
        }
        FLOAT CornerH;
        if (AHeight <= MatHeight)
            CornerH = AHeight * 0.5f;
        else
        {
            CornerH = HalfV;
            // left and right edges
            DrawTile(Material, CurX, CurY + HalfV, CornerW, FillHeight, 0.f, HalfV, CornerW, 1.f, 0.f, ColorPlane(DrawColor), Fog);
            DrawTile(Material, (AWidth + CurX) - CornerW, CurY + HalfV, CornerW, FillHeight, MatWidth - CornerW, HalfV, CornerW, 1.f, 0.f,
                ColorPlane(DrawColor), Fog);
        }
        if (MatHeight < AHeight && MatWidth < AWidth)
            DrawTile(Material, CornerW + CurX, CurY + CornerH, FillWidth, FillHeight, CornerW, CornerH, 1.f, 1.f, 0.f, ColorPlane(DrawColor), Fog);
        // corners
        DrawTile(Material, CurX, CurY, CornerW, CornerH, 0.f, 0.f, CornerW, CornerH, 0.f, ColorPlane(DrawColor), Fog);
        DrawTile(Material, (AWidth + CurX) - CornerW, CurY, CornerW, CornerH, MatWidth - CornerW, 0.f, CornerW, CornerH, 0.f,
            ColorPlane(DrawColor), Fog);
        DrawTile(Material, CurX, (CurY + AHeight) - CornerH, CornerW, CornerH, 0.f, MatHeight - CornerH, CornerW, CornerH, 0.f,
            ColorPlane(DrawColor), Fog);
        DrawTile(Material, (AWidth + CurX) - CornerW, (CurY + AHeight) - CornerH, CornerW, CornerH, MatWidth - CornerW, MatHeight - CornerH,
            CornerW, CornerH, 0.f, ColorPlane(DrawColor), Fog);
    });
}

// 0x000dc033
void UCanvas::execDrawTileScaled(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UMaterial, Mat);
    P_GET_FLOAT(XScale);
    P_GET_FLOAT(YScale);
    P_FINISH;
    DrawTileScaled(Mat, CurX, CurY, XScale, YScale);
}

// 0x000dc0ea. the whole material squeezed into the box.
void UCanvas::DrawTileBound(UMaterial* Material, FLOAT Left, FLOAT Top, FLOAT Width, FLOAT Height)
{
    if (!Material)
        GLog->Logf(TEXT("DrawTileBound: Missing Material"));
    if (Style)
        DrawTile(Material, Left, Top, Width, Height, 0.f, 0.f, Width, Height, 0.f, ColorPlane(DrawColor), FPlane(0.f, 0.f, 0.f, 0.f));
}

// 0x000dc1d0
void UCanvas::DrawTileScaleBound(UMaterial* Material, FLOAT Left, FLOAT Top, FLOAT Width, FLOAT Height)
{
    if (!Material)
        GLog->Logf(TEXT("DrawTileScaleBound: Missing Material"));
    if (Style)
    {
        const FLOAT MatWidth = static_cast<FLOAT>(Material->MaterialUSize());
        const FLOAT MatHeight = static_cast<FLOAT>(Material->MaterialVSize());
        DrawTile(Material, Left, Top, Width, Height, 0.f, 0.f, MatWidth, MatHeight, 0.f, ColorPlane(DrawColor), FPlane(0.f, 0.f, 0.f, 0.f));
    }
}

// 0x000dc2d7
void UCanvas::execDrawTileJustified(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UMaterial, Mat);
    P_GET_BYTE(Justification);
    P_GET_FLOAT(XL);
    P_GET_FLOAT(YL);
    P_FINISH;
    DrawTileJustified(Mat, CurX, CurY, XL, YL, Justification);
}

// 0x000dc3af. the material keeps its aspect inside the box: centred (1) or pushed to the far side (2) along the
// spare length.
void UCanvas::DrawTileJustified(UMaterial* Material, FLOAT Left, FLOAT Top, FLOAT Width, FLOAT Height, BYTE Justification)
{
    if (!Material)
        GLog->Logf(TEXT("DrawTileScaleBound: Missing Material"));
    if (!Style)
        return;
    const FLOAT MatWidth = static_cast<FLOAT>(Material->MaterialUSize());
    const FLOAT MatHeight = static_cast<FLOAT>(Material->MaterialVSize());
    if (!(0.f < MatWidth && 0.f < MatHeight))
        return;
    const FLOAT MatAspect = MatHeight / MatWidth;
    const FLOAT BoxAspect = Height / Width;
    FLOAT DrawWidth = Width;
    FLOAT DrawHeight = Height;
    if (MatAspect == BoxAspect)
    {
    }
    else if (MatAspect <= BoxAspect)
    {
        DrawHeight = (MatAspect / BoxAspect) * Height;
        if (Justification == 1)
            Top = (Height - DrawHeight) * 0.5f + Top;
        else if (Justification == 2)
            Top = (Height - DrawHeight) + Top;
    }
    else
    {
        DrawWidth = (BoxAspect / MatAspect) * Width;
        if (Justification == 1)
            Left = (Width - DrawWidth) * 0.5f + Left;
        else if (Justification == 2)
            Left = (Width - DrawWidth) + Left;
    }
    DrawTile(Material, Left, Top, DrawWidth, DrawHeight, 0.f, 0.f, MatWidth, MatHeight, 0.f, ColorPlane(DrawColor), FPlane(0.f, 0.f, 0.f, 0.f));
}

// 0x000dc6de
void UCanvas::DrawTileScaled(UMaterial* Material, FLOAT Left, FLOAT Top, FLOAT NewXScale, FLOAT NewYScale)
{
    if (!Material)
    {
        GLog->Logf(TEXT("DrawTile: Missing Material"));
        return;
    }
    if (!Style)
        return;
    const FLOAT MatWidth = static_cast<FLOAT>(Material->MaterialUSize());
    const FLOAT MatHeight = static_cast<FLOAT>(Material->MaterialVSize());
    DrawTile(Material, Left, Top, MatWidth * NewXScale, MatHeight * NewYScale, 0.f, 0.f, MatWidth, MatHeight, 0.f, ColorPlane(DrawColor),
        FPlane(0.f, 0.f, 0.f, 0.f));
}

// 0x000dc802
void UCanvas::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    if (Ar.IsCountingMem() && pCanvasUtil)
    {
        // 200 bytes on the xbox
        Ar.CountBytes(pCanvasUtil, sizeof(FCanvasUtil));
        pCanvasUtil->Vertices.CountBytes(Ar);
        pCanvasUtil->CubeVertices.CountBytes(Ar);
    }
}

// 0x000dc856
void UCanvas::execStrLen(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(InText);
    P_GET_FLOAT_REF(XL);
    P_GET_FLOAT_REF(YL);
    P_FINISH;
    const INT OldCurX = static_cast<INT>(CurX);
    const INT OldCurY = static_cast<INT>(CurY);
    CurX = 0.f;
    CurY = 0.f;
    INT XLi, YLi;
    WrappedStrLenf(Font, 1.f, 1.f, XLi, YLi, TEXT("%s"), *InText);
    CurY = static_cast<FLOAT>(OldCurY);
    CurX = static_cast<FLOAT>(OldCurX);
    *XL = static_cast<FLOAT>(XLi);
    *YL = static_cast<FLOAT>(YLi);
}

// 0x000dcba5
void UCanvas::execTextSize(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(InText);
    P_GET_FLOAT_REF(XL);
    P_GET_FLOAT_REF(YL);
    P_FINISH;
    if (!Font)
    {
        Stack.Logf(TEXT("TextSize: No font"));
        return;
    }
    INT XLi, YLi;
    ClippedStrLen(Font, 1.f, 1.f, XLi, YLi, *InText);
    *XL = static_cast<FLOAT>(XLi);
    *YL = static_cast<FLOAT>(YLi);
}

// 0x000dccf3
void UCanvas::execDrawTextJustified(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(InText);
    P_GET_BYTE(Justification);
    P_GET_FLOAT(X1);
    P_GET_FLOAT(Y1);
    P_GET_FLOAT(X2);
    P_GET_FLOAT(Y2);
    P_FINISH;
    DrawTextJustified(Justification, X1, Y1, X2, Y2, TEXT("%s"), *InText);
}

// a character's place on the font: its index, and whether it is a hotkey ampersand that underlines the next one
static INT FontCharIndex(UFont* Font, const TCHAR* Text, INT i, UBOOL bUnderline, UBOOL bHandleApersand, UBOOL& bAmpersand, UBOOL& bEnd)
{
    bAmpersand = 0;
    bEnd = 0;
    INT Index = static_cast<BYTE>(Font->RemapChar(Text[i]));
    if (bHandleApersand)
    {
        if (bUnderline)
            Index = static_cast<BYTE>(Font->RemapChar('_'));
        if (Text[i] == '&')
        {
            const TCHAR Next = Text[i + 1];
            if (!Next)
            {
                bEnd = 1;
                return Index;
            }
            if (Next != '&')
            {
                bAmpersand = 1;
                Index = static_cast<BYTE>(Font->RemapChar(Next));
            }
        }
    }
    return Index;
}

// 0x000dce2f. draws a line of text at a canvas position and returns its width. with bHandleApersand an
// ampersand draws the next character with an underscore over it, and && draws one ampersand.
static INT DrawStringBody(UCanvas* Canvas, UFont* Font, FLOAT ScaleX, FLOAT ScaleY, INT DrawX, INT DrawY, const TCHAR* Text,
    const FPlane& Color, UBOOL bClip, UBOOL bHandleApersand)
{
    INT XOffset = 0;
    if (!Canvas->pCanvasUtil)
        return 0;
    UBOOL bUnderline = 0;
    INT UnderlineWidth = 0;
    for (INT i = 0; Text[i]; i++)
    {
        UBOOL bAmpersand, bEnd;
        const INT Index = FontCharIndex(Font, Text, i, bUnderline, bHandleApersand, bAmpersand, bEnd);
        if (bEnd)
            return XOffset;
        if (Index >= Font->Characters.Num())
            continue;
        const FFontCharacter& Char = Font->Characters[Index];
        if (Char.TextureIndex >= Font->Textures.Num())
            continue;
        UTexture* Tex = Font->Textures[Char.TextureIndex];
        if (!Tex)
            continue;
        INT CharWidth = Char.USize;
        if (bUnderline && UnderlineWidth <= Char.USize)
            CharWidth = UnderlineWidth;
        INT X = DrawX + XOffset;
        INT Y = DrawY;
        INT U = Char.StartU;
        INT V = Char.StartV;
        INT UL = CharWidth;
        FLOAT VL = static_cast<FLOAT>(Char.VSize);
        FLOAT XL = static_cast<FLOAT>(CharWidth) * ScaleX;
        FLOAT YL = VL * ScaleY;
        UBOOL bDraw = 1;
        if (bClip)
        {
            if (0.f < static_cast<FLOAT>(X) + XL && static_cast<FLOAT>(X) <= Canvas->ClipX && 0.f < static_cast<FLOAT>(DrawY) + YL
                && static_cast<FLOAT>(DrawY) <= Canvas->ClipY)
            {
                if (static_cast<FLOAT>(X) < 0.f)
                {
                    U -= X;
                    UL = CharWidth + X;
                    XL = static_cast<FLOAT>(UL) * ScaleX;
                    X = 0;
                }
                if (static_cast<FLOAT>(DrawY) < 0.f)
                {
                    V -= DrawY;
                    Y = 0;
                    VL = static_cast<FLOAT>(Char.VSize + DrawY);
                    YL = VL * ScaleY;
                }
                if (static_cast<FLOAT>(X) + XL > Canvas->ClipX)
                {
                    UL = static_cast<INT>(Canvas->ClipX - static_cast<FLOAT>(X));
                    XL = static_cast<FLOAT>(UL) * ScaleX;
                }
                if (static_cast<FLOAT>(Y) + YL > Canvas->ClipY)
                {
                    VL = static_cast<FLOAT>(static_cast<INT>(Canvas->ClipY - static_cast<FLOAT>(Y)));
                    YL = VL * ScaleY;
                }
            }
            else
                bDraw = 0;
        }
        if (bDraw)
            Canvas->DrawTile(Tex, static_cast<FLOAT>(appRound(static_cast<FLOAT>(X) + Canvas->OrgX)),
                static_cast<FLOAT>(appRound(static_cast<FLOAT>(Y) + Canvas->OrgY)), static_cast<FLOAT>(appRound(XL)),
                static_cast<FLOAT>(appRound(YL)), static_cast<FLOAT>(U), static_cast<FLOAT>(V), static_cast<FLOAT>(UL),
                static_cast<FLOAT>(appRound(VL)), 0.99f, Color, FPlane(0.f, 0.f, 0.f, 0.f));
        if (bUnderline)
            CharWidth = UnderlineWidth;
        if (!bAmpersand)
            XOffset += static_cast<INT>((static_cast<FLOAT>(Font->Kerning) + Canvas->SpaceX + static_cast<FLOAT>(CharWidth)) * ScaleX);
        else
            UnderlineWidth = Char.USize;
        bUnderline = bAmpersand;
    }
    return XOffset;
}

// 0x000dd19b. DrawString where each IconChar draws the next of the icons instead, white, centred down on the
// tallest icon.
static INT DrawIconStringBody(UCanvas* Canvas, UFont* Font, FLOAT ScaleX, FLOAT ScaleY, INT DrawX, INT DrawY, const TArray<UTexture*>& Icons,
    TCHAR IconChar, const TCHAR* Text, const FPlane& Color, UBOOL bClip, UBOOL bHandleApersand)
{
    if (!Canvas->pCanvasUtil)
        return 0;
    INT MaxIconHeight = 0;
    for (INT i = 0; i < Icons.Num(); i++)
        if (Icons[i] && MaxIconHeight < Icons[i]->VSize)
            MaxIconHeight = Icons[i]->VSize;
    INT XOffset = 0;
    UBOOL bUnderline = 0;
    INT UnderlineWidth = 0;
    INT IconIndex = 0;
    for (INT i = 0; Text[i]; i++)
    {
        UBOOL bAmpersand, bEnd;
        const INT Index = FontCharIndex(Font, Text, i, bUnderline, bHandleApersand, bAmpersand, bEnd);
        if (bEnd)
            return XOffset;
        INT Height = 0;
        INT NextUnderlineWidth = 0;
        FPlane DrawColor = Color;
        UTexture* Tex = NULL;
        INT Width = 0;
        INT U = 0, V = 0;
        UBOOL bFound = 0;
        if (IconChar == Index)
        {
            if (IconIndex < Icons.Num() && Icons[IconIndex])
            {
                Tex = Icons[IconIndex];
                Width = Tex->USize;
                Height = Tex->VSize;
                DrawColor = FPlane(255.f, 255.f, 255.f, Color.W);
                bFound = 1;
            }
            IconIndex++;
        }
        if (!bFound && Index < Font->Characters.Num())
        {
            const FFontCharacter& Char = Font->Characters[Index];
            NextUnderlineWidth = Char.USize;
            if (Char.TextureIndex < Font->Textures.Num() && Font->Textures[Char.TextureIndex])
            {
                Tex = Font->Textures[Char.TextureIndex];
                Width = (bUnderline && UnderlineWidth <= Char.USize) ? UnderlineWidth : Char.USize;
                U = Char.StartU;
                V = Char.StartV;
                Height = Char.VSize;
                bFound = 1;
            }
        }
        if (!bFound)
            continue;
        INT CharWidth = Width;
        INT X = XOffset + DrawX;
        INT Y = DrawY;
        if (Height < MaxIconHeight)
            Y = (MaxIconHeight - Height) / 2 + DrawY;
        UBOOL bDraw = 1;
        if (bClip)
        {
            if (0 < Width + X && static_cast<FLOAT>(X) <= Canvas->ClipX && 0 < Y + Height && static_cast<FLOAT>(Y) <= Canvas->ClipY)
            {
                if (static_cast<FLOAT>(X) < 0.f)
                {
                    U -= X;
                    Width = Width + X;
                    X = 0;
                }
                if (static_cast<FLOAT>(Y) < 0.f)
                {
                    V -= Y;
                    Height = Y + Height;
                    Y = 0;
                }
                if (static_cast<FLOAT>(Width + X) > Canvas->ClipX)
                    Width = static_cast<INT>(Canvas->ClipX - static_cast<FLOAT>(X));
                if (static_cast<FLOAT>(Y + Height) > Canvas->ClipY)
                    Height = static_cast<INT>(Canvas->ClipY - static_cast<FLOAT>(Y));
            }
            else
                bDraw = 0;
        }
        if (bDraw)
            Canvas->DrawTile(Tex, static_cast<FLOAT>(appRound(static_cast<FLOAT>(X) + Canvas->OrgX)),
                static_cast<FLOAT>(appRound(static_cast<FLOAT>(Y) + Canvas->OrgY)),
                static_cast<FLOAT>(appRound(static_cast<FLOAT>(Width) * ScaleX)),
                static_cast<FLOAT>(appRound(static_cast<FLOAT>(Height) * ScaleY)), static_cast<FLOAT>(U), static_cast<FLOAT>(V),
                static_cast<FLOAT>(Width), static_cast<FLOAT>(Height), 0.99f, DrawColor, FPlane(0.f, 0.f, 0.f, 0.f));
        if (bUnderline)
            CharWidth = UnderlineWidth;
        if (!bAmpersand)
            XOffset += static_cast<INT>((static_cast<FLOAT>(Font->Kerning) + Canvas->SpaceX + static_cast<FLOAT>(CharWidth)) * ScaleX);
        else
            UnderlineWidth = NextUnderlineWidth;
        bUnderline = bAmpersand;
    }
    return XOffset;
}

// port: a line of text moves as one piece when the 2D is re-anchored
static INT DrawString(UCanvas* Canvas, UFont* Font, FLOAT ScaleX, FLOAT ScaleY, INT DrawX, INT DrawY, const TCHAR* Text,
    const FPlane& Color, UBOOL bClip, UBOOL bHandleApersand)
{
    if (!Canvas->pCanvasUtil)
        return 0;
    INT Result = 0;
    Canvas->pCanvasUtil->PortGroup([&] { Result = DrawStringBody(Canvas, Font, ScaleX, ScaleY, DrawX, DrawY, Text, Color, bClip, bHandleApersand); });
    return Result;
}

static INT DrawIconString(UCanvas* Canvas, UFont* Font, FLOAT ScaleX, FLOAT ScaleY, INT DrawX, INT DrawY, const TArray<UTexture*>& Icons,
    TCHAR IconChar, const TCHAR* Text, const FPlane& Color, UBOOL bClip, UBOOL bHandleApersand)
{
    if (!Canvas->pCanvasUtil)
        return 0;
    INT Result = 0;
    Canvas->pCanvasUtil->PortGroup([&] {
        Result = DrawIconStringBody(Canvas, Font, ScaleX, ScaleY, DrawX, DrawY, Icons, IconChar, Text, Color, bClip, bHandleApersand);
    });
    return Result;
}

// 0x000dd5c7. the size of one line of text, with no wrapping.
void UCanvas::ClippedStrLen(UFont* InFont, FLOAT ScaleX, FLOAT ScaleY, INT& XL, INT& YL, const TCHAR* Text)
{
    XL = 0;
    YL = 0;
    UFont* F = InFont ? InFont : Font;
    if (!F)
        return;
    for (const TCHAR* C = Text; *C;)
    {
        INT W, H;
        F->GetCharSize(*C, W, H);
        C++;
        const FLOAT Advance = *C ? static_cast<FLOAT>(F->Kerning) + SpaceX + static_cast<FLOAT>(W) : static_cast<FLOAT>(W);
        XL += static_cast<INT>(Advance * ScaleX);
        H = static_cast<INT>(static_cast<FLOAT>(H) * ScaleY);
        if (YL < H)
            YL = H;
    }
}

// 0x000dd65b. Center is not used.
void UCanvas::ClippedPrint(UFont* InFont, FLOAT ScaleX, FLOAT ScaleY, UBOOL Center, const TCHAR* Text)
{
    DrawString(this, InFont, ScaleX, ScaleY, static_cast<INT>(CurX), static_cast<INT>(CurY), Text, ColorPlane(DrawColor), 1, 0);
}

// 0x000dd6e3
void UCanvas::execDrawTextClipped(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(InText);
    P_GET_UBOOL_OPTX(bCheckHotKey, 0);
    P_FINISH;
    if (!Font)
    {
        Stack.Logf(TEXT("DrawTextClipped: No font"));
        return;
    }
    DrawString(this, Font, 1.f, 1.f, static_cast<INT>(CurX), static_cast<INT>(CurY), *InText, ColorPlane(DrawColor), 1, bCheckHotKey);
}

// 0x000dd7f6. plain textures are drawn through a shared blend set up for the canvas style.
void UCanvas::DrawTile(UMaterial* Material, FLOAT X, FLOAT Y, FLOAT XL, FLOAT YL, FLOAT U, FLOAT V, FLOAT UL, FLOAT VL, FLOAT InZ,
    const FPlane& Color, const FPlane& Fog)
{
    if (!pCanvasUtil || !Material)
        return;
    const FPlane Modulated(ColorModulate.X * Color.X, ColorModulate.Y * Color.Y, ColorModulate.Z * Color.Z, ColorModulate.W * Color.W);
    UMaterial* DrawMaterial = Material;
    if (Material->IsA(UTexture::StaticClass()))
    {
        static UFinalBlend* Blend = NULL;   // 0x0047e50c
        static BYTE LastStyle = 0;          // 0x0047e508
        static UMaterial* LastMaterial = NULL; // 0x0047e504
        if (!Blend)
            NewStyleBlend(Blend);
        if (Style != LastStyle || Material != LastMaterial)
        {
            pCanvasUtil->Flush();
            LastStyle = Style;
            LastMaterial = Material;
        }
        if (Blend->Material != Material)
            Blend->MaterialCacheFlags = 0x40000000;
        Blend->Material = Material;
        const UBOOL bBlend = SetStyleBlend(Blend, Style);
        if (Style != 255 && !HasOwnBlend(Material) && bBlend)
            DrawMaterial = Blend;
    }
    pCanvasUtil->DrawTile(X, Y, X + XL, Y + YL, U, V, U + UL, V + VL, 0.f, DrawMaterial, FColor(Modulated));
}

// 0x000dda8a. the tile is centred on (X, Y) and not tinted by ColorModulate.
void UCanvas::DrawRotatedTile(FLOAT Angle, UMaterial* Material, FLOAT X, FLOAT Y, FLOAT XL, FLOAT YL, FLOAT U, FLOAT V, FLOAT UL,
    FLOAT VL, FLOAT InZ, const FPlane& Color, const FPlane& Fog)
{
    if (!pCanvasUtil || !Material)
        return;
    UMaterial* DrawMaterial = Material;
    if (Material->IsA(UTexture::StaticClass()))
    {
        static UFinalBlend* Blend = NULL;   // 0x0047e518
        static BYTE LastStyle = 0;          // 0x0047e514
        static UMaterial* LastMaterial = NULL; // 0x0047e510
        if (!Blend)
            NewStyleBlend(Blend);
        if (Style != LastStyle || Material != LastMaterial)
        {
            pCanvasUtil->Flush();
            LastStyle = Style;
            LastMaterial = Material;
        }
        UMaterial* OldMaterial = Blend->Material;
        Blend->Material = Material;
        const UBOOL bBlend = SetStyleBlend(Blend, Style);
        if (Style != 255 && !HasOwnBlend(Material) && bBlend)
            DrawMaterial = Blend;
        if (DrawMaterial == Blend && Blend->Material != OldMaterial)
            Blend->MaterialCacheFlags = 0x40000000;
    }
    pCanvasUtil->DrawRotatedTile(Angle, X, Y, X + XL, Y + YL, U, V, U + UL, V + VL, 0.f, DrawMaterial, FColor(Color));
}

// 0x000ddcdb
void UCanvas::DrawRotatedTile(FLOAT RotZ, FLOAT RotX, FLOAT RotY, UMaterial* Material, FLOAT X, FLOAT Y, FLOAT XL, FLOAT YL, FLOAT U,
    FLOAT V, FLOAT UL, FLOAT VL, FLOAT InZ, const FPlane& Color, const FPlane& Fog)
{
    if (!pCanvasUtil || !Material)
        return;
    UMaterial* DrawMaterial = Material;
    if (Material->IsA(UTexture::StaticClass()))
    {
        static UFinalBlend* Blend = NULL;   // 0x0047e524
        static BYTE LastStyle = 0;          // 0x0047e520
        static UMaterial* LastMaterial = NULL; // 0x0047e51c
        if (!Blend)
            NewStyleBlend(Blend);
        if (Style != LastStyle || Material != LastMaterial)
        {
            pCanvasUtil->Flush();
            LastStyle = Style;
            LastMaterial = Material;
        }
        UMaterial* OldMaterial = Blend->Material;
        Blend->Material = Material;
        const UBOOL bBlend = SetStyleBlend(Blend, Style);
        if (Style != 255 && !HasOwnBlend(Material) && bBlend)
            DrawMaterial = Blend;
        if (DrawMaterial == Blend && Blend->Material != OldMaterial)
            Blend->MaterialCacheFlags = 0x40000000;
    }
    pCanvasUtil->DrawRotatedTile(RotZ, RotX, RotY, X, Y, X + XL, Y + YL, U, V, U + UL, V + VL, 0.f, DrawMaterial, FColor(Color));
}

// 0x000ddf3a. the blend is set up but the cubemap is drawn with the material itself.
void UCanvas::DrawCubemap(UMaterial* Material, FLOAT X, FLOAT Y, FLOAT XL, FLOAT YL)
{
    if (!pCanvasUtil || !Material)
        return;
    if (Material->IsA(UTexture::StaticClass()))
    {
        static UFinalBlend* Blend = NULL;   // 0x0047e52c
        static UMaterial* LastMaterial = NULL; // 0x0047e528
        if (!Blend)
            NewStyleBlend(Blend);
        if (Material != LastMaterial)
        {
            pCanvasUtil->Flush();
            LastMaterial = Material;
        }
        Blend->Material = Material;
        Blend->TwoSided = 0;
        Blend->ZWrite = 0;
        Blend->ZTest = 0;
    }
    pCanvasUtil->DrawCubeCross(X, Y, 0.f, XL, YL, Material, FColor(255, 255, 255, 255));
}

// 0x000de033
void UCanvas::execWrapStringToArray(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Text);
    P_GET_STRUCT_REF(TArray<FString>, OutArray);
    P_GET_FLOAT(dx);
    FString EOL(TEXT("|"));
    Stack.Step(Stack.Object, &EOL);
    P_FINISH;
    WrapStringToArray(*Text, OutArray, dx, NULL, (*EOL)[0]);
}

// whether a line may break after Text[i]: before a space, the end of the line or the end of the text, but not
// before a space that comes ahead of ! ? or :
static UBOOL IsWrapPoint(const TCHAR* Text, INT i, TCHAR EOL)
{
    const TCHAR C = Text[i + 1];
    if (C != ' ' && C != EOL && C != 0)
        return 0;
    if (C != ' ')
        return 1;
    const TCHAR After = Text[i + 2];
    return After != '!' && After != '?' && After != ':';
}

// 0x000de15a. wraps text at the clip width from the current position, drawing it when Draw is set, and returns
// the size it takes.
void UCanvas::WrappedPrint(UBOOL Draw, INT& XL, INT& YL, UFont* InFont, FLOAT ScaleX, FLOAT ScaleY, INT Center, const TCHAR* Text)
{
    if (ClipX < 0.f || ClipY < 0.f)
        return;
    const FPlane Color = ColorPlane(DrawColor);
    const FLOAT OldCurX = CurX;
    YL = 0;
    XL = 0;
    do
    {
        INT Width = static_cast<INT>(CurX);
        INT Height = 0;
        INT WordEnd = 0, WordWidth = 0, WordHeight = 0;
        UBOOL bGotWord = 0;
        if (!*Text)
            return;
        for (INT i = 0; Text[i] && Text[i] != '\n';)
        {
            INT CharW, CharH;
            InFont->GetCharSize(Text[i], CharW, CharH);
            Width += static_cast<INT>((static_cast<FLOAT>(InFont->Kerning) + SpaceX + static_cast<FLOAT>(CharW)) * ScaleX);
            Height = Max(Height, static_cast<INT>(static_cast<FLOAT>(static_cast<INT>(SpaceY) + CharH) * ScaleY));
            if (static_cast<FLOAT>(Width) > ClipX)
                break;
            const UBOOL bBreak = IsWrapPoint(Text, i, '\n');
            if (bBreak || !bGotWord)
            {
                WordHeight = Height;
                WordWidth = Width;
                WordEnd = i + 1;
                bGotWord = bGotWord || bBreak;
            }
            i++;
        }
        if (!WordEnd)
            return;
        const FLOAT LineY = OrgY + CurY;
        if (Draw && LineY < static_cast<FLOAT>(Viewport->SizeY) && 0.f < static_cast<FLOAT>(WordHeight) + LineY)
        {
            FLOAT DrawX;
            if (Center == 1)
                DrawX = (ClipX - static_cast<FLOAT>(WordWidth)) * 0.5f + CurX;
            else if (Center == 2)
                DrawX = (ClipX - static_cast<FLOAT>(WordWidth)) - CurX;
            else
                DrawX = CurX;
            const INT Drawn = DrawString(this, InFont, ScaleX, ScaleY, static_cast<INT>(DrawX), static_cast<INT>(CurY),
                *FString(Text).Left(WordEnd), Color, 0, 0);
            CurX = static_cast<FLOAT>(static_cast<INT>(DrawX) + Drawn);
        }
        CurX = OldCurX;
        CurY = static_cast<FLOAT>(WordHeight) + CurY;
        YL += WordHeight;
        XL = Max(XL, WordWidth);
        Text += WordEnd;
        while (*Text == ' ')
            Text++;
    } while (*Text);
}

// 0x000de455. WrappedPrint where each IconChar measures and draws as the next of the icons.
void UCanvas::WrappedIconPrint(UBOOL Draw, INT& XL, INT& YL, UFont* InFont, FLOAT ScaleX, FLOAT ScaleY, INT Center,
    const TArray<UTexture*>& Icons, TCHAR IconChar, const TCHAR* Text)
{
    if (ClipX < 0.f || ClipY < 0.f)
        return;
    const FPlane Color = ColorPlane(DrawColor);
    const FLOAT OldCurX = CurX;
    YL = 0;
    XL = 0;
    INT IconIndex = 0;
    do
    {
        INT Width = static_cast<INT>(CurX);
        INT Height = 0;
        INT WordEnd = 0, WordWidth = 0, WordHeight = 0;
        UBOOL bGotWord = 0;
        if (!*Text)
            return;
        for (INT i = 0; Text[i] && Text[i] != '\n';)
        {
            INT CharW, CharH;
            if (IconChar == Text[i])
            {
                if (IconIndex < Icons.Num() && Icons[IconIndex])
                {
                    CharW = Icons[IconIndex]->USize;
                    CharH = Icons[IconIndex]->VSize;
                }
                else
                    InFont->GetCharSize(Text[i], CharW, CharH);
                IconIndex++;
            }
            else
                InFont->GetCharSize(Text[i], CharW, CharH);
            Width += static_cast<INT>((static_cast<FLOAT>(InFont->Kerning) + SpaceX + static_cast<FLOAT>(CharW)) * ScaleX);
            Height = Max(Height, static_cast<INT>(static_cast<FLOAT>(static_cast<INT>(SpaceY) + CharH) * ScaleY));
            if (static_cast<FLOAT>(Width) > ClipX)
                break;
            const UBOOL bBreak = IsWrapPoint(Text, i, '\n');
            if (bBreak || !bGotWord)
            {
                WordHeight = Height;
                WordWidth = Width;
                WordEnd = i + 1;
                bGotWord = bGotWord || bBreak;
            }
            i++;
        }
        if (!WordEnd)
            return;
        const FLOAT LineY = OrgY + CurY;
        if (Draw && LineY < static_cast<FLOAT>(Viewport->SizeY) && 0.f < static_cast<FLOAT>(WordHeight) + LineY)
        {
            FLOAT DrawX;
            if (Center == 1)
                DrawX = (ClipX - static_cast<FLOAT>(WordWidth)) * 0.5f + CurX;
            else if (Center == 2)
                DrawX = (ClipX - static_cast<FLOAT>(WordWidth)) - CurX;
            else
                DrawX = CurX;
            const INT Drawn = DrawIconString(this, InFont, ScaleX, ScaleY, static_cast<INT>(DrawX), static_cast<INT>(CurY), Icons, IconChar,
                *FString(Text).Left(WordEnd), Color, 0, 0);
            CurX = static_cast<FLOAT>(static_cast<INT>(DrawX) + Drawn);
        }
        CurX = OldCurX;
        CurY = static_cast<FLOAT>(WordHeight) + CurY;
        YL += WordHeight;
        XL = Max(XL, WordWidth);
        Text += WordEnd;
        while (*Text == ' ')
            Text++;
    } while (*Text);
}

// 0x000de7a4
void UCanvas::WrappedStrLenf(UFont* InFont, INT& XL, INT& YL, const TCHAR* Fmt, ...)
{
    TCHAR Text[4096];
    va_list Args;
    va_start(Args, Fmt);
    vsnprintf(Text, sizeof(Text), Fmt, Args);
    va_end(Args);
    WrappedPrint(0, XL, YL, InFont, 1.f, 1.f, 0, Text);
}

// 0x000de7f0
void UCanvas::WrappedPrintf(UFont* InFont, INT Center, const TCHAR* Fmt, ...)
{
    TCHAR Text[4096];
    va_list Args;
    va_start(Args, Fmt);
    vsnprintf(Text, sizeof(Text), Fmt, Args);
    va_end(Args);
    INT XL, YL;
    WrappedPrint(1, XL, YL, InFont, 1.f, 1.f, Center, Text);
}

// 0x000de847
void UCanvas::WrappedIconPrintf(UFont* InFont, FLOAT ScaleX, FLOAT ScaleY, INT Center, const TArray<UTexture*>& Icons, TCHAR IconChar,
    const TCHAR* Fmt, ...)
{
    TCHAR Text[4096];
    va_list Args;
    va_start(Args, Fmt);
    vsnprintf(Text, sizeof(Text), Fmt, Args);
    va_end(Args);
    INT XL, YL;
    WrappedIconPrint(1, XL, YL, InFont, ScaleX, ScaleY, Center, Icons, IconChar, Text);
}

// 0x000de8a6
void UCanvas::WrappedStrLenf(UFont* InFont, FLOAT ScaleX, FLOAT ScaleY, INT& XL, INT& YL, const TCHAR* Fmt, ...)
{
    TCHAR Text[4096];
    va_list Args;
    va_start(Args, Fmt);
    vsnprintf(Text, sizeof(Text), Fmt, Args);
    va_end(Args);
    WrappedPrint(0, XL, YL, InFont, ScaleX, ScaleY, 0, Text);
}

// 0x000de8f4
void UCanvas::WrappedPrintf(UFont* InFont, FLOAT ScaleX, FLOAT ScaleY, INT Center, const TCHAR* Fmt, ...)
{
    TCHAR Text[4096];
    va_list Args;
    va_start(Args, Fmt);
    vsnprintf(Text, sizeof(Text), Fmt, Args);
    va_end(Args);
    INT XL, YL;
    WrappedPrint(1, XL, YL, InFont, ScaleX, ScaleY, Center, Text);
}

// 0x000de94d
void UCanvas::execDrawText(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(InText);
    P_GET_UBOOL_OPTX(CR, 1);
    P_FINISH;
    if (!Style)
        return;
    if (!Font)
    {
        Stack.Logf(NAME_Warning, TEXT("DrawText: No font"));
        return;
    }
    INT XL = 0, YL = 0;
    WrappedPrint(Style, XL, YL, Font, 1.f, 1.f, bCenter, *InText);
    CurX = static_cast<FLOAT>(XL) + CurX;
    CurYL = Max(CurYL, static_cast<FLOAT>(YL));
    if (CR)
    {
        CurX = 0.f;
        CurY = CurY + CurYL;
        CurYL = 0.f;
    }
}

// 0x000dea77. splits text into lines no wider than Width. a colour code (escape and three bytes) seen on one line
// starts every later line.
void UCanvas::WrapStringToArray(const TCHAR* Text, TArray<FString>* OutArray, FLOAT Width, UFont* InFont, TCHAR EOL)
{
    if (!*Text)
        return;
    if (!InFont)
        InFont = Font;
    TCHAR ColorCode[5] = { 0, 0, 0, 0, 0 };
    UBOOL bHasColor = 0;
    const TCHAR* C = Text;
    do
    {
        while (*C == EOL)
        {
            OutArray->AddItem(FString(TEXT("")));
            C++;
        }
        if (!*C)
            return;
        FString Line;
        Line = bHasColor ? FString(ColorCode) : FString(TEXT(""));
        INT WordEnd = 0;
        INT LineWidth = 0;
        INT ColorChars = 0;
        UBOOL bGotWord = 0;
        if (*C)
        {
            for (INT i = 0; C[i] && C[i] != EOL;)
            {
                if (C[i] == 0x1b)
                    ColorChars = 4;
                if (!ColorChars)
                {
                    INT CharW, CharH;
                    InFont->GetCharSize(C[i], CharW, CharH);
                    LineWidth += static_cast<INT>(static_cast<FLOAT>(InFont->Kerning) + SpaceX + static_cast<FLOAT>(CharW));
                    if (Width < static_cast<FLOAT>(LineWidth))
                        break;
                }
                else
                {
                    ColorCode[4 - ColorChars--] = C[i];
                    bHasColor = 1;
                }
                const UBOOL bBreak = IsWrapPoint(C, i, EOL);
                if (bBreak || !bGotWord)
                {
                    WordEnd = i + 1;
                    bGotWord = bGotWord || bBreak;
                }
                i++;
            }
            if (!WordEnd)
            {
                // nothing fits: the line takes one character. the xbox passes the string pointer for the %c, so the
                // character is the pointer's low byte.
                OutArray->AddItem(Line + FString::Printf(TEXT("%c"), static_cast<INT>(reinterpret_cast<PTRINT>(C))));
                C++;
            }
            else
                OutArray->AddItem(Line + FString(C).Left(WordEnd));
        }
        C += WordEnd;
        while (*C == ' ')
            C++;
        if (*C == EOL)
            C++;
    } while (*C);
}

// at 0x0047e530 on the xbox
static FDynamicLight GScreenLights[4];

void UCanvas::SetScreenLight(INT Index, const FVector& Position, FColor Color, FLOAT Radius)
{
    const FLOAT R = Color.R * (1.f / 255.f);
    const FLOAT G = Color.G * (1.f / 255.f);
    const FLOAT B = Color.B * (1.f / 255.f);
    if (static_cast<DWORD>(Index) >= 4)
        return;
    FDynamicLight& Light = GScreenLights[Index];
    Light.Position = Position;
    Light.Color = FPlane(R, G, B, 0.f);
    Light.Radius = Radius;
    Light.Direction = FVector(1.f, 0.f, 0.f);
}

void UCanvas::DrawScreenActor(AActor* Actor, UBOOL Wireframe, UBOOL ClearZ, FLOAT DisplayFOV)
{
    if (!Actor)
        return;
    Flush();

    AActor* Viewer = Viewport->Actor;
    const INT OldRendMap = Viewport->Actor->RendMap;
    Viewport->Actor->RendMap = Wireframe ? 1 : 0x24;
    FRenderInterface* RI = Viewport->RI;
    if (ClearZ)
        RI->Clear(0, FColor(0, 0, 0, 255), 1, 1.f, 0, 0);

    Actor->bHidden = 0;
    for (INT i = 0; i < Actor->Attached.Num(); i++)
        Actor->Attached[i]->bHidden = 0;

    FSphere Bounds(FVector(0.f, 0.f, 0.f), 0.f);
    UPrimitive* Primitive = Actor->Mesh ? static_cast<UPrimitive*>(Actor->Mesh) : static_cast<UPrimitive*>(Actor->StaticMesh);
    if (Primitive)
        Bounds = Primitive->BoundingSphere;
    const FSphere LitSphere(FVector(Bounds.X - Actor->Location.X, Bounds.Y - Actor->Location.Y, Bounds.Z - Actor->Location.Z), Bounds.W);
    RI->EnableLighting(1, 0, 1, nullptr, 0, LitSphere, 0);

    const FLOAT Modulate = Min(ColorModulate.X, Min(ColorModulate.Y, Min(ColorModulate.Z, ColorModulate.W)));
    const BYTE Ambient = (BYTE)(INT)((FLOAT)Actor->AmbientGlow * Modulate);
    RI->SetAmbientLight(FColor(Ambient, Ambient, Ambient, Ambient));

    for (INT i = 0; i < 4; i++)
    {
        FDynamicLight& Light = GScreenLights[i];
        if (Light.Radius == 0.f)
        {
            RI->SetLight(i, nullptr, 1.f);
        }
        else
        {
            // the light is dimmed only while it is handed over.
            const FPlane SavedColor = Light.Color;
            Light.Color = FPlane(SavedColor.X * Modulate, SavedColor.Y * Modulate, SavedColor.Z * Modulate, SavedColor.W * Modulate);
            RI->SetLight(i, &Light, 1.f);
            Light.Color = SavedColor;
        }
    }

    {
        FActorSceneNode Node(Viewport, &Viewport->RenderTarget, Actor, Viewer, FVector(0.f, 0.f, 0.f), FRotator(0, 0, 0), DisplayFOV, 0);
        Node.Render(RI);
    }

    Viewport->Actor->RendMap = OldRendMap;
    Actor->bHidden = 1;
    for (INT i = 0; i < Actor->Attached.Num(); i++)
        Actor->Attached[i]->bHidden = 1;
}

// 0x000e4a37. a line in the world, drawn at once through the owner's viewport.
void AHUD::execDraw3DLine(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FVector, Start);
    P_GET_STRUCT(FVector, End);
    P_GET_STRUCT(FColor, LineColor);
    P_FINISH;
    if (!PlayerOwner || !PlayerOwner->Player)
        return;
    UViewport* Viewport = Cast<UViewport>(PlayerOwner->Player);
    if (!Viewport)
        return;
    FLineBatcher LineBatcher(Viewport->RI, 1);
    LineBatcher.DrawLine(Start, End, LineColor);
}

// 0x000c8f40
void UScriptedTexture::execSetSize(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Width);
    P_GET_INT(Height);
    P_FINISH;
    USize = Width;
    UClamp = Width;
    UBits = appCeilLogTwo(Width);
    VSize = Height;
    VClamp = Height;
    VBits = appCeilLogTwo(Height);
    Revision++;
}

// 0x000c8fce
void UScriptedTexture::execDrawTile(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(X);
    P_GET_FLOAT(Y);
    P_GET_FLOAT(XL);
    P_GET_FLOAT(YL);
    P_GET_FLOAT(U);
    P_GET_FLOAT(V);
    P_GET_FLOAT(UL);
    P_GET_FLOAT(VL);
    P_GET_OBJECT(UMaterial, Material);
    P_GET_STRUCT(FColor, Color);
    P_FINISH;
    FCanvasUtil CanvasUtil(RenderTarget, RenderViewport->RI);
    CanvasUtil.DrawTile(X, Y, XL + X, YL + Y, U, V, UL + U, VL + V, 0.f, Material, Color);
}

// 0x000c9453
void UScriptedTexture::execDrawText(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(StartX);
    P_GET_INT(StartY);
    P_GET_STR(Text);
    P_GET_OBJECT(UFont, Font);
    P_GET_STRUCT(FColor, Color);
    P_FINISH;
    if (!Font)
    {
        GLog->Logf(NAME_ScriptWarning, TEXT("No font passed to ScriptedTexture.DrawText(%s)"), *Text);
        return;
    }
    FCanvasUtil CanvasUtil(RenderTarget, RenderViewport->RI);
    CanvasUtil.DrawString(StartX, StartY, *Text, Font, Color, 1.f, 1.f, 0);
}

// 0x000c95a4. the width is measured by drawing the text in a colour of all zeroes; the height is the first
// character's.
void UScriptedTexture::execTextSize(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Text);
    P_GET_OBJECT(UFont, Font);
    P_GET_INT_REF(Width);
    P_GET_INT_REF(Height);
    P_FINISH;
    if (!Font)
    {
        GLog->Logf(NAME_ScriptWarning, TEXT("No font passed to ScriptedTexture.TextSize(%s)"), *Text);
        return;
    }
    FCanvasUtil CanvasUtil(RenderTarget, RenderViewport->RI);
    *Width = CanvasUtil.DrawString(0, 0, *Text, Font, FColor(0, 0, 0, 0), 1.f, 1.f, 0);
    *Height = Font->Characters[0].VSize;
}

// 0x0002bf2a
void AHUD::execGetConsoleFont(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UCanvas, C);
    P_FINISH;
    *(UFont**)Result = GetConsoleFont(C);
}

UFont* AHUD::GetConsoleFont(UCanvas* C)
{
    INT FontSize = ((AHUD*)GetClass()->GetDefaultObject())->ConsoleFontSize;
    if (C->ClipX < 640.f)
        FontSize++;
    if (C->ClipX < 800.f)
        FontSize++;
    if (C->ClipX < 1024.f)
        FontSize++;
    if (C->ClipX < 1280.f)
        FontSize++;
    if (C->ClipX < 1600.f)
        FontSize++;
    if (7 < FontSize)
        FontSize = 8;
    return eventLoadFontStatic(FontSize);
}

// 0x0002bf7d
void AHUD::execDrawLevelAction(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UCanvas, C);
    P_FINISH;
    *(DWORD*)Result = DrawLevelAction(C);
}

UBOOL AHUD::DrawLevelAction(UCanvas* C)
{
    FString BigMessage;
    switch (Level->LevelAction)
    {
    case 0:
        // a pause nobody can lift times out when no menu is up
        if (GEngine->Client->Viewports.Num() <= 1
            && (!PlayerOwner || !PlayerOwner->Player || !PlayerOwner->Player->Console || !PlayerOwner->Player->Console->CurMenu)
            && Level->Pauser && Level->PauseDelay + 0.2f < Level->TimeSeconds)
            Level->Pauser = NULL;
        break;
    case 1:
        BigMessage = LoadingMessage;
        break;
    case 2:
        BigMessage = SavingMessage;
        break;
    case 3:
        BigMessage = ConnectingMessage;
        break;
    case 4:
        BigMessage = PrecachingMessage;
        break;
    }
    if (!BigMessage.Len())
        return 0;
    // a black shadow, then the message; both pass the message as the format
    C->Style = 1;
    C->Font = 640.f < C->ClipX ? LargeFont : BigFont;
    C->CurX = 0.f;
    C->CurY = C->ClipY * 0.33f + 1.f;
    C->DrawColor = FColor(0, 0, 0, 255);
    C->WrappedPrintf(C->Font, 1, *BigMessage);
    BigMessage += TEXT(" ");
    C->DrawColor = FColor(255, 0, 0, 255);
    C->CurY = C->ClipY * 0.33f;
    C->WrappedPrintf(C->Font, 1, *BigMessage);
    return 1;
}

void UCanvas::execDrawScreenActor(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AActor, Actor);
    P_GET_FLOAT_OPTX(DisplayFOV, Viewport->Actor->FovAngle);
    P_GET_UBOOL_OPTX(Wireframe, 0);
    P_GET_UBOOL_OPTX(ClearZ, 0);
    P_FINISH;
    DrawScreenActor(Actor, Wireframe, ClearZ, DisplayFOV);
}

void UCanvas::execSetScreenLight(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Index);
    P_GET_STRUCT(FVector, Position);
    P_GET_STRUCT(FColor, Color);
    P_GET_FLOAT_OPTX(Radius, 0.f);
    P_FINISH;
    SetScreenLight(Index, Position, Color, Radius);
}

void AHUD::Destroy()
{
    if (Movie && Movie->FMovie)
    {
        delete Movie->FMovie;
        Movie->FMovie = nullptr;
    }
    if (TextureMovie && TextureMovie->Movie && TextureMovie->Movie->FMovie)
    {
        delete TextureMovie->Movie->FMovie;
        TextureMovie->Movie->FMovie = nullptr;
    }
    UObject::Destroy();
}

AHUD::AHUD()
{
    Movie = static_cast<UMovie*>(UObject::StaticConstructObject(UMovie::StaticClass()));
    if (Movie)
        Movie->FMovie = nullptr;
    TextureMovie = static_cast<UMovieTexture*>(UObject::StaticConstructObject(UMovieTexture::StaticClass()));
    if (TextureMovie)
    {
        TextureMovie->Movie = static_cast<UMovie*>(UObject::StaticConstructObject(UMovie::StaticClass()));
        if (TextureMovie->Movie)
            TextureMovie->Movie->FMovie = nullptr;
    }
}
