// qhull's facet merging (merge.c)

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "PCSort.h"
#include "Qhull.h"

static int qh_compareangle(const void* p1, const void* p2);
static int qh_comparemerge(const void* p1, const void* p2);
static int qh_comparevisit(const void* p1, const void* p2);

// 0x001e2720
void qh_premerge(vertexT* apex, realT maxcentrum, realT maxangle)
{
    boolT othermerge = False;
    facetT* newfacet;
    if (qh_qh.ZEROcentrum && qh_checkzero(!qh_ALL))
        return;
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_premerge: premerge centrum %2.2g angle %2.2g for apex v%d facetlist f%d\n", maxcentrum, maxangle, apex->id,
                getid_(qh_qh.newfacet_list));
    if (qh_qh.IStracing >= 4 && qh_qh.num_facets < 50)
        qh_printlists();
    qh_qh.centrum_radius = maxcentrum;
    qh_qh.cos_max = maxangle;
    qh_qh.degen_mergeset = qh_settemp(qh_qh.TEMPsize);
    qh_qh.facet_mergeset = qh_settemp(qh_qh.TEMPsize);
    if (qh_qh.hull_dim >= 3)
    {
        qh_mark_dupridges(qh_qh.newfacet_list);
        qh_mergecycle_all(qh_qh.newfacet_list, &othermerge);
        qh_forcedmerges(&othermerge);
        for (newfacet = qh_qh.newfacet_list; newfacet && newfacet->next; newfacet = newfacet->next)
        {
            if (!newfacet->simplicial && !newfacet->mergeridge)
                qh_degen_redundant_neighbors(newfacet, nullptr);
        }
        if (qh_merge_degenredundant())
            othermerge = True;
    }
    else
        qh_mergecycle_all(qh_qh.newfacet_list, &othermerge);
    qh_flippedmerges(qh_qh.newfacet_list, &othermerge);
    if (!qh_qh.MERGEexact || zval_(Ztotmerge))
    {
        zinc_(Zpremergetot);
        qh_qh.POSTmerging = False;
        qh_getmergeset_initial(qh_qh.newfacet_list);
        qh_all_merges(othermerge, False);
    }
    qh_settempfree(&qh_qh.facet_mergeset);
    qh_settempfree(&qh_qh.degen_mergeset);
}

// 0x001e28e0
void qh_postmerge(const char* reason, realT maxcentrum, realT maxangle, boolT vneighbors)
{
    facetT* newfacet;
    boolT othermerges = False;
    vertexT* vertex;
    if (qh_qh.REPORTfreq || qh_qh.IStracing)
    {
        qh_buildtracing(nullptr, nullptr);
        qh_printsummary(qh_qh.ferr);
        if (qh_qh.PRINTstatistics)
            qh_printallstatistics(qh_qh.ferr, "reason");
        fprintf(qh_qh.ferr, "\n%s with 'C%.2g' and 'A%.2g'\n", reason, maxcentrum, maxangle);
    }
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_postmerge: postmerge.  test vneighbors? %d\n", vneighbors);
    qh_qh.centrum_radius = maxcentrum;
    qh_qh.cos_max = maxangle;
    qh_qh.POSTmerging = True;
    qh_qh.degen_mergeset = qh_settemp(qh_qh.TEMPsize);
    qh_qh.facet_mergeset = qh_settemp(qh_qh.TEMPsize);
    if (qh_qh.visible_list != qh_qh.facet_list)
    {
        qh_qh.NEWfacets = True;
        qh_qh.visible_list = qh_qh.newfacet_list = qh_qh.facet_list;
        for (newfacet = qh_qh.newfacet_list; newfacet && newfacet->next; newfacet = newfacet->next)
        {
            newfacet->newfacet = True;
            if (!newfacet->simplicial)
                newfacet->newmerge = True;
            zinc_(Zpostfacets);
        }
        qh_qh.newvertex_list = qh_qh.vertex_list;
        for (vertex = qh_qh.vertex_list; vertex && vertex->next; vertex = vertex->next)
            vertex->newlist = True;
        if (qh_qh.VERTEXneighbors)
        {
            for (vertex = qh_qh.vertex_list; vertex && vertex->next; vertex = vertex->next)
                vertex->delridge = True;
            if (qh_qh.MERGEexact)
            {
                if (qh_qh.hull_dim <= qh_DIMreduceBuild)
                    qh_reducevertices();
            }
        }
        if (!qh_qh.PREmerge && !qh_qh.MERGEexact)
            qh_flippedmerges(qh_qh.newfacet_list, &othermerges);
    }
    qh_getmergeset_initial(qh_qh.newfacet_list);
    qh_all_merges(False, vneighbors);
    qh_settempfree(&qh_qh.facet_mergeset);
    qh_settempfree(&qh_qh.degen_mergeset);
}

// 0x001e2200
void qh_all_merges(boolT othermerge, boolT vneighbors)
{
    facetT *facet1, *facet2;
    mergeT* merge;
    boolT wasmerge = True, isreduce;
    vertexT* vertex;
    mergeType mergetype;
    int numcoplanar = 0, numconcave = 0, numdegenredun = 0, numnewmerges = 0;
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_all_merges: starting to merge facets beginning from f%d\n", getid_(qh_qh.newfacet_list));
    while (True)
    {
        wasmerge = False;
        while (qh_setsize(qh_qh.facet_mergeset))
        {
            while ((merge = (mergeT*)qh_setdellast(qh_qh.facet_mergeset)))
            {
                facet1 = merge->facet1;
                facet2 = merge->facet2;
                mergetype = merge->type;
                qh_memfree_(merge, sizeof(mergeT));
                if (facet1->visible || facet2->visible)
                    continue;
                if ((facet1->newfacet && !facet1->tested) || (facet2->newfacet && !facet2->tested))
                {
                    if (qh_qh.MERGEindependent && mergetype <= MRGanglecoplanar)
                        continue;
                }
                qh_merge_nonconvex(facet1, facet2, mergetype);
                numdegenredun += qh_merge_degenredundant();
                numnewmerges++;
                wasmerge = True;
                if (mergetype == MRGconcave)
                    numconcave++;
                else
                    numcoplanar++;
            }
            if (qh_qh.POSTmerging && qh_qh.hull_dim <= qh_DIMreduceBuild && numnewmerges > qh_MAXnewmerges)
            {
                numnewmerges = 0;
                qh_reducevertices();
            }
            qh_getmergeset(qh_qh.newfacet_list);
        }
        if (qh_qh.VERTEXneighbors)
        {
            isreduce = False;
            if (qh_qh.hull_dim >= 4 && qh_qh.POSTmerging)
            {
                for (vertex = qh_qh.vertex_list; vertex && vertex->next; vertex = vertex->next)
                    vertex->delridge = True;
                isreduce = True;
            }
            if ((wasmerge || othermerge) && (!qh_qh.MERGEexact || qh_qh.POSTmerging) && qh_qh.hull_dim <= qh_DIMreduceBuild)
            {
                othermerge = False;
                isreduce = True;
            }
            if (isreduce)
            {
                if (qh_reducevertices())
                {
                    qh_getmergeset(qh_qh.newfacet_list);
                    continue;
                }
            }
        }
        if (vneighbors && qh_test_vneighbors())
            continue;
        break;
    }
    if (qh_qh.CHECKfrequently && !qh_qh.MERGEexact)
    {
        qh_qh.old_randomdist = qh_qh.RANDOMdist;
        qh_qh.RANDOMdist = False;
        qh_checkconvex(qh_qh.newfacet_list, qh_ALGORITHMfault);
        qh_qh.RANDOMdist = qh_qh.old_randomdist;
    }
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_all_merges: merged %d coplanar facets %d concave facets and %d degen or redundant facets.\n", numcoplanar, numconcave,
                numdegenredun);
    if (qh_qh.IStracing >= 4 && qh_qh.num_facets < 50)
        qh_printlists();
}

// 0x001dd0d0
void qh_appendmergeset(facetT* facet, facetT* neighbor, mergeType mergetype, realT* angle)
{
    mergeT *merge, *lastmerge;
    if (facet->redundant)
        return;
    if (facet->degenerate && mergetype == MRGdegen)
        return;
    merge = static_cast<mergeT*>(qh_memalloc_(sizeof(mergeT)));
    merge->facet1 = facet;
    merge->facet2 = neighbor;
    merge->type = mergetype;
    if (angle && qh_qh.ANGLEmerge)
        merge->angle = *angle;
    if (mergetype < MRGdegen)
        qh_setappend(&(qh_qh.facet_mergeset), merge);
    else if (mergetype == MRGdegen)
    {
        facet->degenerate = True;
        if (!(lastmerge = (mergeT*)qh_setlast(qh_qh.degen_mergeset)) || lastmerge->type == MRGdegen)
            qh_setappend(&(qh_qh.degen_mergeset), merge);
        else
            qh_setaddnth(&(qh_qh.degen_mergeset), 0, merge);
    }
    else
    {
        facet->redundant = True;
        qh_setappend(&(qh_qh.degen_mergeset), merge);
    }
}

// 0x001dd1c0
setT* qh_basevertices(facetT* samecycle)
{
    facetT* same;
    vertexT *apex, *vertex, **vertexp;
    setT* vertices = qh_settemp(qh_qh.TEMPsize);
    apex = SETfirst_<vertexT>(samecycle->vertices);
    apex->visitid = ++qh_qh.vertex_visit;
    for (same = samecycle->f.samecycle; same; same = (same == samecycle ? nullptr : same->f.samecycle))
    {
        if (same->mergeridge)
            continue;
        for (vertexp = qh_setelems<vertexT>(same->vertices); (vertex = *vertexp++);)
        {
            if (vertex->visitid != qh_qh.vertex_visit)
            {
                qh_setappend(&vertices, vertex);
                vertex->visitid = qh_qh.vertex_visit;
                vertex->seen = False;
            }
        }
    }
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_basevertices: found %d vertices\n", qh_setsize(vertices));
    return vertices;
}

// 0x001dd2a0
boolT qh_checkzero(boolT testall)
{
    facetT *facet, *neighbor, **neighborp;
    facetT *horizon, *facetlist;
    int neighbor_i;
    vertexT *vertex, **vertexp;
    realT dist;
    if (testall)
        facetlist = qh_qh.facet_list;
    else
    {
        facetlist = qh_qh.newfacet_list;
        for (facet = facetlist; facet && facet->next; facet = facet->next)
        {
            horizon = SETfirst_<facetT>(facet->neighbors);
            if (!horizon->simplicial)
                goto LABELproblem;
            if (facet->flipped || facet->dupridge || !facet->normal)
                goto LABELproblem;
        }
        if (qh_qh.MERGEexact && qh_qh.ZEROall_ok)
        {
            if (qh_qh.IStracing >= 2)
                fprintf(qh_qh.ferr, "qh_checkzero: skip convexity check until first pre-merge\n");
            return True;
        }
    }
    for (facet = facetlist; facet && facet->next; facet = facet->next)
    {
        qh_qh.vertex_visit++;
        neighbor_i = 0;
        horizon = nullptr;
        for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
        {
            if (!neighbor_i && !testall)
            {
                horizon = neighbor;
                neighbor_i++;
                continue;
            }
            vertex = SETelem_<vertexT>(facet->vertices, neighbor_i++);
            vertex->visitid = qh_qh.vertex_visit;
            zinc_(Zdistzero);
            qh_distplane(vertex->point, neighbor, &dist);
            if (dist >= -qh_qh.DISTround)
            {
                qh_qh.ZEROall_ok = False;
                if (!qh_qh.MERGEexact || testall || dist > qh_qh.DISTround)
                    goto LABELnonconvex;
            }
        }
        if (!testall)
        {
            for (vertexp = qh_setelems<vertexT>(horizon->vertices); (vertex = *vertexp++);)
            {
                if (vertex->visitid != qh_qh.vertex_visit)
                {
                    zinc_(Zdistzero);
                    qh_distplane(vertex->point, facet, &dist);
                    if (dist >= -qh_qh.DISTround)
                    {
                        qh_qh.ZEROall_ok = False;
                        if (!qh_qh.MERGEexact || dist > qh_qh.DISTround)
                            goto LABELnonconvex;
                    }
                    break;
                }
            }
        }
    }
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_checkzero: facets are %s\n",
                (qh_qh.MERGEexact && !testall) ? "not concave, flipped, or duplicate ridged" : "clearly convex");
    return True;
LABELproblem:
    qh_qh.ZEROall_ok = False;
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_checkzero: facet f%d needs pre-merging\n", facet->id);
    return False;
LABELnonconvex:
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_checkzero: facet f%d and f%d are not clearly convex.  v%d dist %.2g\n", facet->id, neighbor->id, vertex->id, dist);
    return False;
}

// 0x001dd580
static int qh_compareangle(const void* p1, const void* p2)
{
    mergeT *a = *((mergeT**)p1), *b = *((mergeT**)p2);
    return ((a->angle > b->angle) ? 1 : -1);
}

// 0x001dd5b0
static int qh_comparemerge(const void* p1, const void* p2)
{
    mergeT *a = *((mergeT**)p1), *b = *((mergeT**)p2);
    return (a->type - b->type);
}

// 0x001dd5d0
static int qh_comparevisit(const void* p1, const void* p2)
{
    vertexT *a = *((vertexT**)p1), *b = *((vertexT**)p2);
    return (a->visitid - b->visitid);
}

// 0x001dd5f0
void qh_copynonconvex(ridgeT* atridge)
{
    facetT *facet, *otherfacet;
    ridgeT *ridge, **ridgep;
    facet = atridge->top;
    otherfacet = atridge->bottom;
    for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
    {
        if (otherfacet == otherfacet_(ridge, facet) && ridge != atridge)
        {
            ridge->nonconvex = True;
            if (qh_qh.IStracing >= 4)
                fprintf(qh_qh.ferr, "qh_copynonconvex: moved nonconvex flag from r%d to r%d\n", atridge->id, ridge->id);
            break;
        }
    }
}

// 0x001dd670
void qh_degen_redundant_facet(facetT* facet)
{
    vertexT *vertex, **vertexp;
    facetT *neighbor, **neighborp;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_degen_redundant_facet: test facet f%d for degen/redundant\n", facet->id);
    for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
    {
        qh_qh.vertex_visit++;
        for (vertexp = qh_setelems<vertexT>(neighbor->vertices); (vertex = *vertexp++);)
            vertex->visitid = qh_qh.vertex_visit;
        for (vertexp = qh_setelems<vertexT>(facet->vertices); (vertex = *vertexp++);)
        {
            if (vertex->visitid != qh_qh.vertex_visit)
                break;
        }
        if (!vertex)
        {
            qh_appendmergeset(facet, neighbor, MRGredundant, nullptr);
            if (qh_qh.IStracing >= 2)
                fprintf(qh_qh.ferr, "qh_degen_redundant_facet: f%d is contained in f%d.  merge\n", facet->id, neighbor->id);
            return;
        }
    }
    if (qh_setsize(facet->neighbors) < qh_qh.hull_dim)
    {
        qh_appendmergeset(facet, facet, MRGdegen, nullptr);
        if (qh_qh.IStracing >= 2)
            fprintf(qh_qh.ferr, "qh_degen_redundant_neighbors: f%d is degenerate.\n", facet->id);
    }
}

// 0x001dd880
void qh_degen_redundant_neighbors(facetT* facet, facetT* delfacet)
{
    vertexT *vertex, **vertexp;
    facetT *neighbor, **neighborp;
    int size;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_degen_redundant_neighbors: test neighbors of f%d with delfacet f%d\n", facet->id, getid_(delfacet));
    if ((size = qh_setsize(facet->neighbors)) < qh_qh.hull_dim)
    {
        qh_appendmergeset(facet, facet, MRGdegen, nullptr);
        if (qh_qh.IStracing >= 2)
            fprintf(qh_qh.ferr, "qh_degen_redundant_neighbors: f%d is degenerate with %d neighbors.\n", facet->id, size);
    }
    if (!delfacet)
        delfacet = facet;
    qh_qh.vertex_visit++;
    for (vertexp = qh_setelems<vertexT>(facet->vertices); (vertex = *vertexp++);)
        vertex->visitid = qh_qh.vertex_visit;
    for (neighborp = qh_setelems<facetT>(delfacet->neighbors); (neighbor = *neighborp++);)
    {
        if (neighbor == facet)
            continue;
        for (vertexp = qh_setelems<vertexT>(neighbor->vertices); (vertex = *vertexp++);)
        {
            if (vertex->visitid != qh_qh.vertex_visit)
                break;
        }
        if (!vertex)
        {
            qh_appendmergeset(neighbor, facet, MRGredundant, nullptr);
            if (qh_qh.IStracing >= 2)
                fprintf(qh_qh.ferr, "qh_degen_redundant_neighbors: f%d is contained in f%d.  merge\n", neighbor->id, facet->id);
        }
    }
    for (neighborp = qh_setelems<facetT>(delfacet->neighbors); (neighbor = *neighborp++);)
    {
        if (neighbor == facet)
            continue;
        if ((size = qh_setsize(neighbor->neighbors)) < qh_qh.hull_dim)
        {
            qh_appendmergeset(neighbor, neighbor, MRGdegen, nullptr);
            if (qh_qh.IStracing >= 2)
                fprintf(qh_qh.ferr, "qh_degen_redundant_neighbors: f%d is degenerate with %d neighbors.  Neighbor of f%d.\n", neighbor->id, size,
                        facet->id);
        }
    }
}

// 0x001e0930
vertexT* qh_find_newvertex(vertexT* oldvertex, setT* vertices, setT* ridges)
{
    vertexT *vertex, **vertexp;
    setT* newridges;
    ridgeT *ridge, **ridgep;
    int size, hashsize;
    int hash;
    if (qh_qh.IStracing >= 4)
    {
        fprintf(qh_qh.ferr, "qh_find_newvertex: find new vertex for v%d from ", oldvertex->id);
        for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
            fprintf(qh_qh.ferr, "v%d ", vertex->id);
        for (ridgep = qh_setelems<ridgeT>(ridges); (ridge = *ridgep++);)
            fprintf(qh_qh.ferr, "r%d ", ridge->id);
        fprintf(qh_qh.ferr, "\n");
    }
    for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
        vertex->visitid = 0;
    for (ridgep = qh_setelems<ridgeT>(ridges); (ridge = *ridgep++);)
    {
        for (vertexp = qh_setelems<vertexT>(ridge->vertices); (vertex = *vertexp++);)
            vertex->visitid++;
    }
    for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
    {
        if (!vertex->visitid)
        {
            qh_setdelnth(vertices, static_cast<int>(reinterpret_cast<void**>(vertexp) - &(vertices)->e[1].p));
            vertexp--;
        }
    }
    qh_qh.vertex_visit += qh_setsize(ridges);
    if (!qh_setsize(vertices))
    {
        if (qh_qh.IStracing >= 4)
            fprintf(qh_qh.ferr, "qh_find_newvertex: vertices not in ridges for v%d\n", oldvertex->id);
        return nullptr;
    }
    PCQsort(reinterpret_cast<vertexT**>(&(vertices)->e[0].p), qh_setsize(vertices), sizeof(vertexT*), qh_comparevisit);
    if (qh_qh.PRINTstatistics)
    {
        size = qh_setsize(vertices);
        zinc_(Zintersect);
        zadd_(Zintersecttot, size);
        zmax_(Zintersectmax, size);
    }
    hashsize = qh_newhashtable(qh_setsize(ridges));
    for (ridgep = qh_setelems<ridgeT>(ridges); (ridge = *ridgep++);)
        qh_hashridge(qh_qh.hash_table, hashsize, ridge, oldvertex);
    for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
    {
        newridges = qh_vertexridges(vertex);
        for (ridgep = qh_setelems<ridgeT>(newridges); (ridge = *ridgep++);)
        {
            if (qh_hashridge_find(qh_qh.hash_table, hashsize, ridge, vertex, oldvertex, &hash))
            {
                zinc_(Zdupridge);
                break;
            }
        }
        qh_settempfree(&newridges);
        if (!ridge)
            break;
    }
    if (vertex)
    {
        if (qh_qh.IStracing >= 2)
            fprintf(qh_qh.ferr, "qh_find_newvertex: found v%d for old v%d from %d vertices and %d ridges.\n", vertex->id, oldvertex->id,
                    qh_setsize(vertices), qh_setsize(ridges));
    }
    else
    {
        zinc_(Zfindfail);
        if (qh_qh.IStracing)
            fprintf(qh_qh.ferr, "qh_find_newvertex: no vertex for renaming v%d (all duplicated ridges) during p%d\n", oldvertex->id,
                    qh_qh.furthest_id);
    }
    qh_setfree(&qh_qh.hash_table);
    return vertex;
}

// 0x001ddbb0
void qh_findbest_test(boolT testcentrum, facetT* facet, facetT* neighbor, facetT** bestfacet, realT* distp, realT* mindistp, realT* maxdistp)
{
    realT mindist, maxdist;
    DOUBLE dist;
    if (testcentrum)
    {
        zinc_(Zbestdist);
        realT centerdist;
        qh_distplane(facet->center, neighbor, &centerdist);
        // pc (engine 0x105e0500): compared unrounded
        dist = static_cast<DOUBLE>(centerdist) * qh_qh.hull_dim;
        if (dist < 0)
        {
            maxdist = 0;
            mindist = static_cast<realT>(dist);
            dist = -dist;
        }
        else
            maxdist = static_cast<realT>(dist);
    }
    else
        dist = qh_getdistance(facet, neighbor, &mindist, &maxdist);
    if (dist < *distp)
    {
        *bestfacet = neighbor;
        *mindistp = mindist;
        *maxdistp = maxdist;
        *distp = static_cast<realT>(dist);
    }
}

// 0x001ddc70
facetT* qh_findbestneighbor(facetT* facet, realT* distp, realT* mindistp, realT* maxdistp)
{
    facetT *neighbor, **neighborp, *bestfacet = nullptr;
    ridgeT *ridge, **ridgep;
    boolT nonconvex = True, testcentrum = False;
    int size = qh_setsize(facet->vertices);
    *distp = REALmax;
    if (size > qh_BESTcentrum2 * qh_qh.hull_dim + qh_BESTcentrum)
    {
        testcentrum = True;
        zinc_(Zbestcentrum);
        if (!facet->center)
            facet->center = qh_getcentrum(facet);
    }
    if (size > qh_qh.hull_dim + qh_BESTnonconvex)
    {
        for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
        {
            if (ridge->nonconvex)
            {
                neighbor = otherfacet_(ridge, facet);
                qh_findbest_test(testcentrum, facet, neighbor, &bestfacet, distp, mindistp, maxdistp);
            }
        }
    }
    if (!bestfacet)
    {
        nonconvex = False;
        for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
            qh_findbest_test(testcentrum, facet, neighbor, &bestfacet, distp, mindistp, maxdistp);
    }
    if (!bestfacet)
    {
        fprintf(qh_qh.ferr, "qhull internal error (qh_findbestneighbor): no neighbors for f%d\n", facet->id);
        qh_errexit(qh_ERRqhull, facet, nullptr);
    }
    if (testcentrum)
        qh_getdistance(facet, bestfacet, mindistp, maxdistp);
    if (qh_qh.IStracing >= 3)
        fprintf(qh_qh.ferr, "qh_findbestneighbor: f%d is best neighbor for f%d testcentrum? %d nonconvex? %d dist %2.2g min %2.2g max %2.2g\n",
                bestfacet->id, facet->id, testcentrum, nonconvex, *distp, *mindistp, *maxdistp);
    return (bestfacet);
}

// 0x001e24b0
void qh_flippedmerges(facetT* facetlist, boolT* wasmerge)
{
    facetT *facet, *neighbor, *facet1;
    realT dist, mindist, maxdist;
    mergeT *merge, **mergep;
    setT* othermerges;
    int nummerge = 0;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_flippedmerges: begin\n");
    for (facet = facetlist; facet && facet->next; facet = facet->next)
    {
        if (facet->flipped && !facet->visible)
            qh_appendmergeset(facet, facet, MRGflip, nullptr);
    }
    othermerges = qh_settemppop();
    qh_qh.facet_mergeset = qh_settemp(qh_qh.TEMPsize);
    qh_settemppush(othermerges);
    for (mergep = qh_setelems<mergeT>(othermerges); (merge = *mergep++);)
    {
        facet1 = merge->facet1;
        if (merge->type != MRGflip || facet1->visible)
            continue;
        if (qh_qh.TRACEmerge - 1 == zval_(Ztotmerge))
            qhmem.IStracing = qh_qh.IStracing = qh_qh.TRACElevel;
        neighbor = qh_findbestneighbor(facet1, &dist, &mindist, &maxdist);
        if (qh_qh.IStracing)
            fprintf(qh_qh.ferr, "qh_flippedmerges: merge flipped f%d into f%d dist %2.2g during p%d\n", facet1->id, neighbor->id, dist,
                    qh_qh.furthest_id);
        qh_mergefacet(facet1, neighbor, &mindist, &maxdist, !qh_MERGEapex);
        nummerge++;
        if (qh_qh.PRINTstatistics)
        {
            zinc_(Zflipped);
            wadd_(Wflippedtot, dist);
            wmax_(Wflippedmax, dist);
        }
        qh_merge_degenredundant();
    }
    for (mergep = qh_setelems<mergeT>(othermerges); (merge = *mergep++);)
    {
        if (merge->facet1->visible || merge->facet2->visible)
            qh_memfree(merge, sizeof(mergeT));
        else
            qh_setappend(&qh_qh.facet_mergeset, merge);
    }
    qh_settempfree(&othermerges);
    if (nummerge)
        *wasmerge = True;
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_flippedmerges: merged %d flipped facets into a good neighbor\n", nummerge);
}

// 0x001e1600
void qh_forcedmerges(boolT* wasmerge)
{
    facetT *facet1, *facet2;
    mergeT *merge, **mergep;
    realT dist1, dist2, mindist1, mindist2, maxdist1, maxdist2;
    setT* othermerges;
    int nummerge = 0, numflip = 0;
    if (qh_qh.TRACEmerge - 1 == zval_(Ztotmerge))
        qhmem.IStracing = qh_qh.IStracing = qh_qh.TRACElevel;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_forcedmerges: begin\n");
    othermerges = qh_settemppop();
    qh_qh.facet_mergeset = qh_settemp(qh_qh.TEMPsize);
    qh_settemppush(othermerges);
    for (mergep = qh_setelems<mergeT>(othermerges); (merge = *mergep++);)
    {
        if (merge->type != MRGridge)
            continue;
        facet1 = merge->facet1;
        facet2 = merge->facet2;
        while (facet1->visible)
            facet1 = facet1->f.replace;
        while (facet2->visible)
            facet2 = facet2->f.replace;
        if (facet1 == facet2)
            continue;
        if (!qh_setin(facet2->neighbors, facet1))
        {
            fprintf(qh_qh.ferr,
                    "qhull internal error (qh_forcedmerges): f%d and f%d had a duplicate ridge but as f%d and f%d they are no longer neighbors\n",
                    merge->facet1->id, merge->facet2->id, facet1->id, facet2->id);
            qh_errexit2(qh_ERRqhull, facet1, facet2);
        }
        if (qh_qh.TRACEmerge - 1 == zval_(Ztotmerge))
            qhmem.IStracing = qh_qh.IStracing = qh_qh.TRACElevel;
        dist1 = qh_getdistance(facet1, facet2, &mindist1, &maxdist1);
        dist2 = qh_getdistance(facet2, facet1, &mindist2, &maxdist2);
        if (qh_qh.IStracing)
            fprintf(qh_qh.ferr, "qh_forcedmerges: duplicate ridge between f%d and f%d, dist %2.2g and reverse dist %2.2g during p%d\n", facet1->id,
                    facet2->id, dist1, dist2, qh_qh.furthest_id);
        if (dist1 < dist2)
            qh_mergefacet(facet1, facet2, &mindist1, &maxdist1, !qh_MERGEapex);
        else
        {
            qh_mergefacet(facet2, facet1, &mindist2, &maxdist2, !qh_MERGEapex);
            dist1 = dist2;
            facet1 = facet2;
        }
        if (facet1->flipped)
        {
            zinc_(Zmergeflipdup);
            numflip++;
        }
        else
            nummerge++;
        if (qh_qh.PRINTstatistics)
        {
            zinc_(Zduplicate);
            wadd_(Wduplicatetot, dist1);
            wmax_(Wduplicatemax, dist1);
        }
    }
    for (mergep = qh_setelems<mergeT>(othermerges); (merge = *mergep++);)
    {
        if (merge->type == MRGridge)
            qh_memfree(merge, sizeof(mergeT));
        else
            qh_setappend(&qh_qh.facet_mergeset, merge);
    }
    qh_settempfree(&othermerges);
    if (nummerge)
        *wasmerge = True;
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_forcedmerges: merged %d facets and %d flipped facets across duplicated ridges\n", nummerge, numflip);
}

// 0x001dffd0
void qh_getmergeset(facetT* facetlist)
{
    facetT *facet, *neighbor, **neighborp;
    ridgeT *ridge, **ridgep;
    int nummerges;
    nummerges = qh_setsize(qh_qh.facet_mergeset);
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_getmergeset: started.\n");
    qh_qh.visit_id++;
    for (facet = facetlist; facet && facet->next; facet = facet->next)
    {
        if (facet->tested)
            continue;
        facet->visitid = qh_qh.visit_id;
        facet->tested = True;
        for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
            neighbor->seen = False;
        for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
        {
            if (ridge->tested && !ridge->nonconvex)
                continue;
            neighbor = otherfacet_(ridge, facet);
            if (neighbor->seen)
            {
                ridge->tested = True;
                ridge->nonconvex = False;
            }
            else if (neighbor->visitid != qh_qh.visit_id)
            {
                ridge->tested = True;
                ridge->nonconvex = False;
                neighbor->seen = True;
                if (qh_test_appendmerge(facet, neighbor))
                    ridge->nonconvex = True;
            }
        }
    }
    nummerges = qh_setsize(qh_qh.facet_mergeset);
    if (qh_qh.ANGLEmerge)
        PCQsort(reinterpret_cast<mergeT**>(&(qh_qh.facet_mergeset)->e[0].p), nummerges, sizeof(mergeT*), qh_compareangle);
    else
        PCQsort(reinterpret_cast<mergeT**>(&(qh_qh.facet_mergeset)->e[0].p), nummerges, sizeof(mergeT*), qh_comparemerge);
    if (qh_qh.POSTmerging)
    {
        zadd_(Zmergesettot2, nummerges);
    }
    else
    {
        zadd_(Zmergesettot, nummerges);
        zmax_(Zmergesetmax, nummerges);
    }
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_getmergeset: %d merges found\n", nummerges);
}

// 0x001e01a0
void qh_getmergeset_initial(facetT* facetlist)
{
    facetT *facet, *neighbor, **neighborp;
    ridgeT *ridge, **ridgep;
    int nummerges;
    qh_qh.visit_id++;
    for (facet = facetlist; facet && facet->next; facet = facet->next)
    {
        facet->visitid = qh_qh.visit_id;
        facet->tested = True;
        for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
        {
            if (neighbor->visitid != qh_qh.visit_id)
            {
                if (qh_test_appendmerge(facet, neighbor))
                {
                    for (ridgep = qh_setelems<ridgeT>(neighbor->ridges); (ridge = *ridgep++);)
                    {
                        if (facet == otherfacet_(ridge, neighbor))
                        {
                            ridge->nonconvex = True;
                            break;
                        }
                    }
                }
            }
        }
        for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
            ridge->tested = True;
    }
    nummerges = qh_setsize(qh_qh.facet_mergeset);
    if (qh_qh.ANGLEmerge)
        PCQsort(reinterpret_cast<mergeT**>(&(qh_qh.facet_mergeset)->e[0].p), nummerges, sizeof(mergeT*), qh_compareangle);
    else
        PCQsort(reinterpret_cast<mergeT**>(&(qh_qh.facet_mergeset)->e[0].p), nummerges, sizeof(mergeT*), qh_comparemerge);
    if (qh_qh.POSTmerging)
    {
        zadd_(Zmergeinittot2, nummerges);
    }
    else
    {
        zadd_(Zmergeinittot, nummerges);
        zmax_(Zmergeinitmax, nummerges);
    }
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_getmergeset_initial: %d merges found\n", nummerges);
}

// 0x001dde10
void qh_hashridge(setT* hashtable, int hashsize, ridgeT* ridge, vertexT* oldvertex)
{
    int hash;
    ridgeT* ridgeA;
    hash = (int)qh_gethash(hashsize, ridge->vertices, qh_qh.hull_dim - 1, 0, oldvertex);
    while (True)
    {
        if (!(ridgeA = SETelem_<ridgeT>(hashtable, hash)))
        {
            (hashtable)->e[hash].p = ridge;
            break;
        }
        else if (ridgeA == ridge)
            break;
        if (++hash == hashsize)
            hash = 0;
    }
}

// 0x001dde60
ridgeT* qh_hashridge_find(setT* hashtable, int hashsize, ridgeT* ridge, vertexT* vertex, vertexT* oldvertex, int* hashslot)
{
    int hash;
    ridgeT* ridgeA;
    *hashslot = 0;
    zinc_(Zhashridge);
    hash = (int)qh_gethash(hashsize, ridge->vertices, qh_qh.hull_dim - 1, 0, vertex);
    while ((ridgeA = SETelem_<ridgeT>(hashtable, hash)))
    {
        if (ridgeA == ridge)
            *hashslot = -1;
        else
        {
            zinc_(Zhashridgetest);
            if (qh_setequal_except(ridge->vertices, vertex, ridgeA->vertices, oldvertex))
                return ridgeA;
        }
        if (++hash == hashsize)
            hash = 0;
    }
    if (!*hashslot)
        *hashslot = hash;
    return nullptr;
}

// 0x001ddf20
void qh_makeridges(facetT* facet)
{
    facetT *neighbor, **neighborp;
    ridgeT *ridge, **ridgep;
    int neighbor_i, neighbor_n;
    boolT toporient, mergeridge = False;
    if (!facet->simplicial)
        return;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_makeridges: make ridges for f%d\n", facet->id);
    facet->simplicial = False;
    for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
    {
        if (neighbor == qh_MERGEridge)
            mergeridge = True;
        else
            neighbor->seen = False;
    }
    for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
        otherfacet_(ridge, facet)->seen = True;
    if ((neighbor = nullptr, facet->neighbors))
        for (neighbor_i = 0, neighbor = static_cast<facetT*>((facet->neighbors)->e[0].p), neighbor_n = qh_setsize(facet->neighbors);
             neighbor_i < neighbor_n; neighbor = static_cast<facetT*>((facet->neighbors)->e[++neighbor_i].p))
        {
            if (neighbor == qh_MERGEridge)
                continue;
            else if (!neighbor->seen)
            {
                ridge = qh_newridge();
                ridge->vertices = qh_setnew_delnthsorted(facet->vertices, qh_qh.hull_dim, neighbor_i, 0);
                toporient = facet->toporient ^ (neighbor_i & 0x1);
                if (toporient)
                {
                    ridge->top = facet;
                    ridge->bottom = neighbor;
                }
                else
                {
                    ridge->top = neighbor;
                    ridge->bottom = facet;
                }
                qh_setappend(&(facet->ridges), ridge);
                qh_setappend(&(neighbor->ridges), ridge);
            }
        }
    if (mergeridge)
    {
        while (qh_setdel(facet->neighbors, qh_MERGEridge))
            ;
    }
}

// 0x001de080
void qh_mark_dupridges(facetT* facetlist)
{
    facetT *facet, *neighbor, **neighborp;
    int nummerge = 0;
    mergeT *merge, **mergep;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_mark_dupridges: identify duplicate ridges\n");
    for (facet = facetlist; facet && facet->next; facet = facet->next)
    {
        if (facet->dupridge)
        {
            for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
            {
                if (neighbor == qh_MERGEridge)
                {
                    facet->mergeridge = True;
                    continue;
                }
                if (neighbor->dupridge && !qh_setin(neighbor->neighbors, facet))
                {
                    qh_appendmergeset(facet, neighbor, MRGridge, nullptr);
                    facet->mergeridge2 = True;
                    facet->mergeridge = True;
                    nummerge++;
                }
            }
        }
    }
    if (!nummerge)
        return;
    for (facet = facetlist; facet && facet->next; facet = facet->next)
    {
        if (facet->mergeridge && !facet->mergeridge2)
            qh_makeridges(facet);
    }
    for (mergep = qh_setelems<mergeT>(qh_qh.facet_mergeset); (merge = *mergep++);)
    {
        if (merge->type == MRGridge)
        {
            qh_setappend(&merge->facet2->neighbors, merge->facet1);
            qh_makeridges(merge->facet1);
        }
    }
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_mark_dupridges: found %d duplicated ridges\n", nummerge);
}

// 0x001de240
void qh_maydropneighbor(facetT* facet)
{
    ridgeT *ridge, **ridgep;
    realT angledegen = qh_ANGLEdegen;
    facetT *neighbor, **neighborp;
    qh_qh.visit_id++;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_maydropneighbor: test f%d for no ridges to a neighbor\n", facet->id);
    for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
    {
        ridge->top->visitid = qh_qh.visit_id;
        ridge->bottom->visitid = qh_qh.visit_id;
    }
    for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
    {
        if (neighbor->visitid != qh_qh.visit_id)
        {
            if (qh_qh.IStracing)
                fprintf(qh_qh.ferr, "qh_maydropneighbor: facets f%d and f%d are no longer neighbors during p%d\n", facet->id, neighbor->id,
                        qh_qh.furthest_id);
            zinc_(Zdropneighbor);
            qh_setdel(facet->neighbors, neighbor);
            neighborp--;
            qh_setdel(neighbor->neighbors, facet);
            if (qh_setsize(neighbor->neighbors) < qh_qh.hull_dim)
            {
                zinc_(Zdropdegen);
                qh_appendmergeset(neighbor, neighbor, MRGdegen, &angledegen);
                if (qh_qh.IStracing >= 2)
                    fprintf(qh_qh.ferr, "qh_maydropneighbors: f%d is degenerate.\n", neighbor->id);
            }
        }
    }
    if (qh_setsize(facet->neighbors) < qh_qh.hull_dim)
    {
        zinc_(Zdropdegen);
        qh_appendmergeset(facet, facet, MRGdegen, &angledegen);
        if (qh_qh.IStracing >= 2)
            fprintf(qh_qh.ferr, "qh_maydropneighbors: f%d is degenerate.\n", facet->id);
    }
}

// 0x001e18e0
int qh_merge_degenredundant()
{
    int size;
    mergeT* merge;
    facetT *bestneighbor, *facet1, *facet2;
    realT dist, mindist, maxdist;
    vertexT *vertex, **vertexp;
    int nummerges = 0;
    mergeType mergetype;
    while ((merge = (mergeT*)qh_setdellast(qh_qh.degen_mergeset)))
    {
        facet1 = merge->facet1;
        facet2 = merge->facet2;
        mergetype = merge->type;
        qh_memfree(merge, sizeof(mergeT));
        if (facet1->visible)
            continue;
        facet1->degenerate = False;
        facet1->redundant = False;
        if (qh_qh.TRACEmerge - 1 == zval_(Ztotmerge))
            qhmem.IStracing = qh_qh.IStracing = qh_qh.TRACElevel;
        if (mergetype == MRGredundant)
        {
            zinc_(Zneighbor);
            while (facet2->visible)
            {
                if (!facet2->f.replace)
                {
                    fprintf(qh_qh.ferr, "qhull internal error (qh_merge_degenredunant): f%d redundant but f%d has no replacement\n", facet1->id,
                            facet2->id);
                    qh_errexit2(qh_ERRqhull, facet1, facet2);
                }
                facet2 = facet2->f.replace;
            }
            if (facet1 == facet2)
            {
                qh_degen_redundant_facet(facet1);
                continue;
            }
            if (qh_qh.IStracing >= 2)
                fprintf(qh_qh.ferr, "qh_merge_degenredundant: facet f%d is contained in f%d, will merge\n", facet1->id, facet2->id);
            qh_mergefacet(facet1, facet2, nullptr, nullptr, !qh_MERGEapex);
            nummerges++;
        }
        else
        {
            if (!(size = qh_setsize(facet1->neighbors)))
            {
                zinc_(Zdelfacetdup);
                if (qh_qh.IStracing >= 2)
                    fprintf(qh_qh.ferr, "qh_merge_degenredundant: facet f%d has no neighbors.  Deleted\n", facet1->id);
                qh_willdelete(facet1, nullptr);
                for (vertexp = qh_setelems<vertexT>(facet1->vertices); (vertex = *vertexp++);)
                {
                    qh_setdel(vertex->neighbors, facet1);
                    if (!(vertex->neighbors)->e[0].p)
                    {
                        zinc_(Zdegenvertex);
                        if (qh_qh.IStracing >= 2)
                            fprintf(qh_qh.ferr, "qh_merge_degenredundant: deleted v%d because f%d has no neighbors\n", vertex->id, facet1->id);
                        vertex->deleted = True;
                        qh_setappend(&qh_qh.del_vertices, vertex);
                    }
                }
                nummerges++;
            }
            else if (size < qh_qh.hull_dim)
            {
                bestneighbor = qh_findbestneighbor(facet1, &dist, &mindist, &maxdist);
                if (qh_qh.IStracing >= 2)
                    fprintf(qh_qh.ferr, "qh_merge_degenredundant: facet f%d has %d neighbors, merge into f%d dist %2.2g\n", facet1->id, size,
                            bestneighbor->id, dist);
                qh_mergefacet(facet1, bestneighbor, &mindist, &maxdist, !qh_MERGEapex);
                nummerges++;
                if (qh_qh.PRINTstatistics)
                {
                    zinc_(Zdegen);
                    wadd_(Wdegentot, dist);
                    wmax_(Wdegenmax, dist);
                }
            }
        }
    }
    return nummerges;
}

// 0x001e1be0
void qh_merge_nonconvex(facetT* facet1, facetT* facet2, mergeType mergetype)
{
    facetT *bestfacet, *bestneighbor, *neighbor;
    realT dist, dist2, mindist, mindist2, maxdist, maxdist2;
    if (qh_qh.TRACEmerge - 1 == zval_(Ztotmerge))
        qhmem.IStracing = qh_qh.IStracing = qh_qh.TRACElevel;
    if (qh_qh.IStracing >= 3)
        fprintf(qh_qh.ferr, "qh_merge_nonconvex: merge #%d for f%d and f%d type %d\n", zval_(Ztotmerge) + 1, facet1->id, facet2->id, mergetype);
    if (!facet1->newfacet)
    {
        bestfacet = facet2;
        facet2 = facet1;
        facet1 = bestfacet;
    }
    else
        bestfacet = facet1;
    bestneighbor = qh_findbestneighbor(bestfacet, &dist, &mindist, &maxdist);
    neighbor = qh_findbestneighbor(facet2, &dist2, &mindist2, &maxdist2);
    if (dist < dist2)
    {
        qh_mergefacet(bestfacet, bestneighbor, &mindist, &maxdist, !qh_MERGEapex);
    }
    else if (qh_qh.AVOIDold && !facet2->newfacet && ((mindist >= -qh_qh.MAXcoplanar && maxdist <= qh_qh.max_outside) || dist * 1.5 < dist2))
    {
        zinc_(Zavoidold);
        wadd_(Wavoidoldtot, dist);
        wmax_(Wavoidoldmax, dist);
        if (qh_qh.IStracing >= 2)
            fprintf(qh_qh.ferr, "qh_merge_nonconvex: avoid merging old facet f%d dist %2.2g.  Use f%d dist %2.2g instead\n", facet2->id, dist2,
                    facet1->id, dist2);
        qh_mergefacet(bestfacet, bestneighbor, &mindist, &maxdist, !qh_MERGEapex);
    }
    else
    {
        qh_mergefacet(facet2, neighbor, &mindist2, &maxdist2, !qh_MERGEapex);
        dist = dist2;
    }
    if (qh_qh.PRINTstatistics)
    {
        if (mergetype == MRGanglecoplanar)
        {
            zinc_(Zacoplanar);
            wadd_(Wacoplanartot, dist);
            wmax_(Wacoplanarmax, dist);
        }
        else if (mergetype == MRGconcave)
        {
            zinc_(Zconcave);
            wadd_(Wconcavetot, dist);
            wmax_(Wconcavemax, dist);
        }
        else
        {
            zinc_(Zcoplanar);
            wadd_(Wcoplanartot, dist);
            wmax_(Wcoplanarmax, dist);
        }
    }
}

// 0x001e0cd0
void qh_mergecycle(facetT* samecycle, facetT* newfacet)
{
    int traceonce = False, tracerestore = 0;
    vertexT* apex;
    facetT* same;
    if (!qh_qh.VERTEXneighbors)
        qh_vertexneighbors();
    zinc_(Ztotmerge);
    if (qh_qh.REPORTfreq2 && qh_qh.POSTmerging)
    {
        if (zval_(Ztotmerge) > qh_qh.mergereport + qh_qh.REPORTfreq2)
            qh_tracemerging();
    }
    if (qh_qh.TRACEmerge == zval_(Ztotmerge))
        qhmem.IStracing = qh_qh.IStracing = qh_qh.TRACElevel;
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_mergecycle: merge #%d for facets from cycle f%d into coplanar horizon f%d\n", zval_(Ztotmerge), samecycle->id,
                newfacet->id);
    if (newfacet == qh_qh.tracefacet)
    {
        tracerestore = qh_qh.IStracing;
        qh_qh.IStracing = 4;
        fprintf(qh_qh.ferr, "qh_mergecycle: ========= trace merge %d of samecycle %d into trace f%d, furthest is p%d\n", zval_(Ztotmerge),
                samecycle->id, newfacet->id, qh_qh.furthest_id);
        traceonce = True;
    }
    if (qh_qh.IStracing >= 4)
    {
        fprintf(qh_qh.ferr, "  same cycle:");
        for (same = samecycle->f.samecycle; same; same = (same == samecycle ? nullptr : same->f.samecycle))
            fprintf(qh_qh.ferr, " f%d", same->id);
        fprintf(qh_qh.ferr, "\n");
    }
    if (qh_qh.IStracing >= 4)
        qh_errprint("MERGING CYCLE", samecycle, newfacet, nullptr, nullptr);
    apex = SETfirst_<vertexT>(samecycle->vertices);
    qh_makeridges(newfacet);
    qh_mergecycle_neighbors(samecycle, newfacet);
    qh_mergecycle_ridges(samecycle, newfacet);
    qh_mergecycle_vneighbors(samecycle, newfacet);
    if (SETfirst_<vertexT>(newfacet->vertices) != apex)
        qh_setaddnth(&newfacet->vertices, 0, apex);
    if (!newfacet->newfacet)
        qh_newvertices(newfacet->vertices);
    qh_mergecycle_facets(samecycle, newfacet);
    qh_tracemerge(samecycle, newfacet);
    if (traceonce)
    {
        fprintf(qh_qh.ferr, "qh_mergecycle: end of trace facet\n");
        qh_qh.IStracing = tracerestore;
    }
}

// 0x001e1e60
void qh_mergecycle_all(facetT* facetlist, boolT* wasmerge)
{
    facetT *facet, *same, *prev, *horizon;
    facetT *samecycle = nullptr, *nextfacet, *nextsame;
    vertexT *apex, *vertex, **vertexp;
    int cycles = 0, facets, nummerge;
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_mergecycle_all: begin\n");
    for (facet = facetlist; facet && (nextfacet = facet->next); facet = nextfacet)
    {
        if (facet->normal)
            continue;
        if (!facet->mergehorizon)
        {
            fprintf(qh_qh.ferr, "qh_mergecycle_all: f%d without normal\n", facet->id);
            qh_errexit(qh_ERRqhull, facet, nullptr);
        }
        horizon = SETfirst_<facetT>(facet->neighbors);
        if (facet->f.samecycle == facet)
        {
            zinc_(Zonehorizon);
            apex = SETfirst_<vertexT>(facet->vertices);
            for (vertexp = qh_setelems<vertexT>(facet->vertices); (vertex = *vertexp++);)
            {
                if (vertex != apex)
                    vertex->delridge = True;
            }
            horizon->f.newcycle = nullptr;
            qh_mergefacet(facet, horizon, nullptr, nullptr, qh_MERGEapex);
        }
        else
        {
            samecycle = facet;
            facets = 0;
            prev = facet;
            for (same = facet->f.samecycle; same; same = (same == facet ? nullptr : nextsame))
            {
                nextsame = same->f.samecycle;
                if (same->cycledone || same->visible)
                    qh_infiniteloop(same);
                same->cycledone = True;
                if (same->normal)
                {
                    prev->f.samecycle = same->f.samecycle;
                    same->f.samecycle = nullptr;
                }
                else
                {
                    prev = same;
                    facets++;
                }
            }
            while (nextfacet && nextfacet->cycledone)
                nextfacet = nextfacet->next;
            horizon->f.newcycle = nullptr;
            qh_mergecycle(samecycle, horizon);
            nummerge = horizon->nummerge + facets;
            if (nummerge > qh_MAXnummerge)
                horizon->nummerge = qh_MAXnummerge;
            else
                horizon->nummerge = nummerge;
            zinc_(Zcyclehorizon);
            zadd_(Zcyclefacettot, facets);
            zmax_(Zcyclefacetmax, facets);
        }
        cycles++;
    }
    if (cycles)
        *wasmerge = True;
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_mergecycle_all: merged %d same cycles or facets into coplanar horizons\n", cycles);
}

// 0x001e0310
void qh_mergecycle_facets(facetT* samecycle, facetT* newfacet)
{
    facetT *same, *next;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_mergecycle_facets: make newfacet new and samecycle deleted\n");
    qh_removefacet(newfacet);
    qh_appendfacet(newfacet);
    newfacet->newfacet = True;
    newfacet->simplicial = False;
    newfacet->newmerge = True;
    for (same = samecycle->f.samecycle; same; same = (same == samecycle ? nullptr : next))
    {
        next = same->f.samecycle;
        qh_willdelete(same, newfacet);
    }
    if (newfacet->center && qh_setsize(newfacet->vertices) <= qh_qh.hull_dim + qh_MAXnewcentrum)
    {
        qh_memfree(newfacet->center, qh_qh.normal_size);
        newfacet->center = nullptr;
    }
    if (qh_qh.IStracing >= 3)
        fprintf(qh_qh.ferr, "qh_mergecycle_facets: merged facets from cycle f%d into f%d\n", samecycle->id, newfacet->id);
}

// 0x001de500
void qh_mergecycle_neighbors(facetT* samecycle, facetT* newfacet)
{
    facetT *same, *neighbor, **neighborp;
    int delneighbors = 0, newneighbors = 0;
    unsigned int samevisitid;
    ridgeT *ridge, **ridgep;
    samevisitid = ++qh_qh.visit_id;
    for (same = samecycle->f.samecycle; same; same = (same == samecycle ? nullptr : same->f.samecycle))
    {
        if (same->visitid == samevisitid || same->visible)
            qh_infiniteloop(samecycle);
        same->visitid = samevisitid;
    }
    newfacet->visitid = ++qh_qh.visit_id;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_mergecycle_neighbors: delete shared neighbors from newfacet\n");
    for (neighborp = qh_setelems<facetT>(newfacet->neighbors); (neighbor = *neighborp++);)
    {
        if (neighbor->visitid == samevisitid)
        {
            neighborp[-1] = nullptr;
            delneighbors++;
        }
        else
            neighbor->visitid = qh_qh.visit_id;
    }
    qh_setcompact(newfacet->neighbors);
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_mergecycle_neighbors: update neighbors\n");
    for (same = samecycle->f.samecycle; same; same = (same == samecycle ? nullptr : same->f.samecycle))
    {
        for (neighborp = qh_setelems<facetT>(same->neighbors); (neighbor = *neighborp++);)
        {
            if (neighbor->visitid == samevisitid)
                continue;
            if (neighbor->simplicial)
            {
                if (neighbor->visitid != qh_qh.visit_id)
                {
                    qh_setappend(&newfacet->neighbors, neighbor);
                    qh_setreplace(neighbor->neighbors, same, newfacet);
                    newneighbors++;
                    neighbor->visitid = qh_qh.visit_id;
                    for (ridgep = qh_setelems<ridgeT>(neighbor->ridges); (ridge = *ridgep++);)
                    {
                        if (ridge->top == same)
                        {
                            ridge->top = newfacet;
                            break;
                        }
                        else if (ridge->bottom == same)
                        {
                            ridge->bottom = newfacet;
                            break;
                        }
                    }
                }
                else
                {
                    qh_makeridges(neighbor);
                    qh_setdel(neighbor->neighbors, same);
                }
            }
            else
            {
                qh_setdel(neighbor->neighbors, same);
                if (neighbor->visitid != qh_qh.visit_id)
                {
                    qh_setappend(&neighbor->neighbors, newfacet);
                    qh_setappend(&newfacet->neighbors, neighbor);
                    neighbor->visitid = qh_qh.visit_id;
                    newneighbors++;
                }
            }
        }
    }
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_mergecycle_neighbors: deleted %d neighbors and added %d\n", delneighbors, newneighbors);
}

// 0x001de750
void qh_mergecycle_ridges(facetT* samecycle, facetT* newfacet)
{
    facetT *same, *neighbor = nullptr;
    int numold = 0, numnew = 0;
    int neighbor_i, neighbor_n;
    unsigned int samevisitid;
    ridgeT *ridge, **ridgep;
    boolT toporient;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_mergecycle_ridges: delete shared ridges from newfacet\n");
    samevisitid = qh_qh.visit_id - 1;
    for (ridgep = qh_setelems<ridgeT>(newfacet->ridges); (ridge = *ridgep++);)
    {
        neighbor = otherfacet_(ridge, newfacet);
        if (neighbor->visitid == samevisitid)
            ridgep[-1] = nullptr;
    }
    qh_setcompact(newfacet->ridges);
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_mergecycle_ridges: add ridges to newfacet\n");
    for (same = samecycle->f.samecycle; same; same = (same == samecycle ? nullptr : same->f.samecycle))
    {
        for (ridgep = qh_setelems<ridgeT>(same->ridges); (ridge = *ridgep++);)
        {
            if (ridge->top == same)
            {
                ridge->top = newfacet;
                neighbor = ridge->bottom;
            }
            else if (ridge->bottom == same)
            {
                ridge->bottom = newfacet;
                neighbor = ridge->top;
            }
            else if (ridge->top == newfacet || ridge->bottom == newfacet)
            {
                qh_setappend(&newfacet->ridges, ridge);
                numold++;
                continue;
            }
            else
            {
                fprintf(qh_qh.ferr, "qhull internal error (qh_mergecycle_ridges): bad ridge r%d\n", ridge->id);
                qh_errexit(qh_ERRqhull, nullptr, ridge);
            }
            if (neighbor == newfacet)
            {
                qh_setfree(&(ridge->vertices));
                qh_memfree_(ridge, sizeof(ridgeT));
                numold++;
            }
            else if (neighbor->visitid == samevisitid)
            {
                qh_setdel(neighbor->ridges, ridge);
                qh_setfree(&(ridge->vertices));
                qh_memfree_(ridge, sizeof(ridgeT));
                numold++;
            }
            else
            {
                qh_setappend(&newfacet->ridges, ridge);
                numold++;
            }
        }
        if (same->ridges)
            qh_settruncate(same->ridges, 0);
        if (!same->simplicial)
            continue;
        if ((neighbor = nullptr, same->neighbors))
            for (neighbor_i = 0, neighbor = static_cast<facetT*>((same->neighbors)->e[0].p), neighbor_n = qh_setsize(same->neighbors);
                 neighbor_i < neighbor_n; neighbor = static_cast<facetT*>((same->neighbors)->e[++neighbor_i].p))
            {
                if (neighbor->visitid != samevisitid && neighbor->simplicial)
                {
                    ridge = qh_newridge();
                    ridge->vertices = qh_setnew_delnthsorted(same->vertices, qh_qh.hull_dim, neighbor_i, 0);
                    toporient = same->toporient ^ (neighbor_i & 0x1);
                    if (toporient)
                    {
                        ridge->top = newfacet;
                        ridge->bottom = neighbor;
                    }
                    else
                    {
                        ridge->top = neighbor;
                        ridge->bottom = newfacet;
                    }
                    qh_setappend(&(newfacet->ridges), ridge);
                    qh_setappend(&(neighbor->ridges), ridge);
                    numnew++;
                }
            }
    }
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_mergecycle_ridges: found %d old ridges and %d new ones\n", numold, numnew);
}

// 0x001dea20
void qh_mergecycle_vneighbors(facetT* samecycle, facetT* newfacet)
{
    facetT *neighbor, **neighborp;
    unsigned int mergeid;
    vertexT *vertex, **vertexp, *apex;
    setT* vertices;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_mergecycle_vneighbors: update vertex neighbors for newfacet\n");
    mergeid = qh_qh.visit_id - 1;
    newfacet->visitid = mergeid;
    vertices = qh_basevertices(samecycle);
    apex = SETfirst_<vertexT>(samecycle->vertices);
    qh_setappend(&vertices, apex);
    for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
    {
        vertex->delridge = True;
        for (neighborp = qh_setelems<facetT>(vertex->neighbors); (neighbor = *neighborp++);)
        {
            if (neighbor->visitid == mergeid)
                neighborp[-1] = nullptr;
        }
        qh_setcompact(vertex->neighbors);
        qh_setappend(&vertex->neighbors, newfacet);
        if (!(vertex->neighbors)->e[1].p)
        {
            zinc_(Zcyclevertex);
            if (qh_qh.IStracing >= 2)
                fprintf(qh_qh.ferr, "qh_mergecycle_vneighbors: deleted v%d when merging cycle f%d into f%d\n", vertex->id, samecycle->id,
                        newfacet->id);
            qh_setdelsorted(newfacet->vertices, vertex);
            vertex->deleted = True;
            qh_setappend(&qh_qh.del_vertices, vertex);
        }
    }
    qh_settempfree(&vertices);
    if (qh_qh.IStracing >= 3)
        fprintf(qh_qh.ferr, "qh_mergecycle_vneighbors: merged vertices from cycle f%d into f%d\n", samecycle->id, newfacet->id);
}

// 0x001e0ec0
void qh_mergefacet(facetT* facet1, facetT* facet2, realT* mindist, realT* maxdist, boolT mergeapex)
{
    boolT traceonce = False;
    vertexT *vertex, **vertexp;
    int tracerestore = 0, nummerge;
    zinc_(Ztotmerge);
    if (qh_qh.REPORTfreq2 && qh_qh.POSTmerging)
    {
        if (zval_(Ztotmerge) > qh_qh.mergereport + qh_qh.REPORTfreq2)
            qh_tracemerging();
    }
    if (qh_qh.build_cnt >= qh_qh.RERUN)
    {
        if (mindist && (-*mindist > qh_qh.TRACEdist || *maxdist > qh_qh.TRACEdist))
        {
            tracerestore = 0;
            qh_qh.IStracing = qh_qh.TRACElevel;
            traceonce = True;
            fprintf(qh_qh.ferr, "qh_mergefacet: ========= trace wide merge #%d (%2.2g) for f%d into f%d, last point was p%d\n", zval_(Ztotmerge),
                    fmaxf(-*mindist, *maxdist), facet1->id, facet2->id, qh_qh.furthest_id);
        }
        else if (facet1 == qh_qh.tracefacet || facet2 == qh_qh.tracefacet)
        {
            tracerestore = qh_qh.IStracing;
            qh_qh.IStracing = 4;
            traceonce = True;
            fprintf(qh_qh.ferr, "qh_mergefacet: ========= trace merge #%d involving f%d, furthest is p%d\n", zval_(Ztotmerge), qh_qh.tracefacet_id,
                    qh_qh.furthest_id);
        }
    }
    if (qh_qh.IStracing >= 2)
    {
        realT mergemin = -2;
        realT mergemax = -2;
        if (mindist)
        {
            mergemin = *mindist;
            mergemax = *maxdist;
        }
        fprintf(qh_qh.ferr, "qh_mergefacet: #%d merge f%d into f%d, mindist= %2.2g, maxdist= %2.2g\n", zval_(Ztotmerge), facet1->id, facet2->id,
                mergemin, mergemax);
    }
    if (facet1 == facet2 || facet1->visible || facet2->visible)
    {
        fprintf(qh_qh.ferr, "qhull internal error (qh_mergefacet): either f%d and f%d are the same or one is a visible facet\n", facet1->id,
                facet2->id);
        qh_errexit2(qh_ERRqhull, facet1, facet2);
    }
    if (qh_qh.num_facets - qh_qh.num_visible <= qh_qh.hull_dim + 1)
    {
        fprintf(qh_qh.ferr,
                "\nqhull precision error: Only %d facets remain.  Can not merge another\npair.  The convexity constraints may be too strong.  Reduce "
                "the\nmagnitude of 'Cn' or increase the magnitude of 'An'.  For example,\ntry 'C-0.001' instead of 'C-0.1' or 'A-0.999' instead of "
                "'A-0.9'.\n",
                qh_qh.hull_dim + 1);
        if (qh_qh.hull_dim >= 5 && !qh_qh.MERGEexact)
            fprintf(qh_qh.ferr, "Option 'Qx' may avoid this problem.\n");
        qh_errexit(qh_ERRinput, nullptr, nullptr);
    }
    if (!qh_qh.VERTEXneighbors)
        qh_vertexneighbors();
    qh_makeridges(facet1);
    qh_makeridges(facet2);
    if (qh_qh.IStracing >= 4)
        qh_errprint("MERGING", facet1, facet2, nullptr, nullptr);
    if (mindist)
    {
        maximize_(qh_qh.max_outside, *maxdist);
        maximize_(qh_qh.max_vertex, *maxdist);
        maximize_(facet2->maxoutside, *maxdist);
        minimize_(qh_qh.min_vertex, *mindist);
        if (!facet2->keepcentrum && (*maxdist > qh_qh.WIDEfacet || *mindist < -qh_qh.WIDEfacet))
        {
            facet2->keepcentrum = True;
            zinc_(Zwidefacet);
        }
    }
    nummerge = facet1->nummerge + facet2->nummerge + 1;
    if (nummerge >= qh_MAXnummerge)
        facet2->nummerge = qh_MAXnummerge;
    else
        facet2->nummerge = nummerge;
    facet2->newmerge = True;
    facet2->dupridge = False;
    qh_updatetested(facet1, facet2);
    if (qh_qh.hull_dim > 2 && qh_setsize(facet1->vertices) == qh_qh.hull_dim)
        qh_mergesimplex(facet1, facet2, mergeapex);
    else
    {
        qh_qh.vertex_visit++;
        for (vertexp = qh_setelems<vertexT>(facet2->vertices); (vertex = *vertexp++);)
            vertex->visitid = qh_qh.vertex_visit;
        if (qh_qh.hull_dim == 2)
            qh_mergefacet2d(facet1, facet2);
        else
        {
            qh_mergeneighbors(facet1, facet2);
            qh_mergevertices(facet1->vertices, &facet2->vertices);
        }
        qh_mergeridges(facet1, facet2);
        qh_mergevertex_neighbors(facet1, facet2);
        if (!facet2->newfacet)
            qh_newvertices(facet2->vertices);
    }
    if (!mergeapex)
        qh_degen_redundant_neighbors(facet2, facet1);
    if (facet2->coplanar || !facet2->newfacet)
    {
        zinc_(Zmergeintohorizon);
    }
    else if (!facet1->newfacet && facet2->newfacet)
    {
        zinc_(Zmergehorizon);
    }
    else
    {
        zinc_(Zmergenew);
    }
    qh_willdelete(facet1, facet2);
    qh_removefacet(facet2);
    qh_appendfacet(facet2);
    facet2->newfacet = True;
    facet2->tested = False;
    qh_tracemerge(facet1, facet2);
    if (traceonce)
    {
        fprintf(qh_qh.ferr, "qh_mergefacet: end of wide tracing\n");
        qh_qh.IStracing = tracerestore;
    }
}

// 0x001deba0
void qh_mergefacet2d(facetT* facet1, facetT* facet2)
{
    vertexT *vertex1A, *vertex1B, *vertex2A, *vertex2B, *vertexA, *vertexB;
    facetT *neighbor1A, *neighbor1B, *neighbor2A, *neighbor2B, *neighborA, *neighborB;
    vertex1A = SETfirst_<vertexT>(facet1->vertices);
    vertex1B = SETsecond_<vertexT>(facet1->vertices);
    vertex2A = SETfirst_<vertexT>(facet2->vertices);
    vertex2B = SETsecond_<vertexT>(facet2->vertices);
    neighbor1A = SETfirst_<facetT>(facet1->neighbors);
    neighbor1B = SETsecond_<facetT>(facet1->neighbors);
    neighbor2A = SETfirst_<facetT>(facet2->neighbors);
    neighbor2B = SETsecond_<facetT>(facet2->neighbors);
    if (vertex1A == vertex2A)
    {
        vertexA = vertex1B;
        vertexB = vertex2B;
        neighborA = neighbor2A;
        neighborB = neighbor1A;
    }
    else if (vertex1A == vertex2B)
    {
        vertexA = vertex1B;
        vertexB = vertex2A;
        neighborA = neighbor2B;
        neighborB = neighbor1A;
    }
    else if (vertex1B == vertex2A)
    {
        vertexA = vertex1A;
        vertexB = vertex2B;
        neighborA = neighbor2A;
        neighborB = neighbor1B;
    }
    else
    {
        vertexA = vertex1A;
        vertexB = vertex2A;
        neighborA = neighbor2B;
        neighborB = neighbor1B;
    }
    if (vertexA->id > vertexB->id)
    {
        (facet2->vertices)->e[0].p = vertexA;
        (facet2->vertices)->e[1].p = vertexB;
        if (vertexB == vertex2A)
            facet2->toporient = !facet2->toporient;
        (facet2->neighbors)->e[0].p = neighborA;
        (facet2->neighbors)->e[1].p = neighborB;
    }
    else
    {
        (facet2->vertices)->e[0].p = vertexB;
        (facet2->vertices)->e[1].p = vertexA;
        if (vertexB == vertex2B)
            facet2->toporient = !facet2->toporient;
        (facet2->neighbors)->e[0].p = neighborB;
        (facet2->neighbors)->e[1].p = neighborA;
    }
    qh_makeridges(neighborB);
    qh_setreplace(neighborB->neighbors, facet1, facet2);
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_mergefacet2d: merged v%d and neighbor f%d of f%d into f%d\n", vertexA->id, neighborB->id, facet1->id, facet2->id);
}

// 0x001decf0
void qh_mergeneighbors(facetT* facet1, facetT* facet2)
{
    facetT *neighbor, **neighborp;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_mergeneighbors: merge neighbors of f%d and f%d\n", facet1->id, facet2->id);
    qh_qh.visit_id++;
    for (neighborp = qh_setelems<facetT>(facet2->neighbors); (neighbor = *neighborp++);)
    {
        neighbor->visitid = qh_qh.visit_id;
    }
    for (neighborp = qh_setelems<facetT>(facet1->neighbors); (neighbor = *neighborp++);)
    {
        if (neighbor->visitid == qh_qh.visit_id)
        {
            if (neighbor->simplicial)
                qh_makeridges(neighbor);
            if (SETfirst_<facetT>(neighbor->neighbors) != facet1)
                qh_setdel(neighbor->neighbors, facet1);
            else
            {
                qh_setdel(neighbor->neighbors, facet2);
                qh_setreplace(neighbor->neighbors, facet1, facet2);
            }
        }
        else if (neighbor != facet2)
        {
            qh_setappend(&(facet2->neighbors), neighbor);
            qh_setreplace(neighbor->neighbors, facet1, facet2);
        }
    }
    qh_setdel(facet1->neighbors, facet2);
    qh_setdel(facet2->neighbors, facet1);
}

// 0x001dee00
void qh_mergeridges(facetT* facet1, facetT* facet2)
{
    ridgeT *ridge, **ridgep;
    vertexT *vertex, **vertexp;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_mergeridges: merge ridges of f%d and f%d\n", facet1->id, facet2->id);
    for (ridgep = qh_setelems<ridgeT>(facet2->ridges); (ridge = *ridgep++);)
    {
        if ((ridge->top == facet1) || (ridge->bottom == facet1))
        {
            for (vertexp = qh_setelems<vertexT>(ridge->vertices); (vertex = *vertexp++);)
                vertex->delridge = True;
            qh_delridge(ridge);
            ridgep--;
        }
    }
    for (ridgep = qh_setelems<ridgeT>(facet1->ridges); (ridge = *ridgep++);)
    {
        if (ridge->top == facet1)
            ridge->top = facet2;
        else
            ridge->bottom = facet2;
        qh_setappend(&(facet2->ridges), ridge);
    }
}

// 0x001e0410
void qh_mergesimplex(facetT* facet1, facetT* facet2, boolT mergeapex)
{
    vertexT *vertex, **vertexp, *apex;
    ridgeT *ridge, **ridgep;
    boolT issubset = False;
    int vertex_i = -1, vertex_n;
    facetT *neighbor, **neighborp, *otherfacet;
    if (mergeapex)
    {
        if (!facet2->newfacet)
            qh_newvertices(facet2->vertices);
        apex = SETfirst_<vertexT>(facet1->vertices);
        if (SETfirst_<vertexT>(facet2->vertices) != apex)
            qh_setaddnth(&facet2->vertices, 0, apex);
        else
            issubset = True;
    }
    else
    {
        zinc_(Zmergesimplex);
        for (vertexp = qh_setelems<vertexT>(facet1->vertices); (vertex = *vertexp++);)
            vertex->seen = False;
        for (ridgep = qh_setelems<ridgeT>(facet1->ridges); (ridge = *ridgep++);)
        {
            if (otherfacet_(ridge, facet1) == facet2)
            {
                for (vertexp = qh_setelems<vertexT>(ridge->vertices); (vertex = *vertexp++);)
                {
                    vertex->seen = True;
                    vertex->delridge = True;
                }
                break;
            }
        }
        for (vertexp = qh_setelems<vertexT>(facet1->vertices); (vertex = *vertexp++);)
        {
            if (!vertex->seen)
                break;
        }
        apex = vertex;
        if (qh_qh.IStracing >= 4)
            fprintf(qh_qh.ferr, "qh_mergesimplex: merge apex v%d of f%d into facet f%d\n", apex->id, facet1->id, facet2->id);
        if ((vertex = nullptr, facet2->vertices))
            for (vertex_i = 0, vertex = static_cast<vertexT*>((facet2->vertices)->e[0].p), vertex_n = qh_setsize(facet2->vertices);
                 vertex_i < vertex_n; vertex = static_cast<vertexT*>((facet2->vertices)->e[++vertex_i].p))
            {
                if (vertex->id < apex->id)
                {
                    break;
                }
                else if (vertex->id == apex->id)
                {
                    issubset = True;
                    break;
                }
            }
        if (!issubset)
            qh_setaddnth(&facet2->vertices, vertex_i, apex);
        if (!facet2->newfacet)
            qh_newvertices(facet2->vertices);
        else if (!apex->newlist)
        {
            qh_removevertex(apex);
            qh_appendvertex(apex);
        }
    }
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_mergesimplex: update vertex neighbors of f%d\n", facet1->id);
    for (vertexp = qh_setelems<vertexT>(facet1->vertices); (vertex = *vertexp++);)
    {
        if (vertex == apex && !issubset)
            qh_setreplace(vertex->neighbors, facet1, facet2);
        else
        {
            qh_setdel(vertex->neighbors, facet1);
            if (!(vertex->neighbors)->e[1].p)
                qh_mergevertex_del(vertex, facet1, facet2);
        }
    }
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_mergesimplex: merge ridges and neighbors of f%d into f%d\n", facet1->id, facet2->id);
    qh_qh.visit_id++;
    for (neighborp = qh_setelems<facetT>(facet2->neighbors); (neighbor = *neighborp++);)
        neighbor->visitid = qh_qh.visit_id;
    for (ridgep = qh_setelems<ridgeT>(facet1->ridges); (ridge = *ridgep++);)
    {
        otherfacet = otherfacet_(ridge, facet1);
        if (otherfacet == facet2)
        {
            qh_setdel(facet2->ridges, ridge);
            qh_setfree(&(ridge->vertices));
            qh_memfree(ridge, sizeof(ridgeT));
            qh_setdel(facet2->neighbors, facet1);
        }
        else
        {
            qh_setappend(&facet2->ridges, ridge);
            if (otherfacet->visitid != qh_qh.visit_id)
            {
                qh_setappend(&facet2->neighbors, otherfacet);
                qh_setreplace(otherfacet->neighbors, facet1, facet2);
                otherfacet->visitid = qh_qh.visit_id;
            }
            else
            {
                if (otherfacet->simplicial)
                    qh_makeridges(otherfacet);
                if (SETfirst_<facetT>(otherfacet->neighbors) != facet1)
                    qh_setdel(otherfacet->neighbors, facet1);
                else
                {
                    qh_setdel(otherfacet->neighbors, facet2);
                    qh_setreplace(otherfacet->neighbors, facet1, facet2);
                }
            }
            if (ridge->top == facet1)
                ridge->top = facet2;
            else
                ridge->bottom = facet2;
        }
    }
    (facet1->ridges)->e[0].p = nullptr;
    if (qh_qh.IStracing >= 3)
        fprintf(qh_qh.ferr, "qh_mergesimplex: merged simplex f%d apex v%d into facet f%d\n", facet1->id, getid_(apex), facet2->id);
}

// 0x001deed0
void qh_mergevertex_del(vertexT* vertex, facetT* facet1, facetT* facet2)
{
    zinc_(Zmergevertex);
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_mergevertex_del: deleted v%d when merging f%d into f%d\n", vertex->id, facet1->id, facet2->id);
    qh_setdelsorted(facet2->vertices, vertex);
    vertex->deleted = True;
    qh_setappend(&qh_qh.del_vertices, vertex);
}

// 0x001def50
void qh_mergevertex_neighbors(facetT* facet1, facetT* facet2)
{
    vertexT *vertex, **vertexp;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_mergevertex_neighbors: merge vertex neighbors of f%d and f%d\n", facet1->id, facet2->id);
    if (qh_qh.tracevertex)
    {
        fprintf(qh_qh.ferr, "qh_mergevertex_neighbors: of f%d and f%d at furthest p%d f0= %p\n", facet1->id, facet2->id, qh_qh.furthest_id,
                qh_qh.tracevertex->neighbors->e[0].p);
        qh_errprint("TRACE", nullptr, nullptr, nullptr, qh_qh.tracevertex);
    }
    for (vertexp = qh_setelems<vertexT>(facet1->vertices); (vertex = *vertexp++);)
    {
        if (vertex->visitid != qh_qh.vertex_visit)
            qh_setreplace(vertex->neighbors, facet1, facet2);
        else
        {
            qh_setdel(vertex->neighbors, facet1);
            if (!(vertex->neighbors)->e[1].p)
                qh_mergevertex_del(vertex, facet1, facet2);
        }
    }
    if (qh_qh.tracevertex)
        qh_errprint("TRACE", nullptr, nullptr, nullptr, qh_qh.tracevertex);
}

// 0x001df050
void qh_mergevertices(setT* vertices1, setT** vertices2)
{
    int newsize = qh_setsize(vertices1) + qh_setsize(*vertices2) - qh_qh.hull_dim + 1;
    setT* mergedvertices;
    vertexT *vertex, **vertexp, **vertex2 = reinterpret_cast<vertexT**>(&(*vertices2)->e[0].p);
    mergedvertices = qh_settemp(newsize);
    for (vertexp = qh_setelems<vertexT>(vertices1); (vertex = *vertexp++);)
    {
        if (!*vertex2 || vertex->id > (*vertex2)->id)
            qh_setappend(&mergedvertices, vertex);
        else
        {
            while (*vertex2 && (*vertex2)->id > vertex->id)
                qh_setappend(&mergedvertices, *vertex2++);
            if (!*vertex2 || (*vertex2)->id < vertex->id)
                qh_setappend(&mergedvertices, vertex);
            else
                qh_setappend(&mergedvertices, *vertex2++);
        }
    }
    while (*vertex2)
        qh_setappend(&mergedvertices, *vertex2++);
    if (newsize < qh_setsize(mergedvertices))
    {
        fprintf(qh_qh.ferr, "qhull internal error (qh_mergevertices): facets did not share a ridge\n");
        qh_errexit(qh_ERRqhull, nullptr, nullptr);
    }
    qh_setfree(vertices2);
    *vertices2 = mergedvertices;
    qh_settemppop();
}

// 0x001df1c0
setT* qh_neighbor_intersections(vertexT* vertex)
{
    facetT *neighbor, **neighborp, *neighborA, *neighborB;
    setT* intersect;
    int neighbor_i, neighbor_n;
    for (neighborp = qh_setelems<facetT>(vertex->neighbors); (neighbor = *neighborp++);)
    {
        if (neighbor->simplicial)
            return nullptr;
    }
    neighborA = SETfirst_<facetT>(vertex->neighbors);
    neighborB = SETsecond_<facetT>(vertex->neighbors);
    zinc_(Zintersectnum);
    if (!neighborA)
        return nullptr;
    if (!neighborB)
        intersect = qh_setcopy(neighborA->vertices, 0);
    else
        intersect = qh_vertexintersect_new(neighborA->vertices, neighborB->vertices);
    qh_settemppush(intersect);
    qh_setdelsorted(intersect, vertex);
    if ((neighbor = nullptr, vertex->neighbors))
        for (neighbor_i = 0, neighbor = static_cast<facetT*>((vertex->neighbors)->e[0].p), neighbor_n = qh_setsize(vertex->neighbors);
             neighbor_i < neighbor_n; neighbor = static_cast<facetT*>((vertex->neighbors)->e[++neighbor_i].p))
        {
            if (neighbor_i >= 2)
            {
                zinc_(Zintersectnum);
                qh_vertexintersect(&intersect, neighbor->vertices);
                if (!(intersect)->e[0].p)
                {
                    zinc_(Zintersectfail);
                    qh_settempfree(&intersect);
                    return nullptr;
                }
            }
        }
    if (qh_qh.IStracing >= 3)
        fprintf(qh_qh.ferr, "qh_neighbor_intersections: %d vertices in neighbor intersection of v%d\n", qh_setsize(intersect), vertex->id);
    return intersect;
}

// 0x001df2f0
void qh_newvertices(setT* vertices)
{
    vertexT *vertex, **vertexp;
    for (vertexp = qh_setelems<vertexT>(vertices); (vertex = *vertexp++);)
    {
        if (!vertex->newlist)
        {
            qh_removevertex(vertex);
            qh_appendvertex(vertex);
        }
    }
}

// 0x001e2060
boolT qh_reducevertices()
{
    int numshare = 0, numrename = 0;
    boolT degenredun = False;
    facetT* newfacet;
    vertexT *vertex, **vertexp;
    if (qh_qh.hull_dim == 2)
        return False;
    if (qh_merge_degenredundant())
        degenredun = True;
LABELrestart:
    for (newfacet = qh_qh.newfacet_list; newfacet && newfacet->next; newfacet = newfacet->next)
    {
        if (newfacet->newmerge)
        {
            if (!qh_qh.MERGEvertices)
                newfacet->newmerge = False;
            qh_remove_extravertices(newfacet);
        }
    }
    if (!qh_qh.MERGEvertices)
        return False;
    for (newfacet = qh_qh.newfacet_list; newfacet && newfacet->next; newfacet = newfacet->next)
    {
        if (newfacet->newmerge)
        {
            newfacet->newmerge = False;
            for (vertexp = qh_setelems<vertexT>(newfacet->vertices); (vertex = *vertexp++);)
            {
                if (vertex->delridge)
                {
                    if (qh_rename_sharedvertex(vertex, newfacet))
                    {
                        numshare++;
                        vertexp--;
                    }
                }
            }
        }
    }
    for (vertex = qh_qh.newvertex_list; vertex && vertex->next; vertex = vertex->next)
    {
        if (vertex->delridge && !vertex->deleted)
        {
            vertex->delridge = False;
            if (qh_qh.hull_dim >= 4 && qh_redundant_vertex(vertex))
            {
                numrename++;
                if (qh_merge_degenredundant())
                {
                    degenredun = True;
                    goto LABELrestart;
                }
            }
        }
    }
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_reducevertices: renamed %d shared vertices and %d redundant vertices. Degen? %d\n", numshare, numrename, degenredun);
    return degenredun;
}

// 0x001e1380
vertexT* qh_redundant_vertex(vertexT* vertex)
{
    vertexT* newvertex = nullptr;
    setT *vertices, *ridges;
    if (qh_qh.IStracing >= 3)
        fprintf(qh_qh.ferr, "qh_redundant_vertex: check if v%d can be renamed\n", vertex->id);
    if ((vertices = qh_neighbor_intersections(vertex)))
    {
        ridges = qh_vertexridges(vertex);
        if ((newvertex = qh_find_newvertex(vertex, vertices, ridges)))
            qh_renamevertex(vertex, newvertex, ridges, nullptr, nullptr);
        qh_settempfree(&ridges);
        qh_settempfree(&vertices);
    }
    return newvertex;
}

// 0x001df330
boolT qh_remove_extravertices(facetT* facet)
{
    ridgeT *ridge, **ridgep;
    vertexT *vertex, **vertexp;
    boolT foundrem = False;
    if (qh_qh.IStracing >= 4)
        fprintf(qh_qh.ferr, "qh_remove_extravertices: test f%d for extra vertices\n", facet->id);
    for (vertexp = qh_setelems<vertexT>(facet->vertices); (vertex = *vertexp++);)
        vertex->seen = False;
    for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
    {
        for (vertexp = qh_setelems<vertexT>(ridge->vertices); (vertex = *vertexp++);)
            vertex->seen = True;
    }
    for (vertexp = qh_setelems<vertexT>(facet->vertices); (vertex = *vertexp++);)
    {
        if (!vertex->seen)
        {
            foundrem = True;
            zinc_(Zremvertex);
            qh_setdelsorted(facet->vertices, vertex);
            qh_setdel(vertex->neighbors, facet);
            if (!qh_setsize(vertex->neighbors))
            {
                vertex->deleted = True;
                qh_setappend(&qh_qh.del_vertices, vertex);
                zinc_(Zremvertexdel);
                if (qh_qh.IStracing >= 2)
                    fprintf(qh_qh.ferr, "qh_remove_extravertices: v%d deleted because it's lost all ridges\n", vertex->id);
            }
            else if (qh_qh.IStracing >= 3)
                fprintf(qh_qh.ferr, "qh_remove_extravertices: v%d removed from f%d because it's lost all ridges\n", vertex->id, facet->id);
            vertexp--;
        }
    }
    return foundrem;
}

// 0x001e1420
vertexT* qh_rename_sharedvertex(vertexT* vertex, facetT* facet)
{
    facetT *neighbor, **neighborp, *neighborA = nullptr;
    setT *vertices, *ridges;
    vertexT* newvertex;
    if (qh_setsize(vertex->neighbors) == 2)
    {
        neighborA = SETfirst_<facetT>(vertex->neighbors);
        if (neighborA == facet)
            neighborA = SETsecond_<facetT>(vertex->neighbors);
    }
    else if (qh_qh.hull_dim == 3)
        return nullptr;
    else
    {
        qh_qh.visit_id++;
        for (neighborp = qh_setelems<facetT>(facet->neighbors); (neighbor = *neighborp++);)
            neighbor->visitid = qh_qh.visit_id;
        for (neighborp = qh_setelems<facetT>(vertex->neighbors); (neighbor = *neighborp++);)
        {
            if (neighbor->visitid == qh_qh.visit_id)
            {
                if (neighborA)
                    return nullptr;
                neighborA = neighbor;
            }
        }
        if (!neighborA)
        {
            fprintf(qh_qh.ferr, "qhull internal error (qh_rename_sharedvertex): v%d's neighbors not in f%d\n", vertex->id, facet->id);
            qh_errprint("ERRONEOUS", facet, nullptr, nullptr, vertex);
            qh_errexit(qh_ERRqhull, nullptr, nullptr);
        }
    }
    ridges = qh_settemp(qh_qh.TEMPsize);
    neighborA->visitid = ++qh_qh.visit_id;
    qh_vertexridges_facet(vertex, facet, &ridges);
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_rename_sharedvertex: p%d (v%d) is shared by f%d (%d ridges) and f%d\n", qh_pointid(vertex->point), vertex->id,
                facet->id, qh_setsize(ridges), neighborA->id);
    zinc_(Zintersectnum);
    vertices = qh_vertexintersect_new(facet->vertices, neighborA->vertices);
    qh_setdel(vertices, vertex);
    qh_settemppush(vertices);
    if ((newvertex = qh_find_newvertex(vertex, vertices, ridges)))
        qh_renamevertex(vertex, newvertex, ridges, facet, neighborA);
    qh_settempfree(&vertices);
    qh_settempfree(&ridges);
    return newvertex;
}

// 0x001df4d0
void qh_renameridgevertex(ridgeT* ridge, vertexT* oldvertex, vertexT* newvertex)
{
    int nth = 0, oldnth;
    facetT* temp;
    vertexT *vertex, **vertexp;
    oldnth = qh_setindex(ridge->vertices, oldvertex);
    qh_setdelnthsorted(ridge->vertices, oldnth);
    for (vertexp = qh_setelems<vertexT>(ridge->vertices); (vertex = *vertexp++);)
    {
        if (vertex == newvertex)
        {
            zinc_(Zdelridge);
            if (ridge->nonconvex)
                qh_copynonconvex(ridge);
            qh_delridge(ridge);
            if (qh_qh.IStracing >= 2)
                fprintf(qh_qh.ferr, "qh_renameridgevertex: ridge r%d deleted.  It contained both v%d and v%d\n", ridge->id, oldvertex->id,
                        newvertex->id);
            return;
        }
        if (vertex->id < newvertex->id)
            break;
        nth++;
    }
    qh_setaddnth(&ridge->vertices, nth, newvertex);
    if (abs(oldnth - nth) % 2)
    {
        if (qh_qh.IStracing >= 3)
            fprintf(qh_qh.ferr, "qh_renameridgevertex: swapped the top and bottom of ridge r%d\n", ridge->id);
        temp = ridge->top;
        ridge->top = ridge->bottom;
        ridge->bottom = temp;
    }
}

// 0x001df5f0
void qh_renamevertex(vertexT* oldvertex, vertexT* newvertex, setT* ridges, facetT* oldfacet, facetT* neighborA)
{
    facetT *neighbor, **neighborp;
    ridgeT *ridge, **ridgep;
    boolT istrace = False;
    if (qh_qh.IStracing >= 2 || oldvertex->id == qh_qh.tracevertex_id || newvertex->id == qh_qh.tracevertex_id)
        istrace = True;
    for (ridgep = qh_setelems<ridgeT>(ridges); (ridge = *ridgep++);)
        qh_renameridgevertex(ridge, oldvertex, newvertex);
    if (!oldfacet)
    {
        zinc_(Zrenameall);
        if (istrace)
            fprintf(qh_qh.ferr, "qh_renamevertex: renamed v%d to v%d in several facets\n", oldvertex->id, newvertex->id);
        for (neighborp = qh_setelems<facetT>(oldvertex->neighbors); (neighbor = *neighborp++);)
        {
            qh_maydropneighbor(neighbor);
            qh_setdelsorted(neighbor->vertices, oldvertex);
            if (qh_remove_extravertices(neighbor))
                neighborp--;
        }
        if (!oldvertex->deleted)
        {
            oldvertex->deleted = True;
            qh_setappend(&qh_qh.del_vertices, oldvertex);
        }
    }
    else if (qh_setsize(oldvertex->neighbors) == 2)
    {
        zinc_(Zrenameshare);
        if (istrace)
            fprintf(qh_qh.ferr, "qh_renamevertex: renamed v%d to v%d in oldfacet f%d\n", oldvertex->id, newvertex->id, oldfacet->id);
        for (neighborp = qh_setelems<facetT>(oldvertex->neighbors); (neighbor = *neighborp++);)
            qh_setdelsorted(neighbor->vertices, oldvertex);
        oldvertex->deleted = True;
        qh_setappend(&qh_qh.del_vertices, oldvertex);
    }
    else
    {
        zinc_(Zrenamepinch);
        if (istrace || qh_qh.IStracing)
            fprintf(qh_qh.ferr, "qh_renamevertex: renamed pinched v%d to v%d between f%d and f%d\n", oldvertex->id, newvertex->id, oldfacet->id,
                    neighborA->id);
        qh_setdelsorted(oldfacet->vertices, oldvertex);
        qh_setdel(oldvertex->neighbors, oldfacet);
        qh_remove_extravertices(neighborA);
    }
}

// 0x001df810
boolT qh_test_appendmerge(facetT* facet, facetT* neighbor)
{
    realT dist, dist2 = -REALmax, angle = -REALmax;
    boolT isconcave = False, iscoplanar = False, okangle = False;
    if (qh_qh.SKIPconvex && !qh_qh.POSTmerging)
        return False;
    if ((!qh_qh.MERGEexact || qh_qh.POSTmerging) && qh_qh.cos_max < REALmax / 2)
    {
        const DOUBLE unrounded = qh_getangle(facet->normal, neighbor->normal);
        angle = static_cast<realT>(unrounded);
        zinc_(Zangletests);
        if (unrounded > qh_qh.cos_max)
        {
            zinc_(Zcoplanarangle);
            qh_appendmergeset(facet, neighbor, MRGanglecoplanar, &angle);
            if (qh_qh.IStracing >= 2)
                fprintf(qh_qh.ferr, "qh_test_appendmerge: coplanar angle %4.4g between f%d and f%d\n", angle, facet->id, neighbor->id);
            return True;
        }
        else
            okangle = True;
    }
    if (!facet->center)
        facet->center = qh_getcentrum(facet);
    zinc_(Zcentrumtests);
    qh_distplane(facet->center, neighbor, &dist);
    if (dist > qh_qh.centrum_radius)
        isconcave = True;
    else
    {
        if (dist > -qh_qh.centrum_radius)
            iscoplanar = True;
        if (!neighbor->center)
            neighbor->center = qh_getcentrum(neighbor);
        zinc_(Zcentrumtests);
        qh_distplane(neighbor->center, facet, &dist2);
        if (dist2 > qh_qh.centrum_radius)
            isconcave = True;
        else if (!iscoplanar && dist2 > -qh_qh.centrum_radius)
            iscoplanar = True;
    }
    if (!isconcave && (!iscoplanar || (qh_qh.MERGEexact && !qh_qh.POSTmerging)))
        return False;
    if (!okangle && qh_qh.ANGLEmerge)
    {
        angle = qh_getangle(facet->normal, neighbor->normal);
        zinc_(Zangletests);
    }
    if (isconcave)
    {
        zinc_(Zconcaveridge);
        if (qh_qh.ANGLEmerge)
            angle += qh_ANGLEconcave + 0.5;
        qh_appendmergeset(facet, neighbor, MRGconcave, &angle);
        if (qh_qh.IStracing)
            fprintf(qh_qh.ferr, "qh_test_appendmerge: concave f%d to f%d dist %4.4g and reverse dist %4.4g angle %4.4g during p%d\n", facet->id,
                    neighbor->id, dist, dist2, angle, qh_qh.furthest_id);
    }
    else
    {
        zinc_(Zcoplanarcentrum);
        qh_appendmergeset(facet, neighbor, MRGcoplanar, &angle);
        if (qh_qh.IStracing >= 2)
            fprintf(qh_qh.ferr, "qh_test_appendmerge: coplanar f%d to f%d dist %4.4g, reverse dist %4.4g angle %4.4g\n", facet->id, neighbor->id,
                    dist, dist2, angle);
    }
    return True;
}

// 0x001dfb10
boolT qh_test_vneighbors()
{
    facetT *newfacet, *neighbor, **neighborp;
    vertexT *vertex, **vertexp;
    int nummerges = 0;
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_test_vneighbors: testing vertex neighbors for convexity\n");
    if (!qh_qh.VERTEXneighbors)
        qh_vertexneighbors();
    for (newfacet = qh_qh.newfacet_list; newfacet && newfacet->next; newfacet = newfacet->next)
        newfacet->seen = False;
    for (newfacet = qh_qh.newfacet_list; newfacet && newfacet->next; newfacet = newfacet->next)
    {
        newfacet->seen = True;
        newfacet->visitid = qh_qh.visit_id++;
        for (neighborp = qh_setelems<facetT>(newfacet->neighbors); (neighbor = *neighborp++);)
            newfacet->visitid = qh_qh.visit_id;
        for (vertexp = qh_setelems<vertexT>(newfacet->vertices); (vertex = *vertexp++);)
        {
            for (neighborp = qh_setelems<facetT>(vertex->neighbors); (neighbor = *neighborp++);)
            {
                if (neighbor->seen || neighbor->visitid == qh_qh.visit_id)
                    continue;
                if (qh_test_appendmerge(newfacet, neighbor))
                    nummerges++;
            }
        }
    }
    zadd_(Ztestvneighbor, nummerges);
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_test_vneighbors: found %d non-convex, vertex neighbors\n", nummerges);
    return (nummerges > 0);
}

// 0x001dfc60
void qh_tracemerge(facetT* facet1, facetT* facet2)
{
    boolT waserror = False;
    if (qh_qh.IStracing >= 4)
        qh_errprint("MERGED", facet2, nullptr, nullptr, nullptr);
    if (facet2 == qh_qh.tracefacet || (qh_qh.tracevertex && qh_qh.tracevertex->newlist))
    {
        fprintf(qh_qh.ferr, "qh_tracemerge: trace facet and vertex after merge of f%d and f%d, furthest p%d\n", facet1->id, facet2->id,
                qh_qh.furthest_id);
        if (facet2 != qh_qh.tracefacet)
            qh_errprint("TRACE", qh_qh.tracefacet,
                        (qh_qh.tracevertex && qh_qh.tracevertex->neighbors) ? SETfirst_<facetT>(qh_qh.tracevertex->neighbors) : nullptr, nullptr,
                        qh_qh.tracevertex);
    }
    if (qh_qh.tracevertex)
    {
        if (qh_qh.tracevertex->deleted)
            fprintf(qh_qh.ferr, "qh_tracemerge: trace vertex deleted at furthest p%d\n", qh_qh.furthest_id);
        else
            qh_checkvertex(qh_qh.tracevertex);
    }
    if (qh_qh.tracefacet)
    {
        qh_checkfacet(qh_qh.tracefacet, True, &waserror);
        if (waserror)
            qh_errexit(qh_ERRqhull, qh_qh.tracefacet, nullptr);
    }
    if (qh_qh.CHECKfrequently || qh_qh.IStracing >= 4)
    {
        qh_checkfacet(facet2, True, &waserror);
        if (waserror)
            qh_errexit(qh_ERRqhull, nullptr, nullptr);
    }
}

// 0x001dfdb0
void qh_tracemerging()
{
    realT cpu;
    int total;
    time_t timedata;
    struct tm* tp;
    qh_qh.mergereport = zval_(Ztotmerge);
    time(&timedata);
    tp = localtime(&timedata);
    cpu = qh_clock();
    cpu /= qh_SECticks;
    total = zval_(Ztotmerge) - zval_(Zcyclehorizon) + zval_(Zcyclefacettot);
    fprintf(qh_qh.ferr, "\nAt %d:%d:%d & %2.5g CPU secs, qhull has merged %d facets.  The hull\n  contains %d facets and %d vertices.\n", tp->tm_hour,
            tp->tm_min, tp->tm_sec, cpu, total, qh_qh.num_facets - qh_qh.num_visible, qh_qh.num_vertices - qh_setsize(qh_qh.del_vertices));
}

// 0x001dfe60
void qh_updatetested(facetT* facet1, facetT* facet2)
{
    ridgeT *ridge, **ridgep;
    int size;
    facet2->tested = False;
    for (ridgep = qh_setelems<ridgeT>(facet1->ridges); (ridge = *ridgep++);)
        ridge->tested = False;
    if (!facet2->center)
        return;
    size = qh_setsize(facet2->vertices);
    if (!facet2->keepcentrum)
    {
        if (size > qh_qh.hull_dim + qh_MAXnewcentrum)
        {
            facet2->keepcentrum = True;
            zinc_(Zwidevertices);
        }
    }
    else if (size <= qh_qh.hull_dim + qh_MAXnewcentrum)
    {
        if (size == qh_qh.hull_dim || qh_qh.POSTmerging)
            facet2->keepcentrum = False;
    }
    if (!facet2->keepcentrum)
    {
        qh_memfree(facet2->center, qh_qh.normal_size);
        facet2->center = nullptr;
        for (ridgep = qh_setelems<ridgeT>(facet2->ridges); (ridge = *ridgep++);)
            ridge->tested = False;
    }
}

// 0x001e0830
setT* qh_vertexridges(vertexT* vertex)
{
    facetT *neighbor, **neighborp;
    setT* ridges = qh_settemp(qh_qh.TEMPsize);
    int size;
    qh_qh.visit_id++;
    for (neighborp = qh_setelems<facetT>(vertex->neighbors); (neighbor = *neighborp++);)
        neighbor->visitid = qh_qh.visit_id;
    for (neighborp = qh_setelems<facetT>(vertex->neighbors); (neighbor = *neighborp++);)
    {
        if (*neighborp)
            qh_vertexridges_facet(vertex, neighbor, &ridges);
    }
    if (qh_qh.PRINTstatistics || qh_qh.IStracing)
    {
        size = qh_setsize(ridges);
        zinc_(Zvertexridge);
        zadd_(Zvertexridgetot, size);
        zmax_(Zvertexridgemax, size);
        if (qh_qh.IStracing >= 3)
            fprintf(qh_qh.ferr, "qh_vertexridges: found %d ridges for v%d\n", size, vertex->id);
    }
    return ridges;
}

// 0x001dff40
void qh_vertexridges_facet(vertexT* vertex, facetT* facet, setT** ridges)
{
    ridgeT *ridge, **ridgep;
    facetT* neighbor;
    for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
    {
        neighbor = otherfacet_(ridge, facet);
        if (neighbor->visitid == qh_qh.visit_id && qh_setin(ridge->vertices, vertex))
            qh_setappend(ridges, ridge);
    }
    facet->visitid = qh_qh.visit_id - 1;
}

// inlined on the xbox
void qh_willdelete(facetT* facet, facetT* replace)
{
    qh_removefacet(facet);
    qh_prependfacet(facet, &qh_qh.visible_list);
    qh_qh.num_visible++;
    facet->visible = True;
    facet->f.replace = replace;
}
