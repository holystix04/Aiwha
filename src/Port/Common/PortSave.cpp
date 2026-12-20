// the pc client's save containers, as UWindowsClient has them (windrv.dll 0x111016a0 to 0x11103100).
#include "PortSave.h"

#include <cstring>

// port: the pc passes any name on to windows. one that could name another folder is refused here.
static UBOOL IsSaveName(const FString& Name)
{
    return Name.Len() && (*Name)[0] != '.' && !strpbrk(*Name, "/\\:*?\"<>|");
}

static FString SaveHostPath(const FString& Root, const FString& Container)
{
    return FString(*Root) * *Container;
}

// windrv.dll 0x111016a0
UBOOL PortCreateSaveContainer(const FString& Root, const FString& Name, FString& Container)
{
    if (!IsSaveName(Name))
        return 0;
    Container = Name;
    return GFileManager->MakeDirectory(*SaveHostPath(Root, Container), 1);
}

// windrv.dll 0x11101770
UBOOL PortGetSaveContainer(const FString& Root, const FString& Name, FString& Container)
{
    if (!IsSaveName(Name) || !GFileManager->FindFiles(*SaveHostPath(Root, Name), 0, 1).Num())
        return 0;
    Container = Name;
    return 1;
}

// windrv.dll 0x11102f10
UBOOL PortGetSavesAndContainers(const FString& Root, const FString& Prefix, TArray<FString>& Saves, TArray<FString>& Containers)
{
    TArray<FString> Found = GFileManager->FindFiles(*SaveHostPath(Root, Prefix + TEXT("*")), 0, 1);
    for (INT i = 0; i < Found.Num(); i++)
    {
        Saves.AddItem(Found[i]);
        Containers.AddItem(Found[i]);
    }
    return 1;
}

// windrv.dll 0x11103100
UBOOL PortDeleteSaveAndContainer(const FString& Root, const FString& Name)
{
    if (!IsSaveName(Name))
        return 0;
    const FString Host = SaveHostPath(Root, Name);
    TArray<FString> Files = GFileManager->FindFiles(*(Host * TEXT("*")), 1, 0);
    for (INT i = 0; i < Files.Num(); i++)
        GFileManager->Delete(*(Host * *Files[i]), 0, 1);
    return GFileManager->DeleteDirectory(*Host);
}
