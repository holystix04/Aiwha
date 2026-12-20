#pragma once

#include "UnRenDev.h"

class UMaterial;
class UFont;

// at 0x0045a778 on the xbox. set when the renderer wants colours with red and blue swapped.
extern UBOOL GSwapRedBlue;

// 0x000a0cf6. a colour in the order the renderer reads it.
inline FColor RenderColor(FColor C)
{
    if (GSwapRedBlue)
        return FColor(C.R, C.G, C.B, C.A);
    return C;
}

// a vertex in canvas space
struct FCanvasVertex
{
    FVector Position;
    DWORD   Diffuse;
    FLOAT   U, V;
};

// a canvas vertex whose texture coordinates are a cubemap direction
struct FCanvasCubeVertex
{
    FVector Position;
    FVector Direction;
    DWORD   Diffuse;
};

// batches primitives in canvas space, pixel coordinates from 0 to the viewport size, and draws them through a
// render interface. 200 bytes on the xbox.
class FCanvasUtil : public FVertexStream
{
public:
    EPrimitiveType    PrimitiveType;
    UMaterial*        Material;
    INT               NumPrimitives;
    FRenderInterface* RI;
    FMatrix           ScreenToCanvas;
    FMatrix           CanvasToScreen;
    TArray<FCanvasVertex>     Vertices;
    TArray<FCanvasCubeVertex> CubeVertices;
    BYTE              bCubemap;
    // one over the canvas size icons are laid out for
    FLOAT             InvIconCanvasWidth;
    FLOAT             InvIconCanvasHeight;
    // depth and colour of icons
    FLOAT             IconZ;
    FColor            IconColor;
    UBOOL             bCurvedSurface;

    // 0x0015ce19
    FCanvasUtil(FLOAT Width, FLOAT Height, FRenderInterface* InRI);
    // 0x0015cd83
    FCanvasUtil(FBaseTexture* RenderTarget, FRenderInterface* InRI);
    // 0x0015b559
    ~FCanvasUtil() override;

    void SetupCanvas(FLOAT Width, FLOAT Height, FRenderInterface* InRI);
    void SetupCanvas(FBaseTexture* RenderTarget, FRenderInterface* InRI);

    void Flush();
    void BeginPrimitive(EPrimitiveType InType, UMaterial* InMaterial);
    void DrawTile(FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, FLOAT U1, FLOAT V1, FLOAT U2, FLOAT V2, FLOAT Z, UMaterial* InMaterial,
        FColor Color);
    // both rotated tiles are centred on (X1, Y1). angles are in unreal units.
    void DrawRotatedTile(FLOAT Angle, FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, FLOAT U1, FLOAT V1, FLOAT U2, FLOAT V2, FLOAT Z,
        UMaterial* InMaterial, FColor Color);
    void DrawRotatedTile(FLOAT RotZ, FLOAT RotX, FLOAT RotY, FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, FLOAT U1, FLOAT V1, FLOAT U2,
        FLOAT V2, FLOAT Z, UMaterial* InMaterial, FColor Color);
    // the six faces of a cubemap unfolded as a cross, four faces wide and three high. Color is not used.
    void DrawCubeCross(FLOAT X, FLOAT Y, FLOAT Z, FLOAT XL, FLOAT YL, UMaterial* InMaterial, FColor Color);
    // one triangle, the top right half of the tile
    void DrawTile_TriHack(FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, FLOAT U1, FLOAT V1, FLOAT U2, FLOAT V2, FLOAT Z, UMaterial* InMaterial,
        FColor Color);
    INT DrawString(INT X, INT Y, const TCHAR* Text, UFont* Font, FColor Color, FLOAT ScaleX = 1.f, FLOAT ScaleY = 1.f, bool bCenter = 0);
    void DrawLine(FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, FColor Color);
    void DrawPoint(FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, FLOAT Z, FColor Color);
    // icons are placed on the icon canvas and take texture coordinates as fractions. a zero size takes the material's.
    void DrawIcon(UMaterial* InMaterial, FLOAT X, FLOAT Y, FLOAT XL, FLOAT YL, FLOAT U1, FLOAT V1, FLOAT U2, FLOAT V2);
    void DrawIconCenter(UMaterial* InMaterial, FLOAT X, FLOAT Y, FLOAT XL, FLOAT YL, FLOAT U1, FLOAT V1, FLOAT U2, FLOAT V2);
    void DrawRotatedIcon(FLOAT Angle, UMaterial* InMaterial, FLOAT X, FLOAT Y, FLOAT XL, FLOAT YL, FLOAT U1, FLOAT V1, FLOAT U2, FLOAT V2,
        FLOAT ScaleX, FLOAT ScaleY);

    // 0x00155e93
    void SetIconCanvasScale(FLOAT Width, FLOAT Height)
    {
        InvIconCanvasWidth = 1.f / Width;
        InvIconCanvasHeight = 1.f / Height;
    }
    // 0x00155ebd
    void SetIconColor(const FColor& Color) { IconColor = Color; }

    static UBOOL CheckIfCubemap(UMaterial* InMaterial);

    // port: re-anchors 2D on screens wider than the xbox's. the canvas lays out in a 4:3 width. pieces that touch
    // (or in a menu, sit close on one text row) join into one block, and each block moves to the left edge, the centre or the right edge by where its middle
    // falls. a piece or block that spans the width stretches instead. in a stretched block the frame (pieces at the
    // edges or across the width) follows the stretch, wide frame pieces stretching and the rest moving with it, and
    // the other pieces that touch form sub-blocks that keep their shape. blocks come from the last presented frame's
    // pieces, since a piece is placed before the rest of the frame is drawn. only the UCanvas's util turns it on
    // (PortLayoutW > 0).
    struct FPortRect
    {
        FLOAT X1, Y1, X2, Y2;
        // menus draw on layer 1 and the rest on 0; pieces and blocks join and place only within their layer, so a
        // dialog over the hud does not pull the hud's pieces into its block
        INT Layer = 0;
    };
    INT PortLayer = 0;
    void PortSetLayer(INT Layer)
    {
        PortEndDraw();
        PortLayer = Layer;
    }
    FLOAT PortLayoutW = 0.f;
    FLOAT PortScreenW = 0.f;
    // first vertex and primitive count of the draw in progress
    INT   PortDrawStart = 0;
    INT   PortDrawPrims = 0;
    // while measuring, draws only widen the extent and are dropped. in a group, every draw takes one placement.
    UBOOL PortMeasuring = 0;
    UBOOL PortInGroup = 0;
    // while collecting, draws only keep their piece for the blocks and are dropped
    UBOOL PortCollecting = 0;
    FPortRect PortExtent = {0.f, 0.f, 0.f, 0.f};
    FLOAT PortGroupShift = 0.f;
    UBOOL PortGroupStretch = 0;
    // the pieces the blocks are built from (a collect's, or the presented frame's), and the blocks with their shifts
    TArray<FPortRect> PortPieces;
    TArray<FPortRect> PortBlocks;
    TArray<FLOAT> PortBlockShifts;
    TArray<UBOOL> PortBlockStretch;
    // whether a block is a sub-block of a stretched one
    TArray<UBOOL> PortBlockSub;
    // the pieces placed since the last present and where they went, to check against the frame's own blocks
    struct FPortPlaced
    {
        FPortRect Piece;
        FLOAT Shift;
        UBOOL bStretch;
        UBOOL bKeepShape;
    };
    TArray<FPortPlaced> PortPlaced;
    // a full screen picture drawn in a layer since the blocks were last built: the blocks over it keep their place on
    // the stretched picture (move their middle with the stretch) rather than going to an edge or the centre
    UBOOL PortBackdropSeen[2] = {0, 0};
    void PortNoteBackdrop(const FPortRect& Piece)
    {
        if (Piece.Layer >= 0 && Piece.Layer < 2 && Piece.X2 - Piece.X1 >= PortLayoutW * 0.9f && Piece.Y2 - Piece.Y1 >= PortLayoutW * 0.75f * 0.9f)
            PortBackdropSeen[Piece.Layer] = 1;
    }
    UBOOL PortSkipped = 0;

    // the size to lay out in, and on a new frame the blocks from the frame before
    void PortSetLayout(FLOAT LayoutW, FLOAT ScreenW);
    void PortBuildBlocks();
    void PortRecord(const FPortRect& Piece);
    FLOAT PortThirdsShift(FLOAT X1, FLOAT X2) const;
    UBOOL PortIsFrame(const FPortRect& Piece) const;
    // bKeepShape: a string or a box of pieces, which never stretches in a stretched block
    void PortPlace(const FPortRect& Piece, UBOOL bKeepShape, FLOAT& Shift, UBOOL& bStretch);
    void PortFind(const FPortRect& Piece, UBOOL bKeepShape, FLOAT& Shift, UBOOL& bStretch) const;
    void PortEndDraw();
    // a screen x back to the layout, for the pointer: through the last frame's block under it, else by thirds,
    // where the gaps the thirds leave between them clamp to their edges
    FLOAT PortScreenToLayoutX(FLOAT X, FLOAT Y) const;
    // at a present: whether to hide the frame, since most of its 2D sits elsewhere than its own blocks put it, as
    // on the first frame of a new screen. never two frames in a row.
    UBOOL PortTakeSkip();
    // runs Draw unseen and builds the blocks from what it draws, for a screen whose first frame must already be
    // placed right, like a loading menu drawn once while the engine does not tick
    template <typename F> void PortCollect(F&& Draw)
    {
        if (PortLayoutW <= 0.f)
            return;
        PortEndDraw();
        PortPieces.Empty();
        PortBackdropSeen[0] = PortBackdropSeen[1] = 0;
        PortCollecting = 1;
        Draw();
        PortEndDraw();
        PortCollecting = 0;
        PortBuildBlocks();
    }
    // runs Draw so that everything it draws moves as one piece
    template <typename F> void PortGroup(F&& Draw)
    {
        if (PortLayoutW <= 0.f || PortMeasuring || PortInGroup)
        {
            Draw();
            return;
        }
        PortEndDraw();
        PortMeasuring = 1;
        PortExtent = {1e30f, 1e30f, -1e30f, -1e30f, PortLayer};
        Draw();
        PortEndDraw();
        PortMeasuring = 0;
        if (PortExtent.X1 > PortExtent.X2)
            return;
        if (PortCollecting)
        {
            PortRecord(PortExtent);
            return;
        }
        PortPlace(PortExtent, 1, PortGroupShift, PortGroupStretch);
        PortInGroup = 1;
        Draw();
        PortEndDraw();
        PortInGroup = 0;
    }
    // the gap left of the 4:3 layout on a wide screen, in screen pixels
    FLOAT PortLayoutPad() const { return PortLayoutW > 0.f ? (PortScreenW - PortLayoutW) * 0.5f : 0.f; }
    // runs Draw at its own screen positions without re-anchoring, for 2D that marks a spot in the 3D view
    template <typename F> void PortOnScreen(F&& Draw)
    {
        const FLOAT LayoutW = PortLayoutW;
        if (LayoutW <= 0.f)
        {
            Draw();
            return;
        }
        if (PortCollecting || PortMeasuring)
            return;
        PortSetLayout(PortScreenW, PortScreenW);
        Draw();
        PortSetLayout(LayoutW, PortScreenW);
    }

    // FVertexStream interface
    INT GetStride() override;
    INT GetSize() override;
    INT GetComponents(FVertexComponent* Components) override;
    void GetStreamData(void* Dest) override;
    void GetRawStreamData(void** Dest, INT FirstVertex) override;
};

// a one texel texture of a single colour. xbox vtable 0x003dd1b8.
class FSolidColorTexture : public FTexture
{
public:
    FColor Color;

    // 0x00156802
    explicit FSolidColorTexture(FColor InColor)
    {
        Color = InColor;
        CacheId = MakeCacheId(RRT_Texture);
    }

    // FBaseTexture interface
    INT GetWidth() override { return 1; }
    INT GetHeight() override { return 1; }
    INT GetFirstMip() override { return 0; }
    INT GetNumMips() override { return 1; }
    // TEXF_RGBA8
    BYTE GetFormat() override { return 5; }
    BYTE GetUClamp() override { return 0; }
    BYTE GetVClamp() override { return 0; }

    // FTexture interface
    // 0x00155edb
    void* GetRawTextureData(INT MipIndex) override { return &Color; }
    // 0x00155ecc
    UBOOL GetTextureData(INT MipIndex, void* Dest, INT DestStride, BYTE DestFormat, UBOOL ColoredMips, UBOOL UnloadMip) override
    {
        *static_cast<FColor*>(Dest) = Color;
        return 1;
    }
    void UnloadRawTextureData(INT MipIndex) override {}
    UTexture* GetUTexture() override { return NULL; }
};

struct FLineVertex
{
    FVector Position;
    DWORD   Color;
};

// coloured vertices for lines. xbox vtable 0x003dd234.
class FLineVertexStream : public FVertexStream
{
public:
    TArray<FLineVertex> Vertices;

    // 0x00156eba
    FLineVertexStream()
    {
        CacheId = MakeCacheId(RRT_VertexStream);
        Revision = 0;
    }

    // FVertexStream interface
    INT GetStride() override { return sizeof(FLineVertex); }
    // 0x00097dc3
    INT GetSize() override { return Vertices.Num() * sizeof(FLineVertex); }
    // 0x0015687b
    INT GetComponents(FVertexComponent* Components) override;
    // 0x00156894
    void GetStreamData(void* Dest) override;
    // 0x00097dd0
    void GetRawStreamData(void** Dest, INT FirstVertex) override { *Dest = &Vertices[FirstVertex]; }
};

// batches world space lines and draws them as one line list. xbox vtable 0x003dd260.
class FLineBatcher : public FLineVertexStream
{
public:
    UBOOL             ZTest;
    FRenderInterface* RI;

    // 0x00156f12
    FLineBatcher(FRenderInterface* InRI, UBOOL InZTest = 1);
    // 0x0015d4f2
    ~FLineBatcher() override;

    void Flush(DWORD PolyFlags = 0);
    void DrawLine(const FVector& P1, const FVector& P2, FColor Color);
    void DrawBox(const FBox& Box, FColor Color);
    void DrawCircle(const FVector& Base, const FVector& Normal, FColor Color, FLOAT Radius, INT NumSides);
    void DrawSphere(const FVector& Base, FColor Color, FLOAT Radius, INT NumSides);
    void DrawCone(const FVector& Base, const FVector& Dir, FColor Color, FLOAT Radius, FLOAT Height, INT NumSides);
    void DrawDirectionalArrow(const FVector& InLocation, const FRotator& InRotation, FColor InColor, FLOAT InDrawScale = 1.f);
};

// the edges and diagonals of a projector frustum from its eight corners, as 24 lines (name invented). xbox vtable
// 0x003dd208.
class FFrustumLineStream : public FLineVertexStream
{
public:
    FRenderInterface* RI;
    INT               NumVertices;

    // 0x0015cbae
    explicit FFrustumLineStream(FRenderInterface* InRI)
    {
        CacheId = MakeCacheId(RRT_VertexStream);
        RI = InRI;
        Vertices.AddZeroed(48);
    }

    void SetCorners(const FVector* Corners);
    void Draw(const FVector* Corners);
};

// a texture made to be drawn into, as scripted textures are. xbox vtable 0x003dd148.
class FAuxRenderTarget : public FRenderTarget
{
public:
    BYTE Unknown10;  // 0x10
    BYTE Unknown11;  // 0x11
    INT  Width;      // 0x14
    INT  Height;     // 0x18
    INT  Format;     // 0x1c, an ETextureFormat

    // 0x00156493
    FAuxRenderTarget(INT InWidth, INT InHeight, INT InFormat, BYTE InUnknown10, BYTE InUnknown11)
        : Unknown10(InUnknown10), Unknown11(InUnknown11), Width(InWidth), Height(InHeight), Format(InFormat)
    {
        CacheId = MakeCacheId(RRT_Texture);
    }
    // 0x00156506
    ~FAuxRenderTarget() override;

    // FBaseTexture interface
    INT GetWidth() override { return Width; }
    INT GetHeight() override { return Height; }
    INT GetFirstMip() override { return 0; }
    INT GetNumMips() override { return 1; }
    BYTE GetFormat() override { return static_cast<BYTE>(Format); }
    // TC_Clamp
    BYTE GetUClamp() override { return 1; }
    BYTE GetVClamp() override { return 1; }
};

// 0x0011c89f
void RenderShadowBitmaps(UViewport* Viewport);
// 0x0011bc5f
void ResetShadowBitmaps();
