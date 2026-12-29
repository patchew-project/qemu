/*
 * Test translation of forwarding calls to annotated declarations.
 */

#define ANNOTATE(str) __attribute__((annotate(str)))

/*
 * Tag all declrations to forward with "helper-to-tcg"
 */

/* fdecl_tt: (TCGv) -> TCGv */
ANNOTATE("helper-to-tcg")
int fdecl_tt(int a);

/* fdecl_it: (immediate) -> TCGv */
ANNOTATE("helper-to-tcg")
ANNOTATE("immediate: 0")
int fdecl_it(int a);

/* fdecl_ii: (immediate) -> immediate */
ANNOTATE("helper-to-tcg")
ANNOTATE("returns-immediate")
ANNOTATE("immediate: 0")
int fdecl_ii(int a);

/* fdecl_ti: (TCGv) -> immediate */
ANNOTATE("helper-to-tcg")
ANNOTATE("returns-immediate")
int fdecl_ti(int a);

/*
 * Call fdecl_tt():
 *  - passing TCGv, and;
 *  - returning a TCGv.
 */
ANNOTATE("helper-to-tcg")
int f0(int cond, int b)
{
    return fdecl_tt(b);
}

ANNOTATE("helper-to-tcg")
int f1(int cond, int b)
{
    int i = fdecl_tt(b);
    if (cond) {
        return i;
    } else {
        return i + b;
    }
}

/*
 * Call fdecl_tt():
 *  - passing an immediate which should materialize to a TCGv, and;
 *  - returning a TCGv.
 */
ANNOTATE("helper-to-tcg")
ANNOTATE("immediate: 1")
int f2(int cond, int b)
{
    return fdecl_tt(b);
}

ANNOTATE("helper-to-tcg")
ANNOTATE("immediate: 1")
int f3(int cond, int b)
{
    int i = fdecl_tt(b);
    if (cond) {
        return i * b;
    } else {
        return i + b;
    }
}

/*
 * Call fdecl_ii():
 *  - passing an immediate, and;
 *  - returning an immediate.
 */
ANNOTATE("helper-to-tcg")
ANNOTATE("immediate: 1")
int f4(int cond, int b)
{
    return fdecl_ii(b);
}

ANNOTATE("helper-to-tcg")
ANNOTATE("immediate: 1")
int f5(int cond, int b)
{
    int i = fdecl_ii(b);
    if (cond) {
        return i * b;
    } else {
        return i + b;
    }
}

/*
 * Call fdecl_ii():
 *  - passing a TCGv, and;
 *  - returning an immediate.
 * (this should fail translation)
 */
ANNOTATE("helper-to-tcg")
int f6(int b)
{
    return fdecl_ii(b);
}

ANNOTATE("helper-to-tcg")
int f7(int cond, int b)
{
    int i = fdecl_ii(b);
    if (cond) {
        return i * b;
    } else {
        return i + b;
    }
}


/*
 * Call fdecl_ti():
 *  - passing a TCGv, and;
 *  - returning an immediate.
 */
ANNOTATE("helper-to-tcg")
int f8(int b)
{
    return fdecl_ti(b);
}

ANNOTATE("helper-to-tcg")
int f9(int cond, int b)
{
    int i = fdecl_ti(b);
    if (cond) {
        return i * b;
    } else {
        return i + b;
    }
}
