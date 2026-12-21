#include <cfloat>
#include <cmath>
#include <cstring>

#include "Core.h"
#include "Karma.h"

// ---------------------------------------------------------------------------------------------- contact culling

namespace
{
    // a contact culling keeps, in a ring around the hull (names invented)
    struct McdHullNode
    {
        McdContact*  Contact;
        // twice the area of the triangle this contact makes with its neighbours
        FLOAT        Area;
        McdHullNode* Next;
        McdHullNode* Prev;
    };

    struct McdHullPool
    {
        McdHullNode* Nodes;
        McdHullNode* Head;
        McdHullNode* Free;
        INT          Count;
    };

    // 0x001b1860
    void McdHullPoolInit(McdHullPool* Pool, INT Count)
    {
        for (INT i = 0; i < Count - 1; i++)
            Pool->Nodes[i].Next = &Pool->Nodes[i + 1];
        Pool->Nodes[Count - 1].Next = nullptr;
        Pool->Head = nullptr;
        Pool->Free = Pool->Nodes;
        Pool->Count = 0;
    }

    // 0x001b18b0. null when the pool is used up.
    McdHullNode* McdHullPoolGet(McdHullPool* Pool, McdContact* Contact)
    {
        McdHullNode* Node = Pool->Free;
        if (Node)
        {
            Pool->Free = Node->Next;
            Node->Contact = Contact;
            Pool->Count++;
        }
        return Node;
    }

    // 0x001b18d0. takes the node out of the ring and makes the next one the head.
    void McdHullPoolPut(McdHullPool* Pool, McdHullNode* Node)
    {
        Pool->Head = Node->Next;
        Node->Next->Prev = Node->Prev;
        Node->Prev->Next = Node->Next;
        Node->Next = Pool->Free;
        Pool->Free = Node;
        Pool->Count--;
    }

    void McdHullInsertAfter(McdHullNode* At, McdHullNode* Node)
    {
        Node->Next = At->Next;
        Node->Prev = At;
        At->Next->Prev = Node;
        At->Next = Node;
    }

    // 0x001b1770. close together with nearly the same normal.
    UBOOL McdContactsClose(const McdContact* A, const McdContact* B, FLOAT Scale)
    {
        const DOUBLE DX = static_cast<DOUBLE>(A->Position[0]) - B->Position[0];
        const DOUBLE DY = static_cast<DOUBLE>(A->Position[1]) - B->Position[1];
        const DOUBLE DZ = static_cast<DOUBLE>(A->Position[2]) - B->Position[2];
        return DX * DX + DY * DY + DZ * DZ < static_cast<DOUBLE>(Scale) * Scale * 0.0001f
            && static_cast<DOUBLE>(A->Normal[2]) * B->Normal[2] + static_cast<DOUBLE>(A->Normal[1]) * B->Normal[1]
                    + static_cast<DOUBLE>(A->Normal[0]) * B->Normal[0] > 0.9999f;
    }

    // 0x001b1800. twice the signed area of the triangle the three contacts make, seen along Normal.
    // pc (engine 0x105b24e0): in double precision; for contacts on one line only the rounding decides the sign. the x
    // term is added last, or with ZLast the z term
    DOUBLE McdContactArea(const McdContact* A, const McdContact* B, const McdContact* C, const FLOAT* Normal, UBOOL ZLast = 0)
    {
        const FLOAT* P = A->Position;
        const FLOAT* Q = B->Position;
        const FLOAT* R = C->Position;
        const DOUBLE QX = static_cast<DOUBLE>(Q[0]) - P[0];
        const DOUBLE QY = static_cast<DOUBLE>(Q[1]) - P[1];
        const DOUBLE QZ = static_cast<DOUBLE>(Q[2]) - P[2];
        const DOUBLE X = (static_cast<DOUBLE>(R[0]) - P[0]) * (QZ * Normal[1] - QY * Normal[2]);
        const DOUBLE Y = (static_cast<DOUBLE>(R[1]) - P[1]) * (QX * Normal[2] - QZ * Normal[0]);
        const DOUBLE Z = (static_cast<DOUBLE>(R[2]) - P[2]) * (QY * Normal[0] - QX * Normal[1]);
        return ZLast ? Y + X + Z : Y + Z + X;
    }

    // 0x001b1900. grows the hull to take in Contact, dropping the points that end up inside.
    void McdHullAdd(McdHullPool* Pool, McdContact* Contact, const FLOAT* Normal)
    {
        McdHullNode* Head = Pool->Head;
        McdHullNode* Node = Head->Next;
        McdHullNode* Next = Node->Next;
        McdHullNode* Start = nullptr;
        McdHullNode* End = nullptr;
        UBOOL WasOutside = McdContactArea(Head->Contact, Contact, Node->Contact, Normal) < 0.f;
        for (;;)
        {
            const UBOOL Outside = McdContactArea(Node->Contact, Contact, Next->Contact, Normal) < 0.f;
            if (Outside != WasOutside)
            {
                if (Outside)
                    End = Node;
                else
                    Start = Node;
            }
            WasOutside = Outside;
            McdHullNode* Done = Node;
            Node = Next;
            Next = Next->Next;
            if (Done == Head)
                break;
        }
        if (!Start)
            return;
        while (Start->Next != End)
            McdHullPoolPut(Pool, Start->Next);
        McdHullNode* New = McdHullPoolGet(Pool, Contact);
        McdHullInsertAfter(Start, New);
        New->Area = static_cast<FLOAT>(McdContactArea(Start->Contact, Contact, End->Contact, Normal));
        Start->Area = static_cast<FLOAT>(McdContactArea(Start->Prev->Contact, Start->Contact, Contact, Normal, 1));
        End->Area = static_cast<FLOAT>(McdContactArea(Contact, End->Contact, End->Next->Contact, Normal));
    }
}

// 0x001b1b60. name invented. keeps at most MaxContacts of the contacts, starting from the deepest and then the ones
// spanning the most area across Normal. FacesFirst puts face contacts at the front of Out. Contacts is reordered.
INT McdContactSimplify(const FLOAT* Normal, McdContact* Contacts, INT Count, McdContact* Out, INT MaxContacts,
    UBOOL FacesFirst, FLOAT Scale)
{
    const FLOAT Threshold = static_cast<FLOAT>(static_cast<DOUBLE>(Scale) * Scale * 0.0001f);
    if (!Count || !MaxContacts)
        return 0;
    McdContact* Deepest = nullptr;
    FLOAT MinSeparation = FLT_MAX;
    for (INT i = 0; i < Count; i++)
    {
        if (Contacts[i].Separation < MinSeparation)
        {
            Deepest = &Contacts[i];
            MinSeparation = Contacts[i].Separation;
        }
    }
    if (!Deepest)
        return 0;
    if (Deepest != Contacts)
        Exchange(*Contacts, *Deepest);
    if (Count == 1)
    {
        *Out = *Contacts;
        return 1;
    }

    // the xbox allocates the nodes on the stack
    TArray<McdHullNode> Nodes;
    Nodes.Add(MaxContacts + 1);
    McdHullPool Pool;
    Pool.Nodes = &Nodes[0];
    McdHullPoolInit(&Pool, MaxContacts + 1);
    McdHullNode* First = McdHullPoolGet(&Pool, Contacts);
    Pool.Head = First;
    First->Prev = First;
    First->Next = First;
    INT i = 1;
    if (MaxContacts != 1)
    {
        while (i < Count && McdContactsClose(&Contacts[i], First->Contact, Scale))
            i++;
        if (i != Count)
        {
            McdHullNode* Second = McdHullPoolGet(&Pool, &Contacts[i]);
            McdHullInsertAfter(First, Second);
            i++;
            if (i != Count && MaxContacts != 2)
            {
                // the first contact off the line through the first two makes a triangle, wound the same way as the
                // rest of the hull
                // pc (engine 0x105b2760): the two contacts' edge crossed with Normal is rounded to floats for this loop
                const FLOAT* P = First->Contact->Position;
                const FLOAT* Q = Second->Contact->Position;
                const DOUBLE QX = static_cast<DOUBLE>(Q[0]) - P[0];
                const DOUBLE QY = static_cast<DOUBLE>(Q[1]) - P[1];
                const DOUBLE QZ = static_cast<DOUBLE>(Q[2]) - P[2];
                const FLOAT Cross[3] = { static_cast<FLOAT>(QZ * Normal[1] - QY * Normal[2]),
                    static_cast<FLOAT>(QX * Normal[2] - QZ * Normal[0]), static_cast<FLOAT>(QY * Normal[0] - QX * Normal[1]) };
                for (; i < Count; i++)
                {
                    const FLOAT* R = Contacts[i].Position;
                    const DOUBLE Area = (static_cast<DOUBLE>(R[1]) - P[1]) * Cross[1] + (static_cast<DOUBLE>(R[0]) - P[0]) * Cross[0]
                        + (static_cast<DOUBLE>(R[2]) - P[2]) * Cross[2];
                    McdHullNode* Third;
                    if (Area > Threshold)
                    {
                        Third = McdHullPoolGet(&Pool, &Contacts[i]);
                        McdHullInsertAfter(Second, Third);
                        Third->Area = Second->Area = First->Area = static_cast<FLOAT>(Area);
                    }
                    else if (Area < -Threshold)
                    {
                        Third = McdHullPoolGet(&Pool, &Contacts[i]);
                        McdHullInsertAfter(First, Third);
                        Third->Area = Second->Area = First->Area = static_cast<FLOAT>(-Area);
                    }
                    else
                        continue;
                    i++;
                    break;
                }
                for (; i < Count; i++)
                {
                    McdHullAdd(&Pool, &Contacts[i], Normal);
                    if (Pool.Count <= MaxContacts)
                        continue;
                    // drops the point adding the least area, never the deepest
                    McdHullNode* Head = Pool.Head;
                    McdHullNode* Smallest = Head->Contact == Contacts ? Head->Next : Head;
                    FLOAT MinArea = Head->Area;
                    McdHullNode* Node = Head;
                    do
                    {
                        if (Node->Area < MinArea && Node->Contact != Contacts)
                        {
                            MinArea = Node->Area;
                            Smallest = Node;
                        }
                        Node = Node->Next;
                    } while (Node != Head);
                    McdHullNode* Next = Smallest->Next;
                    McdHullNode* Prev = Smallest->Prev;
                    Prev->Area = static_cast<FLOAT>(McdContactArea(Prev->Prev->Contact, Prev->Contact, Next->Contact, Normal));
                    Next->Area = static_cast<FLOAT>(McdContactArea(Prev->Contact, Next->Contact, Next->Next->Contact, Normal));
                    McdHullPoolPut(&Pool, Smallest);
                }
            }
        }
    }

    INT Written = 0;
    if (FacesFirst && Pool.Count > 0)
    {
        McdHullNode* Node = Pool.Head;
        for (INT n = Pool.Count; n; n--)
        {
            const _WORD Dims = Node->Contact->Dims;
            McdHullNode* Next = Node->Next;
            if ((Dims & 0xff) == 2 || (Dims & 0xff00) == 0x200)
            {
                Out[Written++] = *Node->Contact;
                McdHullPoolPut(&Pool, Node);
            }
            Node = Next;
        }
    }
    if (Pool.Count < 1)
        return Written;
    McdHullNode* Node = Pool.Head;
    for (INT n = 0; n < Pool.Count; n++, Node = Node->Next)
        Out[Written + n] = *Node->Contact;
    return Written + Pool.Count;
}

// ---------------------------------------------------------------------------------------------- batch

// 0x00189010. the next batch starts from the first pair.
void MstBridgeBuffersReset(MstBridgeBuffers* Buffers)
{
    Buffers->State = 0;
}

namespace
{
    // 0x00188950
    void McdBatchSetSide(McdBatchSide* Side, _WORD Type, McdGeometryInstance* Instance, FLOAT Padding)
    {
        Side->Type = Type;
        Side->Padding = Padding;
        Side->Min = Instance->Min;
        Side->Max = Instance->Max;
        Side->Geometry = Instance->Geometry;
        Side->TM = Instance->TM;
    }

    McdBatchItem*& McdBatchBucket(MstBridgeBuffers* Buffers, INT Type1, INT Type2)
    {
        return Buffers->Buckets[Buffers->TypeCount * Type1 + Type2];
    }

    void McdBatchPush(MstBridgeBuffers* Buffers, McdBatchItem* Item)
    {
        McdBatchItem*& Bucket = McdBatchBucket(Buffers, Item->Side[0].Type, Item->Side[1].Type);
        Item->Next = Bucket;
        Bucket = Item;
    }

    // 0x00188980. adds an item for each part of the aggregate whose box touches Other's, and the parts of any
    // aggregate under it. a part gets its world transform the first time it is used. false when out of items.
    UBOOL McdBatchAddAggregate(MstBridgeBuffers* Buffers, DWORD Flags, McdGeometryInstance* Instance, McdGeometryInstance* Other,
        FLOAT Padding, FLOAT OtherPadding)
    {
        McdAggregate* Aggregate = reinterpret_cast<McdAggregate*>(Instance->Geometry);
        McdGeometryInstance* Child = Instance->Child;
        FLOAT OtherMin[3];
        FLOAT OtherMax[3];
        McdGeometryInstanceGetAABB(Other, OtherMin, OtherMax);
        const INT OtherType = Other->Geometry->TypeId & 0xff;
        for (INT i = 0; i < Aggregate->ElementCount; i++, Child = Child->Next)
        {
            McdAggregateElement* Element = &Aggregate->Elements[i];
            if (!Element->Geometry)
                continue;
            FLOAT Min[3];
            FLOAT Max[3];
            McdGeometryInstanceGetAABB(Child, Min, Max);
            if (!(Min[0] <= OtherMax[0] && Min[1] <= OtherMax[1] && Min[2] <= OtherMax[2] && OtherMin[0] <= Max[0]
                && OtherMin[1] <= Max[1] && OtherMin[2] <= Max[2]))
                continue;
            if (!Child->TM)
            {
                Child->TM = &Buffers->TMs[Buffers->TMCount * 16];
                Buffers->TMSlots[Buffers->TMCount++] = &Child->TM;
                MeMatrix4MultiplyMatrix(Child->TM, Element->TM, Instance->TM);
            }
            const INT Type = Element->Geometry->TypeId & 0xff;
            if (Type == 8)
            {
                if (!McdBatchAddAggregate(Buffers, Flags, Child, Other, Padding, OtherPadding))
                    return 0;
            }
            else if (OtherType == 8)
            {
                if (!McdBatchAddAggregate(Buffers, Flags | 5, Other, Child, OtherPadding, Padding))
                    return 0;
            }
            else
            {
                if (Buffers->ItemCount >= Buffers->MaxItems)
                    return 0;
                McdBatchItem* Item = &Buffers->Items[Buffers->ItemCount];
                if (!McdFrameworkGetInteraction(Buffers->Framework, Type, OtherType)->Swapped)
                {
                    McdBatchSetSide(&Item->Side[0], static_cast<_WORD>(Type), Child, Padding);
                    McdBatchSetSide(&Item->Side[1], static_cast<_WORD>(OtherType), Other, OtherPadding);
                    Item->Instance1 = Child;
                    Item->Instance2 = Other;
                    Item->Flags = Flags | 2;
                }
                else
                {
                    McdBatchSetSide(&Item->Side[0], static_cast<_WORD>(OtherType), Other, OtherPadding);
                    McdBatchSetSide(&Item->Side[1], static_cast<_WORD>(Type), Child, Padding);
                    Item->Instance1 = Other;
                    Item->Instance2 = Child;
                    Item->Flags = (Flags | (((Flags & 4) | 8) >> 1)) ^ 1;
                }
                McdBatchPush(Buffers, Item);
                Buffers->ItemCount++;
            }
        }
        return 1;
    }

    // 0x0007dfab. lists the container's pairs from the cursor on as items under their types. false when out of
    // room; the pair that did not fit is taken back so the next round starts with it.
    UBOOL McdBatchBuild(MstBridgeBuffers* Buffers, McdModelPairContainer* Pairs)
    {
        Buffers->ItemCount = 0;
        Buffers->TMCount = 0;
        Buffers->NextContactBuffer = 1;
        Buffers->PairCount = 0;
        for (INT i = 0; i < Buffers->TypeCount * Buffers->TypeCount; i++)
            Buffers->Buckets[i] = nullptr;
        for (INT i = 0; i < 17; i++)
            Buffers->ContactBuffers[i].Used = 0;
        for (; Buffers->Cursor < Pairs->StayingEnd; Buffers->Cursor++, Buffers->PairCount++)
        {
            if (Buffers->PairCount >= Buffers->MaxPairs)
                return 0;
            McdBatchPair* Entry = &Buffers->Pairs[Buffers->PairCount];
            McdModelPair* Pair = Pairs->Array[Buffers->Cursor];
            Entry->Pair = Pair;
            McdModel* Model1 = Pair->Model1;
            McdModel* Model2 = Pair->Model2;
            if (!Model1 || !Model2)
            {
                GWarn->Log(TEXT("NULL Model Detected"));
                continue;
            }
            McdGeometryInstance* Instance1 = &Model1->Instance;
            McdGeometryInstance* Instance2 = &Model2->Instance;
            const INT Type1 = Instance1->Geometry->TypeId & 0xff;
            const INT Type2 = Instance2->Geometry->TypeId & 0xff;
            if (Type1 != 8)
            {
                if (Buffers->ItemCount >= Buffers->MaxItems)
                    return 0;
                McdBatchItem* Item = &Buffers->Items[Buffers->ItemCount++];
                McdBatchSetSide(&Item->Side[0], static_cast<_WORD>(Type1), Instance1, McdModelGetPadding(Model1));
                McdBatchSetSide(&Item->Side[1], static_cast<_WORD>(Type2), Instance2, McdModelGetPadding(Model2));
                Item->Instance1 = Instance1;
                Item->Instance2 = Instance2;
                Item->Owner = Entry;
                Item->BufferIndex = 0;
                Item->Flags = 0;
                McdBatchPush(Buffers, Item);
                Entry->Items = Item;
                Entry->ItemCount = 1;
                Entry->DoneCount = 0;
                Entry->State = 1;
                continue;
            }
            const INT Cursor = Buffers->Cursor;
            const INT FirstItem = Buffers->ItemCount;
            const INT FirstTM = Buffers->TMCount;
            Entry->Items = &Buffers->Items[Buffers->ItemCount];
            if (!McdBatchAddAggregate(Buffers, 0, Instance1, Instance2, McdModelGetPadding(Model1), McdModelGetPadding(Model2))
                || (Buffers->ItemCount > FirstItem + 1 && Buffers->NextContactBuffer >= Buffers->ContactBufferCount))
            {
                for (INT i = Buffers->ItemCount - 1; i >= FirstItem; i--)
                {
                    McdBatchItem* Item = &Buffers->Items[i];
                    McdBatchBucket(Buffers, Item->Side[0].Type, Item->Side[1].Type) = Item->Next;
                }
                Buffers->ItemCount = FirstItem;
                for (INT i = FirstTM; i < Buffers->TMCount; i++)
                    *Buffers->TMSlots[i] = nullptr;
                Buffers->TMCount = FirstTM;
                Buffers->Cursor = Cursor;
                return 0;
            }
            const INT Count = Buffers->ItemCount - FirstItem;
            Entry->ItemCount = Count;
            Entry->DoneCount = 0;
            Entry->State = (Count == 0 ? 2 : 1) | 0x10;
            // several items get a contact buffer of their own so they can be culled together
            const INT BufferIndex = Count > 1 ? Buffers->NextContactBuffer++ : 0;
            for (INT i = 0; i < Count; i++)
            {
                Entry->Items[i].Owner = Entry;
                Entry->Items[i].BufferIndex = BufferIndex;
            }
        }
        return 1;
    }

    // 0x00082889. runs the interaction's test on every item listed under the two types. false when the shared
    // contact buffer is full.
    UBOOL McdBatchTestBucket(MstBridgeBuffers* Buffers, INT Type1, INT Type2)
    {
        McdFramework* Framework = Buffers->Framework;
        McdBatchItem*& Bucket = McdBatchBucket(Buffers, Type1, Type2);
        INT (*Intersect)(McdModelPair*, McdIntersectResult*) = McdFrameworkGetInteraction(Framework, Type1, Type2)->Intersect;
        if (!Intersect && !McdFrameworkGetInteractionWarned(Framework, Type1, Type2))
        {
            MeWarning(1, "No test registered between %s and %s", McdFrameworkGetTypeName(Framework, Type1),
                McdFrameworkGetTypeName(Framework, Type2));
            McdFrameworkSetInteractionWarned(Framework, Type1, Type2, 1);
        }
        for (McdBatchItem* Item; (Item = Bucket) != nullptr; Bucket = Item->Next)
        {
            MstBridgeBuffer* Buffer = &Buffers->ContactBuffers[Item->BufferIndex];
            McdBatchPair* Owner = Item->Owner;
            if (!Item->BufferIndex && Buffer->Max < Buffer->Used)
                return 0;
            // the test sees each side as a model of its own
            McdModel Model1 = {};
            Model1.Framework = Framework;
            Model1.Instance.Geometry = Item->Side[0].Geometry;
            Model1.Instance.TM = Item->Side[0].TM;
            Model1.Padding = Item->Side[0].Padding;
            Model1.UserData = Owner->Pair->Model1->UserData;
            McdModel Model2 = {};
            Model2.Framework = Framework;
            Model2.Instance.Geometry = Item->Side[1].Geometry;
            Model2.Instance.TM = Item->Side[1].TM;
            Model2.Padding = Item->Side[1].Padding;
            Model2.UserData = Owner->Pair->Model2->UserData;
            McdModelPair Pair = {};
            Pair.Model1 = &Model1;
            Pair.Model2 = &Model2;
            Pair.Request = Owner->Pair->Request;
            Pair.Unknown10 = Owner->Pair->Unknown10;
            Pair.Cache = (Owner->State & 0x10) ? nullptr : Owner->Pair->Cache;
            McdIntersectResult Result = {};
            Result.Pair = &Pair;
            Result.Contacts = &Buffer->Contacts[Buffer->Used];
            Result.ContactMaxCount = Buffer->Max - Buffer->Used;
            if (Intersect && Buffer->Max > Buffer->Used)
                Intersect(&Pair, &Result);
            else
            {
                Result.Touch = 0;
                Result.ContactCount = 0;
            }
            Owner->Pair->Cache = Pair.Cache;
            Item->Contacts = &Buffer->Contacts[Buffer->Used];
            Item->ContactCount = 0;
            Item->Touch = Result.Touch;
            if (++Owner->DoneCount == Owner->ItemCount)
                Owner->State = (Owner->State & 0x10) | 2;
            if (Item->Touch)
            {
                Item->ContactCount = Result.ContactCount;
                Buffer->Used += Result.ContactCount;
                Item->Normal[0] = Result.Normal[0];
                Item->Normal[1] = Result.Normal[1];
                Item->Normal[2] = Result.Normal[2];
            }
        }
        return 1;
    }

    // 0x00082a82
    UBOOL McdBatchTestAll(MstBridgeBuffers* Buffers)
    {
        Buffers->ContactBuffers[0].Used = 0;
        for (INT i = 0; i < Buffers->TypeCount; i++)
            for (INT j = 0; j < Buffers->TypeCount; j++)
                if (McdBatchBucket(Buffers, i, j) && !McdBatchTestBucket(Buffers, i, j))
                    return 0;
        return 1;
    }

    // 0x00188c10. joins an aggregate pair's items into one result: contacts get the part instances and face the
    // pair's way, and the normals are averaged.
    void McdBatchCombine(MstBridgeBuffers* Buffers, McdIntersectResult* Result, McdBatchPair* Entry)
    {
        Result->Touch = 0;
        Result->ContactCount = 0;
        Result->Normal[0] = Result->Normal[1] = Result->Normal[2] = 0.f;
        McdContact* Contacts;
        INT Count;
        if (Entry->ItemCount == 1)
        {
            Contacts = Entry->Items->Contacts;
            Count = Entry->Items->ContactCount;
        }
        else
        {
            MstBridgeBuffer* Buffer = &Buffers->ContactBuffers[Entry->Items->BufferIndex];
            Contacts = Buffer->Contacts;
            Count = Buffer->Used;
        }
        for (McdBatchItem* Item = Entry->Items; Item < Entry->Items + Entry->ItemCount; Item++)
        {
            if (!Item->Touch)
                continue;
            Result->Touch = 1;
            for (INT i = 0; i < Item->ContactCount; i++)
            {
                McdContact* Contact = &Item->Contacts[i];
                if (Item->Flags & 1)
                {
                    Contact->Normal[0] *= -1.f;
                    Contact->Normal[1] *= -1.f;
                    Contact->Normal[2] *= -1.f;
                    if (Item->Flags & 2)
                        Contact->Element2 = Item->Instance1;
                    if (Item->Flags & 4)
                        Contact->Element1 = Item->Instance2;
                }
                else
                {
                    if (Item->Flags & 2)
                        Contact->Element1 = Item->Instance1;
                    if (Item->Flags & 4)
                        Contact->Element2 = Item->Instance2;
                }
            }
            Result->Normal[0] += Item->Normal[0];
            Result->Normal[1] += Item->Normal[1];
            Result->Normal[2] += Item->Normal[2];
        }
        if (Count <= 0)
            return;
        FLOAT* N = Result->Normal;
        DOUBLE LengthSquared = 0.;
        for (INT i = 0; i < 3; i++)
            LengthSquared += static_cast<DOUBLE>(N[i]) * N[i];
        if (LengthSquared > 0.)
        {
            const DOUBLE Scale = 1. / sqrt(LengthSquared);
            for (INT i = 0; i < 3; i++)
                N[i] = static_cast<FLOAT>(Scale * N[i]);
        }
        else
        {
            N[0] = 1.f;
            N[1] = 0.f;
            N[2] = 0.f;
        }
        Result->ContactCount = McdContactSimplify(N, Contacts, Count, Result->Contacts, Result->Pair->Request[0],
            Result->Pair->Request[1], Buffers->Framework->Scale);
    }

    // 0x00188e10. hands out a result for each tested pair, single pairs first. false when the results or contacts
    // run out; the cursors keep the place.
    UBOOL McdBatchReport(MstBridgeBuffers* Buffers, McdIntersectResult* Results, INT* ResultCount, INT MaxResults,
        McdContact* Contacts, INT* ContactCount, INT MaxContacts)
    {
        McdFramework* Framework = Buffers->Framework;
        for (; Buffers->ReportCursor < Buffers->PairCount; Buffers->ReportCursor++)
        {
            McdBatchPair* Entry = &Buffers->Pairs[Buffers->ReportCursor];
            if (Entry->State != 2)
                continue;
            McdModelPair* Pair = Entry->Pair;
            const INT* Request = Pair->Request;
            McdBatchItem* Item = Entry->Items;
            if (*ResultCount >= MaxResults || Request[0] + *ContactCount >= MaxContacts)
                return 0;
            McdIntersectResult* Result = &Results[(*ResultCount)++];
            Result->Pair = Pair;
            Result->Touch = 0;
            Result->ContactCount = 0;
            Result->Contacts = &Contacts[*ContactCount];
            if (Item->Touch)
            {
                Result->Touch = 1;
                Result->Normal[0] = Item->Normal[0];
                Result->Normal[1] = Item->Normal[1];
                Result->Normal[2] = Item->Normal[2];
                if (McdFrameworkGetInteraction(Framework, Item->Side[0].Type, Item->Side[1].Type)->Cull)
                    Result->ContactCount = McdContactSimplify(Result->Normal, Item->Contacts, Item->ContactCount,
                        Result->Contacts, Request[0], Request[1], Framework->Scale);
                else
                {
                    Result->ContactCount = Item->ContactCount;
                    memcpy(Result->Contacts, Item->Contacts, Item->ContactCount * sizeof(McdContact));
                }
                *ContactCount += Result->ContactCount;
            }
            Entry->State = 3;
        }
        for (; Buffers->AggregateReportCursor < Buffers->PairCount; Buffers->AggregateReportCursor++)
        {
            McdBatchPair* Entry = &Buffers->Pairs[Buffers->AggregateReportCursor];
            if (Entry->State != 0x12)
                continue;
            if (*ResultCount == MaxResults || Entry->Pair->Request[0] + *ContactCount >= MaxContacts)
                return 0;
            McdIntersectResult* Result = &Results[(*ResultCount)++];
            Result->Pair = Entry->Pair;
            Result->Touch = 0;
            Result->ContactCount = 0;
            Result->Contacts = &Contacts[*ContactCount];
            if (Entry->ItemCount)
            {
                McdBatchCombine(Buffers, Result, Entry);
                *ContactCount += Result->ContactCount;
            }
            Entry->State = 0x13;
        }
        return 1;
    }
}

// 0x00082ad2. name invented. collides the container's hello and staying pairs, as many as fit in one round. true
// once every pair has been reported; until then call again for the rest.
UBOOL McdBatchIntersect(MstBridgeBuffers* Buffers, McdModelPairContainer* Pairs, McdIntersectResult* Results, INT* ResultCount,
    INT MaxResults, McdContact* Contacts, INT* ContactCount, INT MaxContacts)
{
    *ResultCount = 0;
    *ContactCount = 0;
    if (!(Buffers->State & 4))
    {
        if (!(Buffers->State & 6))
        {
            if (!Buffers->State)
                Buffers->Cursor = Pairs->HelloFirst;
            if (McdBatchBuild(Buffers, Pairs))
                Buffers->State &= ~1;
            else
                Buffers->State |= 1;
        }
        if (McdBatchTestAll(Buffers))
            Buffers->State &= ~2;
        else
            Buffers->State |= 2;
        Buffers->ReportCursor = 0;
        Buffers->AggregateReportCursor = 0;
    }
    if (McdBatchReport(Buffers, Results, ResultCount, MaxResults, Contacts, ContactCount, MaxContacts))
        Buffers->State &= ~4;
    else
        Buffers->State |= 4;
    if (Buffers->State & 6)
        return 0;
    // the parts' transforms are made again next round
    for (INT i = 0; i < Buffers->TMCount; i++)
        *Buffers->TMSlots[i] = nullptr;
    Buffers->TMCount = 0;
    return Buffers->State == 0;
}
