#include "Core.h"
#include "XboxApi.h"
#include <stdlib.h>

// fatal stand-ins: the code that calls these is xbox code that nothing in the port runs yet
#define XBOX_STUB(Name) appErrorf(TEXT("%s has no implementation outside the xbox"), TEXT(#Name))

void* XboxVirtualAlloc(void*, DWORD, DWORD, DWORD) { XBOX_STUB(VirtualAlloc); return nullptr; }
INT XboxVirtualFree(void*, DWORD, DWORD) { XBOX_STUB(VirtualFree); return 0; }
void* XboxHeapCreate(DWORD, DWORD, DWORD) { XBOX_STUB(HeapCreate); return nullptr; }
INT XboxHeapDestroy(void*) { XBOX_STUB(HeapDestroy); return 0; }
void* XboxHeapAlloc(void*, DWORD, DWORD) { XBOX_STUB(RtlAllocateHeap); return nullptr; }
void* XboxHeapReAlloc(void*, DWORD, void*, DWORD) { XBOX_STUB(RtlReAllocateHeap); return nullptr; }
INT XboxHeapFree(void*, DWORD, void*) { XBOX_STUB(HeapFree); return 0; }
DWORD XboxHeapSize(void*, DWORD, const void*) { XBOX_STUB(RtlSizeHeap); return 0; }
// physical memory is plain memory on a host. the size and the offset of the block sit in front of the result
void* XboxPhysicalAlloc(DWORD Size, DWORD, DWORD Alignment, DWORD)
{
    const size_t Align = Alignment > 16 ? Alignment : 16;
    BYTE* Block = static_cast<BYTE*>(malloc(Size + Align * 2));
    if (!Block)
        return nullptr;
    BYTE* Result = reinterpret_cast<BYTE*>((reinterpret_cast<size_t>(Block) + Align * 2 - 1) & ~(Align - 1));
    reinterpret_cast<DWORD*>(Result)[-2] = Size;
    reinterpret_cast<DWORD*>(Result)[-1] = static_cast<DWORD>(Result - Block);
    return Result;
}
void XboxPhysicalFree(void* Ptr)
{
    if (Ptr)
        free(static_cast<BYTE*>(Ptr) - reinterpret_cast<DWORD*>(Ptr)[-1]);
}
DWORD XboxPhysicalSize(void* Ptr) { return Ptr ? reinterpret_cast<DWORD*>(Ptr)[-2] : 0; }
void XboxPhysicalProtect(void*, DWORD, DWORD) { XBOX_STUB(XPhysicalProtect); }
DWORD XboxQueryMemoryProtect(void*) { XBOX_STUB(XQueryMemoryProtect); return 0; }
void XboxInitializeCriticalSection(void*) { XBOX_STUB(RtlInitializeCriticalSection); }
void XboxEnterCriticalSection(void*) { XBOX_STUB(RtlEnterCriticalSection); }
void XboxLeaveCriticalSection(void*) { XBOX_STUB(RtlLeaveCriticalSection); }
void XboxGlobalMemoryStatus(FXboxMemoryStatus*) { XBOX_STUB(GlobalMemoryStatus); }
DWORD XboxLaunchNewImage(const char*, void*) { XBOX_STUB(XLaunchNewImageA); return 0; }

void* XboxGamepadDeviceTable = nullptr;
void XboxInitDevices(DWORD, void*) { XBOX_STUB(XInitDevices); }
DWORD XboxInputSetState(void*, FXboxFeedback*) { XBOX_STUB(XInputSetState); return 0; }
void XboxInputClose(void*) { XBOX_STUB(XInputClose); }
void XboxGetDeviceChanges(void*, DWORD*, DWORD*) { XBOX_STUB(XGetDeviceChanges); }
void* XboxInputOpen(void*, DWORD, DWORD, void*) { XBOX_STUB(XInputOpen); return nullptr; }
DWORD XboxInputGetState(void*, FXboxInputState*) { XBOX_STUB(XInputGetState); return 0; }
DWORD XboxGetVideoFlags() { XBOX_STUB(XGetVideoFlags); return 0; }
DWORD XboxDeleteSaveGame(const TCHAR*, const TCHAR*) { XBOX_STUB(XDeleteSaveGame); return 0; }
DWORD XboxCreateSaveGame(const TCHAR*, const TCHAR*, DWORD, DWORD, TCHAR*, DWORD) { XBOX_STUB(XCreateSaveGame); return 0; }
void* XboxFindFirstSaveGame(const TCHAR*, FXboxFindData*) { XBOX_STUB(XFindFirstSaveGame); return nullptr; }
INT XboxFindNextSaveGame(void*, FXboxFindData*) { XBOX_STUB(XFindNextSaveGame); return 0; }
INT XboxFindClose(void*) { XBOX_STUB(XFindClose); return 0; }
INT XboxGetDiskFreeSpace(const TCHAR*, QWORD*, QWORD*, QWORD*) { XBOX_STUB(GetDiskFreeSpaceEx); return 0; }
