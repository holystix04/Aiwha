#include <cstring>
#ifndef __vita__
#include <sys/ioctl.h>
#endif
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include <arpa/inet.h>
#include <cerrno>

#include "IpDrvClasses.h"
#include "UnInternetLink.h"
#include "UnSocket.h"

// ---------------------------------------------------------------------------------------------- internet links

AInternetLink::AInternetLink()
{
    FString Error;
    InitSockets(Error);
    Socket = INVALID_SOCKET;
    RemoteSocket = INVALID_SOCKET;
    LinkMode = 0;
    ReceiveMode = 1;
    DataPending = 0;
    Port = 0;
}

// 0x00232c3f
void AInternetLink::Destroy()
{
    if (Socket != INVALID_SOCKET)
    {
        close(Socket);
        Socket = INVALID_SOCKET;
    }
    Super::Destroy();
}

// 0x00232c62
void AInternetLink::execIsDataPending(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<DWORD*>(Result) = DataPending != 0;
}

// 0x00232c99
void AInternetLink::execGetLastError(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *static_cast<INT*>(Result) = errno;
}

// 0x002330c1
static void EventResolved(AActor* Link, FIpAddr Addr)
{
    Link->ProcessEvent(Link->FindFunctionChecked(FName(TEXT("Resolved"), FNAME_Add)), &Addr);
}

// 0x00232c08
static void EventResolveFailed(AActor* Link)
{
    Link->ProcessEvent(Link->FindFunctionChecked(FName(TEXT("ResolveFailed"), FNAME_Add)), nullptr);
}

UBOOL AInternetLink::Tick(FLOAT DeltaTime, ELevelTick TickType)
{
    const UBOOL Ret = Super::Tick(DeltaTime, TickType);

    if (PrivateResolveInfo && PrivateResolveInfo->Resolved())
    {
        if (!PrivateResolveInfo->GetError())
        {
            sockaddr_in Found = {};
            Found.sin_addr = PrivateResolveInfo->Addr;
            GLog->Logf(TEXT("Resolved %s (%s)"), PrivateResolveInfo->HostName, *IpAddrString(MakeIpAddr(Found), 0));
            EventResolved(this, MakeIpAddr(Found));
        }
        else
        {
            GLog->Logf(NAME_Log, TEXT("AInternetLink Resolve failed: %s"), PrivateResolveInfo->GetError());
            EventResolveFailed(this);
        }
        delete PrivateResolveInfo;
        PrivateResolveInfo = nullptr;
    }
    return Ret;
}

// 0x002332ce
void AInternetLink::execResolve(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Domain);
    P_FINISH;

    FIpAddr Addr = MakeIpAddr(*Domain, 0);
    if (Addr.Addr != -1)
        EventResolved(this, Addr);
    else if (Domain != TEXT("255.255.255.255"))
        PrivateResolveInfo = new FResolveInfo(*Domain);
    else
        EventResolveFailed(this);
}

// 0x002333b1
void AInternetLink::execStringToIpAddr(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Str);
    P_GET_STRUCT_REF(FIpAddr, Arg);
    P_FINISH;

    FIpAddr Parsed = MakeIpAddr(*Str, 0);
    if (Parsed.Addr == -1)
    {
        *static_cast<DWORD*>(Result) = 0;
    }
    else
    {
        *Arg = Parsed;
        *static_cast<DWORD*>(Result) = 1;
    }
}

// 0x00233487
void AInternetLink::execGetLocalIP(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT_REF(FIpAddr, Arg);
    P_FINISH;

    in_addr HostAddr = GetLocalHostAddr(Stack);
    Arg->Addr = ntohl(HostAddr.s_addr);
    Arg->Port = 0;
}

// 0x00234889
void AInternetLink::execIpAddrToString(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FIpAddr, Arg);
    P_FINISH;

    *static_cast<FString*>(Result) = FString::Printf(TEXT("%i.%i.%i.%i:%i"),
        (BYTE)(Arg.Addr >> 24), (BYTE)(Arg.Addr >> 16), (BYTE)(Arg.Addr >> 8), (BYTE)Arg.Addr, Arg.Port);
}

// 0x002346a3
void AInternetLink::execParseURL(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(URL);
    P_GET_REF(FString, Addr, FString());
    P_GET_INT_REF(Port);
    P_GET_REF(FString, LevelName, FString());
    P_GET_REF(FString, EntryName, FString());
    P_FINISH;

    FURL Parsed(nullptr, *URL, TRAVEL_Absolute);
    *Addr = Parsed.Host;
    *Port = Parsed.Port;
    *LevelName = Parsed.Map;
    *EntryName = Parsed.Portal;
    *static_cast<DWORD*>(Result) = 1;
}

// ---------------------------------------------------------------------------------------------- udp links

void AUdpLink::PostScriptDestroyed()
{
    if (Socket != INVALID_SOCKET)
        close(Socket);
}

// 0x00230d7f
void AUdpLink::execBindPort(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT_OPTX(InPort, 0);
    P_GET_UBOOL(bUseNextAvailable);
    P_FINISH;

    FString Error;
    if (!InitSockets(Error))
    {
        Stack.Logf(TEXT("BindPort: winsock failed"));
        *static_cast<DWORD*>(Result) = 0;
        return;
    }
    if (Socket != INVALID_SOCKET)
    {
        Stack.Logf(TEXT("BindPort: already bound"));
        *static_cast<DWORD*>(Result) = 0;
        return;
    }

    Socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (Socket == INVALID_SOCKET)
    {
        Stack.Logf(TEXT("BindPort: socket failed"));
    }
    else
    {
        INT TrueValue = 1;
        if (setsockopt(Socket, SOL_SOCKET, SO_BROADCAST, &TrueValue, sizeof(TrueValue)))
        {
            Stack.Logf(TEXT("BindPort: setsockopt failed"));
        }
        else
        {
            sockaddr_in Addr = {};
            Addr.sin_family = AF_INET;
            if (UNetDriver::GetNetworkState() == 2)
                IpSetInt(Addr.sin_addr, 0);
            else
                Addr.sin_addr = GetLocalHostAddr(Stack);
            Addr.sin_port = htons(static_cast<_WORD>(InPort));

            // with bUseNextAvailable the next 19 ports up are tried as well
            const INT Tries = bUseNextAvailable ? 20 : 1;
            INT BoundPort = 0;
            for (INT i = 0; i < Tries; i++)
            {
                if (!bind(Socket, reinterpret_cast<sockaddr*>(&Addr), sizeof(Addr)))
                {
                    if (ntohs(Addr.sin_port) != 0)
                    {
                        BoundPort = ntohs(Addr.sin_port);
                    }
                    else
                    {
                        sockaddr_in BoundAddr;
                        socklen_t AddrSize = sizeof(BoundAddr);
                        getsockname(Socket, reinterpret_cast<sockaddr*>(&BoundAddr), &AddrSize);
                        BoundPort = ntohs(BoundAddr.sin_port);
                    }
                    break;
                }
                if (Addr.sin_port == 0)
                    break;
                Addr.sin_port = htons(static_cast<_WORD>(ntohs(Addr.sin_port) + 1));
            }

            if (!BoundPort)
            {
                Stack.Logf(TEXT("BindPort: bind failed"));
            }
            else if (!SetNonBlocking(Socket))
            {
                Stack.Logf(TEXT("BindPort: ioctlsocket failed"));
            }
            else
            {
                *static_cast<DWORD*>(Result) = BoundPort;
                Port = ntohs(Addr.sin_port);
                return;
            }
        }
    }
    // the xbox leaves the socket 0 here instead of invalid
    close(Socket);
    Socket = 0;
    *static_cast<DWORD*>(Result) = 0;
}

// ---------------------------------------------------------------------------------------------- tcp links

void ATcpLink::PostScriptDestroyed()
{
    if (Socket != INVALID_SOCKET)
        close(Socket);
    if (RemoteSocket != INVALID_SOCKET)
        close(RemoteSocket);
}

// ---------------------------------------------------------------------------------------

// the xbox's GSocketsInitialized flag; the link constructor already initialized sockets.
static UBOOL SocketsReady()
{
    FString Error;
    return InitSockets(Error);
}

// select on one socket with no wait. Write selects the write set instead of the read set.
static INT SelectSocket(INT Socket, UBOOL bWrite)
{
    // FD_SET needs a valid descriptor here, the xbox's array based fd_set did not
    if (Socket == INVALID_SOCKET)
        return -1;
    fd_set Set;
    FD_ZERO(&Set);
    FD_SET(Socket, &Set);
    timeval Zero = {};
    return select(Socket + 1, bWrite ? nullptr : &Set, bWrite ? &Set : nullptr, nullptr, &Zero);
}

static void LinkEvent(AActor* Link, const TCHAR* Name)
{
    Link->ProcessEvent(Link->FindFunctionChecked(FName(Name, FNAME_Add)), nullptr);
}

// 0x0023266a and 0x002326c6
static void LinkStringEvent(AActor* Link, const TCHAR* Name, const TCHAR* Text)
{
    FString Parms(Text);
    Link->ProcessEvent(Link->FindFunctionChecked(FName(Name, FNAME_Add)), &Parms);
}

// 0x00231dd2. the host address and retry loop match AUdpLink::execBindPort.
void ATcpLink::execBindPort(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT_OPTX(InPort, 0);
    P_GET_UBOOL(bUseNextAvailable);
    P_FINISH;

    if (!SocketsReady())
    {
        Stack.Logf(TEXT("BindPort: winsock failed"));
        *static_cast<DWORD*>(Result) = 0;
        return;
    }
    if (Socket != INVALID_SOCKET)
    {
        Stack.Logf(TEXT("BindPort: already bound"));
        *static_cast<DWORD*>(Result) = 0;
        return;
    }

    Socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    SetSocketReuseAddr(Socket);
    if (Socket == INVALID_SOCKET)
    {
        Stack.Logf(TEXT("BindPort: socket failed"));
    }
    else
    {
        sockaddr_in Addr = {};
        Addr.sin_family = AF_INET;
        if (UNetDriver::GetNetworkState() == 2)
            IpSetInt(Addr.sin_addr, 0);
        else
            Addr.sin_addr = GetLocalHostAddr(Stack);
        Addr.sin_port = htons(static_cast<_WORD>(InPort));

        const INT Tries = bUseNextAvailable ? 20 : 1;
        INT BoundPort = 0;
        for (INT i = 0; i < Tries; i++)
        {
            if (!bind(Socket, reinterpret_cast<sockaddr*>(&Addr), sizeof(Addr)))
            {
                if (ntohs(Addr.sin_port) != 0)
                {
                    BoundPort = ntohs(Addr.sin_port);
                }
                else
                {
                    sockaddr_in BoundAddr;
                    socklen_t AddrSize = sizeof(BoundAddr);
                    getsockname(Socket, reinterpret_cast<sockaddr*>(&BoundAddr), &AddrSize);
                    BoundPort = ntohs(BoundAddr.sin_port);
                }
                break;
            }
            if (Addr.sin_port == 0)
                break;
            Addr.sin_port = htons(static_cast<_WORD>(ntohs(Addr.sin_port) + 1));
        }

        if (!BoundPort)
        {
            Stack.Logf(TEXT("BindPort: bind failed"));
        }
        else if (!SetNonBlocking(Socket))
        {
            Stack.Logf(TEXT("BindPort: ioctlsocket or fcntl failed"));
        }
        else
        {
            Port = ntohs(Addr.sin_port);
            LinkState = 1;
            *static_cast<DWORD*>(Result) = BoundPort;
            return;
        }
    }
    // the xbox leaves the socket 0 here instead of invalid
    close(Socket);
    Socket = 0;
    *static_cast<DWORD*>(Result) = 0;
}

// 0x00232119
void ATcpLink::execListen(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;

    if (SocketsReady() && Socket != INVALID_SOCKET)
    {
        if (LinkState != 7)
        {
            if (LinkState != 1)
            {
                *static_cast<DWORD*>(Result) = 0;
                return;
            }
            if (listen(Socket, AcceptClass ? 10 : 1) == -1)
            {
                Stack.Logf(TEXT("Listen: listen failed"));
                *static_cast<DWORD*>(Result) = 0;
                return;
            }
        }
        LinkState = 2;
        SendFIFO.Empty();
    }
    *static_cast<DWORD*>(Result) = 1;
}

// 0x002321b4
void ATcpLink::execOpen(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FIpAddr, Remote);
    P_FINISH;

    if (SocketsReady() && Socket != INVALID_SOCKET)
    {
        sockaddr_in Addr = GetSockAddr(Remote);
        if (connect(Socket, reinterpret_cast<sockaddr*>(&Addr), sizeof(Addr)) == -1 && !WouldBlock(errno))
        {
            GLog->Logf(NAME_Log, TEXT("Open: An error occured while attempting to connect: %i"), errno);
            *static_cast<DWORD*>(Result) = 0;
            return;
        }
        LinkState = 3;
        SendFIFO.Empty();
    }
    *static_cast<DWORD*>(Result) = 1;
}

// 0x0023194c
void ATcpLink::execClose(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;

    if (SocketsReady() && Socket != INVALID_SOCKET)
    {
        if (LinkState == 2)
            LinkState = RemoteSocket == INVALID_SOCKET ? 7 : 5;
        else
            LinkState = 6;
    }
    *static_cast<DWORD*>(Result) = 1;
}

// 0x00231806
void ATcpLink::execIsConnected(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;

    if (LinkState == 0)
    {
        *static_cast<DWORD*>(Result) = 0;
        return;
    }
    if (LinkState == 2 && Socket != INVALID_SOCKET)
    {
        const INT Ready = SelectSocket(RemoteSocket, 1);
        if (Ready != -1 && Ready != 0)
        {
            *static_cast<DWORD*>(Result) = 1;
            return;
        }
    }
    if (Socket != INVALID_SOCKET)
    {
        const INT Ready = SelectSocket(Socket, 1);
        if (Ready != -1 && Ready != 0)
        {
            *static_cast<DWORD*>(Result) = 1;
            return;
        }
    }
    *static_cast<DWORD*>(Result) = 0;
}

// 0x00232294
void ATcpLink::execSendBinary(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Count);
    P_GET_REF(BYTE, B, 0);
    P_FINISH;

    if (!SocketsReady() || Socket == INVALID_SOCKET)
    {
        *static_cast<DWORD*>(Result) = 0;
        return;
    }
    const INT Index = SendFIFO.Add(Count);
    for (INT i = 0; i < Count; i++)
        SendFIFO[Index + i] = B[i];
    *static_cast<DWORD*>(Result) = Count;
    FlushSendBuffer();
}

// 0x0023240f
void ATcpLink::execSendText(FFrame& Stack, RESULT_DECL)
{
    P_GET_STR(Str);
    P_FINISH;

    *static_cast<DWORD*>(Result) = 0;
    if (!SocketsReady() || Socket == INVALID_SOCKET)
        return;
    if (LinkMode == 1)
        Str += TEXT("\r\n");
    const INT Count = appStrlen(*Str);
    const INT Index = SendFIFO.Add(Count);
    memcpy(&SendFIFO[Index], *Str, Count);
    *static_cast<DWORD*>(Result) = Count;
    FlushSendBuffer();
}

// 0x0023252e
void ATcpLink::execReadText(FFrame& Stack, RESULT_DECL)
{
    P_GET_REF(FString, Str, FString());
    P_FINISH;

    if (!SocketsReady() || Socket == INVALID_SOCKET || (LinkState != 2 && LinkState != 4))
    {
        *static_cast<DWORD*>(Result) = 0;
        return;
    }
    TCHAR Buffer[0x400] = {};
    const INT Received = recv(RemoteSocket != INVALID_SOCKET ? RemoteSocket : Socket, Buffer, 0x3ff, 0);
    if (Received == -1)
    {
        *static_cast<DWORD*>(Result) = 0;
        if (!WouldBlock(errno))
            GLog->Logf(NAME_Log, TEXT("ReadText: Error reading text."));
    }
    else
    {
        *Str = Buffer;
        *static_cast<DWORD*>(Result) = Received;
    }
}

// 0x00231a45
void ATcpLink::execReadBinary(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Count);
    P_GET_REF(BYTE, B, 0);
    P_FINISH;

    if (!SocketsReady() || Socket == INVALID_SOCKET || (LinkState != 2 && LinkState != 4))
    {
        *static_cast<DWORD*>(Result) = 0;
        return;
    }
    const INT Received = recv(RemoteSocket != INVALID_SOCKET ? RemoteSocket : Socket, B, Count, 0);
    if (Received == -1)
    {
        *static_cast<DWORD*>(Result) = 0;
        if (!WouldBlock(errno))
            GLog->Logf(NAME_Log, TEXT("ReadBinary: Error reading bytes."));
    }
    else
    {
        *static_cast<DWORD*>(Result) = Received;
    }
}

// 0x00231d5c
UBOOL ATcpLink::FlushSendBuffer()
{
    if (LinkState == 2 || LinkState == 4 || LinkState == 5 || LinkState == 6)
    {
        while (SendFIFO.Num() > 0)
        {
            const INT Count = Min(SendFIFO.Num(), 0x200);
            const INT Sent = send(RemoteSocket != INVALID_SOCKET ? RemoteSocket : Socket, &SendFIFO[0], Count, 0);
            if (Sent == -1)
                return 1;
            SendFIFO.Remove(0, Sent);
        }
    }
    return 0;
}

// 0x00231b58
void ATcpLink::CheckConnectionQueue()
{
    const INT Ready = SelectSocket(Socket, 0);
    if (Ready == -1)
    {
        GLog->Logf(NAME_Log, TEXT("CheckConnectionQueue: Error while checking socket status. %i"), errno);
        return;
    }
    if (Ready == 0)
        return;

    sockaddr_in Incoming;
    socklen_t AddrSize = sizeof(Incoming);
    const INT NewSocket = accept(Socket, reinterpret_cast<sockaddr*>(&Incoming), &AddrSize);
    if (NewSocket == -1)
    {
        GLog->Logf(NAME_Log, TEXT("CheckConnectionQueue: Failed to accept queued connection: %i"), errno);
        return;
    }
    if (!AcceptClass && RemoteSocket != INVALID_SOCKET)
    {
        GLog->Logf(NAME_Log, TEXT("Discarding redundant connection attempt."));
        GLog->Logf(NAME_Log, TEXT("Current socket handle is %i"), RemoteSocket);
        return;
    }
    SetNonBlocking(NewSocket);
    if (!AcceptClass)
    {
        RemoteSocket = NewSocket;
        RemoteAddr = MakeIpAddr(Incoming);
        LinkEvent(this, TEXT("Accepted"));
        return;
    }
    if (!AcceptClass->IsChildOf(ATcpLink::StaticClass()))
    {
        GLog->Logf(NAME_Log, TEXT("AcceptClass is not a TcpLink!"));
        return;
    }
    ATcpLink* Child = Cast<ATcpLink>(XLevel->SpawnActor(AcceptClass, NAME_None, Location, Rotation, nullptr, 0, 0, this, Instigator));
    if (!Child)
    {
        GLog->Logf(NAME_Log, TEXT("Could not spawn AcceptClass!"));
        return;
    }
    Child->LinkState = 4;
    Child->LinkMode = LinkMode;
    Child->Socket = NewSocket;
    Child->RemoteAddr = MakeIpAddr(Incoming);
    LinkEvent(Child, TEXT("Accepted"));
}

// 0x002318d3
void ATcpLink::CheckConnectionAttempt()
{
    if (Socket == INVALID_SOCKET)
        return;
    const INT Ready = SelectSocket(Socket, 1);
    if (Ready == -1)
    {
        GLog->Logf(NAME_Log, TEXT("CheckConnectionAttempt: Error while checking socket status."));
    }
    else if (Ready != 0)
    {
        LinkState = 4;
        LinkEvent(this, TEXT("Opened"));
    }
}

// 0x002319ae
void ATcpLink::ShutdownConnection()
{
    if (!SocketsReady() || Socket == INVALID_SOCKET)
        return;
    if (LinkState == 5)
    {
        if (shutdown(RemoteSocket, SHUT_RDWR) != -1)
        {
            LinkState = 7;
            return;
        }
    }
    else if (LinkState == 6)
    {
        if (shutdown(Socket, SHUT_RDWR) != -1)
        {
            LinkState = 8;
            return;
        }
    }
    else
    {
        return;
    }
    GLog->Logf(NAME_Log, TEXT("Close: Error while attempting to close socket."));
    if (errno == ENOTSOCK)
        GLog->Logf(NAME_Log, TEXT("Close: Tried to close an invalid socket."));
}

// 0x00232722
void ATcpLink::PollConnections()
{
    const INT Sock = RemoteSocket != INVALID_SOCKET ? RemoteSocket : Socket;
    if (ReceiveMode == 0)
    {
        const INT Ready = SelectSocket(Sock, 0);
        DataPending = (Ready != 0 && Ready != -1) ? 1 : 0;
    }
    else if (ReceiveMode == 1)
    {
        if (LinkMode == 2)
        {
            // 0x00231779. the event copies from the address of the byte pointer, a thunk bug, so the script gets the pointer.
            BYTE Buffer[255] = {};
            struct { INT Count; BYTE Data[255]; } Parms = {};
            Parms.Count = recv(Sock, Buffer, 0xfe, 0);
            if (Parms.Count != -1)
            {
                BYTE* Ptr = Buffer;
                memcpy(Parms.Data, &Ptr, sizeof(Ptr));
                ProcessEvent(FindFunctionChecked(FName(TEXT("ReceivedBinary"), FNAME_Add)), &Parms);
            }
        }
        else if (LinkMode == 0 || LinkMode == 1)
        {
            ANSICHAR Buffer[1000] = {};
            const INT Received = recv(Sock, Buffer, 999, 0);
            if (Received == -1)
                return;
            Buffer[Received] = 0;
            LinkStringEvent(this, LinkMode == 0 ? TEXT("ReceivedText") : TEXT("ReceivedLine"), Buffer);
        }
    }
}

// 0x002328e9
UBOOL ATcpLink::Tick(FLOAT DeltaTime, ELevelTick TickType)
{
    const UBOOL Ret = Super::Tick(DeltaTime, TickType);

    if (Socket != INVALID_SOCKET)
    {
        switch (LinkState)
        {
        case 2:
            CheckConnectionQueue();
            PollConnections();
            FlushSendBuffer();
            break;
        case 3:
            CheckConnectionAttempt();
            PollConnections();
            break;
        case 4:
            PollConnections();
            FlushSendBuffer();
            break;
        case 5:
        case 6:
            PollConnections();
            if (!FlushSendBuffer())
                ShutdownConnection();
            break;
        }
    }

    INT* Sock;
    if (LinkState == 2 || LinkState == 5 || LinkState == 7)
        Sock = &RemoteSocket;
    else if (LinkState == 4 || LinkState == 6 || LinkState == 8)
        Sock = &Socket;
    else
        return Ret;

    if (*Sock != INVALID_SOCKET)
    {
        const INT Ready = SelectSocket(*Sock, 0);
        if (Ready != -1 && Ready != 0)
        {
            INT Pending = 0;
#ifdef __vita__
            // the vita has no FIONREAD. a peek tells data from a close the same way
            BYTE Peek;
            Pending = static_cast<INT>(recv(*Sock, &Peek, 1, MSG_PEEK));
#else
            ioctl(*Sock, FIONREAD, &Pending);
#endif
            // readable with nothing to read means the peer closed
            if (Pending == 0 || (Pending == -1 && !WouldBlock(errno)))
            {
                if (LinkState != 2)
                    LinkState = 0;
                close(*Sock);
                *Sock = INVALID_SOCKET;
                LinkEvent(this, TEXT("Closed"));
            }
        }
    }
    return Ret;
}

// ---------------------------------------------------------------------------------------

// 0x00230a8c. faithful: the result is 1 when sendto fails and 0 when it worked.
void AUdpLink::execSendBinary(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FIpAddr, Addr);
    P_GET_INT(Count);
    P_GET_REF(BYTE, B, 0);
    P_FINISH;

    if (Socket != INVALID_SOCKET)
    {
        sockaddr_in To = GetSockAddr(Addr);
        if (sendto(Socket, B, Count, 0, reinterpret_cast<sockaddr*>(&To), sizeof(To)) == -1)
        {
            Stack.Logf(TEXT("SendBinary: sendto failed"));
            *static_cast<DWORD*>(Result) = 1;
            return;
        }
    }
    *static_cast<DWORD*>(Result) = 0;
}

// 0x00230b9e
void AUdpLink::execReadBinary(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT_REF(FIpAddr, Addr);
    P_GET_INT(Count);
    P_GET_REF(BYTE, B, 0);
    P_FINISH;

    if (Socket == INVALID_SOCKET)
    {
        *static_cast<DWORD*>(Result) = 0;
        return;
    }
    sockaddr_in From;
    socklen_t FromSize = sizeof(From);
    const INT Received = recvfrom(Socket, B, Min(Count, 0xff), 0, reinterpret_cast<sockaddr*>(&From), &FromSize);
    if (Received == -1)
    {
        *static_cast<DWORD*>(Result) = 0;
        if (!WouldBlock(errno))
            GLog->Logf(NAME_Log, TEXT("ReadBinary: Error reading text."));
    }
    else
    {
        *Addr = MakeIpAddr(From);
        *static_cast<DWORD*>(Result) = Received;
    }
}

// 0x002310f5
void AUdpLink::execSendText(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT(FIpAddr, Addr);
    P_GET_STR(Str);
    P_FINISH;

    if (Socket != INVALID_SOCKET)
    {
        sockaddr_in To = GetSockAddr(Addr);
        if (sendto(Socket, *Str, Str.Len(), 0, reinterpret_cast<sockaddr*>(&To), sizeof(To)) == -1)
        {
            Stack.Logf(TEXT("SentText: sendto failed: %s"), SocketError());
            *static_cast<DWORD*>(Result) = 0;
            return;
        }
    }
    *static_cast<DWORD*>(Result) = 1;
}

// 0x002312ac
void AUdpLink::execReadText(FFrame& Stack, RESULT_DECL)
{
    P_GET_STRUCT_REF(FIpAddr, Addr);
    P_GET_REF(FString, Str, FString());
    P_FINISH;

    *Str = TEXT("");
    if (Socket == INVALID_SOCKET)
    {
        *static_cast<DWORD*>(Result) = 0;
        return;
    }
    // the xbox reads 0x1000 bytes into a 0x1000 buffer and treats it as a string, one byte is added here
    TCHAR Buffer[0x1001] = {};
    sockaddr_in From;
    socklen_t FromSize = sizeof(From);
    const INT Received = recvfrom(Socket, Buffer, 0x1000, 0, reinterpret_cast<sockaddr*>(&From), &FromSize);
    if (Received == -1)
    {
        *static_cast<DWORD*>(Result) = 0;
        if (!WouldBlock(errno))
            GLog->Logf(NAME_Log, TEXT("ReadText: Error reading text."));
    }
    else
    {
        *Addr = MakeIpAddr(From);
        *Str = Buffer;
        *static_cast<DWORD*>(Result) = Received;
    }
}

// 0x0023150a
UBOOL AUdpLink::Tick(FLOAT DeltaTime, ELevelTick TickType)
{
    const UBOOL Ret = Super::Tick(DeltaTime, TickType);

    if (Socket == INVALID_SOCKET)
        return Ret;

    if (UNetDriver::GetNetworkState() == 2 && XLevel && XLevel->NetDriver)
    {
        if (FSessionKey* Key = GetHostSessionKey())
        {
            LocalXSessionID = BytesToString(Key->Id, sizeof(Key->Id));
            LocalXExchangeKey = BytesToString(Key->Key, sizeof(Key->Key));
            LocalXHostAddr = BytesToString(Key->XnAddr, sizeof(Key->XnAddr));
        }
    }

    if (ReceiveMode == 1)
    {
        BYTE Buffer[0x1000];
        sockaddr_in From;
        socklen_t FromSize = sizeof(From);
        const INT Received = recvfrom(Socket, Buffer, 0xfff, 0, reinterpret_cast<sockaddr*>(&From), &FromSize);
        if (Received != -1)
        {
            const FIpAddr Sender = MakeIpAddr(From);
            if (LinkMode == 0 || LinkMode == 1)
            {
                Buffer[Received] = 0;
                // 0x00231426 and 0x00231498
                struct { FIpAddr Addr; FString Text; } Parms = { Sender, FString(reinterpret_cast<const TCHAR*>(Buffer)) };
                ProcessEvent(FindFunctionChecked(FName(LinkMode == 0 ? TEXT("ReceivedText") : TEXT("ReceivedLine"), FNAME_Add)), &Parms);
            }
            else if (LinkMode == 2)
            {
                // 0x00230d05. same thunk bug as the tcp link, the script gets the pointer and not the data.
                struct { FIpAddr Addr; INT Count; BYTE Data[255]; } Parms = {};
                Parms.Addr = Sender;
                Parms.Count = Received;
                BYTE* Ptr = Buffer;
                memcpy(Parms.Data, &Ptr, sizeof(Ptr));
                ProcessEvent(FindFunctionChecked(FName(TEXT("ReceivedBinary"), FNAME_Add)), &Parms);
            }
        }
    }
    else if (ReceiveMode == 0)
    {
        const INT Ready = SelectSocket(Socket, 0);
        DataPending = (Ready != 0 && Ready != -1) ? 1 : 0;
    }
    return Ret;
}
