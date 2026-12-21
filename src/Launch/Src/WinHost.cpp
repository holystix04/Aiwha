// port code: what the launcher needs from windows alone. the program is a windows program, not a console one, as the
// pc's exe was: started from steam or the start menu it opens no console. its log goes to the console it was started
// from, to where it was redirected, or to a file in the user's folder. not part of the decompilation.
#if defined(_WIN32)

#include "PortApp.h"
#include "WinHost.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>

#include <io.h>

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>
#include <vector>

namespace
{
    // whether the log has somewhere to go that a person can see: a console, or a file or pipe it was redirected to
    bool GHasOutput = false;
    // the log file and the crash dump, once the user's folder is known
    char GLogPath[MAX_PATH * 4];
    char GDumpPath[MAX_PATH * 4];

    bool IsUsable(DWORD Which)
    {
        const HANDLE Handle = GetStdHandle(Which);
        return Handle && Handle != INVALID_HANDLE_VALUE && GetFileType(Handle) != FILE_TYPE_UNKNOWN;
    }

    // stderr goes where stdout goes. a program started with no console has no file behind stderr, and _dup2 cannot put
    // one there, so it is opened on nothing first.
    void ShareOutput()
    {
        if (_fileno(stderr) < 0)
            freopen("NUL", "w", stderr);
        _dup2(_fileno(stdout), _fileno(stderr));
        setvbuf(stderr, nullptr, _IONBF, 0);
    }

    void ShowBox(const char* Text)
    {
        // a scripted run has nobody to close the box, and would wait for them forever
        if (port::ScriptedRun())
            return;
        // utf-8 to the wide call, so the box shows names outside the code page as well
        wchar_t Wide[4096];
        if (!MultiByteToWideChar(CP_UTF8, 0, Text, -1, Wide, static_cast<int>(sizeof(Wide) / sizeof(Wide[0]))))
            wcscpy(Wide, L"Aiwha stopped.");
        MessageBoxW(nullptr, Wide, L"Aiwha", MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
    }

    void TellStopped(const char* What)
    {
        if (GHasOutput)
            return;
        std::string Text = std::string("Aiwha stopped: ") + What + ".";
        if (GLogPath[0])
            Text += std::string("\n\nThe log is in ") + GLogPath;
        ShowBox(Text.c_str());
    }

    // the code and the address of a crash, each frame as module+offset for the pdb, and a minidump in the user's folder
    LONG WINAPI OnCrash(EXCEPTION_POINTERS* Info)
    {
        static LONG Entered = 0;
        if (InterlockedExchange(&Entered, 1))
            return EXCEPTION_CONTINUE_SEARCH;
        const EXCEPTION_RECORD* Record = Info->ExceptionRecord;
        fprintf(stderr, "crash: exception 0x%08lx at %p\n", static_cast<unsigned long>(Record->ExceptionCode), Record->ExceptionAddress);

        CONTEXT Context = *Info->ContextRecord;
        STACKFRAME64 Frame = {};
        Frame.AddrPC.Offset = Context.Rip;
        Frame.AddrPC.Mode = AddrModeFlat;
        Frame.AddrFrame.Offset = Context.Rbp;
        Frame.AddrFrame.Mode = AddrModeFlat;
        Frame.AddrStack.Offset = Context.Rsp;
        Frame.AddrStack.Mode = AddrModeFlat;
        const HANDLE Process = GetCurrentProcess();
        const HANDLE Thread = GetCurrentThread();
        SymInitialize(Process, nullptr, TRUE);
        for (int Depth = 0; Depth < 64; Depth++)
        {
            if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, Process, Thread, &Frame, &Context, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr) || !Frame.AddrPC.Offset)
                break;
            const DWORD64 Address = Frame.AddrPC.Offset;
            char Module[MAX_PATH] = "?";
            HMODULE Handle = nullptr;
            if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(Address), &Handle))
            {
                GetModuleFileNameA(Handle, Module, sizeof(Module));
                if (const char* Slash = strrchr(Module, '\\'))
                    memmove(Module, Slash + 1, strlen(Slash));
            }
            char Symbol[sizeof(SYMBOL_INFO) + 256] = {};
            SYMBOL_INFO* Found = reinterpret_cast<SYMBOL_INFO*>(Symbol);
            Found->SizeOfStruct = sizeof(SYMBOL_INFO);
            Found->MaxNameLen = 255;
            DWORD64 Displacement = 0;
            const DWORD64 Base = reinterpret_cast<DWORD64>(Handle);
            if (SymFromAddr(Process, Address, &Displacement, Found))
                fprintf(stderr, "  %s+0x%llx %s+0x%llx\n", Module, static_cast<unsigned long long>(Address - Base), Found->Name, static_cast<unsigned long long>(Displacement));
            else
                fprintf(stderr, "  %s+0x%llx\n", Module, static_cast<unsigned long long>(Address - Base));
        }

        if (GDumpPath[0])
        {
            const HANDLE File = CreateFileA(GDumpPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (File != INVALID_HANDLE_VALUE)
            {
                MINIDUMP_EXCEPTION_INFORMATION Exception = {GetCurrentThreadId(), Info, FALSE};
                if (MiniDumpWriteDump(Process, GetCurrentProcessId(), File, MiniDumpNormal, &Exception, nullptr, nullptr))
                    fprintf(stderr, "crash dump: %s\n", GDumpPath);
                CloseHandle(File);
            }
        }
        fflush(stderr);
        TellStopped("it crashed");
        return EXCEPTION_EXECUTE_HANDLER;
    }

    // a critical error, or an exception nothing caught, ends in abort()
    void OnAbort(int)
    {
        // a critical error is in the log already; an exception is not
        if (const std::exception_ptr Thrown = std::current_exception())
        {
            try
            {
                std::rethrow_exception(Thrown);
            }
            catch (const std::exception& Error)
            {
                fprintf(stderr, "stopped by an exception: %s\n", Error.what());
            }
            catch (...)
            {
                fprintf(stderr, "stopped by an exception\n");
            }
        }
        fflush(stdout);
        fflush(stderr);
        TellStopped("an error it could not recover from");
        _exit(3);
    }
}

void winhost::Start()
{
    // started from a console, the log goes there; redirected, it goes where it was sent
    GHasOutput = IsUsable(STD_OUTPUT_HANDLE);
    if (!GHasOutput && AttachConsole(ATTACH_PARENT_PROCESS))
    {
        freopen("CONOUT$", "w", stdout);
        freopen("CONOUT$", "w", stderr);
        GHasOutput = true;
    }
    else if (GHasOutput && !IsUsable(STD_ERROR_HANDLE))
    {
        // stdout alone was redirected: errors go to the same place
        ShareOutput();
    }
    SetUnhandledExceptionFilter(OnCrash);
    signal(SIGABRT, OnAbort);
    // no dialog or error report of the c library's own on abort; the handler above says what happened
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
}

void winhost::UseUserFolder(const char* UserDir)
{
    snprintf(GDumpPath, sizeof(GDumpPath), "%sAiwha.dmp", UserDir);
    if (GHasOutput)
        return;
    // nobody can see the log, so it goes to a file. stderr shares it, for critical errors and crashes.
    snprintf(GLogPath, sizeof(GLogPath), "%sAiwha.log", UserDir);
    if (freopen(GLogPath, "w", stdout))
    {
        setvbuf(stdout, nullptr, _IONBF, 0);
        ShareOutput();
    }
    else
        GLogPath[0] = 0;
}

void winhost::ShowError(const char* Text)
{
    if (!GHasOutput)
        ShowBox(Text);
}

// a word of a command line, quoted as windows's c runtime reads it back: backslashes before a quote are doubled
static std::string QuoteArg(const std::string& Arg)
{
    if (!Arg.empty() && Arg.find_first_of(" \t\"") == std::string::npos)
        return Arg;
    std::string Quoted = "\"";
    size_t Slashes = 0;
    for (char C : Arg)
    {
        if (C == '\\')
        {
            Slashes++;
            continue;
        }
        Quoted.append(C == '"' ? Slashes * 2 + 1 : Slashes, '\\');
        Slashes = 0;
        Quoted += C;
    }
    Quoted.append(Slashes * 2, '\\');
    return Quoted + "\"";
}

unsigned long winhost::StartProgram(const char* Program, const std::vector<std::string>& Args, const char* Dir, unsigned long& Error)
{
    std::string CommandLine = QuoteArg(Program);
    for (const std::string& Arg : Args)
        CommandLine += " " + QuoteArg(Arg);
    STARTUPINFOA Startup = {};
    Startup.cb = sizeof(Startup);
    PROCESS_INFORMATION Process = {};
    if (!CreateProcessA(Program, &CommandLine[0], nullptr, nullptr, FALSE, 0, nullptr, Dir, &Startup, &Process))
    {
        Error = GetLastError();
        return 0;
    }
    CloseHandle(Process.hThread);
    CloseHandle(Process.hProcess);
    return Process.dwProcessId;
}

#endif
