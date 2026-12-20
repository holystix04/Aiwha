#include <cstdio>
#include <cstring>

#include "IpDrvClasses.h"
#include "UnNetBunch.h"

#define CPP_PROPERTY(Name) static_cast<INT>(reinterpret_cast<BYTE*>(&this->Name) - reinterpret_cast<BYTE*>(static_cast<UObject*>(this)))

namespace
{
    // 0x004e7348 and on. the ports client drivers hold, so two clients on one machine get different ones.
    INT  GNumUsedPorts;
    INT  GUsedPorts[10];
    // 0x004e7379
    UBOOL GUsedPortsInited;

    // 0x004e7288, the two remote keys a client can hold
    FSessionKey GRemoteKeys[2];
    // 0x004e7308, the host's own key
    FSessionKey GHostKey;
    // 0x004e7378, set when translating the host's address failed
    UBOOL GNeedRetryXNet;

    UTcpNetDriver* DriverDefaults(UTcpNetDriver* Driver)
    {
        return static_cast<UTcpNetDriver*>(Driver->GetClass()->GetDefaultObject());
    }

    // 0x0022b5b3
    void StringToBytes(BYTE* Out, DWORD Size, const FString& Text)
    {
        TCHAR Buffer[1024];
        appStrncpy(Buffer, *Text, ARRAY_COUNT(Buffer));
        TCHAR* Field = appStrstr(Buffer, TEXT("."));
        if (!Field)
        {
            GLog->Logf(TEXT("StringToBytes failed: insufficient data."));
            return;
        }
        *Field = 0;
        DWORD Got = 0;
        sscanf(Buffer, "%X", &Got);
        if (Got != Size)
        {
            GLog->Logf(TEXT("StringToBytes failed: expected %d bytes got %d"), Size, Got);
            return;
        }
        Field++;
        DWORD Words = Size >> 2;
        for (DWORD i = 0; i < Words; i++)
        {
            TCHAR* End = appStrstr(Field, TEXT("."));
            if (End)
                *End = 0;
            DWORD Word = 0;
            sscanf(Field, "%X", &Word);
            memcpy(Out, &Word, 4);
            Out += 4;
            Field = End + 1;
        }
        DWORD Left = Size - Words * 4;
        if (Left != 0)
        {
            TCHAR* End = appStrstr(Field, TEXT("."));
            if (End)
                *End = 0;
            DWORD Word = 0;
            sscanf(Field, "%X", &Word);
            memcpy(Out, &Word, Left);
        }
    }

    // 0x0022b1b6
    void ReleaseKey(FSessionKey* Key)
    {
        if (UNetDriver::GetNetworkState() == 2 && Key && Key->RefCount && --Key->RefCount == 0)
        {
            GLog->Logf(NAME_Log, TEXT("XNetUnregisterKey(HostKey)"));
            XNetUnregisterKey(Key->Id);
        }
    }

    // 0x0022b4d4
    void ReleaseHostKey()
    {
        ReleaseKey(GHostKey.RefCount ? &GHostKey : nullptr);
    }

    void WaitForTitleAddr(BYTE* Addr)
    {
        INT Status;
        do
            Status = XNetGetTitleXnAddr(Addr);
        while (Status == 0);
        if (Status == 1)
            GLog->Logf(NAME_Error, TEXT("XNetGetTitleXnAddr failed!"));
    }

    // 0x0022b3ee
    void RegisterHostKey(const BYTE* Id, const BYTE* Key)
    {
        if (UNetDriver::GetNetworkState() != 2)
            return;
        if (GHostKey.RefCount != 0)
        {
            if (memcmp(GHostKey.Id, Id, 8) == 0 && memcmp(GHostKey.Key, Key, 16) == 0)
            {
                GHostKey.RefCount++;
                return;
            }
            GLog->Logf(NAME_Log, TEXT("XNetUnregisterKey(HostKey) and release QOS listen."));
            XNetQosListen(GHostKey.Id, 0, 0, 0, 0x10);
            XNetUnregisterKey(GHostKey.Id);
        }
        memcpy(GHostKey.Id, Id, 8);
        memcpy(GHostKey.Key, Key, 16);
        GHostKey.RefCount = 1;
        WaitForTitleAddr(GHostKey.XnAddr);
        if (XNetQosListen(GHostKey.Id, 0, 0, 0, 1) == 0)
            GLog->Logf(TEXT("Host is listening for QOS packets."));
    }
}

// 0x0022c222. "SIZE.WORD.WORD...", in hex.
FString BytesToString(const BYTE* Data, DWORD Size)
{
    FString Out = FString::Printf(TEXT("%X"), Size);
    for (DWORD i = Size >> 2; i != 0; i--)
    {
        DWORD Word;
        memcpy(&Word, Data, 4);
        Out += FString::Printf(TEXT(".%X"), Word);
        Data += 4;
    }
    INT Left = static_cast<INT>(Size - (Size >> 2) * 4);
    if (Left != 0)
    {
        DWORD Word = 0;
        for (INT i = 0; i < Left; i++)
            Word |= static_cast<DWORD>(*Data++) << (i * 8);
        Out += FString::Printf(TEXT(".%X"), Word);
    }
    return Out;
}

// 0x0022b1a0. null until a host key was created.
FSessionKey* GetHostSessionKey()
{
    return GHostKey.RefCount ? &GHostKey : nullptr;
}

// 0x0022bb8a
void UTcpNetDriver::ClearStoredHostInfo()
{
    if (GetNetworkState() != 2)
        return;
    UTcpNetDriver* Defaults = DriverDefaults(this);
    Defaults->StoredHostInfo = 0;
    Defaults->StoredHostSessionID = FString();
    Defaults->StoredHostExchangeKey = FString();
    Defaults->SaveConfig();
}

// 0x0022bbda. true when a stored host key is loaded.
UBOOL UTcpNetDriver::LoadStoredHostInfo()
{
    if (GetNetworkState() != 2)
        return 1;
    UTcpNetDriver* Defaults = DriverDefaults(this);
    if (!Defaults->StoredHostInfo)
        return 0;
    StringToBytes(GHostKey.Id, 8, Defaults->StoredHostSessionID);
    StringToBytes(GHostKey.Key, 16, Defaults->StoredHostExchangeKey);
    if (XNetRegisterKey(GHostKey.Id, GHostKey.Key) != 0)
        GLog->Logf(NAME_Error, TEXT("XNetRegisterKey failed."));
    GHostKey.RefCount++;
    WaitForTitleAddr(GHostKey.XnAddr);
    ClearStoredHostInfo();
    return 1;
}

// 0x0022ba72
void UTcpNetDriver::RegisterRemoteKey(const FString& InSessionID, const FString& InExchangeKey, const FString& InHostAddr)
{
    BYTE Id[8];
    BYTE Key[16];
    BYTE XnAddr[36];
    StringToBytes(Id, 8, InSessionID);
    StringToBytes(Key, 16, InExchangeKey);
    StringToBytes(XnAddr, 36, InHostAddr);
    for (INT i = 0; i < 2; i++)
    {
        if (GRemoteKeys[i].RefCount != 0 && memcmp(GRemoteKeys[i].Id, Id, 8) == 0 && memcmp(GRemoteKeys[i].Key, Key, 16) == 0)
        {
            RemoteKey = &GRemoteKeys[i];
            GRemoteKeys[i].RefCount++;
            return;
        }
    }
    RemoteKey = nullptr;
    for (INT i = 0; i < 2; i++)
    {
        if (GRemoteKeys[i].RefCount == 0)
        {
            RemoteKey = &GRemoteKeys[i];
            break;
        }
    }
    // a third distinct key leaves RemoteKey null and the writes below fault, as on the xbox
    memcpy(RemoteKey->Id, Id, 8);
    memcpy(RemoteKey->Key, Key, 16);
    memcpy(RemoteKey->XnAddr, XnAddr, 36);
    if (XNetRegisterKey(Id, Key) != 0)
        GLog->Logf(TEXT("RegisterRemoteKey: failed registering remote key!"));
    RemoteKey->RefCount = 1;
}

// the system link half shared by InitConnect and the RETRY_XNET command
void UTcpNetDriver::DecodeSessionKey(FURL& URL, UBOOL bFlagFailure)
{
    FString SessionID(URL.GetOption(TEXT("XSessionID="), TEXT("")));
    FString ExchangeKey(URL.GetOption(TEXT("XExchangeKey="), TEXT("")));
    FString HostAddr(URL.GetOption(TEXT("XHostAddr="), TEXT("")));
    GLog->Logf(NAME_Log, TEXT("Session key decoded (for connect!): "));
    GLog->Logf(NAME_Log, TEXT("SessionID: %s"), *SessionID);
    GLog->Logf(NAME_Log, TEXT("ExchangeKey: %s"), *ExchangeKey);
    GLog->Logf(NAME_Log, TEXT("HostAddr: %s"), *HostAddr);
    RegisterRemoteKey(SessionID, ExchangeKey, HostAddr);
    in_addr Addr;
    if (XNetXnAddrToInAddr(RemoteKey->XnAddr, RemoteKey->Id, &Addr) != 0)
    {
        GLog->Logf(NAME_Error, TEXT("XNetXnAddrToInAddr: failed translating remote addr!"));
        if (bFlagFailure)
            GNeedRetryXNet = 1;
    }
    URL.Host = IpString(Addr);
    GLog->Logf(TEXT("XNet translated host to: %s"), *URL.Host);
}

void UTcpNetDriver::StaticConstructor()
{
    UClass* Class = GetClass();
    new(Class, TEXT("AllowPlayerPortUnreach"), RF_Public) UBoolProperty(CPP_PROPERTY(AllowPlayerPortUnreach), TEXT("Client"), CPF_Config);
    new(Class, TEXT("LogPortUnreach"), RF_Public) UBoolProperty(CPP_PROPERTY(LogPortUnreach), TEXT("Client"), CPF_Config);
    new(Class, TEXT("MaxConnPerIPPerMinute"), RF_Public) UIntProperty(CPP_PROPERTY(MaxConnPerIPPerMinute), TEXT("Client"), CPF_Config);
    new(Class, TEXT("LogMaxConnPerIPPerMin"), RF_Public) UBoolProperty(CPP_PROPERTY(LogMaxConnPerIPPerMin), TEXT("Client"), CPF_Config);
    new(Class, TEXT("StoredHostInfo"), RF_Public) UBoolProperty(CPP_PROPERTY(StoredHostInfo), TEXT("UTcpNetDriver"), CPF_Config);
    new(Class, TEXT("StoredHostSessionID"), RF_Public) UStrProperty(CPP_PROPERTY(StoredHostSessionID), TEXT("UTcpNetDriver"), CPF_Config);
    new(Class, TEXT("StoredHostExchangeKey"), RF_Public) UStrProperty(CPP_PROPERTY(StoredHostExchangeKey), TEXT("UTcpNetDriver"), CPF_Config);
}

UBOOL UTcpNetDriver::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
    if (ParseCommand(&Cmd, TEXT("RETRY_XNET")))
    {
        if (GetNetworkState() == 2 && ServerConnection && GNeedRetryXNet)
        {
            ClearStoredHostInfo();
            FURL RetryURL(ServerConnection->URL);
            DecodeSessionKey(RetryURL, 0);
        }
        return 1;
    }
    return UNetDriver::Exec(Cmd, Ar);
}

void UTcpNetDriver::LowLevelDestroy()
{
    if (Socket)
    {
        if (closesocket(Socket))
            GLog->Logf(NAME_Exit, TEXT("WinSock closesocket error (%i)"), WSAGetLastError());
        Socket = 0;
        GLog->Logf(NAME_Exit, TEXT("WinSock shut down"));
    }
    // a system link driver also gives its port back and releases its session key
    if (GetNetworkState() == 2)
    {
        INT Port = ntohs(LocalAddr.sin_port);
        UBOOL bFound = 0;
        for (INT i = 0; i < GNumUsedPorts; i++)
        {
            if (bFound)
                GUsedPorts[i - 1] = GUsedPorts[i];
            else
                bFound = (Port == GUsedPorts[i]);
        }
        if (bFound)
            GNumUsedPorts--;
        ReleaseHostKey();
        ReleaseKey(RemoteKey);
    }
}

FString UTcpNetDriver::LowLevelGetNetworkNumber()
{
    return IpString(LocalAddr.sin_addr);
}

// 0x0022c527
UBOOL UTcpNetDriver::InitConnect(FNetworkNotify* InNotify, FURL& ConnectURL, FString& Error)
{
    if (!UNetDriver::InitConnect(InNotify, ConnectURL, Error) || !InitBase(1, InNotify, ConnectURL, Error))
        return 0;
    ClearStoredHostInfo();
    if (GetNetworkState() == 2)
        DecodeSessionKey(ConnectURL, 1);
    sockaddr_in Remote;
    memset(&Remote, 0, sizeof(Remote));
    Remote.sin_family = AF_INET;
    Remote.sin_port = htons(static_cast<_WORD>(ConnectURL.Port));
    IpSetBytes(Remote.sin_addr, 0, 0, 0, 0);
    UTcpipConnection* Connection = new UTcpipConnection(Socket, this, Remote, UNetConnection::USOCK_Pending, 1, ConnectURL);
    ServerConnection = Connection;
    GLog->Logf(NAME_DevNet, TEXT("Game client on port %i, rate %i"), ntohs(LocalAddr.sin_port), ServerConnection->CurrentNetSpeed);
    ServerConnection->CreateChannel(CHTYPE_Control, 1, 0);
    return 1;
}

UBOOL UTcpNetDriver::InitListen(FNetworkNotify* InNotify, FURL& ListenURL, FString& Error)
{
    if (!UNetDriver::InitListen(InNotify, ListenURL, Error) || !InitBase(0, InNotify, ListenURL, Error))
        return 0;
    ListenURL.Host = IpString(LocalAddr.sin_addr);
    ListenURL.Port = ntohs(LocalAddr.sin_port);
    GLog->Logf(NAME_DevNet, TEXT("TcpNetDriver on port %i"), ListenURL.Port);
    // a system link host registers its session key
    if (!ParseParam(appCmdLine(), TEXT("XREBOOTLIVE")) && GetNetworkState() == 2)
    {
        if (!LoadStoredHostInfo())
        {
            FSessionKey Key;
            if (XNetCreateKey(Key.Id, Key.Key) != 0)
                GLog->Logf(NAME_Error, TEXT("XNetCreateKey failed."));
            if (XNetRegisterKey(Key.Id, Key.Key) != 0)
                GLog->Logf(NAME_Error, TEXT("XNetRegisterKey failed."));
            RegisterHostKey(Key.Id, Key.Key);
            GLog->Logf(NAME_Log, TEXT("Session key registered (for system-link listen!): "));
        }
        else
        {
            GLog->Logf(NAME_Log, TEXT("Session key loaded (for system-link listen!): "));
        }
        FString SessionID = BytesToString(GHostKey.Id, 8);
        FString ExchangeKey = BytesToString(GHostKey.Key, 16);
        FString HostAddr = BytesToString(GHostKey.XnAddr, 36);
        GLog->Logf(NAME_Log, TEXT("SessionID: %s"), *SessionID);
        GLog->Logf(NAME_Log, TEXT("ExchangeKey: %s"), *ExchangeKey);
        GLog->Logf(NAME_Log, TEXT("HostAddr: %s"), *HostAddr);
    }
    return 1;
}

void UTcpNetDriver::TickDispatch(FLOAT DeltaTime)
{
    UNetDriver::TickDispatch(DeltaTime);

    // read every waiting packet. the xbox charges the reads to RecvCycles.
    for (;;)
    {
        BYTE Data[1024];
        sockaddr_in FromAddr;
        socklen_t FromSize = sizeof(FromAddr);
        const INT Size = static_cast<INT>(recvfrom(Socket, Data, sizeof(Data), 0, reinterpret_cast<sockaddr*>(&FromAddr), &FromSize));
        if (Size == SOCKET_ERROR)
        {
            const INT Code = WSAGetLastError();
            if (Code == WSAEWOULDBLOCK)
                return;
            // winsock's connection reset is an icmp port unreachable; posix reports it as connection refused
            if (Code != WSAECONNRESET && Code != WSAECONNREFUSED)
            {
                static UBOOL FirstError = 1;
                if (FirstError)
                    GLog->Logf(TEXT("UDP recvfrom error: %i from %s:%d"), Code, *IpString(FromAddr.sin_addr), ntohs(FromAddr.sin_port));
                FirstError = 0;
                return;
            }
        }
        UTcpipConnection* Connection = nullptr;
        if (ServerConnection && AddressesMatch(FromAddr, static_cast<UTcpipConnection*>(ServerConnection)->RemoteAddr))
            Connection = static_cast<UTcpipConnection*>(ServerConnection);
        for (INT i = 0; i < ClientConnections.Num() && !Connection; i++)
            if (AddressesMatch(FromAddr, static_cast<UTcpipConnection*>(ClientConnections[i])->RemoteAddr))
                Connection = static_cast<UTcpipConnection*>(ClientConnections[i]);

        if (Size == SOCKET_ERROR)
        {
            if (!Connection)
            {
                if (LogPortUnreach)
                    GLog->Logf(TEXT("Received ICMP port unreachable from %s:%d.  No matching connection found."), *IpString(FromAddr.sin_addr), ntohs(FromAddr.sin_port));
            }
            else if (Connection != ServerConnection && (Connection->State != UNetConnection::USOCK_Open || !AllowPlayerPortUnreach))
            {
                if (LogPortUnreach)
                    GLog->Logf(TEXT("Received ICMP port unreachable from client %s:%d.  Disconnecting."), *IpString(FromAddr.sin_addr), ntohs(FromAddr.sin_port));
                delete Connection;
            }
            continue;
        }

        if (MaxConnPerIPPerMinute == 0)
            MaxConnPerIPPerMinute = 5;
        INT Recent = 0;
        for (INT i = 0; i < ClientConnections.Num() && !Connection; i++)
        {
            UTcpipConnection* Client = static_cast<UTcpipConnection*>(ClientConnections[i]);
            if (AddressesMatchIp(FromAddr, Client->RemoteAddr) && appSeconds() - 60.0 < Client->OpenedTime)
                Recent++;
        }
        if (Recent >= MaxConnPerIPPerMinute)
        {
            if (LogMaxConnPerIPPerMin)
                GLog->Logf(TEXT("More than %d logins per minute for %s.  Ignoring."), MaxConnPerIPPerMinute, *IpString(FromAddr.sin_addr));
            continue;
        }
        if (!Connection)
        {
            if (Notify->NotifyAcceptingConnection() != ACCEPTC_Accept)
                continue;
            FURL NoURL(nullptr);
            Connection = new UTcpipConnection(Socket, this, FromAddr, UNetConnection::USOCK_Open, 0, NoURL);
            Connection->URL.Host = IpString(FromAddr.sin_addr);
            Notify->NotifyAcceptedConnection(Connection);
            ClientConnections.AddItem(Connection);
        }
        Connection->ReceivedRawPacket(Data, Size);
    }
}

// 0x0022ce95
void UTcpNetDriver::PreServerTravel()
{
    if (GetNetworkState() != 2)
        return;
    if (GHostKey.RefCount == 0)
    {
        GLog->Logf(NAME_Error, TEXT("Can't PreServerTravel without a registered host key."));
        return;
    }
    UTcpNetDriver* Defaults = DriverDefaults(this);
    Defaults->StoredHostInfo = 1;
    Defaults->StoredHostSessionID = BytesToString(GHostKey.Id, 8);
    Defaults->StoredHostExchangeKey = BytesToString(GHostKey.Key, 16);
    Defaults->SaveConfig();
}

UBOOL UTcpNetDriver::InitBase(UBOOL Connect, FNetworkNotify* InNotify, FURL& URL, FString& Error)
{
    if (!InitSockets(Error))
        return 0;
    // the xbox also clears its system link key buffers here
    if (!GUsedPortsInited)
    {
        GNumUsedPorts = 0;
        for (INT i = 0; i < 10; i++)
            GUsedPorts[i] = 0;
        GUsedPortsInited = 1;
    }
    RemoteKey = nullptr;

    // port: the error codes are printed as numbers. the xbox passes the error's name to %i, which prints its address.
    Socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (Socket == INVALID_SOCKET)
    {
        Socket = 0;
        Error = FString::Printf(TEXT("WinSock: socket failed (%i)"), WSAGetLastError());
        return 0;
    }
    INT TrueValue = 1;
    if (setsockopt(Socket, SOL_SOCKET, SO_BROADCAST, &TrueValue, sizeof(TrueValue)))
    {
        Error = FString::Printf(TEXT("%s: setsockopt SO_BROADCAST failed (%i)"), SOCKET_API, WSAGetLastError());
        return 0;
    }
    if (!SetSocketReuseAddr(Socket))
        GLog->Logf(TEXT("setsockopt with SO_REUSEADDR failed"));
    // the xbox checks for IP_RECVERR here too, but its check always succeeds

    INT RecvSize = Connect ? 0x8000 : 0x20000;
    INT SendSize = RecvSize;
    socklen_t SizeSize = sizeof(RecvSize);
    setsockopt(Socket, SOL_SOCKET, SO_RCVBUF, &RecvSize, SizeSize);
    getsockopt(Socket, SOL_SOCKET, SO_RCVBUF, &RecvSize, &SizeSize);
    setsockopt(Socket, SOL_SOCKET, SO_SNDBUF, &SendSize, SizeSize);
    getsockopt(Socket, SOL_SOCKET, SO_SNDBUF, &SendSize, &SizeSize);
    GLog->Logf(NAME_Init, TEXT("%s: Socket queue %i / %i"), SOCKET_API, RecvSize, SendSize);

    // system link binds any address
    LocalAddr.sin_family = AF_INET;
    if (GetNetworkState() == 2)
        IpSetInt(LocalAddr.sin_addr, 0);
    else
        LocalAddr.sin_addr = GetLocalHostAddr(*GLog);

    // servers take PORT= or the url's port, clients the lowest port from 2000 no other client holds
    LocalAddr.sin_port = 0;
    UBOOL HardcodedPort = 0;
    if (!Connect)
    {
        HardcodedPort = Parse(appCmdLine(), TEXT("PORT="), URL.Port);
        LocalAddr.sin_port = htons(static_cast<_WORD>(URL.Port));
    }
    else if (GNumUsedPorts != 10)
    {
        INT Port = 2000;
        for (INT i = 0; i < GNumUsedPorts; )
        {
            if (GUsedPorts[i] == Port)
            {
                Port++;
                i = 0;
            }
            else
            {
                i++;
            }
        }
        GUsedPorts[GNumUsedPorts++] = Port;
        LocalAddr.sin_port = htons(static_cast<_WORD>(Port));
    }

    // try the next ports up when it is taken
    const INT AttemptPort = ntohs(LocalAddr.sin_port);
    const INT Tries = HardcodedPort ? 1 : 20;
    INT BoundPort = 0;
    for (INT i = 0; i < Tries; i++)
    {
        if (!bind(Socket, reinterpret_cast<sockaddr*>(&LocalAddr), sizeof(LocalAddr)))
        {
            if (ntohs(LocalAddr.sin_port) != 0)
            {
                BoundPort = ntohs(LocalAddr.sin_port);
            }
            else
            {
                // port 0 lets the system pick one
                sockaddr_in BoundAddr;
                socklen_t AddrSize = sizeof(BoundAddr);
                getsockname(Socket, reinterpret_cast<sockaddr*>(&BoundAddr), &AddrSize);
                BoundPort = ntohs(BoundAddr.sin_port);
            }
            break;
        }
        if (LocalAddr.sin_port == 0)
            break;
        LocalAddr.sin_port = htons(static_cast<_WORD>(ntohs(LocalAddr.sin_port) + 1));
    }
    if (!BoundPort)
    {
        Error = FString::Printf(TEXT("%s: binding to port %i failed (%i)"), SOCKET_API, AttemptPort, WSAGetLastError());
        return 0;
    }
    if (!SetNonBlocking(Socket))
    {
        Error = FString::Printf(TEXT("%s: SetNonBlocking failed (%i)"), SOCKET_API, WSAGetLastError());
        return 0;
    }
    return 1;
}

// 0x0022c342
UTcpipConnection::UTcpipConnection(SOCKET InSocket, UNetDriver* InDriver, const sockaddr_in& InRemoteAddr, INT InState, UBOOL InOpenedLocally, const FURL& InURL)
    : UNetConnection(InDriver, InURL)
{
    RemoteAddr = InRemoteAddr;
    Socket = InSocket;
    OpenedLocally = InOpenedLocally;
    State = InState;
    MaxPacket = 0x3c0;
    PacketOverhead = 0x30;
    OpenedTime = appSeconds();
    ResolveInfo = nullptr;
    InitOut();
    if (!OpenedLocally)
        return;
    const TCHAR* Host = *InURL.Host;
    INT Fields = 0;
    const TCHAR* Field = Host;
    do
    {
        if (!Field || *Field < '0' || *Field > '9')
            break;
        Field = appStrchr(Field, '.');
        if (Field)
            Field++;
        Fields++;
    } while (Fields < 4);
    if (Fields == 4 && !Field)
        IpSetInt(RemoteAddr.sin_addr, inet_addr(Host));
    else
        ResolveInfo = new FResolveInfo(Host);
}

// 0x0022c472
FString UTcpipConnection::LowLevelDescribe()
{
    const TCHAR* StateName = TEXT("Invalid");
    if (State == USOCK_Pending)
        StateName = TEXT("Pending");
    else if (State == USOCK_Open)
        StateName = TEXT("Open");
    else if (State == USOCK_Closed)
        StateName = TEXT("Closed");
    return FString::Printf(TEXT("%s %s state: %s, error: %d"), *URL.Host, *IpString(RemoteAddr.sin_addr, ntohs(RemoteAddr.sin_port)), StateName, WSAGetLastError());
}

// 0x0022ba2e
FString UTcpipConnection::LowLevelGetRemoteAddress()
{
    return IpString(RemoteAddr.sin_addr, ntohs(RemoteAddr.sin_port));
}

// the xbox unregisters the peer's secure address (XNetUnregisterInAddr) when the driver is in network state 2.
void UTcpipConnection::Destroy()
{
    Super::Destroy();
}

// 0x0022b145
void UTcpipConnection::MarkClosed()
{
    State = USOCK_Closed;
    if (Driver->ServerConnection)
        Driver->ServerConnection->State = USOCK_Closed;
}

// 0x0022b6f7
void UTcpipConnection::LowLevelSend(void* Data, INT Count)
{
    if (ResolveInfo)
    {
        if (!ResolveInfo->Resolved())
            return;
        if (ResolveInfo->GetError())
        {
            GLog->Logf(NAME_Log, TEXT("%s"), ResolveInfo->GetError());
            Driver->ServerConnection->State = USOCK_Closed;
            delete ResolveInfo;
            ResolveInfo = nullptr;
            return;
        }
        RemoteAddr.sin_addr = ResolveInfo->Addr;
        GLog->Logf(TEXT("Resolved %s (%s)"), ResolveInfo->HostName, *IpString(ResolveInfo->Addr));
        delete ResolveInfo;
        ResolveInfo = nullptr;
    }
    // the xbox charges the send to SendCycles
    if (sendto(Socket, Data, Count, 0, reinterpret_cast<sockaddr*>(&RemoteAddr), sizeof(RemoteAddr)) != -1)
        return;
    const INT Code = WSAGetLastError();
    switch (Code)
    {
    case WSAENETDOWN:
        GLog->Logf(NAME_Error, TEXT("Network is down: %s"), *LowLevelDescribe());
        break;
    case WSAENOTCONN:
        GLog->Logf(NAME_Error, TEXT("Socket is not connected: %s"), *LowLevelDescribe());
        break;
    case WSAESHUTDOWN:
        GLog->Logf(NAME_Error, TEXT("Socket was shut down: %s"), *LowLevelDescribe());
        break;
    case WSAETIMEDOUT:
        GLog->Logf(NAME_Error, TEXT("Socket timed out: %s"), *LowLevelDescribe());
        break;
    case WSAECONNREFUSED:
        GLog->Logf(NAME_Error, TEXT("A socket was refused a connection: %s"), *LowLevelDescribe());
        break;
    case WSAEHOSTUNREACH:
        return;
    default:
        GLog->Logf(NAME_Error, TEXT("SOCKET_ERROR: %s"), *LowLevelDescribe());
        return;
    }
    MarkClosed();
}
