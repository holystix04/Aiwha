# Our source against the Xbox functions its comments name

Written by `tools/source_check.py --summary`. Counts only: list a file's rows with
`tools/source_check.py --list --files <path>`. Run on 6159 addresses in comments, 6330 bodies read, 66 declarations with no definition found, 18 comments left above another; 679 rows, 42 settled rows used.

## By module

| Module | string | callee | constant | address | duplicate | total |
|---|---:|---:|---:|---:|---:|---:|
| src/CTGame | 11 | 10 | 5 | 2 | 6 | 34 |
| src/CTMarkers | 4 | 1 | 0 | 0 | 2 | 7 |
| src/Core | 83 | 45 | 30 | 5 | 3 | 166 |
| src/Engine | 87 | 100 | 78 | 21 | 11 | 297 |
| src/Karma | 77 | 43 | 37 | 3 | 0 | 160 |
| src/Port | 1 | 0 | 1 | 0 | 1 | 3 |
| src/XGame | 1 | 5 | 0 | 0 | 1 | 7 |
| src/XInterface | 1 | 1 | 0 | 3 | 0 | 5 |

## By file

| File | string | callee | constant | address | duplicate | total |
|---|---:|---:|---:|---:|---:|---:|
| src/CTGame/Inc/CppText/ACTBot.h | 0 | 0 | 0 | 2 | 0 | 2 |
| src/CTGame/Inc/CppText/UGoalObject.h | 0 | 0 | 0 | 0 | 1 | 1 |
| src/CTGame/Inc/CppText/UStateAttack.h | 0 | 0 | 0 | 0 | 1 | 1 |
| src/CTGame/Inc/CppText/UStateObject.h | 0 | 0 | 0 | 0 | 1 | 1 |
| src/CTGame/Src/CTAttack.cpp | 1 | 3 | 4 | 0 | 0 | 8 |
| src/CTGame/Src/CTBot.cpp | 4 | 0 | 0 | 0 | 0 | 4 |
| src/CTGame/Src/CTGoals.cpp | 0 | 1 | 0 | 0 | 0 | 1 |
| src/CTGame/Src/CTMarker.cpp | 1 | 0 | 1 | 0 | 0 | 2 |
| src/CTGame/Src/CTMoveMode.cpp | 3 | 1 | 0 | 0 | 1 | 5 |
| src/CTGame/Src/CTPlayer.cpp | 0 | 1 | 0 | 0 | 0 | 1 |
| src/CTGame/Src/CTSquad.cpp | 1 | 0 | 0 | 0 | 0 | 1 |
| src/CTGame/Src/CTStates.cpp | 1 | 4 | 0 | 0 | 2 | 7 |
| src/CTMarkers/Src/CTMarkers.cpp | 4 | 1 | 0 | 0 | 2 | 7 |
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
| src/Core/Src/UnSystem.cpp | 10 | 0 | 0 | 0 | 0 | 10 |
| src/Core/Src/UnZlib.cpp | 6 | 2 | 6 | 0 | 0 | 14 |
| src/Engine/Inc/CppText/AActor.h | 0 | 0 | 0 | 3 | 0 | 3 |
| src/Engine/Inc/CppText/AController.h | 0 | 0 | 0 | 1 | 0 | 1 |
| src/Engine/Inc/CppText/ASquadMarker.h | 3 | 0 | 0 | 0 | 0 | 3 |
| src/Engine/Inc/CppText/UConsole.h | 0 | 0 | 0 | 1 | 0 | 1 |
| src/Engine/Inc/CppText/UMeshInstance.h | 0 | 0 | 0 | 0 | 1 | 1 |
| src/Engine/Inc/CppText/UNetConnection.h | 0 | 0 | 0 | 1 | 0 | 1 |
| src/Engine/Inc/CppText/UPawnAudioTable.h | 0 | 0 | 0 | 1 | 0 | 1 |
| src/Engine/Inc/CppText/USkeletalMesh.h | 0 | 0 | 0 | 1 | 0 | 1 |
| src/Engine/Inc/CppText/USkeletalMeshInstance.h | 0 | 0 | 0 | 2 | 0 | 2 |
| src/Engine/Inc/UnPath.h | 0 | 1 | 0 | 0 | 0 | 1 |
| src/Engine/Inc/UnRenderResource.h | 3 | 0 | 0 | 0 | 0 | 3 |
| src/Engine/Src/UnActor.cpp | 13 | 18 | 1 | 0 | 2 | 34 |
| src/Engine/Src/UnAudio.cpp | 8 | 2 | 3 | 0 | 0 | 13 |
| src/Engine/Src/UnCanvas.cpp | 0 | 0 | 1 | 0 | 0 | 1 |
| src/Engine/Src/UnEmitter.cpp | 1 | 1 | 0 | 0 | 0 | 2 |
| src/Engine/Src/UnGame.cpp | 1 | 0 | 0 | 0 | 0 | 1 |
| src/Engine/Src/UnHardwareShader.cpp | 0 | 1 | 0 | 0 | 0 | 1 |
| src/Engine/Src/UnIMuse.cpp | 8 | 2 | 0 | 1 | 2 | 13 |
| src/Engine/Src/UnKarma.cpp | 6 | 9 | 17 | 9 | 1 | 42 |
| src/Engine/Src/UnLevel.cpp | 0 | 1 | 2 | 0 | 0 | 3 |
| src/Engine/Src/UnMatinee.cpp | 2 | 1 | 0 | 0 | 0 | 3 |
| src/Engine/Src/UnModel.cpp | 0 | 5 | 0 | 0 | 0 | 5 |
| src/Engine/Src/UnNullDrv.cpp | 1 | 1 | 0 | 0 | 0 | 2 |
| src/Engine/Src/UnOctree.cpp | 1 | 0 | 1 | 0 | 0 | 2 |
| src/Engine/Src/UnParticleRender.cpp | 0 | 4 | 0 | 0 | 0 | 4 |
| src/Engine/Src/UnPath.cpp | 0 | 1 | 5 | 0 | 0 | 6 |
| src/Engine/Src/UnRender.cpp | 16 | 15 | 33 | 0 | 2 | 66 |
| src/Engine/Src/UnRenderLevel.cpp | 11 | 15 | 6 | 1 | 2 | 35 |
| src/Engine/Src/UnRenderUtil.cpp | 0 | 0 | 2 | 0 | 0 | 2 |
| src/Engine/Src/UnRoQ.cpp | 2 | 0 | 0 | 0 | 0 | 2 |
| src/Engine/Src/UnShadowBitmap.cpp | 0 | 2 | 0 | 0 | 0 | 2 |
| src/Engine/Src/UnSkeletalMesh.cpp | 3 | 3 | 1 | 0 | 0 | 7 |
| src/Engine/Src/UnSquad.cpp | 1 | 0 | 0 | 0 | 0 | 1 |
| src/Engine/Src/UnStaticMesh.cpp | 2 | 7 | 2 | 0 | 0 | 11 |
| src/Engine/Src/UnStimulus.cpp | 0 | 0 | 1 | 0 | 0 | 1 |
| src/Engine/Src/UnTerrain.cpp | 0 | 5 | 0 | 0 | 0 | 5 |
| src/Engine/Src/UnTex.cpp | 5 | 5 | 3 | 0 | 1 | 14 |
| src/Engine/Src/UnVertMesh.cpp | 0 | 1 | 0 | 0 | 0 | 1 |
| src/Karma/Src/McdBatch.cpp | 0 | 0 | 1 | 0 | 0 | 1 |
| src/Karma/Src/McdTypes.cpp | 1 | 24 | 6 | 1 | 0 | 32 |
| src/Karma/Src/MdtConstraint.cpp | 0 | 8 | 1 | 0 | 0 | 9 |
| src/Karma/Src/MdtKea.cpp | 4 | 0 | 3 | 0 | 0 | 7 |
| src/Karma/Src/MdtWorld.cpp | 0 | 1 | 0 | 0 | 0 | 1 |
| src/Karma/Src/MeAssetDBXML.cpp | 46 | 0 | 0 | 0 | 0 | 46 |
| src/Karma/Src/MeFAsset.cpp | 0 | 1 | 10 | 0 | 0 | 11 |
| src/Karma/Src/MeMessage.cpp | 1 | 0 | 0 | 1 | 0 | 2 |
| src/Karma/Src/MeXML.cpp | 4 | 0 | 0 | 0 | 0 | 4 |
| src/Karma/Src/MstBridge.cpp | 0 | 0 | 1 | 0 | 0 | 1 |
| src/Karma/Src/Qhull.cpp | 0 | 0 | 1 | 0 | 0 | 1 |
| src/Karma/Src/QhullGeom2.cpp | 0 | 0 | 8 | 0 | 0 | 8 |
| src/Karma/Src/QhullGlobal.cpp | 1 | 0 | 4 | 0 | 0 | 5 |
| src/Karma/Src/QhullIo.cpp | 9 | 0 | 0 | 0 | 0 | 9 |
| src/Karma/Src/QhullMem.cpp | 1 | 0 | 0 | 0 | 0 | 1 |
| src/Karma/Src/QhullMerge.cpp | 1 | 9 | 0 | 0 | 0 | 10 |
| src/Karma/Src/QhullPoly2.cpp | 5 | 0 | 1 | 0 | 0 | 6 |
| src/Karma/Src/QhullSet.cpp | 0 | 0 | 0 | 1 | 0 | 1 |
| src/Karma/Src/QhullStat.cpp | 3 | 0 | 1 | 0 | 0 | 4 |
| src/Karma/Src/QhullUser.cpp | 1 | 0 | 0 | 0 | 0 | 1 |
| src/Port/Common/UnPortRenderDevice.cpp | 1 | 0 | 1 | 0 | 1 | 3 |
| src/XGame/Src/DecoText.cpp | 1 | 1 | 0 | 0 | 0 | 2 |
| src/XGame/Src/DumpCommandlets.cpp | 0 | 0 | 0 | 0 | 1 | 1 |
| src/XGame/Src/xUtil.cpp | 0 | 4 | 0 | 0 | 0 | 4 |
| src/XInterface/Inc/CppText/AMenuBase.h | 1 | 0 | 0 | 3 | 0 | 4 |
| src/XInterface/Src/XInterface.cpp | 0 | 1 | 0 | 0 | 0 | 1 |
