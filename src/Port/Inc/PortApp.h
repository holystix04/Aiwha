// what the launcher and viewport need from the host. every port implements this.
#pragma once

#include <cstdint>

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

// pads 0 to 3. pad 0 always exists, since the keyboard is part of it.
void ReadPad(int index, PadState* state);
bool PadConnected(int index);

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
// whether the host has a pointer; without one the menus run the xbox way, with no windows mouse
bool HasPointer();

// the keyboard and mouse as the pc's windows viewport read them, for the pc release. keys are windows virtual key
// codes, which the game's EInputKey follows.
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

// while on, the keyboard is no longer part of pad 0 and its keys and typed characters queue up for ReadKeyEvent
void SetKeyboardEvents(bool on);
// the next queued key event; false once the queue is empty
bool ReadKeyEvent(KeyEvent* event);
// whether a key is down now: 1 down, 0 up, -1 for a code the keyboard has no key for
int KeyHeld(int key);
// the host's name for a key, in the user's keyboard layout; null when it has none
const char* KeyName(int key);
// the mouse's movement since the last read, in the host's raw counts (right and down positive)
void ReadMouseMotion(float& dx, float& dy);
// captured, the pointer is hidden and held in the window, and only motion is read
void SetMouseCapture(bool capture);
// whether the window has the keyboard focus. the count goes up every time the focus moves.
bool HasFocus(int* changes);

// true once the host has asked the app to quit. the game thread polls it and shuts down the normal way.
bool QuitRequested();

// the port's ini in the System folder, written by tools/make_port_ini.py
const char* IniName();

// the video settings file in the System folder, and the size the game draws at until one is saved
const char* SettingsName();
void DefaultResolution(int& width, int& height);
// the aspect ratio the video options start at, as the menu names it ("4:3", "16:9")
const char* DefaultAspect();

// the folder under PortSystem/Buttons whose pictures replace the xbox button icons, written by
// tools/make_button_icons.py; null keeps the xbox icons
const char* ButtonIconFolder();
// the name a button prompt prints for a pad key (206 to 215) that has no picture; null keeps the xbox's key name
const char* ButtonKeyName(int key);
// text a button prompt prints after a key's picture when the picture alone does not say which button; null for none
const char* ButtonIconNote(int key);
// aim help on top of the xbox's: auto aim cone scale, turn slowdown over enemies, and the pull towards an enemy near the
// crosshair (share of the gap per second, cone in degrees). false keeps the xbox's
bool AimAssist(float& coneScale, float& slowdown, float& pullRate, float& pullDegrees);
// the host's own right stick response: from the stick (each axis -1 to 1, up positive) and the frame's seconds, the look
// rates (-1 to 1) that the game's sensitivity then scales. false keeps the xbox's curve and its ramp to full speed.
bool LookResponse(float stickX, float stickY, float seconds, float& lookX, float& lookY);
// the console name on-screen text shows in place of "Xbox"; null keeps the xbox's text
const char* ConsoleName();

// a dev option: seconds every frame steps the game by, for runs that draw the same frames; 0 for real time
float FixedStep();

}
