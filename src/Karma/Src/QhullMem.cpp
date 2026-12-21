// qhull's memory manager (mem.c), on MeMemory instead of malloc

#include <cstdlib>
#include <cstring>

#include "PCSort.h"
#include "Qhull.h"

qhmemT qhmem;

// 0x001d8410
static int qh_intcompare(const void* i, const void* j)
{
    return *static_cast<const int*>(i) - *static_cast<const int*>(j);
}

// 0x001d8420
void* qh_memalloc(int insize)
{
    void* object;
    if (static_cast<unsigned>(insize) <= static_cast<unsigned>(qhmem.LASTsize))
    {
        void** freelistp = qhmem.freelists + qhmem.indextable[insize];
        if ((object = *freelistp))
        {
            qhmem.cntquick++;
            *freelistp = *static_cast<void**>(*freelistp);
            return object;
        }
        const int outsize = qhmem.sizetable[qhmem.indextable[insize]];
        qhmem.cntshort++;
        if (outsize > qhmem.freesize)
        {
            const int bufsize = qhmem.curbuffer ? qhmem.BUFsize : qhmem.BUFinit;
            qhmem.totshort += bufsize;
            void* newbuffer = MeMemory.Create(bufsize);
            if (!newbuffer)
            {
                fprintf(qhmem.ferr, "qhull error (qh_memalloc): insufficient memory\n");
                qh_errexit(qhmem_ERRmem, nullptr, nullptr);
            }
            // buffers are chained through their first word
            *static_cast<void**>(newbuffer) = qhmem.curbuffer;
            qhmem.curbuffer = newbuffer;
            const int size = (static_cast<int>(sizeof(void**)) + qhmem.ALIGNmask) & ~qhmem.ALIGNmask;
            qhmem.freemem = static_cast<char*>(newbuffer) + size;
            qhmem.freesize = bufsize - size;
        }
        object = qhmem.freemem;
        qhmem.freemem = static_cast<char*>(qhmem.freemem) + outsize;
        qhmem.freesize -= outsize;
        return object;
    }
    if (!qhmem.indextable)
    {
        fprintf(qhmem.ferr, "qhull internal error (qh_memalloc): qhmem has not been initialized.\n");
        qh_errexit(qhmem_ERRqhull, nullptr, nullptr);
    }
    const int outsize = insize;
    qhmem.cntlong++;
    qhmem.curlong++;
    qhmem.totlong += outsize;
    if (qhmem.maxlong < qhmem.totlong)
        qhmem.maxlong = qhmem.totlong;
    if (!(object = MeMemory.Create(outsize)))
    {
        fprintf(qhmem.ferr, "qhull error (qh_memalloc): insufficient memory\n");
        qh_errexit(qhmem_ERRmem, nullptr, nullptr);
    }
    if (qhmem.IStracing >= 5)
        fprintf(qhmem.ferr, "qh_memalloc long: %d bytes at %p\n", outsize, object);
    return object;
}

// 0x001d85c0
void qh_memfree(void* object, int size)
{
    if (!object)
        return;
    if (size <= qhmem.LASTsize)
    {
        qhmem.freeshort++;
        void** freelistp = qhmem.freelists + qhmem.indextable[size];
        *static_cast<void**>(object) = *freelistp;
        *freelistp = object;
    }
    else
    {
        qhmem.freelong++;
        qhmem.totlong -= size;
        MeMemory.Destroy(object);
        if (qhmem.IStracing >= 5)
            fprintf(qhmem.ferr, "qh_memfree long: %d bytes at %p\n", size, object);
    }
}

// 0x001d8640. frees the buffers and tables and clears qhmem; returns the count and size of the long allocations still out.
void qh_memfreeshort(int* curlong, int* totlong)
{
    void *buffer, *nextbuffer;
    *curlong = qhmem.cntlong - qhmem.freelong;
    *totlong = qhmem.totlong;
    for (buffer = qhmem.curbuffer; buffer; buffer = nextbuffer)
    {
        nextbuffer = *static_cast<void**>(buffer);
        MeMemory.Destroy(buffer);
    }
    qhmem.curbuffer = nullptr;
    if (qhmem.LASTsize)
    {
        MeMemory.Destroy(qhmem.indextable);
        MeMemory.Destroy(qhmem.freelists);
        MeMemory.Destroy(qhmem.sizetable);
    }
    memset(&qhmem, 0, sizeof(qhmem));
}

// 0x001d86d0
void qh_meminit(FILE* ferr)
{
    memset(&qhmem, 0, sizeof(qhmem));
    qhmem.ferr = ferr;
}

// 0x001d86f0
void qh_meminitbuffers(int tracelevel, int alignment, int numsizes, int bufsize, int bufinit)
{
    qhmem.IStracing = tracelevel;
    qhmem.NUMsizes = numsizes;
    qhmem.BUFsize = bufsize;
    qhmem.BUFinit = bufinit;
    qhmem.ALIGNmask = alignment - 1;
    if (qhmem.ALIGNmask & ~qhmem.ALIGNmask)
    {
        fprintf(qhmem.ferr, "qhull internal error (qh_meminit): memory alignment %d is not a power of 2\n", alignment);
        qh_errexit(qhmem_ERRqhull, nullptr, nullptr);
    }
    qhmem.sizetable = static_cast<int*>(MeMemory.CreateZeroed(numsizes * sizeof(int)));
    qhmem.freelists = static_cast<void**>(MeMemory.CreateZeroed(numsizes * sizeof(void*)));
    if (!qhmem.sizetable || !qhmem.freelists)
    {
        fprintf(qhmem.ferr, "qhull error (qh_meminit): insufficient memory\n");
        qh_errexit(qhmem_ERRmem, nullptr, nullptr);
    }
    if (qhmem.IStracing >= 1)
        fprintf(qhmem.ferr, "qh_meminitbuffers: memory initialized with alignment %d\n", alignment);
}

// 0x001d87c0. sorts the sizes and builds the table from a byte size to its free list.
void qh_memsetup()
{
    PCQsort(qhmem.sizetable, qhmem.TABLEsize, sizeof(int), qh_intcompare);
    qhmem.LASTsize = qhmem.sizetable[qhmem.TABLEsize - 1];
    if (qhmem.LASTsize >= qhmem.BUFsize || qhmem.LASTsize >= qhmem.BUFinit)
    {
        fprintf(qhmem.ferr, "qhull error (qh_memsetup): largest mem size %d is >= buffer size %d or initial buffer size %d\n", qhmem.LASTsize,
                qhmem.BUFsize, qhmem.BUFinit);
        qh_errexit(qhmem_ERRmem, nullptr, nullptr);
    }
    if (!(qhmem.indextable = static_cast<int*>(MeMemory.Create((qhmem.LASTsize + 1) * sizeof(int)))))
    {
        fprintf(qhmem.ferr, "qhull error (qh_memsetup): insufficient memory\n");
        qh_errexit(qhmem_ERRmem, nullptr, nullptr);
    }
    for (int k = qhmem.LASTsize + 1; k--;)
        qhmem.indextable[k] = k;
    int i = 0;
    for (int k = 0; k <= qhmem.LASTsize; k++)
    {
        if (qhmem.indextable[k] <= qhmem.sizetable[i])
            qhmem.indextable[k] = i;
        else
            qhmem.indextable[k] = ++i;
    }
}

// 0x001d88c0. adds a free list size, rounded up to the alignment.
void qh_memsize(int size)
{
    if (qhmem.LASTsize)
    {
        fprintf(qhmem.ferr, "qhull error (qh_memsize): called after qhmem_setup\n");
        qh_errexit(qhmem_ERRqhull, nullptr, nullptr);
    }
    size = (size + qhmem.ALIGNmask) & ~qhmem.ALIGNmask;
    for (int k = qhmem.TABLEsize; k--;)
    {
        if (qhmem.sizetable[k] == size)
            return;
    }
    if (qhmem.TABLEsize < qhmem.NUMsizes)
        qhmem.sizetable[qhmem.TABLEsize++] = size;
    else
        fprintf(qhmem.ferr, "qhull warning (memsize): free list table has room for only %d sizes\n", qhmem.NUMsizes);
}

// 0x001d8950
void qh_memstatistics(FILE* fp)
{
    int totfree = 0;
    for (int i = 0; i < qhmem.TABLEsize; i++)
    {
        int count = 0;
        for (void* object = qhmem.freelists[i]; object; object = *static_cast<void**>(object))
            count++;
        totfree += qhmem.sizetable[i] * count;
    }
    fprintf(fp,
            "\nmemory statistics:\n%7d quick allocations\n%7d short allocations\n%7d long allocations\n%7d short frees\n%7d long frees\n"
            "%7d bytes of short memory in use\n%7d bytes of short memory in freelists\n"
            "%7d bytes of long memory allocated (except for input)\n%7d bytes of long memory in use (in %d pieces)\n"
            "%7d bytes per memory buffer (initially %d bytes)\n",
            qhmem.cntquick, qhmem.cntshort, qhmem.cntlong, qhmem.freeshort, qhmem.freelong, qhmem.totshort - qhmem.freesize - totfree, totfree,
            qhmem.maxlong, qhmem.totlong, qhmem.cntlong - qhmem.freelong, qhmem.BUFsize, qhmem.BUFinit);
    if (qhmem.cntlarger)
    {
        fprintf(fp, "%7d calls to qh_setlarger\n%7.2g     average copy size\n", qhmem.cntlarger,
                static_cast<double>(static_cast<float>(qhmem.totlarger) / qhmem.cntlarger));
        fprintf(fp, "  freelists (bytes->count):");
    }
    for (int i = 0; i < qhmem.TABLEsize; i++)
    {
        int count = 0;
        for (void* object = qhmem.freelists[i]; object; object = *static_cast<void**>(object))
            count++;
        fprintf(fp, " %d->%d", qhmem.sizetable[i], count);
    }
    fprintf(fp, "\n\n");
}
