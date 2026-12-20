#pragma once

#include "EngineClasses.h"

// a value moving to a target over time along a curve: 0 linear, 1 sine, 2 decibel, 3 the decibel curve mirrored.
// the fade runs on a linear position that is mapped through the curve when read.
struct FSoundFade
{
    FLOAT Position;
    FLOAT TargetPosition;
    FLOAT LastPosition;
    FLOAT Rate;
    FLOAT Value;
    FLOAT TargetValue;
    BYTE Curve;

    // 0x00070df8
    void Set(FLOAT InTargetValue, FLOAT Time, BYTE InCurve);
    // 0x00070490. whether the fade still moves.
    UBOOL Update(FLOAT DeltaTime);
    // 0x00070ed8
    FLOAT GetValue();
};

class FSceneNode;

// port: the script function playing a sound, for the voice line log; set by the play natives around their call
extern const TCHAR* GPortSoundCaller;

// an ambient sound in reach, ranked for the voices
struct FAmbient
{
    AActor* Actor;
    FLOAT Priority;
    DWORD Flags;
    DWORD SlotFlags;
    INT ViewportIndex;
};

// what a viewport hears from
struct FListener
{
    UAudioSubsystem* Audio;     // 0x04
    INT ViewportIndex;          // 0x08
    DOUBLE LastUpdateTime;      // 0x0c
    DOUBLE DeltaTime;           // 0x14
    FVector Location;           // 0x1c
    FVector Velocity;           // 0x28
    FMatrix CameraToWorld;      // 0x34
    FMatrix WorldToCamera;      // 0x74
    FPointRegion Region;        // 0xb4
    UClass* EnvironmentClass;   // 0xc0, the zone's
    AZoneInfo* EnvironmentZone; // 0xc4
    UClass* PawnEnvironmentClass; // 0xc8
    AActor* EnvironmentPawn;    // 0xcc, the viewer pawn's physics volume
    // the reverb in effect: the vision mode's, else the zone environment's
    UI3DL2Listener* Effect;     // 0xd0
    UI3DL2Listener* EffectXbox; // 0xd4
    INT UnknownD8;              // 0xd8

    // 0x0007156a
    FListener();
    // 0x000715e1
    virtual ~FListener() {}
    // 0x00071603
    virtual void Init(UAudioSubsystem* InAudio, INT InViewportIndex);
    // 0x00071f95. follows the frame's view and finds the zone's audio environment.
    virtual void Update(FSceneNode* Frame);
};

// a sound playing or waiting to play. the platform audio subsystem derives its voices from it.
class FAbstractSource
{
public:
    UAudioSubsystem* Audio;     // 0x04
    UBOOL bInUse;               // 0x08, set by Init
    USound* Sound;              // 0x0c
    USound* OriginalSound;      // 0x10
    AActor* Actor;              // 0x14
    DOUBLE StartTime;           // 0x18
    DWORD Flags;                // 0x20
    DWORD SlotFlags;            // 0x24
    INT Id;                     // 0x28
    INT ViewportIndex;          // 0x2c
    FLOAT Priority;             // 0x30
    INT Unknown34;              // 0x34
    UBOOL bPaused;              // 0x38
    UBOOL bDisableVoiceCues;    // 0x3c, from the params
    FSoundFade Fade;            // 0x40
    FVector Location;           // 0x5c
    FVector Velocity;           // 0x68, relative to the listener
    FLOAT BaseRadius;           // 0x74
    FLOAT Radius;               // 0x78, after occlusion
    FLOAT SmoothedRadius;       // 0x7c
    FLOAT TargetRadius;         // 0x80
    DOUBLE RadiusChangeTime;    // 0x84
    FLOAT Pitch;                // 0x8c
    FLOAT BaseVolume;           // 0x90
    FLOAT Volume;               // 0x94
    FLOAT FadeTime;             // 0x9c
    FLOAT FadeElapsed;          // 0xa0
    INT FadeState;              // 0xa4, 1 fading in, 2 fading out
    FLOAT VolumeMultiplier;     // 0xa8

    // the id last given to a source
    // 0x00461954
    static INT CurrentUniqueID;

    // 0x00071078
    FAbstractSource(UAudioSubsystem* InAudio);
    // 0x000710c6
    virtual ~FAbstractSource() {}
    // 0x00070c64
    virtual void Clear();
    virtual UBOOL Play() { return 0; }
    // 0x00070c97
    virtual UBOOL Pause(UBOOL bPause) { bPaused = bPause; return 1; }
    // 0x00070ca4
    virtual UBOOL Stop() { Clear(); return 1; }
    virtual UBOOL IsPlaying() { return 1; }
    virtual UBOOL IsFinished() { return 0; }
    virtual UBOOL IsPaused() { return 0; }
    virtual UBOOL IsQueued() { return 1; }
    // 0x00071385. CT's name. Unused is not read; the viewport check uses the index from before.
    void Init(INT Unused, AActor* InActor, USound* InSound, USound* InOriginalSound, DWORD InFlags, DWORD InSlotFlags,
        INT InViewportIndex, const FVector* InLocation, FLOAT InBaseVolume, FLOAT InVolume, FLOAT InPitch,
        FLOAT InFadeTime, FLOAT InRadius, FLOAT InPriority);
    // 0x00073157. follows the actor and refreshes volume, radius and priority; whether the source plays on.
    virtual UBOOL UpdateBase(FLOAT DeltaTime);
    virtual UBOOL Update(FLOAT DeltaTime) { return 0; }
    // 0x00071306. the duck level for the sound's category, or 1 when the game is paused or the sound is never ducked.
    virtual FLOAT GetDuckMultiplier();
    // 0x0007123b. the fade in or out, ending it when its time is up.
    virtual FLOAT GetFadeMultiplier(FLOAT DeltaTime);

    // 0x000710e8. occlusion shrinks the radius; changes are eased in over a second.
    void UpdateRadii(FLOAT DeltaTime);
    // 0x000706b4. ducked and faded; a source faded out stops unless it is queued or kept.
    void UpdateVolume(FLOAT DeltaTime);
    // 0x00071dc3. louder, nearer and more important sources win the voices.
    void UpdatePriority();

    // 0x00070c3b. whether the source plays Sound for Actor; none matches any.
    UBOOL Matches(AActor* InActor, USound* InSound) const
    {
        return (!InActor || InActor == Actor) && (!InSound || InSound == Sound || InSound == OriginalSound);
    }
};
