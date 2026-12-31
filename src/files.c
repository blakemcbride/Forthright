/* files.c - files, keyboard input, time and random numbers. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "vm.h"

/* The file name at pos, or NULL with an error. */
const char *vm_file_name(VM *vm, int pos)
{
    size_t n;
    const char *s = vm_get_string(vm, pos, &n);
    if (s && strlen(s) != n) {
        vm_error(vm, "a file name cannot contain a zero byte");
        return NULL;
    }
    return s;
}

static int failed(VM *vm, const char *what, const char *name)
{
    int e = errno;
    return vm_error(vm, "cannot %s %.120s: %s", what, name, e ? strerror(e) : "failed");
}

/* A whole file as a string, or NULL with an error. */
Str *vm_read_file(VM *vm, const char *name)
{
    char *b = NULL;
    size_t n = 0, cap = 0, got;
    Str *s = NULL;
    FILE *f;

    errno = 0;
    f = fopen(name, "rb");
    if (!f) {
        failed(vm, "open", name);
        return NULL;
    }
    do {
        if (n == cap) {
            char *p;
            cap = cap ? cap * 2 : 8192;
            p = cap <= 2 * MAX_LEN ? realloc(b, cap) : NULL;
            if (!p) {
                vm_error(vm, "%.120s is too large to read", name);
                goto done;
            }
            b = p;
        }
        got = fread(b + n, 1, cap - n, f);
        n += got;
    } while (got);
    if (ferror(f)) {
        failed(vm, "read", name);
        goto done;
    }
    s = vm_str_new(vm, n);
    if (s && n)
        memcpy(s->s, b, n);
done:
    fclose(f);
    free(b);
    return s;
}

static int p_read_file(VM *vm)
{
    const char *name = vm_file_name(vm, 1);
    Str *s = name ? vm_read_file(vm, name) : NULL;
    return s ? vm_result(vm, 1, vm_cell_obj(&s->h)) : -1;
}

/* text name write-file */
static int put_file(VM *vm, const char *mode)
{
    const char *name = vm_file_name(vm, 1), *s;
    size_t n;
    if (!name)
        return -1;
    s = vm_get_string(vm, 2, &n);
    if (!s || vm_write_file(vm, name, mode, s, n))
        return -1;
    return vm_drop(vm, 2);
}

int vm_write_file(VM *vm, const char *name, const char *mode, const char *s, size_t n)
{
    FILE *f;
    int bad;
    errno = 0;
    f = fopen(name, mode);
    if (!f)
        return failed(vm, "open", name);
    bad = fwrite(s, 1, n, f) != n;
    if (fclose(f) || bad)
        return failed(vm, "write", name);
    return 0;
}
static int p_write_file(VM *vm)  { return put_file(vm, "wb"); }
static int p_append_file(VM *vm) { return put_file(vm, "ab"); }

static int p_file_exists(VM *vm)        /* can it be opened for reading? */
{
    const char *name = vm_file_name(vm, 1);
    FILE *f;
    if (!name)
        return -1;
    f = fopen(name, "rb");
    if (f)
        fclose(f);
    return vm_result(vm, 1, vm_cell_int(f ? -1 : 0));
}

static int p_delete_file(VM *vm)
{
    const char *name = vm_file_name(vm, 1);
    if (!name)
        return -1;
    errno = 0;
    if (remove(name))
        return failed(vm, "delete", name);
    return vm_drop(vm, 1);
}

/* old new rename-file.  Some systems would replace a file that has the new name;
   here that is always an error. */
static int p_rename_file(VM *vm)
{
    const char *to = vm_file_name(vm, 1), *from = to ? vm_file_name(vm, 2) : NULL;
    if (!from)
        return -1;
    if (vm_path_exists(to))
        return vm_error(vm, "cannot rename %.100s: %.100s exists already", from, to);
    errno = 0;
    if (rename(from, to))
        return failed(vm, "rename", from);
    return vm_drop(vm, 2);
}

static int p_include(VM *vm)
{
    Cell name;
    int rc;
    if (!vm_file_name(vm, 1))
        return -1;
    name = *--vm->sp;           /* keeps the name alive during the load */
    rc = vm_load(vm, STR(name)->s);
    RELEASE(name);
    return rc;
}

/* The next line of standard input without its line end, or nil at the end. */
static int p_read_line(VM *vm)
{
    Buf b = { NULL, 0, 0 };
    int ch, rc;
    fflush(stdout);
    while ((ch = getchar()) != EOF && ch != '\n') {
        char t = (char)ch;
        vm_buf_add(&b, &t, 1);
    }
    if (ch == EOF && !b.len)
        rc = vm_push_nil(vm);
    else
        rc = vm_push_string(vm, b.s, b.len);
    free(b.s);
    return rc;
}

static int p_time(VM *vm)               /* seconds; since 1970 on most systems */
{
    return vm_push_int(vm, (int64_t)time(NULL));
}

/* ---- random numbers (splitmix64) ------------------------------------------ */

static uint64_t next_random(VM *vm)
{
    uint64_t z = vm->random += UINT64_C(0x9e3779b97f4a7c15);
    z = (z ^ (z >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94d049bb133111eb);
    return z ^ (z >> 31);
}

static int p_random(VM *vm)             /* n random: from 0 to n - 1 */
{
    int64_t n;
    uint64_t r, limit;
    if (vm_get_int(vm, 1, &n))
        return -1;
    if (n < 1)
        return vm_error(vm, "random needs a number above 0");
    limit = UINT64_MAX - UINT64_MAX % (uint64_t)n;
    do
        r = next_random(vm);
    while (r >= limit);                 /* so that every result is as likely */
    return vm_result(vm, 1, vm_cell_int((int64_t)(r % (uint64_t)n)));
}

static int p_seed(VM *vm)
{
    int64_t n;
    if (vm_get_int(vm, 1, &n))
        return -1;
    vm->random = (uint64_t)n;
    return vm_drop(vm, 1);
}

const Prim vm_file_prims[] = {
    { "read-file", p_read_file }, { "write-file", p_write_file },
    { "append-file", p_append_file }, { "file-exists?", p_file_exists },
    { "delete-file", p_delete_file }, { "rename-file", p_rename_file }, { "include", p_include },
    { "read-line", p_read_line }, { "time", p_time },
    { "random", p_random }, { "seed", p_seed }, { NULL, NULL }
};
