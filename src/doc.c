/* doc.c - comments that are kept with a word, and help, which shows them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vm.h"

/* The rest of the source line, after \\, belongs to the word being defined or
   else to the last one defined.  More lines may follow. */
int vm_doc_line(VM *vm)
{
    Word *w = vm->c.in_def ? vm->c.word : vm->last;
    const char *s = vm->src;
    size_t n = strcspn(s, "\n"), old;
    vm->src += n;
    if (!w)
        return vm_error(vm, "\\\\ needs a definition before it");
    if (n && vm_is_space(*s)) {
        s++;
        n--;
    }
    while (n && vm_is_space(s[n - 1]))
        n--;
    old = w->doc ? strlen(w->doc) + 1 : 0;
    w->doc = vm_xrealloc(w->doc, old + n + 1);
    if (old)
        w->doc[old - 1] = '\n';
    memcpy(w->doc + old, s, n);
    w->doc[old + n] = 0;
    if (vm->c.in_def)
        w->doc_inside = old + n + 1;
    return 0;
}

static const Word *word_arg(VM *vm, const char *name)
{
    if (vm_need(vm, name, 1))
        return NULL;
    if (TOP(1).tag != T_WORD) {
        vm_wrong(vm, name, TOP(1));
        return NULL;
    }
    return vm->words[TOP(1).u.word];
}

static int p_doc(VM *vm)                /* word doc: its comment, or nil */
{
    const Word *w = word_arg(vm, "doc");
    if (!w)
        return -1;
    if (!w->doc)
        return vm_drop(vm, 1) || vm_push_nil(vm) ? -1 : 0;
    return vm_result_text(vm, 1, w->doc, strlen(w->doc));
}

/* Print the { ... } of a definition on one line, if it has one. */
static void print_declaration(const char *text)
{
    const char *p = text;
    int n = 0, open = 0;        /* tokens so far, leaving out comments */
    while (p && *p) {
        size_t len;
        while (vm_is_space(*p))
            p++;
        len = 0;
        while (p[len] && !vm_is_space(p[len]))
            len++;
        if ((len == 1 && *p == '\\') || (len == 2 && !memcmp(p, "\\\\", 2)))
            p += strcspn(p, "\n");
        else if (len == 1 && *p == '(') {
            p += strcspn(p, ")");
            p += *p == ')';         /* a damaged image may lack it */
        } else {
            n++;
            if (n == 3 && !(len == 1 && *p == '{'))
                return;         /* the first two are the colon and the name */
            if (n >= 3) {
                open = 1;
                printf(" %.*s", (int)len, p);
            }
            if (open && len == 1 && *p == '}')
                return;
            p += len;
        }
    }
}

/* word (help): what "help name" runs. */
static int p_help(VM *vm)
{
    const Word *w = word_arg(vm, "help");
    const char *s;
    if (!w)
        return -1;
    fputs(w->full, stdout);
    if (w->is_var)
        fputs(", a global variable", stdout);
    else if (w->is_deferred)
        fputs(", a deferred word", stdout);
    else if (w->ns == NS_BUILTIN)
        fputs(", a built-in word", stdout);
    else if (w->prim)
        fputs(", a word written in C", stdout);
    else
        print_declaration(w->text);
    putchar('\n');
    for (s = w->doc; s; ) {
        size_t n = strcspn(s, "\n");
        printf("%s%.*s\n", n ? "    " : "", (int)n, s);
        s = s[n] ? s + n + 1 : NULL;
    }
    return vm_drop(vm, 1);
}

const Prim vm_doc_prims[] = {
    { "doc", p_doc }, { "(help)", p_help }, { NULL, NULL }
};
