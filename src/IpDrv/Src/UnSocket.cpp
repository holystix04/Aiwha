#include <cstring>

#include "UnSocket.h"

#if defined(_WIN32)
// the crt has posix names too, with other values
#define SOCKET_CODE(Name) WSA##Name
#else
#include <ifaddrs.h>
#include <net/if.h>
#define SOCKET_CODE(Name) Name
#endif

UBOOL InitSockets(FString& Error)
{
#if defined(_WIN32)
    WSADATA Data;
    static const INT Code = WSAStartup(MAKEWORD(2, 2), &Data);
    if (Code != 0)
    {
        Error = FString::Printf(TEXT("WSAStartup failed (%s)"), SocketError(Code));
        return 0;
    }
#endif
    return 1;
}

const TCHAR* SocketError(INT Code)
{
    if (Code == -1)
        Code = WSAGetLastError();
    switch (Code)
    {
    case 0:               return TEXT("WSANO_ERROR");
    case SOCKET_CODE(EINTR):           return TEXT("WSAEINTR");
    case SOCKET_CODE(EBADF):           return TEXT("WSAEBADF");
    case SOCKET_CODE(EACCES):          return TEXT("WSAEACCES");
    case SOCKET_CODE(EFAULT):          return TEXT("WSAEFAULT");
    case SOCKET_CODE(EINVAL):          return TEXT("WSAEINVAL");
    case SOCKET_CODE(EMFILE):          return TEXT("WSAEMFILE");
    case SOCKET_CODE(EWOULDBLOCK):     return TEXT("WSAEWOULDBLOCK");
    case SOCKET_CODE(EINPROGRESS):     return TEXT("WSAEINPROGRESS");
    case SOCKET_CODE(EALREADY):        return TEXT("WSAEALREADY");
    case SOCKET_CODE(ENOTSOCK):        return TEXT("WSAENOTSOCK");
    case SOCKET_CODE(EDESTADDRREQ):    return TEXT("WSAEDESTADDRREQ");
    case SOCKET_CODE(EMSGSIZE):        return TEXT("WSAEMSGSIZE");
    case SOCKET_CODE(EPROTOTYPE):      return TEXT("WSAEPROTOTYPE");
    case SOCKET_CODE(ENOPROTOOPT):     return TEXT("WSAENOPROTOOPT");
    case SOCKET_CODE(EPROTONOSUPPORT): return TEXT("WSAEPROTONOSUPPORT");
    case SOCKET_CODE(ESOCKTNOSUPPORT): return TEXT("WSAESOCKTNOSUPPORT");
    case SOCKET_CODE(EOPNOTSUPP):      return TEXT("WSAEOPNOTSUPP");
    case SOCKET_CODE(EPFNOSUPPORT):    return TEXT("WSAEPFNOSUPPORT");
    case SOCKET_CODE(EAFNOSUPPORT):    return TEXT("WSAEAFNOSUPPORT");
    case SOCKET_CODE(EADDRINUSE):      return TEXT("WSAEADDRINUSE");
    case SOCKET_CODE(EADDRNOTAVAIL):   return TEXT("WSAEADDRNOTAVAIL");
    case SOCKET_CODE(ENETDOWN):        return TEXT("WSAENETDOWN");
    case SOCKET_CODE(ENETUNREACH):     return TEXT("WSAENETUNREACH");
    case SOCKET_CODE(ENETRESET):       return TEXT("WSAENETRESET");
    case SOCKET_CODE(ECONNABORTED):    return TEXT("WSAECONNABORTED");
    case SOCKET_CODE(ECONNRESET):      return TEXT("WSAECONNRESET");
    case SOCKET_CODE(ENOBUFS):         return TEXT("WSAENOBUFS");
    case SOCKET_CODE(EISCONN):         return TEXT("WSAEISCONN");
    case SOCKET_CODE(ENOTCONN):        return TEXT("WSAENOTCONN");
    case SOCKET_CODE(ESHUTDOWN):       return TEXT("WSAESHUTDOWN");
    case SOCKET_CODE(ETOOMANYREFS):    return TEXT("WSAETOOMANYREFS");
    case SOCKET_CODE(ETIMEDOUT):       return TEXT("WSAETIMEDOUT");
    case SOCKET_CODE(ECONNREFUSED):    return TEXT("WSAECONNREFUSED");
    case SOCKET_CODE(ELOOP):           return TEXT("WSAELOOP");
    case SOCKET_CODE(ENAMETOOLONG):    return TEXT("WSAENAMETOOLONG");
    case SOCKET_CODE(EHOSTDOWN):       return TEXT("WSAEHOSTDOWN");
    case SOCKET_CODE(EHOSTUNREACH):    return TEXT("WSAEHOSTUNREACH");
    case SOCKET_CODE(ENOTEMPTY):       return TEXT("WSAENOTEMPTY");
#if defined(EPROCLIM) || defined(_WIN32)
    case SOCKET_CODE(EPROCLIM):        return TEXT("WSAEPROCLIM");
#endif
    case SOCKET_CODE(EUSERS):          return TEXT("WSAEUSERS");
    case SOCKET_CODE(EDQUOT):          return TEXT("WSAEDQUOT");
    case SOCKET_CODE(ESTALE):          return TEXT("WSAESTALE");
    case SOCKET_CODE(EREMOTE):         return TEXT("WSAEREMOTE");
    default:              return TEXT("WSA_Unknown");
    }
}

UBOOL SetNonBlocking(SOCKET Socket)
{
#if defined(_WIN32)
    u_long On = 1;
    return ioctlsocket(Socket, FIONBIO, &On) == 0;
#else
    const INT Flags = fcntl(Socket, F_GETFL, 0);
    return Flags != -1 && fcntl(Socket, F_SETFL, Flags | O_NONBLOCK) == 0;
#endif
}

UBOOL SetSocketReuseAddr(SOCKET Socket, UBOOL ReUse)
{
    INT Value = ReUse ? 1 : 0;
    return setsockopt(Socket, SOL_SOCKET, SO_REUSEADDR, &Value, sizeof(Value)) == 0;
}

FString IpString(in_addr Addr, INT Port)
{
    const BYTE* Bytes = reinterpret_cast<const BYTE*>(&Addr.s_addr);
    FString Result = FString::Printf(TEXT("%i.%i.%i.%i"), Bytes[0], Bytes[1], Bytes[2], Bytes[3]);
    if (Port)
        Result += FString::Printf(TEXT(":%i"), Port);
    return Result;
}

in_addr GetLocalHostAddr(FOutputDevice& Out)
{
    in_addr HostAddr;
    IpSetInt(HostAddr, 0);
    TCHAR Home[256] = TEXT("");
    if (Parse(appCmdLine(), TEXT("MULTIHOME="), Home, ARRAY_COUNT(Home)))
    {
        TCHAR* B = appStrchr(Home, '.');
        TCHAR* C = B ? appStrchr(B + 1, '.') : nullptr;
        TCHAR* D = C ? appStrchr(C + 1, '.') : nullptr;
        if (D)
            IpSetBytes(HostAddr, appAtoi(Home), appAtoi(B + 1), appAtoi(C + 1), appAtoi(D + 1));
        else
            Out.Logf(TEXT("Invalid multihome IP address %s"), Home);
        return HostAddr;
    }
    HostAddr = GetTitleAddr();
    const UBOOL AnyAddr = !ParseParam(appCmdLine(), TEXT("PRIMARYNET"));
    // 0x004e7194
    static UBOOL First = 1;
    if (First)
    {
        First = 0;
        GLog->Logf(NAME_Init, TEXT("%s: XBox doesn't support gethostname() (%s)"), SOCKET_API, *IpString(HostAddr));
    }
    if (AnyAddr)
        IpSetInt(HostAddr, 0);
    return HostAddr;
}

in_addr GetTitleAddr()
{
    in_addr Result;
    Result.s_addr = 0;
#if defined(_WIN32)
    char Name[256];
    addrinfo Hints = {}, *List = nullptr;
    Hints.ai_family = AF_INET;
    if (gethostname(Name, sizeof(Name)) != 0 || getaddrinfo(Name, nullptr, &Hints, &List) != 0)
        return Result;
    if (List)
        Result = reinterpret_cast<sockaddr_in*>(List->ai_addr)->sin_addr;
    freeaddrinfo(List);
#else
    ifaddrs* List = nullptr;
    if (getifaddrs(&List) != 0)
        return Result;
    for (ifaddrs* It = List; It; It = It->ifa_next)
    {
        if (It->ifa_addr && It->ifa_addr->sa_family == AF_INET && !(It->ifa_flags & IFF_LOOPBACK))
        {
            Result = reinterpret_cast<sockaddr_in*>(It->ifa_addr)->sin_addr;
            break;
        }
    }
    freeifaddrs(List);
#endif
    return Result;
}

UBOOL SetSocketLinger(SOCKET Socket)
{
    INT Value = 1;
    return setsockopt(Socket, SOL_SOCKET, SO_LINGER, &Value, sizeof(Value)) == 0;
}

FResolveInfo::FResolveInfo(const TCHAR* InHostName)
{
    GLog->Logf(TEXT("Resolving %s..."), InHostName);
    memcpy(HostName, InHostName, appStrlen(InHostName) + 1);
    Error[0] = 0;
    // port: no thread, it would do nothing
    ThreadId = 1;
}

INT BindNextPort(SOCKET Socket, sockaddr_in& Addr, INT Tries, INT Step)
{
    for (INT i = 0; i < Tries; i++)
    {
        if (bind(Socket, reinterpret_cast<sockaddr*>(&Addr), sizeof(Addr)) == 0)
        {
            if (ntohs(Addr.sin_port))
                return ntohs(Addr.sin_port);
            sockaddr_in Bound;
            socklen_t Size = sizeof(Bound);
            getsockname(Socket, reinterpret_cast<sockaddr*>(&Bound), &Size);
            return ntohs(Bound.sin_port);
        }
        if (Addr.sin_port == 0)
            break;
        Addr.sin_port = htons(ntohs(Addr.sin_port) + Step);
    }
    return 0;
}

INT XNetCreateKey(BYTE* Id, BYTE* Key)
{
    memset(Id, 0, 8);
    memset(Key, 0, 16);
    return 0;
}

INT XNetRegisterKey(const BYTE* Id, const BYTE* Key) { return 0; }
INT XNetUnregisterKey(const BYTE* Id) { return 0; }
INT XNetQosListen(const BYTE* Id, const void* Data, DWORD DataSize, DWORD BitsPerSec, DWORD Flags) { return 0; }

// the stand-in xnaddr holds the machine's address in its first four bytes, as a real one does
INT XNetGetTitleXnAddr(BYTE* XnAddr)
{
    memset(XnAddr, 0, 36);
    in_addr Addr = GetTitleAddr();
    memcpy(XnAddr, &Addr, sizeof(Addr));
    return 2;
}

INT XNetXnAddrToInAddr(const BYTE* XnAddr, const BYTE* Id, in_addr* Addr)
{
    memcpy(Addr, XnAddr, sizeof(*Addr));
    return 0;
}
