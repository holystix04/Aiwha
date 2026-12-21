// the pc's video settings, as its windows and direct3d drivers and its exe kept them. see PortVideo.h.
#include "PortVideo.h"

#include <algorithm>
#include <cmath>

// past the next x or X, or the empty string when there is none, as windrv's SETRES steps through its argument
static const TCHAR* AfterX(const TCHAR* Str)
{
    const TCHAR* At = appStrchr(Str, 'x');
    if (!At)
        At = appStrchr(Str, 'X');
    return At ? At + 1 : TEXT("");
}

// windrv.dll 0x11105ec0, the SETRES and TEMPSETRES branches
FPortResolution PortParseResolution(const TCHAR* Str)
{
    FPortResolution Result;
    Result.X = appAtoi(Str);
    const TCHAR* YText = AfterX(Str);
    Result.Y = appAtoi(YText);
    const TCHAR* DepthText = AfterX(YText);
    Result.Depth = appAtoi(DepthText);
    if (appStrchr(DepthText, 'w') || appStrchr(DepthText, 'W'))
        Result.Mode = 0;
    else if (appStrchr(DepthText, 'f') || appStrchr(DepthText, 'F'))
        Result.Mode = 1;
    return Result;
}

INT PortColorBytes(INT Depth)
{
    if (Depth == 16)
        return 2;
    return Depth == 24 || Depth == 32 ? 4 : 0;
}

// d3ddrv.dll 0x10016ac0: pow(step / 255, 1 / gamma), times 65535 and clamped
FLOAT PortGammaRamp(INT Step, FLOAT Gamma)
{
    if (Gamma <= 0.f)
        Gamma = 1.f;
    const FLOAT Value = static_cast<FLOAT>(std::pow(Step * (1.0 / 255.0), 1.0 / Gamma));
    return Clamp(Value, 0.f, 1.f);
}

FString PortResolutionText(INT X, INT Y)
{
    return FString::Printf(TEXT("%ix%i"), X, Y);
}

static UBOOL ReadResolution(const FString& Text, INT& X, INT& Y)
{
    const FPortResolution Size = PortParseResolution(*Text);
    X = Size.X;
    Y = Size.Y;
    return X > 0 && Y > 0;
}

void PortAddMenuResolutions(TArray<FString>& Items, const TArray<FString>& Extra)
{
    for (INT i = 0; i < Extra.Num(); i++)
    {
        INT X, Y;
        if (!ReadResolution(Extra[i], X, Y))
            continue;
        const FString Text = PortResolutionText(X, Y);
        UBOOL bFound = 0;
        for (INT j = 0; j < Items.Num() && !bFound; j++)
            bFound = Items[j] == Text;
        if (bFound)
            continue;
        // before the first listed size that is larger
        INT At = 0;
        for (; At < Items.Num(); At++)
        {
            INT ItemX, ItemY;
            if (!ReadResolution(Items[At], ItemX, ItemY))
                continue;
            const QWORD Area = static_cast<QWORD>(X) * Y, ItemArea = static_cast<QWORD>(ItemX) * ItemY;
            if (ItemArea > Area || (ItemArea == Area && ItemX > X))
                break;
        }
        // a zeroed FString is an empty one
        Items.InsertZeroed(At);
        Items[At] = Text;
    }
}

// the wide sizes of the port's earlier video menu
static const INT Wide[][2] = {
    {1280, 720}, {1280, 800}, {1366, 768}, {1440, 900}, {1600, 900}, {1680, 1050}, {1920, 1080}, {1920, 1200},
    {2560, 1080}, {2560, 1440}, {2560, 1600}, {3440, 1440}, {3840, 2160},
};

TArray<FString> PortExtraResolutions(INT DesktopX, INT DesktopY, INT WindowedX, INT WindowedY, INT FullscreenX, INT FullscreenY)
{
    TArray<FString> Extra;
    if (DesktopX > 0 && DesktopY > 0)
    {
        Extra.AddItem(PortResolutionText(DesktopX, DesktopY));
        for (const auto& Size : Wide)
        {
            if (Size[0] <= DesktopX && Size[1] <= DesktopY)
                Extra.AddItem(PortResolutionText(Size[0], Size[1]));
        }
    }
    if (WindowedX > 0 && WindowedY > 0)
        Extra.AddItem(PortResolutionText(WindowedX, WindowedY));
    if (FullscreenX > 0 && FullscreenY > 0)
        Extra.AddItem(PortResolutionText(FullscreenX, FullscreenY));
    return Extra;
}

TArray<FString> PortFullscreenResolutions(INT DesktopX, INT DesktopY, INT FullscreenX, INT FullscreenY)
{
    TArray<FString> Extra;
    if (DesktopX > 0 && DesktopY > 0)
    {
        Extra.AddItem(PortResolutionText(DesktopX, DesktopY));
        // of the desktop's shape: width over height within a hundredth of the desktop's (1366x768 is 16:9, and
        // 2560x1080 is 3440x1440's)
        for (const auto& Size : Wide)
        {
            const double Shape = static_cast<double>(Size[0]) * DesktopY / (static_cast<double>(DesktopX) * Size[1]);
            if (Size[0] <= DesktopX && Size[1] <= DesktopY && std::fabs(Shape - 1.0) <= 0.01)
                Extra.AddItem(PortResolutionText(Size[0], Size[1]));
        }
    }
    if (FullscreenX > 0 && FullscreenY > 0)
        Extra.AddItem(PortResolutionText(FullscreenX, FullscreenY));
    return Extra;
}

// the exe's 0x10902de0: each value the quality section has is copied into the client's section
static void CopyQualitySection(const TCHAR* Section, const TCHAR* ClientSection, const TCHAR* Ini)
{
    static const TCHAR* const Keys[] = {
        TEXT("WindowedViewportX"), TEXT("WindowedViewportY"), TEXT("FullscreenViewportX"), TEXT("FullscreenViewportY"),
        TEXT("TextureDetailInterface"), TEXT("TextureDetailTerrain"), TEXT("TextureDetailWeaponSkin"),
        TEXT("TextureDetailPlayerSkin"), TEXT("TextureDetailWorld"), TEXT("TextureDetailRenderMap"),
        TEXT("TextureDetailLightmap"), TEXT("DropLODBy"), TEXT("Shadows"), TEXT("Bumpmapping"), TEXT("BumpmappingQuality"),
        TEXT("BlurEnabled"), TEXT("BloomQuality"), TEXT("Projectors"), TEXT("FSAA"),
    };
    for (const TCHAR* Key : Keys)
    {
        FString Value;
        if (GConfig->GetString(Section, Key, Value, Ini))
            GConfig->SetString(ClientSection, Key, *Value, Ini);
    }
}

// exe 0x109040b0
FString PortSetInitialConfiguration(const TCHAR* Ini, const TCHAR* ClientSection, const TCHAR* Card, INT DesktopX, INT DesktopY)
{
    FString Known;
    GConfig->GetString(TEXT("VideoSettings"), TEXT("VideoCard"), Known, Ini);
    if (Known == Card)
        return TEXT("");
    GConfig->SetString(TEXT("VideoSettings"), TEXT("VideoCard"), Card, Ini);

    FString Section = TEXT("GraphicsQualityHighest");
    FString Bloom;
    if (GConfig->GetString(Card, TEXT("BloomQuality"), Bloom, Ini))
        Section = Card;
    CopyQualitySection(*Section, ClientSection, Ini);
    // port: the desktop's size for full screen, and for the window only when the section's does not fit on it
    if (DesktopX > 0 && DesktopY > 0)
    {
        GConfig->SetInt(ClientSection, TEXT("FullscreenViewportX"), DesktopX, Ini);
        GConfig->SetInt(ClientSection, TEXT("FullscreenViewportY"), DesktopY, Ini);
        INT WindowX = 0, WindowY = 0;
        GConfig->GetInt(ClientSection, TEXT("WindowedViewportX"), WindowX, Ini);
        GConfig->GetInt(ClientSection, TEXT("WindowedViewportY"), WindowY, Ini);
        if (WindowX <= 0 || WindowY <= 0 || WindowX > DesktopX || WindowY > DesktopY)
        {
            GConfig->SetInt(ClientSection, TEXT("WindowedViewportX"), DesktopX, Ini);
            GConfig->SetInt(ClientSection, TEXT("WindowedViewportY"), DesktopY, Ini);
        }
    }
    GConfig->SetString(TEXT("VideoSettings"), TEXT("DefaultConfig"), *Section, Ini);
    GConfig->Flush(0, Ini);
    return Section;
}
