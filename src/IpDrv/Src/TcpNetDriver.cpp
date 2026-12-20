#include <cstdio>
#include <cstring>

#include "UnInternetLink.h"
#include "UnNetBunch.h"

#define CPP_PROPERTY(Name) static_cast<INT>(reinterpret_cast<BYTE*>(&this->Name) - reinterpret_cast<BYTE*>(static_cast<UObject*>(this)))

// the pc's net driver. the xbox's also ran system link: session keys, a table of the ports its clients held and host
// keys stored for a server travel. the pc has none of that.

// 0x0022c222; the pc's 0x107111d0, which gives the text through an argument. "SIZE.WORD.WORD...", in hex.
// the system link's key text; nothing on the pc calls it.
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

// 0x0022b5b3; the pc's 0x10711310. the reverse of BytesToString. nothing on the pc calls it.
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

// the pc's 0x10711040
void UTcpNetDriver::StaticConstructor()
{
    UClass* Class = GetClass();
    new(Class, TEXT("AllowPlayerPortUnreach"), RF_Public) UBoolProperty(CPP_PROPERTY(AllowPlayerPortUnreach), TEXT("Client"), CPF_Config);
    new(Class, TEXT("LogPortUnreach"), RF_Public) UBoolProperty(CPP_PROPERTY(LogPortUnreach), TEXT("Client"), CPF_Config);
    new(Class, TEXT("MaxConnPerIPPerMinute"), RF_Public) UIntProperty(CPP_PROPERTY(MaxConnPerIPPerMinute), TEXT("Client"), CPF_Config);
    new(Class, TEXT("LogMaxConnPerIPPerMin"), RF_Public) UBoolProperty(CPP_PROPERTY(LogMaxConnPerIPPerMin), TEXT("Client"), CPF_Config);
}

// the pc's 0x10710e80. the xbox's command for redoing a system link address is taken and does nothing.
UBOOL UTcpNetDriver::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
    if (ParseCommand(&Cmd, TEXT("RETRY_XNET")))
        return 1;
    return UNetDriver::Exec(Cmd, Ar);
}

// the pc's 0x10710f60
void UTcpNetDriver::LowLevelDestroy()
{
    if (Socket)
    {
        if (closesocket(Socket))
            GLog->Logf(NAME_Exit, TEXT("WinSock closesocket error (%i)"), WSAGetLastError());
        Socket = 0;
        GLog->Logf(NAME_Exit, TEXT("WinSock shut down"));
    }
}

// the pc's 0x10711f10. nothing on the pc calls it.
FSocketData UTcpNetDriver::GetSocketData()
{
    FSocketData Data;
    socklen_t Size = sizeof(Data.Addr);
    getsockname(Socket, reinterpret_cast<sockaddr*>(&Data.Addr), &Size);
    Data.Port = ntohs(Data.Addr.sin_port);
    Data.Socket = Socket;
    return Data;
}

FString UTcpNetDriver::LowLevelGetNetworkNumber()
{
    return IpString(LocalAddr.sin_addr);
}

// the pc's 0x10712150
UBOOL UTcpNetDriver::InitConnect(FNetworkNotify* InNotify, FURL& ConnectURL, FString& Error)
{
    if (!UNetDriver::InitConnect(InNotify, ConnectURL, Error) || !InitBase(1, InNotify, ConnectURL, Error))
        return 0;
    // the address is filled in by the connection, from the url's host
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

// the pc's 0x107122d0
UBOOL UTcpNetDriver::InitListen(FNetworkNotify* InNotify, FURL& ListenURL, FString& Error)
{
    if (!UNetDriver::InitListen(InNotify, ListenURL, Error) || !InitBase(0, InNotify, ListenURL, Error))
        return 0;
    ListenURL.Host = IpString(LocalAddr.sin_addr);
    ListenURL.Port = ntohs(LocalAddr.sin_port);
    GLog->Logf(NAME_DevNet, TEXT("TcpNetDriver on port %i"), ListenURL.Port);
    return 1;
}

// 0x0022c9a0; the pc's 0x10712460 is the same
void UTcpNetDriver::TickDispatch(FLOAT DeltaTime)
{
    UNetDriver::TickDispatch(DeltaTime);

    // read every waiting packet. the pc charges the reads to RecvCycles.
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

// the pc's 0x10711be0
UBOOL UTcpNetDriver::InitBase(UBOOL Connect, FNetworkNotify* InNotify, FURL& URL, FString& Error)
{
    if (!InitSockets(Error))
        return 0;

    // port: the error codes are printed as numbers. the pc passes the error's name to %i, which prints its address.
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
    // the pc checks for IP_RECVERR here too, but its check (0x10714700) always succeeds

    INT RecvSize = Connect ? 0x8000 : 0x20000;
    INT SendSize = RecvSize;
    socklen_t SizeSize = sizeof(RecvSize);
    setsockopt(Socket, SOL_SOCKET, SO_RCVBUF, &RecvSize, SizeSize);
    getsockopt(Socket, SOL_SOCKET, SO_RCVBUF, &RecvSize, &SizeSize);
    setsockopt(Socket, SOL_SOCKET, SO_SNDBUF, &SendSize, SizeSize);
    getsockopt(Socket, SOL_SOCKET, SO_SNDBUF, &SendSize, &SizeSize);
    GLog->Logf(NAME_Init, TEXT("%s: Socket queue %i / %i"), SOCKET_API, RecvSize, SendSize);

    // servers take PORT= or the url's port. clients let the system pick one.
    LocalAddr.sin_family = AF_INET;
    LocalAddr.sin_addr = GetLocalBindAddr(*GLog);
    LocalAddr.sin_port = 0;
    UBOOL HardcodedPort = 0;
    if (!Connect)
    {
        HardcodedPort = Parse(appCmdLine(), TEXT("PORT="), URL.Port);
        LocalAddr.sin_port = htons(static_cast<_WORD>(URL.Port));
    }

    // try the next ports up when it is taken
    const INT AttemptPort = ntohs(LocalAddr.sin_port);
    const INT BoundPort = BindNextPort(Socket, LocalAddr, HardcodedPort ? 1 : 20, 1);
    if (BoundPort == 0)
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

// the pc's 0x10711540. its packets carry 0x20 bytes of headers; the xbox's secure ones 0x30.
UTcpipConnection::UTcpipConnection(SOCKET InSocket, UNetDriver* InDriver, const sockaddr_in& InRemoteAddr, INT InState, UBOOL InOpenedLocally, const FURL& InURL)
    : UNetConnection(InDriver, InURL)
{
    RemoteAddr = InRemoteAddr;
    Socket = InSocket;
    OpenedLocally = InOpenedLocally;
    State = InState;
    MaxPacket = 0x3c0;
    PacketOverhead = 0x20;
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

// the pc's 0x10710c00. the xbox's also unregistered the peer's secure address.
void UTcpipConnection::Destroy()
{
    Super::Destroy();
}

// the pc's 0x10710d40
DWORD UTcpipConnection::LowLevelGetRemoteAddressUInt()
{
    return RemoteAddr.sin_addr.s_addr;
}

// 0x0022b145; the pc's name
void UTcpipConnection::AjaxSocket()
{
    State = USOCK_Closed;
    if (Driver->ServerConnection)
        Driver->ServerConnection->State = USOCK_Closed;
}

// the pc's 0x107116f0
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
    // the pc charges the send to SendCycles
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
        // the xbox let this one pass in silence
        GLog->Logf(NAME_Error, TEXT("A socket operation was attempted to an unreachable host: %s"), *LowLevelDescribe());
        break;
    default:
        GLog->Logf(NAME_Error, TEXT("SOCKET_ERROR: %s"), *LowLevelDescribe());
        return;
    }
    AjaxSocket();
}
