#pragma once

#include "Core.h"

class UEngine;

// port: stands in for the pc's gamespymgr.dll, which the port replaces. the pc's manager advertised servers, browsed
// for them and checked cd keys through GameSpy's servers, which are gone. this one keeps the calls the uplink makes
// (ipdrv.dll imports the constructor, RegisterGame, UnRegisterGame, Tick, AuthCDKey, ReleaseCDKey and the
// destructor) and does what the pc's does now that its back end never answers: nothing is advertised, no key check
// ever reports back. a replacement for the back end goes here.
class GameSpyMgr
{
public:
    // the uplink's callback for a key check: the client's local id, whether its key passed, and the link
    typedef void (*FUplinkCallback)(INT LocalID, bool bOk, void* Data);

    // gamespymgr.dll 0x100010a0. the pc does not keep the second argument, the uplink's CheckCDKey.
    GameSpyMgr(UEngine* InEngine, INT InCheckCDKey);
    // gamespymgr.dll 0x10003050
    ~GameSpyMgr();

    // gamespymgr.dll 0x10002e80. true when the game is advertised. the pc first asks GameSpy whether its back end
    // for the game is up (IsBackEndAvailable) and gives up when it is not.
    bool RegisterGame(INT Advertise);
    // gamespymgr.dll 0x10002290
    void UnRegisterGame();
    // gamespymgr.dll 0x10001580
    void Tick(FLOAT DeltaTime);
    // gamespymgr.dll 0x100016c0. Addr is the client's address in network order.
    void AuthCDKey(INT LocalID, DWORD Addr, FString Challenge, FString Response);
    // gamespymgr.dll 0x100017d0
    void ReleaseCDKey(INT LocalID);

    // gamespymgr.dll 0x10001120, inlined into ipdrv.dll: the id the next client's key check goes by
    INT GetLocalID() { return NextLocalID++; }
    // gamespymgr.dll 0x10001130, inlined into ipdrv.dll
    void SetUplinkCB(FUplinkCallback InCallback, void* InData)
    {
        UplinkCB = InCallback;
        CBData = InData;
    }

    // the pc's members the uplink and the manager use
    UEngine*        Engine;      // 0x00
    UBOOL           bRegistered; // 0x04, a byte on the pc
    UBOOL           bCDKeyAuth;  // 0x28, a byte on the pc: the key checks started with the registration
    INT             NextLocalID; // 0x24
    FUplinkCallback UplinkCB;    // 0x2c
    void*           CBData;      // 0x30
};
