#pragma once

#include "Core.h"

// the video settings as the pc's windows and direct3d drivers (windrv.dll, d3ddrv.dll) kept them: the window's size in
// the client's WindowedViewportX/Y, the full screen size in its FullscreenViewportX/Y, whether the game starts full
// screen in its StartupFullscreen, and the first run's choice of a quality section in the exe. these parts need no
// window, so tests run them.

// a SETRES or TEMPSETRES argument as the pc's windows viewport read it (windrv.dll 0x11105ec0): "1024x768", then an
// optional colour depth after a second x ("1024x768x32"), and after the depth a w for a window or an f for full screen.
// faithful: the w or f is only looked for after a depth, so "1024x768w" keeps the current mode.
// Mode is -1 to keep the current mode, 0 for a window, 1 for full screen.
struct FPortResolution
{
    INT X = 0;
    INT Y = 0;
    INT Depth = 0;
    INT Mode = -1;
};
FPortResolution PortParseResolution(const TCHAR* Str);
// the colour bytes the render device takes for a depth: 2 for 16, 4 for 24 or 32, else 0 for the current one
INT PortColorBytes(INT Depth);

// one entry of d3ddrv's gamma ramp (UD3DRenderDevice::UpdateGamma, 0x10016ac0) as a fraction of full scale: the 256
// steps raised to 1 / gamma
FLOAT PortGammaRamp(INT Step, FLOAT Gamma);

// "WxH" as the graphics menu lists sizes and GETCURRENTRES gives them
FString PortResolutionText(INT X, INT Y);
// the graphics menu's sizes with these sizes added where they are missing, in order of area and then width.
// port: the pc's list is fixed in the menu's defaults and stops at 1600x1200, all 4:3 or 5:4.
void PortAddMenuResolutions(TArray<FString>& Items, const TArray<FString>& Extra);
// the sizes the port adds to the menu in a window: the desktop's, the client's own two, and the wide sizes that fit
// the desktop
TArray<FString> PortExtraResolutions(INT DesktopX, INT DesktopY, INT WindowedX, INT WindowedY, INT FullscreenX, INT FullscreenY);
// the sizes the port adds to the menu in full screen, where the frame is drawn at the size chosen and shown scaled to
// the screen, as the pc changed the display's mode: the desktop's, the usual smaller sizes of the desktop's shape, and
// the client's full screen size. the pc's own 4:3 and 5:4 sizes stay in the list.
TArray<FString> PortFullscreenResolutions(INT DesktopX, INT DesktopY, INT FullscreenX, INT FullscreenY);

// the first run's video settings, after the exe's SetInitialConfiguration (0x109040b0): when [VideoSettings] VideoCard
// does not name this card, it is set to it and one quality section's values are copied into the client's section, and
// the section is kept as [VideoSettings] DefaultConfig for the graphics menu's SET RECOMMENDED. a section named after
// the card that has a BloomQuality is used if there is one.
// port: the pc measured the card's memory and speed and picked one of GraphicsQualityLowest to GraphicsQualityHighest.
// every card that runs opengl 4.5 is far past the highest section's needs, so it is the highest, and the full screen
// size is the desktop's (when the host knows it) instead of the section's 1024x768; so is the window's when the
// section's does not fit on the desktop.
// gives the section copied, or an empty string when the settings were already made for this card.
FString PortSetInitialConfiguration(const TCHAR* Ini, const TCHAR* ClientSection, const TCHAR* Card, INT DesktopX, INT DesktopY);
