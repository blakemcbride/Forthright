/* value.c - cells and memory. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vm.h"

void *vm_xrealloc(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (!p) {
        fputs("out of memory\n", stderr);
        exit(EXIT_FAILURE);
    }
    return p;
}

char *vm_xstrdup(const char *s)
{
    size_t n = strlen(s) + 1;
    return memcpy(vm_xrealloc(NULL, n), s, n);
}

Cell vm_cell_int(int64_t i)
{
    Cell c;
    c.tag = T_INT;
    c.u.i = i;
    return c;
}

Cell vm_cell_float(double f)
{
    Cell c;
    c.tag = T_FLOAT;
    c.u.f = f;
    return c;
}

int vm_cell_true(Cell c)
{
    switch (c.tag) {
    case T_INT:   return c.u.i != 0;
    case T_FLOAT: return c.u.f != 0.0;
    case T_NIL:   return 0;
    default:      return 1;
    }
}

const char *vm_type_name(Cell c)
{
    static const char *const names[] = {
        "integer", "float", "nil", "word", "array start", "string", "array"
    };
    return names[c.tag];
}
