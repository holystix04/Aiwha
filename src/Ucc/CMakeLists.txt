# the script compiler. it loads packages through the engine and saves them with the engine's own saver.
add_executable(ucc Src/Ucc.cpp Src/ScriptLexer.cpp Src/ScriptDisasm.cpp Src/ScriptTypes.cpp Src/ScriptCompiler.cpp)
target_link_libraries(ucc PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,Core,Karma,Engine,Gameplay,CTGame,CTMarkers,IpDrv,XGame,XInterface,XInterfaceLive>")

# the port's scripts become packages in game/PortSystem, which the game searches before game/System. only when the
# game's files are there, since the compiler builds on the game's own packages.
set(GAME_SYSTEM_DIR ${CMAKE_SOURCE_DIR}/game/System)
if(EXISTS ${GAME_SYSTEM_DIR}/Core.u)
    file(GLOB_RECURSE PORT_SCRIPTS CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/src/Port/Script/*.uc)
    set(PORT_PACKAGES ${CMAKE_SOURCE_DIR}/game/PortSystem/XInterfaceCTMenus.u)
    add_custom_command(
        OUTPUT ${PORT_PACKAGES}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_SOURCE_DIR}/game/PortSystem
        COMMAND ucc BASEDIR=${GAME_SYSTEM_DIR}/ make ${CMAKE_SOURCE_DIR}/src/Port/Script ${CMAKE_SOURCE_DIR}/game/PortSystem
        DEPENDS ucc ${PORT_SCRIPTS}
        COMMENT "Compiling the port's scripts")
    add_custom_target(PortScripts ALL DEPENDS ${PORT_PACKAGES})
endif()
