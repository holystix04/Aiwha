# the script compiler. it loads packages through the engine and saves them with the engine's own saver.
add_executable(ucc Src/Ucc.cpp Src/ScriptLexer.cpp Src/ScriptDisasm.cpp Src/ScriptTypes.cpp Src/ScriptCompiler.cpp)
target_link_libraries(ucc PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,Core,Karma,Engine,Gameplay,CTGame,CTMarkers,IpDrv,XGame,XInterface,XInterfaceLive>")
