#include "Core.h"

// marks a package's exports. names invented, vtable 0x003b5170.
class FArchiveSaveTagExports : public FArchive
{
public:
    // 0x00025690
    explicit FArchiveSaveTagExports(ULinkerSave* InLinker)
        : Linker(InLinker)
        , Parent(InLinker->LinkerRoot)
        , SaveFlags(InLinker->Summary.PackageFlags)
    {
        ArIsSaving = 1;
        ArIsPersistent = 1;
        for (INT i = 0; i < GObjObjects.Num(); i++)
            if (GObjObjects[i])
                GObjObjects[i]->ClearFlags(RF_TagImp | RF_TagExp | 0x10000 | 0x20000 | 0x40000);
        for (INT i = 0; i < FName::GetMaxNames(); i++)
            if (FNameEntry* Entry = FName::GetEntry(i))
                Entry->Flags &= ~(RF_TagImp | RF_TagExp | 0x10000 | 0x20000 | 0x40000);
    }

    // 0x00024b1d
    ~FArchiveSaveTagExports() override
    {
        for (INT i = 0; i < Linker->ExportMap.Num(); i++)
            Linker->ExportMap[i]._Object->ClearFlags(RF_TagImp);
    }

    // 0x0002648b
    void Process(UObject* Object)
    {
        if (!Object || (Object->GetFlags() & TagMask) || Object->IsPendingKill() || Object->IsIn(GObjTransientPkg))
            return;
        if (SaveFlags & 0x20)
        {
            if (Object->IsA(UPackage::StaticClass()) && !Object->IsIn(Parent))
                return;
            if (Object->IsA(UClass::StaticClass()) && static_cast<UClass*>(Object)->IsDefaultsClass())
                return;
        }
        else
        {
            if (!Object->IsIn(Parent))
                return;
            if ((SaveFlags & 0x40) && Object->IsRuntimeStatic())
                return;
        }

        Depth++;
        MaxDepth = Max(Depth, MaxDepth);
        Object->SetFlags(RF_TagImp);
        TagExport(Object->GetClass());
        Process(Object->GetOuter());
        if (Object->IsA(UStruct::StaticClass()))
            Process(static_cast<UStruct*>(Object)->SuperField);
        Deferred.AddItem(Object);
        if (Deferred.Num() == 1)
        {
            for (INT i = 0; i < Deferred.Num(); i++)
                TagExport(Deferred[i]);
            Deferred.Empty();
        }
        Depth--;
    }

    // 0x00025d65
    void TagExport(UObject* Object)
    {
        Process(Object);
        if (!Object || (Object->GetFlags() & (RF_TagImp | RF_TagExp)) != RF_TagImp)
            return;
        Depth++;
        MaxDepth = Max(Depth, MaxDepth);
        Object->SetFlags(RF_TagExp);
        if (!(Object->GetFlags() & 0x400000))
            Object->SetFlags(0x40000);
        if (!(Object->GetFlags() & 0x100000))
            Object->SetFlags(0x10000);
        if (!(Object->GetFlags() & 0x200000))
            Object->SetFlags(0x20000);

        UObject* Saved = Current;
        const INT Index = Linker->ExportMap.Num() + 1;
        Current = Object;
        Object->Serialize(*this);
        Current = Saved;
        FObjectExport Export{};
        Export.ObjectName = Object->GetFName();
        Export.ObjectFlags = Object->GetFlags() & 0x67f01a5;
        Export._Object = Object;
        Linker->ExportMap.AddItem(Export);
        if (Index < Linker->ExportMap.Num())
            Linker->ExportMap[Linker->ExportMap.Num() - 1].Unknown0C = Index;
        Depth--;
    }

    // 0x00026643
    FArchive& operator<<(UObject*& Object) override
    {
        if (Object)
        {
            if (Current && Object->GetOuter() == Current)
                TagExport(Object);
            else
                Process(Object);
        }
        return *this;
    }

    // 0x00025e5d
    void Preload(UObject* Object) override
    {
        if (Object)
            TagExport(Object);
    }

private:
    enum : DWORD { TagMask = RF_Transient | RF_TagImp | RF_TagExp | 0x8000000 };

    ULinkerSave*     Linker;
    UObject*         Parent;
    DWORD            SaveFlags;
    UObject*         Current = nullptr;
    INT              Depth = 0;
    INT              MaxDepth = 0;
    TArray<UObject*> Deferred;
};

// collects the imports and names an export uses. names invented, vtable 0x003b5418.
class FArchiveTagImports : public FArchive
{
public:
    // 0x00026674
    FArchiveTagImports(ULinkerSave* InLinker, UObject* Source)
        : Linker(InLinker)
    {
        ArIsSaving = 1;
        ArIsPersistent = 1;
        if (Source)
        {
            ContextFlags = Source->GetFlags() & (0x10000 | 0x20000 | 0x40000);
            Process(Source->GetClass());
            Process(Source->GetOuter());
            Source->Serialize(*this);
        }
    }

    // 0x00025e6c
    void Process(UObject* Object)
    {
        if (!Object || Object->IsPendingKill())
            return;
        if ((Object->GetFlags() & RF_Transient) && !(Object->GetFlags() & RF_Public))
            return;
        Process(Object->GetOuter());
        const DWORD Flags = Object->GetFlags();
        if (Flags & (RF_TagImp | RF_TagExp))
            return;
        Object->SetFlags(RF_TagImp);
        if (!(Flags & 0x400000))
            Object->SetFlags(0x40000);
        if (!(Object->GetFlags() & 0x100000))
            Object->SetFlags(0x10000);
        if (!(Object->GetFlags() & 0x200000))
            Object->SetFlags(0x20000);
        FObjectImport Import;
        Import.ClassPackage = Object->GetClass()->GetOuter()->GetFName();
        Import.ClassName = Object->GetClass()->GetFName();
        Import.PackageIndex = 0;
        Import.ObjectName = Object->GetFName();
        Import.XObject = Object;
        Import.SourceLinker = nullptr;
        Import.SourceIndex = INDEX_NONE;
        Linker->ImportMap.AddItem(Import);
    }

    // 0x00026727
    FArchive& operator<<(UObject*& Object) override
    {
        Process(Object);
        return *this;
    }

    // 0x000266e7
    FArchive& operator<<(FName& Name) override
    {
        FName::GetEntry(Name.GetIndex())->Flags |= ContextFlags | RF_TagExp;
        Linker->NameIndices[Name.GetIndex()]++;
        return *this;
    }

private:
    ULinkerSave* Linker;
    DWORD        ContextFlags = 0;
};

// 0x000c3b3a
ULinkerSave::ULinkerSave(UObject* InParent, const TCHAR* InFilename, DWORD InFlags)
    : ULinker(InParent, InFilename)
{
    Saver = GFileManager->CreateFileWriter(InFilename, 0);
    if (!Saver)
        appThrowf(LocalizeError(TEXT("OpenFailed"), TEXT("Core")));
    Summary.Tag = PACKAGE_FILE_TAG;
    Summary.FileVersion = GSys->Unknown2C ? (GPackageFileLicenseeVersion << 16 | GPackageFileVersion) : GPackageFileVersion;
    UPackage* Package = Cast<UPackage>(LinkerRoot);
    Summary.PackageFlags = (Package ? (Package->PackageFlags & ~0x20) : 0) | InFlags;
    ArIsSaving = 1;
    ArUnknown16 = (InFlags >> 5) & 1;
    ArIsPersistent = 1;
    ArForEdit = 0;
    ArForClient = 1;
    ArForServer = 1;
    ObjectIndices.AddZeroed(GObjObjects.Num());
    NameIndices.AddZeroed(FName::GetMaxNames());
    Success = 1;
}

// 0x000271ec
void ULinkerSave::Destroy()
{
    delete Saver;
    Saver = nullptr;
    ULinker::Destroy();
}

void ULinkerSave::Serialize(void* V, INT Length)
{
    Saver->Serialize(V, Length);
}

INT ULinkerSave::MapName(FName* Name)
{
    return NameIndices[Name->GetIndex()];
}

INT ULinkerSave::MapObject(UObject* Object)
{
    return Object ? ObjectIndices[Object->GetIndex()] : 0;
}

INT ULinkerSave::Tell()
{
    return Saver->Tell();
}

void ULinkerSave::Seek(INT Pos)
{
    Saver->Seek(Pos);
}

FArchive& ULinkerSave::operator<<(FName& Name)
{
    INT Index = MapName(&Name);
    return *this << AR_INDEX(Index);
}

FArchive& ULinkerSave::operator<<(UObject*& Object)
{
    INT Index = MapObject(Object);
    return *this << AR_INDEX(Index);
}

// 0x00029392
UBOOL UObject::SavePackage(UObject* InOuter, UObject* Base, DWORD TopLevelFlags, const TCHAR* Filename, FFeedbackContext* Error,
    ULinkerLoad* Conform, DWORD SaveFlags, DWORD MinFileSize)
{
    const DWORD StartCycles = appCycles();
    // port: phase times for the save log line
    DWORD PhaseCycles[6] = {};
    DWORD PhaseStart = StartCycles;
    const auto Phase = [&](INT Index) { const DWORD Now = appCycles(); PhaseCycles[Index] = Now - PhaseStart; PhaseStart = Now; };
    FGuid Guid;
    TArray<FGenerationInfo> Generations;
    if (Conform)
    {
        GLog->Logf(TEXT("Conformal save, relative to: %s, Generation %i"), *Conform->Filename, Conform->Summary.Generations.Num() + 1);
        Guid = Conform->Summary.Guid;
        Generations = Conform->Summary.Generations;
    }
    else
    {
        // the pc's (core.dll 0x10161ab0): a package saved without conforming gets a new identifier
        Guid = appCreateGuid();
    }
    if (Error)
        Error->BeginSlowTask(LocalizeProgress(TEXT("Saving"), TEXT("Engine")), 1);

    UBOOL bSuccess = 0;
    ULinkerSave* Linker = nullptr;
    // pc (core 0x101624f7), as the xbox: a save that fails, a file that cannot be opened for one, is a warning and
    // returns 0; the rest of the function still runs
    try
    {
        GPeriodicCallbacks.Tick();
        if (UPackage* Package = Cast<UPackage>(InOuter))
            Package->PackageFlags |= 1;

        Linker = new ULinkerSave(InOuter, Filename, SaveFlags);
        {
            FArchiveSaveTagExports Tagger(Linker);
            if (Base)
                Tagger.Process(Base);
            else if (SaveFlags & 0x20)
                TopLevelFlags |= 0x800;
            if (TopLevelFlags)
                for (INT i = 0; i < GObjObjects.Num(); i++)
                    if (GObjObjects[i] && (GObjObjects[i]->GetFlags() & TopLevelFlags))
                        Tagger.Process(GObjObjects[i]);
        }
        Phase(0);
        GPeriodicCallbacks.Tick();

        {
            FArchiveTagImports ImportTagger(Linker, nullptr);
            ImportTagger.Process(InOuter);
            for (INT i = 0; i < Linker->ExportMap.Num(); i++)
                FArchiveTagImports(Linker, Linker->ExportMap[i]._Object);
        }
        Phase(1);

        // names the file's tables need
        const auto TagName = [](FName Name) { FName::GetEntry(Name.GetIndex())->Flags |= 0x70010; };
        for (INT i = 0; i < GObjObjects.Num(); i++)
        {
            UObject* Object = GObjObjects[i];
            if (Object && (Object->GetFlags() & (RF_TagImp | RF_TagExp)))
            {
                TagName(Object->GetFName());
                if (Object->GetOuter())
                    TagName(Object->GetOuter()->GetFName());
                if (Object->GetFlags() & RF_TagImp)
                {
                    TagName(Object->GetClass()->GetFName());
                    TagName(Object->GetClass()->GetOuter()->GetFName());
                }
            }
        }
        GPeriodicCallbacks.Tick();

        Linker->Summary.Guid = Guid;
        Linker->Summary.Generations = Generations;
        FGenerationInfo NewGeneration;
        NewGeneration.ExportCount = 0;
        NewGeneration.NameCount = 0;
        Linker->Summary.Generations.AddItem(NewGeneration);
        FArchive& Saver = *Linker;
        Saver << Linker->Summary;

        for (INT i = 0; i < FName::GetMaxNames(); i++)
        {
            FNameEntry* Entry = FName::GetEntry(i);
            if (Entry && (Entry->Flags & RF_TagExp))
                Linker->NameMap.AddItem(FName(static_cast<EName>(i)));
        }
        Phase(2);
        GLog->Logf(TEXT("Saving %d exports, %d imports, %d names"), Linker->ExportMap.Num(), Linker->ImportMap.Num(), Linker->NameMap.Num());

        Linker->Summary.NameOffset = Saver.Tell();
        Linker->Summary.NameCount = Linker->NameMap.Num();
        for (INT i = 0; i < Linker->NameMap.Num(); i++)
        {
            Saver << *FName::GetEntry(Linker->NameMap[i].GetIndex());
            Linker->NameIndices[Linker->NameMap[i].GetIndex()] = i;
        }

        for (INT i = 0; i < Linker->ExportMap.Num(); i++)
            if (Linker->ExportMap[i]._Object)
                Linker->ObjectIndices[Linker->ExportMap[i]._Object->GetIndex()] = i + 1;
        for (INT i = 0; i < Linker->ImportMap.Num(); i++)
            Linker->ObjectIndices[Linker->ImportMap[i].XObject->GetIndex()] = -1 - i;
        GPeriodicCallbacks.Tick();

        Linker->Summary.ImportOffset = Saver.Tell();
        Linker->Summary.ImportCount = Linker->ImportMap.Num();
        for (INT i = 0; i < Linker->ImportMap.Num(); i++)
        {
            FObjectImport& Import = Linker->ImportMap[i];
            if (UObject* Outer = Import.XObject->GetOuter())
                Import.PackageIndex = Linker->ObjectIndices[Outer->GetIndex()];
            Saver << Import;
        }
        GPeriodicCallbacks.Tick();

        for (INT i = 0; i < Linker->ExportMap.Num(); i++)
        {
            FObjectExport& Export = Linker->ExportMap[i];
            if (!Export._Object)
                continue;
            if (!Export._Object->IsA(UClass::StaticClass()))
                Export.ClassIndex = Linker->ObjectIndices[Export._Object->GetClass()->GetIndex()];
            if (Export._Object->IsA(UStruct::StaticClass()))
                if (UStruct* Super = static_cast<UStruct*>(Export._Object)->SuperField)
                    Export.SuperIndex = Linker->ObjectIndices[Super->GetIndex()];
            if (Export._Object->GetOuter() != InOuter)
                Export.PackageIndex = Linker->ObjectIndices[Export._Object->GetOuter()->GetIndex()];
        }

        Linker->Summary.ExportOffset = Saver.Tell();
        Linker->Summary.ExportCount = Linker->ExportMap.Num();
        for (INT i = 0; i < Linker->ExportMap.Num(); i++)
            Saver << Linker->ExportMap[i];

        for (INT i = 0; i < Linker->ExportMap.Num(); i++)
        {
            FObjectExport& Export = Linker->ExportMap[i];
            if (!Export._Object)
                continue;
            if (Error)
                Error->StatusUpdatef(i, Linker->ExportMap.Num(), TEXT(""));
            GPeriodicCallbacks.Tick();
            Export.SerialOffset = Saver.Tell();
            Export._Object->Serialize(Saver);
            Export.SerialSize = Saver.Tell() - Export.SerialOffset;
        }

        Phase(3);
        if (MinFileSize)
        {
            BYTE Zero = 0;
            while (static_cast<DWORD>(Saver.Tell()) < MinFileSize)
                Saver.Serialize(&Zero, 1);
        }

        Saver.Seek(Linker->Summary.ExportOffset);
        for (INT i = 0; i < Linker->ExportMap.Num(); i++)
            Saver << Linker->ExportMap[i];

        if (SaveFlags & 0x20)
        {
            Linker->Summary.Guid.A ^= Linker->Summary.NameCount;
            Linker->Summary.Guid.B ^= Linker->Summary.ExportCount;
            Linker->Summary.Guid.C ^= Linker->Summary.ImportCount;
        }
        FGenerationInfo& Last = Linker->Summary.Generations.Last();
        Last.ExportCount = Linker->Summary.ExportCount;
        Last.NameCount = Linker->Summary.NameCount;

        Saver.Seek(0);
        Saver << Linker->Summary;
        bSuccess = 1;
    }
    catch (const TCHAR* Message)
    {
        if (Error)
            Error->Logf(NAME_Warning, TEXT("%s"), Message);
    }

    Phase(4);
    delete Linker;
    Phase(5);
    GLog->Logf(NAME_Log, TEXT("Save=%f"), (appCycles() - StartCycles) * GSecondsPerCycle * 1000.0);
    const auto Ms = [&](INT Index) { return PhaseCycles[Index] * GSecondsPerCycle * 1000.0; };
    GLog->Logf(TEXT("Save phases ms: tag exports %.0f, tag imports %.0f, names %.0f, tables and exports %.0f, rewrite %.0f, close %.0f"),
        Ms(0), Ms(1), Ms(2), Ms(3), Ms(4), Ms(5));
    if (!bSuccess)
        GFileManager->Delete(Filename, 0, 0);
    if (Error)
        Error->EndSlowTask();
    return bSuccess;
}
