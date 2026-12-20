#include "EngineClasses.h"

// 0x001169a6, pc (engine 0x104926e0). unlike an actor's there is no root motion default and no early out for an
// unseen rotating mover: only its rotation stops, and only for a mover marked bNoAIRelevance.
void AMover::performPhysics(FLOAT DeltaSeconds)
{
    FPortZone PortZone(PZ_Physics);
    switch (Physics)
    {
    case 2:
        physFalling(DeltaSeconds, 0);
        break;
    case 6:
        physProjectile(DeltaSeconds, 0);
        break;
    case 8:
        physMovingBrush(DeltaSeconds);
        break;
    case 10:
        physTrailer(DeltaSeconds);
        break;
    case 13:
        physKarma(DeltaSeconds);
        break;
    case 14:
        physKarmaRagDoll(DeltaSeconds);
        break;
    default:
        break;
    }

    if (bOnlyDirtyReplication && Physics != 5 && Physics != 8 && Physics != 0)
        bNetDirty = 1;

    if (!RotationRate.IsZero() && !bInterpolating
        && (Physics != 5 || !bNoAIRelevance || Level->TimeSeconds - LastRenderTime < 2.f))
        physicsRotation(DeltaSeconds);

    if (PendingTouch)
    {
        PendingTouch->eventPostTouch(this);
        AActor* Other = PendingTouch;
        PendingTouch = Other->PendingTouch;
        Other->PendingTouch = nullptr;
    }
}

// 0x000df0cc. CT's name.
void AMover::physMovingBrush(FLOAT DeltaTime)
{
    const FVector OldLocation = Location;
    const FLOAT OneOverDelta = 1.f / DeltaTime;
    const INT Key = Clamp<INT>(KeyNum, 0, 24);

    if (bInterpolating)
    {
        for (INT i = 0; i < AntiPortals.Num(); i++)
            if (AntiPortals[i]->DrawType != 0)
                AntiPortals[i]->SetDrawType(0);

        while (bInterpolating && DeltaTime > 0.f)
        {
            FLOAT NewAlpha = PhysAlpha + PhysRate * DeltaTime;
            if (NewAlpha > 1.f)
            {
                DeltaTime *= (NewAlpha - 1.f) / (NewAlpha - PhysAlpha);
                NewAlpha = 1.f;
            }
            else
                DeltaTime = 0.f;

            FLOAT Alpha = NewAlpha;
            if (MoverGlideType == 1)
                Alpha = 3.f * NewAlpha * NewAlpha - 2.f * NewAlpha * NewAlpha * NewAlpha;

            const FVector NewLocation = OldPos + (BasePos + KeyPos[Key] - OldPos) * Alpha;
            const FRotator NewRotation = OldRot + (BaseRot + KeyRot[Key] - OldRot) * Alpha;

            FCheckResult Hit(1.f);
            if (XLevel->MoveActor(this, NewLocation - Location, NewRotation, Hit))
            {
                PhysAlpha = NewAlpha;
                if (NewAlpha == 1.f)
                {
                    bInterpolating = 0;
                    static FName NAME_KeyFrameReached(TEXT("KeyFrameReached"), FNAME_Intrinsic);
                    ProcessEvent(FindFunctionChecked(NAME_KeyFrameReached), nullptr);
                    if (Key == 0)
                        for (INT i = 0; i < AntiPortals.Num(); i++)
                            if (AntiPortals[i]->DrawType != 11)
                                AntiPortals[i]->SetDrawType(11);
                }
            }
        }
    }

    Velocity = (Location - OldLocation) * OneOverDelta;
}
