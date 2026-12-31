/* embed.c - build tool: writes a file as a C array, to put lib.fr inside the
   library. */
#include <stdio.h>

int main(void)
{
    int ch, n = 0;
    puts("/* Made from lib.fr by embed.c.  Do not edit. */\n"
         "extern const char vm_lib_source[];\n"
         "const char vm_lib_source[] = {");
    while ((ch = getchar()) != EOF)
        printf("%d,%s", ch, ++n % 20 ? "" : "\n");
    puts("0 };");
    return 0;
}
