#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include "IpDrvClasses.h"

#if defined(_WIN32)
// the crt has posix names too, with other values
#define SOCKET_CODE(Name) WSA##Name
#else
#include <ifaddrs.h>
#include <net/if.h>
#define SOCKET_CODE(Name) Name
#endif

namespace
{
    // port: gethostbyname through getaddrinfo, which needs no lock (the pc holds gethostbyname_mutex around its
    // calls). Addr gets the name's first ipv4 address. 0, or the lookup's winsock error.
    INT LookupHost(const char* Name, in_addr& Addr)
    {
        addrinfo Hints = {}, *List = nullptr;
        Hints.ai_family = AF_INET;
        const INT Code = getaddrinfo(Name, nullptr, &Hints, &List);
        if (Code == 0 && List)
        {
            Addr = reinterpret_cast<sockaddr_in*>(List->ai_addr)->sin_addr;
            freeaddrinfo(List);
            return 0;
        }
        if (List)
            freeaddrinfo(List);
#if defined(_WIN32)
        // winsock's getaddrinfo answers with the winsock error
        return Code ? Code : WSANO_DATA;
#else
        switch (Code)
        {
        case 0:          return WSANO_DATA;
        case EAI_NONAME: return WSAHOST_NOT_FOUND;
        case EAI_AGAIN:  return WSATRY_AGAIN;
#if defined(EAI_NODATA)
        case EAI_NODATA: return WSANO_DATA;
#endif
        default:         return WSANO_RECOVERY;
        }
#endif
    }

#if !defined(_WIN32)
    // port: the first address of an interface that is up and not the loopback one. 0 when there is none.
    in_addr FirstInterfaceAddr()
    {
        in_addr Result;
        Result.s_addr = 0;
        ifaddrs* List = nullptr;
        if (getifaddrs(&List) != 0)
            return Result;
        for (ifaddrs* It = List; It; It = It->ifa_next)
        {
            if (It->ifa_addr && It->ifa_addr->sa_family == AF_INET && (It->ifa_flags & IFF_UP) && !(It->ifa_flags & IFF_LOOPBACK))
            {
                Result = reinterpret_cast<sockaddr_in*>(It->ifa_addr)->sin_addr;
                break;
            }
        }
        freeifaddrs(List);
        return Result;
    }
#endif
}

// the pc's 0x10714900
UBOOL InitSockets(FString& Error)
{
    // 0x1072b3a8 and 0x1072af30
    static UBOOL Tried = 0;
    static UBOOL Initialized = 0;
    if (!Tried)
    {
        Tried = 1;
#if defined(_WIN32)
        // port: winsock 2.2 for getaddrinfo; the pc asks for 1.1
        WSADATA Data;
        const INT Code = WSAStartup(MAKEWORD(2, 2), &Data);
        if (Code != 0)
        {
            Error = FString::Printf(TEXT("WSAStartup failed (%s)"), SocketError(Code));
            return Initialized;
        }
        Initialized = 1;
        UNetDriver::SetNetworkState(1);
        GLog->Logf(NAME_Init, TEXT("WinSock: version %i.%i (%i.%i), MaxSocks=%i, MaxUdp=%i"), Data.wVersion >> 8, Data.wVersion & 0xff,
                   Data.wHighVersion >> 8, Data.wHighVersion & 0xff, Data.iMaxSockets, Data.iMaxUdpDg);
#else
        // port: posix sockets need no startup and have no version to log
        Initialized = 1;
        UNetDriver::SetNetworkState(1);
        GLog->Logf(NAME_Init, TEXT("%s: the host's sockets"), SOCKET_API);
#endif
    }
    return Initialized;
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
#if defined(_WIN32)
    case WSASYSNOTREADY:     return TEXT("WSASYSNOTREADY");
    case WSAVERNOTSUPPORTED: return TEXT("WSAVERNOTSUPPORTED");
    case WSANOTINITIALISED:  return TEXT("WSANOTINITIALISED");
    case WSAEDISCON:         return TEXT("WSAEDISCON");
#endif
    case WSAHOST_NOT_FOUND:  return TEXT("WSAHOST_NOT_FOUND");
    case WSATRY_AGAIN:       return TEXT("WSATRY_AGAIN");
    case WSANO_RECOVERY:     return TEXT("WSANO_RECOVERY");
    case WSANO_DATA:         return TEXT("WSANO_DATA");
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

// the pc's 0x10701690
UBOOL GetLocalHostAddr(FOutputDevice& Out, in_addr& HostAddr)
{
    UBOOL CanBindAll = 0;
    IpSetInt(HostAddr, 0);
    char HostName[256] = "";
    if (gethostname(HostName, sizeof(HostName)))
        Out.Logf(TEXT("%s: gethostname failed (%s)"), SOCKET_API, SocketError());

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
        return CanBindAll;
    }

    // the pc also reports a name that resolves to something other than an ipv4 address; we only ask for those
    const INT Code = LookupHost(HostName, HostAddr);
    if (Code)
    {
        Out.Logf(TEXT("gethostbyname failed (%s)"), SocketError(Code));
        return CanBindAll;
    }
#if !defined(_WIN32)
    // port: a linux machine's name usually resolves to a loopback address; the others it has are on its interfaces
    if ((ntohl(HostAddr.s_addr) >> 24) == 127)
    {
        const in_addr Found = FirstInterfaceAddr();
        if (Found.s_addr)
            HostAddr = Found;
    }
#endif
    if (!ParseParam(appCmdLine(), TEXT("PRIMARYNET")))
        CanBindAll = 1;
    // 0x1072a478
    static UBOOL First = 0;
    if (!First)
    {
        First = 1;
        GLog->Logf(NAME_Init, TEXT("%s: I am %s (%s)"), SOCKET_API, HostName, *IpString(HostAddr));
    }
    return CanBindAll;
}

// the pc's 0x10701990
in_addr GetLocalBindAddr(FOutputDevice& Out)
{
    in_addr BindAddr;
    if (GetLocalHostAddr(Out, BindAddr))
        IpSetInt(BindAddr, 0);
    return BindAddr;
}

UBOOL SetSocketLinger(SOCKET Socket)
{
    // pc (ipdrv 0x107146d0): the word 1, which is lingering on for no time at all: closing drops what is unsent
    linger Value;
    Value.l_onoff = 1;
    Value.l_linger = 0;
    return setsockopt(Socket, SOL_SOCKET, SO_LINGER, &Value, sizeof(Value)) == 0;
}

// what the lookup thread and its FResolveInfo share
struct FResolveLookup
{
    std::string       HostName;
    in_addr           Addr;
    char              Error[256];
    std::atomic<bool> Done{false};
};

// the pc's 0x10714820: up to three tries a second apart, unless the name is known not to exist
static void ResolveThread(std::shared_ptr<FResolveLookup> Lookup)
{
    Lookup->Addr.s_addr = 0;
    Lookup->Error[0] = 0;
    INT Code = 0;
    for (INT Tries = 0; Tries < 3; Tries++)
    {
        Code = LookupHost(Lookup->HostName.c_str(), Lookup->Addr);
        if (Code == 0 || Code == WSAHOST_NOT_FOUND || Code == WSANO_DATA)
            break;
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    if (Code)
        snprintf(Lookup->Error, sizeof(Lookup->Error), "Can't find host %s (%s)", Lookup->HostName.c_str(), SocketError(Code));
    Lookup->Done = true;
}

FResolveInfo::FResolveInfo(const TCHAR* InHostName)
{
    GLog->Logf(TEXT("Resolving %s..."), InHostName);
    appStrncpy(HostName, InHostName, ARRAY_COUNT(HostName));
    IpSetInt(Addr, 0);
    Error[0] = 0;
    ThreadId = 1;
    // port: a detached host thread where the pc calls CreateThread
    Lookup = std::make_shared<FResolveLookup>();
    Lookup->HostName = HostName;
    std::thread(ResolveThread, Lookup).detach();
}

UBOOL FResolveInfo::Resolved()
{
    if (ThreadId && Lookup->Done)
    {
        Addr = Lookup->Addr;
        appStrncpy(Error, Lookup->Error, ARRAY_COUNT(Error));
        ThreadId = 0;
    }
    return ThreadId == 0;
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
