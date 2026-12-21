// qhull's infrequent polyhedron routines (poly2.c)

#include <cmath>
#include <cstring>

#include "Qhull.h"

// 0x001d8a90
void qh_addhash(void* newelem, setT* hashtable, int hashsize, unsigned hash)
{
    int scan;
    void* elem;
    for (scan = (int)hash; (elem = (hashtable)->e[scan].p); scan = (++scan >= hashsize ? 0 : scan))
    {
        if (elem == newelem)
            break;
    }
    if (!elem)
        (hashtable)->e[scan].p = newelem;
}

// 0x001da310
void qh_check_bestdist()
{
    boolT waserror = False, isoutside, unassigned;
    facetT *facet, *bestfacet, *errfacet1 = nullptr, *errfacet2 = nullptr;
    facetT* facetlist;
    realT dist, maxoutside, maxdist = -REALmax;
    pointT* point;
    int numpart, facet_i, facet_n, notverified = 0;
    setT* facets;
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_check_bestdist: check points below nearest facet.  Facet_list f%d\n", qh_qh.facet_list->id);
    maxoutside = qh_maxouter();
    maxoutside += qh_qh.DISTround;
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_check_bestdist: check that all points are within %2.2g of best facet\n", maxoutside);
    facets = qh_pointfacet();
    if (!qh_QUICKhelp && qh_qh.PRINTprecision)
        fprintf(qh_qh.ferr, "\nqhull output completed.  Verifying that %d points are\nbelow %2.2g of the nearest %sfacet.\n", qh_setsize(facets),
                maxoutside, (qh_qh.ONLYgood ? "good " : ""));
    if ((facet = nullptr, facets))
        for (facet_i = 0, facet = static_cast<facetT*>((facets)->e[0].p), facet_n = qh_setsize(facets); facet_i < facet_n;
             facet = static_cast<facetT*>((facets)->e[++facet_i].p))
        {
            if (facet)
                unassigned = False;
            else
            {
                unassigned = True;
                facet = qh_qh.facet_list;
            }
            point = qh_point(facet_i);
            if (point == qh_qh.GOODpointp)
                continue;
            bestfacet = qh_findbest(point, facet, qh_ALL, False, !qh_NOupper, &dist, &isoutside, &numpart);
            maximize_(maxdist, dist);
            if (dist > maxoutside)
            {
                // a point outside only a facet that is not good is no error
                if (!(qh_qh.ONLYgood && !bestfacet->good && !((bestfacet = qh_findgooddist(point, bestfacet, &dist, &facetlist)) && dist > maxoutside)))
                {
                    waserror = True;
                    fprintf(qh_qh.ferr, "qhull precision error: point p%d is outside facet f%d, distance= %6.8g maxoutside= %6.8g\n", facet_i,
                            bestfacet->id, dist, maxoutside);
                    errfacet2 = errfacet1;
                    errfacet1 = bestfacet;
                }
            }
            else if (unassigned && dist < -qh_qh.MAXcoplanar)
                notverified++;
        }
    qh_settempfree(&facets);
    if (notverified && !qh_qh.DELAUNAY && !qh_QUICKhelp && qh_qh.PRINTprecision)
        fprintf(qh_qh.ferr,
                "\n%d points were well inside the hull.  If the hull contains\na lens-shaped component, these points were not verified.  "
                "Use\noptions 'Qci Tv' to verify all points.\n",
                notverified);
    if (maxdist > qh_qh.outside_err)
    {
        fprintf(
            qh_qh.ferr,
            "qhull precision error (qh_check_bestdist): a coplanar point is %6.2g from convex hull.  The maximum value (qh.outside_err) is %6.2g\n",
            maxdist, qh_qh.outside_err);
        qh_errexit2(qh_ERRprec, errfacet1, errfacet2);
    }
    else if (waserror && qh_qh.outside_err > REALmax / 2)
        qh_errexit2(qh_ERRprec, errfacet1, errfacet2);
    else if (waserror)
        ;
    if (qh_qh.IStracing)
        fprintf(qh_qh.ferr, "qh_check_bestdist: max distance outside %2.2g\n", maxdist);
}

// 0x001da660
void qh_check_maxout()
{
    facetT *facet, *bestfacet, *neighbor, **neighborp, *facetlist;
    realT dist, maxoutside, minvertex;
    pointT* point;
    int numpart, facet_i, facet_n, notgood = 0;
    setT *facets, *vertices;
    vertexT* vertex;
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_check_maxout: check and update maxoutside for each facet.\n");
    maxoutside = minvertex = 0;
    if (qh_qh.VERTEXneighbors && (qh_qh.PRINTsummary || qh_qh.KEEPinside || qh_qh.KEEPcoplanar || qh_qh.TRACElevel || qh_qh.PRINTstatistics ||
                                  qh_qh.PRINTout[0] == qh_PRINTsummary || qh_qh.PRINTout[0] == qh_PRINTnone))
    {
        if (qh_qh.IStracing >= 1)
            fprintf(qh_qh.ferr, "qh_check_maxout: determine actual maxoutside and minvertex\n");
        vertices = qh_pointvertex();
        for (vertex = qh_qh.vertex_list; vertex && vertex->next; vertex = vertex->next)
        {
            for (neighborp = qh_setelems<facetT>(vertex->neighbors); (neighbor = *neighborp++);)
            {
                zinc_(Zdistvertex);
                qh_distplane(vertex->point, neighbor, &dist);
                minimize_(minvertex, dist);
                if (-dist > qh_qh.TRACEdist || dist > qh_qh.TRACEdist || neighbor == qh_qh.tracefacet || vertex == qh_qh.tracevertex)
                    fprintf(qh_qh.ferr, "qh_check_maxout: p%d (v%d) is %.2g from f%d\n", qh_pointid(vertex->point), vertex->id, dist, neighbor->id);
            }
        }
        if (qh_qh.MERGING)
        {
            wmin_(Wminvertex, qh_qh.min_vertex);
        }
        qh_qh.min_vertex = minvertex;
        qh_settempfree(&vertices);
    }
    facets = qh_pointfacet();
    if ((facet = nullptr, facets))
        for (facet_i = 0, facet = static_cast<facetT*>((facets)->e[0].p), facet_n = qh_setsize(facets); facet_i < facet_n;
             facet = static_cast<facetT*>((facets)->e[++facet_i].p))
        {
            if (facet)
            {
                point = qh_point(facet_i);
                if (point == qh_qh.GOODpointp)
                    continue;
                zinc_(Ztotcheck);
                bestfacet = qh_findbest(point, facet, qh_ALL, False, !qh_NOupper, &dist, nullptr, &numpart);
                zadd_(Zcheckpart, numpart);
                if (bestfacet && dist > maxoutside)
                {
                    if (qh_qh.ONLYgood && !bestfacet->good &&
                        !((bestfacet = qh_findgooddist(point, bestfacet, &dist, &facetlist)) && dist > maxoutside))
                        notgood++;
                    else
                        maxoutside = dist;
                }
                if (dist > qh_qh.TRACEdist || (bestfacet && bestfacet == qh_qh.tracefacet))
                    fprintf(qh_qh.ferr, "qh_check_maxout: p%d is %.2g above f%d\n", qh_pointid(point), dist, bestfacet->id);
            }
        }
    qh_settempfree(&facets);
    wval_(Wmaxout) = maxoutside - qh_qh.max_outside;
    wmax_(Wmaxoutside, qh_qh.max_outside);
    qh_qh.max_outside = maxoutside;
    qh_nearcoplanar();
    qh_qh.maxoutdone = True;
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_check_maxout: maxoutside %2.2g, min_vertex %2.2g, outside of not good %d\n", maxoutside, qh_qh.min_vertex, notgood);
}

// 0x001dcb80
void qh_check_output()
{
    int i;
    if (qh_qh.STOPcone)
        return;
    if (qh_qh.VERIFYoutput | qh_qh.IStracing | qh_qh.CHECKfrequently)
    {
        qh_checkpolygon(qh_qh.facet_list);
        qh_checkflipped_all(qh_qh.facet_list);
        qh_checkconvex(qh_qh.facet_list, qh_ALGORITHMfault);
    }
    else if (!qh_qh.MERGING && qh_newstats(qhstat.precision, &i))
    {
        qh_checkflipped_all(qh_qh.facet_list);
        qh_checkconvex(qh_qh.facet_list, qh_ALGORITHMfault);
    }
}

// 0x001d8ae0
void qh_check_point(pointT* point, facetT* facet, realT* maxoutside, realT* maxdist, facetT** errfacet1, facetT** errfacet2)
{
    realT dist;
    qh_distplane(point, facet, &dist);
    if (dist > *maxoutside)
    {
        *errfacet2 = *errfacet1;
        *errfacet1 = facet;
        fprintf(qh_qh.ferr, "qhull precision error: point p%d is outside facet f%d, distance= %6.8g maxoutside= %6.8g\n", qh_pointid(point),
                facet->id, dist, *maxoutside);
    }
    maximize_(*maxdist, dist);
}

// 0x001daa50
void qh_check_points()
{
    facetT *facet, *errfacet1 = nullptr, *errfacet2 = nullptr;
    realT total, maxoutside, maxdist = -REALmax;
    pointT *point, **pointp, *pointtemp;
    boolT testouter;
    maxoutside = qh_maxouter();
    maxoutside += qh_qh.DISTround;
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_check_points: check all points below %2.2g of all facet planes\n", maxoutside);
    if (qh_qh.num_good)
        total = (float)qh_qh.num_good * qh_qh.num_points;
    else
        total = (float)qh_qh.num_facets * qh_qh.num_points;
    if (total >= qh_VERIFYdirect && !qh_qh.maxoutdone)
    {
        if (!qh_QUICKhelp && qh_qh.SKIPcheckmax && qh_qh.MERGING)
            fprintf(qh_qh.ferr,
                    "\nqhull input warning: merging without checking outer planes ('Q5').\nVerify may report that a point is outside of a facet.\n");
        qh_check_bestdist();
    }
    else
    {
        if (qh_MAXoutside && qh_qh.maxoutdone)
            testouter = True;
        else
            testouter = False;
        if (qh_qh.MERGEexact || qh_qh.SKIPcheckmax || qh_qh.NOnearinside)
            fprintf(qh_qh.ferr, "\nqhull input warning: exact merge ('Qx'), no outer plane check ('Q5'), or\nno processing of near-inside points "
                                "('Q8').  Verify may report that a point\nis outside of a facet.\n");
        if (qh_qh.PRINTprecision)
        {
            if (testouter)
                fprintf(qh_qh.ferr,
                        "\nOutput completed.  Verifying that all points are below outer planes of\nall %sfacets.  Will make %2.0f distance "
                        "computations.\n",
                        (qh_qh.ONLYgood ? "good " : ""), total);
            else
                fprintf(qh_qh.ferr,
                        "\nOutput completed.  Verifying that all points are below %2.2g of\nall %sfacets.  Will make %2.0f distance computations.\n",
                        maxoutside, (qh_qh.ONLYgood ? "good " : ""), total);
        }
        for (facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
        {
            if (!facet->good && qh_qh.ONLYgood)
                continue;
            if (facet->flipped)
                continue;
            if (testouter)
            {
                maxoutside = facet->maxoutside + 2 * qh_qh.DISTround;
            }
            for (point = qh_qh.first_point, pointtemp = qh_qh.first_point + qh_qh.num_points * qh_qh.hull_dim; point < pointtemp;
                 point += qh_qh.hull_dim)
            {
                if (point != qh_qh.GOODpointp)
                    qh_check_point(point, facet, &maxoutside, &maxdist, &errfacet1, &errfacet2);
            }
            for (pointp = qh_setelems<pointT>(qh_qh.other_points); (point = *pointp++);)
            {
                if (point != qh_qh.GOODpointp)
                    qh_check_point(point, facet, &maxoutside, &maxdist, &errfacet1, &errfacet2);
            }
        }
        if (maxdist > qh_qh.outside_err)
        {
            fprintf(
                qh_qh.ferr,
                "qhull precision error (qh_check_points): a coplanar point is %6.2g from convex hull.  The maximum value (qh.outside_err) is %6.2g\n",
                maxdist, qh_qh.outside_err);
            qh_errexit2(qh_ERRprec, errfacet1, errfacet2);
        }
        else if (errfacet1 && qh_qh.outside_err > REALmax / 2)
            qh_errexit2(qh_ERRprec, errfacet1, errfacet2);
        else if (errfacet1)
            ;
        if (qh_qh.IStracing)
            fprintf(qh_qh.ferr, "qh_check_points: max distance outside %2.2g\n", maxdist);
    }
}

// 0x001d8b70
void qh_checkconvex(facetT* facetlist, int fault)
{
    facetT *facet, *neighbor, **neighborp, *errfacet1 = nullptr, *errfacet2 = nullptr;
    vertexT* vertex;
    realT dist;
    pointT* centrum;
    boolT waserror = False, tempcentrum = False, allsimplicial;
    int neighbor_i;
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_checkconvex: check all ridges are convex\n");
    if (!qh_qh.RERUN)
    {
        zval_(Zconcaveridges) = 0;
        zval_(Zcoplanarridges) = 0;
    }
    for (facet = facetlist; facet && facet->next; facet = facet->next)
    {
        if (facet->flipped)
        {
            qh_precision("flipped facet");
            fprintf(qh_qh.ferr, "qhull precision error: f%d is flipped (interior point is outside)\n", facet->id);
            errfacet1 = facet;
            waserror = True;
            continue;
        }
        if (qh_qh.MERGING && (!qh_qh.ZEROcentrum || !facet->simplicial))
            allsimplicial = False;
        else
        {
            allsimplicial = True;
            neighbor_i = 0;
            for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
            {
                vertex = SETelem_<vertexT>(facet->vertices, neighbor_i++);
                if (!neighbor->simplicial)
                {
                    allsimplicial = False;
                    continue;
                }
                qh_distplane(vertex->point, neighbor, &dist);
                if (dist > -qh_qh.DISTround)
                {
                    if (fault == qh_DATAfault)
                    {
                        qh_precision("coplanar or concave ridge");
                        fprintf(qh_qh.ferr, "qhull precision error: initial simplex is not convex. Distance=%.2g\n", dist);
                        qh_errexit(qh_ERRsingular, nullptr, nullptr);
                    }
                    if (dist > qh_qh.DISTround)
                    {
                        zinc_(Zconcaveridges);
                        qh_precision("concave ridge");
                        fprintf(qh_qh.ferr, "qhull precision error: f%d is concave to f%d, since p%d (v%d) is %6.4g above\n", facet->id, neighbor->id,
                                qh_pointid(vertex->point), vertex->id, dist);
                        errfacet1 = facet;
                        errfacet2 = neighbor;
                        waserror = True;
                    }
                    else if (qh_qh.ZEROcentrum)
                    {
                        if (dist > 0)
                        {
                            zinc_(Zcoplanarridges);
                            qh_precision("coplanar ridge");
                            fprintf(qh_qh.ferr, "qhull precision error: f%d is clearly not convex to f%d, since p%d (v%d) is %6.4g above\n",
                                    facet->id, neighbor->id, qh_pointid(vertex->point), vertex->id, dist);
                            errfacet1 = facet;
                            errfacet2 = neighbor;
                            waserror = True;
                        }
                    }
                    else
                    {
                        zinc_(Zcoplanarridges);
                        qh_precision("coplanar ridge");
                        if (qh_qh.IStracing)
                            fprintf(qh_qh.ferr, "qhull precision error: f%d may be coplanar to f%d, since p%d (v%d) is within %6.4g during p%d\n",
                                    facet->id, neighbor->id, qh_pointid(vertex->point), vertex->id, dist, qh_qh.furthest_id);
                    }
                }
            }
        }
        if (!allsimplicial)
        {
            if (qh_qh.CENTERtype == qh_AScentrum)
            {
                if (!facet->center)
                    facet->center = qh_getcentrum(facet);
                centrum = facet->center;
            }
            else
            {
                centrum = qh_getcentrum(facet);
                tempcentrum = True;
            }
            for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
            {
                if (qh_qh.ZEROcentrum && facet->simplicial && neighbor->simplicial)
                    continue;
                zinc_(Zdistconvex);
                qh_distplane(centrum, neighbor, &dist);
                if (dist > qh_qh.DISTround)
                {
                    zinc_(Zconcaveridges);
                    qh_precision("concave ridge");
                    fprintf(qh_qh.ferr, "qhull precision error: f%d is concave to f%d.  Centrum of f%d is %6.4g above f%d\n", facet->id, neighbor->id,
                            facet->id, dist, neighbor->id);
                    errfacet1 = facet;
                    errfacet2 = neighbor;
                    waserror = True;
                }
                else if (dist >= 0.0)
                {
                    zinc_(Zcoplanarridges);
                    qh_precision("coplanar ridge");
                    fprintf(qh_qh.ferr, "qhull precision error: f%d is coplanar or concave to f%d.  Centrum of f%d is %6.4g above f%d\n", facet->id,
                            neighbor->id, facet->id, dist, neighbor->id);
                    errfacet1 = facet;
                    errfacet2 = neighbor;
                    waserror = True;
                }
            }
            if (tempcentrum)
                qh_memfree(centrum, qh_qh.normal_size);
        }
    }
    if (waserror && !qh_qh.FORCEoutput)
        qh_errexit2(qh_ERRprec, errfacet1, errfacet2);
}

// 0x001dad80
void qh_checkfacet(facetT* facet, boolT newmerge, boolT* waserrorp)
{
    facetT *neighbor, **neighborp, *errother = nullptr;
    ridgeT *ridge, **ridgep, *errridge = nullptr, *ridge2;
    vertexT *vertex, **vertexp;
    unsigned previousid = INT_MAX;
    int numneighbors, numvertices, numridges = 0, numRvertices = 0;
    boolT waserror = False;
    int skipA, skipB, ridge_i, ridge_n, i;
    setT* intersection;
    if (facet->visible)
    {
        fprintf(qh_qh.ferr, "qhull internal error (qh_checkfacet): facet f%d is on the visible_list\n", facet->id);
        qh_errexit(qh_ERRqhull, facet, nullptr);
    }
    if (!facet->normal)
    {
        fprintf(qh_qh.ferr, "qhull internal error (qh_checkfacet): facet f%d does not have  a normal\n", facet->id);
        waserror = True;
    }
    qh_setcheck(facet->vertices, "vertices for f", facet->id);
    qh_setcheck(facet->ridges, "ridges for f", facet->id);
    qh_setcheck(facet->outsideset, "outsideset for f", facet->id);
    qh_setcheck(facet->coplanarset, "coplanarset for f", facet->id);
    qh_setcheck(facet->neighbors, "neighbors for f", facet->id);
    for (vertexp = qh_setelems<vertexT>(facet->vertices); (vertex = *vertexp++);)
    {
        if (vertex->deleted)
        {
            fprintf(qh_qh.ferr, "qhull internal error (qh_checkfacet): deleted vertex v%d in f%d\n", vertex->id, facet->id);
            qh_errprint("ERRONEOUS", nullptr, nullptr, nullptr, vertex);
            waserror = True;
        }
        if (vertex->id >= previousid)
        {
            fprintf(qh_qh.ferr, "qhull internal error (qh_checkfacet): vertices of f%d are not in descending id order at v%d\n", facet->id,
                    vertex->id);
            waserror = True;
            break;
        }
        previousid = vertex->id;
    }
    numneighbors = qh_setsize(facet->neighbors);
    numvertices = qh_setsize(facet->vertices);
    numridges = qh_setsize(facet->ridges);
    if (facet->simplicial)
    {
        if (numvertices + numneighbors != 2 * qh_qh.hull_dim && !facet->degenerate && !facet->redundant)
        {
            fprintf(qh_qh.ferr, "qhull internal error (qh_checkfacet): for simplicial facet f%d, #vertices %d + #neighbors %d != 2*qh hull_dim\n",
                    facet->id, numvertices, numneighbors);
            qh_setprint(qh_qh.ferr, "", facet->neighbors);
            waserror = True;
        }
    }
    else
    {
        if (!newmerge && (numvertices < qh_qh.hull_dim || numneighbors < qh_qh.hull_dim) && !facet->degenerate && !facet->redundant)
        {
            fprintf(qh_qh.ferr, "qhull internal error (qh_checkfacet): for facet f%d, #vertices %d or #neighbors %d < qh hull_dim\n", facet->id,
                    numvertices, numneighbors);
            waserror = True;
        }
        if (numridges < numneighbors || (qh_qh.hull_dim == 3 && numvertices != numridges && !qh_qh.NEWfacets) ||
            (qh_qh.hull_dim == 2 && numridges + numvertices + numneighbors != 6))
        {
            if (!facet->degenerate && !facet->redundant)
            {
                fprintf(
                    qh_qh.ferr,
                    "qhull internal error (qh_checkfacet): for facet f%d, #ridges %d < #neighbors %d or (3-d) != #vertices %d or (2-d) not all 2\n",
                    facet->id, numridges, numneighbors, numvertices);
                waserror = True;
            }
        }
    }
    for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
    {
        if (neighbor == qh_MERGEridge || neighbor == qh_DUPLICATEridge)
        {
            fprintf(qh_qh.ferr, "qhull internal error (qh_checkfacet): facet f%d still has a MERGE or DUP neighbor\n", facet->id);
            qh_errexit(qh_ERRqhull, facet, nullptr);
        }
        neighbor->seen = True;
    }
    for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
    {
        if (!qh_setin(neighbor->neighbors, facet))
        {
            fprintf(qh_qh.ferr, "qhull internal error (qh_checkfacet): facet f%d has neighbor f%d, but f%d does not have neighbor f%d\n", facet->id,
                    neighbor->id, neighbor->id, facet->id);
            errother = neighbor;
            waserror = True;
        }
        if (!neighbor->seen)
        {
            fprintf(qh_qh.ferr, "qhull internal error (qh_checkfacet): facet f%d has a duplicate neighbor f%d\n", facet->id, neighbor->id);
            errother = neighbor;
            waserror = True;
        }
        neighbor->seen = False;
    }
    for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
    {
        qh_setcheck(ridge->vertices, "vertices for r", ridge->id);
        ridge->seen = False;
    }
    for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
    {
        if (ridge->seen)
        {
            fprintf(qh_qh.ferr, "qhull internal error (qh_checkfacet): facet f%d has a duplicate ridge r%d\n", facet->id, ridge->id);
            errridge = ridge;
            waserror = True;
        }
        ridge->seen = True;
        numRvertices = qh_setsize(ridge->vertices);
        if (numRvertices != qh_qh.hull_dim - 1)
        {
            fprintf(qh_qh.ferr, "qhull internal error (qh_checkfacet): ridge between f%d and f%d has %d vertices\n", ridge->top->id,
                    ridge->bottom->id, numRvertices);
            errridge = ridge;
            waserror = True;
        }
        neighbor = otherfacet_(ridge, facet);
        neighbor->seen = True;
        if (!qh_setin(facet->neighbors, neighbor))
        {
            fprintf(qh_qh.ferr, "qhull internal error (qh_checkfacet): for facet f%d, neighbor f%d of ridge r%d not in facet\n", facet->id,
                    neighbor->id, ridge->id);
            errridge = ridge;
            waserror = True;
        }
    }
    if (!facet->simplicial)
    {
        for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
        {
            if (!neighbor->seen)
            {
                fprintf(qh_qh.ferr, "qhull internal error (qh_checkfacet): facet f%d does not have a ridge for neighbor f%d\n", facet->id,
                        neighbor->id);
                errother = neighbor;
                waserror = True;
            }
            intersection = qh_vertexintersect_new(facet->vertices, neighbor->vertices);
            qh_settemppush(intersection);
            for (vertexp = qh_setelems<vertexT>(facet->vertices); (vertex = *vertexp++);)
            {
                vertex->seen = False;
                vertex->seen2 = False;
            }
            for (vertexp = qh_setelems<vertexT>(intersection); (vertex = *vertexp++);)
                vertex->seen = True;
            for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
            {
                if (neighbor != otherfacet_(ridge, facet))
                    continue;
                for (vertexp = qh_setelems<vertexT>(ridge->vertices); (vertex = *vertexp++);)
                {
                    if (!vertex->seen)
                    {
                        fprintf(qh_qh.ferr, "qhull internal error (qh_checkfacet): vertex v%d in r%d not in f%d intersect f%d\n", vertex->id,
                                ridge->id, facet->id, neighbor->id);
                        qh_errexit(qh_ERRqhull, facet, ridge);
                    }
                    vertex->seen2 = True;
                }
            }
            if (!newmerge)
            {
                for (vertexp = qh_setelems<vertexT>(intersection); (vertex = *vertexp++);)
                {
                    if (!vertex->seen2)
                    {
                        if (qh_qh.IStracing >= 3 || !qh_qh.MERGING)
                        {
                            fprintf(qh_qh.ferr,
                                    "qhull precision error (qh_checkfacet): vertex v%d in f%d intersect f%d but\n not in a ridge.  This is ok under "
                                    "merging.  Last point was p%d\n",
                                    vertex->id, facet->id, neighbor->id, qh_qh.furthest_id);
                            if (!qh_qh.FORCEoutput && !qh_qh.MERGING)
                            {
                                qh_errprint("ERRONEOUS", facet, neighbor, nullptr, vertex);
                                if (!qh_qh.MERGING)
                                    qh_errexit(qh_ERRqhull, nullptr, nullptr);
                            }
                        }
                    }
                }
            }
            qh_settempfree(&intersection);
        }
    }
    else
    {
        for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
        {
            if (neighbor->simplicial)
            {
                skipA = static_cast<int>(reinterpret_cast<void**>(neighborp) - &(facet->neighbors)->e[1].p);
                skipB = qh_setindex(neighbor->neighbors, facet);
                if (!qh_setequal_skip(facet->vertices, skipA, neighbor->vertices, skipB))
                {
                    fprintf(qh_qh.ferr, "qhull internal error (qh_checkfacet): facet f%d skip %d and neighbor f%d skip %d do not match \n", facet->id,
                            skipA, neighbor->id, skipB);
                    errother = neighbor;
                    waserror = True;
                }
            }
        }
    }
    if (qh_qh.hull_dim < 5 && (qh_qh.IStracing > 2 || qh_qh.CHECKfrequently))
    {
        if ((ridge = nullptr, facet->ridges))
            for (ridge_i = 0, ridge = static_cast<ridgeT*>((facet->ridges)->e[0].p), ridge_n = qh_setsize(facet->ridges); ridge_i < ridge_n;
                 ridge = static_cast<ridgeT*>((facet->ridges)->e[++ridge_i].p))
            {
                for (i = ridge_i + 1; i < ridge_n; i++)
                {
                    ridge2 = SETelem_<ridgeT>(facet->ridges, i);
                    if (qh_setequal(ridge->vertices, ridge2->vertices))
                    {
                        fprintf(qh_qh.ferr, "qh_checkfacet: ridges r%d and r%d have the same vertices\n", ridge->id, ridge2->id);
                        errridge = ridge;
                        waserror = True;
                    }
                }
            }
    }
    if (waserror)
    {
        qh_errprint("ERRONEOUS", facet, errother, errridge, nullptr);
        *waserrorp = True;
    }
}

// 0x001d8fe0
void qh_checkflipped_all(facetT* facetlist)
{
    facetT* facet;
    boolT waserror = False;
    realT dist;
    if (facetlist == qh_qh.facet_list)
        zval_(Zflippedfacets) = 0;
    for (facet = facetlist; facet && facet->next; facet = facet->next)
    {
        if (facet->normal && !qh_checkflipped(facet, &dist, !qh_ALL))
        {
            fprintf(qh_qh.ferr, "qhull precision error: facet f%d is flipped, distance= %6.12g\n", facet->id, dist);
            if (!qh_qh.FORCEoutput)
            {
                qh_errprint("ERRONEOUS", facet, nullptr, nullptr, nullptr);
                waserror = True;
            }
        }
    }
    if (waserror)
    {
        fprintf(qh_qh.ferr, "\nA flipped facet occurs when its distance to the interior point is\ngreater than %2.2g, the maximum roundoff error.\n",
                -qh_qh.DISTround);
        qh_errexit(qh_ERRprec, nullptr, nullptr);
    }
}

// 0x001db640
void qh_checkpolygon(facetT* facetlist)
{
    facetT* facet;
    vertexT *vertex, **vertexp, *vertexlist;
    int numfacets = 0, numvertices = 0, numridges = 0;
    int totvneighbors = 0, totvertices = 0;
    boolT waserror = False, nextseen = False, visibleseen = False;
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_checkpolygon: check all facets from f%d\n", facetlist->id);
    if (facetlist != qh_qh.facet_list || qh_qh.ONLYgood)
        nextseen = True;
    for (facet = facetlist; facet && facet->next; facet = facet->next)
    {
        if (facet == qh_qh.visible_list)
            visibleseen = True;
        if (!facet->visible)
        {
            if (!nextseen)
            {
                if (facet == qh_qh.facet_next)
                    nextseen = True;
                else if (qh_setsize(facet->outsideset) && !(qh_qh.NARROWhull && qh_qh.CHECKfrequently))
                {
                    fprintf(qh_qh.ferr, "qhull internal error (qh_checkpolygon): f%d has outside set before qh facet_next\n", facet->id);
                    qh_errexit(qh_ERRqhull, facet, nullptr);
                }
            }
            numfacets++;
            qh_checkfacet(facet, False, &waserror);
        }
    }
    if (qh_qh.visible_list && !visibleseen && facetlist == qh_qh.facet_list)
    {
        fprintf(qh_qh.ferr, "qhull internal error (qh_checkpolygon): visible list f%d no longer on facet list\n", qh_qh.visible_list->id);
        qh_printlists();
        qh_errexit(qh_ERRqhull, qh_qh.visible_list, nullptr);
    }
    if (facetlist == qh_qh.facet_list)
        vertexlist = qh_qh.vertex_list;
    else if (facetlist == qh_qh.newfacet_list)
        vertexlist = qh_qh.newvertex_list;
    else
        vertexlist = nullptr;
    for (vertex = vertexlist; vertex && vertex->next; vertex = vertex->next)
    {
        vertex->seen = False;
        vertex->visitid = 0;
    }
    for (facet = facetlist; facet && facet->next; facet = facet->next)
    {
        if (facet->visible)
            continue;
        if (facet->simplicial)
            numridges += qh_qh.hull_dim;
        else
            numridges += qh_setsize(facet->ridges);
        for (vertexp = qh_setelems<vertexT>(facet->vertices); (vertex = *vertexp++);)
        {
            vertex->visitid++;
            if (!vertex->seen)
            {
                vertex->seen = True;
                numvertices++;
                if (qh_pointid(vertex->point) == -1)
                {
                    fprintf(qh_qh.ferr, "qhull internal error (qh_checkpolygon): unknown point %p for vertex v%d first_point %p\n", vertex->point,
                            vertex->id, qh_qh.first_point);
                    waserror = True;
                }
            }
        }
    }
    qh_qh.vertex_visit += numfacets;
    if (facetlist == qh_qh.facet_list)
    {
        if (numfacets != qh_qh.num_facets - qh_qh.num_visible)
        {
            fprintf(qh_qh.ferr, "qhull internal error (qh_checkpolygon): actual number of facets is %d, cumulative facet count is %d\n", numfacets,
                    qh_qh.num_facets - qh_qh.num_visible);
            waserror = True;
        }
        qh_qh.vertex_visit++;
        if (qh_qh.VERTEXneighbors)
        {
            for (vertex = qh_qh.vertex_list; vertex && vertex->next; vertex = vertex->next)
            {
                qh_setcheck(vertex->neighbors, "neighbors for v", vertex->id);
                if (vertex->deleted)
                    continue;
                totvneighbors += qh_setsize(vertex->neighbors);
            }
            for (facet = facetlist; facet && facet->next; facet = facet->next)
                totvertices += qh_setsize(facet->vertices);
            if (totvneighbors != totvertices)
            {
                fprintf(qh_qh.ferr, "qhull internal error (qh_checkpolygon): vertex neighbors inconsistent.  Totvneighbors %d, totvertices %d\n",
                        totvneighbors, totvertices);
                waserror = True;
            }
        }
        if (numvertices != qh_qh.num_vertices - qh_setsize(qh_qh.del_vertices))
        {
            fprintf(qh_qh.ferr, "qhull internal error (qh_checkpolygon): actual number of vertices is %d, cumulative vertex count is %d\n",
                    numvertices, qh_qh.num_vertices - qh_setsize(qh_qh.del_vertices));
            waserror = True;
        }
        if (qh_qh.hull_dim == 2 && numvertices != numfacets)
        {
            fprintf(qh_qh.ferr, "qhull internal error (qh_checkpolygon): #vertices %d != #facets %d\n", numvertices, numfacets);
            waserror = True;
        }
        if (qh_qh.hull_dim == 3 && numvertices + numfacets - numridges / 2 != 2)
        {
            fprintf(qh_qh.ferr, "qhull internal error (qh_checkpolygon): #vertices %d + #facets %d - #edges %d != 2\n", numvertices, numfacets,
                    numridges / 2);
            waserror = True;
        }
    }
    if (waserror)
        qh_errexit(qh_ERRqhull, nullptr, nullptr);
}

// 0x001d90b0
void qh_checkvertex(vertexT* vertex)
{
    boolT waserror = False;
    facetT *neighbor, **neighborp, *errfacet = nullptr;
    if (qh_pointid(vertex->point) == -1)
    {
        fprintf(qh_qh.ferr, "qhull internal error (qh_checkvertex): unknown point id %p\n", vertex->point);
        waserror = True;
    }
    if (vertex->id >= qh_qh.vertex_id)
    {
        fprintf(qh_qh.ferr, "qhull internal error (qh_checkvertex): unknown vertex id %d\n", vertex->id);
        waserror = True;
    }
    if (!waserror && !vertex->deleted)
    {
        if (qh_setsize(vertex->neighbors))
        {
            for (neighborp = qh_setelems<facetT>(vertex->neighbors); (neighbor = *neighborp++);)
            {
                if (!qh_setin(neighbor->vertices, vertex))
                {
                    fprintf(qh_qh.ferr, "qhull internal error (qh_checkvertex): neighbor f%d does not contain v%d\n", neighbor->id, vertex->id);
                    errfacet = neighbor;
                    waserror = True;
                }
            }
        }
    }
    if (waserror)
    {
        qh_errprint("ERRONEOUS", nullptr, nullptr, nullptr, vertex);
        qh_errexit(qh_ERRqhull, errfacet, nullptr);
    }
}

// 0x001d91c0
void qh_clearcenters(qh_CENTER type)
{
    facetT* facet;
    if (qh_qh.CENTERtype != type)
    {
        for (facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
        {
            if (qh_qh.CENTERtype == qh_ASvoronoi)
            {
                if (facet->center)
                {
                    qh_memfree(facet->center, qh_qh.center_size);
                    facet->center = nullptr;
                }
            }
            else
            {
                if (facet->center)
                {
                    qh_memfree(facet->center, qh_qh.normal_size);
                    facet->center = nullptr;
                }
            }
        }
        qh_qh.CENTERtype = type;
    }
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_clearcenters: switched to center type %d\n", type);
}

// 0x001dba90
void qh_createsimplex(setT* vertices)
{
    facetT *facet = nullptr, *newfacet;
    boolT toporient = True;
    int vertex_i, vertex_n, nth;
    setT* newfacets = qh_settemp(qh_qh.hull_dim + 1);
    vertexT* vertex;
    qh_qh.facet_list = qh_qh.newfacet_list = qh_qh.facet_tail = qh_newfacet();
    qh_qh.num_facets = qh_qh.num_vertices = 0;
    qh_qh.vertex_list = qh_qh.newvertex_list = qh_qh.vertex_tail = qh_newvertex(nullptr);
    if ((vertex = nullptr, vertices))
        for (vertex_i = 0, vertex = static_cast<vertexT*>((vertices)->e[0].p), vertex_n = qh_setsize(vertices); vertex_i < vertex_n;
             vertex = static_cast<vertexT*>((vertices)->e[++vertex_i].p))
        {
            newfacet = qh_newfacet();
            newfacet->vertices = qh_setnew_delnthsorted(vertices, vertex_n, vertex_i, 0);
            newfacet->toporient = toporient;
            qh_appendfacet(newfacet);
            newfacet->newfacet = True;
            qh_appendvertex(vertex);
            qh_setappend(&newfacets, newfacet);
            toporient ^= True;
        }
    for (newfacet = qh_qh.newfacet_list; newfacet && newfacet->next; newfacet = newfacet->next)
    {
        nth = 0;
        for (facet = qh_qh.newfacet_list; facet && facet->next; facet = facet->next)
        {
            if (facet != newfacet)
                (newfacet->neighbors)->e[nth++].p = facet;
        }
        qh_settruncate(newfacet->neighbors, qh_qh.hull_dim);
    }
    qh_settempfree(&newfacets);
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_createsimplex: created simplex\n");
}

// 0x001d9250
void qh_delridge(ridgeT* ridge)
{
    qh_setdel(ridge->top->ridges, ridge);
    qh_setdel(ridge->bottom->ridges, ridge);
    qh_setfree(&(ridge->vertices));
    qh_memfree_(ridge, sizeof(ridgeT));
}

// 0x001d92a0
void qh_delvertex(vertexT* vertex)
{
    if (vertex == qh_qh.tracevertex)
        qh_qh.tracevertex = nullptr;
    qh_removevertex(vertex);
    qh_setfree(&vertex->neighbors);
    qh_memfree(vertex, sizeof(vertexT));
}

// 0x001dbc10
setT* qh_facet3vertex(facetT* facet)
{
    ridgeT *ridge, *firstridge;
    vertexT* vertex;
    int cntvertices, cntprojected = 0;
    setT* vertices;
    cntvertices = qh_setsize(facet->vertices);
    vertices = qh_settemp(cntvertices);
    if (facet->simplicial)
    {
        if (cntvertices != 3)
        {
            fprintf(qh_qh.ferr, "qhull internal error (qh_facet3vertex): only %d vertices for simplicial facet f%d\n", cntvertices, facet->id);
            qh_errexit(qh_ERRqhull, facet, nullptr);
        }
        qh_setappend(&vertices, (facet->vertices)->e[0].p);
        if (facet->toporient ^ qh_ORIENTclock)
            qh_setappend(&vertices, (facet->vertices)->e[1].p);
        else
            qh_setaddnth(&vertices, 0, (facet->vertices)->e[1].p);
        qh_setappend(&vertices, (facet->vertices)->e[2].p);
    }
    else
    {
        ridge = firstridge = SETfirst_<ridgeT>(facet->ridges);
        while ((ridge = qh_nextridge3d(ridge, facet, &vertex)))
        {
            qh_setappend(&vertices, vertex);
            if (++cntprojected > cntvertices || ridge == firstridge)
                break;
        }
        if (!ridge || cntprojected != cntvertices)
        {
            fprintf(qh_qh.ferr, "qhull internal error (qh_facet3vertex): ridges for facet %d don't match up.  got at least %d\n", facet->id,
                    cntprojected);
            qh_errexit(qh_ERRqhull, facet, ridge);
        }
    }
    return vertices;
}

// 0x001dbd50
int qh_findgood(facetT* facetlist, int goodhorizon)
{
    facetT *facet, *bestfacet = nullptr;
    realT angle, bestangle = REALmax, dist;
    int numgood = 0;
    for (facet = facetlist; facet && facet->next; facet = facet->next)
    {
        if (facet->good)
            numgood++;
    }
    if (qh_qh.GOODvertex > 0 && !qh_qh.MERGING)
    {
        for (facet = facetlist; facet && facet->next; facet = facet->next)
        {
            if (!qh_isvertex(qh_qh.GOODvertexp, facet->vertices))
            {
                facet->good = False;
                numgood--;
            }
        }
    }
    if (qh_qh.GOODpoint && numgood)
    {
        for (facet = facetlist; facet && facet->next; facet = facet->next)
        {
            if (facet->good && facet->normal)
            {
                zinc_(Zdistgood);
                qh_distplane(qh_qh.GOODpointp, facet, &dist);
                if ((qh_qh.GOODpoint > 0) ^ (dist > 0.0))
                {
                    facet->good = False;
                    numgood--;
                }
            }
        }
    }
    if (qh_qh.GOODthreshold && (numgood || goodhorizon || qh_qh.GOODclosest))
    {
        for (facet = facetlist; facet && facet->next; facet = facet->next)
        {
            if (facet->good && facet->normal)
            {
                if (!qh_inthresholds(facet->normal, &angle))
                {
                    facet->good = False;
                    numgood--;
                    if (angle < bestangle)
                    {
                        bestangle = angle;
                        bestfacet = facet;
                    }
                }
            }
        }
        if (!numgood && (!goodhorizon || qh_qh.GOODclosest))
        {
            if (qh_qh.GOODclosest)
            {
                if (qh_qh.GOODclosest->visible)
                    qh_qh.GOODclosest = nullptr;
                else
                {
                    qh_inthresholds(qh_qh.GOODclosest->normal, &angle);
                    if (angle < bestangle)
                        bestfacet = qh_qh.GOODclosest;
                }
            }
            if (bestfacet && bestfacet != qh_qh.GOODclosest)
            {
                if (qh_qh.GOODclosest)
                    qh_qh.GOODclosest->good = False;
                qh_qh.GOODclosest = bestfacet;
                bestfacet->good = True;
                numgood++;
                if (qh_qh.IStracing >= 2)
                    fprintf(qh_qh.ferr, "qh_findgood: f%d is closest (%2.2g) to thresholds\n", bestfacet->id, bestangle);
                return numgood;
            }
        }
        else if (qh_qh.GOODclosest)
        {
            qh_qh.GOODclosest->good = False;
            qh_qh.GOODclosest = nullptr;
        }
    }
    zadd_(Zgoodfacet, numgood);
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_findgood: found %d good facets with %d good horizon\n", numgood, goodhorizon);
    if (!numgood && qh_qh.GOODvertex > 0 && !qh_qh.MERGING)
        return goodhorizon;
    return numgood;
}

// 0x001dc020
void qh_findgood_all(facetT* facetlist)
{
    facetT *facet, *bestfacet = nullptr;
    realT angle, bestangle = REALmax;
    int numgood = 0, startgood;
    if (!qh_qh.GOODvertex && !qh_qh.GOODthreshold && !qh_qh.GOODpoint && !qh_qh.SPLITthresholds)
        return;
    if (!qh_qh.ONLYgood)
        qh_findgood(qh_qh.facet_list, 0);
    for (facet = facetlist; facet && facet->next; facet = facet->next)
    {
        if (facet->good)
            numgood++;
    }
    if (qh_qh.GOODvertex < 0 || (qh_qh.GOODvertex > 0 && qh_qh.MERGING))
    {
        for (facet = facetlist; facet && facet->next; facet = facet->next)
        {
            if (facet->good && ((qh_qh.GOODvertex > 0) ^ !!qh_isvertex(qh_qh.GOODvertexp, facet->vertices)))
            {
                if (!--numgood)
                {
                    if (qh_qh.ONLYgood)
                    {
                        fprintf(qh_qh.ferr, "qhull warning: good vertex p%d does not match last good facet f%d.  Ignored.\n",
                                qh_pointid(qh_qh.GOODvertexp), facet->id);
                        return;
                    }
                    else if (qh_qh.GOODvertex > 0)
                        fprintf(qh_qh.ferr, "qhull warning: point p%d is not a vertex ('QV%d').\n", qh_qh.GOODvertex - 1, qh_qh.GOODvertex - 1);
                    else
                        fprintf(qh_qh.ferr, "qhull warning: point p%d is a vertex for every facet ('QV-%d').\n", -qh_qh.GOODvertex - 1,
                                -qh_qh.GOODvertex - 1);
                }
                facet->good = False;
            }
        }
    }
    startgood = numgood;
    if (qh_qh.SPLITthresholds)
    {
        for (facet = facetlist; facet && facet->next; facet = facet->next)
        {
            if (facet->good)
            {
                if (!qh_inthresholds(facet->normal, &angle))
                {
                    facet->good = False;
                    numgood--;
                    if (angle < bestangle)
                    {
                        bestangle = angle;
                        bestfacet = facet;
                    }
                }
            }
        }
        if (!numgood && bestfacet)
        {
            bestfacet->good = True;
            numgood++;
            if (qh_qh.IStracing)
                fprintf(qh_qh.ferr, "qh_findgood_all: f%d is closest (%2.2g) to thresholds\n", bestfacet->id, bestangle);
            return;
        }
    }
    qh_qh.num_good = numgood;
    if (qh_qh.IStracing)
        fprintf(qh_qh.ferr, "qh_findgood_all: %d good facets remain out of %d facets\n", numgood, startgood);
}

// 0x001dc250
void qh_furthestnext()
{
    facetT *facet, *bestfacet = nullptr;
    realT dist, bestdist = -REALmax;
    for (facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
    {
        if (facet->outsideset)
        {
            dist = facet->furthestdist;
            if (dist > bestdist)
            {
                bestfacet = facet;
                bestdist = dist;
            }
        }
    }
    if (bestfacet)
    {
        qh_removefacet(bestfacet);
        qh_prependfacet(bestfacet, &qh_qh.facet_next);
        if (qh_qh.IStracing >= 1)
            fprintf(qh_qh.ferr, "qh_furthestnext: made f%d next facet (dist %.2g)\n", bestfacet->id, bestdist);
    }
}

// 0x001d92e0
void qh_furthestout(facetT* facet)
{
    pointT *point, **pointp, *bestpoint = nullptr;
    realT dist, bestdist = -REALmax;
    for (pointp = qh_setelems<pointT>(facet->outsideset); (point = *pointp++);)
    {
        qh_distplane(point, facet, &dist);
        zinc_(Zcomputefurthest);
        if (dist > bestdist)
        {
            bestpoint = point;
            bestdist = dist;
        }
    }
    if (bestpoint)
    {
        qh_setdel(facet->outsideset, point);
        qh_setappend(&facet->outsideset, point);
        facet->furthestdist = bestdist;
    }
    facet->notfurthest = False;
    if (qh_qh.IStracing >= 3)
        fprintf(qh_qh.ferr, "qh_furthestout: p%d is furthest outside point of f%d\n", qh_pointid(point), facet->id);
}

// 0x001d93b0
void qh_infiniteloop(facetT* facet)
{
    fprintf(qh_qh.ferr, "qhull internal error (qh_infiniteloop): potential infinite loop detected\n");
    qh_errexit(qh_ERRqhull, facet, nullptr);
}

// 0x001dcc10
void qh_initbuild()
{
    setT *maxpoints, *vertices;
    facetT* facet;
    int i, numpart;
    realT dist;
    boolT isoutside;
    qh_qh.furthest_id = -1;
    qh_qh.lastreport = 0;
    qh_qh.facet_id = qh_qh.vertex_id = qh_qh.ridge_id = 0;
    qh_qh.visit_id = qh_qh.vertex_visit = 0;
    qh_qh.maxoutdone = False;
    if (qh_qh.GOODpoint > 0)
        qh_qh.GOODpointp = qh_point(qh_qh.GOODpoint - 1);
    else if (qh_qh.GOODpoint < 0)
        qh_qh.GOODpointp = qh_point(-qh_qh.GOODpoint - 1);
    if (qh_qh.GOODvertex > 0)
        qh_qh.GOODvertexp = qh_point(qh_qh.GOODvertex - 1);
    else if (qh_qh.GOODvertex < 0)
        qh_qh.GOODvertexp = qh_point(-qh_qh.GOODvertex - 1);
    if ((qh_qh.GOODpoint && (qh_qh.GOODpointp < qh_qh.first_point || qh_qh.GOODpointp > qh_point(qh_qh.num_points - 1))) ||
        (qh_qh.GOODvertex && (qh_qh.GOODvertexp < qh_qh.first_point || qh_qh.GOODvertexp > qh_point(qh_qh.num_points - 1))))
    {
        fprintf(qh_qh.ferr, "qhull input error: either QGn or QVn point is > p%d\n", qh_qh.num_points - 1);
        qh_errexit(qh_ERRinput, nullptr, nullptr);
    }
    maxpoints = qh_maxmin(qh_qh.first_point, qh_qh.num_points, qh_qh.hull_dim);
    if (qh_qh.SCALElast)
        qh_scalelast(qh_qh.first_point, qh_qh.num_points, qh_qh.hull_dim, qh_qh.MINlastcoord, qh_qh.MAXlastcoord, qh_qh.MAXwidth);
    qh_detroundoff();
    if (qh_qh.DELAUNAY && qh_qh.upper_threshold[qh_qh.hull_dim - 1] > REALmax / 2 && qh_qh.lower_threshold[qh_qh.hull_dim - 1] < -REALmax / 2)
    {
        for (i = qh_PRINTEND; i--;)
        {
            if (qh_qh.PRINTout[i] == qh_PRINTgeom && qh_qh.DROPdim < 0 && !qh_qh.GOODthreshold && !qh_qh.SPLITthresholds)
                break;
        }
        if (i < 0)
        {
            if (qh_qh.UPPERdelaunay)
            {
                qh_qh.lower_threshold[qh_qh.hull_dim - 1] = qh_qh.ANGLEround * qh_ZEROdelaunay;
                qh_qh.GOODthreshold = True;
            }
            else
            {
                qh_qh.upper_threshold[qh_qh.hull_dim - 1] = -qh_qh.ANGLEround * qh_ZEROdelaunay;
                if (!qh_qh.GOODthreshold)
                    qh_qh.SPLITthresholds = True;
            }
        }
    }
    vertices = qh_initialvertices(qh_qh.hull_dim, maxpoints, qh_qh.first_point, qh_qh.num_points);
    qh_initialhull(vertices);
    qh_partitionall(vertices, qh_qh.first_point, qh_qh.num_points);
    if (qh_qh.PRINToptions1st || qh_qh.TRACElevel || qh_qh.IStracing)
    {
        if (qh_qh.TRACElevel || qh_qh.IStracing)
            fprintf(qh_qh.ferr, "\nTrace level %d for %s | %s\n", qh_qh.IStracing ? qh_qh.IStracing : qh_qh.TRACElevel, qh_qh.rbox_command,
                    qh_qh.qhull_command);
        fprintf(qh_qh.ferr, "Options selected for qhull %s:\n%s\n", qh_version, qh_qh.qhull_options);
    }
    qh_resetlists(False);
    qh_qh.facet_next = qh_qh.facet_list;
    qh_furthestnext();
    if (qh_qh.PREmerge)
    {
        qh_qh.cos_max = qh_qh.premerge_cos;
        qh_qh.centrum_radius = qh_qh.premerge_centrum;
    }
    if (qh_qh.ONLYgood)
    {
        if (qh_qh.GOODvertex > 0 && qh_qh.MERGING)
        {
            fprintf(qh_qh.ferr, "qhull input error: 'Qg QVn' (only good vertex) does not work with merging.\nUse 'QJ' to joggle the input or 'Q0' to "
                                "turn off merging.\n");
            qh_errexit(qh_ERRinput, nullptr, nullptr);
        }
        if (!(qh_qh.GOODthreshold || qh_qh.GOODpoint || (!qh_qh.MERGEexact && !qh_qh.PREmerge && qh_qh.GOODvertexp)))
        {
            fprintf(qh_qh.ferr, "qhull input error: 'Qg' (ONLYgood) needs a good threshold ('Pd0D0'), a\ngood point (QGn or QG-n), or a good vertex "
                                "with 'QJ' or 'Q0' (QVn).\n");
            qh_errexit(qh_ERRinput, nullptr, nullptr);
        }
        if (qh_qh.GOODvertex > 0 && !qh_qh.MERGING && !qh_isvertex(qh_qh.GOODvertexp, vertices))
        {
            facet = qh_findbestnew(qh_qh.GOODvertexp, qh_qh.facet_list, &dist, &isoutside, &numpart);
            zadd_(Zdistgood, numpart);
            if (!isoutside)
            {
                fprintf(qh_qh.ferr, "qhull input error: point for QV%d is inside initial simplex.  It can not be made a vertex.\n",
                        qh_pointid(qh_qh.GOODvertexp));
                qh_errexit(qh_ERRinput, nullptr, nullptr);
            }
            if (!qh_addpoint(qh_qh.GOODvertexp, facet, False))
            {
                qh_settempfree(&vertices);
                qh_settempfree(&maxpoints);
                return;
            }
        }
        qh_findgood(qh_qh.facet_list, 0);
    }
    qh_settempfree(&vertices);
    qh_settempfree(&maxpoints);
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_initbuild: initial hull created and points partitioned\n");
}

// 0x001dc2e0
void qh_initialhull(setT* vertices)
{
    facetT *facet, *firstfacet, *neighbor, **neighborp;
    realT dist, angle, minangle = REALmax;
    int k;
    qh_createsimplex(vertices);
    qh_resetlists(False);
    qh_qh.facet_next = qh_qh.facet_list;
    qh_qh.interior_point = qh_getcenter(vertices);
    firstfacet = qh_qh.facet_list;
    qh_setfacetplane(firstfacet);
    zinc_(Znumvisibility);
    qh_distplane(qh_qh.interior_point, firstfacet, &dist);
    if (dist > 0)
    {
        for (facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
            facet->toporient ^= True;
    }
    for (facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
        qh_setfacetplane(facet);
    for (facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
    {
        if (!qh_checkflipped(facet, nullptr, qh_ALL))
        {
            if (qh_qh.IStracing >= 1)
                fprintf(qh_qh.ferr, "qh_initialhull: initial orientation incorrect.  Correct all facets\n");
            facet->flipped = False;
            for (facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
            {
                facet->toporient ^= True;
                qh_orientoutside(facet);
            }
            break;
        }
    }
    for (facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
    {
        if (!qh_checkflipped(facet, nullptr, !qh_ALL))
        {
            qh_precision("initial facet is coplanar with interior point");
            fprintf(qh_qh.ferr, "qhull precision error: initial facet %d is coplanar with the interior point\n", facet->id);
            qh_errexit(qh_ERRsingular, facet, nullptr);
        }
        for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
        {
            angle = qh_getangle(facet->normal, neighbor->normal);
            minimize_(minangle, angle);
        }
    }
    if (minangle < qh_MAXnarrow)
    {
        realT diff = 1.0 + minangle;
        qh_qh.NARROWhull = True;
        qh_option("_narrow-hull", nullptr, &diff);
        if (minangle < qh_WARNnarrow && !qh_qh.RERUN && qh_qh.PRINTprecision)
            fprintf(qh_qh.ferr,
                    "qhull precision warning: \nThe initial hull is narrow (the cosine of the minimum angle is %.9g).\nA coplanar point may lead to "
                    "a wide facet.  Options 'Qs' (search for best\ninitial hull), 'QbB' (scale to unit box), or 'Qbb' (scale last coordinate)\nmay "
                    "remove this warning.  Use 'Pp' to ignore this warning.\nSee 'Limitations' in qh-impre.htm.\n",
                    -minangle);
    }
    zval_(Zprocessed) = qh_qh.hull_dim + 1;
    qh_checkpolygon(qh_qh.facet_list);
    qh_checkconvex(qh_qh.facet_list, qh_DATAfault);
    if (qh_qh.IStracing >= 1)
    {
        fprintf(qh_qh.ferr, "qh_initialhull: simplex constructed, interior point:");
        for (k = 0; k < qh_qh.hull_dim; k++)
            fprintf(qh_qh.ferr, " %6.4g", qh_qh.interior_point[k]);
        fprintf(qh_qh.ferr, "\n");
    }
}

// 0x001dc5f0
setT* qh_initialvertices(int dim, setT* maxpoints, pointT* points, int numpoints)
{
    pointT *point, **pointp;
    setT *vertices, *simplex, *tested;
    realT randr;
    int index, point_i, point_n, k;
    boolT nearzero = False;
    vertices = qh_settemp(dim + 1);
    simplex = qh_settemp(dim + 1);
    if (qh_qh.ALLpoints)
        qh_maxsimplex(dim, nullptr, points, numpoints, &simplex);
    else if (qh_qh.RANDOMoutside)
    {
        while (qh_setsize(simplex) != dim + 1)
        {
            randr = qh_rand();
            randr = randr / (qh_RANDOMmax + 1);
            index = (int)floor(qh_qh.num_points * randr);
            qh_setunique(&simplex, qh_point(index));
        }
    }
    else if (qh_qh.hull_dim >= qh_INITIALmax)
    {
        tested = qh_settemp(dim + 1);
        qh_setappend(&simplex, (maxpoints)->e[0].p);
        qh_setappend(&simplex, (maxpoints)->e[1].p);
        qh_maxsimplex(fminf(qh_INITIALsearch, dim), maxpoints, points, numpoints, &simplex);
        k = qh_setsize(simplex);
        if ((point = nullptr, maxpoints))
            for (point_i = 0, point = static_cast<pointT*>((maxpoints)->e[0].p), point_n = qh_setsize(maxpoints); point_i < point_n;
                 point = static_cast<pointT*>((maxpoints)->e[++point_i].p))
            {
                if (point_i & 0x1)
                {
                    if (!qh_setin(simplex, point) && !qh_setin(tested, point))
                    {
                        qh_detsimplex(point, simplex, k, &nearzero);
                        if (nearzero)
                            qh_setappend(&tested, point);
                        else
                        {
                            qh_setappend(&simplex, point);
                            if (++k == dim)
                                break;
                        }
                    }
                }
            }
        while (k != dim && (point = (pointT*)qh_setdellast(maxpoints)))
        {
            if (!qh_setin(simplex, point) && !qh_setin(tested, point))
            {
                qh_detsimplex(point, simplex, k, &nearzero);
                if (nearzero)
                    qh_setappend(&tested, point);
                else
                {
                    qh_setappend(&simplex, point);
                    k++;
                }
            }
        }
        index = 0;
        while (k != dim && (point = qh_point(index++)))
        {
            if (!qh_setin(simplex, point) && !qh_setin(tested, point))
            {
                qh_detsimplex(point, simplex, k, &nearzero);
                if (!nearzero)
                {
                    qh_setappend(&simplex, point);
                    k++;
                }
            }
        }
        qh_settempfree(&tested);
        qh_maxsimplex(dim, maxpoints, points, numpoints, &simplex);
    }
    else
        qh_maxsimplex(dim, maxpoints, points, numpoints, &simplex);
    for (pointp = qh_setelems<pointT>(simplex); (point = *pointp++);)
        qh_setaddnth(&vertices, 0, qh_newvertex(point));
    qh_settempfree(&simplex);
    return vertices;
}

// 0x001d93e0
vertexT* qh_isvertex(pointT* point, setT* vertices)
{
    vertexT *vertex, **vertexp;
    for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
    {
        if (vertex->point == point)
            return vertex;
    }
    return nullptr;
}

// 0x001dc9e0
vertexT* qh_makenewfacets(pointT* point)
{
    facetT *visible, *newfacet = nullptr, *newfacet2 = nullptr, *neighbor, **neighborp;
    vertexT* apex;
    int numnew = 0;
    qh_qh.newfacet_list = qh_qh.facet_tail;
    qh_qh.newvertex_list = qh_qh.vertex_tail;
    apex = qh_newvertex(point);
    qh_appendvertex(apex);
    qh_qh.visit_id++;
    if (!qh_qh.ONLYgood)
        qh_qh.NEWfacets = True;
    for (visible = qh_qh.visible_list; visible && visible->visible; visible = visible->next)
    {
        for (neighborp = qh_setelems<facetT>(visible->neighbors); (neighbor = *neighborp++);)
            neighbor->seen = False;
        if (visible->ridges)
        {
            visible->visitid = qh_qh.visit_id;
            newfacet2 = qh_makenew_nonsimplicial(visible, apex, &numnew);
        }
        if (visible->simplicial)
            newfacet = qh_makenew_simplicial(visible, apex, &numnew);
        if (!qh_qh.ONLYgood)
        {
            if (newfacet2)
                newfacet = newfacet2;
            if (newfacet)
                visible->f.replace = newfacet;
            else
                zinc_(Zinsidevisible);
            (visible->neighbors)->e[0].p = nullptr;
        }
    }
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_makenewfacets: created %d new facets from point p%d to horizon\n", numnew, qh_pointid(point));
    if (qh_qh.IStracing >= 4)
        qh_printfacetlist(qh_qh.newfacet_list, nullptr, qh_ALL);
    return apex;
}

// 0x001d9410
void qh_matchduplicates(facetT* atfacet, int atskip, int hashsize, int* hashcount)
{
    boolT same, ismatch;
    int hash, scan;
    facetT *facet, *newfacet, *maxmatch = nullptr, *maxmatch2 = nullptr, *nextfacet;
    int skip, newskip, nextskip = 0, maxskip = 0, maxskip2 = 0, makematch;
    realT maxdist = -REALmax, mindist, dist2, low, high;
    hash = (int)qh_gethash(hashsize, atfacet->vertices, qh_qh.hull_dim, 1, (atfacet->vertices)->e[atskip].p);
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_matchduplicates: find duplicate matches for f%d skip %d hash %d hashcount %d\n", atfacet->id, atskip, hash,
                *hashcount);
    for (makematch = 0; makematch < 2; makematch++)
    {
        qh_qh.visit_id++;
        for (newfacet = atfacet, newskip = atskip; newfacet; newfacet = nextfacet, newskip = nextskip)
        {
            zinc_(Zhashlookup);
            nextfacet = nullptr;
            newfacet->visitid = qh_qh.visit_id;
            for (scan = hash; (facet = SETelem_<facetT>(qh_qh.hash_table, scan)); scan = (++scan >= hashsize ? 0 : scan))
            {
                if (!facet->dupridge || facet->visitid == qh_qh.visit_id)
                    continue;
                zinc_(Zhashtests);
                if (qh_matchvertices(1, newfacet->vertices, newskip, facet->vertices, &skip, &same))
                {
                    ismatch = (same == (newfacet->toporient ^ facet->toporient));
                    if (SETelem_<facetT>(facet->neighbors, skip) != qh_DUPLICATEridge)
                    {
                        if (!makematch)
                        {
                            fprintf(qh_qh.ferr,
                                    "qhull internal error (qh_matchduplicates): missing dupridge at f%d skip %d for new f%d skip %d hash %d\n",
                                    facet->id, skip, newfacet->id, newskip, hash);
                            qh_errexit2(qh_ERRqhull, facet, newfacet);
                        }
                    }
                    else if (ismatch && makematch)
                    {
                        if (SETelem_<facetT>(newfacet->neighbors, newskip) == qh_DUPLICATEridge)
                        {
                            (facet->neighbors)->e[skip].p = newfacet;
                            (newfacet->neighbors)->e[newskip].p = qh_MERGEridge;
                            *hashcount -= 2;
                            if (qh_qh.IStracing >= 4)
                                fprintf(qh_qh.ferr, "qh_matchduplicates: duplicate f%d skip %d matched with new f%d skip %d merge\n", facet->id, skip,
                                        newfacet->id, newskip);
                        }
                    }
                    else if (ismatch)
                    {
                        mindist = qh_getdistance(facet, newfacet, &low, &high);
                        dist2 = qh_getdistance(newfacet, facet, &low, &high);
                        minimize_(mindist, dist2);
                        if (mindist > maxdist)
                        {
                            maxdist = mindist;
                            maxmatch = facet;
                            maxskip = skip;
                            maxmatch2 = newfacet;
                            maxskip2 = newskip;
                        }
                        if (qh_qh.IStracing >= 3)
                            fprintf(qh_qh.ferr, "qh_matchduplicates: duplicate f%d skip %d new f%d skip %d at dist %2.2g, max is now f%d f%d\n",
                                    facet->id, skip, newfacet->id, newskip, mindist, maxmatch->id, maxmatch2->id);
                    }
                    else
                    {
                        nextfacet = facet;
                        nextskip = skip;
                    }
                }
                if (makematch && !facet && SETelem_<facetT>(facet->neighbors, skip) == qh_DUPLICATEridge)
                {
                    fprintf(qh_qh.ferr, "qhull internal error (qh_matchduplicates): no MERGEridge match for duplicate f%d skip %d at hash %d\n",
                            newfacet->id, newskip, hash);
                    qh_errexit(qh_ERRqhull, newfacet, nullptr);
                }
            }
        }
        if (!makematch)
        {
            if (!maxmatch)
            {
                fprintf(qh_qh.ferr, "qhull internal error (qh_matchduplicates): no maximum match at duplicate f%d skip %d at hash %d\n", atfacet->id,
                        atskip, hash);
                qh_errexit(qh_ERRqhull, atfacet, nullptr);
            }
            (maxmatch->neighbors)->e[maxskip].p = maxmatch2;
            (maxmatch2->neighbors)->e[maxskip2].p = maxmatch;
            *hashcount -= 2;
            zinc_(Zmultiridge);
            if (qh_qh.IStracing)
                fprintf(qh_qh.ferr, "qh_matchduplicates: duplicate f%d skip %d matched with new f%d skip %d keep\n", maxmatch->id, maxskip,
                        maxmatch2->id, maxskip2);
            qh_precision("ridge with multiple neighbors");
            if (qh_qh.IStracing >= 4)
                qh_errprint("DUPLICATED/MATCH", maxmatch, maxmatch2, nullptr, nullptr);
        }
    }
}

// 0x001d97d0
void qh_nearcoplanar()
{
    facetT* facet;
    pointT *point, **pointp;
    int numpart;
    realT dist, innerplane;
    if (!qh_qh.KEEPcoplanar && !qh_qh.KEEPinside)
    {
        for (facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
        {
            if (facet->coplanarset)
                qh_setfree(&facet->coplanarset);
        }
    }
    else if (!qh_qh.KEEPcoplanar || !qh_qh.KEEPinside)
    {
        qh_outerinner(nullptr, nullptr, &innerplane);
        if (qh_qh.JOGGLEmax < REALmax / 2)
            innerplane -= qh_qh.JOGGLEmax * sqrt(qh_qh.hull_dim);
        numpart = 0;
        for (facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
        {
            if (facet->coplanarset)
            {
                for (pointp = qh_setelems<pointT>(facet->coplanarset); (point = *pointp++);)
                {
                    numpart++;
                    qh_distplane(point, facet, &dist);
                    if (dist < innerplane)
                    {
                        if (!qh_qh.KEEPinside)
                            pointp[-1] = nullptr;
                    }
                    else if (!qh_qh.KEEPcoplanar)
                        pointp[-1] = nullptr;
                }
                qh_setcompact(facet->coplanarset);
            }
        }
        zadd_(Zcheckpart, numpart);
    }
}

// 0x001d98f0
vertexT* qh_nearvertex(facetT* facet, pointT* point, realT* bestdistp)
{
    realT bestdist = REALmax;
    vertexT *bestvertex = nullptr, *vertex, **vertexp;
    int dim = qh_qh.hull_dim;
    if (qh_qh.DELAUNAY)
        dim--;
    for (vertexp = qh_setelems<vertexT>(facet->vertices); (vertex = *vertexp++);)
    {
        const DOUBLE dist = qh_pointdist(vertex->point, point, -dim);
        if (dist < bestdist)
        {
            bestdist = static_cast<realT>(dist);
            bestvertex = vertex;
        }
    }
    *bestdistp = static_cast<realT>(sqrt(static_cast<DOUBLE>(bestdist)));
    return bestvertex;
}

// 0x001d9980
int qh_newhashtable(int newsize)
{
    int size;
    size = ((newsize + 1) * qh_HASHfactor) | 0x1;
    while (True)
    {
        if ((size % 3) && (size % 5))
            break;
        size += 2;
    }
    qh_qh.hash_table = qh_setnew(size);
    qh_setzero(qh_qh.hash_table, 0, size);
    return size;
}

// 0x001d99d0
vertexT* qh_newvertex(pointT* point)
{
    vertexT* vertex;
    zinc_(Ztotvertices);
    vertex = (vertexT*)qh_memalloc(sizeof(vertexT));
    memset((char*)vertex, 0, sizeof(vertexT));
    if (qh_qh.vertex_id == 0xFFFFFF)
    {
        fprintf(qh_qh.ferr,
                "qhull input error: more than %d vertices.  Id field overflows and two vertices\nmay have the same identifier.  Vertices not sorted "
                "correctly.\n",
                0xFFFFFF);
        qh_errexit(qh_ERRinput, nullptr, nullptr);
    }
    if (qh_qh.vertex_id == qh_qh.tracevertex_id)
        qh_qh.tracevertex = vertex;
    vertex->id = qh_qh.vertex_id++;
    vertex->point = point;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_newvertex: vertex p%d (v%d) created\n", qh_pointid(vertex->point), vertex->id);
    return (vertex);
}

// 0x001d9a90
ridgeT* qh_nextridge3d(ridgeT* atridge, facetT* facet, vertexT** vertexp)
{
    vertexT *atvertex, *vertex, *othervertex;
    ridgeT *ridge, **ridgep;
    if ((atridge->top == facet) ^ qh_ORIENTclock)
        atvertex = SETsecond_<vertexT>(atridge->vertices);
    else
        atvertex = SETfirst_<vertexT>(atridge->vertices);
    for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
    {
        if (ridge == atridge)
            continue;
        if ((ridge->top == facet) ^ qh_ORIENTclock)
        {
            othervertex = SETsecond_<vertexT>(ridge->vertices);
            vertex = SETfirst_<vertexT>(ridge->vertices);
        }
        else
        {
            vertex = SETsecond_<vertexT>(ridge->vertices);
            othervertex = SETfirst_<vertexT>(ridge->vertices);
        }
        if (vertex == atvertex)
        {
            if (vertexp)
                *vertexp = othervertex;
            return ridge;
        }
    }
    return nullptr;
}

// 0x001d9b00
void qh_outcoplanar()
{
    pointT *point, **pointp;
    facetT* facet;
    realT dist;
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_outcoplanar: move outsideset to coplanarset for qh NARROWhull\n");
    for (facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
    {
        for (pointp = qh_setelems<pointT>(facet->outsideset); (point = *pointp++);)
        {
            qh_qh.num_outside--;
            if (qh_qh.KEEPcoplanar || qh_qh.KEEPnearinside)
            {
                qh_distplane(point, facet, &dist);
                zinc_(Zpartition);
                qh_partitioncoplanar(point, facet, &dist);
            }
        }
        qh_setfree(&facet->outsideset);
    }
}

// 0x001d9bc0
pointT* qh_point(int id)
{
    if (id < 0)
        return nullptr;
    if (id < qh_qh.num_points)
        return qh_qh.first_point + id * qh_qh.hull_dim;
    id -= qh_qh.num_points;
    if (id < qh_setsize(qh_qh.other_points))
        return SETelem_<pointT>(qh_qh.other_points, id);
    return nullptr;
}

// 0x001d9c10
void qh_point_add(setT* set, pointT* point, void* elem)
{
    int id, size;
    size = SETreturnsize_(set);
    if ((id = qh_pointid(point)) < 0)
        fprintf(qh_qh.ferr, "qhull internal warning (point_add): unknown point %p id %d\n", point, id);
    else if (id >= size)
    {
        fprintf(qh_qh.ferr, "qhull internal errror (point_add): point p%d is out of bounds (%d)\n", id, size);
        qh_errexit(qh_ERRqhull, nullptr, nullptr);
    }
    else
        (set)->e[id].p = elem;
}

// 0x001d9ca0
setT* qh_pointfacet()
{
    int numpoints = qh_qh.num_points + qh_setsize(qh_qh.other_points);
    setT* facets;
    facetT* facet;
    vertexT *vertex, **vertexp;
    pointT *point, **pointp;
    facets = qh_settemp(numpoints);
    qh_setzero(facets, 0, numpoints);
    qh_qh.vertex_visit++;
    for (facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
    {
        for (vertexp = qh_setelems<vertexT>(facet->vertices); (vertex = *vertexp++);)
        {
            if (vertex->visitid != qh_qh.vertex_visit)
            {
                vertex->visitid = qh_qh.vertex_visit;
                qh_point_add(facets, vertex->point, facet);
            }
        }
        for (pointp = qh_setelems<pointT>(facet->coplanarset); (point = *pointp++);)
            qh_point_add(facets, point, facet);
        for (pointp = qh_setelems<pointT>(facet->outsideset); (point = *pointp++);)
            qh_point_add(facets, point, facet);
    }
    return facets;
}

// 0x001d9d90
setT* qh_pointvertex()
{
    int numpoints = qh_qh.num_points + qh_setsize(qh_qh.other_points);
    setT* vertices;
    vertexT* vertex;
    vertices = qh_settemp(numpoints);
    qh_setzero(vertices, 0, numpoints);
    for (vertex = qh_qh.vertex_list; vertex && vertex->next; vertex = vertex->next)
        qh_point_add(vertices, vertex->point, vertex);
    return vertices;
}

// 0x001d9df0
void qh_prependfacet(facetT* facet, facetT** facetlist)
{
    facetT *prevfacet, *list = *facetlist;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_prependfacet: prepend f%d before f%d\n", facet->id, list->id);
    prevfacet = list->previous;
    facet->previous = prevfacet;
    if (prevfacet)
        prevfacet->next = facet;
    list->previous = facet;
    facet->next = *facetlist;
    if (qh_qh.facet_list == list)
        qh_qh.facet_list = facet;
    if (qh_qh.facet_next == list)
        qh_qh.facet_next = facet;
    *facetlist = facet;
    qh_qh.num_facets++;
}

// 0x001d9e70
void qh_printhashtable(FILE* fp)
{
    facetT *facet, *neighbor;
    int id, facet_i, facet_n, neighbor_i = 0, neighbor_n = 0;
    vertexT *vertex, **vertexp;
    if ((facet = nullptr, qh_qh.hash_table))
        for (facet_i = 0, facet = static_cast<facetT*>((qh_qh.hash_table)->e[0].p), facet_n = qh_setsize(qh_qh.hash_table); facet_i < facet_n;
             facet = static_cast<facetT*>((qh_qh.hash_table)->e[++facet_i].p))
        {
            if (facet)
            {
                if ((neighbor = nullptr, facet->neighbors))
                    for (neighbor_i = 0, neighbor = static_cast<facetT*>((facet->neighbors)->e[0].p), neighbor_n = qh_setsize(facet->neighbors);
                         neighbor_i < neighbor_n; neighbor = static_cast<facetT*>((facet->neighbors)->e[++neighbor_i].p))
                    {
                        if (!neighbor || neighbor == qh_MERGEridge || neighbor == qh_DUPLICATEridge)
                            break;
                    }
                if (neighbor_i == neighbor_n)
                    continue;
                fprintf(fp, "hash %d f%d ", facet_i, facet->id);
                for (vertexp = qh_setelems<vertexT>(facet->vertices); (vertex = *vertexp++);)
                    fprintf(fp, "v%d ", vertex->id);
                fprintf(fp, "\n neighbors:");
                if ((neighbor = nullptr, facet->neighbors))
                    for (neighbor_i = 0, neighbor = static_cast<facetT*>((facet->neighbors)->e[0].p), neighbor_n = qh_setsize(facet->neighbors);
                         neighbor_i < neighbor_n; neighbor = static_cast<facetT*>((facet->neighbors)->e[++neighbor_i].p))
                    {
                        if (neighbor == qh_MERGEridge)
                            id = -3;
                        else if (neighbor == qh_DUPLICATEridge)
                            id = -2;
                        else
                            id = getid_(neighbor);
                        fprintf(fp, " %d", id);
                    }
                fprintf(fp, "\n");
            }
        }
}

// 0x001d9ff0
void qh_printlists()
{
    facetT* facet;
    vertexT* vertex;
    fprintf(qh_qh.ferr, "qh_printlists: facets:");
    for (facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
        fprintf(qh_qh.ferr, " %d", facet->id);
    fprintf(qh_qh.ferr, "\n  new facets %d visible facets %d next facet for addpoint %d\n  vertices (new %d):", getid_(qh_qh.newfacet_list),
            getid_(qh_qh.visible_list), getid_(qh_qh.facet_next), getid_(qh_qh.newvertex_list));
    for (vertex = qh_qh.vertex_list; vertex && vertex->next; vertex = vertex->next)
        fprintf(qh_qh.ferr, " %d", vertex->id);
    fprintf(qh_qh.ferr, "\n");
}

// 0x001da0e0
void qh_resetlists(boolT stats)
{
    vertexT* vertex;
    facetT *newfacet, *visible;
    int totnew = 0, totver = 0;
    if (stats)
    {
        for (vertex = qh_qh.newvertex_list; vertex && vertex->next; vertex = vertex->next)
            totver++;
        for (newfacet = qh_qh.newfacet_list; newfacet && newfacet->next; newfacet = newfacet->next)
            totnew++;
        zadd_(Zvisvertextot, totver);
        zmax_(Zvisvertexmax, totver);
        zadd_(Znewfacettot, totnew);
        zmax_(Znewfacetmax, totnew);
    }
    for (vertex = qh_qh.newvertex_list; vertex && vertex->next; vertex = vertex->next)
        vertex->newlist = False;
    qh_qh.newvertex_list = nullptr;
    for (newfacet = qh_qh.newfacet_list; newfacet && newfacet->next; newfacet = newfacet->next)
        newfacet->newfacet = False;
    qh_qh.newfacet_list = nullptr;
    for (visible = qh_qh.visible_list; visible && visible->visible; visible = visible->next)
    {
        visible->f.replace = nullptr;
        visible->visible = False;
    }
    qh_qh.visible_list = nullptr;
    qh_qh.num_visible = 0;
    qh_qh.NEWfacets = False;
}

// 0x001dcb50
void qh_vertexintersect(setT** vertexsetA, setT* vertexsetB)
{
    setT* intersection;
    intersection = qh_vertexintersect_new(*vertexsetA, vertexsetB);
    qh_settempfree(vertexsetA);
    *vertexsetA = intersection;
    qh_settemppush(intersection);
}

// 0x001da1e0
setT* qh_vertexintersect_new(setT* vertexsetA, setT* vertexsetB)
{
    setT* intersection = qh_setnew(qh_qh.hull_dim - 1);
    vertexT** vertexA = reinterpret_cast<vertexT**>(&(vertexsetA)->e[0].p);
    vertexT** vertexB = reinterpret_cast<vertexT**>(&(vertexsetB)->e[0].p);
    while (*vertexA && *vertexB)
    {
        if (*vertexA == *vertexB)
        {
            qh_setappend(&intersection, *vertexA);
            vertexA++;
            vertexB++;
        }
        else
        {
            if ((*vertexA)->id > (*vertexB)->id)
                vertexA++;
            else
                vertexB++;
        }
    }
    return intersection;
}

// 0x001da260
void qh_vertexneighbors()
{
    facetT* facet;
    vertexT *vertex, **vertexp;
    if (qh_qh.VERTEXneighbors)
        return;
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_vertexneighbors: determing neighboring facets for each vertex\n");
    qh_qh.vertex_visit++;
    for (facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
    {
        if (facet->visible)
            continue;
        for (vertexp = qh_setelems<vertexT>(facet->vertices); (vertex = *vertexp++);)
        {
            if (vertex->visitid != qh_qh.vertex_visit)
            {
                vertex->visitid = qh_qh.vertex_visit;
                vertex->neighbors = qh_setnew(qh_qh.hull_dim);
            }
            qh_setappend(&vertex->neighbors, facet);
        }
    }
    qh_qh.VERTEXneighbors = True;
}
