#pragma once

#include "UnObjBas.h"
#include "UnOutputDevice.h"

// a subsystem: an object that also takes console commands
class USubsystem : public UObject, public FExec
{
    DECLARE_CLASS(USubsystem, UObject, CLASS_Abstract | CLASS_Transient, UObject)
public:
    UBOOL Exec(const TCHAR* Cmd, FOutputDevice& Ar) override { return 0; }
    // pc (core 0x10105b20, 0x10105b30, 0x10105b40, 0x10105b50): the pc's subsystems share these slots;
    // the base versions do nothing
    virtual void ActorDestroyedCallback(UObject* Actor) {}
    virtual void CleanupLevel() {}
    virtual void Tick(FLOAT DeltaTime) {}
    virtual DWORD GetMemory() const { return 0; }
};

class ULanguage : public UObject
{
    DECLARE_CLASS(ULanguage, UObject, CLASS_Abstract | CLASS_Transient, UObject)
public:
    INT Unknown28;
};

// engine settings from [Core.System] in System.ini, mainly where packages are found
class USystem : public USubsystem
{
    DECLARE_CLASS(USystem, USubsystem, CLASS_Config, UObject)
public:
    USystem();
    void StaticConstructor();
    UBOOL Exec(const TCHAR* Cmd, FOutputDevice& Ar) override;
    // pc (core 0x1016b5a0); the xbox's has the base's 0
    DWORD GetMemory() const override;

    INT             Unknown2C; // set to 1 by the constructor; nothing in Core reads it
    INT             PurgeCacheDays;
    FStringNoInit   SavePath;
    FStringNoInit   CachePath;
    FStringNoInit   CacheExt;
    FStringNoInit   SourcePath;
    // package search patterns such as ..\System\*.u
    TArrayNoInit<FString> Paths;
    // log events to hide
    TArrayNoInit<FName> Suppress;
    // the Linear paths are searched only with this set
    UBOOL           bLinearLoad;
    UBOOL           bLinearSave;
};

extern USystem* GSys;
