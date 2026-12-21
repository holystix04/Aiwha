#include <cfloat>
#include <cmath>
#include <cstdlib>

#include "Core.h"
#include "Karma.h"
#include "PCSort.h"


namespace
{
    // 0x0018f200. stops every body and clears the constraints' forces.
    void MdtDefaultSimErrorCallBack(MdtKeaConstraints* Constraints, MdtBody* const* Bodies, INT Count)
    {
        for (INT i = 0; i < Count; i++)
        {
            MdtBody* Body = Bodies[i];
            for (INT k = 0; k < 3; k++)
            {
                Body->Force[k] = 0.f;
                Body->Torque[k] = 0.f;
                Body->Acceleration[k] = 0.f;
                Body->AngularAcceleration[k] = 0.f;
                Body->LinearVelocity[k] = 0.f;
                Body->AngularVelocity[k] = 0.f;
            }
        }
        for (INT i = 0; i < Constraints->NumConstraints; i++)
            for (INT v = 0; v < 4; v++)
                for (INT k = 0; k < 3; k++)
                    Constraints->Forces[i * 16 + v * 4 + k] = 0.f;
        MeWarning(0, "MdtDefaultSimErrorCallBack: Error in simulation.");
    }

    // 0x00192290. the defaults of every world setting, scaled by the world's units (name invented).
    void MdtWorldResetParameters(MdtWorld* World)
    {
        const FLOAT Epsilon = 0.01f / World->MassScale;
        World->KeaParameters.Gamma = 0.2f;
        World->Gamma = 0.2f;
        World->MinSafeTime = 0.001f;
        World->AutoDisableAngularVelocityThreshold = 0.001f;
        World->AutoDisableAliveWindow = 0.2f;
        World->AutoDisableAngularAccelerationThreshold = 0.05f;
        World->SplitFrictionShare = 0.f;
        World->SplitGroupPriority = 150.f;
        World->SplitWorldPriority = 100.f;
        World->SplitRowPriority = 40.f;
        World->SplitAwakePriority = 40.f;
        World->MaxPartitionRows = 0x7ffffffc;
        World->AutoDisable = 1;
        World->Gravity[0] = 0.f;
        World->Gravity[1] = 0.f;
        World->Gravity[2] = 0.f;
        World->Unknown1C8 = 0;
        World->RowHistogram = nullptr;
        World->RowHistogramSize = 0;
        World->KeaParameters.MaxIterations = 10;
        World->KeaParameters.Unknown28 = 0;
        World->KeaParameters.DumpInput = 0;
        World->KeaParameters.DumpPartitions = 0;
        World->KeaParameters.Unknown38 = 0;
        World->Unknown22C = 0;
        World->SimErrorCallBack = MdtDefaultSimErrorCallBack;
        World->Unknown230 = 0;
        World->KeaParameters.Epsilon = Epsilon;
        World->KeaParameters.Tolerance = World->LengthScale * 0.03f;
        World->AutoDisableVelocityThreshold = World->LengthScale * 0.02f;
        World->AutoDisableAccelerationThreshold = World->LengthScale * 0.05f;
        World->SplitPenetrationPriority = World->LengthScale * 15.f;
        World->SplitVelocityPriority = World->LengthScale * 6.5f;
    }
}

// 0x00192230
void MdtWorldDestroy(MdtWorld* World)
{
    MeChunkTerm(&World->UnknownDC);
    MePools.Destroy(&World->BodyPool);
    MeChunkTerm(&World->Unknown14C);
    MePools.Destroy(&World->ConstraintPool);
    MeChunkTerm(&World->Unknown134);
    MeChunkTerm(&World->Unknown9C);
    MeMemory.Destroy(World);
}

// 0x001923f0
INT MdtWorldGetTotalBodies(MdtWorld* World)
{
    return World->BodyCount;
}

// 0x00192400
INT MdtWorldGetEnabledBodies(MdtWorld* World)
{
    return World->EnabledBodyCount;
}

// 0x00192410
INT MdtWorldGetTotalConstraints(MdtWorld* World)
{
    return MePools.GetUsed(&World->ConstraintPool);
}

// 0x00192430
INT MdtWorldGetEnabledConstraints(MdtWorld* World)
{
    return World->EnabledConstraintCount;
}

// 0x00185ba0 (name invented). the first body of the world, or null.
MdtBody* MdtWorldGetFirstBody(MdtWorld* World)
{
    MeDictNode* Node = MeDictFirst(&World->Bodies);
    return Node ? static_cast<MdtBody*>(Node->Data) : nullptr;
}

// 0x00192560. calls Fn on each enabled constraint.
void MdtWorldForAllConstraints(MdtWorld* World, void (*Fn)(MdtConstraint* Constraint, void* Context), void* Context)
{
    for (MeDictNode* Node = MeDictFirst(&World->EnabledConstraints); Node; Node = MeDictNext(&World->EnabledConstraints, Node))
        Fn(static_cast<MdtConstraint*>(Node->Data), Context);
}

// 0x001925a0
MdtWorld* MdtWorldCreate(INT MaxBodies, INT MaxConstraints, FLOAT LengthScale, FLOAT MassScale)
{
    if (!MaxBodies)
        return nullptr;
    MdtWorld* World = static_cast<MdtWorld*>(MeMemory.Create(sizeof(MdtWorld)));
    if (!World)
        return nullptr;
    World->LengthScale = LengthScale;
    World->MassScale = MassScale;
    World->DensityScale = MassScale / (LengthScale * LengthScale * LengthScale);
    // the xbox's check (0x001d4190) returns 0. pc (engine 0x1059b530): which of kea's two builds the processor gets, 1
    // for the plain one and 2 for the sse one. ours is the sse one's arithmetic, and nothing of ours reads this.
    MeInfo(0, "Autodetecting CPU for SSE");
    MeInfo(0, "Using SSE Optimizations");
    World->KeaParameters.Unknown1C = 2;
    MeChunkInit(&World->Unknown9C, 0x10);
    World->BodyCount = 0;
    World->EnabledBodyCount = 0;
    World->MaxBodies = MaxBodies;
    MeChunkInit(&World->UnknownDC, 0x10);
    MePools.Init(&World->BodyPool, World->MaxBodies, sizeof(MdtBody), 0x10);
    World->MaxConstraints = MaxConstraints;
    World->EnabledConstraintCount = 0;
    MePools.Init(&World->ConstraintPool, MaxConstraints, sizeof(MdtConstraintStorage), 0);
    MeDictInit(&World->Bodies, 1000000, MeDictCompareKeys);
    MeDictAllowDupes(&World->Bodies);
    MeDictInit(&World->EnabledBodies, 1000000, MeDictCompareKeys);
    MeDictAllowDupes(&World->EnabledBodies);
    MeDictInit(&World->EnabledConstraints, 1000000, MeDictCompareKeys);
    MeDictAllowDupes(&World->EnabledConstraints);
    MeChunkInit(&World->Unknown14C, 0);
    MeChunkInit(&World->Unknown134, 0);
    World->BodyDisableCB = nullptr;
    World->BodyEnableCB = nullptr;
    World->ContactGroupDestroyCB = nullptr;
    MdtWorldResetParameters(World);
    World->Unknown1D8 = McdGetVersion();
    return World;
}

// 0x00192440
void MdtWorldSetEpsilon(MdtWorld* World, FLOAT Epsilon)
{
    World->KeaParameters.Epsilon = Epsilon;
}

// 0x001923e0
FLOAT MdtWorldGetEpsilon(MdtWorld* World)
{
    return World->KeaParameters.Epsilon;
}

// 0x00192480
void MdtWorldSetAutoDisable(MdtWorld* World, UBOOL AutoDisable)
{
    World->AutoDisable = AutoDisable;
}

// 0x001924a0
void MdtWorldSetAutoDisableVelocityThreshold(MdtWorld* World, FLOAT Threshold)
{
    World->AutoDisableVelocityThreshold = Threshold;
}

// 0x001924c0
void MdtWorldSetAutoDisableAngularVelocityThreshold(MdtWorld* World, FLOAT Threshold)
{
    World->AutoDisableAngularVelocityThreshold = Threshold;
}

// 0x001924e0
void MdtWorldSetAutoDisableAccelerationThreshold(MdtWorld* World, FLOAT Threshold)
{
    World->AutoDisableAccelerationThreshold = Threshold;
}

// 0x00192500
void MdtWorldSetAutoDisableAngularAccelerationThreshold(MdtWorld* World, FLOAT Threshold)
{
    World->AutoDisableAngularAccelerationThreshold = Threshold;
}

// 0x00192520
void MdtWorldSetAutoDisableAliveWindow(MdtWorld* World, FLOAT Time)
{
    World->AutoDisableAliveWindow = Time;
}

// 0x00192460
void MdtWorldSetGamma(MdtWorld* World, FLOAT Gamma)
{
    World->KeaParameters.Gamma = Gamma;
    World->Gamma = Gamma;
}

// 0x00186970. room for every body in its own partition. port: the pointer arrays come first so they stay aligned.
MdtPartitionOutput* MdtPartitionOutputCreateInChunk(MeChunk* Chunk, INT MaxBodies, INT MaxConstraints)
{
    const INT Size = static_cast<INT>(sizeof(MdtPartitionOutput)
        + MaxBodies * (sizeof(void*) + 4 * sizeof(INT) + sizeof(MdtPartitionInfo)) + MaxConstraints * sizeof(void*));
    MdtPartitionOutput* Output = static_cast<MdtPartitionOutput*>(MeChunkGetMem(Chunk, Size));
    BYTE* Next = reinterpret_cast<BYTE*>(Output + 1);
    Output->Bodies = reinterpret_cast<void**>(Next);
    Next += MaxBodies * sizeof(void*);
    Output->Constraints = reinterpret_cast<void**>(Next);
    Next += MaxConstraints * sizeof(void*);
    Output->BodiesStart = reinterpret_cast<INT*>(Next);
    Next += MaxBodies * sizeof(INT);
    Output->BodiesSize = reinterpret_cast<INT*>(Next);
    Next += MaxBodies * sizeof(INT);
    Output->ConstraintsStart = reinterpret_cast<INT*>(Next);
    Next += MaxBodies * sizeof(INT);
    Output->ConstraintsSize = reinterpret_cast<INT*>(Next);
    Next += MaxBodies * sizeof(INT);
    Output->Info = reinterpret_cast<MdtPartitionInfo*>(Next);
    Output->MaxPartitions = MaxBodies;
    Output->MaxBodies = MaxBodies;
    Output->MaxConstraints = MaxConstraints;
    Output->NumPartitions = 0;
    Output->TotalBodies = 0;
    Output->TotalConstraints = 0;
    return Output;
}

// 0x00192540
void MdtWorldSetUnknown22C(MdtWorld* World, UBOOL Value)
{
    World->Unknown22C = Value;
}

// ---------------------------------------------------------------------------------------------- contact params

// 0x0018aa40
void MdtContactParamsReset(MdtContactParams* Params)
{
    Params->Type = 0;
    Params->PrimaryFrictionModel = 0;
    Params->SecondaryFrictionModel = 0;
    Params->Options = 0;
    Params->Restitution = 0.f;
    Params->VelocityThreshold = 0.001f;
    Params->Softness = 0.f;
    Params->MaxAdhesiveForce = 0.f;
    Params->PrimaryFriction = FLT_MAX;
    Params->PrimaryFrictionCoefficient = 0.f;
    Params->PrimarySlip = 0.f;
    Params->SecondaryFriction = FLT_MAX;
    Params->SecondaryFrictionCoefficient = 0.f;
    Params->SecondarySlip = 0.f;
    Params->Unknown38 = 0.f;
    Params->Unknown3C = 0.f;
}

// 0x0018aa90
void MdtContactParamsSetType(MdtContactParams* Params, INT Type)
{
    if (Type == 1 || Type == 2)
    {
        Params->Type = Type;
        return;
    }
    if (Type != 0)
        MeWarning(12, "Unknown Contact Type, defaulting to zero friction.");
    Params->Type = 0;
}

// 0x0018aae0
void MdtContactParamsSetFrictionModel(MdtContactParams* Params, INT Model)
{
    if (Model != 0 && Model != 1)
        MeWarning(12, "Unknown Friction Model, defaulting to box friction.");
    Params->PrimaryFrictionModel = Model == 1 ? 1 : 0;
    if (Model != 0 && Model != 1)
        MeWarning(12, "Unknown Friction Model, defaulting to box friction.");
    Params->SecondaryFrictionModel = Model == 1 ? 1 : 0;
}

// 0x0018ab50
void MdtContactParamsSetRestitution(MdtContactParams* Params, FLOAT Restitution)
{
    if (Restitution < 0.f)
    {
        MeWarning(12, "MdtContactParamsSetRestitution: Negative restitution not valid - setting to zero.");
        Restitution = 0.f;
    }
    Params->Restitution = Restitution;
    if (!(fabsf(Restitution) < 1e-6f))
        Params->Options |= 2;
    else
        Params->Options &= ~2;
}

// 0x0018abb0
void MdtContactParamsSetSoftness(MdtContactParams* Params, FLOAT Softness)
{
    if (Softness < 0.f)
    {
        MeWarning(12, "MdtContactParamsSetSoftness: Negative softness not valid - setting to zero.");
        Softness = 0.f;
    }
    Params->Softness = Softness;
    if (!(fabsf(Softness) < 1e-6f))
        Params->Options |= 4;
    else
        Params->Options &= ~4;
}

// 0x0018ad30
void MdtContactParamsSetFriction(MdtContactParams* Params, FLOAT Friction)
{
    if (Friction < 0.f)
    {
        MeWarning(12, "MdtContactParamsSetFriction: Negative friction not valid - setting to zero.");
        Friction = 0.f;
    }
    Params->PrimaryFriction = Friction;
    Params->SecondaryFriction = Friction;
}

// 0x0018ad70. name invented: sets both friction coefficients, though its warning names SetPrimarySlip.
void MdtContactParamsSetFrictionCoefficient(MdtContactParams* Params, FLOAT Coefficient)
{
    if (Coefficient < 0.f)
    {
        MeWarning(12, "MdtContactParamsSetPrimarySlip: Negative friction not valid - setting to zero.");
        Coefficient = 0.f;
    }
    Params->PrimaryFrictionCoefficient = Coefficient;
    Params->SecondaryFrictionCoefficient = Coefficient;
}

// 0x0018ac10
void MdtContactParamsSetMaxAdhesiveForce(MdtContactParams* Params, FLOAT Force)
{
    Params->MaxAdhesiveForce = Force;
    if (!(fabsf(Force) < 1e-6f))
        Params->Options |= 8;
    else
        Params->Options &= ~8;
}

// 0x0018ac50
void MdtContactParamsSetPrimarySlip(MdtContactParams* Params, FLOAT Slip)
{
    if (Slip < 0.f)
    {
        MeWarning(12, "MdtContactParamsSetPrimarySlip: Negative slip not valid - setting to zero.");
        Slip = 0.f;
    }
    Params->PrimarySlip = Slip;
    if (!(fabsf(Slip) < 1e-6f))
        Params->Options |= 0x10;
    else
        Params->Options &= ~0x10;
}

// 0x0018acb0
void MdtContactParamsSetSecondarySlip(MdtContactParams* Params, FLOAT Slip)
{
    if (Slip < 0.f)
    {
        MeWarning(12, "MdtContactParamsSetSecondarySlip: Negative slip not valid - setting to zero.");
        Slip = 0.f;
    }
    Params->SecondarySlip = Slip;
    if (!(fabsf(Slip) < 1e-6f))
        Params->Options |= 0x20;
    else
        Params->Options &= ~0x20;
}

// 0x0018ad10
void MdtContactParamsSetSlip(MdtContactParams* Params, FLOAT Slip)
{
    MdtContactParamsSetPrimarySlip(Params, Slip);
    MdtContactParamsSetSecondarySlip(Params, Slip);
}

// 0x001869e0
void MdtPartitionInfoReset(MdtPartitionInfo* Info)
{
    Info->ContactCount = 0;
    Info->JointCount = 0;
    Info->RowCount = 0;
}

// 0x00186a00
void MdtPartitionInfoAddConstraint(MdtPartitionInfo* Info, MdtConstraint* Constraint)
{
    MdtConstraint* Group = MdtConstraintDCastContactGroup(Constraint);
    Info->RowCount += MdtConstraintGetRowCount(Constraint);
    if (Group)
        Info->ContactCount += reinterpret_cast<MdtContactGroup*>(Group)->Count;
    else
        Info->JointCount++;
}

// 0x00165910. a contact group's rows are one per contact and one per friction direction.
INT MdtConstraintGetRowCount(MdtConstraint* Constraint)
{
    INT Rows = 0;
    if (MdtConstraint* Group = MdtConstraintDCastContactGroup(Constraint))
    {
        for (MdtContact* Contact = reinterpret_cast<MdtContactGroup*>(Group)->First; Contact; Contact = Contact->Next)
        {
            if (Contact->Params.Type == 0)
                Rows += 1;
            else if (Contact->Params.Type == 1)
                Rows += 2;
            else
                Rows += 3;
        }
        return Rows;
    }
    return Constraint->MaxRows;
}

// 0x00186290
void MdtBodyResetForces(MdtBody* Body)
{
    for (INT i = 0; i < 4; i++)
    {
        Body->Force[i] = 0.f;
        Body->Torque[i] = 0.f;
    }
}

// 0x001862c0
void MdtBodyResetImpulses(MdtBody* Body)
{
    for (INT i = 0; i < 4; i++)
    {
        Body->Impulse[i] = 0.f;
        Body->AngularImpulse[i] = 0.f;
    }
}

// ---------------------------------------------------------------------------------------------- partition split

// 0x001864d0 (name invented). the same test as the game's KBodyIsAwake.
// pc (engine 0x10596640): the squares are summed in doubles
UBOOL MdtBodyIsMoving(const MdtBody* Body, const MdtWorld* World)
{
    auto LengthSquared = [](const FLOAT* V)
    {
        return static_cast<DOUBLE>(V[0]) * V[0] + static_cast<DOUBLE>(V[1]) * V[1] + static_cast<DOUBLE>(V[2]) * V[2];
    };
    if (LengthSquared(Body->LinearVelocity) > World->AutoDisableVelocityThreshold
        || LengthSquared(Body->AngularVelocity) > World->AutoDisableAngularVelocityThreshold
        || LengthSquared(Body->Acceleration) > World->AutoDisableAccelerationThreshold
        || LengthSquared(Body->AngularAcceleration) > World->AutoDisableAngularAccelerationThreshold)
        return 1;
    return World->AutoDisableAliveWindow > Body->AliveTime && !(Body->EnabledFlags & 4);
}

// 0x00188410 (name invented). the first body's velocity at the contact less the second's. the xbox also works out the
// contact's offset from each body's centre of mass and does not use it.
void MdtContactGetRelativeVelocity(MdtContact* Contact, FLOAT* Velocity)
{
    MdtBody* Body1 = MdtConstraintGetBody(&Contact->Base, 0);
    MdtBody* Body2 = MdtConstraintGetBody(&Contact->Base, 1);
    FLOAT V1[3];
    MdtBodyGetVelocityAtPoint(Body1, Contact->Position, V1);
    FLOAT V2[3] = { 0.f, 0.f, 0.f };
    if (Body2)
        MdtBodyGetVelocityAtPoint(Body2, Contact->Position, V2);
    Velocity[0] = V1[0] - V2[0];
    Velocity[1] = V1[1] - V2[1];
    Velocity[2] = V1[2] - V2[2];
}

namespace
{
    // a set of bodies and the constraints between them, with the rows they take (name invented)
    struct MdtSplitGroup
    {
        INT             Rows;
        MdtBody**       Bodies;
        INT             NumBodies;
        MdtConstraint** Constraints;
        INT             NumConstraints;
    };

    // 0x0018b980. the higher rank goes first.
    INT MdtSplitHigherPriority(const void* A, const void* B)
    {
        return static_cast<const MdtConstraint*>(B)->SplitPriority < static_cast<const MdtConstraint*>(A)->SplitPriority;
    }

    // 0x0018b9b0. the shallowest contact first.
    INT MdtSplitComparePenetration(const void* A, const void* B)
    {
        const FLOAT PA = (*static_cast<MdtContact* const*>(A))->Penetration;
        const FLOAT PB = (*static_cast<MdtContact* const*>(B))->Penetration;
        if (PA < PB)
            return -1;
        if (PB < PA)
            return 1;
        return 0;
    }

    // 0x0018b830. a joint always goes first and an empty contact group last.
    // pc (engine 0x10597e20): each running sum is stored as a float, what is added to it is worked out in doubles
    FLOAT MdtSplitConstraintPriority(MdtConstraint* Constraint, const MdtWorld* World)
    {
        MdtBody* Body1 = Constraint->Body[0];
        MdtBody* Body2 = Constraint->Body[1];
        MdtContactGroup* Group = reinterpret_cast<MdtContactGroup*>(MdtConstraintDCastContactGroup(Constraint));
        if (!Group)
            return FLT_MAX;
        if (!Group->Count)
            return -FLT_MAX;
        FLOAT Base = static_cast<FLOAT>(static_cast<DOUBLE>(Group->Base.MaxRows) * World->SplitRowPriority
            + (static_cast<DOUBLE>(Group->Base.Body[1] ? 0.f : World->SplitWorldPriority) + World->SplitGroupPriority));
        if (Body1->AliveTime > 0.f || !(Body1->EnabledFlags & 4) || (Body2 && (Body2->AliveTime > 0.f || !(Body2->EnabledFlags & 4))))
            Base += World->SplitAwakePriority;
        FLOAT Penetration = 0.f;
        FLOAT Speed = 0.f;
        for (MdtContact* Contact = Group->First; Contact; Contact = Contact->Next)
        {
            Penetration += Contact->Penetration;
            FLOAT V[3];
            MdtContactGetRelativeVelocity(Contact, V);
            Speed = static_cast<FLOAT>(static_cast<DOUBLE>(V[2]) * Contact->Normal[2] + static_cast<DOUBLE>(V[1]) * Contact->Normal[1]
                + static_cast<DOUBLE>(V[0]) * Contact->Normal[0] + Speed);
        }
        const DOUBLE Count = Group->Count;
        return static_cast<FLOAT>(static_cast<DOUBLE>(Penetration) * World->SplitPenetrationPriority / Count + Base
            + static_cast<DOUBLE>(Speed) * World->SplitVelocityPriority / Count);
    }

    // inlined. puts the body in the group.
    void MdtSplitAddBody(MdtSplitGroup* Groups, INT Index, MdtBody* Body)
    {
        MdtSplitGroup& Group = Groups[Index];
        Group.Bodies = static_cast<MdtBody**>(MeMemory.Resize(Group.Bodies, Group.NumBodies * static_cast<INT>(sizeof(MdtBody*)) + static_cast<INT>(sizeof(MdtBody*))));
        Body->SplitGroup = Index;
        Group.Bodies[Group.NumBodies++] = Body;
    }

    // 0x0018bc90. gives the constraint to the group: a joint all its rows, a contact group one more row while the group
    // has room, going back on the heap while it has rows left. false when there is no room.
    UBOOL MdtSplitAddConstraint(MdtSplitGroup* Groups, INT Index, MdtConstraint* Constraint, const MdtWorld* World, McdHeap* Heap)
    {
        MdtSplitGroup& Group = Groups[Index];
        if (!MdtConstraintDCastContactGroup(Constraint))
        {
            Constraint->SplitRows = Constraint->MaxRows;
            Group.Rows += Constraint->MaxRows;
        }
        else
        {
            if (Group.Rows >= World->MaxPartitionRows)
                return 0;
            if (!Constraint->SplitRows)
                Constraint->SplitPriority -= World->SplitGroupPriority;
            Constraint->SplitRows++;
            Constraint->SplitPriority -= World->SplitRowPriority;
            Group.Rows++;
            if (Constraint->SplitRows < Constraint->MaxRows)
                McdHeapPush(Heap, Constraint);
        }
        if (Constraint->SplitGroup == -1)
        {
            Group.Constraints = static_cast<MdtConstraint**>(MeMemory.Resize(Group.Constraints,
                Group.NumConstraints * static_cast<INT>(sizeof(MdtConstraint*)) + static_cast<INT>(sizeof(MdtConstraint*))));
            Constraint->SplitGroup = Index;
            Group.Constraints[Group.NumConstraints++] = Constraint;
        }
        return 1;
    }

    // 0x0018bb90. moves everything in group From to group To.
    void MdtSplitMergeGroups(MdtSplitGroup* Groups, INT To, INT From)
    {
        MdtSplitGroup& Dest = Groups[To];
        MdtSplitGroup& Source = Groups[From];
        Dest.Bodies = static_cast<MdtBody**>(MeMemory.Resize(Dest.Bodies, (Dest.NumBodies + Source.NumBodies) * static_cast<INT>(sizeof(MdtBody*))));
        Dest.Constraints = static_cast<MdtConstraint**>(MeMemory.Resize(Dest.Constraints,
            (Source.NumConstraints + Dest.NumConstraints) * static_cast<INT>(sizeof(MdtConstraint*))));
        for (INT i = 0; i < Source.NumBodies; i++)
        {
            Dest.Bodies[Dest.NumBodies] = Source.Bodies[i];
            Dest.Bodies[Dest.NumBodies]->SplitGroup = To;
            Dest.NumBodies++;
        }
        for (INT i = 0; i < Source.NumConstraints; i++)
        {
            Dest.Constraints[Dest.NumConstraints] = Source.Constraints[i];
            Dest.Constraints[Dest.NumConstraints]->SplitGroup = To;
            Dest.NumConstraints++;
        }
        Dest.Rows += Source.Rows;
        if (Source.Bodies)
        {
            MeMemory.Destroy(Source.Bodies);
            Source.Bodies = nullptr;
        }
        Source.NumBodies = 0;
        if (Source.Constraints)
        {
            MeMemory.Destroy(Source.Constraints);
            Source.Constraints = nullptr;
        }
        Source.NumConstraints = 0;
        Source.Rows = 0;
    }

    // 0x0018ba00. cuts a contact group down to the rows it was given, shallowest contacts first: while few of its
    // contacts have friction (or none do) a frictionless contact goes, otherwise a contact loses its friction. the
    // xbox keeps both lists on the stack and does not bound its searches.
    // port: contacts of equal depth come out of our C library's qsort in another order than out of the pc's. nothing
    // reaches this in the game: the most rows a partition may have is never set lower than the 0x7ffffffc it starts at.
    void MdtSplitTrimContactGroup(MdtConstraint* Constraint, const MdtWorld* World)
    {
        MdtContactGroup* Group = reinterpret_cast<MdtContactGroup*>(MdtConstraintDCastContactGroup(Constraint));
        if (!Group)
            return;
        INT Count = Group->Count;
        TArray<MdtContact*> Contacts;
        TArray<INT> Removed;
        INT WithFriction = 0;
        for (MdtContact* Contact = Group->First; Contact; Contact = Contact->Next)
        {
            if (Contact->Params.Type)
                WithFriction++;
            Contacts.AddItem(Contact);
            Removed.AddItem(0);
        }
        const INT Total = Contacts.Num();
        PCQsort(Contacts.GetData(), Count, sizeof(MdtContact*), MdtSplitComparePenetration);
        for (INT Rows = Group->Base.MaxRows; Rows > Group->Base.SplitRows;)
        {
            if (static_cast<DOUBLE>(WithFriction) / Count < World->SplitFrictionShare || !WithFriction)
            {
                INT i = 0;
                while (i < Total && (Contacts[i]->Params.Type || Removed[i] == 1))
                    i++;
                if (i == Total)
                    break;
                MdtContactGroupDestroyContact(Group, Contacts[i]);
                Count--;
                Removed[i] = 1;
                Rows--;
            }
            else
            {
                INT i = 0;
                while (i < Total && (!Contacts[i]->Params.Type || Removed[i] == 1))
                    i++;
                if (i == Total)
                    break;
                Rows -= Contacts[i]->Params.Type == 1 ? 1 : 2;
                WithFriction--;
                Contacts[i]->Params.Type = 0;
            }
        }
    }
}

// 0x0018bd50 (name invented). splits the last partition, which has too many rows, into groups that fit: the
// constraints are taken highest rank first and join, or merge, the groups of their bodies. a contact group that
// would overflow two groups it joins is left out, and so is a body whose constraints all are. each group becomes a
// partition, and those that fit are offered to auto disable.
void MdtSplitLastPartition(MdtPartitionOutput* Output, const MdtWorld* World)
{
    const INT P = Output->NumPartitions - 1;
    MdtBody** Bodies = reinterpret_cast<MdtBody**>(Output->Bodies + Output->BodiesStart[P]);
    const INT NumBodies = Output->BodiesSize[P];
    MdtConstraint** Constraints = reinterpret_cast<MdtConstraint**>(Output->Constraints + Output->ConstraintsStart[P]);
    const INT NumConstraints = Output->ConstraintsSize[P];
    // the xbox keeps the heap and the groups on the stack
    TArray<void*> HeapMemory;
    HeapMemory.AddZeroed(NumConstraints + 1);
    McdHeap Heap;
    McdHeapInit(&Heap, HeapMemory.GetData(), NumConstraints + 1, MdtSplitHigherPriority);
    TArray<MdtSplitGroup> Groups;
    Groups.AddZeroed(NumBodies);
    INT NumGroups = 0;
    for (INT i = 0; i < NumBodies; i++)
        Bodies[i]->SplitGroup = -1;
    for (INT i = 0; i < NumConstraints; i++)
    {
        MdtConstraint* Constraint = Constraints[i];
        Constraint->SplitGroup = -1;
        Constraint->SplitRows = 0;
        MdtConstraint* Group = MdtConstraintDCastContactGroup(Constraint);
        if (Group)
            Constraint->MaxRows = MdtConstraintGetRowCount(Constraint);
        Constraint->SplitPriority = MdtSplitConstraintPriority(Constraint, World);
        if (!Group || Group->MaxRows > 0)
            McdHeapPush(&Heap, Constraint);
    }
    while (MdtConstraint* Constraint = static_cast<MdtConstraint*>(McdHeapPop(&Heap)))
    {
        MdtBody* Body1 = Constraint->Body[0];
        MdtBody* Body2 = Constraint->Body[1];
        const INT Group1 = Body1->SplitGroup;
        if (!Body2 || Body2->SplitGroup == Group1)
        {
            if (Group1 != -1)
                MdtSplitAddConstraint(Groups.GetData(), Group1, Constraint, World, &Heap);
            else
            {
                const INT New = NumGroups++;
                if (MdtSplitAddConstraint(Groups.GetData(), New, Constraint, World, &Heap))
                {
                    MdtSplitAddBody(Groups.GetData(), New, Body1);
                    if (Body2)
                        MdtSplitAddBody(Groups.GetData(), New, Body2);
                }
            }
            continue;
        }
        const INT Group2 = Body2->SplitGroup;
        if (Group1 == -1)
        {
            if (MdtSplitAddConstraint(Groups.GetData(), Group2, Constraint, World, &Heap))
                MdtSplitAddBody(Groups.GetData(), Group2, Body1);
        }
        else if (Group2 == -1)
        {
            if (MdtSplitAddConstraint(Groups.GetData(), Group1, Constraint, World, &Heap))
                MdtSplitAddBody(Groups.GetData(), Group1, Body2);
        }
        else if (Groups[Group2].Rows + Groups[Group1].Rows + 1 < World->MaxPartitionRows || !MdtConstraintDCastContactGroup(Constraint))
        {
            MdtSplitMergeGroups(Groups.GetData(), Group1, Group2);
            MdtSplitAddConstraint(Groups.GetData(), Group1, Constraint, World, &Heap);
        }
    }

    // the old partition goes and each group is added in its place
    Output->NumPartitions--;
    Output->TotalBodies -= Output->BodiesSize[P];
    Output->TotalConstraints -= Output->ConstraintsSize[P];
    Output->TotalRows -= Output->Info[P].RowCount;
    Output->TotalJoints -= Output->Info[P].JointCount;
    Output->TotalContacts -= Output->Info[P].ContactCount;
    for (INT g = 0; g < NumGroups; g++)
    {
        MdtSplitGroup& Group = Groups[g];
        if (Group.NumBodies <= 0)
            continue;
        const INT N = Output->NumPartitions;
        Output->BodiesSize[N] = 0;
        Output->ConstraintsSize[N] = 0;
        MdtPartitionInfoReset(&Output->Info[N]);
        Output->BodiesStart[N] = Output->TotalBodies;
        Output->ConstraintsStart[N] = Output->TotalConstraints;
        for (INT i = 0; i < Group.NumBodies; i++)
        {
            MdtBody* Body = Group.Bodies[i];
            Body->Unknown1E8 = Output->BodiesSize[N];
            Body->Unknown1E4 = Output->BodiesSize[N] + Output->BodiesStart[N];
            Body->Unknown1E0 = N;
            Output->Bodies[Output->TotalBodies++] = Body;
            Output->BodiesSize[N]++;
        }
        for (INT i = 0; i < Group.NumConstraints; i++)
        {
            MdtConstraint* Constraint = Group.Constraints[i];
            MdtSplitTrimContactGroup(Constraint, World);
            Output->Constraints[Output->TotalConstraints++] = Constraint;
            Output->ConstraintsSize[N]++;
            MdtPartitionInfoAddConstraint(&Output->Info[N], Constraint);
        }
        MdtPartitionInfo& Info = Output->Info[N];
        if (Info.RowCount % 4)
            Info.RowCount = Info.RowCount - Info.RowCount % 4 + 4;
        Output->TotalRows += Info.RowCount;
        Output->TotalContacts += Info.ContactCount;
        Output->TotalJoints += Info.JointCount;
        Output->NumPartitions++;
        if (Info.RowCount <= World->MaxPartitionRows)
            MdtAutoDisableLastPartition(Output, World);
    }
    for (INT g = 0; g < NumGroups; g++)
    {
        if (Groups[g].Bodies)
            MeMemory.Destroy(Groups[g].Bodies);
        if (Groups[g].Constraints)
            MeMemory.Destroy(Groups[g].Constraints);
    }
}

// 0x0018e7f0. karma's partition callback: a partition with no moving body is disabled and taken back out, a moving
// one with too many rows is split.
void MdtAutoDisableLastPartition(MdtPartitionOutput* Output, const MdtWorld* World)
{
    const INT P = Output->NumPartitions - 1;
    UBOOL Moving = !World->AutoDisable;
    for (INT i = Output->BodiesStart[P]; !Moving && i < Output->BodiesStart[P] + Output->BodiesSize[P]; i++)
        if (MdtBodyIsMoving(static_cast<MdtBody*>(Output->Bodies[i]), World))
            Moving = 1;
    if (Moving)
    {
        if (Output->Info[P].RowCount > World->MaxPartitionRows)
            MdtSplitLastPartition(Output, World);
        return;
    }
    for (INT i = Output->BodiesStart[P]; i < Output->BodiesStart[P] + Output->BodiesSize[P]; i++)
    {
        MdtBody* Body = static_cast<MdtBody*>(Output->Bodies[i]);
        MdtBodyDisable(Body);
        MdtBodyResetForces(Body);
        MdtBodyResetImpulses(Body);
    }
    Output->NumPartitions--;
    Output->TotalBodies -= Output->BodiesSize[P];
    Output->TotalConstraints -= Output->ConstraintsSize[P];
    Output->TotalRows -= Output->Info[P].RowCount;
    Output->TotalJoints -= Output->Info[P].JointCount;
    Output->TotalContacts -= Output->Info[P].ContactCount;
}
