// splits unrealscript source into tokens
#pragma once

#include <string>
#include <vector>

enum class ETokenType
{
    End,
    Identifier,
    Int,
    Float,
    String,
    Name,
    Symbol,
};

struct FToken
{
    ETokenType Type = ETokenType::End;
    std::string Text;   // identifier, symbol, or the contents of a string or name
    int IntValue = 0;
    float FloatValue = 0.f;
    int Line = 0;
    // byte offset of the token in the source, for skipping blocks such as defaultproperties as raw text
    size_t Pos = 0;
    size_t EndPos = 0;

    bool Is(const char* Symbol) const;
    // identifiers compare without case, as unrealscript does
    bool IsWord(const char* Word) const;
};

// the whole file as tokens, comments and #exec lines dropped
std::vector<FToken> TokenizeScript(const std::string& Source, std::string& Error);
