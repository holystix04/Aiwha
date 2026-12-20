    // 0x00201f7a. CT's name. the member's bot also drops its marker state priority and reserved node.
    void RemoveParticipant(INT Index) override;
    // 0x0020241f. CT's name. the squad reassigns movement roles afterwards.
    UBOOL FinishMarker() override;
    // 0x00201e9a. CT's name. finishes an active marker and disables it.
    void MakeObsolete();
    // 0x00201e55. name invented. sets every participant's marker state priority.
    void SetMarkerNoGoalPriority(FLOAT Priority);
    // 0x00201f11. CT's name (slot 0x1ec). every participant's bot drops its goals and raises its marker state priority.
    UBOOL Initiate(APawn* Instigator) override;
    // 0x00202366. CT's name (slot 0x208). the leader's death ends the marker; anyone else just drops out of it.
    void MemberKilled(APawn* Victim, AController* Killer, UClass* DamageType) override;
    // 0x002020d2. CT's name (slot 0x200). the squad goes back to its previous order.
    UBOOL CancelMarker(APawn* Instigator) override;
    // 0x00202024. CT's name (slot 0x218).
    virtual UBOOL FailMarker(APawn* Instigator);
    // 0x00201fc7. CT's name (slot 0x210). participants stop dodging and fighting and look where they are going.
    void UnderwayCallback() override;
    // ASquadMarker slot 0x214, empty here (CT's name). CTMarkers overrides it.
    virtual void ParticipantResume(APawn* Member, UGoalObject* Goal) {}
    // 0x00225239. CT's name.
    UGoalObject* AddMarkerGoal(APawn* Member, FLOAT Priority, UGoalObject* Goal);
    // 0x00227c1b. CT's name.
    void AddMarkerCue(APawn* Member, BYTE Cue, FLOAT Timeout);
    // 0x0020230a. CT's name. a pawn's bot also reserves the node.
    static void SnapActorToNavPt(AActor* Other, ANavigationPoint* Nav);
    // 0x00202463. the participants after the base output.
    void DebugOutputSelf(FOutputDevice& Ar) override;
