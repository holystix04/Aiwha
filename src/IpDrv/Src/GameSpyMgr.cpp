#include <algorithm>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

#include "UnInternetLink.h"
#include "UnEngineGlobals.h"
#include "GameSpyMgr.h"
#include "GameSpyQuery.h"

using namespace GameSpyQuery;

// ---------------------------------------------------------------------------------------------- helpers

// the browser's clock, in ms, as the sdk's GetTickCount
static DWORD TickMs()
{
    return static_cast<DWORD>(static_cast<QWORD>(appSeconds() * 1000.0));
}

static std::string ToAnsi(const FString& Text)
{
    std::string Out;
    for (const TCHAR* Ch = *Text; *Ch; Ch++)
    {
        const unsigned Code = static_cast<unsigned>(static_cast<std::make_unsigned<TCHAR>::type>(*Ch));
        Out += Code < 0x100 ? static_cast<char>(Code) : '?';
    }
    return Out;
}

static FString FromAnsi(const std::string& Text)
{
    return FString(Text.c_str());
}

// a non-blocking udp socket, or INVALID_SOCKET
static SOCKET OpenUdpSocket()
{
    FString Error;
    if (!InitSockets(Error))
    {
        GLog->Logf(TEXT("GameSpy: %s"), *Error);
        return INVALID_SOCKET;
    }
    SOCKET Socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (Socket == INVALID_SOCKET)
        return INVALID_SOCKET;
    if (!SetNonBlocking(Socket))
    {
        closesocket(Socket);
        return INVALID_SOCKET;
    }
    return Socket;
}

// the setting of [IpDrv.GameSpyMgr] in the game's ini, or Default
static FString GameSpySetting(const TCHAR* Key, const TCHAR* Default)
{
    FString Value;
    if (GConfig && GConfig->GetString(TEXT("IpDrv.GameSpyMgr"), Key, Value) && Value.Len())
        return Value;
    return FString(Default);
}

// engine.dll's AGameInfo::GetServerPort (the pc's 0x10348600), an event thunk
static INT EventGetServerPort(AGameInfo* Game)
{
    static FName NAME_GetServerPort(TEXT("GetServerPort"), FNAME_Intrinsic);
    INT Result = 0;
    Game->ProcessEvent(Game->FindFunctionChecked(NAME_GetServerPort), &Result);
    return Result;
}

// engine.dll's AGameInfo::GetFriendlyFirePercent (the pc's 0x10348570)
static INT EventGetFriendlyFirePercent(AGameInfo* Game)
{
    static FName NAME_GetFriendlyFirePercent(TEXT("GetFriendlyFirePercent"), FNAME_Intrinsic);
    INT Result = 0;
    Game->ProcessEvent(Game->FindFunctionChecked(NAME_GetFriendlyFirePercent), &Result);
    return Result;
}

// engine.dll's AGameReplicationInfo::GetNumberofTeams (the pc's 0x10348cd0)
static INT EventGetNumberofTeams(AGameReplicationInfo* GRI)
{
    static FName NAME_GetNumberofTeams(TEXT("GetNumberofTeams"), FNAME_Intrinsic);
    INT Result = 0;
    GRI->ProcessEvent(GRI->FindFunctionChecked(NAME_GetNumberofTeams), &Result);
    return Result;
}

// ---------------------------------------------------------------------------------------------- the server

// what the server reports, read from the game when a query comes in: the pc's serverkey_callback (gamespymgr
// 0x100027c0), playerkey_callback (0x10002af0), teamkey_callback (0x10001980) and count_callback (0x10002d40)
class FGameReporter : public FReporter
{
public:
    explicit FGameReporter(UEngine* InEngine)
        : Engine(Cast<UGameEngine>(InEngine))
    {
    }

    ALevelInfo* Level() const
    {
        return Engine && Engine->GLevel ? Engine->GLevel->GetLevelInfo() : nullptr;
    }
    AGameInfo* Game() const
    {
        ALevelInfo* Info = Level();
        return Info ? Info->Game : nullptr;
    }

    std::string ServerValue(uint8_t Key) override
    {
        ALevelInfo* Info = Level();
        AGameInfo* Game = Info ? Info->Game : nullptr;
        if (!Game)
            return std::string();
        AGameReplicationInfo* GRI = Game->GameReplicationInfo;
        switch (Key)
        {
        case KEY_Hostname:
            return GRI ? ToAnsi(GRI->ServerName) : std::string();
        case KEY_Gamever:
            return ToAnsi(Info->EngineVersion);
        case KEY_Hostport:
            return std::to_string(EventGetServerPort(Game));
        case KEY_Mapname:
            return ToAnsi(Info->Title);
        case KEY_Gametype:
            return ToAnsi(Game->Acronym);
        case KEY_Numplayers:
            return std::to_string(Game->NumPlayers);
        case KEY_Numteams:
            return GRI ? std::to_string(EventGetNumberofTeams(GRI)) : std::string();
        case KEY_Maxplayers:
            return std::to_string(Game->MaxPlayers);
        case KEY_Gamemode:
            return "openplaying";
        case KEY_Fraglimit:
            return GRI ? std::to_string(GRI->GoalScore) : std::string();
        case KEY_Timelimit:
            return GRI ? std::to_string(GRI->TimeLimit) : std::string();
        case KEY_DedicatedServer:
            return Engine->GLevel->IsDedicatedServer() ? "1" : "0";
        case KEY_FriendlyFire:
            return std::to_string(EventGetFriendlyFirePercent(Game));
        default:
            return std::string();
        }
    }

    int NumPlayers() override
    {
        AGameInfo* Info = Game();
        return Info ? Info->NumPlayers : 0;
    }

    int NumTeams() override
    {
        AGameInfo* Info = Game();
        return Info && Info->GameReplicationInfo ? EventGetNumberofTeams(Info->GameReplicationInfo) : 0;
    }

    // gamespymgr 0x10001910: the player controllers in the level's list that have replication info and are not
    // only spectators, in that order
    APlayerReplicationInfo* PlayerInfo(int Index)
    {
        ALevelInfo* Info = Level();
        if (!Info)
            return nullptr;
        int Found = 0;
        for (AController* C = Info->ControllerList; C; C = C->nextController)
        {
            if (!C->IsA(APlayerController::StaticClass()))
                continue;
            if (!C->PlayerReplicationInfo || C->PlayerReplicationInfo->bOnlySpectator)
                continue;
            if (Found++ == Index)
                return C->PlayerReplicationInfo;
        }
        return nullptr;
    }

    std::string PlayerValue(uint8_t Key, int Player) override
    {
        AGameInfo* Info = Game();
        if (!Info || Player >= Info->NumPlayers)
            return std::string();
        APlayerReplicationInfo* PRI = PlayerInfo(Player);
        if (!PRI)
            return std::string();
        switch (Key)
        {
        case KEY_Player:
            return ToAnsi(PRI->PlayerName);
        case KEY_Score:
            return std::to_string(PRI->Kills);
        case KEY_Ping:
            return std::to_string(PRI->Ping);
        case KEY_Team:
            return std::to_string(PRI->Team ? PRI->Team->TeamIndex : 0);
        case KEY_Deaths:
            return std::to_string(static_cast<INT>(PRI->Deaths));
        default:
            return std::string();
        }
    }

    // the pc reports no team's name or score
    std::string TeamValue(uint8_t Key, int Team) override
    {
        return std::string();
    }

private:
    UGameEngine* Engine;
};

// the query and reporting of a server: the socket it answers queries on
struct FGameSpyServer
{
    SOCKET Socket = INVALID_SOCKET;
    INT Port = 0;

    ~FGameSpyServer()
    {
        if (Socket != INVALID_SOCKET)
            closesocket(Socket);
    }

    // gamespymgr 0x10007f40: the first port from 11138 that is free, of 100
    bool Open()
    {
        Socket = OpenUdpSocket();
        if (Socket == INVALID_SOCKET)
            return false;
        sockaddr_in Addr;
        memset(&Addr, 0, sizeof(Addr));
        Addr.sin_family = AF_INET;
        Addr.sin_addr = GetLocalBindAddr(*GLog);
        Addr.sin_port = htons(QueryPort);
        Port = BindNextPort(Socket, Addr, QueryPortTries, 1);
        if (!Port)
        {
            GLog->Logf(TEXT("GameSpy: no port from %i to %i is free for queries"), QueryPort, QueryPort + QueryPortTries - 1);
            closesocket(Socket);
            Socket = INVALID_SOCKET;
            return false;
        }
        return true;
    }

    // gamespymgr 0x100078f0, for each packet that came in
    void Think(UEngine* Engine)
    {
        FGameReporter Reporter(Engine);
        uint8_t Buffer[1500];
        for (;;)
        {
            sockaddr_in From;
            socklen_t FromSize = sizeof(From);
            const int Size = recvfrom(Socket, Buffer, sizeof(Buffer), 0, reinterpret_cast<sockaddr*>(&From), &FromSize);
            if (Size < 0)
                break;
            FRequest Request;
            if (!ParseRequest(Buffer, Size, Request))
                continue;
            const FPacket Reply = BuildReply(Request, Reporter);
            if (!Reply.empty())
                sendto(Socket, Reply.data(), static_cast<int>(Reply.size()), 0, reinterpret_cast<sockaddr*>(&From), sizeof(From));
        }
    }
};

// ---------------------------------------------------------------------------------------------- the browser

// the server browser: the servers a search found and what each one said
struct FGameSpyBrowser
{
    enum EServerState
    {
        SERVER_Waiting,  // found, not asked yet
        SERVER_Querying, // asked
        SERVER_Done,     // answered
        SERVER_Failed,   // did not answer in time
    };
    struct FServer
    {
        sockaddr_in Addr;
        EServerState State = SERVER_Waiting;
        DWORD SentAt = 0;
        INT Ping = 0;
        FRequest Sent;
        FReply Reply;
    };

    SOCKET Socket = INVALID_SOCKET;
    // the search is still listening for answers to its broadcast
    bool bListening = false;
    // the search is under way, so it reports when it is done
    bool bActive = false;
    DWORD ListenStart = 0;
    std::vector<FServer> Servers;

    ~FGameSpyBrowser()
    {
        Close();
    }

    void Close()
    {
        if (Socket != INVALID_SOCKET)
            closesocket(Socket);
        Socket = INVALID_SOCKET;
    }

    // gamespymgr 0x1000b540: the echo to every port from 11138 to 11188 at the broadcast address
    bool BeginLan()
    {
        Close();
        Socket = OpenUdpSocket();
        if (Socket == INVALID_SOCKET)
            return false;
        INT Broadcast = 1;
        setsockopt(Socket, SOL_SOCKET, SO_BROADCAST, &Broadcast, sizeof(Broadcast));
        sockaddr_in Bind;
        memset(&Bind, 0, sizeof(Bind));
        Bind.sin_family = AF_INET;
        Bind.sin_addr = GetLocalBindAddr(*GLog);
        if (!BindNextPort(Socket, Bind, 1, 0))
        {
            Close();
            return false;
        }

        // port: LanBroadcastAddress in [IpDrv.GameSpyMgr] names another address to search, such as one machine or
        // 127.0.0.1 for this one; the pc always broadcast to 255.255.255.255
        const FString Target = GameSpySetting(TEXT("LanBroadcastAddress"), TEXT("255.255.255.255"));
        sockaddr_in To;
        memset(&To, 0, sizeof(To));
        To.sin_family = AF_INET;
        if (inet_pton(AF_INET, ToAnsi(Target).c_str(), &To.sin_addr) != 1)
        {
            GLog->Logf(TEXT("GameSpy: LanBroadcastAddress %s is not an address"), *Target);
            Close();
            return false;
        }
        const FPacket Probe = MakeLanProbe();
        for (INT Port = LanFirstPort; Port <= LanLastPort; Port++)
        {
            To.sin_port = htons(static_cast<uint16_t>(Port));
            sendto(Socket, Probe.data(), static_cast<int>(Probe.size()), 0, reinterpret_cast<sockaddr*>(&To), sizeof(To));
        }
        bListening = true;
        bActive = true;
        ListenStart = TickMs();
        return true;
    }

    FServer* Find(const sockaddr_in& Addr)
    {
        for (FServer& Server : Servers)
        {
            if (Server.Addr.sin_addr.s_addr == Addr.sin_addr.s_addr && Server.Addr.sin_port == Addr.sin_port)
                return &Server;
        }
        return nullptr;
    }

    // gamespymgr 0x100034a0: answers in, queries out, and true once the search is over
    bool Think()
    {
        if (!bActive)
            return false;
        const DWORD Now = TickMs();
        uint8_t Buffer[MaxReply + 1];
        while (Socket != INVALID_SOCKET)
        {
            sockaddr_in From;
            socklen_t FromSize = sizeof(From);
            const int Size = recvfrom(Socket, Buffer, sizeof(Buffer) - 1, 0, reinterpret_cast<sockaddr*>(&From), &FromSize);
            if (Size < 0)
                break;
            FServer* Server = Find(From);
            if (!Server)
            {
                // gamespymgr 0x1000b080: whatever answers the broadcast while the search listens is a server
                if (bListening && IsEchoReply(Buffer, Size))
                {
                    FServer Found;
                    Found.Addr = From;
                    Servers.push_back(Found);
                }
                continue;
            }
            // gamespymgr 0x10008f60: the reply, and the time it took
            if (Server->State != SERVER_Querying)
                continue;
            FReply Reply;
            if (!ParseReply(Buffer, Size, Server->Sent, Reply))
                continue;
            Server->Reply = Reply;
            Server->Ping = static_cast<INT>(Now - Server->SentAt);
            Server->State = SERVER_Done;
        }

        // gamespymgr 0x100091c0: a server that has not answered in 2.5 seconds is given up
        INT Asking = 0;
        for (FServer& Server : Servers)
        {
            if (Server.State == SERVER_Querying && Now - Server.SentAt > QueryTimeoutMs)
                Server.State = SERVER_Failed;
            if (Server.State == SERVER_Querying)
                Asking++;
        }
        // gamespymgr 0x10009220: ten at a time, each asked for all it reports (0x10003100)
        for (FServer& Server : Servers)
        {
            if (Asking >= MaxConcurrentQueries)
                break;
            if (Server.State != SERVER_Waiting)
                continue;
            const DWORD Instance = Now;
            for (int i = 0; i < SECTION_Count; i++)
                Server.Sent.bAll[i] = true;
            memcpy(Server.Sent.Instance, &Instance, 4);
            const FPacket Query = EncodeRequest(Server.Sent);
            sendto(Socket, Query.data(), static_cast<int>(Query.size()), 0, reinterpret_cast<sockaddr*>(&Server.Addr), sizeof(Server.Addr));
            Server.SentAt = Now;
            Server.State = SERVER_Querying;
            Asking++;
        }

        if (bListening && Now - ListenStart > LanListenMs)
            bListening = false;
        if (bListening || Asking)
            return false;
        bActive = false;
        Close();
        return true;
    }
};

// ---------------------------------------------------------------------------------------------- the manager

GameSpyMgr::GameSpyMgr(UEngine* InEngine, INT InCheckCDKey)
    : Engine(InEngine)
    , bRegistered(0)
    , QueryState(QUERY_NoQuery)
    , bLanQuery(0)
    , bAsyncQuery(1)
    , NextLocalID(1)
    , bCDKeyAuth(0)
    , UplinkCB(nullptr)
    , CBData(nullptr)
{
}

GameSpyMgr::~GameSpyMgr()
{
    UnRegisterGame();
    // gamespymgr 0x10001530
    delete Browser;
    Browser = nullptr;
}

bool GameSpyMgr::RegisterGame(INT Advertise)
{
    // port: the pc asked GameSpy's servers whether the game was up first, and stopped when they were not
    UGameEngine* GameEngine = Cast<UGameEngine>(Engine);
    if (!GameEngine || !GameEngine->GLevel)
        return false;
    const BYTE NetMode = GameEngine->GLevel->GetLevelInfo()->NetMode;
    // a dedicated or a listen server
    if (NetMode != 1 && NetMode != 2)
        return false;
    if (bRegistered)
        return true;

    Server = new FGameSpyServer;
    if (!Server->Open())
    {
        delete Server;
        Server = nullptr;
        return false;
    }
    bRegistered = 1;
    GLog->Logf(TEXT("GameSpy: answering queries for %s on port %i"), TEXT("swrcommando"), Server->Port);
    // the pc reported to the master server as well when AdvertiseServer is 2
    if (Advertise >= 2)
    {
        const FString Master = GameSpySetting(TEXT("MasterServer"), TEXT(""));
        if (Master.Len() == 0)
            GLog->Logf(TEXT("GameSpy: no master server; the game is not advertised on the internet"));
        else
            GLog->Logf(TEXT("GameSpy: reporting to the master server %s is not written yet; the game is not advertised on the internet"), *Master);
    }
    // port: there is no key check to start, and every key passes
    bCDKeyAuth = 1;
    return true;
}

void GameSpyMgr::UnRegisterGame()
{
    if (!bRegistered)
        return;
    if (bCDKeyAuth)
    {
        // gamespymgr 0x10001870
        GLog->Logf(TEXT("Releasing all CD Keys"));
        bCDKeyAuth = 0;
    }
    delete Server;
    Server = nullptr;
    bRegistered = 0;
}

void GameSpyMgr::Tick(FLOAT DeltaTime)
{
    if (bRegistered && Server)
        Server->Think(Engine);
    // gamespymgr 0x10001460: a search that is over has its results
    if (Browser && Browser->Think())
    {
        INT Answered = 0;
        for (const FGameSpyBrowser::FServer& Found : Browser->Servers)
            Answered += Found.State == FGameSpyBrowser::SERVER_Done;
        // port: the pc logged nothing here
        GLog->Logf(TEXT("GameSpy: the lan search found %i servers, %i of which answered"), static_cast<INT>(Browser->Servers.size()), Answered);
        QueryState = QUERY_ResultsAvailable;
    }
}

void GameSpyMgr::AuthCDKey(INT LocalID, DWORD Addr, FString Challenge, FString Response)
{
    const BYTE* Bytes = reinterpret_cast<const BYTE*>(&Addr);
    GLog->Logf(TEXT("Sending CD Auth for %i.%i.%i.%i"), Bytes[0], Bytes[1], Bytes[2], Bytes[3]);
    // port: no one checks the key, so it passes at once, as the pc's CDAuthCallback (0x100015c0) reported a key
    // GameSpy accepted
    GLog->Logf(TEXT("CD Auth returned: id: %d, auth: %d, msg: %s"), LocalID, 1, TEXT("no key check"));
    if (UplinkCB)
        UplinkCB(LocalID, true, CBData);
}

void GameSpyMgr::ReleaseCDKey(INT LocalID)
{
    if (LocalID >= 0)
        GLog->Logf(TEXT("Releasing CD Key for ID %d"), LocalID);
}

void GameSpyMgr::BeginServerQuery()
{
    if (!Browser)
        Browser = new FGameSpyBrowser;
    CancelServerQuery();
    ClearServerQueryResults();
    QueryState = QUERY_InProgress;
    if (bLanQuery)
    {
        if (!Browser->BeginLan())
            QueryState = QUERY_Error;
        return;
    }
    // port: the internet list needs a master server. there is none unless MasterServer names one, and asking one is
    // not written yet, so the list is empty at once, where the pc's waited for GameSpy's servers and found none.
    const FString Master = GameSpySetting(TEXT("MasterServer"), TEXT(""));
    if (Master.Len() == 0)
        GLog->Logf(TEXT("GameSpy: no master server; the internet list is empty"));
    else
        GLog->Logf(TEXT("GameSpy: asking the master server %s is not written yet; the internet list is empty"), *Master);
    QueryState = QUERY_ResultsAvailable;
}

void GameSpyMgr::CancelServerQuery()
{
    if (Browser)
    {
        Browser->bActive = false;
        Browser->bListening = false;
        Browser->Close();
    }
}

void GameSpyMgr::ClearServerQueryResults()
{
    if (!Browser)
    {
        QueryState = QUERY_NoBrowser;
        return;
    }
    Browser->Servers.clear();
    QueryState = QUERY_NoQuery;
}

INT GameSpyMgr::GetServerQueryNumResults() const
{
    if (QueryState == QUERY_ResultsAvailable && Browser)
        return static_cast<INT>(Browser->Servers.size());
    return 0;
}

FString GameSpyMgr::GetServerQueryResult(INT Index)
{
    if (!Browser || Index < 0 || Index >= static_cast<INT>(Browser->Servers.size()))
        return FString();
    const FGameSpyBrowser::FServer& Server = Browser->Servers[Index];
    if (Server.State != FGameSpyBrowser::SERVER_Done)
        return FString();
    const FReply& R = Server.Reply;
    // port: the server's own address. the pc gave the private one a server reported to the master server when it
    // shared the browser's public address; a lan reply comes from the private one.
    const FString Address = IpString(Server.Addr.sin_addr);
    return FString::Printf(TEXT("\"%s\" \"%s\" %d %d %d \"%s\" \"%s\" %d %d %d %d %d ###"),
                           *FromAnsi(R.Value("hostname", "(NO NAME)")), *Address, R.IntValue("hostport", 7777),
                           R.IntValue("numplayers", 0), R.IntValue("maxplayers", 0), *FromAnsi(R.Value("mapname", "(NO MAP)")),
                           *FromAnsi(R.Value("gametype", "(NO GAME)")), R.IntValue("fraglimit", 0), R.IntValue("timelimit", 0),
                           R.IntValue("numteams", 0), R.IntValue("dedicatedserver", 0), Min(Server.Ping, 999));
}

FString GameSpyMgr::GetExtServerQueryResult(INT Index)
{
    if (!Browser || Index < 0 || Index >= static_cast<INT>(Browser->Servers.size()))
        return FString();
    const FGameSpyBrowser::FServer& Server = Browser->Servers[Index];
    // the labels from the game's localisation, or these
    FString DedicatedLabel = Localize(TEXT("GameSpyMenuTemplate"), TEXT("DedicatedServerLabel"), TEXT("XInterfaceGamespy"), nullptr, 1);
    FString FriendlyFireLabel = Localize(TEXT("GameSpyMenuTemplate"), TEXT("FriendlyFirePctLabel"), TEXT("XInterfaceGamespy"), nullptr, 1);
    if (DedicatedLabel.Len() == 0)
        DedicatedLabel = TEXT("Dedicated Server");
    if (FriendlyFireLabel.Len() == 0)
        FriendlyFireLabel = TEXT("Friendly Fire Pct");
    // port: the pc's line went through Logf as a format, which made its %% one %; this one is written as it shows
    return FString::Printf(TEXT("2 \"%s\" %d ### \"%s\" \"%d%%\" ###"), *DedicatedLabel, Server.Reply.IntValue("dedicatedserver", 0),
                           *FriendlyFireLabel, Server.Reply.IntValue("friendlyfire", 0));
}

FString GameSpyMgr::GetExtPlayerQueryResult(INT Index, INT Player)
{
    if (!Browser || Index < 0 || Index >= static_cast<INT>(Browser->Servers.size()))
        return FString();
    const FGameSpyBrowser::FServer& Server = Browser->Servers[Index];
    if (Server.State != FGameSpyBrowser::SERVER_Done)
        return FString();
    static const std::vector<std::pair<std::string, std::string>> None;
    const auto& Pairs = Player >= 0 && Player < static_cast<INT>(Server.Reply.Players.size()) ? Server.Reply.Players[Player] : None;
    auto Int = [&](const char* Key, int Default) {
        const std::string Text = FReply::Find(Pairs, Key, std::string());
        return Text.empty() ? Default : atoi(Text.c_str());
    };
    return FString::Printf(TEXT("\"%s\" %d %d %d %d ###"), *FromAnsi(FReply::Find(Pairs, "player", "(NO NAME)")), Int("score", 999),
                           Int("deaths", 999), Int("ping", 999), Int("team", 0));
}

// the sdk's ServerBrowserSort, which SORT_QUERY_RESULTS calls: by a key, compared as a whole number (0), a number (1)
// or text with (2) or without (3) case. the ping is the browser's own.
static void SortServers(std::vector<FGameSpyBrowser::FServer>& Servers, const std::string& Key, INT Type, bool bAscending)
{
    auto Text = [&](const FGameSpyBrowser::FServer& Server) {
        if (Key == "ping")
            return std::to_string(Server.Ping);
        return Server.Reply.Value(Key);
    };
    auto Less = [&](const FGameSpyBrowser::FServer& A, const FGameSpyBrowser::FServer& B) {
        const std::string TextA = Text(A), TextB = Text(B);
        int Order;
        if (Type == 0 || Type == 1)
        {
            const double NumA = atof(TextA.c_str()), NumB = atof(TextB.c_str());
            Order = NumA < NumB ? -1 : NumA > NumB ? 1 : 0;
        }
        else if (Type == 2)
            Order = strcmp(TextA.c_str(), TextB.c_str());
        else
        {
            std::string LowerA = TextA, LowerB = TextB;
            for (char& Ch : LowerA)
                Ch = static_cast<char>(tolower(static_cast<unsigned char>(Ch)));
            for (char& Ch : LowerB)
                Ch = static_cast<char>(tolower(static_cast<unsigned char>(Ch)));
            Order = LowerA.compare(LowerB);
        }
        return bAscending ? Order < 0 : Order > 0;
    };
    std::stable_sort(Servers.begin(), Servers.end(), Less);
}

UBOOL GameSpyMgr::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
    static const TCHAR* const StateNames[] = {
        TEXT("QUERY_ERROR"), TEXT("QUERY_NO_BROWSER"), TEXT("QUERY_NO_QUERY"),
        TEXT("QUERY_IN_PROGRESS"), TEXT("QUERY_NO_RESULTS"), TEXT("QUERY_RESULTS_AVAILABLE"),
    };
    const TCHAR* Str = Cmd;
    const UBOOL bInternet = ParseCommand(&Str, TEXT("BEGIN_INTERNET_QUERY"));
    if (bInternet || ParseCommand(&Str, TEXT("BEGIN_LAN_QUERY")))
    {
        bLanQuery = !bInternet;
        bAsyncQuery = 1;
        BeginServerQuery();
        Ar.Log(StateNames[QueryState]);
        return 1;
    }
    if (ParseCommand(&Str, TEXT("GET_QUERY_STATUS")))
    {
        Ar.Log(StateNames[QueryState]);
        return 1;
    }
    if (ParseCommand(&Str, TEXT("GET_QUERY_COUNT")))
    {
        Ar.Logf(TEXT("%d"), GetServerQueryNumResults());
        return 1;
    }
    if (ParseCommand(&Str, TEXT("GET_QUERY_RESULTS")))
    {
        const INT Index = appAtoi(*ParseToken(Str, 0));
        ParseToken(Str, 0);
        Ar.Log(*GetServerQueryResult(Index));
        return 1;
    }
    if (ParseCommand(&Str, TEXT("SORT_QUERY_RESULTS")))
    {
        const FString Key = ParseToken(Str, 0);
        const INT Type = appAtoi(*ParseToken(Str, 0));
        const INT Direction = appAtoi(*ParseToken(Str, 0));
        if (Browser)
            SortServers(Browser->Servers, ToAnsi(Key), Type, Direction == 0);
        return 1;
    }
    if (ParseCommand(&Str, TEXT("CLEAR_QUERY_RESULTS")))
    {
        ClearServerQueryResults();
        return 1;
    }
    if (ParseCommand(&Str, TEXT("CANCEL_QUERY")))
    {
        CancelServerQuery();
        return 1;
    }
    if (ParseCommand(&Str, TEXT("GET_EXT_PLAYER_QUERY_RESULTS")))
    {
        const INT Index = appAtoi(*ParseToken(Str, 0));
        const INT Player = appAtoi(*ParseToken(Str, 0));
        Ar.Log(*GetExtPlayerQueryResult(Index, Player));
        return 1;
    }
    if (ParseCommand(&Str, TEXT("GET_EXT_SERVER_QUERY_RESULTS")))
    {
        const INT Index = appAtoi(*ParseToken(Str, 0));
        Ar.Log(*GetExtServerQueryResult(Index));
        return 1;
    }
    if (ParseCommand(&Str, TEXT("SET_QUERY_FILTER_STRING")))
    {
        // the pc applied it to internet searches only, through the master server
        FilterString = Str;
        return 1;
    }
    // the pc read the argument and did nothing with it
    if (ParseCommand(&Str, TEXT("CHECK_CDKEY")))
        return 1;
    return ParseCommand(&Str, TEXT("GET_CDKEY_RESULT"));
}
