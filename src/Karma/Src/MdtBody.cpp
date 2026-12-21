#include <cfloat>
#include <cmath>

#include "Core.h"
#include "Karma.h"

namespace
{
    const void* DictKey(INT Key)
    {
        return reinterpret_cast<const void*>(static_cast<PTRINT>(Key));
    }

    // pc (engine 0x10595c30, 0x10578ea0): not a number gives the most
    FLOAT Clamp(FLOAT Value, FLOAT Min, FLOAT Max)
    {
        const FLOAT Capped = Value < Max ? Value : Max;
        return Capped < Min ? Min : Capped;
    }

    // Offset, in the body's frame, as a world point. pc (engine 0x10594b90, 0x10595740): the sum is a double.
    void TransformPoint(FLOAT* Out, const FLOAT* TM, const FLOAT* Offset)
    {
        for (INT i = 0; i < 3; i++)
            Out[i] = static_cast<FLOAT>(static_cast<DOUBLE>(TM[4 + i]) * Offset[1] + static_cast<DOUBLE>(TM[i]) * Offset[0]
                + static_cast<DOUBLE>(TM[8 + i]) * Offset[2] + TM[12 + i]);
    }

    // 0x00185230. the center of mass follows the body's transform.
    void MdtBodyUpdateComTM(MdtBody* Body)
    {
        for (INT i = 0; i < 16; i++)
            Body->ComTM[i] = Body->TM[i];
        if (Body->HasComOffset)
            TransformPoint(Body->ComTM + 12, Body->TM, Body->ComOffset);
        MeQuaternionFromTM(Body->Quaternion, Body->TM);
    }

    // 0x00185e70. the inverse of the symmetric inertia tensor. REAL is what the terms are kept in: DOUBLE for the
    // library's own copy, pc (engine 0x10595dc0), FLOAT for the one the compiler made for the engine's calls, pc
    // (engine 0x10578c70), which is sse code.
    template<typename REAL>
    void MdtBodyUpdateInvInertia(MdtBody* Body)
    {
        const FLOAT (*I)[4] = Body->Inertia;
        const REAL I00 = I[0][0];
        const REAL I10 = I[1][0];
        const REAL I11 = I[1][1];
        const REAL I20 = I[2][0];
        const REAL I21 = I[2][1];
        const REAL I22 = I[2][2];
        const REAL A = I20 * I21 - I22 * I10;
        const FLOAT B = static_cast<FLOAT>(I10 * I21 - I20 * I11);
        const FLOAT D = static_cast<FLOAT>(I22 * I11);
        const FLOAT InvDet = static_cast<FLOAT>(REAL(1) / ((D - I21 * I21) * I00 + A * I10 + B * I20));
        FLOAT (*Inv)[4] = Body->InvInertia;
        Inv[0][0] = static_cast<FLOAT>((D - I[1][2] * I21) * InvDet);
        Inv[0][1] = static_cast<FLOAT>(A * InvDet);
        Inv[0][2] = B * InvDet;
        Inv[1][1] = static_cast<FLOAT>((I22 * I00 - I20 * I20) * InvDet);
        Inv[1][2] = static_cast<FLOAT>((I20 * I10 - I00 * I21) * InvDet);
        Inv[2][2] = static_cast<FLOAT>((I11 * I00 - I10 * I10) * InvDet);
        Inv[1][0] = Inv[0][1];
        Inv[2][0] = Inv[0][2];
        Inv[2][1] = Inv[1][2];
    }
}

// 0x001868b0
MdtBody* MdtBodyCreate(MdtWorld* World)
{
    MdtBody* Body = static_cast<MdtBody*>(MePools.GetStruct(&World->BodyPool));
    if (!Body)
        return nullptr;
    Body->World = World;
    Body->Tag = 100;
    Body->Unknown4 = 0xf0;
    Body->Key = 0;
    Body->Model = nullptr;
    Body->EnabledFlags = 0;
    MdtBodyReset(Body);
    MeDictNodeInit(&Body->WorldNode, nullptr);
    Body->WorldNode.Data = Body;
    MeDictNodeInit(&Body->EnabledNode, nullptr);
    Body->EnabledNode.Data = Body;
    MeDictInsert(&World->Bodies, &Body->WorldNode, DictKey(Body->Key));
    MeDictInit(&Body->Constraints, 1000000, MeDictCompareKeys);
    MeDictAllowDupes(&Body->Constraints);
    World->BodyCount++;
    return Body;
}

// 0x001866b0. a disabled unit body: a sphere's inertia, at the origin, not moving.
void MdtBodyReset(MdtBody* Body)
{
    MdtWorld* World = Body->World;
    if (Body->EnabledFlags & 1)
        MdtBodyDisable(Body);
    Body->Flags = 0;
    Body->InvMass = 1.f / World->MassScale;
    for (INT i = 0; i < 4; i++)
    {
        Body->Force[i] = 0.f;
        Body->Torque[i] = 0.f;
        for (INT Row = 0; Row < 3; Row++)
        {
            Body->InvInertia[Row][i] = 0.f;
            Body->Inertia[Row][i] = 0.f;
        }
        Body->LinearVelocity[i] = 0.f;
        Body->AngularVelocity[i] = 0.f;
        Body->Quaternion[i] = 0.f;
        Body->Acceleration[i] = 0.f;
        Body->AngularAcceleration[i] = 0.f;
        Body->FastSpinAxis[i] = 0.f;
        Body->Impulse[i] = 0.f;
        Body->AngularImpulse[i] = 0.f;
    }
    Body->HasImpulse = 0;
    Body->Quaternion[0] = 1.f;
    const FLOAT Inertia = World->MassScale * 0.4f;
    Body->Inertia[2][2] = Inertia;
    Body->Inertia[1][1] = Inertia;
    Body->Inertia[0][0] = Inertia;
    Body->FastSpinAxis[1] = 1.f;
    Body->FastSpinAxis[0] = 0.f;
    Body->FastSpinAxis[2] = 0.f;
    const FLOAT InvInertia = static_cast<FLOAT>(1.0 / (static_cast<DOUBLE>(World->MassScale) * 0.4f));
    Body->InvInertia[2][2] = InvInertia;
    Body->InvInertia[1][1] = InvInertia;
    Body->InvInertia[0][0] = InvInertia;
    for (INT i = 0; i < 16; i++)
    {
        Body->ComTM[i] = i % 5 == 0 ? 1.f : 0.f;
        Body->TM[i] = i % 5 == 0 ? 1.f : 0.f;
    }
    Body->ComOffset[0] = 0.f;
    Body->ComOffset[1] = 0.f;
    Body->ComOffset[2] = 0.f;
    Body->HasComOffset = 0;
    Body->Unknown1E4 = -1;
    Body->Unknown1E8 = -1;
    Body->Unknown1E0 = -1;
    Body->Mass = World->MassScale;
    Body->EnabledFlags = 0;
    Body->LinearDamping = 0.f;
    Body->AngularDamping = 0.f;
    Body->AliveTime = 0.f;
    Body->UserData = nullptr;
    Body->Unknown238 = FLT_MAX;
}

// 0x00186610. destroys the body's constraints too.
void MdtBodyDestroy(MdtBody* Body)
{
    MdtWorld* World = Body->World;
    MeDictDelete(&World->Bodies, &Body->WorldNode);
    for (MeDictNode* Node = MeDictFirst(&Body->Constraints); Node;)
    {
        MdtConstraint* Constraint = static_cast<MdtConstraint*>(Node->Data);
        Node = MeDictNext(&Body->Constraints, Node);
        MdtConstraintDisable(Constraint);
        MdtConstraintDestroy(Constraint);
    }
    if (Body->EnabledFlags & 1)
        MdtBodyDisable(Body);
    Body->Tag = -1;
    World->BodyCount--;
    MePools.PutStruct(&World->BodyPool, Body);
}

// 0x00185bc0. the centre of mass in the world.
void MdtBodyGetCenterOfMassPosition(MdtBody* Body, FLOAT* Position)
{
    TransformPoint(Position, Body->TM, Body->ComOffset);
}

// 0x00186200
void MdtBodyEnable(MdtBody* Body)
{
    if (!(Body->EnabledFlags & 1))
    {
        MeDictInsert(&Body->World->EnabledBodies, &Body->EnabledNode, DictKey(Body->Key));
        Body->EnabledFlags |= 1;
        Body->World->EnabledBodyCount++;
        if (Body->World->BodyEnableCB)
            Body->World->BodyEnableCB(Body);
    }
    Body->AliveTime = 0.f;
    Body->EnabledFlags &= ~4;
}

// 0x00186190
void MdtBodyDisable(MdtBody* Body)
{
    if (!(Body->EnabledFlags & 1))
        return;
    MeDictDelete(&Body->World->EnabledBodies, &Body->EnabledNode);
    Body->EnabledFlags &= ~5;
    Body->AliveTime = 0.f;
    Body->Unknown1E0 = -1;
    Body->World->EnabledBodyCount--;
    if (Body->World->BodyDisableCB)
        Body->World->BodyDisableCB(Body);
}

// 0x00186280
UBOOL MdtBodyIsEnabled(MdtBody* Body)
{
    return Body->EnabledFlags & 1;
}

// 0x00185c60
void MdtBodySetTransform(MdtBody* Body, const FLOAT* TM)
{
    for (INT i = 0; i < 16; i++)
        Body->TM[i] = TM[i];
    MdtBodyUpdateComTM(Body);
}

// 0x001859e0. the copy is 0x0018d050.
void MdtBodyGetTransform(MdtBody* Body, FLOAT* TM)
{
    memcpy(TM, Body->TM, sizeof(Body->TM));
}

// 0x001859d0
FLOAT* MdtBodyGetTransformPtr(MdtBody* Body)
{
    return Body->TM;
}

// 0x00185a60. w first.
void MdtBodyGetQuaternion(MdtBody* Body, FLOAT* Q)
{
    Q[0] = Body->Quaternion[0];
    Q[1] = Body->Quaternion[1];
    Q[2] = Body->Quaternion[2];
    Q[3] = Body->Quaternion[3];
}

// 0x00185a90
void MdtBodyGetLinearVelocity(MdtBody* Body, FLOAT* Velocity)
{
    Velocity[0] = Body->LinearVelocity[0];
    Velocity[1] = Body->LinearVelocity[1];
    Velocity[2] = Body->LinearVelocity[2];
}

// 0x00185ad0
void MdtBodyGetAngularVelocity(MdtBody* Body, FLOAT* Velocity)
{
    Velocity[0] = Body->AngularVelocity[0];
    Velocity[1] = Body->AngularVelocity[1];
    Velocity[2] = Body->AngularVelocity[2];
}

// 0x00185ac0
FLOAT* MdtBodyGetLinearVelocityPtr(MdtBody* Body)
{
    return Body->LinearVelocity;
}

// 0x00185b00
FLOAT* MdtBodyGetAngularVelocityPtr(MdtBody* Body)
{
    return Body->AngularVelocity;
}

// 0x00185b10. the velocity of a world point moving with the body.
// pc (engine 0x105953d0): doubles, but the first two cross terms are stored as floats before the body's own is added
void MdtBodyGetVelocityAtPoint(MdtBody* Body, const FLOAT* Point, FLOAT* Velocity)
{
    const DOUBLE X = static_cast<DOUBLE>(Point[0]) - Body->ComTM[12];
    const DOUBLE Y = static_cast<DOUBLE>(Point[1]) - Body->ComTM[13];
    const DOUBLE Z = static_cast<DOUBLE>(Point[2]) - Body->ComTM[14];
    const FLOAT* W = Body->AngularVelocity;
    const FLOAT CX = static_cast<FLOAT>(Z * W[1] - Y * W[2]);
    const FLOAT CY = static_cast<FLOAT>(X * W[2] - Z * W[0]);
    Velocity[0] = CX + Body->LinearVelocity[0];
    Velocity[1] = CY + Body->LinearVelocity[1];
    Velocity[2] = static_cast<FLOAT>(Y * W[0] - X * W[1] + Body->LinearVelocity[2]);
}

// 0x0007f0c6, an LTCG copy of the library's. kept within a factor of 100 of the world's mass unit.
void MdtBodySetMass(MdtBody* Body, FLOAT Mass)
{
    Body->Mass = Mass;
    const FLOAT Scale = Body->World->MassScale;
    const FLOAT Clamped = Clamp(Mass, Scale * 0.01f, Scale * 100.f);
    Body->Mass = Clamped;
    Body->InvMass = 1.f / Clamped;
}

namespace
{
    // the diagonal is kept within a factor of 100 of the world's units
    template<typename REAL>
    void SetInertiaTensor(MdtBody* Body, const FLOAT* Inertia)
    {
        MdtWorld* World = Body->World;
        const REAL Scale = static_cast<REAL>(World->MassScale) * World->LengthScale * World->LengthScale;
        const FLOAT Max = static_cast<FLOAT>(Scale * 100.f);
        const FLOAT Min = static_cast<FLOAT>(Scale * 0.01f);
        Body->Inertia[0][0] = Clamp(Inertia[0], Min, Max);
        Body->Inertia[2][0] = Inertia[6];
        Body->Inertia[1][0] = Inertia[3];
        Body->Inertia[1][1] = Clamp(Inertia[4], Min, Max);
        Body->Inertia[0][1] = Inertia[1];
        Body->Inertia[0][2] = Inertia[2];
        Body->Inertia[2][1] = Inertia[7];
        Body->Inertia[2][2] = Clamp(Inertia[8], Min, Max);
        Body->Inertia[1][2] = Inertia[5];
        MdtBodyUpdateInvInertia<REAL>(Body);
    }
}

// 0x00185f60, pc (engine 0x10595c30)
void MdtBodySetInertiaTensor(MdtBody* Body, const FLOAT* Inertia)
{
    SetInertiaTensor<DOUBLE>(Body, Inertia);
}

// 0x0007eeb5, pc (engine 0x10578c70; name invented). the LTCG copy the engine's own calls go to.
void MdtBodySetInertiaTensorEngine(MdtBody* Body, const FLOAT* Inertia)
{
    SetInertiaTensor<FLOAT>(Body, Inertia);
}

// 0x00185a10. as nine floats, row by row.
void MdtBodyGetInertiaTensor(MdtBody* Body, FLOAT* Inertia)
{
    for (INT Row = 0; Row < 3; Row++)
        for (INT Col = 0; Col < 3; Col++)
            Inertia[Row * 3 + Col] = Body->Inertia[Row][Col];
}

// 0x00186110. ignored once the body has constraints.
void MdtBodySetCenterOfMassRelativePosition(MdtBody* Body, const FLOAT* Pos)
{
    if (Body->Constraints.NodeCount)
        return;
    Body->ComOffset[0] = Pos[0];
    Body->ComOffset[1] = Pos[1];
    Body->ComOffset[2] = Pos[2];
    Body->HasComOffset = Pos[0] != 0.f || Pos[1] != 0.f || Pos[2] != 0.f;
    MdtBodyUpdateComTM(Body);
}

// 0x00185df0
void MdtBodySetLinearVelocityDamping(MdtBody* Body, FLOAT Damping)
{
    Body->LinearDamping = Damping;
}

// 0x00185e10
void MdtBodySetAngularVelocityDamping(MdtBody* Body, FLOAT Damping)
{
    Body->AngularDamping = Damping;
}

// 0x00188350
void MdtBodyGetPosition(MdtBody* Body, FLOAT* Pos)
{
    Pos[0] = Body->TM[12];
    Pos[1] = Body->TM[13];
    Pos[2] = Body->TM[14];
}

// 0x00185c90
void MdtBodySetPosition(MdtBody* Body, FLOAT X, FLOAT Y, FLOAT Z)
{
    Body->TM[12] = X;
    Body->TM[13] = Y;
    Body->TM[14] = Z;
    MdtBodyUpdateComTM(Body);
}

// 0x00185cc0. a quaternion that is not nearly zero or already unit length is normalized first.
// pc (engine 0x10595900): the length squared is stored as a float, the scale stays a double
void MdtBodySetQuaternion(MdtBody* Body, FLOAT W, FLOAT X, FLOAT Y, FLOAT Z)
{
    FLOAT Q[4] = { W, X, Y, Z };
    const FLOAT Mag = static_cast<FLOAT>(static_cast<DOUBLE>(W) * W + static_cast<DOUBLE>(X) * X + static_cast<DOUBLE>(Y) * Y
        + static_cast<DOUBLE>(Z) * Z);
    if (!(fabsf(Mag) < 0.001f) && !(fabsf(Mag - 1.f) < 0.001f))
    {
        const DOUBLE Scale = 1.0 / sqrt(static_cast<DOUBLE>(Mag));
        Q[0] = static_cast<FLOAT>(W * Scale);
        Q[1] = static_cast<FLOAT>(X * Scale);
        Q[2] = static_cast<FLOAT>(Y * Scale);
        Q[3] = static_cast<FLOAT>(Z * Scale);
    }
    MeQuaternionToTM(Body->TM, Q);
    MdtBodyUpdateComTM(Body);
}

// 0x00185d90
void MdtBodySetLinearVelocity(MdtBody* Body, FLOAT X, FLOAT Y, FLOAT Z)
{
    Body->LinearVelocity[0] = X;
    Body->LinearVelocity[1] = Y;
    Body->LinearVelocity[2] = Z;
}

// 0x00185a00
FLOAT MdtBodyGetMass(MdtBody* Body)
{
    return Body->Mass;
}

// 0x00186350
void MdtBodyAddForce(MdtBody* Body, FLOAT X, FLOAT Y, FLOAT Z)
{
    Body->Force[0] = X + Body->Force[0];
    Body->Force[1] = Y + Body->Force[1];
    Body->Force[2] = Z + Body->Force[2];
}

// 0x00186380
void MdtBodyAddTorque(MdtBody* Body, FLOAT X, FLOAT Y, FLOAT Z)
{
    Body->Torque[0] = X + Body->Torque[0];
    Body->Torque[1] = Y + Body->Torque[1];
    Body->Torque[2] = Z + Body->Torque[2];
}

// 0x00185dc0
void MdtBodySetAngularVelocity(MdtBody* Body, FLOAT X, FLOAT Y, FLOAT Z)
{
    Body->AngularVelocity[0] = X;
    Body->AngularVelocity[1] = Y;
    Body->AngularVelocity[2] = Z;
}

// 0x001863b0
void MdtBodyAddImpulse(MdtBody* Body, FLOAT X, FLOAT Y, FLOAT Z)
{
    Body->HasImpulse = 1;
    Body->Impulse[0] += X;
    Body->Impulse[1] += Y;
    Body->Impulse[2] += Z;
}

// 0x00186400. the impulse also turns the body about its centre of mass.
// pc (engine 0x10596570): the offsets stay doubles, and the first two cross terms are stored as floats
void MdtBodyAddImpulseAtPosition(MdtBody* Body, FLOAT X, FLOAT Y, FLOAT Z, FLOAT PX, FLOAT PY, FLOAT PZ)
{
    FLOAT Com[3];
    MdtBodyGetCenterOfMassPosition(Body, Com);
    Body->HasImpulse = 1;
    Body->Impulse[0] += X;
    Body->Impulse[1] += Y;
    Body->Impulse[2] += Z;
    const DOUBLE DX = static_cast<DOUBLE>(PX) - Com[0];
    const DOUBLE DY = static_cast<DOUBLE>(PY) - Com[1];
    const DOUBLE DZ = static_cast<DOUBLE>(PZ) - Com[2];
    Body->AngularImpulse[0] += static_cast<FLOAT>(DY * Z - DZ * Y);
    Body->AngularImpulse[1] += static_cast<FLOAT>(DZ * X - DX * Z);
    Body->AngularImpulse[2] = static_cast<FLOAT>(DX * Y - DY * X + Body->AngularImpulse[2]);
}

// 0x00185e30, pc (engine 0x10595b50): made unit length in doubles; one of no length, or not a number, is X
void MdtBodySetFastSpinAxis(MdtBody* Body, FLOAT X, FLOAT Y, FLOAT Z)
{
    Body->Flags |= 1;
    Body->FastSpinAxis[0] = X;
    Body->FastSpinAxis[1] = Y;
    Body->FastSpinAxis[2] = Z;
    const DOUBLE LengthSq = static_cast<DOUBLE>(X) * X + static_cast<DOUBLE>(Y) * Y + static_cast<DOUBLE>(Z) * Z;
    const DOUBLE Scale = LengthSq > 0.0 ? 1.0 / sqrt(LengthSq) : 0.0;
    for (INT i = 0; i < 3; i++)
        Body->FastSpinAxis[i] = LengthSq > 0.0 ? static_cast<FLOAT>(Body->FastSpinAxis[i] * Scale) : (i == 0 ? 1.f : 0.f);
}

// 0x001865d0
void MdtBodySetFlag4(MdtBody* Body)
{
    Body->Flags |= 4;
}

// 0x001865e0
void MdtBodyClearFlag4(MdtBody* Body)
{
    Body->Flags &= ~4;
}

// 0x001859c0
MdtWorld* MdtBodyGetWorld(MdtBody* Body)
{
    return Body->World;
}

// 0x001865f0
void MdtBodySetFlag8(MdtBody* Body)
{
    Body->Flags |= 8;
}

// 0x00186600
void MdtBodyClearFlag8(MdtBody* Body)
{
    Body->Flags &= ~8;
}

// 0x00186300. Fn may remove the constraint it is given.
void MdtBodyForAllConstraints(MdtBody* Body, void (*Fn)(MdtConstraint* Constraint, void* Context), void* Context)
{
    for (MeDictNode* Node = MeDictFirst(&Body->Constraints); Node;)
    {
        MdtConstraint* Constraint = static_cast<MdtConstraint*>(Node->Data);
        Node = MeDictNext(&Body->Constraints, Node);
        Fn(Constraint, Context);
    }
}

// 0x00184eb0
void MdtConvertVector(MdtBody* From, const FLOAT* V, MdtBody* To, FLOAT* Out)
{
    // pc (engine 0x105945c0): the world vector's X and Z are stored as floats and its Y is not
    FLOAT WX = V[0];
    DOUBLE WY = V[1];
    FLOAT WZ = V[2];
    if (From)
    {
        const FLOAT* TM = From->TM;
        WX = static_cast<FLOAT>(static_cast<DOUBLE>(TM[8]) * V[2] + static_cast<DOUBLE>(TM[4]) * V[1] + static_cast<DOUBLE>(TM[0]) * V[0]);
        WY = static_cast<DOUBLE>(TM[1]) * V[0] + static_cast<DOUBLE>(TM[9]) * V[2] + static_cast<DOUBLE>(TM[5]) * V[1];
        WZ = static_cast<FLOAT>(static_cast<DOUBLE>(TM[2]) * V[0] + static_cast<DOUBLE>(TM[10]) * V[2] + static_cast<DOUBLE>(TM[6]) * V[1]);
    }
    if (!To)
    {
        Out[0] = WX;
        Out[2] = WZ;
        Out[1] = static_cast<FLOAT>(WY);
        return;
    }
    const FLOAT* TM = To->TM;
    for (INT i = 0; i < 3; i++)
        Out[i] = static_cast<FLOAT>(static_cast<DOUBLE>(WZ) * TM[i * 4 + 2] + WY * TM[i * 4 + 1] + static_cast<DOUBLE>(WX) * TM[i * 4]);
}

// 0x00184fd0
void MdtConvertPoint(MdtBody* From, const FLOAT* V, MdtBody* To, FLOAT* Out)
{
    // pc (engine 0x105946e0): the world point stays in doubles, but for its Z when there is a From, and the offset
    // from To's origin too, but for its X then
    if (!From && !To)
    {
        Out[0] = V[0];
        Out[1] = V[1];
        Out[2] = V[2];
        return;
    }
    DOUBLE W[3] = { V[0], V[1], V[2] };
    if (From)
    {
        const FLOAT* TM = From->TM;
        for (INT i = 0; i < 3; i++)
            W[i] = static_cast<DOUBLE>(TM[i]) * V[0] + static_cast<DOUBLE>(TM[4 + i]) * V[1] + static_cast<DOUBLE>(TM[8 + i]) * V[2] + TM[12 + i];
        if (!To)
        {
            for (INT i = 0; i < 3; i++)
                Out[i] = static_cast<FLOAT>(W[i]);
            return;
        }
        W[2] = static_cast<FLOAT>(W[2]);
    }
    const FLOAT* TM = To->TM;
    for (INT i = 0; i < 3; i++)
        W[i] -= TM[12 + i];
    if (From)
        W[0] = static_cast<FLOAT>(W[0]);
    for (INT i = 0; i < 3; i++)
        Out[i] = static_cast<FLOAT>(W[2] * TM[i * 4 + 2] + W[1] * TM[i * 4 + 1] + W[0] * TM[i * 4]);
}

// 0x00185070. positions in a body's frame are relative to its center of mass.
void MdtConvertPositionVector(MdtBody* From, const FLOAT* V, MdtBody* To, FLOAT* Out)
{
    FLOAT Local[3];
    if (From)
    {
        Local[0] = From->ComOffset[0] + V[0];
        Local[1] = From->ComOffset[1] + V[1];
        Local[2] = From->ComOffset[2] + V[2];
        V = Local;
    }
    MdtConvertPoint(From, V, To, Out);
    if (To)
    {
        Out[0] -= To->ComOffset[0];
        Out[1] -= To->ComOffset[1];
        Out[2] -= To->ComOffset[2];
    }
}
