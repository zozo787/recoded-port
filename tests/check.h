/* What the tests have in common: T(what must be true), and the count at the end. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int right, wrong;
#define T(x) ((x) ? (void)right++ : (void)(wrong++ < 20 && printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x)))

static int result(void)
{
    printf("%d right, %d wrong\n", right, wrong);
    return wrong != 0;
}

/* The same numbers on every system, which rand() does not give. */
static unsigned seed = 1;
static unsigned any(unsigned below)
{
    seed = seed * 1103515245u + 12345u;
    return (seed >> 16 | seed << 16) % below;
}
