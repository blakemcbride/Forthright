/* A C program that adds a word of its own and runs a script. */
#include <stdio.h>
#include "forthright.h"

/* celsius fahrenheit:  c -- f */
static int fahrenheit(VM *vm)
{
    double c;
    if (vm_get_float(vm, 1, &c))
        return -1;
    vm_drop(vm, 1);
    return vm_push_float(vm, c * 9 / 5 + 32);
}

int main(void)
{
    VM *vm = vm_new();
    double f;

    vm_register(vm, "fahrenheit", fahrenheit);

    /* Run source text. */
    if (vm_eval(vm, ": show { c } c print \" C is \" print c fahrenheit print \" F\" print cr ;\n"
                    "20 show  100 show\n"))
        vm_report(vm, stderr);

    /* Call one word with arguments, and get the result. */
    vm_push_int(vm, 37);
    if (vm_call(vm, "fahrenheit") == 0 && vm_get_float(vm, 1, &f) == 0)
        printf("From C: %.1f\n", f);
    vm_drop(vm, 1);

    /* Errors come back as an ordinary failure. */
    if (vm_eval(vm, "\"warm\" show\n"))
        vm_report(vm, stdout);

    vm_free(vm);
    return 0;
}
