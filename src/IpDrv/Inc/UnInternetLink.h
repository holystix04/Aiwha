#pragma once

// the link classes the master server code and script side links sit on. pc names, xbox layouts.
#include "IpDrvClasses.h"

// sockaddr and socket of one end of a link. 0x18 bytes on the xbox.
struct FSocketData
{
    sockaddr_in Addr;   // 0x00
    INT         Port;   // 0x10
    SOCKET      Socket; // 0x14

    // 0x0022b1f8
    void UpdateFromSocket();
    // 0x00234ed4
    FString GetString(UBOOL bShowPort) const;
};

// 0x0022d75b, a dotted address or INADDR_NONE. host order, as FIpAddr keeps it.
FIpAddr MakeIpAddr(const TCHAR* Host, INT Port);
// 0x00234ded
FIpAddr MakeIpAddr(const sockaddr_in& Addr);
// 0x00234e10
sockaddr_in GetSockAddr(const FIpAddr& Addr);
// 0x00234f02
FString IpAddrString(const FIpAddr& Addr, UBOOL bShowPort);

// the pc's FIpAddr::operator== (0x107067b0). nothing on the pc calls it.
inline UBOOL operator==(const FIpAddr& A, const FIpAddr& B)
{
    return A.Addr == B.Addr && A.Port == B.Port;
}

// the pc's 0x107067d0. nothing on the pc calls it.
inline FArchive& operator<<(FArchive& Ar, FIpAddr& Addr)
{
    Ar.Serialize(&Addr.Addr, 4);
    Ar.Serialize(&Addr.Port, 4);
    return Ar;
}

class FInternetLink
{
public:
    FSocketData Data;   // 0x04
    // 0x004e77c4 to 0x004e77d0. nothing on the xbox sets them, so links are never throttled.
    static INT ThrottleSend;
    static INT ThrottleReceive;
    static INT BandwidthSendBudget;
    static INT BandwidthReceiveBudget;

    FInternetLink() {}
    // the pc's 0x10704020. nothing on the pc calls it.
    explicit FInternetLink(const FSocketData& InData) : Data(InData) {}

    // 0x0022f263
    virtual UBOOL HasBudgetToRecv();
    virtual ~FInternetLink() {}

    // the pc's 0x107048b0. nothing on the pc calls it, so the links are never throttled there either.
    static void ThrottleBandwidth(INT SendBudget, INT ReceiveBudget)
    {
        BandwidthSendBudget = SendBudget;
        ThrottleSend = SendBudget != 0;
        ThrottleReceive = ReceiveBudget != 0;
        BandwidthReceiveBudget += ReceiveBudget;
        if (ReceiveBudget < BandwidthReceiveBudget)
            BandwidthReceiveBudget = ReceiveBudget;
    }
};

// connect state of a tcp link. numbers are the xbox's.
enum ETcpLinkState
{
    TCPSTATE_Closed     = 0,
    TCPSTATE_Listening  = 1,
    TCPSTATE_Connecting = 2,
    TCPSTATE_Connected  = 3,
    TCPSTATE_ShutDown   = 4, // sends are shut down, reads go on
    TCPSTATE_Closing    = 5, // flushing the send buffer
};

enum ETcpLinkMode
{
    TCPMODE_Stream = 0,
    TCPMODE_Framed = 1, // packets through FArchiveTcpWriter and FArchiveTcpReader
};

struct FArchiveTcpWriter;
struct FArchiveTcpReader;
class FResolveInfo;

// vtable 0x003fac30, slots in declaration order
class FTcpLink : public FInternetLink
{
public:
    TArray<BYTE> RecvBuffer;        // 0x1c
    TArray<BYTE> SendBuffer;        // 0x24
    FResolveInfo* ResolveInfo;      // 0x2c
    INT BytesSent;                  // 0x30
    INT BytesRecvd;                 // 0x34
    INT LastActivity;               // 0x38, in whole seconds
    INT State;                      // 0x3c
    INT LinkMode;                   // 0x40
    FArchiveTcpWriter* Writer;      // 0x44
    FArchiveTcpReader* Reader;      // 0x48

    // 0x00233661
    FTcpLink();
    // the pc's 0x107049d0: a link on a socket that is already connected. nothing on the pc calls it.
    explicit FTcpLink(const FSocketData& InData);

    // 0x0022d949
    UBOOL HasBudgetToRecv() override;
    // 0x0022da25
    virtual INT InternalDataAvailable();
    // 0x0022da2f
    virtual UBOOL HasSendPending();
    // 0x00233110
    ~FTcpLink() override;
    // 0x00233df9. buffers whatever could not be sent right away and reports it all as sent.
    virtual INT Send(BYTE* Buffer, INT Count);
    // 0x00233156
    virtual INT Recv(BYTE* Buffer, INT Count);
    // 0x00232fb5
    virtual void PeekData(BYTE*& Buffer, INT& Count);
    // 0x0022da60
    virtual INT DataAvailable();
    // 0x002349ba
    virtual void SetLinkMode(INT Mode);
    // 0x002336df
    virtual void Listen(INT Port);
    // 0x00233a55
    virtual void Connect(FIpAddr Addr);
    // 0x00232cc6
    virtual UBOOL Poll(INT WaitTime);
    // 0x00232a4a
    virtual void WaitForConnections(INT WaitTime);
    // 0x0023391f
    virtual void ReceivePendingData();
    // 0x00233cc6
    virtual void SendPendingData();
    // 0x00232af5
    virtual void Close(UBOOL bImmediate);
    // 0x00232f61
    virtual void Resolve(const TCHAR* Host);

    // event slots, all empty on the base class
    virtual void OnResolved(FIpAddr Addr) {}
    virtual void OnResolveFailed() {}
    virtual void OnIncomingConnection(FSocketData Incoming) {}
    virtual void OnConnectionSucceeded() {}
    virtual void OnConnectionFailed() {}
    virtual void OnClosed() {}
    virtual void OnDataReceived() {}
};

// vtable 0x003fab08, slots in declaration order
class FUdpLink : public FInternetLink
{
public:
    UBOOL bKeepSocket;  // 0x1c, keeps the socket open on destroy
    INT BytesSent;      // 0x20
    INT BytesRecvd;     // 0x24

    // 0x00234048
    FUdpLink();
    // the pc's 0x10705920: a link on a socket someone else owns. nothing on the pc calls it.
    explicit FUdpLink(const FSocketData& InData) : FInternetLink(InData), bKeepSocket(1), BytesSent(0), BytesRecvd(0) {}
    // 0x00232b1c
    ~FUdpLink() override;

    // 0x002340aa
    virtual INT BindPort(INT Port);
    // 0x00232b39
    virtual void Poll();
    // 0x002342c2
    virtual INT SendTo(FIpAddr Addr, BYTE* Buffer, INT Count);
    // pure on the xbox (0x00278e3f)
    virtual void OnReceivedData(FIpAddr Addr, BYTE* Buffer, INT Count) = 0;
};

// vtable 0x003fab48, shared base of the tcp packet archives
struct FArchiveTcpSocket : public FArchive
{
    FTcpLink* Link;     // 0x20

    // 0x00232bed
    FArchiveTcpSocket(FTcpLink* InLink) : Link(InLink) {}
    // the pc's 0x10706840. nothing on the pc calls it.
    void SetArVer(INT InVer)
    {
        ArVer = InVer;
        ArNetVer = InVer | 0x80000000;
    }
};

// vtable 0x003fadc0
struct FArchiveTcpWriter : public FArchiveTcpSocket
{
    TArray<BYTE> Buffer;    // 0x24, starts with a length word

    // 0x00233f2f
    FArchiveTcpWriter(FTcpLink* InLink);
    // 0x00234503
    ~FArchiveTcpWriter() override;
    // 0x00233f7d
    void Serialize(void* V, INT Length) override;
    // 0x00233fd7
    void Flush() override;
};

// vtable 0x003faf18
struct FArchiveTcpReader : public FArchiveTcpSocket
{
    struct FPacket
    {
        INT Size;
        TArray<BYTE> Data;
    };

    TArray<FPacket> Packets;    // 0x24
    UBOOL bAtEnd;               // 0x2c

    // 0x0023490e
    FArchiveTcpReader(FTcpLink* InLink);
    // 0x0023466a inlined
    ~FArchiveTcpReader() override;
    // 0x00234935
    void Serialize(void* V, INT Length) override;
    // 0x00168422 (shared)
    UBOOL AtEnd() override { return bAtEnd; }
    // 0x000547c6
    INT GetMaxSerializeSize() override { return 10000; }
    // 0x0023454f
    virtual void ReceiveDataFromLink();
    // 0x00232fd0
    virtual INT CompletePacketsAvailable();
};

// vtable 0x003fabc0. the first dword of a packet is the sender's archive version.
struct FArchiveUdpReader : public FArchive
{
    BYTE* Buffer;   // 0x20
    INT Count;      // 0x24

    // 0x0023301a
    FArchiveUdpReader(BYTE* InData, INT InCount);
    // 0x0023307c
    void Serialize(void* V, INT Length) override;
    // 0x00232be4
    UBOOL AtEnd() override { return Count == 0; }
    // 0x000547c6
    INT GetMaxSerializeSize() override { return 10000; }
};

// vtable 0x003faea0
struct FArchiveUdpWriter : public FArchive
{
    FUdpLink* Link;         // 0x20
    FIpAddr Dest;           // 0x24
    TArray<BYTE> Buffer;    // 0x2c, starts with the archive version

    // 0x00234347
    FArchiveUdpWriter(FUdpLink* InLink, FIpAddr InDest);
    // 0x002343b7
    ~FArchiveUdpWriter() override = default;
    // 0x002343e1
    void Serialize(void* V, INT Length) override;
    // 0x0023443b
    void Flush() override;
    // the pc's 0x10703d10: the bytes written so far, the version word included
    INT Tell() override { return Buffer.Num(); }
};
