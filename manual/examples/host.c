/* host.c - a program that uses Forthright as its scripting language */
#include <stdio.h>
#include "forthright.h"

struct app {                    /* the program's own data */
    int messages;
};

/* log:  s --   print a message with a number */
static int app_log(VM *vm)
{
    struct app *app = vm_get_data(vm);
    const char *text = vm_get_string(vm, 1, NULL);
    if (!text)
        return -1;
    printf("[%d] %s\n", ++app->messages, text);
    return vm_drop(vm, 1);      /* only now may the text go away */
}

/* stats:range:  array -- low high */
static int stats_range(VM *vm)
{
    size_t i, n;
    double low = 0, high = 0, v;
    if (vm_array_len(vm, 1, &n))
        return -1;
    if (n == 0)
        return vm_error(vm, "stats:range needs at least one number");
    for (i = 0; i < n; i++) {
        if (vm_array_get(vm, 1, i) || vm_get_float(vm, 1, &v))
            return -1;
        vm_drop(vm, 1);
        if (i == 0 || v < low)
            low = v;
        if (i == 0 || v > high)
            high = v;
    }
    vm_drop(vm, 1);
    return vm_push_float(vm, low) || vm_push_float(vm, high) ? -1 : 0;
}

/* twice:  word --   shows C calling back into the language */
static int twice(VM *vm)
{
    return vm_eval(vm, "dup execute execute") ? -1 : 0;
}

int main(void)
{
    struct app app = { 0 };
    VM *vm = vm_new();
    int64_t total;

    vm_set_data(vm, &app);
    vm_register(vm, "log", app_log);
    vm_register(vm, "stats:range", stats_range);
    vm_register(vm, "twice", twice);

    vm_set_file(vm, "script");
    if (vm_eval(vm, ": hello  \"hello\" log ;\n"
                    "' hello twice\n"
                    "[ 3 9.5 -2 ] stats:range . . cr\n"
                    ": total { a b -- c }  a b + ;\n"))
        vm_report(vm, stderr);

    /* Call a word with arguments and take its result. */
    vm_push_int(vm, 40);
    vm_push_int(vm, 2);
    if (vm_call(vm, "total") == 0 && vm_get_int(vm, 1, &total) == 0) {
        printf("total is %lld\n", (long long)total);
        vm_drop(vm, 1);
    }

    /* A failure is an ordinary return value. */
    if (vm_eval(vm, "[ ] stats:range\n"))
        vm_report(vm, stdout);

    vm_free(vm);
    return 0;
}
