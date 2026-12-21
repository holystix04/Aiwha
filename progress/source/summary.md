# Our source against the Xbox functions its comments name

Written by `tools/source_check.py --summary`. Counts only: list a file's rows with
`tools/source_check.py --list --files <path>`. Run on 6165 addresses in comments, 6337 bodies read, 66 declarations with no definition found, 10 comments left above another; 412 rows, 217 settled rows used.

## By module

| Module | string | callee | constant | address | duplicate | total |
|---|---:|---:|---:|---:|---:|---:|
| src/Core | 84 | 45 | 30 | 5 | 3 | 167 |
| src/Engine | 68 | 78 | 69 | 18 | 9 | 242 |
| src/Port | 1 | 0 | 1 | 0 | 1 | 3 |

## By file

| File | string | callee | constant | address | duplicate | total |
|---|---:|---:|---:|---:|---:|---:|
| src/Core/Inc/UnCoreNet.h | 0 | 0 | 0 | 1 | 0 | 1 |
| src/Core/Src/Core.cpp | 7 | 1 | 7 | 1 | 0 | 16 |
| src/Core/Src/FConfigCacheIni.cpp | 1 | 5 | 0 | 0 | 0 | 6 |
| src/Core/Src/UnClass.cpp | 1 | 4 | 0 | 0 | 0 | 5 |
| src/Core/Src/UnCoreNet.cpp | 0 | 1 | 0 | 0 | 0 | 1 |
| src/Core/Src/UnFileCopy.cpp | 1 | 0 | 0 | 0 | 0 | 1 |
| src/Core/Src/UnLinker.cpp | 10 | 6 | 0 | 0 | 1 | 17 |
| src/Core/Src/UnMath.cpp | 0 | 0 | 5 | 0 | 0 | 5 |
| src/Core/Src/UnMem.cpp | 0 | 0 | 2 | 0 | 0 | 2 |
| src/Core/Src/UnMisc.cpp | 23 | 3 | 3 | 1 | 0 | 30 |
| src/Core/Src/UnName.cpp | 0 | 1 | 0 | 1 | 0 | 2 |
| src/Core/Src/UnObj.cpp | 18 | 8 | 0 | 1 | 1 | 28 |
| src/Core/Src/UnProp.cpp | 0 | 4 | 2 | 0 | 0 | 6 |
| src/Core/Src/UnSave.cpp | 1 | 0 | 0 | 0 | 0 | 1 |
| src/Core/Src/UnScript.cpp | 5 | 8 | 4 | 0 | 1 | 18 |
| src/Core/Src/UnString.cpp | 0 | 2 | 1 | 0 | 0 | 3 |
| src/Core/Src/UnSystem.cpp | 11 | 0 | 0 | 0 | 0 | 11 |
| src/Core/Src/UnZlib.cpp | 6 | 2 | 6 | 0 | 0 | 14 |
| src/Engine/Inc/CppText/AController.h | 0 | 0 | 0 | 1 | 0 | 1 |
| src/Engine/Inc/CppText/UConsole.h | 0 | 0 | 0 | 1 | 0 | 1 |
| src/Engine/Inc/CppText/UMeshInstance.h | 0 | 0 | 0 | 0 | 1 | 1 |
| src/Engine/Inc/CppText/UNetConnection.h | 0 | 0 | 0 | 1 | 0 | 1 |
| src/Engine/Inc/CppText/UPawnAudioTable.h | 0 | 0 | 0 | 1 | 0 | 1 |
| src/Engine/Inc/CppText/USkeletalMesh.h | 0 | 0 | 0 | 1 | 0 | 1 |
| src/Engine/Inc/CppText/USkeletalMeshInstance.h | 0 | 0 | 0 | 2 | 0 | 2 |
| src/Engine/Inc/UnRenderResource.h | 3 | 0 | 0 | 0 | 0 | 3 |
| src/Engine/Src/UnAudio.cpp | 8 | 2 | 3 | 0 | 0 | 13 |
| src/Engine/Src/UnCanvas.cpp | 0 | 0 | 1 | 0 | 0 | 1 |
| src/Engine/Src/UnEmitter.cpp | 1 | 1 | 0 | 0 | 0 | 2 |
| src/Engine/Src/UnGame.cpp | 1 | 0 | 0 | 0 | 0 | 1 |
| src/Engine/Src/UnHardwareShader.cpp | 0 | 1 | 0 | 0 | 0 | 1 |
| src/Engine/Src/UnIMuse.cpp | 8 | 2 | 0 | 1 | 2 | 13 |
| src/Engine/Src/UnKarma.cpp | 6 | 9 | 17 | 9 | 1 | 42 |
| src/Engine/Src/UnModel.cpp | 0 | 5 | 0 | 0 | 0 | 5 |
| src/Engine/Src/UnNullDrv.cpp | 1 | 1 | 0 | 0 | 0 | 2 |
| src/Engine/Src/UnOctree.cpp | 1 | 0 | 1 | 0 | 0 | 2 |
| src/Engine/Src/UnParticleRender.cpp | 0 | 4 | 0 | 0 | 0 | 4 |
| src/Engine/Src/UnRender.cpp | 16 | 15 | 33 | 0 | 2 | 66 |
| src/Engine/Src/UnRenderLevel.cpp | 11 | 15 | 6 | 1 | 2 | 35 |
| src/Engine/Src/UnRenderUtil.cpp | 0 | 0 | 2 | 0 | 0 | 2 |
| src/Engine/Src/UnRoQ.cpp | 2 | 0 | 0 | 0 | 0 | 2 |
| src/Engine/Src/UnShadowBitmap.cpp | 0 | 2 | 0 | 0 | 0 | 2 |
| src/Engine/Src/UnSkeletalMesh.cpp | 3 | 3 | 1 | 0 | 0 | 7 |
| src/Engine/Src/UnStaticMesh.cpp | 2 | 7 | 2 | 0 | 0 | 11 |
| src/Engine/Src/UnTerrain.cpp | 0 | 5 | 0 | 0 | 0 | 5 |
| src/Engine/Src/UnTex.cpp | 5 | 5 | 3 | 0 | 1 | 14 |
| src/Engine/Src/UnVertMesh.cpp | 0 | 1 | 0 | 0 | 0 | 1 |
| src/Port/Common/UnPortRenderDevice.cpp | 1 | 0 | 1 | 0 | 1 | 3 |
