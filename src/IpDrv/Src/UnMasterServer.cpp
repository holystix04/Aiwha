#include <string.h>

#include "UnInternetLink.h"
#include "UnEngineGlobals.h"
#include "GameSpyMgr.h"

// ---------------------------------------------------------------------------------------------- script delegates

// 0x0022dbdf
void AMasterServerClient::eventGetMasterServer(FString& Host, INT& Port)
{
    static FName NAME_GetMasterServer(TEXT("GetMasterServer"), FNAME_Intrinsic);
    struct
    {
        FString Host;
        INT Port;
    } Parms;
    Parms.Host = Host;
    Parms.Port = Port;
    ProcessEvent(FindFunctionChecked(NAME_GetMasterServer), &Parms);
    Host = Parms.Host;
    Port = Parms.Port;
}

// 0x0022d9a2
void AMasterServerClient::delegateOnQueryFinished(BYTE Result, INT Info)
{
    static FName NAME_OnQueryFinished(TEXT("OnQueryFinished"), FNAME_Intrinsic);
    struct
    {
        BYTE Result;
        INT Info;
    } Parms;
    Parms.Result = Result;
    Parms.Info = Info;
    ProcessDelegate(NAME_OnQueryFinished, &__OnQueryFinished__Delegate, &Parms);
}

// 0x0022ecd7
void AMasterServerClient::delegateOnReceivedMOTDData(BYTE Type, const FString& Data)
{
    static FName NAME_OnReceivedMOTDData(TEXT("OnReceivedMOTDData"), FNAME_Intrinsic);
    struct
    {
        BYTE Type;
        FString Data;
    } Parms;
    Parms.Type = Type;
    Parms.Data = Data;
    ProcessDelegate(NAME_OnReceivedMOTDData, &__OnReceivedMOTDData__Delegate, &Parms);
}

static void ZeroLine(FServerResponseLine& Line);

// 0x0022f148. the delegate gets a copy of the line, as the others do, so what the script does to it stays there.
void AMasterServerClient::delegateOnReceivedServer(FServerResponseLine& Server)
{
    static FName NAME_OnReceivedServer(TEXT("OnReceivedServer"), FNAME_Intrinsic);
    FServerResponseLine Parms;
    ZeroLine(Parms);
    Parms = Server;
    ProcessDelegate(NAME_OnReceivedServer, &__OnReceivedServer__Delegate, &Parms);
}

// ---------------------------------------------------------------------------------------------- query serialization

// 0x0022ebb9
static FArchive& operator<<(FArchive& Ar, FQueryData& Data)
{
    Ar << Data.Key;
    Ar << Data.Value;
    Ar.Serialize(&Data.QueryType, 1);
    return Ar;
}

static FArchive& operator<<(FArchive& Ar, FKeyValuePair& Pair)
{
    Ar << Pair.Key;
    Ar << Pair.Value;
    return Ar;
}

// 0x0022f0de
static FArchive& operator<<(FArchive& Ar, FPlayerResponseLine& Line)
{
    Ar.Serialize(&Line.PlayerNum, 4);
    Ar.Serialize(&Line.PlayerID, 4);
    Ar << Line.PlayerName;
    Ar.Serialize(&Line.Ping, 4);
    Ar.Serialize(&Line.Score, 4);
    Ar.Serialize(&Line.StatsID, 4);
    Ar << Line.PlayerInfo;
    return Ar;
}

// 0x0022ee4d
static FArchive& operator<<(FArchive& Ar, FServerResponseLine& Line)
{
    Ar.Serialize(&Line.ServerID, 4);
    Ar << Line.IP;
    Ar.Serialize(&Line.Port, 4);
    Ar.Serialize(&Line.QueryPort, 4);
    Ar << Line.ServerName;
    Ar << Line.MapName;
    Ar << Line.GameType;
    Ar.Serialize(&Line.CurrentPlayers, 4);
    Ar.Serialize(&Line.MaxPlayers, 4);
    Ar.Serialize(&Line.Ping, 4);
    Ar << Line.ServerInfo;
    Ar << Line.PlayerInfo;
    return Ar;
}

// ---------------------------------------------------------------------------------------------- client link

// 0x0022ed4c. writes the autopatch url list out to a file.
static void WriteAutoPatchFile(const TArray<FString>& Urls)
{
    FString Text;
    for (INT i = 0; i < Urls.Num(); i++)
        Text = Text + Urls[i] + TEXT("\n");
    GFileManager->Delete(TEXT("AutoPatch.txt"), 0, 1);
    appSaveStringToFile(Text, TEXT("AutoPatch.txt"));
}

// the link a master server query runs on. vtable 0x003f9dc0.
class FMasterServerClientLink : public FTcpLink
{
public:
    INT Phase;                     // 0x4c, 0 challenge 1 approval 2 result header 3 results
    AMasterServerClient* Owner;    // 0x50
    INT ResultCount;               // 0x54
    INT ResultsReceived;           // 0x58
    BYTE bCompressed;              // 0x5c
    BYTE QueryMode;                // 0x5d, 0 server list, 1 motd
    FString Host;                  // 0x60
    INT MasterPort;                // 0x68

    // 0x0022d900
    FMasterServerClientLink(AMasterServerClient* InOwner)
        : Phase(0)
        , Owner(InOwner)
        , ResultCount(-1)
        , ResultsReceived(0)
    {
        SetLinkMode(TCPMODE_Framed);
    }

    // 0x0022dd16
    void StartQuery(BYTE Mode);

    void OnResolved(FIpAddr Addr) override;
    void OnResolveFailed() override;
    void OnConnectionSucceeded() override;
    void OnConnectionFailed() override;
    void OnClosed() override;
    void OnDataReceived() override;
};

void FMasterServerClientLink::StartQuery(BYTE Mode)
{
    QueryMode = Mode;
    Owner->eventGetMasterServer(Host, MasterPort);
    Resolve(*Host);
}

// 0x0022daca
void FMasterServerClientLink::OnResolved(FIpAddr Addr)
{
    GWarn->Logf(TEXT("Resolved %s -> %s"), *Host, *IpAddrString(Addr, 0));
    Addr.Port = MasterPort;
    Connect(Addr);
}

// 0x0022da78
void FMasterServerClientLink::OnResolveFailed()
{
    GWarn->Logf(TEXT("Failed to resolve '%s'"), *Host);
    Owner->CurrentMasterServer++;
    Owner->SaveConfig(CPF_Config);
    Owner->delegateOnQueryFinished(1, 0);
}

// 0x0022d936
void FMasterServerClientLink::OnConnectionSucceeded()
{
    GWarn->Logf(TEXT("Connection established."));
}

// 0x0022d965
void FMasterServerClientLink::OnConnectionFailed()
{
    GWarn->Logf(TEXT("Connection failed!!"));
    Owner->CurrentMasterServer++;
    Owner->SaveConfig(CPF_Config);
    Owner->delegateOnQueryFinished(1, 0);
}

// 0x0022d9f6
void FMasterServerClientLink::OnClosed()
{
    GWarn->Logf(TEXT("Connection closed!!"));
    if (ResultCount >= 0 && ResultsReceived != ResultCount)
        Owner->delegateOnQueryFinished(2, 0);
}

// 0x0022e13b
void FMasterServerClientLink::OnDataReceived()
{
    while (DataAvailable())
    {
        FArchive& FromMaster = *Reader;
        FArchive& ToMaster = *Writer;

        if (Phase == 0)
        {
            FString Challenge;
            FromMaster << Challenge;
            FString CDKeyHash = GetCDKeyHash();
            FString CDKeyResponse = GetCDKeyResponse(*Challenge);
            FString ClientType(TEXT("CLIENT"));
            INT Version = ENGINE_VERSION;
            // port: the pc sends GRunningOS, the windows version its core.dll found at start (0x10170ae0). the
            // port has none and sends its starting value, 0xff, as the xbox did.
            BYTE Platform = 0xff;
            FString Language(UObject::GetLanguage());
            ToMaster << CDKeyHash;
            ToMaster << CDKeyResponse;
            ToMaster << ClientType;
            ToMaster.Serialize(&Version, 4);
            ToMaster.Serialize(&Platform, 1);
            ToMaster << Language;
            ToMaster.Flush();
            Phase = 1;
        }
        else if (Phase == 1)
        {
            FString Reply;
            FromMaster << Reply;
            if (Reply == TEXT("APPROVED"))
            {
                ToMaster.Serialize(&QueryMode, 1);
                if (QueryMode == 0)
                    ToMaster << Owner->Query;
                ToMaster.Flush();
                Phase = 2;
            }
            else if (Reply == TEXT("UPGRADE"))
            {
                INT Version = 0;
                FromMaster.Serialize(&Version, 4);
                TArray<FString> Urls;
                FromMaster << Urls;
                FString Motd;
                FromMaster << Motd;
                WriteAutoPatchFile(Urls);
                Owner->delegateOnReceivedMOTDData(1, FString::Printf(TEXT("%d"), Version));
                Owner->delegateOnReceivedMOTDData(0, Motd);
                Owner->delegateOnQueryFinished(4, Version);
            }
            else if (Reply == TEXT("MSLIST"))
            {
                TArray<FString> Addresses;
                TArray<INT> Ports;
                FromMaster << Addresses;
                FromMaster << Ports;
                for (INT i = 0; i < 5; i++)
                {
                    Owner->MasterServerAddress[i] = i < Addresses.Num() ? Addresses[i] : FString();
                    Owner->MasterServerPort[i] = i < Ports.Num() ? Ports[i] : 0;
                }
                Owner->CurrentMasterServer = 0;
                Owner->SaveConfig(CPF_Config);
                Owner->delegateOnQueryFinished(1, 0);
            }
            else
            {
                const UBOOL bDenied = Reply == TEXT("DENIED");
                if (!bDenied)
                {
                    Owner->CurrentMasterServer++;
                    Owner->SaveConfig(CPF_Config);
                }
                Owner->delegateOnQueryFinished(!bDenied, 0);
            }
        }
        else if (Phase == 2)
        {
            if (QueryMode == 0)
            {
                FromMaster.Serialize(&ResultCount, 4);
                FromMaster.Serialize(&bCompressed, 1);
                Owner->ResultCount = ResultCount;
                if (ResultCount >= 1)
                {
                    Phase = 3;
                    continue;
                }
                Owner->delegateOnQueryFinished(3, 0);
                Close(0);
            }
            else if (QueryMode == 1)
            {
                FString Motd;
                INT Version = 0;
                FromMaster << Motd;
                FromMaster.Serialize(&Version, 4);
                Owner->delegateOnReceivedMOTDData(0, Motd);
                if (Version != 0)
                {
                    TArray<FString> Urls;
                    FromMaster << Urls;
                    WriteAutoPatchFile(Urls);
                    Owner->delegateOnReceivedMOTDData(2, FString::Printf(TEXT("%d"), Version));
                }
                Owner->delegateOnQueryFinished(3, 0);
                Close(0);
            }
        }
        else if (Phase == 3)
        {
            if (ResultsReceived < ResultCount)
            {
                ResultsReceived++;
                FServerResponseLine Line;
                ZeroLine(Line);
                if (!bCompressed)
                {
                    FromMaster << Line;
                }
                else
                {
                    INT Ip = 0;
                    _WORD Port = 0;
                    _WORD QueryPort = 0;
                    FromMaster.Serialize(&Ip, 4);
                    FromMaster.Serialize(&Port, 2);
                    FromMaster.Serialize(&QueryPort, 2);
                    if (FromMaster.IsError())
                    {
                        Close(0);
                        return;
                    }
                    FromMaster << Line.ServerName;
                    if (Line.ServerName.Len() == 25)
                        Line.ServerName = Line.ServerName + TEXT("....");
                    if (FromMaster.IsError())
                    {
                        Close(0);
                        return;
                    }
                    FromMaster << Line.MapName;
                    if (FromMaster.IsError())
                    {
                        Close(0);
                        return;
                    }
                    // pc (ipdrv 0x1070abf0): the code is read into the line, so one that is not listed below stays there
                    FromMaster << Line.GameType;
                    BYTE Current = 0;
                    BYTE Max = 0;
                    FromMaster.Serialize(&Current, 1);
                    FromMaster.Serialize(&Max, 1);

                    const INT Dash = Line.MapName.InStr(TEXT("-"));
                    const UBOOL bPrefixed = Dash == 2 || Dash == 3;
                    if (Line.GameType == TEXT("0"))
                    {
                        Line.GameType = TEXT("xDeathMatch");
                        if (!bPrefixed)
                            Line.MapName = FString(TEXT("DM-")) + Line.MapName;
                    }
                    else if (Line.GameType == TEXT("1"))
                    {
                        Line.GameType = TEXT("xCTFGame");
                        if (!bPrefixed)
                            Line.MapName = FString(TEXT("CTF-")) + Line.MapName;
                    }
                    else if (Line.GameType == TEXT("2"))
                    {
                        Line.GameType = TEXT("xBombingRun");
                        if (!bPrefixed)
                            Line.MapName = FString(TEXT("BR-")) + Line.MapName;
                    }
                    else if (Line.GameType == TEXT("3"))
                    {
                        Line.GameType = TEXT("xTeamGame");
                        if (!bPrefixed)
                            Line.MapName = FString(TEXT("DM-")) + Line.MapName;
                    }
                    else if (Line.GameType == TEXT("4"))
                    {
                        Line.GameType = TEXT("xDoubleDom");
                        if (!bPrefixed)
                            Line.MapName = FString(TEXT("DOM-")) + Line.MapName;
                    }

                    FIpAddr Addr;
                    Addr.Addr = htonl(Ip);
                    Addr.Port = 0;
                    Line.IP = IpAddrString(Addr, 0);
                    Line.Port = Port;
                    Line.QueryPort = QueryPort;
                    Line.CurrentPlayers = Current;
                    Line.MaxPlayers = Max;
                }
                Owner->delegateOnReceivedServer(Line);
            }
            if (ResultsReceived == ResultCount)
            {
                Owner->delegateOnQueryFinished(3, 0);
                Close(0);
            }
        }
    }
}

// ---------------------------------------------------------------------------------------------- server ping link

// one outstanding ping or query. 0x68 bytes on the xbox.
struct FPingRecord
{
    INT ListID;                 // 0x00
    BYTE PingCause;             // 0x04, 2 is the only cause that retries
    BYTE QueryType;             // 0x05
    FIpAddr Addr;               // 0x08
    DOUBLE StartTime;           // 0x10
    FServerResponseLine Line;   // 0x18
    UBOOL bReceived;            // 0x60
    INT Retries;                // 0x64
};

// the udp link pings and rule and player queries run on. vtable 0x003f9f70.
class FServerQueryLink : public FUdpLink
{
public:
    AServerQueryClient* Owner;  // 0x28
    TArray<FPingRecord> Pings;  // 0x2c

    // 0x0022f235
    FServerQueryLink(AServerQueryClient* InOwner, INT InPort)
        : Owner(InOwner)
    {
        BindPort(InPort);
    }

    // 0x0022e01b
    void SendPing(INT ListID, BYTE PingCause, FIpAddr Addr, BYTE QueryType, const FServerResponseLine& Line);

    // 0x0022f963
    void Poll() override;
    // 0x0022f279
    void OnReceivedData(FIpAddr Addr, BYTE* Buffer, INT Count) override;
};

// 0x0022d784
static UBOOL SameAddr(const FIpAddr& A, const FIpAddr& B)
{
    return A.Addr == B.Addr && A.Port == B.Port;
}

// 0x00229e61, the temporaries have NoInit members
static void ZeroLine(FServerResponseLine& Line)
{
    memset(static_cast<void*>(&Line), 0, sizeof(Line));
}

// 0x0022f8f3
void AServerQueryClient::delegateOnReceivedPingInfo(INT ListID, BYTE PingCause, const FServerResponseLine& Server)
{
    static FName NAME_OnReceivedPingInfo(TEXT("OnReceivedPingInfo"), FNAME_Intrinsic);
    struct
    {
        INT ListID;
        BYTE PingCause;
        FServerResponseLine Server;
    } Parms;
    ZeroLine(Parms.Server);
    Parms.ListID = ListID;
    Parms.PingCause = PingCause;
    Parms.Server = Server;
    ProcessDelegate(NAME_OnReceivedPingInfo, &__OnReceivedPingInfo__Delegate, &Parms);
}

// 0x0022fa6f
void AServerQueryClient::delegateOnPingTimeout(INT ListID, BYTE PingCause)
{
    static FName NAME_OnPingTimeout(TEXT("OnPingTimeout"), FNAME_Intrinsic);
    struct
    {
        INT ListID;
        BYTE PingCause;
    } Parms;
    Parms.ListID = ListID;
    Parms.PingCause = PingCause;
    ProcessDelegate(NAME_OnPingTimeout, &__OnPingTimeout__Delegate, &Parms);
}

// a record is reused when the address matches. bReceived is not cleared then, as on the xbox.
void FServerQueryLink::SendPing(INT ListID, BYTE PingCause, FIpAddr Addr, BYTE QueryType, const FServerResponseLine& Line)
{
    INT Index = 0;
    for (; Index < Pings.Num(); Index++)
        if (SameAddr(Pings[Index].Addr, Addr))
            break;
    if (Index == Pings.Num())
        Index = Pings.AddZeroed();

    FPingRecord& Rec = Pings[Index];
    Rec.Retries = 0;
    Rec.StartTime = appSeconds();
    Rec.Addr = Addr;
    Rec.Line = Line;
    Rec.ListID = ListID;
    Rec.PingCause = PingCause;
    Rec.QueryType = QueryType;

    FArchiveUdpWriter Writer(this, Addr);
    Writer.Serialize(&QueryType, 1);
    Writer.Flush();
    if (QueryType == 3)
    {
        QueryType = 0;
        Writer.Serialize(&QueryType, 1);
        Writer.Flush();
    }
}

void FServerQueryLink::Poll()
{
    for (INT Index = 0; Index < Pings.Num(); Index++)
    {
        if (!(Pings[Index].StartTime + 1.5 < appSeconds()))
            continue;

        FPingRecord& Rec = Pings[Index];
        if (!Rec.bReceived && Rec.Addr.Addr != -1)
        {
            if (Rec.PingCause == 2 && Rec.Retries < 1)
            {
                Rec.Retries++;
                Rec.StartTime = appSeconds();
                BYTE QueryType = Rec.QueryType;
                FArchiveUdpWriter Writer(this, Rec.Addr);
                Writer.Serialize(&QueryType, 1);
                Writer.Flush();
                continue;
            }
            Owner->delegateOnPingTimeout(Rec.ListID, Rec.PingCause);
        }
        Pings.Remove(Index--);
    }
    FUdpLink::Poll();
}

void FServerQueryLink::OnReceivedData(FIpAddr Addr, BYTE* Buffer, INT Count)
{
    FArchiveUdpReader Reader(Buffer, Count);

    INT Found = 0;
    INT Broadcast = -1;
    for (; Found < Pings.Num(); Found++)
    {
        if (SameAddr(Pings[Found].Addr, Addr))
            break;
        if (Pings[Found].Addr.Addr == -1)
            Broadcast = Found;
    }

    FServerResponseLine* Line = nullptr;
    INT PingMs = 9999;
    if (Found < Pings.Num())
    {
        const FLOAT Ms = static_cast<FLOAT>((appSeconds() - Pings[Found].StartTime) * 1000.0);
        PingMs = appRound(Ms);
        Line = &Pings[Found].Line;
        Pings[Found].bReceived = 1;
    }
    else if (Broadcast >= 0)
    {
        const FLOAT Ms = static_cast<FLOAT>((appSeconds() - Pings[Broadcast].StartTime) * 1000.0);
        PingMs = appRound(Ms);
    }

    BYTE Code = 0;
    Reader.Serialize(&Code, 1);
    if (Reader.IsError())
    {
        GWarn->Logf(TEXT("Received bad UDP ping data from %s (%d bytes)"), *IpAddrString(Addr, 1), Count);
        return;
    }

    if (Code == 0)
    {
        FServerResponseLine Reply;
        ZeroLine(Reply);
        Reader << Reply;
        Reply.Ping = PingMs;
        Reply.IP = IpAddrString(Addr, 0);
        Reply.QueryPort = Addr.Port;

        if (!Line)
        {
            Owner->delegateOnReceivedPingInfo(-1, 0, Reply);
            return;
        }

        const FPingRecord& Rec = Pings[Found];
        if (Rec.QueryType != 0)
        {
            if (Pings.Num() > 5)
            {
                Reply.CurrentPlayers = Line->CurrentPlayers;
                Reply.MaxPlayers = Line->MaxPlayers;
                Reply.MapName = Line->MapName;
                Reply.Ping = Line->Ping;
            }
            else if (Line->Ping < 9999)
            {
                Reply.Ping = Line->Ping;
            }
        }
        if (Reply.MapName.Caps() == Line->MapName.Caps())
            Reply.MapName = Line->MapName;
        Reply.PlayerInfo = Line->PlayerInfo;
        Reply.ServerInfo = Line->ServerInfo;
        Owner->delegateOnReceivedPingInfo(Rec.ListID, Rec.PingCause, Reply);
    }
    else if (Code == 1)
    {
        if (!Line)
        {
            GWarn->Logf(TEXT("Couldn't find outstanding request for rules from %s"), *IpAddrString(Addr, 1));
            return;
        }

        TArray<FKeyValuePair> Rules;
        while (!Reader.AtEnd() && !Reader.IsError())
        {
            const INT Rule = Rules.AddZeroed();
            Reader << Rules[Rule].Key;
            Reader << Rules[Rule].Value;
        }

        // drop what we already have, and note whether the server sent an "IP" rule
        UBOOL bHaveIP = 0;
        for (INT i = 0; i < Line->ServerInfo.Num(); i++)
        {
            for (INT j = 0; j < Rules.Num(); j++)
            {
                if (Line->ServerInfo[i].Key == Rules[j].Key && Line->ServerInfo[i].Value == Rules[j].Value)
                    Rules.Remove(j--);
            }
            if (Line->ServerInfo[i].Key == TEXT("IP"))
                bHaveIP = 1;
        }

        for (INT i = 0; i < Rules.Num(); i++)
        {
            const INT Added = Line->ServerInfo.AddZeroed();
            Line->ServerInfo[Added].Key = Rules[i].Key;
            Line->ServerInfo[Added].Value = Rules[i].Value;
        }

        if (!bHaveIP)
        {
            const INT Added = Line->ServerInfo.AddZeroed();
            Line->ServerInfo[Added].Key = TEXT("IP");
            Line->ServerInfo[Added].Value = FString::Printf(TEXT("%s:%d"), *Line->IP, Line->Port);
        }

        Owner->delegateOnReceivedPingInfo(Pings[Found].ListID, Pings[Found].PingCause, *Line);
    }
    else if (Code == 2)
    {
        if (!Line)
        {
            GWarn->Logf(TEXT("Couldn't find outstanding request for players from %s"), *IpAddrString(Addr, 1));
            return;
        }

        TArray<FPlayerResponseLine> Players;
        while (!Reader.AtEnd() && !Reader.IsError())
        {
            const INT Player = Players.AddZeroed();
            Reader << Players[Player];
        }

        for (INT i = 0; i < Players.Num(); i++)
        {
            for (INT j = 0; j < Line->PlayerInfo.Num(); j++)
            {
                if (Line->PlayerInfo[j].PlayerNum == Players[i].PlayerNum)
                    Line->PlayerInfo.Remove(j--);
            }
        }

        for (INT i = 0; i < Players.Num(); i++)
        {
            const INT Added = Line->PlayerInfo.AddZeroed();
            Line->PlayerInfo[Added].PlayerNum = Players[i].PlayerNum;
            Line->PlayerInfo[Added].PlayerID = Players[i].PlayerID;
            Line->PlayerInfo[Added].PlayerName = Players[i].PlayerName;
            Line->PlayerInfo[Added].Ping = Players[i].Ping;
            Line->PlayerInfo[Added].Score = Players[i].Score;
            Line->PlayerInfo[Added].StatsID = Players[i].StatsID;
            Line->PlayerInfo[Added].PlayerInfo = Players[i].PlayerInfo;
        }

        Owner->delegateOnReceivedPingInfo(Pings[Found].ListID, Pings[Found].PingCause, *Line);
    }
}

// ---------------------------------------------------------------------------------------------- uplink link

// what the uplink knows about one client connection. 0x10 bytes on the xbox.
struct FUplinkAuthState
{
    BYTE bResponded;        // 0x00
    INT ChallengeNum;       // 0x04
    FString Challenge;      // 0x08
};

// the pc's GameSpy manager, made when the uplink registers the server (0x1072af2c on the pc)
static GameSpyMgr* GGameSpy = nullptr;

// the master server uplink's link: the cd key checks on client connections, which the pc hands to its GameSpy
// manager. nothing here connects anywhere. vtable 0x003fa068.
class FMasterServerUplinkLink : public FTcpLink
{
public:
    AMasterServerUplink* Owner;                         // 0x4c
    TArray<FString> PendingResponses;                   // 0x50, addresses still owing a cd key response
    TMap<UNetConnection*, FUplinkAuthState> AuthStates; // 0x58
    enum { MAX_LOCAL_IDS = 0x80 };
    INT LocalIDs[MAX_LOCAL_IDS];                        // 0x68, the GameSpy ids of the keys that passed, -1 free
    DOUBLE LastRefresh;                                 // 0x268

    // 0x0022ff50; the pc's 0x1070e120
    FMasterServerUplinkLink(AMasterServerUplink* InOwner)
        : Owner(InOwner)
        , LastRefresh(-5.0)
    {
        for (INT i = 0; i < MAX_LOCAL_IDS; i++)
            LocalIDs[i] = -1;
    }

    // 0x002300b2. no call into FTcpLink::Poll.
    UBOOL Poll(INT WaitTime) override
    {
        CheckOutstandingChallenges();
        CheckRefresh();
        return 1;
    }

    // 0x002300c8; the pc's 0x1070e440 also hands each response to GameSpy
    void CheckOutstandingChallenges();
    // 0x0023029f; the pc's 0x1070e6a0 also gives each client a GameSpy id and releases the keys of those gone
    void CheckRefresh();
    // 0x002304e1; the pc's 0x1070ea10
    void ChallengeClient(const TCHAR* Address, const TCHAR* Challenge);
    // 0x002305a9; the pc's 0x1070d7d0
    UNetConnection* FindClient(const TCHAR* Address);
    // the pc's 0x1070dc10. disconnects a client whose key did not pass.
    void ClientAuthFailed(const TCHAR* Address);
    // the pc's 0x1070de10, the GameSpy manager's callback for a key check
    static void AuthCallback(INT LocalID, bool bOk, void* Data);
};

void FMasterServerUplinkLink::CheckOutstandingChallenges()
{
    UNetDriver* Driver = Owner->XLevel->NetDriver;
    if (PendingResponses.Num() == 0 || !Driver)
        return;

    for (INT i = 0; i < Driver->ClientConnections.Num(); i++)
    {
        UNetConnection* Conn = Driver->ClientConnections[i];
        if (Conn->CDKeyResponse.Len() == 0)
            continue;

        FString Address = Conn->LowLevelGetRemoteAddress();
        INT Pending = -1;
        for (INT j = 0; j < PendingResponses.Num(); j++)
        {
            if (PendingResponses[j] == Address)
            {
                Pending = j;
                break;
            }
        }
        if (Pending == -1)
            continue;

        FString Response = Conn->CDKeyResponse;
        GLog->Logf(TEXT("Received cdkeyresp: %s, from %s"), *Response, *Address);

        FUplinkAuthState* State = AuthStates.Find(Conn);
        if (!State)
        {
            GLog->Logf(TEXT("ERROR: MasterServerUplink - AuthState state is nil"));
        }
        else
        {
            // port: the pc reads the address through its connection's slot 0x84, which the engine's class lacks
            const DWORD RemoteIp = static_cast<UTcpipConnection*>(Conn)->LowLevelGetRemoteAddressUInt();
            State->bResponded = 1;
            if (GGameSpy)
                GGameSpy->AuthCDKey(State->ChallengeNum, RemoteIp, State->Challenge, Response);
        }
        PendingResponses.Remove(Pending);
    }
}

UNetConnection* FMasterServerUplinkLink::FindClient(const TCHAR* Address)
{
    UNetDriver* Driver = Owner->XLevel->NetDriver;
    if (Driver)
    {
        for (INT i = 0; i < Driver->ClientConnections.Num(); i++)
        {
            FString Remote = Driver->ClientConnections[i]->LowLevelGetRemoteAddress();
            if (appStrcmp(*Remote, Address) == 0)
                return Driver->ClientConnections[i];
        }
    }
    return nullptr;
}

// 0x0023062e
static void EventClientValidate(AActor* Controller, const TCHAR* Challenge)
{
    static FName NAME_ClientValidate(TEXT("ClientValidate"), FNAME_Intrinsic);
    FString Parms(Challenge);
    Controller->ProcessEvent(Controller->FindFunctionChecked(NAME_ClientValidate), &Parms);
}

// the pc's APlayerController::ClientSetBadCDKey, an engine.dll event thunk
static void EventClientSetBadCDKey(APlayerController* Controller, UBOOL bSet)
{
    static FName NAME_ClientSetBadCDKey(TEXT("ClientSetBadCDKey"), FNAME_Intrinsic);
    UBOOL Parms = bSet;
    Controller->ProcessEvent(Controller->FindFunctionChecked(NAME_ClientSetBadCDKey), &Parms);
}

void FMasterServerUplinkLink::ChallengeClient(const TCHAR* Address, const TCHAR* Challenge)
{
    UNetConnection* Conn = FindClient(Address);
    if (!Conn)
        return;

    GWarn->Logf(TEXT("Calling ClientValidate for client %s"), Address);
    Conn->CDKeyResponse = TEXT("");
    if (Conn->Actor && Conn->Actor->IsA(APlayerController::StaticClass()))
        EventClientValidate(Conn->Actor, Challenge);
    new (&PendingResponses[PendingResponses.AddZeroed()]) FString(Address);
}

void FMasterServerUplinkLink::ClientAuthFailed(const TCHAR* Address)
{
    PendingResponses.RemoveItem(FString(Address));
    UNetConnection* Conn = FindClient(Address);
    if (!Conn)
    {
        GWarn->Logf(TEXT("Disconnect of client %s failed"), Address);
        return;
    }
    GWarn->Logf(TEXT("Client %s failed auth.  disconnecting"), Address);
    APlayerController* Controller = static_cast<APlayerController*>(Conn->Actor);
    Controller->eventClientMessage(FString(TEXT("Your CD key is invalid or in use by another player.")), NAME_None);
    GLog->Logf(TEXT("Calling ClientSetBadCDKey on connection - %s %s %s"), appTimestamp(1, 1), *Conn->LowLevelGetRemoteAddress(), Conn->GetName());
    EventClientSetBadCDKey(Controller, 1);
    Conn->Log(TEXT("BADCDKEY"));
    Conn->FlushNet();
    delete Conn;
}

void FMasterServerUplinkLink::AuthCallback(INT LocalID, bool bOk, void* Data)
{
    FMasterServerUplinkLink* Link = static_cast<FMasterServerUplinkLink*>(Data);
    UNetConnection* Conn = nullptr;
    UBOOL bFound = 0;
    for (INT i = 0; i < Link->AuthStates.Num(); i++)
    {
        if (Link->AuthStates.ValueAt(i).ChallengeNum == LocalID)
        {
            Conn = Link->AuthStates.KeyAt(i);
            bFound = 1;
            break;
        }
    }
    if (!bFound)
    {
        GLog->Logf(TEXT("ERROR: MasterServerUplink::AuthCallback - Connection Not Found"));
        return;
    }
    if (bOk)
    {
        // the key passed: hold its id until the client is gone
        for (INT i = 0; i < MAX_LOCAL_IDS; i++)
        {
            if (Link->LocalIDs[i] < 0)
            {
                Link->LocalIDs[i] = Conn->CDKeyLocalID;
                return;
            }
        }
        GLog->Logf(TEXT("ERROR: MasterServerUplink encountered more simultaneous connections than it is prepared for, losing a cd key localid"));
        return;
    }
    if (!Conn)
    {
        GLog->Logf(TEXT("ERROR: MasterServerUplink::AuthCallback - foundConn is 0!?  that's bad"));
        return;
    }
    Link->ClientAuthFailed(*Conn->LowLevelGetRemoteAddress());
}

// 0x00230494
static void EventRefresh(AActor* Owner)
{
    static FName NAME_Refresh(TEXT("Refresh"), FNAME_Intrinsic);
    Owner->ProcessEvent(Owner->FindFunctionChecked(NAME_Refresh), nullptr);
}

void FMasterServerUplinkLink::CheckRefresh()
{
    if (!(appSeconds() - LastRefresh > 5.0))
        return;
    LastRefresh = appSeconds();
    EventRefresh(Owner);

    // the ids of the clients still here
    INT Active[MAX_LOCAL_IDS] = {};
    INT NumActive = 0;
    UNetDriver* Driver = Owner->XLevel->NetDriver;
    if (Driver)
    {
        TMap<UNetConnection*, FUplinkAuthState> NewStates;
        for (INT i = 0; i < Driver->ClientConnections.Num(); i++)
        {
            UNetConnection* Conn = Driver->ClientConnections[i];
            if (!Conn->Actor)
                continue;

            FString Address = Conn->LowLevelGetRemoteAddress();
            FUplinkAuthState* Found = AuthStates.Find(Conn);
            if (Found && Conn->CDKeyLocalID >= 0)
            {
                // the pc writes past the array with more than 0x80 clients
                if (NumActive < MAX_LOCAL_IDS)
                    Active[NumActive++] = Conn->CDKeyLocalID;
                NewStates.Set(Conn, *Found);
                continue;
            }

            FUplinkAuthState State;
            State.bResponded = 0;
            State.ChallengeNum = -1;
            if (GGameSpy)
            {
                State.ChallengeNum = GGameSpy->GetLocalID();
                Conn->CDKeyLocalID = State.ChallengeNum;
            }
            TCHAR Challenge[9];
            for (INT j = 0; j < 8; j++)
            {
                // % 9 and % 25, so 9 and Z never come up. as on the xbox.
                if (rand() % 2 == 0)
                    Challenge[j] = static_cast<TCHAR>(rand() % 9 + '0');
                else
                    Challenge[j] = static_cast<TCHAR>(rand() % 25 + 'A');
            }
            Challenge[8] = 0;
            State.Challenge = Challenge;
            NewStates.Set(Conn, State);
            ChallengeClient(*Address, Challenge);
            GLog->Logf(TEXT("New connection found: %x %s %d %s"), static_cast<INT>(reinterpret_cast<uintptr_t>(Conn)),
                       *Address, State.ChallengeNum, Challenge);
        }
        AuthStates = NewStates;
    }

    // give back the keys of the clients that left
    for (INT i = 0; i < MAX_LOCAL_IDS; i++)
    {
        if (LocalIDs[i] < 0)
            continue;
        UBOOL bActive = 0;
        for (INT j = 0; j < NumActive && !bActive; j++)
            bActive = (LocalIDs[i] == Active[j]);
        if (!bActive)
        {
            GLog->Logf(TEXT("Releasing CDKey for client %d"), LocalIDs[i]);
            GGameSpy->ReleaseCDKey(LocalIDs[i]);
            LocalIDs[i] = -1;
        }
    }
}

// ---------------------------------------------------------------------------------------------- natives

// 0x0022ffd8
void AMasterServerUplink::execReconnect(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (!LinkPtr)
        LinkPtr = new FMasterServerUplinkLink(this);
}

// the pc's 0x1070df90. the xbox's was empty.
void AMasterServerUplink::execGameSpyRegister(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (GGameSpy)
        return;
    GGameSpy = new GameSpyMgr(GEngine, CheckCDKey);
    GGameSpy->RegisterGame(AdvertiseServer);
    if (LinkPtr)
        GGameSpy->SetUplinkCB(&FMasterServerUplinkLink::AuthCallback, LinkPtr);
}

// the pc's 0x1070d4b0. the xbox's was empty.
void AMasterServerUplink::execGameSpyUnRegister(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (GGameSpy)
        GGameSpy->UnRegisterGame();
}

// the pc's 0x1070d4f0. the xbox's read its argument and did nothing.
void AMasterServerUplink::execGameSpyThink(FFrame& Stack, RESULT_DECL)
{
    P_GET_FLOAT(Delta);
    P_FINISH;
    if (GGameSpy)
        GGameSpy->Tick(Delta);
}

// 0x0023002d. the line is dropped.
void AMasterServerUplink::execLogStatLine(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Line);
    P_FINISH;
    if (!LinkPtr)
        LinkPtr = new FMasterServerUplinkLink(this);
}


void AServerQueryClient::CreatePingLink()
{
    if (!LinkPtr && (!bLANQuery || LANPort >= 0))
        LinkPtr = new FServerQueryLink(this, bLANQuery ? LANPort : 0);
}

// 0x0022fb77
void AServerQueryClient::execPingServer(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(ListID);
    P_GET_BYTE(PingCause);
    P_GET_STR(IP);
    P_GET_INT(Port);
    P_GET_BYTE(QueryType);
    FServerResponseLine CurrentState;
    ZeroLine(CurrentState);
    Stack.Step(Stack.Object, &CurrentState);
    P_FINISH;

    CreatePingLink();
    FIpAddr Addr = MakeIpAddr(*IP, Port);
    if (IP == TEXT("BROADCAST"))
        Addr.Addr = -1;
    static_cast<FServerQueryLink*>(LinkPtr)->SendPing(ListID, PingCause, Addr, QueryType, CurrentState);
}

// 0x0022fcbf
void AServerQueryClient::execCancelPings(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    CreatePingLink();
    static_cast<FServerQueryLink*>(LinkPtr)->Pings.Empty();
}


// 0x0022d7b9
void AMasterServerLink::execPoll(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(WaitTime);
    P_FINISH;
    *static_cast<DWORD*>(Result) = Poll(WaitTime);
}

UBOOL AServerQueryClient::Poll(INT WaitTime)
{
    if (LinkPtr)
        static_cast<FUdpLink*>(LinkPtr)->Poll();
    return 0;
}

void AServerQueryClient::Destroy()
{
    delete LinkPtr;
    LinkPtr = nullptr;
    Super::Destroy();
}

void AServerQueryClient::PostScriptDestroyed()
{
    delete LinkPtr;
    LinkPtr = nullptr;
}

UBOOL AMasterServerClient::Poll(INT WaitTime)
{
    AServerQueryClient::Poll(WaitTime);
    if (MSLinkPtr)
        return static_cast<FTcpLink*>(MSLinkPtr)->Poll(WaitTime);
    return 0;
}

void AMasterServerClient::Destroy()
{
    delete MSLinkPtr;
    MSLinkPtr = nullptr;
    AServerQueryClient::Destroy();
}

void AMasterServerClient::PostScriptDestroyed()
{
    AServerQueryClient::PostScriptDestroyed();
    delete MSLinkPtr;
    MSLinkPtr = nullptr;
}

UBOOL AMasterServerUplink::Poll(INT WaitTime)
{
    if (LinkPtr)
        return static_cast<FTcpLink*>(LinkPtr)->Poll(WaitTime);
    return 0;
}

// the pc's 0x1070da40 also ends the GameSpy manager
void AMasterServerUplink::Destroy()
{
    delete LinkPtr;
    LinkPtr = nullptr;
    if (GGameSpy)
    {
        delete GGameSpy;
        GGameSpy = nullptr;
    }
    Super::Destroy();
}

void AMasterServerUplink::PostScriptDestroyed()
{
    delete LinkPtr;
    LinkPtr = nullptr;
}

void AMasterServerClient::CreateQueryLink()
{
    CreatePingLink();
    delete MSLinkPtr;
    MSLinkPtr = new FMasterServerClientLink(this);
}

// 0x0022fd3a
void AMasterServerClient::execStartQuery(FFrame& Stack, RESULT_DECL)
{
    P_GET_BYTE(Mode);
    P_FINISH;
    CreateQueryLink();
    ResultCount = 0;
    static_cast<FMasterServerClientLink*>(MSLinkPtr)->StartQuery(Mode);
}

// 0x0022d834
void AMasterServerClient::execStop(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    delete MSLinkPtr;
    MSLinkPtr = nullptr;
}

// 0x0022d870; the pc's 0x10709de0
void AMasterServerClient::execLaunchAutoUpdate(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    // port: the pc starts its installer, appLaunchURL("Setup.exe", "autopatch"), before it quits. the port has
    // none, and the master server that asked for it is gone; it quits, as the xbox did.
    appRequestExit(0);
}
