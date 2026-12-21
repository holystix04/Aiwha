#if defined(_WIN32)
#include <malloc.h>
#else
#include <alloca.h>
#endif
#include <cstdarg>
#include <cstdio>

#include "Core.h"
#include "PortProfile.h"

TArray<UObject*>     GObjObjects;
TArray<ULinkerLoad*> GObjLoaders;
INT                  GObjBeginLoadCount;
INT                  GImportCount;
UBOOL                GIsLevelLoading;
// 0x00024de2, vtable 0x003b5274. live and peak object counts per class, started by STARTOBJECTPROFILE.
class FObjectProfiler
{
public:
    enum { MaxNodes = 3000 };

    struct FNode
    {
        UClass* Key;
        FName   Name;
        INT     Count;
        INT     Live;
        INT     Peak;
        FNode*  Next;
    };

    // 0x00023667. the list stays sorted by key. there is no check against MaxNodes, as on the xbox.
    void Add(UClass* Key, FName Name)
    {
        Total++;
        FNode* Prev = nullptr;
        FNode* Node = Head;
        while (Node && Node->Key < Key)
        {
            Prev = Node;
            Node = Node->Next;
        }
        if (Node && Node->Key == Key)
        {
            Node->Count++;
            Node->Live++;
            if (Node->Live > Node->Peak)
                Node->Peak = Node->Live;
            return;
        }
        // 0x00023009
        FNode* NewNode = &Nodes[Used++];
        NewNode->Key = Key;
        NewNode->Name = Name;
        NewNode->Count = 1;
        NewNode->Live = 1;
        NewNode->Peak = 1;
        NewNode->Next = Node;
        if (Prev)
            Prev->Next = NewNode;
        else
            Head = NewNode;
    }

    // 0x00023741. the node stays in the list when its count reaches zero.
    void Remove(UClass* Key)
    {
        FNode* Node = Head;
        while (Node && Node->Key < Key)
            Node = Node->Next;
        if (Node && Node->Key == Key)
            Node->Live--;
    }

    // 0x000254a5
    void Dump()
    {
        INT Remaining = 0;
        for (FNode* Node = Head; Node; Node = Node->Next)
        {
            Remaining += Node->Live;
            GLog->Logf(TEXT("%s %d %d %d"), *Node->Name, Node->Count, Node->Live, Node->Peak);
        }
        GLog->Logf(TEXT("Total # of objects remaining: %d"), Remaining);
        GLog->Logf(TEXT("Total # of objects: %d"), Total);
        GLog->Logf(TEXT("Total # types of objects: %d"), Used);
    }

    FNode  Nodes[MaxNodes];
    FNode* Head = nullptr;
    INT    Used = 0;
    INT    Total = 0;
};

FPeriodicCallbacks   GPeriodicCallbacks;
UBOOL                GIsGarbageCollecting;
UBOOL                GExitPurge;
FTransactionBase*    GUndo;
UObject*             GObjHash[OBJECT_HASH_BINS];
TArray<INT>          GObjAvailable;
TArray<UObject*>     GObjRoot;
UObject*             GObjTransientPkg;
INT                  GObjMaxIndex;
UBOOL                GCheckConflicts;
FObjectProfiler*     GObjProfiler;
UBOOL                GObjInitialized;
UObject*             GAutoRegister;
TArray<UObject*>     GObjRegistrants;
INT                  GObjRegisterCount;
FConfigCache*        GConfig;
UBOOL                GNoGC;
DOUBLE               GTime;
FExec*               GExec;
INT                  GGarbageRefCount;
TArray<FRegistryObjectInfo> GObjDrivers;
TArray<FPreferencesInfo>    GObjPreferences;
TCHAR                GCdPath[256];
TArray<UObject*>     GObjLoaded;
// set first thing in StaticInit and cleared while a package binds its native code; exact role unknown
UBOOL                GObjStaticInitStarted;
TMap<FName, FName>*  GObjPackageRemap;

// 0x00022c53
UObject::UObject()
{
}

// 0x0002b541
UObject::UObject(ENativeConstructor, UClass* InClass, const TCHAR* InName, const TCHAR* InPackageName, DWORD InFlags)
    : Index(INDEX_NONE)
    , HashNext(nullptr)
    , StateFrame(nullptr)
    , _Linker(nullptr)
    , Outer(nullptr)
    , ObjectFlags(InFlags | RF_Native)
    , Class(InClass)
{
    // until Register runs, the name and package are kept as raw strings
    *reinterpret_cast<const TCHAR**>(&Name) = InName;
    *static_cast<const TCHAR**>(static_cast<void*>(&Outer)) = InPackageName;

    _AutoRegisterNext = GAutoRegister;
    GAutoRegister = this;

    if (GObjInitialized && GetClass() == UObject::StaticClass())
        Register();
}

// 0x0002617d
UObject::~UObject()
{
    if (GObjProfiler)
        GObjProfiler->Remove(Class);

    if (Index != INDEX_NONE && GObjInitialized && !GIsCriticalError)
    {
        ConditionalDestroy();
        UnhashObject();
        GObjObjects[Index] = nullptr;
        GObjAvailable.AddItem(Index);
    }
    delete StateFrame;
}

// 0x00025344
void UObject::Destroy()
{
    SetFlags(RF_DebugDestroy);
    ExitProperties(reinterpret_cast<BYTE*>(this), GetClass());

    if (GObjInitialized && !GIsCriticalError)
        GLogDetail->Logf(NAME_DevKill, TEXT("Destroying %s"), GetFullName());

    SetLinker(nullptr, INDEX_NONE);
    // destroyed objects keep their outer's index here; what reads it is unknown
    _LinkerIndex = Outer ? Outer->Index : 0;
}

// 0x00022d6a
void UObject::ExitProperties(BYTE* Data, UClass* Class)
{
    for (UStruct* S = Class; S; S = S->GetInheritanceSuper())
    {
        for (UProperty* P = S->PropertyLink; P; P = static_cast<UProperty*>(P->Next))
        {
            if (P->PropertyFlags & CPF_NeedCtorLink)
                P->DestroyValue(Data + P->Offset);
        }
    }
}

// 0x00022c61
void UObject::DebugWindowSizeGet(INT& Width, INT& Height) const
{
    Width = 512;
    Height = 320;
}

// 0x00022c78
UBOOL UObject::IsRuntimeStatic()
{
    return (Class->ClassFlags & CLASS_RuntimeStatic) != 0;
}

// 0x00022c88
UBOOL UObject::ConditionalDestroy()
{
    if (Index == INDEX_NONE || (ObjectFlags & (RF_Destroyed | RF_NeedLoad)))
        return 0;

    ObjectFlags = (ObjectFlags & ~RF_DebugDestroy) | RF_Destroyed;
    Destroy();
    return 1;
}

// 0x00022cb1
void UObject::ConditionalRegister()
{
    if (Index == INDEX_NONE)
        Register();
}

// 0x00022cbd
void UObject::Modify()
{
    if (GUndo && (ObjectFlags & RF_Transactional))
        GUndo->SaveObject(this);
}

// 0x00022cd4
void UObject::InitExecution()
{
    delete StateFrame;
    StateFrame = new FStateFrame(this);
    ObjectFlags |= RF_HasStack;
}

// 0x00022e00
void UObject::ConditionalShutdownAfterError()
{
    if (!(ObjectFlags & RF_ErrorShutdown))
    {
        try
        {
            ObjectFlags |= RF_ErrorShutdown;
            ShutdownAfterError();
        }
        catch (...)
        {
            GLog->Logf(NAME_Exit, TEXT("Double fault in object ShutdownAfterError"));
        }
    }
}

// pc (core 0x10104ef0)
INT UObject::GetHighWatermark()
{
    return GObjMaxIndex;
}

// pc (core 0x10154a20): the error handlers call this before they exit
void UObject::StaticShutdownAfterError()
{
    static UBOOL Shutdown = 0;
    if (!GObjInitialized || Shutdown)
        return;
    Shutdown = 1;
    GLog->Logf(NAME_Exit, TEXT("Executing UObject::StaticShutdownAfterError"));
    for (INT i = 0; i < GObjObjects.Num(); i++)
        if (GObjObjects[i])
            GObjObjects[i]->ConditionalShutdownAfterError();
}

namespace
{
    // pc (core 0x10157700, 0x10157d50, 0x10158380): the first property of exactly that class with the name
    UProperty* FindNamedProperty(UObject* Object, UClass* PropertyClass, const FString& Name)
    {
        for (TFieldIterator<UProperty> It(Object->GetClass()); It; ++It)
            if (It->GetClass() == PropertyClass && !appStricmp(It->GetName(), *Name))
                return *It;
        return nullptr;
    }
}

UBOOL UObject::FindArrayProperty(FString Name, FArray** Array, INT* ElementSize)
{
    UArrayProperty* Property = static_cast<UArrayProperty*>(FindNamedProperty(this, UArrayProperty::StaticClass(), Name));
    if (!Property)
        return 0;
    *Array = reinterpret_cast<FArray*>(reinterpret_cast<BYTE*>(this) + Property->Offset);
    *ElementSize = Property->Inner->GetElementSize();
    return 1;
}

UBOOL UObject::FindFloatProperty(FString Name, FLOAT* Value)
{
    UProperty* Property = FindNamedProperty(this, UFloatProperty::StaticClass(), Name);
    if (!Property)
        return 0;
    *Value = *reinterpret_cast<FLOAT*>(reinterpret_cast<BYTE*>(this) + Property->Offset);
    return 1;
}

UBOOL UObject::FindFNameProperty(FString Name, FName* Value)
{
    UProperty* Property = FindNamedProperty(this, UNameProperty::StaticClass(), Name);
    if (!Property)
        return 0;
    *Value = *reinterpret_cast<FName*>(reinterpret_cast<BYTE*>(this) + Property->Offset);
    return 1;
}

// 0x00023042
UBOOL UStruct::IsChildOf(const UStruct* SomeBase) const
{
    for (const UStruct* Struct = this; Struct; Struct = Struct->SuperField)
    {
        if (Struct == SomeBase)
            return 1;
    }
    return 0;
}

// inlined at every use in the xbox build
UBOOL UObject::IsA(UClass* SomeBase) const
{
    return Class && Class->IsChildOf(SomeBase);
}

// 0x00025258. a member on the xbox, called on possibly null pointers; static here since a null this is undefined.
UBOOL UObject::IsValid(const UObject* Object)
{
    if (!Object)
    {
        GLog->Logf(NAME_Warning, TEXT("NULL object"));
        return 0;
    }
    if (Object->Index < 0 || Object->Index >= GObjObjects.Num())
    {
        GLog->Logf(NAME_Warning, TEXT("Invalid object index %i"), Object->Index);
        GLog->Logf(NAME_Warning, TEXT("This is: %s"), Object->GetFullName());
        return 0;
    }
    if (!GObjObjects[Object->Index])
    {
        GLog->Logf(NAME_Warning, TEXT("Empty slot %i"), Object->Index);
        GLog->Logf(NAME_Warning, TEXT("This is: %s"), Object->GetFullName());
        return 0;
    }
    if (GObjObjects[Object->Index] != Object)
    {
        GLog->Logf(NAME_Warning, TEXT("Other object in slot %i"), Object->Index);
        GLog->Logf(NAME_Warning, TEXT("This is: %s"), Object->GetFullName());
        GLog->Logf(NAME_Warning, TEXT("Other is: %s"), GObjObjects[Object->Index]->GetFullName());
        return 0;
    }
    return 1;
}

// 0x000230f9
UPackage* UObject::GetOutermostPackage() const
{
    const UObject* Top = this;
    while (Top->Outer)
        Top = Top->Outer;

    return Top->IsA(UPackage::StaticClass()) ? static_cast<UPackage*>(const_cast<UObject*>(Top)) : nullptr;
}

// 0x00023117
void UObject::PostEditChange()
{
    Modify();
    if (UPackage* Package = GetOutermostPackage())
        Package->bDirty = 1;
}

// 0x0002313a
void UObject::SetLinker(ULinkerLoad* Linker, INT LinkerIndex)
{
    if (_Linker)
        _Linker->ExportMap[_LinkerIndex]._Object = nullptr;

    _Linker = Linker;
    _LinkerIndex = LinkerIndex;

    if (_Linker && _LinkerIndex >= 0)
        _Linker->ExportMap[_LinkerIndex]._Object = this;
}

// 0x000231f2
ULinkerLoad* UObject::GetLoader(INT i)
{
    return GObjLoaders[i];
}

// 0x00023b3e
const TCHAR* UObject::GetName() const
{
    // unregistered native classes still hold their name as a raw string
    if (Index == INDEX_NONE)
        return *reinterpret_cast<const TCHAR* const*>(&Name);
    return *Name;
}

// 0x00023c26
const TCHAR* UObject::GetPathName(UObject* StopOuter, TCHAR* Str) const
{
    if (!Str)
        Str = appStaticString1024();

    if (this == StopOuter)
    {
        appStrcpy(Str, TEXT("None"));
        return Str;
    }

    *Str = 0;
    if (Outer != StopOuter && !GExitPurge)
    {
        Outer->GetPathName(StopOuter, Str);
        strcat(Str, TEXT("."));
    }
    strcat(Str, GetName());
    return Str;
}

// 0x00023c90
const TCHAR* UObject::GetFullName(TCHAR* Str) const
{
    // the xbox version also accepted a null this and printed "None"; callers here must check first
    if (!Str)
        Str = appStaticString1024();

    snprintf(Str, 1024, TEXT("%s "), Class->GetName());
    GetPathName(nullptr, Str + appStrlen(Str));
    return Str;
}

// 0x00023ce6
void UObject::ConditionalPostLoad()
{
    if (!(ObjectFlags & RF_NeedPostLoad))
        return;

    ObjectFlags &= ~(RF_NeedPostLoad | RF_DebugPostLoad);
    PostLoad();
    if (!(ObjectFlags & RF_DebugPostLoad))
        appErrorf(TEXT("%s failed to route PostLoad"), GetFullName());
}

// 0x00023d25
void UObject::Serialize(FArchive& Ar)
{
    SetFlags(RF_DebugSerialize);

    if (Class != UClass::StaticClass())
        Ar.Preload(Class);

    // archives that don't load or save (reference collectors) see the object's own links
    if (!Ar.IsLoading() && !Ar.IsSaving())
    {
        Ar << Name;
        Ar << Outer;
        Ar << reinterpret_cast<UObject*&>(Class);
        Ar << reinterpret_cast<UObject*&>(_Linker);
    }

    if (!Ar.IsTrans())
    {
        if (ObjectFlags & RF_HasStack)
        {
            if (!StateFrame)
                StateFrame = new FStateFrame(this);

            Ar << reinterpret_cast<UObject*&>(StateFrame->Node);
            Ar << reinterpret_cast<UObject*&>(StateFrame->StateNode);
            Ar.Serialize(&StateFrame->ProbeMask, sizeof(StateFrame->ProbeMask));
            if (Ar.Ver() < 156)
            {
                INT LatentAction = StateFrame->LatentAction;
                Ar.Serialize(&LatentAction, sizeof(LatentAction));
                StateFrame->LatentAction = static_cast<_WORD>(LatentAction);
            }
            else
            {
                Ar.Serialize(&StateFrame->LatentAction, sizeof(StateFrame->LatentAction));
            }

            if (StateFrame->Node)
            {
                Ar.Preload(StateFrame->Node);
                TArray<BYTE>& Script = StateFrame->Node->Script;
                INT Offset = StateFrame->Code ? static_cast<INT>(StateFrame->Code - Script.GetData()) : INDEX_NONE;
                Ar << AR_INDEX(Offset);
                if (Offset != INDEX_NONE && (Offset < 0 || Offset >= Script.Num()))
                    appErrorf(TEXT("%s: Offset mismatch: %i %i"), GetFullName(), Offset, Script.Num());
                StateFrame->Code = Offset != INDEX_NONE ? &Script[Offset] : nullptr;
            }
            else
            {
                StateFrame->Code = nullptr;
            }
        }
        else if (StateFrame)
        {
            delete StateFrame;
            StateFrame = nullptr;
        }
    }

    // script properties: binary for in-memory archives, tagged for files
    if (Class != UClass::StaticClass())
    {
        if ((!Ar.IsLoading() && !Ar.IsSaving()) || Ar.IsTrans())
            Class->SerializeBin(Ar, reinterpret_cast<BYTE*>(this), 0);
        else
            Class->SerializeTaggedProperties(Ar, reinterpret_cast<BYTE*>(this), Class->DefaultsClass, 1);
    }

    if (Ar.IsCountingMem())
    {
        if (!(ObjectFlags & RF_Native))
            Ar.CountBytes(this, Class->GetPropertiesSize());
        if (StateFrame)
            Ar.CountBytes(StateFrame, 0x28);
    }
}

// 0x0002452f
UObject* UObject::StaticFindObjectFast(UClass* ObjectClass, UObject* InOuter, FName ObjectName, UBOOL ExactClass)
{
    if (ObjectName == NAME_None)
        return nullptr;

    const UBOOL AnyOuter = InOuter == ANY_PACKAGE;
    if (AnyOuter)
        InOuter = nullptr;

    for (UObject* Hash = GObjHash[GetObjectHash(ObjectName)]; Hash; Hash = Hash->HashNext)
    {
        if (Hash->Name != ObjectName || (!AnyOuter && Hash->Outer != InOuter))
            continue;
        if (!ObjectClass)
            return Hash;
        if (ExactClass ? Hash->Class == ObjectClass : Hash->Class->IsChildOf(ObjectClass))
            return Hash;
    }
    return nullptr;
}

// 0x00024ba6
FName UObject::MakeUniqueObjectName(UClass* Class)
{
    TCHAR Base[NAME_SIZE];
    appStrcpy(Base, Class->GetName());

    // drop any trailing digits so names count from the class name
    TCHAR* End = Base + appStrlen(Base);
    while (End > Base && End[-1] >= '0' && End[-1] <= '9')
        End--;
    *End = 0;

    TCHAR Result[NAME_SIZE];
    do
    {
        TCHAR Number[32];
        snprintf(Number, sizeof(Number), TEXT("%i"), Class->ClassUnique++);
        // appStrncpy keeps MaxLen - 1 characters
        snprintf(Result, sizeof(Result), TEXT("%.*s%s"), NAME_SIZE - 2 - appStrlen(Number), Base, Number);
    } while (FName(Result, FNAME_Find) != NAME_None);

    return FName(Result, FNAME_Add);
}

// 0x00024c62
void UObject::HashObject()
{
    // unnamed objects all share one name, so they aren't worth hashing
    if (Name == NAME_InGameTempName)
        return;

    UObject*& Bucket = GObjHash[GetObjectHash(Name)];
    HashNext = Bucket;
    Bucket = this;
}

// 0x00024c9e
void UObject::UnhashObject()
{
    if (Name == NAME_InGameTempName)
        return;

    for (UObject** Hash = &GObjHash[GetObjectHash(Name)]; *Hash; )
    {
        if (*Hash == this)
            *Hash = HashNext;
        else
            Hash = &(*Hash)->HashNext;
    }
}

// 0x00025f70
void UObject::AddObject(INT InIndex)
{
    if (InIndex == INDEX_NONE)
    {
        if (GObjAvailable.Num())
        {
            InIndex = GObjAvailable.Pop();
        }
        else
        {
            InIndex = GObjObjects.AddItem(nullptr);
            if (GObjMaxIndex < GObjObjects.Num())
                GObjMaxIndex = GObjObjects.Num();
        }
    }
    GObjObjects[InIndex] = this;
    Index = InIndex;
    HashObject();
}

// 0x00025f20
void UObject::AddToRoot()
{
    GObjRoot.AddItem(this);
}

// 0x00028087
UObject* UObject::StaticAllocateObject(UClass* InClass, UObject* InOuter, FName InName, DWORD SetFlags, UObject* Template,
    FOutputDevice* Error, UObject* Ptr, UObject* SubobjectRoot)
{
    if (InOuter == reinterpret_cast<UObject*>(-1))
        InOuter = GObjTransientPkg;

    if (!InClass)
    {
        Error->Logf(TEXT("Empty class for object %s"), *InName);
        return nullptr;
    }
    // classes may still be unregistered while registration is running
    if (InClass->GetIndex() == INDEX_NONE && !GObjRegisterCount)
    {
        Error->Logf(TEXT("Unregistered class for %s"), *InName);
        return nullptr;
    }
    if (InClass->ClassFlags & CLASS_Abstract)
    {
        Error->Logf(LocalizeError(TEXT("Abstract"), TEXT("Core")), *InName, InClass->GetName());
        return nullptr;
    }
    if (!InOuter)
    {
        if (InClass != UPackage::StaticClass())
        {
            Error->Logf(LocalizeError(TEXT("NotPackaged"), TEXT("Core")), InClass->GetName(), *InName);
            return nullptr;
        }
    }
    else if (InClass->ClassWithin && !InOuter->IsA(InClass->ClassWithin))
    {
        Error->Logf(LocalizeError(TEXT("NotWithin"), TEXT("Core")), InClass->GetName(), *InName,
            InOuter->GetClass()->GetName(), InClass->ClassWithin->GetName());
        return nullptr;
    }

    if (InClass->ClassFlags & CLASS_Transient)
        SetFlags |= RF_Transient;

    if (InName == NAME_None)
        InName = (InClass->ClassFlags & CLASS_UniqueNames) ? MakeUniqueObjectName(InClass) : FName(NAME_InGameTempName);

    if (GCheckConflicts && InName != NAME_None)
    {
        for (UObject* Hash = GObjHash[GetObjectHash(InName)]; Hash; Hash = Hash->HashNext)
        {
            if (Hash->Name == InName && Hash->Outer == InOuter && Hash->Class != InClass)
                GLog->Logf(NAME_Log, TEXT("CONFLICT: %s - %s"), Hash->GetFullName(), InClass->GetName());
        }
    }

    // an object of the same name and outer gets replaced in place
    UObject* Obj = InName == NAME_InGameTempName ? nullptr : StaticFindObjectFast(InClass, InOuter, InName);
    UClass* Cls = Obj && Obj->IsA(UClass::StaticClass()) ? static_cast<UClass*>(Obj) : nullptr;

    INT Index = INDEX_NONE;
    UClass* ClassWithin = nullptr;
    DWORD ClassFlags = 0;
    INT NativePropertiesSize = 0;
    void (*ClassConstructor)(void*) = nullptr;
    FNativeEntry* NativeFunctionTable = nullptr;

    if (!Obj)
    {
        Obj = Ptr ? Ptr : static_cast<UObject*>(appMalloc(InClass->GetPropertiesSize()));
    }
    else
    {
        if (Obj->Class != InClass)
            appErrorf(LocalizeError(TEXT("NoReplace"), TEXT("Engine")), Obj->GetFullName(), InClass->GetName());

        SetFlags |= Obj->ObjectFlags & (RF_Native | RF_ErrorShutdown | 0x100);
        Index = Obj->Index;
        if (Cls)
        {
            ClassWithin = Cls->ClassWithin;
            ClassFlags = Cls->ClassFlags & CLASS_Abstract;
            NativePropertiesSize = Cls->NativePropertiesSize;
            ClassConstructor = Cls->ClassConstructor;
            NativeFunctionTable = Cls->NativeFunctionTable;
        }

        // destroy the old object in place but keep its vtable, then take back the index it released
        void* VTable = *reinterpret_cast<void**>(Obj);
        Obj->~UObject();
        *reinterpret_cast<void**>(Obj) = VTable;
        GObjAvailable.Pop();
    }

    Obj->Index = INDEX_NONE;
    Obj->_LinkerIndex = INDEX_NONE;
    Obj->HashNext = nullptr;
    Obj->StateFrame = nullptr;
    Obj->_Linker = nullptr;
    Obj->Outer = InOuter;
    Obj->ObjectFlags = SetFlags;
    Obj->Name = InName;
    Obj->Class = InClass;

    InitProperties(reinterpret_cast<BYTE*>(Obj), InClass->GetPropertiesSize(), InClass->DefaultsClass, reinterpret_cast<BYTE*>(Template),
        InClass->GetPropertiesSize(), (SetFlags & RF_NeedLoad) ? nullptr : Obj, SubobjectRoot);

    Obj->AddObject(Index);

    if (InClass->ClassFlags & CLASS_PerObjectConfig)
    {
        Obj->LoadConfig();
        Obj->LoadLocalized();
    }

    if (Cls)
    {
        Cls->ClassWithin = ClassWithin;
        Cls->ClassFlags |= ClassFlags;
        Cls->NativePropertiesSize = NativePropertiesSize;
        Cls->PropertiesSize = NativePropertiesSize;
        Cls->ClassConstructor = ClassConstructor;
        Cls->NativeFunctionTable = NativeFunctionTable;
    }

    if (GObjProfiler)
        GObjProfiler->Add(InClass, InClass->GetFName());

    return Obj;
}

// 0x000284a6
UObject* UObject::StaticConstructObject(UClass* InClass, UObject* InOuter, FName InName, DWORD SetFlags, UObject* Template,
    FOutputDevice* Error, UObject* SubobjectRoot)
{
    UObject* Result = StaticAllocateObject(InClass, InOuter, InName, SetFlags, Template, Error, nullptr, SubobjectRoot);
    if (Result)
        InClass->ClassConstructor(Result);
    return Result;
}

// 0x00029090
void UObject::StaticInit()
{
    GObjStaticInitStarted = 1;
    GCheckConflicts = ParseParam(appCmdLine(), TEXT("CONFLICTS"));
    GNoGC = ParseParam(appCmdLine(), TEXT("NOGC"));

    GObjObjects.Empty(30000);
    for (UObject*& Bucket : GObjHash)
        Bucket = nullptr;
    GObjInitialized = 1;

    ProcessRegistrants();

    // the package unowned objects go into
    UObject* Transient = StaticAllocateObject(UPackage::StaticClass(), nullptr, FName(TEXT("Transient"), FNAME_Add), 0, nullptr, GError);
    GObjTransientPkg = Transient ? ::new (Transient) UPackage : nullptr;
    GObjTransientPkg->AddToRoot();

    GObjPackageRemap = new TMap<FName, FName>;
    // pc (core 0x10161360): UnrealI becomes UnrealShare; the xbox has it the other way round. nothing reads the map.
    GObjPackageRemap->Set(FName(TEXT("UnrealI"), FNAME_Add), FName(TEXT("UnrealShare"), FNAME_Add));

    GLog->Logf(NAME_Init, TEXT("Object subsystem initialized"));
}

// walks references, clearing the marks on everything it reaches. the xbox's vtable is 0x003b52e0.
class FArchiveTagUsed : public FArchive
{
public:
    // 0x00025798. every object is marked unreachable and untraced, and every name unreachable.
    FArchiveTagUsed()
        : Context(nullptr)
    {
        GGarbageRefCount = 0;
        ArUnknown12 = 1;
        for (INT i = 0; i < GObjObjects.Num(); i++)
            if (GObjObjects[i])
                GObjObjects[i]->SetFlags(RF_Unreachable | RF_TagGarbage);
        for (INT i = 0; i < FName::GetMaxNames(); i++)
            if (FNameEntry* Entry = FName::GetEntry(i))
                Entry->Flags |= RF_Unreachable;
    }

    // 0x00025817. a reference to an object flagged 0x400 is cleared.
    FArchive& operator<<(UObject*& Object) override
    {
        GGarbageRefCount++;
        if (!Object)
            return *this;
        if (Object->GetFlags() & 0x400)
        {
            Object = nullptr;
            return *this;
        }
        if (!(Object->GetFlags() & RF_Unreachable))
            return *this;
        Object->ClearFlags(RF_Unreachable | RF_DebugSerialize);
        if (Object->GetFlags() & RF_TagGarbage)
        {
            UObject* OldContext = Context;
            Context = Object;
            Object->Serialize(*this);
            if (!(Object->GetFlags() & RF_DebugSerialize))
                GError->Logf(TEXT("%s failed to route Serialize"), Object->GetFullName());
            Context = OldContext;
        }
        return *this;
    }

    // 0x000258a4. both builds also log names flagged 0x80000000 with the context's name; nothing gives a name that flag.
    FArchive& operator<<(FName& Name) override
    {
        FName::GetEntry(Name.GetIndex())->Flags &= ~RF_Unreachable;
        return *this;
    }

    UObject* Context;
};

// 0x000253aa. only the engine's memory stats call this, to measure the object manager's tables.
void UObject::SerializeObjectTables(FArchive& Ar)
{
    Ar << GObjLoaded << GObjObjects << GObjAvailable << GObjLoaders << GObjRoot << GObjRegistrants;
    Ar << GObjTransientPkg;
    if (GObjProfiler)
        Ar.Serialize(GObjProfiler, sizeof(FObjectProfiler));
}

// 0x00025736. the root set, the config cache, then whatever carries any of KeepFlags and all of MustHave.
static void AddRoots(FArchive& Ar, DWORD KeepFlags, DWORD MustHave)
{
    Ar << GObjRoot;
    GConfig->Serialize(Ar);
    for (INT i = 0; i < GObjObjects.Num(); i++)
    {
        UObject* Object = GObjObjects[i];
        if (Object && (Object->GetFlags() & KeepFlags) && (Object->GetFlags() & MustHave) == MustHave)
            Ar << Object;
    }
}

void UObject::CollectGarbage(DWORD KeepFlags, UBOOL bOnlyFlagged)
{
    GLog->Logf(NAME_Log, TEXT("Collecting garbage"));
    FArchiveTagUsed TagUsed;
    AddRoots(TagUsed, KeepFlags, RF_TagGarbage);
    PurgeGarbage(bOnlyFlagged);
}

// 0x00027453
void UObject::StaticExit()
{
    GObjTransientPkg->RemoveFromRoot();

    // everything goes, natives included
    for (INT i = 0; i < GObjObjects.Num(); i++)
    {
        if (GObjObjects[i])
            GObjObjects[i]->SetFlags(RF_Unreachable | RF_TagGarbage);
    }
    for (INT i = 0; i < FName::GetMaxNames(); i++)
    {
        if (FNameEntry* Entry = FName::GetEntry(i))
            Entry->Flags |= RF_Unreachable;
    }
    GExitPurge = 1;
    PurgeGarbage();

    GObjObjects.Empty();
    GObjLoaded.Empty();
    GObjAvailable.Empty();
    GObjLoaders.Empty();
    GObjRoot.Empty();
    GObjRegistrants.Empty();
    GObjPreferences.Empty();
    GObjDrivers.Empty();

    delete GObjPackageRemap;
    GObjPackageRemap = nullptr;
    GObjInitialized = 0;
    GLog->Logf(NAME_Exit, TEXT("Object subsystem successfully closed."));
}

void UObject::CacheDrivers(UBOOL ForceRefresh)
{
    static TCHAR CachedLanguage[32];
    if (!ForceRefresh && !appStricmp(CachedLanguage, GetLanguage()))
        return;
    appStrcpy(CachedLanguage, GetLanguage());
    GObjPreferences.Empty();
    GObjDrivers.Empty();

    TCHAR Filename[256];
    TCHAR Section[0x7b0c];
    for (INT i = 0; i < GSys->Paths.Num(); i++)
    {
        appSprintf(Filename, TEXT("%s%s"), appBaseDir(), *GSys->Paths[i]);
        // the name part of the path is overwritten with each file in turn
        TCHAR* NamePart = appStrstr(Filename, TEXT("*."));
        if (!NamePart)
            continue;
        appSprintf(NamePart, TEXT("*.int"));
        const TArray<FString> Files = GFileManager->FindFiles(Filename, 1, 0);
        for (INT j = 0; j < Files.Num(); j++)
        {
            appSprintf(NamePart, TEXT("%s%s"), appBaseDir(), *Files[j]);
            TCHAR* Ext = NamePart + appStrlen(NamePart) - 4;
            appSprintf(Ext, TEXT(".%s"), GetLanguage());
            if (!GConfig->GetSection(TEXT("Public"), Section, ARRAY_COUNT(Section), NamePart))
            {
                appSprintf(Ext, TEXT(".int"));
                if (!GConfig->GetSection(TEXT("Public"), Section, ARRAY_COUNT(Section), NamePart))
                    continue;
            }
            // key=value strings, each with its terminator, ending on an empty string
            TCHAR* Line = Section;
            while (*Line)
            {
                TCHAR* Next = Line + appStrlen(Line) + 1;
                TCHAR* Equals = appStrstr(Line, TEXT("="));
                if (Equals)
                {
                    *Equals = 0;
                    TCHAR* Value = Equals + 1;
                    if (*Value == '(')
                    {
                        *Value = 0;
                        Value = Equals + 2;
                    }
                    if (*Value && Value[appStrlen(Value) - 1] == ')')
                        Value[appStrlen(Value) - 1] = 0;
                    if (!appStricmp(Line, TEXT("Object")))
                    {
                        FRegistryObjectInfo& Info = GObjDrivers[GObjDrivers.AddZeroed(1)];
                        Parse(Value, TEXT("Name="), Info.Object);
                        Parse(Value, TEXT("Class="), Info.Class);
                        Parse(Value, TEXT("MetaClass="), Info.MetaClass);
                        Parse(Value, TEXT("Description="), Info.Description);
                        Parse(Value, TEXT("Autodetect="), Info.Autodetect);
                    }
                    else if (!appStricmp(Line, TEXT("Preferences")))
                    {
                        FPreferencesInfo& Info = GObjPreferences[GObjPreferences.AddZeroed(1)];
                        Parse(Value, TEXT("Caption="), Info.Caption);
                        Parse(Value, TEXT("Parent="), Info.ParentCaption);
                        Parse(Value, TEXT("Class="), Info.Class);
                        Parse(Value, TEXT("Category="), Info.Category);
                        ParseBool(Value, TEXT("Immediate="), Info.Immediate);
                        FName::GetEntry(Info.Category.GetIndex())->Flags |= RF_Native;
                    }
                }
                Line = Next;
            }
        }
    }

    // each localized copy of Core is a language
    const TArray<FString> Languages = GFileManager->FindFiles(TEXT("Core.*"), 1, 0);
    for (INT i = 0; i < Languages.Num(); i++)
    {
        const INT Dot = Languages[i].InStr(TEXT("."), 1);
        if (Dot < 0)
            continue;
        const FString Ext = Languages[i].Mid(Dot);
        if (Ext != TEXT(".dll") && Ext != TEXT(".u") && Ext != TEXT(".ilk"))
        {
            FRegistryObjectInfo& Info = GObjDrivers[GObjDrivers.AddZeroed(1)];
            Info.Object = appStrstr(*Languages[i], TEXT(".")) + 1;
            Info.Class = TEXT("Class");
            Info.MetaClass = ULanguage::StaticClass()->GetPathName();
        }
    }
}

void UObject::GetRegistryObjects(TArray<FRegistryObjectInfo>& Results, UClass* Class, UClass* MetaClass, UBOOL ForceRefresh)
{
    CacheDrivers(ForceRefresh);
    const TCHAR* ClassName = Class->GetName();
    const FString MetaName = MetaClass ? MetaClass->GetPathName() : FString(TEXT(""));
    for (INT i = 0; i < GObjDrivers.Num(); i++)
        if (!appStricmp(*GObjDrivers[i].Class, ClassName) && !appStricmp(*GObjDrivers[i].MetaClass, *MetaName))
            Results.AddItem(GObjDrivers[i]);
}

// 0x000fa0c0 (TArray::RemoveItem on GObjRoot)
void UObject::RemoveFromRoot()
{
    for (INT i = 0; i < GObjRoot.Num(); i++)
    {
        if (GObjRoot[i] == this)
            GObjRoot.Remove(i--);
    }
}

// 0x000231fb
void UObject::PurgeGarbage(UBOOL OnlyFlagged)
{
    if (GNoGC)
    {
        GLog->Logf(NAME_Log, TEXT("Not purging garbage"));
        return;
    }
    GLog->Logf(NAME_Log, TEXT("Purging garbage"));
    GIsGarbageCollecting = 1;

    auto IsGarbage = [OnlyFlagged](const UObject* Obj, UBOOL AllowNative)
    {
        return Obj && (Obj->ObjectFlags & RF_Unreachable) && (!(Obj->ObjectFlags & RF_Native) || AllowNative)
            && (!OnlyFlagged || (Obj->ObjectFlags & RF_SourceModified));
    };

    // cut linkers loose from the objects about to go
    for (INT i = 0; i < GObjLoaders.Num(); i++)
    {
        ULinkerLoad* Linker = GObjLoaders[i];
        for (INT j = 0; j < Linker->ExportMap.Num(); j++)
        {
            if (IsGarbage(Linker->ExportMap[j]._Object, 0))
                Linker->DetachExport(j);
        }
        for (INT j = 0; j < Linker->ImportMap.Num(); j++)
        {
            FObjectImport& Import = Linker->ImportMap[j];
            if (IsGarbage(Import.XObject, 0))
            {
                Import.XObject = nullptr;
                Import.SourceLinker = nullptr;
                Import.SourceIndex = INDEX_NONE;
            }
        }
    }

    INT CountBefore = 0;
    INT CountPurged = 0;
    for (INT i = 0; i < GObjObjects.Num(); i++)
    {
        UObject* Obj = GObjObjects[i];
        if (Obj)
            CountBefore++;
        if (IsGarbage(Obj, GExitPurge))
        {
            Obj->ConditionalDestroy();
            CountPurged++;
        }
    }
    for (INT i = 0; i < GObjObjects.Num(); i++)
    {
        if (IsGarbage(GObjObjects[i], 0))
            delete GObjObjects[i];
    }
    GIsGarbageCollecting = 0;

    if (!OnlyFlagged)
    {
        for (INT i = 0; i < FName::GetMaxNames(); i++)
        {
            FNameEntry* Entry = FName::GetEntry(i);
            if (Entry && (Entry->Flags & RF_Unreachable) && !(Entry->Flags & RF_Native))
                FName::DeleteEntry(i);
        }
    }

    GLog->Logf(TEXT("Garbage: objects: %i->%i; refs: %i"), CountBefore, CountBefore - CountPurged, GGarbageRefCount);
}

// 0x00029b21
void UObject::Register()
{
    const TCHAR* InName = *reinterpret_cast<const TCHAR**>(&Name);
    const TCHAR* InPackageName = *static_cast<const TCHAR**>(static_cast<void*>(&Outer));

    FName(InPackageName, FNAME_Intrinsic);
    Outer = CreatePackage(nullptr, InPackageName);
    Name = FName(InName, FNAME_Intrinsic);
    _LinkerIndex = INDEX_NONE;

    if (!Outer)
        appErrorf(TEXT("Autoregistered object %s is unpackaged"), GetFullName());
    if (GetFName() == NAME_None)
        appErrorf(TEXT("Autoregistered object %s has invalid name"), GetFullName());
    if (StaticFindObjectFast(nullptr, Outer, GetFName()))
        appErrorf(TEXT("Autoregistered object %s already exists"), GetFullName());

    AddObject(INDEX_NONE);
}

// 0x00025b45
void UObject::ProcessRegistrants()
{
    // a registration can construct more native objects, so the list is only drained at the outermost call
    if (++GObjRegisterCount == 1)
    {
        for (; GAutoRegister; GAutoRegister = GAutoRegister->_AutoRegisterNext)
            GObjRegistrants.AddItem(GAutoRegister);
        GAutoRegister = nullptr;

        for (INT i = 0; i < GObjRegistrants.Num(); i++)
            GObjRegistrants[i]->ConditionalRegister();
        GObjRegistrants.Empty();
    }
    GObjRegisterCount--;
}

// 0x0002b5af
UClass* UObject::StaticLoadClass(UClass* BaseClass, UObject* InOuter, const TCHAR* InName, const TCHAR* Filename, DWORD LoadFlags, UPackageMap* Sandbox)
{
    FPortZoneIf PortZone(GIsRunning != 0, PZ_LoadObject);
    try
    {
        UClass* Class = static_cast<UClass*>(StaticLoadObject(UClass::StaticClass(), InOuter, InName, Filename, LoadFlags | LOAD_Throw, Sandbox));
        if (Class && !Class->IsChildOf(BaseClass))
            appThrowf(LocalizeError(TEXT("LoadClassMismatch"), TEXT("Core")), Class->GetFullName(), BaseClass->GetFullName());
        return Class;
    }
    catch (const TCHAR* Error)
    {
        SafeLoadError(LoadFlags, Error, Error);
        return nullptr;
    }
}

// 0x00022f2e
void SafeLoadError(DWORD LoadFlags, const TCHAR* Error, const TCHAR* Fmt, ...)
{
    TCHAR Message[4096];
    va_list Args;
    va_start(Args, Fmt);
    vsnprintf(Message, sizeof(Message), Fmt, Args);
    va_end(Args);
    if (!(LoadFlags & LOAD_NoThrow))
        GLog->Logf(NAME_Warning, TEXT("%s"), Message);
    if (LoadFlags & LOAD_Throw)
        appThrowf(TEXT("%s"), Error);
    if (LoadFlags & LOAD_NoFail)
        GError->Logf(TEXT("%s"), Message);
    if (!(LoadFlags & LOAD_Unknown2))
        GWarn->Logf(TEXT("%s"), Message);
}

// 0x0002b11b
UObject* UObject::StaticLoadObject(UClass* ObjectClass, UObject* InOuter, const TCHAR* InName, const TCHAR* Filename, DWORD LoadFlags, UPackageMap* Sandbox)
{
    FPortZoneIf PortZone(GIsRunning != 0, PZ_LoadObject);
    if (!InOuter && Filename)
        InOuter = StaticFindObject(UPackage::StaticClass(), nullptr, Filename);

    ResolveName(InOuter, InName, 1, 1);
    UObject* Result = StaticFindObject(ObjectClass, InOuter, InName);
    if (Result && (Result->GetFlags() & (RF_NeedLoad | RF_WasLoaded)))
        return Result;

    BeginLoad();
    Result = nullptr;
    try
    {
        UObject* TopOuter = InOuter;
        while (TopOuter && TopOuter->GetOuter())
            TopOuter = TopOuter->GetOuter();

        if (!(LoadFlags & LOAD_NoFiles))
        {
            // inside a nested load, the newest loader of a flagged package gets the first try
            if (InOuter && !(LoadFlags & LOAD_Verify) && GObjBeginLoadCount > 1)
            {
                for (INT i = GObjLoaders.Num() - 1; i >= 0; i--)
                {
                    ULinkerLoad* Linker = GetLoader(i);
                    if (Linker->ArUnknown16)
                    {
                        Result = Linker->Create(ObjectClass, FName(InName, FNAME_Add), InOuter, LoadFlags, 0);
                        break;
                    }
                }
            }

            if (!Result)
            {
                if (ULinkerLoad* Linker = GetPackageLinker(TopOuter, Filename, LoadFlags | LOAD_AllowDll, Sandbox, nullptr))
                {
                    const INT LoadedCount = GObjLoaded.Num();
                    // no outer here, so a name finds its export inside any group
                    Result = Linker->Create(ObjectClass, FName(InName, FNAME_Add), nullptr, LoadFlags, 0);
                    if (Result && !(LoadFlags & LOAD_Verify))
                    {
                        if (GObjBeginLoadCount == 1 && GObjLoaded.Num() > LoadedCount)
                            GLog->Logf(NAME_Warning, TEXT("Dynamic load %s"), Result->GetPathName());
                        if (Linker->ArUnknown16)
                            Linker->LoadAllObjects();
                    }
                }
            }
        }

        if (!Result)
        {
            Result = StaticFindObject(ObjectClass, InOuter, InName);
            if (!Result && !(LoadFlags & LOAD_NoThrow))
                appThrowf(LocalizeError(TEXT("ObjectNotFound"), TEXT("Core")), ObjectClass->GetName(), InOuter ? InOuter->GetPathName() : TEXT("None"), InName);
        }

        EndLoad();
    }
    catch (const TCHAR* Error)
    {
        EndLoad();
        SafeLoadError(LoadFlags, Error, LocalizeError(TEXT("FailedLoadObject"), TEXT("Core")), ObjectClass->GetName(),
            InOuter ? InOuter->GetPathName() : TEXT("None"), InName, Error);
    }
    return Result;
}

// 0x0002b3a3. errors are reported as FailedLoadPackage, and passed on unless the flags ask for quiet.
UPackage* UObject::LoadPackage(UObject* InOuter, const TCHAR* Filename, DWORD LoadFlags)
{
    UPackage* Result = nullptr;
    // the xbox assigns over the "package " prefix rather than appending to it
    FString Context(TEXT("package "));
    if (InOuter)
        Context = InOuter->GetPathName();
    else if (Filename && *Filename)
        Context = Filename;
    BeginLoad(Context);
    try
    {
        if (!(LoadFlags & (LOAD_NoThrow | LOAD_Quiet)))
            LoadFlags |= LOAD_Throw;

        if (ULinkerLoad* Linker = GetPackageLinker(InOuter, Filename, LoadFlags, nullptr, nullptr))
        {
            if (Filename && *Filename)
                Result = static_cast<UPackage*>(StaticFindObject(UPackage::StaticClass(), nullptr, Filename));
            if (!Result && Linker->LinkerRoot && Linker->LinkerRoot->IsA(UPackage::StaticClass()))
                Result = static_cast<UPackage*>(Linker->LinkerRoot);
            // a package with bDirty set is not loaded again
            if (Result && !Result->GetOutermostPackage()->bDirty && !(LoadFlags & LOAD_Verify))
                Linker->LoadAllObjects();
        }
        else if (!(LoadFlags & LOAD_Verify))
        {
            if (InOuter)
                Result = InOuter->IsA(UPackage::StaticClass()) ? static_cast<UPackage*>(InOuter) : nullptr;
            else
                Result = CreatePackage(nullptr, Filename);
        }

        EndLoad();
        if ((LoadFlags & LOAD_Quiet) && Result)
            Result->GetOutermostPackage()->bDirty = 1;
    }
    catch (const TCHAR* Error)
    {
        EndLoad();
        SafeLoadError(LoadFlags, Error, LocalizeError(TEXT("FailedLoadPackage"), TEXT("Core")), Error);
        Result = nullptr;
    }
    return Result;
}

// 0x000251ba
void UObject::Rename(const TCHAR* InName, UObject* NewOuter)
{
    const FName NewName = InName ? FName(InName, FNAME_Add) : MakeUniqueObjectName(Class);
    UnhashObject();
    if (Name != NewName)
        GLogDetail->Logf(TEXT("Renaming %s to %s"), *Name, *NewName);
    Name = NewName;
    if (NewOuter)
        Outer = NewOuter;
    HashObject();
}

// 0x0002921a
UBOOL UObject::ResolveName(UObject*& InPackage, const TCHAR*& InName, UBOOL Create, UBOOL Throw)
{
    // ini:Section.Key and usr:Section.Key read the real name from System.ini or User.ini
    const UBOOL IsIni = !appStrnicmp(InName, TEXT("ini:"), 4);
    const UBOOL IsUsr = !appStrnicmp(InName, TEXT("usr:"), 4);
    if ((IsIni || IsUsr) && appStrlen(InName) < 1024 && appStrstr(InName, TEXT(".")))
    {
        TCHAR Temp[256];
        appStrncpy(Temp, InName + 4, ARRAY_COUNT(Temp));
        TCHAR* Key = Temp;
        while (appStrstr(Key, TEXT(".")))
            Key = appStrstr(Key, TEXT(".")) + 1;
        Key[-1] = 0;

        const TCHAR* Found = GConfig->GetStr(Temp, Key, IsIni ? TEXT("System") : TEXT("User"));
        if (!Found)
        {
            if (Throw)
                appThrowf(LocalizeError(TEXT("ConfigNotFound"), TEXT("Core")), InName);
            return 0;
        }
        InName = Found;
    }

    // each dotted prefix is a package, created or found
    while (const TCHAR* Dot = appStrstr(InName, TEXT(".")))
    {
        TCHAR PartialName[256];
        appStrncpy(PartialName, InName, ARRAY_COUNT(PartialName));
        *appStrstr(PartialName, TEXT(".")) = 0;

        if (Create)
        {
            InPackage = CreatePackage(InPackage, PartialName);
        }
        else
        {
            UObject* NewPackage = StaticFindObject(UPackage::StaticClass(), InPackage, PartialName);
            if (!NewPackage)
                NewPackage = StaticFindObject(UObject::StaticClass(), InPackage, PartialName);
            if (!NewPackage)
                return 0;
            InPackage = NewPackage;
        }
        InName = Dot + 1;
    }
    return 1;
}

// 0x00024698
UObject* UObject::StaticFindObjectChecked(UClass* ObjectClass, UObject* InOuter, const TCHAR* Name, UBOOL ExactClass)
{
    UObject* Result = StaticFindObject(ObjectClass, InOuter, Name, ExactClass);
    if (!Result)
    {
        const TCHAR* OuterName = InOuter == ANY_PACKAGE ? TEXT("Any") : InOuter ? InOuter->GetName() : TEXT("None");
        GError->Logf(LocalizeError(TEXT("ObjectNotFound"), TEXT("Core")), ObjectClass->GetName(), OuterName, Name);
    }
    return Result;
}

// 0x000245c9
UObject* UObject::StaticFindObject(UClass* ObjectClass, UObject* InObjectPackage, const TCHAR* OrigInName, UBOOL ExactClass)
{
    FPortZoneIf PortZone(GIsRunning != 0, PZ_FindObject);
    const UBOOL AnyPackage = InObjectPackage == ANY_PACKAGE;
    UObject* Package = AnyPackage ? nullptr : InObjectPackage;
    const TCHAR* InName = OrigInName;
    if (!ResolveName(Package, InName, 0, 0))
        return nullptr;

    const FName ObjectName(InName, FNAME_Find);
    if (ObjectName == NAME_None)
        return nullptr;

    for (UObject* Hash = GObjHash[GetObjectHash(ObjectName)]; Hash; Hash = Hash->HashNext)
    {
        if (Hash->Name != ObjectName)
            continue;
        if (!(!Package && AnyPackage) && Hash->Outer != Package)
        {
            // any package with a named package: the object may sit in a group under it
            if (!AnyPackage || !Package)
                continue;
            UObject* Outer = Hash->Outer;
            while (Outer && Outer != Package)
                Outer = Outer->GetOuter();
            if (!Outer)
                continue;
        }
        if (!ObjectClass)
            return Hash;
        if (ExactClass ? Hash->Class == ObjectClass : Hash->Class->IsChildOf(ObjectClass))
            return Hash;
    }
    return nullptr;
}

// 0x000291c4
UPackage* UObject::CreatePackage(UObject* InOuter, const TCHAR* InName)
{
    ResolveName(InOuter, InName, 1, 0);
    UPackage* Result = static_cast<UPackage*>(StaticFindObject(UPackage::StaticClass(), InOuter, InName));
    if (!Result)
    {
        Result = new(InOuter, FName(InName, FNAME_Add), RF_Public) UPackage;
    }
    return Result;
}

// 0x000267e3
UPackage::UPackage()
    : DllHandle(nullptr)
    , AttemptedBind(0)
    , PackageFlags(0)
    , bDirty(0)
{
    BindPackage();
}

// 0x00025c10
void UPackage::BindPackage()
{
    if (DllHandle || GetOuter() || AttemptedBind)
        return;

    TCHAR Filename[256];
    appSprintf(Filename, TEXT("%s%s"), appBaseDir(), GetName());
    AttemptedBind = 1;
    GObjStaticInitStarted = 0;
    DllHandle = appGetDllHandle(Filename);
    GObjStaticInitStarted = 1;
    if (DllHandle)
        ProcessRegistrants();
}

// 0x000997ac
void UStruct::AddCppProperty(UProperty* Property)
{
    Property->Next = Children;
    Children = Property;
}

void UField::AddCppProperty(UProperty* Property)
{
    appErrorf(TEXT("UField::AddCppProperty"));
}

// 0x00099768
UClass* UField::GetOwnerClass()
{
    UObject* Obj = this;
    while (Obj->GetClass() != UClass::StaticClass())
        Obj = Obj->GetOuter();
    return static_cast<UClass*>(Obj);
}

INT UField::GetPropertiesSize()
{
    return 0;
}

// 0x0002697f
const TCHAR* UStruct::GetNameCPP()
{
    TCHAR* Result = appStaticString1024();
    snprintf(Result, 1024, TEXT("F%s"), GetName());
    return Result;
}

// 0x00026b19
const TCHAR* UClass::GetNameCPP()
{
    TCHAR* Result = appStaticString1024();
    UClass* Class = this;
    while (Class && appStricmp(Class->GetName(), TEXT("Actor")))
        Class = Class->GetSuperClass();
    appSprintf(Result, TEXT("%s%s"), Class ? TEXT("A") : TEXT("U"), GetName());
    return Result;
}

// 0x00024cde
void UTextBuffer::Serialize(FArchive& Ar)
{
    UObject::Serialize(Ar);
    Ar << Pos << Top << Text;
}

// 0x000bd659
UBOOL UObject::IsInState(FName StateName)
{
    if (StateFrame)
    {
        for (UState* State = StateFrame->StateNode; State; State = static_cast<UState*>(State->SuperField))
        {
            if (State->GetFName() == StateName)
                return 1;
        }
    }
    return 0;
}

// 0x000bd85e
UBOOL UObject::GotoLabel(FName Label)
{
    if (!StateFrame)
        return 0;

    StateFrame->LatentAction = 0;
    if (Label != NAME_None)
    {
        for (UState* State = StateFrame->StateNode; State; State = static_cast<UState*>(State->SuperField))
        {
            if (State->LabelTableOffset == 0xFFFF || !State->Script.Num())
                continue;

            // entries are a 4 byte name index and a code offset (see ReadScriptName)
            for (const BYTE* Entry = &State->Script[State->LabelTableOffset]; ReadScriptName(Entry) != NAME_None; Entry += 8)
            {
                if (ReadScriptName(Entry) == Label)
                {
                    INT iCode;
                    memcpy(&iCode, Entry + 4, sizeof(iCode));
                    StateFrame->Node = State;
                    StateFrame->Code = &State->Script[iCode];
                    return 1;
                }
            }
        }
    }
    StateFrame->Code = nullptr;
    return 0;
}

// 0x000997a7
void UField::Register()
{
    UObject::Register();
}

// 0x0009977a
void UField::PostLoad()
{
    UObject::PostLoad();
    Bind();
}

// 0x000997bc
void UStruct::Register()
{
    UField::Register();
    if (SuperField)
        SuperField->ConditionalRegister();
    FriendlyName = GetFName();
}

// 0x0009982f
void UStruct::PostLoad()
{
    UField::PostLoad();
}

// 0x000be9d1. calls the delegate's function, or the object's own DelegateName when the delegate is unset or its
// object is being destroyed.
void UObject::ProcessDelegate(FName DelegateName, FScriptDelegate* Delegate, void* Parms, void* Result)
{
    if (Delegate->Object)
    {
        if (Delegate->Object->IsPendingKill())
        {
            Delegate->Object = nullptr;
            Delegate->FunctionName = NAME_None;
        }
        if (Delegate->Object)
        {
            Delegate->Object->ProcessEvent(Delegate->Object->FindFunctionChecked(Delegate->FunctionName), Parms, Result);
            return;
        }
    }
    ProcessEvent(FindFunctionChecked(DelegateName), Parms, Result);
}

// 0x0009a596. clears references to destroyed objects in every property that can hold one.
void UStruct::CleanupDestroyed(BYTE* Data)
{
    for (UStruct* S = this; S; S = S->GetInheritanceSuper())
    {
        for (UProperty* P = S->PropertyLink; P; P = static_cast<UProperty*>(P->Next))
        {
            if (P->PropertyFlags & CPF_HasObjectRef)
                P->CleanupDestroyed(Data + P->Offset);
        }
    }
}

// 0x000231b1. a state of the class, or of a parent, named StateName.
UState* UObject::FindState(FName StateName)
{
    UStruct* Found = FindFunction(StateName, 1);
    return Found && (Found->GetClass()->ClassFlags & CLASS_IsAUState) ? static_cast<UState*>(Found) : nullptr;
}

// whether calling the probe function ProbeName would do anything. inlined on the xbox.
UBOOL UObject::IsProbing(FName ProbeName)
{
    const INT Index = ProbeName.GetIndex();
    return Index < NAME_PROBEMIN || Index >= NAME_PROBEMAX || !StateFrame
        || (StateFrame->ProbeMask & (static_cast<QWORD>(1) << (Index - NAME_PROBEMIN)));
}

// 0x000bea8a. 'Auto' means the class's first auto state; a missing state leaves the object in no state.
// EndState and BeginState may switch state themselves, which preempts this switch.
EGotoState UObject::GotoState(FName NewState)
{
    if (!StateFrame)
        return GOTOSTATE_NotFound;

    StateFrame->LatentAction = 0;
    const FName OldStateName = StateFrame->StateNode != Class ? StateFrame->StateNode->GetFName() : FName(NAME_None);

    UState* StateNode = nullptr;
    if (NewState == NAME_Auto)
    {
        for (TFieldIterator<UState> It(GetClass()); It && !StateNode; ++It)
        {
            if (It->StateFlags & STATE_Auto)
                StateNode = *It;
        }
    }
    else
    {
        StateNode = FindState(NewState);
    }

    if (!StateNode)
    {
        NewState = NAME_None;
        StateNode = GetClass();
    }
    else if (NewState == NAME_Auto)
    {
        NewState = StateNode->GetFName();
    }

    if (OldStateName != NAME_None && NewState != OldStateName && IsProbing(FName(NAME_EndState)) && !(ObjectFlags & RF_InEndState))
    {
        ObjectFlags = (ObjectFlags & ~RF_StateChanged) | RF_InEndState;
        ProcessEvent(FindFunctionChecked(FName(NAME_EndState)), nullptr);
        ObjectFlags &= ~RF_InEndState;
        if (ObjectFlags & RF_StateChanged)
            return GOTOSTATE_Preempted;
    }

    StateFrame->Node = StateNode;
    StateFrame->StateNode = StateNode;
    StateFrame->Code = nullptr;
    StateFrame->ProbeMask = (GetClass()->ProbeMask | StateNode->ProbeMask) & StateNode->IgnoreMask;

    if (NewState == NAME_None)
        return GOTOSTATE_NotFound;

    if (NewState != OldStateName && IsProbing(FName(NAME_BeginState)))
    {
        ObjectFlags &= ~RF_StateChanged;
        ProcessEvent(FindFunctionChecked(FName(NAME_BeginState)), nullptr);
        if (ObjectFlags & RF_StateChanged)
            return GOTOSTATE_Preempted;
    }
    ObjectFlags |= RF_StateChanged;
    return GOTOSTATE_Success;
}

// 0x00026486
void UObject::LanguageChange()
{
    LoadLocalized();
}

// 0x000273dc. Class'Package.Name'
FString UObject::GetDescription() const
{
    return FString::Printf(TEXT("%s'%s'"), GetClass()->GetName(), GetPathName());
}

// 0x0002318f
UFunction* UObject::FindFunctionGlobal(FName InName, UBOOL Global)
{
    UStruct* Found = FindFunction(InName, Global);
    return Found && (Found->GetClass()->ClassFlags & CLASS_IsAUFunction) ? static_cast<UFunction*>(Found) : nullptr;
}

// 0x0002425a. runs an exec function typed at the console: its name, then each parameter as text. a first
// object parameter that Executor fits is given Executor instead.
UBOOL UObject::ScriptConsoleExec(const TCHAR* Str, FOutputDevice& Ar, UObject* Executor)
{
    if (!GIsScriptable)
        return 0;

    TCHAR MsgStr[64];
    if (!ParseToken(Str, MsgStr, ARRAY_COUNT(MsgStr), 1))
        return 0;
    const FName Message(MsgStr, FNAME_Find);
    if (Message == NAME_None)
        return 0;
    UFunction* Function = FindFunctionGlobal(Message);
    if (!Function || !(Function->FunctionFlags & FUNC_Exec))
        return 0;

    BYTE* Parms = Function->ParmsSize ? static_cast<BYTE*>(alloca(Function->ParmsSize)) : nullptr;
    if (Parms)
        memset(Parms, 0, Function->ParmsSize);

    UBOOL Call = 1;
    INT Count = 0;
    for (TFieldIterator<UProperty> It(Function); It && (It->PropertyFlags & (CPF_Parm | CPF_ReturnParm)) == CPF_Parm; ++It, Count++)
    {
        if (Count == 0 && Executor)
        {
            UObjectProperty* Op = Cast<UObjectProperty>(*It);
            if (Op && (Executor->IsA(Op->PropertyClass) || !Op->PropertyClass))
            {
                *reinterpret_cast<UObject**>(Parms + It->Offset) = Executor;
                continue;
            }
        }
        ParseNext(&Str);
        if (!*Str)
        {
            if (!(It->PropertyFlags & CPF_OptionalParm))
            {
                Ar.Logf(LocalizeError(TEXT("BadProperty"), TEXT("Core")), *Message, It->GetName());
                Call = 0;
            }
            break;
        }
        Str = It->ImportText(Str, Parms + It->Offset, 1);
        // port: an argument that does not parse ends the parsing, as a missing one does. the pc (0x10156e90) goes
        // on to the next parameter with a null text and crashes in ParseNext (viewclass Pawn maybe).
        if (!Str)
        {
            if (!(It->PropertyFlags & CPF_OptionalParm))
            {
                Ar.Logf(LocalizeError(TEXT("BadProperty"), TEXT("Core")), *Message, It->GetName());
                Call = 0;
            }
            break;
        }
    }

    if (Call)
        ProcessEvent(Function, Parms);
    for (TFieldIterator<UProperty> It(Function); It && (It->PropertyFlags & (CPF_Parm | CPF_ReturnParm)) == CPF_Parm; ++It)
        It->DestroyValue(Parms + It->Offset);
    return 1;
}

// 0x000259ab. text written to the buffer is appended, whatever its event.
void UTextBuffer::Serialize(const TCHAR* Data, EName Event)
{
    Text += Data;
}

// 0x0009a3f6
void UStruct::Destroy()
{
    Script.Empty();
    UObject::Destroy();
}

// 0x0009b29f
void UClass::Destroy()
{
    NetFields.Empty();
    if (Defaults.GetData())
        ExitProperties(Defaults.GetData(), this);
    Defaults.Empty();
    UState::Destroy();
}

// everything below is waiting to be decompiled

// 0x000278b5
void UObject::ParseParms(const TCHAR* Parms)
{
    if (!Parms)
        return;
    for (TFieldIterator<UProperty> It(GetClass()); It; ++It)
    {
        if (It->GetOuter() == UObject::StaticClass())
            continue;
        FString Value;
        if (Parse(Parms, *(FString(It->GetName()) + TEXT("=")), Value))
            It->ImportText(*Value, reinterpret_cast<BYTE*>(this) + It->Offset, 1);
    }
}

// 0x00023172
UBOOL UObject::IsDefaultValue(const FPropertyInstance& Property)
{
    return Property.Matches(GetClass()->GetDefaultObject(), this);
}

// 0x000b4071
BYTE* FPropertyInstance::GetAddress(void* Base) const
{
    BYTE* Result = static_cast<BYTE*>(Base);
    for (INT i = 0; i < NestedProperties.Num(); i++)
    {
        if (!Result)
            return nullptr;
        Result = NestedProperties[i].Property->GetAddress(Result, NestedProperties[i].ArrayIndex);
    }
    return Result;
}

// 0x000b4034
UProperty* FPropertyInstance::GetProperty() const
{
    const PropertyInfo& Last = NestedProperties[NestedProperties.Num() - 1];
    UArrayProperty* ArrayProperty = Cast<UArrayProperty>(Last.Property);
    if (ArrayProperty && Last.ArrayIndex >= 0)
        return ArrayProperty->Inner;
    return Last.Property;
}

// 0x000b40bc
UBOOL FPropertyInstance::Matches(void* A, void* B) const
{
    BYTE* AddressA = GetAddress(A);
    BYTE* AddressB = GetAddress(B);
    if (!AddressA)
    {
        if (!AddressB)
            return 1;
        return GetProperty()->Identical(AddressB, nullptr);
    }
    return GetProperty()->Identical(AddressA, AddressB);
}


// 0x00022fca
UObject* UObject::GetTransientPackage()
{
    return GObjTransientPkg;
}

// 0x00036c92
FPeriodicCallbacks::FPeriodicCallbacks()
    : LastTime(appSeconds())
    , Interval(0.0)
{
}

// 0x00036933
void FPeriodicCallbacks::Tick()
{
    const DOUBLE Now = appSeconds();
    if (LastTime > Now || Now - LastTime > Interval)
    {
        for (INT i = 0; i < Callbacks.Num(); i++)
            Callbacks[i]();
        LastTime = appSeconds();
    }
}

// 0x00035b40, pc (core 0x10104d00)
const TCHAR* FGuid::String() const
{
    TCHAR* Result = appStaticString1024();
    appSprintf(Result, TEXT("%08X%08X%08X%08X"), A, B, C, D);
    return Result;
}

// the current language's file extension
static TCHAR GLanguage[64] = TEXT("int");

// 0x00022fd5
const TCHAR* UObject::GetLanguage()
{
    return GLanguage;
}

// 0x00027387
void UObject::PostLoad()
{
    ObjectFlags |= RF_DebugPostLoad;
    // both builds (pc core 0x1015dbca): of the loaded objects only scripted prompt actions get their text by their own name
    if (Class && !appStricmp(Class->GetName(), TEXT("ACTION_ShowPrompt")))
        ObjectFlags |= RF_PerObjectLocalized;
    if (ObjectFlags & RF_PerObjectLocalized)
        LoadLocalized();
}

// 0x000366ae. looks Section.Key up in Package.LangExt, falling back to the int files.
const TCHAR* Localize(const TCHAR* Section, const TCHAR* Key, const TCHAR* Package, const TCHAR* LangExt, UBOOL Optional)
{
    TCHAR* Result = appStaticString1024();
    if (!GIsStarted || !GConfig)
        return Key;
    if (!LangExt)
        LangExt = UObject::GetLanguage();

    TCHAR Filename[256];
    appSprintf(Filename, TEXT("%s.%s"), Package, LangExt);
    if (GConfig->GetString(Section, Key, Result, 1024, Filename))
        return Result;

    while (appStricmp(LangExt, TEXT("int")))
    {
        LangExt = TEXT("int");
        appSprintf(Filename, TEXT("%s.%s"), Package, LangExt);
        if (GConfig->GetString(Section, Key, Result, 1024, Filename))
            return Result;
    }
    if (!Optional)
    {
        GLog->Logf(NAME_Localization, TEXT("No localization: %s.%s.%s (%s)"), Package, Section, Key, LangExt);
        appSprintf(Result, TEXT("<?%s?%s.%s.%s?>"), LangExt, Package, Section, Key);
    }
    return Result;
}

// 0x000367d1
const TCHAR* LocalizeError(const TCHAR* Key, const TCHAR* Package, const TCHAR* LangExt)
{
    return Localize(TEXT("Errors"), Key, Package, LangExt, 0);
}

// 0x000259ba
void UObject::SetLanguage(const TCHAR* LanguageExt)
{
    if (!appStricmp(LanguageExt, GLanguage))
        return;

    appStrcpy(GLanguage, LanguageExt);
    appStrcpy(GNone, LocalizeGeneral(TEXT("None"), TEXT("Core")));
    appStrcpy(GTrue, LocalizeGeneral(TEXT("True"), TEXT("Core")));
    appStrcpy(GFalse, LocalizeGeneral(TEXT("False"), TEXT("Core")));
    appStrcpy(GYes, LocalizeGeneral(TEXT("Yes"), TEXT("Core")));
    appStrcpy(GNo, LocalizeGeneral(TEXT("No"), TEXT("Core")));

    for (INT i = 0; i < GObjObjects.Num(); i++)
    {
        if (GObjObjects[i])
            GObjObjects[i]->LanguageChange();
    }
}

// 0x00024a0c
void UObject::ResetLoaders(UObject* Pkg, UBOOL DynamicOnly, UBOOL ForceLazyLoad)
{
    for (INT i = GObjLoaders.Num() - 1; i >= 0; i--)
    {
        ULinkerLoad* Linker = GetLoader(i);
        if (Pkg && Linker->LinkerRoot != Pkg)
        {
            // other linkers forget imports that resolved through Pkg's linker
            for (INT j = 0; j < Linker->ImportMap.Num(); j++)
            {
                FObjectImport& Import = Linker->ImportMap[j];
                if (Import.SourceLinker && Import.SourceLinker->LinkerRoot == Pkg)
                {
                    Import.SourceLinker = nullptr;
                    Import.SourceIndex = INDEX_NONE;
                }
            }
        }
        else if (DynamicOnly)
        {
            for (INT j = 0; j < Linker->ExportMap.Num(); j++)
            {
                UObject* Object = Linker->ExportMap[j]._Object;
                if (Object && !Object->IsRuntimeStatic())
                    Linker->DetachExport(j);
            }
        }
        else if (ForceLazyLoad)
        {
            Linker->DetachAllLazyLoaders(1);
        }
    }

    if (!DynamicOnly)
    {
        for (INT i = GObjLoaders.Num() - 1; i >= 0; i--)
        {
            ULinkerLoad* Linker = GetLoader(i);
            if ((!Pkg || Linker->LinkerRoot == Pkg) && Linker)
                delete Linker;
        }
    }
}

// 0x000277f7. a non-empty context names a slow task shown while the outermost load runs.
void UObject::BeginLoad(const FString& Context)
{
    if (++GObjBeginLoadCount == 1 && Context.Len())
        GWarn->BeginSlowTask(*(FString(TEXT("Loading ")) + Context), 0);
}

// 0x00025530
void UObject::EndLoad()
{
    if (GObjBeginLoadCount == 1 && GObjLoaded.Num())
    {
        // an error while finishing the load is fatal
        try
        {
            // preloading can create more exports, so repeat until a pass loads nothing
            INT Done = 0;
            for (;;)
            {
                INT Count = 0;
                for (INT i = 0; i < GObjLoaders.Num(); i++)
                {
                    ULinkerLoad* Linker = GetLoader(i);
                    for (INT j = 0; j < Linker->ExportMap.Num(); j++)
                    {
                        UObject* Object = Linker->ExportMap[j]._Object;
                        if (Object && (Object->GetFlags() & RF_NeedLoad))
                        {
                            GWarn->StatusUpdatef(Done + Count, GObjLoaded.Num() + 32, nullptr);
                            Count++;
                            Linker->Preload(Object);
                        }
                    }
                }
                if (!Count)
                    break;
                Done += Count;
            }

            for (INT i = 0; i < GObjLoaded.Num(); i++)
                GObjLoaded[i]->ConditionalPostLoad();

            GObjLoaded.Empty();
            GImportCount = 0;
        }
        catch (const TCHAR* Error)
        {
            GError->Logf(Error);
        }
    }

    if (--GObjBeginLoadCount == 0)
        GWarn->EndSlowTask();
}

UBOOL ParseObject(const TCHAR* Stream, const TCHAR* Match, UClass* Class, UObject*& DestRes, UObject* InParent)
{
    TCHAR TempStr[256];
    if (!Parse(Stream, Match, TempStr, 64))
        return 0;
    if (!appStricmp(TempStr, TEXT("NONE")))
    {
        DestRes = nullptr;
        return 1;
    }
    UObject* Res = UObject::StaticFindObject(Class, InParent, TempStr);
    if (!Res)
        return 0;
    DestRes = Res;
    return 1;
}

void UObject::GlobalSetProperty(const TCHAR* Value, UClass* Class, UProperty* Property, INT Offset, UBOOL Immediate)
{
    if (Immediate)
    {
        for (INT i = 0; i < GObjObjects.Num(); i++)
        {
            UObject* Obj = GObjObjects[i];
            if (Obj && (Obj->IsA(Class) || !Class))
            {
                Property->ImportText(Value, reinterpret_cast<BYTE*>(Obj) + Offset, 1);
                Obj->PostEditChange();
            }
        }
    }
    Property->ImportText(Value, reinterpret_cast<BYTE*>(Class->GetDefaultObject()) + Offset, 1);
    Class->GetDefaultObject()->SaveConfig(CPF_Config, nullptr, nullptr);
}

namespace
{
    // copy of the class in UnGame.cpp, which is private to that file.
    // 0x00023b56. the xbox asks its allocator for each block's real size; here the requested size is all there is.
    class FArchiveCountMem : public FArchive
    {
    public:
        // counting, with the object kept for the render resources that ask for it (pc 0x10105060, the xbox's slot 0x60)
        explicit FArchiveCountMem(UObject* InObject)
            : Object(InObject)
        {
            ArIsCountingMem = 1;
            Object->Serialize(*this);
        }

        UObject* GetResourceObject() override { return Object; }

        // 0x00023bb2
        void CountBytes(void* Data, DWORD Max) override
        {
            if (Data)
                Add(Total, FMemCount{ Max, Max, Max });
        }

        // 0x00023bdd
        void CountBytes(char Category, const FMemCount& Count) override
        {
            Add(Category ? Find(Category) : Total, Count);
        }

        // 0x000235fb. overflow goes to a shared slot, as on the xbox.
        FMemCount& Find(char Category)
        {
            for (INT i = 0; i < NumCategories; i++)
                if (Categories[i] == Category)
                    return Counts[i];
            if (NumCategories < 6)
            {
                Categories[NumCategories] = Category;
                return Counts[NumCategories++];
            }
            static FMemCount Overflow;
            Overflow = FMemCount{ 0, 0, 0 };
            return Overflow;
        }

        // 0x00035c11. the total plus every category, each category adding one to Num.
        FMemCount Sum() const
        {
            FMemCount Result = Total;
            for (INT i = 0; i < NumCategories; i++)
            {
                // 0x0001100d
                Result.Num += 1;
                Result.Slack += Counts[i].Slack;
                Result.Max += Counts[i].Max ? Counts[i].Max : Counts[i].Slack;
            }
            return Result;
        }

        static void Add(FMemCount& To, const FMemCount& Count)
        {
            To.Num += Count.Num;
            To.Max += Count.Max;
            To.Slack += Count.Slack;
        }

        UObject*  Object;
        FMemCount Total{};
        INT       NumCategories = 0;
        char      Categories[6]{};
        FMemCount Counts[6]{};
    };

    // one row of OBJ MEM, in bytes
    struct FObjMemRow
    {
        DWORD    Total;
        DWORD    Res;
        DWORD    Waste;
        UObject* Object;

        // 0x000249b6
        void Add(FArchiveCountMem& Count)
        {
            const FMemCount Sum = Count.Sum();
            Total += Sum.Max;
            Res += Count.Find('R').Max;
            Waste += Sum.Slack - Sum.Max;
        }
    };

    // the comparison of 0x00023976, sorted by 0x00025074: largest first, then highest index first
    int CompareObjMemRows(const void* A, const void* B)
    {
        const FObjMemRow& RowA = *static_cast<const FObjMemRow*>(A);
        const FObjMemRow& RowB = *static_cast<const FObjMemRow*>(B);
        INT Result = static_cast<INT>(RowB.Total - RowA.Total);
        if (Result == 0)
            Result = RowB.Object->GetIndex() - RowA.Object->GetIndex();
        return Result;
    }

    // vtable 0x003b4f18. logs what Source refers to outside Outer and the excluded packages.
    class FArchiveShowReferences : public FArchive
    {
    public:
        // 0x00022e58
        FArchiveShowReferences(FOutputDevice& InAr, UObject* InOuter, UObject* InSource, TArray<UObject*>& InExclude)
            : Ar(InAr), Outer(InOuter), Source(InSource), Exclude(InExclude)
        {
            Source->Serialize(*this);
        }

        // 0x00024918
        FArchive& operator<<(UObject*& Object) override
        {
            if (Object && Object->GetOuter() != Outer)
            {
                INT i;
                for (i = 0; i < Exclude.Num(); i++)
                    if (Exclude[i] == Object->GetOuter())
                        break;
                if (i == Exclude.Num())
                {
                    if (!bFound)
                        Ar.Logf(TEXT("   %s references:"), Source->GetFullName());
                    Ar.Logf(TEXT("      %s"), Object->GetFullName());
                    bFound = 1;
                }
            }
            return *this;
        }

        UBOOL             bFound = 0;
        FOutputDevice&    Ar;
        UObject*          Outer;
        UObject*          Source;
        TArray<UObject*>& Exclude;
    };

    // vtable 0x003b4f80. counts the references to Target.
    class FArchiveFindReferencer : public FArchive
    {
    public:
        // 0x00022eab
        FArchiveFindReferencer(UObject* InTarget, UObject* Source)
            : Target(InTarget)
        {
            Source->Serialize(*this);
        }

        // 0x00022eef
        FArchive& operator<<(UObject*& Object) override
        {
            if (Object == Target)
                Count++;
            return *this;
        }

        UObject* Target;
        INT      Count = 0;
    };

    struct FRootRoute
    {
        INT      Depth;
        UObject* Referencer;
    };

    // vtable 0x003b53a8. walks from the root set and stores the shortest way to reach each object.
    class FArchiveTraceRoute : public FArchive
    {
    public:
        // 0x00025c8a
        explicit FArchiveTraceRoute(TMap<UObject*, FRootRoute>& InRoutes)
            : Routes(InRoutes)
        {
            for (INT i = 0; i < GObjObjects.Num(); i++)
                if (GObjObjects[i])
                    GObjObjects[i]->SetFlags(RF_TagExp);
            AddRoots(*this, RF_Native, 0);
            for (INT i = 0; i < GObjObjects.Num(); i++)
                if (GObjObjects[i])
                    GObjObjects[i]->ClearFlags(RF_TagExp);
        }

        // 0x0002767e
        FArchive& operator<<(UObject*& Object) override
        {
            if (Object)
            {
                FRootRoute* Route = Routes.Find(Object);
                if (!Route || Depth < Route->Depth)
                    Routes.Set(Object, FRootRoute{ Depth, Prev });
                if (Object && (Object->GetFlags() & RF_TagExp))
                {
                    Object->ClearFlags(RF_TagExp);
                    UObject* SavedPrev = Prev;
                    Depth++;
                    Prev = Object;
                    Object->Serialize(*this);
                    Depth--;
                    Prev = SavedPrev;
                }
            }
            return *this;
        }

        TMap<UObject*, FRootRoute>& Routes;
        INT                         Depth = 0;
        UObject*                    Prev = nullptr;
    };

    // 0x0002755f. the path from the root set to Object, empty when it is not reachable.
    TArray<UObject*> FindRootPath(UObject* Object)
    {
        TMap<UObject*, FRootRoute> Routes;
        FArchiveTraceRoute Trace(Routes);
        TArray<UObject*> Path;
        if (FRootRoute* Route = Routes.Find(Object))
        {
            Path.AddItem(Object);
            while (Route->Depth != 0)
            {
                Object = Route->Referencer;
                Path.InsertZeroed(0);
                Path[0] = Object;
                Route = Routes.Find(Object);
            }
        }
        return Path;
    }

    // 0x0002a4c1. object memory by class and by object, filtered by CLASS=, PACKAGE= and INSIDE=.
    void ObjMem(const TCHAR* Str, FOutputDevice& Ar)
    {
        UObject* CheckClass = nullptr;
        UObject* CheckPackage = nullptr;
        UObject* CheckInside = nullptr;
        ParseObject(Str, TEXT("CLASS="), UClass::StaticClass(), CheckClass, ANY_PACKAGE);
        ParseObject(Str, TEXT("PACKAGE="), UPackage::StaticClass(), CheckPackage, nullptr);
        ParseObject(Str, TEXT("INSIDE="), UPackage::StaticClass(), CheckInside, nullptr);
        const UBOOL bUnrendered = ParseParam(Str, TEXT("UNRENDERED"));
        const UBOOL bFiltered = CheckClass || CheckPackage || CheckInside || bUnrendered;

        FString Title(TEXT("Objects"));
        if (CheckClass)
            Title += FString::Printf(TEXT(" of class %s"), CheckClass->GetName());
        if (CheckPackage)
            Title += FString::Printf(TEXT(" in package %s"), CheckPackage->GetName());
        Ar.Log(*Title);

        UClass* NavigationClass = Cast<UClass>(UObject::StaticFindObject(UClass::StaticClass(), ANY_PACKAGE, TEXT("NavigationPoint")));
        UClass* ActorClass = Cast<UClass>(UObject::StaticFindObject(UClass::StaticClass(), ANY_PACKAGE, TEXT("Actor")));
        UClass* FieldClass = Cast<UClass>(UObject::StaticFindObject(UClass::StaticClass(), ANY_PACKAGE, TEXT("Field")));

        TArray<FObjMemRow> ClassRows;
        TArray<FObjMemRow> ObjectRows;
        FObjMemRow Totals = { 0, 0, 0, nullptr };
        for (INT i = 0; i < GObjObjects.Num(); i++)
        {
            UObject* Object = GObjObjects[i];
            if (!Object)
                continue;

            UBOOL bMatch = 0;
            if (CheckClass && Object->IsA(static_cast<UClass*>(CheckClass)))
                bMatch = 1;
            if (!bMatch && CheckPackage && Object->GetOuter() == CheckPackage)
                bMatch = 1;
            if (!bMatch && CheckInside)
                for (UObject* Outer = Object->GetOuter(); Outer && !bMatch; Outer = Outer->GetOuter())
                    bMatch = Outer == CheckInside;
            if (!bMatch && (CheckClass || CheckPackage || CheckInside))
                continue;

            FArchiveCountMem Count(Object);
            if (bUnrendered && (Count.Find('U').Num == 0 || Count.Find('R').Num != 0))
                continue;

            // without CLASS= these three classes take in their children
            UClass* RowClass = Object->GetClass();
            if (!CheckClass)
            {
                if (RowClass->IsChildOf(NavigationClass))
                    RowClass = NavigationClass;
                else if (RowClass->IsChildOf(ActorClass))
                    RowClass = ActorClass;
                else if (RowClass->IsChildOf(FieldClass))
                    RowClass = FieldClass;
            }

            INT Row;
            for (Row = 0; Row < ClassRows.Num(); Row++)
                if (ClassRows[Row].Object == RowClass)
                    break;
            if (Row == ClassRows.Num())
                ClassRows.AddItem(FObjMemRow{ 0, 0, 0, RowClass });

            if (bFiltered)
            {
                // 0x00025482
                FObjMemRow ObjectRow = { 0, 0, 0, Object };
                ObjectRow.Add(Count);
                ObjectRows.AddItem(ObjectRow);
            }
            ClassRows[Row].Add(Count);
            Totals.Add(Count);
        }

        for (INT Table = 0; Table < 2; Table++)
        {
            TArray<FObjMemRow>& Rows = Table == 0 ? ClassRows : ObjectRows;
            if (Rows.Num() == 0)
                continue;
            // pc (core 0x10162b90): the engine's sort (0x10155ea0), not qsort
            Sort(Rows.GetData(), Rows.Num(), [](const FObjMemRow& A, const FObjMemRow& B) { return CompareObjMemRows(&A, &B); });
            Ar.Logf(Table == 0 ? TEXT("%10s  %10s  %10s  Class") : TEXT("%10s  %10s  %10s  Object"),
                TEXT("KB Total"), TEXT("KB Res"), TEXT("KB Waste"));
            Ar.Logf(TEXT("%10i  %10i  %10i  TOTAL"), Totals.Total >> 10, Totals.Res >> 10, Totals.Waste >> 10);
            for (INT i = 0; i < Rows.Num() && Rows[i].Total >= 0x1000; i++)
            {
                // the object table prints slot 0x58's description, the class table just the name
                FString Label = Table == 0 ? FString(Rows[i].Object->GetName()) : Rows[i].Object->GetDescription();
                Ar.Logf(TEXT("%10i  %10i  %10i  %s"), Rows[i].Total >> 10, Rows[i].Res >> 10, Rows[i].Waste >> 10, *Label);
            }
            Ar.Log(TEXT(""));
        }
    }

    // 0x00025413. logs the class tree under Class, indented by depth; the real name is not known.
    void ShowClasses(UClass* Class, FOutputDevice& Ar, INT Indent)
    {
        Ar.Logf(TEXT("%s%s"), appSpc(Indent), Class->GetName());
        for (INT i = 0; i < GObjObjects.Num(); i++)
        {
            UClass* Child = Cast<UClass>(GObjObjects[i]);
            if (Child && Child->GetSuperClass() == Class)
                ShowClasses(Child, Ar, Indent + 2);
        }
    }
}

UBOOL UObject::StaticExec(const TCHAR* Cmd, FOutputDevice& Ar)
{
    const TCHAR* Str = Cmd;
    // port: the allocator's own commands (MEM, the watermark and the allocation profile) have no allocator to ask
    if (ParseCommand(&Str, TEXT("NAMECOUNT")))
    {
        GLog->Logf(TEXT("Max names: %d, Names in use: %d"), FName::GetMaxNames(), FName::GetNumNames());
    }
    else if (ParseCommand(&Str, TEXT("DUMPOBJECTPROFILE")))
    {
        // 0x00022f1f
        if (GObjProfiler)
            GObjProfiler->Dump();
    }
    else if (ParseCommand(&Str, TEXT("STARTOBJECTPROFILE")))
    {
        // 0x00025d13, freeing the old one first with 0x00022f02
        delete GObjProfiler;
        GObjProfiler = new FObjectProfiler;
    }
    else if (ParseCommand(&Str, TEXT("DUMPNATIVES")))
    {
        for (INT i = 0; i < MAX_NATIVES; i++)
            if (GNatives[i] == &UObject::execUndefined)
                GLog->Logf(TEXT("Native index %i is available"), i);
    }
    else if (ParseCommand(&Str, TEXT("GET")))
    {
        TCHAR ClassName[256];
        TCHAR PropertyName[256];
        UClass* Class;
        UProperty* Property;
        if (!ParseToken(Str, ClassName, ARRAY_COUNT(ClassName), 1)
            || (Class = Cast<UClass>(StaticFindObject(UClass::StaticClass(), ANY_PACKAGE, ClassName))) == nullptr)
        {
            Ar.Logf(NAME_ExecWarning, TEXT("Unrecognized class %s"), ClassName);
        }
        else if (!ParseToken(Str, PropertyName, ARRAY_COUNT(PropertyName), 1)
            || (Property = FindField<UProperty>(Class, PropertyName)) == nullptr)
        {
            Ar.Logf(NAME_ExecWarning, TEXT("Unrecognized property %s"), PropertyName);
        }
        else
        {
            TCHAR Temp[256] = {};
            if (Class->Defaults.Num())
            {
                BYTE* Defaults = reinterpret_cast<BYTE*>(Class->GetDefaultObject());
                Property->ExportText(0, Temp, Defaults, Defaults, 1);
            }
            Ar.Log(Temp);
        }
    }
    else if (ParseCommand(&Str, TEXT("SET")))
    {
        TCHAR ClassName[256];
        TCHAR PropertyName[256];
        UClass* Class;
        UProperty* Property;
        if (!ParseToken(Str, ClassName, ARRAY_COUNT(ClassName), 1)
            || (Class = Cast<UClass>(StaticFindObject(UClass::StaticClass(), ANY_PACKAGE, ClassName))) == nullptr)
        {
            Ar.Logf(NAME_ExecWarning, TEXT("Unrecognized class %s"), ClassName);
        }
        else if (!ParseToken(Str, PropertyName, ARRAY_COUNT(PropertyName), 1)
            || (Property = FindField<UProperty>(Class, PropertyName)) == nullptr)
        {
            Ar.Logf(NAME_ExecWarning, TEXT("Unrecognized property %s"), PropertyName);
        }
        else
        {
            while (*Str == ' ')
                Str++;
            GlobalSetProperty(Str, Class, Property, Property->Offset, 1);
        }
    }
    else if (ParseCommand(&Str, TEXT("OBJ")))
    {
        if (ParseCommand(&Str, TEXT("GARBAGE")))
        {
            // collects even with -NOGC
            const UBOOL SavedNoGC = GNoGC;
            GNoGC = 0;
            CollectGarbage(RF_Native);
            GNoGC = SavedNoGC;
        }
        else if (ParseCommand(&Str, TEXT("MARK")))
        {
            // the mark is the bit ShutdownAfterError also uses
            GLog->Logf(TEXT("Marking objects"));
            for (INT i = 0; i < GObjObjects.Num(); i++)
                if (GObjObjects[i])
                    GObjObjects[i]->ObjectFlags |= RF_ErrorShutdown;
        }
        else if (ParseCommand(&Str, TEXT("MARKCHECK")))
        {
            GLog->Logf(TEXT("Unmarked objects:"));
            for (INT i = 0; i < GObjObjects.Num(); i++)
                if (GObjObjects[i] && !(GObjObjects[i]->ObjectFlags & RF_ErrorShutdown))
                    GLog->Logf(TEXT("%s"), GObjObjects[i]->GetFullName());
        }
        else if (ParseCommand(&Str, TEXT("REFS")))
        {
            UObject* Class;
            UObject* Object;
            if (ParseObject(Str, TEXT("CLASS="), UClass::StaticClass(), Class, ANY_PACKAGE)
                && ParseObject(Str, TEXT("NAME="), static_cast<UClass*>(Class), Object, ANY_PACKAGE))
            {
                Ar.Logf(TEXT(""));
                Ar.Logf(TEXT("Referencers of %s:"), Object->GetFullName());
                for (INT i = 0; i < GObjObjects.Num(); i++)
                {
                    UObject* Other = GObjObjects[i];
                    if (!Other)
                        continue;
                    FArchiveFindReferencer Find(Object, Other);
                    if (Find.Count)
                        Ar.Logf(TEXT("   %s"), Other->GetFullName());
                }
                Ar.Logf(TEXT(""));
                Ar.Logf(TEXT("Shortest reachability from root to %s:"), Object->GetFullName());
                TArray<UObject*> Path = FindRootPath(Object);
                for (INT i = 0; i < Path.Num(); i++)
                {
                    const TCHAR* Kind = TEXT("");
                    if (i == 0)
                        Kind = (Path[0]->GetFlags() & RF_Native) ? TEXT(" (native)") : TEXT(" (root)");
                    Ar.Logf(TEXT("   %s%s"), Path[i]->GetFullName(), Kind);
                }
                if (Path.Num() == 0)
                    Ar.Logf(TEXT("   (Object is not currently rooted)"));
                Ar.Logf(TEXT(""));
            }
        }
        else if (ParseCommand(&Str, TEXT("HASH")))
        {
            // the xbox then walks every object and every object hash chain without printing anything
            FName::DisplayHash(Ar);
        }
        else if (ParseCommand(&Str, TEXT("CLASSES")))
        {
            ShowClasses(UObject::StaticClass(), Ar, 0);
        }
        else if (ParseCommand(&Str, TEXT("DEPENDENCIES")))
        {
            UObject* Pkg;
            if (ParseObject(Str, TEXT("PACKAGE="), UPackage::StaticClass(), Pkg, nullptr))
            {
                TArray<UObject*> Exclude;
                for (INT i = 0; i < 16; i++)
                {
                    TCHAR Match[32];
                    appSprintf(Match, TEXT("EXCLUDE%i="), i);
                    FName PackageName;
                    if (Parse(Str, Match, PackageName))
                        Exclude.AddItem(CreatePackage(nullptr, *PackageName));
                }
                Ar.Logf(TEXT("Dependencies of %s:"), Pkg->GetPathName());
                for (INT i = 0; i < GObjObjects.Num(); i++)
                    if (GObjObjects[i] && GObjObjects[i]->GetOuter() == Pkg)
                        FArchiveShowReferences Show(Ar, Pkg, GObjObjects[i], Exclude);
            }
        }
        else if (ParseCommand(&Str, TEXT("MEM")))
        {
            ObjMem(Str, Ar);
        }
        else if (ParseCommand(&Str, TEXT("VFHASH")))
        {
            Ar.Logf(TEXT("Class VfHashes:"));
            for (INT i = 0; i < GObjObjects.Num(); i++)
            {
                UClass* Class = Cast<UClass>(GObjObjects[i]);
                if (!Class)
                    continue;
                Ar.Logf(TEXT("%s:"), Class->GetName());
                for (INT j = 0; j < FUNC_HASH_BUCKETS; j++)
                {
                    INT c = 0;
                    for (UStruct* Hash = Class->FuncHash[j]; Hash; Hash = Hash->HashNext)
                        c++;
                    Ar.Logf(TEXT("   %i: %i"), j, c);
                }
            }
        }
        else if (ParseCommand(&Str, TEXT("LINKERS")))
        {
            Ar.Logf(TEXT("Linkers:"));
            for (INT i = 0; i < GObjLoaders.Num(); i++)
            {
                ULinkerLoad* Linker = GObjLoaders[i];
                INT NameSize = 0;
                for (INT j = 0; j < Linker->NameMap.Num(); j++)
                    if (Linker->NameMap[j] != NAME_None)
                        NameSize += appStrlen(*Linker->NameMap[j]) + 13;
                // sizes are the xbox's: 28 bytes per import, 40 per export
                Ar.Logf(TEXT("%s (%s): Names=%i (%iK/%iK) Imports=%i (%iK) Exports=%i (%iK) Gen=%i Lazy=%i"),
                    *Linker->Filename, Linker->LinkerRoot->GetFullName(), Linker->NameMap.Num(),
                    Linker->NameMap.Num() * 4 / 1024, NameSize / 1024, Linker->ImportMap.Num(),
                    Linker->ImportMap.Num() * 28 / 1024, Linker->ExportMap.Num(), Linker->ExportMap.Num() * 40 / 1024,
                    Linker->Summary.Generations.Num(), Linker->LazyLoaders.Num());
            }
        }
        else
        {
            return 0;
        }
    }
    else if (ParseCommand(&Str, TEXT("GTIME")))
    {
        GLog->Logf(TEXT("GTime = %f"), GTime);
    }
    else if (ParseCommand(&Str, TEXT("VERSION")))
    {
        Ar.Logf(TEXT("%s, Engine version %d, compiled %s"), *GBuildLabel, ENGINE_VERSION, TEXT("Jan 25 2005"));
    }
    else
    {
        return 0;
    }
    return 1;
}
