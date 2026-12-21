#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include "UnRenderUtil.h"

#include <cmath>
#include <cstring>

UBOOL GSwapRedBlue = 0;

FCanvasUtil::FCanvasUtil(FLOAT Width, FLOAT Height, FRenderInterface* InRI)
{
    SetupCanvas(Width, Height, InRI);
}

FCanvasUtil::FCanvasUtil(FBaseTexture* RenderTarget, FRenderInterface* InRI)
{
    SetupCanvas(static_cast<FLOAT>(RenderTarget->GetWidth()), static_cast<FLOAT>(RenderTarget->GetHeight()), InRI);
}

FCanvasUtil::~FCanvasUtil()
{
    Flush();
}

// 0x00155ee1. points the canvas at a render interface and a target size, and clears the batch state.
void FCanvasUtil::SetupCanvas(FLOAT Width, FLOAT Height, FRenderInterface* InRI)
{
    RI = InRI;
    // canvas pixels to clip space, with pixel centres on texel centres
    CanvasToScreen = FTranslationMatrix(FVector(Width * -0.5f - 0.5f, Height * -0.5f - 0.5f, 0.f))
        * FScaleMatrix(FVector(2.f / Width, -2.f / Height, 1.f));
    ScreenToCanvas = CanvasToScreen.Inverse();
    CacheId = MakeCacheId(RRT_VertexStream);
    InvIconCanvasWidth = 1.f / 800.f;
    Material = NULL;
    NumPrimitives = 0;
    InvIconCanvasHeight = 1.f / 600.f;
    bCurvedSurface = 0;
    PrimitiveType = PT_LineList;
    bCubemap = 0;
    IconZ = 1.f;
    IconColor = FColor(255, 255, 255, 255);
}

// 0x00156658
void FCanvasUtil::SetupCanvas(FBaseTexture* RenderTarget, FRenderInterface* InRI)
{
    SetupCanvas(static_cast<FLOAT>(RenderTarget->GetWidth()), static_cast<FLOAT>(RenderTarget->GetHeight()), InRI);
}

// port: a layout width at least the screen's turns re-anchoring off. the blocks come from the last presented frame
// (PortTakeSkip), not from the frame counter, which turns over partway through a frame's 2D and so would build them
// from part of it, a different part each time.
void FCanvasUtil::PortSetLayout(FLOAT LayoutW, FLOAT ScreenW)
{
    PortEndDraw();
    PortLayoutW = LayoutW < ScreenW - 0.5f ? LayoutW : 0.f;
    PortScreenW = ScreenW;
}

// port: the pieces collected so far join into blocks
void FCanvasUtil::PortBuildBlocks()
{
    const INT Num = PortPieces.Num();
    TArray<INT> Parent;
    Parent.Add(Num);
    for (INT i = 0; i < Num; i++)
        Parent[i] = i;
    const auto Root = [&](INT i)
    {
        while (Parent[i] != i)
            i = Parent[i] = Parent[Parent[i]];
        return i;
    };
    const FLOAT Touch = 2.f;
    for (INT i = 0; i < Num; i++)
        for (INT j = i + 1; j < Num; j++)
        {
            const FPortRect& A = PortPieces[i];
            const FPortRect& B = PortPieces[j];
            if (A.Layer == B.Layer && A.X1 <= B.X2 + Touch && B.X1 <= A.X2 + Touch && A.Y1 <= B.Y2 + Touch && B.Y1 <= A.Y2 + Touch)
                Parent[Root(i)] = Root(j);
            // in a menu, pieces close together on one text row (a button's icon and label, labels in a row) stay together
            else if (A.Layer == 1 && B.Layer == 1)
            {
                const FLOAT HA = A.Y2 - A.Y1;
                const FLOAT HB = B.Y2 - B.Y1;
                const FLOAT Overlap = Min(A.Y2, B.Y2) - Max(A.Y1, B.Y1);
                const FLOAT Gap = Max(B.X1 - A.X2, A.X1 - B.X2);
                // pieces of very different heights (a button beside a panel's frame) are not one row. a quarter let the
                // mission screen's start button join the picture panel's edge at some scales.
                if (Overlap >= Min(HA, HB) * 0.5f && Gap <= Max(HA, HB) * 3.f && Min(HA, HB) >= Max(HA, HB) * 0.5f)
                    Parent[Root(i)] = Root(j);
            }
        }
    // a caption or column header just above or below a piece that spans it belongs with that piece, unless either is
    // part of a stretched block
    TArray<FLOAT> RootW;
    RootW.Add(Num);
    {
        TArray<FPortRect> Ext;
        Ext.Add(Num);
        for (INT i = 0; i < Num; i++)
            Ext[i] = {1e30f, 1e30f, -1e30f, -1e30f};
        for (INT i = 0; i < Num; i++)
        {
            FPortRect& E = Ext[Root(i)];
            E.X1 = Min(E.X1, PortPieces[i].X1);
            E.X2 = Max(E.X2, PortPieces[i].X2);
        }
        for (INT i = 0; i < Num; i++)
            RootW[i] = Ext[Root(i)].X2 - Ext[Root(i)].X1;
    }
    for (INT i = 0; i < Num; i++)
        for (INT j = i + 1; j < Num; j++)
        {
            const FPortRect& A = PortPieces[i];
            const FPortRect& B = PortPieces[j];
            if (RootW[i] >= PortLayoutW * 0.9f || RootW[j] >= PortLayoutW * 0.9f || A.Layer != B.Layer)
                continue;
            const bool bAWide = A.X2 - A.X1 >= B.X2 - B.X1;
            const FPortRect& Wide = bAWide ? A : B;
            const FPortRect& Narrow = bAWide ? B : A;
            const FLOAT Gap = Max(A.Y1 - B.Y2, B.Y1 - A.Y2);
            if (Narrow.X1 >= Wide.X1 && Narrow.X2 <= Wide.X2 && Gap <= Min(A.Y2 - A.Y1, B.Y2 - B.Y1))
                Parent[Root(i)] = Root(j);
        }
    // the last frame's sub-block each piece overlaps most. two pieces that were in different sub-blocks stay apart
    // when they come to touch, so an animated piece brushing its neighbour does not move both.
    TArray<INT> PrevSub;
    PrevSub.Add(Num);
    for (INT i = 0; i < Num; i++)
    {
        const FPortRect& P = PortPieces[i];
        PrevSub[i] = INDEX_NONE;
        FLOAT BestArea = 0.f;
        for (INT k = 0; k < PortBlocks.Num(); k++)
        {
            const FPortRect& B = PortBlocks[k];
            const FLOAT Area = (Min(P.X2, B.X2) - Max(P.X1, B.X1)) * (Min(P.Y2, B.Y2) - Max(P.Y1, B.Y1));
            if (PortBlockSub[k] && B.Layer == P.Layer && P.X1 < B.X2 && B.X1 < P.X2 && P.Y1 < B.Y2 && B.Y1 < P.Y2 && Area > BestArea)
            {
                PrevSub[i] = k;
                BestArea = Area;
            }
        }
    }
    PortBlocks.Empty();
    PortBlockShifts.Empty();
    PortBlockStretch.Empty();
    PortBlockSub.Empty();
    TArray<INT> BlockOf;
    BlockOf.Add(Num);
    for (INT i = 0; i < Num; i++)
        BlockOf[i] = INDEX_NONE;
    for (INT i = 0; i < Num; i++)
    {
        const INT R = Root(i);
        if (BlockOf[R] == INDEX_NONE)
        {
            BlockOf[R] = PortBlocks.Num();
            PortBlocks.AddItem(PortPieces[i]);
        }
        FPortRect& B = PortBlocks[BlockOf[R]];
        const FPortRect& P = PortPieces[i];
        B = {Min(B.X1, P.X1), Min(B.Y1, P.Y1), Max(B.X2, P.X2), Max(B.Y2, P.Y2), B.Layer};
    }
    // a menu drawn over a full screen picture keeps its blocks on the picture, as the pc's wide layout does
    const UBOOL Backdrop[2] = {PortBackdropSeen[0], PortBackdropSeen[1]};
    PortBackdropSeen[0] = PortBackdropSeen[1] = 0;
    for (INT i = 0; i < PortBlocks.Num(); i++)
    {
        const FPortRect& B = PortBlocks[i];
        const UBOOL bOnBackdrop = B.Layer == 1 && Backdrop[1];
        // over a backdrop a block keeps its place on the stretched picture: its middle moves with the stretch
        PortBlockShifts.AddItem(bOnBackdrop ? (B.X1 + B.X2) * 0.5f * (PortScreenW / PortLayoutW - 1.f) : PortThirdsShift(B.X1, B.X2));
        PortBlockStretch.AddItem(PortBlocks[i].X2 - PortBlocks[i].X1 >= PortLayoutW * 0.9f);
        PortBlockSub.AddItem(0);
    }
    // in a stretched block, the pieces off the frame that touch form sub-blocks, which keep their shape and move to
    // where the stretch puts their middle. a piece that carries on a frame piece's row stays with the frame.
    const INT NumMain = PortBlocks.Num();
    // icon art drawn at 1.2x leaves 2.4 pixel seams
    const FLOAT SubTouch = 3.f;
    TArray<INT> SubParent;
    SubParent.Add(Num);
    for (INT i = 0; i < Num; i++)
        SubParent[i] = PortBlockStretch[BlockOf[Root(i)]] && !PortIsFrame(PortPieces[i]) ? i : INDEX_NONE;
    for (INT i = 0; i < Num; i++)
        for (INT j = 0; j < Num && SubParent[i] != INDEX_NONE; j++)
        {
            const FPortRect& A = PortPieces[i];
            const FPortRect& F = PortPieces[j];
            if (j != i && A.Layer == F.Layer && PortIsFrame(F) && Abs(A.Y1 - F.Y1) <= Touch && Abs(A.Y2 - F.Y2) <= Touch && A.X1 <= F.X2 + Touch
                && F.X1 <= A.X2 + Touch)
                SubParent[i] = INDEX_NONE;
        }
    const auto SubRoot = [&](INT i)
    {
        while (SubParent[i] != i)
            i = SubParent[i] = SubParent[SubParent[i]];
        return i;
    };
    // each set carries the last frame's sub-block of its pieces, so a new piece cannot bridge two old ones
    for (INT i = 0; i < Num; i++)
        for (INT j = i + 1; j < Num && SubParent[i] != INDEX_NONE; j++)
        {
            const FPortRect& A = PortPieces[i];
            const FPortRect& B = PortPieces[j];
            if (SubParent[j] == INDEX_NONE || BlockOf[Root(i)] != BlockOf[Root(j)] || A.X1 > B.X2 + SubTouch
                || B.X1 > A.X2 + SubTouch || A.Y1 > B.Y2 + SubTouch || B.Y1 > A.Y2 + SubTouch)
                continue;
            const INT RI = SubRoot(i);
            const INT RJ = SubRoot(j);
            if (RI == RJ || (PrevSub[RI] != INDEX_NONE && PrevSub[RJ] != INDEX_NONE && PrevSub[RI] != PrevSub[RJ]))
                continue;
            SubParent[RI] = RJ;
            if (PrevSub[RJ] == INDEX_NONE)
                PrevSub[RJ] = PrevSub[RI];
        }
    TArray<INT> SubOf;
    SubOf.Add(Num);
    for (INT i = 0; i < Num; i++)
        SubOf[i] = INDEX_NONE;
    for (INT i = 0; i < Num; i++)
    {
        if (SubParent[i] == INDEX_NONE)
            continue;
        const INT R = SubRoot(i);
        if (SubOf[R] == INDEX_NONE)
        {
            SubOf[R] = PortBlocks.Num();
            PortBlocks.AddItem(PortPieces[i]);
            PortBlockShifts.AddItem(0.f);
            PortBlockStretch.AddItem(0);
            PortBlockSub.AddItem(1);
        }
        FPortRect& B = PortBlocks[SubOf[R]];
        const FPortRect& P = PortPieces[i];
        B = {Min(B.X1, P.X1), Min(B.Y1, P.Y1), Max(B.X2, P.X2), Max(B.Y2, P.Y2), B.Layer};
    }
    for (INT i = NumMain; i < PortBlocks.Num(); i++)
        PortBlockShifts[i] = (PortBlocks[i].X1 + PortBlocks[i].X2) * 0.5f * (PortScreenW / PortLayoutW - 1.f);
    PortPieces.Empty();
}

// port: keeps a piece for the next blocks. a piece across the width stretches alone and joins nothing.
void FCanvasUtil::PortRecord(const FPortRect& Piece)
{
    PortNoteBackdrop(Piece);
    // a screen drawn without the engine ticking never starts a new frame, so stop collecting
    if (Piece.X2 - Piece.X1 < PortLayoutW * 0.9f && PortPieces.Num() < 4096)
        PortPieces.AddItem(Piece);
}

// port: a piece of a stretched block's frame: one at either edge or across the width
UBOOL FCanvasUtil::PortIsFrame(const FPortRect& Piece) const
{
    return Piece.X1 <= PortLayoutW * 0.05f || Piece.X2 >= PortLayoutW * 0.95f || Piece.X2 - Piece.X1 >= PortLayoutW * 0.9f;
}

// port: the left third keeps its place against the left edge, the right third against the right, the middle is centred
FLOAT FCanvasUtil::PortThirdsShift(FLOAT X1, FLOAT X2) const
{
    const FLOAT Pad = appFloor((PortScreenW - PortLayoutW) * 0.5f);
    const FLOAT Mid = (X1 + X2) * 0.5f;
    return Mid < PortLayoutW / 3.f ? 0.f : (Mid > PortLayoutW * 2.f / 3.f ? Pad * 2.f : Pad);
}

// port: places a piece and keeps it for the present, which builds the next blocks from it
void FCanvasUtil::PortPlace(const FPortRect& Piece, UBOOL bKeepShape, FLOAT& Shift, UBOOL& bStretch)
{
    PortFind(Piece, bKeepShape, Shift, bStretch);
    PortNoteBackdrop(Piece);
    if (Piece.X2 - Piece.X1 >= PortLayoutW * 0.9f)
        return;
    if (PortPlaced.Num() < 4096)
        PortPlaced.AddItem({Piece, Shift, bStretch, bKeepShape});
}

// port: a piece takes the placement of the smallest block holding its middle, or its own if it is new
void FCanvasUtil::PortFind(const FPortRect& Piece, UBOOL bKeepShape, FLOAT& Shift, UBOOL& bStretch) const
{
    Shift = 0.f;
    bStretch = Piece.X2 - Piece.X1 >= PortLayoutW * 0.9f;
    if (bStretch)
        return;
    const FLOAT CX = (Piece.X1 + Piece.X2) * 0.5f;
    const FLOAT CY = (Piece.Y1 + Piece.Y2) * 0.5f;
    const UBOOL bFrame = PortIsFrame(Piece);
    INT Best = INDEX_NONE;
    FLOAT BestArea = 0.f;
    for (INT i = 0; i < PortBlocks.Num(); i++)
    {
        const FPortRect& B = PortBlocks[i];
        if (B.Layer != Piece.Layer || CX < B.X1 || CX > B.X2 || CY < B.Y1 || CY > B.Y2 || (bFrame && PortBlockSub[i]))
            continue;
        const FLOAT Area = (B.X2 - B.X1) * (B.Y2 - B.Y1);
        if (Best == INDEX_NONE || Area < BestArea)
        {
            Best = i;
            BestArea = Area;
        }
    }
    if (Best == INDEX_NONE)
    {
        // a new caption takes the block it will join next frame, so it does not jump
        FLOAT BestGap = Piece.Y2 - Piece.Y1;
        for (INT i = 0; i < PortBlocks.Num(); i++)
        {
            const FPortRect& B = PortBlocks[i];
            const FLOAT Gap = Max(B.Y1 - Piece.Y2, Piece.Y1 - B.Y2);
            if (B.Layer == Piece.Layer && !PortBlockStretch[i] && Piece.X1 >= B.X1 && Piece.X2 <= B.X2 && Gap <= BestGap)
            {
                Best = i;
                BestGap = Gap;
            }
        }
        Shift = Best == INDEX_NONE ? PortThirdsShift(Piece.X1, Piece.X2) : PortBlockShifts[Best];
        return;
    }
    if (!PortBlockStretch[Best])
    {
        Shift = PortBlockShifts[Best];
        return;
    }
    // in a stretched block, wide pieces stretch and the rest move their middle to where the stretch puts it
    bStretch = !bKeepShape && Piece.X2 - Piece.X1 >= PortLayoutW * 0.25f;
    if (!bStretch)
        Shift = CX * (PortScreenW / PortLayoutW - 1.f);
}

UBOOL FCanvasUtil::PortTakeSkip()
{
    FLOAT Moved = 0.f;
    FLOAT All = 0.f;
    if (PortLayoutW > 0.f && PortPlaced.Num())
    {
        // the pieces placed since the last present are the whole frame: they make the blocks the next frame places by
        PortPieces.Empty();
        for (INT i = 0; i < PortPlaced.Num(); i++)
            PortPieces.AddItem(PortPlaced[i].Piece);
        PortBuildBlocks();
        for (INT i = 0; i < PortPlaced.Num(); i++)
        {
            const FPortPlaced& P = PortPlaced[i];
            FLOAT Shift;
            UBOOL bStretch;
            PortFind(P.Piece, P.bKeepShape, Shift, bStretch);
            const FLOAT Area = (P.Piece.X2 - P.Piece.X1) * (P.Piece.Y2 - P.Piece.Y1);
            All += Area;
            if (bStretch != P.bStretch || (!bStretch && Abs(Shift - P.Shift) > 0.5f))
                Moved += Area;
        }
    }
    const UBOOL bSkip = !PortSkipped && Moved > All * 0.5f;
    PortSkipped = bSkip;
    PortPlaced.Empty();
    return bSkip;
}

FLOAT FCanvasUtil::PortScreenToLayoutX(FLOAT X, FLOAT Y) const
{
    if (PortLayoutW <= 0.f)
        return X;
    const FLOAT Stretch = PortScreenW / PortLayoutW;
    INT Best = INDEX_NONE;
    FLOAT BestArea = 0.f;
    for (INT i = 0; i < PortBlocks.Num(); i++)
    {
        const FPortRect& B = PortBlocks[i];
        const FLOAT X1 = PortBlockStretch[i] ? B.X1 * Stretch : B.X1 + PortBlockShifts[i];
        const FLOAT X2 = PortBlockStretch[i] ? B.X2 * Stretch : B.X2 + PortBlockShifts[i];
        if (X < X1 || X > X2 || Y < B.Y1 || Y > B.Y2)
            continue;
        const FLOAT Area = (B.X2 - B.X1) * (B.Y2 - B.Y1);
        if (Best == INDEX_NONE || Area < BestArea)
        {
            Best = i;
            BestArea = Area;
        }
    }
    if (Best != INDEX_NONE)
        return PortBlockStretch[Best] ? X / Stretch : X - PortBlockShifts[Best];
    const FLOAT Pad = appFloor((PortScreenW - PortLayoutW) * 0.5f);
    const FLOAT Third = PortLayoutW / 3.f;
    if (X < Third + Pad * 0.5f)
        return Min(X, Third);
    if (X <= Third * 2.f + Pad * 1.5f)
        return Clamp(X - Pad, Third, Third * 2.f);
    return Max(X - Pad * 2.f, Third * 2.f);
}

// port: places the vertices of the draw since the last call, or measures and drops them
void FCanvasUtil::PortEndDraw()
{
    const INT End = Vertices.Num();
    if (PortLayoutW > 0.f && PortDrawStart < End)
    {
        const FVector& First = Vertices[PortDrawStart].Position;
        FPortRect Piece = {First.X, First.Y, First.X, First.Y, PortLayer};
        for (INT i = PortDrawStart + 1; i < End; i++)
        {
            const FVector& P = Vertices[i].Position;
            Piece = {Min(Piece.X1, P.X), Min(Piece.Y1, P.Y), Max(Piece.X2, P.X), Max(Piece.Y2, P.Y), PortLayer};
        }
        if (PortMeasuring || PortCollecting)
        {
            if (PortMeasuring)
                PortExtent = {Min(PortExtent.X1, Piece.X1), Min(PortExtent.Y1, Piece.Y1), Max(PortExtent.X2, Piece.X2), Max(PortExtent.Y2, Piece.Y2), PortLayer};
            else
                PortRecord(Piece);
            Vertices.Remove(PortDrawStart, End - PortDrawStart);
            NumPrimitives = PortDrawPrims;
        }
        else
        {
            FLOAT Shift = PortGroupShift;
            UBOOL bStretch = PortGroupStretch;
            if (!PortInGroup)
                PortPlace(Piece, 0, Shift, bStretch);
            const FLOAT Stretch = PortScreenW / PortLayoutW;
            for (INT i = PortDrawStart; i < End; i++)
                Vertices[i].Position.X = bStretch ? Vertices[i].Position.X * Stretch : Vertices[i].Position.X + Shift;
        }
    }
    PortDrawStart = Vertices.Num();
    PortDrawPrims = NumPrimitives;
}

// 0x00158af6. draws the batched primitives.
void FCanvasUtil::Flush()
{
    PortEndDraw();
    if (NumPrimitives <= 0 || !RI)
        return;
    RI->PushState(PUSH_Default);
    RI->SetDistanceFog(0, 0.f, 0.f, FColor(0, 0, 0, 255));
    RI->SetTransform(TT_LocalToWorld, FMatrix::Identity);
    RI->SetTransform(TT_WorldToCamera, FMatrix::Identity);
    RI->SetTransform(TT_CameraToScreen, CanvasToScreen);
    if (bCurvedSurface)
    {
        // bend the vertices towards the screen centre like a curved tv
        const FLOAT ScaleX = CanvasToScreen.M[0][0];
        const FLOAT ScaleY = -CanvasToScreen.M[1][1];
        const FLOAT InvX = 1.f / ScaleX;
        const FLOAT AngleScale = ScaleX * 16383.75f;
        const FLOAT InvY = 1.f / ScaleY;
        for (INT i = 0; i < Vertices.Num(); i++)
        {
            FVector& P = Vertices[i].Position;
            const FLOAT Bend = GMath.SinTab(static_cast<INT>(P.X * AngleScale)) * 0.1f;
            const FLOAT X = P.X * ScaleX - 1.f;
            const FLOAT Y = P.Y * ScaleY - 1.f;
            P.X = (X - X * Bend + 1.f) * InvX;
            P.Y = (Y - Y * Bend + 1.f) * InvY;
        }
    }
    // pc (engine 0x104c77a0): the vertices as a dynamic stream. the xbox copies them into the push buffer
    // (DrawPrimitiveUP), and always the flat ones, even for a cubemap's cross.
    const INT FirstVertex = RI->SetDynamicStream(VS_FixedFunction, this);
    RI->EnableLighting(0, 1, 0, NULL, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
    RI->SetMaterial(Material, NULL, NULL, NULL);
    RI->SetIndexBuffer(NULL, 0);
    RI->SetCullMode(CM_None);
    // port: a flat tile with a cubemap has no vertices in the array the pc draws, so nothing is drawn
    if (const INT NumVertices = bCubemap ? CubeVertices.Num() : Vertices.Num())
        RI->DrawPrimitive(PrimitiveType, FirstVertex, NumPrimitives, 0, NumVertices - 1);
    RI->PopState(0);
    CubeVertices.Empty();
    Vertices.Empty();
    NumPrimitives = 0;
    PortDrawStart = 0;
    PortDrawPrims = 0;
}

// 0x00158cf4. flushes when the primitive type or material changes.
void FCanvasUtil::BeginPrimitive(EPrimitiveType InType, UMaterial* InMaterial)
{
    // port: every draw begins here, so the previous one is complete
    PortEndDraw();
    if (PrimitiveType != InType || Material != InMaterial)
    {
        Flush();
        PrimitiveType = InType;
        Material = InMaterial;
        bCubemap = static_cast<BYTE>(CheckIfCubemap(InMaterial));
    }
}

static void AddTileVertices(FCanvasUtil* Util, const FCanvasVertex* Corners);

// 0x00158d2b. texture coordinates are in texels.
void FCanvasUtil::DrawTile(FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, FLOAT U1, FLOAT V1, FLOAT U2, FLOAT V2, FLOAT Z, UMaterial* InMaterial,
    FColor Color)
{
    const FColor C = RenderColor(Color);
    DWORD Diffuse;
    memcpy(&Diffuse, &C, sizeof(Diffuse));
    BeginPrimitive(PT_TriangleList, InMaterial);
    INT USize = 1, VSize = 1;
    if (InMaterial)
    {
        USize = InMaterial->MaterialUSize();
        VSize = InMaterial->MaterialVSize();
    }
    const FLOAT InvU = 1.f / static_cast<FLOAT>(USize);
    const FLOAT InvV = 1.f / static_cast<FLOAT>(VSize);
    FCanvasVertex V[4];
    V[0].Position = FVector(X1, Y1, Z);
    V[0].Diffuse = Diffuse;
    V[0].U = InvU * U1;
    V[0].V = InvV * V1;
    V[1].Position = FVector(X2, Y1, Z);
    V[1].Diffuse = Diffuse;
    V[1].U = InvU * U2;
    V[1].V = InvV * V1;
    V[2].Position = FVector(X2, Y2, Z);
    V[2].Diffuse = Diffuse;
    V[2].U = InvU * U2;
    V[2].V = InvV * V2;
    V[3].Position = FVector(X1, Y2, Z);
    V[3].Diffuse = Diffuse;
    V[3].U = InvU * U1;
    V[3].V = InvV * V2;
    AddTileVertices(this, V);
}

// whether the material is of the class, or is a modifier chain whose last material is
static UBOOL IsOrModifies(UMaterial* M, UClass* Class)
{
    if (!M)
        return 0;
    if (M->IsA(Class))
        return 1;
    if (!M->IsA(UModifier::StaticClass()))
        return 0;
    UBOOL Found = 0;
    do
    {
        M = static_cast<UModifier*>(M)->Material;
        Found = M && M->IsA(Class);
    } while (M && M->IsA(UModifier::StaticClass()));
    return Found;
}

// 0x0015669c
UBOOL FCanvasUtil::CheckIfCubemap(UMaterial* InMaterial)
{
    return IsOrModifies(InMaterial, UDynamicCubemap::StaticClass()) || IsOrModifies(InMaterial, UCubemap::StaticClass());
}

// a point turned about a unit axis through the origin. the xbox inlines the full axis-angle matrix, so the
// component along the axis is scaled by (1 - cos) + cos.
static FVector RotateAboutAxis(const FVector& P, const FVector& A, INT Angle)
{
    const FLOAT S = GMath.SinTab(Angle);
    const FLOAT C = GMath.CosTab(Angle);
    const FLOAT T = 1.f - C;
    return FVector(
        (T * A.X * A.X + C) * P.X + (T * A.X * A.Y - S * A.Z) * P.Y + (T * A.X * A.Z + S * A.Y) * P.Z,
        (T * A.X * A.Y + S * A.Z) * P.X + (T * A.Y * A.Y + C) * P.Y + (T * A.Y * A.Z - S * A.X) * P.Z,
        (T * A.X * A.Z - S * A.Y) * P.X + (T * A.Y * A.Z + S * A.X) * P.Y + (T * A.Z * A.Z + C) * P.Z);
}

// pc (engine 0x104c8a90): two triangles, corners 0 1 2 and 0 2 3. the xbox draws quads, which direct3d lacks.
static void AddTileVertices(FCanvasUtil* Util, const FCanvasVertex* Corners)
{
    static const INT Order[6] = { 0, 1, 2, 0, 2, 3 };
    for (INT Corner : Order)
        Util->Vertices.AddItem(Corners[Corner]);
    Util->NumPrimitives += 2;
}

// adds a quad from four canvas positions, with texture coordinates in texels
static void AddQuad(FCanvasUtil* Util, const FVector* P, FLOAT U1, FLOAT V1, FLOAT U2, FLOAT V2, UMaterial* InMaterial, FColor Color)
{
    const FColor C = RenderColor(Color);
    DWORD Diffuse;
    memcpy(&Diffuse, &C, sizeof(Diffuse));
    Util->BeginPrimitive(PT_TriangleList, InMaterial);
    INT USize = 1, VSize = 1;
    if (InMaterial)
    {
        USize = InMaterial->MaterialUSize();
        VSize = InMaterial->MaterialVSize();
    }
    const FLOAT InvU = 1.f / static_cast<FLOAT>(USize);
    const FLOAT InvV = 1.f / static_cast<FLOAT>(VSize);
    FCanvasVertex V[4];
    V[0].Position = P[0];
    V[0].Diffuse = Diffuse;
    V[0].U = InvU * U1;
    V[0].V = InvV * V1;
    V[1].Position = P[1];
    V[1].Diffuse = Diffuse;
    V[1].U = InvU * U2;
    V[1].V = InvV * V1;
    V[2].Position = P[2];
    V[2].Diffuse = Diffuse;
    V[2].U = InvU * U2;
    V[2].V = InvV * V2;
    V[3].Position = P[3];
    V[3].Diffuse = Diffuse;
    V[3].U = InvU * U1;
    V[3].V = InvV * V2;
    AddTileVertices(Util, V);
}

// 0x00159046. turns the tile in the screen plane.
void FCanvasUtil::DrawRotatedTile(FLOAT Angle, FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, FLOAT U1, FLOAT V1, FLOAT U2, FLOAT V2, FLOAT Z,
    UMaterial* InMaterial, FColor Color)
{
    FLOAT Half = (Y2 - Y1) * 0.5f;
    Y1 -= Half;
    Y2 -= Half;
    const FLOAT CenterY = (Y1 + Y2) * 0.5f;
    Y1 -= CenterY;
    Y2 -= CenterY;
    Half = (X2 - X1) * 0.5f;
    X2 -= Half;
    X1 -= Half;
    const FLOAT CenterX = (X1 + X2) * 0.5f;
    X1 -= CenterX;
    X2 -= CenterX;
    const FVector Axis(0.f, 0.f, 1.f);
    const FVector Center(CenterX, CenterY, 0.f);
    const INT IntAngle = static_cast<INT>(Angle);
    const FVector P[4] = {
        RotateAboutAxis(FVector(X1, Y1, Z), Axis, IntAngle) + Center,
        RotateAboutAxis(FVector(X2, Y1, Z), Axis, IntAngle) + Center,
        RotateAboutAxis(FVector(X2, Y2, Z), Axis, IntAngle) + Center,
        RotateAboutAxis(FVector(X1, Y2, Z), Axis, IntAngle) + Center,
    };
    AddQuad(this, P, U1, V1, U2, V2, InMaterial, Color);
}

// 0x001596b7. turns the tile about the screen normal, then the horizontal axis, then the vertical axis, and drops
// the depth the turns give it.
void FCanvasUtil::DrawRotatedTile(FLOAT RotZ, FLOAT RotX, FLOAT RotY, FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, FLOAT U1, FLOAT V1,
    FLOAT U2, FLOAT V2, FLOAT Z, UMaterial* InMaterial, FColor Color)
{
    const FLOAT HalfX = (X2 - X1) * 0.5f;
    const FLOAT HalfY = (Y2 - Y1) * 0.5f;
    X2 -= HalfX;
    X1 -= HalfX;
    Y1 -= HalfY;
    Y2 -= HalfY;
    const FLOAT CenterX = (X1 + X2) * 0.5f;
    const FLOAT CenterY = (Y1 + Y2) * 0.5f;
    X1 -= CenterX;
    X2 -= CenterX;
    Y1 -= CenterY;
    Y2 -= CenterY;
    FVector P[4] = { FVector(X1, Y1, 0.f), FVector(X2, Y1, 0.f), FVector(X2, Y2, 0.f), FVector(X1, Y2, 0.f) };
    if (RotZ != 0.f)
        for (INT i = 0; i < 4; i++)
            P[i] = RotateAboutAxis(P[i], FVector(0.f, 0.f, 1.f), static_cast<INT>(RotZ));
    if (RotX != 0.f)
        for (INT i = 0; i < 4; i++)
            P[i] = RotateAboutAxis(P[i], FVector(1.f, 0.f, 0.f), static_cast<INT>(RotX));
    if (RotY != 0.f)
        for (INT i = 0; i < 4; i++)
            P[i] = RotateAboutAxis(P[i], FVector(0.f, 1.f, 0.f), static_cast<INT>(RotY));
    for (INT i = 0; i < 4; i++)
    {
        P[i].X += CenterX;
        P[i].Y += CenterY;
        P[i].Z = Z;
    }
    AddQuad(this, P, U1, V1, U2, V2, InMaterial, Color);
}

// 0x0015b585
void FCanvasUtil::DrawCubeCross(FLOAT X, FLOAT Y, FLOAT Z, FLOAT XL, FLOAT YL, UMaterial* InMaterial, FColor Color)
{
    // face column and row on the cross, and the signs of the cube direction, for each vertex of two triangles a face
    static const struct
    {
        BYTE Col, Row;
        SBYTE DX, DY, DZ;
    } Cross[36] = {
        // left
        { 0, 1, -1, 1, -1 }, { 1, 1, -1, 1, 1 }, { 0, 2, -1, -1, -1 },
        { 0, 2, -1, -1, -1 }, { 1, 1, -1, 1, 1 }, { 1, 2, -1, -1, 1 },
        // top
        { 1, 0, -1, 1, -1 }, { 2, 0, 1, 1, -1 }, { 1, 1, -1, 1, 1 },
        { 1, 1, -1, 1, 1 }, { 2, 0, 1, 1, -1 }, { 2, 1, 1, 1, 1 },
        // front
        { 1, 1, -1, 1, 1 }, { 2, 1, 1, 1, 1 }, { 1, 2, -1, -1, 1 },
        { 1, 2, -1, -1, 1 }, { 2, 1, 1, 1, 1 }, { 2, 2, 1, -1, 1 },
        // bottom
        { 1, 2, -1, -1, 1 }, { 2, 2, 1, -1, 1 }, { 1, 3, -1, -1, -1 },
        { 1, 3, -1, -1, -1 }, { 2, 2, 1, -1, 1 }, { 2, 3, 1, -1, -1 },
        // right
        { 2, 1, 1, 1, 1 }, { 3, 1, 1, 1, -1 }, { 2, 2, 1, -1, 1 },
        { 2, 2, 1, -1, 1 }, { 3, 1, 1, 1, -1 }, { 3, 2, 1, -1, -1 },
        // back
        { 3, 1, 1, 1, -1 }, { 4, 1, -1, 1, -1 }, { 3, 2, 1, -1, -1 },
        { 3, 2, 1, -1, -1 }, { 4, 1, -1, 1, -1 }, { 4, 2, -1, -1, -1 },
    };
    BeginPrimitive(PT_TriangleList, InMaterial);
    // square faces, as big as fit four across and three down
    FLOAT Size = XL * 0.25f;
    const FLOAT Third = YL * (1.f / 3.f);
    if (!(Third > Size))
        Size = Third;
    // the xbox takes rsqrt with one newton step
    const FLOAT D = appInvSqrt(3.f);
    const FColor White(255, 255, 255, 255);
    for (INT i = 0; i < 36; i++)
    {
        FCanvasCubeVertex V;
        V.Position = FVector(Size * Cross[i].Col + X, Size * Cross[i].Row + Y, Z);
        V.Direction = FVector(D * Cross[i].DX, D * Cross[i].DY, D * Cross[i].DZ);
        memcpy(&V.Diffuse, &White, sizeof(V.Diffuse));
        CubeVertices.AddItem(V);
    }
    NumPrimitives += 12;
}

// 0x00155e44
INT FCanvasUtil::GetStride()
{
    return bCubemap ? sizeof(FCanvasCubeVertex) : sizeof(FCanvasVertex);
}

// 0x001563c6
INT FCanvasUtil::GetSize()
{
    if (bCubemap)
        return CubeVertices.Num() * sizeof(FCanvasCubeVertex);
    return Vertices.Num() * sizeof(FCanvasVertex);
}

// 0x00155e57
INT FCanvasUtil::GetComponents(FVertexComponent* Components)
{
    Components[0].Type = CT_Float3;
    Components[0].Function = FVF_Position;
    if (!bCubemap)
    {
        Components[1].Type = CT_Color;
        Components[1].Function = FVF_Diffuse;
        Components[2].Type = CT_Float2;
        Components[2].Function = FVF_TexCoord0;
    }
    else
    {
        Components[1].Type = CT_Float3;
        Components[1].Function = FVF_Normal;
        Components[2].Type = CT_Color;
        Components[2].Function = FVF_Diffuse;
    }
    return 3;
}

// 0x001563f2
void FCanvasUtil::GetStreamData(void* Dest)
{
    if (!bCubemap)
        memcpy(Dest, Vertices.GetData(), Vertices.Num() * sizeof(FCanvasVertex));
    else
        memcpy(Dest, CubeVertices.GetData(), CubeVertices.Num() * sizeof(FCanvasCubeVertex));
}

// 0x00156506. the render device frees what it made for the target.
FAuxRenderTarget::~FAuxRenderTarget()
{
    // the engine's render device, in both builds (pc engine 0x104c7630), not the first viewport's
    UClient* Client = UTexture::__Client;
    if (Client && Client->Engine && Client->Engine->GRenDev && CacheId)
        Client->Engine->GRenDev->FlushResource(CacheId);
}

// 0x00156445
void FCanvasUtil::GetRawStreamData(void** Dest, INT FirstVertex)
{
    *Dest = reinterpret_cast<BYTE*>(Vertices.GetData()) + FirstVertex * sizeof(FCanvasVertex);
}

// the blend of a one texel white texture that untextured lines draw with. each caller keeps its own set.
static UFinalBlend* WhiteBlend(FSolidColorTexture& Texture, UProxyBitmapMaterial*& Proxy, UFinalBlend*& Blend)
{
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
    }
    return Blend;
}

static void AddCanvasVertex(TArray<FCanvasVertex>& Vertices, FLOAT X, FLOAT Y, FLOAT Z, DWORD Diffuse, FLOAT U, FLOAT V)
{
    FCanvasVertex Vert;
    Vert.Position = FVector(X, Y, Z);
    Vert.Diffuse = Diffuse;
    Vert.U = U;
    Vert.V = V;
    Vertices.AddItem(Vert);
}

static DWORD DiffuseOf(FColor C)
{
    DWORD Diffuse;
    memcpy(&Diffuse, &C, sizeof(Diffuse));
    return Diffuse;
}

INT FLineVertexStream::GetComponents(FVertexComponent* Components)
{
    Components[0].Type = CT_Float3;
    Components[0].Function = FVF_Position;
    Components[1].Type = CT_Color;
    Components[1].Function = FVF_Diffuse;
    return 2;
}

void FLineVertexStream::GetStreamData(void* Dest)
{
    memcpy(Dest, Vertices.GetData(), Vertices.Num() * sizeof(FLineVertex));
}

FLineBatcher::FLineBatcher(FRenderInterface* InRI, UBOOL InZTest)
{
    RI = InRI;
    ZTest = InZTest;
    CacheId = MakeCacheId(RRT_VertexStream);
}

FLineBatcher::~FLineBatcher()
{
    Flush(0);
}

// 0x0015cc09. draws the lines untextured and unlit. PolyFlags is not used.
void FLineBatcher::Flush(DWORD PolyFlags)
{
    if (!Vertices.Num())
        return;
    const INT First = RI->SetDynamicStream(VS_FixedFunction, this);
    static FSolidColorTexture WhiteTexture(FColor(255, 255, 255, 255)); // 0x0049f8d4
    static UProxyBitmapMaterial* WhiteMaterial = NULL;                  // 0x0049f8d0
    static UFinalBlend* LineBlend = NULL;                               // 0x0049f8cc
    WhiteBlend(WhiteTexture, WhiteMaterial, LineBlend);
    LineBlend->ZTest = ZTest;
    RI->EnableLighting(0, 1, 0, NULL, 0, FSphere(FVector(0.f, 0.f, 0.f), 0.f), 0);
    RI->SetMaterial(LineBlend);
    RI->SetIndexBuffer(NULL, 0);
    RI->DrawPrimitive(PT_LineList, First, Vertices.Num() / 2, 0, Vertices.Num() - 1);
    Vertices.Empty(Vertices.Num());
}

// 0x00156f68
void FLineBatcher::DrawLine(const FVector& P1, const FVector& P2, FColor Color)
{
    const FColor C = RenderColor(Color);
    FLineVertex V;
    memcpy(&V.Color, &C, sizeof(V.Color));
    V.Position = P1;
    Vertices.AddItem(V);
    V.Position = P2;
    Vertices.AddItem(V);
}

// 0x00156ffc. the colour is converted for the renderer here and again by DrawLine.
void FLineBatcher::DrawBox(const FBox& Box, FColor Color)
{
    const FColor C = RenderColor(Color);
    const FVector B[2] = { Box.Min, Box.Max };
    for (INT i = 0; i < 2; i++)
    {
        for (INT j = 0; j < 2; j++)
        {
            DrawLine(FVector(B[i].X, B[j].Y, B[0].Z), FVector(B[i].X, B[j].Y, B[1].Z), C);
            DrawLine(FVector(B[0].X, B[i].Y, B[j].Z), FVector(B[1].X, B[i].Y, B[j].Z), C);
            DrawLine(FVector(B[j].X, B[0].Y, B[i].Z), FVector(B[j].X, B[1].Y, B[i].Z), C);
        }
    }
}

// 0x0015592c. about how many pixels across a 640 wide screen one world unit at P covers.
static FLOAT ProjectedScale(FRenderInterface* RI, const FVector& P)
{
    const FMatrix M = RI->GetTransform(TT_WorldToCamera) * RI->GetTransform(TT_CameraToScreen);
    const FLOAT W = ((M.M[2][3] * P.Z + M.M[1][3] * P.Y) + M.M[0][3] * P.X) + M.M[3][3];
    // the xbox takes each square root as x * rsqrt(x) with one newton step
    const FLOAT XScale = appSqrt((M.M[0][1] * M.M[0][1] + M.M[0][2] * M.M[0][2]) + M.M[0][0] * M.M[0][0]);
    const FLOAT YScale = appSqrt((M.M[1][1] * M.M[1][1] + M.M[1][2] * M.M[1][2]) + M.M[1][0] * M.M[1][0]);
    return (YScale + XScale) * 0.5f / W * 640.f;
}

// 0x00157124. a negative NumSides picks 6 to 64 sides from the circle's size on screen.
void FLineBatcher::DrawCircle(const FVector& Base, const FVector& Normal, FColor Color, FLOAT Radius, INT NumSides)
{
    FVector X(0.f - Normal.Y, Normal.X, 0.f);
    if (X.X == 0.f && X.Y == 0.f)
        X = FVector(0.f, 0.f - Normal.Z, Normal.Y);
    // the xbox normalises with rsqrt and one newton step
    const FLOAT XSizeSquared = (X.Z * X.Z + X.Y * X.Y) + X.X * X.X;
    if (XSizeSquared != 0.f)
        X = X * appInvSqrt(XSizeSquared);
    FVector Y = Normal ^ X;
    const FLOAT YSizeSquared = (Y.Z * Y.Z + Y.Y * Y.Y) + Y.X * Y.X;
    if (YSizeSquared != 0.f)
        Y = Y * appInvSqrt(YSizeSquared);
    const FColor C = RenderColor(Color);
    if (NumSides < 0)
        NumSides = Clamp(appRound(ProjectedScale(RI, Base) * Radius * 0.628f), 6, 64);
    const FLOAT AngleStep = 6.2831855f / static_cast<FLOAT>(NumSides);
    FVector Last(Base.X + X.X * Radius, Base.Y + X.Y * Radius, Base.Z + X.Z * Radius);
    for (INT i = 1; i <= NumSides; i++)
    {
        // x87 sin and cos of the angle in extended precision
        const FLOAT S = static_cast<FLOAT>(sin(static_cast<double>(i) * AngleStep));
        const FLOAT Co = static_cast<FLOAT>(cos(static_cast<double>(i) * AngleStep));
        const FVector P(Base.X + (Co * X.X + S * Y.X) * Radius, Base.Y + (X.Y * Co + Y.Y * S) * Radius,
            Base.Z + (X.Z * Co + Y.Z * S) * Radius);
        DrawLine(Last, P, C);
        Last = P;
    }
}

// 0x0015749f. a circle facing the camera.
void FLineBatcher::DrawSphere(const FVector& Base, FColor Color, FLOAT Radius, INT NumSides)
{
    const FMatrix M = RI->GetTransform(TT_WorldToCamera) * RI->GetTransform(TT_CameraToScreen);
    const FLOAT X = M.M[0][0] * Base.X + M.M[2][0] * Base.Z + M.M[1][0] * Base.Y + M.M[3][0];
    const FLOAT Y = M.M[0][1] * Base.X + M.M[2][1] * Base.Z + M.M[1][1] * Base.Y + M.M[3][1];
    const FLOAT W = M.M[0][3] * Base.X + M.M[2][3] * Base.Z + M.M[1][3] * Base.Y + M.M[3][3];
    // how the screen position changes along each world axis
    const FVector DX(M.M[0][0] * W - M.M[0][3] * X, M.M[1][0] * W - M.M[1][3] * X, M.M[2][0] * W - M.M[2][3] * X);
    const FVector DY(M.M[0][1] * W - M.M[0][3] * Y, M.M[1][1] * W - M.M[1][3] * Y, M.M[2][1] * W - M.M[2][3] * Y);
    DrawCircle(Base, DX ^ DY, Color, Radius, NumSides);
}

// 0x001579ef. Base is the tip and the rim is Height along Dir; four lines join the tip to the rim.
void FLineBatcher::DrawCone(const FVector& Base, const FVector& Dir, FColor Color, FLOAT Radius, FLOAT Height, INT NumSides)
{
    if (Radius == 0.f || Height == 0.f)
        return;
    // the xbox normalises with rsqrt and one newton step
    FVector D = Dir;
    FLOAT SizeSquared = (D.Z * D.Z + D.Y * D.Y) + D.X * D.X;
    if (SizeSquared != 0.f)
        D = D * appInvSqrt(SizeSquared);
    DrawCircle(FVector(Base.X + D.X * Height, Base.Y + D.Y * Height, Base.Z + D.Z * Height), D, Color, Radius, NumSides);
    const FColor C = RenderColor(Color);
    FVector X(0.f - D.Y, D.X, 0.f);
    if (X.X == 0.f && D.X == 0.f)
        X = FVector(0.f, 0.f - D.Z, D.Y);
    SizeSquared = (X.Z * X.Z + X.Y * X.Y) + X.X * X.X;
    if (SizeSquared != 0.f)
        X = X * appInvSqrt(SizeSquared);
    X = X * Radius;
    FVector Y = D ^ X;
    SizeSquared = (Y.Z * Y.Z + Y.Y * Y.Y) + Y.X * Y.X;
    if (SizeSquared != 0.f)
        Y = Y * appInvSqrt(SizeSquared);
    Y = Y * Radius;
    SizeSquared = (D.Z * D.Z + D.Y * D.Y) + D.X * D.X;
    if (SizeSquared != 0.f)
        D = D * appInvSqrt(SizeSquared);
    D = D * Height;
    FVector Last(Base.X + X.X, Base.Y + X.Y, Base.Z + X.Z);
    for (INT i = 0; i < 32; i++)
    {
        // x87 sin and cos in extended precision
        const double Angle = static_cast<double>(i + 1) * 0.19634955f;
        const double S = sin(Angle);
        const FLOAT Co = static_cast<FLOAT>(cos(Angle));
        const FVector P((Base.X + Co * X.X) + static_cast<FLOAT>(Y.X * S), (Base.Y + X.Y * Co) + static_cast<FLOAT>(Y.Y * S),
            (Base.Z + X.Z * Co) + static_cast<FLOAT>(Y.Z * S));
        if (i == 0 || i == 8 || i == 16 || i == 24)
            DrawLine(Base, FVector(Last.X + D.X, Last.Y + D.Y, Last.Z + D.Z), C);
        Last = P;
    }
}

// 0x00157f30. 48 units long with a 16 unit head, both times the draw scale.
void FLineBatcher::DrawDirectionalArrow(const FVector& InLocation, const FRotator& InRotation, FColor InColor, FLOAT InDrawScale)
{
    const FColor C = RenderColor(InColor);
    const FCoords Coords = GMath.UnitCoords / InRotation;
    const FLOAT HeadSize = InDrawScale * 16.f;
    const FLOAT Length = InDrawScale * 48.f;
    const FVector Tip = InLocation + Coords.XAxis * Length;
    DrawLine(Tip, InLocation, C);
    const FVector Back = InLocation + Coords.XAxis * HeadSize;
    DrawLine(Tip, Back + Coords.YAxis * HeadSize, C);
    DrawLine(Tip, Back - Coords.YAxis * HeadSize, C);
    DrawLine(Tip, Back + Coords.ZAxis * HeadSize, C);
    DrawLine(Tip, Back - Coords.ZAxis * HeadSize, C);
}

// 0x00158e91
void FCanvasUtil::DrawTile_TriHack(FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, FLOAT U1, FLOAT V1, FLOAT U2, FLOAT V2, FLOAT Z,
    UMaterial* InMaterial, FColor Color)
{
    const DWORD Diffuse = DiffuseOf(RenderColor(Color));
    BeginPrimitive(PT_TriangleList, InMaterial);
    INT USize = 1, VSize = 1;
    if (InMaterial)
    {
        USize = InMaterial->MaterialUSize();
        VSize = InMaterial->MaterialVSize();
    }
    const FLOAT InvU = 1.f / static_cast<FLOAT>(USize);
    const FLOAT InvV = 1.f / static_cast<FLOAT>(VSize);
    AddCanvasVertex(Vertices, X1, Y1, Z, Diffuse, InvU * U1, InvV * V1);
    AddCanvasVertex(Vertices, X2, Y1, Z, Diffuse, InvU * U2, InvV * V1);
    AddCanvasVertex(Vertices, X2, Y2, Z, Diffuse, InvU * U2, InvV * V2);
    NumPrimitives++;
}

// a font character's index, with an ampersand taking the next character underlined
static INT StringCharIndex(UFont* Font, const TCHAR* Text, INT i, UBOOL bUnderline, UBOOL& bNextUnderline, UBOOL& bEnd)
{
    bNextUnderline = 0;
    bEnd = 0;
    INT Index = Font->RemapChar(Text[i]);
    if (bUnderline)
        Index = Font->RemapChar('_');
    Index &= 0xff;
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
            bNextUnderline = 1;
            Index = Font->RemapChar(Next) & 0xff;
        }
    }
    return Index;
}

// 0x0015a471. returns where the text ended across, from X. with bCenter the text is centred on (X, Y). the colour is
// converted for the renderer here and again by DrawTile.
static INT DrawCanvasString(FCanvasUtil* Util, INT X, INT Y, const TCHAR* Text, UFont* Font, FColor Color, FLOAT ScaleX, FLOAT ScaleY,
    bool bCenter)
{
    INT XOffset = 0;
    INT YOffset = 0;
    UBOOL bUnderline = 0;
    if (bCenter)
    {
        INT Width = 0, Height = 0;
        for (INT i = 0; Text[i]; i++)
        {
            UBOOL bNextUnderline, bEnd;
            const INT Index = StringCharIndex(Font, Text, i, bUnderline, bNextUnderline, bEnd);
            if (bEnd)
                break;
            if (Index >= Font->Characters.Num())
                continue;
            const FFontCharacter& Char = Font->Characters[Index];
            if (Char.TextureIndex >= Font->Textures.Num() || !Font->Textures[Char.TextureIndex])
                continue;
            INT W = static_cast<INT>(static_cast<FLOAT>(Char.USize) * ScaleX);
            const INT H = static_cast<INT>(static_cast<FLOAT>(Char.VSize) * ScaleY);
            if (bUnderline && W >= 0)
                W = 0;
            Width += W;
            bUnderline = bNextUnderline;
            if (Height < H)
                Height = H;
        }
        XOffset = Width / -2;
        YOffset = Height / -2;
    }
    const FColor C = RenderColor(Color);
    bUnderline = 0;
    INT UnderlineWidth = 0;
    for (INT i = 0; Text[i]; i++)
    {
        UBOOL bNextUnderline, bEnd;
        const INT Index = StringCharIndex(Font, Text, i, bUnderline, bNextUnderline, bEnd);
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
        const INT Scaled = static_cast<INT>(static_cast<FLOAT>(Char.USize) * ScaleX);
        INT W = (bUnderline && Scaled >= UnderlineWidth) ? UnderlineWidth : Scaled;
        Util->DrawTile(static_cast<FLOAT>(X + XOffset), static_cast<FLOAT>(YOffset + Y), static_cast<FLOAT>(X + XOffset + W),
            static_cast<FLOAT>(static_cast<INT>(static_cast<FLOAT>(Char.VSize) * ScaleY) + YOffset + Y), static_cast<FLOAT>(Char.StartU),
            static_cast<FLOAT>(Char.StartV), static_cast<FLOAT>(W) / ScaleX + static_cast<FLOAT>(Char.StartU),
            static_cast<FLOAT>(Char.VSize + Char.StartV), 0.f, Tex, C);
        if (bUnderline)
            W = UnderlineWidth;
        bUnderline = bNextUnderline;
        if (bNextUnderline)
            UnderlineWidth = Scaled;
        else
            XOffset += W;
    }
    return XOffset;
}

INT FCanvasUtil::DrawString(INT X, INT Y, const TCHAR* Text, UFont* Font, FColor Color, FLOAT ScaleX, FLOAT ScaleY, bool bCenter)
{
    // port: the string moves as one piece when the 2D is re-anchored
    INT Result = 0;
    PortGroup([&] { Result = DrawCanvasString(this, X, Y, Text, Font, Color, ScaleX, ScaleY, bCenter); });
    return Result;
}

// 0x0015ce6d. an untextured line in canvas pixels.
void FCanvasUtil::DrawLine(FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, FColor Color)
{
    const DWORD Diffuse = DiffuseOf(RenderColor(Color));
    static FSolidColorTexture WhiteTexture(FColor(255, 255, 255, 255)); // 0x0049f8f4
    static UProxyBitmapMaterial* WhiteMaterial = NULL;                  // 0x0049f8f0
    static UFinalBlend* LineBlend = NULL;                               // 0x0049f8ec
    BeginPrimitive(PT_LineList, WhiteBlend(WhiteTexture, WhiteMaterial, LineBlend));
    AddCanvasVertex(Vertices, X1, Y1, 0.f, Diffuse, 0.f, 0.f);
    AddCanvasVertex(Vertices, X2, Y2, 0.f, Diffuse, 0.f, 0.f);
    NumPrimitives++;
}

// 0x0015d025. the outline of a rectangle.
void FCanvasUtil::DrawPoint(FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, FLOAT Z, FColor Color)
{
    const DWORD Diffuse = DiffuseOf(RenderColor(Color));
    static FSolidColorTexture WhiteTexture(FColor(255, 255, 255, 255)); // 0x0049f914
    static UProxyBitmapMaterial* WhiteMaterial = NULL;                  // 0x0049f910
    static UFinalBlend* PointBlend = NULL;                              // 0x0049f90c
    BeginPrimitive(PT_LineList, WhiteBlend(WhiteTexture, WhiteMaterial, PointBlend));
    AddCanvasVertex(Vertices, X1, Y1, Z, Diffuse, 0.f, 0.f);
    AddCanvasVertex(Vertices, X2, Y1, Z, Diffuse, 0.f, 0.f);
    AddCanvasVertex(Vertices, X2, Y1, Z, Diffuse, 0.f, 0.f);
    AddCanvasVertex(Vertices, X2, Y2, Z, Diffuse, 0.f, 0.f);
    AddCanvasVertex(Vertices, X2, Y2, Z, Diffuse, 0.f, 0.f);
    AddCanvasVertex(Vertices, X1, Y2, Z, Diffuse, 0.f, 0.f);
    AddCanvasVertex(Vertices, X1, Y2, Z, Diffuse, 0.f, 0.f);
    AddCanvasVertex(Vertices, X1, Y1, Z, Diffuse, 0.f, 0.f);
    NumPrimitives += 4;
}

// two triangles for an icon, in the icon colour as it is
static void AddIconQuad(FCanvasUtil* Util, const FVector* P, FLOAT U1, FLOAT V1, FLOAT U2, FLOAT V2)
{
    const DWORD Diffuse = DiffuseOf(Util->IconColor);
    AddCanvasVertex(Util->Vertices, P[0].X, P[0].Y, P[0].Z, Diffuse, U1, V1);
    AddCanvasVertex(Util->Vertices, P[1].X, P[1].Y, P[1].Z, Diffuse, U2, V1);
    AddCanvasVertex(Util->Vertices, P[2].X, P[2].Y, P[2].Z, Diffuse, U2, V2);
    AddCanvasVertex(Util->Vertices, P[0].X, P[0].Y, P[0].Z, Diffuse, U1, V1);
    AddCanvasVertex(Util->Vertices, P[2].X, P[2].Y, P[2].Z, Diffuse, U2, V2);
    AddCanvasVertex(Util->Vertices, P[3].X, P[3].Y, P[3].Z, Diffuse, U1, V2);
    Util->NumPrimitives += 2;
}

static FLOAT IconUSize(UMaterial* M)
{
    return static_cast<FLOAT>(M ? M->MaterialUSize() : 1);
}

static FLOAT IconVSize(UMaterial* M)
{
    return static_cast<FLOAT>(M ? M->MaterialVSize() : 1);
}

// 0x0015a75e
void FCanvasUtil::DrawIcon(UMaterial* InMaterial, FLOAT X, FLOAT Y, FLOAT XL, FLOAT YL, FLOAT U1, FLOAT V1, FLOAT U2, FLOAT V2)
{
    BeginPrimitive(PT_TriangleList, InMaterial);
    if (XL == 0.f)
        XL = IconUSize(InMaterial);
    if (YL == 0.f)
        YL = IconVSize(InMaterial);
    const FLOAT X1 = InvIconCanvasWidth * X;
    const FLOAT X2 = InvIconCanvasWidth * XL + X1;
    const FLOAT Y1 = InvIconCanvasHeight * Y;
    const FLOAT Y2 = InvIconCanvasHeight * YL + Y1;
    const FVector P[4] = { FVector(X1, Y1, IconZ), FVector(X2, Y1, IconZ), FVector(X2, Y2, IconZ), FVector(X1, Y2, IconZ) };
    AddIconQuad(this, P, U1, V1, U2, V2);
}

// 0x0015aa33. centred on (X, Y).
void FCanvasUtil::DrawIconCenter(UMaterial* InMaterial, FLOAT X, FLOAT Y, FLOAT XL, FLOAT YL, FLOAT U1, FLOAT V1, FLOAT U2, FLOAT V2)
{
    BeginPrimitive(PT_TriangleList, InMaterial);
    if (XL == 0.f)
        XL = IconUSize(InMaterial);
    if (YL == 0.f)
        YL = IconVSize(InMaterial);
    const FLOAT X1 = (X - XL * 0.5f) * InvIconCanvasWidth;
    const FLOAT X2 = XL * InvIconCanvasWidth + X1;
    const FLOAT Y1 = (Y - YL * 0.5f) * InvIconCanvasHeight;
    const FLOAT Y2 = InvIconCanvasHeight * YL + Y1;
    const FVector P[4] = { FVector(X1, Y1, IconZ), FVector(X2, Y1, IconZ), FVector(X2, Y2, IconZ), FVector(X1, Y2, IconZ) };
    AddIconQuad(this, P, U1, V1, U2, V2);
}

// 0x0015ad2a. centred on (X, Y), scaled about its centre, then turned in the screen plane.
void FCanvasUtil::DrawRotatedIcon(FLOAT Angle, UMaterial* InMaterial, FLOAT X, FLOAT Y, FLOAT XL, FLOAT YL, FLOAT U1, FLOAT V1, FLOAT U2,
    FLOAT V2, FLOAT ScaleX, FLOAT ScaleY)
{
    BeginPrimitive(PT_TriangleList, InMaterial);
    if (XL == 0.f)
        XL = IconUSize(InMaterial);
    if (YL == 0.f)
        YL = IconVSize(InMaterial);
    FLOAT X1 = InvIconCanvasWidth * X;
    FLOAT Y1 = InvIconCanvasHeight * Y;
    FLOAT Y2 = InvIconCanvasHeight * YL + Y1;
    FLOAT X2 = InvIconCanvasWidth * XL + X1;
    const FLOAT HalfY = (Y2 - Y1) * 0.5f;
    const FLOAT HalfX = (X2 - X1) * 0.5f;
    Y1 -= HalfY;
    Y2 -= HalfY;
    X1 -= HalfX;
    X2 -= HalfX;
    const FLOAT CenterY = (Y2 + Y1) * 0.5f;
    const FLOAT CenterX = (X2 + X1) * 0.5f;
    if (ScaleX != 1.f)
    {
        X1 = (X1 - CenterX) * ScaleX + CenterX;
        X2 = (X2 - CenterX) * ScaleX + CenterX;
    }
    if (ScaleY != 1.f)
    {
        Y1 = (Y1 - CenterY) * ScaleY + CenterY;
        Y2 = (Y2 - CenterY) * ScaleY + CenterY;
    }
    FVector P[4] = { FVector(X1, Y1, IconZ), FVector(X2, Y1, IconZ), FVector(X2, Y2, IconZ), FVector(X1, Y2, IconZ) };
    if (Angle != 0.f)
    {
        const FVector Axis(0.f, 0.f, 1.f);
        const FVector Center(CenterX, CenterY, 0.f);
        for (INT i = 0; i < 4; i++)
            P[i] = RotateAboutAxis(FVector(P[i].X - CenterX, P[i].Y - CenterY, IconZ), Axis, static_cast<INT>(Angle)) + Center;
    }
    AddIconQuad(this, P, U1, V1, U2, V2);
}

// 0x001568be. corners 0 to 3 are one end and 4 to 7 the other.
void FFrustumLineStream::SetCorners(const FVector* Corners)
{
    static const BYTE Lines[48] = {
        0, 1, 0, 4, 1, 4, 4, 5, 1, 2, 1, 5, 2, 5, 5, 6, 2, 3, 2, 6, 3, 6, 6, 7, 3, 0, 3, 7, 0, 7, 7, 4,
        0, 6, 1, 7, 2, 4, 3, 5, 0, 2, 1, 3, 4, 6, 5, 7,
    };
    NumVertices = 0;
    for (INT i = 0; i < 48; i++)
    {
        Vertices[NumVertices].Position = Corners[Lines[i]];
        Vertices[NumVertices].Color = 0xff0000ff;
        NumVertices++;
    }
}

// 0x0015b527
void FFrustumLineStream::Draw(const FVector* Corners)
{
    SetCorners(Corners);
    const INT First = RI->SetDynamicStream(VS_FixedFunction, this);
    RI->DrawPrimitive(PT_LineList, First, 24, 0, 47);
}
