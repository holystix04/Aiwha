// zlib 1.1.3 as linked into the xbox binary (0x1e72a..0x22c1a), used by FFileManager::Copy.

#include <cstdlib>
#include <cstring>

#include "Core.h"
#include "UnZlib.h"

namespace
{
typedef DWORD uInt;
typedef DWORD uLong;
typedef BYTE Byte;
typedef _WORD ush;
typedef BYTE uch;
typedef DWORD ulg;
typedef _WORD Pos;
typedef DWORD IPos;

enum
{
    Z_NO_FLUSH = 0,
    Z_PARTIAL_FLUSH = 1,
    Z_SYNC_FLUSH = 2,
    Z_FULL_FLUSH = 3,
    Z_FINISH = 4,

    Z_OK = 0,
    Z_STREAM_END = 1,
    Z_NEED_DICT = 2,
    Z_ERRNO = -1,
    Z_STREAM_ERROR = -2,
    Z_DATA_ERROR = -3,
    Z_MEM_ERROR = -4,
    Z_BUF_ERROR = -5,
    Z_VERSION_ERROR = -6,

    Z_HUFFMAN_ONLY = 2,
    Z_DEFAULT_STRATEGY = 0,
    Z_BINARY = 0,
    Z_ASCII = 1,
    Z_UNKNOWN = 2,
    Z_DEFLATED = 8,
    MAX_WBITS = 15,
    DEF_MEM_LEVEL = 8,
    MAX_MEM_LEVEL = 9,
    PRESET_DICT = 0x20,
};

static const char ZLIB_VERSION_STRING[] = "1.1.3"; // 0x3b3e4c

struct internal_state;

struct z_stream
{
    const Byte* next_in;
    uInt avail_in;
    uLong total_in;
    Byte* next_out;
    uInt avail_out;
    uLong total_out;
    const char* msg;
    internal_state* state;
    uLong adler;
    int data_type;
};

// 0x00020669. pc (core 0x10178330): cleared memory
static void* ZALLOC(uInt Items, uInt Size) { return calloc(Items, Size); }
// 0x00020678
static void ZFREE(void* Ptr) { free(Ptr); }

// 0x00020553
static uLong adler32(uLong adler, const Byte* buf, uInt len)
{
    const uLong BASE = 65521;
    const int NMAX = 5552;
    uLong s1 = adler & 0xffff;
    uLong s2 = (adler >> 16) & 0xffff;
    if (buf == nullptr)
        return 1;
    while (len > 0)
    {
        int k = len < (uInt)NMAX ? (int)len : NMAX;
        len -= k;
        while (k-- > 0)
        {
            s1 += *buf++;
            s2 += s1;
        }
        s1 %= BASE;
        s2 %= BASE;
    }
    return (s2 << 16) | s1;
}

// ---- deflate ----

const int MIN_MATCH = 3;
const int MAX_MATCH = 258;
const int LENGTH_CODES = 29;
const int LITERALS = 256;
const int L_CODES = LITERALS + 1 + LENGTH_CODES;
const int D_CODES = 30;
const int BL_CODES = 19;
const int HEAP_SIZE = 2 * L_CODES + 1;
const int MAX_BITS = 15;
const int MAX_BL_BITS = 7;
const int END_BLOCK = 256;
const int REP_3_6 = 16;
const int REPZ_3_10 = 17;
const int REPZ_11_138 = 18;
const int Buf_Size = 16;
const int MIN_LOOKAHEAD = MAX_MATCH + MIN_MATCH + 1;
const int TOO_FAR = 4096;
const int NIL = 0;
const int DIST_CODE_LEN = 512;
const int STATIC_TREES = 1;
const int DYN_TREES = 2;
const int STORED_BLOCK = 0;

enum
{
    INIT_STATE = 42,
    BUSY_STATE = 113,
    FINISH_STATE = 666,
};

struct ct_data
{
    union { ush freq; ush code; } fc;
    union { ush dad; ush len; } dl;
};
#define Freq fc.freq
#define Code fc.code
#define Dad dl.dad
#define Len dl.len

struct static_tree_desc
{
    const ct_data* static_tree;
    const int* extra_bits;
    int extra_base;
    int elems;
    int max_length;
};

struct tree_desc
{
    ct_data* dyn_tree;
    int max_code;
    const static_tree_desc* stat_desc;
};

struct deflate_state
{
    z_stream* strm;
    int status;
    Byte* pending_buf;
    ulg pending_buf_size;
    Byte* pending_out;
    int pending;
    int noheader;
    Byte data_type;
    Byte method;
    int last_flush;

    uInt w_size;
    uInt w_bits;
    uInt w_mask;
    Byte* window;
    ulg window_size;
    Pos* prev;
    Pos* head;
    uInt ins_h;
    uInt hash_size;
    uInt hash_bits;
    uInt hash_mask;
    uInt hash_shift;
    long block_start;
    uInt match_length;
    IPos prev_match;
    int match_available;
    uInt strstart;
    uInt match_start;
    uInt lookahead;
    uInt prev_length;
    uInt max_chain_length;
    uInt max_lazy_match;
    int level;
    int strategy;
    uInt good_match;
    int nice_match;

    ct_data dyn_ltree[HEAP_SIZE];
    ct_data dyn_dtree[2 * D_CODES + 1];
    ct_data bl_tree[2 * BL_CODES + 1];
    tree_desc l_desc;
    tree_desc d_desc;
    tree_desc bl_desc;
    ush bl_count[MAX_BITS + 1];
    int heap[2 * L_CODES + 1];
    int heap_len;
    int heap_max;
    uch depth[2 * L_CODES + 1];
    uch* l_buf;
    uInt lit_bufsize;
    uInt last_lit;
    ush* d_buf;
    ulg opt_len;
    ulg static_len;
    uInt matches;
    int last_eob_len;
    ush bi_buf;
    int bi_valid;
};
#define max_insert_length max_lazy_match

enum block_state
{
    need_more,
    block_done,
    finish_started,
    finish_done,
};

typedef block_state (*compress_func)(deflate_state* s, int flush);

struct config
{
    ush good_length;
    ush max_lazy;
    ush nice_length;
    ush max_chain;
    compress_func func;
};

static block_state deflate_stored(deflate_state* s, int flush);
static block_state deflate_fast(deflate_state* s, int flush);
static block_state deflate_slow(deflate_state* s, int flush);

// 0x3b3f00
static const config configuration_table[10] = {
    {0, 0, 0, 0, deflate_stored},
    {4, 4, 8, 4, deflate_fast},
    {4, 5, 16, 8, deflate_fast},
    {4, 6, 32, 32, deflate_fast},
    {4, 4, 16, 16, deflate_slow},
    {8, 16, 32, 32, deflate_slow},
    {8, 16, 128, 128, deflate_slow},
    {8, 32, 128, 256, deflate_slow},
    {32, 128, 258, 1024, deflate_slow},
    {32, 258, 258, 4096, deflate_slow},
};

static const int extra_lbits[LENGTH_CODES] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const int extra_dbits[D_CODES] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
static const int extra_blbits[BL_CODES] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 3, 7};
static const uch bl_order[BL_CODES] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

// the xbox holds these as constant data; the port fills them once, in tr_static_init
static ct_data static_ltree[L_CODES + 2];
static ct_data static_dtree[D_CODES];
static uch _dist_code[DIST_CODE_LEN];
static uch _length_code[MAX_MATCH - MIN_MATCH + 1];
static int base_length[LENGTH_CODES];
static int base_dist[D_CODES];

static const static_tree_desc static_l_desc = {static_ltree, extra_lbits, LITERALS + 1, L_CODES, MAX_BITS}; // 0x42e4a4
static const static_tree_desc static_d_desc = {static_dtree, extra_dbits, 0, D_CODES, MAX_BITS};            // 0x42e4b8
static const static_tree_desc static_bl_desc = {nullptr, extra_blbits, 0, BL_CODES, MAX_BL_BITS};           // 0x42e4cc

#define d_code(dist) ((dist) < 256 ? _dist_code[dist] : _dist_code[256 + ((dist) >> 7)])
#define put_byte(s, c) { s->pending_buf[s->pending++] = (Byte)(c); }
#define put_short(s, w) { put_byte(s, (uch)((w) & 0xff)); put_byte(s, (uch)((ush)(w) >> 8)); }
#define MAX_DIST(s) ((s)->w_size - MIN_LOOKAHEAD)
#define UPDATE_HASH(s, h, c) (h = (((h) << s->hash_shift) ^ (c)) & s->hash_mask)
#define INSERT_STRING(s, str, match_head)                                 \
    (UPDATE_HASH(s, s->ins_h, s->window[(str) + (MIN_MATCH - 1)]),        \
     s->prev[(str) & s->w_mask] = (Pos)(match_head = s->head[s->ins_h]),  \
     s->head[s->ins_h] = (Pos)(str))
#define CLEAR_HASH(s)                                 \
    s->head[s->hash_size - 1] = NIL;                  \
    memset(s->head, 0, (s->hash_size - 1) * sizeof(*s->head));

#define send_bits(s, value, length)                       \
    {                                                     \
        int blen = (length);                              \
        if (s->bi_valid > Buf_Size - blen)                \
        {                                                 \
            int val = (value);                            \
            s->bi_buf |= (ush)(val << s->bi_valid);       \
            put_short(s, s->bi_buf);                      \
            s->bi_buf = (ush)((ush)val >> (Buf_Size - s->bi_valid)); \
            s->bi_valid += blen - Buf_Size;               \
        }                                                 \
        else                                              \
        {                                                 \
            s->bi_buf |= (ush)((value) << s->bi_valid);   \
            s->bi_valid += blen;                          \
        }                                                 \
    }
#define send_code(s, c, tree) send_bits(s, tree[c].Code, tree[c].Len)

static unsigned bi_reverse(unsigned code, int len)
{
    unsigned res = 0;
    do
    {
        res |= code & 1;
        code >>= 1, res <<= 1;
    } while (--len > 0);
    return res >> 1;
}

// 0x000214e7
static void bi_flush(deflate_state* s)
{
    if (s->bi_valid == 16)
    {
        put_short(s, s->bi_buf);
        s->bi_buf = 0;
        s->bi_valid = 0;
    }
    else if (s->bi_valid >= 8)
    {
        put_byte(s, (Byte)s->bi_buf);
        s->bi_buf >>= 8;
        s->bi_valid -= 8;
    }
}

// 0x00021554
static void bi_windup(deflate_state* s)
{
    if (s->bi_valid > 8)
        put_short(s, s->bi_buf)
    else if (s->bi_valid > 0)
        put_byte(s, (Byte)s->bi_buf)
    s->bi_buf = 0;
    s->bi_valid = 0;
}

static void gen_codes(ct_data* tree, int max_code, ush* bl_count);

// port only: the xbox has these tables as data
static void tr_static_init()
{
    static bool static_init_done = false;
    int n, bits, length, code, dist;
    ush bl_count[MAX_BITS + 1];
    if (static_init_done)
        return;
    length = 0;
    for (code = 0; code < LENGTH_CODES - 1; code++)
    {
        base_length[code] = length;
        for (n = 0; n < (1 << extra_lbits[code]); n++)
            _length_code[length++] = (uch)code;
    }
    _length_code[length - 1] = (uch)code;
    dist = 0;
    for (code = 0; code < 16; code++)
    {
        base_dist[code] = dist;
        for (n = 0; n < (1 << extra_dbits[code]); n++)
            _dist_code[dist++] = (uch)code;
    }
    dist >>= 7;
    for (; code < D_CODES; code++)
    {
        base_dist[code] = dist << 7;
        for (n = 0; n < (1 << (extra_dbits[code] - 7)); n++)
            _dist_code[256 + dist++] = (uch)code;
    }
    for (bits = 0; bits <= MAX_BITS; bits++)
        bl_count[bits] = 0;
    n = 0;
    while (n <= 143) static_ltree[n++].Len = 8, bl_count[8]++;
    while (n <= 255) static_ltree[n++].Len = 9, bl_count[9]++;
    while (n <= 279) static_ltree[n++].Len = 7, bl_count[7]++;
    while (n <= 287) static_ltree[n++].Len = 8, bl_count[8]++;
    gen_codes(static_ltree, L_CODES + 1, bl_count);
    for (n = 0; n < D_CODES; n++)
    {
        static_dtree[n].Len = 5;
        static_dtree[n].Code = (ush)bi_reverse((unsigned)n, 5);
    }
    static_init_done = true;
}

// 0x00020680
static void init_block(deflate_state* s)
{
    int n;
    for (n = 0; n < L_CODES; n++) s->dyn_ltree[n].Freq = 0;
    for (n = 0; n < D_CODES; n++) s->dyn_dtree[n].Freq = 0;
    for (n = 0; n < BL_CODES; n++) s->bl_tree[n].Freq = 0;
    s->dyn_ltree[END_BLOCK].Freq = 1;
    s->opt_len = s->static_len = 0;
    s->last_lit = s->matches = 0;
}

// 0x00021625
static void _tr_init(deflate_state* s)
{
    tr_static_init();
    s->l_desc.dyn_tree = s->dyn_ltree;
    s->l_desc.stat_desc = &static_l_desc;
    s->d_desc.dyn_tree = s->dyn_dtree;
    s->d_desc.stat_desc = &static_d_desc;
    s->bl_desc.dyn_tree = s->bl_tree;
    s->bl_desc.stat_desc = &static_bl_desc;
    s->bi_buf = 0;
    s->bi_valid = 0;
    s->last_eob_len = 8;
    init_block(s);
}

#define smaller(tree, n, m, depth) \
    (tree[n].Freq < tree[m].Freq || (tree[n].Freq == tree[m].Freq && depth[n] <= depth[m]))

// 0x000206de
static void pqdownheap(deflate_state* s, ct_data* tree, int k)
{
    int v = s->heap[k];
    int j = k << 1;
    while (j <= s->heap_len)
    {
        if (j < s->heap_len && smaller(tree, s->heap[j + 1], s->heap[j], s->depth))
            j++;
        if (smaller(tree, v, s->heap[j], s->depth))
            break;
        s->heap[k] = s->heap[j];
        k = j;
        j <<= 1;
    }
    s->heap[k] = v;
}

// 0x00020790
static void gen_bitlen(deflate_state* s, tree_desc* desc)
{
    ct_data* tree = desc->dyn_tree;
    int max_code = desc->max_code;
    const ct_data* stree = desc->stat_desc->static_tree;
    const int* extra = desc->stat_desc->extra_bits;
    int base = desc->stat_desc->extra_base;
    int max_length = desc->stat_desc->max_length;
    int h, n, m, bits, xbits;
    ush f;
    int overflow = 0;

    for (bits = 0; bits <= MAX_BITS; bits++)
        s->bl_count[bits] = 0;
    tree[s->heap[s->heap_max]].Len = 0;
    for (h = s->heap_max + 1; h < HEAP_SIZE; h++)
    {
        n = s->heap[h];
        bits = tree[tree[n].Dad].Len + 1;
        if (bits > max_length)
            bits = max_length, overflow++;
        tree[n].Len = (ush)bits;
        if (n > max_code)
            continue;
        s->bl_count[bits]++;
        xbits = 0;
        if (n >= base)
            xbits = extra[n - base];
        f = tree[n].Freq;
        s->opt_len += (ulg)f * (bits + xbits);
        if (stree)
            s->static_len += (ulg)f * (stree[n].Len + xbits);
    }
    if (overflow == 0)
        return;
    do
    {
        bits = max_length - 1;
        while (s->bl_count[bits] == 0)
            bits--;
        s->bl_count[bits]--;
        s->bl_count[bits + 1] += 2;
        s->bl_count[max_length]--;
        overflow -= 2;
    } while (overflow > 0);
    for (bits = max_length; bits != 0; bits--)
    {
        n = s->bl_count[bits];
        while (n != 0)
        {
            m = s->heap[--h];
            if (m > max_code)
                continue;
            if (tree[m].Len != (unsigned)bits)
            {
                s->opt_len += ((long)bits - (long)tree[m].Len) * (long)tree[m].Freq;
                tree[m].Len = (ush)bits;
            }
            n--;
        }
    }
}

// 0x00021687
static void gen_codes(ct_data* tree, int max_code, ush* bl_count)
{
    ush next_code[MAX_BITS + 1];
    ush code = 0;
    for (int bits = 1; bits <= MAX_BITS; bits++)
    {
        code = (ush)((code + bl_count[bits - 1]) << 1);
        next_code[bits] = code;
    }
    for (int n = 0; n <= max_code; n++)
    {
        int len = tree[n].Len;
        if (len == 0)
            continue;
        tree[n].Code = (ush)bi_reverse(next_code[len]++, len);
    }
}

// 0x000216f7
static void build_tree(deflate_state* s, tree_desc* desc)
{
    ct_data* tree = desc->dyn_tree;
    const ct_data* stree = desc->stat_desc->static_tree;
    int elems = desc->stat_desc->elems;
    int n, m;
    int max_code = -1;
    int node;

    s->heap_len = 0, s->heap_max = HEAP_SIZE;
    for (n = 0; n < elems; n++)
    {
        if (tree[n].Freq != 0)
        {
            s->heap[++(s->heap_len)] = max_code = n;
            s->depth[n] = 0;
        }
        else
        {
            tree[n].Len = 0;
        }
    }
    while (s->heap_len < 2)
    {
        node = s->heap[++(s->heap_len)] = (max_code < 2 ? ++max_code : 0);
        tree[node].Freq = 1;
        s->depth[node] = 0;
        s->opt_len--;
        if (stree)
            s->static_len -= stree[node].Len;
    }
    desc->max_code = max_code;
    for (n = s->heap_len / 2; n >= 1; n--)
        pqdownheap(s, tree, n);
    node = elems;
    do
    {
        n = s->heap[1];
        s->heap[1] = s->heap[s->heap_len--];
        pqdownheap(s, tree, 1);
        m = s->heap[1];
        s->heap[--(s->heap_max)] = n;
        s->heap[--(s->heap_max)] = m;
        tree[node].Freq = (ush)(tree[n].Freq + tree[m].Freq);
        s->depth[node] = (uch)((s->depth[n] >= s->depth[m] ? s->depth[n] : s->depth[m]) + 1);
        tree[n].Dad = tree[m].Dad = (ush)node;
        s->heap[1] = node++;
        pqdownheap(s, tree, 1);
    } while (s->heap_len >= 2);
    s->heap[--(s->heap_max)] = s->heap[1];
    gen_bitlen(s, desc);
    gen_codes(tree, max_code, s->bl_count);
}

// 0x00020948
static void scan_tree(deflate_state* s, ct_data* tree, int max_code)
{
    int prevlen = -1;
    int curlen;
    int nextlen = tree[0].Len;
    int count = 0;
    int max_count = 7;
    int min_count = 4;
    if (nextlen == 0)
        max_count = 138, min_count = 3;
    tree[max_code + 1].Len = 0xffff;
    for (int n = 0; n <= max_code; n++)
    {
        curlen = nextlen;
        nextlen = tree[n + 1].Len;
        if (++count < max_count && curlen == nextlen)
            continue;
        else if (count < min_count)
            s->bl_tree[curlen].Freq = (ush)(s->bl_tree[curlen].Freq + count);
        else if (curlen != 0)
        {
            if (curlen != prevlen)
                s->bl_tree[curlen].Freq++;
            s->bl_tree[REP_3_6].Freq++;
        }
        else if (count <= 10)
            s->bl_tree[REPZ_3_10].Freq++;
        else
            s->bl_tree[REPZ_11_138].Freq++;
        count = 0;
        prevlen = curlen;
        if (nextlen == 0)
            max_count = 138, min_count = 3;
        else if (curlen == nextlen)
            max_count = 6, min_count = 3;
        else
            max_count = 7, min_count = 4;
    }
}

// 0x00020a06
static void send_tree(deflate_state* s, ct_data* tree, int max_code)
{
    int prevlen = -1;
    int curlen;
    int nextlen = tree[0].Len;
    int count = 0;
    int max_count = 7;
    int min_count = 4;
    if (nextlen == 0)
        max_count = 138, min_count = 3;
    for (int n = 0; n <= max_code; n++)
    {
        curlen = nextlen;
        nextlen = tree[n + 1].Len;
        if (++count < max_count && curlen == nextlen)
            continue;
        else if (count < min_count)
        {
            do { send_code(s, curlen, s->bl_tree); } while (--count != 0);
        }
        else if (curlen != 0)
        {
            if (curlen != prevlen)
            {
                send_code(s, curlen, s->bl_tree);
                count--;
            }
            send_code(s, REP_3_6, s->bl_tree);
            send_bits(s, count - 3, 2);
        }
        else if (count <= 10)
        {
            send_code(s, REPZ_3_10, s->bl_tree);
            send_bits(s, count - 3, 3);
        }
        else
        {
            send_code(s, REPZ_11_138, s->bl_tree);
            send_bits(s, count - 11, 7);
        }
        count = 0;
        prevlen = curlen;
        if (nextlen == 0)
            max_count = 138, min_count = 3;
        else if (curlen == nextlen)
            max_count = 6, min_count = 3;
        else
            max_count = 7, min_count = 4;
    }
}

// 0x000218da
static int build_bl_tree(deflate_state* s)
{
    int max_blindex;
    scan_tree(s, s->dyn_ltree, s->l_desc.max_code);
    scan_tree(s, s->dyn_dtree, s->d_desc.max_code);
    build_tree(s, &s->bl_desc);
    for (max_blindex = BL_CODES - 1; max_blindex >= 3; max_blindex--)
    {
        if (s->bl_tree[bl_order[max_blindex]].Len != 0)
            break;
    }
    s->opt_len += 3 * (max_blindex + 1) + 5 + 5 + 4;
    return max_blindex;
}

// 0x00020ea3
static void send_all_trees(deflate_state* s, int lcodes, int dcodes, int blcodes)
{
    send_bits(s, lcodes - 257, 5);
    send_bits(s, dcodes - 1, 5);
    send_bits(s, blcodes - 4, 4);
    for (int rank = 0; rank < blcodes; rank++)
        send_bits(s, s->bl_tree[bl_order[rank]].Len, 3);
    send_tree(s, s->dyn_ltree, lcodes - 1);
    send_tree(s, s->dyn_dtree, dcodes - 1);
}

// 0x000215ab
static void copy_block(deflate_state* s, const char* buf, unsigned len, int header)
{
    bi_windup(s);
    s->last_eob_len = 8;
    if (header)
    {
        put_short(s, (ush)len);
        put_short(s, (ush)~len);
    }
    while (len--)
        put_byte(s, *buf++);
}

// 0x00021934
static void _tr_stored_block(deflate_state* s, const char* buf, ulg stored_len, int eof)
{
    send_bits(s, (STORED_BLOCK << 1) + eof, 3);
    copy_block(s, buf, (unsigned)stored_len, 1);
}

// 0x000219c1
static void _tr_align(deflate_state* s)
{
    send_bits(s, STATIC_TREES << 1, 3);
    send_code(s, END_BLOCK, static_ltree);
    bi_flush(s);
    if (1 + s->last_eob_len + 10 - s->bi_valid < 9)
    {
        send_bits(s, STATIC_TREES << 1, 3);
        send_code(s, END_BLOCK, static_ltree);
        bi_flush(s);
    }
    s->last_eob_len = 7;
}

// 0x000210de
static void compress_block(deflate_state* s, const ct_data* ltree, const ct_data* dtree)
{
    unsigned dist;
    int lc;
    unsigned lx = 0;
    unsigned code;
    int extra;
    if (s->last_lit != 0)
    {
        do
        {
            dist = s->d_buf[lx];
            lc = s->l_buf[lx++];
            if (dist == 0)
            {
                send_code(s, lc, ltree);
            }
            else
            {
                code = _length_code[lc];
                send_code(s, code + LITERALS + 1, ltree);
                extra = extra_lbits[code];
                if (extra != 0)
                {
                    lc -= base_length[code];
                    send_bits(s, lc, extra);
                }
                dist--;
                code = d_code(dist);
                send_code(s, code, dtree);
                extra = extra_dbits[code];
                if (extra != 0)
                {
                    dist -= base_dist[code];
                    send_bits(s, dist, extra);
                }
            }
        } while (lx < s->last_lit);
    }
    send_code(s, END_BLOCK, ltree);
    s->last_eob_len = ltree[END_BLOCK].Len;
}

// 0x00021492
static void set_data_type(deflate_state* s)
{
    int n = 0;
    unsigned ascii_freq = 0;
    unsigned bin_freq = 0;
    while (n < 7) bin_freq += s->dyn_ltree[n++].Freq;
    while (n < 128) ascii_freq += s->dyn_ltree[n++].Freq;
    while (n < LITERALS) bin_freq += s->dyn_ltree[n++].Freq;
    s->data_type = (Byte)(bin_freq > (ascii_freq >> 2) ? Z_BINARY : Z_ASCII);
}

// 0x00021b86
static void _tr_flush_block(deflate_state* s, const char* buf, ulg stored_len, int eof)
{
    ulg opt_lenb, static_lenb;
    int max_blindex = 0;
    if (s->level > 0)
    {
        if (s->data_type == Z_UNKNOWN)
            set_data_type(s);
        build_tree(s, &s->l_desc);
        build_tree(s, &s->d_desc);
        max_blindex = build_bl_tree(s);
        opt_lenb = (s->opt_len + 3 + 7) >> 3;
        static_lenb = (s->static_len + 3 + 7) >> 3;
        if (static_lenb <= opt_lenb)
            opt_lenb = static_lenb;
    }
    else
    {
        opt_lenb = static_lenb = stored_len + 5;
    }
    if (stored_len + 4 <= opt_lenb && buf != nullptr)
    {
        _tr_stored_block(s, buf, stored_len, eof);
    }
    else if (static_lenb == opt_lenb)
    {
        send_bits(s, (STATIC_TREES << 1) + eof, 3);
        compress_block(s, static_ltree, static_dtree);
    }
    else
    {
        send_bits(s, (DYN_TREES << 1) + eof, 3);
        send_all_trees(s, s->l_desc.max_code + 1, s->d_desc.max_code + 1, max_blindex + 1);
        compress_block(s, s->dyn_ltree, s->dyn_dtree);
    }
    init_block(s);
    if (eof)
        bi_windup(s);
}

static int _tr_tally(deflate_state* s, unsigned dist, unsigned lc)
{
    s->d_buf[s->last_lit] = (ush)dist;
    s->l_buf[s->last_lit++] = (uch)lc;
    if (dist == 0)
    {
        s->dyn_ltree[lc].Freq++;
    }
    else
    {
        s->matches++;
        dist--;
        s->dyn_ltree[_length_code[lc] + LITERALS + 1].Freq++;
        s->dyn_dtree[d_code(dist)].Freq++;
    }
    return s->last_lit == s->lit_bufsize - 1;
}

// 0x0001ecec
static void putShortMSB(deflate_state* s, uInt b)
{
    put_byte(s, (Byte)(b >> 8));
    put_byte(s, (Byte)(b & 0xff));
}

// 0x0001ed0e
static void flush_pending(z_stream* strm)
{
    deflate_state* s = (deflate_state*)strm->state;
    unsigned len = s->pending;
    if (len > strm->avail_out)
        len = strm->avail_out;
    if (len == 0)
        return;
    memcpy(strm->next_out, s->pending_out, len);
    strm->next_out += len;
    s->pending_out += len;
    strm->total_out += len;
    strm->avail_out -= len;
    s->pending -= len;
    if (s->pending == 0)
        s->pending_out = s->pending_buf;
}

static int read_buf(z_stream* strm, Byte* buf, unsigned size)
{
    unsigned len = strm->avail_in;
    if (len > size)
        len = size;
    if (len == 0)
        return 0;
    strm->avail_in -= len;
    if (!((deflate_state*)strm->state)->noheader)
        strm->adler = adler32(strm->adler, strm->next_in, len);
    memcpy(buf, strm->next_in, len);
    strm->next_in += len;
    strm->total_in += len;
    return (int)len;
}

// 0x0001f015
static void lm_init(deflate_state* s)
{
    s->window_size = (ulg)2L * s->w_size;
    CLEAR_HASH(s);
    s->max_lazy_match = configuration_table[s->level].max_lazy;
    s->good_match = configuration_table[s->level].good_length;
    s->nice_match = configuration_table[s->level].nice_length;
    s->max_chain_length = configuration_table[s->level].max_chain;
    s->strstart = 0;
    s->block_start = 0L;
    s->lookahead = 0;
    s->match_length = s->prev_length = MIN_MATCH - 1;
    s->match_available = 0;
    s->ins_h = 0;
}

// 0x0001f09a
static uInt longest_match(deflate_state* s, IPos cur_match)
{
    unsigned chain_length = s->max_chain_length;
    Byte* scan = s->window + s->strstart;
    Byte* match;
    int len;
    int best_len = s->prev_length;
    int nice_match = s->nice_match;
    IPos limit = s->strstart > (IPos)MAX_DIST(s) ? s->strstart - (IPos)MAX_DIST(s) : NIL;
    Pos* prev = s->prev;
    uInt wmask = s->w_mask;
    Byte* strend = s->window + s->strstart + MAX_MATCH;
    Byte scan_end1 = scan[best_len - 1];
    Byte scan_end = scan[best_len];
    if (s->prev_length >= s->good_match)
        chain_length >>= 2;
    if ((uInt)nice_match > s->lookahead)
        nice_match = s->lookahead;
    do
    {
        match = s->window + cur_match;
        if (match[best_len] != scan_end || match[best_len - 1] != scan_end1 || *match != *scan || *++match != scan[1])
            continue;
        scan += 2, match++;
        do
        {
        } while (*++scan == *++match && *++scan == *++match && *++scan == *++match && *++scan == *++match &&
                 *++scan == *++match && *++scan == *++match && *++scan == *++match && *++scan == *++match && scan < strend);
        len = MAX_MATCH - (int)(strend - scan);
        scan = strend - MAX_MATCH;
        if (len > best_len)
        {
            s->match_start = cur_match;
            best_len = len;
            if (len >= nice_match)
                break;
            scan_end1 = scan[best_len - 1];
            scan_end = scan[best_len];
        }
    } while ((cur_match = prev[cur_match & wmask]) > limit && --chain_length != 0);
    if ((uInt)best_len <= s->lookahead)
        return (uInt)best_len;
    return s->lookahead;
}

// 0x0001f1e4
static void fill_window(deflate_state* s)
{
    unsigned n, m;
    Pos* p;
    unsigned more;
    uInt wsize = s->w_size;
    do
    {
        more = (unsigned)(s->window_size - (ulg)s->lookahead - (ulg)s->strstart);
        if (more == 0 && s->strstart == 0 && s->lookahead == 0)
        {
            more = wsize;
        }
        else if (more == (unsigned)(-1))
        {
            more--;
        }
        else if (s->strstart >= wsize + MAX_DIST(s))
        {
            memcpy(s->window, s->window + wsize, (unsigned)wsize);
            s->match_start -= wsize;
            s->strstart -= wsize;
            s->block_start -= (long)wsize;
            n = s->hash_size;
            p = &s->head[n];
            do
            {
                m = *--p;
                *p = (Pos)(m >= wsize ? m - wsize : NIL);
            } while (--n);
            n = wsize;
            p = &s->prev[n];
            do
            {
                m = *--p;
                *p = (Pos)(m >= wsize ? m - wsize : NIL);
            } while (--n);
            more += wsize;
        }
        if (s->strm->avail_in == 0)
            return;
        n = read_buf(s->strm, s->window + s->strstart + s->lookahead, more);
        s->lookahead += n;
        if (s->lookahead >= MIN_MATCH)
        {
            s->ins_h = s->window[s->strstart];
            UPDATE_HASH(s, s->ins_h, s->window[s->strstart + 1]);
        }
    } while (s->lookahead < (uInt)MIN_LOOKAHEAD && s->strm->avail_in != 0);
}

#define FLUSH_BLOCK_ONLY(s, eof)                                                                                     \
    {                                                                                                                \
        _tr_flush_block(s, (s->block_start >= 0L ? (const char*)&s->window[(unsigned)s->block_start] : (const char*)nullptr), \
                        (ulg)((long)s->strstart - s->block_start), (eof));                                           \
        s->block_start = s->strstart;                                                                                \
        flush_pending(s->strm);                                                                                      \
    }
#define FLUSH_BLOCK(s, eof)                                     \
    {                                                           \
        FLUSH_BLOCK_ONLY(s, eof);                               \
        if (s->strm->avail_out == 0)                            \
            return (eof) ? finish_started : need_more;          \
    }

// 0x0001f33c
static block_state deflate_stored(deflate_state* s, int flush)
{
    ulg max_block_size = 0xffff;
    ulg max_start;
    if (max_block_size > s->pending_buf_size - 5)
        max_block_size = s->pending_buf_size - 5;
    for (;;)
    {
        if (s->lookahead <= 1)
        {
            fill_window(s);
            if (s->lookahead == 0 && flush == Z_NO_FLUSH)
                return need_more;
            if (s->lookahead == 0)
                break;
        }
        s->strstart += s->lookahead;
        s->lookahead = 0;
        max_start = s->block_start + max_block_size;
        if (s->strstart == 0 || (ulg)s->strstart >= max_start)
        {
            s->lookahead = (uInt)(s->strstart - max_start);
            s->strstart = (uInt)max_start;
            FLUSH_BLOCK(s, 0);
        }
        if (s->strstart - (uInt)s->block_start >= MAX_DIST(s))
        {
            FLUSH_BLOCK(s, 0);
        }
    }
    FLUSH_BLOCK(s, flush == Z_FINISH);
    return flush == Z_FINISH ? finish_done : block_done;
}

// 0x0001f468
static block_state deflate_fast(deflate_state* s, int flush)
{
    IPos hash_head = NIL;
    int bflush;
    for (;;)
    {
        if (s->lookahead < (uInt)MIN_LOOKAHEAD)
        {
            fill_window(s);
            if (s->lookahead < (uInt)MIN_LOOKAHEAD && flush == Z_NO_FLUSH)
                return need_more;
            if (s->lookahead == 0)
                break;
        }
        if (s->lookahead >= MIN_MATCH)
            INSERT_STRING(s, s->strstart, hash_head);
        if (hash_head != NIL && s->strstart - hash_head <= MAX_DIST(s))
        {
            if (s->strategy != Z_HUFFMAN_ONLY)
                s->match_length = longest_match(s, hash_head);
        }
        if (s->match_length >= MIN_MATCH)
        {
            bflush = _tr_tally(s, s->strstart - s->match_start, s->match_length - MIN_MATCH);
            s->lookahead -= s->match_length;
            if (s->match_length <= s->max_insert_length && s->lookahead >= MIN_MATCH)
            {
                s->match_length--;
                do
                {
                    s->strstart++;
                    INSERT_STRING(s, s->strstart, hash_head);
                } while (--s->match_length != 0);
                s->strstart++;
            }
            else
            {
                s->strstart += s->match_length;
                s->match_length = 0;
                s->ins_h = s->window[s->strstart];
                UPDATE_HASH(s, s->ins_h, s->window[s->strstart + 1]);
            }
        }
        else
        {
            bflush = _tr_tally(s, 0, s->window[s->strstart]);
            s->lookahead--;
            s->strstart++;
        }
        if (bflush)
            FLUSH_BLOCK(s, 0);
    }
    FLUSH_BLOCK(s, flush == Z_FINISH);
    return flush == Z_FINISH ? finish_done : block_done;
}

// 0x0001f710
static block_state deflate_slow(deflate_state* s, int flush)
{
    IPos hash_head = NIL;
    int bflush;
    for (;;)
    {
        if (s->lookahead < (uInt)MIN_LOOKAHEAD)
        {
            fill_window(s);
            if (s->lookahead < (uInt)MIN_LOOKAHEAD && flush == Z_NO_FLUSH)
                return need_more;
            if (s->lookahead == 0)
                break;
        }
        if (s->lookahead >= MIN_MATCH)
            INSERT_STRING(s, s->strstart, hash_head);
        s->prev_length = s->match_length, s->prev_match = s->match_start;
        s->match_length = MIN_MATCH - 1;
        if (hash_head != NIL && s->prev_length < s->max_lazy_match && s->strstart - hash_head <= MAX_DIST(s))
        {
            if (s->strategy != Z_HUFFMAN_ONLY)
                s->match_length = longest_match(s, hash_head);
            if (s->match_length <= 5 && (s->strategy == 1 || (s->match_length == MIN_MATCH && s->strstart - s->match_start > (uInt)TOO_FAR)))
                s->match_length = MIN_MATCH - 1;
        }
        if (s->prev_length >= MIN_MATCH && s->match_length <= s->prev_length)
        {
            uInt max_insert = s->strstart + s->lookahead - MIN_MATCH;
            bflush = _tr_tally(s, s->strstart - 1 - s->prev_match, s->prev_length - MIN_MATCH);
            s->lookahead -= s->prev_length - 1;
            s->prev_length -= 2;
            do
            {
                if (++s->strstart <= max_insert)
                    INSERT_STRING(s, s->strstart, hash_head);
            } while (--s->prev_length != 0);
            s->match_available = 0;
            s->match_length = MIN_MATCH - 1;
            s->strstart++;
            if (bflush)
                FLUSH_BLOCK(s, 0);
        }
        else if (s->match_available)
        {
            bflush = _tr_tally(s, 0, s->window[s->strstart - 1]);
            if (bflush)
                FLUSH_BLOCK_ONLY(s, 0);
            s->strstart++;
            s->lookahead--;
            if (s->strm->avail_out == 0)
                return need_more;
        }
        else
        {
            s->match_available = 1;
            s->strstart++;
            s->lookahead--;
        }
    }
    if (s->match_available)
    {
        _tr_tally(s, 0, s->window[s->strstart - 1]);
        s->match_available = 0;
    }
    FLUSH_BLOCK(s, flush == Z_FINISH);
    return flush == Z_FINISH ? finish_done : block_done;
}

// 0x0001ef92
static int deflateEnd(z_stream* strm)
{
    int status;
    deflate_state* s = (deflate_state*)strm->state;
    if (s == nullptr)
        return Z_STREAM_ERROR;
    status = s->status;
    if (status != INIT_STATE && status != BUSY_STATE && status != FINISH_STATE)
        return Z_STREAM_ERROR;
    ZFREE(s->pending_buf);
    ZFREE(s->head);
    ZFREE(s->prev);
    ZFREE(s->window);
    ZFREE(s);
    strm->state = nullptr;
    return status == BUSY_STATE ? Z_DATA_ERROR : Z_OK;
}

// 0x0001fa81
static int deflateReset(z_stream* strm)
{
    deflate_state* s = (deflate_state*)strm->state;
    strm->total_in = strm->total_out = 0;
    strm->msg = nullptr;
    strm->data_type = Z_UNKNOWN;
    s->pending = 0;
    s->pending_out = s->pending_buf;
    if (s->noheader < 0)
        s->noheader = 0;
    s->status = s->noheader ? BUSY_STATE : INIT_STATE;
    strm->adler = 1;
    s->last_flush = Z_NO_FLUSH;
    _tr_init(s);
    lm_init(s);
    return Z_OK;
}

// 0x0001faeb
static int deflateInit2_(z_stream* strm, int level, int method, int windowBits, int memLevel, int strategy, const char* version, int stream_size)
{
    deflate_state* s;
    int noheader = 0;
    ush* overlay;
    if (version == nullptr || version[0] != ZLIB_VERSION_STRING[0] || stream_size != (int)sizeof(z_stream))
        return Z_VERSION_ERROR;
    if (strm == nullptr)
        return Z_STREAM_ERROR;
    strm->msg = nullptr;
    if (level == -1)
        level = 6;
    if (windowBits < 0)
    {
        noheader = 1;
        windowBits = -windowBits;
    }
    if (memLevel < 1 || memLevel > MAX_MEM_LEVEL || method != Z_DEFLATED || windowBits < 8 || windowBits > 15 || level < 0 || level > 9 || strategy < 0 || strategy > Z_HUFFMAN_ONLY)
        return Z_STREAM_ERROR;
    s = (deflate_state*)ZALLOC(1, sizeof(deflate_state));
    if (s == nullptr)
        return Z_MEM_ERROR;
    strm->state = (internal_state*)s;
    s->strm = strm;
    s->noheader = noheader;
    s->w_bits = windowBits;
    s->w_size = 1 << s->w_bits;
    s->w_mask = s->w_size - 1;
    s->hash_bits = memLevel + 7;
    s->hash_size = 1 << s->hash_bits;
    s->hash_mask = s->hash_size - 1;
    s->hash_shift = (s->hash_bits + MIN_MATCH - 1) / MIN_MATCH;
    s->window = (Byte*)ZALLOC(s->w_size, 2 * sizeof(Byte));
    s->prev = (Pos*)ZALLOC(s->w_size, sizeof(Pos));
    s->head = (Pos*)ZALLOC(s->hash_size, sizeof(Pos));
    s->lit_bufsize = 1 << (memLevel + 6);
    overlay = (ush*)ZALLOC(s->lit_bufsize, sizeof(ush) + 2);
    s->pending_buf = (uch*)overlay;
    s->pending_buf_size = (ulg)s->lit_bufsize * (sizeof(ush) + 2L);
    if (s->window == nullptr || s->prev == nullptr || s->head == nullptr || s->pending_buf == nullptr)
    {
        strm->msg = "insufficient memory";
        s->status = INIT_STATE;
        deflateEnd(strm);
        return Z_MEM_ERROR;
    }
    s->d_buf = overlay + s->lit_bufsize / sizeof(ush);
    s->l_buf = s->pending_buf + (1 + sizeof(ush)) * s->lit_bufsize;
    s->level = level;
    s->strategy = strategy;
    s->method = (Byte)method;
    return deflateReset(strm);
}

// 0x0001fcd0
static int deflateInit_(z_stream* strm, int level, const char* version, int stream_size)
{
    return deflateInit2_(strm, level, Z_DEFLATED, MAX_WBITS, DEF_MEM_LEVEL, Z_DEFAULT_STRATEGY, version, stream_size);
}

// 0x0001ed61
static int deflate(z_stream* strm, int flush)
{
    int old_flush;
    deflate_state* s;
    if (strm == nullptr || strm->state == nullptr || flush > Z_FINISH || flush < 0)
        return Z_STREAM_ERROR;
    s = (deflate_state*)strm->state;
    if (strm->next_out == nullptr || (strm->next_in == nullptr && strm->avail_in != 0) || (s->status == FINISH_STATE && flush != Z_FINISH))
    {
        strm->msg = "stream error";
        return Z_STREAM_ERROR;
    }
    if (strm->avail_out == 0)
    {
        strm->msg = "buffer error";
        return Z_BUF_ERROR;
    }
    s->strm = strm;
    old_flush = s->last_flush;
    s->last_flush = flush;
    if (s->status == INIT_STATE)
    {
        uInt header = (Z_DEFLATED + ((s->w_bits - 8) << 4)) << 8;
        uInt level_flags = (s->level - 1) >> 1;
        if (level_flags > 3)
            level_flags = 3;
        header |= level_flags << 6;
        if (s->strstart != 0)
            header |= PRESET_DICT;
        header += 31 - (header % 31);
        s->status = BUSY_STATE;
        putShortMSB(s, header);
        if (s->strstart != 0)
        {
            putShortMSB(s, (uInt)(strm->adler >> 16));
            putShortMSB(s, (uInt)(strm->adler & 0xffff));
        }
        strm->adler = 1L;
    }
    if (s->pending != 0)
    {
        flush_pending(strm);
        if (strm->avail_out == 0)
        {
            s->last_flush = -1;
            return Z_OK;
        }
    }
    else if (strm->avail_in == 0 && flush <= old_flush && flush != Z_FINISH)
    {
        strm->msg = "buffer error";
        return Z_BUF_ERROR;
    }
    if (s->status == FINISH_STATE && strm->avail_in != 0)
    {
        strm->msg = "buffer error";
        return Z_BUF_ERROR;
    }
    if (strm->avail_in != 0 || s->lookahead != 0 || (flush != Z_NO_FLUSH && s->status != FINISH_STATE))
    {
        block_state bstate = (*(configuration_table[s->level].func))(s, flush);
        if (bstate == finish_started || bstate == finish_done)
            s->status = FINISH_STATE;
        if (bstate == need_more || bstate == finish_started)
        {
            if (strm->avail_out == 0)
                s->last_flush = -1;
            return Z_OK;
        }
        if (bstate == block_done)
        {
            if (flush == Z_PARTIAL_FLUSH)
            {
                _tr_align(s);
            }
            else
            {
                _tr_stored_block(s, nullptr, 0L, 0);
                if (flush == Z_FULL_FLUSH)
                {
                    CLEAR_HASH(s);
                }
            }
            flush_pending(strm);
            if (strm->avail_out == 0)
            {
                s->last_flush = -1;
                return Z_OK;
            }
        }
    }
    if (flush != Z_FINISH)
        return Z_OK;
    if (s->noheader)
        return Z_STREAM_END;
    putShortMSB(s, (uInt)(strm->adler >> 16));
    putShortMSB(s, (uInt)(strm->adler & 0xffff));
    flush_pending(strm);
    s->noheader = -1;
    return s->pending != 0 ? Z_OK : Z_STREAM_END;
}

// ---- inflate ----

struct inflate_huft
{
    union
    {
        struct
        {
            Byte Exop;
            Byte Bits;
        } what;
        uInt pad;
    } word;
    uInt base;
};
#define exop word.what.Exop
#define bits word.what.Bits

const uInt MANY = 1440;

typedef uLong (*check_func)(uLong, const Byte*, uInt);

enum inflate_block_mode
{
    TYPE,
    LENS,
    STORED,
    TABLE,
    BTREE,
    DTREE,
    CODES,
    DRY,
    DONEB,
    BADB,
};

struct inflate_codes_state;

struct inflate_blocks_state
{
    inflate_block_mode mode;
    union
    {
        uInt left;
        struct
        {
            uInt table;
            uInt index;
            uInt* blens;
            uInt bb;
            inflate_huft* tb;
        } trees;
        struct
        {
            inflate_codes_state* codes;
        } decode;
    } sub;
    uInt last;
    uInt bitk;
    uLong bitb;
    inflate_huft* hufts;
    Byte* window;
    Byte* end;
    Byte* read;
    Byte* write;
    check_func checkfn;
    uLong check;
};

enum inflate_codes_mode
{
    START,
    LEN,
    LENEXT,
    DIST,
    DISTEXT,
    COPY,
    LIT,
    WASH,
    ENDC,
    BADCODE,
};

struct inflate_codes_state
{
    inflate_codes_mode mode;
    uInt len;
    union
    {
        struct
        {
            inflate_huft* tree;
            uInt need;
        } code;
        uInt lit;
        struct
        {
            uInt get;
            uInt dist;
        } copy;
    } sub;
    Byte lbits;
    Byte dbits;
    inflate_huft* ltree;
    inflate_huft* dtree;
};

enum inflate_mode
{
    METHOD,
    FLAG,
    DICT4,
    DICT3,
    DICT2,
    DICT1,
    DICT0,
    BLOCKS,
    CHECK4,
    CHECK3,
    CHECK2,
    CHECK1,
    DONEI,
    BADI,
};

struct inflate_internal
{
    inflate_mode mode;
    union
    {
        uInt method;
        struct
        {
            uLong was;
            uLong need;
        } check;
        uInt marker;
    } sub;
    int nowrap;
    uInt wbits;
    inflate_blocks_state* blocks;
};

static const uInt inflate_mask[17] = {0x0000, 0x0001, 0x0003, 0x0007, 0x000f, 0x001f, 0x003f, 0x007f, 0x00ff, 0x01ff, 0x03ff, 0x07ff, 0x0fff, 0x1fff, 0x3fff, 0x7fff, 0xffff};

#define UPDBITS { s->bitb = b; s->bitk = k; }
#define UPDIN { z->avail_in = n; z->total_in += (uLong)(p - z->next_in); z->next_in = p; }
#define UPDOUT { s->write = q; }
#define UPDATE { UPDBITS UPDIN UPDOUT }
#define LEAVE { UPDATE return inflate_flush(s, z, r); }
#define LOADIN { p = z->next_in; n = z->avail_in; b = s->bitb; k = s->bitk; }
#define NEEDBYTE { if (n) r = Z_OK; else LEAVE }
#define NEXTBYTE (n--, *p++)
#define NEEDBITS(j) { while (k < (j)) { NEEDBYTE; b |= ((uLong)NEXTBYTE) << k; k += 8; } }
#define DUMPBITS(j) { b >>= (j); k -= (j); }
#define WAVAIL (uInt)(q < s->read ? s->read - q - 1 : s->end - q)
#define LOADOUT { q = s->write; m = (uInt)WAVAIL; }
#define WRAP { if (q == s->end && s->read != s->window) { q = s->window; m = (uInt)WAVAIL; } }
#define FLUSH { UPDOUT r = inflate_flush(s, z, r); LOADOUT }
#define NEEDOUT { if (m == 0) { WRAP if (m == 0) { FLUSH WRAP if (m == 0) LEAVE } } r = Z_OK; }
#define OUTBYTE(a) { *q++ = (Byte)(a); m--; }
#define LOAD { LOADIN LOADOUT }

// 0x0002280f
static int inflate_flush(inflate_blocks_state* s, z_stream* z, int r)
{
    uInt n;
    Byte* p = z->next_out;
    Byte* q = s->read;

    n = (uInt)((q <= s->write ? s->write : s->end) - q);
    if (n > z->avail_out)
        n = z->avail_out;
    if (n && r == Z_BUF_ERROR)
        r = Z_OK;
    z->avail_out -= n;
    z->total_out += n;
    if (s->checkfn != nullptr)
        z->adler = s->check = (*s->checkfn)(s->check, q, n);
    memcpy(p, q, n);
    p += n;
    q += n;
    if (q == s->end)
    {
        q = s->window;
        if (s->write == s->end)
            s->write = s->window;
        n = (uInt)(s->write - q);
        if (n > z->avail_out)
            n = z->avail_out;
        if (n && r == Z_BUF_ERROR)
            r = Z_OK;
        z->avail_out -= n;
        z->total_out += n;
        if (s->checkfn != nullptr)
            z->adler = s->check = (*s->checkfn)(s->check, q, n);
        memcpy(p, q, n);
        p += n;
        q += n;
    }
    z->next_out = p;
    s->read = q;
    return r;
}

const int BMAX = 15;

// 0x000222e8
static int huft_build(uInt* b, uInt n, uInt s, const uInt* d, const uInt* e, inflate_huft** t, uInt* m, inflate_huft* hp, uInt* hn, uInt* v)
{
    uInt a;
    uInt c[BMAX + 1];
    uInt f;
    int g;
    int h;
    uInt i;
    uInt j;
    int k;
    int l;
    uInt mask;
    uInt* p;
    inflate_huft* q;
    inflate_huft r;
    inflate_huft* u[BMAX];
    int w;
    uInt x[BMAX + 1];
    uInt* xp;
    int y;
    uInt z;

    memset(c, 0, sizeof(c));
    p = b;
    i = n;
    do
    {
        c[*p++]++;
    } while (--i);
    if (c[0] == n)
    {
        *t = nullptr;
        *m = 0;
        return Z_OK;
    }
    l = *m;
    for (j = 1; j <= (uInt)BMAX; j++)
        if (c[j])
            break;
    k = j;
    if ((uInt)l < j)
        l = j;
    for (i = BMAX; i; i--)
        if (c[i])
            break;
    g = i;
    if ((uInt)l > i)
        l = i;
    *m = l;
    for (y = 1 << j; j < i; j++, y <<= 1)
        if ((y -= c[j]) < 0)
            return Z_DATA_ERROR;
    if ((y -= c[i]) < 0)
        return Z_DATA_ERROR;
    c[i] += y;
    x[1] = j = 0;
    p = c + 1;
    xp = x + 2;
    while (--i)
    {
        *xp++ = (j += *p++);
    }
    p = b;
    i = 0;
    do
    {
        if ((j = *p++) != 0)
            v[x[j]++] = i;
    } while (++i < n);
    n = x[g];
    x[0] = i = 0;
    p = v;
    h = -1;
    w = -l;
    u[0] = nullptr;
    q = nullptr;
    z = 0;
    for (; k <= g; k++)
    {
        a = c[k];
        while (a--)
        {
            while (k > w + l)
            {
                h++;
                w += l;
                z = g - w;
                z = z > (uInt)l ? l : z;
                if ((f = 1 << (j = k - w)) > a + 1)
                {
                    f -= a + 1;
                    xp = c + k;
                    if (j < z)
                        while (++j < z)
                        {
                            if ((f <<= 1) <= *++xp)
                                break;
                            f -= *xp;
                        }
                }
                z = 1 << j;
                if (*hn + z > MANY)
                    return Z_DATA_ERROR;
                u[h] = q = hp + *hn;
                *hn += z;
                if (h)
                {
                    x[h] = i;
                    r.bits = (Byte)l;
                    r.exop = (Byte)j;
                    j = i >> (w - l);
                    r.base = (uInt)(q - u[h - 1] - j);
                    u[h - 1][j] = r;
                }
                else
                {
                    *t = q;
                }
            }
            r.bits = (Byte)(k - w);
            if (p >= v + n)
            {
                r.exop = 128 + 64;
            }
            else if (*p < s)
            {
                r.exop = (Byte)(*p < 256 ? 0 : 32 + 64);
                r.base = *p++;
            }
            else
            {
                r.exop = (Byte)(e[*p - s] + 16 + 64);
                r.base = d[*p++ - s];
            }
            f = 1 << (k - w);
            for (j = i >> w; j < z; j += f)
                q[j] = r;
            for (j = 1 << (k - 1); i & j; j >>= 1)
                i ^= j;
            i ^= j;
            mask = (1 << w) - 1;
            while ((i & mask) != x[h])
            {
                h--;
                w -= l;
                mask = (1 << w) - 1;
            }
        }
    }
    return y != 0 && g != 1 ? Z_BUF_ERROR : Z_OK;
}

static const uInt cplens[31] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258, 0, 0};
static const uInt cplext[31] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0, 112, 112};
static const uInt cpdist[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const uInt cpdext[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

// 0x0002266e
static int inflate_trees_bits(uInt* c, uInt* bb, inflate_huft** tb, inflate_huft* hp, z_stream* z)
{
    int r;
    uInt hn = 0;
    uInt* v = (uInt*)ZALLOC(19, sizeof(uInt));
    if (v == nullptr)
        return Z_MEM_ERROR;
    r = huft_build(c, 19, 19, nullptr, nullptr, tb, bb, hp, &hn, v);
    if (r == Z_DATA_ERROR)
    {
        z->msg = "oversubscribed dynamic bit lengths tree";
    }
    else if (r == Z_BUF_ERROR || *bb == 0)
    {
        z->msg = "incomplete dynamic bit lengths tree";
        r = Z_DATA_ERROR;
    }
    ZFREE(v);
    return r;
}

// 0x000226ec
static int inflate_trees_dynamic(uInt nl, uInt nd, uInt* c, uInt* bl, uInt* bd, inflate_huft** tl, inflate_huft** td, inflate_huft* hp, z_stream* z)
{
    int r;
    uInt hn = 0;
    uInt* v = (uInt*)ZALLOC(288, sizeof(uInt));
    if (v == nullptr)
        return Z_MEM_ERROR;
    r = huft_build(c, nl, 257, cplens, cplext, tl, bl, hp, &hn, v);
    if (r != Z_OK || *bl == 0)
    {
        if (r == Z_DATA_ERROR)
        {
            z->msg = "oversubscribed literal/length tree";
        }
        else if (r != Z_MEM_ERROR)
        {
            z->msg = "incomplete literal/length tree";
            r = Z_DATA_ERROR;
        }
        ZFREE(v);
        return r;
    }
    r = huft_build(c + nl, nd, 0, cpdist, cpdext, td, bd, hp, &hn, v);
    if (r != Z_OK || (*bd == 0 && nl > 257))
    {
        if (r == Z_DATA_ERROR)
        {
            z->msg = "oversubscribed distance tree";
        }
        else if (r == Z_BUF_ERROR)
        {
            z->msg = "incomplete distance tree";
            r = Z_DATA_ERROR;
        }
        else if (r != Z_MEM_ERROR)
        {
            z->msg = "empty distance tree with lengths";
            r = Z_DATA_ERROR;
        }
        ZFREE(v);
        return r;
    }
    ZFREE(v);
    return Z_OK;
}

// 0x000227e8. the xbox holds the fixed tables as data; the port builds them on first use.
static int inflate_trees_fixed(uInt* bl, uInt* bd, inflate_huft** tl, inflate_huft** td)
{
    static bool fixed_built = false;
    static uInt fixed_bl = 9;
    static uInt fixed_bd = 5;
    static inflate_huft fixed_mem[MANY];
    static inflate_huft* fixed_tl;
    static inflate_huft* fixed_td;
    if (!fixed_built)
    {
        uInt c[288];
        uInt v[288];
        uInt f = 0;
        uInt k = 0;
        for (; k < 144; k++) c[k] = 8;
        for (; k < 256; k++) c[k] = 9;
        for (; k < 280; k++) c[k] = 7;
        for (; k < 288; k++) c[k] = 8;
        fixed_bl = 9;
        huft_build(c, 288, 257, cplens, cplext, &fixed_tl, &fixed_bl, fixed_mem, &f, v);
        for (k = 0; k < 30; k++) c[k] = 5;
        fixed_bd = 5;
        huft_build(c, 30, 0, cpdist, cpdext, &fixed_td, &fixed_bd, fixed_mem, &f, v);
        fixed_built = true;
    }
    *bl = fixed_bl;
    *bd = fixed_bd;
    *tl = fixed_tl;
    *td = fixed_td;
    return Z_OK;
}

#define GRABBITS(j) { while (k < (j)) { b |= ((uLong)NEXTBYTE) << k; k += 8; } }
#define UNGRAB { c = z->avail_in - n; c = (k >> 3) < c ? k >> 3 : c; n += c; p -= c; k -= c << 3; }

// 0x00022920
static int inflate_fast(uInt bl, uInt bd, inflate_huft* tl, inflate_huft* td, inflate_blocks_state* s, z_stream* z)
{
    inflate_huft* t;
    uInt e;
    uLong b;
    uInt k;
    const Byte* p;
    uInt n;
    Byte* q;
    uInt m;
    uInt ml;
    uInt md;
    uInt c;
    uInt d;
    Byte* r;

    LOAD
    ml = inflate_mask[bl];
    md = inflate_mask[bd];
    do
    {
        GRABBITS(20)
        if ((e = (t = tl + ((uInt)b & ml))->exop) == 0)
        {
            DUMPBITS(t->bits)
            *q++ = (Byte)t->base;
            m--;
            continue;
        }
        do
        {
            DUMPBITS(t->bits)
            if (e & 16)
            {
                e &= 15;
                c = t->base + ((uInt)b & inflate_mask[e]);
                DUMPBITS(e)
                GRABBITS(15)
                e = (t = td + ((uInt)b & md))->exop;
                do
                {
                    DUMPBITS(t->bits)
                    if (e & 16)
                    {
                        e &= 15;
                        GRABBITS(e)
                        d = t->base + ((uInt)b & inflate_mask[e]);
                        DUMPBITS(e)
                        m -= c;
                        r = q - d;
                        if (r < s->window)
                        {
                            do
                            {
                                r += s->end - s->window;
                            } while (r < s->window);
                            e = (uInt)(s->end - r);
                            if (c > e)
                            {
                                c -= e;
                                do
                                {
                                    *q++ = *r++;
                                } while (--e);
                                r = s->window;
                                do
                                {
                                    *q++ = *r++;
                                } while (--c);
                            }
                            else
                            {
                                *q++ = *r++;
                                c--;
                                *q++ = *r++;
                                c--;
                                do
                                {
                                    *q++ = *r++;
                                } while (--c);
                            }
                        }
                        else
                        {
                            *q++ = *r++;
                            c--;
                            *q++ = *r++;
                            c--;
                            do
                            {
                                *q++ = *r++;
                            } while (--c);
                        }
                        break;
                    }
                    else if ((e & 64) == 0)
                    {
                        t += t->base;
                        e = (t += ((uInt)b & inflate_mask[e]))->exop;
                    }
                    else
                    {
                        z->msg = "invalid distance code";
                        UNGRAB
                        UPDATE
                        return Z_DATA_ERROR;
                    }
                } while (1);
                break;
            }
            if ((e & 64) == 0)
            {
                t += t->base;
                if ((e = (t += ((uInt)b & inflate_mask[e]))->exop) == 0)
                {
                    DUMPBITS(t->bits)
                    *q++ = (Byte)t->base;
                    m--;
                    break;
                }
            }
            else if (e & 32)
            {
                UNGRAB
                UPDATE
                return Z_STREAM_END;
            }
            else
            {
                z->msg = "invalid literal/length code";
                UNGRAB
                UPDATE
                return Z_DATA_ERROR;
            }
        } while (1);
    } while (m >= 258 && n >= 10);
    UNGRAB
    UPDATE
    return Z_OK;
}

// 0x00021d4a
static inflate_codes_state* inflate_codes_new(uInt bl, uInt bd, inflate_huft* tl, inflate_huft* td)
{
    inflate_codes_state* c = (inflate_codes_state*)ZALLOC(1, sizeof(inflate_codes_state));
    if (c != nullptr)
    {
        c->mode = START;
        c->lbits = (Byte)bl;
        c->dbits = (Byte)bd;
        c->ltree = tl;
        c->dtree = td;
    }
    return c;
}

// 0x000222de
static void inflate_codes_free(inflate_codes_state* c) { ZFREE(c); }

// 0x00021d83
static int inflate_codes(inflate_blocks_state* s, z_stream* z, int r)
{
    uInt j;
    inflate_huft* t;
    uInt e;
    uLong b;
    uInt k;
    const Byte* p;
    uInt n;
    Byte* q;
    uInt m;
    Byte* f;
    inflate_codes_state* c = s->sub.decode.codes;

    LOAD
    while (1)
        switch (c->mode)
        {
        case START:
            if (m >= 258 && n >= 10)
            {
                UPDATE
                r = inflate_fast(c->lbits, c->dbits, c->ltree, c->dtree, s, z);
                LOAD
                if (r != Z_OK)
                {
                    c->mode = r == Z_STREAM_END ? WASH : BADCODE;
                    break;
                }
            }
            c->sub.code.need = c->lbits;
            c->sub.code.tree = c->ltree;
            c->mode = LEN;
            [[fallthrough]];
        case LEN:
            j = c->sub.code.need;
            NEEDBITS(j)
            t = c->sub.code.tree + ((uInt)b & inflate_mask[j]);
            DUMPBITS(t->bits)
            e = (uInt)(t->exop);
            if (e == 0)
            {
                c->sub.lit = t->base;
                c->mode = LIT;
                break;
            }
            if (e & 16)
            {
                c->sub.copy.get = e & 15;
                c->len = t->base;
                c->mode = LENEXT;
                break;
            }
            if ((e & 64) == 0)
            {
                c->sub.code.need = e;
                c->sub.code.tree = t + t->base;
                break;
            }
            if (e & 32)
            {
                c->mode = WASH;
                break;
            }
            c->mode = BADCODE;
            z->msg = "invalid literal/length code";
            r = Z_DATA_ERROR;
            LEAVE
        case LENEXT:
            j = c->sub.copy.get;
            NEEDBITS(j)
            c->len += (uInt)b & inflate_mask[j];
            DUMPBITS(j)
            c->sub.code.need = c->dbits;
            c->sub.code.tree = c->dtree;
            c->mode = DIST;
            [[fallthrough]];
        case DIST:
            j = c->sub.code.need;
            NEEDBITS(j)
            t = c->sub.code.tree + ((uInt)b & inflate_mask[j]);
            DUMPBITS(t->bits)
            e = (uInt)(t->exop);
            if (e & 16)
            {
                c->sub.copy.get = e & 15;
                c->sub.copy.dist = t->base;
                c->mode = DISTEXT;
                break;
            }
            if ((e & 64) == 0)
            {
                c->sub.code.need = e;
                c->sub.code.tree = t + t->base;
                break;
            }
            c->mode = BADCODE;
            z->msg = "invalid distance code";
            r = Z_DATA_ERROR;
            LEAVE
        case DISTEXT:
            j = c->sub.copy.get;
            NEEDBITS(j)
            c->sub.copy.dist += (uInt)b & inflate_mask[j];
            DUMPBITS(j)
            c->mode = COPY;
            [[fallthrough]];
        case COPY:
            f = q - c->sub.copy.dist;
            while (f < s->window)
                f += s->end - s->window;
            while (c->len)
            {
                NEEDOUT
                OUTBYTE(*f++)
                if (f == s->end)
                    f = s->window;
                c->len--;
            }
            c->mode = START;
            break;
        case LIT:
            NEEDOUT
            OUTBYTE(c->sub.lit)
            c->mode = START;
            break;
        case WASH:
            if (k > 7)
            {
                k -= 8;
                n++;
                p--;
            }
            FLUSH
            if (s->read != s->write)
                LEAVE
            c->mode = ENDC;
            [[fallthrough]];
        case ENDC:
            r = Z_STREAM_END;
            LEAVE
        case BADCODE:
            r = Z_DATA_ERROR;
            LEAVE
        default:
            r = Z_STREAM_ERROR;
            LEAVE
        }
}

// 0x0001fce8
static void inflate_blocks_reset(inflate_blocks_state* s, z_stream* z, uLong* c)
{
    if (c != nullptr)
        *c = s->check;
    if (s->mode == BTREE || s->mode == DTREE)
        ZFREE(s->sub.trees.blens);
    if (s->mode == CODES)
        inflate_codes_free(s->sub.decode.codes);
    s->mode = TYPE;
    s->bitk = 0;
    s->bitb = 0;
    s->read = s->write = s->window;
    if (s->checkfn != nullptr)
        z->adler = s->check = (*s->checkfn)(0L, nullptr, 0);
}

// 0x0001fd4d
static inflate_blocks_state* inflate_blocks_new(z_stream* z, check_func c, uInt w)
{
    inflate_blocks_state* s = (inflate_blocks_state*)ZALLOC(1, sizeof(inflate_blocks_state));
    if (s == nullptr)
        return nullptr;
    s->hufts = (inflate_huft*)ZALLOC(sizeof(inflate_huft), MANY);
    if (s->hufts == nullptr)
    {
        ZFREE(s);
        return nullptr;
    }
    s->window = (Byte*)ZALLOC(1, w);
    if (s->window == nullptr)
    {
        ZFREE(s->hufts);
        ZFREE(s);
        return nullptr;
    }
    s->end = s->window + w;
    s->checkfn = c;
    s->mode = TYPE;
    inflate_blocks_reset(s, z, nullptr);
    return s;
}

// 0x0001fdd3
static int inflate_blocks(inflate_blocks_state* s, z_stream* z, int r)
{
    static const uInt border[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15}; // 0x3b3f78
    uInt t;
    uLong b;
    uInt k;
    const Byte* p;
    uInt n;
    Byte* q;
    uInt m;

    LOAD
    while (1)
        switch (s->mode)
        {
        case TYPE:
            NEEDBITS(3)
            t = (uInt)b & 7;
            s->last = t & 1;
            switch (t >> 1)
            {
            case 0:
                DUMPBITS(3)
                t = k & 7;
                DUMPBITS(t)
                s->mode = LENS;
                break;
            case 1:
            {
                uInt bl, bd;
                inflate_huft* tl;
                inflate_huft* td;
                inflate_trees_fixed(&bl, &bd, &tl, &td);
                s->sub.decode.codes = inflate_codes_new(bl, bd, tl, td);
                if (s->sub.decode.codes == nullptr)
                {
                    r = Z_MEM_ERROR;
                    LEAVE
                }
                DUMPBITS(3)
                s->mode = CODES;
                break;
            }
            case 2:
                DUMPBITS(3)
                s->mode = TABLE;
                break;
            case 3:
                DUMPBITS(3)
                s->mode = BADB;
                z->msg = "invalid block type";
                r = Z_DATA_ERROR;
                LEAVE
            }
            break;
        case LENS:
            NEEDBITS(32)
            if ((((~b) >> 16) & 0xffff) != (b & 0xffff))
            {
                s->mode = BADB;
                z->msg = "invalid stored block lengths";
                r = Z_DATA_ERROR;
                LEAVE
            }
            s->sub.left = (uInt)b & 0xffff;
            b = k = 0;
            s->mode = s->sub.left ? STORED : (s->last ? DRY : TYPE);
            break;
        case STORED:
            if (n == 0)
                LEAVE
            NEEDOUT
            t = s->sub.left;
            if (t > n)
                t = n;
            if (t > m)
                t = m;
            memcpy(q, p, t);
            p += t;
            n -= t;
            q += t;
            m -= t;
            if ((s->sub.left -= t) != 0)
                break;
            s->mode = s->last ? DRY : TYPE;
            break;
        case TABLE:
            NEEDBITS(14)
            s->sub.trees.table = t = (uInt)b & 0x3fff;
            if ((t & 0x1f) > 29 || ((t >> 5) & 0x1f) > 29)
            {
                s->mode = BADB;
                z->msg = "too many length or distance symbols";
                r = Z_DATA_ERROR;
                LEAVE
            }
            t = 258 + (t & 0x1f) + ((t >> 5) & 0x1f);
            if ((s->sub.trees.blens = (uInt*)ZALLOC(t, sizeof(uInt))) == nullptr)
            {
                r = Z_MEM_ERROR;
                LEAVE
            }
            DUMPBITS(14)
            s->sub.trees.index = 0;
            s->mode = BTREE;
            [[fallthrough]];
        case BTREE:
            while (s->sub.trees.index < 4 + (s->sub.trees.table >> 10))
            {
                NEEDBITS(3)
                s->sub.trees.blens[border[s->sub.trees.index++]] = (uInt)b & 7;
                DUMPBITS(3)
            }
            while (s->sub.trees.index < 19)
                s->sub.trees.blens[border[s->sub.trees.index++]] = 0;
            s->sub.trees.bb = 7;
            t = inflate_trees_bits(s->sub.trees.blens, &s->sub.trees.bb, &s->sub.trees.tb, s->hufts, z);
            if (t != Z_OK)
            {
                ZFREE(s->sub.trees.blens);
                r = t;
                if (r == Z_DATA_ERROR)
                    s->mode = BADB;
                LEAVE
            }
            s->sub.trees.index = 0;
            s->mode = DTREE;
            [[fallthrough]];
        case DTREE:
            while (t = s->sub.trees.table, s->sub.trees.index < 258 + (t & 0x1f) + ((t >> 5) & 0x1f))
            {
                inflate_huft* h;
                uInt i, j, c;
                t = s->sub.trees.bb;
                NEEDBITS(t)
                h = s->sub.trees.tb + ((uInt)b & inflate_mask[t]);
                t = h->bits;
                c = h->base;
                if (c < 16)
                {
                    DUMPBITS(t)
                    s->sub.trees.blens[s->sub.trees.index++] = c;
                }
                else
                {
                    i = c == 18 ? 7 : c - 14;
                    j = c == 18 ? 11 : 3;
                    NEEDBITS(t + i)
                    DUMPBITS(t)
                    j += (uInt)b & inflate_mask[i];
                    DUMPBITS(i)
                    i = s->sub.trees.index;
                    t = s->sub.trees.table;
                    if (i + j > 258 + (t & 0x1f) + ((t >> 5) & 0x1f) || (c == 16 && i < 1))
                    {
                        ZFREE(s->sub.trees.blens);
                        s->mode = BADB;
                        z->msg = "invalid bit length repeat";
                        r = Z_DATA_ERROR;
                        LEAVE
                    }
                    c = c == 16 ? s->sub.trees.blens[i - 1] : 0;
                    do
                    {
                        s->sub.trees.blens[i++] = c;
                    } while (--j);
                    s->sub.trees.index = i;
                }
            }
            s->sub.trees.tb = nullptr;
            {
                uInt bl = 9, bd = 6;
                inflate_huft* tl;
                inflate_huft* td;
                inflate_codes_state* c;
                t = s->sub.trees.table;
                t = inflate_trees_dynamic(257 + (t & 0x1f), 1 + ((t >> 5) & 0x1f), s->sub.trees.blens, &bl, &bd, &tl, &td, s->hufts, z);
                ZFREE(s->sub.trees.blens);
                if (t != Z_OK)
                {
                    if (t == (uInt)Z_DATA_ERROR)
                        s->mode = BADB;
                    r = t;
                    LEAVE
                }
                if ((c = inflate_codes_new(bl, bd, tl, td)) == nullptr)
                {
                    r = Z_MEM_ERROR;
                    LEAVE
                }
                s->sub.decode.codes = c;
            }
            s->mode = CODES;
            [[fallthrough]];
        case CODES:
            UPDATE
            if ((r = inflate_codes(s, z, r)) != Z_STREAM_END)
                return inflate_flush(s, z, r);
            r = Z_OK;
            inflate_codes_free(s->sub.decode.codes);
            LOAD
            if (!s->last)
            {
                s->mode = TYPE;
                break;
            }
            s->mode = DRY;
            [[fallthrough]];
        case DRY:
            FLUSH
            if (s->read != s->write)
                LEAVE
            s->mode = DONEB;
            [[fallthrough]];
        case DONEB:
            r = Z_STREAM_END;
            LEAVE
        case BADB:
            r = Z_DATA_ERROR;
            LEAVE
        default:
            r = Z_STREAM_ERROR;
            LEAVE
        }
}

// 0x00020527
static void inflate_blocks_free(inflate_blocks_state* s, z_stream* z)
{
    inflate_blocks_reset(s, z, nullptr);
    ZFREE(s->window);
    ZFREE(s->hufts);
    ZFREE(s);
}

// 0x0001e823
static int inflateReset(z_stream* z)
{
    inflate_internal* state = (inflate_internal*)z->state;
    if (state == nullptr)
        return Z_STREAM_ERROR;
    z->total_in = z->total_out = 0;
    z->msg = nullptr;
    state->mode = state->nowrap ? BLOCKS : METHOD;
    inflate_blocks_reset(state->blocks, z, nullptr);
    return Z_OK;
}

// 0x0001e85c
static int inflateEnd(z_stream* z)
{
    inflate_internal* state = (inflate_internal*)z->state;
    if (state == nullptr)
        return Z_STREAM_ERROR;
    if (state->blocks != nullptr)
        inflate_blocks_free(state->blocks, z);
    ZFREE(state);
    z->state = nullptr;
    return Z_OK;
}

// 0x0001e896
static int inflateInit2_(z_stream* z, int w, const char* version, int stream_size)
{
    inflate_internal* state;
    if (version == nullptr || version[0] != ZLIB_VERSION_STRING[0] || stream_size != (int)sizeof(z_stream))
        return Z_VERSION_ERROR;
    if (z == nullptr)
        return Z_STREAM_ERROR;
    z->msg = nullptr;
    state = (inflate_internal*)ZALLOC(1, sizeof(inflate_internal));
    if (state == nullptr)
        return Z_MEM_ERROR;
    z->state = (internal_state*)state;
    state->blocks = nullptr;
    state->nowrap = 0;
    if (w < 0)
    {
        w = -w;
        state->nowrap = 1;
    }
    if (w < 8 || w > 15)
    {
        inflateEnd(z);
        return Z_STREAM_ERROR;
    }
    state->wbits = (uInt)w;
    state->blocks = inflate_blocks_new(z, state->nowrap ? nullptr : adler32, (uInt)1 << w);
    if (state->blocks == nullptr)
    {
        inflateEnd(z);
        return Z_MEM_ERROR;
    }
    inflateReset(z);
    return Z_OK;
}

// 0x0001e97c
static int inflateInit_(z_stream* z, const char* version, int stream_size)
{
    return inflateInit2_(z, MAX_WBITS, version, stream_size);
}

#undef NEEDBYTE
#undef NEXTBYTE
#define NEEDBYTE { if (z->avail_in == 0) return r; r = f; }
#define NEXTBYTE (z->avail_in--, z->total_in++, *z->next_in++)

// 0x0001e98c
static int inflate(z_stream* z, int f)
{
    int r;
    uInt b;
    inflate_internal* st = (inflate_internal*)z->state;
    if (z == nullptr || st == nullptr || z->next_in == nullptr)
        return Z_STREAM_ERROR;
    f = f == Z_FINISH ? Z_BUF_ERROR : Z_OK;
    r = Z_BUF_ERROR;
    while (1)
        switch (st->mode)
        {
        case METHOD:
            NEEDBYTE
            if (((st->sub.method = NEXTBYTE) & 0xf) != Z_DEFLATED)
            {
                st->mode = BADI;
                z->msg = "unknown compression method";
                st->sub.marker = 5;
                break;
            }
            if ((st->sub.method >> 4) + 8 > st->wbits)
            {
                st->mode = BADI;
                z->msg = "invalid window size";
                st->sub.marker = 5;
                break;
            }
            st->mode = FLAG;
            [[fallthrough]];
        case FLAG:
            NEEDBYTE
            b = NEXTBYTE;
            if (((st->sub.method << 8) + b) % 31)
            {
                st->mode = BADI;
                z->msg = "incorrect header check";
                st->sub.marker = 5;
                break;
            }
            if (!(b & PRESET_DICT))
            {
                st->mode = BLOCKS;
                break;
            }
            st->mode = DICT4;
            [[fallthrough]];
        case DICT4:
            NEEDBYTE
            st->sub.check.need = (uLong)NEXTBYTE << 24;
            st->mode = DICT3;
            [[fallthrough]];
        case DICT3:
            NEEDBYTE
            st->sub.check.need += (uLong)NEXTBYTE << 16;
            st->mode = DICT2;
            [[fallthrough]];
        case DICT2:
            NEEDBYTE
            st->sub.check.need += (uLong)NEXTBYTE << 8;
            st->mode = DICT1;
            [[fallthrough]];
        case DICT1:
            NEEDBYTE
            st->sub.check.need += (uLong)NEXTBYTE;
            z->adler = st->sub.check.need;
            st->mode = DICT0;
            return Z_NEED_DICT;
        case DICT0:
            st->mode = BADI;
            z->msg = "need dictionary";
            st->sub.marker = 0;
            return Z_STREAM_ERROR;
        case BLOCKS:
            r = inflate_blocks(st->blocks, z, r);
            if (r == Z_DATA_ERROR)
            {
                st->mode = BADI;
                st->sub.marker = 0;
                break;
            }
            if (r == Z_OK)
                r = f;
            if (r != Z_STREAM_END)
                return r;
            r = f;
            inflate_blocks_reset(st->blocks, z, &st->sub.check.was);
            if (st->nowrap)
            {
                st->mode = DONEI;
                break;
            }
            st->mode = CHECK4;
            [[fallthrough]];
        case CHECK4:
            NEEDBYTE
            st->sub.check.need = (uLong)NEXTBYTE << 24;
            st->mode = CHECK3;
            [[fallthrough]];
        case CHECK3:
            NEEDBYTE
            st->sub.check.need += (uLong)NEXTBYTE << 16;
            st->mode = CHECK2;
            [[fallthrough]];
        case CHECK2:
            NEEDBYTE
            st->sub.check.need += (uLong)NEXTBYTE << 8;
            st->mode = CHECK1;
            [[fallthrough]];
        case CHECK1:
            NEEDBYTE
            st->sub.check.need += (uLong)NEXTBYTE;
            if (st->sub.check.was != st->sub.check.need)
            {
                st->mode = BADI;
                z->msg = "incorrect data check";
                st->sub.marker = 5;
                break;
            }
            st->mode = DONEI;
            [[fallthrough]];
        case DONEI:
            return Z_STREAM_END;
        case BADI:
            return Z_DATA_ERROR;
        default:
            return Z_STREAM_ERROR;
        }
}
} // namespace

// 0x0001e79a
INT ZlibCompress2(BYTE* Dest, DWORD* DestLen, const BYTE* Source, DWORD SourceLen, INT Level)
{
    z_stream Stream;
    INT Err;

    Stream.next_in = Source;
    Stream.avail_in = SourceLen;
    Stream.next_out = Dest;
    Stream.avail_out = *DestLen;
    Stream.state = nullptr;
    Stream.msg = nullptr;

    Err = deflateInit_(&Stream, Level, ZLIB_VERSION_STRING, (INT)sizeof(z_stream));
    if (Err != Z_OK)
        return Err;
    Err = deflate(&Stream, Z_FINISH);
    if (Err != Z_STREAM_END)
    {
        deflateEnd(&Stream);
        return Err == Z_OK ? Z_BUF_ERROR : Err;
    }
    *DestLen = Stream.total_out;
    return deflateEnd(&Stream);
}

// 0x0001e811
INT ZlibCompress(BYTE* Dest, DWORD* DestLen, const BYTE* Source, DWORD SourceLen)
{
    return ZlibCompress2(Dest, DestLen, Source, SourceLen, -1);
}

// 0x0001e72a
INT ZlibUncompress(BYTE* Dest, DWORD* DestLen, const BYTE* Source, DWORD SourceLen)
{
    z_stream Stream;
    INT Err;

    Stream.next_in = Source;
    Stream.avail_in = SourceLen;
    Stream.next_out = Dest;
    Stream.avail_out = *DestLen;
    Stream.state = nullptr;
    Stream.msg = nullptr;

    Err = inflateInit_(&Stream, ZLIB_VERSION_STRING, (INT)sizeof(z_stream));
    if (Err != Z_OK)
        return Err;
    Err = inflate(&Stream, Z_FINISH);
    if (Err != Z_STREAM_END)
    {
        inflateEnd(&Stream);
        return Err == Z_OK ? Z_BUF_ERROR : Err;
    }
    *DestLen = Stream.total_out;
    return inflateEnd(&Stream);
}
