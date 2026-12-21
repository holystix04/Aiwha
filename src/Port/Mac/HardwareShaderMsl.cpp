#include "HardwareShaderMsl.h"

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <vector>

namespace {

struct FLine
{
    std::string Op;
    std::vector<std::string> Args;
};

std::string StripBlockComments(std::string Text)
{
    size_t Start;
    while ((Start = Text.find("/*")) != std::string::npos)
    {
        const size_t End = Text.find("*/", Start + 2);
        if (End == std::string::npos)
            return Text.substr(0, Start);
        Text.erase(Start, End + 2 - Start);
    }
    return Text;
}

// {NAME} pulls in the text after NAME's definition, up to the next definition
std::string ExpandMacros(std::string Text, const std::string& Macros)
{
    size_t Open = 0;
    while ((Open = Text.find('{', Open)) != std::string::npos)
    {
        const size_t Close = Text.find('}', Open);
        if (Close == std::string::npos)
            break;
        const std::string Key = Text.substr(Open, Close + 1 - Open);
        const size_t Found = Macros.find(Key);
        if (Found == std::string::npos)
        {
            Open = Close + 1;
            continue;
        }
        const size_t Begin = Found + Key.size();
        const size_t Next = Macros.find('{', Begin);
        const std::string Block = Macros.substr(Begin, Next == std::string::npos ? std::string::npos : Next - Begin);
        Text.replace(Open, Close + 1 - Open, Block);
        Open += Block.size();
    }
    return Text;
}

std::vector<FLine> ParseLines(const std::string& Source)
{
    std::vector<FLine> Lines;
    std::istringstream Stream(StripBlockComments(Source));
    std::string Raw;
    while (std::getline(Stream, Raw))
    {
        for (const char* Marker : {";", "//"})
        {
            const size_t Found = Raw.find(Marker);
            if (Found != std::string::npos)
                Raw.resize(Found);
        }
        size_t Begin = 0;
        while (Begin < Raw.size() && (isspace(static_cast<unsigned char>(Raw[Begin])) || Raw[Begin] == '+'))
            Begin++;
        size_t OpEnd = Begin;
        while (OpEnd < Raw.size() && !isspace(static_cast<unsigned char>(Raw[OpEnd])))
            OpEnd++;
        if (OpEnd == Begin)
            continue;
        FLine Line;
        Line.Op = Raw.substr(Begin, OpEnd - Begin);
        std::string Arg;
        for (size_t i = OpEnd; i <= Raw.size(); i++)
        {
            const char C = i < Raw.size() ? Raw[i] : ',';
            if (C == ',')
            {
                if (!Arg.empty())
                    Line.Args.push_back(Arg);
                Arg.clear();
            }
            else if (!isspace(static_cast<unsigned char>(C)))
                Arg += static_cast<char>(tolower(static_cast<unsigned char>(C)));
        }
        Lines.push_back(Line);
    }
    return Lines;
}

bool IsNumber(const std::string& Text)
{
    if (Text.empty())
        return false;
    for (char C : Text)
    {
        if (!isdigit(static_cast<unsigned char>(C)))
            return false;
    }
    return true;
}

// a source register as a float4 expression, or empty if the register is not allowed here
std::string RegisterExpression(const std::string& Name, bool bPixel)
{
    // the xbox final combiner's inputs; this path has no fog, so its factor stays 1
    if (bPixel)
    {
        if (Name == "zero") return "float4(0.0)";
        if (Name == "fog") return "float4(0.0, 0.0, 0.0, 1.0)";
        if (Name == "sum") return "(r[0] + i.d1)";
        if (Name == "prod") return "xfcProd";
    }
    if (Name.size() < 2 || !IsNumber(Name.substr(1)))
        return std::string();
    const int Index = atoi(Name.c_str() + 1);
    switch (Name[0])
    {
    case 'r': return Index < 12 ? "r[" + std::to_string(Index) + "]" : std::string();
    case 'c':
        if (Index >= (bPixel ? 8 : 96))
            return std::string();
        return (bPixel ? "C[" : "c[") + std::to_string(Index) + "]";
    case 'v':
        if (bPixel)
            return Index < 2 ? (Index ? std::string("i.d1") : std::string("i.d0")) : std::string();
        return Index < 16 ? "v[" + std::to_string(Index) + "]" : std::string();
    case 't': return bPixel && Index < 4 ? "t[" + std::to_string(Index) + "]" : std::string();
    default: return std::string();
    }
}

std::string SourceExpression(std::string Text, bool bPixel)
{
    bool bNegate = false, bInvert = false;
    if (Text.compare(0, 2, "1-") == 0)
    {
        bInvert = true;
        Text.erase(0, 2);
    }
    if (!Text.empty() && Text[0] == '-')
    {
        bNegate = true;
        Text.erase(0, 1);
    }

    std::string Swizzle;
    const size_t Dot = Text.find('.');
    if (Dot != std::string::npos)
    {
        Swizzle = Text.substr(Dot + 1);
        Text.resize(Dot);
    }
    if (Swizzle.size() > 4)
        return std::string();
    for (char C : Swizzle)
    {
        if (!strchr("xyzwrgba", C))
            return std::string();
    }

    bool bBias = false, bBx2 = false, bSat = false;
    const size_t Under = Text.find('_');
    if (Under != std::string::npos)
    {
        const std::string Modifier = Text.substr(Under + 1);
        Text.resize(Under);
        if (Modifier == "bias")
            bBias = true;
        else if (Modifier == "bx2")
            bBx2 = true;
        // the xbox assembler also clamps a source register to 0..1
        else if (Modifier == "sat")
            bSat = true;
        else
            return std::string();
    }

    // the assembler also takes constants written c[20]
    if (Text.size() > 3 && Text.compare(0, 2, "c[") == 0 && Text.back() == ']' && IsNumber(Text.substr(2, Text.size() - 3)))
        Text = "c" + Text.substr(2, Text.size() - 3);

    std::string Result = RegisterExpression(Text, bPixel);
    if (Result.empty())
        return Result;
    if (!Swizzle.empty())
    {
        while (Swizzle.size() < 4)
            Swizzle += Swizzle.back();
        Result = "(" + Result + ")." + Swizzle;
    }
    if (bSat)
        Result = "saturate(" + Result + ")";
    if (bBias)
        Result = "(" + Result + " - float4(0.5))";
    if (bBx2)
        Result = "(2.0 * (" + Result + " - float4(0.5)))";
    if (bNegate)
        Result = "(-" + Result + ")";
    if (bInvert)
        Result = "(float4(1.0) - " + Result + ")";
    return Result;
}

// the destination and its write mask; the mask is empty for all four components
bool ParseDestination(const std::string& Text, bool bPixel, std::string& Name, std::string& Mask)
{
    std::string Reg = Text;
    Mask.clear();
    const size_t Dot = Reg.find('.');
    if (Dot != std::string::npos)
    {
        Mask = Reg.substr(Dot + 1);
        Reg.resize(Dot);
    }
    for (char C : Mask)
    {
        if (!strchr("xyzwrgba", C))
            return false;
    }
    if (Reg.size() >= 2 && Reg[0] == 'r' && IsNumber(Reg.substr(1)) && atoi(Reg.c_str() + 1) < 12)
    {
        Name = "r[" + Reg.substr(1) + "]";
        return true;
    }
    if (bPixel)
        return false;
    if (Reg == "opos") Name = "o.pos";
    else if (Reg == "od0") Name = "o.d0";
    else if (Reg == "od1") Name = "o.d1";
    else if (Reg == "ot0") Name = "o.t0";
    else if (Reg == "ot1") Name = "o.t1";
    else if (Reg == "ot2") Name = "o.t2";
    else if (Reg == "ot3") Name = "o.t3";
    else if (Reg == "ofog") Name = "unusedFog";
    else if (Reg == "opts") Name = "unusedPts";
    else return false;
    return true;
}

// one float4 result for a pixel or vertex arithmetic instruction
std::string InstructionExpression(const std::string& Op, const std::vector<std::string>& S, bool bPixel)
{
    const size_t N = S.size();
    if (Op == "mov" && N == 1) return S[0];
    if (Op == "add" && N == 2) return S[0] + " + " + S[1];
    if (Op == "sub" && N == 2) return S[0] + " - " + S[1];
    if (Op == "mul" && N == 2) return S[0] + " * " + S[1];
    if (Op == "mad" && N == 3) return S[0] + " * " + S[1] + " + " + S[2];
    if (Op == "dp3" && N == 2) return "float4(dot((" + S[0] + ").xyz, (" + S[1] + ").xyz))";
    if (bPixel)
    {
        if (Op == "lrp" && N == 3) return "mix(" + S[2] + ", " + S[1] + ", " + S[0] + ")";
        if (Op == "cnd" && N == 3) return "((" + S[0] + ").a > 0.5 ? " + S[1] + " : " + S[2] + ")";
        return std::string();
    }
    if (Op == "dp4" && N == 2) return "float4(dot(" + S[0] + ", " + S[1] + "))";
    if (Op == "min" && N == 2) return "min(" + S[0] + ", " + S[1] + ")";
    if (Op == "max" && N == 2) return "max(" + S[0] + ", " + S[1] + ")";
    if (Op == "rcp" && N == 1) return "float4(1.0 / (" + S[0] + ").x)";
    if (Op == "rsq" && N == 1) return "float4(1.0 / sqrt(fabs((" + S[0] + ").x)))";
    if (Op == "frc" && N == 1) return "fract(" + S[0] + ")";
    if (Op == "sge" && N == 2) return "select(float4(0.0), float4(1.0), " + S[0] + " >= " + S[1] + ")";
    if (Op == "slt" && N == 2) return "select(float4(0.0), float4(1.0), " + S[0] + " < " + S[1] + ")";
    return std::string();
}

void WriteAssignment(std::string& Body, const std::string& Name, const std::string& Mask, const std::string& Expression)
{
    if (Mask.empty())
        Body += "    " + Name + " = " + Expression + ";\n";
    else
        Body += "    " + Name + "." + Mask + " = (" + Expression + ")." + Mask + ";\n";
}

bool TranslateMatrixMacro(const FLine& Line, std::string& Body)
{
    const int Rows = Line.Op == "m3x3" || Line.Op == "m4x3" ? 3 : 4;
    const bool bThreeSource = Line.Op == "m3x3";
    if (Line.Args.size() != 3 || Line.Args[2].size() < 2 || Line.Args[2][0] != 'c' || !IsNumber(Line.Args[2].substr(1)))
        return false;
    std::string Name, Mask;
    if (!ParseDestination(Line.Args[0], false, Name, Mask) || !Mask.empty())
        return false;
    const std::string Source = SourceExpression(Line.Args[1], false);
    if (Source.empty())
        return false;
    const int First = atoi(Line.Args[2].c_str() + 1);
    if (First + Rows > 96)
        return false;
    static const char* const Components[4] = {"x", "y", "z", "w"};
    for (int Row = 0; Row < Rows; Row++)
    {
        const std::string Constant = "c[" + std::to_string(First + Row) + "]";
        const std::string Dot = bThreeSource ? "dot((" + Source + ").xyz, " + Constant + ".xyz)" : "dot(" + Source + ", " + Constant + ")";
        Body += "    " + Name + "." + Components[Row] + " = " + Dot + ";\n";
    }
    return true;
}

bool TranslateVertex(const std::string& Text, std::string& Body)
{
    bool bHeader = false;
    for (const FLine& Line : ParseLines(Text))
    {
        // the xbox texts name their version xvs
        if (Line.Op.compare(0, 3, "vs.") == 0 || Line.Op.compare(0, 4, "xvs.") == 0)
        {
            if (Line.Op.compare(0, 5, "vs.1.") != 0 && Line.Op.compare(0, 6, "xvs.1.") != 0)
                return false;
            bHeader = true;
            continue;
        }
        if (Line.Op.find('{') != std::string::npos)
            return false;
        if (Line.Op == "m4x4" || Line.Op == "m4x3" || Line.Op == "m3x3")
        {
            if (!TranslateMatrixMacro(Line, Body))
                return false;
            continue;
        }
        if (Line.Args.size() < 2)
            return false;
        std::string Name, Mask;
        if (!ParseDestination(Line.Args[0], false, Name, Mask))
            return false;
        std::vector<std::string> Sources;
        for (size_t i = 1; i < Line.Args.size(); i++)
        {
            Sources.push_back(SourceExpression(Line.Args[i], false));
            if (Sources.back().empty())
                return false;
        }
        const std::string Expression = InstructionExpression(Line.Op, Sources, false);
        if (Expression.empty())
            return false;
        WriteAssignment(Body, Name, Mask, Expression);
    }
    return bHeader;
}

// the stage of a tN register, or -1
int TextureStage(const std::string& Text)
{
    return Text.size() == 2 && Text[0] == 't' && Text[1] >= '0' && Text[1] <= '3' ? Text[1] - '0' : -1;
}

bool TranslatePixel(const std::string& Text, unsigned CubeStages, std::string& Body)
{
    bool bHeader = false;
    int Pads = 0;
    for (const FLine& Line : ParseLines(Text))
    {
        if (Line.Op.compare(0, 3, "ps.") == 0 || Line.Op.compare(0, 4, "xps.") == 0)
        {
            if (Line.Op.compare(0, 5, "ps.1.") != 0 && Line.Op.compare(0, 6, "xps.1.") != 0)
                return false;
            bHeader = true;
            continue;
        }
        if (Line.Op == "def")
        {
            if (Line.Args.size() != 5 || Line.Args[0].size() < 2 || Line.Args[0][0] != 'c')
                return false;
            Body += "    C[" + Line.Args[0].substr(1) + "] = float4(" + Line.Args[1] + ", " + Line.Args[2] + ", " + Line.Args[3] + ", " + Line.Args[4] + ");\n";
            continue;
        }
        if (Line.Op == "tex")
        {
            const int Stage = Line.Args.size() == 1 ? TextureStage(Line.Args[0]) : -1;
            if (Stage < 0)
                return false;
            const std::string N = std::to_string(Stage);
            if (CubeStages & (1u << Stage))
                Body += "    t[" + N + "] = tex" + N + ".sample(s" + N + ", i.t" + N + ".xyz);\n";
            else
                // linear textures (format 13, movie frames) are addressed in texels, as on the xbox; render targets from 0 to 1
                Body += "    t[" + N + "] = tex" + N + ".sample(s" + N + ", linear[" + N + "] ? i.t" + N + ".xy / float2(tex" + N + ".get_width(), tex" + N + ".get_height()) : i.t" + N + ".xy);\n";
            continue;
        }
        if (Line.Op == "texbem")
        {
            // the stage's coordinates moved by an earlier stage's signed (du, dv) through a diagonal bump matrix
            const int Stage = Line.Args.size() == 2 ? TextureStage(Line.Args[0]) : -1;
            const int From = Line.Args.size() == 2 ? TextureStage(Line.Args[1]) : -1;
            if (Stage < 0 || From < 0 || From >= Stage || (CubeStages & (1u << Stage)))
                return false;
            const std::string N = std::to_string(Stage), F = std::to_string(From);
            Body += "    { float2 uv = i.t" + N + ".xy + bump[" + N + "] * t[" + F + "].rg;\n";
            Body += "      t[" + N + "] = tex" + N + ".sample(s" + N + ", linear[" + N + "] ? uv / float2(tex" + N + ".get_width(), tex" + N + ".get_height()) : uv); }\n";
            continue;
        }
        if (Line.Op == "texm3x2pad" || Line.Op == "texm3x3pad" || Line.Op == "texm3x2tex" || Line.Op == "texm3x3vspec" || Line.Op == "texreg2rgb")
        {
            const int Stage = Line.Args.size() == 2 ? TextureStage(Line.Args[0]) : -1;
            if (Stage < 0)
                return false;
            const std::string Source = SourceExpression(Line.Args[1], true);
            if (Source.empty())
                return false;
            const std::string N = std::to_string(Stage);
            const bool bCube = (CubeStages & (1u << Stage)) != 0;
            const std::string Row = "dot(i.t" + N + ".xyz, (" + Source + ").xyz)";
            if (Line.Op == "texreg2rgb")
            {
                Body += "    t[" + N + "] = tex" + N + ".sample(s" + N + ", (" + Source + ")." + (bCube ? "xyz" : "xy") + ");\n";
                continue;
            }
            if (Pads > 2)
                return false;
            Body += "    m[" + std::to_string(Pads) + "] = " + Row + ";\n";
            if (Line.Op == "texm3x2pad" || Line.Op == "texm3x3pad")
            {
                Pads++;
                continue;
            }
            if (Line.Op == "texm3x2tex")
            {
                if (bCube || Pads != 1)
                    return false;
                Body += "    t[" + N + "] = tex" + N + ".sample(s" + N + ", float2(m[0], m[1]));\n";
            }
            else
            {
                // the eye vector rides in the w of the three matrix rows
                if (!bCube || Pads != 2 || Stage < 2)
                    return false;
                const std::string A = std::to_string(Stage - 2), B = std::to_string(Stage - 1);
                Body += "    { float3 n = float3(m[0], m[1], m[2]); float3 e = float3(i.t" + A + ".w, i.t" + B + ".w, i.t" + N + ".w);\n";
                Body += "      t[" + N + "] = tex" + N + ".sample(s" + N + ", 2.0 * dot(n, e) / dot(n, n) * n - e); }\n";
            }
            Pads = 0;
            continue;
        }
        if (Line.Args.size() < 2)
            return false;

        std::string Op = Line.Op;
        double Scale = 1.0;
        bool bSaturate = false;
        size_t Under;
        while ((Under = Op.rfind('_')) != std::string::npos)
        {
            const std::string Modifier = Op.substr(Under + 1);
            Op.resize(Under);
            if (Modifier == "x2") Scale *= 2.0;
            else if (Modifier == "x4") Scale *= 4.0;
            else if (Modifier == "d2") Scale *= 0.5;
            else if (Modifier == "sat") bSaturate = true;
            else return false;
        }

        // xbox combiner ops: two products (or dot products) and, for xmma and xmmc, their sum or a choice by r0.a
        if (Op == "xmma" || Op == "xmmc" || Op == "xdm" || Op == "xdd")
        {
            const size_t Dests = Op == "xmma" || Op == "xmmc" ? 3 : 2;
            if (Line.Args.size() != Dests + 4)
                return false;
            std::string S[4];
            for (int i = 0; i < 4; i++)
            {
                S[i] = SourceExpression(Line.Args[Dests + i], true);
                if (S[i].empty())
                    return false;
            }
            const auto Dot = [](const std::string& A, const std::string& B) { return "float4(dot((" + A + ").xyz, (" + B + ").xyz))"; };
            std::string Results[3] = {Op == "xdm" || Op == "xdd" ? Dot(S[0], S[1]) : S[0] + " * " + S[1], Op == "xdd" ? Dot(S[2], S[3]) : S[2] + " * " + S[3], ""};
            Body += "    { float4 p0 = " + Results[0] + "; float4 p1 = " + Results[1] + ";\n";
            Results[0] = "p0";
            Results[1] = "p1";
            Results[2] = Op == "xmma" ? "p0 + p1" : "(r[0].a > 0.5 ? p1 : p0)";
            for (size_t d = 0; d < Dests; d++)
            {
                if (Line.Args[d] == "discard")
                    continue;
                std::string Name, Mask;
                if (!ParseDestination(Line.Args[d], true, Name, Mask))
                    return false;
                std::string Expression = Results[d];
                if (Scale != 1.0)
                    Expression = "(" + Expression + ") * " + std::to_string(Scale);
                if (bSaturate)
                    Expression = "saturate(" + Expression + ")";
                Body += "  ";
                WriteAssignment(Body, Name, Mask, Expression);
            }
            Body += "    }\n";
            continue;
        }
        // the xbox final combiner: rgb = A*B + (1-A)*C + D, alpha = G, inputs and result clamped to 0..1
        if (Op == "xfc")
        {
            if (Line.Args.size() != 7)
                return false;
            std::string S[7];
            for (int i = 0; i < 7; i++)
            {
                S[i] = SourceExpression(Line.Args[i], true);
                if (S[i].empty())
                    return false;
                S[i] = "saturate(" + S[i] + ")";
            }
            Body += "    { float4 xfcProd = " + S[4] + " * " + S[5] + ";\n";
            Body += "      r[0] = saturate(float4((" + S[0] + " * " + S[1] + " + (float4(1.0) - " + S[0] + ") * " + S[2] + " + " + S[3] + ").rgb, (" + S[6] + ").a)); }\n";
            continue;
        }

        std::string Name, Mask;
        if (!ParseDestination(Line.Args[0], true, Name, Mask))
            return false;
        std::vector<std::string> Sources;
        for (size_t i = 1; i < Line.Args.size(); i++)
        {
            Sources.push_back(SourceExpression(Line.Args[i], true));
            if (Sources.back().empty())
                return false;
        }
        std::string Expression = InstructionExpression(Op, Sources, true);
        if (Expression.empty())
            return false;
        if (Scale != 1.0)
            Expression = "(" + Expression + ") * " + std::to_string(Scale);
        if (bSaturate)
            Expression = "saturate(" + Expression + ")";
        WriteAssignment(Body, Name, Mask, Expression);
    }
    return bHeader;
}

const char* const GHeader = R"(#include <metal_stdlib>
using namespace metal;
struct VOut { float4 pos [[position]]; float4 d0; float4 d1; float4 t0; float4 t1; float4 t2; float4 t3; };
)";

}

bool TranslateHardwareShader(const std::string& VertexText, const std::string& PixelText, const std::string& Macros, unsigned CubeStages, std::string& OutSource)
{
    std::string VertexBody, PixelBody;
    if (!TranslateVertex(ExpandMacros(VertexText, Macros), VertexBody) || !TranslatePixel(PixelText, CubeStages, PixelBody))
        return false;

    OutSource = GHeader;
    OutSource += R"(vertex VOut vsmain(uint vid [[vertex_id]], constant float4* input [[buffer(0)]], constant float4* c [[buffer(1)]], constant int& inputCount [[buffer(2)]], constant float2& halfPixel [[buffer(3)]])
{
    VOut o = {};
    float4 v[16] = {};
    for (int n = 0; n < inputCount; n++)
        v[n] = input[vid * inputCount + n];
    float4 r[12] = {};
    float4 unusedFog = 0.0;
    float4 unusedPts = 0.0;
)";
    OutSource += VertexBody;
    OutSource += R"(    (void)unusedFog;
    (void)unusedPts;
    o.pos.xy += float2(halfPixel.x, -halfPixel.y) * o.pos.w;
    return o;
}
fragment float4 fsmain(VOut i [[stage_in]], constant float4* c [[buffer(0)]], constant float& alphaRef [[buffer(1)]], constant int* linear [[buffer(2)]], constant float* bump [[buffer(3)]])";
    for (int Stage = 0; Stage < 4; Stage++)
    {
        const std::string N = std::to_string(Stage);
        OutSource += std::string(",\n    ") + (CubeStages & (1u << Stage) ? "texturecube" : "texture2d") + "<float> tex" + N + " [[texture(" + N + ")]], sampler s" + N + " [[sampler(" + N + ")]]";
    }
    OutSource += R"()
{
    float4 C[8];
    for (int n = 0; n < 8; n++)
        C[n] = c[n];
    float4 t[4] = {};
    float4 r[12] = {};
    float m[3] = {};
    (void)m;
)";
    OutSource += PixelBody;
    OutSource += R"(    if (alphaRef >= 0.0 && r[0].a <= alphaRef)
        discard_fragment();
    return r[0];
}
)";
    return true;
}
