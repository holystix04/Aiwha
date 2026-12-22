// the port render device. the engine side of the backend, turning the game's draws into port::gfx calls.
#include "EngineClasses.h"
#include "UnRender.h"
#include "UnRenDev.h"
#include "UnEngineGlobals.h"
#include "UnCamera.h"
#include "PortGfx.h"
#include "PortApp.h"

#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "PortProfile.h"
#include "UnZlib.h"

using namespace port::gfx;

class UPortRenderDevice;
UViewport* LockedViewportOf(UPortRenderDevice* Device);
class FMovie;
FMovie* NewPortMovie(const FString& Filename, UBOOL bUseSound);

namespace {

// what a material comes to once it is flattened to one texture and one blend
struct FFlatMaterial
{
    FBaseTexture* Texture = nullptr;
    Blend BlendMode = Blend::Opaque;
    bool DepthWrite = true;
    bool DepthTest = true;
    bool TwoSided = false;
    bool bHasBlend = false;
    bool bIgnoreVertexColor = false;
    // pc (d3ddrv 0x100114e0, 0x10013360): the vertex colour is a texture stage of its own, set up only while lighting is
    // on. a material whose first stage reads a texture or a constant shows it alone in an unlit draw; one with no such
    // stage, a particle material and the driver's other paths show the vertex colour whatever the lighting
    bool bColorStage = false;
    bool bAlwaysVertexColor = false;
    bool bUnlit = false;          // a self illumination with no mask, drawn in place of the diffuse: no lighting, no lightmap
    INT OpacityMode = 0;          // a shader's Opacity: DrawState::OpacityMode
    float OpacityConstant = 1.f;
    // the ColorModifiers around the material, a constant stage after the lighting: 0 none, 1 before the detail texture,
    // 2 after everything (a shader). it reads the factor that SetGlobalColor writes
    INT Modifier = 0;
    float ModifierColor[4] = {1.f, 1.f, 1.f, 1.f};
    bool bModifierBlend = false;  // one of them has AlphaBlend
    bool bFinal = false;          // a FinalBlend outside, whose state counts in place of the material's own
    bool bInner = false;          // inside a shader or combiner, where the pc does not read a ColorModifier
    INT BaseCubeSource = 0;       // the base texture is a cube map read at these generated coordinates
    float AlphaRef = -1.f;
    INT ProjectorFB = -1;      // -1 when this is not a projector
    bool bFogToBlack = false;  // fades to black in fog whatever its blending
    INT ProjectorBase = 0;
    FBaseTexture* Gradient = nullptr;
    bool bStaticProjector = false;
    bool bProjected = false;
    bool bBackfaces = false;
    FMatrix ProjectorMatrix;
    FMatrix GradientMatrix;
    float Tint[4] = {1.f, 1.f, 1.f, 1.f};
    float UV[6] = {1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
    // the stream the base coordinates come from: a tex modifier's TexCoordSource below 8 picks it (0x0026d61c)
    BYTE UVSource = 0;
    BYTE UV2Source = 0; // the same for Texture2, which an xbox stage picks on its own
    FBaseTexture* Texture2 = nullptr;
    FBaseTexture* MaskTexture = nullptr;
    float UV2[6] = {1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
    float MaskUV[6] = {1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
    int CombineOp = -1;
    int AlphaOp = 0;
    bool InvertMask = false;
    float CombineScale = 1.f;
    INT CombineLight = 0;         // DrawState::CombineLight and the rest as there
    bool bCombineSwap = false;
    float Color1[4] = {1.f, 1.f, 1.f, 1.f};
    float Color2[4] = {1.f, 1.f, 1.f, 1.f};
    FBaseTexture* Outer = nullptr;
    float OuterUV[6] = {1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
    BYTE OuterSource = 0;
    INT SelfIllumination = 0;
    INT EmissiveOp = -1;
    FBaseTexture* Emissive = nullptr;
    FBaseTexture* Emissive2 = nullptr;
    FBaseTexture* EmissiveMask = nullptr;
    float EmissiveColor[4] = {1.f, 1.f, 1.f, 1.f};
    float EmissiveColor2[4] = {1.f, 1.f, 1.f, 1.f};
    float EmissiveUV[6] = {1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
    float EmissiveUV2[6] = {1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
    float EmissiveMaskUV[6] = {1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
    // the innermost env map's coordinate source (0 for none)
    INT EnvSource = 0;
    INT ParticleMode = 0;
    bool bUseGlobalColor = false;
    INT MaskSource = 0;
    float MaskConstant = 1.f;
    FBaseTexture* Detail = nullptr;
    float DetailUV[6] = {1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
    FBaseTexture* Opacity = nullptr;
    float OpacityUV[6] = {1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
    // a terrain layer: coordinates from the world position through TerrainMatrix, its weight map in MaskTexture
    bool bTerrain = false;
    INT TerrainWeight = 0;
    FMatrix TerrainMatrix;
    // the layers past the first that the same pass sums (RenderMethod 0 and 1), with their own weight maps for 0
    INT TerrainLayers = 0;
    FBaseTexture* TerrainTexture[2] = {nullptr, nullptr};
    FBaseTexture* TerrainMask[2] = {nullptr, nullptr};
    FMatrix TerrainMatrices[2];
    // 0x002718e2: a shader's diffuse env map, its coordinate source, and the matrix that aims it along the actor's light
    FBaseTexture* DiffuseEnv = nullptr;
    INT DiffuseEnvSource = 0;
    bool bDiffuseEnvMatrix = false;
    FMatrix DiffuseEnvMatrix;
    INT DiffuseEnvOp = 0;
    // the bump stage before it: offsets at BumpUV, the bump matrix diagonal, and the luminance scale and offset
    FBaseTexture* Bump = nullptr;
    float BumpUV[6] = {1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
    float BumpScale = 0.f;
    float LumaScale = 0.f, LumaOffset = 0.f;
    // its specular pass: the env map, how it is added, the luminance from the specular strengths, and the mask
    FBaseTexture* SpecEnv = nullptr;
    INT SpecEnvSource = 0;
    bool bSpecEnvMatrix = false;
    FMatrix SpecEnvMatrix;
    INT SpecOp = 0;
    float SpecBumpScale = 0.f;
    float SpecLumaScale = 0.f, SpecLumaOffset = 0.f;
    FBaseTexture* SpecMask = nullptr;
    float SpecMaskUV[6] = {1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
    bool bSpecMaskFromBase = false;
    bool bSpecMaskInvert = false;
    // a shader's or particle material's Wireframe, which the engine's wire views set: drawn in d3d's wireframe fill
    // mode
    bool bWireframe = false;
};

// the bitmap a combiner input comes to, under any modifiers (d3ddrv 0x10008040); null for a combiner or a constant
UBitmapMaterial* BitmapOf(UMaterial* Material)
{
    while (UModifier* Modifier = Cast<UModifier>(Material))
        Material = Modifier->Material;
    return Cast<UBitmapMaterial>(Material);
}

// 0x0025f022's d3d light for a slot: 0 none (a shader light), 1 point 1 / (a0 + a1 d + a2 d^2) within range,
// 2 directional scaled by 1.75, 3 the engine's own falloff (spot lights, not written)
// a d3d light: 1 point, 2 directional, 4 spot (cosines of half the inner and outer cone)
struct FLightFit { INT Type = 0; FLOAT A0 = 1.f, A1 = 0.f, A2 = 0.f, Range = 0.f, CosTheta = 1.f, CosPhi = 1.f; };

// level time for the texture modifiers of the material being flattened
FLOAT GFlattenTime = 0.f;
// the render interface's lod fades (xbox 0x9d94 and 0x9d98) for the material being flattened
FLOAT GFlattenDiffuseFade = 1.f;
FLOAT GFlattenSpecularFade = 1.f;

FLOAT CurrentLevelTime()
{
    UClient* Client = UTexture::__Client;
    if (!Client || !Client->Viewports.Num())
        return 0.f;
    UViewport* Viewport = Client->Viewports[0];
    return Viewport && Viewport->Actor && Viewport->Actor->Level ? Viewport->Actor->Level->TimeSeconds : 0.f;
}

// a modifier nearer the texture applies after the ones outside it
void ApplyUVMatrix(FFlatMaterial& Out, const FMatrix& M)
{
    float Result[6];
    for (INT Row = 0; Row < 3; Row++)
    {
        const float U = Out.UV[Row * 2];
        const float V = Out.UV[Row * 2 + 1];
        const float W = Row == 2 ? 1.f : 0.f;
        Result[Row * 2] = U * M.M[0][0] + V * M.M[1][0] + W * M.M[2][0];
        Result[Row * 2 + 1] = U * M.M[0][1] + V * M.M[1][1] + W * M.M[2][1];
    }
    memcpy(Out.UV, Result, sizeof(Out.UV));
}

// as 0x0026d37a
Blend FinalBlendMode(BYTE Mode, bool& DepthWrite)
{
    switch (Mode)
    {
    case 1: DepthWrite = false; return Blend::Modulate2X;
    case 2: DepthWrite = false; return Blend::Alpha;
    case 3: DepthWrite = false; return Blend::Premultiplied;
    case 4: DepthWrite = false; return Blend::Add;
    case 5: DepthWrite = false; return Blend::Darken;
    case 6: DepthWrite = false; return Blend::Screen;
    case 7: DepthWrite = false; return Blend::Invisible;
    case 8: DepthWrite = false; return Blend::AlphaAdd;
    default: return Blend::Opaque;
    }
}

void FlattenShaderEnv(UShader* Shader, FFlatMaterial& Out, const float OuterUV[6], INT Depth);

struct FInstallAimAssist
{
    FInstallAimAssist()
    {
        static FPortAimAssist Aim;
        if (port::AimAssist(Aim.ConeScale, Aim.Slowdown, Aim.PullRate, Aim.PullDegrees))
            GPortAimAssist = &Aim;
    }
} GInstallAimAssist;

// the index of the first class in Flatten's branch order that Class is or derives from, else -1; cached per class.
// a map change frees the classes of the packages it unloads, and another class can be made where one was: the cache
// hashes the address alone, never reading a class it holds, and an entry counts only while the class at that
// address has the object index and name it was made for
INT FlattenKind(UClass* Class)
{
    struct FKind
    {
        INT Index;
        FName Name;
        INT Kind;
    };
    static std::unordered_map<const UClass*, FKind> Cache;
    const auto Found = Cache.find(Class);
    if (Found != Cache.end() && Found->second.Index == Class->GetIndex() && Found->second.Name == Class->GetFName())
        return Found->second.Kind;
    UClass* const Order[] = {UProjectorMaterial::StaticClass(), UProjectorMultiMaterial::StaticClass(), UTerrainMaterial::StaticClass(),
        UFinalBlend::StaticClass(), UMaterialSwitch::StaticClass(), UModifier::StaticClass(), UShader::StaticClass(), UCombiner::StaticClass(),
        UParticleMaterial::StaticClass(), UConstantColor::StaticClass(), UFadeColor::StaticClass(), UHsHologram::StaticClass(),
        UHardwareShaderWrapper::StaticClass(), UHardwareShader::StaticClass(), UBitmapMaterial::StaticClass()};
    INT Kind = -1;
    for (INT i = 0; i < ARRAY_COUNT(Order) && Kind < 0; i++)
        if (Class->IsChildOf(Order[i]))
            Kind = i;
    Cache[Class] = {Class->GetIndex(), Class->GetFName(), Kind};
    return Kind;
}

// a ColorModifier around a material whose stages are not the shader's or the simple material's: its colour scales the
// material's, and a cube map there is not drawn
void FoldModifier(FFlatMaterial& Out)
{
    for (INT i = 0; i < 4 && Out.Modifier; i++)
        Out.Tint[i] *= Out.ModifierColor[i];
    Out.Modifier = 0;
    Out.BaseCubeSource = 0;
}

void Flatten(UMaterial* Material, FFlatMaterial& Out, INT Depth = 0)
{
    if (!Material || Depth > 16)
        return;
    // port: which branch below the material's class takes, found once per class in the same order as the casts
    const INT Kind = FlattenKind(Material->GetClass());
    // follows 0x00274399. the projected texture goes in Texture, and the base material in Texture2
    if (UProjectorMaterial* Projector = Kind == 0 ? static_cast<UProjectorMaterial*>(Material) : nullptr)
    {
        Flatten(Projector->Projected, Out, Depth + 1);
        FoldModifier(Out);
        Out.bAlwaysVertexColor = true;
        Out.Texture2 = nullptr;
        Out.CombineOp = -1;
        Out.ProjectorFB = Projector->FrameBufferBlending;
        Out.ProjectorBase = Projector->BaseMaterialBlending;
        Out.bStaticProjector = Projector->bStaticProjector != 0;
        Out.bProjected = Projector->bProjected != 0;
        Out.bBackfaces = Projector->bProjectOnBackfaces != 0;
        Out.ProjectorMatrix = Projector->Matrix;
        Out.GradientMatrix = Projector->GradientMatrix;
        if (Projector->bGradient && Projector->Gradient)
            Out.Gradient = Projector->Gradient->GetRenderInterface();
        // pc (d3ddrv 0x1000df70): the alpha of the surface under it fades it too: a masked or alpha texture's own, or
        // else a shader's opacity
        if (Projector->bStaticProjector || Projector->bProjectOnAlpha)
        {
            UTexture* BaseTexture = Cast<UTexture>(Projector->BaseMaterial);
            UShader* BaseShader = Cast<UShader>(Projector->BaseMaterial);
            UMaterial* Opacity = BaseTexture && (BaseTexture->bMasked || BaseTexture->bAlphaTexture) ? BaseTexture
                : BaseShader ? BaseShader->Opacity : nullptr;
            if (BitmapOf(Opacity))
            {
                FFlatMaterial Flat;
                Flatten(Opacity, Flat, Depth + 1);
                Out.OpacityMode = 1;
                Out.Opacity = Flat.Texture;
                memcpy(Out.OpacityUV, Flat.UV, sizeof(Out.OpacityUV));
            }
        }
        if (Projector->BaseMaterialBlending && Projector->BaseMaterial)
        {
            FFlatMaterial Base;
            Flatten(Projector->BaseMaterial, Base, Depth + 1);
            Out.Texture2 = Base.Texture;
            memcpy(Out.UV2, Base.UV, sizeof(Out.UV2));
        }
        Out.bHasBlend = true;
        Out.DepthWrite = false;
        Out.TwoSided = Projector->bTwoSided != 0;
        Out.AlphaRef = -1.f;
        Out.bIgnoreVertexColor = !Out.bStaticProjector;
        switch (Projector->FrameBufferBlending)
        {
        case 2: Out.BlendMode = Blend::Alpha; break;
        case 3: Out.BlendMode = Blend::Add; break;
        case 4: Out.BlendMode = Blend::Premultiplied; break;
        default: Out.BlendMode = Blend::Modulate2X; break;
        }
        return;
    }
    // the caller draws until the entries run out, so each set material consumes one. the xbox packs several per pass
    if (UProjectorMultiMaterial* Multi = Kind == 1 ? static_cast<UProjectorMultiMaterial*>(Material) : nullptr)
    {
        Out.bHasBlend = true;
        Out.DepthWrite = false;
        Out.AlphaRef = -1.f;
        if (Multi->RemainingEntries <= 0)
        {
            Out.BlendMode = Blend::Invisible;
            return;
        }
        const FProjectorRenderEntry& Entry = Multi->RenderEntries[Multi->RenderEntries.Num() - Multi->RemainingEntries];
        Multi->RemainingEntries--;
        Flatten(Entry.ProjectedTexture, Out, Depth + 1);
        FoldModifier(Out);
        Out.Texture2 = nullptr;
        Out.CombineOp = -1;
        Out.bHasBlend = true;
        Out.DepthWrite = false;
        Out.AlphaRef = -1.f;
        // as d3ddrv's SetProjectorMultiMaterial (0x1000c3d0): blending 4 modulates 2X there, with grey fog, as 1 does,
        // and an alpha blended entry fades to black in fog. a single ProjectorMaterial keeps both as above
        Out.ProjectorFB = Multi->FrameBufferBlending == 4 ? 1 : Multi->FrameBufferBlending;
        Out.bFogToBlack = Multi->FrameBufferBlending == 2;
        Out.bProjected = Entry.Matrix.M[0][2] != 0.f || Entry.Matrix.M[1][2] != 0.f || Entry.Matrix.M[2][2] != 0.f || Entry.Matrix.M[3][2] != 0.f;
        Out.bBackfaces = Entry.bProjectOnBackfaces != 0;
        Out.ProjectorMatrix = Entry.Matrix;
        Out.bIgnoreVertexColor = true;
        switch (Multi->FrameBufferBlending)
        {
        case 2: Out.BlendMode = Blend::Alpha; break;
        case 3: Out.BlendMode = Blend::Add; break;
        default: Out.BlendMode = Blend::Modulate2X; break;
        }
        return;
    }
    // as d3ddrv's SetTerrainMaterial (0x10013bc0): methods 0 and 1 sum up to three layers, each scaled by its weight,
    // in one pass that replaces on the first pass and adds after it. method 0 weighs each layer by its own map's
    // alpha, method 1 by the red, green and blue of the first layer's map (the engine's CombineLayerWeights). method 2
    // blends a transparent layer by its alpha map. as many layers as GetRenderCaps reports
    if (UTerrainMaterial* Terrain = Kind == 2 ? static_cast<UTerrainMaterial*>(Material) : nullptr)
    {
        if (!Terrain->Layers.Num())
            return;
        const FTerrainMaterialLayer& Layer = Terrain->Layers[0];
        Flatten(Layer.Texture, Out, Depth + 1);
        FoldModifier(Out);
        Out.bAlwaysVertexColor = true;
        Out.Texture2 = nullptr;
        Out.CombineOp = -1;
        Out.bTerrain = true;
        Out.TerrainMatrix = Layer.TextureMatrix;
        Out.MaskTexture = Layer.AlphaWeight ? Layer.AlphaWeight->GetRenderInterface() : nullptr;
        Out.OpacityMode = 0;
        // method 2's alpha is the map's, times the layer's own only for a texture flagged as having one
        UTexture* LayerTexture = Cast<UTexture>(Layer.Texture);
        Out.TerrainWeight = Terrain->RenderMethod == 2 ? (LayerTexture && LayerTexture->IsTransparent() ? 4 : 2) : Terrain->RenderMethod == 1 ? 3 : 1;
        if (Terrain->RenderMethod != 2)
        {
            for (INT l = 1; l < Terrain->Layers.Num() && l < 3; l++)
            {
                const FTerrainMaterialLayer& Next = Terrain->Layers[l];
                UBitmapMaterial* Bitmap = Cast<UBitmapMaterial>(Next.Texture);
                Out.TerrainTexture[l - 1] = Bitmap ? Bitmap->GetRenderInterface() : nullptr;
                Out.TerrainMask[l - 1] = Terrain->RenderMethod == 0 && Next.AlphaWeight ? Next.AlphaWeight->GetRenderInterface() : nullptr;
                Out.TerrainMatrices[l - 1] = Next.TextureMatrix;
                Out.TerrainLayers = l;
            }
        }
        Out.bHasBlend = true;
        Out.AlphaRef = -1.f;
        if (Terrain->FirstPass)
        {
            Out.BlendMode = Blend::Opaque;
            Out.DepthWrite = true;
        }
        else
        {
            Out.BlendMode = Terrain->RenderMethod == 2 ? Blend::Alpha : Blend::Add;
            Out.DepthWrite = false;
        }
        return;
    }
    if (UFinalBlend* Final = Kind == 3 ? static_cast<UFinalBlend*>(Material) : nullptr)
    {
        // pc (d3ddrv 0x1000a310): only the material's outermost blend counts
        if (Out.bInner)
            return Flatten(Final->Material, Out, Depth + 1);
        bool Write = Final->ZWrite != 0;
        const Blend Mode = FinalBlendMode(Final->FrameBufferBlending, Write);
        Out.BlendMode = Mode;
        Out.bHasBlend = true;
        Out.DepthWrite = Final->ZWrite != 0;
        Out.DepthTest = Final->ZTest != 0;
        Out.TwoSided = Final->TwoSided != 0;
        Out.bFinal = true;
        if (Final->AlphaTest)
            Out.AlphaRef = Final->AlphaRef / 255.f;
        Flatten(Final->Material, Out, Depth + 1);
        // an occlusion test draws depth tested with no colour
        if (!Final->ColorWriteEnable)
        {
            Out.BlendMode = Blend::Invisible;
            Out.DepthWrite = false;
            Out.bHasBlend = true;
        }
    }
    else if (UMaterialSwitch* Switch = Kind == 4 ? static_cast<UMaterialSwitch*>(Material) : nullptr)
    {
        if (Switch->Current >= 0 && Switch->Current < Switch->Materials.Num())
            Flatten(Switch->Materials[Switch->Current], Out, Depth + 1);
    }
    else if (UModifier* Modifier = Kind == 5 ? static_cast<UModifier*>(Material) : nullptr)
    {
        // the modifier walk collects the colour as a constant factor, blended by its alpha when asked
        if (UColorModifier* ColorModifier = Cast<UColorModifier>(Modifier))
        {
            // pc (d3ddrv 0x1000a310): the inputs of a shader or combiner keep their modifiers' coordinates alone
            if (!Out.bInner)
            {
                // of several, the innermost's colour and any one's flags
                Out.Modifier = 1;
                Out.ModifierColor[0] = ColorModifier->Color.R / 255.f;
                Out.ModifierColor[1] = ColorModifier->Color.G / 255.f;
                Out.ModifierColor[2] = ColorModifier->Color.B / 255.f;
                Out.ModifierColor[3] = ColorModifier->Color.A / 255.f;
                if (ColorModifier->RenderTwoSided)
                    Out.TwoSided = true;
                if (ColorModifier->AlphaBlend)
                    Out.bModifierBlend = true;
            }
        }
        UTexModifier* TexModifier = Cast<UTexModifier>(Modifier);
        if (UTexEnvMap* EnvMap = Cast<UTexEnvMap>(TexModifier))
        {
            // GetMatrix sets the coordinate source; walking outside in, the one nearest the texture wins
            EnvMap->GetMatrix(GFlattenTime);
            Out.EnvSource = EnvMap->TexCoordSource;
        }
        else if (TexModifier)
        {
            if (FMatrix* Matrix = TexModifier->GetMatrix(GFlattenTime))
                ApplyUVMatrix(Out, *Matrix);
            // as with env maps, the modifier nearest the texture wins
            if (TexModifier->TexCoordSource < 8)
                Out.UVSource = TexModifier->TexCoordSource;
        }
        Flatten(Modifier->Material, Out, Depth + 1);
    }
    else if (UShader* Shader = Kind == 6 ? static_cast<UShader*>(Material) : nullptr)
    {
        if (Out.Modifier)
            Out.Modifier = 2;
        Out.bInner = true;
        if (Shader->TwoSided && !Out.bFinal)
            Out.TwoSided = true;
        if (Shader->Wireframe)
            Out.bWireframe = true;
        if (!Out.bHasBlend)
        {
            switch (Shader->OutputBlending)
            {
            // as the end of 0x0027622c
            case 1: Out.AlphaRef = 127.f / 255.f; break;
            case 2: Out.BlendMode = Blend::Modulate2X; Out.DepthWrite = false; Out.bHasBlend = true; break;
            case 3: Out.BlendMode = Blend::Add; Out.DepthWrite = false; Out.bHasBlend = true; break;
            case 4: Out.BlendMode = Blend::Invisible; Out.DepthWrite = false; Out.bHasBlend = true; break;
            case 5: Out.BlendMode = Blend::Screen; Out.DepthWrite = false; Out.bHasBlend = true; break;
            case 6: Out.BlendMode = Blend::Darken; Out.DepthWrite = false; Out.bHasBlend = true; break;
            default:
                if (Shader->Opacity)
                {
                    Out.BlendMode = Blend::Alpha;
                    Out.DepthWrite = false;
                    Out.bHasBlend = true;
                }
                break;
            }
        }
        FFlatMaterial Emissive, EmissiveMask, OpacityFlat;
        memcpy(Emissive.UV, Out.UV, sizeof(Out.UV));
        memcpy(EmissiveMask.UV, Out.UV, sizeof(Out.UV));
        memcpy(OpacityFlat.UV, Out.UV, sizeof(Out.UV));
        float OuterUV[6];
        memcpy(OuterUV, Out.UV, sizeof(OuterUV));
        // pc (d3ddrv 0x100114e0): a self illumination with no mask is drawn in place of the diffuse, alpha and all
        Out.bUnlit = Shader->SelfIllumination && !Shader->SelfIlluminationMask;
        UMaterial* const Base = Out.bUnlit ? Shader->SelfIllumination : Shader->Diffuse;
        Flatten(Base, Out, Depth + 1);
        // a combiner there is lit whole, whatever its LightBothMaterials
        Out.CombineLight = 0;
        FlattenShaderEnv(Shader, Out, OuterUV, Depth);
        // an opacity other than the diffuse is a bitmap, a constant or the vertex colour, and replaces the alpha
        if (Shader->Opacity && Shader->Opacity != Base)
        {
            if (Cast<UVertexColor>(Shader->Opacity))
                Out.OpacityMode = 3;
            else if (UConstantMaterial* Constant = Cast<UConstantMaterial>(Shader->Opacity))
            {
                Out.OpacityMode = 2;
                Out.OpacityConstant = Constant->GetColor(GFlattenTime).A / 255.f;
            }
            else
            {
                Flatten(Shader->Opacity, OpacityFlat, Depth + 1);
                if (OpacityFlat.Texture)
                {
                    Out.OpacityMode = 1;
                    Out.Opacity = OpacityFlat.Texture;
                    memcpy(Out.OpacityUV, OpacityFlat.UV, sizeof(Out.OpacityUV));
                }
            }
        }
        // with a mask it goes over the lit colour by the mask's alpha. a bitmap takes two stages (one when it is its own
        // mask) and leaves its mask's alpha; a constant or a combiner takes a pass of its own, alpha blended, which the
        // detail and env stages then follow, and so does anything over an opacity, whose alpha scales it there
        if (Shader->SelfIllumination && !Out.bUnlit)
        {
            Flatten(Shader->SelfIllumination, Emissive, Depth + 1);
            Flatten(Shader->SelfIlluminationMask, EmissiveMask, Depth + 1);
            if (EmissiveMask.Texture)
            {
                if (!Shader->Opacity)
                    Out.SelfIllumination = BitmapOf(Shader->SelfIllumination) ? 1 : 2;
                else if (Out.BlendMode == Blend::Add && !Out.bFinal)
                {
                    Out.SelfIllumination = 4;
                    Out.BlendMode = Blend::Premultiplied;
                }
                else
                    Out.SelfIllumination = Out.BlendMode == Blend::Alpha ? 3 : 1;
                Out.EmissiveMask = EmissiveMask.Texture;
                memcpy(Out.EmissiveMaskUV, EmissiveMask.UV, sizeof(Out.EmissiveMaskUV));
                Out.Emissive = Emissive.Texture;
                memcpy(Out.EmissiveUV, Emissive.UV, sizeof(Out.EmissiveUV));
                Out.EmissiveOp = Emissive.CombineOp;
                memcpy(Out.EmissiveColor, Emissive.CombineOp >= 0 ? Emissive.Color1 : Emissive.Tint, sizeof(Out.EmissiveColor));
                Out.Emissive2 = Emissive.Texture2;
                memcpy(Out.EmissiveUV2, Emissive.UV2, sizeof(Out.EmissiveUV2));
                memcpy(Out.EmissiveColor2, Emissive.Color2, sizeof(Out.EmissiveColor2));
            }
        }
    }
    else if (UCombiner* Combiner = Kind == 7 ? static_cast<UCombiner*>(Material) : nullptr)
    {
        // pc (d3ddrv 0x1000a310). one input goes through the stages first and the other, a bitmap, is combined with it in
        // the next: Material1 then Material2, or the other way round when Material2 is no bitmap or is the inverted mask
        const bool bRoot = !Out.bInner;
        Out.bInner = true;
        const bool bBitmap1 = BitmapOf(Combiner->Material1) != nullptr, bBitmap2 = BitmapOf(Combiner->Material2) != nullptr;
        const bool bSwap = !bBitmap2 || (bBitmap1 && Combiner->InvertMask && Combiner->Mask == Combiner->Material2);
        // a bitmap times a combiner: the inner combiner, then the bitmap
        UMaterial* const Nested = bSwap ? Combiner->Material2 : Combiner->Material1;
        const bool bNested = Combiner->CombineOperation == 2 && Combiner->AlphaOperation == 1 && Cast<UCombiner>(Nested);
        // inputs inherit any modifier outside the combiner, so copy it before Material1 adds its own
        FFlatMaterial Second, Mask;
        Second.bInner = true;
        memcpy(Second.UV, Out.UV, sizeof(Out.UV));
        Second.UVSource = Out.UVSource;
        memcpy(Mask.UV, Out.UV, sizeof(Out.UV));
        if (bNested)
        {
            Flatten(bSwap ? Combiner->Material1 : Combiner->Material2, Second, Depth + 1);
            Flatten(Nested, Out, Depth + 1);
            Out.Outer = Second.Texture;
            Out.OuterSource = Second.UVSource;
            memcpy(Out.OuterUV, Second.UV, sizeof(Out.OuterUV));
        }
        else
            Flatten(Combiner->Material1 ? Combiner->Material1 : Combiner->Material2, Out, Depth + 1);
        if (!bNested && Combiner->Material1 && Combiner->Material2)
        {
            memcpy(Out.Color1, Out.Tint, sizeof(Out.Color1));
            Out.Tint[0] = Out.Tint[1] = Out.Tint[2] = Out.Tint[3] = 1.f;
            Out.bColorStage = true;
            Flatten(Combiner->Material2, Second, Depth + 1);
            memcpy(Out.Color2, Second.Tint, sizeof(Out.Color2));
            // a bitmap, the vertex colour, a constant, or with no mask the current alpha, as when the mask is the first
            // input. only a bitmap is inverted
            if (!Combiner->Mask || Combiner->Mask == Nested)
                Out.MaskSource = 3;
            else if (Cast<UVertexColor>(Combiner->Mask))
                Out.MaskSource = 1;
            else if (UConstantMaterial* Constant = Cast<UConstantMaterial>(Combiner->Mask))
            {
                Out.MaskSource = 2;
                Out.MaskConstant = Constant->GetColor(GFlattenTime).A / 255.f;
            }
            else
                Flatten(Combiner->Mask, Mask, Depth + 1);
            Out.Texture2 = Second.Texture;
            Out.UV2Source = Second.UVSource;
            Out.MaskTexture = Mask.Texture;
            memcpy(Out.UV2, Second.UV, sizeof(Out.UV2));
            memcpy(Out.MaskUV, Mask.UV, sizeof(Out.MaskUV));
            Out.CombineOp = Combiner->CombineOperation;
            Out.AlphaOp = Combiner->AlphaOperation;
            Out.bCombineSwap = bSwap;
            Out.InvertMask = Combiner->InvertMask && Combiner->Mask;
            // only the multiply stage has the 2x and 4x forms
            Out.CombineScale = Combiner->CombineOperation != 2 ? 1.f : Combiner->Modulate4X ? 4.f : Combiner->Modulate2X ? 2.f : 1.f;
        }
        // pc (d3ddrv 0x10013360): LightBothMaterials lights the result. without it the lighting is in the first stage, on
        // the first input alone, and blending the alphas by the mask leaves it out
        Out.CombineLight = Combiner->LightBothMaterials ? 0 : Combiner->AlphaOperation == 5 ? 2 : 1;
        // the texture whose alpha is used brings its masking and its two sides, unless a FinalBlend is outside
        if (bRoot && !Out.bFinal && Combiner->AlphaOperation >= 3 && Combiner->AlphaOperation <= 5)
        {
            UMaterial* const From = Combiner->AlphaOperation == 3 ? Combiner->Material1 : Combiner->AlphaOperation == 4 ? Combiner->Material2 : Nested;
            if (UTexture* Texture = Cast<UTexture>(From))
            {
                if (Texture->bMasked)
                    Out.AlphaRef = 127.f / 255.f;
                if (Texture->bTwoSided)
                    Out.TwoSided = true;
            }
        }
    }
    else if (UParticleMaterial* Particle = Kind == 8 ? static_cast<UParticleMaterial*>(Material) : nullptr)
    {
        Out.bHasBlend = true;
        Out.TwoSided = Particle->RenderTwoSided != 0;
        if (Particle->Wireframe)
            Out.bWireframe = true;
        Out.DepthTest = Particle->ZTest != 0;
        Out.DepthWrite = Particle->ZWrite != 0;
        if (Particle->AlphaTest)
            Out.AlphaRef = Particle->AlphaRef / 255.f;
        switch (Particle->ParticleBlending)
        {
        // as 0x0026dec1
        case 1: Out.BlendMode = Blend::Alpha; break;
        // pc (d3ddrv 0x10006020): the texture and the colour are mixed by the vertices' alpha, which a mesh particle
        // lacks, so the card takes 1 and its texture shows alone
        case 2:
            Out.BlendMode = Blend::Modulate2X;
            Out.ParticleMode = Particle->UseTFactor ? 0 : 1;
            break;
        case 3: Out.BlendMode = Blend::Add; break;
        case 4: Out.BlendMode = Blend::Premultiplied; break;
        case 5: Out.BlendMode = Blend::Darken; break;
        case 6: Out.BlendMode = Blend::Screen; break;
        default: Out.BlendMode = Blend::Opaque; break;
        }
        // blending between frames carries the fraction in the vertex alpha
        if (Particle->BlendBetweenSubdivisions)
            Out.ParticleMode = 2;
        Out.bUseGlobalColor = Particle->UseTFactor && Particle->ParticleBlending != 2;
        Flatten(Particle->BitmapMaterial, Out, Depth + 1);
        FoldModifier(Out);
        Out.bAlwaysVertexColor = true;
    }
    else if (UConstantColor* Constant = Kind == 9 ? static_cast<UConstantColor*>(Material) : nullptr)
    {
        Out.Tint[0] = Constant->Color.R / 255.f;
        Out.Tint[1] = Constant->Color.G / 255.f;
        Out.Tint[2] = Constant->Color.B / 255.f;
        Out.Tint[3] = Constant->Color.A / 255.f;
        Out.bColorStage = true;
    }
    else if (UFadeColor* Fade = Kind == 10 ? static_cast<UFadeColor*>(Material) : nullptr)
    {
        const FColor Color = Fade->GetColor(GFlattenTime);
        Out.Tint[0] = Color.R / 255.f;
        Out.Tint[1] = Color.G / 255.f;
        Out.Tint[2] = Color.B / 255.f;
        Out.Tint[3] = Color.A / 255.f;
        Out.bColorStage = true;
    }
    else if (UHsHologram* Hologram = Kind == 11 ? static_cast<UHsHologram*>(Material) : nullptr)
    {
        // the hologram shader is not run yet: its diffuse texture, added in its colour
        Out.bIgnoreVertexColor = true;
        Out.BlendMode = Blend::Add;
        Out.bHasBlend = true;
        Out.DepthWrite = false;
        Out.TwoSided = true;
        if (!Hologram->UseMarkerColorInstead)
        {
            Out.Tint[0] = Hologram->HologramColor.R / 255.f;
            Out.Tint[1] = Hologram->HologramColor.G / 255.f;
            Out.Tint[2] = Hologram->HologramColor.B / 255.f;
        }
        Flatten(Hologram->DiffuseTexture, Out, Depth + 1);
    }
    else if (UHardwareShaderWrapper* Wrapper = Kind == 12 ? static_cast<UHardwareShaderWrapper*>(Material) : nullptr)
    {
        Flatten(Wrapper->ShaderImplementation, Out, Depth + 1);
    }
    else if (UHardwareShader* Hardware = Kind == 13 ? static_cast<UHardwareShader*>(Material) : nullptr)
    {
        // the pixel shader is not run yet: its first texture stands in, and the vertex colour there is a shader constant
        Out.bIgnoreVertexColor = true;
        Out.DepthWrite = Hardware->ZWrite != 0;
        Out.DepthTest = Hardware->ZTest != 0;
        if (Hardware->AlphaBlending && !Out.bHasBlend)
        {
            Out.BlendMode = Blend::Alpha;
            Out.bHasBlend = true;
        }
        Flatten(Hardware->Textures[0], Out, Depth + 1);
    }
    else if (UBitmapMaterial* Bitmap = Kind == 14 ? static_cast<UBitmapMaterial*>(Material) : nullptr)
    {
        // as the xbox's 0x26ca5f: the material picks the bitmap for this moment, which also ticks movies and queues shadows
        if (UClient* Client = UTexture::__Client)
        {
            if (Client->Viewports.Num())
            {
                UViewport* Viewport = Client->Viewports[0];
                if (UBitmapMaterial* Current = Bitmap->Get(Viewport->LockTime, Viewport))
                    Bitmap = Current;
            }
        }
        Out.Texture = Bitmap->GetRenderInterface();
        // a cube map as the base is read at the coordinates of the env map around it
        Out.BaseCubeSource = Out.Texture && Out.Texture->GetCubemapInterface() ? Out.EnvSource : 0;
        Out.bColorStage = Out.Texture && (Out.BaseCubeSource || !Out.Texture->GetCubemapInterface());
        // movie textures are linear on the xbox, so their coordinates come in texels
        if (Out.Texture && Out.Texture->GetFormat() == 13 && Out.Texture->GetWidth() > 0 && Out.Texture->GetHeight() > 0)
        {
            const float InvW = 1.f / static_cast<float>(Out.Texture->GetWidth());
            const float InvH = 1.f / static_cast<float>(Out.Texture->GetHeight());
            for (INT Row = 0; Row < 3; Row++)
            {
                Out.UV[Row * 2] *= InvW;
                Out.UV[Row * 2 + 1] *= InvH;
            }
        }
    }
}

// one pass of 0x002718e2: the env map for the pass (the shader's own, else the manager's static one, aimed along the
// actor's light), its coordinate source, and the bump stage before it. false when the pass has nothing to draw.
bool FlattenEnvPass(UShader* Shader, INT Pass, const float OuterUV[6], INT Depth, FFlatMaterial& Out)
{
    const bool bDiffusePass = Pass == 0 || Pass == 3;
    // pc (d3ddrv 0x100105b0): the diffuse env map in the static diffuse pass alone, the specular in every other
    const bool bDiffuseMap = Pass == 0 && Shader->DiffuseEnvMap;
    UMaterial* Own = bDiffuseMap ? Shader->DiffuseEnvMap : Shader->Specular;
    UBitmapMaterial* BumpBitmap = Cast<UBitmapMaterial>(Shader->Bumpmap);
    FFlatMaterial Env;
    if (Own)
        Flatten(Own, Env, Depth + 1);
    if (!Env.Texture && !BumpBitmap && Pass < 3)
        return false;

    // a tex env map brings its own coordinate source; anything else asks the manager for the aim and the static map
    const bool bTexEnvMap = Env.EnvSource != 0;
    FMatrix Aim;
    FMatrix* Transform = &Aim;
    BYTE bAim = 0;
    if (!bTexEnvMap)
    {
        UObject* Static = GCubemapManager->GetEnvmap(Pass, Shader, &Transform, &bAim);
        // the manager's map stands in for one that is missing, and in every pass but these for one that is there
        if (!Env.Texture || !(bDiffuseMap || Pass == 1))
        {
            UBitmapMaterial* StaticBitmap = Cast<UBitmapMaterial>(Static);
            Env.Texture = StaticBitmap ? StaticBitmap->GetRenderInterface() : nullptr;
        }
    }
    if (!Env.Texture)
        return false;

    INT Source;
    if (bTexEnvMap)
        Source = Env.EnvSource;
    else if (Env.Texture->GetCubemapInterface())
        Source = 10;
    else
        Source = Pass == 0 ? 0x12 : Pass == 1 ? 0xe : Pass == 3 ? 0x14 : 0x15;

    // the bump stage: offsets from the stream's coordinates times BumpUVScale; the luminance from the pass's strengths
    const bool bBump = BumpBitmap && GFlattenDiffuseFade > 0.f;
    if (bBump)
    {
        Out.Bump = BumpBitmap->GetRenderInterface();
        for (INT i = 0; i < 6; i++)
            Out.BumpUV[i] = OuterUV[i] * Shader->BumpUVScale;
    }
    const FLOAT BumpScale = GCubemapManager->Unknown30 * Shader->BumpSize * (Pass == 0 ? GFlattenDiffuseFade : 1.f);
    if (bDiffusePass)
    {
        Out.DiffuseEnv = Env.Texture;
        Out.DiffuseEnvSource = Source;
        Out.bDiffuseEnvMatrix = bAim && Transform;
        Out.DiffuseEnvMatrix = Aim;
        Out.DiffuseEnvOp = 0;
        if (bBump)
        {
            Out.BumpScale = BumpScale;
            Out.LumaOffset = Shader->DiffuseStrength * (1.f / 255.f);
            Out.LumaScale = Shader->DiffuseMaskStrength * (1.f / 255.f);
        }
        return true;
    }

    Out.SpecEnv = Env.Texture;
    Out.SpecEnvSource = Source;
    Out.bSpecEnvMatrix = bAim && Transform;
    Out.SpecEnvMatrix = Aim;
    if (bBump)
    {
        Out.SpecBumpScale = BumpScale;
        Out.SpecLumaOffset = Shader->SpecularStrength * GFlattenSpecularFade * (1.f / 255.f);
        Out.SpecLumaScale = Shader->SpecularMaskStrength * GFlattenSpecularFade * (1.f / 255.f);
    }
    // with no mask it adds times the vertex lighting (multiply add), or plainly in the dark; a mask's alpha scales it
    if (!Shader->SpecularityMask)
        Out.SpecOp = (Pass == 4 || Shader->SpecularInTheDark) ? 1 : Shader->SpecularBumpX2 && Pass == 1 ? 3 : 0;
    else
    {
        Out.SpecOp = 2;
        if (Shader->SpecularityMask == Shader->Diffuse)
            Out.bSpecMaskFromBase = true;
        // the bump stage before it leaves one less the bump map's alpha plus one less the mask's, and a bump map's formats
        // have no alpha, so the mask is inverted. with an opacity it leaves the alpha alone. the diffuse's own alpha has
        // been through the diffuse pass's bump stage as well in the combined types
        Out.bSpecMaskInvert = bBump && !Shader->Opacity && !(Out.bSpecMaskFromBase && Out.DiffuseEnv);
        if (Shader->SpecularityMask != Shader->Diffuse)
        {
            FFlatMaterial Mask;
            memcpy(Mask.UV, OuterUV, sizeof(Mask.UV));
            Flatten(Shader->SpecularityMask, Mask, Depth + 1);
            Out.SpecMask = Mask.Texture;
            memcpy(Out.SpecMaskUV, Mask.UV, sizeof(Out.SpecMaskUV));
        }
    }
    return true;
}

// 0x002718e2: with bump mapping on, a shader's diffuse env map multiplies the lit diffuse 2X and its specular env map
// is added. the combined types do the diffuse pass, then the specular one while the specular fade lasts and the
// bump mapping quality is at least 2. pc (d3ddrv 0x100105b0): with it off the shader's specular is not drawn at all, and
// with it on a specular bitmap is always drawn here, so the driver's plain specular stage (0x10004b10) is never reached
void FlattenShaderEnv(UShader* Shader, FFlatMaterial& Out, const float OuterUV[6], INT Depth)
{
    if (!GCubemapManager || !(GCubemapManager->Unknown28 & 1))
        return;
    const INT Type = Shader->BumpMapType;
    if (Type == 2 || Type == 5)
    {
        if (!FlattenEnvPass(Shader, 0, OuterUV, Depth, Out))
            return;
        const BYTE Quality = GEngine && GEngine->Client ? GEngine->Client->BumpmappingQuality : 0;
        if (GFlattenSpecularFade > 0.f && Quality >= 2)
            FlattenEnvPass(Shader, 1, OuterUV, Depth, Out);
        return;
    }
    // the env map of a real time diffuse one stands for the lighting
    if (FlattenEnvPass(Shader, Type, OuterUV, Depth, Out) && Type == 3)
        Out.bUnlit = true;
}

// 0x0027256f: a texture's own flags count only when it is the whole material and no FinalBlend is outside. pc (d3ddrv
// 0x10013360): both kinds are alpha tested, a masked one above 127 and an alpha one above 0, and both write depth; the
// two sides count only for these, and not under a ColorModifier, which has its own
void ApplyTextureFlags(UMaterial* Material, FFlatMaterial& Out)
{
    if (!Out.bHasBlend)
    {
        while (UModifier* Modifier = Cast<UModifier>(Material))
            Material = Modifier->Material;
        UTexture* Texture = Cast<UTexture>(Material);
        if (Texture && (Texture->bMasked || Texture->bAlphaTexture))
        {
            Out.AlphaRef = Texture->bMasked ? 127.f / 255.f : 0.f;
            if (!Texture->bMasked)
                Out.BlendMode = Blend::Alpha;
            if (Texture->bTwoSided && !Out.Modifier)
                Out.TwoSided = true;
        }
    }
    // a ColorModifier's AlphaBlend turns an opaque blend into an alpha one, and leaves the depth writes
    if (Out.bModifierBlend && Out.BlendMode == Blend::Opaque)
        Out.BlendMode = Blend::Alpha;
}

// the base texture under any modifiers, as 0x0026f7e4 walks them
UTexture* BaseTextureOf(UMaterial* Material)
{
    while (UModifier* Modifier = Cast<UModifier>(Material))
        Material = Modifier->Material;
    return Cast<UTexture>(Material);
}

// the detail parts of 0x0027622c and 0x0027256f: the shader's detail or else its base texture's, at coordinates scaled by the detail scale
void ResolveDetail(UMaterial* Material, FFlatMaterial& Out)
{
    UClient* Client = UTexture::__Client;
    if (!Client || !Client->Engine || !Client->Engine->GRenDev || !Client->Engine->GRenDev->DetailTextures)
        return;
    FFlatMaterial Flat;
    while (UModifier* Modifier = Cast<UModifier>(Material))
    {
        UTexModifier* TexModifier = Cast<UTexModifier>(Modifier);
        if (TexModifier && !Cast<UTexEnvMap>(TexModifier))
        {
            if (FMatrix* Matrix = TexModifier->GetMatrix(GFlattenTime))
                ApplyUVMatrix(Flat, *Matrix);
        }
        Material = Modifier->Material;
    }
    UMaterial* Detail = nullptr;
    FLOAT Scale = 1.f;
    if (UShader* Shader = Cast<UShader>(Material))
    {
        // pc (d3ddrv 0x100114e0): none with an opacity
        if (Shader->Opacity)
            return;
        Detail = Shader->Detail;
        Scale = Shader->DetailScale;
        if (!Detail)
            Material = Shader->Diffuse;
    }
    if (!Detail)
    {
        UTexture* Base = BaseTextureOf(Material);
        if (!Base || !Base->Detail)
            return;
        Detail = Base->Detail;
        Scale = Base->DetailScale;
    }
    FMatrix ScaleMatrix = FMatrix::Identity;
    ScaleMatrix.M[0][0] = ScaleMatrix.M[1][1] = Scale;
    ApplyUVMatrix(Flat, ScaleMatrix);
    Flatten(Detail, Flat, 1);
    Out.Detail = Flat.Texture;
    memcpy(Out.DetailUV, Flat.UV, sizeof(Out.DetailUV));
}

// one stream's bytes and where each vertex function sits in them

struct FStreamView
{
    const BYTE* Data = nullptr;      // cpu bytes; a kept stream's are read only when the hardware shader path needs them
    FVertexStream* Source = nullptr; // the kept stream behind a view without cpu bytes
    INT Stride = 0;
    INT Offsets[16];
    BYTE Types[16];
    port::gfx::Stream Gpu;           // what the backend draws from
    std::vector<BYTE> Converted;     // a one draw copy with its packed normals unpacked

    FStreamView() { memset(Offsets, 0xff, sizeof(Offsets)); }
    bool PackedNormal() const { return Offsets[FVF_Normal] != -1 && Types[FVF_Normal] == CT_PackedNormal; }
    // the backend's copy holds a float normal: in place, or after the vertex when it was packed
    INT GpuNormal() const { return Offsets[FVF_Normal] == -1 ? -1 : Types[FVF_Normal] == CT_Float3 ? Offsets[FVF_Normal] : PackedNormal() ? Stride : -1; }
    INT GpuStride() const { return PackedNormal() ? Stride + 12 : Stride; }
};

// a stream as the backend reads it: packed normals are unpacked after each vertex, and the end is padded because
// coordinates are read wider than some streams give them
void GpuBytes(const BYTE* Data, INT Bytes, const FStreamView& View, std::vector<BYTE>& Out)
{
    if (!View.PackedNormal() || View.Stride <= 0)
    {
        Out.assign(Bytes + 16, 0);
        memcpy(Out.data(), Data, Bytes);
        return;
    }
    const INT Count = Bytes / View.Stride;
    const INT Stride = View.GpuStride();
    Out.assign(Count * Stride + 16, 0);
    for (INT i = 0; i < Count; i++)
    {
        BYTE* To = Out.data() + i * Stride;
        const BYTE* From = Data + i * View.Stride;
        memcpy(To, From, View.Stride);
        FPackedNormal Packed;
        memcpy(&Packed.Packed, From + View.Offsets[FVF_Normal], 4);
        const FVector N = Packed.Unpack();
        memcpy(To + View.Stride, &N, 12);
    }
}

void ReadLayout(FVertexStream* Stream, FStreamView& View)
{
    FVertexComponent Components[16];
    const INT Count = Stream->GetComponents(Components);
    INT Offset = 0;
    View.Stride = Stream->GetStride();
    for (INT i = 0; i < Count; i++)
    {
        const BYTE Function = Components[i].Function;
        if (Function < 16)
        {
            View.Offsets[Function] = Offset;
            View.Types[Function] = Components[i].Type;
        }
        switch (Components[i].Type)
        {
        case CT_Float4: Offset += 16; break;
        case CT_Float3: Offset += 12; break;
        case CT_Float2: Offset += 8; break;
        case CT_Float1: Offset += 4; break;
        default: Offset += 4; break;
        }
    }
}

struct FCachedBytes
{
    INT Revision = -1;
    std::vector<BYTE> Bytes;
};

struct FKeptBuffer
{
    INT Revision = -1;
    void* Buffer = nullptr;
};

struct FCachedTexture
{
    INT Revision = -1;
    void* Handle = nullptr;
    // a movie frame's size: the next frame of the same size is uploaded into the same texture
    INT MovieW = 0, MovieH = 0;
};

// a translated hardware shader, keyed by its vertex resource's cache id like the xbox driver's shader cache
struct FCachedHwProgram
{
    INT Revision = -1;
    void* Program = nullptr;
    // the stages the program was translated to sample as cubes
    unsigned CubeStages = 0;
};

}

class FPortRenderInterface : public FRenderInterface
{
public:
    explicit FPortRenderInterface(UPortRenderDevice* InDevice) : Device(InDevice) { Reset(); }

    void PushState(DWORD Flags) override
    {
        Stack.push_back(State);
        Stack.back().HwSave = -1;
    }
    void PopState(DWORD Flags) override
    {
        if (!Stack.empty())
        {
            State = Stack.back();
            Stack.pop_back();
            if (State.HwSave >= 0)
            {
                HwConstants = HwSaves[State.HwSave];
                HwSaves.resize(State.HwSave);
                State.HwSave = -1;
            }
            port::gfx::SetRenderTarget(State.Target);
            port::gfx::SetViewport(State.ViewX, State.ViewY, State.ViewW, State.ViewH);
        }
    }
    UBOOL SetRenderTarget(FRenderTarget* RenderTarget, UBOOL bOwnDepthBuffer) override;
    UBOOL SetCubeRenderTarget(FDynamicCubemap* Cubemap, INT Face, INT Unknown) override;
    // as d3d's multisample antialiasing state, which the engine turns on for the world when the client has FSAA
    void SetAntiAliasing(INT Level) override { port::gfx::SetAntiAliasing(Level != 0); }
    // the scene drawn multisampled into the back buffer, resolved into the frame effects' target
    void CopyBackBufferToTarget(FAuxRenderTarget* Target) override
    {
        if (Target)
            port::gfx::CopyBackBuffer(TargetHandle(Target));
    }
    void SetViewport(INT X, INT Y, INT Width, INT Height) override
    {
        State.ViewX = X;
        State.ViewY = Y;
        State.ViewW = Width;
        State.ViewH = Height;
        port::gfx::SetViewport(X, Y, Width, Height);
    }
    void Clear(UBOOL UseColor, FColor Color, UBOOL UseDepth, FLOAT Depth, UBOOL UseStencil, DWORD Stencil) override
    {
        port::gfx::Clear(UseColor != 0, Color.R / 255.f, Color.G / 255.f, Color.B / 255.f, Color.A / 255.f, UseDepth != 0, Depth, UseStencil != 0, Stencil);
    }
    void SetCullMode(ECullMode CullMode) override { State.Cull = CullMode; }
    void SetAmbientLight(FColor Color) override { State.Ambient = Color; }
    void EnableLighting(UBOOL UseDynamic, UBOOL UseStatic, UBOOL Modulate2X, FBaseTexture* Lightmap, UBOOL LightingOnly,
        const FSphere& LitSphere, INT Unknown) override
    {
        State.bStaticLight = UseStatic != 0;
        State.bDynamicLight = UseDynamic != 0;
        State.NumLights = 0;
        State.bModulate2X = Modulate2X != 0;
        State.Lightmap = Lightmap;
        State.LitSphere = LitSphere;
    }
    void SetLight(INT LightIndex, FDynamicLight* Light, FLOAT Scale) override
    {
        // pc (d3ddrv 0x10025b80): a fifth light is dropped (the static meshes and the mesh particles pass all theirs)
        if (LightIndex < 0 || LightIndex >= 4)
            return;
        // as 0x0025f022 the light is read when it is set: callers free theirs before drawing (the deco layers' sun lights)
        if (Light)
        {
            State.LightCopies[LightIndex] = *Light;
            Light = &State.LightCopies[LightIndex];
        }
        State.Lights[LightIndex] = Light;
        // as 0x0025f022: under modulate 2x the light's diffuse is halved, since the pixel stage doubles it
        State.LightScales[LightIndex] = State.bModulate2X ? Scale * 0.5f : Scale;
        State.LightFits[LightIndex] = Light ? FitLight(Light) : FLightFit();
        State.NumLights = Max(State.NumLights, LightIndex + 1);
    }
    // 0x0025f022's light model: a point light's attenuation is fitted to twice the engine's linear falloff at the near
    // and far side of the lit sphere; effect 0x14, or no sphere, is quadratic to the radius; the sun is directional
    FLightFit FitLight(const FDynamicLight* Light) const
    {
        FLightFit Fit;
        const AActor* Actor = Light->Actor;
        const FLOAT R = Light->Radius, Inner = Light->InnerRadius;
        if (Actor && Actor->LightEffect == 0x13)
        {
            Fit.Type = 2;
            return Fit;
        }
        if ((Actor && Actor->LightEffect == 0x14) || State.LitSphere.W == -1.f)
        {
            Fit.Type = 1;
            Fit.A0 = Fit.A1 = 0.f;
            Fit.A2 = 8.f / (R * R);
            Fit.Range = R;
            return Fit;
        }
        // a cone makes a d3d spot: falloff 1, phi = 1.15 acos((1 - cone/256)^2), theta = phi / 20, then the point fit
        const UBOOL bSpot = Actor && Actor->LightCone;
        if (bSpot)
        {
            const FLOAT Edge = 1.f - Actor->LightCone * 0.00390625f;
            const FLOAT Phi = acosf(Edge * Edge) * 1.15f;
            Fit.CosPhi = cosf(Phi * 0.5f);
            Fit.CosTheta = cosf(Phi * 0.05f * 0.5f);
        }
        const auto Falloff = [&](FLOAT X)
        {
            if (R < X)
                return 0.f;
            return Clamp(1.f - (X - Inner) / (R - Inner), 0.f, 1.f) * 2.f;
        };
        const FVector Center(State.LitSphere.X, State.LitSphere.Y, State.LitSphere.Z);
        FLOAT Distance = (Center - Light->Position).Size();
        if (Distance <= 0.1f)
            Distance = 0.1f;
        FLOAT Far = R * 0.05f;
        if (Far <= State.LitSphere.W + Distance)
            Far = Min(State.LitSphere.W + Distance, R * 0.9f);
        FLOAT Near = R * 0.1f;
        if (Near <= Distance - State.LitSphere.W)
            Near = Min(Distance - State.LitSphere.W, R * 0.95f);
        const FLOAT AtNear = 1.f / Falloff(Near);
        const FLOAT AtFar = 1.f / Falloff(Far);
        Fit.Type = bSpot ? 4 : 1;
        if (Abs(AtNear - AtFar) >= 1e-8f)
        {
            Fit.A0 = Max(AtNear - ((AtFar - AtNear) / (Far - Near)) * Near, 0.01f);
            Fit.A1 = Max((AtNear - Fit.A0) / Near, 0.f);
        }
        else
        {
            Fit.A0 = AtNear;
            Fit.A1 = 0.f;
        }
        Fit.A2 = 0.f;
        Fit.Range = (256.f - Fit.A0) / Max(Fit.A1, 0.01f);
        // an unlit near side leaves an infinite attenuation: the light adds nothing
        if (!std::isfinite(Fit.A0) || !std::isfinite(Fit.Range))
            Fit.Type = 0;
        return Fit;
    }
    // as 0x0025b2e2: only the light is kept, the scale is ignored
    void SetShaderLight(INT LightIndex, FDynamicLight* Light, FLOAT Scale) override
    {
        // pc (d3ddrv 0x1001a260): eight of these, for the hardware shaders
        if (LightIndex < 0 || LightIndex >= 8)
            return;
        State.Lights[LightIndex] = Light;
        State.LightScales[LightIndex] = 1.f;
        // no d3d light is set, so fixed function lighting leaves it out
        State.LightFits[LightIndex] = FLightFit();
        State.NumLights = Max(State.NumLights, LightIndex + 1);
    }
    void SetDistanceFog(UBOOL Enable, FLOAT FogStart, FLOAT FogEnd, FColor Color) override
    {
        State.bFog = Enable != 0;
        State.FogStart = FogStart;
        State.FogEnd = FogEnd;
        State.FogColor = Color;
    }
    void SetGlobalColor(FColor Color) override
    {
        State.GlobalColor = Color;
        // pc (d3ddrv 0x1001f930): it is the factor that the set material's ColorModifier reads, until the next material
        State.Material.ModifierColor[0] = Color.R / 255.f;
        State.Material.ModifierColor[1] = Color.G / 255.f;
        State.Material.ModifierColor[2] = Color.B / 255.f;
        State.Material.ModifierColor[3] = Color.A / 255.f;
    }
    void SetTransform(ETransformType Type, const FMatrix& Matrix) override { State.Transforms[Type] = Matrix; }
    FMatrix GetTransform(ETransformType Type) const override { return State.Transforms[Type]; }
    void SetMaterial(UMaterial* Material, FString* ErrorString, UMaterial** ErrorMaterial, INT* NumPasses) override
    {
        // as 0x002671f0: sequences and their children advance to the level time first
        UViewport* Viewport = LockedViewportOf(Device);
        if (Material && Viewport && Viewport->Actor)
            Material->CheckFallback()->PreSetMaterial(Viewport->Actor->Level->TimeSeconds);
        // dev aid: AIWHA_MAT_LOG=<level seconds> logs every material set in the first frame past that time
        {
            static const char* MatLog = getenv("AIWHA_MAT_LOG");
            static INT MatFrame = -1;
            if (MatLog && Material && (MatFrame == FrameIndex || (MatFrame < 0 && GFlattenTime >= atof(MatLog))))
            {
                MatFrame = FrameIndex;
                fprintf(stderr, "material %s (%s)", Material->GetPathName(), Material->GetClass()->GetName());
                for (UMaterial* Inner = Material; Inner && Inner->IsA(UModifier::StaticClass());)
                {
                    Inner = static_cast<UModifier*>(Inner)->Material;
                    fprintf(stderr, " > %s (%s)", Inner ? Inner->GetPathName() : "none", Inner ? Inner->GetClass()->GetName() : "");
                }
                fprintf(stderr, "\n");
            }
        }
        State.Material = FFlatMaterial();
        GFlattenTime = CurrentLevelTime();
        GFlattenDiffuseFade = DiffuseFade;
        GFlattenSpecularFade = SpecularFade;
        Flatten(Material, State.Material);
        ApplyTextureFlags(Material, State.Material);
        ResolveDetail(Material, State.Material);
        State.Hardware = nullptr;
        State.HwProgram = nullptr;
        if (UHardwareShaderWrapper* Wrapper = Cast<UHardwareShaderWrapper>(Material))
        {
            Wrapper->SetupShaderWrapper(this);
            if (!State.Hardware && Wrapper->ShaderImplementation)
                SetHardwareShaderMaterial(Wrapper->ShaderImplementation);
        }
        else if (UHardwareShader* Hardware = Cast<UHardwareShader>(Material))
            SetHardwareShaderMaterial(Hardware);
        if (Logging() && Material)
        {
            if (UCombiner* C = Cast<UCombiner>(Material))
                fprintf(stderr, "comb %s op %d alpha %d m1 %s m2 %s mask %s\n", C->GetName(), C->CombineOperation, C->AlphaOperation,
                    C->Material1 ? C->Material1->GetName() : "-", C->Material2 ? C->Material2->GetName() : "-", C->Mask ? C->Mask->GetName() : "-");
            FBaseTexture* T = State.Material.Texture;
            fprintf(stderr, "mat %s.%s class %s tex format %d size %d mips %d/%d blend %d\n", Material->GetOuter()->GetName(), Material->GetName(), Material->GetClass()->GetName(),
                T ? T->GetFormat() : -1, T ? T->GetWidth() : 0, T ? T->GetFirstMip() : 0, T ? T->GetNumMips() : 0, static_cast<int>(State.Material.BlendMode));
        }
        // a precache uploads now, so the level's first frames do not. the mips are read from their packages as they are
        // uploaded, now or after a Flush, as the loaders are kept (lazy mips, as on the pc)
        if (bPrecaching)
        {
            bool ClampU, ClampV;
            if (State.Material.BaseCubeSource)
                ResolveCubemap(State.Material.Texture);
            else
                ResolveTexture(State.Material.Texture, ClampU, ClampV);
            ResolveTexture(State.Material.Texture2, ClampU, ClampV);
            ResolveTexture(State.Material.MaskTexture, ClampU, ClampV);
            for (INT l = 0; l < State.Material.TerrainLayers; l++)
            {
                ResolveTexture(State.Material.TerrainTexture[l], ClampU, ClampV);
                ResolveTexture(State.Material.TerrainMask[l], ClampU, ClampV);
            }
            ResolveTexture(State.Material.Emissive, ClampU, ClampV);
            ResolveTexture(State.Material.EmissiveMask, ClampU, ClampV);
            ResolveTexture(State.Material.Emissive2, ClampU, ClampV);
            ResolveTexture(State.Material.Outer, ClampU, ClampV);
            if (State.Material.DiffuseEnv && State.Material.DiffuseEnv->GetCubemapInterface())
                ResolveCubemap(State.Material.DiffuseEnv);
            else
                ResolveTexture(State.Material.DiffuseEnv, ClampU, ClampV);
            ResolveTexture(State.Material.Bump, ClampU, ClampV);
            if (State.Material.SpecEnv && State.Material.SpecEnv->GetCubemapInterface())
                ResolveCubemap(State.Material.SpecEnv);
            else
                ResolveTexture(State.Material.SpecEnv, ClampU, ClampV);
            ResolveTexture(State.Material.SpecMask, ClampU, ClampV);
            ResolveTexture(State.Material.Gradient, ClampU, ClampV);
            if (State.HwProgram)
            {
                for (INT i = 0; i < 4; i++)
                    ResolveHwStage(i, ClampU, ClampV);
            }
        }
        if (NumPasses)
            *NumPasses = 1;
    }
    // wrappers change the shader, call this, and put the shader back, so the values have to be copied here
    UBOOL SetHardwareShaderMaterial(UHardwareShader* Material, FString* ErrorString = nullptr, UMaterial** ErrorMaterial = nullptr) override
    {
        State.Hardware = Material;
        State.HwProgram = Material ? GetHwProgram(Material).Program : nullptr;
        if (Material)
        {
            if (!Stack.empty() && Stack.back().HwSave < 0)
            {
                Stack.back().HwSave = static_cast<INT>(HwSaves.size());
                HwSaves.push_back(HwConstants);
            }
            memcpy(HwConstants.VS, Material->VSConstants, sizeof(HwConstants.VS));
            memcpy(HwConstants.PS, Material->PSConstants, sizeof(HwConstants.PS));
            memcpy(State.HwTextures, Material->Textures, sizeof(State.HwTextures));
            State.HwAlphaBlending = Material->AlphaBlending != 0;
            State.HwAlphaTest = Material->AlphaTest != 0;
            State.HwAlphaRef = Material->AlphaRef;
            State.HwSrcBlend = Material->SrcBlend;
            State.HwDestBlend = Material->DestBlend;
            // pc (d3ddrv 0x1000dbe0): the bump size as it is. the xbox's (0x0027023d's caller) made a proxy's texels, at most 8
            for (INT i = 0; i < 4; i++)
                State.HwBump[i] = Material->BumpSettings[i].BumpSize;
        }
        return 1;
    }
    void SetStencilOp(INT Test, DWORD Ref, DWORD Mask, INT FailOp, INT ZFailOp, INT PassOp, DWORD WriteMask) override
    {
        State.StencilTest = Test;
        State.StencilFail = FailOp;
        State.StencilZFail = ZFailOp;
        State.StencilPass = PassOp;
        State.StencilRef = Ref;
        State.StencilMask = Mask;
        State.StencilWriteMask = WriteMask;
    }
    void EnableStencil(UBOOL Enable) override {}
    void EnableDepth(UBOOL Enable) override { State.bDepth = Enable != 0; }
    void SetPrecacheMode(INT PrecacheMode) override { bPrecaching = PrecacheMode != 0; }
    void SetZBias(INT ZBias) override { State.ZBias = ZBias; }
    // as 0x002664b1 and 0x002664c2
    void SetLODDiffuseFade(FLOAT Distance) override { DiffuseFade = Distance; }
    void SetLODSpecularFade(FLOAT Distance) override { SpecularFade = Distance; }
    // the engine names a query only at its end, and the backend needs a slot at its start
    UBOOL BeginOcclusionQuery() override
    {
        CurrentQuerySlot = NextQuerySlot;
        NextQuerySlot = (NextQuerySlot + 1) % port::gfx::MaxQueries;
        port::gfx::BeginQuery(CurrentQuerySlot);
        return 1;
    }
    UBOOL EndOcclusionQuery(DWORD QueryNum) override
    {
        port::gfx::EndQuery();
        QuerySlots[QueryNum] = CurrentQuerySlot;
        return 1;
    }
    UBOOL GetOcclusionQueryResults(DWORD QueryNum, DWORD& Pixels) override
    {
        // a query that was never issued has no slot
        if (QueryNum >= port::gfx::MaxQueries)
            return 1;
        unsigned Samples = 0;
        if (!port::gfx::QueryResult(QuerySlots[QueryNum], Samples))
            return 0;
        Pixels = Samples;
        return 1;
    }
    INT CurrentQuerySlot = 0;
    INT NextQuerySlot = 0;
    INT QuerySlots[port::gfx::MaxQueries] = {};
    INT SetVertexStreams(EVertexShader Shader, FVertexStream** Streams, INT NumStreams) override;
    INT SetDynamicStream(EVertexShader Shader, FVertexStream* Stream) override;
    INT SetIndexBuffer(FIndexBuffer* IndexBuffer, INT BaseIndex) override;
    INT SetDynamicIndexBuffer(FIndexBuffer* IndexBuffer, INT BaseIndex) override;
    void DrawPrimitive(EPrimitiveType PrimitiveType, INT FirstIndex, INT NumPrimitives, INT MinIndex, INT MaxIndex) override;
    // drops what the caches hold for a resource the engine is done with
    void FlushResource(QWORD CacheId);
    void FlushCaches();
    INT CullOverride = -1;
    INT UVSplit = 0; // FillGeometry's choice for VertexWork::UVSplit

    void Reset();
    static constexpr INT MaxLights = 16;
    bool Logging()
    {
        static const char* LogFrame = getenv("AIWHA_GPU_LOG");
        return LogFrame && !bLogged && FrameIndex >= atoi(LogFrame) - 1;
    }
    bool bLogged = false;
    bool bPrecaching = false;
    INT FrameIndex = 0;
    INT DrawCalls = 0;

private:
    struct FState
    {
        FMatrix Transforms[3];
        FFlatMaterial Material;
        UHardwareShader* Hardware = nullptr;
        void* HwProgram = nullptr;
        INT ZBias = 0;
        // HwVS and HwPS live outside the state (HwConstants): they are most of its size, and push and pop copy it
        INT HwSave = -1;
        UBitmapMaterial* HwTextures[4] = {};
        FLOAT HwBump[4] = {};
        bool HwAlphaBlending = false, HwAlphaTest = false;
        BYTE HwAlphaRef = 0, HwSrcBlend = 0, HwDestBlend = 0;
        INT StencilTest = 8, StencilFail = 1, StencilZFail = 1, StencilPass = 1;
        DWORD StencilRef = 0, StencilMask = 0xff, StencilWriteMask = 0xff;
        static constexpr INT MaxLightsInState = 16;
        bool bDynamicLight = false;
        INT NumLights = 0;
        FDynamicLight* Lights[MaxLightsInState] = {};
        // fixed function lights point here: the state is only ever this one object, so a pop restores them too
        FDynamicLight LightCopies[MaxLightsInState];
        FLOAT LightScales[MaxLightsInState] = {};
        FLightFit LightFits[MaxLightsInState];
        FSphere LitSphere = FSphere(FVector(0.f, 0.f, 0.f), 0.f);
        FColor Ambient = FColor(0, 0, 0, 255);
        FColor GlobalColor = FColor(255, 255, 255, 255);
        bool bFog = false;
        FLOAT FogStart = 0.f, FogEnd = 0.f;
        FColor FogColor = FColor(0, 0, 0, 255);
        INT ViewX = 0, ViewY = 0, ViewW = 0, ViewH = 0;
        INT Cull = CM_None;
        bool bDepth = true;
        bool bStaticLight = false;
        bool bModulate2X = false;
        FBaseTexture* Lightmap = nullptr;
        void* Target = nullptr;
    };

    void SetStreams(FVertexStream** Streams, INT NumStreams, bool bDynamic);
    void SetTransient(FStreamView& View, const BYTE* Data, INT Bytes);
    void* KeptStream(FVertexStream* Stream, const FStreamView& View);
    void FillDrawState(port::gfx::DrawState& Draw);
    void FillGeometry(port::gfx::Geometry& G);
    void FillWork(port::gfx::VertexWork& W, const port::gfx::Geometry& G);
    // whether the set material shows the vertex colour (see FFlatMaterial::bColorStage)
    bool UsesVertexColor() const
    {
        const FFlatMaterial& M = State.Material;
        return !M.bUnlit && (State.bDynamicLight || State.bStaticLight || !M.bColorStage || M.bAlwaysVertexColor);
    }
    void SubmitFixed(EPrimitiveType Type, INT NumPrimitives, port::gfx::Geometry& G, const BYTE* CpuIndices, INT CpuIndexSize);
    void SubmitHw(EPrimitiveType Type, INT NumPrimitives, const uint32_t* SourceIndices, INT VertexCount, void* KeptIndices16 = nullptr);
    void DrawIndices(EPrimitiveType Type, INT NumPrimitives, std::vector<uint32_t>& Source, INT Base);
    void* ResolveTexture(FBaseTexture* Base, bool& ClampU, bool& ClampV);
    void* TargetHandle(FBaseTexture* Target);
    void* ResolveComposite(FBaseTexture* Base, FCompositeTexture* Composite);
    void* ResolveCubemap(FBaseTexture* Base);
    void* ResolveHwStage(INT Stage, bool& ClampU, bool& ClampV);
    const BYTE* CachedStream(FVertexStream* Stream);

    UPortRenderDevice* Device;
    FState State;
    // the hardware shader constants of State; a pushed state saves them only when they are written while it is the top
    // of the stack, and its pop puts them back, so a pop leaves the values the push saw
    struct FHwConstants
    {
        FSConstantsInfo VS[96];
        FSConstantsInfo PS[8];
    };
    FHwConstants HwConstants;
    std::vector<FHwConstants> HwSaves;
    FLOAT DiffuseFade = 1.f;
    FLOAT SpecularFade = 1.f;
    std::vector<FState> Stack;

    std::vector<FStreamView> Views;
    std::vector<std::vector<BYTE>> DynamicCopies;
    std::unordered_map<QWORD, FCachedBytes> StreamCache;
    std::unordered_map<QWORD, FCachedBytes> IndexCache;
    std::unordered_map<QWORD, FKeptBuffer> GpuStreams;
    std::unordered_map<QWORD, FKeptBuffer> GpuIndices;
    std::unordered_map<QWORD, FCachedTexture> TextureCache;
    // the last plain textures resolved, by object, in front of TextureCache; cleared when a texture is flushed
    struct FFastTexture
    {
        FBaseTexture* Base = nullptr;
        QWORD CacheId = 0;
        INT Revision = -1;
        void* Handle = nullptr;
        bool ClampU = false, ClampV = false;
    };
    FFastTexture FastTextures[1024];
    // engine objects come from a pool of 1 KB blocks, so their low address bits repeat: higher bits are mixed in, or
    // most textures shared a few slots and pushed each other out to the slow path
    static UPTRINT FastSlot(const void* Base)
    {
        const UPTRINT P = reinterpret_cast<UPTRINT>(Base);
        return ((P >> 4) ^ (P >> 10) ^ (P >> 16)) & 1023;
    }
    std::unordered_map<QWORD, FCachedHwProgram> HwPrograms;
    std::vector<float> HwInputs;
    INT HwInputsPerVertex = 0;
    const float* HwInputData = nullptr; // what the draw uses: HwInputs, or a cached copy
    void* HwInputBuffer = nullptr;      // the backend's kept copy of a cached one
    // a backend that draws hardware shaders from the streams gets which stream feeds each input register instead
    bool bHwDirect = false;
    port::gfx::HwInput HwDirectInputs[16];
    port::gfx::Stream HwDirectStreams[port::gfx::MaxStreams];
    INT HwDirectStreamCount = 0, HwDirectFirst = 0;
    bool HwStreamInputs(INT First);
    // inputs built from kept streams only depend on these, so they are built once
    struct FHwInputsKey
    {
        UHardwareShader* Shader;
        FVertexStream* Sources[4];
        INT Revisions[4];
        INT First, Count;
        bool operator==(const FHwInputsKey& O) const { return memcmp(this, &O, sizeof(*this)) == 0; }
    };
    struct FHwInputsKeyHash
    {
        size_t operator()(const FHwInputsKey& K) const
        {
            size_t H = 1469598103934665603ull;
            const BYTE* Bytes = reinterpret_cast<const BYTE*>(&K);
            for (size_t i = 0; i < sizeof(K); i++)
                H = (H ^ Bytes[i]) * 1099511628211ull;
            return H;
        }
    };
    struct FHwInputsCache
    {
        std::vector<float> Inputs;
        void* Buffer = nullptr;
        INT LastFrame = 0;
    };
    std::unordered_map<FHwInputsKey, FHwInputsCache, FHwInputsKeyHash> HwInputsCache;
    size_t HwInputsCacheBytes = 0;
    INT HwInputsSweepFrame = 0;
    FCachedHwProgram& GetHwProgram(UHardwareShader* Shader);
    void BuildHwInputs(INT First, INT Count);
    void FillHwConstants(port::gfx::HwDrawState& Hw);
    std::unordered_map<QWORD, void*> RenderTargets;
    std::unordered_map<QWORD, std::pair<INT, INT>> RenderTargetSizes;
    // cube maps drawn into with SetCubeRenderTarget, by the cube map's cache id; sampled in place of its faces
    std::unordered_map<QWORD, void*> CubeTargets;

    const BYTE* Indices = nullptr;
    void* IndexGpu = nullptr; // the backend's copy of a kept index buffer
    INT IndexSize = 2;
    INT BaseVertex = 0;
    std::vector<BYTE> DynamicIndices;

    std::vector<uint32_t> Remapped;
private:
    size_t DynamicUsed = 0; // DynamicCopies in use this draw; the rest keep their memory for the next

    friend class UPortRenderDevice;
};

// port: a screenshot as a png. the pc's render device wrote the back buffer as a bmp; a png is a quarter of the size
// and opens anywhere. Bgra is rows from the top, four bytes a pixel; alpha is left out.
static bool WriteScreenshotPng(const TCHAR* Path, INT Width, INT Height, const BYTE* Bgra)
{
    static DWORD CrcTable[256];
    if (!CrcTable[1])
    {
        for (DWORD n = 0; n < 256; n++)
        {
            DWORD c = n;
            for (INT k = 0; k < 8; k++)
                c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
            CrcTable[n] = c;
        }
    }
    // each row starts with filter 1 (each byte less the one a pixel before it), which keeps the deflated image small
    const INT Row = Width * 3 + 1;
    std::vector<BYTE> Raw(static_cast<size_t>(Row) * Height);
    for (INT y = 0; y < Height; y++)
    {
        BYTE* Out = &Raw[static_cast<size_t>(y) * Row];
        const BYTE* In = Bgra + static_cast<size_t>(y) * Width * 4;
        Out[0] = 1;
        BYTE Last[3] = {0, 0, 0};
        for (INT x = 0; x < Width; x++)
        {
            const BYTE Rgb[3] = {In[x * 4 + 2], In[x * 4 + 1], In[x * 4 + 0]};
            for (INT c = 0; c < 3; c++)
            {
                Out[1 + x * 3 + c] = static_cast<BYTE>(Rgb[c] - Last[c]);
                Last[c] = Rgb[c];
            }
        }
    }
    DWORD Packed = static_cast<DWORD>(Raw.size() + Raw.size() / 1000 + 64);
    std::vector<BYTE> Deflated(Packed);
    if (ZlibCompress2(Deflated.data(), &Packed, Raw.data(), static_cast<DWORD>(Raw.size()), 6) != 0)
        return false;
    FArchive* Ar = GFileManager->CreateFileWriter(Path, 0, GLogDetail);
    if (!Ar)
        return false;
    const auto Chunk = [&](const char* Type, const BYTE* Data, DWORD Bytes)
    {
        BYTE Head[8] = {BYTE(Bytes >> 24), BYTE(Bytes >> 16), BYTE(Bytes >> 8), BYTE(Bytes), BYTE(Type[0]), BYTE(Type[1]), BYTE(Type[2]), BYTE(Type[3])};
        DWORD Crc = 0xffffffffu;
        for (INT i = 4; i < 8; i++)
            Crc = CrcTable[(Crc ^ Head[i]) & 0xff] ^ (Crc >> 8);
        for (DWORD i = 0; i < Bytes; i++)
            Crc = CrcTable[(Crc ^ Data[i]) & 0xff] ^ (Crc >> 8);
        Crc ^= 0xffffffffu;
        BYTE Tail[4] = {BYTE(Crc >> 24), BYTE(Crc >> 16), BYTE(Crc >> 8), BYTE(Crc)};
        Ar->Serialize(Head, 8);
        if (Bytes)
            Ar->Serialize(const_cast<BYTE*>(Data), Bytes);
        Ar->Serialize(Tail, 4);
    };
    static const BYTE Signature[8] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
    Ar->Serialize(const_cast<BYTE*>(Signature), 8);
    const BYTE Header[13] = {BYTE(Width >> 24), BYTE(Width >> 16), BYTE(Width >> 8), BYTE(Width), BYTE(Height >> 24), BYTE(Height >> 16), BYTE(Height >> 8),
        BYTE(Height), 8, 2, 0, 0, 0};
    Chunk("IHDR", Header, sizeof(Header));
    Chunk("IDAT", Deflated.data(), Packed);
    Chunk("IEND", nullptr, 0);
    const UBOOL bOk = !Ar->IsError();
    delete Ar;
    return bOk != 0;
}

class UPortRenderDevice : public URenderDevice
{
    DECLARE_CLASS(UPortRenderDevice, URenderDevice, 0x4, UObject)
public:
    // codec 2 is the xbox's xmv, codec 3 the pc's directshow (.avi and .mpg)
    FMovie* GetNewMovie(INT Codec, FString Filename, UBOOL UseSound, INT FrameRate, INT Unknown) override
    {
        if (Codec == 2 || Codec == 3)
            return NewPortMovie(Filename, UseSound);
        return URenderDevice::GetNewMovie(Codec, Filename, UseSound, FrameRate, Unknown);
    }
    FPortRenderInterface* RenderInterface = nullptr;
    FRenderCaps Caps;
    UViewport* LockedViewport = nullptr;
    UBOOL bOpen = 0;
    UBOOL bFrameOpen = 0;
    // the pc's UseVSync (d3ddrv.dll, 0x40d8 of its render device), which the graphics menu turns on and off
    UBOOL UseVSync = 0;

    UPortRenderDevice()
    {
        RenderInterface = new FPortRenderInterface(this);
        Caps.MaxSimultaneousTerrainLayers = 1;
        Caps.PixelShaderVersion = 0;
        Caps.HardwareTL = 1;
        Unknown4C = 1;
    }
    void Destroy() override
    {
        delete RenderInterface;
        RenderInterface = nullptr;
        Super::Destroy();
    }

    UBOOL Init() override
    {
        GConfig->GetBool(GetClass()->GetPathName(), TEXT("UseVSync"), UseVSync);
        // the pc device's filtering settings (d3ddrv.dll, 0x40d0, 0x4138, 0x4140 and 0x413c of its render device),
        // which its SetRes (0x10018c90) puts on every texture stage. Aiwha.ini has them from System.ini's
        // [D3DDrv.D3DRenderDevice]; port: the values here are used only when the section lacks them.
        {
            UBOOL UseTrilinear = 1;
            INT LevelOfAnisotropy = 1;
            FLOAT DefaultTexMipBias = 0.f, DetailTexMipBias = 0.f;
            GConfig->GetBool(GetClass()->GetPathName(), TEXT("UseTrilinear"), UseTrilinear);
            GConfig->GetInt(GetClass()->GetPathName(), TEXT("LevelOfAnisotropy"), LevelOfAnisotropy);
            GConfig->GetFloat(GetClass()->GetPathName(), TEXT("DefaultTexMipBias"), DefaultTexMipBias);
            GConfig->GetFloat(GetClass()->GetPathName(), TEXT("DetailTexMipBias"), DetailTexMipBias);
            port::gfx::Sampling Sampling;
            Sampling.Trilinear = UseTrilinear != 0;
            Sampling.Anisotropy = LevelOfAnisotropy;
            Sampling.DefaultBias = DefaultTexMipBias;
            Sampling.DetailBias = DetailTexMipBias;
            port::gfx::SetSampling(Sampling);
            // ReduceMouseLag (0x40fc): the pc kept the cpu at most one frame ahead of the gpu
            UBOOL ReduceMouseLag = 1;
            GConfig->GetBool(GetClass()->GetPathName(), TEXT("ReduceMouseLag"), ReduceMouseLag);
            if (port::gfx::FramesAheadAvailable())
                port::gfx::SetFramesAhead(ReduceMouseLag ? 1 : 2);
        }
        // the device takes texbem, so distort vision modes use their full shaders as on the xbox
        Unknown60 = 1;
        // particle updates may run on the backend's worker during the tick
        GPortParticleRun = port::gfx::RunJob;
        GPortParticleWait = port::gfx::WaitJobs;
        return 1;
    }
    // as d3ddrv's SetRes (0x10018c90) for what the game sees: the frame is drawn at the new size, full screen or in a
    // window, and the viewport keeps the size (and saves it with bSaveSize). the vsync setting and gamma go with it.
    // port: the size is the frame's, which the window shows scaled to fit; the display's mode is never changed.
    UBOOL SetRes(UViewport* Viewport, INT NewX, INT NewY, UBOOL Fullscreen, INT ColorBytes, UBOOL bSaveSize) override
    {
        if (!bOpen)
        {
            port::gfx::Open(NewX, NewY);
            bOpen = 1;
        }
        else
            port::gfx::Resize(NewX, NewY);
        port::gfx::SetFullscreen(Fullscreen != 0);
        port::gfx::SetVSync(UseVSync != 0);
        Viewport->ResizeViewport(0x10 | (Fullscreen ? 1 : 0), NewX, NewY, bSaveSize);
        UpdateGamma(Viewport);
        return 1;
    }
    void Exit(UViewport* Viewport) override {}
    // the engine flushes when it leaves a level; static meshes never flush their own streams, so their buffers go here
    void Flush(UViewport* Viewport) override
    {
        if (RenderInterface)
            RenderInterface->FlushCaches();
        port::gfx::ReleaseFreed();
    }
    void FlushResource(QWORD CacheId) override
    {
        // the exit purge destroys the device before the textures, and nothing clears GRenDev
        if (RenderInterface)
            RenderInterface->FlushResource(CacheId);
    }
    // as d3ddrv's UpdateGamma (0x10016ac0): the client's Gamma, unless -NOGAMMA. port: it is applied to the frame as
    // it is shown, where the pc set the gamma ramp of the whole display.
    void UpdateGamma(UViewport* Viewport) override
    {
        if (ParseParam(appCmdLine(), TEXT("NOGAMMA")) || !Viewport)
            return;
        UClient* Client = static_cast<UClient*>(Viewport->GetOuter());
        port::gfx::SetGamma(Client->Gamma);
    }
    // the pc put back the display's own ramp (0x100153b0). port: the display's ramp is never changed.
    void RestoreGamma() override {}
    UBOOL VSyncEnabled() override { return UseVSync; }
    // d3ddrv (0x10001700) only keeps the setting for the next SetRes, which the graphics menu makes after it, and
    // SaveRenderDeviceConfig saves it. port: it takes effect at once, in a window as well, where the pc's windowed
    // device always waited for the display; and it is kept as it changes, since UseVSync is not one of this class's
    // config properties for SaveConfig to write.
    void EnableVSync(UBOOL bEnable) override
    {
        UseVSync = bEnable != 0;
        port::gfx::SetVSync(UseVSync != 0);
        GConfig->SetBool(GetClass()->GetPathName(), TEXT("UseVSync"), UseVSync);
    }
    // the levels the graphics menu offers (SupportsFSAALevel): those the backend can multisample the frame with
    INT DoesSupportFSAA(INT Level) override
    {
        return Level == 0 || port::gfx::SupportsSamples(Level) ? Level : 0;
    }
    FRenderInterface* Lock(UViewport* Viewport, BYTE* HitData, INT* HitSize) override
    {
        LockedViewport = Viewport;
        // the client's FSAA level multisamples the frame. port: in a window as well, where the pc took it in full
        // screen only; the port's full screen is a window over the desktop.
        if (Viewport && Viewport->GetOuter())
            port::gfx::SetSamples(static_cast<UClient*>(Viewport->GetOuter())->FSAA);
        RenderInterface->Reset();
        // a split screen view draws into its own part of the window
        RenderInterface->SetViewport(Viewport->Unknown88, Viewport->Unknown8C, Viewport->SizeX, Viewport->SizeY);
        // the game locks more than once per frame, and only the last present ends it
        if (!bFrameOpen)
        {
            // waits for the gpu to finish older frames
            FPortZone Wait(PZ_Present);
            port::gfx::BeginFrame();
            bFrameOpen = 1;
        }
        return RenderInterface;
    }
    void Unlock(FRenderInterface* RI) override {}
    void Present(UViewport* Viewport) override
    {
        if (RenderInterface->Logging() && RenderInterface->DrawCalls)
        {
            fprintf(stderr, "frame %d calls %d\n", RenderInterface->FrameIndex, RenderInterface->DrawCalls);
            RenderInterface->bLogged = true;
        }
        RenderInterface->DrawCalls = 0;
        // a frame whose 2D mostly sits elsewhere than its own blocks put it stays hidden (widescreen re-anchoring)
        FCanvasUtil* CanvasUtil = Viewport && Viewport->Canvas ? Viewport->Canvas->pCanvasUtil : nullptr;
        FPortZone Swap(PZ_Present);
        port::gfx::EndFrame(!(CanvasUtil && CanvasUtil->PortTakeSkip()));
        bFrameOpen = 0;
    }
    // the back buffer as last drawn, at the viewport's size (d3ddrv 0x100157b0)
    void ReadPixels(UViewport* Viewport, FColor* Pixels) override
    {
        int Width = 0, Height = 0;
        port::gfx::BackBufferSize(Width, Height);
        if (!Viewport || !Pixels || Viewport->SizeX != Width || Viewport->SizeY != Height || !port::gfx::ReadBackBuffer(Pixels, Width, Height))
            return;
        for (INT i = 0; i < Width * Height; i++)
            Pixels[i].A = 0xff;
    }
    void SetEmulationMode(INT Mode) override {}
    // three terrain layers a pass when the backend sums them, as the pc reports. port: pixel shader version 0, where
    // the pc reports 14 (d3d8 knows nothing above ps.1.4). with 14 the engine weighs three layers by one map of the
    // heightmap's size, filled from the layers' smaller maps by their nearest texel, whose filtered edges differ from
    // the one layer a pass the port drew before; with 0 each layer keeps its own map, as one layer a pass does, and the
    // sum is the same to within rounding. AIWHA_TERRAIN_LAYERS (1 to 3) and AIWHA_TERRAIN_PS=14 choose otherwise
    FRenderCaps* GetRenderCaps() override
    {
        static const char* const Layers = getenv("AIWHA_TERRAIN_LAYERS");
        static const char* const Shaders = getenv("AIWHA_TERRAIN_PS");
        const INT Most = port::gfx::MaxTerrainLayers();
        Caps.MaxSimultaneousTerrainLayers = Layers && *Layers ? Clamp(atoi(Layers), 1, Most) : Most;
        Caps.PixelShaderVersion = Caps.MaxSimultaneousTerrainLayers >= 3 && Shaders && atoi(Shaders) == 14 ? 14 : 0;
        return &Caps;
    }
    // the shot command and its key: the frame last drawn, without the gamma it is shown with, as the pc's screenshot of
    // its back buffer was. port: a png in the user's folder, ScreenShots/Shot00000.png and on (or the name given to
    // shot), where the pc wrote a bmp beside the game.
    void TakeScreenshot(const TCHAR* Name, UViewport* Viewport, INT Width, INT Height) override
    {
        int FrameW = 0, FrameH = 0;
        port::gfx::BackBufferSize(FrameW, FrameH);
        if (FrameW <= 0 || FrameH <= 0)
            return;
        std::vector<BYTE> Pixels(static_cast<size_t>(FrameW) * FrameH * 4);
        if (!port::gfx::ReadBackBuffer(Pixels.data(), FrameW, FrameH))
            return;
        // the user's folder is the one Out is in
        FString Folder = GOutDir;
        while (Folder.Len() && (Folder.Right(1) == TEXT("/") || Folder.Right(1) == TEXT("\\")))
            Folder = Folder.Left(Folder.Len() - 1);
        const INT Slash = Max(Folder.InStr(TEXT("/"), 1), Folder.InStr(TEXT("\\"), 1));
        Folder = (Slash >= 0 ? Folder.Left(Slash + 1) : FString()) + TEXT("ScreenShots/");
        GFileManager->MakeDirectory(*Folder, 1);
        // a name given to shot stays a plain file name
        FString Base;
        for (const TCHAR* At = Name; At && *At; At++)
            if (appIsAlnum(*At) || *At == '_' || *At == '-')
                Base += FString::Printf(TEXT("%c"), *At);
        if (!Base.Len())
            Base = TEXT("Shot");
        static INT Next = 0;
        FString Path;
        for (; Next < 100000; Next++)
        {
            Path = Folder + FString::Printf(TEXT("%s%05i.png"), *Base, Next);
            if (GFileManager->FileSize(*Path) < 0)
                break;
        }
        Next++;
        if (WriteScreenshotPng(*Path, FrameW, FrameH, Pixels.data()))
            GLog->Logf(TEXT("Screenshot: %s"), *Path);
        else
            GLog->Logf(TEXT("Screenshot: could not write %s"), *Path);
    }
    UBOOL SupportsTextureFormat(BYTE Format) override { return 1; }
};

IMPLEMENT_CLASS(UPortRenderDevice, PortDrv)

UViewport* LockedViewportOf(UPortRenderDevice* Device)
{
    return Device ? Device->LockedViewport : nullptr;
}

void FPortRenderInterface::Reset()
{
    FrameIndex++;
    // the sampling profiler's last few seconds, logged from the game thread
    char Report[8192];
    if (PortProfileReport(Report, sizeof(Report)))
    {
        // one log line per thread
        for (char* Line = strtok(Report, "\n"); Line; Line = strtok(nullptr, "\n"))
            GLog->Logf(TEXT("%s"), Line);
    }
    // one line for each frame over 60 ms since the last time
    if (PortProfileSpikeReport(Report, sizeof(Report)))
    {
        for (char* Line = strtok(Report, "\n"); Line; Line = strtok(nullptr, "\n"))
            GLog->Logf(TEXT("%s"), Line);
    }
    // every 30 s, who the game thread's time in the tagged zones went to
    static char TagReport[16384];
    if (PortProfileTagReport(TagReport, sizeof(TagReport), [](int Index) -> const char* {
            // a script native's tag is minus its index
            if (Index < 0)
                return -Index < MAX_NATIVES && GPortNativeNames[-Index] ? GPortNativeNames[-Index] : "?";
            FNameEntry* Entry = Index < FName::GetMaxNames() ? FName::GetEntry(Index) : nullptr;
            return Entry ? Entry->Name : "?";
        }))
    {
        for (char* Line = strtok(TagReport, "\n"); Line; Line = strtok(nullptr, "\n"))
            GLog->Logf(TEXT("%s"), Line);
    }
    bPrecaching = false;
    State = FState();
    State.Transforms[0] = State.Transforms[1] = State.Transforms[2] = FMatrix::Identity;
    Stack.clear();
    HwSaves.clear();
    Views.clear();
    Indices = nullptr;
    IndexGpu = nullptr;
}

UBOOL FPortRenderInterface::SetRenderTarget(FRenderTarget* RenderTarget, UBOOL bOwnDepthBuffer)
{
    void* Target = nullptr;
    if (RenderTarget && Device->LockedViewport && RenderTarget != &Device->LockedViewport->RenderTarget)
        Target = TargetHandle(RenderTarget);
    State.Target = Target;
    port::gfx::SetRenderTarget(Target);
    State.ViewX = State.ViewY = 0;
    // the locked viewport's own target is its part of the window when the screen is split
    if (RenderTarget && !Target && Device->LockedViewport)
    {
        UViewport* Viewport = Device->LockedViewport;
        SetViewport(Viewport->Unknown88, Viewport->Unknown8C, Viewport->SizeX, Viewport->SizeY);
    }
    else if (RenderTarget)
    {
        State.ViewW = RenderTarget->GetWidth();
        State.ViewH = RenderTarget->GetHeight();
        port::gfx::SetViewport(0, 0, State.ViewW, State.ViewH);
    }
    return 1;
}

// as d3ddrv's SetCubeRenderTarget (0x1001be90): draws go into one face of a dynamic cube map, with the cube map's own
// depth, until the next SetRenderTarget. the faces drawn are what the cube map samples from then on.
UBOOL FPortRenderInterface::SetCubeRenderTarget(FDynamicCubemap* Cubemap, INT Face, INT Unknown)
{
    // FDynamicCubemap (UnTex.cpp) derives from FCubemap alone, so the pointer is the cube map's
    FCubemap* Cube = reinterpret_cast<FCubemap*>(Cubemap);
    if (!Cube || Face < 0 || Face > 5)
        return 0;
    void*& Handle = CubeTargets[Cube->GetCacheId()];
    if (!Handle)
        Handle = port::gfx::CreateCubeRenderTarget(Cube->GetWidth());
    if (!Handle)
        return 0;
    State.Target = Handle;
    port::gfx::SetCubeRenderTargetFace(Handle, Face);
    State.ViewX = State.ViewY = 0;
    State.ViewW = State.ViewH = Cube->GetWidth();
    port::gfx::SetViewport(0, 0, State.ViewW, State.ViewH);
    return 1;
}

void* FPortRenderInterface::TargetHandle(FBaseTexture* Target)
{
    void*& Handle = RenderTargets[Target->GetCacheId()];
    // the frame targets keep their cache id when the screen size changes
    std::pair<INT, INT>& Size = RenderTargetSizes[Target->GetCacheId()];
    const std::pair<INT, INT> Wanted(Target->GetWidth(), Target->GetHeight());
    if (!Handle)
        Handle = CreateRenderTarget(Wanted.first, Wanted.second);
    else if (Size != Wanted)
        port::gfx::ResizeRenderTarget(Handle, Wanted.first, Wanted.second);
    Size = Wanted;
    return Handle;
}

const BYTE* FPortRenderInterface::CachedStream(FVertexStream* Stream)
{
    FCachedBytes& Cached = StreamCache[Stream->GetCacheId()];
    if (Cached.Revision != Stream->GetRevision())
    {
        Cached.Bytes.resize(Stream->GetSize());
        Stream->GetStreamData(Cached.Bytes.data());
        Cached.Revision = Stream->GetRevision();
    }
    return Cached.Bytes.data();
}

void FPortRenderInterface::SetStreams(FVertexStream** Streams, INT NumStreams, bool bDynamic)
{
    FPortZone Zone(PZ_SetStreams);
    Views.clear();
    DynamicUsed = 0;
    for (INT i = 0; i < NumStreams; i++)
    {
        Views.emplace_back();
        FStreamView& View = Views.back();
        ReadLayout(Streams[i], View);
        if (bDynamic || !Streams[i]->GetCacheId() || Streams[i]->HintDynamic())
        {
            // a backend with frame memory gets the vertices written there, drawn without another copy; skinning
            // meanwhile may run on another core
            const INT Size = Streams[i]->GetSize();
            BYTE* Direct = !View.PackedNormal() && Size > 0 ? static_cast<BYTE*>(port::gfx::FrameAlloc(Size)) : nullptr;
            if (Direct)
            {
                GPortSkinAlloc = [](INT Bytes) { return port::gfx::FrameAlloc(Bytes); };
                GPortSkinRun = port::gfx::RunJob;
                { FPortZone Zone(PZ_DynamicCopy); Streams[i]->GetStreamData(Direct); }
                GPortSkinAlloc = nullptr;
                GPortSkinRun = nullptr;
                View.Data = Direct;
                View.Gpu = port::gfx::Stream();
                View.Gpu.Stride = View.GpuStride();
                View.Gpu.Data = Direct;
                View.Gpu.Bytes = Size;
                View.Gpu.FrameData = true;
                continue;
            }
            // the copies are kept between draws: a new one each draw was an allocation, a clear and a free
            if (DynamicUsed == DynamicCopies.size())
                DynamicCopies.emplace_back();
            std::vector<BYTE>& Copy = DynamicCopies[DynamicUsed++];
            // grown only: a resize up zero fills bytes the copy overwrites at once
            if (Copy.size() < static_cast<size_t>(Streams[i]->GetSize()))
                Copy.resize(Streams[i]->GetSize());
            { FPortZone Zone(PZ_DynamicCopy); Streams[i]->GetStreamData(Copy.data()); }
            SetTransient(View, Copy.data(), Streams[i]->GetSize());
        }
        else
        {
            View.Source = Streams[i];
            View.Gpu.Buffer = KeptStream(Streams[i], View);
            View.Gpu.Stride = View.GpuStride();
        }
    }
}

// cpu bytes the backend copies for one draw
void FPortRenderInterface::SetTransient(FStreamView& View, const BYTE* Data, INT Bytes)
{
    View.Data = Data;
    View.Gpu = port::gfx::Stream();
    View.Gpu.Stride = View.GpuStride();
    if (View.PackedNormal())
    {
        GpuBytes(Data, Bytes, View, View.Converted);
        View.Gpu.Data = View.Converted.data();
        View.Gpu.Bytes = static_cast<int>(View.Converted.size());
    }
    else
    {
        View.Gpu.Data = Data;
        View.Gpu.Bytes = Bytes;
    }
}

// the backend's copy of a stream, made again when the stream's revision moves
void* FPortRenderInterface::KeptStream(FVertexStream* Stream, const FStreamView& View)
{
    FKeptBuffer& Kept = GpuStreams[Stream->GetCacheId()];
    if (Kept.Revision != Stream->GetRevision() || !Kept.Buffer)
    {
        std::vector<BYTE> Bytes(Stream->GetSize());
        Stream->GetStreamData(Bytes.data());
        std::vector<BYTE> Converted;
        GpuBytes(Bytes.data(), static_cast<INT>(Bytes.size()), View, Converted);
        if (Kept.Buffer)
            port::gfx::DestroyBuffer(Kept.Buffer);
        Kept.Buffer = port::gfx::CreateBuffer(Converted.data(), static_cast<int>(Converted.size()));
        Kept.Revision = Stream->GetRevision();
    }
    return Kept.Buffer;
}

INT FPortRenderInterface::SetVertexStreams(EVertexShader Shader, FVertexStream** Streams, INT NumStreams)
{
    SetStreams(Streams, NumStreams, false);
    return 0;
}

void FPortRenderInterface::FlushResource(QWORD CacheId)
{
    auto Texture = TextureCache.find(CacheId);
    if (Texture != TextureCache.end())
    {
        for (FFastTexture& Fast : FastTextures)
            Fast = FFastTexture();
        if (Texture->second.Handle)
            DestroyTexture(Texture->second.Handle);
        TextureCache.erase(Texture);
    }
    auto Target = RenderTargets.find(CacheId);
    if (Target != RenderTargets.end())
    {
        if (Target->second)
        {
            if (State.Target == Target->second)
                State.Target = nullptr;
            for (auto& Saved : Stack)
                if (Saved.Target == Target->second)
                    Saved.Target = nullptr;
            port::gfx::DestroyRenderTarget(Target->second);
        }
        RenderTargets.erase(Target);
        RenderTargetSizes.erase(CacheId);
    }
    const auto Cube = CubeTargets.find(CacheId);
    if (Cube != CubeTargets.end())
    {
        if (Cube->second)
        {
            if (State.Target == Cube->second)
                State.Target = nullptr;
            for (auto& Saved : Stack)
                if (Saved.Target == Cube->second)
                    Saved.Target = nullptr;
            port::gfx::DestroyRenderTarget(Cube->second);
        }
        CubeTargets.erase(Cube);
    }
    StreamCache.erase(CacheId);
    IndexCache.erase(CacheId);
    for (std::unordered_map<QWORD, FKeptBuffer>* Kept : {&GpuStreams, &GpuIndices})
    {
        auto Found = Kept->find(CacheId);
        if (Found != Kept->end())
        {
            if (Found->second.Buffer)
                port::gfx::DestroyBuffer(Found->second.Buffer);
            Kept->erase(Found);
        }
    }
    HwPrograms.erase(CacheId);
}

// as d3ddrv's Flush (0x100168f0), which frees every resource it holds: the textures go too, so a new texture detail
// setting shows on the next upload. their mips are read again from the packages, whose loaders are kept; a mip
// that cannot be read leaves the texture out, as at any upload. the translated hardware shaders stay, as nothing in
// them depends on a setting, and render targets stay, as the engine draws into them before reading them
void FPortRenderInterface::FlushCaches()
{
    for (auto& Entry : TextureCache)
        if (Entry.second.Handle)
            DestroyTexture(Entry.second.Handle);
    TextureCache.clear();
    for (FFastTexture& Fast : FastTextures)
        Fast = FFastTexture();
    for (std::unordered_map<QWORD, FKeptBuffer>* Kept : {&GpuStreams, &GpuIndices})
    {
        for (auto& Entry : *Kept)
            if (Entry.second.Buffer)
                port::gfx::DestroyBuffer(Entry.second.Buffer);
        Kept->clear();
    }
    StreamCache.clear();
    IndexCache.clear();
    for (auto& Entry : HwInputsCache)
        if (Entry.second.Buffer)
            port::gfx::DestroyBuffer(Entry.second.Buffer);
    HwInputsCache.clear();
    HwInputsCacheBytes = 0;
}

INT FPortRenderInterface::SetDynamicStream(EVertexShader Shader, FVertexStream* Stream)
{
    SetStreams(&Stream, 1, true);
    return 0;
}

// a program stays null when its text uses something the translator does not handle, and the stand-in draws instead
FCachedHwProgram& FPortRenderInterface::GetHwProgram(UHardwareShader* Shader)
{
    // keyed by the resource, not the object, so a shader freed at a level change never hands its program to a new one
    FCachedHwProgram& Cached = HwPrograms[Shader->VertexShader->CacheId];
    if (Cached.Revision == Shader->VertexShader->GetRevision())
        return Cached;
    void* Program = nullptr;
    // the pc driver takes its macros from this engine setting
    UHardwareShaderMacros* Macros = GEngine ? Cast<UHardwareShaderMacros>(GEngine->HBumpShaderMacros) : nullptr;
    unsigned CubeStages = 0;
    for (INT i = 0; i < 4; i++)
    {
        FBaseTexture* Base = Shader->Textures[i] ? Shader->Textures[i]->GetRenderInterface() : nullptr;
        if (Base && Base->GetCubemapInterface())
            CubeStages |= 1u << i;
    }
    // the registers fed vertex colours, which a backend may read in d3d's byte order
    unsigned ColorInputs = 0;
    for (INT i = 0; i < Min(Shader->StreamMapping.Num(), 16); i++)
    {
        if (Shader->StreamMapping[i] == FVF_Diffuse || Shader->StreamMapping[i] == FVF_Specular)
            ColorInputs |= 1u << i;
    }
    // the pc's texts, as its driver assembles them (d3ddrv 0x1002f3a0 and 0x1002c900). the files hold xbox ones as well.
    const TCHAR* MacroText = Macros ? *Macros->Macros : "";
    if (Shader->StreamMapping.Num() > 0)
        Program = port::gfx::CreateHwProgram(*Shader->VertexShaderText, *Shader->PixelShaderText, MacroText, CubeStages, ColorInputs);
    if (getenv("AIWHA_TEX_LOG"))
        fprintf(stderr, "hwshader %s %s\n", Shader->GetName(), Program ? "translated" : "stand-in");
    Cached.Revision = Shader->VertexShader->GetRevision();
    Cached.Program = Program;
    Cached.CubeStages = CubeStages;
    return Cached;
}

// each input register straight from a stream: floats, colours as bytes, and packed normals from the unpacked copy in
// the backend's stream; other packed types need the built rows
bool FPortRenderInterface::HwStreamInputs(INT First)
{
    if (!port::gfx::SupportsHwStreams() || Views.size() > port::gfx::MaxStreams)
        return false;
    UHardwareShader* Shader = State.Hardware;
    const INT Mapped = Min(Shader->StreamMapping.Num(), 16);
    for (INT Register = 0; Register < HwInputsPerVertex; Register++)
    {
        port::gfx::HwInput& In = HwDirectInputs[Register];
        In = port::gfx::HwInput();
        if (Register >= Mapped)
            continue;
        In.Constant[3] = 1.f;
        const BYTE Function = Shader->StreamMapping[Register];
        if (Function >= 16)
            continue;
        for (size_t v = 0; v < Views.size(); v++)
        {
            const FStreamView& View = Views[v];
            if (View.Offsets[Function] == -1 || (!View.Gpu.Buffer && !View.Gpu.Data))
                continue;
            switch (View.Types[Function])
            {
            case CT_Float1: In.Components = 1; In.Offset = View.Offsets[Function]; break;
            case CT_Float2: In.Components = 2; In.Offset = View.Offsets[Function]; break;
            case CT_Float3: In.Components = 3; In.Offset = View.Offsets[Function]; break;
            case CT_Float4: In.Components = 4; In.Offset = View.Offsets[Function]; break;
            case CT_PackedNormal: In.Components = 3; In.Offset = View.GpuNormal(); break;
            case CT_Color: In.Components = 4; In.Bytes = true; In.Offset = View.Offsets[Function]; break;
            default: return false;
            }
            In.Stream = static_cast<int>(v);
            break;
        }
    }
    HwDirectStreamCount = static_cast<INT>(Views.size());
    for (INT v = 0; v < HwDirectStreamCount; v++)
        HwDirectStreams[v] = Views[v].Gpu;
    HwDirectFirst = First;
    return true;
}

void FPortRenderInterface::BuildHwInputs(INT First, INT Count)
{
    FPortZone Zone(PZ_HwInputs);
    UHardwareShader* Shader = State.Hardware;
    // rows as wide as the program reads, so the backend needs no padded copy
    const INT Mapped = Min(Shader->StreamMapping.Num(), 16);
    HwInputsPerVertex = Max(Mapped, Min(port::gfx::HwProgramInputCount(State.HwProgram), 16));
    HwInputData = HwInputs.data();
    HwInputBuffer = nullptr;
    bHwDirect = HwStreamInputs(First);
    if (bHwDirect)
        return;
    // the rows below read the streams, which a job may still be writing
    port::gfx::WaitJobs();

    // only kept streams give the same inputs every time; a view refilled for one draw has no kept buffer
    FHwInputsKey Key;
    memset(&Key, 0, sizeof(Key));
    bool bCacheable = Views.size() <= 4;
    for (size_t i = 0; i < Views.size() && bCacheable; i++)
    {
        if (!Views[i].Source || !Views[i].Gpu.Buffer)
            bCacheable = false;
        else
        {
            Key.Sources[i] = Views[i].Source;
            Key.Revisions[i] = Views[i].Source->GetRevision();
        }
    }
    if (FrameIndex - HwInputsSweepFrame > 1000)
    {
        HwInputsSweepFrame = FrameIndex;
        for (auto It = HwInputsCache.begin(); It != HwInputsCache.end();)
        {
            if (FrameIndex - It->second.LastFrame > 1000)
            {
                HwInputsCacheBytes -= It->second.Inputs.size() * sizeof(float);
                if (It->second.Buffer)
                    port::gfx::DestroyBuffer(It->second.Buffer);
                It = HwInputsCache.erase(It);
            }
            else
                ++It;
        }
    }
    if (bCacheable)
    {
        Key.Shader = Shader;
        Key.First = First;
        Key.Count = Count;
        auto Found = HwInputsCache.find(Key);
        if (Found != HwInputsCache.end())
        {
            Found->second.LastFrame = FrameIndex;
            HwInputData = Found->second.Inputs.data();
            HwInputBuffer = Found->second.Buffer;
            return;
        }
    }

    // grown only, as every row is written below; the cache takes the used part
    const size_t HwFloats = static_cast<size_t>(Count) * HwInputsPerVertex * 4;
    if (HwInputs.size() < HwFloats)
        HwInputs.resize(HwFloats);
    HwInputData = HwInputs.data();
    for (FStreamView& View : Views)
    {
        if (!View.Data && View.Source)
            View.Data = CachedStream(View.Source);
    }
    // each register reads from the first stream that has its component; found once, then copied in one loop per
    // register
    const INT Step = HwInputsPerVertex * 4;
    for (INT Register = 0; Register < HwInputsPerVertex; Register++)
    {
        float* Row = HwInputs.data() + Register * 4;
        // registers past the mapping are padding the program reads as zero
        if (Register >= Mapped)
        {
            for (INT i = 0; i < Count; i++, Row += Step)
                Row[0] = Row[1] = Row[2] = Row[3] = 0.f;
            continue;
        }
        const BYTE Function = Shader->StreamMapping[Register];
        const FStreamView* From = nullptr;
        for (const FStreamView& View : Views)
        {
            if (View.Data && Function < 16 && View.Offsets[Function] != -1)
            {
                From = &View;
                break;
            }
        }
        float* Out = HwInputs.data() + Register * 4;
        if (!From)
        {
            for (INT i = 0; i < Count; i++, Out += Step)
            {
                Out[0] = Out[1] = Out[2] = 0.f;
                Out[3] = 1.f;
            }
            continue;
        }
        const INT Stride = From->Stride;
        const BYTE* Base = From->Data + static_cast<size_t>(First) * Stride + From->Offsets[Function];
        switch (From->Types[Function])
        {
        case CT_Float4:
            for (INT i = 0; i < Count; i++, Out += Step, Base += Stride)
                memcpy(Out, Base, 16);
            break;
        case CT_Float3:
            for (INT i = 0; i < Count; i++, Out += Step, Base += Stride)
            {
                memcpy(Out, Base, 12);
                Out[3] = 1.f;
            }
            break;
        case CT_Float2:
            for (INT i = 0; i < Count; i++, Out += Step, Base += Stride)
            {
                memcpy(Out, Base, 8);
                Out[2] = 0.f;
                Out[3] = 1.f;
            }
            break;
        case CT_Float1:
            for (INT i = 0; i < Count; i++, Out += Step, Base += Stride)
            {
                memcpy(Out, Base, 4);
                Out[1] = Out[2] = 0.f;
                Out[3] = 1.f;
            }
            break;
        case CT_PackedNormal:
            // the xbox unpacks these in the vertex fetch
            for (INT i = 0; i < Count; i++, Out += Step, Base += Stride)
            {
                FPackedNormal Packed;
                memcpy(&Packed.Packed, Base, 4);
                const FVector N = Packed.Unpack();
                Out[0] = N.X;
                Out[1] = N.Y;
                Out[2] = N.Z;
                Out[3] = 1.f;
            }
            break;
        default:
            for (INT i = 0; i < Count; i++, Out += Step, Base += Stride)
            {
                Out[0] = Base[2] * (1.f / 255.f);
                Out[1] = Base[1] * (1.f / 255.f);
                Out[2] = Base[0] * (1.f / 255.f);
                Out[3] = Base[3] * (1.f / 255.f);
            }
            break;
        }
    }

    // kept up to 24 MB; past that the inputs are built each draw as before
    const size_t Bytes = HwFloats * sizeof(float);
    if (bCacheable && HwInputsCacheBytes + Bytes <= 24u * 1024 * 1024)
    {
        FHwInputsCache& Entry = HwInputsCache[Key];
        Entry.Inputs.assign(HwInputs.begin(), HwInputs.begin() + HwFloats);
        Entry.LastFrame = FrameIndex;
        Entry.Buffer = port::gfx::CreateBuffer(Entry.Inputs.data(), static_cast<int>(Bytes));
        HwInputsCacheBytes += Bytes;
        HwInputData = Entry.Inputs.data();
        HwInputBuffer = Entry.Buffer;
    }
}

// matrices fill four registers as transposed rows; the numbering is the SDK's EVC list
void FPortRenderInterface::FillHwConstants(port::gfx::HwDrawState& Hw)
{
    const FMatrix& LocalToWorld = State.Transforms[TT_LocalToWorld];
    const FMatrix& WorldToCamera = State.Transforms[TT_WorldToCamera];
    const FMatrix& CameraToScreen = State.Transforms[TT_CameraToScreen];
    const FMatrix CameraToWorld = WorldToCamera.Inverse();
    const FVector Eye(CameraToWorld.M[3][0], CameraToWorld.M[3][1], CameraToWorld.M[3][2]);
    // 0x0025b796: the level time wrapped to two minutes
    const FLOAT Time = fmodf(GUnknown462110, 120.f);
    const FMatrix WorldToObject = LocalToWorld.Inverse();
    AActor* CurrentActor = GCubemapManager ? GCubemapManager->CurrentActor : nullptr;
    const FDynamicLight* FirstLight = State.NumLights > 0 ? State.Lights[0] : nullptr;

    memset(Hw.VertexConstants, 0, sizeof(Hw.VertexConstants));
    const auto SetVector = [&](INT Register, FLOAT X, FLOAT Y, FLOAT Z, FLOAT W)
    {
        float* Out = &Hw.VertexConstants[Register * 4];
        Out[0] = X;
        Out[1] = Y;
        Out[2] = Z;
        Out[3] = W;
    };
    const auto SetMatrix = [&](INT Register, const FMatrix& M)
    {
        for (INT Row = 0; Row < 4 && Register + Row < 96; Row++)
            SetVector(Register + Row, M.M[0][Row], M.M[1][Row], M.M[2][Row], M.M[3][Row]);
    };

    // follows 0x0025b71f, the xbox driver's constant fill
    for (INT i = 0; i < 96; i++)
    {
        const FSConstantsInfo& Info = HwConstants.VS[i];
        const BYTE Type = Info.Type;
        if (Type >= 14 && Type <= 25)
        {
            const INT Slot = (Type - 14) / 3;
            const INT Kind = (Type - 14) % 3;
            const FDynamicLight* Light = Slot < State.NumLights ? State.Lights[Slot] : nullptr;
            if (!Light || !Light->Actor)
            {
                if (Kind == 1)
                    SetVector(i, 0.f, 0.f, 0.f, 0.f);
                else
                    SetVector(i, 1e7f, 1e7f, 1e7f, 0.f);
                continue;
            }
            const bool bSun = Light->Actor->LightEffect == 0x13;
            if (Kind == 0)
            {
                FVector World = Light->Position;
                if (bSun)
                    World = FVector(LocalToWorld.M[3][0], LocalToWorld.M[3][1], LocalToWorld.M[3][2]) - Light->Direction * 65365.f;
                const FVector Local = WorldToObject.TransformFVector(World);
                SetVector(i, Local.X, Local.Y, Local.Z, 1.f);
            }
            else if (Kind == 1)
            {
                const bool bChanging = (CurrentActor && !CurrentActor->bStatic) || Light->Dynamic || Light->Changed;
                const FLOAT Scale = 2.f * Light->Alpha;
                SetVector(i, Light->Color.X * Scale, Light->Color.Y * Scale, Light->Color.Z * Scale, bChanging ? 0.f : 1.f);
            }
            else if (bSun)
                SetVector(i, 1e-8f, 1e-8f, Light->Radius - Light->InnerRadius, 1.f);
            else
            {
                const FLOAT AxisX = FVector(LocalToWorld.M[0][0], LocalToWorld.M[0][1], LocalToWorld.M[0][2]).Size();
                const FLOAT Range = AxisX / (Light->Radius - Light->InnerRadius);
                SetVector(i, Range, Range, Light->InnerRadius, 1.f);
            }
            continue;
        }
        switch (Type)
        {
        case 2: SetMatrix(i, WorldToCamera * CameraToScreen); i += 3; break;
        case 3: SetMatrix(i, LocalToWorld * WorldToCamera * CameraToScreen); i += 3; break;
        case 4: SetMatrix(i, LocalToWorld); i += 3; break;
        case 5: SetMatrix(i, CameraToWorld); i += 3; break;
        case 6: SetMatrix(i, WorldToCamera); i += 3; break;
        case 7: SetMatrix(i, WorldToObject); i += 3; break;
        case 8: SetVector(i, Time, Time, Time, 1.f); break;
        case 9:
        case 10:
        case 11:
        {
            const FLOAT Rate = Info.Value.X != 0.f ? Info.Value.X : 1.f;
            const FLOAT V = Type == 9 ? cosf(Rate * Time) : Type == 10 ? sinf(Rate * Time) : tanf(Rate * Time);
            SetVector(i, V, V, V, V);
            break;
        }
        case 12: SetVector(i, Eye.X, Eye.Y, Eye.Z, 1.f); break;
        case 13: SetVector(i, cosf(Time) * 500.f, sinf(Time) * 500.f, 0.f, 1.f); break;
        case 26: SetVector(i, State.Ambient.R / 127.5f, State.Ambient.G / 127.5f, State.Ambient.B / 127.5f, 2.f); break;
        case 27:
        {
            // three random numbers shared by every flicker constant, rolled once per level tick
            static FLOAT LastTick = -1.f, RollA = 0.f, RollB = 0.f, RollC = 0.f;
            if (GUnknown462110 != LastTick)
            {
                LastTick = GUnknown462110;
                RollA = appFrand();
                RollB = appFrand();
                RollC = appFrand();
            }
            const FLOAT Threshold = Info.Value.X;
            const FLOAT Amount = Info.Value.Y;
            const auto Flicker = [&](FLOAT Test, FLOAT Roll) { return Test <= Threshold ? 1.f : Amount * Roll + (1.f - Amount); };
            SetVector(i, Flicker(RollA, RollC), Flicker(RollB, RollA), Flicker(RollC, RollB), 1.f);
            break;
        }
        case 28:
            if (FirstLight && FirstLight->Actor && FirstLight->Actor->LightCone)
                SetVector(i, FirstLight->Direction.X, FirstLight->Direction.Y, FirstLight->Direction.Z, 1.f);
            else
                SetVector(i, 1.f, 0.f, 0.f, 1.f);
            break;
        case 29:
            if (FirstLight && FirstLight->Actor && FirstLight->Actor->LightCone)
            {
                const FLOAT Cone = 1.f - FirstLight->Actor->LightCone * 0.0009766f;
                const FLOAT CosCone = Cone * Cone * 1.075f;
                const FLOAT Falloff = CosCone * 0.1f;
                SetVector(i, CosCone, Falloff, 1.f / Falloff, 1.f);
            }
            else
                SetVector(i, 0.f, 0.f, 0.f, 1.f);
            break;
        case 30:
            if (CurrentActor)
                SetVector(i, CurrentActor->DrawScale3D.X, CurrentActor->DrawScale3D.Y, CurrentActor->DrawScale3D.Z, 0.f);
            else
                SetVector(i, FVector(LocalToWorld.M[0][0], LocalToWorld.M[0][1], LocalToWorld.M[0][2]).Size(),
                    FVector(LocalToWorld.M[1][0], LocalToWorld.M[1][1], LocalToWorld.M[1][2]).Size(),
                    FVector(LocalToWorld.M[2][0], LocalToWorld.M[2][1], LocalToWorld.M[2][2]).Size(), 1.f);
            break;
        case 31:
        {
            const FLOAT Inverse = 1.f / (State.FogEnd - State.FogStart);
            SetVector(i, State.FogStart, State.FogEnd, State.FogEnd * Inverse, Inverse);
            break;
        }
        case 32: SetMatrix(i, LocalToWorld * WorldToCamera); i += 3; break;
        case 33:
        {
            const FVector Local = WorldToObject.TransformFVector(Eye);
            SetVector(i, Local.X, Local.Y, Local.Z, 1.f);
            break;
        }
        case 34:
        {
            const FLOAT Angle = Info.Value.X * Time;
            SetVector(i, cosf(Angle), -sinf(Angle), 0.f, 0.f);
            if (i + 1 < 96)
                SetVector(i + 1, sinf(Angle), cosf(Angle), 0.f, 0.f);
            i += 1;
            break;
        }
        default: SetVector(i, Info.Value.X, Info.Value.Y, Info.Value.Z, Info.Value.W); break;
        }
    }
    for (INT i = 0; i < 8; i++)
    {
        const FPlane& Value = HwConstants.PS[i].Value;
        float* Out = &Hw.PixelConstants[i * 4];
        Out[0] = Value.X;
        Out[1] = Value.Y;
        Out[2] = Value.Z;
        Out[3] = Value.W;
    }
}

INT FPortRenderInterface::SetIndexBuffer(FIndexBuffer* IndexBuffer, INT BaseIndex)
{
    BaseVertex = BaseIndex;
    IndexGpu = nullptr;
    if (!IndexBuffer)
    {
        Indices = nullptr;
        return 0;
    }
    FCachedBytes& Cached = IndexCache[IndexBuffer->GetCacheId()];
    const bool bChanged = Cached.Revision != IndexBuffer->GetRevision() || !IndexBuffer->GetCacheId();
    if (bChanged)
    {
        Cached.Bytes.resize(IndexBuffer->GetSize());
        IndexBuffer->GetContents(Cached.Bytes.data());
        Cached.Revision = IndexBuffer->GetRevision();
    }
    Indices = Cached.Bytes.data();
    IndexSize = IndexBuffer->GetIndexSize();
    if (IndexBuffer->GetCacheId())
    {
        FKeptBuffer& Kept = GpuIndices[IndexBuffer->GetCacheId()];
        if (bChanged || Kept.Revision != Cached.Revision || !Kept.Buffer)
        {
            if (Kept.Buffer)
                port::gfx::DestroyBuffer(Kept.Buffer);
            Kept.Buffer = port::gfx::CreateBuffer(Cached.Bytes.data(), static_cast<int>(Cached.Bytes.size()));
            Kept.Revision = Cached.Revision;
        }
        IndexGpu = Kept.Buffer;
    }
    return 0;
}

INT FPortRenderInterface::SetDynamicIndexBuffer(FIndexBuffer* IndexBuffer, INT BaseIndex)
{
    BaseVertex = BaseIndex;
    IndexGpu = nullptr;
    DynamicIndices.resize(IndexBuffer->GetSize());
    IndexBuffer->GetContents(DynamicIndices.data());
    Indices = DynamicIndices.data();
    IndexSize = IndexBuffer->GetIndexSize();
    return 0;
}

// which stream feeds each input of the vertex program. a later stream overrides an earlier one.
void FPortRenderInterface::FillGeometry(port::gfx::Geometry& G)
{
    using namespace port::gfx;
    const FFlatMaterial& M = State.Material;
    G.NumStreams = Min(static_cast<INT>(Views.size()), MaxStreams);
    // combiner inputs on different sets (the geo briefing cliffs: sand on the second set over rock on the first): the
    // vertex program swaps in the second set where one input wants it. the sets often come in separate streams.
    UVSplit = 0;
    if (M.CombineOp >= 0 && (M.UVSource != M.UV2Source || (M.Outer && M.UVSource != M.OuterSource)))
    {
        bool bSet0 = false, bSet1 = false;
        for (INT i = 0; i < G.NumStreams; i++)
        {
            bSet0 |= Views[i].Offsets[FVF_TexCoord0] != -1;
            bSet1 |= Views[i].Offsets[FVF_TexCoord1] != -1;
        }
        if (bSet0 && bSet1)
            UVSplit = (M.UVSource == 1 ? 1 : 0) | (M.UV2Source == 1 ? 2 : 0) | (M.Outer && M.OuterSource == 1 ? 4 : 0);
    }
    for (INT i = 0; i < G.NumStreams; i++)
    {
        const FStreamView& View = Views[i];
        G.Streams[i] = View.Gpu;
        const auto Set = [&](Attrib Input, AttribType Type, INT Offset) { G.Attribs[Input] = { Type, i, Offset }; };
        if (View.Offsets[FVF_Position] != -1)
            Set(AttribPosition, AttribType::Float3, View.Offsets[FVF_Position]);
        if (View.GpuNormal() != -1)
            Set(AttribNormal, AttribType::Float3, View.GpuNormal());
        const INT BaseUV = UVSplit ? FVF_TexCoord0 : FVF_TexCoord0 + M.UVSource;
        if (BaseUV < 16 && View.Offsets[BaseUV] != -1)
            Set(AttribUV, AttribType::Float2, View.Offsets[BaseUV]);
        if (State.Material.bStaticProjector && View.Offsets[FVF_TexCoord0] != -1)
            Set(AttribProjector, AttribType::Float3, View.Offsets[FVF_TexCoord0]);
        if (View.Offsets[FVF_TexCoord1] != -1)
            Set(AttribUV2, AttribType::Float2, View.Offsets[FVF_TexCoord1]);
        if (View.Offsets[FVF_Diffuse] != -1)
            Set(AttribDiffuse, AttribType::Color, View.Offsets[FVF_Diffuse]);
        if (View.Offsets[FVF_Specular] != -1)
            Set(AttribSpecular, AttribType::Color, View.Offsets[FVF_Specular]);
    }
}

namespace {

// a generated vector from the texture coordinate source as 0x0026d61c sets up texgen. generated vectors are taken as
// directions, so the inverse view's translation does not move them (port choice).
port::gfx::EnvGen MakeEnvGen(INT Source, bool bSphereMap)
{
    port::gfx::EnvGen Gen;
    Gen.On = true;
    // 0x10 to 0x13 and 0x14 take the normal where 10, 11, 14, 15 and 0x15 take the reflection; 0x14 and 0x15 stay in camera space
    Gen.Normal = (Source >= 0x10 && Source <= 0x13) || Source == 0x14;
    // world space sources turn back by the view's inverse
    Gen.World = Source == 10 || Source == 0x10 || Source == 0xe || Source == 0x12;
    Gen.Sphere = bSphereMap && (Source == 0xe || Source == 0xf || (Source >= 0x12 && Source <= 0x15));
    return Gen;
}

void SetEnvMatrix(port::gfx::EnvGen& Gen, const FMatrix& M)
{
    Gen.HasMatrix = true;
    for (INT Row = 0; Row < 3; Row++)
        for (INT Col = 0; Col < 3; Col++)
            Gen.Matrix[Row * 3 + Col] = M.M[Row][Col];
}

// the column of a row vector matrix that a local (x, y, z, 1) is dotted with
void MatrixColumn(const FMatrix& M, INT Col, float* Out)
{
    for (INT Row = 0; Row < 4; Row++)
        Out[Row] = M.M[Row][Col];
}

}

void FPortRenderInterface::FillWork(port::gfx::VertexWork& W, const port::gfx::Geometry& G)
{
    using namespace port::gfx;
    const FMatrix& LocalToWorld = State.Transforms[TT_LocalToWorld];
    const FMatrix& WorldToCamera = State.Transforms[TT_WorldToCamera];
    const FMatrix CameraToWorld = WorldToCamera.Inverse();
    const FMatrix LocalToCamera = LocalToWorld * WorldToCamera;
    memcpy(W.LocalToWorld, &LocalToWorld, sizeof(W.LocalToWorld));
    memcpy(W.LocalToCamera, &LocalToCamera, sizeof(W.LocalToCamera));
    memcpy(W.CameraToWorld, &CameraToWorld, sizeof(W.CameraToWorld));
    W.Eye[0] = CameraToWorld.M[3][0];
    W.Eye[1] = CameraToWorld.M[3][1];
    W.Eye[2] = CameraToWorld.M[3][2];

    const FFlatMaterial& M = State.Material;
    const bool bNormal = G.Attribs[AttribNormal].Type != AttribType::None;
    const bool bDiffuse = G.Attribs[AttribDiffuse].Type != AttribType::None;
    const bool bSpecular = G.Attribs[AttribSpecular].Type != AttribType::None;

    W.ColorSource = M.bIgnoreVertexColor ? 0 : bDiffuse ? 1 : (bSpecular && State.bStaticLight) ? 2 : 0;
    // pc (d3ddrv 0x1000a310): no lighting, no stage that reads the vertex colour, but an opacity or a combiner's mask
    // that is the vertex colour still reads its alpha
    if (W.ColorSource && !UsesVertexColor())
        W.ColorSource = bDiffuse && (M.OpacityMode == 3 || (M.CombineOp >= 0 && M.MaskSource == 1)) ? 4 : 0;
    if (M.bUseGlobalColor)
    {
        W.ColorSource = 3;
        W.GlobalColor[0] = State.GlobalColor.R / 255.f;
        W.GlobalColor[1] = State.GlobalColor.G / 255.f;
        W.GlobalColor[2] = State.GlobalColor.B / 255.f;
        W.GlobalColor[3] = State.GlobalColor.A / 255.f;
    }

    W.Lit = State.bDynamicLight && bNormal && !M.bIgnoreVertexColor && !M.bUnlit;
    W.NumLights = 0;
    if (W.Lit)
    {
        W.StaticAdd = State.bStaticLight && (bDiffuse || bSpecular);
        W.Ambient[0] = State.Ambient.R / 255.f;
        W.Ambient[1] = State.Ambient.G / 255.f;
        W.Ambient[2] = State.Ambient.B / 255.f;
        W.NumLights = Min(State.NumLights, MaxLights);
        for (INT i = 0; i < W.NumLights; i++)
        {
            Light& Out = W.Lights[i];
            Out = Light();
            const FDynamicLight* Source = State.Lights[i];
            // as 0x0025f022: the colour is scaled by the light's visibility fade, attenuated as its d3d light
            const FLightFit& Fit = State.LightFits[i];
            if (!Source || (Fit.Type != 1 && Fit.Type != 2 && Fit.Type != 4))
                continue;
            Out.Type = Fit.Type;
            const FLOAT Scale = Source->Alpha * State.LightScales[i];
            Out.Color[0] = Source->Color.X * Scale;
            Out.Color[1] = Source->Color.Y * Scale;
            Out.Color[2] = Source->Color.Z * Scale;
            memcpy(Out.Position, &Source->Position, 12);
            memcpy(Out.Direction, &Source->Direction, 12);
            const FVector Spot = Source->Direction.SafeNormal();
            memcpy(Out.SpotDirection, &Spot, 12);
            Out.A0 = Fit.A0;
            Out.A1 = Fit.A1;
            Out.A2 = Fit.A2;
            Out.Range = Fit.Range;
            Out.CosTheta = Fit.CosTheta;
            Out.CosPhi = Fit.CosPhi;
        }
    }

    // texture coordinate source 8, world coordinates; the weight map keeps the stream's
    W.Terrain = M.bTerrain;
    W.UVSplit = M.bTerrain ? 0 : UVSplit;
    if (W.Terrain)
    {
        const FMatrix Terrain = LocalToWorld * M.TerrainMatrix;
        MatrixColumn(Terrain, 0, W.TerrainU);
        MatrixColumn(Terrain, 1, W.TerrainV);
        for (INT l = 0; l < M.TerrainLayers; l++)
        {
            const FMatrix Next = LocalToWorld * M.TerrainMatrices[l];
            MatrixColumn(Next, 0, W.TerrainU2[l]);
            MatrixColumn(Next, 1, W.TerrainV2[l]);
        }
    }

    W.Projector = 0;
    W.ProjectorAtten = false;
    if (M.ProjectorFB >= 0)
    {
        // a batch stream holds the projector coordinates first and the base second
        W.Projector = G.Attribs[AttribProjector].Type != AttribType::None ? 1 : 2;
        if (W.Projector == 2)
        {
            const FMatrix& P = M.ProjectorMatrix;
            const FMatrix Projector = LocalToWorld * P;
            const FMatrix Gradient = LocalToWorld * M.GradientMatrix;
            MatrixColumn(Projector, 0, W.ProjS);
            MatrixColumn(Projector, 1, W.ProjT);
            if (M.bProjected)
                MatrixColumn(Projector, 2, W.ProjQ);
            else
                W.ProjQ[0] = W.ProjQ[1] = W.ProjQ[2] = 0.f, W.ProjQ[3] = 1.f;
            MatrixColumn(Gradient, 0, W.GradS);
            MatrixColumn(Gradient, 1, W.GradT);
            W.ProjectorAtten = !M.bBackfaces && bNormal;
            const FVector Axis = FVector(P.M[0][2], P.M[1][2], P.M[2][2]).SafeNormal();
            memcpy(W.ProjectorAxis, &Axis, 12);
        }
    }

    // an env map picks camera space or the normal; the sphere scale does not apply to a cube lookup
    W.DiffuseGen = EnvGen();
    if (M.BaseCubeSource && !M.DiffuseEnv && bNormal)
        W.DiffuseGen = MakeEnvGen(M.BaseCubeSource, false);
    if (M.DiffuseEnv && bNormal)
    {
        W.DiffuseGen = MakeEnvGen(M.DiffuseEnvSource, true);
        if (M.bDiffuseEnvMatrix)
            SetEnvMatrix(W.DiffuseGen, M.DiffuseEnvMatrix);
    }
    W.SpecGen = EnvGen();
    if (M.SpecEnv && bNormal)
    {
        W.SpecGen = MakeEnvGen(M.SpecEnvSource, true);
        if (M.bSpecEnvMatrix)
            SetEnvMatrix(W.SpecGen, M.SpecEnvMatrix);
    }
    // an env mapped base texture that is not a cubemap
    W.CoordsGen = EnvGen();
    if (M.EnvSource && M.Texture && !M.Texture->GetCubemapInterface() && bNormal)
        W.CoordsGen = MakeEnvGen(M.EnvSource, true);
}

// pc (d3ddrv 0x1002dc80): a texture's mips end where its shorter side is one texel wide
static INT UsedMips(FBaseTexture* Base)
{
    INT Count = 0;
    for (INT Side = Min(Base->GetWidth(), Base->GetHeight()); Side > 0; Side >>= 1)
        Count++;
    return Min(Base->GetNumMips(), Count);
}

void* FPortRenderInterface::ResolveTexture(FBaseTexture* Base, bool& ClampU, bool& ClampV)
{
    FPortZone Zone(PZ_Textures);
    ClampU = ClampV = false;
    if (!Base)
        return nullptr;
    // port: a texture seen before is found by its pointer first, with two virtual calls instead of the eight below;
    // only plain textures are put here, so a match is one
    FFastTexture& Fast = FastTextures[FastSlot(Base)];
    if (Fast.Base == Base)
    {
        const INT FastRevision = Base->GetRevision();
        if (Fast.Revision == FastRevision && Fast.CacheId == Base->GetCacheId())
        {
            ClampU = Fast.ClampU;
            ClampV = Fast.ClampV;
            return Fast.Handle;
        }
    }
    if (Base->GetRenderTargetInterface())
    {
        ClampU = ClampV = true;
        return RenderTargetColor(TargetHandle(Base));
    }
    if (FCompositeTexture* Composite = Base->GetCompositeTextureInterface())
        return ResolveComposite(Base, Composite);
    FTexture* Source = Base->GetTextureInterface();
    if (!Source)
        return nullptr;
    ClampU = Base->GetUClamp() != 0;
    ClampV = Base->GetVClamp() != 0;

    const QWORD CacheId = Base->GetCacheId();
    const INT Revision = Base->GetRevision();
    FCachedTexture& Cached = TextureCache[CacheId];
    if (Cached.Revision == Revision)
    {
        Fast.Base = Base;
        Fast.CacheId = CacheId;
        Fast.Revision = Revision;
        Fast.Handle = Cached.Handle;
        Fast.ClampU = ClampU;
        Fast.ClampV = ClampV;
        return Cached.Handle;
    }
    const BYTE SourceFormat = Base->GetFormat();
    // a movie's frame: the engine fills the first mip directly, and it has no static texture data to read. each frame
    // goes into the texture the last one used when the size holds, instead of a new texture a frame
    if (SourceFormat == 13)
    {
        UTexture* Movie = Source->GetUTexture();
        if (!Movie || !Movie->Mips.Num() || !Movie->Mips[0].DataArray.Num())
            return nullptr;
        if (Cached.Handle && (Cached.MovieW != Movie->USize || Cached.MovieH != Movie->VSize))
        {
            DestroyTexture(Cached.Handle);
            Cached.Handle = nullptr;
        }
        Cached.Revision = Revision;
        if (!Cached.Handle)
        {
            Cached.Handle = CreateTexture(Format::BGRA8, Movie->USize, Movie->VSize, 1);
            Cached.MovieW = Movie->USize;
            Cached.MovieH = Movie->VSize;
        }
        UploadTexture(Cached.Handle, 0, Movie->USize, Movie->VSize, &Movie->Mips[0].DataArray[0], Movie->USize * 4);
        return Cached.Handle;
    }
    if (Cached.Handle)
    {
        DestroyTexture(Cached.Handle);
        Cached.Handle = nullptr;
    }
    Cached.MovieW = Cached.MovieH = 0;
    Cached.Revision = Base->GetRevision();
    Format Target = Format::BGRA8;
    INT BlockBytes = 0;
    if (SourceFormat == 3) { Target = Format::DXT1; BlockBytes = 8; }
    else if (SourceFormat == 7) { Target = Format::DXT3; BlockBytes = 16; }
    else if (SourceFormat == 8) { Target = Format::DXT5; BlockBytes = 16; }
    else if (SourceFormat == 12) Target = Format::V8U8;
    // L6V5U5 is widened to four signed bytes: u, v, 0 and the luminance
    else if (SourceFormat == 14) Target = Format::RGBA8Snorm;
    // format 10, 16 bit grey, is expanded to rgba by the static texture
    else if (SourceFormat != 0 && SourceFormat != 5 && SourceFormat != 10) return nullptr;
    // uncompressed data comes as rgba, except V8U8, which is copied as it is
    const INT TexelBytes = SourceFormat == 12 || SourceFormat == 14 ? 2 : 4;
    const BYTE RawFormat = SourceFormat == 12 || SourceFormat == 14 ? SourceFormat : 5;
    std::vector<BYTE> Widened;

    std::vector<BYTE> Buffer;
    const auto MipHasData = [&](INT Mip)
    {
        const INT W = Max(Base->GetWidth() >> Mip, 1);
        const INT H = Max(Base->GetHeight() >> Mip, 1);
        const INT Row = BlockBytes ? (Max(W, 4) / 4) * BlockBytes : W * TexelBytes;
        Buffer.resize(Row * (BlockBytes ? Max(H, 4) / 4 : H));
        return Source->GetTextureData(Mip, Buffer.data(), Row, BlockBytes ? SourceFormat : RawFormat, 0, 0) != 0;
    };

    // cooked packages keep only some mips, so start at the nearest one the engine's choice can use
    const INT NumMips = UsedMips(Base);
    const INT Wanted = Base->GetFirstMip();
    INT First = INDEX_NONE;
    for (INT Mip = Wanted; Mip < NumMips && First == INDEX_NONE; Mip++)
    {
        if (MipHasData(Mip))
            First = Mip;
    }
    for (INT Mip = Wanted - 1; Mip >= 0 && First == INDEX_NONE; Mip--)
    {
        if (MipHasData(Mip))
            First = Mip;
    }
    if (First == INDEX_NONE)
        return nullptr;
    INT Levels = 1;
    while (First + Levels < NumMips && MipHasData(First + Levels))
        Levels++;

    const INT Width = Base->GetWidth() >> First;
    const INT Height = Base->GetHeight() >> First;
    if (Width <= 0 || Height <= 0)
        return nullptr;

    Cached.Handle = CreateTexture(Target, Width, Height, Levels);
    for (INT Level = 0; Level < Levels; Level++)
    {
        const INT W = Max(Width >> Level, 1);
        const INT H = Max(Height >> Level, 1);
        const INT BlocksWide = Max(W, 4) / 4;
        const INT BlocksHigh = Max(H, 4) / 4;
        const INT Row = BlockBytes ? BlocksWide * BlockBytes : W * TexelBytes;
        Buffer.resize(Row * (BlockBytes ? BlocksHigh : H));
        const UBOOL bGot = Source->GetTextureData(First + Level, Buffer.data(), Row, BlockBytes ? SourceFormat : RawFormat, 0, 0);
        if (bGot && SourceFormat == 14)
        {
            // u in bits 0 to 4 and v in 5 to 9, both signed; the luminance in 10 to 15
            Widened.resize(W * H * 4);
            for (INT y = 0; y < H; y++)
            {
                for (INT x = 0; x < W; x++)
                {
                    const _WORD Texel = *reinterpret_cast<const _WORD*>(&Buffer[y * Row + x * 2]);
                    // five bits with a sign, from -16 to 15, without shifting into an int's sign bit
                    const INT U = (Texel & 0x1f) - ((Texel & 0x10) << 1);
                    const INT V = ((Texel >> 5) & 0x1f) - (((Texel >> 5) & 0x10) << 1);
                    const INT L = Texel >> 10;
                    BYTE* Out = &Widened[(y * W + x) * 4];
                    Out[0] = static_cast<BYTE>(static_cast<SBYTE>(Clamp(U * 127 / 15, -127, 127)));
                    Out[1] = static_cast<BYTE>(static_cast<SBYTE>(Clamp(V * 127 / 15, -127, 127)));
                    Out[2] = 0;
                    Out[3] = static_cast<BYTE>(L * 127 / 63);
                }
            }
            UploadTexture(Cached.Handle, Level, W, H, Widened.data(), W * 4);
        }
        else if (bGot)
            UploadTexture(Cached.Handle, Level, W, H, Buffer.data(), Row);
        else if (Level == 0)
        {
            // no data: leave it untextured instead of sampling uninitialized memory
            DestroyTexture(Cached.Handle);
            Cached.Handle = nullptr;
            return nullptr;
        }
        static const char* TexLog = getenv("AIWHA_TEX_LOG");
        if (TexLog && Level == 0)
        {
            UTexture* Named = Source->GetUTexture();
            fprintf(stderr, "tex %s fmt %d %dx%d got %d row %d:", Named ? Named->GetName() : "?", SourceFormat, W, H, bGot, Row);
            for (INT b = 0; b < 16; b++)
                fprintf(stderr, " %02x", Buffer[b]);
            fprintf(stderr, " mid:");
            for (INT b = 0; b < 16; b++)
                fprintf(stderr, " %02x", Buffer[Buffer.size() / 2 + b]);
            fprintf(stderr, "\n");
        }
    }
    return Cached.Handle;
}

// six static faces and, as on the pc (d3ddrv 0x1002dc80), all their mips. faces rendered at runtime have no texels to read and leave it unbound.
void* FPortRenderInterface::ResolveHwStage(INT Stage, bool& ClampU, bool& ClampV)
{
    FBaseTexture* Base = State.HwTextures[Stage] ? State.HwTextures[Stage]->GetRenderInterface() : nullptr;
    if (Base && Base->GetCubemapInterface())
    {
        ClampU = ClampV = false;
        return ResolveCubemap(Base);
    }
    return ResolveTexture(Base, ClampU, ClampV);
}

void* FPortRenderInterface::ResolveCubemap(FBaseTexture* Base)
{
    FCubemap* Cube = Base ? Base->GetCubemapInterface() : nullptr;
    if (!Cube)
        return nullptr;
    // a cube map drawn into is sampled as drawn
    const auto Drawn = CubeTargets.find(Base->GetCacheId());
    if (Drawn != CubeTargets.end() && Drawn->second)
        return port::gfx::RenderTargetColor(Drawn->second);
    FCachedTexture& Cached = TextureCache[Base->GetCacheId()];
    if (Cached.Revision == Base->GetRevision())
        return Cached.Handle;
    if (Cached.Handle)
    {
        DestroyTexture(Cached.Handle);
        Cached.Handle = nullptr;
    }
    Cached.Revision = Base->GetRevision();

    FBaseTexture* First = Cube->GetFace(0);
    FTexture* FirstSource = First ? First->GetTextureInterface() : nullptr;
    if (!FirstSource)
        return nullptr;
    const BYTE SourceFormat = First->GetFormat();
    Format Target = Format::BGRA8;
    INT BlockBytes = 0;
    if (SourceFormat == 3) { Target = Format::DXT1; BlockBytes = 8; }
    else if (SourceFormat == 7) { Target = Format::DXT3; BlockBytes = 16; }
    else if (SourceFormat == 8) { Target = Format::DXT5; BlockBytes = 16; }
    else if (SourceFormat != 0 && SourceFormat != 5) return nullptr;

    std::vector<BYTE> Buffer;
    const auto ReadFace = [&](FTexture* Source, INT Mip, INT Size, INT& Row)
    {
        Row = BlockBytes ? (Max(Size, 4) / 4) * BlockBytes : Size * 4;
        Buffer.resize(Row * (BlockBytes ? Max(Size, 4) / 4 : Size));
        return Source->GetTextureData(Mip, Buffer.data(), Row, BlockBytes ? SourceFormat : 5, 0, 0) != 0;
    };

    INT Mip = First->GetFirstMip();
    INT Row = 0;
    const INT NumMips = UsedMips(First);
    while (Mip < NumMips && !ReadFace(FirstSource, Mip, Max(First->GetWidth() >> Mip, 1), Row))
        Mip++;
    if (Mip >= NumMips)
        return nullptr;
    const INT Size = Max(First->GetWidth() >> Mip, 1);
    // port: no further than every face goes; the pc counts the first one's
    INT Shared = NumMips;
    for (INT Face = 1; Face < 6; Face++)
    {
        if (FBaseTexture* FaceBase = Cube->GetFace(Face))
            Shared = Min(Shared, Max(FaceBase->GetNumMips(), Mip + 1));
    }
    INT Levels = 1;
    while (Mip + Levels < Shared && ReadFace(FirstSource, Mip + Levels, Max(Size >> Levels, 1), Row))
        Levels++;
    void* Handle = CreateCubeTexture(Target, Size, Levels);
    for (INT Face = 0; Face < 6; Face++)
    {
        FBaseTexture* FaceBase = Cube->GetFace(Face);
        FTexture* Source = FaceBase ? FaceBase->GetTextureInterface() : nullptr;
        if (FaceBase && (FaceBase->GetFormat() != SourceFormat || FaceBase->GetWidth() != First->GetWidth() || FaceBase->GetNumMips() != First->GetNumMips()))
        {
            static std::unordered_set<QWORD> Logged;
            if (Logged.insert(Base->GetCacheId()).second)
                GLog->Logf(TEXT("cubemap face %d: format %d %dx%d %d mips, face 0 format %d %dx%d %d mips"), Face, FaceBase->GetFormat(), FaceBase->GetWidth(),
                    FaceBase->GetHeight(), FaceBase->GetNumMips(), SourceFormat, First->GetWidth(), First->GetHeight(), First->GetNumMips());
        }
        for (INT Level = 0; Level < Levels; Level++)
        {
            const INT LevelSize = Max(Size >> Level, 1);
            if (!Source || !ReadFace(Source, Mip + Level, LevelSize, Row))
            {
                DestroyTexture(Handle);
                return nullptr;
            }
            UploadCubeFace(Handle, Face, Level, LevelSize, Buffer.data(), Row);
        }
    }
    Cached.Handle = Handle;
    return Handle;
}

// a composite is a lightmap atlas: its children are pasted into one texture
void* FPortRenderInterface::ResolveComposite(FBaseTexture* Base, FCompositeTexture* Composite)
{
    FCachedTexture& Cached = TextureCache[Base->GetCacheId()];
    if (Cached.Revision == Base->GetRevision())
        return Cached.Handle;
    if (Cached.Handle)
        DestroyTexture(Cached.Handle);
    Cached.Revision = Base->GetRevision();
    const INT Width = Base->GetWidth();
    const INT Height = Base->GetHeight();
    std::vector<BYTE> Pixels(Width * Height * 4, 0xff);
    for (INT i = 0; i < Composite->GetNumChildren(); i++)
    {
        INT X = 0, Y = 0;
        FTexture* Child = Composite->GetChild(i, &X, &Y);
        if (Child && X + Child->GetWidth() <= Width && Y + Child->GetHeight() <= Height)
            Child->GetTextureData(0, Pixels.data() + (Y * Width + X) * 4, Width * 4, 5, 0, 0);
    }
    Cached.Handle = CreateTexture(Format::BGRA8, Width, Height, 1);
    UploadTexture(Cached.Handle, 0, Width, Height, Pixels.data(), Width * 4);
    return Cached.Handle;
}

void FPortRenderInterface::FillDrawState(port::gfx::DrawState& Draw)
{
    // a blank state copied over, instead of building one each draw
    PortZoneEnter(PZ_FillMatrix);
    // the lights are left out: each one in use is set below and no backend reads past them
    static const port::gfx::DrawState Blank{};
    memcpy(&Draw, &Blank, offsetof(port::gfx::DrawState, Work) + offsetof(port::gfx::VertexWork, Lights));
    // a mesh's sections and passes repeat the same three transforms: the last product is reused when they match exactly
    static FMatrix LastInputs[3], LastCombined;
    static bool bLastValid = false;
    if (!bLastValid || memcmp(&LastInputs[0], &State.Transforms[TT_LocalToWorld], sizeof(FMatrix)) != 0
        || memcmp(&LastInputs[1], &State.Transforms[TT_WorldToCamera], sizeof(FMatrix)) != 0
        || memcmp(&LastInputs[2], &State.Transforms[TT_CameraToScreen], sizeof(FMatrix)) != 0)
    {
        LastInputs[0] = State.Transforms[TT_LocalToWorld];
        LastInputs[1] = State.Transforms[TT_WorldToCamera];
        LastInputs[2] = State.Transforms[TT_CameraToScreen];
        LastCombined = LastInputs[0] * LastInputs[1] * LastInputs[2];
        bLastValid = true;
    }
    memcpy(Draw.Matrix, &LastCombined, sizeof(Draw.Matrix));
    PortZoneLeave();
    memcpy(Draw.Tint, State.Material.Tint, sizeof(Draw.Tint));
    memcpy(Draw.UV, State.Material.UV, sizeof(Draw.UV));
    memcpy(Draw.UV2, State.Material.UV2, sizeof(Draw.UV2));
    memcpy(Draw.MaskUV, State.Material.MaskUV, sizeof(Draw.MaskUV));
    bool CombineClampU, CombineClampV;
    Draw.Texture2 = ResolveTexture(State.Material.Texture2, CombineClampU, CombineClampV);
    Draw.MaskTexture = ResolveTexture(State.Material.MaskTexture, CombineClampU, CombineClampV);
    // a combiner whose second input did not resolve falls back to its first
    Draw.CombineOp = State.Material.Texture2 && !Draw.Texture2 ? -1 : State.Material.CombineOp;
    Draw.AlphaOp = State.Material.AlphaOp;
    Draw.InvertMask = State.Material.InvertMask;
    Draw.CombineScale = State.Material.CombineScale;
    Draw.CombineLight = UsesVertexColor() ? State.Material.CombineLight : 2;
    Draw.CombineSwap = State.Material.bCombineSwap;
    memcpy(Draw.Color1, State.Material.Color1, sizeof(Draw.Color1));
    memcpy(Draw.Color2, State.Material.Color2, sizeof(Draw.Color2));
    Draw.Outer = ResolveTexture(State.Material.Outer, CombineClampU, CombineClampV);
    memcpy(Draw.OuterUV, State.Material.OuterUV, sizeof(Draw.OuterUV));
    memcpy(Draw.EmissiveUV, State.Material.EmissiveUV, sizeof(Draw.EmissiveUV));
    memcpy(Draw.EmissiveMaskUV, State.Material.EmissiveMaskUV, sizeof(Draw.EmissiveMaskUV));
    Draw.Emissive = ResolveTexture(State.Material.Emissive, CombineClampU, CombineClampV);
    Draw.Emissive2 = ResolveTexture(State.Material.Emissive2, CombineClampU, CombineClampV);
    Draw.EmissiveMask = ResolveTexture(State.Material.EmissiveMask, CombineClampU, CombineClampV);
    memcpy(Draw.EmissiveUV2, State.Material.EmissiveUV2, sizeof(Draw.EmissiveUV2));
    memcpy(Draw.EmissiveColor, State.Material.EmissiveColor, sizeof(Draw.EmissiveColor));
    memcpy(Draw.EmissiveColor2, State.Material.EmissiveColor2, sizeof(Draw.EmissiveColor2));
    Draw.EmissiveOp = State.Material.EmissiveOp;
    Draw.SelfIllumination = Draw.EmissiveMask ? State.Material.SelfIllumination : 0;

    // additive surfaces fade to black and modulated ones to white, so fog does not brighten them
    const bool bFogBlack = State.Material.BlendMode == Blend::Add || State.Material.BlendMode == Blend::Premultiplied
        || State.Material.BlendMode == Blend::Darken || State.Material.BlendMode == Blend::Screen || State.Material.BlendMode == Blend::AlphaAdd
        || State.Material.bFogToBlack;
    const bool bFogWhite = State.Material.BlendMode == Blend::Modulate;
    PortZoneEnter(PZ_FillCubes);
    {
        bool EnvClampU, EnvClampV;
        Draw.DiffuseEnvCube = State.Material.DiffuseEnv && State.Material.DiffuseEnv->GetCubemapInterface();
        Draw.DiffuseEnv = Draw.DiffuseEnvCube ? ResolveCubemap(State.Material.DiffuseEnv) : ResolveTexture(State.Material.DiffuseEnv, EnvClampU, EnvClampV);
        Draw.DiffuseEnvOp = State.Material.DiffuseEnvOp;
        Draw.Bump = Draw.DiffuseEnv ? ResolveTexture(State.Material.Bump, EnvClampU, EnvClampV) : nullptr;
        memcpy(Draw.BumpUV, State.Material.BumpUV, sizeof(Draw.BumpUV));
        Draw.BumpScale = State.Material.BumpScale;
        Draw.BumpLuma = Draw.Bump != nullptr;
        Draw.LumaScale = State.Material.LumaScale;
        Draw.LumaOffset = State.Material.LumaOffset;
        Draw.SpecEnvCube = State.Material.SpecEnv && State.Material.SpecEnv->GetCubemapInterface();
        Draw.SpecEnv = Draw.SpecEnvCube ? ResolveCubemap(State.Material.SpecEnv) : ResolveTexture(State.Material.SpecEnv, EnvClampU, EnvClampV);
        if (Draw.SpecEnv && !Draw.Bump)
            Draw.Bump = ResolveTexture(State.Material.Bump, EnvClampU, EnvClampV);
        Draw.SpecOp = State.Material.SpecOp;
        Draw.SpecBumpScale = State.Material.SpecBumpScale;
        Draw.SpecLumaScale = State.Material.SpecLumaScale;
        Draw.SpecLumaOffset = State.Material.SpecLumaOffset;
        Draw.SpecMask = ResolveTexture(State.Material.SpecMask, EnvClampU, EnvClampV);
        memcpy(Draw.SpecMaskUV, State.Material.SpecMaskUV, sizeof(Draw.SpecMaskUV));
        // the driver takes the diffuse's alpha from its stage, where it stands for the vertex's when lit
        Draw.SpecMaskFromBase = !State.Material.bSpecMaskFromBase ? 0 : UsesVertexColor() && State.Material.CombineOp < 0 ? 2 : 1;
        Draw.SpecMaskInvert = State.Material.bSpecMaskInvert;
        Draw.BumpLuma = Draw.Bump != nullptr && Draw.DiffuseEnv != nullptr;
    }
    PortZoneLeave();
    Draw.StencilTest = State.StencilTest;
    Draw.StencilFail = State.StencilFail;
    Draw.StencilZFail = State.StencilZFail;
    Draw.StencilPass = State.StencilPass;
    Draw.StencilRef = State.StencilRef;
    Draw.StencilMask = State.StencilMask;
    Draw.StencilWriteMask = State.StencilWriteMask;
    Draw.Fog = State.bFog;
    Draw.FogStart = State.FogStart;
    Draw.FogEnd = State.FogEnd;
    const bool bFogGrey = State.Material.BlendMode == Blend::Modulate2X;
    Draw.FogColor[0] = bFogBlack ? 0.f : bFogWhite ? 1.f : bFogGrey ? 0.5f : State.FogColor.R / 255.f;
    Draw.FogColor[1] = bFogBlack ? 0.f : bFogWhite ? 1.f : bFogGrey ? 0.5f : State.FogColor.G / 255.f;
    Draw.FogColor[2] = bFogBlack ? 0.f : bFogWhite ? 1.f : bFogGrey ? 0.5f : State.FogColor.B / 255.f;
    Draw.BaseCube = State.Material.BaseCubeSource && !Draw.DiffuseEnv ? ResolveCubemap(State.Material.Texture) : nullptr;
    Draw.Texture = Draw.BaseCube ? nullptr : ResolveTexture(State.Material.Texture, Draw.ClampU, Draw.ClampV);
    bool LightClampU, LightClampV;
    Draw.Lightmap = State.Material.bUnlit ? nullptr : ResolveTexture(State.Lightmap, LightClampU, LightClampV);
    // pc (d3ddrv 0x1000a310): doubled in the lighting stage, or in the lightmap's, so not in a draw without either
    Draw.Modulate2X = !State.bModulate2X ? 0 : UsesVertexColor() ? 1 : Draw.Lightmap ? 2 : 0;
    // pc (d3ddrv 0x100131ad): a ColorModifier's stage doubles once more. its alpha is not doubled
    Draw.Modifier = State.Material.Modifier;
    memcpy(Draw.ModifierColor, State.Material.ModifierColor, sizeof(Draw.ModifierColor));
    for (INT i = 0; i < 3 && State.bModulate2X; i++)
        Draw.ModifierColor[i] *= 2.f;
    Draw.BlendMode = State.Material.BlendMode;
    Draw.DepthTest = State.Material.DepthTest && State.bDepth;
    Draw.DepthWrite = State.Material.DepthWrite && State.bDepth;
    Draw.AlphaRef = State.Material.AlphaRef;
    Draw.Cull = CullOverride >= 0 ? CullOverride : (State.Material.TwoSided || State.Cull == CM_None) ? 0 : (State.Cull == CM_CW ? 1 : 2);
    // port: a projector draws its receiver's triangles again, over a first pass that may have gone through a hardware
    // shader. the two programs round a vertex's depth differently, so without a bias the shadow broke into stripes and
    // came and went as the view turned. the engine sets a bias itself only over the bsp and over skeletal meshes.
    Draw.ZBias = State.Material.ProjectorFB >= 0 ? Max(State.ZBias, 1) : State.ZBias;
    Draw.ProjectorFB = State.Material.ProjectorFB;
    Draw.ProjectorBase = State.Material.ProjectorBase;
    Draw.Gradient = State.Material.Gradient ? ResolveTexture(State.Material.Gradient, CombineClampU, CombineClampV) : nullptr;
    Draw.TerrainWeight = State.Material.TerrainWeight;
    Draw.TerrainLayers = State.Material.TerrainLayers;
    for (INT l = 0; l < 2; l++)
    {
        bool ClampU, ClampV;
        Draw.TerrainTexture[l] = l < Draw.TerrainLayers ? ResolveTexture(State.Material.TerrainTexture[l], ClampU, ClampV) : nullptr;
        Draw.TerrainMask[l] = l < Draw.TerrainLayers ? ResolveTexture(State.Material.TerrainMask[l], ClampU, ClampV) : nullptr;
    }
    Draw.ParticleMode = State.Material.ParticleMode;
    Draw.MaskSource = State.Material.MaskSource;
    Draw.MaskConstant = State.Material.MaskConstant;
    {
        bool DetailClampU, DetailClampV;
        Draw.Detail = ResolveTexture(State.Material.Detail, DetailClampU, DetailClampV);
        Draw.Opacity = ResolveTexture(State.Material.Opacity, DetailClampU, DetailClampV);
    }
    memcpy(Draw.DetailUV, State.Material.DetailUV, sizeof(Draw.DetailUV));
    memcpy(Draw.OpacityUV, State.Material.OpacityUV, sizeof(Draw.OpacityUV));
    Draw.OpacityMode = State.Material.OpacityMode == 1 && !Draw.Opacity ? 0 : State.Material.OpacityMode;
    Draw.OpacityConstant = State.Material.OpacityConstant;
    Draw.ProjectorFades = Draw.ProjectorFB < 0 ? 0 : (State.Material.bStaticProjector ? 1 : 0) | (Draw.Gradient ? 2 : 0)
        | (Draw.Opacity ? 4 : 0) | (State.Material.bBackfaces || State.Material.bStaticProjector ? 0 : 8);
    Draw.Wireframe = State.Material.bWireframe;
}

namespace {

// the backend's primitive for an engine one, and the converted index list for those it lacks. At reads the source
// index i. returns the indices or vertices drawn, or -1 for a type that is not drawn.
template <typename FAt>
INT ConvertPrimitive(EPrimitiveType Type, INT NumPrimitives, FAt At, port::gfx::Prim& Output, std::vector<uint32_t>& Remapped)
{
    using port::gfx::Prim;
    Remapped.clear();
    Output = Prim::Triangles;
    switch (Type)
    {
    case PT_PointList: Output = Prim::Points; return NumPrimitives;
    case PT_LineList: Output = Prim::Lines; return NumPrimitives * 2;
    case PT_LineStrip: Output = Prim::LineStrip; return NumPrimitives + 1;
    case PT_TriangleList: return NumPrimitives * 3;
    case PT_TriangleStrip: Output = Prim::TriangleStrip; return NumPrimitives + 2;
    case PT_TriangleFan:
    case PT_Polygon:
        for (INT i = 0; i < NumPrimitives; i++)
        {
            Remapped.push_back(At(0));
            Remapped.push_back(At(i + 1));
            Remapped.push_back(At(i + 2));
        }
        return static_cast<INT>(Remapped.size());
    case PT_QuadList:
        for (INT i = 0; i < NumPrimitives; i++)
        {
            const INT Q = i * 4;
            for (INT Corner : {0, 1, 2, 0, 2, 3})
                Remapped.push_back(At(Q + Corner));
        }
        return static_cast<INT>(Remapped.size());
    case PT_QuadStrip:
        for (INT i = 0; i < NumPrimitives; i++)
        {
            const INT Q = i * 2;
            for (INT Corner : {0, 1, 2, 2, 1, 3})
                Remapped.push_back(At(Q + Corner));
        }
        return static_cast<INT>(Remapped.size());
    default:
        return -1;
    }
}

}

// a draw through the fixed function vertex program. CpuIndices are the draw's own indices, read for the primitive
// types the backend lacks; null for a draw without indices, which counts from G.FirstVertex.
void FPortRenderInterface::SubmitFixed(EPrimitiveType Type, INT NumPrimitives, port::gfx::Geometry& G, const BYTE* CpuIndices, INT CpuIndexSize)
{
    if (Views.empty() || bPrecaching)
        return;
    FPortZone Whole(PZ_SubmitFixed);
    static port::gfx::DrawState Draw;
    {
        FPortZone State(PZ_FillState);
        FillDrawState(Draw);
    }
    {
        FPortZone Work(PZ_FillWork);
        FillWork(Draw.Work, G);
    }

    const auto At = [&](INT i)
    {
        uint32_t Value = static_cast<uint32_t>(i);
        if (CpuIndices)
        {
            Value = 0;
            memcpy(&Value, CpuIndices + i * CpuIndexSize, CpuIndexSize);
        }
        return Value;
    };
    const INT Count = ConvertPrimitive(Type, NumPrimitives, At, G.Primitive, Remapped);
    if (Count <= 0)
        return;
    if (!Remapped.empty())
    {
        // the converted list replaces the draw's indices; a draw without them counted from its first vertex
        if (!CpuIndices)
            G.BaseVertex = G.FirstVertex;
        G.IndexBuffer = nullptr;
        G.IndexData = Remapped.data();
        G.IndexSize = 4;
        G.FirstIndex = 0;
        G.IndexCount = Count;
    }
    else if (G.IndexData)
        G.IndexCount = Count;
    else
        G.VertexCount = Count;

    // dev aid: AIWHA_GPU_LOG=n logs every draw of the first frame after n that draws anything
    if (Logging())
        fprintf(stderr, "draw type %d prims %d count %d indexed %d tex %p blend %d depth %d/%d cull %d m0 %.3f m5 %.3f m14 %.3f target %p view %d %d %d %d\n",
            static_cast<int>(Type), NumPrimitives, Count, G.IndexData != nullptr, Draw.Texture, static_cast<int>(Draw.BlendMode), Draw.DepthTest,
            Draw.DepthWrite, Draw.Cull, Draw.Matrix[0], Draw.Matrix[5], Draw.Matrix[14], State.Target, State.ViewX, State.ViewY, State.ViewW, State.ViewH);
    FPortZone Backend(PZ_BackendDraw);
    port::gfx::Draw(Draw, G);
}

// a draw through a material's own vertex and pixel programs, from the inputs BuildHwInputs made for VertexCount vertices
void FPortRenderInterface::SubmitHw(EPrimitiveType Type, INT NumPrimitives, const uint32_t* SourceIndices, INT VertexCount, void* KeptIndices16)
{
    if (Views.empty() || bPrecaching || VertexCount <= 0)
        return;
    FPortZone Zone(PZ_SubmitHw);
    static port::gfx::HwDrawState Hw;
    FillDrawState(Hw.Base);
    const auto At = [&](INT i) { return SourceIndices ? SourceIndices[i] : static_cast<uint32_t>(i); };
    port::gfx::Prim Output;
    const INT IndexCount = ConvertPrimitive(Type, NumPrimitives, At, Output, Remapped);
    if (IndexCount <= 0)
        return;
    Hw.Program = State.HwProgram;
    FillHwConstants(Hw);
    Hw.Base.AlphaRef = State.HwAlphaTest ? State.HwAlphaRef / 255.f : -1.f;
    Hw.BlendEnable = State.HwAlphaBlending;
    Hw.SrcBlend = State.HwSrcBlend;
    Hw.DestBlend = State.HwDestBlend;
    for (INT i = 0; i < 4; i++)
    {
        Hw.Textures[i] = ResolveHwStage(i, Hw.ClampU[i], Hw.ClampV[i]);
        FBaseTexture* Base = State.HwTextures[i] ? State.HwTextures[i]->GetRenderInterface() : nullptr;
        Hw.Linear[i] = Base && Base->GetFormat() == 13 ? 1 : 0;
        Hw.BumpScale[i] = State.HwBump[i];
    }
    Hw.CubeStages = GetHwProgram(State.Hardware).CubeStages;
    {
        // a stage bound with a cube where the program samples 2d, or the other way, logged once a shader
        unsigned Bound = 0;
        for (INT i = 0; i < 4; i++)
        {
            FBaseTexture* Base = State.HwTextures[i] ? State.HwTextures[i]->GetRenderInterface() : nullptr;
            if (Base && Base->GetCubemapInterface())
                Bound |= 1u << i;
        }
        static std::unordered_set<UHardwareShader*> Logged;
        if (Bound != Hw.CubeStages && Logged.insert(State.Hardware).second)
            GLog->Logf(TEXT("hw shader %s: cube stages bound 0x%x, program built for 0x%x; textures %s %s %s %s"), State.Hardware->GetName(), Bound,
                Hw.CubeStages, State.HwTextures[0] ? State.HwTextures[0]->GetName() : TEXT("none"), State.HwTextures[1] ? State.HwTextures[1]->GetName() : TEXT("none"),
                State.HwTextures[2] ? State.HwTextures[2]->GetName() : TEXT("none"), State.HwTextures[3] ? State.HwTextures[3]->GetName() : TEXT("none"));
    }
    if (Logging())
        fprintf(stderr, "hw draw type %d prims %d verts %d\n", static_cast<int>(Type), NumPrimitives, VertexCount);
    FPortZone Draw(PZ_DrawHw);
    if (bHwDirect)
    {
        const uint32_t* Indices = !Remapped.empty() ? Remapped.data() : SourceIndices;
        const INT Count = !Remapped.empty() ? static_cast<INT>(Remapped.size()) : SourceIndices ? IndexCount : 0;
        port::gfx::DrawHwStreams(Hw, Output, HwDirectStreams, HwDirectStreamCount, HwDirectInputs, HwInputsPerVertex, HwDirectFirst,
            Indices ? VertexCount : Min(VertexCount, IndexCount), Indices, Count, Remapped.empty() ? KeptIndices16 : nullptr);
        return;
    }
    if (!Remapped.empty())
        port::gfx::DrawHw(Hw, Output, HwInputData, VertexCount, HwInputsPerVertex, Remapped.data(), static_cast<int>(Remapped.size()), HwInputBuffer);
    else if (SourceIndices)
        port::gfx::DrawHw(Hw, Output, HwInputData, VertexCount, HwInputsPerVertex, SourceIndices, IndexCount, HwInputBuffer, KeptIndices16);
    else
        port::gfx::DrawHw(Hw, Output, HwInputData, Min(VertexCount, IndexCount), HwInputsPerVertex, nullptr, 0, HwInputBuffer);
}

static INT PrimitiveIndexCount(EPrimitiveType Type, INT NumPrimitives)
{
    switch (Type)
    {
    case PT_PointList: return NumPrimitives;
    case PT_LineList: return NumPrimitives * 2;
    case PT_LineStrip: return NumPrimitives + 1;
    case PT_TriangleList: return NumPrimitives * 3;
    case PT_TriangleStrip: return NumPrimitives + 2;
    case PT_TriangleFan: case PT_Polygon: return NumPrimitives + 2;
    case PT_QuadList: return NumPrimitives * 4;
    case PT_QuadStrip: return NumPrimitives * 2 + 2;
    default: return 0;
    }
}

void FPortRenderInterface::DrawPrimitive(EPrimitiveType PrimitiveType, INT FirstIndex, INT NumPrimitives, INT MinIndex, INT MaxIndex)
{
    DrawCalls++;
    if (Logging())
        fprintf(stderr, "prim type %d first %d num %d views %d indices %p\n", static_cast<int>(PrimitiveType), FirstIndex, NumPrimitives, static_cast<int>(Views.size()), Indices);
    if (Views.empty() || NumPrimitives <= 0)
        return;
    const INT Count = PrimitiveIndexCount(PrimitiveType, NumPrimitives);
    if (!Count)
        return;

    if (State.HwProgram)
    {
        if (!Indices)
        {
            BuildHwInputs(FirstIndex + BaseVertex, Count);
            SubmitHw(PrimitiveType, NumPrimitives, nullptr, Count);
            return;
        }
        std::vector<uint32_t> Source(Count);
        for (INT i = 0; i < Count; i++)
        {
            uint32_t Value = 0;
            memcpy(&Value, Indices + (FirstIndex + i) * IndexSize, IndexSize);
            Source[i] = Value;
        }
        DrawIndices(PrimitiveType, NumPrimitives, Source, BaseVertex);
        return;
    }

    port::gfx::Geometry G;
    FillGeometry(G);
    if (!Indices)
    {
        G.FirstVertex = FirstIndex + BaseVertex;
        SubmitFixed(PrimitiveType, NumPrimitives, G, nullptr, 0);
        return;
    }
    const BYTE* First = Indices + FirstIndex * IndexSize;
    G.IndexBuffer = IndexGpu;
    G.IndexData = First;
    G.IndexSize = IndexSize;
    G.FirstIndex = IndexGpu ? FirstIndex : 0;
    G.BaseVertex = BaseVertex;
    SubmitFixed(PrimitiveType, NumPrimitives, G, First, IndexSize);
}

// indices relative to vertex Base. the hardware shader path rebases them so only the vertices they use are built.
void FPortRenderInterface::DrawIndices(EPrimitiveType Type, INT NumPrimitives, std::vector<uint32_t>& Source, INT Base)
{
    if (State.HwProgram)
    {
        INT Lowest = INT_MAX, Highest = -1;
        for (uint32_t Value : Source)
        {
            Lowest = Min(Lowest, static_cast<INT>(Value));
            Highest = Max(Highest, static_cast<INT>(Value));
        }
        for (uint32_t& Value : Source)
            Value -= Lowest;
        BuildHwInputs(Lowest + Base, Highest - Lowest + 1);
        SubmitHw(Type, NumPrimitives, Source.data(), Highest - Lowest + 1);
        return;
    }
    port::gfx::Geometry G;
    FillGeometry(G);
    G.IndexData = Source.data();
    G.IndexSize = 4;
    G.BaseVertex = Base;
    SubmitFixed(Type, NumPrimitives, G, reinterpret_cast<const BYTE*>(Source.data()), 4);
}

static_assert(!std::is_abstract_v<UPortRenderDevice> && !std::is_abstract_v<FPortRenderInterface>);

// a whole picture stretched over the window
void PortDrawFullscreen(UViewport* Viewport, const BYTE* Pixels, INT Width, INT Height)
{
    using namespace port::gfx;
    static void* Texture = nullptr;
    static INT TextureWidth = 0, TextureHeight = 0;
    if (!Texture || TextureWidth != Width || TextureHeight != Height)
    {
        if (Texture)
            DestroyTexture(Texture);
        Texture = CreateTexture(Format::BGRA8, Width, Height, 1);
        TextureWidth = Width;
        TextureHeight = Height;
    }
    UploadTexture(Texture, 0, Width, Height, Pixels, Width * 4);

    DrawState Draw = {};
    Draw.Matrix[0] = Draw.Matrix[5] = Draw.Matrix[10] = Draw.Matrix[15] = 1.f;
    for (INT i = 0; i < 4; i++)
        Draw.Tint[i] = 1.f;
    const float Identity[6] = { 1.f, 0.f, 0.f, 1.f, 0.f, 0.f };
    memcpy(Draw.UV, Identity, sizeof(Identity));
    memcpy(Draw.UV2, Identity, sizeof(Identity));
    memcpy(Draw.MaskUV, Identity, sizeof(Identity));
    Draw.Texture = Texture;
    Draw.CombineOp = -1;
    Draw.CombineScale = 1.f;
    Draw.ClampU = Draw.ClampV = true;
    Draw.BlendMode = Blend::Opaque;
    Draw.AlphaRef = -1.f;
    Draw.ProjectorFB = -1;
    Draw.StencilTest = 8;
    Draw.StencilFail = Draw.StencilZFail = Draw.StencilPass = 1;
    Draw.StencilMask = Draw.StencilWriteMask = 0xff;

    // x, y, z, u, v
    static const float Quad[4][5] = { { -1.f, 1.f, 0.f, 0.f, 0.f }, { 1.f, 1.f, 0.f, 1.f, 0.f }, { -1.f, -1.f, 0.f, 0.f, 1.f }, { 1.f, -1.f, 0.f, 1.f, 1.f } };
    Geometry G;
    G.Primitive = Prim::TriangleStrip;
    G.NumStreams = 1;
    G.Streams[0].Data = Quad;
    G.Streams[0].Bytes = sizeof(Quad);
    G.Streams[0].Stride = sizeof(Quad[0]);
    G.Attribs[AttribPosition] = { AttribType::Float3, 0, 0 };
    G.Attribs[AttribUV] = { AttribType::Float2, 0, 12 };
    G.VertexCount = 4;
    port::gfx::Draw(Draw, G);
}
