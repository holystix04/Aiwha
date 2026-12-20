// a host with no window and no input. it runs until it is interrupted or the game quits.
#include "GameThread.h"
#include "PortApp.h"

#include <atomic>
#include <csignal>
#include <cstdlib>
#include <cstring>

namespace {

std::atomic<bool> GQuit;
static_assert(std::atomic<bool>::is_always_lock_free, "set from a signal handler");

void OnSignal(int)
{
    GQuit = true;
}

struct FGame
{
    int (*Main)(int, char**);
    int Argc;
    char** Argv;
    int Result = 1;
};

}

int port::RunApp(int (*game)(int, char**), int argc, char** argv)
{
    std::signal(SIGINT, OnSignal);
    std::signal(SIGTERM, OnSignal);
    FGame Game = {game, argc, argv};
    RunOnGameThread([](void* Arg) {
        FGame* This = static_cast<FGame*>(Arg);
        This->Result = This->Main(This->Argc, This->Argv);
    }, &Game);
    return Game.Result;
}

bool port::QuitRequested() { return GQuit; }

void port::ReadPad(int, PadState* state) { memset(state, 0, sizeof(*state)); }
bool port::PadConnected(int index) { return index == 0; }
void port::ReadMouse(MouseState* state) { *state = MouseState{}; }
bool port::HasPointer() { return false; }
void port::SetKeyboardEvents(bool) {}
bool port::ReadKeyEvent(KeyEvent*) { return false; }
int port::KeyHeld(int) { return -1; }
const char* port::KeyName(int) { return nullptr; }
void port::ReadMouseMotion(float& dx, float& dy) { dx = dy = 0.f; }
void port::SetMouseCapture(bool) {}
bool port::HasFocus(int* changes)
{
    if (changes)
        *changes = 0;
    return false;
}

const char* port::IniName() { return "Aiwha.ini"; }
const char* port::SettingsName() { return "PortSettings.ini"; }

void port::DefaultResolution(int& width, int& height)
{
    width = 640;
    height = 480;
}

const char* port::DefaultAspect() { return "4:3"; }
const char* port::ButtonIconFolder() { return nullptr; }
const char* port::ButtonKeyName(int) { return nullptr; }
const char* port::ButtonIconNote(int) { return nullptr; }
bool port::AimAssist(float&, float&, float&, float&) { return false; }
bool port::LookResponse(float, float, float, float&, float&) { return false; }
const char* port::ConsoleName() { return nullptr; }

// AIWHA_FIXED_STEP holds the step in seconds
float port::FixedStep()
{
    const char* Step = getenv("AIWHA_FIXED_STEP");
    return Step ? static_cast<float>(atof(Step)) : 0.f;
}
