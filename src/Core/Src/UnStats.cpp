#include "Core.h"
#include "UnMath.h"

FStats GStats;

FStatRecord::FStatRecord(const TCHAR* InTag, FStatRecord* InParent)
    : DWORD0(0), Count(0), Pad1(0), Pad2(0), Tag(InTag), DWORD20(0), Parent(nullptr), Children(nullptr), NextChild(nullptr)
{
    if (InParent)
    {
        // pc (core 0x10169830): a parent folded under another of the same tag has an empty tag; the child goes to that one
        if (!*InParent->Tag)
            InParent = InParent->Parent;
        InParent->AddChild(this);
    }
}

FStatRecord::FStatRecord(const TCHAR* InTag, const TCHAR* ParentTag)
    : DWORD0(0), Count(0), Pad1(0), Pad2(0), Tag(InTag), DWORD20(0), Children(nullptr), NextChild(nullptr)
{
    Parent = Main().FindStat(ParentTag, true);
    if (Parent)
        Parent->AddChild(this);
}

FStatRecord::~FStatRecord()
{
    if (!Parent)
        return;
    for (FStatRecord** Link = &Parent->Children; *Link; Link = &(*Link)->NextChild)
        if (*Link == this)
        {
            *Link = NextChild;
            return;
        }
}

void FStatRecord::AddChild(FStatRecord* Child)
{
    FStatRecord** Link = &Children;
    for (; *Link; Link = &(*Link)->NextChild)
    {
        if (appStricmp((*Link)->Tag, Child->Tag) == 0)
        {
            (*Link)->AddChild(Child);
            Child->Tag = TEXT("");
            return;
        }
    }
    *Link = Child;
    Child->Parent = this;
}

FStatRecord* FStatRecord::FindStat(const TCHAR* InTag, bool Recursive)
{
    if (Tag && appStricmp(Tag, InTag) == 0)
        return this;
    for (FStatRecord* Child = Children; Child; Child = Child->NextChild)
    {
        if (appStricmp(Child->Tag, InTag) == 0)
            return Child;
    }
    if (Recursive)
    {
        for (FStatRecord* Child = Children; Child; Child = Child->NextChild)
        {
            if (FStatRecord* Found = Child->FindStat(InTag, true))
                return Found;
        }
    }
    return nullptr;
}

void FStatRecord::Tick()
{
    ChildrenShown = false;
    for (FStatRecord* Child = Children; Child; Child = Child->NextChild)
    {
        Child->Tick();
        if (Child != &Ignore())
            DWORD0 += Child->DWORD0;
        if (Child->DWORD20 || Child->ChildrenShown)
            ChildrenShown = true;
    }
}

void FStatRecord::UpdateAverage(FLOAT Fraction)
{
    for (FStatRecord* Child = Children; Child; Child = Child->NextChild)
        Child->UpdateAverage(Fraction);
    DWORD0 = static_cast<DWORD>(static_cast<INT>(Pad1 - DWORD0) * Fraction + static_cast<FLOAT>(DWORD0));
    Count = static_cast<DWORD>(static_cast<INT>(Pad2 - Count) * Fraction + static_cast<FLOAT>(Count));
}

FString FStatRecord::ToString() const
{
    FString Result;
    if (Pad1 != 0)
        Result = FString::Printf(TEXT("%4.1f ms"), static_cast<DOUBLE>(Pad1) * GSecondsPerCycle * 1000.0);
    if (Pad2 != 0)
    {
        if (Pad1 != 0)
            Result += TEXT(" / ");
        if (Pad2 >= 0x4000000)
            Result += FString::Printf(TEXT("%u M"), Pad2 >> 0x14);
        else if (Pad2 >= 0x10000)
            Result += FString::Printf(TEXT("%u K"), Pad2 >> 10);
        else
            Result += FString::Printf(TEXT("%u"), Pad2);
    }
    return Result;
}

FStatRecord& FStatRecord::Main()
{
    static FStatRecord Frame(TEXT("Frame"), static_cast<FStatRecord*>(nullptr));
    return Frame;
}

FStatRecord& FStatRecord::Ignore()
{
    static FStatRecord IgnoreRecord(TEXT("Ignore"), &Main());
    return IgnoreRecord;
}

void FStatIterator::operator++()
{
    if (bDone)
        return;
    if (Record->Children)
    {
        Record = Record->Children;
        return;
    }
    if (Record->NextChild)
    {
        Record = Record->NextChild;
        return;
    }
    // up until a parent has a next sibling
    do
    {
        Record = Record->Parent;
        if (!Record)
            return;
    } while (!Record->NextChild);
    Record = Record->NextChild;
}

FStats::FStats()
    : Unknown0(1), Unknown1(0), Unknown2(0), Unknown4(1.f), Unknown8(0.f)
{
}

void FStats::Clear()
{
    Unknown8 = 0.f;
    UnknownC.Empty();
}

void FStats::SaveContextHeader(FArchive& Ar)
{
    Ar.SerializeText(TEXT("BUILD,PLATFORM,DATE,TIME,NOTE,"));
}

void FStats::SaveContextData(FArchive& Ar, const FString& Note)
{
    Ar.SerializeText(GBuildLabel + TEXT(",") + GPlatformName + TEXT(",") + appTimestamp(1, 0) + TEXT(",") + appTimestamp(0, 1)
        + TEXT(",") + Note + TEXT(","));
}

FString FStatRecord::GetFullName() const
{
    return Parent ? Parent->GetFullName() + TEXT(".") + Tag : FString(Tag);
}

void FStats::SaveStatsHeader(FArchive& Ar)
{
    Ar.SerializeText(TEXT("X,Y,Z,YAW,PITCH,AVG MODE,AVG INTERVAL,FPS,"));
    for (FStatIterator It(&FStatRecord::Main()); It; ++It)
        if (*It->Tag)
            Ar.SerializeText(It->GetFullName() + TEXT(","));
}

void FStats::SaveStatsRow(FArchive& Ar)
{
    Ar.SerializeText(FString(Unknown1 ? TEXT("PEAK") : TEXT("AVG")) + TEXT(",") + FString::Printf(TEXT("%g"), Unknown4) + TEXT(","));
    Ar.SerializeText(FString::Printf(TEXT("%.2f, "), 1.0 / (static_cast<DOUBLE>(FStatRecord::Main().Pad1) * GSecondsPerCycle)));
    for (FStatIterator It(&FStatRecord::Main()); It; ++It)
        if (*It->Tag)
            Ar.SerializeText(FString::Printf(TEXT("%.2f, "), static_cast<DOUBLE>(It->Pad1) * GSecondsPerCycle * 1000.0));
}

void FStats::SaveStatsToFile(const FString& MapName, const FString& Note, const FString& Position)
{
    const FString Filename = (GOutDir * *MapName) + TEXT("_time_") + FString::Printf(TEXT("%d"), ENGINE_BUILD) + TEXT(".csv");
    const UBOOL bExists = GFileManager->FileSize(*Filename) > 0;
    // 0x10 appends
    FArchive* Ar = GFileManager->CreateFileWriter(*Filename, 0x10, GLogDetail);
    if (!Ar)
        return;
    if (!bExists)
    {
        SaveContextHeader(*Ar);
        SaveStatsHeader(*Ar);
        Ar->SerializeText(TEXT("\r\n"));
    }
    SaveContextData(*Ar, Note);
    Ar->SerializeText(Position + TEXT(","));
    SaveStatsRow(*Ar);
    Ar->SerializeText(TEXT("\r\n"));
    delete Ar;
}

void FStats::SaveHistoryToFile(const FString& MapName, const FString& Note)
{
    if (!Unknown2 || !UnknownC.Num())
        return;
    // the name without a number is made and then always replaced
    FString Filename(GOutDir * TEXT("!") + MapName + TEXT("_fps.csv"));
    INT Index = 1;
    do
    {
        Filename = GOutDir * TEXT("!") + MapName + TEXT("_fps_") + FString::Printf(TEXT("%d"), Index) + TEXT(".csv");
    } while (GFileManager->FileSize(*Filename) >= 0 && ++Index < 0x10000);
    FArchive* Ar = GFileManager->CreateFileWriter(*Filename, 1, GLogDetail);
    if (!Ar)
        return;
    SaveContextHeader(*Ar);
    Ar->SerializeText(TEXT("\r\n"));
    SaveContextData(*Ar, Note);
    Ar->SerializeText(TEXT("\r\n"));
    for (INT i = 0; i < UnknownC.Num(); i++)
        Ar->SerializeText(FString::Printf(TEXT("%d"), UnknownC[i]) + TEXT("\r\n"));
    delete Ar;
    UnknownC.Empty();
}

void FStats::Tick()
{
    if (Unknown8 == 0.f)
    {
        for (FStatIterator It(&FStatRecord::Main()); It; ++It)
        {
            It->Count = 0;
            It->DWORD0 = 0;
            It->Pad2 = 0;
            It->Pad1 = 0;
        }
        Unknown8 = 1e-6f;
    }

    // pc (core 0x10169ac0): a cycle clock runs on the frame's record from the end of one tick to the start of the next.
    // the retail xbox build has it compiled out, so there no frame is ever counted.
    FStatRecord& Frame = FStatRecord::Main();
    if (Unknown0 && Frame.DWORD0)
    {
        Frame.DWORD0 += appCycles();
        // the frame's own cycles, outside any child
        static FStatRecord Misc(TEXT("Misc"), &Frame);
        const DWORD OwnCycles = Frame.DWORD0;
        Frame.Tick();
        const FLOAT FrameSeconds = static_cast<FLOAT>(Frame.DWORD0) * static_cast<FLOAT>(GSecondsPerCycle);
        Misc.DWORD0 = OwnCycles;
        Unknown8 += FrameSeconds;

        if (!Unknown2)
        {
            UnknownC.Empty();
        }
        else
        {
            INT FrameRate = appRound(1.f / FrameSeconds);
            if (FrameRate >= 0)
            {
                if (FrameRate > 254)
                    FrameRate = 255;
                if (FrameRate > 0)
                    UnknownC.AddItem(static_cast<BYTE>(FrameRate));
            }
        }

        if (Unknown4 != 0.f)
        {
            FLOAT Window = Unknown8;
            if (Unknown4 >= 0.f && Unknown4 <= Unknown8)
                Window = Unknown4;
            if (FrameSeconds < Window)
                Frame.UpdateAverage(1.f - FrameSeconds / Window);
        }

        if (!Unknown1 || Frame.Pad1 < Frame.DWORD0)
        {
            for (FStatIterator It(&Frame); It; ++It)
            {
                It->Pad1 = It->DWORD0;
                It->Pad2 = It->Count;
            }
        }
    }

    for (FStatIterator It(&FStatRecord::Main()); It; ++It)
    {
        It->Count = 0;
        It->DWORD0 = 0;
    }
    Frame.DWORD0 -= appCycles();
}
