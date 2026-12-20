add_executable(aiwha Src/Launch.cpp Src/XboxLinearMaps.cpp Src/XboxCopyFile.cpp Src/XboxMain.cpp)
# whole archives, so every module's classes register even when nothing references them directly
target_link_libraries(aiwha PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,Core,Karma,Engine,Gameplay,CTGame,CTMarkers,IpDrv,XGame,XInterface,XInterfaceLive,PortDrv>")
