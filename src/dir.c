/* dir.c - listing directories and saying what a file is.

   This is the only part that needs more than Standard C, which knows nothing of
   directories.  It uses POSIX.  Where that is missing, compile this file with
   NO_DIRECTORIES defined: the words then report an error, and all else works. */
#if defined(_MSC_VER) && !defined(NO_DIRECTORIES)
#define NO_DIRECTORIES
#endif
#ifndef NO_DIRECTORIES
#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#include <sys/stat.h>
#endif
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vm.h"

#ifdef NO_DIRECTORIES

int vm_path_exists(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f)
        fclose(f);
    return f != NULL;
}

static int p_file_list(VM *vm)
{
    return vm_error(vm, "directories cannot be listed on this system");
}

static int p_file_info(VM *vm)
{
    return vm_error(vm, "file-info cannot be used on this system");
}

#else

int vm_path_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

static int cannot_open(VM *vm, const char *path)
{
    return vm_error(vm, "cannot open %.120s: %s", path, strerror(errno));
}

/* Is dir/name a directory? */
static int is_dir(const char *dir, const char *name)
{
    struct stat st;
    size_t n = strlen(dir);
    char *path = vm_xrealloc(NULL, n + strlen(name) + 2);
    int yes;
    memcpy(path, dir, n);
    path[n] = '/';
    strcpy(path + n + 1, name);
    yes = stat(path, &st) == 0 && S_ISDIR(st.st_mode);
    free(path);
    return yes;
}

/* dir (file-list): the names in no particular order; directories end in "/". */
static int p_file_list(VM *vm)
{
    const char *dir = vm_file_name(vm, 1);
    const struct dirent *e;
    DIR *d;
    Arr *a;
    int rc = 0;
    if (!dir)
        return -1;
    d = opendir(dir);
    if (!d)
        return cannot_open(vm, dir);
    a = vm_arr_new(vm, 0);
    while (a && !rc && (errno = 0, e = readdir(d)) != NULL) {
        size_t n = strlen(e->d_name);
        Str *s;
        int sub;
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
            continue;
        sub = is_dir(dir, e->d_name);
        s = vm_str_new(vm, n + (size_t)sub);
        if (!s) {
            rc = -1;
            break;
        }
        memcpy(s->s, e->d_name, n);
        if (sub)
            s->s[n] = '/';
        rc = vm_arr_push(vm, a, vm_cell_obj(&s->h));
        if (rc)
            vm_obj_free(&s->h);
    }
    if (a && !rc && errno)
        rc = vm_error(vm, "cannot read %.120s: %s", dir, strerror(errno));
    closedir(d);
    if (!a || rc) {
        if (a)
            vm_obj_free(&a->h);
        return -1;
    }
    return vm_result(vm, 1, vm_cell_obj(&a->h));
}

/* Add a string to an array. */
static int add_name(VM *vm, Arr *a, const char *s, size_t n)
{
    Str *t = vm_str_new(vm, n);
    if (!t)
        return -1;
    memcpy(t->s, s, n);
    if (!vm_arr_push(vm, a, vm_cell_obj(&t->h)))
        return 0;
    vm_obj_free(&t->h);
    return -1;
}

/* Decide what a file is from the way it starts.  Adds the namespaces it holds. */
static const char *kind_of(VM *vm, const char *b, size_t n, Arr *spaces)
{
    static const char before[] = SAVED_BEFORE, after[] = SAVED_AFTER;
    size_t start = sizeof before - 1, tail = sizeof after - 1, end = start;
    if (vm_image_spaces(b, n, NULL, NULL, 0)) {
        size_t at = 0, len;
        const char *name;
        while ((at = vm_image_spaces(b, n, &name, &len, at)) > 1)
            if (add_name(vm, spaces, name, len))
                return NULL;
        return "workspace";
    }
    if (n < start || memcmp(b, before, start) != 0)
        return "file";
    while (end < n && !vm_is_space(b[end]))
        end++;
    if (end - start <= 1 || n - (end - 1) < tail || memcmp(b + end - 1, after, tail) != 0)
        return "file";
    return add_name(vm, spaces, b + start, end - 1 - start) ? NULL : "namespace";
}

/* path file-info: an array of the kind, the namespaces in it, and the bytes. */
static int p_file_info(VM *vm)
{
    enum { ENOUGH = 65536 };
    const char *path = vm_file_name(vm, 1), *kind;
    struct stat st;
    Arr *spaces;
    if (!path)
        return -1;
    if (stat(path, &st))
        return cannot_open(vm, path);
    spaces = vm_arr_new(vm, 0);
    if (!spaces)
        return -1;
    if (S_ISDIR(st.st_mode))
        kind = "directory";
    else if (!S_ISREG(st.st_mode))      /* reading a device could wait forever */
        kind = "other";
    else {
        char *b = vm_xrealloc(NULL, ENOUGH);
        FILE *f = fopen(path, "rb");
        size_t n = f ? fread(b, 1, ENOUGH, f) : 0;
        if (f)
            fclose(f);
        kind = kind_of(vm, b, n, spaces);
        free(b);
    }
    if (!kind) {
        vm_obj_free(&spaces->h);
        return -1;
    }
    vm_drop(vm, 1);
    if (vm_push_string(vm, kind, strlen(kind))) {
        vm_obj_free(&spaces->h);
        return -1;
    }
    *vm->sp++ = vm_cell_obj(&spaces->h);        /* there is always some slack */
    if (S_ISREG(st.st_mode) ? vm_push_int(vm, (int64_t)st.st_size) : vm_push_nil(vm))
        return -1;
    return vm_make_array(vm, 3);
}

#endif

const Prim vm_dir_prims[] = {
    { "(file-list)", p_file_list }, { "file-info", p_file_info }, { NULL, NULL }
};
