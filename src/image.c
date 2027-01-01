/* image.c - all namespaces in one binary file.

   The file is the same on every machine: numbers are written one byte at a
   time, the lowest first, and words are identified by name or by their place
   in the file.  It holds compiled code, so IMAGE_VERSION must change whenever
   the instructions do.

     magic, version, number of instructions, number of syntax words
     namespaces     name, erased?
     outside words  namespace, name          built in, or written in C
     objects        kind, length, the bytes of a string
     number of words
     array contents
     words
     checksum

   A file that is loaded is checked completely before anything is changed. */
#include <stdlib.h>
#include <string.h>
#include "vm.h"

#define MAGIC          "FORTHIMG"
#define IMAGE_VERSION  1

_Static_assert(sizeof(double) == 8, "a float is saved as eight bytes");

enum { F_PUBLIC = 1, F_IMMEDIATE = 2, F_VAR = 4, F_DEFERRED = 8, F_ERASED = 16,
       F_NAMED = 32, F_STACK = 64, F_ALL = 127 };

static uint64_t checksum(const char *s, size_t n)       /* FNV-1a */
{
    uint64_t h = UINT64_C(14695981039346656037);
    while (n--)
        h = (h ^ (unsigned char)*s++) * UINT64_C(1099511628211);
    return h;
}

/* ---- writing ------------------------------------------------------------------ */

typedef struct {
    VM       *vm;
    Buf       b;
    Reach     r;
    uint32_t *number;           /* of each word in the file */
} Out;

static void put(Out *o, uint64_t v, int bytes)
{
    char t[8];
    int i;
    for (i = 0; i < bytes; i++)
        t[i] = (char)(unsigned char)(v >> (8 * i) & 255);
    vm_buf_add(&o->b, t, (size_t)bytes);
}

static void put_text(Out *o, const char *s)
{
    put(o, strlen(s), 4);
    vm_buf_text(&o->b, s);
}

static void put_cell(Out *o, Cell c)
{
    uint64_t v = 0;
    put(o, c.tag, 1);
    switch (c.tag) {
    case T_INT:   put(o, (uint64_t)c.u.i, 8); break;
    case T_FLOAT: memcpy(&v, &c.u.f, 8); put(o, v, 8); break;
    case T_WORD:  put(o, o->number[c.u.word], 4); break;
    case T_STR:
    case T_ARR:   put(o, vm_reach_obj(&o->r, c.u.obj), 4); break;
    }
}

static void put_code(Out *o, const Word *w)
{
    size_t i;
    int k, n;
    put(o, w->ncode, 4);
    for (i = 0; i < w->ncode; i += 1 + (size_t)n) {
        uint32_t op = w->code[i];
        n = vm_op_args(op);
        put(o, op, 4);
        if (op == OP_INT64 || op == OP_FLOAT) {
            uint64_t v;
            memcpy(&v, &w->code[i + 1], 8);
            put(o, v, 8);
        } else if (vm_op_has_word(op))
            put(o, o->number[w->code[i + 1]], 4);
        else
            for (k = 1; k <= n; k++)
                put(o, w->code[i + (size_t)k], 4);
    }
}

static void put_word(Out *o, uint32_t index)
{
    const Word *w = o->vm->words[index];
    int named = !w->erased && vm_dict_find(o->vm, w->ns, w->name) == (int)index;
    int code = !w->is_var && !w->is_deferred;
    size_t i;
    put(o, w->ns, 4);
    put_text(o, w->name);
    put(o, (uint64_t)((w->is_public ? F_PUBLIC : 0) | (w->immediate ? F_IMMEDIATE : 0) |
           (w->is_var ? F_VAR : 0) | (w->is_deferred ? F_DEFERRED : 0) |
           (w->erased ? F_ERASED : 0) | (named ? F_NAMED : 0) |
           (w->took_stack ? F_STACK : 0)), 1);
    put_text(o, w->doc ? w->doc : "");
    put(o, w->doc_inside, 4);
    put_cell(o, w->value);
    if (!code)
        return;
    put_text(o, w->text ? w->text : "");
    put_text(o, w->file ? w->file : "");
    put(o, w->nparams, 4);
    put(o, w->nlocals, 4);
    put(o, (uint64_t)(w->nresults + 1), 4);
    put(o, w->nconsts, 4);
    for (i = 0; i < w->nconsts; i++)
        put_cell(o, w->consts[i]);
    put_code(o, w);
    put(o, w->nlines, 4);
    for (i = 0; i < w->nlines; i++) {
        put(o, w->lines[i].at, 4);
        put(o, w->lines[i].line, 4);
    }
}

/* Words that every system has, or that the C program provides. */
static int is_outside(const Word *w)
{
    return w->ns == NS_BUILTIN || w->prim;
}

static void write_image(Out *o)
{
    VM *vm = o->vm;
    Reach *r = &o->r;
    unsigned char *keep = vm_xrealloc(NULL, vm->nwords);
    uint32_t i, j, inside = 0, outside = 0;

    memset(keep, 0, vm->nwords);
    for (i = NS_MAIN; i < vm->nspaces; i++)
        vm_space_needed(vm, i, keep);
    vm_reach_init(r, vm, 1);
    for (i = 0; i < vm->nwords; i++)
        if (keep[i] && !vm->words[i]->prim)
            vm_reach_word(r, i);
    free(keep);
    /* Built-in words are named, not saved, so what they use does not matter;
       following them does no harm, as they use only each other. */
    vm_reach_run(r);
    o->number = vm_xrealloc(NULL, vm->nwords * sizeof *o->number);
    for (i = 0; i < vm->nwords; i++)
        if (r->word[i] && !is_outside(vm->words[i]))
            o->number[i] = inside++;
    for (i = 0; i < vm->nwords; i++)
        if (r->word[i] && is_outside(vm->words[i]))
            o->number[i] = inside + outside++;

    vm_buf_text(&o->b, MAGIC);
    put(o, IMAGE_VERSION, 4);
    put(o, OP_SYNTAX, 4);
    put(o, (uint64_t)vm_syntax_count(), 4);
    put(o, vm->nspaces, 4);
    for (i = 0; i < vm->nspaces; i++) {
        put_text(o, vm->spaces[i].name);
        put(o, vm->spaces[i].gone != 0, 1);
    }
    put(o, outside, 4);
    for (i = 0; i < vm->nwords; i++)
        if (r->word[i] && is_outside(vm->words[i])) {
            put(o, vm->words[i]->ns, 4);
            put_text(o, vm->words[i]->name);
        }
    put(o, r->nobjs, 4);
    for (i = 0; i < r->nobjs; i++) {
        const Obj *x = r->objs[i];
        put(o, x->is_array != 0, 1);
        if (x->is_array)
            put(o, ((const Arr *)x)->len, 4);
        else {
            put(o, ((const Str *)x)->len, 4);
            vm_buf_add(&o->b, ((const Str *)x)->s, ((const Str *)x)->len);
        }
    }
    put(o, inside, 4);
    for (i = 0; i < r->nobjs; i++)
        if (r->objs[i]->is_array)
            for (j = 0; j < ((const Arr *)r->objs[i])->len; j++)
                put_cell(o, ((const Arr *)r->objs[i])->v[j]);
    for (i = 0; i < vm->nwords; i++)
        if (r->word[i] && !is_outside(vm->words[i]))
            put_word(o, i);
    put(o, checksum(o->b.s, o->b.len), 8);
}

static int p_save_all(VM *vm)           /* file save-all */
{
    const char *file;
    Out o;
    int rc;
    if (vm_space_busy(vm, "save-all"))
        return -1;
    file = vm_file_name(vm, 1);
    if (!file)
        return -1;
    memset(&o, 0, sizeof o);
    o.vm = vm;
    write_image(&o);
    rc = vm_write_file(vm, file, "wb", o.b.s, o.b.len);
    vm_reach_free(&o.r);
    free(o.number);
    free(o.b.s);
    return rc ? -1 : vm_drop(vm, 1);
}

static uint32_t number_at(const char *b)
{
    const unsigned char *p = (const unsigned char *)b;
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* Go through the namespaces named at the start of a file, of which b holds the
   first n bytes.  Call it with at = 0, then with what it returned last; each
   call gives a name, until the result is 1.  It is 0 if this is no such file. */
size_t vm_image_spaces(const char *b, size_t n, const char **name, size_t *len, size_t at)
{
    size_t head = strlen(MAGIC) + 16;
    if (n < head || memcmp(b, MAGIC, strlen(MAGIC)) != 0)
        return 0;
    if (!name || number_at(b + strlen(MAGIC)) != IMAGE_VERSION)
        return 1;
    /* The place in the file and the end of the list follow from walking it. */
    {
        uint32_t i, count = number_at(b + head - 4);
        size_t p = head;
        for (i = 0; i < count; i++) {
            size_t k;
            if (n - p < 4)
                return 1;
            k = number_at(b + p);
            if (n - p - 4 <= k)
                return 1;
            if (p >= at && i != NS_BUILTIN && !b[p + 4 + k]) {
                *name = b + p + 4;
                *len = k;
                return p + 5 + k;
            }
            p += 5 + k;
        }
    }
    return 1;
}

/* ---- reading -------------------------------------------------------------------- */

typedef struct {
    VM        *vm;
    const char *file;
    const unsigned char *p, *end;
    int        bad;             /* the file makes no sense */
    uint32_t  *spaces;          /* namespace numbers here, by number in the file */
    unsigned char *gone;
    uint32_t   nspaces;
    uint32_t  *outside;         /* word numbers here */
    uint32_t   noutside;
    Obj      **objs;
    uint32_t   nobjs;
    Word     **words;
    unsigned char *named;
    uint32_t   nwords;          /* how many the file has */
    uint32_t   nmade;           /* how many have been made */
} In;

static uint64_t get(In *in, int bytes)
{
    uint64_t v = 0;
    int i;
    if (in->end - in->p < bytes) {
        in->bad = 1;
        in->p = in->end;
        return 0;
    }
    for (i = 0; i < bytes; i++)
        v |= (uint64_t)*in->p++ << (8 * i);
    return v;
}

/* A number of things that take at least "bytes" each, so it cannot be absurd. */
static uint32_t get_count(In *in, size_t bytes)
{
    uint32_t n = (uint32_t)get(in, 4);
    if (n > (size_t)(in->end - in->p) / bytes) {
        in->bad = 1;
        return 0;
    }
    return n;
}

/* Text without zero bytes, in memory of its own. */
static char *get_text(In *in)
{
    uint32_t n = get_count(in, 1);
    char *s = vm_xrealloc(NULL, (size_t)n + 1);
    memcpy(s, in->p, n);
    s[n] = 0;
    in->p += n;
    if (strlen(s) != n)
        in->bad = 1;
    return s;
}

/* The number here of a word in the file. */
static uint32_t get_word(In *in)
{
    uint32_t n = (uint32_t)get(in, 4);
    if (n < in->nwords)
        return (uint32_t)in->vm->nwords + n;    /* where it will be put */
    if (n - in->nwords < in->noutside)
        return in->outside[n - in->nwords];
    in->bad = 1;
    return 0;
}

static Cell get_cell(In *in)
{
    Cell c;
    uint64_t v;
    uint32_t tag = (uint32_t)get(in, 1);
    c.tag = T_NIL;
    c.u.i = 0;
    switch (tag) {
    case T_INT:
        v = get(in, 8);
        memcpy(&c.u.i, &v, 8);
        break;
    case T_FLOAT:
        v = get(in, 8);
        memcpy(&c.u.f, &v, 8);
        break;
    case T_WORD:
        c.u.word = get_word(in);
        break;
    case T_NIL:
    case T_MARK:
        break;
    case T_STR:
    case T_ARR:
        v = get(in, 4);
        if (v < in->nobjs && in->objs[v]->is_array == (tag == T_ARR)) {
            c = vm_cell_obj(in->objs[v]);
            RETAIN(c);
            return c;
        }
        tag = T_NIL;
        in->bad = 1;
        break;
    default:
        tag = T_NIL;
        in->bad = 1;
    }
    c.tag = tag;
    return c;
}

/* The word that number i will be, whether it is here yet or not. */
static const Word *word_at(const In *in, uint32_t i)
{
    return i < in->vm->nwords ? in->vm->words[i] : in->words[i - in->vm->nwords];
}

static void get_code(In *in, Word *w)
{
    size_t i;
    int k, n;
    w->ncode = get_count(in, 4);
    w->code = vm_xrealloc(NULL, w->ncode * sizeof *w->code);
    for (i = 0; i < w->ncode && !in->bad; i += 1 + (size_t)n) {
        uint32_t op = w->code[i] = (uint32_t)get(in, 4);
        n = vm_op_args(op);
        if (n < 0 || (size_t)n >= w->ncode - i) {
            in->bad = 1;
            return;
        }
        if (op == OP_INT64 || op == OP_FLOAT) {
            uint64_t v = get(in, 8);
            memcpy(&w->code[i + 1], &v, 8);
        } else if (vm_op_has_word(op))
            w->code[i + 1] = get_word(in);
        else
            for (k = 1; k <= n; k++)
                w->code[i + (size_t)k] = (uint32_t)get(in, 4);
        w->room++;              /* no instruction pushes more than one cell */
    }
}

/* Is there an instruction where a jump leads?  "at" holds the offset. */
static int good_jump(const Word *w, const unsigned char *starts, size_t at)
{
    int64_t to = (int64_t)at + 1 + (int32_t)w->code[at];
    return to >= 0 && to < (int64_t)w->ncode && starts[to];
}

/* The interpreter trusts compiled code, so everything it relies on is tested:
   operands in range, jumps to instructions, and an end that cannot be passed. */
static int good_code(const In *in, Word *w)
{
    unsigned char *starts = vm_xrealloc(NULL, w->ncode);
    size_t i, last = 0;
    int ok = w->ncode > 0, n;
    memset(starts, 0, w->ncode);
    for (i = 0; i < w->ncode; i += 1 + (size_t)vm_op_args(w->code[i])) {
        starts[i] = 1;
        last = i;
    }
    ok = ok && w->code[last] == OP_RET;
    for (i = 0; i < w->ncode && ok; i += 1 + (size_t)n) {
        uint32_t *c = &w->code[i], op = c[0];
        n = vm_op_args(op);
        if (op < OP_INT) {
            int m = (int)(op % M_COUNT);
            if (m == M_SL || m == M_LL || m == M_LI)
                ok = c[1] < w->nlocals;
            if (m == M_LL)
                ok = ok && c[2] < w->nlocals;
            if (op >= OP_BINST(0, 0))
                ok = ok && c[n] < w->nlocals;
            else if (op >= OP_BIN(B_COUNT, 0))
                ok = ok && good_jump(w, starts, i + (size_t)n);
            continue;
        }
        switch (op) {
        case OP_LOCAL: case OP_STORE:
            ok = c[1] < w->nlocals;
            break;
        case OP_FOR: case OP_NEXT:      /* two locals */
            ok = c[1] < w->nlocals && w->nlocals - c[1] > 1 && good_jump(w, starts, i + 2);
            break;
        case OP_JUMP: case OP_JZ:
            ok = good_jump(w, starts, i + 1);
            break;
        case OP_CONST:
            ok = c[1] < w->nconsts;
            break;
        case OP_CALL: case OP_PRIM: {   /* it may be the other kind here */
            const Word *u = word_at(in, c[1]);
            c[0] = u->prim ? OP_PRIM : OP_CALL;
            break; }
        case OP_GLOBAL: case OP_GSTORE:
            ok = word_at(in, c[1])->is_var;
            break;
        case OP_DEFERRED: case OP_DSTORE:
            ok = word_at(in, c[1])->is_deferred;
            break;
        case OP_SYNTAX:
            ok = c[1] < (uint32_t)vm_syntax_count();
            break;
        }
    }
    free(starts);
    return ok;
}

static void get_word_body(In *in, Word *w)
{
    char *file;
    uint32_t i, n;
    w->text = get_text(in);
    if (!*w->text) {
        free(w->text);
        w->text = NULL;
    }
    file = get_text(in);
    w->file = *file && !in->bad ? vm_file_intern(in->vm, file) : NULL;
    free(file);
    w->nparams = (uint32_t)get(in, 4);
    w->nlocals = (uint32_t)get(in, 4);
    n = (uint32_t)get(in, 4);
    if (w->nparams > w->nlocals || w->nlocals > LOCAL_CELLS || n > MAX_RESULTS + 1)
        in->bad = 1;
    w->nresults = (int)(n & 0xffff) - 1;
    n = get_count(in, 1);
    w->consts = vm_xrealloc(NULL, n * sizeof *w->consts);
    for (i = 0; i < n; i++)
        w->consts[w->nconsts++] = get_cell(in);
    get_code(in, w);
    n = get_count(in, 8);
    w->lines = vm_xrealloc(NULL, n * sizeof *w->lines);
    for (i = 0; i < n; i++) {
        w->lines[i].at = (uint32_t)get(in, 4);
        w->lines[i].line = (uint32_t)get(in, 4) & INT32_MAX;
    }
    w->nlines = w->linecap = n;
}

static int get_one_word(In *in)
{
    VM *vm = in->vm;
    uint32_t ns = (uint32_t)get(in, 4), k = in->nmade;
    char *name = get_text(in);
    int flags = (int)get(in, 1), kind = flags & (F_VAR | F_DEFERRED);
    Word *w;
    if (in->bad || ns <= NS_BUILTIN || ns >= in->nspaces || flags > F_ALL ||
        kind == (F_VAR | F_DEFERRED) || (kind && flags & F_IMMEDIATE) ||
        ((flags & F_ERASED) && (flags & F_NAMED)) || vm_check_name(vm, name)) {
        free(name);
        in->bad = 1;
        return -1;
    }
    w = vm_word_new(vm, in->spaces[ns], name);
    free(name);
    in->words[in->nmade++] = w;
    in->named[k] = (flags & F_NAMED) != 0;
    w->is_public = (flags & F_PUBLIC) != 0;
    w->immediate = (flags & F_IMMEDIATE) != 0;
    w->is_var = (flags & F_VAR) != 0;
    w->is_deferred = (flags & F_DEFERRED) != 0;
    w->erased = (flags & F_ERASED) != 0;
    w->took_stack = (flags & F_STACK) != 0;
    w->doc = get_text(in);
    w->doc_inside = (size_t)get(in, 4);
    if (!*w->doc && !w->doc_inside) {
        free(w->doc);
        w->doc = NULL;
    }
    w->value = get_cell(in);
    if (!w->is_var && w->value.tag != T_NIL && !(w->is_deferred && w->value.tag == T_WORD))
        in->bad = 1;
    if (kind) {
        w->code = vm_xrealloc(NULL, 3 * sizeof *w->code);
        w->code[0] = w->is_var ? OP_GLOBAL : OP_DEFERRED;
        w->code[1] = (uint32_t)vm->nwords + k;
        w->code[2] = OP_RET;
        w->ncode = 3;
        w->room = 1;
    } else
        get_word_body(in, w);
    return in->bad ? -1 : 0;
}

/* The newest word of that name that is built in or written in C, or -1.  In a
   namespace, a later definition may have taken its name. */
static int find_outside(const VM *vm, uint32_t ns, const char *name)
{
    int i = vm_dict_find(vm, ns, name);
    if (i >= 0 && is_outside(vm->words[i]))
        return i;
    for (i = (int)vm->nwords - 1; i >= 0; i--) {
        const Word *w = vm->words[i];
        if (w && w->ns == ns && w->prim && strcmp(w->name, name) == 0)
            break;
    }
    return i;
}

static int get_outside(In *in)
{
    VM *vm = in->vm;
    uint32_t i, n = get_count(in, 8);
    in->outside = vm_xrealloc(NULL, n * sizeof *in->outside);
    for (i = 0; i < n && !in->bad; i++) {
        uint32_t ns = (uint32_t)get(in, 4);
        char *name = get_text(in);
        int w = -1;
        if (in->bad || ns >= in->nspaces)
            in->bad = 1;
        else {
            w = find_outside(vm, in->spaces[ns], name);
            if (w < 0) {
                vm_error(vm, "%.80s needs the word %.40s:%.80s, which this program does not have",
                         in->file, vm->spaces[in->spaces[ns]].name, name);
                free(name);
                return -1;
            }
        }
        free(name);
        in->outside[i] = (uint32_t)w;
        in->noutside++;
    }
    return in->bad ? -1 : 0;
}

/* First every object, then what the arrays hold, as they may hold each other. */
static int get_objects(In *in)
{
    VM *vm = in->vm;
    uint32_t i, j, n = get_count(in, 5);
    in->objs = vm_xrealloc(NULL, n * sizeof *in->objs);
    for (i = 0; i < n; i++) {
        int is_array = (int)get(in, 1);
        uint32_t len = get_count(in, 1);
        if (in->bad || is_array > 1) {
            in->bad = 1;
            return -1;
        }
        if (is_array) {
            Arr *a = vm_arr_new(vm, len);
            if (!a)
                return -1;
            for (j = 0; j < len; j++) {
                a->v[j].tag = T_NIL;
                a->v[j].u.i = 0;
            }
            in->objs[i] = &a->h;
        } else {
            Str *s = vm_str_new(vm, len);
            if (!s)
                return -1;
            memcpy(s->s, in->p, len);
            in->p += len;
            in->objs[i] = &s->h;
        }
        in->nobjs++;
    }
    return 0;
}

static int get_contents(In *in)
{
    uint32_t i, j;
    for (i = 0; i < in->nobjs; i++)
        if (in->objs[i]->is_array) {
            Arr *a = (Arr *)in->objs[i];
            for (j = 0; j < a->len && !in->bad; j++)
                a->v[j] = get_cell(in);
        }
    return in->bad ? -1 : 0;
}

static int get_spaces(In *in)
{
    VM *vm = in->vm;
    uint32_t i, n = get_count(in, 5);
    in->spaces = vm_xrealloc(NULL, n * sizeof *in->spaces);
    in->gone = vm_xrealloc(NULL, n);
    for (i = 0; i < n && !in->bad; i++) {
        char *name = get_text(in);
        in->gone[i] = get(in, 1) != 0;
        if (in->bad || (strcmp(name, vm->spaces[NS_BUILTIN].name) == 0) != (i == NS_BUILTIN) ||
            vm_check_name(vm, name))
            in->bad = 1;
        else
            in->spaces[i] = vm_space_slot(vm, name, strlen(name));
        free(name);
        in->nspaces++;
    }
    return in->bad ? -1 : 0;
}

/* Read and check the whole file.  Nothing that can be seen is changed. */
static int read_image(In *in, const Str *s)
{
    uint32_t i, v, ops, syntax, n;
    const unsigned char *start = (const unsigned char *)s->s;
    size_t magic = strlen(MAGIC);
    if (s->len < magic + 20 || memcmp(s->s, MAGIC, magic) != 0) {
        in->bad = 1;
        return -1;
    }
    in->p = start + s->len - 8;
    in->end = start + s->len;
    if (get(in, 8) != checksum(s->s, s->len - 8)) {
        in->bad = 1;
        return -1;
    }
    in->p = start + magic;
    in->end -= 8;
    v = (uint32_t)get(in, 4);
    ops = (uint32_t)get(in, 4);
    syntax = (uint32_t)get(in, 4);
    if (v != IMAGE_VERSION || ops != OP_SYNTAX || syntax != (uint32_t)vm_syntax_count())
        return vm_error(in->vm, "%.120s was made by a different version of Forthright", in->file);
    if (get_spaces(in) || get_outside(in))
        return -1;
    if (get_objects(in))
        return -1;
    n = (uint32_t)get(in, 4);
    if (in->bad || n > (size_t)(in->end - in->p) / 10 || n > UINT32_MAX / 4 - in->vm->nwords) {
        in->bad = 1;
        return -1;
    }
    in->nwords = n;
    in->words = vm_xrealloc(NULL, n * sizeof *in->words);
    in->named = vm_xrealloc(NULL, n);
    if (get_contents(in))
        return -1;
    for (i = 0; i < n; i++)
        if (get_one_word(in))
            return -1;
    for (i = 0; i < n; i++)
        if (!in->words[i]->is_var && !in->words[i]->is_deferred && !good_code(in, in->words[i])) {
            in->bad = 1;
            return -1;
        }
    if (in->p != in->end) {
        in->bad = 1;
        return -1;
    }
    return 0;
}

/* Put what was read in place of the namespaces with the same names. */
static void install_image(In *in)
{
    VM *vm = in->vm;
    uint32_t i;
    for (i = NS_MAIN; i < in->nspaces; i++)
        if (!in->gone[i]) {
            vm_space_unname(vm, in->spaces[i]);
            vm->spaces[in->spaces[i]].gone = 0;
        }
    for (i = 0; i < in->nwords; i++) {
        uint32_t k = vm_dict_append(vm, in->words[i]);
        if (in->named[i])
            vm_dict_publish(vm, k);
    }
    in->nmade = 0;              /* they belong to the VM now */
    vm->last = NULL;
    vm_space_sweep(vm);
}

static void free_in(In *in, int failed)
{
    uint32_t i;
    size_t j;
    for (i = 0; i < in->nmade; i++)
        vm_word_free(in->words[i]);
    if (failed)                 /* arrays may hold each other */
        for (i = 0; i < in->nobjs; i++)
            if (in->objs[i]->is_array) {
                Arr *a = (Arr *)in->objs[i];
                for (j = 0; j < a->len; j++) {
                    Cell c = a->v[j];
                    a->v[j].tag = T_NIL;
                    RELEASE(c);
                }
            }
    for (i = 0; i < in->nobjs; i++) {
        Cell c = vm_cell_obj(in->objs[i]);
        RELEASE(c);
    }
    free(in->spaces);
    free(in->gone);
    free(in->outside);
    free(in->objs);
    free(in->words);
    free(in->named);
}

static int p_load_all(VM *vm)           /* file load-all */
{
    In in;
    Str *s;
    int rc;
    if (vm_space_busy(vm, "load-all"))
        return -1;
    memset(&in, 0, sizeof in);
    in.vm = vm;
    in.file = vm_file_name(vm, 1);
    s = in.file ? vm_read_file(vm, in.file) : NULL;
    if (!s)
        return -1;
    rc = read_image(&in, s);
    if (rc && in.bad)
        vm_error(vm, "%.120s was not made by save-all, or it is damaged", in.file);
    if (!rc)
        install_image(&in);
    free_in(&in, rc);
    vm_obj_free(&s->h);
    return rc ? -1 : vm_drop(vm, 1);
}

const Prim vm_image_prims[] = {
    { "save-all", p_save_all }, { "load-all", p_load_all }, { NULL, NULL }
};
