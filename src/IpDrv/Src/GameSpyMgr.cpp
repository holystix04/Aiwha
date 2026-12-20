#include "GameSpyMgr.h"

GameSpyMgr::GameSpyMgr(UEngine* InEngine, INT InCheckCDKey)
    : Engine(InEngine)
    , bRegistered(0)
    , bCDKeyAuth(0)
    , NextLocalID(1)
    , UplinkCB(nullptr)
    , CBData(nullptr)
{
}

GameSpyMgr::~GameSpyMgr()
{
    UnRegisterGame();
}

bool GameSpyMgr::RegisterGame(INT Advertise)
{
    // port: no back end to ask, so the answer is the one the pc gets now
    GLog->Logf(TEXT("GameSpy: no master server; the game is not advertised"));
    return false;
}

void GameSpyMgr::UnRegisterGame()
{
    bCDKeyAuth = 0;
    bRegistered = 0;
}

void GameSpyMgr::Tick(FLOAT DeltaTime)
{
}

void GameSpyMgr::AuthCDKey(INT LocalID, DWORD Addr, FString Challenge, FString Response)
{
    const BYTE* Bytes = reinterpret_cast<const BYTE*>(&Addr);
    GLog->Logf(TEXT("Sending CD Auth for %i.%i.%i.%i"), Bytes[0], Bytes[1], Bytes[2], Bytes[3]);
    // port: there is no one to send it to, and the pc's check never reports back without its back end
}

void GameSpyMgr::ReleaseCDKey(INT LocalID)
{
    if (LocalID >= 0)
        GLog->Logf(TEXT("Releasing CD Key for ID %d"), LocalID);
}
