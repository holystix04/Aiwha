// qhull's global settings and option parsing (global.c)

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "Qhull.h"

// 0x004f3d00
qhT qh_qh;

// 0x004327c4
const char qh_version[] = "version 2.6 1998/8/12";

// 0x001d4160
void qh_appendprint(qh_PRINT format)
{
    int i;
    for (i = 0; i < qh_PRINTEND; i++)
    {
        if (qh_qh.PRINTout[i] == format)
            break;
        if (!qh_qh.PRINTout[i])
        {
            qh_qh.PRINTout[i] = format;
            break;
        }
    }
}

// 0x001d4190
// MathEngine's stub: qhull gets no cpu time
unsigned long qh_clock()
{
    return 0;
}

// 0x001d41a0
void qh_freebuffers()
{
    if (qh_qh.IStracing >= 5)
        fprintf(qh_qh.ferr, "qh_freebuffers: freeing up global memory buffers\n");
    qh_memfree(qh_qh.NEARzero, qh_qh.hull_dim * sizeof(realT));
    qh_memfree(qh_qh.lower_threshold, (qh_qh.input_dim + 1) * sizeof(realT));
    qh_memfree(qh_qh.upper_threshold, (qh_qh.input_dim + 1) * sizeof(realT));
    qh_memfree(qh_qh.lower_bound, (qh_qh.input_dim + 1) * sizeof(realT));
    qh_memfree(qh_qh.upper_bound, (qh_qh.input_dim + 1) * sizeof(realT));
    qh_memfree(qh_qh.gm_matrix, (qh_qh.hull_dim + 1) * qh_qh.hull_dim * sizeof(coordT));
    qh_memfree(qh_qh.gm_row, (qh_qh.hull_dim + 1) * sizeof(coordT*));
    qh_qh.NEARzero = qh_qh.lower_threshold = qh_qh.upper_threshold = nullptr;
    qh_qh.lower_bound = qh_qh.upper_bound = nullptr;
    qh_qh.gm_matrix = nullptr;
    qh_qh.gm_row = nullptr;
    qh_setfree(&qh_qh.other_points);
    qh_setfree(&qh_qh.del_vertices);
    qh_setfree(&qh_qh.searchset);
    if (qh_qh.line)
        MeMemory.Destroy(qh_qh.line);
    if (qh_qh.half_space)
        MeMemory.Destroy(qh_qh.half_space);
    if (qh_qh.temp_malloc)
        MeMemory.Destroy(qh_qh.temp_malloc);
    if (qh_qh.feasible_point)
        MeMemory.Destroy(qh_qh.feasible_point);
    if (qh_qh.feasible_string)
        MeMemory.Destroy(qh_qh.feasible_string);
    qh_qh.line = qh_qh.feasible_string = nullptr;
    qh_qh.half_space = qh_qh.feasible_point = qh_qh.temp_malloc = nullptr;
    if (qh_qh.first_point && qh_qh.POINTSmalloc)
    {
        MeMemory.Destroy(qh_qh.first_point);
        qh_qh.first_point = nullptr;
    }
    if (qh_qh.input_points && qh_qh.input_malloc)
    {
        MeMemory.Destroy(qh_qh.input_points);
        qh_qh.input_points = nullptr;
    }
    if (qh_qh.IStracing >= 5)
        fprintf(qh_qh.ferr, "qh_freebuffers: finished\n");
}

// 0x001d4390
void qh_freebuild(boolT allmem)
{
    facetT* facet;
    vertexT* vertex;
    ridgeT *ridge, **ridgep;
    mergeT *merge, **mergep;
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_freebuild: free memory from qh_inithull and qh_buildhull\n");
    if (qh_qh.del_vertices)
        qh_settruncate(qh_qh.del_vertices, 0);
    if (allmem)
    {
        qh_clearcenters(qh_ASnone);
        while ((vertex = qh_qh.vertex_list))
        {
            if (vertex->next)
                qh_delvertex(vertex);
            else
            {
                qh_memfree(vertex, sizeof(vertexT));
                qh_qh.newvertex_list = qh_qh.vertex_list = nullptr;
            }
        }
    }
    else if (qh_qh.VERTEXneighbors)
    {
        for (vertex = qh_qh.vertex_list; vertex && vertex->next; vertex = vertex->next)
            qh_setfreelong(&(vertex->neighbors));
    }
    qh_qh.VERTEXneighbors = False;
    qh_qh.GOODclosest = nullptr;
    if (allmem)
    {
        for (facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
        {
            for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
                ridge->seen = False;
        }
        for (facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
        {
            if (facet->visible)
            {
                for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
                {
                    if (!otherfacet_(ridge, facet)->visible)
                        ridge->seen = True;
                }
            }
        }
        while ((facet = qh_qh.facet_list))
        {
            for (ridgep = qh_setelems<ridgeT>(facet->ridges); (ridge = *ridgep++);)
            {
                if (ridge->seen)
                {
                    qh_setfree(&(ridge->vertices));
                    qh_memfree(ridge, sizeof(ridgeT));
                }
                else
                    ridge->seen = True;
            }
            qh_setfree(&(facet->outsideset));
            qh_setfree(&(facet->coplanarset));
            qh_setfree(&(facet->neighbors));
            qh_setfree(&(facet->ridges));
            qh_setfree(&(facet->vertices));
            if (facet->next)
                qh_delfacet(facet);
            else
            {
                qh_memfree(facet, sizeof(facetT));
                qh_qh.visible_list = qh_qh.newfacet_list = qh_qh.facet_list = nullptr;
            }
        }
    }
    else
    {
        for (facet = qh_qh.facet_list; facet && facet->next; facet = facet->next)
        {
            qh_setfreelong(&(facet->outsideset));
            qh_setfreelong(&(facet->coplanarset));
            if (!facet->simplicial)
            {
                qh_setfreelong(&(facet->neighbors));
                qh_setfreelong(&(facet->ridges));
                qh_setfreelong(&(facet->vertices));
            }
        }
    }
    qh_setfree(&(qh_qh.hash_table));
    qh_memfree(qh_qh.interior_point, qh_qh.normal_size);
    qh_qh.interior_point = nullptr;
    for (mergep = qh_setelems<mergeT>(qh_qh.facet_mergeset); (merge = *mergep++);)
        qh_memfree(merge, sizeof(mergeT));
    qh_qh.facet_mergeset = nullptr;
    qh_qh.degen_mergeset = nullptr;
    qh_settempfree_all();
}

// 0x001d4670
void qh_freeqhull(boolT allmem)
{
    if (qh_qh.IStracing >= 1)
        fprintf(qh_qh.ferr, "qh_freeqhull: free global memory\n");
    qh_qh.NOerrexit = True;
    qh_freebuild(allmem);
    qh_freebuffers();
    qh_freestatistics();
    memset((char*)&qh_qh, 0, sizeof(qhT));
    qh_qh.NOerrexit = True;
}

// 0x001d7d50
void qh_init_B(coordT* points, int numpoints, int dim, boolT ismalloc)
{
    qh_initqhull_globals(points, numpoints, dim, ismalloc);
    if (qhmem.LASTsize == 0)
        qh_initqhull_mem();
    qh_initqhull_buffers();
    qh_initthresholds(qh_qh.qhull_command);
    if (qh_qh.PROJECTinput || (qh_qh.DELAUNAY && qh_qh.PROJECTdelaunay))
        qh_projectinput();
    if (qh_qh.SCALEinput)
        qh_scaleinput();
    if (qh_qh.ROTATErandom >= 0)
    {
        qh_randommatrix(qh_qh.gm_matrix, qh_qh.hull_dim, qh_qh.gm_row);
        if (qh_qh.DELAUNAY)
        {
            int k, lastk = qh_qh.hull_dim - 1;
            for (k = 0; k < lastk; k++)
            {
                qh_qh.gm_row[k][lastk] = 0.0;
                qh_qh.gm_row[lastk][k] = 0.0;
            }
            qh_qh.gm_row[lastk][lastk] = 1.0;
        }
        qh_gram_schmidt(qh_qh.hull_dim, qh_qh.gm_row);
        qh_rotateinput(qh_qh.gm_row);
    }
}

// 0x001d4ba0
void qh_initflags(const char* command)
{
    int k, i, lastproject;
    char *s = const_cast<char*>(command), *t, *prev_s, *start, key;
    boolT isgeom = False, wasproject;
    realT r;
    if (command != &qh_qh.qhull_command[0])
    {
        *qh_qh.qhull_command = '\0';
        strncat(qh_qh.qhull_command, command, sizeof(qh_qh.qhull_command));
    }
    while (*s && !isspace(*s))
        s++;
    while (*s)
    {
        while (*s && isspace(*s))
            s++;
        if (*s == '-')
            s++;
        if (!*s)
            break;
        prev_s = s;
        switch (*s++)
        {
        case 'd':
            qh_option("delaunay", nullptr, nullptr);
            qh_qh.DELAUNAY = True;
            break;
        case 'f':
            qh_option("facets", nullptr, nullptr);
            qh_appendprint(qh_PRINTfacets);
            break;
        case 'i':
            qh_option("incidence", nullptr, nullptr);
            qh_appendprint(qh_PRINTincidences);
            break;
        case 'm':
            qh_option("mathematica", nullptr, nullptr);
            qh_appendprint(qh_PRINTmathematica);
            break;
        case 'n':
            qh_option("normals", nullptr, nullptr);
            qh_appendprint(qh_PRINTnormals);
            break;
        case 'o':
            qh_option("offFile", nullptr, nullptr);
            qh_appendprint(qh_PRINToff);
            break;
        case 'p':
            qh_option("points", nullptr, nullptr);
            qh_appendprint(qh_PRINTpoints);
            break;
        case 's':
            qh_option("summary", nullptr, nullptr);
            qh_qh.PRINTsummary = True;
            break;
        case 'v':
            qh_option("voronoi", nullptr, nullptr);
            qh_qh.VORONOI = True;
            qh_qh.DELAUNAY = True;
            break;
        case 'A':
            if (!isdigit(*s) && *s != '.' && *s != '-')
                fprintf(qh_qh.ferr, "qhull warning: no maximum cosine angle given for option 'An'.  Ignored.\n");
            else
            {
                if (*s == '-')
                {
                    qh_qh.premerge_cos = -qh_strtod(s, &s);
                    qh_option("Angle-premerge-", nullptr, &qh_qh.premerge_cos);
                    qh_qh.PREmerge = True;
                }
                else
                {
                    qh_qh.postmerge_cos = qh_strtod(s, &s);
                    qh_option("Angle-postmerge", nullptr, &qh_qh.postmerge_cos);
                    qh_qh.POSTmerge = True;
                }
                qh_qh.MERGING = True;
            }
            break;
        case 'C':
            if (!isdigit(*s) && *s != '.' && *s != '-')
                fprintf(qh_qh.ferr, "qhull warning: no centrum radius given for option 'Cn'.  Ignored.\n");
            else
            {
                if (*s == '-')
                {
                    qh_qh.premerge_centrum = -qh_strtod(s, &s);
                    qh_option("Centrum-premerge-", nullptr, &qh_qh.premerge_centrum);
                    qh_qh.PREmerge = True;
                }
                else
                {
                    qh_qh.postmerge_centrum = qh_strtod(s, &s);
                    qh_option("Centrum-postmerge", nullptr, &qh_qh.postmerge_centrum);
                    qh_qh.POSTmerge = True;
                }
                qh_qh.MERGING = True;
            }
            break;
        case 'E':
            if (*s == '-')
                fprintf(qh_qh.ferr, "qhull warning: negative maximum roundoff given for option 'An'.  Ignored.\n");
            else if (!isdigit(*s))
                fprintf(qh_qh.ferr, "qhull warning: no maximum roundoff given for option 'En'.  Ignored.\n");
            else
            {
                qh_qh.DISTround = qh_strtod(s, &s);
                qh_option("Error-roundoff", nullptr, &qh_qh.DISTround);
                qh_qh.SETroundoff = True;
            }
            break;
        case 'H':
            start = s;
            qh_qh.HALFspace = True;
            qh_strtod(s, &t);
            while (t > s)
            {
                if (*t && !isspace(*t))
                {
                    if (*t == ',')
                        t++;
                    else
                        fprintf(qh_qh.ferr, "qhull warning: origin for Halfspace intersection should be 'Hn,n,n,...'\n");
                }
                s = t;
                qh_strtod(s, &t);
            }
            if (start < t)
            {
                if (!(qh_qh.feasible_string = (char*)MeMemory.CreateZeroed(t - start + 1)))
                {
                    fprintf(qh_qh.ferr, "qhull error: insufficient memory for 'Hn,n,n'\n");
                    qh_errexit(qh_ERRmem, nullptr, nullptr);
                }
                strncpy(qh_qh.feasible_string, start, t - start);
                qh_option("Halfspace-about", nullptr, nullptr);
                qh_option(qh_qh.feasible_string, nullptr, nullptr);
            }
            else
                qh_option("Halfspace", nullptr, nullptr);
            break;
        case 'R':
            if (!isdigit(*s))
                fprintf(qh_qh.ferr, "qhull warning: missing random perturbation for option 'Rn'.  Ignored\n");
            else
            {
                qh_qh.RANDOMfactor = qh_strtod(s, &s);
                qh_option("Random_perturb", nullptr, &qh_qh.RANDOMfactor);
                qh_qh.RANDOMdist = True;
            }
            break;
        case 'V':
            if (!isdigit(*s) && *s != '-')
                fprintf(qh_qh.ferr, "qhull warning: missing visible distance for option 'Vn'.  Ignored\n");
            else
            {
                qh_qh.MINvisible = qh_strtod(s, &s);
                qh_option("Visible", nullptr, &qh_qh.MINvisible);
            }
            break;
        case 'U':
            if (!isdigit(*s) && *s != '-')
                fprintf(qh_qh.ferr, "qhull warning: missing coplanar distance for option 'Un'.  Ignored\n");
            else
            {
                qh_qh.MAXcoplanar = qh_strtod(s, &s);
                qh_option("U-coplanar", nullptr, &qh_qh.MAXcoplanar);
            }
            break;
        case 'W':
            if (*s == '-')
                fprintf(qh_qh.ferr, "qhull warning: negative outside width for option 'Wn'.  Ignored.\n");
            else if (!isdigit(*s))
                fprintf(qh_qh.ferr, "qhull warning: missing outside width for option 'Wn'.  Ignored\n");
            else
            {
                qh_qh.MINoutside = qh_strtod(s, &s);
                qh_option("W-outside", nullptr, &qh_qh.MINoutside);
                qh_qh.APPROXhull = True;
            }
            break;
        case 'F':
            while (*s && !isspace(*s))
            {
                switch (*s++)
                {
                case 'a':
                    qh_option("Farea", nullptr, nullptr);
                    qh_appendprint(qh_PRINTarea);
                    qh_qh.GETarea = True;
                    break;
                case 'A':
                    qh_option("FArea-total", nullptr, nullptr);
                    qh_qh.GETarea = True;
                    break;
                case 'c':
                    qh_option("Fcoplanars", nullptr, nullptr);
                    qh_appendprint(qh_PRINTcoplanars);
                    break;
                case 'C':
                    qh_option("FCentrums", nullptr, nullptr);
                    qh_appendprint(qh_PRINTcentrums);
                    break;
                case 'd':
                    qh_option("Fd-cdd-in", nullptr, nullptr);
                    qh_qh.CDDinput = True;
                    break;
                case 'D':
                    qh_option("FD-cdd-out", nullptr, nullptr);
                    qh_qh.CDDoutput = True;
                    break;
                case 'F':
                    qh_option("FFacets-xridge", nullptr, nullptr);
                    qh_appendprint(qh_PRINTfacets_xridge);
                    break;
                case 'i':
                    qh_option("Finner", nullptr, nullptr);
                    qh_appendprint(qh_PRINTinner);
                    break;
                case 'I':
                    qh_option("FIds", nullptr, nullptr);
                    qh_appendprint(qh_PRINTids);
                    break;
                case 'm':
                    qh_option("Fmerges", nullptr, nullptr);
                    qh_appendprint(qh_PRINTmerges);
                    break;
                case 'n':
                    qh_option("Fneighbors", nullptr, nullptr);
                    qh_appendprint(qh_PRINTneighbors);
                    break;
                case 'N':
                    qh_option("FNeighbors-vertex", nullptr, nullptr);
                    qh_appendprint(qh_PRINTvneighbors);
                    break;
                case 'o':
                    qh_option("Fouter", nullptr, nullptr);
                    qh_appendprint(qh_PRINTouter);
                    break;
                case 'O':
                    if (qh_qh.PRINToptions1st)
                    {
                        qh_option("FOptions", nullptr, nullptr);
                        qh_appendprint(qh_PRINToptions);
                    }
                    else
                        qh_qh.PRINToptions1st = True;
                    break;
                case 'p':
                    qh_option("Fpoint-intersect", nullptr, nullptr);
                    qh_appendprint(qh_PRINTpointintersect);
                    break;
                case 'P':
                    qh_option("FPoint-nearest", nullptr, nullptr);
                    qh_appendprint(qh_PRINTpointnearest);
                    break;
                case 'Q':
                    qh_option("FQhull", nullptr, nullptr);
                    qh_appendprint(qh_PRINTqhull);
                    break;
                case 's':
                    qh_option("Fsummary", nullptr, nullptr);
                    qh_appendprint(qh_PRINTsummary);
                    break;
                case 'S':
                    qh_option("FSize", nullptr, nullptr);
                    qh_appendprint(qh_PRINTsize);
                    qh_qh.GETarea = True;
                    break;
                case 't':
                    qh_option("Ftriangles", nullptr, nullptr);
                    qh_appendprint(qh_PRINTtriangles);
                    break;
                case 'v':
                    qh_appendprint(qh_PRINTvertices);
                    break;
                case 'V':
                    qh_option("FVertex-average", nullptr, nullptr);
                    qh_appendprint(qh_PRINTaverage);
                    break;
                case 'x':
                    qh_option("Fxtremes", nullptr, nullptr);
                    qh_appendprint(qh_PRINTextremes);
                    break;
                default:
                    s--;
                    fprintf(qh_qh.ferr, "qhull warning: unknown 'F' output option %c, rest ignored\n", (int)s[0]);
                    while (*++s && !isspace(*s))
                        ;
                    break;
                }
            }
            break;
        case 'G':
            isgeom = True;
            qh_appendprint(qh_PRINTgeom);
            while (*s && !isspace(*s))
            {
                switch (*s++)
                {
                case 'a':
                    qh_option("Gall-points", nullptr, nullptr);
                    qh_qh.PRINTdots = True;
                    break;
                case 'c':
                    qh_option("Gcentrums", nullptr, nullptr);
                    qh_qh.PRINTcentrums = True;
                    break;
                case 'h':
                    qh_option("Gintersections", nullptr, nullptr);
                    qh_qh.DOintersections = True;
                    break;
                case 'i':
                    qh_option("Ginner", nullptr, nullptr);
                    qh_qh.PRINTinner = True;
                    break;
                case 'n':
                    qh_option("Gno-planes", nullptr, nullptr);
                    qh_qh.PRINTnoplanes = True;
                    break;
                case 'o':
                    qh_option("Gouter", nullptr, nullptr);
                    qh_qh.PRINTouter = True;
                    break;
                case 'p':
                    qh_option("Gpoints", nullptr, nullptr);
                    qh_qh.PRINTcoplanar = True;
                    break;
                case 'r':
                    qh_option("Gridges", nullptr, nullptr);
                    qh_qh.PRINTridges = True;
                    break;
                case 't':
                    qh_option("Gtransparent", nullptr, nullptr);
                    qh_qh.PRINTtransparent = True;
                    break;
                case 'v':
                    qh_option("Gvertices", nullptr, nullptr);
                    qh_qh.PRINTspheres = True;
                    break;
                case 'D':
                    if (!isdigit(*s))
                        fprintf(qh_qh.ferr, "qhull input error: missing dimension for option 'GDn'\n");
                    else
                    {
                        if (qh_qh.DROPdim >= 0)
                            fprintf(qh_qh.ferr, "qhull warning: can only drop one dimension.  Previous 'GD%d' ignored\n", qh_qh.DROPdim);
                        qh_qh.DROPdim = qh_strtol(s, &s);
                        qh_option("GDrop-dim", &qh_qh.DROPdim, nullptr);
                    }
                    break;
                default:
                    s--;
                    fprintf(qh_qh.ferr, "qhull warning: unknown 'G' print option %c, rest ignored\n", (int)s[0]);
                    while (*++s && !isspace(*s))
                        ;
                    break;
                }
            }
            break;
        case 'P':
            while (*s && !isspace(*s))
            {
                switch (*s++)
                {
                case 'd':
                case 'D':
                    key = s[-1];
                    i = qh_strtol(s, &s);
                    r = 0;
                    if (*s == ':')
                    {
                        s++;
                        r = qh_strtod(s, &s);
                    }
                    if (key == 'd')
                        qh_option("Pdrop-facets-dim-less", &i, &r);
                    else
                        qh_option("PDrop-facets-dim-more", &i, &r);
                    break;
                case 'g':
                    qh_option("Pgood-facets", nullptr, nullptr);
                    qh_qh.PRINTgood = True;
                    break;
                case 'G':
                    qh_option("PGood-facet-neighbors", nullptr, nullptr);
                    qh_qh.PRINTneighbors = True;
                    break;
                case 'o':
                    qh_option("Poutput-forced", nullptr, nullptr);
                    qh_qh.FORCEoutput = True;
                    break;
                case 'p':
                    qh_option("Pprecision-ignore", nullptr, nullptr);
                    qh_qh.PRINTprecision = False;
                    break;
                case 'A':
                    if (!isdigit(*s))
                        fprintf(qh_qh.ferr, "qhull input error: missing facet count for keep area option 'PAn'\n");
                    else
                    {
                        qh_qh.KEEParea = qh_strtol(s, &s);
                        qh_option("PArea-keep", &qh_qh.KEEParea, nullptr);
                        qh_qh.GETarea = True;
                    }
                    break;
                case 'F':
                    if (!isdigit(*s))
                        fprintf(qh_qh.ferr, "qhull input error: missing facet area for option 'PFn'\n");
                    else
                    {
                        qh_qh.KEEPminArea = qh_strtod(s, &s);
                        qh_option("PFacet-area-keep", nullptr, &qh_qh.KEEPminArea);
                        qh_qh.GETarea = True;
                    }
                    break;
                case 'M':
                    if (!isdigit(*s))
                        fprintf(qh_qh.ferr, "qhull input error: missing merge count for option 'PMn'\n");
                    else
                    {
                        qh_qh.KEEPmerge = qh_strtol(s, &s);
                        qh_option("PMerge-keep", &qh_qh.KEEPmerge, nullptr);
                    }
                    break;
                default:
                    s--;
                    fprintf(qh_qh.ferr, "qhull warning: unknown 'P' print option %c, rest ignored\n", (int)s[0]);
                    while (*++s && !isspace(*s))
                        ;
                    break;
                }
            }
            break;
        case 'Q':
            lastproject = -1;
            while (*s && !isspace(*s))
            {
                switch (*s++)
                {
                case 'b':
                case 'B':
                    key = s[-1];
                    if (key == 'b' && *s == 'B')
                    {
                        s++;
                        r = qh_DEFAULTbox;
                        qh_qh.SCALEinput = True;
                        qh_option("QbBound-unit-box", nullptr, &r);
                        break;
                    }
                    if (key == 'b' && *s == 'b')
                    {
                        s++;
                        qh_qh.SCALElast = True;
                        qh_option("Qbbound-last", nullptr, nullptr);
                        break;
                    }
                    k = qh_strtol(s, &s);
                    r = 0.0;
                    wasproject = False;
                    if (*s == ':')
                    {
                        s++;
                        if ((r = qh_strtod(s, &s)) == 0.0)
                        {
                            t = s;
                            while (*t && !isspace(*t))
                            {
                                if (toupper(*t++) == 'B' && k == qh_strtol(t, &t) && *t++ == ':' && qh_strtod(t, &t) == 0.0)
                                {
                                    qh_qh.PROJECTinput++;
                                    if (qh_qh.IStracing >= 2)
                                        fprintf(qh_qh.ferr, "qh_initflags: project dimension %d\n", k);
                                    qh_option("Qb-project-dim", &k, nullptr);
                                    wasproject = True;
                                    lastproject = k;
                                    break;
                                }
                            }
                        }
                    }
                    if (!wasproject)
                    {
                        if (lastproject == k && r == 0.0)
                            lastproject = -1;
                        else if (key == 'b')
                        {
                            qh_qh.SCALEinput = True;
                            if (r == 0.0)
                                r = -qh_DEFAULTbox;
                            qh_option("Qbound-dim-low", &k, &r);
                        }
                        else
                        {
                            qh_qh.SCALEinput = True;
                            if (r == 0.0)
                                r = qh_DEFAULTbox;
                            qh_option("QBound-dim-high", &k, &r);
                        }
                    }
                    break;
                case 'c':
                    qh_option("Qcoplanar-keep", nullptr, nullptr);
                    qh_qh.KEEPcoplanar = True;
                    break;
                case 'f':
                    qh_option("Qfurthest-outside", nullptr, nullptr);
                    qh_qh.BESToutside = True;
                    break;
                case 'g':
                    qh_option("Qgood-facets-only", nullptr, nullptr);
                    qh_qh.ONLYgood = True;
                    break;
                case 'i':
                    qh_option("Qinterior-keep", nullptr, nullptr);
                    qh_qh.KEEPinside = True;
                    break;
                case 'm':
                    qh_option("Qmax-outside-only", nullptr, nullptr);
                    qh_qh.ONLYmax = True;
                    break;
                case 'r':
                    qh_option("Qrandom-outside", nullptr, nullptr);
                    qh_qh.RANDOMoutside = True;
                    break;
                case 's':
                    qh_option("Qsearch-initial-simplex", nullptr, nullptr);
                    qh_qh.ALLpoints = True;
                    break;
                case 'u':
                    qh_option("QupperDelaunay", nullptr, nullptr);
                    qh_qh.UPPERdelaunay = True;
                    break;
                case 'v':
                    qh_option("Qvertex-neighbors-convex", nullptr, nullptr);
                    qh_qh.TESTvneighbors = True;
                    break;
                case 'x':
                    qh_option("Qxact-merge", nullptr, nullptr);
                    qh_qh.MERGEexact = True;
                    qh_qh.MERGING = True;
                    break;
                case 'z':
                    qh_option("Qz-infinity-point", nullptr, nullptr);
                    qh_qh.ATinfinity = True;
                    break;
                case '0':
                    qh_option("Q0-no-premerge", nullptr, nullptr);
                    qh_qh.NOpremerge = True;
                    break;
                case '1':
                    qh_option("Q1-no-angle-sort", nullptr, nullptr);
                    qh_qh.ANGLEmerge = False;
                    goto LABELcheckdigit;
                    break;
                case '2':
                    qh_option("Q2-no-merge-independent", nullptr, nullptr);
                    qh_qh.MERGEindependent = False;
                    goto LABELcheckdigit;
                    break;
                case '3':
                    qh_option("Q3-no-merge-vertices", nullptr, nullptr);
                    qh_qh.MERGEvertices = False;
                LABELcheckdigit:
                    if (isdigit(*s))
                        fprintf(qh_qh.ferr, "qhull warning: can not follow '1', '2', or '3' with a digit.  '%c' skipped.\n", *s++);
                    break;
                case '4':
                    qh_option("Q4-avoid-old-into-new", nullptr, nullptr);
                    qh_qh.AVOIDold = True;
                    break;
                case '5':
                    qh_option("Q5-no-check-outer", nullptr, nullptr);
                    qh_qh.SKIPcheckmax = True;
                    break;
                case '6':
                    qh_option("Q6-no-concave-merge", nullptr, nullptr);
                    qh_qh.SKIPconvex = True;
                    break;
                case '7':
                    qh_option("Q7-no-breadth-first", nullptr, nullptr);
                    qh_qh.VIRTUALmemory = True;
                    break;
                case '8':
                    qh_option("Q8-no-near-inside", nullptr, nullptr);
                    qh_qh.NOnearinside = True;
                    break;
                case '9':
                    qh_option("Q9-pick-furthest", nullptr, nullptr);
                    qh_qh.PICKfurthest = True;
                    break;
                case 'G':
                    i = qh_strtol(s, &t);
                    if (qh_qh.GOODpoint)
                        fprintf(qh_qh.ferr, "qhull warning: good point already defined for option 'QGn'.  Ignored\n");
                    else if (s == t)
                        fprintf(qh_qh.ferr, "qhull warning: missing good point id for option 'QGn'.  Ignored\n");
                    else if (i < 0 || *s == '-')
                    {
                        qh_qh.GOODpoint = i - 1;
                        qh_option("QGood-if-dont-see-point", &i, nullptr);
                    }
                    else
                    {
                        qh_qh.GOODpoint = i + 1;
                        qh_option("QGood-if-see-point", &i, nullptr);
                    }
                    s = t;
                    break;
                case 'J':
                    if (!isdigit(*s) && *s != '-')
                        qh_qh.JOGGLEmax = 0.0;
                    else
                    {
                        qh_qh.JOGGLEmax = (realT)qh_strtod(s, &s);
                        qh_option("QJoggle", nullptr, &qh_qh.JOGGLEmax);
                    }
                    break;
                case 'R':
                    if (!isdigit(*s) && *s != '-')
                        fprintf(qh_qh.ferr, "qhull warning: missing random seed for option 'QRn'.  Ignored\n");
                    else
                    {
                        qh_qh.ROTATErandom = i = qh_strtol(s, &s);
                        if (i > 0)
                            qh_option("QRotate-id", &i, nullptr);
                        else if (i < -1)
                            qh_option("QRandom-seed", &i, nullptr);
                    }
                    break;
                case 'V':
                    i = qh_strtol(s, &t);
                    if (qh_qh.GOODvertex)
                        fprintf(qh_qh.ferr, "qhull warning: good vertex already defined for option 'QVn'.  Ignored\n");
                    else if (s == t)
                        fprintf(qh_qh.ferr, "qhull warning: no good point id given for option 'QVn'.  Ignored\n");
                    else if (i < 0)
                    {
                        qh_qh.GOODvertex = i - 1;
                        qh_option("QV-good-facets-not-point", &i, nullptr);
                    }
                    else
                    {
                        qh_option("QV-good-facets-point", &i, nullptr);
                        qh_qh.GOODvertex = i + 1;
                    }
                    s = t;
                    break;
                default:
                    s--;
                    fprintf(qh_qh.ferr, "qhull warning: unknown 'Q' qhull option %c, rest ignored\n", (int)s[0]);
                    while (*++s && !isspace(*s))
                        ;
                    break;
                }
            }
            break;
        case 'T':
            while (*s && !isspace(*s))
            {
                if (isdigit(*s) || *s == '-')
                    qh_qh.IStracing = qh_strtol(s, &s);
                else
                    switch (*s++)
                    {
                    case 'c':
                        qh_option("Tcheck-frequently", nullptr, nullptr);
                        qh_qh.CHECKfrequently = True;
                        break;
                    case 's':
                        qh_option("Tstatistics", nullptr, nullptr);
                        qh_qh.PRINTstatistics = True;
                        break;
                    case 'v':
                        qh_option("Tverify", nullptr, nullptr);
                        qh_qh.VERIFYoutput = True;
                        break;
                    case 'z':
                        if (!qh_qh.fout)
                            fprintf(qh_qh.ferr, "qhull warning: output file undefined (stdout).  Option 'Tz' ignored.\n");
                        else
                        {
                            qh_option("Tz-stdout", nullptr, nullptr);
                            qh_qh.ferr = qh_qh.fout;
                            qhmem.ferr = qh_qh.fout;
                        }
                        break;
                    case 'C':
                        if (!isdigit(*s))
                            fprintf(qh_qh.ferr, "qhull warning: missing point id for cone for trace option 'TCn'.  Ignored\n");
                        else
                        {
                            i = qh_strtol(s, &s);
                            qh_option("TCone-stop", &i, nullptr);
                            qh_qh.STOPcone = i + 1;
                        }
                        break;
                    case 'F':
                        if (!isdigit(*s))
                            fprintf(qh_qh.ferr, "qhull warning: missing frequency count for trace option 'TFn'.  Ignored\n");
                        else
                        {
                            qh_qh.REPORTfreq = qh_strtol(s, &s);
                            qh_option("TFacet-log", &qh_qh.REPORTfreq, nullptr);
                            qh_qh.REPORTfreq2 = qh_qh.REPORTfreq / 2;
                        }
                        break;
                    case 'O':
                        if (s[0] != ' ' || s[1] == '\"' || isspace(s[1]))
                        {
                            s++;
                            fprintf(qh_qh.ferr,
                                    "qhull warning: option 'TO' mistyped.\nUse 'TO', one space, file name, and space or end-of-line.\nThe file name "
                                    "may be enclosed in single quotes.\nDo not use double quotes.  Option 'FO' ignored.\n");
                        }
                        else
                        {
                            char filename[500], *t = filename;
                            boolT isquote = False;
                            s++;
                            if (*s == '\'')
                            {
                                isquote = True;
                                s++;
                            }
                            while (*s)
                            {
                                if (t - filename >= static_cast<int>(sizeof(filename)) - 2)
                                {
                                    fprintf(qh_qh.ferr, "qhull error: filename for 'TO' too long.\n");
                                    qh_errexit(qh_ERRinput, nullptr, nullptr);
                                }
                                if (isquote)
                                {
                                    if (*s == '\'')
                                    {
                                        s++;
                                        isquote = False;
                                        break;
                                    }
                                }
                                else if (isspace(*s))
                                    break;
                                *(t++) = *s++;
                            }
                            *t = '\0';
                            if (isquote)
                                fprintf(qh_qh.ferr, "qhull error: missing end quote for option 'TO'.  Rest of line ignored.\n");
                            else if (!freopen(filename, "w", stdout))
                            {
                                fprintf(qh_qh.ferr, "qhull error: could not open file \"%s\".", filename);
                                qh_errexit(qh_ERRinput, nullptr, nullptr);
                            }
                            else
                            {
                                qh_option("TOutput-file", nullptr, nullptr);
                                qh_option(filename, nullptr, nullptr);
                            }
                        }
                        break;
                    case 'P':
                        if (!isdigit(*s))
                            fprintf(qh_qh.ferr, "qhull warning: missing point id for trace option 'TPn'.  Ignored\n");
                        else
                        {
                            qh_qh.TRACEpoint = qh_strtol(s, &s);
                            qh_option("Trace-point", &qh_qh.TRACEpoint, nullptr);
                        }
                        break;
                    case 'M':
                        if (!isdigit(*s))
                            fprintf(qh_qh.ferr, "qhull warning: missing merge id for trace option 'TMn'.  Ignored\n");
                        else
                        {
                            qh_qh.TRACEmerge = qh_strtol(s, &s);
                            qh_option("Trace-merge", &qh_qh.TRACEmerge, nullptr);
                        }
                        break;
                    case 'R':
                        if (!isdigit(*s))
                            fprintf(qh_qh.ferr, "qhull warning: missing rerun count for trace option 'TRn'.  Ignored\n");
                        else
                        {
                            qh_qh.RERUN = qh_strtol(s, &s);
                            qh_option("TRerun", &qh_qh.RERUN, nullptr);
                        }
                        break;
                    case 'V':
                        i = qh_strtol(s, &t);
                        if (s == t)
                            fprintf(qh_qh.ferr, "qhull warning: missing furthest point id for trace option 'TVn'.  Ignored\n");
                        else if (i < 0)
                        {
                            qh_qh.STOPpoint = i - 1;
                            qh_option("TV-stop-before-point", &i, nullptr);
                        }
                        else
                        {
                            qh_qh.STOPpoint = i + 1;
                            qh_option("TV-stop-after-point", &i, nullptr);
                        }
                        s = t;
                        break;
                    case 'W':
                        if (!isdigit(*s))
                            fprintf(qh_qh.ferr, "qhull warning: missing max width for trace option 'TWn'.  Ignored\n");
                        else
                        {
                            qh_qh.TRACEdist = (realT)qh_strtod(s, &s);
                            qh_option("TWide-trace", nullptr, &qh_qh.TRACEdist);
                        }
                        break;
                    default:
                        s--;
                        fprintf(qh_qh.ferr, "qhull warning: unknown 'T' trace option %c, rest ignored\n", (int)s[0]);
                        while (*++s && !isspace(*s))
                            ;
                        break;
                    }
            }
            break;
        default:
            fprintf(qh_qh.ferr, "qhull warning: unknown flag %c (%x)\n", (int)s[-1], (int)s[-1]);
            break;
        }
        if (s - 1 == prev_s && *s && !isspace(*s))
        {
            fprintf(qh_qh.ferr, "qhull warning: missing space after flag %c (%x); reserved for menu. Skipped.\n", (int)*prev_s, (int)*prev_s);
            while (*s && !isspace(*s))
                s++;
        }
    }
    if (isgeom && !qh_qh.FORCEoutput && qh_qh.PRINTout[1])
        fprintf(qh_qh.ferr, "qhull warning: additional output formats are not compatible with Geomview\n");
}

// 0x001d46d0
void qh_initqhull_buffers()
{
    int k;
    qh_qh.TEMPsize = (qhmem.LASTsize - sizeof(setT)) / SETelemsize;
    if (qh_qh.TEMPsize <= 0 || qh_qh.TEMPsize > qhmem.LASTsize)
        qh_qh.TEMPsize = 8;
    qh_qh.other_points = qh_setnew(qh_qh.TEMPsize);
    qh_qh.del_vertices = qh_setnew(qh_qh.TEMPsize);
    qh_qh.searchset = qh_setnew(qh_qh.TEMPsize);
    qh_qh.NEARzero = (realT*)qh_memalloc(qh_qh.hull_dim * sizeof(realT));
    qh_qh.lower_threshold = (realT*)qh_memalloc((qh_qh.input_dim + 1) * sizeof(realT));
    qh_qh.upper_threshold = (realT*)qh_memalloc((qh_qh.input_dim + 1) * sizeof(realT));
    qh_qh.lower_bound = (realT*)qh_memalloc((qh_qh.input_dim + 1) * sizeof(realT));
    qh_qh.upper_bound = (realT*)qh_memalloc((qh_qh.input_dim + 1) * sizeof(realT));
    for (k = qh_qh.input_dim + 1; k--;)
    {
        qh_qh.lower_threshold[k] = -REALmax;
        qh_qh.upper_threshold[k] = REALmax;
        qh_qh.lower_bound[k] = -REALmax;
        qh_qh.upper_bound[k] = REALmax;
    }
    qh_qh.gm_matrix = (coordT*)qh_memalloc((qh_qh.hull_dim + 1) * qh_qh.hull_dim * sizeof(coordT));
    qh_qh.gm_row = (coordT**)qh_memalloc((qh_qh.hull_dim + 1) * sizeof(coordT*));
}

// 0x001d6ea0
void qh_initqhull_globals(coordT* points, int numpoints, int dim, boolT ismalloc)
{
    int seed, pointsneeded, extra = 0, i, randi, k;
    boolT printgeom = False, printmath = False, printcoplanar = False;
    realT randr;
    realT factorial;
    time_t timedata;
    if (qh_qh.IStracing)
        fprintf(qh_qh.ferr, "qh_initqhull_globals: for %s | %s\n", qh_qh.rbox_command, qh_qh.qhull_command);
    qh_qh.POINTSmalloc = ismalloc;
    qh_qh.first_point = points;
    qh_qh.num_points = numpoints;
    qh_qh.hull_dim = qh_qh.input_dim = dim;
    if (!qh_qh.NOpremerge && !qh_qh.MERGEexact && !qh_qh.PREmerge && qh_qh.JOGGLEmax > REALmax / 2)
    {
        qh_qh.MERGING = True;
        if (qh_qh.hull_dim <= 4)
        {
            qh_qh.PREmerge = True;
            qh_option("_pre-merge", nullptr, nullptr);
        }
        else
        {
            qh_qh.MERGEexact = True;
            qh_option("_merge-exact", nullptr, nullptr);
        }
    }
    if (qh_qh.JOGGLEmax < REALmax / 2 && qh_qh.DELAUNAY && !qh_qh.SCALEinput && !qh_qh.SCALElast)
    {
        qh_qh.SCALElast = True;
        qh_option("Qbbound-last-qj", nullptr, nullptr);
    }
    if (qh_qh.MERGING && !qh_qh.POSTmerge && qh_qh.premerge_cos > REALmax / 2 && qh_qh.premerge_centrum == 0)
    {
        qh_qh.ZEROcentrum = True;
        qh_qh.ZEROall_ok = True;
        qh_option("_zero-centrum", nullptr, nullptr);
    }
    if (qh_qh.JOGGLEmax < REALmax / 2 && REALepsilon > 2e-8 && qh_qh.PRINTprecision)
        fprintf(qh_qh.ferr,
                "qhull warning: real epsilon, %2.2g, is probably too large for joggle ('QJn')\nRecompile with double precision reals (see user.h).\n",
                REALepsilon);
    if (!(qh_qh.PRINTgood || qh_qh.PRINTneighbors))
    {
        if (qh_qh.KEEParea || qh_qh.KEEPminArea < REALmax / 2 || qh_qh.KEEPmerge || qh_qh.DELAUNAY)
        {
            qh_qh.PRINTgood = True;
            qh_option("Pgood", nullptr, nullptr);
        }
    }
    if (qh_qh.DELAUNAY && qh_qh.KEEPcoplanar && !qh_qh.KEEPinside)
    {
        qh_qh.KEEPinside = True;
        qh_option("Qinterior-keep", nullptr, nullptr);
    }
    if (qh_qh.DELAUNAY && qh_qh.HALFspace)
    {
        fprintf(qh_qh.ferr, "qhull input error: can not use Delaunay ('d') or Voronoi ('v') with halfspace intersection ('H')\n");
        qh_errexit(qh_ERRinput, nullptr, nullptr);
    }
    if (!qh_qh.DELAUNAY && (qh_qh.UPPERdelaunay || qh_qh.ATinfinity))
    {
        fprintf(qh_qh.ferr, "qhull input error: use upper-Delaunay ('Qu') or infinity-point ('Qz') with Delaunay ('d') or Voronoi ('v')\n");
        qh_errexit(qh_ERRinput, nullptr, nullptr);
    }
    if (qh_qh.UPPERdelaunay && qh_qh.ATinfinity)
    {
        fprintf(qh_qh.ferr, "qhull input error: can not use infinity-point ('Qz') with upper-Delaunay ('Qu')\n");
        qh_errexit(qh_ERRinput, nullptr, nullptr);
    }
    if (qh_qh.SCALElast && !qh_qh.DELAUNAY)
        fprintf(qh_qh.ferr, "qhull input warning: option 'Qbb' (scale-last-coordinate) is normally used with 'd' or 'v'\n");
    qh_qh.DOcheckmax = (!qh_qh.FORCEoutput && !qh_qh.SKIPcheckmax && qh_qh.MERGING);
    qh_qh.KEEPnearinside = (qh_qh.DOcheckmax && !(qh_qh.KEEPinside && qh_qh.KEEPcoplanar) && !qh_qh.NOnearinside);
    if (qh_qh.MERGING)
        qh_qh.CENTERtype = qh_AScentrum;
    else if (qh_qh.VORONOI)
        qh_qh.CENTERtype = qh_ASvoronoi;
    if (qh_qh.TESTvneighbors && !qh_qh.MERGING)
    {
        fprintf(qh_qh.ferr, "qhull input error: test vertex neighbors ('Qv') needs a merge option\n");
        qh_errexit(qh_ERRinput, nullptr, nullptr);
    }
    if (qh_qh.PROJECTinput || (qh_qh.DELAUNAY && qh_qh.PROJECTdelaunay))
    {
        qh_qh.hull_dim -= qh_qh.PROJECTinput;
        if (qh_qh.DELAUNAY)
        {
            qh_qh.hull_dim++;
            extra = 1;
        }
    }
    if (qh_qh.hull_dim <= 1)
    {
        fprintf(qh_qh.ferr, "qhull error: dimension %d must be > 1\n", qh_qh.hull_dim);
        qh_errexit(qh_ERRinput, nullptr, nullptr);
    }
    for (k = 2, factorial = 1.0; k < qh_qh.hull_dim; k++)
        factorial *= k;
    qh_qh.AREAfactor = 1.0 / factorial;
    if (qh_qh.IStracing >= 2)
        fprintf(qh_qh.ferr, "qh_initqhull_globals: initialize globals.  dim %d numpoints %d malloc? %d projected %d to hull_dim %d\n", dim, numpoints,
                ismalloc, qh_qh.PROJECTinput, qh_qh.hull_dim);
    qh_qh.normal_size = qh_qh.hull_dim * sizeof(coordT);
    qh_qh.center_size = qh_qh.normal_size - sizeof(coordT);
    pointsneeded = qh_qh.hull_dim + 1;
    if (qh_qh.hull_dim > qh_DIMmergeVertex)
    {
        qh_qh.MERGEvertices = False;
        qh_option("Q3-no-merge-vertices-dim-high", nullptr, nullptr);
    }
    if (qh_qh.GOODpoint)
        pointsneeded++;
    if (qh_qh.RERUN > 1)
    {
        qh_qh.TRACElastrun = qh_qh.IStracing;
        if (qh_qh.IStracing != -1)
            qh_qh.IStracing = 0;
    }
    else if (qh_qh.TRACEpoint != -1 || qh_qh.TRACEdist < REALmax / 2 || qh_qh.TRACEmerge)
    {
        qh_qh.TRACElevel = (qh_qh.IStracing ? qh_qh.IStracing : 3);
        qh_qh.IStracing = 0;
    }
    if (qh_qh.ROTATErandom == 0 || qh_qh.ROTATErandom == -1)
    {
        seed = time(&timedata);
        if (qh_qh.ROTATErandom == -1)
        {
            seed = -seed;
            qh_option("QRandom-seed", &seed, nullptr);
        }
        else
            qh_option("QRotate-random", &seed, nullptr);
        qh_qh.ROTATErandom = seed;
    }
    seed = qh_qh.ROTATErandom;
    if (seed == INT_MIN)
        seed = 1;
    else if (seed < 0)
        seed = -seed;
    qh_srand(seed);
    randr = 0.0;
    for (i = 1000; i--;)
    {
        randi = qh_rand();
        randr += randi;
        if (randi > qh_RANDOMmax)
        {
            fprintf(qh_qh.ferr, "qhull configuration error (qh_RANDOMmax in user.h):\n   random integer %d > qh_RANDOMmax (%.8g)\n", randi,
                    qh_RANDOMmax);
            qh_errexit(qh_ERRinput, nullptr, nullptr);
        }
    }
    qh_srand(seed);
    randr = randr / 1000;
    if (randr < qh_RANDOMmax / 10)
        fprintf(qh_qh.ferr,
                "qhull configuration warning (qh_RANDOMmax in user.h):\n   average of 1000 randoms %.2g much less than expected (%.2g).\n   Is "
                "qh_RANDOMmax wrong?\n",
                randr, qh_RANDOMmax / 2.0);
    qh_qh.RANDOMa = 2.0 * qh_qh.RANDOMfactor / qh_RANDOMmax;
    qh_qh.RANDOMb = 1.0 - qh_qh.RANDOMfactor;
    if (qh_HASHfactor < 1.1)
    {
        fprintf(qh_qh.ferr, "qhull internal error (qh_initqhull_globals): qh_HASHfactor %d must be at least 1.1.  Qhull uses linear hash probing\n",
                qh_HASHfactor);
        qh_errexit(qh_ERRqhull, nullptr, nullptr);
    }
    if (numpoints + extra < pointsneeded)
    {
        fprintf(qh_qh.ferr, "qhull input error: not enough points (%d) to construct initial simplex (need %d)\n", numpoints, pointsneeded);
        qh_errexit(qh_ERRinput, nullptr, nullptr);
    }
    if (qh_qh.PRINTtransparent)
    {
        if (qh_qh.hull_dim != 4 || !qh_qh.DELAUNAY || qh_qh.VORONOI || qh_qh.DROPdim >= 0)
        {
            fprintf(qh_qh.ferr, "qhull input error: transparent Delaunay ('Gt') needs 3-d Delaunay ('d') w/o 'GDn'\n");
            qh_errexit(qh_ERRinput, nullptr, nullptr);
        }
        qh_qh.DROPdim = 3;
        qh_qh.PRINTridges = True;
    }
    for (i = qh_PRINTEND; i--;)
    {
        if (qh_qh.PRINTout[i] == qh_PRINTgeom)
            printgeom = True;
        else if (qh_qh.PRINTout[i] == qh_PRINTmathematica)
            printmath = True;
        else if (qh_qh.PRINTout[i] == qh_PRINTcoplanars)
            printcoplanar = True;
        else if (qh_qh.PRINTout[i] == qh_PRINTpointnearest)
            printcoplanar = True;
        else if (qh_qh.PRINTout[i] == qh_PRINTpointintersect && !qh_qh.HALFspace)
        {
            fprintf(qh_qh.ferr, "qhull input error: option 'Fp' is only used for \nhalfspace intersection ('Hn,n,n').\n");
            qh_errexit(qh_ERRinput, nullptr, nullptr);
        }
        else if (qh_qh.PRINTout[i] == qh_PRINTtriangles && (qh_qh.HALFspace || qh_qh.VORONOI))
        {
            fprintf(qh_qh.ferr, "qhull input error: option 'Ft' is not available for Voronoi vertices or halfspace intersection\n");
            qh_errexit(qh_ERRinput, nullptr, nullptr);
        }
        else if (qh_qh.PRINTout[i] == qh_PRINTcentrums && qh_qh.VORONOI)
        {
            fprintf(qh_qh.ferr, "qhull input error: option 'Fc' is not available for Voronoi vertices ('v')\n");
            qh_errexit(qh_ERRinput, nullptr, nullptr);
        }
        else if (qh_qh.PRINTout[i] == qh_PRINTvertices)
        {
            if (qh_qh.VORONOI)
                qh_option("Fvoronoi", nullptr, nullptr);
            else
                qh_option("Fvertices", nullptr, nullptr);
        }
    }
    if (!qh_qh.KEEPcoplanar && !qh_qh.KEEPinside && !qh_qh.ONLYgood)
    {
        if ((qh_qh.PRINTcoplanar && qh_qh.PRINTspheres) || printcoplanar)
            fprintf(qh_qh.ferr, "qhull input warning: options 'Fc', 'FP', and 'Gp' need option 'Qc' or 'Qi' to record coplanar/inside points\n");
    }
    if (printmath && (qh_qh.hull_dim > 3 || qh_qh.VORONOI || qh_qh.HALFspace))
    {
        fprintf(qh_qh.ferr, "qhull input error: Mathematica output is only available for 2-d and 3-d convex hulls and Delaunay triangulations\n");
        qh_errexit(qh_ERRinput, nullptr, nullptr);
    }
    if (printgeom)
    {
        if (qh_qh.hull_dim > 4)
        {
            fprintf(qh_qh.ferr, "qhull input error: Geomview output is only available for 2-d, 3-d and 4-d\n");
            qh_errexit(qh_ERRinput, nullptr, nullptr);
        }
        if (qh_qh.PRINTnoplanes &&
            !(qh_qh.PRINTcoplanar + qh_qh.PRINTcentrums + qh_qh.PRINTdots + qh_qh.PRINTspheres + qh_qh.DOintersections + qh_qh.PRINTridges))
        {
            fprintf(qh_qh.ferr, "qhull input error: no output specified for Geomview\n");
            qh_errexit(qh_ERRinput, nullptr, nullptr);
        }
        if (qh_qh.VORONOI && (qh_qh.hull_dim > 3 || qh_qh.DROPdim >= 0))
        {
            fprintf(qh_qh.ferr, "qhull input error: Geomview output for Voronoi diagrams only for 2-d\n");
            qh_errexit(qh_ERRinput, nullptr, nullptr);
        }
        if (qh_qh.hull_dim == 4 && qh_qh.DROPdim == -1 && (qh_qh.PRINTcoplanar || qh_qh.PRINTspheres || qh_qh.PRINTcentrums))
        {
            fprintf(
                qh_qh.ferr,
                "qhull input warning: coplanars, vertices, and centrums output not\navailable for 4-d output (ignored).  Could use 'GDn' instead.\n");
            qh_qh.PRINTcoplanar = qh_qh.PRINTspheres = qh_qh.PRINTcentrums = False;
        }
    }
    qh_qh.PRINTdim = qh_qh.hull_dim;
    if (qh_qh.DROPdim >= 0)
    {
        if (qh_qh.DROPdim < qh_qh.hull_dim)
        {
            qh_qh.PRINTdim--;
            if (!printgeom || qh_qh.hull_dim < 3)
                fprintf(qh_qh.ferr, "qhull input warning: drop dimension 'GD%d' is only available for 3-d/4-d Geomview\n", qh_qh.DROPdim);
        }
        else
            qh_qh.DROPdim = -1;
    }
    else if (qh_qh.VORONOI)
    {
        qh_qh.DROPdim = qh_qh.hull_dim - 1;
        qh_qh.PRINTdim = qh_qh.hull_dim - 1;
    }
}

// 0x001d4820
void qh_initqhull_mem()
{
    int numsizes;
    int i;
    numsizes = 8 + 10;
    qh_meminitbuffers(qh_qh.IStracing, qh_MEMalign, numsizes, qh_MEMbufsize, qh_MEMinitbuf);
    qh_memsize(sizeof(vertexT));
    if (qh_qh.MERGING)
    {
        qh_memsize(sizeof(ridgeT));
        qh_memsize(sizeof(mergeT));
    }
    qh_memsize(sizeof(facetT));
    i = sizeof(setT) + (qh_qh.hull_dim - 1) * SETelemsize;
    qh_memsize(i);
    qh_memsize(qh_qh.normal_size);
    i += SETelemsize;
    qh_memsize(i);
    qh_user_memsizes();
    qh_memsetup();
}

// 0x001d48b0
void qh_initqhull_start(FILE* infile, FILE* outfile, FILE* errfile)
{
    qh_clock();
    memset((char*)&qh_qh, 0, sizeof(qhT));
    strcat(qh_qh.qhull, "qhull");
    qh_initstatistics();
    qh_qh.ANGLEmerge = True;
    qh_qh.DROPdim = -1;
    qh_qh.ferr = errfile;
    qh_qh.fin = infile;
    qh_qh.fout = outfile;
    qh_qh.furthest_id = -1;
    qh_qh.JOGGLEmax = REALmax;
    qh_qh.KEEPminArea = REALmax;
    qh_qh.last_low = REALmax;
    qh_qh.last_high = REALmax;
    qh_qh.last_newhigh = REALmax;
    qh_qh.max_outside = 0.0;
    qh_qh.max_vertex = 0.0;
    qh_qh.MAXabs_coord = 0.0;
    qh_qh.MAXsumcoord = 0.0;
    qh_qh.MAXwidth = -REALmax;
    qh_qh.MERGEindependent = True;
    qh_qh.MINdenom_1 = 0.0;
    qh_qh.MINoutside = 0.0;
    qh_qh.MINvisible = REALmax;
    qh_qh.MAXcoplanar = REALmax;
    qh_qh.outside_err = REALmax;
    qh_qh.premerge_centrum = 0.0;
    qh_qh.premerge_cos = REALmax;
    qh_qh.PRINTprecision = True;
    qh_qh.PRINTradius = 0.0;
    qh_qh.postmerge_cos = REALmax;
    qh_qh.postmerge_centrum = 0.0;
    qh_qh.ROTATErandom = INT_MIN;
    qh_qh.MERGEvertices = True;
    qh_qh.totarea = 0.0;
    qh_qh.totvol = 0.0;
    qh_qh.TRACEdist = REALmax;
    qh_qh.TRACEpoint = -1;
    qh_qh.tracefacet_id = UINT_MAX;
    qh_qh.tracevertex_id = UINT_MAX;
    qh_srand(1);
}

// 0x001d7880
void qh_initthresholds(const char* command)
{
    realT value;
    int index, maxdim, k;
    char* s = const_cast<char*>(command);
    char key;
    maxdim = qh_qh.input_dim;
    if (qh_qh.DELAUNAY && (qh_qh.PROJECTdelaunay || qh_qh.PROJECTinput))
        maxdim++;
    while (*s)
    {
        if (*s == '-')
            s++;
        if (*s == 'P')
        {
            s++;
            while (*s && !isspace(key = *s++))
            {
                if (key == 'd' || key == 'D')
                {
                    if (!isdigit(*s))
                    {
                        fprintf(qh_qh.ferr, "qhull warning: no dimension given for Print option '%c' at: %s.  Ignored\n", key, s - 1);
                        continue;
                    }
                    index = qh_strtol(s, &s);
                    if (index >= qh_qh.hull_dim)
                    {
                        fprintf(qh_qh.ferr, "qhull warning: dimension %d for Print option '%c' is >= %d.  Ignored\n", index, key, qh_qh.hull_dim);
                        continue;
                    }
                    if (*s == ':')
                    {
                        s++;
                        value = qh_strtod(s, &s);
                        if (fabs((double)value) > 1.0)
                        {
                            fprintf(qh_qh.ferr, "qhull warning: value %2.4g for Print option %c is > +1 or < -1.  Ignored\n", value, key);
                            continue;
                        }
                    }
                    else
                        value = 0.0;
                    if (key == 'd')
                        qh_qh.lower_threshold[index] = value;
                    else
                        qh_qh.upper_threshold[index] = value;
                }
            }
        }
        else if (*s == 'Q')
        {
            s++;
            while (*s && !isspace(key = *s++))
            {
                if (key == 'b' && *s == 'B')
                {
                    s++;
                    for (k = maxdim; k--;)
                    {
                        qh_qh.lower_bound[k] = -qh_DEFAULTbox;
                        qh_qh.upper_bound[k] = qh_DEFAULTbox;
                    }
                }
                else if (key == 'b' && *s == 'b')
                    s++;
                else if (key == 'b' || key == 'B')
                {
                    if (!isdigit(*s))
                    {
                        fprintf(qh_qh.ferr, "qhull warning: no dimension given for Qhull option %c.  Ignored\n", key);
                        continue;
                    }
                    index = qh_strtol(s, &s);
                    if (index >= maxdim)
                    {
                        fprintf(qh_qh.ferr, "qhull warning: dimension %d for Qhull option %c is >= %d.  Ignored\n", index, key, maxdim);
                        continue;
                    }
                    if (*s == ':')
                    {
                        s++;
                        value = qh_strtod(s, &s);
                    }
                    else if (key == 'b')
                        value = -qh_DEFAULTbox;
                    else
                        value = qh_DEFAULTbox;
                    if (key == 'b')
                        qh_qh.lower_bound[index] = value;
                    else
                        qh_qh.upper_bound[index] = value;
                }
            }
        }
        else
        {
            while (*s && !isspace(*s))
                s++;
        }
        while (isspace(*s))
            s++;
    }
    for (k = qh_qh.hull_dim; k--;)
    {
        if (qh_qh.lower_threshold[k] > -REALmax / 2)
        {
            qh_qh.GOODthreshold = True;
            if (qh_qh.upper_threshold[k] < REALmax / 2)
            {
                qh_qh.SPLITthresholds = True;
                qh_qh.GOODthreshold = False;
                break;
            }
        }
        else if (qh_qh.upper_threshold[k] < REALmax / 2)
            qh_qh.GOODthreshold = True;
    }
}

// 0x001d4a40
void qh_option(const char* option, int* i, realT* r)
{
    char buf[200];
    int len, maxlen;
    snprintf(buf, sizeof(buf), "  %s", option);
    if (i)
        snprintf(buf + strlen(buf), sizeof(buf) - strlen(buf), " %d", *i);
    if (r)
        snprintf(buf + strlen(buf), sizeof(buf) - strlen(buf), " %2.2g", *r);
    len = strlen(buf);
    qh_qh.qhull_optionlen += len;
    maxlen = sizeof(qh_qh.qhull_options) - len - 1;
    maximize_(maxlen, 0);
    if (qh_qh.qhull_optionlen >= 80 && maxlen > 0)
    {
        qh_qh.qhull_optionlen = len;
        strncat(qh_qh.qhull_options, "\n", maxlen--);
    }
    strncat(qh_qh.qhull_options, buf, maxlen);
}

// 0x001d4b40
double qh_strtod(const char* s, char** endp)
{
    double result;
    result = strtod(s, endp);
    if (s < (*endp) && (*endp)[-1] == ' ')
        (*endp)--;
    return result;
}

// 0x001d4b70
int qh_strtol(const char* s, char** endp)
{
    int result;
    result = (int)strtol(s, endp, 10);
    if (s < (*endp) && (*endp)[-1] == ' ')
        (*endp)--;
    return result;
}
