#pragma once

#include <memory>

#include "PortSocket.h"

// the name both drivers log for the socket layer
#define SOCKET_API TEXT("WinSock")

// 0x00234a65; the pc's 0x10714900. starts the host's sockets once and sets the network state to 1.
UBOOL InitSockets(FString& Error);
// 0x00234a6b; the pc's 0x107141d0 also names the startup and name lookup errors. -1 means the last error.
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

// the pc's getlocalhostaddr (0x10701690), where the xbox asked its network stack. HostAddr gets a MULTIHOME=
// address, else the address the machine's name resolves to. true when sockets may bind any address: the name
// resolved and PRIMARYNET is not on the command line. Out gets the failures.
UBOOL GetLocalHostAddr(FOutputDevice& Out, in_addr& HostAddr);
// the pc's getlocalbindaddr (0x10701990): the address sockets bind to, any unless MULTIHOME= or PRIMARYNET names one.
in_addr GetLocalBindAddr(FOutputDevice& Out);

// 0x00234dc1
UBOOL SetSocketLinger(SOCKET Socket);

// a name lookup in progress. 0x208 bytes.
class FResolveInfo
{
public:
    in_addr Addr;            // 0x00
    INT     ThreadId;        // 0x04, nonzero until the lookup ends
    TCHAR   HostName[256];   // 0x08
    TCHAR   Error[256];      // 0x108

    // 0x00229f16; the pc's 0x10701510 starts the lookup thread (0x10714820). the xbox's thread function was a stub,
    // so its lookups never ended.
    FResolveInfo(const TCHAR* InHostName);
    // port: takes the thread's result when it is done. the pc's thread writes into this object, which the game
    // may delete while the lookup still runs; ours writes into a block both share.
    UBOOL Resolved();
    const TCHAR* GetError() const { return Error[0] ? Error : nullptr; }

private:
    std::shared_ptr<struct FResolveLookup> Lookup;
};

// the pc's bindnextport (0x107015d0), inlined on the xbox. binds the first free port from the socket's address, up
// to Tries of them, Step apart. 0 when none could be bound.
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

// 0x0022c222; the pc's 0x107111d0. a system link key as text.
FString BytesToString(const BYTE* Data, DWORD Size);
// 0x0022b5b3; the pc's 0x10711310
void StringToBytes(BYTE* Out, DWORD Size, const FString& Text);
