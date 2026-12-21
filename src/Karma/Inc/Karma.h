#pragma once

// the MathEngine Karma physics library the game links statically: memory and message hooks (Me), the
// collision framework (Mcd) and the dynamics (Mdt). only what the engine has reached is decompiled.

#include <cstdarg>
#include <cstddef>
#include <cstdio>

#include "CoreTypes.h"

// ---------------------------------------------------------------------------------------------- memory

// the allocator the library uses. the game points these at its own allocator.
struct MeMemoryAPI
{
    void* (*Create)(INT Size);
    void* (*CreateZeroed)(INT Size);
    void* (*CreateAligned)(INT Size, INT Alignment);
    void  (*Destroy)(void* Ptr);
    void  (*DestroyAligned)(void* Ptr);
    void* (*Resize)(void* Ptr, INT Size);
};

// 0x0043227c
extern MeMemoryAPI MeMemory;

// a pool of same-sized structs. PoolType 1 is a fixed block, 2 allocates each struct on its own.
struct MePool
{
    INT PoolType;
    union
    {
        struct
        {
            void*  Memory;
            void** FreeList;
            INT    Used;
            INT    StructSize;
            INT    MaxStructs;
            UBOOL  Aligned;
        } Fixed;
        struct
        {
            INT Used;
            INT StructSize;
            INT MaxStructs;
            INT Alignment;
        } Malloc;
    };
};

struct MePoolAPI
{
    void  (*Init)(MePool* Pool, INT MaxStructs, INT StructSize, INT Alignment);
    void  (*Destroy)(MePool* Pool);
    void  (*Reset)(MePool* Pool);
    void* (*GetStruct)(MePool* Pool);
    void  (*PutStruct)(MePool* Pool, void* Struct);
    INT   (*GetUsed)(MePool* Pool);
    INT   (*GetUnused)(MePool* Pool);
};

// 0x004322dc
extern MePoolAPI MePools;

// ---------------------------------------------------------------------------------------------- messages

typedef void (*MeOutputFn)(INT Level, const char* Text);
typedef void (*MeMessageFn)(INT Level, const char* Fmt, va_list Args);

// 0x00432294. where each kind of message is formatted and printed.
struct MeMessageHandlers
{
    MeOutputFn  InfoOutput;
    MeOutputFn  WarningOutput;
    MeOutputFn  LogOutput;
    MeOutputFn  FatalOutput;
    MeOutputFn  DebugOutput;
    MeMessageFn Info;
    MeMessageFn Log;
    MeMessageFn Warning;
    MeMessageFn Fatal;
    MeMessageFn Debug;
    INT         Unknown28;
    INT         Unknown2C;
};

extern MeMessageHandlers MeMessages;

// 0x004ab480, 0x004ab484 and 0x004ab48c. messages above these levels are dropped; log messages use the info level.
extern INT MeInfoLevel;
extern INT MeWarningLevel;
extern INT MeDebugLevel;

MeOutputFn  MeSetInfoOutput(MeOutputFn Fn);
MeOutputFn  MeSetWarningOutput(MeOutputFn Fn);
MeOutputFn  MeSetFatalOutput(MeOutputFn Fn);
MeOutputFn  MeSetDebugOutput(MeOutputFn Fn);
MeMessageFn MeSetInfoHandler(MeMessageFn Fn);
MeMessageFn MeSetWarningHandler(MeMessageFn Fn);
MeMessageFn MeSetFatalHandler(MeMessageFn Fn);
MeMessageFn MeSetDebugHandler(MeMessageFn Fn);

void MeInfo(INT Level, const char* Fmt, ...);
void MeWarning(INT Level, const char* Fmt, ...);
void MeFatalError(INT Level, const char* Fmt, ...);

// ---------------------------------------------------------------------------------------------- collision framework

struct McdFramework;

// what a geometry type does. the signatures are filled in as each is decompiled.
struct McdGeometryType
{
    void  (*Destroy)(void* Geometry);
    void  (*GetAABB)(void* Geometry, void* Min, void* Max);
    void  (*GetBSphere)(void* Geometry, void* Center, void* Radius);
    void  (*MaximumPoint)(void* Geometry, void* Direction, void* Point);
    SWORD (*GetMassProperties)(void* Geometry, void* Unknown1, void* Unknown2, void* Unknown3);
    INT   Unknown14;
    // draws the geometry at the transform in a colour whose second to fourth floats are red, green and blue
    void  (*DebugDraw)(void* Geometry, void* TM, void* Color);
    // where the segment from P0 to P1 first meets the model (name invented)
    INT   (*LineSegIntersect)(struct McdModel* Model, const FLOAT* P0, const FLOAT* P1, struct McdLineSegResult* Result);
    const char* Name;
    UBOOL Registered;
};

// what happens when two geometry types meet. Swapped marks the entry for the reversed pair.
struct McdModelPair;
struct McdIntersectResult;

// how long the pair can move at their velocities before touching
struct McdSafeTimeResult
{
    McdModelPair* Pair;
    FLOAT         Time;
};

struct McdInteraction
{
    // called when a pair of models of these types starts and stops being tracked
    void (*Hello)(McdModelPair* Pair);
    void (*Goodbye)(McdModelPair* Pair);
    // finds the contacts between the pair's models
    INT  (*Intersect)(McdModelPair* Pair, McdIntersectResult* Result);
    // how long the pair can move before touching, up to MaxTime
    INT  (*SafeTime)(McdModelPair* Pair, FLOAT MaxTime, McdSafeTimeResult* Result);
    UBOOL Swapped;
    // the contacts found are culled down to what the pair asks for
    UBOOL Cull;
    // set once a missing test has been warned about
    UBOOL Warned;
};

struct McdFrameworkHook
{
    void              (*Fn)();
    McdFrameworkHook* Next;
};

struct McdFramework
{
    INT               GeometryTypeCount;
    INT               RegisteredTypes;
    // every model made with this framework, in a circular list
    struct McdModel*  Models;
    // every geometry made with this framework, in a circular list
    struct McdGeometry* Geometries;
    INT               ModelCount;
    INT               GeometryCount;
    McdGeometryType*  Types;
    McdFrameworkHook* Hooks;
    McdInteraction*   Interactions;
    // the convex pair caches, made by the first convex pair's Hello and only freed by McdTerm
    MePool            ConvexCachePool;
    // called for every new pair before its interaction's Hello
    void              (*PairHello)(McdModelPair* Pair);
    MePool            ModelPool;
    MePool            InstancePool;
    // how far each new model's box reaches past its geometry
    FLOAT             DefaultPadding;
    FLOAT             Scale;
    INT*              Unknown84;
    // what a collision query asks for: the most contacts, then whether face normals come first
    INT*              DefaultRequest;
    const char*       Version;
};

const char*   McdGetVersion();
McdFramework* McdInit(INT GeometryTypeMaxCount, INT ModelCount, INT Unknown3, FLOAT Scale);
void          McdTerm(McdFramework* Framework);
void McdGeometryRegisterType(McdFramework* Framework, SWORD TypeId, const char* Name, void (*Destroy)(void*),
    void (*GetAABB)(void*, void*, void*), void (*GetBSphere)(void*, void*, void*), void (*MaximumPoint)(void*, void*, void*),
    SWORD (*GetMassProperties)(void*, void*, void*, void*), void (*DebugDraw)(void*, void*, void*));
void McdFrameworkSetLineSegIntersect(McdFramework* Framework, INT TypeId,
    INT (*Fn)(struct McdModel* Model, const FLOAT* P0, const FLOAT* P1, struct McdLineSegResult* Result));
void McdFrameworkSetInteraction(McdFramework* Framework, INT TypeA, INT TypeB, const McdInteraction* Interaction);
void McdFrameworkAddHook(McdFramework* Framework, void (*Fn)());
McdInteraction* McdFrameworkGetInteraction(McdFramework* Framework, INT TypeA, INT TypeB);
const char* McdFrameworkGetTypeName(McdFramework* Framework, INT TypeId);
UBOOL McdFrameworkGetInteractionWarned(McdFramework* Framework, INT TypeA, INT TypeB);
void  McdFrameworkSetInteractionWarned(McdFramework* Framework, INT TypeA, INT TypeB, UBOOL Warned);
// 0x0018cc40
INT* McdFrameworkGetDefaultRequestPtr(McdFramework* Framework);

// the geometry types the game registers
void McdNullRegisterType(McdFramework* Framework);
void McdPrimitivesRegisterTypes(McdFramework* Framework);
void McdConvexMeshRegisterType(McdFramework* Framework);
void McdAggregateRegisterType(McdFramework* Framework);
void McdAggregateRegisterInteractions(McdFramework* Framework);
UBOOL McdPrimitivesRegisterInteractions(McdFramework* Framework);
UBOOL McdConvexMeshRegisterInteractions(McdFramework* Framework);
UBOOL McdConvexMeshConvexMeshRegisterInteraction(McdFramework* Framework);

// the pairs of models karma tracks, split into ranges: pairs saying goodbye, pairs saying hello and pairs staying
struct McdModelPairContainer
{
    McdModelPair** Array;
    INT            Size;
    INT            GoodbyeFirst;
    INT            GoodbyeEnd;
    INT            HelloFirst;
    // also the first staying pair
    INT            HelloEnd;
    INT            StayingEnd;
};

McdModelPairContainer* McdModelPairContainerCreate(INT Size);
void  McdModelPairContainerDestroy(McdModelPairContainer* Container);
void  McdModelPairContainerReset(McdModelPairContainer* Container);
void  McdModelPairContainerRemovePair(McdModelPairContainer* Container, McdModelPair** Slot);

// a binary heap of pointers with the item Less puts first on top (name invented)
struct McdHeap
{
    // the items, 1-based in the original
    void** Data;
    INT    Max;
    INT    Count;
    INT    (*Less)(const void* A, const void* B);
};

void  McdHeapInit(McdHeap* Heap, void** Memory, INT Max, INT (*Less)(const void* A, const void* B));
UBOOL McdHeapPush(McdHeap* Heap, void* Item);
void* McdHeapPop(McdHeap* Heap);
INT   McdModelPairContainerGetHelloCount(McdModelPairContainer* Container);
INT   McdModelPairContainerGetStayingCount(McdModelPairContainer* Container);
UBOOL McdModelPairContainerInsertStayingPair(McdModelPairContainer* Container, McdModelPair* Pair);

// ---------------------------------------------------------------------------------------------- files

// a file read through stdio or from memory
struct MeFile
{
    char* Name;
    // 0 reads Handle, anything else reads Buffer
    INT   Type;
    FILE* Handle;
    BYTE* Buffer;
    // a full buffer doubles when set, else grows by what is written (names invented)
    UBOOL GrowByDoubling;
    DWORD Capacity;
    DWORD Size;
    DWORD Pos;
};

DWORD MeFileRead(void* Dest, DWORD ElementSize, DWORD Count, MeFile* File);
DWORD MeFileWrite(const void* Src, DWORD ElementSize, DWORD Count, MeFile* File);

// an open element of the xml writer; State is 2 when new, 0 once it has children, 1 once it has a value
struct MeXMLOutputTag
{
    char*           Name;
    INT             State;
    MeXMLOutputTag* Next;
};

// writes xml with tab indents (names invented)
struct MeXMLOutput
{
    MeFile*         File;
    INT             Depth;
    MeXMLOutputTag* Stack;
};

INT  MeXMLOutputOpenElement(MeXMLOutput* Output, INT Depth, const char* Fmt, ...);
void MeXMLOutputWriteValue(MeXMLOutput* Output, const char* Fmt, ...);
void  MeFileDestroy(MeFile* File);

// ---------------------------------------------------------------------------------------------- xml

struct MeXMLInput;

// an open element while parsing: its tag, then where its attributes start
struct MeXMLElement
{
    char        Tag[1024];
    MeXMLInput* Input;
    INT         Depth;
    char*       Attributes;
};

struct MeXMLHandler;

typedef INT (*MeXMLElementFn)(MeXMLElement* Element, void* Context);
typedef INT (*MeXMLDataFn)(MeXMLInput* Input, MeXMLHandler* Handler, void* Data);
typedef INT (*MeXMLPostFn)(MeXMLElement* Element, void* Data, void* Context);

// how to handle one tag. Type 0 parses the element itself, 1 reads its contents as data, 2 ends the list.
struct MeXMLHandler
{
    const char* Tag;
    INT         Type;
    void*       Handler;
    INT         Unknown0C;
    INT         Unknown10;
    INT         Unknown14;
    UBOOL       Found;
    MeXMLPostFn Post;
};

struct MeXMLInput
{
    char    Buffer[0x1000];
    INT     Pos;
    INT     Length;
    char    Pushback[8];
    INT     PushbackCount;
    MeFile* File;
    INT     Line;
    INT     Column;
    UBOOL   EndOfFile;
    void*   UserData;
    char    Error[0x500];
};

MeXMLInput* MeXMLInputCreate(MeFile* File);
void        MeXMLInputSetUserData(MeXMLInput* Input, void* UserData);
void*       MeXMLInputGetUserData(MeXMLInput* Input);
const char* MeXMLInputGetErrorString(MeXMLInput* Input);
INT         MeXMLInputProcess(MeXMLInput* Input, MeXMLHandler* Handlers, void* Context);
INT         MeXMLParseElements(MeXMLElement* Parent, MeXMLHandler* Handlers, void* Data, void* Context);
MeXMLInput* MeXMLElementGetInput(MeXMLElement* Element);

// a parsed element kept as a tree, with its attributes
struct MeXMLAttribute
{
    char* Name;
    char* Value;
};

struct MeXMLList
{
    void*      Item;
    MeXMLList* Next;
};

struct MeXMLNode
{
    INT        Type;
    MeXMLList* Children;
    void*      Data;
    void       (*DestroyData)(void* Data);
    MeXMLList* Attributes;
};

// the second argument is not used; the game passes the element or the root's name
MeXMLNode*  MeXMLNodeCreate(INT Type, const void* Unused, void* Data, void (*DestroyData)(void*), char* Attributes);
INT         MeXMLReadText(MeXMLInput* Input, char* Text, INT Size);
void        MeXMLNodeAddChild(MeXMLNode* Child, MeXMLNode* Parent);
const char* MeXMLNodeGetAttribute(MeXMLNode* Node, const char* Name);
void        MeXMLNodeWalk(MeXMLNode* Node, void (*Fn)(MeXMLNode* Node, MeXMLNode* Parent, void* Context), UBOOL PreOrder, void* Context);
void        MeXMLNodeDestroyChildren(MeXMLNode* Node, MeXMLNode* Parent, void* Context);
void        MeXMLNodeDestroy(MeXMLNode* Node);

// ---------------------------------------------------------------------------------------------- geometry

// the start of every geometry: its type and its place in the framework's list
struct McdGeometry
{
    INT           TypeId;
    McdGeometry*  Next;
    McdGeometry*  Prev;
    McdFramework* Framework;
};

void         McdGeometryInit(McdGeometry* Geometry, McdFramework* Framework, SWORD TypeId);
McdGeometry* McdNullCreate(McdFramework* Framework);

// ---------------------------------------------------------------------------------------------- hash tables

struct MeHashEntry;

struct MeHash
{
    INT           Size;
    INT           Count;
    DWORD         (*Hash)(const void* Key, DWORD Size);
    INT           (*Compare)(const void* A, const void* B);
    void          (*FreeKey)(void* Key);
    void          (*FreeData)(void* Data);
    MeHashEntry** Table;
    INT           Unknown1C;
};

MeHash* MeHashCreate(INT Size);
void    MeHashSetHashFunction(MeHash* Hash, DWORD (*Fn)(const void*, DWORD));
void    MeHashSetCompareFunction(MeHash* Hash, INT (*Fn)(const void*, const void*));
void    MeHashSetKeyFreeFunction(MeHash* Hash, void (*Fn)(void*));
void*   MeHashRemove(const void* Key, MeHash* Hash);
void    MeHashEmpty(MeHash* Hash);
void    MeHashDestroy(MeHash* Hash);

// walks every entry of a hash, bucket by bucket
struct MeHashIterator
{
    MeHash*      Hash;
    MeHashEntry* Entry;
    INT          Bucket;
};

void  MeHashIteratorInit(MeHashIterator* It, MeHash* Hash);
void* MeHashIteratorGetNext(MeHashIterator* It);

// ---------------------------------------------------------------------------------------------- assets

struct MeAssetDB;

struct MeFAsset;

// a list node of the asset's lists, with the list itself as a node without an item
struct MeFAssetNode
{
    MeFAssetNode* Next;
    void*         Item;
    MeFAssetNode* Prev;
};

// hands out small ids, one bit each
struct MeIDPool
{
    DWORD* Bits;
    INT    Word;
    INT    Words;
    INT    Capacity;
    INT    Used;
};

MeIDPool* MeIDPoolCreate();
void      MeIDPoolDestroy(MeIDPool* Pool);
INT       MeIDPoolRequestID(MeIDPool* Pool);
void      MeIDPoolReset(MeIDPool* Pool);
void      MeIDPoolReturnID(MeIDPool* Pool, INT Id);

// a shape inside a geometry
struct MeFPrimitive
{
    char*  Name;
    struct MeFGeometry* Owner;
    FLOAT* Vertices;
    INT    VertexCount;
    INT    VertexCapacity;
    INT    Type;
    FLOAT  Dims[3];
    FLOAT  TM[16];
};

struct MeFGeometry
{
    char*         Name;
    MeFAsset*     Owner;
    MeFAssetNode* Primitives;
    char*         Graphic;
    FLOAT         Scale;
    FLOAT         GraphicOffset[3];
    INT           PrimitiveCount;
};

struct MeFModel
{
    char*     Name;
    // 0 has dynamics and geometry, 1 only dynamics, 2 only geometry
    INT       Type;
    MeFAsset* Owner;
    char*     Geometry;
    FLOAT     MassOffset[3];
    FLOAT     Mass;
    FLOAT     Density;
    FLOAT     Inertia00;
    FLOAT     Inertia01;
    FLOAT     Inertia02;
    FLOAT     Inertia11;
    FLOAT     Inertia12;
    FLOAT     Inertia22;
    FLOAT     LinearDamping;
    FLOAT     AngularDamping;
    FLOAT     FastSpin[3];
    INT       UseFastSpin;
};

struct MeFPart
{
    char*     Name;
    MeFAsset* Owner;
    char*     Model;
    char*     Graphic;
    char*     Parent;
    FLOAT     TM[16];
    FLOAT     Scale;
    FLOAT     GraphicOffset[3];
    INT       Id;
};

union MeFJointValue
{
    FLOAT Real;
    INT   Int;
};

struct MeFJoint
{
    char*         Name;
    char*         Parts[2];
    MeFAsset*     Owner;
    INT           Type;
    FLOAT         Pos[2][3];
    FLOAT         PrimaryAxis[2][3];
    FLOAT         OrthogonalAxis[2][3];
    MeFJointValue Values[29];
};

// an asset: parts with models and geometry, joined by joints
struct MeFAsset
{
    char*         Id;
    MeAssetDB*    Owner;
    MeFAssetNode* Geometries;
    MeFAssetNode* Models;
    MeFAssetNode* Parts;
    MeFAssetNode* Joints;
    MeHash*       GeometryHash;
    MeHash*       ModelHash;
    MeHash*       PartHash;
    MeHash*       JointHash;
    char*         Graphic;
    char*         RefPart;
    // a bit for each pair of parts that must not collide
    DWORD*        NoCollision;
    MeIDPool*     PartIDs;
    INT           AssetId;
    FLOAT         Scale;
    INT           GeometryCount;
    INT           ModelCount;
    INT           JointCount;
    INT           PartCount;
    INT           MaxParts;
    FLOAT         MassScale;
    FLOAT         LengthScale;
};

void* MeHashInsert(const void* Key, void* Data, MeHash* Hash);
void* MeHashLookup(const void* Key, MeHash* Hash);

MeFAsset*     MeFAssetCreate(const char* Id, INT AssetId);
void          MeFAssetDestroy(MeFAsset* Asset);
void          MeFAssetInsertGeometry(MeFAsset* Asset, MeFGeometry* Geometry);
void          MeFAssetInsertModel(MeFAsset* Asset, MeFModel* Model);
void          MeFAssetInsertPart(MeFAsset* Asset, MeFPart* Part);
void          MeFAssetInsertJoint(MeFAsset* Asset, MeFJoint* Joint);
MeFGeometry*  MeFAssetLookupGeometry(MeFAsset* Asset, const char* Name);
MeFModel*     MeFAssetLookupModel(MeFAsset* Asset, const char* Name);
MeFPart*      MeFAssetLookupPart(MeFAsset* Asset, const char* Name);
void          MeFAssetSetGraphic(MeFAsset* Asset, const char* Graphic);
void          MeFAssetSetRefPart(MeFAsset* Asset, const char* RefPart);
void          MeFAssetSetLengthScale(MeFAsset* Asset, FLOAT Scale);

MeFGeometry*  MeFGeometryCreate(const char* Name);
void          MeFGeometryInsertPrimitive(MeFGeometry* Geometry, MeFPrimitive* Primitive);
void          MeFGeometrySetScale(MeFGeometry* Geometry, FLOAT Scale);
void          MeFGeometrySetGraphicOffset(MeFGeometry* Geometry, FLOAT X, FLOAT Y, FLOAT Z);

MeFPrimitive* MeFPrimitiveCreate(const char* Name, INT Type);
void          MeFPrimitiveSetRadius(MeFPrimitive* Primitive, FLOAT Radius);
void          MeFPrimitiveSetDims(MeFPrimitive* Primitive, FLOAT X, FLOAT Y, FLOAT Z);
void          MeFPrimitiveAddVertex(MeFPrimitive* Primitive, const FLOAT* Vertex);
void          MeFPrimitiveSetTM(MeFPrimitive* Primitive, const FLOAT* TM);

MeFModel*     MeFModelCreate(const char* Name, INT Type);
void          MeFModelSetMassOffset(MeFModel* Model, const FLOAT* Offset);
void          MeFModelSetDensity(MeFModel* Model, FLOAT Density);
void          MeFModelSetInertiaTensor(MeFModel* Model, const FLOAT* Inertia);
void          MeFModelSetAngularDamping(MeFModel* Model, FLOAT Damping);
void          MeFModelSetFastSpinAxis(MeFModel* Model, FLOAT X, FLOAT Y, FLOAT Z);
void          MeFModelSetUseFastSpinAxis(MeFModel* Model, INT Use);
void          MeFModelSetGeometry(MeFModel* Model, MeFGeometry* Geometry);

MeFPart*      MeFPartCreate(const char* Name, MeFModel* Model, const FLOAT* TM);
void          MeFPartSetGraphic(MeFPart* Part, const char* Graphic);
void          MeFPartSetParent(MeFPart* Part, const char* Parent);
void          MeFPartSetGraphicOffset(MeFPart* Part, FLOAT X, FLOAT Y, FLOAT Z);
void          MeFPartSetCollision(MeFPart* Part1, MeFPart* Part2, UBOOL Enable);

MeFJoint*     MeFJointCreate(const char* Name, INT Type);
void          MeFJointSetReal(MeFJoint* Joint, INT Property, FLOAT Value);
void          MeFJointSetInt(MeFJoint* Joint, INT Property, INT Value);
void          MeFJointSetEnum(MeFJoint* Joint, INT Property, INT Value);
void          MeFJointSetPosition(MeFJoint* Joint, INT Body, FLOAT X, FLOAT Y, FLOAT Z);
void          MeFJointSetPrimaryAxis(MeFJoint* Joint, INT Body, FLOAT X, FLOAT Y, FLOAT Z);
void          MeFJointSetOrthogonalAxis(MeFJoint* Joint, INT Body, FLOAT X, FLOAT Y, FLOAT Z);
void          MeFJointSetPart(MeFJoint* Joint, const char* Part, INT Body);

// one store each; the xbox shares each between two types whose fields sit at the same offset
void          MeFAssetSetScale(MeFAsset* Asset, FLOAT Scale);
void          MeFModelSetLinearDamping(MeFModel* Model, FLOAT Damping);
void          MeFAssetSetMassScale(MeFAsset* Asset, FLOAT Scale);
void          MeFPartSetScale(MeFPart* Part, FLOAT Scale);
void          MeFModelSetMass(MeFModel* Model, FLOAT Mass);
void          MeFPrimitiveSetHeight(MeFPrimitive* Primitive, FLOAT Height);
void          MeFGeometrySetGraphic(MeFGeometry* Geometry, const char* Graphic);

void          MeStrSet(char** Field, const char* Str);

struct MeAssetDBNode
{
    MeAssetDBNode* Next;
    MeFAsset*      Asset;
    MeAssetDBNode* Prev;
};

// assets kept in order of their ids
struct MeAssetDB
{
    MeAssetDBNode* Assets;
    INT            Count;
};

MeAssetDB* MeAssetDBCreate();
void       MeAssetDBDestroy(MeAssetDB* DB);
void       MeAssetDBInsertAsset(MeAssetDB* DB, MeFAsset* Asset);
void       MeAssetDBRemoveAsset(MeFAsset* Asset);
INT        MeAssetDBGetAssetCount(MeAssetDB* DB);

// turns assets into collision and dynamics objects
struct MeAssetFactory
{
    McdFramework* Framework;
    // geometry made from assets, shared by name ("asset::geometry" and "asset::geometry::primitive")
    MeHash*       GeometryByName;
    MeHash*       NameByGeometry;
    McdGeometry*  NullGeometry;
};

MeAssetFactory* MeAssetFactoryCreate(McdFramework* Framework);
void            MeAssetFactoryDestroy(MeAssetFactory* Factory);
INT             MeAssetFactoryGetGeometryCount(MeAssetFactory* Factory);
// the collision geometry of an asset's geometry: an aggregate of its primitives
McdGeometry*    McdGMCreateGeometry(MeAssetFactory* Factory, MeFGeometry* Geometry, const char* AssetId);
void            McdGMDestroyGeometry(MeAssetFactory* Factory, McdGeometry* Geometry);

// walks one of an asset's lists
typedef MeFAssetNode* MeFAssetIterator;

void*        MeFAssetIteratorGetNext(MeFAssetIterator* It);
void         MeFAssetGetGeometryIterator(MeFAsset* Asset, MeFAssetIterator* It);
void         MeFAssetGetJointIterator(MeFAsset* Asset, MeFAssetIterator* It);
void         MeFAssetGetPartIterator(MeFAsset* Asset, MeFAssetIterator* It);
void         MeFPartEnableAllCollisions(struct MeFPart* Part);
INT          MeFAssetGetPartCount(MeFAsset* Asset);
INT          MeFAssetGetJointCount(MeFAsset* Asset);
void         MeFAssetGetPartsSortedByName(MeFAsset* Asset, MeFPart** Parts);
const char*  MeFAssetGetId(MeFAsset* Asset);
MeFAsset*    MeAssetDBLookupAsset(MeAssetDB* DB, const char* Id);
MeFModel*    MeFPartGetModel(MeFPart* Part);
FLOAT*       MeFPartGetTransformPtr(MeFPart* Part);
UBOOL        MeFPartIsCollisionEnabled(MeFPart* Part1, MeFPart* Part2);
MeFGeometry* MeFModelGetGeometry(MeFModel* Model);
void         MeFModelGetInertiaTensor(MeFModel* Model, FLOAT* Inertia);
MeFPart*     MeFJointGetPart(MeFJoint* Joint, INT Body);
INT          MeFJointGetType(MeFJoint* Joint);
void         MeFJointGetPosition(MeFJoint* Joint, INT Body, FLOAT* Pos);
void         MeFJointGetPrimaryAxis(MeFJoint* Joint, INT Body, FLOAT* Axis);
void         MeFJointGetOrthogonalAxis(MeFJoint* Joint, INT Body, FLOAT* Axis);
UBOOL        MeFJointGetReal(MeFJoint* Joint, INT Property, FLOAT* Value);
UBOOL        MeFJointGetInt(MeFJoint* Joint, INT Property, INT* Value);
UBOOL        MeFJointGetEnum(MeFJoint* Joint, INT Property, INT* Value);

struct MeAssetDBXMLInput
{
    MeAssetDB* DB;
    void*      Unknown4;
};

MeAssetDBXMLInput* MeAssetDBXMLInputCreate(MeAssetDB* DB, void* Unknown);
UBOOL              MeAssetDBXMLInputRead(MeAssetDBXMLInput* Input, MeFile* File);
void               MeAssetDBXMLInputDestroy(MeAssetDBXMLInput* Input);

// 0x004322c4. how assets are read from and written to xml.
struct MeAssetDBXMLFormat
{
    INT            Unknown0;
    INT            Unknown4;
    const char*    Version;
    MeXMLElementFn ReadKarma;
    MeFAsset*      (*CreateAsset)(MeAssetDB* DB, void* Unknown, MeXMLNode* Node);
    INT            (*WriteAsset)(MeXMLOutput* Output, MeFAsset* Asset, INT Depth);
};

extern MeAssetDBXMLFormat MeAssetDBXML;

// ---------------------------------------------------------------------------------------------- xml asset elements

// what PRIMITIVE reads. a sphere uses the radius, a box the dimensions, a cylinder the radius and height.
struct MeXMLPrimitive
{
    FLOAT  Dims[3];
    INT    VertexCount;
    FLOAT* Vertices;
    INT    VertexCapacity;
    FLOAT  Vertex[3];
    FLOAT  TM[16];
};

// what DYNAMICS reads
struct MeXMLDynamics
{
    FLOAT MassOffset[3];
    FLOAT Mass;
    FLOAT Density;
    FLOAT Inertia[6];
    FLOAT LinearDamping;
    FLOAT AngularDamping;
    FLOAT FastSpin[3];
    INT   UseFastSpin;
};

// what PART reads
struct MeXMLPart
{
    FLOAT TM[16];
};

// what JOINT reads. many tags share a field, depending on the joint type.
struct MeXMLJoint
{
    FLOAT Pos1[3];
    FLOAT Pos2[3];
    FLOAT PrimaryAxis1[3];
    FLOAT PrimaryAxis2[3];
    FLOAT OrthogonalAxis1[3];
    FLOAT OrthogonalAxis2[3];
    FLOAT Unknown48;
    FLOAT Unknown4C;
    FLOAT Unknown50;
    FLOAT Unknown54;
    FLOAT Unknown58;
    FLOAT Unknown5C;
    FLOAT Unknown60[3];
    FLOAT Unknown6C;
    FLOAT Unknown70;
    FLOAT Unknown74;
    FLOAT Unknown78[3];
    INT   Limited;
    INT   Motorized;
    FLOAT Unknown8C;
    FLOAT Unknown90;
    FLOAT Unknown94;
    FLOAT Unknown98;
    FLOAT Unknown9C;
    FLOAT UnknownA0;
    FLOAT UnknownA4;
    FLOAT UnknownA8;
    FLOAT UnknownAC;
    INT   ConeType;
    INT   TwistType;
    INT   UnknownB8;
};

// the tree node types the reader makes
enum EMeXMLNodeType
{
    MEXML_Root        = 0,
    MEXML_Geometry    = 1,
    MEXML_Primitive   = 2,
    MEXML_Model       = 3,
    MEXML_Dynamics    = 4,
    MEXML_Joint       = 5,
    MEXML_Asset       = 6,
    MEXML_Part        = 7,
    MEXML_NoCollision = 8,
};

INT MeAssetDBXMLReadKarma(MeXMLElement* Element, void* Context);

// ---------------------------------------------------------------------------------------------- math

// 0x0018c8f0. Out is A followed by B, for transforms whose last column is 0, 0, 0, 1.
void MeMatrix4TMCompose(FLOAT* Out, const FLOAT* A, const FLOAT* B);
// Out is A followed by B for any 4x4 matrices
void MeMatrix4MultiplyMatrix(FLOAT* Out, const FLOAT* A, const FLOAT* B);
// qsort with equal elements in the order the pc's runtime leaves them (name invented)
void MeSort(void* Base, INT Count, INT Width, INT (*Compare)(const void*, const void*));
void MultiplyMatrix3(const FLOAT* A, const FLOAT* B, FLOAT* Result);
void MeMatrix4TMTransform(FLOAT* Out, const FLOAT* TM, const FLOAT* V);
void MeMatrix4TMInverseTransform(FLOAT* Out, const FLOAT* TM, const FLOAT* V);
void MeMatrix4TMRotate(FLOAT* Out, const FLOAT* TM, const FLOAT* V);
// scales V to unit length and returns the old length; a zero vector becomes 1, 0, 0
FLOAT MeVector3Normalize(FLOAT* V);
// two unit vectors at right angles to N and each other
void MeVector3PlaneSpace(const FLOAT* N, FLOAT* P, FLOAT* Q, UBOOL StoreFirst = 0);
// the axis (0 to 2) the vector is longest along
INT  MeVector3MaxAbsAxis(const FLOAT* V);
// the rotation of TM as a quaternion, w first
void MeQuaternionFromTM(FLOAT* Q, const FLOAT* TM);
// sets the rotation of TM from a unit quaternion, w first
void MeQuaternionToTM(FLOAT* TM, const FLOAT* Q);
// turns Q about the unit Axis by Angle (name invented)
void MeQuaternionFiniteRotation(FLOAT* Q, const FLOAT* Axis, FLOAT Angle);

// ---------------------------------------------------------------------------------------------- dictionaries

// a red-black tree of keys and data, in the layout of kazlib's dict
struct MeDictNode
{
    MeDictNode* Left;
    MeDictNode* Right;
    MeDictNode* Parent;
    INT         Color;
    const void* Key;
    void*       Data;
};

struct MeDict
{
    // the sentinel every leaf points at
    MeDictNode  Nil;
    DWORD       NodeCount;
    DWORD       MaxCount;
    INT         (*Compare)(const void* A, const void* B);
    MeDictNode* (*AllocNode)(void* Context);
    void        (*FreeNode)(MeDictNode* Node, void* Context);
    void*       Context;
    UBOOL       AllowDupes;
};

void MeDictInit(MeDict* Dict, DWORD MaxCount, INT (*Compare)(const void* A, const void* B));
void MeDictAllowDupes(MeDict* Dict);
void MeDictNodeInit(MeDictNode* Node, void* Data);
// null AllocNode or FreeNode picks the default, which uses MeMemory
void MeDictSetAllocator(MeDict* Dict, MeDictNode* (*AllocNode)(void* Context), void (*FreeNode)(MeDictNode* Node, void* Context),
    void* Context);
MeDictNode* MeDictLookup(MeDict* Dict, const void* Key);
void MeDictInsert(MeDict* Dict, MeDictNode* Node, const void* Key);
MeDictNode* MeDictDelete(MeDict* Dict, MeDictNode* Node);
MeDictNode* MeDictFirst(MeDict* Dict);
MeDictNode* MeDictNext(MeDict* Dict, MeDictNode* Node);
// 0x00184e90. orders keys by their value.
INT  MeDictCompareKeys(const void* A, const void* B);

// a block of memory that grows as needed
struct MeChunk
{
    void* Data;
    INT   Size;
    // the largest size asked for
    INT   MaxSize;
    INT   Alignment;
    // 2 frees the memory each time it is put back
    INT   Unknown10;
    UBOOL InUse;
};

void  MeChunkInit(MeChunk* Chunk, INT Alignment);
void  MeChunkTerm(MeChunk* Chunk);
void* MeChunkGetMem(MeChunk* Chunk, INT Size);
void  MeChunkPutMem(MeChunk* Chunk, void* Mem);

// ---------------------------------------------------------------------------------------------- dynamics

// how two touching surfaces behave
struct MdtContactParams
{
    // 0 no friction, 1 friction in one direction, 2 in both
    INT   Type;
    // 0 box friction, 1 friction scaled by the normal force
    INT   PrimaryFrictionModel;
    INT   SecondaryFrictionModel;
    // 2 is set while the contact bounces, 4 while it is soft, 8 adhesive, 0x10 and 0x20 with each slip, 0x100 with a contact velocity
    DWORD Options;
    FLOAT Restitution;
    FLOAT VelocityThreshold;
    FLOAT Softness;
    FLOAT MaxAdhesiveForce;
    // per friction direction: the force limit, the coefficient used by friction model 1, and the slip
    FLOAT PrimaryFriction;
    FLOAT PrimaryFrictionCoefficient;
    FLOAT PrimarySlip;
    FLOAT SecondaryFriction;
    FLOAT SecondaryFrictionCoefficient;
    FLOAT SecondarySlip;
    FLOAT Unknown38;
    FLOAT Unknown3C;
    INT   Unknown40;
    INT   Unknown44;
};

void MdtContactParamsReset(MdtContactParams* Params);
void MdtContactParamsSetType(MdtContactParams* Params, INT Type);
void MdtContactParamsSetFrictionModel(MdtContactParams* Params, INT Model);
void MdtContactParamsSetRestitution(MdtContactParams* Params, FLOAT Restitution);
void MdtContactParamsSetSoftness(MdtContactParams* Params, FLOAT Softness);
void MdtContactParamsSetFriction(MdtContactParams* Params, FLOAT Friction);
void MdtContactParamsSetFrictionCoefficient(MdtContactParams* Params, FLOAT Coefficient);
void MdtContactParamsSetMaxAdhesiveForce(MdtContactParams* Params, FLOAT Force);
void MdtContactParamsSetPrimarySlip(MdtContactParams* Params, FLOAT Slip);
void MdtContactParamsSetSecondarySlip(MdtContactParams* Params, FLOAT Slip);
void MdtContactParamsSetSlip(MdtContactParams* Params, FLOAT Slip);

// the solver's settings (the first four names are from Karma's input dump; the rest are invented)
struct MdtKeaParameters
{
    FLOAT       StepSize;
    FLOAT       Epsilon;
    FLOAT       Gamma;
    INT         MaxIterations;
    // how far past zero a clamped row's velocity may go before the row is freed
    FLOAT       Tolerance;
    // the solver's scratch memory for one partition
    void*       MemoryPool;
    INT         MemoryPoolSize;
    INT         Unknown1C;
    // writes the solver's input to DumpFile when DumpFrame equals Frame
    UBOOL       DumpInput;
    const char* DumpFile;
    INT         Unknown28;
    INT         Unknown2C;
    // also marks each partition in the dump
    UBOOL       DumpPartitions;
    INT         Unknown34;
    INT         Unknown38;
    INT         Unknown3C;
    INT         DumpFrame;
    INT         Frame;
    INT         Unknown48;
};

typedef void (*MdtBodyCB)(void* Body);

// the dynamics of a level. its bodies and constraints come from fixed pools.
struct MdtWorld
{
    MeDict      Bodies;
    // the constraints that are enabled
    MeDict      EnabledConstraints;
    // the bodies that are enabled
    MeDict      EnabledBodies;
    MeChunk     Unknown9C;
    INT         MaxBodies;
    INT         BodyCount;
    INT         EnabledBodyCount;
    MePool      BodyPool;
    MeChunk     UnknownDC;
    INT         MaxConstraints;
    INT         EnabledConstraintCount;
    MePool      ConstraintPool;
    INT         Unknown118[7];
    MeChunk     Unknown134;
    MeChunk     Unknown14C;
    FLOAT       Gravity[3];
    INT         Unknown170;
    // when set, each step counts its partitions by blocks of four rows (names invented)
    INT*        RowHistogram;
    INT         RowHistogramSize;
    FLOAT       LengthScale;
    FLOAT       MassScale;
    // mass over length cubed
    FLOAT       DensityScale;
    FLOAT       Gamma;
    // the shortest step safe time may cut a partition's step to (name invented)
    FLOAT       MinSafeTime;
    UBOOL       AutoDisable;
    FLOAT       AutoDisableVelocityThreshold;
    FLOAT       AutoDisableAngularVelocityThreshold;
    FLOAT       AutoDisableAccelerationThreshold;
    FLOAT       AutoDisableAngularAccelerationThreshold;
    FLOAT       AutoDisableAliveWindow;
    // a partition with more rows than this is split up (name invented)
    INT         MaxPartitionRows;
    // how the splitter ranks a partition's constraints, highest first: a contact group, one with the world, each
    // row, the mean penetration and normal speed of its contacts, and having a body that is awake. below the
    // friction share of contacts it drops frictionless contacts before friction. (names invented)
    FLOAT       SplitFrictionShare;
    FLOAT       SplitGroupPriority;
    FLOAT       SplitWorldPriority;
    FLOAT       SplitRowPriority;
    FLOAT       SplitPenetrationPriority;
    FLOAT       SplitVelocityPriority;
    FLOAT       SplitAwakePriority;
    INT         Unknown1C8;
    MdtBodyCB   BodyEnableCB;
    MdtBodyCB   BodyDisableCB;
    // called with a contact group when it is destroyed
    void        (*ContactGroupDestroyCB)(struct MdtContactGroup* Group);
    const char* Unknown1D8;
    MdtKeaParameters KeaParameters;
    // called when a step fails
    void        (*SimErrorCallBack)(struct MdtKeaConstraints* Constraints, struct MdtBody* const* Bodies, INT Count);
    UBOOL       Unknown22C;
    INT         Unknown230;
};

MdtWorld* MdtWorldCreate(INT MaxBodies, INT MaxConstraints, FLOAT LengthScale, FLOAT MassScale);
void MdtWorldDestroy(MdtWorld* World);
INT MdtWorldGetTotalBodies(MdtWorld* World);
INT MdtWorldGetEnabledBodies(MdtWorld* World);
INT MdtWorldGetTotalConstraints(MdtWorld* World);
INT MdtWorldGetEnabledConstraints(MdtWorld* World);
struct MdtBody* MdtWorldGetFirstBody(MdtWorld* World);
void MdtWorldForAllConstraints(MdtWorld* World, void (*Fn)(struct MdtConstraint* Constraint, void* Context), void* Context);
void MdtWorldSetEpsilon(MdtWorld* World, FLOAT Epsilon);
FLOAT MdtWorldGetEpsilon(MdtWorld* World);
void MdtWorldSetAutoDisable(MdtWorld* World, UBOOL AutoDisable);
void MdtWorldSetAutoDisableVelocityThreshold(MdtWorld* World, FLOAT Threshold);
void MdtWorldSetAutoDisableAngularVelocityThreshold(MdtWorld* World, FLOAT Threshold);
void MdtWorldSetAutoDisableAccelerationThreshold(MdtWorld* World, FLOAT Threshold);
void MdtWorldSetAutoDisableAngularAccelerationThreshold(MdtWorld* World, FLOAT Threshold);
void MdtWorldSetAutoDisableAliveWindow(MdtWorld* World, FLOAT Time);
void MdtWorldSetUnknown22C(MdtWorld* World, UBOOL Value);
void MdtWorldSetGamma(MdtWorld* World, FLOAT Gamma);

struct McdModel;

// a rigid body. bodies come from the world's body pool.
struct MdtBody
{
    // 100 while in use, -1 once destroyed
    INT          Tag;
    INT          Unknown4;
    FLOAT        InvMass;
    // 1 uses the fast spin axis, 2 marks a body with constraints for the solver, 4 uses the full inertia tensor
    // (bKNonSphericalInertia; without it the solver uses the largest diagonal entry), 8 adds the gyroscopic torque
    DWORD        Flags;
    // the force and torque to apply this step (names from Karma's input dump)
    FLOAT        Force[4];
    FLOAT        Torque[4];
    // rows of three with a pad
    FLOAT        InvInertia[3][4];
    FLOAT        Inertia[3][4];
    // a model following the body reads these through its velocity pointers
    FLOAT        LinearVelocity[4];
    FLOAT        AngularVelocity[4];
    FLOAT        Quaternion[4];
    // the last step's accelerations (names invented)
    FLOAT        Acceleration[4];
    FLOAT        AngularAcceleration[4];
    FLOAT        FastSpinAxis[4];
    // the transform of the center of mass
    FLOAT        ComTM[16];
    FLOAT        TM[16];
    // impulses added since the last step (names invented)
    FLOAT        Impulse[4];
    FLOAT        AngularImpulse[4];
    // where the center of mass sits in the body's frame
    FLOAT        ComOffset[3];
    UBOOL        HasComOffset;
    // set when an impulse is added
    UBOOL        HasImpulse;
    MdtWorld*    World;
    INT          Key;
    // in the world's body dictionary
    MeDictNode   WorldNode;
    // in the world's enabled body dictionary while enabled
    MeDictNode   EnabledNode;
    void*        UserData;
    INT          Unknown1E0;
    INT          Unknown1E4;
    INT          Unknown1E8;
    // 1 while enabled
    DWORD        EnabledFlags;
    FLOAT        Mass;
    FLOAT        LinearDamping;
    FLOAT        AngularDamping;
    // the constraints on this body
    MeDict       Constraints;
    // the time the body has been stepped since it was last enabled or disabled (name invented)
    FLOAT        AliveTime;
    McdModel*    Model;
    FLOAT        Unknown238;
    // the group the partition splitter put the body in (name invented)
    INT          SplitGroup;
};

MdtBody* MdtBodyCreate(MdtWorld* World);
void     MdtBodyReset(MdtBody* Body);
void     MdtBodyDestroy(MdtBody* Body);
void     MdtBodyEnable(MdtBody* Body);
void     MdtBodyGetCenterOfMassPosition(MdtBody* Body, FLOAT* Position);
void     MdtBodyDisable(MdtBody* Body);
UBOOL    MdtBodyIsEnabled(MdtBody* Body);
void     MdtBodySetTransform(MdtBody* Body, const FLOAT* TM);
void     MdtBodyGetTransform(MdtBody* Body, FLOAT* TM);
FLOAT*   MdtBodyGetTransformPtr(MdtBody* Body);
FLOAT*   MdtBodyGetLinearVelocityPtr(MdtBody* Body);
FLOAT*   MdtBodyGetAngularVelocityPtr(MdtBody* Body);
void     MdtBodySetMass(MdtBody* Body, FLOAT Mass);
void     MdtBodySetInertiaTensor(MdtBody* Body, const FLOAT* Inertia);
void     MdtBodySetInertiaTensorEngine(MdtBody* Body, const FLOAT* Inertia);
void     MdtBodyGetInertiaTensor(MdtBody* Body, FLOAT* Inertia);
void     MdtBodySetCenterOfMassRelativePosition(MdtBody* Body, const FLOAT* Pos);
void     MdtBodySetLinearVelocityDamping(MdtBody* Body, FLOAT Damping);
void     MdtBodySetAngularVelocityDamping(MdtBody* Body, FLOAT Damping);
void     MdtBodySetFastSpinAxis(MdtBody* Body, FLOAT X, FLOAT Y, FLOAT Z);
void     MdtBodyGetPosition(MdtBody* Body, FLOAT* Pos);
void     MdtBodyGetLinearVelocity(MdtBody* Body, FLOAT* Velocity);
void     MdtBodyGetAngularVelocity(MdtBody* Body, FLOAT* Velocity);
void     MdtBodyGetQuaternion(MdtBody* Body, FLOAT* Q);
void     MdtBodyAddImpulseAtPosition(MdtBody* Body, FLOAT X, FLOAT Y, FLOAT Z, FLOAT PX, FLOAT PY, FLOAT PZ);
void     MdtBodyGetVelocityAtPoint(MdtBody* Body, const FLOAT* Point, FLOAT* Velocity);
void     MdtBodySetPosition(MdtBody* Body, FLOAT X, FLOAT Y, FLOAT Z);
void     MdtBodySetQuaternion(MdtBody* Body, FLOAT W, FLOAT X, FLOAT Y, FLOAT Z);
void     MdtBodySetLinearVelocity(MdtBody* Body, FLOAT X, FLOAT Y, FLOAT Z);
FLOAT    MdtBodyGetMass(MdtBody* Body);
void     MdtBodyAddForce(MdtBody* Body, FLOAT X, FLOAT Y, FLOAT Z);
void     MdtBodyAddTorque(MdtBody* Body, FLOAT X, FLOAT Y, FLOAT Z);
void     MdtBodyAddImpulse(MdtBody* Body, FLOAT X, FLOAT Y, FLOAT Z);
void     MdtBodySetAngularVelocity(MdtBody* Body, FLOAT X, FLOAT Y, FLOAT Z);
void     MdtBodySetFlag4(MdtBody* Body);
void     MdtBodyClearFlag4(MdtBody* Body);
MdtWorld* MdtBodyGetWorld(MdtBody* Body);
void     MdtBodySetFlag8(MdtBody* Body);
void     MdtBodyClearFlag8(MdtBody* Body);
void     MdtBodyForAllConstraints(MdtBody* Body, void (*Fn)(struct MdtConstraint* Constraint, void* Context), void* Context);

// world to body frame conversions. a null body is the world frame.
void MdtConvertVector(MdtBody* From, const FLOAT* V, MdtBody* To, FLOAT* Out);
void MdtConvertPositionVector(MdtBody* From, const FLOAT* V, MdtBody* To, FLOAT* Out);
// moves a point between frames, ignoring the centers of mass
void MdtConvertPoint(MdtBody* From, const FLOAT* V, MdtBody* To, FLOAT* Out);

// what every constraint starts with. the type decides what follows.
struct MdtConstraint;

// the solver's input: each constraint's rows of jacobian with their targets and limits. names from Karma's input dump.
struct MdtKeaConstraints
{
    INT    NumPartitions;
    INT    MaxPartitions;
    INT*   NumRowsExcPaddingPartition;
    INT*   NumRowsIncPaddingPartition;
    INT*   NumConstraintsPartition;
    // the next constraint's first row in Jstore
    INT    NumRowsIncPadding;
    // the next constraint's first entry in the per row arrays
    INT    NumRowsExcPadding;
    INT    MaxRowsIncPadding;
    INT    Unknown20;
    INT    NumConstraints;
    INT    MaxConstraints;
    // blocks of four rows: each of a row's 12 entries (body 1 linear and angular, then body 2) holds the four rows'
    // values side by side
    FLOAT* Jstore;
    // per row: the error to remove, the velocity to reach, the force limits, and the slip and softness
    FLOAT* Xi;
    FLOAT* C;
    FLOAT* Lo;
    FLOAT* Hi;
    // per row: the force the solver found (name invented)
    FLOAT* Lambda;
    // four vectors per constraint, cleared as it is added (name invented)
    FLOAT* Forces;
    FLOAT* SlipFactor;
    FLOAT* XGamma;
    // per constraint: its row count, its first row, and its two body slots
    INT*   Jsize;
    INT*   Jofs;
    INT*   Jbody;
};

struct MdtConstraint
{
    MdtWorld*   World;
    INT         Key;
    // in the world's enabled constraint dictionary while enabled
    MeDictNode  WorldNode;
    // in each body's constraint dictionary while enabled
    MeDictNode  BodyNode[2];
    // the KConstraint actor that made it, if any
    void*       UserData;
    MdtBody*    Body[2];
    // 1 while enabled
    DWORD       Flags;
    // adds the constraint's rows for the solver. Transforms holds a 4x4 transform per body slot; the bodies' heads
    // are the solver's body records.
    void        (*AddRows)(MdtKeaConstraints* Constraints, MdtConstraint* Constraint, const FLOAT* Transforms,
                    struct MdtBody* const* Bodies, const MdtKeaParameters* Parameters);
    INT         MaxRows;
    // the force and torque the solver applied to each body last step
    FLOAT       Force[2][4];
    FLOAT       Torque[2][4];
    void        (*SetBodies)(MdtConstraint* Constraint, MdtBody* Body1, MdtBody* Body2);
    void        (*SetAxis)(MdtConstraint* Constraint, FLOAT X, FLOAT Y, FLOAT Z);
    // 0 ball and socket, 1 hinge, 5 has a world callback when destroyed, 6 fixed path, 7 rpro, 9 skeletal,
    // 12 angular, 15 cone limit
    INT         Type;
    // each body's slot in the step's body list, -1 for the world
    INT         BodyIndex[2];
    // a frame for each body in that body's own frame: primary, orthogonal and their cross, then the position
    struct
    {
        FLOAT   Primary[4];
        FLOAT   Orthogonal[4];
        FLOAT   Third[4];
        FLOAT   Pos[4];
    }           Frame[2];
    FLOAT       Unknown13C[3];
    FLOAT       Unknown148[3];
    // while a partition is split: the group the constraint went to, the rows it was given and its rank (names invented)
    INT         SplitGroup;
    INT         SplitRows;
    FLOAT       SplitPriority;
};

// one end of a limit
struct MdtSingleLimit
{
    FLOAT Stop;
    FLOAT Stiffness;
    FLOAT Damping;
    FLOAT Restitution;
};

// limits and a motor along one degree of freedom
struct MdtLimit
{
    UBOOL          Limited;
    // the limit has something to do: limited, motorized or Unknown1C
    UBOOL          Active;
    // set once PositionOffset has taken the first position; KInitSkeletonKarma sets it on every hinge (names invented)
    UBOOL          OffsetSet;
    // set while a stop's bounce is too small to use, so the stop holds the overshoot instead
    UBOOL          UnknownC;
    // how far past a stop the position is, 0 within them
    FLOAT          Overshoot;
    FLOAT          Position;
    // the position Unknown1C holds the joint at
    FLOAT          Unknown18;
    UBOOL          Unknown1C;
    FLOAT          PreviousPosition;
    // added to the position before it is tested against the stops
    FLOAT          PositionOffset;
    FLOAT          Velocity;
    // a stop at least this stiff is rigid, with restitution; a softer one is a spring
    FLOAT          StiffnessThreshold;
    MdtSingleLimit Lower;
    MdtSingleLimit Upper;
    UBOOL          Motorized;
    FLOAT          DesiredVelocity;
    FLOAT          MaxForce;
};

void            MdtLimitReset(MdtLimit* Limit);
MdtSingleLimit* MdtLimitGetLowerLimit(MdtLimit* Limit);
MdtSingleLimit* MdtLimitGetUpperLimit(MdtLimit* Limit);
void            MdtLimitSetLimited(MdtLimit* Limit, UBOOL Limited);
void            MdtLimitSetLimitedForceMotor(MdtLimit* Limit, FLOAT DesiredVelocity, FLOAT MaxForce);
void            MdtLimitActivateMotor(MdtLimit* Limit, UBOOL Motorized);
// the position plus the offset
FLOAT           MdtLimitGetPosition(MdtLimit* Limit);
// sets Active, kept on while anything still needs it (name invented)
void            MdtLimitActivate(MdtLimit* Limit, UBOOL Active);
// a motor towards Position: full speed outside Gap, slowing in proportion inside it (name invented)
void            MdtLimitDriveToPosition(MdtLimit* Limit, FLOAT Position, FLOAT Gap, FLOAT MaxVelocity, FLOAT MaxForce);
void            MdtSingleLimitSetStop(MdtSingleLimit* Limit, FLOAT Stop);
FLOAT           MdtSingleLimitGetStop(MdtSingleLimit* Limit);
void            MdtSingleLimitSetStiffness(MdtSingleLimit* Limit, FLOAT Stiffness);
void            MdtSingleLimitSetDamping(MdtSingleLimit* Limit, FLOAT Damping);

struct MdtBSJoint
{
    MdtConstraint Base;
};

struct MdtHinge
{
    MdtConstraint Base;
    MdtLimit      Limit;
};

// a wheel on body 1 (type 3; names invented): it stays on body 2's steering axis (body 2's frame primary axis, the
// wheel's spin axis being its orthogonal one) on a spring between two limits, and can be steered, locked straight and
// driven
struct MdtCarWheel
{
    MdtConstraint Base;
    FLOAT         SuspensionStiffness;
    FLOAT         SuspensionDamping;
    FLOAT         SteeringVelocity;
    FLOAT         SteeringMaxForce;
    FLOAT         DriveVelocity;
    FLOAT         DriveMaxForce;
    UBOOL         bSteeringLocked;
    FLOAT         SuspensionHigh;
    FLOAT         SuspensionLow;
    FLOAT         SuspensionReference;
    FLOAT         SuspensionSoftness;
};

// slides along the primary axis without turning (type 2), with a limit and motor along it
struct MdtPrismatic
{
    MdtConstraint Base;
    MdtLimit      Limit;
};

// keeps a point on a path that moves; only the velocities are known
struct MdtFixedPath
{
    MdtConstraint Base;
    FLOAT         Unknown160[6];
    // each body's path point velocity
    FLOAT         Velocity[2][3];
};

// keeps the bodies' relative orientation (type 12); reset to 0, FLT_MAX, FLT_MAX
struct MdtAngular3
{
    MdtConstraint Base;
    // whether the body may turn, and how stiffly it is held when it may (names invented)
    UBOOL         bRotationEnabled;
    FLOAT         Stiffness;
    FLOAT         Damping;
};

// keeps the primary axes within a cone (type 15); reset to pi, -1, FLT_MAX, FLT_MAX
struct MdtConeLimit
{
    MdtConstraint Base;
    // the cone's half angle and its cosine, and the spring that holds the axes inside it (names invented)
    FLOAT         ConeAngle;
    FLOAT         CosConeAngle;
    FLOAT         Stiffness;
    FLOAT         Damping;
};

// drives the bodies to a relative position and orientation (type 7). what the fields hold is not known yet;
// the reset sets the ones at 0x160, 0x174 and 0x1a4 to 1, the six from 0x1c0 to FLT_MAX and the rest it touches to 0.
struct MdtRPROJoint
{
    MdtConstraint Base;
    // rotations (w first) applied to each body's orientation when their flags are set (names invented)
    FLOAT         Rotation1[4];
    UBOOL         bRotation1;
    FLOAT         Rotation2[4];
    UBOOL         bRotation2;
    FLOAT         Unknown188[3];
    FLOAT         Unknown194;
    FLOAT         Unknown198[3];
    // the relative orientation and angular velocity driven towards
    FLOAT         TargetRotation[4];
    FLOAT         TargetAngularVelocity[3];
    // the force limits of the three angular rows, then the three linear ones; 0 drops the row
    FLOAT         MaxForce[6];
};

// springs along and about body 2's frame axes (type 13; name invented): stiffness and damping for each linear and
// angular axis, and the velocities they drive towards
struct MdtSpring6
{
    MdtConstraint Base;
    FLOAT         LinearStiffness[3];
    FLOAT         LinearDamping[3];
    FLOAT         AngularStiffness[3];
    FLOAT         AngularDamping[3];
    FLOAT         LinearVelocity[3];
    FLOAT         AngularVelocity[3];
};

// a cone around the primary axis with a limited twist
struct MdtSkeletal
{
    MdtConstraint Base;
    INT           Unknown160;
    INT           ConeType;
    INT           TwistType;
    // cosines of the half angles
    FLOAT         CosTwistHalfAngle;
    FLOAT         CosConeHalfAngleX;
    FLOAT         CosConeHalfAngleY;
    FLOAT         TwistStiffness;
    FLOAT         TwistDamping;
    FLOAT         ConeStiffness;
    FLOAT         ConeDamping;
};

struct MdtContactGroup;

// a contact between two bodies (type 4); its group lists it
struct MdtContact
{
    MdtConstraint    Base;
    FLOAT            Position[3];
    FLOAT            Normal[3];
    FLOAT            Penetration;
    FLOAT            Direction[3];
    // the velocity the surfaces move at against each other (name invented)
    FLOAT            Velocity[3];
    MdtContactParams Params;
    MdtContact*      Next;
    MdtContact*      Prev;
    MdtContactGroup* Group;
    FLOAT            Unknown1E8;
};

// the contacts between two bodies (type 5), in a list
struct MdtContactGroup
{
    MdtConstraint Base;
    INT           Count;
    MdtContact*   First;
    MdtContact*   Last;
    // the bodies are in the other order from the pair's models
    UBOOL         Swapped;
    // its contacts' forces along their normals last step (name invented)
    FLOAT         NormalForce;
    struct McdModelPair* Pair;
};

MdtContact*      MdtContactCreate(MdtWorld* World);
void             MdtContactSetNormal(MdtContact* Contact, FLOAT X, FLOAT Y, FLOAT Z);
void             MdtContactSetPosition(MdtContact* Contact, FLOAT X, FLOAT Y, FLOAT Z);
void             MdtContactSetPenetration(MdtContact* Contact, FLOAT Penetration);
void             MdtContactSetParams(MdtContact* Contact, const MdtContactParams* Params);
MdtContactParams* MdtContactGetParams(MdtContact* Contact);
void             MdtContactGetPosition(MdtContact* Contact, FLOAT* Position);
void             MdtContactGetNormal(MdtContact* Contact, FLOAT* Normal);
FLOAT            MdtContactGetPenetration(MdtContact* Contact);
void             MdtContactSetVelocity(MdtContact* Contact, FLOAT X, FLOAT Y, FLOAT Z);
INT              MdtContactGroupGetCount(MdtContactGroup* Group);
MdtContact*      MdtContactGetNext(MdtContact* Contact);
MdtContactGroup* MdtContactGroupCreate(MdtWorld* World);
void             MdtContactGroupReset(MdtContactGroup* Group);
McdModelPair*    MdtContactGroupGetPair(MdtContactGroup* Group);
MdtContact*      MdtContactGroupGetFirstContact(MdtContactGroup* Group);
MdtContact*      MdtContactGroupGetNextContact(MdtContactGroup* Group, MdtContact* Contact);
UBOOL            MdtContactGroupIsSwapped(MdtContactGroup* Group);
void             MdtContactGroupSetPair(MdtContactGroup* Group, struct McdModelPair* Pair);
MdtContact*      MdtContactGroupCreateContact(MdtContactGroup* Group);
void             MdtContactGroupDestroyContact(MdtContactGroup* Group, MdtContact* Contact);
void             MdtContactGroupDestroy(MdtContactGroup* Group);
void             MdtConstraintSetSortKey(MdtConstraint* Constraint, INT Key);

// what the constraint pool hands out; every type fits. the xbox entries are 0x1ec bytes.
union MdtConstraintStorage
{
    MdtBSJoint  BSJoint;
    MdtHinge    Hinge;
    MdtSkeletal Skeletal;
    MdtContact  Contact;
    BYTE        Xbox[0x1ec];
};

void     MdtConstraintReset(MdtConstraint* Constraint);
void     MdtConstraintEnable(MdtConstraint* Constraint);
void     MdtConstraintDisable(MdtConstraint* Constraint);
UBOOL    MdtConstraintIsEnabled(MdtConstraint* Constraint);
void     MdtConstraintDestroy(MdtConstraint* Constraint);
void     MdtConstraintSetBodies(MdtConstraint* Constraint, MdtBody* Body1, MdtBody* Body2);
MdtBody* MdtConstraintGetBody(MdtConstraint* Constraint, INT Index);
void     MdtConstraintBodySetPositionRel(MdtConstraint* Constraint, INT Index, FLOAT X, FLOAT Y, FLOAT Z);
void     MdtConstraintBodySetPosition(MdtConstraint* Constraint, INT Index, FLOAT X, FLOAT Y, FLOAT Z);
void     MdtConstraintBodySetAxesRel(MdtConstraint* Constraint, INT Index, FLOAT PX, FLOAT PY, FLOAT PZ, FLOAT OX, FLOAT OY, FLOAT OZ);
void     MdtConstraintBodySetAxes(MdtConstraint* Constraint, INT Index, FLOAT PX, FLOAT PY, FLOAT PZ, FLOAT OX, FLOAT OY, FLOAT OZ);

MdtBSJoint*  MdtBSJointCreate(MdtWorld* World);
MdtHinge*    MdtHingeCreate(MdtWorld* World);
MdtSkeletal* MdtSkeletalCreate(MdtWorld* World);
MdtBSJoint*  MdtConstraintDCastBSJoint(MdtConstraint* Constraint);
MdtHinge*    MdtConstraintDCastHinge(MdtConstraint* Constraint);
MdtSkeletal* MdtConstraintDCastSkeletal(MdtConstraint* Constraint);
MdtFixedPath* MdtFixedPathCreate(MdtWorld* World);
MdtAngular3*  MdtAngular3Create(MdtWorld* World);
void          MdtAngular3EnableRotation(MdtAngular3* Joint, UBOOL bEnable);
UBOOL         MdtAngular3RotationIsEnabled(MdtAngular3* Joint);
void          MdtAngular3SetStiffness(MdtAngular3* Joint, FLOAT Stiffness);
void          MdtAngular3SetDamping(MdtAngular3* Joint, FLOAT Damping);
MdtConeLimit* MdtConeLimitCreate(MdtWorld* World);
MdtRPROJoint* MdtRPROJointCreate(MdtWorld* World);
MdtFixedPath* MdtConstraintDCastFixedPath(MdtConstraint* Constraint);
MdtConstraint* MdtUniversalCreate(MdtWorld* World);
MdtConstraint* MdtConstraintDCastUniversal(MdtConstraint* Constraint);
MdtRPROJoint* MdtConstraintDCastRPROJoint(MdtConstraint* Constraint);
void          MdtRPROJointSetLinearMaxForce(MdtRPROJoint* Joint, FLOAT X, FLOAT Y, FLOAT Z);
void          MdtRPROJointSetAngularMaxForce(MdtRPROJoint* Joint, FLOAT X, FLOAT Y, FLOAT Z);
MdtConeLimit* MdtConstraintDCastConeLimit(MdtConstraint* Constraint);
void          MdtConeLimitSetConeHalfAngle(MdtConeLimit* Joint, FLOAT Angle);
void          MdtConeLimitSetStiffness(MdtConeLimit* Joint, FLOAT Stiffness);
void          MdtConeLimitSetDamping(MdtConeLimit* Joint, FLOAT Damping);
MdtAngular3*  MdtConstraintDCastAngular3(MdtConstraint* Constraint);
MdtCarWheel*  MdtCarWheelCreate(MdtWorld* World);
MdtCarWheel*  MdtConstraintDCastCarWheel(MdtConstraint* Constraint);
void          MdtCarWheelSetSteeringLock(MdtCarWheel* Wheel, UBOOL bLock);
void          MdtCarWheelSetSuspension(MdtCarWheel* Wheel, FLOAT Stiffness, FLOAT Damping, FLOAT Softness, FLOAT Low, FLOAT High,
                  FLOAT Reference);
MdtPrismatic* MdtPrismaticCreate(MdtWorld* World);
MdtPrismatic* MdtConstraintDCastPrismatic(MdtConstraint* Constraint);
MdtLimit*     MdtPrismaticGetLimit(MdtPrismatic* Joint);
MdtSpring6*   MdtSpring6Create(MdtWorld* World);
MdtSpring6*   MdtConstraintDCastSpring6(MdtConstraint* Constraint);
void          MdtSpring6SetLinearStiffness(MdtSpring6* Joint, INT Axis, FLOAT Stiffness);
void          MdtSpring6SetLinearDamping(MdtSpring6* Joint, INT Axis, FLOAT Damping);
void          MdtSpring6SetAngularStiffness(MdtSpring6* Joint, INT Axis, FLOAT Stiffness);
void          MdtSpring6SetAngularDamping(MdtSpring6* Joint, INT Axis, FLOAT Damping);
void     MdtFixedPathSetVelocity(MdtFixedPath* Joint, INT Index, FLOAT X, FLOAT Y, FLOAT Z);
void     MdtConstraintGetPosition(MdtConstraint* Constraint, FLOAT* Position);
void     MdtConstraintGetForce(MdtConstraint* Constraint, INT Index, FLOAT* Force);
void     MdtConstraintGetTorque(MdtConstraint* Constraint, INT Index, FLOAT* Torque);
MdtConstraint* MdtConstraintDCastContact(MdtConstraint* Constraint);
MdtConstraint* MdtConstraintDCastContactGroup(MdtConstraint* Constraint);
MdtLimit*    MdtHingeGetLimit(MdtHinge* Hinge);
void MdtSkeletalSetConeType(MdtSkeletal* Joint, INT Type);
void MdtSkeletalSetTwistType(MdtSkeletal* Joint, INT Type);
void MdtSkeletalSetConeHalfAngleX(MdtSkeletal* Joint, FLOAT Angle);
void MdtSkeletalSetConeHalfAngleY(MdtSkeletal* Joint, FLOAT Angle);
FLOAT MdtSkeletalGetConeHalfAngleX(MdtSkeletal* Joint);
FLOAT MdtSkeletalGetConeHalfAngleY(MdtSkeletal* Joint);
void MdtSkeletalSetTwistHalfAngle(MdtSkeletal* Joint, FLOAT Angle);
void MdtSkeletalSetConeStiffness(MdtSkeletal* Joint, FLOAT Stiffness);
void MdtSkeletalSetConeDamping(MdtSkeletal* Joint, FLOAT Damping);
void MdtSkeletalSetTwistStiffness(MdtSkeletal* Joint, FLOAT Stiffness);
void MdtSkeletalSetTwistDamping(MdtSkeletal* Joint, FLOAT Damping);

// the bodies and constraints of a world split into groups that move independently
// what one partition holds (names invented): its rows (padded to four), its groups' contacts and its other constraints
struct MdtPartitionInfo
{
    INT RowCount;
    INT ContactCount;
    INT JointCount;
};

void MdtPartitionInfoReset(MdtPartitionInfo* Info);
void MdtPartitionInfoAddConstraint(MdtPartitionInfo* Info, MdtConstraint* Constraint);
INT  MdtConstraintGetRowCount(MdtConstraint* Constraint);
void MdtBodyResetForces(struct MdtBody* Body);
void MdtBodyResetImpulses(struct MdtBody* Body);

struct MdtPartitionOutput
{
    void**            Constraints;
    INT*              ConstraintsStart;
    INT*              ConstraintsSize;
    INT               TotalConstraints;
    INT               MaxConstraints;
    void**            Bodies;
    INT*              BodiesStart;
    INT*              BodiesSize;
    INT               TotalBodies;
    INT               MaxBodies;
    MdtPartitionInfo* Info;
    INT               NumPartitions;
    INT               MaxPartitions;
    // the info of every partition added up
    INT               TotalRows;
    INT               TotalContacts;
    INT               TotalJoints;
};

MdtPartitionOutput* MdtPartitionOutputCreateInChunk(MeChunk* Chunk, INT MaxBodies, INT MaxConstraints);
// the xbox passes these the world's auto disable and split settings (World + 0x190); the port passes the world
void  MdtAutoDisableLastPartition(MdtPartitionOutput* Output, const MdtWorld* World);
void  MdtSplitLastPartition(MdtPartitionOutput* Output, const MdtWorld* World);
UBOOL MdtBodyIsMoving(const MdtBody* Body, const MdtWorld* World);
void  MdtContactGetRelativeVelocity(MdtContact* Contact, FLOAT* Velocity);

// ---------------------------------------------------------------------------------------------- solver

// room in the chunk for the rows of MaxConstraints constraints with MaxRows rows between them
MdtKeaConstraints* MdtKeaConstraintsCreateInChunk(MeChunk* Chunk, INT MaxPartitions, INT MaxConstraints, INT MaxRows);
void MdtKeaConstraintsReset(MdtKeaConstraints* Constraints);
void MdtKeaConstraintsStartPartition(MdtKeaConstraints* Constraints);
void MdtKeaConstraintsEndPartition(MdtKeaConstraints* Constraints);
// the solver's input for partition P: the bodies' transforms and the constraints' rows. returns its row count.
INT  MdtPackPartition(MdtPartitionOutput* Output, INT P, FLOAT StepSize, MdtWorld* World,
         const MdtKeaParameters* Parameters, FLOAT* Transforms, MdtKeaConstraints* Constraints);
// the scratch memory MdtKeaAddConstraintForces needs
INT  MdtKeaMemoryRequired(const INT* NumRowsExcPaddingPartition, INT NumPartitions, INT MaxRows, INT NumBodies);
// solves for the constraint forces and sets each body's accelerations
void MdtKeaAddConstraintForces(MdtKeaConstraints Constraints, MdtBody* const* Bodies, FLOAT* Transforms, INT NumBodies,
         MdtKeaParameters Parameters);
// moves the bodies on by a step of their accelerations
void MdtKeaIntegrateSystem(MdtBody* const* Bodies, FLOAT* Transforms, INT NumBodies, MdtKeaParameters Parameters);
// copies the new transforms back into partition P's bodies
void MdtUnpackBodies(const FLOAT* Transforms, INT P, MdtPartitionOutput* Output);
// copies the solved forces back into partition P's constraints; returns how many force records it read
INT  MdtUnpackForces(const FLOAT* Forces, INT P, MdtPartitionOutput* Output);
// the body's transform from a centre of mass transform
void MdtBodySetComTransform(MdtBody* Body, const FLOAT* ComTM);

// ---------------------------------------------------------------------------------------------- models

// a geometry placed in the world, with the box around it. an aggregate's parts get child instances.
struct McdGeometryInstance
{
    McdGeometry*         Geometry;
    FLOAT*               TM;
    FLOAT                Min[3];
    FLOAT                Max[3];
    // what the bridge picks contact params by
    INT                  Material;
    McdGeometryInstance* Prev;
    McdGeometryInstance* Next;
    McdGeometryInstance* Parent;
    McdGeometryInstance* Child;
};

void McdGeometryInstanceReset(McdGeometryInstance* Instance);
void McdGeometryInstanceSetGeometry(McdGeometryInstance* Instance, McdGeometry* Geometry);
void McdGeometryInstanceSetTransformPtr(McdGeometryInstance* Instance, FLOAT* TM);
void McdGeometryInstanceUpdateAABB(McdGeometryInstance* Instance, void* Unknown1, void* Unknown2);
void McdGeometryInstanceGetAABB(McdGeometryInstance* Instance, FLOAT* Min, FLOAT* Max);
// the geometry's point furthest along Dir, from its type
void McdGeometryInstanceMaximumPoint(McdGeometryInstance* Instance, FLOAT* Dir, FLOAT* Out);

// something that collides
struct McdModel
{
    McdFramework*       Framework;
    McdModel*           Prev;
    McdModel*           Next;
    // the collision space the model is in, if any
    struct McdSpace*    Space;
    // pointers to the velocities of the body the model follows
    FLOAT*              LinearVelocity;
    FLOAT*              AngularVelocity;
    FLOAT               Padding;
    // the model's slot in its space
    INT                 SpaceIndex;
    _WORD               SortKey;
    // the dynamics body the model follows
    MdtBody*            Body;
    INT                 Unknown28;
    void                (*Unknown2C)(McdModel* Model);
    // when set, the instance's transform is RelTM followed by BodyTM
    FLOAT*              RelTM;
    FLOAT*              BodyTM;
    // called with each result where the model touches another
    void                (*Unknown38)(McdModel* Model, McdIntersectResult* Result);
    // bit 0: the model owns RelTM and the instance's transform
    DWORD               Flags;
    McdGeometryInstance Instance;
    void*               UserData;
};

McdModel* McdModelCreate(McdGeometry* Geometry);
void      McdModelSetTransformPtr(McdModel* Model, FLOAT* TM);
void      McdModelSetUserData(McdModel* Model, void* UserData);
void*     McdModelGetUserData(McdModel* Model);
_WORD     McdModelGetSortKey(McdModel* Model);
INT       McdModelGetGeometryType(McdModel* Model);

// two models that may touch; Hello orders them so the interaction takes them in its order
struct McdModelPair
{
    McdModel* Model1;
    McdModel* Model2;
    // where a space has the pair: 1 just started touching, 2 staying, 3 just stopped
    INT       State;
    INT*      Request;
    INT       Unknown10;
    // what the pair's interaction keeps between tests; convex pairs keep an McdConvexCache here
    void*     Cache;
    // the contact group karma keeps for the pair (name invented)
    struct MdtContactGroup* ContactGroup;
};

McdModelPair* McdModelPairCreate(McdModel* Model1, McdModel* Model2);
void          McdModelPairDestroy(McdModelPair* Pair);
void          McdModelPairGetModels(McdModelPair* Pair, McdModel** Model1, McdModel** Model2);

// ---------------------------------------------------------------------------------------------- space

// the sweep and prune collision space. the game never makes one, and only the parts that models, bodies and the
// bridge call are in the binary. all names are invented.
struct McdSpaceLink
{
    McdSpaceLink* Next;
    McdSpaceLink* Prev;
};

// one end of a model's box on one axis
struct McdSpaceEndpoint
{
    McdSpaceLink Link;
    INT          Unknown8;
    INT          UnknownC;
    INT          Unknown10;
};

// a model's slot in the space
struct McdSpaceEntry
{
    // on the space's active list while Active
    McdSpaceLink     Link;
    // the slot's own index, -1 when free
    INT              Index;
    McdModel*        Model;
    // the model's body is enabled, so the space moves its box
    BYTE             Active;
    INT              Unknown14[3];
    McdSpaceEndpoint Ends[3][2];
};

// a pair the space tracks: in the pair hash, and on the hello or goodbye list when it just changed
struct McdSpacePairNode
{
    McdSpaceLink      Link;
    // the two models' space indices, the lower one in the top half
    INT               Key;
    McdModelPair*     Pair;
    McdSpacePairNode* HashNext;
};

struct McdSpacePairHash
{
    McdSpacePairNode** Buckets;
    INT                Unknown4;
    // a power of two
    INT                Size;
};

struct McdSpacePairManager
{
    // the list heads are whole nodes
    McdSpacePairNode  Hellos;
    McdSpacePairNode  Goodbyes;
    McdSpacePairHash* Hash;
    MePool*           PairPool;
    MePool*           NodePool;
};

struct McdSpace
{
    INT                  Unknown0;
    // a pair whose state is this value has a pair in the pair manager
    BYTE                 PairedState;
    INT                  Unknown8;
    McdSpaceEntry*       Entries;
    INT*                 FreeSlots;
    // slots freed since the last BeginChanges, handed back by the next one
    INT*                 RemovedSlots;
    INT                  MaxModels;
    INT                  FreeCount;
    INT                  RemovedCount;
    // one 4-bit state for each pair of slots, in the triangle above the diagonal. bit 2 disables the pair.
    BYTE*                PairStates;
    INT                  Unknown28;
    McdSpacePairManager* Pairs;
    INT                  Unknown30[36];
    McdSpaceLink         ActiveList;
    INT                  UnknownC8;
    // models can be added, moved and removed
    UBOOL                ChangesOpen;
};

// walks the pair hash: the bucket and the next node in it
struct McdSpacePairIterator
{
    INT               Bucket;
    McdSpacePairNode* Node;
};

UBOOL McdSpaceFreezeModel(McdModel* Model);
UBOOL McdSpaceUnfreezeModel(McdModel* Model);
UBOOL McdSpaceRemoveModel(McdModel* Model);
UBOOL McdSpacePairIsEnabled(McdModel* Model1, McdModel* Model2);
void  McdSpacePairIteratorBegin(McdSpace* Space, McdSpacePairIterator* It);
UBOOL McdSpaceGetPairs(McdSpace* Space, McdSpacePairIterator* It, McdModelPairContainer* Pairs);
UBOOL McdSpaceBeginChanges(McdSpace* Space);
UBOOL McdSpaceEndChanges(McdSpace* Space);

// a point where two models touch. Dims has the dimension of each model's touching feature, 2 for a face, in its low
// and high byte.
struct McdContact
{
    FLOAT Position[3];
    FLOAT Normal[3];
    FLOAT Separation;
    _WORD Dims;
    _WORD Unknown1E;
    void* Element1;
    void* Element2;
};

// what a collision test finds for a pair
struct McdIntersectResult
{
    McdModelPair* Pair;
    McdContact*   Contacts;
    INT           ContactMaxCount;
    INT           ContactCount;
    UBOOL         Touch;
    FLOAT         Normal[3];
    void*         Data;
};

// the closest points of the segments P1 + s * D1 (D1 a unit vector, s in Lo1..Hi1) and P2 + t * D2 (t in Lo2..Hi2).
// false for parallel segments, with the length of s the two share in Overlap.
UBOOL McdSegmentSegmentClosest(const FLOAT* P1, const FLOAT* D1, FLOAT Lo1, FLOAT Hi1, const FLOAT* P2, const FLOAT* D2,
    FLOAT Lo2, FLOAT Hi2, FLOAT* S, FLOAT* T, FLOAT* Overlap);
// adds a contact to the result, and a second one Length along Direction when both are given
void McdResultAddContact(const FLOAT* Position, const FLOAT* Normal, FLOAT Separation, INT Dims1, INT Dims2,
    const FLOAT* Direction, FLOAT Length, const FLOAT* TM, McdIntersectResult* Result);
INT McdContactSimplify(const FLOAT* Normal, McdContact* Contacts, INT Count, McdContact* Out, INT MaxContacts,
    UBOOL FacesFirst, FLOAT Scale);
void          McdHello(McdModelPair* Pair);
void          McdGoodbye(McdModelPair* Pair);
void          McdGoodbyeEach(McdModelPairContainer* Pairs);
INT           McdIntersect(McdModelPair* Pair, McdIntersectResult* Result);

// where a segment first meets a model: Distance along it, 0 when it starts inside (normal then left as it was)
struct McdLineSegResult
{
    McdModel* Model;
    FLOAT     Position[3];
    FLOAT     Normal[3];
    FLOAT     Distance;
};

INT McdLineSegIntersect(McdModel* Model, const FLOAT* P0, const FLOAT* P1, McdLineSegResult* Result);
INT (*McdGeometryGetLineSegIntersect(McdGeometry* Geometry))(McdModel*, const FLOAT*, const FLOAT*, McdLineSegResult*);
void McdGeometryDebugDraw(McdGeometry* Geometry, const FLOAT* TM, void* Color);
void      McdModelUpdate(McdModel* Model);
FLOAT*       McdModelGetTransformPtr(McdModel* Model);
McdGeometry* McdModelGetGeometry(McdModel* Model);
void         McdModelSetGeometry(McdModel* Model, McdGeometry* Geometry);
INT          McdGeometryInstanceGetMaterial(McdGeometryInstance* Instance);
INT          McdModelGetMaterial(McdModel* Model);
FLOAT        McdModelGetPadding(McdModel* Model);
MdtBody*     McdModelGetBody(McdModel* Model);
void         McdModelSetBody(McdModel* Model, MdtBody* Body);
void         McdModelDestroy(McdModel* Model);
McdSpace*    McdModelGetSpace(McdModel* Model);
FLOAT*       McdModelGetLinearVelocityPtr(McdModel* Model);
void         McdModelSetLinearVelocityPtr(McdModel* Model, FLOAT* V);
FLOAT*       McdModelGetAngularVelocityPtr(McdModel* Model);
void         McdModelSetAngularVelocityPtr(McdModel* Model, FLOAT* V);
void      McdModelGetAABB(McdModel* Model, FLOAT* Min, FLOAT* Max);

void McdGeometryIncrementReferenceCount(McdGeometry* Geometry);
// the geometry's mass properties: its centre of mass as a relative transform, the inertia (3x3) of a unit mass and the
// volume as the mass
SWORD McdGeometryGetMassProperties(McdGeometry* Geometry, FLOAT* TM, FLOAT* Inertia, FLOAT* Mass);
void  McdGeometryGetBSphere(McdGeometry* Geometry, FLOAT* Center, FLOAT* Radius);
// a convex hull as qhull builds it, with every face's edges and the edges around every vertex
struct McdConvexHullVertex
{
    FLOAT Position[3];
    // where the vertex's run starts in VertexEdges
    INT   FirstEdge;
};

struct McdConvexHullFace
{
    FLOAT Normal[3];
    // where the face's run starts in Edges
    INT   FirstEdge;
};

// one face's side of an edge
struct McdConvexHullEdge
{
    // 1 / the edge's length, or 0 for a zero length
    FLOAT InvLength;
    INT   Tail;
    INT   Head;
    // the face across the edge
    INT   Neighbor;
    INT   Face;
};

struct McdConvexHull
{
    // NumVertices + 1 and NumFaces + 1 entries; the last one ends the runs
    McdConvexHullVertex* Vertices;
    McdConvexHullFace*   Faces;
    McdConvexHullEdge*   Edges;
    // for each vertex in turn, its outgoing edges in order around it
    INT*                 VertexEdges;
    INT                  NumVertices;
    INT                  NumFaces;
    INT                  NumEdges;
};

// geometry type 7
struct McdConvexMesh
{
    McdGeometry   Base;
    McdConvexHull Hull;
    // how far the surface sits outside the hull
    FLOAT         Fatness;
    FLOAT         BoundRadius;
    FLOAT         BoundCenter[3];
};

// a convex mesh around the points (a packed FLOAT[3] each)
McdGeometry* McdConvexMeshCreateHull(McdFramework* Framework, const FLOAT* Vertices, INT Count, FLOAT Fatness);
void         McdConvexHullFree(McdConvexHull* Hull);
INT          McdConvexHullGetFaceEdgeCount(const McdConvexHull* Hull, INT Face);
McdConvexHullEdge* McdConvexHullGetFaceEdge(const McdConvexHull* Hull, INT Face, INT Index);
FLOAT*       McdConvexHullGetFaceVertex(const McdConvexHull* Hull, INT Face, INT Index);
INT          McdConvexHullGetVertexEdgeCount(const McdConvexHull* Hull, INT Vertex);
INT          McdConvexHullGetVertexNeighbor(const McdConvexHull* Hull, INT Vertex, INT Index);
// the hull's volume, and its first moments, second moments (x^2, y^2, z^2) and products (xy, yz, zx) over it
FLOAT        McdConvexHullVolumeIntegrals(const McdConvexHull* Hull, FLOAT* Moments, FLOAT* SecondMoments, FLOAT* Products);
// the vertex furthest along Dir, climbing from Start until the distance passes Stop
FLOAT        McdConvexMeshSupport(const McdConvexMesh* Mesh, const FLOAT* Dir, INT Start, FLOAT Stop, INT* Vertex);
// the mesh's vertex furthest along a world direction, in world space
void         McdConvexMeshSupportPoint(McdGeometryInstance* Instance, const FLOAT* Dir, FLOAT* Out);

// convex collision: GJK and EPA between any two convex shapes, with a cache kept for each pair
void McdConvexHello(McdModelPair* Pair);
void McdConvexGoodbye(McdModelPair* Pair);
INT  McdConvexIntersect(McdModelPair* Pair, McdIntersectResult* Result);
INT  McdSphylConvexMeshIntersect(McdModelPair* Pair, McdIntersectResult* Result);
INT  McdConvexMeshTriangleListIntersect(McdModelPair* Pair, McdIntersectResult* Result);
void McdConvexMeshGetBSphere(void* Geometry, void* Center, void* Radius);
void McdGeometryDecrementReferenceCount(McdGeometry* Geometry);

// geometry made of others, each with its own transform
struct McdAggregateElement
{
    FLOAT        TM[16];
    McdGeometry* Geometry;
};

struct McdAggregate
{
    McdGeometry          Base;
    // ElementCount slots, UsedCount of them with a geometry
    McdAggregateElement* Elements;
    INT                  UsedCount;
    INT                  ElementCount;
};

McdAggregate* McdAggregateCreate(McdFramework* Framework, INT MaxElements);
INT           McdAggregateAddElement(McdAggregate* Aggregate, McdGeometry* Geometry, const FLOAT* TM);
void          McdAggregateRemoveElement(McdAggregate* Aggregate, INT Index);
INT           McdAggregateGetElementCount(McdAggregate* Aggregate);
McdGeometry*  McdAggregateGetElementGeometry(McdAggregate* Aggregate, INT Index);
// the element's transform relative to the aggregate (name invented)
FLOAT*        McdAggregateGetElementTransformPtr(McdAggregate* Aggregate, INT Index);

struct McdSphere
{
    McdGeometry Base;
    FLOAT       Radius;
};

struct McdBox
{
    McdGeometry Base;
    FLOAT       Radii[3];
    // of the sphere around the box
    FLOAT       BoundRadius;
};

struct McdCylinder
{
    McdGeometry Base;
    FLOAT       Radius;
    FLOAT       HalfHeight;
    FLOAT       BoundRadius;
};

// a capsule: a cylinder with half spheres on its ends
struct McdSphyl
{
    McdGeometry Base;
    FLOAT       Radius;
    FLOAT       HalfHeight;
};

McdSphere*   McdSphereCreate(McdFramework* Framework, FLOAT Radius);
FLOAT        McdSphereGetRadius(McdSphere* Sphere);
FLOAT        McdCylinderGetHalfHeight(McdCylinder* Cylinder);
// the box's full size along each axis
void         McdBoxGetDimensions(McdBox* Box, FLOAT* X, FLOAT* Y, FLOAT* Z);
McdBox*      McdBoxCreate(McdFramework* Framework, FLOAT X, FLOAT Y, FLOAT Z);
McdCylinder* McdCylinderCreate(McdFramework* Framework, FLOAT Radius, FLOAT Height);
McdSphyl*    McdSphylCreate(McdFramework* Framework, FLOAT Radius, FLOAT Height);
McdGeometry* McdPlaneCreate(McdFramework* Framework);
INT          McdGeometryGetReferenceCount(McdGeometry* Geometry);
void         McdGeometryDestroy(McdGeometry* Geometry);

// a triangle a triangle list's generator hands out
struct McdUserTriangle
{
    FLOAT* Vertices[3];
    FLOAT* Normal;
    // stored in the contacts' Element2
    void*  Data;
    // 2 makes it two sided
    DWORD  Flags;
};

// the triangles within Radius of Position, in the list's frame
typedef INT (*McdTriangleListGenerator)(McdModelPair* Pair, McdUserTriangle* Triangles, FLOAT* Position, FLOAT Radius, INT MaxTriangles);

struct McdTriangleList
{
    McdGeometry              Base;
    FLOAT                    Center[3];
    FLOAT                    Extent[3];
    INT                      MaxTriangles;
    void*                    UserData;
    McdTriangleListGenerator Generator;
    // what the generator fills; each test sets it to a buffer of its own
    McdUserTriangle*         Triangles;
};

McdTriangleList* McdTriangleListCreate(McdFramework* Framework, const FLOAT* Min, const FLOAT* Max, INT MaxTriangles,
    McdTriangleListGenerator Generator);
void McdTriangleListSetUserData(McdTriangleList* List, void* UserData);
void* McdTriangleListGetUserData(McdTriangleList* List);

// ---------------------------------------------------------------------------------------------- bridge

// contacts found by one round of collision tests (name invented)
struct MstBridgeBuffer
{
    McdContact* Contacts;
    INT         Used;
    INT         Max;
};

struct McdBatchItem;

// a pair the batch collides, with the items its models break into (names invented). State is 1 while its one item
// waits, 2 once tested and 3 once reported; an aggregate's have 0x10 added.
struct McdBatchPair
{
    McdModelPair* Pair;
    McdBatchItem* Items;
    INT           ItemCount;
    INT           DoneCount;
    DWORD         State;
};

// what one collision test needs about one side
struct McdBatchSide
{
    FLOAT*       Min;
    FLOAT*       Max;
    FLOAT        Padding;
    FLOAT*       TM;
    McdGeometry* Geometry;
    _WORD        Type;
};

// two geometry instances to test, listed under their pair of types (names invented)
struct McdBatchItem
{
    McdBatchSide         Side[2];
    FLOAT                Normal[3];
    UBOOL                Touch;
    INT                  ContactCount;
    McdContact*          Contacts;
    McdGeometryInstance* Instance1;
    McdGeometryInstance* Instance2;
    // the contact buffer it fills
    INT                  BufferIndex;
    // bit 0 swaps the sides; bits 1 and 2 store each instance in the contacts' Element1 or Element2
    DWORD                Flags;
    McdBatchItem*        Next;
    McdBatchPair*        Owner;
};

// what the bridge collides with (name invented). State has a bit for each stage that ran out of room: 1 building,
// 2 testing, 4 reporting.
struct MstBridgeBuffers
{
    DWORD            State;
    // the items waiting for each pair of geometry types
    McdBatchItem**   Buckets;
    McdFramework*    Framework;
    INT              TypeCount;
    // transforms made for aggregate parts, and the part instances pointing at them
    FLOAT*           TMs;
    FLOAT***         TMSlots;
    INT              MaxTMs;
    INT              TMCount;
    McdBatchItem*    Items;
    INT              MaxItems;
    INT              ItemCount;
    McdBatchPair*    Pairs;
    INT              MaxPairs;
    INT              PairCount;
    // the first is shared by single pairs, each aggregate pair with several items gets one of the rest
    MstBridgeBuffer* ContactBuffers;
    INT              NextContactBuffer;
    INT              ContactBufferCount;
    // the next pair of the container to build, and the next pairs to report
    INT              Cursor;
    INT              ReportCursor;
    INT              AggregateReportCursor;
};

void MstBridgeBuffersReset(MstBridgeBuffers* Buffers);
UBOOL McdBatchIntersect(MstBridgeBuffers* Buffers, McdModelPairContainer* Pairs, McdIntersectResult* Results, INT* ResultCount,
    INT MaxResults, McdContact* Contacts, INT* ContactCount, INT MaxContacts);

struct MdtContactGroup;

typedef void  (*MstIntersectCB)(McdIntersectResult* Result);
// false drops the contact
typedef UBOOL (*MstPerContactCB)(McdIntersectResult* Result, McdContact* Contact, MdtContact* DynamicContact);
// false drops all the pair's contacts
typedef UBOOL (*MstPerPairCB)(McdIntersectResult* Result, MdtContactGroup* Group);

// what happens between two materials
struct MstMaterialPair
{
    MdtContactParams Params;
    MstPerContactCB  PerContactCB;
    MstPerPairCB     PerPairCB;
    MstIntersectCB   IntersectCB;
};

// turns collisions into contacts for the dynamics
struct MstBridge
{
    INT                    MaxMaterials;
    INT                    MaterialCount;
    // one for each pair of materials
    MstMaterialPair*       Pairs;
    // the pairs one collision pass works through
    McdModelPairContainer* ModelPairs;
    MstBridgeBuffers*      Buffers;
    void*                  Unknown14;
    INT                    Unknown18;
};

MstBridge*        MstBridgeCreate(McdFramework* Framework, INT MaxMaterials);
void              MstBridgeDestroy(MstBridge* Bridge);
void              MstBridgeSetModelPairBufferSize(MstBridge* Bridge, INT Max);
MdtContactParams* MstBridgeGetContactParams(MstBridge* Bridge, DWORD Material1, DWORD Material2);
void              MstBridgeSetPerContactCB(MstBridge* Bridge, DWORD Material1, DWORD Material2, MstPerContactCB Fn);
void              MstBridgeSetPerPairCB(MstBridge* Bridge, DWORD Material1, DWORD Material2, MstPerPairCB Fn);
MstPerContactCB   MstBridgeGetPerContactCB(MstBridge* Bridge, DWORD Material1, DWORD Material2);
MstPerPairCB      MstBridgeGetPerPairCB(MstBridge* Bridge, DWORD Material1, DWORD Material2);
MstIntersectCB    MstBridgeGetIntersectCB(MstBridge* Bridge, DWORD Material1, DWORD Material2);
MdtContactGroup*  MstContactGroupCreate(MdtWorld* World, McdModelPair* Pair);
void              MstBridgeUpdateContacts(MstBridge* Bridge, McdSpace* Space, MdtWorld* World);
void              MstHandleTransitions(McdModelPairContainer* Pairs, McdSpace* Space, MdtWorld* World, MstBridge* Bridge);
void              MstSetContact(MdtContact* DynamicContact, const McdContact* Contact, const MdtContactParams* Params, UBOOL Swapped);

// ---------------------------------------------------------------------------------------------- asset instances

struct MeAssetInstance;

// how an asset instance makes its parts. each post callback gets its context.
struct MeAssetInstanceFactory
{
    MeAssetFactory* Factory;
    void            (*GeometryPostCreate)(McdGeometry* Geometry, MeFGeometry* Source, void* Context);
    void*           GeometryContext;
    McdModel*       (*CreateModel)(MeFPart* Part, McdGeometry* Geometry, MdtWorld* World, const FLOAT* TM);
    void            (*ModelPostCreate)(McdModel* Model, MeFPart* Part, void* Context);
    void*           ModelContext;
    MdtConstraint*  (*CreateJoint)(MeFJoint* Joint, MdtWorld* World, McdModel* Model1, McdModel* Model2, const FLOAT* TM);
    void            (*JointPostCreate)(MdtConstraint* Constraint, MeFJoint* Joint, void* Context);
    void*           JointContext;
};

// the collision and dynamics objects made from one asset, by name
struct MeAssetInstance
{
    MeAssetInstanceFactory* Factory;
    MdtWorld*               World;
    // the game's creator sets no space
    McdSpace*               Space;
    // never set by the game's creator; only read for a model in a space
    MstBridge*              Bridge;
    MeFAsset*               Asset;
    MeHash*                 Geometries;
    MeHash*                 Models;
    MeHash*                 Joints;
    // destroying the instance destroys its parts too
    UBOOL                   OwnsParts;
};

void           MeAssetInstanceDestroy(MeAssetInstance* Instance);
McdModel*      MeAssetInstanceGetModel(MeAssetInstance* Instance, const char* Name);
MdtConstraint* MeAssetInstanceGetJoint(MeAssetInstance* Instance, const char* Name);
void           MeAssetInstanceGetGeometryIterator(MeAssetInstance* Instance, MeHashIterator* It);

MdtConstraint* MdtConstraintCreateFromMeFJoint(MeFJoint* Joint, MdtWorld* World, McdModel* Model1, McdModel* Model2, const FLOAT* TM);
