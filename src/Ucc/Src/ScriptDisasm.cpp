// prints script bytecode one expression per line, for comparing compiled code with the game's
#include "ScriptDisasm.h"

#include <cstdio>
#include <cstdarg>
#include <cstring>

namespace {

struct FDisasm
{
    const BYTE* Code;
    INT Size;
    INT Pos = 0;
    std::string Out;

    BYTE Byte() { return Pos < Size ? Code[Pos++] : 0; }
    _WORD Word()
    {
        _WORD V = 0;
        if (Pos + 2 <= Size)
            memcpy(&V, Code + Pos, 2);
        Pos += 2;
        return V;
    }
    INT Int()
    {
        INT V = 0;
        if (Pos + 4 <= Size)
            memcpy(&V, Code + Pos, 4);
        Pos += 4;
        return V;
    }
    std::string Object()
    {
        UObject* Obj = Pos + 4 <= Size ? ReadScriptObject(Code + Pos) : nullptr;
        Pos += 4;
        if (!Obj)
            return "None";
        std::string Name = (Obj->GetName());
        if (Obj->GetOuter() && !Obj->GetOuter()->IsA(UPackage::StaticClass()))
            Name = std::string((Obj->GetOuter()->GetName())) + "." + Name;
        return Name;
    }
    std::string Name()
    {
        FName N = Pos + 4 <= Size ? ReadScriptName(Code + Pos) : FName(NAME_None);
        Pos += 4;
        return (*N);
    }
    void Emit(const char* Fmt, ...)
    {
        char Buffer[1024];
        va_list Args;
        va_start(Args, Fmt);
        vsnprintf(Buffer, sizeof(Buffer), Fmt, Args);
        va_end(Args);
        Out += Buffer;
    }

    void Parms()
    {
        Emit("(");
        while (Pos < Size && Code[Pos] != EX_EndFunctionParms)
        {
            Expr();
            Emit(", ");
        }
        Byte();
        Emit(")");
    }

    BYTE Expr()
    {
        const INT Start = Pos;
        const BYTE T = Byte();
        Emit("[%04x]", Start);
        if (T >= EX_FirstNative)
        {
            Emit("native%d", T);
            Parms();
            return T;
        }
        if (T >= EX_ExtendedNative)
        {
            const INT Index = (T - EX_ExtendedNative) * 256 + Byte();
            Emit("native%d", Index);
            Parms();
            return T;
        }
        switch (T)
        {
        case EX_LocalVariable: Emit("local %s", Object().c_str()); break;
        case EX_InstanceVariable: Emit("inst %s", Object().c_str()); break;
        case EX_DefaultVariable: Emit("default %s", Object().c_str()); break;
        case EX_NativeParm: Emit("nativeparm %s", Object().c_str()); break;
        case EX_ObjectConst: Emit("obj %s", Object().c_str()); break;
        case EX_Return: Emit("return "); Expr(); break;
        case EX_GotoLabel: Emit("gotolabel "); Expr(); break;
        case EX_EatString: Emit("eatstring "); Expr(); break;
        case EX_DynArrayLength: Emit("length "); Expr(); break;
        case EX_Switch: Emit("switch size%d ", Byte()); Expr(); break;
        case EX_PrimitiveCast: Emit("cast%02x ", Byte()); Expr(); break;
        case EX_Jump: Emit("jump %04x", Word()); break;
        case EX_JumpIfNot: Emit("jumpifnot %04x ", Word()); Expr(); break;
        case EX_Assert: Emit("assert line%d ", Word()); Expr(); break;
        case EX_Skip: Emit("skip %d ", Word()); Expr(); break;
        case EX_Case:
        {
            const _WORD Next = Word();
            if (Next == 0xFFFF)
                Emit("default:");
            else
            {
                Emit("case next=%04x ", Next);
                Expr();
            }
            break;
        }
        case EX_LabelTable:
            Emit("labels");
            for (;;)
            {
                const std::string N = Name();
                const INT Offset = Int();
                if (N == "None")
                    break;
                Emit(" %s=%04x", N.c_str(), Offset);
            }
            break;
        case EX_Let: Emit("let "); Expr(); Emit(" = "); Expr(); break;
        case EX_LetBool: Emit("letbool "); Expr(); Emit(" = "); Expr(); break;
        case EX_LetDelegate: Emit("letdelegate "); Expr(); Emit(" = "); Expr(); break;
        case EX_DynArrayElement: Emit("dynelem["); Expr(); Emit("] of "); Expr(); break;
        case EX_ArrayElement: Emit("elem["); Expr(); Emit("] of "); Expr(); break;
        case EX_New: Emit("new("); Expr(); Emit(", "); Expr(); Emit(", "); Expr(); Emit(", "); Expr(); Emit(")"); break;
        case EX_ClassContext:
        case EX_Context:
        {
            Emit(T == EX_Context ? "context " : "classcontext ");
            Expr();
            const _WORD Skip = Word();
            const BYTE Sz = Byte();
            Emit(" skip%d size%d . ", Skip, Sz);
            Expr();
            break;
        }
        case EX_MetaCast: Emit("metacast<%s> ", Object().c_str()); Expr(); break;
        case EX_DynamicCast: Emit("cast<%s> ", Object().c_str()); Expr(); break;
        case EX_StructMember: Emit("member %s of ", Object().c_str()); Expr(); break;
        case EX_VirtualFunction: Emit("call %s", Name().c_str()); Parms(); break;
        case EX_GlobalFunction: Emit("global %s", Name().c_str()); Parms(); break;
        case EX_FinalFunction: Emit("final %s", Object().c_str()); Parms(); break;
        case EX_IntConst: Emit("int %d", Int()); break;
        case EX_FloatConst:
        {
            const INT Bits = Int();
            FLOAT F;
            memcpy(&F, &Bits, 4);
            Emit("float %.9g", F);
            break;
        }
        case EX_StringConst:
            Emit("\"");
            while (Pos < Size && Code[Pos])
                Emit("%c", Byte());
            Byte();
            Emit("\"");
            break;
        case EX_UnicodeStringConst:
            Emit("u\"");
            while (Pos + 1 < Size && (Code[Pos] || Code[Pos + 1]))
                Emit("%c", static_cast<char>(Word()));
            Word();
            Emit("\"");
            break;
        case EX_NameConst: Emit("name '%s'", Name().c_str()); break;
        case EX_DelegateProperty: Emit("delegateprop %s", Name().c_str()); break;
        case EX_RotationConst:
        {
            const INT A = Int(), B = Int(), C = Int();
            Emit("rot(%d,%d,%d)", A, B, C);
            break;
        }
        case EX_VectorConst:
        {
            FLOAT V[3];
            for (FLOAT& F : V)
            {
                const INT Bits = Int();
                memcpy(&F, &Bits, 4);
            }
            Emit("vect(%g,%g,%g)", V[0], V[1], V[2]);
            break;
        }
        case EX_ByteConst: Emit("byte %d", Byte()); break;
        case EX_IntConstByte: Emit("intbyte %d", Byte()); break;
        case EX_Iterator: Emit("foreach "); Expr(); Emit(" end=%04x", Word()); break;
        case EX_StructCmpEq: Emit("structeq<%s> ", Object().c_str()); Expr(); Emit(", "); Expr(); break;
        case EX_StructCmpNe: Emit("structne<%s> ", Object().c_str()); Expr(); Emit(", "); Expr(); break;
        case EX_DynArrayInsert: Emit("insert "); Expr(); Emit(", "); Expr(); Emit(", "); Expr(); break;
        case EX_DynArrayRemove: Emit("remove "); Expr(); Emit(", "); Expr(); Emit(", "); Expr(); break;
        case EX_DebugInfo:
        {
            const INT A = Int(), B = Int(), C = Int();
            Emit("debuginfo %d %d %d ", A, B, C);
            while (Pos < Size && Code[Pos])
                Emit("%c", Byte());
            Byte();
            break;
        }
        case EX_DelegateFunction:
        {
            const std::string Prop = Object();
            Emit("delegate %s %s", Prop.c_str(), Name().c_str());
            Parms();
            break;
        }
        case EX_Stop: Emit("stop"); break;
        case EX_Nothing: Emit("nothing"); break;
        case EX_EndFunctionParms: Emit("endparms"); break;
        case EX_Self: Emit("self"); break;
        case EX_IntZero: Emit("0"); break;
        case EX_IntOne: Emit("1"); break;
        case EX_True: Emit("true"); break;
        case EX_False: Emit("false"); break;
        case EX_NoObject: Emit("none"); break;
        case EX_BoolVariable: Emit("bool "); Expr(); break;
        case EX_IteratorPop: Emit("iteratorpop"); break;
        case EX_IteratorNext: Emit("iteratornext"); break;
        default: Emit("?%02x", T); break;
        }
        return T;
    }
};

}

std::string DisassembleScript(const BYTE* Code, INT Size)
{
    FDisasm D{Code, Size, 0, {}};
    while (D.Pos < Size)
    {
        D.Expr();
        D.Out += "\n";
    }
    return D.Out;
}
