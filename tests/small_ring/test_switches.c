/* vc_debug_switch, cut from nv2a_gl.c: a switch named on the command line
 * turns the vertex cache off, or doesn't. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cut_switches.h"

int main(int argc, char **argv)
{
    int i;
    const char *off;
    for (i = 1; i < argc; i++) setenv(argv[i], "1", 1);
    off = vc_debug_switch();
    printf("%s\n", off ? off : "-");
    return 0;
}
