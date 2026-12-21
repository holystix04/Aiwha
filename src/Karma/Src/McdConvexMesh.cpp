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
            // pc (engine 0x105d4f60): unrounded up to the inverse
            const DOUBLE X = static_cast<DOUBLE>(A[0]) - B[0];
            const DOUBLE Y = static_cast<DOUBLE>(A[1]) - B[1];
            const DOUBLE Z = static_cast<DOUBLE>(A[2]) - B[2];
            const DOUBLE Length = sqrt(X * X + Y * Y + Z * Z);
            Edge.InvLength = static_cast<FLOAT>(Length != 0. ? 1. / Length : Length);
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
            const DOUBLE Span = static_cast<DOUBLE>(D[0]) * D[0] + static_cast<DOUBLE>(D[1]) * D[1] + static_cast<DOUBLE>(D[2]) * D[2];
            if (Span > Best)
            {
                Center[0] = static_cast<FLOAT>(D[0] * 0.5 + Lo[0]);
                Center[1] = static_cast<FLOAT>(D[1] * 0.5 + Lo[1]);
                Center[2] = static_cast<FLOAT>(D[2] * 0.5 + Lo[2]);
                Best = static_cast<FLOAT>(Span);
            }
        }
        // the radius stays unrounded to the end, only its square and the y offset are rounded
        DOUBLE R = sqrt(static_cast<DOUBLE>(Best)) * 0.5;
        FLOAT R2 = static_cast<FLOAT>(R * R);
        for (INT i = 0; i < Count; i++)
        {
            const FLOAT* P = Points[i].Position;
            const DOUBLE D[3] = { static_cast<DOUBLE>(P[0]) - Center[0], static_cast<FLOAT>(P[1] - Center[1]), static_cast<DOUBLE>(P[2]) - Center[2] };
            const DOUBLE Dist2 = D[0] * D[0] + D[1] * D[1] + D[2] * D[2];
            if (Dist2 > R2)
            {
                const DOUBLE Dist = sqrt(Dist2);
                R = (R + Dist) * 0.5;
                R2 = static_cast<FLOAT>(R * R);
                const DOUBLE Move = (Dist - R) / Dist;
                for (INT k = 0; k < 3; k++)
                    Center[k] = static_cast<FLOAT>(Move * D[k] + Center[k]);
            }
        }
        *Radius = static_cast<FLOAT>(R);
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
// pc (engine 0x105cc860): worked out in doubles, with the values below in Rounded going through a float.
FLOAT McdConvexHullVolumeIntegrals(const McdConvexHull* Hull, FLOAT* Moments, FLOAT* SecondMoments, FLOAT* Products)
{
    for (INT i = 0; i < 3; i++)
        Products[i] = SecondMoments[i] = Moments[i] = 0.f;
    const auto Rounded = [](DOUBLE Value) { return static_cast<DOUBLE>(static_cast<FLOAT>(Value)); };
    const auto Add = [](FLOAT& Sum, DOUBLE Value) { Sum = static_cast<FLOAT>(Value + Sum); };
    FLOAT Volume = 0.f;
    for (INT Face = 0; Face < Hull->NumFaces; Face++)
    {
        const INT Count = McdConvexHullGetFaceEdgeCount(Hull, Face);
        const FLOAT* N = Hull->Faces[Face].Normal;
        const FLOAT* V0 = McdConvexHullGetFaceVertex(Hull, Face, 0);
        const DOUBLE W = Rounded(-(static_cast<DOUBLE>(V0[2]) * N[2] + static_cast<DOUBLE>(V0[1]) * N[1] + static_cast<DOUBLE>(V0[0]) * N[0]));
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
            const DOUBLE a0 = T[A], b0 = T[B], a1 = H[A], b1 = H[B];
            const DOUBLE da = Rounded(a1 - a0), db = b1 - b0;
            const DOUBLE a0_2 = a0 * a0, a0_3 = Rounded(a0_2 * a0);
            const DOUBLE b0_2 = Rounded(b0 * b0), b0_3 = Rounded(b0 * b0 * b0);
            const DOUBLE a1_2 = Rounded(a1 * a1);
            const DOUBLE b1_2 = Rounded(b1 * b1), b1_3 = Rounded(b1 * b1 * b1);
            const DOUBLE Ca = (a1 + a0) * a1 + a0_2;
            const DOUBLE Caa = Rounded(Ca * a1 + a0_3);
            const DOUBLE Cb = (b1 + b0) * b1 + b0_2;
            const DOUBLE Cbb = Rounded(Cb * b1 + b0_3);
            const DOUBLE Cross = a1 * a0 + a1 * a0;
            const DOUBLE Cab = Rounded(a1_2 * 3. + Cross + a0_2);
            const DOUBLE Kab = Rounded(a0_2 * 3. + Cross + a1_2);
            const DOUBLE b1_2b0 = Rounded(b1_2 * b0);
            const DOUBLE b1b0_2 = b0_2 * b1;
            Add(P1, (a1 + a0) * db);
            Add(Pa, Rounded(Ca) * db);
            Add(Paa, Caa * db);
            Add(Paaa, (a0_3 * a0 + Caa * a1) * db);
            Add(Pb, Rounded(Cb) * da);
            Add(Pbb, Cbb * da);
            Add(Pbbb, (b0_3 * b0 + Cbb * b1) * da);
            Add(Pab, (Cab * b1 + Kab * b0) * db);
            Add(Paab, ((a1_2 * a1 * 4. + Cab * a0) * b1 + (Kab * a1 + a0_3 * 4.) * b0) * db);
            Add(Pabb, ((b1b0_2 * 3. + (b1_2b0 + b1_2b0) + b0_3 * 4. + b1_3) * a0 + (b1b0_2 + b1b0_2 + b1_2b0 * 3. + b1_3 * 4. + b0_3) * a1) * da);
        }
        const DOUBLE SP1 = P1 * 0.5;
        const DOUBLE SPa = Rounded(Pa * (1. / 6.));
        const DOUBLE SPaa = Paa * (1. / 12.);
        const DOUBLE SPaaa = Paaa * (1. / 20.);
        const DOUBLE SPb = Rounded(Pb * (-1. / 6.));
        const DOUBLE SPbb = Pbb * (-1. / 12.);
        const DOUBLE SPbbb = Pbbb * (-1. / 20.);
        const DOUBLE SPab = Rounded(Pab * (1. / 24.));
        const DOUBLE SPaab = Rounded(Paab * (1. / 60.));
        const DOUBLE SPabb = Rounded(Pabb * (-1. / 60.));

        // the face integrals, weighted by the normal and added up
        const DOUBLE nA = N[A], nB = N[B], nC = N[C];
        const DOUBLE k1 = Rounded(1. / nC);
        const DOUBLE k2 = Rounded(1. / nC * k1);
        const DOUBLE k3 = Rounded(1. / nC * k1 * k1);
        const DOUBLE nA2 = Rounded(nA * nA), nB2 = Rounded(nB * nB);
        const DOUBLE Along = Rounded(SPb * nB + SPa * nA);
        const DOUBLE WP1 = Rounded(SP1 * W);
        const DOUBLE BB = Rounded(nB2 * SPbb), AA = Rounded(nA2 * SPaa);
        const DOUBLE Cross = Rounded(nB * nA * SPab + nB * nA * SPab);
        DOUBLE Fx;
        if (A == 0)
            Fx = k1 * SPa;
        else if (B == 0)
            Fx = k1 * SPb;
        else
            Fx = -((WP1 + Along) * k2);
        Add(Volume, Fx * N[0]);
        Add(Moments[A], Rounded(k1 * SPaa) * nA);
        Add(Moments[B], Rounded(k1 * SPbb) * nB);
        Add(Moments[C], Rounded(((Along + Along + WP1) * W + Cross + AA + BB) * k3) * nC);
        Add(SecondMoments[A], Rounded(k1 * SPaaa) * nA);
        Add(SecondMoments[B], Rounded(k1 * SPbbb) * nB);
        const DOUBLE Squares = (Cross + AA + BB) * 3.;
        const DOUBLE Cubes = (nA2 * nB * SPaab + nB2 * SPabb * nA) * 3.;
        Add(SecondMoments[C], Rounded(-((((Along * 3. + WP1) * W + Squares) * W + Cubes + nB * nB2 * SPbbb + nA * nA2 * SPaaa) * (k3 * k1))) * nC);
        Add(Products[A], Rounded(k1 * SPaab) * nA);
        Add(Products[B], Rounded(-((SPbbb * nB + SPbb * W + SPabb * nA) * k2)) * nB);
        const DOUBLE PaaPab = SPab * nB + SPaa * nA;
        const DOUBLE AB = Rounded(nB * nA) * SPaab;
        Add(Products[C], ((PaaPab + PaaPab + SPa * W) * W + (AB + AB) + nA2 * SPaaa + nB2 * SPabb) * k3 * nC);
    }
    for (INT i = 0; i < 3; i++)
    {
        Moments[i] = Moments[i] * 0.5f;
        SecondMoments[i] = SecondMoments[i] * (1.f / 3.f);
        Products[i] = Products[i] * 0.5f;
    }
    return Volume;
}
