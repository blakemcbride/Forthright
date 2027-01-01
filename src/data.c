/* data.c - strings and arrays. */
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vm.h"

/* ---- creating and freeing -------------------------------------------------- */

static int too_big(VM *vm)
{
    vm_error(vm, "not enough memory, or the string or array is too long");
    return -1;
}

/* A string of n bytes, contents not set.  NULL (with an error) on failure. */
Str *vm_str_new(VM *vm, size_t n)
{
    Str *s = n <= MAX_LEN ? malloc(sizeof *s + n + 1) : NULL;
    if (!s) {
        too_big(vm);
        return NULL;
    }
    s->h.refs = 1;
    s->h.is_array = 0;
    s->len = n;
    s->s[n] = 0;
    return s;
}

/* An array of n cells, contents not set. */
Arr *vm_arr_new(VM *vm, size_t n)
{
    Arr *a = n <= MAX_CELLS ? malloc(sizeof *a) : NULL;
    Cell *v = a ? malloc((n ? n : 1) * sizeof *v) : NULL;
    if (!v) {
        free(a);
        too_big(vm);
        return NULL;
    }
    a->h.refs = 1;
    a->h.is_array = 1;
    a->len = n;
    a->cap = n ? n : 1;
    a->v = v;
    a->next = NULL;
    a->busy = 0;
    return a;
}

/* Free an object whose count has reached zero.  Arrays waiting to be freed
   are kept in a list, so deep nesting does not use up the C stack. */
void vm_obj_free(Obj *o)
{
    Arr *list;
    if (!o->is_array) {
        free(o);
        return;
    }
    list = (Arr *)o;
    while (list) {
        Arr *a = list;
        size_t i;
        list = a->next;
        for (i = 0; i < a->len; i++)
            if (IS_OBJ(a->v[i]) && --a->v[i].u.obj->refs == 0) {
                Obj *e = a->v[i].u.obj;
                if (e->is_array) {
                    ((Arr *)e)->next = list;
                    list = (Arr *)e;
                } else
                    free(e);
            }
        free(a->v);
        free(a);
    }
}

Cell vm_cell_obj(Obj *o)
{
    Cell c;
    c.u.i = 0;
    c.tag = o->is_array ? T_ARR : T_STR;
    c.u.obj = o;
    return c;
}

int vm_str_compare(const Str *a, const Str *b)
{
    size_t n = a->len < b->len ? a->len : b->len;
    int d = memcmp(a->s, b->s, n);
    return d ? d : (a->len > b->len) - (a->len < b->len);
}

/* ---- text form of a value ----------------------------------------------------- */

void vm_buf_add(Buf *b, const char *s, size_t n)
{
    if (b->cap - b->len < n) {
        b->cap = (b->len + n) * 2 + 64;
        b->s = vm_xrealloc(b->s, b->cap);
    }
    if (n)
        memcpy(b->s + b->len, s, n);
    b->len += n;
}

void vm_buf_text(Buf *b, const char *s)
{
    vm_buf_add(b, s, strlen(s));
}

/* The C library writes numbers the way the program's locale wants them.  Here
   they always have a point. */
void vm_plain_point(char *t)
{
    const char *point = localeconv()->decimal_point;
    size_t n = strlen(point);
    char *p = n ? strstr(t, point) : NULL;
    if (p) {
        *p = '.';
        memmove(p + 1, p + n, strlen(p + n) + 1);
    }
}

static void add_quoted(Buf *b, const Str *s)
{
    size_t i;
    vm_buf_add(b, "\"", 1);
    for (i = 0; i < s->len; i++) {
        unsigned char ch = (unsigned char)s->s[i];
        char t[8];
        if (ch == '\n')
            vm_buf_text(b, "\\n");
        else if (ch == '\t')
            vm_buf_text(b, "\\t");
        else if (ch == '"' || ch == '\\') {
            t[0] = '\\';
            t[1] = (char)ch;
            vm_buf_add(b, t, 2);
        } else if (ch < 32 || ch == 127) {
            snprintf(t, sizeof t, "\\x%02x", (unsigned)ch);
            vm_buf_text(b, t);
        } else
            vm_buf_add(b, s->s + i, 1);
    }
    vm_buf_add(b, "\"", 1);
}

/* Append the way c would be written in source.  An array inside itself, or
   nested very deeply, is shown as [...].  Stops when the text is longer than a
   string can be: an array that holds the same one many times over may have a text
   that no memory could hold. */
void vm_buf_cell(Buf *b, const VM *vm, Cell c, int depth)
{
    char t[48];
    switch (c.tag) {
    case T_INT:
        snprintf(t, sizeof t, "%lld", (long long)c.u.i);
        vm_buf_text(b, t);
        break;
    case T_FLOAT: {             /* shortest form that reads back the same */
        int p;
        if (c.u.f != c.u.f) {   /* some systems would print -nan */
            vm_buf_text(b, "nan");
            break;
        }
        for (p = 15; p <= 17; p++) {
            snprintf(t, sizeof t, "%.*g", p, c.u.f);
            if (strtod(t, NULL) == c.u.f)
                break;
        }
        vm_plain_point(t);
        if (!strpbrk(t, ".en"))         /* also skips inf and nan */
            strcat(t, ".0");
        vm_buf_text(b, t);
        break; }
    case T_NIL:
        vm_buf_text(b, "nil");
        break;
    case T_WORD:
        vm_buf_text(b, "<word ");
        vm_buf_text(b, vm->words[c.u.word]->full);
        vm_buf_text(b, ">");
        break;
    case T_STR:
        add_quoted(b, (Str *)c.u.obj);
        break;
    case T_ARR: {
        Arr *a = (Arr *)c.u.obj;
        size_t i;
        if (a->busy || depth > 100) {
            vm_buf_text(b, "[...]");
            break;
        }
        a->busy = 1;
        vm_buf_text(b, "[ ");
        for (i = 0; i < a->len && b->len <= MAX_LEN; i++) {
            vm_buf_cell(b, vm, a->v[i], depth + 1);
            vm_buf_text(b, " ");
        }
        vm_buf_text(b, "]");
        a->busy = 0;
        break; }
    default:
        vm_buf_text(b, "<array start>");
    }
}

/* ---- operations also used by the interpreter ------------------------------------- */

static int index_error(VM *vm, int64_t i, size_t len)
{
    if (!len)
        return vm_error(vm, "index %lld is out of range: it is empty", (long long)i);
    return vm_error(vm, "index %lld is outside 0 to %lld",
                    (long long)i, (long long)len - 1);
}

/* seq index at: an array element, or a byte of a string as an integer. */
int vm_seq_at(VM *vm, Cell seq, Cell idx, Cell *r)
{
    size_t len;
    if (!IS_OBJ(seq) || idx.tag != T_INT)
        return vm_error(vm, "cannot use at on %s and %s", vm_type_name(seq), vm_type_name(idx));
    len = seq.tag == T_ARR ? ((Arr *)seq.u.obj)->len : ((Str *)seq.u.obj)->len;
    if (idx.u.i < 0 || (uint64_t)idx.u.i >= len)
        return index_error(vm, idx.u.i, len);
    if (seq.tag == T_ARR) {
        *r = ((Arr *)seq.u.obj)->v[idx.u.i];
        RETAIN(*r);
    } else
        *r = vm_cell_int((unsigned char)((Str *)seq.u.obj)->s[idx.u.i]);
    return 0;
}

/* value array index put.  Takes over the caller's reference to the value. */
int vm_arr_put(VM *vm, Cell value, Cell arr, Cell idx)
{
    Arr *a;
    Cell old;
    if (arr.tag != T_ARR || idx.tag != T_INT)
        return vm_error(vm, "cannot use put on %s and %s", vm_type_name(arr), vm_type_name(idx));
    a = (Arr *)arr.u.obj;
    if (idx.u.i < 0 || (uint64_t)idx.u.i >= a->len)
        return index_error(vm, idx.u.i, a->len);
    old = a->v[idx.u.i];
    a->v[idx.u.i] = value;
    RELEASE(old);
    return 0;
}

/* Gather everything above the last [ into an array. */
int vm_arr_gather(VM *vm)
{
    Cell *m = vm->sp;
    size_t n;
    Arr *a;
    do {
        if (m == vm->stack)
            return vm_error(vm, "the start of the array is no longer on the stack");
        m--;
    } while (m->tag != T_MARK);
    n = (size_t)(vm->sp - m - 1);
    a = vm_arr_new(vm, n);
    if (!a)
        return -1;
    memcpy(a->v, m + 1, n * sizeof *m);
    *m = vm_cell_obj(&a->h);
    vm->sp = m + 1;
    return 0;
}

/* ---- words -------------------------------------------------------------------------- */

int vm_wrong(VM *vm, const char *name, Cell c)
{
    return vm_error(vm, "cannot use %s on %s", name, vm_type_name(c));
}

/* Replace the top n cells by c. */
int vm_result(VM *vm, int n, Cell c)
{
    while (n-- > 0) {
        vm->sp--;
        RELEASE(*vm->sp);
    }
    *vm->sp++ = c;
    return 0;
}

static int p_len(VM *vm)
{
    if (vm_need(vm, "len", 1))
        return -1;
    if (!IS_OBJ(TOP(1)))
        return vm_wrong(vm, "len", TOP(1));
    return vm_result(vm, 1, vm_cell_int((int64_t)(TOP(1).tag == T_STR ? STR(TOP(1))->len
                                                              : ARR(TOP(1))->len)));
}

static Arr *arr_part(VM *vm, const Arr *a, size_t from, size_t n, size_t extra)
{
    Arr *r = vm_arr_new(vm, n + extra);
    size_t i;
    if (r) {
        for (i = 0; i < n; i++) {
            r->v[i] = a->v[from + i];
            RETAIN(r->v[i]);
        }
        r->len = n;
    }
    return r;
}

/* a b & joins two strings or two arrays into a new one. */
static int p_join2(VM *vm)
{
    Cell a, b;
    if (vm_need(vm, "&", 2))
        return -1;
    a = TOP(2);
    b = TOP(1);
    if (a.tag == T_STR && b.tag == T_STR) {
        Str *s = vm_str_new(vm, STR(a)->len + STR(b)->len);
        if (!s)
            return -1;
        memcpy(s->s, STR(a)->s, STR(a)->len);
        memcpy(s->s + STR(a)->len, STR(b)->s, STR(b)->len);
        return vm_result(vm, 2, vm_cell_obj(&s->h));
    }
    if (a.tag == T_ARR && b.tag == T_ARR) {
        Arr *r = arr_part(vm, ARR(a), 0, ARR(a)->len, ARR(b)->len);
        size_t i;
        if (!r)
            return -1;
        for (i = 0; i < ARR(b)->len; i++) {
            r->v[r->len] = ARR(b)->v[i];
            RETAIN(r->v[r->len]);
            r->len++;
        }
        return vm_result(vm, 2, vm_cell_obj(&r->h));
    }
    return vm_error(vm, "cannot use & on %s and %s", vm_type_name(a), vm_type_name(b));
}

/* seq from to slice: the part from "from" up to but not including "to". */
static int p_slice(VM *vm)
{
    size_t len, from, n;
    Cell q;
    if (vm_need(vm, "slice", 3))
        return -1;
    q = TOP(3);
    if (!IS_OBJ(q))
        return vm_wrong(vm, "slice", q);
    if (TOP(2).tag != T_INT || TOP(1).tag != T_INT)
        return vm_wrong(vm, "slice", TOP(TOP(2).tag != T_INT ? 2 : 1));
    len = q.tag == T_STR ? STR(q)->len : ARR(q)->len;
    if (TOP(2).u.i < 0 || TOP(2).u.i > TOP(1).u.i || (uint64_t)TOP(1).u.i > len)
        return vm_error(vm, "slice %lld to %lld is outside 0 to %lld",
                        (long long)TOP(2).u.i, (long long)TOP(1).u.i, (long long)len);
    from = (size_t)TOP(2).u.i;
    n = (size_t)TOP(1).u.i - from;
    if (q.tag == T_STR) {
        Str *s = vm_str_new(vm, n);
        if (!s)
            return -1;
        memcpy(s->s, STR(q)->s + from, n);
        return vm_result(vm, 3, vm_cell_obj(&s->h));
    } else {
        Arr *a = arr_part(vm, ARR(q), from, n, 0);
        return a ? vm_result(vm, 3, vm_cell_obj(&a->h)) : -1;
    }
}

/* n x array: n copies of x. */
static int p_array(VM *vm)
{
    Arr *a;
    size_t i, n;
    Cell x;
    if (vm_need(vm, "array", 2))
        return -1;
    if (TOP(2).tag != T_INT)
        return vm_wrong(vm, "array", TOP(2));
    if (TOP(2).u.i < 0 || (uint64_t)TOP(2).u.i > MAX_LEN)
        return vm_error(vm, "an array cannot have %lld elements", (long long)TOP(2).u.i);
    n = (size_t)TOP(2).u.i;
    a = vm_arr_new(vm, n);
    if (!a)
        return -1;
    x = TOP(1);
    for (i = 0; i < n; i++)
        a->v[i] = x;
    if (IS_OBJ(x))
        x.u.obj->refs += n;
    return vm_result(vm, 2, vm_cell_obj(&a->h));
}

static int p_copy(VM *vm)
{
    Arr *a;
    if (vm_need(vm, "copy", 1))
        return -1;
    if (TOP(1).tag != T_ARR)
        return vm_wrong(vm, "copy", TOP(1));
    a = arr_part(vm, ARR(TOP(1)), 0, ARR(TOP(1))->len, 0);
    return a ? vm_result(vm, 1, vm_cell_obj(&a->h)) : -1;
}

/* Takes over the caller's reference to x if it succeeds. */
int vm_arr_push(VM *vm, Arr *a, Cell x)
{
    if (a->len == a->cap) {
        size_t cap = a->cap <= MAX_CELLS / 2 ? a->cap * 2 : MAX_CELLS;
        Cell *v = a->cap < MAX_CELLS ? realloc(a->v, cap * sizeof *v) : NULL;
        if (!v)
            return too_big(vm);
        a->v = v;
        a->cap = cap;
    }
    a->v[a->len++] = x;
    return 0;
}

/* x array push */
static int p_push(VM *vm)
{
    if (vm_need(vm, "push", 2))
        return -1;
    if (TOP(1).tag != T_ARR)
        return vm_wrong(vm, "push", TOP(1));
    if (vm_arr_push(vm, ARR(TOP(1)), TOP(2)))
        return -1;
    vm->sp -= 2;
    RELEASE(vm->sp[1]);
    return 0;
}

/* array pop */
static int p_pop(VM *vm)
{
    Arr *a;
    if (vm_need(vm, "pop", 1))
        return -1;
    if (TOP(1).tag != T_ARR)
        return vm_wrong(vm, "pop", TOP(1));
    a = ARR(TOP(1));
    if (!a->len)
        return vm_error(vm, "pop from an empty array");
    a->len--;
    return vm_result(vm, 1, a->v[a->len]);
}

/* array separator join: one string from an array of strings. */
static int p_join(VM *vm)
{
    const Arr *a;
    const Str *sep;
    Str *s;
    size_t i, n = 0;
    char *p;
    if (vm_need(vm, "join", 2))
        return -1;
    if (TOP(2).tag != T_ARR || TOP(1).tag != T_STR)
        return vm_error(vm, "cannot use join on %s and %s",
                        vm_type_name(TOP(2)), vm_type_name(TOP(1)));
    a = ARR(TOP(2));
    sep = STR(TOP(1));
    for (i = 0; i < a->len && n <= MAX_LEN; i++) {
        if (a->v[i].tag != T_STR)
            return vm_error(vm, "join found %s in the array", vm_type_name(a->v[i]));
        n += STR(a->v[i])->len + (i ? sep->len : 0);
    }
    s = vm_str_new(vm, n);
    if (!s)
        return -1;
    p = s->s;
    for (i = 0; i < a->len; i++) {
        if (i) {
            memcpy(p, sep->s, sep->len);
            p += sep->len;
        }
        memcpy(p, STR(a->v[i])->s, STR(a->v[i])->len);
        p += STR(a->v[i])->len;
    }
    return vm_result(vm, 2, vm_cell_obj(&s->h));
}

int vm_result_text(VM *vm, int n, const char *t, size_t len)
{
    Str *s = vm_str_new(vm, len);
    if (!s)
        return -1;
    if (len)
        memcpy(s->s, t, len);
    return vm_result(vm, n, vm_cell_obj(&s->h));
}

static int p_str(VM *vm)        /* any value to its text */
{
    Buf b = { NULL, 0, 0 };
    int rc;
    if (vm_need(vm, "str", 1))
        return -1;
    if (TOP(1).tag == T_STR)
        return 0;
    vm_buf_cell(&b, vm, TOP(1), 0);
    rc = vm_result_text(vm, 1, b.s, b.len);
    free(b.s);
    return rc;
}

static int p_num(VM *vm)        /* text to a number, or nil */
{
    Cell c;
    const Str *s;
    if (vm_need(vm, "num", 1))
        return -1;
    if (TOP(1).tag != T_STR)
        return vm_wrong(vm, "num", TOP(1));
    s = STR(TOP(1));
    if (strlen(s->s) != s->len || vm_parse_number(s->s, &c) <= 0) {
        c.tag = T_NIL;
        c.u.i = 0;
    }
    return vm_result(vm, 1, c);
}

static int p_chr(VM *vm)        /* byte value to a one-byte string */
{
    char ch;
    if (vm_need(vm, "chr", 1))
        return -1;
    if (TOP(1).tag != T_INT)
        return vm_wrong(vm, "chr", TOP(1));
    if (TOP(1).u.i < 0 || TOP(1).u.i > 255)
        return vm_error(vm, "chr needs a value from 0 to 255");
    ch = (char)TOP(1).u.i;
    return vm_result_text(vm, 1, &ch, 1);
}

static int p_type(VM *vm)
{
    const char *t;
    if (vm_need(vm, "type", 1))
        return -1;
    t = vm_type_name(TOP(1));
    return vm_result_text(vm, 1, t, strlen(t));
}

const Prim vm_data_prims[] = {
    { "len", p_len }, { "&", p_join2 }, { "slice", p_slice },
    { "array", p_array }, { "copy", p_copy }, { "push", p_push },
    { "pop", p_pop }, { "join", p_join }, { "str", p_str }, { "num", p_num },
    { "chr", p_chr }, { "type", p_type }, { NULL, NULL }
};
