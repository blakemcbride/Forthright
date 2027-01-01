/* text.c - searching, splitting, formatting and sorting. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vm.h"

/* The top n cells must all be strings. */
static int strings(VM *vm, const char *name, int n)
{
    int i;
    if (vm_need(vm, name, n))
        return -1;
    for (i = n; i > 0; i--)
        if (TOP(i).tag != T_STR)
            return vm_wrong(vm, name, TOP(i));
    return 0;
}

static Cell flag(int f)
{
    return vm_cell_int(f ? -1 : 0);
}

/* Where n occurs in s at or after from, or MAX_LEN + 1. */
static size_t search(const Str *s, const Str *n, size_t from)
{
    while (from <= s->len && s->len - from >= n->len) {
        const char *p;
        if (!n->len)
            return from;
        p = memchr(s->s + from, n->s[0], s->len - from - n->len + 1);
        if (!p)
            break;
        from = (size_t)(p - s->s);
        if (memcmp(p, n->s, n->len) == 0)
            return from;
        from++;
    }
    return MAX_LEN + 1;
}

/* string part find, or array value find: the first position, or nil. */
static int p_find(VM *vm)
{
    size_t i;
    Cell r;
    if (vm_need(vm, "find", 2))
        return -1;
    if (TOP(2).tag == T_ARR) {
        const Arr *a = ARR(TOP(2));
        for (i = 0; i < a->len && !vm_equal(a->v[i], TOP(1)); i++)
            ;
        if (i == a->len)
            i = MAX_LEN + 1;
    } else {
        if (strings(vm, "find", 2))
            return -1;
        i = search(STR(TOP(2)), STR(TOP(1)), 0);
    }
    r = vm_cell_int((int64_t)i);
    if (i > MAX_LEN)
        r.tag = T_NIL;
    return vm_result(vm, 2, r);
}

static int p_starts(VM *vm)
{
    const Str *s, *p;
    if (strings(vm, "starts?", 2))
        return -1;
    s = STR(TOP(2));
    p = STR(TOP(1));
    return vm_result(vm, 2, flag(s->len >= p->len && !memcmp(s->s, p->s, p->len)));
}

static int p_ends(VM *vm)
{
    const Str *s, *p;
    if (strings(vm, "ends?", 2))
        return -1;
    s = STR(TOP(2));
    p = STR(TOP(1));
    return vm_result(vm, 2, flag(s->len >= p->len &&
                                 !memcmp(s->s + s->len - p->len, p->s, p->len)));
}

/* Add bytes to an array of strings. */
static int add_piece(VM *vm, Arr *a, const char *s, size_t n)
{
    Str *o = vm_str_new(vm, n);
    if (!o)
        return -1;
    if (n)
        memcpy(o->s, s, n);
    if (vm_arr_push(vm, a, vm_cell_obj(&o->h))) {
        vm_obj_free(&o->h);
        return -1;
    }
    return 0;
}

static int p_split(VM *vm)
{
    const Str *s, *sep;
    size_t from = 0, at;
    Arr *a;
    if (strings(vm, "split", 2))
        return -1;
    s = STR(TOP(2));
    sep = STR(TOP(1));
    if (!sep->len)
        return vm_error(vm, "split needs a separator that is not empty");
    a = vm_arr_new(vm, 0);
    if (!a)
        return -1;
    while ((at = search(s, sep, from)) <= MAX_LEN) {
        if (add_piece(vm, a, s->s + from, at - from))
            goto fail;
        from = at + sep->len;
    }
    if (add_piece(vm, a, s->s + from, s->len - from))
        goto fail;
    return vm_result(vm, 2, vm_cell_obj(&a->h));
fail:
    vm_obj_free(&a->h);
    return -1;
}

/* How many bytes the character at s has, of the n that are left; 1 if they are not
   valid UTF-8. */
static size_t char_len(const unsigned char *s, size_t n)
{
    size_t len = s[0] < 0xc2 ? 1 : s[0] < 0xe0 ? 2 : s[0] < 0xf0 ? 3 : s[0] < 0xf5 ? 4 : 1, k;
    if (len > n)
        return 1;
    for (k = 1; k < len; k++)
        if ((s[k] & 0xc0) != 0x80)
            return 1;
    if ((s[0] == 0xe0 && s[1] < 0xa0) || (s[0] == 0xf0 && s[1] < 0x90) ||  /* too long */
        (s[0] == 0xed && s[1] > 0x9f) ||        /* half of a pair in UTF-16 */
        (s[0] == 0xf4 && s[1] > 0x8f))          /* above 10FFFF */
        return 1;
    return len;
}

/* The characters of UTF-8 text, as strings.  A byte that is not part of valid
   text becomes a string of its own. */
static int p_chars(VM *vm)
{
    const Str *s;
    size_t i = 0;
    Arr *a;
    if (strings(vm, "chars", 1))
        return -1;
    s = STR(TOP(1));
    a = vm_arr_new(vm, 0);
    if (!a)
        return -1;
    while (i < s->len) {
        size_t n = char_len((const unsigned char *)s->s + i, s->len - i);
        if (add_piece(vm, a, s->s + i, n)) {
            vm_obj_free(&a->h);
            return -1;
        }
        i += n;
    }
    return vm_result(vm, 1, vm_cell_obj(&a->h));
}

/* string old new replace */
static int p_replace(VM *vm)
{
    const Str *s, *old, *new;
    size_t from = 0, at;
    uint64_t len, count = 0;
    Str *r;
    char *p;
    if (strings(vm, "replace", 3))
        return -1;
    s = STR(TOP(3));
    old = STR(TOP(2));
    new = STR(TOP(1));
    if (!old->len)
        return vm_error(vm, "replace cannot look for an empty string");
    while ((at = search(s, old, from)) <= MAX_LEN) {
        count++;
        from = at + old->len;
    }
    len = s->len - count * old->len + count * new->len;
    r = vm_str_new(vm, len > MAX_LEN ? MAX_LEN + 1 : (size_t)len);
    if (!r)
        return -1;
    p = r->s;
    from = 0;
    while ((at = search(s, old, from)) <= MAX_LEN) {
        memcpy(p, s->s + from, at - from);
        p += at - from;
        memcpy(p, new->s, new->len);
        p += new->len;
        from = at + old->len;
    }
    memcpy(p, s->s + from, s->len - from);
    return vm_result(vm, 3, vm_cell_obj(&r->h));
}

static int p_trim(VM *vm)
{
    const Str *s;
    size_t a = 0, b;
    if (strings(vm, "trim", 1))
        return -1;
    s = STR(TOP(1));
    b = s->len;
    while (a < b && vm_is_space(s->s[a]))
        a++;
    while (b > a && vm_is_space(s->s[b - 1]))
        b--;
    return vm_result_text(vm, 1, s->s + a, b - a);
}

/* Change letters between lo and hi by d.  Only A to Z have case here. */
static int recase(VM *vm, const char *name, char lo, char hi, int d)
{
    const Str *s;
    Str *r;
    size_t i;
    if (strings(vm, name, 1))
        return -1;
    s = STR(TOP(1));
    r = vm_str_new(vm, s->len);
    if (!r)
        return -1;
    for (i = 0; i < s->len; i++)
        r->s[i] = (char)(s->s[i] >= lo && s->s[i] <= hi ? s->s[i] + d : s->s[i]);
    return vm_result(vm, 1, vm_cell_obj(&r->h));
}
static int p_upper(VM *vm) { return recase(vm, "upper", 'a', 'z', 'A' - 'a'); }
static int p_lower(VM *vm) { return recase(vm, "lower", 'A', 'Z', 'a' - 'A'); }

/* Check for "string integer" or "number integer" on the stack. */
static int with_count(VM *vm, const char *name, int64_t max)
{
    if (vm_need(vm, name, 2))
        return -1;
    if (TOP(1).tag != T_INT)
        return vm_wrong(vm, name, TOP(1));
    if (TOP(1).u.i < 0 || TOP(1).u.i > max)
        return vm_error(vm, "%s cannot use a size of %lld", name, (long long)TOP(1).u.i);
    return 0;
}

static int pad(VM *vm, const char *name, int left)
{
    const Str *s;
    Str *r;
    size_t w, gap;
    if (with_count(vm, name, (int64_t)MAX_LEN))
        return -1;
    if (TOP(2).tag != T_STR)
        return vm_wrong(vm, name, TOP(2));
    s = STR(TOP(2));
    w = (size_t)TOP(1).u.i;
    gap = w > s->len ? w - s->len : 0;
    r = vm_str_new(vm, s->len + gap);
    if (!r)
        return -1;
    memset(r->s + (left ? 0 : s->len), ' ', gap);
    memcpy(r->s + (left ? gap : 0), s->s, s->len);
    return vm_result(vm, 2, vm_cell_obj(&r->h));
}
static int p_pad_left(VM *vm)  { return pad(vm, "pad-left", 1); }
static int p_pad_right(VM *vm) { return pad(vm, "pad-right", 0); }

/* number digits fixed: text with that many decimals. */
static int p_fixed(VM *vm)
{
    char b[512];                /* the largest double has 309 digits */
    double d;
    if (with_count(vm, "fixed", 100) || vm_get_float(vm, 2, &d))
        return -1;
    if (TOP(2).tag == T_INT) {      /* a float could not hold every integer */
        int n = (int)TOP(1).u.i;
        size_t len = (size_t)snprintf(b, sizeof b, "%lld", (long long)TOP(2).u.i);
        if (n) {
            b[len++] = '.';
            memset(b + len, '0', (size_t)n);
        }
        return vm_result_text(vm, 2, b, len + (size_t)n);
    }
    if (d != d)                     /* some systems would print -nan */
        return vm_result_text(vm, 2, "nan", 3);
    snprintf(b, sizeof b, "%.*f", (int)TOP(1).u.i, d);
    vm_plain_point(b);
    return vm_result_text(vm, 2, b, strlen(b));
}

/* A sorted copy.  Merge sort: equal elements keep their order. */
static int p_sort(VM *vm)
{
    const Arr *a;
    Arr *r;
    Cell *from, *to, *spare;
    size_t i, n, width;
    if (vm_need(vm, "sort", 1))
        return -1;
    if (TOP(1).tag != T_ARR)
        return vm_wrong(vm, "sort", TOP(1));
    a = ARR(TOP(1));
    n = a->len;
    for (i = 0; i < n; i++) {
        int text = a->v[i].tag == T_STR;
        if (!text && a->v[i].tag != T_INT && a->v[i].tag != T_FLOAT)
            return vm_error(vm, "sort cannot order %s; use sort-by", vm_type_name(a->v[i]));
        if (text != (a->v[0].tag == T_STR))
            return vm_error(vm, "sort cannot order a mixture of strings and numbers");
    }
    r = vm_arr_new(vm, n);
    spare = r ? malloc((n ? n : 1) * sizeof *spare) : NULL;
    if (!spare) {
        if (r) {
            r->len = 0;
            vm_obj_free(&r->h);
        }
        return vm_error(vm, "not enough memory to sort");
    }
    for (i = 0; i < n; i++) {
        r->v[i] = a->v[i];
        RETAIN(r->v[i]);
    }
    from = r->v;
    to = spare;
    for (width = 1; width < n; width *= 2) {
        Cell *t;
        for (i = 0; i < n; i += 2 * width) {
            size_t x = i, xe = i + width < n ? i + width : n;
            size_t y = xe, ye = xe + width < n ? xe + width : n, k = i;
            while (x < xe && y < ye)
                to[k++] = vm_less(from[y], from[x]) ? from[y++] : from[x++];
            while (x < xe)
                to[k++] = from[x++];
            while (y < ye)
                to[k++] = from[y++];
        }
        t = from;
        from = to;
        to = t;
    }
    if (from != r->v)
        memcpy(r->v, from, n * sizeof *from);
    free(spare);
    return vm_result(vm, 1, vm_cell_obj(&r->h));
}

const Prim vm_text_prims[] = {
    { "find", p_find }, { "starts?", p_starts }, { "ends?", p_ends },
    { "split", p_split }, { "chars", p_chars }, { "replace", p_replace },
    { "trim", p_trim }, { "upper", p_upper }, { "lower", p_lower },
    { "pad-left", p_pad_left }, { "pad-right", p_pad_right },
    { "fixed", p_fixed }, { "sort", p_sort }, { NULL, NULL }
};
