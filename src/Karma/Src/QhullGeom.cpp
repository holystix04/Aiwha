// qhull's geometric routines (geom.c)
// pc (engine): built as x87 code with the unit at 53 bits, so an expression is worked out in doubles and rounded to a float
// where it is stored. that decides which points count as lying in one plane, and with it the order of a hull's faces.

#include <cmath>

#include "Qhull.h"

namespace
{
    // a product and a difference as the pc has them
    inline DOUBLE mul_(DOUBLE a, DOUBLE b)
    {
        return a * b;
    }
    inline DOUBLE sub_(DOUBLE a, DOUBLE b)
    {
        return a - b;
    }
    inline realT store_(DOUBLE a)
    {
        return static_cast<realT>(a);
    }
    // the small determinants used by qh_sethyperplane_det
    inline DOUBLE det2_(DOUBLE a1, DOUBLE a2, DOUBLE b1, DOUBLE b2)
    {
        return a1 * b2 - a2 * b1;
    }
    inline DOUBLE det3_(DOUBLE a1, DOUBLE a2, DOUBLE a3, DOUBLE b1, DOUBLE b2, DOUBLE b3, DOUBLE c1, DOUBLE c2, DOUBLE c3)
    {
        return a1 * det2_(b2, b3, c2, c3) - b1 * det2_(a2, a3, c2, c3) + c1 * det2_(a2, a3, b2, b3);
    }
}

// 0x001fd2f0. back substitution on an upper triangular matrix, the last column set to +-1.
void qh_backnormal(realT** rows, int numrow, int numcol, boolT sign, coordT* normal, boolT* nearzero)
{
    int zerocol = -1;
    coordT* normalp = normal + numcol - 1;
    *normalp-- = sign ? -1.f : 1.f;
    int i;
    for (i = numrow; i--;)
    {
        *normalp = 0.f;
        coordT* ai = rows[i] + i + 1;
        coordT* ak = normalp + 1;
        for (int j = i + 1; j < numcol; j++)
            *normalp = store_(*normalp - mul_(*ai++, *ak++));
        const realT diagonal = rows[i][i];
        if (fabsf(diagonal) > qh_qh.MINdenom_2)
        {
            *(normalp--) /= diagonal;
        }
        else
        {
            boolT waszero = False;
            *normalp = qh_divzero(*normalp, diagonal, qh_qh.MINdenom_1_2, &waszero);
            if (waszero)
            {
                zerocol = i;
                *(normalp--) = sign ? -1.f : 1.f;
                for (coordT* normal_tail = normalp + 2; normal_tail < normal + numcol; normal_tail++)
                    *normal_tail = 0.f;
            }
            else
            {
                normalp--;
            }
        }
    }
    if (zerocol != -1)
    {
        zinc_(Zback0);
        *nearzero = True;
        if (qh_qh.IStracing >= 4)
            fprintf(qh_qh.ferr, "qh_backnormal: zero diagonal at column %d.\n", i);
        qh_precision("zero diagonal on back substitution");
    }
}

// 0x001fd4d0. the signed distance from the point to the facet's hyperplane.
void qh_distplane(pointT* point, facetT* facet, realT* dist)
{
    coordT* normal = facet->normal;
    switch (qh_qh.hull_dim)
    {
    case 2:
        *dist = store_(mul_(point[1], normal[1]) + mul_(point[0], normal[0]) + facet->offset);
        break;
    case 3:
        *dist = store_(mul_(point[2], normal[2]) + mul_(point[1], normal[1]) + mul_(point[0], normal[0]) +
                       facet->offset);
        break;
    case 4:
        *dist = store_(mul_(point[3], normal[3]) + mul_(point[2], normal[2]) + mul_(point[1], normal[1]) +
                       mul_(point[0], normal[0]) + facet->offset);
        break;
    case 5:
        *dist = store_(mul_(point[4], normal[4]) + mul_(point[3], normal[3]) + mul_(point[2], normal[2]) +
                       mul_(point[1], normal[1]) + mul_(point[0], normal[0]) + facet->offset);
        break;
    case 6:
        *dist = store_(mul_(point[5], normal[5]) + mul_(point[4], normal[4]) + mul_(point[3], normal[3]) +
                       mul_(point[2], normal[2]) + mul_(point[1], normal[1]) + mul_(point[0], normal[0]) +
                       facet->offset);
        break;
    case 7:
        *dist = store_(mul_(point[6], normal[6]) + mul_(point[5], normal[5]) + mul_(point[4], normal[4]) +
                       mul_(point[3], normal[3]) + mul_(point[2], normal[2]) + mul_(point[1], normal[1]) +
                       mul_(point[0], normal[0]) + facet->offset);
        break;
    case 8:
        *dist = store_(mul_(point[7], normal[7]) + mul_(point[6], normal[6]) + mul_(point[5], normal[5]) +
                       mul_(point[4], normal[4]) + mul_(point[3], normal[3]) + mul_(point[2], normal[2]) +
                       mul_(point[1], normal[1]) + mul_(point[0], normal[0]) + facet->offset);
        break;
    default:
    {
        *dist = facet->offset;
        coordT* coordp = point;
        for (int k = qh_qh.hull_dim; k--;)
            *dist = store_(mul_(*coordp++, *normal++) + *dist);
        break;
    }
    }
    zinc_(Zdistplane);
    if (!qh_qh.RANDOMdist && qh_qh.IStracing < 4)
        return;
    if (qh_qh.RANDOMdist)
    {
        const DOUBLE randr = qh_rand();
        *dist = store_((2.0 * randr / qh_RANDOMmax - 1.0) * qh_qh.MAXabs_coord * qh_qh.RANDOMfactor + *dist);
    }
    if (qh_qh.IStracing >= 4)
    {
        fprintf(qh_qh.ferr, "qh_distplane: ");
        fprintf(qh_qh.ferr, qh_REAL_1, *dist);
        fprintf(qh_qh.ferr, "from p%d to f%d\n", qh_pointid(point), facet->id);
    }
}

// 0x001fd690. the best facet for a point by a directed search of neighbors from startfacet. with isoutside and newfacets it
// partitions a point among the new facets, with isoutside alone it finds a facet for it, and with bestoutside alone it
// raises maxoutside for the check of the output.
facetT* qh_findbest(pointT* point, facetT* startfacet, boolT bestoutside, boolT newfacets, boolT noupper, realT* dist, boolT* isoutside,
                    int* numpart)
{
    realT bestdist = -REALmax / 2;
    facetT* bestfacet = nullptr;
    const int oldtrace = qh_qh.IStracing;
    int searchsize = 0;
    const boolT ischeckmax = bestoutside && !newfacets && !isoutside;
    const boolT ispartition = newfacets && isoutside;
    const boolT isfindfacet = !newfacets && isoutside;
    const boolT testhorizon = ispartition && (bestoutside || qh_qh.APPROXhull || qh_qh.MERGING);
    if (!ischeckmax && !ispartition && !isfindfacet)
    {
        fprintf(qh_qh.ferr, "qhull internal error (qh_findbest): unknown combination of arguments\n");
        qh_errexit(qh_ERRqhull, startfacet, nullptr);
    }
    if (qh_qh.TRACElevel && qh_qh.TRACEpoint >= 0 && qh_qh.TRACEpoint == qh_pointid(point))
    {
        qh_qh.IStracing = qh_qh.TRACElevel;
        fprintf(qh_qh.ferr, "qh_findbest: point p%d starting at f%d bestoutside? %d newfacets %d\n", qh_qh.TRACEpoint, startfacet->id, bestoutside,
                newfacets);
        fprintf(qh_qh.ferr, "  ischeckmax %d ispartition %d isfindfacet %d testhorizon %d\n", ischeckmax, ispartition, isfindfacet, testhorizon);
        fprintf(qh_qh.ferr, "  Last point added to hull was p%d.", qh_qh.furthest_id);
        fprintf(qh_qh.ferr, "  Last merge was #%d.\n", zval_(Ztotmerge));
    }
    if (isoutside)
        *isoutside = True;
    if (!startfacet->flipped)
    {
        *numpart = 1;
        qh_distplane(point, startfacet, dist);
        if (!startfacet->upperdelaunay || (!noupper && *dist >= qh_qh.MINoutside))
        {
            bestdist = *dist;
            bestfacet = startfacet;
            if (!bestoutside && *dist >= qh_qh.MINoutside)
            {
                qh_qh.IStracing = oldtrace;
                return bestfacet;
            }
        }
        if (ischeckmax && (!qh_qh.ONLYgood || startfacet->good) && *dist > startfacet->maxoutside)
            startfacet->maxoutside = *dist;
    }
    realT searchdist;
    if (ispartition)
        searchdist = 2 * qh_qh.DISTround;
    else
        searchdist = store_(mul_(2, qh_qh.DISTround) + fmaxf(qh_qh.MINvisible, qh_qh.MAXcoplanar) + qh_qh.max_outside);
    realT cutoff = bestdist - searchdist;
    realT mincutoff = 0.f;
    if (ischeckmax)
    {
        mincutoff = -(qh_qh.DISTround - fmaxf(qh_qh.MINvisible, qh_qh.MAXcoplanar));
        if (cutoff > mincutoff)
            cutoff = mincutoff;
    }
    startfacet->visitid = ++qh_qh.visit_id;
    facetT* facet = startfacet;
    do
    {
    LABELrestart:
        boolT newbest = False;
        if (qh_qh.IStracing >= 4)
            fprintf(qh_qh.ferr, "qh_findbest: neighbors of f%d, bestdist %2.2g cutoff %2.2g searchdist %2.2g\n", facet->id, bestdist, cutoff,
                    searchdist);
        for (facetT **neighborp = qh_setelems<facetT>(facet->neighbors), *neighbor; (neighbor = *neighborp++);)
        {
            if (ispartition && !neighbor->newfacet)
                continue;
            if (!neighbor->flipped)
            {
                if (neighbor->visitid == qh_qh.visit_id)
                    continue;
                neighbor->visitid = qh_qh.visit_id;
                (*numpart)++;
                qh_distplane(point, neighbor, dist);
                if (!bestoutside && *dist >= qh_qh.MINoutside && (!noupper || !facet->upperdelaunay))
                {
                    qh_qh.IStracing = oldtrace;
                    return neighbor;
                }
                if (ischeckmax)
                {
                    if ((!qh_qh.ONLYgood || neighbor->good) && *dist > neighbor->maxoutside)
                        neighbor->maxoutside = *dist;
                    else if (bestfacet && *dist < cutoff)
                        continue;
                }
                else if (bestfacet && *dist < cutoff)
                {
                    continue;
                }
                if (*dist > bestdist)
                {
                    if (!neighbor->upperdelaunay || (bestoutside && !noupper && *dist >= qh_qh.MINoutside))
                    {
                        if (ischeckmax)
                        {
                            bestdist = *dist;
                            bestfacet = neighbor;
                            cutoff = bestdist - searchdist;
                            if (cutoff > mincutoff)
                                cutoff = mincutoff;
                        }
                        else if (*dist > static_cast<DOUBLE>(searchdist) + bestdist)
                        {
                            // a much better facet: start the search over from it
                            bestdist = *dist;
                            bestfacet = neighbor;
                            cutoff = bestdist - searchdist;
                            searchsize = 0;
                            facet = neighbor;
                            if (newbest)
                                facet->visitid = ++qh_qh.visit_id;
                            goto LABELrestart;
                        }
                        else
                        {
                            bestdist = *dist;
                            bestfacet = neighbor;
                            cutoff = bestdist - searchdist;
                        }
                        newbest = True;
                    }
                }
            }
            if (!searchsize++)
            {
                qh_qh.searchset->e[0].p = neighbor;
                qh_settruncate(qh_qh.searchset, 1);
            }
            else
            {
                qh_setappend(&qh_qh.searchset, neighbor);
            }
        }
    } while (searchsize && (facet = static_cast<facetT*>(qh_setdellast(qh_qh.searchset))));
    if (!ischeckmax)
    {
        if (!bestfacet)
        {
            fprintf(qh_qh.ferr, "qh_findbest: point p%d starting at f%d bestoutside? %d newfacets %d\n", qh_qh.TRACEpoint, startfacet->id, bestoutside,
                    newfacets);
            fprintf(qh_qh.ferr,
                    "\nqh_findbest: all neighbors of facet %d are flipped or upper Delaunay.\n"
                    "Please report this error to qhull_bug@geom.umn.edu with the input and all of the output.\n",
                    startfacet->id);
            qh_qh.FORCEoutput = True;
            qh_errexit(qh_ERRqhull, startfacet, nullptr);
        }
        if (ispartition && !qh_qh.findbest_notsharp && bestdist < -qh_qh.DISTround)
        {
            if (qh_findbestsharp(point, &bestfacet, &bestdist, numpart))
                qh_qh.findbestnew = True;
            else
                qh_qh.findbest_notsharp = True;
        }
        if (testhorizon)
        {
            facet = SETfirst_<facetT>(bestfacet->neighbors);
            if (qh_qh.IStracing >= 4)
                fprintf(qh_qh.ferr, "qh_findbest: horizon facet f%d\n", facet->id);
            (*numpart)++;
            qh_distplane(point, facet, dist);
            if (*dist > bestdist && (!facet->upperdelaunay || (!noupper && *dist >= qh_qh.MINoutside)))
            {
                bestdist = *dist;
                bestfacet = facet;
            }
        }
    }
    *dist = bestdist;
    if (isoutside && bestdist < qh_qh.MINoutside)
        *isoutside = False;
    qh_qh.IStracing = oldtrace;
    return bestfacet;
}

// 0x001fdd40. the best of the new facets and their horizon neighbors for a point, by checking them all.
facetT* qh_findbestnew(pointT* point, facetT* startfacet, realT* dist, boolT* isoutside, int* numpart)
{
    realT bestdist = -REALmax;
    realT bestdist2 = -REALmax;
    facetT* bestfacet = nullptr;
    facetT* bestfacet2 = nullptr;
    const int oldtrace = qh_qh.IStracing;
    if (!startfacet)
    {
        if (qh_qh.MERGING)
            fprintf(qh_qh.ferr,
                    "qhull precision error (qh_findbestnew): merging has formed and deleted an independent cycle of facets.  Can not continue.\n");
        else
            fprintf(qh_qh.ferr, "qhull internal error (qh_findbestnew): no new facets for point p%d\n", qh_qh.furthest_id);
        qh_errexit(qh_ERRqhull, nullptr, nullptr);
    }
    realT distoutside;
    if (qh_qh.BESToutside || !isoutside)
        distoutside = REALmax;
    else if (qh_qh.MERGING)
        distoutside = qh_DISToutside();
    else
        distoutside = qh_qh.MINoutside;
    if (qh_qh.TRACElevel && qh_qh.TRACEpoint >= 0 && qh_qh.TRACEpoint == qh_pointid(point))
    {
        qh_qh.IStracing = qh_qh.TRACElevel;
        fprintf(qh_qh.ferr, "qh_findbestnew: point p%d facet f%d. Stop if dist > %2.2g\n", qh_qh.TRACEpoint, startfacet->id, distoutside);
        fprintf(qh_qh.ferr, "  Last point added to hull was p%d.", qh_qh.furthest_id);
        fprintf(qh_qh.ferr, "  Last merge was #%d.\n", zval_(Ztotmerge));
    }
    if (isoutside)
        *isoutside = True;
    *numpart = 0;
    // the new facets from startfacet to the end, then from the start of the list back to startfacet
    facetT* facet = startfacet;
    for (int i = 0; i < 2; i++, facet = qh_qh.newfacet_list)
    {
        for (; facet && facet->next; facet = facet->next)
        {
            if (facet == startfacet && i)
                break;
            qh_distplane(point, facet, dist);
            (*numpart)++;
            if (facet->upperdelaunay)
            {
                if (*dist > bestdist2)
                {
                    bestdist2 = *dist;
                    bestfacet2 = facet;
                    if (*dist >= distoutside)
                    {
                        qh_qh.IStracing = oldtrace;
                        return facet;
                    }
                }
            }
            else if (*dist > bestdist)
            {
                bestdist = *dist;
                bestfacet = facet;
                if (*dist >= distoutside)
                {
                    qh_qh.IStracing = oldtrace;
                    return bestfacet;
                }
            }
        }
    }
    facetT* newfacet = bestfacet ? bestfacet : bestfacet2;
    for (facetT **neighborp = qh_setelems<facetT>(newfacet->neighbors), *neighbor; (neighbor = *neighborp++);)
    {
        if (!neighbor->newfacet)
        {
            qh_distplane(point, neighbor, dist);
            (*numpart)++;
            if (neighbor->upperdelaunay)
            {
                if (*dist > bestdist2)
                {
                    bestdist2 = *dist;
                    bestfacet2 = neighbor;
                }
            }
            else if (*dist > bestdist)
            {
                bestdist = *dist;
                bestfacet = neighbor;
            }
        }
    }
    if (!bestfacet || (isoutside && bestdist2 >= qh_qh.MINoutside && bestdist2 > bestdist))
    {
        *dist = bestdist2;
        bestfacet = bestfacet2;
    }
    else
    {
        *dist = bestdist;
    }
    if (isoutside && *dist < qh_qh.MINoutside)
        *isoutside = False;
    qh_qh.IStracing = oldtrace;
    return bestfacet;
}

// 0x001fe050. gaussian elimination with partial pivoting; flips sign for each row swap.
void qh_gausselim(realT** rows, int numrow, int numcol, boolT* sign, boolT* nearzero)
{
    realT pivot_abs = 0.f;
    *nearzero = False;
    for (int k = 0; k < numrow; k++)
    {
        pivot_abs = fabsf(rows[k][k]);
        int pivoti = k;
        for (int i = k + 1; i < numrow; i++)
        {
            const realT temp = fabsf(rows[i][k]);
            if (temp > pivot_abs)
            {
                pivot_abs = temp;
                pivoti = i;
            }
        }
        if (pivoti != k)
        {
            realT* rowp = rows[pivoti];
            rows[pivoti] = rows[k];
            rows[k] = rowp;
            *sign ^= 1;
        }
        if (pivot_abs <= qh_qh.NEARzero[k])
        {
            *nearzero = True;
            if (pivot_abs == 0.f)
            {
                if (qh_qh.IStracing >= 4)
                {
                    fprintf(qh_qh.ferr, "qh_gausselim: 0 pivot at column %d. (%2.2g < %2.2g)\n", k, pivot_abs, qh_qh.DISTround);
                    qh_printmatrix(qh_qh.ferr, "Matrix:", rows, numrow, numcol);
                }
                zinc_(Zgauss0);
                qh_precision("zero pivot for Gaussian elimination");
                continue;
            }
        }
        realT* pivotrow = rows[k] + k;
        // pc (engine 0x105f71e0): the row is multiplied by the inverse, not divided
        const DOUBLE inverse = 1. / *pivotrow++;
        for (int i = k + 1; i < numrow; i++)
        {
            realT* ai = rows[i] + k;
            realT* ak = pivotrow;
            const realT n = store_(inverse * *ai++);
            for (int j = numcol - (k + 1); j--; ai++)
                *ai = store_(*ai - mul_(n, *ak++));
        }
    }
    wmin_(Wmindenom, pivot_abs);
    if (qh_qh.IStracing >= 5)
        qh_printmatrix(qh_qh.ferr, "qh_gausselem: result", rows, numrow, numcol);
}

// 0x001fe380. the dot product of two unit vectors, unrounded.
DOUBLE qh_getangle(pointT* vect1, pointT* vect2)
{
    DOUBLE angle = 0.;
    for (int k = qh_qh.hull_dim; k--;)
        angle += mul_(*vect1++, *vect2++);
    if (qh_qh.RANDOMdist)
    {
        const DOUBLE randr = qh_rand();
        angle = (2.0 * randr / qh_RANDOMmax - 1.0) * qh_qh.RANDOMfactor + store_(angle);
    }
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_getangle: %2.2g\n", angle);
    return angle;
}

// 0x001fe410. the average of the vertices.
pointT* qh_getcenter(setT* vertices)
{
    const int count = qh_setsize(vertices);
    if (count < 2)
    {
        fprintf(qh_qh.ferr, "qhull internal error (qh_getcenter): not defined for %d points\n", count);
        qh_errexit(qh_ERRqhull, nullptr, nullptr);
    }
    pointT* center = static_cast<pointT*>(qh_memalloc(qh_qh.normal_size));
    // pc (engine 0x105f7490): the sum is multiplied by the inverse of the count, not divided
    const DOUBLE inverse = 1. / count;
    for (int k = 0; k < qh_qh.hull_dim; k++)
    {
        pointT* coord = center + k;
        *coord = 0.f;
        for (vertexT **vertexp = qh_setelems<vertexT>(vertices), *vertex; (vertex = *vertexp++);)
            *coord += vertex->point[k];
        *coord = store_(inverse * *coord);
    }
    return center;
}

// 0x001feef0. the center of the vertices projected onto the facet.
pointT* qh_getcentrum(facetT* facet)
{
    pointT* point = qh_getcenter(facet->vertices);
    zinc_(Zcentrumtests);
    realT dist;
    qh_distplane(point, facet, &dist);
    pointT* centrum = qh_projectpoint(point, facet, dist);
    qh_memfree(point, qh_qh.normal_size);
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_getcentrum: for f%d, %d vertices dist= %2.2g\n", facet->id, qh_setsize(facet->vertices), dist);
    return centrum;
}

// 0x001fe4c0. the furthest distance of facet's vertices that are not neighbor's from neighbor's hyperplane.
realT qh_getdistance(facetT* facet, facetT* neighbor, realT* mindist, realT* maxdist)
{
    for (vertexT **vertexp = qh_setelems<vertexT>(facet->vertices), *vertex; (vertex = *vertexp++);)
        vertex->seen = False;
    for (vertexT **vertexp = qh_setelems<vertexT>(neighbor->vertices), *vertex; (vertex = *vertexp++);)
        vertex->seen = True;
    realT mind = 0.f;
    realT maxd = 0.f;
    for (vertexT **vertexp = qh_setelems<vertexT>(facet->vertices), *vertex; (vertex = *vertexp++);)
    {
        if (!vertex->seen)
        {
            zinc_(Zbestdist);
            realT dist;
            qh_distplane(vertex->point, neighbor, &dist);
            if (dist < mind)
                mind = dist;
            else if (dist > maxd)
                maxd = dist;
        }
    }
    *mindist = mind;
    *maxdist = maxd;
    mind = -mind;
    return maxd > mind ? maxd : mind;
}

// 0x001fef80
void qh_normalize(coordT* normal, int dim, boolT toporient)
{
    qh_normalize2(normal, dim, toporient, nullptr, nullptr);
}

// 0x001fe5d0. normalizes the vector, pointing it away from the interior unless toporient; minnorm flags a short one.
void qh_normalize2(coordT* normal, int dim, boolT toporient, realT* minnorm, boolT* ismin)
{
    realT* norm1 = normal + 1;
    realT* norm2 = normal + 2;
    realT* norm3 = normal + 3;
    realT norm = 0.f;
    if (dim == 2)
    {
        norm = store_(sqrt(mul_(*normal, *normal) + mul_(*norm1, *norm1)));
    }
    else if (dim == 3)
    {
        norm = store_(sqrt(mul_(*norm2, *norm2) + mul_(*norm1, *norm1) + mul_(*normal, *normal)));
    }
    else if (dim >= 4)
    {
        DOUBLE sum = mul_(*norm3, *norm3) + mul_(*norm2, *norm2) + mul_(*norm1, *norm1) + mul_(*normal, *normal);
        realT* colp = normal + 4;
        for (int k = dim - 4; k--; colp++)
            sum += mul_(*colp, *colp);
        norm = store_(sqrt(sum));
    }
    if (minnorm)
        *ismin = norm < *minnorm;
    wmin_(Wmindenom, norm);
    if (norm > qh_qh.MINdenom)
    {
        if (!toporient)
            norm = -norm;
        // pc (engine 0x105f7700): multiplied by the inverse, not divided; the first coordinate by the unrounded one
        const DOUBLE inverse = 1. / norm;
        *normal = store_(inverse * *normal);
        realT* colp = norm1;
        for (int k = dim - 1; k--; colp++)
            *colp *= store_(inverse);
    }
    else if (norm == 0.f)
    {
        const realT temp = static_cast<realT>(sqrt(1.0 / dim));
        realT* colp = normal;
        for (int k = dim; k--;)
            *colp++ = temp;
    }
    else
    {
        if (!toporient)
            norm = -norm;
        realT* colp = normal;
        for (int k = dim; k--; colp++)
        {
            boolT zerodiv;
            const realT temp = qh_divzero(*colp, norm, qh_qh.MINdenom_1, &zerodiv);
            if (!zerodiv)
            {
                *colp = temp;
            }
            else
            {
                // too small to divide: the largest coordinate becomes +-1 and the rest 0
                realT* maxp = qh_maxabsval(normal, dim);
                const realT sign = mul_(*maxp, norm) >= 0. ? 1.f : -1.f;
                colp = normal;
                for (k = dim; k--; colp++)
                    *colp = 0.f;
                *maxp = sign;
                zinc_(Znearlysingular);
                if (qh_qh.IStracing)
                    fprintf(qh_qh.ferr, "qh_normalize: norm=%2.2g too small during p%d\n", norm, qh_qh.furthest_id);
                return;
            }
        }
    }
}

// 0x001fe8c0. the point moved by dist against the facet's normal.
pointT* qh_projectpoint(pointT* point, facetT* facet, realT dist)
{
    pointT* newpoint = static_cast<pointT*>(qh_memalloc_(qh_qh.normal_size));
    pointT* np = newpoint;
    coordT* normal = facet->normal;
    for (int k = qh_qh.hull_dim; k--;)
        *(np++) = store_(*point++ - mul_(dist, *normal++));
    return newpoint;
}

// 0x001fefa0. the facet's hyperplane from its vertices, by determinants up to 4-d and by gaussian elimination otherwise.
void qh_setfacetplane(facetT* facet)
{
    pointT* point0 = SETfirst_<vertexT>(facet->vertices)->point;
    boolT nearzero = False;
    int oldtrace = 0;
    zinc_(Zsetplane);
    if (!facet->normal)
        facet->normal = static_cast<coordT*>(qh_memalloc_(qh_qh.normal_size));
    if (facet == qh_qh.tracefacet)
    {
        oldtrace = qh_qh.IStracing;
        qh_qh.IStracing = 5;
        fprintf(qh_qh.ferr, "qh_setfacetplane: facet f%d created.\n", facet->id);
        fprintf(qh_qh.ferr, "  Last point added to hull was p%d.", qh_qh.furthest_id);
        if (zval_(Ztotmerge))
            fprintf(qh_qh.ferr, "  Last merge was #%d.", zval_(Ztotmerge));
        fprintf(qh_qh.ferr, "\n\nCurrent summary is:\n");
        qh_printsummary(qh_qh.ferr);
    }
    if (qh_qh.hull_dim <= 4)
    {
        int i = 0;
        if (qh_qh.RANDOMdist)
        {
            coordT* gmcoord = qh_qh.gm_matrix;
            for (vertexT **vertexp = qh_setelems<vertexT>(facet->vertices), *vertex; (vertex = *vertexp++);)
            {
                qh_qh.gm_row[i++] = gmcoord;
                coordT* coord = vertex->point;
                for (int k = qh_qh.hull_dim; k--;)
                    *(gmcoord++) = *coord++ * qh_randomfactor();
            }
        }
        else
        {
            for (vertexT **vertexp = qh_setelems<vertexT>(facet->vertices), *vertex; (vertex = *vertexp++);)
                qh_qh.gm_row[i++] = vertex->point;
        }
        qh_sethyperplane_det(qh_qh.hull_dim, qh_qh.gm_row, point0, facet->toporient, facet->normal, &facet->offset, &nearzero);
    }
    if (qh_qh.hull_dim > 4 || nearzero)
    {
        int i = 0;
        coordT* gmcoord = qh_qh.gm_matrix;
        for (vertexT **vertexp = qh_setelems<vertexT>(facet->vertices), *vertex; (vertex = *vertexp++);)
        {
            if (vertex->point != point0)
            {
                qh_qh.gm_row[i++] = gmcoord;
                coordT* coord = vertex->point;
                pointT* point = point0;
                for (int k = qh_qh.hull_dim; k--;)
                    *(gmcoord++) = *coord++ - *point++;
            }
        }
        qh_qh.gm_row[i] = gmcoord;
        if (qh_qh.RANDOMdist)
        {
            gmcoord = qh_qh.gm_matrix;
            for (i = qh_qh.hull_dim - 1; i--;)
            {
                for (int k = qh_qh.hull_dim; k--;)
                    *(gmcoord++) *= qh_randomfactor();
            }
        }
        qh_sethyperplane_gauss(qh_qh.hull_dim, qh_qh.gm_row, point0, facet->toporient, facet->normal, &facet->offset, &nearzero);
        if (nearzero)
        {
            if (qh_orientoutside(facet) && qh_qh.IStracing)
                fprintf(qh_qh.ferr, "qh_setfacetplane: flipped orientation after testing interior_point during p%d\n", qh_qh.furthest_id);
        }
    }
    facet->upperdelaunay = False;
    if (qh_qh.DELAUNAY)
    {
        if (qh_qh.UPPERdelaunay)
        {
            if (facet->normal[qh_qh.hull_dim - 1] >= mul_(qh_qh.ANGLEround, qh_ZEROdelaunay))
                facet->upperdelaunay = True;
        }
        else
        {
            if (facet->normal[qh_qh.hull_dim - 1] > -mul_(qh_qh.ANGLEround, qh_ZEROdelaunay))
                facet->upperdelaunay = True;
        }
    }
    if (qh_qh.PRINTstatistics || qh_qh.IStracing || qh_qh.TRACElevel || qh_qh.JOGGLEmax < REALmax)
    {
        qh_qh.old_randomdist = qh_qh.RANDOMdist;
        qh_qh.RANDOMdist = False;
        for (vertexT **vertexp = qh_setelems<vertexT>(facet->vertices), *vertex; (vertex = *vertexp++);)
        {
            if (vertex->point == point0)
                continue;
            boolT istrace = False;
            zinc_(Zdiststat);
            realT dist;
            qh_distplane(vertex->point, facet, &dist);
            dist = fabsf(dist);
            zinc_(Znewvertex);
            wadd_(Wnewvertex, dist);
            if (dist > wval_(Wnewvertexmax))
            {
                wval_(Wnewvertexmax) = dist;
                if (dist > qh_qh.max_outside)
                {
                    qh_qh.max_outside = dist;
                    if (dist > qh_qh.TRACEdist)
                        istrace = True;
                }
            }
            else if (-dist > qh_qh.TRACEdist)
            {
                istrace = True;
            }
            if (istrace)
            {
                fprintf(qh_qh.ferr, "qh_setfacetplane: ====== vertex p%d (v%d) increases max_outside to %2.2g for new facet f%d last p%d\n",
                        qh_pointid(vertex->point), vertex->id, dist, facet->id, qh_qh.furthest_id);
                qh_errprint("DISTANT", facet, nullptr, nullptr, nullptr);
            }
        }
        qh_qh.RANDOMdist = qh_qh.old_randomdist;
    }
    if (qh_qh.IStracing >= 3)
    {
        fprintf(qh_qh.ferr, "qh_setfacetplane: f%d offset %2.2g normal: ", facet->id, facet->offset);
        for (int k = 0; k < qh_qh.hull_dim; k++)
            fprintf(qh_qh.ferr, "%2.2g ", facet->normal[k]);
        fprintf(qh_qh.ferr, "\n");
    }
    if (facet == qh_qh.tracefacet)
        qh_qh.IStracing = oldtrace;
}

// 0x001fe930. the hyperplane through 2, 3 or 4 points by determinants; flags nearzero when a point is off it by more than
// the roundoff.
void qh_sethyperplane_det(int dim, coordT** rows, coordT* point0, boolT toporient, coordT* normal, realT* offset, boolT* nearzero)
{
    auto dX = [rows](int i, int j) { return sub_(rows[i][0], rows[j][0]); };
    auto dY = [rows](int i, int j) { return sub_(rows[i][1], rows[j][1]); };
    auto dZ = [rows](int i, int j) { return sub_(rows[i][2], rows[j][2]); };
    auto dW = [rows](int i, int j) { return sub_(rows[i][3], rows[j][3]); };
    if (dim == 2)
    {
        normal[0] = store_(dY(1, 0));
        normal[1] = store_(dX(0, 1));
        qh_normalize2(normal, dim, toporient, nullptr, nullptr);
        *offset = store_(-(mul_(point0[1], normal[1]) + mul_(point0[0], normal[0])));
        *nearzero = False;
    }
    else if (dim == 3)
    {
        normal[0] = store_(det2_(dY(2, 0), dZ(2, 0), dY(1, 0), dZ(1, 0)));
        normal[1] = store_(det2_(dX(1, 0), dZ(1, 0), dX(2, 0), dZ(2, 0)));
        normal[2] = store_(det2_(dX(2, 0), dY(2, 0), dX(1, 0), dY(1, 0)));
        qh_normalize2(normal, dim, toporient, nullptr, nullptr);
        *offset = store_(-(mul_(point0[2], normal[2]) + mul_(point0[1], normal[1]) + mul_(point0[0], normal[0])));
        const realT maxround = qh_qh.DISTround;
        for (int i = dim; i--;)
        {
            pointT* point = rows[i];
            if (point != point0)
            {
                const DOUBLE dist = mul_(point[2], normal[2]) + mul_(point[1], normal[1]) + mul_(point[0], normal[0]) + *offset;
                if (dist > maxround || dist < -maxround)
                {
                    *nearzero = True;
                    break;
                }
            }
        }
    }
    else if (dim == 4)
    {
        normal[0] = store_(-det3_(dY(2, 0), dZ(2, 0), store_(dW(2, 0)), dY(1, 0), dZ(1, 0), dW(1, 0), dY(3, 0), dZ(3, 0), dW(3, 0)));
        normal[1] = store_(det3_(dX(2, 0), dZ(2, 0), store_(dW(2, 0)), dX(1, 0), dZ(1, 0), dW(1, 0), dX(3, 0), dZ(3, 0), dW(3, 0)));
        normal[2] = store_(-det3_(dX(2, 0), dY(2, 0), store_(dW(2, 0)), dX(1, 0), dY(1, 0), dW(1, 0), dX(3, 0), dY(3, 0), dW(3, 0)));
        normal[3] = store_(det3_(dX(2, 0), dY(2, 0), store_(dZ(2, 0)), dX(1, 0), dY(1, 0), dZ(1, 0), dX(3, 0), dY(3, 0), dZ(3, 0)));
        qh_normalize2(normal, dim, toporient, nullptr, nullptr);
        *offset = store_(-(mul_(point0[3], normal[3]) + mul_(point0[2], normal[2]) + mul_(point0[1], normal[1]) + mul_(point0[0], normal[0])));
        const realT maxround = qh_qh.DISTround;
        for (int i = dim; i--;)
        {
            pointT* point = rows[i];
            if (point != point0)
            {
                const DOUBLE dist = mul_(point[3], normal[3]) + mul_(point[2], normal[2]) + mul_(point[1], normal[1]) +
                                    mul_(point[0], normal[0]) + *offset;
                if (dist > maxround || dist < -maxround)
                {
                    *nearzero = True;
                    break;
                }
            }
        }
    }
    if (*nearzero)
    {
        zinc_(Zminnorm);
        if (qh_qh.IStracing)
            fprintf(qh_qh.ferr, "qh_sethyperplane_det: degenerate norm during p%d.\n", qh_qh.furthest_id);
        zinc_(Znearlysingular);
    }
}

// 0x001fed90. the hyperplane through point0 and dim-1 difference rows by gaussian elimination.
void qh_sethyperplane_gauss(int dim, coordT** rows, pointT* point0, boolT toporient, coordT* normal, coordT* offset, boolT* nearzero)
{
    boolT sign = toporient;
    boolT nearzero2 = False;
    qh_gausselim(rows, dim - 1, dim, &sign, nearzero);
    for (int k = dim - 1; k--;)
    {
        if (rows[k][k] < 0)
            sign ^= 1;
    }
    if (*nearzero)
    {
        zinc_(Znearlysingular);
        if (qh_qh.IStracing)
            fprintf(qh_qh.ferr, "qh_sethyperplane_gauss: nearly singular or axis parallel hyperplane during p%d.\n", qh_qh.furthest_id);
        qh_backnormal(rows, dim - 1, dim, sign, normal, &nearzero2);
    }
    else
    {
        qh_backnormal(rows, dim - 1, dim, sign, normal, &nearzero2);
        if (nearzero2)
        {
            zinc_(Znearlysingular);
            if (qh_qh.IStracing)
                fprintf(qh_qh.ferr, "qh_sethyperplane_gauss: singular or axis parallel hyperplane at normalization during p%d.\n", qh_qh.furthest_id);
        }
    }
    if (nearzero2)
        *nearzero = True;
    qh_normalize2(normal, dim, True, nullptr, nullptr);
    pointT* pointcoord = point0;
    coordT* normalcoef = normal;
    *offset = store_(-mul_(*pointcoord++, *normalcoef++));
    for (int k = dim - 1; k--;)
        *offset = store_(*offset - mul_(*pointcoord++, *normalcoef++));
}
