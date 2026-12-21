#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

#include "Core.h"
#include "Karma.h"
#include "UnMath.h"
#include "CTMarkersClasses.h"
#include "IpDrvClasses.h"
#include "XGameClasses.h"
#include "XInterfaceLiveClasses.h"
#include "FConfigCacheIni.h"
#include "PCSort.h"
#include "PortSave.h"
#include "PortVideo.h"

namespace
{
    INT Failures = 0;
    UBOOL HaveGame = 0;

    // a file below the folder AIWHA_GAME_DIR names, the one that holds System. tests that need the game skip without it.
    FString GamePath(const TCHAR* Name)
    {
        const char* Dir = getenv("AIWHA_GAME_DIR");
        return FString(Dir ? Dir : "game") + Name;
    }

    void Check(bool Condition, const char* What)
    {
        if (!Condition)
        {
            printf("FAIL: %s\n", What);
            Failures++;
        }
    }

    // in-memory archive for round trip tests
    class FTestArchive : public FArchive
    {
    public:
        std::vector<BYTE> Bytes;
        size_t Pos = 0;

        void StartSaving() { ArIsSaving = true; ArIsLoading = false; }
        void StartLoading() { ArIsSaving = false; ArIsLoading = true; Pos = 0; }

        void Serialize(void* V, INT Length) override
        {
            if (ArIsSaving)
            {
                Bytes.insert(Bytes.end(), static_cast<BYTE*>(V), static_cast<BYTE*>(V) + Length);
            }
            else
            {
                memcpy(V, &Bytes[Pos], Length);
                Pos += Length;
            }
        }
    };

    void TestCompactIndex()
    {
        const INT Values[] = { 0, 1, -1, 63, 64, -64, 127, 128, 8191, 8192, 1048575, 1048576, 0x7FFFFFFF, -0x7FFFFFFF };
        const size_t Sizes[] = { 1, 1, 1, 1, 2, 2, 2, 2, 2, 3, 3, 4, 5, 5 };
        for (size_t i = 0; i < ARRAY_COUNT(Values); i++)
        {
            FTestArchive Ar;
            Ar.StartSaving();
            INT Value = Values[i];
            Ar << AR_INDEX(Value);
            Check(Ar.Bytes.size() == Sizes[i], "compact index encoded size");

            Ar.StartLoading();
            INT Loaded = 0;
            Ar << AR_INDEX(Loaded);
            Check(Loaded == Values[i], "compact index round trip");
        }
    }

    void TestNameEntry()
    {
        FNameEntry Saved = {};
        appStrcpy(Saved.Name, TEXT("CloneCommando"));
        Saved.Flags = 0x1234;

        FTestArchive Ar;
        Ar.StartSaving();
        Ar << Saved;

        FNameEntry Loaded = {};
        Ar.StartLoading();
        Ar << Loaded;
        Check(appStrcmp(Loaded.Name, Saved.Name) == 0 && Loaded.Flags == Saved.Flags, "name entry round trip");
    }

    void TestNames()
    {
        const FName Found(TEXT("objectproperty"), FNAME_Find);
        Check(Found == NAME_ObjectProperty, "find hardcoded name ignoring case");
        Check(appStrcmp(*Found, TEXT("ObjectProperty")) == 0, "hardcoded spelling kept");
        Check(FName(TEXT("NotARealName"), FNAME_Find) == NAME_None, "find missing name");
        Check(FName(TEXT("None")) == NAME_None, "None is null");

        const FName Added(TEXT("SquadMember"));
        Check(Added != NAME_None && FName(TEXT("squadmember"), FNAME_Find) == Added, "added name is found");
    }

    // native classes register only once per process, so appInit boots the object system in main and TestExit closes it
    void TestRegistration()
    {

        UObject* ObjectClass = UObject::StaticFindObject(UClass::StaticClass(), ANY_PACKAGE, TEXT("Object"));
        Check(ObjectClass == UObject::StaticClass(), "find Core.Object by name");
        Check(UObject::StaticFindObject(nullptr, nullptr, TEXT("Core.IntProperty")) == UIntProperty::StaticClass(), "find by dotted path");
        Check(appStrcmp(UIntProperty::StaticClass()->GetPathName(), TEXT("Core.IntProperty")) == 0, "class path name");
        Check(UBoolProperty::StaticClass()->IsChildOf(UProperty::StaticClass()), "class hierarchy");
        Check(UBitArray2D::StaticClass()->IsChildOf(UBitArray::StaticClass()), "bit array classes registered");
        Check((UState::StaticClass()->ClassFlags & CLASS_IsAUState) != 0, "cast flags survive registration");
        Check((UFunction::StaticClass()->ClassFlags & CLASS_Abstract) == 0, "abstract flag not inherited");
        Check(UClass::StaticClass()->GetDefaultObject() != nullptr, "class defaults created");
    }

    // needs the game files; skipped when game/System/Core.u is missing
    void TestLinkerTables()
    {
        const FString Path = GamePath(TEXT("/System/Core.u"));
        const TCHAR* Filename = *Path;
        if (GFileManager->FileSize(Filename) < 0)
        {
            printf("skipped linker tables: no %s\n", Filename);
            return;
        }

        GIsClient = GIsServer = 1;

        UObject* Package = UObject::CreatePackage(nullptr, TEXT("Core"));
        ULinkerLoad* Linker = new ULinkerLoad(Package, Filename, 0);
        Check(Linker->Success == 1, "linker opened Core.u");
        Check(Linker->Summary.FileVersion == 0x0001009F, "Core.u is version 159, licensee 1");
        Check(Linker->NameMap.Num() == 408, "Core.u name count");
        Check(Linker->ImportMap.Num() == 17, "Core.u import count");
        Check(Linker->ExportMap.Num() == 809, "Core.u export count");
        Check(Linker->Summary.Generations.Num() == 1, "Core.u generation count");
        Check(FName(TEXT("Object"), FNAME_Find) != NAME_None, "Core.u names added");

        INT Found = INDEX_NONE;
        for (INT i = 0; i < Linker->ExportMap.Num(); i++)
        {
            if (Linker->ExportMap[i].ObjectName == FName(TEXT("Object"), FNAME_Find) && Linker->GetExportClassName(i) == NAME_Class)
                Found = i;
        }
        Check(Found != INDEX_NONE, "Core.u exports class Object");
        if (Found != INDEX_NONE)
            Check(Linker->ExportMap[Found].SerialSize > 0, "class Object has data");

        Check(GetPackageLinker(Package, nullptr, 0, nullptr, nullptr) == Linker, "package linker found by package");
        Check(Linker->ImportMap[0].ClassName == NAME_Package && Linker->IndexToObject(-1) == Package, "first import is the Core package");

        // every import of Core.u resolves inside Core
        Linker->Verify();
        INT Resolved = 0;
        for (INT i = 0; i < Linker->ImportMap.Num(); i++)
        {
            const FObjectImport& Import = Linker->ImportMap[i];
            if (Import.XObject || (Import.SourceLinker == Linker && Import.SourceIndex != INDEX_NONE))
                Resolved++;
            else
                printf("unresolved import: %s\n", *Linker->GetImportFullName(i));
        }
        Check(Resolved == Linker->ImportMap.Num(), "Core.u imports resolve");
        Check(Linker->Create(UClass::StaticClass(), FName(NAME_Object), Package, LOAD_Verify, 0) == reinterpret_cast<UObject*>(-1),
            "Create finds class Object without creating it");
    }

    // needs the game files; runs after TestLinkerTables, which opens Core.u
    void TestLoadCore()
    {
        UObject* Package = UObject::StaticFindObject(UPackage::StaticClass(), nullptr, TEXT("Core"));
        ULinkerLoad* Linker = Package ? GetPackageLinker(Package, nullptr, 0, nullptr, nullptr) : nullptr;
        if (!Linker)
        {
            printf("skipped loading Core: no linker\n");
            return;
        }

        // every export of Core.u serializes to exactly its stored size, or Preload stops with an error.
        // exports outside the linker's context (the editor-only script text) are never created.
        UObject::BeginLoad();
        INT Loaded = 0;
        INT InContext = 0;
        for (INT i = 0; i < Linker->ExportMap.Num(); i++)
        {
            if (Linker->ExportMap[i].ObjectFlags & Linker->ContextFlags)
                InContext++;
            if (UObject* Object = Linker->CreateExport(i))
            {
                Linker->Preload(Object);
                Loaded++;
            }
        }
        UObject::EndLoad();
        Check(Loaded > 0 && Loaded == InContext, "every Core.u export in context loads");

        // native classes keep their C++ layout; script classes start after it
        UClass* ObjectClass = UObject::StaticClass();
        UClass* Commandlet = static_cast<UClass*>(UObject::StaticFindObject(UClass::StaticClass(), Package, TEXT("Commandlet")));
        Check(ObjectClass->GetPropertiesSize() == static_cast<INT>(sizeof(UObject)), "Object is the size of UObject");
        Check(USubsystem::StaticClass()->GetPropertiesSize() == static_cast<INT>(sizeof(USubsystem)), "Subsystem is the size of USubsystem");
        Check(Commandlet && Commandlet->PropertyLink && Commandlet->PropertyLink->Offset == static_cast<INT>(sizeof(UObject)),
            "Commandlet properties start after UObject");

        UFunction* Function = static_cast<UFunction*>(UObject::StaticFindObject(UFunction::StaticClass(), ObjectClass, TEXT("Log")));
        Check(Function && Function->NumParms > 0, "Object.Log has parameters");
        UBOOL HasCode = 0;
        for (TFieldIterator<UFunction> It(ObjectClass); It; ++It)
            HasCode |= It->Script.Num() > 0;
        Check(HasCode, "some Object function has script code");

        Check(UObject::LoadPackage(nullptr, TEXT("Core"), 0) == Package, "LoadPackage finds the Core package");

        // script structs with a C++ type take its size, so arrays of them step the same way
        UStruct* Box = static_cast<UStruct*>(UObject::StaticFindObject(UStruct::StaticClass(), ObjectClass, TEXT("Box")));
        UStruct* Scale = static_cast<UStruct*>(UObject::StaticFindObject(UStruct::StaticClass(), ObjectClass, TEXT("Scale")));
        Check(Box && Box->GetPropertiesSize() == static_cast<INT>(sizeof(FBox)), "Object.Box is the size of FBox");
        Check(Scale && Scale->GetPropertiesSize() == static_cast<INT>(sizeof(FScale)), "Object.Scale is the size of FScale");
    }

    // keeps what script logs and passes it on to the real log
    class FCaptureLog : public FOutputDevice
    {
    public:
        FOutputDevice* Next = nullptr;
        FString Text;

        void Serialize(const TCHAR* V, EName Event) override
        {
            Text += V;
            Text += TEXT("\n");
            Next->Serialize(V, Event);
        }
    };

    // runs real bytecode: HelloWorldCommandlet.Main from Core.u, through ProcessEvent
    void TestRunScript()
    {
        UClass* HelloClass = static_cast<UClass*>(UObject::StaticFindObject(UClass::StaticClass(), ANY_PACKAGE, TEXT("HelloWorldCommandlet")));
        if (!HelloClass)
        {
            printf("skipped running script: Core.u not loaded\n");
            return;
        }
        UObject* Hello = UObject::StaticConstructObject(HelloClass);
        UFunction* Main = Hello->FindFunction(FName(TEXT("Main"), FNAME_Add));
        if (!Main)
        {
            // the class itself is native, so it exists without its package
            printf("skipped running script: no HelloWorldCommandlet.Main\n");
            return;
        }
        Check(Main->Script.Num() > 0 && !(Main->FunctionFlags & FUNC_Native), "HelloWorldCommandlet.Main is script");

        // parameters: string Parms, then the int return value
        std::vector<QWORD> ParmsMemory(Main->ParmsSize / sizeof(QWORD) + 1);
        BYTE* Parms = reinterpret_cast<BYTE*>(ParmsMemory.data());
        UProperty* ParmsProp = Main->PropertyLink;
        new (Parms + ParmsProp->Offset) FString(TEXT("-test"));
        *reinterpret_cast<INT*>(Parms + Main->ReturnValueOffset) = 123;

        FCaptureLog Capture;
        Capture.Next = GLog;
        GLog = &Capture;
        Hello->ProcessEvent(Main, Parms);
        GLog = Capture.Next;

        Check(appStrstr(*Capture.Text, TEXT("Hello, world!")) != nullptr, "script logs hello world");
        Check(appStrstr(*Capture.Text, TEXT("Command line parameters=-test")) != nullptr, "script concatenates the parameter");
        Check(appStrstr(*Capture.Text, TEXT("intparm")) == nullptr, "script skips the zero intparm branch");
        Check(*reinterpret_cast<INT*>(Parms + Main->ReturnValueOffset) == 0, "Main returns 0");
        reinterpret_cast<FString*>(Parms + ParmsProp->Offset)->~FString();
    }

    // needs the game files; skipped when game/System/System.ini is missing
    void TestConfig()
    {
        const FString SystemPath = GamePath(TEXT("/System/System.ini")), UserPath = GamePath(TEXT("/System/User.ini"));
        const TCHAR* SystemIni = *SystemPath;
        const TCHAR* UserIni = *UserPath;
        if (GFileManager->FileSize(SystemIni) < 0)
        {
            printf("skipped config: no %s\n", SystemIni);
            return;
        }

        FConfigCache* Config = CreateConfigCacheIni();
        Config->Init(SystemIni, UserIni, 1);

        FString Language;
        Check(Config->GetString(TEXT("Engine.Engine"), TEXT("Language"), Language, TEXT("System")) && Language == TEXT("int"),
            "System.ini language is int");
        Check(!appStricmp(Config->GetStr(TEXT("Core.System"), TEXT("CacheExt")), TEXT(".uxx")), "null filename means System.ini");

        // Paths+= lines add entries; MultiFind returns them newest first
        FConfigSection* Sec = Config->GetSectionPrivate(TEXT("Core.System"), 0, 1, TEXT("System"));
        TArray<FConfigValue> Paths;
        if (Sec)
            Sec->MultiFind(FName(TEXT("Paths"), FNAME_Add), Paths);
        Check(Paths.Num() >= 10, "System.ini has the package paths");
        Check(Paths.Num() && !appStricmp(*Paths.Last(), TEXT("*.u")), "first path is System");

        Config->SetInt(TEXT("AiwhaTest"), TEXT("Value"), 42, TEXT("System"));
        INT Value = 0;
        Check(Config->GetInt(TEXT("AiwhaTest"), TEXT("Value"), Value, TEXT("System")) && Value == 42, "set and get an int");
        UBOOL Missing = 1;
        Check(!Config->GetBool(TEXT("AiwhaTest"), TEXT("Nope"), Missing, TEXT("System")) && Missing, "missing key leaves the value");

        // nothing is written: the system ini directory is still <INVALID>
        Config->Flush(1, nullptr, nullptr);
        delete Config;
    }

    // a new empty folder, as a full path in the host's own spelling: C:\...\Temp\... on windows
    std::string MakeTestFolder()
    {
        const std::filesystem::path Dir = std::filesystem::temp_directory_path() / ("aiwha test " + std::to_string(std::random_device()()));
        std::filesystem::create_directories(Dir);
        return Dir.string();
    }

    // the file manager on full paths, which joining turns into backslashes
    void TestFullPaths()
    {
        const std::string Dir = MakeTestFolder();
        const FString Root(Dir.c_str());
        const FString Saves = Root * TEXT("Save") * TEXT("Profile_One");
        Check(Saves.InStr(TEXT("/")) < 0, "a joined path has backslashes only");
        Check(GFileManager->MakeDirectory(*Saves, 1) && std::filesystem::is_directory(std::filesystem::path(Dir) / "Save" / "Profile_One"),
            "folders made at a full path");
        const FString File = Saves * TEXT("User.ini");
        Check(appSaveStringToFile(FString(TEXT("12345")), *File) && GFileManager->FileSize(*File) == 5, "file written at a full path");
        Check(std::filesystem::file_size(std::filesystem::path(Dir) / "Save" / "Profile_One" / "User.ini") == 5, "and it is where the host looks");

        // the same file by slashes and in another case
        const std::string Slashes = (std::filesystem::path(Dir) / "Save/Profile_One/User.ini").generic_string();
        Check(GFileManager->FileSize(Slashes.c_str()) == 5, "a full path with slashes");
        Check(GFileManager->FileSize(*(Root * TEXT("save") * TEXT("profile_one") * TEXT("USER.INI"))) == 5, "a full path in another case");

        const TArray<FString> Found = GFileManager->FindFiles(*(Root * TEXT("Save") * TEXT("Profile_*")), 0, 1);
        Check(Found.Num() == 1 && Found[0] == TEXT("Profile_One"), "folders found at a full path");

#if !defined(__APPLE__)
        // a name as a player types it, in windows-1252, is one the host takes, and it is found again as it was typed
        const FString Typed(TEXT("Zo\xe9 \xfc\x80"));
        const FString TypedFile = Root * TEXT("Save") * *Typed * TEXT("User.ini");
        Check(GFileManager->MakeDirectory(*(Root * TEXT("Save") * *Typed), 1) && appSaveStringToFile(FString(TEXT("123")), *TypedFile), "a folder with an accented name");
        Check(GFileManager->FileSize(*TypedFile) == 3, "a file in it");
        const TArray<FString> Accented = GFileManager->FindFiles(*(Root * TEXT("Save") * TEXT("Zo*")), 0, 1);
        Check(Accented.Num() == 1 && Accented[0] == Typed, "an accented name found as it was typed");
#if !defined(_WIN32)
        // on disk the name is utf-8, as the windows build writes it
        Check(std::filesystem::exists(std::filesystem::path(Dir) / "Save" / "Zo\xc3\xa9 \xc3\xbc\xe2\x82\xac" / "User.ini"), "an accented name is utf-8 on disk");
        // a folder made when the typed bytes were the name is still found under them
        const std::filesystem::path OldFolder = std::filesystem::path(Dir) / "Save" / "Old\xe9";
        std::filesystem::create_directories(OldFolder);
        if (FILE* Old = fopen((OldFolder / "User.ini").c_str(), "wb"))
        {
            fputs("1234", Old);
            fclose(Old);
        }
        const FString OldName(TEXT("Old\xe9"));
        Check(GFileManager->FileSize(*(Root * TEXT("Save") * *OldName * TEXT("User.ini"))) == 4, "a file in a folder of the old bytes");
        const TArray<FString> OldFound = GFileManager->FindFiles(*(Root * TEXT("Save") * TEXT("Old*")), 0, 1);
        Check(OldFound.Num() == 1 && OldFound[0] == OldName, "a folder of the old bytes found as it was typed");
        Check(appSaveStringToFile(FString(TEXT("12")), *(Root * TEXT("Save") * *OldName * TEXT("Other.ini"))) && std::filesystem::exists(OldFolder / "Other.ini"),
            "a new file goes into the old folder");
#endif
#endif

        // the working directory takes a full path, and ../Save is beside it
        const FString Old = GFileManager->GetDefaultDirectory();
        GFileManager->MakeDirectory(*(Root * TEXT("System")), 0);
        Check(GFileManager->SetDefaultDirectory(*(Root * TEXT("System"))) && GFileManager->FileSize(TEXT("../Save/Profile_One/User.ini")) == 5,
            "saves found beside the working directory");
        Check(GFileManager->FileSize(*(Root + TEXT("\\System\\..\\Save\\Profile_One\\User.ini"))) == 5, "a full path through a parent folder");
        Check(GFileManager->SetDefaultDirectory(*Old), "working directory put back");

        Check(GFileManager->Delete(*File, 1, 0) && GFileManager->DeleteDirectory(*Saves) && !std::filesystem::exists(std::filesystem::path(Dir) / "Save" / "Profile_One"),
            "deleted at a full path");
        std::filesystem::remove_all(Dir);
    }

    // the launcher protects the game's folders: nothing in them is written, moved or deleted, and the saves are
    void TestProtectedFolders()
    {
        namespace fs = std::filesystem;
        const std::string Dir = MakeTestFolder();
        const FString Root(Dir.c_str());
        const FString Game = Root * TEXT("Game");
        const FString System = Game * TEXT("System");
        const FString Saves = Game * TEXT("Save");
        const FString Other = Root * TEXT("User");
        GFileManager->MakeDirectory(*System, 1);
        GFileManager->MakeDirectory(*Saves, 1);
        GFileManager->MakeDirectory(*Other, 1);
        const FString Original = System * TEXT("Core.u");
        appSaveStringToFile(FString(TEXT("original")), *Original);
        const FString Old = GFileManager->GetDefaultDirectory();
        GFileManager->SetDefaultDirectory(*System);

        appPortProtectFolder(*Game);
        appPortWritableFolder(*Saves);
        const auto Unchanged = [&] { FString Text; return appLoadFileToString(Text, *Original) && Text == TEXT("original"); };
        Check(!appSaveStringToFile(FString(TEXT("changed")), *Original) && Unchanged(), "a protected file is not written over");
        Check(!appSaveStringToFile(FString(TEXT("changed")), TEXT("core.U")) && Unchanged(), "nor by a path from the working directory in another case");
        Check(!appUpdateFileModTime(*Original) && Unchanged(), "nor appended to");
        Check(!appSaveStringToFile(FString(TEXT("new")), TEXT("New.ini")) && GFileManager->FileSize(*(System * TEXT("New.ini"))) < 0,
            "no new file in a protected folder");
        Check(!GFileManager->Delete(*Original, 1, 1) && Unchanged(), "a protected file is not deleted");
        Check(!GFileManager->Move(*(Other * TEXT("Core.u")), *Original, 1, 0, 0) && Unchanged(), "nor moved away");
        Check(!GFileManager->MakeDirectory(TEXT("../Cache"), 0) && !fs::exists(fs::path(Dir) / "Game" / "Cache"), "no new folder in a protected folder");
        Check(GFileManager->MakeDirectory(*System, 0), "a folder that is there needs no making");
        Check(!GFileManager->DeleteDirectory(*(Game * TEXT("Empty"))) && GFileManager->Delete(*(System * TEXT("Missing.ini")), 0, 0),
            "deleting what is not there is as before");

        // the writable folder inside it, also reached through System
        const FString Save = Saves * TEXT("Profile_One") * TEXT("User.ini");
        Check(GFileManager->MakeDirectory(TEXT("../Save/Profile_One"), 1), "a folder is made in the save folder inside it");
        Check(appSaveStringToFile(FString(TEXT("12345")), *Save) && GFileManager->FileSize(*Save) == 5, "and a file written there");
        Check(appSaveStringToFile(FString(TEXT("1234567")), TEXT("..\\Save\\Profile_One\\Other.ini")) && GFileManager->FileSize(TEXT("..\\Save\\Profile_One\\Other.ini")) == 7
            && GFileManager->Delete(TEXT("..\\Save\\Profile_One\\Other.ini"), 1, 0), "also by a path through the working directory");
        Check(!appSaveStringToFile(FString(TEXT("changed")), *(Saves * TEXT("..") * TEXT("System") * TEXT("Core.u"))) && Unchanged(),
            "a path out of the save folder is still protected");
        Check(!GFileManager->Move(*Original, *Save, 1, 0, 0) && Unchanged(), "a save is not moved over a protected file");
        Check(GFileManager->Delete(*Save, 1, 0) && GFileManager->DeleteDirectory(*(Saves * TEXT("Profile_One"))), "and deleted from");
        // outside the protected folder everything is as before
        Check(appSaveStringToFile(FString(TEXT("12345")), *(Other * TEXT("Aiwha.ini"))) && GFileManager->FileSize(*(Other * TEXT("Aiwha.ini"))) == 5,
            "a folder outside it is written");

        // a link is followed: one out of the save folder into the game, and one into the game from outside
        std::error_code Error;
        fs::create_directory_symlink(fs::path(Dir) / "Game" / "System", fs::path(Dir) / "Game" / "Save" / "Link", Error);
        if (!Error)
        {
            Check(!appSaveStringToFile(FString(TEXT("changed")), *(Saves * TEXT("Link") * TEXT("Core.u"))) && Unchanged(),
                "a link out of the save folder is still protected");
            fs::create_directory_symlink(fs::path(Dir) / "Game" / "System", fs::path(Dir) / "User" / "Link", Error);
            Check(Error || (!appSaveStringToFile(FString(TEXT("changed")), *(Other * TEXT("Link") * TEXT("Core.u"))) && Unchanged()),
                "a link into the protected folder is protected");
        }

        appPortUnprotectFolders();
        Check(appSaveStringToFile(FString(TEXT("changed")), *Original) && !Unchanged(), "unprotected, the file is written");
        GFileManager->SetDefaultDirectory(*Old);
        fs::remove_all(Dir);
    }

    // the pc client's save containers: a save named X is the folder X with X.cts in it, in the save folder
    void TestSaveContainers()
    {
        namespace fs = std::filesystem;
        const std::string Dir = MakeTestFolder();
        const FString Root = FString(Dir.c_str()) * TEXT("Save");

        FString Container;
        Check(PortCreateSaveContainer(Root, TEXT("delta_AutoSave"), Container) && Container == TEXT("delta_AutoSave")
            && fs::is_directory(fs::path(Dir) / "Save" / "delta_AutoSave"), "a save's container is a folder with its name, made with the save folder");
        const FString Save = Root * *Container * TEXT("delta_AutoSave.cts");
        Check(appSaveStringToFile(FString(TEXT("save")), *Save) && GFileManager->FileSize(*Save) == 4
            && fs::file_size(fs::path(Dir) / "Save" / "delta_AutoSave" / "delta_AutoSave.cts") == 4, "the save is the .cts with the same name inside it");
        Check(PortCreateSaveContainer(Root, TEXT("delta_AutoSave"), Container) && GFileManager->FileSize(*Save) == 4, "making a container again keeps the save");
        Check(PortCreateSaveContainer(Root, TEXT("delta_Geonosis_0"), Container) && PortCreateSaveContainer(Root, TEXT("omega_QuickSave"), Container)
            && PortCreateSaveContainer(Root, TEXT("Profile_delta"), Container), "more containers");
        appSaveStringToFile(FString(TEXT("[DefaultPlayer]\r\nName=delta\r\n")), *(Root * TEXT("Profile_delta") * TEXT("User.ini")));

        Container = TEXT("");
        Check(PortGetSaveContainer(Root, TEXT("delta_Geonosis_0"), Container) && Container == TEXT("delta_Geonosis_0"), "a container is found by the save's name");
        Check(!PortGetSaveContainer(Root, TEXT("delta_Geonosis_1"), Container), "one that is not there is not");

        // the load menu lists a profile's saves by the prefix "<profile>_", the profile menu the profiles by "Profile_"
        TArray<FString> Saves, Containers;
        Check(PortGetSavesAndContainers(Root, TEXT("delta_"), Saves, Containers) && Saves.Num() == 2 && Containers.Num() == 2, "saves listed by a profile's prefix");
        UBOOL bAuto = 0, bManual = 0, bSame = 1;
        for (INT i = 0; i < Saves.Num(); i++)
        {
            bAuto |= Saves[i] == TEXT("delta_AutoSave");
            bManual |= Saves[i] == TEXT("delta_Geonosis_0");
            bSame &= Saves[i] == Containers[i];
        }
        Check(bAuto && bManual && bSame, "each listed with its container, and no other profile's");
        Saves.Empty();
        Containers.Empty();
        Check(PortGetSavesAndContainers(Root, TEXT("Profile_"), Saves, Containers) && Saves.Num() == 1 && Saves[0] == TEXT("Profile_delta"), "profiles listed by their prefix");
        Saves.Empty();
        Containers.Empty();
        Check(PortGetSavesAndContainers(Root, TEXT("sev_"), Saves, Containers) && !Saves.Num(), "a profile without saves lists none");

        Check(PortDeleteSaveAndContainer(Root, TEXT("delta_AutoSave")) && !fs::exists(fs::path(Dir) / "Save" / "delta_AutoSave"), "deleting a save removes its file and folder");
        Check(PortDeleteSaveAndContainer(Root, TEXT("Profile_delta")) && !fs::exists(fs::path(Dir) / "Save" / "Profile_delta"), "and a profile's its User.ini and folder");
        Check(fs::is_directory(fs::path(Dir) / "Save" / "delta_Geonosis_0") && fs::is_directory(fs::path(Dir) / "Save" / "omega_QuickSave"), "the others stay");

        // a name that would leave the save folder is refused
        GFileManager->MakeDirectory(*(FString(Dir.c_str()) * TEXT("Other")), 0);
        Check(!PortCreateSaveContainer(Root, TEXT("..\\Escaped"), Container) && !PortCreateSaveContainer(Root, TEXT("../Escaped"), Container)
            && !PortCreateSaveContainer(Root, TEXT(""), Container) && !fs::exists(fs::path(Dir) / "Escaped"), "a name with a path in it makes no container");
        Check(!PortDeleteSaveAndContainer(Root, TEXT("..\\Other")) && !PortDeleteSaveAndContainer(Root, TEXT("..")) && fs::is_directory(fs::path(Dir) / "Other"),
            "and deletes none");
        fs::remove_all(Dir);
    }

    // a package written by SavePackage, as a save game is: its summary, tables and size
    void TestSavePackage()
    {
        namespace fs = std::filesystem;
        const FGuid One = appCreateGuid(), Two = appCreateGuid();
        Check(One != Two && (One.A | One.B | One.C | One.D) != 0, "new identifiers differ");

        const std::string Dir = MakeTestFolder();
        const FString Root(Dir.c_str());
        UObject* Package = UObject::CreatePackage(nullptr, TEXT("AiwhaSaveTest"));
        UTextBuffer* Note = static_cast<UTextBuffer*>(UObject::StaticConstructObject(UTextBuffer::StaticClass(), Package, FName(TEXT("Note")), RF_Public | RF_Standalone));
        Note->Text = TEXT("delta squad");

        const auto ReadSummary = [](const FString& Path, FPackageFileSummary& Summary)
        {
            FArchive* Reader = GFileManager->CreateFileReader(*Path);
            if (!Reader)
                return false;
            *Reader << Summary;
            delete Reader;
            return true;
        };
        const FString First = Root * TEXT("First.cts"), Second = Root * TEXT("Second.cts"), Padded = Root * TEXT("Padded.cts");
        Check(UObject::SavePackage(Package, Note, 0, *First, GWarn, nullptr, 0, 0) && UObject::SavePackage(Package, Note, 0, *Second, GWarn, nullptr, 0, 0),
            "a package is saved");
        FPackageFileSummary A, B;
        if (ReadSummary(First, A) && ReadSummary(Second, B))
        {
            Check(static_cast<DWORD>(A.Tag) == PACKAGE_FILE_TAG && A.FileVersion == 0x0001009F, "a saved package is version 159, licensee 1, as the pc's");
            Check(A.ExportCount == 1 && A.ImportCount >= 2 && A.NameCount >= 4, "with its export, imports and names counted");
            Check((A.Guid.A | A.Guid.B | A.Guid.C | A.Guid.D) != 0 && A.Guid != B.Guid, "each save of a package gets a new identifier");
            Check(A.Generations.Num() == 1 && A.Generations[0].ExportCount == 1 && A.Generations[0].NameCount == A.NameCount, "and one generation");
        }
        else
            Check(false, "the saved packages are read");
        const INT Size = GFileManager->FileSize(*First);
        Check(Size > 0 && Size == GFileManager->FileSize(*Second), "the pc pads no save: the file ends with its last object");
        // the xbox padded its saves to a fixed size; the argument is still honoured
        Check(UObject::SavePackage(Package, Note, 0, *Padded, GWarn, nullptr, 0, Size + 1000) && GFileManager->FileSize(*Padded) == Size + 1000,
            "a minimum size pads the file");
        // a file that cannot be made, here inside another file, is a warning and no error for the game to end on
        const FString Unwritable = First * TEXT("Save.cts");
        Check(!UObject::SavePackage(Package, Note, 0, *Unwritable, GWarn, nullptr, 0, 0) && GFileManager->FileSize(*First) == Size,
            "a save that fails returns 0");

        // the tables, read back through a loader on another package. names load for a client and server only.
        GIsClient = GIsServer = 1;
        UObject* Other = UObject::CreatePackage(nullptr, TEXT("AiwhaSaveTestLoaded"));
        ULinkerLoad* Linker = new ULinkerLoad(Other, *First, 0);
        Check(Linker->Success == 1 && Linker->ExportMap.Num() == 1 && Linker->ExportMap[0].ObjectName == FName(TEXT("Note"), FNAME_Find)
            && Linker->GetExportClassName(0) == FName(TEXT("TextBuffer"), FNAME_Find), "the saved object is the file's export");
        UBOOL bCore = 0;
        for (INT i = 0; i < Linker->ImportMap.Num(); i++)
            bCore |= Linker->ImportMap[i].ClassName == NAME_Package && Linker->ImportMap[i].ObjectName == FName(TEXT("Core"), FNAME_Find);
        Check(bCore, "and the package of its class an import");
        // with the game's Core.u the import resolves and the object loads with what was saved
        if (HaveGame && Linker->Success)
        {
            UObject::BeginLoad();
            UTextBuffer* Loaded = static_cast<UTextBuffer*>(Linker->Create(UTextBuffer::StaticClass(), FName(TEXT("Note"), FNAME_Find), Other, 0, 0));
            UObject::EndLoad();
            Check(Loaded && Loaded != Note && Loaded->Text == TEXT("delta squad"), "the saved object loads back with its data");
        }
        UObject::ResetLoaders(Other, 0, 1);
        fs::remove_all(Dir);
    }

    // what a saved ini file holds: unchanged values are commented out, except in the section named
    void TestConfigWrite()
    {
        const std::string Dir = MakeTestFolder();
        const FString OldDir = GSystemIniDir;
        GSystemIniDir = FString(Dir.c_str());

        const auto Save = [](const TCHAR* Section)
        {
            FConfigFile File;
            for (const TCHAR* Name : { TEXT("Named"), TEXT("Other") })
            {
                File.Set(FString(Name), FConfigSection());
                File.SetString(File.Find(FString(Name)), TEXT("Kept"), TEXT("1"), 0);
                File.SetString(File.Find(FString(Name)), TEXT("Changed"), TEXT("1"), 0);
            }
            File.ClearDirty();
            for (const TCHAR* Name : { TEXT("Named"), TEXT("Other") })
                File.SetString(File.Find(FString(Name)), TEXT("Changed"), TEXT("2"), 0);
            FString Text;
            Check(File.Write(TEXT("Test.ini"), 1, Section) && appLoadFileToString(Text, *(GSystemIniDir * TEXT("Test.ini"))), "ini file saved");
            return Text;
        };
        Check(Save(nullptr) == TEXT("[Named]\r\n;  Kept=1\r\nChanged=2\r\n\r\n[Other]\r\n;  Kept=1\r\nChanged=2\r\n\r\n"),
            "unchanged values are commented out");
        Check(Save(TEXT("Named")) == TEXT("[Named]\r\nKept=1\r\nChanged=2\r\n\r\n[Other]\r\n;  Kept=1\r\nChanged=2\r\n\r\n"),
            "the named section is written whole");

        GSystemIniDir = OldDir;
        std::filesystem::remove_all(Dir);
    }

    // finding packages through the [Core.System] paths; needs the game files
    void TestPackageSearch()
    {
        if (!HaveGame)
        {
            printf("skipped package search: no game files\n");
            return;
        }
        Check(GSys && GSys->Paths.Num() >= 10, "GSys has the System.ini paths");

        TCHAR Found[256];
        Check(appFindPackageFile(TEXT("Engine"), nullptr, Found) && appStrstr(Found, TEXT("Engine.u")), "Engine found through the paths");
        Check(!appFindPackageFile(TEXT("NotAPackage"), nullptr, Found), "missing package not found");
        Check(!appFindPackageFile(TEXT("Core.dll"), nullptr, Found), "dll names are never package files");
    }

    bool Near(FLOAT A, FLOAT B, FLOAT Tolerance = 0.001f)
    {
        return fabsf(A - B) <= Tolerance;
    }

    // small core functions, each as the pc's
    void TestCoreDetails()
    {
        // core 0x10169830: a record folded under one of the same tag passes its children on to it
        {
            FStatRecord First(TEXT("TestParent"), &FStatRecord::Main());
            FStatRecord Second(TEXT("TestParent"), &FStatRecord::Main());
            FStatRecord Child(TEXT("TestChild"), &Second);
            Check(!*Second.Tag && Child.Parent == &First, "a folded record's child goes to the shown record");
        }

        // core 0x10149240: Log drops its text when the Log event is suppressed, as Logf does
        FStringOutputDevice Out;
        FNameEntry* LogEntry = FName::GetEntry(NAME_Log);
        const DWORD OldFlags = LogEntry->Flags;
        LogEntry->Flags |= NF_Suppress;
        Out.Log(TEXT("dropped"));
        LogEntry->Flags = OldFlags & ~NF_Suppress;
        Out.Log(TEXT("kept"));
        LogEntry->Flags = OldFlags;
        Check(Out == TEXT("kept"), "a suppressed Log event is dropped");

        // core 0x10104d00: two identifiers in one line are two texts
        const FGuid A = appCreateGuid(), B = appCreateGuid();
        Check(appStrcmp(A.String(), B.String()) != 0, "two guids print side by side");

        Check(FName(NAME_None).GetFlags() == FName::GetEntry(NAME_None)->Flags, "the empty name has None's flags");
        Check(!(UExporter::StaticClass()->ClassFlags & CLASS_Transient), "exporters are not transient");
    }

    void TestMath()
    {
        Check(GMath.SinTab(16384) == 1.f && GMath.CosTab(0) == 1.f && GMath.SinTab(0) == 0.f, "trig table");
        const FVector Left = FRotator(0, 16384, 0).Vector();
        Check(Near(Left.X, 0.f) && Near(Left.Y, 1.f) && Near(Left.Z, 0.f), "yaw 16384 points along y");

        const FRotator R(4096, 20000, -3000);
        const FRotator Back = FRotationTranslationMatrix(R, FVector(0.f, 0.f, 0.f)).Rotator();
        Check(Back.Pitch == 4096 && Back.Yaw == 20000 && Back.Roll == (-3000 & 0xffff), "matrix back to rotator");

        const FMatrix M = FRotationTranslationMatrix(R, FVector(10.f, 20.f, 30.f));
        const FMatrix I = M.Inverse();
        FLOAT MaxError = 0.f;
        for (INT i = 0; i < 4; i++)
            for (INT j = 0; j < 4; j++)
            {
                FLOAT Sum = 0.f;
                for (INT k = 0; k < 4; k++)
                    Sum += M.M[i][k] * I.M[k][j];
                MaxError = fmaxf(MaxError, fabsf(Sum - (i == j ? 1.f : 0.f)));
            }
        Check(MaxError < 0.001f, "matrix times inverse is the identity");

        const FRotator Small(1000, 2000, 500);
        const FRotator QuatBack = FQuatRotationTranslationMatrix(FQuat(FRotationTranslationMatrix(Small, FVector(0.f, 0.f, 0.f))), FVector(0.f, 0.f, 0.f)).Rotator();
        Check(abs(QuatBack.Pitch - 1000) <= 1 && abs(QuatBack.Yaw - 2000) <= 1 && abs(QuatBack.Roll - 500) <= 1, "rotator through a quaternion");

        FInterpCurve Curve;
        Curve.Points.AddItem({ 0.f, 0.f });
        Curve.Points.AddItem({ 2.f, 10.f });
        Check(Curve.Eval(1.f) == 5.f && Curve.Eval(3.f) == 0.f, "interp curve");
    }

    // every generated table: members in script order, inside the C++ size, bitfields found
    void TestNativeLayouts()
    {
        Check(AActor::StaticClass() != nullptr, "Engine classes are linked in");
        Check(UScriptedAction::StaticClass() != nullptr, "Gameplay classes are linked in");
        Check(ACTGameInfo::StaticClass() != nullptr, "CTGame classes are linked in");
        Check(AExplosiveCharge::StaticClass() != nullptr, "CTMarkers classes are linked in");
        Check(AInternetLink::StaticClass() != nullptr, "IpDrv classes are linked in");
        Check(UxUtil::StaticClass() != nullptr, "XGame classes are linked in");
        Check(AMenuBase::StaticClass() != nullptr, "XInterface classes are linked in");
        Check(AMenuGamerList::StaticClass() != nullptr, "XInterfaceLive classes are linked in");
        INT Tables = 0;
        UBOOL Ordered = 1;
        for (const FNativeLayout* Layout = FNativeLayout::First(); Layout; Layout = Layout->Next)
        {
            Tables++;
            INT Last = 0;
            for (INT i = 0; i < Layout->Count; i++)
            {
                const INT Offset = Layout->Properties[i].Offset;
                if (Offset < Last || Offset >= Layout->Size)
                {
                    printf("bad offset %d for %s\n", Offset, Layout->Properties[i].Name);
                    Ordered = 0;
                }
                Last = Offset;
            }
        }
        Check(Ordered, "native layout offsets are in order and inside the class");
        Check(Tables > 300, "Core and Engine layouts are registered");
    }

    // Engine.u loads with its natives bound and its native classes at their C++ size
    void TestLoadEngine()
    {
        if (!HaveGame)
        {
            printf("skipped loading Engine: no game files\n");
            return;
        }
        UObject* Package = UObject::LoadPackage(nullptr, TEXT("Engine"), 0);
        Check(Package != nullptr, "Engine.u loads");
        if (!Package)
            return;
        Check(AActor::StaticClass()->GetPropertiesSize() == static_cast<INT>(sizeof(AActor)), "Actor is the size of AActor");
        UFunction* Function = static_cast<UFunction*>(UObject::StaticFindObject(UFunction::StaticClass(), AActor::StaticClass(), TEXT("Spawn")));
        Check(Function && Function->Func == static_cast<Native>(&AActor::execSpawn), "Actor.Spawn is bound to its native");
    }

    // the game's other packages load on top of Engine.u
    void TestLoadGamePackages()
    {
        if (!HaveGame)
        {
            printf("skipped loading game packages: no game files\n");
            return;
        }
        const TCHAR* Packages[] = { TEXT("GamePlay"), TEXT("CTGame"), TEXT("CTMarkers"), TEXT("IpDrv"), TEXT("XGame"), TEXT("XInterface"), TEXT("XInterfaceLive"),
            TEXT("CTAudio"), TEXT("CTCharacters"), TEXT("CTInventory"), TEXT("MPGame"), TEXT("UWindow"), TEXT("UDebugMenu"),
            TEXT("XInterfaceCommon"), TEXT("XInterfaceCTMenus"), TEXT("XInterfaceGamespy"), TEXT("XInterfaceMP") };
        for (const TCHAR* Name : Packages)
        {
            TCHAR Message[256];
            appSprintf(Message, TEXT("%s.u loads"), Name);
            Check(UObject::LoadPackage(nullptr, Name, 0) != nullptr, Message);
        }
    }

    // urls parse the way the game's own parser does
    void TestURL()
    {
        if (!HaveGame)
            return;
        FURL::StaticInit();
        INT Port = 0;
        Check(GConfig->GetInt(TEXT("URL"), TEXT("Port"), Port, TEXT("System")) && Port == 7777, "System.ini has the port");
        FURL Map(nullptr, TEXT("Entry"), TRAVEL_Absolute);
        Check(Map.Valid && Map.Map == TEXT("Entry") && Map.Port == Port, "a map name is a valid url");
        FURL Remote(nullptr, TEXT("10.0.0.2:7777/Hangar?Name=Bob#Start"), TRAVEL_Absolute);
        Check(Remote.Valid && Remote.Host == TEXT("10.0.0.2") && Remote.Port == 7777 && Remote.Map == TEXT("Hangar"), "host, port and map");
        Check(appStricmp(Remote.GetOption(TEXT("Name="), TEXT("")), TEXT("Bob")) == 0 && Remote.Portal == TEXT("Start"), "options and portal");
        FURL Spaced(nullptr, TEXT("Entry?Bad Option"), TRAVEL_Absolute);
        Check(!Spaced.Valid, "an option with a space is invalid");
        FURL Slash(nullptr, TEXT("/Entry"), TRAVEL_Absolute);
        Check(!Slash.Valid, "a single slash is invalid");
        // port: a save in the user's folder, by its full path on a host without drive letters and with one
        FURL Save(nullptr, TEXT("\\home\\delta.squad\\.local\\share\\aiwha\\Save\\a\\a.cts?load"), TRAVEL_Absolute);
        Check(Save.Valid && Save.Map == TEXT("\\home\\delta.squad\\.local\\share\\aiwha\\Save\\a\\a.cts") && Save.Host == TEXT("") && Save.HasOption(TEXT("load")),
            "a full path is a local file");
        FURL Drive(nullptr, TEXT("C:\\Users\\delta.squad\\AppData\\Roaming\\Aiwha\\Save\\a\\a.cts?load"), TRAVEL_Absolute);
        Check(Drive.Valid && Drive.Map == TEXT("C:\\Users\\delta.squad\\AppData\\Roaming\\Aiwha\\Save\\a\\a.cts") && Drive.Host == TEXT(""),
            "and so is a path with a drive letter");
        FURL Beside(nullptr, TEXT("..\\Save\\a\\a.cts?load"), TRAVEL_Absolute);
        Check(Beside.Valid && Beside.Map == TEXT("..\\Save\\a\\a.cts"), "and a path from the System folder, as before");
    }

    // the engine destroys an array and goes on using its memory as an empty one, and fills an object's memory before
    // constructing it. the standard lets a compiler drop both, so the build has to stop it.
    struct FFilled
    {
        INT Value;
        FFilled() {}
    };

    void TestLifetimes()
    {
        alignas(TArray<INT>) BYTE Memory[sizeof(TArray<INT>)];
        TArray<INT>* Array = new (Memory) TArray<INT>;
        Array->AddItem(1);
        Array->~TArray<INT>();
        const BYTE Zero[sizeof(Memory)] = {};
        Check(memcmp(Memory, Zero, sizeof(Memory)) == 0, "a destroyed array's memory is an empty array");

        alignas(FFilled) BYTE Filled[sizeof(FFilled)];
        memset(Filled, 0x5a, sizeof(Filled));
        Check((new (Filled) FFilled)->Value == 0x5a5a5a5a, "memory filled before construction is kept");
    }

    // the video settings' parts that need no window: SETRES's argument, the gamma ramp, the menu's sizes, the first run
    void TestVideoSettings()
    {
        FPortResolution Res = PortParseResolution(TEXT("1024x768"));
        Check(Res.X == 1024 && Res.Y == 768 && Res.Depth == 0 && Res.Mode == -1, "a size alone keeps the mode");
        Res = PortParseResolution(TEXT("800x600x32w"));
        Check(Res.X == 800 && Res.Y == 600 && Res.Depth == 32 && Res.Mode == 0, "a depth and w is a window");
        Res = PortParseResolution(TEXT("640x480x16F"));
        Check(Res.Depth == 16 && Res.Mode == 1, "a depth and f is full screen");
        Check(PortParseResolution(TEXT("1280x720w")).Mode == -1, "a w with no depth keeps the mode, as on the pc");
        Check(PortParseResolution(TEXT("")).X == 0, "nothing parses to no size");
        Check(PortColorBytes(16) == 2 && PortColorBytes(32) == 4 && PortColorBytes(24) == 4 && PortColorBytes(0) == 0, "colour bytes");

        Check(PortGammaRamp(0, 1.7f) == 0.f && PortGammaRamp(255, 1.7f) == 1.f, "the ramp's ends");
        Check(std::fabs(PortGammaRamp(128, 1.f) - 128.f / 255.f) < 1e-6f, "gamma 1 is linear");
        Check(PortGammaRamp(128, 2.f) > PortGammaRamp(128, 1.f), "a higher gamma is brighter");

        TArray<FString> Items;
        for (const TCHAR* Item : { TEXT("640x480"), TEXT("800x600"), TEXT("1024x768"), TEXT("1600x1200") })
            Items.AddItem(FString(Item));
        TArray<FString> Extra;
        for (const TCHAR* Item : { TEXT("1920x1080"), TEXT("800x600"), TEXT("1280x720"), TEXT("bad"), TEXT("1920x1080") })
            Extra.AddItem(FString(Item));
        PortAddMenuResolutions(Items, Extra);
        FString Joined;
        for (INT i = 0; i < Items.Num(); i++)
            Joined += Items[i] + TEXT(" ");
        Check(Joined == TEXT("640x480 800x600 1024x768 1280x720 1600x1200 1920x1080 "), "menu sizes added in order of area, once");

        const TArray<FString> Wide = PortExtraResolutions(1920, 1080, 1024, 768, 1920, 1080);
        INT At;
        Check(Wide.FindItem(FString(TEXT("1920x1080")), At) && Wide.FindItem(FString(TEXT("1366x768")), At),
            "the desktop's and the wide sizes that fit");
        Check(!Wide.FindItem(FString(TEXT("2560x1440")), At), "no wide size larger than the desktop");

        const TArray<FString> Full = PortFullscreenResolutions(2560, 1440, 1024, 768);
        FString FullJoined;
        for (INT i = 0; i < Full.Num(); i++)
            FullJoined += Full[i] + TEXT(" ");
        Check(FullJoined == TEXT("2560x1440 1280x720 1366x768 1600x900 1920x1080 2560x1440 1024x768 "),
            "full screen: the desktop's, the sizes of its shape that fit it, and the client's");
        const TArray<FString> Ultra = PortFullscreenResolutions(3440, 1440, 0, 0);
        Check(Ultra.FindItem(FString(TEXT("2560x1080")), At) && !Ultra.FindItem(FString(TEXT("1920x1080")), At),
            "a very wide desktop's shape");

        // the first run, on an ini with the game's sections
        const std::string Dir = MakeTestFolder();
        const FString Ini = FString(Dir.c_str()) * TEXT("Video.ini");
        Check(appSaveStringToFile(FString(TEXT(
            "[VideoSettings]\r\nVideoCard=\r\n\r\n"
            "[GraphicsQualityHighest]\r\nWindowedViewportX=1024\r\nWindowedViewportY=768\r\nFullscreenViewportX=1024\r\n"
            "FullscreenViewportY=768\r\nBloomQuality=2\r\nShadows=True\r\n\r\n"
            "[Client]\r\nWindowedViewportX=640\r\nWindowedViewportY=480\r\nBloomQuality=0\r\nShadows=False\r\n\r\n")), *Ini),
            "video ini written");
        FString Section = PortSetInitialConfiguration(*Ini, TEXT("Client"), TEXT("Some Card"), 2560, 1440);
        FString Text;
        INT Value = 0;
        Check(Section == TEXT("GraphicsQualityHighest"), "the first run takes the highest section");
        Check(GConfig->GetString(TEXT("Client"), TEXT("BloomQuality"), Text, *Ini) && Text == TEXT("2"), "its values are copied");
        Check(GConfig->GetString(TEXT("Client"), TEXT("Shadows"), Text, *Ini) && Text == TEXT("True"), "every value");
        Check(GConfig->GetInt(TEXT("Client"), TEXT("FullscreenViewportX"), Value, *Ini) && Value == 2560, "full screen is the desktop's");
        Check(GConfig->GetInt(TEXT("Client"), TEXT("WindowedViewportX"), Value, *Ini) && Value == 1024, "the window keeps the section's");
        Check(GConfig->GetString(TEXT("VideoSettings"), TEXT("DefaultConfig"), Text, *Ini) && Text == TEXT("GraphicsQualityHighest"),
            "the section is kept for set recommended");
        GConfig->SetString(TEXT("Client"), TEXT("BloomQuality"), TEXT("1"), *Ini);
        Check(PortSetInitialConfiguration(*Ini, TEXT("Client"), TEXT("Some Card"), 2560, 1440).Len() == 0, "the same card is set up once");
        Check(GConfig->GetString(TEXT("Client"), TEXT("BloomQuality"), Text, *Ini) && Text == TEXT("1"), "and the player's choice stays");

        GConfig->SetString(TEXT("Other Card"), TEXT("BloomQuality"), TEXT("0"), *Ini);
        GConfig->SetString(TEXT("Other Card"), TEXT("WindowedViewportX"), TEXT("4000"), *Ini);
        GConfig->SetString(TEXT("Other Card"), TEXT("WindowedViewportY"), TEXT("3000"), *Ini);
        Section = PortSetInitialConfiguration(*Ini, TEXT("Client"), TEXT("Other Card"), 1920, 1080);
        Check(Section == TEXT("Other Card"), "a section named after the card is taken");
        Check(GConfig->GetInt(TEXT("Client"), TEXT("WindowedViewportX"), Value, *Ini) && Value == 1920, "a window larger than the desktop is not");
        GConfig->UnloadFile(*Ini);
        std::filesystem::remove_all(Dir);
    }

    // a cube sunk into a slab a little off its middle. GJK settles only on the last try, whose first step stops it before
    // it holds a point; the PC then reports the search's own starting direction, by the world's origin. the contact
    // must be the one for a search that failed: along the line between the centres.
    void TestKarmaContact()
    {
        McdFramework* Frame = McdInit(1, 10, 10, 0.95f);
        McdPrimitivesRegisterTypes(Frame);
        McdConvexMeshRegisterType(Frame);
        McdConvexMeshConvexMeshRegisterInteraction(Frame);
        INT* Request = McdFrameworkGetDefaultRequestPtr(Frame);
        Request[0] = 10;
        Request[1] = 1;

        const auto Box = [Frame](FLOAT X, FLOAT Y, FLOAT Z) {
            FLOAT Points[8][3];
            for (INT i = 0; i < 8; i++)
            {
                Points[i][0] = i & 4 ? X : -X;
                Points[i][1] = i & 2 ? Y : -Y;
                Points[i][2] = i & 1 ? Z : -Z;
            }
            return McdConvexMeshCreateHull(Frame, Points[0], 8, 0.f);
        };
        McdGeometry* Cube = Box(0.5f, 0.5f, 0.5f);
        McdGeometry* Slab = Box(4.f, 4.f, 0.5f);
        const FLOAT World[3] = { 100.f, 50.f, 25.f };
        const auto Collide = [&](FLOAT X, FLOAT Y, FLOAT Z, McdContact* Contacts, McdIntersectResult& Result) {
            alignas(16) FLOAT CubeTM[16] = { 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f,
                World[0] + X, World[1] + Y, World[2] + Z, 1.f };
            alignas(16) FLOAT SlabTM[16] = { 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f,
                World[0], World[1], World[2], 1.f };
            McdModel* A = McdModelCreate(Cube);
            McdModel* B = McdModelCreate(Slab);
            McdModelSetTransformPtr(A, CubeTM);
            McdModelSetTransformPtr(B, SlabTM);
            McdModelUpdate(A);
            McdModelUpdate(B);
            McdModelPair* Pair = McdModelPairCreate(A, B);
            McdHello(Pair);
            Result = {};
            Result.Pair = Pair;
            Result.Contacts = Contacts;
            Result.ContactMaxCount = 20;
            McdIntersect(Pair, &Result);
            McdGoodbye(Pair);
            McdModelPairDestroy(Pair);
            McdModelDestroy(A);
            McdModelDestroy(B);
        };

        McdContact Contacts[21] = {};
        McdIntersectResult Result;
        Collide(2.f, 2.f, 0.875f, Contacts, Result);
        const FLOAT Length = sqrtf(2.f * 2.f + 2.f * 2.f + 0.875f * 0.875f);
        const McdContact& C = Contacts[0];
        Check(Result.Touch && Result.ContactCount == 1, "a search that found nothing still gives one contact");
        Check(fabsf(C.Normal[0] - 2.f / Length) < 1e-4f && fabsf(C.Normal[1] - 2.f / Length) < 1e-4f
            && fabsf(C.Normal[2] - 0.875f / Length) < 1e-4f, "its normal runs between the two centres");
        Check(C.Separation == 0.f, "it does not push");
        Check(fabsf(C.Position[0] - World[0]) < 1.f && fabsf(C.Position[1] - World[1]) < 1.f
            && fabsf(C.Position[2] - World[2]) < 1.f, "it lies by the pair, not by the world's origin");

        Collide(2.f, 2.f, 0.99f, Contacts, Result);
        Check(Result.Touch && Result.ContactCount == 4 && Contacts[0].Normal[2] > 0.999f
            && fabsf(Contacts[0].Separation + 0.01f) < 1e-3f, "a cube resting on a slab has its four corners as contacts");
        Collide(2.f, 2.f, 1.2f, Contacts, Result);
        Check(!Result.Touch && Result.ContactCount == 0, "a cube above a slab does not touch it");

        McdGeometryDestroy(Cube);
        McdGeometryDestroy(Slab);
        McdTerm(Frame);
    }

    void TestExit()
    {
        UObject::StaticExit();
        Check(!GObjInitialized, "object system closed");
    }

    // pc (core 0x10169ac0): the frame's record is timed from tick to tick
    void TestStats()
    {
        FStatRecord& Frame = FStatRecord::Main();
        const FStats Old = GStats;
        GStats = FStats();
        // shows each frame as it is
        GStats.Unknown4 = 0.f;
        GStats.Tick();
        GStats.Tick();
        const DWORD Start = appCycles();
        while (appCycles() - Start < 2000000)
        {
        }
        Frame.Count = 3;
        GStats.Tick();
        const DOUBLE Seconds = Frame.Pad1 * GSecondsPerCycle;
        Check(Seconds >= 0.002 && Seconds < 2.0, "a frame's time is counted");
        Check(Frame.Pad2 == 3 && Frame.Count == 0, "a frame's counts are shown");
        GStats = Old;
    }

    // arrays with many equal keys, and the order the PC game's own qsort leaves each one in: Order[i] is where the item
    // that ends at i began. made by running that routine on the same arrays.
    struct FSortCase
    {
        INT Shape, Count, Kinds, Seed;
        std::vector<INT> Order;
    };

    const FSortCase SortCases[] = {
        { 0, 2, 1, 1,
            { 1, 0 } },
        { 0, 5, 2, 2,
            { 3, 0, 2, 4, 1 } },
        { 0, 8, 3, 3,
            { 1, 2, 7, 6, 5, 3, 0, 4 } },
        { 3, 8, 2, 4,
            { 6, 2, 4, 0, 5, 3, 7, 1 } },
        { 0, 9, 2, 5,
            { 6, 2, 5, 8, 4, 3, 1, 7, 0 } },
        { 0, 9, 1, 6,
            { 0, 1, 2, 3, 4, 5, 6, 7, 8 } },
        { 0, 12, 3, 7,
            { 0, 6, 3, 11, 5, 9, 7, 8, 1, 4, 10, 2 } },
        { 1, 12, 4, 8,
            { 1, 2, 0, 4, 5, 3, 6, 7, 8, 10, 11, 9 } },
        { 2, 12, 4, 9,
            { 10, 9, 11, 8, 7, 6, 4, 3, 5, 1, 0, 2 } },
        { 3, 16, 3, 10,
            { 0, 12, 9, 3, 15, 6, 7, 4, 1, 10, 13, 11, 2, 5, 14, 8 } },
        { 0, 17, 4, 11,
            { 1, 4, 3, 12, 14, 15, 0, 10, 8, 7, 16, 5, 9, 13, 2, 6, 11 } },
        { 0, 24, 2, 12,
            { 23, 19, 18, 22, 9, 7, 6, 5, 8, 4, 10, 3, 12, 13, 14, 15, 16, 17, 2, 1, 20, 21, 11, 0 } },
        { 0, 33, 5, 13,
            { 0, 30, 27, 32, 15, 8, 6, 20, 5, 1, 28, 24, 19, 18, 3, 2, 12, 10, 31, 17, 29, 21, 26, 4, 11, 22, 7, 13,
            14, 9, 23, 25, 16 } },
        { 3, 33, 4, 14,
            { 0, 28, 24, 20, 4, 16, 12, 8, 32, 9, 21, 29, 17, 13, 5, 1, 25, 18, 30, 26, 10, 22, 6, 14, 2, 3, 27, 15,
            11, 19, 23, 31, 7 } },
        { 2, 40, 6, 15,
            { 38, 37, 36, 35, 34, 33, 39, 32, 31, 30, 29, 28, 27, 26, 25, 24, 23, 22, 21, 20, 18, 17, 16, 15, 14, 13, 19, 12,
            11, 10, 9, 8, 7, 6, 4, 3, 2, 1, 0, 5 } },
        { 0, 48, 7, 16,
            { 42, 46, 14, 32, 4, 26, 21, 36, 33, 9, 28, 3, 8, 13, 2, 7, 22, 17, 44, 38, 5, 16, 41, 47, 27, 0, 34, 12,
            35, 40, 30, 6, 10, 15, 23, 45, 11, 37, 25, 39, 24, 20, 43, 31, 29, 1, 19, 18 } },
        { 0, 64, 3, 17,
            { 61, 1, 42, 3, 40, 38, 37, 45, 8, 9, 35, 34, 53, 13, 52, 50, 25, 49, 18, 24, 20, 23, 47, 43, 48, 16, 26, 27,
            28, 29, 30, 31, 46, 33, 11, 54, 55, 6, 5, 39, 58, 41, 59, 21, 44, 36, 32, 22, 19, 17, 15, 51, 14, 12, 10, 7,
            56, 57, 4, 2, 60, 0, 62, 63 } },
        { 0, 100, 9, 18,
            { 73, 88, 58, 92, 98, 25, 39, 41, 96, 3, 2, 64, 43, 65, 29, 68, 8, 50, 75, 77, 20, 44, 38, 89, 33, 87, 54, 45,
            28, 21, 95, 40, 11, 49, 61, 17, 69, 37, 18, 7, 81, 67, 0, 1, 86, 83, 26, 99, 15, 31, 32, 16, 62, 94, 74, 76,
            91, 5, 35, 59, 19, 53, 79, 63, 42, 46, 85, 56, 71, 24, 12, 10, 72, 23, 60, 22, 57, 36, 13, 97, 14, 4, 82, 48,
            84, 9, 80, 78, 70, 27, 90, 30, 66, 93, 34, 6, 55, 52, 51, 47 } },
    };

    // an item is its key, where it began, and padding to Width bytes
    bool SortsAsThePC(const FSortCase& Case, size_t Width)
    {
        std::vector<BYTE> Items(Case.Count * Width);
        DWORD Random = Case.Seed;
        for (INT i = 0; i < Case.Count; i++)
        {
            Random = Random * 1103515245 + 12345;
            const INT Keys[4] = { static_cast<INT>((Random >> 16) % Case.Kinds), i * Case.Kinds / Case.Count,
                (Case.Count - 1 - i) * Case.Kinds / Case.Count, i % Case.Kinds };
            const INT Item[2] = { Keys[Case.Shape], i };
            memset(&Items[i * Width], i, Width);
            memcpy(&Items[i * Width], Item, sizeof(Item));
        }
        PCQsort(Items.data(), Case.Count, Width, [](const void* A, const void* B) {
            INT X, Y;
            memcpy(&X, A, sizeof(X));
            memcpy(&Y, B, sizeof(Y));
            return (X > Y) - (X < Y);
        });
        for (INT i = 0; i < Case.Count; i++)
        {
            INT Began;
            memcpy(&Began, &Items[i * Width + sizeof(INT)], sizeof(Began));
            if (Began != Case.Order[i])
                return false;
            // the rest of the item came along
            for (size_t j = 2 * sizeof(INT); j < Width; j++)
            {
                if (Items[i * Width + j] != static_cast<BYTE>(Began))
                    return false;
            }
        }
        return true;
    }

    void TestSort()
    {
        for (const FSortCase& Case : SortCases)
        {
            Check(static_cast<INT>(Case.Order.size()) == Case.Count, "a sort case is whole");
            Check(SortsAsThePC(Case, 8) && SortsAsThePC(Case, 20), "equal items come out in the PC's order");
        }
        INT One = 5;
        PCQsort(&One, 1, sizeof(One), [](const void*, const void*) { return 1; });
        PCQsort(nullptr, 0, sizeof(One), [](const void*, const void*) { return 1; });
        Check(One == 5, "a single item stays");

        // a line check's hits are sorted by time with appQsort, as the PC's MultiLineCheck does; hits at the same time
        // come out in the order the PC's qsort leaves them in, which is not the order they went in
        const FLOAT Times[4] = { 0.5f, 0.25f, 0.5f, 0.5f };
        FCheckResult Hits[4];
        for (INT i = 0; i < 4; i++)
        {
            Hits[i].Time = Times[i];
            Hits[i].Item = i;
        }
        appQsort(Hits, 4, sizeof(FCheckResult), [](const void* A, const void* B) {
            const FLOAT TimeA = static_cast<const FCheckResult*>(A)->Time;
            const FLOAT TimeB = static_cast<const FCheckResult*>(B)->Time;
            return TimeA < TimeB ? -1 : TimeA > TimeB ? 1 : 0;
        });
        Check(Hits[0].Item == 1 && Hits[1].Item == 2 && Hits[2].Item == 3 && Hits[3].Item == 0,
            "hits at the same time come out in the PC's order");
    }
}

int main()
{
    GIsStarted = 1;
    GIsScriptable = 1;
    GFileManager = CreatePosixFileManager();

    // appInit makes the output folder, and the game files are not to be written to
    GOutDir = TEXT("");
    // with the game files, appInit reads the game's own ini files from its System directory
    TCHAR CmdLine[1024] = TEXT("");
    HaveGame = GFileManager->FileSize(*GamePath(TEXT("/System/System.ini"))) >= 0;
    if (HaveGame)
    {
        appSetBaseDir(*GamePath(TEXT("/System/")));
        appSprintf(CmdLine, TEXT("INI=\"%s\" USERINI=\"%s\""), *GamePath(TEXT("/System/System.ini")), *GamePath(TEXT("/System/User.ini")));
    }
    appInit(CmdLine, GLog, GError, GWarn, CreateConfigCacheIni, 0);

    TestCompactIndex();
    TestNameEntry();
    TestNames();
    TestRegistration();
    TestLinkerTables();
    TestLoadCore();
    TestRunScript();
    TestConfig();
    TestConfigWrite();
    TestFullPaths();
    TestSaveContainers();
    TestSavePackage();
    TestProtectedFolders();
    TestPackageSearch();
    TestCoreDetails();
    TestMath();
    TestSort();
    TestStats();
    TestNativeLayouts();
    TestLoadEngine();
    TestLoadGamePackages();
    TestURL();
    TestLifetimes();
    TestVideoSettings();
    TestKarmaContact();
    TestExit();

    printf(Failures ? "%d test(s) failed\n" : "all tests passed\n", Failures);
    return Failures ? 1 : 0;
}
