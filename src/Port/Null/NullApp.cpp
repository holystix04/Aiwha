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
bool port::PadPresent(int) { return false; }
void port::ReadMouse(MouseState* state) { *state = MouseState{}; }
bool port::ReadKeyEvent(KeyEvent*) { return false; }
int port::KeyHeld(int) { return -1; }
const char* port::KeyName(int) { return nullptr; }
void port::ReadMouseMotion(float& dx, float& dy) { dx = dy = 0.f; }
void port::SetPointerMotion(bool) {}
void port::ScriptKey(int, bool) {}
void port::ScriptMotion(float, float) {}
void port::ScriptText(const char*) {}
void port::SetMouseCapture(bool) {}
bool port::HasFocus(int* changes)
{
    if (changes)
        *changes = 0;
    return false;
}

// no clipboard without a host
void port::SetClipboardText(const char*) {}
std::string port::ClipboardText() { return std::string(); }
// nobody to ask, and nothing opens
bool port::DialogsAllowed(const char** why)
{
    if (why)
        *why = "no window in this build";
    return false;
}
bool port::ShowMessage(int, const char*) { return true; }
bool port::OpenURL(const char*) { return false; }

const char* port::IniName() { return "Aiwha.ini"; }
void port::DesktopResolution(int& width, int& height) { width = height = 0; }
const char* port::SystemLanguage() { return "EN"; }
bool port::AimAssist(float&, float&, float&, float&) { return false; }

// AIWHA_FIXED_STEP holds the step in seconds
float port::FixedStep()
{
    const char* Step = getenv("AIWHA_FIXED_STEP");
    return Step ? static_cast<float>(atof(Step)) : 0.f;
}
