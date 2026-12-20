// port: the host's sockets. the calls keep their winsock names and meaning, and posix sockets stand in for them.
#pragma once

#include "Core.h"

#if defined(_WIN32)

#include "WindowsApi.h"

// the scripts and the engine keep a socket in an INT. windows hands out handles that fit in 32 bits.

// winsock takes its buffers as char pointers where posix takes any
inline int setsockopt(SOCKET Socket, int Level, int Name, const void* Value, int Size)
{
    return setsockopt(Socket, Level, Name, static_cast<const char*>(Value), Size);
}
inline int getsockopt(SOCKET Socket, int Level, int Name, void* Value, int* Size)
{
    return getsockopt(Socket, Level, Name, static_cast<char*>(Value), Size);
}
inline int recv(SOCKET Socket, void* Data, int Size, int Flags) { return recv(Socket, static_cast<char*>(Data), Size, Flags); }
inline int send(SOCKET Socket, const void* Data, int Size, int Flags)
{
    return send(Socket, static_cast<const char*>(Data), Size, Flags);
}
inline int recvfrom(SOCKET Socket, void* Data, int Size, int Flags, sockaddr* From, int* FromSize)
{
    return recvfrom(Socket, static_cast<char*>(Data), Size, Flags, From, FromSize);
}
inline int sendto(SOCKET Socket, const void* Data, int Size, int Flags, const sockaddr* To, int ToSize)
{
    return sendto(Socket, static_cast<const char*>(Data), Size, Flags, To, ToSize);
}

#else

#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

typedef INT SOCKET;
enum
{
    INVALID_SOCKET = -1,
    SOCKET_ERROR   = -1,
};

#define WSAEWOULDBLOCK   EWOULDBLOCK
#define WSAEINPROGRESS   EINPROGRESS
#define WSAENOTSOCK      ENOTSOCK
#define WSAENETDOWN      ENETDOWN
#define WSAECONNRESET    ECONNRESET
#define WSAENOTCONN      ENOTCONN
#define WSAESHUTDOWN     ESHUTDOWN
#define WSAETIMEDOUT     ETIMEDOUT
#define WSAECONNREFUSED  ECONNREFUSED
#define WSAEHOSTUNREACH  EHOSTUNREACH

// what a name lookup reports. no errno stands for these, so they keep their winsock numbers.
#define WSAHOST_NOT_FOUND 11001
#define WSATRY_AGAIN      11002
#define WSANO_RECOVERY    11003
#define WSANO_DATA        11004

#define SD_SEND SHUT_WR
#define SD_BOTH SHUT_RDWR

inline int WSAGetLastError() { return errno; }
inline int closesocket(SOCKET Socket) { return close(Socket); }

#endif

// how many bytes wait to be read; Count is left alone when the host cannot tell
inline void PendingBytes(SOCKET Socket, INT& Count)
{
#if defined(_WIN32)
    u_long Pending;
    if (ioctlsocket(Socket, FIONREAD, &Pending) == 0)
        Count = static_cast<INT>(Pending);
#else
    ioctl(Socket, FIONREAD, &Count);
#endif
}
