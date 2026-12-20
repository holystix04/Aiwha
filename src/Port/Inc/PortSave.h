#pragma once

#include "Core.h"

// the pc client's save containers (UWindowsClient, windrv.dll 0x111016a0 to 0x11103100) on the file manager: a save's
// container is a folder with the save's name in Root, the folder saves are kept in (GSys->SavePath). a save named X is
// Root/X/X.cts, and a profile named P is the container Profile_P with its User.ini.

// makes the save's folder and gives its name. port: a name that is not a plain folder name is refused, since the pc
// leaves that to windows
UBOOL PortCreateSaveContainer(const FString& Root, const FString& Name, FString& Container);
// gives the name of the save's folder if it is there
UBOOL PortGetSaveContainer(const FString& Root, const FString& Name, FString& Container);
// lists the folders whose names start with Prefix, each as a save and as its container
UBOOL PortGetSavesAndContainers(const FString& Root, const FString& Prefix, TArray<FString>& Saves, TArray<FString>& Containers);
// deletes the files in the save's folder, then the folder
UBOOL PortDeleteSaveAndContainer(const FString& Root, const FString& Name);
