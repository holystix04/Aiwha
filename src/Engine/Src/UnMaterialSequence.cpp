#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include "UnRender.h"

// 0x0002c8b2
void UModifier::PreSetMaterial(FLOAT TimeSeconds)
{
    if (Material)
        Material->CheckFallback()->PreSetMaterial(TimeSeconds);
}

// 0x000a0150. a fading item shows a shared combiner of the previous item and this one, masked by a constant color.
void UMaterialSequence::PreSetMaterial(FLOAT TimeSeconds)
{
    static UConstantColor* FadeColor = nullptr;
    static UCombiner* FadeCombiner = nullptr;

    if (!Paused)
    {
        if (LastTime <= TimeSeconds)
        {
            if (0.f < LastTime)
                CurrentTime += TimeSeconds - LastTime;
        }
        else
        {
            LastTime = 0.f;
            CurrentTime = 0.f;
        }
        LastTime = TimeSeconds;

        // both builds take whole loops off rounding down (cvtss2si with the round-down mode), so the
        // time left stays in [0, TotalTime]
        if (Loop && 0.f < TotalTime && TotalTime < CurrentTime)
        {
            CurrentTime -= appFloor(CurrentTime / TotalTime) * TotalTime;
            while (TotalTime < CurrentTime)
                CurrentTime -= TotalTime;
        }

        const INT Count = SequenceItems.Num();
        FLOAT Start = 0.f;
        for (INT i = 0; i < Count; i++)
        {
            const FLOAT End = Start + SequenceItems[i].Time;
            if (Start <= CurrentTime && (CurrentTime < End || (!Loop && i == Count - 1)))
            {
                FMaterialSequenceItem& Item = SequenceItems[i];
                if (Item.Action == 0 || (Item.Action == 1 && Start + Item.Time <= CurrentTime))
                {
                    Material = Item.Material;
                }
                else if (Item.Action == 1)
                {
                    if (!FadeColor)
                    {
                        FadeColor = static_cast<UConstantColor*>(UObject::StaticConstructObject(UConstantColor::StaticClass()));
                        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&FadeColor));
                    }
                    if (!FadeCombiner)
                    {
                        FadeCombiner = static_cast<UCombiner*>(UObject::StaticConstructObject(UCombiner::StaticClass()));
                        GGlobalTempObjects->AddGlobalObject(reinterpret_cast<UObject**>(&FadeCombiner));
                        FadeCombiner->Mask = FadeColor;
                        FadeCombiner->CombineOperation = 5;
                    }
                    INT Fade = appRound(((CurrentTime - Start) / Item.Time) * 255.f);
                    if (Fade < 0)
                        Fade = 0;
                    else if (Fade > 0xfe)
                        Fade = 0xff;
                    FadeColor->Color = FColor(255, 255, 255, static_cast<BYTE>(Fade));

                    INT Previous = i - 1;
                    if (Previous < 0)
                        Previous = Count - 1;
                    FadeCombiner->Material1 = SequenceItems[Previous].Material;
                    FadeCombiner->Material2 = Item.Material;
                    Material = FadeCombiner;
                }
                break;
            }
            Start = End;
        }
    }
    UModifier::PreSetMaterial(TimeSeconds);
}
