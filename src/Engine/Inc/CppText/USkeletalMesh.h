    // 0x001675b5. rebuilds the raw arrays from the data of an old package.
    void ConvertLegacyData();
    // 0x00167ba4. makes one lod model from the raw mesh; a zero Rate removes the last one.
    void GenerateLodModel(INT Index, FLOAT Rate, FLOAT ScreenSize, INT MaxInfluences, UBOOL bReorder);
    INT                             Unknown124;
    TLazyArray<FVector>             Points;
    TLazyArray<FMeshWedge>          RawWedges;
    TLazyArray<FSkelMeshFace>       RawFaces;
    TLazyArray<FVertInfluence>      RawInfluences;
    TLazyArray<_WORD>               Unknown18C;
    TLazyArray<_WORD>               Unknown1A0;
    TArray<FMeshBone>               RefSkeleton;
    INT                             Unknown1BC;
    // the bone root motion comes from: 0 when the root is named Move, else -1 (name invented)
    INT                             MoveBone;
    INT                             Unknown1C4;
    TArray<FStaticLODModel>         LODModels;
    TArray<FVector>                 Unknown1D0;
    TArray<FSkeletalMeshUnknown1D8> Unknown1D8;
    TArray<FSkeletalMeshUnknown1E0> Unknown1E0;
    TArray<FMeshAnimLinkup>         AnimLinkups;
    FSkeletalMeshUnknown1F0         Unknown1F0[4];
    // the inverse of each bone's reference pose in mesh space, built by ApplyAnimation (name invented)
    TArray<FMatrix>                 RefBasesInverse;
    TArray<FSkeletalMeshUnknown288> Unknown288;
    TArray<FAttachAlias>            AttachAliases;
    // the karma shapes of the mesh (name invented)
    UKMeshProps*                    KarmaProps;
    // how far the pose's bounding box is grown below and above (names invented)
    FVector                         BoundsMinPad;
    FVector                         BoundsMaxPad;

    void Serialize(FArchive& Ar) override;
    void Destroy() override;
    void AddSkelAnim(UMeshAnimation* Anim, INT Flag);
    // 0x000eb5e9
    FLOAT GetAnimTranslationSpeed(FName Name);
    // 0x000eb615
    FLOAT GetAnimRotationSpeed(FName Name);
    // 0x00051a68
    void PostLoad() override;
    // 0x000516b7
    UClass* MeshGetInstanceClass() override;
    // 0x00045672. the bone index for a bone or attach alias name; an alias also gives its offset.
    INT MatchRefBone(FName Name, FMatrix* AliasOffset = nullptr);
    // 0x0004aa60
    void ActualizeAnimLinkups();
    // 0x0004366c. the linkup of the animation the sequence belongs to.
    FMeshAnimLinkup* GetLinkupFromSeq(const FSkelAnimSeq* Seq);
    // 0x000455a6
    const FMeshAnimSeq* GetAnimNamed(FName Name, UBOOL bRandom) override;
    // 0x00044346. CT's name. the root's move over the first sequence of that name in the linked animations.
    FVector GetAnimRootTranslation(FName Sequence) override;
    // 0x0016834b
    FBox GetCollisionBoundingBox(const AActor* Owner) const override;
    // 0x0004c4c9. the instance's box; an empty one poses the mesh first.
    FBox GetRenderBoundingBox(const AActor* Owner) override;
    // 0x00041f95. the instance's sphere.
    FSphere GetRenderBoundingSphere(const AActor* Owner) override;
    // 0x001680d8. ragdolls (physics 14) collide with their bodies.
    UBOOL UseCylinderCollision(const AActor* Owner) override { return Owner->Physics != 14; }
    // 0x00168308
    UBOOL PointCheck(FCheckResult& Result, AActor* Owner, const FVector& Location, const FVector& Extent, DWORD ExtraNodeFlags) override;
    // 0x001680e8. a ragdoll answers with its karma parts.
    UBOOL LineCheck(FCheckResult& Result, AActor* Owner, const FVector& End, const FVector& Start, const FVector& Extent, DWORD ExtraNodeFlags, DWORD TraceFlags) override;
    // 0x0004352e
    INT NumAnimSeqs() override;
    // 0x00043567
    const FMeshAnimSeq* GetAnimSeq(INT Index) override;
