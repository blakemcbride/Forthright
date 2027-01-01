/* compile.c - turns source text into instructions, one token at a time.

   Outside a definition, each line is compiled into a nameless word and run
   once no control structure is open, so loops and tests work at the prompt. */
#include <errno.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vm.h"

enum { C_IF, C_ELSE, C_BEGIN, C_WHILE, C_FOR, C_ARRAY };
static const char *const ctl_names[] = { "if", "else", "begin", "while", "for", "[" };

/* What the next token must be. */
enum {
    W_ANY, W_NAME, W_FIRST,     /* W_FIRST: a "{" may follow the word's name */
    W_PARAM, W_LOCAL, W_RESULT, /* inside { ... } */
    W_STORE, W_TICK, W_FOR, W_VAR,
    W_DEFER, W_POSTPONE, W_NAMESPACE, W_HELP
};

static void discard_word(VM *vm);

/* ---- emitting code ----------------------------------------------------- */

static void word_out(Compiler *c, uint32_t v)
{
    Word *w = c->word;
    if (w->ncode == c->codecap) {
        c->codecap = c->codecap ? c->codecap * 2 : 64;
        w->code = vm_xrealloc(w->code, c->codecap * sizeof *w->code);
    }
    w->code[w->ncode++] = v;
}

/* Note which source line the instruction about to be emitted comes from. */
static void mark_line(Compiler *c)
{
    Word *w = c->word;
    uint32_t line = (uint32_t)*c->line;
    while (w->nlines && w->lines[w->nlines - 1].at >= w->ncode)
        w->nlines--;            /* left by instructions merged away */
    if (w->nlines && w->lines[w->nlines - 1].line == line)
        return;
    if (w->nlines == w->linecap) {
        w->linecap = w->linecap ? w->linecap * 2 : 8;
        w->lines = vm_xrealloc(w->lines, w->linecap * sizeof *w->lines);
    }
    w->lines[w->nlines].at = (uint32_t)w->ncode;
    w->lines[w->nlines++].line = line;
}

static void op_out(Compiler *c, uint32_t op)
{
    mark_line(c);
    if (c->nstarts == c->startcap) {
        c->startcap = c->startcap ? c->startcap * 2 : 64;
        c->starts = vm_xrealloc(c->starts, c->startcap * sizeof *c->starts);
    }
    c->starts[c->nstarts++] = c->word->ncode;
    c->word->room++;            /* no instruction pushes more than one cell */
    word_out(c, op);
}

/* The nth instruction from the end, or NULL if it may not be merged. */
static uint32_t *recent(const Compiler *c, size_t n)
{
    if (c->nstarts < n || c->starts[c->nstarts - n] < c->barrier)
        return NULL;
    return c->word->code + c->starts[c->nstarts - n];
}

static void drop_recent(Compiler *c, size_t n)
{
    c->nstarts -= n;
    c->word->ncode = c->starts[c->nstarts];
}

static void emit_binary(Compiler *c, int op)
{
    uint32_t *b = recent(c, 1), *a = recent(c, 2), x, y;

    if (b && (*b == OP_LOCAL || *b == OP_INT)) {
        int imm = *b == OP_INT;
        y = b[1];
        if (a && *a == OP_LOCAL) {
            x = a[1];
            drop_recent(c, 2);
            op_out(c, OP_BIN(op, imm ? M_LI : M_LL));
            word_out(c, x);
        } else {
            drop_recent(c, 1);
            op_out(c, OP_BIN(op, imm ? M_SI : M_SL));
        }
        word_out(c, y);
    } else
        op_out(c, OP_BIN(op, M_SS));
}

static void emit_store(Compiler *c, uint32_t slot)
{
    uint32_t *p = recent(c, 1);
    if (p && *p < OP_BIN(B_ARITH, 0))
        *p = OP_BINST(*p / M_COUNT, *p % M_COUNT);
    else
        op_out(c, OP_STORE);
    word_out(c, slot);
}

/* Emit a jump and return the place to patch. */
static size_t emit_jump(Compiler *c, uint32_t op)
{
    uint32_t *p = recent(c, 1);
    if (op == OP_JZ && p && *p >= OP_BIN(B_ARITH, 0) && *p < OP_BIN(B_COUNT, 0))
        *p = OP_JUMPN(*p / M_COUNT, *p % M_COUNT);
    else
        op_out(c, op);
    word_out(c, 0);
    return c->word->ncode - 1;
}

static void jump_to(Compiler *c, size_t at, size_t target)
{
    c->word->code[at] = (uint32_t)((int64_t)target - (int64_t)(at + 1));
}

/* Something jumps to the current position. */
static size_t land(Compiler *c)
{
    return c->barrier = c->word->ncode;
}

static void emit_int(Compiler *c, int64_t v)
{
    if (v >= INT32_MIN && v <= INT32_MAX) {
        op_out(c, OP_INT);
        word_out(c, (uint32_t)v);
    } else {
        uint32_t w[2];
        memcpy(w, &v, sizeof w);
        op_out(c, OP_INT64);
        word_out(c, w[0]);
        word_out(c, w[1]);
    }
}

static void emit_float(Compiler *c, double v)
{
    uint32_t w[2];
    memcpy(w, &v, sizeof w);
    op_out(c, OP_FLOAT);
    word_out(c, w[0]);
    word_out(c, w[1]);
}

/* Takes over the caller's reference. */
static void emit_const(Compiler *c, Cell v)
{
    Word *w = c->word;
    w->consts = vm_xrealloc(w->consts, (w->nconsts + 1) * sizeof *w->consts);
    w->consts[w->nconsts] = v;
    op_out(c, OP_CONST);
    word_out(c, (uint32_t)w->nconsts++);
}

/* ---- locals ------------------------------------------------------------- */

static int find_local(const Compiler *c, const char *name)
{
    size_t i = c->nnames;
    while (i-- > 0)
        if (c->names[i].name && strcmp(c->names[i].name, name) == 0)
            return (int)i;
    return -1;
}

static uint32_t add_local(Compiler *c, const char *name)
{
    if (c->nnames == c->namecap) {
        c->namecap = c->namecap ? c->namecap * 2 : 16;
        c->names = vm_xrealloc(c->names, c->namecap * sizeof *c->names);
    }
    c->names[c->nnames].name = name ? vm_xstrdup(name) : NULL;
    c->nnames++;
    if (c->word->nlocals < c->nnames)
        c->word->nlocals = (uint32_t)c->nnames;
    return (uint32_t)c->nnames - 1;
}

static void drop_locals(Compiler *c, size_t keep)
{
    while (c->nnames > keep)
        free(c->names[--c->nnames].name);
}

/* ---- control structures -------------------------------------------------- */

static void push_ctl(Compiler *c, int kind, size_t addr)
{
    if (c->nctl == c->ctlcap) {
        c->ctlcap = c->ctlcap ? c->ctlcap * 2 : 16;
        c->ctl = vm_xrealloc(c->ctl, c->ctlcap * sizeof *c->ctl);
    }
    c->ctl[c->nctl].kind = kind;
    c->ctl[c->nctl].addr = addr;
    c->ctl[c->nctl].slot = 0;
    c->ctl[c->nctl].nnames = c->nnames;
    c->nctl++;
}

static int top_kind(const Compiler *c)
{
    return c->nctl ? c->ctl[c->nctl - 1].kind : -1;
}

static int mismatch(VM *vm, const char *word)
{
    Compiler *c = &vm->c;
    if (!c->nctl)
        return vm_error(vm, "%s has nothing to match", word);
    return vm_error(vm, "%s does not match the open %s", word, ctl_names[top_kind(c)]);
}

static int c_if(VM *vm)
{
    push_ctl(&vm->c, C_IF, emit_jump(&vm->c, OP_JZ));
    return 0;
}

static int c_else(VM *vm)
{
    Compiler *c = &vm->c;
    Ctl *t;
    size_t at;
    if (top_kind(c) != C_IF)
        return mismatch(vm, "else");
    at = emit_jump(c, OP_JUMP);
    t = &c->ctl[c->nctl - 1];
    jump_to(c, t->addr, land(c));
    t->kind = C_ELSE;
    t->addr = at;
    return 0;
}

static int c_then(VM *vm)
{
    Compiler *c = &vm->c;
    if (top_kind(c) != C_IF && top_kind(c) != C_ELSE)
        return mismatch(vm, "then");
    jump_to(c, c->ctl[--c->nctl].addr, land(c));
    return 0;
}

static int c_begin(VM *vm)
{
    push_ctl(&vm->c, C_BEGIN, land(&vm->c));
    return 0;
}

static int c_until(VM *vm)
{
    Compiler *c = &vm->c;
    if (top_kind(c) != C_BEGIN)
        return mismatch(vm, "until");
    jump_to(c, emit_jump(c, OP_JZ), c->ctl[--c->nctl].addr);
    return 0;
}

static int c_again(VM *vm)
{
    Compiler *c = &vm->c;
    if (top_kind(c) != C_BEGIN)
        return mismatch(vm, "again");
    jump_to(c, emit_jump(c, OP_JUMP), c->ctl[--c->nctl].addr);
    return 0;
}

static int c_while(VM *vm)
{
    Compiler *c = &vm->c;
    if (top_kind(c) != C_BEGIN && top_kind(c) != C_WHILE)
        return mismatch(vm, "while");
    push_ctl(c, C_WHILE, emit_jump(c, OP_JZ));
    return 0;
}

static int c_repeat(VM *vm)
{
    Compiler *c = &vm->c;
    size_t i = c->nctl, at, end;
    if (top_kind(c) != C_WHILE)
        return mismatch(vm, "repeat");
    while (c->ctl[i - 1].kind == C_WHILE)
        i--;
    at = emit_jump(c, OP_JUMP);
    jump_to(c, at, c->ctl[i - 1].addr);
    end = land(c);
    while (top_kind(c) == C_WHILE)
        jump_to(c, c->ctl[--c->nctl].addr, end);
    c->nctl--;
    return 0;
}

static int c_next(VM *vm)
{
    Compiler *c = &vm->c;
    Ctl *t;
    if (top_kind(c) != C_FOR)
        return mismatch(vm, "next");
    t = &c->ctl[--c->nctl];
    op_out(c, OP_NEXT);
    word_out(c, (uint32_t)t->slot);
    word_out(c, 0);
    jump_to(c, c->word->ncode - 1, t->addr);
    jump_to(c, t->addr - 1, land(c));
    drop_locals(c, t->nnames);
    return 0;
}

static void start_for(Compiler *c, const char *name)
{
    size_t n = c->nnames;
    uint32_t slot = add_local(c, name);
    add_local(c, NULL);         /* the limit */
    op_out(c, OP_FOR);
    word_out(c, slot);
    word_out(c, 0);
    push_ctl(c, C_FOR, land(c));
    c->ctl[c->nctl - 1].slot = (int)slot;
    c->ctl[c->nctl - 1].nnames = n;
}

/* ---- starting and finishing words ----------------------------------------- */

static void start_word(VM *vm, const char *name)
{
    Compiler *c = &vm->c;
    c->word = vm_word_new(vm, vm->ns, name);
    c->word->file = vm->file;
    c->codecap = 0;
    c->nstarts = 0;
    c->barrier = 0;
}

static void reset(Compiler *c)
{
    drop_locals(c, 0);
    c->word = NULL;
    c->nctl = 0;
    c->in_def = 0;
    c->want = W_ANY;
}

static void discard_word(VM *vm)
{
    Compiler *c = &vm->c;
    if (c->in_def && c->word)   /* it was the last word appended */
        vm->nwords--;
    vm_word_free(c->word);
    c->text_of = NULL;
    reset(c);
}

/* ---- keeping the source of a definition ------------------------------------

   save-namespace writes definitions as they were typed.  The text runs from the
   colon to the end of the token that finishes the definition.  It may come in
   several pieces, as each line typed at the prompt is a call of vm_eval. */

static void text_start(VM *vm)
{
    Compiler *c = &vm->c;
    c->depth = vm_depth(vm);
    if (c->word->ns == NS_BUILTIN)
        return;
    c->text_of = c->word;
    c->text.len = 0;
    vm_buf_text(&c->text, ": ");
    vm_buf_text(&c->text, c->word->name);
    c->from = vm->src;
    c->level = vm->scans;
}

/* Called after each token: was it the last one of the definition? */
static void text_check(VM *vm)
{
    Compiler *c = &vm->c;
    if (!c->text_of || c->level != vm->scans || c->word == c->text_of)
        return;
    vm_buf_add(&c->text, c->from, (size_t)(vm->src - c->from));
    vm_buf_add(&c->text, "", 1);
    c->text_of->text = vm_xstrdup(c->text.s);
    c->text_of = NULL;
}

/* A text has been read to its end.  The definition goes on in the text around
   it, or in the next one. */
static void text_pause(VM *vm, const char *outer)
{
    Compiler *c = &vm->c;
    if (!c->text_of || c->level != vm->scans)
        return;
    vm_buf_add(&c->text, c->from, (size_t)(vm->src - c->from));
    if (!vm_is_space(c->text.s[c->text.len - 1]))
        vm_buf_text(&c->text, "\n");
    if (outer) {
        c->from = outer;
        c->level--;
    }
}

/* Run what has been compiled at the prompt so far. */
static int run_line(VM *vm)
{
    Compiler *c = &vm->c;
    Word *w = c->word;
    int rc;
    if (!w)
        return 0;
    op_out(c, OP_RET);
    reset(c);
    rc = vm_run(vm, w);
    vm_word_free(w);
    return rc;
}

static int c_colon(VM *vm)
{
    Compiler *c = &vm->c;
    if (c->in_def)
        return vm_error(vm, ": inside a definition");
    if (c->nctl)
        return vm_error(vm, ": inside an open %s", ctl_names[top_kind(c)]);
    if (run_line(vm))
        return -1;
    c->want = W_NAME;
    return 0;
}

static int c_semicolon(VM *vm)
{
    Compiler *c = &vm->c;
    if (!c->in_def)
        return vm_error(vm, "; outside a definition");
    if (c->nctl)
        return vm_error(vm, "unfinished %s", ctl_names[top_kind(c)]);
    op_out(c, OP_RET);
    c->word->took_stack = vm_depth(vm) != c->depth;
    vm_dict_publish(vm, (uint32_t)vm->nwords - 1);
    vm->last = c->word;
    reset(c);
    return 0;
}

static int c_arrow(VM *vm) { vm->c.want = W_STORE; return 0; }
static int c_tick(VM *vm)  { vm->c.want = W_TICK;  return 0; }
static int c_for(VM *vm)   { vm->c.want = W_FOR;   return 0; }
static int c_var(VM *vm)   { vm->c.want = W_VAR;   return 0; }
static int c_defer(VM *vm) { vm->c.want = W_DEFER; return 0; }
static int c_postpone(VM *vm) { vm->c.want = W_POSTPONE; return 0; }
static int c_help(VM *vm)  { vm->c.want = W_HELP;  return 0; }
static int c_exit(VM *vm)  { op_out(&vm->c, OP_RET); return 0; }
static int c_nil(VM *vm)   { op_out(&vm->c, OP_NIL); return 0; }

static int c_open(VM *vm)
{
    op_out(&vm->c, OP_MARK);
    push_ctl(&vm->c, C_ARRAY, 0);
    return 0;
}

static int c_close(VM *vm)
{
    if (top_kind(&vm->c) != C_ARRAY)
        return mismatch(vm, "]");
    vm->c.nctl--;
    op_out(&vm->c, OP_GATHER);
    return 0;
}

/* Create a global.  Its first value is stored when the line runs. */
static int new_global(VM *vm, const char *name)
{
    Compiler *c = &vm->c;
    uint32_t i;
    Word *w;
    if (c->in_def)
        return vm_error(vm, "var inside a definition");
    w = vm_word_new(vm, vm->ns, name);
    i = vm_dict_append(vm, w);
    w->is_var = 1;
    w->code = vm_xrealloc(NULL, 3 * sizeof *w->code);      /* for execute */
    w->code[0] = OP_GLOBAL;
    w->code[1] = i;
    w->code[2] = OP_RET;
    w->ncode = 3;
    w->room = 1;
    vm_dict_publish(vm, i);
    vm->last = w;
    op_out(c, OP_GSTORE);
    word_out(c, i);
    return 0;
}

/* Create a deferred word: a call to it runs the word it is set to. */
static int new_deferred(VM *vm, const char *name)
{
    uint32_t i;
    Word *w;
    if (vm->c.in_def)
        return vm_error(vm, "defer inside a definition");
    w = vm_word_new(vm, vm->ns, name);
    i = vm_dict_append(vm, w);
    w->is_deferred = 1;
    w->code = vm_xrealloc(NULL, 3 * sizeof *w->code);
    w->code[0] = OP_DEFERRED;
    w->code[1] = i;
    w->code[2] = OP_RET;
    w->ncode = 3;
    w->room = 1;
    vm_dict_publish(vm, i);
    vm->last = w;
    return 0;
}

/* Acts at once, so the word can be used later on the same line. */
static int c_immediate(VM *vm)
{
    if (vm->c.in_def)
        return vm_error(vm, "immediate inside a definition");
    if (!vm->last || vm->last->is_var || vm->last->is_deferred)
        return vm_error(vm, "immediate needs a definition before it");
    vm->last->immediate = 1;
    return 0;
}

/* Let other namespaces use the word, global or deferred word just made. */
static int c_public(VM *vm)
{
    if (vm->c.in_def)
        return vm_error(vm, "public inside a definition");
    if (!vm->last)
        return vm_error(vm, "public needs a definition before it");
    vm->last->is_public = 1;
    return 0;
}

static int c_namespace(VM *vm)
{
    if (vm->c.in_def)
        return vm_error(vm, "namespace inside a definition");
    if (vm->c.nctl)
        return vm_error(vm, "namespace inside an open %s", ctl_names[top_kind(&vm->c)]);
    vm->c.want = W_NAMESPACE;
    return 0;
}

static int c_brace(VM *vm)
{
    return vm_error(vm, "{ must come directly after the name of a new word");
}

static const struct {
    const char *name;
    int (*fn)(VM *);
} syntax[] = {
    { "if", c_if }, { "else", c_else }, { "then", c_then },
    { "begin", c_begin }, { "until", c_until }, { "again", c_again },
    { "while", c_while }, { "repeat", c_repeat },
    { "for", c_for }, { "next", c_next },
    { ";", c_semicolon }, { "->", c_arrow }, { "'", c_tick },
    { "exit", c_exit }, { "nil", c_nil }, { "{", c_brace },
    { "[", c_open }, { "]", c_close }, { "var", c_var },
    { "defer", c_defer }, { "immediate", c_immediate },
    { "public", c_public }, { "namespace", c_namespace }, { "postpone", c_postpone },
    { "help", c_help }
};

static int find_syntax(const char *t)
{
    size_t i;
    for (i = 0; i < sizeof syntax / sizeof *syntax; i++)
        if (strcmp(syntax[i].name, t) == 0)
            return (int)i;
    return -1;
}

/* ---- tokens ----------------------------------------------------------------- */

static int is_digit(char ch)
{
    return ch >= '0' && ch <= '9';
}

/* All of t as a float, with a point whatever the program's locale is.  0 if it is
   something else. */
static int parse_float(const char *t, double *d)
{
    const char *point = localeconv()->decimal_point, *dot = strchr(t, '.');
    char *end;
    Buf b = { NULL, 0, 0 };
    int ok;
    if (strcmp(point, ".") == 0) {
        *d = strtod(t, &end);
        return !*end;
    }
    if (*point && strstr(t, point))
        return 0;
    vm_buf_add(&b, t, dot ? (size_t)(dot - t) : strlen(t));
    if (dot) {
        vm_buf_text(&b, point);
        vm_buf_text(&b, dot + 1);
    }
    vm_buf_add(&b, "", 1);
    *d = strtod(b.s, &end);
    ok = !*end;
    free(b.s);
    return ok;
}

/* 1 if t is a number, 0 if not, -1 if it is an integer that is too large. */
int vm_parse_number(const char *t, Cell *v)
{
    const char *p = t;
    char *end;
    long long i;
    double d;

    if (*p == '-' || *p == '+')
        p++;
    if (!is_digit(p[0]) && !(p[0] == '.' && is_digit(p[1])))
        return 0;
    errno = 0;
    i = strtoll(t, &end, p[0] == '0' && (p[1] == 'x' || p[1] == 'X') ? 16 : 10);
    if (!*end) {
        if (errno == ERANGE || i < INT64_MIN || i > INT64_MAX)
            return -1;
        *v = vm_cell_int(i);
        return 1;
    }
    if (!parse_float(t, &d))
        return 0;
    *v = vm_cell_float(d);
    return 1;
}

int vm_check_name(VM *vm, const char *t)
{
    Cell v;
    if (!*t || *t == '"' || strcspn(t, " \t\n\v\f\r") != strlen(t) || strlen(t) > 255)
        return vm_error(vm, "a name cannot be empty, too long, start with a quote"
                            " or contain a space");
    if (t[1] && strchr(t, ':'))
        return vm_error(vm, "%.40s: a name cannot contain a colon", t);
    if (find_syntax(t) >= 0 || strcmp(t, ":") == 0 || strcmp(t, "|") == 0 ||
        strcmp(t, "}") == 0 || strcmp(t, "--") == 0 || strcmp(t, "(") == 0 ||
        strcmp(t, "\\") == 0 || strcmp(t, "\\\\") == 0 || vm_parse_number(t, &v))
        return vm_error(vm, "%.40s cannot be used as a name", t);
    return 0;
}

/* A token inside { ... }. */
static int declaration(VM *vm, const char *t)
{
    Compiler *c = &vm->c;
    if (strcmp(t, "}") == 0) {
        c->want = W_ANY;
        return 0;
    }
    if (strcmp(t, "--") == 0 && c->want != W_RESULT) {
        c->word->nresults = 0;
        c->want = W_RESULT;
        return 0;
    }
    if (strcmp(t, "|") == 0 && c->want == W_PARAM) {
        c->want = W_LOCAL;
        return 0;
    }
    if (vm_check_name(vm, t))
        return -1;
    if (c->want == W_RESULT) {
        if (++c->word->nresults > MAX_RESULTS)
            return vm_error(vm, "too many results");
        return 0;
    }
    if (find_local(c, t) >= 0)
        return vm_error(vm, "%.40s is declared twice", t);
    add_local(c, t);
    if (c->want == W_PARAM)
        c->word->nparams++;
    return 0;
}

/* A word of one namespace.  The word being defined is visible to itself. */
static int find_in(const VM *vm, uint32_t ns, const char *t)
{
    const Compiler *c = &vm->c;
    if (c->in_def && c->word && c->word->ns == ns && strcmp(c->word->name, t) == 0)
        return (int)vm->nwords - 1;
    return vm_dict_find(vm, ns, t);
}

/* The word that t means here, or -1 with an error.  "space:name" is looked for
   only in that namespace, and must be public if that is not the current one.
   A plain name is looked for in the current namespace, then the built-in one. */
int vm_lookup(VM *vm, const char *t)
{
    const char *colon = strchr(t, ':');
    int i, ns;
    if (colon && colon != t && colon[1]) {
        ns = vm_space_find(vm, t, (size_t)(colon - t));
        if (ns < 0)
            return vm_error(vm, "unknown namespace %.*s",
                            (int)(colon - t < 40 ? colon - t : 40), t);
        i = find_in(vm, (uint32_t)ns, colon + 1);
        if (i >= 0 && ns != NS_BUILTIN && (uint32_t)ns != vm->ns &&
            !vm->words[i]->is_public)
            return vm_error(vm, "%.80s is private", t);
    } else {
        i = find_in(vm, vm->ns, t);
        if (i < 0)
            i = find_in(vm, NS_BUILTIN, t);
    }
    return i < 0 ? vm_error(vm, "unknown word %.80s", t) : i;
}

/* Compile a use of word i into the current word. */
int vm_compile_word(VM *vm, uint32_t i)
{
    Compiler *c = &vm->c;
    const Word *w = vm->words[i];
    if (!c->word)
        return vm_error(vm, "nothing is being compiled");
    if (w->op >= 0 && w->op < B_COUNT * M_COUNT)
        emit_binary(c, w->op / M_COUNT);
    else if (w->op >= 0)
        op_out(c, (uint32_t)w->op);
    else {
        op_out(c, w->is_var ? OP_GLOBAL : w->prim ? OP_PRIM : OP_CALL);
        word_out(c, i);
    }
    return 0;
}

int vm_compile_syntax(VM *vm, uint32_t i)
{
    if (!vm->c.word)
        return vm_error(vm, "nothing is being compiled");
    return syntax[i].fn(vm);
}

/* Run an immediate word during compilation. */
static int run_immediate(VM *vm, const Word *w)
{
    char t[24];
    if (!vm_run_word(vm, w))
        return 0;
    if (vm->errline) {
        vm_buf_text(vm->trace, "  while compiling ");
        vm_buf_text(vm->trace, vm->file);
        snprintf(t, sizeof t, ":%d\n", vm->line);
        vm_buf_text(vm->trace, t);
    }
    return -1;
}

static int token(VM *vm, const char *t)
{
    Compiler *c = &vm->c;
    Cell v;
    int i, want = c->want;

    if (want == W_NAME) {
        if (vm_check_name(vm, t))
            return -1;
        start_word(vm, t);
        c->in_def = 1;
        vm_dict_append(vm, c->word);
        text_start(vm);
        c->want = W_FIRST;
        return 0;
    }
    if (want == W_PARAM || want == W_LOCAL || want == W_RESULT)
        return declaration(vm, t);
    if (want == W_FIRST && strcmp(t, "{") == 0) {
        c->want = W_PARAM;
        return 0;
    }
    c->want = W_ANY;

    if (strcmp(t, ":") == 0 && (want == W_ANY || want == W_FIRST))
        return c_colon(vm);
    if (!c->word) {
        if (strcmp(t, ";") == 0)
            return c_semicolon(vm);
        start_word(vm, "");
    }

    switch (want) {
    case W_STORE:
        i = find_local(c, t);
        if (i >= 0) {
            emit_store(c, (uint32_t)i);
            return 0;
        }
        if (!strchr(t, ':') && find_in(vm, vm->ns, t) < 0)
            return vm_error(vm, "%.40s is not a local or a global", t);
        i = vm_lookup(vm, t);
        if (i < 0)
            return -1;
        if (vm->words[i]->is_deferred) {
            op_out(c, OP_DSTORE);
            word_out(c, (uint32_t)i);
            return 0;
        }
        if (!vm->words[i]->is_var)
            return vm_error(vm, "%.40s is not a local or a global", t);
        if (vm->words[i]->ns != vm->ns)
            return vm_error(vm, "%.80s can only be changed inside its namespace", t);
        op_out(c, OP_GSTORE);
        word_out(c, (uint32_t)i);
        return 0;
    case W_VAR:
        return vm_check_name(vm, t) ? -1 : new_global(vm, t);
    case W_TICK:
        i = vm_lookup(vm, t);
        if (i < 0)
            return -1;
        op_out(c, OP_WORDREF);
        word_out(c, (uint32_t)i);
        return 0;
    case W_HELP:                /* help can also be asked about syntax words */
        if (find_syntax(t) >= 0 || strcmp(t, ":") == 0)
            return vm_error(vm, "%.40s is part of the syntax; see the manual", t);
        i = vm_lookup(vm, t);
        if (i < 0)
            return -1;
        op_out(c, OP_WORDREF);
        word_out(c, (uint32_t)i);
        return vm_compile_word(vm, (uint32_t)vm_dict_find(vm, NS_BUILTIN, "(help)"));
    case W_NAMESPACE:
        if (vm_check_name(vm, t))
            return -1;
        if (strcmp(t, vm->spaces[NS_BUILTIN].name) == 0)
            return vm_error(vm, "%s holds the built-in words and cannot be entered", t);
        vm->ns = vm_space_open(vm, t, strlen(t));
        vm->last = NULL;
        return 0;
    case W_DEFER:
        return vm_check_name(vm, t) ? -1 : new_deferred(vm, t);
    case W_POSTPONE:
        i = find_syntax(t);
        if (i >= 0)
            op_out(c, OP_SYNTAX);
        else {
            i = vm_lookup(vm, t);
            if (i < 0)
                return -1;
            if (vm->words[i]->immediate)
                return vm_compile_word(vm, (uint32_t)i);
            op_out(c, OP_COMPILE);
        }
        word_out(c, (uint32_t)i);
        return 0;
    case W_FOR:
        if (vm_check_name(vm, t))
            return -1;
        start_for(c, t);
        return 0;
    }

    i = find_local(c, t);
    if (i >= 0) {
        op_out(c, OP_LOCAL);
        word_out(c, (uint32_t)i);
        return 0;
    }
    i = find_syntax(t);
    if (i >= 0)
        return syntax[i].fn(vm);
    i = vm_parse_number(t, &v);
    if (i < 0)
        return vm_error(vm, "integer %.40s is too large", t);
    if (i > 0) {
        if (v.tag == T_INT)
            emit_int(c, v.u.i);
        else
            emit_float(c, v.u.f);
        return 0;
    }
    i = vm_lookup(vm, t);
    if (i < 0)
        return -1;
    if (vm->words[i]->immediate)
        return run_immediate(vm, vm->words[i]);
    return vm_compile_word(vm, (uint32_t)i);
}

int vm_syntax_count(void)
{
    return (int)(sizeof syntax / sizeof *syntax);
}

static int hex_digit(char ch)
{
    return is_digit(ch) ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
         : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
}

/* Compile the string literal that starts at *sp, a quote, and move past it. */
static int string_literal(VM *vm, const char **sp)
{
    Compiler *c = &vm->c;
    const char *p = *sp + 1, *e = p;
    size_t n = 0;
    Str *s;

    if (c->want != W_ANY && c->want != W_FIRST)
        return vm_error(vm, "expected a name, not a string");
    c->want = W_ANY;
    while (*e && *e != '\n' && *e != '"')
        e += e[0] == '\\' && e[1] && e[1] != '\n' ? 2 : 1;
    if (*e != '"')
        return vm_error(vm, "string has no closing quote");
    s = vm_str_new(vm, (size_t)(e - p));   /* escapes only make it shorter */
    if (!s)
        return -1;
    while (p < e) {
        char ch = *p++;
        if (ch == '\\') {
            ch = *p++;
            if (ch == 'n')
                ch = '\n';
            else if (ch == 't')
                ch = '\t';
            else if (ch == 'x' && hex_digit(p[0]) >= 0 && hex_digit(p[1]) >= 0) {
                ch = (char)(hex_digit(p[0]) * 16 + hex_digit(p[1]));
                p += 2;
            } else if (ch != '"' && ch != '\\') {
                free(s);
                return vm_error(vm, "unknown escape \\%c in a string", ch);
            }
        }
        s->s[n++] = ch;
    }
    s->s[n] = 0;
    s->len = n;
    if (!c->word)
        start_word(vm, "");
    emit_const(c, vm_cell_obj(&s->h));
    *sp = e + 1;
    return 0;
}

int vm_is_space(char ch)
{
    return ch == ' ' || (ch >= '\t' && ch <= '\r');
}

static int end_of_line(VM *vm)
{
    Compiler *c = &vm->c;
    if (c->in_def || c->nctl || c->want != W_ANY)
        return 0;
    return run_line(vm);
}

/* Compile text.  Lines are run as they are completed unless inner is set.
   Lines are counted if counting is set. */
static int scan(VM *vm, const char *text, int inner, int counting)
{
    Compiler *c = &vm->c;
    const char *const outer = vm->src;
    char t[256];

    vm->src = text;
    if (++vm->scans == c->level)
        c->from = text;
    for (;;) {
        const char *s = vm->src;
        size_t n = 0;
        if (*s == '\n' || !*s) {
            if (!inner && end_of_line(vm))
                break;
            if (!*s) {
                text_pause(vm, outer);
                vm->scans--;
                vm->src = outer;
                return 0;
            }
            vm->src++;
            vm->line += counting;
            continue;
        }
        if (c->in_comment) {
            c->in_comment = *s != ')';
            vm->src++;
            continue;
        }
        if (vm_is_space(*s)) {
            vm->src++;
            continue;
        }
        if (*s == '"') {
            if (string_literal(vm, &vm->src))
                break;
            if (*vm->src && !vm_is_space(*vm->src)) {
                vm_error(vm, "put a space after a string");
                break;
            }
            continue;
        }
        while (s[n] && !vm_is_space(s[n]))
            n++;
        if (n >= sizeof t) {
            vm_error(vm, "word is too long");
            break;
        }
        memcpy(t, s, n);
        t[n] = 0;
        vm->src += n;
        if (strcmp(t, "\\") == 0)
            vm->src += strcspn(vm->src, "\n");
        else if (strcmp(t, "\\\\") == 0) {
            if (vm_doc_line(vm))
                break;
        } else if (strcmp(t, "(") == 0)
            c->in_comment = 1;
        else if (token(vm, t))
            break;
        else
            text_check(vm);
    }
    if (c->level == vm->scans)
        c->text_of = NULL;
    vm->scans--;
    vm->src = outer;
    return -1;
}

/* Give up on the current line or definition. */
static int abandon(VM *vm)
{
    if (!vm->errline) {         /* an error in the source, not in running it */
        vm->errfile = vm->file;
        vm->errline = vm->line;
    }
    discard_word(vm);
    vm->c.in_comment = 0;
    if (vm->fp == vm->frames)   /* not called from a running word */
        vm_drop(vm, vm_depth(vm));
    return -1;
}

int vm_eval(VM *vm, const char *source)
{
    /* From a running word: only between definitions. */
    if (vm->fp != vm->frames && (vm->c.word || vm_pending(vm)))
        return vm_error(vm, "cannot evaluate while another word is being compiled");
    return scan(vm, source, 0, vm->src == NULL) ? abandon(vm) : 0;
}

int vm_finish(VM *vm)
{
    if (!vm_pending(vm))
        return 0;
    vm_error(vm, "the file ends inside an unfinished definition,"
                 " control structure or comment");
    return abandon(vm);
}

static int load(VM *vm, const char *path)
{
    const char *file = vm->file, *text;
    int line = vm->line, rc;
    uint32_t ns = vm->ns;
    Str *s;
    if (vm->c.word || vm_pending(vm))
        return vm_error(vm, "cannot load a file while a word is being compiled");
    if (vm->nested == MAX_NESTED)
        return vm_error(vm, "calls nested too deeply");
    s = vm_read_file(vm, path);
    if (!s)
        return -1;
    text = s->s;
    if (strlen(text) != s->len)
        rc = vm_error(vm, "%.120s is not a source file", path);
    else {
        vm_set_file(vm, path);
        if (text[0] == '#' && text[1] == '!')   /* lets Unix run the file */
            text += strcspn(text, "\n");
        rc = scan(vm, text, 0, 1) ? abandon(vm) : vm_finish(vm);
        vm->file = file;
        vm->line = line;
        vm->ns = ns;            /* namespace lasts to the end of the file */
        vm->spaces[ns].gone = 0;        /* the file may have erased it */
        vm->last = NULL;
    }
    vm_obj_free(&s->h);
    return rc;
}

int vm_load(VM *vm, const char *path)
{
    int rc = load(vm, path);
    if (rc && vm->fp == vm->frames)     /* not called from a running word */
        vm_drop(vm, vm_depth(vm));
    return rc;
}

/* ---- words for extending the compiler ----------------------------------------- */

/* x literal: compile code that pushes x. */
static int p_literal(VM *vm)
{
    Compiler *c = &vm->c;
    Cell v;
    if (vm_need(vm, "literal", 1))
        return -1;
    if (!c->word)
        return vm_error(vm, "nothing is being compiled");
    v = *--vm->sp;
    switch (v.tag) {
    case T_INT:   emit_int(c, v.u.i); break;
    case T_FLOAT: emit_float(c, v.u.f); break;
    default:      emit_const(c, v);
    }
    return 0;
}

/* The next word of the source line, as a string. */
static int p_parse_name(VM *vm)
{
    const char *s = vm->src;
    size_t n = 0;
    while (s && *s != '\n' && vm_is_space(*s))
        s++;
    if (!s || !*s || *s == '\n')
        return vm_error(vm, "parse-name found nothing more on the line");
    while (s[n] && !vm_is_space(s[n]))
        n++;
    vm->src = s + n;
    return vm_push_string(vm, s, n);
}

/* text evaluate: during compilation, compile the text into the current word;
   otherwise run it. */
static int p_evaluate(VM *vm)
{
    Compiler *c = &vm->c;
    int inner = c->word != NULL, in_def = c->in_def, rc;
    size_t nwords = vm->nwords;
    Cell text;
    if (!vm_get_string(vm, 1, NULL))
        return -1;
    text = *--vm->sp;           /* keeps the text alive while it is read */
    if (vm->nested == MAX_NESTED)
        rc = vm_error(vm, "calls nested too deeply");
    else {
        vm->nested++;
        rc = scan(vm, ((Str *)text.u.obj)->s, inner, 0);
        vm->nested--;
    }
    if (!rc && (c->in_comment || (!inner && vm_pending(vm))))
        rc = vm_error(vm, "the text given to evaluate is unfinished");
    if (rc) {
        c->in_comment = 0;
        c->want = W_ANY;        /* the error may be caught */
        if (!inner || (c->in_def && (!in_def || vm->nwords != nwords)))
            discard_word(vm);   /* a definition begun in the text */
    }
    RELEASE(text);
    return rc;
}

const Prim vm_compile_prims[] = {
    { "literal", p_literal },
    { "parse-name", p_parse_name }, { "evaluate", p_evaluate }, { NULL, NULL }
};

int vm_pending(const VM *vm)
{
    const Compiler *c = &vm->c;
    return c->in_def || c->nctl || c->want != W_ANY || c->in_comment;
}

void vm_compiler_init(VM *vm)
{
    memset(&vm->c, 0, sizeof vm->c);
    vm->c.line = &vm->line;
}

void vm_compiler_free(VM *vm)
{
    Compiler *c = &vm->c;
    vm_drop(vm, vm_depth(vm));
    discard_word(vm);
    free(c->starts);
    free(c->ctl);
    free(c->names);
    free(c->text.s);
}
