// qhull's infrequent geometric routines (geom2.c)

#include <cmath>
#include <cstring>

#include "Qhull.h"

int qh_rand_seed = 1;

namespace
{
    // pc (engine): sums and products are worked out in doubles and rounded where they are stored, see QhullGeom.cpp
    inline DOUBLE mul_(DOUBLE a, DOUBLE b)
    {
        return a * b;
    }
    inline realT store_(DOUBLE a)
    {
        return static_cast<realT>(a);
    }
    inline DOUBLE det2_(DOUBLE a1, DOUBLE a2, DOUBLE b1, DOUBLE b2)
    {
        return a1 * b2 - a2 * b1;
    }
    inline DOUBLE det3_(DOUBLE a1, DOUBLE a2, DOUBLE a3, DOUBLE b1, DOUBLE b2, DOUBLE b3, DOUBLE c1, DOUBLE c2, DOUBLE c3)
    {
        return a1 * det2_(b2, b3, c2, c3) - b1 * det2_(a2, a3, c2, c3) + c1 * det2_(a2, a3, b2, b3);
    }
}

// 0x001f0820
coordT* qh_copypoints(coordT* points, int numpoints, int dimension)
{
    const int size = numpoints * dimension * static_cast<int>(sizeof(coordT));
    coordT* newpoints = static_cast<coordT*>(MeMemory.Create(size));
    if (!newpoints)
    {
        fprintf(qh_qh.ferr, "qhull error: insufficient memory to copy %d points\n", numpoints);
        qh_errexit(qh_ERRmem, nullptr, nullptr);
    }
    memcpy(newpoints, points, size);
    return newpoints;
}

// 0x001f0880. 3-d only.
void qh_crossproduct(int dim, realT vecA[3], realT vecB[3], realT vecC[3])
{
    if (dim == 3)
    {
        vecC[0] = det2_(vecA[1], vecA[2], vecB[1], vecB[2]);
        vecC[1] = -det2_(vecA[0], vecA[2], vecB[0], vecB[2]);
        vecC[2] = det2_(vecA[0], vecA[1], vecB[0], vecB[1]);
    }
}

// 0x001f08d0. directly for 2-d and 3-d, by gaussian elimination otherwise.
realT qh_determinant(realT** rows, int dim, boolT* nearzero)
{
    DOUBLE det = 0.;
    boolT sign = False;
    *nearzero = False;
    if (dim < 2)
    {
        fprintf(qh_qh.ferr, "qhull internal error (qh_determinate): only implemented for dimension >= 2\n");
        qh_errexit(qh_ERRqhull, nullptr, nullptr);
    }
    else if (dim == 2)
    {
        det = det2_(rows[0][0], rows[0][1], rows[1][0], rows[1][1]);
        if (fabs(det) < qh_qh.NEARzero[1])
            *nearzero = True;
    }
    else if (dim == 3)
    {
        det = det3_(rows[0][0], rows[0][1], rows[0][2], rows[1][0], rows[1][1], rows[1][2], rows[2][0], rows[2][1], rows[2][2]);
        if (fabs(det) < qh_qh.NEARzero[2])
            *nearzero = True;
    }
    else
    {
        qh_gausselim(rows, dim, dim, &sign, nearzero);
        det = 1.;
        for (int i = dim; i--;)
            det *= rows[i][i];
        if (sign)
            det = -det;
    }
    return store_(det);
}

// 0x001f29e0. the default joggle for 'QJ' from the roundoff of the points.
realT qh_detjoggle(pointT* points, int numpoints, int dimension)
{
    realT maxabs = -REALmax;
    realT sumabs = 0.f;
    realT maxwidth = 0.f;
    for (int k = 0; k < dimension; k++)
    {
        realT abscoord;
        if (qh_qh.SCALElast && k == dimension - 1)
        {
            abscoord = maxwidth;
        }
        else if (qh_qh.DELAUNAY && k == dimension - 1)
        {
            abscoord = 2 * maxabs * maxabs;
        }
        else
        {
            realT maxcoord = -REALmax;
            realT mincoord = REALmax;
            for (pointT* point = points; point < points + numpoints * qh_qh.hull_dim; point += qh_qh.hull_dim)
            {
                if (maxcoord < point[k])
                    maxcoord = point[k];
                if (mincoord > point[k])
                    mincoord = point[k];
            }
            if (maxwidth < maxcoord - mincoord)
                maxwidth = maxcoord - mincoord;
            abscoord = fmaxf(maxcoord, -mincoord);
        }
        sumabs += abscoord;
        if (maxabs < abscoord)
            maxabs = abscoord;
    }
    const realT distround = qh_distround(qh_qh.hull_dim, maxabs, sumabs);
    realT joggle = static_cast<realT>(distround * qh_JOGGLEdefault);
    if (joggle < REALepsilon * qh_JOGGLEdefault)
        joggle = static_cast<realT>(REALepsilon * qh_JOGGLEdefault);
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_detjoggle: joggle=%2.2g maxwidth=%2.2g\n", joggle, maxwidth);
    return joggle;
}

// 0x001f2b70. the roundoff errors and the distances for merging, visibility and outside points that follow from them.
void qh_detroundoff()
{
    qh_option("_max-width", nullptr, &qh_qh.MAXwidth);
    if (!qh_qh.SETroundoff)
    {
        qh_qh.DISTround = qh_distround(qh_qh.hull_dim, qh_qh.MAXabs_coord, qh_qh.MAXsumcoord);
        if (qh_qh.RANDOMdist)
            qh_qh.DISTround = store_(mul_(qh_qh.RANDOMfactor, qh_qh.MAXabs_coord) + qh_qh.DISTround);
        qh_option("Error-roundoff", nullptr, &qh_qh.DISTround);
    }
    // pc (engine 0x105e90c0): the smallest normal float
    qh_qh.MINdenom_1 = FLT_MIN;
    qh_qh.MINdenom = qh_qh.MINdenom_1 * qh_qh.MAXabs_coord;
    const DOUBLE mindenom = sqrt(mul_(qh_qh.MINdenom_1, qh_qh.hull_dim));
    qh_qh.MINdenom_1_2 = store_(mindenom);
    qh_qh.MINdenom_2 = store_(mindenom * qh_qh.MAXabs_coord);
    qh_qh.ANGLEround = static_cast<realT>(1.01 * qh_qh.hull_dim * REALepsilon);
    if (qh_qh.RANDOMdist)
        qh_qh.ANGLEround += qh_qh.RANDOMfactor;
    if (qh_qh.premerge_cos < REALmax / 2)
    {
        qh_qh.premerge_cos -= qh_qh.ANGLEround;
        if (qh_qh.RANDOMdist)
            qh_option("Angle-premerge-with-random", nullptr, &qh_qh.premerge_cos);
    }
    if (qh_qh.postmerge_cos < REALmax / 2)
    {
        qh_qh.postmerge_cos -= qh_qh.ANGLEround;
        if (qh_qh.RANDOMdist)
            qh_option("Angle-postmerge-with-random", nullptr, &qh_qh.postmerge_cos);
    }
    qh_qh.premerge_centrum += 2 * qh_qh.DISTround;
    qh_qh.postmerge_centrum += 2 * qh_qh.DISTround;
    if (qh_qh.RANDOMdist && (qh_qh.MERGEexact || qh_qh.PREmerge))
        qh_option("Centrum-premerge-with-random", nullptr, &qh_qh.premerge_centrum);
    if (qh_qh.RANDOMdist && qh_qh.POSTmerge)
        qh_option("Centrum-postmerge-with-random", nullptr, &qh_qh.postmerge_centrum);
    {
        realT maxangle = 1.f;
        if (maxangle > qh_qh.premerge_cos)
            maxangle = qh_qh.premerge_cos;
        if (maxangle > qh_qh.postmerge_cos)
            maxangle = qh_qh.postmerge_cos;
        // the most two coplanar simplicial facets can be apart
        qh_qh.ONEmerge = store_(sqrt(1.0 - mul_(maxangle, maxangle)) * sqrt(static_cast<DOUBLE>(qh_qh.hull_dim)) * qh_qh.MAXwidth + qh_qh.DISTround);
        DOUBLE maxrho = mul_(qh_qh.premerge_centrum, qh_qh.hull_dim) + qh_qh.DISTround;
        if (qh_qh.ONEmerge < maxrho)
            qh_qh.ONEmerge = store_(maxrho);
        maxrho = mul_(qh_qh.postmerge_centrum, qh_qh.hull_dim) + qh_qh.DISTround;
        if (qh_qh.ONEmerge < maxrho)
            qh_qh.ONEmerge = store_(maxrho);
        if (qh_qh.MERGING)
            qh_option("_one-merge", nullptr, &qh_qh.ONEmerge);
    }
    qh_qh.NEARinside = qh_qh.ONEmerge * qh_RATIOnearinside;
    if (qh_qh.JOGGLEmax < REALmax / 2 && (qh_qh.KEEPcoplanar || qh_qh.KEEPinside))
    {
        qh_qh.KEEPnearinside = True;
        const DOUBLE maxdist = 2. * (sqrt(static_cast<DOUBLE>(qh_qh.hull_dim)) * qh_qh.JOGGLEmax + qh_qh.DISTround);
        if (qh_qh.NEARinside < maxdist)
            qh_qh.NEARinside = store_(maxdist);
    }
    if (qh_qh.KEEPnearinside)
        qh_option("_near-inside", nullptr, &qh_qh.NEARinside);
    if (qh_qh.JOGGLEmax < qh_qh.DISTround)
    {
        fprintf(qh_qh.ferr, "qhull error: the joggle for 'QJn', %.2g, is below roundoff for distance computations, %.2g\n", qh_qh.JOGGLEmax,
                qh_qh.DISTround);
        qh_errexit(qh_ERRinput, nullptr, nullptr);
    }
    if (qh_qh.MINvisible > REALmax / 2)
    {
        if (!qh_qh.MERGING)
            qh_qh.MINvisible = qh_qh.DISTround;
        else if (qh_qh.hull_dim <= 3)
            qh_qh.MINvisible = qh_qh.premerge_centrum;
        else
            qh_qh.MINvisible = qh_COPLANARratio * qh_qh.premerge_centrum;
        if (qh_qh.APPROXhull && qh_qh.MINvisible > qh_qh.MINoutside)
            qh_qh.MINvisible = qh_qh.MINoutside;
        qh_option("Visible-distance", nullptr, &qh_qh.MINvisible);
    }
    if (qh_qh.MAXcoplanar > REALmax / 2)
    {
        qh_qh.MAXcoplanar = qh_qh.MINvisible;
        qh_option("U-coplanar-distance", nullptr, &qh_qh.MAXcoplanar);
    }
    if (!qh_qh.APPROXhull)
    {
        qh_qh.MINoutside = 2 * qh_qh.MINvisible;
        const DOUBLE width = (1. - qh_qh.premerge_cos) * qh_qh.MAXabs_coord;
        if (qh_qh.premerge_cos < REALmax / 2 && qh_qh.MINoutside < width)
            qh_qh.MINoutside = store_(width);
        qh_option("Width-outside", nullptr, &qh_qh.MINoutside);
    }
    qh_qh.WIDEfacet = qh_qh.MINoutside;
    if (qh_qh.WIDEfacet < mul_(qh_WIDEcoplanar, qh_qh.MAXcoplanar))
        qh_qh.WIDEfacet = store_(mul_(qh_WIDEcoplanar, qh_qh.MAXcoplanar));
    if (qh_qh.WIDEfacet < mul_(qh_WIDEcoplanar, qh_qh.MINvisible))
        qh_qh.WIDEfacet = store_(mul_(qh_WIDEcoplanar, qh_qh.MINvisible));
    qh_option("_wide-facet", nullptr, &qh_qh.WIDEfacet);
    if (qh_qh.MINvisible > qh_qh.MINoutside + 3 * REALepsilon && !qh_qh.BESToutside && !qh_qh.FORCEoutput)
        fprintf(qh_qh.ferr, "qhull input warning: minimum visibility V%.2g is greater than \nminimum outside W%.2g.  Flipped facets are likely.\n",
                qh_qh.MINvisible, qh_qh.MINoutside);
    qh_qh.max_vertex = qh_qh.DISTround;
    qh_qh.min_vertex = -qh_qh.DISTround;
}

// 0x001f0a10. the determinant of the simplex of apex and the first dim points.
realT qh_detsimplex(pointT* apex, setT* points, int dim, boolT* nearzero)
{
    zinc_(Zdetsimplex);
    coordT* gmcoord = qh_qh.gm_matrix;
    coordT** rows = qh_qh.gm_row;
    int i = 0;
    for (pointT **pointp = qh_setelems<pointT>(points), *point; (point = *pointp++);)
    {
        if (i == dim)
            break;
        rows[i++] = gmcoord;
        pointT* coordp = point;
        pointT* coorda = apex;
        for (int k = dim; k--;)
            *(gmcoord++) = *coordp++ - *coorda++;
    }
    if (i < dim)
    {
        fprintf(qh_qh.ferr, "qhull internal error (qh_detsimplex): #points %d < dimension %d\n", i, dim);
        qh_errexit(qh_ERRqhull, nullptr, nullptr);
    }
    const realT det = qh_determinant(rows, dim, nearzero);
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_detsimplex: det=%2.2g for point p%d, dim %d, nearzero? %d\n", det, qh_pointid(apex), dim, *nearzero);
    return det;
}

// 0x001f0b10. the distance from a point to a hyperplane given by its normal and offset.
realT qh_distnorm(int dim, pointT* point, pointT* normal, realT* offsetp)
{
    DOUBLE dist = *offsetp;
    for (int k = 0; k < dim; k++)
        dist += mul_(point[k], normal[k]);
    return store_(dist);
}

// 0x001f0b40. the roundoff error of a distance computation.
realT qh_distround(int dimension, realT maxabs, realT maxsumabs)
{
    DOUBLE maxdistsum = sqrt(static_cast<DOUBLE>(dimension)) * maxabs;
    if (maxdistsum > maxsumabs)
        maxdistsum = maxsumabs;
    const realT maxround = static_cast<realT>(REALepsilon * (dimension * maxdistsum * 1.01 + maxabs));
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_distround: %2.2g maxabs %2.2g maxsumabs %2.2g maxdistsum %2.2g\n", maxround, maxabs, maxsumabs, maxdistsum);
    return maxround;
}

// 0x001f0bc0. numer/denom, or 0 with zerodiv set when the result would be too big.
realT qh_divzero(realT numer, realT denom, realT mindenom1, boolT* zerodiv)
{
    if (numer < mindenom1 && numer > -mindenom1)
    {
        if (fabsf(numer) < fabsf(denom))
        {
            *zerodiv = False;
            return numer / denom;
        }
        *zerodiv = True;
        return 0.f;
    }
    const realT temp = denom / numer;
    if (temp > mindenom1 || temp < -mindenom1)
    {
        *zerodiv = False;
        return numer / denom;
    }
    *zerodiv = True;
    return 0.f;
}

// 0x001f30f0. the area of a simplicial facet directly, or of the simplices from the centrum to each ridge.
realT qh_facetarea(facetT* facet)
{
    realT area = 0.f;
    if (facet->simplicial)
    {
        vertexT* apex = SETfirst_<vertexT>(facet->vertices);
        area = qh_facetarea_simplex(qh_qh.hull_dim, apex->point, facet->vertices, apex, facet->toporient, facet->normal, &facet->offset);
    }
    else
    {
        pointT* centrum = qh_qh.CENTERtype == qh_AScentrum ? facet->center : qh_getcentrum(facet);
        for (ridgeT **ridgep = qh_setelems<ridgeT>(facet->ridges), *ridge; (ridge = *ridgep++);)
            area += qh_facetarea_simplex(qh_qh.hull_dim, centrum, ridge->vertices, nullptr, ridge->top == facet, facet->normal, &facet->offset);
        if (qh_qh.CENTERtype != qh_AScentrum)
            qh_memfree(centrum, qh_qh.normal_size);
    }
    if (facet->upperdelaunay && qh_qh.DELAUNAY)
        area = -area;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_facetarea: f%d area %2.2g\n", facet->id, area);
    return area;
}

// 0x001f0c80. the area of the simplex from apex to the vertices (less notvertex); without notvertex the vertices are
// first projected onto the hyperplane.
realT qh_facetarea_simplex(int dim, coordT* apex, setT* vertices, vertexT* notvertex, boolT toporient, coordT* normal, realT* offset)
{
    coordT* gmcoord = qh_qh.gm_matrix;
    coordT** rows = qh_qh.gm_row;
    int i = 0;
    for (vertexT **vertexp = qh_setelems<vertexT>(vertices), *vertex; (vertex = *vertexp++);)
    {
        if (vertex == notvertex)
            continue;
        rows[i++] = gmcoord;
        pointT* coorda = apex;
        pointT* coordp = vertex->point;
        coordT* normalp = normal;
        if (notvertex)
        {
            for (int k = dim; k--;)
                *(gmcoord++) = *coordp++ - *coorda++;
        }
        else
        {
            realT dist = *offset;
            for (int k = dim; k--;)
                dist += *coordp++ * *normalp++;
            if (dist < -qh_qh.WIDEfacet)
            {
                zinc_(Znoarea);
                return 0.f;
            }
            coordp = vertex->point;
            normalp = normal;
            for (int k = dim; k--;)
                *(gmcoord++) = (*coordp++ - dist * *normalp++) - *coorda++;
        }
    }
    if (i != dim - 1)
    {
        fprintf(qh_qh.ferr, "qhull internal error (qh_facetarea_simplex): #points %d != dim %d -1\n", i, dim);
        qh_errexit(qh_ERRqhull, nullptr, nullptr);
    }
    rows[i] = gmcoord;
    if (qh_qh.DELAUNAY)
    {
        for (i = 0; i < dim - 1; i++)
            rows[i][dim - 1] = 0.f;
        for (int k = dim; k--;)
            *(gmcoord++) = 0.f;
        rows[dim - 1][dim - 1] = -1.f;
    }
    else
    {
        coordT* normalp = normal;
        for (int k = dim; k--;)
            *(gmcoord++) = *normalp++;
    }
    zinc_(Zdetsimplex);
    boolT nearzero;
    realT area = qh_determinant(rows, dim, &nearzero);
    if (toporient)
        area = -area;
    area *= qh_qh.AREAfactor;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_facetarea_simplex: area=%2.2g for point p%d, toporient %d, nearzero? %d\n", area, qh_pointid(apex), toporient, nearzero);
    return area;
}

// 0x001f3210. the voronoi center of the vertices.
pointT* qh_facetcenter(setT* vertices)
{
    setT* points = qh_settemp(qh_setsize(vertices));
    for (vertexT **vertexp = qh_setelems<vertexT>(vertices), *vertex; (vertex = *vertexp++);)
        qh_setappend(&points, vertex->point);
    pointT* center = qh_voronoi_center(qh_qh.hull_dim - 1, points);
    qh_settempfree(&points);
    return center;
}

// 0x001f0ea0. checks every new facet not yet visited; true when their normals are not all in one quadrant.
boolT qh_findbestsharp(pointT* point, facetT** bestfacet, realT* bestdist, int* numpart)
{
    boolT issharp = False;
    int* quadrant = static_cast<int*>(qh_memalloc(qh_qh.hull_dim * sizeof(int)));
    for (facetT* facet = qh_qh.newfacet_list; facet && facet->next; facet = facet->next)
    {
        if (facet == qh_qh.newfacet_list)
        {
            for (int k = qh_qh.hull_dim; k--;)
                quadrant[k] = facet->normal[k] > 0;
        }
        else if (!issharp)
        {
            for (int k = qh_qh.hull_dim; k--;)
            {
                if (quadrant[k] != (facet->normal[k] > 0))
                {
                    issharp = True;
                    break;
                }
            }
        }
        if (facet->visitid != qh_qh.visit_id)
        {
            realT dist;
            qh_distplane(point, facet, &dist);
            (*numpart)++;
            if (dist > *bestdist && (!facet->upperdelaunay || dist > qh_qh.MINoutside))
            {
                *bestdist = dist;
                *bestfacet = facet;
            }
        }
    }
    qh_memfree(quadrant, qh_qh.hull_dim * sizeof(int));
    return issharp;
}

// 0x001f1010. the best good facet the point is above, searching from facetA through the facets it is above. facetlist
// gets the facets visited, moved to the end of the facet list.
facetT* qh_findgooddist(pointT* point, facetT* facetA, realT* distp, facetT** facetlist)
{
    realT bestdist = -REALmax;
    facetT* bestfacet = nullptr;
    boolT goodseen = False;
    if (facetA->good)
    {
        zinc_(Zcheckpart);
        qh_distplane(point, facetA, &bestdist);
        bestfacet = facetA;
        goodseen = True;
    }
    qh_removefacet(facetA);
    qh_appendfacet(facetA);
    *facetlist = facetA;
    facetA->visitid = ++qh_qh.visit_id;
    for (facetT* facet = *facetlist; facet && facet->next; facet = facet->next)
    {
        for (facetT **neighborp = qh_setelems<facetT>(facet->neighbors), *neighbor; (neighbor = *neighborp++);)
        {
            if (neighbor->visitid == qh_qh.visit_id)
                continue;
            neighbor->visitid = qh_qh.visit_id;
            if (goodseen && !neighbor->good)
                continue;
            zinc_(Zcheckpart);
            realT dist;
            qh_distplane(point, neighbor, &dist);
            if (dist > 0)
            {
                qh_removefacet(neighbor);
                qh_appendfacet(neighbor);
                if (neighbor->good)
                {
                    goodseen = True;
                    if (dist > bestdist)
                    {
                        bestdist = dist;
                        bestfacet = neighbor;
                    }
                }
            }
        }
    }
    if (bestfacet)
    {
        *distp = bestdist;
        if (qh_qh.IStracing >= 2)
            fprintf(qh_qh.ferr, "qh_findgooddist: p%d is %2.2g above good facet f%d\n", qh_pointid(point), bestdist, bestfacet->id);
        return bestfacet;
    }
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_findgooddist: no good facet for p%d above f%d\n", qh_pointid(point), facetA->id);
    return nullptr;
}

// 0x001f3280. each facet's area, and the hull's total area and volume.
void qh_getarea(facetT* facetlist)
{
    if (qh_qh.REPORTfreq)
        fprintf(qh_qh.ferr, "computing area of each facet and volume of the convex hull\n");
    else if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_getarea: computing volume and area for each facet\n");
    qh_qh.totarea = qh_qh.totvol = 0.f;
    for (facetT* facet = facetlist; facet && facet->next; facet = facet->next)
    {
        if (!facet->normal)
            continue;
        if (facet->upperdelaunay && qh_qh.ATinfinity)
            continue;
        const realT area = facet->f.area = qh_facetarea(facet);
        facet->isarea = True;
        if (qh_qh.DELAUNAY)
        {
            if (facet->upperdelaunay == qh_qh.UPPERdelaunay)
                qh_qh.totarea += area;
        }
        else
        {
            qh_qh.totarea += area;
            realT dist;
            qh_distplane(qh_qh.interior_point, facet, &dist);
            qh_qh.totvol += -dist * area / qh_qh.hull_dim;
        }
        if (qh_qh.PRINTstatistics)
        {
            wadd_(Wareatot, area);
            wmax_(Wareamax, area);
            wmin_(Wareamin, area);
        }
    }
}

// 0x001f1200. orthonormalizes the rows; false for a zero row.
boolT qh_gram_schmidt(int dim, realT** row)
{
    for (int i = 0; i < dim; i++)
    {
        realT* rowi = row[i];
        realT norm = 0.f;
        for (int k = dim; k--; rowi++)
            norm += *rowi * *rowi;
        norm = static_cast<realT>(sqrt(norm));
        wmin_(Wmindenom, norm);
        if (norm == 0.f)
            return False;
        for (int k = dim; k--;)
            *(--rowi) /= norm;
        for (int j = i + 1; j < dim; j++)
        {
            realT* rowj = row[j];
            norm = 0.f;
            for (int k = dim; k--;)
                norm += *rowi++ * *rowj++;
            for (int k = dim; k--;)
                *(--rowj) -= *(--rowi) * norm;
        }
    }
    return True;
}

// 0x001f1300. whether the normal is within the 'Pdn' and 'PDn' thresholds; angle gets how far off it is.
boolT qh_inthresholds(coordT* normal, realT* angle)
{
    boolT within = True;
    if (angle)
        *angle = 0.f;
    for (int k = 0; k < qh_qh.hull_dim; k++)
    {
        realT threshold = qh_qh.lower_threshold[k];
        if (threshold > -REALmax / 2)
        {
            if (normal[k] < threshold)
                within = False;
            if (angle)
            {
                threshold -= normal[k];
                *angle += fabsf(threshold);
            }
        }
        if (qh_qh.upper_threshold[k] < REALmax / 2)
        {
            threshold = qh_qh.upper_threshold[k];
            if (normal[k] > threshold)
                within = False;
            if (angle)
            {
                threshold -= normal[k];
                *angle += fabsf(threshold);
            }
        }
    }
    return within;
}

// 0x001f33f0. 'QJ': a randomly moved copy of the input, the joggle growing on each retry.
void qh_joggleinput()
{
    if (!qh_qh.input_points)
    {
        qh_qh.input_points = qh_qh.first_point;
        qh_qh.input_malloc = qh_qh.POINTSmalloc;
        const int size = qh_qh.num_points * qh_qh.hull_dim * static_cast<int>(sizeof(coordT));
        if (!(qh_qh.first_point = static_cast<coordT*>(MeMemory.Create(size))))
        {
            fprintf(qh_qh.ferr, "qhull error: insufficient memory to joggle %d points\n", qh_qh.num_points);
            qh_errexit(qh_ERRmem, nullptr, nullptr);
        }
        qh_qh.POINTSmalloc = True;
        if (qh_qh.JOGGLEmax == 0.f)
        {
            qh_qh.JOGGLEmax = qh_detjoggle(qh_qh.input_points, qh_qh.num_points, qh_qh.hull_dim);
            qh_option("QJoggle", nullptr, &qh_qh.JOGGLEmax);
        }
    }
    else
    {
        if (!qh_qh.RERUN && qh_qh.build_cnt > qh_JOGGLEretry)
        {
            if (((qh_qh.build_cnt - qh_JOGGLEretry - 1) % qh_JOGGLEagain) == 0)
            {
                const realT maxjoggle = static_cast<realT>(qh_qh.MAXwidth * qh_JOGGLEmaxincrease);
                if (qh_qh.JOGGLEmax < maxjoggle)
                {
                    qh_qh.JOGGLEmax *= static_cast<realT>(qh_JOGGLEincrease);
                    if (qh_qh.JOGGLEmax > maxjoggle)
                        qh_qh.JOGGLEmax = maxjoggle;
                }
            }
        }
        qh_option("QJoggle", nullptr, &qh_qh.JOGGLEmax);
    }
    if (qh_qh.build_cnt > 1 && qh_qh.JOGGLEmax > fmaxf(qh_qh.MAXwidth / 4, 0.1f))
    {
        fprintf(qh_qh.ferr,
                "qhull error: the current joggle for 'QJn', %.2g, is too large for the width\nof the input.  If possible, recompile Qhull with "
                "higher-precision reals.\n",
                qh_qh.JOGGLEmax);
        qh_errexit(qh_ERRqhull, nullptr, nullptr);
    }
    int seed = qh_rand();
    qh_option("_joggle-seed", &seed, nullptr);
    if (qh_qh.IStracing)
        fprintf(qh_qh.ferr, "qh_joggleinput: joggle input by %2.2g with seed %d\n", qh_qh.JOGGLEmax, seed);
    coordT* inputp = qh_qh.input_points;
    coordT* coordp = qh_qh.first_point;
    const realT randa = static_cast<realT>(2.0 * qh_qh.JOGGLEmax / qh_RANDOMmax);
    const realT randb = -qh_qh.JOGGLEmax;
    const int size = qh_qh.num_points * qh_qh.hull_dim;
    for (int i = size; i--;)
    {
        const realT randr = static_cast<realT>(qh_rand());
        *(coordp++) = *(inputp++) + (randr * randa + randb);
    }
    if (qh_qh.DELAUNAY)
    {
        qh_qh.last_low = qh_qh.last_high = qh_qh.last_newhigh = REALmax;
        qh_setdelaunay(qh_qh.hull_dim, qh_qh.num_points, qh_qh.first_point);
    }
}

// 0x001f13d0. the coordinate with the largest absolute value.
realT* qh_maxabsval(realT* normal, int dim)
{
    realT maxval = -REALmax;
    realT* maxp = nullptr;
    realT* colp = normal;
    for (int k = dim; k--; colp++)
    {
        const realT absval = fabsf(*colp);
        if (absval > maxval)
        {
            maxval = absval;
            maxp = colp;
        }
    }
    return maxp;
}

// 0x001f36d0. the points with the largest and smallest coordinate in each dimension, and the coordinate ranges.
setT* qh_maxmin(pointT* points, int numpoints, int dimension)
{
    qh_qh.max_outside = 0.f;
    qh_qh.MAXabs_coord = 0.f;
    qh_qh.MAXwidth = -REALmax;
    qh_qh.MAXsumcoord = 0.f;
    qh_qh.min_vertex = 0.f;
    qh_qh.WAScoplanar = False;
    if (qh_qh.ZEROcentrum)
        qh_qh.ZEROall_ok = True;
    setT* set = qh_settemp(2 * dimension);
    for (int k = 0; k < dimension; k++)
    {
        pointT* minimum;
        pointT* maximum;
        if (points == qh_qh.GOODpointp)
            minimum = maximum = points + dimension;
        else
            minimum = maximum = points;
        for (pointT* point = points; point < points + numpoints * qh_qh.hull_dim; point += qh_qh.hull_dim)
        {
            if (point == qh_qh.GOODpointp)
                continue;
            if (maximum[k] < point[k])
                maximum = point;
            else if (minimum[k] > point[k])
                minimum = point;
        }
        if (k == dimension - 1)
        {
            qh_qh.MINlastcoord = minimum[k];
            qh_qh.MAXlastcoord = maximum[k];
        }
        realT maxcoord;
        if (qh_qh.SCALElast && k == dimension - 1)
        {
            maxcoord = qh_qh.MAXwidth;
        }
        else
        {
            maxcoord = fmaxf(maximum[k], -minimum[k]);
            if (qh_qh.GOODpointp)
            {
                const realT temp = fmaxf(qh_qh.GOODpointp[k], -qh_qh.GOODpointp[k]);
                if (maxcoord < temp)
                    maxcoord = temp;
            }
            const realT temp = maximum[k] - minimum[k];
            if (qh_qh.MAXwidth < temp)
                qh_qh.MAXwidth = temp;
        }
        if (qh_qh.MAXabs_coord < maxcoord)
            qh_qh.MAXabs_coord = maxcoord;
        qh_qh.MAXsumcoord += maxcoord;
        qh_setappend(&set, maximum);
        qh_setappend(&set, minimum);
        qh_qh.NEARzero[k] = 80 * qh_qh.MAXsumcoord * REALepsilon;
    }
    if (qh_qh.IStracing >= 1)
        qh_printpoints(qh_qh.ferr, "qh_maxmin: found the max and min points (by dim):", set);
    return set;
}

// 0x001f1430. the furthest an outer plane can be from its facet.
realT qh_maxouter()
{
    realT dist = fmaxf(qh_qh.max_outside, qh_qh.DISTround);
    dist += qh_qh.DISTround;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_maxouter: max distance from facet to outer plane is %2.2g max_outside is %2.2g\n", dist, qh_qh.max_outside);
    return dist;
}

// 0x001f1490. grows the simplex to dim+1 points of largest determinant, trying maxpoints before all points.
void qh_maxsimplex(int dim, setT* maxpoints, pointT* points, int numpoints, setT** simplex)
{
    pointT* minx = nullptr;
    pointT* maxx = nullptr;
    boolT nearzero;
    boolT maxnearzero = False;
    realT mincoord = REALmax;
    realT maxcoord = -REALmax;
    int sizinit = qh_setsize(*simplex);
    if (sizinit < 2)
    {
        if (qh_setsize(maxpoints) >= 2)
        {
            for (pointT **pointp = qh_setelems<pointT>(maxpoints), *point; (point = *pointp++);)
            {
                if (maxcoord < point[0])
                {
                    maxcoord = point[0];
                    maxx = point;
                }
                if (mincoord > point[0])
                {
                    mincoord = point[0];
                    minx = point;
                }
            }
        }
        else
        {
            for (pointT* point = points; point < points + numpoints * qh_qh.hull_dim; point += qh_qh.hull_dim)
            {
                if (point == qh_qh.GOODpointp)
                    continue;
                if (maxcoord < point[0])
                {
                    maxcoord = point[0];
                    maxx = point;
                }
                if (mincoord > point[0])
                {
                    mincoord = point[0];
                    minx = point;
                }
            }
        }
        qh_setunique(simplex, minx);
        if (qh_setsize(*simplex) < 2)
            qh_setunique(simplex, maxx);
        sizinit = qh_setsize(*simplex);
        if (sizinit < 2)
        {
            qh_precision("input has same x coordinate");
            if (zval_(Zsetplane) > qh_qh.hull_dim + 1)
            {
                fprintf(qh_qh.ferr, "qhull precision error (qh_maxsimplex for voronoi_center):\n%d points with the same x coordinate.\n",
                        qh_setsize(maxpoints) + numpoints);
                qh_errexit(qh_ERRprec, nullptr, nullptr);
            }
            else
            {
                fprintf(qh_qh.ferr, "qhull input error: input is less than %d-dimensional since it has the same x coordinate\n", qh_qh.hull_dim);
                qh_errexit(qh_ERRinput, nullptr, nullptr);
            }
        }
    }
    for (int k = sizinit; k < dim + 1; k++)
    {
        pointT* maxpoint = nullptr;
        realT maxdet = -REALmax;
        for (pointT **pointp = qh_setelems<pointT>(maxpoints), *point; (point = *pointp++);)
        {
            if (!qh_setin(*simplex, point))
            {
                const realT det = fabsf(qh_detsimplex(point, *simplex, k, &nearzero));
                if (det > maxdet)
                {
                    maxdet = det;
                    maxpoint = point;
                    maxnearzero = nearzero;
                }
            }
        }
        if (!maxpoint || maxnearzero)
        {
            zinc_(Zsearchpoints);
            if (!maxpoint)
            {
                if (qh_qh.IStracing)
                    fprintf(qh_qh.ferr, "qh_maxsimplex: searching all points for %d-th initial vertex.\n", k + 1);
            }
            else if (qh_qh.IStracing)
            {
                fprintf(qh_qh.ferr, "qh_maxsimplex: searching all points for %d-th initial vertex, better than p%d det %2.2g\n", k + 1,
                        qh_pointid(maxpoint), maxdet);
            }
            for (pointT* point = points; point < points + numpoints * qh_qh.hull_dim; point += qh_qh.hull_dim)
            {
                if (point == qh_qh.GOODpointp)
                    continue;
                if (!qh_setin(*simplex, point))
                {
                    const realT det = fabsf(qh_detsimplex(point, *simplex, k, &nearzero));
                    if (det > maxdet)
                    {
                        maxdet = det;
                        maxpoint = point;
                        maxnearzero = nearzero;
                    }
                }
            }
        }
        if (!maxpoint)
        {
            fprintf(qh_qh.ferr, "qhull internal error (qh_maxsimplex): not enough points available\n");
            qh_errexit(qh_ERRqhull, nullptr, nullptr);
        }
        qh_setappend(simplex, maxpoint);
        if (qh_qh.IStracing >= 1)
            fprintf(qh_qh.ferr, "qh_maxsimplex: selected point p%d for %d`th initial vertex, det=%2.2g\n", qh_pointid(maxpoint), k + 1, maxdet);
    }
}

// 0x001f1840. flips the facet when the interior point is above it.
boolT qh_orientoutside(facetT* facet)
{
    realT dist;
    qh_distplane(qh_qh.interior_point, facet, &dist);
    if (dist > 0)
    {
        for (int k = qh_qh.hull_dim; k--;)
            facet->normal[k] = -facet->normal[k];
        facet->offset = -facet->offset;
        return True;
    }
    return False;
}

// 0x001f18a0. the distances of the outer and inner planes from the facet, or for all facets when facet is null.
void qh_outerinner(facetT* facet, realT* outerplane, realT* innerplane)
{
    if (outerplane)
    {
        if (!facet || !qh_qh.maxoutdone)
            *outerplane = qh_maxouter();
        else
            *outerplane = facet->maxoutside + qh_qh.DISTround;
        if (qh_qh.JOGGLEmax < REALmax / 2)
            *outerplane += static_cast<realT>(qh_qh.JOGGLEmax * sqrt(static_cast<double>(qh_qh.hull_dim)));
    }
    if (innerplane)
    {
        if (facet)
        {
            realT mindist = REALmax;
            for (vertexT **vertexp = qh_setelems<vertexT>(facet->vertices), *vertex; (vertex = *vertexp++);)
            {
                zinc_(Zdistio);
                realT dist;
                qh_distplane(vertex->point, facet, &dist);
                if (mindist > dist)
                    mindist = dist;
            }
            *innerplane = mindist - qh_qh.DISTround;
        }
        else
        {
            *innerplane = qh_qh.min_vertex - qh_qh.DISTround;
        }
        if (qh_qh.JOGGLEmax < REALmax / 2)
            *innerplane -= static_cast<realT>(qh_qh.JOGGLEmax * sqrt(static_cast<double>(qh_qh.hull_dim)));
    }
}

// 0x001f19a0. the distance between two points, squared when dim is negative.
DOUBLE qh_pointdist(pointT* point1, pointT* point2, int dim)
{
    DOUBLE dist = 0.;
    for (int k = dim > 0 ? dim : -dim; k--;)
    {
        const DOUBLE diff = static_cast<DOUBLE>(*point1++) - *point2++;
        dist += diff * diff;
    }
    if (dim > 0)
        return sqrt(dist);
    return dist;
}

// 0x001f19e0
void qh_printmatrix(FILE* fp, const char* string, realT** rows, int numrow, int numcol)
{
    fprintf(fp, "%s\n", string);
    for (int i = 0; i < numrow; i++)
    {
        realT* rowp = rows[i];
        for (int k = 0; k < numcol; k++)
            fprintf(fp, "%6.3g ", *rowp++);
        fprintf(fp, "\n");
    }
}

// 0x001f1a70
void qh_printpoints(FILE* fp, const char* string, setT* points)
{
    if (string)
    {
        fprintf(fp, "%s", string);
        for (pointT **pointp = qh_setelems<pointT>(points), *point; (point = *pointp++);)
            fprintf(fp, " p%d", qh_pointid(point));
        fprintf(fp, "\n");
    }
    else
    {
        for (pointT **pointp = qh_setelems<pointT>(points), *point; (point = *pointp++);)
            fprintf(fp, " %d", qh_pointid(point));
        fprintf(fp, "\n");
    }
}

// 0x001f38d0. drops the coordinates whose bounds are both 0 and adds the paraboloid coordinate for a delaunay triangulation.
void qh_projectinput()
{
    int newdim = qh_qh.input_dim;
    int newnum = qh_qh.num_points;
    const int size = (qh_qh.input_dim + 1) * static_cast<int>(sizeof(signed char));
    signed char* project = static_cast<signed char*>(qh_memalloc(size));
    memset(project, 0, size);
    int k;
    for (k = 0; k < qh_qh.input_dim; k++)
    {
        if (qh_qh.lower_bound[k] == 0 && qh_qh.upper_bound[k] == 0)
        {
            project[k] = -1;
            newdim--;
        }
    }
    if (qh_qh.DELAUNAY)
    {
        project[k] = 1;
        newdim++;
        if (qh_qh.ATinfinity)
            newnum++;
    }
    if (newdim != qh_qh.hull_dim)
    {
        fprintf(qh_qh.ferr, "qhull internal error (qh_projectinput): dimension after projection %d != hull_dim %d\n", newdim, qh_qh.hull_dim);
        qh_errexit(qh_ERRqhull, nullptr, nullptr);
    }
    pointT* newpoints = static_cast<coordT*>(MeMemory.Create(newnum * newdim * sizeof(coordT)));
    if (!newpoints)
    {
        fprintf(qh_qh.ferr, "qhull error: insufficient memory to project %d points\n", qh_qh.num_points);
        qh_errexit(qh_ERRmem, nullptr, nullptr);
    }
    qh_projectpoints(project, qh_qh.input_dim + 1, qh_qh.first_point, qh_qh.num_points, qh_qh.input_dim, newpoints, newdim);
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_projectinput: updating lower and upper_bound\n");
    qh_projectpoints(project, qh_qh.input_dim + 1, qh_qh.lower_bound, 1, qh_qh.input_dim + 1, qh_qh.lower_bound, newdim + 1);
    qh_projectpoints(project, qh_qh.input_dim + 1, qh_qh.upper_bound, 1, qh_qh.input_dim + 1, qh_qh.upper_bound, newdim + 1);
    qh_memfree(project, (qh_qh.input_dim + 1) * sizeof(signed char));
    if (qh_qh.POINTSmalloc)
        MeMemory.Destroy(qh_qh.first_point);
    qh_qh.first_point = newpoints;
    qh_qh.POINTSmalloc = True;
    if (qh_qh.DELAUNAY && qh_qh.ATinfinity)
    {
        // a point at infinity: the centroid of the input above the highest paraboloid point
        coordT* coord = qh_qh.first_point;
        coordT* infinity = qh_qh.first_point + qh_qh.hull_dim * qh_qh.num_points;
        realT maxboloid = 0.f;
        for (k = qh_qh.hull_dim - 1; k--;)
            infinity[k] = 0.f;
        for (int i = qh_qh.num_points; i--;)
        {
            realT paraboloid = 0.f;
            for (k = qh_qh.hull_dim - 1; k--;)
            {
                paraboloid += *coord * *coord;
                infinity[k] += *coord;
                coord++;
            }
            *(coord++) = paraboloid;
            if (maxboloid < paraboloid)
                maxboloid = paraboloid;
        }
        for (k = qh_qh.hull_dim - 1; k--;)
            *(coord++) /= qh_qh.num_points;
        *(coord++) = static_cast<coordT>(maxboloid * 1.1);
        qh_qh.num_points++;
        if (qh_qh.IStracing)
            fprintf(qh_qh.ferr, "qh_projectinput: projected points to paraboloid for Delaunay\n");
    }
    else if (qh_qh.DELAUNAY)
    {
        qh_setdelaunay(qh_qh.hull_dim, qh_qh.num_points, qh_qh.first_point);
    }
}

// 0x001f1b10. copies the points to newdim coordinates: project is -1 to drop a coordinate and +1 to add one.
void qh_projectpoints(signed char* project, int n, realT* points, int numpoints, int dim, realT* newpoints, int newdim)
{
    int testdim = dim;
    int oldk = 0;
    int newk = 0;
    for (int k = 0; k < n; k++)
        testdim += project[k];
    if (testdim != newdim)
    {
        fprintf(qh_qh.ferr, "qhull internal error (qh_projectpoints): newdim %d should be %d after projection\n", newdim, testdim);
        qh_errexit(qh_ERRqhull, nullptr, nullptr);
    }
    for (int j = 0; j < n; j++)
    {
        if (project[j] == -1)
        {
            oldk++;
        }
        else
        {
            realT* newp = newpoints + newk++;
            realT* oldp;
            if (project[j] == +1)
            {
                if (oldk >= dim)
                    continue;
                oldp = points + oldk;
            }
            else
            {
                oldp = points + oldk++;
            }
            for (int i = numpoints; i--;)
            {
                *newp = *oldp;
                newp += newdim;
                oldp += dim;
            }
        }
        if (oldk >= dim)
            break;
    }
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_projectpoints: projected %d points from dim %d to dim %d\n", numpoints, dim, newdim);
}

// 0x001f1c30. park and miller's minimal standard generator.
int qh_rand()
{
    const int qh_rand_a = 16807;
    const int qh_rand_m = 2147483647;
    const int qh_rand_q = 127773;
    const int qh_rand_r = 2836;
    int seed = qh_rand_seed;
    const int hi = seed / qh_rand_q;
    const int lo = seed % qh_rand_q;
    const int test = qh_rand_a * lo - qh_rand_r * hi;
    if (test > 0)
        seed = test;
    else
        seed = test + qh_rand_m;
    qh_rand_seed = seed;
    return seed;
}

// 0x001f1c60
void qh_srand(int seed)
{
    if (seed < 1)
        qh_rand_seed = 1;
    else if (seed >= 2147483647)
        qh_rand_seed = 2147483647 - 1;
    else
        qh_rand_seed = seed;
}

// 0x001f1c90. a random factor near 1 for 'Rn'.
realT qh_randomfactor()
{
    const realT randr = static_cast<realT>(qh_rand());
    return randr * qh_qh.RANDOMa + qh_qh.RANDOMb;
}

// 0x001f1ce0. a random dim by dim matrix with entries in [-1, 1], rows[dim] pointing past it.
void qh_randommatrix(realT* buffer, int dim, realT** rows)
{
    realT* coord = buffer;
    realT** rowi = rows;
    for (int i = 0; i < dim; i++)
    {
        *(rowi++) = coord;
        for (int k = 0; k < dim; k++)
        {
            const realT realr = static_cast<realT>(qh_rand());
            *(coord++) = static_cast<realT>(2.0 * realr / (qh_RANDOMmax + 1) - 1.0);
        }
    }
    *rowi = coord;
}

// 0x001f3b80
void qh_rotateinput(realT** rows)
{
    if (!qh_qh.POINTSmalloc)
    {
        qh_qh.first_point = qh_copypoints(qh_qh.first_point, qh_qh.num_points, qh_qh.hull_dim);
        qh_qh.POINTSmalloc = True;
    }
    qh_rotatepoints(qh_qh.first_point, qh_qh.num_points, qh_qh.hull_dim, rows);
}

// 0x001f1d60. multiplies each point by the matrix, using row[dim] as scratch.
void qh_rotatepoints(realT* points, int numpoints, int dim, realT** row)
{
    if (qh_qh.IStracing >= 1)
        qh_printmatrix(qh_qh.ferr, "qh_rotatepoints: rotate points by", row, dim, dim);
    realT* point = points;
    for (int j = numpoints; j--; point += dim)
    {
        realT* newval = row[dim];
        realT* coord = nullptr;
        for (int i = 0; i < dim; i++)
        {
            realT* rowi = row[i];
            coord = point;
            realT sum = 0.f;
            for (int k = dim; k--;)
                sum += *rowi++ * *coord++;
            *(newval++) = sum;
        }
        for (int k = dim; k--;)
            *(--coord) = *(--newval);
    }
}

// 0x001f3be0
void qh_scaleinput()
{
    if (!qh_qh.POINTSmalloc)
    {
        qh_qh.first_point = qh_copypoints(qh_qh.first_point, qh_qh.num_points, qh_qh.hull_dim);
        qh_qh.POINTSmalloc = True;
    }
    qh_scalepoints(qh_qh.first_point, qh_qh.num_points, qh_qh.hull_dim, qh_qh.lower_bound, qh_qh.upper_bound);
}

// 0x001f1e20. scales the last coordinate from [low, high] to [0, newhigh].
void qh_scalelast(coordT* points, int numpoints, int dim, coordT low, coordT high, coordT newhigh)
{
    boolT nearzero = False;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_scalelast: scale last coordinate from [%2.2g, %2.2g] to [0,%2.2g]\n", low, high, newhigh);
    qh_qh.last_low = low;
    qh_qh.last_high = high;
    qh_qh.last_newhigh = newhigh;
    const realT scale = qh_divzero(newhigh, high - low, qh_qh.MINdenom_1, &nearzero);
    if (nearzero)
    {
        fprintf(qh_qh.ferr,
                "qhull input error: last coordinate's new bounds [0, %2.2g] too wide for\nexisting bounds [%2.2g, %2.2g] with width %2.2g\n", newhigh,
                low, high, high - low);
        qh_errexit(qh_ERRinput, nullptr, nullptr);
    }
    const realT shift = -low * newhigh / (high - low);
    coordT* coord = points + dim - 1;
    for (int i = numpoints; i--; coord += dim)
        *coord = *coord * scale + shift;
}

// 0x001f1f30. scales each coordinate to its new bounds, unless both are unset.
void qh_scalepoints(pointT* points, int numpoints, int dim, realT* newlows, realT* newhighs)
{
    boolT nearzero = False;
    for (int k = 0; k < dim; k++)
    {
        realT newhigh = newhighs[k];
        realT newlow = newlows[k];
        if (newhigh > REALmax / 2 && newlow < -REALmax / 2)
            continue;
        realT low = REALmax;
        realT high = -REALmax;
        realT* coord = points + k;
        for (int i = numpoints; i--; coord += dim)
        {
            if (low > *coord)
                low = *coord;
            if (high < *coord)
                high = *coord;
        }
        if (newhigh > REALmax / 2)
            newhigh = high;
        if (newlow < -REALmax / 2)
            newlow = low;
        if (qh_qh.DELAUNAY && k == dim - 1 && newhigh < newlow)
        {
            fprintf(qh_qh.ferr, "qhull input error: 'Qb%d' or 'QB%d' inverts paraboloid since high bound %.2g < low bound %.2g\n", k, k, newhigh,
                    newlow);
            qh_errexit(qh_ERRinput, nullptr, nullptr);
        }
        const realT scale = qh_divzero(newhigh - newlow, high - low, qh_qh.MINdenom_1, &nearzero);
        if (nearzero)
        {
            fprintf(qh_qh.ferr, "qhull input error: %d'th dimension's new bounds [%2.2g, %2.2g] too wide for\nexisting bounds [%2.2g, %2.2g]\n", k,
                    newlow, newhigh, low, high);
            qh_errexit(qh_ERRinput, nullptr, nullptr);
        }
        const realT shift = (newlow * high - low * newhigh) / (high - low);
        coord = points + k;
        for (int i = numpoints; i--; coord += dim)
            *coord = *coord * scale + shift;
        // clamped to the new bounds against roundoff
        const realT mincoord = newlow < newhigh ? newlow : newhigh;
        const realT maxcoord = newlow < newhigh ? newhigh : newlow;
        coord = points + k;
        for (int i = numpoints; i--; coord += dim)
        {
            if (*coord > maxcoord)
                *coord = maxcoord;
            if (*coord < mincoord)
                *coord = mincoord;
        }
        if (qh_qh.IStracing)
            fprintf(qh_qh.ferr, "qh_scalepoints: scaled %d'th coordinate [%2.2g, %2.2g] to [%.2g, %.2g] for %d points by %2.2g and shifted %2.2g\n", k,
                    low, high, newlow, newhigh, numpoints, scale, shift);
    }
}

// 0x001f2200. the last coordinate of each point becomes the sum of squares of the others.
void qh_setdelaunay(int dim, int count, pointT* points)
{
    if (qh_qh.IStracing)
        fprintf(qh_qh.ferr, "qh_setdelaunay: project %d points to paraboloid for Delaunay triangulation\n", count);
    coordT* coordp = points;
    for (int i = 0; i < count; i++)
    {
        coordT coord = *coordp++;
        realT paraboloid = coord * coord;
        for (int k = dim - 2; k--;)
        {
            coord = *coordp++;
            paraboloid += coord * coord;
        }
        *coordp++ = paraboloid;
    }
    if (qh_qh.last_low < REALmax / 2)
        qh_scalelast(points, count, dim, qh_qh.last_low, qh_qh.last_high, qh_qh.last_newhigh);
}

// 0x001f22a0. the dual point of a halfspace about the feasible point; false when the point is not inside it.
boolT qh_sethalfspace(int dim, coordT* coords, coordT** nextp, coordT* normal, coordT* offset, coordT* feasible)
{
    coordT* normp = normal;
    coordT* feasiblep = feasible;
    coordT* coordp = coords;
    realT dist = *offset;
    for (int k = dim; k--;)
        dist += *(normp++) * *(feasiblep++);
    if (dist <= 0)
    {
        normp = normal;
        boolT zerodiv = False;
        if (dist < -qh_qh.MINdenom)
        {
            for (int k = dim; k--;)
                *(coordp++) = *(normp++) / -dist;
        }
        else
        {
            for (int k = dim; k--;)
            {
                *(coordp++) = qh_divzero(*(normp++), -dist, qh_qh.MINdenom_1, &zerodiv);
                if (zerodiv)
                    break;
            }
        }
        if (!zerodiv)
        {
            *nextp = coordp;
            if (qh_qh.IStracing >= 4)
            {
                fprintf(qh_qh.ferr, "qh_sethalfspace: halfspace at offset %6.2g to point: ", *offset);
                coordp = coords;
                for (int k = dim; k--;)
                    fprintf(qh_qh.ferr, " %6.2g", *coordp++);
                fprintf(qh_qh.ferr, "\n");
            }
            return True;
        }
    }
    feasiblep = feasible;
    normp = normal;
    fprintf(qh_qh.ferr, "qhull input error: feasible point is not clearly inside halfspace\nfeasible point: ");
    for (int k = dim; k--;)
        fprintf(qh_qh.ferr, qh_REAL_1, *(feasiblep++));
    fprintf(qh_qh.ferr, "\n     halfspace: ");
    for (int k = dim; k--;)
        fprintf(qh_qh.ferr, qh_REAL_1, *(normp++));
    fprintf(qh_qh.ferr, "\n     at offset: ");
    fprintf(qh_qh.ferr, qh_REAL_1, *offset);
    fprintf(qh_qh.ferr, " and distance: ");
    fprintf(qh_qh.ferr, qh_REAL_1, dist);
    fprintf(qh_qh.ferr, "\n");
    return False;
}

// 0x001f2520. the dual points of count halfspaces (normal then offset each) about the feasible point.
coordT* qh_sethalfspace_all(int dim, int count, coordT* halfspaces, pointT* feasible)
{
    if (qh_qh.IStracing)
        fprintf(qh_qh.ferr, "qh_sethalfspace_all: compute dual for halfspace intersection\n");
    const int newdim = dim - 1;
    pointT* newpoints = static_cast<coordT*>(MeMemory.Create(count * newdim * sizeof(coordT)));
    if (!newpoints)
    {
        fprintf(qh_qh.ferr, "qhull error: insufficient memory to compute dual of %d halfspaces\n", count);
        qh_errexit(qh_ERRmem, nullptr, nullptr);
    }
    coordT* coordp = newpoints;
    coordT* normalp = halfspaces;
    for (int i = 0; i < count; i++)
    {
        coordT* offsetp = normalp + newdim;
        if (!qh_sethalfspace(newdim, coordp, &coordp, normalp, offsetp, feasible))
        {
            fprintf(qh_qh.ferr, "The halfspace was at index %d\n", i);
            qh_errexit(qh_ERRinput, nullptr, nullptr);
        }
        normalp = offsetp + 1;
    }
    return newpoints;
}

// 0x001f25f0. the center of the sphere through dim+1 of the points (chosen by qh_maxsimplex when there are more).
pointT* qh_voronoi_center(int dim, setT* points)
{
    pointT* center = static_cast<pointT*>(qh_memalloc(qh_qh.center_size));
    const int size = qh_setsize(points);
    setT* simplex = points;
    if (size < dim + 1)
    {
        fprintf(qh_qh.ferr, "qhull internal error (qh_voronoi_center):\n  need at least %d points to construct a Voronoi center\n", dim + 1);
        qh_errexit(qh_ERRqhull, nullptr, nullptr);
    }
    else if (size > dim + 1)
    {
        simplex = qh_settemp(dim + 1);
        qh_maxsimplex(dim, points, nullptr, 0, &simplex);
    }
    pointT* point0 = SETfirst_<pointT>(simplex);
    coordT* gmcoord = qh_qh.gm_matrix;
    for (int k = 0; k < dim; k++)
    {
        qh_qh.gm_row[k] = gmcoord;
        for (pointT **pointp = qh_setelems<pointT>(simplex), *point; (point = *pointp++);)
        {
            if (point != point0)
                *(gmcoord++) = point[k] - point0[k];
        }
    }
    realT* sum2row = gmcoord;
    for (int i = 0; i < dim; i++)
    {
        realT sum2 = 0.f;
        for (int k = 0; k < dim; k++)
        {
            realT* diffp = qh_qh.gm_row[k] + i;
            sum2 += *diffp * *diffp;
        }
        *(gmcoord++) = sum2;
    }
    boolT nearzero;
    boolT infinite;
    const realT det = qh_determinant(qh_qh.gm_row, dim, &nearzero);
    const realT factor = qh_divzero(0.5f, det, qh_qh.MINdenom, &infinite);
    if (infinite)
    {
        for (int k = dim; k--;)
            center[k] = static_cast<pointT>(qh_INFINITE);
        if (qh_qh.IStracing)
            qh_printpoints(qh_qh.ferr, "qh_voronoi_center: at infinity for ", simplex);
    }
    else
    {
        // cramer's rule with the squared lengths as each column in turn
        for (int i = 0; i < dim; i++)
        {
            gmcoord = qh_qh.gm_matrix;
            realT* sum2p = sum2row;
            for (int k = 0; k < dim; k++)
            {
                qh_qh.gm_row[k] = gmcoord;
                if (k == i)
                {
                    for (int j = dim; j--;)
                        *(gmcoord++) = *sum2p++;
                }
                else
                {
                    for (pointT **pointp = qh_setelems<pointT>(simplex), *point; (point = *pointp++);)
                    {
                        if (point != point0)
                            *(gmcoord++) = point[k] - point0[k];
                    }
                }
            }
            center[i] = qh_determinant(qh_qh.gm_row, dim, &nearzero) * factor + point0[i];
        }
        if (qh_qh.IStracing >= 3)
        {
            fprintf(qh_qh.ferr, "qh_voronoi_center: det %2.2g factor %2.2g ", det, factor);
            qh_printmatrix(qh_qh.ferr, "center:", &center, 1, dim);
            if (qh_qh.IStracing >= 5)
            {
                qh_printpoints(qh_qh.ferr, "points", simplex);
                for (pointT **pointp = qh_setelems<pointT>(simplex), *point; (point = *pointp++);)
                    fprintf(qh_qh.ferr, "p%d dist %.2g, ", qh_pointid(point), qh_pointdist(point, center, dim));
                fprintf(qh_qh.ferr, "\n");
            }
        }
    }
    if (simplex != points)
        qh_settempfree(&simplex);
    return center;
}
