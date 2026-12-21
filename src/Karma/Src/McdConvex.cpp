// convex collision: GJK finds the distance between two convex shapes, EPA the depth when they overlap, and the
// contacts come from clipping the two shapes' cross sections near the separating plane

#include <cfloat>
#include <cmath>
#include <cstdlib>

#include "Core.h"
#include "Karma.h"
#include "PCSort.h"

namespace
{
    // what a convex pair keeps between tests (0x3c bytes on the Xbox)
    struct McdConvexCache
    {
        // from B towards A
        FLOAT                Normal[3];
        // the middle of the gap between the surfaces
        FLOAT                Point[3];
        // added to every support difference; pushes A away from B when a test has to be retried
        FLOAT                Offset[3];
        // the rounding radius each shape adds to its core
        FLOAT                Radius1;
        FLOAT                Radius2;
        // the sum of the models' paddings
        FLOAT                Tolerance;
        FLOAT                Separation;
        McdGeometryInstance* Instance1;
        McdGeometryInstance* Instance2;
    };

    // a point of the difference shape: the support difference W = A - B + Offset, and B's support point
    struct McdGJKPoint
    {
        FLOAT W[3];
        FLOAT B[3];
    };

    // GJK's simplex in van den Bergen's layout: up to four points, the dot products between them and Johnson's
    // sub-determinants for every subset (0x1cc bytes on the Xbox)
    struct McdGJKSimplex
    {
        McdGJKPoint Points[4];
        // the slot contents replaced in the last two steps, to catch a support point coming back
        FLOAT       Recent[2][3];
        FLOAT       Dots[4][4];
        FLOAT       Det[16][4];
        FLOAT       Epsilon;
        // the slots in use
        INT         Bits;
        // the slot being filled
        INT         Last;
        INT         LastBit;
        // set while EPA works on the simplex
        UBOOL       Expanding;
    };

    // 0x004329b8. each subset of the simplex's slots, largest first, ending with 0.
    const INT McdGJKSubsets[16][16] = {
        { 0 },
        { 1, 0 },
        { 2, 0 },
        { 3, 1, 2, 0 },
        { 4, 0 },
        { 5, 1, 4, 0 },
        { 6, 2, 4, 0 },
        { 7, 3, 5, 6, 1, 2, 4, 0 },
        { 8, 0 },
        { 9, 1, 8, 0 },
        { 10, 2, 8, 0 },
        { 11, 3, 9, 10, 1, 2, 8, 0 },
        { 12, 4, 8, 0 },
        { 13, 5, 9, 12, 1, 4, 8, 0 },
        { 14, 6, 10, 12, 2, 4, 8, 0 },
        { 15, 7, 11, 13, 14, 3, 5, 6, 9, 10, 12, 1, 2, 4, 8, 0 },
    };

    // 0x004329f4. the four faces of a full simplex.
    const INT McdEPAFaces[4] = { 7, 11, 13, 14 };

    // pc (engine 0x105ce400 and the rest of the convex tests): dot products, lengths, scales and transformed points are
    // summed in the x87's double precision and rounded to a float only where they are stored. the xbox keeps to
    // single precision.
    DOUBLE McdDot(const FLOAT* A, const FLOAT* B)
    {
        return static_cast<DOUBLE>(A[0]) * B[0] + static_cast<DOUBLE>(A[1]) * B[1] + static_cast<DOUBLE>(A[2]) * B[2];
    }

    // the same sum taken from the third component, as most of the segment and triangle tests take it
    DOUBLE McdDotDown(const FLOAT* A, const FLOAT* B)
    {
        return static_cast<DOUBLE>(A[2]) * B[2] + static_cast<DOUBLE>(A[1]) * B[1] + static_cast<DOUBLE>(A[0]) * B[0];
    }

    // and with the second component last
    DOUBLE McdDotSecondLast(const FLOAT* A, const FLOAT* B)
    {
        return static_cast<DOUBLE>(A[0]) * B[0] + static_cast<DOUBLE>(A[2]) * B[2] + static_cast<DOUBLE>(A[1]) * B[1];
    }

    // MeVector3Normalize as the convex tests have it inlined
    DOUBLE McdNormalize(FLOAT* V)
    {
        const DOUBLE LengthSq = McdDot(V, V);
        if (LengthSq > 0.)
        {
            const DOUBLE Length = sqrt(LengthSq);
            const DOUBLE Scale = 1. / Length;
            for (INT i = 0; i < 3; i++)
                V[i] = static_cast<FLOAT>(V[i] * Scale);
            return Length;
        }
        V[0] = 1.f;
        V[1] = 0.f;
        V[2] = 0.f;
        return 0.;
    }

    // MeMatrix4TMTransform, likewise
    template<typename T>
    void McdTransform(FLOAT* Out, const FLOAT* TM, const T* V)
    {
        const DOUBLE P[3] = { V[0], V[1], V[2] };
        for (INT i = 0; i < 3; i++)
            Out[i] = static_cast<FLOAT>(TM[i] * P[0] + TM[4 + i] * P[1] + TM[8 + i] * P[2] + TM[12 + i]);
    }

    void McdCopy(FLOAT* Out, const FLOAT* In)
    {
        Out[0] = In[0];
        Out[1] = In[1];
        Out[2] = In[2];
    }

    // 0x001e4040. Out += Scale * V.
    void McdAddScaled(FLOAT* Out, DOUBLE Scale, const FLOAT* V)
    {
        for (INT i = 0; i < 3; i++)
            Out[i] = static_cast<FLOAT>(Scale * V[i] + Out[i]);
    }

    // A and Ref differ by under 1e-6, relative to Ref unless Ref is near zero (inlined)
    UBOOL McdNearlyEqual(FLOAT A, FLOAT Ref)
    {
        const DOUBLE D = fabsf(Ref) >= 1e-6f ? (static_cast<DOUBLE>(A) - Ref) / Ref : A;
        return fabs(D) < 1e-6f;
    }

    UBOOL McdNearlyEqual3(const FLOAT* A, const FLOAT* Ref)
    {
        return McdNearlyEqual(A[0], Ref[0]) && McdNearlyEqual(A[1], Ref[1]) && McdNearlyEqual(A[2], Ref[2]);
    }

    // ------------------------------------------------------------------------------------------ block pool

    // same-sized blocks carved from the caller's memory. a free block holds the index (in 4-byte words) of the next
    // free one, or -1 past the last one handed out (name invented)
    struct McdBlockPool
    {
        INT* Memory;
        INT  Stride;
        INT  Count;
        INT  Free;
        INT  Head;
    };

    // 0x001ff500
    void McdBlockPoolInit(McdBlockPool* Pool, void* Memory, INT Size, INT Count)
    {
        Pool->Stride = static_cast<DWORD>(Size) >> 2;
        Pool->Memory = static_cast<INT*>(Memory);
        Pool->Count = Count;
        Pool->Free = Count;
        Pool->Head = 0;
        Pool->Memory[0] = -1;
    }

    // 0x001ff530. also the node allocator of dictionaries on the pool.
    void* McdBlockPoolGet(McdBlockPool* Pool)
    {
        if (Pool->Free == 0)
            return nullptr;
        INT* Block = Pool->Memory + Pool->Head;
        if (--Pool->Free != 0)
        {
            if (*Block == -1)
            {
                Pool->Head += Pool->Stride;
                Pool->Memory[Pool->Head] = -1;
            }
            else
                Pool->Head = *Block;
        }
        return Block;
    }

    // 0x001ff570
    void McdBlockPoolPut(McdBlockPool* Pool, void* Block)
    {
        const INT Index = static_cast<INT>(static_cast<INT*>(Block) - Pool->Memory);
        Pool->Memory[Index] = Pool->Head;
        Pool->Head = Index;
        Pool->Free++;
    }

    MeDictNode* McdBlockPoolAllocNode(void* Context)
    {
        return static_cast<MeDictNode*>(McdBlockPoolGet(static_cast<McdBlockPool*>(Context)));
    }

    // 0x001ff590
    void McdBlockPoolFreeNode(MeDictNode* Node, void* Context)
    {
        McdBlockPoolPut(static_cast<McdBlockPool*>(Context), Node);
    }

    // 0x001ff5b0
    void McdBlockPoolSetDictAllocator(McdBlockPool* Pool, MeDict* Dict)
    {
        MeDictSetAllocator(Dict, McdBlockPoolAllocNode, McdBlockPoolFreeNode, Pool);
    }

    // ------------------------------------------------------------------------------------------ vertex set

    // a set of vertex indices that also queues them in the order they came; each node's Data links to the next
    // (name invented)
    struct McdVertexSet
    {
        MeDict       Dict;
        McdBlockPool Pool;
        MeDictNode*  Head;
        MeDictNode*  Tail;
    };

    INT McdVertexKey(const void* Key)
    {
        return static_cast<INT>(reinterpret_cast<PTRINT>(Key));
    }

    // 0x001e6970
    INT McdVertexSetCompare(const void* A, const void* B)
    {
        return McdVertexKey(A) - McdVertexKey(B);
    }

    // 0x001e6980
    void McdVertexSetInit(McdVertexSet* Set, void* Memory, INT MaxCount, INT (*Compare)(const void* A, const void* B))
    {
        McdBlockPoolInit(&Set->Pool, Memory, sizeof(MeDictNode), MaxCount);
        if (!Compare)
            Compare = McdVertexSetCompare;
        MeDictInit(&Set->Dict, MaxCount, Compare);
        McdBlockPoolSetDictAllocator(&Set->Pool, &Set->Dict);
        Set->Tail = nullptr;
        Set->Head = nullptr;
    }

    // 0x001e69d0. false when the vertex is in already or the pool is used up.
    UBOOL McdVertexSetAdd(McdVertexSet* Set, INT Vertex)
    {
        const void* Key = reinterpret_cast<const void*>(static_cast<PTRINT>(Vertex));
        if (MeDictLookup(&Set->Dict, Key))
            return 0;
        MeDictNode* Node = Set->Dict.AllocNode(Set->Dict.Context);
        if (!Node)
            return 0;
        if (!Set->Head)
            Set->Head = Node;
        if (Set->Tail)
            Set->Tail->Data = Node;
        Set->Tail = Node;
        MeDictNodeInit(Node, nullptr);
        MeDictInsert(&Set->Dict, Node, Key);
        return 1;
    }

    // 0x001e6a40. the oldest queued vertex, or 0 when the queue is empty.
    INT McdVertexSetPop(McdVertexSet* Set)
    {
        MeDictNode* Node = Set->Head;
        if (!Node)
            return 0;
        Set->Head = static_cast<MeDictNode*>(Node->Data);
        return McdVertexKey(Node->Key);
    }

    // ------------------------------------------------------------------------------------------ heap

    void*& McdHeapAt(McdHeap* Heap, INT Index)
    {
        return Heap->Data[Index - 1];
    }

    // 0x001d8410. shared with qh_intcompare.
    INT McdHeapDefaultLess(const void* A, const void* B)
    {
        return *static_cast<const INT*>(A) - *static_cast<const INT*>(B);
    }

}

// 0x001b3290
void McdHeapInit(McdHeap* Heap, void** Memory, INT Max, INT (*Less)(const void* A, const void* B))
{
    Heap->Max = Max;
    if (!Less)
        Less = McdHeapDefaultLess;
    Heap->Less = Less;
    Heap->Data = Memory;
    Heap->Count = 0;
}

// 0x001b32c0. false when the heap is full.
UBOOL McdHeapPush(McdHeap* Heap, void* Item)
{
    if (Heap->Count >= Heap->Max)
        return 0;
    INT i = ++Heap->Count;
    McdHeapAt(Heap, i) = Item;
    while (i >> 1 != 0 && Heap->Less(McdHeapAt(Heap, i), McdHeapAt(Heap, i >> 1)))
    {
        void* Swap = McdHeapAt(Heap, i);
        McdHeapAt(Heap, i) = McdHeapAt(Heap, i >> 1);
        McdHeapAt(Heap, i >> 1) = Swap;
        i >>= 1;
    }
    return 1;
}

// 0x001b3330. the top item, or null when the heap is empty.
void* McdHeapPop(McdHeap* Heap)
{
    if (Heap->Count < 1)
        return nullptr;
    void* Top = McdHeapAt(Heap, 1);
    McdHeapAt(Heap, 1) = McdHeapAt(Heap, Heap->Count);
    Heap->Count--;
    INT i = 1;
    for (INT Child = 2; Child <= Heap->Count; Child = i * 2)
    {
        INT Pick;
        if (!Heap->Less(McdHeapAt(Heap, i), McdHeapAt(Heap, Child)))
        {
            Pick = Child;
            if (Child + 1 <= Heap->Count && Heap->Less(McdHeapAt(Heap, Child + 1), McdHeapAt(Heap, Child)))
                Pick = Child + 1;
        }
        else
        {
            if (Child + 1 > Heap->Count || Heap->Less(McdHeapAt(Heap, i), McdHeapAt(Heap, Child + 1)))
                return Top;
            Pick = Child + 1;
        }
        void* Swap = McdHeapAt(Heap, Pick);
        McdHeapAt(Heap, Pick) = McdHeapAt(Heap, i);
        McdHeapAt(Heap, i) = Swap;
        i = Pick;
    }
    return Top;
}

namespace
{
    // ------------------------------------------------------------------------------------------ support points

    // 0x001b2570. the rounding radius around the shape's core: a sphere's or capsule's radius, a mesh's fatness.
    FLOAT McdConvexCoreRadius(McdGeometryInstance* Instance)
    {
        McdGeometry* Geometry = Instance->Geometry;
        const INT Type = Geometry->TypeId & 0xff;
        if (Type == 1 || Type == 5)
            return reinterpret_cast<McdSphere*>(Geometry)->Radius;
        if (Type != 7)
            return 0.f;
        return reinterpret_cast<McdConvexMesh*>(Geometry)->Fatness;
    }

    // 0x001b25a0. the box's corner furthest along Dir; a zero component takes the + side.
    void McdBoxSupportPoint(McdGeometryInstance* Instance, const FLOAT* Dir, FLOAT* Out)
    {
        const McdBox* Box = reinterpret_cast<McdBox*>(Instance->Geometry);
        const FLOAT* TM = Instance->TM;
        FLOAT S[3];
        for (INT i = 0; i < 3; i++)
            S[i] = (McdDot(TM + i * 4, Dir) >= 0. ? 1.f : -1.f) * Box->Radii[i];
        for (INT i = 0; i < 3; i++)
            Out[i] = static_cast<FLOAT>(static_cast<DOUBLE>(S[2]) * TM[8 + i] + static_cast<DOUBLE>(S[1]) * TM[4 + i]
                + static_cast<DOUBLE>(S[0]) * TM[i] + TM[12 + i]);
    }

    // 0x001b2910. the core's point furthest along Dir: spheres and capsules leave their radius out.
    void McdConvexSupport(McdGeometryInstance* Instance, const FLOAT* Dir, FLOAT* Out)
    {
        FLOAT* D = const_cast<FLOAT*>(Dir);
        switch (Instance->Geometry->TypeId & 0xff)
        {
        case 1:
            McdCopy(Out, Instance->TM + 12);
            return;
        case 2:
            McdBoxSupportPoint(Instance, Dir, Out);
            return;
        default:
            McdGeometryInstanceMaximumPoint(Instance, D, Out);
            return;
        case 5:
            McdGeometryInstanceMaximumPoint(Instance, D, Out);
            McdAddScaled(Out, -McdConvexCoreRadius(Instance), Dir);
            return;
        case 7:
            McdConvexMeshSupportPoint(Instance, Dir, Out);
            return;
        }
    }

    // 0x001b3d20
    void McdConvexCacheInit(McdConvexCache* Cache, McdModelPair* Pair)
    {
        Cache->Tolerance = Pair->Model1->Padding + Pair->Model2->Padding;
        Cache->Instance1 = &Pair->Model1->Instance;
        Cache->Instance2 = &Pair->Model2->Instance;
        Cache->Radius1 = McdConvexCoreRadius(Cache->Instance1);
        Cache->Radius2 = McdConvexCoreRadius(Cache->Instance2);
        Cache->Separation = 1.f;
        Cache->Normal[0] = 0.f;
        Cache->Normal[1] = 1.f;
        Cache->Normal[2] = 0.f;
        Cache->Point[0] = 0.f;
        Cache->Point[1] = 0.f;
        Cache->Point[2] = 0.f;
    }

    // ------------------------------------------------------------------------------------------ GJK

    // 0x001b3c90. a unit vector at right angles to In.
    void McdPerpendicular(const FLOAT* In, FLOAT* Out)
    {
        FLOAT V[3] = { In[0], In[1], In[2] };
        McdNormalize(V);
        if (V[2] < 0.5f && V[2] > -0.5f)
        {
            Out[1] = V[0];
            Out[0] = -V[1];
            Out[2] = 0.f;
        }
        else
        {
            Out[0] = -V[2];
            Out[1] = 0.f;
            Out[2] = V[0];
        }
        McdNormalize(Out);
    }

    // 0x001b3e00. whether the new point repeats one replaced in the last two steps or one still in the simplex.
    UBOOL McdGJKIsDuplicate(McdGJKSimplex* S)
    {
        const FLOAT* W = S->Points[S->Last].W;
        if (!S->Expanding && S->LastBit < S->Bits)
        {
            if (McdNearlyEqual3(W, S->Recent[0]) || McdNearlyEqual3(W, S->Recent[1]))
                return 1;
        }
        for (INT i = 0, Bit = 1; Bit <= S->Bits; i++, Bit <<= 1)
            if ((S->Bits & Bit) && McdNearlyEqual3(W, S->Points[i].W))
                return 1;
        return 0;
    }

    // 0x001b40a0. the point of subset Bits nearest the origin, as a mix of the W points (or of B's points when UseB is
    // set). fails when a weight is clearly negative, which puts the nearest point outside the subset.
    UBOOL McdGJKComputePoint(FLOAT* Out, INT Bits, UBOOL UseB, McdGJKSimplex* S)
    {
        FLOAT Min = 0.f;
        FLOAT Max = 0.f;
        FLOAT Sum = 0.f;
        Out[0] = 0.f;
        Out[1] = 0.f;
        Out[2] = 0.f;
        if (Bits > 0)
        {
            for (INT i = 0, Bit = 1; Bit <= Bits; i++, Bit <<= 1)
            {
                if (!(Bits & Bit))
                    continue;
                const FLOAT D = S->Det[Bits][i];
                if (D < Min)
                    Min = D;
                if (Max < D)
                    Max = D;
                Sum = static_cast<FLOAT>(static_cast<DOUBLE>(D) + Sum);
                McdAddScaled(Out, D, UseB ? S->Points[i].B : S->Points[i].W);
            }
            if (Sum != 0.f)
            {
                const DOUBLE Scale = 1. / Sum;
                for (INT i = 0; i < 3; i++)
                    Out[i] = static_cast<FLOAT>(Scale * Out[i]);
            }
        }
        return Min >= -(static_cast<DOUBLE>(Max) * S->Epsilon);
    }

    // 0x001b41c0. picks the first empty slot as the one to fill.
    McdGJKPoint* McdGJKFreeSlot(McdGJKSimplex* S)
    {
        S->Last = 0;
        S->LastBit = 1;
        while (S->Bits & S->LastBit)
        {
            S->Last++;
            S->LastBit <<= 1;
        }
        return &S->Points[S->Last];
    }

    // 0x001b4230. the unit normal of the triangle subset, facing away from the slot left out, and the cross product's
    // length. a degenerate triangle gets a direction at right angles to its first edge and length 0.
    FLOAT McdGJKTriangleNormal(FLOAT* Out, McdGJKSimplex* S)
    {
        INT Index[4];
        INT Count = 0;
        INT Missing = 0;
        for (INT i = 0; i < 4; i++)
        {
            if (S->Bits & (1 << i))
                Index[Count++] = i;
            else
                Missing = i;
        }
        const FLOAT* A = S->Points[Index[0]].W;
        const FLOAT* B = S->Points[Index[1]].W;
        const FLOAT* C = S->Points[Index[2]].W;
        const FLOAT* M = S->Points[Missing].W;
        const FLOAT AB[3] = { A[0] - B[0], A[1] - B[1], A[2] - B[2] };
        const DOUBLE ABx = static_cast<DOUBLE>(A[0]) - B[0];
        const DOUBLE CB[3] = { static_cast<DOUBLE>(C[0]) - B[0], static_cast<DOUBLE>(C[1]) - B[1], static_cast<DOUBLE>(C[2]) - B[2] };
        Out[0] = static_cast<FLOAT>(AB[1] * CB[2] - CB[1] * AB[2]);
        Out[1] = static_cast<FLOAT>(AB[2] * CB[0] - CB[2] * ABx);
        const DOUBLE Z = CB[1] * ABx - AB[1] * CB[0];
        Out[2] = static_cast<FLOAT>(Z);
        const FLOAT Length = static_cast<FLOAT>(sqrt(Z * Z + static_cast<DOUBLE>(Out[1]) * Out[1] + static_cast<DOUBLE>(Out[0]) * Out[0]));
        if (Length == 0.f)
        {
            McdPerpendicular(AB, Out);
            return Length;
        }
        const DOUBLE Side = (static_cast<DOUBLE>(M[2]) - B[2]) * Out[2] + (static_cast<DOUBLE>(M[1]) - B[1]) * Out[1]
            + (static_cast<DOUBLE>(M[0]) - B[0]) * Out[0];
        const DOUBLE Scale = (Side > 0. ? -1. : 1.) / Length;
        for (INT i = 0; i < 3; i++)
            Out[i] = static_cast<FLOAT>(Scale * Out[i]);
        return Length;
    }

    // 0x001b43a0. once the simplex reaches the origin, a direction off it: a triangle's normal (scaled by 1 / the
    // cross product's length, as the original does) or one at right angles to the longest point.
    void McdGJKSearchDirection(FLOAT* Dir, FLOAT Dist, McdGJKSimplex* S)
    {
        if (Dist > S->Epsilon || S->Bits == 0)
            return;
        const INT Bits = S->Bits;
        if (Bits == 7 || Bits == 11 || Bits == 13 || Bits == 14)
        {
            FLOAT N[3];
            const FLOAT Length = McdGJKTriangleNormal(N, S);
            if (Length > 1e-6f)
            {
                const DOUBLE Scale = (McdDot(N, Dir) < 0. ? -1. : 1.) / Length;
                for (INT i = 0; i < 3; i++)
                    Dir[i] = static_cast<FLOAT>(N[i] * Scale);
                return;
            }
        }
        INT Longest = 0;
        FLOAT LongestSq = 0.f;
        for (INT i = 0, Bit = 1; Bit <= Bits; i++, Bit <<= 1)
        {
            if (!(Bits & Bit))
                continue;
            const FLOAT* W = S->Points[i].W;
            const DOUBLE LengthSq = McdDot(W, W);
            if (LengthSq > LongestSq)
            {
                LongestSq = static_cast<FLOAT>(LengthSq);
                Longest = i;
            }
        }
        McdPerpendicular(S->Points[Longest].W, Dir);
    }

    // 0x001b44d0. fills Out with the support difference along -Dir (Sign below 1) or +Dir and returns W . Dir.
    DOUBLE McdGJKSupport(McdGJKPoint* Out, const FLOAT* Dir, INT Sign, McdConvexCache* Cache)
    {
        const FLOAT Neg[3] = { -Dir[0], -Dir[1], -Dir[2] };
        FLOAT A[3];
        if (Sign < 1)
        {
            McdConvexSupport(Cache->Instance1, Neg, A);
            McdConvexSupport(Cache->Instance2, Dir, Out->B);
        }
        else
        {
            McdConvexSupport(Cache->Instance1, Dir, A);
            McdConvexSupport(Cache->Instance2, Neg, Out->B);
        }
        for (INT i = 0; i < 3; i++)
            Out->W[i] = A[i] - Out->B[i];
        // the last sum is still unrounded when the dot product takes it
        const DOUBLE Z = static_cast<DOUBLE>(Cache->Offset[2]) + Out->W[2];
        for (INT i = 0; i < 3; i++)
            Out->W[i] = Cache->Offset[i] + Out->W[i];
        return static_cast<DOUBLE>(Out->W[1]) * Dir[1] + static_cast<DOUBLE>(Out->W[0]) * Dir[0] + Z * Dir[2];
    }

    // 0x001b45a0. the new point's dot products with every point in use.
    void McdGJKUpdateDots(McdGJKSimplex* S)
    {
        const INT All = S->Bits | S->LastBit;
        const FLOAT* W = S->Points[S->Last].W;
        for (INT i = 0, Bit = 1; Bit <= All; i++, Bit <<= 1)
        {
            if (!(All & Bit))
                continue;
            S->Dots[i][S->Last] = static_cast<FLOAT>(McdDot(S->Points[i].W, W));
            S->Dots[S->Last][i] = S->Dots[i][S->Last];
        }
    }

    // 0x001b4620. Johnson's sub-determinants of every subset that holds the new point. the full simplex's are left
    // out while EPA runs.
    void McdGJKDeterminants(McdGJKSimplex* S)
    {
        const INT Last = S->Last;
        const INT LastBit = S->LastBit;
        FLOAT(*Dp)[4] = S->Dots;
        FLOAT(*Det)[4] = S->Det;
        const auto Diff = [](FLOAT A, FLOAT B) { return static_cast<DOUBLE>(A) - B; };
        Det[LastBit][Last] = 1.f;
        for (INT j = 0, Sj = 1; Sj <= S->Bits; j++, Sj <<= 1)
        {
            if (!(S->Bits & Sj))
                continue;
            const INT S2 = Sj | LastBit;
            Det[S2][Last] = Dp[j][j] - Dp[j][Last];
            Det[S2][j] = Dp[Last][Last] - Dp[Last][j];
            for (INT k = 0, Sk = 1; Sk < Sj; k++, Sk <<= 1)
            {
                if (!(S->Bits & Sk))
                    continue;
                const INT S3 = Sk | S2;
                Det[S3][Last] = static_cast<FLOAT>(Diff(Dp[j][k], Dp[j][Last]) * Det[Sk | Sj][j] + Diff(Dp[k][k], Dp[k][Last]) * Det[Sk | Sj][k]);
                Det[S3][j] = static_cast<FLOAT>(Diff(Dp[Last][k], Dp[Last][j]) * Det[Sk | LastBit][Last] + Diff(Dp[k][k], Dp[k][j]) * Det[Sk | LastBit][k]);
                Det[S3][k] = static_cast<FLOAT>(Diff(Dp[Last][j], Dp[Last][k]) * Det[S2][Last] + Diff(Dp[j][j], Dp[j][k]) * Det[S2][j]);
            }
        }
        if ((S->Bits | LastBit) == 15 && !S->Expanding)
        {
            Det[15][0] = static_cast<FLOAT>(Diff(Dp[2][1], Dp[2][0]) * Det[14][2] + Diff(Dp[3][1], Dp[3][0]) * Det[14][3] + Diff(Dp[1][1], Dp[1][0]) * Det[14][1]);
            Det[15][1] = static_cast<FLOAT>(Diff(Dp[2][0], Dp[2][1]) * Det[13][2] + Diff(Dp[3][0], Dp[3][1]) * Det[13][3] + Diff(Dp[0][0], Dp[0][1]) * Det[13][0]);
            Det[15][2] = static_cast<FLOAT>(Diff(Dp[0][0], Dp[0][2]) * Det[11][0] + Diff(Dp[3][0], Dp[3][2]) * Det[11][3] + Diff(Dp[1][0], Dp[1][2]) * Det[11][1]);
            Det[15][3] = static_cast<FLOAT>(Diff(Dp[0][0], Dp[0][3]) * Det[7][0] + Diff(Dp[2][0], Dp[2][3]) * Det[7][2] + Diff(Dp[1][0], Dp[1][3]) * Det[7][1]);
        }
    }

    // 0x001b49b0. GJK between the cores. 0 when the shapes are apart: Cache gets the normal, the middle of the gap and
    // the separation. 1 when they touch or overlap, 2 when it does not settle.
    INT McdGJK(McdConvexCache* Cache, McdGJKSimplex* S)
    {
        const FLOAT Radii = Cache->Radius1 + Cache->Radius2;
        S->Bits = 0;
        S->Expanding = 0;
        FLOAT Dir[3] = { 0.5f, 0.6f, 0.6245f };
        S->Epsilon = Cache->Instance1->Geometry->Framework->Scale * 1e-4f;
        INT Step = 1;
        // the best lower bound on the distance so far, and the current upper bound
        FLOAT MaxW = 1e-6f;
        FLOAT Dist = 1.f;
        if (S->Epsilon >= 1.f)
            return 1;
        FLOAT WDot;
        for (;;)
        {
            McdGJKPoint* Slot = McdGJKFreeSlot(S);
            McdCopy(S->Recent[Step & 1], Slot->W);
            McdGJKSearchDirection(Dir, Dist, S);
            const DOUBLE Along = McdGJKSupport(Slot, Dir, -1, Cache);
            WDot = static_cast<FLOAT>(Along);
            const FLOAT Separation = static_cast<FLOAT>(Along - Radii);
            Cache->Separation = Separation;
            if (WDot > MaxW)
                MaxW = WDot;
            if (++Step > 50)
            {
                Cache->Separation = 1.f;
                return 2;
            }
            const UBOOL Duplicate = McdGJKIsDuplicate(S);
            if (Separation > Cache->Tolerance || static_cast<DOUBLE>(MaxW) + S->Epsilon > Dist)
                break;
            if (Duplicate)
            {
                if (static_cast<DOUBLE>(S->Epsilon) * 100. + Radii <= Dist)
                    return 2;
                break;
            }
            McdGJKUpdateDots(S);
            McdGJKDeterminants(S);
            const INT* Subsets = McdGJKSubsets[S->Bits];
            INT Best = 0;
            INT Subset;
            INT i = 0;
            do
            {
                Subset = Subsets[i];
                const UBOOL SkipFull = i == 0 && MaxW > 1e-6f && (S->LastBit | Subset) == 15;
                i++;
                if (SkipFull)
                    continue;
                FLOAT V[3];
                if (Subset == 0)
                    McdCopy(V, S->Points[S->Last].W);
                else if (!McdGJKComputePoint(V, S->LastBit | Subset, 0, S))
                    continue;
                const DOUBLE Length = McdNormalize(V);
                if (Best == 0 || Length <= Dist)
                {
                    Dist = static_cast<FLOAT>(Length);
                    McdCopy(Dir, V);
                    Best = Subset;
                }
            } while (Subset != 0);
            S->Bits = S->LastBit | Best;
            if (S->Bits == 15)
                return 1;
            if (Dist <= S->Epsilon)
                return 1;
        }
        McdCopy(Cache->Normal, Dir);
        McdNormalize(Cache->Normal);
        McdGJKComputePoint(Cache->Point, S->Bits, 1, S);
        McdAddScaled(Cache->Point, Cache->Separation * 0.5 + Cache->Radius2, Cache->Normal);
        return WDot <= 0.f ? 1 : 0;
    }

    // ------------------------------------------------------------------------------------------ EPA

    // a face of the expanding polytope (0x2c bytes)
    struct McdEPATriangle
    {
        // the nearest point of the face's subset, normalized, and its distance
        FLOAT Normal[3];
        FLOAT Dist;
        INT   Depth;
        INT   Bits;
        // which polytope vertex each simplex slot held when the face was made
        INT   Verts[4];
        // a slot left out when the nearest point fell outside the face
        INT   Excluded;
    };

    struct McdEPA
    {
        McdGJKSimplex*  Simplex;
        McdHeap         Heap;
        McdBlockPool    Pool;
        McdEPATriangle* Current;
        INT             NumVerts;
        INT             MaxVerts;
        McdGJKPoint*    Verts;
        INT             SlotVerts[4];
    };

    // 0x001e36a0
    INT McdEPATriangleLess(const void* A, const void* B)
    {
        return static_cast<const McdEPATriangle*>(A)->Dist < static_cast<const McdEPATriangle*>(B)->Dist;
    }

    // 0x001e36c0
    void McdEPAAddTriangle(McdEPA* E, const FLOAT* Point, INT Bits, INT Excluded, INT Depth)
    {
        McdEPATriangle* T = static_cast<McdEPATriangle*>(McdBlockPoolGet(&E->Pool));
        if (!T)
            return;
        T->Bits = Bits;
        T->Depth = Depth;
        T->Excluded = Excluded;
        McdCopy(T->Normal, Point);
        T->Dist = static_cast<FLOAT>(McdNormalize(T->Normal));
        for (INT i = 0; i < 4; i++)
            T->Verts[i] = E->SlotVerts[i];
        McdHeapPush(&E->Heap, T);
    }

    // 0x001e3740. puts the face's vertices back into the simplex, redoing the dots and determinants of each slot that
    // changed.
    void McdEPARestore(McdEPA* E, const McdEPATriangle* T)
    {
        McdGJKSimplex* S = E->Simplex;
        INT Changed = 0;
        for (INT i = 0, Bit = 1; Bit <= T->Bits; i++, Bit <<= 1)
            if ((T->Bits & Bit) && T->Verts[i] != E->SlotVerts[i])
                Changed |= Bit;
        S->Bits = T->Bits & ~Changed;
        for (INT i = 0, Bit = 1; Bit <= Changed; i++, Bit <<= 1)
        {
            if (!(Changed & Bit))
                continue;
            S->Last = i;
            S->LastBit = Bit;
            S->Points[i] = E->Verts[T->Verts[i]];
            E->SlotVerts[i] = T->Verts[i];
            McdGJKUpdateDots(S);
            McdGJKDeterminants(S);
            S->Bits |= Bit;
        }
    }

    // 0x001e3860. the support point beyond the face. near the origin the face's own normal is used, flipped when the
    // other side reaches clearly less far.
    DOUBLE McdEPASupport(McdEPATriangle* T, FLOAT Dist, McdConvexCache* Cache, McdGJKSimplex* S)
    {
        McdGJKPoint* Slot = McdGJKFreeSlot(S);
        const UBOOL NearOrigin = Dist < static_cast<DOUBLE>(S->Epsilon) * 10.;
        if (NearOrigin)
            McdGJKTriangleNormal(T->Normal, S);
        const FLOAT W = static_cast<FLOAT>(McdGJKSupport(Slot, T->Normal, 1, Cache));
        if (NearOrigin)
        {
            const FLOAT Flipped[3] = { -T->Normal[0], -T->Normal[1], -T->Normal[2] };
            const McdGJKPoint Saved = *Slot;
            const DOUBLE W2 = McdGJKSupport(Slot, Flipped, 1, Cache);
            if (W2 < W - static_cast<DOUBLE>(S->Epsilon) * 10.)
            {
                McdCopy(T->Normal, Flipped);
                return W2;
            }
            *Slot = Saved;
        }
        return W;
    }

    // 0x001e3960. the polytope starts as the simplex; each face whose nearest point is outside it is added once for
    // each slot whose removal brings the point inside.
    void McdEPAInit(McdEPA* E, McdGJKSimplex* S)
    {
        E->Simplex = S;
        E->Current = nullptr;
        for (INT i = 0; i < 4; i++)
        {
            E->Verts[E->NumVerts] = S->Points[i];
            E->SlotVerts[i] = E->NumVerts++;
        }
        for (INT k = 0; k < 4; k++)
        {
            const INT Bits = McdEPAFaces[k];
            FLOAT P[3];
            if (McdGJKComputePoint(P, Bits, 0, S))
            {
                McdEPAAddTriangle(E, P, Bits, 0, 0);
                continue;
            }
            for (INT Bit = 1; Bit < 16; Bit <<= 1)
                if ((Bits & Bit) && McdGJKComputePoint(P, Bits - Bit, 0, S))
                    McdEPAAddTriangle(E, P, Bits, Bit, 0);
        }
    }

    // 0x001e3b10. rejects a depth that the support points do not bear out, or a normal pointing against the line from
    // B's origin to A's.
    UBOOL McdEPAValidate(McdConvexCache* Cache)
    {
        FLOAT Neg[3] = { -Cache->Normal[0], -Cache->Normal[1], -Cache->Normal[2] };
        FLOAT A[3];
        FLOAT B[3];
        McdConvexSupport(Cache->Instance1, Neg, A);
        McdConvexSupport(Cache->Instance2, Cache->Normal, B);
        const auto AlongAB = [&A, &B](const FLOAT* N) {
            return (static_cast<DOUBLE>(A[0]) - B[0]) * N[0] + (static_cast<DOUBLE>(A[1]) - B[1]) * N[1]
                + (static_cast<DOUBLE>(A[2]) - B[2]) * N[2];
        };
        const FLOAT Depth = static_cast<FLOAT>(AlongAB(Cache->Normal));
        if (fabs(McdDot(Cache->Offset, Cache->Normal) + Depth - Cache->Separation) > 0.1f)
            return 0;
        const FLOAT* TM1 = Cache->Instance1->TM;
        const FLOAT* TM2 = Cache->Instance2->TM;
        FLOAT Dir[3] = { TM1[12] - TM2[12], TM1[13] - TM2[13], TM1[14] - TM2[14] };
        McdNormalize(Dir);
        if (McdDot(Dir, Cache->Normal) < 0.1f)
            return 0;
        Neg[0] = -Dir[0];
        Neg[1] = -Dir[1];
        Neg[2] = -Dir[2];
        McdConvexSupport(Cache->Instance1, Neg, A);
        McdConvexSupport(Cache->Instance2, Dir, B);
        return AlongAB(Dir) - 0.01f <= Depth;
    }

    // 0x001e3cd0. EPA on a full GJK simplex: grows it towards the edge of the difference shape until the nearest face
    // is found. 1 when Cache got a normal, point and (negative) separation that passed the check.
    INT McdEPARun(McdConvexCache* Cache, McdGJKSimplex* S)
    {
        McdEPA E;
        McdEPATriangle Triangles[50];
        void* HeapMemory[50];
        McdGJKPoint Verts[50];
        S->Expanding = 1;
        if (S->Bits != 15)
            return 0;
        FLOAT Best = FLT_MAX;
        McdEPATriangle* BestTriangle = nullptr;
        McdBlockPoolInit(&E.Pool, Triangles, sizeof(McdEPATriangle), 50);
        McdHeapInit(&E.Heap, HeapMemory, 50, McdEPATriangleLess);
        E.Verts = Verts;
        E.MaxVerts = 50;
        E.NumVerts = 1;
        McdEPAInit(&E, S);
        McdEPATriangle* T = static_cast<McdEPATriangle*>(McdHeapPop(&E.Heap));
        INT Result = 0;
        while (T)
        {
            Result = 0;
            E.Current = T;
            if (E.NumVerts > 49)
                break;
            Result = 1;
            if (static_cast<DOUBLE>(Best) - S->Epsilon < T->Dist && T->Excluded == 0)
                break;
            McdEPARestore(&E, T);
            const FLOAT W = static_cast<FLOAT>(McdEPASupport(T, T->Dist, Cache, S));
            E.Verts[E.NumVerts] = S->Points[S->Last];
            E.SlotVerts[S->Last] = E.NumVerts++;
            const UBOOL Duplicate = McdGJKIsDuplicate(S);
            const INT Depth = T->Depth;
            const INT Excluded = T->Excluded;
            if (Excluded != 0 || W >= Best)
                McdBlockPoolPut(&E.Pool, T);
            else
            {
                if (BestTriangle)
                    McdBlockPoolPut(&E.Pool, BestTriangle);
                BestTriangle = T;
                Best = W;
                if (static_cast<DOUBLE>(W) - S->Epsilon < T->Dist)
                    break;
            }
            McdGJKUpdateDots(S);
            McdGJKDeterminants(S);
            S->Bits = 15;
            if (Depth + 1 < 10 && !Duplicate)
            {
                for (INT k = 0; k < 4; k++)
                {
                    const INT Face = McdEPAFaces[k];
                    if (!(S->LastBit & Face) || (Excluded != 0 && !(Excluded & Face)))
                        continue;
                    FLOAT P[3];
                    if (McdGJKComputePoint(P, Face, 0, S))
                        McdEPAAddTriangle(&E, P, Face, 0, Depth + 1);
                    else if (Excluded == 0 && McdGJKComputePoint(P, Face - S->LastBit, 0, S))
                        McdEPAAddTriangle(&E, P, Face, S->LastBit, Depth + 1);
                }
            }
            T = static_cast<McdEPATriangle*>(McdHeapPop(&E.Heap));
            Result = 0;
        }
        if (BestTriangle && Result)
        {
            Cache->Normal[0] = BestTriangle->Normal[0] * -1.f;
            Cache->Normal[1] = BestTriangle->Normal[1] * -1.f;
            Cache->Normal[2] = BestTriangle->Normal[2] * -1.f;
            Cache->Separation = static_cast<FLOAT>(-static_cast<DOUBLE>(Best) - (static_cast<DOUBLE>(Cache->Radius1) + Cache->Radius2));
            McdEPARestore(&E, BestTriangle);
            Result = McdGJKComputePoint(Cache->Point, BestTriangle->Bits, 1, S);
            McdAddScaled(Cache->Point, Cache->Separation * 0.5 + Cache->Radius2, Cache->Normal);
            if (Result)
                Result = McdEPAValidate(Cache);
        }
        return Result;
    }

    // ------------------------------------------------------------------------------------------ distance

    // 0x001b4cc0. GJK, and EPA when the cores overlap. when either fails it retries with A pushed along the line
    // between the two boxes' centres. returns 0 when it gave up and guessed a contact between the centres.
    INT McdConvexDistance(McdConvexCache* Cache, McdGJKSimplex* S)
    {
        const FLOAT Tolerance = Cache->Tolerance;
        Cache->Offset[0] = 0.f;
        Cache->Offset[1] = 0.f;
        Cache->Offset[2] = 0.f;
        FLOAT Dir[3] = {};
        FLOAT Center2[3] = {};
        FLOAT Radius1 = 0.f;
        FLOAT Radius2 = 0.f;
        FLOAT Length = 0.f;
        FLOAT Push = 0.f;
        for (INT Try = 0;;)
        {
            INT Code = McdGJK(Cache, S);
            if (Code == 1 && S->Bits == 15 && S->Det[15][0] > 1e-6f && S->Det[15][1] > 1e-6f && S->Det[15][2] > 1e-6f
                && S->Det[15][3] > 1e-6f)
                Code = 1 - McdEPARun(Cache, S);
            // how far the push moved A along the normal
            const DOUBLE Shift = Try != 0 && Code == 0 ? McdDot(Dir, Cache->Normal) * Push : 0.;
            // port: the PC (engine 0x105ce760) also takes a contact here from a search that stopped on its first step,
            // before it had a single point: the normal is the search's fixed starting direction and the point lies by the
            // world's origin. The solver breaks on it. Here it counts as a search that did not settle, but only when
            // the result would count as touching once the push is taken back out: a pair that is really apart may stop
            // there too, and stays untouched. See docs/findings.md.
            if (Code == 0 && S->Bits == 0 && Cache->Separation - Shift <= Tolerance)
                Code = 2;
            if (Code == 0)
            {
                if (Try != 0)
                {
                    // take the push back out of the result
                    McdAddScaled(Cache->Point, -0.5 * Shift, Cache->Normal);
                    Cache->Tolerance = Tolerance;
                    Cache->Separation = static_cast<FLOAT>(Cache->Separation - Shift);
                }
                return 1;
            }
            if (Try == 0)
            {
                const auto HalfDiagonal = [](const FLOAT* Min, const FLOAT* Max) {
                    const FLOAT D[3] = { Min[0] - Max[0], Min[1] - Max[1], Min[2] - Max[2] };
                    return static_cast<FLOAT>(sqrt(McdDot(D, D)) * 0.5);
                };
                FLOAT Min[3];
                FLOAT Max[3];
                McdGeometryInstanceUpdateAABB(Cache->Instance1, nullptr, nullptr);
                McdGeometryInstanceGetAABB(Cache->Instance1, Min, Max);
                Radius1 = HalfDiagonal(Min, Max);
                FLOAT Center1[3];
                for (INT i = 0; i < 3; i++)
                    Center1[i] = static_cast<FLOAT>((static_cast<DOUBLE>(Max[i]) + Min[i]) * 0.5);
                McdGeometryInstanceUpdateAABB(Cache->Instance2, nullptr, nullptr);
                McdGeometryInstanceGetAABB(Cache->Instance2, Min, Max);
                Radius2 = HalfDiagonal(Min, Max);
                for (INT i = 0; i < 3; i++)
                    Center2[i] = static_cast<FLOAT>((static_cast<DOUBLE>(Max[i]) + Min[i]) * 0.5);
                for (INT i = 0; i < 3; i++)
                    Dir[i] = Center1[i] - Center2[i];
                Length = static_cast<FLOAT>(McdNormalize(Dir));
                if (Length == 0.f)
                    Length = Radius2 + Radius1;
            }
            // pushes of 0.05, -0.05 and -0.15 of the distance, then the sum of the radii
            if (Try == 3)
                Push = Radius2 + Radius1;
            else
                Push = static_cast<FLOAT>(static_cast<DOUBLE>(Try * -2 + 1) * Length * 0.05f);
            Cache->Offset[0] = Dir[0] * Push;
            Cache->Offset[1] = Dir[1] * Push;
            Cache->Offset[2] = Dir[2] * Push;
            Cache->Tolerance = Tolerance;
            if (Push > 0.f)
                Cache->Tolerance = Push + Tolerance;
            if (++Try > 4)
            {
                Cache->Tolerance = Tolerance;
                const DOUBLE T = Radius2 / (static_cast<DOUBLE>(Radius2) + Radius1);
                McdCopy(Cache->Normal, Dir);
                Cache->Separation = 0.f;
                for (INT i = 0; i < 3; i++)
                    Cache->Point[i] = static_cast<FLOAT>(Dir[i] * T + Center2[i]);
                return 0;
            }
        }
    }

    // ------------------------------------------------------------------------------------------ features

    // 0x001e4370. the slice of the mesh where the plane N . x = D cuts it, in the mesh's frame: a flood fill over the
    // vertices above the plane from the one furthest along N. Flags 1 gives the points where edges cross the plane,
    // 2 the vertices; the points go out through TM.
    void McdConvexMeshSlice(const McdConvexMesh* Mesh, const FLOAT* N, FLOAT D, INT Flags, const FLOAT* TM, INT Max,
        INT* Count, FLOAT* Out)
    {
        McdVertexSet Set;
        alignas(MeDictNode) BYTE Nodes[200 * sizeof(MeDictNode)];
        *Count = 0;
        INT Start;
        if (Max <= 0 || McdConvexMeshSupport(Mesh, N, 0, D, &Start) < D)
            return;
        const McdConvexHull* Hull = &Mesh->Hull;
        McdVertexSetInit(&Set, Nodes, 200, nullptr);
        McdVertexSetAdd(&Set, Start);
        while (Set.Head)
        {
            const INT Vertex = McdVertexSetPop(&Set);
            const FLOAT* P = Hull->Vertices[Vertex].Position;
            const FLOAT Dist = static_cast<FLOAT>(McdDot(N, P));
            if (Flags & 2)
            {
                McdTransform(Out + *Count * 3, TM, P);
                if (++*Count == Max)
                    return;
            }
            const INT EdgeCount = McdConvexHullGetVertexEdgeCount(Hull, Vertex);
            for (INT i = 0; i < EdgeCount; i++)
            {
                const INT Neighbor = McdConvexHullGetVertexNeighbor(Hull, Vertex, i);
                const FLOAT* Q = Hull->Vertices[Neighbor].Position;
                const DOUBLE Along = McdDot(N, Q);
                if (Along >= D)
                {
                    McdVertexSetAdd(&Set, Neighbor);
                    continue;
                }
                if (!(Flags & 1))
                    continue;
                const FLOAT NeighborDist = static_cast<FLOAT>(Along);
                const DOUBLE Span = static_cast<DOUBLE>(Dist) - NeighborDist;
                const DOUBLE TQ = (static_cast<DOUBLE>(Dist) - D) / Span;
                const DOUBLE TP = (static_cast<DOUBLE>(D) - NeighborDist) / Span;
                // pc (engine 0x105d2030): x and y are floats at each step, z is not rounded
                const DOUBLE Cross[3] = {
                    static_cast<FLOAT>(TP * P[0] + static_cast<FLOAT>(TQ * Q[0])),
                    static_cast<FLOAT>(TP * P[1] + static_cast<FLOAT>(TQ * Q[1])),
                    TP * P[2] + TQ * Q[2],
                };
                FLOAT* Point = Out + *Count * 3;
                McdTransform(Point, TM, Cross);
                // the same crossing comes up again from the vertex at the edge's other end
                if (*Count != 0 && McdNearlyEqual3(Point, Point - 3))
                    continue;
                if (++*Count == Max)
                    return;
            }
        }
    }

    // 0x001e4730. the mesh's slice at height Height along N, in world space.
    void McdConvexMeshFeatures(McdGeometryInstance* Instance, const FLOAT* N, FLOAT Height, INT Max, INT* Count, FLOAT* Out)
    {
        const McdConvexMesh* Mesh = reinterpret_cast<McdConvexMesh*>(Instance->Geometry);
        *Count = 0;
        if (Max <= 0)
            return;
        const FLOAT* TM = Instance->TM;
        FLOAT Local[3];
        for (INT i = 0; i < 3; i++)
            Local[i] = static_cast<FLOAT>(McdDot(TM + i * 4, N));
        FLOAT D = static_cast<FLOAT>(Height - McdDot(TM + 12, N));
        if (D < 0.f)
        {
            D = -D;
            Local[0] = Local[0] * -1.f;
            Local[1] = Local[1] * -1.f;
            Local[2] = Local[2] * -1.f;
        }
        McdConvexMeshSlice(Mesh, Local, D, 1, TM, Max, Count, Out);
    }

    // 0x001e4070. where the plane at height Height along N cuts the box's edges, walking out from the corner furthest
    // along N.
    void McdBoxFeatures(McdGeometryInstance* Instance, const FLOAT* N, FLOAT Height, INT Max, INT* Count, FLOAT* Out)
    {
        const McdBox* Box = reinterpret_cast<McdBox*>(Instance->Geometry);
        const FLOAT* TM = Instance->TM;
        FLOAT L[3];
        for (INT i = 0; i < 3; i++)
            L[i] = static_cast<FLOAT>(McdDot(TM + i * 4, N));
        DOUBLE D = Height - McdDot(TM + 12, N);
        if (D < 0.)
        {
            D = -D;
            L[0] = L[0] * -1.f;
            L[1] = L[1] * -1.f;
            L[2] = L[2] * -1.f;
        }
        FLOAT C[3];
        for (INT i = 0; i < 3; i++)
            C[i] = L[i] < 0.f ? -Box->Radii[i] : Box->Radii[i];
        // corner 0 is the furthest along L; each bit flips one axis. -999 marks a distance not worked out yet.
        FLOAT Corners[8][3];
        FLOAT Dist[8];
        for (INT k = 0; k < 8; k++)
            Dist[k] = -999.f;
        for (INT k = 0; k < 8; k++)
        {
            Corners[k][0] = (k & 1) ? -C[0] : C[0];
            Corners[k][1] = (k & 2) ? -C[1] : C[1];
            Corners[k][2] = (k & 4) ? -C[2] : C[2];
        }
        *Count = 0;
        Dist[0] = static_cast<FLOAT>(McdDot(Corners[0], L) - D);
        for (INT i = 0; i < 7; i++)
        {
            if (Dist[i] < 0.f)
                continue;
            for (INT Bit = 1; Bit < 8; Bit <<= 1)
            {
                const INT j = i | Bit;
                if (j == i)
                    continue;
                if (Dist[j] == -999.f)
                    Dist[j] = static_cast<FLOAT>(McdDot(L, Corners[j]) - D);
                if (Dist[j] >= 0.f)
                    continue;
                // pc (engine 0x105d1d30): what is a float on the way differs between x, y and z
                const DOUBLE Scale = 1. / (static_cast<DOUBLE>(Dist[i]) - Dist[j]);
                const FLOAT Kept = static_cast<FLOAT>(Scale);
                const DOUBLE Below = -Dist[j];
                const DOUBLE Above = Dist[i];
                const DOUBLE P[3] = {
                    static_cast<FLOAT>(Scale * (Below * Corners[i][0] + Above * Corners[j][0])),
                    Kept * (Below * Corners[i][1] + static_cast<FLOAT>(Above * Corners[j][1])),
                    static_cast<DOUBLE>(Kept) * static_cast<FLOAT>(Below * Corners[i][2] + static_cast<FLOAT>(Above * Corners[j][2])),
                };
                McdTransform(Out + *Count * 3, TM, P);
                if (++*Count == Max)
                    return;
            }
        }
    }

    // 0x001e4830. points around where the plane at height Height along N cuts the cylinder: the ends of the side line
    // when it lies along the plane, the corners of a square around the cap when the axis is along N, otherwise points
    // on the rims and across the side.
    void McdCylinderFeatures(McdGeometryInstance* Instance, const FLOAT* N, FLOAT Height, INT Max, INT* Count, FLOAT* Out)
    {
        const McdCylinder* Cylinder = reinterpret_cast<McdCylinder*>(Instance->Geometry);
        *Count = 0;
        if (Max < 1)
            return;
        const FLOAT* TM = Instance->TM;
        // pc (engine 0x105d24e0): what is rounded on the way follows its registers
        const DOUBLE HeightSum = Height - McdDot(TM + 12, N);
        const DOUBLE Upright = McdDot(TM + 8, N);
        const DOUBLE L[3] = { McdDot(TM, N), McdDot(TM + 4, N), static_cast<FLOAT>(Upright) };
        if (fabs(Upright) < 0.001f)
        {
            if (fabs(HeightSum) > static_cast<DOUBLE>(Cylinder->Radius) + 1e-6f)
                return;
            FLOAT P[3] = { TM[12], TM[13], TM[14] };
            McdAddScaled(P, HeightSum, N);
            const FLOAT Half = Cylinder->HalfHeight;
            for (INT i = 0; i < 3; i++)
                Out[i] = static_cast<FLOAT>(static_cast<DOUBLE>(Half) * TM[8 + i] + P[i]);
            if (++*Count >= Max)
                return;
            FLOAT* Second = Out + *Count * 3;
            for (INT i = 0; i < 3; i++)
                Second[i] = static_cast<FLOAT>(-static_cast<DOUBLE>(Half) * TM[8 + i] + P[i]);
            ++*Count;
            return;
        }
        // V runs along the plane across the axis, W from the axis to the rim's point in the plane
        FLOAT V[3] = { static_cast<FLOAT>(L[1]), static_cast<FLOAT>(-L[0]), 0.f };
        const DOUBLE LengthSq = McdDot(V, V);
        if (LengthSq > 0.)
        {
            const DOUBLE Inverse = 1. / sqrt(LengthSq);
            V[0] = static_cast<FLOAT>(L[1] * Inverse);
            V[1] = static_cast<FLOAT>(V[1] * Inverse);
        }
        else
        {
            V[0] = 1.f;
            V[1] = 0.f;
        }
        FLOAT W[3] = {
            static_cast<FLOAT>(V[2] * L[1] - V[1] * L[2]),
            static_cast<FLOAT>(V[0] * L[2] - V[2] * L[0]),
            static_cast<FLOAT>(L[0] * V[1] - L[1] * V[0]),
        };
        const DOUBLE InvZ = 1. / L[2];
        DOUBLE Scale = InvZ * Cylinder->Radius;
        if ((L[0] * V[1] - L[1] * V[0]) * L[2] < 0.)
            Scale = -Scale;
        for (INT i = 0; i < 3; i++)
            W[i] = static_cast<FLOAT>(W[i] * Scale);
        for (INT i = 0; i < 3; i++)
            V[i] *= Cylinder->Radius;
        const FLOAT H = static_cast<FLOAT>(InvZ * HeightSum);
        FLOAT P[3];
        if (W[2] < 1e-6f)
        {
            if (fabsf(H) > static_cast<DOUBLE>(Cylinder->HalfHeight) + 1e-6f)
                return;
            const FLOAT R = Cylinder->Radius;
            const FLOAT Corners[4][2] = { { R, R }, { R, -R }, { -R, R }, { -R, -R } };
            for (INT k = 0; k < 4; k++)
            {
                P[0] = Corners[k][0];
                P[1] = Corners[k][1];
                P[2] = H;
                McdTransform(Out + *Count * 3, TM, P);
                if (++*Count >= Max && k < 3)
                    return;
            }
            return;
        }
        const FLOAT InvW = static_cast<FLOAT>(1. / W[2]);
        // where the top rim and then the bottom rim cross the plane, as a fraction of W
        const DOUBLE TopSum = (static_cast<DOUBLE>(Cylinder->HalfHeight) - H) * InvW;
        const FLOAT Top = static_cast<FLOAT>(TopSum);
        // the first top point goes through TM with its z unrounded for the world's x
        const auto TransformTop = [&P, TM, Out, Count](DOUBLE Z) {
            FLOAT* Point = Out + *Count * 3;
            P[2] = static_cast<FLOAT>(Z);
            McdTransform(Point, TM, P);
            Point[0] = static_cast<FLOAT>(TM[8] * Z + static_cast<DOUBLE>(TM[4]) * P[1] + static_cast<DOUBLE>(TM[0]) * P[0] + TM[12]);
        };
        if (TopSum >= 1.)
        {
            P[0] = W[0];
            P[1] = W[1];
            TransformTop(static_cast<DOUBLE>(H) + W[2]);
            if (++*Count >= Max)
                return;
        }
        else if (Top > -1.f)
        {
            const DOUBLE Side = sqrt(1. - static_cast<DOUBLE>(Top) * Top);
            P[0] = static_cast<FLOAT>(V[0] * Side + static_cast<DOUBLE>(W[0]) * Top);
            P[1] = static_cast<FLOAT>(V[1] * Side + static_cast<DOUBLE>(W[1]) * Top);
            TransformTop(static_cast<DOUBLE>(Top * W[2]) + H);
            if (++*Count >= Max)
                return;
            McdAddScaled(P, Side * -2., V);
            McdTransform(Out + *Count * 3, TM, P);
            if (++*Count >= Max)
                return;
        }
        const DOUBLE BottomSum = (static_cast<DOUBLE>(H) + Cylinder->HalfHeight) * InvW;
        const FLOAT Bottom = static_cast<FLOAT>(BottomSum);
        if (BottomSum >= 1.)
        {
            P[0] = -W[0];
            P[1] = -W[1];
            P[2] = H - W[2];
            McdTransform(Out + *Count * 3, TM, P);
            if (++*Count >= Max)
                return;
        }
        else if (Bottom > -1.f)
        {
            const DOUBLE Side = sqrt(1. - static_cast<DOUBLE>(Bottom) * Bottom);
            P[0] = static_cast<FLOAT>(V[0] * Side - static_cast<DOUBLE>(W[0]) * Bottom);
            P[1] = static_cast<FLOAT>(V[1] * Side - W[1] * Bottom);
            P[2] = H - W[2] * Bottom;
            McdTransform(Out + *Count * 3, TM, P);
            if (++*Count >= Max)
                return;
            McdAddScaled(P, static_cast<FLOAT>(Side * -2.), V);
            McdTransform(Out + *Count * 3, TM, P);
            if (++*Count >= Max)
                return;
        }
        if (Top > 0.2f && Bottom > 0.2f)
        {
            P[0] = V[0];
            P[1] = V[1];
            P[2] = H;
            McdTransform(Out + *Count * 3, TM, P);
            if (++*Count >= Max)
                return;
            P[0] = -V[0];
            P[1] = -V[1];
            McdTransform(Out + *Count * 3, TM, P);
            ++*Count;
        }
    }

    // 0x001e4e40. the shape's points near the plane at height Height along N; round shapes give their centre
    // projected onto it.
    void McdConvexFeatures(McdGeometryInstance* Instance, const FLOAT* N, FLOAT Height, INT Max, INT* Count, FLOAT* Out)
    {
        *Count = 0;
        if (Max <= 0)
            return;
        switch (Instance->Geometry->TypeId & 0xff)
        {
        case 1:
        case 3:
        case 8:
        {
            *Count = 1;
            const FLOAT* T = Instance->TM + 12;
            McdCopy(Out, T);
            McdAddScaled(Out, Height - McdDot(N, T), N);
            break;
        }
        case 2:
            McdBoxFeatures(Instance, N, Height, Max, Count, Out);
            return;
        case 4:
            McdCylinderFeatures(Instance, N, Height, Max, Count, Out);
            return;
        case 7:
            McdConvexMeshFeatures(Instance, N, Height, Max, Count, Out);
            return;
        }
    }

    // ------------------------------------------------------------------------------------------ clipping

    // 0x001e2ad0. whether P is within 0.001 of (U, V) on the two kept axes.
    UBOOL McdClipNear(const FLOAT* P, FLOAT U, FLOAT V, INT AxisU, INT AxisV)
    {
        // pc (engine 0x105d0780): only the second is rounded
        const DOUBLE DU = static_cast<DOUBLE>(P[AxisU]) - U;
        const FLOAT DV = P[AxisV] - V;
        return DU < 0.001f && DU > -0.001f && DV < 0.001f && DV > -0.001f;
    }

    // 0x001e2b40, 0x001e2b80, 0x001e2bc0. orders points by their x, y or z.
    template<INT Axis>
    int McdClipCompare(const void* A, const void* B)
    {
        const DOUBLE D = static_cast<DOUBLE>(static_cast<const FLOAT*>(A)[Axis]) - static_cast<const FLOAT*>(B)[Axis];
        if (D < 0.f)
            return -1;
        if (D > 0.f)
            return 1;
        return 0;
    }

    // 0x001e2c60. sorts the polygon's points by angle around their middle on the two kept axes, counterclockwise. the
    // angle is stored in the dropped axis.
    void McdClipSortPolygon(INT Count, FLOAT* Points, INT Axis)
    {
        if (Count <= 2)
            return;
        const INT U = (1 << Axis) & 3;
        const INT V = (1 << U) & 3;
        FLOAT Center[3] = { 0.f, 0.f, 0.f };
        for (INT i = 0; i < Count; i++)
        {
            Center[U] = Points[i * 3 + U] + Center[U];
            Center[V] = Points[i * 3 + V] + Center[V];
        }
        const DOUBLE Inv = 1. / Count;
        Center[U] = static_cast<FLOAT>(Inv * Center[U]);
        Center[V] = static_cast<FLOAT>(Inv * Center[V]);
        for (INT i = 0; i < Count; i++)
        {
            FLOAT* P = Points + i * 3;
            P[Axis] = static_cast<FLOAT>(atan2(static_cast<double>(P[V] - Center[V]), static_cast<double>(P[U] - Center[U])));
        }
        int (*const Compare[3])(const void*, const void*) = { McdClipCompare<0>, McdClipCompare<1>, McdClipCompare<2> };
        PCQsort(Points, Count, 3 * sizeof(FLOAT), Compare[Axis]);
    }

    // 0x001e2e60. adds a point to the clipped polygon unless it repeats the last one. 1 when it lands on the first
    // point, closing the polygon.
    UBOOL McdClipAddPoint(INT* Count, FLOAT* Out, FLOAT U, FLOAT V, INT AxisU, INT AxisV)
    {
        const INT N = *Count;
        if (N > 0 && McdClipNear(Out + (N - 1) * 3, U, V, AxisU, AxisV))
            return 0;
        if (N > 1 && McdClipNear(Out, U, V, AxisU, AxisV))
            return 1;
        Out[N * 3 + AxisU] = U;
        Out[N * 3 + AxisV] = V;
        ++*Count;
        return 0;
    }

    // pc (engine 0x105d0850): the cross product of two edges, the products not rounded before they are subtracted
    DOUBLE McdClipCross(FLOAT AU, FLOAT AV, FLOAT BU, FLOAT BV)
    {
        return static_cast<DOUBLE>(BV) * AU - static_cast<DOUBLE>(AV) * BU;
    }

    // 0x001e2ef0. whether P is inside or on the counterclockwise polygon, on the two kept axes.
    UBOOL McdClipInside(INT Count, const FLOAT* Poly, const FLOAT* P, INT Axis)
    {
        const INT U = (1 << Axis) & 3;
        const INT V = (1 << U) & 3;
        for (INT i = 0; i < Count; i++)
        {
            const FLOAT* A = Poly + i * 3;
            const FLOAT* B = Poly + (i + 1 < Count ? i + 1 : 0) * 3;
            const FLOAT PU = P[U] - A[U];
            const FLOAT PV = P[V] - A[V];
            const FLOAT EU = B[U] - A[U];
            const FLOAT EV = B[V] - A[V];
            if (McdClipCross(PU, PV, EU, EV) > 0.)
                return 0;
        }
        return 1;
    }

    // 0x001e2fd0. the overlap of the two polygons seen along the normal's longest axis, by O'Rourke's convex polygon
    // intersection; the points are then put back on the plane Normal . x = PlaneD. both polygons are sorted in place.
    void McdClipPolygons(const FLOAT* Normal, FLOAT PlaneD, INT Count1, FLOAT* P, INT Count2, FLOAT* Q, INT* Count, FLOAT* Out)
    {
        *Count = 0;
        const INT Axis = MeVector3MaxAbsAxis(Normal);
        McdClipSortPolygon(Count1, P, Axis);
        McdClipSortPolygon(Count2, Q, Axis);
        if (Count1 == 1 && McdClipInside(Count2, Q, P, Axis))
        {
            McdCopy(Out + (*Count)++ * 3, P);
            return;
        }
        if (Count2 == 1 && McdClipInside(Count1, P, Q, Axis))
            McdCopy(Out + (*Count)++ * 3, Q);
        if (Count1 <= 1 || Count2 <= 1)
            return;
        const INT U = (1 << Axis) & 3;
        const INT V = (1 << U) & 3;
        // the current edges run from P[A1] to P[A] and from Q[B1] to Q[B]
        INT A1 = 0;
        INT A = 1;
        INT B1 = 0;
        INT B = 1;
        // 1 after P's edge moved on, 2 after Q's
        INT Advanced = 0;
        // 1 while P's boundary is inside Q, 2 while Q's is inside P
        INT Inside = 0;
        FLOAT LastBHA = 0.f;
        FLOAT LastAHB = 0.f;
        UBOOL POutside = 0;
        UBOOL QOutside = 0;
        FLOAT EdgeP[2] = {};
        FLOAT EdgeQ[2] = {};
        const INT Total = Count1 + Count2;
        for (INT Step = 0; Step <= Total * 2; Step++)
        {
            const FLOAT* PA = P + A * 3;
            const FLOAT* PA1 = P + A1 * 3;
            const FLOAT* QB = Q + B * 3;
            const FLOAT* QB1 = Q + B1 * 3;
            if (Advanced != 2)
            {
                EdgeP[0] = PA[U] - PA1[U];
                EdgeP[1] = PA[V] - PA1[V];
            }
            if (Advanced != 1)
            {
                EdgeQ[0] = QB[U] - QB1[U];
                EdgeQ[1] = QB[V] - QB1[V];
            }
            const FLOAT Cross = static_cast<FLOAT>(McdClipCross(EdgeP[0], EdgeP[1], EdgeQ[0], EdgeQ[1]));
            // which side of P's edge Q[B] is on, and which side of Q's edge P[A] is on
            const FLOAT BHA = static_cast<FLOAT>(McdClipCross(EdgeP[0], EdgeP[1], QB[U] - PA1[U], QB[V] - PA1[V]));
            const FLOAT AHB = static_cast<FLOAT>(McdClipCross(EdgeQ[0], EdgeQ[1], PA[U] - QB1[U], PA[V] - QB1[V]));
            UBOOL Closed = 0;
            if (Advanced != 0 && !(static_cast<DOUBLE>(BHA) * LastBHA > 0. && static_cast<DOUBLE>(AHB) * LastAHB > 0.) && fabsf(Cross) >= 1e-6f)
            {
                const FLOAT DU = PA1[U] - QB1[U];
                const FLOAT DV = PA1[V] - QB1[V];
                const FLOAT Inv = 1.f / Cross;
                const FLOAT S = static_cast<FLOAT>(McdClipCross(EdgeQ[0], EdgeQ[1], DU, DV) * Inv);
                const FLOAT T = static_cast<FLOAT>(McdClipCross(EdgeP[0], EdgeP[1], DU, DV) * Inv);
                if (S > -1e-6f && S < 1.000001f && T > -1e-6f && T < 1.000001f)
                {
                    const FLOAT CrossU = static_cast<FLOAT>(static_cast<DOUBLE>(S) * EdgeP[0] + PA1[U]);
                    const FLOAT CrossV = static_cast<FLOAT>(static_cast<DOUBLE>(S) * EdgeP[1] + PA1[V]);
                    if (McdClipAddPoint(Count, Out, CrossU, CrossV, U, V))
                        break;
                    Inside = Cross < 0.f ? 1 : 2;
                }
            }
            if (Inside == 1)
            {
                if (AHB < 0.f && BHA > 0.f)
                    Inside = 2;
                else if (BHA < 0.f && AHB < 0.f)
                    Inside = 0;
            }
            else if (Inside == 2 && BHA < 0.f)
            {
                if (AHB > 0.f)
                    Inside = 1;
                else if (AHB < 0.f)
                    Inside = 0;
            }
            if (Cross <= 0.f)
                Advanced = AHB <= 0.f ? 1 : 2;
            else
                Advanced = BHA > 0.f ? 1 : 2;
            if (BHA == 0.f && AHB == 0.f)
                Advanced = (Inside == 1) + 1;
            if (Advanced == 1)
            {
                const INT Next = A + 1 < Count1 ? A + 1 : 0;
                A1 = A;
                A = Next;
                if (Inside == 1)
                    Closed = McdClipAddPoint(Count, Out, PA[U], PA[V], U, V);
            }
            else
            {
                const INT Next = B + 1 < Count2 ? B + 1 : 0;
                B1 = B;
                B = Next;
                if (Inside == 2)
                    Closed = McdClipAddPoint(Count, Out, QB[U], QB[V], U, V);
            }
            if (Closed)
                break;
            QOutside |= BHA < 0.f;
            POutside |= AHB < 0.f;
            // no crossing found: one polygon may hold the other
            if (*Count == 0 && Step > Total)
            {
                if (!POutside)
                {
                    *Count = Count1;
                    for (INT i = 0; i < Count1 * 3; i++)
                        Out[i] = P[i];
                }
                else if (!QOutside)
                {
                    *Count = Count2;
                    for (INT i = 0; i < Count2 * 3; i++)
                        Out[i] = Q[i];
                }
                break;
            }
            LastAHB = AHB;
            LastBHA = BHA;
        }
        for (INT i = 0; i < *Count; i++)
        {
            FLOAT* Point = Out + i * 3;
            Point[Axis] = static_cast<FLOAT>((PlaneD - static_cast<DOUBLE>(Normal[U]) * Point[U]
                - static_cast<DOUBLE>(Point[V]) * Normal[V]) / Normal[Axis]);
        }
    }

    // ------------------------------------------------------------------------------------------ tests

    // 0x001b50f0. the contacts: each shape's slice just past the gap, clipped against the other's. the slices start
    // one band outside and move in until one is found.
    void McdConvexContacts(McdConvexCache* Cache, McdIntersectResult* Result)
    {
        INT Start = 1;
        INT Count = 0;
        const FLOAT PlaneD = static_cast<FLOAT>(McdDot(Cache->Point, Cache->Normal));
        const FLOAT Band = static_cast<FLOAT>(static_cast<DOUBLE>(Cache->Instance1->Geometry->Framework->Scale) * 0.001f
            + fabs(Cache->Separation * 0.5));
        FLOAT Points[100][3];
        FLOAT* Clipped = Points[0];
        for (INT i = 1; i > -2; i--)
        {
            if (Start < -1 || Count != 0)
                break;
            INT Count1;
            McdConvexFeatures(Cache->Instance1, Cache->Normal,
                static_cast<FLOAT>(static_cast<DOUBLE>(i) * Band + Cache->Radius1 + PlaneD), 33, &Count1, Points[0]);
            if (Count1 == 0)
                continue;
            for (INT j = Start; j > -2; j--)
            {
                if (Count != 0)
                    break;
                INT Count2;
                McdConvexFeatures(Cache->Instance2, Cache->Normal,
                    static_cast<FLOAT>(static_cast<DOUBLE>(PlaneD) - Cache->Radius2 - static_cast<DOUBLE>(j) * Band), 50 - Count1,
                    &Count2, Points[Count1]);
                if (Count2 == 0)
                {
                    if (Start == j)
                        Start--;
                }
                else
                {
                    Clipped = Points[Count1 + Count2];
                    McdClipPolygons(Cache->Normal, PlaneD, Count1, Points[0], Count2, Points[Count1], &Count, Clipped);
                }
            }
        }
        if (Cache->Separation > 0.f)
            Cache->Separation = 0.f;
        if (Count < 1)
        {
            Result->ContactCount = 0;
            return;
        }
        INT i = 0;
        for (; i < Count && i < Result->ContactMaxCount; i++)
        {
            McdContact* Contact = &Result->Contacts[i];
            McdCopy(Contact->Normal, Cache->Normal);
            McdCopy(Contact->Position, Clipped + i * 3);
            Contact->Separation = Cache->Separation;
        }
        Result->ContactCount = i;
    }

    // 0x001b5040. tries the cached normal first: if the shapes are clearly apart along it, the test is done.
    UBOOL McdConvexWarmStart(McdModelPair* Pair, McdIntersectResult* Result)
    {
        McdConvexCache* Cache = static_cast<McdConvexCache*>(Pair->Cache);
        McdNormalize(Cache->Normal);
        Cache->Offset[0] = 0.f;
        Cache->Offset[1] = 0.f;
        Cache->Offset[2] = 0.f;
        McdGJKPoint Point;
        const DOUBLE WDot = McdGJKSupport(&Point, Cache->Normal, -1, Cache);
        Cache->Separation = static_cast<FLOAT>(WDot);
        if (WDot > static_cast<DOUBLE>(Cache->Tolerance) + Cache->Radius1 + Cache->Radius2)
        {
            McdCopy(Cache->Point, Point.B);
            McdAddScaled(Cache->Point, Cache->Separation * 0.5 + Cache->Radius2, Cache->Normal);
            Result->Touch = 0;
            return 0;
        }
        return 1;
    }

    // 0x001e4f50. a convex shape against a plane (the plane's z axis): the shape's points near the plane, then its
    // deepest point.
    INT McdConvexPlaneIntersect(McdModel* Plane, McdModel* Model, McdIntersectResult* Result)
    {
        const FLOAT* TM = Plane->Instance.TM;
        const FLOAT Normal[3] = { TM[8], TM[9], TM[10] };
        const FLOAT PlaneD = static_cast<FLOAT>(McdDot(Normal, TM + 12));
        const FLOAT Band = Plane->Instance.Geometry->Framework->Scale * 0.005f;
        McdGeometryInstance* Instance = &Model->Instance;
        const FLOAT Neg[3] = { Normal[0] * -1.f, Normal[1] * -1.f, Normal[2] * -1.f };
        FLOAT Deepest[3];
        McdConvexSupport(Instance, Neg, Deepest);
        const FLOAT Radius = McdConvexCoreRadius(Instance);
        // pc (engine 0x105d3010): neither side of the test is rounded
        const DOUBLE Tolerance = static_cast<DOUBLE>(Plane->Padding) + Model->Padding;
        Result->ContactCount = 0;
        McdCopy(Result->Normal, Normal);
        const DOUBLE Apart = McdDot(Deepest, Normal) - Radius - PlaneD;
        const FLOAT Separation = static_cast<FLOAT>(Apart);
        Result->Touch = Apart <= Tolerance;
        if (!Result->Touch)
            return 0;
        FLOAT Points[100][3];
        INT Count;
        McdConvexFeatures(Instance, Normal, static_cast<FLOAT>(static_cast<DOUBLE>(Radius) + Band + PlaneD), 100, &Count, Points[0]);
        const FLOAT ContactSeparation = Separation > 0.f ? 0.f : Separation;
        INT i = 0;
        for (; i < Count && i < Result->ContactMaxCount; i++)
        {
            McdContact* Contact = &Result->Contacts[i];
            McdCopy(Contact->Normal, Normal);
            McdCopy(Contact->Position, Points[i]);
            McdAddScaled(Contact->Position, -Radius, Normal);
            Contact->Separation = ContactSeparation;
        }
        // the deepest point goes in the slot after them, even when that is past ContactMaxCount
        McdContact* Contact = &Result->Contacts[i];
        McdCopy(Contact->Normal, Normal);
        McdCopy(Contact->Position, Deepest);
        McdAddScaled(Contact->Position, -Radius, Normal);
        Contact->Separation = ContactSeparation;
        Result->ContactCount = i + 1;
        return Result->Touch;
    }

    // 0x001b5300
    INT McdConvexTest(McdModelPair* Pair, McdIntersectResult* Result)
    {
        McdModel* Model1 = Pair->Model1;
        McdConvexCache* Cache = static_cast<McdConvexCache*>(Pair->Cache);
        if ((Model1->Instance.Geometry->TypeId & 0xff) == 3)
            return McdConvexPlaneIntersect(Model1, Pair->Model2, Result);
        if ((Pair->Model2->Instance.Geometry->TypeId & 0xff) == 3)
            return McdConvexPlaneIntersect(Pair->Model2, Model1, Result);
        McdConvexCache Local;
        if (!Cache)
        {
            Cache = &Local;
            McdConvexCacheInit(&Local, Pair);
        }
        else if (!McdConvexWarmStart(Pair, Result))
            return 0;
        McdGJKSimplex Simplex = {};
        McdConvexDistance(Cache, &Simplex);
        Result->Touch = Cache->Separation <= Cache->Tolerance;
        Result->ContactCount = 0;
        McdCopy(Result->Normal, Cache->Normal);
        if (Result->Touch && Result->ContactMaxCount > 0)
        {
            McdConvexContacts(Cache, Result);
            if (Result->ContactCount == 0)
            {
                McdContact* Contact = Result->Contacts;
                Result->ContactCount = 1;
                McdCopy(Contact->Normal, Cache->Normal);
                McdCopy(Contact->Position, Cache->Point);
                Contact->Separation = 0.f;
                Contact->Dims = 0;
            }
        }
        return Result->Touch;
    }

    // ------------------------------------------------------------------------------------------ segments

    // 0x001e5250. McdConvexMeshSupport on a bare hull.
    FLOAT McdConvexHullSupport(const McdConvexHull* Hull, const FLOAT* Dir, INT Start, FLOAT Stop, INT* Vertex)
    {
        const INT NumVertices = Hull->NumVertices;
        if (Start < 0 || Start >= NumVertices)
            Start = 0;
        auto Along = [Hull, Dir](INT i) {
            const FLOAT* P = Hull->Vertices[i].Position;
            return McdDotDown(P, Dir);
        };
        INT Best = Start;
        FLOAT BestAlong = static_cast<FLOAT>(Along(Best));
        INT Current = -1;
        for (INT Step = -2; Step < NumVertices; Step++)
        {
            if (Current == Best || BestAlong > Stop)
                break;
            const INT Previous = Current;
            Current = Best;
            const INT Count = McdConvexHullGetVertexEdgeCount(Hull, Current);
            for (INT i = 0; i < Count; i++)
            {
                const INT Neighbor = McdConvexHullGetVertexNeighbor(Hull, Current, i);
                if (Neighbor == Previous)
                    continue;
                const DOUBLE D = Along(Neighbor);
                if (D > BestAlong)
                {
                    Best = Neighbor;
                    BestAlong = static_cast<FLOAT>(D);
                }
            }
        }
        *Vertex = Best;
        return BestAlong;
    }

    const FLOAT* McdFaceVertex(const McdConvexHull* Hull, INT Face)
    {
        return Hull->Vertices[Hull->Edges[Hull->Faces[Face].FirstEdge].Tail].Position;
    }

    // 0x001e51c0. the plane's signed distance to the segment's end that reaches furthest against its normal, or to the
    // origin when the segment runs along it. that end's parameter goes to T. Sum is Axis . Normal.
    DOUBLE McdSegmentPlaneDepth(DOUBLE Sum, const FLOAT* Origin, FLOAT T0, FLOAT T1, const FLOAT* Vertex, const FLOAT* Normal,
        FLOAT* T)
    {
        const FLOAT Along = static_cast<FLOAT>(Sum);
        if (Sum > 2.5e-4f)
            *T = T0;
        else if (Along < -2.5e-4f)
            *T = T1;
        else
            *T = 0.f;
        const FLOAT D[3] = { Origin[0] - Vertex[0], Origin[1] - Vertex[1], Origin[2] - Vertex[2] };
        return static_cast<DOUBLE>(Along) * *T + McdDotDown(D, Normal);
    }

    // 0x001e5ad0. the hull feature P is nearest: 3 when P is inside (Feature 0), 2 a face, 1 an edge, 0 a vertex.
    INT McdConvexHullClassifyPoint(const McdConvexHull* Hull, const FLOAT* P, INT* Feature)
    {
        const McdConvexHullFace* Faces = Hull->Faces;
        INT Face = 0;
        // pc (engine 0x105d3c70): the greatest distance so far is kept as a float, except the first one's
        DOUBLE Best = McdDotDown(Faces[0].Normal, P) - McdDotDown(McdFaceVertex(Hull, 0), Faces[0].Normal);
        for (INT f = 1; f < Hull->NumFaces; f++)
        {
            const DOUBLE D = McdDotDown(Faces[f].Normal, P) - McdDotDown(McdFaceVertex(Hull, f), Faces[f].Normal);
            if (Best < D)
            {
                Face = f;
                Best = static_cast<FLOAT>(D);
            }
        }
        if (Best < 0.)
        {
            *Feature = 0;
            return 3;
        }
        // which of the face's edges P is furthest outside
        const FLOAT* N = Faces[Face].Normal;
        const INT FirstEdge = Faces[Face].FirstEdge;
        auto Outside = [Hull, N, P, FirstEdge](INT e) {
            const McdConvexHullEdge& E = Hull->Edges[e];
            const FLOAT* T = Hull->Vertices[E.Tail].Position;
            const FLOAT* H = Hull->Vertices[E.Head].Position;
            const FLOAT X = static_cast<FLOAT>((static_cast<DOUBLE>(H[0]) - T[0]) * E.InvLength);
            const DOUBLE Y = (static_cast<DOUBLE>(H[1]) - T[1]) * E.InvLength;
            const DOUBLE Z = static_cast<DOUBLE>(H[2] - T[2]) * E.InvLength;
            const FLOAT C0 = static_cast<FLOAT>(Y * N[2] - Z * N[1]);
            const DOUBLE C1 = Z * N[0] - static_cast<DOUBLE>(X) * N[2];
            const DOUBLE C2 = static_cast<DOUBLE>(X) * N[1] - Y * N[0];
            // the first edge's sum rounds one factor more than the others'
            return (static_cast<DOUBLE>(P[2]) - T[2]) * C2 + (static_cast<DOUBLE>(P[1]) - T[1]) * (e == FirstEdge ? static_cast<FLOAT>(C1) : C1)
                + (static_cast<DOUBLE>(P[0]) - T[0]) * C0;
        };
        INT Edge = FirstEdge;
        Best = Outside(Edge);
        for (INT e = Edge + 1; e < Faces[Face + 1].FirstEdge; e++)
        {
            const FLOAT D = static_cast<FLOAT>(Outside(e));
            if (Best < D)
            {
                Edge = e;
                Best = D;
            }
        }
        if (Best < 0.)
        {
            *Feature = Face;
            return 2;
        }
        const McdConvexHullEdge& E = Hull->Edges[Edge];
        const FLOAT* T = Hull->Vertices[E.Tail].Position;
        const FLOAT* H = Hull->Vertices[E.Head].Position;
        const DOUBLE D[3] = { static_cast<DOUBLE>(H[0]) - T[0], static_cast<DOUBLE>(H[1]) - T[1], static_cast<DOUBLE>(H[2]) - T[2] };
        const DOUBLE Along = (static_cast<DOUBLE>(P[2]) - T[2]) * D[2] + (static_cast<DOUBLE>(P[1]) - T[1]) * D[1]
            + (static_cast<DOUBLE>(P[0]) - T[0]) * D[0];
        if (Along <= 0.)
        {
            *Feature = E.Tail;
            return 0;
        }
        if (Along < D[2] * D[2] + D[1] * D[1] + D[0] * D[0])
        {
            *Feature = Edge;
            return 1;
        }
        *Feature = E.Head;
        return 0;
    }

    // the walk below keeps the segment's parameter T moving forward. each step either ends the walk (1), with the
    // closest point in Point and how much further the segment stays as close in Span, or moves to the next feature
    // (0). features: 0 a vertex, 1 an edge, 2 a face, 3 inside.
    // pc (engine 0x105d40f0, 0x105d42c0, 0x105d4700, 0x105d4a10): a sum is compared before it is rounded to a float
    // and kept as a float. ours does the same with doubles.

    // 0x001e5e20. at a vertex: moves to an edge out of it that the segment runs along.
    UBOOL McdSegmentHullVertex(const McdConvexHull* Hull, const FLOAT* Origin, const FLOAT* Axis, FLOAT T1, FLOAT* Point,
        FLOAT* T, FLOAT* Span, INT* Type, INT* Feature)
    {
        const McdConvexHullVertex& V = Hull->Vertices[*Feature];
        const FLOAT* P = V.Position;
        const FLOAT D[3] = { P[0] - Origin[0], P[1] - Origin[1], P[2] - Origin[2] };
        DOUBLE Num = McdDotSecondLast(D, Axis);
        if (Num + 2.5e-4f < *T)
        {
            McdCopy(Point, P);
            *Span = 0.f;
            return 1;
        }
        if (T1 < Num)
            Num = T1;
        DOUBLE Den = 1.;
        INT Best = -1;
        for (INT k = V.FirstEdge; k < Hull->Vertices[*Feature + 1].FirstEdge; k++)
        {
            const INT e = Hull->VertexEdges[k];
            const FLOAT* H = Hull->Vertices[Hull->Edges[e].Head].Position;
            const DOUBLE E[3] = { static_cast<DOUBLE>(H[0]) - P[0], static_cast<DOUBLE>(H[1]) - P[1], static_cast<DOUBLE>(H[2]) - P[2] };
            const DOUBLE Along = E[0] * Axis[0] + E[2] * Axis[2] + E[1] * Axis[1];
            if (Along < 2.5e-4f)
                continue;
            const DOUBLE Reach = E[2] * D[2] + E[1] * D[1] + E[0] * D[0];
            if ((Reach - 2.5e-4f) * Den < static_cast<FLOAT>(Along) * Num)
            {
                Best = e;
                Den = static_cast<FLOAT>(Along);
                Num = static_cast<FLOAT>(Reach);
            }
        }
        *T = static_cast<FLOAT>(Num / Den);
        if (Best >= 0)
        {
            *Feature = Best;
            *Type = 1;
            return 0;
        }
        McdCopy(Point, P);
        *Span = 0.f;
        return 1;
    }

    // 0x001e5ff0. on an edge: moves to one of its faces or ends when the segment turns off it.
    UBOOL McdSegmentHullEdge(const McdConvexHull* Hull, const FLOAT* Origin, const FLOAT* Axis, FLOAT T1, FLOAT* Point,
        FLOAT* T, FLOAT* Span, INT* Type, INT* Feature)
    {
        const McdConvexHullEdge& E = Hull->Edges[*Feature];
        const FLOAT* P = Hull->Vertices[E.Tail].Position;
        const FLOAT* H = Hull->Vertices[E.Head].Position;
        const DOUBLE Raw[3] = { static_cast<DOUBLE>(H[0]) - P[0], static_cast<DOUBLE>(H[1]) - P[1], static_cast<DOUBLE>(H[2]) - P[2] };
        const FLOAT RawZ = static_cast<FLOAT>(Raw[2]);
        const FLOAT RawSq = static_cast<FLOAT>(Raw[2] * RawZ + Raw[1] * Raw[1] + Raw[0] * Raw[0]);
        const FLOAT U[3] = { static_cast<FLOAT>(Raw[0] * E.InvLength), static_cast<FLOAT>(Raw[1] * E.InvLength), RawZ * E.InvLength };
        const FLOAT R[3] = { P[0] - Origin[0], P[1] - Origin[1], P[2] - Origin[2] };
        const DOUBLE AlongSum = McdDotDown(U, Axis);
        const FLOAT Along = static_cast<FLOAT>(AlongSum);
        const DOUBLE Det = 1. - AlongSum * Along;
        const FLOAT RU = static_cast<FLOAT>(McdDotDown(R, U));
        const UBOOL Parallel = Det <= 2.5e-4f;
        const FLOAT T0 = *T;
        INT Best = -1;
        INT NextType = 0;
        FLOAT Den = 1.f;
        DOUBLE Num = T1;
        if (!Parallel)
        {
            Num = (McdDotDown(R, Axis) - static_cast<DOUBLE>(RU) * Along) / Det;
            if (Num + 2.5e-4f < T0)
            {
                McdCopy(Point, P);
                McdAddScaled(Point, static_cast<DOUBLE>(T0) * Along - RU, U);
                *Span = 0.f;
                return 1;
            }
            if (T1 < Num)
                Num = T1;
            // leaving the edge over its neighbour face, then over its own face
            const FLOAT* NN = Hull->Faces[E.Neighbor].Normal;
            const DOUBLE C1[3] = { static_cast<DOUBLE>(U[1]) * NN[2] - static_cast<DOUBLE>(U[2]) * NN[1],
                static_cast<DOUBLE>(U[2]) * NN[0] - static_cast<DOUBLE>(U[0]) * NN[2],
                static_cast<DOUBLE>(U[0]) * NN[1] - static_cast<DOUBLE>(U[1]) * NN[0] };
            const DOUBLE Along1 = C1[2] * Axis[2] + C1[1] * Axis[1] + C1[0] * Axis[0];
            if (Along1 >= 2.5e-4f)
            {
                const DOUBLE Reach = C1[2] * R[2] + C1[1] * R[1] + C1[0] * R[0];
                if (Reach - 2.5e-4f < static_cast<FLOAT>(Along1) * Num)
                {
                    NextType = 2;
                    Best = E.Neighbor;
                    Den = static_cast<FLOAT>(Along1);
                    Num = static_cast<FLOAT>(Reach);
                }
            }
            const FLOAT* NF = Hull->Faces[E.Face].Normal;
            const DOUBLE C2[3] = { static_cast<DOUBLE>(U[2]) * NF[1] - static_cast<DOUBLE>(U[1]) * NF[2],
                static_cast<DOUBLE>(U[0]) * NF[2] - static_cast<DOUBLE>(U[2]) * NF[0],
                static_cast<DOUBLE>(U[1]) * NF[0] - static_cast<DOUBLE>(U[0]) * NF[1] };
            const DOUBLE Along2 = C2[2] * Axis[2] + C2[1] * Axis[1] + C2[0] * Axis[0];
            if (Along2 >= 2.5e-4f)
            {
                const DOUBLE Reach = C2[2] * R[2] + C2[1] * R[1] + C2[0] * R[0];
                if ((Reach - 2.5e-4f) * Den < static_cast<FLOAT>(Along2) * Num)
                {
                    Best = E.Face;
                    NextType = 2;
                    Den = static_cast<FLOAT>(Along2);
                    Num = static_cast<FLOAT>(Reach);
                }
            }
        }
        // or running off one of its ends
        if (Along <= 2.5e-4f)
        {
            if (Along < -2.5e-4f && static_cast<DOUBLE>(Den) * RU > Num * Along)
            {
                Num = -RU;
                Den = -Along;
                NextType = 0;
                Best = E.Tail;
            }
        }
        else
        {
            const DOUBLE Reach = static_cast<DOUBLE>(RawSq) * E.InvLength + RU;
            if (Num * Along > Reach * Den)
            {
                Num = static_cast<FLOAT>(Reach);
                Den = Along;
                NextType = 0;
                Best = E.Head;
            }
        }
        const DOUBLE Next = Num / Den;
        if (Parallel)
            *Span = static_cast<FLOAT>(Next - T0);
        else
        {
            *T = static_cast<FLOAT>(Next);
            if (Best >= 0)
            {
                *Feature = Best;
                *Type = NextType;
                return 0;
            }
            *Span = 0.f;
        }
        McdCopy(Point, P);
        McdAddScaled(Point, static_cast<DOUBLE>(Along) * *T - RU, U);
        return 1;
    }

    // 0x001e6430. over a face: moves to an edge it crosses or inside when the segment goes through the face.
    UBOOL McdSegmentHullFace(const McdConvexHull* Hull, const FLOAT* Origin, const FLOAT* Axis, FLOAT T1, FLOAT* Point,
        FLOAT* T, FLOAT* Span, INT* Type, INT* Feature)
    {
        const McdConvexHullFace& F = Hull->Faces[*Feature];
        const FLOAT* N = F.Normal;
        const FLOAT* V0 = McdFaceVertex(Hull, *Feature);
        const FLOAT T0 = *T;
        const FLOAT Along = static_cast<FLOAT>(McdDot(Axis, N));
        const FLOAT Offset = static_cast<FLOAT>((static_cast<DOUBLE>(V0[2]) - Origin[2]) * N[2]
            + (static_cast<DOUBLE>(V0[0]) - Origin[0]) * N[0] + (static_cast<DOUBLE>(V0[1]) - Origin[1]) * N[1]);
        if (Along > 2.5e-4f)
        {
            McdCopy(Point, Origin);
            McdAddScaled(Point, T0, Axis);
            McdAddScaled(Point, Offset - static_cast<DOUBLE>(T0) * Along, N);
            *Span = 0.f;
            return 1;
        }
        UBOOL Parallel = 0;
        INT Best = -1;
        INT NextType = 0;
        DOUBLE Num = T1;
        DOUBLE Den = 1.;
        if (Along < -2.5e-4f)
        {
            if (static_cast<DOUBLE>(Along) * T1 <= Offset)
            {
                // it reaches the face's plane: inside next, unless it leaves over an edge first
                NextType = 3;
                Num = -Offset;
                Best = 0;
                Den = -Along;
            }
        }
        else
            Parallel = 1;
        for (INT e = F.FirstEdge; e < Hull->Faces[*Feature + 1].FirstEdge; e++)
        {
            const McdConvexHullEdge& E = Hull->Edges[e];
            const FLOAT* Tail = Hull->Vertices[E.Tail].Position;
            const FLOAT* Head = Hull->Vertices[E.Head].Position;
            const DOUBLE D[3] = { static_cast<DOUBLE>(Head[0]) - Tail[0], static_cast<DOUBLE>(Head[1]) - Tail[1], static_cast<DOUBLE>(Head[2]) - Tail[2] };
            const FLOAT C0 = static_cast<FLOAT>(D[1] * N[2] - D[2] * N[1]);
            const FLOAT C1 = static_cast<FLOAT>(D[2] * N[0] - D[0] * N[2]);
            const DOUBLE C2 = D[0] * N[1] - D[1] * N[0];
            const DOUBLE EdgeAlong = C2 * Axis[2] + static_cast<DOUBLE>(C1) * Axis[1] + static_cast<DOUBLE>(C0) * Axis[0];
            if (EdgeAlong < 2.5e-4f)
                continue;
            const FLOAT Reach = static_cast<FLOAT>((static_cast<DOUBLE>(Tail[2]) - Origin[2]) * C2
                + (static_cast<DOUBLE>(Tail[1]) - Origin[1]) * C1 + (static_cast<DOUBLE>(Tail[0]) - Origin[0]) * C0);
            if (Reach * Den < static_cast<FLOAT>(EdgeAlong) * Num)
            {
                Best = e;
                NextType = 1;
                Den = static_cast<FLOAT>(EdgeAlong);
                Num = Reach;
            }
        }
        if (Parallel)
            *Span = static_cast<FLOAT>(Num / Den - T0);
        else
        {
            *T = static_cast<FLOAT>(Num / Den);
            if (Best >= 0)
            {
                *Feature = Best;
                *Type = NextType;
                return 0;
            }
            *Span = 0.f;
        }
        McdCopy(Point, Origin);
        McdAddScaled(Point, *T, Axis);
        McdAddScaled(Point, Offset - static_cast<DOUBLE>(Along) * *T, N);
        return 1;
    }

    // 0x001e6730. inside the hull: the point stays where the segment is, and the span runs to where it leaves.
    UBOOL McdSegmentHullInside(const McdConvexHull* Hull, const FLOAT* Origin, const FLOAT* Axis, FLOAT T1, FLOAT* Point,
        FLOAT* T, FLOAT* Span)
    {
        const FLOAT T0 = *T;
        DOUBLE Num = T1;
        DOUBLE Den = 1.;
        for (INT f = 0; f < Hull->NumFaces; f++)
        {
            const FLOAT* N = Hull->Faces[f].Normal;
            const DOUBLE Along = static_cast<DOUBLE>(Axis[0]) * N[0] + static_cast<DOUBLE>(N[2]) * Axis[2] + static_cast<DOUBLE>(Axis[1]) * N[1];
            if (Along < 2.5e-4f)
                continue;
            const FLOAT* V = McdFaceVertex(Hull, f);
            const DOUBLE Reach = (static_cast<DOUBLE>(V[2]) - Origin[2]) * N[2] + (static_cast<DOUBLE>(V[1]) - Origin[1]) * N[1]
                + (static_cast<DOUBLE>(V[0]) - Origin[0]) * N[0];
            if (Reach * Den < static_cast<FLOAT>(Along) * Num)
            {
                Den = static_cast<FLOAT>(Along);
                Num = static_cast<FLOAT>(Reach);
            }
        }
        McdCopy(Point, Origin);
        McdAddScaled(Point, T0, Axis);
        *Span = static_cast<FLOAT>(Num / Den - T0);
        return 1;
    }

    // 0x001e6820. walks the hull's features along the segment Origin + t * Axis, t in T0..T1, to the closest point of
    // the hull, at T on the segment. returns how far past T the segment stays as close.
    FLOAT McdSegmentHullClosest(const McdConvexHull* Hull, const FLOAT* Origin, const FLOAT* Axis, FLOAT T0, FLOAT T1,
        FLOAT* Point, FLOAT* T, INT* Type)
    {
        FLOAT Start[3];
        for (INT i = 0; i < 3; i++)
            Start[i] = static_cast<FLOAT>(static_cast<DOUBLE>(T0) * Axis[i] + Origin[i]);
        INT Feature;
        INT Kind = McdConvexHullClassifyPoint(Hull, Start, &Feature);
        *T = T0;
        FLOAT Span = T0;
        UBOOL Done;
        do
        {
            if (Kind & 2)
            {
                if (Kind & 1)
                    Done = McdSegmentHullInside(Hull, Origin, Axis, T1, Point, T, &Span);
                else
                    Done = McdSegmentHullFace(Hull, Origin, Axis, T1, Point, T, &Span, &Kind, &Feature);
            }
            else if (Kind & 1)
                Done = McdSegmentHullEdge(Hull, Origin, Axis, T1, Point, T, &Span, &Kind, &Feature);
            else
                Done = McdSegmentHullVertex(Hull, Origin, Axis, T1, Point, T, &Span, &Kind, &Feature);
        } while (!Done);
        *Type = Kind;
        return Span;
    }

    // 0x001e5390. the segment's least deep way out of the hull (negative while it is inside), over the hull's faces
    // and its edges against the segment. Normal gets the direction, T the segment's deepest point and Type the hull
    // feature: 2 a face, 1 an edge, 0 an edge's end.
    FLOAT McdSegmentHullPenetration(const FLOAT* Origin, const FLOAT* Axis, FLOAT T0, FLOAT T1, const McdConvexHull* Hull,
        FLOAT* Normal, FLOAT* T, INT* Type)
    {
        const McdConvexHullFace* Faces = Hull->Faces;
        INT Kind = 2;
        INT BestFace = 0;
        FLOAT Best = static_cast<FLOAT>(McdSegmentPlaneDepth(McdDotSecondLast(Axis, Faces[0].Normal), Origin, T0, T1,
            McdFaceVertex(Hull, 0), Faces[0].Normal, T));
        McdCopy(Normal, Faces[0].Normal);
        for (INT f = 1; f < Hull->NumFaces; f++)
        {
            FLOAT FaceT;
            const DOUBLE D = McdSegmentPlaneDepth(McdDotDown(Axis, Faces[f].Normal), Origin, T0, T1, McdFaceVertex(Hull, f),
                Faces[f].Normal, &FaceT);
            if (Best < D)
            {
                Best = static_cast<FLOAT>(D);
                *T = FaceT;
                BestFace = f;
            }
        }
        McdCopy(Normal, Faces[BestFace].Normal);
        for (INT e = 0; e < Hull->NumEdges; e++)
        {
            const McdConvexHullEdge& E = Hull->Edges[e];
            // each edge once
            if (E.Neighbor > E.Face)
                continue;
            const FLOAT* P = Hull->Vertices[E.Tail].Position;
            const FLOAT* H = Hull->Vertices[E.Head].Position;
            const FLOAT Raw[3] = { H[0] - P[0], H[1] - P[1], H[2] - P[2] };
            const FLOAT U[3] = { Raw[0] * E.InvLength, Raw[1] * E.InvLength, Raw[2] * E.InvLength };
            const FLOAT Length = static_cast<FLOAT>(((static_cast<DOUBLE>(H[2]) - P[2]) * Raw[2] + static_cast<DOUBLE>(Raw[1]) * Raw[1]
                + static_cast<DOUBLE>(Raw[0]) * Raw[0]) * E.InvLength);
            FLOAT S;
            FLOAT SegT;
            FLOAT Overlap;
            const UBOOL Crossing = McdSegmentSegmentClosest(P, U, 0.f, Length, Origin, Axis, T0, T1, &S, &SegT, &Overlap);
            FLOAT W[3];
            for (INT i = 0; i < 3; i++)
            {
                const FLOAT Place = static_cast<FLOAT>(static_cast<DOUBLE>(SegT) * Axis[i] + Origin[i]);
                // the third difference is the one that stays unrounded
                const DOUBLE Away = static_cast<DOUBLE>(Place) - P[i];
                W[i] = static_cast<FLOAT>(static_cast<DOUBLE>(U[i]) * -S + (i == 2 ? Away : static_cast<FLOAT>(Away)));
            }
            const FLOAT DistSq = static_cast<FLOAT>(McdDotDown(W, W));
            const FLOAT* NN = Faces[E.Neighbor].Normal;
            const FLOAT* NF = Faces[E.Face].Normal;
            const DOUBLE OutX = static_cast<DOUBLE>(NF[0]) + NN[0];
            const FLOAT Out[3] = { static_cast<FLOAT>(OutX), NN[1] + NF[1], NN[2] + NF[2] };
            auto Inward = [&Out, OutX, &W] {
                return static_cast<DOUBLE>(Out[2]) * W[2] + static_cast<DOUBLE>(Out[1]) * W[1] + OutX * W[0] < 0.;
            };
            if (!(DistSq > 2.5e-4f))
            {
                // too close for a direction: across both lines, or out between the faces when they are parallel
                McdCopy(W, Out);
                if (Crossing)
                {
                    const FLOAT Scale = static_cast<FLOAT>(1. / sqrt(static_cast<DOUBLE>(DistSq)));
                    const FLOAT Z = static_cast<FLOAT>(static_cast<DOUBLE>(U[0]) * Axis[1] - static_cast<DOUBLE>(U[1]) * Axis[0]);
                    W[0] = static_cast<FLOAT>((static_cast<DOUBLE>(U[1]) * Axis[2] - static_cast<DOUBLE>(U[2]) * Axis[1]) * Scale);
                    W[1] = static_cast<FLOAT>((static_cast<DOUBLE>(U[2]) * Axis[0] - static_cast<DOUBLE>(U[0]) * Axis[2]) * Scale);
                    W[2] = Z * Scale;
                    if (Inward())
                    {
                        W[1] = W[1] * -1.f;
                        W[2] = W[2] * -1.f;
                        W[0] = W[0] * -1.f;
                    }
                }
                // pc: a length that is not a number takes the unit x direction too
                if (!(McdNormalize(W) > 0.))
                {
                    W[0] = 1.f;
                    W[1] = 0.f;
                    W[2] = 0.f;
                }
            }
            else
            {
                const DOUBLE Scale = 1. / sqrt(static_cast<DOUBLE>(DistSq));
                for (INT i = 0; i < 3; i++)
                    W[i] = static_cast<FLOAT>(W[i] * Scale);
                if (Inward())
                {
                    W[0] = W[0] * -1.f;
                    W[1] = W[1] * -1.f;
                    W[2] = W[2] * -1.f;
                }
            }
            const DOUBLE WAlong = McdDotDown(W, Axis);
            const FLOAT Low = static_cast<FLOAT>((WAlong < 0. ? T1 : T0) * WAlong + static_cast<DOUBLE>(W[2]) * Origin[2]
                + static_cast<DOUBLE>(W[1]) * Origin[1] + static_cast<DOUBLE>(W[0]) * Origin[0]);
            INT Vertex;
            const DOUBLE Depth = Low - McdConvexHullSupport(Hull, W, -1, FLT_MAX, &Vertex);
            if (static_cast<DOUBLE>(Best) - 2.5e-4f < Depth)
            {
                Best = static_cast<FLOAT>(Depth);
                McdCopy(Normal, W);
                Kind = (S <= 0.f || Length <= S) ? 0 : 1;
                *T = SegT;
            }
        }
        *Type = Kind;
        return Best;
    }

    // ------------------------------------------------------------------------------------------ triangles

    // 0x001e5930. climbs the hull's edges to its top along N: 2 and the face when one faces N within Tolerance, 1 and
    // the edge when the top is level within Tolerance, else 0 and the vertex.
    INT McdConvexHullTopFeature(const McdConvexHull* Hull, const FLOAT* N, INT* Feature, FLOAT Tolerance)
    {
        const McdConvexHullEdge* Edges = Hull->Edges;
        INT Edge = Hull->Faces[0].FirstEdge;
        FLOAT Best;
        do
        {
            const INT Vertex = Edges[Edge].Head;
            const FLOAT* P = Hull->Vertices[Vertex].Position;
            INT k = Hull->Vertices[Vertex].FirstEdge;
            Edge = Hull->VertexEdges[k];
            auto Rise = [Hull, Edges, P, N](INT e) {
                const FLOAT* H = Hull->Vertices[Edges[e].Head].Position;
                return (static_cast<DOUBLE>(H[2]) - P[2]) * N[2] + (static_cast<DOUBLE>(H[1]) - P[1]) * N[1]
                    + (static_cast<DOUBLE>(H[0]) - P[0]) * N[0];
            };
            Best = static_cast<FLOAT>(Rise(Edge));
            for (k++; k < Hull->Vertices[Vertex + 1].FirstEdge; k++)
            {
                const INT e = Hull->VertexEdges[k];
                const DOUBLE D = Rise(e);
                if (static_cast<DOUBLE>(Best) - Tolerance < D)
                {
                    Edge = e;
                    Best = static_cast<FLOAT>(D);
                }
            }
        } while (Tolerance < Best);
        if (Best >= -Tolerance)
        {
            const INT Face = Edges[Edge].Neighbor;
            if (McdDotDown(N, Hull->Faces[Face].Normal) >= 1. - Tolerance)
            {
                *Feature = Face;
                return 2;
            }
            *Feature = Edge;
            return 1;
        }
        *Feature = Edges[Edge].Tail;
        return 0;
    }

    // 0x001b5bc0. McdConvexMeshSlice on a bare hull, in the hull's frame, from the hull's top along N.
    void McdConvexHullSlice(const McdConvexHull* Hull, const FLOAT* N, FLOAT D, INT Flags, INT Max, INT* Count, FLOAT* Out)
    {
        McdVertexSet Set;
        alignas(MeDictNode) BYTE Nodes[200 * sizeof(MeDictNode)];
        *Count = 0;
        INT Start;
        if (Max < 1 || McdConvexHullSupport(Hull, N, 0, FLT_MAX, &Start) < D)
            return;
        McdVertexSetInit(&Set, Nodes, 200, nullptr);
        McdVertexSetAdd(&Set, Start);
        while (Set.Head)
        {
            const INT Vertex = McdVertexSetPop(&Set);
            const FLOAT* P = Hull->Vertices[Vertex].Position;
            const FLOAT Dist = static_cast<FLOAT>(McdDotDown(N, P));
            if (Flags & 2)
            {
                McdCopy(Out + *Count * 3, P);
                if (++*Count == Max)
                    return;
            }
            const INT EdgeCount = McdConvexHullGetVertexEdgeCount(Hull, Vertex);
            for (INT i = 0; i < EdgeCount; i++)
            {
                const INT Neighbor = McdConvexHullGetVertexNeighbor(Hull, Vertex, i);
                const FLOAT* Q = Hull->Vertices[Neighbor].Position;
                const DOUBLE Along = McdDotDown(N, Q);
                const FLOAT NeighborDist = static_cast<FLOAT>(Along);
                if (Along >= D)
                {
                    McdVertexSetAdd(&Set, Neighbor);
                    continue;
                }
                if (!(Flags & 1))
                    continue;
                const DOUBLE Span = static_cast<DOUBLE>(Dist) - NeighborDist;
                const DOUBLE TQ = (static_cast<DOUBLE>(Dist) - D) / Span;
                const DOUBLE TP = (static_cast<DOUBLE>(D) - NeighborDist) / Span;
                FLOAT* Point = Out + *Count * 3;
                for (INT a = 0; a < 3; a++)
                    Point[a] = static_cast<FLOAT>(TP * P[a] + static_cast<FLOAT>(TQ * Q[a]));
                if (*Count != 0 && McdNearlyEqual3(Point, Point - 3))
                    continue;
                if (++*Count == Max)
                    return;
            }
        }
    }

    // 0x001b5ee0. one triangle against the hull, both in the hull's frame, the triangle's normal facing away from the
    // hull. the separating direction is the least deep of the triangle's normal and the hull's ways out past its three
    // edges. contacts come from the hull's slice by the triangle's plane well inside the triangle, and from the edges
    // the triangle marks in its flags (bits 2 to 4).
    void McdConvexHullTriangleIntersect(const McdUserTriangle* Tri, const McdConvexHull* Hull, FLOAT Fatness, const FLOAT* TM,
        FLOAT Padding, McdIntersectResult* Result)
    {
        const FLOAT* const* V = Tri->Vertices;
        const FLOAT* TriN = Tri->Normal;
        FLOAT Edges[3][3];
        for (INT i = 0; i < 3; i++)
        {
            const FLOAT* A = V[i];
            const FLOAT* B = V[i < 2 ? i + 1 : 0];
            for (INT a = 0; a < 3; a++)
                Edges[i][a] = B[a] - A[a];
        }
        const FLOAT PlaneD = static_cast<FLOAT>(McdDotDown(V[0], TriN) - Fatness);
        INT Vertex;
        // the separating plane is Normal . x = Offset
        FLOAT Offset = -McdConvexHullSupport(Hull, TriN, -1, FLT_MAX, &Vertex);
        const DOUBLE Gap0 = static_cast<DOUBLE>(Offset) + PlaneD;
        FLOAT Best = static_cast<FLOAT>(Gap0);
        if (Gap0 >= Padding)
            return;
        FLOAT Normal[3] = { TriN[0] * -1.f, TriN[1] * -1.f, TriN[2] * -1.f };
        for (INT i = 0; i < 3; i++)
        {
            FLOAT Dir[3];
            FLOAT T;
            INT Type;
            DOUBLE Depth = static_cast<DOUBLE>(McdSegmentHullPenetration(V[i], Edges[i], 0.f, 1.f, Hull, Dir, &T, &Type)) - Fatness;
            // a way out that turns into the triangle along the next edge is shortened by it
            DOUBLE Turn;
            // the original tests T > 0 || T < 1 here, which only fails when T is NaN
            if (!std::isnan(T))
                Turn = McdDotDown(Dir, Edges[(1 << i) & 3]);
            else if (McdDot(Dir, Edges[i]) >= 0.)
                Turn = -McdDotDown(Dir, Edges[(i + 2) % 3]);
            else
                Turn = McdDotDown(Dir, Edges[(1 << i) & 3]);
            if (Turn < 0.)
                Depth = Turn + Depth;
            if (Depth - Best > 2.5e-4f)
            {
                if (Depth >= Padding)
                    return;
                Best = static_cast<FLOAT>(Depth);
                Normal[0] = Dir[0] * -1.f;
                Normal[1] = Dir[1] * -1.f;
                Normal[2] = Dir[2] * -1.f;
                DOUBLE P[3];
                for (INT a = 0; a < 3; a++)
                    P[a] = static_cast<DOUBLE>(T) * Edges[i][a] + V[i][a];
                Offset = static_cast<FLOAT>(P[2] * Normal[2] + P[1] * Normal[1] + P[0] * Normal[0] + Depth);
            }
        }
        const INT First = Result->ContactCount;
        INT Feature;
        const INT TopType = McdConvexHullTopFeature(Hull, TriN, &Feature, Padding);
        // the xbox allocates the slice on the stack
        TArray<FLOAT> Slice;
        Slice.Add(Hull->NumVertices * 3);
        INT Count = 0;
        McdConvexHullSlice(Hull, TriN, PlaneD, 1, Hull->NumVertices, &Count, &Slice[0]);
        if (Count > 0)
        {
            const FLOAT Shift[3] = { Normal[0] * -Fatness, Normal[1] * -Fatness, Normal[2] * -Fatness };
            for (INT p = 0; p < Count; p++)
            {
                FLOAT* P = &Slice[p * 3];
                // only points inside every edge by more than the padding
                INT k = 0;
                for (; k < 3; k++)
                {
                    const FLOAT* E = Edges[k];
                    const DOUBLE R[3] = { static_cast<DOUBLE>(P[0]) - V[k][0], static_cast<DOUBLE>(P[1]) - V[k][1],
                        static_cast<DOUBLE>(P[2]) - V[k][2] };
                    const FLOAT C0 = static_cast<FLOAT>(R[1] * E[2] - R[2] * E[1]);
                    const FLOAT C1 = static_cast<FLOAT>(R[2] * E[0] - R[0] * E[2]);
                    const DOUBLE Side = (R[0] * E[1] - R[1] * E[0]) * TriN[2] + static_cast<DOUBLE>(C1) * TriN[1]
                        + static_cast<DOUBLE>(C0) * TriN[0];
                    if (Side > 0. || Side * Side < McdDotDown(E, E) * Padding * Padding)
                        break;
                }
                if (k != 3)
                    continue;
                P[0] = Shift[0] + P[0];
                P[1] = Shift[1] + P[1];
                P[2] = Shift[2] + P[2];
                McdResultAddContact(P, Normal, Best, 2, TopType, nullptr, 0.f, TM, Result);
            }
        }
        for (INT i = 0; i < 3; i++)
        {
            if (!((Tri->Flags >> (i + 2)) & 1))
                continue;
            FLOAT Dir[3] = { Edges[i][0], Edges[i][1], Edges[i][2] };
            const DOUBLE LengthSq = McdDot(Dir, Dir);
            FLOAT Length = 0.f;
            if (LengthSq > 0.)
            {
                Length = static_cast<FLOAT>(sqrt(LengthSq));
                const DOUBLE Scale = 1. / Length;
                for (INT a = 0; a < 3; a++)
                    Dir[a] = static_cast<FLOAT>(Dir[a] * Scale);
            }
            else
            {
                Dir[0] = 1.f;
                Dir[1] = 0.f;
                Dir[2] = 0.f;
            }
            FLOAT Closest[3];
            FLOAT T;
            INT Type;
            FLOAT Span = McdSegmentHullClosest(Hull, V[i], Dir, 0.f, Length, Closest, &T, &Type);
            const INT Dims = (T <= 0.f || T >= Length) ? 0 : 1;
            FLOAT P[3];
            McdCopy(P, V[i]);
            McdAddScaled(P, T, Dir);
            const DOUBLE Gap[3] = { static_cast<DOUBLE>(Closest[0]) - P[0], static_cast<DOUBLE>(Closest[1]) - P[1],
                static_cast<DOUBLE>(Closest[2]) - P[2] };
            if (Gap[0] * Gap[0] + Gap[2] * Gap[2] + Gap[1] * Gap[1] >= static_cast<DOUBLE>(Fatness) * Fatness + Padding)
                continue;
            if (T == 0.f)
            {
                McdAddScaled(P, Span, Dir);
                Span = 0.f;
            }
            const DOUBLE Gap0 = Offset - McdDotDown(P, Normal);
            const FLOAT Separation = static_cast<FLOAT>(Gap0);
            if (Gap0 < Padding)
                McdResultAddContact(P, Normal, Separation, Dims, Type, nullptr, 0.f, TM, Result);
            if (Span > 0.f)
            {
                const DOUBLE Gap1 = Separation - McdDotDown(Dir, Normal) * Span;
                if (Gap1 < Padding)
                {
                    McdAddScaled(P, Span, Dir);
                    McdResultAddContact(P, Normal, static_cast<FLOAT>(Gap1), Dims, Type, nullptr, 0.f, TM, Result);
                }
            }
        }
        for (INT c = First; c < Result->ContactCount; c++)
            Result->Contacts[c].Element2 = Tri->Data;
    }
}

// 0x001b3d80. the pool of caches is made on the first convex pair and lives until McdTerm.
void McdConvexHello(McdModelPair* Pair)
{
    McdFramework* Framework = Pair->Model1->Framework;
    if (Framework->ConvexCachePool.PoolType == 0)
        MePools.Init(&Framework->ConvexCachePool, 100, sizeof(McdConvexCache), 0x10);
    Pair->Cache = MePools.GetStruct(&Framework->ConvexCachePool);
    if (Pair->Cache)
        McdConvexCacheInit(static_cast<McdConvexCache*>(Pair->Cache), Pair);
}

// 0x001b3dd0
void McdConvexGoodbye(McdModelPair* Pair)
{
    if (Pair->Cache)
        MePools.PutStruct(&Pair->Model1->Framework->ConvexCachePool, Pair->Cache);
    Pair->Cache = nullptr;
}

// 0x001b5440
INT McdConvexIntersect(McdModelPair* Pair, McdIntersectResult* Result)
{
    return McdConvexTest(Pair, Result);
}

// 0x001b5460. a capsule (model 1) against a convex mesh (model 2), in the mesh's frame: the closest point of the hull
// to the capsule's segment, or the least deep way out when the segment is within padding of the hull.
INT McdSphylConvexMeshIntersect(McdModelPair* Pair, McdIntersectResult* Result)
{
    const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
    const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
    const FLOAT Padding1 = McdModelGetPadding(Pair->Model1);
    const FLOAT Padding = McdModelGetPadding(Pair->Model2) + Padding1;
    const McdSphyl* Sphyl = reinterpret_cast<McdSphyl*>(McdModelGetGeometry(Pair->Model1));
    const McdConvexMesh* Mesh = reinterpret_cast<McdConvexMesh*>(McdModelGetGeometry(Pair->Model2));
    const FLOAT* Axis = TM1 + 8;
    Result->ContactCount = 0;
    Result->Touch = 0;
    const FLOAT LocalAxis[3] = {
        static_cast<FLOAT>(McdDot(Axis, TM2)),
        static_cast<FLOAT>(McdDotSecondLast(Axis, TM2 + 4)),
        static_cast<FLOAT>(McdDotSecondLast(Axis, TM2 + 8)),
    };
    const DOUBLE D[3] = { static_cast<DOUBLE>(TM1[12]) - TM2[12], static_cast<DOUBLE>(TM1[13]) - TM2[13],
        static_cast<DOUBLE>(TM1[14]) - TM2[14] };
    const FLOAT Origin[3] = {
        static_cast<FLOAT>(D[0] * TM2[0] + D[2] * TM2[2] + D[1] * TM2[1]),
        static_cast<FLOAT>(D[0] * TM2[4] + D[2] * TM2[6] + D[1] * TM2[5]),
        static_cast<FLOAT>(D[2] * TM2[10] + D[1] * TM2[9] + D[0] * TM2[8]),
    };
    FLOAT Closest[3];
    FLOAT T;
    INT Type;
    const FLOAT Span = McdSegmentHullClosest(&Mesh->Hull, Origin, LocalAxis, -Sphyl->HalfHeight, Sphyl->HalfHeight, Closest,
        &T, &Type);
    // pc (engine 0x105cf000): the third component of the segment's point is rounded before the hull's is taken from it,
    // and its square is the unrounded difference by the rounded one
    const DOUBLE NormalZ = static_cast<DOUBLE>(static_cast<FLOAT>(static_cast<DOUBLE>(LocalAxis[2]) * T + Origin[2])) - Closest[2];
    const FLOAT RoundZ = static_cast<FLOAT>(NormalZ);
    FLOAT Normal[3] = { static_cast<FLOAT>(static_cast<DOUBLE>(LocalAxis[0]) * T + Origin[0] - Closest[0]),
        static_cast<FLOAT>(static_cast<DOUBLE>(LocalAxis[1]) * T + Origin[1] - Closest[1]), RoundZ };
    DOUBLE Dist = NormalZ * RoundZ + static_cast<DOUBLE>(Normal[1]) * Normal[1] + static_cast<DOUBLE>(Normal[0]) * Normal[0];
    if (!(Dist > static_cast<DOUBLE>(Padding) * Padding))
        Dist = McdSegmentHullPenetration(Origin, LocalAxis, -Sphyl->HalfHeight, Sphyl->HalfHeight, &Mesh->Hull, Normal, &T, &Type);
    else
    {
        const DOUBLE Inverse = 1. / sqrt(Dist);
        const FLOAT Scale = static_cast<FLOAT>(Inverse);
        Dist = Inverse * Dist;
        Normal[0] = Normal[0] * Scale;
        Normal[1] = Normal[1] * Scale;
        Normal[2] = Normal[2] * Scale;
    }
    const DOUBLE Separation = Dist - (static_cast<DOUBLE>(Sphyl->Radius) + Mesh->Fatness);
    if (Separation < Padding)
    {
        McdAddScaled(Closest, Mesh->Fatness, Normal);
        Result->Normal[0] = 0.f;
        Result->Normal[1] = 0.f;
        Result->Normal[2] = 0.f;
        McdResultAddContact(Closest, Normal, static_cast<FLOAT>(Separation), 3, Type, Axis, Span, TM2, Result);
    }
    return Result->Touch;
}

// 0x001b66e0. a convex mesh (model 1) against a triangle list (model 2): each triangle near the mesh's bounding sphere
// is tested in the mesh's frame, turned to face away from the mesh unless it is two sided and the mesh's centre is
// behind it.
INT McdConvexMeshTriangleListIntersect(McdModelPair* Pair, McdIntersectResult* Result)
{
    const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
    const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
    const FLOAT Padding1 = McdModelGetPadding(Pair->Model1);
    const FLOAT Padding = McdModelGetPadding(Pair->Model2) + Padding1;
    McdConvexMesh* Mesh = reinterpret_cast<McdConvexMesh*>(McdModelGetGeometry(Pair->Model1));
    McdTriangleList* List = reinterpret_cast<McdTriangleList*>(McdModelGetGeometry(Pair->Model2));
    Result->ContactCount = 0;
    Result->Touch = 0;
    // the list's frame in the mesh's: R[i][j] is the mesh's axis i . the list's axis j
    FLOAT R[3][3];
    for (INT i = 0; i < 3; i++)
        for (INT j = 0; j < 3; j++)
            R[i][j] = static_cast<FLOAT>(i + 2 * j == 2 ? McdDotSecondLast(TM2 + j * 4, TM1 + i * 4) : McdDotDown(TM2 + j * 4, TM1 + i * 4));
    const DOUBLE D[3] = { static_cast<DOUBLE>(TM2[12]) - TM1[12], static_cast<DOUBLE>(TM2[13]) - TM1[13],
        static_cast<DOUBLE>(TM2[14]) - TM1[14] };
    const FLOAT Offset[3] = {
        static_cast<FLOAT>(D[0] * TM1[0] + D[2] * TM1[2] + D[1] * TM1[1]),
        static_cast<FLOAT>(D[0] * TM1[4] + D[2] * TM1[6] + D[1] * TM1[5]),
        static_cast<FLOAT>(D[2] * TM1[10] + D[1] * TM1[9] + D[0] * TM1[8]),
    };
    // Down picks the components whose sum starts from the third product (it only moves the last bit)
    auto ToMesh = [&R, &Offset](FLOAT* Out, const FLOAT* In, INT Down) {
        for (INT i = 0; i < 3; i++)
            Out[i] = static_cast<FLOAT>(((Down >> i) & 1 ? McdDotDown(R[i], In) : McdDotSecondLast(R[i], In)) + Offset[i]);
    };
    FLOAT Center[3];
    FLOAT Radius;
    McdConvexMeshGetBSphere(Mesh, Center, &Radius);
    const DOUBLE C[3] = { static_cast<DOUBLE>(Center[0]) - Offset[0], static_cast<DOUBLE>(Center[1]) - Offset[1],
        static_cast<DOUBLE>(Center[2]) - Offset[2] };
    FLOAT LocalCenter[3];
    for (INT j = 0; j < 3; j++)
        LocalCenter[j] = static_cast<FLOAT>(R[2][j] * C[2] + R[1][j] * C[1] + R[0][j] * C[0]);
    // the xbox allocates the triangles on the stack
    TArray<McdUserTriangle> Triangles;
    Triangles.Add(List->MaxTriangles);
    List->Triangles = &Triangles[0];
    const INT Count = List->Generator(Pair, List->Triangles, LocalCenter, Radius, List->MaxTriangles);
    if (Count == 0)
        return 0;
    Result->Normal[0] = 0.f;
    Result->Normal[1] = 0.f;
    Result->Normal[2] = 0.f;
    // port: the hull's box, grown by the farthest a contact is taken from; a triangle outside it has none, and the
    // full test costs far more than this one
    const FLOAT Grow = sqrtf(Mesh->Fatness * Mesh->Fatness + (Padding > 0.f ? Padding : 0.f)) + Mesh->Fatness + 0.001f;
    FLOAT Low[3] = { FLT_MAX, FLT_MAX, FLT_MAX };
    FLOAT High[3] = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
    for (INT v = 0; v < Mesh->Hull.NumVertices; v++)
    {
        const FLOAT* P = Mesh->Hull.Vertices[v].Position;
        for (INT i = 0; i < 3; i++)
        {
            Low[i] = P[i] < Low[i] ? P[i] : Low[i];
            High[i] = P[i] > High[i] ? P[i] : High[i];
        }
    }
    for (INT t = 0; t < Count; t++)
    {
        const McdUserTriangle& In = List->Triangles[t];
        FLOAT N[3];
        FLOAT V0[3];
        FLOAT V1[3];
        FLOAT V2[3];
        McdUserTriangle Tri;
        Tri.Vertices[0] = V0;
        Tri.Vertices[1] = V1;
        Tri.Vertices[2] = V2;
        Tri.Normal = N;
        Tri.Data = In.Data;
        Tri.Flags = In.Flags;
        N[0] = static_cast<FLOAT>(McdDotSecondLast(R[0], In.Normal));
        N[1] = static_cast<FLOAT>(McdDotSecondLast(R[1], In.Normal));
        N[2] = static_cast<FLOAT>(McdDotDown(R[2], In.Normal));
        ToMesh(V0, In.Vertices[0], 0);
        if (!(In.Flags & 2)
            || (static_cast<DOUBLE>(Center[2]) - V0[2]) * N[2] + (static_cast<DOUBLE>(Center[1]) - V0[1]) * N[1]
                    + (static_cast<DOUBLE>(Center[0]) - V0[0]) * N[0]
                >= 0.)
        {
            // reversed, so that the normal faces away from the mesh; the flags of the first and last edges swap too
            ToMesh(V2, In.Vertices[1], 4);
            ToMesh(V1, In.Vertices[2], 0);
            N[0] = N[0] * -1.f;
            N[1] = N[1] * -1.f;
            N[2] = N[2] * -1.f;
            Tri.Flags = (Tri.Flags & ~0x14) | ((In.Flags >> 2) & 4) | ((In.Flags & 4) << 2);
        }
        else
        {
            ToMesh(V1, In.Vertices[1], 1);
            ToMesh(V2, In.Vertices[2], 1);
        }
        UBOOL bOutside = 0;
        for (INT i = 0; i < 3 && !bOutside; i++)
            bOutside = (V0[i] > High[i] + Grow && V1[i] > High[i] + Grow && V2[i] > High[i] + Grow)
                || (V0[i] < Low[i] - Grow && V1[i] < Low[i] - Grow && V2[i] < Low[i] - Grow);
        if (bOutside)
            continue;
        McdConvexHullTriangleIntersect(&Tri, &Mesh->Hull, Mesh->Fatness, TM1, Padding, Result);
    }
    const DOUBLE LengthSq = McdDotDown(Result->Normal, Result->Normal);
    if (LengthSq <= 1.44e-14f)
        return Result->Touch;
    const DOUBLE Scale = 1. / sqrt(LengthSq);
    for (INT i = 0; i < 3; i++)
        Result->Normal[i] = static_cast<FLOAT>(Scale * Result->Normal[i]);
    return Result->Touch;
}
