// the unrealscript compiler. classes, functions and properties are the engine's own objects, so the engine links,
// runs and saves what this builds exactly as it does what it loads.
#include "ScriptCompiler.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <memory>
#include <stdexcept>
#include <strings.h>

#include "ScriptDisasm.h"
#include "ScriptLexer.h"
#include "ScriptTypes.h"

namespace {

struct FCompileError : std::runtime_error
{
    FCompileError(int InLine, const std::string& Message) : std::runtime_error(Message), Line(InLine) {}
    int Line;
};

std::string Lower(std::string S)
{
    for (char& C : S)
        C = static_cast<char>(tolower(static_cast<unsigned char>(C)));
    return S;
}

// ------------------------------------------------------------------------------------------------ code buffers

typedef std::vector<BYTE> FCode;

void Put(FCode& C, BYTE B) { C.push_back(B); }
void PutWord(FCode& C, _WORD W)
{
    C.push_back(static_cast<BYTE>(W));
    C.push_back(static_cast<BYTE>(W >> 8));
}
void PutInt(FCode& C, INT V)
{
    BYTE Bytes[4];
    memcpy(Bytes, &V, 4);
    C.insert(C.end(), Bytes, Bytes + 4);
}
void PutFloat(FCode& C, FLOAT V)
{
    INT Bits;
    memcpy(&Bits, &V, 4);
    PutInt(C, Bits);
}
void PutObject(FCode& C, UObject* Object)
{
    BYTE Bytes[4];
    WriteScriptObject(Bytes, Object);
    C.insert(C.end(), Bytes, Bytes + 4);
}
void PutName(FCode& C, FName Name)
{
    BYTE Bytes[4];
    WriteScriptName(Bytes, Name);
    C.insert(C.end(), Bytes, Bytes + 4);
}
void Append(FCode& C, const FCode& More) { C.insert(C.end(), More.begin(), More.end()); }
void PatchWord(FCode& C, size_t Pos, _WORD W)
{
    C[Pos] = static_cast<BYTE>(W);
    C[Pos + 1] = static_cast<BYTE>(W >> 8);
}

FCode IntConstCode(INT V)
{
    FCode C;
    if (V == 0)
        Put(C, EX_IntZero);
    else if (V == 1)
        Put(C, EX_IntOne);
    else if (V > 0 && V < 256)
    {
        Put(C, EX_IntConstByte);
        Put(C, static_cast<BYTE>(V));
    }
    else
    {
        Put(C, EX_IntConst);
        PutInt(C, V);
    }
    return C;
}

// ------------------------------------------------------------------------------------------------ expressions

struct FExpr
{
    FCode Code;
    FType Type;
    // the variable read, so the expression can be assigned to or passed as an out parameter
    UProperty* Property = nullptr;
    bool bLValue = false;
    bool bNone = false;
    // an int literal, which a byte target takes as a byte constant
    bool bIntConst = false;
    INT IntValue = 0;
};

// ------------------------------------------------------------------------------------------------ lookups

UClass* FindClassNamed(const std::string& Name)
{
    return static_cast<UClass*>(UObject::StaticFindObject(UClass::StaticClass(), ANY_PACKAGE, Name.c_str()));
}

// fields are found in a struct and its parents; a struct's own scope continues into the class that holds it
template<class T>
T* FindInScope(UStruct* Scope, FName Name)
{
    for (UStruct* S = Scope; S; S = Cast<UStruct>(S->GetOuter()))
    {
        for (TFieldIterator<T> It(S); It; ++It)
        {
            if (It->GetFName() == Name)
                return *It;
        }
        if (S->IsA(UClass::StaticClass()))
            break;
    }
    return nullptr;
}

UEnum* FindEnumNamed(UStruct* Scope, const std::string& Name)
{
    const FName N(Name.c_str(), FNAME_Find);
    if (N == NAME_None)
        return nullptr;
    if (UEnum* Found = FindInScope<UEnum>(Scope, N))
        return Found;
    return static_cast<UEnum*>(UObject::StaticFindObject(UEnum::StaticClass(), ANY_PACKAGE, Name.c_str()));
}

UStruct* FindStructNamed(UStruct* Scope, const std::string& Name)
{
    const FName N(Name.c_str(), FNAME_Find);
    if (N == NAME_None)
        return nullptr;
    for (UStruct* S = Scope; S; S = Cast<UStruct>(S->GetOuter()))
    {
        for (TFieldIterator<UStruct> It(S); It; ++It)
        {
            if (It->GetFName() == N && It->GetClass() == UStruct::StaticClass())
                return *It;
        }
        if (S->IsA(UClass::StaticClass()))
            break;
    }
    return static_cast<UStruct*>(UObject::StaticFindObject(UStruct::StaticClass(), ANY_PACKAGE, Name.c_str(), 1));
}

// an enum tag, searched in the scope's enums and then in every loaded enum
bool FindEnumTag(UStruct* Scope, const std::string& Tag, UEnum*& OutEnum, INT& OutValue)
{
    const FName N(Tag.c_str(), FNAME_Find);
    if (N == NAME_None)
        return false;
    auto Search = [&](UEnum* Enum) {
        for (INT i = 0; i < Enum->Names.Num(); i++)
        {
            if (Enum->Names[i] == N)
            {
                OutEnum = Enum;
                OutValue = i;
                return true;
            }
        }
        return false;
    };
    for (UStruct* S = Scope; S; S = Cast<UStruct>(S->GetOuter()))
    {
        for (TFieldIterator<UEnum> It(S); It; ++It)
        {
            if (Search(*It))
                return true;
        }
        if (S->IsA(UClass::StaticClass()))
            break;
    }
    for (INT i = 0; i < GObjObjects.Num(); i++)
    {
        UEnum* Enum = Cast<UEnum>(GObjObjects[i]);
        if (Enum && Search(Enum))
            return true;
    }
    return false;
}

UConst* FindConstNamed(UStruct* Scope, const std::string& Name)
{
    const FName N(Name.c_str(), FNAME_Find);
    if (N == NAME_None)
        return nullptr;
    if (UConst* Found = FindInScope<UConst>(Scope, N))
        return Found;
    return static_cast<UConst*>(UObject::StaticFindObject(UConst::StaticClass(), ANY_PACKAGE, Name.c_str()));
}

// the leading parameters of a function, without the return value
std::vector<UProperty*> FunctionParms(UFunction* Function)
{
    std::vector<UProperty*> Parms;
    for (UField* Field = Function->Children; Field; Field = Field->Next)
    {
        UProperty* Property = Cast<UProperty>(Field);
        if (!Property)
            continue;
        if (!(Property->PropertyFlags & CPF_Parm))
            break;
        if (!(Property->PropertyFlags & CPF_ReturnParm))
            Parms.push_back(Property);
    }
    return Parms;
}

UProperty* FunctionReturn(UFunction* Function)
{
    for (UField* Field = Function->Children; Field; Field = Field->Next)
    {
        UProperty* Property = Cast<UProperty>(Field);
        if (Property && (Property->PropertyFlags & CPF_ReturnParm))
            return Property;
    }
    return nullptr;
}

void AddChild(UStruct* Outer, UField* Field)
{
    UField** Link = &Outer->Children;
    while (*Link)
        Link = &(*Link)->Next;
    *Link = Field;
    Field->Next = nullptr;
}

// ------------------------------------------------------------------------------------------------ one source file

struct FBody
{
    UStruct* Owner = nullptr; // the function, or the state for state code
    size_t Begin = 0;         // first token inside the braces
    size_t End = 0;           // the closing brace
    bool bNew = false;        // the function was declared here, so its locals are made here
};

class FUnit
{
public:
    FUnit(const FScriptSource& InSource, bool bInVerify) : Source(InSource), bVerify(bInVerify) {}

    FScriptSource Source;
    std::vector<FToken> T;
    size_t P = 0;
    bool bVerify;
    bool bExtend = false;
    UClass* Class = nullptr;
    std::string ParentName;
    std::vector<FBody> Bodies;
    size_t DefaultsBegin = 0, DefaultsEnd = 0;
    size_t MembersBegin = 0;

    // ---- token access

    const FToken& Peek(size_t Ahead = 0) const { return T[std::min(P + Ahead, T.size() - 1)]; }
    const FToken& Next() { return T[std::min(P++, T.size() - 1)]; }
    [[noreturn]] void Fail(const std::string& Message) const { throw FCompileError(Peek().Line, Message); }
    bool Match(const char* Symbol)
    {
        if (!Peek().Is(Symbol))
            return false;
        P++;
        return true;
    }
    bool MatchWord(const char* Word)
    {
        if (!Peek().IsWord(Word))
            return false;
        P++;
        return true;
    }
    void Expect(const char* Symbol)
    {
        if (!Match(Symbol))
            Fail(std::string("expected '") + Symbol + "' but found '" + Peek().Text + "'");
    }
    std::string ExpectIdent()
    {
        if (Peek().Type != ETokenType::Identifier)
            Fail("expected a name but found '" + Peek().Text + "'");
        return Next().Text;
    }
    // skips a balanced brace block, starting at its '{'
    void SkipBlock()
    {
        Expect("{");
        for (int Depth = 1; Depth > 0;)
        {
            const FToken& Tok = Next();
            if (Tok.Type == ETokenType::End)
                Fail("unexpected end of file in a block");
            if (Tok.Is("{"))
                Depth++;
            else if (Tok.Is("}"))
                Depth--;
        }
    }
    void SkipToSemicolon()
    {
        for (int Depth = 0;;)
        {
            const FToken& Tok = Next();
            if (Tok.Type == ETokenType::End)
                Fail("unexpected end of file");
            if (Tok.Is("{"))
                Depth++;
            else if (Tok.Is("}"))
                Depth--;
            else if (Tok.Is(";") && Depth <= 0)
                return;
        }
    }

    // ---- types

    // a '>' that closed two levels at once, as in array<class<Actor>>
    int PendingCloses = 0;
    void ExpectClose()
    {
        if (PendingCloses)
        {
            PendingCloses--;
            return;
        }
        if (Match(">"))
            return;
        if (Match(">>"))
        {
            PendingCloses = 1;
            return;
        }
        Fail("expected '>'");
    }

    FType ParseType(UStruct* Scope)
    {
        const std::string Word = ExpectIdent();
        const std::string L = Lower(Word);
        if (L == "byte")
            return FType::Of(EKind::Byte);
        if (L == "int" || L == "pointer")
            return FType::Of(EKind::Int);
        if (L == "bool")
            return FType::Of(EKind::Bool);
        if (L == "float")
            return FType::Of(EKind::Float);
        if (L == "string")
            return FType::Of(EKind::String);
        if (L == "name")
            return FType::Of(EKind::Name);
        if (L == "class")
        {
            UClass* Meta = UObject::StaticClass();
            if (Match("<"))
            {
                const std::string MetaName = ExpectIdent();
                Meta = FindClassNamed(MetaName);
                if (!Meta)
                    Fail("unknown class " + MetaName);
                ExpectClose();
            }
            return FType::ClassOf(Meta);
        }
        if (L == "array")
        {
            Expect("<");
            FType Inner = ParseType(Scope);
            ExpectClose();
            FType Array;
            Array.Kind = EKind::Array;
            Array.Inner = std::make_shared<FType>(Inner);
            return Array;
        }
        if (L == "delegate")
        {
            Expect("<");
            const std::string FuncName = ExpectIdent();
            ExpectClose();
            FType Delegate;
            Delegate.Kind = EKind::Delegate;
            Delegate.Function = FindInScope<UFunction>(Scope, FName(FuncName.c_str(), FNAME_Find));
            return Delegate;
        }
        // Class.Type names an enum or struct declared in another class
        if (Peek().Is(".") && Peek(1).Type == ETokenType::Identifier)
        {
            if (UClass* Outer = FindClassNamed(Word))
            {
                Next();
                const std::string Inner = ExpectIdent();
                if (UEnum* Enum = FindEnumNamed(Outer, Inner))
                {
                    FType Byte = FType::Of(EKind::Byte);
                    Byte.Enum = Enum;
                    return Byte;
                }
                if (UStruct* Struct = FindStructNamed(Outer, Inner))
                {
                    FType S;
                    S.Kind = EKind::Struct;
                    S.Struct = Struct;
                    return S;
                }
                Fail("no type " + Inner + " in " + Word);
            }
        }
        if (UEnum* Enum = FindEnumNamed(Scope, Word))
        {
            FType Byte = FType::Of(EKind::Byte);
            Byte.Enum = Enum;
            return Byte;
        }
        if (UStruct* Struct = FindStructNamed(Scope, Word))
        {
            FType S;
            S.Kind = EKind::Struct;
            S.Struct = Struct;
            return S;
        }
        if (UClass* ObjClass = FindClassNamed(Word))
            return FType::ObjectOf(ObjClass);
        Fail("unknown type " + Word);
    }

    INT ParseArraySize(UStruct* Scope)
    {
        if (!Match("["))
            return 1;
        INT Size = 0;
        if (Peek().Type == ETokenType::Int)
            Size = Next().IntValue;
        else
        {
            const std::string ConstName = ExpectIdent();
            UConst* Const = FindConstNamed(Scope, ConstName);
            if (!Const)
                Fail("unknown array size " + ConstName);
            Size = appAtoi(*Const->Value);
        }
        Expect("]");
        return Size;
    }

    // ---- declarations

    // var lines, and the members of struct declarations
    void ParseVar(UStruct* Outer, bool bCreate)
    {
        DWORD Flags = 0;
        FName Category = NAME_None;
        if (Match("("))
        {
            Flags |= CPF_Edit;
            Category = Outer->GetFName();
            if (Peek().Type == ETokenType::Identifier)
                Category = FName(Next().Text.c_str());
            Expect(")");
        }
        static const struct { const char* Word; DWORD Flag; } Modifiers[] = {
            {"const", CPF_Const}, {"input", CPF_Input}, {"export", CPF_ExportObject}, {"config", CPF_Config},
            {"globalconfig", CPF_Config | CPF_GlobalConfig}, {"localized", CPF_Localized | CPF_Const}, {"travel", CPF_Travel},
            {"editconst", CPF_EditConst}, {"transient", CPF_Transient}, {"native", CPF_Native}, {"editinline", CPF_EditInline},
            {"editinlinenotify", CPF_EditInline | CPF_EditInlineNotify}, {"editconstarray", CPF_EditConstArray},
            {"private", 0}, {"protected", 0}, {"public", 0}, {"noexport", 0}, {"deprecated", 0}, {"edfindable", 0}, {"automated", 0},
            {"cache", 0},
        };
        for (bool bFound = true; bFound;)
        {
            bFound = false;
            for (const auto& M : Modifiers)
            {
                if (MatchWord(M.Word))
                {
                    Flags |= M.Flag;
                    bFound = true;
                    break;
                }
            }
        }
        // an inline enum or struct declares its type here
        if (Peek().IsWord("enum") && Peek(2).Is("{"))
        {
            Next();
            ParseEnum(Outer, bCreate, false);
            P--;
            T[P].Type = ETokenType::Identifier;
        }
        else if (Peek().IsWord("struct") && (Peek(2).Is("{") || Peek(2).IsWord("extends")))
        {
            Next();
            ParseStruct(Outer, bCreate, false);
            P--;
            T[P].Type = ETokenType::Identifier;
        }
        if (!bCreate)
        {
            SkipToSemicolon();
            return;
        }
        const FType Type = ParseType(Outer);
        do
        {
            const std::string Name = ExpectIdent();
            FType Element = Type;
            Element.ArrayDim = ParseArraySize(Outer);
            UProperty* Property = NewProperty(Outer, FName(Name.c_str()), Element, Flags);
            Property->Category = Category;
            AddChild(Outer, Property);
        } while (Match(","));
        Expect(";");
    }

    // an enum after its "enum" keyword. leaves the name token behind it when declared inline, for the var to read
    void ParseEnum(UStruct* Outer, bool bCreate, bool bStatement)
    {
        const size_t NamePos = P;
        const std::string Name = ExpectIdent();
        Expect("{");
        std::vector<std::string> Tags;
        while (!Match("}"))
        {
            Tags.push_back(ExpectIdent());
            Match(",");
        }
        if (bStatement)
            Match(";");
        else
        {
            // the var that follows reads the enum's name as its type
            T.insert(T.begin() + P, T[NamePos]);
        }
        if (!bCreate)
            return;
        UEnum* Enum = static_cast<UEnum*>(UObject::StaticConstructObject(UEnum::StaticClass(), Outer, FName(Name.c_str()), RF_Public));
        for (const std::string& Tag : Tags)
            Enum->Names.AddItem(FName(Tag.c_str()));
        AddChild(Outer, Enum);
    }

    void ParseStruct(UStruct* Outer, bool bCreate, bool bStatement)
    {
        while (Peek().Type == ETokenType::Identifier && !Peek(1).Is("{") && !Peek(1).IsWord("extends"))
            Next(); // native, export and the like
        const size_t NamePos = P;
        const std::string Name = ExpectIdent();
        UStruct* Super = nullptr;
        if (MatchWord("extends"))
        {
            const std::string SuperName = ExpectIdent();
            Super = FindStructNamed(Outer, SuperName);
        }
        UStruct* Struct = nullptr;
        if (bCreate)
        {
            Struct = static_cast<UStruct*>(UObject::StaticConstructObject(UStruct::StaticClass(), Outer, FName(Name.c_str()), RF_Public));
            Struct->SuperField = Super;
            AddChild(Outer, Struct);
        }
        Expect("{");
        while (!Match("}"))
        {
            if (MatchWord("var"))
                ParseVar(bCreate ? Struct : Outer, bCreate);
            else if (Peek().IsWord("structdefaultproperties") || Peek().IsWord("cppstruct") || Peek().IsWord("structcpptext"))
            {
                Next();
                SkipBlock();
            }
            else if (!Match(";"))
                Fail("unexpected '" + Peek().Text + "' in struct " + Name);
        }
        if (bStatement)
            Match(";");
        else
            T.insert(T.begin() + P, T[NamePos]);
        if (bCreate)
        {
            FArchive Ar;
            Struct->Link(Ar, 1);
        }
    }

    void ParseConst(UStruct* Outer, bool bCreate)
    {
        const std::string Name = ExpectIdent();
        Expect("=");
        std::string Value;
        while (!Peek().Is(";"))
        {
            const FToken& Tok = Next();
            Value += Tok.Type == ETokenType::String ? "\"" + Tok.Text + "\"" : Tok.Type == ETokenType::Name ? "'" + Tok.Text + "'" : Tok.Text;
        }
        Expect(";");
        if (!bCreate)
            return;
        UConst* Const = static_cast<UConst*>(UObject::StaticConstructObject(UConst::StaticClass(), Outer, FName(Name.c_str()), RF_Public));
        Const->Value = FString(Value.c_str());
        AddChild(Outer, Const);
    }

    // a function header after its modifiers have been read
    void ParseFunction(UState* Owner, DWORD Flags, INT NativeIndex, bool bCreate)
    {
        const std::string Kind = Lower(Next().Text);
        BYTE Precedence = 0;
        if (Kind == "event")
            Flags |= FUNC_Event;
        else if (Kind == "delegate")
            Flags |= FUNC_Delegate;
        else if (Kind == "operator" || Kind == "preoperator" || Kind == "postoperator")
        {
            Flags |= FUNC_Operator;
            if (Kind == "preoperator")
                Flags |= FUNC_PreOperator;
            if (Match("("))
            {
                Precedence = static_cast<BYTE>(Next().IntValue);
                Expect(")");
            }
        }
        // a return type comes first unless the name is followed by its parameters
        FType ReturnType;
        const bool bOperator = (Flags & FUNC_Operator) != 0;
        if (!(Peek().Type == ETokenType::Identifier && Peek(1).Is("(")) || bOperator)
            ReturnType = ParseType(Owner);
        std::string Name = Next().Text;
        if (bOperator && Peek().Is("(") == false)
            Name += Next().Text;
        Expect("(");

        UFunction* Function = nullptr;
        if (bCreate)
        {
            // constructing over an existing function reuses it, and adding it again cuts the field chain after it
            if (bExtend)
                for (UField* Field = Owner->Children; Field; Field = Field->Next)
                    if (Field->IsA(UFunction::StaticClass()) && !appStricmp(Field->GetName(), Name.c_str()))
                        Fail("an extended class can only add functions; " + Name + " is already there");
            Function = static_cast<UFunction*>(UObject::StaticConstructObject(UFunction::StaticClass(), Owner, FName(Name.c_str()), RF_Public));
            Function->FunctionFlags = Flags;
            Function->iNative = static_cast<_WORD>(NativeIndex);
            Function->OperPrecedence = Precedence;
            Function->FriendlyName = FName(Name.c_str());
            Function->RepOffset = 0xFFFF;
        }
        else
        {
            for (UField* Field = Owner->Children; Field; Field = Field->Next)
            {
                if (Field->IsA(UFunction::StaticClass()) && !appStricmp(Field->GetName(), Name.c_str()))
                    Function = static_cast<UFunction*>(Field);
            }
            if (!Function && !bVerify)
                Fail("no function " + Name + " to extend");
        }

        while (!Match(")"))
        {
            DWORD ParmFlags = CPF_Parm;
            for (bool bFound = true; bFound;)
            {
                bFound = true;
                if (MatchWord("optional"))
                    ParmFlags |= CPF_OptionalParm;
                else if (MatchWord("out"))
                    ParmFlags |= CPF_OutParm;
                else if (MatchWord("coerce"))
                    ParmFlags |= CPF_CoerceParm;
                else if (MatchWord("skip"))
                    ParmFlags |= CPF_SkipParm;
                else if (MatchWord("const"))
                    ;
                else
                    bFound = false;
            }
            FType ParmType = ParseType(Owner);
            const std::string ParmName = ExpectIdent();
            ParmType.ArrayDim = ParseArraySize(Owner);
            if (bCreate)
                AddChild(Function, NewProperty(Function, FName(ParmName.c_str()), ParmType, ParmFlags));
            Match(",");
        }
        if (bCreate && ReturnType.Kind != EKind::None)
            AddChild(Function, NewProperty(Function, FName(TEXT("ReturnValue")), ReturnType, CPF_Parm | CPF_OutParm | CPF_ReturnParm));
        MatchWord("const");

        if (Match(";"))
        {
            if (bCreate)
                AddChild(Owner, Function);
            return;
        }
        if (!Peek().Is("{"))
            Fail("expected a function body");
        if (bCreate)
        {
            Function->FunctionFlags |= FUNC_Defined;
            AddChild(Owner, Function);
        }
        FBody Body;
        Body.Owner = Function;
        Body.Begin = P + 1;
        SkipBlock();
        Body.End = P - 1;
        Body.bNew = bCreate;
        if (Function)
            Bodies.push_back(Body);
    }

    // reads function modifiers; true when a function declaration follows them
    bool ParseFunctionModifiers(DWORD& Flags, INT& NativeIndex)
    {
        const size_t Start = P;
        for (;;)
        {
            const FToken& Tok = Peek();
            if (Tok.IsWord("function") || Tok.IsWord("event") || Tok.IsWord("delegate") || Tok.IsWord("operator") || Tok.IsWord("preoperator")
                || Tok.IsWord("postoperator"))
                return true;
            if (Tok.IsWord("native") || Tok.IsWord("intrinsic"))
            {
                Next();
                Flags |= FUNC_Native;
                if (Match("("))
                {
                    NativeIndex = Next().IntValue;
                    Expect(")");
                }
                continue;
            }
            static const struct { const char* Word; DWORD Flag; } Modifiers[] = {
                {"final", FUNC_Final}, {"simulated", FUNC_Simulated}, {"static", FUNC_Static}, {"singular", FUNC_Singular},
                {"latent", FUNC_Latent}, {"iterator", FUNC_Iterator}, {"exec", FUNC_Exec}, {"private", FUNC_Private},
                {"protected", FUNC_Protected}, {"public", FUNC_Public}, {"reliable", FUNC_NetReliable}, {"unreliable", 0},
                {"noexport", 0},
            };
            bool bFound = false;
            for (const auto& M : Modifiers)
            {
                if (Tok.IsWord(M.Word))
                {
                    Next();
                    Flags |= M.Flag;
                    bFound = true;
                    break;
                }
            }
            if (!bFound)
            {
                P = Start;
                return false;
            }
        }
    }

    void ParseState(bool bCreate, DWORD StateFlags)
    {
        if (Match("("))
            Expect(")");
        const std::string Name = ExpectIdent();
        UState* Super = nullptr;
        if (MatchWord("extends"))
        {
            const std::string SuperName = ExpectIdent();
            Super = FindInScope<UState>(Class, FName(SuperName.c_str(), FNAME_Find));
        }
        UState* State = nullptr;
        for (UField* Field = Class->Children; Field; Field = Field->Next)
        {
            if (Field->GetClass() == UState::StaticClass() && !appStricmp(Field->GetName(), Name.c_str()))
                State = static_cast<UState*>(Field);
        }
        if (bCreate && !State)
        {
            State = static_cast<UState*>(UObject::StaticConstructObject(UState::StaticClass(), Class, FName(Name.c_str()), RF_Public));
            State->SuperField = Super ? Super : FindInScope<UState>(Class->GetSuperClass(), FName(Name.c_str(), FNAME_Find));
            State->StateFlags = StateFlags;
            State->LabelTableOffset = 0xFFFF;
            AddChild(Class, State);
        }
        Expect("{");
        if (MatchWord("ignores"))
            SkipToSemicolon();
        while (!Peek().Is("}"))
        {
            DWORD Flags = 0;
            INT NativeIndex = 0;
            if (ParseFunctionModifiers(Flags, NativeIndex))
            {
                ParseFunction(State, Flags, NativeIndex, bCreate);
                continue;
            }
            // the rest is the state's code, up to the closing brace
            FBody Body;
            Body.Owner = State;
            Body.Begin = P;
            Body.bNew = bCreate;
            for (int Depth = 0;;)
            {
                if (Peek().Is("{"))
                    Depth++;
                else if (Peek().Is("}"))
                {
                    if (!Depth)
                        break;
                    Depth--;
                }
                Next();
            }
            Body.End = P;
            if (State)
                Bodies.push_back(Body);
        }
        Expect("}");
    }

    // ---- header and members

    void ParseHeader(UPackage* Package)
    {
        if (MatchWord("extend"))
        {
            bExtend = true;
            if (!MatchWord("class"))
                Fail("expected 'class'");
            const std::string Name = ExpectIdent();
            Class = static_cast<UClass*>(UObject::StaticFindObject(UClass::StaticClass(), Package, Name.c_str()));
            if (!Class)
                Fail("no class " + Name + " in " + Package->GetName() + " to extend");
            Expect(";");
            return;
        }
        if (!MatchWord("class"))
            Fail("expected 'class'");
        const std::string Name = ExpectIdent();
        if (!MatchWord("extends") && !MatchWord("expands"))
            Fail("expected 'extends'");
        ParentName = ExpectIdent();
        if (bVerify)
        {
            SkipToSemicolon();
            return;
        }
        if (UObject::StaticFindObject(UClass::StaticClass(), Package, Name.c_str()))
            Fail("class " + Name + " is already in " + Package->GetName() + "; use 'extend class'");
        UClass* Parent = FindClassNamed(ParentName);
        if (!Parent)
            Fail("unknown parent class " + ParentName);
        Class = static_cast<UClass*>(UObject::StaticConstructObject(UClass::StaticClass(), Package, FName(Name.c_str()), RF_Public | RF_Standalone));
        Class->SuperField = Parent;
        Class->ClassFlags = (Parent->ClassFlags & CLASS_Inherit) | CLASS_Compiled | CLASS_Parsed;
        Class->ClassWithin = Parent->ClassWithin;
        Class->ClassConfigName = Parent->ClassConfigName;
        Class->LabelTableOffset = 0xFFFF;
        while (!Match(";"))
        {
            if (MatchWord("within"))
                Class->ClassWithin = FindClassNamed(ExpectIdent());
            else if (MatchWord("abstract"))
                Class->ClassFlags |= CLASS_Abstract;
            else if (MatchWord("transient"))
                Class->ClassFlags |= CLASS_Transient;
            else if (MatchWord("perobjectconfig"))
                Class->ClassFlags |= CLASS_PerObjectConfig;
            else if (MatchWord("editinlinenew"))
                Class->ClassFlags |= CLASS_EditInlineNew;
            else if (MatchWord("config"))
            {
                Class->ClassFlags |= CLASS_Config;
                if (Match("("))
                {
                    Class->ClassConfigName = FName(ExpectIdent().c_str());
                    Expect(")");
                }
            }
            else if (Peek().Type == ETokenType::Identifier)
            {
                // native, placeable, hidecategories(...) and the like change nothing the compiler keeps
                Next();
                if (Peek().Is("("))
                {
                    while (!Match(")"))
                        Next();
                }
            }
            else
                Fail("unexpected '" + Peek().Text + "' in the class header");
        }
    }

    void ParseMembers()
    {
        const bool bCreate = !bVerify;
        while (Peek().Type != ETokenType::End)
        {
            if (MatchWord("var"))
            {
                ParseVar(Class, bCreate);
                continue;
            }
            if (MatchWord("const"))
            {
                ParseConst(Class, bCreate);
                continue;
            }
            if (MatchWord("enum"))
            {
                ParseEnum(Class, bCreate, true);
                continue;
            }
            if (MatchWord("struct"))
            {
                ParseStruct(Class, bCreate, true);
                continue;
            }
            if (MatchWord("replication") || MatchWord("cpptext"))
            {
                SkipBlock();
                continue;
            }
            if (MatchWord("defaultproperties"))
            {
                Expect("{");
                DefaultsBegin = T[P - 1].EndPos;
                SkipBlockBody();
                DefaultsEnd = T[P - 1].Pos;
                continue;
            }
            if (Match(";"))
                continue;
            DWORD StateFlags = 0;
            const size_t Start = P;
            while (Peek().IsWord("auto") || Peek().IsWord("simulated"))
            {
                if (Next().IsWord("auto"))
                    StateFlags |= STATE_Auto;
                else
                    StateFlags |= STATE_Simulated;
            }
            if (MatchWord("state"))
            {
                ParseState(bCreate, StateFlags);
                continue;
            }
            P = Start;
            DWORD Flags = 0;
            INT NativeIndex = 0;
            if (ParseFunctionModifiers(Flags, NativeIndex))
            {
                // an extended class gets new functions; ones it already has are an error
                ParseFunction(Class, Flags, NativeIndex, bCreate);
                continue;
            }
            Fail("unexpected '" + Peek().Text + "'");
        }
    }

    // the rest of a block whose '{' was just read
    void SkipBlockBody()
    {
        for (int Depth = 1; Depth > 0;)
        {
            const FToken& Tok = Next();
            if (Tok.Type == ETokenType::End)
                Fail("unexpected end of file in a block");
            if (Tok.Is("{"))
                Depth++;
            else if (Tok.Is("}"))
                Depth--;
        }
    }
};

// ------------------------------------------------------------------------------------------------ code generation

class FCodeGen
{
public:
    FCodeGen(FUnit& InUnit, UClass* InClass, UStruct* InOwner) : U(InUnit), Class(InClass)
    {
        Function = Cast<UFunction>(InOwner);
        State = Function ? Cast<UState>(Function->GetOuter()) : Cast<UState>(InOwner);
        if (State == Class)
            State = nullptr;
    }

    FUnit& U;
    UClass* Class;
    UState* State = nullptr;
    UFunction* Function = nullptr;
    FCode Script;
    // where the last bare return and stop ended, and every place a forward jump lands
    size_t BareReturnEnd = static_cast<size_t>(-1);
    size_t StopEnd = static_cast<size_t>(-1);
    std::set<size_t> Targets;

    struct FNest
    {
        bool bLoop = false;
        bool bForEach = false;
        std::vector<size_t> Breaks;
        std::vector<size_t> Continues;
    };
    std::vector<FNest> Nests;
    std::map<std::string, size_t> Labels;
    std::vector<std::pair<size_t, std::string>> LabelFixups;
    std::map<std::string, size_t> StateLabels;

    // ---- operators

    struct FOperators
    {
        std::map<std::string, int> Precedence;
        std::map<std::string, std::vector<UFunction*>> Functions;
    };
    FOperators& Operators()
    {
        static std::map<UClass*, FOperators> Cache;
        auto Found = Cache.find(Class);
        if (Found != Cache.end())
            return Found->second;
        FOperators& Ops = Cache[Class];
        for (TFieldIterator<UFunction> It(Class); It; ++It)
        {
            if (!(It->FunctionFlags & FUNC_Operator))
                continue;
            const std::string Sym = Lower(*It->FriendlyName);
            Ops.Functions[Sym].push_back(*It);
            if (!(It->FunctionFlags & FUNC_PreOperator) && FunctionParms(*It).size() == 2)
                Ops.Precedence[Sym] = It->OperPrecedence;
        }
        return Ops;
    }

    // ---- coercion

    void Coerce(FExpr& E, const FType& To, bool bExplicit, const char* What)
    {
        if (E.bIntConst && To.Kind == EKind::Byte && SameType(E.Type, FType::Of(EKind::Int)) && E.IntValue >= 0 && E.IntValue < 256)
        {
            E.Code.clear();
            Put(E.Code, EX_ByteConst);
            Put(E.Code, static_cast<BYTE>(E.IntValue));
            E.Type = To;
            E.bIntConst = false;
            return;
        }
        const FConversion Conv = GetConversion(E.Type, To, bExplicit, E.bNone);
        if (!Conv.bAllowed)
            U.Fail(std::string("can't convert ") + TypeName(E.Type) + " to " + TypeName(To) + " for " + What);
        if (Conv.Token)
        {
            FCode Cast;
            Put(Cast, EX_PrimitiveCast);
            Put(Cast, Conv.Token);
            Append(Cast, E.Code);
            E.Code = Cast;
            E.bLValue = false;
            E.Property = nullptr;
        }
        E.Type = To;
        E.bIntConst = false;
    }

    // ---- variables

    FExpr Variable(UProperty* Property, BYTE Token)
    {
        FExpr E;
        if (Property->IsA(UBoolProperty::StaticClass()))
            Put(E.Code, EX_BoolVariable);
        Put(E.Code, Token);
        PutObject(E.Code, Property);
        E.Type = TypeOfProperty(Property);
        E.Property = Property;
        E.bLValue = true;
        return E;
    }

    // Object's Outer and Class read as the within class and as the object's own class, as the original compiler had it
    static FExpr Narrow(FExpr E, UClass* Owner)
    {
        if (E.Property && E.Property->GetOuter() == UObject::StaticClass())
        {
            if (!appStricmp(E.Property->GetName(), TEXT("Outer")) && Owner->ClassWithin && Owner->ClassWithin != UObject::StaticClass())
                E.Type = FType::ObjectOf(Owner->ClassWithin);
            else if (!appStricmp(E.Property->GetName(), TEXT("Class")))
                E.Type = FType::ClassOf(Owner);
        }
        return E;
    }

    UProperty* FindLocal(const std::string& Name)
    {
        if (!Function)
            return nullptr;
        const FName N(Name.c_str(), FNAME_Find);
        for (UField* Field = Function->Children; Field; Field = Field->Next)
        {
            if (Field->GetFName() == N && Field->IsA(UProperty::StaticClass()))
                return static_cast<UProperty*>(Field);
        }
        return nullptr;
    }

    static UProperty* FindMemberVar(UStruct* Scope, const std::string& Name)
    {
        const FName N(Name.c_str(), FNAME_Find);
        if (N == NAME_None)
            return nullptr;
        for (TFieldIterator<UProperty> It(Scope); It; ++It)
        {
            if (It->GetFName() == N)
                return *It;
        }
        return nullptr;
    }

    // a function visible from code in the given class and state: the state chain first, then the class chain
    static UFunction* FindFunctionFrom(UClass* InClass, UState* InState, const std::string& Name)
    {
        const FName N(Name.c_str(), FNAME_Find);
        if (N == NAME_None)
            return nullptr;
        for (UState* S = InState; S; S = Cast<UState>(S->SuperField))
        {
            if (S->IsA(UClass::StaticClass()))
                break;
            for (UField* Field = S->Children; Field; Field = Field->Next)
            {
                if (Field->GetFName() == N && Field->IsA(UFunction::StaticClass()))
                    return static_cast<UFunction*>(Field);
            }
        }
        for (TFieldIterator<UFunction> It(InClass); It; ++It)
        {
            if (It->GetFName() == N)
                return *It;
        }
        return nullptr;
    }

    // ---- calls

    enum class ECall
    {
        Virtual,
        Final,
        Global,
    };

    // the call's arguments, read from the source after its '('
    FExpr Call(UFunction* F, ECall Mode, const std::vector<FExpr>* PreParsed = nullptr)
    {
        FExpr E;
        if (F->iNative)
        {
            if (F->iNative < 256)
                Put(E.Code, static_cast<BYTE>(F->iNative));
            else
            {
                Put(E.Code, static_cast<BYTE>(EX_ExtendedNative + F->iNative / 256));
                Put(E.Code, static_cast<BYTE>(F->iNative % 256));
            }
        }
        else if (F->FunctionFlags & FUNC_Delegate)
        {
            Put(E.Code, EX_DelegateFunction);
            const std::string PropName = std::string("__") + F->GetName() + "__Delegate";
            UProperty* Prop = FindMemberVar(Class, PropName);
            PutObject(E.Code, Prop);
            PutName(E.Code, F->GetFName());
        }
        else if (Mode == ECall::Final || (F->FunctionFlags & FUNC_Final))
        {
            Put(E.Code, EX_FinalFunction);
            PutObject(E.Code, F);
        }
        else if (Mode == ECall::Global)
        {
            Put(E.Code, EX_GlobalFunction);
            PutName(E.Code, F->GetFName());
        }
        else
        {
            Put(E.Code, EX_VirtualFunction);
            PutName(E.Code, F->GetFName());
        }

        const std::vector<UProperty*> Parms = FunctionParms(F);
        UClass* FirstArgClass = nullptr;
        size_t SkipPos = 0;
        int MissingRun = 0;
        bool bClosed = PreParsed != nullptr;
        for (size_t i = 0; i < Parms.size(); i++)
        {
            UProperty* Parm = Parms[i];
            FExpr Arg;
            bool bHave = false;
            if (PreParsed)
            {
                if (i < PreParsed->size() && !(*PreParsed)[i].Code.empty())
                {
                    Arg = (*PreParsed)[i];
                    bHave = true;
                }
            }
            else if (!bClosed)
            {
                if (U.Peek().Is(")"))
                    bClosed = true;
                else if (U.Peek().Is(","))
                    U.Next();
                else
                {
                    Arg = Expression();
                    bHave = true;
                    if (!U.Peek().Is(")"))
                        U.Expect(",");
                }
            }
            if (!bHave)
            {
                if (!(Parm->PropertyFlags & CPF_OptionalParm))
                    U.Fail(std::string("missing parameter ") + Parm->GetName() + " of " + F->GetName());
                // a gap takes an EX_Nothing; parameters left off the end take nothing at all
                MissingRun++;
                continue;
            }
            for (; MissingRun; MissingRun--)
                Put(E.Code, EX_Nothing);
            const FType ParmType = TypeOfProperty(Parm);
            if (Parm->PropertyFlags & CPF_OutParm)
            {
                if (!Arg.bLValue)
                    U.Fail(std::string("parameter ") + Parm->GetName() + " of " + F->GetName() + " needs a variable");
                if (!SameType(Arg.Type.Element(), ParmType.Element()) && !GetConversion(Arg.Type, ParmType, false, false).bAllowed)
                    U.Fail(std::string("parameter ") + Parm->GetName() + " of " + F->GetName() + " needs a " + TypeName(ParmType));
            }
            else
            {
                if (i == 0 && Arg.Type.IsClass())
                    FirstArgClass = Arg.Type.MetaClass;
                Coerce(Arg, ParmType.Element(), (Parm->PropertyFlags & CPF_CoerceParm) != 0, Parm->GetName());
            }
            if (Parm->PropertyFlags & CPF_SkipParm)
            {
                // the skip runs to the end of the call, past its EX_EndFunctionParms
                Put(E.Code, EX_Skip);
                SkipPos = E.Code.size();
                PutWord(E.Code, 0);
            }
            Append(E.Code, Arg.Code);
        }
        if (!PreParsed)
        {
            if (!bClosed && !U.Peek().Is(")"))
                U.Fail(std::string("too many parameters for ") + F->GetName());
            U.Expect(")");
        }
        Put(E.Code, EX_EndFunctionParms);
        if (SkipPos)
            PatchWord(E.Code, SkipPos, static_cast<_WORD>(E.Code.size() - SkipPos - 2));
        if (UProperty* Return = FunctionReturn(F))
        {
            E.Type = TypeOfProperty(Return);
            // a function that takes a class first and returns an object returns an object of that class, as Spawn does
            if (E.Type.Kind == EKind::Object && !E.Type.IsClass() && FirstArgClass && Parms.size()
                && TypeOfProperty(Parms[0]).IsClass() && FirstArgClass->IsChildOf(E.Type.Class))
                E.Type.Class = FirstArgClass;
        }
        return E;
    }

    FExpr Operator(const std::string& Sym, std::vector<FExpr> Args, bool bPre)
    {
        FOperators& Ops = Operators();
        auto Found = Ops.Functions.find(Lower(Sym));
        UFunction* Best = nullptr;
        INT BestCost = 0x7fffffff;
        if (Found != Ops.Functions.end())
        {
            for (UFunction* F : Found->second)
            {
                const std::vector<UProperty*> Parms = FunctionParms(F);
                if (Parms.size() != Args.size())
                    continue;
                if (Args.size() == 1 && ((F->FunctionFlags & FUNC_PreOperator) != 0) != bPre)
                    continue;
                INT Cost = 0;
                bool bOk = true;
                for (size_t i = 0; i < Parms.size() && bOk; i++)
                {
                    const FType ParmType = TypeOfProperty(Parms[i]);
                    if (Parms[i]->PropertyFlags & CPF_OutParm)
                    {
                        bOk = Args[i].bLValue && SameType(Args[i].Type.Element(), ParmType);
                        continue;
                    }
                    if (Args[i].bIntConst && ParmType.Kind == EKind::Byte)
                    {
                        Cost += 1;
                        continue;
                    }
                    const FConversion Conv = GetConversion(Args[i].Type.Element(), ParmType, (Parms[i]->PropertyFlags & CPF_CoerceParm) != 0, Args[i].bNone);
                    bOk = Conv.bAllowed;
                    Cost += Conv.Cost;
                }
                if (bOk && Cost < BestCost)
                {
                    Best = F;
                    BestCost = Cost;
                }
            }
        }
        if (!Best)
        {
            // structs without their own operator compare member by member
            if (Args.size() == 2 && (Sym == "==" || Sym == "!=") && Args[0].Type.Kind == EKind::Struct && SameType(Args[0].Type, Args[1].Type))
            {
                FExpr E;
                Put(E.Code, Sym == "==" ? EX_StructCmpEq : EX_StructCmpNe);
                PutObject(E.Code, Args[0].Type.Struct);
                Append(E.Code, Args[0].Code);
                Append(E.Code, Args[1].Code);
                E.Type = FType::Of(EKind::Bool);
                return E;
            }
            std::string Types;
            for (const FExpr& A : Args)
                Types += (Types.empty() ? "" : ", ") + TypeName(A.Type);
            U.Fail("no operator " + Sym + " for " + Types);
        }
        return Call(Best, ECall::Virtual, &Args);
    }

    // ---- expressions

    FExpr Expression(int MaxPrecedence = 255)
    {
        FExpr Left = Unary();
        for (;;)
        {
            const FToken& Tok = U.Peek();
            if (Tok.Type != ETokenType::Symbol && Tok.Type != ETokenType::Identifier)
                break;
            const std::string Sym = Lower(Tok.Text);
            FOperators& Ops = Operators();
            auto Found = Ops.Precedence.find(Sym);
            if (Found == Ops.Precedence.end() || Found->second > MaxPrecedence)
                break;
            U.Next();
            FExpr Right = Expression(Found->second - 1);
            Left = Operator(Sym, {Left, Right}, false);
        }
        return Left;
    }

    FExpr Unary()
    {
        const FToken& Tok = U.Peek();
        if (Tok.Is("-") && (U.Peek(1).Type == ETokenType::Int || U.Peek(1).Type == ETokenType::Float))
        {
            U.Next();
            const FToken& Num = U.Next();
            return Postfix(Num.Type == ETokenType::Int ? IntLiteral(-Num.IntValue) : FloatLiteral(-Num.FloatValue));
        }
        for (const char* Sym : {"!", "-", "~", "++", "--"})
        {
            if (U.Match(Sym))
            {
                FExpr Operand = Unary();
                return Operator(Sym, {Operand}, true);
            }
        }
        return Postfix(Primary());
    }

    FExpr IntLiteral(INT V)
    {
        FExpr E;
        E.Code = IntConstCode(V);
        E.Type = FType::Of(EKind::Int);
        E.bIntConst = true;
        E.IntValue = V;
        return E;
    }

    FExpr FloatLiteral(FLOAT V)
    {
        FExpr E;
        Put(E.Code, EX_FloatConst);
        PutFloat(E.Code, V);
        E.Type = FType::Of(EKind::Float);
        return E;
    }

    FExpr StringLiteral(const std::string& S)
    {
        FExpr E;
        bool bWide = false;
        for (unsigned char C : S)
            bWide |= C >= 0x80;
        if (bWide)
        {
            Put(E.Code, EX_UnicodeStringConst);
            for (unsigned char C : S)
                PutWord(E.Code, C);
            PutWord(E.Code, 0);
        }
        else
        {
            Put(E.Code, EX_StringConst);
            E.Code.insert(E.Code.end(), S.begin(), S.end());
            Put(E.Code, 0);
        }
        E.Type = FType::Of(EKind::String);
        return E;
    }

    FExpr NameLiteral(const std::string& S)
    {
        FExpr E;
        Put(E.Code, EX_NameConst);
        PutName(E.Code, FName(S.c_str()));
        E.Type = FType::Of(EKind::Name);
        return E;
    }

    FExpr ByteLiteral(BYTE V, UEnum* Enum)
    {
        FExpr E;
        Put(E.Code, EX_ByteConst);
        Put(E.Code, V);
        E.Type = FType::Of(EKind::Byte);
        E.Type.Enum = Enum;
        return E;
    }

    FExpr ConstExpr(UConst* Const)
    {
        std::string Value = *Const->Value;
        std::string Error;
        std::vector<FToken> Tokens = TokenizeScript(Value, Error);
        if (Tokens.empty())
            U.Fail("bad const " + std::string(Const->GetName()));
        bool bNegative = Tokens[0].Is("-");
        const FToken& Tok = Tokens[bNegative ? 1 : 0];
        switch (Tok.Type)
        {
        case ETokenType::Int: return IntLiteral(bNegative ? -Tok.IntValue : Tok.IntValue);
        case ETokenType::Float: return FloatLiteral(bNegative ? -Tok.FloatValue : Tok.FloatValue);
        case ETokenType::String: return StringLiteral(Tok.Text);
        case ETokenType::Name: return NameLiteral(Tok.Text);
        case ETokenType::Identifier:
            if (Tok.IsWord("true") || Tok.IsWord("false"))
            {
                FExpr E;
                Put(E.Code, Tok.IsWord("true") ? EX_True : EX_False);
                E.Type = FType::Of(EKind::Bool);
                return E;
            }
            break;
        default:
            break;
        }
        U.Fail("unsupported const " + std::string(Const->GetName()));
    }

    // Class'Package.Object'
    FExpr ObjectLiteral(const std::string& ClassName, const std::string& Path)
    {
        UClass* ObjClass = FindClassNamed(ClassName);
        if (!ObjClass)
            U.Fail("unknown class " + ClassName);
        UObject* Object = nullptr;
        if (ObjClass == UClass::StaticClass())
            Object = FindClassNamed(Path.substr(Path.rfind('.') == std::string::npos ? 0 : Path.rfind('.') + 1));
        if (!Object)
            Object = UObject::StaticFindObject(ObjClass, ANY_PACKAGE, Path.c_str());
        if (!Object)
            Object = UObject::StaticLoadObject(ObjClass, nullptr, Path.c_str(), nullptr, LOAD_NoThrow, nullptr);
        if (!Object)
            U.Fail("can't find " + ClassName + "'" + Path + "'");
        FExpr E;
        Put(E.Code, EX_ObjectConst);
        PutObject(E.Code, Object);
        E.Type = ObjClass == UClass::StaticClass() ? FType::ClassOf(static_cast<UClass*>(Object)) : FType::ObjectOf(ObjClass);
        return E;
    }

    FExpr PrimitiveCast(EKind Kind, const FType* StructType)
    {
        U.Expect("(");
        FExpr E = Expression();
        U.Expect(")");
        FType To = StructType ? *StructType : FType::Of(Kind);
        if (E.bIntConst && Kind == EKind::Byte)
        {
            Coerce(E, To, true, "a cast");
            return E;
        }
        // int(N) of a literal can only come from a byte: an int needs no cast, so the decompiler shows one only for a byte
        if (E.bIntConst && Kind == EKind::Int && E.IntValue >= 0 && E.IntValue < 256)
            E = ByteLiteral(static_cast<BYTE>(E.IntValue), nullptr);
        const FConversion Conv = GetConversion(E.Type, To, true, E.bNone);
        if (!Conv.bAllowed)
            U.Fail("can't cast " + TypeName(E.Type) + " to " + TypeName(To));
        if (Conv.Token)
        {
            FCode C;
            Put(C, EX_PrimitiveCast);
            Put(C, Conv.Token);
            Append(C, E.Code);
            E.Code = C;
        }
        E.Type = To;
        E.bLValue = false;
        E.Property = nullptr;
        E.bIntConst = false;
        return E;
    }

    FExpr Primary()
    {
        const FToken Tok = U.Next();
        switch (Tok.Type)
        {
        case ETokenType::Int: return IntLiteral(Tok.IntValue);
        case ETokenType::Float: return FloatLiteral(Tok.FloatValue);
        case ETokenType::String: return StringLiteral(Tok.Text);
        case ETokenType::Name: return NameLiteral(Tok.Text);
        case ETokenType::Symbol:
            if (Tok.Is("("))
            {
                FExpr E = Expression();
                U.Expect(")");
                return E;
            }
            U.Fail("unexpected '" + Tok.Text + "'");
        case ETokenType::End:
            U.Fail("unexpected end of file");
        case ETokenType::Identifier:
            break;
        }
        const std::string Word = Tok.Text;
        const std::string L = Lower(Word);

        if (L == "true" || L == "false")
        {
            FExpr E;
            Put(E.Code, L == "true" ? EX_True : EX_False);
            E.Type = FType::Of(EKind::Bool);
            return E;
        }
        if (L == "none")
        {
            FExpr E;
            Put(E.Code, EX_NoObject);
            E.Type = FType::ObjectOf(UObject::StaticClass());
            E.bNone = true;
            return E;
        }
        if (L == "self")
        {
            FExpr E;
            Put(E.Code, EX_Self);
            E.Type = FType::ObjectOf(Class);
            return E;
        }
        if (L == "super")
        {
            UClass* From = nullptr;
            if (U.Match("("))
            {
                From = FindClassNamed(U.ExpectIdent());
                U.Expect(")");
            }
            U.Expect(".");
            const std::string Name = U.ExpectIdent();
            UFunction* F = nullptr;
            if (From)
                F = FindFunctionFrom(From, nullptr, Name);
            else if (State)
            {
                F = FindFunctionFrom(Class, Cast<UState>(State->SuperField), Name);
                if (F && F->GetOuter() == State)
                    F = nullptr;
            }
            else
                F = FindFunctionFrom(Class->GetSuperClass(), nullptr, Name);
            if (!F)
                U.Fail("no super function " + Name);
            U.Expect("(");
            return Call(F, ECall::Final);
        }
        if (L == "global")
        {
            U.Expect(".");
            const std::string Name = U.ExpectIdent();
            UFunction* F = FindFunctionFrom(Class, nullptr, Name);
            if (!F)
                U.Fail("no function " + Name);
            U.Expect("(");
            return Call(F, ECall::Global);
        }
        if (L == "default" && U.Peek().Is("."))
        {
            U.Next();
            const std::string Name = U.ExpectIdent();
            UProperty* Prop = FindMemberVar(Class, Name);
            if (!Prop)
                U.Fail("no variable " + Name);
            return Narrow(Variable(Prop, EX_DefaultVariable), Class);
        }
        if (L == "static" && U.Peek().Is("."))
        {
            U.Next();
            const std::string Name = U.ExpectIdent();
            UFunction* F = FindFunctionFrom(Class, State, Name);
            if (!F)
                U.Fail("no function " + Name);
            U.Expect("(");
            return Call(F, ECall::Virtual);
        }
        if (L == "class")
        {
            if (U.Peek().Type == ETokenType::Name)
                return ObjectLiteral(Word, U.Next().Text);
            if (U.Match("<"))
            {
                UClass* Meta = FindClassNamed(U.ExpectIdent());
                U.ExpectClose();
                U.Expect("(");
                FExpr E = Expression();
                U.Expect(")");
                FCode C;
                Put(C, EX_MetaCast);
                PutObject(C, Meta);
                Append(C, E.Code);
                E.Code = C;
                E.Type = FType::ClassOf(Meta);
                E.bLValue = false;
                return E;
            }
        }
        if ((L == "vect" || L == "rot") && U.Peek().Is("("))
        {
            U.Next();
            FExpr E;
            Put(E.Code, L == "vect" ? EX_VectorConst : EX_RotationConst);
            for (int i = 0; i < 3; i++)
            {
                const bool bNeg = U.Match("-");
                const FToken& N = U.Next();
                if (L == "vect")
                    PutFloat(E.Code, (bNeg ? -1.f : 1.f) * (N.Type == ETokenType::Float ? N.FloatValue : static_cast<FLOAT>(N.IntValue)));
                else
                    PutInt(E.Code, (bNeg ? -1 : 1) * N.IntValue);
                if (i < 2)
                    U.Expect(",");
            }
            U.Expect(")");
            E.Type.Kind = EKind::Struct;
            E.Type.Struct = FindStructNamed(Class, L == "vect" ? "Vector" : "Rotator");
            return E;
        }
        if (L == "arraycount" && U.Peek().Is("("))
        {
            U.Next();
            FExpr Inner = Expression();
            U.Expect(")");
            return IntLiteral(Inner.Type.ArrayDim);
        }
        if (L == "new")
        {
            FExpr E;
            Put(E.Code, EX_New);
            FCode Parts[3];
            for (FCode& Part : Parts)
                Put(Part, EX_Nothing);
            if (U.Match("("))
            {
                for (int i = 0; i < 3 && !U.Peek().Is(")"); i++)
                {
                    FExpr Part = Expression();
                    Coerce(Part, i == 0 ? FType::ObjectOf(UObject::StaticClass()) : i == 1 ? FType::Of(EKind::String) : FType::Of(EKind::Int), false, "new");
                    Parts[i] = Part.Code;
                    U.Match(",");
                }
                U.Expect(")");
            }
            for (const FCode& Part : Parts)
                Append(E.Code, Part);
            FExpr ClassExpr = Unary();
            Append(E.Code, ClassExpr.Code);
            E.Type = FType::ObjectOf(ClassExpr.Type.MetaClass ? ClassExpr.Type.MetaClass : UObject::StaticClass());
            return E;
        }

        // casts by type name
        static const struct { const char* Word; EKind Kind; } Prims[] = {
            {"byte", EKind::Byte}, {"int", EKind::Int}, {"bool", EKind::Bool}, {"float", EKind::Float}, {"string", EKind::String}, {"name", EKind::Name},
        };
        if (U.Peek().Is("("))
        {
            for (const auto& Prim : Prims)
            {
                if (L == Prim.Word)
                    return PrimitiveCast(Prim.Kind, nullptr);
            }
            if (L == "vector" || L == "rotator")
            {
                FType S;
                S.Kind = EKind::Struct;
                S.Struct = FindStructNamed(Class, L == "vector" ? "Vector" : "Rotator");
                return PrimitiveCast(EKind::Struct, &S);
            }
        }

        // Class'Path' object literals
        if (U.Peek().Type == ETokenType::Name)
            return ObjectLiteral(Word, U.Next().Text);

        if (U.Peek().Is("("))
        {
            // a class name with an argument casts, even where a function has the same name
            UClass* CastClass = U.Peek(1).Is(")") ? nullptr : FindClassNamed(Word);
            if (UFunction* F = CastClass ? nullptr : FindFunctionFrom(Class, State, Word))
            {
                U.Next();
                return Call(F, ECall::Virtual);
            }
            if (CastClass)
            {
                U.Next();
                FExpr E = Expression();
                U.Expect(")");
                FCode C;
                if (E.Type.IsClass() && CastClass != UClass::StaticClass())
                    U.Fail("use class<X>(...) to cast a class");
                Put(C, EX_DynamicCast);
                PutObject(C, CastClass);
                Append(C, E.Code);
                E.Code = C;
                E.Type = FType::ObjectOf(CastClass);
                E.bLValue = false;
                E.Property = nullptr;
                return E;
            }
            if (UEnum* Enum = FindEnumNamed(Class, Word))
            {
                FExpr E = PrimitiveCast(EKind::Byte, nullptr);
                E.Type.Enum = Enum;
                return E;
            }
        }

        if (UProperty* Local = FindLocal(Word))
            return Variable(Local, EX_LocalVariable);
        if (UProperty* Member = FindMemberVar(Class, Word))
            return Narrow(Variable(Member, EX_InstanceVariable), Class);
        UEnum* Enum = nullptr;
        INT Value = 0;
        if (FindEnumTag(Class, Word, Enum, Value))
            return ByteLiteral(static_cast<BYTE>(Value), Enum);
        if (UConst* Const = FindConstNamed(Class, Word))
            return ConstExpr(Const);
        U.Fail("unknown name " + Word);
    }

    // members, elements and postfix operators after a primary expression
    FExpr Postfix(FExpr Left)
    {
        for (;;)
        {
            if (U.Match("."))
                Left = Member(Left);
            else if (U.Match("["))
            {
                FExpr Index = Expression();
                U.Expect("]");
                Coerce(Index, FType::Of(EKind::Int), false, "an index");
                FExpr E;
                if (Left.Type.Kind == EKind::Array && Left.Type.ArrayDim == 1)
                {
                    Put(E.Code, EX_DynArrayElement);
                    Append(E.Code, Index.Code);
                    Append(E.Code, Left.Code);
                    E.Type = *Left.Type.Inner;
                }
                else if (Left.Type.ArrayDim > 1)
                {
                    Put(E.Code, EX_ArrayElement);
                    Append(E.Code, Index.Code);
                    Append(E.Code, Left.Code);
                    E.Type = Left.Type.Element();
                }
                else
                    U.Fail("not an array");
                E.bLValue = Left.bLValue;
                E.Property = Left.Property;
                Left = E;
            }
            else if (U.Peek().Is("++") || U.Peek().Is("--"))
            {
                const std::string Sym = U.Next().Text;
                Left = Operator(Sym, {Left}, false);
            }
            else if (U.Peek().Is("!"))
            {
                // the decompiler writes a negation after its operand
                U.Next();
                Left = Operator("!", {Left}, true);
            }
            else if (U.Peek().Is("-") && EndsOperand(U.Peek(1)))
            {
                // and a minus sign too, when nothing that could be its right side follows
                U.Next();
                Left = Operator("-", {Left}, true);
            }
            else if (U.Peek().Type == ETokenType::Float && U.Peek().Text[0] == '.')
            {
                // "Obj.3": the decompiler's way of writing a constant read through another object
                const INT Value = atoi(U.Next().Text.c_str() + 1);
                FExpr Const = IntLiteral(Value);
                Left = Context(Left, Const, EX_Context);
            }
            else
                return Left;
        }
    }

    // a token that can't begin an operand, so a '-' before it ends one
    static bool EndsOperand(const FToken& Tok)
    {
        if (Tok.Type != ETokenType::Symbol)
            return false;
        for (const char* Sym : {"(", "!", "-", "~", "++", "--"})
        {
            if (Tok.Is(Sym))
                return false;
        }
        return true;
    }

    // wraps code that runs on another object (or on a class's default object), with the skip a None context needs
    static FExpr Context(const FExpr& Object, const FExpr& MemberExpr, BYTE Token)
    {
        FExpr E;
        Put(E.Code, Token);
        Append(E.Code, Object.Code);
        // the original compiler wrote 5, the size of the variable itself, as the skip of every context on Outer
        const bool bOuter = Object.Property && !appStricmp(Object.Property->GetName(), TEXT("Outer")) && Object.Property->GetOuter() == UObject::StaticClass();
        PutWord(E.Code, static_cast<_WORD>(bOuter ? 5 : MemberExpr.Code.size()));
        // a static array counts whole; strings and dynamic arrays count nothing, as the xbox clears none of them
        const bool bNoSize = MemberExpr.Type.Kind == EKind::String || MemberExpr.Type.Kind == EKind::Array;
        Put(E.Code, bNoSize ? 0 : static_cast<BYTE>(XboxSize(MemberExpr.Type.Element()) * MemberExpr.Type.ArrayDim));
        Append(E.Code, MemberExpr.Code);
        E.Type = MemberExpr.Type;
        E.Property = MemberExpr.Property;
        E.bLValue = MemberExpr.bLValue;
        return E;
    }

    FExpr Member(const FExpr& Left)
    {
        if (U.Peek().Type == ETokenType::Int)
            return Context(Left, IntLiteral(U.Next().IntValue), EX_Context);
        const std::string Name = U.ExpectIdent();
        const std::string L = Lower(Name);
        // "Obj.super(Class).F()": the decompiler's way of writing a final call on another object
        if (L == "super" && U.Peek().Is("(") && Left.Type.Kind == EKind::Object)
        {
            U.Next();
            UClass* From = FindClassNamed(U.ExpectIdent());
            U.Expect(")");
            U.Expect(".");
            const std::string FuncName = U.ExpectIdent();
            UFunction* F = From ? FindFunctionFrom(From, nullptr, FuncName) : nullptr;
            if (!F)
                U.Fail("no function " + FuncName);
            U.Expect("(");
            std::vector<FExpr> Args = ReadArgs(F);
            return Context(Left, Call(F, ECall::Final, &Args), EX_Context);
        }
        if (Left.Type.Kind == EKind::Struct)
        {
            UProperty* Prop = FindMemberVar(Left.Type.Struct, Name);
            if (!Prop)
                U.Fail("no member " + Name + " in " + TypeName(Left.Type));
            FExpr E;
            if (Prop->IsA(UBoolProperty::StaticClass()))
                Put(E.Code, EX_BoolVariable);
            Put(E.Code, EX_StructMember);
            PutObject(E.Code, Prop);
            Append(E.Code, Left.Code);
            E.Type = TypeOfProperty(Prop);
            E.Property = Prop;
            E.bLValue = Left.bLValue;
            return E;
        }
        if (Left.Type.Kind == EKind::Array && Left.Type.ArrayDim == 1)
        {
            FExpr E;
            if (L == "length")
            {
                Put(E.Code, EX_DynArrayLength);
                Append(E.Code, Left.Code);
                E.Type = FType::Of(EKind::Int);
                E.bLValue = Left.bLValue;
                return E;
            }
            if (L == "insert" || L == "remove")
            {
                U.Expect("(");
                FExpr Index = Expression();
                U.Expect(",");
                FExpr Count = Expression();
                U.Expect(")");
                Coerce(Index, FType::Of(EKind::Int), false, Name.c_str());
                Coerce(Count, FType::Of(EKind::Int), false, Name.c_str());
                Put(E.Code, L == "insert" ? EX_DynArrayInsert : EX_DynArrayRemove);
                Append(E.Code, Left.Code);
                Append(E.Code, Index.Code);
                Append(E.Code, Count.Code);
                return E;
            }
            U.Fail("no array member " + Name);
        }
        if (Left.Type.Kind != EKind::Object)
            U.Fail("can't take a member of " + TypeName(Left.Type));

        UClass* ObjClass = Left.Type.Class ? Left.Type.Class : UObject::StaticClass();
        if (L == "default" || L == "static")
        {
            // through a class value, or through an object's class
            UClass* Target = Left.Type.IsClass() ? (Left.Type.MetaClass ? Left.Type.MetaClass : UObject::StaticClass()) : ObjClass;
            U.Expect(".");
            const std::string Inner = U.ExpectIdent();
            FExpr MemberExpr;
            if (L == "default")
            {
                UProperty* Prop = FindMemberVar(Target, Inner);
                if (!Prop)
                    U.Fail("no variable " + Inner + " in " + Target->GetName());
                MemberExpr = Narrow(Variable(Prop, EX_DefaultVariable), Target);
            }
            else
            {
                UFunction* F = FindFunctionFrom(Target, nullptr, Inner);
                if (!F)
                    U.Fail("no function " + Inner + " in " + Target->GetName());
                U.Expect("(");
                MemberExpr = CallIn(F);
            }
            return Context(Left, MemberExpr, Left.Type.IsClass() ? EX_ClassContext : EX_Context);
        }
        if (U.Peek().Is("("))
        {
            UFunction* F = FindFunctionFrom(ObjClass, nullptr, Name);
            if (!F)
                U.Fail("no function " + Name + " in " + ObjClass->GetName());
            U.Next();
            return Context(Left, CallIn(F), EX_Context);
        }
        UProperty* Prop = FindMemberVar(ObjClass, Name);
        if (!Prop)
            U.Fail("no variable " + Name + " in " + ObjClass->GetName());
        return Context(Left, Narrow(Variable(Prop, EX_InstanceVariable), ObjClass), EX_Context);
    }

    // a call on another object: the arguments are read here, an empty slot marking one left out
    FExpr CallIn(UFunction* F)
    {
        std::vector<FExpr> Args = ReadArgs(F);
        return Call(F, ECall::Virtual, &Args);
    }

    std::vector<FExpr> ReadArgs(UFunction* F)
    {
        std::vector<FExpr> Args;
        const std::vector<UProperty*> Parms = FunctionParms(F);
        while (!U.Peek().Is(")") && Args.size() < Parms.size())
        {
            if (U.Match(","))
            {
                Args.push_back(FExpr());
                continue;
            }
            Args.push_back(Expression());
            if (!U.Peek().Is(")"))
                U.Expect(",");
        }
        U.Expect(")");
        return Args;
    }

    // ---- statements

    FExpr Condition()
    {
        U.Expect("(");
        FExpr E = Expression();
        U.Expect(")");
        if (E.Type.Kind != EKind::Bool)
            U.Fail("a condition must be a bool, not " + TypeName(E.Type));
        return E;
    }

    size_t EmitJump(BYTE Token)
    {
        Put(Script, Token);
        const size_t Pos = Script.size();
        PutWord(Script, 0);
        return Pos;
    }

    void Patch(size_t Pos)
    {
        PatchWord(Script, Pos, static_cast<_WORD>(Script.size()));
        Targets.insert(Script.size());
    }

    void Statement()
    {
        const FToken& Tok = U.Peek();
        if (U.Match("{"))
        {
            while (!U.Match("}"))
                Statement();
            return;
        }
        if (U.Match(";"))
            return;
        if (Tok.Type == ETokenType::Identifier && U.Peek(1).Is(":") && !Tok.IsWord("default"))
        {
            const std::string Label = U.Next().Text;
            U.Next();
            if (Function)
                Labels[Label] = Script.size();
            else
                StateLabels[Label] = Script.size();
            return;
        }
        if (U.MatchWord("local"))
        {
            U.SkipToSemicolon();
            return;
        }
        if (U.MatchWord("if"))
        {
            // "if (!(X)) goto L;" is one JumpIfNot to L, which is how the decompiler writes a do-until loop's end
            if (Function && U.Peek().Is("(") && U.Peek(1).Is("!") && U.Peek(2).Is("("))
            {
                const size_t Saved = U.P;
                U.Next();
                U.Next();
                U.Next();
                FExpr Inner = Expression();
                if (U.Match(")") && U.Match(")") && U.Peek().IsWord("goto") && U.Peek(1).Type == ETokenType::Identifier && U.Peek(2).Is(";")
                    && !U.Peek(3).IsWord("else") && Inner.Type.Kind == EKind::Bool)
                {
                    U.Next();
                    const std::string Label = U.Next().Text;
                    U.Next();
                    LabelFixups.push_back({EmitJump(EX_JumpIfNot), Label});
                    Append(Script, Inner.Code);
                    return;
                }
                U.P = Saved;
            }
            FExpr Cond = Condition();
            const size_t Skip = EmitJump(EX_JumpIfNot);
            Append(Script, Cond.Code);
            Statement();
            if (U.MatchWord("else"))
            {
                const size_t End = EmitJump(EX_Jump);
                Patch(Skip);
                Statement();
                Patch(End);
            }
            else
                Patch(Skip);
            return;
        }
        if (U.MatchWord("while"))
        {
            const size_t Top = Script.size();
            FExpr Cond = Condition();
            const size_t Exit = EmitJump(EX_JumpIfNot);
            Append(Script, Cond.Code);
            Nests.push_back({true, false, {}, {}});
            Statement();
            PutLoopEnd(Top, Exit);
            return;
        }
        if (U.MatchWord("do"))
        {
            const size_t Top = Script.size();
            Nests.push_back({true, false, {}, {}});
            Statement();
            if (!U.MatchWord("until"))
                U.Fail("expected 'until'");
            const size_t ContinueAt = Script.size();
            FExpr Cond = Condition();
            U.Match(";");
            Put(Script, EX_JumpIfNot);
            PutWord(Script, static_cast<_WORD>(Top));
            Append(Script, Cond.Code);
            FNest Nest = Nests.back();
            Nests.pop_back();
            for (size_t Pos : Nest.Breaks)
                Patch(Pos);
            for (size_t Pos : Nest.Continues)
                PatchWord(Script, Pos, static_cast<_WORD>(ContinueAt));
            return;
        }
        if (U.MatchWord("for"))
        {
            U.Expect("(");
            SimpleStatement();
            U.Expect(";");
            const size_t Top = Script.size();
            FExpr Cond = Expression();
            U.Expect(";");
            const size_t Exit = EmitJump(EX_JumpIfNot);
            Append(Script, Cond.Code);
            // the step is compiled after the body, so its tokens are set aside
            const size_t StepBegin = U.P;
            for (int Depth = 0; Depth > 0 || !U.Peek().Is(")"); U.Next())
            {
                if (U.Peek().Is("("))
                    Depth++;
                else if (U.Peek().Is(")"))
                    Depth--;
            }
            const size_t StepEnd = U.P;
            U.Expect(")");
            Nests.push_back({true, false, {}, {}});
            Statement();
            const size_t ContinueAt = Script.size();
            const size_t After = U.P;
            U.P = StepBegin;
            SimpleStatement();
            if (U.P != StepEnd)
                U.Fail("bad for step");
            U.P = After;
            Put(Script, EX_Jump);
            PutWord(Script, static_cast<_WORD>(Top));
            Patch(Exit);
            FNest Nest = Nests.back();
            Nests.pop_back();
            for (size_t Pos : Nest.Breaks)
                Patch(Pos);
            for (size_t Pos : Nest.Continues)
                PatchWord(Script, Pos, static_cast<_WORD>(ContinueAt));
            return;
        }
        if (U.MatchWord("foreach"))
        {
            FExpr Iter = Postfix(Primary());
            Put(Script, EX_Iterator);
            Append(Script, Iter.Code);
            const size_t End = Script.size();
            PutWord(Script, 0);
            Nests.push_back({true, true, {}, {}});
            Statement();
            const size_t NextAt = Script.size();
            Put(Script, EX_IteratorNext);
            // the loop's end and every break land on the pop
            Patch(End);
            FNest Nest = Nests.back();
            Nests.pop_back();
            for (size_t Pos : Nest.Breaks)
                Patch(Pos);
            Put(Script, EX_IteratorPop);
            for (size_t Pos : Nest.Continues)
                PatchWord(Script, Pos, static_cast<_WORD>(NextAt));
            return;
        }
        if (U.MatchWord("switch"))
        {
            U.Expect("(");
            FExpr Value = Expression();
            U.Expect(")");
            Put(Script, EX_Switch);
            Put(Script, Value.Type.Kind == EKind::String ? 0 : static_cast<BYTE>(XboxSize(Value.Type)));
            Append(Script, Value.Code);
            U.Expect("{");
            Nests.push_back({false, false, {}, {}});
            size_t OpenCase = 0;
            bool bHaveOpen = false;
            bool bDefault = false;
            while (!U.Match("}"))
            {
                if (U.MatchWord("case"))
                {
                    FExpr CaseValue = Expression();
                    U.Expect(":");
                    if (bHaveOpen)
                        Patch(OpenCase);
                    Coerce(CaseValue, Value.Type, false, "a case");
                    Put(Script, EX_Case);
                    OpenCase = Script.size();
                    PutWord(Script, 0);
                    bHaveOpen = true;
                    Append(Script, CaseValue.Code);
                    continue;
                }
                if (U.Peek().IsWord("default") && U.Peek(1).Is(":"))
                {
                    U.Next();
                    U.Next();
                    if (bHaveOpen)
                        Patch(OpenCase);
                    bHaveOpen = false;
                    Put(Script, EX_Case);
                    PutWord(Script, 0xFFFF);
                    bDefault = true;
                    continue;
                }
                // a break that ends the switch would jump to the next instruction; the decompiler adds one there
                if (U.Peek().IsWord("break") && U.Peek(1).Is(";") && U.Peek(2).Is("}"))
                {
                    U.Next();
                    U.Next();
                    continue;
                }
                Statement();
            }
            if (bHaveOpen)
                Patch(OpenCase);
            if (!bDefault)
            {
                Put(Script, EX_Case);
                PutWord(Script, 0xFFFF);
            }
            FNest Nest = Nests.back();
            Nests.pop_back();
            for (size_t Pos : Nest.Breaks)
                Patch(Pos);
            return;
        }
        if (U.MatchWord("return"))
        {
            // each foreach being left pops its iterator first
            for (const FNest& Nest : Nests)
            {
                if (Nest.bForEach)
                    Put(Script, EX_IteratorPop);
            }
            Put(Script, EX_Return);
            UProperty* Return = Function ? FunctionReturn(Function) : nullptr;
            if (U.Match(";"))
            {
                Put(Script, EX_Nothing);
                BareReturnEnd = Script.size();
            }
            else
            {
                FExpr Value = Expression();
                U.Expect(";");
                if (!Return)
                    U.Fail("this function returns nothing");
                Coerce(Value, TypeOfProperty(Return), false, "the return value");
                Append(Script, Value.Code);
            }
            return;
        }
        if (U.MatchWord("break"))
        {
            U.Expect(";");
            if (Nests.empty())
                U.Fail("break outside a loop or switch");
            Nests.back().Breaks.push_back(EmitJump(EX_Jump));
            return;
        }
        if (U.MatchWord("continue"))
        {
            U.Expect(";");
            for (auto It = Nests.rbegin(); It != Nests.rend(); ++It)
            {
                if (It->bLoop)
                {
                    It->Continues.push_back(EmitJump(EX_Jump));
                    return;
                }
            }
            U.Fail("continue outside a loop");
        }
        if (U.MatchWord("goto"))
        {
            if (U.Peek().Type == ETokenType::Identifier && Function)
            {
                const std::string Label = U.Next().Text;
                U.Expect(";");
                LabelFixups.push_back({EmitJump(EX_Jump), Label});
                return;
            }
            FExpr Target = Expression();
            U.Expect(";");
            Coerce(Target, FType::Of(EKind::Name), false, "goto");
            Put(Script, EX_GotoLabel);
            Append(Script, Target.Code);
            return;
        }
        if (U.MatchWord("stop"))
        {
            U.Expect(";");
            Put(Script, EX_Stop);
            StopEnd = Script.size();
            return;
        }
        if (U.MatchWord("assert"))
        {
            const int Line = Tok.Line;
            FExpr Cond = Condition();
            U.Expect(";");
            Put(Script, EX_Assert);
            PutWord(Script, static_cast<_WORD>(Line));
            Append(Script, Cond.Code);
            return;
        }
        SimpleStatement();
        U.Expect(";");
    }

    void PutLoopEnd(size_t Top, size_t Exit)
    {
        Put(Script, EX_Jump);
        PutWord(Script, static_cast<_WORD>(Top));
        Patch(Exit);
        FNest Nest = Nests.back();
        Nests.pop_back();
        for (size_t Pos : Nest.Breaks)
            Patch(Pos);
        for (size_t Pos : Nest.Continues)
            PatchWord(Script, Pos, static_cast<_WORD>(Top));
    }

    // an assignment or an expression used for its effect
    void SimpleStatement()
    {
        if (U.Peek().Is(";"))
            return;
        FExpr Left = Expression();
        if (U.Match("="))
        {
            if (!Left.bLValue)
                U.Fail("can't assign to this");
            FExpr Right = Expression();
            const FType Target = Left.Type.Element();
            Coerce(Right, Target, false, "the assignment");
            if (Target.Kind == EKind::Bool)
                Put(Script, EX_LetBool);
            else if (Target.Kind == EKind::Delegate)
                Put(Script, EX_LetDelegate);
            else
                Put(Script, EX_Let);
            Append(Script, Left.Code);
            Append(Script, Right.Code);
            return;
        }
        if (Left.Type.Kind == EKind::String)
            Put(Script, EX_EatString);
        Append(Script, Left.Code);
    }

    // the body from the unit's current position up to End, then the closing return
    void Body(size_t End)
    {
        while (U.P < End)
            Statement();
        // the code already ends when its last bytes are a bare return (or stop) and no jump or label lands after them
        bool bJumpToEnd = Targets.count(Script.size()) != 0;
        for (const auto& Label : Labels)
            bJumpToEnd |= Label.second == Script.size();
        for (const auto& Label : StateLabels)
            bJumpToEnd |= Label.second == Script.size();
        if (Function)
        {
            if (BareReturnEnd != Script.size() || bJumpToEnd)
            {
                Put(Script, EX_Return);
                Put(Script, EX_Nothing);
            }
        }
        for (const auto& Fixup : LabelFixups)
        {
            auto Found = Labels.find(Fixup.second);
            size_t Target = 0;
            if (Found != Labels.end())
                Target = Found->second;
            else if (!Fixup.second.compare(0, 3, "J0x"))
                Target = strtoul(Fixup.second.c_str() + 3, nullptr, 16); // the decompiler leaves out a label at the start
            else
                U.Fail("no label " + Fixup.second);
            PatchWord(Script, Fixup.first, static_cast<_WORD>(Target));
        }
        if (!Function)
        {
            // state code stops at its end, then carries its label table when it has labels
            if (StopEnd != Script.size() || bJumpToEnd)
                Put(Script, EX_Stop);
            if (StateLabels.empty())
                return;
            // the entries are read as dwords, so the table's token sits just before a dword boundary
            while ((Script.size() + 1) % 4)
                Put(Script, EX_Nothing);
            if (State)
                State->LabelTableOffset = static_cast<_WORD>(Script.size());
            Put(Script, EX_LabelTable);
            for (const auto& Label : StateLabels)
            {
                PutName(Script, FName(Label.first.c_str()));
                PutInt(Script, static_cast<INT>(Label.second));
            }
            PutName(Script, NAME_None);
            PutInt(Script, 0);
        }
    }
};

// locals at the top of a new function's body become its properties
void DeclareLocals(FUnit& U, UFunction* Function, size_t Begin, size_t End)
{
    U.P = Begin;
    while (U.P < End)
    {
        if (!U.MatchWord("local"))
        {
            // locals may follow labels and other statements in decompiled code; walk on
            U.Next();
            continue;
        }
        const FType Type = U.ParseType(Function);
        do
        {
            const std::string Name = U.ExpectIdent();
            FType Element = Type;
            Element.ArrayDim = U.ParseArraySize(Function);
            AddChild(Function, NewProperty(Function, FName(Name.c_str()), Element, 0));
        } while (U.Match(","));
        U.Expect(";");
    }
}

// what loading a function computes from its parameters
void FinishFunction(UFunction* Function)
{
    FArchive Ar;
    Function->Link(Ar, 1);
    Function->NumParms = 0;
    Function->ParmsSize = 0;
    Function->ReturnValueOffset = 0xFFFF;
    for (UField* Field = Function->Children; Field; Field = Field->Next)
    {
        UProperty* Property = Cast<UProperty>(Field);
        if (!Property)
            continue;
        if (!(Property->PropertyFlags & CPF_Parm))
            break;
        Function->NumParms++;
        Function->ParmsSize = static_cast<_WORD>(Property->Offset + Property->GetSize());
        if (Property->PropertyFlags & CPF_ReturnParm)
            Function->ReturnValueOffset = Property->Offset;
    }
    Function->Bind();
}

// an overriding function keeps the flags its parent's version has and points to it
void LinkSuperFunction(UClass* Class, UFunction* Function)
{
    UState* Outer = Cast<UState>(Function->GetOuter());
    UStruct* Super = nullptr;
    if (Outer && Outer != Class && Outer->SuperField)
        Super = FCodeGen::FindFunctionFrom(Class, Cast<UState>(Outer->SuperField), Function->GetName());
    if (!Super && Class->GetSuperClass())
        Super = FCodeGen::FindFunctionFrom(Class->GetSuperClass(), nullptr, Function->GetName());
    if (UFunction* SuperFunction = Cast<UFunction>(Super))
    {
        Function->SuperField = SuperFunction;
        Function->FunctionFlags |= SuperFunction->FunctionFlags & (FUNC_Event | FUNC_Simulated | FUNC_Public | FUNC_Exec | FUNC_Singular);
    }
    else
        Function->FunctionFlags |= FUNC_Public;
}

void ApplyDefaults(FUnit& U)
{
    if (U.DefaultsEnd <= U.DefaultsBegin)
        return;
    const std::string Text = U.Source.Text.substr(U.DefaultsBegin, U.DefaultsEnd - U.DefaultsBegin);
    size_t Pos = 0;
    while (Pos < Text.size())
    {
        size_t LineEnd = Text.find('\n', Pos);
        if (LineEnd == std::string::npos)
            LineEnd = Text.size();
        std::string Line = Text.substr(Pos, LineEnd - Pos);
        Pos = LineEnd + 1;
        while (!Line.empty() && isspace(static_cast<unsigned char>(Line.back())))
            Line.pop_back();
        size_t Start = 0;
        while (Start < Line.size() && isspace(static_cast<unsigned char>(Line[Start])))
            Start++;
        Line = Line.substr(Start);
        if (Line.empty() || !Line.compare(0, 2, "//"))
            continue;
        const size_t Equals = Line.find('=');
        if (Equals == std::string::npos)
            throw FCompileError(0, "bad default line: " + Line);
        std::string Key = Line.substr(0, Equals);
        std::string Value = Line.substr(Equals + 1);
        INT Index = 0;
        const size_t Bracket = Key.find_first_of("([");
        if (Bracket != std::string::npos)
        {
            Index = atoi(Key.c_str() + Bracket + 1);
            Key = Key.substr(0, Bracket);
        }
        UProperty* Property = FCodeGen::FindMemberVar(U.Class, Key);
        if (!Property)
            throw FCompileError(0, "no property " + Key + " for defaults of " + U.Class->GetName());
        if (Index < 0 || Index >= Property->ArrayDim)
            throw FCompileError(0, "default index out of range: " + Line);
        // a quoted string or name stands for what is inside the quotes
        if ((Property->IsA(UStrProperty::StaticClass()) || Property->IsA(UNameProperty::StaticClass())) && Value.size() >= 2 && Value.front() == '"'
            && Value.back() == '"')
            Value = Value.substr(1, Value.size() - 2);
        BYTE* Data = U.Class->Defaults.GetData() + Property->Offset + Index * Property->GetElementSize();
        if (!Property->ImportText(Value.c_str(), Data, 0))
            throw FCompileError(0, "can't read default " + Line);
    }
}

}

// ------------------------------------------------------------------------------------------------ entry points

bool FScriptCompiler::CompilePackage(UPackage* Package, const std::vector<FScriptSource>& Files)
{
    std::vector<std::unique_ptr<FUnit>> Units;
    FUnit* Current = nullptr;
    try
    {
        for (const FScriptSource& File : Files)
        {
            auto Unit = std::make_unique<FUnit>(File, false);
            Current = Unit.get();
            std::string LexError;
            Unit->T = TokenizeScript(File.Text, LexError);
            if (Unit->T.empty())
                throw FCompileError(0, LexError);
            Unit->ParseHeader(Package);
            Unit->MembersBegin = Unit->P;
            Units.push_back(std::move(Unit));
        }
        // parents before children, so each class links on top of a linked parent
        std::stable_sort(Units.begin(), Units.end(), [](const std::unique_ptr<FUnit>& A, const std::unique_ptr<FUnit>& B) {
            return B->Class->IsChildOf(A->Class) && A->Class != B->Class;
        });
        for (auto& Unit : Units)
        {
            Current = Unit.get();
            UClass* Class = Unit->Class;
            const INT OldSize = Class->Defaults.Num();
            Unit->P = Unit->MembersBegin;
            Unit->ParseMembers();

            // declared locals, then the layout of each new function
            for (FBody& Body : Unit->Bodies)
            {
                UFunction* Function = Cast<UFunction>(Body.Owner);
                if (!Function || !Body.bNew)
                    continue;
                DeclareLocals(*Unit, Function, Body.Begin, Body.End);
                LinkSuperFunction(Class, Function);
                FinishFunction(Function);
            }

            // an extended class is linked again; its function hash is rebuilt from its parent's
            if (Unit->bExtend)
            {
                appFree(Class->FuncHash);
                Class->FuncHash = nullptr;
            }
            FArchive Ar;
            Class->Link(Ar, 1);
            Class->Bind();
            const INT NewSize = Class->GetPropertiesSize();
            if (!Unit->bExtend)
            {
                Class->Defaults.Empty();
                Class->Defaults.AddZeroed(NewSize);
                Class->GetDefaultObject()->InitClassDefaultObject(Class, 0);
            }
            else if (NewSize > OldSize)
            {
                Class->Defaults.AddZeroed(NewSize - OldSize);
            }
        }
        for (auto& Unit : Units)
        {
            Current = Unit.get();
            for (FBody& Body : Unit->Bodies)
            {
                FCodeGen Gen(*Unit, Unit->Class, Body.Owner);
                Unit->P = Body.Begin;
                Gen.Body(Body.End);
                Body.Owner->Script.Empty();
                Body.Owner->Script.Add(static_cast<INT>(Gen.Script.size()));
                memcpy(Body.Owner->Script.GetData(), Gen.Script.data(), Gen.Script.size());
            }
            ApplyDefaults(*Unit);
        }
    }
    catch (const FCompileError& E)
    {
        Error = (Current ? Current->Source.Path : std::string("?")) + ":" + std::to_string(E.Line) + ": " + E.what();
        return false;
    }
    return true;
}

bool FScriptCompiler::VerifyClass(UClass* Class, const FScriptSource& Source, FVerifyResult& Result)
{
    FUnit Unit(Source, true);
    try
    {
        std::string LexError;
        Unit.T = TokenizeScript(Source.Text, LexError);
        if (Unit.T.empty())
            throw FCompileError(0, LexError);
        Unit.ParseHeader(Class->GetOuter() ? static_cast<UPackage*>(Class->GetOuter()) : nullptr);
        Unit.Class = Class;
        Unit.ParseMembers();
    }
    catch (const FCompileError& E)
    {
        Error = Source.Path + ":" + std::to_string(E.Line) + ": " + E.what();
        return false;
    }
    for (FBody& Body : Unit.Bodies)
    {
        Result.Total++;
        FCodeGen Gen(Unit, Class, Body.Owner);
        Unit.P = Body.Begin;
        std::string Problem;
        try
        {
            Gen.Body(Body.End);
        }
        catch (const FCompileError& E)
        {
            Problem = "line " + std::to_string(E.Line) + ": " + E.what();
        }
        const TArray<BYTE>& Original = Body.Owner->Script;
        bool bSame = Problem.empty() && Gen.Script.size() == static_cast<size_t>(Original.Num());
        // the decompiler writes ++ and -- after the operand whether they came before or after, so the pre and post
        // versions (natives 137 to 140 and 163 to 166) count as the same
        for (size_t i = 0; bSame && i < Gen.Script.size(); i++)
        {
            const BYTE A = Gen.Script[i], B = Original.GetData()[i];
            if (A == B)
                continue;
            const bool bInc = ((A >= 137 && A <= 140) && (B >= 137 && B <= 140) && ((A - 137) & 1) == ((B - 137) & 1))
                || ((A >= 163 && A <= 166) && (B >= 163 && B <= 166) && ((A - 163) & 1) == ((B - 163) & 1));
            bSame = bInc;
        }
        if (bSame)
        {
            Result.Matched++;
            continue;
        }
        Result.Report += "--- " + std::string(Body.Owner->GetPathName()) + "\n";
        if (!Problem.empty())
        {
            Result.Report += "error: " + Problem + "\n";
            continue;
        }
        Result.Report += "original:\n" + DisassembleScript(Original.GetData(), Original.Num());
        Result.Report += "compiled:\n" + DisassembleScript(Gen.Script.data(), static_cast<INT>(Gen.Script.size()));
    }
    return true;
}
