// the script compiler's command line. packages load through the engine's linker and save through its saver.
#include <cstdio>
#include <algorithm>
#include <cstring>

#include "Core.h"
#include "FConfigCacheIni.h"
#include "UnLinker.h"
#include "UnSystem.h"
#include "ScriptCompiler.h"
#include "ScriptDisasm.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

int Usage()
{
    fprintf(stderr, "usage: ucc BASEDIR=<game System dir> resave <package> <out file>\n"
                    "       ucc BASEDIR=<game System dir> dump <package>.<class>[.<function>]\n"
                    "       ucc BASEDIR=<game System dir> verify <package> <decompiled Classes dir> <report file> [class]\n"
                    "       ucc BASEDIR=<game System dir> make <source root> <out dir>\n");
    return 1;
}

// loads a package whole and writes it back, keeping its guid. tests the saver on script packages.
int Resave(const TCHAR* PackageName, const TCHAR* OutFile)
{
    UPackage* Package = UObject::LoadPackage(nullptr, PackageName, 0);
    if (!Package)
    {
        GWarn->Logf(TEXT("can't load %s"), PackageName);
        return 1;
    }
    ULinkerLoad* Conform = Package->GetLinker();
    return UObject::SavePackage(Package, nullptr, RF_Standalone | RF_Public, OutFile, GWarn, Conform, 0, 0) ? 0 : 1;
}

// prints the bytecode of every function and state in a class, or of one function
int Dump(const TCHAR* Path)
{
    FString Text(Path);
    INT Dot = Text.InStr(TEXT("."));
    if (Dot < 0)
        return Usage();
    const FString PackageName = Text.Left(Dot);
    FString Rest = Text.Mid(Dot + 1);
    FString FunctionName;
    Dot = Rest.InStr(TEXT("."));
    if (Dot >= 0)
    {
        FunctionName = Rest.Mid(Dot + 1);
        Rest = Rest.Left(Dot);
    }
    UObject::LoadPackage(nullptr, *PackageName, 0);
    UClass* Class = static_cast<UClass*>(UObject::StaticFindObject(UClass::StaticClass(), ANY_PACKAGE, *Rest));
    if (!Class)
    {
        GWarn->Logf(TEXT("no class %s"), *Rest);
        return 1;
    }
    auto DumpStruct = [](UStruct* Struct) {
        UFunction* F = Cast<UFunction>(Struct);
        printf("== %s flags %08x native %d size %d props %d parms %d\n", Struct->GetPathName(), F ? F->FunctionFlags : 0, F ? F->iNative : 0, Struct->Script.Num(),
            Struct->PropertiesSize, F ? F->ParmsSize : 0);
        for (UField* Field = Struct->Children; Field; Field = Field->Next)
        {
            if (UProperty* P = Cast<UProperty>(Field))
                printf("   %s %s flags %08x dim %d offset %d\n", P->GetClass()->GetName(), P->GetName(), P->PropertyFlags, P->ArrayDim, P->Offset);
        }
        printf("%s", DisassembleScript(Struct->Script.GetData(), Struct->Script.Num()).c_str());
    };
    for (UField* Field = Class->Children; Field; Field = Field->Next)
    {
        UStruct* Struct = Cast<UStruct>(Field);
        if (!Struct || (FunctionName.Len() && FunctionName != Struct->GetName()))
            continue;
        DumpStruct(Struct);
        if (Struct->IsA(UState::StaticClass()) && !FunctionName.Len())
            for (UField* Inner = Struct->Children; Inner; Inner = Inner->Next)
                if (UStruct* InnerStruct = Cast<UStruct>(Inner))
                    DumpStruct(InnerStruct);
    }
    if (!FunctionName.Len())
        DumpStruct(Class);
    return 0;
}

bool ReadFile(const std::string& Path, std::string& Text)
{
    std::ifstream In(Path, std::ios::binary);
    if (!In)
        return false;
    std::stringstream Buffer;
    Buffer << In.rdbuf();
    Text = Buffer.str();
    return true;
}

std::vector<std::string> ListFiles(const std::string& Dir, const char* Ext)
{
    std::vector<std::string> Out;
    std::error_code Error;
    for (const auto& Entry : std::filesystem::directory_iterator(Dir, Error))
    {
        const std::string Name = Entry.path().filename().string();
        if (Name.size() > strlen(Ext) && !Name.compare(Name.size() - strlen(Ext), strlen(Ext), Ext))
            Out.push_back(Name);
    }
    std::sort(Out.begin(), Out.end());
    return Out;
}

std::vector<std::string> ListDirs(const std::string& Dir)
{
    std::vector<std::string> Out;
    std::error_code Error;
    for (const auto& Entry : std::filesystem::directory_iterator(Dir, Error))
    {
        const std::string Name = Entry.path().filename().string();
        if (Entry.is_directory(Error) && Name[0] != '.')
            Out.push_back(Name);
    }
    std::sort(Out.begin(), Out.end());
    return Out;
}

// prints a class's default properties as defaultproperties lines, only those that differ from the parent's
int Defaults(const TCHAR* Path)
{
    FString Text(Path);
    const INT Dot = Text.InStr(TEXT("."));
    if (Dot < 0)
        return Usage();
    UObject::LoadPackage(nullptr, *Text.Left(Dot), 0);
    UClass* Class = static_cast<UClass*>(UObject::StaticFindObject(UClass::StaticClass(), ANY_PACKAGE, *Text.Mid(Dot + 1)));
    if (!Class)
        return 1;
    BYTE* Data = Class->Defaults.GetData();
    UClass* Super = Class->GetSuperClass();
    BYTE* SuperData = Super ? Super->Defaults.GetData() : nullptr;
    static TCHAR Buffer[65536];
    for (TFieldIterator<UProperty> It(Class); It; ++It)
    {
        UProperty* P = *It;
        for (INT i = 0; i < P->ArrayDim; i++)
        {
            const INT Offset = P->Offset + i * P->GetElementSize();
            BYTE* Delta = SuperData && Offset + P->GetElementSize() <= Super->GetPropertiesSize() ? SuperData + Offset : nullptr;
            Buffer[0] = 0;
            if (!P->ExportText(i, Buffer, Data, Delta ? SuperData : nullptr, 0))
                continue;
            if (P->ArrayDim > 1)
                printf("%s[%d]=%s\n", P->GetName(), i, Buffer);
            else
                printf("%s=%s\n", P->GetName(), Buffer);
        }
    }
    return 0;
}

// the compiler builds on and compares with the game's own packages, never with its earlier output
void UseGamePackagesOnly()
{
    for (INT i = GSys->Paths.Num() - 1; i >= 0; i--)
    {
        if (GSys->Paths[i].InStr(TEXT("PortSystem")) >= 0)
            GSys->Paths.Remove(i);
    }
}

// recompiles each class of a package from its decompiled source and compares the bytecode. the report lists the
// functions that differ.
int Verify(const TCHAR* PackageName, const TCHAR* SourceDir, const TCHAR* ReportPath, const TCHAR* OnlyClass)
{
    UseGamePackagesOnly();
    UPackage* Package = UObject::LoadPackage(nullptr, PackageName, 0);
    if (!Package)
        return 1;
    std::ofstream Report(ReportPath);
    int Total = 0, Matched = 0, Classes = 0, Failed = 0;
    for (const std::string& File : ListFiles(SourceDir, ".uc"))
    {
        const std::string ClassName = File.substr(0, File.size() - 3);
        if (OnlyClass && *OnlyClass && appStricmp(ClassName.c_str(), OnlyClass))
            continue;
        UClass* Class = static_cast<UClass*>(UObject::StaticFindObject(UClass::StaticClass(), Package, ClassName.c_str()));
        if (!Class)
            continue;
        FScriptSource Source;
        Source.Path = std::string(SourceDir) + "/" + File;
        ReadFile(Source.Path, Source.Text);
        FScriptCompiler Compiler;
        FVerifyResult Result;
        Classes++;
        if (!Compiler.VerifyClass(Class, Source, Result))
        {
            Failed++;
            Report << "=== " << ClassName << ": " << Compiler.Error << "\n";
            continue;
        }
        Total += Result.Total;
        Matched += Result.Matched;
        if (Result.Matched != Result.Total)
            Report << "=== " << ClassName << " " << Result.Matched << "/" << Result.Total << "\n" << Result.Report;
    }
    printf("verify %s: %d classes (%d not parsed), %d of %d bodies identical\n", PackageName, Classes, Failed, Matched, Total);
    return 0;
}

// compiles each package folder under SourceRoot (Package/Classes/*.uc) and writes Package.u to OutDir. a package the
// game has is loaded and saved again with the changes, keeping its guid; any other is new.
int Make(const TCHAR* SourceRoot, const TCHAR* OutDir)
{
    UseGamePackagesOnly();
    for (const std::string& PackageName : ListDirs(SourceRoot))
    {
        const std::string ClassDir = std::string(SourceRoot) + "/" + PackageName + "/Classes";
        std::vector<FScriptSource> Files;
        for (const std::string& File : ListFiles(ClassDir, ".uc"))
        {
            FScriptSource Source;
            Source.Path = ClassDir + "/" + File;
            ReadFile(Source.Path, Source.Text);
            Files.push_back(Source);
        }
        if (Files.empty())
            continue;
        TCHAR Found[1024];
        UPackage* Package = nullptr;
        ULinkerLoad* Conform = nullptr;
        // the port's own output is skipped when looking for the game's package
        if (appFindPackageFile(PackageName.c_str(), nullptr, Found))
        {
            Package = UObject::LoadPackage(nullptr, Found, 0);
            Conform = Package ? Package->GetLinker() : nullptr;
        }
        else
            Package = UObject::CreatePackage(nullptr, PackageName.c_str());
        if (!Package)
        {
            GWarn->Logf(TEXT("can't load %s"), PackageName.c_str());
            return 1;
        }
        FScriptCompiler Compiler;
        if (!Compiler.CompilePackage(Package, Files))
        {
            fprintf(stderr, "%s\n", Compiler.Error.c_str());
            return 1;
        }
        const std::string OutFile = std::string(OutDir) + "/" + PackageName + ".u";
        if (!UObject::SavePackage(Package, nullptr, RF_Standalone | RF_Public, OutFile.c_str(), GWarn, Conform, 0, 0))
            return 1;
        printf("wrote %s\n", OutFile.c_str());
    }
    return 0;
}

}

int main(int argc, char** argv)
{
#if defined(_WIN32)
    // port: windows's c library has no line buffering, and stops the program when given a size of 0 with it
    setvbuf(stdout, nullptr, _IONBF, 0);
#else
    setvbuf(stdout, nullptr, _IOLBF, 0);
#endif
    const char* BaseDir = nullptr;
    TArray<FString> Args;
    for (int i = 1; i < argc; i++)
    {
        if (!strncmp(argv[i], "BASEDIR=", 8))
            BaseDir = argv[i] + 8;
        else
            Args.AddItem(FString(argv[i]));
    }
    if (!BaseDir || !Args.Num())
        return Usage();

    GIsStarted = 1;
    GIsScriptable = 1;
    GFileManager = CreatePosixFileManager();
    appSetBaseDir(BaseDir);
    // nothing is written beside the game
    GOutDir = TEXT("");
    appInit(TEXT(" -INI=MacPort.ini"), GLog, GError, GWarn, CreateConfigCacheIni, 0);
    // the loader skips exports marked not for a side that is off, so both are on
    GIsClient = 1;
    GIsServer = 1;

    int Result = 1;
    if (Args[0] == TEXT("resave") && Args.Num() == 3)
        Result = Resave(*Args[1], *Args[2]);
    else if (Args[0] == TEXT("dump") && Args.Num() == 2)
        Result = Dump(*Args[1]);
    else if (Args[0] == TEXT("defaults") && Args.Num() == 2)
        Result = Defaults(*Args[1]);
    else if (Args[0] == TEXT("verify") && (Args.Num() == 4 || Args.Num() == 5))
        Result = Verify(*Args[1], *Args[2], *Args[3], Args.Num() == 5 ? *Args[4] : nullptr);
    else if (Args[0] == TEXT("make") && Args.Num() == 3)
        Result = Make(*Args[1], *Args[2]);
    else
        Usage();

    appPreExit();
    appExit();
    return Result;
}
