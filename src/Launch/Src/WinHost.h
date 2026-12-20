// port code: the launcher's windows host. see WinHost.cpp.
#pragma once

#if defined(_WIN32)
namespace winhost
{
// first thing in main: finds where the log can go, and reports crashes and critical errors
void Start();
// the user's folder, with a slash at its end: the log goes to a file there when nobody would see it, and a crash's dump
void UseUserFolder(const char* UserDir);
// an error before the game starts, in a message box when the log has nowhere to be seen
void ShowError(const char* Text);
}
#endif
