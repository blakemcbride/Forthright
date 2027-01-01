/* dir.c - listing directories and saying what a file is.

   This is the only part that needs more than Standard C, which knows nothing of
   directories.  It has one version for POSIX, which also serves Cygwin, and one
   for Windows.  Where there is neither, compile this file with NO_DIRECTORIES
   defined: the words then report an error, and all else works. */
#if defined(NO_DIRECTORIES)
#elif defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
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

/* ---- what each system provides ----------------------------------------------

   path_kind   what is at a path, and the size of a file; P_NONE sets errno
   dir_open    start going through a directory; 0, or -1 with errno set
   dir_next    1 with the next name, 0 at the end, or -1 with errno set
   dir_close */

enum { P_NONE, P_FILE, P_DIR, P_OTHER };

static char *join(const char *dir, const char *name)
{
    size_t n = strlen(dir);
    char *path = vm_xrealloc(NULL, n + strlen(name) + 2);
    memcpy(path, dir, n);
    path[n] = '/';
    strcpy(path + n + 1, name);
    return path;
}

#ifdef _WIN32

typedef struct {
    HANDLE h;
    WIN32_FIND_DATAA d;
    int    first;               /* d has a name that was not given out yet */
} Dir;

static void set_errno(void)
{
    switch (GetLastError()) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
    case ERROR_INVALID_NAME:
    case ERROR_BAD_NETPATH:
    case ERROR_INVALID_DRIVE:  errno = ENOENT; break;
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION: errno = EACCES; break;
    case ERROR_DIRECTORY:      errno = ENOTDIR; break;
    default:                   errno = EIO;
    }
}

static int path_kind(const char *path, int64_t *size)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &a)) {
        set_errno();
        return P_NONE;
    }
    *size = (int64_t)((uint64_t)a.nFileSizeHigh << 32 | a.nFileSizeLow);
    return a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ? P_DIR
         : a.dwFileAttributes & FILE_ATTRIBUTE_DEVICE ? P_OTHER : P_FILE;
}

static int dir_open(Dir *d, const char *path)
{
    int64_t size;
    int kind = path_kind(path, &size);
    char *pattern;
    if (kind != P_DIR) {
        if (kind != P_NONE)
            errno = ENOTDIR;
        return -1;
    }
    pattern = join(path, "*");
    d->h = FindFirstFileA(pattern, &d->d);
    free(pattern);
    d->first = d->h != INVALID_HANDLE_VALUE;
    if (d->first || GetLastError() == ERROR_FILE_NOT_FOUND)
        return 0;               /* the root of an empty disk has no names */
    set_errno();
    return -1;
}

static int dir_next(Dir *d, const char **name)
{
    if (d->h == INVALID_HANDLE_VALUE)
        return 0;
    if (!d->first && !FindNextFileA(d->h, &d->d)) {
        if (GetLastError() == ERROR_NO_MORE_FILES)
            return 0;
        set_errno();
        return -1;
    }
    d->first = 0;
    *name = d->d.cFileName;
    return 1;
}

static void dir_close(Dir *d)
{
    if (d->h != INVALID_HANDLE_VALUE)
        FindClose(d->h);
}

#else

typedef struct {
    DIR *d;
} Dir;

static int path_kind(const char *path, int64_t *size)
{
    struct stat st;
    if (stat(path, &st))
        return P_NONE;
    *size = (int64_t)st.st_size;
    return S_ISDIR(st.st_mode) ? P_DIR : S_ISREG(st.st_mode) ? P_FILE : P_OTHER;
}

static int dir_open(Dir *d, const char *path)
{
    d->d = opendir(path);
    return d->d ? 0 : -1;
}

static int dir_next(Dir *d, const char **name)
{
    const struct dirent *e;
    errno = 0;
    e = readdir(d->d);
    if (!e)
        return errno ? -1 : 0;
    *name = e->d_name;
    return 1;
}

static void dir_close(Dir *d)
{
    closedir(d->d);
}

#endif

/* ---- the words ---------------------------------------------------------------- */

/* A link counts even if it leads nowhere. */
int vm_path_exists(const char *path)
{
#ifdef _WIN32
    int64_t size;
    return path_kind(path, &size) != P_NONE;
#else
    struct stat st;
    return lstat(path, &st) == 0;
#endif
}

static int cannot_open(VM *vm, const char *path)
{
    return vm_error(vm, "cannot open %.120s: %s", path, strerror(errno));
}

/* Is dir/name a directory? */
static int is_dir(const char *dir, const char *name)
{
    int64_t size;
    char *path = join(dir, name);
    int yes = path_kind(path, &size) == P_DIR;
    free(path);
    return yes;
}

/* dir (file-list): the names in no particular order; directories end in "/". */
static int p_file_list(VM *vm)
{
    const char *dir = vm_file_name(vm, 1);
    const char *name;
    Dir d;
    Arr *a;
    int rc = 0, more = 0;
    if (!dir)
        return -1;
    if (dir_open(&d, dir))
        return cannot_open(vm, dir);
    a = vm_arr_new(vm, 0);
    while (a && !rc && (more = dir_next(&d, &name)) > 0) {
        size_t n = strlen(name);
        Str *s;
        int sub;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
            continue;
        sub = is_dir(dir, name);
        s = vm_str_new(vm, n + (size_t)sub);
        if (!s) {
            rc = -1;
            break;
        }
        memcpy(s->s, name, n);
        if (sub)
            s->s[n] = '/';
        rc = vm_arr_push(vm, a, vm_cell_obj(&s->h));
        if (rc)
            vm_obj_free(&s->h);
    }
    if (more < 0)
        rc = vm_error(vm, "cannot read %.120s: %s", dir, strerror(errno));
    dir_close(&d);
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
    int64_t size;
    int what;
    Arr *spaces;
    if (!path)
        return -1;
    what = path_kind(path, &size);
    if (what == P_NONE)
        return cannot_open(vm, path);
    spaces = vm_arr_new(vm, 0);
    if (!spaces)
        return -1;
    if (what == P_DIR)
        kind = "directory";
    else if (what != P_FILE)       /* reading a device could wait forever */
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
    if (what == P_FILE ? vm_push_int(vm, size) : vm_push_nil(vm))
        return -1;
    return vm_make_array(vm, 3);
}

#endif

const Prim vm_dir_prims[] = {
    { "(file-list)", p_file_list }, { "file-info", p_file_info }, { NULL, NULL }
};
