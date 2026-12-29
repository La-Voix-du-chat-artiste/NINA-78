/* rv32_nbc.c — NINA-78 bytecode (.nbc) target-profile VM for RV32 (v0.10).
 *
 * Loads the same NBC1 container written by the host `NINA-78 compile
 * --bytecode`, validates all tables against the blob length and executes an
 * object/array/string/bytes/integer subset of the bytecode VM:
 *
 *   values   : nil, bool, int64, string, array, object (classes + ivars),
 *              bytes (fixed-length Byte buffer, Bytes.new)
 *   opcodes  : PUSH_INT/PUSH_STR/PUSH_NIL/TRUE/FALSE/SELF, LOAD/STORE_LOCAL,
 *              LOAD/STORE_IVAR, ADD (int + string concat), SUB/MUL/DIV/MOD
 *              (Ruby floor div/mod like checked.c), LT/LE/GT/GE/EQ/NE, NEG,
 *              NOT, JMP, JMP_IF_FALSE/JMP_IF_TRUE, BREAK/NEXT, POP, DUP,
 *              DUP2, INDEX, INDEX_SET (arrays, strings, bytes), ARRAY_LIT,
 *              NEW, SEND (user methods + builtins), DEF_CLASS/DEF_METHOD
 *              (skipped; metadata from tables), RETURN, HALT.
 *   builtins : puts/print (0..4 scalar/string args), to_s, ord,
 *              char_by_code, value_type, Bytes.new(n), read_file(path) over
 *              the embedded read-only file table (nbc_embedded_files,
 *              generated from assets/nxv), mach_port_* / mach_msg_* bound to
 *              the same src/mach.c adapter as the host, string
 *              length/size/split(sep)/to_i/to_s, array length/size/push/pop,
 *              bytes length/size, int to_s, `args()` (from
 *              rv32_nbc_set_args) and the seven headless GFX builtins:
 *              `gfx_open` (one in-memory RGBA8888/RGB565 session, at most
 *              640x480 pixels), `gfx_present` (validates like
 *              fn_gfx_present, full-frame presents only; RGBA8888 frames go
 *              through an Rv32Surface over the static nbc_gfx_out buffer:
 *              rv32_fill_rect clears the background and rv32_blit_rgba
 *              uploads the frame, then the output's RGB bytes are hashed
 *              into rv32_gfx_frame_hashes; RGB565 sessions are expanded and
 *              hashed directly), `gfx_poll` (always nil: no native input on
 *              the target profile), `gfx_now_ns`/`gfx_sleep_ns` (virtual
 *              monotonic clock advanced by sleeps), `gfx_close`, `gfx_error`
 *              (nil); `exit(code)` returns code -27; native surface
 *              operations `surface_fill_rgba`, `surface_rect_rgba`,
 *              `surface_fill_rgb565`,
 *              `surface_blit_rgba`, `surface_blit_rgb565`,
 *              `surface_raster_poly`, `surface_text_rgba`,
 *              `surface_text_rgb565`, `surface_text_cells_rgba` and
 *              `surface_text_cells_rgb565` (glyph blocks via rv32_fill_rect /
 *              rv32_fill_rgb565) calling the assembly kernels
 *              (rv32_fill_rect / rv32_fill_rgb565 / rv32_blit_rgba /
 *              rv32_blit_rgb565 / rv32_raster_poly); RGB565 presents clear
 *              the output with rv32_fill_rgb565 and upload with
 *              rv32_copy_rgb565.
 *   rejected : contracts/old/result opcodes, floats, decimals, hashes,
 *              blocks/SEND_BLOCK, actors, other builtins; heap/stack/
 *              call-depth/locals limits return negative codes.
 *
 * Storage is a fixed static bump heap (1 MiB) + object pool (256) reset on
 * each run; there is no GC (documented target-profile limitation). The VM
 * state is static (not on the 256 KiB target stack). The 200M-step budget
 * covers the bounded NeXS31 desktop render (56.2M steps, mostly the
 * per-pixel GFXSurface#fill_rect loop).
 */
#include "rv32.h"

/* Opcode numbers from src/codegen.h (SpOp). */
enum {
    OP_PUSH_INT = 0,
    OP_PUSH_STR = 1,
    OP_PUSH_NIL = 2,
    OP_PUSH_TRUE = 3,
    OP_PUSH_FALSE = 4,
    OP_PUSH_SELF = 5,
    OP_LOAD_LOCAL = 6,
    OP_STORE_LOCAL = 7,
    OP_LOAD_IVAR = 8,
    OP_STORE_IVAR = 9,
    OP_ADD = 10,
    OP_SUB = 11,
    OP_MUL = 12,
    OP_DIV = 13,
    OP_MOD = 14,
    OP_LT = 15,
    OP_LE = 16,
    OP_GT = 17,
    OP_GE = 18,
    OP_EQ = 19,
    OP_NE = 20,
    OP_NEG = 21,
    OP_NOT = 22,
    OP_JMP = 23,
    OP_JMP_IF_FALSE = 24,
    OP_JMP_IF_TRUE = 25,
    OP_RETURN = 26,
    OP_BREAK = 27,
    OP_NEXT = 28,
    OP_POP = 29,
    OP_DUP = 30,
    OP_DUP2 = 31,
    OP_INDEX_SET = 32,
    OP_NEW = 33,
    OP_SEND = 34,
    OP_SEND_BLOCK = 35,
    OP_INDEX = 36,
    OP_ARRAY_LIT = 37,
    OP_BLOCK_LIT = 38,
    OP_DEF_CLASS = 39,
    OP_DEF_METHOD = 40,
    OP_ACTOR_SPAWN = 41,
    OP_ACTOR_SEND = 42,
    OP_ACTOR_RECEIVE = 43,
    OP_ACTOR_DRAIN = 44,
    OP_HALT = 45
};

#define NBC_HEAP_SIZE (1024u * 1024u)
#define NBC_MAX_NAMES 1024u
#define NBC_MAX_CLASSES 64u
#define NBC_MAX_METHODS 512u
#define NBC_STACK_MAX 256u
#define NBC_LOCALS_MAX 40u
#define NBC_CALL_DEPTH 32u
#define NBC_OBJ_MAX 256u
#define NBC_IVAR_MAX 40u
#define NBC_ARG_MAX 18u
#define NBC_ARRAY_MAX 2048u
#define NBC_SURFACE_POLY_MAX 64u
#define NBC_MAX_STEPS 200000000u

enum { NT_NIL = 0, NT_BOOL, NT_INT, NT_STR, NT_ARR, NT_OBJ, NT_BYTES };

typedef struct NbcVal {
    uint8_t tag;
    int64_t i;        /* int / bool */
    const char *s;    /* string bytes (blob, heap or static literal) */
    uint32_t slen;
    void *ptr;        /* NbcArr * / NbcObj * */
} NbcVal;

typedef struct NbcArr {
    uint32_t len;
    uint32_t cap;
    NbcVal *items;
} NbcArr;

typedef struct NbcBytes {
    uint32_t len;
    uint8_t *data;
} NbcBytes;

typedef struct NbcIvar {
    uint32_t sym;
    NbcVal val;
} NbcIvar;

typedef struct NbcObj {
    int32_t class_idx; /* -1 = free slot */
    uint32_t ivar_count;
    uint32_t used;
    NbcIvar ivars[NBC_IVAR_MAX];
} NbcObj;

typedef struct NbcName {
    const char *p;
    uint32_t len;
} NbcName;

typedef struct NbcClass {
    uint32_t name;
    uint32_t super;
    uint32_t method_first;
    uint32_t method_count;
} NbcClass;

typedef struct NbcMethod {
    uint32_t name;
    uint32_t owner;
    uint32_t param_count;
    uint32_t local_count;
} NbcMethod;

typedef struct NbcVm {
    const uint8_t *blob;
    uint32_t blob_len;
    const uint8_t *code;
    uint32_t code_len;
    const uint8_t *method_pc;
    uint32_t method_pc_count;
    const uint8_t *str_const;
    uint32_t str_count;
    NbcName names[NBC_MAX_NAMES];
    uint32_t name_count;
    NbcClass classes[NBC_MAX_CLASSES];
    uint32_t class_count;
    NbcMethod methods[NBC_MAX_METHODS];
    uint32_t method_count;
    int32_t init_sym;
    NbcVal stack[NBC_STACK_MAX];
    uint32_t sp;
    uint32_t steps;
    uint32_t depth;
} NbcVm;

static uint8_t nbc_heap[NBC_HEAP_SIZE] __attribute__((aligned(4)));
static uint32_t nbc_heap_used;
static NbcObj nbc_objs[NBC_OBJ_MAX];
static NbcVm nbc_vm_state;

/* Target headless GFX session state (v0.8): one in-memory session, virtual
 * monotonic clock, an output Rv32Surface over nbc_gfx_out (RGBA8888,
 * presented through rv32_fill_rect + rv32_blit_rgba), and presented frames
 * hashed into rv32_gfx_frame_hashes. */
uint32_t rv32_gfx_frame_count;
uint32_t rv32_gfx_frame_hashes[RV32_GFX_MAX_FRAMES];
#define NBC_GFX_MAX_PIXELS (640u * 480u)
static uint8_t nbc_gfx_out[NBC_GFX_MAX_PIXELS * 4u]
    __attribute__((aligned(4)));
static Rv32Surface nbc_gfx_out_surface;
static uint32_t nbc_gfx_open;
static uint32_t nbc_gfx_w;
static uint32_t nbc_gfx_h;
static uint32_t nbc_gfx_format;
static uint64_t nbc_gfx_clock_ns;
static const char *const *nbc_arg_vec;
static uint32_t nbc_arg_count;

void rv32_nbc_set_args(const char *const *argv, uint32_t argc)
{
    nbc_arg_vec = argv;
    nbc_arg_count = argc;
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void *heap_alloc(uint32_t n)
{
    void *p;

    n = (n + 3u) & ~3u;
    if (nbc_heap_used + n > NBC_HEAP_SIZE) {
        return 0;
    }
    p = &nbc_heap[nbc_heap_used];
    nbc_heap_used += n;
    return p;
}

static NbcVal val_nil(void)
{
    NbcVal v;

    v.tag = NT_NIL;
    v.i = 0;
    v.s = 0;
    v.slen = 0;
    v.ptr = 0;
    return v;
}

static NbcVal val_bool(int b)
{
    NbcVal v = val_nil();

    v.tag = NT_BOOL;
    v.i = b ? 1 : 0;
    return v;
}

static NbcVal val_int(int64_t i)
{
    NbcVal v = val_nil();

    v.tag = NT_INT;
    v.i = i;
    return v;
}

static NbcVal val_str(const char *p, uint32_t len)
{
    NbcVal v = val_nil();

    v.tag = NT_STR;
    v.s = p;
    v.slen = len;
    return v;
}

static NbcVal val_arr(NbcArr *a)
{
    NbcVal v = val_nil();

    v.tag = NT_ARR;
    v.ptr = a;
    return v;
}

static NbcVal val_obj(NbcObj *o)
{
    NbcVal v = val_nil();

    v.tag = NT_OBJ;
    v.ptr = o;
    return v;
}

static NbcVal val_bytes(NbcBytes *b)
{
    NbcVal v = val_nil();

    v.tag = NT_BYTES;
    v.ptr = b;
    return v;
}

static NbcBytes *bytes_new(uint32_t len)
{
    NbcBytes *b = (NbcBytes *)heap_alloc((uint32_t)sizeof(NbcBytes));
    uint32_t i;

    if (b == 0) {
        return 0;
    }
    b->data = (uint8_t *)heap_alloc(len + 1u);
    if (b->data == 0) {
        return 0;
    }
    for (i = 0; i < len; i++) {
        b->data[i] = 0;
    }
    b->data[len] = 0;
    b->len = len;
    return b;
}

static int truthy(const NbcVal *v)
{
    if (v->tag == NT_NIL) {
        return 0;
    }
    if (v->tag == NT_BOOL && v->i == 0) {
        return 0;
    }
    return 1;
}

static int push(NbcVm *vm, NbcVal v)
{
    if (vm->sp >= NBC_STACK_MAX) {
        return -10;
    }
    vm->stack[vm->sp++] = v;
    return 0;
}

static int pop(NbcVm *vm, NbcVal *out)
{
    if (vm->sp == 0u) {
        return -10;
    }
    *out = vm->stack[--vm->sp];
    return 0;
}

static int name_is(const NbcVm *vm, uint32_t sym, const char *lit,
                   uint32_t litlen)
{
    if (sym >= vm->name_count) {
        return 0;
    }
    if (vm->names[sym].len != litlen) {
        return 0;
    }
    {
        uint32_t i;

        for (i = 0; i < litlen; i++) {
            if (vm->names[sym].p[i] != lit[i]) {
                return 0;
            }
        }
    }
    return 1;
}

static NbcArr *arr_new(uint32_t cap)
{
    NbcArr *a = (NbcArr *)heap_alloc((uint32_t)sizeof(NbcArr));

    if (a == 0) {
        return 0;
    }
    if (cap < 4u) {
        cap = 4u;
    }
    if (cap > NBC_ARRAY_MAX) {
        cap = NBC_ARRAY_MAX;
    }
    a->items = (NbcVal *)heap_alloc(cap * (uint32_t)sizeof(NbcVal));
    if (a->items == 0) {
        return 0;
    }
    a->len = 0;
    a->cap = cap;
    return a;
}

static int arr_push(NbcArr *a, NbcVal v)
{
    if (a->len >= a->cap) {
        uint32_t ncap;
        NbcVal *ni;
        uint32_t i;

        if (a->cap >= NBC_ARRAY_MAX) {
            return -16;
        }
        ncap = a->cap * 2u;
        if (ncap > NBC_ARRAY_MAX) {
            ncap = NBC_ARRAY_MAX;
        }
        ni = (NbcVal *)heap_alloc(ncap * (uint32_t)sizeof(NbcVal));
        if (ni == 0) {
            return -16;
        }
        for (i = 0; i < a->len; i++) {
            ni[i] = a->items[i];
        }
        a->items = ni;
        a->cap = ncap;
    }
    a->items[a->len++] = v;
    return 0;
}

static NbcObj *obj_new(void)
{
    uint32_t i;

    for (i = 0; i < NBC_OBJ_MAX; i++) {
        if (nbc_objs[i].class_idx < 0) {
            nbc_objs[i].class_idx = 0;
            nbc_objs[i].ivar_count = 0;
            nbc_objs[i].used = 1;
            return &nbc_objs[i];
        }
    }
    return 0;
}

static NbcIvar *obj_ivar(NbcObj *o, uint32_t sym, int create)
{
    uint32_t i;

    for (i = 0; i < o->ivar_count; i++) {
        if (o->ivars[i].sym == sym) {
            return &o->ivars[i];
        }
    }
    if (!create || o->ivar_count >= NBC_IVAR_MAX) {
        return 0;
    }
    o->ivars[o->ivar_count].sym = sym;
    o->ivars[o->ivar_count].val = val_nil();
    return &o->ivars[o->ivar_count++];
}

static int32_t find_method(const NbcVm *vm, int32_t class_idx, uint32_t sym)
{
    int32_t c = class_idx;
    uint32_t guard = 0;

    while (c >= 0 && (uint32_t)c < vm->class_count &&
           guard <= vm->class_count) {
        const NbcClass *cl = &vm->classes[(uint32_t)c];
        uint32_t m;

        for (m = 0; m < cl->method_count; m++) {
            uint32_t idx = cl->method_first + m;

            if (idx < vm->method_count && vm->methods[idx].name == sym) {
                return (int32_t)idx;
            }
        }
        if (cl->super == 0xFFFFFFFFu) {
            break;
        }
        c = (int32_t)cl->super;
        guard++;
    }
    return -1;
}

static int vm_exec(NbcVm *vm, uint32_t start_pc, int stop_at_return,
                   NbcVal self, uint32_t nlocals, const NbcVal *args,
                   uint32_t argc, NbcVal *ret);

static int call_method(NbcVm *vm, int32_t midx, NbcVal self,
                       const NbcVal *args, uint32_t argc, NbcVal *out)
{
    const NbcMethod *mi;
    uint32_t body_pc;
    int rc;

    if (midx < 0 || (uint32_t)midx >= vm->method_count) {
        return -17;
    }
    mi = &vm->methods[(uint32_t)midx];
    if (argc != mi->param_count) {
        return -18;
    }
    if ((uint32_t)midx >= vm->method_pc_count) {
        return -17;
    }
    body_pc = rd32(vm->method_pc + (size_t)midx * 4u);
    if (body_pc == 0xFFFFFFFFu) {
        return -17;
    }
    if (mi->param_count + mi->local_count > NBC_LOCALS_MAX) {
        return -19;
    }
    if (vm->depth >= NBC_CALL_DEPTH) {
        return -20;
    }
    vm->depth++;
    rc = vm_exec(vm, body_pc, 1, self, mi->param_count + mi->local_count,
                 args, argc, out);
    vm->depth--;
    return rc;
}

static NbcVal heap_string(const char *src, uint32_t len)
{
    char *p = (char *)heap_alloc(len + 1u);
    uint32_t i;

    if (p == 0) {
        return val_nil();
    }
    for (i = 0; i < len; i++) {
        p[i] = src[i];
    }
    p[len] = '\0';
    return val_str(p, len);
}

static NbcVal int_to_str(int64_t v)
{
    char buf[24];
    uint32_t n = 0;
    uint64_t mag;
    int neg = 0;
    char out[24];
    uint32_t i;

    if (v < 0) {
        neg = 1;
        mag = (uint64_t)(-(v + 1)) + 1u;
    } else {
        mag = (uint64_t)v;
    }
    if (mag == 0u) {
        buf[n++] = '0';
    }
    while (mag > 0u && n < 20u) {
        buf[n++] = (char)('0' + (int)(mag % 10u));
        mag /= 10u;
    }
    if (neg) {
        buf[n++] = '-';
    }
    for (i = 0; i < n; i++) {
        out[i] = buf[n - 1u - i];
    }
    return heap_string(out, n);
}

static int print_val(NbcVal v)
{
    uint32_t i;

    if (v.tag == NT_STR) {
        for (i = 0; i < v.slen; i++) {
            rv32_putc(v.s[i]);
        }
        return 0;
    }
    if (v.tag == NT_INT) {
        rv32_put_i64(v.i);
        return 0;
    }
    if (v.tag == NT_BOOL) {
        rv32_puts(v.i ? "true" : "false");
        return 0;
    }
    if (v.tag == NT_NIL) {
        return 0;
    }
    return -14;
}

static int str_eq(NbcVal a, NbcVal b)
{
    uint32_t i;

    if (a.slen != b.slen) {
        return 0;
    }
    for (i = 0; i < a.slen; i++) {
        if (a.s[i] != b.s[i]) {
            return 0;
        }
    }
    return 1;
}

static int val_eq(NbcVal a, NbcVal b)
{
    if (a.tag != b.tag) {
        return 0;
    }
    if (a.tag == NT_NIL) {
        return 1;
    }
    if (a.tag == NT_BOOL || a.tag == NT_INT) {
        return a.i == b.i;
    }
    if (a.tag == NT_STR) {
        return str_eq(a, b);
    }
    return a.ptr == b.ptr; /* arrays/objects compare by identity */
}

static int str_to_i(NbcVal str, int64_t *out)
{
    uint32_t i = 0;
    int neg = 0;
    uint64_t v = 0;
    int any = 0;

    while (i < str.slen &&
           (str.s[i] == ' ' || str.s[i] == '\t' || str.s[i] == '\n' ||
            str.s[i] == '\r')) {
        i++;
    }
    if (i < str.slen && (str.s[i] == '-' || str.s[i] == '+')) {
        if (str.s[i] == '-') {
            neg = 1;
        }
        i++;
    }
    while (i < str.slen && str.s[i] >= '0' && str.s[i] <= '9') {
        v = v * 10u + (uint64_t)(str.s[i] - '0');
        any = 1;
        i++;
    }
    if (!any) {
        *out = 0;
        return 0;
    }
    *out = neg ? -(int64_t)v : (int64_t)v;
    return 0;
}

static int str_split(NbcVal hay, NbcVal sep, NbcVal *out)
{
    NbcArr *a;
    uint32_t pos = 0;
    uint32_t i;

    if (sep.slen == 0u) {
        return -14;
    }
    a = arr_new(4);
    if (a == 0) {
        return -16;
    }
    if (hay.slen == 0u) {
        *out = val_arr(a);
        return 0;
    }
    for (;;) {
        uint32_t hit = hay.slen + 1u;
        uint32_t k;

        for (k = pos; k + sep.slen <= hay.slen; k++) {
            uint32_t m = 0;

            while (m < sep.slen && hay.s[k + m] == sep.s[m]) {
                m++;
            }
            if (m == sep.slen) {
                hit = k;
                break;
            }
        }
        if (hit > hay.slen) {
            break;
        }
        if (arr_push(a, val_str(hay.s + pos, hit - pos)) != 0) {
            return -16;
        }
        pos = hit + sep.slen;
    }
    if (arr_push(a, val_str(hay.s + pos, hay.slen - pos)) != 0) {
        return -16;
    }
    *out = val_arr(a);
    (void)i;
    return 0;
}

static int read_embedded(NbcVal path, NbcVal *out)
{
    uint32_t f;

    for (f = 0; f < nbc_embedded_file_count; f++) {
        const char *p = nbc_embedded_files[f].path;
        uint32_t n = 0;
        uint32_t k;

        while (p[n] != '\0') {
            n++;
        }
        if (n != path.slen) {
            continue;
        }
        for (k = 0; k < n; k++) {
            if (p[k] != path.s[k]) {
                break;
            }
        }
        if (k == n) {
            *out = val_str((const char *)nbc_embedded_files[f].data,
                           nbc_embedded_files[f].len);
            return 0;
        }
    }
    return -25;
}

static uint32_t fnv_bytes(uint32_t h, const uint8_t *p, uint32_t n)
{
    uint32_t i;

    for (i = 0; i < n; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static uint32_t gfx_hash_rgba(const uint8_t *data, uint32_t pitch,
                              uint32_t w, uint32_t h)
{
    uint32_t hash = 2166136261u;
    uint32_t y, x;

    for (y = 0; y < h; y++) {
        const uint8_t *row = data + (size_t)y * (size_t)pitch;

        for (x = 0; x < w; x++) {
            hash = fnv_bytes(hash, row + x * 4u, 3u);
        }
    }
    return hash;
}

static uint32_t gfx_hash_rgb565(const uint8_t *data, uint32_t pitch,
                                uint32_t w, uint32_t h)
{
    uint32_t hash = 2166136261u;
    uint32_t y, x;

    for (y = 0; y < h; y++) {
        const uint8_t *row = data + (size_t)y * (size_t)pitch;

        for (x = 0; x < w; x++) {
            uint32_t value = (uint32_t)row[x * 2u] |
                             ((uint32_t)row[x * 2u + 1u] << 8);
            uint32_t r5 = (value / 2048u) & 0x1fu;
            uint32_t g6 = (value / 32u) & 0x3fu;
            uint32_t b5 = value & 0x1fu;
            uint8_t rgb[3];

            rgb[0] = (uint8_t)((r5 * 255u) / 31u);
            rgb[1] = (uint8_t)((g6 * 255u) / 63u);
            rgb[2] = (uint8_t)((b5 * 255u) / 31u);
            hash = fnv_bytes(hash, rgb, 3u);
        }
    }
    return hash;
}

static void gfx_out_surface_init(uint32_t w, uint32_t h, uint32_t bpp)
{
    nbc_gfx_out_surface.pixels = nbc_gfx_out;
    nbc_gfx_out_surface.pitch = (int32_t)(w * bpp);
    nbc_gfx_out_surface.width = (int32_t)w;
    nbc_gfx_out_surface.height = (int32_t)h;
    nbc_gfx_out_surface.clip_x = 0;
    nbc_gfx_out_surface.clip_y = 0;
    nbc_gfx_out_surface.clip_w = (int32_t)w;
    nbc_gfx_out_surface.clip_h = (int32_t)h;
}

static int gfx_present_target(const NbcVal *args, uint32_t argc, NbcVal *out)
{
    NbcBytes *b;
    int64_t pitch, px, py, w, h;
    uint32_t bpp;
    uint32_t hash;
    const uint8_t *data;

    if (argc != 11u) {
        return -14;
    }
    if (!nbc_gfx_open || args[0].tag != NT_INT || args[1].tag != NT_BYTES ||
        args[2].tag != NT_INT || args[3].tag != NT_INT ||
        args[4].tag != NT_INT || args[5].tag != NT_INT ||
        args[6].tag != NT_INT || args[7].tag != NT_INT ||
        args[8].tag != NT_INT || args[9].tag != NT_INT ||
        args[10].tag != NT_INT) {
        return -14;
    }
    if (args[1].ptr == 0) {
        return -14;
    }
    b = (NbcBytes *)args[1].ptr;
    pitch = args[2].i;
    px = args[3].i;
    py = args[4].i;
    w = args[5].i;
    h = args[6].i;
    /* Same argument checks as fn_gfx_present: positive non-empty destination
     * inside the session's frozen geometry, pitch/bytes large enough for
     * the whole source surface, RGBA background bytes in range. */
    if (px < 0 || py < 0 || w <= 0 || h <= 0 ||
        px + w > (int64_t)nbc_gfx_w || py + h > (int64_t)nbc_gfx_h ||
        args[7].i < 0 || args[7].i > 255 ||
        args[8].i < 0 || args[8].i > 255 ||
        args[9].i < 0 || args[9].i > 255 ||
        args[10].i < 0 || args[10].i > 255) {
        return -26;
    }
    bpp = (nbc_gfx_format == 1u) ? 2u : 4u;
    if (pitch < (int64_t)nbc_gfx_w * (int64_t)bpp ||
        (uint64_t)pitch * (uint64_t)nbc_gfx_h > (uint64_t)b->len ||
        b->data == 0) {
        return -26;
    }
    data = b->data;
    /* Target profile: no native resize path, so the output geometry equals
     * the session geometry and only full-frame presents are accepted. */
    if (px != 0 || py != 0 || w != (int64_t)nbc_gfx_w ||
        h != (int64_t)nbc_gfx_h) {
        return -26;
    }
    if (nbc_gfx_format == 2u) {
        Rv32Bitmap bmp;

        /* RGBA8888 frame -> Rv32Surface path: clear the output with the
         * background via rv32_fill_rect, upload the frame via
         * rv32_blit_rgba (source-over; tight source pitch is required because
         * Rv32Bitmap has no stride field), then hash the output RGB bytes. */
        if (pitch != (int64_t)nbc_gfx_w * 4) {
            return -26;
        }
        bmp.pixels = data;
        bmp.width = (int32_t)nbc_gfx_w;
        bmp.height = (int32_t)nbc_gfx_h;
        gfx_out_surface_init(nbc_gfx_w, nbc_gfx_h, 4u);
        rv32_fill_rect(&nbc_gfx_out_surface, 0, 0, (int32_t)nbc_gfx_w,
                       (int32_t)nbc_gfx_h,
                       RV32_RGBA((uint32_t)args[7].i, (uint32_t)args[8].i,
                                 (uint32_t)args[9].i, (uint32_t)args[10].i));
        rv32_blit_rgba(&nbc_gfx_out_surface, &bmp, 0, 0, 1);
        hash = gfx_hash_rgba(nbc_gfx_out, nbc_gfx_w * 4u, nbc_gfx_w,
                             nbc_gfx_h);
    } else {
        /* RGB565 session: NINA Bytes hold packed RGB565 pixels. Clear the
         * RGB565 output with rv32_fill_rgb565 (background packed r5/g6/b5),
         * upload the full frame with rv32_copy_rgb565, then hash the output
         * expanded to RGB like the host PPM dump. */
        uint32_t bg = (((uint32_t)args[7].i >> 3) << 11) |
                      (((uint32_t)args[8].i >> 2) << 5) |
                      ((uint32_t)args[9].i >> 3);

        gfx_out_surface_init(nbc_gfx_w, nbc_gfx_h, 2u);
        rv32_fill_rgb565(&nbc_gfx_out_surface, 0, 0, (int32_t)nbc_gfx_w,
                         (int32_t)nbc_gfx_h, bg);
        rv32_copy_rgb565(&nbc_gfx_out_surface, data, (int32_t)pitch, 0, 0,
                         (int32_t)nbc_gfx_w, (int32_t)nbc_gfx_h);
        hash = gfx_hash_rgb565(nbc_gfx_out, nbc_gfx_w * 2u, nbc_gfx_w,
                               nbc_gfx_h);
    }
    if (rv32_gfx_frame_count < RV32_GFX_MAX_FRAMES) {
        rv32_gfx_frame_hashes[rv32_gfx_frame_count] = hash;
    }
    rv32_gfx_frame_count++;
    *out = val_bool(1);
    return 0;
}

/* NeXS31 v0.9 native surface operations: NINA builtins surface_fill_rgba,
 * surface_blit_rgba, surface_blit_rgb565 and surface_raster_poly bound to the
 * RV32 kernels (rv32_ref_* macro aliases on the host reference build). The
 * argument checks mirror src/surface.c so both sides return the same bool
 * for the same inputs. */
static int surface_i32(const NbcVal *args, uint32_t idx, int32_t *out)
{
    if (args[idx].tag != NT_INT || args[idx].i < -2147483648LL ||
        args[idx].i > 2147483647LL) {
        return -14;
    }
    *out = (int32_t)args[idx].i;
    return 0;
}

static int surface_byte(const NbcVal *args, uint32_t idx, int32_t *out)
{
    if (args[idx].tag != NT_INT || args[idx].i < 0 || args[idx].i > 255) {
        return -14;
    }
    *out = (int32_t)args[idx].i;
    return 0;
}

static int surface_fill_builtin(const NbcVal *args, uint32_t argc, NbcVal *out)
{
    NbcBytes *b;
    int32_t stride, width, height, x, y, w, h, r, g, bcol, a;
    Rv32Surface surf;

    if (argc != 12u || args[0].tag != NT_BYTES || args[0].ptr == 0) {
        return -14;
    }
    b = (NbcBytes *)args[0].ptr;
    if (surface_i32(args, 1u, &stride) != 0 ||
        surface_i32(args, 2u, &width) != 0 ||
        surface_i32(args, 3u, &height) != 0 ||
        surface_i32(args, 4u, &x) != 0 ||
        surface_i32(args, 5u, &y) != 0 ||
        surface_i32(args, 6u, &w) != 0 ||
        surface_i32(args, 7u, &h) != 0 ||
        surface_byte(args, 8u, &r) != 0 ||
        surface_byte(args, 9u, &g) != 0 ||
        surface_byte(args, 10u, &bcol) != 0 ||
        surface_byte(args, 11u, &a) != 0) {
        return -14;
    }
    if (b->data == 0 || width <= 0 || height <= 0 ||
        (int64_t)stride < (int64_t)width * 4 || x < 0 || y < 0 || w < 0 ||
        h < 0 || (int64_t)x + (int64_t)w > (int64_t)width ||
        (int64_t)y + (int64_t)h > (int64_t)height ||
        (uint64_t)stride * (uint64_t)height > (uint64_t)b->len) {
        *out = val_bool(0);
        return 0;
    }
    surf.pixels = b->data;
    surf.pitch = stride;
    surf.width = width;
    surf.height = height;
    surf.clip_x = 0;
    surf.clip_y = 0;
    surf.clip_w = width;
    surf.clip_h = height;
    rv32_fill_rect(&surf, x, y, w, h, RV32_RGBA(r, g, bcol, a));
    *out = val_bool(1);
    return 0;
}

static int surface_fill565_builtin(const NbcVal *args, uint32_t argc,
                                   NbcVal *out)
{
    NbcBytes *b;
    int32_t stride, width, height, x, y, w, h, r, g, bcol, a;
    uint32_t pixel;
    Rv32Surface surf;

    if (argc != 12u || args[0].tag != NT_BYTES || args[0].ptr == 0) {
        return -14;
    }
    b = (NbcBytes *)args[0].ptr;
    if (surface_i32(args, 1u, &stride) != 0 ||
        surface_i32(args, 2u, &width) != 0 ||
        surface_i32(args, 3u, &height) != 0 ||
        surface_i32(args, 4u, &x) != 0 ||
        surface_i32(args, 5u, &y) != 0 ||
        surface_i32(args, 6u, &w) != 0 ||
        surface_i32(args, 7u, &h) != 0 ||
        surface_byte(args, 8u, &r) != 0 ||
        surface_byte(args, 9u, &g) != 0 ||
        surface_byte(args, 10u, &bcol) != 0 ||
        surface_byte(args, 11u, &a) != 0) {
        return -14;
    }
    (void)a;
    if (b->data == 0 || width <= 0 || height <= 0 ||
        (int64_t)stride < (int64_t)width * 2 || x < 0 || y < 0 || w < 0 ||
        h < 0 || (int64_t)x + (int64_t)w > (int64_t)width ||
        (int64_t)y + (int64_t)h > (int64_t)height ||
        (uint64_t)stride * (uint64_t)height > (uint64_t)b->len) {
        *out = val_bool(0);
        return 0;
    }
    surf.pixels = b->data;
    surf.pitch = stride;
    surf.width = width;
    surf.height = height;
    surf.clip_x = 0;
    surf.clip_y = 0;
    surf.clip_w = width;
    surf.clip_h = height;
    pixel = ((uint32_t)r >> 3) << 11 | ((uint32_t)g >> 2) << 5 |
            ((uint32_t)bcol >> 3);
    rv32_fill_rgb565(&surf, x, y, w, h, pixel);
    *out = val_bool(1);
    return 0;
}

static int surface_text_cells_builtin(const NbcVal *args, uint32_t argc,
                                      NbcVal *out, int rgb565)
{
    NbcBytes *b;
    int32_t stride, width, height, x, y, cell_w, cell_h, r, g, bcol, a;
    uint32_t pixel;
    Rv32Surface surf;
    uint32_t i;

    if (argc != 14u || args[0].tag != NT_BYTES || args[0].ptr == 0 ||
        args[6].tag != NT_STR || args[7].tag != NT_STR) {
        return -14;
    }
    b = (NbcBytes *)args[0].ptr;
    if (surface_i32(args, 1u, &stride) != 0 ||
        surface_i32(args, 2u, &width) != 0 ||
        surface_i32(args, 3u, &height) != 0 ||
        surface_i32(args, 4u, &x) != 0 ||
        surface_i32(args, 5u, &y) != 0 ||
        surface_i32(args, 8u, &cell_w) != 0 ||
        surface_i32(args, 9u, &cell_h) != 0 ||
        surface_byte(args, 10u, &r) != 0 ||
        surface_byte(args, 11u, &g) != 0 ||
        surface_byte(args, 12u, &bcol) != 0 ||
        surface_byte(args, 13u, &a) != 0) {
        return -14;
    }
    if (args[7].s == 0 || args[7].slen < 665u ||
        (args[6].s == 0 && args[6].slen > 0)) {
        return -14;
    }
    if (b->data == 0 || width <= 0 || height <= 0 || cell_w <= 0 ||
        cell_h <= 0 || (int64_t)stride < (int64_t)width * (rgb565 ? 2 : 4) ||
        (uint64_t)stride * (uint64_t)height > (uint64_t)b->len) {
        *out = val_bool(0);
        return 0;
    }
    surf.pixels = b->data;
    surf.pitch = stride;
    surf.width = width;
    surf.height = height;
    surf.clip_x = 0;
    surf.clip_y = 0;
    surf.clip_w = width;
    surf.clip_h = height;
    pixel = ((uint32_t)r >> 3) << 11 | ((uint32_t)g >> 2) << 5 |
            ((uint32_t)bcol >> 3);
    for (i = 0; i < args[6].slen; i++) {
        int code = (int)(unsigned char)args[6].s[i];
        int base;
        int row;

        if (code < 32 || code > 126) {
            continue;
        }
        base = (code - 32) * 7;
        for (row = 0; row < 7; row++) {
            int mask = (int)(unsigned char)args[7].s[base + row] - 48;
            int col;

            for (col = 0; col < 5; col++) {
                int64_t px, py;

                if ((mask / (16 >> col)) % 2 != 1) {
                    continue;
                }
                px = (int64_t)x + (int64_t)i * cell_w +
                     ((int64_t)col * cell_w) / 5;
                py = (int64_t)y + ((int64_t)row * cell_h) / 7;
                if (px < 0 || px >= width || py < 0 || py >= height) {
                    continue;
                }
                if (rgb565) {
                    rv32_fill_rgb565(&surf, (int32_t)px, (int32_t)py, 1, 1,
                                     pixel);
                } else {
                    rv32_fill_rect(&surf, (int32_t)px, (int32_t)py, 1, 1,
                                   RV32_RGBA(r, g, bcol, a));
                }
            }
        }
    }
    *out = val_bool(1);
    return 0;
}

static int surface_rect_builtin(const NbcVal *args, uint32_t argc,
                                NbcVal *out)
{
    NbcBytes *b;
    int32_t stride, width, height, x, y, w, h, r, g, bcol, a;
    Rv32Surface surf;

    if (argc != 12u || args[0].tag != NT_BYTES || args[0].ptr == 0) {
        return -14;
    }
    b = (NbcBytes *)args[0].ptr;
    if (surface_i32(args, 1u, &stride) != 0 ||
        surface_i32(args, 2u, &width) != 0 ||
        surface_i32(args, 3u, &height) != 0 ||
        surface_i32(args, 4u, &x) != 0 ||
        surface_i32(args, 5u, &y) != 0 ||
        surface_i32(args, 6u, &w) != 0 ||
        surface_i32(args, 7u, &h) != 0 ||
        surface_byte(args, 8u, &r) != 0 ||
        surface_byte(args, 9u, &g) != 0 ||
        surface_byte(args, 10u, &bcol) != 0 ||
        surface_byte(args, 11u, &a) != 0) {
        return -14;
    }
    if (b->data == 0 || width <= 0 || height <= 0 ||
        (int64_t)stride < (int64_t)width * 4 ||
        (uint64_t)stride * (uint64_t)height > (uint64_t)b->len) {
        *out = val_bool(0);
        return 0;
    }
    surf.pixels = b->data;
    surf.pitch = stride;
    surf.width = width;
    surf.height = height;
    surf.clip_x = 0;
    surf.clip_y = 0;
    surf.clip_w = width;
    surf.clip_h = height;
    rv32_fill_rect_blend(&surf, x, y, w, h, RV32_RGBA(r, g, bcol, a));
    *out = val_bool(1);
    return 0;
}

static int surface_text_builtin(const NbcVal *args, uint32_t argc,
                                NbcVal *out, int rgb565)
{
    NbcBytes *b;
    int32_t stride, width, height, clip_x, clip_y, clip_w, clip_h;
    int32_t x, y, scale, r, g, bcol, a;
    uint32_t pixel;
    Rv32Surface surf;
    uint32_t i;

    if (argc != 17u || args[0].tag != NT_BYTES || args[0].ptr == 0 ||
        args[10].tag != NT_STR || args[11].tag != NT_STR) {
        return -14;
    }
    b = (NbcBytes *)args[0].ptr;
    if (surface_i32(args, 1u, &stride) != 0 ||
        surface_i32(args, 2u, &width) != 0 ||
        surface_i32(args, 3u, &height) != 0 ||
        surface_i32(args, 4u, &clip_x) != 0 ||
        surface_i32(args, 5u, &clip_y) != 0 ||
        surface_i32(args, 6u, &clip_w) != 0 ||
        surface_i32(args, 7u, &clip_h) != 0 ||
        surface_i32(args, 8u, &x) != 0 ||
        surface_i32(args, 9u, &y) != 0 ||
        surface_i32(args, 12u, &scale) != 0 ||
        surface_byte(args, 13u, &r) != 0 ||
        surface_byte(args, 14u, &g) != 0 ||
        surface_byte(args, 15u, &bcol) != 0 ||
        surface_byte(args, 16u, &a) != 0) {
        return -14;
    }
    if (args[11].s == 0 || args[11].slen < 665u ||
        (args[10].s == 0 && args[10].slen > 0)) {
        return -14;
    }
    if (b->data == 0 || width <= 0 || height <= 0 || scale <= 0 ||
        (int64_t)stride < (int64_t)width * (rgb565 ? 2 : 4) ||
        (uint64_t)stride * (uint64_t)height > (uint64_t)b->len) {
        *out = val_bool(0);
        return 0;
    }
    if (clip_w <= 0 || clip_h <= 0) {
        *out = val_bool(1);
        return 0;
    }
    surf.pixels = b->data;
    surf.pitch = stride;
    surf.width = width;
    surf.height = height;
    surf.clip_x = 0;
    surf.clip_y = 0;
    surf.clip_w = width;
    surf.clip_h = height;
    pixel = ((uint32_t)r >> 3) << 11 | ((uint32_t)g >> 2) << 5 |
            ((uint32_t)bcol >> 3);
    for (i = 0; i < args[10].slen; i++) {
        int code = (int)(unsigned char)args[10].s[i];
        int base;
        int row;

        if (code < 32 || code > 126) {
            continue;
        }
        base = (code - 32) * 7;
        for (row = 0; row < 7; row++) {
            int mask = (int)(unsigned char)args[11].s[base + row] - 48;
            int col;

            for (col = 0; col < 5; col++) {
                int64_t px, py, x0, y0, x1, y1;

                if ((mask / (16 >> col)) % 2 != 1) {
                    continue;
                }
                px = (int64_t)x + (int64_t)i * 6 * scale + col * scale;
                py = (int64_t)y + (int64_t)row * scale;
                x0 = px;
                y0 = py;
                x1 = px + scale;
                y1 = py + scale;
                if (x0 < clip_x) {
                    x0 = clip_x;
                }
                if (x0 < 0) {
                    x0 = 0;
                }
                if (x1 > (int64_t)clip_x + clip_w) {
                    x1 = (int64_t)clip_x + clip_w;
                }
                if (x1 > width) {
                    x1 = width;
                }
                if (y0 < clip_y) {
                    y0 = clip_y;
                }
                if (y0 < 0) {
                    y0 = 0;
                }
                if (y1 > (int64_t)clip_y + clip_h) {
                    y1 = (int64_t)clip_y + clip_h;
                }
                if (y1 > height) {
                    y1 = height;
                }
                if (x1 <= x0 || y1 <= y0) {
                    continue;
                }
                if (rgb565) {
                    rv32_fill_rgb565(&surf, (int32_t)x0, (int32_t)y0,
                                     (int32_t)(x1 - x0), (int32_t)(y1 - y0),
                                     pixel);
                } else {
                    rv32_fill_rect(&surf, (int32_t)x0, (int32_t)y0,
                                   (int32_t)(x1 - x0), (int32_t)(y1 - y0),
                                   RV32_RGBA(r, g, bcol, a));
                }
            }
        }
    }
    *out = val_bool(1);
    return 0;
}

static int surface_blit_builtin(const NbcVal *args, uint32_t argc,
                                NbcVal *out, int rgb565)
{
    NbcBytes *dst;
    NbcBytes *src;
    int32_t stride, dw, dh, cx, cy, cw, ch, sw, sh, x, y, scale;
    Rv32Surface surf;
    Rv32Bitmap bmp;

    if (argc != 14u || args[0].tag != NT_BYTES || args[0].ptr == 0 ||
        args[8].tag != NT_BYTES || args[8].ptr == 0) {
        return -14;
    }
    dst = (NbcBytes *)args[0].ptr;
    src = (NbcBytes *)args[8].ptr;
    if (surface_i32(args, 1u, &stride) != 0 ||
        surface_i32(args, 2u, &dw) != 0 ||
        surface_i32(args, 3u, &dh) != 0 ||
        surface_i32(args, 4u, &cx) != 0 ||
        surface_i32(args, 5u, &cy) != 0 ||
        surface_i32(args, 6u, &cw) != 0 ||
        surface_i32(args, 7u, &ch) != 0 ||
        surface_i32(args, 9u, &sw) != 0 ||
        surface_i32(args, 10u, &sh) != 0 ||
        surface_i32(args, 11u, &x) != 0 ||
        surface_i32(args, 12u, &y) != 0 ||
        surface_i32(args, 13u, &scale) != 0) {
        return -14;
    }
    if (dst->data == 0 || dw <= 0 || dh <= 0 || scale <= 0 ||
        (int64_t)stride < (int64_t)dw * (rgb565 ? 2 : 4) ||
        (uint64_t)stride * (uint64_t)dh > (uint64_t)dst->len ||
        (int64_t)sw * (int64_t)scale > 2147483647LL ||
        (int64_t)sh * (int64_t)scale > 2147483647LL ||
        (int64_t)cx + (int64_t)cw > 2147483647LL ||
        (int64_t)cy + (int64_t)ch > 2147483647LL) {
        *out = val_bool(0);
        return 0;
    }
    if (cw <= 0 || ch <= 0 || sw <= 0 || sh <= 0) {
        *out = val_bool(1);
        return 0;
    }
    if (src->data == 0 ||
        (uint64_t)sw * (uint64_t)sh * 4u > (uint64_t)src->len) {
        *out = val_bool(0);
        return 0;
    }
    surf.pixels = dst->data;
    surf.pitch = stride;
    surf.width = dw;
    surf.height = dh;
    surf.clip_x = cx;
    surf.clip_y = cy;
    surf.clip_w = cw;
    surf.clip_h = ch;
    bmp.pixels = src->data;
    bmp.width = sw;
    bmp.height = sh;
    if (rgb565) {
        rv32_blit_rgb565(&surf, &bmp, x, y, scale);
    } else {
        rv32_blit_rgba(&surf, &bmp, x, y, scale);
    }
    *out = val_bool(1);
    return 0;
}

static int surface_raster_poly_builtin(const NbcVal *args, uint32_t argc,
                                       NbcVal *out)
{
    NbcBytes *b;
    NbcArr *xs_arr;
    NbcArr *ys_arr;
    int32_t width, height, r, g, bcol, a;
    int32_t xs[NBC_SURFACE_POLY_MAX];
    int32_t ys[NBC_SURFACE_POLY_MAX];
    int32_t scratch[NBC_SURFACE_POLY_MAX * 2];
    Rv32PolyArgs pa;
    uint32_t n, i;

    if (argc != 9u || args[0].tag != NT_BYTES || args[0].ptr == 0 ||
        args[3].tag != NT_ARR || args[3].ptr == 0 ||
        args[4].tag != NT_ARR || args[4].ptr == 0) {
        return -14;
    }
    b = (NbcBytes *)args[0].ptr;
    xs_arr = (NbcArr *)args[3].ptr;
    ys_arr = (NbcArr *)args[4].ptr;
    if (surface_i32(args, 1u, &width) != 0 ||
        surface_i32(args, 2u, &height) != 0 ||
        surface_byte(args, 5u, &r) != 0 ||
        surface_byte(args, 6u, &g) != 0 ||
        surface_byte(args, 7u, &bcol) != 0 ||
        surface_byte(args, 8u, &a) != 0) {
        return -14;
    }
    n = xs_arr->len;
    if (n != ys_arr->len || n < 3u || n > NBC_SURFACE_POLY_MAX) {
        *out = val_bool(0);
        return 0;
    }
    for (i = 0; i < n; i++) {
        int32_t vx, vy;

        if (surface_i32(xs_arr->items + i, 0u, &vx) != 0 ||
            surface_i32(ys_arr->items + i, 0u, &vy) != 0) {
            return -14;
        }
        xs[i] = vx;
        ys[i] = vy;
    }
    if (b->data == 0 || width <= 0 || height <= 0 ||
        (uint64_t)width * (uint64_t)height * 4u > (uint64_t)b->len) {
        *out = val_bool(0);
        return 0;
    }
    pa.pixels = b->data;
    pa.pitch = width * 4;
    pa.width = width;
    pa.height = height;
    pa.xs = xs;
    pa.ys = ys;
    pa.count = (int32_t)n;
    pa.rgba = RV32_RGBA(r, g, bcol, a);
    pa.scratch = scratch;
    pa.scratch_cap = (int32_t)(NBC_SURFACE_POLY_MAX * 2u);
    rv32_raster_poly(&pa);
    *out = val_bool(1);
    return 0;
}

static int dispatch_builtin(NbcVm *vm, NbcVal recv, uint32_t sym,
                            const NbcVal *args, uint32_t argc, NbcVal *out)
{
    uint32_t i_u32;

    if (recv.tag == NT_NIL) {
        if (name_is(vm, sym, "puts", 4) || name_is(vm, sym, "print", 5)) {
            int newline = name_is(vm, sym, "puts", 4);
            uint32_t i;

            if (argc > 4u) {
                return -14;
            }
            for (i = 0; i < argc; i++) {
                if (print_val(args[i]) != 0) {
                    return -14;
                }
                if (newline) {
                    rv32_putc('\n');
                }
            }
            if (argc == 0u && newline) {
                rv32_putc('\n');
            }
            *out = val_nil();
            return 0;
        }
        if (name_is(vm, sym, "ord", 3)) {
            if (argc != 1u || args[0].tag != NT_STR || args[0].slen != 1u) {
                return -14;
            }
            *out = val_int((uint8_t)args[0].s[0]);
            return 0;
        }
        if (name_is(vm, sym, "char_by_code", 12)) {
            char c;

            if (argc != 1u || args[0].tag != NT_INT || args[0].i < 0 ||
                args[0].i > 255) {
                return -14;
            }
            c = (char)args[0].i;
            *out = heap_string(&c, 1);
            return 0;
        }
        if (name_is(vm, sym, "to_s", 4)) {
            if (argc != 1u) {
                return -14;
            }
            if (args[0].tag == NT_STR) {
                *out = args[0];
            } else if (args[0].tag == NT_INT) {
                *out = int_to_str(args[0].i);
            } else if (args[0].tag == NT_BOOL) {
                *out = heap_string(args[0].i ? "true" : "false",
                                   args[0].i ? 4u : 5u);
            } else if (args[0].tag == NT_NIL) {
                *out = val_str("", 0);
            } else {
                return -14;
            }
            return 0;
        }
        if (name_is(vm, sym, "value_type", 10)) {
            const char *t = "";

            if (argc != 1u) {
                return -14;
            }
            if (args[0].tag == NT_INT) {
                t = "integer";
            } else if (args[0].tag == NT_STR) {
                t = "string";
            } else if (args[0].tag == NT_BOOL) {
                t = "boolean";
            } else if (args[0].tag == NT_NIL) {
                t = "nil";
            } else if (args[0].tag == NT_ARR) {
                t = "array";
            } else if (args[0].tag == NT_OBJ) {
                t = "object";
            } else if (args[0].tag == NT_BYTES) {
                t = "bytes";
            }
            {
                uint32_t n = 0;

                while (t[n] != '\0') {
                    n++;
                }
                *out = val_str(t, n);
            }
            return 0;
        }
        if (name_is(vm, sym, "Bytes", 5) && argc == 1u &&
            args[0].tag == NT_INT && args[0].i >= 0 &&
            args[0].i <= 16 * 1024 * 1024) {
            NbcBytes *b = bytes_new((uint32_t)args[0].i);

            if (b == 0) {
                return -16;
            }
            *out = val_bytes(b);
            return 0;
        }
        if (name_is(vm, sym, "read_file", 9) && argc == 1u &&
            args[0].tag == NT_STR) {
            return read_embedded(args[0], out);
        }
        if (name_is(vm, sym, "mach_port_allocate", 18) && argc == 0u) {
            *out = val_int((int64_t)sp_mach_port_allocate());
            return 0;
        }
        if (name_is(vm, sym, "mach_port_destroy", 17) && argc == 1u &&
            args[0].tag == NT_INT) {
            *out = val_bool(sp_mach_port_destroy((int32_t)args[0].i));
            return 0;
        }
        if (name_is(vm, sym, "mach_port_deallocate", 20) && argc == 1u &&
            args[0].tag == NT_INT) {
            *out = val_bool(sp_mach_port_deallocate((int32_t)args[0].i));
            return 0;
        }
        if (name_is(vm, sym, "mach_port_bootstrap_register", 28) &&
            argc == 2u && args[0].tag == NT_STR && args[1].tag == NT_INT) {
            *out = val_bool(sp_mach_bootstrap_register(
                args[0].s, args[0].slen, (int32_t)args[1].i));
            return 0;
        }
        if (name_is(vm, sym, "mach_port_bootstrap_lookup", 26) &&
            argc == 1u && args[0].tag == NT_STR) {
            *out = val_int((int64_t)sp_mach_bootstrap_lookup(
                args[0].s, args[0].slen));
            return 0;
        }
        if (name_is(vm, sym, "mach_msg_send", 13) && argc == 2u &&
            args[0].tag == NT_INT && args[1].tag == NT_BYTES) {
            NbcBytes *b = (NbcBytes *)args[1].ptr;

            *out = val_bool(sp_mach_msg_send((int32_t)args[0].i, b->data,
                                              b->len));
            return 0;
        }
        if (name_is(vm, sym, "mach_msg_receive", 16) && argc == 1u &&
            args[0].tag == NT_INT) {
            uint8_t tmp[1024];
            size_t n = 0;

            if (!sp_mach_msg_receive((int32_t)args[0].i, tmp, sizeof(tmp),
                                     &n)) {
                *out = val_nil();
                return 0;
            }
            {
                NbcBytes *b = bytes_new((uint32_t)n);
                uint32_t k;

                if (b == 0) {
                    return -16;
                }
                for (k = 0; k < (uint32_t)n; k++) {
                    b->data[k] = tmp[k];
                }
                *out = val_bytes(b);
            }
            return 0;
        }
        if (name_is(vm, sym, "mach_msg_pending", 16) && argc == 1u &&
            args[0].tag == NT_INT) {
            *out = val_int((int64_t)sp_mach_port_pending(
                (int32_t)args[0].i));
            return 0;
        }
        if (name_is(vm, sym, "args", 4) && argc == 0u) {
            NbcArr *a = arr_new(nbc_arg_count);

            if (a == 0) {
                return -16;
            }
            for (i_u32 = 0; i_u32 < nbc_arg_count; i_u32++) {
                const char *s = nbc_arg_vec[i_u32];
                uint32_t n = 0;

                while (s[n] != '\0') {
                    n++;
                }
                if (arr_push(a, val_str(s, n)) != 0) {
                    return -16;
                }
            }
            *out = val_arr(a);
            return 0;
        }
        if (name_is(vm, sym, "gfx_open", 8) && argc == 5u &&
            args[0].tag == NT_INT && args[1].tag == NT_INT &&
            args[2].tag == NT_INT && args[3].tag == NT_INT &&
            (args[4].tag == NT_STR || args[4].tag == NT_NIL)) {
            uint32_t gw = (uint32_t)args[0].i;
            uint32_t gh = (uint32_t)args[1].i;
            uint32_t fmt = (uint32_t)args[2].i;
            uint32_t flags = (uint32_t)args[3].i;
            NbcArr *info;
            NbcArr *res;

            if (gw == 0u || gh == 0u || gw > 4096u || gh > 4096u ||
                (fmt != 1u && fmt != 2u) || (flags & ~7u) != 0u ||
                (uint64_t)gw * (uint64_t)gh > (uint64_t)NBC_GFX_MAX_PIXELS) {
                return -26;
            }
            nbc_gfx_open = 1u;
            nbc_gfx_w = gw;
            nbc_gfx_h = gh;
            nbc_gfx_format = fmt;
            nbc_gfx_clock_ns = 0u;
            rv32_gfx_frame_count = 0u;
            gfx_out_surface_init(gw, gh, (fmt == 1u) ? 2u : 4u);
            info = arr_new(8u);
            res = arr_new(2u);
            if (info == 0 || res == 0) {
                return -16;
            }
            if (arr_push(info, val_int((int64_t)gw)) != 0 ||
                arr_push(info, val_int((int64_t)gh)) != 0 ||
                arr_push(info, val_int((int64_t)gw)) != 0 ||
                arr_push(info, val_int((int64_t)gh)) != 0 ||
                arr_push(info, val_int((int64_t)fmt)) != 0 ||
                arr_push(info, val_int((int64_t)flags)) != 0 ||
                arr_push(res, val_int(1)) != 0 ||
                arr_push(res, val_arr(info)) != 0) {
                return -16;
            }
            *out = val_arr(res);
            return 0;
        }
        if (name_is(vm, sym, "gfx_present", 11)) {
            return gfx_present_target(args, argc, out);
        }
        if (name_is(vm, sym, "gfx_poll", 8) && argc == 1u) {
            *out = val_nil();
            return 0;
        }
        if (name_is(vm, sym, "gfx_now_ns", 10) && argc == 1u &&
            args[0].tag == NT_INT) {
            *out = val_int((int64_t)nbc_gfx_clock_ns);
            return 0;
        }
        if (name_is(vm, sym, "gfx_sleep_ns", 12) && argc == 2u &&
            args[0].tag == NT_INT && args[1].tag == NT_INT &&
            args[1].i >= 0) {
            if (nbc_gfx_clock_ns > (uint64_t)0x7fffffffffffffffULL -
                                       (uint64_t)args[1].i) {
                nbc_gfx_clock_ns = (uint64_t)0x7fffffffffffffffULL;
            } else {
                nbc_gfx_clock_ns += (uint64_t)args[1].i;
            }
            *out = val_bool(1);
            return 0;
        }
        if (name_is(vm, sym, "gfx_close", 9) && argc == 1u &&
            args[0].tag == NT_INT) {
            nbc_gfx_open = 0u;
            *out = val_bool(1);
            return 0;
        }
        if (name_is(vm, sym, "gfx_error", 9) && argc == 0u) {
            *out = val_nil();
            return 0;
        }
        if (name_is(vm, sym, "exit", 4)) {
            return -27;
        }
        if (name_is(vm, sym, "surface_fill_rgba", 17)) {
            return surface_fill_builtin(args, argc, out);
        }
        if (name_is(vm, sym, "surface_fill_rgb565", 19)) {
            return surface_fill565_builtin(args, argc, out);
        }
        if (name_is(vm, sym, "surface_rect_rgba", 17)) {
            return surface_rect_builtin(args, argc, out);
        }
        if (name_is(vm, sym, "surface_text_rgba", 17)) {
            return surface_text_builtin(args, argc, out, 0);
        }
        if (name_is(vm, sym, "surface_text_rgb565", 19)) {
            return surface_text_builtin(args, argc, out, 1);
        }
        if (name_is(vm, sym, "surface_text_cells_rgba", 23)) {
            return surface_text_cells_builtin(args, argc, out, 0);
        }
        if (name_is(vm, sym, "surface_text_cells_rgb565", 25)) {
            return surface_text_cells_builtin(args, argc, out, 1);
        }
        if (name_is(vm, sym, "surface_blit_rgba", 17)) {
            return surface_blit_builtin(args, argc, out, 0);
        }
        if (name_is(vm, sym, "surface_blit_rgb565", 19)) {
            return surface_blit_builtin(args, argc, out, 1);
        }
        if (name_is(vm, sym, "surface_raster_poly", 19)) {
            return surface_raster_poly_builtin(args, argc, out);
        }
        return -14;
    }

    if (recv.tag == NT_STR) {
        if ((name_is(vm, sym, "length", 6) ||
             name_is(vm, sym, "size", 4)) &&
            argc == 0u) {
            *out = val_int((int64_t)recv.slen);
            return 0;
        }
        if (name_is(vm, sym, "to_s", 4) && argc == 0u) {
            *out = recv;
            return 0;
        }
        if (name_is(vm, sym, "split", 5) && argc == 1u &&
            args[0].tag == NT_STR) {
            return str_split(recv, args[0], out);
        }
        if (name_is(vm, sym, "to_i", 4) && argc == 0u) {
            int64_t v = 0;

            (void)str_to_i(recv, &v);
            *out = val_int(v);
            return 0;
        }
        return -14;
    }

    if (recv.tag == NT_BYTES) {
        NbcBytes *b = (NbcBytes *)recv.ptr;

        if ((name_is(vm, sym, "length", 6) ||
             name_is(vm, sym, "size", 4)) &&
            argc == 0u) {
            *out = val_int((int64_t)b->len);
            return 0;
        }
        return -14;
    }

    if (recv.tag == NT_ARR) {
        NbcArr *a = (NbcArr *)recv.ptr;

        if ((name_is(vm, sym, "length", 6) ||
             name_is(vm, sym, "size", 4)) &&
            argc == 0u) {
            *out = val_int((int64_t)a->len);
            return 0;
        }
        if (name_is(vm, sym, "push", 4)) {
            uint32_t i;

            if (argc == 0u) {
                return -14;
            }
            for (i = 0; i < argc; i++) {
                if (arr_push(a, args[i]) != 0) {
                    return -16;
                }
            }
            *out = recv;
            return 0;
        }
        if (name_is(vm, sym, "pop", 3) && argc == 0u) {
            if (a->len == 0u) {
                *out = val_nil();
            } else {
                *out = a->items[--a->len];
            }
            return 0;
        }
        return -14;
    }

    if (recv.tag == NT_INT && name_is(vm, sym, "to_s", 4) && argc == 0u) {
        *out = int_to_str(recv.i);
        return 0;
    }
    return -14;
}

static int vm_exec(NbcVm *vm, uint32_t start_pc, int stop_at_return,
                   NbcVal self, uint32_t nlocals, const NbcVal *args,
                   uint32_t argc, NbcVal *ret)
{
    NbcVal locals[NBC_LOCALS_MAX];
    uint32_t pc = start_pc;
    uint32_t i;
    int rc = 0;

    if (nlocals > NBC_LOCALS_MAX) {
        return -19;
    }
    for (i = 0; i < NBC_LOCALS_MAX; i++) {
        locals[i] = val_nil();
    }
    for (i = 0; i < argc && i < nlocals; i++) {
        locals[i] = args[i];
    }

    for (;;) {
        uint32_t op;

        if (vm->steps >= NBC_MAX_STEPS) {
            rc = -8;
            break;
        }
        if (pc >= vm->code_len) {
            rc = -9;
            break;
        }
        vm->steps++;
        op = rd32(vm->code + (size_t)pc * 4u);
        pc++;

        if (op == OP_PUSH_INT) {
            uint64_t bits;

            if (pc + 2u > vm->code_len) {
                rc = -10;
                break;
            }
            bits = (uint64_t)rd32(vm->code + (size_t)pc * 4u) |
                   ((uint64_t)rd32(vm->code + (size_t)(pc + 1u) * 4u) << 32);
            pc += 2u;
            rc = push(vm, val_int((int64_t)bits));
            if (rc != 0) {
                break;
            }
        } else if (op == OP_PUSH_STR) {
            uint32_t idx, sym;

            if (pc + 1u > vm->code_len) {
                rc = -10;
                break;
            }
            idx = rd32(vm->code + (size_t)pc * 4u);
            pc += 1u;
            if (idx >= vm->str_count) {
                rc = -11;
                break;
            }
            sym = rd32(vm->str_const + (size_t)idx * 4u);
            if (sym >= vm->name_count) {
                rc = -11;
                break;
            }
            rc = push(vm, val_str(vm->names[sym].p, vm->names[sym].len));
            if (rc != 0) {
                break;
            }
        } else if (op == OP_PUSH_NIL) {
            rc = push(vm, val_nil());
            if (rc != 0) {
                break;
            }
        } else if (op == OP_PUSH_TRUE || op == OP_PUSH_FALSE) {
            rc = push(vm, val_bool(op == OP_PUSH_TRUE));
            if (rc != 0) {
                break;
            }
        } else if (op == OP_PUSH_SELF) {
            rc = push(vm, self);
            if (rc != 0) {
                break;
            }
        } else if (op == OP_LOAD_LOCAL) {
            uint32_t slot;

            if (pc + 1u > vm->code_len) {
                rc = -10;
                break;
            }
            slot = rd32(vm->code + (size_t)pc * 4u);
            pc += 1u;
            if (slot >= nlocals) {
                rc = -11;
                break;
            }
            rc = push(vm, locals[slot]);
            if (rc != 0) {
                break;
            }
        } else if (op == OP_STORE_LOCAL) {
            uint32_t slot;
            NbcVal v;

            if (pc + 1u > vm->code_len) {
                rc = -10;
                break;
            }
            slot = rd32(vm->code + (size_t)pc * 4u);
            pc += 1u;
            if (slot >= nlocals || pop(vm, &v) != 0) {
                rc = -11;
                break;
            }
            locals[slot] = v;
        } else if (op == OP_LOAD_IVAR || op == OP_STORE_IVAR) {
            uint32_t sym;
            NbcIvar *iv;

            if (pc + 1u > vm->code_len) {
                rc = -10;
                break;
            }
            sym = rd32(vm->code + (size_t)pc * 4u);
            pc += 1u;
            if (self.tag != NT_OBJ) {
                rc = -21;
                break;
            }
            if (op == OP_LOAD_IVAR) {
                iv = obj_ivar((NbcObj *)self.ptr, sym, 0);
                rc = push(vm, iv != 0 ? iv->val : val_nil());
                if (rc != 0) {
                    break;
                }
            } else {
                NbcVal v;

                if (pop(vm, &v) != 0) {
                    rc = -10;
                    break;
                }
                iv = obj_ivar((NbcObj *)self.ptr, sym, 1);
                if (iv == 0) {
                    rc = -22;
                    break;
                }
                iv->val = v;
            }
        } else if (op == OP_ADD || op == OP_SUB || op == OP_MUL ||
                   op == OP_DIV || op == OP_MOD) {
            NbcVal x, y, r;

            if (pop(vm, &y) != 0 || pop(vm, &x) != 0) {
                rc = -10;
                break;
            }
            if (op == OP_ADD && x.tag == NT_STR && y.tag == NT_STR) {
                char *p = (char *)heap_alloc(x.slen + y.slen + 1u);
                uint32_t k;

                if (p == 0) {
                    rc = -16;
                    break;
                }
                for (k = 0; k < x.slen; k++) {
                    p[k] = x.s[k];
                }
                for (k = 0; k < y.slen; k++) {
                    p[x.slen + k] = y.s[k];
                }
                p[x.slen + y.slen] = '\0';
                r = val_str(p, x.slen + y.slen);
                rc = push(vm, r);
                if (rc != 0) {
                    break;
                }
                continue;
            }
            if (x.tag != NT_INT || y.tag != NT_INT) {
                rc = -12;
                break;
            }
            if ((op == OP_DIV || op == OP_MOD) && y.i == 0) {
                rc = -13;
                break;
            }
            if (op == OP_ADD) {
                r = val_int(x.i + y.i);
            } else if (op == OP_SUB) {
                r = val_int(x.i - y.i);
            } else if (op == OP_MUL) {
                r = val_int(x.i * y.i);
            } else if (op == OP_DIV) {
                int64_t q = x.i / y.i;
                int64_t rem = x.i % y.i;

                if (rem != 0 && ((rem < 0) != (y.i < 0))) {
                    q--;
                }
                r = val_int(q);
            } else {
                int64_t rem = x.i % y.i;

                if (rem != 0 && ((rem < 0) != (y.i < 0))) {
                    rem += y.i;
                }
                r = val_int(rem);
            }
            rc = push(vm, r);
            if (rc != 0) {
                break;
            }
        } else if (op == OP_LT || op == OP_LE || op == OP_GT ||
                   op == OP_GE || op == OP_EQ || op == OP_NE) {
            NbcVal x, y;
            int res;

            if (pop(vm, &y) != 0 || pop(vm, &x) != 0) {
                rc = -10;
                break;
            }
            if (op == OP_EQ || op == OP_NE) {
                res = val_eq(x, y);
                if (op == OP_NE) {
                    res = !res;
                }
            } else {
                if (x.tag != NT_INT || y.tag != NT_INT) {
                    rc = -12;
                    break;
                }
                if (op == OP_LT) {
                    res = x.i < y.i;
                } else if (op == OP_LE) {
                    res = x.i <= y.i;
                } else if (op == OP_GT) {
                    res = x.i > y.i;
                } else {
                    res = x.i >= y.i;
                }
            }
            rc = push(vm, val_bool(res));
            if (rc != 0) {
                break;
            }
        } else if (op == OP_NEG || op == OP_NOT) {
            NbcVal x;
            int t;

            if (pop(vm, &x) != 0) {
                rc = -10;
                break;
            }
            if (op == OP_NEG) {
                if (x.tag != NT_INT) {
                    rc = -12;
                    break;
                }
                t = 0;
                rc = push(vm, val_int(-x.i));
            } else {
                t = truthy(&x) ? 0 : 1;
                rc = push(vm, val_bool(t));
            }
            if (rc != 0) {
                break;
            }
            (void)t;
        } else if (op == OP_JMP || op == OP_BREAK || op == OP_NEXT) {
            int32_t delta;

            if (pc + 1u > vm->code_len) {
                rc = -10;
                break;
            }
            delta = (int32_t)rd32(vm->code + (size_t)pc * 4u);
            pc += 1u;
            pc = (uint32_t)((int64_t)pc + (int64_t)delta);
        } else if (op == OP_JMP_IF_FALSE || op == OP_JMP_IF_TRUE) {
            int32_t delta;
            NbcVal v;
            int take;

            if (pc + 1u > vm->code_len) {
                rc = -10;
                break;
            }
            delta = (int32_t)rd32(vm->code + (size_t)pc * 4u);
            pc += 1u;
            if (pop(vm, &v) != 0) {
                rc = -10;
                break;
            }
            take = (op == OP_JMP_IF_FALSE) ? !truthy(&v) : truthy(&v);
            if (take) {
                pc = (uint32_t)((int64_t)pc + (int64_t)delta);
            }
        } else if (op == OP_POP) {
            NbcVal dummy;

            if (pop(vm, &dummy) != 0) {
                rc = -10;
                break;
            }
        } else if (op == OP_DUP) {
            if (vm->sp == 0u) {
                rc = -10;
                break;
            }
            rc = push(vm, vm->stack[vm->sp - 1u]);
            if (rc != 0) {
                break;
            }
        } else if (op == OP_DUP2) {
            if (vm->sp < 2u) {
                rc = -10;
                break;
            }
            {
                NbcVal a = vm->stack[vm->sp - 2u];
                NbcVal b = vm->stack[vm->sp - 1u];

                if (push(vm, a) != 0 || push(vm, b) != 0) {
                    rc = -10;
                    break;
                }
            }
        } else if (op == OP_INDEX) {
            NbcVal recv, idx;

            if (pop(vm, &idx) != 0 || pop(vm, &recv) != 0) {
                rc = -10;
                break;
            }
            if (idx.tag != NT_INT) {
                rc = -12;
                break;
            }
            if (recv.tag == NT_ARR) {
                NbcArr *a = (NbcArr *)recv.ptr;
                int64_t k = idx.i;

                if (k < 0) {
                    k += (int64_t)a->len;
                }
                if (k < 0 || k >= (int64_t)a->len) {
                    rc = push(vm, val_nil());
                } else {
                    rc = push(vm, a->items[(uint32_t)k]);
                }
            } else if (recv.tag == NT_STR) {
                int64_t k = idx.i;

                if (k < 0) {
                    k += (int64_t)recv.slen;
                }
                if (k < 0 || k >= (int64_t)recv.slen) {
                    rc = push(vm, val_nil());
                } else {
                    char c = recv.s[(uint32_t)k];

                    rc = push(vm, heap_string(&c, 1));
                }
            } else if (recv.tag == NT_BYTES) {
                NbcBytes *b = (NbcBytes *)recv.ptr;
                int64_t k = idx.i;

                if (k < 0) {
                    k += (int64_t)b->len;
                }
                if (k < 0 || k >= (int64_t)b->len) {
                    rc = -23;
                } else {
                    rc = push(vm, val_int((int64_t)b->data[(uint32_t)k]));
                }
            } else {
                rc = -14;
            }
            if (rc != 0) {
                break;
            }
        } else if (op == OP_INDEX_SET) {
            NbcVal recv, idx, v;

            if (pop(vm, &v) != 0 || pop(vm, &idx) != 0 ||
                pop(vm, &recv) != 0) {
                rc = -10;
                break;
            }
            if (idx.tag != NT_INT) {
                rc = -14;
                break;
            }
            if (recv.tag == NT_ARR) {
                NbcArr *a = (NbcArr *)recv.ptr;
                int64_t k = idx.i;

                if (k == (int64_t)a->len) {
                    rc = arr_push(a, v);
                    if (rc != 0) {
                        break;
                    }
                } else {
                    if (k < 0) {
                        k += (int64_t)a->len;
                    }
                    if (k < 0 || k >= (int64_t)a->len) {
                        rc = -23;
                        break;
                    }
                    a->items[(uint32_t)k] = v;
                }
            } else if (recv.tag == NT_BYTES) {
                NbcBytes *b = (NbcBytes *)recv.ptr;
                int64_t k = idx.i;

                if (k < 0) {
                    k += (int64_t)b->len;
                }
                if (k < 0 || k >= (int64_t)b->len || v.tag != NT_INT ||
                    v.i < 0 || v.i > 255) {
                    rc = -23;
                    break;
                }
                b->data[(uint32_t)k] = (uint8_t)v.i;
            } else {
                rc = -14;
                break;
            }
            rc = push(vm, v);
            if (rc != 0) {
                break;
            }
        } else if (op == OP_ARRAY_LIT) {
            uint32_t n;

            if (pc + 1u > vm->code_len) {
                rc = -10;
                break;
            }
            n = rd32(vm->code + (size_t)pc * 4u);
            pc += 1u;
            if (vm->sp < n) {
                rc = -10;
                break;
            }
            {
                NbcArr *a = arr_new(n);

                if (a == 0) {
                    rc = -16;
                    break;
                }
                for (i = 0; i < n; i++) {
                    a->items[a->len++] = vm->stack[vm->sp - n + i];
                }
                vm->sp -= n;
                rc = push(vm, val_arr(a));
                if (rc != 0) {
                    break;
                }
            }
        } else if (op == OP_NEW) {
            uint32_t cls, argc;
            NbcVal call_args[NBC_ARG_MAX];
            NbcObj *o;
            int32_t midx;

            if (pc + 2u > vm->code_len) {
                rc = -10;
                break;
            }
            cls = rd32(vm->code + (size_t)pc * 4u);
            argc = rd32(vm->code + (size_t)(pc + 1u) * 4u);
            pc += 2u;
            if (cls >= vm->class_count || argc > NBC_ARG_MAX ||
                vm->sp < argc) {
                rc = -10;
                break;
            }
            for (i = 0; i < argc; i++) {
                call_args[i] = vm->stack[vm->sp - argc + i];
            }
            vm->sp -= argc;
            o = obj_new();
            if (o == 0) {
                rc = -16;
                break;
            }
            o->class_idx = (int32_t)cls;
            midx = find_method(vm, (int32_t)cls, (uint32_t)vm->init_sym);
            if (midx >= 0) {
                NbcVal dummy;

                rc = call_method(vm, midx, val_obj(o), call_args, argc,
                                 &dummy);
                if (rc != 0) {
                    break;
                }
            } else if (argc != 0u) {
                rc = -14;
                break;
            }
            rc = push(vm, val_obj(o));
            if (rc != 0) {
                break;
            }
        } else if (op == OP_SEND) {
            uint32_t sym, argc;
            NbcVal recv;
            NbcVal call_args[NBC_ARG_MAX];
            NbcVal out = val_nil();

            if (pc + 2u > vm->code_len) {
                rc = -10;
                break;
            }
            sym = rd32(vm->code + (size_t)pc * 4u);
            argc = rd32(vm->code + (size_t)(pc + 1u) * 4u);
            pc += 2u;
            if (argc > NBC_ARG_MAX || vm->sp < argc + 1u) {
                rc = -10;
                break;
            }
            recv = vm->stack[vm->sp - argc - 1u];
            for (i = 0; i < argc; i++) {
                call_args[i] = vm->stack[vm->sp - argc + i];
            }
            vm->sp -= argc + 1u;
            if (recv.tag == NT_OBJ) {
                NbcObj *o = (NbcObj *)recv.ptr;
                int32_t midx = find_method(vm, o->class_idx, sym);

                if (midx >= 0) {
                    rc = call_method(vm, midx, recv, call_args, argc, &out);
                } else {
                    /* like bcvm bc_dispatch_object: fall back to builtins */
                    rc = dispatch_builtin(vm, val_nil(), sym, call_args, argc,
                                          &out);
                }
                if (rc != 0) {
                    break;
                }
            } else {
                rc = dispatch_builtin(vm, recv, sym, call_args, argc, &out);
                if (rc != 0) {
                    break;
                }
            }
            rc = push(vm, out);
            if (rc != 0) {
                break;
            }
        } else if (op == OP_DEF_CLASS) {
            if (pc + 2u > vm->code_len) {
                rc = -10;
                break;
            }
            pc += 2u; /* operands: name sym, super idx */
        } else if (op == OP_DEF_METHOD) {
            if (pc + 5u > vm->code_len) {
                rc = -10;
                break;
            }
            pc += 5u; /* class, name, params, locals, body_pc */
        } else if (op == OP_RETURN) {
            if (!stop_at_return) {
                return 0;
            }
            if (ret == 0 || pop(vm, ret) != 0) {
                rc = -10;
            }
            return rc;
        } else if (op == OP_HALT) {
            if (stop_at_return) {
                rc = -24;
                break;
            }
            return 0;
        } else {
            rc = -15; /* opcode outside RV32 target profile */
            break;
        }
    }
    return rc;
}

int rv32_nbc_run(const uint8_t *blob, uint32_t len, uint32_t *steps_out)
{
    NbcVm *vmp = &nbc_vm_state;
    uint32_t off = 0;
    uint32_t n, i;
    uint32_t str_count, method_pc_count, block_count, dbg_len;
    uint32_t top_locals;
    int rc;

    if (steps_out != NULL) {
        *steps_out = 0;
    }
    if (blob == NULL || len < 8u) {
        return -1;
    }
    if (blob[0] != 'N' || blob[1] != 'B' || blob[2] != 'C' ||
        blob[3] != '1' || rd32(blob + 4) != 1u) {
        return -2;
    }
    /* reset VM + heap + object pool + target headless GFX state */
    nbc_heap_used = 0;
    rv32_gfx_frame_count = 0u;
    nbc_gfx_open = 0u;
    nbc_gfx_w = 0u;
    nbc_gfx_h = 0u;
    nbc_gfx_format = 0u;
    nbc_gfx_clock_ns = 0u;
    for (i = 0; i < NBC_OBJ_MAX; i++) {
        nbc_objs[i].class_idx = -1;
        nbc_objs[i].ivar_count = 0;
        nbc_objs[i].used = 0;
    }
    /* zero vm fields without libc memset */
    {
        uint8_t *vp = (uint8_t *)vmp;
        uint32_t k;

        for (k = 0; k < (uint32_t)sizeof(*vmp); k++) {
            vp[k] = 0;
        }
    }
    vmp->blob = blob;
    vmp->blob_len = len;
    vmp->init_sym = -1;
    off = 8u;

    /* names */
    if (off + 4u > len) {
        return -3;
    }
    n = rd32(blob + off);
    off += 4u;
    if (n > NBC_MAX_NAMES) {
        return -5;
    }
    vmp->name_count = n;
    for (i = 0; i < n; i++) {
        uint32_t slen;

        if (off + 4u > len) {
            return -3;
        }
        slen = rd32(blob + off);
        off += 4u;
        if (off + slen > len) {
            return -3;
        }
        vmp->names[i].p = (const char *)(blob + off);
        vmp->names[i].len = slen;
        if (name_is(vmp, i, "initialize", 10)) {
            vmp->init_sym = (int32_t)i;
        }
        off += slen;
    }

    /* classes */
    if (off + 4u > len) {
        return -3;
    }
    n = rd32(blob + off);
    off += 4u;
    if (n > NBC_MAX_CLASSES) {
        return -5;
    }
    vmp->class_count = n;
    for (i = 0; i < n; i++) {
        if (off + 24u > len) {
            return -3;
        }
        vmp->classes[i].name = rd32(blob + off);
        vmp->classes[i].super = rd32(blob + off + 4u);
        vmp->classes[i].method_first = rd32(blob + off + 8u);
        vmp->classes[i].method_count = rd32(blob + off + 12u);
        /* invariant_first/count at +16/+20 ignored (no contracts) */
        off += 24u;
    }

    /* methods */
    if (off + 4u > len) {
        return -3;
    }
    n = rd32(blob + off);
    off += 4u;
    if (n > NBC_MAX_METHODS) {
        return -5;
    }
    vmp->method_count = n;
    for (i = 0; i < n; i++) {
        if (off + 16u > len) {
            return -3;
        }
        vmp->methods[i].name = rd32(blob + off);
        vmp->methods[i].owner = rd32(blob + off + 4u);
        vmp->methods[i].param_count = rd32(blob + off + 8u);
        vmp->methods[i].local_count = rd32(blob + off + 12u);
        off += 16u;
    }

    /* top locals */
    if (off + 8u > len) {
        return -3;
    }
    top_locals = rd32(blob + off);
    off += 4u;
    if (top_locals > NBC_LOCALS_MAX) {
        return -19;
    }

    /* code */
    n = rd32(blob + off);
    off += 4u;
    if (off + n * 4u > len || n == 0u) {
        return -3;
    }
    vmp->code = blob + off;
    vmp->code_len = n;
    off += n * 4u;

    /* str_const */
    if (off + 4u > len) {
        return -3;
    }
    str_count = rd32(blob + off);
    off += 4u;
    if (off + str_count * 4u > len) {
        return -3;
    }
    vmp->str_const = blob + off;
    vmp->str_count = str_count;
    off += str_count * 4u;

    /* method_pc */
    if (off + 4u > len) {
        return -3;
    }
    method_pc_count = rd32(blob + off);
    off += 4u;
    if (off + method_pc_count * 4u > len) {
        return -3;
    }
    vmp->method_pc = blob + off;
    vmp->method_pc_count = method_pc_count;
    off += method_pc_count * 4u;

    /* blocks (rejected: bytecode blocks are outside the target subset) */
    if (off + 4u > len) {
        return -3;
    }
    block_count = rd32(blob + off);
    off += 4u;
    if (block_count != 0u) {
        return -4;
    }
    off += block_count * 12u;

    /* debug */
    if (off + 4u > len) {
        return -3;
    }
    dbg_len = rd32(blob + off);
    off += 4u;
    if (off + dbg_len * 8u > len) {
        return -3;
    }
    off += dbg_len * 8u;

    rc = vm_exec(vmp, 0u, 0, val_nil(), top_locals, 0, 0u, 0);
    if (steps_out != NULL) {
        *steps_out = vmp->steps;
    }
    return rc;
}
