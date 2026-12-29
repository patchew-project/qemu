# helper-to-tcg

`helper-to-tcg` is a standalone LLVM IR to TCG translator, with the goal of simplifying the implementation of complicated instructions in TCG. Instruction semantics can be specified either directly in LLVM IR or any language that can be compiled to it (C, C++, ...). However, the tool is tailored towards QEMU helper functions written in C.

Internally, `helper-to-tcg` consists of a mix of custom and built-in transformation and analysis passes that are applied to the input LLVM IR sequentially. The pipeline of passes is laid out as follows
```
           +---------------+    +-----+    +---------------+    +------------+
LLVM IR -> | PrepareForOpt | -> | -O2 | -> | PrepareForTcg | -> | TcgGenPass | -> TCG
           +---------------+    +-----+    +---------------+    +------------+
```
where the custom passes perform:
* `PrepareForOpt` - Early culling and simplification pass. Removes unneeded functions, demangles function names, and adjusts attributes for optimization;
* `PrepareForTcg` - Post-optimization pass that tries to get the IR as close to TCG as possible, goal is to take complexity away from the backend;
* `TcgGenPass` - Backend pass that propagates constants, allocates TCG variables to LLVM values, and emits final TCG C code.

The passes obtain shared information through three module analyses: `MapAnnotationAnalysis`, `MapDebugInfoAnalysis`, and `MapTcgGlobalAnalysis`.  Annotations and debug information are captured before optimization and retained throughout translation. The debug map follows LLVM value replacements and deletions; its base type names are needed to identify pointers to structs mapped to TCG globals, and its variable names improve the generated code. TCG global mappings are collected after optimization, when `PrepareForTcg` requests them. Function names that are demangled replace the original mangled function names to avoid having to store another map on the side.

As for LLVM optimization, `-O2` strikes a good balance between unrolling and vectorization from testing. More aggressive optimization levels would often unroll loops over compacting it with loop vectorization.

## Project Structure

* `get-llvm-ir.py` - Helper script to convert a QEMU `.c` file to LLVM IR by getting compile flags from `compile_commands.json`;
* `pipeline` - Implementation of a LLVM pipeline orchestrating passes and handling input;
* `src` - Implementation of custom LLVM passes: `PrepareForOptPass`,`PrepareForTcgPass`,`TcgGenPass`, and common features;
* `include` - Shared headers between `src`;
* `tests` - Simple end-to-end tests of C functions we expect to be able to translate, tests fail if any function fails to translate, output is verified against expected output for support major LLVM versions.

## Example Translations

`helper-to-tcg` is able to deal with a wide variety of helper functions, the following code snippet contains two examples from the Hexagon architecture implementing the semantics of a predicated and instruction (`A2_pandt`) and a vectorized signed saturated 2-element scalar product (`V6_vdmpyhvsat`).

```c
int32_t HELPER(A2_pandt)(CPUHexagonState *env, int32_t RdV,
                         int32_t PuV, int32_t RsV, int32_t RtV)
{
    if(fLSBOLD(PuV)) {
        RdV=RsV&RtV;
    } else {
        CANCEL;
    }
    return RdV;
}

void HELPER(V6_vdmpyhvsat)(CPUHexagonState *env,
                           void * restrict VdV_void,
                           void * restrict VuV_void,
                           void * restrict VvV_void)
{
    fVFOREACH(32, i) {
        size8s_t accum = fMPY16SS(fGETHALF(0,VuV.w[i]),fGETHALF(0, VvV.w[i]));
        accum += fMPY16SS(fGETHALF(1,VuV.w[i]),fGETHALF(1, VvV.w[i]));
        VdV.w[i] = fVSATW(accum);
    }
}
```
For the above snippet, `helper-to-tcg` produces the following TCG
```c
void emit_A2_pandt(TCGv_i32 tmp7, TCGv_i32 RdV, TCGv_i32 PuV,
                   TCGv_i32 RsV, TCGv_i32 RtV)
{
    TCGv_i32 tmp8 = tcg_temp_new_i32();
    tcg_gen_and_i32(tmp8, PuV, tcg_constant_i32(1));
    TCGv_i32 tmp9 = tcg_temp_new_i32();
    tcg_gen_and_i32(tmp9, RtV, RsV);
    tcg_gen_movcond_i32(TCG_COND_EQ, tmp7, tmp8, tcg_constant_i32(0), RdV, tmp9);
}


void emit_V6_vdmpyhvsat(TCGv_ptr VdV_void, TCGv_ptr VuV_void,
                        TCGv_ptr VvV_void)
{
    VectorMem mem = {0};
    TCGv_ptr vec5 = temp_new_gvec(&mem, 128);
    tcg_gen_gvec_shli_var(MO_32, vec5, 0, VuV_void, 0, 16, 128, 128);
    TCGv_ptr vec4 = temp_new_gvec(&mem, 128);
    tcg_gen_gvec_sari_var(MO_32, vec4, 0, vec5, 0, 16, 128, 128);
    TCGv_ptr vec6 = temp_new_gvec(&mem, 128);
    tcg_gen_gvec_shli_var(MO_32, vec6, 0, VvV_void, 0, 16, 128, 128);
    tcg_gen_gvec_sari_var(MO_32, vec5, 0, vec6, 0, 16, 128, 128);
    tcg_gen_gvec_mul_var(MO_32, vec4, 0, vec5, 0, vec4, 0, 128, 128);
    tcg_gen_gvec_sari_var(MO_32, vec6, 0, VuV_void, 0, 16, 128, 128);
    tcg_gen_gvec_sari_var(MO_32, vec5, 0, VvV_void, 0, 16, 128, 128);
    tcg_gen_gvec_mul_var(MO_32, vec5, 0, vec5, 0, vec6, 0, 128, 128);
    tcg_gen_gvec_ssadd_var(MO_32, VdV_void, 0, vec4, 0, vec5, 0, 128, 128);
}
```

In the first case, the predicated and instruction was made branchless by using a conditional move, and in the latter case the inner loop of the vectorized scalar product could be converted to a few vectorized shifts and multiplications, folllowed by a vectorized signed saturated addition.

## Usage

Building `helper-to-tcg` produces a binary implementing the pipeline outlined above, going from LLVM IR to TCG.

### Specifying Functions to Translate

Unless `--translate-all-helpers` is specified, the default behaviour of `helper-to-tcg` is to only translate functions annotated via a special `"helper-to-tcg"` annotation. Functions called by annotated functions will also be translated, see the following example:

```c
// Function will be translated, annotation provided
__attribute__((annotate ("helper-to-tcg")))
int f(int a, int b) {
    return 2 * g(a, b);
}

// Function will be translated, called by annotated `f()` function
int g(int a, int b) {
    ...
}

// Function will not be translated
int h(int a, int b) {
    ...
}
```

### Immediate and Vector Arguments

Function annotations are in some cases used to provide extra information to `helper-to-tcg` not otherwise present in the IR. For example, whether an integer argument should actually be treated as an immediate rather than a register, or if a pointer argument should be treated as a `gvec` vector (`TCGv_ptr` + offset). For instance:
```c
__attribute__((annotate ("helper-to-tcg")))
__attribute__((annotate ("immediate: 1")))
int f(int a, int i) {
    ...
}

__attribute__((annotate ("helper-to-tcg")))
__attribute__((annotate ("ptr-to-vector: 0, 1")))
void g(void * restrict a, void * restrict b) {
    ...
}
```
where `"immediate: 1"` tells `helper-to-tcg` that the argument with index `1` should be treated as an immediate (multiple arguments are specified through a comma separated list). Similarly `"ptr-to-vector: 0, 1"` indicates that arguments width index 0 and 1 should be treated as vectors, rather than actual pointer arguments. For the above code, `helper-to-tcg` emits
```c
void emit_f(TCGv_i32 res, TCGv_i32 a, int i)
{
    ...
}

void emit_g(TCGv_ptr a, TCGv_ptr b)
{
    ...
}
```

### Calls to Declarations

Sometimes it is necessary to manually provide a mapping of a call expression to TCG, consider the `C` input
```c
__attribute__((annotate ("helper-to-tcg")))
int complicated_g(int a);

__attribute__((annotate ("helper-to-tcg")))
void f(int cond, int a) {
    int res = 0;
    if (cond) {
        res = complicated_g(a);
    }
    ...
}
```
where `complicated_g()` is a declaration marked for translation by `"helper-to-tcg"`.  The above translates to
```c
void emit_f(TCGv_i32 cond, TCGv_i32 a) {
    tcg_gen_brcond_i32(..., cond, ...);
    TCGv_i32 res = tcg_temp_new_i32();
    tcg_gen_mov(res, complicated_g(a));
    ...
}
```
the user is expected to provide a definition for `complicated_g()`.

By annotating the declaration above with `"forward-context"` we obtain
```c
void emit_f(DisasContext *ctx, TCGv_i32 cond, TCGv_i32 a) {
    tcg_gen_brcond_i32(..., cond, ...);
    TCGv_i32 res = tcg_temp_new_i32();
    tcg_gen_mov(res, complicated_g(ctx, a));
    ...
}
```
and have access to `DisasContext` in `complicated_g()` for more complicated translation logic.  Annotating the declaration with `"returns-immediate"` makes the return value of `complicated_g()` an immediate rather than a `TCGv`, similarly annotating with `"immediate"` or `"ptr-to-vector"` (as in the section above) allows changing argument types.

### Loads and Stores

Translating loads and stores is slightly trickier, as some QEMU specific assumptions are made. Loads and stores in the input are assumed to go through the `cpu_[st|ld]*()` functions defined in `exec/cpu_ldst.h` that a helper function would use.

If using standalone input functions (not QEMU helper functions), loads and stores are still represented by `cpu_[st|ld]*()` which needs to be declared, consider:
```c
/* Opaque CPU state type, will be mapped to tcg_env */
struct CPUArchState;
typedef struct CPUArchState CPUArchState;

/* Prototype of QEMU helper guest load/store functions, see exec/cpu_ldst.h */
uint32_t cpu_ldub_data(CPUArchState *, uint32_t ptr);
void cpu_stb_data(CPUArchState *, uint32_t ptr, uint32_t data);

uint32_t helper_ld8(CPUArchState *env, uint32_t addr) {
    return cpu_ldub_data(env, addr);
}

void helper_st8(CPUArchState *env, uint32_t addr, uint32_t data) {
    return cpu_stb_data(env, addr, data);
}
```
implementing an 8-bit load and store instruction, these will be translated to the following TCG.
```c
void emit_ld8(DisasContext *ctx, TCGv_i32 tmp4, TCGv_ptr env, TCGv_i32 addr)
{
    tcg_gen_qemu_ld_i32(tmp4, addr, ctx->mmu_idx, MO_8);
}

void emit_st8(DisasContext *ctx, TCGv_ptr env, TCGv_i32 addr, TCGv_i32 data)
{
    tcg_gen_qemu_st_i32(data, addr, ctx->mmu_idx, MO_8);
}
```
Note, the emitted code assumes the presence of a `ctx->mmu_idx` field to retrieve the current MMU index, the name of this field can be configured via the `--mmu-index-expr` flag.

### Mapping CPU State

In QEMU, commonly accessed fields in the `CPUArchState` are often mapped to global `TCGv*` variables representing that piece of CPU state in TCG. When translating helper functions (or other C functions), a method of specifying which fields in the CPU state should be mapped to which globals is needed. To this end, a declarative approach is taken, where mappings between CPU state and globals can be consumed by both `helper-to-tcg` and runtime QEMU for instantiating the `TCGv` globals themselves.

Users must define this mapping via a global `cpu_tcg_mapping []` array, as can be seen in the following example where `mapped_field` of `CPUArchState` is mapped to the global `tcg_field`. For more complicated examples see the tests in `tests/cpustate.c`.
```c
#include <stdint.h>
#include "tcg/tcg-global-mappings.h"

/* Define a CPU state with some different fields */

typedef struct CPUArchState {
    uint32_t mapped_field;
    uint32_t unmapped_field;
} CPUArchState;

/* Dummy struct, in QEMU this would correspond to TCGv_i32 in tcg.h */
typedef struct TCGv_i32 {} TCGv_i32;

/* Global TCGv representing CPU state */
TCGv_i32 tcg_field;

/*
 * Finally provide a mapping of CPUArchState to TCG globals we care about, here
 * we map mapped_field to tcg_field
 */
cpu_tcg_mapping mappings[] = {
    CPU_TCG_MAP(CPUArchState, tcg_field, mapped_field),
};

uint32_t helper_mapped(CPUArchState *env) {
    return env->mapped_field;
}

uint32_t helper_unmapped(CPUArchState *env) {
    return env->unmapped_field;
}
```
Note, the name of the `cpu_tcg_mapping[]` is provided via the `--tcg-global-mappings` flag. For the above example, `helper-to-tcg` emits
```c
void emit_single_mapped(TCGv_i32 tmp4, TCGv_ptr env)
{
    tcg_gen_mov_i32(tmp4, tcg_field);
}

void emit_unmapped(TCGv_i32 tmp2, TCGv_ptr env)
{
    TCGv_ptr ptr3 = tcg_temp_new_ptr();
    tcg_gen_addi_ptr(ptr3, env, 128ull);
    tcg_gen_ld_i32(tmp2, ptr3, 0);
}
```
where accesses in the input C code are correctly mapped to the corresponding TCG globals. The unmapped `CPUArchState` access turns into pointer math and a load, whereas the mapped access turns into a `mov` from a global.

Note: the emitted code includes `"translate.h"` which is assumed to include all necessary `extern` TCG global declarations.

### Automatic Calling of Generated Code

Finally, calling the generated code is as simple as including the output of `helper-to-tcg` into the project and manually calling `emit_*(...)`. However, when dealing with an existing frontend that has a lot of helper functions already in use, we simplify this process somewhat for functions that do not require `DisasContext *`. For translated helper functions `helper-to-tcg` emits its own `gen_helper_*()` function definitions
```c
/* helper-to-tcg-emitted.c */
void emit_add(TCGv_ptr env, TCGv_i32 d, TCGv_i32 a, uint32_t imm)
{
    tcg_gen_addi_i32(d, a, imm);
}

/* helper-to-tcg-emitted.h */
static inline void gen_helper_add_imm(TCGv_ptr env, TCGv_i32 d, TCGv_i32 a, TCGv_i32 imm)
{
    emit_add(env, d, a, tcgv_i32_temp(imm)->val);
}
```
then from code that needs to call `gen_helper_add_imm` include
```c
/* translate.c */

/*
 * Include generated gen_helper_*() definitions if using helper-to-tcg, but
 * only when not generating input IR since the header won't exist at that point.
 */
#if defined(TARGET_HELPER_TO_TCG) && !defined(HELPER_TO_TCG_IR_GEN)
#include "helper-to-tcg-emitted.h"
#else
#include "exec/helper-gen.h"
#endif
```

This makes it possible to replace a large set of helper functions in bulk.

Emitted code that takes `DisasContext *`, coming either from `"forward-context"` or from load/store instructions, have no `gen_helper_*()` overrides and must be called manually through `emit_*()`.

### Simple Command Usage

Assume a `helpers.c` file with functions to translate, then to obtain LLVM IR
```bash
$ clang helpers.c -O0 -Xclang -disable-O0-optnone -S -emit-llvm
```
which produces `helpers.ll` to be fed into `helper-to-tcg`
```bash
$ ./helper-to-tcg helpers.ll --translate-all-helpers
```
where `--translate-all-helpers` means "translate all functions starting with helper_*". Finally, the above command produces `helper-to-tcg-emitted.[c|h]` with emitted TCG code.

By default meson uses `llvm-config` to find LLVM, usually this corresponds to the latest version installed on the system. Since `helper-to-tcg` only supports LLVM 18-23, the path to `llvm-config` can be manually overridden using `meson configure -Dllvm_config_path=...` when needed. This is also useful for testing multiple LLVM versions. If `helper-to-tcg` is used as a part of `QEMU`, this is specified using `../configure -Dhelper_to_tcg:llvm_config_path=...`.

### Testing

When building `helper-to-tcg` as a part of a QEMU project the `end-to-end` tests may be ran via either of the commands
```bash
$ make check
$ make check-helper-to-tcg
$ meson test --suite 'helper-to-tcg:end-to-end'
```
where the last one is useful when building as a standalone project.

On the QEMU end, a docker container has been added for testing with the supported LLVM versions, this may be triggered via
```bash
$ make docker-test-helper-to-tcg@debian-llvm
```
and will build `helper-to-tcg` along with the current target, run all end-to-end and `check-tcg` tests for each version of LLVM that is targeted.

Debug logging can be turned on via
```bash
$ ./helper-to-tcg --debug
```
or to restrict logging to given pass

```bash
$ ./helper-to-tcg --debug-only=${pass}
```
where `${pass}` is one of `map-tcg-ops, map-temporaries, map-arguments, tcg-gen-pass, pipeline, transform-geps, prepare-for-opt`.
