// port: windows.h and winsock for the few files that call windows, beside the engine's types of the same names.
// only for windows builds. include it after Core.h or instead of it, never from a header the engine shares.
#pragma once

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
// windows's user and gdi names are macros that would rename the engine's methods (GetObject, SendMessage)
#define NOUSER
#define NOGDI

// the engine's DWORD is a 32 bit int and windows's a long, so windows's goes by another name here
#define DWORD WinDWORD
#undef TEXT
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
// psapi's functions from kernel32, as K32GetProcessMemoryInfo, with no psapi.lib to link
#ifndef PSAPI_VERSION
#define PSAPI_VERSION 2
#endif
#include <psapi.h>
#undef DWORD
#undef TEXT
#define TEXT(s) s

#endif
