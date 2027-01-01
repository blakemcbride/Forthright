/* prims.c - built-in words, and creating and freeing a VM. */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "vm.h"

int vm_error(VM *vm, const char *fmt, ...)
{
    char t[sizeof vm->err];     /* the old message may be one of the arguments */
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(t, sizeof t, fmt, ap);
    va_end(ap);
    strcpy(vm->err, t);
    RELEASE(vm->thrown);
    vm->thrown.tag = T_NIL;
    vm->errline = 0;            /* the place is not known yet */
    vm->trace->len = 0;
    return -1;
}

void vm_report(const VM *vm, FILE *f)
{
    if (vm->errline)
        fprintf(f, "%s:%d: ", vm->errfile, vm->errline);
    if (vm->thrown.tag == T_STR)        /* err may have only the start of it */
        fwrite(STR(vm->thrown)->s, 1, STR(vm->thrown)->len, f);
    else
        fputs(vm->err, f);
    putc('\n', f);
    if (vm->trace->len)
        fwrite(vm->trace->s, 1, vm->trace->len, f);
}

/* The one copy of a file name.  Words refer to it for as long as they exist. */
const char *vm_file_intern(VM *vm, const char *name)
{
    size_t i;
    for (i = 0; i < vm->nfiles && strcmp(vm->files[i], name) != 0; i++)
        ;
    if (i == vm->nfiles) {
        vm->files = vm_xrealloc(vm->files, (i + 1) * sizeof *vm->files);
        vm->files[i] = vm_xstrdup(name);
        vm->nfiles++;
    }
    return vm->files[i];
}

void vm_set_file(VM *vm, const char *name)
{
    vm->file = vm_file_intern(vm, name);
    vm->line = 1;
}

int vm_need(VM *vm, const char *name, int n)
{
    if (vm->sp - vm->stack < n)
        return vm_error(vm, "in %s: stack underflow", name);
    return 0;
}

/* The top cell as a number, left in place. */
static int top_number(VM *vm, const char *name, double *d)
{
    Cell *c = vm->sp - 1;
    if (vm_need(vm, name, 1))
        return -1;
    if (c->tag == T_INT)
        *d = (double)c->u.i;
    else if (c->tag == T_FLOAT)
        *d = c->u.f;
    else
        return vm_error(vm, "cannot use %s on %s", name, vm_type_name(*c));
    return 0;
}

/* ---- arithmetic ----------------------------------------------------------- */

#define MATH(NAME, FN) \
    static int p_##NAME(VM *vm) \
    { \
        double d; \
        if (top_number(vm, #NAME, &d)) \
            return -1; \
        vm->sp[-1] = vm_cell_float(FN(d)); \
        return 0; \
    }
MATH(sqrt, sqrt)
MATH(sin, sin)
MATH(cos, cos)
MATH(tan, tan)
MATH(atan, atan)
MATH(exp, exp)
MATH(ln, log)
MATH(float, (double))

static int p_pow(VM *vm)
{
    double x, y;
    if (vm_need(vm, "pow", 2) || top_number(vm, "pow", &y))
        return -1;
    vm->sp--;
    if (top_number(vm, "pow", &x)) {
        vm->sp++;
        return -1;
    }
    vm->sp[-1] = vm_cell_float(pow(x, y));
    return 0;
}

/* Float to integer, after rounding with fn. */
static int to_int(VM *vm, const char *name, double (*fn)(double))
{
    double d;
    if (top_number(vm, name, &d))
        return -1;
    if (vm->sp[-1].tag == T_INT)
        return 0;
    d = fn(d);
    if (!(d >= -9223372036854775808.0 && d < 9223372036854775808.0))
        return vm_error(vm, "in %s: result does not fit in an integer", name);
    vm->sp[-1] = vm_cell_int((int64_t)d);
    return 0;
}
static int p_int(VM *vm)   { return to_int(vm, "int", trunc); }
static int p_floor(VM *vm) { return to_int(vm, "floor", floor); }
static int p_round(VM *vm) { return to_int(vm, "round", round); }

static int p_negate(VM *vm)
{
    double d;
    Cell *c = vm->sp - 1;
    if (top_number(vm, "negate", &d))
        return -1;
    if (c->tag == T_FLOAT)
        c->u.f = -c->u.f;
    else if (c->u.i == INT64_MIN)
        return vm_error(vm, "integer overflow in negate");
    else
        c->u.i = -c->u.i;
    return 0;
}

static int p_abs(VM *vm)
{
    double d;
    if (top_number(vm, "abs", &d))
        return -1;
    if (vm->sp[-1].tag == T_FLOAT) {
        vm->sp[-1].u.f = fabs(d);
        return 0;
    }
    if (vm->sp[-1].u.i == INT64_MIN)
        return vm_error(vm, "integer overflow in abs");
    return vm->sp[-1].u.i < 0 ? p_negate(vm) : 0;
}

/* ---- logic ------------------------------------------------------------------ */

static int need_ints(VM *vm, const char *name, int n)
{
    int i;
    if (vm_need(vm, name, n))
        return -1;
    for (i = 1; i <= n; i++)
        if (vm->sp[-i].tag != T_INT)
            return vm_error(vm, "cannot use %s on %s", name, vm_type_name(vm->sp[-i]));
    return 0;
}

#define LOGIC(NAME, OP) \
    static int p_##NAME(VM *vm) \
    { \
        if (need_ints(vm, #NAME, 2)) \
            return -1; \
        vm->sp--; \
        vm->sp[-1].u.i = vm->sp[-1].u.i OP vm->sp[0].u.i; \
        return 0; \
    }
LOGIC(and, &)
LOGIC(or, |)
LOGIC(xor, ^)

static int p_zero(VM *vm)       /* 0= : true for 0, 0.0 and nil */
{
    if (vm_need(vm, "0=", 1))
        return -1;
    return vm_result(vm, 1, vm_cell_int(vm_cell_true(TOP(1)) ? 0 : -1));
}

static int p_not(VM *vm)
{
    if (need_ints(vm, "not", 1))
        return -1;
    vm->sp[-1].u.i = ~vm->sp[-1].u.i;
    return 0;
}

/* ---- output ------------------------------------------------------------------- */

/* The top value as text; a string is quoted unless raw is set. */
static int show(VM *vm, const char *name, int raw)
{
    Cell c;
    if (vm_need(vm, name, 1))
        return -1;
    c = *--vm->sp;
    if (raw && c.tag == T_STR) {
        const Str *s = (Str *)c.u.obj;
        fwrite(s->s, 1, s->len, stdout);
    } else {
        Buf b = { NULL, 0, 0 };
        vm_buf_cell(&b, vm, c, 0);
        if (b.len <= MAX_LEN)
            fwrite(b.s, 1, b.len, stdout);
        free(b.s);
        if (b.len > MAX_LEN) {
            RELEASE(c);
            return vm_error(vm, "%s: the array is too large to show", name);
        }
    }
    RELEASE(c);
    return 0;
}

static int p_print(VM *vm) { return show(vm, "print", 1); }

static int p_dot(VM *vm)
{
    if (show(vm, ".", 0))
        return -1;
    putchar(' ');
    return 0;
}

static int p_dots(VM *vm)
{
    Buf b = { NULL, 0, 0 };
    const Cell *c;
    for (c = vm->stack; c < vm->sp && b.len <= MAX_LEN; c++) {
        vm_buf_cell(&b, vm, *c, 0);
        vm_buf_add(&b, " ", 1);
    }
    if (b.len > MAX_LEN) {
        free(b.s);
        return vm_error(vm, ".s: the stack is too large to show");
    }
    printf("<%ld> ", (long)(vm->sp - vm->stack));
    if (b.len)
        fwrite(b.s, 1, b.len, stdout);
    free(b.s);
    return 0;
}

static int p_cr(VM *vm)
{
    (void)vm;
    putchar('\n');
    return 0;
}

static int p_emit(VM *vm)
{
    if (need_ints(vm, "emit", 1))
        return -1;
    putchar((int)((--vm->sp)->u.i & 0xff));
    return 0;
}

static int p_clear(VM *vm)
{
    while (vm->sp > vm->stack) {
        vm->sp--;
        RELEASE(*vm->sp);
    }
    return 0;
}

/* The current namespace, then what others have made public, then the built-in
   words. */
static int p_words(VM *vm)
{
    size_t i;
    int pass;
    for (pass = 0; pass < 3; pass++)
        for (i = 0; i < vm->nwords; i++) {
            const Word *w = vm->words[i];
            int group = !w || w->erased ? -1 : w->ns == vm->ns ? 0 : w->ns == NS_BUILTIN ? 2 : 1;
            if (group != pass || (group == 1 && !w->is_public) ||
                (size_t)vm_dict_find(vm, w->ns, w->name) != i)
                continue;       /* the last test skips redefined words */
            if (w->ns == NS_BUILTIN && w->name[0] == '(')
                continue;       /* internal */
            if (group == 1)
                printf("%s:", vm->spaces[w->ns].name);
            printf("%s ", w->name);
        }
    putchar('\n');
    return 0;
}

static int p_clock(VM *vm)      /* processor seconds used so far */
{
    return vm_push_float(vm, (double)clock() / CLOCKS_PER_SEC);
}

/* x throw raises an error; nil throw does nothing, so "catch throw" passes
   an error on. */
static int p_throw(VM *vm)
{
    Cell c;
    if (vm_need(vm, "throw", 1))
        return -1;
    c = *--vm->sp;
    if (c.tag == T_NIL)
        return 0;
    if (c.tag == T_STR)
        vm_error(vm, "%s", ((Str *)c.u.obj)->s);
    else {
        Buf b = { NULL, 0, 0 };
        vm_buf_cell(&b, vm, c, 0);
        vm_error(vm, "uncaught %s %.*s", vm_type_name(c),
                 (int)(b.len < 200 ? b.len : 200), b.s);
        free(b.s);
    }
    vm->thrown = c;
    return -1;
}

/* ---- the tables ------------------------------------------------------------------ */

static const Prim prims[] = {
    { "sqrt", p_sqrt }, { "sin", p_sin }, { "cos", p_cos }, { "tan", p_tan },
    { "atan", p_atan }, { "exp", p_exp }, { "ln", p_ln }, { "pow", p_pow },
    { "float", p_float }, { "int", p_int }, { "floor", p_floor },
    { "round", p_round }, { "negate", p_negate }, { "abs", p_abs },
    { "and", p_and }, { "or", p_or }, { "xor", p_xor }, { "not", p_not }, { "0=", p_zero },
    { "print", p_print }, { ".", p_dot }, { ".s", p_dots }, { "cr", p_cr }, { "emit", p_emit },
    { "clear", p_clear }, { "words", p_words }, { "clock", p_clock }, { "throw", p_throw }, { NULL, NULL }
};

/* Words that compile to a single instruction. */
static const struct { const char *name; int op; } inlined[] = {
    { "+", OP_BIN(B_ADD, 0) }, { "-", OP_BIN(B_SUB, 0) }, { "*", OP_BIN(B_MUL, 0) },
    { "<", OP_BIN(B_LT, 0) }, { ">", OP_BIN(B_GT, 0) }, { "<=", OP_BIN(B_LE, 0) },
    { ">=", OP_BIN(B_GE, 0) }, { "=", OP_BIN(B_EQ, 0) }, { "<>", OP_BIN(B_NE, 0) },
    { "/", OP_DIV }, { "mod", OP_MOD }, { "execute", OP_EXECUTE },
    { "dup", OP_DUP }, { "drop", OP_DROP }, { "swap", OP_SWAP },
    { "over", OP_OVER }, { "rot", OP_ROT }, { "at", OP_AT }, { "put", OP_PUT }
};

static void install(VM *vm, const Prim *p)
{
    for (; p->name; p++) {
        Word *w = vm_word_new(vm, NS_BUILTIN, p->name);
        w->prim = p->fn;
        vm_dict_publish(vm, vm_dict_append(vm, w));
    }
}

void vm_prims_install(VM *vm)
{
    size_t i;
    install(vm, prims);
    install(vm, vm_data_prims);
    install(vm, vm_text_prims);
    install(vm, vm_file_prims);
    install(vm, vm_compile_prims);
    install(vm, vm_space_prims);
    install(vm, vm_image_prims);
    install(vm, vm_doc_prims);
    install(vm, vm_dir_prims);
    vm->words[vm_dict_find(vm, NS_BUILTIN, "literal")]->immediate = 1;
    for (i = 0; i < sizeof inlined / sizeof *inlined; i++) {
        /* The body is used when the word is reached through execute. */
        Word *w = vm_word_new(vm, NS_BUILTIN, inlined[i].name);
        w->op = inlined[i].op;
        w->code = vm_xrealloc(NULL, 2 * sizeof *w->code);
        w->code[0] = (uint32_t)w->op;
        w->code[1] = OP_RET;
        w->ncode = 2;
        w->room = 1;
        vm_dict_publish(vm, vm_dict_append(vm, w));
    }
}

/* catch is a compiled word.  Its frame marks where to resume after an error,
   which is at its last instruction. */
static void install_catch(VM *vm)
{
    static const uint32_t code[] = { OP_LOCAL, 0, OP_EXECUTE, OP_NIL, OP_RET };
    Word *w = vm_word_new(vm, NS_BUILTIN, "catch");
    w->code = vm_xrealloc(NULL, sizeof code);
    memcpy(w->code, code, sizeof code);
    w->ncode = sizeof code / sizeof *code;
    w->room = 2;
    w->nparams = 1;
    w->nlocals = 1;
    vm->catcher = w;
    vm_dict_publish(vm, vm_dict_append(vm, w));
}

/* ---- the VM ------------------------------------------------------------------------ */

/* Library words count as built in, so errors are blamed on their users. */
static void load_library(VM *vm)
{
    size_t i;
    if (vm_eval(vm, vm_lib_source)) {   /* only if lib.fr itself is wrong */
        vm_report(vm, stderr);
        exit(EXIT_FAILURE);
    }
    for (i = 0; i < vm->nwords; i++)
        vm->words[i]->file = NULL;
    vm->last = NULL;
    vm->line = 1;
    vm->ns = NS_MAIN;
}

VM *vm_new(void)
{
    VM *vm = vm_xrealloc(NULL, sizeof *vm);
    memset(vm, 0, sizeof *vm);
    vm->stack = vm_xrealloc(NULL, DATA_CELLS * sizeof *vm->stack);
    vm->locals = vm_xrealloc(NULL, LOCAL_CELLS * sizeof *vm->locals);
    vm->frames = vm_xrealloc(NULL, FRAMES * sizeof *vm->frames);
    vm->sp = vm->stack;
    vm->ltop = vm->locals;
    vm->fp = vm->frames;
    vm->slimit = vm->stack + DATA_CELLS - SLACK;
    vm->llimit = vm->locals + LOCAL_CELLS;
    vm->flimit = vm->frames + FRAMES;
    vm->thrown.tag = T_NIL;
    vm->files = NULL;
    vm->trace = vm_xrealloc(NULL, sizeof *vm->trace);
    memset(vm->trace, 0, sizeof *vm->trace);
    vm->trace->s = NULL;
    vm_set_file(vm, "prompt");
    vm->spaces = NULL;
    vm_space_open(vm, "forthright", 10);
    vm_space_open(vm, "main", 4);
    vm->ns = NS_BUILTIN;
    vm_compiler_init(vm);
    vm_prims_install(vm);
    install_catch(vm);
    vm->random = (uint64_t)time(NULL);
    load_library(vm);
    return vm;
}

void vm_free(VM *vm)
{
    size_t i;
    vm_compiler_free(vm);
    for (i = 0; i < vm->nwords; i++)
        vm_word_free(vm->words[i]);
    RELEASE(vm->thrown);
    for (i = 0; i < vm->nfiles; i++)
        free(vm->files[i]);
    free(vm->files);
    for (i = 0; i < vm->nspaces; i++)
        free(vm->spaces[i].name);
    free(vm->spaces);
    free(vm->trace->s);
    free(vm->trace);
    free(vm->words);
    free(vm->hash);
    free(vm->stack);
    free(vm->locals);
    free(vm->frames);
    free(vm);
}
