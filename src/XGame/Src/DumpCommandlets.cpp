#include "XGameClasses.h"

// the listing code was compiled out of both builds: each commandlet reads its tokens, passes them to an empty
// UxUtil function and exits. an empty token is passed as null.
static const TCHAR* TokenOrNull(const FString& Token)
{
    return Token.Len() ? *Token : nullptr;
}

// 0x00060a95. the xbox folds the four commandlets' static constructors into this one; the pc keeps a copy for
// each (0x10701000, 0x10701200, 0x10701430, 0x10701610). each runs as a server, client and editor, without
// logging to stdout, lazy loading or the error count.
static void SetDumpFlags(UCommandlet* Commandlet)
{
    Commandlet->LogToStdout = 0;
    Commandlet->IsServer = 1;
    Commandlet->IsClient = 1;
    Commandlet->IsEditor = 1;
    Commandlet->LazyLoad = 0;
    Commandlet->ShowErrorCount = 0;
}

void UDumpGameListCommandlet::StaticConstructor() { SetDumpFlags(this); }
void UDumpMapListCommandlet::StaticConstructor() { SetDumpFlags(this); }
void UDumpMutatorListCommandlet::StaticConstructor() { SetDumpFlags(this); }
void UDumpWeaponListCommandlet::StaticConstructor() { SetDumpFlags(this); }

// 0x000a46d1, the pc's 0x10701630
INT UDumpWeaponListCommandlet::Main(const TCHAR* Parms)
{
    FString Token;
    ParseToken(Parms, Token, 0);
    UxUtil::GenerateWeaponList(TokenOrNull(Token));
    GIsRequestingExit = 1;
    return 0;
}

// 0x000b2776, the pc's 0x10701020
INT UDumpGameListCommandlet::Main(const TCHAR* Parms)
{
    FString Token;
    ParseToken(Parms, Token, 0);
    UxUtil::GenerateGameList(TokenOrNull(Token));
    GIsRequestingExit = 1;
    return 0;
}

// 0x00060aa6, the pc's 0x10701450
INT UDumpMutatorListCommandlet::Main(const TCHAR* Parms)
{
    FString Token;
    ParseToken(Parms, Token, 0);
    UxUtil::GenerateMutatorList(TokenOrNull(Token));
    GIsRequestingExit = 1;
    return 0;
}

// 0x000a941c, the pc's 0x10701220. the only one of the four that reads two tokens.
INT UDumpMapListCommandlet::Main(const TCHAR* Parms)
{
    FString First, Second;
    ParseToken(Parms, First, 0);
    ParseToken(Parms, Second, 0);
    UxUtil::GenerateMapList(TokenOrNull(First), TokenOrNull(Second));
    GIsRequestingExit = 1;
    return 0;
}
