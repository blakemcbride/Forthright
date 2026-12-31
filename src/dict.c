/* dict.c - the word table and the name lookup. */
#include <stdlib.h>
#include <string.h>
#include "vm.h"

static size_t hash_name(uint32_t ns, const char *s)
{
    uint32_t h = (2166136261u ^ ns) * 16777619u;
    while (*s)
        h = (h ^ (unsigned char)*s++) * 16777619u;
    return h;
}

Word *vm_word_new(const VM *vm, uint32_t ns, const char *name)
{
    Word *w = vm_xrealloc(NULL, sizeof *w);
    memset(w, 0, sizeof *w);
    w->name = vm_xstrdup(name);
    w->ns = ns;
    if (*name && ns > NS_MAIN) {
        size_t n = strlen(vm->spaces[ns].name);
        w->full = vm_xrealloc(NULL, n + strlen(name) + 2);
        memcpy(w->full, vm->spaces[ns].name, n);
        w->full[n] = ':';
        strcpy(w->full + n + 1, name);
    } else
        w->full = vm_xstrdup(name);
    w->prim = NULL;
    w->code = NULL;
    w->consts = NULL;
    w->file = NULL;
    w->lines = NULL;
    w->value.tag = T_NIL;
    w->op = -1;
    w->nresults = -1;
    return w;
}

void vm_word_free(Word *w)
{
    if (w) {
        size_t i;
        for (i = 0; i < w->nconsts; i++)
            RELEASE(w->consts[i]);
        RELEASE(w->value);
        free(w->consts);
        free(w->lines);
        free(w->name);
        free(w->full);
        free(w->code);
        free(w->text);
        free(w->doc);
        free(w);
    }
}

uint32_t vm_dict_append(VM *vm, Word *w)
{
    if (vm->nwords == vm->wordcap) {
        vm->wordcap = vm->wordcap ? vm->wordcap * 2 : 256;
        vm->words = vm_xrealloc(vm->words, vm->wordcap * sizeof *vm->words);
    }
    vm->words[vm->nwords] = w;
    return (uint32_t)vm->nwords++;
}

static size_t find_slot(const VM *vm, uint32_t ns, const char *name)
{
    size_t i = hash_name(ns, name) & (vm->hashcap - 1);
    while (vm->hash[i]) {
        const Word *w = vm->words[vm->hash[i] - 1];
        if (w->ns == ns && strcmp(w->name, name) == 0)
            break;
        i = (i + 1) & (vm->hashcap - 1);
    }
    return i;
}

/* Make the table again, without the words that have been erased. */
static void rebuild(VM *vm, size_t cap)
{
    uint32_t *old = vm->hash;
    size_t oldcap = vm->hashcap, i;
    vm->hashcap = cap;
    vm->hash = vm_xrealloc(NULL, cap * sizeof *vm->hash);
    memset(vm->hash, 0, cap * sizeof *vm->hash);
    for (i = 0; i < oldcap; i++)
        if (old[i]) {
            const Word *w = vm->words[old[i] - 1];
            if (!w->erased)
                vm->hash[find_slot(vm, w->ns, w->name)] = old[i];
        }
    free(old);
}

void vm_dict_forget(VM *vm)
{
    rebuild(vm, vm->hashcap);
}

/* Make a word findable.  Replaces an older word of the same name; code that
   already calls the old one keeps doing so. */
void vm_dict_publish(VM *vm, uint32_t index)
{
    if (vm->nwords * 2 > vm->hashcap) {
        size_t cap = vm->hashcap ? vm->hashcap * 2 : 1024;
        while (vm->nwords * 2 > cap)
            cap *= 2;
        rebuild(vm, cap);
    }
    vm->hash[find_slot(vm, vm->words[index]->ns, vm->words[index]->name)] = index + 1;
}

int vm_dict_find(const VM *vm, uint32_t ns, const char *name)
{
    return (int)vm->hash[find_slot(vm, ns, name)] - 1;
}

static int same_space(const VM *vm, uint32_t i, const char *name, size_t len)
{
    return strlen(vm->spaces[i].name) == len && memcmp(vm->spaces[i].name, name, len) == 0;
}

int vm_space_find(const VM *vm, const char *name, size_t len)
{
    uint32_t i;
    for (i = 0; i < vm->nspaces; i++)
        if (!vm->spaces[i].gone && same_space(vm, i, name, len))
            return (int)i;
    return -1;
}

uint32_t vm_space_open(VM *vm, const char *name, size_t len)
{
    uint32_t i = vm_space_slot(vm, name, len);
    vm->spaces[i].gone = 0;
    return i;
}

uint32_t vm_space_slot(VM *vm, const char *name, size_t len)
{
    uint32_t i;
    char *s;
    for (i = 0; i < vm->nspaces; i++)
        if (same_space(vm, i, name, len))
            return i;
    vm->spaces = vm_xrealloc(vm->spaces, (vm->nspaces + 1) * sizeof *vm->spaces);
    s = vm_xrealloc(NULL, len + 1);
    memcpy(s, name, len);
    s[len] = 0;
    vm->spaces[vm->nspaces].name = s;
    vm->spaces[vm->nspaces].gone = 1;
    return vm->nspaces++;
}
