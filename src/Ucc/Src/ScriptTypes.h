// script types as the compiler sees them, and the conversions between them
#pragma once

#include <memory>
#include <string>

#include "Core.h"

// function and property flags the engine headers leave out
enum : DWORD
{
    FUNC_Final = 0x00000001,
    FUNC_Iterator = 0x00000004,
    FUNC_Latent = 0x00000008,
    FUNC_PreOperator = 0x00000010,
    FUNC_NetReliable = 0x00000080,
    FUNC_Event = 0x00000800,
    FUNC_Static = 0x00002000,
    FUNC_Const = 0x00008000,
    FUNC_Public = 0x00020000,
    FUNC_Private = 0x00040000,
    FUNC_Protected = 0x00080000,

    CPF_SkipParm = 0x00000200,
    CPF_CoerceParm = 0x00000800,
};

enum class EKind
{
    None,
    Byte,
    Int,
    Bool,
    Float,
    Object,
    Name,
    String,
    Struct,
    Array,
    Delegate,
};

struct FType
{
    EKind Kind = EKind::None;
    UEnum* Enum = nullptr;      // for bytes
    UClass* Class = nullptr;    // for objects; class<X> is an object of UClass with MetaClass X
    UClass* MetaClass = nullptr;
    UStruct* Struct = nullptr;
    std::shared_ptr<FType> Inner; // for dynamic arrays
    UFunction* Function = nullptr; // for delegates
    INT ArrayDim = 1;           // static array size of a variable

    static FType Of(EKind Kind)
    {
        FType T;
        T.Kind = Kind;
        return T;
    }
    static FType ObjectOf(UClass* Class)
    {
        FType T;
        T.Kind = EKind::Object;
        T.Class = Class;
        return T;
    }
    static FType ClassOf(UClass* MetaClass)
    {
        FType T;
        T.Kind = EKind::Object;
        T.Class = UClass::StaticClass();
        T.MetaClass = MetaClass;
        return T;
    }
    bool IsClass() const { return Kind == EKind::Object && Class == UClass::StaticClass(); }
    bool IsStructNamed(const TCHAR* Name) const;
    bool IsVector() const { return IsStructNamed(TEXT("Vector")); }
    bool IsRotator() const { return IsStructNamed(TEXT("Rotator")); }
    bool IsNumeric() const { return Kind == EKind::Byte || Kind == EKind::Int || Kind == EKind::Float; }
    // the element type of a static array
    FType Element() const
    {
        FType T = *this;
        T.ArrayDim = 1;
        return T;
    }
};

FType TypeOfProperty(UProperty* Property);
bool SameType(const FType& A, const FType& B);
std::string TypeName(const FType& Type);

// the size of a value of this type on the xbox, where pointers are 4 bytes. contexts and switches store it.
INT XboxSize(const FType& Type);

// how a value converts. Token is the EX_PrimitiveCast operand, 0 when the bytes need no cast.
struct FConversion
{
    bool bAllowed = false;
    BYTE Token = 0;
    INT Cost = 0;
};
// bExplicit allows what a cast or a coerce parameter allows
FConversion GetConversion(const FType& From, const FType& To, bool bExplicit, bool bNoneLiteral);

// a new property of this type in Outer, appended to nothing: the caller links it into Outer's children
UProperty* NewProperty(UObject* Outer, FName Name, const FType& Type, DWORD Flags);
