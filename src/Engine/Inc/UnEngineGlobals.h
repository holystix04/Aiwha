#pragma once

#include "Core.h"
#include "UnMath.h"

class UEngine;
class UCubemapManager;
class UAudioSubsystem;
class UGlobalTempObjects;

// a value of the second map in FStatGraph; its fields are not known yet
// one stat's line in the graph; the history is a ring of 256 samples
struct FStatGraphLine
{
    UBOOL         bHidden;
    TArray<FLOAT> History;
    INT           Head;
    FColor        Color;
    FString       Name;
    FLOAT         YMin;
    FLOAT         YMax;
    FLOAT         Unknown24;
    UBOOL         bAutoScale;
};

// one stat in the bar graph
struct FStatGraphBar
{
    FStatRecord* Stat;
    FLOAT        Max;
    INT          Small;
};

// graphs of named stats drawn over the game view. all member names are invented.
class FStatGraph
{
public:
    // 0x00198f0a
    FStatGraph()
        : bLineGraphHidden(1), bLockScale(0), XSize(250.f), YSize(150.f), XPos(100.f), YPos(200.f)
        , XRange(100), bKeyHidden(0), ZeroYRatio(0.33f), BackgroundAlpha(100), bBarGraphShown(0), BarMaterial1(nullptr), BarMaterial2(nullptr)
    {}

    // 0x00199041
    void Reset()
    {
        Lines.Empty();
        LineMap.Empty();
    }

    // 0x00199134. GRAPH and BARGRAPH.
    UBOOL Exec(const TCHAR* Cmd, FOutputDevice& Ar);
    // 0x00199616
    void Render(UViewport* Viewport, FRenderInterface* RI);
    // 0x00199057. a new sample for the named line, which is created when bCreate is set.
    void AddDataPoint(const FString& Name, FLOAT Value, UBOOL bCreate);

    UBOOL                          bLineGraphHidden;
    UBOOL                          bLockScale;
    TMap<FString, INT>             LineMap;
    TArray<FStatGraphLine>         Lines;
    TArray<FStatRecord*>           LineStats;
    FLOAT                          XSize;
    FLOAT                          YSize;
    FLOAT                          XPos;
    FLOAT                          YPos;
    INT                            XRange;
    UBOOL                          bKeyHidden;
    FLOAT                          ZeroYRatio;
    BYTE                           BackgroundAlpha;
    FString                        Filter;
    UBOOL                          bBarGraphShown;
    TArray<FStatRecord*>           BarStats;
    TMap<FString, FStatGraphBar>   BarMap;
    class UMaterial*               BarMaterial1;
    class UMaterial*               BarMaterial2;
};

// debug lines and boxes drawn for one frame
class FTempLineBatcher
{
public:
    // 0x000a3f6b
    FTempLineBatcher() = default;

    // 0x0008929b. CT's name.
    void AddLine(const FVector& Start, const FVector& End, FColor Color)
    {
        LineStart.AddItem(Start);
        LineEnd.AddItem(End);
        LineColor.AddItem(Color);
    }

    // 0x00089339. CT's name.
    void AddBox(const FBox& Box, FColor Color)
    {
        BoxArray.AddItem(Box);
        BoxColor.AddItem(Color);
    }

    // 0x0015d603. draws everything and forgets all but the staying lines.
    void Render(class FRenderInterface* RI, UBOOL bZTest);
    UBOOL HasLines() const { return LineStart.Num() + Unknown28.Num() + BoxArray.Num() > 0; }

    TArray<FVector> LineStart;
    TArray<FVector> LineEnd;
    TArray<FColor>  LineColor;
    TArray<FBox>    BoxArray;
    TArray<FColor>  BoxColor;
    // likely the lines AddStayingLine keeps between frames
    TArray<FVector> Unknown28;
    TArray<FVector> Unknown30;
    TArray<FColor>  Unknown38;
};

// a memory budget and what has been counted against it
struct FMemBudget
{
    INT Budget;
    INT Unknown4;
    INT Unknown8;
    INT UnknownC;
};

// the memory budgets inside FEngineStats; its real name is not known
struct FEngineMemStats
{
    // 0x00168b27. splits the xbox's 64 MB between the budgets.
    void InitMemBudgets();
    // 0x00168a57
    void UpdateMemTotals();
    // 0x0016a243. recounts when memory moved enough or when forced; returns whether it did.
    UBOOL Update(UBOOL bForce);
    // 0x0016ae16. one csv row, in megabytes.
    void SaveRow(FArchive& Ar) const;

    INT        TotalMemory;
    INT        Unknown4[9];
    FMemBudget Unknown28;
    FMemBudget Unknown38[13];
    FMemBudget Unknown108;
    FMemBudget Unknown118[8];
    INT        Unknown198;
    FMemBudget Unknown19C;
    INT        Unknown1AC;
    INT        Unknown1B0;
    // frames since the last recount
    INT        Unknown1B4;
};

// order of FEngineMemStats::Unknown38, from the labels in the stat table
enum EContentMem { CM_Texture, CM_SkeletalMesh, CM_Animation, CM_StaticMesh, CM_StaticMeshInstance, CM_StaticMeshKarma, CM_BSP, CM_Terrain, CM_Particle, CM_Sound, CM_Actor, CM_UI, CM_MiscObject };
// order of FEngineMemStats::Unknown118
enum EEngineMem { EM_Rendering, EM_Audio, EM_Karma, EM_File, EM_Network, EM_Executable, EM_Script, EM_MiscEngine };

// memory and frame stats for the on-screen display
class FEngineStats
{
public:
    FEngineStats();
    void Render(UViewport* Viewport, class UEngine* Engine);
    // 0x00169cb3
    void Init() { Unknown1598.InitMemBudgets(); }
    // 0x0016bd9d
    void SaveMem(const FString& MapName, const FString& Label);

    // shown stats, toggled by STAT MEM, MAIN, FPS, PAWNS, HIGH and NET
    BYTE            Unknown0;
    BYTE            Unknown1;
    BYTE            Unknown2;
    BYTE            Unknown3;
    BYTE            Unknown4;
    BYTE            Unknown5;
    // toggled by TVSAFEZONE
    BYTE            Unknown6;
    FStatRecord StatRender;
    FStatRecord StatStats;
    FStatRecord StatRender_Node;
    FStatRecord StatRender_BSP;
    FStatRecord StatRender_BSP_Sections;
    FStatRecord StatRender_BSP_Nodes;
    FStatRecord StatRender_BSP_Triangles;
    FStatRecord StatRender_BSP_DynamicLighting;
    FStatRecord StatRender_LightMap;
    FStatRecord StatRender_Projector;
    FStatRecord StatRender_Projector_Render;
    FStatRecord StatRender_Projector_Attach;
    FStatRecord StatRender_Projector_Projectors;
    FStatRecord StatRender_Projector_Triangles;
    FStatRecord StatRender_Stencil;
    FStatRecord StatRender_Stencil_Nodes;
    FStatRecord StatRender_Stencil_Triangles;
    FStatRecord StatRender_Visibility;
    FStatRecord StatRender_Visibility_Setup;
    FStatRecord StatRender_Visibility_Traverse;
    FStatRecord StatRender_Visibility_MeshLight;
    FStatRecord StatRender_Visibility_MaskTests;
    FStatRecord StatRender_Visibility_MaskRejects;
    FStatRecord StatRender_Visibility_BoxTests;
    FStatRecord StatRender_Visibility_BoxRejects;
    FStatRecord StatRender_Visibility_ScratchBytes;
    FStatRecord StatRender_HWCull;
    FStatRecord StatRender_HWCull_Queries;
    FStatRecord StatRender_HWCull_Drawn;
    FStatRecord StatRender_HWCull_Skipped;
    FStatRecord StatRender_Terrain;
    FStatRecord StatRender_Terrain_Sectors;
    FStatRecord StatRender_Terrain_Triangles;
    FStatRecord StatRender_Terrain_DrawPrimitives;
    FStatRecord StatRender_DecoLayer;
    FStatRecord StatRender_DecoLayer_Triangles;
    FStatRecord StatRender_DecoLayer_Decorations;
    FStatRecord StatRender_SkelMesh;
    FStatRecord StatRender_SkelMesh_Result;
    FStatRecord StatRender_SkelMesh_LOD;
    FStatRecord StatRender_SkelMesh_Pose;
    FStatRecord StatRender_SkelMesh_Rigid;
    FStatRecord StatRender_SkelMesh_Draw;
    FStatRecord StatRender_SkelMesh_Skin;
    FStatRecord StatRender_SkelMesh_BumpEnvMaps;
    FStatRecord StatRender_SkelMesh_NumBumpEnvMaps;
    FStatRecord StatRender_StaticMesh;
    FStatRecord StatRender_StaticMesh_Triangles;
    FStatRecord StatRender_StaticMesh_Batches;
    FStatRecord StatRender_StaticMesh_BatchedSortedSections;
    FStatRecord StatRender_StaticMesh_BatchedSortedTriangles;
    FStatRecord StatRender_StaticMesh_BatchedSort;
    FStatRecord StatRender_StaticMesh_BatchedUnsortedSections;
    FStatRecord StatRender_StaticMesh_BatchedUnsortedTriangles;
    FStatRecord StatRender_StaticMesh_BatchedRender;
    FStatRecord StatRender_StaticMesh_UnbatchedSortedSections;
    FStatRecord StatRender_StaticMesh_UnbatchedSortedTriangles;
    FStatRecord StatRender_StaticMesh_UnbatchedSort;
    FStatRecord StatRender_StaticMesh_UnbatchedUnsortedSections;
    FStatRecord StatRender_StaticMesh_UnbatchedUnsortedTriangles;
    FStatRecord StatRender_StaticMesh_UnbatchedRender;
    FStatRecord StatRender_Particles;
    FStatRecord StatRender_Particles_SpriteSetup;
    FStatRecord StatRender_Particles_Render;
    FStatRecord StatRender_Particles_NumParticles;
    FStatRecord StatRender_Particles_NumTicked;
    FStatRecord StatRender_Batch;
    FStatRecord StatRender_Batch_Batches;
    FStatRecord StatRender_Batch_Primitives;
    FStatRecord StatRender_PushBuffer;
    FStatRecord StatRender_PushBuffer_Runnable;
    FStatRecord StatRender_PushBuffer_RunnableMem;
    FStatRecord StatRender_PushBuffer_RunAsCopy;
    FStatRecord StatRender_PushBuffer_RunAsCopyMem;
    FStatRecord StatRender_MaterialsSetup;
    FStatRecord StatRender_MaterialsCached;
    FStatRecord StatRender_CameraEffects;
    FStatRecord StatRender_MISC;
    FStatRecord StatPhysics;
    FStatRecord StatPhysics_Move;
    FStatRecord StatPhysics_MLChecks;
    FStatRecord StatPhysics_MPChecks;
    FStatRecord StatPhysics_Collision;
    FStatRecord StatPhysics_Collision_StaticMesh;
    FStatRecord StatPhysics_Collision_StaticmeshCacheHits;
    FStatRecord StatPhysics_Collision_StaticmeshCacheMisses;
    FStatRecord StatPhysics_Collision_StaticmeshCacheFlushes;
    FStatRecord StatPhysics_Collision_BSP;
    FStatRecord StatPhysics_Collision_Terrain;
    FStatRecord StatPhysics_Collision_Corona;
    FStatRecord StatPhysics_Karma;
    FStatRecord StatPhysics_Karma_Collision;
    FStatRecord StatPhysics_Karma_Contactgen;
    FStatRecord StatPhysics_Karma_Trilistgen;
    FStatRecord StatPhysics_Karma_RagdollTrilist;
    FStatRecord StatPhysics_Karma_Dynamics;
    FStatRecord StatPhysics_Karma_physKarma;
    FStatRecord StatPhysics_Karma_PhyskarmaConstraint;
    FStatRecord StatPhysics_Karma_physKarmaRagdoll;
    FStatRecord StatPhysics_Karma_Temp;
    FStatRecord StatPhysics_Fluid;
    FStatRecord StatPhysics_Fluid_Simulate;
    FStatRecord StatPhysics_Fluid_VertexGen;
    FStatRecord StatPhysics_Fluid_Render;
    FStatRecord StatGame;
    FStatRecord StatGame_Actor;
    FStatRecord StatGame_Path;
    FStatRecord StatGame_See;
    FStatRecord StatGame_Spawning;
    FStatRecord StatGame_Audio;
    FStatRecord StatGame_CleanupDestroyed;
    FStatRecord StatGame_Unused;
    FStatRecord StatGame_Net;
    FStatRecord StatGame_Particle;
    FStatRecord StatGame_Canvas;
    FStatRecord StatGame_RenderData;
    FStatRecord StatGame_HudPostrender;
    FStatRecord StatGame_InteractionPre;
    FStatRecord StatGame_InteractionPost;
    FStatRecord StatGame_ScriptDebug;
    FStatRecord StatGame_Matinee;
    FStatRecord StatNet;
    FStatRecord StatNet_Ping;
    FStatRecord StatNet_Channels;
    FStatRecord StatNet_Unorderd;
    FStatRecord StatNet_Unordered;
    FStatRecord StatNet_PacketLoss;
    FStatRecord StatNet_PacketLoss_13e0;
    FStatRecord StatNet_Packets;
    FStatRecord StatNet_Packets_1430;
    FStatRecord StatNet_Bunches;
    FStatRecord StatNet_Bunches_1480;
    FStatRecord StatNet_Bytes;
    FStatRecord StatNet_Bytes_14d0;
    FStatRecord StatNet_Speed;
    FStatRecord StatNet_Reps;
    FStatRecord StatNet_RPC;
    FStatRecord StatNet_PV;
    FEngineMemStats Unknown1598;
    // 0x004a9198 and 0x004a9350 on the xbox
    FEngineMemStats CurrentMem;
    FEngineMemStats PeakMem;
    // 0x004a9188. set while the memory table is off, which forces a recount when it comes back.
    BYTE            bMemTableWasOff = 0;
};

// 0x0045a798. where replays and memory reports are written.
extern FString GReplayDir;

// a light's corona: its fade and when it was last traced. 0x18 bytes on the xbox.
struct FCoronaEntry
{
    AActor* Actor;       // 0x00
    INT     ActorIndex;  // 0x04
    FLOAT   Bright;      // 0x08
    DOUBLE  LastTrace;   // 0x0c
    UBOOL   bOccluded;   // 0x14
};

class FLevelSceneNode;
class FRenderInterface;

// the lights showing a corona. 0x718 bytes on the xbox, vtable 0x003dcbac.
class FCoronaRender
{
public:
    // 0x00136bce
    void Reset()
    {
        Time = 0.0;
        NextFree = 0;
        Count = 0;
        Delta = 0.f;
        memset(Entries, 0, sizeof(Entries));
        memset(Added, 0, sizeof(Added));
    }
    // 0x00136c5a
    void Add(AActor* Actor);
    // 0x00136c0b
    void Remove(AActor* Actor);
    // 0x0013761f
    UBOOL IsOccluded(FLevelSceneNode* SceneNode, AActor* Actor);
    // 0x001391ae. fades a visible light's corona in, adding it if it is new.
    void Update(FLevelSceneNode* SceneNode, AActor* Actor, FLOAT DeltaTime);
    // 0x0013d0ec
    void Render(FLevelSceneNode* SceneNode, FRenderInterface* RI);

    FCoronaEntry Entries[64] = {};  // 0x004
    AActor*      Added[64] = {};    // 0x604, the lights seen this frame
    DOUBLE       Time = 0.0;        // 0x704
    FLOAT        Delta = 0.f;       // 0x70c
    INT          NextFree = 0;      // 0x710
    INT          Count = 0;         // 0x714
};

// 0x004a9508
extern FEngineStats        GEngineStats;
// 0x004aacb0
extern FCoronaRender       GCoronas;
// 0x00462100
extern FMemStack           GEngineMem;
// 0x00462120
extern FMemCache           GCache;
// port: the player's InTacticalVisionMode event. when the player's class runs CTPlayer's own version (return
// Helmet.bInTacticalVisionMode) the flag is read here instead of through the script, which is called per actor drawn
UBOOL PortInTacticalVisionMode(class APlayerController* Player);
// 0x00462118
extern UEngine*            GEngine;
// 0x0046211c
extern UCubemapManager*    GCubemapManager;
// 0x00462110. name invented. the level time at the last level tick.
extern FLOAT               GUnknown462110;
// 0x00462114. name invented. the delta of the last level tick.
extern FLOAT               GUnknown462114;
// 0x00461950. name invented. set by the xbox audio subsystem; null on the server.
extern UAudioSubsystem*    GAudioSubsystem;
// port: whether a point of a view, in its canvas pixels, is on one of the A, B, X or Y button hints of the menu on
// top, and the pad key it stands for (200 for A to 203 for Y). the menus set it; a mouse turns a click there into
// that button.
extern UBOOL (*GMenuPadHintAt)(class UViewport* Viewport, FLOAT X, FLOAT Y, INT& PadKey);
// port: the port driver's icon for a pad key the helmet has no texture for, and the name a prompt prints for a key
// with no icon at all. null, or a null result, keeps the xbox's prompt.
extern class UTexture* (*GPortKeyIcon)(class UHelmet* Helmet, INT Key);
extern const TCHAR* (*GPortKeyName)(INT Key);
// port: text after a pad key's icon in a button prompt, when the icon alone is ambiguous
extern const TCHAR* (*GPortKeyNote)(INT Key);
// port: stronger aim help for hosts with small sticks; null keeps the xbox's
struct FPortAimAssist
{
    FLOAT ConeScale;   // widens the player's auto aim cone
    FLOAT Slowdown;    // turn rate scale over an enemy, used when stronger than the profile's
    FLOAT PullRate;    // share of the gap to a nearby enemy the view closes each second while the stick moves
    FLOAT PullDegrees; // how far from the crosshair an enemy is pulled towards
};
extern const FPortAimAssist* GPortAimAssist;
// port: the host's console name, which on-screen text shows in place of "Xbox". null keeps the text as it is.
extern const TCHAR* GPortConsoleName;
// port: Text with each "Xbox" (any case) replaced by GPortConsoleName, or Text itself when there is nothing to replace
const TCHAR* PortConsoleText(const TCHAR* Text, FString& Buffer);
// 0x004ab448, 0x004ab44c, 0x004ab450. names invented. the iMUSE music glue's state: whether the music was
// started, the level it plays for, and the player's pawn. only the xbox audio subsystem starts it.
extern UBOOL               GIMuseStarted;
extern ALevelInfo*         GIMuseLevelInfo;
extern APawn*              GIMusePlayerPawn;
// 0x004ab4b4
extern FStatGraph*         GStatGraph;
// 0x0049f8c8
extern FTempLineBatcher*   GTempLineBatcher;
// 0x00477700
extern UGlobalTempObjects* GGlobalTempObjects;
// 0x0045a768. set while LoadMap runs.
extern UBOOL               GIsLoadingLevel;
// 0x0045a724. CT's name; nothing sets it on the server.
extern UBOOL               GUseFrontEnd;

// pc names. answers a cd key challenge; the launcher registers one.
class ICDKeyResponder
{
public:
    virtual void GetResponse(const ANSICHAR* Challenge, const ANSICHAR* CDKey, ANSICHAR* Response) = 0;
};

class CDKeyResponseInterface
{
public:
    static ICDKeyResponder* mpCDKeyInterface; // 0x00472294
    static FString CDKey;                     // 0x00472298, empty on the xbox
    static FString GetCDKey() { return CDKey; }
};

// 0x0007d454
FString GetCDKeyResponse(const TCHAR* Challenge);
// 0x0007d441
FString GetCDKeyHash();

// 0x000a7c6b
void ListZoneTerrains(class ULevel* Level);
