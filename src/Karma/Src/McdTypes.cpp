#include <cfloat>
#include <cmath>
#include <cstring>

#include "Core.h"
#include "Karma.h"

// 0x00186e70
FLOAT McdSphereGetRadius(McdSphere* Sphere)
{
    return Sphere->Radius;
}

// 0x00186e90
FLOAT McdCylinderGetHalfHeight(McdCylinder* Cylinder)
{
    return Cylinder->HalfHeight;
}

// 0x001875f0
void McdBoxGetDimensions(McdBox* Box, FLOAT* X, FLOAT* Y, FLOAT* Z)
{
    *X = Box->Radii[0] + Box->Radii[0];
    *Y = Box->Radii[1] + Box->Radii[1];
    *Z = Box->Radii[2] + Box->Radii[2];
}

// 0x001b2820
void McdConvexMeshSupportPoint(McdGeometryInstance* Instance, const FLOAT* Dir, FLOAT* Out)
{
    const McdConvexMesh* Mesh = reinterpret_cast<McdConvexMesh*>(Instance->Geometry);
    const FLOAT* TM = Instance->TM;
    // pc (engine 0x105cd230): the sums are in double precision
    FLOAT Local[3];
    for (INT i = 0; i < 3; i++)
        Local[i] = static_cast<FLOAT>(static_cast<DOUBLE>(TM[i * 4 + 1]) * Dir[1] + static_cast<DOUBLE>(TM[i * 4 + 2]) * Dir[2]
            + static_cast<DOUBLE>(TM[i * 4]) * Dir[0]);
    INT Vertex;
    McdConvexMeshSupport(Mesh, Local, 0, FLT_MAX, &Vertex);
    const FLOAT* P = Mesh->Hull.Vertices[Vertex].Position;
    for (INT i = 0; i < 3; i++)
        Out[i] = static_cast<FLOAT>(static_cast<DOUBLE>(P[2]) * TM[8 + i] + static_cast<DOUBLE>(P[1]) * TM[4 + i]
            + static_cast<DOUBLE>(TM[i]) * P[0] + TM[12 + i]);
}

// collision routines not decompiled yet. each is fatal if reached.
namespace
{
    // a product as the pc's x87 code has it: not rounded to a float before it is added or compared
    DOUBLE McdMul(DOUBLE A, DOUBLE B)
    {
        return A * B;
    }

    // a vector scaled to unit length, its length given
    void McdVector3Unit(FLOAT* V, DOUBLE Length)
    {
        const DOUBLE Inverse = 1. / Length;
        for (INT i = 0; i < 3; i++)
            V[i] = static_cast<FLOAT>(V[i] * Inverse);
    }

    // 0x001ea3e0. name invented.
    // pc (engine 0x105c93f0): not rounded to a float
    DOUBLE McdVector3Dot(const FLOAT* A, const FLOAT* B)
    {
        return static_cast<DOUBLE>(A[2]) * B[2] + static_cast<DOUBLE>(A[1]) * B[1] + static_cast<DOUBLE>(A[0]) * B[0];
    }

    // the same sum with the second component's product added last, and from the first to the third. the PC adds them in
    // one of these three orders, which moves the last bit
    DOUBLE McdVector3DotSecondLast(const FLOAT* A, const FLOAT* B)
    {
        return static_cast<DOUBLE>(A[0]) * B[0] + static_cast<DOUBLE>(A[2]) * B[2] + static_cast<DOUBLE>(A[1]) * B[1];
    }

    DOUBLE McdVector3DotUp(const FLOAT* A, const FLOAT* B)
    {
        return static_cast<DOUBLE>(A[0]) * B[0] + static_cast<DOUBLE>(A[1]) * B[1] + static_cast<DOUBLE>(A[2]) * B[2];
    }

    // 0x001bdf40
    void McdMatrix4Copy(FLOAT* Out, const FLOAT* In)
    {
        for (INT i = 0; i < 16; i++)
            Out[i] = In[i];
    }

    // one component of V through the transform's rotation, the product of V's component Last added last (name invented)
    DOUBLE McdRotatedComponent(const FLOAT* TM, INT Component, const FLOAT* V, INT Last)
    {
        const INT A = (1 << Last) & 3;
        const INT B = (1 << A) & 3;
        return static_cast<DOUBLE>(TM[A * 4 + Component]) * V[A] + static_cast<DOUBLE>(TM[B * 4 + Component]) * V[B]
            + static_cast<DOUBLE>(TM[Last * 4 + Component]) * V[Last];
    }

    // 0x00187590. a point through the transform.
    void McdTransformPoint(const FLOAT* TM, const FLOAT* In, FLOAT* Out)
    {
        const DOUBLE P[3] = { In[0], In[1], In[2] };
        for (INT i = 0; i < 3; i++)
            Out[i] = static_cast<FLOAT>(TM[4 + i] * P[1] + TM[8 + i] * P[2] + TM[i] * P[0] + TM[12 + i]);
    }

    // 0x001b57b0. a direction through the transform's rotation.
    void McdTransformVector(const FLOAT* TM, const FLOAT* In, FLOAT* Out)
    {
        const DOUBLE P[3] = { In[0], In[1], In[2] };
        for (INT i = 0; i < 3; i++)
            Out[i] = static_cast<FLOAT>(TM[4 + i] * P[1] + TM[8 + i] * P[2] + TM[i] * P[0]);
    }

    // the same two with the second and third components summed from the first to the last.
    // pc (engine 0x105baad0, 0x105bab30): the spheres and boxes against triangles have copies that add them this way
    void McdTransformVectorUp(const FLOAT* TM, const FLOAT* In, FLOAT* Out)
    {
        for (INT i = 0; i < 3; i++)
            Out[i] = static_cast<FLOAT>(McdRotatedComponent(TM, i, In, i == 0 ? 0 : 2));
    }

    void McdTransformPointUp(const FLOAT* TM, const FLOAT* In, FLOAT* Out)
    {
        for (INT i = 0; i < 3; i++)
            Out[i] = static_cast<FLOAT>(McdRotatedComponent(TM, i, In, i == 0 ? 0 : 2) + TM[12 + i]);
    }

    // 0x001b5750. name invented. a point into the transform's frame.
    // pc (engine 0x105c5b10 and the other line segment tests): the difference is rounded, the sums are not until they
    // are stored. returns the last component as it was before that
    DOUBLE McdInverseTransformPoint(const FLOAT* TM, const FLOAT* In, FLOAT* Out)
    {
        const FLOAT D[3] = { In[0] - TM[12], In[1] - TM[13], In[2] - TM[14] };
        Out[0] = static_cast<FLOAT>(McdVector3Dot(D, TM));
        Out[1] = static_cast<FLOAT>(McdVector3Dot(D, TM + 4));
        const DOUBLE Z = McdVector3Dot(D, TM + 8);
        Out[2] = static_cast<FLOAT>(Z);
        return Z;
    }

    // 0x001ea4e0. name invented. the rate of change of the rotation Q (w first) turning at Omega.
    void McdQuaternionDerivative(const FLOAT* Omega, const FLOAT* Q, FLOAT* Out)
    {
        // pc (engine 0x105cad40, inlined): in double precision
        Out[0] = static_cast<FLOAT>((-McdMul(Omega[0], Q[1]) - McdMul(Q[2], Omega[1]) - McdMul(Q[3], Omega[2])) * 0.5);
        Out[1] = static_cast<FLOAT>((McdMul(Q[0], Omega[0]) + McdMul(Q[3], Omega[1]) - McdMul(Q[2], Omega[2])) * 0.5);
        Out[2] = static_cast<FLOAT>((McdMul(Q[0], Omega[1]) + (McdMul(Q[1], Omega[2]) - McdMul(Q[3], Omega[0]))) * 0.5);
        Out[3] = static_cast<FLOAT>((McdMul(Q[0], Omega[2]) + (McdMul(Q[2], Omega[0]) - McdMul(Q[1], Omega[1]))) * 0.5);
    }

    // 0x001e7510. name invented. two boxes moving at constant velocities without turning, tested on the 15 separating
    // axes at the start and after MaxTime. false when one keeps them apart the whole time; otherwise Time is the
    // latest an axis stops separating them (0 when they already overlap). callers also pass a buffer it never writes.
    UBOOL McdBoxBoxSweep(const FLOAT* Radii1, const FLOAT* TM1, const FLOAT* V1, const FLOAT* Radii2, const FLOAT* TM2,
        const FLOAT* V2, FLOAT MaxTime, FLOAT* Time)
    {
        // pc (engine 0x105c69f0): in double precision, each value rounded where it is stored. the sums are not all added
        // in the same order; Sum adds the second component's product last, or with First the first's
        auto Sum = [](const FLOAT* A, const FLOAT* B, UBOOL First) -> FLOAT
        {
            return static_cast<FLOAT>(First ? McdVector3Dot(A, B) : McdVector3DotSecondLast(A, B));
        };
        const FLOAT D0[3] = { TM2[12] - TM1[12], TM2[13] - TM1[13], TM2[14] - TM1[14] };
        *Time = 0.f;
        FLOAT D1[3];
        for (INT i = 0; i < 2; i++)
            D1[i] = static_cast<FLOAT>((static_cast<DOUBLE>(V2[i]) - V1[i]) * MaxTime + D0[i]);
        D1[2] = static_cast<FLOAT>(McdMul(V2[2] - V1[2], MaxTime) + D0[2]);
        // the rotation between the boxes, and both offsets along box 1's axes
        FLOAT C[3][3];
        FLOAT AbsC[3][3];
        FLOAT A0[3];
        FLOAT A1[3];
        for (INT i = 0; i < 3; i++)
        {
            const FLOAT* Axis = TM1 + i * 4;
            for (INT j = 0; j < 3; j++)
            {
                const FLOAT* Other = TM2 + j * 4;
                C[i][j] = Sum(Axis, Other, i == 0 ? j != 0 : i == 1 && j == 1);
                AbsC[i][j] = fabsf(C[i][j]);
            }
            A0[i] = Sum(D0, Axis, i != 1);
            A1[i] = Sum(D1, Axis, i != 2);
        }
        // false when the axis separates them at both ends of the move; otherwise moves Time up to where it stops
        auto Axis = [&](FLOAT Start, DOUBLE End, FLOAT R) -> UBOOL
        {
            DOUBLE T;
            if (Start > R)
            {
                if (End > R)
                    return 0;
                T = (static_cast<DOUBLE>(R) - Start) * MaxTime / (End - Start);
            }
            else if (Start < -R)
            {
                if (End < -R)
                    return 0;
                T = -((static_cast<DOUBLE>(Start) + R) * MaxTime / (End - Start));
            }
            else
                return 1;
            if (T > *Time)
                *Time = static_cast<FLOAT>(T);
            return 1;
        };
        for (INT i = 0; i < 3; i++)
        {
            const FLOAT R = static_cast<FLOAT>(McdVector3DotSecondLast(AbsC[i], Radii2) + Radii1[i]);
            if (!Axis(A0[i], A1[i], R))
                return 0;
        }
        for (INT j = 0; j < 3; j++)
        {
            const FLOAT* Other = TM2 + j * 4;
            const FLOAT Start = Sum(D0, Other, j == 0);
            const FLOAT End = Sum(D1, Other, j != 0);
            const FLOAT Column[3] = { AbsC[0][j], AbsC[1][j], AbsC[2][j] };
            const FLOAT R = static_cast<FLOAT>(McdVector3Dot(Column, Radii1) + Radii2[j]);
            if (!Axis(Start, End, R))
                return 0;
        }
        // box 1's axis i crossed with box 2's axis j
        for (INT i = 0; i < 3; i++)
        {
            const INT I1 = (i + 1) % 3;
            const INT I2 = (i + 2) % 3;
            for (INT j = 0; j < 3; j++)
            {
                const INT J1 = (j + 1) % 3;
                const INT J2 = (j + 2) % 3;
                const FLOAT Start = static_cast<FLOAT>(McdMul(A0[I2], C[I1][j]) - McdMul(A0[I1], C[I2][j]));
                const DOUBLE End = McdMul(A1[I2], C[I1][j]) - McdMul(A1[I1], C[I2][j]);
                const FLOAT R = static_cast<FLOAT>((McdMul(AbsC[I1][j], Radii1[I2]) + McdMul(AbsC[I2][j], Radii1[I1]))
                    + (McdMul(AbsC[i][J2], Radii2[J1]) + McdMul(AbsC[i][J1], Radii2[J2])));
                if (!Axis(Start, End, R))
                    return 0;
            }
        }
        return 1;
    }

    // 0x001b3b70. name invented. the plane's normal, z without a transform.
    void McdPlaneGetNormal(McdGeometry*, const FLOAT* TM, FLOAT* Out)
    {
        if (TM)
        {
            Out[0] = TM[8];
            Out[1] = TM[9];
            Out[2] = TM[10];
            return;
        }
        Out[0] = 0.f;
        Out[1] = 0.f;
        Out[2] = 1.f;
    }

    // 0x001b3bb0. name invented. how far P is above the plane.
    // pc (engine 0x105cbd70): unrounded
    DOUBLE McdPlaneGetDistance(McdGeometry*, const FLOAT* TM, const FLOAT* P)
    {
        const FLOAT Up[3] = { 0.f, 0.f, 1.f };
        const FLOAT* N = TM ? TM + 8 : Up;
        DOUBLE D[3] = { P[0], P[1], P[2] };
        if (TM)
        {
            D[0] -= TM[12];
            D[1] -= TM[13];
            D[2] -= TM[14];
        }
        return D[2] * N[2] + D[0] * N[0] + D[1] * N[1];
    }

    // 0x001baba0. name invented. A's transform in B's frame.
    void McdMatrix4RelativeTransform(FLOAT* Out, const FLOAT* A, const FLOAT* B)
    {
        // pc (engine 0x105c2730): in double precision, the difference of the two places included
        const DOUBLE D[3] = { static_cast<DOUBLE>(A[12]) - B[12], static_cast<DOUBLE>(A[13]) - B[13], static_cast<DOUBLE>(A[14]) - B[14] };
        for (INT i = 0; i < 3; i++)
        {
            for (INT j = 0; j < 3; j++)
                Out[i * 4 + j] = static_cast<FLOAT>(static_cast<DOUBLE>(A[i * 4 + 1]) * B[j * 4 + 1]
                    + static_cast<DOUBLE>(A[i * 4]) * B[j * 4] + static_cast<DOUBLE>(A[i * 4 + 2]) * B[j * 4 + 2]);
            Out[12 + i] = static_cast<FLOAT>(D[2] * B[i * 4 + 2] + D[0] * B[i * 4] + D[1] * B[i * 4 + 1]);
        }
    }

    // 0x00187620
    const FLOAT* McdBoxGetRadii(McdBox* Box)
    {
        return Box->Radii;
    }

    // 0x001b1660. checks a global at 0x004df59c that nothing sets, so it always says so.
    void McdDefaultDebugDrawLine(const FLOAT*, const FLOAT*, FLOAT, FLOAT, FLOAT)
    {
        MeInfo(0, "Cannot draw debug line: No Debug Line Drawing Function Set.");
    }

    // 0x004327b0. nothing replaces the default.
    void (*McdDebugDrawLine)(const FLOAT* From, const FLOAT* To, FLOAT R, FLOAT G, FLOAT B) = McdDefaultDebugDrawLine;

    // each line of a unit shape scaled by Extent and put through the transform (name invented; inlined in each type's
    // debug draw). Color's red, green and blue are its second to fourth floats.
    void McdDebugDrawLines(const FLOAT (*Lines)[6], INT Count, const FLOAT* Extent, const FLOAT* TM, const FLOAT* Color)
    {
        for (INT i = 0; i < Count; i++)
        {
            FLOAT Ends[2][3];
            for (INT e = 0; e < 2; e++)
            {
                const FLOAT P[3] = { Extent[0] * Lines[i][e * 3], Extent[1] * Lines[i][e * 3 + 1], Extent[2] * Lines[i][e * 3 + 2] };
                McdTransformPoint(TM, P, Ends[e]);
            }
            McdDebugDrawLine(Ends[0], Ends[1], Color[1], Color[2], Color[3]);
        }
    }

    // the box around a shape with these extents about the transform's origin, grown by the one at FinalTM if given
    // (name invented; inlined in each type's box function). the pc keeps some of the extents unrounded; the type's own
    // function says which.
    template<typename ExtentFn>
    void McdPrimitiveGetAABB(McdGeometryInstance* Instance, const FLOAT* FinalTM, ExtentFn Extent)
    {
        DOUBLE E[3];
        Extent(Instance->TM, E);
        for (INT i = 0; i < 3; i++)
        {
            Instance->Min[i] = static_cast<FLOAT>(Instance->TM[12 + i] - E[i]);
            Instance->Max[i] = static_cast<FLOAT>(E[i] + Instance->TM[12 + i]);
        }
        if (!FinalTM)
            return;
        Extent(FinalTM, E);
        for (INT i = 0; i < 3; i++)
        {
            const FLOAT Min = static_cast<FLOAT>(FinalTM[12 + i] - E[i]);
            const FLOAT Max = static_cast<FLOAT>(E[i] + FinalTM[12 + i]);
            Instance->Min[i] = Instance->Min[i] < Min ? Instance->Min[i] : Min;
            Instance->Max[i] = Max < Instance->Max[i] ? Instance->Max[i] : Max;
        }
    }

    // 0x00186ea0. the cylinder's axis is the transform's z.
    void McdCylinderGetAABB(void* InstancePtr, void* FinalTM, void*)
    {
        McdGeometryInstance* Instance = static_cast<McdGeometryInstance*>(InstancePtr);
        const McdCylinder* Cylinder = reinterpret_cast<McdCylinder*>(Instance->Geometry);
        McdPrimitiveGetAABB(Instance, static_cast<FLOAT*>(FinalTM), [Cylinder](const FLOAT* TM, DOUBLE* E) {
            for (INT i = 0; i < 3; i++)
            {
                const FLOAT Axis = TM[8 + i];
                // y and z are rounded on the way, x is not
                DOUBLE Across = 1. - McdMul(Axis, Axis);
                if (i != 0)
                    Across = static_cast<FLOAT>(Across);
                // z's root is not rounded
                DOUBLE Root = Across > 0. ? sqrt(Across) : 0.;
                if (i != 2)
                    Root = static_cast<FLOAT>(Root);
                const DOUBLE Sum = McdMul(fabsf(Axis), Cylinder->HalfHeight) + McdMul(Root, Cylinder->Radius);
                E[i] = i != 0 ? static_cast<FLOAT>(Sum) : Sum;
            }
        });
    }

    // 0x001871b0. the sphere is centred on the cylinder.
    void McdCylinderGetBSphere(void* Geometry, void* Center, void* Radius)
    {
        FLOAT* C = static_cast<FLOAT*>(Center);
        C[2] = 0.f;
        C[1] = 0.f;
        C[0] = 0.f;
        *static_cast<FLOAT*>(Radius) = static_cast<McdCylinder*>(Geometry)->BoundRadius;
    }

    // the mass properties of a primitive: an identity relative transform, the inertia tensor of a unit mass (3x3) and
    // the volume as the mass
    void McdPrimitiveMassSetup(FLOAT* TM, FLOAT* Inertia)
    {
        memset(Inertia, 0, 9 * sizeof(FLOAT));
        for (INT i = 0; i < 16; i++)
            TM[i] = (i % 5) == 0 ? 1.f : 0.f;
    }

    // 0x001871d0
    SWORD McdCylinderGetMassProperties(void* GeometryPtr, void* TMPtr, void* InertiaPtr, void* MassPtr)
    {
        const McdCylinder* Cylinder = static_cast<McdCylinder*>(GeometryPtr);
        FLOAT* Inertia = static_cast<FLOAT*>(InertiaPtr);
        McdPrimitiveMassSetup(static_cast<FLOAT*>(TMPtr), Inertia);
        const double Radius = Cylinder->Radius;
        const double Height = Cylinder->HalfHeight + Cylinder->HalfHeight;
        const double RadiusSq = Radius * Radius;
        Inertia[0] = Inertia[4] = static_cast<FLOAT>(Height * Height * (1.0 / 12.0) + RadiusSq * 0.25);
        Inertia[8] = static_cast<FLOAT>(RadiusSq * 0.5);
        *static_cast<FLOAT*>(MassPtr) = static_cast<FLOAT>(Height * Radius * Radius * 3.1415927f);
        return 0;
    }

    // 0x003de790. both rims as octagons and four lines down the side.
    const FLOAT McdCylinderLines[20][6] = {
        { 0.f, -1.f, -1.f, 0.7071f, -0.7071f, -1.f }, { 0.7071f, -0.7071f, -1.f, 1.f, 0.f, -1.f },
        { 1.f, 0.f, -1.f, 0.7071f, 0.7071f, -1.f }, { 0.7071f, 0.7071f, -1.f, 0.f, 1.f, -1.f },
        { 0.f, 1.f, -1.f, -0.7071f, 0.7071f, -1.f }, { -0.7071f, 0.7071f, -1.f, -1.f, 0.f, -1.f },
        { -1.f, 0.f, -1.f, -0.7071f, -0.7071f, -1.f }, { -0.7071f, -0.7071f, -1.f, 0.f, -1.f, -1.f },
        { 0.f, -1.f, 1.f, 0.7071f, -0.7071f, 1.f }, { 0.7071f, -0.7071f, 1.f, 1.f, 0.f, 1.f },
        { 1.f, 0.f, 1.f, 0.7071f, 0.7071f, 1.f }, { 0.7071f, 0.7071f, 1.f, 0.f, 1.f, 1.f },
        { 0.f, 1.f, 1.f, -0.7071f, 0.7071f, 1.f }, { -0.7071f, 0.7071f, 1.f, -1.f, 0.f, 1.f },
        { -1.f, 0.f, 1.f, -0.7071f, -0.7071f, 1.f }, { -0.7071f, -0.7071f, 1.f, 0.f, -1.f, 1.f },
        { 0.f, -1.f, -1.f, 0.f, -1.f, 1.f }, { 0.f, 1.f, -1.f, 0.f, 1.f, 1.f },
        { 1.f, 0.f, -1.f, 1.f, 0.f, 1.f }, { -1.f, 0.f, -1.f, -1.f, 0.f, 1.f },
    };

    // 0x00187270
    void McdCylinderDebugDraw(void* GeometryPtr, void* TM, void* Color)
    {
        McdCylinder* Cylinder = static_cast<McdCylinder*>(GeometryPtr);
        if ((Cylinder->Base.TypeId & 0xff) != 4)
            return;
        const FLOAT Extent[3] = { Cylinder->Radius, Cylinder->Radius, Cylinder->HalfHeight };
        McdDebugDrawLines(McdCylinderLines, 20, Extent, static_cast<FLOAT*>(TM), static_cast<FLOAT*>(Color));
    }

    // 0x001873e0. the end cap's rim point furthest along Dir; a direction across the axis gives the middle of the side.
    void McdCylinderMaximumPoint(void* InstancePtr, void* DirPtr, void* OutPtr)
    {
        McdGeometryInstance* Instance = static_cast<McdGeometryInstance*>(InstancePtr);
        const McdCylinder* Cylinder = reinterpret_cast<McdCylinder*>(Instance->Geometry);
        const FLOAT* TM = Instance->TM;
        const FLOAT* Dir = static_cast<FLOAT*>(DirPtr);
        FLOAT* Out = static_cast<FLOAT*>(OutPtr);
        FLOAT Across[3] = { Dir[0], Dir[1], Dir[2] };
        Out[0] = TM[12];
        Out[1] = TM[13];
        Out[2] = TM[14];
        // pc (engine 0x105b45e0): the sums are in double precision, but these products of the third component are rounded
        const DOUBLE AlongSum = McdVector3Dot(Across, TM + 8);
        const FLOAT Along = static_cast<FLOAT>(AlongSum);
        if (fabs(AlongSum) > 1e-4f)
        {
            const FLOAT End = Along > 0.f ? Cylinder->HalfHeight : -Cylinder->HalfHeight;
            for (INT i = 0; i < 3; i++)
                Out[i] += End * TM[8 + i];
            Across[0] = static_cast<FLOAT>(Across[0] - static_cast<DOUBLE>(Along) * TM[8]);
            Across[1] = static_cast<FLOAT>(Across[1] - static_cast<DOUBLE>(Along) * TM[9]);
            Across[2] = Across[2] - Along * TM[10];
            const DOUBLE LengthSq = McdVector3Dot(Across, Across);
            if (LengthSq > 1e-8f)
            {
                const DOUBLE Scale = 1. / sqrt(LengthSq);
                for (INT i = 0; i < 3; i++)
                    Across[i] = static_cast<FLOAT>(Across[i] * Scale);
            }
        }
        Out[0] = static_cast<FLOAT>(static_cast<DOUBLE>(Cylinder->Radius) * Across[0] + Out[0]);
        Out[1] += Cylinder->Radius * Across[1];
        Out[2] += Cylinder->Radius * Across[2];
    }

    // 0x00187630
    void McdBoxGetAABB(void* InstancePtr, void* FinalTM, void*)
    {
        McdGeometryInstance* Instance = static_cast<McdGeometryInstance*>(InstancePtr);
        const McdBox* Box = reinterpret_cast<McdBox*>(Instance->Geometry);
        McdPrimitiveGetAABB(Instance, static_cast<FLOAT*>(FinalTM), [Box](const FLOAT* TM, DOUBLE* E) {
            for (INT i = 0; i < 3; i++)
                E[i] = McdMul(fabsf(TM[8 + i]), Box->Radii[2]) + McdMul(fabsf(TM[4 + i]), Box->Radii[1]) + McdMul(fabsf(TM[i]), Box->Radii[0]);
            E[2] = static_cast<FLOAT>(E[2]);
        });
    }

    // 0x00187840. the sphere is centred on the box.
    void McdBoxGetBSphere(void* Geometry, void* Center, void* Radius)
    {
        FLOAT* C = static_cast<FLOAT*>(Center);
        C[2] = 0.f;
        C[1] = 0.f;
        C[0] = 0.f;
        *static_cast<FLOAT*>(Radius) = static_cast<McdBox*>(Geometry)->BoundRadius;
    }

    // 0x00187860. the corner furthest along Dir; a direction across an axis takes the middle of that side.
    void McdBoxMaximumPoint(void* InstancePtr, void* DirPtr, void* OutPtr)
    {
        McdGeometryInstance* Instance = static_cast<McdGeometryInstance*>(InstancePtr);
        const McdBox* Box = reinterpret_cast<McdBox*>(Instance->Geometry);
        const FLOAT* TM = Instance->TM;
        const FLOAT* Dir = static_cast<FLOAT*>(DirPtr);
        FLOAT* Out = static_cast<FLOAT*>(OutPtr);
        FLOAT S[3];
        for (INT i = 0; i < 3; i++)
        {
            const FLOAT Along = static_cast<FLOAT>(McdMul(TM[i * 4 + 2], Dir[2]) + McdMul(TM[i * 4], Dir[0]) + McdMul(TM[i * 4 + 1], Dir[1]));
            S[i] = Along == 0.f ? 0.f : (Along < 0.f ? -1.f : 1.f);
            S[i] = S[i] * Box->Radii[i];
        }
        for (INT i = 0; i < 3; i++)
            Out[i] = static_cast<FLOAT>(McdMul(S[1], TM[4 + i]) + McdMul(S[0], TM[i]) + McdMul(S[2], TM[8 + i]) + TM[12 + i]);
    }

    // 0x001879d0
    SWORD McdBoxGetMassProperties(void* GeometryPtr, void* TMPtr, void* InertiaPtr, void* MassPtr)
    {
        const McdBox* Box = static_cast<McdBox*>(GeometryPtr);
        FLOAT* Inertia = static_cast<FLOAT*>(InertiaPtr);
        McdPrimitiveMassSetup(static_cast<FLOAT*>(TMPtr), Inertia);
        const DOUBLE X = Box->Radii[0], Y = Box->Radii[1], Z = Box->Radii[2];
        Inertia[0] = static_cast<FLOAT>((Y * Y + Z * Z) * (1.f / 3.f));
        Inertia[4] = static_cast<FLOAT>((X * X + Z * Z) * (1.f / 3.f));
        Inertia[8] = static_cast<FLOAT>((X * X + Y * Y) * (1.f / 3.f));
        *static_cast<FLOAT*>(MassPtr) = static_cast<FLOAT>(Z * Y * X * 8.);
        return 0;
    }

    // 0x003de980. the twelve edges.
    const FLOAT McdBoxLines[12][6] = {
        { 1.f, -1.f, -1.f, 1.f, 1.f, -1.f }, { 1.f, 1.f, -1.f, 1.f, 1.f, 1.f }, { 1.f, 1.f, 1.f, 1.f, -1.f, 1.f },
        { 1.f, -1.f, 1.f, 1.f, -1.f, -1.f }, { -1.f, -1.f, -1.f, -1.f, 1.f, -1.f }, { -1.f, 1.f, -1.f, -1.f, 1.f, 1.f },
        { -1.f, 1.f, 1.f, -1.f, -1.f, 1.f }, { -1.f, -1.f, 1.f, -1.f, -1.f, -1.f }, { -1.f, -1.f, -1.f, 1.f, -1.f, -1.f },
        { -1.f, 1.f, -1.f, 1.f, 1.f, -1.f }, { -1.f, 1.f, 1.f, 1.f, 1.f, 1.f }, { -1.f, -1.f, 1.f, 1.f, -1.f, 1.f },
    };

    // 0x00187a80
    void McdBoxDebugDraw(void* GeometryPtr, void* TM, void* Color)
    {
        McdBox* Box = static_cast<McdBox*>(GeometryPtr);
        if ((Box->Base.TypeId & 0xff) != 2)
            return;
        // the full size halved
        FLOAT Extent[3];
        for (INT i = 0; i < 3; i++)
            Extent[i] = (Box->Radii[i] + Box->Radii[i]) * 0.5f;
        McdDebugDrawLines(McdBoxLines, 12, Extent, static_cast<FLOAT*>(TM), static_cast<FLOAT*>(Color));
    }

    // 0x00187c90. the centres' box first, then grown by the radius.
    void McdSphereGetAABB(void* InstancePtr, void* FinalTMPtr, void*)
    {
        McdGeometryInstance* Instance = static_cast<McdGeometryInstance*>(InstancePtr);
        const FLOAT Radius = reinterpret_cast<McdSphere*>(Instance->Geometry)->Radius;
        const FLOAT* FinalTM = static_cast<FLOAT*>(FinalTMPtr);
        for (INT i = 0; i < 3; i++)
        {
            Instance->Min[i] = Instance->TM[12 + i];
            Instance->Max[i] = Instance->TM[12 + i];
            if (FinalTM)
            {
                Instance->Min[i] = FinalTM[12 + i] <= Instance->Min[i] ? FinalTM[12 + i] : Instance->Min[i];
                Instance->Max[i] = Instance->Max[i] <= FinalTM[12 + i] ? FinalTM[12 + i] : Instance->Max[i];
            }
            Instance->Min[i] -= Radius;
            Instance->Max[i] += Radius;
        }
    }

    // 0x00187db0
    void McdSphereGetBSphere(void* Geometry, void* Center, void* Radius)
    {
        FLOAT* C = static_cast<FLOAT*>(Center);
        C[2] = 0.f;
        C[1] = 0.f;
        C[0] = 0.f;
        *static_cast<FLOAT*>(Radius) = static_cast<McdSphere*>(Geometry)->Radius;
    }

    // 0x00187dd0
    void McdSphereMaximumPoint(void* InstancePtr, void* DirPtr, void* OutPtr)
    {
        McdGeometryInstance* Instance = static_cast<McdGeometryInstance*>(InstancePtr);
        const FLOAT Radius = reinterpret_cast<McdSphere*>(Instance->Geometry)->Radius;
        const FLOAT* TM = Instance->TM;
        const FLOAT* Dir = static_cast<FLOAT*>(DirPtr);
        FLOAT* Out = static_cast<FLOAT*>(OutPtr);
        // pc (engine 0x105b5430): only the x product is not rounded before the sum
        Out[0] = static_cast<FLOAT>(McdMul(Radius, Dir[0]) + TM[12]);
        Out[1] = Radius * Dir[1] + TM[13];
        Out[2] = Radius * Dir[2] + TM[14];
    }

    // 0x00187e30
    SWORD McdSphereGetMassProperties(void* GeometryPtr, void* TMPtr, void* InertiaPtr, void* MassPtr)
    {
        const McdSphere* Sphere = static_cast<McdSphere*>(GeometryPtr);
        FLOAT* Inertia = static_cast<FLOAT*>(InertiaPtr);
        McdPrimitiveMassSetup(static_cast<FLOAT*>(TMPtr), Inertia);
        const DOUBLE Radius = Sphere->Radius;
        Inertia[0] = Inertia[4] = Inertia[8] = static_cast<FLOAT>(Radius * Radius * 0.4f);
        *static_cast<FLOAT*>(MassPtr) = static_cast<FLOAT>(Radius * Radius * Radius * 4.1887903f);
        return 0;
    }

    // 0x003deab0. three great circles as octagons.
    const FLOAT McdSphereLines[24][6] = {
        { 0.f, 0.f, -1.f, 0.f, 0.7071f, -0.7071f }, { 0.f, 0.7071f, -0.7071f, 0.f, 1.f, 0.f },
        { 0.f, 1.f, 0.f, 0.f, 0.7071f, 0.7071f }, { 0.f, 0.7071f, 0.7071f, 0.f, 0.f, 1.f },
        { 0.f, 0.f, 1.f, 0.f, -0.7071f, 0.7071f }, { 0.f, -0.7071f, 0.7071f, 0.f, -1.f, 0.f },
        { 0.f, -1.f, 0.f, 0.f, -0.7071f, -0.7071f }, { 0.f, -0.7071f, -0.7071f, 0.f, 0.f, -1.f },
        { 0.f, 0.f, -1.f, 0.7071f, 0.f, -0.7071f }, { 0.7071f, 0.f, -0.7071f, 1.f, 0.f, 0.f },
        { 1.f, 0.f, 0.f, 0.7071f, 0.f, 0.7071f }, { 0.7071f, 0.f, 0.7071f, 0.f, 0.f, 1.f },
        { 0.f, 0.f, 1.f, -0.7071f, 0.f, 0.7071f }, { -0.7071f, 0.f, 0.7071f, -1.f, 0.f, 0.f },
        { -1.f, 0.f, 0.f, -0.7071f, 0.f, -0.7071f }, { -0.7071f, 0.f, -0.7071f, 0.f, 0.f, -1.f },
        { 0.f, -1.f, 0.f, 0.7071f, -0.7071f, 0.f }, { 0.7071f, -0.7071f, 0.f, 1.f, 0.f, 0.f },
        { 1.f, 0.f, 0.f, 0.7071f, 0.7071f, 0.f }, { 0.7071f, 0.7071f, 0.f, 0.f, 1.f, 0.f },
        { 0.f, 1.f, 0.f, -0.7071f, 0.7071f, 0.f }, { -0.7071f, 0.7071f, 0.f, -1.f, 0.f, 0.f },
        { -1.f, 0.f, 0.f, -0.7071f, -0.7071f, 0.f }, { -0.7071f, -0.7071f, 0.f, 0.f, -1.f, 0.f },
    };

    // 0x00187ee0
    void McdSphereDebugDraw(void* GeometryPtr, void* TM, void* Color)
    {
        McdSphere* Sphere = static_cast<McdSphere*>(GeometryPtr);
        if ((Sphere->Base.TypeId & 0xff) != 1)
            return;
        const FLOAT Extent[3] = { Sphere->Radius, Sphere->Radius, Sphere->Radius };
        McdDebugDrawLines(McdSphereLines, 24, Extent, static_cast<FLOAT*>(TM), static_cast<FLOAT*>(Color));
    }

    void McdGeometryDestroyDefault(void* Ptr);

    // 0x00189900. stops at the first empty slot.
    void McdAggregateDestroy(void* Ptr)
    {
        McdAggregate* Aggregate = static_cast<McdAggregate*>(Ptr);
        if (!Aggregate)
            return;
        for (INT i = 0; i < Aggregate->ElementCount && Aggregate->Elements[i].Geometry; i++)
            McdGeometryDecrementReferenceCount(Aggregate->Elements[i].Geometry);
        MeMemory.Destroy(Aggregate->Elements);
        McdGeometryDestroyDefault(Aggregate);
    }

    // 0x00189950. the box around the parts' boxes; each part's child instance is placed by the part's transform.
    void McdAggregateGetAABB(void* InstancePtr, void* FinalTM, void* Unknown3)
    {
        McdGeometryInstance* Instance = static_cast<McdGeometryInstance*>(InstancePtr);
        const McdAggregate* Aggregate = reinterpret_cast<McdAggregate*>(Instance->Geometry);
        for (INT i = 0; i < 3; i++)
        {
            Instance->Min[i] = FLT_MAX;
            Instance->Max[i] = -FLT_MAX;
        }
        McdGeometryInstance* Child = Instance->Child;
        FLOAT ChildFinalTM[16];
        FLOAT* ChildFinal = nullptr;
        for (INT i = 0; i < Aggregate->ElementCount; i++, Child = Child->Next)
        {
            const McdAggregateElement& Element = Aggregate->Elements[i];
            if (!Element.Geometry)
                continue;
            // a child without a transform borrows one for the call
            FLOAT TempTM[16];
            if (!Child->TM)
                Child->TM = TempTM;
            MeMatrix4MultiplyMatrix(Child->TM, Element.TM, Instance->TM);
            if (FinalTM)
            {
                ChildFinal = ChildFinalTM;
                MeMatrix4MultiplyMatrix(ChildFinalTM, Element.TM, static_cast<FLOAT*>(FinalTM));
            }
            McdGeometryInstanceUpdateAABB(Child, ChildFinal, Unknown3);
            for (INT j = 0; j < 3; j++)
            {
                Instance->Min[j] = Child->Min[j] <= Instance->Min[j] ? Child->Min[j] : Instance->Min[j];
                Instance->Max[j] = Instance->Max[j] <= Child->Max[j] ? Child->Max[j] : Instance->Max[j];
            }
            if (Child->TM == TempTM)
                Child->TM = nullptr;
        }
    }

    // 0x00189ae0. Out = M * Inertia * M^T.
    // pc (engine 0x105b04b0): the first column and the first row of the product in between stay unrounded, but for the
    // corner in the third row.
    void McdRotateInertia(const FLOAT* M, const FLOAT* Inertia, FLOAT* Out)
    {
        DOUBLE Temp[9];
        for (INT i = 0; i < 3; i++)
        {
            for (INT j = 0; j < 3; j++)
            {
                const FLOAT* Row = &M[j * 3];
                const DOUBLE Sum = McdMul(Inertia[i * 3], Row[0]) + McdMul(Inertia[i * 3 + 1], Row[1]) + McdMul(Inertia[i * 3 + 2], Row[2]);
                Temp[i * 3 + j] = j == 0 || i * 3 + j == 1 ? Sum : static_cast<FLOAT>(Sum);
            }
        }
        for (INT i = 0; i < 3; i++)
            for (INT j = 0; j < 3; j++)
                Out[i * 3 + j] = static_cast<FLOAT>(Temp[j] * M[i * 3] + Temp[3 + j] * M[i * 3 + 1] + Temp[6 + j] * M[i * 3 + 2]);
    }

    // 0x00189b90. two sets of mass properties as one about their common centre of mass, which becomes OutTM's
    // translation. only the offset terms are scaled by the masses, the inertias are added as they are.
    void McdCombineMassProperties(FLOAT* OutMass, const FLOAT* TM1, const FLOAT* Inertia1, FLOAT Mass1, const FLOAT* TM2,
        const FLOAT* Inertia2, FLOAT Mass2, FLOAT* OutTM, FLOAT* OutInertia)
    {
        // pc (engine 0x105afdc0): x is divided by the mass unrounded, y and z by the rounded one
        const DOUBLE Mass = static_cast<DOUBLE>(Mass1) + Mass2;
        for (INT i = 0; i < 16; i++)
            OutTM[i] = (i % 5) == 0 ? 1.f : 0.f;
        *OutMass = static_cast<FLOAT>(Mass);
        for (INT i = 12; i < 15; i++)
            OutTM[i] = static_cast<FLOAT>((McdMul(Mass1, TM1[i]) + McdMul(Mass2, TM2[i])) / (i == 12 ? Mass : *OutMass));

        // each inertia turned by its transform's rotation
        FLOAT Rotation[9], Rotated1[9], Rotated2[9];
        for (INT i = 0; i < 3; i++)
            for (INT j = 0; j < 3; j++)
                Rotation[i * 3 + j] = TM1[j * 4 + i];
        McdRotateInertia(Rotation, Inertia1, Rotated1);
        for (INT i = 0; i < 3; i++)
            for (INT j = 0; j < 3; j++)
                Rotation[i * 3 + j] = TM2[j * 4 + i];
        McdRotateInertia(Rotation, Inertia2, Rotated2);

        // the square of each offset's cross product matrix, scaled by the mass. the pc has the first one inlined, and
        // there x's square goes through a float.
        const auto Offset = [OutTM](const FLOAT* TM, FLOAT ElementMass, UBOOL RoundX, FLOAT* Out)
        {
            FLOAT D[3];
            for (INT i = 0; i < 3; i++)
                D[i] = OutTM[12 + i] - TM[12 + i];
            const DOUBLE XX = RoundX ? static_cast<FLOAT>(McdMul(D[0], D[0])) : McdMul(D[0], D[0]);
            const DOUBLE YY = McdMul(D[1], D[1]), ZZ = McdMul(D[2], D[2]);
            Out[0] = static_cast<FLOAT>(-ZZ - YY);
            Out[4] = static_cast<FLOAT>(-XX - ZZ);
            Out[8] = static_cast<FLOAT>(-XX - YY);
            Out[1] = Out[3] = D[0] * D[1];
            Out[2] = Out[6] = D[0] * D[2];
            Out[5] = Out[7] = D[1] * D[2];
            for (INT i = 0; i < 9; i++)
                Out[i] *= ElementMass;
        };
        FLOAT Offset1[9], Offset2[9];
        Offset(TM1, Mass1, 1, Offset1);
        Offset(TM2, Mass2, 0, Offset2);
        // rounded at each step
        for (INT i = 0; i < 9; i++)
        {
            const FLOAT Sum = Rotated2[i] + Rotated1[i];
            const FLOAT Less = Sum - Offset1[i];
            OutInertia[i] = Less - Offset2[i];
        }
    }

    // 0x0018a040. each element's mass is its share of the total, so the result is for a unit mass.
    SWORD McdAggregateGetMassProperties(void* GeometryPtr, void* TMPtr, void* InertiaPtr, void* MassPtr)
    {
        const McdAggregate* Aggregate = static_cast<McdAggregate*>(GeometryPtr);
        FLOAT* TM = static_cast<FLOAT*>(TMPtr);
        FLOAT* Inertia = static_cast<FLOAT*>(InertiaPtr);
        FLOAT* Mass = static_cast<FLOAT*>(MassPtr);
        *Mass = 0.f;
        McdPrimitiveMassSetup(TM, Inertia);

        FLOAT ElementTM[16], ElementInertia[9], ElementMass;
        for (INT i = 0; i < Aggregate->UsedCount; i++)
        {
            McdGeometryGetMassProperties(Aggregate->Elements[i].Geometry, ElementTM, ElementInertia, &ElementMass);
            *Mass += ElementMass;
        }

        const FLOAT InvMass = 1.f / *Mass;
        FLOAT Share = 0.f;
        for (INT i = 0; i < Aggregate->UsedCount; i++)
        {
            FLOAT LocalTM[16];
            for (INT j = 0; j < 16; j++)
                LocalTM[j] = (j % 5) == 0 ? 1.f : 0.f;
            McdGeometryGetMassProperties(Aggregate->Elements[i].Geometry, LocalTM, ElementInertia, &ElementMass);
            MeMatrix4MultiplyMatrix(ElementTM, LocalTM, Aggregate->Elements[i].TM);

            FLOAT NewTM[16], NewInertia[9];
            McdCombineMassProperties(&Share, TM, Inertia, Share, ElementTM, ElementInertia, ElementMass * InvMass, NewTM,
                NewInertia);
            memcpy(TM, NewTM, sizeof(NewTM));
            memcpy(Inertia, NewInertia, sizeof(NewInertia));
        }

        // the upper triangle copied from the lower one
        Inertia[2] = Inertia[6];
        Inertia[1] = Inertia[3];
        Inertia[7] = Inertia[5];
        return 0;
    }

    // 0x0018a810. counts up to the number of elements in use, so a removed element's empty slot is drawn as a null
    // geometry and the last ones are skipped.
    void McdAggregateDebugDraw(void* GeometryPtr, void* TMPtr, void* Color)
    {
        McdAggregate* Aggregate = static_cast<McdAggregate*>(GeometryPtr);
        if ((Aggregate->Base.TypeId & 0xff) != 8)
            return;
        for (INT i = 0; i < Aggregate->UsedCount; i++)
        {
            McdGeometry* Geometry = i < Aggregate->ElementCount ? Aggregate->Elements[i].Geometry : nullptr;
            const FLOAT* ElementTM = i < Aggregate->ElementCount ? Aggregate->Elements[i].TM : nullptr;
            FLOAT TM[16];
            MeMatrix4MultiplyMatrix(TM, ElementTM, static_cast<FLOAT*>(TMPtr));
            McdGeometryDebugDraw(Geometry, TM, Color);
        }
    }

    // 0x0018adb0. the sphyl's axis is the transform's z.
    void McdSphylGetAABB(void* InstancePtr, void* FinalTM, void*)
    {
        McdGeometryInstance* Instance = static_cast<McdGeometryInstance*>(InstancePtr);
        const McdSphyl* Sphyl = reinterpret_cast<McdSphyl*>(Instance->Geometry);
        McdPrimitiveGetAABB(Instance, static_cast<FLOAT*>(FinalTM), [Sphyl](const FLOAT* TM, DOUBLE* E) {
            for (INT i = 0; i < 3; i++)
                E[i] = McdMul(fabsf(TM[8 + i]), Sphyl->HalfHeight) + Sphyl->Radius;
            E[2] = static_cast<FLOAT>(E[2]);
        });
    }

    // 0x0018af30
    void McdSphylGetBSphere(void* Geometry, void* Center, void* Radius)
    {
        FLOAT* C = static_cast<FLOAT*>(Center);
        C[2] = 0.f;
        C[1] = 0.f;
        C[0] = 0.f;
        const McdSphyl* Sphyl = static_cast<McdSphyl*>(Geometry);
        *static_cast<FLOAT*>(Radius) = Sphyl->HalfHeight + Sphyl->Radius;
    }

    // 0x0018af60. the end sphere's point furthest along Dir, or the middle one's when Dir is across the axis.
    void McdSphylMaximumPoint(void* InstancePtr, void* DirPtr, void* OutPtr)
    {
        McdGeometryInstance* Instance = static_cast<McdGeometryInstance*>(InstancePtr);
        const McdSphyl* Sphyl = reinterpret_cast<McdSphyl*>(Instance->Geometry);
        const FLOAT* TM = Instance->TM;
        const FLOAT* Dir = static_cast<FLOAT*>(DirPtr);
        FLOAT* Out = static_cast<FLOAT*>(OutPtr);
        Out[0] = TM[12];
        Out[1] = TM[13];
        Out[2] = TM[14];
        // pc (engine 0x105b5940): the sums are in double precision
        const DOUBLE Along = static_cast<DOUBLE>(Dir[1]) * TM[9] + static_cast<DOUBLE>(Dir[2]) * TM[10] + static_cast<DOUBLE>(Dir[0]) * TM[8];
        if (Along > 1e-4f || Along < -1e-4f)
        {
            const DOUBLE End = Along > 1e-4f ? Sphyl->HalfHeight : -Sphyl->HalfHeight;
            for (INT i = 0; i < 3; i++)
                Out[i] = static_cast<FLOAT>(End * TM[8 + i] + Out[i]);
        }
        for (INT i = 0; i < 3; i++)
            Out[i] = static_cast<FLOAT>(static_cast<DOUBLE>(Sphyl->Radius) * Dir[i] + Out[i]);
    }

    // 0x0018b010. taken as a cylinder whose height also covers part of the end caps.
    SWORD McdSphylGetMassProperties(void* GeometryPtr, void* TMPtr, void* InertiaPtr, void* MassPtr)
    {
        const McdSphyl* Sphyl = static_cast<McdSphyl*>(GeometryPtr);
        FLOAT* Inertia = static_cast<FLOAT*>(InertiaPtr);
        McdPrimitiveMassSetup(static_cast<FLOAT*>(TMPtr), Inertia);
        const double Radius = Sphyl->Radius;
        const double Height = (Radius * 0.67082f + Sphyl->HalfHeight) * 2.0;
        const double RadiusSq = Radius * Radius;
        Inertia[0] = Inertia[4] = static_cast<FLOAT>(Height * Height * (1.0 / 12.0) + RadiusSq * 0.25);
        Inertia[8] = static_cast<FLOAT>(RadiusSq * 0.5);
        *static_cast<FLOAT*>(MassPtr) = static_cast<FLOAT>(Height * Radius * Radius * 3.1415927f);
        return 0;
    }

    // 0x0018b530
    void McdConvexMeshDestroy(void* Geometry)
    {
        McdConvexHullFree(&static_cast<McdConvexMesh*>(Geometry)->Hull);
        McdGeometryDestroyDefault(Geometry);
    }

    // 0x0018b550. the box around the mesh under TM, from its furthest vertex along and against each world axis.
    void McdConvexMeshTransformBox(const McdConvexMesh* Mesh, const FLOAT* TM, FLOAT* Min, FLOAT* Max)
    {
        for (INT i = 0; i < 3; i++)
        {
            FLOAT Axis[3] = { TM[i], TM[4 + i], TM[8 + i] };
            INT Vertex;
            Max[i] = McdConvexMeshSupport(Mesh, Axis, 0, FLT_MAX, &Vertex);
            for (INT k = 0; k < 3; k++)
                Axis[k] *= -1.f;
            Min[i] = McdConvexMeshSupport(Mesh, Axis, 0, FLT_MAX, &Vertex);
        }
        for (INT i = 0; i < 3; i++)
        {
            // pc (engine 0x105cc240): in double precision
            Min[i] = static_cast<FLOAT>(static_cast<DOUBLE>(TM[12 + i]) - Min[i] - Mesh->Fatness);
            Max[i] = static_cast<FLOAT>(static_cast<DOUBLE>(TM[12 + i]) + Mesh->Fatness + Max[i]);
        }
    }

    // 0x0018b660
    void McdConvexMeshGetAABB(void* InstancePtr, void* FinalTM, void*)
    {
        McdGeometryInstance* Instance = static_cast<McdGeometryInstance*>(InstancePtr);
        const McdConvexMesh* Mesh = reinterpret_cast<McdConvexMesh*>(Instance->Geometry);
        McdConvexMeshTransformBox(Mesh, Instance->TM, Instance->Min, Instance->Max);
        if (!FinalTM)
            return;
        FLOAT Min[3], Max[3];
        McdConvexMeshTransformBox(Mesh, static_cast<FLOAT*>(FinalTM), Min, Max);
        for (INT i = 0; i < 3; i++)
        {
            Instance->Min[i] = Instance->Min[i] < Min[i] ? Instance->Min[i] : Min[i];
            Instance->Max[i] = Instance->Max[i] > Max[i] ? Instance->Max[i] : Max[i];
        }
    }

}

// 0x0018b760
void McdConvexMeshGetBSphere(void* Geometry, void* Center, void* Radius)
{
    const McdConvexMesh* Mesh = static_cast<McdConvexMesh*>(Geometry);
    FLOAT* C = static_cast<FLOAT*>(Center);
    C[0] = Mesh->BoundCenter[0];
    C[1] = Mesh->BoundCenter[1];
    C[2] = Mesh->BoundCenter[2];
    *static_cast<FLOAT*>(Radius) = Mesh->BoundRadius;
}

namespace
{
    // 0x0018b790
    void McdConvexMeshMaximumPoint(void* Instance, void* Dir, void* Out)
    {
        McdConvexMeshSupportPoint(static_cast<McdGeometryInstance*>(Instance), static_cast<FLOAT*>(Dir), static_cast<FLOAT*>(Out));
    }

    // 0x00196a20
    void McdTriangleListDestroy(void* Geometry)
    {
        if (Geometry)
            McdGeometryDestroyDefault(Geometry);
    }

    // the list's box moved by TM, as a box along the axes
    void McdTriangleListTransformBox(const McdTriangleList* List, const FLOAT* TM, FLOAT* Min, FLOAT* Max)
    {
        for (INT i = 0; i < 3; i++)
        {
            // pc (engine 0x105b5d40): the centre's y and z and the extent's z are rounded before the box is made
            DOUBLE Extent = McdMul(fabsf(TM[8 + i]), List->Extent[2]) + McdMul(fabsf(TM[4 + i]), List->Extent[1]) + McdMul(fabsf(TM[i]), List->Extent[0]);
            DOUBLE Center = McdMul(TM[i], List->Center[0]) + McdMul(List->Center[2], TM[8 + i]) + McdMul(List->Center[1], TM[4 + i]) + TM[12 + i];
            if (i == 2)
                Extent = static_cast<FLOAT>(Extent);
            if (i != 0)
                Center = static_cast<FLOAT>(Center);
            Min[i] = static_cast<FLOAT>(Center - Extent);
            Max[i] = static_cast<FLOAT>(Center + Extent);
        }
    }

    // 0x00196a40. with FinalTM the box also covers where the list ends up.
    void McdTriangleListGetAABB(void* InstancePtr, void* FinalTM, void*)
    {
        McdGeometryInstance* Instance = static_cast<McdGeometryInstance*>(InstancePtr);
        const McdTriangleList* List = reinterpret_cast<McdTriangleList*>(Instance->Geometry);
        McdTriangleListTransformBox(List, Instance->TM, Instance->Min, Instance->Max);
        if (!FinalTM)
            return;
        FLOAT Min[3], Max[3];
        McdTriangleListTransformBox(List, static_cast<FLOAT*>(FinalTM), Min, Max);
        for (INT i = 0; i < 3; i++)
        {
            Instance->Min[i] = Instance->Min[i] < Min[i] ? Instance->Min[i] : Min[i];
            Instance->Max[i] = Max[i] < Instance->Max[i] ? Instance->Max[i] : Max[i];
        }
    }

    // 0x00196d00. the sphere through the corners of the list's box.
    void McdTriangleListGetBSphere(void* Geometry, void* Center, void* Radius)
    {
        const McdTriangleList* List = static_cast<McdTriangleList*>(Geometry);
        FLOAT* C = static_cast<FLOAT*>(Center);
        C[0] = List->Center[0];
        C[1] = List->Center[1];
        C[2] = List->Center[2];
        *static_cast<FLOAT*>(Radius) = static_cast<FLOAT>(sqrt(McdMul(List->Extent[0], List->Extent[0]) + McdMul(List->Extent[1], List->Extent[1])
            + McdMul(List->Extent[2], List->Extent[2])));
    }

    // 0x004322c0. cleared once the warning below has been given.
    UBOOL GTriangleListMaximumPointWarn = 1;

    // 0x00196d50
    void McdTriangleListMaximumPoint(void*, void*, void*)
    {
        if (GTriangleListMaximumPointWarn)
            MeWarning(0, "McdTriangleListMaximumPoint: Don't know how to get maximum point!");
        GTriangleListMaximumPointWarn = 0;
    }

    // 0x004322c4. cleared once the warning below has been given.
    UBOOL GTriangleListMassWarn = 1;

    // 0x00196d80
    SWORD McdTriangleListGetMassProperties(void*, void*, void*, void*)
    {
        if (GTriangleListMassWarn)
            MeWarning(0, "McdTriangleListGetMassProperties: Don't know how to get mass props!");
        GTriangleListMassWarn = 0;
        return 0;
    }

    // 0x004322c8
    UBOOL GWarnTriangleListDebugDraw = 1;

    // 0x00196dd0
    void McdTriangleListDebugDraw(void*, void*, void*)
    {
        if (GWarnTriangleListDebugDraw)
            MeWarning(0, "McdTriangleListDebugDraw: Don't know how to draw a TriangleList!");
        GWarnTriangleListDebugDraw = 0;
    }

    // 0x001b3110. the centre of mass from the volume integrals, and the inertia of a unit mass about it.
    SWORD McdConvexMeshGetMassProperties(void* GeometryPtr, void* TMPtr, void* InertiaPtr, void* MassPtr)
    {
        FLOAT* TM = static_cast<FLOAT*>(TMPtr);
        FLOAT* J = static_cast<FLOAT*>(InertiaPtr);
        FLOAT Moments[3], Second[3], Products[3];
        const FLOAT Volume = McdConvexHullVolumeIntegrals(&static_cast<McdConvexMesh*>(GeometryPtr)->Hull, Moments, Second, Products);
        *static_cast<FLOAT*>(MassPtr) = Volume;
        // pc (engine 0x105cc6e0): the inverse and xx's sum stay unrounded
        const DOUBLE Inv = 1. / Volume;
        for (INT i = 0; i < 16; i++)
            TM[i] = i % 5 == 0 ? 1.f : 0.f;
        for (INT i = 0; i < 3; i++)
            TM[12 + i] = static_cast<FLOAT>(Moments[i] * Inv);
        const FLOAT* R = &TM[12];
        const DOUBLE Sum0 = (static_cast<DOUBLE>(Second[2]) + Second[1]) * Inv;
        const FLOAT Sum1 = static_cast<FLOAT>((static_cast<DOUBLE>(Second[0]) + Second[2]) * Inv);
        const FLOAT Sum2 = static_cast<FLOAT>((static_cast<DOUBLE>(Second[0]) + Second[1]) * Inv);
        J[0] = static_cast<FLOAT>(Sum0 - (McdMul(R[1], R[1]) + McdMul(R[2], R[2])));
        J[4] = static_cast<FLOAT>(Sum1 - (McdMul(R[0], R[0]) + McdMul(R[2], R[2])));
        J[8] = static_cast<FLOAT>(Sum2 - (McdMul(R[0], R[0]) + McdMul(R[1], R[1])));
        J[1] = J[3] = static_cast<FLOAT>(McdMul(R[0], R[1]) + static_cast<FLOAT>(-(Products[0] * Inv)));
        J[5] = J[7] = static_cast<FLOAT>(McdMul(R[1], R[2]) + static_cast<FLOAT>(-(Products[1] * Inv)));
        J[2] = J[6] = static_cast<FLOAT>(McdMul(R[0], R[2]) + static_cast<FLOAT>(-(Products[2] * Inv)));
        return 0;
    }

    // the plane's half space (behind its z axis) as a box: only a plane along an axis gets a bound, on that axis
    // (inlined in McdPlaneGetAABB)
    void McdPlaneBox(const FLOAT* TM, FLOAT* Min, FLOAT* Max)
    {
        for (INT i = 0; i < 3; i++)
        {
            Min[i] = -FLT_MAX;
            Max[i] = FLT_MAX;
        }
        for (INT i = 0; i < 3; i++)
        {
            if (TM[8 + i] > 0.99999952f)
            {
                Max[i] = TM[12 + i];
                return;
            }
            if (TM[8 + i] < -0.99999952f)
            {
                Min[i] = TM[12 + i];
                return;
            }
        }
    }

    // 0x001b3840. with FinalTM the box also covers where the plane ends up.
    void McdPlaneGetAABB(void* InstancePtr, void* FinalTM, void*)
    {
        McdGeometryInstance* Instance = static_cast<McdGeometryInstance*>(InstancePtr);
        McdPlaneBox(Instance->TM, Instance->Min, Instance->Max);
        if (!FinalTM)
            return;
        FLOAT Min[3];
        FLOAT Max[3];
        McdPlaneBox(static_cast<FLOAT*>(FinalTM), Min, Max);
        for (INT i = 0; i < 3; i++)
        {
            Instance->Min[i] = Instance->Min[i] < Min[i] ? Instance->Min[i] : Min[i];
            Instance->Max[i] = Max[i] < Instance->Max[i] ? Instance->Max[i] : Max[i];
        }
    }

    // 0x001b3a70
    void McdPlaneGetBSphere(void*, void* Center, void* Radius)
    {
        FLOAT* C = static_cast<FLOAT*>(Center);
        C[2] = 0.f;
        C[1] = 0.f;
        C[0] = 0.f;
        *static_cast<FLOAT*>(Radius) = FLT_MAX;
    }

    // 0x001b3a90. the plane's origin when Dir points along its normal, otherwise Dir times FLT_MAX.
    void McdPlaneMaximumPoint(void* InstancePtr, void* DirPtr, void* OutPtr)
    {
        const FLOAT* TM = static_cast<McdGeometryInstance*>(InstancePtr)->TM;
        const FLOAT* Dir = static_cast<FLOAT*>(DirPtr);
        FLOAT* Out = static_cast<FLOAT*>(OutPtr);
        if (Dir[0] * TM[8] + TM[10] * Dir[2] + TM[9] * Dir[1] >= 0.99999952f)
        {
            Out[0] = TM[12];
            Out[1] = TM[13];
            Out[2] = TM[14];
            return;
        }
        const FLOAT Y = Dir[1] * FLT_MAX;
        const FLOAT Z = Dir[2] * FLT_MAX;
        Out[0] = Dir[0] * FLT_MAX;
        Out[1] = Y;
        Out[2] = Z;
    }

    // 0x001b3b10. an identity transform and inertia, and no mass written.
    SWORD McdPlaneGetMassProperties(void*, void* TMPtr, void* InertiaPtr, void*)
    {
        FLOAT* Inertia = static_cast<FLOAT*>(InertiaPtr);
        FLOAT* TM = static_cast<FLOAT*>(TMPtr);
        for (INT i = 0; i < 9; i++)
            Inertia[i] = (i % 4) == 0 ? 1.f : 0.f;
        for (INT i = 0; i < 16; i++)
            TM[i] = (i % 5) == 0 ? 1.f : 0.f;
        return 0;
    }

    // 0x004329b4
    UBOOL GWarnPlaneDebugDraw = 1;

    // 0x001b3c20
    void McdPlaneDebugDraw(void*, void*, void*)
    {
        if (GWarnPlaneDebugDraw)
            MeWarning(0, "McdPlaneDebugDraw: Don't know how to draw a plane!");
        GWarnPlaneDebugDraw = 0;
    }

    // 0x001b1440. name invented. whether the two instances' boxes overlap.
    UBOOL McdGeometryInstanceBoxesOverlap(const McdGeometryInstance* A, const McdGeometryInstance* B)
    {
        return A->Min[0] < B->Max[0] && B->Min[0] < A->Max[0] && A->Min[1] < B->Max[1] && B->Min[1] < A->Max[1]
            && A->Min[2] < B->Max[2] && B->Min[2] < A->Max[2];
    }

    // 0x0018a350. the aggregate (model 1) tested element by element against model 2 through a copy of the model.
    // only Touch reaches the caller: the contacts go to a buffer of its own and the count stays 0. the Xbox leaves the
    // rest of the copied pair and result unset (zeroed here), and sums each test's normal times its contact count
    // without using it.
    INT McdAggregateIntersect(McdModelPair* Pair, McdIntersectResult* Result)
    {
        McdGeometryInstance* Instance1 = &Pair->Model1->Instance;
        McdAggregate* Aggregate = reinterpret_cast<McdAggregate*>(Instance1->Geometry);
        Result->Touch = 0;
        Result->ContactCount = 0;
        McdModel Model = *Pair->Model1;
        McdModelPair ElementPair = {};
        ElementPair.Model1 = &Model;
        ElementPair.Model2 = Pair->Model2;
        ElementPair.Request = Pair->Request;
        McdIntersectResult ElementResult = {};
        ElementResult.Pair = &ElementPair;
        McdGeometryInstance* Instance2 = &Pair->Model2->Instance;
        McdGeometryInstance* Child = Instance1->Child;
        McdContact Contacts[400];
        INT Count = 0;
        FLOAT TM[16];
        for (INT i = 0; i < Aggregate->ElementCount; i++, Child = Child->Next)
        {
            if (!Aggregate->Elements[i].Geometry || !McdGeometryInstanceBoxesOverlap(Instance2, Child))
                continue;
            Model.Instance = *Child;
            if (!Model.Instance.TM)
            {
                Model.Instance.TM = TM;
                MeMatrix4MultiplyMatrix(TM, Aggregate->Elements[i].TM, Instance1->TM);
            }
            ElementResult.Contacts = &Contacts[Count];
            ElementResult.ContactMaxCount = 400 - Count;
            ElementResult.Touch = 0;
            McdHello(&ElementPair);
            McdIntersect(&ElementPair, &ElementResult);
            McdGoodbye(&ElementPair);
            if (!ElementResult.Touch)
                continue;
            Result->Touch = 1;
            // triangle lists and aggregates name their own elements
            const INT Type = McdModelGetGeometryType(&Model);
            const UBOOL SetElement = Type != 6 && Type != 8;
            McdContact* C = ElementResult.Contacts;
            if (ElementPair.Model2 == Pair->Model2)
            {
                if (SetElement)
                    for (INT j = 0; j < ElementResult.ContactCount; j++)
                        C[j].Element1 = Child;
            }
            else
            {
                // hello swapped the models
                for (INT k = 0; k < 3; k++)
                    ElementResult.Normal[k] *= -1.f;
                for (INT j = 0; j < ElementResult.ContactCount; j++)
                {
                    for (INT k = 0; k < 3; k++)
                        C[j].Normal[k] *= -1.f;
                    C[j].Element2 = C[j].Element1;
                    if (SetElement)
                        C[j].Element1 = Child;
                }
            }
            Count += ElementResult.ContactCount;
        }
        return Result->Touch;
    }

    // 0x0018a640. the nearest hit over the elements, each tested through a copy of the model. the result names the
    // aggregate's model.
    INT McdAggregateLineSegIntersect(McdModel* Model, const FLOAT* P0, const FLOAT* P1, McdLineSegResult* Result)
    {
        McdAggregate* Aggregate = reinterpret_cast<McdAggregate*>(McdModelGetGeometry(Model));
        McdGeometryInstance* Instance = &Model->Instance;
        McdModelGetTransformPtr(Model);
        Result->Distance = FLT_MAX;
        McdModel Element = *Model;
        McdGeometryInstance* Child = Instance->Child;
        FLOAT TM[16];
        for (INT i = 0; i < Aggregate->ElementCount; i++, Child = Child->Next)
        {
            if (!Aggregate->Elements[i].Geometry)
                continue;
            Element.Instance = *Child;
            if (!Element.Instance.TM)
            {
                Element.Instance.TM = TM;
                MeMatrix4MultiplyMatrix(TM, Aggregate->Elements[i].TM, Instance->TM);
            }
            // the tests leave the normal, and the capsule's the distance, unset when the segment starts inside
            McdLineSegResult Hit = {};
            if (McdLineSegIntersect(&Element, P0, P1, &Hit) && Hit.Distance < Result->Distance)
            {
                for (INT k = 0; k < 3; k++)
                {
                    Result->Normal[k] = Hit.Normal[k];
                    Result->Position[k] = Hit.Position[k];
                }
                Result->Model = Model;
                Result->Distance = Hit.Distance;
            }
        }
        return Result->Distance != FLT_MAX;
    }

    // 0x001b5810. the segment clipped against each face plane. a start inside reports where it leaves, through the
    // exit face, and only when that is within the segment.
    INT McdConvexMeshLineSegIntersect(McdModel* Model, const FLOAT* P0, const FLOAT* P1, McdLineSegResult* Result)
    {
        McdConvexMesh* Mesh = reinterpret_cast<McdConvexMesh*>(McdModelGetGeometry(Model));
        const FLOAT* TM = McdModelGetTransformPtr(Model);
        // pc (engine 0x105cf2b0): in double precision, each value rounded where it is stored
        FLOAT L0[3];
        FLOAT L1[3];
        McdInverseTransformPoint(TM, P0, L0);
        const DOUBLE EndZ = McdInverseTransformPoint(TM, P1, L1);
        FLOAT D[3] = { L1[0] - L0[0], L1[1] - L0[1], static_cast<FLOAT>(EndZ - L0[2]) };
        const DOUBLE Root = sqrt(McdVector3Dot(D, D));
        const FLOAT Length = static_cast<FLOAT>(Root);
        if (Root != 0.0)
        {
            const DOUBLE Inv = 1.0 / Length;
            for (INT i = 0; i < 3; i++)
                D[i] = static_cast<FLOAT>(D[i] * Inv);
        }
        const McdConvexHull* Hull = &Mesh->Hull;
        FLOAT Exit = Length;
        FLOAT Enter = -1e20f;
        INT EnterFace = 0;
        INT ExitFace = 0;
        for (INT i = 0; i < Hull->NumFaces; i++)
        {
            const FLOAT* N = Hull->Faces[i].Normal;
            const FLOAT* V = McdConvexHullGetFaceVertex(Hull, i, 0);
            const FLOAT Denom = static_cast<FLOAT>(McdVector3DotSecondLast(D, N));
            const DOUBLE Num = McdVector3DotSecondLast(L0, N) - McdVector3Dot(V, N);
            if (Enter > Exit)
                return 0;
            if (fabsf(Denom) < 1e-6f)
            {
                // parallel: outside this face misses
                if (Num > 0.0)
                    return 0;
                continue;
            }
            const DOUBLE T = -(Num / Denom);
            if (Denom < 0.f)
            {
                if (T > Exit)
                    return 0;
                if (T > Enter)
                {
                    Enter = static_cast<FLOAT>(T);
                    EnterFace = i;
                }
            }
            else
            {
                if (T < 0.0)
                    return 0;
                if (T < Exit)
                {
                    Exit = static_cast<FLOAT>(T);
                    ExitFace = i;
                }
            }
        }
        INT Face = EnterFace;
        FLOAT T = Enter;
        if (!(Enter >= 0.f))
        {
            if (!(Exit < Length))
                return 0;
            Face = ExitFace;
            T = Exit;
        }
        const DOUBLE S = static_cast<DOUBLE>(T) / Length;
        for (INT i = 0; i < 3; i++)
            Result->Position[i] = static_cast<FLOAT>((P1[i] - P0[i]) * S) + P0[i];
        Result->Distance = T;
        McdTransformVectorUp(TM, Hull->Faces[Face].Normal, Result->Normal);
        Result->Model = Model;
        return 1;
    }

    // 0x001b7e00. the capsule (model 1) against the plane's z axis: a contact under the capsule's lower end, and a
    // second along its axis when it lies nearly flat (both ends) or leans into the plane.
    INT McdSphylPlaneIntersect(McdModelPair* Pair, McdIntersectResult* Result)
    {
        const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
        const FLOAT Padding1 = McdModelGetPadding(Pair->Model1);
        const FLOAT Padding = McdModelGetPadding(Pair->Model2) + Padding1;
        McdSphyl* Sphyl = reinterpret_cast<McdSphyl*>(McdModelGetGeometry(Pair->Model1));
        McdModelGetGeometry(Pair->Model2);
        Result->ContactCount = 0;
        Result->Touch = 0;
        const FLOAT* Axis = TM1 + 8;
        const FLOAT* N = TM2 + 8;
        FLOAT Length = 0.f;
        // pc (engine 0x105b6390): the sums are in double precision, and x is not rounded on the way
        const FLOAT D = static_cast<FLOAT>(McdVector3Dot(Axis, N));
        // the end nearer the plane
        FLOAT H;
        if (D < -0.001f)
        {
            H = Sphyl->HalfHeight;
        }
        else
        {
            H = -Sphyl->HalfHeight;
            if (D < 0.001f)
                Length = Sphyl->HalfHeight + Sphyl->HalfHeight;
        }
        const DOUBLE EndX = McdMul(H, Axis[0]) + TM1[12];
        const FLOAT EndY = static_cast<FLOAT>(McdMul(H, Axis[1]) + TM1[13]);
        const FLOAT EndZ = static_cast<FLOAT>(McdMul(H, Axis[2]) + TM1[14]);
        const DOUBLE Apart = (static_cast<DOUBLE>(EndZ) - TM2[14]) * N[2] + (static_cast<DOUBLE>(EndY) - TM2[13]) * N[1]
            + (EndX - TM2[12]) * N[0] - Sphyl->Radius;
        const FLOAT Separation = static_cast<FLOAT>(Apart);
        if (!(Apart < Padding))
            return Result->Touch;
        const DOUBLE Down = -static_cast<DOUBLE>(Sphyl->Radius) - Separation;
        const FLOAT DownKept = static_cast<FLOAT>(Down);
        FLOAT Position[3];
        Position[0] = static_cast<FLOAT>(Down * N[0] + EndX);
        Position[1] = static_cast<FLOAT>(McdMul(DownKept, N[1]) + EndY);
        Position[2] = static_cast<FLOAT>(McdMul(DownKept, N[2]) + EndZ);
        Result->Normal[0] = Result->Normal[1] = Result->Normal[2] = 0.f;
        McdResultAddContact(Position, N, Separation, 3, 2, Axis, Length, nullptr, Result);
        if (Length != 0.f)
            return Result->Touch;
        // how far the capsule's middle sinks below its radius, then where along the axis the second contact goes
        const FLOAT Sink = static_cast<FLOAT>(Sphyl->Radius - (McdVector3Dot(TM1 + 12, N) - McdVector3Dot(TM2 + 12, N)));
        const FLOAT EndT = D > 0.f ? -Sphyl->HalfHeight : Sphyl->HalfHeight;
        DOUBLE T;
        if (D == 0.00025f)
            T = D;
        else
        {
            const DOUBLE Reach = D > 0.00025f ? McdMul(D, Sphyl->HalfHeight) : -McdMul(D, Sphyl->HalfHeight);
            if (Reach <= Sink)
                T = Sphyl->HalfHeight;
            else if (McdMul(D, Sphyl->Radius) * D <= Sink - McdMul(EndT, D))
                T = static_cast<DOUBLE>(Sink) / D;
            else
                T = EndT;
        }
        if (T == EndT)
            return Result->Touch;
        const FLOAT Back = -Sphyl->Radius;
        Position[0] = static_cast<FLOAT>(T * Axis[0] + (McdMul(Back, N[0]) + TM1[12]));
        Position[1] = static_cast<FLOAT>(T * Axis[1] + static_cast<FLOAT>(McdMul(Back, N[1]) + TM1[13]));
        Position[2] = static_cast<FLOAT>(T * Axis[2] + static_cast<FLOAT>(McdMul(Back, N[2]) + TM1[14]));
        Result->Normal[0] = Result->Normal[1] = Result->Normal[2] = 0.f;
        McdResultAddContact(Position, N, Separation, 3, 2, nullptr, 0.f, nullptr, Result);
        return Result->Touch;
    }

    // the polynomial P[0] + P[1] x + ... + P[Degree] x^Degree at X (inlined on the xbox)
    DOUBLE McdPolynomialValue(const FLOAT* P, INT Degree, FLOAT X)
    {
        DOUBLE Value = P[Degree];
        for (INT k = Degree; k != 0;)
            Value = Value * X + P[--k];
        return Value;
    }

    // 0x001e7160. name invented. a root of P between X0 and X1, where it has values F0 and F1 of opposite signs.
    // Newton steps on its derivative while they stay inside the bracket, secant steps otherwise; at most 23.
    // pc (engine 0x105c64c0, where it is inlined): F1 is rounded only once the first step is taken
    FLOAT McdPolynomialRefineRoot(FLOAT X0, FLOAT X1, FLOAT F0, DOUBLE FirstF1, INT Degree, const FLOAT* P,
        const FLOAT* Derivative)
    {
        FLOAT X = static_cast<FLOAT>((X0 * FirstF1 - McdMul(X1, F0)) / (FirstF1 - F0));
        FLOAT F1 = static_cast<FLOAT>(FirstF1);
        for (INT Steps = 23;;)
        {
            const DOUBLE F = McdPolynomialValue(P, Degree, X);
            if (F0 * F < 0.)
            {
                X1 = X;
                F1 = static_cast<FLOAT>(F);
            }
            else if (F1 * F < 0.)
            {
                X0 = X;
                F0 = static_cast<FLOAT>(F);
            }
            else
                return X;
            const DOUBLE G = McdPolynomialValue(Derivative, Degree - 1, X);
            const UBOOL Rising = G > 0.;
            DOUBLE Next;
            if (((static_cast<DOUBLE>(X) - X0) * G - F > 0.) == Rising && ((static_cast<DOUBLE>(X1) - X) * G + F > 0.) == Rising)
                Next = X - F / G;
            else
                Next = (McdMul(X0, F1) - McdMul(X1, F0)) / (static_cast<DOUBLE>(F1) - F0);
            const DOUBLE Step = Next - X;
            X = static_cast<FLOAT>(Next);
            if (Next * Next * 1.44e-14f > Step * Step || --Steps == 0)
                return X;
        }
    }

    // 0x001e72d0. name invented. the roots in Lo..Hi of the polynomial Coeffs[0] + Coeffs[1] x + ..., found from
    // the roots of each derivative in turn, which bracket the next one's. the derivatives are written after the
    // coefficients, so Coeffs needs room for (Degree + 1) * Degree values. returns the count.
    INT McdPolynomialRoots(FLOAT* Roots, FLOAT Lo, FLOAT Hi, INT Degree, FLOAT* Coeffs)
    {
        if (Degree == 0)
            return 0;
        while (Coeffs[Degree] == 0.f)
            if (--Degree == 0)
                return 0;
        FLOAT* P = Coeffs;
        for (INT k = 1; k <= Degree - 1; k++)
        {
            FLOAT* Next = P + Degree + 1;
            for (INT j = 0; j <= Degree - k; j++)
                Next[j] = static_cast<FLOAT>(j + 1) * P[j + 1];
            P = Next;
        }
        INT Count = 0;
        const DOUBLE Linear = -(static_cast<DOUBLE>(P[0]) / P[1]);
        if (Linear >= Lo && Linear <= Hi)
        {
            Roots[0] = static_cast<FLOAT>(Linear);
            Count = 1;
        }
        for (INT d = 2; d <= Degree; d++)
        {
            const FLOAT* Derivative = P;
            P -= Degree + 1;
            FLOAT PrevX = Lo;
            FLOAT PrevF = static_cast<FLOAT>(McdPolynomialValue(P, d, Lo));
            INT NewCount = 0;
            for (INT c = 0; c < Count; c++)
            {
                const FLOAT X = Roots[c];
                const DOUBLE F = McdPolynomialValue(P, d, X);
                if (F == 0.)
                    Roots[NewCount++] = X;
                else if (PrevF * F < 0.)
                    Roots[NewCount++] = McdPolynomialRefineRoot(PrevX, X, PrevF, F, d, P, Derivative);
                PrevX = X;
                PrevF = static_cast<FLOAT>(F);
            }
            const DOUBLE F = McdPolynomialValue(P, d, Hi);
            if (PrevF * F < 0.)
                Roots[NewCount++] = McdPolynomialRefineRoot(PrevX, Hi, PrevF, F, d, P, Derivative);
            Count = NewCount;
        }
        return Count;
    }

    // 0x001b92e0. the capsule (model 1) against the cylinder (model 2), in the cylinder's frame. walks the capsule's
    // axis up from its lower end through the points where it enters or leaves the cylinder's slab (flag 1) and its
    // endless tube (flag 2), and stops at the first piece with a nearest point. one contact, given a Length along the
    // axis when the axis runs inside.
    INT McdSphylCylinderIntersect(McdModelPair* Pair, McdIntersectResult* Result)
    {
        const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
        const FLOAT Padding1 = McdModelGetPadding(Pair->Model1);
        const FLOAT Padding = McdModelGetPadding(Pair->Model2) + Padding1;
        McdSphyl* Sphyl = reinterpret_cast<McdSphyl*>(McdModelGetGeometry(Pair->Model1));
        McdCylinder* Cylinder = reinterpret_cast<McdCylinder*>(McdModelGetGeometry(Pair->Model2));
        Result->ContactCount = 0;
        Result->Touch = 0;
        const FLOAT* Axis = TM1 + 8;
        // the capsule's axis and centre in the cylinder's frame
        FLOAT A[3];
        FLOAT C[3];
        for (INT i = 0; i < 3; i++)
            A[i] = static_cast<FLOAT>(i == 0 ? McdVector3DotSecondLast(Axis, TM2) : McdVector3Dot(Axis, TM2 + i * 4));
        const DOUBLE D[3] = { static_cast<DOUBLE>(TM1[12]) - TM2[12], static_cast<DOUBLE>(TM1[13]) - TM2[13],
            static_cast<DOUBLE>(TM1[14]) - TM2[14] };
        C[0] = static_cast<FLOAT>(D[2] * TM2[2] + D[1] * TM2[1] + D[0] * TM2[0]);
        C[1] = static_cast<FLOAT>(D[0] * TM2[4] + D[2] * TM2[6] + D[1] * TM2[5]);
        C[2] = static_cast<FLOAT>(D[0] * TM2[8] + D[2] * TM2[10] + D[1] * TM2[9]);
        const INT Sign = A[2] < 0.f ? -1 : 1;
        const FLOAT H = Sphyl->HalfHeight;
        const FLOAT R = Cylinder->Radius;
        // the lower end
        FLOAT P[3];
        for (INT i = 0; i < 3; i++)
            P[i] = static_cast<FLOAT>(McdMul(A[i], -H) + C[i]);
        // where the axis enters and leaves the slab, enters and leaves the tube, and never
        FLOAT T[5];
        const FLOAT AbsZ = fabsf(A[2]);
        if (AbsZ > 0.00025f)
        {
            const DOUBLE Inverse = 1. / A[2];
            const DOUBLE S = static_cast<DOUBLE>(Sign) * Cylinder->HalfHeight;
            T[0] = static_cast<FLOAT>((-S - C[2]) * Inverse);
            T[1] = static_cast<FLOAT>((S - C[2]) * Inverse);
        }
        else
        {
            T[0] = -FLT_MAX;
            T[1] = FLT_MAX;
        }
        // the nearest height in the slab
        INT Flags = 0;
        FLOAT Zc;
        if (P[2] < -Cylinder->HalfHeight)
            Zc = -Cylinder->HalfHeight;
        else if (P[2] > Cylinder->HalfHeight)
            Zc = Cylinder->HalfHeight;
        else
        {
            Zc = 0.f;
            Flags = 1;
        }
        const FLOAT AySquared = A[1] * A[1];
        const FLOAT L2 = static_cast<FLOAT>(McdMul(A[0], A[0]) + AySquared);
        const DOUBLE R2 = McdMul(R, R);
        // the axis against the centre, across the cylinder
        const DOUBLE B = McdMul(C[1], A[1]) + McdMul(C[0], A[0]);
        T[2] = FLT_MAX;
        T[3] = FLT_MAX;
        if (L2 > 6.25e-8f)
        {
            const DOUBLE Disc = B * B - ((McdMul(C[1], C[1]) + McdMul(C[0], C[0])) - R2) * L2;
            if (Disc >= 0.)
            {
                const DOUBLE Root = sqrt(Disc);
                const DOUBLE Inverse = 1. / L2;
                T[2] = static_cast<FLOAT>(-((Root + B) * Inverse));
                T[3] = static_cast<FLOAT>(-((B - Root) * Inverse));
            }
        }
        if (R2 >= McdMul(P[1], P[1]) + McdMul(P[0], P[0]))
            Flags |= 2;
        // the four events in order, each pair already in order
        INT Order[5];
        const INT First = T[0] > T[2] ? 2 : 0;
        const INT Other = 2 - First;
        Order[0] = First;
        const UBOOL Swap1 = T[First + 1] > T[Other];
        Order[1] = Swap1 ? Other : First + 1;
        const INT Middle = Swap1 ? First + 1 : Other;
        const UBOOL Swap2 = T[Middle] > T[Other + 1];
        Order[2] = Swap2 ? Other + 1 : Middle;
        Order[3] = Swap2 ? Middle : Other + 1;
        Order[4] = 4;
        T[4] = FLT_MAX;
        // the first event past the lower end that matches the flags
        const FLOAT Start = -H - 0.00025f;
        INT i = 0;
        for (; i < 4; i++)
        {
            const INT E = Order[i];
            if (T[E] >= Start && ((Flags & (((E & 2) != 0) + 1)) != 0) == (E & 1))
                break;
        }
        FLOAT N[3] = { 0.f, 0.f, 0.f };
        const auto Clamp = [H](DOUBLE X) -> DOUBLE {
            const DOUBLE Z = X < H ? X : H;
            return Z < -H ? -H : Z;
        };
        // pc (engine 0x105b7ac0): the point on the tube's side out from X, Y as P, and the gap from it as N. the length's
        // inverse is a float for the second component only.
        const auto OutToSide = [&](DOUBLE X, DOUBLE Y) {
            const FLOAT Kept[2] = { static_cast<FLOAT>(X), static_cast<FLOAT>(Y) };
            const DOUBLE Squared = McdMul(Kept[0], Kept[0]) + McdMul(Kept[1], Kept[1]);
            DOUBLE Dx = 1.;
            DOUBLE Dy = 0.;
            if (Squared > 0.)
            {
                const DOUBLE Inverse = 1. / sqrt(Squared);
                Dx = Inverse * X;
                Dy = static_cast<FLOAT>(Inverse) * Y;
            }
            P[0] = static_cast<FLOAT>(R * Dx);
            P[1] = static_cast<FLOAT>(R * Dy);
            N[0] = static_cast<FLOAT>(X - P[0]);
            N[1] = static_cast<FLOAT>(Y - P[1]);
        };
        // the same for the point at X along the axis, whose third component is returned
        const auto SidePoint = [&](DOUBLE X) -> DOUBLE {
            OutToSide(static_cast<FLOAT>(A[0] * X + C[0]), static_cast<FLOAT>(A[1] * X + C[1]));
            return X * A[2] + C[2];
        };
        const auto AxisAt = [&](FLOAT X, INT k) {
            return McdMul(X, A[k]) + C[k];
        };
        INT Dims2 = 0;
        FLOAT Length = 0.f;
        FLOAT Current = -H;
        for (; i < 5; i++)
        {
            const INT E = Order[i];
            const FLOAT TE = T[E];
            if (Flags & 2)
            {
                if (Flags & 1)
                {
                    // inside both: the axis itself
                    for (INT k = 0; k < 3; k++)
                        P[k] = static_cast<FLOAT>(AxisAt(Current, k));
                    Length = (TE < H ? TE : H) - Current;
                    goto Found;
                }
                // in the tube beyond an end: the end face
                if (AbsZ < 0.00025f)
                {
                    N[0] = 0.f;
                    N[1] = 0.f;
                    N[2] = C[2] - Zc;
                    P[0] = static_cast<FLOAT>(AxisAt(Current, 0));
                    P[1] = static_cast<FLOAT>(AxisAt(Current, 1));
                    P[2] = static_cast<FLOAT>(AxisAt(Current, 2)) - N[2];
                    Length = (TE < H ? TE : H) - Current;
                    Dims2 = 2;
                    goto Found;
                }
                const UBOOL Leaving = McdMul(Zc, A[2]) > 0.;
                if (Leaving || H < TE)
                {
                    const FLOAT X = Leaving ? Current : H;
                    P[2] = Zc;
                    N[0] = 0.f;
                    N[1] = 0.f;
                    Dims2 = 2;
                    P[0] = static_cast<FLOAT>(AxisAt(X, 0));
                    P[1] = static_cast<FLOAT>(AxisAt(X, 1));
                    N[2] = static_cast<FLOAT>(AxisAt(X, 2)) - Zc;
                    goto Found;
                }
            }
            else if (Flags != 0)
            {
                // in the slab outside the tube: the side
                const DOUBLE S = 1. - McdMul(A[2], A[2]);
                if (S > 0.00025f)
                {
                    const DOUBLE CzAz = McdMul(C[2], A[2]);
                    const DOUBLE Z = Clamp((CzAz - (B + CzAz)) * (1. / S));
                    if (Z < static_cast<DOUBLE>(TE) - 0.00025f)
                    {
                        P[2] = static_cast<FLOAT>(SidePoint(Z));
                        N[2] = 0.f;
                        Dims2 = 3;
                        goto Found;
                    }
                }
                else
                {
                    OutToSide(AxisAt(Current, 0), AxisAt(Current, 1));
                    N[2] = 0.f;
                    P[2] = static_cast<FLOAT>(AxisAt(Current, 2));
                    Length = (TE < H ? TE : H) - Current;
                    Dims2 = 3;
                    goto Found;
                }
            }
            else
            {
                // outside both: the rim
                DOUBLE Z;
                if (AbsZ <= 0.00025f)
                {
                    DOUBLE X = -(B + McdMul(C[2], A[2]));
                    if (!(X < TE))
                        X = TE;
                    Z = Clamp(X);
                }
                else if (L2 <= 6.25e-8f)
                    Z = Clamp((static_cast<DOUBLE>(Cylinder->HalfHeight) - C[2]) * A[2]);
                else
                {
                    // the axis points whose squared distance to the rim circle is stationary
                    const DOUBLE Q = (static_cast<DOUBLE>(C[2]) - Zc) * A[2] + B;
                    const DOUBLE Cxy = McdMul(C[1], C[1]) + McdMul(C[0], C[0]);
                    const FLOAT QL2 = static_cast<FLOAT>(Q * L2);
                    FLOAT Coeffs[20];
                    Coeffs[0] = static_cast<FLOAT>(Cxy * Q * Q - B * B * R2);
                    Coeffs[1] = static_cast<FLOAT>(((Q * B + Cxy) * Q - B * R2 * L2) * 2.);
                    Coeffs[2] = static_cast<FLOAT>(((B * 4. + QL2) * Q + Cxy) - R2 * L2 * L2);
                    Coeffs[3] = static_cast<FLOAT>((QL2 + B) * 2.);
                    Coeffs[4] = L2;
                    const FLOAT End = TE < H ? TE : H;
                    FLOAT Roots[6];
                    INT Count = McdPolynomialRoots(Roots, Current - 0.00025f, End + 0.00025f, 4, Coeffs);
                    Roots[Count] = End;
                    Roots[Count + 1] = Current;
                    INT Best = Count;
                    FLOAT BestDistance = FLT_MAX;
                    Count += 2;
                    for (INT j = 0; j < Count; j++)
                    {
                        const FLOAT X = Roots[j];
                        const DOUBLE Px = AxisAt(X, 0);
                        const DOUBLE Py = AxisAt(X, 1);
                        const DOUBLE Across = sqrt(Py * Py + Px * Px) - R;
                        const DOUBLE Up = static_cast<DOUBLE>(static_cast<FLOAT>(AxisAt(X, 2))) - Zc;
                        const DOUBLE Distance = Across * Across + Up * Up;
                        if (Distance < BestDistance)
                        {
                            BestDistance = static_cast<FLOAT>(Distance);
                            Best = j;
                        }
                    }
                    Z = Clamp(Roots[Best]);
                }
                if (Z < static_cast<DOUBLE>(TE) - 0.00025f)
                {
                    N[2] = static_cast<FLOAT>(SidePoint(Z) - Zc);
                    P[2] = Zc;
                    Dims2 = 1;
                    goto Found;
                }
            }
            // on to the next piece
            Current = TE;
            const INT Region = E >> 1;
            if (E & 1)
            {
                Flags &= ~(1 << Region);
                if (Region == 0)
                    Zc = static_cast<FLOAT>(Sign) * Cylinder->HalfHeight;
            }
            else
            {
                Flags |= 1 << Region;
                if (Region == 0)
                    Zc = 0.f;
            }
        }
        return Result->Touch;
    Found:
        DOUBLE Distance;
        const DOUBLE LengthSquared = McdVector3Dot(N, N);
        if (LengthSquared > 6.25e-8f)
        {
            const DOUBLE Inverse = 1. / sqrt(LengthSquared);
            for (INT k = 0; k < 3; k++)
                N[k] = static_cast<FLOAT>(N[k] * Inverse);
            Distance = LengthSquared * Inverse;
        }
        else
        {
            // the axis is inside: out through the nearer end, or through the side across the axis (or towards the
            // centre, or along x) when that is shallower
            N[2] = 1.f;
            Distance = fabsf(C[2]) - (McdMul(AbsZ, H) + Cylinder->HalfHeight);
            if (!(C[2] > 0.f))
                N[2] = -1.f;
            FLOAT Ux = A[1];
            FLOAT Uy = -A[0];
            DOUBLE S = McdMul(Uy, Uy) + AySquared;
            if (!(S >= 6.25e-8f))
            {
                Ux = C[0];
                Uy = C[1];
                S = McdMul(C[1], C[1]) + McdMul(C[0], C[0]);
                if (!(S >= 6.25e-8f))
                {
                    Ux = 1.f;
                    Uy = 0.f;
                    S = 1.;
                }
            }
            const DOUBLE Inverse = 1. / sqrt(S);
            Ux = static_cast<FLOAT>(Inverse * Ux);
            Uy = static_cast<FLOAT>(Inverse) * Uy;
            const FLOAT Uz = static_cast<FLOAT>(Inverse) * 0.f;
            const DOUBLE F = McdMul(Uy, C[1]) + McdMul(Ux, C[0]) + McdMul(Uz, C[2]);
            const DOUBLE Side = fabs(F) - R;
            if (Side > Distance)
            {
                Distance = static_cast<FLOAT>(Side);
                N[0] = Ux;
                N[1] = Uy;
                N[2] = Uz;
                if (F < 0.)
                {
                    N[0] = Ux * -1.f;
                    N[1] = Uy * -1.f;
                    N[2] = Uz * -1.f;
                }
            }
        }
        const DOUBLE Separation = Distance - Sphyl->Radius;
        if (Separation < Padding)
        {
            Result->Normal[0] = Result->Normal[1] = Result->Normal[2] = 0.f;
            McdResultAddContact(P, N, static_cast<FLOAT>(Separation), 3, Dims2, Axis, Length, TM2, Result);
        }
        return Result->Touch;
    }

    // 0x001e6a60. name invented. stores Lo or Hi in Out and returns true when Numerator / Denominator falls
    // below or above them.
    UBOOL McdClampParameter(FLOAT* Out, FLOAT Numerator, FLOAT Denominator, FLOAT Lo, FLOAT Hi)
    {
        if (static_cast<DOUBLE>(Denominator) * Lo > Numerator)
        {
            *Out = Lo;
            return 1;
        }
        if (static_cast<DOUBLE>(Denominator) * Hi < Numerator)
        {
            *Out = Hi;
            return 1;
        }
        return 0;
    }

}

// 0x001e6b00. name invented. the closest points of the segments P1 + s * D1 (D1 a unit vector, s in Lo1..Hi1)
// and P2 + t * D2 (t in Lo2..Hi2). for parallel segments it returns false, with the length of s the two share
// in Overlap.
UBOOL McdSegmentSegmentClosest(const FLOAT* P1, const FLOAT* D1, FLOAT Lo1, FLOAT Hi1, const FLOAT* P2,
    const FLOAT* D2, FLOAT Lo2, FLOAT Hi2, FLOAT* S, FLOAT* T, FLOAT* Overlap)
{
    // pc (engine 0x10623b50): the sums are rounded to floats only when they are kept
    const DOUBLE Delta[3] = { static_cast<DOUBLE>(P2[0]) - P1[0], static_cast<DOUBLE>(P2[1]) - P1[1], static_cast<DOUBLE>(P2[2]) - P1[2] };
    const FLOAT B = static_cast<FLOAT>(static_cast<DOUBLE>(D2[0]) * D2[0] + static_cast<DOUBLE>(D2[1]) * D2[1] + static_cast<DOUBLE>(D2[2]) * D2[2]);
    const DOUBLE DotSum = static_cast<DOUBLE>(D2[2]) * D1[2] + static_cast<DOUBLE>(D2[1]) * D1[1] + static_cast<DOUBLE>(D2[0]) * D1[0];
    const FLOAT Dot = static_cast<FLOAT>(DotSum);
    const FLOAT Det = static_cast<FLOAT>(B - DotSum * Dot);
    const FLOAT DA = static_cast<FLOAT>(Delta[0] * D1[0] + Delta[2] * D1[2] + Delta[1] * D1[1]);
    const FLOAT DB = static_cast<FLOAT>(Delta[2] * D2[2] + Delta[1] * D2[1] + Delta[0] * D2[0]);
    const auto Clamp1 = [Lo1, Hi1](DOUBLE X) {
        const DOUBLE Low = X < Hi1 ? X : Hi1;
        return static_cast<FLOAT>(Low < Lo1 ? Lo1 : Low);
    };
    if (static_cast<DOUBLE>(B) * 0.00025f < Det)
    {
        const FLOAT Num1 = static_cast<FLOAT>(static_cast<DOUBLE>(DA) * B - static_cast<DOUBLE>(DB) * Dot);
        FLOAT Clamped;
        if (static_cast<DOUBLE>(Det) * Lo1 > Num1)
            Clamped = Lo1;
        else if (static_cast<DOUBLE>(Det) * Hi1 < Num1)
            Clamped = Hi1;
        else
        {
            const FLOAT Num2 = static_cast<FLOAT>(static_cast<DOUBLE>(DA) * Dot - DB);
            if (McdClampParameter(T, Num2, Det, Lo2, Hi2))
                *S = Clamp1(static_cast<DOUBLE>(Dot) * *T + DA);
            else
            {
                const DOUBLE Inverse = 1. / Det;
                *S = static_cast<FLOAT>(Num1 * Inverse);
                *T = static_cast<FLOAT>(Inverse * Num2);
            }
            *Overlap = 0.f;
            return 1;
        }
        *S = Clamped;
        const FLOAT Num2 = static_cast<FLOAT>(static_cast<DOUBLE>(Dot) * *S - DB);
        if (McdClampParameter(T, Num2, B, Lo2, Hi2))
            *S = Clamp1(static_cast<DOUBLE>(Dot) * *T + DA);
        else
            *T = Num2 / B;
        *Overlap = 0.f;
        return 1;
    }
    const FLOAT Near = Dot > 0.f ? Lo2 : Hi2;
    const FLOAT Far = Dot > 0.f ? Hi2 : Lo2;
    const FLOAT NearS = static_cast<FLOAT>(static_cast<DOUBLE>(Near) * Dot + DA);
    const DOUBLE FarSum = static_cast<DOUBLE>(Dot) * Far + DA;
    const FLOAT FarS = static_cast<FLOAT>(FarSum);
    if (FarSum <= Lo1)
    {
        *S = Lo1;
        *Overlap = 0.f;
        *T = Far;
        return 0;
    }
    if (NearS >= Hi1)
    {
        *S = Hi1;
        *T = Near;
        *Overlap = 0.f;
        return 0;
    }
    *S = Lo1 < NearS ? NearS : Lo1;
    const FLOAT End = Hi1 < FarS ? Hi1 : FarS;
    *Overlap = End - *S;
    *T = static_cast<FLOAT>((static_cast<DOUBLE>(Dot) * *S - DB) / B);
    return 0;
}

// 0x001b6dc0. name invented. adds a contact to the result, and a second one Length along Direction when both
// are given. Position and Normal go through TM when it is given; Direction is used as it is.
void McdResultAddContact(const FLOAT* Position, const FLOAT* Normal, FLOAT Separation, INT Dims1, INT Dims2,
    const FLOAT* Direction, FLOAT Length, const FLOAT* TM, McdIntersectResult* Result)
{
    Result->Touch = 1;
    const _WORD Dims = static_cast<_WORD>((Dims2 << 8) | Dims1);
    FLOAT N[3];
    DOUBLE X;
    if (TM)
    {
        // pc (engine 0x105b6180): the sums are in double precision, and x goes into the result's sum unrounded
        X = static_cast<DOUBLE>(TM[8]) * Normal[2] + static_cast<DOUBLE>(TM[4]) * Normal[1] + static_cast<DOUBLE>(TM[0]) * Normal[0];
        N[0] = static_cast<FLOAT>(X);
        for (INT i = 1; i < 3; i++)
            N[i] = static_cast<FLOAT>(static_cast<DOUBLE>(TM[8 + i]) * Normal[2] + static_cast<DOUBLE>(TM[4 + i]) * Normal[1]
                + static_cast<DOUBLE>(TM[i]) * Normal[0]);
    }
    else
    {
        X = N[0] = Normal[0];
        N[1] = Normal[1];
        N[2] = Normal[2];
    }
    Result->Normal[0] = static_cast<FLOAT>(X + Result->Normal[0]);
    Result->Normal[1] += N[1];
    Result->Normal[2] += N[2];
    if (Result->ContactCount >= Result->ContactMaxCount)
        return;
    McdContact* Contact = &Result->Contacts[Result->ContactCount];
    if (TM)
        McdTransformPoint(TM, Position, Contact->Position);
    else
    {
        Contact->Position[0] = Position[0];
        Contact->Position[1] = Position[1];
        Contact->Position[2] = Position[2];
    }
    Contact->Normal[0] = N[0];
    Contact->Normal[1] = N[1];
    Contact->Normal[2] = N[2];
    Contact->Separation = Separation;
    Contact->Dims = Dims;
    Result->ContactCount++;
    if (Length == 0.f || !Direction || Result->ContactCount >= Result->ContactMaxCount)
        return;
    McdContact* Second = Contact + 1;
    for (INT i = 0; i < 3; i++)
        Second->Position[i] = static_cast<FLOAT>(static_cast<DOUBLE>(Length) * Direction[i] + Contact->Position[i]);
    Second->Normal[0] = Contact->Normal[0];
    Second->Normal[1] = Contact->Normal[1];
    Second->Normal[2] = Contact->Normal[2];
    Second->Separation = Separation;
    Second->Dims = Dims;
    Result->ContactCount++;
}

namespace
{
    // 0x001e6ab0. name invented. clamps Value into Lo..Hi through Out; true when it had to.
    // pc (engine 0x10623f00): the lower end is compared before Value is rounded
    UBOOL McdClampValue(FLOAT* Out, DOUBLE Value, FLOAT Lo, FLOAT Hi)
    {
        if (Value < Lo)
        {
            *Out = Lo;
            return 1;
        }
        *Out = static_cast<FLOAT>(Value);
        if (Hi < *Out)
        {
            *Out = Hi;
            return 1;
        }
        return 0;
    }

    // 0x001e6e50. name invented. McdSegmentSegmentClosest for two unit directions.
    UBOOL McdUnitSegmentSegmentClosest(const FLOAT* P1, const FLOAT* D1, FLOAT Lo1, FLOAT Hi1, const FLOAT* P2,
        const FLOAT* D2, FLOAT Lo2, FLOAT Hi2, FLOAT* S, FLOAT* T, FLOAT* Overlap)
    {
        // pc (engine 0x10623f00): the sums are rounded to floats only when they are kept
        const DOUBLE Delta[3] = { static_cast<DOUBLE>(P2[0]) - P1[0], static_cast<DOUBLE>(P2[1]) - P1[1], static_cast<DOUBLE>(P2[2]) - P1[2] };
        const DOUBLE DotSum = McdVector3Dot(D1, D2);
        const FLOAT Dot = static_cast<FLOAT>(DotSum);
        const FLOAT Det = static_cast<FLOAT>(1. - DotSum * Dot);
        const FLOAT DA = static_cast<FLOAT>(Delta[2] * D1[2] + Delta[1] * D1[1] + Delta[0] * D1[0]);
        const FLOAT DB = static_cast<FLOAT>(Delta[1] * D2[1] + Delta[0] * D2[0] + Delta[2] * D2[2]);
        const auto Clamp1 = [Lo1, Hi1](DOUBLE X) {
            const DOUBLE Low = X < Hi1 ? X : Hi1;
            return static_cast<FLOAT>(Low < Lo1 ? Lo1 : Low);
        };
        if (Det > 0.00025f)
        {
            const FLOAT Num1 = static_cast<FLOAT>(DA - McdMul(DB, Dot));
            FLOAT Clamped;
            if (McdMul(Det, Lo1) > Num1)
                Clamped = Lo1;
            else if (McdMul(Det, Hi1) < Num1)
                Clamped = Hi1;
            else
            {
                const FLOAT Num2 = static_cast<FLOAT>(McdMul(DA, Dot) - DB);
                if (McdClampParameter(T, Num2, Det, Lo2, Hi2))
                    *S = Clamp1(McdMul(Dot, *T) + DA);
                else
                {
                    const DOUBLE Inverse = 1. / Det;
                    *S = static_cast<FLOAT>(Num1 * Inverse);
                    *T = static_cast<FLOAT>(Inverse * Num2);
                }
                *Overlap = 0.f;
                return 1;
            }
            *S = Clamped;
            if (McdClampValue(T, McdMul(Dot, *S) - DB, Lo2, Hi2))
                *S = Clamp1(McdMul(Dot, *T) + DA);
            *Overlap = 0.f;
            return 1;
        }
        const FLOAT Near = Dot > 0.f ? Lo2 : Hi2;
        const FLOAT Far = Dot > 0.f ? Hi2 : Lo2;
        const FLOAT NearS = static_cast<FLOAT>(McdMul(Near, Dot) + DA);
        const DOUBLE FarSum = McdMul(Dot, Far) + DA;
        const FLOAT FarS = static_cast<FLOAT>(FarSum);
        if (FarSum <= Lo1)
        {
            *S = Lo1;
            *Overlap = 0.f;
            *T = Far;
            return 0;
        }
        if (!(NearS < Hi1))
        {
            *S = Hi1;
            *Overlap = 0.f;
            *T = Near;
            return 0;
        }
        *S = Lo1 < NearS ? NearS : Lo1;
        const FLOAT End = Hi1 < FarS ? Hi1 : FarS;
        *Overlap = End - *S;
        *T = static_cast<FLOAT>(McdMul(Dot, *S) - DB);
        return 0;
    }

    // name invented. V's length squared where the pc still has z, unrounded, when it squares it: one factor is not a float
    DOUBLE McdVector3SquaredZ(const FLOAT* V, DOUBLE Z)
    {
        return Z * V[2] + McdMul(V[1], V[1]) + McdMul(V[0], V[0]);
    }

    // 0x001bb720. name invented. Out = A x B.
    void McdVector3Cross(FLOAT* Out, const FLOAT* A, const FLOAT* B)
    {
        const FLOAT X = static_cast<FLOAT>(McdMul(B[2], A[1]) - McdMul(A[2], B[1]));
        const FLOAT Y = static_cast<FLOAT>(McdMul(A[2], B[0]) - McdMul(A[0], B[2]));
        const FLOAT Z = static_cast<FLOAT>(McdMul(A[0], B[1]) - McdMul(B[0], A[1]));
        Out[0] = X;
        Out[1] = Y;
        Out[2] = Z;
    }

    // 0x001b6cd0. name invented. the axis V is shortest along. pc (engine 0x105b6710, 0x105b6b40): x's square is
    // compared unrounded, the others as floats.
    INT McdVector3MinIndex(const FLOAT* V)
    {
        const DOUBLE X = McdMul(V[0], V[0]);
        const FLOAT Y = V[1] * V[1];
        const FLOAT Z = V[2] * V[2];
        if (X <= Y && X <= Z)
            return 0;
        return Y <= Z ? 1 : 2;
    }

    // 0x001b6d30. name invented. the point of the segment Center + t * Axis (t in -HalfHeight..HalfHeight) nearest
    // to Point.
    void McdSegmentClosestPoint(const FLOAT* Center, const FLOAT* Axis, FLOAT HalfHeight, const FLOAT* Point, FLOAT* Out)
    {
        // pc (engine 0x105b6710): in double precision, from offsets kept as floats
        const FLOAT D[3] = { Point[0] - Center[0], Point[1] - Center[1], Point[2] - Center[2] };
        FLOAT T = static_cast<FLOAT>(McdVector3Dot(Axis, D));
        const FLOAT Low = T < HalfHeight ? T : HalfHeight;
        if (Low < -HalfHeight)
            T = -HalfHeight;
        else if (!(T < HalfHeight))
            T = HalfHeight;
        for (INT i = 0; i < 3; i++)
            Out[i] = static_cast<FLOAT>(McdMul(T, Axis[i]) + Center[i]);
    }

    // 0x001b8180. the sphere against the nearest point of the capsule's segment.
    INT McdSphylSphereIntersect(McdModelPair* Pair, McdIntersectResult* Result)
    {
        const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
        const FLOAT Padding1 = McdModelGetPadding(Pair->Model1);
        const FLOAT Padding2 = McdModelGetPadding(Pair->Model2);
        const McdSphyl* Sphyl = reinterpret_cast<McdSphyl*>(McdModelGetGeometry(Pair->Model1));
        const McdSphere* Sphere = reinterpret_cast<McdSphere*>(McdModelGetGeometry(Pair->Model2));
        const FLOAT Scale = Pair->Model1->Framework->Scale;
        Result->ContactCount = 0;
        Result->Touch = 0;
        const FLOAT* Axis = TM1 + 8;
        FLOAT Closest[3];
        McdSegmentClosestPoint(TM1 + 12, Axis, Sphyl->HalfHeight, TM2 + 12, Closest);
        // pc (engine 0x105b6710): in double precision, but the inverse length that scales the normal is a float
        const DOUBLE Z = static_cast<DOUBLE>(Closest[2]) - TM2[14];
        FLOAT Normal[3] = { Closest[0] - TM2[12], Closest[1] - TM2[13], static_cast<FLOAT>(Z) };
        DOUBLE Dist = McdVector3SquaredZ(Normal, Z);
        if (Dist <= McdMul(Scale, Scale) * 6.25e-8f)
        {
            // the centre is on the segment: any direction across the axis
            FLOAT E[3] = { 0.f, 0.f, 0.f };
            E[McdVector3MinIndex(Axis)] = 1.f;
            Normal[0] = E[2] * Axis[1] - E[1] * Axis[2];
            Normal[1] = E[0] * Axis[2] - E[2] * Axis[0];
            Normal[2] = E[1] * Axis[0] - E[0] * Axis[1];
            MeVector3Normalize(Normal);
            Dist = 0.;
        }
        else
        {
            const DOUBLE Inverse = 1. / sqrt(Dist);
            const FLOAT Kept = static_cast<FLOAT>(Inverse);
            Normal[0] *= Kept;
            Normal[1] *= Kept;
            Normal[2] *= Kept;
            Dist = Inverse * Dist;
        }
        const FLOAT Separation = static_cast<FLOAT>(Dist - (static_cast<DOUBLE>(Sphere->Radius) + Sphyl->Radius));
        const FLOAT Padding = Padding2 + Padding1;
        if (Separation < Padding)
        {
            const DOUBLE Offset = -static_cast<DOUBLE>(Sphyl->Radius) - Separation;
            FLOAT Position[3];
            for (INT i = 0; i < 3; i++)
                Position[i] = static_cast<FLOAT>(Normal[i] * Offset + Closest[i]);
            Result->Normal[0] = 0.f;
            Result->Normal[1] = 0.f;
            Result->Normal[2] = 0.f;
            McdResultAddContact(Position, Normal, Separation, 3, 3, Axis, 0.f, nullptr, Result);
        }
        return Result->Touch;
    }

    // 0x001b8420. the closest points of the two segments; parallel capsules that overlap get a second contact along
    // the first one's axis.
    INT McdSphylSphylIntersect(McdModelPair* Pair, McdIntersectResult* Result)
    {
        const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
        const FLOAT Padding = McdModelGetPadding(Pair->Model2) + McdModelGetPadding(Pair->Model1);
        const McdSphyl* Sphyl1 = reinterpret_cast<McdSphyl*>(McdModelGetGeometry(Pair->Model1));
        const McdSphyl* Sphyl2 = reinterpret_cast<McdSphyl*>(McdModelGetGeometry(Pair->Model2));
        Result->ContactCount = 0;
        Result->Touch = 0;
        const FLOAT* Axis1 = TM1 + 8;
        const FLOAT* Axis2 = TM2 + 8;
        FLOAT S, T, Overlap;
        const UBOOL Skew = McdUnitSegmentSegmentClosest(TM1 + 12, Axis1, -Sphyl1->HalfHeight, Sphyl1->HalfHeight, TM2 + 12,
            Axis2, -Sphyl2->HalfHeight, Sphyl2->HalfHeight, &S, &T, &Overlap);
        // pc (engine 0x105b6b40): in double precision; the first point's z is a float before the second is taken off
        FLOAT Point2[3];
        for (INT i = 0; i < 3; i++)
            Point2[i] = static_cast<FLOAT>(McdMul(T, Axis2[i]) + TM2[12 + i]);
        const DOUBLE Z = static_cast<DOUBLE>(static_cast<FLOAT>(McdMul(S, Axis1[2]) + TM1[14])) - Point2[2];
        FLOAT Normal[3] = {
            static_cast<FLOAT>(McdMul(S, Axis1[0]) + TM1[12] - Point2[0]),
            static_cast<FLOAT>(McdMul(S, Axis1[1]) + TM1[13] - Point2[1]),
            static_cast<FLOAT>(Z),
        };
        const DOUBLE DistSquared = McdVector3SquaredZ(Normal, Z);
        DOUBLE Dist;
        if (DistSquared <= 6.25e-8f)
        {
            // the segments touch: the normal is across both axes, or across the first and its least used world axis
            Dist = 0.;
            if (Skew)
                McdVector3Cross(Normal, Axis1, Axis2);
            else
            {
                FLOAT E[3] = { 0.f, 0.f, 0.f };
                E[McdVector3MinIndex(Axis1)] = 1.f;
                Normal[0] = E[2] * Axis1[1] - E[1] * Axis1[2];
                Normal[1] = E[0] * Axis1[2] - E[2] * Axis1[0];
                Normal[2] = E[1] * Axis1[0] - E[0] * Axis1[1];
            }
            MeVector3Normalize(Normal);
        }
        else
        {
            const DOUBLE Inverse = 1. / sqrt(DistSquared);
            const FLOAT Kept = static_cast<FLOAT>(Inverse);
            Dist = DistSquared * Inverse;
            Normal[0] *= Kept;
            Normal[1] *= Kept;
            Normal[2] *= Kept;
        }
        const DOUBLE Apart = Dist - (static_cast<DOUBLE>(Sphyl1->Radius) + Sphyl2->Radius);
        const FLOAT Separation = static_cast<FLOAT>(Apart);
        if (Apart < Padding)
        {
            FLOAT Position[3];
            for (INT i = 0; i < 3; i++)
                Position[i] = static_cast<FLOAT>(McdMul(Normal[i], Sphyl2->Radius) + Point2[i]);
            Result->Normal[0] = 0.f;
            Result->Normal[1] = 0.f;
            Result->Normal[2] = 0.f;
            McdResultAddContact(Position, Normal, Separation, 3, 3, Axis1, Overlap, nullptr, Result);
        }
        return Result->Touch;
    }

    // 0x001b8750. walks the capsule's segment through the box's regions, in the box's frame: the six slab planes
    // sorted along the segment split it into pieces that are each nearest to one box feature (a vertex, an edge, a
    // face or the inside). stops at the first piece with a closest point. a segment inside the box separates along
    // the face or axis cross that needs the least push.
    INT McdSphylBoxIntersect(McdModelPair* Pair, McdIntersectResult* Result)
    {
        const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
        const FLOAT Padding = McdModelGetPadding(Pair->Model1) + McdModelGetPadding(Pair->Model2);
        const McdSphyl* Sphyl = reinterpret_cast<McdSphyl*>(McdModelGetGeometry(Pair->Model1));
        const McdBox* Box = reinterpret_cast<McdBox*>(McdModelGetGeometry(Pair->Model2));
        Result->ContactCount = 0;
        Result->Touch = 0;
        const FLOAT* WorldAxis = TM1 + 8;
        const FLOAT* R = Box->Radii;
        const FLOAT HalfHeight = Sphyl->HalfHeight;

        // the capsule's axis and centre in the box's frame
        FLOAT A[3], C[3];
        const DOUBLE Delta[3] = { static_cast<DOUBLE>(TM1[12]) - TM2[12], static_cast<DOUBLE>(TM1[13]) - TM2[13],
            static_cast<DOUBLE>(TM1[14]) - TM2[14] };
        for (INT i = 0; i < 3; i++)
        {
            const FLOAT* Row = TM2 + i * 4;
            A[i] = static_cast<FLOAT>(i == 1 ? McdVector3DotSecondLast(WorldAxis, Row) : McdVector3Dot(WorldAxis, Row));
            C[i] = static_cast<FLOAT>(i == 0 ? Delta[2] * Row[2] + Delta[1] * Row[1] + Delta[0] * Row[0]
                                             : Delta[0] * Row[0] + Delta[2] * Row[2] + Delta[1] * Row[1]);
        }

        // each axis's slab as a range of t on the segment, and the feature nearest its start: coordinates outside a
        // slab are fixed at that side, the ones inside are free. with one free axis it is the edge's axis, with two
        // the face's.
        FLOAT Slab[7];
        FLOAT Feature[3];
        INT   FreeCount = 0;
        INT   FeatureAxis = 0;
        INT   NegativeAxes = 0;
        for (INT i = 0; i < 3; i++)
        {
            const FLOAT Start = static_cast<FLOAT>(McdMul(A[i], -HalfHeight) + C[i]);
            if (fabsf(A[i]) <= 0.00025f)
            {
                Slab[i * 2] = -FLT_MAX;
                Slab[i * 2 + 1] = FLT_MAX;
            }
            else
            {
                const DOUBLE Inverse = 1. / A[i];
                Slab[i * 2] = static_cast<FLOAT>((-static_cast<DOUBLE>(R[i]) - C[i]) * Inverse);
                Slab[i * 2 + 1] = static_cast<FLOAT>((static_cast<DOUBLE>(R[i]) - C[i]) * Inverse);
                if (A[i] < 0.f)
                    NegativeAxes |= 1 << i;
            }
            if (-R[i] > Start)
                Feature[i] = -R[i];
            else if (Start > R[i])
                Feature[i] = R[i];
            else
            {
                FreeCount++;
                if (FreeCount == 1)
                    FeatureAxis = i;
                else if (FreeCount == 2)
                    FeatureAxis = 3 - i - FeatureAxis;
                Feature[i] = 0.f;
            }
        }

        // the planes in the order the segment crosses them (each axis's near side first), then an end marker. those
        // at or before the start are already accounted for.
        INT   Events[7];
        INT   Crossed = 0;
        INT   First = 0;
        FLOAT Previous = -FLT_MAX;
        for (INT k = 0; k < 6; k++)
        {
            const INT Sides = Crossed ^ NegativeAxes;
            FLOAT Best = FLT_MAX;
            INT   BestEvent = 0;
            for (INT i = 2; i >= 0; i--)
            {
                const INT Event = ((Sides >> i) & 1) + i * 2;
                if (!(Best < Slab[Event]) && !(Slab[Event] < Previous))
                {
                    Best = Slab[Event];
                    BestEvent = Event;
                }
            }
            Previous = Best;
            Events[k] = BestEvent;
            Crossed ^= 1 << (BestEvent >> 1);
            if (Best <= -HalfHeight)
                First++;
        }
        Events[6] = 6;
        Slab[6] = FLT_MAX;

        FLOAT T = -HalfHeight;
        FLOAT Normal[3] = { 0.f, 0.f, 0.f };
        INT   Dims = 0;
        FLOAT Length = 0.f;
        // pc (engine 0x105b6f20): the point on the segment is not rounded before a coordinate of the feature is taken from
        // it, but for some of the coordinates. what that leaves is part of the normal, so it is kept as it is there.
        const auto PointAt = [&](DOUBLE At, DOUBLE* Out) {
            Out[0] = A[0] * At + C[0];
            Out[1] = A[1] * At + C[1];
            Out[2] = A[2] * At + C[2];
        };
        const auto ClampT = [HalfHeight](DOUBLE X) -> DOUBLE {
            const DOUBLE Low = X < HalfHeight ? X : HalfHeight;
            if (Low < -HalfHeight)
                return -HalfHeight;
            return Low;
        };
        // the edge's nearest point to Normal, a point on the segment, and what is left between them
        const auto FromEdge = [&] {
            Feature[FeatureAxis] = Normal[FeatureAxis];
            Normal[0] -= Feature[0];
            Normal[1] -= Feature[1];
            Normal[2] -= Feature[2];
            Normal[FeatureAxis] = 0.f;
            Dims = 1;
        };
        UBOOL bFound = 0;
        for (INT k = First; k < 7; k++)
        {
            const INT Event = Events[k];
            const FLOAT Diff[3] = { C[0] - Feature[0], C[1] - Feature[1], C[2] - Feature[2] };
            DOUBLE Point[3];
            if (!(FreeCount & 2))
            {
                const DOUBLE Along = McdVector3DotSecondLast(Diff, A);
                if (FreeCount == 0)
                {
                    // a vertex: the nearest point of the line to it
                    const DOUBLE At = ClampT(-Along);
                    if (At < static_cast<DOUBLE>(Slab[Event]) - 0.00025f)
                    {
                        Dims = 0;
                        PointAt(At, Point);
                        Normal[0] = static_cast<FLOAT>(Point[0]) - Feature[0];
                        Normal[1] = static_cast<FLOAT>(Point[1]) - Feature[1];
                        Normal[2] = static_cast<FLOAT>(Point[2] - Feature[2]);
                        bFound = 1;
                    }
                }
                else
                {
                    // an edge: the nearest points of the two lines, or the whole piece when they are parallel
                    const DOUBLE Det = 1. - McdMul(A[FeatureAxis], A[FeatureAxis]);
                    if (Det <= 0.00025f)
                    {
                        PointAt(T, Point);
                        for (INT i = 0; i < 3; i++)
                            Normal[i] = static_cast<FLOAT>(Point[i]);
                        FromEdge();
                        Length = (Slab[Event] < HalfHeight ? Slab[Event] : HalfHeight) - T;
                        bFound = 1;
                    }
                    else
                    {
                        const DOUBLE At = ClampT((McdMul(Diff[FeatureAxis], A[FeatureAxis]) - Along) * (1. / Det));
                        if (At < static_cast<DOUBLE>(Slab[Event]) - 0.00025f)
                        {
                            PointAt(At, Point);
                            for (INT i = 0; i < 3; i++)
                                Normal[i] = static_cast<FLOAT>(Point[i]);
                            FromEdge();
                            bFound = 1;
                        }
                    }
                }
            }
            else if (!(FreeCount & 1))
            {
                // a face: parallel, moving away (nearest here), or moving closer (nearest at the end of the segment
                // when it ends before the next plane)
                const DOUBLE Toward = McdMul(Feature[FeatureAxis], A[FeatureAxis]);
                if (fabs(Toward) < 0.00025f)
                {
                    Normal[0] = Normal[1] = Normal[2] = 0.f;
                    Normal[FeatureAxis] = C[FeatureAxis] - Feature[FeatureAxis];
                    PointAt(T, Point);
                    Feature[0] = static_cast<FLOAT>(Point[0] - Normal[0]);
                    Feature[1] = static_cast<FLOAT>(Point[1] - Normal[1]);
                    Feature[2] = static_cast<FLOAT>(Point[2]) - Normal[2];
                    Dims = 2;
                    Length = (Slab[Event] < HalfHeight ? Slab[Event] : HalfHeight) - T;
                    bFound = 1;
                }
                else if (Toward > 0. || HalfHeight < Slab[Event])
                {
                    PointAt(Toward > 0. ? T : HalfHeight, Point);
                    const FLOAT Fixed = Feature[FeatureAxis];
                    for (INT i = 0; i < 3; i++)
                    {
                        Feature[i] = static_cast<FLOAT>(Point[i]);
                        // the third is rounded for the one end, the others for the other
                        if ((i == 2) == (Toward > 0.))
                            Point[i] = Feature[i];
                    }
                    Feature[FeatureAxis] = Fixed;
                    for (INT i = 0; i < 3; i++)
                        Normal[i] = static_cast<FLOAT>(Point[i] - Feature[i]);
                    Dims = 2;
                    bFound = 1;
                }
            }
            else
            {
                // inside the box
                PointAt(T, Point);
                for (INT i = 0; i < 3; i++)
                    Feature[i] = static_cast<FLOAT>(Point[i]);
                Length = (Slab[Event] < HalfHeight ? Slab[Event] : HalfHeight) - T;
                bFound = 1;
            }
            if (bFound)
                break;

            // cross the plane: entering a slab frees its axis, leaving fixes it at that side
            T = Slab[Event];
            const INT Axis = Event >> 1;
            const INT Side = Event & 1;
            if (Side == ((NegativeAxes >> Axis) & 1))
            {
                FreeCount++;
                Feature[Axis] = 0.f;
                if (FreeCount == 1)
                    FeatureAxis = Axis;
                else if (FreeCount == 2)
                    FeatureAxis = 3 - Axis - FeatureAxis;
            }
            else
            {
                Feature[Axis] = (FLOAT)(Side * 2 - 1) * R[Axis];
                FreeCount--;
                if (FreeCount == 1)
                    FeatureAxis = 3 - Axis - FeatureAxis;
                else if (FreeCount == 2)
                    FeatureAxis = Axis;
            }
        }
        if (!bFound)
            return 0;

        DOUBLE Separation;
        const DOUBLE DistSquared = McdVector3Dot(Normal, Normal);
        if (DistSquared > 6.25e-8f)
        {
            const DOUBLE Inverse = 1. / sqrt(DistSquared);
            for (INT i = 0; i < 3; i++)
                Normal[i] = static_cast<FLOAT>(Normal[i] * Inverse);
            Separation = Inverse * DistSquared - Sphyl->Radius;
        }
        else
        {
            // the segment touches the box: the box's faces and the crosses of its axes with the capsule's
            FLOAT Best = -FLT_MAX;
            INT   BestAxis = 0;
            FLOAT Sign = 1.f;
            for (INT i = 0; i < 3; i++)
            {
                const DOUBLE Gap = fabsf(C[i]) - (McdMul(fabsf(A[i]), HalfHeight) + R[i]);
                if (Gap > Best)
                {
                    Best = static_cast<FLOAT>(Gap);
                    BestAxis = i;
                    Sign = C[i] > 0.f ? 1.f : -1.f;
                }
            }
            for (INT i = 0; i < 3; i++)
            {
                const INT J = (1 << i) & 3;
                const INT K = (1 << J) & 3;
                FLOAT Cross[3];
                Cross[i] = 0.f;
                Cross[J] = A[K];
                Cross[K] = -A[J];
                const DOUBLE CrossSquared = McdVector3Dot(Cross, Cross);
                if (CrossSquared <= 6.25e-8f)
                    continue;
                McdVector3Unit(Cross, sqrt(CrossSquared));
                const DOUBLE Dist = McdVector3DotUp(C, Cross);
                const DOUBLE Gap = fabs(Dist)
                    - (McdMul(fabsf(Cross[2]), R[2]) + McdMul(fabsf(Cross[1]), R[1]) + McdMul(fabsf(Cross[0]), R[0]));
                if (Gap > Best)
                {
                    Best = static_cast<FLOAT>(Gap);
                    BestAxis = i + 3;
                    Normal[0] = Cross[0];
                    Normal[1] = Cross[1];
                    Normal[2] = Cross[2];
                    if (Dist < 0.)
                    {
                        Normal[0] = Cross[0] * -1.f;
                        Normal[1] = Cross[1] * -1.f;
                        Normal[2] = Cross[2] * -1.f;
                    }
                }
            }
            // a face only sets its own component
            if (BestAxis < 3)
                Normal[BestAxis] = Sign;
            Separation = static_cast<DOUBLE>(Best) - Sphyl->Radius;
        }
        if (Separation < Padding)
        {
            Result->Normal[0] = 0.f;
            Result->Normal[1] = 0.f;
            Result->Normal[2] = 0.f;
            McdResultAddContact(Feature, Normal, static_cast<FLOAT>(Separation), 3, Dims, WorldAxis, Length, TM2, Result);
        }
        return Result->Touch;
    }

    // 0x001b6f90. name invented. a capsule (Center, unit Axis, HalfHeight, Radius) against a triangle, both in the
    // list's frame; the contacts go through TM into Result. finds the nearest points of the capsule's segment and
    // the triangle: an end over the face, or the closest points to an edge.
    void McdSphylTriangleIntersect(const FLOAT* Center, const FLOAT* Axis, const McdUserTriangle* Triangle,
        FLOAT HalfHeight, FLOAT Radius, const FLOAT* TM, FLOAT Padding, McdIntersectResult* Result)
    {
        FLOAT* const* V = Triangle->Vertices;
        FLOAT Edges[3][3];
        for (INT k = 0; k < 3; k++)
        {
            Edges[0][k] = V[1][k] - V[0][k];
            Edges[1][k] = V[2][k] - V[1][k];
            Edges[2][k] = V[0][k] - V[2][k];
        }
        FLOAT N[3];
        // pc (engine 0x105b8e50): the sums are in double precision and rounded where they are kept
        N[0] = static_cast<FLOAT>(McdMul(Edges[1][2], Edges[0][1]) - McdMul(Edges[1][1], Edges[0][2]));
        N[1] = static_cast<FLOAT>(McdMul(Edges[1][0], Edges[0][2]) - McdMul(Edges[1][2], Edges[0][0]));
        N[2] = static_cast<FLOAT>(McdMul(Edges[1][1], Edges[0][0]) - McdMul(Edges[1][0], Edges[0][1]));
        const DOUBLE NN = McdVector3DotSecondLast(N, N);
        // each edge crossed with the normal, pointing out of the triangle
        FLOAT Out[3][3];
        FLOAT EdgeDistance[3];
        FLOAT EdgeAxis[3];
        for (INT i = 0; i < 3; i++)
        {
            const FLOAT* E = Edges[i];
            Out[i][0] = static_cast<FLOAT>(McdMul(N[2], E[1]) - McdMul(N[1], E[2]));
            Out[i][1] = static_cast<FLOAT>(McdMul(E[2], N[0]) - McdMul(N[2], E[0]));
            Out[i][2] = static_cast<FLOAT>(McdMul(N[1], E[0]) - McdMul(E[1], N[0]));
            EdgeDistance[i] = static_cast<FLOAT>(McdVector3DotSecondLast(Out[i], Center) - McdVector3Dot(Out[i], V[i]));
            EdgeAxis[i] = static_cast<FLOAT>(i == 0 ? McdVector3Dot(Out[i], Axis) : McdVector3DotSecondLast(Out[i], Axis));
        }
        const FLOAT Distance = static_cast<FLOAT>(McdVector3DotSecondLast(N, Center) - McdVector3Dot(N, V[0]));
        const FLOAT NormalAxis = static_cast<FLOAT>(McdVector3Dot(N, Axis));
        const UBOOL Behind = !(Triangle->Flags & 2) && Distance < 0.f;

        FLOAT Dir[3] = { 0.f, 0.f, 0.f };
        FLOAT T = 0.f;
        // the length of a second contact along the axis
        FLOAT Extra = 0.f;
        INT BestEdge = -1;
        INT Dims = 2;
        FLOAT TriPoint[3];
        FLOAT Best;
        // whether each end of the segment lies over the face
        UBOOL LowInside = 1;
        UBOOL HighInside = 1;
        for (INT i = 0; i < 3; i++)
        {
            const DOUBLE Reach = i == 0 ? McdMul(EdgeAxis[i], HalfHeight) : EdgeAxis[i] * HalfHeight;
            LowInside = LowInside && EdgeDistance[i] <= Reach;
            HighInside = HighInside && -Reach >= EdgeDistance[i];
        }
        const UBOOL BothInside = LowInside && HighInside;
        if (LowInside || HighInside)
        {
            if (BothInside)
            {
                const FLOAT H = NormalAxis * HalfHeight;
                if (!(NN * 6.25e-8f <= McdMul(NormalAxis, NormalAxis)))
                {
                    // the segment lies along the face
                    if (!(McdMul(H, H) > McdMul(Distance, Distance)))
                    {
                        T = -HalfHeight;
                        Extra = HalfHeight + HalfHeight;
                    }
                }
                else
                {
                    const DOUBLE Low = static_cast<DOUBLE>(Distance) - H;
                    const DOUBLE High = static_cast<DOUBLE>(H) + Distance;
                    T = High * High > Low * Low ? -HalfHeight : HalfHeight;
                }
            }
            else
                T = LowInside ? -HalfHeight : HalfHeight;
            // the end projected onto the face
            const DOUBLE P[3] = { McdMul(T, Axis[0]) + Center[0], McdMul(T, Axis[1]) + Center[1],
                static_cast<FLOAT>(McdMul(T, Axis[2]) + Center[2]) };
            const FLOAT Dot = static_cast<FLOAT>(N[2] * (P[2] - V[0][2]) + N[1] * (P[1] - V[0][1]) + N[0] * (P[0] - V[0][0]));
            const FLOAT K = static_cast<FLOAT>(1. / NN * Dot);
            for (INT k = 0; k < 3; k++)
            {
                Dir[k] = N[k] * K;
                TriPoint[k] = static_cast<FLOAT>(P[k] - Dir[k]);
            }
            Best = K * Dot;
        }
        else
            Best = FLT_MAX;
        // the segment does not reach the face's plane
        const DOUBLE NormalAxisSquared = McdMul(NormalAxis, NormalAxis);
        const UBOOL NoCross = NormalAxisSquared < 6.25e-8f
            || NormalAxisSquared * HalfHeight * HalfHeight < McdMul(Distance, Distance);

        UBOOL Skew = 0;
        if (!BothInside)
        {
            for (INT i = 0; i < 3; i++)
            {
                FLOAT S, U, Overlap;
                const UBOOL EdgeSkew = McdSegmentSegmentClosest(Center, Axis, -HalfHeight, HalfHeight, V[i], Edges[i], 0.f,
                    1.f, &S, &U, &Overlap);
                FLOAT D[3];
                FLOAT EdgePoint[3];
                DOUBLE D1 = 0.;
                for (INT k = 0; k < 3; k++)
                {
                    EdgePoint[k] = static_cast<FLOAT>(McdMul(U, Edges[i][k]) + V[i][k]);
                    // the third component is rounded before the edge's point is taken off
                    DOUBLE Point = McdMul(S, Axis[k]) + Center[k];
                    if (k == 2)
                        Point = static_cast<FLOAT>(Point);
                    D[k] = static_cast<FLOAT>(Point - EdgePoint[k]);
                    if (k == 1)
                        D1 = Point - EdgePoint[k];
                }
                const DOUBLE Squared = McdMul(D[0], D[0]) + McdMul(D[2], D[2]) + D1 * D1;
                const FLOAT DistanceSquared = static_cast<FLOAT>(Squared);
                const DOUBLE Diff = Squared - Best;
                const UBOOL Close = Diff * Diff < McdMul(DistanceSquared, DistanceSquared) * 2.5e-7f;
                if ((Close ? Overlap != 0.f : Diff < 0.) || Best == FLT_MAX)
                {
                    Dir[0] = D[0];
                    Dir[1] = D[1];
                    Dir[2] = D[2];
                    TriPoint[0] = EdgePoint[0];
                    TriPoint[1] = EdgePoint[1];
                    TriPoint[2] = EdgePoint[2];
                    Best = DistanceSquared;
                    T = S;
                    Extra = Overlap;
                    BestEdge = i;
                    Skew = EdgeSkew;
                    Dims = McdMul(U, U) == U && Overlap == 0.f ? 0 : 1;
                }
                else if (Close && Extra == 0.f && NoCross)
                {
                    // as near as the face point but elsewhere along the segment: the segment lies on the face
                    Extra = S - T;
                    if ((static_cast<DOUBLE>(S) - T) * Extra > 6.25e-8f)
                    {
                        BestEdge = -1;
                        Dims = 2;
                    }
                }
            }
            if (BestEdge >= 0 && !((Triangle->Flags >> (BestEdge + 2)) & 1))
                return;
        }

        DOUBLE Length;
        const DOUBLE LengthSquared = McdVector3Dot(Dir, Dir);
        if (LengthSquared > 6.25e-8f)
        {
            const DOUBLE Inverse = 1. / sqrt(LengthSquared);
            Length = LengthSquared * Inverse;
            for (INT k = 0; k < 3; k++)
                Dir[k] *= static_cast<FLOAT>(Inverse);
            if (!NoCross)
            {
                // where the axis meets the plane lies inside the triangle: the capsule passes through it
                const DOUBLE R = static_cast<DOUBLE>(Distance) / NormalAxis;
                if (EdgeAxis[0] * R >= EdgeDistance[0] && EdgeAxis[1] * R >= EdgeDistance[1] && EdgeDistance[2] <= EdgeAxis[2] * R)
                {
                    Dir[0] = -Dir[0];
                    Dir[1] = -Dir[1];
                    Dir[2] = -Dir[2];
                    Length = -Length;
                }
            }
            if (Behind && BestEdge < 0 && Length - Radius < Padding)
            {
                Dir[0] = -Dir[0];
                Dir[1] = -Dir[1];
                Dir[2] = -Dir[2];
                Length = -Length - McdMul(fabsf(NormalAxis), HalfHeight) * 2.;
            }
        }
        else
        {
            Length = 0.;
            if (BestEdge < 0)
            {
                const FLOAT Sign = Distance < 0.f ? -1.f : 1.f;
                Dir[0] = Sign * N[0];
                Dir[1] = Sign * N[1];
                Dir[2] = Sign * N[2];
            }
            else if (Skew)
            {
                const FLOAT* E = Edges[BestEdge];
                Dir[0] = static_cast<FLOAT>(McdMul(E[1], Axis[2]) - McdMul(E[2], Axis[1]));
                Dir[1] = static_cast<FLOAT>(McdMul(E[2], Axis[0]) - McdMul(Axis[2], E[0]));
                Dir[2] = static_cast<FLOAT>(McdMul(Axis[1], E[0]) - McdMul(E[1], Axis[0]));
                if (NormalAxis < 0.f)
                {
                    Dir[0] = -Dir[0];
                    Dir[1] = -Dir[1];
                    Dir[2] = -Dir[2];
                }
            }
            else
            {
                Dir[0] = Out[BestEdge][0];
                Dir[1] = Out[BestEdge][1];
                Dir[2] = Out[BestEdge][2];
            }
            MeVector3Normalize(Dir);
        }

        const DOUBLE Gap = Length - Radius;
        const FLOAT Separation = static_cast<FLOAT>(Gap);
        if (!(Gap < Padding))
            return;
        const INT First = Result->ContactCount;
        FLOAT WorldAxis[3];
        for (INT k = 0; k < 3; k++)
            WorldAxis[k] = static_cast<FLOAT>(McdRotatedComponent(TM, k, Axis, k == 0 ? 0 : 1));
        McdResultAddContact(TriPoint, Dir, Separation, 3, Dims, WorldAxis, Extra, TM, Result);
        if (Extra == 0.f && BothInside)
        {
            // a second contact at the other end when it is also within reach of the face
            const FLOAT Room = static_cast<FLOAT>(Radius - (McdVector3Dot(Dir, Center) - McdVector3Dot(Dir, V[0])));
            const DOUBLE Lean = McdVector3DotSecondLast(Dir, Axis);
            const FLOAT DA = static_cast<FLOAT>(Lean);
            DOUBLE Other;
            if (Lean > 0.00025f || DA < 0.00025f)
            {
                const DOUBLE Scaled = Lean > 0.00025f ? McdMul(DA, HalfHeight) : -McdMul(DA, HalfHeight);
                if (!(Scaled > Room))
                    Other = HalfHeight;
                else if (!(McdMul(DA, DA) * HalfHeight > Room - McdMul(DA, T)))
                    Other = static_cast<DOUBLE>(Room) / DA;
                else
                    Other = T;
            }
            else
            {
                // exactly at the threshold the pc and the xbox read the BothInside flag's bits as the parameter
                const INT Bits = 1;
                FLOAT FromBits;
                memcpy(&FromBits, &Bits, sizeof(FromBits));
                Other = FromBits;
            }
            if (Other != T)
            {
                // the xbox adds the world axis to a point in the list's frame
                FLOAT Point[3];
                for (INT k = 0; k < 3; k++)
                {
                    DOUBLE Under = McdMul(Dir[k], -Radius) + Center[k];
                    if (k != 0)
                        Under = static_cast<FLOAT>(Under);
                    Point[k] = static_cast<FLOAT>(WorldAxis[k] * Other + Under);
                }
                McdResultAddContact(Point, Dir, Separation, 3, 2, nullptr, 0.f, TM, Result);
            }
        }
        for (INT i = First; i < Result->ContactCount; i++)
            Result->Contacts[i].Element2 = Triangle->Data;
    }

    // 0x001ba310. the capsule against each triangle the list hands out near it.
    INT McdSphylTriangleListIntersect(McdModelPair* Pair, McdIntersectResult* Result)
    {
        const FLOAT* SphylTM = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* ListTM = McdModelGetTransformPtr(Pair->Model2);
        const FLOAT Padding = McdModelGetPadding(Pair->Model2) + McdModelGetPadding(Pair->Model1);
        McdSphyl* Sphyl = reinterpret_cast<McdSphyl*>(McdModelGetGeometry(Pair->Model1));
        McdTriangleList* List = reinterpret_cast<McdTriangleList*>(McdModelGetGeometry(Pair->Model2));
        Result->ContactCount = 0;
        Result->Touch = 0;
        // the capsule's axis and centre in the list's frame
        FLOAT Axis[3];
        Axis[0] = static_cast<FLOAT>(McdVector3DotSecondLast(SphylTM + 8, ListTM));
        Axis[1] = static_cast<FLOAT>(McdVector3Dot(SphylTM + 8, ListTM + 4));
        Axis[2] = static_cast<FLOAT>(McdVector3Dot(SphylTM + 8, ListTM + 8));
        const DOUBLE D[3] = { static_cast<DOUBLE>(SphylTM[12]) - ListTM[12], static_cast<DOUBLE>(SphylTM[13]) - ListTM[13],
            static_cast<DOUBLE>(SphylTM[14]) - ListTM[14] };
        FLOAT Center[3];
        Center[0] = static_cast<FLOAT>(D[1] * ListTM[1] + D[0] * ListTM[0] + D[2] * ListTM[2]);
        Center[1] = static_cast<FLOAT>(D[0] * ListTM[4] + D[2] * ListTM[6] + D[1] * ListTM[5]);
        Center[2] = static_cast<FLOAT>(D[0] * ListTM[8] + D[2] * ListTM[10] + D[1] * ListTM[9]);
        // the xbox allocates the triangles on the stack
        TArray<McdUserTriangle> Triangles;
        Triangles.Add(List->MaxTriangles);
        List->Triangles = &Triangles[0];
        const FLOAT Reach = static_cast<FLOAT>(static_cast<DOUBLE>(Sphyl->HalfHeight) + Sphyl->Radius + Padding);
        const INT Count = List->Generator(Pair, List->Triangles, Center, Reach, List->MaxTriangles);
        if (!Count)
            return 0;
        Result->Normal[0] = Result->Normal[1] = Result->Normal[2] = 0.f;
        for (INT i = 0; i < Count; i++)
            McdSphylTriangleIntersect(Center, Axis, &List->Triangles[i], Sphyl->HalfHeight, Sphyl->Radius, ListTM,
                Padding, Result);
        FLOAT* RN = Result->Normal;
        const DOUBLE LengthSquared = McdVector3Dot(RN, RN);
        if (LengthSquared > 1.44e-14f)
            McdVector3Unit(RN, sqrt(LengthSquared));
        return Result->Touch;
    }

    // 0x001ba550. name invented. where the ray from Origin along the unit Dir enters the sphere within Length. a start
    // inside hits at distance 0 with the normal left as it was.
    UBOOL McdSphereRayIntersect(const FLOAT* Center, FLOAT Radius, const FLOAT* Origin, const FLOAT* Dir, FLOAT Length,
        McdLineSegResult* Result)
    {
        // pc (engine 0x105b9d50): in double precision, the squares and T stored as floats
        const FLOAT RadiusSquared = Radius * Radius;
        const DOUBLE X = static_cast<DOUBLE>(Center[0]) - Origin[0];
        const DOUBLE Y = static_cast<DOUBLE>(Center[1]) - Origin[1];
        const DOUBLE Z = static_cast<DOUBLE>(Center[2]) - Origin[2];
        const FLOAT DistanceSquared = static_cast<FLOAT>(Z * Z + Y * Y + X * X);
        const FLOAT T = static_cast<FLOAT>(X * Dir[0] + Z * Dir[2] + Y * Dir[1]);
        if (DistanceSquared < RadiusSquared)
        {
            Result->Distance = 0.f;
            Result->Position[0] = Origin[0];
            Result->Position[1] = Origin[1];
            Result->Position[2] = Origin[2];
            return 1;
        }
        if (T < 0.f && DistanceSquared > RadiusSquared)
            return 0;
        const DOUBLE Miss = DistanceSquared - McdMul(T, T);
        if (Miss > RadiusSquared)
            return 0;
        const FLOAT MissSquared = static_cast<FLOAT>(Miss);
        // an end past the sphere's centre must still be inside it
        const DOUBLE Past = static_cast<DOUBLE>(T) - Length;
        const DOUBLE Within = static_cast<DOUBLE>(RadiusSquared) - MissSquared;
        if (Past > 0.0 && Within < Past * Past)
            return 0;
        const DOUBLE Hit = T - sqrt(Within);
        Result->Distance = static_cast<FLOAT>(Hit);
        for (INT i = 0; i < 3; i++)
            Result->Position[i] = static_cast<FLOAT>(Hit * Dir[i] + Origin[i]);
        const DOUBLE InvRadius = 1.0 / Radius;
        for (INT i = 0; i < 3; i++)
            Result->Normal[i] = static_cast<FLOAT>((static_cast<DOUBLE>(Result->Position[i]) - Center[i]) * InvRadius);
        return 1;
    }

    // 0x001ba6b0. the end spheres the segment reaches past, then the side. a start inside the side part hits there
    // with the Xbox leaving the distance and normal unset (zero here unless an end sphere test wrote them).
    INT McdSphylLineSegIntersect(McdModel* Model, const FLOAT* P0, const FLOAT* P1, McdLineSegResult* Result)
    {
        McdSphyl* Sphyl = reinterpret_cast<McdSphyl*>(McdModelGetGeometry(Model));
        const FLOAT* TM = McdModelGetTransformPtr(Model);
        // pc (engine 0x105b9ec0): both ends in double precision until stored, the second's height never stored
        FLOAT Ends[2][3];
        DOUBLE EndZ = 0.0;
        for (INT e = 0; e < 2; e++)
        {
            const FLOAT* P = e == 0 ? P0 : P1;
            const DOUBLE X = static_cast<DOUBLE>(P[0]) - TM[12];
            const DOUBLE Y = static_cast<DOUBLE>(P[1]) - TM[13];
            const DOUBLE Z = static_cast<DOUBLE>(P[2]) - TM[14];
            Ends[e][0] = static_cast<FLOAT>(X * TM[0] + Z * TM[2] + Y * TM[1]);
            Ends[e][1] = static_cast<FLOAT>(X * TM[4] + Z * TM[6] + Y * TM[5]);
            EndZ = Z * TM[10] + Y * TM[9] + X * TM[8];
            Ends[e][2] = static_cast<FLOAT>(EndZ);
        }
        const FLOAT* L0 = Ends[0];
        const FLOAT* L1 = Ends[1];
        const FLOAT H = Sphyl->HalfHeight;
        UBOOL Top = 0;
        UBOOL Bottom = 0;
        UBOOL Side = 0;
        if (L0[2] >= H)
        {
            Top = 1;
            if (EndZ < H)
            {
                Side = 1;
                Bottom = EndZ < -H;
            }
        }
        else if (L0[2] >= -H)
        {
            Side = 1;
            Top = EndZ >= H;
            Bottom = EndZ < -H;
        }
        else
        {
            Bottom = 1;
            if (EndZ >= -H)
            {
                Side = 1;
                Top = EndZ >= H;
            }
        }
        FLOAT D[3] = { L1[0] - L0[0], L1[1] - L0[1], static_cast<FLOAT>(EndZ - L0[2]) };
        FLOAT Center[3] = { 0.f, 0.f, 0.f };
        const DOUBLE LengthSquared = McdVector3DotUp(D, D);
        FLOAT Length = 0.f;
        if (LengthSquared > 0.0)
        {
            Length = static_cast<FLOAT>(sqrt(LengthSquared));
            const DOUBLE Inverse = 1.0 / Length;
            for (INT i = 0; i < 3; i++)
                D[i] = static_cast<FLOAT>(D[i] * Inverse);
        }
        else
        {
            D[0] = 1.f;
            D[1] = D[2] = 0.f;
        }
        McdLineSegResult Hit = {};
        UBOOL Found = 0;
        if (Top)
        {
            Center[2] = H;
            Found = McdSphereRayIntersect(Center, Sphyl->Radius, L0, D, Length, &Hit);
            if (Found && Hit.Position[2] < H)
                Found = 0;
        }
        if (Bottom && !Found)
        {
            Center[2] = -H;
            Found = McdSphereRayIntersect(Center, Sphyl->Radius, L0, D, Length, &Hit);
            if (Found && -H < Hit.Position[2])
                Found = 0;
        }
        if (!Side)
        {
            if (!Found)
                return 0;
        }
        else if (!Found)
        {
            const DOUBLE Rho = McdMul(L0[1], L0[1]) + McdMul(L0[0], L0[0]);
            const DOUBLE RadiusSquared = McdMul(Sphyl->Radius, Sphyl->Radius);
            if (Rho <= RadiusSquared && L0[2] <= H && -H <= L0[2])
            {
                Hit.Position[0] = L0[0];
                Hit.Position[1] = L0[1];
                Hit.Position[2] = L0[2];
            }
            else
            {
                const FLOAT A = static_cast<FLOAT>(McdMul(D[1], D[1]) + McdMul(D[0], D[0]));
                const DOUBLE TwoB = (McdMul(L0[1], D[1]) + McdMul(L0[0], D[0])) * 2.0;
                const FLOAT B = static_cast<FLOAT>(TwoB);
                const FLOAT Discriminant = static_cast<FLOAT>(TwoB * B - (Rho - RadiusSquared) * A * 4.0);
                if (!(Discriminant >= 0.f && fabsf(A) > 1e-12f))
                    return 0;
                const DOUBLE Root = (-static_cast<DOUBLE>(B) - sqrt(static_cast<DOUBLE>(Discriminant)))
                    / (static_cast<DOUBLE>(A) + A);
                const FLOAT T = static_cast<FLOAT>(Root);
                const DOUBLE Climb = Root * D[2];
                const FLOAT Z = static_cast<FLOAT>(Climb + L0[2]);
                if (!(T > 0.f && T < Length && Z <= H && -H <= Z))
                    return 0;
                Hit.Distance = T;
                Hit.Position[0] = static_cast<FLOAT>(McdMul(T, D[0]) + L0[0]);
                Hit.Position[1] = static_cast<FLOAT>(McdMul(T, D[1]) + L0[1]);
                Hit.Position[2] = static_cast<FLOAT>(static_cast<DOUBLE>(static_cast<FLOAT>(Climb)) + L0[2]);
                Hit.Normal[0] = Hit.Position[0];
                Hit.Normal[1] = Hit.Position[1];
                Hit.Normal[2] = 0.f;
                const DOUBLE AcrossSquared = McdVector3DotUp(Hit.Normal, Hit.Normal);
                if (AcrossSquared > 0.0)
                    McdVector3Unit(Hit.Normal, sqrt(AcrossSquared));
                else
                    Hit.Normal[0] = 1.f;
            }
            Found = 1;
        }
        for (INT i = 0; i < 3; i++)
        {
            const INT Last = i == 0 ? 2 : 0;
            Result->Position[i] = static_cast<FLOAT>(McdRotatedComponent(TM, i, Hit.Position, Last) + TM[12 + i]);
            Result->Normal[i] = static_cast<FLOAT>(McdRotatedComponent(TM, i, Hit.Normal, Last));
        }
        Result->Distance = Hit.Distance;
        return Found;
    }

    // the next axis after I, wrapping from z to x
    inline INT McdNextAxis(INT I)
    {
        return (1 << I) & 3;
    }

    // 0x001c4770. 1 / X, or 0 for 0.
    FLOAT McdSafeReciprocal(FLOAT X)
    {
        return X != 0.f ? 1.f / X : 0.f;
    }

    // 0x00186e40
    void McdVector3Scale(FLOAT* Out, FLOAT Scale, const FLOAT* V)
    {
        Out[0] = Scale * V[0];
        Out[1] = Scale * V[1];
        Out[2] = Scale * V[2];
    }

    // 0x001bb770. name invented. V crossed with axis K.
    void McdVectorCrossAxis(FLOAT* Out, const FLOAT* V, INT K)
    {
        const INT A = McdNextAxis(K);
        const INT B = McdNextAxis(A);
        Out[K] = 0.f;
        Out[A] = V[B];
        Out[B] = -V[A];
    }

    // 0x001bb7d0. name invented. axis K crossed with V.
    void McdAxisCrossVector(FLOAT* Out, INT K, const FLOAT* V)
    {
        const INT A = McdNextAxis(K);
        const INT B = McdNextAxis(A);
        Out[K] = 0.f;
        Out[A] = -V[B];
        Out[B] = V[A];
    }

    // 0x001bace0. name invented. clips the segment Start + t * Edge to a cylinder along z of this radius and half
    // height, narrowing TMin and TMax. false when the segment misses it. the narrowed range is not checked for being
    // empty.
    UBOOL McdCylinderClipSegment(const FLOAT* Edge, const FLOAT* Start, FLOAT Radius, FLOAT HalfHeight, FLOAT Scale,
        FLOAT* TMin, FLOAT* TMax)
    {
        // the segment within the radius: A t^2 + 2 B t + C <= 0
        // pc (engine 0x105bb640): in double precision, rounded where a value is kept
        const FLOAT C = static_cast<FLOAT>(McdMul(Start[1], Start[1]) + McdMul(Start[0], Start[0]) - McdMul(Radius, Radius));
        const FLOAT B = static_cast<FLOAT>(McdMul(Start[0], Edge[0]) + McdMul(Edge[1], Start[1]));
        const FLOAT A = static_cast<FLOAT>(McdMul(Edge[1], Edge[1]) + McdMul(Edge[0], Edge[0]));
        const DOUBLE FullDisc = McdMul(B, B) - McdMul(A, C);
        const FLOAT Disc = static_cast<FLOAT>(FullDisc);
        if (FullDisc < 0.)
            return 0;
        const DOUBLE Before = -B - McdMul(A, *TMax);
        if (Before >= 0. && Before * Before > Disc)
            return 0;
        const DOUBLE After = McdMul(A, *TMin) + B;
        if (After >= 0. && After * After > Disc)
            return 0;
        const DOUBLE Root = sqrt(static_cast<DOUBLE>(Disc));
        const FLOAT Near = static_cast<FLOAT>(-B - Root);
        const FLOAT Far = static_cast<FLOAT>(Root - B);

        // the segment within the height, flipped so that it climbs: Low <= Climb * t <= High
        FLOAT Climb, Height;
        if (Edge[2] < 0.f)
        {
            Climb = -Edge[2];
            Height = Start[2];
        }
        else
        {
            Climb = Edge[2];
            Height = -Start[2];
        }
        const FLOAT Low = Height - HalfHeight;
        if (McdMul(Climb, *TMax) < Low)
            return 0;
        const FLOAT High = Height + HalfHeight;
        if (McdMul(Climb, *TMin) > High)
            return 0;
        const FLOAT FarClimb = Climb * Far;
        const FLOAT LowA = Low * A;
        if (FarClimb < LowA)
            return 0;
        const FLOAT HighA = High * A;
        const FLOAT NearClimb = Climb * Near;
        if (HighA < NearClimb)
            return 0;

        FLOAT NewMin;
        DOUBLE NewMax;
        if (!(McdMul(Scale, Scale) * 1e-16f <= A))
        {
            // along the axis: inside the radius all the way or not at all
            if (C > 0.f)
                return 0;
            const DOUBLE Inverse = Climb != 0.f ? 1. / Climb : 0.;
            NewMin = static_cast<FLOAT>(Low * Inverse);
            NewMax = Inverse * High;
        }
        else if (!(McdMul(Scale, 1e-8f) <= fabsf(Climb)))
        {
            // level: inside the height all the way or not at all
            if (fabsf(Start[2]) > HalfHeight)
                return 0;
            const DOUBLE Inverse = A != 0.f ? 1. / A : 0.;
            NewMin = static_cast<FLOAT>(Near * Inverse);
            NewMax = Inverse * Far;
        }
        else
        {
            const FLOAT InvClimb = McdSafeReciprocal(Climb);
            const DOUBLE InvA = A != 0.f ? 1. / A : 0.;
            NewMin = NearClimb < LowA ? InvClimb * Low : static_cast<FLOAT>(Near * InvA);
            NewMax = HighA < FarClimb ? McdMul(InvClimb, High) : InvA * Far;
        }
        if (NewMin > *TMin)
            *TMin = NewMin;
        if (NewMax < *TMax)
            *TMax = static_cast<FLOAT>(NewMax);
        return 1;
    }

    // name invented. the point Origin + T * Dir added at *End. pc (engine 0x105c83a0 and on): the products are rounded
    // to floats before the sum, x's only with RoundX.
    void McdEdgePointAdd(const FLOAT* Origin, const FLOAT* Dir, FLOAT T, FLOAT** End, UBOOL RoundX)
    {
        FLOAT* P = *End;
        *End += 3;
        P[0] = RoundX ? static_cast<FLOAT>(T * Dir[0]) + Origin[0] : static_cast<FLOAT>(McdMul(T, Dir[0]) + Origin[0]);
        P[1] = static_cast<FLOAT>(T * Dir[1]) + Origin[1];
        P[2] = static_cast<FLOAT>(T * Dir[2]) + Origin[2];
    }

    // 0x001bafb0. name invented. adds where a triangle edge enters and leaves the cylinder. the xbox passes the
    // range 0 to 1 in.
    // pc (engine 0x105bb9b0): the first component is not rounded before Start is added, except for the triangle's first
    // edge, whose copy sits in 0x105bab90
    void McdCylinderEdgePoints(FLOAT** Cursor, const FLOAT* Start, FLOAT Radius, FLOAT HalfHeight, FLOAT Scale,
        const FLOAT* Edge, UBOOL RoundX)
    {
        FLOAT TMin = 0.f;
        FLOAT TMax = 1.f;
        if (!McdCylinderClipSegment(Edge, Start, Radius, HalfHeight, Scale, &TMin, &TMax))
            return;
        McdEdgePointAdd(Start, Edge, TMin, Cursor, RoundX);
        if (TMax < 1.f)
            McdEdgePointAdd(Start, Edge, TMax, Cursor, RoundX);
    }

    // 0x001bb0a0. name invented. adds where the cylinder's side lines Radius out along +-H and +-U, then its end
    // rims along H, pass through the triangle. Cross holds V0 x V1, V1 x V2 and V2 x V0, PlaneDistance is N . V0.
    void McdCylinderRimPoints(FLOAT** Cursor, const FLOAT (*Cross)[3], const FLOAT (*Edges)[3], const FLOAT* H,
        const FLOAT* U, FLOAT Radius, FLOAT HalfHeight, const McdUserTriangle* Triangle, FLOAT PlaneDistance)
    {
        const FLOAT* N = Triangle->Normal;
        const UBOOL Negative = N[2] < 0.f;
        if (N[2] != 0.f)
        {
            const FLOAT Inverse = 1.f / N[2];
            const FLOAT* Directions[2] = { H, U };
            for (INT d = 0; d < 2; d++)
            {
                const FLOAT* D = Directions[d];
                // each edge's side of the line, scaled by the radius
                // pc (engine 0x105bbaa0): the first of H's is not rounded
                DOUBLE Side[3];
                for (INT j = 0; j < 3; j++)
                {
                    Side[j] = (McdMul(D[0], Edges[j][1]) - McdMul(D[1], Edges[j][0])) * Radius;
                    if (d != 0 || j != 0)
                        Side[j] = static_cast<FLOAT>(Side[j]);
                }
                const FLOAT Along = static_cast<FLOAT>(McdVector3Dot(N, D) * Radius);
                for (INT s = 0; s < 2; s++)
                {
                    const FLOAT Sign = s == 0 ? 1.f : -1.f;
                    UBOOL Inside = 1;
                    for (INT j = 0; j < 3 && Inside; j++)
                        Inside = ((Cross[j][2] - Sign * Side[j]) < 0.) == Negative;
                    if (!Inside)
                        continue;
                    const DOUBLE T = (static_cast<DOUBLE>(PlaneDistance) - Sign * Along) * Inverse;
                    if (!(T >= -HalfHeight && T <= HalfHeight))
                        continue;
                    FLOAT* P = *Cursor;
                    P[0] = Sign * (Radius * D[0]);
                    P[1] = Sign * (Radius * D[1]);
                    P[2] = static_cast<FLOAT>(T);
                    *Cursor += 3;
                }
            }
        }

        const DOUBLE NH = McdVector3Dot(N, H);
        const UBOOL Below = NH < 0.;
        if (NH == 0.)
            return;
        const FLOAT Inverse = static_cast<FLOAT>(1. / NH);
        DOUBLE Side[3], Offset[3];
        for (INT j = 0; j < 3; j++)
        {
            Side[j] = McdVector3Dot(Cross[j], H);
            Offset[j] = (McdMul(Edges[j][1], H[0]) - McdMul(H[1], Edges[j][0])) * HalfHeight;
            if (j != 0)
            {
                Side[j] = static_cast<FLOAT>(Side[j]);
                Offset[j] = static_cast<FLOAT>(Offset[j]);
            }
        }
        const FLOAT Rise = N[2] * HalfHeight;
        // the top rim, then the bottom one
        for (INT s = 0; s < 2; s++)
        {
            const FLOAT Sign = s == 0 ? 1.f : -1.f;
            UBOOL Inside = 1;
            for (INT j = 0; j < 3 && Inside; j++)
                Inside = ((Side[j] + Sign * Offset[j]) < 0.) == Below;
            if (!Inside)
                continue;
            const FLOAT S = static_cast<FLOAT>((static_cast<DOUBLE>(PlaneDistance) - Sign * Rise) * Inverse);
            if (!(S >= -Radius && S <= Radius))
                continue;
            FLOAT* P = *Cursor;
            McdVector3Scale(P, S, H);
            P[2] += Sign * HalfHeight;
            *Cursor += 3;
        }
    }

    // 0x001bb830. name invented. a cylinder along z of this radius and half height at the origin against a triangle;
    // Edges holds V1 - V0, V2 - V1 and V0 - V2. tests the triangle normal, the cylinder's axis and the axis crossed
    // with each edge, and keeps the one the shapes are furthest apart on. true when contact points were found.
    // triangle flag 1 takes the normal from that axis, otherwise it is always the triangle's.
    UBOOL McdCylinderTriangleIntersect(FLOAT* Separation, FLOAT* Normal, FLOAT* Depth, FLOAT** Cursor, _WORD* Dims,
        FLOAT Padding, FLOAT Radius, FLOAT HalfHeight, const McdUserTriangle* Triangle, FLOAT Scale,
        const FLOAT (*Edges)[3])
    {
        const FLOAT PadSquared = Padding * Padding;
        const FLOAT* N = Triangle->Normal;
        const FLOAT* V0 = Triangle->Vertices[0];
        // H is the normal's level direction, U is H turned a quarter about the axis
        FLOAT U[3] = { -N[1], N[0], 0.f };
        FLOAT H[3];
        const DOUBLE LevelSquared = McdVector3Dot(U, U);
        if (LevelSquared < 1e-15)
        {
            U[0] = 0.f;
            U[1] = 1.f;
            U[2] = 0.f;
            H[0] = 1.f;
            H[1] = 0.f;
        }
        else
        {
            const FLOAT Length = static_cast<FLOAT>(sqrt(LevelSquared));
            if (Length != 0.f)
                McdVector3Unit(U, Length);
            H[0] = U[1];
            H[1] = -U[0];
        }
        H[2] = 0.f;

        // pc (engine 0x105bab90): the distances are in double precision and rounded where they are kept
        const FLOAT Extent = static_cast<FLOAT>(fabs(McdVector3Dot(H, N)) * Radius + McdMul(fabsf(N[2]), HalfHeight));
        const DOUBLE Distance = McdVector3Dot(N, V0);
        FLOAT Best = static_cast<FLOAT>(fabs(Distance) - Extent);
        FLOAT Sign = Distance > 0. ? -1.f : 1.f;
        // 0xc is the triangle normal, 0xb the cylinder's axis, 8 | i the axis crossed with edge i
        BYTE Axis = 0xc;
        if (Best > Padding)
            return 0;
        if (!(Triangle->Flags & 2) && Sign < 0.f)
        {
            // behind a one sided triangle: pushed out through its front
            Sign = 1.f;
            Best = -Best - (Extent + Extent);
        }
        Normal[0] = Sign * N[0];
        Normal[1] = Sign * N[1];
        Normal[2] = Sign * N[2];
        *Depth = static_cast<FLOAT>(McdVector3Dot(Normal, V0) - Best);
        const DOUBLE NormalAxis = McdMul(Normal[2], Normal[2]);
        *Dims = static_cast<_WORD>((NormalAxis > 0.999999f ? 2 : NormalAxis < 1e-6f ? 3 : 1) | 0x200);

        // the cylinder's axis
        FLOAT Min = V0[2];
        FLOAT Max = V0[2];
        for (INT v = 1; v < 3; v++)
        {
            const FLOAT Z = Triangle->Vertices[v][2];
            if (Z < Min)
                Min = Z;
            if (Max < Z)
                Max = Z;
        }
        const DOUBLE Mid = (static_cast<DOUBLE>(Min) + Max) * 0.5;
        const DOUBLE Gap = fabs(Mid) - ((static_cast<DOUBLE>(Max) - Min) * 0.5 + HalfHeight);
        if (Gap - Best > Padding)
        {
            Sign = static_cast<FLOAT>(Mid) > 0.f ? -1.f : 1.f;
            Axis = 0xb;
            Best = static_cast<FLOAT>(Gap);
            if (Gap > Padding)
                return 0;
        }

        // the axis crossed with the edges
        FLOAT LengthSquared[3];
        FLOAT AbsZ[3];
        for (INT i = 0; i < 3; i++)
        {
            LengthSquared[i] = static_cast<FLOAT>(McdVector3Dot(Edges[i], Edges[i]));
            AbsZ[i] = fabsf(Edges[i][2]);
        }
        FLOAT BestScale = 1.f;
        FLOAT BestDepth = 0.f;
        for (INT i = 0; i < 3; i++)
        {
            const FLOAT* E = Edges[i];
            const FLOAT* Other = Edges[McdNextAxis(i)];
            const FLOAT* V = Triangle->Vertices[i];
            const FLOAT Half = static_cast<FLOAT>((McdMul(Other[0], E[1]) - McdMul(Other[1], E[0])) * 0.5);
            const FLOAT Center = static_cast<FLOAT>(McdMul(V[0], E[1]) - McdMul(V[1], E[0]) + Half);
            const DOUBLE AxisSquared = LengthSquared[i] - McdMul(AbsZ[i], AbsZ[i]);
            if (!(AxisSquared > PadSquared))
                continue;
            const DOUBLE Inverse = 1. / sqrt(AxisSquared);
            const FLOAT Projected = static_cast<FLOAT>(fabsf(Center) * Inverse);
            const DOUBLE Reach = fabsf(Half) * Inverse;
            const DOUBLE EdgeGap = Projected - (Reach + Radius);
            if (!(EdgeGap - Best > Padding))
                continue;
            Best = static_cast<FLOAT>(EdgeGap);
            Sign = Center > 0.f ? -1.f : 1.f;
            Axis = static_cast<BYTE>(i | 8);
            BestDepth = static_cast<FLOAT>(Reach) - Projected;
            BestScale = static_cast<FLOAT>(Inverse);
            if (Best > Padding)
                return 0;
        }

        *Separation = Best;
        FLOAT* const Start = *Cursor;
        if (Triangle->Flags & 1)
        {
            if ((Axis & 3) == 3)
            {
                Normal[0] = Normal[1] = 0.f;
                Normal[2] = Sign;
                *Depth = -HalfHeight;
                H[0] = 1.f;
                H[1] = H[2] = 0.f;
                U[0] = U[2] = 0.f;
                U[1] = Sign;
                // the triangle vertices touching the end
                const DOUBLE Lowest = Min;
                const INT Count = (V0[2] - Lowest <= Padding) + (Triangle->Vertices[1][2] - Lowest <= Padding)
                    + (Triangle->Vertices[2][2] - Lowest <= Padding);
                *Dims = static_cast<_WORD>(((Count << 8) - 0x100) | 2);
            }
            else if (Axis != 0xc)
            {
                FLOAT Turned[3];
                McdVectorCrossAxis(Turned, Edges[Axis & 3], 2);
                H[0] = BestScale * Turned[0];
                H[1] = BestScale * Turned[1];
                H[2] = BestScale * Turned[2];
                McdAxisCrossVector(U, 2, H);
                Normal[0] = H[0] * Sign;
                Normal[2] = H[2] * Sign;
                Normal[1] = H[1] * Sign;
                *Depth = BestDepth;
                *Dims = 0x103;
            }
        }

        FLOAT Cross[3][3];
        for (INT i = 0; i < 3; i++)
        {
            const FLOAT* A = Triangle->Vertices[i];
            const FLOAT* B = Triangle->Vertices[McdNextAxis(i)];
            Cross[i][0] = static_cast<FLOAT>(McdMul(B[2], A[1]) - McdMul(A[2], B[1]));
            Cross[i][1] = static_cast<FLOAT>(McdMul(A[2], B[0]) - McdMul(A[0], B[2]));
            Cross[i][2] = static_cast<FLOAT>(McdMul(A[0], B[1]) - McdMul(B[0], A[1]));
        }
        const FLOAT PlaneDistance = static_cast<FLOAT>(McdVector3Dot(N, V0));
        McdCylinderRimPoints(Cursor, Cross, Edges, H, U, Radius, HalfHeight, Triangle, PlaneDistance);
        for (INT i = 0; i < 3; i++)
            if (Triangle->Flags & (4 << i))
                McdCylinderEdgePoints(Cursor, Triangle->Vertices[i], Radius, HalfHeight, Scale, Edges[i], i == 0);
        return *Cursor != Start;
    }

    // 0x001bc130. the cylinder against each triangle the list hands out near it, at most 400 contacts.
    INT McdCylinderTriangleListIntersect(McdModelPair* Pair, McdIntersectResult* Result)
    {
        McdCylinder* Cylinder = reinterpret_cast<McdCylinder*>(McdModelGetGeometry(Pair->Model1));
        McdTriangleList* List = reinterpret_cast<McdTriangleList*>(McdModelGetGeometry(Pair->Model2));
        McdFramework* Framework = Pair->Model1->Framework;
        const FLOAT Padding = McdModelGetPadding(Pair->Model2) + McdModelGetPadding(Pair->Model1);
        Result->ContactCount = 0;
        Result->Touch = 0;
        const FLOAT Radius = Cylinder->Radius;
        const FLOAT HalfHeight = McdCylinderGetHalfHeight(Cylinder);
        const FLOAT* CylinderTM = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* ListTM = McdModelGetTransformPtr(Pair->Model2);
        FLOAT BoundCenter[3];
        FLOAT BoundRadius;
        McdCylinderGetBSphere(Cylinder, BoundCenter, &BoundRadius);
        BoundRadius += Padding;
        const FLOAT D[3] = { CylinderTM[12] - ListTM[12], CylinderTM[13] - ListTM[13], CylinderTM[14] - ListTM[14] };
        FLOAT LocalCenter[3];
        LocalCenter[0] = static_cast<FLOAT>(McdVector3DotSecondLast(D, ListTM));
        LocalCenter[1] = static_cast<FLOAT>(McdVector3Dot(D, ListTM + 4));
        LocalCenter[2] = static_cast<FLOAT>(McdVector3Dot(D, ListTM + 8));
        // the xbox allocates the triangles on the stack
        TArray<McdUserTriangle> Triangles;
        Triangles.Add(List->MaxTriangles);
        List->Triangles = &Triangles[0];
        // the padding is added to the bound twice
        const INT Count = List->Generator(Pair, List->Triangles, LocalCenter, BoundRadius + Padding, List->MaxTriangles);
        Result->Normal[0] = Result->Normal[1] = Result->Normal[2] = 0.f;
        if (!Count)
            return 0;
        // the list's transform in the cylinder's frame
        // pc (engine 0x105ba4a0): worked out here, each row summed in its own order
        FLOAT TM[16] = {};
        const FLOAT Apart[3] = { ListTM[12] - CylinderTM[12], ListTM[13] - CylinderTM[13], ListTM[14] - CylinderTM[14] };
        for (INT k = 0; k < 3; k++)
        {
            const FLOAT* Row = CylinderTM + k * 4;
            TM[k] = static_cast<FLOAT>(k == 0 ? McdVector3Dot(ListTM, Row) : McdVector3DotSecondLast(ListTM, Row));
            TM[4 + k] = static_cast<FLOAT>(k == 0 ? McdVector3Dot(ListTM + 4, Row) : McdVector3DotSecondLast(ListTM + 4, Row));
            TM[8 + k] = static_cast<FLOAT>(k == 0 ? McdVector3DotSecondLast(ListTM + 8, Row) : McdVector3Dot(ListTM + 8, Row));
            TM[12 + k] = static_cast<FLOAT>(k == 0 ? McdVector3DotUp(Apart, Row) : McdVector3DotSecondLast(Apart, Row));
        }
        TM[15] = 1.f;
        for (INT i = 0; i < Count && Result->ContactCount < 400; i++)
        {
            const McdUserTriangle* Source = &List->Triangles[i];
            FLOAT V[3][3];
            for (INT j = 0; j < 3; j++)
                McdTransformPointUp(TM, Source->Vertices[j], V[j]);
            FLOAT N[3];
            McdTransformVectorUp(TM, Source->Normal, N);
            McdUserTriangle Triangle;
            Triangle.Vertices[0] = V[0];
            Triangle.Vertices[1] = V[1];
            Triangle.Vertices[2] = V[2];
            Triangle.Normal = N;
            Triangle.Data = Source->Data;
            Triangle.Flags = Source->Flags;
            FLOAT Edges[3][3];
            for (INT k = 0; k < 3; k++)
            {
                Edges[0][k] = V[1][k] - V[0][k];
                Edges[1][k] = V[2][k] - V[1][k];
                Edges[2][k] = V[0][k] - V[2][k];
            }
            FLOAT Points[12][3];
            FLOAT* Cursor = Points[0];
            FLOAT Separation;
            FLOAT Normal[3];
            FLOAT Depth;
            _WORD Dims;
            if (!McdCylinderTriangleIntersect(&Separation, Normal, &Depth, &Cursor, &Dims, Padding, Radius, HalfHeight,
                    &Triangle, Framework->Scale, Edges))
                continue;
            FLOAT WorldNormal[3];
            McdTransformVectorUp(CylinderTM, Normal, WorldNormal);
            // a one sided triangle never pushes the cylinder through its back
            if (!(Triangle.Flags & 2) && McdVector3Dot(N, Normal) < 0.)
            {
                WorldNormal[0] = -WorldNormal[0];
                WorldNormal[1] = -WorldNormal[1];
                WorldNormal[2] = -WorldNormal[2];
            }
            for (const FLOAT* P = Points[0]; P != Cursor && Result->ContactCount < 400; P += 3)
            {
                McdContact* Contact = &Result->Contacts[Result->ContactCount++];
                McdTransformPointUp(CylinderTM, P, Contact->Position);
                Contact->Dims = Dims;
                Contact->Separation = Separation;
                Contact->Element2 = Source->Data;
                Contact->Normal[0] = WorldNormal[0];
                Contact->Normal[1] = WorldNormal[1];
                Contact->Normal[2] = WorldNormal[2];
            }
            Result->Normal[0] += WorldNormal[0];
            Result->Normal[1] += WorldNormal[1];
            Result->Normal[2] += WorldNormal[2];
        }
        FLOAT* RN = Result->Normal;
        const DOUBLE LengthSquared = McdVector3DotUp(RN, RN);
        if (LengthSquared > 0.)
            McdVector3Unit(RN, sqrt(LengthSquared));
        else
        {
            RN[0] = 1.f;
            RN[1] = 0.f;
            RN[2] = 0.f;
        }
        Result->Touch = Result->ContactCount > 0;
        return Result->Touch;
    }

    // 0x001bc710. name invented. clips the segment Start + t * Edge to the box of these half extents, narrowing
    // TMin and TMax; InvEdge holds 1 / Edge (0 where Edge is 0). false when nothing is left.
    UBOOL McdBoxClipSegment(const FLOAT* Radii, const FLOAT* InvEdge, const FLOAT* Edge, FLOAT* TMin, FLOAT* TMax,
        const FLOAT* Start, FLOAT Epsilon)
    {
        for (INT i = 0; i < 3; i++)
        {
            if (fabsf(Edge[i]) < Epsilon)
            {
                if (fabsf(Start[i]) > Radii[i])
                    return 0;
                continue;
            }
            const DOUBLE Center = -McdMul(Start[i], InvEdge[i]);
            const DOUBLE Width = McdMul(fabsf(InvEdge[i]), Radii[i]);
            const FLOAT Low = static_cast<FLOAT>(Center - Width);
            const DOUBLE High = Center + Width;
            if (Low > *TMin)
                *TMin = Low;
            if (High < *TMax)
                *TMax = static_cast<FLOAT>(High);
            if (*TMax < *TMin)
                return 0;
        }
        return 1;
    }

    // 0x001bc7c0. name invented. adds where a triangle edge enters and leaves the box.
    void McdBoxEdgePoints(const FLOAT* InvEdge, const FLOAT* Radii, FLOAT Epsilon, const FLOAT* Edge, const FLOAT* Start,
        FLOAT** Cursor)
    {
        FLOAT TMin = 0.f;
        FLOAT TMax = 1.f;
        if (!McdBoxClipSegment(Radii, InvEdge, Edge, &TMin, &TMax, Start, Epsilon))
            return;
        FLOAT* P = *Cursor;
        *Cursor += 3;
        P[0] = TMin * Edge[0] + Start[0];
        P[1] = TMin * Edge[1] + Start[1];
        P[2] = TMin * Edge[2] + Start[2];
        if (TMax < 1.f)
        {
            P = *Cursor;
            *Cursor += 3;
            P[0] = TMax * Edge[0] + Start[0];
            P[1] = TMax * Edge[1] + Start[1];
            P[2] = TMax * Edge[2] + Start[2];
        }
    }

    // 0x001bc8a0. name invented. adds where the four box edges along axis K pass through the triangle. Cross holds
    // V0 x V1, V1 x V2 and V2 x V0, PlaneDistance is N . V0.
    void McdBoxEdgesThroughTriangle(FLOAT** Cursor, INT K, const FLOAT (*Edges)[3], const FLOAT (*Cross)[3],
        FLOAT PlaneDistance, const McdUserTriangle* Triangle, const FLOAT* Radii)
    {
        const INT A = McdNextAxis(K);
        const INT B = McdNextAxis(A);
        const FLOAT* N = Triangle->Normal;
        const FLOAT Limit = Radii[K];
        const FLOAT Inverse = N[K] != 0.f ? 1.f / N[K] : 0.f;
        const UBOOL Negative = N[K] < 0.f;
        // each edge crossed with axis K, scaled by the box
        FLOAT P[3][3];
        for (INT j = 0; j < 3; j++)
        {
            P[j][A] = Edges[j][B] * Radii[A];
            P[j][B] = -Edges[j][A] * Radii[B];
        }
        const FLOAT QA = N[A] * Radii[A];
        const FLOAT QB = N[B] * Radii[B];
        static const FLOAT Corners[4][2] = { { 1.f, 1.f }, { 1.f, -1.f }, { -1.f, -1.f }, { -1.f, 1.f } };
        for (INT c = 0; c < 4; c++)
        {
            const FLOAT SA = Corners[c][0];
            const FLOAT SB = Corners[c][1];
            UBOOL Inside = 1;
            for (INT j = 0; j < 3 && Inside; j++)
                Inside = ((static_cast<DOUBLE>(Cross[j][K]) - SA * P[j][A] - SB * P[j][B]) < 0.) == Negative;
            if (!Inside)
                continue;
            // pc (engine 0x105bd4d0): in double precision, and with both signs negative the plane's distance is added last
            const DOUBLE Sum = SA < 0.f && SB < 0.f ? static_cast<DOUBLE>(QB) + QA + PlaneDistance
                                                    : static_cast<DOUBLE>(PlaneDistance) - SA * QA - SB * QB;
            const DOUBLE T = Sum * Inverse;
            if (!(T >= -Limit && T <= Limit))
                continue;
            FLOAT* Point = *Cursor;
            Point[K] = static_cast<FLOAT>(T);
            Point[A] = SA * Radii[A];
            Point[B] = SB * Radii[B];
            *Cursor += 3;
        }
    }

    // 0x001bcdb0. name invented. the contact points of a box and a triangle: the enabled triangle edges (flags 4, 8
    // and 0x10) clipped to the box, then the box edges through the triangle.
    void McdBoxTrianglePoints(FLOAT** Cursor, const FLOAT* Radii, const McdUserTriangle* Triangle,
        const FLOAT (*Edges)[3], FLOAT Scale)
    {
        for (INT i = 0; i < 3; i++)
        {
            if (!(Triangle->Flags & (4 << i)))
                continue;
            FLOAT Inverse[3];
            for (INT j = 0; j < 3; j++)
                Inverse[j] = Edges[i][j] != 0.f ? 1.f / Edges[i][j] : 0.f;
            McdBoxEdgePoints(Inverse, Radii, Scale * 1e-6f, Edges[i], Triangle->Vertices[i], Cursor);
        }
        FLOAT Cross[3][3];
        for (INT i = 0; i < 3; i++)
        {
            const FLOAT* U = Triangle->Vertices[i];
            const FLOAT* V = Triangle->Vertices[McdNextAxis(i)];
            Cross[i][0] = static_cast<FLOAT>(McdMul(U[1], V[2]) - McdMul(U[2], V[1]));
            Cross[i][1] = static_cast<FLOAT>(McdMul(U[2], V[0]) - McdMul(U[0], V[2]));
            Cross[i][2] = static_cast<FLOAT>(McdMul(U[0], V[1]) - McdMul(V[0], U[1]));
        }
        const FLOAT* N = Triangle->Normal;
        const FLOAT PlaneDistance = static_cast<FLOAT>(McdVector3Dot(N, Triangle->Vertices[0]));
        for (INT k = 0; k < 3; k++)
            if (N[k] != 0.f)
                McdBoxEdgesThroughTriangle(Cursor, k, Edges, Cross, PlaneDistance, Triangle, Radii);
    }

    // 0x001bd130. name invented. a box of these half extents at the origin against a triangle; Edges holds V1 - V0,
    // V2 - V1 and V0 - V2. tests the triangle normal, the box axes and each box axis crossed with each edge, and
    // keeps the one the shapes are furthest apart on. true when contact points were found. triangle flag 1 takes
    // the normal from that axis, otherwise it is always the triangle's.
    UBOOL McdBoxTriangleIntersect(FLOAT* Separation, FLOAT* Normal, FLOAT* Depth, FLOAT** Cursor, _WORD* Dims,
        FLOAT Padding, const FLOAT* Radii, const McdUserTriangle* Triangle, const FLOAT (*Edges)[3], FLOAT Scale)
    {
        const FLOAT Pad = Padding < 0.f ? 0.f : Padding;
        const FLOAT PadSquared = Pad * Pad;
        FLOAT BestScale = 1.f;
        const FLOAT* N = Triangle->Normal;
        const FLOAT* V0 = Triangle->Vertices[0];
        const FLOAT AbsN[3] = { fabsf(N[0]), fabsf(N[1]), fabsf(N[2]) };
        // pc (engine 0x105bc6b0): the distances are in double precision and rounded where they are kept
        const FLOAT Extent = static_cast<FLOAT>(McdVector3Dot(AbsN, Radii));
        const DOUBLE Distance = McdVector3Dot(N, V0);
        FLOAT Best = static_cast<FLOAT>(fabs(Distance) - Extent);
        FLOAT BestDepth = static_cast<FLOAT>(-fabs(Distance));
        FLOAT Sign = Distance > 0. ? -1.f : 1.f;
        // 3 is the triangle normal, 0xc | i box axis i, i << 2 | j box axis j crossed with edge i
        BYTE Axis = 3;
        if (Best > Padding)
            return 0;
        if (!(Triangle->Flags & 2) && Sign < 0.f)
        {
            // behind a one sided triangle: pushed out through its front
            Sign = 1.f;
            Best = -Best - (Extent + Extent);
        }
        Normal[0] = Sign * N[0];
        Normal[1] = Sign * N[1];
        Normal[2] = Sign * N[2];
        *Depth = static_cast<FLOAT>(McdVector3Dot(Normal, V0));
        *Dims = static_cast<_WORD>(((AbsN[2] < 0.0001f) + (AbsN[1] < 0.0001f) + (AbsN[0] < 0.0001f)) | 0x200);

        // box axes not already close to the normal
        const FLOAT Limit = 1.f - Padding;
        FLOAT Min[3];
        for (INT i = 0; i < 3; i++)
        {
            if (fabsf(N[i]) > Limit)
                continue;
            Min[i] = V0[i];
            FLOAT Max = V0[i];
            for (INT v = 1; v < 3; v++)
            {
                const FLOAT X = Triangle->Vertices[v][i];
                if (X < Min[i])
                    Min[i] = X;
                if (Max < X)
                    Max = X;
            }
            const DOUBLE Mid = (static_cast<DOUBLE>(Max) + Min[i]) * 0.5;
            const DOUBLE Gap = fabs(Mid) - ((static_cast<DOUBLE>(Max) - Min[i]) * 0.5 + Radii[i]);
            if (Gap > Best)
            {
                Best = static_cast<FLOAT>(Gap);
                BestDepth = static_cast<FLOAT>(-Radii[i] - Gap);
                Sign = static_cast<FLOAT>(Mid) > 0.f ? -1.f : 1.f;
                Axis = static_cast<BYTE>(i | 0xc);
                if (Gap > Padding)
                    return 0;
            }
        }

        // box axes crossed with the edges
        FLOAT AbsE[3][3];
        FLOAT LengthSquared[3];
        for (INT i = 0; i < 3; i++)
        {
            for (INT j = 0; j < 3; j++)
                AbsE[i][j] = fabsf(Edges[i][j]);
            LengthSquared[i] = static_cast<FLOAT>(i == 0 ? McdVector3Dot(Edges[i], Edges[i]) : McdVector3DotUp(Edges[i], Edges[i]));
        }
        for (INT i = 0; i < 3; i++)
        {
            const FLOAT* E = Edges[i];
            const FLOAT* Other = Edges[McdNextAxis(i)];
            const FLOAT* V = Triangle->Vertices[i];
            const DOUBLE MinSquared = McdMul(PadSquared, LengthSquared[i]);
            for (INT j = 0; j < 3; j++)
            {
                const INT A = McdNextAxis(j);
                const INT B = McdNextAxis(A);
                const DOUBLE Half = (McdMul(Other[A], E[B]) - McdMul(Other[B], E[A])) * 0.5;
                const FLOAT AbsHalf = static_cast<FLOAT>(fabs(Half));
                const FLOAT Reach = static_cast<FLOAT>(McdMul(Radii[B], AbsE[i][A]) + McdMul(Radii[A], AbsE[i][B]) + AbsHalf);
                const FLOAT Center = static_cast<FLOAT>(McdMul(V[A], E[B]) - McdMul(V[B], E[A]) + Half);
                const DOUBLE AxisSquared = LengthSquared[i] - McdMul(AbsE[i][j], AbsE[i][j]);
                if (!(AxisSquared > MinSquared))
                    continue;
                const DOUBLE Length = sqrt(AxisSquared);
                const DOUBLE Inverse = Length == 0. ? 0. : 1. / Length;
                const DOUBLE Projected = fabsf(Center) * Inverse;
                const DOUBLE Gap = Projected - Inverse * Reach;
                if (!(Gap - Best > Pad))
                    continue;
                Best = static_cast<FLOAT>(Gap);
                BestDepth = static_cast<FLOAT>(Inverse * AbsHalf - Projected);
                Sign = Center > 0.f ? -1.f : 1.f;
                Axis = static_cast<BYTE>((i << 2) | j);
                BestScale = static_cast<FLOAT>(Inverse);
                if (Best > Padding)
                    return 0;
            }
        }

        *Separation = Best;
        if (Triangle->Flags & 1)
        {
            if ((Axis & 0xc) == 0xc)
            {
                const INT K = Axis & 3;
                Normal[0] = Normal[1] = Normal[2] = 0.f;
                Normal[K] = Sign;
                *Depth = -Radii[K] - Best;
                // the triangle vertices touching the face
                const DOUBLE Lowest = Min[K];
                const INT Count = (V0[K] - Lowest <= Pad) + (Triangle->Vertices[1][K] - Lowest <= Pad)
                    + (Triangle->Vertices[2][K] - Lowest <= Pad);
                *Dims = static_cast<_WORD>(((Count << 8) - 0x100) | 2);
            }
            else if (Axis != 3)
            {
                const FLOAT* E = Edges[(Axis >> 2) & 3];
                const INT J = Axis & 3;
                const INT A = McdNextAxis(J);
                const INT B = McdNextAxis(A);
                FLOAT Direction[3];
                Direction[J] = 0.f;
                if (Sign > 0.f)
                {
                    Direction[A] = E[B];
                    Direction[B] = -E[A];
                }
                else
                {
                    Direction[A] = -E[B];
                    Direction[B] = E[A];
                }
                Normal[0] = Direction[0];
                Normal[1] = Direction[1];
                Normal[2] = Direction[2];
                *Depth = BestDepth;
                *Dims = 0x101;
                Normal[0] = BestScale * Normal[0];
                Normal[1] = BestScale * Normal[1];
                Normal[2] = BestScale * Normal[2];
            }
        }
        if (Axis == 3)
            *Depth -= Best;
        FLOAT* const Start = *Cursor;
        McdBoxTrianglePoints(Cursor, Radii, Triangle, Edges, Scale);
        return *Cursor != Start;
    }

    // 0x001bd930. the box against each triangle the list hands out near it, at most 400 contacts.
    INT McdBoxTriangleListIntersect(McdModelPair* Pair, McdIntersectResult* Result)
    {
        McdBox* Box = reinterpret_cast<McdBox*>(McdModelGetGeometry(Pair->Model1));
        McdTriangleList* List = reinterpret_cast<McdTriangleList*>(McdModelGetGeometry(Pair->Model2));
        const FLOAT Padding = McdModelGetPadding(Pair->Model2) + McdModelGetPadding(Pair->Model1);
        const FLOAT* BoxTM = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* ListTM = McdModelGetTransformPtr(Pair->Model2);
        McdFramework* Framework = Pair->Model1->Framework;
        Result->ContactCount = 0;
        Result->Touch = 0;
        const FLOAT* Radii = McdBoxGetRadii(Box);
        const FLOAT D[3] = { BoxTM[12] - ListTM[12], BoxTM[13] - ListTM[13], BoxTM[14] - ListTM[14] };
        FLOAT LocalCenter[3];
        LocalCenter[0] = static_cast<FLOAT>(McdVector3DotSecondLast(D, ListTM));
        LocalCenter[1] = static_cast<FLOAT>(McdVector3Dot(D, ListTM + 4));
        LocalCenter[2] = static_cast<FLOAT>(McdVector3Dot(D, ListTM + 8));
        FLOAT BoundCenter[3];
        FLOAT BoundRadius;
        McdBoxGetBSphere(Box, BoundCenter, &BoundRadius);
        // the xbox allocates the triangles on the stack
        TArray<McdUserTriangle> Triangles;
        Triangles.Add(List->MaxTriangles);
        List->Triangles = &Triangles[0];
        const INT Count = List->Generator(Pair, List->Triangles, LocalCenter, BoundRadius + Padding, List->MaxTriangles);
        Result->Normal[0] = Result->Normal[1] = Result->Normal[2] = 0.f;
        if (!Count)
            return 0;
        McdContact* Contact = Result->Contacts;
        // the list's transform in the box's frame
        // pc (engine 0x105bc180): worked out here, each row summed in its own order
        FLOAT TM[16] = {};
        const FLOAT Apart[3] = { ListTM[12] - BoxTM[12], ListTM[13] - BoxTM[13], ListTM[14] - BoxTM[14] };
        for (INT k = 0; k < 3; k++)
        {
            const FLOAT* Row = BoxTM + k * 4;
            TM[k] = static_cast<FLOAT>(McdVector3DotUp(ListTM, Row));
            TM[4 + k] = static_cast<FLOAT>(McdVector3DotSecondLast(ListTM + 4, Row));
            TM[8 + k] = static_cast<FLOAT>(McdVector3Dot(ListTM + 8, Row));
            TM[12 + k] = static_cast<FLOAT>(k == 0 ? McdVector3Dot(Apart, Row) : McdVector3DotSecondLast(Apart, Row));
        }
        TM[15] = 1.f;
        for (INT i = 0; i < Count; i++)
        {
            const McdUserTriangle* Source = &List->Triangles[i];
            FLOAT V[3][3];
            for (INT j = 0; j < 3; j++)
                McdTransformPointUp(TM, Source->Vertices[j], V[j]);
            FLOAT N[3];
            McdTransformVectorUp(TM, Source->Normal, N);
            McdUserTriangle Triangle;
            Triangle.Vertices[0] = V[0];
            Triangle.Vertices[1] = V[1];
            Triangle.Vertices[2] = V[2];
            Triangle.Normal = N;
            Triangle.Data = Source->Data;
            Triangle.Flags = Source->Flags;
            FLOAT Edges[3][3];
            for (INT k = 0; k < 3; k++)
            {
                Edges[0][k] = V[1][k] - V[0][k];
                Edges[1][k] = V[2][k] - V[1][k];
                Edges[2][k] = V[0][k] - V[2][k];
            }
            // 6 edge points and 12 box edge points at most
            FLOAT Points[12][3];
            FLOAT* Cursor = Points[0];
            FLOAT Separation;
            FLOAT Normal[3];
            FLOAT Depth;
            _WORD Dims;
            if (!McdBoxTriangleIntersect(&Separation, Normal, &Depth, &Cursor, &Dims, Padding, Radii, &Triangle, Edges,
                    Framework->Scale))
                continue;
            FLOAT WorldNormal[3];
            McdTransformVectorUp(BoxTM, Normal, WorldNormal);
            for (const FLOAT* P = Points[0]; P != Cursor && Result->ContactCount < 400; P += 3)
            {
                McdTransformPointUp(BoxTM, P, Contact->Position);
                Contact->Dims = Dims;
                Contact->Separation = Separation;
                Contact->Element2 = Source->Data;
                Contact->Normal[0] = WorldNormal[0];
                Contact->Normal[1] = WorldNormal[1];
                Contact->Normal[2] = WorldNormal[2];
                Contact++;
                Result->ContactCount++;
            }
            Result->Normal[0] += WorldNormal[0];
            Result->Normal[1] += WorldNormal[1];
            Result->Normal[2] += WorldNormal[2];
        }
        if (Result->ContactCount > 0)
        {
            FLOAT* RN = Result->Normal;
            const DOUBLE LengthSquared = McdVector3DotUp(RN, RN);
            if (LengthSquared > 0.)
                McdVector3Unit(RN, sqrt(LengthSquared));
            else
            {
                RN[0] = 1.f;
                RN[1] = 0.f;
                RN[2] = 0.f;
            }
            Result->Touch = 1;
        }
        else
            Result->Touch = 0;
        return Result->Touch;
    }

    // 0x001bde60. the point nearest the origin on the segment from Start along Edge, given ToOrigin = -Start. true
    // when it lies inside the segment.
    UBOOL McdClosestPointOnSegment(const FLOAT* ToOrigin, const FLOAT* Edge, const FLOAT* Start, FLOAT* Out)
    {
        const DOUBLE Along = McdVector3Dot(Edge, ToOrigin);
        if (Along <= 0.)
        {
            Out[0] = Start[0];
            Out[1] = Start[1];
            Out[2] = Start[2];
            return 0;
        }
        // pc (engine 0x105be2d0): the first component of the point is not rounded before Start is added
        const FLOAT Dot = static_cast<FLOAT>(Along);
        const DOUBLE LengthSquared = McdVector3DotUp(Edge, Edge);
        if (!(Dot < LengthSquared))
        {
            Out[0] = Start[0] + Edge[0];
            Out[1] = Start[1] + Edge[1];
            Out[2] = Start[2] + Edge[2];
            return 0;
        }
        const DOUBLE T = Dot / LengthSquared;
        Out[0] = static_cast<FLOAT>(T * Edge[0] + Start[0]);
        Out[1] = static_cast<FLOAT>(T * Edge[1]) + Start[1];
        Out[2] = static_cast<FLOAT>(T * Edge[2]) + Start[2];
        return 1;
    }

    // 0x001bdfb0. name invented. a sphere of Radius at the origin against a triangle; Edges holds V1 - V0, V2 - V1
    // and V0 - V2. true on a contact, with the position, the normal towards the sphere, the separation and the
    // dimensions of the touching features (3 for the sphere, then 2 face, 1 edge or 0 vertex).
    UBOOL McdSphereTriangleIntersect(const McdUserTriangle* Triangle, FLOAT* Separation, FLOAT* Normal, FLOAT* Position,
        _WORD* Dims, FLOAT Padding, FLOAT Radius, const FLOAT (*Edges)[3], FLOAT Scale)
    {
        const FLOAT Epsilon = Scale * 1e-6f;
        const FLOAT* N = Triangle->Normal;
        const FLOAT* V0 = Triangle->Vertices[0];
        const FLOAT* V1 = Triangle->Vertices[1];
        const FLOAT* V2 = Triangle->Vertices[2];
        const DOUBLE Along = McdVector3Dot(N, V0);
        const FLOAT Distance = static_cast<FLOAT>(Along);
        const DOUBLE Above = fabs(Along) - Radius;
        const FLOAT Gap = static_cast<FLOAT>(Above);
        if (Above > Padding)
            return 0;
        // which side of each edge the origin's projection is on
        // pc (engine 0x105bdf50): the first of the three is not rounded
        const DOUBLE Side0 = (McdMul(V1[0], V0[2]) - McdMul(V1[2], V0[0])) * N[1]
            + (McdMul(V1[1], V0[0]) - McdMul(V1[0], V0[1])) * N[2] + (McdMul(V1[2], V0[1]) - McdMul(V1[1], V0[2])) * N[0];
        const FLOAT Side1 = static_cast<FLOAT>(
            (McdMul(V2[0], V1[2]) - McdMul(V2[2], V1[0])) * N[1] + (McdMul(V2[1], V1[0]) - McdMul(V2[0], V1[1])) * N[2]
            + (McdMul(V2[2], V1[1]) - McdMul(V2[1], V1[2])) * N[0]);
        const FLOAT Side2 = static_cast<FLOAT>(
            (McdMul(V0[0], V2[2]) - McdMul(V0[2], V2[0])) * N[1] + (McdMul(V0[1], V2[0]) - McdMul(V0[0], V2[1])) * N[2]
            + (McdMul(V0[2], V2[1]) - McdMul(V0[1], V2[2])) * N[0]);
        if ((Side0 > -Epsilon && Side1 > -Epsilon && Side2 > -Epsilon) || (Side0 < Epsilon && Side1 < Epsilon && Side2 < Epsilon))
        {
            Position[0] = Distance * N[0];
            Position[1] = Distance * N[1];
            Position[2] = Distance * N[2];
            *Dims = 0x203;
            if (!(Triangle->Flags & 2))
            {
                Normal[0] = N[0];
                Normal[1] = N[1];
                Normal[2] = N[2];
                *Separation = -Distance - Radius;
                return 1;
            }
            // a two sided triangle pushes the sphere out the side it is on
            const FLOAT Sign = Distance > 0.f ? -1.f : 1.f;
            Normal[0] = Sign * N[0];
            Normal[1] = Sign * N[1];
            Normal[2] = Sign * N[2];
            *Separation = Gap;
            return 1;
        }
        FLOAT Best = FLT_MAX;
        for (INT i = 0; i < 3; i++)
        {
            const FLOAT* V = Triangle->Vertices[i];
            const FLOAT Start[3] = { V[0], V[1], V[2] };
            const FLOAT ToOrigin[3] = { -Start[0], -Start[1], -Start[2] };
            FLOAT Point[3];
            const UBOOL OnEdge = McdClosestPointOnSegment(ToOrigin, Edges[i], Start, Point);
            const DOUBLE DistanceSquared = McdVector3Dot(Point, Point);
            if (DistanceSquared < Best)
            {
                Best = static_cast<FLOAT>(DistanceSquared);
                Position[0] = Point[0];
                Position[1] = Point[1];
                Position[2] = Point[2];
                *Dims = static_cast<_WORD>((OnEdge << 8) | 3);
            }
        }
        if (McdMul(Radius, Radius) < Best)
            return 0;
        const FLOAT Length = sqrtf(Best);
        // pc (engine 0x105be280): only the last component is scaled by the unrounded inverse
        const DOUBLE Inverse = 1. / Length;
        Normal[0] = -Position[0] * static_cast<FLOAT>(Inverse);
        Normal[1] = -Position[1] * static_cast<FLOAT>(Inverse);
        Normal[2] = static_cast<FLOAT>(-Position[2] * Inverse);
        *Separation = Length - Radius;
        return 1;
    }

    // 0x001be320. the sphere against each triangle the list hands out near it, at most 200 contacts.
    INT McdSphereTriangleListIntersect(McdModelPair* Pair, McdIntersectResult* Result)
    {
        McdSphere* Sphere = reinterpret_cast<McdSphere*>(McdModelGetGeometry(Pair->Model1));
        McdTriangleList* List = reinterpret_cast<McdTriangleList*>(McdModelGetGeometry(Pair->Model2));
        McdFramework* Framework = Pair->Model1->Framework;
        const FLOAT Radius = McdSphereGetRadius(Sphere);
        const FLOAT* Center = McdModelGetTransformPtr(Pair->Model1) + 12;
        const FLOAT* ListTM = McdModelGetTransformPtr(Pair->Model2);
        // the list's transform moved so the sphere is at the origin
        FLOAT TM[16];
        McdMatrix4Copy(TM, ListTM);
        TM[12] -= Center[0];
        TM[13] -= Center[1];
        TM[14] -= Center[2];
        const FLOAT Padding = McdModelGetPadding(Pair->Model2) + McdModelGetPadding(Pair->Model1);
        // the xbox allocates the triangles on the stack
        TArray<McdUserTriangle> Triangles;
        Triangles.Add(List->MaxTriangles);
        List->Triangles = &Triangles[0];
        const FLOAT D[3] = { Center[0] - ListTM[12], Center[1] - ListTM[13], Center[2] - ListTM[14] };
        FLOAT LocalCenter[3];
        for (INT k = 0; k < 3; k++)
            LocalCenter[k] = static_cast<FLOAT>(McdVector3Dot(D, ListTM + k * 4));
        const INT Count = List->Generator(Pair, List->Triangles, LocalCenter, Padding + Radius, List->MaxTriangles);
        Result->ContactCount = 0;
        Result->Touch = 0;
        Result->Normal[0] = Result->Normal[1] = Result->Normal[2] = 0.f;
        if (!Count)
            return 0;
        McdContact* Contact = Result->Contacts;
        for (INT i = 0; i < Count && Result->ContactCount < 200; i++)
        {
            const McdUserTriangle* Source = &List->Triangles[i];
            FLOAT V[3][3];
            // pc (engine 0x105bda60): each component is summed in its own order
            static const INT Last[3][3] = { { 0, 1, 1 }, { 2, 2, 2 }, { 2, 0, 0 } };
            for (INT j = 0; j < 3; j++)
                for (INT k = 0; k < 3; k++)
                    V[j][k] = static_cast<FLOAT>(McdRotatedComponent(TM, k, Source->Vertices[j], Last[j][k]) + TM[12 + k]);
            FLOAT N[3];
            for (INT k = 0; k < 3; k++)
                N[k] = static_cast<FLOAT>(McdRotatedComponent(TM, k, Source->Normal, k == 0 ? 0 : 2));
            McdUserTriangle Triangle;
            Triangle.Vertices[0] = V[0];
            Triangle.Vertices[1] = V[1];
            Triangle.Vertices[2] = V[2];
            Triangle.Normal = N;
            Triangle.Data = Source->Data;
            Triangle.Flags = Source->Flags;
            FLOAT Edges[3][3];
            for (INT k = 0; k < 3; k++)
            {
                Edges[0][k] = V[1][k] - V[0][k];
                Edges[1][k] = V[2][k] - V[1][k];
                Edges[2][k] = V[0][k] - V[2][k];
            }
            FLOAT Separation;
            FLOAT Normal[3];
            FLOAT Position[3] = {};
            _WORD Dims = 0;
            if (!McdSphereTriangleIntersect(&Triangle, &Separation, Normal, Position, &Dims, Padding, Radius, Edges, Framework->Scale))
                continue;
            Contact->Position[0] = Position[0] + Center[0];
            Contact->Position[1] = Position[1] + Center[1];
            Contact->Position[2] = Position[2] + Center[2];
            Contact->Dims = Dims;
            Contact->Normal[0] = Normal[0];
            Contact->Normal[1] = Normal[1];
            Contact->Normal[2] = Normal[2];
            Contact->Separation = Separation;
            Result->Normal[0] += Normal[0];
            Result->Normal[1] += Normal[1];
            Result->Normal[2] += Normal[2];
            Contact->Element2 = Source->Data;
            Contact++;
            Result->ContactCount++;
        }
        FLOAT* RN = Result->Normal;
        const DOUBLE LengthSquared = McdVector3DotUp(RN, RN);
        if (LengthSquared > 0.)
            McdVector3Unit(RN, sqrt(LengthSquared));
        else
        {
            RN[0] = 1.f;
            RN[1] = 0.f;
            RN[2] = 0.f;
        }
        Result->Touch = Result->ContactCount > 0;
        return Result->Touch;
    }

    // the half width the safe time tests give a cylinder or sphere of this radius as a box (name invented)
    inline FLOAT McdSafeTimeBoxRadius(FLOAT Radius)
    {
        // pc (engine 0x105c8260 and its like): in double precision
        return static_cast<FLOAT>(2. / (sqrt(2.) + 1.) * Radius);
    }

    // the same for the second shape of a pair of round ones (name invented).
    // pc (engine 0x105c2870, 0x105c2e70): from the factor rounded to a float
    inline FLOAT McdSafeTimeBoxRadius2(FLOAT Radius)
    {
        return static_cast<FLOAT>(McdMul(static_cast<FLOAT>(2. / (sqrt(2.) + 1.)), Radius));
    }

    // 0x001bf2f0. both cylinders as boxes. the second box takes the first cylinder's size too.
    INT McdCylinderCylinderSafeTime(McdModelPair* Pair, FLOAT MaxTime, McdSafeTimeResult* Result)
    {
        Result->Pair = Pair;
        Result->Time = MaxTime;
        McdCylinder* Cylinder = reinterpret_cast<McdCylinder*>(McdModelGetGeometry(Pair->Model1));
        McdModelGetGeometry(Pair->Model2);
        const FLOAT* V1 = McdModelGetLinearVelocityPtr(Pair->Model1);
        const FLOAT* V2 = McdModelGetLinearVelocityPtr(Pair->Model2);
        const FLOAT W1 = McdSafeTimeBoxRadius(McdSphereGetRadius(reinterpret_cast<McdSphere*>(Cylinder)));
        const FLOAT H1 = McdCylinderGetHalfHeight(Cylinder);
        const FLOAT W2 = McdSafeTimeBoxRadius2(McdSphereGetRadius(reinterpret_cast<McdSphere*>(Cylinder)));
        const FLOAT H2 = McdCylinderGetHalfHeight(Cylinder);
        const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
        const FLOAT Radii1[3] = { W1, W1, H1 };
        const FLOAT Radii2[3] = { W2, W2, H2 };
        FLOAT Time;
        const UBOOL Hit = McdBoxBoxSweep(Radii1, TM1, V1, Radii2, TM2, V2, MaxTime, &Time);
        Result->Time = Hit ? Time : MaxTime;
        return Hit;
    }

    // 0x001c1e80. the cylinder and the sphere as boxes.
    INT McdCylinderSphereSafeTime(McdModelPair* Pair, FLOAT MaxTime, McdSafeTimeResult* Result)
    {
        Result->Pair = Pair;
        Result->Time = MaxTime;
        McdCylinder* Cylinder = reinterpret_cast<McdCylinder*>(McdModelGetGeometry(Pair->Model1));
        McdSphere* Sphere = reinterpret_cast<McdSphere*>(McdModelGetGeometry(Pair->Model2));
        const FLOAT* V1 = McdModelGetLinearVelocityPtr(Pair->Model1);
        const FLOAT* V2 = McdModelGetLinearVelocityPtr(Pair->Model2);
        const FLOAT W1 = McdSafeTimeBoxRadius(McdSphereGetRadius(reinterpret_cast<McdSphere*>(Cylinder)));
        const FLOAT H1 = McdCylinderGetHalfHeight(Cylinder);
        const FLOAT W2 = McdSafeTimeBoxRadius2(McdSphereGetRadius(Sphere));
        const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
        const FLOAT Radii1[3] = { W1, W1, H1 };
        const FLOAT Radii2[3] = { W2, W2, W2 };
        FLOAT Time;
        const UBOOL Hit = McdBoxBoxSweep(Radii1, TM1, V1, Radii2, TM2, V2, MaxTime, &Time);
        Result->Time = Hit ? Time : MaxTime;
        return Hit;
    }

    // 0x001be800. the nearest of the end caps and the side, with T a fraction of the segment. a start inside hits at
    // distance 0 with the z axis as its normal.
    INT McdCylinderLineSegIntersect(McdModel* Model, const FLOAT* P0, const FLOAT* P1, McdLineSegResult* Result)
    {
        const FLOAT* TM = McdModelGetTransformPtr(Model);
        McdCylinder* Cylinder = reinterpret_cast<McdCylinder*>(McdModelGetGeometry(Model));
        const FLOAT Radius = McdSphereGetRadius(reinterpret_cast<McdSphere*>(Cylinder));
        const FLOAT H = McdCylinderGetHalfHeight(Cylinder);
        if (H < 1e-6f)
            return 0;
        // pc (engine 0x105be410): in double precision, each value rounded where it is stored
        FLOAT L0[3];
        FLOAT L1[3];
        McdInverseTransformPoint(TM, P0, L0);
        const DOUBLE EndZ = McdInverseTransformPoint(TM, P1, L1);
        const FLOAT D[3] = { L1[0] - L0[0], L1[1] - L0[1], static_cast<FLOAT>(EndZ - L0[2]) };
        FLOAT Best = FLT_MAX;
        FLOAT N[3] = { 0.f, 0.f, 0.f };
        const FLOAT Rho = static_cast<FLOAT>(McdMul(L0[1], L0[1]) + McdMul(L0[0], L0[0]));
        const FLOAT RadiusSquared = Radius * Radius;
        if (Rho <= RadiusSquared && L0[2] <= H && -H <= L0[2])
        {
            Best = 0.f;
            N[2] = 1.f;
        }
        else
        {
            // the end caps
            if (fabsf(D[2]) > 1e-6f)
            {
                const FLOAT Inv = 1.f / D[2];
                for (INT Side = 1; Side >= -1; Side -= 2)
                {
                    const DOUBLE Along = (static_cast<DOUBLE>(Side * H) - L0[2]) * Inv;
                    const FLOAT T = static_cast<FLOAT>(Along);
                    if (Along >= 0.0 && T < Best)
                    {
                        const DOUBLE Y = McdMul(T, D[1]) + L0[1];
                        const DOUBLE X = McdMul(T, D[0]) + L0[0];
                        if (X * X + Y * Y <= RadiusSquared)
                        {
                            Best = T;
                            N[2] = static_cast<FLOAT>(Side);
                        }
                    }
                }
            }
            // the side
            const FLOAT A = static_cast<FLOAT>(McdMul(D[1], D[1]) + McdMul(D[0], D[0]));
            const DOUBLE TwoB = (McdMul(D[1], L0[1]) + McdMul(D[0], L0[0])) * 2.0;
            const FLOAT B = static_cast<FLOAT>(TwoB);
            const DOUBLE Discriminant = TwoB * B - (static_cast<DOUBLE>(Rho) - RadiusSquared) * A * 4.0;
            if (Discriminant >= 0.0 && fabsf(A) > 1e-12f)
            {
                const FLOAT Root = static_cast<FLOAT>(sqrt(static_cast<DOUBLE>(static_cast<FLOAT>(Discriminant))));
                const FLOAT TwoA = A + A;
                for (INT Side = 0; Side < 2; Side++)
                {
                    const DOUBLE Along = (Side == 0 ? static_cast<DOUBLE>(Root) - B : -static_cast<DOUBLE>(B) - Root) / TwoA;
                    const FLOAT T = static_cast<FLOAT>(Along);
                    if (Along >= 0.0 && T < Best)
                    {
                        const DOUBLE Z = McdMul(D[2], T) + L0[2];
                        if (Z <= H && Z >= -H)
                        {
                            Best = T;
                            N[2] = 0.f;
                        }
                    }
                }
            }
            if (!(Best < 1.f))
                return 0;
        }
        const FLOAT Local[2] = { static_cast<FLOAT>(McdMul(D[0], Best) + L0[0]), static_cast<FLOAT>(McdMul(D[1], Best) + L0[1]) };
        const DOUBLE LocalZ = static_cast<DOUBLE>(D[2] * Best) + L0[2];
        Result->Position[0] = static_cast<FLOAT>(McdMul(Local[0], TM[0]) + LocalZ * TM[8] + McdMul(Local[1], TM[4]) + TM[12]);
        for (INT i = 1; i < 3; i++)
            Result->Position[i] = static_cast<FLOAT>(LocalZ * TM[8 + i] + McdMul(Local[1], TM[4 + i])
                + McdMul(Local[0], TM[i]) + TM[12 + i]);
        Result->Distance = static_cast<FLOAT>(sqrt(McdVector3Dot(D, D)) * Best);
        if (N[2] == 0.f)
        {
            N[0] = Local[0];
            N[1] = Local[1];
            const DOUBLE Across = sqrt(McdVector3Dot(N, N));
            if (Across != 0.0)
                McdVector3Unit(N, Across);
        }
        for (INT i = 0; i < 3; i++)
            Result->Normal[i] = static_cast<FLOAT>(McdRotatedComponent(TM, i, N, i == 0 ? 1 : 0));
        return 1;
    }

    // 0x001c1c20. name invented. a sphere at Center in the cylinder's frame against the cylinder: the deepest of its
    // end faces, its side and, outside both, its nearest rim point. false when that is more than Padding apart or
    // the centre is deeper than the radius. Normal points from the sphere to the cylinder and Position is the
    // sphere's point along it. Curvature gets the cylinder's radius for the side, else 0.
    UBOOL McdCylinderSphereContact(FLOAT* Separation, FLOAT* Normal, FLOAT* Position, _WORD* Dims, FLOAT* Curvature,
        FLOAT Padding, FLOAT CylinderRadius, FLOAT HalfHeight, FLOAT Radius, const FLOAT* Center)
    {
        // 0 an end face, 1 the side, 2 the rim
        INT Feature = 0;
        const FLOAT AbsZ = fabsf(Center[2]);
        // pc (engine 0x105c29f0): the distances are compared before they are rounded
        FLOAT Best = static_cast<FLOAT>(static_cast<DOUBLE>(AbsZ) - Radius - HalfHeight);
        if (Best > Padding)
            return 0;
        const DOUBLE AcrossRoot = sqrt(McdMul(Center[0], Center[0]) + McdMul(Center[1], Center[1]));
        const FLOAT Across = static_cast<FLOAT>(AcrossRoot);
        const DOUBLE Side = AcrossRoot - CylinderRadius - Radius;
        if (Side > Best)
        {
            Best = static_cast<FLOAT>(Side);
            Feature = 1;
            if (Side > Padding)
                return 0;
        }
        if (-Radius > Best)
            return 0;
        FLOAT Rim[3];
        if (Across > CylinderRadius && AbsZ > HalfHeight)
        {
            const FLOAT Scale = CylinderRadius / Across;
            const FLOAT Z = Center[2] > 0.f ? HalfHeight : -HalfHeight;
            Rim[0] = static_cast<FLOAT>(McdMul(Scale, Center[0]) - Center[0]);
            Rim[1] = static_cast<FLOAT>(Scale * Center[1]) - Center[1];
            Rim[2] = Z - Center[2];
            const DOUBLE Length = sqrt(McdVector3Dot(Rim, Rim));
            if (Length != 0.)
                McdVector3Unit(Rim, Length);
            const DOUBLE Distance = Length - Radius;
            if (Distance > Best)
            {
                Best = static_cast<FLOAT>(Distance);
                Feature = 2;
                if (Distance > Padding)
                    return 0;
            }
        }
        *Separation = Best;
        if (Feature == 0)
        {
            Normal[2] = Center[2] > 0.f ? -1.f : 1.f;
            Normal[0] = 0.f;
            Normal[1] = 0.f;
            *Dims = 0x302;
            *Curvature = 0.f;
        }
        else if (Feature == 1)
        {
            const DOUBLE Inverse = Across != 0.f ? 1. / Across : 0.;
            Normal[2] = 0.f;
            Normal[0] = static_cast<FLOAT>(-(Inverse * Center[0]));
            Normal[1] = static_cast<FLOAT>(-(Inverse * Center[1]));
            *Dims = 0x303;
            *Curvature = CylinderRadius;
        }
        else
        {
            Normal[0] = Rim[0];
            Normal[1] = Rim[1];
            Normal[2] = Rim[2];
            *Dims = 0x301;
            *Curvature = 0.f;
        }
        Position[0] = static_cast<FLOAT>(McdMul(Radius, Normal[0]) + Center[0]);
        Position[1] = Radius * Normal[1] + Center[1];
        Position[2] = Radius * Normal[2] + Center[2];
        return 1;
    }

    // 0x001c1fa0. one contact at most.
    INT McdCylinderSphereIntersect(McdModelPair* Pair, McdIntersectResult* Result)
    {
        const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
        const FLOAT Padding1 = McdModelGetPadding(Pair->Model1);
        const FLOAT Padding = McdModelGetPadding(Pair->Model2) + Padding1;
        Result->ContactCount = 0;
        Result->Touch = 0;
        McdCylinder* Cylinder = reinterpret_cast<McdCylinder*>(McdModelGetGeometry(Pair->Model1));
        McdSphere* Sphere = reinterpret_cast<McdSphere*>(McdModelGetGeometry(Pair->Model2));
        // the xbox reads the cylinder's radius through the sphere's radius getter
        const FLOAT CylinderRadius = McdSphereGetRadius(reinterpret_cast<McdSphere*>(Cylinder));
        const FLOAT HalfHeight = McdCylinderGetHalfHeight(Cylinder);
        const FLOAT Radius = McdSphereGetRadius(Sphere);
        FLOAT Rel[16];
        McdMatrix4RelativeTransform(Rel, TM2, TM1);
        FLOAT Separation;
        FLOAT Normal[3];
        FLOAT Position[3];
        _WORD Dims;
        FLOAT Curvature;
        if (!McdCylinderSphereContact(&Separation, Normal, Position, &Dims, &Curvature, Padding, CylinderRadius,
                HalfHeight, Radius, Rel + 12))
            return 0;
        if (Result->ContactMaxCount > 0)
        {
            McdTransformVector(TM1, Normal, Result->Normal);
            McdContact* Contact = Result->Contacts;
            Contact->Dims = Dims;
            Contact->Separation = Separation;
            McdTransformPoint(TM1, Position, Contact->Position);
            Contact->Normal[0] = Result->Normal[0];
            Contact->Normal[1] = Result->Normal[1];
            Contact->Normal[2] = Result->Normal[2];
            Result->ContactCount = 1;
        }
        Result->Touch = 1;
        return 1;
    }

    // 0x001c3090. the cylinder as a box.
    INT McdBoxCylinderSafeTime(McdModelPair* Pair, FLOAT MaxTime, McdSafeTimeResult* Result)
    {
        Result->Pair = Pair;
        Result->Time = MaxTime;
        McdBox* Box = reinterpret_cast<McdBox*>(McdModelGetGeometry(Pair->Model1));
        McdCylinder* Cylinder = reinterpret_cast<McdCylinder*>(McdModelGetGeometry(Pair->Model2));
        const FLOAT* V1 = McdModelGetLinearVelocityPtr(Pair->Model1);
        const FLOAT* V2 = McdModelGetLinearVelocityPtr(Pair->Model2);
        const FLOAT W = McdSafeTimeBoxRadius(McdSphereGetRadius(reinterpret_cast<McdSphere*>(Cylinder)));
        const FLOAT H = McdCylinderGetHalfHeight(Cylinder);
        const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
        const FLOAT Radii2[3] = { W, W, H };
        FLOAT Time;
        const UBOOL Hit = McdBoxBoxSweep(McdBoxGetRadii(Box), TM1, V1, Radii2, TM2, V2, MaxTime, &Time);
        Result->Time = Hit ? Time : MaxTime;
        return Hit;
    }

    // 0x001c4990. a start inside the sphere hits at distance 0.
    INT McdSphereLineSegIntersect(McdModel* Model, const FLOAT* P0, const FLOAT* P1, McdLineSegResult* Result)
    {
        // pc (engine 0x105c5f70): in double precision, each value rounded where it is stored
        McdSphere* Sphere = reinterpret_cast<McdSphere*>(McdModelGetGeometry(Model));
        const FLOAT* TM = McdModelGetTransformPtr(Model);
        const FLOAT C[3] = { TM[12], TM[13], TM[14] };
        const FLOAT Radius = McdSphereGetRadius(Sphere);
        const FLOAT RadiusSquared = Radius * Radius;
        FLOAT D[3] = { P1[0] - P0[0], P1[1] - P0[1], P1[2] - P0[2] };
        const DOUBLE Root = sqrt(McdVector3Dot(D, D));
        const FLOAT Length = static_cast<FLOAT>(Root);
        if (Root < 1e-6f)
            return 0;
        const DOUBLE InvLength = Length != 0.f ? 1.0 / Length : 0.0;
        for (INT i = 0; i < 3; i++)
            D[i] = static_cast<FLOAT>(D[i] * InvLength);
        const DOUBLE X = static_cast<DOUBLE>(C[0]) - P0[0];
        const DOUBLE Y = static_cast<DOUBLE>(C[1]) - P0[1];
        const DOUBLE Z = static_cast<DOUBLE>(C[2]) - P0[2];
        const FLOAT Along = static_cast<FLOAT>(X * D[0] + Z * D[2] + Y * D[1]);
        const FLOAT DistanceSquared = static_cast<FLOAT>(Z * Z + Y * Y + X * X);
        if (DistanceSquared < RadiusSquared)
        {
            Result->Distance = 0.f;
            Result->Position[0] = P0[0];
            Result->Position[1] = P0[1];
            Result->Position[2] = P0[2];
            return 1;
        }
        if (Along < 0.f && DistanceSquared > RadiusSquared)
            return 0;
        const DOUBLE MissSquared = DistanceSquared - McdMul(Along, Along);
        if (MissSquared > RadiusSquared)
            return 0;
        const DOUBLE T = Along - sqrt(RadiusSquared - MissSquared);
        if (T > Length)
            return 0;
        Result->Position[0] = static_cast<FLOAT>(D[0] * T + P0[0]);
        for (INT i = 1; i < 3; i++)
            Result->Position[i] = static_cast<FLOAT>(static_cast<DOUBLE>(static_cast<FLOAT>(D[i] * T)) + P0[i]);
        const DOUBLE InvRadius = Radius != 0.f ? 1.0 / Radius : 0.0;
        for (INT i = 0; i < 3; i++)
            Result->Normal[i] = static_cast<FLOAT>((static_cast<DOUBLE>(Result->Position[i]) - C[i]) * InvRadius);
        Result->Distance = static_cast<FLOAT>(T);
        return 1;
    }

    // 0x001c4bd0. the half space under the plane's z axis; a start under it hits at distance 0.
    INT McdPlaneLineSegIntersect(McdModel* Model, const FLOAT* P0, const FLOAT* P1, McdLineSegResult* Result)
    {
        McdModelGetGeometry(Model);
        const FLOAT* TM = McdModelGetTransformPtr(Model);
        // pc (engine 0x105c61c0): in double precision, each value rounded where it is stored
        FLOAT L0[3];
        FLOAT L1[3];
        McdInverseTransformPoint(TM, P0, L0);
        McdInverseTransformPoint(TM, P1, L1);
        if (L0[2] > 0.f && L1[2] > 0.f)
            return 0;
        if (L0[2] < 0.f)
        {
            Result->Position[0] = P0[0];
            Result->Position[1] = P0[1];
            Result->Position[2] = P0[2];
            Result->Normal[0] = TM[8];
            Result->Normal[1] = TM[9];
            Result->Normal[2] = TM[10];
            Result->Distance = 0.f;
            return 1;
        }
        const FLOAT D[3] = { L1[0] - L0[0], L1[1] - L0[1], L1[2] - L0[2] };
        if (fabsf(D[2]) < 1e-6f && L0[2] > 0.f)
            return 0;
        const FLOAT S = -(L0[2] / D[2]);
        const DOUBLE X = McdMul(D[0], S) + L0[0];
        const DOUBLE Y = McdMul(D[1], S) + L0[1];
        for (INT i = 0; i < 3; i++)
            Result->Position[i] = static_cast<FLOAT>(Y * TM[4 + i] + X * TM[i] + TM[12 + i]);
        Result->Normal[0] = TM[8];
        Result->Normal[1] = TM[9];
        Result->Normal[2] = TM[10];
        Result->Distance = static_cast<FLOAT>(sqrt(McdVector3Dot(D, D)) * S);
        return 1;
    }

    // 0x001c47a0. name invented. where the ray from Origin along Dir enters the box Min..Max, with the face's axis and
    // whether it is the Min side. 2 when the origin is inside (T 0), 1 for a hit, 0 for a miss.
    INT McdBoxRayIntersect(const FLOAT* Min, const FLOAT* Max, const FLOAT* Origin, const FLOAT* Dir, FLOAT* Hit, FLOAT* T,
        SWORD* Face)
    {
        enum { Above, Below, Between };
        INT Side[3];
        FLOAT Plane[3];
        UBOOL Inside = 1;
        for (INT i = 0; i < 3; i++)
        {
            if (Origin[i] < Min[i])
            {
                Side[i] = Below;
                Plane[i] = Min[i];
                Inside = 0;
            }
            else if (Origin[i] > Max[i])
            {
                Side[i] = Above;
                Plane[i] = Max[i];
                Inside = 0;
            }
            else
                Side[i] = Between;
        }
        if (Inside)
        {
            Hit[0] = Origin[0];
            Hit[1] = Origin[1];
            Hit[2] = Origin[2];
            *T = 0.f;
            return 2;
        }
        FLOAT MaxT[3];
        for (INT i = 0; i < 3; i++)
            MaxT[i] = Side[i] == Between || Dir[i] == 0.f ? -1.f
                : static_cast<FLOAT>((static_cast<DOUBLE>(Plane[i]) - Origin[i]) / Dir[i]);
        INT Axis = MaxT[0] < MaxT[1];
        if (MaxT[Axis] < MaxT[2])
            Axis = 2;
        if (MaxT[Axis] < 0.f)
            return 0;
        for (INT i = 0; i < 3; i++)
        {
            if (i == Axis)
                Hit[i] = Plane[i];
            else
            {
                // pc (engine 0x105c5d90): rounded once
                Hit[i] = static_cast<FLOAT>(McdMul(Dir[i], MaxT[Axis]) + Origin[i]);
                if (Hit[i] < Min[i] || Hit[i] > Max[i])
                    return 0;
            }
        }
        Face[0] = static_cast<SWORD>(Axis);
        Face[1] = Side[Axis] == Below;
        *T = MaxT[Axis];
        return 1;
    }

    // 0x001c4e30. a start inside the box hits at distance 0 with the normal left as it was.
    INT McdBoxLineSegIntersect(McdModel* Model, const FLOAT* P0, const FLOAT* P1, McdLineSegResult* Result)
    {
        McdBox* Box = reinterpret_cast<McdBox*>(McdModelGetGeometry(Model));
        const FLOAT* TM = McdModelGetTransformPtr(Model);
        // pc (engine 0x105c5b10): in double precision, each value rounded where it is stored
        FLOAT Local0[3];
        FLOAT Local1[3];
        McdInverseTransformPoint(TM, P0, Local0);
        McdInverseTransformPoint(TM, P1, Local1);
        const FLOAT* Radii = McdBoxGetRadii(Box);
        const FLOAT Max[3] = { Radii[0], Radii[1], Radii[2] };
        const FLOAT Min[3] = { -Radii[0], -Radii[1], -Radii[2] };
        const DOUBLE X = static_cast<DOUBLE>(Local1[0]) - Local0[0];
        const FLOAT Y = Local1[1] - Local0[1];
        const DOUBLE Z = static_cast<DOUBLE>(Local1[2]) - Local0[2];
        const DOUBLE Root = sqrt(Z * Z + McdMul(Y, Y) + X * X);
        const FLOAT Length = static_cast<FLOAT>(Root);
        if (Root < 1e-6f)
            return 0;
        const DOUBLE InvLength = Length != 0.f ? 1.0 / Length : 0.0;
        const FLOAT Dir[3] = { static_cast<FLOAT>(X * InvLength), static_cast<FLOAT>(Y * InvLength), static_cast<FLOAT>(Z * InvLength) };
        FLOAT Hit[3];
        FLOAT T;
        SWORD Face[2];
        const INT Found = McdBoxRayIntersect(Min, Max, Local0, Dir, Hit, &T, Face);
        if (!Found || T > Length)
            return 0;
        for (INT i = 0; i < 3; i++)
            Result->Position[i] = static_cast<FLOAT>(McdRotatedComponent(TM, i, Hit, i == 0 ? 1 : 0) + TM[12 + i]);
        if (Found == 1)
        {
            for (INT i = 0; i < 3; i++)
                Result->Normal[i] = TM[Face[0] * 4 + i];
            if (Face[1])
                for (INT i = 0; i < 3; i++)
                    Result->Normal[i] = -Result->Normal[i];
        }
        Result->Distance = T;
        return 1;
    }

    // 0x001e91b0. the sphere's height over the plane at the speed along the normal, moving towards it or not. false
    // under 0.001 (in the framework's scale) of normal movement.
    INT McdSpherePlaneSafeTime(McdModelPair* Pair, FLOAT MaxTime, McdSafeTimeResult* Result)
    {
        Result->Pair = Pair;
        Result->Time = MaxTime;
        const FLOAT Scale = Pair->Model1->Framework->Scale;
        const FLOAT* V1 = McdModelGetLinearVelocityPtr(Pair->Model1);
        const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* V2 = McdModelGetLinearVelocityPtr(Pair->Model2);
        McdModelGetTransformPtr(Pair->Model2);
        McdSphere* Sphere = reinterpret_cast<McdSphere*>(McdModelGetGeometry(Pair->Model1));
        McdGeometry* Plane = McdModelGetGeometry(Pair->Model2);
        const FLOAT Radius = McdSphereGetRadius(Sphere);
        FLOAT N[3];
        McdPlaneGetNormal(Plane, McdModelGetTransformPtr(Pair->Model2), N);
        const FLOAT V[3] = { V1[0] - V2[0], V1[1] - V2[1], V1[2] - V2[2] };
        // pc (engine 0x105c7d70): in double precision
        const DOUBLE Height = McdPlaneGetDistance(Plane, McdModelGetTransformPtr(Pair->Model2), TM1 + 12);
        const DOUBLE Along = McdVector3Dot(N, V);
        const DOUBLE Part[3] = { N[0] * Along, N[1] * Along, N[2] * Along };
        const DOUBLE Speed = sqrt(Part[2] * Part[2] + Part[1] * Part[1] + Part[0] * Part[0]);
        if (MaxTime * Speed < Scale * 0.001)
            return 0;
        Result->Time = static_cast<FLOAT>((Height - Radius) / Speed);
        return 1;
    }

    // 0x001e9330. the sphere (model 1) against the plane's z axis; one contact on the sphere's deepest point.
    INT McdSpherePlaneIntersect(McdModelPair* Pair, McdIntersectResult* Result)
    {
        const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
        const FLOAT Padding1 = McdModelGetPadding(Pair->Model1);
        const FLOAT Padding2 = McdModelGetPadding(Pair->Model2);
        McdSphere* Sphere = reinterpret_cast<McdSphere*>(McdModelGetGeometry(Pair->Model1));
        McdModelGetGeometry(Pair->Model2);
        Result->ContactCount = 0;
        Result->Touch = 0;
        const FLOAT Radius = McdSphereGetRadius(Sphere);
        const FLOAT* N = TM2 + 8;
        const FLOAT Separation = (TM1[12] - TM2[12]) * N[0] + N[1] * (TM1[13] - TM2[13]) + N[2] * (TM1[14] - TM2[14]) - Radius;
        if (Padding2 + Padding1 < Separation)
            return 0;
        if (Result->ContactMaxCount <= 0)
        {
            Result->Touch = 1;
            return 1;
        }
        McdContact* Contact = Result->Contacts;
        Contact->Dims = 0x203;
        Contact->Normal[0] = N[0];
        Contact->Normal[1] = N[1];
        Contact->Normal[2] = N[2];
        Contact->Separation = Separation;
        Contact->Position[0] = TM1[12] - N[0] * Radius;
        Contact->Position[2] = TM1[14] - N[2] * Radius;
        Contact->Position[1] = TM1[13] - N[1] * Radius;
        Result->Normal[0] = N[0];
        Result->Normal[1] = N[1];
        Result->Normal[2] = N[2];
        Result->ContactCount = 1;
        Result->Touch = 1;
        return 1;
    }

    // 0x001e97a0. the sphere as a box.
    INT McdBoxSphereSafeTime(McdModelPair* Pair, FLOAT MaxTime, McdSafeTimeResult* Result)
    {
        Result->Pair = Pair;
        Result->Time = MaxTime;
        const FLOAT* V1 = McdModelGetLinearVelocityPtr(Pair->Model1);
        const FLOAT* V2 = McdModelGetLinearVelocityPtr(Pair->Model2);
        const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
        McdBox* Box = reinterpret_cast<McdBox*>(McdModelGetGeometry(Pair->Model1));
        McdSphere* Sphere = reinterpret_cast<McdSphere*>(McdModelGetGeometry(Pair->Model2));
        const FLOAT W = McdSafeTimeBoxRadius(McdSphereGetRadius(Sphere));
        const FLOAT Radii2[3] = { W, W, W };
        FLOAT Time;
        const UBOOL Hit = McdBoxBoxSweep(McdBoxGetRadii(Box), TM1, V1, Radii2, TM2, V2, MaxTime, &Time);
        Result->Time = Hit ? Time : MaxTime;
        return Hit;
    }

    // 0x001e9500. name invented. a sphere at Center in the box's frame against a box of these half extents. Normal
    // points from the sphere to the box; a centre inside the box, or within Padding of it, is pushed out through the
    // nearest face.
    UBOOL McdBoxSphereContact(FLOAT* Normal, const FLOAT* Center, const FLOAT* Radii, FLOAT* Separation, FLOAT* Position,
        _WORD* Dims, FLOAT Padding, FLOAT Radius)
    {
        Normal[0] = Normal[1] = Normal[2] = 0.f;
        // pc (engine 0x105c7f40): the offsets are squared before they are rounded
        DOUBLE DistanceSquared = 0.;
        INT Outside = 0;
        for (INT i = 0; i < 3; i++)
        {
            DOUBLE Offset;
            if (Center[i] > Radii[i])
                Offset = static_cast<DOUBLE>(Radii[i]) - Center[i];
            else if (-Radii[i] > Center[i])
                Offset = -static_cast<DOUBLE>(Radii[i]) - Center[i];
            else
                continue;
            Outside++;
            DistanceSquared += Offset * Offset;
            Normal[i] = static_cast<FLOAT>(Offset);
        }
        const DOUBLE Reach = static_cast<DOUBLE>(Padding) + Radius;
        if (DistanceSquared > Reach * Reach)
            return 0;
        if (DistanceSquared > McdMul(Padding, Padding))
        {
            *Dims = static_cast<_WORD>((3 - Outside) | 0x300);
            const FLOAT Distance = static_cast<FLOAT>(sqrt(McdVector3Dot(Normal, Normal)));
            McdVector3Unit(Normal, Distance);
            Position[0] = Normal[0] * Radius + Center[0];
            Position[1] = Normal[1] * Radius + Center[1];
            Position[2] = Normal[2] * Radius + Center[2];
            *Separation = Distance - Radius;
            return 1;
        }
        FLOAT Nearest = FLT_MAX;
        INT Axis = 0;
        FLOAT Sign = 0.f;
        for (INT i = 0; i < 3; i++)
        {
            const DOUBLE ToPositive = fabs(static_cast<DOUBLE>(Radii[i]) - Center[i]);
            if (ToPositive < Nearest)
            {
                Axis = i;
                Nearest = static_cast<FLOAT>(ToPositive);
                Sign = -1.f;
            }
            const DOUBLE ToNegative = fabs(static_cast<DOUBLE>(Radii[i]) + Center[i]);
            if (ToNegative < Nearest)
            {
                Axis = i;
                Nearest = static_cast<FLOAT>(ToNegative);
                Sign = 1.f;
            }
        }
        Normal[Axis] = Sign;
        *Separation = static_cast<FLOAT>(static_cast<DOUBLE>(fabsf(Center[Axis])) - Radii[Axis] - Radius);
        Position[0] = Radius * Normal[0] + Center[0];
        Position[1] = Radius * Normal[1] + Center[1];
        Position[2] = Radius * Normal[2] + Center[2];
        *Dims = 0x302;
        return 1;
    }

    // 0x001e9890. one contact at most.
    INT McdBoxSphereIntersect(McdModelPair* Pair, McdIntersectResult* Result)
    {
        const FLOAT* BoxTM = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* SphereTM = McdModelGetTransformPtr(Pair->Model2);
        const FLOAT Padding = McdModelGetPadding(Pair->Model1) + McdModelGetPadding(Pair->Model2);
        McdBox* Box = reinterpret_cast<McdBox*>(McdModelGetGeometry(Pair->Model1));
        McdSphere* Sphere = reinterpret_cast<McdSphere*>(McdModelGetGeometry(Pair->Model2));
        const FLOAT* Radii = McdBoxGetRadii(Box);
        const FLOAT Radius = McdSphereGetRadius(Sphere);
        Result->ContactCount = 0;
        Result->Touch = 0;
        FLOAT Relative[16];
        McdMatrix4RelativeTransform(Relative, SphereTM, BoxTM);
        FLOAT Normal[3];
        FLOAT Position[3];
        FLOAT Separation;
        _WORD Dims;
        if (!McdBoxSphereContact(Normal, Relative + 12, Radii, &Separation, Position, &Dims, Padding, Radius))
            return 0;
        if (Result->ContactMaxCount > 0)
        {
            McdTransformVector(BoxTM, Normal, Result->Normal);
            McdContact* Contact = Result->Contacts;
            Contact->Dims = Dims;
            Contact->Separation = Separation;
            McdTransformPoint(BoxTM, Position, Contact->Position);
            Contact->Normal[0] = Result->Normal[0];
            Contact->Normal[1] = Result->Normal[1];
            Contact->Normal[2] = Result->Normal[2];
            Result->ContactCount = 1;
        }
        Result->Touch = 1;
        return 1;
    }

    // 0x001ea0c0. the box's lowest corner's height over the plane at the speed into it. false under 0.0001 of
    // movement, with Time left at MaxTime.
    INT McdBoxPlaneSafeTime(McdModelPair* Pair, FLOAT MaxTime, McdSafeTimeResult* Result)
    {
        Result->Pair = Pair;
        McdModelGetGeometry(Pair->Model1);
        McdGeometry* Plane = McdModelGetGeometry(Pair->Model2);
        const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
        const FLOAT* V2 = McdModelGetLinearVelocityPtr(Pair->Model2);
        const FLOAT* V1 = McdModelGetLinearVelocityPtr(Pair->Model1);
        // pc (engine 0x105c8f20): in double precision
        const DOUBLE Z = static_cast<DOUBLE>(V1[2]) - V2[2];
        const FLOAT V[3] = { V1[0] - V2[0], V1[1] - V2[1], static_cast<FLOAT>(Z) };
        if (sqrt(McdVector3SquaredZ(V, Z)) * MaxTime < 0.0001)
        {
            Result->Time = MaxTime;
            return 0;
        }
        FLOAT Down[3];
        McdPlaneGetNormal(Plane, McdModelGetTransformPtr(Pair->Model2), Down);
        for (INT i = 0; i < 3; i++)
            Down[i] *= -1.f;
        FLOAT Corner[3];
        McdBoxMaximumPoint(&Pair->Model1->Instance, Down, Corner);
        Result->Time = static_cast<FLOAT>(McdPlaneGetDistance(Plane, TM2, Corner) / McdVector3Dot(Down, V));
        return 1;
    }

    // 0x001c2140. name invented. narrows Lo..Hi on the line Origin + t * Dir to where z <= 0, with InvZ = 1 / Dir's z.
    // false when nothing is left.
    UBOOL McdClipBelowPlane(const FLOAT* Origin, const FLOAT* Dir, FLOAT* Lo, FLOAT* Hi, FLOAT InvZ)
    {
        const FLOAT T = -(InvZ * Origin[2]);
        if (Dir[2] > 0.f)
        {
            if (T < *Hi)
                *Hi = T;
        }
        else if (Dir[2] < 0.f)
        {
            if (T > *Lo)
                *Lo = T;
        }
        else if (Origin[2] > 0.f)
            return 0;
        return !(*Hi < *Lo);
    }

    // 0x001e9a10, and its copy 0x001c21c0 for the cylinder. name invented. the box edge from Origin - Dir to
    // Origin + Dir: the points where it crosses the plane z = 0, added at *End.
    void McdBoxEdgeCrossings(const FLOAT* Origin, const FLOAT* Dir, FLOAT** End, FLOAT InvZ, UBOOL RoundX = 0)
    {
        FLOAT Lo = -1.f;
        FLOAT Hi = 1.f;
        if (!McdClipBelowPlane(Origin, Dir, &Lo, &Hi, InvZ))
            return;
        if (Lo > -1.f)
            McdEdgePointAdd(Origin, Dir, Lo, End, RoundX);
        if (Hi < 1.f)
            McdEdgePointAdd(Origin, Dir, Hi, End, RoundX);
    }

    // 0x001e9b00, and its copy 0x001c22b0 for the cylinder. name invented. the same edge's part below the plane:
    // both its ends.
    void McdBoxEdgeBelow(const FLOAT* Origin, const FLOAT* Dir, FLOAT** End, FLOAT InvZ, UBOOL RoundX = 0)
    {
        FLOAT Lo = -1.f;
        FLOAT Hi = 1.f;
        if (!McdClipBelowPlane(Origin, Dir, &Lo, &Hi, InvZ))
            return;
        McdEdgePointAdd(Origin, Dir, Lo, End, RoundX);
        McdEdgePointAdd(Origin, Dir, Hi, End, RoundX);
    }

    // 0x001e9bd0. name invented. the box's points at or below the plane z = 0, the box given by Rel in the plane's
    // frame: the corners from the edges along its third axis, the crossings from the others.
    void McdBoxPlanePoints(const FLOAT* Rel, const FLOAT* Radii, FLOAT** End)
    {
        FLOAT A[3];
        FLOAT B[3];
        FLOAT C[3];
        for (INT i = 0; i < 3; i++)
        {
            A[i] = Radii[0] * Rel[i];
            B[i] = Radii[1] * Rel[4 + i];
            C[i] = Radii[2] * Rel[8 + i];
        }
        const FLOAT InvA = A[2] == 0.f ? 0.f : 1.f / A[2];
        const FLOAT InvB = B[2] == 0.f ? 0.f : 1.f / B[2];
        const FLOAT InvC = C[2] == 0.f ? 0.f : 1.f / C[2];
        const FLOAT* T = Rel + 12;
        FLOAT O[3];
        // pc (engine 0x105c85e0): the middle of a face is a float before the second half edge is added
        auto Origin = [&O, T](const FLOAT* U, FLOAT SU, const FLOAT* V, FLOAT SV) {
            for (INT i = 0; i < 3; i++)
                O[i] = static_cast<FLOAT>(T[i] + SU * U[i]) + SV * V[i];
            return O;
        };
        McdBoxEdgeCrossings(Origin(B, 1.f, C, 1.f), A, End, InvA, 1);
        McdBoxEdgeCrossings(Origin(B, 1.f, C, -1.f), A, End, InvA, 1);
        McdBoxEdgeCrossings(Origin(B, -1.f, C, -1.f), A, End, InvA, 1);
        McdBoxEdgeCrossings(Origin(B, -1.f, C, 1.f), A, End, InvA, 1);
        McdBoxEdgeCrossings(Origin(A, 1.f, C, 1.f), B, End, InvB);
        McdBoxEdgeCrossings(Origin(A, -1.f, C, 1.f), B, End, InvB);
        McdBoxEdgeCrossings(Origin(A, -1.f, C, -1.f), B, End, InvB);
        McdBoxEdgeCrossings(Origin(A, 1.f, C, -1.f), B, End, InvB);
        McdBoxEdgeBelow(Origin(A, 1.f, B, 1.f), C, End, InvC);
        McdBoxEdgeBelow(Origin(A, 1.f, B, -1.f), C, End, InvC);
        McdBoxEdgeBelow(Origin(A, -1.f, B, -1.f), C, End, InvC);
        McdBoxEdgeBelow(Origin(A, -1.f, B, 1.f), C, End, InvC);
    }

    // 0x001ea000. name invented. false when the box's lowest point is above Padding. otherwise Depth gets that height,
    // Dims how many box axes lie along the plane (and 2 for the plane) and the points below the plane go at *End.
    UBOOL McdBoxPlaneTest(const FLOAT* Rel, const FLOAT* Radii, FLOAT* Depth, FLOAT** End, _WORD* Dims, FLOAT Padding)
    {
        const FLOAT Z0 = Rel[2];
        const FLOAT Z1 = Rel[6];
        const FLOAT Z2 = Rel[10];
        // pc (engine 0x105c83a0): compared before it is rounded
        const DOUBLE Low = Rel[14] - (McdMul(fabsf(Z1), Radii[1]) + McdMul(fabsf(Z2), Radii[2]) + McdMul(fabsf(Z0), Radii[0]));
        if (Padding < Low)
            return 0;
        *Depth = static_cast<FLOAT>(Low);
        *Dims = static_cast<_WORD>(((fabsf(Z2) < 1e-4f) + (fabsf(Z1) < 1e-4f) + (fabsf(Z0) < 1e-4f)) | 0x200);
        McdBoxPlanePoints(Rel, Radii, End);
        return 1;
    }

    // 0x001ea200. the box (model 1) against the plane's z axis: a contact at each corner deeper than a hundredth of the
    // deepest one.
    INT McdBoxPlaneIntersect(McdModelPair* Pair, McdIntersectResult* Result)
    {
        const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
        McdBox* Box = reinterpret_cast<McdBox*>(McdModelGetGeometry(Pair->Model1));
        const FLOAT Padding1 = McdModelGetPadding(Pair->Model1);
        const FLOAT Padding = McdModelGetPadding(Pair->Model2) + Padding1;
        const FLOAT* Radii = McdBoxGetRadii(Box);
        FLOAT Points[24][3];
        FLOAT* End = Points[0];
        FLOAT Rel[16];
        McdMatrix4RelativeTransform(Rel, TM1, TM2);
        FLOAT Depth;
        _WORD Dims;
        Result->Touch = McdBoxPlaneTest(Rel, Radii, &Depth, &End, &Dims, Padding);
        if (!Result->Touch)
        {
            Result->ContactCount = 0;
            return 0;
        }
        Depth = Depth * 0.01f;
        Result->Normal[0] = TM2[8];
        Result->Normal[1] = TM2[9];
        Result->Normal[2] = TM2[10];
        Result->ContactCount = 0;
        for (const FLOAT* P = Points[0]; P != End; P += 3)
        {
            if (Result->ContactCount >= Result->ContactMaxCount)
                return 1;
            const FLOAT Separation = P[2];
            if (Separation >= Depth)
                continue;
            McdContact* Contact = &Result->Contacts[Result->ContactCount];
            McdTransformPoint(TM2, P, Contact->Position);
            Contact->Separation = Separation;
            Contact->Dims = Dims;
            Contact->Normal[0] = Result->Normal[0];
            Contact->Normal[1] = Result->Normal[1];
            Contact->Normal[2] = Result->Normal[2];
            Result->ContactCount++;
        }
        return 1;
    }

    // 0x001c2380. name invented. the cylinder's points at or below the plane z = 0, the cylinder given by Rel in the
    // plane's frame: the parts below the plane of four lines along its axis, at its radius along U and W either
    // side, and where two lines along U through its end centres cross the plane. when none is found, one point:
    // the lower end centre, moved out along U unless the axis is upright or flat.
    void McdCylinderPlanePoints(const FLOAT* U, const FLOAT* W, FLOAT** End, FLOAT Radius, FLOAT HalfHeight,
        const FLOAT* Axis, const FLOAT* Rel)
    {
        FLOAT RW[3];
        FLOAT RU[3];
        FLOAT HA[3];
        for (INT i = 0; i < 3; i++)
        {
            RW[i] = Radius * W[i];
            RU[i] = Radius * U[i];
            HA[i] = HalfHeight * Axis[i];
        }
        const FLOAT InvU = RU[2] == 0.f ? 0.f : 1.f / RU[2];
        const FLOAT InvA = HA[2] == 0.f ? 0.f : 1.f / HA[2];
        const FLOAT* T = Rel + 12;
        FLOAT* Start = *End;
        FLOAT O[3];
        auto Origin = [&O, T](const FLOAT* V, FLOAT Sign) {
            for (INT i = 0; i < 3; i++)
                O[i] = Sign > 0.f ? V[i] + T[i] : T[i] - V[i];
            return O;
        };
        McdBoxEdgeBelow(Origin(RW, 1.f), HA, End, InvA, 1);
        McdBoxEdgeBelow(Origin(RU, 1.f), HA, End, InvA, 1);
        McdBoxEdgeBelow(Origin(RW, -1.f), HA, End, InvA, 1);
        McdBoxEdgeBelow(Origin(RU, -1.f), HA, End, InvA);
        McdBoxEdgeCrossings(Origin(HA, 1.f), RU, End, InvU);
        McdBoxEdgeCrossings(Origin(HA, -1.f), RU, End, InvU);
        if (*End != Start)
            return;
        FLOAT* P = *End;
        *End += 3;
        P[0] = T[0];
        P[1] = T[1];
        P[2] = T[2];
        const FLOAT Z2 = Axis[2] * Axis[2];
        if (!(Z2 > 0.9999999999))
        {
            if (!(Z2 >= 1e-10f))
            {
                P[2] -= Radius;
                return;
            }
            P[0] -= RU[0];
            P[1] -= RU[1];
            P[2] -= RU[2];
        }
        if (Axis[2] < 0.f)
        {
            P[0] += HA[0];
            P[1] += HA[1];
            P[2] += HA[2];
        }
        else
        {
            P[0] -= HA[0];
            P[1] -= HA[1];
            P[2] -= HA[2];
        }
    }

    // 0x001c26b0. name invented. false when the cylinder's lowest point is above Padding, the cylinder given by Rel
    // in the plane's frame. otherwise Depth gets that height and its points below the plane go at *End. U is
    // across the axis along the plane, W the axis crossed with U.
    UBOOL McdCylinderPlaneTest(FLOAT* Depth, FLOAT** End, FLOAT Padding, FLOAT Radius, FLOAT HalfHeight,
        const FLOAT* Rel)
    {
        const FLOAT* Axis = Rel + 8;
        FLOAT U[3] = { Axis[1], -Axis[0], 0.f };
        FLOAT W[3];
        const DOUBLE S = McdVector3Dot(U, U);
        if (!(S >= 1e-15))
        {
            U[0] = 0.f;
            U[1] = 1.f;
            U[2] = 0.f;
            W[0] = 1.f;
            W[1] = 0.f;
            W[2] = 0.f;
        }
        else
        {
            const DOUBLE Length = sqrt(S);
            if (Length != 0.)
                McdVector3Unit(U, Length);
            McdVector3Cross(W, U, Axis);
        }
        const DOUBLE Low = Rel[14] - (McdMul(fabsf(W[2]), Radius) + McdMul(fabsf(Axis[2]), HalfHeight));
        *Depth = static_cast<FLOAT>(Low);
        if (Low > Padding)
            return 0;
        McdCylinderPlanePoints(U, W, End, Radius, HalfHeight, Axis, Rel);
        return 1;
    }

    // 0x001c2810. the cylinder (model 1) against the plane's z axis: a contact at each point deeper than a hundredth
    // of the deepest one.
    INT McdCylinderPlaneIntersect(McdModelPair* Pair, McdIntersectResult* Result)
    {
        const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
        const FLOAT Padding1 = McdModelGetPadding(Pair->Model1);
        const FLOAT Padding = McdModelGetPadding(Pair->Model2) + Padding1;
        McdCylinder* Cylinder = reinterpret_cast<McdCylinder*>(McdModelGetGeometry(Pair->Model1));
        McdModelGetGeometry(Pair->Model2);
        Result->Touch = 0;
        Result->ContactCount = 0;
        // the xbox reads the cylinder's radius through the sphere's radius getter
        const FLOAT Radius = McdSphereGetRadius(reinterpret_cast<McdSphere*>(Cylinder));
        const FLOAT HalfHeight = McdCylinderGetHalfHeight(Cylinder);
        FLOAT Rel[16];
        McdMatrix4RelativeTransform(Rel, TM1, TM2);
        FLOAT Points[12][3];
        FLOAT* End = Points[0];
        FLOAT Depth;
        if (!McdCylinderPlaneTest(&Depth, &End, Padding, Radius, HalfHeight, Rel))
            return 0;
        Result->Normal[0] = TM2[8];
        Result->Normal[1] = TM2[9];
        Result->Normal[2] = TM2[10];
        // the cylinder's feature: an end face when upright, the side when flat, else the rim
        const DOUBLE Z2 = McdMul(Rel[10], Rel[10]);
        INT Dims1;
        if (Z2 > 0.999999f)
            Dims1 = 2;
        else
            Dims1 = Z2 < 1e-6f ? 3 : 1;
        Result->ContactCount = 0;
        McdContact* Contact = Result->Contacts;
        for (const FLOAT* P = Points[0]; P != End; P += 3)
        {
            if (Result->ContactCount >= Result->ContactMaxCount)
                break;
            const FLOAT Separation = P[2];
            if (!(Separation < McdMul(Depth, 0.01f)))
                continue;
            McdTransformPoint(TM2, P, Contact->Position);
            Contact->Dims = static_cast<_WORD>(Dims1 | 0x200);
            Contact->Separation = Separation;
            Contact->Normal[0] = Result->Normal[0];
            Contact->Normal[1] = Result->Normal[1];
            Contact->Normal[2] = Result->Normal[2];
            Result->ContactCount++;
            Contact++;
        }
        Result->Touch = 1;
        return 1;
    }

    // 0x00432a50. how far (in radians) the boxes may turn between the box-box safe time's sweeps (name invented)
    const FLOAT McdSafeTimeMaxRotation = 0.2f;

    // 0x001eada0. the move cut into steps short enough for the boxes to turn little in each, swept one step at a time
    // with each box turned and moved on between them. false without all four velocities.
    INT McdBoxBoxSafeTime(McdModelPair* Pair, FLOAT MaxTime, McdSafeTimeResult* Result)
    {
        Result->Pair = Pair;
        Result->Time = MaxTime;
        const FLOAT* V1 = McdModelGetLinearVelocityPtr(Pair->Model1);
        const FLOAT* V2 = McdModelGetLinearVelocityPtr(Pair->Model2);
        const FLOAT* W1 = McdModelGetAngularVelocityPtr(Pair->Model1);
        const FLOAT* W2 = McdModelGetAngularVelocityPtr(Pair->Model2);
        if (!V1 || !V2 || !W1 || !W2)
            return 0;
        const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
        McdBox* Box1 = reinterpret_cast<McdBox*>(McdModelGetGeometry(Pair->Model1));
        McdBox* Box2 = reinterpret_cast<McdBox*>(McdModelGetGeometry(Pair->Model2));
        const FLOAT* Radii1 = McdBoxGetRadii(Box1);
        const FLOAT* Radii2 = McdBoxGetRadii(Box2);
        // pc (engine 0x105cad40): in double precision, each value rounded where it is stored
        const DOUBLE Turn = sqrt(McdVector3DotUp(W2, W2)) + sqrt(McdVector3DotUp(W1, W1));
        const INT Steps = static_cast<INT>(Turn / McdSafeTimeMaxRotation * MaxTime) + 1;
        const FLOAT Step = static_cast<FLOAT>(static_cast<DOUBLE>(MaxTime) / Steps);
        FLOAT A[16];
        FLOAT B[16];
        McdMatrix4Copy(A, TM1);
        McdMatrix4Copy(B, TM2);
        FLOAT Q1[4];
        FLOAT Q2[4];
        MeQuaternionFromTM(Q1, A);
        MeQuaternionFromTM(Q2, B);
        for (INT i = 0; i < Steps; i++)
        {
            FLOAT Time;
            if (McdBoxBoxSweep(Radii1, A, V1, Radii2, B, V2, Step, &Time))
            {
                Result->Time = static_cast<FLOAT>(McdMul(i, Step) + Time + 1e-6f);
                return 1;
            }
            if (i >= Steps - 1)
                continue;
            FLOAT Rate1[4];
            FLOAT Rate2[4];
            McdQuaternionDerivative(W1, Q1, Rate1);
            McdQuaternionDerivative(W2, Q2, Rate2);
            for (INT k = 0; k < 4; k++)
            {
                Q1[k] = static_cast<FLOAT>(McdMul(Rate1[k], Step) + Q1[k]);
                Q2[k] = static_cast<FLOAT>(McdMul(Rate2[k], Step) + Q2[k]);
            }
            const FLOAT Inv1 = static_cast<FLOAT>(1.0 / sqrt(McdVector3DotUp(Q1, Q1) + McdMul(Q1[3], Q1[3])));
            const DOUBLE Inv2 = 1.0 / sqrt(McdVector3DotUp(Q2, Q2) + McdMul(Q2[3], Q2[3]));
            for (INT k = 0; k < 4; k++)
            {
                Q1[k] *= Inv1;
                Q2[k] = static_cast<FLOAT>(Q2[k] * Inv2);
            }
            MeQuaternionToTM(A, Q1);
            MeQuaternionToTM(B, Q2);
            for (INT k = 0; k < 3; k++)
            {
                A[12 + k] = static_cast<FLOAT>(McdMul(Step, V1[k]) + A[12 + k]);
                B[12 + k] = static_cast<FLOAT>(McdMul(Step, V2[k]) + B[12 + k]);
            }
        }
        return 0;
    }

    // 0x001ea3c0. name invented.
    void McdVector3Copy(FLOAT* Out, const FLOAT* In)
    {
        Out[0] = In[0];
        Out[1] = In[1];
        Out[2] = In[2];
    }

    // 0x001bec50. name invented. the inverse of a rotation and translation.
    void McdMatrix4InvertRigid(FLOAT* Out, const FLOAT* In)
    {
        Out[0] = In[0];
        Out[1] = In[4];
        Out[2] = In[8];
        Out[4] = In[1];
        Out[5] = In[5];
        Out[6] = In[9];
        Out[8] = In[2];
        Out[9] = In[6];
        Out[10] = In[10];
        const DOUBLE X = -In[12];
        const DOUBLE Y = -In[13];
        const DOUBLE Z = -In[14];
        Out[12] = static_cast<FLOAT>(Y * Out[4] + Z * Out[8] + X * Out[0]);
        Out[13] = static_cast<FLOAT>(Y * Out[5] + Z * Out[9] + X * Out[1]);
        Out[14] = static_cast<FLOAT>(X * Out[2] + Z * Out[10] + Y * Out[6]);
    }

    // 0x001ea560. name invented. narrows Lo..Hi on the line Origin + t * Dir to the box of these half extents, with
    // InvDir = 1 / Dir. on an axis the line runs across (Dir under Tolerance) it only checks Origin is in the slab.
    // false when nothing is left.
    UBOOL McdClipToBox(const FLOAT* Radii, const FLOAT* Dir, const FLOAT* InvDir, FLOAT* Lo, FLOAT* Hi,
        const FLOAT* Origin, FLOAT Tolerance)
    {
        for (INT i = 0; i < 3; i++)
        {
            if (fabsf(Dir[i]) < Tolerance)
            {
                if (fabsf(Origin[i]) > Radii[i])
                    return 0;
                continue;
            }
            const DOUBLE Mid = static_cast<DOUBLE>(Origin[i]) * InvDir[i];
            const DOUBLE Half = static_cast<DOUBLE>(fabsf(InvDir[i])) * Radii[i];
            const FLOAT Enter = static_cast<FLOAT>(-Mid - Half);
            const DOUBLE Leave = Half - Mid;
            if (Enter > *Lo)
                *Lo = Enter;
            if (Leave < *Hi)
                *Hi = static_cast<FLOAT>(Leave);
            if (*Hi < *Lo)
                return 0;
        }
        return 1;
    }

    // 0x001ea610. name invented. the box edge from Origin - Dir to Origin + Dir: the points where it enters and
    // leaves the other box, added at *End.
    void McdBoxEdgeBoxCrossings(const FLOAT* Origin, const FLOAT* Dir, const FLOAT* InvDir, FLOAT** End,
        const FLOAT* Radii, FLOAT Scale)
    {
        FLOAT Lo = -1.f;
        FLOAT Hi = 1.f;
        if (!McdClipToBox(Radii, Dir, InvDir, &Lo, &Hi, Origin, Scale * 1e-6f))
            return;
        if (Lo > -1.f && Lo < 1.f)
        {
            FLOAT* P = *End;
            for (INT k = 0; k < 3; k++)
                P[k] = static_cast<FLOAT>(static_cast<DOUBLE>(Lo) * Dir[k] + Origin[k]);
            *End += 3;
        }
        if (Hi > -1.f && Hi < 1.f)
        {
            FLOAT* P = *End;
            for (INT k = 0; k < 3; k++)
                P[k] = static_cast<FLOAT>(static_cast<DOUBLE>(Hi) * Dir[k] + Origin[k]);
            *End += 3;
        }
    }

    // 0x001ea700. name invented. the same edge's part inside the other box: both its ends.
    void McdBoxEdgeInBox(const FLOAT* Origin, const FLOAT* Dir, const FLOAT* InvDir, FLOAT** End, const FLOAT* Radii,
        FLOAT Scale)
    {
        FLOAT Lo = -1.f;
        FLOAT Hi = 1.f;
        if (!McdClipToBox(Radii, Dir, InvDir, &Lo, &Hi, Origin, Scale * 1e-6f))
            return;
        const FLOAT Ends[2] = { Lo, Hi };
        for (INT k = 0; k < 2; k++)
        {
            FLOAT* P = *End;
            for (INT i = 0; i < 3; i++)
                P[i] = static_cast<FLOAT>(static_cast<DOUBLE>(Ends[k]) * Dir[i] + Origin[i]);
            *End += 3;
        }
    }

    // 0x001ea7a0. name invented. the edges of the box of half extents Radii, placed by Rel in the frame of the box of
    // half extents ClipRadii, clipped to that box: where the edges along its first two axes cross the faces, and the
    // inside parts of the edges along its third. added at *End, 24 points at most.
    void McdBoxBoxPoints(FLOAT** End, const FLOAT* Radii, const FLOAT* Rel, const FLOAT* ClipRadii, FLOAT Scale)
    {
        FLOAT A[3];
        FLOAT B[3];
        FLOAT C[3];
        for (INT i = 0; i < 3; i++)
        {
            A[i] = Radii[0] * Rel[i];
            B[i] = Radii[1] * Rel[4 + i];
            C[i] = Radii[2] * Rel[8 + i];
        }
        FLOAT InvA[3];
        FLOAT InvB[3];
        FLOAT InvC[3];
        for (INT i = 0; i < 3; i++)
        {
            InvA[i] = A[i] == 0.f ? 0.f : 1.f / A[i];
            InvB[i] = B[i] == 0.f ? 0.f : 1.f / B[i];
            InvC[i] = C[i] == 0.f ? 0.f : 1.f / C[i];
        }
        const FLOAT* T = Rel + 12;
        FLOAT O[3];
        auto Origin = [&O, T](const FLOAT* U, FLOAT SU, const FLOAT* V, FLOAT SV) {
            for (INT i = 0; i < 3; i++)
                O[i] = static_cast<FLOAT>(static_cast<DOUBLE>(T[i]) + SU * U[i] + static_cast<DOUBLE>(SV * V[i]));
            return O;
        };
        McdBoxEdgeBoxCrossings(Origin(B, 1.f, C, 1.f), A, InvA, End, ClipRadii, Scale);
        McdBoxEdgeBoxCrossings(Origin(B, -1.f, C, 1.f), A, InvA, End, ClipRadii, Scale);
        McdBoxEdgeBoxCrossings(Origin(B, 1.f, C, -1.f), A, InvA, End, ClipRadii, Scale);
        McdBoxEdgeBoxCrossings(Origin(B, -1.f, C, -1.f), A, InvA, End, ClipRadii, Scale);
        McdBoxEdgeBoxCrossings(Origin(A, 1.f, C, 1.f), B, InvB, End, ClipRadii, Scale);
        McdBoxEdgeBoxCrossings(Origin(A, -1.f, C, 1.f), B, InvB, End, ClipRadii, Scale);
        McdBoxEdgeBoxCrossings(Origin(A, 1.f, C, -1.f), B, InvB, End, ClipRadii, Scale);
        McdBoxEdgeBoxCrossings(Origin(A, -1.f, C, -1.f), B, InvB, End, ClipRadii, Scale);
        McdBoxEdgeInBox(Origin(A, 1.f, B, 1.f), C, InvC, End, ClipRadii, Scale);
        McdBoxEdgeInBox(Origin(A, -1.f, B, 1.f), C, InvC, End, ClipRadii, Scale);
        McdBoxEdgeInBox(Origin(A, 1.f, B, -1.f), C, InvC, End, ClipRadii, Scale);
        McdBoxEdgeInBox(Origin(A, -1.f, B, -1.f), C, InvC, End, ClipRadii, Scale);
    }

    // 0x001eb8a0. name invented. box 2's edges clipped to box 1, then box 1's clipped to box 2 and moved back into
    // box 1's frame. Rel places box 2 in box 1's frame.
    void McdBoxBoxAllPoints(FLOAT** End, const FLOAT* Rel, const FLOAT* Radii1, const FLOAT* Radii2, FLOAT Scale)
    {
        McdBoxBoxPoints(End, Radii2, Rel, Radii1, Scale);
        FLOAT Inverse[16];
        McdMatrix4InvertRigid(Inverse, Rel);
        FLOAT Points[24][3];
        FLOAT* PointsEnd = Points[0];
        McdBoxBoxPoints(&PointsEnd, Radii1, Inverse, Radii2, Scale);
        for (const FLOAT* P = Points[0]; P != PointsEnd; P += 3)
        {
            FLOAT* Out = *End;
            *End += 3;
            McdTransformPoint(Rel, P, Out);
        }
    }

    // 0x001eb200. name invented. the separating axis test of two boxes, Rel placing box 2 in box 1's frame. tries
    // box 1's axes, box 2's axes, then their cross products, keeping the one the boxes are furthest apart along; false
    // once that is more than Padding. Depth gets that distance, Normal the axis in box 1's frame pointing from box 2
    // to box 1, Separation the contact plane's offset along it and Dims each box's feature (box 1 in the low byte).
    UBOOL McdBoxBoxSeparatingAxis(FLOAT* Depth, FLOAT* Normal, FLOAT* Separation, _WORD* Dims, FLOAT Padding,
        const FLOAT* Radii1, const FLOAT* Radii2, const FLOAT* Rel)
    {
        FLOAT Abs[12];
        for (INT i = 0; i < 3; i++)
            for (INT j = 0; j < 3; j++)
                Abs[i * 4 + j] = fabsf(Rel[i * 4 + j]);
        const FLOAT* T = Rel + 12;
        // 0xc | i box 1 axis i, i << 2 | 3 box 2 axis i, i << 2 | j box 2 axis i crossed with box 1 axis j
        BYTE Code = 0xf;
        FLOAT Best = -FLT_MAX;
        FLOAT Scale = 1.f;
        FLOAT Sign = 1.f;
        FLOAT Sep = 0.f;
        for (INT i = 0; i < 3; i++)
        {
            const DOUBLE D = fabsf(T[i]) - (static_cast<DOUBLE>(Abs[8 + i]) * Radii2[2] + static_cast<DOUBLE>(Abs[i]) * Radii2[0]
                + static_cast<DOUBLE>(Abs[4 + i]) * Radii2[1] + Radii1[i]);
            if (D > Best)
            {
                Best = static_cast<FLOAT>(D);
                Code = static_cast<BYTE>(i | 0xc);
                Sep = -Radii1[i] - Best;
                Sign = T[i];
                if (Best > Padding)
                    return 0;
            }
        }
        for (INT i = 0; i < 3; i++)
        {
            const FLOAT P = static_cast<FLOAT>(static_cast<DOUBLE>(Rel[i * 4]) * T[0] + static_cast<DOUBLE>(Rel[i * 4 + 2]) * T[2]
                + static_cast<DOUBLE>(T[1]) * Rel[i * 4 + 1]);
            const DOUBLE D = fabsf(P)
                - (static_cast<DOUBLE>(Radii1[1]) * Abs[i * 4 + 1] + static_cast<DOUBLE>(Abs[i * 4 + 2]) * Radii1[2]
                    + static_cast<DOUBLE>(Abs[i * 4]) * Radii1[0] + Radii2[i]);
            if (D > Best)
            {
                Best = static_cast<FLOAT>(D);
                Code = static_cast<BYTE>(i << 2 | 3);
                Sep = Radii2[i] - fabsf(P);
                Sign = P;
                if (Best > Padding)
                    return 0;
            }
        }
        // the cross axes are measured unit length; the first one must beat the best face plus the padding
        FLOAT Threshold = Best + Padding;
        for (INT i = 0; i < 3; i++)
        {
            const INT I1 = (1 << i) & 3;
            const INT I2 = (1 << I1) & 3;
            for (INT j = 0; j < 3; j++)
            {
                const DOUBLE LengthSquared = 1. - static_cast<DOUBLE>(Rel[i * 4 + j]) * Rel[i * 4 + j];
                if (!(LengthSquared > 1e-6f))
                    continue;
                const INT J1 = (1 << j) & 3;
                const INT J2 = (1 << J1) & 3;
                const FLOAT Reach2 = static_cast<FLOAT>(static_cast<DOUBLE>(Radii2[I2]) * Abs[I1 * 4 + j]
                    + static_cast<DOUBLE>(Radii2[I1]) * Abs[I2 * 4 + j]);
                const FLOAT P = static_cast<FLOAT>(static_cast<DOUBLE>(Rel[i * 4 + J1]) * T[J2]
                    - static_cast<DOUBLE>(Rel[i * 4 + J2]) * T[J1]);
                const FLOAT D = static_cast<FLOAT>(fabsf(P) - (static_cast<DOUBLE>(Abs[i * 4 + J1]) * Radii1[J2]
                    + static_cast<DOUBLE>(Abs[i * 4 + J2]) * Radii1[J1]) - Reach2);
                const DOUBLE Root = sqrt(LengthSquared);
                const FLOAT Length = static_cast<FLOAT>(Root);
                if (D > Root * Padding)
                    return 0;
                if (D > static_cast<DOUBLE>(Length) * Threshold)
                {
                    Scale = 1.f / Length;
                    Code = static_cast<BYTE>(i << 2 | j);
                    Best = D * Scale;
                    Threshold = Best;
                    Sep = static_cast<FLOAT>((static_cast<DOUBLE>(Reach2) - fabsf(P)) * Scale);
                    Sign = P;
                }
            }
        }
        *Depth = Best;
        *Separation = Sep;
        const auto Flat = [](FLOAT V) { return V < 1e-4f ? 1 : 0; };
        if ((Code & 0xc) == 0xc)
        {
            const INT K = Code & 3;
            const INT Count = Flat(Abs[K]) + Flat(Abs[4 + K]) + Flat(Abs[8 + K]);
            Normal[0] = Normal[1] = Normal[2] = 0.f;
            Normal[K] = Sign < 0.f ? 1.f : -1.f;
            *Dims = static_cast<_WORD>(Count << 8 | 2);
            return 1;
        }
        if ((Code & 3) == 3)
        {
            const INT K = (Code >> 2) & 3;
            const INT Count = Flat(Abs[K * 4]) + Flat(Abs[K * 4 + 1]) + Flat(Abs[K * 4 + 2]);
            const FLOAT* Axis = Rel + K * 4;
            if (Sign > 0.f)
            {
                Normal[0] = -Axis[0];
                Normal[1] = -Axis[1];
                Normal[2] = -Axis[2];
            }
            else
            {
                Normal[0] = Axis[0];
                Normal[1] = Axis[1];
                Normal[2] = Axis[2];
            }
            *Dims = static_cast<_WORD>(Count | 0x200);
            return 1;
        }
        const INT J = Code & 3;
        const INT J1 = (1 << J) & 3;
        const INT J2 = (1 << J1) & 3;
        const FLOAT* Axis = Rel + ((Code >> 2) & 3) * 4;
        FLOAT N[3];
        N[J] = 0.f;
        if (Sign < 0.f)
        {
            N[J1] = -Axis[J2];
            N[J2] = Axis[J1];
        }
        else
        {
            N[J1] = Axis[J2];
            N[J2] = -Axis[J1];
        }
        Normal[0] = Scale * N[0];
        Normal[1] = Scale * N[1];
        Normal[2] = Scale * N[2];
        *Dims = 0x101;
        return 1;
    }

    // 0x001eb990. the boxes' edges clipped to each other, kept where deeper than a hundredth of the separating
    // axis's depth.
    INT McdBoxBoxIntersect(McdModelPair* Pair, McdIntersectResult* Result)
    {
        const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
        const FLOAT Padding1 = McdModelGetPadding(Pair->Model1);
        const FLOAT Padding = McdModelGetPadding(Pair->Model2) + Padding1;
        McdBox* Box1 = reinterpret_cast<McdBox*>(McdModelGetGeometry(Pair->Model1));
        McdBox* Box2 = reinterpret_cast<McdBox*>(McdModelGetGeometry(Pair->Model2));
        Result->Touch = 0;
        Result->ContactCount = 0;
        const FLOAT* Radii1 = McdBoxGetRadii(Box1);
        const FLOAT* Radii2 = McdBoxGetRadii(Box2);
        FLOAT Rel[16];
        McdMatrix4RelativeTransform(Rel, TM2, TM1);
        McdFramework* Framework = Pair->Model1->Framework;
        FLOAT Normal[3];
        FLOAT Depth;
        FLOAT Separation;
        _WORD Dims;
        if (!McdBoxBoxSeparatingAxis(&Depth, Normal, &Separation, &Dims, Padding, Radii1, Radii2, Rel))
            return 0;
        FLOAT Points[48][3];
        FLOAT* End = Points[0];
        McdBoxBoxAllPoints(&End, Rel, Radii1, Radii2, Framework->Scale);
        const INT PointCount = static_cast<INT>((End - Points[0]) / 3);
        McdContact* Contact = Result->Contacts;
        Result->ContactCount = 0;
        MeMatrix4TMRotate(Result->Normal, TM1, Normal);
        // the xbox never checks ContactMaxCount here
        for (INT i = 0; i < PointCount; i++)
        {
            const FLOAT D = static_cast<FLOAT>(McdVector3Dot(Points[i], Normal) - Separation);
            if (!(static_cast<DOUBLE>(Depth) * 0.01f > D))
                continue;
            MeMatrix4TMTransform(Contact->Position, TM1, Points[i]);
            Contact->Dims = Dims;
            Contact->Separation = D;
            McdVector3Copy(Contact->Normal, Result->Normal);
            Result->ContactCount++;
            Contact++;
        }
        Result->Touch = 1;
        return 1;
    }

    // 0x001c2be0. name invented. narrows Lo..Hi on the line Origin + t * Dir to the cylinder of this radius and
    // half height about the z axis; false when nothing is left. a line along the axis is only checked against the
    // radius, one across it only against the height.
    UBOOL McdCylinderClipSegment(const FLOAT* Dir, const FLOAT* Origin, FLOAT* Lo, FLOAT* Hi, FLOAT Radius,
        FLOAT HalfHeight, FLOAT Scale)
    {
        // where the line meets the tube, as A t^2 + 2 B t + C = 0
        const FLOAT C = static_cast<FLOAT>(McdMul(Origin[0], Origin[0]) + McdMul(Origin[1], Origin[1]) - McdMul(Radius, Radius));
        const FLOAT B = static_cast<FLOAT>(McdMul(Origin[0], Dir[0]) + McdMul(Dir[1], Origin[1]));
        const FLOAT A = static_cast<FLOAT>(McdMul(Dir[0], Dir[0]) + McdMul(Dir[1], Dir[1]));
        const DOUBLE DiscSum = McdMul(B, B) - McdMul(A, C);
        if (DiscSum < 0.)
            return 0;
        const FLOAT Disc = static_cast<FLOAT>(DiscSum);
        const DOUBLE AtHi = -B - McdMul(A, *Hi);
        if (AtHi >= 0. && AtHi * AtHi > Disc)
            return 0;
        const DOUBLE AtLo = McdMul(A, *Lo) + B;
        if (AtLo >= 0. && AtLo * AtLo > Disc)
            return 0;
        const DOUBLE Root = sqrt(static_cast<DOUBLE>(Disc));
        // the roots times A
        const FLOAT Near = static_cast<FLOAT>(-B - Root);
        const FLOAT Far = static_cast<FLOAT>(Root - B);
        // the slab, with Dz made positive
        FLOAT Dz = Dir[2];
        FLOAT Oz;
        if (Dz < 0.f)
        {
            Dz = -Dz;
            Oz = Origin[2];
        }
        else
            Oz = -Origin[2];
        const FLOAT ZLo = Oz - HalfHeight;
        if (McdMul(Dz, *Hi) < ZLo)
            return 0;
        const FLOAT ZHi = Oz + HalfHeight;
        if (McdMul(Dz, *Lo) > ZHi)
            return 0;
        const FLOAT FarZ = Dz * Far;
        const FLOAT LoA = ZLo * A;
        if (FarZ < LoA)
            return 0;
        const FLOAT HiA = ZHi * A;
        const FLOAT NearZ = Dz * Near;
        if (HiA < NearZ)
            return 0;
        FLOAT NewLo;
        DOUBLE NewHi;
        if (McdMul(Scale, Scale) * 1e-16f > A)
        {
            if (C > 0.f)
                return 0;
            const DOUBLE Inverse = Dz != 0.f ? 1. / Dz : 0.;
            NewLo = static_cast<FLOAT>(ZLo * Inverse);
            NewHi = Inverse * ZHi;
        }
        else if (McdMul(Scale, 1e-8f) > fabsf(Dz))
        {
            if (fabsf(Origin[2]) > HalfHeight)
                return 0;
            const DOUBLE Inverse = A != 0.f ? 1. / A : 0.;
            NewLo = static_cast<FLOAT>(Near * Inverse);
            NewHi = Inverse * Far;
        }
        else
        {
            const FLOAT InverseZ = McdSafeReciprocal(Dz);
            const DOUBLE InverseA = A != 0.f ? 1. / A : 0.;
            NewLo = static_cast<FLOAT>(NearZ >= LoA ? Near * InverseA : McdMul(InverseZ, ZLo));
            NewHi = HiA >= FarZ ? InverseA * Far : McdMul(InverseZ, ZHi);
        }
        if (NewLo > *Lo)
            *Lo = NewLo;
        if (NewHi < *Hi)
            *Hi = static_cast<FLOAT>(NewHi);
        return 1;
    }

    // 0x001c2eb0. name invented. the edge Origin + t * Dir, t in Lo..Hi: the points where it enters and leaves the
    // cylinder, added at *End.
    void McdCylinderEdgeCrossings(FLOAT** End, const FLOAT* Origin, const FLOAT* Dir, FLOAT Radius, FLOAT HalfHeight,
        FLOAT Lo, FLOAT Hi, FLOAT Scale, UBOOL RoundX = 0)
    {
        FLOAT T0 = Lo;
        FLOAT T1 = Hi;
        if (!McdCylinderClipSegment(Dir, Origin, &T0, &T1, Radius, HalfHeight, Scale))
            return;
        if (T0 > Lo)
            McdEdgePointAdd(Origin, Dir, T0, End, RoundX);
        if (T1 < Hi)
            McdEdgePointAdd(Origin, Dir, T1, End, RoundX);
    }

    // 0x001c2fb0. name invented. the same edge's part inside the cylinder: both its ends.
    void McdCylinderEdgeInside(FLOAT** End, const FLOAT* Origin, const FLOAT* Dir, FLOAT Radius, FLOAT HalfHeight,
        FLOAT Lo, FLOAT Hi, FLOAT Scale, UBOOL RoundX = 0)
    {
        if (!McdCylinderClipSegment(Dir, Origin, &Lo, &Hi, Radius, HalfHeight, Scale))
            return;
        McdEdgePointAdd(Origin, Dir, Lo, End, RoundX);
        McdEdgePointAdd(Origin, Dir, Hi, End, RoundX);
    }

    // 0x001c3190. name invented. the cylinder, placed by Rel in the box's frame, stood in for by four lines along its
    // axis at its radius along V1 and V2 and two lines along V2 through its end centres, clipped to the box; then
    // the box's edges clipped to the cylinder in its frame and moved back. added at *End. 0x001c2a60 and 0x001c2b00
    // are copies of McdBoxEdgeInBox and McdBoxEdgeBoxCrossings that call McdBoxClipSegment.
    void McdBoxCylinderPoints(FLOAT** End, const FLOAT* Rel, const FLOAT* Radii, FLOAT Radius, FLOAT HalfHeight,
        const FLOAT* V1, const FLOAT* V2, const FLOAT* Axis, FLOAT Scale)
    {
        FLOAT Inverse[16];
        McdMatrix4InvertRigid(Inverse, Rel);
        FLOAT Points[24][3];
        FLOAT* PointsEnd = Points[0];
        FLOAT R1[3];
        FLOAT R2[3];
        FLOAT HA[3];
        for (INT i = 0; i < 3; i++)
        {
            R1[i] = Radius * V1[i];
            R2[i] = Radius * V2[i];
            HA[i] = HalfHeight * Axis[i];
        }
        FLOAT InvR2[3];
        FLOAT InvHA[3];
        for (INT i = 0; i < 3; i++)
        {
            InvR2[i] = R2[i] != 0.f ? 1.f / R2[i] : 0.f;
            InvHA[i] = HA[i] != 0.f ? 1.f / HA[i] : 0.f;
        }
        const FLOAT* T = Rel + 12;
        FLOAT O[3];
        auto Offset = [&O](const FLOAT* Base, const FLOAT* V, FLOAT S) {
            for (INT i = 0; i < 3; i++)
                O[i] = S > 0.f ? V[i] + Base[i] : Base[i] - V[i];
            return O;
        };
        McdBoxEdgeInBox(Offset(T, R1, 1.f), HA, InvHA, End, Radii, Scale);
        McdBoxEdgeInBox(Offset(T, R2, 1.f), HA, InvHA, End, Radii, Scale);
        McdBoxEdgeInBox(Offset(T, R1, -1.f), HA, InvHA, End, Radii, Scale);
        McdBoxEdgeInBox(Offset(T, R2, -1.f), HA, InvHA, End, Radii, Scale);
        McdBoxEdgeBoxCrossings(Offset(T, HA, 1.f), R2, InvR2, End, Radii, Scale);
        McdBoxEdgeBoxCrossings(Offset(T, HA, -1.f), R2, InvR2, End, Radii, Scale);
        // the box's edges in the cylinder's frame
        FLOAT BA[3];
        FLOAT BB[3];
        FLOAT BC[3];
        for (INT i = 0; i < 3; i++)
        {
            BA[i] = Inverse[i] * Radii[0];
            BB[i] = Inverse[4 + i] * Radii[1];
            BC[i] = Inverse[8 + i] * Radii[2];
        }
        const FLOAT* T2 = Inverse + 12;
        FLOAT Mid[3];
        auto Origin = [&O, &Mid, T2](const FLOAT* U, FLOAT SU, const FLOAT* V, FLOAT SV) {
            for (INT i = 0; i < 3; i++)
            {
                Mid[i] = SU > 0.f ? T2[i] + U[i] : T2[i] - U[i];
                O[i] = SV > 0.f ? Mid[i] + V[i] : Mid[i] - V[i];
            }
            return O;
        };
        McdCylinderEdgeCrossings(&PointsEnd, Origin(BB, 1.f, BC, 1.f), BA, Radius, HalfHeight, -1.f, 1.f, Scale);
        McdCylinderEdgeCrossings(&PointsEnd, Origin(BB, 1.f, BC, -1.f), BA, Radius, HalfHeight, -1.f, 1.f, Scale);
        McdCylinderEdgeCrossings(&PointsEnd, Origin(BB, -1.f, BC, -1.f), BA, Radius, HalfHeight, -1.f, 1.f, Scale);
        McdCylinderEdgeCrossings(&PointsEnd, Origin(BB, -1.f, BC, 1.f), BA, Radius, HalfHeight, -1.f, 1.f, Scale);
        McdCylinderEdgeCrossings(&PointsEnd, Origin(BC, 1.f, BA, 1.f), BB, Radius, HalfHeight, -1.f, 1.f, Scale);
        McdCylinderEdgeCrossings(&PointsEnd, Origin(BC, 1.f, BA, -1.f), BB, Radius, HalfHeight, -1.f, 1.f, Scale);
        McdCylinderEdgeCrossings(&PointsEnd, Origin(BC, -1.f, BA, -1.f), BB, Radius, HalfHeight, -1.f, 1.f, Scale);
        McdCylinderEdgeCrossings(&PointsEnd, Origin(BC, -1.f, BA, 1.f), BB, Radius, HalfHeight, -1.f, 1.f, Scale);
        McdCylinderEdgeInside(&PointsEnd, Origin(BA, 1.f, BB, 1.f), BC, Radius, HalfHeight, -1.f, 1.f, Scale);
        McdCylinderEdgeInside(&PointsEnd, Origin(BA, 1.f, BB, -1.f), BC, Radius, HalfHeight, -1.f, 1.f, Scale);
        McdCylinderEdgeInside(&PointsEnd, Origin(BA, -1.f, BB, -1.f), BC, Radius, HalfHeight, -1.f, 1.f, Scale);
        McdCylinderEdgeInside(&PointsEnd, Origin(BA, -1.f, BB, 1.f), BC, Radius, HalfHeight, -1.f, 1.f, Scale);
        for (const FLOAT* P = Points[0]; P != PointsEnd; P += 3)
        {
            FLOAT* Out = *End;
            *End += 3;
            McdTransformPoint(Rel, P, Out);
        }
    }

    // 0x001c3b30. name invented. the separating axis test of a box of half extents Radii and a cylinder placed by
    // Rel in its frame. tries the box's axes (code 0xc | i), the cylinder's axis (0xb), each box axis crossed with
    // the cylinder's (8 | i) and the direction from the cylinder's axis to the box's centre (3), keeping the one
    // they are furthest apart along. once that is more than Padding it stops with nothing added. Depth gets that
    // distance, Normal the axis in the box's frame pointing from the cylinder to the box and Separation the contact
    // plane's offset along it; the clipped edge points go at *End. true when any were added.
    UBOOL McdBoxCylinderSeparatingAxis(FLOAT* Depth, FLOAT* Normal, FLOAT* Separation, FLOAT** End, FLOAT Padding,
        const FLOAT* Radii, FLOAT Radius, FLOAT HalfHeight, const FLOAT* Rel, FLOAT Scale)
    {
        const FLOAT* A = Rel + 8;
        const FLOAT* T = Rel + 12;
        // for each box axis: the cylinder's radial direction across it, and that crossed with the cylinder's axis
        FLOAT U[3][3];
        FLOAT W[3][3];
        // each box axis crossed with the cylinder's
        FLOAT X[3][3];
        // from the cylinder's axis towards the box's centre
        FLOAT Y[3];
        BYTE Code = 0xf;
        UBOOL Apart = 1;
        FLOAT Best = -FLT_MAX;
        FLOAT Sign = 1.f;
        // the xbox starts it from whatever is on the stack; the first axis always sets it
        FLOAT Sep = 0.f;
        for (INT i = 0; i < 3; i++)
        {
            const INT I1 = (1 << i) & 3;
            const INT I2 = (1 << I1) & 3;
            FLOAT* V = U[i];
            V[i] = 0.f;
            V[I1] = A[I2];
            V[I2] = -A[I1];
            if (McdVector3Dot(V, V) < 1e-15)
            {
                V[0] = V[1] = V[2] = 0.f;
                V[I2] = 1.f;
                W[i][0] = W[i][1] = W[i][2] = 0.f;
                W[i][I1] = 1.f;
            }
            else
            {
                const FLOAT Length = static_cast<FLOAT>(sqrt(McdVector3Dot(V, V)));
                if (Length != 0.f)
                    McdVector3Unit(V, Length);
                McdVector3Cross(W[i], V, A);
            }
            const DOUBLE D = fabsf(T[i]) - (McdMul(fabsf(W[i][i]), Radius) + McdMul(fabsf(A[i]), HalfHeight) + Radii[i]);
            if (D > Best)
            {
                Best = static_cast<FLOAT>(D);
                Sign = T[i] > 0.f ? -1.f : 1.f;
                Sep = -Radii[i] - Best;
                Code = static_cast<BYTE>(i | 0xc);
                Apart = Best > Padding;
                if (Apart)
                    goto Done;
            }
        }
        {
            const DOUBLE P = McdVector3Dot(A, T);
            const FLOAT Off = static_cast<FLOAT>(fabs(P));
            const DOUBLE D = Off
                - (McdMul(fabsf(A[2]), Radii[2]) + McdMul(fabsf(A[1]), Radii[1]) + McdMul(fabsf(A[0]), Radii[0]) + HalfHeight);
            if (D > Best)
            {
                Best = static_cast<FLOAT>(D);
                Sign = P > 0. ? -1.f : 1.f;
                Code = 0xb;
                Apart = Best > Padding;
                Sep = HalfHeight - Off;
                if (Apart)
                    goto Done;
            }
        }
        for (INT k = 0; k < 3; k++)
        {
            const INT K1 = (1 << k) & 3;
            const INT K2 = (1 << K1) & 3;
            FLOAT* V = X[k];
            V[k] = 0.f;
            V[K1] = -A[K2];
            V[K2] = A[K1];
            const FLOAT Length = static_cast<FLOAT>(sqrt(McdVector3Dot(V, V)));
            if (Length != 0.f)
                McdVector3Unit(V, Length);
            if (!(Length > 1e-15))
                continue;
            const DOUBLE P = McdMul(T[0], V[0]) + McdMul(V[2], T[2]) + McdMul(V[1], T[1]);
            const FLOAT Off = static_cast<FLOAT>(fabs(P));
            const DOUBLE D = Off
                - (McdMul(fabsf(V[2]), Radii[2]) + McdMul(fabsf(V[1]), Radii[1]) + McdMul(fabsf(V[0]), Radii[0]) + Radius);
            if (D > Best)
            {
                Best = static_cast<FLOAT>(D);
                Sign = P > 0. ? -1.f : 1.f;
                Code = static_cast<BYTE>(k | 8);
                Apart = Best > Padding;
                Sep = Radius - Off;
                if (Apart)
                    goto Done;
            }
        }
        {
            const DOUBLE S = McdMul(-T[2], A[2]) + McdMul(-T[0], A[0]) + McdMul(-T[1], A[1]);
            Y[0] = static_cast<FLOAT>(-T[0] - S * A[0]);
            Y[1] = -T[1] - static_cast<FLOAT>(S * A[1]);
            Y[2] = -T[2] - static_cast<FLOAT>(S * A[2]);
            const FLOAT Length = static_cast<FLOAT>(sqrt(McdVector3Dot(Y, Y)));
            if (Length != 0.f)
                McdVector3Unit(Y, Length);
            if (Length > 1e-15)
            {
                const DOUBLE P = McdMul(Y[1], T[1]) + McdMul(Y[0], T[0]) + McdMul(Y[2], T[2]);
                const FLOAT Off = static_cast<FLOAT>(fabs(P));
                const DOUBLE D = Off
                    - (McdMul(fabsf(Y[1]), Radii[1]) + McdMul(fabsf(Y[2]), Radii[2]) + McdMul(fabsf(Y[0]), Radii[0]) + Radius);
                if (D > Best)
                {
                    Best = static_cast<FLOAT>(D);
                    Sign = P > 0. ? -1.f : 1.f;
                    Code = 3;
                    Apart = Best > Padding;
                    Sep = Radius - Off;
                }
            }
        }
    Done:
        *Depth = Best;
        *Separation = Sep;
        FLOAT* Start = *End;
        if (Apart)
            return 0;
        // the contact plane's two directions for the point clipping
        FLOAT V1[3];
        FLOAT V2[3];
        if ((Code & 0xc) == 0xc)
        {
            const INT K = Code & 3;
            for (INT i = 0; i < 3; i++)
            {
                V1[i] = U[K][i];
                V2[i] = W[K][i];
            }
            Normal[0] = Normal[1] = Normal[2] = 0.f;
            Normal[K] = Sign;
        }
        else if ((Code & 3) == 3 && (Code & 0xc) == 8)
        {
            for (INT i = 0; i < 3; i++)
            {
                V1[i] = Rel[i];
                V2[i] = Rel[4 + i];
                Normal[i] = Sign * A[i];
            }
        }
        else if ((Code & 3) == 3)
        {
            for (INT i = 0; i < 3; i++)
                V2[i] = Y[i];
            McdVector3Cross(V1, A, Y);
            Normal[0] = Y[0];
            Normal[1] = Y[1];
            Normal[2] = Y[2];
        }
        else
        {
            const INT K = Code & 3;
            for (INT i = 0; i < 3; i++)
                V2[i] = X[K][i];
            McdVector3Cross(V1, A, X[K]);
            Normal[0] = Sign * X[K][0];
            Normal[1] = Sign * X[K][1];
            Normal[2] = Sign * X[K][2];
        }
        McdBoxCylinderPoints(End, Rel, Radii, Radius, HalfHeight, V1, V2, A, Scale);
        return *End != Start;
    }

    // 0x001c4410. the clipped edge points deeper than a hundredth of the separating axis's depth.
    INT McdBoxCylinderIntersect(McdModelPair* Pair, McdIntersectResult* Result)
    {
        const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
        const FLOAT Padding1 = McdModelGetPadding(Pair->Model1);
        const FLOAT Padding = McdModelGetPadding(Pair->Model2) + Padding1;
        McdBox* Box = reinterpret_cast<McdBox*>(McdModelGetGeometry(Pair->Model1));
        McdCylinder* Cylinder = reinterpret_cast<McdCylinder*>(McdModelGetGeometry(Pair->Model2));
        McdFramework* Framework = Pair->Model1->Framework;
        Result->ContactCount = 0;
        Result->Touch = 0;
        const FLOAT* Radii = McdBoxGetRadii(Box);
        // the xbox reads the cylinder's radius through the sphere's radius getter
        const FLOAT Radius = McdSphereGetRadius(reinterpret_cast<McdSphere*>(Cylinder));
        const FLOAT HalfHeight = McdCylinderGetHalfHeight(Cylinder);
        FLOAT Rel[16];
        McdMatrix4RelativeTransform(Rel, TM2, TM1);
        FLOAT Points[48][3];
        FLOAT* End = Points[0];
        FLOAT Depth;
        FLOAT Normal[3];
        FLOAT Separation;
        if (!McdBoxCylinderSeparatingAxis(&Depth, Normal, &Separation, &End, Padding, Radii, Radius, HalfHeight, Rel,
                Framework->Scale))
            return 0;
        // the box's feature by the normal's zero components (signed), the cylinder's as in McdCylinderPlaneIntersect
        const INT BoxDims = (Normal[0] < 1e-4f) + (Normal[1] < 1e-4f) + (Normal[2] < 1e-4f);
        // pc (engine 0x105c56c0): the sums are only rounded where they are kept
        const DOUBLE Along = McdVector3Dot(Rel + 8, Normal);
        INT CylinderDims;
        if (Along * Along > 0.999999f)
            CylinderDims = 2;
        else
            CylinderDims = Along * Along < 1e-6f ? 3 : 1;
        for (INT i = 0; i < 3; i++)
            Result->Normal[i] = static_cast<FLOAT>(McdRotatedComponent(TM1, i, Normal, i == 0 ? 0 : 1));
        Result->ContactCount = 0;
        McdContact* Contact = Result->Contacts;
        for (const FLOAT* P = Points[0]; P != End; P += 3)
        {
            if (Result->ContactCount >= Result->ContactMaxCount)
                break;
            const DOUBLE D = McdVector3DotSecondLast(Normal, P) - Separation;
            if (!(D < McdMul(Depth, 0.01f)))
                continue;
            for (INT i = 0; i < 3; i++)
                Contact->Position[i] = static_cast<FLOAT>(McdRotatedComponent(TM1, i, P, i == 0 ? 2 : 0) + TM1[12 + i]);
            // the xbox shifts the cylinder's dimension by 2 where the other tests shift by 8
            Contact->Dims = static_cast<_WORD>(CylinderDims << 2 | BoxDims);
            Contact->Separation = static_cast<FLOAT>(D);
            Contact->Normal[0] = Result->Normal[0];
            Contact->Normal[1] = Result->Normal[1];
            Contact->Normal[2] = Result->Normal[2];
            Result->ContactCount++;
            Contact++;
        }
        Result->Touch = Result->ContactCount > 0;
        return Result->Touch;
    }

    // the line a minimization searches along (0x004df680..0x004df6a8 on the xbox)
    struct McdLineSearch
    {
        FLOAT Start[4];
        FLOAT Dir[4];
        INT   Count;
        DOUBLE (*Func)(const FLOAT*);
        void  (*Grad)(FLOAT*, const FLOAT*);
    };
    McdLineSearch GLineSearch;

    // pc (engine 0x10624260 to 0x10624c10): the minimization keeps its places and values as floats but works in double
    // precision between them, and a value just returned is compared before it is rounded.

    // 0x001e85f0. name invented. Out = S * A + B for Count values.
    void McdVectorAddScaled(INT Count, FLOAT* Out, const FLOAT* A, FLOAT S, const FLOAT* B)
    {
        for (INT i = 0; i < Count; i++)
            Out[i] = static_cast<FLOAT>(McdMul(S, A[i]) + B[i]);
    }

    // 0x001e8630. name invented. the function at T along the search line.
    DOUBLE McdLineSearchValue(FLOAT T)
    {
        FLOAT P[4];
        for (INT i = 0; i < GLineSearch.Count; i++)
            P[i] = T * GLineSearch.Dir[i];
        for (INT i = 0; i < GLineSearch.Count; i++)
            P[i] = GLineSearch.Start[i] + P[i];
        return GLineSearch.Func(P);
    }

    // 0x001e86a0. name invented. the function's slope at T along the search line.
    DOUBLE McdLineSearchSlope(FLOAT T)
    {
        FLOAT P[4];
        FLOAT G[4];
        for (INT i = 0; i < GLineSearch.Count; i++)
            P[i] = T * GLineSearch.Dir[i];
        for (INT i = 0; i < GLineSearch.Count; i++)
            P[i] = GLineSearch.Start[i] + P[i];
        GLineSearch.Grad(G, P);
        DOUBLE Slope = 0.;
        for (INT i = 0; i < GLineSearch.Count; i++)
            Slope += McdMul(GLineSearch.Dir[i], G[i]);
        return Slope;
    }

    // 0x001e8750. name invented. walks downhill from A and B until C brackets a minimum of F: F(B) is below F(A)
    // and F(C). steps grow by the golden ratio, with parabolic guesses limited to 100 times the last step.
    void McdBracketMinimum(FLOAT* A, FLOAT* B, FLOAT* C, FLOAT* FA, FLOAT* FB, FLOAT* FC, DOUBLE (*F)(FLOAT))
    {
        const FLOAT Gold = 1.618034f;
        *FA = static_cast<FLOAT>(F(*A));
        const DOUBLE AtB = F(*B);
        *FB = static_cast<FLOAT>(AtB);
        if (AtB > *FA)
        {
            const FLOAT T = *A;
            *A = *B;
            *B = T;
            const FLOAT FT = *FB;
            *FB = *FA;
            *FA = FT;
        }
        const auto Less = [](FLOAT X, FLOAT Y) { return static_cast<DOUBLE>(X) - Y; };
        *C = static_cast<FLOAT>(Less(*B, *A) * Gold + *B);
        const DOUBLE AtC = F(*C);
        *FC = static_cast<FLOAT>(AtC);
        // pc (engine 0x10624380): a value that is not a number ends it here
        if (!(AtC < *FB))
            return;
        DOUBLE FU;
        do
        {
            const DOUBLE R = Less(*FB, *FC) * Less(*B, *A);
            const DOUBLE Q = Less(*FB, *FA) * Less(*B, *C);
            const DOUBLE Diff = Q - R;
            DOUBLE Denominator = fabs(Diff);
            if (!(Denominator > 1e-20f))
                Denominator = 1e-20f;
            if (static_cast<FLOAT>(Diff) < 0.f)
                Denominator = -Denominator;
            FLOAT U = static_cast<FLOAT>(*B - (Less(*B, *C) * Q - Less(*B, *A) * R) / (Denominator + Denominator));
            const DOUBLE FullStep = Less(*C, *B);
            const FLOAT Step = static_cast<FLOAT>(FullStep);
            const FLOAT Limit = static_cast<FLOAT>(FullStep * 100.f + *B);
            if (Less(*B, U) * Less(U, *C) > 0.)
            {
                FU = F(U);
                if (FU < *FC)
                {
                    *A = *B;
                    *B = U;
                    *FA = *FB;
                    *FB = static_cast<FLOAT>(FU);
                    return;
                }
                if (FU > *FB)
                {
                    *C = U;
                    *FC = static_cast<FLOAT>(FU);
                    return;
                }
                U = static_cast<FLOAT>(Less(*C, *B) * Gold + *C);
                FU = F(U);
            }
            else if (Less(*C, U) * Less(U, Limit) > 0.)
            {
                FU = F(U);
                if (FU < *FC)
                {
                    *B = *C;
                    *C = U;
                    *FB = *FC;
                    U = static_cast<FLOAT>(Less(U, *B) * Gold + U);
                    *FC = static_cast<FLOAT>(FU);
                    FU = F(U);
                }
            }
            else
            {
                if (Less(Limit, *C) * Less(U, Limit) < 0.)
                    U = static_cast<FLOAT>(McdMul(Step, Gold) + *C);
                else
                    U = Limit;
                FU = F(U);
            }
            *A = *B;
            *B = *C;
            *C = U;
            *FA = *FB;
            *FB = *FC;
            *FC = static_cast<FLOAT>(FU);
        } while (FU < *FB);
    }

    // 0x001e89c0. name invented. the minimum of F in the bracket A, B, C to within Tolerance, using its slope DF:
    // secant steps on the slope while they stay inside and shrink, else halving. at most 100 steps; returns the
    // value there and the place in *Min. after 100 steps it returns F(*Min) with *Min untouched.
    DOUBLE McdBrentMinimum(FLOAT* Min, FLOAT A, FLOAT B, FLOAT C, DOUBLE (*F)(FLOAT), DOUBLE (*DF)(FLOAT), FLOAT Tolerance)
    {
        FLOAT Lo = A < C ? A : C;
        FLOAT Hi = A > C ? A : C;
        FLOAT X = B;
        FLOAT V = B;
        FLOAT W = B;
        const auto Less = [](FLOAT P, FLOAT Q) { return static_cast<DOUBLE>(P) - Q; };
        FLOAT FX = static_cast<FLOAT>(F(X));
        FLOAT FV = FX;
        FLOAT FW = FX;
        FLOAT DX = static_cast<FLOAT>(DF(X));
        FLOAT DV = DX;
        FLOAT DW = DX;
        FLOAT D = 0.f;
        FLOAT E = 0.f;
        for (INT Steps = 100; Steps > 0;)
        {
            Steps--;
            const FLOAT Mid = static_cast<FLOAT>((static_cast<DOUBLE>(Hi) + Lo) * 0.5);
            const DOUBLE Tol1 = (static_cast<DOUBLE>(fabsf(X)) + 1e-10f) * Tolerance;
            const FLOAT Tol2 = static_cast<FLOAT>(Tol1 + Tol1);
            if (Tol2 - Less(Hi, Lo) * 0.5 >= fabs(Less(X, Mid)))
            {
                *Min = X;
                return FX;
            }
            UBOOL Golden = 1;
            if (fabsf(E) > Tol1)
            {
                // the first guess stays unrounded, the second is a float
                DOUBLE D1 = Less(Hi, Lo) + Less(Hi, Lo);
                FLOAT D2 = static_cast<FLOAT>(D1);
                if (DW != DX)
                    D1 = Less(W, X) * DX / Less(DX, DW);
                if (DV != DX)
                    D2 = static_cast<FLOAT>(Less(V, X) * DX / Less(DX, DV));
                const DOUBLE U1 = X + D1;
                const FLOAT U2 = D2 + X;
                const UBOOL Ok1 = (Lo - U1) * (U1 - Hi) > 0. && DX * D1 < 0.;
                const UBOOL Ok2 = Less(Lo, U2) * Less(U2, Hi) > 0. && McdMul(D2, DX) < 0.;
                const FLOAT OldE = E;
                E = D;
                if (Ok1 || Ok2)
                {
                    if (Ok1 && Ok2)
                        D = fabsf(D2) > fabs(D1) ? static_cast<FLOAT>(D1) : D2;
                    else
                        D = Ok1 ? static_cast<FLOAT>(D1) : D2;
                    if (fabs(OldE * 0.5) >= fabsf(D))
                    {
                        Golden = 0;
                        const DOUBLE U = static_cast<DOUBLE>(D) + X;
                        if (U - Lo < Tol2 || Hi - U < Tol2)
                            D = static_cast<FLOAT>(Mid - X < 0.f ? -fabs(Tol1) : fabs(Tol1));
                    }
                }
            }
            if (Golden)
            {
                E = (DX > 0.f ? Lo : Hi) - X;
                D = E * 0.5f;
            }
            FLOAT U;
            FLOAT FU;
            if (fabsf(D) >= Tol1)
            {
                U = D + X;
                FU = static_cast<FLOAT>(F(U));
            }
            else
            {
                U = static_cast<FLOAT>((D < 0.f ? -fabs(Tol1) : fabs(Tol1)) + X);
                const DOUBLE AtU = F(U);
                FU = static_cast<FLOAT>(AtU);
                if (AtU > FX)
                {
                    *Min = X;
                    return FX;
                }
            }
            const FLOAT DU = static_cast<FLOAT>(DF(U));
            if (FU < FX)
            {
                if (U < X)
                    Hi = X;
                else
                    Lo = X;
                V = W;
                FV = FW;
                DV = DW;
                W = X;
                FW = FX;
                DW = DX;
                X = U;
                FX = FU;
                DX = DU;
            }
            else
            {
                if (U < X)
                    Lo = U;
                else
                    Hi = U;
                if (FU < FW || W == X)
                {
                    V = W;
                    FV = FW;
                    DV = DW;
                    W = U;
                    FW = FU;
                    DW = DU;
                }
                else if (FU < FV || V == X || V == W)
                {
                    V = U;
                    FV = FU;
                    DV = DU;
                }
            }
        }
        return F(*Min);
    }

    // 0x001e8e70. name invented. moves P to the minimum of Func along Dir; returns the value there. Dir is not
    // rescaled.
    DOUBLE McdLineMinimize(INT Count, FLOAT* P, const FLOAT* Dir, FLOAT Tolerance, DOUBLE (*Func)(const FLOAT*),
        void (*Grad)(FLOAT*, const FLOAT*))
    {
        GLineSearch.Func = Func;
        GLineSearch.Grad = Grad;
        GLineSearch.Count = Count;
        for (INT i = 0; i < Count; i++)
            GLineSearch.Start[i] = P[i];
        for (INT i = 0; i < Count; i++)
            GLineSearch.Dir[i] = Dir[i];
        FLOAT A = 0.f;
        FLOAT B = 1.f;
        FLOAT C;
        FLOAT FA;
        FLOAT FB;
        FLOAT FC;
        McdBracketMinimum(&A, &B, &C, &FA, &FB, &FC, McdLineSearchValue);
        const DOUBLE Value = McdBrentMinimum(&B, A, B, C, McdLineSearchValue, McdLineSearchSlope, Tolerance);
        McdVectorAddScaled(Count, P, Dir, B, P);
        return Value;
    }

    // 0x001e8f60. name invented. minimizes Func of Count values (4 at most) from P by conjugate gradients
    // (Polak-Ribiere), stopping when a step improves it by less than Ftol relatively, or after 100 steps.
    // returns the value at P.
    FLOAT McdConjugateGradientMinimize(INT Count, FLOAT* P, FLOAT Tolerance, FLOAT Ftol, DOUBLE (*Func)(const FLOAT*),
        void (*Grad)(FLOAT*, const FLOAT*))
    {
        FLOAT Xi[4];
        FLOAT G[4];
        FLOAT H[4];
        FLOAT FP = static_cast<FLOAT>(Func(P));
        Grad(Xi, P);
        for (INT i = 0; i < Count; i++)
            Xi[i] = -Xi[i];
        for (INT i = 0; i < Count; i++)
            G[i] = Xi[i];
        for (INT i = 0; i < Count; i++)
            H[i] = Xi[i];
        FLOAT Value;
        for (INT Steps = 100;;)
        {
            Steps--;
            const DOUBLE Reached = McdLineMinimize(Count, P, Xi, Tolerance, Func, Grad);
            Value = static_cast<FLOAT>(Reached);
            const DOUBLE Change = fabs(Reached - FP) * 2.;
            if ((static_cast<DOUBLE>(fabsf(FP)) + fabsf(Value) + 1e-10f) * Ftol >= Change)
                return Value;
            DOUBLE GG = 0.;
            for (INT i = 0; i < Count; i++)
                GG += McdMul(G[i], G[i]);
            if (GG == 0.)
                return Value;
            FP = static_cast<FLOAT>(Func(P));
            Grad(Xi, P);
            FLOAT Sum[4];
            for (INT i = 0; i < Count; i++)
                Sum[i] = G[i] + Xi[i];
            DOUBLE DGG = 0.;
            for (INT i = 0; i < Count; i++)
                DGG += McdMul(Sum[i], Xi[i]);
            for (INT i = 0; i < Count; i++)
                G[i] = -Xi[i];
            const DOUBLE Ratio = DGG / static_cast<FLOAT>(GG);
            for (INT i = 0; i < Count; i++)
                H[i] = static_cast<FLOAT>(Ratio * H[i] + G[i]);
            for (INT i = 0; i < Count; i++)
                Xi[i] = H[i];
            if (Steps <= 0)
                return Value;
        }
    }

    // the two rim circles McdRimDistance measures between (0x004df5a8..0x004df5cc on the xbox), in cylinder 1's
    // frame: circle 1 is (R1 cos a, R1 sin a, Z), circle 2 has centre C and radius R2 in the plane of U2 and V2
    struct McdRimPair
    {
        FLOAT Cx;
        FLOAT Cy;
        // C - (0, 0, Z) along U2 and V2
        FLOAT CU;
        FLOAT CV;
        FLOAT UX;
        FLOAT VX;
        FLOAT UY;
        FLOAT VY;
        FLOAT R1;
        FLOAT R2;
    };
    McdRimPair GRimPair;

    // 0x001bf190. name invented. half the squared distance between the rim points at angles A[0] (circle 1) and
    // A[1] (circle 2), less the part that does not depend on them.
    DOUBLE McdRimDistance(const FLOAT* A)
    {
        const DOUBLE CA = cos(static_cast<DOUBLE>(A[0]));
        const DOUBLE SA = sin(static_cast<DOUBLE>(A[0]));
        const DOUBLE CB = cos(static_cast<DOUBLE>(A[1]));
        const DOUBLE SB = sin(static_cast<DOUBLE>(A[1]));
        const McdRimPair& P = GRimPair;
        return (P.CV * SB + P.CU * CB) * P.R2 - (P.Cy * SA + P.Cx * CA) * P.R1
            - (P.VY * SB * SA + P.UY * CB * SA + P.VX * SB * CA + P.UX * CB * CA) * P.R1 * P.R2;
    }

    // 0x001bf220. name invented. McdRimDistance's gradient.
    void McdRimDistanceGradient(FLOAT* Out, const FLOAT* A)
    {
        const DOUBLE CA = cos(static_cast<DOUBLE>(A[0]));
        const DOUBLE SA = sin(static_cast<DOUBLE>(A[0]));
        const DOUBLE CB = cos(static_cast<DOUBLE>(A[1]));
        const DOUBLE SB = sin(static_cast<DOUBLE>(A[1]));
        const McdRimPair& P = GRimPair;
        Out[0] = static_cast<FLOAT>(-((P.Cy * CA - P.Cx * SA) * P.R1)
            - (((P.VY * SB + P.UY * CB) * CA - P.UX * CB * SA) - P.VX * SB * SA) * P.R2 * P.R1);
        Out[1] = static_cast<FLOAT>((P.CV * CB - P.CU * SB) * P.R2
            - (((P.VY * SA + P.VX * CA) * CB - P.UX * SB * CA) - P.UY * SB * SA) * P.R2 * P.R1);
    }

    // V made a unit vector, left as it is when its length is 0.
    // pc (engine, inlined in 0x105bfdf0): the length is rounded to a float, its inverse is not
    void McdVector3NormalizeRounded(FLOAT* V)
    {
        const FLOAT Length = static_cast<FLOAT>(sqrt(McdVector3Dot(V, V)));
        if (Length != 0.f)
            McdVector3Unit(V, Length);
    }

    // 0x001bfaa0. name invented. two unit directions across N: Out2 is N crossed with V (or with Fallback, or with
    // the axis N has least of, when that is too short) and Out1 is Out2 crossed with N.
    void McdPerpendicularBasis(FLOAT* Out1, FLOAT* Out2, const FLOAT* N, const FLOAT* V, const FLOAT* Fallback)
    {
        McdVector3Cross(Out2, N, V);
        if (McdVector3Dot(Out2, Out2) < 1e-15f)
        {
            McdVector3Cross(Out2, N, Fallback);
            if (McdVector3Dot(Out2, Out2) < 1e-15f)
            {
                INT K = N[1] < N[0] ? 1 : 0;
                if (N[2] < N[K])
                    K = 2;
                McdVectorCrossAxis(Out2, N, K);
            }
        }
        const DOUBLE Length = sqrt(McdVector3Dot(Out2, Out2));
        if (Length != 0.)
            McdVector3Unit(Out2, Length);
        McdVector3Cross(Out1, Out2, N);
    }

    // 0x001bf420. name invented. each cylinder stood in for by two lines through its end centres along its first
    // direction and four along its axis at its radius along both directions, clipped to the other cylinder:
    // cylinder 2's (placed by Rel in cylinder 1's frame) added at *End when Do2, then cylinder 1's in cylinder 2's
    // frame, moved back, when Do1. 0x001bece0, 0x001befb0 and 0x001bf0b0 are copies of McdCylinderClipSegment,
    // McdCylinderEdgeCrossings and McdCylinderEdgeInside.
    void McdCylinderCylinderPoints(FLOAT** End, const FLOAT* Rel, FLOAT R1, FLOAT H1, const FLOAT* V1a,
        const FLOAT* V1b, UBOOL Do1, FLOAT R2, FLOAT H2, const FLOAT* V2a, const FLOAT* V2b, UBOOL Do2, FLOAT Scale)
    {
        FLOAT Inverse[16];
        McdMatrix4InvertRigid(Inverse, Rel);
        // pc (engine 0x105be980): summed in the order of the point transform
        const FLOAT Back[3] = { -Rel[12], -Rel[13], -Rel[14] };
        McdTransformVectorUp(Inverse, Back, Inverse + 12);
        FLOAT O[3];
        auto Offset = [&O](const FLOAT* Base, const FLOAT* V, FLOAT S) {
            for (INT i = 0; i < 3; i++)
                O[i] = S > 0.f ? V[i] + Base[i] : Base[i] - V[i];
            return O;
        };
        // each cylinder's lines in the other's frame, clipped to it
        const auto Lines = [&](FLOAT** Out, const FLOAT* T, const FLOAT* Ra, const FLOAT* Rb, const FLOAT* HA,
                               FLOAT Radius, FLOAT HalfHeight) {
            McdCylinderEdgeCrossings(Out, Offset(T, HA, 1.f), Ra, Radius, HalfHeight, -1.f, 1.f, Scale, 1);
            McdCylinderEdgeCrossings(Out, Offset(T, HA, -1.f), Ra, Radius, HalfHeight, -1.f, 1.f, Scale, 1);
            McdCylinderEdgeInside(Out, Offset(T, Ra, 1.f), HA, Radius, HalfHeight, -1.f, 1.f, Scale, 1);
            McdCylinderEdgeInside(Out, Offset(T, Ra, -1.f), HA, Radius, HalfHeight, -1.f, 1.f, Scale, 1);
            McdCylinderEdgeInside(Out, Offset(T, Rb, 1.f), HA, Radius, HalfHeight, -1.f, 1.f, Scale, 1);
            McdCylinderEdgeInside(Out, Offset(T, Rb, -1.f), HA, Radius, HalfHeight, -1.f, 1.f, Scale, 1);
        };
        if (Do2)
        {
            FLOAT Ra[3];
            FLOAT Rb[3];
            FLOAT HA[3];
            for (INT i = 0; i < 3; i++)
            {
                Ra[i] = R2 * V2a[i];
                Rb[i] = R2 * V2b[i];
                HA[i] = H2 * Rel[8 + i];
            }
            Lines(End, Rel + 12, Ra, Rb, HA, R1, H1);
        }
        if (Do1)
        {
            FLOAT Points[24][3];
            FLOAT* PointsEnd = Points[0];
            FLOAT Ra[3];
            FLOAT Rb[3];
            FLOAT HA[3];
            McdTransformVectorUp(Inverse, V1a, Ra);
            McdTransformVectorUp(Inverse, V1b, Rb);
            for (INT i = 0; i < 3; i++)
            {
                Ra[i] *= R1;
                Rb[i] *= R1;
                HA[i] = Inverse[8 + i] * H1;
            }
            Lines(&PointsEnd, Inverse + 12, Ra, Rb, HA, R2, H2);
            for (const FLOAT* P = Points[0]; P != PointsEnd; P += 3)
            {
                FLOAT* Out = *End;
                *End += 3;
                McdTransformPointUp(Rel, P, Out);
            }
        }
    }

    // 0x001bfc20. name invented. the separating axis test of two cylinders, Rel placing cylinder 2 in cylinder 1's
    // frame. tries cylinder 1's axis (code 0xc), cylinder 2's (3), the across direction in z = 0 (0xa), directions
    // through cylinder 2's nearer end (6, 8) and cylinder 1's (9, 2), and last the line between the nearest points of
    // the two nearest end rims, found by minimizing (i << 2 | j for the ends). keeps the one they are furthest apart
    // along; once that is more than Padding it stops with nothing added. Depth, Normal (in cylinder 1's frame,
    // pointing from cylinder 2 to cylinder 1), Separation and Dims describe it, and the clipped line points go at
    // *End. a rim pair gives its midpoint alone.
    UBOOL McdCylinderCylinderSeparatingAxis(FLOAT* Depth, FLOAT* Normal, FLOAT* Separation, FLOAT** End, _WORD* Dims,
        FLOAT Padding, FLOAT R1, FLOAT H1, FLOAT R2, FLOAT H2, const FLOAT* Rel, FLOAT Scale)
    {
        const FLOAT* A2 = Rel + 8;
        const FLOAT* T = Rel + 12;
        const FLOAT Ez[3] = { 0.f, 0.f, 1.f };
        // each cylinder's two directions across its axis for the line clipping
        FLOAT V1a[3];
        FLOAT V1b[3];
        FLOAT V2a[3];
        FLOAT V2b[3];
        // cylinder 2's directions across its axis, U along z = 0
        FLOAT U[3] = { A2[1], -A2[0], -0.f };
        FLOAT W[3];
        if (!(McdMul(U[1], U[1]) + McdMul(U[0], U[0]) >= 1e-15f))
        {
            U[0] = 0.f;
            U[1] = 1.f;
            U[2] = 0.f;
            W[0] = 1.f;
            W[1] = 0.f;
            W[2] = 0.f;
        }
        else
        {
            McdVector3NormalizeRounded(U);
            McdVector3Cross(W, U, A2);
        }
        const FLOAT AbsZ = fabsf(A2[2]);
        UBOOL Apart;
        BYTE Code = 0xc;
        FLOAT Best = static_cast<FLOAT>(fabsf(T[2]) - (McdMul(fabsf(W[2]), R2) + McdMul(AbsZ, H2) + H1));
        FLOAT Sign = T[2] > 0.f ? -1.f : 1.f;
        FLOAT Sep = -H1 - Best;
        // the candidates' own directions, kept for the contact frames
        FLOAT V[3] = { -A2[1], A2[0], 0.f };
        FLOAT Q[3];
        FLOAT X[3];
        FLOAT Wp[3] = { 0.f, 0.f, 0.f };
        FLOAT Y[3] = { 0.f, 0.f, 0.f };
        FLOAT Z[3] = { 0.f, 0.f, 0.f };
        FLOAT G[3] = { 0.f, 0.f, 0.f };
        FLOAT Nn[3] = { 0.f, 0.f, 0.f };
        FLOAT Qq[3] = { 0.f, 0.f, 0.f };
        FLOAT J[3] = { 0.f, 0.f, 0.f };
        FLOAT K3[3] = { 0.f, 0.f, 0.f };
        FLOAT Lv[3] = { 0.f, 0.f, 0.f };
        FLOAT Mc[3] = { 0.f, 0.f, 0.f };
        FLOAT Nq[3] = { 0.f, 0.f, 0.f };
        FLOAT Xv[3] = { 0.f, 0.f, 0.f };
        FLOAT Dv[3] = { 0.f, 0.f, 0.f };
        FLOAT Mid[3] = { 0.f, 0.f, 0.f };
        // pc (engine 0x105bfdf0): the distance D and the side P are compared before they are rounded
        const auto Consider = [&](DOUBLE D, DOUBLE P, BYTE NewCode, FLOAT NewSep) {
            if (!(D > Best))
                return 0;
            Best = static_cast<FLOAT>(D);
            Sign = P > 0. ? -1.f : 1.f;
            Code = NewCode;
            Sep = NewSep;
            Apart = Best > Padding;
            return Apart ? 2 : 1;
        };
        Apart = Best > Padding;
        if (Apart)
            goto Done;
        {
            // cylinder 2's axis
            const DOUBLE L = McdMul(A2[0], A2[0]) + McdMul(A2[1], A2[1]);
            if (!(L >= 1e-15f))
            {
                for (INT i = 0; i < 3; i++)
                {
                    V[i] = Rel[4 + i];
                    Q[i] = Rel[i];
                }
            }
            else
            {
                McdVector3NormalizeRounded(V);
                McdVectorCrossAxis(Q, V, 2);
            }
            const DOUBLE P = McdVector3Dot(A2, T);
            const FLOAT Away = static_cast<FLOAT>(fabs(P));
            const DOUBLE D = Away - (fabs(McdVector3Dot(Q, A2)) * R1 + McdMul(AbsZ, H1) + H2);
            if (Consider(D, P, 3, H2 - Away) == 2)
                goto Done;
            // across both axes in z = 0
            X[0] = -A2[1];
            X[1] = A2[0];
            X[2] = 0.f;
            if (!(L >= 1e-15f))
            {
                X[0] = T[0];
                X[1] = T[1];
                X[2] = 0.f;
            }
            if (McdMul(X[1], X[1]) + McdMul(X[0], X[0]) >= 1e-15f)
            {
                McdVector3NormalizeRounded(X);
                const DOUBLE PX = McdVector3Dot(X, T);
                const DOUBLE DX = fabs(PX) - (static_cast<DOUBLE>(R1) + R2);
                if (Consider(DX, PX, 0xa, -R1 - static_cast<FLOAT>(DX)) == 2)
                    goto Done;
            }
        }
        {
            // cylinder 2's end centre on the side towards cylinder 1's axis, and the end plane of cylinder 1
            // facing it
            const FLOAT Pa = static_cast<FLOAT>(McdVector3Dot(A2, T));
            FLOAT E[3];
            FLOAT PaE;
            if (Pa - McdMul(A2[2], T[2]) > 0.)
            {
                for (INT i = 0; i < 3; i++)
                    E[i] = T[i] - static_cast<FLOAT>(H2 * A2[i]);
                PaE = Pa - H2;
            }
            else
            {
                for (INT i = 0; i < 3; i++)
                    E[i] = static_cast<FLOAT>(H2 * A2[i]) + T[i];
                PaE = Pa + H2;
            }
            const FLOAT Zend = McdMul(PaE, A2[2]) - T[2] > 0. ? -H1 : H1;
            if (AbsZ > 1e-8)
            {
                // from where cylinder 1's axis meets cylinder 2's end plane, across cylinder 2's axis
                FLOAT Vv[3] = { -E[0], -E[1], PaE / A2[2] - E[2] };
                McdVector3NormalizeRounded(Vv);
                Wp[0] = Vv[0] * R2;
                Wp[1] = Vv[1] * R2;
                Wp[2] = 0.f;
                if (McdMul(Wp[1], Wp[1]) + McdMul(Wp[0], Wp[0]) > 1e-15f)
                {
                    McdVector3NormalizeRounded(Wp);
                    McdVector3Cross(Y, A2, Wp);
                    if (McdVector3Dot(Y, Y) > 1e-15f)
                    {
                        McdVector3NormalizeRounded(Y);
                        McdVector3Cross(Z, Y, A2);
                        const DOUBLE P = McdVector3Dot(Wp, T);
                        const DOUBLE D = fabs(P)
                            - (fabs(McdVector3Dot(Wp, A2)) * H2
                                + fabs(McdVector3DotSecondLast(Z, Wp)) * R2 + R1);
                        if (Consider(D, P, 6, -R1 - static_cast<FLOAT>(D)) == 2)
                            goto Done;
                    }
                }
            }
            if (AbsZ > 1e-8)
            {
                // from cylinder 1's end centre to where cylinder 2's axis meets that end plane
                const DOUBLE K = (static_cast<DOUBLE>(Zend) - T[2]) / A2[2];
                FLOAT Vv[3];
                for (INT i = 0; i < 3; i++)
                    Vv[i] = static_cast<FLOAT>(K * A2[i]) + T[i];
                Vv[2] -= Zend;
                McdVector3NormalizeRounded(Vv);
                const FLOAT Rv[3] = { Vv[0] * R1, Vv[1] * R1, Vv[2] * R1 };
                const DOUBLE S = McdMul(Vv[2], R1) * A2[2] + McdMul(Rv[1], A2[1]) + McdMul(Rv[0], A2[0]);
                for (INT i = 0; i < 3; i++)
                    G[i] = Rv[i] - static_cast<FLOAT>(S * A2[i]);
                if (McdVector3Dot(G, G) > 1e-15f)
                {
                    McdVector3NormalizeRounded(G);
                    McdAxisCrossVector(Nn, 2, G);
                    if (McdVector3Dot(Nn, Nn) > 1e-15f)
                    {
                        McdVector3NormalizeRounded(Nn);
                        McdVectorCrossAxis(Qq, Nn, 2);
                        const DOUBLE P = McdVector3Dot(G, T);
                        const FLOAT Away = static_cast<FLOAT>(fabs(P));
                        const DOUBLE D = Away
                            - (fabs(McdVector3DotSecondLast(Qq, G)) * R1 + McdMul(fabsf(G[2]), H1) + R2);
                        if (Consider(D, P, 9, R2 - Away) == 2)
                            goto Done;
                    }
                }
            }
            {
                // from cylinder 1's axis to cylinder 2's end centre, across cylinder 2's axis
                const DOUBLE S = McdMul(-E[1], A2[1]) + McdMul(-E[0], A2[0]) + A2[2] * 0.f;
                J[0] = -E[0] - static_cast<FLOAT>(S * A2[0]);
                J[1] = -E[1] - static_cast<FLOAT>(S * A2[1]);
                J[2] = -static_cast<FLOAT>(S * A2[2]);
                if (McdVector3Dot(J, J) > 1e-15f)
                {
                    McdVector3NormalizeRounded(J);
                    McdVector3Cross(K3, A2, J);
                    Lv[0] = static_cast<FLOAT>(McdMul(J[0], R2) + E[0]);
                    Lv[1] = static_cast<FLOAT>(McdMul(J[1], R2) + E[1]);
                    Lv[2] = 0.f;
                    if (McdMul(Lv[1], Lv[1]) + McdMul(Lv[0], Lv[0]) > 1e-15f)
                    {
                        McdVector3NormalizeRounded(Lv);
                        const DOUBLE P = McdVector3Dot(Lv, T);
                        const DOUBLE D = fabs(P)
                            - (fabs(McdVector3Dot(Lv, A2)) * H2
                                + fabs(McdVector3Dot(Lv, J)) * R2 + R1);
                        if (Consider(D, P, 8, -R1 - static_cast<FLOAT>(D)) == 2)
                            goto Done;
                    }
                }
            }
            {
                // from cylinder 2's axis to cylinder 1's end rim, across cylinder 2's axis
                const DOUBLE S = (static_cast<DOUBLE>(T[2]) - Zend) * A2[2] + McdMul(T[1], A2[1]) + McdMul(T[0], A2[0]);
                FLOAT M2[3] = { T[0] - static_cast<FLOAT>(S * A2[0]), T[1] - static_cast<FLOAT>(S * A2[1]), 0.f };
                if (McdMul(M2[1], M2[1]) + McdMul(M2[0], M2[0]) > 1e-15f)
                {
                    McdVector3NormalizeRounded(M2);
                    for (INT i = 0; i < 3; i++)
                        Mc[i] = M2[i];
                    McdAxisCrossVector(Nq, 2, M2);
                    const FLOAT Wv[3] = { R1 * M2[0] - T[0], R1 * M2[1] - T[1], (Zend - T[2]) + R1 * M2[2] };
                    const DOUBLE S3 = McdVector3Dot(Wv, A2);
                    for (INT i = 0; i < 3; i++)
                        Xv[i] = Wv[i] - static_cast<FLOAT>(S3 * A2[i]);
                    if (McdVector3Dot(Xv, Xv) > 1e-15f)
                    {
                        McdVector3NormalizeRounded(Xv);
                        const DOUBLE P = McdVector3Dot(Xv, T);
                        const FLOAT Away = static_cast<FLOAT>(fabs(P));
                        const DOUBLE D = Away
                            - (fabs(McdVector3DotSecondLast(Xv, Mc)) * R1 + McdMul(fabsf(Xv[2]), H1) + R2);
                        if (Consider(D, P, 2, R2 - Away) == 2)
                            goto Done;
                    }
                }
            }
        }
        {
            // the nearest pair of end centres, then their rims' nearest points
            FLOAT Nearest = FLT_MAX;
            INT BestI = 0;
            INT BestJ = 0;
            FLOAT Tt = -H2;
            for (INT i = 0; i < 2; i++)
            {
                const FLOAT Cx = static_cast<FLOAT>(Tt * A2[0]) + T[0];
                const FLOAT Cy = static_cast<FLOAT>(Tt * A2[1]) + T[1];
                const FLOAT Cz = static_cast<FLOAT>(Tt * A2[2]) + T[2];
                FLOAT Zz = -H1;
                for (INT j = 0; j < 2; j++)
                {
                    const FLOAT Dz = Cz - Zz;
                    const DOUBLE D2 = McdMul(Dz, Dz) + McdMul(Cy, Cy) + McdMul(Cx, Cx);
                    if (D2 < Nearest)
                    {
                        Nearest = static_cast<FLOAT>(D2);
                        BestJ = j;
                        BestI = i;
                    }
                    Zz = Zz + (H1 + H1);
                }
                Tt = Tt + (H2 + H2);
            }
            const FLOAT Zs = static_cast<FLOAT>(BestJ * 2 - 1) * H1;
            const FLOAT Ts = static_cast<FLOAT>(BestI * 2 - 1) * H2;
            GRimPair.UX = Rel[0];
            GRimPair.VY = Rel[5];
            GRimPair.VX = Rel[4];
            GRimPair.UY = Rel[1];
            GRimPair.R1 = R1;
            GRimPair.R2 = R2;
            FLOAT C[3];
            for (INT i = 0; i < 3; i++)
                C[i] = static_cast<FLOAT>(Ts * A2[i]) + T[i];
            const DOUBLE SinAxis = AbsZ < 1.f ? sqrt(1. - McdMul(A2[2], A2[2])) : 0.;
            // only when each rim lies beyond the other cylinder's end plane by more than its own tilt
            if (!(fabsf(Zs) > fabsf(C[2])))
            {
                const DOUBLE Apart2 = static_cast<DOUBLE>(C[2]) - Zs;
                const FLOAT Dz = static_cast<FLOAT>(Apart2);
                const DOUBLE Q2 = (static_cast<DOUBLE>(Zs) - T[2]) * A2[2] + McdMul(-T[1], A2[1]) + McdMul(-T[0], A2[0]);
                if (!(SinAxis * R2 > fabs(Apart2)) && !(fabsf(Ts) > fabs(Q2)) && !(SinAxis * R1 > fabs(Q2 - Ts)))
                {
                    GRimPair.Cx = C[0];
                    GRimPair.Cy = C[1];
                    GRimPair.CU = static_cast<FLOAT>(McdMul(C[1], Rel[1]) + McdMul(Dz, Rel[2]) + McdMul(C[0], Rel[0]));
                    GRimPair.CV = static_cast<FLOAT>(McdMul(C[1], Rel[5]) + McdMul(Dz, Rel[6]) + McdMul(C[0], Rel[4]));
                    FLOAT Angles[2] = { 0.f, 0.f };
                    McdConjugateGradientMinimize(2, Angles, 0.001f, 0.001f, McdRimDistance, McdRimDistanceGradient);
                    const DOUBLE Angle1 = Angles[0];
                    const DOUBLE Angle2 = Angles[1];
                    const FLOAT P1[3] = { static_cast<FLOAT>(cos(Angle1) * R1), static_cast<FLOAT>(sin(Angle1) * R1), Zs };
                    const DOUBLE CB = cos(Angle2) * R2;
                    const DOUBLE SB = sin(Angle2) * R2;
                    FLOAT P2[3];
                    for (INT i = 0; i < 3; i++)
                    {
                        // each product and each sum is kept as a float
                        const FLOAT Across = static_cast<FLOAT>(CB * Rel[i]) + T[i];
                        const FLOAT Around = static_cast<FLOAT>(SB * Rel[4 + i]) + Across;
                        P2[i] = static_cast<FLOAT>(Ts * A2[i]) + Around;
                    }
                    Dv[0] = P2[0] - P1[0];
                    Dv[1] = P2[1] - P1[1];
                    Dv[2] = P2[2] - Zs;
                    McdVector3NormalizeRounded(Dv);
                    for (INT i = 0; i < 3; i++)
                        Mid[i] = (P2[i] + P1[i]) * 0.5f;
                    FLOAT Nv[3];
                    McdAxisCrossVector(Nv, 2, Dv);
                    FLOAT E1;
                    if (!(McdVector3Dot(Nv, Nv) >= 1e-15f))
                        E1 = H1;
                    else
                    {
                        McdVector3NormalizeRounded(Nv);
                        FLOAT Fv[3];
                        McdVectorCrossAxis(Fv, Nv, 2);
                        E1 = static_cast<FLOAT>(fabs(McdVector3Dot(Fv, Dv)) * R1 + McdMul(fabsf(Dv[2]), H1));
                    }
                    FLOAT Gv[3];
                    McdVector3Cross(Gv, A2, Dv);
                    DOUBLE E2;
                    if (!(McdVector3Dot(Gv, Gv) >= 1e-15f))
                        E2 = H2;
                    else
                    {
                        McdVector3NormalizeRounded(Gv);
                        FLOAT Hv[3];
                        McdVector3Cross(Hv, Gv, A2);
                        E2 = fabs(McdVector3Dot(Dv, A2)) * H2 + fabs(McdVector3DotSecondLast(Hv, Dv)) * R2;
                    }
                    const DOUBLE P = McdVector3Dot(Dv, T);
                    const FLOAT Away = static_cast<FLOAT>(fabs(P));
                    Consider(Away - (E2 + E1), P, static_cast<BYTE>(BestI << 2 | BestJ), static_cast<FLOAT>(E2 - Away));
                }
            }
        }
    Done:
        *Depth = Best;
        *Separation = Sep;
        if (Apart)
            return 0;
        if (Code == 0xc)
        {
            Normal[2] = Sign;
            Normal[0] = 0.f;
            Normal[1] = 0.f;
            *Dims = 2;
            for (INT i = 0; i < 3; i++)
            {
                V2a[i] = W[i];
                V2b[i] = U[i];
            }
            McdPerpendicularBasis(V1a, V1b, Ez, A2, T);
        }
        else if (Code == 3)
        {
            for (INT i = 0; i < 3; i++)
            {
                Normal[i] = Sign * A2[i];
                V1a[i] = Q[i];
                V1b[i] = V[i];
            }
            *Dims = 0x200;
            McdPerpendicularBasis(V2a, V2b, A2, Ez, T);
        }
        else
        {
            const INT Low = Code & 3;
            const INT High = (Code >> 2) & 3;
            const auto SetNormal = [&](const FLOAT* N) {
                Normal[0] = N[0] * Sign;
                Normal[1] = N[1] * Sign;
                Normal[2] = N[2] * Sign;
            };
            if (Low == 2 && High == 2)
            {
                SetNormal(X);
                *Dims = 0x303;
                McdPerpendicularBasis(V1a, V1b, Ez, A2, T);
                McdPerpendicularBasis(V2a, V2b, A2, Ez, T);
            }
            else if (Low == 2 && High == 0)
            {
                for (INT i = 0; i < 3; i++)
                {
                    V1a[i] = Mc[i];
                    V1b[i] = Nq[i];
                }
                McdPerpendicularBasis(V2a, V2b, A2, Xv, T);
                SetNormal(Xv);
                *Dims = 0x301;
            }
            else if (Low == 2)
            {
                for (INT i = 0; i < 3; i++)
                {
                    V1a[i] = Wp[i];
                    V2a[i] = Z[i];
                    V2b[i] = Y[i];
                }
                McdAxisCrossVector(V1b, 2, Wp);
                SetNormal(Wp);
                *Dims = 0x303;
            }
            else if (High != 2)
            {
                // a rim pair: the midpoint alone
                SetNormal(Dv);
                FLOAT* P = *End;
                *End += 3;
                P[0] = Mid[0];
                P[1] = Mid[1];
                P[2] = Mid[2];
                *Dims = 0;
                return 1;
            }
            else if (Low == 0)
            {
                McdPerpendicularBasis(V1a, V1b, Ez, Lv, T);
                SetNormal(Lv);
                for (INT i = 0; i < 3; i++)
                {
                    V2a[i] = J[i];
                    V2b[i] = K3[i];
                }
                *Dims = 0x103;
            }
            else
            {
                for (INT i = 0; i < 3; i++)
                {
                    V1a[i] = Qq[i];
                    V1b[i] = Nn[i];
                    V2a[i] = G[i];
                }
                McdVector3Cross(V2b, A2, G);
                SetNormal(G);
                *Dims = 0x303;
            }
        }
        McdCylinderCylinderPoints(End, Rel, R1, H1, V1a, V1b, 1, R2, H2, V2a, V2b, 1, Scale);
        return 1;
    }

    // 0x001c1960. the clipped line points deeper than a hundredth of the separating axis's depth.
    INT McdCylinderCylinderIntersect(McdModelPair* Pair, McdIntersectResult* Result)
    {
        const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
        const FLOAT Padding1 = McdModelGetPadding(Pair->Model1);
        const FLOAT Padding = McdModelGetPadding(Pair->Model2) + Padding1;
        McdCylinder* Cylinder1 = reinterpret_cast<McdCylinder*>(McdModelGetGeometry(Pair->Model1));
        McdCylinder* Cylinder2 = reinterpret_cast<McdCylinder*>(McdModelGetGeometry(Pair->Model2));
        McdFramework* Framework = Pair->Model1->Framework;
        Result->Touch = 0;
        Result->ContactCount = 0;
        // the xbox reads the cylinders' radii through the sphere's radius getter
        const FLOAT R1 = McdSphereGetRadius(reinterpret_cast<McdSphere*>(Cylinder1));
        const FLOAT H1 = McdCylinderGetHalfHeight(Cylinder1);
        const FLOAT R2 = McdSphereGetRadius(reinterpret_cast<McdSphere*>(Cylinder2));
        const FLOAT H2 = McdCylinderGetHalfHeight(Cylinder2);
        FLOAT Rel[16];
        McdMatrix4RelativeTransform(Rel, TM2, TM1);
        FLOAT Points[48][3];
        FLOAT* End = Points[0];
        FLOAT Depth;
        FLOAT Normal[3];
        FLOAT Separation;
        _WORD Dims;
        if (!McdCylinderCylinderSeparatingAxis(&Depth, Normal, &Separation, &End, &Dims, Padding, R1, H1, R2, H2, Rel,
                Framework->Scale))
            return 0;
        // pc (engine 0x105c24c0): each component is summed in its own order
        for (INT i = 0; i < 3; i++)
            Result->Normal[i] = static_cast<FLOAT>(McdRotatedComponent(TM1, i, Normal, i == 0 ? 0 : 1));
        Result->ContactCount = 0;
        McdContact* Contact = Result->Contacts;
        for (const FLOAT* P = Points[0]; P != End; P += 3)
        {
            if (Result->ContactCount >= Result->ContactMaxCount)
                break;
            const DOUBLE D = McdVector3DotUp(Normal, P) - Separation;
            if (!(D < McdMul(Depth, 0.01f)))
                continue;
            for (INT i = 0; i < 3; i++)
                Contact->Position[i] = static_cast<FLOAT>(McdRotatedComponent(TM1, i, P, i == 0 ? 2 : 1) + TM1[12 + i]);
            Contact->Dims = Dims;
            Contact->Separation = static_cast<FLOAT>(D);
            Contact->Normal[0] = Result->Normal[0];
            Contact->Normal[1] = Result->Normal[1];
            Contact->Normal[2] = Result->Normal[2];
            Result->ContactCount++;
            Contact++;
        }
        Result->Touch = Result->ContactCount > 0;
        return Result->Touch;
    }

    // 0x001ebca0. one contact between the centres, splitting the gap by the radii.
    INT McdSphereSphereIntersect(McdModelPair* Pair, McdIntersectResult* Result)
    {
        const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
        const FLOAT Padding1 = McdModelGetPadding(Pair->Model1);
        const FLOAT Padding2 = McdModelGetPadding(Pair->Model2);
        McdSphere* Sphere1 = reinterpret_cast<McdSphere*>(McdModelGetGeometry(Pair->Model1));
        McdSphere* Sphere2 = reinterpret_cast<McdSphere*>(McdModelGetGeometry(Pair->Model2));
        Result->ContactCount = 0;
        Result->Touch = 0;
        const FLOAT Radius1 = McdSphereGetRadius(Sphere1);
        const FLOAT Radius2 = McdSphereGetRadius(Sphere2);
        const FLOAT Radii = Radius2 + Radius1;
        FLOAT N[3] = { TM1[12] - TM2[12], TM1[13] - TM2[13], TM1[14] - TM2[14] };
        // pc (engine 0x105cb520): the distance and the weights are in double precision
        DOUBLE Dist = McdVector3Dot(N, N);
        if (Dist == 0.)
        {
            N[0] = 0.f;
            N[1] = 0.f;
            N[2] = 1.f;
        }
        else
        {
            Dist = sqrt(Dist);
            McdVector3Unit(N, Dist);
        }
        const FLOAT Padding = Padding2 + Padding1;
        if (Dist - Radii > Padding)
            return 0;
        if (Result->ContactMaxCount < 1)
        {
            Result->ContactCount = 0;
            Result->Touch = 1;
            return 1;
        }
        McdContact* Contact = Result->Contacts;
        Contact->Dims = 0x303;
        Contact->Normal[0] = N[0];
        Contact->Normal[1] = N[1];
        Contact->Normal[2] = N[2];
        Contact->Separation = static_cast<FLOAT>(Dist - Radii);
        const DOUBLE Inverse = Radii != 0.f ? 1. / Radii : 0.;
        const DOUBLE Weight1 = Radius2 * Inverse;
        const DOUBLE Weight2 = Inverse * Radius1;
        Contact->Position[0] = static_cast<FLOAT>(Weight1 * TM1[12]) + static_cast<FLOAT>(Weight2 * TM2[12]);
        Contact->Position[1] = static_cast<FLOAT>(Weight1 * TM1[13]) + static_cast<FLOAT>(Weight2 * TM2[13]);
        Contact->Position[2] = static_cast<FLOAT>(Weight1 * TM1[14] + static_cast<FLOAT>(Weight2 * TM2[14]));
        Result->Normal[0] = N[0];
        Result->Normal[2] = N[2];
        Result->Normal[1] = N[1];
        Result->ContactCount = 1;
        Result->Touch = 1;
        return 1;
    }

    // 0x001ebee0. the gap between the spheres at their closing speed. false under 0.001 of movement, and when they
    // move apart, with the time negated.
    INT McdSphereSphereSafeTime(McdModelPair* Pair, FLOAT MaxTime, McdSafeTimeResult* Result)
    {
        Result->Pair = Pair;
        Result->Time = MaxTime;
        const FLOAT* V1 = McdModelGetLinearVelocityPtr(Pair->Model1);
        const FLOAT* TM1 = McdModelGetTransformPtr(Pair->Model1);
        const FLOAT* V2 = McdModelGetLinearVelocityPtr(Pair->Model2);
        const FLOAT* TM2 = McdModelGetTransformPtr(Pair->Model2);
        McdSphere* Sphere1 = reinterpret_cast<McdSphere*>(McdModelGetGeometry(Pair->Model1));
        McdSphere* Sphere2 = reinterpret_cast<McdSphere*>(McdModelGetGeometry(Pair->Model2));
        const FLOAT Radius1 = McdSphereGetRadius(Sphere1);
        const FLOAT Radius2 = McdSphereGetRadius(Sphere2);
        const FLOAT D[3] = { TM2[12] - TM1[12], TM2[13] - TM1[13], TM2[14] - TM1[14] };
        const FLOAT V[3] = { V2[0] - V1[0], V2[1] - V1[1], V2[2] - V1[2] };
        // pc (engine 0x105cb750): in double precision
        const DOUBLE Speed = sqrt(McdVector3Dot(V, V));
        if (Speed * MaxTime < 0.001)
            return 0;
        const DOUBLE Time = (sqrt(McdVector3Dot(D, D)) - Radius1 - Radius2) / Speed;
        if (McdVector3Dot(V, D) < 0.)
        {
            Result->Time = static_cast<FLOAT>(Time);
            return 1;
        }
        Result->Time = static_cast<FLOAT>(Time * -1.);
        return 0;
    }

    // 0x001f01a0. empty.
    void McdConvexMeshTriangleListHook()
    {
    }

    // 0x001890e0. unlinks a geometry from its owner and frees it.
    void McdGeometryDestroyDefault(void* Ptr)
    {
        McdGeometry* Geometry = static_cast<McdGeometry*>(Ptr);
        McdFramework* Framework = Geometry->Framework;
        if (Framework->Geometries == Geometry)
            Framework->Geometries = Geometry->Next == Geometry ? nullptr : Geometry->Prev;
        Geometry->Prev->Next = Geometry->Next;
        Geometry->Next->Prev = Geometry->Prev;
        MeMemory.DestroyAligned(Geometry);
        Framework->GeometryCount--;
    }

    // 0x00189ad0
    void McdNoOp(void*, void*, void*)
    {
    }

    // 0x0018de30
    void McdNullGetAABB(void*, void*, void*)
    {
        MeFatalError(0, "Attempt to calculate the bounding box of a null geometry (perhaps you inserted it into an McdSpace?)");
    }

    // 0x0018de50
    void McdNullGetBSphere(void*, void*, void*)
    {
        MeFatalError(0, "Attempt to calculate the bounding sphere of a null geometry");
    }

    // 0x0018de70
    void McdNullMaximumPoint(void*, void*, void*)
    {
        MeFatalError(0, "Attempt to calculate a maximum point on a null geometry");
    }

    // 0x0018de90
    SWORD McdNullGetMassProperties(void*, void*, void*, void*)
    {
        MeFatalError(0, "Attempt to calculate mass properties of a null geometry");
        return 0;
    }

    // 0x004322bc. warns about drawing a null geometry only once.
    UBOOL GWarnNullDebugDraw = 1;

    // 0x0018deb0
    void McdNullDebugDraw(void*, void*, void*)
    {
        if (GWarnNullDebugDraw)
            MeWarning(0, "McdNullDebugDraw: Don't know how to draw a Null!");
        GWarnNullDebugDraw = 0;
    }
}

// 0x00188010
static void McdSphereRegisterType(McdFramework* Framework)
{
    McdGeometryRegisterType(Framework, 1, "McdSphere", McdGeometryDestroyDefault, McdSphereGetAABB, McdSphereGetBSphere, McdSphereMaximumPoint, McdSphereGetMassProperties, McdSphereDebugDraw);
}

// 0x00187be0
static void McdBoxRegisterType(McdFramework* Framework)
{
    McdGeometryRegisterType(Framework, 2, "McdBox", McdGeometryDestroyDefault, McdBoxGetAABB, McdBoxGetBSphere, McdBoxMaximumPoint, McdBoxGetMassProperties, McdBoxDebugDraw);
}

// 0x001b3c50
static void McdPlaneRegisterType(McdFramework* Framework)
{
    McdGeometryRegisterType(Framework, 3, "McdPlane", McdGeometryDestroyDefault, McdPlaneGetAABB, McdPlaneGetBSphere, McdPlaneMaximumPoint, McdPlaneGetMassProperties, McdPlaneDebugDraw);
}

// 0x00187550
static void McdCylinderRegisterType(McdFramework* Framework)
{
    McdGeometryRegisterType(Framework, 4, "McdCylinder", McdGeometryDestroyDefault, McdCylinderGetAABB, McdCylinderGetBSphere, McdCylinderMaximumPoint, McdCylinderGetMassProperties, McdCylinderDebugDraw);
}

// 0x0018b0c0
static void McdSphylRegisterType(McdFramework* Framework)
{
    McdGeometryRegisterType(Framework, 5, "McdSphyl", McdGeometryDestroyDefault, McdSphylGetAABB, McdSphylGetBSphere, McdSphylMaximumPoint, McdSphylGetMassProperties, McdNoOp);
}

// 0x00196e00
static void McdTriangleListRegisterType(McdFramework* Framework)
{
    McdGeometryRegisterType(Framework, 6, "McdTriangleList", McdTriangleListDestroy, McdTriangleListGetAABB, McdTriangleListGetBSphere, McdTriangleListMaximumPoint, McdTriangleListGetMassProperties, McdTriangleListDebugDraw);
}

// 0x0018b7f0
void McdConvexMeshRegisterType(McdFramework* Framework)
{
    McdGeometryRegisterType(Framework, 7, "McdConvexMesh", McdConvexMeshDestroy, McdConvexMeshGetAABB, McdConvexMeshGetBSphere, McdConvexMeshMaximumPoint, McdConvexMeshGetMassProperties, McdNoOp);
}

// 0x0018a8b0
void McdAggregateRegisterType(McdFramework* Framework)
{
    McdGeometryRegisterType(Framework, 8, "McdAggregate", McdAggregateDestroy, McdAggregateGetAABB, McdNoOp, McdNoOp, McdAggregateGetMassProperties, McdAggregateDebugDraw);
}

// 0x001ec080
static UBOOL McdSphereSphereRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { nullptr, nullptr, McdSphereSphereIntersect, McdSphereSphereSafeTime, 0, 0, 0 };
    McdFrameworkSetInteraction(Framework, 1, 1, &Interaction);
    return 1;
}

// 0x001ebc50
static UBOOL McdBoxBoxRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { nullptr, nullptr, McdBoxBoxIntersect, McdBoxBoxSafeTime, 0, 1, 0 };
    McdFrameworkSetInteraction(Framework, 2, 2, &Interaction);
    return 1;
}

// 0x001ea370
static UBOOL McdBoxPlaneRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { nullptr, nullptr, McdBoxPlaneIntersect, McdBoxPlaneSafeTime, 0, 1, 0 };
    McdFrameworkSetInteraction(Framework, 2, 3, &Interaction);
    return 1;
}

// 0x001e99c0
static UBOOL McdBoxSphereRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { nullptr, nullptr, McdBoxSphereIntersect, McdBoxSphereSafeTime, 0, 0, 0 };
    McdFrameworkSetInteraction(Framework, 2, 1, &Interaction);
    return 1;
}

// 0x001e94b0
static UBOOL McdSpherePlaneRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { nullptr, nullptr, McdSpherePlaneIntersect, McdSpherePlaneSafeTime, 0, 0, 0 };
    McdFrameworkSetInteraction(Framework, 1, 3, &Interaction);
    return 1;
}

// 0x001c4720
static UBOOL McdBoxCylinderRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { nullptr, nullptr, McdBoxCylinderIntersect, McdBoxCylinderSafeTime, 0, 1, 0 };
    McdFrameworkSetInteraction(Framework, 2, 4, &Interaction);
    return 1;
}

// 0x001c2a10
static UBOOL McdCylinderPlaneRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { nullptr, nullptr, McdCylinderPlaneIntersect, nullptr, 0, 1, 0 };
    McdFrameworkSetInteraction(Framework, 4, 3, &Interaction);
    return 1;
}

// 0x001c20f0
static UBOOL McdCylinderSphereRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { nullptr, nullptr, McdCylinderSphereIntersect, McdCylinderSphereSafeTime, 0, 0, 0 };
    McdFrameworkSetInteraction(Framework, 4, 1, &Interaction);
    return 1;
}

// 0x001c1bd0
static UBOOL McdCylinderCylinderRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { nullptr, nullptr, McdCylinderCylinderIntersect, McdCylinderCylinderSafeTime, 0, 1, 0 };
    McdFrameworkSetInteraction(Framework, 4, 4, &Interaction);
    return 1;
}

// 0x001be7b0
static UBOOL McdSphereTriangleListRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { nullptr, nullptr, McdSphereTriangleListIntersect, nullptr, 0, 1, 0 };
    McdFrameworkSetInteraction(Framework, 1, 6, &Interaction);
    return 1;
}

// 0x001bde10
static UBOOL McdBoxTriangleListRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { nullptr, nullptr, McdBoxTriangleListIntersect, nullptr, 0, 1, 0 };
    McdFrameworkSetInteraction(Framework, 2, 6, &Interaction);
    return 1;
}

// 0x001bc6c0
static UBOOL McdCylinderTriangleListRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { nullptr, nullptr, McdCylinderTriangleListIntersect, nullptr, 0, 1, 0 };
    McdFrameworkSetInteraction(Framework, 4, 6, &Interaction);
    return 1;
}

// 0x001b8130
static UBOOL McdSphylPlaneRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { nullptr, nullptr, McdSphylPlaneIntersect, nullptr, 0, 1, 0 };
    McdFrameworkSetInteraction(Framework, 5, 3, &Interaction);
    return 1;
}

// 0x001b83d0
static UBOOL McdSphylSphereRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { nullptr, nullptr, McdSphylSphereIntersect, nullptr, 0, 1, 0 };
    McdFrameworkSetInteraction(Framework, 5, 1, &Interaction);
    return 1;
}

// 0x001b8700
static UBOOL McdSphylSphylRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { nullptr, nullptr, McdSphylSphylIntersect, nullptr, 0, 1, 0 };
    McdFrameworkSetInteraction(Framework, 5, 5, &Interaction);
    return 1;
}

// 0x001b9290
static UBOOL McdSphylBoxRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { nullptr, nullptr, McdSphylBoxIntersect, nullptr, 0, 1, 0 };
    McdFrameworkSetInteraction(Framework, 5, 2, &Interaction);
    return 1;
}

// 0x001ba2c0
static UBOOL McdSphylCylinderRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { nullptr, nullptr, McdSphylCylinderIntersect, nullptr, 0, 1, 0 };
    McdFrameworkSetInteraction(Framework, 5, 4, &Interaction);
    return 1;
}

// 0x001ba500
static UBOOL McdSphylTriangleListRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { nullptr, nullptr, McdSphylTriangleListIntersect, nullptr, 0, 1, 0 };
    McdFrameworkSetInteraction(Framework, 5, 6, &Interaction);
    return 1;
}

// 0x0018df20
UBOOL McdConvexMeshConvexMeshRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { McdConvexHello, McdConvexGoodbye, McdConvexIntersect, nullptr, 0, 1, 0 };
    McdFrameworkSetInteraction(Framework, 7, 7, &Interaction);
    return 1;
}

// 0x0018e0b0
static UBOOL McdBoxConvexMeshRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { McdConvexHello, McdConvexGoodbye, McdConvexIntersect, nullptr, 0, 1, 0 };
    McdFrameworkSetInteraction(Framework, 2, 7, &Interaction);
    return 1;
}

// 0x0018e010
static UBOOL McdSphereConvexMeshRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { McdConvexHello, McdConvexGoodbye, McdConvexIntersect, nullptr, 0, 1, 0 };
    McdFrameworkSetInteraction(Framework, 1, 7, &Interaction);
    return 1;
}

// 0x0018e060
static UBOOL McdCylinderConvexMeshRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { McdConvexHello, McdConvexGoodbye, McdConvexIntersect, nullptr, 0, 1, 0 };
    McdFrameworkSetInteraction(Framework, 4, 7, &Interaction);
    return 1;
}

// 0x001b6c70
static UBOOL McdConvexMeshTriangleListRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { nullptr, nullptr, McdConvexMeshTriangleListIntersect, nullptr, 0, 1, 0 };
    McdFrameworkSetInteraction(Framework, 7, 6, &Interaction);
    McdFrameworkAddHook(Framework, McdConvexMeshTriangleListHook);
    return 1;
}

// 0x0018df70
static UBOOL McdConvexMeshPlaneRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { McdConvexHello, McdConvexGoodbye, McdConvexIntersect, nullptr, 0, 1, 0 };
    McdFrameworkSetInteraction(Framework, 7, 3, &Interaction);
    return 1;
}

// 0x0018dfc0
static UBOOL McdSphylConvexMeshRegisterInteraction(McdFramework* Framework)
{
    const McdInteraction Interaction = { nullptr, nullptr, McdSphylConvexMeshIntersect, nullptr, 0, 1, 0 };
    McdFrameworkSetInteraction(Framework, 5, 7, &Interaction);
    return 1;
}

// 0x0018dee0
void McdNullRegisterType(McdFramework* Framework)
{
    McdGeometryRegisterType(Framework, 0, "Null", McdGeometryDestroyDefault, McdNullGetAABB, McdNullGetBSphere, McdNullMaximumPoint,
        McdNullGetMassProperties, McdNullDebugDraw);
}

// 0x001c50e0
static void McdSphereBoxPlaneRegisterTypes(McdFramework* Framework)
{
    McdSphereRegisterType(Framework);
    McdBoxRegisterType(Framework);
    McdPlaneRegisterType(Framework);
}

// 0x0018e1c0
void McdPrimitivesRegisterTypes(McdFramework* Framework)
{
    McdSphereBoxPlaneRegisterTypes(Framework);
    McdCylinderRegisterType(Framework);
    McdTriangleListRegisterType(Framework);
    McdSphylRegisterType(Framework);
}

// 0x001c50b0
static void McdSphereBoxPlaneRegisterInteractions(McdFramework* Framework)
{
    McdSphereSphereRegisterInteraction(Framework);
    McdBoxBoxRegisterInteraction(Framework);
    McdBoxPlaneRegisterInteraction(Framework);
    McdBoxSphereRegisterInteraction(Framework);
    McdSpherePlaneRegisterInteraction(Framework);
}

// 0x0018e140
UBOOL McdPrimitivesRegisterInteractions(McdFramework* Framework)
{
    McdSphereBoxPlaneRegisterInteractions(Framework);
    // 0x001c4df0, 0x001c5090 and 0x001c4e10
    McdFrameworkSetLineSegIntersect(Framework, 1, McdSphereLineSegIntersect);
    McdFrameworkSetLineSegIntersect(Framework, 2, McdBoxLineSegIntersect);
    McdFrameworkSetLineSegIntersect(Framework, 3, McdPlaneLineSegIntersect);
    McdBoxCylinderRegisterInteraction(Framework);
    McdCylinderPlaneRegisterInteraction(Framework);
    McdCylinderSphereRegisterInteraction(Framework);
    McdCylinderCylinderRegisterInteraction(Framework);
    // 0x001bec30
    McdFrameworkSetLineSegIntersect(Framework, 4, McdCylinderLineSegIntersect);
    McdSphereTriangleListRegisterInteraction(Framework);
    McdBoxTriangleListRegisterInteraction(Framework);
    McdCylinderTriangleListRegisterInteraction(Framework);
    McdSphylPlaneRegisterInteraction(Framework);
    McdSphylSphereRegisterInteraction(Framework);
    McdSphylSphylRegisterInteraction(Framework);
    McdSphylBoxRegisterInteraction(Framework);
    McdSphylCylinderRegisterInteraction(Framework);
    McdSphylTriangleListRegisterInteraction(Framework);
    // 0x001bab80
    McdFrameworkSetLineSegIntersect(Framework, 5, McdSphylLineSegIntersect);
    return 1;
}

// 0x0018e100
UBOOL McdConvexMeshRegisterInteractions(McdFramework* Framework)
{
    McdConvexMeshConvexMeshRegisterInteraction(Framework);
    McdBoxConvexMeshRegisterInteraction(Framework);
    McdSphereConvexMeshRegisterInteraction(Framework);
    McdCylinderConvexMeshRegisterInteraction(Framework);
    McdConvexMeshTriangleListRegisterInteraction(Framework);
    McdConvexMeshPlaneRegisterInteraction(Framework);
    // 0x001b5ba0
    McdFrameworkSetLineSegIntersect(Framework, 7, McdConvexMeshLineSegIntersect);
    McdSphylConvexMeshRegisterInteraction(Framework);
    return 1;
}

// 0x0018a7b0. an aggregate meets every type the same way.
static UBOOL McdAggregateRegisterAllInteractions(McdFramework* Framework)
{
    const McdInteraction Interaction = { nullptr, nullptr, McdAggregateIntersect, nullptr, 0, 1, 0 };
    for (INT i = 0; i < Framework->GeometryTypeCount; i++)
        McdFrameworkSetInteraction(Framework, 8, i, &Interaction);
    return 1;
}

// 0x0018a890
void McdAggregateRegisterInteractions(McdFramework* Framework)
{
    McdAggregateRegisterAllInteractions(Framework);
    McdFrameworkSetLineSegIntersect(Framework, 8, McdAggregateLineSegIntersect);
}
