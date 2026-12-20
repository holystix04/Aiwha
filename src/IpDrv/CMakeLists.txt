add_library(IpDrv STATIC
    Src/IpDrvClasses.cpp
    Src/IpDrvNativeStubs.cpp
    Src/InternetLink.cpp
    Src/UnInternetLink.cpp
    Src/UnMasterServer.cpp
    Src/TcpNetDriver.cpp
    Src/UnSocket.cpp
    Src/GameSpyMgr.cpp
    Src/GameSpyQuery.cpp
    Src/HTTPDownload.cpp
    Src/UnCommandlets.cpp
)
target_include_directories(IpDrv PUBLIC Inc)
target_link_libraries(IpDrv PUBLIC Engine)
if(WIN32)
    target_link_libraries(IpDrv PUBLIC ws2_32)
endif()
