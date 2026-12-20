// compiles unrealscript into the engine's own class, function and property objects
#pragma once

#include <string>
#include <vector>

#include "Core.h"

struct FScriptSource
{
    std::string Path;
    std::string Text;
};

struct FVerifyResult
{
    int Total = 0;
    int Matched = 0;
    // one block per function that differs: both disassemblies
    std::string Report;
};

class FScriptCompiler
{
public:
    // builds the classes in Files into Package. a file starting "class X extends Y" declares a new class; one starting
    // "extend class X" adds members, functions and defaults to a class the package already has.
    bool CompilePackage(UPackage* Package, const std::vector<FScriptSource>& Files);

    // recompiles the code in Source (as the decompiler writes it) against the loaded Class, without changing it,
    // and compares each function's bytecode with what the package holds
    bool VerifyClass(UClass* Class, const FScriptSource& Source, FVerifyResult& Result);

    std::string Error;
};
