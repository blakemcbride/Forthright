/* main.c - the prompt and the script runner.

     forthright                  interactive
     forthright file [arg ...]   run the file; args holds the arguments
     forthright - [arg ...]      run standard input without a prompt
     forthright --version        show the version */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vm.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

static char *read_all(FILE *f, size_t *len)
{
    size_t n = 0, cap = 4096, got;
    char *b = vm_xrealloc(NULL, cap);
    while ((got = fread(b + n, 1, cap - n - 1, f)) > 0) {
        n += got;
        if (cap - n < 2)
            b = vm_xrealloc(b, cap *= 2);
    }
    b[n] = 0;
    *len = n;
    return b;
}

/* Run standard input as a script. */
static int run_stdin(VM *vm)
{
    size_t n;
    char *text = read_all(stdin, &n);
    int rc;
    vm_set_file(vm, "-");
    if (strlen(text) != n)
        rc = vm_error(vm, "standard input is not a source file");
    else
        rc = vm_eval(vm, text) || vm_finish(vm);
    free(text);
    return rc;
}

/* End the program.  Output that was lost turns success into failure. */
static void finish(int status)
{
    int lost = fflush(stdout) != 0;
    if (lost || ferror(stdout)) {
        fputs("cannot write the output\n", stderr);
        if (status == EXIT_SUCCESS)
            status = EXIT_FAILURE;
    }
    exit(status);
}

static int bye(VM *vm)
{
    (void)vm;
    finish(EXIT_SUCCESS);
    return 0;
}

static int halt(VM *vm)                 /* n halt: stop with exit status n */
{
    int64_t n;
    if (vm_get_int(vm, 1, &n))
        return -1;
    if (n < 0 || n > 255)
        return vm_error(vm, "halt needs a status from 0 to 255");
    finish((int)n);
    return 0;
}

/* The arguments after the script's name, as an array of strings. */
static int args(VM *vm)
{
    char **p = vm_get_data(vm);
    int n = 0;
    for (; *p; p++, n++)
        if (vm_push_string(vm, *p, strlen(*p)))
            return -1;
    return vm_make_array(vm, n);
}

/* Read a line of any length, with its length in *len; NULL at end of input. */
static char *read_line(size_t *len)
{
    size_t n = 0, cap = 128;
    char *b = vm_xrealloc(NULL, cap);
    int ch;
    while ((ch = getchar()) != EOF) {
        if (n + 2 > cap)
            b = vm_xrealloc(b, cap *= 2);
        b[n++] = (char)ch;
        if (ch == '\n')
            break;
    }
    if (!n) {
        free(b);
        return NULL;
    }
    b[n] = 0;
    *len = n;
    return b;
}

/* A zero byte would hide the rest of the line.  Like any error, it empties the stack
   and gives up an unfinished definition. */
static int zero_byte(VM *vm)
{
    vm_finish(vm);
    vm_drop(vm, vm_depth(vm));
    return vm_error(vm, "the line has a zero byte in it");
}

static void interact(VM *vm)
{
    char *s;
    size_t n;
    for (;;) {
        if (vm_pending(vm))
            fputs("... ", stdout);
        else if (strcmp(vm_namespace(vm), "main") == 0)
            fputs("> ", stdout);
        else
            printf("%s> ", vm_namespace(vm));
        fflush(stdout);
        s = read_line(&n);
        if (!s)
            break;
        if (strlen(s) != n ? zero_byte(vm) : vm_eval(vm, s)) {
            vm_report(vm, stdout);
            vm->line++;         /* the failed line was not counted */
        } else if (!vm_pending(vm))
            puts(" ok");
        free(s);
    }
    putchar('\n');
}

int main(int argc, char **argv)
{
    VM *vm;
    int rc = 0;
    if (argc == 2 && strcmp(argv[1], "--version") == 0) {
        puts("Forthright " FORTHRIGHT_VERSION);
        finish(EXIT_SUCCESS);
    }
    vm = vm_new();
#ifdef _WIN32
    SetConsoleCP(CP_UTF8);      /* strings are UTF-8 */
    SetConsoleOutputCP(CP_UTF8);
#endif
    vm_register(vm, "bye", bye);
    vm_register(vm, "halt", halt);
    vm_register(vm, "args", args);
    vm_set_data(vm, argv + (argc > 2 ? 2 : argc));
    if (argc < 2)
        interact(vm);
    else {
        rc = strcmp(argv[1], "-") == 0 ? run_stdin(vm) : vm_load(vm, argv[1]);
        fflush(stdout);
        if (rc)
            vm_report(vm, stderr);
    }
    vm_free(vm);
    finish(rc ? EXIT_FAILURE : EXIT_SUCCESS);
    return 0;
}
