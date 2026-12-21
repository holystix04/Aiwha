#include "Core.h"
#include "Karma.h"

// 0x00192060. with OwnsParts the joints, models and bodies go too, then any geometry nothing else uses.
void MeAssetInstanceDestroy(MeAssetInstance* Instance)
{
    if (Instance->OwnsParts)
    {
        MeHashIterator It;
        MeHashIteratorInit(&It, Instance->Joints);
        while (MdtConstraint* Constraint = static_cast<MdtConstraint*>(MeHashIteratorGetNext(&It)))
        {
            MdtConstraintDisable(Constraint);
            MdtConstraintDestroy(Constraint);
        }
        MeHashIteratorInit(&It, Instance->Models);
        while (McdModel* Model = static_cast<McdModel*>(MeHashIteratorGetNext(&It)))
        {
            FLOAT* TM = nullptr;
            if (McdModelGetSpace(Model))
            {
                McdSpaceRemoveModel(Model);
                MstBridgeUpdateContacts(Instance->Bridge, Instance->Space, Instance->World);
            }
            if (MdtBody* Body = McdModelGetBody(Model))
            {
                MdtBodyDisable(Body);
                MdtBodyDestroy(Body);
            }
            else
            {
                TM = McdModelGetTransformPtr(Model);
            }
            McdModelDestroy(Model);
            if (TM)
                MeMemory.DestroyAligned(TM);
        }
        MeHashIteratorInit(&It, Instance->Geometries);
        while (McdGeometry* Geometry = static_cast<McdGeometry*>(MeHashIteratorGetNext(&It)))
        {
            McdGeometryDecrementReferenceCount(Geometry);
            McdGMDestroyGeometry(Instance->Factory->Factory, Geometry);
        }
    }
    MeHashDestroy(Instance->Geometries);
    MeHashDestroy(Instance->Models);
    MeHashDestroy(Instance->Joints);
    MeMemory.Destroy(Instance);
}

// 0x001921c0, shared with MeFAssetLookupGeometry
McdModel* MeAssetInstanceGetModel(MeAssetInstance* Instance, const char* Name)
{
    return static_cast<McdModel*>(MeHashLookup(Name, Instance->Models));
}

// 0x001921e0, shared with MeFAssetLookupModel
MdtConstraint* MeAssetInstanceGetJoint(MeAssetInstance* Instance, const char* Name)
{
    return static_cast<MdtConstraint*>(MeHashLookup(Name, Instance->Joints));
}

// 0x00192200
void MeAssetInstanceGetGeometryIterator(MeAssetInstance* Instance, MeHashIterator* It)
{
    MeHashIteratorInit(It, Instance->Geometries);
}

namespace
{
    // name invented. pc (engine 0x105ffb00): the axes a joint's end gives its constraint. for a car wheel (type 1) the
    // first is orthogonal x primary and the second is primary.
    void JointGetAxes(MeFJoint* Joint, INT Type, INT End, FLOAT* First, FLOAT* Second)
    {
        if (Type != 1)
        {
            MeFJointGetPrimaryAxis(Joint, End, First);
            MeFJointGetOrthogonalAxis(Joint, End, Second);
            return;
        }
        FLOAT O[3];
        MeFJointGetPrimaryAxis(Joint, End, Second);
        MeFJointGetOrthogonalAxis(Joint, End, O);
        for (INT i = 0; i < 3; i++)
        {
            const INT J = (i + 1) % 3;
            const INT K = (i + 2) % 3;
            First[i] = static_cast<FLOAT>(static_cast<DOUBLE>(O[J]) * Second[K] - static_cast<DOUBLE>(O[K]) * Second[J]);
        }
    }
}

// 0x00196f30. TM places a joint end whose body is the world (a car wheel's axes are not turned there).
MdtConstraint* MdtConstraintCreateFromMeFJoint(MeFJoint* Joint, MdtWorld* World, McdModel* Model1, McdModel* Model2, const FLOAT* TM)
{
    const INT Type = MeFJointGetType(Joint);
    MdtBody* Body1 = Model1 ? McdModelGetBody(Model1) : nullptr;
    MdtBody* Body2 = Model2 ? McdModelGetBody(Model2) : nullptr;
    // which end of the joint each body takes
    INT End1 = 0;
    INT End2 = 1;
    if (!Body1)
    {
        if (!Body2)
        {
            MeWarning(0, "MdtConstraintCreateFromMeFJoint: Both bodies cannot be NULL.");
            return nullptr;
        }
        Body1 = Body2;
        Body2 = nullptr;
        End1 = 1;
        End2 = 0;
    }
    else if (Body1 == Body2)
    {
        MeWarning(0, "MdtConstraintCreateFromMeFJoint: Both bodies the same.");
        return nullptr;
    }

    MdtConstraint* Constraint;
    switch (Type)
    {
    case 3:
        Constraint = &MdtBSJointCreate(World)->Base;
        break;
    case 5:
        Constraint = MdtUniversalCreate(World);
        break;
    case 6:
        Constraint = &MdtRPROJointCreate(World)->Base;
        break;
    case 2:
        Constraint = &MdtHingeCreate(World)->Base;
        break;
    case 1:
        Constraint = &MdtCarWheelCreate(World)->Base;
        // a car wheel takes its ends the other way round when it has two bodies
        if (Body2)
        {
            MdtBody* Body = Body1;
            Body1 = Body2;
            Body2 = Body;
            End1 = !End1;
            End2 = !End2;
        }
        break;
    case 4:
        Constraint = &MdtConeLimitCreate(World)->Base;
        break;
    case 7:
        Constraint = &MdtPrismaticCreate(World)->Base;
        break;
    case 8:
        Constraint = &MdtSkeletalCreate(World)->Base;
        break;
    case 9:
        Constraint = &MdtAngular3Create(World)->Base;
        break;
    case 10:
        Constraint = &MdtSpring6Create(World)->Base;
        break;
    default:
        MeWarning(0, "MdtConstraintCreateFromMeFJoint: Unknown joint type.");
        return nullptr;
    }
    MdtConstraintSetBodies(Constraint, Body1, Body2);

    FLOAT Pos[3];
    FLOAT Primary[3];
    FLOAT Orthogonal[3];
    MeFJointGetPosition(Joint, End1, Pos);
    JointGetAxes(Joint, Type, End1, Primary, Orthogonal);
    MdtConstraintBodySetPositionRel(Constraint, 0, Pos[0], Pos[1], Pos[2]);
    MdtConstraintBodySetAxesRel(Constraint, 0, Primary[0], Primary[1], Primary[2], Orthogonal[0], Orthogonal[1], Orthogonal[2]);
    if (!Body2)
    {
        // the world end is placed by the other end's part (or this end's when it has none), then TM
        INT End = End2;
        MeFPart* Part = MeFJointGetPart(Joint, End2);
        if (!Part)
        {
            End = End1;
            Part = MeFJointGetPart(Joint, End1);
        }
        FLOAT PartPos[3];
        FLOAT PartPrimary[3];
        FLOAT PartOrthogonal[3];
        MeFJointGetPosition(Joint, End, PartPos);
        const FLOAT* PartTM = MeFPartGetTransformPtr(Part);
        MeFJointGetPrimaryAxis(Joint, End, PartPrimary);
        MeFJointGetOrthogonalAxis(Joint, End, PartOrthogonal);
        FLOAT Combined[16];
        if (TM)
        {
            MeMatrix4MultiplyMatrix(Combined, PartTM, TM);
            PartTM = Combined;
        }
        FLOAT WorldPos[3];
        MeMatrix4TMTransform(WorldPos, PartTM, PartPos);
        MdtConstraintBodySetPosition(Constraint, 1, WorldPos[0], WorldPos[1], WorldPos[2]);
        MeMatrix4TMRotate(Primary, PartTM, PartPrimary);
        MeMatrix4TMRotate(Orthogonal, PartTM, PartOrthogonal);
        MdtConstraintBodySetAxes(Constraint, 1, Primary[0], Primary[1], Primary[2], Orthogonal[0], Orthogonal[1], Orthogonal[2]);
    }
    else
    {
        MeFJointGetPosition(Joint, End2, Pos);
        JointGetAxes(Joint, Type, End2, Primary, Orthogonal);
        MdtConstraintBodySetPositionRel(Constraint, 1, Pos[0], Pos[1], Pos[2]);
        MdtConstraintBodySetAxesRel(Constraint, 1, Primary[0], Primary[1], Primary[2], Orthogonal[0], Orthogonal[1], Orthogonal[2]);
    }

    if (Type == 3)
    {
        MdtConstraintDCastBSJoint(Constraint);
    }
    else if (Type == 5)
    {
        MdtConstraintDCastUniversal(Constraint);
    }
    else if (Type == 6)
    {
        MdtRPROJoint* Rpro = MdtConstraintDCastRPROJoint(Constraint);
        FLOAT Force[3] = { 0.f, 0.f, 0.f };
        MeFJointGetReal(Joint, 17, &Force[0]);
        MeFJointGetReal(Joint, 18, &Force[1]);
        MeFJointGetReal(Joint, 19, &Force[2]);
        MdtRPROJointSetLinearMaxForce(Rpro, Force[0], Force[1], Force[2]);
        MeFJointGetReal(Joint, 20, &Force[0]);
        MeFJointGetReal(Joint, 21, &Force[1]);
        MeFJointGetReal(Joint, 22, &Force[2]);
        MdtRPROJointSetAngularMaxForce(Rpro, Force[0], Force[1], Force[2]);
    }
    else if (Type == 4)
    {
        MdtConeLimit* Cone = MdtConstraintDCastConeLimit(Constraint);
        FLOAT Real = 0.f;
        MeFJointGetReal(Joint, 0, &Real);
        MdtConeLimitSetConeHalfAngle(Cone, Real);
        MeFJointGetReal(Joint, 3, &Real);
        MdtConeLimitSetStiffness(Cone, Real);
    }
    else if (Type == 1)
    {
        MdtCarWheel* Wheel = MdtConstraintDCastCarWheel(Constraint);
        INT Lock = 0;
        FLOAT Stiffness = 0.f;
        FLOAT Damping = 0.f;
        FLOAT Softness = 0.f;
        FLOAT Low = 0.f;
        FLOAT High = 0.f;
        FLOAT Reference = 0.f;
        MeFJointGetInt(Joint, 28, &Lock);
        MdtCarWheelSetSteeringLock(Wheel, Lock);
        MeFJointGetReal(Joint, 3, &Stiffness);
        MeFJointGetReal(Joint, 9, &Damping);
        MeFJointGetReal(Joint, 4, &Softness);
        MeFJointGetReal(Joint, 1, &Low);
        MeFJointGetReal(Joint, 0, &High);
        MeFJointGetReal(Joint, 25, &Reference);
        MdtCarWheelSetSuspension(Wheel, Stiffness, Damping, Softness, Low, High, Reference);
    }
    else if (Type == 7)
    {
        // the hinge's limit setup again
        MdtLimit* Limit = MdtPrismaticGetLimit(MdtConstraintDCastPrismatic(Constraint));
        MdtSingleLimit* Upper = MdtLimitGetUpperLimit(Limit);
        MdtSingleLimit* Lower = MdtLimitGetLowerLimit(Limit);
        FLOAT Real = 0.f;
        FLOAT MaxForce = 0.f;
        INT Int = 0;
        MeFJointGetReal(Joint, 0, &Real);
        MdtSingleLimitSetStop(Upper, Real);
        MeFJointGetReal(Joint, 1, &Real);
        MdtSingleLimitSetStop(Lower, Real);
        MeFJointGetReal(Joint, 3, &Real);
        MdtSingleLimitSetStiffness(Upper, Real);
        MeFJointGetReal(Joint, 4, &Real);
        MdtSingleLimitSetStiffness(Lower, Real);
        MeFJointGetInt(Joint, 15, &Int);
        MdtLimitSetLimited(Limit, Int);
        MeFJointGetReal(Joint, 23, &Real);
        MeFJointGetReal(Joint, 17, &MaxForce);
        MdtLimitSetLimitedForceMotor(Limit, Real, MaxForce);
        MeFJointGetInt(Joint, 16, &Int);
        MdtLimitActivateMotor(Limit, Int);
    }
    else if (Type == 10)
    {
        MdtSpring6* Spring = MdtConstraintDCastSpring6(Constraint);
        // the joint's values 3 to 14 in threes: linear stiffness, angular stiffness, linear damping, angular damping
        void (*const Setters[4])(MdtSpring6*, INT, FLOAT) = { MdtSpring6SetLinearStiffness, MdtSpring6SetAngularStiffness,
            MdtSpring6SetLinearDamping, MdtSpring6SetAngularDamping };
        FLOAT Values[3] = { 0.f, 0.f, 0.f };
        for (INT s = 0; s < 4; s++)
        {
            for (INT i = 0; i < 3; i++)
                MeFJointGetReal(Joint, 3 + s * 3 + i, &Values[i]);
            for (INT i = 0; i < 3; i++)
                Setters[s](Spring, i, Values[i]);
        }
    }
    else if (Type == 9)
    {
        MdtAngular3* Angular = MdtConstraintDCastAngular3(Constraint);
        INT Int = 0;
        FLOAT Real = 0.f;
        MeFJointGetInt(Joint, 28, &Int);
        MdtAngular3EnableRotation(Angular, Int);
        MeFJointGetReal(Joint, 3, &Real);
        MdtAngular3SetStiffness(Angular, Real);
        MeFJointGetReal(Joint, 9, &Real);
        MdtAngular3SetDamping(Angular, Real);
    }
    else if (Type == 2)
    {
        MdtLimit* Limit = MdtHingeGetLimit(MdtConstraintDCastHinge(Constraint));
        MdtSingleLimit* Upper = MdtLimitGetUpperLimit(Limit);
        MdtSingleLimit* Lower = MdtLimitGetLowerLimit(Limit);
        FLOAT Real = 0.f;
        FLOAT MaxForce = 0.f;
        INT Int = 0;
        MeFJointGetReal(Joint, 0, &Real);
        MdtSingleLimitSetStop(Upper, Real);
        MeFJointGetReal(Joint, 1, &Real);
        MdtSingleLimitSetStop(Lower, Real);
        MeFJointGetReal(Joint, 3, &Real);
        MdtSingleLimitSetStiffness(Upper, Real);
        MeFJointGetReal(Joint, 4, &Real);
        MdtSingleLimitSetStiffness(Lower, Real);
        MeFJointGetInt(Joint, 15, &Int);
        MdtLimitSetLimited(Limit, Int);
        MeFJointGetReal(Joint, 23, &Real);
        MeFJointGetReal(Joint, 17, &MaxForce);
        MdtLimitSetLimitedForceMotor(Limit, Real, MaxForce);
        MeFJointGetInt(Joint, 16, &Int);
        MdtLimitActivateMotor(Limit, Int);
    }
    else if (Type == 8)
    {
        MdtSkeletal* Skeletal = MdtConstraintDCastSkeletal(Constraint);
        // the xbox passes types 0 to 3 through and anything else as whatever is on the stack
        INT Enum = 0;
        FLOAT Real = 0.f;
        MeFJointGetEnum(Joint, 26, &Enum);
        MdtSkeletalSetConeType(Skeletal, Enum);
        MeFJointGetReal(Joint, 0, &Real);
        MdtSkeletalSetConeHalfAngleX(Skeletal, Real);
        MeFJointGetReal(Joint, 1, &Real);
        MdtSkeletalSetConeHalfAngleY(Skeletal, Real);
        MeFJointGetReal(Joint, 3, &Real);
        MdtSkeletalSetConeStiffness(Skeletal, Real);
        MeFJointGetReal(Joint, 9, &Real);
        MdtSkeletalSetConeDamping(Skeletal, Real);
        MeFJointGetEnum(Joint, 27, &Enum);
        MdtSkeletalSetTwistType(Skeletal, Enum);
        MeFJointGetReal(Joint, 2, &Real);
        MdtSkeletalSetTwistHalfAngle(Skeletal, Real);
        MeFJointGetReal(Joint, 4, &Real);
        MdtSkeletalSetTwistStiffness(Skeletal, Real);
        MeFJointGetReal(Joint, 10, &Real);
        MdtSkeletalSetTwistDamping(Skeletal, Real);
        if (!Body2)
        {
            // a body jointed to the world gets its smallest inertia raised past the others
            MdtBody* Body = MdtConstraintGetBody(Constraint, 0);
            FLOAT Inertia[9];
            MdtBodyGetInertiaTensor(Body, Inertia);
            if (Inertia[0] < Inertia[4] && Inertia[0] < Inertia[8])
            {
                Inertia[0] = (Inertia[4] < Inertia[8] ? Inertia[4] : Inertia[8]) * 1.1f;
                MdtBodySetInertiaTensor(Body, Inertia);
                MeWarning(0, "AF: Modified Inertia for Skeletal to World");
            }
        }
    }
    return Constraint;
}
