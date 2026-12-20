// engine functions the game code needs that the port's engine does not have yet: inline copies, or stubs that
// mark the call as not decompiled. each names the engine function it stands for.
#pragma once

#include "CTGameClasses.h"
#include "UnEngineGlobals.h"
#include "UnPath.h"

namespace CTGame
{
    // ASquad 0x002081ad (name invented).
    inline void SetCombatRole(ASquad* Squad, const APawn* Member, BYTE Role)
    {
        // faithful: no test for a pawn outside the squad (index -1)
        Squad->SquadMembers[Squad->GetMemberIndex(Member)].CombatRole = Role;
    }

    // APawn::GetWeaponRotation 0x002081ce, the script event.
    inline FRotator PawnWeaponRotation(APawn* P)
    {
        static FName NAME_GetWeaponRotation(TEXT("GetWeaponRotation"), FNAME_Intrinsic);
        struct { FRotator ReturnValue; } Parms{FRotator(0, 0, 0)};
        P->ProcessEvent(P->FindFunctionChecked(NAME_GetWeaponRotation), &Parms);
        return Parms.ReturnValue;
    }

    // AInventory::WeaponChangeClass script function, a CTGame copy at 0x002248f5.
    inline AWeapon* WeaponChangeClass(AInventory* Inventory, UClass* Class)
    {
        static FName NAME_WeaponChangeClass(TEXT("WeaponChangeClass"), FNAME_Intrinsic);
        struct { UClass* Class; AWeapon* ReturnValue; } Parms{Class, nullptr};
        Inventory->ProcessEvent(Inventory->FindFunctionChecked(NAME_WeaponChangeClass), &Parms);
        return Parms.ReturnValue;
    }

    // 0x00206fe9. CT's name. nothing for a stimulus marked for a live instigator once that instigator is gone.
    inline FLOAT StimulusPriority(const UStimulus* Stimulus, UBOOL bHostile)
    {
        const UStimulus::StimulusParams& P = UStimulus::Params[Stimulus->StimType];
        if ((P.Flags & 4) && (!Stimulus->Instigator || Stimulus->Instigator->bDeleteMe || Stimulus->Instigator->IsDead()))
            return 0.f;
        return bHostile ? P.Unknown10 : P.Unknown14;
    }

    // 0x00217f56. the pawn's script event.
    inline void PlaySpottedCue(APawn* P, AActor* Seen)
    {
        static FName NAME_PlaySpottedCue(TEXT("PlaySpottedCue"), FNAME_Intrinsic);
        struct { AActor* Seen; } Parms = { Seen };
        P->ProcessEvent(P->FindFunctionChecked(NAME_PlaySpottedCue), &Parms);
    }

    // AWeapon::ServerFire event, a CTGame copy at 0x00206eff.
    inline void WeaponServerFire(AWeapon* W)
    {
        static FName NAME_ServerFire(TEXT("ServerFire"), FNAME_Intrinsic);
        W->ProcessEvent(W->FindFunctionChecked(NAME_ServerFire), nullptr);
    }

    // AHUD::AddCriticalMessage event, a CTGame copy at 0x00205025.
    inline void HUDAddCriticalMessage(AHUD* HUD, const FString& Message, FLOAT Duration, FColor TextColor)
    {
        static FName NAME_AddCriticalMessage(TEXT("AddCriticalMessage"), FNAME_Intrinsic);
        struct
        {
            FString Message;
            FLOAT Duration;
            FColor TextColor;
        } Parms{Message, Duration, TextColor};
        HUD->ProcessEvent(HUD->FindFunctionChecked(NAME_AddCriticalMessage), &Parms);
    }

    inline FColor RedText()
    {
        FColor Color;
        Color.B = Color.G = 0;
        Color.R = Color.A = 0xff;
        return Color;
    }

    // APawn::EyePosition event 0x00130e87.
    inline FVector PawnEyePosition(APawn* P)
    {
        static FName NAME_EyePosition(TEXT("EyePosition"), FNAME_Intrinsic);
        struct { FVector ReturnValue; } Parms{FVector(0.f, 0.f, 0.f)};
        P->ProcessEvent(P->FindFunctionChecked(NAME_EyePosition), &Parms);
        return Parms.ReturnValue;
    }

    // APlayerController::InTacticalVisionMode event 0x000ebab8.
    inline UBOOL InTacticalVisionMode(APlayerController* Player)
    {
        return PortInTacticalVisionMode(Player);
    }

    // ASquadMarker::MarkersActive event, a CTGame copy at 0x00205b02.
    inline UBOOL MarkersActive(ASquadMarker* Marker)
    {
        static FName NAME_MarkersActive(TEXT("MarkersActive"), FNAME_Intrinsic);
        struct { UBOOL ReturnValue; } Parms{0};
        Marker->ProcessEvent(Marker->FindFunctionChecked(NAME_MarkersActive), &Parms);
        return Parms.ReturnValue;
    }

    // AActivateItem::HasRequiredInventory event, a CTGame copy at 0x00205ab4.
    inline UBOOL HasRequiredInventory(AActivateItem* Item, APawn* P)
    {
        static FName NAME_HasRequiredInventory(TEXT("HasRequiredInventory"), FNAME_Intrinsic);
        struct { APawn* P; UBOOL ReturnValue; } Parms{P, 0};
        Item->ProcessEvent(Item->FindFunctionChecked(NAME_HasRequiredInventory), &Parms);
        return Parms.ReturnValue;
    }

    // UHelmet::GetTargetedIconActor 0x000cb898: the first visible marker icon under the screen centre (400, 300),
    // which is flagged as targeted; icons it passes lose the flag.
    inline AActor* GetTargetedIconActor(UHelmet* Helmet)
    {
        for (INT i = 0; i < 20; i++)
        {
            FCachedMarkerVisInfo& Info = Helmet->mCachedMarkerVisInfo[i];
            if (!Info.mpActor || !Info.mbVisible)
                continue;
            const FLOAT HalfX = Info.mfScreenXSize * 0.5f;
            const FLOAT HalfY = Info.mfScreenYSize * 0.5f;
            if (Info.mfScreenX - HalfX <= 400.f && 400.f <= HalfX + Info.mfScreenX && Info.mfScreenY - HalfY <= 300.f
                && 300.f <= HalfY + Info.mfScreenY)
            {
                Info.mbTargeted = 1;
                return Info.mpActor;
            }
            Info.mbTargeted = 0;
        }
        return nullptr;
    }

    // AInventory::WeaponChange script function, a CTGame copy at 0x00210989.
    inline AWeapon* WeaponChange(AInventory* Inventory, BYTE F, UBOOL bSilent)
    {
        static FName NAME_WeaponChange(TEXT("WeaponChange"), FNAME_Intrinsic);
        struct { BYTE F; UBOOL bSilent; AWeapon* ReturnValue; } Parms{F, bSilent, nullptr};
        Inventory->ProcessEvent(Inventory->FindFunctionChecked(NAME_WeaponChange), &Parms);
        return Parms.ReturnValue;
    }

    // APawn::TossWeapon event, a CTGame copy at 0x00218915.
    inline void TossWeapon(APawn* P, AWeapon* Weapon, const FVector& TossVel)
    {
        static FName NAME_TossWeapon(TEXT("TossWeapon"), FNAME_Intrinsic);
        struct { AWeapon* Weapon; FVector TossVel; } Parms{Weapon, TossVel};
        P->ProcessEvent(P->FindFunctionChecked(NAME_TossWeapon), &Parms);
    }

    // APawn::ChangedWeapon event, a CTGame copy at 0x002109de.
    inline void ChangedWeapon(APawn* P)
    {
        static FName NAME_ChangedWeapon(TEXT("ChangedWeapon"), FNAME_Intrinsic);
        P->ProcessEvent(P->FindFunctionChecked(NAME_ChangedWeapon), nullptr);
    }

    // AActivateItem::StartSetup event, a CTGame copy at 0x00213181.
    inline void StartSetup(AActivateItem* Item, AController* Controller)
    {
        static FName NAME_StartSetup(TEXT("StartSetup"), FNAME_Intrinsic);
        struct { AController* Controller; } Parms{Controller};
        Item->ProcessEvent(Item->FindFunctionChecked(NAME_StartSetup), &Parms);
    }

    // AActivateItem::AbortSetup event, a CTGame copy at 0x002131c7.
    inline void AbortSetup(AActivateItem* Item)
    {
        static FName NAME_AbortSetup(TEXT("AbortSetup"), FNAME_Intrinsic);
        Item->ProcessEvent(Item->FindFunctionChecked(NAME_AbortSetup), nullptr);
    }

    // APawn::ChangeAnimation event 0x000ebb91.
    inline void ChangeAnimation(APawn* P)
    {
        P->eventChangeAnimation();
    }

    // whether a sound still plays on the actor, 0x00072be0 (audio).
    inline UBOOL IsSoundPlaying(AActor* Actor, USound* Sound)
    {
        return GAudioSubsystem->IsSoundActive(Actor, Sound);
    }

    // AActor::Trigger event 0x00147a9d.
    inline void Trigger(AActor* Actor, AActor* Other, APawn* EventInstigator)
    {
        static FName NAME_Trigger(TEXT("Trigger"), FNAME_Intrinsic);
        struct { AActor* Other; APawn* EventInstigator; } Parms{Other, EventInstigator};
        Actor->ProcessEvent(Actor->FindFunctionChecked(NAME_Trigger), &Parms);
    }

    // AActor::UnTrigger event, a CTMarkers copy at 0x00229315.
    inline void UnTrigger(AActor* Actor, AActor* Other, APawn* EventInstigator)
    {
        static FName NAME_UnTrigger(TEXT("UnTrigger"), FNAME_Intrinsic);
        struct { AActor* Other; APawn* EventInstigator; } Parms{Other, EventInstigator};
        Actor->ProcessEvent(Actor->FindFunctionChecked(NAME_UnTrigger), &Parms);
    }

    // APawn::SetShields event, a CTGame copy at 0x002229ce.
    inline void SetShields(APawn* P, FLOAT NewShields)
    {
        static FName NAME_SetShields(TEXT("SetShields"), FNAME_Intrinsic);
        struct { FLOAT NewShields; } Parms{NewShields};
        P->ProcessEvent(P->FindFunctionChecked(NAME_SetShields), &Parms);
    }

    // AFlashlight::TurnOn 0x000423b1 and TurnOff 0x00042409 script events.
    inline void FlashlightTurnOn(AActor* Flashlight)
    {
        static FName NAME_TurnOn(TEXT("TurnOn"), FNAME_Intrinsic);
        Flashlight->ProcessEvent(Flashlight->FindFunctionChecked(NAME_TurnOn), nullptr);
    }
    inline void FlashlightTurnOff(AActor* Flashlight)
    {
        static FName NAME_TurnOff(TEXT("TurnOff"), FNAME_Intrinsic);
        Flashlight->ProcessEvent(Flashlight->FindFunctionChecked(NAME_TurnOff), nullptr);
    }

    // AActor::UsedBy event, a CTGame copy at 0x00215f41.
    inline void UsedBy(AActor* Actor, APawn* User)
    {
        static FName NAME_UsedBy(TEXT("UsedBy"), FNAME_Intrinsic);
        struct { APawn* User; } Parms{User};
        Actor->ProcessEvent(Actor->FindFunctionChecked(NAME_UsedBy), &Parms);
    }

    // APawn::SetDodgeStart 0x00206fa4 (name invented): where and when the pawn started dodging.
    inline void SetDodgeStart(APawn* P)
    {
        P->PreDodgeLocation = P->Location;
        P->LastDodgeTime = P->Level->TimeSeconds;
    }

    // APawn::DieAgain event, a CTGame copy at 0x00215f87.
    inline void DieAgain(AActor* Actor)
    {
        static FName NAME_DieAgain(TEXT("DieAgain"), FNAME_Intrinsic);
        Actor->ProcessEvent(Actor->FindFunctionChecked(NAME_DieAgain), nullptr);
    }

    // ATurret::ReserveFor event, a CTGame copy at 0x00215fbe.
    inline void ReserveFor(AActor* Actor, APawn* P)
    {
        static FName NAME_ReserveFor(TEXT("ReserveFor"), FNAME_Intrinsic);
        struct { APawn* P; } Parms{P};
        Actor->ProcessEvent(Actor->FindFunctionChecked(NAME_ReserveFor), &Parms);
    }

    // AActor::SpawnAttachment event, a CTGame copy at 0x00214a5f.
    inline AActor* SpawnAttachment(AActor* Actor, FName BoneName, UClass* ActorClass, UStaticMesh* Mesh)
    {
        static FName NAME_SpawnAttachment(TEXT("SpawnAttachment"), FNAME_Intrinsic);
        struct { FName BoneName; UClass* ActorClass; UStaticMesh* Mesh; AActor* ReturnValue; } Parms{BoneName, ActorClass, Mesh, nullptr};
        Actor->ProcessEvent(Actor->FindFunctionChecked(NAME_SpawnAttachment), &Parms);
        return Parms.ReturnValue;
    }

    // AActor::DestroyAttachment event, a CTGame copy at 0x00214aba.
    inline void DestroyAttachment(AActor* Actor, FName BoneName)
    {
        static FName NAME_DestroyAttachment(TEXT("DestroyAttachment"), FNAME_Intrinsic);
        struct { FName BoneName; } Parms{BoneName};
        Actor->ProcessEvent(Actor->FindFunctionChecked(NAME_DestroyAttachment), &Parms);
    }

    // APawn::Revive event, a CTGame copy at 0x0021488c.
    inline void Revive(APawn* P)
    {
        static FName NAME_Revive(TEXT("Revive"), FNAME_Intrinsic);
        P->ProcessEvent(P->FindFunctionChecked(NAME_Revive), nullptr);
    }
}
