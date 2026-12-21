#pragma once

// qhull 2.6 (1998/8/12), the convex hull library MathEngine links into karma for convex meshes. built with float
// coordinates, statistics and tracing on; malloc and free go through MeMemory and the cpu clock is a stub.
// names follow qhull's own.

#include <cfloat>
#include <climits>
#include <csetjmp>
#include <cstdio>

#include "Karma.h"

typedef float        realT;
typedef realT        coordT;
typedef coordT       pointT;
typedef unsigned int boolT;
typedef unsigned int flagT;

#define True  1
#define False 0

typedef struct facetT  facetT;
typedef struct ridgeT  ridgeT;
typedef struct vertexT vertexT;
typedef struct setT    setT;

#define REALmax FLT_MAX
#define REALmin FLT_MIN
#define REALepsilon FLT_EPSILON
#define qh_REALdigits 8
#define qh_REAL_1 "%6.8g "
#define qh_REAL_2n "%6.8g %6.8g\n"
#define qh_REAL_3n "%6.8g %6.8g %6.8g\n"

// error codes for qh_errexit
enum
{
    qh_ERRnone = 0,
    qh_ERRinput,
    qh_ERRsingular,
    qh_ERRprec,
    qh_ERRmem,
    qh_ERRqhull
};

// ---------------------------------------------------------------------------------------------- sets

void qh_errexit(int exitcode, facetT* facet, ridgeT* ridge);

union setelemT
{
    void* p;
    int   i;
};

// a sorted or unsorted array of pointers ending in null. e[maxsize].i holds the size plus one, or 0 when full.
struct setT
{
    int      maxsize;
    setelemT e[1];
};

#define SETelemsize ((int)sizeof(setelemT))

// the elements of a set, or an empty list for a null set
template <class T>
inline T** qh_setelems(setT* Set)
{
    static void* const Empty = nullptr;
    return Set ? reinterpret_cast<T**>(&Set->e[0].p) : reinterpret_cast<T**>(const_cast<void**>(&Empty));
}
template <class T>
inline T* SETfirst_(setT* Set) { return static_cast<T*>(Set->e[0].p); }
template <class T>
inline T* SETsecond_(setT* Set) { return static_cast<T*>(Set->e[1].p); }
template <class T>
inline T* SETelem_(setT* Set, int n) { return static_cast<T*>(Set->e[n].p); }
inline int* SETsizeaddr_(setT* Set) { return &Set->e[Set->maxsize].i; }
inline boolT SETempty_(setT* Set) { return !Set || !Set->e[0].p; }
// the size of a non-null set
inline int SETreturnsize_(setT* Set)
{
    const int Size = *SETsizeaddr_(Set);
    return Size ? Size - 1 : Set->maxsize;
}

void   qh_setaddnth(setT** setp, int nth, void* newelem);
void   qh_setappend(setT** setp, void* elem);
void   qh_setappend_set(setT** setp, setT* setA);
void   qh_setappend2ndlast(setT** setp, void* elem);
void   qh_setcheck(setT* set, const char* tname, int id);
void   qh_setcompact(setT* set);
setT*  qh_setcopy(setT* set, int extra);
void*  qh_setdel(setT* set, void* elem);
void*  qh_setdellast(setT* set);
void*  qh_setdelnth(setT* set, int nth);
void*  qh_setdelnthsorted(setT* set, int nth);
void*  qh_setdelsorted(setT* set, void* newelem);
int    qh_setequal(setT* setA, setT* setB);
int    qh_setequal_except(setT* setA, void* skipelemA, setT* setB, void* skipelemB);
int    qh_setequal_skip(setT* setA, int skipA, setT* setB, int skipB);
void   qh_setfree(setT** setp);
void   qh_setfreelong(setT** setp);
int    qh_setin(setT* set, void* setelem);
int    qh_setindex(setT* set, void* setelem);
void   qh_setlarger(setT** setp);
void*  qh_setlast(setT* set);
setT*  qh_setnew(int size);
setT*  qh_setnew_delnthsorted(setT* set, int size, int nth, int prepend);
void   qh_setprint(FILE* fp, const char* string, setT* set);
void   qh_setreplace(setT* set, void* oldelem, void* newelem);
int    qh_setsize(setT* set);
setT*  qh_settemp(int setsize);
void   qh_settempfree(setT** set);
void   qh_settempfree_all();
setT*  qh_settemppop();
void   qh_settemppush(setT* set);
void   qh_settruncate(setT* set, int size);
int    qh_setunique(setT** set, void* elem);
void   qh_setzero(setT* set, int index, int size);

// ---------------------------------------------------------------------------------------------- memory

// short allocations come from free lists of fixed sizes carved out of big buffers; long ones go to MeMemory
struct qhmemT
{
    int    BUFsize;
    int    BUFinit;
    int    TABLEsize;
    int    NUMsizes;
    int    LASTsize;
    int    ALIGNmask;
    void** freelists;
    int*   sizetable;
    int*   indextable;
    void*  curbuffer;
    void*  freemem;
    int    freesize;
    setT*  tempstack;
    FILE*  ferr;
    int    IStracing;
    int    cntquick;
    int    cntshort;
    int    cntlong;
    int    curlong;
    int    freeshort;
    int    freelong;
    int    totshort;
    int    totlong;
    int    maxlong;
    int    cntlarger;
    int    totlarger;
};

// 0x004df618
extern qhmemT qhmem;

enum
{
    qhmem_ERRmem   = 4,
    qhmem_ERRqhull = 5
};

void* qh_memalloc(int insize);
void  qh_memfree(void* object, int size);
void  qh_memfreeshort(int* curlong, int* totlong);
void  qh_meminit(FILE* ferr);
void  qh_meminitbuffers(int tracelevel, int alignment, int numsizes, int bufsize, int bufinit);
void  qh_memsetup();
void  qh_memsize(int size);
void  qh_memstatistics(FILE* fp);

// the inline short allocation: pops the free list for the size, or falls back to qh_memalloc
inline void* qh_memalloc_(int size)
{
    void** freelistp = qhmem.freelists + qhmem.indextable[size];
    if (void* object = *freelistp)
    {
        qhmem.cntquick++;
        *freelistp = *static_cast<void**>(object);
        return object;
    }
    return qh_memalloc(size);
}

// the inline short free: pushes the object on the free list for its size
inline void qh_memfree_(void* object, int size)
{
    void** freelistp = qhmem.freelists + qhmem.indextable[size];
    qhmem.freeshort++;
    *static_cast<void**>(object) = *freelistp;
    *freelistp = object;
}

// ---------------------------------------------------------------------------------------------- statistics

enum statistics
{
    Zacoplanar, Wacoplanarmax, Wacoplanartot, Zangle, Wangle, Wanglemax, Wanglemin, Zangletests, Wareatot,
    Wareamax, Wareamin, Zavoidold, Wavoidoldmax, Wavoidoldtot, Zback0, Zbestcentrum, Zbestdist, Zcentrumtests,
    Zcheckpart, Zcomputefurthest, Zconcave, Wconcavemax, Wconcavetot, Zconcaveridges, Zconcaveridge, Zcoplanar,
    Wcoplanarmax, Wcoplanartot, Zcoplanarangle, Zcoplanarcentrum, Zcoplanarhorizon, Zcoplanarinside, Zcoplanarpart,
    Zcoplanarridges, Wcpu, Zcyclefacetmax, Zcyclefacettot, Zcyclehorizon, Zcyclevertex, Zdegen, Wdegenmax,
    Wdegentot, Zdegenvertex, Zdelfacetdup, Zdelridge, Zdelvertextot, Zdelvertexmax, Zdetsimplex, Zdistcheck,
    Zdistconvex, Zdistgood, Zdistio, Zdistplane, Zdiststat, Zdistvertex, Zdistzero, Zdoc1, Zdoc2, Zdoc3, Zdoc4,
    Zdoc5, Zdoc6, Zdoc7, Zdoc8, Zdoc9, Zdoc10, Zdoc11, Zdropdegen, Zdropneighbor, Zdupflip, Zduplicate,
    Wduplicatemax, Wduplicatetot, Zdupridge, Zdupsame, Zfindfail, Zflipped, Wflippedmax, Wflippedtot,
    Zflippedfacets, Zgauss0, Zgoodfacet, Zhashlookup, Zhashridge, Zhashridgetest, Zhashtests, Zinsidevisible,
    Zintersect, Zintersectfail, Zintersectmax, Zintersectnum, Zintersecttot, Zmaxneighbors, Wmaxout, Wmaxoutside,
    Zmaxridges, Zmaxvertex, Zmaxvertices, Zmaxvneighbors, Zmemfacets, Zmempoints, Zmemridges, Zmemvertices,
    Zmergeflipdup, Zmergehorizon, Zmergeinittot, Zmergeinitmax, Zmergeinittot2, Zmergeintohorizon, Zmergenew,
    Zmergesettot, Zmergesetmax, Zmergesettot2, Zmergesimplex, Zmergevertex, Wmindenom, Wminvertex, Zminnorm,
    Zmultiridge, Znearlysingular, Zneighbor, Wnewbalance, Wnewbalance2, Znewfacettot, Znewfacetmax, Znewvertex,
    Wnewvertex, Wnewvertexmax, Znoarea, Znotgood, Znotgoodnew, Znotmax, Znumfacets, Znummergemax, Znummergetot,
    Znumneighbors, Znumridges, Znumvertices, Znumvisibility, Znumvneighbors, Zonehorizon, Zpartcoplanar,
    Zpartinside, Zpartition, Zpartitionall, Zpartnear, Zpbalance, Wpbalance, Wpbalance2, Zpostfacets, Zpremergetot,
    Zprocessed, Zremvertex, Zremvertexdel, Zrenameall, Zrenamepinch, Zrenameshare, Zretry, Wretrymax, Zridge,
    Wridge, Wridgemax, Zridge0, Wridge0, Wridge0max, Zridgemid, Wridgemid, Wridgemidmax, Zridgeok, Wridgeok,
    Wridgeokmax, Zsearchpoints, Zsetplane, Ztestvneighbor, Ztotcheck, Ztothorizon, Ztotmerge, Ztotpartcoplanar,
    Ztotpartition, Ztotridges, Ztotvertices, Ztotvisible, Wvertexmax, Wvertexmin, Zvertexridge, Zvertexridgetot,
    Zvertexridgemax, Zvertices, Zvisfacettot, Zvisfacetmax, Zvisvertextot, Zvisvertexmax, Zwidefacet,
    Zwidevertices, ZEND
};

enum ztypes
{
    zdoc,
    zinc,
    zadd,
    zmax,
    zmin,
    ZTYPEreal,
    wadd,
    wmax,
    wmin,
    ZTYPEend
};

union intrealT
{
    int   i;
    realT r;
};

struct qhstatT
{
    intrealT      stats[ZEND];
    unsigned char id[ZEND + 10];
    const char*   doc[ZEND];
    short         count[ZEND];
    char          type[ZEND];
    char          printed[ZEND];
    intrealT      init[ZTYPEend];
    int           next;
    int           precision;
    int           vridges;
    int           tempi;
    realT         tempr;
};

// 0x004f32e0
extern qhstatT qhstat;

// the statistics macros
inline int&   zval_(int id) { return qhstat.stats[id].i; }
inline realT& wval_(int id) { return qhstat.stats[id].r; }
inline void   zinc_(int id) { qhstat.stats[id].i++; }
inline void   zadd_(int id, int val) { qhstat.stats[id].i += val; }
inline void   wadd_(int id, realT val) { qhstat.stats[id].r += val; }
inline void   zmax_(int id, int val)
{
    if (qhstat.stats[id].i < val)
        qhstat.stats[id].i = val;
}
inline void zmin_(int id, int val)
{
    if (qhstat.stats[id].i > val)
        qhstat.stats[id].i = val;
}
inline void wmax_(int id, realT val)
{
    if (qhstat.stats[id].r < val)
        qhstat.stats[id].r = val;
}
inline void wmin_(int id, realT val)
{
    if (qhstat.stats[id].r > val)
        qhstat.stats[id].r = val;
}

void  qh_allstatA();
void  qh_allstatB();
void  qh_allstatC();
void  qh_allstatD();
void  qh_allstatE();
void  qh_allstatF();
void  qh_allstatG();
void  qh_allstatH();
void  qh_allstatI();
void  qh_allstatistics();
void  qh_collectstatistics();
void  qh_freestatistics();
void  qh_initstatistics();
boolT qh_newstats(int index, int* nextindex);
boolT qh_nostatistic(int i);
void  qh_printallstatistics(FILE* fp, const char* string);
void  qh_printstatistics(FILE* fp, const char* string);
void  qh_printstatlevel(FILE* fp, int id, int start);
void  qh_printstats(FILE* fp, int index, int* nextindex);

// ---------------------------------------------------------------------------------------------- hull

typedef enum
{
    qh_ASnone = 0,
    qh_ASvoronoi,
    qh_AScentrum
} qh_CENTER;

typedef enum
{
    qh_PRINTnone = 0, qh_PRINTarea, qh_PRINTaverage, qh_PRINTcoplanars, qh_PRINTcentrums, qh_PRINTfacets,
    qh_PRINTfacets_xridge, qh_PRINTgeom, qh_PRINTids, qh_PRINTinner, qh_PRINTneighbors, qh_PRINTnormals,
    qh_PRINTouter, qh_PRINTincidences, qh_PRINTmathematica, qh_PRINTmerges, qh_PRINToff, qh_PRINToptions,
    qh_PRINTpointintersect, qh_PRINTpointnearest, qh_PRINTpoints, qh_PRINTqhull, qh_PRINTsize, qh_PRINTsummary,
    qh_PRINTtriangles, qh_PRINTvertices, qh_PRINTvneighbors, qh_PRINTextremes, qh_PRINTEND
} qh_PRINT;

struct facetT
{
    coordT  furthestdist;
    coordT  maxoutside;
    coordT  offset;
    coordT* normal;
    union
    {
        realT   area;
        facetT* replace;
        facetT* samecycle;
        facetT* newcycle;
    } f;
    coordT*  center;
    facetT*  previous;
    facetT*  next;
    setT*    vertices;
    setT*    ridges;
    setT*    neighbors;
    setT*    outsideset;
    setT*    coplanarset;
    unsigned visitid;
    unsigned id;
    unsigned nummerge : 9;
    flagT    newfacet : 1;
    flagT    visible : 1;
    flagT    toporient : 1;
    flagT    simplicial : 1;
    flagT    seen : 1;
    flagT    seen2 : 1;
    flagT    flipped : 1;
    flagT    upperdelaunay : 1;
    flagT    notfurthest : 1;
    flagT    good : 1;
    flagT    isarea : 1;
    flagT    dupridge : 1;
    flagT    mergeridge : 1;
    flagT    mergeridge2 : 1;
    flagT    coplanar : 1;
    flagT    mergehorizon : 1;
    flagT    cycledone : 1;
    flagT    tested : 1;
    flagT    keepcentrum : 1;
    flagT    newmerge : 1;
    flagT    degenerate : 1;
    flagT    redundant : 1;
};

#define qh_MAXnummerge 511

struct ridgeT
{
    setT*    vertices;
    facetT*  top;
    facetT*  bottom;
    unsigned id : 24;
    flagT    seen : 1;
    flagT    tested : 1;
    flagT    nonconvex : 1;
};

struct vertexT
{
    vertexT* next;
    vertexT* previous;
    pointT*  point;
    setT*    neighbors;
    unsigned visitid;
    unsigned id : 24;
    flagT    seen : 1;
    flagT    seen2 : 1;
    flagT    delridge : 1;
    flagT    deleted : 1;
    flagT    newlist : 1;
};

// every global of a qhull run
struct qhT
{
    boolT ALLpoints;
    boolT ANGLEmerge;
    boolT APPROXhull;
    realT MINoutside;
    boolT ATinfinity;
    boolT AVOIDold;
    boolT BESToutside;
    boolT CDDinput;
    boolT CDDoutput;
    boolT CHECKfrequently;
    realT premerge_cos;
    realT postmerge_cos;
    boolT DELAUNAY;
    boolT DOintersections;
    int DROPdim;
    boolT FORCEoutput;
    int GOODpoint;
    pointT* GOODpointp;
    boolT GOODthreshold;
    int GOODvertex;
    pointT* GOODvertexp;
    boolT HALFspace;
    int IStracing;
    int KEEParea;
    boolT KEEPcoplanar;
    boolT KEEPinside;
    int KEEPmerge;
    realT KEEPminArea;
    realT MAXcoplanar;
    boolT MERGEexact;
    boolT MERGEindependent;
    boolT MERGING;
    realT premerge_centrum;
    realT postmerge_centrum;
    boolT MERGEvertices;
    realT MINvisible;
    boolT NOnearinside;
    boolT NOpremerge;
    boolT ONLYgood;
    boolT ONLYmax;
    boolT PICKfurthest;
    boolT POSTmerge;
    boolT PREmerge;
    boolT PRINTcentrums;
    boolT PRINTcoplanar;
    int PRINTdim;
    boolT PRINTdots;
    boolT PRINTgood;
    boolT PRINTinner;
    boolT PRINTneighbors;
    boolT PRINTnoplanes;
    boolT PRINToptions1st;
    boolT PRINTouter;
    boolT PRINTprecision;
    qh_PRINT PRINTout[qh_PRINTEND];
    boolT PRINTridges;
    boolT PRINTspheres;
    boolT PRINTstatistics;
    boolT PRINTsummary;
    boolT PRINTtransparent;
    boolT PROJECTdelaunay;
    int PROJECTinput;
    boolT QUICKhelp;
    boolT RANDOMdist;
    realT RANDOMfactor;
    realT RANDOMa;
    realT RANDOMb;
    boolT RANDOMoutside;
    int REPORTfreq;
    int REPORTfreq2;
    int RERUN;
    int ROTATErandom;
    boolT SCALEinput;
    boolT SCALElast;
    boolT SETroundoff;
    boolT SKIPcheckmax;
    boolT SKIPconvex;
    boolT SPLITthresholds;
    int STOPcone;
    int STOPpoint;
    boolT TESTvneighbors;
    int TRACElevel;
    int TRACElastrun;
    int TRACEpoint;
    realT TRACEdist;
    int TRACEmerge;
    boolT UPPERdelaunay;
    boolT VERIFYoutput;
    boolT VIRTUALmemory;
    boolT VORONOI;
    realT AREAfactor;
    boolT DOcheckmax;
    char* feasible_string;
    coordT* feasible_point;
    boolT GETarea;
    boolT KEEPnearinside;
    int hull_dim;
    int input_dim;
    int num_points;
    pointT* first_point;
    boolT POINTSmalloc;
    pointT* input_points;
    boolT input_malloc;
    char qhull_command[256];
    char rbox_command[256];
    char qhull_options[512];
    int qhull_optionlen;
    int qhull_optionsiz;
    boolT VERTEXneighbors;
    boolT ZEROcentrum;
    realT* upper_threshold;
    realT* lower_threshold;
    realT* upper_bound;
    realT* lower_bound;
    realT ANGLEround;
    realT centrum_radius;
    realT cos_max;
    realT DISTround;
    realT MAXabs_coord;
    realT MAXlastcoord;
    realT MAXsumcoord;
    realT MAXwidth;
    realT MINdenom_1;
    realT MINdenom;
    realT MINdenom_1_2;
    realT MINdenom_2;
    realT MINlastcoord;
    boolT NARROWhull;
    realT* NEARzero;
    realT NEARinside;
    realT ONEmerge;
    realT outside_err;
    realT WIDEfacet;
    char qhull[6];
    void* old_stat;
    jmp_buf errexit;
    char jmpXtra[40];
    jmp_buf restartexit;
    char jmpXtra2[40];
    FILE* fin;
    FILE* fout;
    FILE* ferr;
    pointT* interior_point;
    int normal_size;
    int center_size;
    int TEMPsize;
    facetT* facet_list;
    facetT* facet_tail;
    facetT* facet_next;
    facetT* newfacet_list;
    facetT* visible_list;
    int num_visible;
    unsigned tracefacet_id;
    facetT* tracefacet;
    unsigned tracevertex_id;
    vertexT* tracevertex;
    vertexT* vertex_list;
    vertexT* vertex_tail;
    vertexT* newvertex_list;
    int num_facets;
    int num_vertices;
    int num_outside;
    int num_good;
    unsigned facet_id;
    unsigned ridge_id;
    unsigned vertex_id;
    unsigned long hulltime;
    boolT ALLOWrestart;
    int build_cnt;
    qh_CENTER CENTERtype;
    int furthest_id;
    facetT* GOODclosest;
    realT JOGGLEmax;
    boolT maxoutdone;
    realT max_outside;
    realT max_vertex;
    realT min_vertex;
    boolT NEWfacets;
    boolT findbestnew;
    boolT findbest_notsharp;
    boolT NOerrexit;
    realT PRINTcradius;
    realT PRINTradius;
    boolT POSTmerging;
    int printoutvar;
    int printoutnum;
    boolT QHULLfinished;
    realT totarea;
    realT totvol;
    unsigned int visit_id;
    unsigned int vertex_visit;
    boolT ZEROall_ok;
    boolT WAScoplanar;
    setT* facet_mergeset;
    setT* degen_mergeset;
    setT* hash_table;
    setT* other_points;
    setT* del_vertices;
    coordT* gm_matrix;
    coordT** gm_row;
    char* line;
    int maxline;
    coordT* half_space;
    coordT* temp_malloc;
    boolT ERREXITcalled;
    boolT firstcentrum;
    realT last_low;
    realT last_high;
    realT last_newhigh;
    unsigned lastreport;
    int mergereport;
    boolT old_randomdist;
    int ridgeoutnum;
    void* old_qhstat;
    setT* old_tempstack;
    setT* searchset;
};

// 0x004f3d00
extern qhT qh_qh;

// the facet on the other side of the ridge
inline facetT* otherfacet_(ridgeT* ridge, facetT* facet)
{
    return ridge->top == facet ? ridge->bottom : ridge->top;
}

// the id, or -1 for none
template <class T>
inline int getid_(T* p)
{
    return p ? static_cast<int>(p->id) : -1;
}

template <class T, class U>
inline void maximize_(T& maxval, U val)
{
    if (maxval < val)
        maxval = static_cast<T>(val);
}

template <class T, class U>
inline void minimize_(T& minval, U val)
{
    if (minval > val)
        minval = static_cast<T>(val);
}

// MathEngine's version string for qhull
extern const char qh_version[];

// neighbor markers for duplicated and merged ridges
#define qh_DUPLICATEridge (reinterpret_cast<facetT*>(1))
#define qh_MERGEridge     (reinterpret_cast<facetT*>(2))

// ---------------------------------------------------------------------------------------------- settings (user.h)

#define qh_RANDOMmax       ((realT)2147483646UL)
#define qh_QUICKhelp       0
#define qh_SECticks        100
#define qh_MAXoutside      1
#define qh_ORIENTclock     0
#define qh_HASHfactor      2
#define qh_VERIFYdirect    1000000
#define qh_INITIALsearch   6
#define qh_INITIALmax      8
#define qh_JOGGLEdefault   30000.0
#define qh_JOGGLEincrease  10.0
#define qh_JOGGLEretry     2
#define qh_JOGGLEagain     1
#define qh_JOGGLEmaxincrease 1e-2
#define qh_JOGGLEmaxretry  100
#define qh_MEMalign        (sizeof(realT) > sizeof(void*) ? sizeof(realT) : sizeof(void*))
#define qh_MEMbufsize      0x10000
#define qh_MEMinitbuf      0x20000
#define qh_INFINITE        -10.101
#define qh_DEFAULTbox      0.5
#define qh_DIMmergeVertex  6
#define qh_DIMreduceBuild  5
#define qh_BESTcentrum     20
#define qh_BESTcentrum2    2
#define qh_BESTnonconvex   15
#define qh_MAXnewmerges    2
#define qh_MAXnewcentrum   5
#define qh_COPLANARratio   3
#define qh_RATIOnearinside 5
#define qh_USEfindbestnew  50
#define qh_WIDEcoplanar    6
#define qh_MAXnarrow       -0.98
#define qh_WARNnarrow      -0.9999
#define qh_ZEROdelaunay    2
#define qh_ALL             True
#define qh_NOupper         True
#define qh_ALGORITHMfault  0
#define qh_DATAfault       1
#define qh_MERGEapex       True
#define qh_ANGLEredundant  6.0
#define qh_ANGLEdegen      5.0
#define qh_ANGLEconcave    1.5
#define qh_MAXfirst        200
#define qh_MINradius       0.02
#define qh_GEOMepsilon     2e-3
#define qh_WHITESPACE      " \n\t\v\r\f"

// the cutoff for a point to be clearly outside, when merging
inline realT qh_DISToutside()
{
    return 4 * qh_qh.MINoutside < 2 * qh_qh.max_outside ? 2 * qh_qh.max_outside : 4 * qh_qh.MINoutside;
}

// qh_rand's seed. 0x00432a74
extern int qh_rand_seed;

// ---------------------------------------------------------------------------------------------- merging and output types

typedef enum
{
    MRGnone = 0,
    MRGcoplanar,
    MRGanglecoplanar,
    MRGconcave,
    MRGflip,
    MRGridge,
    MRGdegen,
    MRGredundant,
    ENDmrg
} mergeType;

// a merge of two facets on facet_mergeset or degen_mergeset
struct mergeT
{
    realT     angle;
    facetT*   facet1;
    facetT*   facet2;
    mergeType type;
};

typedef enum
{
    qh_RIDGEall = 0,
    qh_RIDGEinner,
    qh_RIDGEouter
} qh_RIDGE;

typedef void (*printvridgeT)(FILE* fp, vertexT* vertex, vertexT* vertexA, setT* centers, boolT unbounded);

// ---------------------------------------------------------------------------------------------- functions

int  qh_rand();
// the cpu clock for qhull's timing; always 0 on the xbox
unsigned long qh_clock();
void qh_willdelete(facetT* facet, facetT* replace);
void qh_srand(int seed);
void qh_errexit2(int exitcode, facetT* facet, facetT* otherfacet);
void qh_errprint(const char* string, facetT* atfacet, facetT* otherfacet, ridgeT* atridge, vertexT* atvertex);
int  qh_new_qhull(int dim, int numpoints, coordT* points, boolT ismalloc, const char* qhull_cmd, FILE* outfile, FILE* errfile);
int  qh_pointid(pointT* point);
void qh_printfacetlist(facetT* facetlist, setT* facets, boolT printall);
void qh_printhelp_degenerate(FILE* fp);
void qh_printhelp_singular(FILE* fp);
void qh_user_memsizes();

// geom.c, geom2.c
void      qh_backnormal(realT** rows, int numrow, int numcol, boolT sign, coordT* normal, boolT* nearzero);
void      qh_distplane(pointT* point, facetT* facet, realT* dist);
facetT*   qh_findbest(pointT* point, facetT* startfacet, boolT bestoutside, boolT newfacets, boolT noupper, realT* dist, boolT* isoutside, int* numpart);
facetT*   qh_findbestnew(pointT* point, facetT* startfacet, realT* dist, boolT* isoutside, int* numpart);
void      qh_gausselim(realT** rows, int numrow, int numcol, boolT* sign, boolT* nearzero);
DOUBLE    qh_getangle(pointT* vect1, pointT* vect2);
pointT*   qh_getcenter(setT* vertices);
pointT*   qh_getcentrum(facetT* facet);
realT     qh_getdistance(facetT* facet, facetT* neighbor, realT* mindist, realT* maxdist);
void      qh_normalize(coordT* normal, int dim, boolT toporient);
void      qh_normalize2(coordT* normal, int dim, boolT toporient, realT* minnorm, boolT* ismin);
pointT*   qh_projectpoint(pointT* point, facetT* facet, realT dist);
void      qh_setfacetplane(facetT* facet);
void      qh_sethyperplane_det(int dim, coordT** rows, coordT* point0, boolT toporient, coordT* normal, realT* offset, boolT* nearzero);
void      qh_sethyperplane_gauss(int dim, coordT** rows, pointT* point0, boolT toporient, coordT* normal, coordT* offset, boolT* nearzero);
coordT*   qh_copypoints(coordT* points, int numpoints, int dimension);
void      qh_crossproduct(int dim, realT vecA[3], realT vecB[3], realT vecC[3]);
realT     qh_determinant(realT** rows, int dim, boolT* nearzero);
realT     qh_detjoggle(pointT* points, int numpoints, int dimension);
void      qh_detroundoff();
realT     qh_detsimplex(pointT* apex, setT* points, int dim, boolT* nearzero);
realT     qh_distnorm(int dim, pointT* point, pointT* normal, realT* offsetp);
realT     qh_distround(int dimension, realT maxabs, realT maxsumabs);
realT     qh_divzero(realT numer, realT denom, realT mindenom1, boolT* zerodiv);
realT     qh_facetarea(facetT* facet);
realT     qh_facetarea_simplex(int dim, coordT* apex, setT* vertices, vertexT* notvertex, boolT toporient, coordT* normal, realT* offset);
pointT*   qh_facetcenter(setT* vertices);
boolT     qh_findbestsharp(pointT* point, facetT** bestfacet, realT* bestdist, int* numpart);
facetT*   qh_findgooddist(pointT* point, facetT* facetA, realT* distp, facetT** facetlist);
void      qh_getarea(facetT* facetlist);
boolT     qh_gram_schmidt(int dim, realT** row);
boolT     qh_inthresholds(coordT* normal, realT* angle);
void      qh_joggleinput();
realT*    qh_maxabsval(realT* normal, int dim);
setT*     qh_maxmin(pointT* points, int numpoints, int dimension);
realT     qh_maxouter();
void      qh_maxsimplex(int dim, setT* maxpoints, pointT* points, int numpoints, setT** simplex);
boolT     qh_orientoutside(facetT* facet);
void      qh_outerinner(facetT* facet, realT* outerplane, realT* innerplane);
DOUBLE    qh_pointdist(pointT* point1, pointT* point2, int dim);
void      qh_printmatrix(FILE* fp, const char* string, realT** rows, int numrow, int numcol);
void      qh_printpoints(FILE* fp, const char* string, setT* points);
void      qh_projectinput();
void      qh_projectpoints(signed char* project, int n, realT* points, int numpoints, int dim, realT* newpoints, int newdim);
int       qh_rand();
void      qh_srand(int seed);
realT     qh_randomfactor();
void      qh_randommatrix(realT* buffer, int dim, realT** rows);
void      qh_rotateinput(realT** rows);
void      qh_rotatepoints(realT* points, int numpoints, int dim, realT** row);
void      qh_scaleinput();
void      qh_scalelast(coordT* points, int numpoints, int dim, coordT low, coordT high, coordT newhigh);
void      qh_scalepoints(pointT* points, int numpoints, int dim, realT* newlows, realT* newhighs);
void      qh_setdelaunay(int dim, int count, pointT* points);
boolT     qh_sethalfspace(int dim, coordT* coords, coordT** nextp, coordT* normal, coordT* offset, coordT* feasible);
coordT*   qh_sethalfspace_all(int dim, int count, coordT* halfspaces, pointT* feasible);
pointT*   qh_voronoi_center(int dim, setT* points);
// poly.c
void      qh_appendfacet(facetT* facet);
void      qh_appendvertex(vertexT* vertex);
void      qh_attachnewfacets();
boolT     qh_checkflipped(facetT* facet, realT* distp, boolT allerror);
void      qh_delfacet(facetT* facet);
void      qh_deletevisible();
setT*     qh_facetintersect(facetT* facetA, facetT* facetB, int* skipA,int* skipB, int prepend);
unsigned  qh_gethash(int hashsize, setT* set, int size, int firstindex, void* skipelem);
facetT*   qh_makenewfacet(setT* vertices, boolT toporient,facetT* horizon);
void      qh_makenewplanes();
facetT*   qh_makenew_nonsimplicial(facetT* visible, vertexT* apex, int* numnew);
facetT*   qh_makenew_nonsimplicial(facetT* visible, vertexT* apex, int* numnew);
facetT*   qh_makenew_simplicial(facetT* visible, vertexT* apex, int* numnew);
void      qh_matchneighbor(facetT* newfacet, int newskip, int hashsize, int* hashcount);
void      qh_matchnewfacets();
boolT     qh_matchvertices(int firstindex, setT* verticesA, int skipA, setT* verticesB, int* skipB, boolT* same);
facetT*   qh_newfacet();
ridgeT*   qh_newridge();
int       qh_pointid(pointT* point);
void      qh_removefacet(facetT* facet);
void      qh_removevertex(vertexT* vertex);
void      qh_updatevertices();
// poly2.c
void      qh_addhash(void* newelem, setT* hashtable, int hashsize, unsigned hash);
void      qh_check_bestdist();
void      qh_check_maxout();
void      qh_check_maxout();
void      qh_check_output();
void      qh_check_point(pointT* point, facetT* facet, realT* maxoutside, realT* maxdist, facetT** errfacet1, facetT** errfacet2);
void      qh_check_points();
void      qh_checkconvex(facetT* facetlist, int fault);
void      qh_checkfacet(facetT* facet, boolT newmerge, boolT* waserrorp);
void      qh_checkflipped_all(facetT* facetlist);
void      qh_checkpolygon(facetT* facetlist);
void      qh_checkvertex(vertexT* vertex);
void      qh_clearcenters(qh_CENTER type);
void      qh_createsimplex(setT* vertices);
void      qh_delridge(ridgeT* ridge);
void      qh_delvertex(vertexT* vertex);
setT*     qh_facet3vertex(facetT* facet);
int       qh_findgood(facetT* facetlist, int goodhorizon);
void      qh_findgood_all(facetT* facetlist);
void      qh_furthestnext();
void      qh_furthestout(facetT* facet);
void      qh_infiniteloop(facetT* facet);
void      qh_initbuild();
void      qh_initialhull(setT* vertices);
setT*     qh_initialvertices(int dim, setT* maxpoints, pointT* points, int numpoints);
vertexT*  qh_isvertex(pointT* point, setT* vertices);
vertexT*  qh_makenewfacets(pointT* point);
void      qh_matchduplicates(facetT* atfacet, int atskip, int hashsize, int* hashcount);
void      qh_nearcoplanar();
vertexT*  qh_nearvertex(facetT* facet, pointT* point, realT* bestdistp);
int       qh_newhashtable(int newsize);
vertexT*  qh_newvertex(pointT* point);
ridgeT*   qh_nextridge3d(ridgeT* atridge, facetT* facet, vertexT** vertexp);
void      qh_matchduplicates(facetT* atfacet, int atskip, int hashsize, int* hashcount);
ridgeT*   qh_nextridge3d(ridgeT* atridge, facetT* facet, vertexT** vertexp);
void      qh_outcoplanar();
pointT*   qh_point(int id);
void      qh_point_add(setT* set, pointT* point, void* elem);
setT*     qh_pointfacet();
setT*     qh_pointvertex();
void      qh_prependfacet(facetT* facet, facetT** facetlist);
void      qh_printhashtable(FILE* fp);
void      qh_printlists();
void      qh_resetlists(boolT stats);
void      qh_vertexintersect(setT** vertexsetA,setT* vertexsetB);
setT*     qh_vertexintersect_new(setT* vertexsetA,setT* vertexsetB);
void      qh_vertexneighbors();
// merge.c
void      qh_premerge(vertexT* apex, realT maxcentrum, realT maxangle);
void      qh_postmerge(const char* reason, realT maxcentrum, realT maxangle, boolT vneighbors);
void      qh_all_merges(boolT othermerge, boolT vneighbors);
void      qh_appendmergeset(facetT* facet, facetT* neighbor, mergeType mergetype, realT* angle);
setT*     qh_basevertices(facetT* samecycle);
boolT     qh_checkzero(boolT testall);
void      qh_copynonconvex(ridgeT* atridge);
void      qh_degen_redundant_facet(facetT* facet);
void      qh_degen_redundant_neighbors(facetT* facet, facetT* delfacet);
vertexT*  qh_find_newvertex(vertexT* oldvertex, setT* vertices, setT* ridges);
void      qh_findbest_test(boolT testcentrum, facetT* facet, facetT* neighbor, facetT** bestfacet, realT* distp, realT* mindistp, realT* maxdistp);
facetT*   qh_findbestneighbor(facetT* facet, realT* distp, realT* mindistp, realT* maxdistp);
void      qh_flippedmerges(facetT* facetlist, boolT* wasmerge);
void      qh_forcedmerges(boolT* wasmerge);
void      qh_getmergeset(facetT* facetlist);
void      qh_getmergeset_initial(facetT* facetlist);
void      qh_hashridge(setT* hashtable, int hashsize, ridgeT* ridge, vertexT* oldvertex);
ridgeT*   qh_hashridge_find(setT* hashtable, int hashsize, ridgeT* ridge, vertexT* vertex, vertexT* oldvertex, int* hashslot);
void      qh_makeridges(facetT* facet);
void      qh_mark_dupridges(facetT* facetlist);
void      qh_maydropneighbor(facetT* facet);
int       qh_merge_degenredundant();
void      qh_merge_nonconvex(facetT* facet1, facetT* facet2, mergeType mergetype);
void      qh_mergecycle(facetT* samecycle, facetT* newfacet);
void      qh_mergecycle_all(facetT* facetlist, boolT* wasmerge);
void      qh_mergecycle_facets(facetT* samecycle, facetT* newfacet);
void      qh_mergecycle_neighbors(facetT* samecycle, facetT* newfacet);
void      qh_mergecycle_ridges(facetT* samecycle, facetT* newfacet);
void      qh_mergecycle_vneighbors(facetT* samecycle, facetT* newfacet);
void      qh_mergefacet(facetT* facet1, facetT* facet2, realT* mindist, realT* maxdist, boolT mergeapex);
void      qh_mergefacet2d(facetT* facet1, facetT* facet2);
void      qh_mergeneighbors(facetT* facet1, facetT* facet2);
void      qh_mergeridges(facetT* facet1, facetT* facet2);
void      qh_mergesimplex(facetT* facet1, facetT* facet2, boolT mergeapex);
void      qh_mergevertex_del(vertexT* vertex, facetT* facet1, facetT* facet2);
void      qh_mergevertex_neighbors(facetT* facet1, facetT* facet2);
void      qh_mergevertices(setT* vertices1, setT** vertices2);
setT*     qh_neighbor_intersections(vertexT* vertex);
void      qh_newvertices(setT* vertices);
boolT     qh_reducevertices();
vertexT*  qh_redundant_vertex(vertexT* vertex);
boolT     qh_remove_extravertices(facetT* facet);
vertexT*  qh_rename_sharedvertex(vertexT* vertex, facetT* facet);
void      qh_renameridgevertex(ridgeT* ridge, vertexT* oldvertex, vertexT* newvertex);
void      qh_renamevertex(vertexT* oldvertex, vertexT* newvertex, setT* ridges, facetT* oldfacet, facetT* neighborA);
boolT     qh_test_appendmerge(facetT* facet, facetT* neighbor);
boolT     qh_test_vneighbors();
void      qh_tracemerge(facetT* facet1, facetT* facet2);
void      qh_tracemerging();
void      qh_updatetested(facetT* facet1, facetT* facet2);
setT*     qh_vertexridges(vertexT* vertex);
void      qh_vertexridges_facet(vertexT* vertex, facetT* facet, setT** ridges);
void      qh_premerge(vertexT* apex, realT maxcentrum, realT maxangle);
void      qh_postmerge(const char* reason, realT maxcentrum, realT maxangle, boolT vneighbors);
boolT     qh_checkzero(boolT testall);
// qhull.c
void      qh_qhull();
boolT     qh_addpoint(pointT* furthest, facetT* facet, boolT checkdist);
void      qh_build_withrestart();
void      qh_buildhull();
void      qh_buildtracing(pointT* furthest, facetT* facet);
void      qh_errexit2(int exitcode, facetT* facet, facetT* otherfacet);
void      qh_findhorizon(pointT* point, facetT* facet, int* goodvisible, int* goodhorizon);
pointT*   qh_nextfurthest(facetT** visible);
void      qh_partitionall(setT* vertices, pointT* points, int numpoints);
void      qh_partitioncoplanar(pointT* point, facetT* facet, realT* dist);
void      qh_partitionpoint(pointT* point, facetT* facet);
void      qh_partitionvisible(boolT allpoints, int* numoutside);
void      qh_precision(const char* reason);
void      qh_printsummary(FILE* fp);
// global.c
void      qh_appendprint(qh_PRINT format);
void      qh_freebuffers();
void      qh_freebuild(boolT allmem);
void      qh_freeqhull(boolT allmem);
void      qh_init_B(coordT* points, int numpoints, int dim, boolT ismalloc);
void      qh_initflags(const char* command);
void      qh_initqhull_buffers();
void      qh_initqhull_globals(coordT* points, int numpoints, int dim, boolT ismalloc);
void      qh_initqhull_mem();
void      qh_initqhull_start(FILE* infile, FILE* outfile, FILE* errfile);
void      qh_initthresholds(const char* command);
void      qh_option(const char* option, int* i, realT* r);
double    qh_strtod(const char* s, char** endp);
int       qh_strtol(const char* s, char** endp);
// io.c
void      qh_produce_output();
void      qh_countfacets(facetT* facetlist, setT* facets, boolT printall, int* numfacetsp, int* numsimplicialp, int* totneighborsp, int* numridgesp, int* numcoplanarsp);
setT*     qh_detvridge(vertexT* vertex);
setT*     qh_detvridge3(vertexT* atvertex, vertexT* vertex);
pointT*   qh_detvnorm(vertexT* vertex, vertexT* vertexA, setT* centers, realT* offsetp);
int       qh_eachvoronoi(FILE* fp, printvridgeT printvridge, vertexT* atvertex, boolT visitall, qh_RIDGE innerouter, boolT inorder);
void      qh_facet2point(facetT* facet, pointT** point0, pointT** point1, realT* mindist);
setT*     qh_facetvertices(facetT* facetlist, setT* facets, boolT allfacets);
void      qh_geomplanes(facetT* facet, realT* outerplane, realT* innerplane);
void      qh_markkeep(facetT* facetlist);
setT*     qh_markvoronoi(facetT* facetlist, setT* facets, boolT printall, boolT* islowerp, int* numcentersp);
void      qh_order_vertexneighbors(vertexT* vertex);
void      qh_printafacet(FILE* fp, int format, facetT* facet, boolT printall);
void      qh_printbegin(FILE* fp, int format, facetT* facetlist, setT* facets, boolT printall);
void      qh_printcenter(FILE* fp, int format, const char* string, facetT* facet);
void      qh_printcentrum(FILE* fp, facetT* facet, realT radius);
void      qh_printend(FILE* fp, int format, facetT* facetlist, setT* facets, boolT printall);
void      qh_printend4geom(FILE* fp, facetT* facet, int* nump, boolT printall);
void      qh_printextremes(FILE* fp, facetT* facetlist, setT* facets, int printall);
void      qh_printextremes_2d(FILE* fp, facetT* facetlist, setT* facets, int printall);
void      qh_printextremes_d(FILE* fp, facetT* facetlist, setT* facets, int printall);
void      qh_printfacet(FILE* fp, facetT* facet);
void      qh_printfacet2geom(FILE* fp, facetT* facet, realT color[3]);
void      qh_printfacet2geom_points(FILE* fp, pointT* point1, pointT* point2, facetT* facet, realT offset, realT color[3]);
void      qh_printfacet2math(FILE* fp, facetT* facet, int notfirst);
void      qh_printfacet3geom_nonsimplicial(FILE* fp, facetT* facet, realT color[3]);
void      qh_printfacet3geom_points(FILE* fp, setT* points, facetT* facet, realT offset, realT color[3]);
void      qh_printfacet3geom_simplicial(FILE* fp, facetT* facet, realT color[3]);
void      qh_printfacet3math(FILE* fp, facetT* facet, int notfirst);
void      qh_printfacet3vertex(FILE* fp, facetT* facet, int format);
void      qh_printfacet4geom_nonsimplicial(FILE* fp, facetT* facet, realT color[3]);
void      qh_printfacet4geom_simplicial(FILE* fp, facetT* facet, realT color[3]);
void      qh_printfacetNvertex_nonsimplicial(FILE* fp, facetT* facet, int id, int format);
void      qh_printfacetNvertex_simplicial(FILE* fp, facetT* facet, int format);
void      qh_printfacetheader(FILE* fp, facetT* facet);
void      qh_printfacetridges(FILE* fp, facetT* facet);
void      qh_printfacets(FILE* fp, int format, facetT* facetlist, setT* facets, boolT printall);
void      qh_printhelp_degenerate(FILE* fp);
void      qh_printhelp_singular(FILE* fp);
void      qh_printhyperplaneintersection(FILE* fp, facetT* facet1, facetT* facet2, setT* vertices, realT color[3]);
void      qh_printline3geom(FILE* fp, pointT* pointA, pointT* pointB, realT color[3]);
void      qh_printneighborhood(FILE* fp, int format, facetT* facetA, facetT* facetB, boolT printall);
void      qh_printpoint(FILE* fp, const char* string, pointT* point);
void      qh_printpointid(FILE* fp, const char* string, int dim, pointT* point, int id);
void      qh_printpoint3(FILE* fp, pointT* point);
void      qh_printpoints_out(FILE* fp, facetT* facetlist, setT* facets, int printall);
void      qh_printpointvect(FILE* fp, pointT* point, coordT* normal, pointT* center, realT radius, realT color[3]);
void      qh_printpointvect2(FILE* fp, pointT* point, coordT* normal, pointT* center, realT radius);
void      qh_printridge(FILE* fp, ridgeT* ridge);
void      qh_printspheres(FILE* fp, setT* vertices, realT radius);
void      qh_printvdiagram(FILE* fp, int format, facetT* facetlist, setT* facets, boolT printall);
int       qh_printvdiagram2(FILE* fp, printvridgeT printvridge, setT* vertices, qh_RIDGE innerouter, boolT inorder);
void      qh_printvertex(FILE* fp, vertexT* vertex);
void      qh_printvertexlist(FILE* fp, const char* string, facetT* facetlist, setT* facets, boolT printall);
void      qh_printvertices(FILE* fp, const char* string, setT* vertices);
void      qh_printvneighbors(FILE* fp, facetT* facetlist, setT* facets, boolT printall);
void      qh_printvnorm(FILE* fp, vertexT* vertex, vertexT* vertexA, setT* centers, boolT unbounded);
void      qh_printvoronoi(FILE* fp, int format, facetT* facetlist, setT* facets, boolT printall);
void      qh_printvridge(FILE* fp, vertexT* vertex, vertexT* vertexA, setT* centers, boolT unbounded);
void      qh_projectdim3(pointT* source, pointT* destination);
void      qh_setfeasible(int dim);
boolT     qh_skipfacet(facetT* facet);
// user.c
int       qh_new_qhull(int dim, int numpoints, coordT* points, boolT ismalloc, const char* qhull_cmd, FILE* outfile, FILE* errfile);
void      qh_errexit(int exitcode, facetT* facet, ridgeT* ridge);
void      qh_errprint(const char* string, facetT* atfacet, facetT* otherfacet, ridgeT* atridge, vertexT* atvertex);
void      qh_printfacetlist(facetT* facetlist, setT* facets, boolT printall);
