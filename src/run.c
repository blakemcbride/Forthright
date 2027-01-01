/* run.c - the inner interpreter. */
#include <math.h>
#include <string.h>
#include "vm.h"

static const char *const bin_names[B_COUNT] = {
    "+", "-", "*", "<", ">", "<=", ">=", "=", "<>"
};

/* ---- the uncommon cases of the binary operators ----------------------- */

static int is_num(Cell c)
{
    return c.tag == T_INT || c.tag == T_FLOAT;
}

static double as_float(Cell c)
{
    return c.tag == T_INT ? (double)c.u.i : c.u.f;
}

static int bad_types(VM *vm, const char *op, Cell a, Cell b)
{
    return vm_error(vm, "cannot use %s on %s and %s", op, vm_type_name(a), vm_type_name(b));
}

static int overflow(VM *vm, const char *op)
{
    return vm_error(vm, "integer overflow in %s", op);
}

/* Mixed or non-numeric arithmetic. */
static int arith_slow(VM *vm, int op, Cell a, Cell b, Cell *r)
{
    double x, y;
    if (!is_num(a) || !is_num(b))
        return bad_types(vm, bin_names[op], a, b);
    x = as_float(a);
    y = as_float(b);
    *r = vm_cell_float(op == B_ADD ? x + y : op == B_SUB ? x - y : x * y);
    return 0;
}

/* -1, 0 or 1 as i is less than, equal to or greater than d, which is a number.
   Making i a float could round it. */
static int compare_mixed(int64_t i, double d)
{
    int64_t whole;
    if (d >= 9223372036854775808.0)
        return -1;
    if (d < -9223372036854775808.0)
        return 1;
    whole = (int64_t)d;
    if (i != whole)
        return i < whole ? -1 : 1;
    return (d < (double)whole) - (d > (double)whole);
}

/* Mixed or non-numeric comparison: 0 or 1, or -1 on error. */
static int compare_slow(VM *vm, int op, Cell a, Cell b)
{
    if (is_num(a) && is_num(b)) {
        double x = as_float(a), y = as_float(b);
        if (a.tag != b.tag && x == x && y == y) {
            x = a.tag == T_INT ? compare_mixed(a.u.i, y) : -compare_mixed(b.u.i, x);
            y = 0;
        }
        switch (op) {
        case B_LT: return x < y;
        case B_GT: return x > y;
        case B_LE: return x <= y;
        case B_GE: return x >= y;
        case B_EQ: return x == y;
        default:   return x != y;
        }
    }
    if (a.tag == T_STR && b.tag == T_STR) {
        int d = vm_str_compare((Str *)a.u.obj, (Str *)b.u.obj);
        switch (op) {
        case B_LT: return d < 0;
        case B_GT: return d > 0;
        case B_LE: return d <= 0;
        case B_GE: return d >= 0;
        case B_EQ: return d == 0;
        default:   return d != 0;
        }
    }
    if (op == B_EQ || op == B_NE) {     /* arrays: is it the same array? */
        int same = a.tag == b.tag &&
            (a.tag == T_NIL || a.tag == T_MARK ||
             (a.tag == T_WORD ? a.u.word == b.u.word : a.u.obj == b.u.obj));
        return same == (op == B_EQ);
    }
    return bad_types(vm, bin_names[op], a, b);
}

int vm_equal(Cell a, Cell b)
{
    if (a.tag == T_INT && b.tag == T_INT)
        return a.u.i == b.u.i;
    return compare_slow(NULL, B_EQ, a, b);      /* = never fails */
}

int vm_less(Cell a, Cell b)
{
    if (a.tag == T_INT && b.tag == T_INT)
        return a.u.i < b.u.i;
    return compare_slow(NULL, B_LT, a, b);
}

static int fits32(int64_t v)
{
    return v >= INT32_MIN && v <= INT32_MAX;
}

/* Would a * b overflow? */
static int mul_overflows(int64_t a, int64_t b)
{
    if (a == 0 || b == 0)
        return 0;
    if (a > 0)
        return b > 0 ? a > INT64_MAX / b : b < INT64_MIN / a;
    return b > 0 ? a < INT64_MIN / b : b < INT64_MAX / a;
}

static int divide(VM *vm, int mod, Cell a, Cell b, Cell *r)
{
    if (a.tag == T_INT && b.tag == T_INT) {
        if (b.u.i == 0)
            return vm_error(vm, "division by zero");
        if (b.u.i == -1) {              /* INT64_MIN / -1 does not fit */
            if (!mod && a.u.i == INT64_MIN)
                return overflow(vm, "/");
            *r = vm_cell_int(mod ? 0 : -a.u.i);
        } else
            *r = vm_cell_int(mod ? a.u.i % b.u.i : a.u.i / b.u.i);
        return 0;
    }
    if (!is_num(a) || !is_num(b))
        return bad_types(vm, mod ? "mod" : "/", a, b);
    *r = vm_cell_float(mod ? fmod(as_float(a), as_float(b)) : as_float(a) / as_float(b));
    return 0;
}

/* ---- building blocks for the merged instructions ---------------------- */

/* Copy a cell one field at a time.  Copying the struct whole reads 16 bytes
   that were just written as two smaller pieces, which stalls the processor. */
#define COPY(d, s)  ((d).tag = (s).tag, (d).u.i = (s).u.i)

#define NEED(n)     do { if (sp - vm->stack < (n)) goto underflow; } while (0)
#define FAIL_IF(e)  do { if (e) goto fail; } while (0)

/* Fetch operands a and b; how many came from the stack; operand words used. */
#define FETCH_SS    NEED(2); COPY(a, sp[-2]); COPY(b, sp[-1]);
#define FETCH_SL    NEED(1); COPY(a, sp[-1]); COPY(b, lp[ip[0]]);
#define FETCH_SI    NEED(1); COPY(a, sp[-1]); b = cell_imm(ip[0]);
#define FETCH_LL    COPY(a, lp[ip[0]]); COPY(b, lp[ip[1]]);
#define FETCH_LI    COPY(a, lp[ip[0]]); b = cell_imm(ip[1]);
#define POPS_SS 2
#define POPS_SL 1
#define POPS_SI 1
#define POPS_LL 0
#define POPS_LI 0
#define ARGS_SS 0
#define ARGS_SL 1
#define ARGS_SI 1
#define ARGS_LL 2
#define ARGS_LI 2

#define BOTH_INT    ((a.tag | b.tag) == 0)
#define BOTH_FLOAT  (a.tag == T_FLOAT && b.tag == T_FLOAT)

/* Conversion of an out-of-range unsigned value back to int64_t is
   implementation-defined, not undefined; every known compiler wraps. */
#define INT_ADD \
    r.u.i = (int64_t)((uint64_t)a.u.i + (uint64_t)b.u.i); \
    if (((a.u.i ^ r.u.i) & (b.u.i ^ r.u.i)) < 0) { overflow(vm, "+"); goto fail; }
#define INT_SUB \
    r.u.i = (int64_t)((uint64_t)a.u.i - (uint64_t)b.u.i); \
    if (((a.u.i ^ b.u.i) & (a.u.i ^ r.u.i)) < 0) { overflow(vm, "-"); goto fail; }
#define INT_MUL \
    if (!(fits32(a.u.i) && fits32(b.u.i)) && mul_overflows(a.u.i, b.u.i)) { \
        overflow(vm, "*"); goto fail; } \
    r.u.i = a.u.i * b.u.i;

#define ARITH(NAME, SYM) \
    if (BOTH_INT) { r.tag = T_INT; INT_##NAME } \
    else if (BOTH_FLOAT) { r.tag = T_FLOAT; r.u.f = a.u.f SYM b.u.f; } \
    else FAIL_IF(arith_slow(vm, B_##NAME, a, b, &r));

#define COMPARE(NAME, SYM, POPS) \
    if (BOTH_INT) cond = a.u.i SYM b.u.i; \
    else if (BOTH_FLOAT) cond = a.u.f SYM b.u.f; \
    else { \
        cond = compare_slow(vm, B_##NAME, a, b); \
        FAIL_IF(cond < 0); \
        if (POPS > 0) RELEASE(a); \
        if (POPS > 1) RELEASE(b); \
    }

/* Every taken jump and every return re-checks that the rest of the word has
   room to push; between two checks each instruction runs at most once. */
#define CHECK_ROOM  do { if (sp > roomy) goto overflowed; } while (0)
#define TAKE_JUMP   do { ip += (int32_t)*ip + 1; \
                         if (sp > roomy) goto jump_overflowed; } while (0)

#define ARITH_CASES(NAME, SYM, M) \
    case OP_BIN(B_##NAME, M_##M): { \
        Cell a, b, r; \
        FETCH_##M ARITH(NAME, SYM) \
        sp -= POPS_##M; \
        COPY(*sp, r); sp++; \
        ip += ARGS_##M; \
        break; } \
    case OP_BINST(B_##NAME, M_##M): { \
        Cell a, b, r, *dst; \
        FETCH_##M ARITH(NAME, SYM) \
        sp -= POPS_##M; \
        dst = &lp[ip[ARGS_##M]]; \
        RELEASE(*dst); \
        COPY(*dst, r); \
        ip += ARGS_##M + 1; \
        break; }

#define COMPARE_CASES(NAME, SYM, M) \
    case OP_BIN(B_##NAME, M_##M): { \
        Cell a, b; int cond; \
        FETCH_##M COMPARE(NAME, SYM, POPS_##M) \
        sp -= POPS_##M; \
        *sp++ = cell_imm(cond ? UINT32_MAX : 0); \
        ip += ARGS_##M; \
        break; } \
    case OP_JUMPN(B_##NAME, M_##M): { \
        Cell a, b; int cond; \
        FETCH_##M COMPARE(NAME, SYM, POPS_##M) \
        sp -= POPS_##M; \
        ip += ARGS_##M; \
        if (cond) ip++; else TAKE_JUMP; \
        break; }

#define ALL_MODES(CASES, NAME, SYM) \
    CASES(NAME, SYM, SS) CASES(NAME, SYM, SL) CASES(NAME, SYM, SI) \
    CASES(NAME, SYM, LL) CASES(NAME, SYM, LI)

static inline Cell cell_imm(uint32_t v)
{
    Cell c;
    c.tag = T_INT;
    c.u.i = (int32_t)v;
    return c;
}

/* ---- errors -------------------------------------------------------------- */

/* The line being run in a frame.  ip is always past the instruction's start
   and never past its end. */
static int frame_line(const Frame *f)
{
    const Word *w = f->word;
    size_t at = f->ip > w->code ? (size_t)(f->ip - w->code) - 1 : 0;
    size_t i = w->nlines;
    while (i > 1 && w->lines[i - 1].at > at)
        i--;
    return i ? (int)w->lines[i - 1].line : 0;
}

/* Record where an uncaught error happened and the calls that led there.
   Built-in words have no source, so they are left out. */
static void trace(VM *vm)
{
    enum { FIRST = 10, LAST = 3 };
    const Frame *f;
    long n = 0, i = 0;
    char t[48];

    if (vm->errline)            /* done by an inner vm_run */
        return;
    for (f = vm->fp; f-- > vm->frames; )
        n += f->word->file != NULL;
    for (f = vm->fp; f-- > vm->frames; ) {
        const Word *w = f->word;
        if (!w->file)
            continue;
        if (i == 0) {
            vm->errfile = w->file;
            vm->errline = frame_line(f);
            if (w->name[0]) {
                vm_buf_text(vm->trace, "  in ");
                vm_buf_text(vm->trace, w->full);
                vm_buf_text(vm->trace, "\n");
            }
        } else if (i <= FIRST || i >= n - LAST) {
            vm_buf_text(vm->trace, "  called from ");
            if (w->name[0]) {
                vm_buf_text(vm->trace, w->full);
                vm_buf_text(vm->trace, " (");
            }
            vm_buf_text(vm->trace, w->file);
            snprintf(t, sizeof t, ":%d%s\n", frame_line(f), w->name[0] ? ")" : "");
            vm_buf_text(vm->trace, t);
        } else if (i == FIRST + 1) {
            snprintf(t, sizeof t, "  ... %ld more ...\n", n - 1 - FIRST - LAST);
            vm_buf_text(vm->trace, t);
        }
        i++;
    }
}

/* The value catch gives for the last error. */
static Cell error_value(VM *vm)
{
    Cell c = vm->thrown;
    if (c.tag == T_NIL) {
        size_t n = strlen(vm->err);
        Str *s = vm_str_new(vm, n);
        if (!s)
            return vm_cell_int(-1);        /* no memory for a message */
        memcpy(s->s, vm->err, n);
        return vm_cell_obj(&s->h);
    }
    vm->thrown.tag = T_NIL;
    return c;
}

/* If a catch is active, drop everything started since, set the stack to what
   catch promises, and return its frame.  Otherwise return NULL.

   If the word that failed was declared, its parameters are gone and each
   declared result is nil, so the depth is the same as if it had succeeded.
   For any other word the depth is as it was before the word ran. */
static const Frame *unwind(VM *vm, const Frame *base)
{
    Frame *f = vm->fp;
    Cell err, nil, *keep;
    int results = 0;

    do {
        if (f == base)
            return NULL;
        f--;
    } while (f->word != vm->catcher);

    vm->errline = 0;
    vm->trace->len = 0;
    nil.tag = T_NIL;
    nil.u.i = 0;
    err = error_value(vm);
    keep = f->dbase;
    if (f->lp[0].tag == T_WORD) {
        const Word *w = vm->words[f->lp[0].u.word];
        ptrdiff_t have = keep - vm->stack;
        keep -= have < (ptrdiff_t)w->nparams ? have : (ptrdiff_t)w->nparams;
        if (w->nresults > 0)
            results = w->nresults;
    }
    while (vm->sp > keep) {
        vm->sp--;
        RELEASE(*vm->sp);
    }
    while (vm->sp < keep)
        *vm->sp++ = nil;
    while (results-- > 0)
        *vm->sp++ = nil;
    *vm->sp++ = err;
    while (vm->ltop > f->lp + f->word->nlocals) {
        vm->ltop--;
        RELEASE(*vm->ltop);
    }
    vm->fp = f + 1;
    return f;
}

/* ---- the interpreter --------------------------------------------------- */

/* Run a compiled word to completion.  On failure the message is in vm->err
   and the caller is responsible for clearing the stacks. */
int vm_run(VM *vm, const Word *w)
{
    Frame *const base = vm->fp;
    Cell *const lbase = vm->ltop;
    const uint32_t *ip = NULL;
    const Word *cur = NULL;
    Cell *sp = vm->sp;
    Cell *lp = vm->ltop;
    Cell *dbase = sp;
    Cell *roomy;                /* highest sp from which the body still fits */

    if (vm->nested == MAX_NESTED)
        return vm_error(vm, "calls nested too deeply");
    vm->nested++;
    goto enter;

resume:
    for (;;) {
        switch (*ip++) {

        ALL_MODES(ARITH_CASES, ADD, +)
        ALL_MODES(ARITH_CASES, SUB, -)
        ALL_MODES(ARITH_CASES, MUL, *)
        ALL_MODES(COMPARE_CASES, LT, <)
        ALL_MODES(COMPARE_CASES, GT, >)
        ALL_MODES(COMPARE_CASES, LE, <=)
        ALL_MODES(COMPARE_CASES, GE, >=)
        ALL_MODES(COMPARE_CASES, EQ, ==)
        ALL_MODES(COMPARE_CASES, NE, !=)

        case OP_INT:
            *sp++ = cell_imm(*ip++);
            break;
        case OP_INT64:
            sp->tag = T_INT;
            memcpy(&sp->u.i, ip, sizeof sp->u.i);
            sp++;
            ip += 2;
            break;
        case OP_FLOAT:
            sp->tag = T_FLOAT;
            memcpy(&sp->u.f, ip, sizeof sp->u.f);
            sp++;
            ip += 2;
            break;
        case OP_WORDREF:
            sp->tag = T_WORD;
            sp->u.word = *ip++;
            sp++;
            break;
        case OP_NIL:
            sp->tag = T_NIL;
            sp->u.i = 0;
            sp++;
            break;

        case OP_LOCAL:
            { const Cell *src = &lp[*ip++]; COPY(*sp, *src); }
            RETAIN(*sp);
            sp++;
            break;
        case OP_STORE: {
            Cell *dst = &lp[*ip++];
            NEED(1);
            RELEASE(*dst);
            sp--;
            COPY(*dst, *sp);
            break; }

        case OP_CALL:
            w = vm->words[*ip++];
            goto call;
        case OP_PRIM:
            w = vm->words[*ip++];
            goto prim;
        case OP_EXECUTE:
            NEED(1);
            if (sp[-1].tag != T_WORD) {
                vm_error(vm, "cannot execute %s", vm_type_name(sp[-1]));
                goto fail;
            }
            w = vm->words[(--sp)->u.word];
            if (!w->prim)
                goto call;
            goto prim;

        case OP_RET: {
            uint32_t i;
            if (cur->nresults >= 0 && sp - dbase != cur->nresults) {
                if (sp < dbase)
                    vm_error(vm, "%.60s took %ld more values than its parameters",
                             cur->full, (long)(dbase - sp));
                else
                    vm_error(vm, "%.60s declares %d result(s) but left %ld",
                             cur->full, cur->nresults, (long)(sp - dbase));
                goto fail;
            }
            for (i = 0; i < cur->nlocals; i++)
                RELEASE(lp[i]);
            vm->fp--;
            if (vm->fp == base) {
                vm->sp = sp;
                vm->ltop = lp;
                vm->nested--;
                return 0;
            }
            ip = vm->fp[-1].ip;
            cur = vm->fp[-1].word;
            lp = vm->fp[-1].lp;
            dbase = vm->fp[-1].dbase;
            roomy = vm->slimit - cur->room;
            CHECK_ROOM;
            break; }

        case OP_JUMP:
            TAKE_JUMP;
            break;
        case OP_JZ: {
            Cell c;
            NEED(1);
            sp--;
            COPY(c, *sp);
            if (vm_cell_true(c)) {
                RELEASE(c);
                ip++;
            } else
                TAKE_JUMP;
            break; }

        /* for uses two locals: the counter and, after it, the limit. */
        case OP_FOR: {
            Cell *v = &lp[*ip++];
            NEED(2);
            if (sp[-2].tag != T_INT || sp[-1].tag != T_INT) {
                bad_types(vm, "for", sp[-2], sp[-1]);
                goto fail;
            }
            RELEASE(v[0]);
            RELEASE(v[1]);
            sp -= 2;
            COPY(v[0], sp[0]);
            COPY(v[1], sp[1]);
            if (v[0].u.i < v[1].u.i)
                ip++;
            else
                TAKE_JUMP;
            break; }
        case OP_NEXT: {
            Cell *v = &lp[*ip++];
            if (v->tag != T_INT) {
                vm_error(vm, "loop counter was changed to %s", vm_type_name(*v));
                goto fail;
            }
            if (v[0].u.i < v[1].u.i - 1) {
                v[0].u.i++;
                TAKE_JUMP;
            } else
                ip++;
            break; }

        case OP_DUP:
            NEED(1);
            COPY(*sp, sp[-1]);
            RETAIN(*sp);
            sp++;
            break;
        case OP_DROP:
            NEED(1);
            sp--;
            RELEASE(*sp);
            break;
        case OP_SWAP: {
            Cell t;
            NEED(2);
            COPY(t, sp[-1]);
            COPY(sp[-1], sp[-2]);
            COPY(sp[-2], t);
            break; }
        case OP_OVER:
            NEED(2);
            COPY(*sp, sp[-2]);
            RETAIN(*sp);
            sp++;
            break;
        case OP_ROT: {
            Cell t;
            NEED(3);
            COPY(t, sp[-3]);
            COPY(sp[-3], sp[-2]);
            COPY(sp[-2], sp[-1]);
            COPY(sp[-1], t);
            break; }

        case OP_DIV: {
            Cell r;
            NEED(2);
            FAIL_IF(divide(vm, 0, sp[-2], sp[-1], &r));
            sp--;
            COPY(sp[-1], r);
            break; }
        case OP_MOD: {
            Cell r;
            NEED(2);
            FAIL_IF(divide(vm, 1, sp[-2], sp[-1], &r));
            sp--;
            COPY(sp[-1], r);
            break; }

        case OP_CONST: {
            const Cell *src = &cur->consts[*ip++];
            COPY(*sp, *src);
            RETAIN(*sp);
            sp++;
            break; }
        case OP_GLOBAL: {
            const Cell *src = &vm->words[*ip++]->value;
            COPY(*sp, *src);
            RETAIN(*sp);
            sp++;
            break; }
        case OP_GSTORE: {
            Cell *dst = &vm->words[*ip++]->value;
            NEED(1);
            sp--;
            RELEASE(*dst);
            COPY(*dst, *sp);
            break; }

        case OP_MARK:
            sp->tag = T_MARK;
            sp->u.i = 0;
            sp++;
            break;
        case OP_GATHER:
            vm->sp = sp;
            FAIL_IF(vm_arr_gather(vm));
            sp = vm->sp;
            break;
        case OP_AT: {
            Cell seq, idx, r;
            NEED(2);
            COPY(seq, sp[-2]);
            COPY(idx, sp[-1]);
            if (seq.tag == T_ARR && idx.tag == T_INT &&
                (uint64_t)idx.u.i < ((Arr *)seq.u.obj)->len) {
                const Cell *src = &((Arr *)seq.u.obj)->v[idx.u.i];
                COPY(r, *src);
                RETAIN(r);
            } else
                FAIL_IF(vm_seq_at(vm, seq, idx, &r));
            RELEASE(seq);
            sp--;
            COPY(sp[-1], r);
            break; }
        case OP_PUT: {
            Cell value, arr, idx;
            NEED(3);
            COPY(value, sp[-3]);
            COPY(arr, sp[-2]);
            COPY(idx, sp[-1]);
            FAIL_IF(vm_arr_put(vm, value, arr, idx));
            RELEASE(arr);
            sp -= 3;
            break; }

        case OP_DEFERRED: {
            const Word *d = vm->words[*ip++];
            if (d->value.tag != T_WORD) {
                vm_error(vm, "%.60s is deferred and has not been set", d->full);
                goto fail;
            }
            w = vm->words[d->value.u.word];
            if (!w->prim)
                goto call;
            goto prim; }
        case OP_DSTORE: {
            Word *d = vm->words[*ip++];
            NEED(1);
            if (sp[-1].tag != T_WORD) {
                vm_error(vm, "%.60s is deferred and cannot be set to %s",
                         d->full, vm_type_name(sp[-1]));
                goto fail;
            }
            sp--;
            COPY(d->value, *sp);
            break; }

        /* postpone: these run while another word is being compiled. */
        case OP_COMPILE:
        case OP_SYNTAX: {
            int compile = ip[-1] == OP_COMPILE, rc;
            uint32_t i = *ip++;
            vm->fp[-1].ip = ip;
            vm->sp = sp;
            vm->ltop = lp + cur->nlocals;
            rc = compile ? vm_compile_word(vm, i) : vm_compile_syntax(vm, i);
            sp = vm->sp;
            FAIL_IF(rc);
            CHECK_ROOM;
            break; }

        default:
            vm_error(vm, "internal error: bad instruction");
            goto fail;
        }
        continue;

    prim:
        vm->fp[-1].ip = ip;
        vm->sp = sp;
        vm->ltop = lp + cur->nlocals;
        if (w->prim(vm)) {
            sp = vm->sp;
            goto fail;
        }
        sp = vm->sp;
        CHECK_ROOM;
        continue;

    call:
        vm->fp[-1].ip = ip;
        lp += cur->nlocals;
    enter: {
            uint32_t i;
            /* Errors here are the caller's: the new word has no frame yet. */
            if (vm->fp == vm->flimit || vm->llimit - lp < (ptrdiff_t)w->nlocals) {
                vm->ltop = lp;
                vm_error(vm, "calls nested too deeply");
                goto fail_entry;
            }
            if (sp - vm->stack < (ptrdiff_t)w->nparams) {
                vm->ltop = lp;
                vm_error(vm, "%.60s needs %lu parameter(s) but the stack has %ld",
                         w->full, (unsigned long)w->nparams, (long)(sp - vm->stack));
                goto fail_entry;
            }
            sp -= w->nparams;
            for (i = 0; i < w->nparams; i++)
                COPY(lp[i], sp[i]);
            for (; i < w->nlocals; i++) {
                lp[i].tag = T_NIL;
                lp[i].u.i = 0;
            }
            cur = w;
            dbase = sp;
            vm->fp->word = w;
            vm->fp->lp = lp;
            vm->fp->dbase = dbase;
            vm->fp++;
            ip = w->code;
            roomy = vm->slimit - w->room;
            CHECK_ROOM;
        }
    }

underflow:
    vm_error(vm, "stack underflow");
    goto fail;
jump_overflowed:
    ip++;                       /* blame the place jumped to */
overflowed:
    vm_error(vm, "stack overflow");
fail:
    vm->fp[-1].ip = ip;
    vm->ltop = lp + cur->nlocals;
fail_entry:
    vm->sp = sp;
    {
        const Frame *f = unwind(vm, base);
        if (!f) {
            trace(vm);
            while (vm->ltop > lbase) {
                vm->ltop--;
                RELEASE(*vm->ltop);
            }
            vm->fp = base;
            vm->nested--;
            return -1;
        }
        /* Carry on at the end of catch. */
        cur = f->word;
        lp = f->lp;
        dbase = f->dbase;
        sp = vm->sp;
        ip = cur->code + cur->ncode - 1;
        roomy = vm->slimit + SLACK;     /* its caller checks on return */
    }
    goto resume;
}

int vm_run_word(VM *vm, const Word *w)
{
    return w->prim ? w->prim(vm) : vm_run(vm, w);
}
