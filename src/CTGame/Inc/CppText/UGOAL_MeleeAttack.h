    UGOAL_MeleeAttack() = default;
    // 0x00218807
    UGOAL_MeleeAttack(AActor* InTarget, INT InNumAttacks, FLOAT InMaxAttackTime)
    {
        Target = InTarget;
        NumAttacks = InNumAttacks;
        MaxAttackTime = InMaxAttackTime;
    }
    // 0x00216514. follows the target within melee range.
    void OnActivate() override;
    // 0x0021650f
    void Deactivate() override { UGoalObject::Deactivate(); }
    // 0x002165ab. attacks while in range and facing the target, until the time or attacks run out or the target
    // can no longer be reached.
    BYTE PreUpdate(FLOAT DeltaTime) override;
    // 0x002164d4, one body with UGoalObject::PreUpdate; the pc's is 0x10033990. only PreUpdate ends the attack.
    BYTE UpdateSelf(FLOAT DeltaTime) override { return GS_InProgress; }
