#include <cfloat>
#include <cmath>
#include <cstring>

#include "Core.h"
#include "Karma.h"

namespace
{
    // pc (engine): these functions are x87 code with the unit at 53 bits. a sum keeps its products in doubles and is
    // rounded once, where it is stored; a value the pc leaves in a register is a DOUBLE here.
    inline FLOAT Round(DOUBLE X)
    {
        return static_cast<FLOAT>(X);
    }

    inline DOUBLE Mul(DOUBLE A, DOUBLE B)
    {
        return A * B;
    }

    template<class T, class U> inline DOUBLE Dot(const T* A, const U* B)
    {
        return Mul(A[0], B[0]) + Mul(A[1], B[1]) + Mul(A[2], B[2]);
    }

    // component I of A x B before it is rounded
    template<class T, class U> inline DOUBLE CrossAt(const T* A, const U* B, INT I)
    {
        const INT J = I == 2 ? 0 : I + 1;
        const INT K = I == 0 ? 2 : I - 1;
        return Mul(A[J], B[K]) - Mul(A[K], B[J]);
    }

    const void* DictKey(INT Key)
    {
        return reinterpret_cast<const void*>(static_cast<PTRINT>(Key));
    }

    // entry Comp of the constraint's row Row in the jacobian (name invented; inlined everywhere)
    FLOAT& MdtKeaJ(MdtKeaConstraints* Constraints, INT Row, INT Comp)
    {
        const INT R = Constraints->NumRowsIncPadding + Row;
        return Constraints->Jstore[((R / 4) * 12 + Comp) * 4 + R % 4];
    }

    // the constraint's row Row with no jacobian, error, velocity, slip or softness (name invented; inlined everywhere)
    void MdtKeaClearRow(MdtKeaConstraints* Constraints, INT Row)
    {
        for (INT i = 0; i < 12; i++)
            MdtKeaJ(Constraints, Row, i) = 0.f;
        const INT E = Constraints->NumRowsExcPadding + Row;
        Constraints->Xi[E] = 0.f;
        Constraints->SlipFactor[E] = 0.f;
        Constraints->C[E] = 0.f;
        Constraints->XGamma[E] = 0.f;
    }

    // 0x001a8130. name invented. a row along N at points R1 and R2 from the bodies' centres of mass: the relative
    // velocity along N there.
    void MdtKeaSetLinearRow(MdtKeaConstraints* Constraints, INT Row, const FLOAT* R1, const FLOAT* N, const FLOAT* R2,
        UBOOL HasBody2)
    {
        for (INT i = 0; i < 3; i++)
            MdtKeaJ(Constraints, Row, i) = N[i];
        for (INT i = 0; i < 3; i++)
            MdtKeaJ(Constraints, Row, 3 + i) = Round(CrossAt(R1, N, i));
        if (!HasBody2)
            return;
        for (INT i = 0; i < 3; i++)
            MdtKeaJ(Constraints, Row, 6 + i) = -N[i];
        for (INT i = 0; i < 3; i++)
            MdtKeaJ(Constraints, Row, 9 + i) = Round(CrossAt(N, R2, i));
    }

    // 0x001a7ba0. name invented. the constraint's first three rows hold Anchor1 (on body 1, centre of mass Pos1) to
    // Anchor2 (on body 2 or the world) with no force limit. Karma also passes two vectors from the constraint it never
    // reads.
    void MdtKeaAddBallRows(MdtKeaConstraints* Constraints, const FLOAT* Pos1, const FLOAT* Pos2, const FLOAT* Anchor1,
        const FLOAT* Anchor2, UBOOL HasBody2)
    {
        const INT E = Constraints->NumRowsExcPadding;
        for (INT i = 0; i < 3; i++)
            MdtKeaClearRow(Constraints, i);
        for (INT i = 0; i < 3; i++)
            MdtKeaJ(Constraints, i, i) = 1.f;
        const FLOAT R1[3] = { Anchor1[0] - Pos1[0], Anchor1[1] - Pos1[1], Anchor1[2] - Pos1[2] };
        MdtKeaJ(Constraints, 0, 3) = 0.f;
        MdtKeaJ(Constraints, 0, 4) = R1[2];
        MdtKeaJ(Constraints, 0, 5) = -R1[1];
        MdtKeaJ(Constraints, 1, 3) = -R1[2];
        MdtKeaJ(Constraints, 1, 4) = 0.f;
        MdtKeaJ(Constraints, 1, 5) = R1[0];
        MdtKeaJ(Constraints, 2, 3) = R1[1];
        MdtKeaJ(Constraints, 2, 4) = -R1[0];
        MdtKeaJ(Constraints, 2, 5) = 0.f;
        for (INT i = 0; i < 3; i++)
            Constraints->Xi[E + i] = Anchor1[i] - Anchor2[i];
        if (HasBody2)
        {
            for (INT i = 0; i < 3; i++)
                MdtKeaJ(Constraints, i, 6 + i) = -1.f;
            const FLOAT R2[3] = { Anchor2[0] - Pos2[0], Anchor2[1] - Pos2[1], Anchor2[2] - Pos2[2] };
            MdtKeaJ(Constraints, 0, 9) = 0.f;
            MdtKeaJ(Constraints, 0, 10) = -1.f * R2[2];
            MdtKeaJ(Constraints, 0, 11) = R2[1];
            MdtKeaJ(Constraints, 1, 9) = R2[2];
            MdtKeaJ(Constraints, 1, 10) = 0.f;
            MdtKeaJ(Constraints, 1, 11) = R2[0] * -1.f;
            MdtKeaJ(Constraints, 2, 9) = R2[1] * -1.f;
            MdtKeaJ(Constraints, 2, 10) = R2[0];
            MdtKeaJ(Constraints, 2, 11) = 0.f;
        }
        for (INT i = 0; i < 3; i++)
        {
            Constraints->Lo[E + i] = -FLT_MAX;
            Constraints->Hi[E + i] = FLT_MAX;
        }
    }

    // 0x001a73e0. name invented. closes the constraint after Rows rows: clears the four rows after them and its
    // forces, and moves the counts on. a row count off a multiple of four takes four rows of padding.
    void MdtKeaEndConstraint(MdtKeaConstraints* Constraints, INT Rows)
    {
        if (!Rows)
            return;
        for (INT r = 0; r < 4; r++)
            for (INT i = 0; i < 12; i++)
                MdtKeaJ(Constraints, Rows + r, i) = 0.f;
        for (INT v = 0; v < 4; v++)
            for (INT i = 0; i < 3; i++)
                Constraints->Forces[Constraints->NumConstraints * 16 + v * 4 + i] = 0.f;
        const INT Padded = ((Constraints->NumRowsIncPadding + Rows) & 3) ? Rows + 4 : Rows;
        const INT P = Constraints->NumPartitions;
        Constraints->NumRowsIncPadding += Padded;
        Constraints->NumRowsIncPaddingPartition[P] += Padded;
        Constraints->NumRowsExcPadding += Rows;
        Constraints->Jsize[Constraints->NumConstraints] = Rows;
        Constraints->Jofs[Constraints->NumConstraints] = Constraints->NumRowsExcPaddingPartition[P];
        Constraints->NumRowsExcPaddingPartition[P] += Rows;
        Constraints->NumConstraintsPartition[P]++;
        Constraints->NumConstraints++;
    }

    // the constraint's body slots into the solver's list (name invented; inlined everywhere)
    void MdtKeaSetBodies(MdtKeaConstraints* Constraints, const MdtConstraint* Constraint)
    {
        Constraints->Jbody[Constraints->NumConstraints * 2] = Constraint->BodyIndex[0];
        Constraints->Jbody[Constraints->NumConstraints * 2 + 1] = Constraint->BodyIndex[1];
    }

    // 0x001a8050. a ball and socket: the two frames' origins held together.
    void MdtBSJointAddRows(MdtKeaConstraints* Constraints, MdtConstraint* Constraint, const FLOAT* Transforms, MdtBody* const* Bodies,
        const MdtKeaParameters* Parameters)
    {
        MdtKeaSetBodies(Constraints, Constraint);
        FLOAT Frame1[16];
        FLOAT Frame2[16];
        MeMatrix4MultiplyMatrix(Frame1, &Constraint->Frame[0].Primary[0], Transforms + Constraint->BodyIndex[0] * 16);
        if (Constraint->BodyIndex[1] == -1)
            memcpy(Frame2, &Constraint->Frame[1].Primary[0], sizeof(Frame2));
        else
            MeMatrix4MultiplyMatrix(Frame2, &Constraint->Frame[1].Primary[0], Transforms + Constraint->BodyIndex[1] * 16);
        // for the world the Xbox passes a position one transform before the list, never read
        const UBOOL HasBody2 = Constraint->BodyIndex[1] != -1;
        MdtKeaAddBallRows(Constraints, Transforms + Constraint->BodyIndex[0] * 16 + 12,
            HasBody2 ? Transforms + Constraint->BodyIndex[1] * 16 + 12 : nullptr, Frame1 + 12, Frame2 + 12, HasBody2);
        MdtKeaEndConstraint(Constraints, 3);
    }

    // the per row arrays from a constraint's first row (name invented)
    struct MdtKeaRows
    {
        FLOAT* Xi;
        FLOAT* C;
        FLOAT* Lo;
        FLOAT* Hi;
        FLOAT* SlipFactor;
        FLOAT* XGamma;
    };

    MdtKeaRows MdtKeaGetRows(MdtKeaConstraints* Constraints)
    {
        const INT E = Constraints->NumRowsExcPadding;
        return { Constraints->Xi + E, Constraints->C + E, Constraints->Lo + E, Constraints->Hi + E,
            Constraints->SlipFactor + E, Constraints->XGamma + E };
    }

    // 0x001a7ac0. name invented. takes the new position: the first one sets the offset, with Wrap it is kept within
    // half a turn of the last, and without velocity it stays at the last. then the overshoot past either stop. Karma
    // passes the step size too and never reads it.
    void MdtLimitUpdatePosition(MdtLimit* Limit, UBOOL Wrap)
    {
        if (!Limit->OffsetSet)
        {
            Limit->PositionOffset -= Limit->Position;
            Limit->OffsetSet = 1;
            Limit->PreviousPosition = Limit->Position;
        }
        if (fabsf(Limit->Velocity) < 1e-6f)
            Limit->Position = Limit->PreviousPosition;
        else if (Wrap)
        {
            // pc (engine 0x105a4770): the turns come off in a register, against a bound rounded first
            const FLOAT Bound = Limit->PreviousPosition + 3.1415927f;
            DOUBLE Position = Limit->Position;
            while (Position > Bound)
                Position -= 6.2831855f;
            Limit->Position = Round(Position);
            Position = Limit->Position;
            while (Position + 3.1415927f < Limit->PreviousPosition)
                Position += 6.2831855f;
            Limit->Position = Round(Position);
        }
        Limit->PreviousPosition = Limit->Position;
        Limit->Overshoot = 0.f;
        if (!Limit->Limited)
            return;
        const DOUBLE P = static_cast<DOUBLE>(Limit->PositionOffset) + Limit->Position;
        if (P < Limit->Lower.Stop)
            Limit->Overshoot = Round(P - Limit->Lower.Stop);
        else if (P > Limit->Upper.Stop)
            Limit->Overshoot = Round(P - Limit->Upper.Stop);
        else
            Limit->UnknownC = 0;
    }

    // 0x001a75e0. name invented. the stop's row: a spring for a soft stop, else rigid with the stop's restitution. a
    // rigid stop moving away gets no row unless its bounce is too small to use, in which case it holds.
    UBOOL MdtKeaSetStopRow(const MdtKeaParameters* Parameters, const MdtSingleLimit* Stop, MdtLimit* Limit, INT Row,
        const MdtKeaRows& Rows)
    {
        if (Stop->Stiffness < Limit->StiffnessThreshold)
        {
            const DOUBLE K = 1.0 / (Mul(Parameters->StepSize, Stop->Stiffness) + Stop->Damping);
            Rows.SlipFactor[Row] = Round(K - Parameters->Epsilon);
            if (Rows.SlipFactor[Row] < 0.f)
                Rows.SlipFactor[Row] = 0.f;
            if (Stop->Damping == 0.f)
                Rows.XGamma[Row] = 1.f - Parameters->Gamma;
            else
                Rows.XGamma[Row] = Round(K * Parameters->StepSize * Stop->Stiffness - Parameters->Gamma);
            Rows.Xi[Row] = Limit->Overshoot;
            return 1;
        }
        const DOUBLE Bounce = -Mul(Stop->Restitution, Limit->Velocity);
        const UBOOL Small = fabs(Bounce * Parameters->StepSize / Mul(Parameters->Gamma, Limit->Overshoot)) < 1.0;
        Limit->UnknownC = Small;
        // pc (engine 0x105a43b0): a nan velocity counts as moving away
        if (Mul(Limit->Overshoot, Limit->Velocity) >= 0.0)
            Rows.C[Row] = Round(Bounce);
        else if (!Small)
            return 0;
        if (Limit->UnknownC)
        {
            Rows.C[Row] = 0.f;
            Rows.Xi[Row] = Limit->Overshoot;
        }
        return 1;
    }

    // 0x001a76e0. name invented. the overshot stop's row, pushing back only. true without an overshoot or with a
    // stop of no stiffness, false when the stop gives no row. pc (engine 0x105a42e0): a nan stiffness or overshoot
    // gives no stop row either.
    UBOOL MdtKeaAddStopRow(INT Row, const MdtKeaRows& Rows, const MdtKeaParameters* Parameters, MdtLimit* Limit)
    {
        if (Limit->Overshoot < 0.f)
        {
            if (!(Limit->Lower.Stiffness > 0.f))
                return 1;
            if (!MdtKeaSetStopRow(Parameters, &Limit->Lower, Limit, Row, Rows))
                return 0;
            Rows.Lo[Row] = 0.f;
            Rows.Hi[Row] = FLT_MAX;
            return 1;
        }
        if (!(Limit->Overshoot > 0.f) || !(Limit->Upper.Stiffness > 0.f))
            return 1;
        if (!MdtKeaSetStopRow(Parameters, &Limit->Upper, Limit, Row, Rows))
            return 0;
        Rows.Lo[Row] = -FLT_MAX;
        Rows.Hi[Row] = 0.f;
        return 1;
    }

    // 0x001a7780. name invented. a motor past a stop pushes the bodies directly with its full force towards its
    // velocity.
    void MdtLimitApplyMotorForce(const INT* BodyIndex, MdtBody* const* Bodies, const MdtLimit* Limit, const FLOAT* Linear,
        const FLOAT* Angular1, const FLOAT* Angular2)
    {
        const FLOAT F = Limit->DesiredVelocity > Limit->Velocity ? Limit->MaxForce : -Limit->MaxForce;
        MdtBody* Body1 = Bodies[BodyIndex[0]];
        for (INT i = 0; i < 3; i++)
        {
            Body1->Force[i] = Round(Mul(F, Linear[i]) + Body1->Force[i]);
            Body1->Torque[i] = Round(Mul(F, Angular1[i]) + Body1->Torque[i]);
        }
        if (BodyIndex[1] == -1)
            return;
        MdtBody* Body2 = Bodies[BodyIndex[1]];
        for (INT i = 0; i < 3; i++)
        {
            Body2->Force[i] = Round(-Mul(F, Linear[i]) + Body2->Force[i]);
            Body2->Torque[i] = Round(-Mul(F, Angular2[i]) + Body2->Torque[i]);
        }
    }

    // 0x001a7870. name invented. the limit's row along Linear and Angular1 (Angular2 for body 2): false when there is
    // no overshoot, motor or hold. a motor or hold past a stop pushes directly; otherwise the motor drives towards
    // its velocity and the hold towards Unknown18, within the motor's force.
    UBOOL MdtKeaAddLimitRow(const FLOAT* Linear, const FLOAT* Angular1, MdtKeaConstraints* Constraints, MdtLimit* Limit,
        const INT* BodyIndex, const FLOAT* Angular2, MdtBody* const* Bodies, const MdtKeaRows& Rows, INT Row)
    {
        if (Limit->Overshoot == 0.f && !Limit->Motorized && !Limit->Unknown1C)
            return 0;
        for (INT i = 0; i < 3; i++)
        {
            MdtKeaJ(Constraints, Row, i) = Linear[i];
            MdtKeaJ(Constraints, Row, 3 + i) = Angular1[i];
        }
        if (BodyIndex[1] != -1)
        {
            for (INT i = 0; i < 3; i++)
            {
                MdtKeaJ(Constraints, Row, 6 + i) = -Linear[i];
                MdtKeaJ(Constraints, Row, 9 + i) = -Angular2[i];
            }
        }
        if (!Limit->Motorized && !Limit->Unknown1C)
            return 1;
        if (Limit->Overshoot != 0.f)
        {
            MdtLimitApplyMotorForce(BodyIndex, Bodies, Limit, Linear, Angular1, Angular2);
            return 1;
        }
        Rows.Lo[Row] = -Limit->MaxForce;
        Rows.Hi[Row] = Limit->MaxForce;
        if (Limit->Motorized)
            Rows.C[Row] = Limit->DesiredVelocity;
        else
            Rows.Xi[Row] = Limit->Position - Limit->Unknown18;
        return 1;
    }

    // 0x001a8c30. the ball and socket rows, two rows keeping the frames' primary axes together (from the product of
    // the frames' rotations as quaternions), and the limit's row about body 2's primary axis. the limit's position is
    // the angle between the frames' orthogonal axes about it.
    void MdtHingeAddRows(MdtKeaConstraints* Constraints, MdtConstraint* Constraint, const FLOAT* Transforms, MdtBody* const* Bodies,
        const MdtKeaParameters* Parameters)
    {
        MdtHinge* Hinge = reinterpret_cast<MdtHinge*>(Constraint);
        MdtLimit* Limit = &Hinge->Limit;
        const MdtKeaRows Rows = MdtKeaGetRows(Constraints);
        for (INT i = 0; i < 6; i++)
            MdtKeaClearRow(Constraints, i);
        const INT* BodyIndex = Constraint->BodyIndex;
        FLOAT Frame1[16];
        FLOAT Frame2[16];
        MeMatrix4MultiplyMatrix(Frame1, &Constraint->Frame[0].Primary[0], Transforms + BodyIndex[0] * 16);
        if (BodyIndex[1] == -1)
            memcpy(Frame2, &Constraint->Frame[1].Primary[0], sizeof(Frame2));
        else
            MeMatrix4MultiplyMatrix(Frame2, &Constraint->Frame[1].Primary[0], Transforms + BodyIndex[1] * 16);
        MdtKeaSetBodies(Constraints, Constraint);
        if (Limit->Active)
        {
            const FLOAT* W1 = Bodies[BodyIndex[0]]->AngularVelocity;
            DOUBLE W[3] = { W1[0], W1[1], W1[2] };
            if (BodyIndex[1] != -1)
            {
                const FLOAT* W2 = Bodies[BodyIndex[1]]->AngularVelocity;
                for (INT i = 0; i < 3; i++)
                    W[i] -= W2[i];
            }
            const FLOAT* Orthogonal2 = Frame2 + 4;
            Limit->Position = Round(-atan2(Dot(Frame1 + 8, Orthogonal2), Dot(Frame1 + 4, Orthogonal2)));
            Limit->Velocity = Round(Dot(Frame1, W));
            MdtLimitUpdatePosition(Limit, 1);
        }
        else
            Limit->Overshoot = 0.f;
        const UBOOL HasBody2 = BodyIndex[1] != -1;
        MdtKeaAddBallRows(Constraints, Transforms + BodyIndex[0] * 16 + 12, HasBody2 ? Transforms + BodyIndex[1] * 16 + 12 : nullptr,
            Frame1 + 12, Frame2 + 12, HasBody2);

        FLOAT Q1[4];
        FLOAT Q2[4];
        MeQuaternionFromTM(Q1, Frame1);
        MeQuaternionFromTM(Q2, Frame2);
        // each product is rounded, the sums of four only at the end
        FLOAT P[4][4];
        for (INT i = 0; i < 4; i++)
            for (INT j = 0; j < 4; j++)
                P[i][j] = Q2[j] * Q1[i];
        const DOUBLE Error1 = static_cast<DOUBLE>(P[1][3]) - (static_cast<DOUBLE>(P[3][1]) + P[2][0]) + P[0][2];
        const FLOAT Error2 = Round(static_cast<DOUBLE>(P[2][1]) - P[3][0] - P[1][2] + P[0][3]);
        const FLOAT A = Round((static_cast<DOUBLE>(P[2][1]) - P[3][0] - P[0][3] + P[1][2]) * 0.5);
        const FLOAT B = Round((static_cast<DOUBLE>(P[2][2]) - P[3][3] + P[0][0] - P[1][1]) * 0.5);
        const FLOAT C = Round((static_cast<DOUBLE>(P[1][0]) + P[0][1] + P[3][2] + P[2][3]) * 0.5);
        const FLOAT D = Round((static_cast<DOUBLE>(P[1][3]) + P[0][2] + P[3][1] + P[2][0]) * 0.5);
        const FLOAT E = Round((static_cast<DOUBLE>(P[3][2]) + P[2][3] - P[1][0] - P[0][1]) * 0.5);
        const FLOAT F = Round((static_cast<DOUBLE>(P[3][3]) - P[2][2] - P[1][1] + P[0][0]) * 0.5);
        const FLOAT Row3[3] = { A, B, C };
        const FLOAT Row4[3] = { D, E, F };
        for (INT i = 0; i < 3; i++)
        {
            MdtKeaJ(Constraints, 3, i) = 0.f;
            MdtKeaJ(Constraints, 3, 3 + i) = Row3[i];
            MdtKeaJ(Constraints, 4, i) = 0.f;
            MdtKeaJ(Constraints, 4, 3 + i) = Row4[i];
        }
        if (HasBody2)
        {
            for (INT i = 0; i < 3; i++)
            {
                MdtKeaJ(Constraints, 3, 6 + i) = 0.f;
                MdtKeaJ(Constraints, 3, 9 + i) = -Row3[i];
                MdtKeaJ(Constraints, 4, 6 + i) = 0.f;
                MdtKeaJ(Constraints, 4, 9 + i) = -Row4[i];
            }
        }
        Rows.Xi[3] = Round(-Error1);
        Rows.Xi[4] = -Error2;
        for (INT i = 3; i < 5; i++)
        {
            Rows.Lo[i] = -FLT_MAX;
            Rows.Hi[i] = FLT_MAX;
        }
        const FLOAT Zero[3] = { 0.f, 0.f, 0.f };
        if (MdtKeaAddStopRow(5, Rows, Parameters, Limit)
            && MdtKeaAddLimitRow(Zero, Frame2, Constraints, Limit, BodyIndex, Frame2, Bodies, Rows, 5))
            MdtKeaEndConstraint(Constraints, 6);
        else
            MdtKeaEndConstraint(Constraints, 5);
    }


    // 0x001abbd0. the ball and socket rows driven at the difference of the path points' velocities, each turned
    // into the world by its frame (body 2's is taken as it is for the world).
    void MdtFixedPathAddRows(MdtKeaConstraints* Constraints, MdtConstraint* Constraint, const FLOAT* Transforms, MdtBody* const* Bodies,
        const MdtKeaParameters* Parameters)
    {
        MdtFixedPath* Path = reinterpret_cast<MdtFixedPath*>(Constraint);
        FLOAT* C = Constraints->C + Constraints->NumRowsExcPadding;
        for (INT i = 0; i < 3; i++)
            MdtKeaClearRow(Constraints, i);
        MdtKeaSetBodies(Constraints, Constraint);
        const INT* BodyIndex = Constraint->BodyIndex;
        FLOAT Frame1[16];
        FLOAT Frame2[16];
        MeMatrix4MultiplyMatrix(Frame1, &Constraint->Frame[0].Primary[0], Transforms + BodyIndex[0] * 16);
        if (BodyIndex[1] == -1)
            memcpy(Frame2, &Constraint->Frame[1].Primary[0], sizeof(Frame2));
        else
            MeMatrix4MultiplyMatrix(Frame2, &Constraint->Frame[1].Primary[0], Transforms + BodyIndex[1] * 16);
        const UBOOL HasBody2 = BodyIndex[1] != -1;
        MdtKeaAddBallRows(Constraints, Transforms + BodyIndex[0] * 16 + 12, HasBody2 ? Transforms + BodyIndex[1] * 16 + 12 : nullptr,
            Frame1 + 12, Frame2 + 12, HasBody2);
        // the frames' positions are multiplied by 0 and added in
        const FLOAT* V1 = Path->Velocity[0];
        const FLOAT* V2 = Path->Velocity[1];
        FLOAT Error[3];
        for (INT i = 0; i < 3; i++)
        {
            const FLOAT U1 = Round(Mul(Frame1[8 + i], V1[2]) + Mul(Frame1[4 + i], V1[1]) + Mul(Frame1[i], V1[0]) + Mul(Frame1[12 + i], 0.0));
            FLOAT U2 = V2[i];
            if (HasBody2)
                U2 = Round(Mul(Frame2[8 + i], V2[2]) + Mul(V2[1], Frame2[4 + i]) + Mul(Frame2[i], V2[0]) + Mul(Frame2[12 + i], 0.0));
            Error[i] = U1 - U2;
        }
        for (INT i = 0; i < 3; i++)
            C[i] = -Error[i];
        MdtKeaEndConstraint(Constraints, 3);
    }

    // a point through a 4x4 transform (name invented; inlined)
    void McdTransformPointByTM(const FLOAT* TM, const FLOAT* In, FLOAT* Out)
    {
        for (INT i = 0; i < 3; i++)
            Out[i] = Round(Mul(TM[4 + i], In[1]) + Mul(TM[8 + i], In[2]) + Mul(In[0], TM[i]) + TM[12 + i]);
    }

    // 0x001a7010. name invented. a rotation (w first) as three rows of three, as MeQuaternionToTM lays them out. pc
    // (engine 0x105a8a40, inlined): the products are rounded and the sums of them are not; the first row is used
    // before it is stored, so it comes back in Row0 too.
    void MdtQuaternionToMatrix3(const FLOAT* Q, FLOAT* M, DOUBLE* Row0)
    {
        const FLOAT WW = Q[0] * Q[0];
        const FLOAT XX = Q[1] * Q[1];
        const FLOAT YY = Q[2] * Q[2];
        const FLOAT ZZ = Q[3] * Q[3];
        const FLOAT W2 = Q[0] + Q[0];
        const FLOAT X2 = Q[1] + Q[1];
        const FLOAT WX = W2 * Q[1];
        const DOUBLE WY = W2 * Q[2];
        const DOUBLE WZ = W2 * Q[3];
        const DOUBLE XY = X2 * Q[2];
        const DOUBLE XZ = X2 * Q[3];
        const DOUBLE YZ = Round(Mul(Q[3], Q[2]) * 2.0);
        const DOUBLE WWXX = WW - XX;
        Row0[0] = static_cast<DOUBLE>(XX) + WW - YY - ZZ;
        Row0[1] = XY + WZ;
        Row0[2] = XZ - WY;
        for (INT i = 0; i < 3; i++)
            M[i] = Round(Row0[i]);
        M[3] = Round(XY - WZ);
        M[6] = Round(XZ + WY);
        M[4] = Round(WWXX + YY - ZZ);
        M[7] = Round(YZ - WX);
        M[5] = Round(YZ + WX);
        M[8] = Round(WWXX - YY + ZZ);
    }

    // a body's rotation followed by a frame's, as quaternions (name invented; inlined). an Out of DOUBLE is a result
    // the pc uses before it is rounded.
    template<class TP, class TQ, class TO> void MdtQuaternionMultiply(const TP* P, const TQ* Q, TO* Out)
    {
        Out[0] = static_cast<TO>(Mul(Q[0], P[0]) - Mul(Q[1], P[1]) - Mul(Q[2], P[2]) - Mul(Q[3], P[3]));
        Out[1] = static_cast<TO>(Mul(Q[3], P[2]) + Mul(Q[1], P[0]) + Mul(Q[0], P[1]) - Mul(Q[2], P[3]));
        Out[2] = static_cast<TO>(Mul(Q[1], P[3]) + Mul(Q[2], P[0]) + Mul(Q[0], P[2]) - Mul(Q[3], P[1]));
        Out[3] = static_cast<TO>(Mul(Q[0], P[3]) + Mul(Q[3], P[0]) + Mul(Q[2], P[1]) - Mul(Q[1], P[2]));
    }

    // 0x001ac5d0. the ball and socket rows, then a twist row about the primary axes (type 2 locks it, type 1 keeps it
    // within the twist angle, rigidly) and with cone type 2 a spring keeping the primary axes within an elliptical cone
    // of the two cone angles. the frames come from the bodies' quaternions. the twist's stiffness and damping are not
    // used.
    void MdtSkeletalAddRows(MdtKeaConstraints* Constraints, MdtConstraint* Constraint, const FLOAT* Transforms, MdtBody* const* Bodies,
        const MdtKeaParameters* Parameters)
    {
        MdtSkeletal* Joint = reinterpret_cast<MdtSkeletal*>(Constraint);
        const MdtKeaRows Rows = MdtKeaGetRows(Constraints);
        for (INT i = 0; i < 3; i++)
            MdtKeaClearRow(Constraints, i);
        MdtKeaSetBodies(Constraints, Constraint);
        const INT* BodyIndex = Constraint->BodyIndex;
        const UBOOL HasBody2 = BodyIndex[1] != -1;
        FLOAT Q[4];
        FLOAT W1[4];
        FLOAT W2[4];
        FLOAT TM1[16];
        FLOAT TM2[16];
        MeQuaternionFromTM(Q, &Constraint->Frame[0].Primary[0]);
        MdtQuaternionMultiply(Constraint->Body[0]->Quaternion, Q, W1);
        MeQuaternionToTM(TM1, W1);
        McdTransformPointByTM(Transforms + BodyIndex[0] * 16, Constraint->Frame[0].Pos, TM1 + 12);
        if (HasBody2)
        {
            MeQuaternionFromTM(Q, &Constraint->Frame[1].Primary[0]);
            MdtQuaternionMultiply(Constraint->Body[1]->Quaternion, Q, W2);
            MeQuaternionToTM(TM2, W2);
            McdTransformPointByTM(Transforms + BodyIndex[1] * 16, Constraint->Frame[1].Pos, TM2 + 12);
        }
        else
        {
            memcpy(TM2, &Constraint->Frame[1].Primary[0], sizeof(TM2));
            MeQuaternionFromTM(W2, TM2);
        }
        FLOAT P[4][4];
        for (INT i = 0; i < 4; i++)
            for (INT j = 0; j < 4; j++)
                P[i][j] = W2[j] * W1[i];
        // the second frame's rotation relative to the first, and the first column of its matrix
        const FLOAT R[2] = {
            Round(static_cast<DOUBLE>(P[3][3]) + P[2][2] + P[1][1] + P[0][0]),
            Round(static_cast<DOUBLE>(P[3][2]) - P[1][0] + P[0][1] - P[2][3]),
        };
        const DOUBLE R2 = static_cast<DOUBLE>(P[1][3]) - (static_cast<DOUBLE>(P[3][1]) + P[2][0]) + P[0][2];
        const DOUBLE R3 = static_cast<DOUBLE>(P[2][1]) - P[3][0] - P[1][2] + P[0][3];
        const DOUBLE Twice[2] = { R[0] * 2.0, R[1] * 2.0 };
        const FLOAT MR0 = Round(Mul(R[1], R[1]) + Mul(R[0], R[0]) - R2 * R2 - R3 * R3);
        const FLOAT MR3 = Round(Twice[1] * R2 - Twice[0] * R3);
        const FLOAT MR6 = Round(Twice[1] * R3 + Twice[0] * R2);
        MdtKeaAddBallRows(Constraints, Transforms + BodyIndex[0] * 16 + 12, HasBody2 ? Transforms + BodyIndex[1] * 16 + 12 : nullptr,
            TM1 + 12, TM2 + 12, HasBody2);
        INT Count = 3;

        // the twist
        if (Joint->TwistType != 0)
        {
            const FLOAT S1 = P[0][3] + P[1][2];
            const FLOAT S2 = P[1][3] - P[0][2];
            const FLOAT TA[3] = {
                Round((static_cast<DOUBLE>(P[1][1]) + P[0][0] - P[3][3] - P[2][2]) * 0.5),
                Round((static_cast<DOUBLE>(S1) + P[2][1] + P[3][0]) * 0.5),
                Round((static_cast<DOUBLE>(S2) + P[3][1] - P[2][0]) * 0.5),
            };
            if (Joint->TwistType == 2)
            {
                MdtKeaClearRow(Constraints, 3);
                for (INT i = 0; i < 3; i++)
                {
                    MdtKeaJ(Constraints, 3, i) = 0.f;
                    MdtKeaJ(Constraints, 3, 3 + i) = TA[i];
                }
                if (HasBody2)
                {
                    for (INT i = 0; i < 3; i++)
                    {
                        MdtKeaJ(Constraints, 3, 6 + i) = 0.f;
                        MdtKeaJ(Constraints, 3, 9 + i) = -TA[i];
                    }
                }
                Rows.Lo[3] = -FLT_MAX;
                Rows.Hi[3] = FLT_MAX;
                Rows.Xi[3] = -R[1];
                Count = 4;
            }
            else
            {
                const FLOAT CosSquared = Joint->CosTwistHalfAngle * Joint->CosTwistHalfAngle;
                const FLOAT SinSquared = 1.f - CosSquared;
                const DOUBLE Error = Mul(CosSquared, R[1]) * R[1] - Mul(SinSquared, R[0]) * R[0];
                if (Error > 0.0)
                {
                    MdtKeaClearRow(Constraints, 3);
                    const FLOAT TB[3] = {
                        Round((static_cast<DOUBLE>(P[1][0]) - P[0][1] - P[2][3] + P[3][2]) * 0.5),
                        Round((static_cast<DOUBLE>(S2) + P[2][0] - P[3][1]) * 0.5),
                        Round((static_cast<DOUBLE>(P[2][1]) - S1 + P[3][0]) * 0.5),
                    };
                    FLOAT J[3];
                    for (INT i = 0; i < 3; i++)
                    {
                        const DOUBLE A = Mul(TB[i], SinSquared) * R[0];
                        const DOUBLE B = Mul(CosSquared, TA[i]) * R[1];
                        J[i] = Round((A + A) - (B + B));
                        MdtKeaJ(Constraints, 3, i) = 0.f;
                        MdtKeaJ(Constraints, 3, 3 + i) = J[i];
                    }
                    if (HasBody2)
                    {
                        for (INT i = 0; i < 3; i++)
                        {
                            MdtKeaJ(Constraints, 3, 6 + i) = 0.f;
                            MdtKeaJ(Constraints, 3, 9 + i) = -J[i];
                        }
                    }
                    Rows.Lo[3] = -FLT_MAX;
                    Rows.Hi[3] = 0.f;
                    Rows.Xi[3] = Round(Error);
                    Count = 4;
                }
            }
        }

        // the cone
        if (Joint->ConeType != 2)
        {
            MdtKeaEndConstraint(Constraints, Count);
            return;
        }
        const FLOAT KX = Round((Joint->CosConeHalfAngleX + 1.0) * MR3 / (1.0 - Joint->CosConeHalfAngleX));
        const DOUBLE KY = (Joint->CosConeHalfAngleY + 1.0) * MR6 / (1.0 - Joint->CosConeHalfAngleY);
        const DOUBLE SinHalf = sqrt((1.0 - MR0) * 0.5);
        const DOUBLE CosHalf = sqrt((MR0 + 1.0) * 0.5);
        const FLOAT G = Round(1.0 / (1.0 + CosHalf));
        const FLOAT H = Round(CosHalf * SinHalf * 2.0);
        const DOUBLE Q2 = 1.0 / (MR6 * KY + Mul(MR3, KX));
        const FLOAT Root = Round(sqrt(Q2));
        const DOUBLE Error = SinHalf * G - Mul(Root, H);
        // a NaN error (a square root of a negative) skips the row too
        if (!(Error > 0.0))
        {
            MdtKeaEndConstraint(Constraints, Count);
            return;
        }
        const DOUBLE A1 = Mul(Root, Round(Q2)) * H;
        const DOUBLE A2 = (Mul(Root, MR0) - G * 0.5) / H;
        const FLOAT A1KX = Round(A1 * KX);
        const FLOAT A1KY = Round(A1 * KY);
        // the first component stays in a register throughout, the others are stored after each term but the last
        DOUBLE V[3];
        V[0] = TM2[0] * A2 + Mul(TM2[4], A1KX) + Mul(TM2[8], A1KY);
        for (INT i = 1; i < 3; i++)
            V[i] = static_cast<DOUBLE>(Round(Round(TM2[i] * A2) + Mul(TM2[4 + i], A1KX))) + Mul(TM2[8 + i], A1KY);
        FLOAT J[3];
        for (INT i = 0; i < 3; i++)
            J[i] = Round(CrossAt(V, TM1, i));
        MdtKeaClearRow(Constraints, Count);
        for (INT i = 0; i < 3; i++)
        {
            MdtKeaJ(Constraints, Count, i) = 0.f;
            MdtKeaJ(Constraints, Count, 3 + i) = J[i];
        }
        if (HasBody2)
        {
            for (INT i = 0; i < 3; i++)
            {
                MdtKeaJ(Constraints, Count, 6 + i) = 0.f;
                MdtKeaJ(Constraints, Count, 9 + i) = -J[i];
            }
        }
        Rows.Xi[Count] = Round(-Error);
        Rows.Lo[Count] = 0.f;
        Rows.Hi[Count] = FLT_MAX;
        const DOUBLE K = 1.0 / (Mul(Joint->ConeStiffness, Parameters->StepSize) + Joint->ConeDamping);
        Rows.SlipFactor[Count] = Round(K);
        if (K < 0.0)
            Rows.SlipFactor[Count] = 0.f;
        Rows.XGamma[Count] = Round(K * Joint->ConeStiffness * Parameters->StepSize);
        MdtKeaEndConstraint(Constraints, Count + 1);
    }

    // 0x001a71a0. name invented. Out (N by M) = A (N by K) times B (M by K) transposed.
    void MdtMatrixMultiplyTransposed(INT N, INT K, INT M, const FLOAT* A, const FLOAT* B, FLOAT* Out)
    {
        for (INT i = 0; i < N; i++)
            for (INT j = 0; j < M; j++)
            {
                DOUBLE Sum = 0.0;
                for (INT l = 0; l < K; l++)
                    Sum = Mul(B[j * K + l], A[i * K + l]) + Sum;
                Out[i * M + j] = Round(Sum);
            }
    }

    // 0x001af9f0. name invented. the ball and socket rows for points P1 and P2 in the bodies' frames TM1 and TM2 (P2
    // in the world without a body 2).
    void MdtKeaAddBallRowsLocal(MdtKeaConstraints* Constraints, const FLOAT* TM1, const FLOAT* TM2, const FLOAT* P1,
        const FLOAT* P2, UBOOL HasBody2)
    {
        const MdtKeaRows Rows = MdtKeaGetRows(Constraints);
        for (INT i = 0; i < 3; i++)
            MdtKeaClearRow(Constraints, i);
        for (INT i = 0; i < 3; i++)
            MdtKeaJ(Constraints, i, i) = 1.f;
        FLOAT R1[4];
        for (INT c = 0; c < 4; c++)
            R1[c] = Round(Mul(TM1[c], P1[0]) + Mul(TM1[4 + c], P1[1]) + Mul(TM1[8 + c], P1[2]));
        MdtKeaJ(Constraints, 0, 3) = 0.f;
        MdtKeaJ(Constraints, 0, 4) = R1[2];
        MdtKeaJ(Constraints, 0, 5) = -R1[1];
        MdtKeaJ(Constraints, 1, 3) = -R1[2];
        MdtKeaJ(Constraints, 1, 4) = 0.f;
        MdtKeaJ(Constraints, 1, 5) = R1[0];
        MdtKeaJ(Constraints, 2, 3) = R1[1];
        MdtKeaJ(Constraints, 2, 4) = -R1[0];
        MdtKeaJ(Constraints, 2, 5) = 0.f;
        if (!HasBody2)
        {
            for (INT i = 0; i < 3; i++)
                Rows.Xi[i] = Round((static_cast<DOUBLE>(R1[i]) + TM1[12 + i]) - P2[i]);
        }
        else
        {
            for (INT i = 0; i < 3; i++)
                MdtKeaJ(Constraints, i, 6 + i) = -1.f;
            FLOAT R2[4];
            for (INT c = 0; c < 4; c++)
                R2[c] = Round(Mul(TM2[c], P2[0]) + Mul(TM2[4 + c], P2[1]) + Mul(TM2[8 + c], P2[2]));
            MdtKeaJ(Constraints, 0, 9) = 0.f;
            MdtKeaJ(Constraints, 0, 10) = R2[2] * -1.f;
            MdtKeaJ(Constraints, 0, 11) = R2[1];
            MdtKeaJ(Constraints, 1, 9) = R2[2];
            MdtKeaJ(Constraints, 1, 10) = 0.f;
            MdtKeaJ(Constraints, 1, 11) = R2[0] * -1.f;
            MdtKeaJ(Constraints, 2, 9) = R2[1] * -1.f;
            MdtKeaJ(Constraints, 2, 10) = R2[0];
            MdtKeaJ(Constraints, 2, 11) = 0.f;
            for (INT i = 0; i < 3; i++)
                Rows.Xi[i] = Round((static_cast<DOUBLE>(R1[i]) + TM1[12 + i]) - (static_cast<DOUBLE>(R2[i]) + TM2[12 + i]));
        }
        for (INT i = 0; i < 3; i++)
        {
            Rows.Lo[i] = -FLT_MAX;
            Rows.Hi[i] = FLT_MAX;
        }
    }

    // the three by four matrix taking a rotation's rate of change to twice its angular velocity (name invented;
    // inlined)
    void MdtQuaternionRateMatrix(const FLOAT* Q, FLOAT* G)
    {
        const FLOAT Rows[12] = {
            -Q[1], Q[0], -Q[3], Q[2],
            -Q[2], Q[3], Q[0], -Q[1],
            -Q[3], -Q[2], Q[1], Q[0],
        };
        memcpy(G, Rows, sizeof(Rows));
    }

    // 0x001aff60. holds body 1's point to body 2's (the frames' positions) and drives the bodies' relative orientation
    // and angular velocity to the targets. a row whose force limit is 0 loses its jacobian's linear part (the angular
    // rows) or linear part only (the position rows, whose angular part stays) and its error.
    void MdtRPROJointAddRows(MdtKeaConstraints* Constraints, MdtConstraint* Constraint, const FLOAT* Transforms, MdtBody* const* Bodies,
        const MdtKeaParameters* Parameters)
    {
        MdtRPROJoint* Joint = reinterpret_cast<MdtRPROJoint*>(Constraint);
        const MdtKeaRows Rows = MdtKeaGetRows(Constraints);
        for (INT i = 0; i < 6; i++)
            MdtKeaClearRow(Constraints, i);
        MdtKeaSetBodies(Constraints, Constraint);
        const INT* BodyIndex = Constraint->BodyIndex;
        const UBOOL HasBody2 = BodyIndex[1] != -1;
        MdtKeaAddBallRowsLocal(Constraints, Transforms + BodyIndex[0] * 16, HasBody2 ? Transforms + BodyIndex[1] * 16 : nullptr,
            Constraint->Frame[0].Pos, Constraint->Frame[1].Pos, HasBody2);
        const FLOAT* QA = Bodies[BodyIndex[0]]->Quaternion;
        FLOAT Q1[4];
        if (Joint->bRotation1)
            MdtQuaternionMultiply(QA, Joint->Rotation1, Q1);
        else
            memcpy(Q1, QA, sizeof(Q1));
        FLOAT G[12];
        MdtQuaternionRateMatrix(Q1, G);
        // the relative orientation now, and the target in the same frame
        FLOAT R[4];
        FLOAT T[4];
        if (!HasBody2)
        {
            memcpy(R, Q1, sizeof(R));
            memcpy(T, Joint->TargetRotation, sizeof(T));
        }
        else
        {
            const FLOAT* QB = Bodies[BodyIndex[1]]->Quaternion;
            const FLOAT Conj[4] = { QB[0], -QB[1], -QB[2], -QB[3] };
            if (!Joint->bRotation2)
            {
                MdtQuaternionMultiply(Conj, QA, R);
                MdtQuaternionMultiply(QB, Joint->TargetRotation, T);
            }
            else
            {
                // pc (engine 0x105ab5f0): the first two components of both products stay in registers
                DOUBLE BT[4];
                MdtQuaternionMultiply(Joint->Rotation2, Joint->TargetRotation, BT);
                DOUBLE N[4];
                MdtQuaternionMultiply(QA, Joint->Rotation1, N);
                for (INT i = 2; i < 4; i++)
                {
                    BT[i] = Round(BT[i]);
                    N[i] = Round(N[i]);
                }
                MdtQuaternionMultiply(QB, BT, T);
                FLOAT K[4];
                MdtQuaternionMultiply(Conj, N, K);
                const FLOAT ConjB[4] = { Joint->Rotation2[0], -Joint->Rotation2[1], -Joint->Rotation2[2], -Joint->Rotation2[3] };
                MdtQuaternionMultiply(ConjB, K, R);
            }
        }
        // the target's conjugate as a rate matrix
        const FLOAT U[4] = { T[0], -T[1], -T[2], -T[3] };
        const FLOAT H[12] = {
            U[1], U[0], -U[3], U[2],
            U[2], U[3], U[0], -U[1],
            U[3], -U[2], U[1], U[0],
        };
        FLOAT J[9];
        MdtMatrixMultiplyTransposed(3, 4, 3, H, G, J);
        for (INT i = 0; i < 9; i++)
            J[i] *= 0.5f;
        for (INT i = 0; i < 3; i++)
            for (INT c = 0; c < 3; c++)
                MdtKeaJ(Constraints, 3 + i, 3 + c) = J[i * 3 + c];
        if (HasBody2)
            for (INT i = 0; i < 3; i++)
                for (INT c = 0; c < 3; c++)
                    MdtKeaJ(Constraints, 3 + i, 9 + c) = -J[i * 3 + c];
        // the error and target velocity through the target's own rate matrix
        const FLOAT* P = Joint->TargetRotation;
        const FLOAT HT[12] = {
            -P[1], P[0], P[3], -P[2],
            -P[2], -P[3], P[0], P[1],
            -P[3], P[2], -P[1], P[0],
        };
        MdtMatrixMultiplyTransposed(3, 4, 1, HT, R, Rows.Xi + 3);
        FLOAT GR[12];
        MdtQuaternionRateMatrix(R, GR);
        FLOAT M[9];
        MdtMatrixMultiplyTransposed(3, 4, 3, HT, GR, M);
        MdtMatrixMultiplyTransposed(3, 3, 1, M, Joint->TargetAngularVelocity, Rows.C + 3);
        for (INT i = 3; i < 6; i++)
            Rows.C[i] *= 0.5f;
        // the force limits; the linear rows' limits come last
        for (INT i = 0; i < 3; i++)
        {
            const FLOAT Limit = Joint->MaxForce[3 + i];
            Rows.Lo[i] = -Limit;
            Rows.Hi[i] = Limit;
            if (Limit == 0.f)
            {
                Rows.Xi[i] = 0.f;
                for (INT c = 0; c < 3; c++)
                {
                    MdtKeaJ(Constraints, i, c) = 0.f;
                    if (HasBody2)
                        MdtKeaJ(Constraints, i, 6 + c) = 0.f;
                }
            }
        }
        for (INT i = 3; i < 6; i++)
        {
            const FLOAT Limit = Joint->MaxForce[i - 3];
            Rows.Lo[i] = -Limit;
            Rows.Hi[i] = Limit;
            if (Limit == 0.f)
            {
                Rows.Xi[i] = 0.f;
                for (INT c = 0; c < 3; c++)
                {
                    MdtKeaJ(Constraints, i, 3 + c) = 0.f;
                    if (HasBody2)
                        MdtKeaJ(Constraints, i, 9 + c) = 0.f;
                }
            }
        }
        MdtKeaEndConstraint(Constraints, 6);
    }

    // 0x001ac070. the ball and socket rows and one keeping body 1's primary axis at right angles to body 2's
    // orthogonal axis.
    void MdtUniversalAddRows(MdtKeaConstraints* Constraints, MdtConstraint* Constraint, const FLOAT* Transforms, MdtBody* const* Bodies,
        const MdtKeaParameters* Parameters)
    {
        const MdtKeaRows Rows = MdtKeaGetRows(Constraints);
        for (INT i = 0; i < 4; i++)
            MdtKeaClearRow(Constraints, i);
        MdtKeaSetBodies(Constraints, Constraint);
        const INT* BodyIndex = Constraint->BodyIndex;
        const UBOOL HasBody2 = BodyIndex[1] != -1;
        FLOAT Frame1[16];
        FLOAT Frame2[16];
        MeMatrix4MultiplyMatrix(Frame1, &Constraint->Frame[0].Primary[0], Transforms + BodyIndex[0] * 16);
        if (HasBody2)
            MeMatrix4MultiplyMatrix(Frame2, &Constraint->Frame[1].Primary[0], Transforms + BodyIndex[1] * 16);
        else
        {
            memcpy(Frame2 + 4, Constraint->Frame[1].Orthogonal, sizeof(FLOAT) * 3);
            memcpy(Frame2 + 12, Constraint->Frame[1].Pos, sizeof(FLOAT) * 4);
        }
        MdtKeaAddBallRows(Constraints, Transforms + BodyIndex[0] * 16 + 12, HasBody2 ? Transforms + BodyIndex[1] * 16 + 12 : nullptr,
            Frame1 + 12, Frame2 + 12, HasBody2);
        const FLOAT* A = Frame1;
        const FLOAT* B = Frame2 + 4;
        const FLOAT Axis[3] = { Round(CrossAt(A, B, 0)), Round(CrossAt(A, B, 1)), Round(CrossAt(A, B, 2)) };
        for (INT i = 0; i < 3; i++)
            MdtKeaJ(Constraints, 3, 3 + i) = Axis[i];
        if (HasBody2)
            for (INT i = 0; i < 3; i++)
                MdtKeaJ(Constraints, 3, 9 + i) = -Axis[i];
        Rows.Lo[3] = -FLT_MAX;
        Rows.Hi[3] = FLT_MAX;
        Rows.Xi[3] = Round(Dot(A, B));
        MdtKeaEndConstraint(Constraints, 4);
    }

    // 0x001ae5c0. springs along body 2's frame axes pulling body 1's frame origin to body 2's (body 1's side only),
    // and about them keeping the frames lined up, each driven at the joint's velocities.
    void MdtSpring6AddRows(MdtKeaConstraints* Constraints, MdtConstraint* Constraint, const FLOAT* Transforms, MdtBody* const* Bodies,
        const MdtKeaParameters* Parameters)
    {
        MdtSpring6* Joint = reinterpret_cast<MdtSpring6*>(Constraint);
        const MdtKeaRows Rows = MdtKeaGetRows(Constraints);
        for (INT i = 0; i < 6; i++)
            MdtKeaClearRow(Constraints, i);
        MdtKeaSetBodies(Constraints, Constraint);
        const INT* BodyIndex = Constraint->BodyIndex;
        const UBOOL HasBody2 = BodyIndex[1] != -1;
        FLOAT Frame1[16];
        FLOAT Frame2[16];
        MeMatrix4MultiplyMatrix(Frame1, &Constraint->Frame[0].Primary[0], Transforms + BodyIndex[0] * 16);
        if (HasBody2)
            MeMatrix4MultiplyMatrix(Frame2, &Constraint->Frame[1].Primary[0], Transforms + BodyIndex[1] * 16);
        else
            memcpy(Frame2, &Constraint->Frame[1].Primary[0], sizeof(Frame2));
        DOUBLE D[3];
        for (INT i = 0; i < 3; i++)
            D[i] = static_cast<DOUBLE>(Frame1[12 + i]) - Frame2[12 + i];
        for (INT i = 0; i < 3; i++)
        {
            const FLOAT* Axis = Frame2 + i * 4;
            for (INT c = 0; c < 3; c++)
            {
                MdtKeaJ(Constraints, i, c) = Axis[c];
                MdtKeaJ(Constraints, i, 3 + c) = 0.f;
            }
            Rows.Xi[i] = Round(Dot(D, Axis));
            Rows.C[i] = Round(Dot(Axis, Joint->LinearVelocity));
            Rows.Lo[i] = -FLT_MAX;
            Rows.Hi[i] = FLT_MAX;
        }
        // pc (engine 0x105a9620): the third of each group is rounded before its softness is taken
        DOUBLE K[3];
        for (INT i = 0; i < 3; i++)
            K[i] = 1.0 / (Mul(Parameters->StepSize, Joint->LinearStiffness[i]) + Joint->LinearDamping[i]);
        K[2] = Round(K[2]);
        for (INT i = 0; i < 3; i++)
        {
            Rows.SlipFactor[i] = Round(K[i]);
            if (Rows.SlipFactor[i] < 0.f)
                Rows.SlipFactor[i] = 0.f;
        }
        for (INT i = 0; i < 3; i++)
            Rows.XGamma[i] = Round(K[i] * Joint->LinearStiffness[i] * Parameters->StepSize);

        // body 1's primary axis against body 2's third and orthogonal axes, and its orthogonal axis against body 2's
        // third
        const FLOAT* Pairs[3][2] = { { Frame1, Frame2 + 8 }, { Frame1, Frame2 + 4 }, { Frame1 + 4, Frame2 + 8 } };
        for (INT i = 0; i < 3; i++)
        {
            const FLOAT* A = Pairs[i][0];
            const FLOAT* B = Pairs[i][1];
            for (INT c = 0; c < 3; c++)
            {
                const INT U = c == 2 ? 0 : c + 1;
                const INT W = c == 0 ? 2 : c - 1;
                DOUBLE Plus = Mul(A[U], B[W]);
                DOUBLE Minus = Mul(A[W], B[U]);
                // only the first pair's first two products are not rounded
                if (i || c)
                {
                    Plus = Round(Plus);
                    Minus = Round(Minus);
                }
                MdtKeaJ(Constraints, 3 + i, 3 + c) = Round(Plus - Minus);
                if (HasBody2)
                    MdtKeaJ(Constraints, 3 + i, 9 + c) = Round(Minus - Plus);
            }
            Rows.Lo[3 + i] = -FLT_MAX;
            Rows.Hi[3 + i] = FLT_MAX;
            Rows.Xi[3 + i] = Round(Dot(A, B));
            const FLOAT* Row = Frame2 + i * 4;
            Rows.C[3 + i] = Round(Dot(Row, Joint->AngularVelocity));
        }
        for (INT i = 0; i < 3; i++)
            K[i] = 1.0 / (Mul(Joint->AngularStiffness[i], Parameters->StepSize) + Joint->AngularDamping[i]);
        K[2] = Round(K[2]);
        for (INT i = 0; i < 3; i++)
        {
            Rows.SlipFactor[3 + i] = Round(K[i]);
            if (Rows.SlipFactor[3 + i] < 0.f)
                Rows.SlipFactor[3 + i] = 0.f;
        }
        for (INT i = 0; i < 3; i++)
            Rows.XGamma[3 + i] = Round(K[i] * Joint->AngularStiffness[i] * Parameters->StepSize);
        MdtKeaEndConstraint(Constraints, 6);
    }

    // 0x001a98f0. two rows keep body 2's frame origin on body 1's primary axis, three keep the frames from turning,
    // and the limit's row slides along the axis. the limit's position is how far along it the origins are apart.
    void MdtPrismaticAddRows(MdtKeaConstraints* Constraints, MdtConstraint* Constraint, const FLOAT* Transforms, MdtBody* const* Bodies,
        const MdtKeaParameters* Parameters)
    {
        MdtPrismatic* Joint = reinterpret_cast<MdtPrismatic*>(Constraint);
        MdtLimit* Limit = &Joint->Limit;
        const MdtKeaRows Rows = MdtKeaGetRows(Constraints);
        for (INT i = 0; i < 6; i++)
            MdtKeaClearRow(Constraints, i);
        const INT* BodyIndex = Constraint->BodyIndex;
        const UBOOL HasBody2 = BodyIndex[1] != -1;
        FLOAT Frame1[16];
        FLOAT Frame2[16];
        MeMatrix4MultiplyMatrix(Frame1, &Constraint->Frame[0].Primary[0], Transforms + BodyIndex[0] * 16);
        if (HasBody2)
            MeMatrix4MultiplyMatrix(Frame2, &Constraint->Frame[1].Primary[0], Transforms + BodyIndex[1] * 16);
        else
        {
            memcpy(Frame2, &Constraint->Frame[1].Primary[0], sizeof(FLOAT) * 3);
            memcpy(Frame2 + 4, Constraint->Frame[1].Orthogonal, sizeof(FLOAT) * 3);
            memcpy(Frame2 + 8, Constraint->Frame[1].Third, sizeof(FLOAT) * 3);
            memcpy(Frame2 + 12, Constraint->Frame[1].Pos, sizeof(FLOAT) * 3);
        }
        const FLOAT* P1 = Frame1;
        const FLOAT* O1 = Frame1 + 4;
        const FLOAT* T1 = Frame1 + 8;
        const FLOAT* P2 = Frame2;
        const FLOAT* O2 = Frame2 + 4;
        const FLOAT* T2 = Frame2 + 8;
        const FLOAT D[3] = { Frame2[12] - Frame1[12], Frame2[13] - Frame1[13], Frame2[14] - Frame1[14] };
        MdtKeaSetBodies(Constraints, Constraint);
        // body 2's frame origin from each body's centre of mass, and the slide row's angular parts
        const FLOAT* Com1 = Transforms + BodyIndex[0] * 16 + 12;
        const FLOAT R1[3] = { Frame2[12] - Com1[0], Frame2[13] - Com1[1], Frame2[14] - Com1[2] };
        const FLOAT A1[3] = { Round(CrossAt(R1, P1, 0)), Round(CrossAt(R1, P1, 1)), Round(CrossAt(R1, P1, 2)) };
        FLOAT R2[3];
        FLOAT A2[3];
        if (!HasBody2)
        {
            R2[0] = Frame2[12];
            R2[1] = Frame2[13];
            R2[2] = Frame2[14];
        }
        else
        {
            const FLOAT* Com2 = Transforms + BodyIndex[1] * 16 + 12;
            for (INT i = 0; i < 3; i++)
                R2[i] = Frame2[12 + i] - Com2[i];
            for (INT i = 0; i < 3; i++)
                A2[i] = Round(CrossAt(R2, P1, i));
        }
        const MdtBody* Body1 = Bodies[BodyIndex[0]];
        DOUBLE Speed = Dot(P1, Body1->LinearVelocity) + Dot(A1, Body1->AngularVelocity);
        if (HasBody2)
        {
            const MdtBody* Body2 = Bodies[BodyIndex[1]];
            Speed = (Speed - Dot(P1, Body2->LinearVelocity)) - Dot(A2, Body2->AngularVelocity);
        }
        if (!Limit->Active)
            Limit->Overshoot = 0.f;
        else
        {
            Limit->Velocity = Round(Speed);
            Limit->Position = Round(-Dot(P1, D));
            MdtLimitUpdatePosition(Limit, 0);
        }
        Rows.Xi[0] = Round(Dot(O1, D));
        Rows.Xi[1] = Round(Dot(T1, D));
        Rows.Xi[2] = Round(Dot(O1, T2));
        Rows.Xi[3] = Round(Dot(T1, P2));
        Rows.Xi[4] = Round(Dot(P1, O2));
        // across the axis
        const FLOAT* Across[2] = { O1, T1 };
        for (INT r = 0; r < 2; r++)
        {
            const FLOAT* N = Across[r];
            for (INT i = 0; i < 3; i++)
                MdtKeaJ(Constraints, r, i) = -N[i];
            for (INT i = 0; i < 3; i++)
                MdtKeaJ(Constraints, r, 3 + i) = Round(CrossAt(N, R1, i));
            if (HasBody2)
            {
                for (INT i = 0; i < 3; i++)
                    MdtKeaJ(Constraints, r, 6 + i) = N[i];
                for (INT i = 0; i < 3; i++)
                    MdtKeaJ(Constraints, r, 9 + i) = Round(CrossAt(R2, N, i));
            }
        }
        // no turning: body 1's orthogonal axis against body 2's third, its third against body 2's primary, its primary
        // against body 2's orthogonal
        const FLOAT* Pairs[3][2] = { { O1, T2 }, { T1, P2 }, { P1, O2 } };
        for (INT r = 0; r < 3; r++)
        {
            const FLOAT* A = Pairs[r][0];
            const FLOAT* B = Pairs[r][1];
            const FLOAT Axis[3] = { Round(CrossAt(A, B, 0)), Round(CrossAt(A, B, 1)), Round(CrossAt(A, B, 2)) };
            for (INT i = 0; i < 3; i++)
            {
                MdtKeaJ(Constraints, 2 + r, 3 + i) = Axis[i];
                if (HasBody2)
                    MdtKeaJ(Constraints, 2 + r, 9 + i) = -Axis[i];
            }
        }
        for (INT i = 0; i < 5; i++)
        {
            Rows.Lo[i] = -FLT_MAX;
            Rows.Hi[i] = FLT_MAX;
        }
        if (MdtKeaAddStopRow(5, Rows, Parameters, Limit)
            && MdtKeaAddLimitRow(P1, A1, Constraints, Limit, BodyIndex, A2, Bodies, Rows, 5))
            MdtKeaEndConstraint(Constraints, 6);
        else
            MdtKeaEndConstraint(Constraints, 5);
    }

    // 0x001aa9f0. three rows hold body 1's frame origin to body 2's along the steering axis and two across it (body 2's
    // side linear only, written even for the world). along the axis it is a spring about the reference within the
    // limits; past one the row only pushes back and the spring's force at the limit is applied to the bodies directly.
    // then a row keeps the steering axis at right angles to the spin axis, a steering motor row (locked straight on
    // request) and, with enough force, a drive motor row about the spin axis.
    void MdtCarWheelAddRows(MdtKeaConstraints* Constraints, MdtConstraint* Constraint, const FLOAT* Transforms, MdtBody* const* Bodies,
        const MdtKeaParameters* Parameters)
    {
        MdtCarWheel* Wheel = reinterpret_cast<MdtCarWheel*>(Constraint);
        const MdtKeaRows Rows = MdtKeaGetRows(Constraints);
        for (INT i = 0; i < 6; i++)
            MdtKeaClearRow(Constraints, i);
        const INT* BodyIndex = Constraint->BodyIndex;
        FLOAT Frame1[16];
        FLOAT Frame2[16];
        MeMatrix4MultiplyMatrix(Frame1, &Constraint->Frame[0].Primary[0], Transforms + BodyIndex[0] * 16);
        if (BodyIndex[1] == -1)
        {
            memcpy(Frame2 + 4, Constraint->Frame[1].Orthogonal, sizeof(FLOAT) * 3);
            memcpy(Frame2 + 12, Constraint->Frame[1].Pos, sizeof(FLOAT) * 3);
        }
        else
            MeMatrix4MultiplyMatrix(Frame2, &Constraint->Frame[1].Primary[0], Transforms + BodyIndex[1] * 16);
        MdtKeaSetBodies(Constraints, Constraint);
        const FLOAT* Com1 = Transforms + BodyIndex[0] * 16 + 12;
        // pc (engine 0x105a5670): the first component stays in a register
        const DOUBLE R1[3] = { static_cast<DOUBLE>(Frame1[12]) - Com1[0], Frame1[13] - Com1[1], Frame1[14] - Com1[2] };
        const FLOAT* Axis = Frame1;
        const FLOAT* Spin = Frame2 + 4;
        FLOAT Across[2][3];
        // 0x001a6f50 is a copy of MeVector3PlaneSpace, and on the pc it rounds the first axis before it takes the second
        MeVector3PlaneSpace(Axis, Across[0], Across[1], 1);
        const FLOAT* Dirs[3] = { Axis, Across[0], Across[1] };
        for (INT r = 0; r < 3; r++)
        {
            const FLOAT* N = Dirs[r];
            for (INT i = 0; i < 3; i++)
            {
                MdtKeaJ(Constraints, r, i) = N[i];
                MdtKeaJ(Constraints, r, 6 + i) = -N[i];
            }
            for (INT i = 0; i < 3; i++)
                MdtKeaJ(Constraints, r, 3 + i) = Round(CrossAt(R1, N, i));
        }
        const FLOAT D[3] = { Frame1[12] - Frame2[12], Frame1[13] - Frame2[13], Frame1[14] - Frame2[14] };
        for (INT r = 0; r < 3; r++)
            Rows.Xi[r] = Round(Dot(Dirs[r], D));
        for (INT r = 0; r < 3; r++)
        {
            Rows.Lo[r] = -FLT_MAX;
            Rows.Hi[r] = FLT_MAX;
        }

        // the suspension
        INT Side = 0;
        if (Rows.Xi[0] > -Wheel->SuspensionLow)
        {
            Side = -1;
            Rows.Xi[0] += Wheel->SuspensionLow;
            Rows.Hi[0] = 0.f;
        }
        else if (-Wheel->SuspensionHigh > Rows.Xi[0])
        {
            Rows.Xi[0] += Wheel->SuspensionHigh;
            Rows.Lo[0] = 0.f;
            Side = 1;
        }
        else
        {
            Rows.Xi[0] = Wheel->SuspensionReference + Rows.Xi[0];
            const DOUBLE K = 1.0 / (Mul(Parameters->StepSize, Wheel->SuspensionStiffness) + Wheel->SuspensionDamping);
            Rows.SlipFactor[0] = Round(K);
            if (K < 0.0)
                Rows.SlipFactor[0] = 0.f;
            Rows.XGamma[0] = Round(K * Wheel->SuspensionStiffness * Parameters->StepSize);
        }
        if (Side)
        {
            Rows.SlipFactor[0] = Wheel->SuspensionSoftness;
            if (Wheel->SuspensionSoftness < 0.f)
                Rows.SlipFactor[0] = 0.f;
            const FLOAT Limit = Side == 1 ? Wheel->SuspensionHigh : Wheel->SuspensionLow;
            const DOUBLE Magnitude = (static_cast<DOUBLE>(Limit) - Wheel->SuspensionReference) * Wheel->SuspensionStiffness;
            const FLOAT F[3] = { Round(Axis[0] * Magnitude), Round(Axis[1] * Magnitude), Round(Axis[2] * Magnitude) };
            MdtBody* Body1 = Bodies[BodyIndex[0]];
            for (INT i = 0; i < 3; i++)
                Body1->Force[i] = F[i] + Body1->Force[i];
            if (BodyIndex[1] != -1)
            {
                MdtBody* Body2 = Bodies[BodyIndex[1]];
                for (INT i = 0; i < 3; i++)
                    Body2->Force[i] = Body2->Force[i] - F[i];
            }
            Body1->Torque[0] = Round(CrossAt(R1, F, 0) + Body1->Torque[0]);
            Body1->Torque[1] = Round(CrossAt(R1, F, 1) + Body1->Torque[1]);
            Body1->Torque[2] = Round(CrossAt(R1, F, 2)) + Body1->Torque[2];
        }

        // the steering axis at right angles to the spin axis
        const FLOAT Cross[3] = { Round(CrossAt(Spin, Axis, 0)), Round(CrossAt(Spin, Axis, 1)), Round(CrossAt(Spin, Axis, 2)) };
        for (INT i = 0; i < 3; i++)
        {
            MdtKeaJ(Constraints, 3, 3 + i) = -Cross[i];
            MdtKeaJ(Constraints, 3, 9 + i) = Cross[i];
        }
        Rows.Xi[3] = Round(Dot(Axis, Spin));
        Rows.Lo[3] = -FLT_MAX;
        Rows.Hi[3] = FLT_MAX;

        // steering
        for (INT i = 0; i < 3; i++)
        {
            MdtKeaJ(Constraints, 4, 3 + i) = Axis[i];
            MdtKeaJ(Constraints, 4, 9 + i) = -Axis[i];
        }
        Rows.C[4] = -Wheel->SteeringVelocity;
        Rows.Lo[4] = -Wheel->SteeringMaxForce;
        Rows.Hi[4] = Wheel->SteeringMaxForce;
        if (Wheel->bSteeringLocked)
        {
            const FLOAT* O1 = Frame1 + 4;
            const DOUBLE V[3] = { CrossAt(Spin, O1, 0), CrossAt(Spin, O1, 1), CrossAt(Spin, O1, 2) };
            Rows.Xi[4] = Round(Dot(Axis, V));
        }

        // the drive
        if (Wheel->DriveMaxForce <= 0.0001f)
        {
            MdtKeaEndConstraint(Constraints, 5);
            return;
        }
        for (INT i = 0; i < 3; i++)
        {
            MdtKeaJ(Constraints, 5, 3 + i) = Spin[i];
            MdtKeaJ(Constraints, 5, 9 + i) = -Spin[i];
        }
        Rows.C[5] = -Wheel->DriveVelocity;
        Rows.Lo[5] = -Wheel->DriveMaxForce;
        Rows.Hi[5] = Wheel->DriveMaxForce;
        MdtKeaEndConstraint(Constraints, 6);
    }

    // 0x001ad970. springs (Stiffness and Damping) holding the frames' orientations together: two rows keep their
    // primary axes lined up, and a third, unless the rotation is enabled, stops turning about them. the frames come
    // from the bodies' quaternions. when the axes are close to opposite the first two rows are left unset.
    void MdtAngular3AddRows(MdtKeaConstraints* Constraints, MdtConstraint* Constraint, const FLOAT* Transforms, MdtBody* const* Bodies,
        const MdtKeaParameters* Parameters)
    {
        MdtAngular3* Joint = reinterpret_cast<MdtAngular3*>(Constraint);
        const MdtKeaRows Rows = MdtKeaGetRows(Constraints);
        MdtKeaClearRow(Constraints, 0);
        MdtKeaClearRow(Constraints, 1);
        MdtKeaSetBodies(Constraints, Constraint);
        const UBOOL HasBody2 = Constraint->BodyIndex[1] != -1;
        FLOAT Q[4];
        FLOAT W1[4];
        FLOAT W2[4];
        FLOAT M2[9];
        DOUBLE M20[3];
        MeQuaternionFromTM(Q, &Constraint->Frame[0].Primary[0]);
        MdtQuaternionMultiply(Constraint->Body[0]->Quaternion, Q, W1);
        if (HasBody2)
        {
            MeQuaternionFromTM(Q, &Constraint->Frame[1].Primary[0]);
            MdtQuaternionMultiply(Constraint->Body[1]->Quaternion, Q, W2);
            MdtQuaternionToMatrix3(W2, M2, M20);
        }
        else
        {
            MeQuaternionFromTM(W2, &Constraint->Frame[1].Primary[0]);
            for (INT r = 0; r < 3; r++)
                for (INT c = 0; c < 3; c++)
                    M2[r * 3 + c] = (&Constraint->Frame[1].Primary[0])[r * 4 + c];
            for (INT c = 0; c < 3; c++)
                M20[c] = M2[c];
        }
        // the first frame's primary axis
        const DOUBLE TwiceW[2] = { W1[0] * 2.0, W1[1] * 2.0 };
        const FLOAT M1[3] = {
            Round(Mul(W1[0], W1[0]) + Mul(W1[1], W1[1]) - Mul(W1[2], W1[2]) - Mul(W1[3], W1[3])),
            Round(TwiceW[1] * W1[2] + TwiceW[0] * W1[3]),
            Round(TwiceW[1] * W1[3] - TwiceW[0] * W1[2]),
        };
        FLOAT P[4][4];
        for (INT i = 0; i < 4; i++)
            for (INT j = 0; j < 4; j++)
                P[i][j] = W2[j] * W1[i];
        // the second frame's rotation relative to the first, and the first column of its matrix
        const DOUBLE R0 = static_cast<DOUBLE>(P[3][3]) + P[2][2] + P[1][1] + P[0][0];
        const FLOAT R1 = Round(static_cast<DOUBLE>(P[3][2]) - P[1][0] + P[0][1] - P[2][3]);
        const DOUBLE R2 = static_cast<DOUBLE>(P[1][3]) - (static_cast<DOUBLE>(P[3][1]) + P[2][0]) + P[0][2];
        const DOUBLE R3 = static_cast<DOUBLE>(P[2][1]) - P[3][0] - P[1][2] + P[0][3];
        const FLOAT Twice[2] = { Round(R0 * 2.0), Round(R1 * 2.0) };
        const FLOAT MR0 = Round(Mul(R1, R1) + R0 * R0 - R2 * R2 - R3 * R3);
        const FLOAT MR3 = Round(Twice[1] * R2 - Twice[0] * R3);
        const FLOAT MR6 = Round(Twice[1] * R3 + Twice[0] * R2);
        const DOUBLE T = MR0 + 1.0;
        FLOAT K2;
        if (T + T > 1e-6f)
        {
            K2 = Round(T + T);
            const DOUBLE Root = sqrt(static_cast<DOUBLE>(K2));
            const FLOAT K = Round(1.0 / (T + Root));
            const FLOAT M = Round((Root + 1.0) / (((MR0 + 3.0) * Root + K2 * 2.0) * T));
            Rows.Xi[0] = MR3 * K;
            Rows.Xi[1] = MR6 * K;
            // the first axis against each of the second frame's; which of them are rounded follows the pc's registers
            const FLOAT C0 = Round(CrossAt(M1, M20, 0));
            const FLOAT C1 = Round(CrossAt(M1, M20, 1));
            const DOUBLE C2 = CrossAt(M1, M20, 2);
            const FLOAT D0 = Round(CrossAt(M1, M2 + 3, 0) * K);
            const DOUBLE D1 = CrossAt(M1, M2 + 3, 1) * K;
            const DOUBLE D2 = Mul(Round(CrossAt(M1, M2 + 3, 2)), K);
            const DOUBLE E0 = Mul(Round(CrossAt(M1, M2 + 6, 0)), K);
            const DOUBLE E1 = Mul(Round(CrossAt(M1, M2 + 6, 1)), K);
            const FLOAT E2 = Round(CrossAt(M1, M2 + 6, 2)) * K;
            const DOUBLE N1 = Mul(MR3, M);
            const DOUBLE N2 = Mul(MR6, M);
            const FLOAT N2Stored = Round(N2);
            MdtKeaJ(Constraints, 0, 3) = Round(D0 - C0 * N1);
            MdtKeaJ(Constraints, 0, 4) = Round(D1 - C1 * N1);
            MdtKeaJ(Constraints, 0, 5) = Round(D2 - C2 * N1);
            MdtKeaJ(Constraints, 1, 3) = Round(E0 - C0 * N2);
            MdtKeaJ(Constraints, 1, 4) = Round(E1 - Mul(C1, N2Stored));
            MdtKeaJ(Constraints, 1, 5) = Round(E2 - C2 * N2Stored);
            if (HasBody2)
            {
                for (INT i = 0; i < 3; i++)
                {
                    MdtKeaJ(Constraints, 0, 9 + i) = -MdtKeaJ(Constraints, 0, 3 + i);
                    MdtKeaJ(Constraints, 1, 9 + i) = -MdtKeaJ(Constraints, 1, 3 + i);
                }
            }
            for (INT i = 0; i < 2; i++)
            {
                Rows.Lo[i] = -FLT_MAX;
                Rows.Hi[i] = FLT_MAX;
            }
            K2 = Round(1.0 / (Mul(Joint->Stiffness, Parameters->StepSize) + Joint->Damping));
            for (INT i = 0; i < 2; i++)
            {
                Rows.SlipFactor[i] = K2;
                if (K2 < 0.f)
                    Rows.SlipFactor[i] = 0.f;
            }
            for (INT i = 0; i < 2; i++)
                Rows.XGamma[i] = Round(Mul(K2, Joint->Stiffness) * Parameters->StepSize);
        }
        else
        {
            // pc (engine 0x105a8a40): the third row then takes what its register was last used for, a square of the
            // second frame's quaternion. port: with the world that is never set, and 0 here.
            K2 = HasBody2 ? W2[2] * W2[2] : 0.f;
        }
        if (Joint->bRotationEnabled)
        {
            MdtKeaEndConstraint(Constraints, 2);
            return;
        }
        MdtKeaClearRow(Constraints, 2);
        const FLOAT A[3] = {
            Round((static_cast<DOUBLE>(P[1][1]) + P[0][0] - P[3][3] - P[2][2]) * 0.5),
            Round((static_cast<DOUBLE>(P[0][3]) + P[1][2] + P[2][1] + P[3][0]) * 0.5),
            Round((static_cast<DOUBLE>(P[1][3]) - P[0][2] + P[3][1] - P[2][0]) * 0.5),
        };
        for (INT i = 0; i < 3; i++)
            MdtKeaJ(Constraints, 2, 3 + i) = A[i];
        if (HasBody2)
            for (INT i = 0; i < 3; i++)
                MdtKeaJ(Constraints, 2, 9 + i) = -A[i];
        Rows.Lo[2] = -FLT_MAX;
        Rows.Hi[2] = FLT_MAX;
        Rows.Xi[2] = -R1;
        Rows.SlipFactor[2] = K2;
        if (K2 < 0.f)
            Rows.SlipFactor[2] = 0.f;
        Rows.XGamma[2] = Round(Mul(K2, Joint->Stiffness) * Parameters->StepSize);
        MdtKeaEndConstraint(Constraints, 3);
    }

    // 0x001af280. one row: free while the primary axes are within the cone, else a spring turning them back in
    // about their cross product.
    void MdtConeLimitAddRows(MdtKeaConstraints* Constraints, MdtConstraint* Constraint, const FLOAT* Transforms, MdtBody* const* Bodies,
        const MdtKeaParameters* Parameters)
    {
        MdtConeLimit* Cone = reinterpret_cast<MdtConeLimit*>(Constraint);
        const MdtKeaRows Rows = MdtKeaGetRows(Constraints);
        MdtKeaClearRow(Constraints, 0);
        const INT* BodyIndex = Constraint->BodyIndex;
        FLOAT Frame1[16];
        FLOAT Frame2[16];
        MeMatrix4MultiplyMatrix(Frame1, &Constraint->Frame[0].Primary[0], Transforms + BodyIndex[0] * 16);
        if (BodyIndex[1] == -1)
            memcpy(Frame2, &Constraint->Frame[1].Primary[0], sizeof(FLOAT) * 3);
        else
            MeMatrix4MultiplyMatrix(Frame2, &Constraint->Frame[1].Primary[0], Transforms + BodyIndex[1] * 16);
        FLOAT Cos = Round(Dot(Frame1, Frame2));
        MdtKeaSetBodies(Constraints, Constraint);
        // pc (engine 0x105aa890): a nan counts as within the cone
        if (!(Cone->CosConeAngle > Cos))
        {
            for (INT i = 0; i < 6; i++)
                MdtKeaJ(Constraints, 0, i) = 0.f;
            if (BodyIndex[1] != -1)
                for (INT i = 6; i < 12; i++)
                    MdtKeaJ(Constraints, 0, i) = 0.f;
            Rows.Xi[0] = 0.f;
            Rows.Lo[0] = -FLT_MAX;
            Rows.Hi[0] = FLT_MAX;
            MdtKeaEndConstraint(Constraints, 1);
            return;
        }
        if (Cos < 1.f)
        {
            if (Cos < -1.f)
                Cos = -1.f;
        }
        else
            Cos = 1.f;
        const DOUBLE Angle = acos(static_cast<DOUBLE>(Cos));
        FLOAT Axis[3] = { Round(CrossAt(Frame1, Frame2, 0)), Round(CrossAt(Frame1, Frame2, 1)), Round(CrossAt(Frame1, Frame2, 2)) };
        const DOUBLE LengthSquared = Dot(Axis, Axis);
        if (LengthSquared > 0.0)
        {
            // the first component is scaled before the scale is rounded
            const DOUBLE Inv = 1.0 / sqrt(LengthSquared);
            Axis[0] = Round(Axis[0] * Inv);
            Axis[1] *= Round(Inv);
            Axis[2] *= Round(Inv);
        }
        else
        {
            Axis[0] = 1.f;
            Axis[1] = 0.f;
            Axis[2] = 0.f;
        }
        for (INT i = 0; i < 3; i++)
        {
            MdtKeaJ(Constraints, 0, i) = 0.f;
            MdtKeaJ(Constraints, 0, 3 + i) = Axis[i];
        }
        if (BodyIndex[1] != -1)
        {
            for (INT i = 0; i < 3; i++)
            {
                MdtKeaJ(Constraints, 0, 6 + i) = 0.f;
                MdtKeaJ(Constraints, 0, 9 + i) = -Axis[i];
            }
        }
        Rows.Xi[0] = Round(Cone->ConeAngle - Angle);
        Rows.Lo[0] = 0.f;
        Rows.Hi[0] = FLT_MAX;
        const DOUBLE K = 1.0 / (Mul(Parameters->StepSize, Cone->Stiffness) + Cone->Damping);
        Rows.SlipFactor[0] = Round(K);
        if (K < 0.0)
            Rows.SlipFactor[0] = 0.f;
        Rows.XGamma[0] = Round(K * Cone->Stiffness * Parameters->StepSize);
        MdtKeaEndConstraint(Constraints, 1);
    }


    // 0x001a8330. the normal row, then up to two friction rows across the normal: along the sliding direction (or the
    // contact's Direction with option 1) and across that. with two and no Direction they are turned an eighth of a
    // turn and their limits scaled by 1/sqrt(2). a world contact with a velocity (option 0x100) adds that velocity to
    // the friction rows' targets and keeps them in Unknown38 and Unknown3C.
    void MdtContactAddRows(MdtKeaConstraints* Constraints, MdtConstraint* Constraint, const FLOAT* Transforms, MdtBody* const* Bodies,
        const MdtKeaParameters* Parameters)
    {
        MdtContact* Contact = reinterpret_cast<MdtContact*>(Constraint);
        const MdtContactParams& P = Contact->Params;
        const INT E = Constraints->NumRowsExcPadding;
        const DWORD Options = P.Options;
        INT FrictionRows = P.Type == 1 ? 1 : P.Type == 2 ? 2 : 0;
        const UBOOL WorldVelocity = Constraint->BodyIndex[1] == -1 && (Options & 0x100);
        MdtBody* Body1 = Constraint->Body[0];
        MdtBody* Body2 = Constraint->Body[1];
        FLOAT FrictionScale = 1.f;
        FLOAT R1[3];
        MdtBodyGetCenterOfMassPosition(Body1, R1);
        for (INT i = 0; i < 3; i++)
            R1[i] = Contact->Position[i] - R1[i];
        FLOAT V1[3];
        MdtBodyGetVelocityAtPoint(Body1, Contact->Position, V1);
        FLOAT R2[3];
        FLOAT V2[3];
        if (Body2)
        {
            MdtBodyGetCenterOfMassPosition(Body2, R2);
            for (INT i = 0; i < 3; i++)
                R2[i] = Contact->Position[i] - R2[i];
            MdtBodyGetVelocityAtPoint(Body2, Contact->Position, V2);
        }
        else if (Options & 0x100)
        {
            for (INT i = 0; i < 3; i++)
                V2[i] = Contact->Velocity[i];
        }
        else
        {
            V2[0] = V2[1] = V2[2] = 0.f;
        }
        const FLOAT* N = Contact->Normal;
        FLOAT V[3] = { V1[0] - V2[0], V1[1] - V2[1], V1[2] - V2[2] };
        const FLOAT Along = Round(Dot(V, N));
        MdtKeaSetBodies(Constraints, Constraint);
        const UBOOL HasBody2 = Body2 != nullptr;

        // the normal
        MdtKeaClearRow(Constraints, 0);
        MdtKeaSetLinearRow(Constraints, 0, R1, N, R2, HasBody2);
        Constraints->Xi[E] = -Contact->Penetration;
        Constraints->Lo[E] = (Options & 8) ? -P.MaxAdhesiveForce : 0.f;
        Constraints->Hi[E] = FLT_MAX;
        if (Options & 4)
        {
            Constraints->SlipFactor[E] = P.Softness;
            if (P.Softness < 0.f)
                Constraints->SlipFactor[E] = 0.f;
        }
        if ((Options & 2) && Along < -P.VelocityThreshold)
            Constraints->C[E] = -(P.Restitution * Along);
        if (Options & 0x100)
            Constraints->C[E] = Round(Dot(N, Contact->Velocity) + Constraints->C[E]);

        if (FrictionRows)
        {
            FLOAT T[3];
            if (Options & 1)
            {
                const DOUBLE Along2 = Dot(Contact->Direction, N);
                T[0] = Round(Contact->Direction[0] - Along2 * N[0]);
                T[1] = Round(Contact->Direction[1] - Mul(Round(Along2), N[1]));
                T[2] = Round(Contact->Direction[2] - Mul(Round(Along2), N[2]));
            }
            else
            {
                for (INT i = 0; i < 3; i++)
                    T[i] = Round(V[i] - Mul(Along, N[i]));
            }
            DOUBLE Length = Dot(T, T);
            if (Length > 0.0)
            {
                Length = sqrt(Length);
                const DOUBLE Inv = 1.0 / Length;
                for (INT i = 0; i < 3; i++)
                    T[i] = Round(T[i] * Inv);
            }
            else
            {
                T[0] = 1.f;
                T[1] = 0.f;
                T[2] = 0.f;
                Length = 0.0;
            }
            // too little sliding for a direction: one row is dropped, two take any pair across the normal (0x001a6f50
            // is a copy of MeVector3PlaneSpace)
            FLOAT B[3];
            if (FrictionRows == 1)
            {
                if (Length < 0.001f)
                    FrictionRows = 0;
            }
            else if (Length < 0.001f)
                MeVector3PlaneSpace(N, T, B);
            else
            {
                for (INT i = 0; i < 3; i++)
                    B[i] = Round(CrossAt(T, N, i));
                if (!(Options & 1))
                {
                    FrictionScale = 0.70710677f;
                    const FLOAT K = 0.70710677f;
                    // pc (engine 0x105a2ad0): three of the six products are stored first
                    const DOUBLE TK[3] = { Mul(T[0], K), Mul(T[1], K), Round(Mul(T[2], K)) };
                    const DOUBLE BK[3] = { Mul(B[0], K), Round(Mul(B[1], K)), Round(Mul(B[2], K)) };
                    for (INT i = 0; i < 3; i++)
                    {
                        T[i] = Round(BK[i] + TK[i]);
                        B[i] = Round(TK[i] - BK[i]);
                    }
                }
            }
            if (FrictionRows)
            {
                MdtKeaClearRow(Constraints, 1);
                MdtKeaSetLinearRow(Constraints, 1, R1, T, R2, HasBody2);
                if (Options & 0x10)
                {
                    Constraints->SlipFactor[E + 1] = P.PrimarySlip;
                    if (P.PrimarySlip < 0.f)
                        Constraints->SlipFactor[E + 1] = 0.f;
                }
                if (Options & 0x40)
                    Constraints->C[E + 1] = P.Unknown38;
                if (WorldVelocity)
                {
                    Constraints->C[E + 1] = Round(Dot(T, Contact->Velocity) + Constraints->C[E + 1]);
                    Contact->Params.Unknown38 = Constraints->C[E + 1];
                }
                const FLOAT Limit = P.PrimaryFrictionModel == 0 || P.PrimaryFrictionModel == 1 ? FrictionScale * P.PrimaryFriction : FLT_MAX;
                Constraints->Hi[E + 1] = Limit;
                Constraints->Lo[E + 1] = -Limit;
            }
            if (FrictionRows == 2)
            {
                MdtKeaClearRow(Constraints, 2);
                MdtKeaSetLinearRow(Constraints, 2, R1, B, R2, HasBody2);
                if (Options & 0x20)
                {
                    Constraints->SlipFactor[E + 2] = P.SecondarySlip;
                    if (P.SecondarySlip < 0.f)
                        Constraints->SlipFactor[E + 2] = 0.f;
                }
                if (Options & 0x80)
                    Constraints->C[E + 2] = P.Unknown3C;
                if (WorldVelocity)
                {
                    Constraints->C[E + 2] = Round(Dot(B, Contact->Velocity) + Constraints->C[E + 2]);
                    Contact->Params.Unknown3C = Constraints->C[E + 2];
                }
                const FLOAT Limit = P.SecondaryFrictionModel == 0 || P.SecondaryFrictionModel == 1 ? FrictionScale * P.SecondaryFriction : FLT_MAX;
                Constraints->Hi[E + 2] = Limit;
                Constraints->Lo[E + 2] = -Limit;
            }
        }
        MdtKeaEndConstraint(Constraints, FrictionRows + 1);
    }

    // 0x001a8b60. each contact takes the group's key and bodies, and friction model 1 its share of the group's
    // NormalForce times its coefficient.
    void MdtContactGroupAddRows(MdtKeaConstraints* Constraints, MdtConstraint* Constraint, const FLOAT* Transforms, MdtBody* const* Bodies,
        const MdtKeaParameters* Parameters)
    {
        MdtContactGroup* Group = reinterpret_cast<MdtContactGroup*>(Constraint);
        const FLOAT Share = Group->Count ? Group->NormalForce / static_cast<FLOAT>(Group->Count) : 0.f;
        for (MdtContact* Contact = Group->First; Contact; Contact = Contact->Next)
        {
            Contact->Base.Key = Constraint->Key;
            Contact->Base.BodyIndex[0] = Constraint->BodyIndex[0];
            Contact->Base.BodyIndex[1] = Constraint->BodyIndex[1];
            Contact->Base.Body[0] = Constraint->Body[0];
            Contact->Base.Body[1] = Constraint->Body[1];
            if (Contact->Params.PrimaryFrictionModel == 1)
                Contact->Params.PrimaryFriction = Share * Contact->Params.PrimaryFrictionCoefficient;
            if (Contact->Params.SecondaryFrictionModel == 1)
                Contact->Params.SecondaryFriction = Share * Contact->Params.SecondaryFrictionCoefficient;
            MdtContactAddRows(Constraints, &Contact->Base, Transforms, Bodies, Parameters);
        }
    }

    // 0x00165fe0. bodies only change while the constraint is disabled.
    void MdtConstraintSetBodiesDefault(MdtConstraint* Constraint, MdtBody* Body1, MdtBody* Body2)
    {
        if (Constraint->Flags & 1)
            return;
        Constraint->Body[0] = Body1;
        Constraint->Body[1] = Body2;
    }

    // 0x001657e0. a world axis becomes both frames' primary axis, with any two axes at right angles to it.
    void MdtConstraintSetAxisDefault(MdtConstraint* Constraint, FLOAT X, FLOAT Y, FLOAT Z)
    {
        FLOAT Axis[3] = { X, Y, Z };
        if (!(fabs(Dot(Axis, Axis) - 1.0) < 0.001f))
            MeVector3Normalize(Axis);
        FLOAT Orthogonal[3];
        FLOAT Third[3];
        MeVector3PlaneSpace(Axis, Orthogonal, Third);
        for (INT i = 0; i < 2; i++)
        {
            MdtConvertVector(nullptr, Axis, Constraint->Body[i], Constraint->Frame[i].Primary);
            MdtConvertVector(nullptr, Orthogonal, Constraint->Body[i], Constraint->Frame[i].Orthogonal);
            MdtConvertVector(nullptr, Third, Constraint->Body[i], Constraint->Frame[i].Third);
        }
    }

    // 0x00165640. a constraint from the world's pool, not yet reset.
    MdtConstraint* MdtConstraintCreate(MdtWorld* World)
    {
        MdtConstraint* Constraint = static_cast<MdtConstraint*>(MePools.GetStruct(&World->ConstraintPool));
        if (!Constraint)
            return nullptr;
        Constraint->World = World;
        Constraint->Body[1] = nullptr;
        Constraint->Body[0] = nullptr;
        Constraint->AddRows = nullptr;
        Constraint->MaxRows = 0;
        Constraint->Flags = 0;
        Constraint->Key = 0;
        return Constraint;
    }

    // normalizes P and O when they are off unit length and fills in the third axis. pc (engine 0x10593080): O's scale
    // is rounded and its first component is not until the third axis is taken.
    void MakeAxes(FLOAT* P, FLOAT* O, FLOAT* Third)
    {
        if (!(fabs(Dot(P, P) - 1.0) < 0.001f))
            MeVector3Normalize(P);
        DOUBLE O0 = O[0];
        const DOUBLE LengthSquared = Dot(O, O);
        if (!(fabs(LengthSquared - 1.0) < 0.001f))
        {
            if (LengthSquared > 0.0)
            {
                const FLOAT Scale = Round(1.0 / sqrt(LengthSquared));
                O0 = Mul(Scale, O[0]);
                O[1] *= Scale;
                O[2] *= Scale;
            }
            else
            {
                O0 = 1.0;
                O[1] = 0.f;
                O[2] = 0.f;
            }
        }
        const DOUBLE Wide[3] = { O0, O[1], O[2] };
        for (INT i = 0; i < 3; i++)
            Third[i] = Round(CrossAt(P, Wide, i));
        O[0] = Round(O0);
    }
}

// 0x00165680. both frames become the identity at the body's center.
void MdtConstraintReset(MdtConstraint* Constraint)
{
    Constraint->BodyIndex[1] = -1;
    Constraint->BodyIndex[0] = -1;
    Constraint->Flags = 0;
    Constraint->UserData = nullptr;
    for (INT i = 0; i < 4; i++)
    {
        Constraint->Force[0][i] = 0.f;
        Constraint->Force[1][i] = 0.f;
        Constraint->Torque[0][i] = 0.f;
        Constraint->Torque[1][i] = 0.f;
    }
    for (INT i = 0; i < 3; i++)
    {
        Constraint->Unknown13C[i] = 0.f;
        Constraint->Unknown148[i] = 0.f;
    }
    for (INT i = 0; i < 2; i++)
    {
        for (INT j = 0; j < 4; j++)
        {
            Constraint->Frame[i].Primary[j] = j == 0 ? 1.f : 0.f;
            Constraint->Frame[i].Orthogonal[j] = j == 1 ? 1.f : 0.f;
            Constraint->Frame[i].Third[j] = j == 2 ? 1.f : 0.f;
            Constraint->Frame[i].Pos[j] = j == 3 ? 1.f : 0.f;
        }
    }
    MeDictNodeInit(&Constraint->WorldNode, const_cast<void*>(DictKey(Constraint->Key)));
    Constraint->WorldNode.Data = Constraint;
    for (INT i = 0; i < 2; i++)
    {
        MeDictNodeInit(&Constraint->BodyNode[i], const_cast<void*>(DictKey(Constraint->Key)));
        Constraint->BodyNode[i].Data = Constraint;
    }
}

// 0x00166000. needs at least one body.
void MdtConstraintEnable(MdtConstraint* Constraint)
{
    if ((Constraint->Flags & 1) || (!Constraint->Body[0] && !Constraint->Body[1]))
        return;
    MdtWorld* World = Constraint->World;
    Constraint->Flags |= 1;
    MeDictInsert(&World->EnabledConstraints, &Constraint->WorldNode, DictKey(Constraint->Key));
    World->EnabledConstraintCount++;
    for (INT i = 0; i < 2; i++)
    {
        if (Constraint->Body[i])
            MeDictInsert(&Constraint->Body[i]->Constraints, &Constraint->BodyNode[i], DictKey(Constraint->Key));
    }
}

// 0x00166080
void MdtConstraintDisable(MdtConstraint* Constraint)
{
    if (!(Constraint->Flags & 1))
        return;
    MdtWorld* World = Constraint->World;
    Constraint->Flags &= ~1;
    MeDictDelete(&World->EnabledConstraints, &Constraint->WorldNode);
    World->EnabledConstraintCount--;
    for (INT i = 0; i < 2; i++)
    {
        if (Constraint->Body[i])
            MeDictDelete(&Constraint->Body[i]->Constraints, &Constraint->BodyNode[i]);
    }
}

// 0x001658f0
UBOOL MdtConstraintIsEnabled(MdtConstraint* Constraint)
{
    return Constraint->Flags & 1;
}

// 0x001660f0
void MdtConstraintDestroy(MdtConstraint* Constraint)
{
    if (Constraint->Flags & 1)
        MdtConstraintDisable(Constraint);
    MdtWorld* World = Constraint->World;
    if (Constraint->Type == 5 && World->ContactGroupDestroyCB)
        World->ContactGroupDestroyCB(reinterpret_cast<MdtContactGroup*>(Constraint));
    Constraint->Type = -1;
    MePools.PutStruct(&World->ConstraintPool, Constraint);
}

// 0x00165b60
void MdtConstraintSetBodies(MdtConstraint* Constraint, MdtBody* Body1, MdtBody* Body2)
{
    Constraint->SetBodies(Constraint, Body1, Body2);
}

// 0x00165970
MdtBody* MdtConstraintGetBody(MdtConstraint* Constraint, INT Index)
{
    return Constraint->Body[Index];
}

// 0x00165a10. body 1's frame position in the world.
void MdtConstraintGetPosition(MdtConstraint* Constraint, FLOAT* Position)
{
    MdtConvertPositionVector(Constraint->Body[1], Constraint->Frame[1].Pos, nullptr, Position);
}

// 0x00165990
void MdtConstraintGetForce(MdtConstraint* Constraint, INT Index, FLOAT* Force)
{
    Force[0] = Constraint->Force[Index][0];
    Force[1] = Constraint->Force[Index][1];
    Force[2] = Constraint->Force[Index][2];
}

// 0x001659d0
void MdtConstraintGetTorque(MdtConstraint* Constraint, INT Index, FLOAT* Torque)
{
    Torque[0] = Constraint->Torque[Index][0];
    Torque[1] = Constraint->Torque[Index][1];
    Torque[2] = Constraint->Torque[Index][2];
}

// 0x00165bf0. a position in the body's frame, made relative to its center of mass.
void MdtConstraintBodySetPositionRel(MdtConstraint* Constraint, INT Index, FLOAT X, FLOAT Y, FLOAT Z)
{
    MdtBody* Body = Constraint->Body[Index];
    FLOAT* Pos = Constraint->Frame[Index].Pos;
    Pos[0] = X;
    Pos[1] = Y;
    Pos[2] = Z;
    if (Body && Body->HasComOffset)
    {
        Pos[0] = X - Body->ComOffset[0];
        Pos[1] = Y - Body->ComOffset[1];
        Pos[2] = Z - Body->ComOffset[2];
    }
}

// 0x00165b80. a world position.
void MdtConstraintBodySetPosition(MdtConstraint* Constraint, INT Index, FLOAT X, FLOAT Y, FLOAT Z)
{
    const FLOAT Pos[3] = { X, Y, Z };
    MdtConvertPositionVector(nullptr, Pos, Constraint->Body[Index], Constraint->Frame[Index].Pos);
}

// 0x00165e00. axes in the body's frame.
void MdtConstraintBodySetAxesRel(MdtConstraint* Constraint, INT Index, FLOAT PX, FLOAT PY, FLOAT PZ, FLOAT OX, FLOAT OY, FLOAT OZ)
{
    FLOAT P[3] = { PX, PY, PZ };
    FLOAT O[3] = { OX, OY, OZ };
    FLOAT Third[3];
    MakeAxes(P, O, Third);
    for (INT i = 0; i < 3; i++)
    {
        Constraint->Frame[Index].Primary[i] = P[i];
        Constraint->Frame[Index].Orthogonal[i] = O[i];
        Constraint->Frame[Index].Third[i] = Third[i];
    }
}

// 0x00165c70. world axes. pc (engine 0x10592e40): both axes are stored as floats before the third is taken.
void MdtConstraintBodySetAxes(MdtConstraint* Constraint, INT Index, FLOAT PX, FLOAT PY, FLOAT PZ, FLOAT OX, FLOAT OY, FLOAT OZ)
{
    FLOAT P[3] = { PX, PY, PZ };
    FLOAT O[3] = { OX, OY, OZ };
    if (!(fabs(Dot(P, P) - 1.0) < 0.001f))
        MeVector3Normalize(P);
    if (!(fabs(Dot(O, O) - 1.0) < 0.001f))
        MeVector3Normalize(O);
    const FLOAT Third[3] = { Round(CrossAt(P, O, 0)), Round(CrossAt(P, O, 1)), Round(CrossAt(P, O, 2)) };
    MdtBody* Body = Constraint->Body[Index];
    MdtConvertVector(nullptr, P, Body, Constraint->Frame[Index].Primary);
    MdtConvertVector(nullptr, O, Body, Constraint->Frame[Index].Orthogonal);
    MdtConvertVector(nullptr, Third, Body, Constraint->Frame[Index].Third);
}

// ---------------------------------------------------------------------------------------------- limits

// 0x00184c90. both ends rigid and at zero.
void MdtLimitReset(MdtLimit* Limit)
{
    Limit->Overshoot = 0.f;
    Limit->DesiredVelocity = 0.f;
    Limit->MaxForce = 0.f;
    Limit->PositionOffset = 0.f;
    Limit->Position = 0.f;
    Limit->PreviousPosition = 0.f;
    Limit->Velocity = 0.f;
    Limit->Motorized = 0;
    Limit->Unknown1C = 0;
    Limit->Limited = 0;
    Limit->Active = 0;
    Limit->OffsetSet = 0;
    Limit->UnknownC = 0;
    Limit->StiffnessThreshold = FLT_MAX;
    Limit->Lower.Stop = 0.f;
    Limit->Lower.Restitution = 1.f;
    Limit->Lower.Stiffness = FLT_MAX;
    Limit->Lower.Damping = 0.f;
    Limit->Upper.Stop = 0.f;
    Limit->Upper.Restitution = 1.f;
    Limit->Upper.Stiffness = FLT_MAX;
    Limit->Upper.Damping = 0.f;
}

// 0x00184d00
MdtSingleLimit* MdtLimitGetLowerLimit(MdtLimit* Limit)
{
    return &Limit->Lower;
}

// 0x00184d10
MdtSingleLimit* MdtLimitGetUpperLimit(MdtLimit* Limit)
{
    return &Limit->Upper;
}

// 0x00184d30
void MdtLimitSetLimited(MdtLimit* Limit, UBOOL Limited)
{
    Limit->Limited = Limited;
    Limit->Active = Limited || Limit->Motorized || Limit->Unknown1C;
}

// 0x00184de0
void MdtLimitSetLimitedForceMotor(MdtLimit* Limit, FLOAT DesiredVelocity, FLOAT MaxForce)
{
    Limit->DesiredVelocity = DesiredVelocity;
    Limit->Motorized = MaxForce != 0.f;
    Limit->Unknown1C = 0;
    Limit->MaxForce = MaxForce < 0.f ? -MaxForce : MaxForce;
}

// 0x00184da0
void MdtLimitActivateMotor(MdtLimit* Limit, UBOOL Motorized)
{
    Limit->Motorized = Motorized;
    if (Motorized)
        Limit->Unknown1C = 0;
    Limit->Active = Motorized || Limit->Limited || Limit->Unknown1C;
}

// 0x00184d20
FLOAT MdtLimitGetPosition(MdtLimit* Limit)
{
    return Limit->PositionOffset + Limit->Position;
}

// 0x00184d60
void MdtLimitActivate(MdtLimit* Limit, UBOOL Active)
{
    Limit->Active = Active || Limit->Limited || Limit->Motorized || Limit->Unknown1C;
}

// 0x001850f0. reads Active through the shared getter at 0x00184cf0.
void MdtLimitDriveToPosition(MdtLimit* Limit, FLOAT Position, FLOAT Gap, FLOAT MaxVelocity, FLOAT MaxForce)
{
    // the limit's position is not rounded on the way (pc engine 0x10594a59)
    const FLOAT Error = Round(static_cast<DOUBLE>(Limit->PositionOffset) + Limit->Position - Position);
    if (!Limit->Active)
        MdtLimitActivate(Limit, 1);
    if (Error < -Gap)
        MdtLimitSetLimitedForceMotor(Limit, MaxVelocity, MaxForce);
    else if (Gap < Error)
        MdtLimitSetLimitedForceMotor(Limit, -MaxVelocity, MaxForce);
    else
        MdtLimitSetLimitedForceMotor(Limit, Round(-(static_cast<DOUBLE>(MaxVelocity) / Gap * Error)), MaxForce);
}

// 0x00184c20
void MdtSingleLimitSetStop(MdtSingleLimit* Limit, FLOAT Stop)
{
    Limit->Stop = Stop;
}

// 0x00184c10
FLOAT MdtSingleLimitGetStop(MdtSingleLimit* Limit)
{
    return Limit->Stop;
}

// 0x00184c30
void MdtSingleLimitSetStiffness(MdtSingleLimit* Limit, FLOAT Stiffness)
{
    Limit->Stiffness = Stiffness >= 0.f ? Stiffness : -Stiffness;
}

// 0x00184c60
void MdtSingleLimitSetDamping(MdtSingleLimit* Limit, FLOAT Damping)
{
    Limit->Damping = Damping >= 0.f ? Damping : -Damping;
}

// ---------------------------------------------------------------------------------------------- joint types

// 0x00184590
MdtBSJoint* MdtBSJointCreate(MdtWorld* World)
{
    MdtConstraint* Constraint = MdtConstraintCreate(World);
    if (!Constraint)
        return nullptr;
    Constraint->Type = 0;
    Constraint->AddRows = MdtBSJointAddRows;
    Constraint->MaxRows = 3;
    Constraint->SetBodies = MdtConstraintSetBodiesDefault;
    Constraint->SetAxis = MdtConstraintSetAxisDefault;
    if (MdtConstraintIsEnabled(Constraint))
        MdtConstraintDisable(Constraint);
    MdtConstraintReset(Constraint);
    return reinterpret_cast<MdtBSJoint*>(Constraint);
}

// 0x00184ba0
MdtHinge* MdtHingeCreate(MdtWorld* World)
{
    MdtConstraint* Constraint = MdtConstraintCreate(World);
    if (!Constraint)
        return nullptr;
    Constraint->Type = 1;
    Constraint->AddRows = MdtHingeAddRows;
    Constraint->MaxRows = 6;
    Constraint->SetBodies = MdtConstraintSetBodiesDefault;
    Constraint->SetAxis = MdtConstraintSetAxisDefault;
    if (MdtConstraintIsEnabled(Constraint))
        MdtConstraintDisable(Constraint);
    MdtHinge* Hinge = reinterpret_cast<MdtHinge*>(Constraint);
    MdtLimitReset(&Hinge->Limit);
    MdtConstraintReset(Constraint);
    return Hinge;
}

namespace
{
    // 0x00184aa0. an eighth of a turn each way with no give.
    void MdtSkeletalReset(MdtSkeletal* Joint)
    {
        if (MdtConstraintIsEnabled(&Joint->Base))
            MdtConstraintDisable(&Joint->Base);
        const FLOAT CosHalfAngle = static_cast<FLOAT>(cos(0.39269909262657166));
        Joint->TwistType = 2;
        Joint->ConeType = 2;
        Joint->Unknown160 = 0;
        Joint->TwistStiffness = FLT_MAX;
        Joint->ConeStiffness = FLT_MAX;
        Joint->TwistDamping = FLT_MAX;
        Joint->ConeDamping = FLT_MAX;
        Joint->CosTwistHalfAngle = CosHalfAngle;
        Joint->CosConeHalfAngleX = CosHalfAngle;
        Joint->CosConeHalfAngleY = CosHalfAngle;
        MdtConstraintReset(&Joint->Base);
    }
}

// 0x00184b20
MdtSkeletal* MdtSkeletalCreate(MdtWorld* World)
{
    MdtConstraint* Constraint = MdtConstraintCreate(World);
    if (!Constraint)
        return nullptr;
    Constraint->Type = 9;
    Constraint->AddRows = MdtSkeletalAddRows;
    Constraint->MaxRows = 5;
    Constraint->SetBodies = MdtConstraintSetBodiesDefault;
    Constraint->SetAxis = MdtConstraintSetAxisDefault;
    MdtSkeletal* Joint = reinterpret_cast<MdtSkeletal*>(Constraint);
    MdtSkeletalReset(Joint);
    return Joint;
}

// 0x00184570
MdtBSJoint* MdtConstraintDCastBSJoint(MdtConstraint* Constraint)
{
    return Constraint->Type == 0 ? reinterpret_cast<MdtBSJoint*>(Constraint) : nullptr;
}

// 0x00184b70
MdtHinge* MdtConstraintDCastHinge(MdtConstraint* Constraint)
{
    return Constraint->Type == 1 ? reinterpret_cast<MdtHinge*>(Constraint) : nullptr;
}

// 0x00184940
MdtSkeletal* MdtConstraintDCastSkeletal(MdtConstraint* Constraint)
{
    return Constraint->Type == 9 ? reinterpret_cast<MdtSkeletal*>(Constraint) : nullptr;
}

// 0x00188330. name guessed: the constraint if it is a contact (type 4).
MdtConstraint* MdtConstraintDCastContact(MdtConstraint* Constraint)
{
    return Constraint->Type == 4 ? Constraint : nullptr;
}

// 0x00184610. name guessed: the constraint if it is a contact group (type 5).
MdtConstraint* MdtConstraintDCastContactGroup(MdtConstraint* Constraint)
{
    return Constraint->Type == 5 ? Constraint : nullptr;
}

// 0x00184b90
MdtLimit* MdtHingeGetLimit(MdtHinge* Hinge)
{
    return &Hinge->Limit;
}

// 0x001849a0
void MdtSkeletalSetConeType(MdtSkeletal* Joint, INT Type)
{
    Joint->ConeType = Type;
}

// 0x00184a40
void MdtSkeletalSetTwistType(MdtSkeletal* Joint, INT Type)
{
    Joint->TwistType = Type;
}

// 0x00184960
FLOAT MdtSkeletalGetConeHalfAngleX(MdtSkeletal* Joint)
{
    return Round(acos(static_cast<DOUBLE>(Joint->CosConeHalfAngleX)) * 2.0);
}

// 0x00184980
FLOAT MdtSkeletalGetConeHalfAngleY(MdtSkeletal* Joint)
{
    return Round(acos(static_cast<DOUBLE>(Joint->CosConeHalfAngleY)) * 2.0);
}

// 0x001849c0. angles are full angles; the joint keeps the cosine of half.
void MdtSkeletalSetConeHalfAngleX(MdtSkeletal* Joint, FLOAT Angle)
{
    Joint->CosConeHalfAngleX = Round(cos(Angle * 0.5));
}

// 0x001849e0
void MdtSkeletalSetConeHalfAngleY(MdtSkeletal* Joint, FLOAT Angle)
{
    Joint->CosConeHalfAngleY = Round(cos(Angle * 0.5));
}

// 0x00184a60
void MdtSkeletalSetTwistHalfAngle(MdtSkeletal* Joint, FLOAT Angle)
{
    Joint->CosTwistHalfAngle = Round(cos(Angle * 0.5));
}

// 0x00184a00
void MdtSkeletalSetConeStiffness(MdtSkeletal* Joint, FLOAT Stiffness)
{
    Joint->ConeStiffness = Stiffness;
}

// 0x00184a20
void MdtSkeletalSetConeDamping(MdtSkeletal* Joint, FLOAT Damping)
{
    Joint->ConeDamping = Damping;
}

// 0x00188560, the same code as MdtContactSetPenetration
void MdtSkeletalSetTwistStiffness(MdtSkeletal* Joint, FLOAT Stiffness)
{
    Joint->TwistStiffness = Stiffness;
}

// 0x00184a80
void MdtSkeletalSetTwistDamping(MdtSkeletal* Joint, FLOAT Damping)
{
    Joint->TwistDamping = Damping;
}

namespace
{
    // 0x0018e520
    void MdtFixedPathReset(MdtFixedPath* Joint)
    {
        if (MdtConstraintIsEnabled(&Joint->Base))
            MdtConstraintDisable(&Joint->Base);
        for (INT i = 0; i < 3; i++)
        {
            Joint->Unknown160[i] = 0.f;
            Joint->Unknown160[3 + i] = 0.f;
            Joint->Velocity[0][i] = 0.f;
            Joint->Velocity[1][i] = 0.f;
        }
        MdtConstraintReset(&Joint->Base);
    }
}

// 0x0018e560
MdtFixedPath* MdtFixedPathCreate(MdtWorld* World)
{
    MdtConstraint* Constraint = MdtConstraintCreate(World);
    if (!Constraint)
        return nullptr;
    Constraint->Type = 6;
    Constraint->AddRows = MdtFixedPathAddRows;
    Constraint->MaxRows = 3;
    Constraint->SetBodies = MdtConstraintSetBodiesDefault;
    Constraint->SetAxis = MdtConstraintSetAxisDefault;
    MdtFixedPath* Joint = reinterpret_cast<MdtFixedPath*>(Constraint);
    MdtFixedPathReset(Joint);
    return Joint;
}

namespace
{
    // 0x0018d740. the default, then the primary axis is the first body's x axis.
    void MdtAngular3SetBodies(MdtConstraint* Constraint, MdtBody* Body1, MdtBody* Body2)
    {
        MdtConstraintSetBodiesDefault(Constraint, Body1, Body2);
        FLOAT TM[16];
        MdtBodyGetTransform(Body1, TM);
        // 0x00165c60 calls the constraint's SetAxis; the xbox passes null for a constraint of another type
        Constraint->SetAxis(Constraint, TM[0], TM[1], TM[2]);
    }

    // 0x0018d800
    void MdtAngular3Reset(MdtAngular3* Joint)
    {
        if (MdtConstraintIsEnabled(&Joint->Base))
            MdtConstraintDisable(&Joint->Base);
        Joint->Base.BodyIndex[1] = 0;
        Joint->Base.BodyIndex[0] = 0;
        Joint->bRotationEnabled = 0;
        Joint->Stiffness = FLT_MAX;
        Joint->Damping = FLT_MAX;
        MdtConstraintReset(&Joint->Base);
    }

    // 0x00185350
    void MdtConeLimitReset(MdtConeLimit* Joint)
    {
        if (MdtConstraintIsEnabled(&Joint->Base))
            MdtConstraintDisable(&Joint->Base);
        Joint->ConeAngle = 3.14159265f;
        Joint->CosConeAngle = -1.f;
        Joint->Stiffness = FLT_MAX;
        Joint->Damping = FLT_MAX;
        MdtConstraintReset(&Joint->Base);
    }

    // 0x00197c70
    void MdtRPROJointReset(MdtRPROJoint* Joint)
    {
        if (MdtConstraintIsEnabled(&Joint->Base))
            MdtConstraintDisable(&Joint->Base);
        Joint->TargetRotation[0] = 1.f;
        Joint->Rotation2[0] = 1.f;
        Joint->Rotation1[0] = 1.f;
        Joint->bRotation2 = 0;
        Joint->bRotation1 = 0;
        for (INT i = 0; i < 3; i++)
        {
            Joint->TargetRotation[1 + i] = 0.f;
            Joint->TargetAngularVelocity[i] = 0.f;
            Joint->Rotation2[1 + i] = 0.f;
            Joint->Rotation1[1 + i] = 0.f;
            Joint->Unknown188[i] = 0.f;
            Joint->Unknown198[i] = 0.f;
        }
        for (INT i = 0; i < 6; i++)
            Joint->MaxForce[i] = FLT_MAX;
        MdtConstraintReset(&Joint->Base);
    }
}

// 0x0018d850
MdtAngular3* MdtAngular3Create(MdtWorld* World)
{
    MdtConstraint* Constraint = MdtConstraintCreate(World);
    if (!Constraint)
        return nullptr;
    Constraint->Type = 12;
    Constraint->AddRows = MdtAngular3AddRows;
    Constraint->MaxRows = 3;
    Constraint->SetBodies = MdtAngular3SetBodies;
    Constraint->SetAxis = MdtConstraintSetAxisDefault;
    MdtAngular3* Joint = reinterpret_cast<MdtAngular3*>(Constraint);
    MdtAngular3Reset(Joint);
    return Joint;
}

// 0x0018d7a0
void MdtAngular3EnableRotation(MdtAngular3* Joint, UBOOL bEnable)
{
    Joint->bRotationEnabled = bEnable;
}

// 0x00184660, the shared "+0x160" getter
UBOOL MdtAngular3RotationIsEnabled(MdtAngular3* Joint)
{
    return Joint->bRotationEnabled;
}

// 0x0018d7c0
void MdtAngular3SetStiffness(MdtAngular3* Joint, FLOAT Stiffness)
{
    Joint->Stiffness = Stiffness;
}

// 0x0018d7e0
void MdtAngular3SetDamping(MdtAngular3* Joint, FLOAT Damping)
{
    Joint->Damping = Damping;
}

// 0x001853a0
MdtConeLimit* MdtConeLimitCreate(MdtWorld* World)
{
    MdtConstraint* Constraint = MdtConstraintCreate(World);
    if (!Constraint)
        return nullptr;
    Constraint->Type = 15;
    Constraint->AddRows = MdtConeLimitAddRows;
    Constraint->MaxRows = 1;
    Constraint->SetBodies = MdtConstraintSetBodiesDefault;
    Constraint->SetAxis = MdtConstraintSetAxisDefault;
    MdtConeLimit* Joint = reinterpret_cast<MdtConeLimit*>(Constraint);
    MdtConeLimitReset(Joint);
    return Joint;
}

// 0x00197d00
MdtRPROJoint* MdtRPROJointCreate(MdtWorld* World)
{
    MdtConstraint* Constraint = MdtConstraintCreate(World);
    if (!Constraint)
        return nullptr;
    Constraint->Type = 7;
    Constraint->AddRows = MdtRPROJointAddRows;
    Constraint->MaxRows = 6;
    Constraint->SetBodies = MdtConstraintSetBodiesDefault;
    Constraint->SetAxis = MdtConstraintSetAxisDefault;
    MdtRPROJoint* Joint = reinterpret_cast<MdtRPROJoint*>(Constraint);
    MdtRPROJointReset(Joint);
    return Joint;
}

// 0x001caa10. a ball and socket that also keeps two axes at right angles (type 8).
MdtConstraint* MdtUniversalCreate(MdtWorld* World)
{
    MdtConstraint* Constraint = MdtConstraintCreate(World);
    if (!Constraint)
        return nullptr;
    Constraint->Type = 8;
    Constraint->AddRows = MdtUniversalAddRows;
    Constraint->MaxRows = 4;
    Constraint->SetBodies = MdtConstraintSetBodiesDefault;
    Constraint->SetAxis = MdtConstraintSetAxisDefault;
    if (MdtConstraintIsEnabled(Constraint))
        MdtConstraintDisable(Constraint);
    MdtConstraintReset(Constraint);
    return Constraint;
}

// 0x001ca9f0
MdtConstraint* MdtConstraintDCastUniversal(MdtConstraint* Constraint)
{
    return Constraint->Type == 8 ? Constraint : nullptr;
}

// 0x00197bf0
MdtRPROJoint* MdtConstraintDCastRPROJoint(MdtConstraint* Constraint)
{
    return Constraint->Type == 7 ? reinterpret_cast<MdtRPROJoint*>(Constraint) : nullptr;
}

// 0x00197c40
void MdtRPROJointSetLinearMaxForce(MdtRPROJoint* Joint, FLOAT X, FLOAT Y, FLOAT Z)
{
    Joint->MaxForce[3] = X;
    Joint->MaxForce[4] = Y;
    Joint->MaxForce[5] = Z;
}

// 0x00197c10
void MdtRPROJointSetAngularMaxForce(MdtRPROJoint* Joint, FLOAT X, FLOAT Y, FLOAT Z)
{
    Joint->MaxForce[0] = X;
    Joint->MaxForce[1] = Y;
    Joint->MaxForce[2] = Z;
}

// 0x001852e0
MdtConeLimit* MdtConstraintDCastConeLimit(MdtConstraint* Constraint)
{
    return Constraint->Type == 15 ? reinterpret_cast<MdtConeLimit*>(Constraint) : nullptr;
}

// 0x00185300
void MdtConeLimitSetConeHalfAngle(MdtConeLimit* Joint, FLOAT Angle)
{
    Joint->ConeAngle = Angle;
    Joint->CosConeAngle = Round(cos(static_cast<DOUBLE>(Angle)));
}

// 0x0018d7e0, shared with MdtAngular3SetDamping
void MdtConeLimitSetStiffness(MdtConeLimit* Joint, FLOAT Stiffness)
{
    Joint->Stiffness = Stiffness;
}

// 0x00185330
void MdtConeLimitSetDamping(MdtConeLimit* Joint, FLOAT Damping)
{
    Joint->Damping = Damping;
}

// 0x0018d720
MdtAngular3* MdtConstraintDCastAngular3(MdtConstraint* Constraint)
{
    return Constraint->Type == 12 ? reinterpret_cast<MdtAngular3*>(Constraint) : nullptr;
}

namespace
{
    // 0x001ca670. the axis (normalized when off unit length) and two at right angles to it become both frames' axes,
    // and body 2's frame origin goes where body 1's centre of mass is.
    void MdtPrismaticSetAxis(MdtConstraint* Constraint, FLOAT X, FLOAT Y, FLOAT Z)
    {
        MdtPrismatic* Joint = MdtConstraintDCastPrismatic(Constraint);
        MdtBody* Body1 = Joint->Base.Body[0];
        FLOAT D[3] = { Body1->ComTM[12], Body1->ComTM[13], Body1->ComTM[14] };
        if (Constraint->Body[1])
        {
            const MdtBody* Body2 = Joint->Base.Body[1];
            for (INT i = 0; i < 3; i++)
                D[i] -= Body2->ComTM[12 + i];
        }
        FLOAT Axis[3] = { X, Y, Z };
        if (!(fabs(Dot(Axis, Axis) - 1.0) < 0.001f))
            MeVector3Normalize(Axis);
        FLOAT Orthogonal[3];
        FLOAT Third[3];
        MeVector3PlaneSpace(Axis, Orthogonal, Third);
        for (INT i = 0; i < 2; i++)
        {
            MdtConvertVector(nullptr, Axis, Joint->Base.Body[i], Joint->Base.Frame[i].Primary);
            MdtConvertVector(nullptr, Orthogonal, Joint->Base.Body[i], Joint->Base.Frame[i].Orthogonal);
            MdtConvertVector(nullptr, Third, Joint->Base.Body[i], Joint->Base.Frame[i].Third);
        }
        MdtConvertVector(nullptr, D, Joint->Base.Body[1], Joint->Base.Frame[1].Pos);
    }

    // 0x001ca550, a copy of MdtAngular3SetBodies
    void MdtSpring6SetBodies(MdtConstraint* Constraint, MdtBody* Body1, MdtBody* Body2)
    {
        MdtConstraintSetBodiesDefault(Constraint, Body1, Body2);
        FLOAT TM[16];
        MdtBodyGetTransform(Body1, TM);
        Constraint->SetAxis(Constraint, TM[0], TM[1], TM[2]);
    }

    // 0x001ca5a0. rigid springs with no damping and no drive.
    void MdtSpring6Reset(MdtSpring6* Joint)
    {
        if (MdtConstraintIsEnabled(&Joint->Base))
            MdtConstraintDisable(&Joint->Base);
        Joint->Base.BodyIndex[1] = 0;
        Joint->Base.BodyIndex[0] = 0;
        for (INT i = 0; i < 3; i++)
        {
            Joint->LinearStiffness[i] = FLT_MAX;
            Joint->LinearDamping[i] = 0.f;
            Joint->AngularStiffness[i] = FLT_MAX;
            Joint->AngularDamping[i] = 0.f;
            Joint->LinearVelocity[i] = 0.f;
            Joint->AngularVelocity[i] = 0.f;
        }
        MdtConstraintReset(&Joint->Base);
    }
}

namespace
{
    // 0x001ca8f0. the wheel at body 1's origin turning about z with y across, a stiff steering motor, no drive, and
    // limits far apart.
    void MdtCarWheelReset(MdtCarWheel* Wheel)
    {
        MdtConstraint* Constraint = &Wheel->Base;
        if (MdtConstraintIsEnabled(Constraint))
            MdtConstraintDisable(Constraint);
        Constraint->Frame[0].Pos[0] = 0.f;
        Constraint->Frame[0].Pos[1] = 0.f;
        Constraint->Frame[0].Pos[2] = 0.f;
        MdtConstraintBodySetAxesRel(Constraint, 0, 0.f, 0.f, 1.f, 0.f, 1.f, 0.f);
        MdtConstraintBodySetAxesRel(Constraint, 1, 0.f, 0.f, 1.f, 0.f, 1.f, 0.f);
        Wheel->SuspensionStiffness = 0.f;
        Wheel->SuspensionDamping = 0.f;
        Wheel->SteeringVelocity = 0.f;
        Wheel->SteeringMaxForce = 1e9f;
        Wheel->DriveVelocity = 0.f;
        Wheel->DriveMaxForce = 0.f;
        Wheel->bSteeringLocked = 0;
        Wheel->SuspensionHigh = 1e9f;
        Wheel->SuspensionLow = -1e9f;
        Wheel->SuspensionReference = 0.f;
        Wheel->SuspensionSoftness = 0.f;
        MdtConstraintReset(Constraint);
    }
}

// 0x001ca9a0
MdtCarWheel* MdtCarWheelCreate(MdtWorld* World)
{
    MdtConstraint* Constraint = MdtConstraintCreate(World);
    if (!Constraint)
        return nullptr;
    Constraint->Type = 3;
    Constraint->AddRows = MdtCarWheelAddRows;
    Constraint->MaxRows = 6;
    Constraint->SetBodies = MdtConstraintSetBodiesDefault;
    Constraint->SetAxis = MdtConstraintSetAxisDefault;
    MdtCarWheel* Wheel = reinterpret_cast<MdtCarWheel*>(Constraint);
    MdtCarWheelReset(Wheel);
    return Wheel;
}

// 0x001ca860
MdtCarWheel* MdtConstraintDCastCarWheel(MdtConstraint* Constraint)
{
    return Constraint->Type == 3 ? reinterpret_cast<MdtCarWheel*>(Constraint) : nullptr;
}

// 0x001ca880
void MdtCarWheelSetSteeringLock(MdtCarWheel* Wheel, UBOOL bLock)
{
    Wheel->bSteeringLocked = bLock;
}

// 0x001ca8a0
void MdtCarWheelSetSuspension(MdtCarWheel* Wheel, FLOAT Stiffness, FLOAT Damping, FLOAT Softness, FLOAT Low, FLOAT High,
    FLOAT Reference)
{
    Wheel->SuspensionStiffness = Stiffness;
    Wheel->SuspensionDamping = Damping;
    Wheel->SuspensionSoftness = Softness;
    Wheel->SuspensionLow = Low;
    Wheel->SuspensionHigh = High;
    Wheel->SuspensionReference = Reference;
}

// 0x001ca7f0
MdtPrismatic* MdtPrismaticCreate(MdtWorld* World)
{
    MdtConstraint* Constraint = MdtConstraintCreate(World);
    if (!Constraint)
        return nullptr;
    Constraint->Type = 2;
    Constraint->AddRows = MdtPrismaticAddRows;
    Constraint->MaxRows = 6;
    Constraint->SetBodies = MdtConstraintSetBodiesDefault;
    Constraint->SetAxis = MdtPrismaticSetAxis;
    if (MdtConstraintIsEnabled(Constraint))
        MdtConstraintDisable(Constraint);
    MdtPrismatic* Joint = reinterpret_cast<MdtPrismatic*>(Constraint);
    MdtLimitReset(&Joint->Limit);
    MdtConstraintReset(Constraint);
    return Joint;
}

// 0x001ca650
MdtPrismatic* MdtConstraintDCastPrismatic(MdtConstraint* Constraint)
{
    return Constraint->Type == 2 ? reinterpret_cast<MdtPrismatic*>(Constraint) : nullptr;
}

// shared with MdtHingeGetLimit
MdtLimit* MdtPrismaticGetLimit(MdtPrismatic* Joint)
{
    return &Joint->Limit;
}

// 0x001ca600
MdtSpring6* MdtSpring6Create(MdtWorld* World)
{
    MdtConstraint* Constraint = MdtConstraintCreate(World);
    if (!Constraint)
        return nullptr;
    Constraint->Type = 13;
    Constraint->AddRows = MdtSpring6AddRows;
    Constraint->MaxRows = 6;
    Constraint->SetBodies = MdtSpring6SetBodies;
    Constraint->SetAxis = MdtConstraintSetAxisDefault;
    MdtSpring6* Joint = reinterpret_cast<MdtSpring6*>(Constraint);
    MdtSpring6Reset(Joint);
    return Joint;
}

// 0x001ca4b0
MdtSpring6* MdtConstraintDCastSpring6(MdtConstraint* Constraint)
{
    return Constraint->Type == 13 ? reinterpret_cast<MdtSpring6*>(Constraint) : nullptr;
}

// 0x001ca4d0. the setters ignore an axis outside 0 to 2.
void MdtSpring6SetLinearStiffness(MdtSpring6* Joint, INT Axis, FLOAT Stiffness)
{
    if (Axis >= 0 && Axis < 3)
        Joint->LinearStiffness[Axis] = Stiffness;
}

// 0x001ca4f0
void MdtSpring6SetLinearDamping(MdtSpring6* Joint, INT Axis, FLOAT Damping)
{
    if (Axis >= 0 && Axis < 3)
        Joint->LinearDamping[Axis] = Damping;
}

// 0x001ca510
void MdtSpring6SetAngularStiffness(MdtSpring6* Joint, INT Axis, FLOAT Stiffness)
{
    if (Axis >= 0 && Axis < 3)
        Joint->AngularStiffness[Axis] = Stiffness;
}

// 0x001ca530
void MdtSpring6SetAngularDamping(MdtSpring6* Joint, INT Axis, FLOAT Damping)
{
    if (Axis >= 0 && Axis < 3)
        Joint->AngularDamping[Axis] = Damping;
}

// 0x0018e4d0
MdtFixedPath* MdtConstraintDCastFixedPath(MdtConstraint* Constraint)
{
    return Constraint->Type == 6 ? reinterpret_cast<MdtFixedPath*>(Constraint) : nullptr;
}

// 0x0018e4f0
void MdtFixedPathSetVelocity(MdtFixedPath* Joint, INT Index, FLOAT X, FLOAT Y, FLOAT Z)
{
    FLOAT* Velocity = Joint->Velocity[Index ? 1 : 0];
    Velocity[0] = X;
    Velocity[1] = Y;
    Velocity[2] = Z;
}

// ---------------------------------------------------------------------------------------------- contacts

// 0x00165fc0. the key only changes while the constraint is disabled.
void MdtConstraintSetSortKey(MdtConstraint* Constraint, INT Key)
{
    if (!(Constraint->Flags & 1))
        Constraint->Key = Key;
}

namespace
{
    // 0x00188620
    void MdtContactReset(MdtContact* Contact)
    {
        if (MdtConstraintIsEnabled(&Contact->Base))
            MdtConstraintDisable(&Contact->Base);
        Contact->Penetration = 0.f;
        for (INT i = 0; i < 3; i++)
        {
            Contact->Position[i] = 0.f;
            Contact->Normal[i] = 0.f;
            Contact->Direction[i] = 0.f;
            Contact->Velocity[i] = 0.f;
        }
        Contact->Direction[0] = 1.f;
        Contact->Normal[1] = 1.f;
        Contact->Next = nullptr;
        Contact->Prev = nullptr;
        Contact->Group = nullptr;
        Contact->Unknown1E8 = FLT_MAX;
        MdtContactParamsReset(&Contact->Params);
        MdtConstraintReset(&Contact->Base);
    }

    // 0x00184680. adds the contact to the end of the group's list.
    void MdtContactGroupAppendContact(MdtContactGroup* Group, MdtContact* Contact)
    {
        if (!Group->First)
        {
            Group->Last = Contact;
            Group->First = Contact;
            Contact->Prev = nullptr;
            Contact->Next = nullptr;
        }
        else
        {
            Contact->Prev = Group->Last;
            Group->Last->Next = Contact;
            Group->Last = Contact;
        }
        Contact->Group = Group;
        Group->Count++;
    }

    // 0x001846f0
    void MdtContactGroupRemoveContact(MdtContactGroup* Group, MdtContact* Contact)
    {
        if (Group->First == Contact)
            Group->First = Contact->Next;
        else
            Contact->Prev->Next = Contact->Next;
        if (Group->Last == Contact)
            Group->Last = Contact->Prev;
        else
            Contact->Next->Prev = Contact->Prev;
        Contact->Prev = nullptr;
        Contact->Next = nullptr;
        Contact->Group = nullptr;
        Group->Count--;
    }
}

// 0x001886a0
MdtContact* MdtContactCreate(MdtWorld* World)
{
    MdtConstraint* Constraint = MdtConstraintCreate(World);
    if (!Constraint)
        return nullptr;
    MdtContact* Contact = reinterpret_cast<MdtContact*>(Constraint);
    Constraint->Type = 4;
    Constraint->AddRows = MdtContactAddRows;
    Constraint->MaxRows = 3;
    Contact->Next = nullptr;
    Contact->Prev = nullptr;
    Constraint->SetBodies = MdtConstraintSetBodiesDefault;
    Constraint->SetAxis = MdtConstraintSetAxisDefault;
    MdtContactReset(Contact);
    return Contact;
}

// 0x00188350, shared with MdtBodyGetPosition
void MdtContactGetPosition(MdtContact* Contact, FLOAT* Position)
{
    Position[0] = Contact->Position[0];
    Position[1] = Contact->Position[1];
    Position[2] = Contact->Position[2];
}

// 0x00188380
void MdtContactGetNormal(MdtContact* Contact, FLOAT* Normal)
{
    Normal[0] = Contact->Normal[0];
    Normal[1] = Contact->Normal[1];
    Normal[2] = Contact->Normal[2];
}

// 0x001883b0
FLOAT MdtContactGetPenetration(MdtContact* Contact)
{
    return Contact->Penetration;
}

// 0x001883f0
MdtContactParams* MdtContactGetParams(MdtContact* Contact)
{
    return &Contact->Params;
}

// 0x001885a0
void MdtContactSetVelocity(MdtContact* Contact, FLOAT X, FLOAT Y, FLOAT Z)
{
    Contact->Velocity[0] = X;
    Contact->Velocity[2] = Z;
    Contact->Velocity[1] = Y;
    if (Dot(Contact->Velocity, Contact->Velocity) > 1e-12f)
        Contact->Params.Options |= 0x100;
    else
        Contact->Params.Options &= ~0x100;
}

// 0x00188530
void MdtContactSetNormal(MdtContact* Contact, FLOAT X, FLOAT Y, FLOAT Z)
{
    Contact->Normal[0] = X;
    Contact->Normal[1] = Y;
    Contact->Normal[2] = Z;
}

// 0x00188500
void MdtContactSetPosition(MdtContact* Contact, FLOAT X, FLOAT Y, FLOAT Z)
{
    Contact->Position[0] = X;
    Contact->Position[1] = Y;
    Contact->Position[2] = Z;
}

// 0x00188560
void MdtContactSetPenetration(MdtContact* Contact, FLOAT Penetration)
{
    Contact->Penetration = Penetration;
}

// 0x00188580
void MdtContactSetParams(MdtContact* Contact, const MdtContactParams* Params)
{
    Contact->Params = *Params;
}

// 0x00188400
MdtContact* MdtContactGetNext(MdtContact* Contact)
{
    return Contact->Next;
}

// 0x00184640
McdModelPair* MdtContactGroupGetPair(MdtContactGroup* Group)
{
    return Group->Pair;
}

// 0x00184830. destroys every contact.
void MdtContactGroupReset(MdtContactGroup* Group)
{
    if (MdtConstraintIsEnabled(&Group->Base))
        MdtConstraintDisable(&Group->Base);
    for (MdtContact* Contact = Group->First; Contact;)
    {
        if (MdtConstraintIsEnabled(&Contact->Base))
            MdtConstraintDisable(&Contact->Base);
        MdtContact* Next = MdtContactGetNext(Contact);
        MdtConstraintDestroy(&Contact->Base);
        Contact = Next;
    }
    MdtConstraintReset(&Group->Base);
    Group->First = nullptr;
    Group->Last = nullptr;
    Group->Count = 0;
    Group->Swapped = 0;
    Group->NormalForce = 0.f;
    Group->Pair = nullptr;
}

// 0x001848d0
MdtContactGroup* MdtContactGroupCreate(MdtWorld* World)
{
    MdtConstraint* Constraint = MdtConstraintCreate(World);
    if (!Constraint)
        return nullptr;
    MdtContactGroup* Group = reinterpret_cast<MdtContactGroup*>(Constraint);
    Constraint->Type = 5;
    Constraint->AddRows = MdtContactGroupAddRows;
    Constraint->MaxRows = 0;
    Constraint->SetBodies = MdtConstraintSetBodiesDefault;
    Constraint->SetAxis = MdtConstraintSetAxisDefault;
    Group->First = nullptr;
    Group->Last = nullptr;
    MdtContactGroupReset(Group);
    return Group;
}

// 0x00184660
INT MdtContactGroupGetCount(MdtContactGroup* Group)
{
    return Group->Count;
}

// 0x00184630
MdtContact* MdtContactGroupGetFirstContact(MdtContactGroup* Group)
{
    return Group->First;
}

// 0x00184670
MdtContact* MdtContactGroupGetNextContact(MdtContactGroup* Group, MdtContact* Contact)
{
    return Contact->Next;
}

// 0x00184650. name guessed.
UBOOL MdtContactGroupIsSwapped(MdtContactGroup* Group)
{
    return Group->Swapped;
}

// 0x001845f0. name guessed.
void MdtContactGroupSetPair(MdtContactGroup* Group, McdModelPair* Pair)
{
    Group->Pair = Pair;
}

// 0x00184780. a new contact between the group's bodies at the end of its list.
MdtContact* MdtContactGroupCreateContact(MdtContactGroup* Group)
{
    MdtContact* Contact = MdtContactCreate(Group->Base.World);
    if (Contact)
    {
        MdtContactGroupAppendContact(Group, Contact);
        MdtConstraintSetBodies(&Contact->Base, Group->Base.Body[0], Group->Base.Body[1]);
    }
    return Contact;
}

// 0x001847c0
void MdtContactGroupDestroyContact(MdtContactGroup* Group, MdtContact* Contact)
{
    MdtContactGroupRemoveContact(Group, Contact);
    MdtConstraintDestroy(&Contact->Base);
}

// 0x001847e0. destroys the contacts too. the world's destroy callback runs twice, here and in MdtConstraintDestroy.
void MdtContactGroupDestroy(MdtContactGroup* Group)
{
    for (MdtContact* Contact = Group->First; Contact;)
    {
        MdtContact* Next = Contact->Next;
        MdtConstraintDestroy(&Contact->Base);
        Contact = Next;
    }
    if (Group->Base.World->ContactGroupDestroyCB)
        Group->Base.World->ContactGroupDestroyCB(Group);
    MdtConstraintDestroy(&Group->Base);
}
