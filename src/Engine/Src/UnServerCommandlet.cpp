#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include "FConfigCacheIni.h"

// 0x000a3bca, the pc's 0x103f7220: the server logs to stdout and loads lazily, as a server and neither client
// nor editor
void UServerCommandlet::StaticConstructor()
{
    LogToStdout = 1;
    IsServer = 1;
    IsClient = 0;
    IsEditor = 0;
    LazyLoad = 1;
}

// 0x000a3db2
INT UServerCommandlet::Main(const TCHAR* Parms)
{
    TCHAR Language[256];
    if (GConfig->GetString(TEXT("Engine.Engine"), TEXT("Language"), Language, 256))
        UObject::SetLanguage(Language);

    UClass* EngineClass = UObject::StaticLoadClass(UEngine::StaticClass(), nullptr, TEXT("ini:Engine.Engine.GameEngine"), nullptr, LOAD_NoFail, nullptr);
    UEngine* Engine = static_cast<UEngine*>(UObject::StaticConstructObject(EngineClass));
    Engine->Init();

    GIsRunning = 1;
    DOUBLE LastTime = appSeconds();
    DOUBLE LastRateTime = LastTime;
    INT TickCount = 0;
    while (GIsRunning && !GIsRequestingExit)
    {
        GStats.Tick();
        const DOUBLE Now = appSeconds();
        Engine->Tick(static_cast<FLOAT>(Now - LastTime));
        TickCount++;
        LastTime = Now;
        if (LastRateTime + 1.0 < Now)
        {
            Engine->CurrentTickRate = static_cast<FLOAT>(TickCount / (Now - LastRateTime));
            TickCount = 0;
            LastRateTime = Now;
        }

        const FLOAT MaxTickRate = Engine->GetMaxTickRate();
        if (0.f < MaxTickRate)
        {
            const FLOAT Delay = static_cast<FLOAT>(1.0 / MaxTickRate - (appSeconds() - Now));
            appSleep(Delay > 0.f ? Delay : 0.f);
        }
    }
    GIsRunning = 0;
    return 0;
}
