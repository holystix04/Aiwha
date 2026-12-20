#include "XGameClasses.h"

#include <string.h>

// the game type and map lists built from the .int files, once on first use.
namespace
{
    UCacheGameTypes* GGameTypeCache = nullptr; // 0x0049f934
    UCacheMaps* GMapCache = nullptr;           // 0x0049f930

    // 0x0015e868
    void ParseGameType(UCacheGameTypes* Cache, const TCHAR* Key, const TCHAR* Value)
    {
        if (appStricmp(Key, TEXT("GameType")) != 0)
            return;

        FGameTypeRecord Record;
        memset(static_cast<void*>(&Record), 0, sizeof(Record));
        Parse(Value, TEXT("GameName="), Record.GameName);
        Parse(Value, TEXT("ClassName="), Record.ClassName);
        Parse(Value, TEXT("MapPrefix="), Record.MapPrefix);
        Parse(Value, TEXT("Acronym="), Record.Acronym);
        Parse(Value, TEXT("MapListType="), Record.MapListType);
        Parse(Value, TEXT("Screenshot="), Record.ScreenShotName);
        Parse(Value, TEXT("DecoTextName="), Record.DecoTextName);
        Parse(Value, TEXT("DefaultGoalScore="), Record.DefaultGoalScore);
        Parse(Value, TEXT("MinGoalScore="), Record.MinGoalScore);
        Parse(Value, TEXT("DefaultTimeLimit="), Record.DefaultTimeLimit);
        Parse(Value, TEXT("DefaultRemainingRounds="), Record.DefaultRemainingRounds);
        Parse(Value, TEXT("bTeamGame="), Record.bTeamGame);
        Cache->Records.AddItem(Record);
    }

    // 0x0015eaca
    void ParseMap(UCacheMaps* Cache, const TCHAR* Key, const TCHAR* Value)
    {
        if (appStricmp(Key, TEXT("Map")) != 0)
            return;

        TCHAR Filename[0x200] = {};
        if (!Parse(Value, TEXT("Filename="), Filename, ARRAY_COUNT(Filename)))
            return;
        for (INT i = 0; i < Cache->Records.Num(); i++)
        {
            if (Cache->Records[i].Filename == Filename)
                return;
        }

        TCHAR LongName[0x200] = {};
        TCHAR Screenshot[0x200] = {};
        TCHAR Text[0x200] = {};
        TCHAR SupportedGames[0x200] = {};
        TCHAR Temp[0x200] = {};
        if (!Parse(Value, TEXT("LongName="), LongName, ARRAY_COUNT(LongName)))
            appStrcpy(LongName, Filename);
        Parse(Value, TEXT("Screenshot="), Screenshot, ARRAY_COUNT(Screenshot));
        if (!Parse(Value, TEXT("Text="), Text, ARRAY_COUNT(Text)))
            appStrcpy(Text, TEXT("XMaps.Default"));

        const INT IdealMin = Parse(Value, TEXT("IdealPlayerCountMin="), Temp, ARRAY_COUNT(Temp)) ? appAtoi(Temp) : 0;
        const INT IdealMax = Parse(Value, TEXT("IdealPlayerCountMax="), Temp, ARRAY_COUNT(Temp)) ? appAtoi(Temp) : 0;
        const INT GoalScore = Parse(Value, TEXT("GoalScore="), Temp, ARRAY_COUNT(Temp)) ? appAtoi(Temp) : 5;
        const INT TimeLimit = Parse(Value, TEXT("TimeLimit="), Temp, ARRAY_COUNT(Temp)) ? appAtoi(Temp) : 20;
        const INT FragLimit = Parse(Value, TEXT("FragLimit="), Temp, ARRAY_COUNT(Temp)) ? appAtoi(Temp) : 0;
        if (Parse(Value, TEXT("SupportedGames="), Temp, ARRAY_COUNT(Temp)))
            appStrcpy(SupportedGames, Temp);
        const BYTE bSplitScreen = Parse(Value, TEXT("bSplitScreenOK="), Temp, ARRAY_COUNT(Temp)) ? static_cast<BYTE>(appAtoi(Temp)) : 0;
        const BYTE bNetwork = Parse(Value, TEXT("bNetworkOK="), Temp, ARRAY_COUNT(Temp)) ? static_cast<BYTE>(appAtoi(Temp)) : 0;

        FMapRecord Record;
        memset(static_cast<void*>(&Record), 0, sizeof(Record));
        Record.LongName = LongName;
        Record.ScreenShotName = Screenshot;
        Record.TextName = Text;
        Record.Filename = Filename;
        Record.IdealPlayerCountMin = IdealMin;
        Record.IdealPlayerCountMax = IdealMax;
        Record.GoalScore = GoalScore;
        Record.TimeLimit = TimeLimit;
        Record.FragLimit = FragLimit;
        Record.MapIndex = Cache->Records.Num();
        Record.SupportedGames = SupportedGames;
        Record.bSplitScreenOK = bSplitScreen;
        Record.bNetworkOK = bNetwork;
        Cache->Records.AddItem(Record);
    }

    // 0x0015ef73 (game types) and 0x0015f362 (maps). reads the Public section of ListFile
    // next to the executable and in every *.int path, in the current language.
    template<typename TCache>
    void LoadRecords(TCache* Cache, const TCHAR* ListFile, void (*ParseLine)(TCache*, const TCHAR*, const TCHAR*))
    {
        const DOUBLE Start = appSeconds();
        Cache->Records.Empty();

        TArray<FString> Files;
        const FString BasePath = FString(appBaseDir()) + ListFile;
        if (GFileManager->FileSize(*BasePath) > 0)
            Files.AddItem(BasePath);
        for (INT i = 0; i < GSys->Paths.Num(); i++)
        {
            const FString Path = FString(appBaseDir()) + GSys->Paths[i];
            if (Path.InStr(TEXT("*.int")) >= 0)
            {
                const FString File = Path.Left(Path.Len() - 5) + ListFile;
                if (GFileManager->FileSize(*File) > 0)
                    Files.AddUniqueItem(File);
            }
        }

        static TCHAR Buffer[0x8000];
        for (INT i = 0; i < Files.Num(); i++)
        {
            const FString Base = Files[i].Left(Files[i].Len() - 3);
            FString Name = Base + UObject::GetLanguage();
            UBOOL bFound = GConfig->GetSection(TEXT("Public"), Buffer, ARRAY_COUNT(Buffer), *Name);
            // both builds compare the language by case and swap the last three letters of the name they tried
            if (!bFound && appStrcmp(UObject::GetLanguage(), TEXT("int")) != 0)
            {
                Name = Name.Left(Name.Len() - 3) + TEXT("int");
                bFound = GConfig->GetSection(TEXT("Public"), Buffer, ARRAY_COUNT(Buffer), *Name);
            }
            if (!bFound)
                continue;

            for (TCHAR* Line = Buffer; *Line; )
            {
                TCHAR* Next = Line + appStrlen(Line) + 1;
                if (TCHAR* Equals = const_cast<TCHAR*>(appStrstr(Line, TEXT("="))))
                {
                    *Equals = 0;
                    TCHAR* Value = Equals + 1;
                    if (*Value == '(')
                    {
                        *Value = 0;
                        Value++;
                    }
                    if (*Value && Value[appStrlen(Value) - 1] == ')')
                        Value[appStrlen(Value) - 1] = 0;
                    ParseLine(Cache, Line, Value);
                }
                Line = Next;
            }
        }

        GLog->Logf(NAME_Log, TEXT("%s (%f seconds)"), Cache->GetName(), appSeconds() - Start);
    }

    // 0x0015fa7a
    UCacheGameTypes* CreateGameTypeCache()
    {
        UCacheGameTypes* Cache = CastChecked<UCacheGameTypes>(UObject::StaticConstructObject(UCacheGameTypes::StaticClass(), UObject::GetTransientPackage(), NAME_None, 0x4004));
        Cache->AddToRoot();
        // 0x0015f9f0
        LoadRecords<UCacheGameTypes>(Cache, TEXT("XGameList.int"), &ParseGameType);
        return Cache;
    }

    // 0x0015fb06
    UCacheMaps* CreateMapCache()
    {
        UCacheMaps* Cache = CastChecked<UCacheMaps>(UObject::StaticConstructObject(UCacheMaps::StaticClass(), UObject::GetTransientPackage(), NAME_None, 0x4004));
        Cache->AddToRoot();
        // 0x0015fa35
        LoadRecords<UCacheMaps>(Cache, TEXT("XMapList.int"), &ParseMap);
        return Cache;
    }

    void EnsureGameTypeCache()
    {
        if (!GGameTypeCache)
        {
            GGameTypeCache = CreateGameTypeCache();
        }
    }

    void EnsureMapCache()
    {
        if (!GMapCache)
        {
            GMapCache = CreateMapCache();
            // 0x0015feb3
            if (GMapCache->Records.Num())
                Sort(&GMapCache->Records[0], GMapCache->Records.Num(), [](const FMapRecord& A, const FMapRecord& B) { return appStricmp(*A.LongName, *B.LongName); });
        }
    }
}

// 0x0015d91c
void UxUtil::execGetDamagedContentCount(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<INT*>(Result) = DamagedContentNames.Num();
}

// 0x0015e2af
void UxUtil::execGetDamagedContentName(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Index);
    P_FINISH;

    FString Name;
    if (Index >= 0 && Index < DamagedContentNames.Num())
        Name = DamagedContentNames[Index];
    *static_cast<FString*>(Result) = Name;
}

// 0x0015e0a8
void UxUtil::execClearDamagedContent(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    DamagedContentNames.Empty();
}

// 0x0015fbdf
void UxUtil::execGetGameTypeList(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT_REF(TArray<FGameTypeRecord>, List);
    P_FINISH;

    EnsureGameTypeCache();
    for (INT i = 0; i < GGameTypeCache->Records.Num(); i++)
        GLog->Logf(TEXT("Found gametype: %s"), *GGameTypeCache->Records[i].GameName);
    *List = GGameTypeCache->Records;
}

// 0x0015fd2c
void UxUtil::execGetGameTypeRecord(FFrame& Stack, RESULT_DECL)
{
    GPropAddr = nullptr;
    Stack.Step(Stack.Object, nullptr);
    GPropObject->NetDirty(GProperty);
    FGameTypeRecord* Record = reinterpret_cast<FGameTypeRecord*>(GPropAddr);
    P_GET_STR(ClassName);
    P_GET_UBOOL_OPTX(bLoadScreenshot, 1);
    P_FINISH;

    EnsureGameTypeCache();
    // the xbox clears the record without freeing its strings.
    memset(static_cast<void*>(Record), 0, sizeof(FGameTypeRecord));
    for (INT i = 0; i < GGameTypeCache->Records.Num(); i++)
    {
        if (GGameTypeCache->Records[i].ClassName == ClassName)
        {
            *Record = GGameTypeCache->Records[i];
            break;
        }
    }
}

// 0x00160020
void UxUtil::execGetMapList(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT_REF(TArray<FMapRecord>, List);
    P_GET_STR_OPTX(MapPrefix, TEXT(""));
    P_GET_UBOOL_OPTX(bSplitScreen, 0);
    P_GET_INT_OPTX(MapIndex, -1);
    P_FINISH;

    EnsureMapCache();
    List->Empty();
    for (INT i = 0; i < GMapCache->Records.Num(); i++)
    {
        const FMapRecord& Record = GMapCache->Records[i];
        if (MapIndex >= 0 && Record.MapIndex != MapIndex)
            continue;
        if (MapPrefix.Len())
        {
            TArray<FString> Games;
            FString Remaining = Record.SupportedGames;
            for (INT Comma = Remaining.InStr(TEXT(",")); Remaining.Len(); Comma = Remaining.InStr(TEXT(",")))
            {
                Games.AddItem(Comma >= 0 ? Remaining.Left(Comma) : Remaining);
                Remaining = Comma >= 0 ? Remaining.Mid(Comma + 1) : FString();
            }
            const INT NumGames = Games.Num();
            INT Game = 0;
            for (; Game < NumGames; Game++)
            {
                if (Games[Game] == MapPrefix)
                    break;
            }
            if (Game >= NumGames)
                continue;
        }
        if (bSplitScreen ? Record.bSplitScreenOK : Record.bNetworkOK)
            List->AddItem(Record);
    }
}

// 0x001602b2
void UxUtil::execGetMapRecord(FFrame& Stack, RESULT_DECL)
{
    GPropAddr = nullptr;
    Stack.Step(Stack.Object, nullptr);
    GPropObject->NetDirty(GProperty);
    FMapRecord* Record = reinterpret_cast<FMapRecord*>(GPropAddr);
    P_GET_STR(Filename);
    P_GET_UBOOL_OPTX(bLoadScreenshot, 1);
    P_FINISH;

    EnsureMapCache();
    // the xbox clears the record without freeing its strings.
    memset(static_cast<void*>(Record), 0, sizeof(FMapRecord));
    for (INT i = 0; i < GMapCache->Records.Num(); i++)
    {
        if (GMapCache->Records[i].Filename == Filename)
        {
            *Record = GMapCache->Records[i];
            break;
        }
    }
}

// 0x0015e9be. does nothing on the xbox but read its out parameter.
void UxUtil::execGetPlayerList(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT_REF(TArray<FPlayerRecord>, List);
    P_FINISH;
}

// 0x0015ea44. empty on the xbox as well.
void UxUtil::execGetMutatorList(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT_REF(TArray<FMutatorRecord>, List);
    P_FINISH;
}

// 0x0015d978
void UxUtil::execFindPlayerRecord(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Name);
    P_FINISH;
}

// 0x0015d875. the xbox reads two 4-byte params and does nothing; 8 bytes each in case one is an object.
void UxUtil::execCheckLoadLimits(FFrame& Stack, RESULT_DECL)
{
    QWORD First = 0;
    Stack.Step(Stack.Object, &First);
    QWORD Second = 0;
    Stack.Step(Stack.Object, &Second);
    P_FINISH;
}

// 0x0015d8d7 is the same empty body for these three natives.
void UxUtil::execGetPlayerRecord(FFrame& Stack, RESULT_DECL)
{
    QWORD Param = 0;
    Stack.Step(Stack.Object, &Param);
    P_FINISH;
}

void UxUtil::execGetRandPlayerRecord(FFrame& Stack, RESULT_DECL)
{
    QWORD Param = 0;
    Stack.Step(Stack.Object, &Param);
    P_FINISH;
}

void UxUtil::execLoadPlayerRecordResources(FFrame& Stack, RESULT_DECL)
{
    QWORD Param = 0;
    Stack.Step(Stack.Object, &Param);
    P_FINISH;
}
