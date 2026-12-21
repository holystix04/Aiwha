# Our source against the Xbox functions its comments name

Written by `tools/source_check.py --summary`. Counts only: list a file's rows with
`tools/source_check.py --list --files <path>`. Run on 6169 addresses in comments, 6341 bodies read, 66 declarations with no definition found, 2 comments left above another; 48 rows, 482 settled rows used.

## By module

| Module | string | callee | constant | address | duplicate | total |
|---|---:|---:|---:|---:|---:|---:|
| src/Engine | 7 | 9 | 17 | 13 | 2 | 48 |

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
