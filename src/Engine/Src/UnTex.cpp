#include <cmath>
#include "EngineClasses.h"
#include "UnRender.h"
#include "UnProfile.h"
#include "UnEngineGlobals.h"
#include "UnMovie.h"

#define CPP_PROPERTY(Name) static_cast<INT>(reinterpret_cast<BYTE*>(&this->Name) - reinterpret_cast<BYTE*>(static_cast<UObject*>(this)))

UClient* UTexture::__Client = nullptr;

// ---------------------------------------------------------------------------------------------- materials

void UMaterial::ClearCachedPasses()
{
    for (INT i = 0; i < 8; i++)
    {
        if (CachedMaterialPasses[i])
        {
            appFree(reinterpret_cast<void*>(static_cast<PTRINT>(CachedMaterialPasses[i])));
            CachedMaterialPasses[i] = 0;
        }
    }
    NumPassesCached = 0;
    if (static_cast<DWORD>(MaterialCacheFlags) != 0x80000000)
        MaterialCacheFlags = (MaterialCacheFlags & 0x20000000) + 0x40000000;
    CachedType = 0;
}

// 0x0009dcc0
void UMaterial::Serialize(FArchive& Ar)
{
    if (!(GUglyHackFlags & 8))
        Super::Serialize(Ar);
    // the cached passes are pointers kept in script ints
    if (Ar.IsCountingMem())
    {
        for (INT i = 0; i < static_cast<INT>(ARRAY_COUNT(CachedMaterialPasses)); i++)
        {
            if (CachedMaterialPasses[i])
                Ar.CountBytes(reinterpret_cast<void*>(static_cast<PTRINT>(CachedMaterialPasses[i])), 0);
        }
    }
}

UBOOL UMaterial::CheckCircularReferences(TArray<UMaterial*>& History)
{
    INT Index;
    if (History.FindItem(this, Index))
        return 0;
    if (FallbackMaterial)
    {
        Index = History.AddItem(this);
        if (!FallbackMaterial->CheckCircularReferences(History))
            return 0;
        History.Remove(Index);
    }
    return 1;
}

INT UCombiner::MaterialUSize()
{
    const INT Size2 = Material2 ? Material2->MaterialUSize() : 0;
    const INT Size1 = Material1 ? Material1->MaterialUSize() : 0;
    return Max(Size1, Size2);
}

INT UCombiner::MaterialVSize()
{
    const INT Size2 = Material2 ? Material2->MaterialVSize() : 0;
    const INT Size1 = Material1 ? Material1->MaterialVSize() : 0;
    return Max(Size1, Size2);
}

INT UShader::MaterialUSize()
{
    if (Diffuse)
        return Diffuse->MaterialUSize();
    if (SelfIllumination)
        return SelfIllumination->MaterialUSize();
    return 0;
}

INT UShader::MaterialVSize()
{
    if (Diffuse)
        return Diffuse->MaterialVSize();
    if (SelfIllumination)
        return SelfIllumination->MaterialVSize();
    return 0;
}

INT UHardwareShaderWrapper::MaterialUSize()
{
    if (ShaderImplementation && ShaderImplementation->Textures[0])
        return ShaderImplementation->Textures[0]->MaterialUSize();
    return 0;
}

INT UHardwareShaderWrapper::MaterialVSize()
{
    if (ShaderImplementation && ShaderImplementation->Textures[0])
        return ShaderImplementation->Textures[0]->MaterialVSize();
    return 0;
}

INT UVisionMode::MaterialUSize()
{
    if (VisionShader && VisionShader->Textures[0])
        return VisionShader->Textures[0]->MaterialUSize();
    return 0;
}

INT UVisionMode::MaterialVSize()
{
    return MaterialUSize();
}

// 0x0005c8ad
void UBitmapMaterial::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    // counts the render resource's memory, which only some archives ask for
    if (Ar.GetResourceObject())
        if (FBaseTexture* Resource = GetRenderInterface())
            Resource->FRenderResource::Serialize(Ar);
}

// ---------------------------------------------------------------------------------------------- palettes

// 0x0005f317
void UPalette::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    Ar << Colors;
    // palettes before version 66 have no alpha
    if (Ar.Ver() < 66)
    {
        for (INT i = 0; i < Colors.Num(); i++)
            Colors[i].A = 255;
    }
}

// ---------------------------------------------------------------------------------------------- textures

// 0x0005f439
FArchive& operator<<(FArchive& Ar, FMipmap& M)
{
    M.DataArray.Serialize(Ar);
    Ar << M.USize << M.VSize << M.UBits << M.VBits;
    return Ar;
}

// pc (engine 0x10550400): every mip stays in the file until something reads it, whatever the detail setting. the xbox
// (0x0005f7d1) loads those from the texture's first used mip on, because it throws the loaders away every frame.
static void SerializeMips(UTexture* Texture, FArchive& Ar, TArray<FMipmap>& Mips)
{
    Mips.CountBytes(Ar);
    if (!Ar.IsLoading())
    {
        INT Num = Mips.Num();
        Ar << AR_INDEX(Num);
        for (INT i = 0; i < Mips.Num(); i++)
            Ar << Mips[i];
        return;
    }

    INT NewNum;
    Ar << AR_INDEX(NewNum);
    // entries already there are constructed over without being destroyed, as on the xbox
    if (NewNum < Mips.Num())
        Mips.Remove(NewNum, Mips.Num() - NewNum);
    else
        Mips.AddZeroed(NewNum - Mips.Num());

    // both builds ask for the first mip here; the pc does nothing with it
    Texture->DefaultLOD();
    for (INT i = 0; i < NewNum; i++)
    {
        const UBOOL SavedLazyLoad = GLazyLoad;
        GLazyLoad = !(GUglyHackFlags & 8);
        new (&Mips[i]) FMipmap;
        Ar << Mips[i];
        GLazyLoad = SavedLazyLoad;
    }
}

// 0x0005f8d1
void UTexture::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);

    // parametric textures are generated, so their pixels are never saved or loaded
    if ((Ar.IsSaving() || Ar.IsLoading()) && bParametric)
    {
        for (INT i = 0; i < Mips.Num(); i++)
            Mips[i].DataArray.Empty();
    }

    // the xbox reads and drops a second mip array first in packages before version 84 when bit 10 of the bool
    // word is set. no script bool is bit 10 and nothing else sets it, so that never happens.
    SerializeMips(this, Ar, Mips);

    if ((Ar.IsSaving() || Ar.IsLoading()) && bParametric)
    {
        for (INT i = 0; i < Mips.Num(); i++)
        {
            const INT Size = Mips[i].USize * Mips[i].VSize;
            Mips[i].DataArray.Empty(Size);
            Mips[i].DataArray.AddZeroed(Size);
        }
    }
}

// 0x0005c92b. the client's detail setting raises the first mip, but never below 64 texels on the longer side.
INT UTexture::DefaultLOD()
{
    INT LOD = NormalLOD;
    if (__Client)
        LOD += __Client->GetTextureLODBias(LODSet);
    if (LOD > Mips.Num() - 1)
        LOD = Mips.Num() - 1;
    const INT LongSide = USize > VSize ? USize : VSize;
    while (LOD > 0 && (LongSide >> LOD) < 64)
        LOD--;
    if (LOD < MinLOD)
        LOD = MinLOD;
    return LOD;
}

// ---------------------------------------------------------------------------------------------- client

// 0x0007c29b
INT UClient::GetTextureLODBias(BYTE LODSet)
{
    return TextureLODSet[LODSet] - TextureDetailEnum->Names.Num() / 2;
}

// 0x0007c2c1
UClient::UClient()
{
    Engine = nullptr;
    UTexture::__Client = this;
}

// pc 0x103e24d0
void UClient::Destroy()
{
    UTexture::__Client = nullptr;
    UObject::Destroy();
}

// 0x0007d246
void UClient::Serialize(FArchive& Ar)
{
    UObject::Serialize(Ar);
    Ar << Viewports;
}

// 0x0007c3c1
void UClient::StaticConstructor()
{
    UClass* Class = GetClass();
    TextureDetailEnum = new(Class, TEXT("ETextureDetail")) UEnum;
    static const TCHAR* const DetailNames[] = {
        TEXT("UltraHigh"), TEXT("VeryHigh"), TEXT("High"), TEXT("Higher"), TEXT("Normal"), TEXT("Lower"), TEXT("Low"),
        TEXT("VeryLow"), TEXT("UltraLow"),
    };
    for (const TCHAR* Name : DetailNames)
        TextureDetailEnum->Names.AddItem(FName(Name));

    new(Class, TEXT("WindowedViewportX"), RF_Public) UIntProperty(CPP_PROPERTY(WindowedViewportX), TEXT("Client"), CPF_Config);
    new(Class, TEXT("WindowedViewportY"), RF_Public) UIntProperty(CPP_PROPERTY(WindowedViewportY), TEXT("Client"), CPF_Config);
    new(Class, TEXT("FullscreenViewportX"), RF_Public) UIntProperty(CPP_PROPERTY(FullscreenViewportX), TEXT("Client"), CPF_Config);
    new(Class, TEXT("FullscreenViewportY"), RF_Public) UIntProperty(CPP_PROPERTY(FullscreenViewportY), TEXT("Client"), CPF_Config);
    new(Class, TEXT("Gamma"), RF_Public) UFloatProperty(CPP_PROPERTY(Gamma), TEXT("Display"), CPF_Config);
    new(Class, TEXT("CaptureMouse"), RF_Public) UBoolProperty(CPP_PROPERTY(CaptureMouse), TEXT("Display"), CPF_Config);
    new(Class, TEXT("DropLODBy"), RF_Public) UIntProperty(CPP_PROPERTY(DropLODBy), TEXT("Display"), CPF_Config);
    new(Class, TEXT("BlurEnabled"), RF_Public) UBoolProperty(CPP_PROPERTY(BlurEnabled), TEXT("Display"), CPF_Config);
    new(Class, TEXT("BloomQuality"), RF_Public) UByteProperty(CPP_PROPERTY(BloomQuality), TEXT("Display"), CPF_Config);
    new(Class, TEXT("Bloom"), RF_Public) UIntProperty(CPP_PROPERTY(Bloom), TEXT("Display"), CPF_Config);
    new(Class, TEXT("BloomFilter"), RF_Public) UIntProperty(CPP_PROPERTY(BloomFilter), TEXT("Display"), CPF_Config);
    new(Class, TEXT("FilmGrain"), RF_Public) UIntProperty(CPP_PROPERTY(FilmGrain), TEXT("Display"), CPF_Config);
    new(Class, TEXT("LightOpt"), RF_Public) UIntProperty(CPP_PROPERTY(LightOpt), TEXT("Display"), CPF_Config);
    new(Class, TEXT("HWCull"), RF_Public) UIntProperty(CPP_PROPERTY(HWCull), TEXT("Display"), CPF_Config);
    new(Class, TEXT("LightEnvFlag"), RF_Public) UIntProperty(CPP_PROPERTY(LightEnvFlag), TEXT("Display"), CPF_Config);
    new(Class, TEXT("X"), RF_Public) UIntProperty(CPP_PROPERTY(X), TEXT("Display"), CPF_Config);
    new(Class, TEXT("Y"), RF_Public) UIntProperty(CPP_PROPERTY(Y), TEXT("Display"), CPF_Config);
    new(Class, TEXT("Z"), RF_Public) UIntProperty(CPP_PROPERTY(Z), TEXT("Display"), CPF_Config);
    new(Class, TEXT("FSAA"), RF_Public) UIntProperty(CPP_PROPERTY(FSAA), TEXT("Display"), CPF_Config);
    new(Class, TEXT("ShadowsPerFrame"), RF_Public) UIntProperty(CPP_PROPERTY(ShadowsPerFrame), TEXT("Display"), CPF_Config);
    new(Class, TEXT("ShadowLength"), RF_Public) UIntProperty(CPP_PROPERTY(ShadowLength), TEXT("Display"), CPF_Config);
    static const TCHAR* const LODSetNames[] = {
        TEXT("TextureDetailWorld"), TEXT("TextureDetailPlayerSkin"), TEXT("TextureDetailWeaponSkin"), TEXT("TextureDetailTerrain"),
        TEXT("TextureDetailInterface"), TEXT("TextureDetailRenderMap"), TEXT("TextureDetailLightmap"),
    };
    for (INT i = 0; i < 7; i++)
        new(Class, LODSetNames[i], RF_Public) UByteProperty(CPP_PROPERTY(TextureLODSet[i + 1]), TEXT("Display"), CPF_Config, TextureDetailEnum);
    new(Class, TEXT("ScreenFlashes"), RF_Public) UBoolProperty(CPP_PROPERTY(ScreenFlashes), TEXT("Display"), CPF_Config);
    new(Class, TEXT("NoLighting"), RF_Public) UBoolProperty(CPP_PROPERTY(NoLighting), TEXT("Display"), CPF_Config);
    new(Class, TEXT("MinDesiredFrameRate"), RF_Public) UFloatProperty(CPP_PROPERTY(MinDesiredFrameRate), TEXT("Display"), CPF_Config);
    new(Class, TEXT("Decals"), RF_Public) UBoolProperty(CPP_PROPERTY(Decals), TEXT("Display"), CPF_Config);
    new(Class, TEXT("NoDynamicLights"), RF_Public) UBoolProperty(CPP_PROPERTY(NoDynamicLights), TEXT("Display"), CPF_Config);
    new(Class, TEXT("NoFractalAnim"), RF_Public) UBoolProperty(CPP_PROPERTY(NoFractalAnim), TEXT("Display"), CPF_Config);
    new(Class, TEXT("Coronas"), RF_Public) UBoolProperty(CPP_PROPERTY(Coronas), TEXT("Display"), CPF_Config);
    new(Class, TEXT("DecoLayers"), RF_Public) UBoolProperty(CPP_PROPERTY(DecoLayers), TEXT("Display"), CPF_Config);
    new(Class, TEXT("Projectors"), RF_Public) UBoolProperty(CPP_PROPERTY(Projectors), TEXT("Display"), CPF_Config);
    new(Class, TEXT("ReportDynamicUploads"), RF_Public) UBoolProperty(CPP_PROPERTY(ReportDynamicUploads), TEXT("Display"), CPF_Config);
    new(Class, TEXT("BumpmappingQuality"), RF_Public) UByteProperty(CPP_PROPERTY(BumpmappingQuality), TEXT("Display"), CPF_Config);
    new(Class, TEXT("Shadows"), RF_Public) UBoolProperty(CPP_PROPERTY(Shadows), TEXT("Display"), CPF_Config);
    new(Class, TEXT("FrameFXDisabled"), RF_Public) UBoolProperty(CPP_PROPERTY(FrameFXDisabled), TEXT("Display"), CPF_Config);
    new(Class, TEXT("NoHUD"), RF_Public) UBoolProperty(CPP_PROPERTY(NoHUD), TEXT("Display"), CPF_Config);
    new(Class, TEXT("NoDistort"), RF_Public) UBoolProperty(CPP_PROPERTY(NoDistort), TEXT("Display"), CPF_Config);
}

// 0x0007c0ca. each viewport's renderer lets go of what it cached. AllowPrecache is not used.
void UClient::Flush(UBOOL AllowPrecache)
{
    for (INT i = 0; i < Viewports.Num(); i++)
    {
        if (Viewports[i]->RenDev)
            Viewports[i]->RenDev->Flush(Viewports[i]);
    }
}

// 0x0007c10b
void UClient::UpdateGamma()
{
    for (INT i = 0; i < Viewports.Num(); i++)
    {
        if (Viewports[i]->RenDev)
            Viewports[i]->RenDev->UpdateGamma(Viewports[i]);
    }
}

// 0x0007c14a
void UClient::RestoreGamma()
{
    for (INT i = 0; i < Viewports.Num(); i++)
    {
        if (Viewports[i]->RenDev)
            Viewports[i]->RenDev->RestoreGamma();
    }
}

void UClient::PostEditChange()
{
    UObject::PostEditChange();
    Gamma = Clamp(Gamma, 0.5f, 2.5f);
    Engine->UpdateGamma();
    for (INT i = 0; i < GObjObjects.Num(); i++)
        if (UTexture* Texture = Cast<UTexture>(GObjObjects[i]))
            Texture->bRealtimeChanged = 1;
    SaveConfig(CPF_Config);
}

UBOOL UClient::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
    if (ParseCommand(&Cmd, TEXT("GAMMA")))
    {
        // + steps up and wraps, a number is clamped, nothing resets
        if (*Cmd == '+')
            Gamma = Gamma < 2.4f ? Gamma + 0.1f : 0.5f;
        else if (*Cmd)
            Gamma = Clamp(appAtof(Cmd), 0.5f, 2.5f);
        else
            Gamma = 1.f;
        Engine->UpdateGamma();
        SaveConfig();
        if (Viewports.Num() && Viewports[0]->Actor)
            Viewports[0]->Actor->eventClientMessage(FString(*FString::Printf(TEXT("Gamma %1.1f"), Gamma)), NAME_None);
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("PROFILE")) && GProfileManager)
        return GProfileManager->Exec(Cmd, Ar);
    return 0;
}

void UClient::ReleaseAllPadButtons()
{
    if (!Engine)
        return;
    for (INT v = 0; v < Viewports.Num(); v++)
    {
        UViewport* Viewport = Viewports[v];
        for (INT i = 0; i < 255; i++)
        {
            if (Viewport->Input->KeyDown(i))
                Engine->InputEvent(Viewport, i, 5, 0.f);
            // the pad and mouse axes, cleared once per key on the xbox
            Viewport->Input->DirectAxis(0xf0, 0.f, 0.f);
            Viewport->Input->DirectAxis(0xf1, 0.f, 0.f);
            Viewport->Input->DirectAxis(0xf2, 0.f, 0.f);
            Viewport->Input->DirectAxis(0xf3, 0.f, 0.f);
            Viewport->Input->DirectAxis(0xe8, 0.f, 0.f);
            Viewport->Input->DirectAxis(0xe9, 0.f, 0.f);
        }
    }
}

// ---------------------------------------------------------------------------------------------- movies

// 0x000c81f4
void UMovie::execPause(FFrame& Stack, RESULT_DECL)
{
    P_GET_UBOOL(bPause);
    P_FINISH;
    if (FMovie)
        FMovie->Pause(bPause);
}

// 0x000c824e
void UMovie::execIsPaused(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (FMovie)
        *(DWORD*)Result = FMovie->IsPaused();
}

// 0x000c8288
void UMovie::execStopNow(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (FMovie)
        FMovie->StopNow();
}

// 0x000c82bc
void UMovie::execStopAtEnd(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (FMovie)
        FMovie->StopAtEnd();
}

// 0x000c82f0
void UMovie::execIsPlaying(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (FMovie)
        *(DWORD*)Result = FMovie->IsPlaying();
}

// 0x000c832a
void UMovie::execGetWidth(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (FMovie)
        *(INT*)Result = FMovie->GetWidth();
}

// 0x000c8364
void UMovie::execGetHeight(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (FMovie)
        *(INT*)Result = FMovie->GetHeight();
}

void UTexture::Clear(DWORD Color)
{
    if (Format != 5)
        return;
    DWORD* Data = reinterpret_cast<DWORD*>(Mips[0].DataArray.GetData());
    for (INT i = 0; i < USize * VSize; i++)
        Data[i] = Color;
}

void UTexture::Init(INT InUSize, INT InVSize)
{
    USize = UClamp = InUSize;
    VSize = VClamp = InVSize;
    UBits = appCeilLogTwo(USize);
    VBits = appCeilLogTwo(VSize);
    Mips.Empty();
    const INT Texels = USize * VSize;
    INT Bytes = 0;
    switch (Format)
    {
    case 0: case 7: case 8: case 9: Bytes = Texels; break;
    case 1: case 5: case 13: case 15: Bytes = Texels * 4; break;
    case 2: case 10: case 12: case 14: Bytes = Texels * 2; break;
    case 3: Bytes = Texels / 2; break;
    case 4: Bytes = Texels * 3; break;
    }
    const INT Index = Mips.Add();
    FMipmap* Mip = new (&Mips[Index]) FMipmap();
    Mip->DataPtr = nullptr;
    Mip->UBits = UBits;
    Mip->VBits = VBits;
    Mip->USize = 1 << UBits;
    Mip->VSize = 1 << VBits;
    Mip->DataArray.Add(Bytes);
    memset(Mip->DataArray.GetData(), 0, Bytes);
}

void UTexture::ArithOp(UTexture* Source, INT Op)
{
    Source->Mips[0].DataArray.Load();
    if (Format != 5)
        return;
    DWORD* Dest = reinterpret_cast<DWORD*>(Mips[0].DataArray.GetData());
    const DWORD* Src = reinterpret_cast<const DWORD*>(Source->Mips[0].DataArray.GetData());
    const FLOAT StepU = static_cast<FLOAT>(Source->USize) / static_cast<FLOAT>(USize);
    const FLOAT StepV = static_cast<FLOAT>(Source->VSize) / static_cast<FLOAT>(VSize);
    for (INT y = 0; y < VSize; y++)
    {
        for (INT x = 0; x < USize; x++)
        {
            DWORD& Pixel = Dest[y * USize + x];
            const DWORD D = Pixel;
            DWORD S = 0;
            if (Source->Format == 5)
                S = Src[static_cast<INT>(y * StepV) * Source->USize + static_cast<INT>(x * StepU)];
            const DWORD Red = (S >> 16) & 0xff;
            const DWORD Alpha = S >> 24;
            switch (Op)
            {
            case 0: Pixel = S; break;
            case 1:
            {
                const DWORD Sum = D + S;
                Pixel = static_cast<INT>(Sum) > 0xff ? 0xff : Sum;
                break;
            }
            case 2:
            {
                const DWORD Difference = D - S;
                Pixel = static_cast<INT>(Difference) < 0 ? 0 : Difference;
                break;
            }
            case 3: Pixel = (S * D) / 0xff; break;
            case 4: Pixel = 0xff000000 | (Alpha << 16) | (Alpha << 8) | Alpha; break;
            case 5:
            {
                const INT Inverse = 0xff - static_cast<INT>(Alpha);
                const DWORD R = ((D >> 16) & 0xff) * Inverse / 0xff;
                const DWORD G = ((D >> 8) & 0xff) * Inverse / 0xff;
                const DWORD B = (D & 0xff) * Inverse / 0xff;
                Pixel = 0xff000000 | (R << 16) | (G << 8) | B;
                break;
            }
            case 6: Pixel = (D & 0xff00ffff) | (Red << 16); break;
            case 7: Pixel = (D & 0xffff00ff) | (Red << 8); break;
            case 8: Pixel = (D & 0xffffff00) | Red; break;
            case 9: Pixel = (D & 0x00ffffff) | (Red << 24); break;
            }
        }
    }
}

void UTexture::ConstantTimeTick()
{
    if (!AnimCurrent)
        AnimCurrent = this;
    AnimCurrent = AnimCurrent->AnimNext;
    if (!AnimCurrent)
        AnimCurrent = this;
}

void UTexture::Prime()
{
    while (PrimeCurrent < PrimeCount)
    {
        PrimeCurrent++;
        ConstantTimeTick();
    }
}

void UTexture::Tick(FLOAT DeltaSeconds)
{
    Prime();
    if (MaxFrameRate == 0.f)
    {
        ConstantTimeTick();
        return;
    }
    const auto FrameTime = [](FLOAT Rate)
    {
        FLOAT Clamped = 0.1f;
        if (Rate >= 0.1f)
            Clamped = Rate >= 100.f ? 100.f : Rate;
        return 1.f / Clamped;
    };
    const FLOAT MinTime = FrameTime(MaxFrameRate);
    const FLOAT MaxTime = FrameTime(MinFrameRate);
    Accumulator += DeltaSeconds;
    if (Accumulator < MinTime)
        return;
    if (Accumulator < MaxTime)
    {
        ConstantTimeTick();
        Accumulator = 0.f;
        return;
    }
    ConstantTimeTick();
    Accumulator -= MaxTime;
    if (Accumulator > MaxTime)
        Accumulator = MaxTime;
}

void UTexture::Update(DOUBLE Time)
{
    DOUBLE& LastTime = *reinterpret_cast<DOUBLE*>(__LastUpdateTime);
    if (LastTime < Time)
    {
        if (bRealtime)
            bRealtimeChanged = 1;
        Tick(static_cast<FLOAT>(Time - LastTime));
    }
    LastTime = Time;
}

UTexture* UTexture::Get(DOUBLE Time, UViewport* Viewport)
{
    Update(Time);
    return AnimCurrent ? AnimCurrent : this;
}

// ---------------------------------------------------------------------------------------------- movie textures

// 0x000c81b9
void FMovie::RenderToTexture(UTexture* Texture)
{
    RenderToRGBAArray(&Texture->Mips[0].DataArray[0]);
}

// 0x000c8161
void UMovieTexture::Destroy()
{
    delete Movie;
    Movie = nullptr;
    Super::Destroy();
}

// 0x000c8183
void UMovieTexture::PostEditChange()
{
    InitializeMovie();
}

// 0x000c83e1
void UMovieTexture::ConstantTimeTick()
{
    if (Movie && Movie->FMovie && Mips.Num())
    {
        bRealtimeChanged = 1;
        Movie->FMovie->RenderToTexture(this);
    }
    else
    {
        InitializeMovie();
    }
}

// 0x000c88e2
void UMovieTexture::InitializeMovie()
{
    if (!Movie)
    {
        Movie = static_cast<UMovie*>(StaticConstructObject(UMovie::StaticClass()));
        Movie->FMovie = nullptr;
    }
    if (Movie)
    {
        delete Movie->FMovie;
        Movie->FMovie = nullptr;

        const FString Extension = MovieFilename.Right(4).Caps();
        INT Codec = 4;
        if (Extension == TEXT(".BIK"))
        {
            Codec = 0;
        }
        else if (Extension == TEXT(".ROQ"))
        {
            Codec = 1;
        }
        else if (Extension == TEXT(".XMV"))
        {
            // port: as the pc's 0x1046d310. the xbox played .xmv as codec 2 and shipped its .avi movies as .xmv; the pc
            // ships them as .avi, or .mpg when there is no .avi, and plays both as codec 3
            MovieFilename = MovieFilename.Left(MovieFilename.Len() - 4) + TEXT(".avi");
            if (GFileManager->FileSize(*(FString(appBaseDir()) * TEXT("..\\Movies") * *MovieFilename)) < 1)
                MovieFilename = MovieFilename.Left(MovieFilename.Len() - 4) + TEXT(".mpg");
            Codec = 3;
        }
        else if (Extension == TEXT(".AVI"))
        {
            Codec = 3;
        }

        // the xbox keeps the first root in a global, 0x0045a7f0, set when the engine starts
        FString Path = FString(appBaseDir()) * TEXT("..\\") * TEXT("Movies") * *MovieFilename;
        if (GFileManager->FileSize(*Path) < 1)
            Path = FString(appBaseDir()) * TEXT("../Movies") * *MovieFilename;
        Movie->FMovie = GEngine->Client->Viewports[0]->RenDev->GetNewMovie(Codec, Path, 0, FrameRate, 1);
    }

    if (Movie && Movie->FMovie)
    {
        const INT Width = Movie->FMovie->GetWidth();
        const INT Height = Movie->FMovie->GetHeight();
        if ((Width & (Width - 1)) == 0 && (Height & (Height - 1)) == 0)
        {
            Init(Width, Height);
            Movie->FMovie->Play(1);
            ConstantTimeTick();
        }
        else
        {
            GLog->Logf(TEXT("Movie dimensions are not powers of two."));
            // pc (engine 0x1046d831): the editor also says so in a message box; the port has no editor
            Init(0, 0);
        }
    }
}

// 0x000c8419
void UMovieTexture::execInitializeMovie(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    InitializeMovie();
}

// the four colours of a DXT colour block, packed as the Xbox packs them
static void DxtColorTable(DWORD Bits, DWORD* Out)
{
    const DWORD R0 = (Bits & 0xf800) << 5 | (Bits & 0xe000);
    const DWORD G0 = (Bits & 0x7e0) << 5 | (Bits >> 1 & 0x300);
    const DWORD B0 = (Bits & 0x1f) << 3 | (Bits >> 2 & 7);
    const DWORD B1 = (Bits >> 5 & 0xe000 | Bits & 0x1f0000) >> 0xd;
    const DWORD G1 = (Bits >> 6 & 0x180000 | Bits & 0x7e00000) >> 0xb;
    const DWORD R1 = (Bits & 0xf80000ff | Bits >> 5 & 0x7000000) >> 8;
    Out[0] = B0 | G0 | R0 * 8;
    Out[1] = B1 | G1 | R1;
    Out[2] = (G1 * 0xb + G0 * 0x15 & 0x1fe000 | B1 * 0xb + B0 * 0x15 & 0x1fe0 | R1 * 0xb + R0 * 0xa8 & 0x1fe00000) >> 5;
    Out[3] = (G1 * 0x15 + G0 * 0xb & 0x1fe000 | B1 * 0x15 + B0 * 0xb & 0x1fe0 | R1 * 0x15 + R0 * 0x58 & 0x1fe00000) >> 5;
}

// 0x0005ccd8. colour index 3 is transparent black when the endpoints are in order; other blocks are opaque.
static void DecodeDXT1(DWORD* Dest, const DWORD* Src, INT Width, INT Height)
{
    const INT BlockW = Width < 4 ? Width : 4;
    const INT BlockH = Height < 4 ? Height : 4;
    const DWORD* End = Dest + Width * Height;
    DWORD* Row = Dest;
    for (INT Y = 0; Y < Max(Height / 4, 1); Y++)
    {
        for (INT X = 0; X < Max(Width / 4, 1); X++)
        {
            const DWORD Colors = Src[0];
            DWORD Indices = Src[1];
            Src += 2;
            DWORD Table[4];
            DxtColorTable(Colors, Table);
            DWORD* Line = Row;
            for (INT V = 0; V < BlockH; V++, Line += Width)
            {
                DWORD* Pixel = Line;
                for (INT U = 0; U < BlockW; U++)
                {
                    if (Pixel >= End)
                        return;
                    const DWORD Index = Indices & 3;
                    Indices >>= 2;
                    *Pixel++ = (Index != 3 || Table[1] < Table[0]) ? (Table[Index] | 0xff000000) : Table[3];
                }
            }
            Row += 4;
        }
        Row += Width * 3;
    }
}

// 0x0005cf05. four bit alpha per pixel.
static void DecodeDXT3(DWORD* Dest, const DWORD* Src, INT Width, INT Height)
{
    const INT BlockW = Width < 4 ? Width : 4;
    const INT BlockH = Height < 4 ? Height : 4;
    const DWORD* End = Dest + Width * Height;
    DWORD* Row = Dest;
    for (INT Y = 0; Y < Max(Height / 4, 1); Y++)
    {
        for (INT X = 0; X < Max(Width / 4, 1); X++)
        {
            DWORD AlphaLow = Src[0];
            DWORD AlphaHigh = Src[1];
            DWORD Indices = Src[3];
            DWORD Table[4];
            DxtColorTable(Src[2], Table);
            Src += 4;
            DWORD* Line = Row;
            for (INT V = 0; V < BlockH; V++, Line += Width)
            {
                DWORD* Pixel = Line;
                for (INT U = 0; U < BlockW; U++)
                {
                    if (Pixel >= End)
                        return;
                    DWORD Alpha;
                    if (V < 2)
                    {
                        Alpha = AlphaLow;
                        AlphaLow >>= 4;
                    }
                    else
                    {
                        Alpha = AlphaHigh;
                        AlphaHigh >>= 4;
                    }
                    *Pixel++ = (Alpha & 0xf | Alpha << 4) << 0x18 | Table[Indices & 3];
                    Indices >>= 2;
                }
            }
            Row += BlockW;
        }
        Row += Width * 3;
    }
}

// 0x0005d146. interpolated alpha.
static void DecodeDXT5(DWORD* Dest, const DWORD* Src, INT Width, INT Height)
{
    const INT BlockW = Width < 4 ? Width : 4;
    const INT BlockH = Height < 4 ? Height : 4;
    const DWORD* End = Dest + Width * Height;
    DWORD* Row = Dest;
    for (INT Y = 0; Y < Max(Height / 4, 1); Y++)
    {
        for (INT X = 0; X < Max(Width / 4, 1); X++)
        {
            const DWORD Word0 = Src[0];
            const DWORD Word1 = Src[1];
            DWORD Indices = Src[3];
            DWORD Colors[4];
            DxtColorTable(Src[2], Colors);
            Src += 4;
            const DWORD A0 = Word0 & 0xff;
            const DWORD A1 = Word0 >> 8 & 0xff;
            DWORD Alphas[8];
            Alphas[0] = Word0 << 0x18;
            Alphas[1] = (Word0 >> 8) << 0x18;
            if (A1 < A0)
            {
                Alphas[2] = (A1 + A0 * 6) / 7 << 0x18;
                Alphas[3] = (A0 * 5 + A1 * 2) / 7 << 0x18;
                Alphas[4] = (A1 * 3 + A0 * 4) / 7 << 0x18;
                Alphas[5] = (A0 * 3 + A1 * 4) / 7 << 0x18;
                Alphas[6] = (A1 * 5 + A0 * 2) / 7 << 0x18;
                Alphas[7] = (A0 + A1 * 6) / 7 << 0x18;
            }
            else
            {
                Alphas[2] = (A1 + A0 * 4) / 5 << 0x18;
                Alphas[3] = (A0 * 3 + A1 * 2) / 5 << 0x18;
                Alphas[4] = (A1 * 3 + A0 * 2) / 5 << 0x18;
                Alphas[5] = (A0 + A1 * 4) / 5 << 0x18;
                Alphas[6] = 0;
                Alphas[7] = 0xff000000;
            }
            DWORD AlphaBits = Word0 >> 0x10;
            DWORD* Line = Row;
            for (INT V = 0; V < BlockH; V++, Line += Width)
            {
                if (V == 1)
                    AlphaBits = Word0 >> 0x1c | Word1 << 4;
                else if (V == 2)
                    AlphaBits = Word1 >> 8;
                DWORD* Pixel = Line;
                for (INT U = 0; U < BlockW; U++)
                {
                    if (Pixel >= End)
                        return;
                    *Pixel++ = Alphas[AlphaBits & 7] | Colors[Indices & 3];
                    AlphaBits >>= 3;
                    Indices >>= 2;
                }
            }
            Row += BlockW;
        }
        Row += Width * 3;
    }
}

// 0x0005df66
static UBOOL ConvertDXT1(const DWORD* Src, INT Width, INT Height, UBOOL bKeepCompressed, DWORD** Out)
{
    if (bKeepCompressed)
    {
        GLog->Logf(TEXT("DXT CONVERT: DXT1 texture - converting to 4444"));
        return 0;
    }
    *Out = static_cast<DWORD*>(appMalloc(Width * Height * 4));
    DecodeDXT1(*Out, Src, Width, Height);
    return 0;
}

// the colour halves of opaque DXT3 or DXT5 blocks, rewritten as DXT1 blocks
static void CopyColorBlocks(const DWORD* Src, INT Blocks, DWORD** Out)
{
    DWORD* Dest = static_cast<DWORD*>(appMalloc(Blocks * 8));
    *Out = Dest;
    const DWORD* Block = Src + 2;
    for (; Blocks > 0; Blocks--, Block += 4, Dest += 2)
    {
        DWORD Colors = Block[0];
        if (static_cast<_WORD>(Colors) < static_cast<_WORD>(Colors >> 16))
        {
            Dest[0] = Colors >> 16 | Colors << 16;
            Dest[1] = Block[1] ^ 0x55555555;
        }
        else
        {
            Dest[0] = Colors;
            Dest[1] = Block[1];
        }
    }
}

// 0x0005dfb4
static UBOOL ConvertDXT3(const DWORD* Src, INT Width, INT Height, UBOOL bKeepCompressed, UBOOL bNoReduce, DWORD** Out)
{
    const INT Blocks = Max(Width / 4, 1) * Max(Height / 4, 1);
    DWORD Alpha = 0xffffffff;
    const DWORD* Block = Src;
    for (INT Left = Blocks; Left != 0 && Alpha == 0xffffffff; Left--, Block += 4)
        Alpha = Block[0] & Block[1];
    if (Alpha == 0xffffffff && !bNoReduce)
    {
        CopyColorBlocks(Src, Blocks, Out);
        return 1;
    }
    if (!bKeepCompressed)
    {
        *Out = static_cast<DWORD*>(appMalloc(Width * Height * 4));
        DecodeDXT3(*Out, Src, Width, Height);
    }
    return 0;
}

// 0x0005e096
static UBOOL ConvertDXT5(const DWORD* Src, INT Width, INT Height, UBOOL bKeepCompressed, UBOOL bNoReduce, DWORD** Out)
{
    const INT Blocks = Max(Width / 4, 1) * Max(Height / 4, 1);
    SWORD Endpoints = -1;
    const DWORD* Block = Src;
    for (INT Left = Blocks; Left != 0 && Endpoints == -1; Left--, Block += 4)
        Endpoints = *reinterpret_cast<const SWORD*>(Block);
    if (Endpoints == -1 && !bNoReduce)
    {
        CopyColorBlocks(Src, Blocks, Out);
        return 1;
    }
    if (!bKeepCompressed)
    {
        *Out = static_cast<DWORD*>(appMalloc(Width * Height * 4));
        DecodeDXT5(*Out, Src, Width, Height);
    }
    return 0;
}

// 0x0005ed3a. the format the result is in: 3 is DXT1, 5 is rgba.
BYTE UTexture::ConvertDXT(INT MipIndex, UBOOL bNoReduce, UBOOL bKeepCompressed, DWORD** Out)
{
    FMipmap& Mip = Mips[MipIndex];
    if (Mip.DataArray.Num() == 0)
        Mip.DataArray.Load();
    const DWORD* Src = reinterpret_cast<const DWORD*>(&Mip.DataArray[0]);
    UBOOL bReduced = 0;
    if (Format == 3)
        bReduced = ConvertDXT1(Src, Mip.USize, Mip.VSize, bKeepCompressed, Out);
    else if (Format == 7)
        bReduced = ConvertDXT3(Src, Mip.USize, Mip.VSize, bKeepCompressed, bNoReduce, Out);
    else if (Format == 8)
        bReduced = ConvertDXT5(Src, Mip.USize, Mip.VSize, bKeepCompressed, bNoReduce, Out);
    else
        GError->Logf(TEXT("Invalid texture format passed to ConvertDXT"));
    Mip.DataArray.Unload();
    return bReduced ? 3 : 5;
}

// 0x0005d47a, FStaticTexture::GetRawTextureData: a mip's pixels, loaded first when they were left in the file. declared by
// its callers too; ATerrainInfo::GetLayerAlpha (UnTerrain.cpp) reads through it as the pc does.
void* GetStaticTextureRawData(UTexture* Texture, INT MipIndex)
{
    if (Texture->bHasComp)
        return nullptr;
    FMipmap& Mip = Texture->Mips[MipIndex];
    if (!Texture->bParametric)
        Mip.DataArray.Load();
    if (Mip.DataArray.Num() == 0)
        GLog->Logf(TEXT("WARNING: Texture [%s] cannot be loaded."), Texture->GetPathName());
    return Mip.DataArray.Num() ? &Mip.DataArray[0] : nullptr;
}

// 0x0005e180. the renderer's view of a texture's mips.
class FStaticTexture : public FTexture
{
public:
    explicit FStaticTexture(UTexture* InTexture) : Texture(InTexture) { CacheId = MakeCacheId(RRT_Texture); }

    // 0x0005e1d8
    ~FStaticTexture() override
    {
        if (GEngine && GEngine->GRenDev)
            GEngine->GRenDev->FlushResource(CacheId);
    }

    // 0x0005c4b9
    INT GetRevision() override
    {
        if (Texture->bRealtimeChanged)
        {
            Revision++;
            Texture->bRealtimeChanged = 0;
        }
        return Revision;
    }

    // 0x0005c4d0
    INT GetWidth() override { return Texture->USize; }
    // 0x0005c4d7
    INT GetHeight() override { return Texture->VSize; }
    // 0x0005d462
    INT GetFirstMip() override { return Texture->DefaultLOD(); }
    // 0x0005d46a
    INT GetNumMips() override { return Texture->Mips.Num(); }
    // 0x0005c4de
    BYTE GetFormat() override { return Texture->Format; }
    // 0x0005c4e6
    BYTE GetUClamp() override { return Texture->UClampMode; }
    // 0x0005c4ee
    BYTE GetVClamp() override { return Texture->VClampMode; }

    // calls 0x0005d47a
    void* GetRawTextureData(INT MipIndex) override { return GetStaticTextureRawData(Texture, MipIndex); }

    // 0x0005ee34
    void UnloadRawTextureData(INT MipIndex) override
    {
        if (!Texture->bHasComp && !Texture->bParametric)
        {
            Texture->Mips[MipIndex].DataArray.Unload();
            Texture->Mips[MipIndex].DataArray.Empty();
        }
    }

    // 0x0005c4f6
    UTexture* GetUTexture() override { return Texture; }

    UBOOL GetTextureData(INT MipIndex, void* Dest, INT DestStride, BYTE DestFormat, UBOOL bColorCodeMips, UBOOL bUnload) override;

private:
    UTexture* Texture;
};

// bytes in one row of Width texels
static INT FormatPitch(BYTE Format, INT Width)
{
    switch (Format)
    {
    case 0: case 7: case 8: case 9: return Width;
    case 1: case 5: case 0xd: case 0xf: return Width << 2;
    case 2: case 10: case 0xc: case 0xe: return Width * 2;
    case 3: return Width / 2;
    case 4: return Width * 3;
    default: return 0;
    }
}

// 0x0005c674
static DWORD Pack565(const BYTE* Color)
{
    return (Color[0] >> 3) + ((Color[2] & 0xfffffff8) * 0x20 + (Color[1] & 0xfffffffc)) * 8;
}

// 0x0005d4ee. bColorCodeMips fills each mip with one flat colour so the mips in use can be seen.
UBOOL FStaticTexture::GetTextureData(INT MipIndex, void* DestData, INT DestStride, BYTE DestFormat, UBOOL bColorCodeMips, UBOOL bUnload)
{
    if (Texture->bHasComp)
        return 1;
    const BYTE SrcFormat = Texture->Format;
    FMipmap& Mip = Texture->Mips[MipIndex];
    if (!Texture->bParametric)
        Mip.DataArray.Load();
    if (Mip.DataArray.Num() == 0)
        return 0;
    BYTE* Src = &Mip.DataArray[0];
    BYTE* Dest = static_cast<BYTE*>(DestData);
    const INT BlockWidth = Mip.USize < 4 ? 4 : Mip.USize;
    const INT BlockRows = (Mip.VSize < 4 ? 4 : Mip.VSize) / 4;
    if (bColorCodeMips)
    {
        static const BYTE MipColors[12][4] = {
            {0, 0, 0xff, 0x80}, {0xff, 0, 0, 0x80}, {0, 0xff, 0, 0x80}, {0xff, 0, 0xff, 0x80},
            {0, 0xff, 0xff, 0x80}, {0xff, 0xff, 0, 0x80}, {0, 0, 0, 0x80}, {0xff, 0xff, 0xff, 0x80},
            {0xc0, 0x80, 0x40, 0x80}, {0x40, 0xc0, 0x80, 0x80}, {0x80, 0x40, 0xc0, 0x80}, {0x80, 0x80, 0x80, 0x80}};
        const INT ColorIndex = MipIndex < 0 ? 0 : (MipIndex > 10 ? 11 : MipIndex);
        const BYTE* Color = MipColors[ColorIndex];
        if (DestFormat == 3)
        {
            const DWORD Packed = Pack565(Color) & 0xffff;
            for (INT Row = 0; Row < BlockRows; Row++, Dest += DestStride)
            {
                DWORD* Out = reinterpret_cast<DWORD*>(Dest);
                for (INT Block = 0; Block < BlockWidth / 4; Block++)
                {
                    *Out++ = Packed;
                    *Out++ = 0;
                }
            }
        }
        else if (DestFormat == 7 || DestFormat == 8)
        {
            const DWORD Packed = Pack565(Color) & 0xffff;
            const DWORD Alpha0 = DestFormat == 7 ? 0x77777777 : 0xffffffff;
            const DWORD Alpha1 = DestFormat == 7 ? 0x77777777 : 0x8081ffff;
            for (INT Row = 0; Row < BlockRows; Row++, Dest += DestStride)
            {
                DWORD* Out = reinterpret_cast<DWORD*>(Dest);
                for (INT Block = 0; Block < BlockWidth / 4; Block++)
                {
                    *Out++ = Alpha0;
                    *Out++ = Alpha1;
                    *Out++ = Packed;
                    *Out++ = 0;
                }
            }
        }
        else if (DestFormat == 5)
        {
            const DWORD Packed = *reinterpret_cast<const DWORD*>(Color);
            DWORD* Out = reinterpret_cast<DWORD*>(Dest);
            for (INT Count = Mip.VSize * DestStride / 4; Count > 0; Count--)
                *Out++ = Packed;
        }
    }
    else if (DestFormat == 3 || DestFormat == 7 || DestFormat == 8)
    {
        const INT Pitch = FormatPitch(SrcFormat, BlockWidth);
        if (Pitch * 4 != DestStride)
        {
            for (INT Row = 0; Row < BlockRows; Row++, Dest += DestStride, Src += Pitch * 4)
                memcpy(Dest, Src, Pitch * 4);
        }
        else
        {
            memcpy(Dest, Src, Pitch * 4 * BlockRows);
        }
    }
    else if (SrcFormat != DestFormat)
    {
        if (SrcFormat == 0 && DestFormat == 5)
        {
            static DWORD Expanded[256];
            memcpy(Expanded, &Texture->Palette->Colors[0], Texture->Palette->Colors.Num() * 4);
            if (Texture->bMasked)
                Expanded[0] = 0;
            for (INT Y = 0; Y < Mip.VSize; Y++, Dest += DestStride & ~3, Src += Mip.USize)
            {
                DWORD* Out = reinterpret_cast<DWORD*>(Dest);
                for (INT X = 0; X < Mip.USize; X++)
                    Out[X] = Expanded[Src[X]];
            }
        }
        else if (SrcFormat == 10 && DestFormat == 5)
        {
            DWORD* Out = reinterpret_cast<DWORD*>(Dest);
            const BYTE* In = Src;
            for (INT Y = 0; Y < Mip.VSize; Y++)
            {
                for (INT X = 0; X < Mip.USize; X++, In += 2)
                    *Out++ = 0xff000000 | In[1] * 0x10101;
                Out = reinterpret_cast<DWORD*>(reinterpret_cast<BYTE*>(Out) + (DestStride - Mip.USize * 4 & ~3));
            }
        }
    }
    else
    {
        const INT Pitch = FormatPitch(SrcFormat, Mip.USize);
        if (Pitch != DestStride)
        {
            for (INT Row = 0; Row < Mip.VSize; Row++, Dest += DestStride, Src += Pitch)
                memcpy(Dest, Src, Pitch);
        }
        else
        {
            memcpy(Dest, Src, Mip.VSize * Pitch);
        }
    }
    if (bUnload && Texture->bNoRawData)
        UnloadRawTextureData(MipIndex);
    return 1;
}

UTexture::UTexture()
{
    bHasComp = 0;
    bNoRawData = 1;
    RenderInterface = new FStaticTexture(this);
    if (!(GUglyHackFlags & 8))
    {
        MipZero = FColor(0x40, 0x80, 0x40, 0);
        Format = 0;
        Palette = nullptr;
        UBits = 0;
        VBits = 0;
        USize = 0;
        VSize = 0;
        MaxColor = FColor(0xff, 0xff, 0xff, 0xff);
    }
    InternalTime[0] = 0;
    InternalTime[1] = 0;
    Specular = 1.f;
}

void UTexture::Destroy()
{
    delete RenderInterface;
    RenderInterface = nullptr;
    Super::Destroy();
}

void UTexture::PostEditChange()
{
    Super::PostEditChange();
    bRealtimeChanged = 1;
}

void UTexture::LoadMips()
{
    for (INT Index = DefaultLOD(); Index < Mips.Num(); Index++)
        Mips[Index].DataArray.Load();
}

FBaseTexture* UTexture::GetRenderInterface()
{
    return RenderInterface;
}

// 0x0005e20b. the renderer's view of a cubemap, sized from its first face.
class FStaticCubemap : public FCubemap
{
public:
    explicit FStaticCubemap(UCubemap* InCubemap) : Cubemap(InCubemap)
    {
        CacheId = static_cast<QWORD>(InCubemap ? InCubemap->GetIndex() : 0) * 0x100 + RRT_Texture;
    }

    // 0x0005c4fa. a changed face also counts as a change to the cubemap.
    INT GetRevision() override
    {
        if (Cubemap->bRealtimeChanged)
        {
            Revision++;
            Cubemap->bRealtimeChanged = 0;
            Cubemap->USize = Cubemap->Faces[0]->USize;
            Cubemap->VSize = Cubemap->Faces[0]->VSize;
        }
        for (INT Index = 0; Index < 6; Index++)
        {
            UTexture* Face = Cubemap->Faces[Index];
            if (Face && Face->bRealtimeChanged)
            {
                Revision++;
                Face->bRealtimeChanged = 0;
            }
        }
        return Revision;
    }

    // 0x0005e258
    INT GetWidth() override { return Cubemap->Faces[0] ? Cubemap->Faces[0]->RenderInterface->GetWidth() : 4; }
    // 0x0005e291
    INT GetHeight() override { return Cubemap->Faces[0] ? Cubemap->Faces[0]->RenderInterface->GetHeight() : 4; }
    // 0x0005e303
    INT GetFirstMip() override { return Cubemap->Faces[0] ? Cubemap->Faces[0]->RenderInterface->GetFirstMip() : 0; }
    // 0x0005e2ca
    INT GetNumMips() override { return Cubemap->Faces[0] ? Cubemap->Faces[0]->RenderInterface->GetNumMips() : 1; }
    // 0x0005e33b
    BYTE GetFormat() override { return Cubemap->Faces[0] ? Cubemap->Faces[0]->RenderInterface->GetFormat() : 5; }
    // 0x0005e374
    BYTE GetUClamp() override { return Cubemap->Faces[0] ? Cubemap->Faces[0]->RenderInterface->GetUClamp() : 0; }
    // 0x0005e3ac
    BYTE GetVClamp() override { return Cubemap->Faces[0] ? Cubemap->Faces[0]->RenderInterface->GetVClamp() : 0; }

    // 0x0005dad0
    FBaseTexture* GetFace(INT Face) override
    {
        UTexture* Texture = Cubemap->Faces[Face];
        if (!Texture)
            return nullptr;
        DOUBLE Time;
        memcpy(&Time, Cubemap->__LastUpdateTime, sizeof(Time));
        return Texture->Get(Time, nullptr)->GetRenderInterface();
    }

private:
    UCubemap* Cubemap;
};

// 0x00170363. the static lights touching Actor's zone, nearest first in no particular order; at most 256.
struct FEnvLightNode
{
    AActor*        Light;
    FEnvLightNode* Next;
};

static FEnvLightNode* GatherEnvLights(AActor* Actor, BYTE bSpecialLit)
{
    FEnvLightNode* List = nullptr;
    INT Count = 0;
    TTransArray<AActor*>& Actors = Actor->XLevel->Actors;
    for (INT i = 0; i < Actors.Num(); i++)
    {
        AActor* Light = Actors[i];
        if (!Light || Light->LightType != 1)
            continue;
        if (!Light->bStatic || !Light->bNoDelete || static_cast<BYTE>(Light->bSpecialLit) != bSpecialLit || Light->Region.ZoneNumber != Actor->Region.ZoneNumber || Light->LightEffect == 12)
            continue;
        const FVector Delta = Light->Location - Actor->Location;
        const FLOAT Reach = Actor->ActorRenderData->BoundingSphere.W + Light->LightRadius;
        if (Light->LightEffect != 0x13 && !(Delta.SizeSquared() <= Reach * Reach))
            continue;
        FEnvLightNode* Node = new FEnvLightNode;
        Node->Light = Light;
        Node->Next = List;
        List = Node;
        if (++Count > 0xff)
            break;
    }
    return List;
}

// a face of a dynamic cubemap, computed from the actor's lights instead of stored
class FDynamicCubemapFace : public FTexture
{
public:
    FDynamicCubemapFace() = default;

    // 0x0005ebdf
    void Init(UDynamicCubemap* InOwner, const FVector& InOrigin, const FVector& InUAxis, const FVector& InVAxis, INT InSize)
    {
        Revision = 1;
        Origin = InOrigin;
        UAxis = InUAxis;
        VAxis = InVAxis;
        Size = InSize;
        Owner = InOwner;
    }

    INT GetWidth() override { return Size; }
    INT GetHeight() override { return Size; }
    INT GetFirstMip() override { return 0; }
    INT GetNumMips() override { return 2; }
    BYTE GetFormat() override { return 5; }
    BYTE GetUClamp() override { return 1; }
    BYTE GetVClamp() override { return 1; }
    void* GetRawTextureData(INT MipIndex) override { return nullptr; }
    // 0x0005f15b. the specular pass runs while the owner's cubemap is marked for it.
    UBOOL GetTextureData(INT MipIndex, void* Dest, INT DestStride, BYTE DestFormat, UBOOL bColorCodeMips, UBOOL bUnload) override;
    void UnloadRawTextureData(INT MipIndex) override {}
    UTexture* GetUTexture() override { return nullptr; }

    void RenderSpecular(INT MipIndex, DWORD* Dest, INT DestStride);
    void RenderDiffuse(INT MipIndex, DWORD* Dest, INT DestStride);

    FVector       Origin;
    FVector       UAxis;
    FVector       VAxis;
    INT           Size = 0;
    UDynamicCubemap* Owner = nullptr;
};

static const FVector MakeUnit(FVector V)
{
    const FLOAT SizeSq = V.X * V.X + V.Y * V.Y + V.Z * V.Z;
    if (SizeSq != 0.f)
    {
        const FLOAT Inv = 1.f / appSqrt(SizeSq);
        V.X *= Inv;
        V.Y *= Inv;
        V.Z *= Inv;
    }
    return V;
}

// 0x0005db0f. faithful: a negative dot is mirrored instead of clamped.
void FDynamicCubemapFace::RenderSpecular(INT MipIndex, DWORD* Dest, INT DestStride)
{
    const INT Dim = Size >> MipIndex;
    const FLOAT Step = 1.f / static_cast<FLOAT>(Dim - 1) * 2.f;
    const FLOAT Power = Owner->SpecularPower;
    const FLOAT Brightness = static_cast<FLOAT>(Owner->SpecularBrightness);
    for (INT Row = 0; Row < Dim; Row++, Dest += DestStride / 4)
    {
        FVector Texel = Origin + VAxis * (Step * static_cast<FLOAT>(Row));
        for (INT Col = 0; Col < Dim; Col++)
        {
            const FVector N = MakeUnit(Texel);
            FLOAT Dot = N.Z;
            if (Dot < 0.f)
                Dot = 0.f - Dot;
            if (Power != 1.f)
                Dot = static_cast<FLOAT>(pow(Dot, Power));
            const DWORD Value = static_cast<BYTE>(static_cast<INT>(Brightness * Dot));
            Dest[Col] = 0xff000000 | (Value << 16) | (Value << 8) | Value;
            Texel = Texel + UAxis * Step;
        }
    }
}

// 0x0005e3e4. the 0x004310dc blend factor is never written on the xbox, so it is always 1 and the blend steps reduce away.
void FDynamicCubemapFace::RenderDiffuse(INT MipIndex, DWORD* Dest, INT DestStride)
{
    const INT Dim = Size >> MipIndex;
    if (!GCubemapManager)
        return;
    AActor* Actor = GCubemapManager->CurrentActor;
    if (!Actor)
    {
        if (!GEngine)
            return;
        Actor = GEngine->Client->Viewports[0]->Actor;
    }

    ALevelInfo* Level = Actor->Level;
    FPlane Ambient = FGetHSV(Level->AmbientHue, Level->AmbientSaturation, Level->AmbientBrightness);
    Ambient.X *= 0.5f;
    Ambient.Y *= 0.5f;
    Ambient.Z *= 0.5f;
    Ambient.W *= 0.5f;
    FColor Base(Ambient);
    const UBOOL bRemoveColor = Owner->RemoveLightColor;
    if (bRemoveColor)
    {
        const BYTE Grey = static_cast<BYTE>((static_cast<DWORD>(Base.R) + Base.G + Base.B) / 3);
        Base.R = Base.G = Base.B = Grey;
    }
    DWORD Fill = 0xff000000;
    if (Owner->AddAmbientLight)
        Fill |= (static_cast<DWORD>(Base.R) << 16) | (static_cast<DWORD>(Base.G) << 8) | Base.B;

    if (Dim > 0)
    {
        DWORD* Row = Dest;
        for (INT Y = 0; Y < Dim; Y++, Row += DestStride / 4)
            for (INT X = 0; X < Dim; X++)
                Row[X] = Fill;
    }

    FEnvLightNode* Lights = GatherEnvLights(Actor, static_cast<BYTE>(bRemoveColor));
    const FLOAT Step = 1.f / static_cast<FLOAT>(Dim - 1) * 2.f;
    const FVector UStep = UAxis * Step;
    const FVector VStep = VAxis * Step;
    const FLOAT Power = Owner->SpecularPower;
    for (FEnvLightNode* Node = Lights; Node; Node = Node->Next)
    {
        AActor* Light = Node->Light;
        FColor Color(FGetHSV(Light->LightHue, Light->LightSaturation, Owner->SpecularBrightness));
        if (bRemoveColor)
        {
            const BYTE Grey = static_cast<BYTE>((static_cast<DWORD>(Color.R) + Color.G + Color.B) / 3);
            Color.R = Color.G = Color.B = Grey;
        }
        const FVector LightDir = MakeUnit(Light->Location);
        DWORD* Row = Dest;
        for (INT Y = 0; Y < Dim; Y++, Row += DestStride / 4)
        {
            FVector Texel = Origin + VStep * static_cast<FLOAT>(Y);
            for (INT X = 0; X < Dim; X++)
            {
                const FVector N = MakeUnit(Texel);
                FLOAT Dot = N.X * LightDir.X + N.Z * LightDir.Z + N.Y * LightDir.Y;
                if (Dot <= 0.f)
                    Dot = 0.f;
                if (Power != 1.f)
                    Dot = static_cast<FLOAT>(pow(Dot, Power));
                const DWORD Old = Row[X];
                BYTE R = static_cast<BYTE>(static_cast<INT>(Dot * Color.R));
                BYTE G = static_cast<BYTE>(static_cast<INT>(Dot * Color.G));
                BYTE B = static_cast<BYTE>(static_cast<INT>(Dot * Color.B));
                const BYTE OldR = static_cast<BYTE>(Old >> 16);
                const BYTE OldG = static_cast<BYTE>(Old >> 8);
                const BYTE OldB = static_cast<BYTE>(Old);
                R = static_cast<BYTE>(R + (OldR - static_cast<BYTE>((R * OldR) >> 8)));
                G = static_cast<BYTE>(G + (OldG - static_cast<BYTE>((G * OldG) >> 8)));
                B = static_cast<BYTE>(B + (OldB - static_cast<BYTE>((B * OldB) >> 8)));
                Row[X] = (static_cast<DWORD>(Color.A) << 24) | (static_cast<DWORD>(R) << 16) | (static_cast<DWORD>(G) << 8) | B;
                Texel = Texel + UStep;
            }
        }
    }
    while (Lights)
    {
        FEnvLightNode* Next = Lights->Next;
        delete Lights;
        Lights = Next;
    }
}

// a cubemap whose six faces are lit per actor. 0x184 bytes on the xbox.
class FDynamicCubemap : public FCubemap
{
public:
    // 0x0005ee7e
    FDynamicCubemap(UDynamicCubemap* Owner, INT InSize) : Size(InSize)
    {
        CacheId = MakeCacheId(RRT_Texture);
        Revision = 1;
        const FLOAT O = 1.f;
        const FLOAT N = -1.f;
        Faces[0].Init(Owner, FVector(O, O, O), FVector(0.f, 0.f, N), FVector(0.f, N, 0.f), InSize);
        Faces[1].Init(Owner, FVector(N, O, N), FVector(0.f, 0.f, O), FVector(0.f, N, 0.f), InSize);
        Faces[2].Init(Owner, FVector(N, O, N), FVector(O, 0.f, 0.f), FVector(0.f, 0.f, O), InSize);
        Faces[3].Init(Owner, FVector(N, N, O), FVector(O, 0.f, 0.f), FVector(0.f, 0.f, N), InSize);
        Faces[4].Init(Owner, FVector(N, O, O), FVector(O, 0.f, 0.f), FVector(0.f, N, 0.f), InSize);
        Faces[5].Init(Owner, FVector(O, O, N), FVector(N, 0.f, 0.f), FVector(0.f, N, 0.f), InSize);
    }

    INT GetWidth() override { return Size; }
    INT GetHeight() override { return Size; }
    INT GetFirstMip() override { return 0; }
    INT GetNumMips() override { return 2; }
    BYTE GetFormat() override { return 5; }
    BYTE GetUClamp() override { return 1; }
    BYTE GetVClamp() override { return 1; }
    // 0x0005c5e3
    FBaseTexture* GetFace(INT Face) override { return (Face >= 0 && Face < 6) ? &Faces[Face] : nullptr; }

    FDynamicCubemapFace Faces[6];
    INT                 Size;
    // 0x180 and 0x181. set around the specular pass by code not decompiled yet.
    UBOOL               Unknown180 = 0;
    UBOOL               bSpecularPass = 0;
};

UBOOL FDynamicCubemapFace::GetTextureData(INT MipIndex, void* Dest, INT DestStride, BYTE DestFormat, UBOOL bColorCodeMips, UBOOL bUnload)
{
    if (Owner->CubemapRenderInterface && Owner->CubemapRenderInterface->bSpecularPass)
        RenderSpecular(MipIndex, static_cast<DWORD*>(Dest), DestStride);
    else
        RenderDiffuse(MipIndex, static_cast<DWORD*>(Dest), DestStride);
    return 1;
}

// 0x0005f71d
UDynamicCubemap::UDynamicCubemap()
{
    VSize = 0x100;
    USize = 0x100;
    CubemapRenderInterface = new FDynamicCubemap(this, USize);
}

UEnvLightmap::UEnvLightmap()
{
    // pc (engine 0x10551c30): 256 square. the xbox makes it 32.
    VSize = 0x100;
    USize = 0x100;
    Format = 5;
    RenderTarget = new FAuxRenderTarget(USize, VSize, Format, 1, 0);
}

void UEnvLightmap::Destroy()
{
    UTexture::Destroy();
    delete RenderTarget;
}

FBaseTexture* UEnvLightmap::GetRenderInterface()
{
    return RenderTarget;
}

void UDynamicCubemap::Destroy()
{
    delete CubemapRenderInterface;
    CubemapRenderInterface = nullptr;
    UEnvLightmap::Destroy();
}

FBaseTexture* UDynamicCubemap::GetRenderInterface()
{
    return CubemapRenderInterface;
}

static void ApplyPivot(UMaterial* Material, FMatrix& M, FLOAT UOffset, FLOAT VOffset);

// 0x0009eaba. faithful: the jitter reset for V compares against LastSu.
// both builds round the cycle count down (cvtss2si with the round-down mode), so a negative rate
// keeps the fraction in [0,1).
FMatrix* UTexOscillator::GetMatrix(FLOAT TimeSeconds)
{
    const FLOAT Su = UOscillationRate * TimeSeconds;
    const FLOAT Sv = VOscillationRate * TimeSeconds;
    const auto Frac = [](FLOAT V) { return V - static_cast<FLOAT>(appFloor(V)); };
    M = FMatrix::Identity;
    switch (UOscillationType)
    {
    case 0:
        M.M[2][0] = sinf((Frac(Su) + UOscillationPhase) * 6.2831854820251465f) * UOscillationAmplitude;
        break;
    case 1:
        M.M[0][0] = sinf((Frac(Su) + UOscillationPhase) * 6.2831854820251465f) * UOscillationAmplitude + 1.f;
        break;
    case 2:
        M.M[0][0] = sinf(UOscillationPhase * 6.2831854820251465f + Frac(Su) * 1.5707963705062866f) * UOscillationAmplitude + 1.f;
        break;
    case 3:
        if (LastSu < 1.f || Su + 1.f < LastSu)
            LastSu = static_cast<FLOAT>(appFloor(Su)) + UOscillationPhase;
        if (1.f < Su - LastSu)
        {
            CurrentUJitter = static_cast<FLOAT>(appRand()) * UOscillationAmplitude * 3.0518509447574615e-05f;
            LastSu = static_cast<FLOAT>(appFloor(Su)) + UOscillationPhase;
        }
        M.M[2][0] = CurrentUJitter;
        break;
    }
    switch (VOscillationType)
    {
    case 0:
        M.M[2][1] = sinf((Frac(Sv) + VOscillationPhase) * 6.2831854820251465f) * VOscillationAmplitude;
        break;
    case 1:
        M.M[1][1] = sinf((Frac(Sv) + VOscillationPhase) * 6.2831854820251465f) * VOscillationAmplitude + 1.f;
        break;
    case 2:
        M.M[1][1] = sinf(VOscillationPhase * 6.2831854820251465f + Frac(Sv) * 1.5707963705062866f) * VOscillationAmplitude + 1.f;
        break;
    case 3:
        if (LastSv < 1.f || Sv + 1.f < LastSu)
            LastSv = static_cast<FLOAT>(appFloor(Sv)) + VOscillationPhase;
        if (1.f < Sv - LastSv)
        {
            CurrentVJitter = static_cast<FLOAT>(appRand()) * VOscillationAmplitude * 3.0518509447574615e-05f;
            LastSv = static_cast<FLOAT>(appFloor(Sv)) + VOscillationPhase;
        }
        M.M[2][1] = CurrentVJitter;
        break;
    }
    ApplyPivot(this, M, UOffset, VOffset);
    return &M;
}

static void ApplyPivot(UMaterial* Material, FMatrix& M, FLOAT UOffset, FLOAT VOffset)
{
    if (UOffset == 0.f && VOffset == 0.f)
        return;
    const FLOAT OffU = UOffset / static_cast<FLOAT>(Material->MaterialUSize());
    const FLOAT OffV = VOffset / static_cast<FLOAT>(Material->MaterialVSize());
    FMatrix ToOrigin = FMatrix::Identity;
    ToOrigin.M[2][0] = -OffU;
    ToOrigin.M[2][1] = -OffV;
    FMatrix FromOrigin = FMatrix::Identity;
    FromOrigin.M[2][0] = OffU;
    FromOrigin.M[2][1] = OffV;
    M = ToOrigin * M * FromOrigin;
}

// 0x0002cb42. old packages flagged constant rotation, which is now a rotation type
void UTexRotator::PostLoad()
{
    UObject::PostLoad();
    if (ConstantRotation)
    {
        ConstantRotation = 0;
        TexRotationType = 1;
    }
}

// 0x0009e0a3. the phase is a rotator field added to the fraction unscaled, as on the xbox.
// both builds round the cycle count down for the fraction, as in UTexOscillator::GetMatrix.
FMatrix* UTexRotator::GetMatrix(FLOAT TimeSeconds)
{
    const auto Frac = [](FLOAT V) { return V - static_cast<FLOAT>(appFloor(V)); };
    FRotator R = Rotation;
    if (TexRotationType == 1)
    {
        R = FRotator(
            static_cast<INT>(static_cast<FLOAT>(Rotation.Pitch) * TimeSeconds) & 0xffff,
            static_cast<INT>(static_cast<FLOAT>(Rotation.Yaw) * TimeSeconds) & 0xffff,
            static_cast<INT>(static_cast<FLOAT>(Rotation.Roll) * TimeSeconds) & 0xffff);
    }
    else if (TexRotationType == 2)
    {
        const FLOAT SP = static_cast<FLOAT>(OscillationRate.Pitch) * TimeSeconds * 1.5259021893143654e-05f;
        const FLOAT SY = static_cast<FLOAT>(OscillationRate.Yaw) * TimeSeconds * 1.5259021893143654e-05f;
        const FLOAT SR = static_cast<FLOAT>(OscillationRate.Roll) * TimeSeconds * 1.5259021893143654e-05f;
        const FRotator Wave(
            static_cast<INT>(sinf((Frac(SP) + static_cast<FLOAT>(OscillationPhase.Pitch)) * 6.2831854820251465f) * static_cast<FLOAT>(OscillationAmplitude.Pitch)),
            static_cast<INT>(sinf((Frac(SY) + static_cast<FLOAT>(OscillationPhase.Yaw)) * 6.2831854820251465f) * static_cast<FLOAT>(OscillationAmplitude.Yaw)),
            static_cast<INT>(sinf((Frac(SR) + static_cast<FLOAT>(OscillationPhase.Roll)) * 6.2831854820251465f) * static_cast<FLOAT>(OscillationAmplitude.Roll)));
        R = Rotation + Wave;
    }
    M = FRotationTranslationMatrix(R, FVector(0.f, 0.f, 0.f));
    ApplyPivot(this, M, UOffset, VOffset);
    return &M;
}

// 0x0009dcff
FMatrix* UTexPanner::GetMatrix(FLOAT TimeSeconds)
{
    const FVector Direction = PanDirection.Vector();
    const FLOAT U = PanRate * Direction.X * TimeSeconds * 0.0009765625f;
    const FLOAT V = PanRate * Direction.Y * TimeSeconds * 0.0009765625f;
    M = FMatrix::Identity;
    M.M[2][0] = (U - static_cast<FLOAT>(appFloor(U))) * 1024.f;
    M.M[2][1] = (V - static_cast<FLOAT>(appFloor(V))) * 1024.f;
    return &M;
}

// 0x0009de2f
FMatrix* UTexPanner2D::GetMatrix(FLOAT TimeSeconds)
{
    const FLOAT StepU = (SpeedU / ClampedSizeU) * TimeSeconds;
    const FLOAT StepV = (SpeedV / ClampedSizeV) * TimeSeconds;
    FLOAT U = (StepU - static_cast<FLOAT>(appFloor(StepU))) * ClampedSizeU + OffsetU;
    FLOAT V = (StepV - static_cast<FLOAT>(appFloor(StepV))) * ClampedSizeV + OffsetV;
    if (1.f < ClampedSizeU && ClampedSizeU - 1.f < U)
        U -= ClampedSizeU;
    if (1.f < ClampedSizeV && ClampedSizeV - 1.f < V)
        V -= ClampedSizeV;
    M = FMatrix::Identity;
    M.M[0][0] = ScaleU;
    M.M[1][1] = ScaleV;
    M.M[2][0] = U;
    M.M[2][1] = V;
    return &M;
}

// 0x0009df9e
FMatrix* UTexScaler::GetMatrix(FLOAT TimeSeconds)
{
    M = FMatrix::Identity;
    M.M[0][0] = 1.f / UScale;
    M.M[1][1] = 1.f / VScale;
    M.M[2][0] = UOffset / static_cast<FLOAT>(MaterialUSize());
    M.M[2][1] = VOffset / static_cast<FLOAT>(MaterialVSize());
    return &M;
}

// 0x0009fa51
FMatrix* UTexOscillatorTriggered::GetMatrix(FLOAT TimeSeconds)
{
    FLOAT Time = 0.f;
    if (TriggeredTime >= 0.f)
    {
        const FLOAT Length = StopAfterPeriod / Max(UOscillationRate, VOscillationRate);
        if (!Reverse)
        {
            // pc (engine 0x10454d6e): the time itself when there is no period and no rate, where the length is not a number
            Time = TimeSeconds - TriggeredTime;
            if (Time > Length)
                Time = Length;
        }
        else
        {
            Time = Length - (TimeSeconds - TriggeredTime);
            if (Time < 0.f)
                Time = 0.f;
        }
    }
    return UTexOscillator::GetMatrix(Time);
}

// 0x0009f9dc
FMatrix* UTexPannerTriggered::GetMatrix(FLOAT TimeSeconds)
{
    FLOAT Time = 0.f;
    if (TriggeredTime >= 0.f)
    {
        const FLOAT Length = StopAfterPeriod / PanRate;
        if (!Reverse)
        {
            Time = TimeSeconds - TriggeredTime;
            if (Time > Length)
                Time = Length;
        }
        else
        {
            Time = Length - (TimeSeconds - TriggeredTime);
            if (Time < 0.f)
                Time = 0.f;
        }
    }
    return UTexPanner::GetMatrix(Time);
}

// 0x0009d62d
UMaterial* UMaterial::CheckFallback()
{
    if (FallbackMaterial && UseFallback)
        if (UMaterial* Result = FallbackMaterial->CheckFallback())
            return Result;
    return this;
}

BYTE UShader::RequiredUVStreams()
{
    BYTE Result = 1;
    UMaterial* Slots[] = { Diffuse, Opacity, Specular, SpecularityMask, SelfIllumination, SelfIlluminationMask, Detail };
    for (UMaterial* Slot : Slots)
        if (Slot)
            Result |= Slot->RequiredUVStreams();
    return Result;
}

UBOOL UShader::RequiresNormal()
{
    UMaterial* Slots[] = { Diffuse, Opacity, Specular, SpecularityMask, SelfIllumination, SelfIlluminationMask, Detail };
    for (UMaterial* Slot : Slots)
        if (Slot && Slot->RequiresNormal())
            return 1;
    return 0;
}

void UShader::PreSetMaterial(FLOAT TimeSeconds)
{
    UMaterial* Slots[] = { Diffuse, Opacity, Specular, SpecularityMask, SelfIllumination, SelfIlluminationMask, Detail };
    for (UMaterial* Slot : Slots)
        if (Slot)
            Slot->CheckFallback()->PreSetMaterial(TimeSeconds);
}

// faithful: the mask is skipped when it is one of the two materials
void UCombiner::PreSetMaterial(FLOAT TimeSeconds)
{
    if (Material1)
        Material1->CheckFallback()->PreSetMaterial(TimeSeconds);
    if (Material2)
        Material2->CheckFallback()->PreSetMaterial(TimeSeconds);
    if (Mask && Mask != Material1 && Mask != Material2)
        Mask->CheckFallback()->PreSetMaterial(TimeSeconds);
}

UBOOL UShader::CheckCircularReferences(TArray<UMaterial*>& History)
{
    if (!UMaterial::CheckCircularReferences(History))
        return 0;
    const INT Index = History.AddItem(this);
    UMaterial* Slots[] = { Diffuse, Opacity, Specular, SpecularityMask, SelfIllumination, SelfIlluminationMask, Detail };
    for (UMaterial* Slot : Slots)
        if (Slot && !Slot->CheckCircularReferences(History))
            return 0;
    History.Remove(Index);
    return 1;
}

UBOOL UCombiner::CheckCircularReferences(TArray<UMaterial*>& History)
{
    if (!UMaterial::CheckCircularReferences(History))
        return 0;
    const INT Index = History.AddItem(this);
    if ((Material1 && !Material1->CheckCircularReferences(History)) || (Material2 && !Material2->CheckCircularReferences(History)) || (Mask && !Mask->CheckCircularReferences(History)))
        return 0;
    History.Remove(Index);
    return 1;
}

UBOOL UModifier::CheckCircularReferences(TArray<UMaterial*>& History)
{
    if (!UMaterial::CheckCircularReferences(History))
        return 0;
    const INT Index = History.AddItem(this);
    if (Material && !Material->CheckCircularReferences(History))
        return 0;
    History.Remove(Index);
    return 1;
}

UBOOL UMaterialSwitch::CheckCircularReferences(TArray<UMaterial*>& History)
{
    if (!UModifier::CheckCircularReferences(History))
        return 0;
    const INT Index = History.AddItem(this);
    for (INT i = 0; i < Materials.Num(); i++)
        if (Materials[i] && !Materials[i]->CheckCircularReferences(History))
            return 0;
    History.Remove(Index);
    return 1;
}

UBOOL UMaterialSequence::CheckCircularReferences(TArray<UMaterial*>& History)
{
    if (!UModifier::CheckCircularReferences(History))
        return 0;
    const INT Index = History.AddItem(this);
    for (INT i = 0; i < SequenceItems.Num(); i++)
        if (SequenceItems[i].Material && !SequenceItems[i].Material->CheckCircularReferences(History))
            return 0;
    History.Remove(Index);
    return 1;
}

void UMaterialSequence::PostEditChange()
{
    UModifier::PostEditChange();
    CurrentTime = 0.f;
    LastTime = 0.f;
    TotalTime = 0.f;
    for (INT i = 0; i < SequenceItems.Num(); i++)
        TotalTime += SequenceItems[i].Time;
}

BYTE UTexModifier::RequiredUVStreams()
{
    const BYTE Base = Material ? Material->RequiredUVStreams() : 1;
    return TexCoordSource < 8 ? static_cast<BYTE>((1 << TexCoordSource) | Base) : Base;
}

FMatrix* UTexEnvMap::GetMatrix(FLOAT TimeSeconds)
{
    static const BYTE Sources[8] = { 10, 11, 14, 15, 16, 17, 18, 19 };
    if (EnvMapType < 8)
        TexCoordSource = Sources[EnvMapType];
    return nullptr;
}

// 0x0009f793
FColor UFadeColor::GetColor(FLOAT TimeSeconds)
{
    const FLOAT T = (FadePhase + TimeSeconds) / FadePeriod;
    FLOAT Blend;
    if (ColorFadeType == 1)
        Blend = static_cast<FLOAT>((cos(T * 1.5707963705062866f) + 1.0) * 0.5);
    else if (ColorFadeType == 0)
    {
        const INT Whole = appFloor(T); // 0x0009f8d0, pc (engine 0x10454b80): rounds down, so a negative phase fades too
        Blend = T - static_cast<FLOAT>(Whole);
        if (Whole % 2 == 0)
            Blend = 1.f - Blend;
    }
    else
        return Color1;
    const FLOAT Other = 1.f - Blend;
    const FLOAT Scale = 0.003921568859368563f;
    FPlane Result;
    Result.X = static_cast<FLOAT>(Color1.R) * Scale * Blend + static_cast<FLOAT>(Color2.R) * Scale * Other;
    Result.Y = static_cast<FLOAT>(Color1.G) * Scale * Blend + static_cast<FLOAT>(Color2.G) * Scale * Other;
    Result.Z = static_cast<FLOAT>(Color1.B) * Scale * Blend + static_cast<FLOAT>(Color2.B) * Scale * Other;
    Result.W = static_cast<FLOAT>(Color1.A) * Scale * Blend + static_cast<FLOAT>(Color2.A) * Scale * Other;
    return FColor(Result);
}

UCubemap::UCubemap()
{
    CubemapRenderInterface = new FStaticCubemap(this);
}

void UCubemap::Destroy()
{
    delete CubemapRenderInterface;
    CubemapRenderInterface = nullptr;
    Super::Destroy();
}

FBaseTexture* UCubemap::GetRenderInterface()
{
    return CubemapRenderInterface;
}

// each wrapper writes its settings into the shared shader for one draw and puts the old values back.

static FPlane ColorPlane(const FColor& Color, FLOAT Alpha)
{
    const FLOAT Scale = 1.f / 255.f;
    return FPlane(Color.R * Scale, Color.G * Scale, Color.B * Scale, Alpha);
}

// 0x0011cae2
INT UHsBumpDiffBlend::SetupShaderWrapper(FRenderInterface* RI)
{
    UHardwareShader* Shader = ShaderImplementation;
    if (!Shader)
        return 0;
    UBitmapMaterial* OldDiffuse = Shader->Textures[0];
    UBitmapMaterial* OldNormal = Shader->Textures[1];
    UBitmapMaterial* OldBlend = Shader->Textures[3];
    const FPlane OldScale = Shader->VSConstants[0].Value;

    Shader->Textures[0] = reinterpret_cast<UBitmapMaterial*>(DiffuseTexture);
    Shader->Textures[1] = reinterpret_cast<UBitmapMaterial*>(NormalMap);
    Shader->Textures[3] = reinterpret_cast<UBitmapMaterial*>(BlendTexture);
    Shader->VSConstants[0].Value.X = DiffUVScale;
    Shader->VSConstants[0].Value.Y = BumpUVScale;
    Shader->VSConstants[0].Value.Z = BlendUVScale;
    FallbackMaterial = Shader->Textures[0];
    RI->SetHardwareShaderMaterial(Shader, nullptr, nullptr);

    Shader->Textures[0] = OldDiffuse;
    Shader->Textures[1] = OldNormal;
    Shader->Textures[3] = OldBlend;
    Shader->VSConstants[0].Value = OldScale;
    return 0;
}

template <typename T>
static void SetupMaskedBlend(T* Self, FRenderInterface* RI)
{
    UHardwareShader* Shader = Self->ShaderImplementation;
    if (!Shader)
        return;
    UBitmapMaterial* OldDiffuse = Shader->Textures[0];
    UBitmapMaterial* OldNormal = Shader->Textures[1];
    UBitmapMaterial* OldBlend = Shader->Textures[3];
    const FPlane OldPS2 = Shader->PSConstants[2].Value;
    const FPlane OldPS3 = Shader->PSConstants[3].Value;
    const FPlane OldScale = Shader->VSConstants[0].Value;

    Shader->Textures[0] = reinterpret_cast<UBitmapMaterial*>(Self->DiffuseTexture);
    Shader->Textures[1] = reinterpret_cast<UBitmapMaterial*>(Self->NormalMap);
    Shader->Textures[3] = reinterpret_cast<UBitmapMaterial*>(Self->BlendTexture);
    Shader->VSConstants[0].Value.X = Self->DiffUVScale;
    Shader->VSConstants[0].Value.Y = Self->BumpUVScale;
    Shader->VSConstants[0].Value.Z = Self->BlendUVScale;
    const FLOAT Blend = Self->VertexToTextureBlend * (1.f / 255.f);
    Shader->PSConstants[2].Value.W = Blend;
    Shader->PSConstants[3].Value.W = 1.f - Blend;
    Self->FallbackMaterial = Shader->Textures[0];
    RI->SetHardwareShaderMaterial(Shader, nullptr, nullptr);

    Shader->Textures[0] = OldDiffuse;
    Shader->Textures[1] = OldNormal;
    Shader->Textures[3] = OldBlend;
    Shader->PSConstants[2].Value = OldPS2;
    Shader->PSConstants[3].Value = OldPS3;
    Shader->VSConstants[0].Value = OldScale;
}

// 0x0011cbb9
INT UHsBumpDiffBlendMask::SetupShaderWrapper(FRenderInterface* RI)
{
    SetupMaskedBlend(this, RI);
    return 0;
}

// 0x0011cbb9
INT UHsBumpDiffBlendMaskIllum::SetupShaderWrapper(FRenderInterface* RI)
{
    SetupMaskedBlend(this, RI);
    return 0;
}

// 0x0011c9a1
INT UHsBumpDiffSpec::SetupShaderWrapper(FRenderInterface* RI)
{
    UHardwareShader* Shader = ShaderImplementation;
    if (!Shader)
        return 0;
    UBitmapMaterial* OldDiffuse = Shader->Textures[0];
    UBitmapMaterial* OldNormal = Shader->Textures[1];
    const FPlane OldPS0 = Shader->PSConstants[0].Value;
    const FPlane OldScale = Shader->VSConstants[0].Value;

    Shader->Textures[0] = reinterpret_cast<UBitmapMaterial*>(DiffuseTexture);
    Shader->Textures[1] = reinterpret_cast<UBitmapMaterial*>(NormalMap);
    const FLOAT Half = 1.f / 510.f;
    Shader->PSConstants[0].Value.X = static_cast<FLOAT>(255 - SpecularTint.R - Specularity) * Half + 0.5f;
    Shader->PSConstants[0].Value.Y = static_cast<FLOAT>(255 - SpecularTint.G - Specularity) * Half + 0.5f;
    Shader->PSConstants[0].Value.Z = static_cast<FLOAT>(255 - SpecularTint.B - Specularity) * Half + 0.5f;
    Shader->VSConstants[0].Value.X = DiffUVScale;
    Shader->VSConstants[0].Value.Y = BumpUVScale;
    FallbackMaterial = Shader->Textures[0];
    RI->SetHardwareShaderMaterial(Shader, nullptr, nullptr);

    Shader->Textures[0] = OldDiffuse;
    Shader->Textures[1] = OldNormal;
    Shader->PSConstants[0].Value = OldPS0;
    Shader->VSConstants[0].Value = OldScale;
    return 0;
}

// 0x0011cfc1
INT UHsFalloff::SetupShaderWrapper(FRenderInterface* RI)
{
    UHardwareShader* Shader = ShaderImplementation;
    if (!Shader)
        return 0;
    UBitmapMaterial* OldDiffuse = Shader->Textures[0];
    UBitmapMaterial* OldGradient = Shader->Textures[1];
    const FPlane OldPS0 = Shader->PSConstants[0].Value;
    const FPlane OldPS1 = Shader->PSConstants[1].Value;
    const FLOAT OldBlendMode = Shader->PSConstants[2].Value.W;
    const FPlane OldVS0 = Shader->VSConstants[0].Value;
    const FPlane OldVS1 = Shader->VSConstants[1].Value;
    const BYTE OldSrc = Shader->SrcBlend;
    const BYTE OldDest = Shader->DestBlend;
    const UBOOL OldZTest = Shader->ZTest;
    const UBOOL OldZWrite = Shader->ZWrite;

    Shader->VSConstants[0].Value.X = UOscilationRate;
    Shader->VSConstants[0].Value.Y = VOscilationRate;
    Shader->VSConstants[1].Value.X = UPanRate;
    Shader->VSConstants[1].Value.Y = VPanRate;
    Shader->Textures[0] = reinterpret_cast<UBitmapMaterial*>(DiffuseTexture);
    Shader->Textures[1] = reinterpret_cast<UBitmapMaterial*>(FalloffGradient);
    Shader->PSConstants[0].Value = ColorPlane(DiffuseTint, DiffuseTint.A * (1.f / 255.f));
    Shader->PSConstants[1].Value = ColorPlane(GradientTint, GradientTint.A * (1.f / 255.f));
    Shader->PSConstants[2].Value.W = GradientBlendMode;
    Shader->SrcBlend = SrcBlend;
    Shader->DestBlend = DestBlend;
    Shader->ZTest = ZTest;
    Shader->ZWrite = ZWrite;
    FallbackMaterial = Shader->Textures[0];
    RI->SetHardwareShaderMaterial(Shader, nullptr, nullptr);

    Shader->Textures[0] = OldDiffuse;
    Shader->Textures[1] = OldGradient;
    Shader->PSConstants[0].Value = OldPS0;
    Shader->PSConstants[1].Value = OldPS1;
    // the xbox puts the saved w back into x
    Shader->PSConstants[2].Value.X = OldBlendMode;
    Shader->VSConstants[0].Value = OldVS0;
    Shader->VSConstants[1].Value = OldVS1;
    Shader->SrcBlend = OldSrc;
    Shader->DestBlend = OldDest;
    Shader->ZTest = OldZTest;
    Shader->ZWrite = OldZWrite;
    return 0;
}

// 0x0011cee0
INT UHsHologram::SetupShaderWrapper(FRenderInterface* RI)
{
    UHardwareShader* Shader = ShaderImplementation;
    if (!Shader)
        return 0;
    UBitmapMaterial* OldTexture = Shader->Textures[0];
    const FPlane OldColor = Shader->PSConstants[1].Value;

    if (DiffuseTexture)
        Shader->Textures[1] = reinterpret_cast<UBitmapMaterial*>(DiffuseTexture);
    if (!UseMarkerColorInstead)
        Shader->PSConstants[1].Value = ColorPlane(HologramColor, 1.f);
    FallbackMaterial = Shader->Textures[1];
    RI->SetHardwareShaderMaterial(Shader, nullptr, nullptr);

    // the xbox saves texture 0 and restores it into texture 1
    Shader->Textures[1] = OldTexture;
    if (!UseMarkerColorInstead)
        Shader->PSConstants[1].Value = OldColor;
    return 0;
}

// 0x0011ccff
INT UHsWorldDistortion::SetupShaderWrapper(FRenderInterface* RI)
{
    UHardwareShader* Shader = ShaderImplementation;
    if (!Shader)
        return 0;
    const FPlane OldVS4 = Shader->VSConstants[4].Value;
    const FPlane OldVS6 = Shader->VSConstants[6].Value;
    const FPlane OldVS11 = Shader->VSConstants[11].Value;
    const FPlane OldVS12 = Shader->VSConstants[12].Value;
    const FLOAT OldAlpha = Shader->PSConstants[0].Value.W;
    const UBOOL OldBlending = Shader->AlphaBlending;

    Shader->VSConstants[4].Value.X = WorldDistortion;
    Shader->VSConstants[4].Value.Y = WorldDistortion;
    Shader->VSConstants[6].Value.X = WobbleScale;
    Shader->VSConstants[6].Value.Y = WobbleSpeed;
    Shader->VSConstants[6].Value.Z = WobbleAmplitute;
    const FLOAT Scale = 1.f / 255.f;
    Shader->VSConstants[11].Value.X = ColorVariation.R * Scale;
    Shader->VSConstants[11].Value.Y = ColorVariation.G * Scale;
    Shader->VSConstants[11].Value.Z = ColorVariation.B * Scale;
    Shader->VSConstants[12].Value.X = ColorAdd.R * Scale;
    Shader->VSConstants[12].Value.Y = ColorAdd.G * Scale;
    Shader->VSConstants[12].Value.Z = ColorAdd.B * Scale;
    if (Alpha != 0xff)
    {
        Shader->AlphaBlending = 1;
        Shader->PSConstants[0].Value.W = Alpha * Scale;
    }
    FallbackMaterial = Shader->Textures[0];
    RI->SetHardwareShaderMaterial(Shader, nullptr, nullptr);

    Shader->VSConstants[4].Value = OldVS4;
    Shader->VSConstants[6].Value = OldVS6;
    Shader->VSConstants[11].Value = OldVS11;
    Shader->VSConstants[12].Value = OldVS12;
    Shader->AlphaBlending = OldBlending;
    Shader->PSConstants[0].Value.W = OldAlpha;
    return 0;
}

// ---------------------------------------------------------------------------------------------- edit hooks

void UModifier::PostEditChange()
{
    UObject::PostEditChange();
    if (Material == this)
        Material = nullptr;
    GetOutermostPackage()->bDirty = 1;
}

void UCombiner::PostEditChange()
{
    UObject::PostEditChange();
    if (Material1 == this)
        Material1 = nullptr;
    if (Material2 == this)
        Material2 = nullptr;
    GetOutermostPackage()->bDirty = 1;
}

void UMaterialSwitch::PostEditChange()
{
    UModifier::PostEditChange();
    Material = (Current < 0 || Current >= Materials.Num()) ? nullptr : Materials[Current];
}

void UTexCoordSource::PostEditChange()
{
    UModifier::PostEditChange();
    SourceChannel = Clamp<INT>(SourceChannel, 0, 7);
    TexCoordSource = static_cast<BYTE>(SourceChannel);
}

void UTexOscillator::PostEditChange()
{
    UModifier::PostEditChange();
    LastSv = 0.f;
    LastSu = 0.f;
}

void UShader::PostEditChange()
{
    UObject::PostEditChange();
    GetOutermostPackage()->bDirty = 1;
}

void UFinalBlend::PostEditChange()
{
    UModifier::PostEditChange();
    GetOutermostPackage()->bDirty = 1;
}

void UScriptedTexture::Destroy()
{
    Super::Destroy();
    delete RenderTarget;
}

void UScriptedTexture::PostEditChange()
{
    UObject::PostEditChange();
    Revision++;
    USize = UClamp;
    VSize = VClamp;
}

void UMovie::Destroy()
{
    if (FMovie)
    {
        FMovie->StopNow();
        delete FMovie;
        FMovie = nullptr;
    }
    UObject::Destroy();
}

void UMovie::Serialize(FArchive& Ar)
{
    UObject::Serialize(Ar);
    // both builds pass only memory-counting archives on to the movie (archive flag 0x13)
    if (FMovie && Ar.IsCountingMem())
        FMovie->Serialize(Ar);
}

UMovieTexture::UMovieTexture()
{
    Movie = nullptr;
    bHasComp = 1;
    SetFlags(RF_SourceModified);
    Format = 0xd;
    UClampMode = 1;
    VClampMode = 1;
}

UBOOL UTerrainMaterial::HasFallback()
{
    if (UseFallback || Layers.Num() == 0)
        return 0;
    UShader* Shader = Cast<UShader>(Layers[0].Texture);
    return Shader ? Shader->HasFallback() : 0;
}

// 0x0005df08, slot 0xb8. name invented; flag 2 zeroes every mip (0x0005dec8).
void UTexture::ClearMips(DWORD Flags)
{
    if (!(Flags & 2))
        return;
    for (INT i = 0; i < Mips.Num(); i++)
        if (Mips[i].DataArray.Num())
            memset(Mips[i].DataArray.GetData(), 0, Mips[i].DataArray.Num());
}

void UMaterialSequence::Serialize(FArchive& Ar)
{
    if (Ar.IsSaving())
        Material = nullptr;
    UMaterial::Serialize(Ar);
}

void UMaterial::Destroy()
{
    ClearCachedPasses();
    UObject::Destroy();
}

UMaterial* UShader::CheckFallback()
{
    if (!UseFallback)
        return this;
    if (FallbackMaterial)
        return FallbackMaterial->CheckFallback();
    return Diffuse ? Diffuse->CheckFallback() : nullptr;
}

BYTE UCombiner::RequiredUVStreams()
{
    const BYTE Streams1 = Material1 ? Material1->RequiredUVStreams() : 1;
    const BYTE Streams2 = Material2 ? Material2->RequiredUVStreams() : 1;
    return Streams1 | Streams2;
}
