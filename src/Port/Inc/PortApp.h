// what the launcher and viewport need from the host. every port implements this.
#pragma once

#include <cstdint>
#include <cstdlib>
#include <string>

namespace port {

// runs the game on its own thread while the calling thread serves the host's event loop. returns the game's result.
int RunApp(int (*game)(int, char**), int argc, char** argv);

// bits of PadState::Digital, in xbox order
enum PadDigital
{
    PAD_DpadUp = 1,
    PAD_DpadDown = 2,
    PAD_DpadLeft = 4,
    PAD_DpadRight = 8,
    PAD_Start = 16,
    PAD_Back = 32,
    PAD_LeftThumb = 64,
    PAD_RightThumb = 128,
};

// indices of PadState::Analog, in xbox order
enum PadAnalog
{
    PAD_A,
    PAD_B,
    PAD_X,
    PAD_Y,
    PAD_Black,
    PAD_White,
    PAD_LeftTrigger,
    PAD_RightTrigger,
};

struct PadState
{
    uint8_t Analog[8];
    uint8_t Digital;
    int16_t LeftX, LeftY, RightX, RightY;
};

// controllers 0 to 3. pad 0 always exists, whether or not one is connected.
void ReadPad(int index, PadState* state);
bool PadConnected(int index);
// whether a controller is plugged in as pad index, or a pad sequence names it: pad 0 counts only then
bool PadPresent(int index);

// bits of MouseState::Buttons
enum MouseButton
{
    MOUSE_Left = 1,
    MOUSE_Right = 2,
    MOUSE_Middle = 4,
    MOUSE_X1 = 8,
    MOUSE_X2 = 16,
};

struct MouseState
{
    // 0 to 1 across the drawn game image, from its top left
    float X, Y;
    int Buttons;
    // wheel notches since the last read, away from the user positive
    int Wheel;
    // false while the pointer is outside the game image
    bool Inside;
};

// the host pointer. the wheel count is taken by the read, so one caller reads it each frame.
void ReadMouse(MouseState* state);

// the keyboard and mouse as the pc's windows viewport read them. keys are windows virtual key codes, which the
// game's EInputKey follows.
enum KeyEventType
{
    KEY_Down,   // a press, sent again while the key repeats
    KEY_Up,
    KEY_Char,   // a typed character, as windows' WM_CHAR: Code is its Latin-1 value
};

struct KeyEvent
{
    KeyEventType Type;
    int Code;
    // for KEY_Down, whether alt was held: alt+enter is the window's own
    bool Alt;
};

// the next queued key event (the keys and typed characters queue up); false once the queue is empty
bool ReadKeyEvent(KeyEvent* event);
// whether a key is down now: 1 down, 0 up, -1 for a code the keyboard has no key for
int KeyHeld(int key);
// the host's name for a key, in the user's keyboard layout; null when it has none
const char* KeyName(int key);
// the mouse's movement since the last read, in the host's raw counts (right and down positive), or while
// SetPointerMotion is on, as parts of the drawn game image's width and height
void ReadMouseMotion(float& dx, float& dy);
// whether a captured mouse moves a pointer: its movement then has the desktop's pointer speed and acceleration, where
// aiming wants the raw counts. a change drops what has not been read.
void SetPointerMotion(bool pointer);
// dev aid: a scripted key or mouse button (0x01, 0x02, 0x04) held down until it is let go, and scripted mouse motion
// in raw counts, as a player's hands would give them
void ScriptKey(int key, bool down);
void ScriptMotion(float dx, float dy);
// dev aid: utf-8 text typed as the host's text input gives it, through the same conversion to the game's characters
void ScriptText(const char* utf8);
// captured, the pointer is hidden and held in the window, and only motion is read
void SetMouseCapture(bool capture);
// the system clipboard's text, in UTF-8: replaced, and read (empty when it holds no text)
void SetClipboardText(const char* text);
std::string ClipboardText();
// port: the development aid that says nobody is at this run to answer a message box, or null
inline const char* ScriptedRun()
{
    for (const char* Name : {"AIWHA_NO_DIALOGS", "AIWHA_AUTOTEST", "AIWHA_EXEC_SEQ", "AIWHA_KEY_SEQ", "AIWHA_DUMP_DIR"})
        if (const char* Value = std::getenv(Name); Value && *Value)
            return Name;
    return nullptr;
}
// port: whether this run may put a message box or a browser on the desktop. no for a scripted or automated
// run, a dedicated server, a video driver with no desktop (offscreen, dummy) and a host without one; Why says
// which, for the log.
bool DialogsAllowed(const char** why);
// asks the player in a message box: type 0 OK, 1 Yes and No, 2 OK and Cancel. true for OK or Yes; a host
// that cannot show one answers true.
bool ShowMessage(int type, const char* text);
// hands a URL to the system's opener; false when nothing took it
bool OpenURL(const char* url);
// whether the window has the keyboard focus. the count goes up every time the focus moves.
bool HasFocus(int* changes);

// true once the host has asked the app to quit. the game thread polls it and shuts down the normal way.
bool QuitRequested();

// the port's ini in the System folder, written by tools/install.py or tools/make_port_ini.py
const char* IniName();

// the size of the desktop the window opens on, which the first run takes for the game's own; 0 when the host has no
// display or does not know it
void DesktopResolution(int& width, int& height);
// the user's language as two capital letters ("EN", "DE"), as windows' abbreviated language name began; "EN" when the
// host has none
const char* SystemLanguage();

// aim help on top of the xbox's: auto aim cone scale, turn slowdown over enemies, and the pull towards an enemy near the
// crosshair (share of the gap per second, cone in degrees). false keeps the xbox's
bool AimAssist(float& coneScale, float& slowdown, float& pullRate, float& pullDegrees);
// a dev option: seconds every frame steps the game by, for runs that draw the same frames; 0 for real time
float FixedStep();

}
