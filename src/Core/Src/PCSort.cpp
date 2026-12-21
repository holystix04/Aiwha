#include "PCSort.h"

#include <utility>

// pc (qsort of the game's msvcr71.dll). written from what the routine does with its items, as read in the dll and seen by
// running it: which items it compares, which it swaps, and where it splits. only the order within a part can matter,
// not which part is sorted first, so that is ours.
namespace
{
    // a part this short is finished by moving its greatest item to the end again and again
    constexpr ptrdiff_t ShortPart = 8;

    struct FPCSorter
    {
        unsigned char* Items;
        size_t Width;
        int (*CompareFn)(const void* A, const void* B);

        int Compare(ptrdiff_t A, ptrdiff_t B) const { return CompareFn(Items + A * Width, Items + B * Width); }

        void Swap(ptrdiff_t A, ptrdiff_t B) const
        {
            if (A == B)
                return;
            unsigned char* X = Items + A * Width;
            unsigned char* Y = Items + B * Width;
            for (size_t i = 0; i < Width; i++)
                std::swap(X[i], Y[i]);
        }

        // of several greatest items the first one goes to the end
        void SortShort(ptrdiff_t First, ptrdiff_t Last) const
        {
            for (; Last > First; Last--)
            {
                ptrdiff_t Greatest = First;
                for (ptrdiff_t i = First + 1; i <= Last; i++)
                {
                    if (Compare(i, Greatest) > 0)
                        Greatest = i;
                }
                Swap(Greatest, Last);
            }
        }

        // splits First to Last round the middle one of its first, middle and last items. afterwards what is left to sort
        // is First to LowEnd and HighStart to Last; the items between equal the pivot.
        void Split(ptrdiff_t First, ptrdiff_t Last, ptrdiff_t& LowEnd, ptrdiff_t& HighStart) const
        {
            // the pivot stays among the items, so its place changes when it is swapped
            ptrdiff_t Pivot = First + (Last - First + 1) / 2;
            if (Compare(First, Pivot) > 0)
                Swap(First, Pivot);
            if (Compare(First, Last) > 0)
                Swap(First, Last);
            if (Compare(Pivot, Last) > 0)
                Swap(Pivot, Last);

            // items equal to the pivot are passed over on the way up and on the way down
            ptrdiff_t Up = First;
            ptrdiff_t Down = Last;
            for (;;)
            {
                do
                    Up++;
                while (Up <= Last && (Up == Pivot || Compare(Up, Pivot) <= 0));
                do
                    Down--;
                while (Down > Pivot && Compare(Down, Pivot) > 0);
                if (Up > Down)
                    break;
                Swap(Up, Down);
                if (Down == Pivot)
                    Pivot = Up;
            }

            // the lower part ends before the items equal to the pivot that stand at its end
            ptrdiff_t End = Down;
            while (End > First && (End == Pivot || Compare(End, Pivot) == 0))
                End--;
            LowEnd = End;
            HighStart = Up;
        }

        void SortPart(ptrdiff_t First, ptrdiff_t Last) const
        {
            while (Last - First + 1 > ShortPart)
            {
                ptrdiff_t LowEnd, HighStart;
                Split(First, Last, LowEnd, HighStart);
                // the shorter part by a call, the longer one here, so the calls stay few deep
                if (LowEnd - First < Last - HighStart)
                {
                    SortPart(First, LowEnd);
                    First = HighStart;
                }
                else
                {
                    SortPart(HighStart, Last);
                    Last = LowEnd;
                }
            }
            SortShort(First, Last);
        }
    };
}

void PCQsort(void* Items, size_t Count, size_t Width, int (*Compare)(const void* A, const void* B))
{
    if (Count < 2 || !Width)
        return;
    FPCSorter{ static_cast<unsigned char*>(Items), Width, Compare }.SortPart(0, static_cast<ptrdiff_t>(Count) - 1);
}
