#import <Cocoa/Cocoa.h>
#import <GameController/GameController.h>
#import <QuartzCore/CAMetalLayer.h>
#include <execinfo.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>
#include "PortApp.h"

using namespace port;

namespace {

int (*GGame)(int, char**);
int GArgc;
char** GArgv;
NSDate* GStartTime;
volatile bool GKeys[128];
std::atomic<bool> GQuitRequested{false};

void* GameThread(void*)
{
    exit(GGame(GArgc, GArgv));
    return nullptr;
}

void InstallKeyMonitor()
{
    NSEventMask Mask = NSEventMaskKeyDown | NSEventMaskKeyUp | NSEventMaskFlagsChanged;
    [NSEvent addLocalMonitorForEventsMatchingMask:Mask handler:^NSEvent*(NSEvent* Event) {
        const unsigned short Code = Event.keyCode;
        if (Code >= 128)
            return Event;
        if (Event.type == NSEventTypeFlagsChanged)
        {
            if (Code == 56)
                GKeys[Code] = (Event.modifierFlags & NSEventModifierFlagShift) != 0;
            return Event;
        }
        // command key shortcuts stay with the system
        if (Event.modifierFlags & NSEventModifierFlagCommand)
            return Event;
        GKeys[Code] = Event.type == NSEventTypeKeyDown;
        return nil;
    }];
}

std::mutex GMouseLock;
MouseState GMouse;
float GWheelRest;

// the part of the view the game image covers, as the layer's gravity places it
NSRect ImageRect(NSView* View)
{
    const NSRect Bounds = View.bounds;
    CALayer* Layer = View.layer;
    if (![Layer isKindOfClass:[CAMetalLayer class]] || ![Layer.contentsGravity isEqualToString:kCAGravityResizeAspect])
        return Bounds;
    const CGSize Size = static_cast<CAMetalLayer*>(Layer).drawableSize;
    if (Size.width <= 0 || Size.height <= 0)
        return Bounds;
    const CGFloat Scale = fmin(Bounds.size.width / Size.width, Bounds.size.height / Size.height);
    const CGFloat W = Size.width * Scale, H = Size.height * Scale;
    return NSMakeRect(Bounds.origin.x + (Bounds.size.width - W) * 0.5, Bounds.origin.y + (Bounds.size.height - H) * 0.5, W, H);
}

void InstallMouseMonitor()
{
    NSEventMask Mask = NSEventMaskMouseMoved | NSEventMaskLeftMouseDragged | NSEventMaskRightMouseDragged | NSEventMaskOtherMouseDragged
        | NSEventMaskLeftMouseDown | NSEventMaskLeftMouseUp | NSEventMaskRightMouseDown | NSEventMaskRightMouseUp
        | NSEventMaskOtherMouseDown | NSEventMaskOtherMouseUp | NSEventMaskScrollWheel;
    [NSEvent addLocalMonitorForEventsMatchingMask:Mask handler:^NSEvent*(NSEvent* Event) {
        NSView* View = Event.window.contentView;
        if (!View.layer)
            return Event;
        const NSPoint Point = [View convertPoint:Event.locationInWindow fromView:nil];
        const NSRect Image = ImageRect(View);
        std::lock_guard<std::mutex> Guard(GMouseLock);
        GMouse.X = (Point.x - Image.origin.x) / Image.size.width;
        GMouse.Y = 1.f - (Point.y - Image.origin.y) / Image.size.height;
        GMouse.Inside = GMouse.X >= 0.f && GMouse.X < 1.f && GMouse.Y >= 0.f && GMouse.Y < 1.f;
        const int Bit = Event.type == NSEventTypeLeftMouseDown || Event.type == NSEventTypeLeftMouseUp ? MOUSE_Left
            : Event.type == NSEventTypeRightMouseDown || Event.type == NSEventTypeRightMouseUp ? MOUSE_Right : MOUSE_Middle;
        switch (Event.type)
        {
        case NSEventTypeLeftMouseDown:
        case NSEventTypeRightMouseDown:
        case NSEventTypeOtherMouseDown:
            // a press on the title bar or the bars beside the image is not the game's
            if (GMouse.Inside)
                GMouse.Buttons |= Bit;
            break;
        case NSEventTypeLeftMouseUp:
        case NSEventTypeRightMouseUp:
        case NSEventTypeOtherMouseUp:
            GMouse.Buttons &= ~Bit;
            break;
        case NSEventTypeScrollWheel:
        {
            // trackpads send many small precise deltas; about 16 points make one notch
            GWheelRest += Event.hasPreciseScrollingDeltas ? Event.scrollingDeltaY / 16.f : Event.scrollingDeltaY;
            const int Notches = static_cast<int>(GWheelRest);
            GMouse.Wheel += Notches;
            GWheelRest -= Notches;
            break;
        }
        default:
            break;
        }
        return Event;
    }];
}

// the standard menus: the app menu, full screen in View, and the Window menu
void BuildMenuBar()
{
    NSMenu* Bar = [NSMenu new];
    auto AddMenu = [&](NSString* Title) {
        NSMenuItem* Item = [Bar addItemWithTitle:Title action:nil keyEquivalent:@""];
        NSMenu* Menu = [[NSMenu alloc] initWithTitle:Title];
        Item.submenu = Menu;
        return Menu;
    };
    NSMenu* App = AddMenu(@"Delta Squad");
    [App addItemWithTitle:@"Hide Delta Squad" action:@selector(hide:) keyEquivalent:@"h"];
    NSMenuItem* HideOthers = [App addItemWithTitle:@"Hide Others" action:@selector(hideOtherApplications:) keyEquivalent:@"h"];
    HideOthers.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagOption;
    [App addItemWithTitle:@"Show All" action:@selector(unhideAllApplications:) keyEquivalent:@""];
    [App addItem:[NSMenuItem separatorItem]];
    [App addItemWithTitle:@"Quit Delta Squad" action:@selector(terminate:) keyEquivalent:@"q"];

    NSMenu* View = AddMenu(@"View");
    NSMenuItem* Full = [View addItemWithTitle:@"Enter Full Screen" action:@selector(toggleFullScreen:) keyEquivalent:@"f"];
    Full.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagControl;

    NSMenu* Window = AddMenu(@"Window");
    [Window addItemWithTitle:@"Minimize" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
    [Window addItemWithTitle:@"Zoom" action:@selector(performZoom:) keyEquivalent:@""];
    NSApp.windowsMenu = Window;
    NSApp.mainMenu = Bar;
}

// dev aid: AIWHA_PAD_SEQ="a@5-5.2,ly+@10-14" holds a control between two times in seconds. a "1:" prefix
// sends it to pad 1 instead of pad 0, and a pad named this way counts as connected.
struct FSeqItem
{
    std::string Name;
    double Start, End;
    int Pad;
};

const std::vector<FSeqItem>& PadSequence()
{
    static const std::vector<FSeqItem> Items = [] {
        std::vector<FSeqItem> Out;
        const char* Text = getenv("AIWHA_PAD_SEQ");
        std::string Rest = Text ? Text : "";
        while (!Rest.empty())
        {
            const size_t Comma = Rest.find(',');
            const std::string Item = Rest.substr(0, Comma);
            Rest = Comma == std::string::npos ? "" : Rest.substr(Comma + 1);
            std::string Body = Item;
            int Pad = 0;
            if (Body.size() > 2 && Body[1] == ':' && Body[0] >= '0' && Body[0] <= '3')
            {
                Pad = Body[0] - '0';
                Body = Body.substr(2);
            }
            const size_t At = Body.find('@');
            const size_t Dash = Body.find('-', At);
            if (At != std::string::npos && Dash != std::string::npos)
                Out.push_back({Body.substr(0, At), atof(Body.c_str() + At + 1), atof(Body.c_str() + Dash + 1), Pad});
        }
        return Out;
    }();
    return Items;
}

void Press(PadState* State, const std::string& Name)
{
    static const char* const Analog[] = {"a", "b", "x", "y", "black", "white", "lt", "rt"};
    for (int i = 0; i < 8; i++)
    {
        if (Name == Analog[i])
            State->Analog[i] = 255;
    }
    if (Name == "start") State->Digital |= PAD_Start;
    if (Name == "back") State->Digital |= PAD_Back;
    if (Name == "up") State->Digital |= PAD_DpadUp;
    if (Name == "down") State->Digital |= PAD_DpadDown;
    if (Name == "left") State->Digital |= PAD_DpadLeft;
    if (Name == "right") State->Digital |= PAD_DpadRight;
    if (Name == "lx+") State->LeftX = 32767;
    if (Name == "lx-") State->LeftX = -32768;
    if (Name == "ly+") State->LeftY = 32767;
    if (Name == "ly-") State->LeftY = -32768;
    if (Name == "rx+") State->RightX = 32767;
    if (Name == "rx-") State->RightX = -32768;
    if (Name == "ry+") State->RightY = 32767;
    if (Name == "ry-") State->RightY = -32768;
}

int16_t StickValue(float Value)
{
    return static_cast<int16_t>(Value < 0.f ? Value * 32768.f : Value * 32767.f);
}

}

// appkit's own terminate would run static destructors under the running game thread
@interface FAppDelegate : NSObject <NSApplicationDelegate>
@end

@implementation FAppDelegate
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)Sender
{
    GQuitRequested = true;
    return NSTerminateCancel;
}
@end

bool port::QuitRequested()
{
    return GQuitRequested;
}

const char* port::IniName()
{
    return "Aiwha.ini";
}

// port: the mac host is unsupported and leaves the first run's sizes to the quality section
void port::DesktopResolution(int& width, int& height)
{
    width = height = 0;
}

const char* port::SystemLanguage()
{
    return "EN";
}

// AIWHA_FIXED_STEP holds the step in seconds
float port::FixedStep()
{
    const char* Step = getenv("AIWHA_FIXED_STEP");
    return Step ? static_cast<float>(atof(Step)) : 0.f;
}

// dev aid: AIWHA_AIM_ASSIST=1 turns on the controller aim help
bool port::AimAssist(float& coneScale, float& slowdown, float& pullRate, float& pullDegrees)
{
    if (!getenv("AIWHA_AIM_ASSIST"))
        return false;
    coneScale = 3.f;
    slowdown = 0.4f;
    pullRate = 4.f;
    pullDegrees = 8.f;
    return true;
}

// dev aid: a crash prints its stack to stderr, since the system does not always write a report
static void CrashHandler(int Signal)
{
    void* Frames[64];
    const int Count = backtrace(Frames, 64);
    const char Header[] = "crash backtrace:\n";
    write(STDERR_FILENO, Header, sizeof(Header) - 1);
    backtrace_symbols_fd(Frames, Count, STDERR_FILENO);
    signal(Signal, SIG_DFL);
    raise(Signal);
}

int port::RunApp(int (*game)(int, char**), int argc, char** argv)
{
#if !__has_feature(address_sanitizer)
    // asan reports these itself
    signal(SIGSEGV, CrashHandler);
    signal(SIGBUS, CrashHandler);
#endif
    GGame = game;
    GArgc = argc;
    GArgv = argv;
    GStartTime = [NSDate date];

    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    static FAppDelegate* Delegate = [[FAppDelegate alloc] init];
    NSApp.delegate = Delegate;
    BuildMenuBar();
    InstallKeyMonitor();
    InstallMouseMonitor();

    pthread_attr_t Attr;
    pthread_attr_init(&Attr);
    pthread_attr_setstacksize(&Attr, 64 * 1024 * 1024);
    pthread_t Thread;
    pthread_create(&Thread, &Attr, GameThread, nullptr);

    [NSApp run];
    return 0;
}

// the pc's keyboard and mouse are not done on the mac: the keyboard stays part of pad 0
bool port::ReadKeyEvent(KeyEvent*) { return false; }
int port::KeyHeld(int) { return -1; }
const char* port::KeyName(int) { return nullptr; }
void port::ReadMouseMotion(float& dx, float& dy) { dx = dy = 0.f; }
void port::SetPointerMotion(bool) {}
void port::ScriptKey(int, bool) {}
void port::ScriptMotion(float, float) {}
void port::ScriptText(const char*) {}
void port::SetMouseCapture(bool) {}
// no clipboard yet, as no keyboard
void port::SetClipboardText(const char*) {}
std::string port::ClipboardText() { return std::string(); }
// port: no message box or opener on this host yet; the log stands in and nothing opens
bool port::DialogsAllowed(const char** why)
{
    if (why)
        *why = "no message box on this host yet";
    return false;
}
bool port::ShowMessage(int, const char*) { return true; }
bool port::OpenURL(const char*) { return false; }
bool port::HasFocus(int* changes)
{
    if (changes)
        *changes = 0;
    return true;
}

void port::ReadMouse(MouseState* State)
{
    {
        std::lock_guard<std::mutex> Guard(GMouseLock);
        *State = GMouse;
        GMouse.Wheel = 0;
    }
    // dev aid: AIWHA_MOUSE_SEQ="0.5,0.4@30-31,0.5,0.4:l@31-31.2" puts the pointer at x,y of the image between two
    // times, holding l, r or m when named
    static const std::vector<std::pair<std::string, std::pair<double, double>>> Items = [] {
        std::vector<std::pair<std::string, std::pair<double, double>>> Out;
        const char* Text = getenv("AIWHA_MOUSE_SEQ");
        std::string Rest = Text ? Text : "";
        while (!Rest.empty())
        {
            const size_t At = Rest.find('@');
            const size_t Dash = Rest.find('-', At);
            if (At == std::string::npos || Dash == std::string::npos)
                break;
            size_t Next = Rest.find(',', Dash);
            Out.push_back({Rest.substr(0, At), {atof(Rest.c_str() + At + 1), atof(Rest.c_str() + Dash + 1)}});
            Rest = Next == std::string::npos ? "" : Rest.substr(Next + 1);
        }
        return Out;
    }();
    const double Now = -[GStartTime timeIntervalSinceNow];
    for (const auto& Item : Items)
    {
        if (Now < Item.second.first || Now >= Item.second.second)
            continue;
        const std::string& Body = Item.first;
        State->X = atof(Body.c_str());
        State->Y = atof(Body.c_str() + Body.find(',') + 1);
        State->Inside = true;
        const size_t Colon = Body.find(':');
        if (Colon != std::string::npos)
            State->Buttons |= Body[Colon + 1] == 'l' ? MOUSE_Left : Body[Colon + 1] == 'r' ? MOUSE_Right : MOUSE_Middle;
    }
}

bool port::PadConnected(int Index)
{
    return Index == 0 || port::PadPresent(Index);
}

bool port::PadPresent(int Index)
{
    if (Index < 0 || Index >= 4)
        return false;
    if (Index < static_cast<int>(GCController.controllers.count))
        return true;
    for (const FSeqItem& Item : PadSequence())
    {
        if (Item.Pad == Index)
            return true;
    }
    return false;
}

// pad 0 is the keyboard together with the first controller; the other pads are the next controllers
void port::ReadPad(int Index, PadState* State)
{
    memset(State, 0, sizeof(*State));

    NSArray<GCController*>* Controllers = GCController.controllers;
    GCController* Controller = Index >= 0 && Index < static_cast<int>(Controllers.count) ? Controllers[Index] : nil;
    if (GCExtendedGamepad* Pad = Controller.extendedGamepad)
    {
        State->Analog[PAD_A] = Pad.buttonA.value * 255.f;
        State->Analog[PAD_B] = Pad.buttonB.value * 255.f;
        State->Analog[PAD_X] = Pad.buttonX.value * 255.f;
        State->Analog[PAD_Y] = Pad.buttonY.value * 255.f;
        State->Analog[PAD_Black] = Pad.rightShoulder.value * 255.f;
        State->Analog[PAD_White] = Pad.leftShoulder.value * 255.f;
        State->Analog[PAD_LeftTrigger] = Pad.leftTrigger.value * 255.f;
        State->Analog[PAD_RightTrigger] = Pad.rightTrigger.value * 255.f;
        if (Pad.dpad.up.pressed) State->Digital |= PAD_DpadUp;
        if (Pad.dpad.down.pressed) State->Digital |= PAD_DpadDown;
        if (Pad.dpad.left.pressed) State->Digital |= PAD_DpadLeft;
        if (Pad.dpad.right.pressed) State->Digital |= PAD_DpadRight;
        if (Pad.buttonMenu.pressed) State->Digital |= PAD_Start;
        if (Pad.buttonOptions.pressed) State->Digital |= PAD_Back;
        if (Pad.leftThumbstickButton.pressed) State->Digital |= PAD_LeftThumb;
        if (Pad.rightThumbstickButton.pressed) State->Digital |= PAD_RightThumb;
        State->LeftX = StickValue(Pad.leftThumbstick.xAxis.value);
        State->LeftY = StickValue(Pad.leftThumbstick.yAxis.value);
        State->RightX = StickValue(Pad.rightThumbstick.xAxis.value);
        State->RightY = StickValue(Pad.rightThumbstick.yAxis.value);
    }

    const double Now = -[GStartTime timeIntervalSinceNow];
    for (const FSeqItem& Item : PadSequence())
    {
        if (Item.Pad == Index && Now >= Item.Start && Now < Item.End)
            Press(State, Item.Name);
    }
    if (Index != 0)
        return;

    static const struct { int Key; int Analog; } AnalogKeys[] = {
        {49, PAD_A}, {12, PAD_B}, {14, PAD_X}, {15, PAD_Y}, {48, PAD_Black}, {17, PAD_White}, {5, PAD_LeftTrigger}, {3, PAD_RightTrigger},
    };
    for (const auto& Map : AnalogKeys)
    {
        if (GKeys[Map.Key])
            State->Analog[Map.Analog] = 255;
    }
    static const struct { int Key; int Bit; } DigitalKeys[] = {
        {34, PAD_DpadUp}, {40, PAD_DpadDown}, {38, PAD_DpadLeft}, {37, PAD_DpadRight},
        {36, PAD_Start}, {53, PAD_Back}, {56, PAD_LeftThumb}, {6, PAD_RightThumb},
    };
    for (const auto& Map : DigitalKeys)
    {
        if (GKeys[Map.Key])
            State->Digital |= Map.Bit;
    }
    if (GKeys[13]) State->LeftY = 32767;
    if (GKeys[1]) State->LeftY = -32768;
    if (GKeys[2]) State->LeftX = 32767;
    if (GKeys[0]) State->LeftX = -32768;
    if (GKeys[126]) State->RightY = 32767;
    if (GKeys[125]) State->RightY = -32768;
    if (GKeys[124]) State->RightX = 32767;
    if (GKeys[123]) State->RightX = -32768;
}
