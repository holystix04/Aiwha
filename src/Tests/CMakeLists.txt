add_executable(coretests CoreTests.cpp)
# whole archives as the game links them, so the classes the packages bind to are there
target_link_libraries(coretests PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,Core,Karma,Engine,Gameplay,CTGame,CTMarkers,IpDrv,XGame,XInterface,XInterfaceLive>")

# once without the game, as ci runs it, and once on each release's files when tools/setup_env.py has put them here
add_test(NAME coretests COMMAND coretests)
set_tests_properties(coretests PROPERTIES ENVIRONMENT "AIWHA_GAME_DIR=${CMAKE_CURRENT_BINARY_DIR}/nogame")
if(DEFINED ENV{AIWHA_CACHE})
    set(AIWHA_CACHE $ENV{AIWHA_CACHE})
else()
    set(AIWHA_CACHE $ENV{HOME}/.cache/aiwha)
endif()
foreach(GAME steam/GameData xbox)
    if(EXISTS ${AIWHA_CACHE}/${GAME})
        string(REGEX REPLACE "/.*" "" NAME ${GAME})
        add_test(NAME coretests-${NAME} COMMAND coretests)
        set_tests_properties(coretests-${NAME} PROPERTIES ENVIRONMENT "AIWHA_GAME_DIR=${AIWHA_CACHE}/${GAME}")
    endif()
endforeach()
