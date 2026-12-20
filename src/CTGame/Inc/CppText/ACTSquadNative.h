    // 0x0020569e. CT's name.
    void Update(FLOAT DeltaTime);
    // 0x00202741. CT's name. the bot's reserved node while still good, else cover, else a combat node.
    ANavigationPoint* FindIdleSpot(ACTBot* Bot);
    // 0x00202713. CT's name.
    UClass* DefaultStanceClass() override;
    // 0x0020408b
    void PostBeginPlay() override;
    // 0x00203d9a. battle state and objective progress.
    void DebugOutputSelf(FOutputDevice& Ar) override;
    // 0x00203a1e. CT's name. plays the next queued voice line once the current one ends.
    void UpdateVoice(FLOAT DeltaTime);
    // 0x00204117. CT's name.
    void AssignMovementRoles(UBOOL bForce) override;
    // 0x00204338. CT's name. bCommanded is a direct order; some stance types stand for the last commanded stance.
    void ChangeStance(UClass* NewStance, UBOOL bCommanded, AActor* Argument);
    // 0x00202597. CT's name. the member nearest an explosion calls it out, once per stimulus.
    void ReceiveStimulus(UStimulus* Stimulus) override;
    // 0x002031bf. CT's name. every member on a marker cancels it; the instigator calls it out once.
    void CancelAllMarkers(APawn* Instigator);
    // 0x002051d9. CT's name.
    void EngageTarget(AActor* Target);
    // 0x002051ec. CT's name. the squad secures the nav point nearest the location, or the nearest member refuses.
    UBOOL EngageLocation(const FVector& Location);
    // 0x00205094. CT's name. markers and orders are dropped and the squad forms up.
    void Recall(APawn* Instigator);
    // 0x002050d1. CT's name.
    void ToggleCautious();
    // 0x00202524. CT's name.
    void SetCommandedEnemy(APawn* Target) { CommandedEnemy = Target; }
    // 0x00204db5. CT's name. the member nearest the incapacitated pawn is sent to heal it.
    void ReviveOrder(APawn* Incapacitated);
    friend class UGOAL_HealOther;
protected:
    // 0x0020474c. CT's name. members still up call out the death, each with the next kind of line.
    void MemberKilled(APawn* Victim, AController* Killer, UClass* DamageType);
    // 0x0020374e. CT's name. the line for the first kind from Pass on that has a cue: the victim's ally-down cue,
    // the damage type's, then the killer's. a player member other than the leader says nothing.
    FSquadVoiceLine GetMemberKilledLine(INT& Pass, APawn* Member, APawn* Victim, AController* Killer, UClass* DamageType);
    // 0x0020325c. CT's name.
    ANavigationPoint* FindEngageLocation(const FVector& Location, FLOAT MaxDist);
    // 0x00202f72. CT's name. bots other than the leader replan an active tether state, else decide again.
    void ResetTethers();
    // 0x00202cd2. CT's name. the member's assignment with a goal of the class, about Subject unless none.
    INT FindAssignmentIndex(const APawn* Member, const UClass* GoalClass, const AActor* Subject, INT Start) const;
protected:
    // 0x00202d73. CT's name. true when every member is dead. a leader left incapacitated with nobody able to reach
    // them bleeds out.
    UBOOL CheckForSquadDeath();
    // 0x002034c7. CT's name. the battle flags, and the cues for battles starting and ending.
    void DetermineBattleStatus();
    // 0x00204aaf. CT's name.
    void PrepareObjective();
    // 0x002055b9. CT's name.
    void CheckGotoForCompletion(INT Index);
    // 0x00205596. CT's name.
    void CompleteGotoObjective(INT Index);
    // 0x0020535a. CT's name.
    void CompleteObjective(INT Index);
    // 0x00203c2a. CT's name. goto objectives without an actor take the nav point with their tag.
    void FindObjectivePoints();
    // 0x00202b38. CT's name.
    void SetupNextGoto();
    // 0x00203848. CT's name.
    void SetupNextTrigger();
    // 0x00203997. CT's name. a member, the leader included, who is down and not being revived by the player.
    APawn* GetIncapacitatedMember() { return GetIncapacitatedMember(1); }
    // 0x00203946. name invented.
    APawn* GetIncapacitatedMember(UBOOL bIncludeLeader);
public:
    // 0x00202c8d. CT's name.
    INT FindAssignmentIndex(UClass* GoalClass, AActor* Subject, INT Start) const;
    // 0x00202c46. CT's name.
    INT FindAssignmentIndexByOwner(UObject* Owner, APawn* Member, INT Start) const;
    // 0x00203d26. CT's name. bRemoveGoal also takes the goal off the member's squad state.
    void RemoveAssignment(INT Index, UBOOL bRemoveGoal);
    void RemoveAssignmentsOfGoal(UGoalObject* Goal);
    // 0x00202d25. name invented. the next assignment of Member from Start.
    INT FindAssignmentIndexByMember(const APawn* Member, INT Start) const;
    // 0x002040f3. CT's name, a virtual of ASquad (slot 0x210).
    void RemoveAssignmentsByMember(APawn* Member) override;
protected:
    // 0x002040cb. CT's name.
    void RemoveAssignmentsByOwner(UObject* Owner, APawn* Member);
    // 0x0020499e. CT's name.
    FSquadAssignment& AddAssignment(APawn* Member, UGoalObject* Goal, UObject* Owner, UClass* StateClass, UBOOL bParallelGoal);
    // 0x00204a2d. CT's name. null when the member is not a bot.
    UGoalObject* AddSquadGoal(APawn* Member, FLOAT Utility, UGoalObject* Goal, UObject* Owner, UBOOL bParallelGoal, UBOOL bByUtility);
    // 0x00202957. CT's name. moves Marker (the rally actor by default) to the point, or hides it for none.
    void SetRallyLocation(ANavigationPoint* Point, UBOOL bHidden, AActor* Marker);
    // 0x002029d6. CT's name.
    void SetupSDIcon(INT Index, AActor* Marker);
    // 0x00202ab5. CT's name.
    void SetupSearchAndDestroyIcon();
    // 0x0020341b. CT's name.
    void SetupTethers(USquadStance* Params);
    // 0x00203347. CT's name.
    void SetupMemberTether(APawn* Member, USquadStance* Params);
    // 0x002039a5. CT's name. drops the voice lines about a stance.
    void PurgeStanceOrderLines();
public:
    // 0x0020432a
    void RemoveAssignmentsByOwnerAll(UObject* Owner) { RemoveAssignmentsByOwner(Owner, nullptr); }
    // 0x002054a4. CT's name, a virtual of ASquad (slot 0x200). the member's hud icon and action text: from its
    // current goal, its state, or else the hud stance.
    void UpdateSquadActionInfo(APawn* Member) override;
    // 0x0020483b. CT's name. a finished marker goal counts its participant out; the last one done completes the
    // marker. a failed leader order gets a refusal line.
    void GoalDeletionCallback(UGoalObject* Goal);
    // 0x00202e91. a member fired or had a battle stimulus lately, within the stance's restriction time.
    UBOOL IsBattleRestricted();
    // 0x00203017. CT's name (slot 0x1ec). the first bot with the same reserved node pairs up
    // with the member: the one nearer its enemy leads (role 2), the other stacks (role 3).
    BYTE AssignStackingRole(APawn* Member) override;
    // 0x00202531. CT's name (slot 0x1e0). an incapacitated leader cancels his active marker.
    void IncapMaintainOrders(APawn* Member) override;
    // 0x00202873. CT's name (slot 0x1e4). the closest member comes to revive the leader through the leader's marker.
    void IncapReviveSquadLeader(APawn* Member) override;
    // 0x0020526d. CT's name (slot 0x1e8). the squad turns on the player; the closest member takes over.
    void PlayerWentBerserk(APawn* Player) override;
    // 0x00202842. CT's name (slot 0x1f0).
    void MakeFreeAgent(APawn* Member) override;
    // 0x0020280f. CT's name (slot 0x1f8). a bot leaving decides again.
    void RemoveFromSquad(APawn* Member) override;
    // 0x00204cd3, slot 0x1f4. CT's name. the initiate lines, unless the marker was used in the last 2 seconds.
    void InitiateMarker(ASquadMarker* Marker, APawn* Instigator) override;
    // 0x002024e8. CT's name (slot 0x1fc). the stance's HUD icon on the member.
    void AssignStanceIcon(APawn* Member) override;
    // 0x00202af3. CT's name (slot 0x20c). the next goto's actor after the current objective.
    AActor* GetFutureObjective() override;
    // 0x00202562. CT's name. who tethers or prevents: 1 the leader, 2 the formation focus, 3 the member's anchor.
    AActor* GetTetherObject(APawn* Member, BYTE Type);
    // 0x00204c4b. CT's name. a parallel goal does not count towards the marker's participants at the goal.
    UGoalObject* AddMarkerGoal(APawn* Member, FLOAT Priority, UGoalObject* Goal, ACTMarker* Marker, UBOOL bParallel);
