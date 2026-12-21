#include "Core.h"
#include "Karma.h"

namespace
{
    struct FSort
    {
        BYTE* Base;
        INT   Width;
        INT (*Compare)(const void*, const void*);

        INT Order(INT A, INT B) const
        {
            return Compare(Base + A * Width, Base + B * Width);
        }

        void Swap(INT A, INT B) const
        {
            if (A == B)
                return;
            BYTE* P = Base + A * Width;
            BYTE* Q = Base + B * Width;
            for (INT i = 0; i < Width; i++)
                Exchange(P[i], Q[i]);
        }

        // sorts First up to and including Last
        void Range(INT First, INT Last) const
        {
            while (First < Last)
            {
                const INT Count = Last - First + 1;
                if (Count <= 8)
                {
                    // the largest goes to the end, the first of equal ones
                    for (; Last > First; Last--)
                    {
                        INT Largest = First;
                        for (INT i = First + 1; i <= Last; i++)
                            if (Order(i, Largest) > 0)
                                Largest = i;
                        Swap(Largest, Last);
                    }
                    return;
                }

                INT Middle = First + Count / 2;
                if (Order(First, Middle) > 0)
                    Swap(First, Middle);
                if (Order(First, Last) > 0)
                    Swap(First, Last);
                if (Order(Middle, Last) > 0)
                    Swap(Middle, Last);

                INT Low = First;
                INT High = Last;
                for (;;)
                {
                    if (Middle > Low)
                    {
                        do
                            Low++;
                        while (Low < Middle && Order(Low, Middle) <= 0);
                    }
                    if (Middle <= Low)
                    {
                        do
                            Low++;
                        while (Low <= Last && Order(Low, Middle) <= 0);
                    }
                    do
                        High--;
                    while (High > Middle && Order(High, Middle) > 0);
                    if (High < Low)
                        break;
                    Swap(Low, High);
                    if (Middle == High)
                        Middle = Low;
                }

                // what equals the middle and stands beside it is in place already
                High++;
                if (Middle < High)
                {
                    do
                        High--;
                    while (High > Middle && Order(High, Middle) == 0);
                }
                if (Middle >= High)
                {
                    do
                        High--;
                    while (High > First && Order(High, Middle) == 0);
                }

                // the shorter side here, the longer one in the next round
                if (High - First < Last - Low)
                {
                    Range(First, High);
                    First = Low;
                }
                else
                {
                    Range(Low, Last);
                    Last = High;
                }
            }
        }
    };
}

// port: the c library's qsort leaves equal elements in an order of its own, and karma's results hang on it (the order qhull
// merges facets in, and with it the edges of a hull). this one leaves them as the pc's runtime (msvcr71.dll) does.
void MeSort(void* Base, INT Count, INT Width, INT (*Compare)(const void*, const void*))
{
    const FSort Sort = { static_cast<BYTE*>(Base), Width, Compare };
    Sort.Range(0, Count - 1);
}
