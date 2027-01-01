/* space.c - listing, erasing and saving namespaces. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vm.h"

/* ---- finding everything that is in use --------------------------------------

   Starts from some words and values and follows every reference.  Lists are
   used instead of recursion, so depth and circles do no harm. */

int vm_op_args(uint32_t op)
{
    static const int mode_args[M_COUNT] = { 0, 1, 1, 2, 2 };
    if (op < OP_BIN(B_COUNT, 0))
        return mode_args[op % M_COUNT];
    if (op < OP_INT)                    /* with an offset or a local as well */
        return mode_args[op % M_COUNT] + 1;
    switch (op) {
    case OP_INT64: case OP_FLOAT: case OP_FOR: case OP_NEXT:
        return 2;
    case OP_INT: case OP_WORDREF: case OP_LOCAL: case OP_STORE: case OP_CALL:
    case OP_PRIM: case OP_JUMP: case OP_JZ: case OP_CONST: case OP_GLOBAL:
    case OP_GSTORE: case OP_DEFERRED: case OP_DSTORE: case OP_COMPILE: case OP_SYNTAX:
        return 1;
    default:
        return op <= OP_SYNTAX ? 0 : -1;
    }
}

int vm_op_has_word(uint32_t op)
{
    switch (op) {
    case OP_WORDREF: case OP_CALL: case OP_PRIM: case OP_GLOBAL: case OP_GSTORE:
    case OP_DEFERRED: case OP_DSTORE: case OP_COMPILE:
        return 1;
    default:
        return 0;
    }
}

void vm_reach_init(Reach *r, VM *vm, int follow)
{
    memset(r, 0, sizeof *r);
    r->vm = vm;
    r->follow = follow;
    r->word = vm_xrealloc(NULL, vm->nwords);
    memset(r->word, 0, vm->nwords);
    r->words = vm_xrealloc(NULL, vm->nwords * sizeof *r->words);
    r->objs = NULL;
    r->hash = NULL;
}

void vm_reach_free(Reach *r)
{
    free(r->word);
    free(r->words);
    free(r->objs);
    free(r->hash);
}

void vm_reach_word(Reach *r, uint32_t i)
{
    if (!r->word[i]) {
        r->word[i] = 1;
        r->words[r->nwords++] = i;
    }
}

static size_t obj_slot(const Reach *r, const Obj *o)
{
    size_t i = (size_t)(((uint64_t)(uintptr_t)o >> 4) * UINT64_C(0x9e3779b97f4a7c15) >> 20)
               & (r->hashcap - 1);
    while (r->hash[i] && r->objs[r->hash[i] - 1] != o)
        i = (i + 1) & (r->hashcap - 1);
    return i;
}

uint32_t vm_reach_obj(Reach *r, const Obj *o)
{
    return r->hash[obj_slot(r, o)] - 1;
}

void vm_reach_cell(Reach *r, Cell c)
{
    size_t i;
    if (c.tag == T_WORD) {
        if (r->follow)
            vm_reach_word(r, c.u.word);
        return;
    }
    if (!IS_OBJ(c))
        return;
    if (r->nobjs * 2 >= r->hashcap) {
        r->hashcap = r->hashcap ? r->hashcap * 2 : 64;
        r->hash = vm_xrealloc(r->hash, r->hashcap * sizeof *r->hash);
        memset(r->hash, 0, r->hashcap * sizeof *r->hash);
        for (i = 0; i < r->nobjs; i++)
            r->hash[obj_slot(r, r->objs[i])] = (uint32_t)i + 1;
    }
    i = obj_slot(r, c.u.obj);
    if (r->hash[i])
        return;
    if (r->nobjs == r->objcap) {
        r->objcap = r->objcap ? r->objcap * 2 : 64;
        r->objs = vm_xrealloc(r->objs, r->objcap * sizeof *r->objs);
    }
    r->objs[r->nobjs++] = c.u.obj;
    r->hash[i] = (uint32_t)r->nobjs;
}

/* What a word refers to. */
static void reach_into(Reach *r, const Word *w)
{
    size_t i;
    for (i = 0; i < w->nconsts; i++)
        vm_reach_cell(r, w->consts[i]);
    vm_reach_cell(r, w->value);
    if (r->follow)
        for (i = 0; i < w->ncode; i += 1 + (size_t)vm_op_args(w->code[i]))
            if (vm_op_has_word(w->code[i]))
                vm_reach_word(r, w->code[i + 1]);
}

/* What the arrays refer to. */
static void reach_objs(Reach *r)
{
    size_t i;
    while (r->doneobjs < r->nobjs) {
        const Obj *o = r->objs[r->doneobjs++];
        if (o->is_array)
            for (i = 0; i < ((const Arr *)o)->len; i++)
                vm_reach_cell(r, ((const Arr *)o)->v[i]);
    }
}

/* Everything that the words and objects found so far lead to. */
void vm_reach_run(Reach *r)
{
    reach_objs(r);
    while (r->donewords < r->nwords) {
        reach_into(r, r->vm->words[r->words[r->donewords++]]);
        reach_objs(r);
    }
}

/* ---- erasing ------------------------------------------------------------------ */

int vm_space_busy(VM *vm, const char *what)
{
    if (vm->c.word || vm_pending(vm))
        return vm_error(vm, "%s cannot be used while a word is being compiled", what);
    return 0;
}

/* Take away the names in a namespace.  Words written in C stay, as nothing in
   the language could bring them back.  One that had been redefined gets its name
   back. */
void vm_space_unname(VM *vm, uint32_t ns)
{
    size_t i;
    int left = 0;
    for (i = 0; i < vm->nwords; i++) {
        Word *w = vm->words[i];
        if (!w || w->ns != ns)
            continue;
        if (w->prim)
            left = 1;
        else
            w->erased = 1;
    }
    vm_dict_forget(vm);
    for (i = 0; left && i < vm->nwords; i++)
        if (vm->words[i] && vm->words[i]->ns == ns && vm->words[i]->prim)
            vm_dict_publish(vm, (uint32_t)i);
    vm->last = NULL;
    vm->spaces[ns].gone = !left && ns != NS_MAIN && ns != vm->ns;
}

/* Free the erased words that nothing uses any more: no other word, no value,
   nothing on a stack, and no word that is running. */
void vm_space_sweep(VM *vm)
{
    Reach r;
    size_t i;
    const Cell *c;
    const Frame *f;
    vm_reach_init(&r, vm, 1);
    for (i = 0; i < vm->nwords; i++)
        if (vm->words[i] && !vm->words[i]->erased)
            vm_reach_word(&r, (uint32_t)i);
    for (c = vm->stack; c < vm->sp; c++)
        vm_reach_cell(&r, *c);
    for (c = vm->locals; c < vm->ltop; c++)
        vm_reach_cell(&r, *c);
    vm_reach_cell(&r, vm->thrown);
    for (f = vm->frames; f < vm->fp; f++) {
        const Word *w = f->word;        /* perhaps a line, which has no number */
        reach_into(&r, w);
        for (i = 0; w->erased && i < vm->nwords; i++)
            if (vm->words[i] == w)
                vm_reach_word(&r, (uint32_t)i);
    }
    vm_reach_run(&r);
    for (i = 0; i < vm->nwords; i++)
        if (vm->words[i] && !r.word[i]) {
            vm_word_free(vm->words[i]);
            vm->words[i] = NULL;
        }
    vm_reach_free(&r);
}

/* The namespace named at pos, or -1 with an error. */
static int space_arg(VM *vm, int pos, const char *done)
{
    size_t n;
    const char *s = vm_get_string(vm, pos, &n);
    int ns;
    if (!s)
        return -1;
    ns = vm_space_find(vm, s, n);
    if (ns < 0)
        return vm_error(vm, "unknown namespace %.40s", s);
    if (ns == NS_BUILTIN)
        return vm_error(vm, "%s holds the built-in words and cannot be %s", s, done);
    return ns;
}

static int p_erase(VM *vm)              /* name erase-namespace */
{
    int ns;
    if (vm_space_busy(vm, "erase-namespace"))
        return -1;
    ns = space_arg(vm, 1, "erased");
    if (ns < 0)
        return -1;
    vm_drop(vm, 1);
    vm_space_unname(vm, (uint32_t)ns);
    vm_space_sweep(vm);
    return 0;
}

/* Back to how things were at the start, but for words written in C. */
static int p_erase_all(VM *vm)
{
    uint32_t ns;
    if (vm_space_busy(vm, "erase-all"))
        return -1;
    vm_drop(vm, vm_depth(vm));
    vm->ns = NS_MAIN;
    for (ns = NS_MAIN; ns < vm->nspaces; ns++)
        vm_space_unname(vm, ns);
    vm_space_sweep(vm);
    return 0;
}

/* ---- listing --------------------------------------------------------------------- */

static int is_named(const VM *vm, size_t i)
{
    const Word *w = vm->words[i];
    return w && !w->erased && (size_t)vm_dict_find(vm, w->ns, w->name) == i;
}

/* The memory of a namespace: its words, and the values they hold. */
static int64_t space_bytes(VM *vm, uint32_t ns)
{
    Reach r;
    size_t i, n = 0;
    vm_reach_init(&r, vm, 0);
    for (i = 0; i < vm->nwords; i++) {
        const Word *w = vm->words[i];
        if (!w || w->erased || w->ns != ns)
            continue;
        vm_reach_word(&r, (uint32_t)i);
        n += sizeof *w + strlen(w->name) + strlen(w->full) + 2 +
             w->ncode * sizeof *w->code + w->nlines * sizeof *w->lines +
             w->nconsts * sizeof *w->consts + (w->text ? strlen(w->text) + 1 : 0) +
             (w->doc ? strlen(w->doc) + 1 : 0);
    }
    vm_reach_run(&r);
    for (i = 0; i < r.nobjs; i++)
        n += r.objs[i]->is_array ? sizeof(Arr) + ((Arr *)r.objs[i])->cap * sizeof(Cell)
                                 : sizeof(Str) + ((Str *)r.objs[i])->len + 1;
    vm_reach_free(&r);
    return (int64_t)n;
}

/* An array with [ name words bytes ] for each namespace. */
static int p_list(VM *vm)
{
    uint32_t ns;
    int n = 0;
    for (ns = 0; ns < vm->nspaces; ns++) {
        const char *name = vm->spaces[ns].name;
        int64_t words = 0;
        size_t i;
        if (vm->spaces[ns].gone)
            continue;
        for (i = 0; i < vm->nwords; i++)
            words += is_named(vm, i) && vm->words[i]->ns == ns;
        if (vm_push_string(vm, name, strlen(name)) || vm_push_int(vm, words) ||
            vm_push_int(vm, space_bytes(vm, ns)) || vm_make_array(vm, 3))
            return -1;
        n++;
    }
    return vm_make_array(vm, n);
}

/* ---- saving as source ---------------------------------------------------------------

   Words are written in the order they were defined, so every name means what it
   meant then.  A word that was redefined is left out unless it is still used. */

/* Is name one of the tokens of the text? */
static int mentions(const char *text, const char *name)
{
    size_t n = strlen(name);
    const char *p = text;
    while (p && (p = strstr(p, name)) != NULL) {
        if ((p == text || vm_is_space(p[-1]) || p[-1] == ':' || p[-1] == '"') &&
            (!p[n] || vm_is_space(p[n]) || p[n] == '"'))
            return 1;
        p++;
    }
    return 0;
}

static int code_uses(const Word *w, uint32_t word)
{
    size_t i;
    for (i = 0; i < w->ncode; i += 1 + (size_t)vm_op_args(w->code[i]))
        if (vm_op_has_word(w->code[i]) && w->code[i + 1] == word)
            return 1;
    return 0;
}

/* Set keep[i] for the words of a namespace that have to be saved: those with a
   name, and older ones that a kept word used before they were redefined. */
void vm_space_needed(VM *vm, uint32_t ns, unsigned char *keep)
{
    Reach r;
    size_t i, j;
    vm_reach_init(&r, vm, 1);
    for (i = 0; i < vm->nwords; i++)
        if (is_named(vm, i) && vm->words[i]->ns == ns) {
            keep[i] = 1;
            vm_reach_cell(&r, vm->words[i]->value);
        }
    reach_objs(&r);             /* r.word now marks the words held as values */
    for (i = vm->nwords; i-- > 0; ) {
        const Word *w = vm->words[i];
        if (!w || w->erased || w->ns != ns || keep[i])
            continue;
        keep[i] = r.word[i];
        for (j = i + 1; j < vm->nwords && !keep[i]; j++) {
            const Word *u = vm->words[j];
            if (!u || u->erased || u->ns != ns)
                continue;
            if (strcmp(u->name, w->name) == 0)
                break;          /* from here on the name means the newer one */
            keep[i] = keep[j] && (mentions(u->text, w->name) || code_uses(u, (uint32_t)i));
        }
    }
    vm_reach_free(&r);
}

typedef struct {
    VM      *vm;
    uint32_t ns;
    const unsigned char *keep;
    uint32_t owner;             /* the word whose value is being written */
    int      depth;             /* of the array being measured */
    Buf      b;
} Saver;

/* The word that takes the name of word i, or nwords if none does. */
static size_t replaced_at(const Saver *s, size_t i)
{
    size_t j;
    for (j = i + 1; j < s->vm->nwords; j++)
        if (s->keep[j] && strcmp(s->vm->words[j]->name, s->vm->words[i]->name) == 0)
            break;
    return j;
}

/* How many values c consists of; -1 with an error if it cannot be written.
   *after becomes the last word of this namespace that it refers to. */
static long measure(Saver *s, Cell c, size_t *after)
{
    VM *vm = s->vm;
    const char *name = vm->words[s->owner]->full;
    long n = 1, m;
    size_t i;
    if (c.tag == T_WORD) {
        const Word *w = vm->words[c.u.word];
        if (w->ns == s->ns && s->keep[c.u.word]) {
            if (c.u.word > *after)
                *after = c.u.word;
        } else if (!is_named(vm, c.u.word))
            return vm_error(vm, "cannot save %.80s as text: it holds an old definition of %.80s",
                            name, w->full);
        else if (w->ns != s->ns && w->ns != NS_BUILTIN && !w->is_public)
            return vm_error(vm, "cannot save %.80s as text: it holds %.80s, which is private",
                            name, w->full);
    } else if (c.tag == T_MARK)
        return vm_error(vm, "cannot save %.80s as text: it holds the start of an array", name);
    else if (c.tag == T_ARR) {
        Arr *a = ARR(c);
        if (a->busy)
            return vm_error(vm, "cannot save %.80s as text: it holds an array that contains"
                                " itself", name);
        if (s->depth == 1000)
            return vm_error(vm, "cannot save %.80s as text: its arrays are nested too deeply",
                            name);
        a->busy = 1;
        s->depth++;
        for (i = 0; i < a->len && n >= 0; i++) {
            m = measure(s, a->v[i], after);
            n = m < 0 ? -1 : n + m;
            if (n > (long)MAX_LEN)      /* the same arrays, over and over */
                n = vm_error(vm, "cannot save %.80s as text: it is too large", name);
        }
        s->depth--;
        a->busy = 0;
    }
    return n;
}

enum { PER_LINE = 2000 };       /* values; a line has to fit on the stack */

/* Write source that leaves c on the stack.  A large array is put together from
   several lines. */
static void write_value(Saver *s, Cell c)
{
    VM *vm = s->vm;
    Buf *b = &s->b;
    size_t i, none = 0;
    if (c.tag == T_WORD) {
        const Word *w = vm->words[c.u.word];
        vm_buf_text(b, "' ");
        if (w->ns != s->ns) {
            vm_buf_text(b, vm->spaces[w->ns].name);
            vm_buf_text(b, ":");
        }
        vm_buf_text(b, w->name);
    } else if (c.tag == T_FLOAT && c.u.f != c.u.f)
        vm_buf_text(b, "1e999 1e999 forthright:-");     /* infinity less infinity */
    else if (c.tag == T_FLOAT && c.u.f - c.u.f != 0)
        vm_buf_text(b, c.u.f > 0 ? "1e999" : "-1e999");
    else if (c.tag == T_ARR && measure(s, c, &none) <= PER_LINE) {
        vm_buf_text(b, "[ ");
        for (i = 0; i < ARR(c)->len; i++) {
            write_value(s, ARR(c)->v[i]);
            vm_buf_text(b, " ");
        }
        vm_buf_text(b, "]");
    } else if (c.tag == T_ARR) {
        long room = 0, n;
        int open = 0;                   /* a line is being filled */
        vm_buf_text(b, "[ ]\n");
        for (i = 0; i < ARR(c)->len; i++) {
            Cell e = ARR(c)->v[i];
            n = measure(s, e, &none);
            if (open && n > room) {
                vm_buf_text(b, "] forthright:&\n");
                open = 0;
            }
            if (n > PER_LINE) {         /* it needs lines of its own */
                write_value(s, e);
                vm_buf_text(b, " forthright:over forthright:push\n");
                continue;
            }
            if (!open) {
                vm_buf_text(b, "[ ");
                open = 1;
                room = PER_LINE;
            }
            write_value(s, e);
            vm_buf_text(b, " ");
            room -= n;
        }
        if (open)
            vm_buf_text(b, "] forthright:&");
        else if (b->len && b->s[b->len - 1] == '\n' && ARR(c)->len)
            b->len--;                   /* the last line can go on */
    } else
        vm_buf_cell(b, vm, c, 0);
}

/* A comment that names the other namespaces this one needs. */
static void write_needs(Saver *s)
{
    VM *vm = s->vm;
    Reach r;
    size_t i;
    uint32_t ns;
    int n = 0;
    vm_reach_init(&r, vm, 1);
    for (i = 0; i < vm->nwords; i++)
        if (s->keep[i])
            reach_into(&r, vm->words[i]);
    reach_objs(&r);
    for (ns = NS_MAIN; ns < vm->nspaces; ns++) {
        for (i = 0; i < vm->nwords; i++)
            if (r.word[i] && vm->words[i]->ns == ns && ns != s->ns)
                break;
        if (i < vm->nwords) {
            vm_buf_text(&s->b, n++ ? ", " : "\\ It uses these namespaces: ");
            vm_buf_text(&s->b, vm->spaces[ns].name);
        }
    }
    vm_buf_text(&s->b, n ? "\n" : "");
    vm_reach_free(&r);
}

/* Will every name in the value of word i, and its own, still mean the same
   just after word "after" is defined? */
static int check_names(Saver *s, size_t i, size_t after)
{
    VM *vm = s->vm;
    Reach r;
    size_t j;
    int rc = 0;
    vm_reach_init(&r, vm, 1);
    vm_reach_word(&r, (uint32_t)i);
    vm_reach_cell(&r, vm->words[i]->value);
    reach_objs(&r);
    for (j = 0; j < r.nwords && !rc; j++)
        if (s->keep[r.words[j]] && replaced_at(s, r.words[j]) <= after)
            rc = vm_error(vm, "cannot save %.80s as text: it holds an old definition of %.80s",
                          vm->words[i]->full, vm->words[r.words[j]]->full);
    vm_reach_free(&r);
    return rc;
}

/* The kept comments that are not inside the definition. */
static void write_doc(Buf *b, const Word *w)
{
    const char *s = w->doc;
    if (s && w->doc_inside)
        s = w->doc_inside > strlen(s) ? NULL : s + w->doc_inside;
    while (s) {
        size_t n = strcspn(s, "\n");
        vm_buf_text(b, n ? "\\\\ " : "\\\\");
        vm_buf_add(b, s, n);
        vm_buf_text(b, "\n");
        s = s[n] ? s + n + 1 : NULL;
    }
}

static int write_space(Saver *s)
{
    VM *vm = s->vm;
    Buf *b = &s->b;
    size_t i, j, waiting = 0, *when = vm_xrealloc(NULL, vm->nwords * sizeof *when);
    int rc = -1;

    vm_buf_text(b, SAVED_BEFORE);
    vm_buf_text(b, vm->spaces[s->ns].name);
    vm_buf_text(b, SAVED_AFTER "\n");
    write_needs(s);
    vm_buf_text(b, "\nnamespace ");
    vm_buf_text(b, vm->spaces[s->ns].name);
    vm_buf_text(b, "\n\n");

    for (i = 0; i < vm->nwords; i++) {
        const Word *w = vm->words[i];
        when[i] = 0;            /* the word after which to set its value */
        if (!s->keep[i])
            continue;
        s->owner = (uint32_t)i;
        if (w->prim) {
            vm_buf_text(b, "\\ ");
            vm_buf_text(b, w->name);
            vm_buf_text(b, " is written in C.  The program has to provide it.\n");
            continue;
        }
        if (w->is_var || w->is_deferred) {
            size_t after = i;
            if (measure(s, w->value, &after) < 0 || check_names(s, i, after))
                goto done;
            if (w->is_var) {
                if (after == i)
                    write_value(s, w->value);
                else
                    vm_buf_text(b, "nil");
                vm_buf_text(b, " var ");
            } else
                vm_buf_text(b, "defer ");
            vm_buf_text(b, w->name);
            if (after > i || (w->is_deferred && w->value.tag == T_WORD)) {
                when[i] = after + 1;
                waiting++;
            }
        } else if (w->took_stack) {
            vm_error(vm, "cannot save %.80s as text: its definition used values from the stack",
                     w->full);
            goto done;
        } else if (!w->text) {
            vm_error(vm, "cannot save %.80s as text: its source is not known", w->full);
            goto done;
        } else
            vm_buf_text(b, w->text);
        vm_buf_text(b, w->immediate ? " immediate" : "");
        vm_buf_text(b, w->is_public ? " public\n" : "\n");
        write_doc(b, w);
        for (j = 0; waiting && j <= i; j++)
            if (when[j] == i + 1) {
                write_value(s, vm->words[j]->value);
                vm_buf_text(b, " -> ");
                vm_buf_text(b, vm->words[j]->name);
                vm_buf_text(b, "\n");
                waiting--;
            }
    }
    rc = 0;
done:
    free(when);
    return rc;
}

static int p_save(VM *vm)               /* name file save-namespace */
{
    Saver s;
    unsigned char *keep;
    const char *file;
    int ns, rc;
    if (vm_space_busy(vm, "save-namespace"))
        return -1;
    file = vm_file_name(vm, 1);
    ns = file ? space_arg(vm, 2, "saved") : -1;
    if (ns < 0)
        return -1;
    keep = vm_xrealloc(NULL, vm->nwords);
    memset(keep, 0, vm->nwords);
    vm_space_needed(vm, (uint32_t)ns, keep);
    memset(&s, 0, sizeof s);
    s.vm = vm;
    s.ns = (uint32_t)ns;
    s.keep = keep;
    rc = write_space(&s);
    if (!rc)                    /* only now is an older file touched */
        rc = vm_write_file(vm, file, "wb", s.b.s, s.b.len);
    free(s.b.s);
    free(keep);
    return rc ? -1 : vm_drop(vm, 2);
}

const Prim vm_space_prims[] = {
    { "namespace-list", p_list }, { "erase-namespace", p_erase },
    { "erase-all", p_erase_all },
    { "save-namespace", p_save }, { NULL, NULL }
};
