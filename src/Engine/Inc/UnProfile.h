#pragma once

#include "Core.h"

class UClient;
struct FURL;

// one player profile. 0x1c bytes on the xbox.
struct FProfileInfo
{
    FString Name;     // 0x00
    FString IniName;  // 0x08, the profile's User.ini
    FString SavePath; // 0x10, the save container that holds it
    UBOOL   bRead;    // 0x18, set once User.ini was reread for it
};

// names invented. the player profiles, each kept in its own save container. UGameEngine::Init makes the one
// instance. xbox vtable 0x003de4c4; slots 0x04 and 0x0c are empty and never called.
class FProfileManager
{
public:
    UClient*             Client;   // 0x04
    TArray<FProfileInfo> Profiles; // 0x08
    INT                  Current;  // 0x10, the loaded profile or -1
    FString              Prefix;   // 0x14, the engine's ProfilePrefix and an underscore

    // 0x00181f15
    FProfileManager();
    virtual ~FProfileManager() {}

    // 0x001821ff. adds a profile for each of the client's save containers that starts with the prefix.
    virtual void Init(UClient* InClient, FString InPrefix);
    // 0x00182dad. the PROFILE commands.
    virtual UBOOL Exec(const TCHAR* Cmd, FOutputDevice& Ar);
    // 0x00181f35
    virtual void Empty();
    // 0x00182b74. the profile's save container under the save root.
    virtual FString GetSavePath(const FString& Name);
    // 0x00182375
    virtual UBOOL Verify(const FString& Name);
    // 0x00181f40. a new profile with the player's name, loaded for the pad.
    virtual UBOOL Create(const FString& Name, INT GamePadIndex);
    // 0x001824ba. makes the profile's User.ini the one in use and loads it, for one pad or all of them.
    virtual UBOOL Load(INT Index, INT GamePadIndex, BYTE bNoFlush);
    // 0x001825cf. writes the config of the player with the profile's name.
    virtual UBOOL Save(INT Index);
    // 0x001826cb
    virtual BYTE Delete(INT Index, INT Unused, UBOOL bDetach);
    // 0x00182c6a. makes the save container unless it exists.
    virtual INT Add(const FString& Name, UBOOL bExisting);

    // 0x00181ce0
    INT FindProfile(const FString& Name);
    // 0x00182400. whether a local player controller has the profile's name.
    UBOOL IsInUse(INT Index);
    // 0x0018279f
    FString GetCurrentProfileName();
    // 0x00182924. the names, comma separated; the ones not in use when bUnused.
    FString List(UBOOL bUnused);
    // 0x00181cca
    void Reload(INT GamePadIndex);

private:
    // 0x00181d5c
    void SetPlayerName(FURL& URL, const FString& Ini, const FString& Name);
    // 0x00181fd2
    UBOOL Apply(INT Index, INT GamePadIndex);
    // 0x001829ca. in the save container, or in the system directory when bSystem.
    FString GetIniName(const FString& Name, UBOOL bSystem);
    // 0x001827cf
    FString GetSystemPath();
    // 0x001828a3
    FString GetSaveRoot();
};

// 0x004ab474
extern FProfileManager* GProfileManager;
// 0x0045a7f8. where the save containers are.
extern FString GSaveRoot;
// 0x0045a7d0. the xbox's launcher set it; on the pc it is empty.
extern FString GGlobalSettingsSaveName;
