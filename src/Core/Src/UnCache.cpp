#include "Core.h"

// 0x0018375c. SegSize splits the memory into segments that free space never crosses; 0 keeps it whole.
void FMemCache::Init(INT BytesToAllocate, INT InMaxItems, void* Start, INT SegSize)
{
    MaxItems = InMaxItems;
    MemSize = BytesToAllocate;
    MruId = 0;
    MruItem = nullptr;
    if (!Start)
        Start = appMalloc(BytesToAllocate);
    CacheMemory = static_cast<BYTE*>(Start);

    // every item starts on the unused list
    ItemMemory = static_cast<FCacheItem*>(appMalloc(MaxItems * sizeof(FCacheItem)));
    FCacheItem** Link = &UnusedItems;
    for (INT i = 0; i < MaxItems; i++)
    {
        *Link = &ItemMemory[i];
        Link = &ItemMemory[i].LinearNext;
    }
    *Link = nullptr;

    FCacheItem* Prev = nullptr;
    INT Segment;
    if (SegSize == 0)
    {
        Prev = UnusedItems;
        CreateNewFreeSpace(CacheMemory, CacheMemory + BytesToAllocate, nullptr, nullptr, 0);
        Segment = 1;
    }
    else
    {
        Segment = 0;
        FCacheItem* SegmentPrev = nullptr;
        for (INT Offset = 0, Remaining = BytesToAllocate; Offset < BytesToAllocate; Offset += SegSize, Remaining -= SegSize, Segment++)
        {
            Prev = UnusedItems;
            CreateNewFreeSpace(CacheMemory + Offset, CacheMemory + Offset + (Remaining < SegSize ? Remaining : SegSize), SegmentPrev, nullptr, Segment);
            SegmentPrev = Prev;
        }
    }
    LastItem = UnusedItems;
    CreateNewFreeSpace(CacheMemory + BytesToAllocate, CacheMemory + BytesToAllocate, Prev, nullptr, Segment);

    for (INT i = 0; i < HASH_COUNT; i++)
        HashItems[i] = nullptr;
    Initialized = 1;
    CheckState();
}

void FMemCache::Exit(UBOOL FreeMemory)
{
    if (!Initialized)
        return;
    CheckState();
    appFree(ItemMemory);
    ItemMemory = nullptr;
    if (FreeMemory)
    {
        appFree(CacheMemory);
        CacheMemory = nullptr;
    }
    Initialized = 0;
}

// 0x001834d1. space next to a free item of the same segment joins it instead of taking a new item.
void FMemCache::CreateNewFreeSpace(BYTE* Start, BYTE* End, FCacheItem* Prev, FCacheItem* Next, INT Segment)
{
    if (Prev && Prev->Id == 0 && Prev->Segment == Segment)
        return;
    if (Next && Next->Id == 0 && Next->Segment == Segment)
    {
        Next->Data = Start;
        return;
    }
    FCacheItem* Item = UnusedItems;
    UnusedItems = Item->LinearNext;
    Item->Data = Start;
    Item->Segment = static_cast<BYTE>(Segment);
    Item->Time = 0;
    Item->Id = 0;
    Item->Cost = 0;
    Item->LinearNext = Next;
    Item->LinearPrev = Prev;
    Item->HashNext = nullptr;
    if (Prev)
        Prev->LinearNext = Item;
    else
        FirstItem = Item;
    if (Next)
        Next->LinearPrev = Item;
}

// 0x00183463. the xbox build compiles the checks out and only the walks over the lists remain.
void FMemCache::CheckState()
{
}

void FMemCache::Tick()
{
    MruId = 0;
    MruItem = nullptr;
    Unknown100FC[2] = 0;
    Unknown100FC[1] = 0;
    Unknown100FC[0] = 0;
    Unknown10028[51] = 0;
    Unknown10028[50] = 0;
    for (FCacheItem* Item = FirstItem; Item != LastItem; Item = Item->LinearNext)
    {
        if (Item->Id && Item->Time < Time)
            Item->Cost -= Item->Cost >> 5;
    }
    Time++;
}

void FMemCache::Unhash(QWORD Id)
{
    for (FCacheItem** HashPtr = &HashItems[GHash(static_cast<DWORD>(Id))]; *HashPtr; HashPtr = &(*HashPtr)->HashNext)
    {
        if ((*HashPtr)->Id == Id)
        {
            *HashPtr = (*HashPtr)->HashNext;
            return;
        }
    }
    GError->Logf(TEXT("Unhashed item"));
}

FMemCache::FCacheItem* FMemCache::MergeWithNext(FCacheItem* Item)
{
    FCacheItem* Next = Item->LinearNext;
    Item->LinearNext = Next->LinearNext;
    Item->LinearNext->LinearPrev = Item;
    Next->LinearNext = UnusedItems;
    UnusedItems = Next;
    return Item;
}

FMemCache::FCacheItem* FMemCache::FlushItem(FCacheItem* Item, UBOOL IgnoreLocked)
{
    if (Item->Cost < COST_INFINITE)
    {
        FCacheItem* Prev = Item->LinearPrev;
        Item->Id = 0;
        Item->Cost = 0;
        if (Prev && !Prev->Id && Item->Segment == Prev->Segment)
            Item = MergeWithNext(Prev);
        FCacheItem* Next = Item->LinearNext;
        if (Next && !Next->Id && Item->Segment == Next->Segment)
            Item = MergeWithNext(Item);
    }
    else if (!IgnoreLocked)
    {
        GError->Logf(TEXT("Flushed locked cache object %08X.%08X"), static_cast<DWORD>(Item->Id >> 32), static_cast<DWORD>(Item->Id));
    }
    return Item->LinearNext;
}

void FMemCache::Flush(QWORD Id, DWORD Mask, UBOOL IgnoreLocked)
{
    MruId = 0;
    MruItem = nullptr;
    if (!Initialized)
        return;
    if (!Id)
        Mask = 0;
    if (Mask == ~0u)
    {
        for (FCacheItem** HashPtr = &HashItems[GHash(static_cast<DWORD>(Id))]; *HashPtr; HashPtr = &(*HashPtr)->HashNext)
        {
            if ((*HashPtr)->Id == Id)
            {
                FCacheItem* Item = *HashPtr;
                *HashPtr = Item->HashNext;
                FlushItem(Item, IgnoreLocked);
                return;
            }
        }
    }
    else
    {
        // the mask only covers the low 32 bits of the ids
        for (FCacheItem* Item = FirstItem; Item; )
        {
            if (Item->Id && (static_cast<DWORD>(Item->Id) & Mask) == (static_cast<DWORD>(Id) & Mask))
            {
                if (Item->Cost < COST_INFINITE)
                    Unhash(Item->Id);
                Item = FlushItem(Item, IgnoreLocked);
            }
            else
            {
                Item = Item->LinearNext;
            }
        }
        // the xbox then walks the list again with its checks compiled out
    }
}

UBOOL FMemCache::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
    if (!ParseCommand(&Cmd, TEXT("DUMPCACHE")))
        return 0;
    for (FCacheItem* Item = FirstItem; Item != LastItem; Item = Item->LinearNext)
    {
        const TCHAR* State;
        if (Item->Cost >= COST_INFINITE)
            State = TEXT("Locked");
        else if (!Item->Id)
            State = TEXT("Empty");
        else
            State = Time - Item->Time < 1 ? TEXT("Fresh") : TEXT("Stale");
        Ar.Logf(TEXT("%02X [%i]: %s"), static_cast<INT>(static_cast<signed char>(Item->Id)),
            static_cast<INT>(Item->LinearNext->Data - Item->Data), State);
    }
    return 1;
}

static BYTE* CacheAlign(BYTE* Ptr, INT Alignment)
{
    return reinterpret_cast<BYTE*>((reinterpret_cast<PTRINT>(Ptr) + Alignment - 1) & ~static_cast<PTRINT>(Alignment - 1));
}

// port: every 30 s, how the engine's cache (GCache, the only one) is used: a create walks every item, and box checks
// and actor lighting keep their data here
namespace
{
    INT GPortCacheGets = 0, GPortCacheHits = 0, GPortCacheCreates = 0, GPortCacheWalked = 0;
    SQWORD GPortCacheBytes = 0;
    DOUBLE GPortCacheNext = 0.0;

    void PortCacheReport(INT Items)
    {
        if ((GPortCacheGets & 255) != 0)
            return;
        const DOUBLE Now = appSeconds();
        if (Now < GPortCacheNext)
            return;
        if (GPortCacheNext != 0.0)
            GLog->Logf(TEXT("memory cache in 30 s: %d gets (%d hits), %d creates of %d KB walking %d items in all; %d items now"),
                GPortCacheGets, GPortCacheHits, GPortCacheCreates, static_cast<INT>(GPortCacheBytes / 1024), GPortCacheWalked, Items);
        GPortCacheNext = Now + 30.0;
        GPortCacheGets = GPortCacheHits = GPortCacheCreates = GPortCacheWalked = 0;
        GPortCacheBytes = 0;
    }
}

BYTE* FMemCache::Get(QWORD Id, FCacheItem*& Item, INT Alignment)
{
    // the engine's GCache is the only cache
    GPortCacheGets++;
    if (GPortProfileOn && (GPortCacheGets & 255) == 0)
    {
        INT Items = 0;
        for (FCacheItem* It = FirstItem; It && It != LastItem; It = It->LinearNext)
            Items++;
        PortCacheReport(Items);
    }
    if (Id == MruId)
    {
        GPortCacheHits++;
        Item = MruItem;
        MruItem->Cost += COST_INFINITE;
        return CacheAlign(MruItem->Data, Alignment);
    }
    for (FCacheItem* HashItem = HashItems[GHash(static_cast<DWORD>(Id))]; HashItem; HashItem = HashItem->HashNext)
    {
        if (HashItem->Id == Id)
        {
            MruId = Id;
            MruItem = HashItem;
            Item = HashItem;
            GPortCacheHits++;
            HashItem->Time = static_cast<_WORD>(Time);
            HashItem->Cost += COST_INFINITE;
            return CacheAlign(HashItem->Data, Alignment);
        }
    }
    return nullptr;
}

BYTE* FMemCache::Create(QWORD Id, FCacheItem*& Item, INT CreateSize, INT Alignment, INT SafetyPad)
{
    // the cheapest run of items in one segment with room for the new one: Last moves forward, First follows
    // while the run still fits
    FCacheItem* Best = nullptr;
    FCacheItem* BestLast = nullptr;
    SQWORD BestCost = COST_INFINITE;
    SQWORD Cost = 0;
    FCacheItem* First = FirstItem;
    GPortCacheCreates++;
    GPortCacheBytes += CreateSize;
    for (FCacheItem* Last = FirstItem; Last != LastItem; Last = Last->LinearNext)
    {
        GPortCacheWalked++;
        Cost += Last->Cost;
        for (; First; First = First->LinearNext)
        {
            if (static_cast<INT>(Last->LinearNext->Data - CacheAlign(First->Data, Alignment)) < CreateSize + SafetyPad)
                break;
            if (Cost < BestCost && First->Segment == Last->Segment)
            {
                BestCost = Cost;
                Best = First;
                BestLast = Last;
            }
            Cost -= First->Cost;
        }
    }
    if (!Best)
    {
        INT NumLocked = 0;
        INT BytesLocked = 0;
        INT BytesTotal = 0;
        for (FCacheItem* It = FirstItem; It != LastItem; It = It->LinearNext)
        {
            const INT Size = static_cast<INT>(It->LinearNext->Data - It->Data);
            BytesTotal += Size;
            if (It->Cost >= COST_INFINITE)
            {
                NumLocked++;
                BytesLocked += Size;
            }
        }
        Exec(TEXT("DUMPCACHE"), *GLog);
        GError->Logf(TEXT("Create %08x.%08X failed: Size=%i Pad=%i Align=%i NumLocked=%i BytesLocked=%i/%i"),
            static_cast<DWORD>(Id >> 32), static_cast<DWORD>(Id), CreateSize, SafetyPad, Alignment, NumLocked, BytesLocked, BytesTotal);
    }

    // join the run into Best
    for (; BestLast != Best; BestLast = MergeWithNext(BestLast->LinearPrev))
    {
        if (BestLast->Id)
            Unhash(BestLast->Id);
    }
    if (Best->Id)
        Unhash(Best->Id);

    BYTE* Result = CacheAlign(Best->Data, Alignment);
    Best->Id = Id;
    Best->Time = static_cast<_WORD>(Time);
    Best->Cost = CreateSize + COST_INFINITE;
    FCacheItem** Hash = &HashItems[GHash(static_cast<DWORD>(Id))];
    Best->HashNext = *Hash;
    *Hash = Best;
    if (UnusedItems)
    {
        // free what is left after the new data
        BYTE* End = Best->LinearNext->Data;
        if (Result + CreateSize < End)
            CreateNewFreeSpace(Result + CreateSize, End, Best, Best->LinearNext, Best->Segment);
        if (UnusedItems && Result - Best->Data > 0xff)
        {
            GError->Logf(TEXT("Bizarre cache alignment"));
            CreateNewFreeSpace(Best->Data, Result, Best->LinearPrev, Best, Best->Segment);
            Best->Data = Result;
        }
    }
    Item = Best;
    MruId = Id;
    MruItem = Best;
    return Result;
}
