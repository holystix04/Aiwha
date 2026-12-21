    // 0x00109289, slot 0xc0
    void PreNetReceive() override;
    // 0x00110153, slot 0xc4
    void PostNetReceive() override;
    // 0x000a6057
    void Destroy() override;
    // 0x00127955
    void CheckForErrors() override;
    // 0x001293dc. spawns the level's default physics volume the first time.
    APhysicsVolume* GetDefaultPhysicsVolume();
    // 0x000a69a5. CT's name. always false on the pc.
    UBOOL IsSplitScreen() const;
    // 0x000a70a9. CT's name. always false on the pc.
    UBOOL IsSystemLink();
    // 0x000a5e13. CT's name. pc (engine 0x10446350): clears bIsConsole, which the xbox sets.
    void DeterminePlatform() { bIsConsole = 0; }
    // 0x00129484. the highest priority volume at the location, from the actor's touch list or the collision hash.
    APhysicsVolume* GetPhysicsVolume(const FVector& Loc, AActor* A, UBOOL bUseTouch);
    // 0x001218a4
    void eventServerTravel(const FString& URL, UBOOL bItems)
    {
        static FName NAME_ServerTravel(TEXT("ServerTravel"), FNAME_Intrinsic);
        struct
        {
            FString URL;
            UBOOL   bItems;
        } Parms{URL, bItems};
        ProcessEvent(FindFunctionChecked(NAME_ServerTravel), &Parms);
    }
    // 0x000f6167. CT's name. relabels RegionConnection[6]'s regions with blocked nodes cut out and rebuilds its
    // matrix, unless bDisableBlockedRegionRecompute.
    void RegenerateBlockedRegions();
    // 0x001286f0. the level is its own zone.
    void SetZone(UBOOL bTest, UBOOL bForceRefresh) override;
    // 0x000a6804. CT's name. whether RegionConnection[Type] joins the two points' regions, true with no matrix.
    UBOOL Reachable(ANavigationPoint* Start, ANavigationPoint* End, BYTE Type) const;
    // 0x000a6842. CT's name. bIgnoreBlocked also takes a blocked End.
    UBOOL Reachable(ANavigationPoint* Start, ANavigationPoint* End, APawn* P, UBOOL bIgnoreBlocked) const;
    // 0x000a692e. CT's name. End when Start can reach it, else the first neighbour of End that Start can reach.
    ANavigationPoint* GetReachableNeighbor(ANavigationPoint* Start, ANavigationPoint* End, APawn* P) const;
    // 0x000a6fb0. CT's name. the nav point nearest Dest within 1200 units, reachable from StartAnchor when given.
    ANavigationPoint* FindBestEndAnchor(APawn* P, const FVector& Dest, ANavigationPoint* StartAnchor);
    // 0x000f8386
    APlayerController* eventGetLocalPlayerController()
    {
        static FName NAME_GetLocalPlayerController(TEXT("GetLocalPlayerController"), FNAME_Intrinsic);
        struct { APlayerController* ReturnValue; } Parms{nullptr};
        ProcessEvent(FindFunctionChecked(NAME_GetLocalPlayerController), &Parms);
        return Parms.ReturnValue;
    }
    // 0x000a860c. CT's name. every node's DistanceToNextObjective for a new objective.
    void CalculateCostsToGoal(ANavigationPoint* Goal);
    // 0x00108267
    INT* GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel) override;
    // 0x0004c097
    void PostLoad() override;
    // 0x00052bf0, pc 0x1043de60. the level info touches no volumes.
    void SetVolumes() override {}
