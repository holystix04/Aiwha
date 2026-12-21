    UGOAL_ChangePhysics() = default;
    // 0x0020716f
    UGOAL_ChangePhysics(INT InChangeFlags, const FPhysicsData& InData)
    {
        NewPhysicsData = InData;
        ChangeFlags = InChangeFlags;
    }
    // 0x00208232. only the idle state changes (the UBOOL just picks this overload).
    UGOAL_ChangePhysics(BYTE InIdleState, UBOOL)
    {
        NewPhysicsData.IdleState = InIdleState;
        ChangeFlags = 4;
    }
    // 0x00208254. only the physics mode changes.
    explicit UGOAL_ChangePhysics(BYTE InPhysics)
    {
        NewPhysicsData.Physics = InPhysics;
        ChangeFlags = 1;
    }
    // 0x0021802c. only the crouch changes.
    enum ECrouchOnly { CrouchOnly };
    UGOAL_ChangePhysics(ECrouchOnly, UBOOL bInCrouch)
    {
        NewPhysicsData.ShouldCrouch = bInCrouch;
        ChangeFlags = 0x20;
    }
    // 0x00223c1a
    void OnActivate() override;
    // pc (ctgame 0x100079f0): not latent, so the goals behind it start in the same update.
    UBOOL IsLatent() const override { return 0; }
