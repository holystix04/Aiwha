#include <cstring>

#include "IpDrvClasses.h"

enum EHTTPState
{
    HTTP_Initialized = 0,
    HTTP_Resolving   = 1,
    HTTP_Resolved    = 2,
    HTTP_Connecting  = 3,
    HTTP_ReceivingHeader = 4,
    HTTP_ReceivingData = 5,
    HTTP_Closing     = 6,
};

UHTTPDownload::UHTTPDownload()
    : DownloadURL(static_cast<const TCHAR*>(nullptr))
{
    ServerSocket = INVALID_SOCKET;
    ResolveInfo = nullptr;
    HTTPState = HTTP_Initialized;
}

// 0x00229f89
void UHTTPDownload::StaticConstructor()
{
    UClass* Class = GetClass();
    UObject* Self = this;
    BYTE* Base = reinterpret_cast<BYTE*>(Self);
    new(Class, TEXT("ProxyServerHost"), RF_Public) UStrProperty(static_cast<INT>(reinterpret_cast<BYTE*>(&ProxyServerHost) - Base), TEXT("Settings"), CPF_Config);
    new(Class, TEXT("ProxyServerPort"), RF_Public) UIntProperty(static_cast<INT>(reinterpret_cast<BYTE*>(&ProxyServerPort) - Base), TEXT("Settings"), CPF_Config);
    new(Class, TEXT("RedirectToURL"), RF_Public) UStrProperty(static_cast<INT>(reinterpret_cast<BYTE*>(&DownloadParams) - Base), TEXT("Settings"), CPF_Config);
    new(Class, TEXT("UseCompression"), RF_Public) UBoolProperty(static_cast<INT>(reinterpret_cast<BYTE*>(&UseCompression) - Base), TEXT("Settings"), CPF_Config);
}

void UHTTPDownload::Destroy()
{
    if (ServerSocket != INVALID_SOCKET)
    {
        closesocket(ServerSocket);
        ServerSocket = INVALID_SOCKET;
    }
    Super::Destroy();
}

void UHTTPDownload::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    Ar << ReceivedData;
    Ar << Headers;
    Ar << DownloadURL;
}

UBOOL UHTTPDownload::TrySkipFile()
{
    if (Super::TrySkipFile())
    {
        HTTPState = HTTP_Closing;
        Connection->Logf(TEXT("SKIP GUID=%s"), Info->Guid.String());
        return 1;
    }
    return 0;
}

// 0x0022a290. every character outside A-Z, a-z and 0-9 becomes %xx.
static FString URLEncode(const TCHAR* Text)
{
    FString Out;
    for (const TCHAR* Ch = Text; *Ch; Ch++)
    {
        TCHAR C = *Ch;
        if ((C < 'a' || C > 'z') && (C < 'A' || C > 'Z') && (C < '0' || C > '9'))
            Out += FString::Printf(TEXT("%%%02x"), static_cast<INT>(C));
        else
            Out += FString::Printf(TEXT("%c"), static_cast<INT>(C));
    }
    return Out;
}

void UHTTPDownload::ReceiveFile(UNetConnection* InConnection, INT InPackageIndex, const TCHAR* Params, UBOOL InCompression)
{
    Super::ReceiveFile(InConnection, InPackageIndex, nullptr, 0);
    if (!*Params)
        return;
    Compression = InCompression;
    const FString& PackageURL = InConnection->PackageMap->List[InPackageIndex].URL;
    FURL Base(nullptr, TEXT(""), TRAVEL_Absolute);
    Base.Port = 80;
    FString Text = FString(Params) + PackageURL;
    if (Compression)
        Text += TEXT(".uz2");
    DownloadURL = FURL(&Base, *Text, TRAVEL_Relative);
    const TCHAR* HostName = *(*ProxyServerHost ? ProxyServerHost : DownloadURL.Host);
    DWORD Addr = inet_addr(HostName);
    if (Addr == INADDR_NONE)
    {
        ResolveInfo = new FResolveInfo(HostName);
        HTTPState = HTTP_Resolving;
    }
    else
    {
        ServerAddr.sin_addr.s_addr = Addr;
        in_addr A;
        A.s_addr = Addr;
        GLog->Logf(TEXT("Decoded IP %s (%s)"), HostName, *IpString(A));
        HTTPState = HTTP_Resolved;
    }
    ReceiveData(nullptr, 0);
}

UBOOL UHTTPDownload::FetchData()
{
    BYTE Buffer[1024];
    INT Count = recv(ServerSocket, Buffer, sizeof(Buffer), 0);
    if (Count != 0)
    {
        if (Count != -1)
        {
            INT Old = ReceivedData.Num();
            ReceivedData.Add(Count);
            memcpy(&ReceivedData[Old], Buffer, Count);
            return 1;
        }
        if (WSAGetLastError() == WSAEWOULDBLOCK)
            return 0;
        GLog->Logf(NAME_DevNet, TEXT("HTTPDownload: recv() failed"));
        DownloadError(LocalizeError(TEXT("ConnectionFailed"), TEXT("Engine")));
    }
    HTTPState = HTTP_Closing;
    return 0;
}

void UHTTPDownload::Tick()
{
    const TCHAR* Failure = nullptr;
    switch (HTTPState)
    {
    case HTTP_Resolving:
        if (!ResolveInfo->Resolved())
            return;
        if (!ResolveInfo->GetError())
        {
            GLog->Logf(TEXT("Resolved %s (%s)"), ResolveInfo->HostName, *IpString(ResolveInfo->Addr));
            ServerAddr.sin_addr = ResolveInfo->Addr;
            delete ResolveInfo;
            HTTPState = HTTP_Resolved;
        }
        else
        {
            const TCHAR* Host = **ProxyServerHost ? *ProxyServerHost : *DownloadURL.Host;
            DownloadError(*FString::Printf(LocalizeError(TEXT("InvalidUrl"), TEXT("Engine")), Host));
            HTTPState = HTTP_Closing;
            delete ResolveInfo;
        }
        ResolveInfo = nullptr;
        return;
    case HTTP_Resolved:
    {
        ServerAddr.sin_family = AF_INET;
        ServerAddr.sin_port = htons(static_cast<_WORD>(**ProxyServerHost ? ProxyServerPort : DownloadURL.Port));
        ServerSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        SetSocketReuseAddr(ServerSocket);
        if (ServerSocket == INVALID_SOCKET)
            break;
        SetSocketLinger(ServerSocket);
        LocalAddr.sin_family = AF_INET;
        // system link binds any address
        if (UNetDriver::GetNetworkState() == 2)
            LocalAddr.sin_addr.s_addr = 0;
        else
            LocalAddr.sin_addr = GetLocalHostAddr(*GLog);
        if (BindNextPort(ServerSocket, LocalAddr, 20, 1) == 0)
        {
            Failure = TEXT("HTTPDownload: bind() failed");
            break;
        }
        SetNonBlocking(ServerSocket);
        if (connect(ServerSocket, reinterpret_cast<sockaddr*>(&ServerAddr), sizeof(ServerAddr)) != -1 || WSAGetLastError() == WSAEINPROGRESS || WSAGetLastError() == WSAEWOULDBLOCK)
        {
            ConnectStartTime = appSeconds();
            HTTPState = HTTP_Connecting;
            return;
        }
        Failure = TEXT("HTTPDownload: connect() failed");
        break;
    }
    case HTTP_Connecting:
    {
        fd_set Writable;
        FD_ZERO(&Writable);
        FD_SET(ServerSocket, &Writable);
        timeval Zero = {0, 0};
        INT Ready = select(ServerSocket + 1, nullptr, &Writable, nullptr, &Zero);
        if (Ready == -1)
        {
            Failure = TEXT("HTTPDownload: select() failed");
            break;
        }
        if (Ready == 0)
        {
            if (!(appSeconds() - ConnectStartTime > 30.0))
                return;
            Failure = TEXT("HTTPDownload: connection timed out");
            break;
        }
        const TCHAR* Host = **ProxyServerHost ? *ProxyServerHost : *DownloadURL.Host;
        FString Path = **ProxyServerHost ? URLEncode(*DownloadURL.String()) : FString(TEXT("/")) + URLEncode(*DownloadURL.Map);
        FString Request = FString::Printf(TEXT("GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: Unreal\r\nConnection: close\r\n\r\n"), *Path, Host);
        send(ServerSocket, *Request, Request.Len(), 0);
        HTTPState = HTTP_ReceivingHeader;
        return;
    }
    case HTTP_ReceivingHeader:
    {
        FetchData();
        for (INT i = 0; i < ReceivedData.Num(); i++)
        {
            TCHAR Ch = ReceivedData[i];
            if (Ch != '\r' && Ch != '\n')
                continue;
            ReceivedData[i] = 0;
            UBOOL bBlank = (i == 0);
            Headers.AddItem(FString(reinterpret_cast<const TCHAR*>(ReceivedData.GetData())));
            INT End = i;
            if (i < ReceivedData.Num() - 1 && (ReceivedData[i + 1] == '\r' || ReceivedData[i + 1] == '\n'))
                End = i + 1;
            ReceivedData.Remove(0, End + 1);
            if (bBlank)
            {
                if (Headers[0].Mid(Headers[0].InStr(TEXT(" ")), 5) != TEXT(" 200 "))
                {
                    DownloadError(*FString::Printf(LocalizeError(TEXT("InvalidUrl"), TEXT("Engine")), *DownloadURL.String()));
                    HTTPState = HTTP_Closing;
                    return;
                }
                for (INT j = 0; j < Headers.Num(); j++)
                {
                    if (Headers[j].Caps().Left(16) == TEXT("CONTENT-LENGTH: "))
                    {
                        Info->Unknown20 = appAtoi(*Headers[j].Mid(16));
                        if (Info->Unknown20 < 1)
                            Info->Unknown20 = Info->FileSize;
                        if (!Compression && Info->Unknown20 != Info->FileSize)
                        {
                            DownloadError(LocalizeError(TEXT("NetSize"), TEXT("Engine")));
                            HTTPState = HTTP_Closing;
                            return;
                        }
                    }
                }
                HTTPState = HTTP_ReceivingData;
                return;
            }
            FetchData();
            i = -1;
        }
        return;
    }
    case HTTP_ReceivingData:
        while (ReceivedData.Num() || FetchData())
        {
            INT Count = ReceivedData.Num();
            if (Count > 0)
            {
                if (Info->FileSize < Transfered + Count)
                    Count = Info->FileSize - Transfered;
                if (Count < 1)
                    HTTPState = HTTP_Closing;
                else
                    ReceiveData(ReceivedData.GetData(), Count);
                ReceivedData.Empty();
            }
        }
        return;
    case HTTP_Closing:
        DownloadDone();
        return;
    default:
        return;
    }
    if (Failure)
        GLog->Logf(NAME_DevNet, TEXT("%s"), Failure);
    DownloadError(LocalizeError(TEXT("ConnectionFailed"), TEXT("Engine")));
    HTTPState = HTTP_Closing;
}
