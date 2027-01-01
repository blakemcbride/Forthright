/* Tests of the C interface. */
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "forthright.h"

static int checks, failures;
#define CHECK(e) do { checks++; if (!(e)) { failures++; \
    printf("FAIL: %s:%d: %s (message: %s)\n", __FILE__, __LINE__, #e, vm_message(vm)); } } while (0)

static int64_t top(VM *vm)
{
    int64_t v = -999;
    vm_get_int(vm, 1, &v);
    vm_drop(vm, 1);
    return v;
}

static int count(VM *vm)            /* uses the program's own data */
{
    return vm_push_int(vm, ++*(int *)vm_get_data(vm));
}
static int refuse(VM *vm) { return vm_error(vm, "refused %d", 7); }
static int wrap(VM *vm)
{
    return vm_eval(vm, "1 0 /") ? vm_error(vm, "in wrap: %s", vm_message(vm)) : 0;
}
static int keep(VM *vm)             /* s -- n   deals with failures itself */
{
    const char *s = vm_get_string(vm, 1, NULL);
    int n;
    if (!s)
        return -1;
    n = (vm_eval(vm, "1 0 /") == -1) + (vm_load(vm, "build/no-such-file") == -1) + (vm_call(vm, "nosuch") == -1);
    n += vm_depth(vm) >= 2 && strcmp(s, "kept") == 0;
    return vm_push_int(vm, n);
}
static int endless(VM *vm) { return vm_call(vm, "endless"); }
static int call_back(VM *vm) { return vm_call(vm, "inner"); }
static int eval_back(VM *vm) { return vm_eval(vm, "inner\n"); }
static int swallow(VM *vm)
{
    vm_call(vm, "inner");
    return 0;
}
static int flood(VM *vm)
{
    while (!vm_push_int(vm, 1))
        ;
    return -1;
}

static char *report(VM *vm)
{
    static char b[2000];
    FILE *f = tmpfile();
    size_t n;
    if (!f)
        exit(2);
    vm_report(vm, f);
    rewind(f);
    n = fread(b, 1, sizeof b - 1, f);
    b[n] = 0;
    fclose(f);
    return b;
}

int main(void)
{
    VM *vm = vm_new(), *other = vm_new();
    int n = 0;
    int64_t i;
    double d;
    size_t len;
    const char *s;

    /* running code */
    CHECK(vm_eval(vm, "1 2 +") == 0 && vm_depth(vm) == 1 && top(vm) == 3);
    CHECK(vm_eval(vm, ": sq dup * ;") == 0);
    CHECK(vm_push_int(vm, 9) == 0 && vm_call(vm, "sq") == 0 && top(vm) == 81);
    CHECK(vm_push_int(vm, 2) == 0 && vm_push_int(vm, 3) == 0 && vm_call(vm, "+") == 0 && top(vm) == 5);
    CHECK(vm_call(vm, "nosuch") == -1 && strstr(vm_message(vm), "unknown word nosuch"));
    CHECK(vm_eval(vm, ": f\n") == 0 && vm_pending(vm));
    CHECK(vm_eval(vm, "5 ;\n") == 0 && !vm_pending(vm) && vm_call(vm, "f") == 0 && top(vm) == 5);
    CHECK(vm_eval(vm, ": f 6\n") == 0 && vm_call(vm, "f") == 0 && top(vm) == 5);
    CHECK(vm_eval(vm, ";\n") == 0 && vm_call(vm, "f") == 0 && top(vm) == 6);
    CHECK(vm_eval(vm, ": new 6\n") == 0 && vm_call(vm, "new") == -1 && vm_eval(vm, ";\n") == 0);
    CHECK(vm_eval(vm, ": g") == 0 && vm_finish(vm) == -1 && !vm_pending(vm) && vm_finish(vm) == 0);
    CHECK(vm_eval(other, "sq") == -1);          /* VMs are separate */
    CHECK(vm_eval(vm, "1 2 3 bogus") == -1 && vm_depth(vm) == 0);
    CHECK(vm_push_int(vm, 1) == 0 && vm_push_int(vm, 0) == 0 && vm_call(vm, "/") == -1 && vm_depth(vm) == 0);
    CHECK(strcmp(report(vm), "division by zero\n") == 0);

    CHECK(vm_push_int(vm, 1) == 0 && vm_load(vm, "build/no-such-file") == -1 && vm_depth(vm) == 0);

    /* values */
    CHECK(vm_push_float(vm, 1.5) == 0 && vm_get_float(vm, 1, &d) == 0 && d == 1.5);
    CHECK(vm_get_int(vm, 1, &i) == -1 && strstr(vm_message(vm), "expected integer but found float"));
    CHECK(vm_push_nil(vm) == 0 && vm_type(vm, 1) == VM_NIL && vm_type(vm, 2) == VM_FLOAT && vm_type(vm, 3) == -1);
    CHECK(vm_drop(vm, 3) == -1 && vm_drop(vm, 2) == 0 && vm_get_int(vm, 1, &i) == -1);
    CHECK(vm_push_string(vm, "a\0b", 3) == 0 && (s = vm_get_string(vm, 1, &len)) != NULL && len == 3 && !memcmp(s, "a\0b", 4));
    CHECK(vm_drop(vm, 1) == 0 && vm_get_string(vm, 1, NULL) == NULL);
    CHECK(vm_push_int(vm, 4) == 0 && vm_push_string(vm, "x", 1) == 0 && vm_make_array(vm, 2) == 0);
    CHECK(vm_type(vm, 1) == VM_ARRAY && vm_array_len(vm, 1, &len) == 0 && len == 2 && vm_depth(vm) == 1);
    CHECK(vm_array_get(vm, 1, 1) == 0 && vm_type(vm, 1) == VM_STRING && vm_array_get(vm, 2, 2) == -1);
    CHECK(vm_drop(vm, 2) == 0 && vm_make_array(vm, 1) == -1 && vm_make_array(vm, 0) == 0 && vm_drop(vm, 1) == 0);

    /* words written in C */
    vm_set_data(vm, &n);
    CHECK(vm_register(vm, "count", count) == 0 && vm_eval(vm, "count count +") == 0 && top(vm) == 3 && n == 2);
    CHECK(vm_register(vm, "if", count) == -1 && vm_register(vm, "a b", count) == -1 &&
          vm_register(vm, "", count) == -1 && vm_register(vm, "12", count) == -1);
    CHECK(vm_register(vm, "refuse", refuse) == 0 && vm_eval(vm, "' refuse catch \"refused 7\" =") == 0 && top(vm) == -1);
    CHECK(vm_register(vm, "flood", flood) == 0 && vm_eval(vm, "flood") == -1 && strstr(vm_message(vm), "stack overflow"));

    for (n = 0; n < 100000 && vm_call(vm, "clock") == 0; n++)
        ;
    CHECK(n < 100000 && strstr(vm_message(vm), "stack overflow") && vm_depth(vm) == 0);

    /* namespaces */
    n = 5;
    CHECK(vm_register(vm, "host:count", count) == 0 && vm_eval(vm, "host:count") == 0 && top(vm) == 6);
    CHECK(vm_eval(vm, "namespace geo\n: hid 1 ; : pub hid 1 + ; public count\n") == 0 && top(vm) == 7);
    CHECK(strcmp(vm_namespace(vm), "geo") == 0 && vm_eval(vm, "namespace main") == 0 && strcmp(vm_namespace(vm), "main") == 0);
    CHECK(vm_call(vm, "geo:pub") == 0 && top(vm) == 2 && vm_call(vm, "geo:hid") == -1 && strstr(vm_message(vm), "geo:hid is private"));
    CHECK(vm_register(vm, "a:b:c", count) == -1 && vm_register(vm, ":x", count) == -1 && vm_register(vm, "x:", count) == -1);

    /* a locale with a decimal comma, if there is one */
    if (setlocale(LC_NUMERIC, "de_DE.UTF-8") || setlocale(LC_NUMERIC, "de_DE") || setlocale(LC_NUMERIC, "de-DE")) {
        CHECK(vm_eval(vm, "1.5 2.25 + str \"3.75\" = \"1.5\" num 1.5 = and 2.5 1 fixed \"2.5\" = and \"1,5\" num nil = and 1e3 str \"1000.0\" = and") == 0 && top(vm) == -1);
        setlocale(LC_NUMERIC, "C");
    }

    /* C calling back into the language */
    vm_register(vm, "endless", endless);
    CHECK(vm_call(vm, "endless") == -1 && strstr(vm_message(vm), "nested too deeply"));
    CHECK(vm_eval(vm, "' endless catch") == 0 && vm_type(vm, 1) == VM_STRING && vm_drop(vm, 1) == 0);
    vm_register(vm, "keep", keep);
    CHECK(vm_push_int(vm, 5) == 0 && vm_push_string(vm, "kept", 4) == 0 && vm_call(vm, "keep") == 0 && top(vm) == 4);
    CHECK(vm_drop(vm, vm_depth(vm)) == 0 && vm_eval(vm, "5 \"kept\" keep") == 0 && top(vm) == 4 && vm_drop(vm, vm_depth(vm)) == 0);
    vm_register(vm, "wrap", wrap);
    CHECK(vm_eval(vm, "wrap") == -1 && strcmp(vm_message(vm), "in wrap: division by zero") == 0);
    vm_register(vm, "call-back", call_back);
    vm_register(vm, "eval-back", eval_back);
    vm_register(vm, "swallow", swallow);
    vm_set_file(vm, "t");
    CHECK(vm_eval(vm, "defer inner\n: ok1 { | x } \"keep\" -> x 40 2 + ;\n' ok1 -> inner\n") == 0);
    CHECK(vm_eval(vm, "call-back") == 0 && top(vm) == 42);
    CHECK(vm_eval(vm, "eval-back") == 0 && top(vm) == 42);
    CHECK(vm_eval(vm, ": bad { | x } \"y\" -> x 1 0 / ;\n: outer { | z } \"z\" -> z\ncall-back ;\n' bad -> inner\n") == 0);
    CHECK(vm_eval(vm, "outer") == -1);
    CHECK(strcmp(report(vm), "t:4: division by zero\n  in bad\n  called from outer (t:6)\n  called from t:8\n") == 0);
    CHECK(vm_eval(vm, "' outer catch") == 0 && strcmp(vm_get_string(vm, 1, NULL), "division by zero") == 0 && vm_drop(vm, 1) == 0);
    CHECK(vm_eval(vm, "' eval-back catch") == 0 && vm_type(vm, 1) == VM_STRING && vm_drop(vm, vm_depth(vm)) == 0);
    CHECK(vm_eval(vm, ": later swallow clear\n\n nil 1 + ; later") == -1);
    CHECK(strcmp(report(vm), "t:10: cannot use + on nil and integer\n  in later\n  called from t:10\n") == 0);
    CHECK(vm_eval(vm, "' call-back -> inner call-back") == -1 && strstr(vm_message(vm), "nested too deeply"));
    CHECK(vm_eval(vm, "' eval-back -> inner eval-back") == -1 && strstr(vm_message(vm), "nested too deeply"));
    CHECK(vm_eval(vm, ": m eval-back ; immediate : z m ;") == -1 && strstr(vm_message(vm), "cannot evaluate"));
    CHECK(vm_eval(vm, "6 7 *") == 0 && top(vm) == 42 && vm_depth(vm) == 0);

    /* saved namespaces and words written in C */
    CHECK(vm_register(other, "host:count", count) == 0 && vm_eval(other, "namespace host : twice count 2 * ; public namespace main") == 0);
    CHECK(vm_eval(other, "\"build/api-test.img\" save-all \"host\" erase-namespace") == 0);
    CHECK(vm_eval(other, "host:twice") == -1);
    n = 1;
    vm_set_data(other, &n);
    CHECK(vm_eval(other, "host:count") == 0 && top(other) == 2);        /* it stays */
    CHECK(vm_eval(other, "\"build/api-test.img\" load-all host:count") == 0 && top(other) == 3);
    CHECK(vm_call(other, "host:twice") == 0 && top(other) == 8);
    CHECK(vm_eval(other, "namespace host : count 99 ; namespace main \"build/api-test.img\" load-all") == 0);
    CHECK(vm_eval(other, "host:twice host:count") == 0 && top(other) == 6 && top(other) == 10);
    n = 4;
    CHECK(vm_eval(other, "erase-all") == 0 && vm_eval(other, "host:count") == 0 && top(other) == 5 && vm_eval(other, "host:twice") == -1);
    CHECK(vm_eval(other, "namespace host : count 99 ; public namespace main host:count") == 0 && top(other) == 99);
    CHECK(vm_eval(other, "\"host\" erase-namespace") == 0 && vm_eval(other, "host:count") == 0 && top(other) == 6);
    vm_free(other);
    other = vm_new();
    CHECK(vm_eval(other, "\"build/api-test.img\" load-all") == -1 && strstr(vm_message(other), "needs the word host:count"));
    remove("build/api-test.img");

    vm_free(vm);
    vm_free(other);
    printf("C interface: %d passed, %d failed\n", checks - failures, failures);
    return failures != 0;
}
