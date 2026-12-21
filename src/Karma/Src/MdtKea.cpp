#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include <fcntl.h>
#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

#include "Core.h"
#include "Karma.h"
#include "PortProfile.h"

#if defined(__ARM_NEON__)
#include <arm_neon.h>
#endif
#if defined(__SSE__) || defined(_M_X64)
#include <xmmintrin.h>
#define KEA_SSE 1
#endif

// Kea, Karma's constraint solver. Each partition's rows go through J M^-1 J^T, a block Cholesky factorisation of it
// and a solve for forces between each row's limits. The solver's own names come from its pool and dump strings.

namespace
{
    // pc: karma has two builds of the solver, a plain one and one for SSE, and picks by the cpu (engine 0x1059b530).
    // any pc the game runs on today takes the SSE one, so its sums and their order are the ones here. what the SSE build
    // leaves in x87 code keeps 53 bits until a store, as the game's d3d device is made with D3DCREATE_FPU_PRESERVE; those
    // expressions are in DOUBLE here.

    // the approximate instructions the pc refines. port: other processors get an exact result cut to about as many bits.
    inline FLOAT KeaCutBits(FLOAT X)
    {
        DWORD Bits;
        memcpy(&Bits, &X, 4);
        Bits = (Bits + 0x400) & ~0x7ffu;
        memcpy(&X, &Bits, 4);
        return X;
    }

    // pc (engine 0x1059db60): 1 / sqrt(X) from rsqrtps and one Newton step, which never comes out above the true root.
    // the factor's squares are then a little small and the next pivots a little large. 0 and below give a nan.
    inline FLOAT KeaInvSqrt(FLOAT X)
    {
#if defined(KEA_SSE)
        const FLOAT Y = _mm_cvtss_f32(_mm_rsqrt_ss(_mm_set_ss(X)));
#else
        const FLOAT Y = KeaCutBits(1.f / sqrtf(X));
#endif
        const FLOAT XY = X * Y;
        return 0.5f * (Y * (3.f - XY * Y));
    }

    // pc (engine 0x1059c490): 1 / X from rcpps and one Newton step
    inline FLOAT KeaInverse(FLOAT X)
    {
#if defined(KEA_SSE)
        const FLOAT Y = _mm_cvtss_f32(_mm_rcp_ss(_mm_set_ss(X)));
#else
        const FLOAT Y = KeaCutBits(1.f / X);
#endif
        const FLOAT YX = Y * X;
        return (Y + Y) - YX * Y;
    }

    // Acc[c] = Acc[c] + P[c] X0 + P[4+c] X1 + P[8+c] X2 + P[12+c] X3, added in that order
    inline void KeaAccRows(FLOAT* Acc, const FLOAT* P, const FLOAT* X)
    {
#if defined(__ARM_NEON__)
        float32x4_t T = vld1q_f32(Acc);
        for (INT r = 0; r < 4; r++)
            T = vmlaq_n_f32(T, vld1q_f32(P + r * 4), X[r]);
        vst1q_f32(Acc, T);
#else
        for (INT r = 0; r < 4; r++)
            for (INT c = 0; c < 4; c++)
                Acc[c] = P[r * 4 + c] * X[r] + Acc[c];
#endif
    }

    // the products of each of P's rows with X, one sum per column: L[r * 4 + c] += P[r * 4 + c] X[c]
    inline void KeaAccLanes(FLOAT* L, const FLOAT* P, const FLOAT* X)
    {
#if defined(__ARM_NEON__)
        const float32x4_t V = vld1q_f32(X);
        for (INT r = 0; r < 4; r++)
            vst1q_f32(L + r * 4, vmlaq_f32(vld1q_f32(L + r * 4), vld1q_f32(P + r * 4), V));
#else
        for (INT r = 0; r < 4; r++)
            for (INT c = 0; c < 4; c++)
                L[r * 4 + c] = P[r * 4 + c] * X[c] + L[r * 4 + c];
#endif
    }

    // the four columns' sums added up, in the pc's order
    inline FLOAT KeaLaneSum(const FLOAT* L)
    {
        return (L[1] + L[3]) + (L[0] + L[2]);
    }

    // rounds X up to a multiple of M (the xbox's signed version; X is never negative here)
    INT KeaRoundUp(INT X, INT M)
    {
        return X % M ? X - X % M + M : X;
    }

    BYTE* KeaAlign(void* P, PTRINT Alignment)
    {
        return reinterpret_cast<BYTE*>((reinterpret_cast<PTRINT>(P) + Alignment - 1) & ~(Alignment - 1));
    }

    // ------------------------------------------------------------------------------------------ scratch pool

    // 0x004ab494 and 0x004ab4b0
    BYTE* GKeaPoolNext;
    BYTE* GKeaPoolEnd;
    // 0x004ab490 and 0x004ab4a4: where the pool stood at each open frame
    INT   GKeaPoolDepth;
    BYTE* GKeaPoolFrames[3];
    // 0x004ab498: the dump settings of the step being solved
    const MdtKeaParameters* GKeaDump;
    // 0x004ab49c: the partition being solved
    INT   GKeaPartition;
    // 0x004ab4a0: the file the dump writes partitions to. the dump closes its own file, so this stays 0.
    INT   GKeaDumpFile;

    // 0x0018ffe0
    void keaPoolInit(void* Pool, INT Size)
    {
        GKeaPoolNext = static_cast<BYTE*>(Pool);
        GKeaPoolDepth = 0;
        GKeaPoolEnd = static_cast<BYTE*>(Pool) + Size;
    }

    // 0x0018ffa0
    void keaPoolPushFrame()
    {
        GKeaPoolFrames[GKeaPoolDepth++] = GKeaPoolNext;
    }

    // 0x0018ffc0
    void keaPoolPopFrame()
    {
        GKeaPoolNext = GKeaPoolFrames[--GKeaPoolDepth];
    }

    // 0x00190010; inlined in the workspace layout
    void* keaPoolAlloc(INT Size, const char* Name)
    {
        if (Size % 16)
            MeFatalError(3, "keaPoolAlloc: allocating %s of size %d. Size must be a multiple of 16 bytes.\n", Name, Size);
        if (GKeaPoolNext + Size > GKeaPoolEnd)
            MeFatalError(3, "Kea error:Memory pool size exceeded when allocating %s of size %d\nPool ends at %08x\n"
                "If memory were allocated, pool would end at %08x", Name, Size, static_cast<DWORD>(reinterpret_cast<PTRINT>(GKeaPoolEnd)),
                static_cast<DWORD>(reinterpret_cast<PTRINT>(GKeaPoolNext + Size)));
        void* Mem = GKeaPoolNext;
        GKeaPoolNext += Size;
        return Mem;
    }

    // ------------------------------------------------------------------------------------------ files

    // 0x001ec0d0. mode 0 reads, 1 creates for writing, 2 reads and writes, 3 reads binary.
    INT MeOpen(const char* Name, INT Mode)
    {
        INT Flags;
        INT Permissions = 0;
        switch (Mode)
        {
        case 0:
            Flags = O_RDONLY;
            break;
        case 1:
            Flags = O_WRONLY | O_CREAT | O_TRUNC;
            Permissions = 0600;
            break;
        case 2:
            // pc (engine 0x105fc7b0): made when it is not there, and written at its end
            Flags = O_RDWR | O_CREAT | O_APPEND;
            // port: the pc passes the mode, 2, as the permissions
            Permissions = 0600;
            break;
        case 3:
            Flags = O_RDONLY;
            break;
        default:
            MeFatalError(3, "Invalid mode parameter %d passed to MeOpen()", Mode);
            Flags = Mode;
            break;
        }
        return open(Name, Flags, Permissions);
    }

    // 0x001ec140
    INT MeWrite(INT File, const void* Data, INT Size)
    {
        return static_cast<INT>(write(File, Data, Size));
    }

    // 0x001ec160
    void MeClose(INT File)
    {
        close(File);
    }

    // 0x001cf9a0 (name invented). opens Name under the first resource directory, or each in turn with SearchAll.
    // a name that already starts with the directory is used as it is. the xbox looked on its disc first.
    // pc (engine 0x105fc8e0, the list at 0x10681cf0): the first directory is the one the game runs in, and there are
    // 21. port: the pc returns whatever a register holds when none has the file, ours the last failure.
    INT MeOpenResource(const char* Name, INT Mode, UBOOL SearchAll)
    {
        static const char* const Directories[] = { "", "Resources/", "../Resources/",
            "../../Resources/", "../../../Resources/", "../../../../Resources/", "../bin/Resources/",
            "../../bin/Resources/", "../../../bin/Resources/", "../../../../bin/Resources/",
            "../../../../demos/Resources/", "../Resources/ka_files/", "../../Resources/ka_files/",
            "../../../Resources/ka_files/", "../../../../Resources/ka_files/", "../bin/Resources/ka_files/",
            "../../bin/Resources/ka_files/", "../../../bin/Resources/ka_files/", "../../../../bin/Resources/ka_files/",
            "../../../../demos/Resources/ka_files/", "Resources/ka_files/", nullptr };
        INT File = 0;
        for (const char* const* Dir = Directories; *Dir; Dir++)
        {
            char Path[260] = "";
            if (strncmp(Name, *Dir, strlen(*Dir)))
                strncat(Path, *Dir, sizeof(Path) - 1 - strlen(Path));
            strncat(Path, Name, sizeof(Path) - 1 - strlen(Path));
            File = MeOpen(Path, Mode);
            if (File >= 0 || !SearchAll)
                return File;
        }
        return File;
    }

    // ------------------------------------------------------------------------------------------ input dump

    DWORD KeaBits(FLOAT F)
    {
        DWORD D;
        memcpy(&D, &F, sizeof(D));
        return D;
    }

    // 0x001c83f0
    void KeaDumpInts(INT File, const char* Name, INT Count, const INT* Values)
    {
        char Text[256];
        MeWrite(File, Text, snprintf(Text, sizeof(Text), "%s\n", Name));
        for (INT i = 0; i < Count; i++)
            MeWrite(File, Text, snprintf(Text, sizeof(Text), "%d\n", Values[i]));
    }

    // 0x001c8480
    void KeaDumpReals(INT File, const char* Name, INT Count, const FLOAT* Values)
    {
        char Text[256];
        MeWrite(File, Text, snprintf(Text, sizeof(Text), "%s\n", Name));
        for (INT i = 0; i < Count; i++)
            MeWrite(File, Text, snprintf(Text, sizeof(Text), "%08x\n", KeaBits(Values[i])));
    }

    // 0x001c8510
    void KeaDumpVector(INT File, const char* Name, const FLOAT* V)
    {
        KeaDumpReals(File, Name, 4, V);
    }

    // 0x001c8590
    void KeaDumpReal(INT File, const char* Name, FLOAT Value)
    {
        char Text[256];
        MeWrite(File, Text, snprintf(Text, sizeof(Text), "%s\n", Name));
        MeWrite(File, Text, snprintf(Text, sizeof(Text), "%08x\n", KeaBits(Value)));
    }

    // 0x001c85f0
    void KeaDumpInt(INT File, const char* Name, INT Value)
    {
        char Text[256];
        MeWrite(File, Text, snprintf(Text, sizeof(Text), "%s\n", Name));
        MeWrite(File, Text, snprintf(Text, sizeof(Text), "%d\n", Value));
    }

    // 0x001c8650. writes everything the solver is given, floats as their bits; Karma's PC build has the same writer.
    void KeaDumpInput(const MdtKeaConstraints& C, const MdtKeaParameters& P, MdtBody* const* Bodies, INT NumBodies)
    {
        const INT File = MeOpenResource(GKeaDump->DumpFile, 2, 0);
        printf("-- writing kea input to file %s\n", GKeaDump->DumpFile);
        KeaDumpReal(File, "gamma", P.Gamma);
        KeaDumpReal(File, "epsilon", P.Epsilon);
        KeaDumpReal(File, "stepsize", P.StepSize);
        KeaDumpInt(File, "max_iterations", P.MaxIterations);
        KeaDumpInt(File, "num_partitions", C.NumPartitions);
        KeaDumpInt(File, "max_partitions", C.MaxPartitions);
        KeaDumpInts(File, "num_rows_exc_padding_partition", C.NumPartitions, C.NumRowsExcPaddingPartition);
        KeaDumpInts(File, "num_rows_inc_padding_partition", C.NumPartitions, C.NumRowsIncPaddingPartition);
        KeaDumpInts(File, "num_constraints_partition", C.NumPartitions, C.NumConstraintsPartition);
        KeaDumpInt(File, "num_rows_inc_padding", C.NumRowsIncPadding);
        KeaDumpInt(File, "num_rows_exc_padding", C.NumRowsExcPadding);
        KeaDumpInt(File, "max_rows_inc_padding", C.MaxRowsIncPadding);
        KeaDumpInt(File, "num_constraints", C.NumConstraints);
        KeaDumpInt(File, "max_constraints", C.MaxConstraints);
        char Text[256];
        MeWrite(File, Text, snprintf(Text, sizeof(Text), "Jstore\n"));
        for (INT b = 0; b < C.NumRowsIncPadding / 4; b++)
        {
            const FLOAT* Block = C.Jstore + b * 48;
            for (INT r = 0; r < 4; r++)
            {
                for (INT k = 0; k < 12; k++)
                    MeWrite(File, Text, snprintf(Text, sizeof(Text), "%08x; ", KeaBits(Block[k * 4 + r])));
                MeWrite(File, Text, snprintf(Text, sizeof(Text), "\n"));
            }
            MeWrite(File, Text, snprintf(Text, sizeof(Text), "\n"));
        }
        KeaDumpReals(File, "xi", C.NumRowsExcPadding, C.Xi);
        KeaDumpReals(File, "c", C.NumRowsExcPadding, C.C);
        KeaDumpReals(File, "lo", C.NumRowsExcPadding, C.Lo);
        KeaDumpReals(File, "hi", C.NumRowsExcPadding, C.Hi);
        KeaDumpReals(File, "slipfactor", C.NumRowsExcPadding, C.SlipFactor);
        KeaDumpReals(File, "xgamma", C.NumRowsExcPadding, C.XGamma);
        KeaDumpInts(File, "Jsize", C.NumConstraints, C.Jsize);
        KeaDumpInts(File, "Jofs", C.NumConstraints, C.Jofs);
        KeaDumpInts(File, "Jbody", C.NumConstraints * 2, C.Jbody);
        KeaDumpInt(File, "num_bodies", NumBodies);
        for (INT i = 0; i < NumBodies; i++)
        {
            const MdtBody* Body = Bodies[i];
            MeWrite(File, Text, snprintf(Text, sizeof(Text), "body %d\n", i));
            KeaDumpReal(File, "invmass", Body->InvMass);
            KeaDumpInt(File, "flags", Body->Flags);
            KeaDumpVector(File, "force", Body->Force);
            KeaDumpVector(File, "torque", Body->Torque);
            KeaDumpVector(File, "invI0", Body->InvInertia[0]);
            KeaDumpVector(File, "invI1", Body->InvInertia[1]);
            KeaDumpVector(File, "invI2", Body->InvInertia[2]);
            KeaDumpVector(File, "I0", Body->Inertia[0]);
            KeaDumpVector(File, "I1", Body->Inertia[1]);
            KeaDumpVector(File, "I2", Body->Inertia[2]);
            KeaDumpVector(File, "vel", Body->LinearVelocity);
            KeaDumpVector(File, "velrot", Body->AngularVelocity);
            KeaDumpVector(File, "qrot", Body->Quaternion);
            KeaDumpVector(File, "accel", Body->Acceleration);
            KeaDumpVector(File, "fastSpinAxis", Body->FastSpinAxis);
        }
        MeClose(File);
    }

    // 0x001c8c00. dumps the input when dumping is on for this frame; the file it returns is always 0.
    INT KeaDumpStart(const MdtKeaConstraints& C, const MdtKeaParameters& P, MdtBody* const* Bodies, INT NumBodies)
    {
        if (GKeaDump->DumpInput && GKeaDump->DumpFrame == GKeaDump->Frame)
            KeaDumpInput(C, P, Bodies, NumBodies);
        return 0;
    }

    // 0x001c8bf0
    void KeaDumpEnd(INT File)
    {
    }

    // ------------------------------------------------------------------------------------------ workspace

    // the per step arrays. a block is four rows; JLen is how many (constraint, body) pairs touch each block and
    // Bl2Body their bodies, Bl2CBody their slots in the force output. the 12 padded copies pad each partition to
    // three blocks.
    struct MdtKeaWorkspace
    {
        FLOAT* InvIWorld;
        FLOAT* Vhmf;
        FLOAT* JM;
        FLOAT* Rhs;
        INT*   JLen12;
        INT*   Bl2Body12;
        INT*   JLen;
        INT*   Bl2Body;
        INT*   Bl2CBody;
    };

    // 0x00190080 (through 0x001905e0). every array starts on a 64 byte boundary inside its allocation.
    void KeaMakeWorkspace(MdtKeaWorkspace* W, const MdtKeaConstraints& C, INT NumBodies)
    {
        INT Blocks12 = 0;
        INT Blocks = 0;
        for (INT p = 0; p < C.NumPartitions; p++)
        {
            if (C.NumConstraintsPartition[p] <= 0)
                continue;
            Blocks12 += KeaRoundUp(C.NumRowsExcPaddingPartition[p], 12) / 4;
            Blocks += KeaRoundUp(C.NumRowsExcPaddingPartition[p], 4) / 4;
        }
        auto Alloc = [](INT Size, const char* Name) { return KeaAlign(static_cast<BYTE*>(keaPoolAlloc(Size + 0x40, Name)) + 1, 0x40); };
        W->InvIWorld = reinterpret_cast<FLOAT*>(Alloc(KeaRoundUp(NumBodies * 0x30, 0x40), "invIworld"));
        W->Vhmf = reinterpret_cast<FLOAT*>(Alloc(KeaRoundUp(NumBodies, 2) * 0x20, "vhmf"));
        W->JM = reinterpret_cast<FLOAT*>(Alloc(Blocks * 10 / 2 * 0xc0, "jm"));
        W->Rhs = reinterpret_cast<FLOAT*>(Alloc(KeaRoundUp(Blocks * 16, 0x40), "rhs"));
        W->JLen12 = reinterpret_cast<INT*>(Alloc(KeaRoundUp(Blocks12 * 4, 0x40), "jlen_12padded"));
        W->JLen = reinterpret_cast<INT*>(Alloc(KeaRoundUp(Blocks * 4, 0x40), "jlen"));
        W->Bl2CBody = reinterpret_cast<INT*>(Alloc(KeaRoundUp(Blocks, 2) * 0x20, "bl2cbody"));
        W->Bl2Body12 = reinterpret_cast<INT*>(Alloc(KeaRoundUp(Blocks12, 2) * 0x20, "bl2body_12padded"));
        W->Bl2Body = reinterpret_cast<INT*>(Alloc(KeaRoundUp(Blocks, 2) * 0x20, "bl2body"));
    }

    // 0x001ca020. walks one partition's constraints across its blocks: each block lists the two bodies of every
    // constraint with a row in it. a block where a constraint ends exactly moves on; a constraint running past the
    // block is listed again in the next. Constraint is the running index across partitions.
    void KeaMakeBlocks(INT* Constraint, INT* JLen, INT* Bl2Body, INT* Bl2CBody, const INT* Jbody, const INT* Jsize,
        INT Groups, INT NumConstraints)
    {
        *JLen = 0;
        INT Body1 = Jbody[*Constraint * 2];
        INT Body2 = Jbody[*Constraint * 2 + 1];
        INT* Bodies = Bl2Body;
        INT* Slots = Bl2CBody;
        INT* BlockBodies = Bl2Body;
        INT* BlockSlots = Bl2CBody;
        INT Used = 0;
        for (INT g = 0; g < Groups; g++)
        {
            *JLen += 2;
            *Bodies++ = Body1;
            *Bodies++ = Body2;
            *Slots++ = *Constraint * 2;
            *Slots++ = *Constraint * 2 + 1;
            const INT Rows = Jsize[*Constraint] + Used;
            if (Rows > 4)
            {
                JLen++;
                BlockBodies += 8;
                BlockSlots += 8;
                Bodies = BlockBodies;
                Slots = BlockSlots;
                *JLen = 0;
                Used -= 4;
                continue;
            }
            if (Rows == 4)
            {
                Used = 0;
                JLen++;
                BlockBodies += 8;
                BlockSlots += 8;
                Bodies = BlockBodies;
                Slots = BlockSlots;
                *JLen = 0;
            }
            else
                Used = Rows;
            if (*Constraint < NumConstraints - 1)
            {
                (*Constraint)++;
                Body1 = Jbody[*Constraint * 2];
                Body2 = Jbody[*Constraint * 2 + 1];
            }
        }
    }

    // ------------------------------------------------------------------------------------------ the system

    // vtable 0x003df324. the steps around the partitions' solves; the xbox build has this one variant.
    class MdtKeaFunctions
    {
    public:
        // 0x001c57f0. JM = J M^-1 for every block entry, and the right hand side c/h - (gamma + xgamma) xi/h^2 -
        // J (v/h + M^-1 f). pc (engine 0x1059c490): only the upper triangle of the world's inverse inertia is read, so
        // that J M^-1 J^T stays symmetric to the last digit.
        virtual void CalcJMAndRhs(FLOAT* Rhs, FLOAT* JM, const FLOAT* J, const FLOAT* XGamma, const FLOAT* C,
            const FLOAT* Xi, const FLOAT* InvIWorld, const INT* Bl2Body, const INT* JLen, const FLOAT* Vhmf,
            INT NumBodies, INT NumRows, INT NumRowsIncPadding, FLOAT StepSize, FLOAT Gamma)
        {
            const FLOAT InvStep = KeaInverse(StepSize);
            for (INT b = 0; b < NumRows / 4; b++)
            {
                FLOAT* R = Rhs + b * 4;
                for (INT r = 0; r < 4; r++)
                    R[r] = 0.f;
                for (INT e = 0; e < JLen[b]; e++, J += 24, JM += 24)
                {
                    const INT Body = Bl2Body[b * 8 + e];
                    if (Body == -1)
                        continue;
                    const FLOAT* W = InvIWorld + Body * 12;
                    for (INT i = 0; i < 12; i++)
                        JM[i] = W[3] * J[i];
                    static const INT Upper[3][3] = { { 0, 1, 2 }, { 1, 5, 6 }, { 2, 6, 10 } };
                    for (INT i = 0; i < 3; i++)
                        for (INT r = 0; r < 4; r++)
                            JM[12 + i * 4 + r] = W[Upper[i][0]] * J[12 + r] + W[Upper[i][1]] * J[16 + r]
                                + W[Upper[i][2]] * J[20 + r];
                    const FLOAT* V = Vhmf + Body * 8;
                    for (INT r = 0; r < 4; r++)
                        R[r] = R[r] + V[0] * J[r] + V[1] * J[4 + r] + V[2] * J[8 + r] + V[4] * J[12 + r]
                            + V[5] * J[16 + r] + V[6] * J[20 + r];
                }
                for (INT r = 0; r < 4; r++)
                {
                    const INT k = b * 4 + r;
                    R[r] = (C[k] - (Gamma + XGamma[k]) * Xi[k] * InvStep) * InvStep - R[r];
                }
            }
        }

        // 0x001c53c0. each body's world inverse inertia (the largest diagonal entry's inverse for a spherical body)
        // with its inverse mass in the first row's spare entry, its gyroscopic torque when asked for, and
        // Vhmf = v/h + M^-1 f. pc: 0x1059c0e0.
        virtual void CalcIWorldAndVhmf(FLOAT* InvIWorld, FLOAT* Vhmf, MdtBody* const* Bodies, const FLOAT* Transforms,
            INT NumBodies, FLOAT StepSize)
        {
            for (INT b = 0; b < NumBodies; b++)
            {
                MdtBody* Body = Bodies[b];
                const FLOAT* T = Transforms + b * 16;
                FLOAT* W = InvIWorld + b * 12;
                if (!(Body->Flags & 4))
                {
                    FLOAT Max = Body->Inertia[0][0];
                    if (Max < Body->Inertia[1][1])
                        Max = Body->Inertia[1][1];
                    if (Max < Body->Inertia[2][2])
                        Max = Body->Inertia[2][2];
                    const FLOAT Inv = 1.f / Max;
                    W[9] = W[8] = W[6] = W[4] = W[2] = W[1] = 0.f;
                    W[10] = W[5] = W[0] = Inv;
                }
                else
                {
                    // R^T InvI R with R's rows the transform's axes
                    FLOAT M[3][3];
                    for (INT k = 0; k < 3; k++)
                        for (INT c = 0; c < 3; c++)
                            M[k][c] = static_cast<FLOAT>(DOUBLE(Body->InvInertia[0][c]) * T[k]
                                + DOUBLE(Body->InvInertia[2][c]) * T[8 + k] + DOUBLE(Body->InvInertia[1][c]) * T[4 + k]);
                    for (INT k = 0; k < 3; k++)
                        for (INT c = 0; c < 3; c++)
                            W[k * 4 + c] = static_cast<FLOAT>(DOUBLE(T[c]) * M[k][0] + DOUBLE(T[8 + c]) * M[k][2]
                                + DOUBLE(T[4 + c]) * M[k][1]);
                }
                W[3] = Body->InvMass;
                W[11] = 0.f;
                W[7] = 0.f;
                if (Body->Flags & 8)
                {
                    const FLOAT* w = Body->AngularVelocity;
                    DOUBLE L[3];
                    for (INT k = 0; k < 3; k++)
                        L[k] = DOUBLE(T[k * 4]) * w[0] + DOUBLE(T[k * 4 + 2]) * w[2] + DOUBLE(T[k * 4 + 1]) * w[1];
                    FLOAT H[3];
                    for (INT k = 0; k < 3; k++)
                        H[k] = static_cast<FLOAT>(L[2] * Body->Inertia[2][k] + L[0] * Body->Inertia[0][k]
                            + L[1] * Body->Inertia[1][k]);
                    FLOAT A[3];
                    for (INT k = 0; k < 3; k++)
                        A[k] = static_cast<FLOAT>(DOUBLE(H[2]) * T[8 + k] + DOUBLE(H[0]) * T[k] + DOUBLE(H[1]) * T[4 + k]);
                    Body->Torque[0] = static_cast<FLOAT>((DOUBLE(A[1]) * w[2] - DOUBLE(A[2]) * w[1]) + Body->Torque[0]);
                    Body->Torque[1] = static_cast<FLOAT>((DOUBLE(A[2]) * w[0] - DOUBLE(A[0]) * w[2]) + Body->Torque[1]);
                    const FLOAT Z = static_cast<FLOAT>(DOUBLE(A[0]) * w[1] - DOUBLE(A[1]) * w[0]);
                    Body->Torque[2] = Z + Body->Torque[2];
                }
            }
            const FLOAT InvStep = 1.f / StepSize;
            for (INT b = 0; b < NumBodies; b++)
            {
                const MdtBody* Body = Bodies[b];
                const FLOAT* W = InvIWorld + b * 12;
                FLOAT* V = Vhmf + b * 8;
                for (INT i = 0; i < 3; i++)
                    V[i] = static_cast<FLOAT>(DOUBLE(InvStep) * Body->LinearVelocity[i] + DOUBLE(Body->Force[i]) * W[3]);
                V[3] = 0.f;
                for (INT i = 0; i < 3; i++)
                    V[4 + i] = InvStep * Body->AngularVelocity[i];
                for (INT k = 0; k < 3; k++)
                    for (INT i = 0; i < 3; i++)
                        V[4 + i] = static_cast<FLOAT>(DOUBLE(W[k * 4 + i]) * Body->Torque[k] + V[4 + i]);
                V[7] = 0.f;
            }
        }

        // 0x001c51c0. J^T lambda: each (constraint, body) pair's force and torque, added to the body as well.
        // pc: 0x1059bf20.
        virtual void CalcConstraintForces(MdtBody* const* Bodies, FLOAT* Forces, const FLOAT* J, const INT* Jbody,
            const FLOAT* Lambda, const INT* Bl2Body, const INT* Bl2CBody, const INT* JLen, INT NumRows,
            INT NumRowsIncPadding, INT NumConstraints, INT NumBodies)
        {
            for (INT b = 0; b < NumRows / 4; b++)
            {
                const FLOAT* L = Lambda + b * 4;
                for (INT e = 0; e < JLen[b]; e++, J += 24)
                {
                    const INT Index = Bl2Body[b * 8 + e];
                    if (Index == -1)
                        continue;
                    FLOAT* F = Forces + Bl2CBody[b * 8 + e] * 8;
                    MdtBody* Body = Bodies[Index];
                    for (INT k = 0; k < 6; k++)
                    {
                        const FLOAT* Row = J + k * 4;
                        const FLOAT S = (Row[1] * L[1] + Row[3] * L[3]) + (Row[0] * L[0] + Row[2] * L[2]);
                        if (k < 3)
                        {
                            F[k] = S + F[k];
                            Body->Force[k] = S + Body->Force[k];
                        }
                        else
                        {
                            F[k + 1] = S + F[k + 1];
                            Body->Torque[k - 3] = S + Body->Torque[k - 3];
                        }
                    }
                }
            }
        }

        // 0x001c5100 (pc 0x1059bea0)
        virtual void CalcAccelerations(MdtBody* const* Bodies, const FLOAT* InvIWorld, INT NumBodies)
        {
            for (INT b = 0; b < NumBodies; b++)
            {
                MdtBody* Body = Bodies[b];
                const FLOAT* W = InvIWorld + b * 12;
                for (INT i = 0; i < 3; i++)
                    Body->Acceleration[i] = Body->Force[i] * Body->InvMass;
                for (INT i = 0; i < 3; i++)
                    Body->AngularAcceleration[i] = static_cast<FLOAT>(DOUBLE(W[i * 4 + 2]) * Body->Torque[2]
                        + DOUBLE(W[i * 4]) * Body->Torque[0] + DOUBLE(W[i * 4 + 1]) * Body->Torque[1]);
            }
        }

        // 0x001f01a0, an empty function the xbox shares
        virtual void Begin()
        {
        }

        // 0x001905e0
        virtual void MakeWorkspace(MdtKeaWorkspace* W, MdtKeaConstraints Constraints, INT NumBodies)
        {
            KeaMakeWorkspace(W, Constraints, NumBodies);
        }

        // 0x001ca130. each partition's block lists, and a copy of them in the 12 padded layout.
        void MakeBlockMaps(INT* JLen12, INT* JLen, INT* Bl2Body12, INT* Bl2Body, INT* Bl2CBody, const INT* Jbody,
            const INT* Jsize, const INT* NumRowsIncPaddingPartition, const INT* NumRowsExcPaddingPartition,
            const INT* NumConstraintsPartition, INT NumConstraints, INT NumPartitions)
        {
            INT Constraint = 0;
            for (INT p = 0; p < NumPartitions; p++)
            {
                if (NumConstraintsPartition[p] <= 0)
                    continue;
                const INT Rows = NumRowsExcPaddingPartition[p];
                const INT Blocks = KeaRoundUp(Rows, 4) / 4;
                const INT Blocks12 = KeaRoundUp(Rows, 12) / 4;
                for (INT b = 0; b < Blocks12; b++)
                {
                    JLen12[b] = 0;
                    for (INT k = 0; k < 8; k++)
                        Bl2Body12[b * 8 + k] = -3;
                }
                for (INT b = 0; b < Blocks; b++)
                {
                    JLen[b] = 0;
                    for (INT k = 0; k < 8; k++)
                    {
                        Bl2Body[b * 8 + k] = -3;
                        Bl2CBody[b * 8 + k] = -1;
                    }
                }
                KeaMakeBlocks(&Constraint, JLen, Bl2Body, Bl2CBody, Jbody, Jsize, NumRowsIncPaddingPartition[p] / 4,
                    NumConstraints);
                for (INT b = 0; b < Blocks; b++)
                {
                    JLen12[b] = JLen[b];
                    for (INT k = 0; k < 8; k++)
                        Bl2Body12[b * 8 + k] = Bl2Body[b * 8 + k];
                }
                JLen12 += Blocks12;
                JLen += Blocks;
                Bl2CBody += Blocks * 8;
                Bl2Body12 += Blocks12 * 8;
                Bl2Body += Blocks * 8;
            }
        }
    };

    // ------------------------------------------------------------------------------------------ the matrix

    // vtable 0x003df33c. a symmetric matrix of 4x4 blocks, kept as its lower triangle, and its Cholesky factor.
    // block (i, j) with j <= i holds rows 4j.. down its first index and rows 4i.. along its second, so the factor
    // U (A = U^T U) has U's block row j, block column i there. NAZ points at A's blocks and NCZ at the factor's,
    // both nb x nb; NC is each block row's first nonzero block and NR the furthest block row below each column so
    // far.
    class MdtKeaMatrix
    {
    public:
        INT     NumRows;
        INT     PaddedRows;
        FLOAT*  A;
        FLOAT*  Achol;
        INT     NumBlocks;
        // 1 / each diagonal entry of the factor
        FLOAT*  rsD;
        FLOAT** NAZ;
        FLOAT** NCZ;
        // where the next block of each goes
        FLOAT*  ANext;
        FLOAT*  ACholNext;
        INT*    NR;
        INT*    NC;

        // 0x001c6540
        virtual void Init(INT Rows)
        {
            NumRows = Rows;
            NumBlocks = (Rows + 3) >> 2;
            PaddedRows = NumBlocks * 4;
            rsD = reinterpret_cast<FLOAT*>(KeaAlign(keaPoolAlloc(NumBlocks * 16 + 16, "rsD"), 16));
            A = reinterpret_cast<FLOAT*>(KeaAlign(keaPoolAlloc(PaddedRows * PaddedRows * 4 + 16, "A"), 16));
            Achol = reinterpret_cast<FLOAT*>(KeaAlign(keaPoolAlloc(PaddedRows * PaddedRows * 4 + 16, "Achol"), 16));
            ACholNext = Achol;
            ANext = A;
            // port: the pointer tables use the pointer size
            const INT Tables = (NumBlocks * NumBlocks + 15) & ~15;
            NAZ = static_cast<FLOAT**>(keaPoolAlloc(Tables * static_cast<INT>(sizeof(FLOAT*)), "NAZ"));
            NCZ = static_cast<FLOAT**>(keaPoolAlloc(Tables * static_cast<INT>(sizeof(FLOAT*)), "NCZ"));
            NR = static_cast<INT*>(keaPoolAlloc(((NumBlocks + 15) & ~15) * 4, "NR"));
            NC = static_cast<INT*>(keaPoolAlloc(((NumBlocks + 15) & ~15) * 4, "NC"));
        }

        // 0x001c73c0. A = J M^-1 J^T over the block rows that share a body, plus eps + slip / h down the diagonal;
        // padding rows get 1. JLen and Bl2Body are the 12 padded block lists. pc (engine 0x1059d270): the sums run on
        // from one shared body to the next.
        virtual void BuildFromJacobian(const FLOAT* JM, const FLOAT* J, const INT* JLen, const INT* Bl2Body,
            const FLOAT* Slip, FLOAT Epsilon, FLOAT InvStep)
        {
            FLOAT* ABlock = ANext;
            FLOAT* CBlock = ACholNext;
            INT Index = 0;
            const FLOAT* JRow = J;
            for (INT i = 0; i < NumBlocks; i++)
            {
                INT First = 0x0fffffff;
                const FLOAT* JMCol = JM;
                for (INT j = 0; j <= i; j++, Index++)
                {
                    UBOOL Found = 0;
                    FLOAT T[16] = {};
                    for (INT e = 0; e < JLen[j]; e++)
                    {
                        const INT Body = Bl2Body[j * 8 + e];
                        if (Body == -1)
                            continue;
                        for (INT m = 0; m < JLen[i]; m++)
                        {
                            if (Body != Bl2Body[i * 8 + m])
                                continue;
                            const FLOAT* P = JMCol + e * 24;
                            const FLOAT* Q = JRow + m * 24;
                            for (INT k = 0; k < 6; k++)
                                for (INT r = 0; r < 4; r++)
                                    for (INT c = 0; c < 4; c++)
                                        T[r * 4 + c] = P[k * 4 + r] * Q[k * 4 + c] + T[r * 4 + c];
                            Found = 1;
                        }
                    }
                    if (!Found)
                    {
                        NAZ[Index] = nullptr;
                        NCZ[Index] = nullptr;
                    }
                    else
                    {
                        NAZ[Index] = ABlock;
                        NCZ[Index] = CBlock;
                        memcpy(CBlock, T, sizeof(T));
                        memcpy(ABlock, T, sizeof(T));
                        CBlock += 16;
                        ABlock += 16;
                        if (j < First)
                            First = j;
                    }
                    JMCol += JLen[j] * 24;
                }
                NC[i] = First;
                JRow += JLen[i] * 24;
                Index += NumBlocks - 1 - i;
            }
            ANext = ABlock;
            ACholNext = CBlock;
            FLOAT* D = ABlock;
            FLOAT* DC = CBlock;
            for (INT i = 0; i < NumBlocks; i++, Slip += 4)
            {
                D = NAZ[i * (NumBlocks + 1)];
                DC = NCZ[i * (NumBlocks + 1)];
                for (INT k = 0; k < 4; k++)
                {
                    D[k * 5] = static_cast<FLOAT>(DOUBLE(InvStep) * Slip[k] + D[k * 5] + Epsilon);
                    DC[k * 5] = static_cast<FLOAT>(DOUBLE(InvStep) * Slip[k] + DC[k * 5] + Epsilon);
                }
            }
            for (INT k = ((NumRows - 1) & 3) + 1; k < 4; k++)
            {
                D[k * 5] = 1.f;
                DC[k * 5] = 1.f;
            }
            INT Last = 0;
            for (INT j = 0; j < NumBlocks; j++)
            {
                for (INT i = j; i < NumBlocks; i++)
                    if (NAZ[i * NumBlocks + j] && Last < i)
                        Last = i;
                NR[j] = Last;
            }
        }

        // 0x001c62f0. the dense matrix Ainv[clamped][clamped] and its right hand side clampedvalues - initialsolve
        // at the clamped rows, padded like BuildFromJacobian.
        virtual void BuildSchur(FLOAT* Rhs, const FLOAT* Ainv, const FLOAT* ClampedValues, const FLOAT* InitialSolve,
            const INT* Free, const INT* Clamped, INT NumFree, INT NumClamped, INT Stride)
        {
            MakeDense();
            for (INT k = 0; k < NumClamped; k++)
            {
                const FLOAT* Row = Ainv + Clamped[k] * Stride;
                for (INT m = 0; m < NumClamped; m++)
                    DenseEntry(k, m) = Row[Clamped[m]];
                Rhs[k] = ClampedValues[Clamped[k]] - InitialSolve[Clamped[k]];
                for (INT m = NumClamped; m < PaddedRows; m++)
                    DenseEntry(k, m) = 0.f;
            }
            PadDense(NumClamped);
            for (INT k = NumClamped; k < PaddedRows; k++)
                Rhs[k] = 0.f;
        }

        // 0x001c7a60. the block Cholesky factorisation, in place in the NCZ blocks. a block below the diagonal that
        // was zero gets one from the end of Achol. pc: 0x1059d800, with 0x1059db60 and 0x1059d8c0. port: the message
        // for a pivot below 0 is the plain build's (0x1059ed30); the SSE one says nothing. the pivot gives a nan in both.
        virtual void Factorise()
        {
            FLOAT T[16];
            for (INT i = 0; i < NumBlocks; i++)
            {
                const INT Row = i * NumBlocks;
                memset(T, 0, sizeof(T));
                const INT Count = i - NC[i] > 0 ? i - NC[i] : 0;
                for (INT k = NC[i]; k < i; k++)
                {
                    const FLOAT* L = NCZ[Row + k];
                    if (!L)
                        continue;
#if defined(__ARM_NEON__)
                    // the whole rows: the entries left of the diagonal are never read
                    for (INT s = 0; s < 4; s++)
                    {
                        const float32x4_t Ls = vld1q_f32(L + s * 4);
                        for (INT r = 0; r < 4; r++)
                            vst1q_f32(T + r * 4, vmlaq_n_f32(vld1q_f32(T + r * 4), Ls, L[s * 4 + r]));
                    }
#else
                    for (INT s = 0; s < 4; s++)
                        for (INT r = 0; r < 4; r++)
                            for (INT c = r; c < 4; c++)
                                T[r * 4 + c] = L[s * 4 + c] * L[s * 4 + r] + T[r * 4 + c];
#endif
                }
                FLOAT* D = NCZ[Row + i];
                FLOAT* R = rsD + i * 4;
                for (INT r = 0; r < 4; r++)
                {
                    const FLOAT Pivot = D[r * 5] - T[r * 5];
                    if (Pivot < 0.f)
                        printf("BADCHOL! %d\n", Count);
                    R[r] = KeaInvSqrt(Pivot);
                    D[r * 5] = Pivot * R[r];
                    for (INT c = r + 1; c < 4; c++)
                        D[r * 4 + c] = (D[r * 4 + c] - T[r * 4 + c]) * R[r];
                    for (INT s = r + 1; s < 4; s++)
                        for (INT c = s; c < 4; c++)
                            T[s * 4 + c] = D[r * 4 + c] * D[r * 4 + s] + T[s * 4 + c];
                }
                for (INT j = i + 1; j <= NR[i]; j++)
                {
                    if (NC[j] > i)
                        continue;
                    memset(T, 0, sizeof(T));
                    for (INT k = NC[j]; k < i; k++)
                    {
                        const FLOAT* P = NCZ[Row + k];
                        const FLOAT* Q = NCZ[j * NumBlocks + k];
                        if (!P || !Q)
                            continue;
#if defined(__ARM_NEON__)
                        for (INT s = 0; s < 4; s++)
                        {
                            const float32x4_t Qs = vld1q_f32(Q + s * 4);
                            for (INT r = 0; r < 4; r++)
                                vst1q_f32(T + r * 4, vmlaq_n_f32(vld1q_f32(T + r * 4), Qs, P[s * 4 + r]));
                        }
#else
                        for (INT s = 0; s < 4; s++)
                            for (INT r = 0; r < 4; r++)
                                for (INT c = 0; c < 4; c++)
                                    T[r * 4 + c] = P[s * 4 + r] * Q[s * 4 + c] + T[r * 4 + c];
#endif
                    }
                    const FLOAT* U = NCZ[Row + i];
                    FLOAT* X = NCZ[j * NumBlocks + i];
                    const UBOOL Fill = !X;
                    if (Fill)
                    {
                        X = ACholNext;
                        ACholNext += 16;
                    }
                    for (INT r = 0; r < 4; r++)
                    {
                        for (INT c = 0; c < 4; c++)
                            X[r * 4 + c] = ((Fill ? 0.f : X[r * 4 + c]) - T[r * 4 + c]) * R[r];
                        for (INT s = r + 1; s < 4; s++)
                            for (INT c = 0; c < 4; c++)
                                T[s * 4 + c] = X[r * 4 + c] * U[r * 4 + s] + T[s * 4 + c];
                    }
                    if (Fill)
                        NCZ[j * NumBlocks + i] = X;
                }
            }
        }

        // 0x001c68d0 (pc 0x1059dd80). Out = A^-1 In through the factor; In may be Out.
        virtual void Solve(FLOAT* Out, const FLOAT* In)
        {
            if (Out != In)
                for (INT i = 0; i < PaddedRows; i++)
                    Out[i] = In[i];
            for (INT i = 0; i < NumBlocks; i++)
            {
                FLOAT Acc[4] = { 0.f, 0.f, 0.f, 0.f };
                for (INT j = 0; j < i; j++)
                    if (const FLOAT* P = NCZ[i * NumBlocks + j])
                        KeaAccRows(Acc, P, Out + j * 4);
                const FLOAT* U = NCZ[i * NumBlocks + i];
                FLOAT* Y = Out + i * 4;
                for (INT r = 0; r < 4; r++)
                {
                    Y[r] = (Y[r] - Acc[r]) * rsD[i * 4 + r];
                    for (INT c = r + 1; c < 4; c++)
                        Acc[c] = U[r * 4 + c] * Y[r] + Acc[c];
                }
            }
            for (INT i = NumBlocks - 1; i >= 0; i--)
            {
                FLOAT Lanes[16] = {};
                for (INT j = NumBlocks - 1; j > i; j--)
                    if (const FLOAT* P = NCZ[j * NumBlocks + i])
                        KeaAccLanes(Lanes, P, Out + j * 4);
                FLOAT Acc[4];
                for (INT r = 0; r < 4; r++)
                    Acc[r] = KeaLaneSum(Lanes + r * 4);
                const FLOAT* U = NCZ[i * NumBlocks + i];
                FLOAT* X = Out + i * 4;
                for (INT r = 3; r >= 0; r--)
                {
                    for (INT c = 3; c > r; c--)
                        Acc[r] = X[c] * U[r * 4 + c] + Acc[r];
                    X[r] = (X[r] - Acc[r]) * rsD[i * 4 + r];
                }
            }
            for (INT i = NumRows; i != PaddedRows; i++)
                Out[i] = 0.f;
        }

        // 0x001c6640 (pc 0x1059d600). Out = A X, then zeros to the next multiple of 12 rows.
        virtual void Multiply(FLOAT* Out, const FLOAT* X)
        {
            for (INT i = 0; i < NumBlocks; i++)
            {
                FLOAT Acc[4] = { 0.f, 0.f, 0.f, 0.f };
                for (INT j = 0; j < i; j++)
                    if (const FLOAT* P = NAZ[i * NumBlocks + j])
                        KeaAccRows(Acc, P, X + j * 4);
                FLOAT Lanes[16] = {};
                for (INT j = i; j < NumBlocks; j++)
                    if (const FLOAT* P = NAZ[j * NumBlocks + i])
                        KeaAccLanes(Lanes, P, X + j * 4);
                for (INT r = 0; r < 4; r++)
                    Out[i * 4 + r] = Acc[r] + KeaLaneSum(Lanes + r * 4);
            }
            for (INT i = NumRows; i != KeaRoundUp(NumRows, 12); i++)
                Out[i] = 0.f;
        }

        // 0x001c6df0. fills in row c of Ainv with A^-1 e_c for each clamped row c not yet cached. the forward pass
        // skips the blocks above c, where the row is still zero. pc: 0x1059e100.
        virtual void SolveRows(FLOAT* Ainv, INT* Cached, const INT* Clamped, INT NumClamped, INT Stride)
        {
            // port: the xbox keeps the list on the stack
            std::vector<INT> New;
            for (INT k = 0; k < NumClamped; k++)
            {
                const INT c = Clamped[k];
                if (Cached[c])
                    continue;
                FLOAT* Row = Ainv + c * Stride;
                for (INT i = 0; i < Stride; i++)
                    Row[i] = 0.f;
                Ainv[(Stride + 1) * c] = 1.f;
                Cached[c] = 1;
                New.push_back(c);
            }
            const INT Count = static_cast<INT>(New.size());
            for (INT i = 0; i < NumBlocks; i++)
            {
                for (INT j = 0; j < i; j++)
                {
                    const FLOAT* P = NCZ[i * NumBlocks + j];
                    if (!P)
                        continue;
                    for (INT l = 0; l < Count; l++)
                    {
                        if ((New[l] >> 2) > j)
                            continue;
                        FLOAT* Y = Ainv + New[l] * Stride + i * 4;
                        const FLOAT* Z = Ainv + New[l] * Stride + j * 4;
                        for (INT r = 0; r < 4; r++)
                            for (INT c = 0; c < 4; c++)
                                Y[c] = Y[c] - P[r * 4 + c] * Z[r];
                    }
                }
                const FLOAT* U = NCZ[i * NumBlocks + i];
                for (INT l = 0; l < Count; l++)
                {
                    if ((New[l] >> 2) > i)
                        continue;
                    FLOAT* Y = Ainv + New[l] * Stride + i * 4;
                    FLOAT Acc[4] = { 0.f, 0.f, 0.f, 0.f };
                    for (INT r = 0; r < 4; r++)
                    {
                        Y[r] = rsD[i * 4 + r] * (Y[r] - Acc[r]);
                        for (INT c = r + 1; c < 4; c++)
                            Acc[c] = U[r * 4 + c] * Y[r] + Acc[c];
                    }
                }
            }
            for (INT i = NumBlocks - 1; i >= 0; i--)
            {
                for (INT j = NumBlocks - 1; j > i; j--)
                {
                    const FLOAT* P = NCZ[j * NumBlocks + i];
                    if (!P)
                        continue;
                    for (INT l = 0; l < Count; l++)
                    {
                        const FLOAT* Z = Ainv + New[l] * Stride + j * 4;
                        FLOAT* X = Ainv + New[l] * Stride + i * 4;
                        for (INT r = 0; r < 4; r++)
                            X[r] = X[r] - ((P[r * 4 + 1] * Z[1] + P[r * 4 + 3] * Z[3]) + (P[r * 4] * Z[0] + P[r * 4 + 2] * Z[2]));
                    }
                }
                const FLOAT* U = NCZ[i * NumBlocks + i];
                for (INT l = 0; l < Count; l++)
                {
                    FLOAT* X = Ainv + New[l] * Stride + i * 4;
                    for (INT r = 3; r >= 0; r--)
                    {
                        FLOAT Acc = 0.f;
                        for (INT c = 3; c > r; c--)
                            Acc = X[c] * U[r * 4 + c] + Acc;
                        X[r] = rsD[i * 4 + r] * (X[r] - Acc);
                    }
                }
            }
        }

        // 0x001f01a0 twice
        virtual void Unknown1C()
        {
        }
        virtual void Unknown20()
        {
        }

        // 0x001c5d80. the dense matrix Source's A[free][free] and its right hand side rhs[free] less the clamped
        // rows' share, padded like BuildFromJacobian.
        void BuildSubmatrix(FLOAT* Rhs, const MdtKeaMatrix* Source, const FLOAT* SourceRhs, const FLOAT* ClampedValues,
            const INT* Free, const INT* Clamped, INT NumFree, INT NumClamped, INT SourceBlocks)
        {
            MakeDense();
            for (INT k = 0; k < NumFree; k++)
            {
                for (INT m = 0; m < NumFree; m++)
                    DenseEntry(k, m) = Source->Entry(Free[k], Free[m], SourceBlocks);
                for (INT m = NumFree; m < PaddedRows; m++)
                    DenseEntry(k, m) = 0.f;
            }
            PadDense(NumFree);
            for (INT k = 0; k < NumFree; k++)
                Rhs[k] = SourceRhs[Free[k]];
            for (INT k = NumFree; k < PaddedRows; k++)
                Rhs[k] = 0.f;
            for (INT l = 0; l < NumClamped; l++)
            {
                const INT c = Clamped[l];
                if (ClampedValues[c] == 0.f)
                    continue;
                for (INT k = 0; k < NumFree; k++)
                {
                    const FLOAT* P = Source->Block(c, Free[k], SourceBlocks);
                    if (P)
                        Rhs[k] = static_cast<FLOAT>(Rhs[k] - DOUBLE(P[Source->BlockIndex(c, Free[k])]) * ClampedValues[c]);
                }
            }
        }

    private:
        // every block points into Achol in order, nothing is skipped
        void MakeDense()
        {
            for (INT i = 0; i < NumBlocks; i++)
            {
                for (INT j = 0; j < NumBlocks; j++)
                    NCZ[i * NumBlocks + j] = Achol + (i * NumBlocks + j) * 16;
                NC[i] = 0;
                NR[i] = NumBlocks - 1;
            }
        }

        // entry (k, m) of a dense matrix: block row k / 4 holds k's row of every block
        FLOAT& DenseEntry(INT k, INT m)
        {
            return Achol[(k >> 2) * NumBlocks * 16 + (m >> 2) * 16 + (m & 3) * 4 + (k & 3)];
        }

        // zero rows after Count and 1 down their diagonal
        void PadDense(INT Count)
        {
            if (!Count)
                return;
            for (INT k = Count; k < KeaRoundUp(Count, 4); k++)
                for (INT m = 0; m < PaddedRows; m++)
                    DenseEntry(k, m) = 0.f;
            for (INT k = ((Count - 1) & 3) + 1; k < 4; k++)
                DenseEntry((NumBlocks - 1) * 4 + k, (NumBlocks - 1) * 4 + k) = 1.f;
        }

        // the A block that holds entries a and b, and where in it
        const FLOAT* Block(INT a, INT b, INT Blocks) const
        {
            return a < b ? NAZ[(b >> 2) * Blocks + (a >> 2)] : NAZ[(a >> 2) * Blocks + (b >> 2)];
        }
        static INT BlockIndex(INT a, INT b)
        {
            return a < b ? (b & 3) + (a & 3) * 4 : (a & 3) + (b & 3) * 4;
        }
        FLOAT Entry(INT a, INT b, INT Blocks) const
        {
            const FLOAT* P = Block(a, b, Blocks);
            return P ? P[BlockIndex(a, b)] : 0.f;
        }
    };

    // ------------------------------------------------------------------------------------------ the lcp

    // 0x001c8c60. a mask of the past iterations whose free/clamped states and clamped sides all match the current
    // ones, 0 when there are none.
    DWORD KeaCycleMask(const INT* Clamped, const INT* Upper, const INT* UpperHistory, const INT* ClampedHistory,
        INT Iteration, INT Count)
    {
        DWORD Mask = static_cast<DWORD>(0x7fffffff >> ((0x1e - Iteration) & 0x1f));
        for (INT i = 0; i < Count; i++)
        {
            DWORD Same;
            if (!Clamped[i])
                Same = ~static_cast<DWORD>(ClampedHistory[i]);
            else
            {
                Mask &= ClampedHistory[i];
                if (!Mask)
                    return 0;
                Same = ~(static_cast<DWORD>(UpperHistory[i]) ^ static_cast<DWORD>(Upper[i]));
            }
            Mask &= Same;
            if (!Mask)
                return 0;
        }
        return Mask;
    }

    // the mixed lcp A x = rhs + w with lo <= x <= hi, solved by switching rows between free (w = 0) and clamped at
    // a limit (x at the limit) until nothing moves, a state repeats, or the iterations run out. the last rows of A^-1
    // it worked out stay cached, and a solve with few clamped rows goes through them.
    class MdtKeaLCP
    {
    public:
        INT           Stride;
        INT           NumRows;
        INT           NumBlocks;
        INT           PaddedRows;
        INT           Unknown10;
        INT           Stride2;
        INT           Unknown18;
        FLOAT         Tolerance;
        INT*          Cached;
        MdtKeaMatrix* Matrix;
        INT           Unknown28;
        FLOAT*        x;
        FLOAT*        w;
        const FLOAT*  Upper;
        const FLOAT*  Lower;
        FLOAT*        InitialSolve;
        FLOAT*        ClampedValues;
        FLOAT*        Ainv;
        FLOAT*        Qrhs;

        // 0x001c8f60
        void Init(INT Rows)
        {
            NumBlocks = (Rows + 3) >> 2;
            PaddedRows = NumBlocks * 4;
            NumRows = Rows;
            Stride = Stride2 = KeaRoundUp(KeaRoundUp(Rows, 12), 16);
            auto Alloc = [](INT Size, const char* Name) { return reinterpret_cast<FLOAT*>(KeaAlign(keaPoolAlloc(KeaRoundUp(Size, 0x40) + 0x40, Name), 0x40)); };
            Cached = reinterpret_cast<INT*>(Alloc(Stride * 4, "cached"));
            x = Alloc(Stride * 4, "x");
            w = Alloc(Stride * 4, "w");
            Upper = Alloc(Stride * 4, "upper");
            Lower = Alloc(Stride * 4, "lower");
            InitialSolve = Alloc(Stride * 4, "initialsolve");
            ClampedValues = Alloc(Stride * 4, "clampedvalues");
            Ainv = Alloc(Stride * Stride * 4, "Ainv");
            Qrhs = Alloc(Stride * 4, "Qrhs");
        }

        // 0x001c8d00. the solution is left in x; returns the iterations used.
        INT Solve(MdtKeaMatrix* M, const FLOAT* Rhs, const FLOAT* Lo, const FLOAT* Hi, INT MaxIterations, INT Value18,
            FLOAT Tol)
        {
            // port: the xbox keeps these on the stack. which rows are clamped, at which side, both as last
            // iterations' bits, and the clamped and free lists.
            std::vector<INT> IsClamped(NumRows), AtUpper(NumRows), ClampedHistory(NumRows), UpperHistory(NumRows);
            std::vector<INT> ClampedList(NumRows), FreeList(NumRows);
            Tolerance = Tol;
            Unknown18 = Value18;
            Matrix = M;
            M->Solve(x, Rhs);
            SetUpper(Hi);
            SetLower(Lo);
            // the xbox returns its last argument here; nothing reads the result
            if (FirstViolation() == NumRows)
                return 0;
            SaveInitialSolve();
            InitialStates(IsClamped.data(), AtUpper.data());
            memset(Cached, 0, NumRows * sizeof(INT));
            memset(ClampedValues, 0, Stride2 * sizeof(FLOAT));
            DWORD Done = 0;
            INT Changed = 1;
            INT Iteration = 0;
            if (!MaxIterations)
                return 0;
            while (!Done && Changed)
            {
                keaPoolPushFrame();
                for (INT i = 0; i < NumRows; i++)
                {
                    ClampedHistory[i] = (IsClamped[i] & 1) + ClampedHistory[i] * 2;
                    UpperHistory[i] = (AtUpper[i] & 1) + UpperHistory[i] * 2;
                }
                INT NumClamped = 0;
                INT NumFree = 0;
                SplitStates(ClampedList.data(), FreeList.data(), &NumClamped, &NumFree, IsClamped.data(), AtUpper.data());
                SolveSubsystem(Rhs, FreeList.data(), NumFree, ClampedList.data(), NumClamped);
                Changed = UpdateStates(IsClamped.data(), AtUpper.data(), ClampedList.data(), FreeList.data(), NumClamped, NumFree);
                if (Changed)
                {
                    Done = KeaCycleMask(IsClamped.data(), AtUpper.data(), UpperHistory.data(), ClampedHistory.data(), Iteration, NumRows);
                    if (Done)
                        Done = BreakCycle(Done, IsClamped.data(), AtUpper.data(), ClampedHistory.data(), UpperHistory.data());
                }
                keaPoolPopFrame();
                if (++Iteration == MaxIterations)
                    return Iteration;
            }
            return Iteration;
        }

    private:
        // 0x001c94b0
        void SetUpper(const FLOAT* Hi)
        {
            Upper = Hi;
        }

        // 0x001c94c0
        void SetLower(const FLOAT* Lo)
        {
            Lower = Lo;
        }

        // 0x001c94d0. the first row outside its limits, or the row count.
        INT FirstViolation()
        {
            INT i = 0;
            for (; i < NumRows; i++)
                if (Upper[i] < x[i] || x[i] < Lower[i])
                    return i;
            return i;
        }

        // 0x001c9510
        void SaveInitialSolve()
        {
            for (INT i = 0; i < KeaRoundUp(NumRows, 4); i++)
                InitialSolve[i] = x[i];
        }

        // 0x001c9550. clamps every row the unconstrained solve put outside its limits. pc (engine 0x105a17e0): a row
        // that is not a number stays free.
        void InitialStates(INT* IsClamped, INT* AtUpper)
        {
            for (INT i = 0; i < NumRows; i++)
            {
                IsClamped[i] = x[i] < Lower[i] || x[i] > Upper[i] ? -1 : 0;
                AtUpper[i] = !(x[i] < Lower[i]) && x[i] > Upper[i] ? -1 : 0;
            }
        }

        // 0x001c95d0. the clamped and free row lists, and the clamped rows' limit values.
        void SplitStates(INT* ClampedList, INT* FreeList, INT* NumClamped, INT* NumFree, const INT* IsClamped,
            const INT* AtUpper)
        {
            for (INT i = 0; i < NumRows; i++)
            {
                if (!IsClamped[i])
                    FreeList[(*NumFree)++] = i;
                else
                {
                    ClampedList[(*NumClamped)++] = i;
                    ClampedValues[i] = AtUpper[i] ? Upper[i] : Lower[i];
                }
            }
        }

        // 0x001c9650. on a repeat, each row takes the state it held in most of the repeating iterations, at the
        // nearer limit (pc, engine 0x105a18e0: the upper one when the distances do not compare); returns the past
        // iterations that still match.
        DWORD BreakCycle(DWORD Mask, INT* IsClamped, INT* AtUpper, const INT* ClampedHistory, const INT* UpperHistory)
        {
            DWORD Result = 0xffffffff;
            for (INT i = 0; i < NumRows; i++)
            {
                INT Set = 0;
                INT Bits = 0;
                INT History = ClampedHistory[i];
                for (INT m = static_cast<INT>(Mask); m; m >>= 1)
                {
                    Set += History & 1;
                    Bits++;
                    History >>= 1;
                }
                if (Set > Bits / 2)
                {
                    IsClamped[i] = -1;
                    AtUpper[i] = fabs(DOUBLE(x[i]) - Upper[i]) > fabs(DOUBLE(x[i]) - Lower[i]) ? 0 : -1;
                }
                else
                    IsClamped[i] = 0;
                Result &= ~static_cast<DWORD>(IsClamped[i]) ^ static_cast<DWORD>(ClampedHistory[i]);
                if (Result & IsClamped[i])
                    Result &= ~(static_cast<DWORD>(AtUpper[i]) ^ static_cast<DWORD>(UpperHistory[i]));
            }
            return Result;
        }

        // 0x001c9770. clamps free rows that left their limits and frees clamped rows whose w points back inside;
        // returns whether anything moved.
        INT UpdateStates(INT* IsClamped, INT* AtUpper, const INT* ClampedList, const INT* FreeList, INT NumClamped,
            INT NumFree)
        {
            INT Changed = 0;
            for (INT k = 0; k < NumFree; k++)
            {
                const INT i = FreeList[k];
                if (x[i] < Lower[i])
                {
                    IsClamped[i] = -1;
                    AtUpper[i] = 0;
                    Changed = 1;
                }
                if (Upper[i] < x[i])
                {
                    IsClamped[i] = -1;
                    AtUpper[i] = -1;
                    Changed = 1;
                }
            }
            for (INT k = 0; k < NumClamped; k++)
            {
                const INT i = ClampedList[k];
                if (AtUpper[i] == 0 && w[i] < -Tolerance)
                {
                    IsClamped[i] = 0;
                    Changed = 1;
                }
                if (AtUpper[i] == -1 && Tolerance < w[i])
                {
                    IsClamped[i] = 0;
                    Changed = 1;
                }
            }
            return Changed;
        }

        // 0x001c9e90. x and w for the current split.
        void SolveSubsystem(const FLOAT* Rhs, const INT* FreeList, INT NumFree, const INT* ClampedList, INT NumClamped)
        {
            if (NumClamped == NumRows)
            {
                Matrix->Multiply(w, ClampedValues);
                for (INT k = 0; k < NumClamped; k++)
                    x[ClampedList[k]] = ClampedValues[ClampedList[k]];
                for (INT i = 0; i < NumRows; i++)
                    w[i] = w[i] - Rhs[i];
                return;
            }
            if (NumClamped == 0)
            {
                for (INT i = 0; i < NumRows; i++)
                    x[i] = InitialSolve[i];
                for (INT i = 0; i < NumRows; i++)
                    w[i] = 0.f;
                return;
            }
            INT Uncached = 0;
            for (INT k = 0; k < NumClamped; k++)
                if (!Cached[ClampedList[k]])
                    Uncached++;
            if (Uncached + NumClamped > NumFree)
                SolveByRefactor(FreeList, NumFree, ClampedList, NumClamped, Rhs);
            else
                SolveByUpdate(FreeList, NumFree, ClampedList, NumClamped);
        }

        // 0x001c9b80. through the cached rows of A^-1: the clamped rows' w solves Ainv[clamped][clamped] w =
        // clampedvalues - initialsolve, and the free rows move from the unconstrained solve by Ainv w.
        void SolveByUpdate(const INT* FreeList, INT NumFree, const INT* ClampedList, INT NumClamped)
        {
            Matrix->SolveRows(Ainv, Cached, ClampedList, NumClamped, Stride);
            MdtKeaMatrix Small;
            Small.Init(NumClamped);
            Small.BuildSchur(Qrhs, Ainv, ClampedValues, InitialSolve, FreeList, ClampedList, NumFree, NumClamped, Stride);
            Small.Factorise();
            Small.Solve(Qrhs, Qrhs);
            Matrix->Unknown20();
            ScatterW(w, Qrhs, ClampedList, FreeList, NumClamped, NumFree);
            UpdateX(x, InitialSolve, Ainv, Qrhs, ClampedList, FreeList, NumClamped, NumFree, NumRows, PaddedRows, Stride);
        }

        // 0x001c9c60. solves the free rows' own system A[free][free] x = rhs - A[free][clamped] clampedvalues, then
        // w = A x - rhs.
        void SolveByRefactor(const INT* FreeList, INT NumFree, const INT* ClampedList, INT NumClamped, const FLOAT* Rhs)
        {
            MdtKeaMatrix Small;
            Small.Init(NumFree);
            Small.BuildSubmatrix(Qrhs, Matrix, Rhs, ClampedValues, FreeList, ClampedList, NumFree, NumClamped, NumBlocks);
            Small.Factorise();
            Small.Solve(Qrhs, Qrhs);
            for (INT i = NumRows; i < PaddedRows; i++)
                x[i] = 0.f;
            for (INT k = 0; k < NumClamped; k++)
                x[ClampedList[k]] = ClampedValues[ClampedList[k]];
            for (INT k = 0; k < NumFree; k++)
                x[FreeList[k]] = Qrhs[k];
            Matrix->Multiply(w, x);
            for (INT i = 0; i < NumRows; i++)
                w[i] = w[i] - Rhs[i];
        }

        // 0x001c91f0
        static void ScatterW(FLOAT* W, const FLOAT* Q, const INT* ClampedList, const INT* FreeList, INT NumClamped,
            INT NumFree)
        {
            for (INT k = 0; k < NumClamped; k++)
                W[ClampedList[k]] = Q[k];
            for (INT k = 0; k < NumFree; k++)
                W[FreeList[k]] = 0.f;
        }

        // 0x001c92b0
        void UpdateX(FLOAT* X, const FLOAT* Initial, const FLOAT* Inverse, const FLOAT* Q, const INT* ClampedList,
            const INT* FreeList, INT NumClamped, INT NumFree, INT Rows, INT Padded, INT RowStride)
        {
            for (INT i = Rows; i < Padded; i++)
                X[i] = 0.f;
            for (INT k = 0; k < NumFree; k++)
                X[FreeList[k]] = Initial[FreeList[k]];
            for (INT l = 0; l < NumClamped; l++)
            {
                const FLOAT* Row = Inverse + ClampedList[l] * RowStride;
                for (INT k = 0; k < NumFree; k++)
                    X[FreeList[k]] = static_cast<FLOAT>(DOUBLE(Row[FreeList[k]]) * Q[l] + X[FreeList[k]]);
            }
            for (INT k = 0; k < NumClamped; k++)
                X[ClampedList[k]] = ClampedValues[ClampedList[k]];
        }
    };

    // 0x0018f5a0. v += a h and w += alpha h, then each transform moves by v h and turns by w h (about the fast spin
    // axis first for a body that has one), its quaternion normalised. pc: 0x1059a650 beside the SSE solver, x87 code
    // that rounds only what it stores (0x1059ab20 beside the plain one computes the same).
    void KeaIntegrate(MdtBody* const* Bodies, FLOAT* Transforms, INT NumBodies, MdtKeaParameters Parameters)
    {
        const DOUBLE h = Parameters.StepSize;
        for (INT b = 0; b < NumBodies; b++)
        {
            MdtBody* Body = Bodies[b];
            for (INT i = 0; i < 3; i++)
                Body->LinearVelocity[i] = static_cast<FLOAT>(h * Body->Acceleration[i] + Body->LinearVelocity[i]);
            for (INT i = 0; i < 3; i++)
                Body->AngularVelocity[i] = static_cast<FLOAT>(h * Body->AngularAcceleration[i] + Body->AngularVelocity[i]);
        }
        for (INT b = 0; b < NumBodies; b++)
        {
            MdtBody* Body = Bodies[b];
            FLOAT* T = Transforms + b * 16;
            for (INT i = 0; i < 3; i++)
                T[12 + i] = static_cast<FLOAT>(h * Body->LinearVelocity[i] + T[12 + i]);
            T[15] = 1.f;
            FLOAT W[3] = { Body->AngularVelocity[0], Body->AngularVelocity[1], Body->AngularVelocity[2] };
            if (Body->Flags & 1)
            {
                const FLOAT* Axis = Body->FastSpinAxis;
                const DOUBLE Spin = DOUBLE(W[2]) * Axis[2] + DOUBLE(W[1]) * Axis[1] + DOUBLE(W[0]) * Axis[0];
                MeQuaternionFiniteRotation(Body->Quaternion, Axis, static_cast<FLOAT>(Spin * h));
                for (INT i = 0; i < 3; i++)
                    W[i] = static_cast<FLOAT>(W[i] - DOUBLE(static_cast<FLOAT>(Spin)) * Axis[i]);
            }
            FLOAT* Q = Body->Quaternion;
            const DOUBLE w0 = W[0], w1 = W[1], w2 = W[2];
            const DOUBLE Q0 = ((-(w0 * Q[1]) - w1 * Q[2]) - w2 * Q[3]) * 0.5;
            const DOUBLE Q1 = ((w1 * Q[3] + w0 * Q[0]) - w2 * Q[2]) * 0.5;
            const FLOAT Q2 = static_cast<FLOAT>(((w2 * Q[1] - w0 * Q[3]) + w1 * Q[0]) * 0.5);
            const FLOAT Q3 = static_cast<FLOAT>(((w0 * Q[2] - w1 * Q[1]) + w2 * Q[0]) * 0.5);
            Q[0] = static_cast<FLOAT>(Q0 * h + Q[0]);
            Q[1] = static_cast<FLOAT>(Q1 * h + Q[1]);
            Q[2] = static_cast<FLOAT>(Q2 * h + Q[2]);
            Q[3] = static_cast<FLOAT>(Q3 * h + Q[3]);
            T[3] = 0.f;
            T[7] = 0.f;
            T[11] = 0.f;
            DOUBLE Sum = 0.0;
            for (INT i = 0; i < 4; i++)
                Sum = DOUBLE(Q[i]) * Q[i] + Sum;
            const DOUBLE Inv = 1.0 / sqrt(Sum);
            for (INT i = 0; i < 4; i++)
                Q[i] = static_cast<FLOAT>(Inv * Q[i]);
            const DOUBLE a = Q[0], b1 = Q[1], c = Q[2], d = Q[3];
            T[0] = static_cast<FLOAT>(((a * a + b1 * b1) - c * c) - d * d);
            T[4] = static_cast<FLOAT>(2.0 * (c * b1) - 2.0 * (d * a));
            T[8] = static_cast<FLOAT>(2.0 * (d * b1 + c * a));
            T[1] = static_cast<FLOAT>(2.0 * (c * b1 + d * a));
            T[5] = static_cast<FLOAT>(((a * a - b1 * b1) + c * c) - d * d);
            T[9] = static_cast<FLOAT>(2.0 * (d * c) - 2.0 * (b1 * a));
            T[2] = static_cast<FLOAT>(2.0 * (d * b1) - 2.0 * (c * a));
            T[6] = static_cast<FLOAT>(2.0 * (d * c + b1 * a));
            T[10] = static_cast<FLOAT>(((a * a - b1 * b1) - c * c) + d * d);
        }
    }

    // 0x0018e910 (name invented). before the solve: flag 2 for a body with constraints, damping, gravity, the age
    // and the impulses since the last step turned into force and torque. pc: 0x105986c0, rounding only what it stores.
    void MdtBodyPrepareStep(MdtBody* Body, FLOAT StepSize, const FLOAT* Gravity)
    {
        if (Body->Constraints.NodeCount)
            Body->Flags |= 2;
        else
            Body->Flags &= ~2u;
        const DOUBLE Damping = (DOUBLE(Body->Inertia[2][2]) + Body->Inertia[1][1] + Body->Inertia[0][0]) * (1.f / 3.f);
        for (INT i = 0; i < 3; i++)
            Body->Torque[i] = static_cast<FLOAT>(Body->Torque[i] - DOUBLE(Body->AngularVelocity[i]) * Body->AngularDamping * Damping);
        for (INT i = 0; i < 3; i++)
            Body->Force[i] = static_cast<FLOAT>((-(DOUBLE(Body->LinearVelocity[i]) * Body->LinearDamping) + Gravity[i])
                * Body->Mass + Body->Force[i]);
        Body->AliveTime = StepSize + Body->AliveTime;
        if (Body->HasImpulse)
        {
            const DOUBLE InvStep = 1.0 / StepSize;
            for (INT i = 0; i < 4; i++)
            {
                const FLOAT I = Body->Impulse[i];
                Body->Impulse[i] = 0.f;
                Body->Force[i] = static_cast<FLOAT>(InvStep * I + Body->Force[i]);
                const FLOAT A = Body->AngularImpulse[i];
                Body->AngularImpulse[i] = 0.f;
                Body->Torque[i] = static_cast<FLOAT>(InvStep * A + Body->Torque[i]);
            }
            Body->HasImpulse = 0;
        }
    }
}

// 0x0018c500 (pc 0x105f9fb0: rounds only what it stores, and compares with a double)
void MeQuaternionFiniteRotation(FLOAT* Q, const FLOAT* Axis, FLOAT Angle)
{
    const DOUBLE Length = sqrt(DOUBLE(Axis[0]) * Axis[0] + DOUBLE(Axis[1]) * Axis[1] + DOUBLE(Axis[2]) * Axis[2]);
    if (fabs(Length) < 0.0001)
        return;
    const DOUBLE Inv = 1.0 / Length;
    FLOAT N[3];
    for (INT i = 0; i < 3; i++)
        N[i] = static_cast<FLOAT>(Inv * Axis[i]);
    const DOUBLE Half = Length * Angle * 0.5;
    const FLOAT S = static_cast<FLOAT>(sin(Half));
    const FLOAT C = static_cast<FLOAT>(cos(Half));
    const DOUBLE Q0 = Q[0], Q1 = Q[1], Q2 = Q[2], Q3 = Q[3];
    const FLOAT X[3] = { static_cast<FLOAT>(N[1] * Q3 - N[2] * Q2), static_cast<FLOAT>(N[2] * Q1 - N[0] * Q3),
        static_cast<FLOAT>(N[0] * Q2 - N[1] * Q1) };
    for (INT i = 0; i < 3; i++)
        Q[1 + i] = static_cast<FLOAT>((N[i] * Q0 + X[i]) * S + DOUBLE(C) * Q[1 + i]);
    Q[0] = static_cast<FLOAT>(C * Q0 - (N[2] * Q3 + N[1] * Q2 + N[0] * Q1) * S);
}

// 0x00185180 (pc 0x10594ae0)
void MdtBodySetComTransform(MdtBody* Body, const FLOAT* ComTM)
{
    memcpy(Body->ComTM, ComTM, sizeof(Body->ComTM));
    memcpy(Body->TM, ComTM, sizeof(Body->TM));
    if (!Body->HasComOffset)
        return;
    const DOUBLE X = -Body->ComOffset[0];
    const DOUBLE Y = -Body->ComOffset[1];
    const DOUBLE Z = -Body->ComOffset[2];
    for (INT i = 0; i < 3; i++)
        Body->TM[12 + i] = static_cast<FLOAT>(Z * ComTM[8 + i] + Y * ComTM[4 + i] + X * ComTM[i] + ComTM[12 + i]);
}

// 0x0018ef80. the header, the per partition counts, then each array on a 64 byte boundary: Jstore has a block of 48
// floats per four rows counting the padding (four rows per constraint and partition at most).
MdtKeaConstraints* MdtKeaConstraintsCreateInChunk(MeChunk* Chunk, INT MaxPartitions, INT MaxConstraints, INT MaxRows)
{
    const INT RowsIncPadding = MaxRows + (MaxPartitions + MaxConstraints) * 4;
    const INT Header = static_cast<INT>(sizeof(MdtKeaConstraints)) + MaxPartitions * 12;
    INT Size = Header;
    const INT JbodySize = KeaRoundUp(MaxConstraints * 8, 0x40);
    const INT RowSize = KeaRoundUp(MaxRows * 4, 0x40);
    if (MaxConstraints > 0)
        Size = Header + 0x280 + RowsIncPadding / 4 * 0xc0 + RowSize * 7 + MaxConstraints * 0x48 + JbodySize;
    BYTE* Mem = static_cast<BYTE*>(MeChunkGetMem(Chunk, Size));
    MdtKeaConstraints* C = reinterpret_cast<MdtKeaConstraints*>(Mem);
    C->MaxPartitions = MaxPartitions;
    C->MaxConstraints = MaxConstraints;
    INT* Counts = reinterpret_cast<INT*>(C + 1);
    C->NumRowsExcPaddingPartition = Counts;
    C->NumRowsIncPaddingPartition = Counts + MaxPartitions;
    C->NumConstraintsPartition = Counts + MaxPartitions * 2;
    if (MaxConstraints <= 0)
    {
        C->Unknown20 = 0;
        C->MaxRowsIncPadding = 0;
        C->Jbody = nullptr;
        C->Jofs = nullptr;
        C->Jsize = nullptr;
        C->XGamma = nullptr;
        C->SlipFactor = nullptr;
        C->Forces = nullptr;
        C->Lambda = nullptr;
        C->Hi = nullptr;
        C->Lo = nullptr;
        C->C = nullptr;
        C->Xi = nullptr;
        C->Jstore = nullptr;
        return C;
    }
    C->MaxRowsIncPadding = RowsIncPadding;
    C->Unknown20 = MaxRows;
    BYTE* Next = KeaAlign(Counts + MaxPartitions * 3, 0x40);
    C->Jbody = reinterpret_cast<INT*>(Next);
    C->Jofs = reinterpret_cast<INT*>(Next + JbodySize);
    C->Jsize = C->Jofs + MaxConstraints;
    Next = KeaAlign(C->Jsize + MaxConstraints, 0x40);
    C->XGamma = reinterpret_cast<FLOAT*>(Next);
    C->SlipFactor = reinterpret_cast<FLOAT*>(KeaAlign(Next + RowSize, 0x40));
    C->Forces = reinterpret_cast<FLOAT*>(KeaAlign(reinterpret_cast<BYTE*>(C->SlipFactor) + RowSize, 0x40));
    C->Lambda = reinterpret_cast<FLOAT*>(KeaAlign(reinterpret_cast<BYTE*>(C->Forces) + MaxConstraints * 0x40, 0x40));
    C->Hi = reinterpret_cast<FLOAT*>(KeaAlign(reinterpret_cast<BYTE*>(C->Lambda) + RowSize, 0x40));
    C->Lo = reinterpret_cast<FLOAT*>(KeaAlign(reinterpret_cast<BYTE*>(C->Hi) + RowSize, 0x40));
    C->C = reinterpret_cast<FLOAT*>(KeaAlign(reinterpret_cast<BYTE*>(C->Lo) + RowSize, 0x40));
    C->Xi = reinterpret_cast<FLOAT*>(KeaAlign(reinterpret_cast<BYTE*>(C->C) + RowSize, 0x40));
    C->Jstore = reinterpret_cast<FLOAT*>(KeaAlign(reinterpret_cast<BYTE*>(C->Xi) + RowSize, 0x40));
    return C;
}

// 0x001a72d0
void MdtKeaConstraintsReset(MdtKeaConstraints* Constraints)
{
    Constraints->NumRowsIncPadding = 0;
    Constraints->NumRowsExcPadding = 0;
    Constraints->NumConstraints = 0;
    Constraints->NumPartitions = 0;
}

// 0x001a73b0
void MdtKeaConstraintsStartPartition(MdtKeaConstraints* Constraints)
{
    const INT P = Constraints->NumPartitions;
    Constraints->NumRowsExcPaddingPartition[P] = 0;
    Constraints->NumRowsIncPaddingPartition[P] = 0;
    Constraints->NumConstraintsPartition[P] = 0;
}

// 0x001a72f0. pads the rows to a multiple of four and takes the last constraint's spare padding back.
void MdtKeaConstraintsEndPartition(MdtKeaConstraints* Constraints)
{
    while (Constraints->NumRowsExcPadding & 3)
    {
        const INT E = Constraints->NumRowsExcPadding;
        Constraints->Xi[E] = 0.f;
        Constraints->SlipFactor[E] = 0.f;
        Constraints->C[E] = 0.f;
        Constraints->XGamma[E] = 0.f;
        Constraints->NumRowsExcPadding++;
    }
    INT& Inc = Constraints->NumRowsIncPaddingPartition[Constraints->NumPartitions];
    if (Inc && Inc % 4)
    {
        const INT Rows = Constraints->NumRowsIncPadding - 4;
        Constraints->NumRowsIncPadding = Rows % 4 ? Constraints->NumRowsIncPadding - Rows % 4 : Rows;
        Inc = (Inc - 4) % 4 ? Inc - (Inc - 4) % 4 : Inc - 4;
    }
    Constraints->NumPartitions++;
}

// 0x0018ea40. the parameters the constraints see hold only the step size, epsilon and gamma.
INT MdtPackPartition(MdtPartitionOutput* Output, INT P, FLOAT StepSize, MdtWorld* World,
    const MdtKeaParameters* Parameters, FLOAT* Transforms, MdtKeaConstraints* Constraints)
{
    MdtKeaParameters Local;
    Local.StepSize = StepSize;
    Local.Epsilon = Parameters->Epsilon;
    Local.Gamma = Parameters->Gamma;
    MdtKeaConstraintsReset(Constraints);
    MdtBody* const* Bodies = reinterpret_cast<MdtBody* const*>(Output->Bodies + Output->BodiesStart[P]);
    const INT NumBodies = Output->BodiesSize[P];
    MdtConstraint* const* List = reinterpret_cast<MdtConstraint* const*>(Output->Constraints + Output->ConstraintsStart[P]);
    const INT NumConstraints = Output->ConstraintsSize[P];
    for (INT i = 0; i < NumBodies; i++)
    {
        MdtBodyPrepareStep(Bodies[i], StepSize, World->Gravity);
        memcpy(Transforms + i * 16, Bodies[i]->ComTM, 16 * sizeof(FLOAT));
    }
    INT Rows = 0;
    for (INT i = 0; i < NumConstraints; i++)
    {
        // the cast's result is not used
        MdtConstraintDCastContactGroup(List[i]);
        MdtConstraint* Constraint = List[i];
        Constraint->BodyIndex[0] = Constraint->Body[0]->Unknown1E8;
        Constraint->BodyIndex[1] = Constraint->Body[1] ? Constraint->Body[1]->Unknown1E8 : -1;
    }
    if (NumConstraints > 0)
    {
        MdtKeaConstraintsStartPartition(Constraints);
        for (INT i = 0; i < NumConstraints; i++)
            List[i]->AddRows(Constraints, List[i], Transforms, Bodies, &Local);
        MdtKeaConstraintsEndPartition(Constraints);
        Rows = Constraints->NumRowsExcPaddingPartition[Constraints->NumPartitions - 1];
    }
    if (INT* Histogram = World->RowHistogram)
    {
        INT Bucket = KeaRoundUp(Rows, 4) / 4;
        if (Bucket > World->RowHistogramSize - 1)
            Bucket = World->RowHistogramSize - 1;
        Histogram[Bucket < 0 ? 0 : Bucket]++;
    }
    return Rows;
}

// 0x00190610. port: the matrices' pointer tables use the pointer size.
INT MdtKeaMemoryRequired(const INT* NumRowsExcPaddingPartition, INT NumPartitions, INT MaxRows, INT NumBodies)
{
    const INT PaddedRows = KeaRoundUp(MaxRows, 4);
    const INT Stride = KeaRoundUp(KeaRoundUp(MaxRows, 12), 16);
    INT Blocks12 = 0;
    INT Blocks = 0;
    for (INT p = 0; p < NumPartitions; p++)
    {
        Blocks12 += KeaRoundUp(NumRowsExcPaddingPartition[p], 12) / 4;
        Blocks += KeaRoundUp(NumRowsExcPaddingPartition[p], 4) / 4;
    }
    const INT NumBlocks = PaddedRows / 4;
    const INT Tables = KeaRoundUp(PaddedRows * PaddedRows / 16, 16) * static_cast<INT>(sizeof(FLOAT*));
    const INT Lists = KeaRoundUp(NumBlocks, 16) * 4;
    const INT LcpArray = KeaRoundUp(Stride * 4, 0x40);
    INT Size = KeaRoundUp(NumBodies * 0x30, 0x40) + KeaRoundUp(NumBodies, 2) * 0x20;
    Size += Blocks * 10 / 2 * 0xc0 + KeaRoundUp(Blocks * 16, 0x40) + KeaRoundUp(Blocks12 * 4, 0x40)
        + KeaRoundUp(Blocks * 4, 0x40) + KeaRoundUp(Blocks, 2) * 0x40 + KeaRoundUp(Blocks12, 2) * 0x20;
    // the partition's matrix and the smaller one the lcp may build
    Size += Tables * 4 + Lists * 4 + (PaddedRows * PaddedRows * 4 + 0x10) * 4 + PaddedRows * 4 + 0x10
        + KeaRoundUp(PaddedRows * 4, 16) * 2;
    Size += LcpArray * 8 + KeaRoundUp(Stride * Stride * 4, 0x40) + 0x4a0;
    return Size;
}

// 0x0018faa0
void MdtKeaAddConstraintForces(MdtKeaConstraints Constraints, MdtBody* const* Bodies, FLOAT* Transforms, INT NumBodies,
    MdtKeaParameters Parameters)
{
    if (!NumBodies)
        return;
    MdtKeaFunctions Functions;
    GKeaDump = &Parameters;
    GKeaDumpFile = KeaDumpStart(Constraints, Parameters, Bodies, NumBodies);
    Functions.Begin();
    keaPoolInit(Parameters.MemoryPool, Parameters.MemoryPoolSize);
    PortZoneEnter(PZ_KeaSetup);
    MdtKeaWorkspace W;
    Functions.MakeWorkspace(&W, Constraints, NumBodies);
    Functions.CalcIWorldAndVhmf(W.InvIWorld, W.Vhmf, Bodies, Transforms, NumBodies, Parameters.StepSize);
    Functions.MakeBlockMaps(W.JLen12, W.JLen, W.Bl2Body12, W.Bl2Body, W.Bl2CBody, Constraints.Jbody, Constraints.Jsize,
        Constraints.NumRowsIncPaddingPartition, Constraints.NumRowsExcPaddingPartition, Constraints.NumConstraintsPartition,
        Constraints.NumConstraints, Constraints.NumPartitions);
    Functions.CalcJMAndRhs(W.Rhs, W.JM, Constraints.Jstore, Constraints.XGamma, Constraints.C, Constraints.Xi, W.InvIWorld,
        W.Bl2Body, W.JLen, W.Vhmf, NumBodies, KeaRoundUp(Constraints.NumRowsExcPadding, 4), Constraints.NumRowsIncPadding,
        Parameters.StepSize, Parameters.Gamma);
    PortZoneLeave();
    // each partition walks its own stretch of the arrays
    MdtKeaConstraints C = Constraints;
    FLOAT* JM = W.JM;
    FLOAT* Rhs = W.Rhs;
    INT* JLen12 = W.JLen12;
    INT* Bl2Body12 = W.Bl2Body12;
    for (GKeaPartition = 0; GKeaPartition != C.NumPartitions; GKeaPartition++)
    {
        if (C.NumConstraintsPartition[GKeaPartition] <= 0)
            continue;
        if (Parameters.DumpPartitions && GKeaDump->DumpFrame == GKeaDump->Frame)
            KeaDumpInt(GKeaDumpFile, "partition", GKeaPartition);
        keaPoolPushFrame();
        const INT Rows = C.NumRowsExcPaddingPartition[GKeaPartition];
        const INT Rows4 = KeaRoundUp(Rows, 4);
        const INT Blocks = Rows4 / 4;
        const INT Blocks12 = KeaRoundUp(Rows, 12) / 4;
        MdtKeaMatrix Matrix;
        Matrix.Init(Rows);
        MdtKeaLCP LCP;
        LCP.Init(Rows);
        PortZoneEnter(PZ_KeaFactor);
        Matrix.BuildFromJacobian(JM, C.Jstore, JLen12, Bl2Body12, C.SlipFactor, Parameters.Epsilon, 1.f / Parameters.StepSize);
        Matrix.Factorise();
        Matrix.Unknown1C();
        PortZoneLeave();
        {
            FPortZone PortLcp(PZ_KeaLcp);
            LCP.Solve(&Matrix, Rhs, C.Lo, C.Hi, Parameters.MaxIterations, Parameters.Unknown1C, Parameters.Tolerance);
        }
        for (INT i = 0; i < Rows4; i++)
            C.Lambda[i] = LCP.x[i];
        const INT IncBlocks = C.NumRowsIncPaddingPartition[GKeaPartition] / 2 * 2 / 4;
        JM += IncBlocks * 48;
        JLen12 += Blocks12;
        Rhs += Blocks * 4;
        Bl2Body12 += Blocks12 * 8;
        C.Jstore += IncBlocks * 48;
        C.Lo += Rows4;
        C.Hi += Rows4;
        C.SlipFactor += Rows4;
        C.Lambda += Rows4;
        keaPoolPopFrame();
    }
    FPortZone PortForces(PZ_KeaForces);
    Functions.CalcConstraintForces(Bodies, Constraints.Forces, Constraints.Jstore, Constraints.Jbody, Constraints.Lambda,
        W.Bl2Body, W.Bl2CBody, W.JLen, Constraints.NumRowsExcPadding, Constraints.NumRowsIncPadding,
        Constraints.NumConstraints, NumBodies);
    Functions.CalcAccelerations(Bodies, W.InvIWorld, NumBodies);
    KeaDumpEnd(GKeaDumpFile);
}

// 0x0018fa70
void MdtKeaIntegrateSystem(MdtBody* const* Bodies, FLOAT* Transforms, INT NumBodies, MdtKeaParameters Parameters)
{
    FPortZone PortZone(PZ_KeaForces);
    KeaIntegrate(Bodies, Transforms, NumBodies, Parameters);
}

// 0x0018ec40
void MdtUnpackBodies(const FLOAT* Transforms, INT P, MdtPartitionOutput* Output)
{
    for (INT i = 0; i < Output->BodiesSize[P]; i++)
        MdtBodySetComTransform(static_cast<MdtBody*>(Output->Bodies[Output->BodiesStart[P] + i]), Transforms + i * 16);
}

// 0x0018eca0. a constraint takes the next record: body 1's force and torque, then body 2's. a contact group's
// contacts take one each, and the group their sum and the sum of their normal forces.
INT MdtUnpackForces(const FLOAT* Forces, INT P, MdtPartitionOutput* Output)
{
    MdtConstraint* const* List = reinterpret_cast<MdtConstraint* const*>(Output->Constraints + Output->ConstraintsStart[P]);
    INT Used = 0;
    for (INT i = 0; i < Output->ConstraintsSize[P]; i++)
    {
        MdtContactGroup* Group = reinterpret_cast<MdtContactGroup*>(MdtConstraintDCastContactGroup(List[i]));
        if (!Group)
        {
            const FLOAT* F = Forces + Used++ * 16;
            for (INT k = 0; k < 4; k++)
            {
                List[i]->Force[0][k] = F[k];
                List[i]->Torque[0][k] = F[4 + k];
                List[i]->Force[1][k] = F[8 + k];
                List[i]->Torque[1][k] = F[12 + k];
            }
            continue;
        }
        MdtConstraint& Sum = Group->Base;
        for (INT k = 0; k < 4; k++)
        {
            Sum.Force[0][k] = 0.f;
            Sum.Torque[0][k] = 0.f;
            Sum.Force[1][k] = 0.f;
            Sum.Torque[1][k] = 0.f;
        }
        Group->NormalForce = 0.f;
        for (MdtContact* Contact = Group->First; Contact; Contact = Contact->Next)
        {
            const FLOAT* F = Forces + Used++ * 16;
            MdtConstraint& C = Contact->Base;
            for (INT k = 0; k < 3; k++)
            {
                C.Force[0][k] = F[k];
                C.Torque[0][k] = F[4 + k];
                C.Force[1][k] = F[8 + k];
                C.Torque[1][k] = F[12 + k];
                Sum.Force[0][k] = C.Force[0][k] + Sum.Force[0][k];
                Sum.Torque[0][k] = C.Torque[0][k] + Sum.Torque[0][k];
                Sum.Force[1][k] = Sum.Force[1][k] + C.Force[1][k];
                Sum.Torque[1][k] = C.Torque[1][k] + Sum.Torque[1][k];
            }
            Group->NormalForce = static_cast<FLOAT>(DOUBLE(C.Force[0][2]) * Contact->Normal[2]
                + DOUBLE(C.Force[0][1]) * Contact->Normal[1] + DOUBLE(C.Force[0][0]) * Contact->Normal[0] + Group->NormalForce);
        }
    }
    return Used;
}
