#include <cmath>

#include "Core.h"
#include "Karma.h"

// matrices are 16 floats, row by row, with the translation in the last row
// pc (engine): karma's library is x87 code and the game leaves the unit at 53 bits, so a sum keeps its terms in
// doubles and is rounded once, where it is stored. it is written out below wherever the pc does so.

namespace
{
    // the default leaves the sum as it is, a negative zero included
    FLOAT Dot3(FLOAT A0, FLOAT B0, FLOAT A1, FLOAT B1, FLOAT A2, FLOAT B2, FLOAT Add = -0.f)
    {
        return static_cast<FLOAT>(static_cast<DOUBLE>(A0) * B0 + static_cast<DOUBLE>(A1) * B1 + static_cast<DOUBLE>(A2) * B2 + Add);
    }
}

// 0x001a70f0
void MeMatrix4MultiplyMatrix(FLOAT* Out, const FLOAT* A, const FLOAT* B)
{
    for (INT i = 0; i < 4; i++)
    {
        const FLOAT* Row = A + i * 4;
        for (INT j = 0; j < 4; j++)
            Out[i * 4 + j] = static_cast<FLOAT>(static_cast<DOUBLE>(Row[2]) * B[8 + j] + static_cast<DOUBLE>(Row[1]) * B[4 + j]
                + static_cast<DOUBLE>(Row[0]) * B[j] + static_cast<DOUBLE>(Row[3]) * B[12 + j]);
    }
}

// 0x00189670. Result = A * B for 3x3 matrices.
void MultiplyMatrix3(const FLOAT* A, const FLOAT* B, FLOAT* Result)
{
    for (INT i = 0; i < 3; i++)
        for (INT j = 0; j < 3; j++)
            Result[i * 3 + j] = Dot3(A[i * 3 + 0], B[0 * 3 + j], A[i * 3 + 1], B[1 * 3 + j], A[i * 3 + 2], B[2 * 3 + j]);
}

// 0x00196e90
void MeMatrix4TMTransform(FLOAT* Out, const FLOAT* TM, const FLOAT* V)
{
    // pc (engine 0x105c9410): added from the last component's product to the first's, or here and below to the second's
    Out[0] = Dot3(TM[8], V[2], TM[4], V[1], TM[0], V[0], TM[12]);
    Out[1] = Dot3(TM[9], V[2], TM[1], V[0], TM[5], V[1], TM[13]);
    Out[2] = Dot3(TM[10], V[2], TM[2], V[0], TM[6], V[1], TM[14]);
}

// 0x00184e40
void MeMatrix4TMInverseTransform(FLOAT* Out, const FLOAT* TM, const FLOAT* V)
{
    const FLOAT X = V[0] - TM[12];
    const FLOAT Y = V[1] - TM[13];
    const FLOAT Z = V[2] - TM[14];
    Out[0] = X * TM[0] + Y * TM[1] + Z * TM[2];
    Out[1] = X * TM[4] + Y * TM[5] + Z * TM[6];
    Out[2] = X * TM[8] + Y * TM[9] + Z * TM[10];
}

// 0x00196ee0
void MeMatrix4TMRotate(FLOAT* Out, const FLOAT* TM, const FLOAT* V)
{
    // pc (engine 0x105c9470)
    Out[0] = Dot3(TM[8], V[2], TM[4], V[1], TM[0], V[0]);
    Out[1] = Dot3(TM[9], V[2], TM[1], V[0], TM[5], V[1]);
    Out[2] = Dot3(TM[10], V[2], TM[2], V[0], TM[6], V[1]);
}

// 0x00165520
FLOAT MeVector3Normalize(FLOAT* V)
{
    const DOUBLE LengthSq = static_cast<DOUBLE>(V[2]) * V[2] + static_cast<DOUBLE>(V[1]) * V[1] + static_cast<DOUBLE>(V[0]) * V[0];
    if (LengthSq > 0.0)
    {
        const DOUBLE Length = sqrt(LengthSq);
        const DOUBLE Scale = 1.0 / Length;
        for (INT i = 0; i < 3; i++)
            V[i] = static_cast<FLOAT>(V[i] * Scale);
        return static_cast<FLOAT>(Length);
    }
    V[0] = 1.f;
    V[1] = 0.f;
    V[2] = 0.f;
    return 0.f;
}

// 0x00165580. P drops the axis N is longest along least. pc (engine, inlined in 0x10592550, 0x105a2ad0 and others): Q's
// first component is taken from P's last before that is rounded, or with StoreFirst (0x105a5670) after.
void MeVector3PlaneSpace(const FLOAT* N, FLOAT* P, FLOAT* Q, UBOOL StoreFirst)
{
    const DOUBLE X = N[0];
    const DOUBLE Y = N[1];
    const DOUBLE Z = N[2];
    if (fabsf(N[1]) < fabsf(N[0]))
    {
        const DOUBLE Scale = 1.0 / sqrt(X * X + Z * Z);
        const DOUBLE Last = -(Scale * X);
        P[1] = 0.f;
        P[0] = static_cast<FLOAT>(Scale * Z);
        P[2] = static_cast<FLOAT>(Last);
        Q[0] = static_cast<FLOAT>((StoreFirst ? P[2] : Last) * Y);
        Q[1] = static_cast<FLOAT>(Z * P[0] - X * P[2]);
        Q[2] = -(N[1] * P[0]);
        return;
    }
    const DOUBLE Scale = 1.0 / sqrt(Y * Y + Z * Z);
    const DOUBLE Last = Scale * Y;
    P[0] = 0.f;
    P[1] = static_cast<FLOAT>(-(Scale * Z));
    P[2] = static_cast<FLOAT>(Last);
    Q[0] = static_cast<FLOAT>((StoreFirst ? P[2] : Last) * Y - Z * P[1]);
    Q[1] = -(N[0] * P[2]);
    Q[2] = N[0] * P[1];
}

// 0x001e2c00
INT MeVector3MaxAbsAxis(const FLOAT* V)
{
    const FLOAT X = fabsf(V[0]);
    const FLOAT Y = fabsf(V[1]);
    const FLOAT Z = fabsf(V[2]);
    if (X > Y && X > Z)
        return 0;
    return Y > Z ? 1 : 2;
}

// 0x001ea400. only the 3x3 rotation is written.
// pc (engine 0x10595900 and others, inlined): W*W, X*X and the doubled W and X stay doubles, the other products are
// stored as floats.
void MeQuaternionToTM(FLOAT* TM, const FLOAT* Q)
{
    const DOUBLE WW = static_cast<DOUBLE>(Q[0]) * Q[0];
    const DOUBLE XX = static_cast<DOUBLE>(Q[1]) * Q[1];
    const FLOAT YY = Q[2] * Q[2];
    const FLOAT ZZ = Q[3] * Q[3];
    const FLOAT W2 = Q[0] + Q[0];
    const FLOAT X2 = Q[1] + Q[1];
    const FLOAT WX = W2 * Q[1];
    const FLOAT WY = W2 * Q[2];
    const FLOAT WZ = W2 * Q[3];
    const FLOAT XY = X2 * Q[2];
    const FLOAT XZ = X2 * Q[3];
    const FLOAT YZ = (Q[3] * Q[2]) + (Q[3] * Q[2]);
    TM[0] = static_cast<FLOAT>(XX + WW - YY - ZZ);
    TM[4] = XY - WZ;
    TM[8] = XZ + WY;
    TM[1] = XY + WZ;
    TM[5] = static_cast<FLOAT>(YY + (WW - XX) - ZZ);
    TM[9] = YZ - WX;
    TM[2] = XZ - WY;
    TM[6] = YZ + WX;
    TM[10] = static_cast<FLOAT>(WW - XX - YY + ZZ);
}

// 0x0018c3c0. with a negative trace the largest diagonal entry picks which part is solved first.
// pc (engine 0x105f9e70): the trace, the root and its reciprocal stay doubles
void MeQuaternionFromTM(FLOAT* Q, const FLOAT* TM)
{
    const DOUBLE Trace = static_cast<DOUBLE>(TM[10]) + TM[5] + TM[0];
    if (Trace > 0.f)
    {
        DOUBLE S = sqrt(Trace + 1.0);
        Q[0] = static_cast<FLOAT>(0.5 * S);
        S = 0.5 / S;
        Q[1] = static_cast<FLOAT>((static_cast<DOUBLE>(TM[6]) - TM[9]) * S);
        Q[2] = static_cast<FLOAT>((static_cast<DOUBLE>(TM[8]) - TM[2]) * S);
        Q[3] = static_cast<FLOAT>((static_cast<DOUBLE>(TM[1]) - TM[4]) * S);
        return;
    }
    // 0x003df088
    static const INT Next[3] = { 1, 2, 0 };
    INT i = TM[0] < TM[5];
    if (TM[i * 5] < TM[10])
        i = 2;
    const INT j = Next[i];
    const INT k = Next[j];
    DOUBLE S = sqrt(static_cast<DOUBLE>(TM[i * 5]) - TM[j * 5] - TM[k * 5] + 1.0);
    FLOAT V[4];
    V[i] = static_cast<FLOAT>(0.5 * S);
    if (S != 0.0)
        S = 0.5 / S;
    V[3] = static_cast<FLOAT>((static_cast<DOUBLE>(TM[k + j * 4]) - TM[j + k * 4]) * S);
    V[j] = static_cast<FLOAT>((static_cast<DOUBLE>(TM[i + j * 4]) + TM[j + i * 4]) * S);
    V[k] = static_cast<FLOAT>((static_cast<DOUBLE>(TM[i + k * 4]) + TM[k + i * 4]) * S);
    Q[2] = V[1];
    Q[1] = V[0];
    Q[3] = V[2];
    Q[0] = V[3];
}
