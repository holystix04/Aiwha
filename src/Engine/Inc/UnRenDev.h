#pragma once

#include "Core.h"
#include "UnMath.h"
#include "UnRenderResource.h"

class UMaterial;
class UHardwareShader;
class UTexture;
class FDynamicLight;
class FDynamicCubemap;
class FAuxRenderTarget;

enum ECullMode
{
    CM_CW,
    CM_CCW,
    CM_None,
};

// what the render device can do (from CT's UnRenDev.h)
struct FRenderCaps
{
    INT   MaxSimultaneousTerrainLayers;
    INT   PixelShaderVersion;
    UBOOL HardwareTL;
};

enum ETransformType
{
    TT_LocalToWorld,
    TT_WorldToCamera,
    TT_CameraToScreen,
};

// the xbox uses the D3D primitive numbers
enum EPrimitiveType
{
    PT_PointList     = 1,
    PT_LineList      = 2,
    PT_LineLoop      = 3,
    PT_LineStrip     = 4,
    PT_TriangleList  = 5,
    PT_TriangleStrip = 6,
    PT_TriangleFan   = 7,
    PT_QuadList      = 8,
    PT_QuadStrip     = 9,
    PT_Polygon       = 10,
};

enum EVertexShader
{
    VS_FixedFunction,
};

// flags for PushState
enum EPushFlags
{
    PUSH_Default = 0x8000000e,
};

// the renderer as engine code sees it. each port's graphics backend implements it. the slot order matches the
// xbox D3D render interface (vtable 0x004028a8); the slots after SetFillMode are xbox only.
class FRenderInterface
{
public:
    virtual void PushState(DWORD Flags = 0) = 0;
    virtual void PopState(DWORD Flags = 0) = 0;
    virtual UBOOL SetRenderTarget(FRenderTarget* RenderTarget, UBOOL bOwnDepthBuffer) = 0;
    virtual UBOOL SetCubeRenderTarget(FDynamicCubemap* Cubemap, INT Face, INT Unknown) { return 0; }
    virtual void SetViewport(INT X, INT Y, INT Width, INT Height) = 0;
    virtual void Clear(UBOOL UseColor = 1, FColor Color = FColor(), UBOOL UseDepth = 1, FLOAT Depth = 1.f, UBOOL UseStencil = 1,
        DWORD Stencil = 0) = 0;
    virtual void PushHit(const BYTE* Data, INT Count) {}
    virtual void PopHit(INT Count, UBOOL Force) {}
    virtual void SetCullMode(ECullMode CullMode) = 0;
    virtual void SetAmbientLight(FColor Color) = 0;
    virtual void EnableLighting(UBOOL UseDynamic, UBOOL UseStatic, UBOOL Modulate2X, FBaseTexture* Lightmap, UBOOL LightingOnly,
        const FSphere& LitSphere, INT Unknown) = 0;
    virtual void SetLight(INT LightIndex, FDynamicLight* Light, FLOAT Scale = 1.f) = 0;
    virtual void SetShaderLight(INT LightIndex, FDynamicLight* Light, FLOAT Scale = 1.f) {}
    virtual void SetNPatchTesselation(FLOAT Tesselation) {}
    virtual void SetDistanceFog(UBOOL Enable, FLOAT FogStart, FLOAT FogEnd, FColor Color) = 0;
    virtual UBOOL EnableFog(UBOOL Enable) { return 0; }
    virtual UBOOL IsFogEnabled() { return 0; }
    virtual void SetGlobalColor(FColor Color) = 0;
    virtual void SetTransform(ETransformType Type, const FMatrix& Matrix) = 0;
    virtual FMatrix GetTransform(ETransformType Type) const = 0;
    virtual void SetMaterial(UMaterial* Material, FString* ErrorString = NULL, UMaterial** ErrorMaterial = NULL, INT* NumPasses = NULL) = 0;
    virtual UBOOL SetHardwareShaderMaterial(UHardwareShader* Material, FString* ErrorString = NULL, UMaterial** ErrorMaterial = NULL) { return 0; }
    virtual UBOOL ShowAlpha(UMaterial* Material) { return 0; }
    virtual UBOOL IsShadowInterface() { return 0; }
    virtual void SetAntiAliasing(INT Level) {}
    virtual void CopyBackBufferToTarget(FAuxRenderTarget* Target) {}
    virtual void SetLODDiffuseFade(FLOAT Distance) {}
    virtual void SetLODSpecularFade(FLOAT Distance) {}
    virtual void SetStencilOp(INT Test, DWORD Ref, DWORD Mask, INT FailOp, INT ZFailOp, INT PassOp, DWORD WriteMask) = 0;
    virtual void EnableStencil(UBOOL Enable) = 0;
    virtual void EnableDepth(UBOOL Enable) = 0;
    virtual void SetPrecacheMode(INT PrecacheMode) = 0;
    virtual void SetZBias(INT ZBias) = 0;
    virtual INT SetVertexStreams(EVertexShader Shader, FVertexStream** Streams, INT NumStreams) = 0;
    virtual INT SetDynamicStream(EVertexShader Shader, FVertexStream* Stream) = 0;
    virtual INT SetIndexBuffer(FIndexBuffer* IndexBuffer, INT BaseIndex) = 0;
    virtual INT SetDynamicIndexBuffer(FIndexBuffer* IndexBuffer, INT BaseIndex) = 0;
    virtual void DrawPrimitive(EPrimitiveType PrimitiveType, INT FirstIndex, INT NumPrimitives, INT MinIndex = INDEX_NONE,
        INT MaxIndex = INDEX_NONE) = 0;
    virtual void PixoSetHint(DWORD Hint) {}
    virtual void PixoResetHint(DWORD Hint) {}
    virtual UTexture* PixoCreateTexture(FRenderTarget* RenderTarget, UBOOL CreateMips) { return NULL; }
    virtual UBOOL PixoIsVisible(FBox& Box) { return 1; }
    virtual UBOOL IsVertexBufferBusy(FVertexStream* Stream) { return 0; }
    virtual void SetFillMode(INT FillMode) {}
    // sets the vertex format of a stream whose vertices DrawPrimitiveUP passes by pointer
    virtual INT SetUserStream(EVertexShader Shader, FVertexStream* Stream) { return 0; }
    // reserves push buffer room for primitives written in place; returns the bytes reserved
    virtual INT BeginPushPrimitives(INT NumPrimitives, INT Stride, void** Data, EPrimitiveType PrimitiveType) { return 0; }
    virtual UBOOL EndPushPrimitives() { return 1; }
    // port: no longer called by the engine (#43), so a renderer need not draw it
    virtual UBOOL DrawPrimitiveUP(INT NumPrimitives, INT Stride, void* Data, EPrimitiveType PrimitiveType) { return 0; }
    // returns where the caller writes its push buffer words, or null when there is no room
    virtual DWORD* BeginPush(DWORD Size, UBOOL SetupMaterial, UBOOL ResetTexCoords) { return nullptr; }
    virtual void EndPush(DWORD* Push) {}
    virtual void SetupPushPasses(INT* Passes, UBOOL Unknown) {}
    virtual UBOOL CopyBackBufferTo(void* Surface) { return 0; }
    virtual void KickPushBuffer() {}
    virtual DWORD InsertFence() { return 0; }
    virtual UBOOL BeginOcclusionQuery() { return 1; }
    virtual UBOOL EndOcclusionQuery(DWORD QueryNum) { return 1; }
    virtual UBOOL GetOcclusionQueryResults(DWORD QueryNum, DWORD& Pixels) { return 1; }
    virtual UBOOL SetMaterialPasses(UMaterial* Material, DWORD* NumPasses) { return 0; }
    virtual DWORD StencilOpToD3D(INT Op) { return 0; }
    virtual DWORD CompareFunctionToD3D(INT Func) { return 0; }
};
