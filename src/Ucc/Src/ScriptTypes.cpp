#include "ScriptTypes.h"

bool FType::IsStructNamed(const TCHAR* Name) const
{
    return Kind == EKind::Struct && Struct && !appStricmp(Struct->GetName(), Name);
}

FType TypeOfProperty(UProperty* Property)
{
    FType T;
    if (UByteProperty* Byte = Cast<UByteProperty>(Property))
    {
        T.Kind = EKind::Byte;
        T.Enum = Byte->Enum;
    }
    else if (Property->IsA(UIntProperty::StaticClass()))
        T.Kind = EKind::Int;
    else if (Property->IsA(UBoolProperty::StaticClass()))
        T.Kind = EKind::Bool;
    else if (Property->IsA(UFloatProperty::StaticClass()))
        T.Kind = EKind::Float;
    else if (UClassProperty* ClassProp = Cast<UClassProperty>(Property))
        T = FType::ClassOf(ClassProp->MetaClass);
    else if (UObjectProperty* Object = Cast<UObjectProperty>(Property))
        T = FType::ObjectOf(Object->PropertyClass);
    else if (Property->IsA(UNameProperty::StaticClass()))
        T.Kind = EKind::Name;
    else if (Property->IsA(UStrProperty::StaticClass()))
        T.Kind = EKind::String;
    else if (UStructProperty* Struct = Cast<UStructProperty>(Property))
    {
        T.Kind = EKind::Struct;
        T.Struct = Struct->Struct;
    }
    else if (UArrayProperty* Array = Cast<UArrayProperty>(Property))
    {
        T.Kind = EKind::Array;
        T.Inner = std::make_shared<FType>(TypeOfProperty(Array->Inner));
    }
    else if (UDelegateProperty* Delegate = Cast<UDelegateProperty>(Property))
    {
        T.Kind = EKind::Delegate;
        T.Function = Delegate->Function;
    }
    T.ArrayDim = Property->ArrayDim;
    return T;
}

bool SameType(const FType& A, const FType& B)
{
    if (A.Kind != B.Kind)
        return false;
    switch (A.Kind)
    {
    case EKind::Object:
        return A.Class == B.Class && (!A.IsClass() || A.MetaClass == B.MetaClass);
    case EKind::Struct:
        return A.Struct == B.Struct;
    case EKind::Array:
        return A.Inner && B.Inner && SameType(*A.Inner, *B.Inner);
    default:
        return true;
    }
}

std::string TypeName(const FType& T)
{
    switch (T.Kind)
    {
    case EKind::None: return "nothing";
    case EKind::Byte: return T.Enum ? T.Enum->GetName() : "byte";
    case EKind::Int: return "int";
    case EKind::Bool: return "bool";
    case EKind::Float: return "float";
    case EKind::Name: return "name";
    case EKind::String: return "string";
    case EKind::Struct: return T.Struct ? T.Struct->GetName() : "struct";
    case EKind::Array: return "array<" + (T.Inner ? TypeName(*T.Inner) : std::string("?")) + ">";
    case EKind::Delegate: return "delegate";
    case EKind::Object:
        if (T.IsClass())
            return std::string("class<") + (T.MetaClass ? T.MetaClass->GetName() : "Object") + ">";
        return T.Class ? T.Class->GetName() : "Object";
    }
    return "?";
}

namespace {

// a struct's layout with xbox sizes, following UProperty::Link: bools share a dword, bytes pack, the rest align to 4
INT XboxStructSize(UStruct* Struct, INT* OutAlign)
{
    // math structs keep their native sizes, as UStruct::Link has it
    if (!appStricmp(Struct->GetName(), TEXT("Vector")))
        return *OutAlign = 4, 12;
    if (!appStricmp(Struct->GetName(), TEXT("Plane")) || !appStricmp(Struct->GetName(), TEXT("Quat")))
        return *OutAlign = 4, 16;
    INT Offset = 0;
    INT Align = 1;
    if (UStruct* Super = Struct->GetInheritanceSuper())
        Offset = (XboxStructSize(Super, &Align) + 3) & ~3;
    bool bPrevBool = false;
    INT BoolBits = 0;
    for (UField* Field = Struct->Children; Field; Field = Field->Next)
    {
        UProperty* Property = Cast<UProperty>(Field);
        if (!Property)
            continue;
        const FType Type = TypeOfProperty(Property);
        if (Type.Kind == EKind::Bool)
        {
            if (bPrevBool && BoolBits < 32)
            {
                BoolBits++;
                continue;
            }
            Offset = (Offset + 3) & ~3;
            Offset += 4;
            Align = Max(Align, 4);
            bPrevBool = true;
            BoolBits = 1;
            continue;
        }
        bPrevBool = false;
        const INT Size = XboxSize(Type.Element());
        INT ElemAlign = Type.Kind == EKind::Byte ? 1 : 4;
        if (Type.Kind == EKind::Struct)
            XboxStructSize(Type.Struct, &ElemAlign);
        Offset = (Offset + ElemAlign - 1) & ~(ElemAlign - 1);
        Offset += Size * Property->ArrayDim;
        Align = Max(Align, ElemAlign);
    }
    Offset = (Offset + Align - 1) & ~(Align - 1);
    // as UStruct::Link: a size of whole dwords aligns to 4, of whole words to 2
    if (Offset % 4 == 0)
        Align = Max(Align, 4);
    else if (Offset % 2 == 0)
        Align = Max(Align, 2);
    *OutAlign = Align;
    return Offset;
}

}

INT XboxSize(const FType& T)
{
    switch (T.Kind)
    {
    case EKind::None: return 0;
    case EKind::Byte: return 1;
    // an xbox string or dynamic array is 8 bytes
    case EKind::String:
    case EKind::Array: return 8;
    case EKind::Delegate: return 8;
    case EKind::Struct:
    {
        INT Align = 1;
        return T.Struct ? XboxStructSize(T.Struct, &Align) : 0;
    }
    default: return 4;
    }
}

FConversion GetConversion(const FType& From, const FType& To, bool bExplicit, bool bNoneLiteral)
{
    FConversion C;
    auto Allow = [&](BYTE Token, INT Cost) {
        C.bAllowed = true;
        C.Token = Token;
        C.Cost = Cost;
        return C;
    };
    if (From.Kind == EKind::None || To.Kind == EKind::None)
        return C;
    if (SameType(From, To))
        return Allow(0, 0);

    const bool bVector = From.IsVector(), bRotator = From.IsRotator();
    switch (To.Kind)
    {
    case EKind::Byte:
        if (From.Kind == EKind::Byte)
            return Allow(0, 1); // between enums, or an enum and a plain byte
        if (From.Kind == EKind::Int)
            return Allow(CST_IntToByte, 2);
        if (From.Kind == EKind::Float)
            return Allow(CST_FloatToByte, 4);
        if (!bExplicit)
            break;
        if (From.Kind == EKind::Bool)
            return Allow(CST_BoolToByte, 10);
        if (From.Kind == EKind::String)
            return Allow(CST_StringToByte, 10);
        break;
    case EKind::Int:
        if (From.Kind == EKind::Byte)
            return Allow(CST_ByteToInt, 1);
        if (From.Kind == EKind::Float)
            return Allow(CST_FloatToInt, 4);
        if (!bExplicit)
            break;
        if (From.Kind == EKind::Bool)
            return Allow(CST_BoolToInt, 10);
        if (From.Kind == EKind::String)
            return Allow(CST_StringToInt, 10);
        break;
    case EKind::Float:
        if (From.Kind == EKind::Byte)
            return Allow(CST_ByteToFloat, 3);
        if (From.Kind == EKind::Int)
            return Allow(CST_IntToFloat, 3);
        if (!bExplicit)
            break;
        if (From.Kind == EKind::Bool)
            return Allow(CST_BoolToFloat, 10);
        if (From.Kind == EKind::String)
            return Allow(CST_StringToFloat, 10);
        break;
    case EKind::Bool:
        if (!bExplicit)
            break;
        if (From.Kind == EKind::Byte)
            return Allow(CST_ByteToBool, 10);
        if (From.Kind == EKind::Int)
            return Allow(CST_IntToBool, 10);
        if (From.Kind == EKind::Float)
            return Allow(CST_FloatToBool, 10);
        if (From.Kind == EKind::Object)
            return Allow(CST_ObjectToBool, 10);
        if (From.Kind == EKind::Name)
            return Allow(CST_NameToBool, 10);
        if (From.Kind == EKind::String)
            return Allow(CST_StringToBool, 10);
        if (bVector)
            return Allow(CST_VectorToBool, 10);
        if (bRotator)
            return Allow(CST_RotatorToBool, 10);
        break;
    case EKind::String:
        if (!bExplicit)
            break;
        if (From.Kind == EKind::Byte)
            return Allow(CST_ByteToString, 10);
        if (From.Kind == EKind::Int)
            return Allow(CST_IntToString, 10);
        if (From.Kind == EKind::Bool)
            return Allow(CST_BoolToString, 10);
        if (From.Kind == EKind::Float)
            return Allow(CST_FloatToString, 10);
        if (From.Kind == EKind::Object)
            return Allow(CST_ObjectToString, 10);
        if (From.Kind == EKind::Name)
            return Allow(CST_NameToString, 10);
        if (bVector)
            return Allow(CST_VectorToString, 10);
        if (bRotator)
            return Allow(CST_RotatorToString, 10);
        break;
    case EKind::Struct:
        // a struct passes where one it extends is wanted
        if (From.Kind == EKind::Struct && From.Struct && To.Struct && From.Struct->IsChildOf(To.Struct))
            return Allow(0, 1);
        if (!bExplicit)
            break;
        if (To.IsVector() && bRotator)
            return Allow(CST_RotatorToVector, 10);
        if (To.IsRotator() && bVector)
            return Allow(CST_VectorToRotator, 10);
        if (To.IsVector() && From.Kind == EKind::String)
            return Allow(CST_StringToVector, 10);
        if (To.IsRotator() && From.Kind == EKind::String)
            return Allow(CST_StringToRotator, 10);
        break;
    case EKind::Object:
        if (From.Kind != EKind::Object)
            break;
        if (bNoneLiteral)
            return Allow(0, 1);
        if (To.IsClass())
        {
            if (!From.IsClass())
                break;
            const UClass* FromMeta = From.MetaClass ? From.MetaClass : UObject::StaticClass();
            const UClass* ToMeta = To.MetaClass ? To.MetaClass : UObject::StaticClass();
            if (FromMeta->IsChildOf(ToMeta))
                return Allow(0, 1);
            break;
        }
        if (From.Class && To.Class && From.Class->IsChildOf(To.Class))
            return Allow(0, 1);
        break;
    case EKind::Delegate:
        if (bNoneLiteral || From.Kind == EKind::Delegate)
            return Allow(0, 1);
        break;
    case EKind::Array:
    case EKind::Name:
    case EKind::None:
        break;
    }
    return C;
}

UProperty* NewProperty(UObject* Outer, FName Name, const FType& Type, DWORD Flags)
{
    UProperty* Property = nullptr;
    auto Make = [&](UClass* Class) { return static_cast<UProperty*>(UObject::StaticConstructObject(Class, Outer, Name, RF_Public)); };
    switch (Type.Kind)
    {
    case EKind::Byte:
    {
        UByteProperty* P = static_cast<UByteProperty*>(Make(UByteProperty::StaticClass()));
        P->Enum = Type.Enum;
        Property = P;
        break;
    }
    case EKind::Int: Property = Make(UIntProperty::StaticClass()); break;
    case EKind::Bool: Property = Make(UBoolProperty::StaticClass()); break;
    case EKind::Float: Property = Make(UFloatProperty::StaticClass()); break;
    case EKind::Name: Property = Make(UNameProperty::StaticClass()); break;
    case EKind::String: Property = Make(UStrProperty::StaticClass()); break;
    case EKind::Object:
        if (Type.IsClass())
        {
            UClassProperty* P = static_cast<UClassProperty*>(Make(UClassProperty::StaticClass()));
            P->PropertyClass = UClass::StaticClass();
            P->MetaClass = Type.MetaClass ? Type.MetaClass : UObject::StaticClass();
            Property = P;
        }
        else
        {
            UObjectProperty* P = static_cast<UObjectProperty*>(Make(UObjectProperty::StaticClass()));
            P->PropertyClass = Type.Class ? Type.Class : UObject::StaticClass();
            Property = P;
        }
        break;
    case EKind::Struct:
    {
        UStructProperty* P = static_cast<UStructProperty*>(Make(UStructProperty::StaticClass()));
        P->Struct = Type.Struct;
        Property = P;
        break;
    }
    case EKind::Array:
    {
        UArrayProperty* P = static_cast<UArrayProperty*>(Make(UArrayProperty::StaticClass()));
        P->Inner = NewProperty(P, Name, *Type.Inner, Flags & ~(CPF_Parm | CPF_OutParm | CPF_ReturnParm | CPF_OptionalParm | CPF_SkipParm | CPF_CoerceParm));
        Property = P;
        break;
    }
    case EKind::Delegate:
    {
        UDelegateProperty* P = static_cast<UDelegateProperty*>(Make(UDelegateProperty::StaticClass()));
        P->Function = Type.Function;
        Property = P;
        break;
    }
    case EKind::None:
        return nullptr;
    }
    Property->ArrayDim = static_cast<_WORD>(Type.ArrayDim);
    Property->PropertyFlags = Flags;
    return Property;
}
