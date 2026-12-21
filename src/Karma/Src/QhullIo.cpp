// qhull's output routines (io.c)

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "PCSort.h"
#include "Qhull.h"

static int qh_compare_facetarea(const void* p1, const void* p2);
static int qh_compare_facetmerge(const void* p1, const void* p2);
static int qh_compare_facetvisit(const void* p1, const void* p2);

// 0x001fab30
void qh_produce_output()
{
    int i, tempsize = qh_setsize((setT*)qhmem.tempstack), d_1;
    if (qh_qh.VORONOI)
    {
        qh_clearcenters(qh_ASvoronoi);
        qh_vertexneighbors();
    }
    if (qh_qh.GETarea)
        qh_getarea(qh_qh.facet_list);
    qh_findgood_all(qh_qh.facet_list);
    if (qh_qh.KEEParea || qh_qh.KEEPmerge || qh_qh.KEEPminArea < REALmax / 2)
        qh_markkeep(qh_qh.facet_list);
    if (qh_qh.PRINTsummary)
        qh_printsummary(qh_qh.ferr);
    else if (qh_qh.PRINTout[0] == qh_PRINTnone)
        qh_printsummary(qh_qh.fout);
    for (i = 0; i < qh_PRINTEND; i++)
        qh_printfacets(qh_qh.fout, qh_qh.PRINTout[i], qh_qh.facet_list, nullptr, !qh_ALL);
    qh_allstatistics();
    if (qh_qh.PRINTprecision && !qh_qh.MERGING && (qh_qh.JOGGLEmax > REALmax / 2 || qh_qh.RERUN))
        qh_printstats(qh_qh.ferr, qhstat.precision, nullptr);
    if (qh_qh.VERIFYoutput && (zval_(Zridge) > 0 || zval_(Zridgemid) > 0))
        qh_printstats(qh_qh.ferr, qhstat.vridges, nullptr);
    if (qh_qh.PRINTstatistics)
    {
        qh_collectstatistics();
        qh_printstatistics(qh_qh.ferr, "");
        qh_memstatistics(qh_qh.ferr);
        d_1 = sizeof(setT) + (qh_qh.hull_dim - 1) * SETelemsize;
        fprintf(qh_qh.ferr,
                "    size in bytes: hashentry %d merge %d ridge %d vertex %d facet %d\n         normal %d ridge vertices %d facet vertices or "
                "neighbors %d\n",
                12, (int)sizeof(mergeT), (int)sizeof(ridgeT), (int)sizeof(vertexT), (int)sizeof(facetT), qh_qh.normal_size, d_1, d_1 + SETelemsize);
    }
    if (qh_setsize((setT*)qhmem.tempstack) != tempsize)
    {
        fprintf(qh_qh.ferr, "qhull internal error (qh_produce_output): temporary sets not empty (%d)\n", qh_setsize((setT*)qhmem.tempstack));
        qh_errexit(qh_ERRqhull, nullptr, nullptr);
    }
}

// 0x001f3c40
static int qh_compare_facetarea(const void* p1, const void* p2)
{
    facetT *a = *((facetT**)p1), *b = *((facetT**)p2);
    if (!a->isarea)
        return -1;
    if (!b->isarea)
        return 1;
    if (a->f.area > b->f.area)
        return 1;
    else if (a->f.area == b->f.area)
        return 0;
    return -1;
}

// 0x001f3c90
static int qh_compare_facetmerge(const void* p1, const void* p2)
{
    facetT *a = *((facetT**)p1), *b = *((facetT**)p2);
    return (a->nummerge - b->nummerge);
}

// 0x001f3cb0
static int qh_compare_facetvisit(const void* p1, const void* p2)
{
    facetT *a = *((facetT**)p1), *b = *((facetT**)p2);
    int i, j;
    if (!(i = a->visitid))
        i = -a->id;
    if (!(j = b->visitid))
        j = -b->id;
    return (i - j);
}

// 0x001f5cd0
void qh_countfacets(facetT* facetlist, setT* facets, boolT printall, int* numfacetsp, int* numsimplicialp, int* totneighborsp, int* numridgesp,
                    int* numcoplanarsp)
{
    facetT *facet, **facetp;
    int numfacets = 0, numsimplicial = 0, numridges = 0, totneighbors = 0, numcoplanars = 0;
    for (facet = facetlist; facet && facet->next; facet = facet->next)
    {
        if ((facet->visible && qh_qh.NEWfacets) || (!printall && qh_skipfacet(facet)))
            facet->visitid = 0;
        else
        {
            facet->visitid = ++numfacets;
            totneighbors += qh_setsize(facet->neighbors);
            if (facet->simplicial)
                numsimplicial++;
            else
                numridges += qh_setsize(facet->ridges);
            if (facet->coplanarset)
                numcoplanars += qh_setsize(facet->coplanarset);
        }
    }
    for (facetp = qh_setelems<facetT>(facets); (facet = *facetp++);)
    {
        if ((facet->visible && qh_qh.NEWfacets) || (!printall && qh_skipfacet(facet)))
            facet->visitid = 0;
        else
        {
            facet->visitid = ++numfacets;
            totneighbors += qh_setsize(facet->neighbors);
            if (facet->simplicial)
                numsimplicial++;
            else
                numridges += qh_setsize(facet->ridges);
            if (facet->coplanarset)
                numcoplanars += qh_setsize(facet->coplanarset);
        }
    }
    qh_qh.visit_id += numfacets + 1;
    *numfacetsp = numfacets;
    *numsimplicialp = numsimplicial;
    *totneighborsp = totneighbors;
    *numridgesp = numridges;
    *numcoplanarsp = numcoplanars;
}

// 0x001f3ce0
pointT* qh_detvnorm(vertexT* vertex, vertexT* vertexA, setT* centers, realT* offsetp)
{
    facetT *facet, **facetp;
    int i, k, pointid, pointidA, point_i, point_n;
    setT* simplex = nullptr;
    pointT *point, **pointp, *point0, *midpoint, *normal, *inpoint;
    coordT *coord, *gmcoord, *normalp;
    setT* points = qh_settemp(qh_qh.TEMPsize);
    boolT nearzero = False;
    boolT unbounded = False;
    int numcenters = 0;
    int dim = qh_qh.hull_dim - 1;
    realT dist, offset, angle, zero = 0.0;
    midpoint = qh_qh.gm_matrix + qh_qh.hull_dim * qh_qh.hull_dim;
    for (k = 0; k < dim; k++)
        midpoint[k] = (vertex->point[k] + vertexA->point[k]) / 2;
    for (facetp = qh_setelems<facetT>(centers); (facet = *facetp++);)
    {
        numcenters++;
        if (!facet->visitid)
            unbounded = True;
        else
        {
            if (!facet->center)
                facet->center = qh_facetcenter(facet->vertices);
            qh_setappend(&points, facet->center);
        }
    }
    if (numcenters > dim)
    {
        simplex = qh_settemp(qh_qh.TEMPsize);
        qh_setappend(&simplex, vertex->point);
        if (unbounded)
            qh_setappend(&simplex, midpoint);
        qh_maxsimplex(dim, points, nullptr, 0, &simplex);
        qh_setdelnth(simplex, 0);
    }
    else if (numcenters == dim)
    {
        if (unbounded)
            qh_setappend(&points, midpoint);
        simplex = points;
    }
    else
    {
        fprintf(qh_qh.ferr, "qh_detvnorm: too few points (%d) to compute separating plane\n", numcenters);
        qh_errexit(qh_ERRqhull, nullptr, nullptr);
    }
    i = 0;
    gmcoord = qh_qh.gm_matrix;
    point0 = SETfirst_<pointT>(simplex);
    for (pointp = qh_setelems<pointT>(simplex); (point = *pointp++);)
    {
        if (qh_qh.IStracing >= 4)
            qh_printmatrix(qh_qh.ferr, "qh_detvnorm: Voronoi vertex or midpoint", &point, 1, dim);
        if (point != point0)
        {
            qh_qh.gm_row[i++] = gmcoord;
            coord = point0;
            for (k = dim; k--;)
                *(gmcoord++) = *point++ - *coord++;
        }
    }
    qh_qh.gm_row[i] = gmcoord;
    normal = gmcoord;
    qh_sethyperplane_gauss(dim, qh_qh.gm_row, point0, True, normal, &offset, &nearzero);
    if (qh_qh.GOODvertexp == vertexA->point)
        inpoint = vertexA->point;
    else
        inpoint = vertex->point;
    zinc_(Zdistio);
    dist = qh_distnorm(dim, inpoint, normal, &offset);
    if (dist > 0)
    {
        offset = -offset;
        normalp = normal;
        for (k = dim; k--;)
        {
            *normalp = -(*normalp);
            normalp++;
        }
    }
    if (qh_qh.VERIFYoutput || qh_qh.PRINTstatistics)
    {
        pointid = qh_pointid(vertex->point);
        pointidA = qh_pointid(vertexA->point);
        if (!unbounded)
        {
            zinc_(Zdiststat);
            dist = qh_distnorm(dim, midpoint, normal, &offset);
            if (dist < 0)
                dist = -dist;
            zinc_(Zridgemid);
            wmax_(Wridgemidmax, dist);
            wadd_(Wridgemid, dist);
            if (qh_qh.IStracing >= 4)
                fprintf(qh_qh.ferr, "qh_detvnorm: points %d %d midpoint dist %2.2g\n", pointid, pointidA, dist);
            for (k = 0; k < dim; k++)
                midpoint[k] = vertexA->point[k] - vertex->point[k];
            qh_normalize(midpoint, dim, False);
            angle = qh_distnorm(dim, midpoint, normal, &zero);
            if (angle < 0.0)
                angle = angle + 1.0;
            else
                angle = angle - 1.0;
            if (angle < 0.0)
                angle -= angle;
            if (qh_qh.IStracing >= 4)
                fprintf(qh_qh.ferr, "qh_detvnorm: points %d %d angle %2.2g nearzero %d\n", pointid, pointidA, angle, nearzero);
            if (nearzero)
            {
                zinc_(Zridge0);
                wmax_(Wridge0max, angle);
                wadd_(Wridge0, angle);
            }
            else
            {
                zinc_(Zridgeok);
                wmax_(Wridgeokmax, angle);
                wadd_(Wridgeok, angle);
            }
        }
        if (simplex != points)
        {
            if ((point = nullptr, points))
                for (point_i = 0, point = static_cast<pointT*>((points)->e[0].p), point_n = qh_setsize(points); point_i < point_n;
                     point = static_cast<pointT*>((points)->e[++point_i].p))
                {
                    if (!qh_setin(simplex, point))
                    {
                        facet = SETelem_<facetT>(centers, point_i);
                        zinc_(Zdiststat);
                        dist = qh_distnorm(dim, point, normal, &offset);
                        if (dist < 0)
                            dist = -dist;
                        zinc_(Zridge);
                        wmax_(Wridgemax, dist);
                        wadd_(Wridge, dist);
                        if (qh_qh.IStracing >= 4)
                            fprintf(qh_qh.ferr, "qh_detvnorm: points %d %d Voronoi vertex %d dist %2.2g\n", pointid, pointidA, facet->visitid, dist);
                    }
                }
        }
    }
    *offsetp = offset;
    if (simplex != points)
        qh_settempfree(&simplex);
    qh_settempfree(&points);
    return normal;
}

// 0x001f4460
setT* qh_detvridge(vertexT* vertex)
{
    setT* centers = qh_settemp(qh_qh.TEMPsize);
    facetT *neighbor, **neighborp;
    boolT firstinf = True;
    for (neighborp = qh_setelems<facetT>(vertex->neighbors); (neighbor = *neighborp++);)
    {
        if (neighbor->seen)
        {
            if (neighbor->visitid)
                qh_setappend(&centers, neighbor);
            else if (firstinf)
            {
                firstinf = False;
                qh_setappend(&centers, neighbor);
            }
        }
    }
    PCQsort(reinterpret_cast<facetT**>(&(centers)->e[0].p), qh_setsize(centers), sizeof(facetT*), qh_compare_facetvisit);
    return centers;
}

// 0x001f4500
setT* qh_detvridge3(vertexT* atvertex, vertexT* vertex)
{
    setT* centers = qh_settemp(qh_qh.TEMPsize);
    facetT *neighbor, **neighborp, *facet = nullptr;
    boolT firstinf = True;
    for (neighborp = qh_setelems<facetT>(atvertex->neighbors); (neighbor = *neighborp++);)
        neighbor->seen2 = False;
    for (neighborp = qh_setelems<facetT>(vertex->neighbors); (neighbor = *neighborp++);)
    {
        if (!neighbor->seen2)
        {
            facet = neighbor;
            break;
        }
    }
    while (facet)
    {
        facet->seen2 = True;
        if (neighbor->seen)
        {
            if (facet->visitid)
                qh_setappend(&centers, facet);
            else if (firstinf)
            {
                firstinf = False;
                qh_setappend(&centers, facet);
            }
        }
        for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
        {
            if (!neighbor->seen2)
            {
                if (qh_setin(vertex->neighbors, neighbor))
                    break;
                else
                    neighbor->seen2 = True;
            }
        }
        facet = neighbor;
    }
    if (qh_qh.CHECKfrequently)
    {
        for (neighborp = qh_setelems<facetT>(vertex->neighbors); (neighbor = *neighborp++);)
        {
            if (!neighbor->seen2)
            {
                fprintf(stderr, "qh_detvridge3: neigbors of vertex p%d are not connected at facet %d\n", qh_pointid(vertex->point), neighbor->id);
                qh_errexit(qh_ERRqhull, neighbor, nullptr);
            }
        }
    }
    for (neighborp = qh_setelems<facetT>(atvertex->neighbors); (neighbor = *neighborp++);)
        neighbor->seen2 = True;
    return centers;
}

// 0x001f46a0
int qh_eachvoronoi(FILE* fp, printvridgeT printvridge, vertexT* atvertex, boolT visitall, qh_RIDGE innerouter, boolT inorder)
{
    boolT unbounded;
    int count;
    facetT *neighbor, **neighborp, *neighborA, **neighborAp;
    setT* centers;
    vertexT *vertex, **vertexp;
    boolT firstinf;
    unsigned int numfacets = (unsigned int)qh_qh.num_facets;
    int totridges = 0;
    qh_qh.vertex_visit++;
    atvertex->seen = True;
    if (visitall)
    {
        for (vertex = qh_qh.vertex_list; vertex && vertex->next; vertex = vertex->next)
            vertex->seen = False;
    }
    for (neighborp = qh_setelems<facetT>(atvertex->neighbors); (neighbor = *neighborp++);)
    {
        if (neighbor->visitid < numfacets)
            neighbor->seen = True;
    }
    for (neighborp = qh_setelems<facetT>(atvertex->neighbors); (neighbor = *neighborp++);)
    {
        if (neighbor->seen)
        {
            for (vertexp = qh_setelems<vertexT>(neighbor->vertices); (vertex = *vertexp++);)
            {
                if (vertex->visitid != qh_qh.vertex_visit && !vertex->seen)
                {
                    vertex->visitid = qh_qh.vertex_visit;
                    count = 0;
                    firstinf = True;
                    for (neighborAp = qh_setelems<facetT>(vertex->neighbors); (neighborA = *neighborAp++);)
                    {
                        if (neighborA->seen)
                        {
                            if (neighborA->visitid)
                                count++;
                            else if (firstinf)
                            {
                                count++;
                                firstinf = False;
                            }
                        }
                    }
                    if (count >= qh_qh.hull_dim - 1)
                    {
                        if (firstinf)
                        {
                            if (innerouter == qh_RIDGEouter)
                                continue;
                            unbounded = False;
                        }
                        else
                        {
                            if (innerouter == qh_RIDGEinner)
                                continue;
                            unbounded = True;
                        }
                        totridges++;
                        if (qh_qh.IStracing >= 4)
                            fprintf(qh_qh.ferr, "qh_eachvoronoi: Voronoi ridge of %d vertices between sites %d and %d\n", count,
                                    qh_pointid(atvertex->point), qh_pointid(vertex->point));
                        if (printvridge)
                        {
                            if (inorder && qh_qh.hull_dim == 3 + 1)
                                centers = qh_detvridge3(atvertex, vertex);
                            else
                                centers = qh_detvridge(vertex);
                            (*printvridge)(fp, atvertex, vertex, centers, unbounded);
                            qh_settempfree(&centers);
                        }
                    }
                }
            }
        }
    }
    for (neighborp = qh_setelems<facetT>(atvertex->neighbors); (neighbor = *neighborp++);)
        neighbor->seen = False;
    return totridges;
}

// 0x001f48d0
void qh_facet2point(facetT* facet, pointT** point0, pointT** point1, realT* mindist)
{
    vertexT *vertex0, *vertex1;
    realT dist;
    if (facet->toporient ^ qh_ORIENTclock)
    {
        vertex0 = SETfirst_<vertexT>(facet->vertices);
        vertex1 = SETsecond_<vertexT>(facet->vertices);
    }
    else
    {
        vertex1 = SETfirst_<vertexT>(facet->vertices);
        vertex0 = SETsecond_<vertexT>(facet->vertices);
    }
    zadd_(Zdistio, 2);
    qh_distplane(vertex0->point, facet, &dist);
    *mindist = dist;
    *point0 = qh_projectpoint(vertex0->point, facet, dist);
    qh_distplane(vertex1->point, facet, &dist);
    minimize_(*mindist, dist);
    *point1 = qh_projectpoint(vertex1->point, facet, dist);
}

// 0x001f5e70
setT* qh_facetvertices(facetT* facetlist, setT* facets, boolT allfacets)
{
    setT* vertices;
    facetT *facet, **facetp;
    vertexT *vertex, **vertexp;
    qh_qh.vertex_visit++;
    if (facetlist == qh_qh.facet_list && allfacets && !facets)
    {
        vertices = qh_settemp(qh_qh.num_vertices);
        for (vertex = qh_qh.vertex_list; vertex && vertex->next; vertex = vertex->next)
        {
            vertex->visitid = qh_qh.vertex_visit;
            qh_setappend(&vertices, vertex);
        }
    }
    else
    {
        vertices = qh_settemp(qh_qh.TEMPsize);
        for (facet = facetlist; facet && facet->next; facet = facet->next)
        {
            if (!allfacets && qh_skipfacet(facet))
                continue;
            for (vertexp = qh_setelems<vertexT>(facet->vertices); (vertex = *vertexp++);)
            {
                if (vertex->visitid != qh_qh.vertex_visit)
                {
                    vertex->visitid = qh_qh.vertex_visit;
                    qh_setappend(&vertices, vertex);
                }
            }
        }
    }
    for (facetp = qh_setelems<facetT>(facets); (facet = *facetp++);)
    {
        if (!allfacets && qh_skipfacet(facet))
            continue;
        for (vertexp = qh_setelems<vertexT>(facet->vertices); (vertex = *vertexp++);)
        {
            if (vertex->visitid != qh_qh.vertex_visit)
            {
                vertex->visitid = qh_qh.vertex_visit;
                qh_setappend(&vertices, vertex);
            }
        }
    }
    return vertices;
}

// 0x001f4980
void qh_geomplanes(facetT* facet, realT* outerplane, realT* innerplane)
{
    realT radius;
    if (qh_qh.MERGING || qh_qh.JOGGLEmax < REALmax / 2)
    {
        qh_outerinner(facet, outerplane, innerplane);
        radius = qh_qh.PRINTradius;
        if (qh_qh.JOGGLEmax < REALmax / 2)
            radius -= qh_qh.JOGGLEmax * sqrt(qh_qh.hull_dim);
        *outerplane += radius;
        *innerplane -= radius;
        if (qh_qh.PRINTcoplanar || qh_qh.PRINTspheres)
        {
            *outerplane += qh_qh.MAXabs_coord * qh_GEOMepsilon;
            *innerplane -= qh_qh.MAXabs_coord * qh_GEOMepsilon;
        }
    }
    else
        *innerplane = *outerplane = 0;
}

// 0x001f4a40
void qh_markkeep(facetT* facetlist)
{
    facetT *facet, **facetp;
    setT* facets = qh_settemp(qh_qh.num_facets);
    int size, count;
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_markkeep: only keep %d largest and/or %d most merged facets and/or min area %.2g\n", qh_qh.KEEParea, qh_qh.KEEPmerge,
                qh_qh.KEEPminArea);
    for (facet = facetlist; facet && facet->next; facet = facet->next)
    {
        if (!facet->visible && facet->good)
            qh_setappend(&facets, facet);
    }
    size = qh_setsize(facets);
    if (qh_qh.KEEParea)
    {
        PCQsort(reinterpret_cast<facetT**>(&(facets)->e[0].p), size, sizeof(facetT*), qh_compare_facetarea);
        if ((count = size - qh_qh.KEEParea) > 0)
        {
            for (facetp = qh_setelems<facetT>(facets); (facet = *facetp++);)
            {
                facet->good = False;
                if (--count == 0)
                    break;
            }
        }
    }
    if (qh_qh.KEEPmerge)
    {
        PCQsort(reinterpret_cast<facetT**>(&(facets)->e[0].p), size, sizeof(facetT*), qh_compare_facetmerge);
        if ((count = size - qh_qh.KEEPmerge) > 0)
        {
            for (facetp = qh_setelems<facetT>(facets); (facet = *facetp++);)
            {
                facet->good = False;
                if (--count == 0)
                    break;
            }
        }
    }
    if (qh_qh.KEEPminArea < REALmax / 2)
    {
        for (facetp = qh_setelems<facetT>(facets); (facet = *facetp++);)
        {
            if (!facet->isarea || facet->f.area < qh_qh.KEEPminArea)
                facet->good = False;
        }
    }
    qh_settempfree(&facets);
    count = 0;
    for (facet = facetlist; facet && facet->next; facet = facet->next)
    {
        if (facet->good)
            count++;
    }
    qh_qh.num_good = count;
}

// 0x001f5fe0
setT* qh_markvoronoi(facetT* facetlist, setT* facets, boolT printall, boolT* islowerp, int* numcentersp)
{
    int numcenters = 0;
    facetT *facet, **facetp;
    setT* vertices;
    boolT islower = False;
    qh_qh.printoutnum++;
    qh_clearcenters(qh_ASvoronoi);
    qh_vertexneighbors();
    vertices = qh_pointvertex();
    if (qh_qh.ATinfinity)
        (vertices)->e[qh_qh.num_points - 1].p = nullptr;
    qh_qh.visit_id++;
    maximize_(qh_qh.visit_id, (unsigned)qh_qh.num_facets);
    for (facet = facetlist; facet && facet->next; facet = facet->next)
    {
        if (printall || !qh_skipfacet(facet))
        {
            if (!facet->upperdelaunay)
            {
                islower = True;
                break;
            }
        }
    }
    for (facetp = qh_setelems<facetT>(facets); (facet = *facetp++);)
    {
        if (printall || !qh_skipfacet(facet))
        {
            if (!facet->upperdelaunay)
            {
                islower = True;
                break;
            }
        }
    }
    for (facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
    {
        if (facet->normal && (facet->upperdelaunay == islower))
            facet->visitid = 0;
        else
            facet->visitid = qh_qh.visit_id;
        facet->seen = False;
        facet->seen2 = True;
    }
    numcenters++;
    for (facet = facetlist; facet && facet->next; facet = facet->next)
    {
        if (printall || !qh_skipfacet(facet))
            facet->visitid = numcenters++;
    }
    for (facetp = qh_setelems<facetT>(facets); (facet = *facetp++);)
    {
        if (printall || !qh_skipfacet(facet))
            facet->visitid = numcenters++;
    }
    *islowerp = islower;
    *numcentersp = numcenters;
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_markvoronoi: islower %d numcenters %d\n", islower, numcenters);
    return vertices;
}

// 0x001f4c20
void qh_order_vertexneighbors(vertexT* vertex)
{
    setT* newset;
    facetT *facet, *neighbor, **neighborp;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_order_vertexneighbors: order neighbors of v%d for 3-d\n", vertex->id);
    newset = qh_settemp(qh_setsize(vertex->neighbors));
    facet = (facetT*)qh_setdellast(vertex->neighbors);
    qh_setappend(&newset, facet);
    while (qh_setsize(vertex->neighbors))
    {
        for (neighborp = qh_setelems<facetT>(vertex->neighbors); (neighbor = *neighborp++);)
        {
            if (qh_setin(facet->neighbors, neighbor))
            {
                qh_setdel(vertex->neighbors, neighbor);
                qh_setappend(&newset, neighbor);
                facet = neighbor;
                break;
            }
        }
        if (!neighbor)
        {
            fprintf(qh_qh.ferr, "qhull internal error (qh_order_vertexneighbors): no neighbor of v%d for f%d\n", vertex->id, facet->id);
            qh_errexit(qh_ERRqhull, facet, nullptr);
        }
    }
    qh_setfree(&vertex->neighbors);
    qh_settemppop();
    vertex->neighbors = newset;
}

// 0x001f9db0
void qh_printafacet(FILE* fp, int format, facetT* facet, boolT printall)
{
    realT color[4], offset, dist, outerplane, innerplane;
    boolT zerodiv;
    coordT *point, *normp, *coordp, **pointp, *feasiblep;
    int k;
    vertexT *vertex, **vertexp;
    facetT *neighbor, **neighborp;
    if (!printall && qh_skipfacet(facet))
        return;
    if (facet->visible && qh_qh.NEWfacets && format != qh_PRINTfacets)
        return;
    qh_qh.printoutnum++;
    switch (format)
    {
    case qh_PRINTarea:
        if (facet->isarea)
        {
            fprintf(fp, qh_REAL_1, facet->f.area);
            fprintf(fp, "\n");
        }
        else
            fprintf(fp, "0\n");
        break;
    case qh_PRINTcoplanars:
        fprintf(fp, "%d", qh_setsize(facet->coplanarset));
        for (pointp = qh_setelems<pointT>(facet->coplanarset); (point = *pointp++);)
            fprintf(fp, " %d", qh_pointid(point));
        fprintf(fp, "\n");
        break;
    case qh_PRINTcentrums:
        qh_printcenter(fp, format, nullptr, facet);
        break;
    case qh_PRINTfacets:
        qh_printfacet(fp, facet);
        break;
    case qh_PRINTfacets_xridge:
        qh_printfacetheader(fp, facet);
        break;
    case qh_PRINTgeom:
        if (!facet->normal)
            break;
        for (k = qh_qh.hull_dim; k--;)
        {
            color[k] = (facet->normal[k] + 1.0) / 2.0;
            maximize_(color[k], -1.0);
            minimize_(color[k], +1.0);
        }
        qh_projectdim3(color, color);
        if (qh_qh.PRINTdim != qh_qh.hull_dim)
            qh_normalize2(color, 3, True, nullptr, nullptr);
        if (qh_qh.hull_dim <= 2)
            qh_printfacet2geom(fp, facet, color);
        else if (qh_qh.hull_dim == 3)
        {
            if (facet->simplicial)
                qh_printfacet3geom_simplicial(fp, facet, color);
            else
                qh_printfacet3geom_nonsimplicial(fp, facet, color);
        }
        else
        {
            if (facet->simplicial)
                qh_printfacet4geom_simplicial(fp, facet, color);
            else
                qh_printfacet4geom_nonsimplicial(fp, facet, color);
        }
        break;
    case qh_PRINTids:
        fprintf(fp, "%d\n", facet->id);
        break;
    case qh_PRINTincidences:
    case qh_PRINToff:
    case qh_PRINTtriangles:
        if (qh_qh.hull_dim == 3 && format != qh_PRINTtriangles)
            qh_printfacet3vertex(fp, facet, format);
        else if (facet->simplicial || qh_qh.hull_dim == 2 || format == qh_PRINToff)
            qh_printfacetNvertex_simplicial(fp, facet, format);
        else
            qh_printfacetNvertex_nonsimplicial(fp, facet, qh_qh.printoutvar++, format);
        break;
    case qh_PRINTinner:
        qh_outerinner(facet, nullptr, &innerplane);
        offset = facet->offset - innerplane;
        goto LABELprintnorm;
        break;
    case qh_PRINTmerges:
        fprintf(fp, "%d\n", facet->nummerge);
        break;
    case qh_PRINTnormals:
        offset = facet->offset;
        goto LABELprintnorm;
        break;
    case qh_PRINTouter:
        qh_outerinner(facet, &outerplane, nullptr);
        offset = facet->offset - outerplane;
    LABELprintnorm:
        if (!facet->normal)
        {
            fprintf(fp, "no normal for facet f%d\n", facet->id);
            break;
        }
        if (qh_qh.CDDoutput)
            fprintf(fp, qh_REAL_1, -offset);
        for (k = 0; k < qh_qh.hull_dim; k++)
            fprintf(fp, qh_REAL_1, facet->normal[k]);
        if (!qh_qh.CDDoutput)
            fprintf(fp, qh_REAL_1, offset);
        fprintf(fp, "\n");
        break;
    case qh_PRINTmathematica:
        if (qh_qh.hull_dim == 2)
            qh_printfacet2math(fp, facet, qh_qh.printoutvar++);
        else
            qh_printfacet3math(fp, facet, qh_qh.printoutvar++);
        break;
    case qh_PRINTneighbors:
        fprintf(fp, "%d", qh_setsize(facet->neighbors));
        for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
            fprintf(fp, " %d", neighbor->visitid ? neighbor->visitid - 1 : -neighbor->id);
        fprintf(fp, "\n");
        break;
    case qh_PRINTpointintersect:
        if (!qh_qh.feasible_point)
        {
            fprintf(fp, "qhull input error (qh_printafacet): option 'Fp' needs qh feasible_point\n");
            qh_errexit(qh_ERRinput, nullptr, nullptr);
        }
        if (facet->offset > 0)
            goto LABELprintinfinite;
        point = coordp = (coordT*)qh_memalloc(qh_qh.normal_size);
        normp = facet->normal;
        feasiblep = qh_qh.feasible_point;
        if (facet->offset < -qh_qh.MINdenom)
        {
            for (k = qh_qh.hull_dim; k--;)
                *(coordp++) = (*(normp++) / -facet->offset) + *(feasiblep++);
        }
        else
        {
            for (k = qh_qh.hull_dim; k--;)
            {
                *(coordp++) = qh_divzero(*(normp++), facet->offset, qh_qh.MINdenom_1, &zerodiv) + *(feasiblep++);
                if (zerodiv)
                {
                    qh_memfree(point, qh_qh.normal_size);
                    goto LABELprintinfinite;
                }
            }
        }
        qh_printpoint(fp, nullptr, point);
        qh_memfree(point, qh_qh.normal_size);
        break;
    LABELprintinfinite:
        for (k = qh_qh.hull_dim; k--;)
            fprintf(fp, qh_REAL_1, qh_INFINITE);
        fprintf(fp, "\n");
        break;
    case qh_PRINTpointnearest:
        for (pointp = qh_setelems<pointT>(facet->coplanarset); (point = *pointp++);)
        {
            int id, id2;
            vertex = qh_nearvertex(facet, point, &dist);
            id = qh_pointid(vertex->point);
            id2 = qh_pointid(point);
            fprintf(fp, "%d %d %d " qh_REAL_1 "\n", id, id2, facet->id, dist);
        }
        break;
    case qh_PRINTpoints:
        if (qh_qh.CDDoutput)
            fprintf(fp, "1 ");
        qh_printcenter(fp, format, nullptr, facet);
        break;
    case qh_PRINTvertices:
        fprintf(fp, "%d", qh_setsize(facet->vertices));
        for (vertexp = qh_setelems<vertexT>(facet->vertices); (vertex = *vertexp++);)
            fprintf(fp, " %d", qh_pointid(vertex->point));
        fprintf(fp, "\n");
        break;
    }
}

// 0x001f90b0
void qh_printbegin(FILE* fp, int format, facetT* facetlist, setT* facets, boolT printall)
{
    int numfacets, numsimplicial, numridges, totneighbors, numcoplanars;
    int i, num;
    facetT *facet, **facetp;
    vertexT *vertex, **vertexp;
    setT* vertices;
    pointT *point, **pointp, *pointtemp;
    qh_qh.printoutnum = 0;
    qh_countfacets(facetlist, facets, printall, &numfacets, &numsimplicial, &totneighbors, &numridges, &numcoplanars);
    switch (format)
    {
    case qh_PRINTnone:
        break;
    case qh_PRINTarea:
        fprintf(fp, "%d\n", numfacets);
        break;
    case qh_PRINTcoplanars:
        fprintf(fp, "%d\n", numfacets);
        break;
    case qh_PRINTcentrums:
        if (qh_qh.CENTERtype == qh_ASnone)
            qh_clearcenters(qh_AScentrum);
        fprintf(fp, "%d\n%d\n", qh_qh.hull_dim, numfacets);
        break;
    case qh_PRINTfacets:
    case qh_PRINTfacets_xridge:
        if (facetlist)
            qh_printvertexlist(fp, "Vertices and facets:\n", facetlist, facets, printall);
        break;
    case qh_PRINTgeom:
        if (qh_qh.hull_dim > 4)
            goto LABELnoformat;
        if (qh_qh.VORONOI && qh_qh.hull_dim > 3)
            goto LABELnoformat;
        if (qh_qh.hull_dim == 2 && (qh_qh.PRINTridges || qh_qh.DOintersections))
            fprintf(qh_qh.ferr, "qhull warning: output for ridges and intersections not implemented in 2-d\n");
        if (qh_qh.hull_dim == 4 && (qh_qh.PRINTinner || qh_qh.PRINTouter || (qh_qh.PRINTdim == 4 && qh_qh.PRINTcentrums)))
            fprintf(qh_qh.ferr, "qhull warning: output for outer/inner planes and centrums not implemented in 4-d\n");
        if (qh_qh.PRINTdim == 4 && (qh_qh.PRINTspheres))
            fprintf(qh_qh.ferr, "qhull warning: output for vertices not implemented in 4-d\n");
        if (qh_qh.PRINTdim == 4 && qh_qh.DOintersections && qh_qh.PRINTnoplanes)
            fprintf(qh_qh.ferr, "qhull warning: 'Gnh' generates no output in 4-d\n");
        if (qh_qh.PRINTdim == 2)
        {
            fprintf(fp, "{appearance {linewidth 3} LIST # %s | %s\n", qh_qh.rbox_command, qh_qh.qhull_command);
        }
        else if (qh_qh.PRINTdim == 3)
        {
            fprintf(fp, "{appearance {+edge -evert linewidth 2} LIST # %s | %s\n", qh_qh.rbox_command, qh_qh.qhull_command);
        }
        else if (qh_qh.PRINTdim == 4)
        {
            qh_qh.visit_id++;
            num = 0;
            for (facet = facetlist; facet && facet->next; facet = facet->next)
                qh_printend4geom(nullptr, facet, &num, printall);
            for (facetp = qh_setelems<facetT>(facets); (facet = *facetp++);)
                qh_printend4geom(nullptr, facet, &num, printall);
            qh_qh.ridgeoutnum = num;
            qh_qh.printoutvar = 0;
            fprintf(fp, "LIST # %s | %s\n", qh_qh.rbox_command, qh_qh.qhull_command);
        }
        if (qh_qh.PRINTdots)
        {
            qh_qh.printoutnum++;
            num = qh_qh.num_points + qh_setsize(qh_qh.other_points);
            if (qh_qh.DELAUNAY && qh_qh.ATinfinity)
                num--;
            if (qh_qh.PRINTdim == 4)
                fprintf(fp, "4VECT %d %d 1\n", num, num);
            else
                fprintf(fp, "VECT %d %d 1\n", num, num);
            for (i = num; i--;)
            {
                if (i % 20 == 0)
                    fprintf(fp, "\n");
                fprintf(fp, "1 ");
            }
            fprintf(fp, "# 1 point per line\n1 ");
            for (i = num - 1; i--;)
            {
                if (i % 20 == 0)
                    fprintf(fp, "\n");
                fprintf(fp, "0 ");
            }
            fprintf(fp, "# 1 color for all\n");
            for (point = qh_qh.first_point, pointtemp = qh_qh.first_point + qh_qh.num_points * qh_qh.hull_dim; point < pointtemp;
                 point += qh_qh.hull_dim)
            {
                if (!qh_qh.DELAUNAY || !qh_qh.ATinfinity || qh_pointid(point) != qh_qh.num_points - 1)
                {
                    if (qh_qh.PRINTdim == 4)
                        qh_printpoint(fp, nullptr, point);
                    else
                        qh_printpoint3(fp, point);
                }
            }
            for (pointp = qh_setelems<pointT>(qh_qh.other_points); (point = *pointp++);)
            {
                if (qh_qh.PRINTdim == 4)
                    qh_printpoint(fp, nullptr, point);
                else
                    qh_printpoint3(fp, point);
            }
            fprintf(fp, "0 1 1 1  # color of points\n");
        }
        if (qh_qh.PRINTdim == 4 && !qh_qh.PRINTnoplanes)
            fprintf(fp, "4OFF %d %d 1\n", 3 * qh_qh.ridgeoutnum, qh_qh.ridgeoutnum);
        qh_qh.PRINTcradius = 2 * qh_qh.DISTround;
        if (qh_qh.PREmerge)
        {
            maximize_(qh_qh.PRINTcradius, qh_qh.premerge_centrum + qh_qh.DISTround);
        }
        else if (qh_qh.POSTmerge)
            maximize_(qh_qh.PRINTcradius, qh_qh.postmerge_centrum + qh_qh.DISTround);
        qh_qh.PRINTradius = qh_qh.PRINTcradius;
        if (qh_qh.PRINTspheres + qh_qh.PRINTcoplanar)
            maximize_(qh_qh.PRINTradius, qh_qh.MAXabs_coord * qh_MINradius);
        if (qh_qh.premerge_cos < REALmax / 2)
        {
            maximize_(qh_qh.PRINTradius, (1 - qh_qh.premerge_cos) * qh_qh.MAXabs_coord);
        }
        else if (!qh_qh.PREmerge && qh_qh.POSTmerge && qh_qh.postmerge_cos < REALmax / 2)
        {
            maximize_(qh_qh.PRINTradius, (1 - qh_qh.postmerge_cos) * qh_qh.MAXabs_coord);
        }
        maximize_(qh_qh.PRINTradius, qh_qh.MINvisible);
        if (qh_qh.JOGGLEmax < REALmax / 2)
            qh_qh.PRINTradius += qh_qh.JOGGLEmax * sqrt(qh_qh.hull_dim);
        if (qh_qh.PRINTdim != 4 && (qh_qh.PRINTcoplanar || qh_qh.PRINTspheres || qh_qh.PRINTcentrums))
        {
            vertices = qh_facetvertices(facetlist, facets, printall);
            if (qh_qh.PRINTspheres && qh_qh.PRINTdim <= 3)
                qh_printspheres(fp, vertices, qh_qh.PRINTradius);
            if (qh_qh.PRINTcoplanar || qh_qh.PRINTcentrums)
            {
                qh_qh.firstcentrum = True;
                if (qh_qh.PRINTcoplanar && !qh_qh.PRINTspheres)
                {
                    for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
                        qh_printpointvect2(fp, vertex->point, nullptr, qh_qh.interior_point, qh_qh.PRINTradius);
                }
                for (facet = facetlist; facet && facet->next; facet = facet->next)
                {
                    if (!printall && qh_skipfacet(facet))
                        continue;
                    if (!facet->normal)
                        continue;
                    if (qh_qh.PRINTcentrums && qh_qh.PRINTdim <= 3)
                        qh_printcentrum(fp, facet, qh_qh.PRINTcradius);
                    if (!qh_qh.PRINTcoplanar)
                        continue;
                    for (pointp = qh_setelems<pointT>(facet->coplanarset); (point = *pointp++);)
                        qh_printpointvect2(fp, point, facet->normal, nullptr, qh_qh.PRINTradius);
                    for (pointp = qh_setelems<pointT>(facet->outsideset); (point = *pointp++);)
                        qh_printpointvect2(fp, point, facet->normal, nullptr, qh_qh.PRINTradius);
                }
                for (facetp = qh_setelems<facetT>(facets); (facet = *facetp++);)
                {
                    if (!printall && qh_skipfacet(facet))
                        continue;
                    if (!facet->normal)
                        continue;
                    if (qh_qh.PRINTcentrums && qh_qh.PRINTdim <= 3)
                        qh_printcentrum(fp, facet, qh_qh.PRINTcradius);
                    if (!qh_qh.PRINTcoplanar)
                        continue;
                    for (pointp = qh_setelems<pointT>(facet->coplanarset); (point = *pointp++);)
                        qh_printpointvect2(fp, point, facet->normal, nullptr, qh_qh.PRINTradius);
                    for (pointp = qh_setelems<pointT>(facet->outsideset); (point = *pointp++);)
                        qh_printpointvect2(fp, point, facet->normal, nullptr, qh_qh.PRINTradius);
                }
            }
            qh_settempfree(&vertices);
        }
        qh_qh.visit_id++;
        break;
    case qh_PRINTids:
        fprintf(fp, "%d\n", numfacets);
        break;
    case qh_PRINTincidences:
        if (qh_qh.VORONOI && qh_qh.PRINTprecision)
            fprintf(qh_qh.ferr, "qhull warning: writing Delaunay.  Use 'p' or 'o' for Voronoi centers\n");
        qh_qh.printoutvar = qh_qh.vertex_id;
        if (qh_qh.hull_dim <= 3)
            fprintf(fp, "%d\n", numfacets);
        else
            fprintf(fp, "%d\n", numsimplicial + numridges);
        break;
    case qh_PRINTinner:
    case qh_PRINTnormals:
    case qh_PRINTouter:
        if (qh_qh.CDDoutput)
            fprintf(fp, "%s | %s\nbegin\n    %d %d real\n", qh_qh.rbox_command, qh_qh.qhull_command, numfacets, qh_qh.hull_dim + 1);
        else
            fprintf(fp, "%d\n%d\n", qh_qh.hull_dim + 1, numfacets);
        break;
    case qh_PRINTmathematica:
        if (qh_qh.hull_dim > 3)
            goto LABELnoformat;
        if (qh_qh.VORONOI)
            fprintf(qh_qh.ferr, "qhull warning: output is the Delaunay triangulation\n");
        fprintf(fp, "{\n");
        qh_qh.printoutvar = 0;
        break;
    case qh_PRINTmerges:
        fprintf(fp, "%d\n", numfacets);
        break;
    case qh_PRINTpointintersect:
        fprintf(fp, "%d\n%d\n", qh_qh.hull_dim, numfacets);
        break;
    case qh_PRINTneighbors:
        fprintf(fp, "%d\n", numfacets);
        break;
    case qh_PRINToff:
    case qh_PRINTtriangles:
        if (qh_qh.VORONOI)
            goto LABELnoformat;
        num = qh_qh.hull_dim;
        if (format == qh_PRINToff || qh_qh.hull_dim == 2)
            fprintf(fp, "%d\n%d %d %d\n", num, qh_qh.num_points + qh_setsize(qh_qh.other_points), numfacets, totneighbors / 2);
        else
        {
            qh_qh.printoutvar = qh_qh.num_points + qh_setsize(qh_qh.other_points);
            if (qh_qh.DELAUNAY)
                num--;
            fprintf(fp, "%d\n%d %d %d\n", num, qh_qh.printoutvar + numfacets - numsimplicial, numsimplicial + numridges, totneighbors / 2);
        }
        for (point = qh_qh.first_point, pointtemp = qh_qh.first_point + qh_qh.num_points * qh_qh.hull_dim; point < pointtemp; point += qh_qh.hull_dim)
            qh_printpointid(qh_qh.fout, nullptr, num, point, -1);
        for (pointp = qh_setelems<pointT>(qh_qh.other_points); (point = *pointp++);)
            qh_printpointid(qh_qh.fout, nullptr, num, point, -1);
        if (format == qh_PRINTtriangles && qh_qh.hull_dim > 2)
        {
            for (facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
            {
                if (!facet->simplicial && facet->visitid)
                    qh_printcenter(qh_qh.fout, format, nullptr, facet);
            }
        }
        break;
    case qh_PRINTpointnearest:
        fprintf(fp, "%d\n", numcoplanars);
        break;
    case qh_PRINTpoints:
        if (!qh_qh.VORONOI)
            goto LABELnoformat;
        if (qh_qh.CDDoutput)
            fprintf(fp, "%s | %s\nbegin\n%d %d real\n", qh_qh.rbox_command, qh_qh.qhull_command, numfacets, qh_qh.hull_dim);
        else
            fprintf(fp, "%d\n%d\n", qh_qh.hull_dim - 1, numfacets);
        break;
    case qh_PRINTvertices:
        fprintf(fp, "%d\n", numfacets);
        break;
    case qh_PRINTsummary:
    default:
    LABELnoformat:
        fprintf(qh_qh.ferr, "qhull internal error (qh_printbegin): can not use this format for dimension %d\n", qh_qh.hull_dim);
        qh_errexit(qh_ERRqhull, nullptr, nullptr);
    }
}

// 0x001f4d40
void qh_printcenter(FILE* fp, int format, const char* string, facetT* facet)
{
    int k, num;
    if (qh_qh.CENTERtype != qh_ASvoronoi && qh_qh.CENTERtype != qh_AScentrum)
        return;
    if (string)
        fprintf(fp, string, facet->id);
    if (qh_qh.CENTERtype == qh_ASvoronoi)
    {
        num = qh_qh.hull_dim - 1;
        if (!facet->normal || !facet->upperdelaunay || !qh_qh.ATinfinity)
        {
            if (!facet->center)
                facet->center = qh_facetcenter(facet->vertices);
            for (k = 0; k < num; k++)
                fprintf(fp, qh_REAL_1, facet->center[k]);
        }
        else
        {
            for (k = 0; k < num; k++)
                fprintf(fp, qh_REAL_1, qh_INFINITE);
        }
    }
    else
    {
        num = qh_qh.hull_dim;
        if (format == qh_PRINTtriangles && qh_qh.DELAUNAY)
            num--;
        if (!facet->center)
            facet->center = qh_getcentrum(facet);
        for (k = 0; k < num; k++)
            fprintf(fp, qh_REAL_1, facet->center[k]);
    }
    if (format == qh_PRINTgeom && num == 2)
        fprintf(fp, " 0\n");
    else
        fprintf(fp, "\n");
}

// 0x001f7a30
void qh_printcentrum(FILE* fp, facetT* facet, realT radius)
{
    pointT *centrum, *projpt;
    boolT tempcentrum = False;
    realT xaxis[4], yaxis[4], normal[4], dist;
    realT green[3] = {0, 1, 0};
    vertexT* apex;
    int k;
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
    fprintf(fp, "{appearance {-normal -edge normscale 0} ");
    if (qh_qh.firstcentrum)
    {
        qh_qh.firstcentrum = False;
        fprintf(fp,
                "{INST geom { define centrum CQUAD  # f%d\n-0.3 -0.3 0.0001     0 0 1 1\n 0.3 -0.3 0.0001     0 0 1 1\n 0.3  0.3 0.0001     0 0 1 "
                "1\n-0.3  0.3 0.0001     0 0 1 1 } transform { \n",
                facet->id);
    }
    else
        fprintf(fp, "{INST geom { : centrum } transform { # f%d\n", facet->id);
    apex = SETfirst_<vertexT>(facet->vertices);
    qh_distplane(apex->point, facet, &dist);
    projpt = qh_projectpoint(apex->point, facet, dist);
    for (k = qh_qh.hull_dim; k--;)
    {
        xaxis[k] = projpt[k] - centrum[k];
        normal[k] = facet->normal[k];
    }
    if (qh_qh.hull_dim == 2)
    {
        xaxis[2] = 0;
        normal[2] = 0;
    }
    else if (qh_qh.hull_dim == 4)
    {
        qh_projectdim3(xaxis, xaxis);
        qh_projectdim3(normal, normal);
        qh_normalize2(normal, qh_qh.PRINTdim, True, nullptr, nullptr);
    }
    qh_crossproduct(3, xaxis, normal, yaxis);
    fprintf(fp, "%8.4g %8.4g %8.4g 0\n", xaxis[0], xaxis[1], xaxis[2]);
    fprintf(fp, "%8.4g %8.4g %8.4g 0\n", yaxis[0], yaxis[1], yaxis[2]);
    fprintf(fp, "%8.4g %8.4g %8.4g 0\n", normal[0], normal[1], normal[2]);
    qh_printpoint3(fp, centrum);
    fprintf(fp, "1 }}}\n");
    qh_memfree(projpt, qh_qh.normal_size);
    qh_printpointvect(fp, centrum, facet->normal, nullptr, radius, green);
    if (tempcentrum)
        qh_memfree(centrum, qh_qh.normal_size);
}

// 0x001f7ca0
void qh_printend(FILE* fp, int format, facetT* facetlist, setT* facets, boolT printall)
{
    int num;
    facetT *facet, **facetp;
    if (!qh_qh.printoutnum)
        fprintf(qh_qh.ferr, "qhull warning: no facets printed\n");
    switch (format)
    {
    case qh_PRINTgeom:
        if (qh_qh.hull_dim == 4 && qh_qh.DROPdim < 0 && !qh_qh.PRINTnoplanes)
        {
            qh_qh.visit_id++;
            num = 0;
            for (facet = facetlist; facet && facet->next; facet = facet->next)
                qh_printend4geom(fp, facet, &num, printall);
            for (facetp = qh_setelems<facetT>(facets); (facet = *facetp++);)
                qh_printend4geom(fp, facet, &num, printall);
            if (num != qh_qh.ridgeoutnum || qh_qh.printoutvar != qh_qh.ridgeoutnum)
            {
                fprintf(qh_qh.ferr, "qhull internal error (qh_printend): number of ridges %d != number printed %d and at end %d\n", qh_qh.ridgeoutnum,
                        qh_qh.printoutvar, num);
                qh_errexit(qh_ERRqhull, nullptr, nullptr);
            }
        }
        else
            fprintf(fp, "}\n");
        break;
    case qh_PRINTinner:
    case qh_PRINTnormals:
    case qh_PRINTouter:
        if (qh_qh.CDDoutput)
            fprintf(fp, "end\n");
        break;
    case qh_PRINTmathematica:
        fprintf(fp, "}\n");
        break;
    case qh_PRINTpoints:
        if (qh_qh.CDDoutput)
            fprintf(fp, "end\n");
        break;
    }
}

// 0x001f61c0
void qh_printend4geom(FILE* fp, facetT* facet, int* nump, boolT printall)
{
    realT color[3];
    int i, num = *nump;
    facetT *neighbor, **neighborp;
    ridgeT *ridge, **ridgep;
    if (!printall && qh_skipfacet(facet))
        return;
    if (qh_qh.PRINTnoplanes || (facet->visible && qh_qh.NEWfacets))
        return;
    if (!facet->normal)
        return;
    if (fp)
    {
        for (i = 0; i < 3; i++)
        {
            color[i] = (facet->normal[i] + 1.0) / 2.0;
            maximize_(color[i], -1.0);
            minimize_(color[i], +1.0);
        }
    }
    facet->visitid = qh_qh.visit_id;
    if (facet->simplicial)
    {
        for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
        {
            if (neighbor->visitid != qh_qh.visit_id)
            {
                if (fp)
                    fprintf(fp, "3 %d %d %d %8.4g %8.4g %8.4g 1 # f%d f%d\n", 3 * num, 3 * num + 1, 3 * num + 2, color[0], color[1], color[2],
                            facet->id, neighbor->id);
                num++;
            }
        }
    }
    else
    {
        for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
        {
            neighbor = otherfacet_(ridge, facet);
            if (neighbor->visitid != qh_qh.visit_id)
            {
                if (fp)
                    fprintf(fp, "3 %d %d %d %8.4g %8.4g %8.4g 1 #r%d f%d f%d\n", 3 * num, 3 * num + 1, 3 * num + 2, color[0], color[1], color[2],
                            ridge->id, facet->id, neighbor->id);
                num++;
            }
        }
    }
    *nump = num;
}

// 0x001f63b0
void qh_printextremes(FILE* fp, facetT* facetlist, setT* facets, int printall)
{
    setT *vertices, *points;
    pointT* point;
    vertexT *vertex, **vertexp;
    int id;
    int numpoints = 0, point_i, point_n;
    int allpoints = qh_qh.num_points + qh_setsize(qh_qh.other_points);
    points = qh_settemp(allpoints);
    qh_setzero(points, 0, allpoints);
    vertices = qh_facetvertices(facetlist, facets, printall);
    for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
    {
        id = qh_pointid(vertex->point);
        if (id >= 0)
        {
            (points)->e[id].p = vertex->point;
            numpoints++;
        }
    }
    qh_settempfree(&vertices);
    fprintf(fp, "%d\n", numpoints);
    if ((point = nullptr, points))
        for (point_i = 0, point = static_cast<pointT*>((points)->e[0].p), point_n = qh_setsize(points); point_i < point_n;
             point = static_cast<pointT*>((points)->e[++point_i].p))
        {
            if (point)
                fprintf(fp, "%d\n", point_i);
        }
    qh_settempfree(&points);
}

// 0x001f64b0
void qh_printextremes_2d(FILE* fp, facetT* facetlist, setT* facets, int printall)
{
    int numfacets, numridges, totneighbors, numcoplanars, numsimplicial;
    setT* vertices;
    facetT *facet, *startfacet, *nextfacet;
    vertexT *vertexA, *vertexB;
    qh_countfacets(facetlist, facets, printall, &numfacets, &numsimplicial, &totneighbors, &numridges, &numcoplanars);
    vertices = qh_facetvertices(facetlist, facets, printall);
    fprintf(fp, "%d\n", qh_setsize(vertices));
    qh_settempfree(&vertices);
    if (!numfacets)
        return;
    facet = startfacet = facetlist ? facetlist : SETfirst_<facetT>(facets);
    qh_qh.vertex_visit++;
    qh_qh.visit_id++;
    do
    {
        if (facet->toporient ^ qh_ORIENTclock)
        {
            vertexA = SETfirst_<vertexT>(facet->vertices);
            vertexB = SETsecond_<vertexT>(facet->vertices);
            nextfacet = SETfirst_<facetT>(facet->neighbors);
        }
        else
        {
            vertexA = SETsecond_<vertexT>(facet->vertices);
            vertexB = SETfirst_<vertexT>(facet->vertices);
            nextfacet = SETsecond_<facetT>(facet->neighbors);
        }
        if (facet->visitid == qh_qh.visit_id)
        {
            fprintf(qh_qh.ferr, "qh_printextremes_2d: loop in facet list.  facet %d nextfacet %d\n", facet->id, nextfacet->id);
            qh_errexit2(qh_ERRqhull, facet, nextfacet);
        }
        if (facet->visitid)
        {
            if (vertexA->visitid != qh_qh.vertex_visit)
            {
                vertexA->visitid = qh_qh.vertex_visit;
                fprintf(fp, "%d\n", qh_pointid(vertexA->point));
            }
            if (vertexB->visitid != qh_qh.vertex_visit)
            {
                vertexB->visitid = qh_qh.vertex_visit;
                fprintf(fp, "%d\n", qh_pointid(vertexB->point));
            }
        }
        facet->visitid = qh_qh.visit_id;
        facet = nextfacet;
    } while (facet && facet != startfacet);
}

// 0x001f6630
void qh_printextremes_d(FILE* fp, facetT* facetlist, setT* facets, int printall)
{
    setT* vertices;
    vertexT *vertex, **vertexp;
    boolT upperseen, lowerseen;
    facetT *neighbor, **neighborp;
    int numpoints = 0;
    vertices = qh_facetvertices(facetlist, facets, printall);
    qh_vertexneighbors();
    for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
    {
        upperseen = lowerseen = False;
        for (neighborp = qh_setelems<facetT>(vertex->neighbors); (neighbor = *neighborp++);)
        {
            if (neighbor->upperdelaunay)
                upperseen = True;
            else
                lowerseen = True;
        }
        if (upperseen && lowerseen)
        {
            vertex->seen = True;
            numpoints++;
        }
        else
            vertex->seen = False;
    }
    fprintf(fp, "%d\n", numpoints);
    for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
    {
        if (vertex->seen)
            fprintf(fp, "%d\n", qh_pointid(vertex->point));
    }
    qh_settempfree(&vertices);
}

// 0x001f9d80
void qh_printfacet(FILE* fp, facetT* facet)
{
    qh_printfacetheader(fp, facet);
    if (facet->ridges)
        qh_printfacetridges(fp, facet);
}

// 0x001f6730
void qh_printfacet2geom(FILE* fp, facetT* facet, realT color[3])
{
    pointT *point0, *point1;
    realT mindist, innerplane, outerplane;
    int k;
    qh_facet2point(facet, &point0, &point1, &mindist);
    qh_geomplanes(facet, &outerplane, &innerplane);
    if (qh_qh.PRINTouter || (!qh_qh.PRINTnoplanes && !qh_qh.PRINTinner))
        qh_printfacet2geom_points(fp, point0, point1, facet, outerplane, color);
    if (qh_qh.PRINTinner || (!qh_qh.PRINTnoplanes && !qh_qh.PRINTouter && outerplane - innerplane > 2 * qh_qh.MAXabs_coord * qh_GEOMepsilon))
    {
        for (k = 3; k--;)
            color[k] = 1.0 - color[k];
        qh_printfacet2geom_points(fp, point0, point1, facet, innerplane, color);
    }
    qh_memfree(point1, qh_qh.normal_size);
    qh_memfree(point0, qh_qh.normal_size);
}

// 0x001f4ea0
void qh_printfacet2geom_points(FILE* fp, pointT* point1, pointT* point2, facetT* facet, realT offset, realT color[3])
{
    pointT *p1 = point1, *p2 = point2;
    fprintf(fp, "VECT 1 2 1 2 1 # f%d\n", facet->id);
    if (offset != 0.0)
    {
        p1 = qh_projectpoint(p1, facet, -offset);
        p2 = qh_projectpoint(p2, facet, -offset);
    }
    fprintf(fp, "%8.4g %8.4g %8.4g\n%8.4g %8.4g %8.4g\n", p1[0], p1[1], 0.0, p2[0], p2[1], 0.0);
    if (offset != 0.0)
    {
        qh_memfree(p1, qh_qh.normal_size);
        qh_memfree(p2, qh_qh.normal_size);
    }
    fprintf(fp, "%8.4g %8.4g %8.4g 1.0\n", color[0], color[1], color[2]);
}

// 0x001f4fa0
void qh_printfacet2math(FILE* fp, facetT* facet, int notfirst)
{
    pointT *point0, *point1;
    realT mindist;
    qh_facet2point(facet, &point0, &point1, &mindist);
    if (notfirst)
        fprintf(fp, ",");
    fprintf(fp, "Line[{{%16.8f, %16.8f}, {%16.8f, %16.8f}}]\n", point0[0], point0[1], point1[0], point1[1]);
    qh_memfree(point1, qh_qh.normal_size);
    qh_memfree(point0, qh_qh.normal_size);
}

// 0x001f7e40
void qh_printfacet3geom_nonsimplicial(FILE* fp, facetT* facet, realT color[3])
{
    ridgeT *ridge, **ridgep;
    setT *projectedpoints, *vertices;
    vertexT *vertex, **vertexp, *vertexA, *vertexB;
    pointT *projpt, *point, **pointp;
    facetT* neighbor;
    realT dist, outerplane, innerplane;
    int cntvertices, k;
    realT black[3] = {0, 0, 0}, green[3] = {0, 1, 0};
    qh_geomplanes(facet, &outerplane, &innerplane);
    vertices = qh_facet3vertex(facet);
    cntvertices = qh_setsize(vertices);
    projectedpoints = qh_settemp(cntvertices);
    for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
    {
        zinc_(Zdistio);
        qh_distplane(vertex->point, facet, &dist);
        projpt = qh_projectpoint(vertex->point, facet, dist);
        qh_setappend(&projectedpoints, projpt);
    }
    if (qh_qh.PRINTouter || (!qh_qh.PRINTnoplanes && !qh_qh.PRINTinner))
        qh_printfacet3geom_points(fp, projectedpoints, facet, outerplane, color);
    if (qh_qh.PRINTinner || (!qh_qh.PRINTnoplanes && !qh_qh.PRINTouter && outerplane - innerplane > 2 * qh_qh.MAXabs_coord * qh_GEOMepsilon))
    {
        for (k = 3; k--;)
            color[k] = 1.0 - color[k];
        qh_printfacet3geom_points(fp, projectedpoints, facet, innerplane, color);
    }
    for (pointp = qh_setelems<pointT>(projectedpoints); (point = *pointp++);)
        qh_memfree(point, qh_qh.normal_size);
    qh_settempfree(&projectedpoints);
    qh_settempfree(&vertices);
    if ((qh_qh.DOintersections || qh_qh.PRINTridges) && (!facet->visible || !qh_qh.NEWfacets))
    {
        facet->visitid = qh_qh.visit_id;
        for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
        {
            neighbor = otherfacet_(ridge, facet);
            if (neighbor->visitid != qh_qh.visit_id)
            {
                if (qh_qh.DOintersections)
                    qh_printhyperplaneintersection(fp, facet, neighbor, ridge->vertices, black);
                if (qh_qh.PRINTridges)
                {
                    vertexA = SETfirst_<vertexT>(ridge->vertices);
                    vertexB = SETsecond_<vertexT>(ridge->vertices);
                    qh_printline3geom(fp, vertexA->point, vertexB->point, green);
                }
            }
        }
    }
}

// 0x001f5030
void qh_printfacet3geom_points(FILE* fp, setT* points, facetT* facet, realT offset, realT color[3])
{
    int k, n = qh_setsize(points), i;
    pointT *point, **pointp;
    setT* printpoints;
    fprintf(fp, "{ OFF %d 1 1 # f%d\n", n, facet->id);
    if (offset != 0.0)
    {
        printpoints = qh_settemp(n);
        for (pointp = qh_setelems<pointT>(points); (point = *pointp++);)
            qh_setappend(&printpoints, qh_projectpoint(point, facet, -offset));
    }
    else
        printpoints = points;
    for (pointp = qh_setelems<pointT>(printpoints); (point = *pointp++);)
    {
        for (k = 0; k < qh_qh.hull_dim; k++)
        {
            if (k == qh_qh.DROPdim)
                fprintf(fp, "0 ");
            else
                fprintf(fp, "%8.4g ", point[k]);
        }
        if (printpoints != points)
            qh_memfree(point, qh_qh.normal_size);
        fprintf(fp, "\n");
    }
    if (printpoints != points)
        qh_settempfree(&printpoints);
    fprintf(fp, "%d ", n);
    for (i = 0; i < n; i++)
        fprintf(fp, "%d ", i);
    fprintf(fp, "%8.4g %8.4g %8.4g 1.0 }\n", color[0], color[1], color[2]);
}

// 0x001f80a0
void qh_printfacet3geom_simplicial(FILE* fp, facetT* facet, realT color[3])
{
    setT *points, *vertices;
    vertexT *vertex, **vertexp, *vertexA, *vertexB;
    facetT *neighbor, **neighborp;
    realT outerplane, innerplane;
    realT black[3] = {0, 0, 0}, green[3] = {0, 1, 0};
    int k;
    qh_geomplanes(facet, &outerplane, &innerplane);
    vertices = qh_facet3vertex(facet);
    points = qh_settemp(qh_qh.TEMPsize);
    for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
        qh_setappend(&points, vertex->point);
    if (qh_qh.PRINTouter || (!qh_qh.PRINTnoplanes && !qh_qh.PRINTinner))
        qh_printfacet3geom_points(fp, points, facet, outerplane, color);
    if (qh_qh.PRINTinner || (!qh_qh.PRINTnoplanes && !qh_qh.PRINTouter && outerplane - innerplane > 2 * qh_qh.MAXabs_coord * qh_GEOMepsilon))
    {
        for (k = 3; k--;)
            color[k] = 1.0 - color[k];
        qh_printfacet3geom_points(fp, points, facet, innerplane, color);
    }
    qh_settempfree(&points);
    qh_settempfree(&vertices);
    if ((qh_qh.DOintersections || qh_qh.PRINTridges) && (!facet->visible || !qh_qh.NEWfacets))
    {
        facet->visitid = qh_qh.visit_id;
        for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
        {
            if (neighbor->visitid != qh_qh.visit_id)
            {
                vertices = qh_setnew_delnthsorted(facet->vertices, qh_qh.hull_dim,
                                                  static_cast<int>(reinterpret_cast<void**>(neighborp) - &(facet->neighbors)->e[1].p), 0);
                if (qh_qh.DOintersections)
                    qh_printhyperplaneintersection(fp, facet, neighbor, vertices, black);
                if (qh_qh.PRINTridges)
                {
                    vertexA = SETfirst_<vertexT>(vertices);
                    vertexB = SETsecond_<vertexT>(vertices);
                    qh_printline3geom(fp, vertexA->point, vertexB->point, green);
                }
                qh_setfree(&vertices);
            }
        }
    }
}

// 0x001f51e0
void qh_printfacet3math(FILE* fp, facetT* facet, int notfirst)
{
    vertexT *vertex, **vertexp;
    setT *points, *vertices;
    pointT *point, **pointp;
    boolT firstpoint = True;
    realT dist;
    if (notfirst)
        fprintf(fp, ",\n");
    vertices = qh_facet3vertex(facet);
    points = qh_settemp(qh_setsize(vertices));
    for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
    {
        zinc_(Zdistio);
        qh_distplane(vertex->point, facet, &dist);
        point = qh_projectpoint(vertex->point, facet, dist);
        qh_setappend(&points, point);
    }
    fprintf(fp, "Polygon[{");
    for (pointp = qh_setelems<pointT>(points); (point = *pointp++);)
    {
        if (firstpoint)
            firstpoint = False;
        else
            fprintf(fp, ",\n");
        fprintf(fp, "{%16.8f, %16.8f, %16.8f}", point[0], point[1], point[2]);
    }
    for (pointp = qh_setelems<pointT>(points); (point = *pointp++);)
        qh_memfree(point, qh_qh.normal_size);
    qh_settempfree(&points);
    qh_settempfree(&vertices);
    fprintf(fp, "}]");
}

// 0x001f5350
void qh_printfacet3vertex(FILE* fp, facetT* facet, int format)
{
    vertexT *vertex, **vertexp;
    setT* vertices;
    vertices = qh_facet3vertex(facet);
    if (format == qh_PRINToff)
        fprintf(fp, "%d ", qh_setsize(vertices));
    for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
        fprintf(fp, "%d ", qh_pointid(vertex->point));
    fprintf(fp, "\n");
    qh_settempfree(&vertices);
}

// 0x001f82e0
void qh_printfacet4geom_nonsimplicial(FILE* fp, facetT* facet, realT color[3])
{
    facetT* neighbor;
    ridgeT *ridge, **ridgep;
    vertexT *vertex, **vertexp;
    pointT* point;
    int k;
    realT dist;
    facet->visitid = qh_qh.visit_id;
    if (qh_qh.PRINTnoplanes || (facet->visible && qh_qh.NEWfacets))
        return;
    for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
    {
        neighbor = otherfacet_(ridge, facet);
        if (neighbor->visitid == qh_qh.visit_id)
            continue;
        if (qh_qh.PRINTtransparent && !neighbor->good)
            continue;
        if (qh_qh.DOintersections)
            qh_printhyperplaneintersection(fp, facet, neighbor, ridge->vertices, color);
        else
        {
            if (qh_qh.DROPdim >= 0)
                fprintf(fp, "OFF 3 1 1 # f%d\n", facet->id);
            else
            {
                qh_qh.printoutvar++;
                fprintf(fp, "# r%d between f%d f%d\n", ridge->id, facet->id, neighbor->id);
            }
            for (vertexp = qh_setelems<vertexT>(ridge->vertices); (vertex = *vertexp++);)
            {
                zinc_(Zdistio);
                qh_distplane(vertex->point, facet, &dist);
                point = qh_projectpoint(vertex->point, facet, dist);
                for (k = 0; k < qh_qh.hull_dim; k++)
                {
                    if (k != qh_qh.DROPdim)
                        fprintf(fp, "%8.4g ", point[k]);
                }
                fprintf(fp, "\n");
                qh_memfree(point, qh_qh.normal_size);
            }
            if (qh_qh.DROPdim >= 0)
                fprintf(fp, "3 0 1 2 %8.4g %8.4g %8.4g\n", color[0], color[1], color[2]);
        }
    }
}

// 0x001f84d0
void qh_printfacet4geom_simplicial(FILE* fp, facetT* facet, realT color[3])
{
    setT* vertices;
    facetT *neighbor, **neighborp;
    vertexT *vertex, **vertexp;
    int k;
    facet->visitid = qh_qh.visit_id;
    if (qh_qh.PRINTnoplanes || (facet->visible && qh_qh.NEWfacets))
        return;
    for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
    {
        if (neighbor->visitid == qh_qh.visit_id)
            continue;
        if (qh_qh.PRINTtransparent && !neighbor->good)
            continue;
        vertices = qh_setnew_delnthsorted(facet->vertices, qh_qh.hull_dim,
                                          static_cast<int>(reinterpret_cast<void**>(neighborp) - &(facet->neighbors)->e[1].p), 0);
        if (qh_qh.DOintersections)
            qh_printhyperplaneintersection(fp, facet, neighbor, vertices, color);
        else
        {
            if (qh_qh.DROPdim >= 0)
                fprintf(fp, "OFF 3 1 1 # ridge between f%d f%d\n", facet->id, neighbor->id);
            else
            {
                qh_qh.printoutvar++;
                fprintf(fp, "# ridge between f%d f%d\n", facet->id, neighbor->id);
            }
            for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
            {
                for (k = 0; k < qh_qh.hull_dim; k++)
                {
                    if (k != qh_qh.DROPdim)
                        fprintf(fp, "%8.4g ", vertex->point[k]);
                }
                fprintf(fp, "\n");
            }
            if (qh_qh.DROPdim >= 0)
                fprintf(fp, "3 0 1 2 %8.4g %8.4g %8.4g\n", color[0], color[1], color[2]);
        }
        qh_setfree(&vertices);
    }
}

// 0x001f53e0
void qh_printfacetNvertex_nonsimplicial(FILE* fp, facetT* facet, int id, int format)
{
    vertexT *vertex, **vertexp;
    ridgeT *ridge, **ridgep;
    if (facet->visible && qh_qh.NEWfacets)
        return;
    for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
    {
        if (format == qh_PRINTtriangles)
            fprintf(fp, "%d ", qh_qh.hull_dim);
        fprintf(fp, "%d ", id);
        if ((ridge->top == facet) ^ qh_ORIENTclock)
        {
            for (vertexp = qh_setelems<vertexT>(ridge->vertices); (vertex = *vertexp++);)
                fprintf(fp, "%d ", qh_pointid(vertex->point));
        }
        else
        {
            if ((vertex = nullptr, ridge->vertices))
                for (vertexp = reinterpret_cast<vertexT**>(&(ridge->vertices)->e[1].p); (vertex = *vertexp);
                     vertexp == reinterpret_cast<vertexT**>(&(ridge->vertices)->e[0].p)
                         ? vertexp += 2
                         : (vertexp == reinterpret_cast<vertexT**>(&(ridge->vertices)->e[1].p) ? vertexp-- : vertexp++))
                    fprintf(fp, "%d ", qh_pointid(vertex->point));
        }
        fprintf(fp, "\n");
    }
}

// 0x001f5500
void qh_printfacetNvertex_simplicial(FILE* fp, facetT* facet, int format)
{
    vertexT *vertex, **vertexp;
    if (format == qh_PRINToff || format == qh_PRINTtriangles)
        fprintf(fp, "%d ", qh_setsize(facet->vertices));
    if ((facet->toporient ^ qh_ORIENTclock) || (qh_qh.hull_dim > 2 && !facet->simplicial))
    {
        for (vertexp = qh_setelems<vertexT>(facet->vertices); (vertex = *vertexp++);)
            fprintf(fp, "%d ", qh_pointid(vertex->point));
    }
    else
    {
        if ((vertex = nullptr, facet->vertices))
            for (vertexp = reinterpret_cast<vertexT**>(&(facet->vertices)->e[1].p); (vertex = *vertexp);
                 vertexp == reinterpret_cast<vertexT**>(&(facet->vertices)->e[0].p)
                     ? vertexp += 2
                     : (vertexp == reinterpret_cast<vertexT**>(&(facet->vertices)->e[1].p) ? vertexp-- : vertexp++))
                fprintf(fp, "%d ", qh_pointid(vertex->point));
    }
    fprintf(fp, "\n");
}

// 0x001f86a0
void qh_printfacetheader(FILE* fp, facetT* facet)
{
    pointT *point, **pointp, *furthest;
    facetT *neighbor, **neighborp;
    realT dist;
    if (facet == qh_MERGEridge)
    {
        fprintf(fp, " MERGEridge\n");
        return;
    }
    else if (facet == qh_DUPLICATEridge)
    {
        fprintf(fp, " DUPLICATEridge\n");
        return;
    }
    else if (!facet)
    {
        fprintf(fp, " NULLfacet\n");
        return;
    }
    qh_qh.old_randomdist = qh_qh.RANDOMdist;
    qh_qh.RANDOMdist = False;
    fprintf(fp, "- f%d\n", facet->id);
    fprintf(fp, "    - flags:");
    if (facet->toporient)
        fprintf(fp, " top");
    else
        fprintf(fp, " bottom");
    if (facet->simplicial)
        fprintf(fp, " simplicial");
    if (facet->upperdelaunay)
        fprintf(fp, " upperDelaunay");
    if (facet->visible)
        fprintf(fp, " visible");
    if (facet->newfacet)
        fprintf(fp, " new");
    if (facet->tested)
        fprintf(fp, " tested");
    if (!facet->good)
        fprintf(fp, " notG");
    if (facet->seen)
        fprintf(fp, " seen");
    if (facet->coplanar)
        fprintf(fp, " coplanar");
    if (facet->mergehorizon)
        fprintf(fp, " mergehorizon");
    if (facet->keepcentrum)
        fprintf(fp, " keepcentrum");
    if (facet->dupridge)
        fprintf(fp, " dupridge");
    if (facet->mergeridge && !facet->mergeridge2)
        fprintf(fp, " mergeridge1");
    if (facet->mergeridge2)
        fprintf(fp, " mergeridge2");
    if (facet->newmerge)
        fprintf(fp, " newmerge");
    if (facet->flipped)
        fprintf(fp, " flipped");
    if (facet->notfurthest)
        fprintf(fp, " notfurthest");
    if (facet->degenerate)
        fprintf(fp, " degenerate");
    if (facet->redundant)
        fprintf(fp, " redundant");
    fprintf(fp, "\n");
    if (facet->isarea)
        fprintf(fp, "    - area: %2.2g\n", facet->f.area);
    else if (qh_qh.NEWfacets && facet->visible && facet->f.replace)
        fprintf(fp, "    - replacement: f%d\n", facet->f.replace->id);
    else if (facet->newfacet)
    {
        if (facet->f.samecycle && facet->f.samecycle != facet)
            fprintf(fp, "    - shares same visible/horizon as f%d\n", facet->f.samecycle->id);
    }
    else if (facet->f.newcycle)
        fprintf(fp, "    - was horizon to f%d\n", facet->f.newcycle->id);
    if (facet->nummerge)
        fprintf(fp, "    - merges: %d\n", facet->nummerge);
    qh_printpointid(fp, "    - normal: ", qh_qh.hull_dim, facet->normal, -1);
    fprintf(fp, "    - offset: %10.7g\n", facet->offset);
    if (qh_qh.CENTERtype == qh_ASvoronoi || facet->center)
        qh_printcenter(fp, qh_PRINTfacets, "    - center: ", facet);
    if (facet->maxoutside > qh_qh.DISTround)
        fprintf(fp, "    - maxoutside: %10.7g\n", facet->maxoutside);
    if (!SETempty_(facet->outsideset))
    {
        furthest = (pointT*)qh_setlast(facet->outsideset);
        if (qh_setsize(facet->outsideset) < 6)
        {
            fprintf(fp, "    - outside set (furthest p%d):\n", qh_pointid(furthest));
            for (pointp = qh_setelems<pointT>(facet->outsideset); (point = *pointp++);)
                qh_printpoint(fp, "     ", point);
        }
        else if (qh_setsize(facet->outsideset) < 21)
        {
            qh_printpoints(fp, "    - outside set:", facet->outsideset);
        }
        else
        {
            fprintf(fp, "    - outside set:  %d points.", qh_setsize(facet->outsideset));
            qh_printpoint(fp, "  Furthest", furthest);
        }
        fprintf(fp, "    - furthest distance= %2.2g\n", facet->furthestdist);
    }
    if (!SETempty_(facet->coplanarset))
    {
        furthest = (pointT*)qh_setlast(facet->coplanarset);
        if (qh_setsize(facet->coplanarset) < 6)
        {
            fprintf(fp, "    - coplanar set (furthest p%d):\n", qh_pointid(furthest));
            for (pointp = qh_setelems<pointT>(facet->coplanarset); (point = *pointp++);)
                qh_printpoint(fp, "     ", point);
        }
        else if (qh_setsize(facet->coplanarset) < 21)
        {
            qh_printpoints(fp, "    - coplanar set:", facet->coplanarset);
        }
        else
        {
            fprintf(fp, "    - coplanar set:  %d points.", qh_setsize(facet->coplanarset));
            qh_printpoint(fp, "  Furthest", furthest);
        }
        zinc_(Zdistio);
        qh_distplane(furthest, facet, &dist);
        fprintf(fp, "      furthest distance= %2.2g\n", dist);
    }
    qh_printvertices(fp, "    - vertices:", facet->vertices);
    fprintf(fp, "    - neighboring facets: ");
    for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
    {
        if (neighbor == qh_MERGEridge)
            fprintf(fp, " MERGE");
        else if (neighbor == qh_DUPLICATEridge)
            fprintf(fp, " DUP");
        else
            fprintf(fp, " f%d", neighbor->id);
    }
    fprintf(fp, "\n");
    qh_qh.RANDOMdist = qh_qh.old_randomdist;
}

// 0x001f8c40
void qh_printfacetridges(FILE* fp, facetT* facet)
{
    facetT *neighbor, **neighborp;
    ridgeT *ridge, **ridgep;
    int numridges = 0;
    if (facet->visible && qh_qh.NEWfacets)
    {
        fprintf(fp, "    - ridges (ids may be garbage):");
        for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
            fprintf(fp, " r%d", ridge->id);
        fprintf(fp, "\n");
    }
    else
    {
        fprintf(fp, "    - ridges:\n");
        for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
            ridge->seen = False;
        if (qh_qh.hull_dim == 3)
        {
            ridge = SETfirst_<ridgeT>(facet->ridges);
            while (ridge && !ridge->seen)
            {
                ridge->seen = True;
                qh_printridge(fp, ridge);
                numridges++;
                ridge = qh_nextridge3d(ridge, facet, nullptr);
            }
        }
        else
        {
            for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
            {
                for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
                {
                    if (otherfacet_(ridge, facet) == neighbor)
                    {
                        ridge->seen = True;
                        qh_printridge(fp, ridge);
                        numridges++;
                    }
                }
            }
        }
        if (numridges != qh_setsize(facet->ridges))
        {
            fprintf(fp, "     - all ridges:");
            for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
                fprintf(fp, " r%d", ridge->id);
            fprintf(fp, "\n");
        }
        for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
        {
            if (!ridge->seen)
                qh_printridge(fp, ridge);
        }
    }
}

// 0x001fa530
void qh_printfacets(FILE* fp, int format, facetT* facetlist, setT* facets, boolT printall)
{
    int numfacets, numsimplicial, numridges, totneighbors, numcoplanars;
    facetT *facet, **facetp;
    setT* vertices;
    coordT* center;
    realT outerplane, innerplane;
    qh_qh.old_randomdist = qh_qh.RANDOMdist;
    qh_qh.RANDOMdist = False;
    if (qh_qh.CDDoutput && (format == qh_PRINTcentrums || format == qh_PRINTpointintersect || format == qh_PRINToff))
        fprintf(qh_qh.ferr, "qhull warning: CDD format is not available for centrums, halfspace\nintersections, and OFF file format.\n");
    if (format == qh_PRINTnone)
        ;
    else if (format == qh_PRINTaverage)
    {
        vertices = qh_facetvertices(facetlist, facets, printall);
        center = qh_getcenter(vertices);
        fprintf(fp, "%d 1\n", qh_qh.hull_dim);
        qh_printpointid(fp, nullptr, qh_qh.hull_dim, center, -1);
        qh_memfree(center, qh_qh.normal_size);
        qh_settempfree(&vertices);
    }
    else if (format == qh_PRINTextremes)
    {
        if (qh_qh.DELAUNAY)
            qh_printextremes_d(fp, facetlist, facets, printall);
        else if (qh_qh.hull_dim == 2)
            qh_printextremes_2d(fp, facetlist, facets, printall);
        else
            qh_printextremes(fp, facetlist, facets, printall);
    }
    else if (format == qh_PRINToptions)
        fprintf(fp, "Options selected for qhull %s:\n%s\n", qh_version, qh_qh.qhull_options);
    else if (format == qh_PRINTpoints && !qh_qh.VORONOI)
        qh_printpoints_out(fp, facetlist, facets, printall);
    else if (format == qh_PRINTqhull)
        fprintf(fp, "%s | %s\n", qh_qh.rbox_command, qh_qh.qhull_command);
    else if (format == qh_PRINTsize)
    {
        fprintf(fp, "0\n2 ");
        fprintf(fp, qh_REAL_1, qh_qh.totarea);
        fprintf(fp, qh_REAL_1, qh_qh.totvol);
        fprintf(fp, "\n");
    }
    else if (format == qh_PRINTsummary)
    {
        qh_countfacets(facetlist, facets, printall, &numfacets, &numsimplicial, &totneighbors, &numridges, &numcoplanars);
        vertices = qh_facetvertices(facetlist, facets, printall);
        fprintf(fp, "7 %d %d %d %d %d %d %d\n2 ", qh_qh.hull_dim, qh_qh.num_points + qh_setsize(qh_qh.other_points), qh_qh.num_vertices,
                qh_qh.num_facets - qh_qh.num_visible, qh_setsize(vertices), numfacets, numcoplanars);
        qh_settempfree(&vertices);
        qh_outerinner(nullptr, &outerplane, &innerplane);
        fprintf(fp, qh_REAL_2n, outerplane, innerplane);
    }
    else if (format == qh_PRINTvneighbors)
        qh_printvneighbors(fp, facetlist, facets, printall);
    else if (qh_qh.VORONOI && format == qh_PRINToff)
        qh_printvoronoi(fp, format, facetlist, facets, printall);
    else if (qh_qh.VORONOI && format == qh_PRINTgeom)
    {
        qh_printbegin(fp, format, facetlist, facets, printall);
        qh_printvoronoi(fp, format, facetlist, facets, printall);
        qh_printend(fp, format, facetlist, facets, printall);
    }
    else if (qh_qh.VORONOI && (format == qh_PRINTvertices || format == qh_PRINTinner || format == qh_PRINTouter))
        qh_printvdiagram(fp, format, facetlist, facets, printall);
    else
    {
        qh_printbegin(fp, format, facetlist, facets, printall);
        for (facet = facetlist; facet && facet->next; facet = facet->next)
            qh_printafacet(fp, format, facet, printall);
        for (facetp = qh_setelems<facetT>(facets); (facet = *facetp++);)
            qh_printafacet(fp, format, facet, printall);
        qh_printend(fp, format, facetlist, facets, printall);
    }
    qh_qh.RANDOMdist = qh_qh.old_randomdist;
}

// 0x001f5600
void qh_printhelp_degenerate(FILE* fp)
{
    if (qh_qh.MERGEexact || qh_qh.PREmerge || qh_qh.JOGGLEmax < REALmax / 2)
        fprintf(fp, "\nA Qhull error has occurred.  Qhull should have corrected the above\nprecision error.  Please send the input and all of the "
                    "output to\nqhull_bug@geom.umn.edu\n");
    else if (!qh_QUICKhelp)
    {
        fprintf(
            fp,
            "\nPrecision problems were detected during construction of the convex hull.\nThis occurs because convex hull algorithms assume that "
            "calculations are\nexact, but floating-point arithmetic has roundoff errors.\n\nTo correct for precision problems, do not use 'Q0'.  By "
            "default, Qhull\nselects 'C-0' or 'Qx' and merges non-convex facets.  With option 'QJ',\nQhull joggles the input to prevent precision "
            "problems.  See \"Imprecision\nin Qhull\" (qh-impre.htm).\n\nIf you use 'Q0', the output may include\ncoplanar ridges, concave ridges, "
            "and flipped facets.  In 4-d and higher,\nQhull may produce a ridge with four neighbors or two facets with the same \nvertices.  Qhull "
            "reports these events when they occur.  It stops when a\nconcave ridge, flipped facet, or duplicate facet occurs.\n");
        fprintf(fp, "\nQhull is currently using single precision arithmetic.  The following\nwill probably remove the precision problems:\n  - "
                    "recompile qhull for double precision (#define REALfloat 0 in user.h).\n");
        if (qh_qh.DELAUNAY && !qh_qh.SCALElast && qh_qh.MAXabs_coord > 1e4)
            fprintf(fp, "\nWhen computing the Delaunay triangulation of coordinates > 1.0,\n  - use 'Qbb' to scale the last coordinate to [0,m] (max "
                        "previous coordinate)\n");
        if (qh_qh.DELAUNAY && !qh_qh.ATinfinity)
            fprintf(fp, "When computing the Delaunay triangulation:\n  - use 'Qz' to add a point at-infinity.  This reduces precision problems.\n");
        fprintf(fp,
                "\nIf you need triangular output:\n  - use option 'QJ' to joggle the input points and remove precision errors\n  - or use option "
                "'Ft' instead of 'Q0'.  It triangulates non-simplicial\n    facets with added points.\n\nIf you must use 'Q0',\ntry one or more of "
                "the following options.  They can not guarantee an output.\n  - use 'QbB' to scale the input to a cube.\n  - use 'Po' to produce "
                "output and prevent partitioning for flipped facets\n  - use 'V0' to set min. distance to visible facet as 0 instead of roundoff\n  "
                "- use 'En' to specify a maximum roundoff error less than %2.2g.\n  - options 'Qf', 'Qbb', and 'QR0' may also help\n",
                qh_qh.DISTround);
        fprintf(fp, "\nTo guarantee simplicial output:\n  - use option 'QJ' to joggle the input points and remove precision errors\n  - use option "
                    "'Ft' to triangulate the output by adding points\n  - use exact arithmetic (see \"Imprecision in Qhull\", qh-impre.htm)\n");
    }
}

// 0x001f8e50
void qh_printhelp_singular(FILE* fp)
{
    facetT* facet;
    vertexT *vertex, **vertexp;
    realT min, max, *coord, dist;
    int i, k;
    fprintf(fp,
            "\nThe input to qhull appears to be less than %d dimensional, or a\ncomputation has overflowed.\n\nQhull could not construct a clearly "
            "convex simplex from points:\n",
            qh_qh.hull_dim);
    qh_printvertexlist(fp, "", qh_qh.facet_list, nullptr, qh_ALL);
    if (!qh_QUICKhelp)
        fprintf(fp,
                "\nThe center point is coplanar with a facet, or a vertex is coplanar\nwith a neighboring facet.  The maximum round off error "
                "for\ncomputing distances is %2.2g.  The center point, facets and distances\nto the center point are as follows:\n\n",
                qh_qh.DISTround);
    qh_printpointid(fp, "center point", qh_qh.hull_dim, qh_qh.interior_point, -1);
    fprintf(fp, "\n");
    for (facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
    {
        fprintf(fp, "facet");
        for (vertexp = qh_setelems<vertexT>(facet->vertices); (vertex = *vertexp++);)
            fprintf(fp, " p%d", qh_pointid(vertex->point));
        zinc_(Zdistio);
        qh_distplane(qh_qh.interior_point, facet, &dist);
        fprintf(fp, " distance= %4.2g\n", dist);
    }
    if (!qh_QUICKhelp)
    {
        if (qh_qh.HALFspace)
            fprintf(fp, "\nThese points are the dual of the given halfspaces.  They indicate that\nthe intersection is degenerate.\n");
        fprintf(fp, "\nThese points either have a maximum or minimum x-coordinate, or\nthey maximize the determinant for k coordinates.  Trial "
                    "points\nare first selected from points that maximize a coordinate.\n");
        if (qh_qh.hull_dim >= qh_INITIALmax)
            fprintf(fp, "\nBecause of the high dimension, the min x-coordinate and max-coordinate\npoints are used if the determinant is non-zero.  "
                        "Option 'Qs' will\ndo a better, though much slower, job.  Instead of 'Qs', you can change\nthe points by randomly rotating "
                        "the input with 'QR0'.\n");
    }
    fprintf(fp, "\nThe min and max coordinates for each dimension are:\n");
    for (k = 0; k < qh_qh.hull_dim; k++)
    {
        min = REALmax;
        max = -REALmin;
        for (i = qh_qh.num_points, coord = qh_qh.first_point + k; i--; coord += qh_qh.hull_dim)
        {
            maximize_(max, *coord);
            minimize_(min, *coord);
        }
        fprintf(fp, "  %d:  %8.4g  %8.4g  difference= %4.4g\n", k, min, max, max - min);
    }
    if (!qh_QUICKhelp)
    {
        fprintf(fp,
                "\nIf the input should be full dimensional, you have several options that\nmay determine an initial simplex:\n  - use 'QJ'  to "
                "joggle the input and make it full dimensional\n  - use 'QbB' to scale the points to the unit cube\n  - use 'QR0' to randomly rotate "
                "the input for different maximum points\n  - use 'Qs'  to search all points for the initial simplex\n  - use 'En'  to specify a "
                "maximum roundoff error less than %2.2g.\n  - trace execution with 'T3' to see the determinant for each point.\n",
                qh_qh.DISTround);
        fprintf(fp, "  - recompile qhull for double precision (#define REALfloat 0 in qhull.h).\n");
        fprintf(fp, "\nIf the input is lower dimensional:\n  - use 'QJ' to joggle the input and make it full dimensional\n  - use 'Qbk:0Bk:0' to "
                    "delete coordinate k from the input.  You should\n    pick the coordinate with the least range.  The hull will have the\n    "
                    "correct topology.\n  - determine the flat containing the points, rotate the points\n    into a coordinate plane, and delete the "
                    "other coordinates.\n  - add one or more points to make the input full dimensional.\n");
        if (qh_qh.DELAUNAY && !qh_qh.ATinfinity)
            fprintf(fp, "\n\nThis is a Delaunay triangulation and the input is co-circular or co-spherical:\n  - use 'Qz' to add a point \"at "
                        "infinity\" (i.e., above the paraboloid)\n  - or use 'QJ' to joggle the input and avoid co-circular data\n");
    }
}

// 0x001f6830
void qh_printhyperplaneintersection(FILE* fp, facetT* facet1, facetT* facet2, setT* vertices, realT color[3])
{
    realT costheta, denominator, dist1, dist2, s, t, mindenom, p[4];
    vertexT *vertex, **vertexp;
    int i, k;
    boolT nearzero1, nearzero2;
    costheta = qh_getangle(facet1->normal, facet2->normal);
    denominator = 1 - costheta * costheta;
    i = qh_setsize(vertices);
    if (qh_qh.hull_dim == 3)
        fprintf(fp, "VECT 1 %d 1 %d 1 ", i, i);
    else if (qh_qh.hull_dim == 4 && qh_qh.DROPdim >= 0)
        fprintf(fp, "OFF 3 1 1 ");
    else
        qh_qh.printoutvar++;
    fprintf(fp, "# intersect f%d f%d\n", facet1->id, facet2->id);
    mindenom = 1 / (10.0 * qh_qh.MAXabs_coord);
    for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
    {
        zadd_(Zdistio, 2);
        qh_distplane(vertex->point, facet1, &dist1);
        qh_distplane(vertex->point, facet2, &dist2);
        s = qh_divzero(-dist1 + costheta * dist2, denominator, mindenom, &nearzero1);
        t = qh_divzero(-dist2 + costheta * dist1, denominator, mindenom, &nearzero2);
        if (nearzero1 || nearzero2)
            s = t = 0.0;
        for (k = qh_qh.hull_dim; k--;)
            p[k] = vertex->point[k] + facet1->normal[k] * s + facet2->normal[k] * t;
        if (qh_qh.PRINTdim <= 3)
        {
            qh_projectdim3(p, p);
            fprintf(fp, "%8.4g %8.4g %8.4g # ", p[0], p[1], p[2]);
        }
        else
            fprintf(fp, "%8.4g %8.4g %8.4g %8.4g # ", p[0], p[1], p[2], p[3]);
        if (nearzero1 + nearzero2)
            fprintf(fp, "p%d (coplanar facets)\n", qh_pointid(vertex->point));
        else
            fprintf(fp, "projected p%d\n", qh_pointid(vertex->point));
    }
    if (qh_qh.hull_dim == 3)
        fprintf(fp, "%8.4g %8.4g %8.4g 1.0\n", color[0], color[1], color[2]);
    else if (qh_qh.hull_dim == 4 && qh_qh.DROPdim >= 0)
        fprintf(fp, "3 0 1 2 %8.4g %8.4g %8.4g 1.0\n", color[0], color[1], color[2]);
}

// 0x001f6b40
void qh_printline3geom(FILE* fp, pointT* pointA, pointT* pointB, realT color[3])
{
    int k;
    realT pA[4], pB[4];
    qh_projectdim3(pointA, pA);
    qh_projectdim3(pointB, pB);
    if ((fabs(pA[0] - pB[0]) > 1e-3) || (fabs(pA[1] - pB[1]) > 1e-3) || (fabs(pA[2] - pB[2]) > 1e-3))
    {
        fprintf(fp, "VECT 1 2 1 2 1\n");
        for (k = 0; k < 3; k++)
            fprintf(fp, "%8.4g ", pB[k]);
        fprintf(fp, " # p%d\n", qh_pointid(pointB));
    }
    else
        fprintf(fp, "VECT 1 1 1 1 1\n");
    for (k = 0; k < 3; k++)
        fprintf(fp, "%8.4g ", pA[k]);
    fprintf(fp, " # p%d\n", qh_pointid(pointA));
    fprintf(fp, "%8.4g %8.4g %8.4g 1\n", color[0], color[1], color[2]);
}

// 0x001faa20
void qh_printneighborhood(FILE* fp, int format, facetT* facetA, facetT* facetB, boolT printall)
{
    facetT *neighbor, **neighborp, *facet;
    setT* facets;
    if (format == qh_PRINTnone)
        return;
    qh_findgood_all(qh_qh.facet_list);
    if (facetA == facetB)
        facetB = nullptr;
    facets = qh_settemp(2 * (qh_setsize(facetA->neighbors) + 1));
    qh_qh.visit_id++;
    for (facet = facetA; facet; facet = ((facet == facetA) ? facetB : nullptr))
    {
        if (facet->visitid != qh_qh.visit_id)
        {
            facet->visitid = qh_qh.visit_id;
            qh_setappend(&facets, facet);
        }
        for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
        {
            if (neighbor->visitid == qh_qh.visit_id)
                continue;
            neighbor->visitid = qh_qh.visit_id;
            if (printall || !qh_skipfacet(neighbor))
                qh_setappend(&facets, neighbor);
        }
    }
    qh_printfacets(fp, format, nullptr, facets, printall);
    qh_settempfree(&facets);
}

// 0x001f6c80
void qh_printpoint(FILE* fp, const char* string, pointT* point)
{
    int id = qh_pointid(point);
    qh_printpointid(fp, string, qh_qh.hull_dim, point, id);
}

// 0x001f56e0
void qh_printpointid(FILE* fp, const char* string, int dim, pointT* point, int id)
{
    int k;
    realT r;
    if (!point)
        return;
    if (string)
    {
        fputs(string, fp);
        if (id != -1)
            fprintf(fp, " p%d: ", id);
    }
    for (k = dim; k--;)
    {
        r = *point++;
        if (string)
            fprintf(fp, " %8.4g", r);
        else
            fprintf(fp, qh_REAL_1, r);
    }
    fprintf(fp, "\n");
}

// 0x001f6cb0
void qh_printpoint3(FILE* fp, pointT* point)
{
    int k;
    realT p[4];
    qh_projectdim3(point, p);
    for (k = 0; k < 3; k++)
        fprintf(fp, "%8.4g ", p[k]);
    fprintf(fp, " # p%d\n", qh_pointid(point));
}

// 0x001f6d10
void qh_printpoints_out(FILE* fp, facetT* facetlist, setT* facets, int printall)
{
    int allpoints = qh_qh.num_points + qh_setsize(qh_qh.other_points);
    int numpoints = 0, point_i, point_n;
    setT *vertices, *points;
    facetT *facet, **facetp;
    pointT *point, **pointp;
    vertexT *vertex, **vertexp;
    int id;
    points = qh_settemp(allpoints);
    qh_setzero(points, 0, allpoints);
    vertices = qh_facetvertices(facetlist, facets, printall);
    for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
    {
        id = qh_pointid(vertex->point);
        if (id >= 0)
            (points)->e[id].p = vertex->point;
    }
    if (qh_qh.KEEPinside || qh_qh.KEEPcoplanar || qh_qh.KEEPnearinside)
    {
        for (facet = facetlist; facet && facet->next; facet = facet->next)
        {
            if (!printall && qh_skipfacet(facet))
                continue;
            for (pointp = qh_setelems<pointT>(facet->coplanarset); (point = *pointp++);)
            {
                id = qh_pointid(point);
                if (id >= 0)
                    (points)->e[id].p = point;
            }
        }
        for (facetp = qh_setelems<facetT>(facets); (facet = *facetp++);)
        {
            if (!printall && qh_skipfacet(facet))
                continue;
            for (pointp = qh_setelems<pointT>(facet->coplanarset); (point = *pointp++);)
            {
                id = qh_pointid(point);
                if (id >= 0)
                    (points)->e[id].p = point;
            }
        }
    }
    qh_settempfree(&vertices);
    if ((point = nullptr, points))
        for (point_i = 0, point = static_cast<pointT*>((points)->e[0].p), point_n = qh_setsize(points); point_i < point_n;
             point = static_cast<pointT*>((points)->e[++point_i].p))
        {
            if (point)
                numpoints++;
        }
    if (qh_qh.CDDoutput)
        fprintf(fp, "%s | %s\nbegin\n%d %d real\n", qh_qh.rbox_command, qh_qh.qhull_command, numpoints, qh_qh.hull_dim + 1);
    else
        fprintf(fp, "%d\n%d\n", qh_qh.hull_dim, numpoints);
    if ((point = nullptr, points))
        for (point_i = 0, point = static_cast<pointT*>((points)->e[0].p), point_n = qh_setsize(points); point_i < point_n;
             point = static_cast<pointT*>((points)->e[++point_i].p))
        {
            if (point)
            {
                if (qh_qh.CDDoutput)
                    fprintf(fp, "1 ");
                qh_printpoint(fp, nullptr, point);
            }
        }
    if (qh_qh.CDDoutput)
        fprintf(fp, "end\n");
    qh_settempfree(&points);
}

// 0x001f6fc0
void qh_printpointvect(FILE* fp, pointT* point, coordT* normal, pointT* center, realT radius, realT color[3])
{
    realT diff[4], pointA[4];
    int k;
    for (k = qh_qh.hull_dim; k--;)
    {
        if (center)
            diff[k] = point[k] - center[k];
        else if (normal)
            diff[k] = normal[k];
        else
            diff[k] = 0;
    }
    if (center)
        qh_normalize2(diff, qh_qh.hull_dim, True, nullptr, nullptr);
    for (k = qh_qh.hull_dim; k--;)
        pointA[k] = point[k] + diff[k] * radius;
    qh_printline3geom(fp, point, pointA, color);
}

// 0x001f70b0
void qh_printpointvect2(FILE* fp, pointT* point, coordT* normal, pointT* center, realT radius)
{
    realT red[3] = {1, 0, 0}, yellow[3] = {1, 1, 0};
    qh_printpointvect(fp, point, normal, center, radius, red);
    qh_printpointvect(fp, point, normal, center, -radius, yellow);
}

// 0x001f7130
void qh_printridge(FILE* fp, ridgeT* ridge)
{
    fprintf(fp, "     - r%d", ridge->id);
    if (ridge->tested)
        fprintf(fp, " tested");
    if (ridge->nonconvex)
        fprintf(fp, " nonconvex");
    fprintf(fp, "\n");
    qh_printvertices(fp, "           vertices:", ridge->vertices);
    if (ridge->top && ridge->bottom)
        fprintf(fp, "           between f%d and f%d\n", ridge->top->id, ridge->bottom->id);
}

// 0x001f71d0
void qh_printspheres(FILE* fp, setT* vertices, realT radius)
{
    vertexT *vertex, **vertexp;
    qh_qh.printoutnum++;
    fprintf(fp, "{appearance {-edge -normal normscale 0} {\nINST geom {define vsphere OFF\n18 32 48\n\n0 0 1\n1 0 0\n0 1 0\n-1 0 0\n0 -1 0\n0 0 "
                "-1\n0.707107 0 0.707107\n0 -0.707107 0.707107\n0.707107 -0.707107 0\n-0.707107 0 0.707107\n-0.707107 -0.707107 0\n0 0.707107 "
                "0.707107\n-0.707107 0.707107 0\n0.707107 0.707107 0\n0.707107 0 -0.707107\n0 0.707107 -0.707107\n-0.707107 0 -0.707107\n0 -0.707107 "
                "-0.707107\n\n3 0 6 11\n3 0 7 6 \n3 0 9 7 \n3 0 11 9\n3 1 6 8 \n3 1 8 14\n3 1 13 6\n3 1 14 13\n3 2 11 13\n3 2 12 11\n3 2 13 15\n3 2 "
                "15 12\n3 3 9 12\n3 3 10 9\n3 3 12 16\n3 3 16 10\n3 4 7 10\n3 4 8 7\n3 4 10 17\n3 4 17 8\n3 5 14 17\n3 5 15 14\n3 5 16 15\n3 5 17 "
                "16\n3 6 13 11\n3 7 8 6\n3 9 10 7\n3 11 12 9\n3 14 8 17\n3 15 13 14\n3 16 12 15\n3 17 10 16\n} transforms { TLIST\n");
    for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
    {
        fprintf(fp, "%8.4g 0 0 0 # v%d\n 0 %8.4g 0 0\n0 0 %8.4g 0\n", radius, vertex->id, radius, radius);
        qh_printpoint3(fp, vertex->point);
        fprintf(fp, "1\n");
    }
    fprintf(fp, "}}}\n");
}

// 0x001f7270
void qh_printvdiagram(FILE* fp, int format, facetT* facetlist, setT* facets, boolT printall)
{
    setT* vertices;
    int totcount, numcenters;
    boolT islower;
    qh_RIDGE innerouter = qh_RIDGEall;
    printvridgeT printvridge = nullptr;
    if (format == qh_PRINTvertices)
    {
        innerouter = qh_RIDGEall;
        printvridge = qh_printvridge;
    }
    else if (format == qh_PRINTinner)
    {
        innerouter = qh_RIDGEinner;
        printvridge = qh_printvnorm;
    }
    else if (format == qh_PRINTouter)
    {
        innerouter = qh_RIDGEouter;
        printvridge = qh_printvnorm;
    }
    else
    {
        fprintf(qh_qh.ferr, "qh_printvdiagram: unknown print format %d.\n", format);
        qh_errexit(qh_ERRinput, nullptr, nullptr);
    }
    vertices = qh_markvoronoi(facetlist, facets, printall, &islower, &numcenters);
    totcount = qh_printvdiagram2(nullptr, nullptr, vertices, innerouter, False);
    fprintf(fp, "%d\n", totcount);
    totcount = qh_printvdiagram2(fp, printvridge, vertices, innerouter, True);
    qh_settempfree(&vertices);
}

// 0x001f5770
int qh_printvdiagram2(FILE* fp, printvridgeT printvridge, setT* vertices, qh_RIDGE innerouter, boolT inorder)
{
    int totcount = 0;
    int vertex_i, vertex_n;
    vertexT* vertex;
    for (vertex = qh_qh.vertex_list; vertex && vertex->next; vertex = vertex->next)
        vertex->seen = False;
    if ((vertex = nullptr, vertices))
        for (vertex_i = 0, vertex = static_cast<vertexT*>((vertices)->e[0].p), vertex_n = qh_setsize(vertices); vertex_i < vertex_n;
             vertex = static_cast<vertexT*>((vertices)->e[++vertex_i].p))
        {
            if (vertex)
            {
                totcount += qh_eachvoronoi(fp, printvridge, vertex, !qh_ALL, innerouter, inorder);
            }
        }
    return totcount;
}

// 0x001f5810
void qh_printvertex(FILE* fp, vertexT* vertex)
{
    pointT* point;
    int k;
    facetT *neighbor, **neighborp;
    realT r;
    if (!vertex)
    {
        fprintf(fp, "  NULLvertex\n");
        return;
    }
    fprintf(fp, "- p%d (v%d):", qh_pointid(vertex->point), vertex->id);
    point = vertex->point;
    if (point)
    {
        for (k = qh_qh.hull_dim; k--;)
        {
            r = *point++;
            fprintf(fp, " %5.2g", r);
        }
    }
    if (vertex->deleted)
        fprintf(fp, " deleted");
    if (vertex->delridge)
        fprintf(fp, " ridgedeleted");
    fprintf(fp, "\n");
    if (vertex->neighbors)
    {
        fprintf(fp, "  neighbors:");
        for (neighborp = qh_setelems<facetT>(vertex->neighbors); (neighbor = *neighborp++);)
            fprintf(fp, " f%d", neighbor->id);
        fprintf(fp, "\n");
    }
}

// 0x001f7330
void qh_printvertexlist(FILE* fp, const char* string, facetT* facetlist, setT* facets, boolT printall)
{
    vertexT *vertex, **vertexp;
    setT* vertices;
    vertices = qh_facetvertices(facetlist, facets, printall);
    fputs(string, fp);
    for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
        qh_printvertex(fp, vertex);
    qh_settempfree(&vertices);
}

// 0x001f5930
void qh_printvertices(FILE* fp, const char* string, setT* vertices)
{
    vertexT *vertex, **vertexp;
    fputs(string, fp);
    for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
        fprintf(fp, " p%d (v%d)", qh_pointid(vertex->point), vertex->id);
    fprintf(fp, "\n");
}

// 0x001f73a0
void qh_printvneighbors(FILE* fp, facetT* facetlist, setT* facets, boolT printall)
{
    int numfacets, numsimplicial, numridges, totneighbors, numneighbors, numcoplanars;
    setT *vertices, *vertex_points, *coplanar_points;
    int numpoints = qh_qh.num_points + qh_setsize(qh_qh.other_points);
    vertexT *vertex, **vertexp;
    int vertex_i, vertex_n;
    facetT *facet, **facetp, *neighbor, **neighborp;
    pointT *point, **pointp;
    qh_countfacets(facetlist, facets, printall, &numfacets, &numsimplicial, &totneighbors, &numridges, &numcoplanars);
    fprintf(fp, "%d\n", numpoints);
    qh_vertexneighbors();
    vertices = qh_facetvertices(facetlist, facets, printall);
    vertex_points = qh_settemp(numpoints);
    coplanar_points = qh_settemp(numpoints);
    qh_setzero(vertex_points, 0, numpoints);
    qh_setzero(coplanar_points, 0, numpoints);
    for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
        qh_point_add(vertex_points, vertex->point, vertex);
    for (facet = facetlist; facet && facet->next; facet = facet->next)
    {
        for (pointp = qh_setelems<pointT>(facet->coplanarset); (point = *pointp++);)
            qh_point_add(coplanar_points, point, facet);
    }
    for (facetp = qh_setelems<facetT>(facets); (facet = *facetp++);)
    {
        for (pointp = qh_setelems<pointT>(facet->coplanarset); (point = *pointp++);)
            qh_point_add(coplanar_points, point, facet);
    }
    if ((vertex = nullptr, vertex_points))
        for (vertex_i = 0, vertex = static_cast<vertexT*>((vertex_points)->e[0].p), vertex_n = qh_setsize(vertex_points); vertex_i < vertex_n;
             vertex = static_cast<vertexT*>((vertex_points)->e[++vertex_i].p))
        {
            if (vertex)
            {
                numneighbors = qh_setsize(vertex->neighbors);
                fprintf(fp, "%d", numneighbors);
                if (qh_qh.hull_dim == 3)
                    qh_order_vertexneighbors(vertex);
                else if (qh_qh.hull_dim >= 4)
                    PCQsort(reinterpret_cast<facetT**>(&(vertex->neighbors)->e[0].p), numneighbors, sizeof(facetT*), qh_compare_facetvisit);
                for (neighborp = qh_setelems<facetT>(vertex->neighbors); (neighbor = *neighborp++);)
                    fprintf(fp, " %d", neighbor->visitid ? neighbor->visitid - 1 : -neighbor->id);
                fprintf(fp, "\n");
            }
            else if ((facet = SETelem_<facetT>(coplanar_points, vertex_i)))
                fprintf(fp, "1 %d\n", facet->visitid ? facet->visitid - 1 : -facet->id);
            else
                fprintf(fp, "0\n");
        }
    qh_settempfree(&coplanar_points);
    qh_settempfree(&vertex_points);
    qh_settempfree(&vertices);
}

// 0x001f7630
void qh_printvoronoi(FILE* fp, int format, facetT* facetlist, setT* facets, boolT printall)
{
    int k, numcenters, numvertices = 0, numneighbors, numinf, vid = 1, vertex_i, vertex_n;
    facetT *facet, **facetp, *neighbor, **neighborp;
    setT* vertices;
    vertexT* vertex;
    boolT islower;
    unsigned int numfacets = (unsigned int)qh_qh.num_facets;
    vertices = qh_markvoronoi(facetlist, facets, printall, &islower, &numcenters);
    if ((vertex = nullptr, vertices))
        for (vertex_i = 0, vertex = static_cast<vertexT*>((vertices)->e[0].p), vertex_n = qh_setsize(vertices); vertex_i < vertex_n;
             vertex = static_cast<vertexT*>((vertices)->e[++vertex_i].p))
        {
            if (vertex)
            {
                numvertices++;
                numneighbors = numinf = 0;
                for (neighborp = qh_setelems<facetT>(vertex->neighbors); (neighbor = *neighborp++);)
                {
                    if (neighbor->visitid == 0)
                        numinf = 1;
                    else if (neighbor->visitid < numfacets)
                        numneighbors++;
                }
                if (numinf && !numneighbors)
                {
                    (vertices)->e[vertex_i].p = nullptr;
                    numvertices--;
                }
            }
        }
    if (format == qh_PRINTgeom)
        fprintf(fp, "{appearance {+edge -face} OFF %d %d 1 # Voronoi centers and cells\n", numcenters, numvertices);
    else
        fprintf(fp, "%d\n%d %d 1\n", qh_qh.hull_dim - 1, numcenters, qh_setsize(vertices));
    if (format == qh_PRINTgeom)
    {
        for (k = qh_qh.hull_dim - 1; k--;)
            fprintf(fp, qh_REAL_1, 0.0);
        fprintf(fp, " 0 # infinity not used\n");
    }
    else
    {
        for (k = qh_qh.hull_dim - 1; k--;)
            fprintf(fp, qh_REAL_1, qh_INFINITE);
        fprintf(fp, "\n");
    }
    for (facet = facetlist; facet && facet->next; facet = facet->next)
    {
        if (facet->visitid && facet->visitid < numfacets)
        {
            if (format == qh_PRINTgeom)
                fprintf(fp, "# %d f%d\n", vid++, facet->id);
            qh_printcenter(fp, format, nullptr, facet);
        }
    }
    for (facetp = qh_setelems<facetT>(facets); (facet = *facetp++);)
    {
        if (facet->visitid && facet->visitid < numfacets)
        {
            if (format == qh_PRINTgeom)
                fprintf(fp, "# %d f%d\n", vid++, facet->id);
            qh_printcenter(fp, format, nullptr, facet);
        }
    }
    if ((vertex = nullptr, vertices))
        for (vertex_i = 0, vertex = static_cast<vertexT*>((vertices)->e[0].p), vertex_n = qh_setsize(vertices); vertex_i < vertex_n;
             vertex = static_cast<vertexT*>((vertices)->e[++vertex_i].p))
        {
            numneighbors = 0;
            numinf = 0;
            if (vertex)
            {
                if (qh_qh.hull_dim == 3)
                    qh_order_vertexneighbors(vertex);
                else if (qh_qh.hull_dim >= 4)
                    PCQsort(reinterpret_cast<vertexT**>(&(vertex->neighbors)->e[0].p), qh_setsize(vertex->neighbors), sizeof(facetT*),
                          qh_compare_facetvisit);
                for (neighborp = qh_setelems<facetT>(vertex->neighbors); (neighbor = *neighborp++);)
                {
                    if (neighbor->visitid == 0)
                        numinf = 1;
                    else if (neighbor->visitid < numfacets)
                        numneighbors++;
                }
            }
            if (format == qh_PRINTgeom)
            {
                if (vertex)
                {
                    fprintf(fp, "%d", numneighbors);
                    if (vertex)
                    {
                        for (neighborp = qh_setelems<facetT>(vertex->neighbors); (neighbor = *neighborp++);)
                        {
                            if (neighbor->visitid && neighbor->visitid < numfacets)
                                fprintf(fp, " %d", neighbor->visitid);
                        }
                    }
                    fprintf(fp, " # p%d (v%d)\n", vertex_i, vertex->id);
                }
                else
                    fprintf(fp, " # p%d is coplanar or isolated\n", vertex_i);
            }
            else
            {
                if (numinf)
                    numneighbors++;
                fprintf(fp, "%d", numneighbors);
                if (vertex)
                {
                    for (neighborp = qh_setelems<facetT>(vertex->neighbors); (neighbor = *neighborp++);)
                    {
                        if (neighbor->visitid == 0)
                        {
                            if (numinf)
                            {
                                numinf = 0;
                                fprintf(fp, " %d", neighbor->visitid);
                            }
                        }
                        else if (neighbor->visitid < numfacets)
                            fprintf(fp, " %d", neighbor->visitid);
                    }
                }
                fprintf(fp, "\n");
            }
        }
    if (format == qh_PRINTgeom)
        fprintf(fp, "}\n");
    qh_settempfree(&vertices);
}

// 0x001f59a0
void qh_printvnorm(FILE* fp, vertexT* vertex, vertexT* vertexA, setT* centers, boolT unbounded)
{
    pointT* normal;
    realT offset;
    int k;
    normal = qh_detvnorm(vertex, vertexA, centers, &offset);
    fprintf(fp, "%d %d %d ", 2 + qh_qh.hull_dim, qh_pointid(vertex->point), qh_pointid(vertexA->point));
    for (k = 0; k < qh_qh.hull_dim - 1; k++)
        fprintf(fp, qh_REAL_1, normal[k]);
    fprintf(fp, qh_REAL_1, offset);
    fprintf(fp, "\n");
}

// 0x001f5a50
void qh_printvridge(FILE* fp, vertexT* vertex, vertexT* vertexA, setT* centers, boolT unbounded)
{
    facetT *facet, **facetp;
    fprintf(fp, "%d %d %d", qh_setsize(centers) + 2, qh_pointid(vertex->point), qh_pointid(vertexA->point));
    for (facetp = qh_setelems<facetT>(centers); (facet = *facetp++);)
        fprintf(fp, " %d", facet->visitid);
    fprintf(fp, "\n");
}

// 0x001f5ae0
void qh_projectdim3(pointT* source, pointT* destination)
{
    int i, k;
    for (k = 0, i = 0; k < qh_qh.hull_dim; k++)
    {
        if (qh_qh.hull_dim == 4)
        {
            if (k != qh_qh.DROPdim)
                destination[i++] = source[k];
        }
        else if (k == qh_qh.DROPdim)
            destination[i++] = 0;
        else
            destination[i++] = source[k];
    }
    while (i < 3)
        destination[i++] = 0.0;
}

// 0x001f5b50
void qh_setfeasible(int dim)
{
    int tokcount = 0;
    char* s;
    coordT *coords, value;
    if (!(s = qh_qh.feasible_string))
    {
        fprintf(qh_qh.ferr, "qhull input error: halfspace intersection needs a feasible point.\nEither prepend the input with 1 point or use "
                            "'Hn,n,n'.  See manual.\n");
        qh_errexit(qh_ERRinput, nullptr, nullptr);
    }
    if (!(qh_qh.feasible_point = (pointT*)MeMemory.Create(dim * sizeof(coordT))))
    {
        fprintf(qh_qh.ferr, "qhull error: insufficient memory for 'Hn,n,n'\n");
        qh_errexit(qh_ERRmem, nullptr, nullptr);
    }
    coords = qh_qh.feasible_point;
    while (*s)
    {
        value = qh_strtod(s, &s);
        if (++tokcount > dim)
        {
            fprintf(qh_qh.ferr, "qhull input warning: more coordinates for 'H%s' than dimension %d\n", qh_qh.feasible_string, dim);
            break;
        }
        *(coords++) = value;
        if (*s)
            s++;
    }
    while (++tokcount <= dim)
        *(coords++) = 0.0;
}

// 0x001f5c30
boolT qh_skipfacet(facetT* facet)
{
    facetT *neighbor, **neighborp;
    if (qh_qh.PRINTneighbors)
    {
        if (facet->good)
            return !qh_qh.PRINTgood;
        for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
        {
            if (neighbor->good)
                return False;
        }
        return True;
    }
    else if (qh_qh.PRINTgood)
        return !facet->good;
    else if (!facet->normal)
        return True;
    return (!qh_inthresholds(facet->normal, nullptr));
}
