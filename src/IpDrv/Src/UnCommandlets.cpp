#include "IpDrvClasses.h"

#define COMPRESSED_SUFFIX TEXT(".uz2")

// 0x0022d3b0
INT UCompressCommandlet::Main(const TCHAR* Parms)
{
    FString Wildcard;
    if (!ParseToken(Parms, Wildcard, 0))
        GError->Logf(TEXT("Source file(s) not specified"));
    do
    {
        if (Wildcard.Len() >= 1 && (*Wildcard)[0] == '-')
            continue;
        FString Path;
        INT Slash = Wildcard.InStr(TEXT("\\"), 1);
        if (Slash != -1)
            Path = Wildcard.Left(Slash + 1);
        TArray<FString> Files = GFileManager->FindFiles(*Wildcard, 1, 0);
        if (Files.Num() == 0)
            GError->Logf(TEXT("Source %s not found"), *Wildcard);
        for (INT i = 0; i < Files.Num(); i++)
        {
            FString Src = Path + Files[i];
            INT Result = GFileManager->Copy(*Src, *Src, 1, 1, 0, 1, nullptr);
            if (Result == 2)
                GError->Logf(TEXT("Error occurred opening %s"), *Src);
            else if (Result == 3)
                GError->Logf(TEXT("Error occurred creating %s%s"), *Src, COMPRESSED_SUFFIX);
            else if (Result != 0)
                GError->Logf(TEXT("Error occurred compressing %s"), *Src);
            INT SrcSize = GFileManager->FileSize(*Src);
            INT DestSize = GFileManager->FileSize(*(Src + COMPRESSED_SUFFIX));
            GWarn->Logf(TEXT("Compressed %s -> %s%s (%d%%)"), *Src, *Src, COMPRESSED_SUFFIX, DestSize * 100 / SrcSize);
        }
    } while (ParseToken(Parms, Wildcard, 0));
    return 0;
}

// 0x0022d1aa
INT UDecompressCommandlet::Main(const TCHAR* Parms)
{
    FString Src;
    if (!ParseToken(Parms, Src, 0))
        GError->Logf(TEXT("Compressed file not specified"));
    FString Dest;
    if (Src.Right(appStrlen(COMPRESSED_SUFFIX)) == COMPRESSED_SUFFIX)
        Dest = Src.Left(Src.Len() - appStrlen(COMPRESSED_SUFFIX));
    else
        GError->Logf(TEXT("Compressed files must end in %s"), COMPRESSED_SUFFIX);
    INT Result = GFileManager->Copy(*Dest, *Dest, 1, 1, 0, 2, nullptr);
    if (Result == 2)
        GError->Logf(TEXT("Error occurred opening %s%s"), *Dest, COMPRESSED_SUFFIX);
    else if (Result == 3)
        GError->Logf(TEXT("Error occurred creating %s"), *Dest);
    else if (Result != 0)
        GError->Logf(TEXT("Error occurred decompressing %s"), *Dest);
    GWarn->Logf(TEXT("Decompressed %s -> %s"), *Src, *Dest);
    return 0;
}
