#include <string.h>

#include "UnInternetLink.h"

// socket errors the tcp and udp links report; the xbox prints winsock numbers
static INT LastSocketError()
{
    return WSAGetLastError();
}

// ---------------------------------------------------------------------------------------------- addresses

void FSocketData::UpdateFromSocket()
{
    socklen_t Size = sizeof(Addr);
    getsockname(Socket, reinterpret_cast<sockaddr*>(&Addr), &Size);
    Port = ntohs(Addr.sin_port);
}

FString FSocketData::GetString(UBOOL bShowPort) const
{
    return IpString(Addr.sin_addr, bShowPort ? ntohs(Addr.sin_port) : 0);
}

FIpAddr MakeIpAddr(const TCHAR* Host, INT Port)
{
    FIpAddr Result;
    Result.Addr = htonl(inet_addr(Host));
    Result.Port = Port;
    return Result;
}

FIpAddr MakeIpAddr(const sockaddr_in& Addr)
{
    FIpAddr Result;
    Result.Addr = htonl(Addr.sin_addr.s_addr);
    Result.Port = ntohs(Addr.sin_port);
    return Result;
}

sockaddr_in GetSockAddr(const FIpAddr& Addr)
{
    sockaddr_in Result = {};
    Result.sin_family = AF_INET;
    Result.sin_port = htons(static_cast<_WORD>(Addr.Port));
    Result.sin_addr.s_addr = htonl(Addr.Addr);
    return Result;
}

FString IpAddrString(const FIpAddr& Addr, UBOOL bShowPort)
{
    in_addr In;
    In.s_addr = htonl(Addr.Addr);
    return IpString(In, bShowPort ? Addr.Port : 0);
}

// ---------------------------------------------------------------------------------------------- links
// both builds send the links' messages to GWarn. the links bind the address GetLocalBindAddr gives; the xbox's
// system link bound any.

INT FInternetLink::ThrottleSend = 0;
INT FInternetLink::ThrottleReceive = 0;
INT FInternetLink::BandwidthSendBudget = 0;
INT FInternetLink::BandwidthReceiveBudget = 0;

UBOOL FInternetLink::HasBudgetToRecv()
{
    return !ThrottleReceive || BandwidthReceiveBudget > 0;
}

FTcpLink::FTcpLink()
    : ResolveInfo(nullptr)
    , BytesSent(0)
    , BytesRecvd(0)
    , State(TCPSTATE_Closed)
    , LinkMode(TCPMODE_Stream)
    , Writer(nullptr)
    , Reader(nullptr)
{
    memset(&Data, 0, sizeof(Data));
    FString Error;
    InitSockets(Error);
    Data.Socket = INVALID_SOCKET;
    LastActivity = static_cast<INT>(appSeconds());
}

FTcpLink::FTcpLink(const FSocketData& InData)
    : FInternetLink(InData)
    , ResolveInfo(nullptr)
    , BytesSent(0)
    , BytesRecvd(0)
    , State(TCPSTATE_Connected)
    , LinkMode(TCPMODE_Stream)
    , Writer(nullptr)
    , Reader(nullptr)
{
    LastActivity = static_cast<INT>(appSeconds());
}

FTcpLink::~FTcpLink()
{
    if (State != TCPSTATE_Closed)
    {
        closesocket(Data.Socket);
        Data.Socket = INVALID_SOCKET;
    }
    delete Writer;
    delete Reader;
}

UBOOL FTcpLink::HasBudgetToRecv()
{
    return (!ThrottleReceive || BandwidthReceiveBudget > 0) && State != TCPSTATE_Closing;
}

INT FTcpLink::InternalDataAvailable()
{
    return RecvBuffer.Num();
}

UBOOL FTcpLink::HasSendPending()
{
    return ((SendBuffer.Num() && (!ThrottleSend || BandwidthSendBudget > 0)) || State == TCPSTATE_Closing)
        && State != TCPSTATE_ShutDown && State != TCPSTATE_Closed;
}

INT FTcpLink::Send(BYTE* Buffer, INT Count)
{
    if (State != TCPSTATE_Connected)
        return 0;

    INT Sent = 0;
    if (SendBuffer.Num() == 0 && (!ThrottleSend || BandwidthSendBudget > 0))
    {
        const INT ToSend = (ThrottleSend && BandwidthSendBudget < Count) ? BandwidthSendBudget : Count;
        Sent = static_cast<INT>(send(Data.Socket, Buffer, ToSend, 0));
        if (Sent == SOCKET_ERROR)
        {
            const INT Code = LastSocketError();
            if (!WouldBlock(Code))
                GWarn->Logf(TEXT("!!Send() got SOCKET_ERROR %d for %s"), Code, *Data.GetString(1));
            Sent = 0;
        }
    }
    if (Sent != Count)
    {
        const INT Rest = Count - Sent;
        const INT Index = SendBuffer.Add(Rest);
        memcpy(&SendBuffer[Index], Buffer + Sent, Rest);
    }
    BytesSent += Sent;
    LastActivity = static_cast<INT>(appSeconds());
    if (ThrottleSend)
        BandwidthSendBudget -= Sent;
    return Count;
}

INT FTcpLink::Recv(BYTE* Buffer, INT Count)
{
    INT Got = RecvBuffer.Num();
    if (Count <= Got)
        Got = Count;
    if (Got < 0)
        Got = 0;
    if (Got)
        memcpy(Buffer, RecvBuffer.GetData(), Got);
    RecvBuffer.Remove(0, Got);
    return Got;
}

void FTcpLink::PeekData(BYTE*& Buffer, INT& Count)
{
    Count = RecvBuffer.Num();
    Buffer = RecvBuffer.GetData();
}

INT FTcpLink::DataAvailable()
{
    if (LinkMode == TCPMODE_Framed)
        return Reader->CompletePacketsAvailable();
    return RecvBuffer.Num();
}

void FTcpLink::SetLinkMode(INT Mode)
{
    LinkMode = Mode;
    if (Mode == TCPMODE_Framed)
    {
        if (!Writer)
            Writer = new FArchiveTcpWriter(this);
        if (!Reader)
            Reader = new FArchiveTcpReader(this);
    }
    else
    {
        if (Writer)
        {
            delete Writer;
            Writer = nullptr;
        }
        if (Reader)
        {
            delete Reader;
            Reader = nullptr;
        }
    }
}

void FTcpLink::Listen(INT InPort)
{
    Data.Addr.sin_family = AF_INET;
    Data.Socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    SetNonBlocking(Data.Socket);
    SetSocketReuseAddr(Data.Socket);
    Data.Port = InPort;
    Data.Addr.sin_port = htons(static_cast<_WORD>(InPort));
    Data.Addr.sin_addr = GetLocalBindAddr(*GWarn);
    if (bind(Data.Socket, reinterpret_cast<sockaddr*>(&Data.Addr), sizeof(Data.Addr)) == SOCKET_ERROR)
        GError->Logf(TEXT("Failed to bind listen socket"));
    if (listen(Data.Socket, 200) == SOCKET_ERROR)
        GError->Logf(TEXT("Failed to listen on TCP socket"));
    GWarn->Logf(TEXT("TCP socket %d listening on port %d"), Data.Socket, Data.Port);
    State = TCPSTATE_Listening;
}

void FTcpLink::Connect(FIpAddr Addr)
{
    if (State != TCPSTATE_Closed)
    {
        closesocket(Data.Socket);
        Data.Socket = INVALID_SOCKET;
        State = TCPSTATE_Closed;
    }
    Data.Addr.sin_family = AF_INET;
    Data.Socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    SetNonBlocking(Data.Socket);
    Data.Addr.sin_addr = GetLocalBindAddr(*GWarn);
    Data.Addr.sin_port = 0;
    Data.Port = 0;
    SetSocketReuseAddr(Data.Socket);
    if (bind(Data.Socket, reinterpret_cast<sockaddr*>(&Data.Addr), sizeof(Data.Addr)) == SOCKET_ERROR)
        GError->Logf(TEXT("Failed to bind connect socket"));
    Data.UpdateFromSocket();

    sockaddr_in Remote = GetSockAddr(Addr);
    if (connect(Data.Socket, reinterpret_cast<sockaddr*>(&Remote), sizeof(Remote)) == SOCKET_ERROR)
    {
        const INT Code = LastSocketError();
        if (!WouldBlock(Code))
            GWarn->Logf(TEXT("Connect() returned SOCKET_ERROR: %d"), Code);
    }
    State = TCPSTATE_Connecting;
}

UBOOL FTcpLink::Poll(INT WaitTime)
{
    if (ResolveInfo && ResolveInfo->Resolved())
    {
        if (!ResolveInfo->GetError())
        {
            sockaddr_in Found = {};
            Found.sin_addr = ResolveInfo->Addr;
            delete ResolveInfo;
            ResolveInfo = nullptr;
            OnResolved(MakeIpAddr(Found));
        }
        else
        {
            delete ResolveInfo;
            ResolveInfo = nullptr;
            OnResolveFailed();
        }
    }

    timeval Timeout;
    Timeout.tv_sec = WaitTime;
    Timeout.tv_usec = 0;

    if (State == TCPSTATE_Connecting)
    {
        fd_set WriteSet, ExceptSet;
        FD_ZERO(&WriteSet);
        FD_ZERO(&ExceptSet);
        FD_SET(Data.Socket, &WriteSet);
        FD_SET(Data.Socket, &ExceptSet);
        const INT Ready = select(Data.Socket + 1, nullptr, &WriteSet, &ExceptSet, &Timeout);
        if (Ready != SOCKET_ERROR)
        {
            if (Ready == 0)
                return 1;
            if (FD_ISSET(Data.Socket, &WriteSet))
            {
                State = TCPSTATE_Connected;
                OnConnectionSucceeded();
            }
            else if (FD_ISSET(Data.Socket, &ExceptSet))
            {
                State = TCPSTATE_Closed;
                OnConnectionFailed();
            }
            return 1;
        }
        GWarn->Logf(TEXT("!! Error checking socket status: %i"), LastSocketError());
        return 0;
    }

    if (State != TCPSTATE_Connected)
        return 0;

    fd_set ReadSet, WriteSet;
    FD_ZERO(&ReadSet);
    FD_ZERO(&WriteSet);
    const UBOOL bRead = HasBudgetToRecv();
    const UBOOL bWrite = HasSendPending();
    if (bRead)
        FD_SET(Data.Socket, &ReadSet);
    if (bWrite)
        FD_SET(Data.Socket, &WriteSet);
    if (!bRead && !bWrite)
    {
        if (WaitTime)
            appSleep(static_cast<FLOAT>(WaitTime));
        return 1;
    }

    const INT Ready = select(Data.Socket + 1, bRead ? &ReadSet : nullptr, bWrite ? &WriteSet : nullptr, nullptr, &Timeout);
    if (Ready == SOCKET_ERROR)
    {
        GWarn->Logf(TEXT("!! Error checking socket status: %i"), LastSocketError());
        return 0;
    }
    if (Ready == 0)
        return 1;
    if (!bRead)
    {
        SendPendingData();
        return 1;
    }
    if (bWrite && FD_ISSET(Data.Socket, &WriteSet))
        SendPendingData();
    if (!bWrite || FD_ISSET(Data.Socket, &ReadSet))
        ReceivePendingData();
    return 1;
}

void FTcpLink::WaitForConnections(INT WaitTime)
{
    fd_set ReadSet;
    FD_ZERO(&ReadSet);
    FD_SET(Data.Socket, &ReadSet);
    timeval Timeout;
    Timeout.tv_sec = WaitTime;
    Timeout.tv_usec = 0;
    const INT Ready = select(Data.Socket + 1, &ReadSet, nullptr, nullptr, &Timeout);
    if (Ready == SOCKET_ERROR)
    {
        GWarn->Logf(TEXT("!! Error checking socket status: %i"), LastSocketError());
        return;
    }
    if (Ready == 0)
        return;

    FSocketData Incoming;
    // the xbox leaves the port field uninitialized here
    Incoming.Port = 0;
    socklen_t Size = sizeof(Incoming.Addr);
    Incoming.Socket = accept(Data.Socket, reinterpret_cast<sockaddr*>(&Incoming.Addr), &Size);
    if (Incoming.Socket != INVALID_SOCKET)
        OnIncomingConnection(Incoming);
    else
        GWarn->Logf(TEXT("!! Failed to accept queued connection: %i"), LastSocketError());
}

void FTcpLink::ReceivePendingData()
{
    if (ThrottleReceive && BandwidthReceiveBudget <= 0 && State != TCPSTATE_ShutDown)
        return;

    BYTE Buffer[0x400];
    INT Count = static_cast<INT>(recv(Data.Socket, Buffer, sizeof(Buffer), 0));
    if (Count < 1)
    {
        closesocket(Data.Socket);
        Data.Socket = INVALID_SOCKET;
        State = TCPSTATE_Closed;
        OnClosed();
        return;
    }

    BytesRecvd += Count;
    LastActivity = static_cast<INT>(appSeconds());
    if (ThrottleReceive)
        BandwidthReceiveBudget -= Count;
    for (;;)
    {
        const INT Index = RecvBuffer.Add(Count);
        memcpy(&RecvBuffer[Index], Buffer, Count);
        Count = static_cast<INT>(recv(Data.Socket, Buffer, sizeof(Buffer), 0));
        if (Count < 1)
            break;
        BytesRecvd += Count;
        if (ThrottleReceive)
        {
            BandwidthReceiveBudget -= Count;
            if (BandwidthReceiveBudget <= 0)
                break;
        }
    }

    if (State != TCPSTATE_ShutDown)
    {
        if (LinkMode == TCPMODE_Framed)
        {
            Reader->ReceiveDataFromLink();
            if (Reader->CompletePacketsAvailable() == 0)
                return;
        }
        OnDataReceived();
    }
}

void FTcpLink::SendPendingData()
{
    if (State != TCPSTATE_Connected && State != TCPSTATE_Closing)
        return;

    while (SendBuffer.Num() && (!ThrottleSend || BandwidthSendBudget > 0))
    {
        INT ToSend = SendBuffer.Num();
        if (ToSend > 0x1000)
            ToSend = 0x1000;
        if (ThrottleSend && BandwidthSendBudget < ToSend)
            ToSend = BandwidthSendBudget;
        const INT Sent = static_cast<INT>(send(Data.Socket, SendBuffer.GetData(), ToSend, 0));
        if (Sent == SendBuffer.Num())
        {
            BytesSent += Sent;
            LastActivity = static_cast<INT>(appSeconds());
            if (ThrottleSend)
                BandwidthSendBudget -= Sent;
            SendBuffer.Empty();
        }
        else if (Sent == SOCKET_ERROR)
        {
            const INT Code = LastSocketError();
            if (WouldBlock(Code))
                break;
            GWarn->Logf(TEXT("!!SendPendingData() got SOCKET_ERROR: %d"), Code);
            State = TCPSTATE_Closing;
            SendBuffer.Empty();
        }
        else
        {
            SendBuffer.Remove(0, Sent);
            BytesSent += Sent;
            LastActivity = static_cast<INT>(appSeconds());
            if (ThrottleSend)
                BandwidthSendBudget -= Sent;
        }
    }

    if (State == TCPSTATE_Closing && SendBuffer.Num() == 0)
    {
        shutdown(Data.Socket, SD_SEND);
        State = TCPSTATE_ShutDown;
    }
}

void FTcpLink::Close(UBOOL bImmediate)
{
    if (bImmediate)
    {
        closesocket(Data.Socket);
        Data.Socket = INVALID_SOCKET;
        State = TCPSTATE_Closed;
    }
    else
    {
        State = TCPSTATE_Closing;
    }
}

void FTcpLink::Resolve(const TCHAR* Host)
{
    FIpAddr Addr = MakeIpAddr(Host, 0);
    if (Addr.Addr == -1)
        ResolveInfo = new FResolveInfo(Host);
    else
        OnResolved(Addr);
}

FUdpLink::FUdpLink()
    : bKeepSocket(0)
    , BytesSent(0)
    , BytesRecvd(0)
{
    memset(&Data, 0, sizeof(Data));
    FString Error;
    InitSockets(Error);
    Data.Addr.sin_family = AF_INET;
    Data.Socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    SetSocketReuseAddr(Data.Socket);
    SetNonBlocking(Data.Socket);
}

FUdpLink::~FUdpLink()
{
    if (!bKeepSocket)
    {
        closesocket(Data.Socket);
        Data.Socket = INVALID_SOCKET;
    }
}

INT FUdpLink::BindPort(INT InPort)
{
    Data.Port = InPort;
    Data.Addr.sin_port = htons(static_cast<_WORD>(InPort));
    Data.Addr.sin_addr = GetLocalBindAddr(*GWarn);
    INT TrueValue = 1;
    if (setsockopt(Data.Socket, SOL_SOCKET, SO_BROADCAST, &TrueValue, sizeof(TrueValue)))
        GError->Logf(TEXT("FUdpLink::BindPort: setsockopt failed"));
    if (bind(Data.Socket, reinterpret_cast<sockaddr*>(&Data.Addr), sizeof(Data.Addr)) == SOCKET_ERROR)
        GError->Logf(TEXT("FUdpLink::BindPort: Failed to bind UDP socket to port"));
    if (InPort == 0)
        Data.UpdateFromSocket();
    return 1;
}

void FUdpLink::Poll()
{
    for (;;)
    {
        BYTE Buffer[0x1000];
        sockaddr_in From;
        socklen_t FromSize = sizeof(From);
        const INT Count = static_cast<INT>(recvfrom(Data.Socket, Buffer, sizeof(Buffer), 0, reinterpret_cast<sockaddr*>(&From), &FromSize));
        if (Count == SOCKET_ERROR)
        {
            const INT Code = LastSocketError();
            if (WouldBlock(Code))
                return;
            // winsock's connection reset; posix reports it as connection refused
            if (Code == WSAECONNRESET || Code == WSAECONNREFUSED)
                continue;
            GWarn->Logf(TEXT("RecvFrom returned SOCKET_ERROR %d"), Code);
            return;
        }
        if (Count < 1)
            return;
        BytesRecvd += Count;
        OnReceivedData(MakeIpAddr(From), Buffer, Count);
    }
}

INT FUdpLink::SendTo(FIpAddr Addr, BYTE* Buffer, INT Count)
{
    sockaddr_in To = GetSockAddr(Addr);
    const INT Sent = static_cast<INT>(sendto(Data.Socket, Buffer, Count, 0, reinterpret_cast<sockaddr*>(&To), sizeof(To)));
    if (Sent < 0)
        GWarn->Logf(TEXT("SendTo: %s returned %d: %d"), *IpAddrString(Addr, 1), Sent, LastSocketError());
    BytesSent += Count;
    return Sent;
}

// ---------------------------------------------------------------------------------------------- archives

FArchiveTcpWriter::FArchiveTcpWriter(FTcpLink* InLink)
    : FArchiveTcpSocket(InLink)
{
    ArIsSaving = 1;
    Buffer.AddZeroed(4);
}

FArchiveTcpWriter::~FArchiveTcpWriter()
{
    Flush();
}

void FArchiveTcpWriter::Serialize(void* V, INT Length)
{
    const INT Index = Buffer.Add(Length);
    memcpy(&Buffer[Index], V, Length);
}

void FArchiveTcpWriter::Flush()
{
    const INT Count = Buffer.Num();
    if (Count > 4)
    {
        *reinterpret_cast<INT*>(Buffer.GetData()) = Count - 4;
        Link->Send(Buffer.GetData(), Count);
        Buffer.Empty();
        Buffer.AddZeroed(4);
    }
}

FArchiveTcpReader::FArchiveTcpReader(FTcpLink* InLink)
    : FArchiveTcpSocket(InLink)
    , bAtEnd(0)
{
    ArIsLoading = 1;
}

FArchiveTcpReader::~FArchiveTcpReader()
{
}

void FArchiveTcpReader::Serialize(void* V, INT Length)
{
    if (Packets.Num() && Packets[0].Size == Packets[0].Data.Num() && Length <= Packets[0].Size)
    {
        memcpy(V, Packets[0].Data.GetData(), Length);
        Packets[0].Data.Remove(0, Length);
        Packets[0].Size -= Length;
        if (Packets[0].Size == 0)
        {
            Packets.Remove(0, 1);
            bAtEnd = 1;
        }
        else
        {
            bAtEnd = 0;
        }
    }
    else
    {
        ArIsError = 1;
    }
}

void FArchiveTcpReader::ReceiveDataFromLink()
{
    for (INT Avail = Link->InternalDataAvailable(); Avail > 0; Avail = Link->InternalDataAvailable())
    {
        if (Packets.Num() == 0 || Packets.Last().Size <= Packets.Last().Data.Num())
        {
            if (Avail < 4)
                return;
            Packets.AddZeroed(1);
            Packets.Last().Size = 0;
            Link->Recv(reinterpret_cast<BYTE*>(&Packets.Last().Size), 4);
        }
        else
        {
            FPacket& Packet = Packets.Last();
            const INT Need = Packet.Size - Packet.Data.Num();
            if (Need < Avail)
                Avail = Need;
            const INT Index = Packet.Data.Add(Avail);
            Link->Recv(&Packet.Data[Index], Avail);
        }
    }
}

INT FArchiveTcpReader::CompletePacketsAvailable()
{
    INT Count = 0;
    for (INT i = 0; i < Packets.Num(); i++)
        if (Packets[i].Size == Packets[i].Data.Num())
            Count++;
    return Count;
}

FArchiveUdpReader::FArchiveUdpReader(BYTE* InData, INT InCount)
    : Buffer(InData)
    , Count(InCount)
{
    ArIsLoading = 1;
    if (InCount < 4)
    {
        ArVer = 0;
        Count = 0;
        ArNetVer = 0x80000000;
    }
    else
    {
        const DWORD Header = *reinterpret_cast<DWORD*>(InData);
        Buffer = InData + 4;
        ArVer = Header;
        Count = InCount - 4;
        ArNetVer = Header | 0x80000000;
    }
}

void FArchiveUdpReader::Serialize(void* V, INT Length)
{
    if (Length <= Count)
    {
        memcpy(V, Buffer, Length);
        Buffer += Length;
        Count -= Length;
    }
    else
    {
        Count = 0;
        ArIsError = 1;
    }
}

FArchiveUdpWriter::FArchiveUdpWriter(FUdpLink* InLink, FIpAddr InDest)
    : Link(InLink)
    , Dest(InDest)
{
    ArIsSaving = 1;
    Buffer.AddZeroed(4);
    *reinterpret_cast<INT*>(Buffer.GetData()) = ArVer;
}

void FArchiveUdpWriter::Serialize(void* V, INT Length)
{
    const INT Index = Buffer.Add(Length);
    memcpy(&Buffer[Index], V, Length);
}

void FArchiveUdpWriter::Flush()
{
    if (Buffer.Num())
    {
        Link->SendTo(Dest, Buffer.GetData(), Buffer.Num());
        Buffer.Empty();
    }
    Buffer.AddZeroed(4);
    *reinterpret_cast<INT*>(Buffer.GetData()) = ArVer;
}
