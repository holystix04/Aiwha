#include "ScriptLexer.h"

#include "Core.h"

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <strings.h>

bool FToken::Is(const char* Symbol) const
{
    return Type == ETokenType::Symbol && Text == Symbol;
}

bool FToken::IsWord(const char* Word) const
{
    return Type == ETokenType::Identifier && !appStricmp(Text.c_str(), Word);
}

std::vector<FToken> TokenizeScript(const std::string& Source, std::string& Error)
{
    // longest first, so "<<=" is not read as "<<" then "="
    static const char* const Symbols[] = {
        ">>>", "<<", ">>", "==", "!=", "<=", ">=", "&&", "||", "^^", "++", "--", "+=", "-=", "*=", "/=", "~=", "$=", "@=", "**",
        "{", "}", "(", ")", "[", "]", ";", ",", ".", ":", "=", "<", ">", "+", "-", "*", "/", "%", "!", "~", "&", "|", "^", "$", "@", "?", "#",
    };
    std::vector<FToken> Tokens;
    size_t i = 0;
    int Line = 1;
    const size_t N = Source.size();
    while (i < N)
    {
        const char C = Source[i];
        if (C == '\n')
        {
            Line++;
            i++;
            continue;
        }
        if (isspace(static_cast<unsigned char>(C)))
        {
            i++;
            continue;
        }
        if (C == '/' && i + 1 < N && Source[i + 1] == '/')
        {
            while (i < N && Source[i] != '\n')
                i++;
            continue;
        }
        if (C == '/' && i + 1 < N && Source[i + 1] == '*')
        {
            i += 2;
            while (i + 1 < N && !(Source[i] == '*' && Source[i + 1] == '/'))
            {
                if (Source[i] == '\n')
                    Line++;
                i++;
            }
            i += 2;
            continue;
        }
        // #exec and other directives run to the end of the line
        if (C == '#' && (Tokens.empty() || Tokens.back().Line != Line))
        {
            while (i < N && Source[i] != '\n')
                i++;
            continue;
        }

        FToken Token;
        Token.Line = Line;
        Token.Pos = i;
        if (isalpha(static_cast<unsigned char>(C)) || C == '_')
        {
            size_t Start = i;
            while (i < N && (isalnum(static_cast<unsigned char>(Source[i])) || Source[i] == '_'))
                i++;
            Token.Type = ETokenType::Identifier;
            Token.Text = Source.substr(Start, i - Start);
        }
        else if (isdigit(static_cast<unsigned char>(C)) || (C == '.' && i + 1 < N && isdigit(static_cast<unsigned char>(Source[i + 1]))))
        {
            size_t Start = i;
            if (C == '0' && i + 1 < N && (Source[i + 1] == 'x' || Source[i + 1] == 'X'))
            {
                i += 2;
                while (i < N && isxdigit(static_cast<unsigned char>(Source[i])))
                    i++;
                Token.Type = ETokenType::Int;
                Token.IntValue = static_cast<int>(strtoul(Source.substr(Start + 2, i - Start - 2).c_str(), nullptr, 16));
            }
            else
            {
                bool bFloat = false;
                while (i < N && (isdigit(static_cast<unsigned char>(Source[i])) || Source[i] == '.'))
                {
                    if (Source[i] == '.')
                    {
                        // "1.x" in a member chain is not a float
                        if (i + 1 < N && !isdigit(static_cast<unsigned char>(Source[i + 1])) && Source[i + 1] != 'e' && Source[i + 1] != 'E'
                            && Source[i + 1] != 'f' && !isspace(static_cast<unsigned char>(Source[i + 1])) && Source[i + 1] != ')' && Source[i + 1] != ','
                            && Source[i + 1] != ';')
                            break;
                        bFloat = true;
                    }
                    i++;
                }
                if (i < N && (Source[i] == 'e' || Source[i] == 'E'))
                {
                    bFloat = true;
                    i++;
                    if (i < N && (Source[i] == '+' || Source[i] == '-'))
                        i++;
                    while (i < N && isdigit(static_cast<unsigned char>(Source[i])))
                        i++;
                }
                const std::string Text = Source.substr(Start, i - Start);
                if (i < N && (Source[i] == 'f' || Source[i] == 'F'))
                {
                    bFloat = true;
                    i++;
                }
                if (bFloat)
                {
                    Token.Type = ETokenType::Float;
                    Token.FloatValue = strtof(Text.c_str(), nullptr);
                }
                else
                {
                    Token.Type = ETokenType::Int;
                    Token.IntValue = static_cast<int>(strtoll(Text.c_str(), nullptr, 10));
                }
            }
            Token.Text = Source.substr(Start, i - Start);
        }
        else if (C == '"' || C == '\'')
        {
            const char Quote = C;
            i++;
            std::string Text;
            while (i < N && Source[i] != Quote)
            {
                if (Source[i] == '\\' && i + 1 < N)
                {
                    i++;
                    const char E = Source[i];
                    Text += E == 'n' ? '\n' : E == 't' ? '\t' : E;
                    i++;
                    continue;
                }
                if (Source[i] == '\n')
                    Line++;
                Text += Source[i++];
            }
            if (i >= N)
            {
                Error = "line " + std::to_string(Token.Line) + ": unterminated " + (Quote == '"' ? "string" : "name");
                return {};
            }
            i++;
            Token.Type = Quote == '"' ? ETokenType::String : ETokenType::Name;
            Token.Text = Text;
        }
        else
        {
            bool bFound = false;
            for (const char* Symbol : Symbols)
            {
                const size_t Len = strlen(Symbol);
                if (!Source.compare(i, Len, Symbol))
                {
                    Token.Type = ETokenType::Symbol;
                    Token.Text = Symbol;
                    i += Len;
                    bFound = true;
                    break;
                }
            }
            if (!bFound)
            {
                Error = "line " + std::to_string(Line) + ": unexpected character '" + std::string(1, C) + "'";
                return {};
            }
        }
        Token.EndPos = i;
        Tokens.push_back(Token);
    }
    FToken EndToken;
    EndToken.Line = Line;
    EndToken.Pos = EndToken.EndPos = N;
    Tokens.push_back(EndToken);
    return Tokens;
}
