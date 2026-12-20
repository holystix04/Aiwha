    // skins the current lod for the renderer
    FSkinnedVertexStream SkinnedStream;
    // the lod being drawn, and the bounding sphere's size on screen (names invented)
    INT                  CurrentLOD;
    FLOAT                ScreenLODSize;
    TArray<FSkelDebugVertex> DebugVerts;
    // when positive, the lod to use counting from 1 (name invented)
    INT                  ForcedLOD;
    UBOOL                bDebugNormals;
    // the bone matrices of the last pose (name invented)
    TArray<FMatrix>      SpaceBases;
    // MeshToWorld when the pose was built (name invented)
    FMatrix              CachedMeshToWorld;
    INT                  UnknownE8;
    INT                  UnknownEC;
    // bones placed by script or by the ragdoll over the animation
    TArray<FBoneDirectorTrack> Directors;
    // each bone's rotation and position relative to its parent in the last pose (names invented)
    TArray<FQuat>        CachedQuats;
    TArray<FVector>      CachedPositions;
    TArray<INT>          Unknown108;
    // nonzero skips the animation channels and poses the reference skeleton
    INT                  Unknown11C;
    // where the actor's root motion started, from PostInitAnim (name invented)
    FMatrix              MoveStart;
    // the ragdoll's collision model and joint of each bone, from KInitSkeletonKarma (names invented)
    TArray<struct McdModel*>      KSkelModels;
    TArray<struct MdtConstraint*> KSkelJoints;
    BYTE                 Unknown178;
    // cleared once a pose is built
    BYTE                 Unknown179;
    BYTE                 Unknown17A;
    // the ragdoll bone the last line check hit, or -1; KAddImpulse takes it once (name invented)
    INT                  LastHitBone;
    // used as the collision box while Unknown17A is set, or Unknown178 with ragdoll models
    FBox                 Unknown180;
    TArray<FKBoneLifter> KBoneLifters;
    // the first and last bones with a model
    INT                  KSkelFirstBone;
    INT                  KSkelLastBone;
    // pairs of the ragdoll's models that do not collide
    TMap<FKModelPair, INT> KSkelDisabledPairs;
    // zeroed when the ragdoll starts
    FLOAT                Unknown1BC;
    // when the joints are put back to full strength after a convulsion
    FLOAT                Unknown1C0;
    // set while a convulsion has the joints weakened
    INT                  Unknown1C4;
    // when the ragdoll next convulses, from KConvulseSpacing
    FLOAT                Unknown1C8;

    // 0x0005115c
    USkeletalMeshInstance();
    // 0x00041f58
    void Destroy() override;
    // 0x0004aa9c
    void SetMesh(UMesh* InMesh) override;
    // 0x000434c9
    void UpdateAnimation(FLOAT DeltaSeconds) override;
    // 0x00047f6b
    void StopAnimating(UBOOL ClearAllButBase) override;
    // 0x00043bb3
    UBOOL GetMoveCoords(FMatrix* Out, UBOOL bWorld) override;
    // 0x00048cfe
    void UpdateAttachments() override;
    // 0x0004a914. the channel on Anim's bone and channel number, added in order when missing.
    FAnimChannel* GetChannel(const FPlayAnim& Anim) override;
    // 0x000430f4. remembers where root motion starts.
    void PostInitAnim(FAnimChannel& Channel) override;
    // 0x00043af1. whether the channel shows on Bone (any bone when negative): no later channel fully covers it.
    UBOOL IsChannelActive(INT Channel, INT Bone);
    // 0x00047f59
    INT MatchRefBone(FName Name, FMatrix* AliasOffset = nullptr)
    {
        return Mesh ? static_cast<USkeletalMesh*>(Mesh)->MatchRefBone(Name, AliasOffset) : -1;
    }
    // 0x000436a3. a bone's matrix in world space (SPACE_Global, 0) or mesh space; a missing bone gives the mesh's.
    FMatrix GetBoneCoords(INT BoneIndex, INT Space);
    // 0x00047fc8
    FMatrix GetBoneCoords(FName BoneName, INT Space);
    // 0x00048391
    FVector GetBonePosition(FName BoneName, INT Space);
    // 0x0004acaa. name invented.
    // 0x00047ede
    void Serialize(FArchive& Ar) override;
    INT GetMeshJointsAndNormals(AActor* Owner, TArray<FVector>* Result, INT Unused);
    // 0x0004c082
    void GetFrame(AActor* Owner, FLevelSceneNode* SceneNode, FVector* Verts, INT Size, INT& LODRequest, DWORD TaskFlag);
    // 0x00041fba
    // 0x000443d8
    INT GetSkinnedVertexCount();
    // 0x000483bb
    void SkinVertices(FUntransformedVertex* Dest);
    // 0x0004c577
    void DrawImpostor(FActorRenderData* Data, FLevelSceneNode* SceneNode, FRenderInterface* RI, TMemLink<FDynamicLight*>* Lights);
    // 0x0004d6d3
    void Render(FActorRenderData* Data, FLevelSceneNode* SceneNode, TMemLink<FDynamicLight*>* Lights, TMemLink<FProjectorRenderInfo*>* Projectors, FRenderInterface* RI) override;
    FBox GetRenderBoundingBox(const AActor* Owner) override { return BoundingBox; }
    // 0x00095059
    FSphere GetRenderBoundingSphere(const AActor* Owner) override { return BoundingSphere; }
    // 0x00041f69 (name invented). rebuilds the pose for the owner now.
    void ForceBoneRefresh();
    // 0x0004adcb. poses the bones into SpaceBases; bRootOnly poses only the root bone.
    void ApplyAnimation(const AActor* Owner, UBOOL bRootOnly);
    // 0x0004c37f. adds or replaces the bone's director; false when the bone is not in the mesh.
    bool SetBonePlace(const FBoneDirector& Director);
    // 0x00045d17. places the director's bone in SpaceBases.
    void ApplyDirector(FBoneDirectorTrack& Track);
    // 0x00046d56
    void DebugAnim(FOutputDevice& Out) override;
    // 0x0004306c. CT's name. sets the mesh's scale and its largest scaled radius.
    void SetScale(const FVector& NewScale);
    // 0x0004abd8. CT's name. poses the mesh and copies up to Count vertex positions, Size bytes apart, into Verts.
    void GetMeshVerts(AActor* Owner, FVector* Verts, INT Size, INT& Count);
    // 0x000456f9. blends a channel's pose into the shared pose; false when it has no tracks.
    UBOOL ApplyAnimChannel(INT Channel);
    // 0x0016659b, slot 0xf4 (name invented).
    void MeshBuildBounds() override;
