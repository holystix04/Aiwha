#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include "UnProfile.h"
#include "FConfigCacheIni.h"

FProfileManager* GProfileManager = NULL;
// port: the pc's folder (its GSavePath, core.dll 0x1017f6a0), the same as [Core.System] SavePath in its System.ini
FString GSaveRoot(TEXT("../Save/"));
FString GGlobalSettingsSaveName;

// rereads User.ini into every class default and every object
static void ReloadUserConfig()
{
    for (INT i = 0; i < GObjObjects.Num(); i++)
    {
        UClass* Class = Cast<UClass>(GObjObjects[i]);
        if (Class && Class->GetDefaultObject())
            Class->GetDefaultObject()->LoadConfig(0, NULL, TEXT("User.ini"));
    }
    for (INT i = 0; i < GObjObjects.Num(); i++)
    {
        if (GObjObjects[i])
            GObjObjects[i]->LoadConfig(0, NULL, TEXT("User.ini"));
    }
}

FProfileManager::FProfileManager()
    : Client(NULL), Current(-1)
{
    GProfileManager = this;
}

void FProfileManager::Init(UClient* InClient, FString InPrefix)
{
    Client = InClient;
    Prefix = InPrefix + TEXT("_");
    TArray<FString> Saves;
    TArray<FString> Containers;
    Client->GetSavesAndContainers(Prefix, Saves, Containers);
    for (INT i = 0; i < Saves.Num(); i++)
        Add(Saves[i].Right(Saves[i].Len() - Prefix.Len()), 1);
}

UBOOL FProfileManager::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
    INT Device = 0;
    if (ParseCommand(&Cmd, TEXT("NAME_EXISTS")))
    {
        FString Name;
        if (!Parse(Cmd, TEXT("NAME="), Name))
            return 0;
        Ar.Log(*FString::Printf(FindProfile(Name) >= 0 ? TEXT("1") : TEXT("0")));
    }
    // the xbox carries on after NAME_EXISTS
    if (ParseCommand(&Cmd, TEXT("CHECK_NAME")))
    {
        FString Name;
        if (!Parse(Cmd, TEXT("NAME="), Name))
            return 0;
        Ar.Log(*FString::Printf(TEXT("%s"), *Name));
        return 1;
    }

    FString Name;
    FString Face;
    INT Result = 0;
    if (ParseCommand(&Cmd, TEXT("LIST")))
    {
        if (!Parse(Cmd, TEXT("DEVICE="), Device))
            return 0;
        INT Unique = 0;
        if (!Parse(Cmd, TEXT("UNIQUE="), Unique))
            return 0;
        Ar.Log(*List(Unique));
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("INUSE")))
    {
        if (!Parse(Cmd, TEXT("DEVICE="), Device) || !Parse(Cmd, TEXT("NAME="), Name))
            return 0;
        const INT Index = FindProfile(Name);
        if (Index >= 0)
            Result = IsInUse(Index);
    }
    else if (ParseCommand(&Cmd, TEXT("NEW")))
    {
        if (!Parse(Cmd, TEXT("DEVICE="), Device) || !Parse(Cmd, TEXT("NAME="), Name) || !Parse(Cmd, TEXT("FACE="), Face))
            return 0;
        Result = Create(Name, -1);
    }
    else if (ParseCommand(&Cmd, TEXT("LOAD")))
    {
        if (!Parse(Cmd, TEXT("DEVICE="), Device) || !Parse(Cmd, TEXT("NAME="), Name))
            return 0;
        INT GamePadIndex = -1;
        if (!Parse(Cmd, TEXT("GAMEPADINDEX="), GamePadIndex))
            GamePadIndex = -1;
        const INT Index = FindProfile(Name);
        if (Index >= 0)
            Result = Load(Index, GamePadIndex, 0);
    }
    else if (ParseCommand(&Cmd, TEXT("RELOAD")))
    {
        if (!Parse(Cmd, TEXT("DEVICE="), Device))
            return 0;
        INT GamePadIndex = -1;
        if (!Parse(Cmd, TEXT("GAMEPADINDEX="), GamePadIndex))
            GamePadIndex = -1;
        Reload(GamePadIndex);
        return 1;
    }
    else if (ParseCommand(&Cmd, TEXT("UPDATENAMED")))
    {
        if (!Parse(Cmd, TEXT("NAME="), Name))
            return 0;
        const INT Index = FindProfile(Name);
        if (Index >= 0)
            Result = Save(Index);
    }
    else if (ParseCommand(&Cmd, TEXT("UPDATECURRENT")))
    {
        if (Current >= 0)
            Result = Save(Current);
    }
    else if (ParseCommand(&Cmd, TEXT("DELETE")))
    {
        if (!Parse(Cmd, TEXT("DEVICE="), Device) || !Parse(Cmd, TEXT("NAME="), Name))
            return 0;
        INT bCurrent = 0;
        if (!Parse(Cmd, TEXT("CURRENT="), bCurrent))
            return 0;
        const INT Index = FindProfile(Name);
        if (Index >= 0)
            Result = Delete(Index, bCurrent, 1);
    }
    else if (ParseCommand(&Cmd, TEXT("GETCURRENTPROFILE")))
    {
        if (!Parse(Cmd, TEXT("DEVICE="), Device))
            return 0;
        Ar.Log(*GetCurrentProfileName());
        return 1;
    }
    else if (ParseCommand(&Cmd, TEXT("VERIFY")))
    {
        if (!Parse(Cmd, TEXT("NAME="), Name))
            return 0;
        if (FindProfile(Name) >= 0)
            Result = Verify(Name);
    }
    else
    {
        return 0;
    }
    Ar.Log(*FString::Printf(TEXT("%d"), Result));
    return 1;
}

void FProfileManager::Empty()
{
    Profiles.Empty();
}

FString FProfileManager::GetSavePath(const FString& Name)
{
    FString Container;
    GEngine->Client->GetSaveContainer(Prefix + Name, Container);
    return GetSaveRoot() * *Container;
}

UBOOL FProfileManager::Verify(const FString& Name)
{
    return Client->VerifyFile(GetSavePath(Name) * TEXT("User.ini"));
}

UBOOL FProfileManager::Create(const FString& Name, INT GamePadIndex)
{
    const INT Index = Add(Name, 0);
    GConfig->Flush(0, TEXT("User.ini"));
    FURL URL(NULL);
    GUserIniDir = Profiles[Index].SavePath;
    SetPlayerName(URL, FString(TEXT("User.ini")), Name);
    Load(Index, GamePadIndex, 1);
    return 1;
}

UBOOL FProfileManager::Load(INT Index, INT GamePadIndex, BYTE bNoFlush)
{
    if (!bNoFlush)
        GConfig->Flush(0, TEXT("User.ini"));
    if (GUserIniDir != TEXT(""))
    {
        // back to the default User.ini first
        GUserIniDir = TEXT("");
        GConfig->Flush(1, TEXT("User.ini"));
        ReloadUserConfig();
        GConfig->Flush(1, TEXT("User.ini"));
    }
    GUserIniDir = Profiles[Index].SavePath;
    const UBOOL Result = Apply(Index, GamePadIndex);
    if (Result)
    {
        Current = Index;
    }
    else
    {
        Current = -1;
        GUserIniDir = TEXT("");
    }
    return Result;
}

UBOOL FProfileManager::Save(INT Index)
{
    APlayerController* Player = NULL;
    for (INT i = 0; i < Client->Viewports.Num(); i++)
    {
        // the xbox reads the name before it checks the controller
        FString PlayerName = Client->Viewports[i]->Actor->PlayerReplicationInfo->PlayerName;
        if (Client->Viewports[i]->Actor && PlayerName == Profiles[Index].Name)
        {
            Player = Client->Viewports[i]->Actor;
            break;
        }
    }
    if (!Player)
        return 0;
    GConfig->Flush(1);
    FString Ini(TEXT("User.ini"));
    Player->SaveConfig(0x4000 /* CPF_Config */, *Ini);
    GConfig->Flush(0, *Ini);
    return 1;
}

BYTE FProfileManager::Delete(INT Index, INT Unused, UBOOL bDetach)
{
    if (bDetach)
        GConfig->Detach(*Profiles[Index].IniName);
    FString SaveName = Prefix + Profiles[Index].Name;
    const BYTE Result = static_cast<BYTE>(GEngine->Client->DeleteSaveAndContainer(SaveName));
    Profiles.Remove(Index, 1);
    Current = -1;
    return Result;
}

INT FProfileManager::Add(const FString& Name, UBOOL bExisting)
{
    const INT Index = Profiles.AddZeroed();
    if (!bExisting)
    {
        FString Container;
        GEngine->Client->CreateSaveContainer(Prefix + Name, Container);
    }
    Profiles[Index].Name = Name;
    Profiles[Index].SavePath = GetSavePath(Name);
    Profiles[Index].IniName = GetIniName(Name, 0);
    Profiles[Index].bRead = 0;
    return Index;
}

INT FProfileManager::FindProfile(const FString& Name)
{
    if (Name.Len() > 0)
    {
        // port: the menu gives the name back in capitals, accented letters too (Caps, core 0x1014d3a0), and the pc's
        // compare (core 0x10110060) ignores the case of a to z alone, so it called a profile with one damaged
        const FString Capitals = Name.Caps();
        for (INT i = 0; i < Profiles.Num(); i++)
        {
            if (Profiles[i].Name.Caps() == Capitals)
                return i;
        }
    }
    return -1;
}

UBOOL FProfileManager::IsInUse(INT Index)
{
    for (INT i = 0; i < Client->Viewports.Num(); i++)
    {
        APlayerController* Player = Client->Viewports[i]->Actor;
        if (Player && FString(Player->GetName()) == Profiles[Index].Name)
            return 1;
    }
    return 0;
}

FString FProfileManager::GetCurrentProfileName()
{
    if (Current < 0)
        return FString(TEXT("<Default>"));
    return Profiles[Current].Name;
}

FString FProfileManager::List(UBOOL bUnused)
{
    TArray<FString> Names;
    for (INT i = 0; i < Profiles.Num(); i++)
    {
        if (!bUnused || !IsInUse(i))
            Names.AddItem(Profiles[i].Name);
    }
    // 0x001828ba
    FString Result;
    for (INT i = 0; i < Names.Num(); i++)
    {
        if (i > 0)
            Result += TEXT(",");
        Result += Names[i];
    }
    return Result;
}

void FProfileManager::Reload(INT GamePadIndex)
{
    if (Current >= 0)
        Load(Current, GamePadIndex, 0);
}

void FProfileManager::SetPlayerName(FURL& URL, const FString& Ini, const FString& Name)
{
    URL.LoadURLConfig(TEXT("DefaultPlayer"), *Ini);
    URL.AddOption(*FString::Printf(TEXT("Name=%s"), *Name));
    URL.SaveURLConfig(TEXT("DefaultPlayer"), TEXT("Name"), *Ini);
}

UBOOL FProfileManager::Apply(INT Index, INT GamePadIndex)
{
    FString Ini = Profiles[Index].IniName;
    FString Name = Profiles[Index].Name;
    if (!Profiles[Index].bRead)
    {
        GConfig->Flush(1, TEXT("User.ini"));
        Profiles[Index].bRead = 1;
    }

    APlayerController* Player;
    if (GamePadIndex == -1)
    {
        // every player: the default url and all config from User.ini
        FString UserIni(TEXT("User.ini"));
        SetPlayerName(CastChecked<UGameEngine>(Client->Engine)->LastURL, UserIni, Name);
        ReloadUserConfig();
        if (!Client->Viewports.Num())
            return 1;
        Player = Client->Viewports[0]->Actor;
    }
    else
    {
        // the one player on the pad, from the profile's ini
        UViewport* Viewport = NULL;
        for (INT i = 0; i < Client->Viewports.Num(); i++)
        {
            if (Client->Viewports[i]->GamePadIndex == GamePadIndex)
            {
                Viewport = Client->Viewports[i];
                break;
            }
        }
        if (Viewport->Actor)
        {
            Viewport->Actor->LoadConfig(0, NULL, *Ini);
            if (Viewport->Actor->PlayerInput)
                Viewport->Actor->PlayerInput->LoadConfig(0, NULL, *Ini);
        }
        if (Viewport->Input)
            Viewport->Input->LoadConfig(0, NULL, *Ini);
        Player = Viewport->Actor;
    }
    if (Player)
        Player->eventUpdateName(Name);
    return 1;
}

FString FProfileManager::GetIniName(const FString& Name, UBOOL bSystem)
{
    if (!bSystem)
        return (GetSavePath(Name) * TEXT("User")) + TEXT(".") + TEXT("ini");
    return GetSystemPath() + Name + TEXT(".") + TEXT("ini");
}

FString FProfileManager::GetSystemPath()
{
    return FString(TEXT("..")) + TEXT("\\") + TEXT("System") + TEXT("\\");
}

FString FProfileManager::GetSaveRoot()
{
    return GSaveRoot;
}
