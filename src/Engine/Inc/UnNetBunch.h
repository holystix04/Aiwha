#pragma once

#include "EngineClasses.h"

enum
{
    MAX_PACKETID = 16384,
    MAX_CHSEQUENCE = 1024,
    MAX_BUNCH_HEADER_BITS = 81, // header bits a bunch can need on top of its data
    RELIABLE_BUFFER = 128,
    CHTYPE_Control = 1,
    CHTYPE_Actor = 2,
    CHTYPE_File = 3,
    CHTYPE_MAX = 8,
};

// a bunch being written. xbox vtable 0x003cd2a0.
class FOutBunch : public FBitWriter
{
public:
    FOutBunch() : FBitWriter(0) {}
    // 0x00053a88
    FOutBunch(UChannel* InChannel, UBOOL bInClose);
    // 0x00058b80
    FOutBunch(const FOutBunch& Other) = default;
    // 0x000566e5
    FOutBunch& operator=(const FOutBunch& Other) = default;

    // 0x000530f9
    FArchive& operator<<(FName& Name) override;
    // 0x00052789
    FArchive& operator<<(UObject*& Object) override;
    using FBitWriter::operator<<;

    FOutBunch* Next = nullptr;   // 0x30
    UChannel*  Channel = nullptr; // 0x34
    DOUBLE     Time = 0.0;        // 0x38
    INT        ReceivedAck = 0;   // 0x40
    INT        ChIndex = 0;       // 0x44
    INT        ChType = 0;        // 0x48
    INT        ChSequence = 0;    // 0x4c
    INT        PacketId = 0;      // 0x50
    BYTE       bOpen = 0;         // 0x54
    BYTE       bClose = 0;        // 0x55
    BYTE       bReliable = 0;     // 0x56
};

// a received bunch. xbox vtable 0x003cd5d8.
class FInBunch : public FBitReader
{
public:
    // 0x000547a3
    explicit FInBunch(UNetConnection* InConnection);
    // 0x00058b2f
    FInBunch(const FInBunch& Other) = default;

    // 0x000530d8
    FArchive& operator<<(FName& Name) override;
    // 0x0005276a
    FArchive& operator<<(UObject*& Object) override;
    using FBitReader::operator<<;
    // 0x000547c6 (shared, slot 23 of the vtable at 0x003cd5d8): a received string
    // longer than this marks the bunch as an error
    INT GetMaxSerializeSize() override { return 10000; }

    INT             PacketId = 0;     // 0x30
    FInBunch*       Next = nullptr;   // 0x34
    UNetConnection* Connection = nullptr; // 0x38
    INT             ChIndex = 0;      // 0x3c
    INT             ChType = 0;       // 0x40
    INT             ChSequence = 0;   // 0x44
    BYTE            bOpen = 0;        // 0x48
    BYTE            bClose = 0;       // 0x49
    BYTE            bReliable = 0;    // 0x4a
};

extern FVector SavedLocation;

UBOOL NetObjectChanged(UObject* Obj, UObject* RecentObj, UPackageMap* Map, UActorChannel* Channel);

#define REP_PROP(Cls, Name, Index) \
    { \
        static UProperty* Prop = (UProperty*)UObject::StaticFindObjectChecked(UProperty::StaticClass(), \
            Cls::StaticClass(), TEXT(#Name), 0); \
        *Ptr++ = Prop->RepIndex + (Index); \
    }
#define DOREP(Cls, Name) if (Name != ((Cls*)Recent)->Name) REP_PROP(Cls, Name, 0)
#define DOREPO(Cls, Name) if (NetObjectChanged(Name, ((Cls*)Recent)->Name, Map, Channel)) REP_PROP(Cls, Name, 0)
#define NATIVE_REP(Cls) (Cls::StaticClass()->ClassFlags & CLASS_NativeReplication)
