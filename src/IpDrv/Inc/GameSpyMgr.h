#pragma once

#include "Core.h"

class UEngine;
struct FGameSpyServer;
struct FGameSpyBrowser;

// port: the port's own gamespymgr.dll, behind the interface the pc's code uses. on the pc it advertised a server and
// browsed for servers through GameSpy's query and reporting and server browser, and checked cd keys with GameSpy, all
// of which first asked GameSpy's servers whether the game was up; they are gone, so on the pc today no server answers
// a lan search and the lan list is empty.
//
// this one does what the pc's did on a lan, without that check, and with the pc's packets (GameSpyQuery.h): a server
// answers queries on udp 11138 (or the next free port), and a lan search broadcasts to 11138 to 11188 and asks each
// server that answers for all it reports. the internet list asks the master server named by MasterServer in
// [IpDrv.GameSpyMgr]; there is none by default, and none is contacted yet. there is no cd key check: every key passes.
//
// the client makes one (windrv.dll's UWindowsClient::Init, 0x11101ce0) for the server browsers' GAMESPY commands;
// the master server uplink makes another when its server registers.
class GameSpyMgr
{
public:
    // the uplink's callback for a key check: the client's local id, whether its key passed, and the link
    typedef void (*FUplinkCallback)(INT LocalID, bool bOk, void* Data);

    // gamespymgr 0x100010a0. the pc does not keep the second argument, the uplink's CheckCDKey.
    GameSpyMgr(UEngine* InEngine, INT InCheckCDKey);
    // gamespymgr 0x10003050
    ~GameSpyMgr();

    // gamespymgr 0x10002e80. true when the server answers queries: a listen or dedicated server only. Advertise is
    // the uplink's AdvertiseServer, 1 for the lan and 2 for the internet as well.
    bool RegisterGame(INT Advertise);
    // gamespymgr 0x10002290
    void UnRegisterGame();
    // gamespymgr 0x10001580: answers queries and moves a search on
    void Tick(FLOAT DeltaTime);
    // gamespymgr 0x100016c0. Addr is the client's address in network order.
    void AuthCDKey(INT LocalID, DWORD Addr, FString Challenge, FString Response);
    // gamespymgr 0x100017d0
    void ReleaseCDKey(INT LocalID);
    // gamespymgr 0x10002330: the commands after GAMESPY
    UBOOL Exec(const TCHAR* Cmd, FOutputDevice& Ar);

    // gamespymgr 0x10001120, inlined into ipdrv.dll: the id the next client's key check goes by
    INT GetLocalID() { return NextLocalID++; }
    // gamespymgr 0x10001130, inlined into ipdrv.dll
    void SetUplinkCB(FUplinkCallback InCallback, void* InData)
    {
        UplinkCB = InCallback;
        CBData = InData;
    }

    // where a search stands, as GET_QUERY_STATUS names it (gamespymgr 0x10011018)
    enum EQueryState
    {
        QUERY_Error = 0,
        QUERY_NoBrowser = 1,
        QUERY_NoQuery = 2,
        QUERY_InProgress = 3,
        QUERY_NoResults = 4,
        QUERY_ResultsAvailable = 5,
    };

    // gamespymgr 0x10002150. the pc checked that GameSpy's servers were up first.
    void BeginServerQuery();
    // gamespymgr 0x10001420
    void CancelServerQuery();
    // gamespymgr 0x10001430
    void ClearServerQueryResults();
    // gamespymgr 0x10001290
    INT GetServerQueryNumResults() const;
    // gamespymgr 0x10001ca0: name, address, port, players, most players, map, game type, frag and time limits,
    // teams, dedicated and ping, each quoted or a number, then ###
    FString GetServerQueryResult(INT Index);
    // gamespymgr 0x10001ee0: the dedicated and friendly fire lines of the server's details
    FString GetExtServerQueryResult(INT Index);
    // gamespymgr 0x100012b0: one player's name, score, deaths, ping and team
    FString GetExtPlayerQueryResult(INT Index, INT Player);

    // the pc's members the uplink and the manager use
    UEngine*        Engine;      // 0x00
    UBOOL           bRegistered; // 0x04, a byte on the pc: the server answers queries
    INT             QueryState;  // 0x0c
    FString         FilterString; // 0x18
    UBOOL           bLanQuery;   // 0x20, a byte on the pc
    UBOOL           bAsyncQuery; // 0x21, a byte on the pc. always 1.
    INT             NextLocalID; // 0x24
    UBOOL           bCDKeyAuth;  // 0x28, a byte on the pc: the key checks started with the registration
    FUplinkCallback UplinkCB;    // 0x2c
    void*           CBData;      // 0x30

private:
    // the pc's server browser (0x08) and its query and reporting, which the pc kept in the GameSpy sdk's statics
    FGameSpyBrowser* Browser = nullptr;
    FGameSpyServer*  Server = nullptr;
};
