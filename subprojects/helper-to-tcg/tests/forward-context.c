/*
 * Test translation of calls to declration
 */

#define ANNOTATE(str) __attribute__((annotate(str)))

ANNOTATE("helper-to-tcg")
ANNOTATE("forward-context")
int fdecl0(int a);

ANNOTATE("helper-to-tcg")
int f0(int a, int off)
{
    return a + fdecl0(off);
}

ANNOTATE("helper-to-tcg")
int f1(int a)
{
    return f0(a,a) + f0(-a,-a);
}
