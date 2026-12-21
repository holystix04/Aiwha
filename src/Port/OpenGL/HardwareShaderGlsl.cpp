// the glsl version of the mac's HardwareShaderMsl.cpp. registers are single variables, not arrays, for vitaGL's
// glsl translator; the vertex inputs are attributes a_i0 to a_i15, read through a_v0 to a_v15.
#include "HardwareShaderGlsl.h"

#include <algorithm>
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

// the vertex inputs a program reads
unsigned GInputs = 0;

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

std::string Clamp01(const std::string& Expression)
{
    return "clamp(" + Expression + ", 0.0, 1.0)";
}

// a source register as a vec4 expression, or empty if the register is not allowed here
std::string RegisterExpression(const std::string& Name, bool bPixel)
{
    // the xbox final combiner's inputs; this path has no fog, so its factor stays 1
    if (bPixel)
    {
        if (Name == "zero") return "vec4(0.0)";
        if (Name == "fog") return "vec4(0.0, 0.0, 0.0, 1.0)";
        if (Name == "sum") return "(r0 + vd1)";
        if (Name == "prod") return "xfcProd";
    }
    if (Name.size() < 2 || !IsNumber(Name.substr(1)))
        return std::string();
    const int Index = atoi(Name.c_str() + 1);
    const std::string N = std::to_string(Index);
    switch (Name[0])
    {
    case 'r': return Index < 12 ? "r" + N : std::string();
    case 'c':
        if (Index >= (bPixel ? 8 : 96))
            return std::string();
        return bPixel ? "C" + N : "c[" + N + "]";
    case 'v':
        if (bPixel)
            return Index < 2 ? "vd" + N : std::string();
        if (Index >= 16)
            return std::string();
        GInputs |= 1u << Index;
        return "a_v" + N;
    case 't': return bPixel && Index < 4 ? "t" + N : std::string();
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
    for (char& C : Swizzle)
    {
        // glsl does not mix the two sets in one swizzle
        const char* Found = strchr("xyzwrgba", C);
        if (!Found || !C)
            return std::string();
        C = "xyzwxyzw"[Found - "xyzwrgba"];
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
        Result = Clamp01(Result);
    if (bBias)
        Result = "(" + Result + " - vec4(0.5))";
    if (bBx2)
        Result = "(2.0 * (" + Result + " - vec4(0.5)))";
    if (bNegate)
        Result = "(-" + Result + ")";
    if (bInvert)
        Result = "(vec4(1.0) - " + Result + ")";
    return Result;
}

// the write mask in xyzw letters; false if it names something else
bool NormaliseMask(std::string& Mask)
{
    for (char& C : Mask)
    {
        const char* Found = strchr("xyzwrgba", C);
        if (!Found || !C)
            return false;
        C = "xyzwxyzw"[Found - "xyzwrgba"];
    }
    return true;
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
    if (!NormaliseMask(Mask))
        return false;
    if (Reg.size() >= 2 && Reg[0] == 'r' && IsNumber(Reg.substr(1)) && atoi(Reg.c_str() + 1) < 12)
    {
        Name = "r" + std::to_string(atoi(Reg.c_str() + 1));
        return true;
    }
    if (bPixel)
        return false;
    if (Reg == "opos") Name = "oPos";
    else if (Reg == "od0") Name = "vd0";
    else if (Reg == "od1") Name = "vd1";
    else if (Reg == "ot0") Name = "vt0";
    else if (Reg == "ot1") Name = "vt1";
    else if (Reg == "ot2") Name = "vt2";
    else if (Reg == "ot3") Name = "vt3";
    else if (Reg == "ofog") Name = "unusedFog";
    else if (Reg == "opts") Name = "unusedPts";
    else return false;
    return true;
}

// one vec4 result for a pixel or vertex arithmetic instruction
std::string InstructionExpression(const std::string& Op, const std::vector<std::string>& S, bool bPixel)
{
    const size_t N = S.size();
    if (Op == "mov" && N == 1) return S[0];
    if (Op == "add" && N == 2) return S[0] + " + " + S[1];
    if (Op == "sub" && N == 2) return S[0] + " - " + S[1];
    if (Op == "mul" && N == 2) return S[0] + " * " + S[1];
    if (Op == "mad" && N == 3) return S[0] + " * " + S[1] + " + " + S[2];
    if (Op == "dp3" && N == 2) return "vec4(dot((" + S[0] + ").xyz, (" + S[1] + ").xyz))";
    if (bPixel)
    {
        if (Op == "lrp" && N == 3) return "mix(" + S[2] + ", " + S[1] + ", " + S[0] + ")";
        if (Op == "cnd" && N == 3) return "((" + S[0] + ").w > 0.5 ? " + S[1] + " : " + S[2] + ")";
        return std::string();
    }
    if (Op == "dp4" && N == 2) return "vec4(dot(" + S[0] + ", " + S[1] + "))";
    if (Op == "min" && N == 2) return "min(" + S[0] + ", " + S[1] + ")";
    if (Op == "max" && N == 2) return "max(" + S[0] + ", " + S[1] + ")";
    if (Op == "rcp" && N == 1) return "vec4(1.0 / (" + S[0] + ").x)";
    if (Op == "rsq" && N == 1) return "vec4(1.0 / sqrt(abs((" + S[0] + ").x)))";
    if (Op == "frc" && N == 1) return "fract(" + S[0] + ")";
    // step(edge, x) is 1 where x >= edge
    if (Op == "sge" && N == 2) return "step(" + S[1] + ", " + S[0] + ")";
    if (Op == "slt" && N == 2) return "(vec4(1.0) - step(" + S[1] + ", " + S[0] + "))";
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

// a 2d sample of stage N; u_ts scales the coordinates of a linear texture (format 13, a movie frame), addressed in
// texels as on the xbox. render targets are addressed from 0 to 1, as on the pc
std::string Sample2D(const std::string& N, const std::string& Coord)
{
    return "texture2D(s" + N + ", (" + Coord + ") * u_ts[" + N + "].xy)";
}

// signed textures are kept biased by half; u_sg marks the components to decode
std::string Decode(const std::string& N)
{
    return "    t" + N + " = mix(t" + N + ", max((t" + N + " * 255.0 - 128.0) / 127.0, -1.0), u_sg[" + N + "]);\n";
}

bool TranslatePixel(const std::string& Text, unsigned CubeStages, std::string& Body)
{
    static const char* const Components[4] = {"x", "y", "z", "w"};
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
            if (Line.Args.size() != 5 || Line.Args[0].size() < 2 || Line.Args[0][0] != 'c' || !IsNumber(Line.Args[0].substr(1)) || atoi(Line.Args[0].c_str() + 1) >= 8)
                return false;
            Body += "    C" + Line.Args[0].substr(1) + " = vec4(float(" + Line.Args[1] + "), float(" + Line.Args[2] + "), float(" + Line.Args[3] + "), float(" + Line.Args[4] + "));\n";
            continue;
        }
        if (Line.Op == "tex")
        {
            const int Stage = Line.Args.size() == 1 ? TextureStage(Line.Args[0]) : -1;
            if (Stage < 0)
                return false;
            const std::string N = std::to_string(Stage);
            if (CubeStages & (1u << Stage))
                Body += "    t" + N + " = textureCube(s" + N + ", vt" + N + ".xyz);\n";
            else
                Body += "    t" + N + " = " + Sample2D(N, "vt" + N + ".xy") + ";\n";
            Body += Decode(N);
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
            Body += "    t" + N + " = " + Sample2D(N, "vt" + N + ".xy + u_bump." + Components[Stage] + " * t" + F + ".xy") + ";\n";
            Body += Decode(N);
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
            const std::string Row = "dot(vt" + N + ".xyz, (" + Source + ").xyz)";
            if (Line.Op == "texreg2rgb")
            {
                if (bCube)
                    Body += "    t" + N + " = textureCube(s" + N + ", (" + Source + ").xyz);\n";
                else
                    Body += "    t" + N + " = texture2D(s" + N + ", (" + Source + ").xy);\n";
                Body += Decode(N);
                continue;
            }
            if (Pads > 2)
                return false;
            Body += "    m" + std::to_string(Pads) + " = " + Row + ";\n";
            if (Line.Op == "texm3x2pad" || Line.Op == "texm3x3pad")
            {
                Pads++;
                continue;
            }
            if (Line.Op == "texm3x2tex")
            {
                if (bCube || Pads != 1)
                    return false;
                Body += "    t" + N + " = texture2D(s" + N + ", vec2(m0, m1));\n";
            }
            else
            {
                // the eye vector rides in the w of the three matrix rows
                if (!bCube || Pads != 2 || Stage < 2)
                    return false;
                const std::string A = std::to_string(Stage - 2), B = std::to_string(Stage - 1);
                Body += "    { vec3 n = vec3(m0, m1, m2); vec3 e = vec3(vt" + A + ".w, vt" + B + ".w, vt" + N + ".w);\n";
                Body += "      t" + N + " = textureCube(s" + N + ", 2.0 * dot(n, e) / dot(n, n) * n - e); }\n";
            }
            Body += Decode(N);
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
            const auto Dot = [](const std::string& A, const std::string& B) { return "vec4(dot((" + A + ").xyz, (" + B + ").xyz))"; };
            std::string Results[3] = {Op == "xdm" || Op == "xdd" ? Dot(S[0], S[1]) : S[0] + " * " + S[1], Op == "xdd" ? Dot(S[2], S[3]) : S[2] + " * " + S[3], ""};
            Body += "    { vec4 p0 = " + Results[0] + "; vec4 p1 = " + Results[1] + ";\n";
            Results[0] = "p0";
            Results[1] = "p1";
            Results[2] = Op == "xmma" ? "p0 + p1" : "(r0.w > 0.5 ? p1 : p0)";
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
                    Expression = Clamp01(Expression);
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
                S[i] = Clamp01(S[i]);
            }
            Body += "    { vec4 xfcProd = " + S[4] + " * " + S[5] + ";\n";
            Body += "      r0 = " + Clamp01("vec4((" + S[0] + " * " + S[1] + " + (vec4(1.0) - " + S[0] + ") * " + S[2] + " + " + S[3] + ").xyz, (" + S[6] + ").w)") + "; }\n";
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
            Expression = Clamp01(Expression);
        WriteAssignment(Body, Name, Mask, Expression);
    }
    return bHeader;
}

const char* const GVaryings = "varying vec4 vd0; varying vec4 vd1; varying vec4 vt0; varying vec4 vt1; varying vec4 vt2; varying vec4 vt3;\n";

std::string Registers()
{
    std::string Text;
    for (int i = 0; i < 12; i++)
        Text += "    vec4 r" + std::to_string(i) + " = vec4(0.0);\n";
    return Text;
}

}

bool TranslateHardwareShaderGlsl(const std::string& VertexText, const std::string& PixelText, const std::string& Macros, unsigned CubeStages,
    unsigned ColorInputs, bool bAlphaTest, std::string& OutVertex, std::string& OutFragment, unsigned& OutInputs)
{
    GInputs = 0;
    std::string VertexBody, PixelBody;
    if (!TranslateVertex(ExpandMacros(VertexText, Macros), VertexBody) || !TranslatePixel(PixelText, CubeStages, PixelBody))
        return false;
    OutInputs = GInputs;

    // a stage whose coordinates the pixel program only reads through plain 2d samples (tex, texbem) takes its texel
    // scale in the vertex program (u_vts), so a tex read is no longer dependent on maths in the pixel program
    std::string VertexScale;
    for (int Stage = 0; Stage < 4; Stage++)
    {
        if (CubeStages & (1u << Stage))
            continue;
        const std::string N = std::to_string(Stage);
        const std::string Var = "vt" + N;
        const std::string Plain = "texture2D(s" + N + ", (" + Var + ".xy) * u_ts[" + N + "].xy)";
        const std::string BumpHead = "texture2D(s" + N + ", (" + Var + ".xy + ";
        const std::string BumpTail = ") * u_ts[" + N + "].xy)";
        size_t Uses = 0, Reads = 0;
        for (size_t At = PixelBody.find(Var); At != std::string::npos; At = PixelBody.find(Var, At + 1))
            Uses++;
        for (size_t At = PixelBody.find(Plain); At != std::string::npos; At = PixelBody.find(Plain, At + 1))
            Reads++;
        for (size_t At = PixelBody.find(BumpHead); At != std::string::npos; At = PixelBody.find(BumpHead, At + 1))
            Reads++;
        if (!Uses || Uses != Reads)
            continue;
        std::string Body;
        for (size_t At = 0;;)
        {
            const size_t P = PixelBody.find(Plain, At), B = PixelBody.find(BumpHead, At);
            const size_t Next = std::min(P, B);
            if (Next == std::string::npos)
            {
                Body += PixelBody.substr(At);
                break;
            }
            Body += PixelBody.substr(At, Next - At);
            if (Next == P)
            {
                Body += "texture2D(s" + N + ", " + Var + ".xy)";
                At = P + Plain.size();
            }
            else
            {
                // the bump offset is in texels too, so it alone keeps the pixel side scale
                const size_t Tail = PixelBody.find(BumpTail, B);
                if (Tail == std::string::npos)
                    return false;
                const std::string Offset = PixelBody.substr(B + BumpHead.size(), Tail - B - BumpHead.size());
                Body += "texture2D(s" + N + ", " + Var + ".xy + (" + Offset + ") * u_ts[" + N + "].xy)";
                At = Tail + BumpTail.size();
            }
        }
        PixelBody = Body;
        VertexScale += "    " + Var + ".xy *= u_vts[" + N + "].xy;\n";
    }
    // u_half is the half pixel in x and y, then the render target flip, then 1 for colours in d3d's byte order
    OutVertex = "uniform vec4 c[96];\nuniform vec4 u_half;\n";
    if (!VertexScale.empty())
        OutVertex += "uniform vec4 u_vts[4];\n";
    for (int i = 0; i < 16; i++)
    {
        if (GInputs & (1u << i))
            OutVertex += "attribute vec4 a_i" + std::to_string(i) + ";\n";
    }
    OutVertex += GVaryings;
    OutVertex += "void main()\n{\n";
    // colours read straight from a stream come in d3d's byte order (b, g, r, a); u_half.w says so
    for (int i = 0; i < 16; i++)
    {
        if (!(GInputs & (1u << i)))
            continue;
        const std::string N = std::to_string(i);
        OutVertex += (ColorInputs & (1u << i)) ? "    vec4 a_v" + N + " = u_half.w > 0.5 ? a_i" + N + ".zyxw : a_i" + N + ";\n"
                                               : "    vec4 a_v" + N + " = a_i" + N + ";\n";
    }
    OutVertex += Registers();
    OutVertex += R"(    vec4 oPos = vec4(0.0);
    vec4 unusedFog = vec4(0.0);
    vec4 unusedPts = vec4(0.0);
    vd0 = vec4(0.0); vd1 = vec4(0.0); vt0 = vec4(0.0); vt1 = vec4(0.0); vt2 = vec4(0.0); vt3 = vec4(0.0);
)";
    OutVertex += VertexBody;
    OutVertex += VertexScale;
    // as the metal backend: half a pixel right and down, then the target flip. depth stays d3d's 0 to 1, which the
    // backend sets with glClipControl.
    OutVertex += R"(    oPos.x += u_half.x * oPos.w;
    oPos.y -= u_half.y * oPos.w;
    gl_Position = vec4(oPos.x, oPos.y * u_half.z, oPos.z, oPos.w);
}
)";

    OutFragment = "uniform vec4 u_c[8];\nuniform vec4 u_ts[4];\nuniform vec4 u_sg[4];\nuniform vec4 u_bump;\nuniform float u_aref;\n";
    for (int Stage = 0; Stage < 4; Stage++)
        OutFragment += std::string("uniform ") + (CubeStages & (1u << Stage) ? "samplerCube" : "sampler2D") + " s" + std::to_string(Stage) + ";\n";
    OutFragment += GVaryings;
    OutFragment += "void main()\n{\n";
    for (int i = 0; i < 8; i++)
        OutFragment += "    vec4 C" + std::to_string(i) + " = u_c[" + std::to_string(i) + "];\n";
    OutFragment += "    vec4 t0 = vec4(0.0); vec4 t1 = vec4(0.0); vec4 t2 = vec4(0.0); vec4 t3 = vec4(0.0);\n";
    OutFragment += "    float m0 = 0.0; float m1 = 0.0; float m2 = 0.0;\n";
    OutFragment += Registers();
    OutFragment += PixelBody;
    if (bAlphaTest)
        OutFragment += "    if (r0.w <= u_aref)\n        discard;\n";
    OutFragment += "    gl_FragColor = r0;\n}\n";
    return true;
}
