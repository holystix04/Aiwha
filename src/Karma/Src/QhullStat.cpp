// qhull's statistics (stat.c)

#include <cmath>
#include <climits>

#include "Qhull.h"

qhstatT qhstat;

namespace
{
    // zdef_: adds a statistic to the print order
    void qh_zdef(int type, int name, const char* doc, int count)
    {
        qhstat.id[qhstat.next++] = static_cast<unsigned char>(name);
        qhstat.doc[name] = doc;
        qhstat.count[name] = static_cast<short>(count);
        qhstat.type[name] = static_cast<char>(type);
    }

    // inlined on the xbox
    realT qh_stddev(int num, realT tot, realT tot2, realT* ave)
    {
        // pc (engine 0x105e8d10): one over the count first, and the average is not rounded
        const double scale = 1.0 / num;
        const double average = tot * scale;
        *ave = static_cast<realT>(average);
        return static_cast<realT>(sqrt(scale * tot2 - average * average));
    }
}

// 0x001edc20
void qh_allstatA()
{
    qh_zdef(zdoc, Zdoc2, "precision statistics", -1);
    qh_zdef(zinc, Znewvertex, nullptr, -1);
    qh_zdef(wadd, Wnewvertex, "ave. distance of a new vertex to a facet (not 0s)", Znewvertex);
    qh_zdef(wmax, Wnewvertexmax, "max. distance of a new vertex to a facet", -1);
    qh_zdef(wmax, Wvertexmax, "max. distance of an output vertex to a facet", -1);
    qh_zdef(wmin, Wvertexmin, "min. distance of an output vertex to a facet", -1);
    qh_zdef(wmin, Wmindenom, "min. denominator in hyperplane computation", -1);
    qhstat.precision = qhstat.next;
    qh_zdef(zdoc, Zdoc3, "precision problems", -1);
    qh_zdef(zinc, Zcoplanarridges, "coplanar half ridges in output", -1);
    qh_zdef(zinc, Zconcaveridges, "concave half ridges in output", -1);
    qh_zdef(zinc, Zflippedfacets, "flipped facets", -1);
    qh_zdef(zinc, Zcoplanarhorizon, "coplanar horizon facets for new vertices", -1);
    qh_zdef(zinc, Zcoplanarpart, "coplanar points during partitioning", -1);
    qh_zdef(zinc, Zminnorm, "degenerate hyperplanes recomputed with gaussian elimination", -1);
    qh_zdef(zinc, Znearlysingular, "nearly singular or axis-parallel hyperplanes", -1);
    qh_zdef(zinc, Zback0, "zero divisors during back substitute", -1);
    qh_zdef(zinc, Zgauss0, "zero divisors during gaussian elimination", -1);
    qh_zdef(zinc, Zmultiridge, "ridges with multiple neighbors", -1);
}

// 0x001edf30
void qh_allstatB()
{
    qh_zdef(zdoc, Zdoc1, "summary information", -1);
    qh_zdef(zinc, Zvertices, "number of vertices in output", -1);
    qh_zdef(zinc, Znumfacets, "number of facets in output", -1);
    qh_zdef(zinc, Znumridges, "number of ridges in output", -1);
    qh_zdef(zadd, Znumridges, "average number of ridges per facet", Znumfacets);
    qh_zdef(zmax, Zmaxridges, "maximum number of ridges", -1);
    qh_zdef(zadd, Znumneighbors, "average number of neighbors per facet", Znumfacets);
    qh_zdef(zmax, Zmaxneighbors, "maximum number of neighbors", -1);
    qh_zdef(zadd, Znumvertices, "average number of vertices per facet", Znumfacets);
    qh_zdef(zmax, Zmaxvertices, "maximum number of vertices", -1);
    qh_zdef(zadd, Znumvneighbors, "average number of neighbors per vertex", Zvertices);
    qh_zdef(zmax, Zmaxvneighbors, "maximum number of neighbors", -1);
    qh_zdef(wadd, Wcpu, "cpu seconds for qhull after input", -1);
    qh_zdef(zinc, Ztotvertices, "vertices created altogether", -1);
    qh_zdef(zinc, Zsetplane, "facets created altogether", -1);
    qh_zdef(zinc, Ztotridges, "ridges created altogether", -1);
    qh_zdef(zinc, Zpostfacets, "facets before post merge", -1);
    qh_zdef(zadd, Znummergetot, "average merges per facet (at most 511)", Znumfacets);
    qh_zdef(zmax, Znummergemax, "  maximum merges for a facet (at most 511)", -1);
    qh_zdef(zinc, Zangle, nullptr, -1);
    qh_zdef(wadd, Wangle, "average angle (cosine) for all ridges", Zangle);
    qh_zdef(wmax, Wanglemax, "  maximum angle (cosine) of a ridge", -1);
    qh_zdef(wmin, Wanglemin, "  minimum angle (cosine) of a ridge", -1);
    qh_zdef(wadd, Wareatot, "total area of facets", -1);
    qh_zdef(wmax, Wareamax, "  maximum facet area", -1);
    qh_zdef(wmin, Wareamin, "  minimum facet area", -1);
}

// 0x001ee390
void qh_allstatC()
{
    qh_zdef(zdoc, Zdoc9, "build hull statistics", -1);
    qh_zdef(zinc, Zprocessed, "points processed", -1);
    qh_zdef(zinc, Zretry, "retries due to precision problems", -1);
    qh_zdef(wmax, Wretrymax, "  max. random joggle", -1);
    qh_zdef(zmax, Zmaxvertex, "max. vertices at any one time", -1);
    qh_zdef(zinc, Ztotvisible, "ave. visible facets per iteration", Zprocessed);
    qh_zdef(zinc, Zinsidevisible, "  ave. visible facets without an horizon neighbor", Zprocessed);
    qh_zdef(zadd, Zvisfacettot, "  ave. facets deleted per iteration", Zprocessed);
    qh_zdef(zmax, Zvisfacetmax, "    maximum", -1);
    qh_zdef(zadd, Zvisvertextot, "ave. visible vertices per iteration", Zprocessed);
    qh_zdef(zmax, Zvisvertexmax, "    maximum", -1);
    qh_zdef(zadd, Zdelvertextot, "  ave. vertices deleted per iteration", Zprocessed);
    qh_zdef(zmax, Zdelvertexmax, "    maximum vertices deleted", -1);
    qh_zdef(zinc, Ztothorizon, "ave. horizon facets per iteration", Zprocessed);
    qh_zdef(zadd, Znewfacettot, "ave. new or merged facets per iteration", Zprocessed);
    qh_zdef(zmax, Znewfacetmax, "    maximum (includes initial simplex)", -1);
    qh_zdef(wadd, Wnewbalance, "average new facet balance", Zprocessed);
    qh_zdef(wadd, Wnewbalance2, "  standard deviation", -1);
    qh_zdef(wadd, Wpbalance, "average partition balance", Zpbalance);
    qh_zdef(wadd, Wpbalance2, "  standard deviation", -1);
    qh_zdef(zinc, Zpbalance, "  number of trials", -1);
    qh_zdef(zinc, Zsearchpoints, "searches of all points for initial simplex", -1);
    qh_zdef(zinc, Zdetsimplex, "determinants computed (area & initial hull)", -1);
    qh_zdef(zinc, Znoarea, "determinants not computed because vertex too low", -1);
    qh_zdef(zinc, Znotmax, "points ignored (not above max_outside)", -1);
    qh_zdef(zinc, Znotgood, "points ignored (not above a good facet)", -1);
    qh_zdef(zinc, Znotgoodnew, "points ignored (didn't create a good new facet)", -1);
    qh_zdef(zinc, Zgoodfacet, "good facets found", -1);
    qh_zdef(zinc, Znumvisibility, "distance tests for facet visibility", -1);
    qh_zdef(zinc, Zdistvertex, "distance tests to report minimum vertex", -1);
    qh_zdef(zinc, Ztotcheck, "points checked for facets' outer planes", -1);
    qh_zdef(zinc, Zcheckpart, "  ave. distance tests per check", Ztotcheck);
}

// 0x001ee900
void qh_allstatD()
{
    qh_zdef(zdoc, Zdoc4, "partitioning statistics", -1);
    qh_zdef(zinc, Zpartinside, "inside points", -1);
    qh_zdef(zinc, Zpartnear, "  inside points kept with a facet", -1);
    qh_zdef(zinc, Zcoplanarinside, "  inside points that were coplanar with a facet", -1);
    qh_zdef(wadd, Wmaxout, "difference in max_outside at final check", -1);
    qh_zdef(zinc, Zpartitionall, "distance tests for initial partition", -1);
    qh_zdef(zinc, Ztotpartition, "partitions of a point", -1);
    qh_zdef(zinc, Zpartition, "distance tests for partitioning", -1);
    qh_zdef(zinc, Zdistcheck, "distance tests for checking flipped facets", -1);
    qh_zdef(zinc, Zdistconvex, "distance tests for checking convexity", -1);
    qh_zdef(zinc, Zdistgood, "distance tests for checking good point", -1);
    qh_zdef(zinc, Zdistio, "distance tests for output", -1);
    qh_zdef(zinc, Zdiststat, "distance tests for statistics", -1);
    qh_zdef(zinc, Zdistplane, "total number of distance tests", -1);
    qh_zdef(zinc, Ztotpartcoplanar, "partitions of coplanar points or deleted vertices", -1);
    qh_zdef(zinc, Zpartcoplanar, "   distance tests for these partitions", -1);
    qh_zdef(zinc, Zcomputefurthest, "distance tests for computing furthest", -1);
}

// 0x001eebd0
void qh_allstatE()
{
    qh_zdef(zdoc, Zdoc5, "statistics for matching ridges", -1);
    qh_zdef(zinc, Zhashlookup, "total lookups for matching ridges of new facets", -1);
    qh_zdef(zinc, Zhashtests, "average number of tests to match a ridge", Zhashlookup);
    qh_zdef(zinc, Zhashridge, "total lookups of subridges (duplicates and boundary)", -1);
    qh_zdef(zinc, Zhashridgetest, "average number of tests per subridge", Zhashridge);
    qh_zdef(zinc, Zdupsame, "duplicated ridges in same merge cycle", -1);
    qh_zdef(zinc, Zdupflip, "duplicated ridges with flipped facets", -1);
    qh_zdef(zdoc, Zdoc6, "statistics for determining merges", -1);
    qh_zdef(zinc, Zangletests, "angles computed for ridge convexity", -1);
    qh_zdef(zinc, Zbestcentrum, "best merges used centrum instead of vertices", -1);
    qh_zdef(zinc, Zbestdist, "distance tests for best merge", -1);
    qh_zdef(zinc, Zcentrumtests, "distance tests for centrum convexity", -1);
    qh_zdef(zinc, Zdistzero, "distance tests for checking simplicial convexity", -1);
    qh_zdef(zinc, Zcoplanarangle, "coplanar angles in getmergeset", -1);
    qh_zdef(zinc, Zcoplanarcentrum, "coplanar centrums in getmergeset", -1);
    qh_zdef(zinc, Zconcaveridge, "concave ridges in getmergeset", -1);
}

// 0x001eee80
void qh_allstatF()
{
    qh_zdef(zdoc, Zdoc7, "statistics for merging", -1);
    qh_zdef(zinc, Zpremergetot, "merge iterations", -1);
    qh_zdef(zadd, Zmergeinittot, "ave. initial non-convex ridges per iteration", Zpremergetot);
    qh_zdef(zadd, Zmergeinitmax, "  maximum", -1);
    qh_zdef(zadd, Zmergesettot, "  ave. additional non-convex ridges per iteration", Zpremergetot);
    qh_zdef(zadd, Zmergesetmax, "  maximum additional in one pass", -1);
    qh_zdef(zadd, Zmergeinittot2, "initial non-convex ridges for post merging", -1);
    qh_zdef(zadd, Zmergesettot2, "  additional non-convex ridges", -1);
    qh_zdef(wmax, Wmaxoutside, "max distance of vertex or coplanar point above facet (w/roundoff)", -1);
    qh_zdef(wmin, Wminvertex, "max distance of merged vertex below facet (or roundoff)", -1);
    qh_zdef(zinc, Zwidefacet, "centrums frozen due to a wide merge", -1);
    qh_zdef(zinc, Zwidevertices, "centrums frozen due to extra vertices", -1);
    qh_zdef(zinc, Ztotmerge, "total number of facets or cycles of facets merged", -1);
    qh_zdef(zinc, Zmergesimplex, "merged a simplex", -1);
    qh_zdef(zinc, Zonehorizon, "simplices merged into coplanar horizon", -1);
    qh_zdef(zinc, Zcyclehorizon, "cycles of facets merged into coplanar horizon", -1);
    qh_zdef(zadd, Zcyclefacettot, "  ave. facets per cycle", Zcyclehorizon);
    qh_zdef(zmax, Zcyclefacetmax, "  max. facets", -1);
    qh_zdef(zinc, Zmergeintohorizon, "new facets merged into horizon", -1);
    qh_zdef(zinc, Zmergenew, "new facets merged", -1);
    qh_zdef(zinc, Zmergehorizon, "horizon facets merged into new facets", -1);
    qh_zdef(zinc, Zmergevertex, "vertices deleted by merging", -1);
    qh_zdef(zinc, Zcyclevertex, "vertices deleted by merging into coplanar horizon", -1);
    qh_zdef(zinc, Zdegenvertex, "vertices deleted by degenerate facet", -1);
    qh_zdef(zinc, Zmergeflipdup, "merges due to flipped facets in duplicated ridge", -1);
    qh_zdef(zinc, Zneighbor, "merges due to redundant neighbors", -1);
    qh_zdef(zadd, Ztestvneighbor, "non-convex vertex neighbors", -1);
}

// 0x001ef310
void qh_allstatG()
{
    qh_zdef(zinc, Zacoplanar, "merges due to angle coplanar facets", -1);
    qh_zdef(wadd, Wacoplanartot, "  average merge distance", Zacoplanar);
    qh_zdef(wmax, Wacoplanarmax, "  maximum merge distance", -1);
    qh_zdef(zinc, Zcoplanar, "merges due to coplanar facets", -1);
    qh_zdef(wadd, Wcoplanartot, "  average merge distance", Zcoplanar);
    qh_zdef(wmax, Wcoplanarmax, "  maximum merge distance", -1);
    qh_zdef(zinc, Zconcave, "merges due to concave facets", -1);
    qh_zdef(wadd, Wconcavetot, "  average merge distance", Zconcave);
    qh_zdef(wmax, Wconcavemax, "  maximum merge distance", -1);
    qh_zdef(zinc, Zavoidold, "coplanar/concave merges due to avoiding old merge", -1);
    qh_zdef(wadd, Wavoidoldtot, "  average merge distance", Zavoidold);
    qh_zdef(wmax, Wavoidoldmax, "  maximum merge distance", -1);
    qh_zdef(zinc, Zdegen, "merges due to degenerate facets", -1);
    qh_zdef(wadd, Wdegentot, "  average merge distance", Zdegen);
    qh_zdef(wmax, Wdegenmax, "  maximum merge distance", -1);
    qh_zdef(zinc, Zflipped, "merges due to removing flipped facets", -1);
    qh_zdef(wadd, Wflippedtot, "  average merge distance", Zflipped);
    qh_zdef(wmax, Wflippedmax, "  maximum merge distance", -1);
    qh_zdef(zinc, Zduplicate, "merges due to duplicated ridges", -1);
    qh_zdef(wadd, Wduplicatetot, "  average merge distance", Zduplicate);
    qh_zdef(wmax, Wduplicatemax, "  maximum merge distance", -1);
}

// 0x001ef680
void qh_allstatH()
{
    qh_zdef(zdoc, Zdoc8, "renamed vertex statistics", -1);
    qh_zdef(zinc, Zrenameshare, "renamed vertices shared by two facets", -1);
    qh_zdef(zinc, Zrenamepinch, "renamed vertices in a pinched facet", -1);
    qh_zdef(zinc, Zrenameall, "renamed vertices shared by multiple facets", -1);
    qh_zdef(zinc, Zfindfail, "rename failures due to duplicated ridges", -1);
    qh_zdef(zinc, Zdupridge, "  duplicate ridges detected", -1);
    qh_zdef(zinc, Zdelridge, "deleted ridges due to renamed vertices", -1);
    qh_zdef(zinc, Zdropneighbor, "dropped neighbors due to renamed vertices", -1);
    qh_zdef(zinc, Zdropdegen, "degenerate facets due to dropped neighbors", -1);
    qh_zdef(zinc, Zdelfacetdup, "  facets deleted because of no neighbors", -1);
    qh_zdef(zinc, Zremvertex, "vertices removed from facets due to no ridges", -1);
    qh_zdef(zinc, Zremvertexdel, "  deleted", -1);
    qh_zdef(zinc, Zintersectnum, "vertex intersections for locating redundant vertices", -1);
    qh_zdef(zinc, Zintersectfail, "intersections failed to find a redundant vertex", -1);
    qh_zdef(zinc, Zintersect, "intersections found redundant vertices", -1);
    qh_zdef(zadd, Zintersecttot, "   ave. number found per vertex", Zintersect);
    qh_zdef(zmax, Zintersectmax, "   max. found for a vertex", -1);
    qh_zdef(zinc, Zvertexridge, nullptr, -1);
    qh_zdef(zadd, Zvertexridgetot, "  ave. number of ridges per tested vertex", Zvertexridge);
    qh_zdef(zmax, Zvertexridgemax, "  max. number of ridges per tested vertex", -1);
    qh_zdef(zdoc, Zdoc10, "memory usage statistics (in bytes)", -1);
    qh_zdef(zadd, Zmemfacets, "for facets and their normals, neighbor and vertex sets", -1);
    qh_zdef(zadd, Zmemvertices, "for vertices and their neighbor sets", -1);
    qh_zdef(zadd, Zmempoints, "for input points and outside and coplanar sets", -1);
    qh_zdef(zadd, Zmemridges, "for ridges and their vertex sets", -1);
}

// 0x001efab0
void qh_allstatI()
{
    qhstat.vridges = qhstat.next;
    qh_zdef(zdoc, Zdoc11, "Voronoi ridge statistics", -1);
    qh_zdef(zinc, Zridge, "non-simplicial Voronoi vertices for all ridges", -1);
    qh_zdef(wadd, Wridge, "  ave. distance to ridge", Zridge);
    qh_zdef(wmax, Wridgemax, "  max. distance to ridge", -1);
    qh_zdef(zinc, Zridgemid, "bounded ridges", -1);
    qh_zdef(wadd, Wridgemid, "  ave. distance of midpoint to ridge", Zridgemid);
    qh_zdef(wmax, Wridgemidmax, "  max. distance of midpoint to ridge", -1);
    qh_zdef(zinc, Zridgeok, "bounded ridges with ok normal", -1);
    qh_zdef(wadd, Wridgeok, "  ave. angle to ridge", Zridgeok);
    qh_zdef(wmax, Wridgeokmax, "  max. angle to ridge", -1);
    qh_zdef(zinc, Zridge0, "bounded ridges with near-zero normal", -1);
    qh_zdef(wadd, Wridge0, "  ave. angle to ridge", Zridge0);
    qh_zdef(wmax, Wridge0max, "  max. angle to ridge", -1);
}

// 0x001efd00
void qh_allstatistics()
{
    for (int i = ZEND; i--;)
        qhstat.printed[i] = False;
}

// 0x001efd20. totals the hull's sizes, memory use, ridge angles and vertex distances.
void qh_collectstatistics()
{
    qh_qh.old_randomdist = qh_qh.RANDOMdist;
    qh_qh.RANDOMdist = False;
    zval_(Zmempoints) = qh_qh.num_points * qh_qh.normal_size + static_cast<int>(sizeof(qhT) + sizeof(qhstatT));
    zval_(Zmemfacets) = 0;
    zval_(Zmemridges) = 0;
    zval_(Zmemvertices) = 0;
    zval_(Zangle) = 0;
    wval_(Wangle) = 0.f;
    zval_(Znumridges) = 0;
    zval_(Znumfacets) = 0;
    zval_(Znumneighbors) = 0;
    zval_(Znumvertices) = 0;
    zval_(Znumvneighbors) = 0;
    zval_(Znummergetot) = 0;
    zval_(Znummergemax) = 0;
    zval_(Zvertices) = qh_qh.num_vertices - qh_setsize(qh_qh.del_vertices);
    if (qh_qh.MERGING || qh_qh.APPROXhull || qh_qh.JOGGLEmax < REALmax / 2)
        wmax_(Wmaxoutside, qh_qh.max_outside);
    if (qh_qh.MERGING)
        wmin_(Wminvertex, qh_qh.min_vertex);
    for (facetT* facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
        facet->seen = False;
    if (qh_qh.DELAUNAY)
    {
        for (facetT* facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
        {
            if (facet->upperdelaunay != qh_qh.UPPERdelaunay)
                facet->seen = True;
        }
    }
    for (facetT* facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
    {
        if (facet->visible && qh_qh.NEWfacets)
            continue;
        const int sizvertices = qh_setsize(facet->vertices);
        const int sizneighbors = qh_setsize(facet->neighbors);
        const int sizridges = qh_setsize(facet->ridges);
        zinc_(Znumfacets);
        zadd_(Znumvertices, sizvertices);
        zmax_(Zmaxvertices, sizvertices);
        zadd_(Znumneighbors, sizneighbors);
        zmax_(Zmaxneighbors, sizneighbors);
        zadd_(Znummergetot, facet->nummerge);
        zmax_(Znummergemax, facet->nummerge);
        if (sizridges)
        {
            zadd_(Znumridges, sizridges);
            zmax_(Zmaxridges, sizridges);
        }
        zadd_(Zmemfacets, static_cast<int>(sizeof(facetT) + qh_qh.normal_size + 2 * sizeof(setT) + SETelemsize * (sizneighbors + sizvertices)));
        if (facet->ridges)
        {
            zadd_(Zmemridges, static_cast<int>(sizeof(setT) + SETelemsize * sizridges +
                                               sizridges * (sizeof(ridgeT) + sizeof(setT) + SETelemsize * (qh_qh.hull_dim - 1)) / 2));
        }
        if (facet->outsideset)
            zadd_(Zmempoints, static_cast<int>(sizeof(setT) + SETelemsize * qh_setsize(facet->outsideset)));
        if (facet->coplanarset)
            zadd_(Zmempoints, static_cast<int>(sizeof(setT) + SETelemsize * qh_setsize(facet->coplanarset)));
        if (facet->seen)
            continue;
        facet->seen = True;
        for (facetT **neighborp = qh_setelems<facetT>(facet->neighbors), *neighbor; (neighbor = *neighborp++);)
        {
            if (neighbor == qh_DUPLICATEridge || neighbor == qh_MERGEridge || neighbor->seen || !facet->normal || !neighbor->normal)
                continue;
            const realT dotproduct = qh_getangle(facet->normal, neighbor->normal);
            zinc_(Zangle);
            wadd_(Wangle, dotproduct);
            wmax_(Wanglemax, dotproduct);
            wmin_(Wanglemin, dotproduct);
        }
        if (facet->normal)
        {
            for (vertexT **vertexp = qh_setelems<vertexT>(facet->vertices), *vertex; (vertex = *vertexp++);)
            {
                zinc_(Zdiststat);
                realT dist;
                qh_distplane(vertex->point, facet, &dist);
                wmax_(Wvertexmax, dist);
                wmin_(Wvertexmin, dist);
            }
        }
    }
    for (vertexT* vertex = qh_qh.vertex_list; vertex && vertex->next; vertex = vertex->next)
    {
        if (vertex->deleted)
            continue;
        zadd_(Zmemvertices, sizeof(vertexT));
        if (vertex->neighbors)
        {
            const int sizneighbors = qh_setsize(vertex->neighbors);
            zadd_(Znumvneighbors, sizneighbors);
            zmax_(Zmaxvneighbors, sizneighbors);
            zadd_(Zmemvertices, static_cast<int>(sizeof(vertexT) + SETelemsize * sizneighbors));
        }
    }
    qh_qh.RANDOMdist = qh_qh.old_randomdist;
}

// 0x001f01a0. nothing to free when the statistics are a global; shares its code with other empty functions.
void qh_freestatistics()
{
}

// 0x001f01b0. defines the statistics and sets each to its type's start value.
void qh_initstatistics()
{
    qhstat.next = 0;
    qh_allstatA();
    qh_allstatB();
    qh_allstatC();
    qh_allstatD();
    qh_allstatE();
    qh_allstatF();
    qh_allstatG();
    qh_allstatH();
    qh_allstatI();
    qhstat.init[zinc].i = 0;
    qhstat.init[zadd].i = 0;
    qhstat.init[zmin].i = INT_MAX;
    qhstat.init[zmax].i = INT_MIN;
    qhstat.init[wadd].r = 0.f;
    qhstat.init[wmin].r = REALmax;
    qhstat.init[wmax].r = -REALmax;
    for (int i = 0; i < ZEND; i++)
    {
        if (qhstat.type[i] > ZTYPEreal)
            qhstat.stats[i].r = qhstat.init[static_cast<unsigned char>(qhstat.type[i])].r;
        else if (qhstat.type[i] != zdoc)
            qhstat.stats[i].i = qhstat.init[static_cast<unsigned char>(qhstat.type[i])].i;
    }
}

// 0x001f0470. whether the statistics from index to the next heading have anything new to print.
boolT qh_newstats(int index, int* nextindex)
{
    boolT isnew = False;
    const int start = qhstat.type[qhstat.id[index]] == zdoc ? index + 1 : index;
    int i;
    for (i = start; i < qhstat.next && qhstat.type[qhstat.id[i]] != zdoc; i++)
    {
        if (!qh_nostatistic(qhstat.id[i]) && !qhstat.printed[qhstat.id[i]])
            isnew = True;
    }
    *nextindex = i;
    return isnew;
}

// 0x001f02b0. whether the statistic still has its start value.
boolT qh_nostatistic(int i)
{
    if ((qhstat.type[i] > ZTYPEreal && qhstat.stats[i].r == qhstat.init[static_cast<unsigned char>(qhstat.type[i])].r) ||
        (qhstat.type[i] < ZTYPEreal && qhstat.stats[i].i == qhstat.init[static_cast<unsigned char>(qhstat.type[i])].i))
        return True;
    return False;
}

// 0x001f07f0
void qh_printallstatistics(FILE* fp, const char* string)
{
    qh_allstatistics();
    qh_collectstatistics();
    qh_printstatistics(fp, string);
    qh_memstatistics(fp);
}

// 0x001f0580
void qh_printstatistics(FILE* fp, const char* string)
{
    realT ave;
    if (qh_qh.num_points != qh_qh.num_vertices)
    {
        wval_(Wpbalance) = 0.f;
        wval_(Wpbalance2) = 0.f;
    }
    else
    {
        wval_(Wpbalance2) = qh_stddev(zval_(Zpbalance), wval_(Wpbalance), wval_(Wpbalance2), &ave);
    }
    wval_(Wnewbalance2) = qh_stddev(zval_(Zprocessed), wval_(Wnewbalance), wval_(Wnewbalance2), &ave);
    fprintf(fp, "\n%s\n qhull invoked by: %s | %s\n%s with options:\n%s\n", string, qh_qh.rbox_command, qh_qh.qhull_command, qh_version,
            qh_qh.qhull_options);
    fprintf(fp,
            "\nprecision constants:\n"
            " %6.2g max. abs. coordinate in the (transformed) input ('Qbd:n')\n"
            " %6.2g max. roundoff error for distance computation ('En')\n"
            " %6.2g max. roundoff error for angle computations\n"
            " %6.2g min. distance for outside points ('Wn')\n"
            " %6.2g min. distance for visible facets ('Vn')\n"
            " %6.2g max. distance for coplanar facets ('Un')\n"
            " %6.2g max. facet width for recomputing centrum and area\n",
            qh_qh.MAXabs_coord, qh_qh.DISTround, qh_qh.ANGLEround, qh_qh.MINoutside, qh_qh.MINvisible, qh_qh.MAXcoplanar, qh_qh.WIDEfacet);
    if (qh_qh.KEEPnearinside)
        fprintf(fp, " %6.2g max. distance for near-inside points\n", qh_qh.NEARinside);
    if (qh_qh.premerge_cos < REALmax / 2)
        fprintf(fp, " %6.2g max. cosine for pre-merge angle\n", qh_qh.premerge_cos);
    if (qh_qh.PREmerge)
        fprintf(fp, " %6.2g radius of pre-merge centrum\n", qh_qh.premerge_centrum);
    if (qh_qh.postmerge_cos < REALmax / 2)
        fprintf(fp, " %6.2g max. cosine for post-merge angle\n", qh_qh.postmerge_cos);
    if (qh_qh.POSTmerge)
        fprintf(fp, " %6.2g radius of post-merge centrum\n", qh_qh.postmerge_centrum);
    fprintf(fp,
            " %6.2g max. distance for merging two simplicial facets\n"
            " %6.2g max. roundoff error for arithmetic operations\n"
            " %6.2g min. denominator for divisions\n"
            "  zero diagonal for Gauss: ",
            qh_qh.ONEmerge, static_cast<double>(REALepsilon), qh_qh.MINdenom);
    for (int k = 0; k < qh_qh.hull_dim; k++)
        fprintf(fp, "%6.2e ", qh_qh.NEARzero[k]);
    fprintf(fp, "\n\n");
    for (int i = 0; i < qhstat.next;)
        qh_printstats(fp, i, &i);
}

// 0x001f0300. start is unused.
void qh_printstatlevel(FILE* fp, int id, int start)
{
    if (id >= ZEND || qhstat.printed[id])
        return;
    if (qhstat.type[id] == zdoc)
    {
        fprintf(fp, "%s\n", qhstat.doc[id]);
        return;
    }
    if (qh_nostatistic(id) || !qhstat.doc[id])
        return;
    qhstat.printed[id] = True;
    const short count = qhstat.count[id];
    const int countid = static_cast<unsigned char>(count);
    if (count != -1 && qhstat.stats[countid].i == 0)
        fprintf(fp, " *0 cnt*");
    else if (qhstat.type[id] >= ZTYPEreal && count == -1)
        fprintf(fp, "%7.2g", qhstat.stats[id].r);
    else if (qhstat.type[id] >= ZTYPEreal && count != -1)
        fprintf(fp, "%7.2g", static_cast<double>(qhstat.stats[id].r) / qhstat.stats[countid].i);
    else if (qhstat.type[id] < ZTYPEreal && count == -1)
        fprintf(fp, "%7d", qhstat.stats[id].i);
    else if (qhstat.type[id] < ZTYPEreal && count != -1)
        fprintf(fp, "%7.3g", static_cast<double>(qhstat.stats[id].i) / qhstat.stats[countid].i);
    fprintf(fp, " %s\n", qhstat.doc[id]);
}

// 0x001f0520
void qh_printstats(FILE* fp, int index, int* nextindex)
{
    int nexti;
    if (qh_newstats(index, &nexti))
    {
        fprintf(fp, "\n");
        for (int j = index; j < nexti; j++)
            qh_printstatlevel(fp, qhstat.id[j], 0);
    }
    if (nextindex)
        *nextindex = nexti;
}
