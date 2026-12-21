# Our source against the Xbox functions its comments name

Written by `tools/source_check.py --summary`. Counts only: list a file's rows with
`tools/source_check.py --list --files <path>`. Run on 6169 addresses in comments, 6341 bodies read, 66 declarations with no definition found, 2 comments left above another; 55 rows, 469 settled rows used.

## By module

| Module | string | callee | constant | address | duplicate | total |
|---|---:|---:|---:|---:|---:|---:|
| src/Engine | 8 | 14 | 18 | 13 | 2 | 55 |

## By file

| File | string | callee | constant | address | duplicate | total |
|---|---:|---:|---:|---:|---:|---:|
| src/Engine/Inc/CppText/AController.h | 0 | 0 | 0 | 1 | 0 | 1 |
| src/Engine/Inc/CppText/UConsole.h | 0 | 0 | 0 | 1 | 0 | 1 |
| src/Engine/Inc/CppText/UMeshInstance.h | 0 | 0 | 0 | 0 | 1 | 1 |
| src/Engine/Inc/CppText/UNetConnection.h | 0 | 0 | 0 | 1 | 0 | 1 |
| src/Engine/Inc/CppText/UPawnAudioTable.h | 0 | 0 | 0 | 1 | 0 | 1 |
| src/Engine/Src/UnGame.cpp | 1 | 0 | 0 | 0 | 0 | 1 |
| src/Engine/Src/UnKarma.cpp | 6 | 9 | 17 | 9 | 1 | 42 |
| src/Engine/Src/UnModel.cpp | 0 | 5 | 0 | 0 | 0 | 5 |
| src/Engine/Src/UnOctree.cpp | 1 | 0 | 1 | 0 | 0 | 2 |
