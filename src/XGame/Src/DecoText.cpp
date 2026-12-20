#include "XGameClasses.h"

#include <ctype.h>

static UBOOL IsSpace(TCHAR Ch)
{
    return isspace(static_cast<BYTE>(Ch)) != 0;
}

static void AddRow(UDecoText* DecoText, const TCHAR* Start, INT Len)
{
    new (&DecoText->Rows[DecoText->Rows.Add(1)]) FString(FString(Start).Left(Len));
}

void UDecoText::Parse(const TCHAR* Text, INT ColumnCount)
{
    if (ColumnCount >= 0x80)
    {
        GLog->Logf(NAME_Error, TEXT("Couldn't parse DecoText into %d columns (only %d are supported)"), ColumnCount, 0x7f);
        ColumnCount = 0x7f;
    }
    else if (ColumnCount < 1)
    {
        GLog->Logf(NAME_Error, TEXT("Couldn't parse DecoText into %d columns"), ColumnCount);
        return;
    }

    const TCHAR* S = Text;
    const TCHAR* Line = Text;
    const TCHAR* Word = Text;
    const TCHAR* WordEnd = Text;
    for (;;)
    {
        while (IsSpace(*S))
            S++;
        while (!IsSpace(*S) && *S && *S != '|')
            S++;

        INT Len = S - Word;
        if (Len > ColumnCount)
        {
            // a word too long for a row gets a row of its own
            if (WordEnd - Line > 0)
                AddRow(this, Line, WordEnd - Line);
            AddRow(this, Word, Len);
            while (IsSpace(*S))
                S++;
            Line = Word = WordEnd = S;
            continue;
        }
        Len = S - Line;
        if (Len > ColumnCount)
        {
            // the word doesn't fit on this row; rescan it on the next
            if (WordEnd - Line > 0)
                AddRow(this, Line, WordEnd - Line);
            S = WordEnd;
            while (IsSpace(*S))
                S++;
            Line = Word = WordEnd = S;
            continue;
        }
        if (*S && *S != '|')
        {
            Word = WordEnd = S;
            continue;
        }
        AddRow(this, Line, Len);
        if (!*S)
            break;
        S++;
        Line = Word = WordEnd = S;
    }
}

static UBOOL HasPrefix(const TCHAR* Str, const TCHAR* Prefix)
{
    return appStrnicmp(Str, Prefix, appStrlen(Prefix)) == 0;
}

UDecoText* UxUtil::LoadDecoText(const TCHAR* Name, INT ColumnCount)
{
    const TCHAR* Source = Name;
    TCHAR Contents[0x4000];
    if (HasPrefix(Name, TEXT("XMaps.")) || HasPrefix(Name, TEXT("XGames.")) || HasPrefix(Name, TEXT("XInterfaceDeco."))
        || HasPrefix(Name, TEXT("XPlayers.")))
    {
        TCHAR Package[0x200];
        TCHAR Key[0x200];
        TCHAR Filename[0x200];
        const TCHAR* In = Name;
        TCHAR* Out = Package;
        INT Room = 0x1ff;
        while (*In != '.')
        {
            if (!*In || Room < 1)
                return nullptr;
            *Out++ = *In++;
            Room--;
        }
        *Out = 0;
        appStrncpy(Key, In + 1, ARRAY_COUNT(Key));
        if (!appStrlen(Key))
            return nullptr;

        appSprintf(Filename, TEXT("%s.%s"), Package, UObject::GetLanguage());
        UBOOL bFound = GConfig->GetString(TEXT("DecoText"), Key, Contents, ARRAY_COUNT(Contents), Filename);
        if (!bFound)
        {
            appSprintf(Filename, TEXT("%s.%s"), Package, TEXT("int"));
            bFound = GConfig->GetString(TEXT("DecoText"), Key, Contents, ARRAY_COUNT(Contents), Filename);
        }
        if (!bFound)
        {
            GLog->Logf(NAME_Error, TEXT("Couldn't load DecoText %s.%s"), Package, Key);
            return nullptr;
        }
        Source = Contents;
    }

    UDecoText* Result = CastChecked<UDecoText>(UObject::StaticConstructObject(UDecoText::StaticClass(), UObject::GetTransientPackage(),
        NAME_None, RF_Public | RF_Transient, nullptr, GError));
    Result->TextName = Name;
    Result->Parse(Source, ColumnCount);
    return Result;
}
