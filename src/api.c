/* api.c - the parts of forthright.h that are not in other files. */
#include <string.h>
#include "vm.h"

_Static_assert((int)VM_INT == (int)T_INT && (int)VM_FLOAT == (int)T_FLOAT &&
               (int)VM_NIL == (int)T_NIL && (int)VM_WORD == (int)T_WORD &&
               (int)VM_STRING == (int)T_STR && (int)VM_ARRAY == (int)T_ARR,
               "public and internal type numbers differ");

void  vm_set_data(VM *vm, void *data) { vm->data = data; }
void *vm_get_data(const VM *vm)       { return vm->data; }
const char *vm_message(const VM *vm)  { return vm->err; }
const char *vm_namespace(const VM *vm) { return vm->spaces[vm->ns].name; }

int vm_register(VM *vm, const char *name, VMFn fn)
{
    const char *colon = strchr(name, ':');
    uint32_t ns = NS_BUILTIN;
    char space[64];
    Word *w;
    if (vm->c.in_def)
        return vm_error(vm, "cannot register a word inside a definition");
    if (colon) {
        size_t n = (size_t)(colon - name);
        if (n >= sizeof space)
            return vm_error(vm, "the name of the namespace is too long");
        memcpy(space, name, n);
        space[n] = 0;
        name = colon + 1;
        if (vm_check_name(vm, space) || vm_check_name(vm, name))
            return -1;
        ns = vm_space_open(vm, space, n);
    } else if (vm_check_name(vm, name))
        return -1;
    w = vm_word_new(vm, ns, name);
    w->is_public = 1;
    w->prim = fn;
    vm_dict_publish(vm, vm_dict_append(vm, w));
    return 0;
}

int vm_call(VM *vm, const char *name)
{
    int in_def = vm->c.in_def, i, rc;
    vm->c.in_def = 0;           /* a word that is not finished cannot be run */
    i = vm_lookup(vm, name);
    vm->c.in_def = in_def;
    if (i < 0)
        rc = -1;
    else if (vm->words[i]->prim && vm->nested == MAX_NESTED)
        rc = vm_error(vm, "calls nested too deeply");
    else if (vm->words[i]->prim) {
        vm->nested++;
        rc = vm->words[i]->prim(vm);
        vm->nested--;
    } else
        rc = vm_run(vm, vm->words[i]);
    if (rc && !vm->nested)
        vm_drop(vm, vm_depth(vm));
    return rc;
}

/* ---- the stack ------------------------------------------------------------ */

int vm_depth(const VM *vm)
{
    return (int)(vm->sp - vm->stack);
}

int vm_type(const VM *vm, int pos)
{
    return pos < 1 || pos > vm_depth(vm) ? -1 : (int)vm->sp[-pos].tag;
}

int vm_drop(VM *vm, int n)
{
    if (n < 0 || n > vm_depth(vm))
        return vm_error(vm, "stack underflow");
    while (n-- > 0) {
        vm->sp--;
        RELEASE(*vm->sp);
    }
    return 0;
}

/* The cell at pos if it has the wanted type, else NULL with an error. */
static const Cell *get(VM *vm, int pos, uint32_t tag, const char *want)
{
    if (vm_type(vm, pos) < 0) {
        vm_error(vm, "stack underflow");
        return NULL;
    }
    if (vm->sp[-pos].tag != tag) {
        vm_error(vm, "expected %s but found %s", want, vm_type_name(vm->sp[-pos]));
        return NULL;
    }
    return &vm->sp[-pos];
}

int vm_get_int(VM *vm, int pos, int64_t *v)
{
    const Cell *c = get(vm, pos, T_INT, "integer");
    if (!c)
        return -1;
    *v = c->u.i;
    return 0;
}

int vm_get_float(VM *vm, int pos, double *v)
{
    const Cell *c;
    if (vm_type(vm, pos) == VM_INT) {
        *v = (double)vm->sp[-pos].u.i;
        return 0;
    }
    c = get(vm, pos, T_FLOAT, "number");
    if (!c)
        return -1;
    *v = c->u.f;
    return 0;
}

const char *vm_get_string(VM *vm, int pos, size_t *len)
{
    const Cell *c = get(vm, pos, T_STR, "string");
    const Str *s;
    if (!c)
        return NULL;
    s = (const Str *)c->u.obj;
    if (len)
        *len = s->len;
    return s->s;
}

static int push(VM *vm, Cell c)
{
    if (vm->sp >= vm->slimit) {
        RELEASE(c);
        return vm_error(vm, "stack overflow");
    }
    *vm->sp++ = c;
    return 0;
}

int vm_push_int(VM *vm, int64_t v)  { return push(vm, vm_cell_int(v)); }
int vm_push_float(VM *vm, double v) { return push(vm, vm_cell_float(v)); }

int vm_push_nil(VM *vm)
{
    Cell c = vm_cell_int(0);
    c.tag = T_NIL;
    return push(vm, c);
}

int vm_push_string(VM *vm, const char *s, size_t len)
{
    Str *o = vm_str_new(vm, len);
    if (!o)
        return -1;
    if (len)
        memcpy(o->s, s, len);
    return push(vm, vm_cell_obj(&o->h));
}

int vm_array_len(VM *vm, int pos, size_t *len)
{
    const Cell *c = get(vm, pos, T_ARR, "array");
    if (!c)
        return -1;
    *len = ((const Arr *)c->u.obj)->len;
    return 0;
}

int vm_array_get(VM *vm, int pos, size_t index)
{
    const Cell *c = get(vm, pos, T_ARR, "array");
    Cell r;
    if (!c)
        return -1;
    if (index >= ((const Arr *)c->u.obj)->len)
        return vm_error(vm, "array index is out of range");
    r = ((const Arr *)c->u.obj)->v[index];
    RETAIN(r);
    return push(vm, r);
}

int vm_make_array(VM *vm, int n)
{
    Arr *a;
    if (n < 0 || n > vm_depth(vm))
        return vm_error(vm, "stack underflow");
    a = vm_arr_new(vm, (size_t)n);
    if (!a)
        return -1;
    vm->sp -= n;
    memcpy(a->v, vm->sp, (size_t)n * sizeof *a->v);
    return push(vm, vm_cell_obj(&a->h));
}
