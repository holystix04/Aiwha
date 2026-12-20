add_executable(aiwha Src/Launch.cpp)
if(WIN32)
    # a windows program, as the pc's exe was, so starting it opens no console; main() stays its entry point
    target_sources(aiwha PRIVATE Src/WinHost.cpp)
    target_link_libraries(aiwha PRIVATE dbghelp)
    if(MSVC)
        target_sources(aiwha PRIVATE aiwha.manifest)
        set_target_properties(aiwha PROPERTIES WIN32_EXECUTABLE ON)
        target_link_options(aiwha PRIVATE /ENTRY:mainCRTStartup)
    endif()
endif()
# whole archives, so every module's classes register even when nothing references them directly
target_link_libraries(aiwha PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,Core,Karma,Engine,Gameplay,CTGame,CTMarkers,IpDrv,XGame,XInterface,XInterfaceLive,PortDrv>")
# the dlls it links go beside it, such as a fetched openal soft
if(WIN32)
    add_custom_command(TARGET aiwha POST_BUILD
        COMMAND "$<$<BOOL:$<TARGET_RUNTIME_DLLS:aiwha>>:${CMAKE_COMMAND};-E;copy_if_different;$<TARGET_RUNTIME_DLLS:aiwha>;$<TARGET_FILE_DIR:aiwha>>"
        COMMAND_EXPAND_LISTS)
endif()

# the version is the project's, in the top CMakeLists.txt. the commit it was built from, as it was when cmake ran,
# goes with it into aiwha --version, the log and the release folder's VERSION.
find_package(Git QUIET)
set(AIWHA_COMMIT "")
if(Git_FOUND)
    execute_process(COMMAND ${GIT_EXECUTABLE} describe --always --dirty --abbrev=10 --exclude=*
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR} OUTPUT_VARIABLE AIWHA_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
endif()
if(AIWHA_COMMIT)
    set(AIWHA_FULL_VERSION "${PROJECT_VERSION} (${AIWHA_COMMIT})")
else()
    set(AIWHA_FULL_VERSION "${PROJECT_VERSION}")
endif()
target_compile_definitions(aiwha PRIVATE "AIWHA_VERSION=\"${AIWHA_FULL_VERSION}\"")

# the release folder. `cmake --install build --prefix DIR --component aiwha` makes DIR with the installer in it and,
# in DIR/game, what the installer puts beside the game; `cpack` makes the archive of it. the component keeps out what
# the libraries built with AIWHA_FETCH_DEPS would install. with AIWHA_RELEASE it is the release players download.
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/VERSION "${AIWHA_FULL_VERSION}\n")

install(TARGETS aiwha RUNTIME DESTINATION game COMPONENT aiwha)
if(WIN32)
    install(FILES $<TARGET_RUNTIME_DLLS:aiwha> DESTINATION game COMPONENT aiwha)
else()
    # steam starts the port through this
    install(PROGRAMS ${PROJECT_SOURCE_DIR}/tools/aiwha.sh DESTINATION game COMPONENT aiwha)
endif()
install(PROGRAMS ${PROJECT_SOURCE_DIR}/tools/install.py DESTINATION . COMPONENT aiwha)
install(FILES
    ${PROJECT_SOURCE_DIR}/tools/make_port_ini.py
    ${PROJECT_SOURCE_DIR}/src/Port/Aiwha.ini
    ${PROJECT_SOURCE_DIR}/config/data.sha256
    ${PROJECT_SOURCE_DIR}/LICENSE
    ${CMAKE_CURRENT_BINARY_DIR}/VERSION
    DESTINATION . COMPONENT aiwha)
# the fetched libraries' licences, and what a release brings besides
include(Release.cmake)

if(WIN32)
    set(CPACK_GENERATOR ZIP)
    set(AIWHA_SYSTEM windows)
else()
    set(CPACK_GENERATOR TGZ)
    string(TOLOWER ${CMAKE_SYSTEM_NAME} AIWHA_SYSTEM)
endif()
set(CPACK_PACKAGE_NAME aiwha)
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_FILE_NAME aiwha-${PROJECT_VERSION}-${AIWHA_SYSTEM}-x86_64)
set(CPACK_ARCHIVE_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL aiwha)
set(CPACK_COMPONENTS_GROUPING ALL_COMPONENTS_IN_ONE)
set(CPACK_COMPONENT_INCLUDE_TOPLEVEL_DIRECTORY ON)
set(CPACK_STRIP_FILES ON)
include(CPack)
