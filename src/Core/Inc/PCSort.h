#pragma once

#include <cstddef>

// sorts like the C library's qsort, and leaves items that compare equal in the order the PC game's C library leaves
// them. use it where the PC game calls qsort and equal items can reach it: the systems' own sorts order them each in
// their own way. where the PC game uses the engine's sort, that is Sort in UnTemplate.h.
void PCQsort(void* Items, size_t Count, size_t Width, int (*Compare)(const void* A, const void* B));
