#pragma once

#include <cmath>
#if defined(__SSE__) || defined(_M_X64)
#include <xmmintrin.h>
#endif

#include "CoreTypes.h"
#include "UnTemplate.h"

// the xbox converts with sse in its default round-to-nearest-even mode, switching to round-down for floor
inline INT appRound(FLOAT F) { return static_cast<INT>(nearbyintf(F)); }
inline INT appFloor(FLOAT F) { return static_cast<INT>(floorf(F)); }
// 0x0003ae89
inline INT appCeil(FLOAT F) { return static_cast<INT>(ceilf(F)); }
// the xbox inlines an sse reciprocal square root estimate with one newton step; exact here
inline FLOAT appSqrt(FLOAT F) { return sqrtf(F); }
inline FLOAT appInvSqrt(FLOAT F) { return 1.f / sqrtf(F); }
// pc: the same estimate and newton step, as the engine's inlined FVector::Size and SafeNormal take them (engine 0x1058c83e,
// 0x1058daa7, core 0x10147707), for the places that follow the pc to the last digit. the estimate is the cpu's own.
// port: other processors get the exact root.
inline FLOAT appInvSqrtEst(FLOAT F)
{
#if defined(__SSE__) || defined(_M_X64)
    const FLOAT Y = _mm_cvtss_f32(_mm_rsqrt_ss(_mm_set_ss(F)));
    return (3.f - Y * F * Y) * (Y * 0.5f);
#else
    return 1.f / sqrtf(F);
#endif
}
inline FLOAT appSqrtEst(FLOAT F) { return F != 0.f ? appInvSqrtEst(F) * F : 0.f; }

// angles are 16-bit fixed point: 65536 is a full turn
enum { NUM_ANGLES = 16384, ANGLE_SHIFT = 2, ANGLE_MASK = NUM_ANGLES - 1, NUM_SQRTS = 16384 };

struct FRotator;

struct FVector
{
    FLOAT X, Y, Z;

    FVector() = default;
    constexpr FVector(FLOAT InX, FLOAT InY, FLOAT InZ) : X(InX), Y(InY), Z(InZ) {}

    FVector operator+(const FVector& V) const { return FVector(X + V.X, Y + V.Y, Z + V.Z); }
    FVector operator-(const FVector& V) const { return FVector(X - V.X, Y - V.Y, Z - V.Z); }
    FVector operator*(FLOAT Scale) const { return FVector(X * Scale, Y * Scale, Z * Scale); }
    // divides by multiplying with the reciprocal, as the xbox does
    FVector operator/(FLOAT Scale) const { const FLOAT RScale = 1.f / Scale; return FVector(X * RScale, Y * RScale, Z * RScale); }
    FVector operator*(const FVector& V) const { return FVector(X * V.X, Y * V.Y, Z * V.Z); }
    FVector operator-() const { return FVector(0.f - X, 0.f - Y, 0.f - Z); }
    // dot product
    FLOAT operator|(const FVector& V) const { return X * V.X + Y * V.Y + Z * V.Z; }
    // cross product
    FVector operator^(const FVector& V) const { return FVector(Y * V.Z - Z * V.Y, Z * V.X - X * V.Z, X * V.Y - Y * V.X); }
    UBOOL operator==(const FVector& V) const { return X == V.X && Y == V.Y && Z == V.Z; }
    UBOOL operator!=(const FVector& V) const { return X != V.X || Y != V.Y || Z != V.Z; }

    FLOAT SizeSquared() const { return X * X + Y * Y + Z * Z; }
    FLOAT Size() const { return appSqrt(SizeSquared()); }
    FLOAT Size2D() const { return appSqrt(X * X + Y * Y); }
    UBOOL IsZero() const { return X == 0.f && Y == 0.f && Z == 0.f; }
    // 0x000384d5
    FLOAT GetAbsMax() const
    {
        FLOAT Max = fabsf(Y) > fabsf(X) ? fabsf(Y) : fabsf(X);
        return fabsf(Z) > Max ? fabsf(Z) : Max;
    }
    // unit length, or unchanged when zero
    // CT's name. turned by Angle (65536 a full turn) about the unit Axis; inlined on the xbox.
    FVector RotateAngleAxis(INT Angle, const FVector& Axis) const;
    FVector SafeNormal() const
    {
        const FLOAT SquareSum = SizeSquared();
        return SquareSum != 0.f ? *this * appInvSqrt(SquareSum) : *this;
    }
    // 0x00133a41
    FRotator Rotation() const;
    // pc (core 0x1011e6b0): an axis well away from this direction
    FVector GetNonParallel() const
    {
        if (fabsf(X) > 0.57f)
            return FVector(0.f, 1.f, 0.f);
        if (fabsf(Y) <= 0.57f)
            return FVector(1.f, 0.f, 0.f);
        return FVector(0.f, 0.f, 1.f);
    }
    // 0x001352b7. two unit axes at right angles to this unit vector.
    void FindBestAxisVectors(FVector& Axis1, FVector& Axis2) const;
};

struct FRotator
{
    INT Pitch, Yaw, Roll;

    FRotator() = default;
    constexpr FRotator(INT InPitch, INT InYaw, INT InRoll) : Pitch(InPitch), Yaw(InYaw), Roll(InRoll) {}

    FRotator operator+(const FRotator& R) const { return FRotator(Pitch + R.Pitch, Yaw + R.Yaw, Roll + R.Roll); }
    FRotator operator-(const FRotator& R) const { return FRotator(Pitch - R.Pitch, Yaw - R.Yaw, Roll - R.Roll); }
    FRotator operator*(FLOAT Scale) const
    {
        return FRotator(static_cast<INT>(Pitch * Scale), static_cast<INT>(Yaw * Scale), static_cast<INT>(Roll * Scale));
    }
    // 0x000b6caf
    FRotator operator*=(FLOAT Scale)
    {
        Pitch = static_cast<INT>(Pitch * Scale);
        Yaw = static_cast<INT>(Yaw * Scale);
        Roll = static_cast<INT>(Roll * Scale);
        return *this;
    }
    // pc (core 0x10115100)
    FRotator& operator-=(const FRotator& R)
    {
        Pitch -= R.Pitch;
        Yaw -= R.Yaw;
        Roll -= R.Roll;
        return *this;
    }
    UBOOL operator==(const FRotator& R) const { return Pitch == R.Pitch && Yaw == R.Yaw && Roll == R.Roll; }
    UBOOL operator!=(const FRotator& R) const { return Pitch != R.Pitch || Yaw != R.Yaw || Roll != R.Roll; }

    // 0x0003f990. only the low 16 bits of each angle count.
    UBOOL IsZero() const { return !(Pitch & 65535) && !(Yaw & 65535) && !(Roll & 65535); }
    // 0x001339d0. the unit vector this rotation points along.
    FVector Vector() const;
};

struct FPlane : public FVector
{
    FLOAT W;

    FPlane() = default;
    constexpr FPlane(const FVector& V, FLOAT InW) : FVector(V), W(InW) {}
    constexpr FPlane(FLOAT InX, FLOAT InY, FLOAT InZ, FLOAT InW) : FVector(InX, InY, InZ), W(InW) {}

    // the vector's scaling stays visible beside these
    using FVector::operator*;
    // pc (core 0x101149b0, 0x10114af0): component by component, colours mostly
    FPlane operator*(const FPlane& V) const { return FPlane(X * V.X, Y * V.Y, Z * V.Z, W * V.W); }
    FPlane& operator*=(const FPlane& V)
    {
        X *= V.X;
        Y *= V.Y;
        Z *= V.Z;
        W *= V.W;
        return *this;
    }
    // pc (core 0x10114b90): 16 raw bytes
    void Serialize(FArchive& Ar) { Ar.Serialize(&X, 4 * sizeof(FLOAT)); }
};

// a centre and a radius
struct FSphere : public FPlane
{
    FSphere() = default;
    constexpr FSphere(const FVector& V, FLOAT InW) : FPlane(V, InW) {}
    // 0x00136196. centred on the points' box, reaching a little past the furthest point.
    FSphere(const FVector* Points, INT Count);
    // pc (core 0x10114c60)
    FLOAT Radius() const { return W; }
};

// a bounding box; IsValid is 0 for an empty box
struct FBox
{
    FVector Min;
    FVector Max;
    BYTE    IsValid;

    FBox() = default;
    // 0x00135deb. the box around the points, empty for none.
    FBox(const FVector* Points, INT Count) : Min(0.f, 0.f, 0.f), Max(0.f, 0.f, 0.f), IsValid(0)
    {
        for (INT i = 0; i < Count; i++)
            *this += Points[i];
    }

    // 0x00061b3b
    FBox ExpandBy(FLOAT W) const
    {
        FBox Result;
        Result.Min = FVector(Min.X - W, Min.Y - W, Min.Z - W);
        Result.Max = FVector(Max.X + W, Max.Y + W, Max.Z + W);
        Result.IsValid = 1;
        return Result;
    }
    // 0x00076548
    FVector GetCenter() const { return FVector((Min.X + Max.X) * 0.5f, (Min.Y + Max.Y) * 0.5f, (Min.Z + Max.Z) * 0.5f); }
    // 0x000643ab. the box around the eight corners moved into Coords.
    FBox TransformBy(const struct FCoords& Coords) const;
    // half the size on each axis
    FVector GetExtent() const { return FVector((Max.X - Min.X) * 0.5f, (Max.Y - Min.Y) * 0.5f, (Max.Z - Min.Z) * 0.5f); }
    // 0x000aa5ea. CT's name.
    void GetCenterAndExtents(FVector& Center, FVector& Extents) const
    {
        Extents = (Max - Min) * 0.5f;
        Center = Min + Extents;
    }
    // 0x00061bb8. CT's name. boxes that only touch intersect.
    UBOOL Intersect(const FBox& Other) const
    {
        return !(Min.X > Other.Max.X || Other.Min.X > Max.X || Min.Y > Other.Max.Y || Other.Min.Y > Max.Y
            || Min.Z > Other.Max.Z || Other.Min.Z > Max.Z);
    }
    // pc (core 0x1011fb00): a copy grown to hold Other
    FBox operator+(const FVector& Other) const { return FBox(*this) += Other; }
    // 0x000435b6. grows the box to hold Other.
    FBox& operator+=(const FVector& Other)
    {
        if (IsValid)
        {
            Min = FVector(Min.X < Other.X ? Min.X : Other.X, Min.Y < Other.Y ? Min.Y : Other.Y, Min.Z < Other.Z ? Min.Z : Other.Z);
            Max = FVector(Max.X > Other.X ? Max.X : Other.X, Max.Y > Other.Y ? Max.Y : Other.Y, Max.Z > Other.Z ? Max.Z : Other.Z);
        }
        else
        {
            Min = Max = Other;
            IsValid = 1;
        }
        return *this;
    }
    // 0x00038536. when either box is empty this becomes Other, even an empty Other.
    FBox& operator+=(const FBox& Other)
    {
        if (IsValid && Other.IsValid)
        {
            Min = FVector(Min.X <= Other.Min.X ? Min.X : Other.Min.X, Min.Y <= Other.Min.Y ? Min.Y : Other.Min.Y, Min.Z <= Other.Min.Z ? Min.Z : Other.Min.Z);
            Max = FVector(Max.X < Other.Max.X ? Other.Max.X : Max.X, Max.Y < Other.Max.Y ? Other.Max.Y : Max.Y, Max.Z < Other.Max.Z ? Other.Max.Z : Max.Z);
        }
        else
        {
            *this = Other;
        }
        return *this;
    }
};

inline FSphere::FSphere(const FVector* Points, INT Count) : FPlane(0.f, 0.f, 0.f, 0.f)
{
    if (!Count)
        return;
    const FBox Box(Points, Count);
    X = (Box.Min.X + Box.Max.X) * 0.5f;
    Y = (Box.Min.Y + Box.Max.Y) * 0.5f;
    Z = (Box.Min.Z + Box.Max.Z) * 0.5f;
    W = 0.f;
    for (INT i = 0; i < Count; i++)
    {
        const FLOAT DistSquared = (Z - Points[i].Z) * (Z - Points[i].Z) + (Y - Points[i].Y) * (Y - Points[i].Y)
            + (X - Points[i].X) * (X - Points[i].X);
        if (DistSquared > W)
            W = DistSquared;
    }
    // pc: core 0x10147707
    W = appSqrtEst(W) * 1.001f;
}

// the xbox copies vectors, planes and boxes as raw bytes
inline FArchive& operator<<(FArchive& Ar, FVector& V)
{
    return Ar << V.X << V.Y << V.Z;
}

inline FArchive& operator<<(FArchive& Ar, FRotator& R)
{
    return Ar << R.Pitch << R.Yaw << R.Roll;
}

inline FArchive& operator<<(FArchive& Ar, FPlane& P)
{
    return Ar << static_cast<FVector&>(P) << P.W;
}

// 0x000386e7
inline FArchive& operator<<(FArchive& Ar, FBox& B)
{
    return Ar << B.Min << B.Max << B.IsValid;
}

struct FRange
{
    FLOAT Min;
    FLOAT Max;

    // 0x0007d609 (name invented)
    // port: an empty range is its value without a roll; the roll only costs a rand() call there
    FLOAT GetRand() const { return Min == Max ? Max : (Min - Max) * appRand() * (1.f / 32767.f) + Max; }
    // pc (core 0x101156a0): as GetRand, rolled with appSRand
    FLOAT GetSRand() const { return (Min - Max) * appSRand() + Max; }
    // pc (core 0x1011efd0): the distance between the ends, whichever is larger
    FLOAT Size() const { return (Min > Max ? Min : Max) - (Min < Max ? Min : Max); }
    // pc (core 0x101155b0)
    FRange& operator*=(FLOAT Scale)
    {
        Min *= Scale;
        Max *= Scale;
        return *this;
    }
};

struct FRangeVector
{
    FRange X;
    FRange Y;
    FRange Z;

    // pc (core 0x10115cd0): Y is rolled first, then X, then Z
    FVector GetSRand() const
    {
        const FLOAT RY = Y.GetSRand();
        const FLOAT RX = X.GetSRand();
        return FVector(RX, RY, Z.GetSRand());
    }
    // pc (core 0x10115a80)
    FRangeVector& operator*=(FLOAT Scale)
    {
        X *= Scale;
        Y *= Scale;
        Z *= Scale;
        return *this;
    }
};

// a colour in the order the hardware stores it
struct FColor
{
    BYTE B, G, R, A;

    FColor() = default;
    FColor(BYTE InB, BYTE InG, BYTE InR, BYTE InA) : B(InB), G(InG), R(InR), A(InA) {}
    // 0x00038a67. each channel times 255, rounded and clamped.
    explicit FColor(const FPlane& P);

    // 0x0003f9e8
    friend FArchive& operator<<(FArchive& Ar, FColor& Color)
    {
        return Ar << Color.R << Color.G << Color.B << Color.A;
    }
};

// screen rectangles
struct FIntBox
{
    INT X1, Y1, X2, Y2;
};

struct FFloatBox
{
    FLOAT X1, Y1, X2, Y2;
};

struct FCompressedPosition
{
    FVector  Location;
    FRotator Rotation;
    FVector  Velocity;
};

struct FMatrix;

// a coordinate system: an origin and three axes
struct FCoords
{
    FVector Origin;
    FVector XAxis;
    FVector YAxis;
    FVector ZAxis;

    FCoords() = default;
    // 0x00061abc
    FCoords(const FVector& InOrigin, const FVector& InX, const FVector& InY, const FVector& InZ)
        : Origin(InOrigin), XAxis(InX), YAxis(InY), ZAxis(InZ) {}

    // 0x00134538. the matrix that moves a point into these coordinates.
    FMatrix Matrix() const;
    // these coordinates expressed in Other (inlined on the xbox)
    FCoords operator*(const FCoords& Other) const;
    // these coordinates turned back by a rotation: roll, then pitch, then yaw (inlined on the xbox)
    FCoords operator/(const FRotator& Rot) const;
    // the inverse of the axes, with the origin moved to match (inlined on the xbox)
    FCoords Transpose() const;
    // 0x00133b0a. the inverse of the axes by cofactors; the origin is only turned by the axes, as on the xbox.
    FCoords Inverse() const;
    // 0x001354bc. the rotation of orthogonal axes.
    FRotator OrthoRotation() const;
};

inline FBox FBox::TransformBy(const FCoords& Coords) const
{
    FBox Result{};
    for (INT X = 0; X < 2; X++)
        for (INT Y = 0; Y < 2; Y++)
            for (INT Z = 0; Z < 2; Z++)
            {
                const FVector P = FVector(X ? Max.X : Min.X, Y ? Max.Y : Min.Y, Z ? Max.Z : Min.Z) - Coords.Origin;
                Result += FVector(P | Coords.XAxis, P | Coords.YAxis, P | Coords.ZAxis);
            }
    return Result;
}

// a scale with an optional shear
struct FScale
{
    FVector Scale;
    FLOAT   SheerRate;
    BYTE    SheerAxis;
};

// a 4x4 matrix of row vectors
struct FMatrix
{
    FLOAT M[4][4];

    // at 0x0049f0b0 on the xbox
    static const FMatrix Identity;

    FMatrix() = default;
    FMatrix(const FPlane& InX, const FPlane& InY, const FPlane& InZ, const FPlane& InW);

    // pc (core 0x1011ba00)
    void SetIdentity() { *this = Identity; }
    // 0x00133d79. the identity when the matrix is singular.
    FMatrix Inverse() const;
    // 0x00135e47
    FRotator Rotator() const;
    // 0x00134396. the cofactors of the 3x3 part, transposed; transforms normals.
    FMatrix TransposeAdjoint() const;
    FLOAT Determinant() const
    {
        return M[0][0] * (M[1][1] * (M[2][2] * M[3][3] - M[2][3] * M[3][2]) - M[2][1] * (M[1][2] * M[3][3] - M[1][3] * M[3][2])
                   + M[3][1] * (M[1][2] * M[2][3] - M[1][3] * M[2][2]))
            - M[1][0] * (M[0][1] * (M[2][2] * M[3][3] - M[2][3] * M[3][2]) - M[2][1] * (M[0][2] * M[3][3] - M[0][3] * M[3][2])
                   + M[3][1] * (M[0][2] * M[2][3] - M[0][3] * M[2][2]))
            + M[2][0] * (M[0][1] * (M[1][2] * M[3][3] - M[1][3] * M[3][2]) - M[1][1] * (M[0][2] * M[3][3] - M[0][3] * M[3][2])
                   + M[3][1] * (M[0][2] * M[1][3] - M[0][3] * M[1][2]))
            - M[3][0] * (M[0][1] * (M[1][2] * M[2][3] - M[1][3] * M[2][2]) - M[1][1] * (M[0][2] * M[2][3] - M[0][3] * M[2][2])
                   + M[2][1] * (M[0][2] * M[1][3] - M[0][3] * M[1][2]));
    }

    // this transform followed by Other
    FMatrix operator*(const FMatrix& Other) const;
    // a point: the vector as a row with w 1
    FVector TransformFVector(const FVector& V) const
    {
        return FVector(V.X * M[0][0] + V.Y * M[1][0] + V.Z * M[2][0] + M[3][0],
                       V.X * M[0][1] + V.Y * M[1][1] + V.Z * M[2][1] + M[3][1],
                       V.X * M[0][2] + V.Y * M[1][2] + V.Z * M[2][2] + M[3][2]);
    }
    // a direction: the vector as a row with w 0
    FVector TransformNormal(const FVector& V) const
    {
        return FVector(V.X * M[0][0] + V.Y * M[1][0] + V.Z * M[2][0],
                       V.X * M[0][1] + V.Y * M[1][1] + V.Z * M[2][1],
                       V.X * M[0][2] + V.Y * M[1][2] + V.Z * M[2][2]);
    }
};

// 0x0002fe4a
FMatrix FTranslationMatrix(const FVector& Delta);
// 0x0002fee4
FMatrix FScaleMatrix(const FVector& Scale);
// 0x0002feaa. the inverse of the rotation by Rot.
FMatrix FInverseRotationMatrix(const FRotator& Rot);

// copied as 64 raw bytes
inline FArchive& operator<<(FArchive& Ar, FMatrix& M)
{
    for (INT i = 0; i < 4; i++)
        for (INT j = 0; j < 4; j++)
            Ar << M.M[i][j];
    return Ar;
}

// 0x0013464b. a rotation by Rot followed by a move to Origin.
FMatrix FRotationTranslationMatrix(const FRotator& Rot, const FVector& Origin);

struct FQuat
{
    FLOAT X, Y, Z, W;

    FQuat() = default;
    constexpr FQuat(FLOAT InX, FLOAT InY, FLOAT InZ, FLOAT InW) : X(InX), Y(InY), Z(InZ), W(InW) {}
    // 0x00134c9d
    explicit FQuat(const FMatrix& M);

    // 0x001348e5
    FVector RotateVector(const FVector& V) const;

    // 0x00042153. a quaternion too short to normalize becomes the identity.
    UBOOL Normalize()
    {
        const FLOAT SquareSum = X * X + Y * Y + Z * Z + W * W;
        if (SquareSum >= 1e-5f)
        {
            const FLOAT Scale = appInvSqrt(SquareSum);
            X *= Scale;
            Y *= Scale;
            Z *= Scale;
            W *= Scale;
            return 1;
        }
        X = Y = Z = 0.f;
        W = 1.f;
        return 0;
    }

    // 0x00135f2d. negates this when the negated rotation is closer to Q.
    void AlignWith(const FQuat& Q)
    {
        const FLOAT Plus = (X + Q.X) * (X + Q.X) + (Y + Q.Y) * (Y + Q.Y) + (Z + Q.Z) * (Z + Q.Z) + (W + Q.W) * (W + Q.W);
        const FLOAT Minus = (X - Q.X) * (X - Q.X) + (Y - Q.Y) * (Y - Q.Y) + (Z - Q.Z) * (Z - Q.Z) + (W - Q.W) * (W - Q.W);
        if (Plus < Minus)
        {
            X = 0.f - X;
            Y = 0.f - Y;
            Z = 0.f - Z;
            W = 0.f - W;
        }
    }

    // 0x00136011. the angle turned, from the axis part.
    FLOAT RotationAngle() const
    {
        FLOAT Sine = appSqrt(X * X + Y * Y + Z * Z);
        if (Sine > 1.f)
            Sine = 1.f;
        return static_cast<FLOAT>(asin(static_cast<DOUBLE>(Sine)) * 2.0);
    }
    // 0x000443f2. the angle turned, from W.
    FLOAT RotationAngleFast() const
    {
        FLOAT Cosine = W < 0.f ? 0.f - W : W;
        if (Cosine > 1.f)
            Cosine = 1.f;
        return static_cast<FLOAT>(acos(static_cast<DOUBLE>(Cosine)) * 2.0);
    }
    // 0x001360c6. the same rotation with its angle scaled by Alpha.
    FQuat operator^(FLOAT Alpha) const;

    // 0x00134a1c
    static FQuat Slerp(const FQuat& A, const FQuat& B, FLOAT Alpha);

    // at 0x00432230 on the xbox
    static const FQuat Identity;

    // pc (core 0x1011b880): 16 raw bytes
    void Serialize(FArchive& Ar) { Ar.Serialize(&X, 4 * sizeof(FLOAT)); }
};

// copied as 16 raw bytes
inline FArchive& operator<<(FArchive& Ar, FQuat& Q)
{
    return Ar << Q.X << Q.Y << Q.Z << Q.W;
}

// 0x001347ac. a rotation by Q followed by a move to Origin.
FMatrix FQuatRotationTranslationMatrix(const FQuat& Q, const FVector& Origin);

// a piecewise linear curve of script values
struct FInterpCurvePoint
{
    FLOAT InVal;
    FLOAT OutVal;
};

struct FInterpCurve
{
    TArray<FInterpCurvePoint> Points;

    // 0x0013612c. 0 outside the curve or with fewer than two points.
    FLOAT Eval(FLOAT Input) const;
};

// the global math tables. at 0x0047f020 on the xbox, built by its constructor (0x001337ef) at startup.
class FGlobalMath
{
public:
    const FVector WorldMin;
    const FVector WorldMax;
    const FCoords UnitCoords;
    const FScale  UnitScale;
    const FCoords ViewCoords;

    FGlobalMath();

    FLOAT SinTab(INT i) const { return TrigFLOAT[(i >> ANGLE_SHIFT) & ANGLE_MASK]; }
    FLOAT CosTab(INT i) const { return TrigFLOAT[((i + 16384) >> ANGLE_SHIFT) & ANGLE_MASK]; }
    FLOAT SqrtTab(INT i) const { return SqrtFLOAT[i]; }

private:
    FLOAT TrigFLOAT[NUM_ANGLES];
    FLOAT SqrtFLOAT[NUM_SQRTS];
};

extern FGlobalMath GMath;

inline FVector FVector::RotateAngleAxis(INT Angle, const FVector& Axis) const
{
    const FLOAT S = GMath.SinTab(Angle);
    const FLOAT C = GMath.CosTab(Angle);
    const FLOAT XX = Axis.X * Axis.X, YY = Axis.Y * Axis.Y, ZZ = Axis.Z * Axis.Z;
    const FLOAT XY = Axis.X * Axis.Y, YZ = Axis.Y * Axis.Z, ZX = Axis.Z * Axis.X;
    const FLOAT XS = Axis.X * S, YS = Axis.Y * S, ZS = Axis.Z * S;
    const FLOAT OMC = 1.f - C;
    return FVector((OMC * XX + C) * X + (OMC * XY - ZS) * Y + (OMC * ZX + YS) * Z,
                   (OMC * XY + ZS) * X + (OMC * YY + C) * Y + (OMC * YZ - XS) * Z,
                   (OMC * ZX - YS) * X + (OMC * YZ + XS) * Y + (OMC * ZZ + C) * Z);
}

inline FCoords FCoords::operator*(const FCoords& Other) const
{
    const FVector P = Origin - Other.Origin;
    return FCoords(FVector(P | Other.XAxis, P | Other.YAxis, P | Other.ZAxis),
        FVector(XAxis | Other.XAxis, XAxis | Other.YAxis, XAxis | Other.ZAxis),
        FVector(YAxis | Other.XAxis, YAxis | Other.YAxis, YAxis | Other.ZAxis),
        FVector(ZAxis | Other.XAxis, ZAxis | Other.YAxis, ZAxis | Other.ZAxis));
}

inline FCoords FCoords::Transpose() const
{
    return FCoords(-FVector(Origin | XAxis, Origin | YAxis, Origin | ZAxis), FVector(XAxis.X, YAxis.X, ZAxis.X),
        FVector(XAxis.Y, YAxis.Y, ZAxis.Y), FVector(XAxis.Z, YAxis.Z, ZAxis.Z));
}

inline FCoords FCoords::operator/(const FRotator& Rot) const
{
    const FVector Zero(0.f, 0.f, 0.f);
    FCoords Result = *this * FCoords(Zero, FVector(1.f, 0.f, 0.f), FVector(0.f, GMath.CosTab(Rot.Roll), GMath.SinTab(Rot.Roll)),
        FVector(0.f, 0.f - GMath.SinTab(Rot.Roll), GMath.CosTab(Rot.Roll)));
    Result = Result * FCoords(Zero, FVector(GMath.CosTab(Rot.Pitch), 0.f, 0.f - GMath.SinTab(Rot.Pitch)), FVector(0.f, 1.f, 0.f),
        FVector(GMath.SinTab(Rot.Pitch), 0.f, GMath.CosTab(Rot.Pitch)));
    Result = Result * FCoords(Zero, FVector(GMath.CosTab(Rot.Yaw), 0.f - GMath.SinTab(Rot.Yaw), 0.f),
        FVector(GMath.SinTab(Rot.Yaw), GMath.CosTab(Rot.Yaw), 0.f), FVector(0.f, 0.f, 1.f));
    return Result;
}
