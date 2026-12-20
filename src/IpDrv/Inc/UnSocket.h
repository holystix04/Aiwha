#pragma once

#include "PortSocket.h"

// the name both drivers log for the socket layer
#define SOCKET_API TEXT("WinSock")

// 0x00234a65. the xbox only reports whether its network stack started.
UBOOL InitSockets(FString& Error);
// 0x00234a6b. the error's winsock name; -1 means the last error.
const TCHAR* SocketError(INT Code = -1);

inline UBOOL WouldBlock(INT Code)
{
    return Code == WSAEWOULDBLOCK || Code == WSAEINPROGRESS;
}
// 0x00234d7d
UBOOL SetNonBlocking(SOCKET Socket);
// 0x00234d9e
UBOOL SetSocketReuseAddr(SOCKET Socket, UBOOL ReUse = 1);
// 0x00234e4c. "a.b.c.d", with ":port" when a port is given.
FString IpString(in_addr Addr, INT Port = 0);

// 0x00234d57
inline void IpSetBytes(in_addr& Addr, BYTE A, BYTE B, BYTE C, BYTE D)
{
    BYTE* Bytes = reinterpret_cast<BYTE*>(&Addr.s_addr);
    Bytes[0] = A;
    Bytes[1] = B;
    Bytes[2] = C;
    Bytes[3] = D;
}

// 0x00234d7a
inline void IpSetInt(in_addr& Addr, DWORD Value)
{
    Addr.s_addr = Value;
}

// port: stands in for XNetGetTitleXnAddr's address, the machine's own ipv4 address. 0 when it has none.
in_addr GetTitleAddr();

// the address sockets bind to: a MULTIHOME= address, else any. PRIMARYNET binds the machine's own address.
// inlined by both the net driver and BindPort on the xbox; Out gets the bad address message.
in_addr GetLocalHostAddr(FOutputDevice& Out);

// 0x00234dc1
UBOOL SetSocketLinger(SOCKET Socket);

// a name lookup in progress. 0x208 bytes on the xbox.
class FResolveInfo
{
public:
    in_addr Addr;            // 0x00
    INT     ThreadId;        // 0x04, nonzero until the lookup ends
    TCHAR   HostName[256];   // 0x08
    TCHAR   Error[256];      // 0x108

    // 0x00229f16. the xbox starts a thread whose function is a stub, so the lookup never ends.
    FResolveInfo(const TCHAR* InHostName);
    UBOOL Resolved() const { return ThreadId == 0; }
    const TCHAR* GetError() const { return Error[0] ? Error : nullptr; }
};

// binds the first free port from the socket's address, up to Tries of them, Step apart.
// inlined on the xbox. 0 when none could be bound.
INT BindNextPort(SOCKET Socket, sockaddr_in& Addr, INT Tries, INT Step);

// 0x00234d1f, address and port
inline UBOOL AddressesMatch(const sockaddr_in& A, const sockaddr_in& B)
{
    return A.sin_addr.s_addr == B.sin_addr.s_addr && A.sin_port == B.sin_port && A.sin_family == B.sin_family;
}

// 0x00234d40, address only
inline UBOOL AddressesMatchIp(const sockaddr_in& A, const sockaddr_in& B)
{
    return A.sin_addr.s_addr == B.sin_addr.s_addr && A.sin_family == B.sin_family;
}

// a system link session key. 0x40 bytes on the xbox.
struct FSessionKey
{
    BYTE Id[8];         // 0x00
    BYTE Key[16];       // 0x08
    BYTE XnAddr[36];    // 0x18
    INT  RefCount;      // 0x3c
};

// 0x0022c222
FString BytesToString(const BYTE* Data, DWORD Size);
// 0x0022b1a0
FSessionKey* GetHostSessionKey();

// port: stand-ins for the xbox system link calls.
INT XNetCreateKey(BYTE* Id, BYTE* Key);
INT XNetRegisterKey(const BYTE* Id, const BYTE* Key);
INT XNetUnregisterKey(const BYTE* Id);
INT XNetQosListen(const BYTE* Id, const void* Data, DWORD DataSize, DWORD BitsPerSec, DWORD Flags);
INT XNetGetTitleXnAddr(BYTE* XnAddr);
INT XNetXnAddrToInAddr(const BYTE* XnAddr, const BYTE* Id, in_addr* Addr);
