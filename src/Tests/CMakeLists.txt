# the client's save containers and video settings are built in here as well, since the port's driver library needs a
# window system
add_executable(coretests CoreTests.cpp ${CMAKE_SOURCE_DIR}/src/Port/Common/PortSave.cpp ${CMAKE_SOURCE_DIR}/src/Port/Common/PortVideo.cpp)
target_include_directories(coretests PRIVATE ${CMAKE_SOURCE_DIR}/src/Port/Inc)
if(MSVC)
    # file names are utf-8 for the game, so they are for its tests
    target_sources(coretests PRIVATE ${CMAKE_SOURCE_DIR}/src/Launch/aiwha.manifest)
endif()
# whole archives as the game links them, so the classes the packages bind to are there
target_link_libraries(coretests PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,Core,Karma,Engine,Gameplay,CTGame,CTMarkers,IpDrv,XGame,XInterface,XInterfaceLive>")

# once without the game, as ci runs it, and once on the game's files when tools/setup_env.py has put them here
add_test(NAME coretests COMMAND coretests)
set_tests_properties(coretests PROPERTIES ENVIRONMENT "AIWHA_GAME_DIR=${CMAKE_CURRENT_BINARY_DIR}/nogame")
if(DEFINED ENV{AIWHA_CACHE})
    set(AIWHA_CACHE $ENV{AIWHA_CACHE})
else()
    set(AIWHA_CACHE $ENV{HOME}/.cache/aiwha)
endif()
if(EXISTS ${AIWHA_CACHE}/steam/GameData)
    add_test(NAME coretests-steam COMMAND coretests)
    set_tests_properties(coretests-steam PROPERTIES ENVIRONMENT "AIWHA_GAME_DIR=${AIWHA_CACHE}/steam/GameData")
endif()

# the installer, on made-up installations: it needs no game files
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME install-script COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/tools/test_install.py)
endif()

# the lan query packets of the port's GameSpy replacement, built alone: no engine, no game files, no network
add_executable(gamespytests GameSpyTests.cpp ${CMAKE_SOURCE_DIR}/src/IpDrv/Src/GameSpyQuery.cpp)
target_include_directories(gamespytests PRIVATE ${CMAKE_SOURCE_DIR}/src/IpDrv/Inc)
add_test(NAME gamespytests COMMAND gamespytests)
