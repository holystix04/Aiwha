#pragma once

#include <string>

#include "Core.h"

// one statement per line, each expression tagged with its offset
std::string DisassembleScript(const BYTE* Code, INT Size);
