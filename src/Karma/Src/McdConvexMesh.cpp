#include <cmath>

#include "Core.h"
#include "Karma.h"
#include "Qhull.h"

// ---------------------------------------------------------------------------------------------- building the hull

namespace
{
    // 0x004df5a0. the hull qhull last built for; filling any other one fails.
    McdConvexHull* QhullHull = nullptr;
    // 0x004df5a4. freed after filling a hull, but nothing sets it.
    void* Unknown4df5a4 = nullptr;

    // 0x001b1fa0. runs qhull on the points and counts what the hull needs.
    UBOOL McdConvexHullRunQhull(McdConvexHull* Hull, INT Count, const FLOAT* Vertices)
    {
        if (qh_new_qhull(3, Count, const_cast<coordT*>(Vertices), False, "qhull s", nullptr, stderr))
            return 0;
        INT NumEdges = 0;
        for (facetT* facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
            NumEdges += qh_setsize(facet->neighbors);
        Hull->NumFaces = qh_qh.num_facets;
        Hull->NumEdges = NumEdges;
        Hull->NumVertices = qh_qh.num_vertices;
        QhullHull = Hull;
        return 1;
    }

    // 0x001b2020
    void McdConvexHullAllocate(McdConvexHull* Hull)
    {
        Hull->Faces = static_cast<McdConvexHullFace*>(MeMemory.Create((Hull->NumFaces + 1) * static_cast<INT>(sizeof(McdConvexHullFace))));
        Hull->Vertices =
            static_cast<McdConvexHullVertex*>(MeMemory.Create((Hull->NumVertices + 1) * static_cast<INT>(sizeof(McdConvexHullVertex))));
        Hull->Edges = static_cast<McdConvexHullEdge*>(MeMemory.Create(Hull->NumEdges * static_cast<INT>(sizeof(McdConvexHullEdge))));
        Hull->VertexEdges = static_cast<INT*>(MeMemory.Create(Hull->NumEdges * static_cast<INT>(sizeof(INT))));
    }

    // 0x001b20a0
    void McdConvexHullSetEdgeLengths(McdConvexHull* Hull)
    {
        for (INT i = 0; i < Hull->NumEdges; i++)
        {
            McdConvexHullEdge& Edge = Hull->Edges[i];
            const FLOAT* A = Hull->Vertices[Edge.Tail].Position;
            const FLOAT* B = Hull->Vertices[Edge.Head].Position;
            const FLOAT X = A[0] - B[0];
            const FLOAT Y = A[1] - B[1];
            const FLOAT Z = A[2] - B[2];
            const FLOAT Length = sqrtf(X * X + Y * Y + Z * Z);
            Edge.InvLength = Length;
            if (Length != 0.f)
                Edge.InvLength = 1.f / Length;
        }
    }

    // the first edge of the run [First, Last) whose Tail (or Head) is the vertex, or Last
    INT FindEdge(const McdConvexHull* Hull, INT First, INT Last, INT Vertex, UBOOL ByHead)
    {
        INT i = First;
        for (; i < Last; i++)
        {
            if ((ByHead ? Hull->Edges[i].Head : Hull->Edges[i].Tail) == Vertex)
                break;
        }
        return i;
    }

    // 0x001b2120. copies qhull's result into the hull, then frees qhull.
    UBOOL McdConvexHullFill(McdConvexHull* Hull)
    {
        if (QhullHull != Hull)
            return 0;

        // vertices, numbered through their visit ids
        INT NumVertices = 0;
        for (vertexT* vertex = qh_qh.vertex_list; vertex && vertex->next; vertex = vertex->next)
        {
            McdConvexHullVertex& Out = Hull->Vertices[NumVertices];
            Out.Position[0] = vertex->point[0];
            Out.Position[1] = vertex->point[1];
            Out.Position[2] = vertex->point[2];
            vertex->visitid = NumVertices++;
        }

        // faces, numbered the same way
        INT NumFaces = 0;
        for (facetT* facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
        {
            McdConvexHullFace& Out = Hull->Faces[NumFaces];
            Out.Normal[0] = facet->normal[0];
            Out.Normal[1] = facet->normal[1];
            Out.Normal[2] = facet->normal[2];
            facet->visitid = NumFaces++;
        }

        // each face's edges, walking its ridges in order and filling the run from the back
        INT NumEdges = 0;
        INT Face = 0;
        for (facetT* facet = qh_qh.facet_list; facet && facet->next; facet = facet->next, Face++)
        {
            qh_makeridges(facet);
            Hull->Faces[Face].FirstEdge = NumEdges;
            ridgeT *ridge, **ridgep;
            for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
                ridge->seen = False;
            const INT Count = qh_setsize(facet->ridges);
            NumEdges += Count;
            for (ridge = SETfirst_<ridgeT>(facet->ridges); ridge; ridge = qh_nextridge3d(ridge, facet, nullptr))
            {
                if (ridge->seen)
                    break;
                ridge->seen = True;
                const INT First = static_cast<INT>(SETfirst_<vertexT>(ridge->vertices)->visitid);
                const INT Second = static_cast<INT>(SETsecond_<vertexT>(ridge->vertices)->visitid);
                McdConvexHullEdge& Edge = Hull->Edges[NumEdges - 1];
                if (ridge->bottom == facet)
                {
                    Edge.Neighbor = static_cast<INT>(ridge->top->visitid);
                    Edge.Face = static_cast<INT>(ridge->bottom->visitid);
                    Edge.Tail = First;
                    Edge.Head = Second;
                }
                else
                {
                    Edge.Neighbor = static_cast<INT>(ridge->bottom->visitid);
                    Edge.Face = static_cast<INT>(ridge->top->visitid);
                    Edge.Tail = Second;
                    Edge.Head = First;
                }
                NumEdges--;
            }
            NumEdges += Count;
        }
        Hull->Faces[Face].FirstEdge = NumEdges;

        // each vertex's outgoing edges, going round it face by face
        INT NumVertexEdges = 0;
        INT Vertex = 0;
        for (; Vertex < Hull->NumVertices; Vertex++)
        {
            Hull->Vertices[Vertex].FirstEdge = NumVertexEdges;
            const INT StartFace = Hull->Edges[FindEdge(Hull, 0, Hull->NumEdges, Vertex, 0)].Neighbor;
            INT At = StartFace;
            do
            {
                INT First = 0;
                INT Last = Hull->NumEdges;
                if (At >= 0)
                {
                    First = Hull->Faces[At].FirstEdge;
                    Last = Hull->Faces[At + 1].FirstEdge;
                }
                At = Hull->Edges[FindEdge(Hull, First, Last, Vertex, 1)].Neighbor;
                First = 0;
                Last = Hull->NumEdges;
                if (At >= 0)
                {
                    First = Hull->Faces[At].FirstEdge;
                    Last = Hull->Faces[At + 1].FirstEdge;
                }
                Hull->VertexEdges[NumVertexEdges++] = FindEdge(Hull, First, Last, Vertex, 0);
            } while (At != StartFace);
        }
        Hull->Vertices[Vertex].FirstEdge = NumVertexEdges;

        McdConvexHullSetEdgeLengths(Hull);
        QhullHull = nullptr;
        qh_freeqhull(True);
        int CurLong, TotLong;
        qh_memfreeshort(&CurLong, &TotLong);
        if (Unknown4df5a4)
        {
            MeMemory.Destroy(Unknown4df5a4);
            Unknown4df5a4 = nullptr;
        }
        return 1;
    }

    // 0x001b2480
    UBOOL McdConvexHullBuild(McdConvexHull* Hull, INT Count, const FLOAT* Vertices)
    {
        if (!McdConvexHullRunQhull(Hull, Count, Vertices))
            return 0;
        McdConvexHullAllocate(Hull);
        return McdConvexHullFill(Hull);
    }

    // 0x0018b170. a sphere around the points (16 bytes apart): the widest of the three axis spans, grown to take in every
    // point outside it.
    void McdConvexHullBoundingSphere(const McdConvexHullVertex* Points, INT Count, FLOAT* Center, FLOAT* Radius)
    {
        if (!Count)
            return;
        FLOAT Min[3], Max[3];
        INT MinIndex[3] = { 0, 0, 0 };
        INT MaxIndex[3] = { 0, 0, 0 };
        for (INT k = 0; k < 3; k++)
            Min[k] = Max[k] = Points[0].Position[k];
        for (INT i = 1; i < Count; i++)
        {
            for (INT k = 0; k < 3; k++)
            {
                const FLOAT P = Points[i].Position[k];
                if (P < Min[k])
                {
                    MinIndex[k] = i;
                    Min[k] = P;
                }
                else if (P > Max[k])
                {
                    MaxIndex[k] = i;
                    Max[k] = P;
                }
            }
        }
        FLOAT Best = 0.f;
        for (INT k = 0; k < 3; k++)
        {
            const FLOAT* Lo = Points[MinIndex[k]].Position;
            const FLOAT* Hi = Points[MaxIndex[k]].Position;
            const FLOAT D[3] = { Hi[0] - Lo[0], Hi[1] - Lo[1], Hi[2] - Lo[2] };
            const FLOAT Span = D[0] * D[0] + D[1] * D[1] + D[2] * D[2];
            if (Span > Best)
            {
                Center[0] = D[0] * 0.5f + Lo[0];
                Center[1] = D[1] * 0.5f + Lo[1];
                Center[2] = D[2] * 0.5f + Lo[2];
                Best = Span;
            }
        }
        FLOAT R = sqrtf(Best) * 0.5f;
        FLOAT R2 = R * R;
        for (INT i = 0; i < Count; i++)
        {
            const FLOAT D[3] = { Points[i].Position[0] - Center[0], Points[i].Position[1] - Center[1], Points[i].Position[2] - Center[2] };
            const FLOAT Dist2 = D[0] * D[0] + D[1] * D[1] + D[2] * D[2];
            if (Dist2 > R2)
            {
                const FLOAT Dist = sqrtf(Dist2);
                R = (R + Dist) * 0.5f;
                R2 = R * R;
                const FLOAT Move = (Dist - R) / Dist;
                Center[0] += Move * D[0];
                Center[1] += D[1] * Move;
                Center[2] += D[2] * Move;
            }
        }
        *Radius = R;
    }

    // 0x0018b490. takes the hull over.
    McdConvexMesh* McdConvexMeshCreateFromHull(McdFramework* Framework, const McdConvexHull* Hull, FLOAT Fatness)
    {
        McdConvexMesh* Mesh = static_cast<McdConvexMesh*>(MeMemory.CreateAligned(sizeof(McdConvexMesh), 0x10));
        McdGeometryInit(&Mesh->Base, Framework, 7);
        Mesh->Hull = *Hull;
        Mesh->Fatness = Fatness;
        McdConvexHullBoundingSphere(Mesh->Hull.Vertices, Mesh->Hull.NumVertices, Mesh->BoundCenter, &Mesh->BoundRadius);
        Mesh->BoundRadius = Fatness + Mesh->BoundRadius;
        return Mesh;
    }
}

// 0x0018b4f0
McdGeometry* McdConvexMeshCreateHull(McdFramework* Framework, const FLOAT* Vertices, INT Count, FLOAT Fatness)
{
    McdConvexHull Hull;
    if (!McdConvexHullBuild(&Hull, Count, Vertices))
        return nullptr;
    return &McdConvexMeshCreateFromHull(Framework, &Hull, Fatness)->Base;
}

// ---------------------------------------------------------------------------------------------- using the hull

// 0x001b2070
void McdConvexHullFree(McdConvexHull* Hull)
{
    MeMemory.Destroy(Hull->Faces);
    MeMemory.Destroy(Hull->Vertices);
    MeMemory.Destroy(Hull->Edges);
    MeMemory.Destroy(Hull->VertexEdges);
}

// 0x001b24b0
INT McdConvexHullGetFaceEdgeCount(const McdConvexHull* Hull, INT Face)
{
    return Hull->Faces[Face + 1].FirstEdge - Hull->Faces[Face].FirstEdge;
}

// 0x001b24d0
McdConvexHullEdge* McdConvexHullGetFaceEdge(const McdConvexHull* Hull, INT Face, INT Index)
{
    return &Hull->Edges[Hull->Faces[Face].FirstEdge + Index];
}

// 0x001b24f0. the tail of the face's edge.
FLOAT* McdConvexHullGetFaceVertex(const McdConvexHull* Hull, INT Face, INT Index)
{
    return Hull->Vertices[Hull->Edges[Hull->Faces[Face].FirstEdge + Index].Tail].Position;
}

// 0x001b2520
INT McdConvexHullGetVertexEdgeCount(const McdConvexHull* Hull, INT Vertex)
{
    return Hull->Vertices[Vertex + 1].FirstEdge - Hull->Vertices[Vertex].FirstEdge;
}

// 0x001b2540. the head of the vertex's outgoing edge.
INT McdConvexHullGetVertexNeighbor(const McdConvexHull* Hull, INT Vertex, INT Index)
{
    return Hull->Edges[Hull->VertexEdges[Hull->Vertices[Vertex].FirstEdge + Index]].Head;
}

// 0x001b26d0
FLOAT McdConvexMeshSupport(const McdConvexMesh* Mesh, const FLOAT* Dir, INT Start, FLOAT Stop, INT* Vertex)
{
    const McdConvexHull* Hull = &Mesh->Hull;
    const INT NumVertices = Hull->NumVertices;
    if (Start < 0 || Start >= NumVertices)
        Start = 0;
    // pc (engine 0x105cd0f0): summed in double precision, and only the best so far is rounded to a float
    auto Along = [Hull, Dir](INT i) {
        const FLOAT* P = Hull->Vertices[i].Position;
        return static_cast<DOUBLE>(Dir[2]) * P[2] + static_cast<DOUBLE>(P[1]) * Dir[1] + static_cast<DOUBLE>(P[0]) * Dir[0];
    };
    INT Best = Start;
    FLOAT BestAlong = static_cast<FLOAT>(Along(Best));
    // climbs to the best neighbour until none is better, never stepping straight back
    INT Current = -1;
    for (INT Step = -2; Step < NumVertices; Step++)
    {
        if (Current == Best || BestAlong > Stop)
            break;
        const INT Previous = Current;
        Current = Best;
        const INT Count = McdConvexHullGetVertexEdgeCount(Hull, Current);
        for (INT i = 0; i < Count; i++)
        {
            const INT Neighbor = McdConvexHullGetVertexNeighbor(Hull, Current, i);
            if (Neighbor == Previous)
                continue;
            const DOUBLE D = Along(Neighbor);
            if (D > BestAlong)
            {
                Best = Neighbor;
                BestAlong = static_cast<FLOAT>(D);
            }
        }
    }
    *Vertex = Best;
    return BestAlong;
}

// 0x001b29e0. Mirtich's polyhedral mass properties: each face's integrals come from its projection onto the plane it
// is widest in (axes A and B, with C its normal's longest axis).
FLOAT McdConvexHullVolumeIntegrals(const McdConvexHull* Hull, FLOAT* Moments, FLOAT* SecondMoments, FLOAT* Products)
{
    for (INT i = 0; i < 3; i++)
        Products[i] = SecondMoments[i] = Moments[i] = 0.f;
    FLOAT Volume = 0.f;
    for (INT Face = 0; Face < Hull->NumFaces; Face++)
    {
        const INT Count = McdConvexHullGetFaceEdgeCount(Hull, Face);
        const FLOAT* N = Hull->Faces[Face].Normal;
        const FLOAT* V0 = McdConvexHullGetFaceVertex(Hull, Face, 0);
        const FLOAT W = -(V0[0] * N[0] + V0[1] * N[1] + V0[2] * N[2]);
        const INT C = MeVector3MaxAbsAxis(N);
        const INT A = (C + 1) % 3;
        const INT B = (A + 1) % 3;

        // the projection integrals
        FLOAT P1 = 0.f, Pa = 0.f, Pb = 0.f, Paa = 0.f, Pab = 0.f, Pbb = 0.f, Paaa = 0.f, Paab = 0.f, Pabb = 0.f, Pbbb = 0.f;
        for (INT i = 0; i < Count; i++)
        {
            const McdConvexHullEdge* Edge = McdConvexHullGetFaceEdge(Hull, Face, i);
            const FLOAT* T = Hull->Vertices[Edge->Tail].Position;
            const FLOAT* H = Hull->Vertices[Edge->Head].Position;
            const FLOAT a0 = T[A], b0 = T[B], a1 = H[A], b1 = H[B];
            const FLOAT da = a1 - a0, db = b1 - b0;
            const FLOAT a0_2 = a0 * a0, a0_3 = a0_2 * a0;
            const FLOAT b0_2 = b0 * b0, b0_3 = b0_2 * b0;
            const FLOAT a1_2 = a1 * a1, b1_3 = b1 * b1 * b1;
            const FLOAT Ca = a1 * (a1 + a0) + a0_2;
            const FLOAT Caa = Ca * a1 + a0_3;
            const FLOAT Cb = (b1 + b0) * b1 + b0_2;
            const FLOAT Cbb = Cb * b1 + b0_3;
            const FLOAT Cab = a1_2 * 3.f + (a1 * a0 + a1 * a0) + a0_2;
            const FLOAT Kab = a0_2 * 3.f + (a1 * a0 + a1 * a0) + a1_2;
            const FLOAT b1_2b0 = b1 * b1 * b0;
            const FLOAT b1b0_2 = b0_2 * b1;
            P1 += (a1 + a0) * db;
            Pa += Ca * db;
            Paa += Caa * db;
            Paaa += (Caa * a1 + a0_3 * a0) * db;
            Pb += Cb * da;
            Pbb += Cbb * da;
            Pbbb += (Cbb * b1 + b0_3 * b0) * da;
            Pab += (Kab * b0 + Cab * b1) * db;
            Paab += ((a0_3 * 4.f + Kab * a1) * b0 + (Cab * a0 + a1_2 * a1 * 4.f) * b1) * db;
            Pabb += ((b1_3 * 4.f + b1_2b0 * 3.f + b1b0_2 + b1b0_2 + b0_3) * a1 + (b0_3 * 4.f + b1_2b0 + b1_2b0 + b1b0_2 * 3.f + b1_3) * a0) *
                    da;
        }
        // P1, Pb and Pab are scaled where they are used
        Pa *= static_cast<FLOAT>(1.0 / 6.0);
        Paa *= static_cast<FLOAT>(1.0 / 12.0);
        Paaa *= static_cast<FLOAT>(1.0 / 20.0);
        Pbb *= static_cast<FLOAT>(-1.0 / 12.0);
        Pbbb *= static_cast<FLOAT>(-1.0 / 20.0);
        Paab *= static_cast<FLOAT>(1.0 / 60.0);
        Pabb *= static_cast<FLOAT>(-1.0 / 60.0);
        const FLOAT ScaledP1 = P1 * 0.5f;
        const FLOAT ScaledPb = Pb * static_cast<FLOAT>(-1.0 / 6.0);
        const FLOAT ScaledPab = Pab * static_cast<FLOAT>(1.0 / 24.0);

        // the face integrals, weighted by the normal and added up
        const FLOAT k1 = 1.f / N[C];
        const FLOAT k2 = k1 * k1;
        const FLOAT k3 = k2 * k1;
        const FLOAT nA = N[A], nB = N[B], nC = N[C];
        const FLOAT nA2 = nA * nA, nB2 = nB * nB;
        const FLOAT Along = Pa * nA + ScaledPb * nB;
        const FLOAT WP1 = ScaledP1 * W;
        const FLOAT Cross = nB * nA * ScaledPab + nB * nA * ScaledPab;
        FLOAT Fx;
        if (A == 0)
            Fx = k1 * Pa;
        else if (B == 0)
            Fx = k1 * ScaledPb;
        else
            Fx = -((WP1 + Along) * k2);
        Volume += Fx * N[0];
        Moments[A] += k1 * Paa * nA;
        Moments[B] += k1 * Pbb * nB;
        Moments[C] += ((Along + Along + WP1) * W + Cross + nA2 * Paa + nB2 * Pbb) * k3 * nC;
        SecondMoments[A] += k1 * Paaa * nA;
        SecondMoments[B] += k1 * Pbbb * nB;
        const FLOAT Cubes = (nB2 * Pabb * nA + nA2 * nB * Paab) * 3.f;
        const FLOAT Squares = (Cross + nA2 * Paa + nB2 * Pbb) * 3.f;
        SecondMoments[C] += -(k3 * k1 * (nA2 * nA * Paaa + nB2 * nB * Pbbb + Cubes + (Squares + (Along * 3.f + WP1) * W) * W)) * nC;
        Products[A] += k1 * Paab * nA;
        Products[B] += -((Pabb * nA + Pbb * W + Pbbb * nB) * k2) * nB;
        const FLOAT PaaPab = Paa * nA + ScaledPab * nB;
        const FLOAT AB = nB * nA * Paab;
        Products[C] += (nB2 * Pabb + nA2 * Paaa + AB + AB + (Pa * W + PaaPab + PaaPab) * W) * k3 * nC;
    }
    for (INT i = 0; i < 3; i++)
    {
        Moments[i] *= 0.5f;
        SecondMoments[i] *= 1.f / 3.f;
        Products[i] *= 0.5f;
    }
    return Volume;
}
