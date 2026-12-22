// the sdl host for linux and windows: the main thread serves sdl's events while the game runs on its own thread. the
// keyboard and the first controller together are pad 0, as on the mac.
#include "PortApp.h"
#include "SdlHost.h"

// main() is the program's own (Launch.cpp); sdl is told below which thread it runs on
#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#if defined(__GLIBC__)
#include <execinfo.h>
#include <unistd.h>
#endif

using namespace port;

namespace {

std::atomic<bool> GQuitRequested{false};
std::atomic<bool> GGameDone{false};
std::atomic<bool> GFullscreen{false};
std::atomic<int> GImageWidth{640}, GImageHeight{480};
SDL_Window* GWindow;
// set from the command line before the game starts: a dedicated server shows no boxes
static bool GDedicatedServer = false;

bool NoPresent()
{
    static const bool Value = getenv("AIWHA_NOPRESENT") != nullptr;
    return Value;
}

// the virtual key each held scancode went down as, 0 when up, written by the main thread. a key goes up as what it
// went down as.
std::atomic<int> GHeldKey[SDL_SCANCODE_COUNT];
// the keyboard layout's virtual key for a scancode where windows' layouts give one by its character, else 0
std::atomic<int> GLayoutKey[SDL_SCANCODE_COUNT];

std::mutex GInputLock;
MouseState GMouse;
float GWheelRest;
// the keyboard and mouse: queued key events, raw mouse motion, and whether the pointer is captured
std::vector<KeyEvent> GKeyQueue;
float GMotionX, GMotionY;
std::atomic<bool> GCaptured{false};
// whether the motion is a pointer's, and the drawn image's size in the window's units, which such motion is in
bool GPointerMotion;
float GImageW, GImageH;
std::atomic<bool> GFocus{false};
std::atomic<int> GFocusChanges{0};
// each virtual key's name in the keyboard layout, filled on the main thread
char GKeyNames[256][32];

// the windows virtual key for a scancode, by its place on a us keyboard as windows' own scan code table has it; 0 for
// none. both shifts, controls and alts are the one key, as WM_KEYDOWN reports them.
int VirtualKey(SDL_Scancode Code)
{
    if (Code >= SDL_SCANCODE_A && Code <= SDL_SCANCODE_Z)
        return 'A' + (Code - SDL_SCANCODE_A);
    if (Code >= SDL_SCANCODE_1 && Code <= SDL_SCANCODE_9)
        return '1' + (Code - SDL_SCANCODE_1);
    if (Code >= SDL_SCANCODE_F1 && Code <= SDL_SCANCODE_F12)
        return 0x70 + (Code - SDL_SCANCODE_F1);
    if (Code >= SDL_SCANCODE_F13 && Code <= SDL_SCANCODE_F24)
        return 0x7c + (Code - SDL_SCANCODE_F13);
    if (Code >= SDL_SCANCODE_KP_1 && Code <= SDL_SCANCODE_KP_9)
        return 0x61 + (Code - SDL_SCANCODE_KP_1);
    switch (Code)
    {
    case SDL_SCANCODE_0: return '0';
    case SDL_SCANCODE_BACKSPACE: return 0x08;
    case SDL_SCANCODE_TAB: return 0x09;
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: return 0x0d;
    case SDL_SCANCODE_LSHIFT: case SDL_SCANCODE_RSHIFT: return 0x10;
    case SDL_SCANCODE_LCTRL: case SDL_SCANCODE_RCTRL: return 0x11;
    case SDL_SCANCODE_LALT: case SDL_SCANCODE_RALT: return 0x12;
    case SDL_SCANCODE_PAUSE: return 0x13;
    case SDL_SCANCODE_CAPSLOCK: return 0x14;
    case SDL_SCANCODE_ESCAPE: return 0x1b;
    case SDL_SCANCODE_SPACE: return 0x20;
    case SDL_SCANCODE_PAGEUP: return 0x21;
    case SDL_SCANCODE_PAGEDOWN: return 0x22;
    case SDL_SCANCODE_END: return 0x23;
    case SDL_SCANCODE_HOME: return 0x24;
    case SDL_SCANCODE_LEFT: return 0x25;
    case SDL_SCANCODE_UP: return 0x26;
    case SDL_SCANCODE_RIGHT: return 0x27;
    case SDL_SCANCODE_DOWN: return 0x28;
    case SDL_SCANCODE_PRINTSCREEN: return 0x2c;
    case SDL_SCANCODE_INSERT: return 0x2d;
    case SDL_SCANCODE_DELETE: return 0x2e;
    case SDL_SCANCODE_LGUI: return 0x5b;
    case SDL_SCANCODE_RGUI: return 0x5c;
    case SDL_SCANCODE_APPLICATION: return 0x5d;
    case SDL_SCANCODE_KP_0: return 0x60;
    case SDL_SCANCODE_KP_MULTIPLY: return 0x6a;
    case SDL_SCANCODE_KP_PLUS: return 0x6b;
    case SDL_SCANCODE_KP_MINUS: return 0x6d;
    case SDL_SCANCODE_KP_PERIOD: return 0x6e;
    case SDL_SCANCODE_KP_DIVIDE: return 0x6f;
    case SDL_SCANCODE_NUMLOCKCLEAR: return 0x90;
    case SDL_SCANCODE_SCROLLLOCK: return 0x91;
    case SDL_SCANCODE_SEMICOLON: return 0xba;
    case SDL_SCANCODE_EQUALS: return 0xbb;
    case SDL_SCANCODE_COMMA: return 0xbc;
    case SDL_SCANCODE_MINUS: return 0xbd;
    case SDL_SCANCODE_PERIOD: return 0xbe;
    case SDL_SCANCODE_SLASH: return 0xbf;
    case SDL_SCANCODE_GRAVE: return 0xc0;
    case SDL_SCANCODE_LEFTBRACKET: return 0xdb;
    case SDL_SCANCODE_BACKSLASH: case SDL_SCANCODE_NONUSHASH: return 0xdc;
    case SDL_SCANCODE_RIGHTBRACKET: return 0xdd;
    case SDL_SCANCODE_APOSTROPHE: return 0xde;
    case SDL_SCANCODE_NONUSBACKSLASH: return 0xe2;
    default: return 0;
    }
}

// as windows' keyboard layouts: a key that types a letter is that letter's virtual key wherever it sits (azerty's a
// is VK_A), as are the four keys windows names for any layout: plus, comma, minus and period. the rest keep their us
// places. main thread, from the layout sdl reports.
int CharacterKey(SDL_Scancode Code)
{
    const int Place = VirtualKey(Code);
    // only the keys that type something: letters, the number row's neighbours and the punctuation
    if (!(Place >= 'A' && Place <= 'Z') && !(Place >= 0xba && Place <= 0xde) && Place != 0xe2)
        return 0;
    const SDL_Keycode Typed = SDL_GetKeyFromScancode(Code, SDL_KMOD_NONE, false);
    if (Typed >= 'a' && Typed <= 'z')
        return static_cast<int>(Typed - 'a' + 'A');
    switch (Typed)
    {
    case '+': return 0xbb;
    case ',': return 0xbc;
    case '-': return 0xbd;
    case '.': return 0xbe;
    default: break;
    }
    if (!(Place >= 'A' && Place <= 'Z'))
        return 0;
    // a letter's place that types no letter is not that letter on windows either: dvorak's punctuation is where a us
    // keyboard has it, and a key windows would give a key of the layout's own is left out
    switch (Typed)
    {
    case ';': return 0xba;
    case '=': return 0xbb;
    case '/': return 0xbf;
    case '`': return 0xc0;
    case '[': return 0xdb;
    case '\\': return 0xdc;
    case ']': return 0xdd;
    case '\'': return 0xde;
    default: return -1;
    }
}

// the virtual key a scancode goes down as now: the layout's, else its us place. a numpad key with num lock off is the
// key printed under its digit, as windows reports it, and the numpad's 5 is VK_CLEAR.
int PressedKey(SDL_Scancode Code, SDL_Keymod Mod)
{
    if (!(Mod & SDL_KMOD_NUM))
    {
        switch (Code)
        {
        case SDL_SCANCODE_KP_0: return 0x2d;
        case SDL_SCANCODE_KP_1: return 0x23;
        case SDL_SCANCODE_KP_2: return 0x28;
        case SDL_SCANCODE_KP_3: return 0x22;
        case SDL_SCANCODE_KP_4: return 0x25;
        case SDL_SCANCODE_KP_5: return 0x0c;
        case SDL_SCANCODE_KP_6: return 0x27;
        case SDL_SCANCODE_KP_7: return 0x24;
        case SDL_SCANCODE_KP_8: return 0x26;
        case SDL_SCANCODE_KP_9: return 0x21;
        case SDL_SCANCODE_KP_PERIOD: return 0x2e;
        default: break;
        }
    }
    const int Layout = GLayoutKey[Code];
    if (Layout)
        return Layout < 0 ? 0 : Layout;
    return VirtualKey(Code);
}

// whether another scancode went down as the same virtual key and is still down
bool OtherHeld(SDL_Scancode Code, int Key)
{
    for (int i = 0; i < SDL_SCANCODE_COUNT; i++)
    {
        if (i != Code && GHeldKey[i] == Key)
            return true;
    }
    return false;
}

void QueueKey(KeyEventType Type, int Code, bool Alt = false)
{
    std::lock_guard<std::mutex> Guard(GInputLock);
    // a game that stopped reading loses the oldest
    if (GKeyQueue.size() >= 512)
        GKeyQueue.erase(GKeyQueue.begin());
    GKeyQueue.push_back({Type, Code, Alt});
}

// as windows' WM_KEYDOWN, WM_KEYUP and the WM_CHAR its TranslateMessage makes for keys that type a control character
void OnKey(const SDL_KeyboardEvent& Event)
{
    if (Event.down)
    {
        // a held key's repeats stay the key it went down as
        int Key = GHeldKey[Event.scancode];
        if (!Key)
            Key = PressedKey(Event.scancode, Event.mod);
        if (!Key)
            return;
        GHeldKey[Event.scancode] = Key;
        QueueKey(KEY_Down, Key, (Event.mod & SDL_KMOD_ALT) != 0);
        if (Key == 0x08 || Key == 0x09 || Key == 0x1b)
            QueueKey(KEY_Char, Key);
    }
    else
    {
        const int Key = GHeldKey[Event.scancode].exchange(0);
        if (Key && !OtherHeld(Event.scancode, Key))
            QueueKey(KEY_Up, Key);
    }
}

// a character in windows-1252, the code page of the pc's window (an ansi one, 0x11108760), or 0 for none
int AnsiCharacter(Uint32 Code)
{
    if (Code < 0x80)
        return Code >= 0x20 && Code != 0x7f ? static_cast<int>(Code) : 0;
    if (Code >= 0xa0 && Code < 0x100)
        return static_cast<int>(Code);
    static const Uint16 High[32] = {
        0x20ac, 0, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021, 0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017d, 0,
        0, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0, 0x017e, 0x0178,
    };
    for (int i = 0; i < 32; i++)
    {
        if (High[i] && High[i] == Code)
            return 0x80 + i;
    }
    return 0;
}

// typed text as the pc's WM_CHAR gave it: one byte of windows-1252 a character, and none for what it cannot hold
void OnText(const char* Text)
{
    while (*Text)
    {
        const int Char = AnsiCharacter(SDL_StepUTF8(&Text, nullptr));
        if (Char)
            QueueKey(KEY_Char, Char);
    }
}

// main thread: the layout's name for each virtual key
void ReadKeyNames()
{
    char Names[256][32] = {};
    for (int i = 0; i < SDL_SCANCODE_COUNT; i++)
        GLayoutKey[i] = CharacterKey(static_cast<SDL_Scancode>(i));
    for (int i = 0; i < SDL_SCANCODE_COUNT; i++)
    {
        const SDL_Scancode Code = static_cast<SDL_Scancode>(i);
        const int Key = PressedKey(Code, SDL_KMOD_NUM);
        if (!Key || Names[Key][0])
            continue;
        const char* Name = SDL_GetKeyName(SDL_GetKeyFromScancode(Code, SDL_KMOD_NONE, false));
        if (Key == 0x10)
            Name = "Shift";
        else if (Key == 0x11)
            Name = "Ctrl";
        else if (Key == 0x12)
            Name = "Alt";
        if (Name)
            SDL_strlcpy(Names[Key], Name, sizeof(Names[Key]));
    }
    std::lock_guard<std::mutex> Guard(GInputLock);
    memcpy(GKeyNames, Names, sizeof(GKeyNames));
}

// main thread: the window takes typed text, and relative mode follows the capture
void ApplyKeyboardMode()
{
    if (!GWindow)
        return;
    SDL_StartTextInput(GWindow);
    SDL_SetWindowRelativeMouseMode(GWindow, GCaptured);
}
// the controllers in the order they arrived, read into pad states by the main thread
std::vector<SDL_Gamepad*> GGamepads;
PadState GPads[4];
int GPadCount;

int16_t StickValue(Sint16 Value, bool bFlip)
{
    // sdl's y axes point down and the xbox's up
    if (!bFlip)
        return Value;
    return Value == -32768 ? 32767 : static_cast<int16_t>(-Value);
}

uint8_t ButtonValue(bool bDown)
{
    return bDown ? 255 : 0;
}

uint8_t TriggerValue(Sint16 Value)
{
    return static_cast<uint8_t>(std::clamp(Value, Sint16(0), Sint16(32767)) * 255 / 32767);
}

void ReadGamepads()
{
    PadState Pads[4] = {};
    int Count = 0;
    for (SDL_Gamepad* Pad : GGamepads)
    {
        if (Count == 4)
            break;
        PadState& State = Pads[Count++];
        State.Analog[PAD_A] = ButtonValue(SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_SOUTH));
        State.Analog[PAD_B] = ButtonValue(SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_EAST));
        State.Analog[PAD_X] = ButtonValue(SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_WEST));
        State.Analog[PAD_Y] = ButtonValue(SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_NORTH));
        State.Analog[PAD_Black] = ButtonValue(SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER));
        State.Analog[PAD_White] = ButtonValue(SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER));
        State.Analog[PAD_LeftTrigger] = TriggerValue(SDL_GetGamepadAxis(Pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER));
        State.Analog[PAD_RightTrigger] = TriggerValue(SDL_GetGamepadAxis(Pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
        static const struct { SDL_GamepadButton Button; int Bit; } Digital[] = {
            {SDL_GAMEPAD_BUTTON_DPAD_UP, PAD_DpadUp}, {SDL_GAMEPAD_BUTTON_DPAD_DOWN, PAD_DpadDown},
            {SDL_GAMEPAD_BUTTON_DPAD_LEFT, PAD_DpadLeft}, {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, PAD_DpadRight},
            {SDL_GAMEPAD_BUTTON_START, PAD_Start}, {SDL_GAMEPAD_BUTTON_BACK, PAD_Back},
            {SDL_GAMEPAD_BUTTON_LEFT_STICK, PAD_LeftThumb}, {SDL_GAMEPAD_BUTTON_RIGHT_STICK, PAD_RightThumb},
        };
        for (const auto& Map : Digital)
        {
            if (SDL_GetGamepadButton(Pad, Map.Button))
                State.Digital |= Map.Bit;
        }
        State.LeftX = StickValue(SDL_GetGamepadAxis(Pad, SDL_GAMEPAD_AXIS_LEFTX), false);
        State.LeftY = StickValue(SDL_GetGamepadAxis(Pad, SDL_GAMEPAD_AXIS_LEFTY), true);
        State.RightX = StickValue(SDL_GetGamepadAxis(Pad, SDL_GAMEPAD_AXIS_RIGHTX), false);
        State.RightY = StickValue(SDL_GetGamepadAxis(Pad, SDL_GAMEPAD_AXIS_RIGHTY), true);
    }
    std::lock_guard<std::mutex> Guard(GInputLock);
    memcpy(GPads, Pads, sizeof(GPads));
    GPadCount = Count;
}

void OnMouse(const SDL_Event& Event)
{
    if (!GWindow)
        return;
    int WindowW, WindowH;
    SDL_GetWindowSize(GWindow, &WindowW, &WindowH);
    int X, Y, W, H;
    sdl::ImageRect(WindowW, WindowH, X, Y, W, H);
    if (W <= 0 || H <= 0)
        return;
    std::lock_guard<std::mutex> Guard(GInputLock);
    GImageW = static_cast<float>(W);
    GImageH = static_cast<float>(H);
    float PointX, PointY;
    SDL_GetMouseState(&PointX, &PointY);
    if (Event.type == SDL_EVENT_MOUSE_MOTION)
    {
        PointX = Event.motion.x;
        PointY = Event.motion.y;
        GMotionX += Event.motion.xrel;
        GMotionY += Event.motion.yrel;
    }
    GMouse.X = (PointX - X) / W;
    GMouse.Y = (PointY - Y) / H;
    GMouse.Inside = GMouse.X >= 0.f && GMouse.X < 1.f && GMouse.Y >= 0.f && GMouse.Y < 1.f;
    if (Event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || Event.type == SDL_EVENT_MOUSE_BUTTON_UP)
    {
        const Uint8 Button = Event.button.button;
        const int Bit = Button == SDL_BUTTON_LEFT ? MOUSE_Left : Button == SDL_BUTTON_RIGHT ? MOUSE_Right
            : Button == SDL_BUTTON_MIDDLE ? MOUSE_Middle : Button == SDL_BUTTON_X1 ? MOUSE_X1 : Button == SDL_BUTTON_X2 ? MOUSE_X2 : 0;
        // a press on the bars beside the image is not the game's, unless the pointer is captured and has no place
        if (Event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && (GMouse.Inside || GCaptured))
            GMouse.Buttons |= Bit;
        else if (Event.type == SDL_EVENT_MOUSE_BUTTON_UP)
            GMouse.Buttons &= ~Bit;
    }
    else if (Event.type == SDL_EVENT_MOUSE_WHEEL)
    {
        GWheelRest += Event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -Event.wheel.y : Event.wheel.y;
        const int Notches = static_cast<int>(GWheelRest);
        GMouse.Wheel += Notches;
        GWheelRest -= Notches;
    }
}

// the image's size changed while the window was full screen. main thread only.
bool GFitOnLeave = false;

// the window's content becomes the largest whole multiple of the image that fits most of the screen, or smaller than
// one when even that does not fit. main thread only.
void FitWindow(int Width, int Height)
{
    if (!GWindow)
        return;
    // leaving full screen sets the image's size before the window has left it, so the fit waits for that
    GFitOnLeave = (SDL_GetWindowFlags(GWindow) & SDL_WINDOW_FULLSCREEN) != 0;
    if (GFitOnLeave)
        return;
    SDL_Rect Usable;
    if (!SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(GWindow), &Usable))
        return;
    const double Room = std::min(Usable.w * 0.8 / Width, Usable.h * 0.8 / Height);
    const double Scale = Room >= 1.0 ? std::floor(Room) : Room;
    SDL_SetWindowSize(GWindow, static_cast<int>(Width * Scale), static_cast<int>(Height * Scale));
}

void OnEvent(const SDL_Event& Event)
{
    switch (Event.type)
    {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        GQuitRequested = true;
        break;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        if (Event.key.scancode < SDL_SCANCODE_COUNT)
        {
            OnKey(Event.key);
        }
        break;
    case SDL_EVENT_TEXT_INPUT:
        OnText(Event.text.text);
        break;
    case SDL_EVENT_KEYMAP_CHANGED:
        ReadKeyNames();
        break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
        GFocus = true;
        GFocusChanges++;
        ApplyKeyboardMode();
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        // a key let go in another window never arrives here; the game's sweep of held keys sends the releases
        for (auto& Key : GHeldKey)
            Key = 0;
        GFocus = false;
        GFocusChanges++;
        break;
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL:
        OnMouse(Event);
        break;
    case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
        GFullscreen = true;
        break;
    case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
        GFullscreen = false;
        if (GFitOnLeave)
        {
            FitWindow(GImageWidth, GImageHeight);
            SDL_SetWindowPosition(GWindow, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
        }
        break;
    case SDL_EVENT_GAMEPAD_ADDED:
        if (SDL_Gamepad* Pad = SDL_OpenGamepad(Event.gdevice.which))
            GGamepads.push_back(Pad);
        break;
    case SDL_EVENT_GAMEPAD_REMOVED:
        for (auto It = GGamepads.begin(); It != GGamepads.end(); ++It)
        {
            if (SDL_GetGamepadID(*It) == Event.gdevice.which)
            {
                SDL_CloseGamepad(*It);
                GGamepads.erase(It);
                break;
            }
        }
        break;
    default:
        break;
    }
}

struct FGame
{
    int (*Main)(int, char**);
    int Argc;
    char** Argv;
    int Result = 1;
};

int SDLCALL GameThread(void* Arg)
{
    FGame* Game = static_cast<FGame*>(Arg);
    Game->Result = Game->Main(Game->Argc, Game->Argv);
    GGameDone = true;
    // wakes the main thread's wait
    SDL_Event Wake = {};
    Wake.type = SDL_EVENT_USER;
    SDL_PushEvent(&Wake);
    return 0;
}

#if defined(__GLIBC__)
// dev aid: a crash prints its stack to stderr
void CrashHandler(int Signal)
{
    void* Frames[64];
    const int Count = backtrace(Frames, 64);
    const char Header[] = "crash backtrace:\n";
    (void)!write(STDERR_FILENO, Header, sizeof(Header) - 1);
    backtrace_symbols_fd(Frames, Count, STDERR_FILENO);
    signal(Signal, SIG_DFL);
    raise(Signal);
}
#endif

// dev aid: AIWHA_PAD_SEQ="a@5-5.2,ly+@10-14" holds a control between two times in seconds. a "1:" prefix sends it to
// pad 1 instead of pad 0, and a pad named this way counts as connected.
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
            std::string Body = Rest.substr(0, Comma);
            Rest = Comma == std::string::npos ? "" : Rest.substr(Comma + 1);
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
    if (Name == "lstick") State->Digital |= PAD_LeftThumb;
    if (Name == "rstick") State->Digital |= PAD_RightThumb;
    if (Name == "lx+") State->LeftX = 32767;
    if (Name == "lx-") State->LeftX = -32768;
    if (Name == "ly+") State->LeftY = 32767;
    if (Name == "ly-") State->LeftY = -32768;
    if (Name == "rx+") State->RightX = 32767;
    if (Name == "rx-") State->RightX = -32768;
    if (Name == "ry+") State->RightY = 32767;
    if (Name == "ry-") State->RightY = -32768;
}

double Seconds()
{
    return static_cast<double>(SDL_GetTicksNS()) * 1e-9;
}

}

SDL_Window* port::sdl::OpenWindow(int width, int height)
{
    GImageWidth = width;
    GImageHeight = height;
    struct FOpen
    {
        int Width, Height;
    } Open = {width, height};
    SDL_RunOnMainThread([](void* Arg) {
        const FOpen* Size = static_cast<const FOpen*>(Arg);
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
        {
            SDL_Log("no display: %s", SDL_GetError());
            return;
        }
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 5);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        // dev aid: AIWHA_GL_DEBUG, a context whose driver checks and reports more (src/Port/OpenGL/OpenGLGfx.cpp)
        if (getenv("AIWHA_GL_DEBUG"))
            SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_DEBUG_FLAG);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
        // the game draws into its own framebuffer; the window's only shows it
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
        SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
        SDL_WindowFlags Flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
        if (NoPresent())
            Flags |= SDL_WINDOW_HIDDEN;
        GWindow = SDL_CreateWindow("Aiwha", Size->Width, Size->Height, Flags);
        if (!GWindow)
        {
            SDL_Log("no window: %s", SDL_GetError());
            return;
        }
        SDL_SetWindowMinimumSize(GWindow, 320, 240);
        FitWindow(Size->Width, Size->Height);
        SDL_SetWindowPosition(GWindow, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
        ReadKeyNames();
        ApplyKeyboardMode();
    }, &Open, true);
    return GWindow;
}

void port::sdl::SetImageSize(int width, int height)
{
    if (width == GImageWidth && height == GImageHeight)
        return;
    GImageWidth = width;
    GImageHeight = height;
    SDL_RunOnMainThread([](void*) { FitWindow(GImageWidth, GImageHeight); }, nullptr, false);
}

void port::sdl::SetFullscreen(bool fullscreen)
{
    if (!GWindow || NoPresent())
        return;
    SDL_RunOnMainThread([](void* Arg) { SDL_SetWindowFullscreen(GWindow, Arg != nullptr); }, fullscreen ? GWindow : nullptr, false);
}

bool port::sdl::IsFullscreen()
{
    return GFullscreen;
}

void port::sdl::ImageRect(int windowWidth, int windowHeight, int& x, int& y, int& width, int& height)
{
    const int ImageW = GImageWidth, ImageH = GImageHeight;
    if (ImageW <= 0 || ImageH <= 0 || windowWidth <= 0 || windowHeight <= 0)
    {
        x = y = 0;
        width = windowWidth;
        height = windowHeight;
        return;
    }
    const double Scale = std::min(static_cast<double>(windowWidth) / ImageW, static_cast<double>(windowHeight) / ImageH);
    width = static_cast<int>(std::lround(ImageW * Scale));
    height = static_cast<int>(std::lround(ImageH * Scale));
    x = (windowWidth - width) / 2;
    y = (windowHeight - height) / 2;
}

int port::RunApp(int (*game)(int, char**), int argc, char** argv)
{
#if defined(__GLIBC__) && !defined(__SANITIZE_ADDRESS__)
    // asan reports these itself. a failed assertion or a fatal error aborts, so its stack is printed as well.
    signal(SIGSEGV, CrashHandler);
    signal(SIGBUS, CrashHandler);
    signal(SIGFPE, CrashHandler);
    signal(SIGILL, CrashHandler);
    signal(SIGABRT, CrashHandler);
#endif
    for (int i = 1; i < argc; i++)
        if (!SDL_strcasecmp(argv[i], "-server") || !SDL_strcasecmp(argv[i], "/server"))
            GDedicatedServer = true;
    // until video starts sdl 3.2 takes every thread for the main one, so what the game hands to the main thread would
    // run on the game's. windows gives a window's messages only to the thread that made it, and the main thread is the
    // one that reads them: with the window made on the game's, no key reached the game.
    SDL_SetMainReady();
    SDL_SetAppMetadata("Aiwha", nullptr, "io.github.aiwha");
    // video starts with the first window, so a server needs no display
    if (!SDL_Init(SDL_INIT_EVENTS | SDL_INIT_GAMEPAD))
        SDL_Log("sdl: %s", SDL_GetError());

    FGame Game = {game, argc, argv};
    SDL_PropertiesID Props = SDL_CreateProperties();
    SDL_SetPointerProperty(Props, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, reinterpret_cast<void*>(GameThread));
    SDL_SetStringProperty(Props, SDL_PROP_THREAD_CREATE_NAME_STRING, "game");
    SDL_SetPointerProperty(Props, SDL_PROP_THREAD_CREATE_USERDATA_POINTER, &Game);
    // the engine's recursion needs a deep stack
    SDL_SetNumberProperty(Props, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, 64 * 1024 * 1024);
    SDL_Thread* Thread = SDL_CreateThreadWithProperties(Props);
    SDL_DestroyProperties(Props);
    if (!Thread)
    {
        SDL_Log("no game thread: %s", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    while (!GGameDone)
    {
        SDL_Event Event;
        if (SDL_WaitEventTimeout(&Event, 4))
        {
            OnEvent(Event);
            while (SDL_PollEvent(&Event))
                OnEvent(Event);
        }
        ReadGamepads();
    }
    SDL_WaitThread(Thread, nullptr);
    for (SDL_Gamepad* Pad : GGamepads)
        SDL_CloseGamepad(Pad);
    GGamepads.clear();
    SDL_Quit();
    return Game.Result;
}

bool port::QuitRequested()
{
    return GQuitRequested;
}

// dev aid: the keys and mouse buttons AIWHA_EXEC_SEQ's HOLD holds (UnPortClient.cpp), until its RELEASE
static bool GScriptKeys[256];
static int GScriptButtons;

void port::ScriptKey(int key, bool down)
{
    if (key <= 0 || key >= 256)
        return;
    std::lock_guard<std::mutex> Guard(GInputLock);
    GScriptKeys[key] = down;
    const int Button = key == 0x01 ? MOUSE_Left : key == 0x02 ? MOUSE_Right : key == 0x04 ? MOUSE_Middle : 0;
    if (Button)
    {
        // the buttons are read with the pointer, as the host's are
        GScriptButtons = down ? GScriptButtons | Button : GScriptButtons & ~Button;
        return;
    }
    if (GKeyQueue.size() < 512)
        GKeyQueue.push_back({down ? KEY_Down : KEY_Up, key, false});
}

void port::ScriptText(const char* utf8)
{
    OnText(utf8);
}

void port::ScriptMotion(float dx, float dy)
{
    std::lock_guard<std::mutex> Guard(GInputLock);
    GMotionX += dx;
    GMotionY += dy;
}

void port::ReadMouse(MouseState* state)
{
    {
        std::lock_guard<std::mutex> Guard(GInputLock);
        *state = GMouse;
        state->Buttons |= GScriptButtons;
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
            const size_t Next = Rest.find(',', Dash);
            Out.push_back({Rest.substr(0, At), {atof(Rest.c_str() + At + 1), atof(Rest.c_str() + Dash + 1)}});
            Rest = Next == std::string::npos ? "" : Rest.substr(Next + 1);
        }
        return Out;
    }();
    const double Now = Seconds();
    for (const auto& Item : Items)
    {
        if (Now < Item.second.first || Now >= Item.second.second)
            continue;
        const std::string& Body = Item.first;
        state->X = static_cast<float>(atof(Body.c_str()));
        state->Y = static_cast<float>(atof(Body.c_str() + Body.find(',') + 1));
        state->Inside = true;
        const size_t Colon = Body.find(':');
        if (Colon != std::string::npos)
            state->Buttons |= Body[Colon + 1] == 'l' ? MOUSE_Left : Body[Colon + 1] == 'r' ? MOUSE_Right : MOUSE_Middle;
    }
}

namespace {

// dev aid: AIWHA_KEY_SEQ="w@30-32,0x20@33-33.2" holds a key, named by its letter or digit or by its virtual key code,
// between two times in seconds. it reaches the game as key events, as typing would.
struct FKeySeqItem
{
    int Key;
    double Start, End;
    bool Down;
};

std::vector<FKeySeqItem>& KeySequence()
{
    static std::vector<FKeySeqItem> Items = [] {
        std::vector<FKeySeqItem> Out;
        const char* Text = getenv("AIWHA_KEY_SEQ");
        std::string Rest = Text ? Text : "";
        while (!Rest.empty())
        {
            const size_t Comma = Rest.find(',');
            const std::string Body = Rest.substr(0, Comma);
            Rest = Comma == std::string::npos ? "" : Rest.substr(Comma + 1);
            const size_t At = Body.find('@');
            const size_t Dash = Body.find('-', At);
            if (At == std::string::npos || Dash == std::string::npos || At == 0)
                continue;
            const std::string Name = Body.substr(0, At);
            int Key = Name.size() == 1 ? toupper(static_cast<unsigned char>(Name[0])) : static_cast<int>(strtol(Name.c_str(), nullptr, 0));
            Out.push_back({Key, atof(Body.c_str() + At + 1), atof(Body.c_str() + Dash + 1), false});
        }
        return Out;
    }();
    return Items;
}

// queues the presses and releases of the scripted keys that are due
void StepKeySequence()
{
    const double Now = Seconds();
    // a scripted alt (0x12) held at the time counts for the other keys, so "0x12@40-41,0x0d@40.3-40.5" is alt+enter
    bool Alt = false;
    for (const FKeySeqItem& Item : KeySequence())
        Alt |= Item.Key == 0x12 && Now >= Item.Start && Now < Item.End;
    for (FKeySeqItem& Item : KeySequence())
    {
        const bool Down = Now >= Item.Start && Now < Item.End;
        if (Down == Item.Down)
            continue;
        Item.Down = Down;
        QueueKey(Down ? KEY_Down : KEY_Up, Item.Key, Alt && Item.Key != 0x12);
        if (Down && Item.Key >= 'A' && Item.Key <= 'Z')
            QueueKey(KEY_Char, tolower(Item.Key));
        else if (Down && (Item.Key == 0x08 || Item.Key == 0x09 || Item.Key == 0x1b || Item.Key == 0x20 || (Item.Key >= '0' && Item.Key <= '9')))
            QueueKey(KEY_Char, Item.Key);
    }
}

}

bool port::ReadKeyEvent(KeyEvent* event)
{
    StepKeySequence();
    std::lock_guard<std::mutex> Guard(GInputLock);
    if (GKeyQueue.empty())
        return false;
    *event = GKeyQueue.front();
    GKeyQueue.erase(GKeyQueue.begin());
    return true;
}

int port::KeyHeld(int key)
{
    if (key > 0 && key < 256 && GScriptKeys[key])
        return 1;
    for (const FKeySeqItem& Item : KeySequence())
    {
        if (Item.Key == key && Item.Down)
            return 1;
    }
    int Result = -1;
    for (int i = 0; i < SDL_SCANCODE_COUNT; i++)
    {
        // 0 is a scancode that is up, not a key
        if (key && GHeldKey[i] == key)
            return 1;
        if (PressedKey(static_cast<SDL_Scancode>(i), SDL_KMOD_NUM) == key || PressedKey(static_cast<SDL_Scancode>(i), SDL_KMOD_NONE) == key)
            Result = 0;
    }
    return Result;
}

const char* port::KeyName(int key)
{
    if (key < 0 || key >= 256)
        return nullptr;
    std::lock_guard<std::mutex> Guard(GInputLock);
    return GKeyNames[key][0] ? GKeyNames[key] : nullptr;
}

void port::ReadMouseMotion(float& dx, float& dy)
{
    float ScaleX = 1.f, ScaleY = 1.f;
    {
        std::lock_guard<std::mutex> Guard(GInputLock);
        dx = GMotionX;
        dy = GMotionY;
        GMotionX = GMotionY = 0.f;
        if (GPointerMotion)
        {
            ScaleX = GImageW > 0.f ? 1.f / GImageW : 0.f;
            ScaleY = GImageH > 0.f ? 1.f / GImageH : 0.f;
        }
    }
    // dev aid: AIWHA_MOTION_SEQ="40,0@30-31" moves the mouse by x,y counts on every read between two times
    static const std::vector<std::pair<std::pair<float, float>, std::pair<double, double>>> Items = [] {
        std::vector<std::pair<std::pair<float, float>, std::pair<double, double>>> Out;
        const char* Text = getenv("AIWHA_MOTION_SEQ");
        std::string Rest = Text ? Text : "";
        while (!Rest.empty())
        {
            const size_t At = Rest.find('@');
            const size_t Dash = Rest.find('-', At);
            if (At == std::string::npos || Dash == std::string::npos)
                break;
            const size_t Next = Rest.find(',', Dash);
            const std::string Body = Rest.substr(0, At);
            const float X = static_cast<float>(atof(Body.c_str()));
            const float Y = static_cast<float>(atof(Body.c_str() + Body.find(',') + 1));
            Out.push_back({{X, Y}, {atof(Rest.c_str() + At + 1), atof(Rest.c_str() + Dash + 1)}});
            Rest = Next == std::string::npos ? "" : Rest.substr(Next + 1);
        }
        return Out;
    }();
    const double Now = Seconds();
    for (const auto& Item : Items)
    {
        if (Now >= Item.second.first && Now < Item.second.second)
        {
            dx += Item.first.first;
            dy += Item.first.second;
        }
    }
    dx *= ScaleX;
    dy *= ScaleY;
}

void port::SetPointerMotion(bool pointer)
{
    {
        std::lock_guard<std::mutex> Guard(GInputLock);
        if (GPointerMotion == pointer)
            return;
        GPointerMotion = pointer;
        GMotionX = GMotionY = 0.f;
    }
    // sdl then gives a captured mouse's motion as the desktop would move its pointer, in the window's units, instead of
    // the device's counts. it takes the hint at any time, on wayland, x11 and windows.
    SDL_RunOnMainThread([](void* Arg) {
        SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_SYSTEM_SCALE, Arg ? "1" : "0");
        int WindowW, WindowH, X, Y, W, H;
        if (!GWindow || !SDL_GetWindowSize(GWindow, &WindowW, &WindowH))
            return;
        sdl::ImageRect(WindowW, WindowH, X, Y, W, H);
        std::lock_guard<std::mutex> Guard(GInputLock);
        GImageW = static_cast<float>(W);
        GImageH = static_cast<float>(H);
    }, pointer ? &GPointerMotion : nullptr, false);
}

void port::SetMouseCapture(bool capture)
{
    if (GCaptured == capture)
        return;
    GCaptured = capture;
    SDL_RunOnMainThread([](void*) { ApplyKeyboardMode(); }, nullptr, false);
}

bool port::HasFocus(int* changes)
{
    if (changes)
        *changes = GFocusChanges;
    return GFocus;
}

// sdl's clipboard belongs to the main thread, so the game thread waits for it there
void port::SetClipboardText(const char* text)
{
    SDL_RunOnMainThread([](void* Arg) { SDL_SetClipboardText(static_cast<const char*>(Arg)); }, const_cast<char*>(text), true);
}

// port: sdl's message box is not bound to the video driver: with offscreen or dummy, or before there is a window,
// it can fall back to the desktop session's own box and wait for a click, and SDL_OpenURL starts the user's browser
// whatever the driver. so neither runs unless a person is plainly at this game's window.
bool port::DialogsAllowed(const char** why)
{
    const char* Why = ScriptedRun();
    if (!Why && GDedicatedServer)
        Why = "a dedicated server";
    if (!Why && !(SDL_WasInit(SDL_INIT_VIDEO) & SDL_INIT_VIDEO))
        Why = "video not started";
    if (!Why)
    {
        const char* Driver = SDL_GetCurrentVideoDriver();
        if (!Driver || !strcmp(Driver, "offscreen") || !strcmp(Driver, "dummy"))
            Why = "no desktop video driver";
    }
    if (!Why && !GWindow)
        Why = "no window yet";
    if (why)
        *why = Why;
    return !Why;
}

// message boxes belong to the main thread too
bool port::ShowMessage(int type, const char* text)
{
    if (!DialogsAllowed(nullptr))
        return true;
    struct FAsk
    {
        int Type;
        const char* Text;
        bool Answer;
    } Ask = {type, text, true};
    SDL_RunOnMainThread([](void* Arg) {
        FAsk& A = *static_cast<FAsk*>(Arg);
        const SDL_MessageBoxButtonData OkButtons[] = {
            {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "OK"},
        };
        const SDL_MessageBoxButtonData YesNo[] = {
            {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Yes"},
            {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "No"},
        };
        const SDL_MessageBoxButtonData OkCancel[] = {
            {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "OK"},
            {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Cancel"},
        };
        SDL_MessageBoxData Data = {};
        Data.flags = SDL_MESSAGEBOX_INFORMATION;
        Data.window = GWindow;
        Data.title = "Message";
        Data.message = A.Text;
        Data.buttons = A.Type == 1 ? YesNo : A.Type == 2 ? OkCancel : OkButtons;
        Data.numbuttons = A.Type == 1 || A.Type == 2 ? 2 : 1;
        int Button = 1;
        // with no display the box fails, and the answer stays OK or Yes
        if (SDL_ShowMessageBox(&Data, &Button))
            A.Answer = Button == 1;
    }, &Ask, true);
    return Ask.Answer;
}

bool port::OpenURL(const char* url)
{
    if (!DialogsAllowed(nullptr))
        return false;
    return SDL_OpenURL(url);
}

std::string port::ClipboardText()
{
    std::string Text;
    SDL_RunOnMainThread([](void* Arg) {
        if (char* Got = SDL_GetClipboardText())
        {
            *static_cast<std::string*>(Arg) = Got;
            SDL_free(Got);
        }
    }, &Text, true);
    return Text;
}

bool port::PadConnected(int index)
{
    return index == 0 || port::PadPresent(index);
}

bool port::PadPresent(int index)
{
    if (index < 0 || index >= 4)
        return false;
    {
        std::lock_guard<std::mutex> Guard(GInputLock);
        if (index < GPadCount)
            return true;
    }
    for (const FSeqItem& Item : PadSequence())
    {
        if (Item.Pad == index)
            return true;
    }
    return false;
}

// the controllers in the order they were connected
void port::ReadPad(int index, PadState* state)
{
    memset(state, 0, sizeof(*state));
    if (index < 0 || index >= 4)
        return;
    {
        std::lock_guard<std::mutex> Guard(GInputLock);
        if (index < GPadCount)
            *state = GPads[index];
    }
    const double Now = Seconds();
    for (const FSeqItem& Item : PadSequence())
    {
        if (Item.Pad == index && Now >= Item.Start && Now < Item.End)
            Press(state, Item.Name);
    }
}

const char* port::IniName() { return "Aiwha.ini"; }
// the first of the user's preferred locales
const char* port::SystemLanguage()
{
    static char Language[3] = "EN";
    int Count = 0;
    if (SDL_Locale** Locales = SDL_GetPreferredLocales(&Count))
    {
        if (Count > 0 && Locales[0]->language && strlen(Locales[0]->language) >= 2)
        {
            Language[0] = static_cast<char>(toupper(static_cast<unsigned char>(Locales[0]->language[0])));
            Language[1] = static_cast<char>(toupper(static_cast<unsigned char>(Locales[0]->language[1])));
        }
        SDL_free(Locales);
    }
    return Language;
}

// the primary display's desktop mode, in pixels
void port::DesktopResolution(int& width, int& height)
{
    struct FSize
    {
        int Width = 0, Height = 0;
    } Size;
    // video stays up for the window that is made next. sdl 3.2 runs this from its event loop, which went on to read
    // the x11 connection that quitting video had closed, and crashed now and then.
    SDL_RunOnMainThread([](void* Arg) {
        FSize* Out = static_cast<FSize*>(Arg);
        static bool VideoUp = false;
        if (!VideoUp && !SDL_InitSubSystem(SDL_INIT_VIDEO))
            return;
        VideoUp = true;
        if (const SDL_DisplayMode* Mode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay()))
        {
            Out->Width = static_cast<int>(Mode->w * Mode->pixel_density);
            Out->Height = static_cast<int>(Mode->h * Mode->pixel_density);
        }
    }, &Size, true);
    width = Size.Width;
    height = Size.Height;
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

// AIWHA_FIXED_STEP holds the step in seconds
float port::FixedStep()
{
    const char* Step = getenv("AIWHA_FIXED_STEP");
    return Step ? static_cast<float>(atof(Step)) : 0.f;
}
