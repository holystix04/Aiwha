#pragma once

// a streamed sound the library knows about, 0x118 bytes. offsets are the xbox's.
struct FIMuseState
{
    // +0x00
    USound* Sound;
    // +0x04
    ANSICHAR Name[256];
    // +0x104, 0x105, 0x106
    BYTE bEpisode;
    BYTE bOverlay;
    BYTE bState;
    // +0x108
    FLOAT Volume;
    // +0x10c. 1 playing, 2 fading out.
    INT FadeMode;
    // +0x110. the audio subsystem's channel.
    INT Handle;
    // +0x114
    FIMuseState* Next;

    FIMuseState(const ANSICHAR* InName, USound* InSound, FIMuseState* InNext, const ANSICHAR* Type);
    void Stop();
};

struct FIMuseLibrary
{
    FIMuseState* First;
    BYTE bValid;

    FIMuseLibrary();
    ~FIMuseLibrary();
    void StopAll();
};

void IMuseSetDoneCallback(void (*Callback)(USound*));
void IMuseClearPaths();
void IMuseAddPath(const ANSICHAR* Path);
UBOOL IMuseSwitchTo(USound* Sound, UBOOL bStartSilent);
UBOOL IMuseAdd(USound* Sound, UBOOL bStartSilent);
void IMuseUpdate();
void IMuseTick();
void IMusePauseAll();
// 0x001791f3
void IMusePause();
// 0x00179202
void IMuseResume();
// 0x0017977a
void IMuseStopMusic();
// 0x00179a6c
void IMuseStop();
// 0x0017a09e
void IMuseStartLevel(ALevelInfo* Level);
void IMuseResumeAll();
void IMuseStopAll();
FLOAT IMuseGetPosition(USound* Sound);
void IMuseShutdown();
UBOOL IMuseInit();

void IMuseSetOverlaySound(USound* Overlay);
void IMuseSetOverlayParams(USound* Overlay, INT MinTime, INT MaxTime, INT StartupDelay);
void IMuseSetRoom(USound* Room, UBOOL bStartSilent);
void IMuseStartEpisode(USound* Episode, USound* NextRoom, UBOOL bKeepRoom);
void IMuseEnableBattleEngine(UBOOL bEnable);
void IMuseSetBattleMusic(USound* Music);
void IMuseSetBattleBaddieThreshold(INT Threshold);
void IMuseSetBattleCriteria(BYTE Criteria);
void IMuseSetBattleRadiusInner(INT Radius);
void IMuseSetBattleRadiusOuter(INT Radius);
UBOOL IMuseStartBattleInZone();
void IMuseEndBattleToRoom();
