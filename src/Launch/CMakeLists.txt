add_executable(aiwha Src/Launch.cpp Src/XboxLinearMaps.cpp Src/XboxCopyFile.cpp Src/XboxMain.cpp)
# whole archives, so every module's classes register even when nothing references them directly
target_link_libraries(aiwha PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,Core,Karma,Engine,Gameplay,CTGame,CTMarkers,IpDrv,XGame,XInterface,XInterfaceLive,PortDrv>")
# the dlls it links go beside it, such as a fetched openal soft
if(WIN32)
    add_custom_command(TARGET aiwha POST_BUILD
        COMMAND "$<$<BOOL:$<TARGET_RUNTIME_DLLS:aiwha>>:${CMAKE_COMMAND};-E;copy_if_different;$<TARGET_RUNTIME_DLLS:aiwha>;$<TARGET_FILE_DIR:aiwha>>"
        COMMAND_EXPAND_LISTS)
endif()
