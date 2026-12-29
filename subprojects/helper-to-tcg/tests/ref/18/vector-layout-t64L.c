#include "qemu/osdep.h"
#include "qemu/log.h"
#include "cpu.h"
#include "translate.h"
#include "tcg/tcg-op.h"
#include "tcg/tcg-op-gvec.h"
#include "tcg/tcg.h"
#include "tcg/tcg-global-mappings.h"
#include "vector-layout-t64L.h"

/* Vector size-changing ops. */
#define HELPER_H "helper-to-tcg-support-helpers.h"
#include "exec/helper-proto-common.h"
#include "exec/helper-proto.h.inc"
#include "exec/helper-gen-common.h"
#include "exec/helper-gen.h.inc"

static inline size_t G_GNUC_UNUSED ind_8(size_t i, size_t vbytes)
{
const size_t bbytes = MIN(vbytes, 64);
const size_t lanes_per_block = bbytes / 1;
g_assert((lanes_per_block & (lanes_per_block - 1)) == 0);
return i ^ (lanes_per_block - 1);
}

static inline size_t G_GNUC_UNUSED ind_16(size_t i, size_t vbytes)
{
const size_t bbytes = MIN(vbytes, 64);
const size_t lanes_per_block = bbytes / 2;
g_assert((lanes_per_block & (lanes_per_block - 1)) == 0);
return i ^ (lanes_per_block - 1);
}

static inline size_t G_GNUC_UNUSED ind_32(size_t i, size_t vbytes)
{
const size_t bbytes = MIN(vbytes, 64);
const size_t lanes_per_block = bbytes / 4;
g_assert((lanes_per_block & (lanes_per_block - 1)) == 0);
return i ^ (lanes_per_block - 1);
}

static inline size_t G_GNUC_UNUSED ind_64(size_t i, size_t vbytes)
{
const size_t bbytes = MIN(vbytes, 64);
const size_t lanes_per_block = bbytes / 8;
g_assert((lanes_per_block & (lanes_per_block - 1)) == 0);
return i ^ (lanes_per_block - 1);
}

void HELPER(vec_trunc_16_8)(void *d, void *a, uint32_t size)
{
const size_t n = size / sizeof(uint16_t);
for (size_t i = 0; i < n; ++i) {
((uint8_t *) d)[ind_8(i, n * sizeof(uint8_t))] = ((uint16_t *) a)[ind_16(i, size)];
}
}

static inline void G_GNUC_UNUSED gen_vec_trunc_16_8(TCGv_ptr dbase, uint32_t dofs, TCGv_ptr abase, uint32_t aofs, uint32_t size)
{
TCGv_ptr d = tcg_temp_new_ptr();
TCGv_ptr a = tcg_temp_new_ptr();
tcg_gen_addi_ptr(d, dbase, dofs);
tcg_gen_addi_ptr(a, abase, aofs);
gen_helper_vec_trunc_16_8(d, a, tcg_constant_i32(size));
}

void HELPER(vec_zext_8_16)(void *d, void *a, uint32_t size)
{
const size_t n = size / sizeof(uint8_t);
for (size_t i = 0; i < n; ++i) {
((uint16_t *) d)[ind_16(i, n * sizeof(uint16_t))] = ((uint8_t *) a)[ind_8(i, size)];
}
}

static inline void G_GNUC_UNUSED gen_vec_zext_8_16(TCGv_ptr dbase, uint32_t dofs, TCGv_ptr abase, uint32_t aofs, uint32_t size)
{
TCGv_ptr d = tcg_temp_new_ptr();
TCGv_ptr a = tcg_temp_new_ptr();
tcg_gen_addi_ptr(d, dbase, dofs);
tcg_gen_addi_ptr(a, abase, aofs);
gen_helper_vec_zext_8_16(d, a, tcg_constant_i32(size));
}

void HELPER(vec_sext_8_16)(void *d, void *a, uint32_t size)
{
const size_t n = size / sizeof(int8_t);
for (size_t i = 0; i < n; ++i) {
((int16_t *) d)[ind_16(i, n * sizeof(int16_t))] = ((int8_t *) a)[ind_8(i, size)];
}
}

static inline void G_GNUC_UNUSED gen_vec_sext_8_16(TCGv_ptr dbase, uint32_t dofs, TCGv_ptr abase, uint32_t aofs, uint32_t size)
{
TCGv_ptr d = tcg_temp_new_ptr();
TCGv_ptr a = tcg_temp_new_ptr();
tcg_gen_addi_ptr(d, dbase, dofs);
tcg_gen_addi_ptr(a, abase, aofs);
gen_helper_vec_sext_8_16(d, a, tcg_constant_i32(size));
}

void HELPER(vec_trunc_32_8)(void *d, void *a, uint32_t size)
{
const size_t n = size / sizeof(uint32_t);
for (size_t i = 0; i < n; ++i) {
((uint8_t *) d)[ind_8(i, n * sizeof(uint8_t))] = ((uint32_t *) a)[ind_32(i, size)];
}
}

static inline void G_GNUC_UNUSED gen_vec_trunc_32_8(TCGv_ptr dbase, uint32_t dofs, TCGv_ptr abase, uint32_t aofs, uint32_t size)
{
TCGv_ptr d = tcg_temp_new_ptr();
TCGv_ptr a = tcg_temp_new_ptr();
tcg_gen_addi_ptr(d, dbase, dofs);
tcg_gen_addi_ptr(a, abase, aofs);
gen_helper_vec_trunc_32_8(d, a, tcg_constant_i32(size));
}

void HELPER(vec_zext_8_32)(void *d, void *a, uint32_t size)
{
const size_t n = size / sizeof(uint8_t);
for (size_t i = 0; i < n; ++i) {
((uint32_t *) d)[ind_32(i, n * sizeof(uint32_t))] = ((uint8_t *) a)[ind_8(i, size)];
}
}

static inline void G_GNUC_UNUSED gen_vec_zext_8_32(TCGv_ptr dbase, uint32_t dofs, TCGv_ptr abase, uint32_t aofs, uint32_t size)
{
TCGv_ptr d = tcg_temp_new_ptr();
TCGv_ptr a = tcg_temp_new_ptr();
tcg_gen_addi_ptr(d, dbase, dofs);
tcg_gen_addi_ptr(a, abase, aofs);
gen_helper_vec_zext_8_32(d, a, tcg_constant_i32(size));
}

void HELPER(vec_sext_8_32)(void *d, void *a, uint32_t size)
{
const size_t n = size / sizeof(int8_t);
for (size_t i = 0; i < n; ++i) {
((int32_t *) d)[ind_32(i, n * sizeof(int32_t))] = ((int8_t *) a)[ind_8(i, size)];
}
}

static inline void G_GNUC_UNUSED gen_vec_sext_8_32(TCGv_ptr dbase, uint32_t dofs, TCGv_ptr abase, uint32_t aofs, uint32_t size)
{
TCGv_ptr d = tcg_temp_new_ptr();
TCGv_ptr a = tcg_temp_new_ptr();
tcg_gen_addi_ptr(d, dbase, dofs);
tcg_gen_addi_ptr(a, abase, aofs);
gen_helper_vec_sext_8_32(d, a, tcg_constant_i32(size));
}

void HELPER(vec_trunc_64_8)(void *d, void *a, uint32_t size)
{
const size_t n = size / sizeof(uint64_t);
for (size_t i = 0; i < n; ++i) {
((uint8_t *) d)[ind_8(i, n * sizeof(uint8_t))] = ((uint64_t *) a)[ind_64(i, size)];
}
}

static inline void G_GNUC_UNUSED gen_vec_trunc_64_8(TCGv_ptr dbase, uint32_t dofs, TCGv_ptr abase, uint32_t aofs, uint32_t size)
{
TCGv_ptr d = tcg_temp_new_ptr();
TCGv_ptr a = tcg_temp_new_ptr();
tcg_gen_addi_ptr(d, dbase, dofs);
tcg_gen_addi_ptr(a, abase, aofs);
gen_helper_vec_trunc_64_8(d, a, tcg_constant_i32(size));
}

void HELPER(vec_zext_8_64)(void *d, void *a, uint32_t size)
{
const size_t n = size / sizeof(uint8_t);
for (size_t i = 0; i < n; ++i) {
((uint64_t *) d)[ind_64(i, n * sizeof(uint64_t))] = ((uint8_t *) a)[ind_8(i, size)];
}
}

static inline void G_GNUC_UNUSED gen_vec_zext_8_64(TCGv_ptr dbase, uint32_t dofs, TCGv_ptr abase, uint32_t aofs, uint32_t size)
{
TCGv_ptr d = tcg_temp_new_ptr();
TCGv_ptr a = tcg_temp_new_ptr();
tcg_gen_addi_ptr(d, dbase, dofs);
tcg_gen_addi_ptr(a, abase, aofs);
gen_helper_vec_zext_8_64(d, a, tcg_constant_i32(size));
}

void HELPER(vec_sext_8_64)(void *d, void *a, uint32_t size)
{
const size_t n = size / sizeof(int8_t);
for (size_t i = 0; i < n; ++i) {
((int64_t *) d)[ind_64(i, n * sizeof(int64_t))] = ((int8_t *) a)[ind_8(i, size)];
}
}

static inline void G_GNUC_UNUSED gen_vec_sext_8_64(TCGv_ptr dbase, uint32_t dofs, TCGv_ptr abase, uint32_t aofs, uint32_t size)
{
TCGv_ptr d = tcg_temp_new_ptr();
TCGv_ptr a = tcg_temp_new_ptr();
tcg_gen_addi_ptr(d, dbase, dofs);
tcg_gen_addi_ptr(a, abase, aofs);
gen_helper_vec_sext_8_64(d, a, tcg_constant_i32(size));
}

void HELPER(vec_trunc_32_16)(void *d, void *a, uint32_t size)
{
const size_t n = size / sizeof(uint32_t);
for (size_t i = 0; i < n; ++i) {
((uint16_t *) d)[ind_16(i, n * sizeof(uint16_t))] = ((uint32_t *) a)[ind_32(i, size)];
}
}

static inline void G_GNUC_UNUSED gen_vec_trunc_32_16(TCGv_ptr dbase, uint32_t dofs, TCGv_ptr abase, uint32_t aofs, uint32_t size)
{
TCGv_ptr d = tcg_temp_new_ptr();
TCGv_ptr a = tcg_temp_new_ptr();
tcg_gen_addi_ptr(d, dbase, dofs);
tcg_gen_addi_ptr(a, abase, aofs);
gen_helper_vec_trunc_32_16(d, a, tcg_constant_i32(size));
}

void HELPER(vec_zext_16_32)(void *d, void *a, uint32_t size)
{
const size_t n = size / sizeof(uint16_t);
for (size_t i = 0; i < n; ++i) {
((uint32_t *) d)[ind_32(i, n * sizeof(uint32_t))] = ((uint16_t *) a)[ind_16(i, size)];
}
}

static inline void G_GNUC_UNUSED gen_vec_zext_16_32(TCGv_ptr dbase, uint32_t dofs, TCGv_ptr abase, uint32_t aofs, uint32_t size)
{
TCGv_ptr d = tcg_temp_new_ptr();
TCGv_ptr a = tcg_temp_new_ptr();
tcg_gen_addi_ptr(d, dbase, dofs);
tcg_gen_addi_ptr(a, abase, aofs);
gen_helper_vec_zext_16_32(d, a, tcg_constant_i32(size));
}

void HELPER(vec_sext_16_32)(void *d, void *a, uint32_t size)
{
const size_t n = size / sizeof(int16_t);
for (size_t i = 0; i < n; ++i) {
((int32_t *) d)[ind_32(i, n * sizeof(int32_t))] = ((int16_t *) a)[ind_16(i, size)];
}
}

static inline void G_GNUC_UNUSED gen_vec_sext_16_32(TCGv_ptr dbase, uint32_t dofs, TCGv_ptr abase, uint32_t aofs, uint32_t size)
{
TCGv_ptr d = tcg_temp_new_ptr();
TCGv_ptr a = tcg_temp_new_ptr();
tcg_gen_addi_ptr(d, dbase, dofs);
tcg_gen_addi_ptr(a, abase, aofs);
gen_helper_vec_sext_16_32(d, a, tcg_constant_i32(size));
}

void HELPER(vec_trunc_64_16)(void *d, void *a, uint32_t size)
{
const size_t n = size / sizeof(uint64_t);
for (size_t i = 0; i < n; ++i) {
((uint16_t *) d)[ind_16(i, n * sizeof(uint16_t))] = ((uint64_t *) a)[ind_64(i, size)];
}
}

static inline void G_GNUC_UNUSED gen_vec_trunc_64_16(TCGv_ptr dbase, uint32_t dofs, TCGv_ptr abase, uint32_t aofs, uint32_t size)
{
TCGv_ptr d = tcg_temp_new_ptr();
TCGv_ptr a = tcg_temp_new_ptr();
tcg_gen_addi_ptr(d, dbase, dofs);
tcg_gen_addi_ptr(a, abase, aofs);
gen_helper_vec_trunc_64_16(d, a, tcg_constant_i32(size));
}

void HELPER(vec_zext_16_64)(void *d, void *a, uint32_t size)
{
const size_t n = size / sizeof(uint16_t);
for (size_t i = 0; i < n; ++i) {
((uint64_t *) d)[ind_64(i, n * sizeof(uint64_t))] = ((uint16_t *) a)[ind_16(i, size)];
}
}

static inline void G_GNUC_UNUSED gen_vec_zext_16_64(TCGv_ptr dbase, uint32_t dofs, TCGv_ptr abase, uint32_t aofs, uint32_t size)
{
TCGv_ptr d = tcg_temp_new_ptr();
TCGv_ptr a = tcg_temp_new_ptr();
tcg_gen_addi_ptr(d, dbase, dofs);
tcg_gen_addi_ptr(a, abase, aofs);
gen_helper_vec_zext_16_64(d, a, tcg_constant_i32(size));
}

void HELPER(vec_sext_16_64)(void *d, void *a, uint32_t size)
{
const size_t n = size / sizeof(int16_t);
for (size_t i = 0; i < n; ++i) {
((int64_t *) d)[ind_64(i, n * sizeof(int64_t))] = ((int16_t *) a)[ind_16(i, size)];
}
}

static inline void G_GNUC_UNUSED gen_vec_sext_16_64(TCGv_ptr dbase, uint32_t dofs, TCGv_ptr abase, uint32_t aofs, uint32_t size)
{
TCGv_ptr d = tcg_temp_new_ptr();
TCGv_ptr a = tcg_temp_new_ptr();
tcg_gen_addi_ptr(d, dbase, dofs);
tcg_gen_addi_ptr(a, abase, aofs);
gen_helper_vec_sext_16_64(d, a, tcg_constant_i32(size));
}

void HELPER(vec_trunc_64_32)(void *d, void *a, uint32_t size)
{
const size_t n = size / sizeof(uint64_t);
for (size_t i = 0; i < n; ++i) {
((uint32_t *) d)[ind_32(i, n * sizeof(uint32_t))] = ((uint64_t *) a)[ind_64(i, size)];
}
}

static inline void G_GNUC_UNUSED gen_vec_trunc_64_32(TCGv_ptr dbase, uint32_t dofs, TCGv_ptr abase, uint32_t aofs, uint32_t size)
{
TCGv_ptr d = tcg_temp_new_ptr();
TCGv_ptr a = tcg_temp_new_ptr();
tcg_gen_addi_ptr(d, dbase, dofs);
tcg_gen_addi_ptr(a, abase, aofs);
gen_helper_vec_trunc_64_32(d, a, tcg_constant_i32(size));
}

void HELPER(vec_zext_32_64)(void *d, void *a, uint32_t size)
{
const size_t n = size / sizeof(uint32_t);
for (size_t i = 0; i < n; ++i) {
((uint64_t *) d)[ind_64(i, n * sizeof(uint64_t))] = ((uint32_t *) a)[ind_32(i, size)];
}
}

static inline void G_GNUC_UNUSED gen_vec_zext_32_64(TCGv_ptr dbase, uint32_t dofs, TCGv_ptr abase, uint32_t aofs, uint32_t size)
{
TCGv_ptr d = tcg_temp_new_ptr();
TCGv_ptr a = tcg_temp_new_ptr();
tcg_gen_addi_ptr(d, dbase, dofs);
tcg_gen_addi_ptr(a, abase, aofs);
gen_helper_vec_zext_32_64(d, a, tcg_constant_i32(size));
}

void HELPER(vec_sext_32_64)(void *d, void *a, uint32_t size)
{
const size_t n = size / sizeof(int32_t);
for (size_t i = 0; i < n; ++i) {
((int64_t *) d)[ind_64(i, n * sizeof(int64_t))] = ((int32_t *) a)[ind_32(i, size)];
}
}

static inline void G_GNUC_UNUSED gen_vec_sext_32_64(TCGv_ptr dbase, uint32_t dofs, TCGv_ptr abase, uint32_t aofs, uint32_t size)
{
TCGv_ptr d = tcg_temp_new_ptr();
TCGv_ptr a = tcg_temp_new_ptr();
tcg_gen_addi_ptr(d, dbase, dofs);
tcg_gen_addi_ptr(a, abase, aofs);
gen_helper_vec_sext_32_64(d, a, tcg_constant_i32(size));
}


/* Vector memory */
typedef struct VectorMem {
    uint32_t allocated;
} VectorMem;

static TCGv_ptr temp_new_gvec(VectorMem *mem, uint32_t size)
{
    uint32_t off = ROUND_UP(mem->allocated, size);
    g_assert(off + size <= STRUCT_SIZEOF_FIELD(CPUArchState, tmp_vmem));
    mem->allocated = off + size;
    TCGv_ptr ptr = tcg_temp_new_ptr();
    tcg_gen_addi_ptr(ptr, tcg_env, offsetof(CPUArchState, tmp_vmem) + off);
    return ptr;
}

/* void helper_vec_constant */
void emit_vec_constant(TCGv_ptr d, TCGv_ptr a)
{
VectorMem mem = {0};
TCGv_ptr vec3 = temp_new_gvec(&mem, 32);
static const uint64_t vec3_data[] = {0x201F1E1D1C1B1A19, 0x1817161514131211, 0x100F0E0D0C0B0A09, 0x807060504030201};
tcg_gen_gvec_mov_var(MO_64, vec3, 0, tcg_constant_ptr(vec3_data), 0, 32, 32);
tcg_gen_gvec_add_var(MO_8, d, 0, a, 0, vec3, 0, 32, 32);
}

/* void helper_vec_splat */
void emit_vec_splat(TCGv_ptr d, TCGv_ptr a)
{
VectorMem mem = {0};
TCGv_ptr vec3 = temp_new_gvec(&mem, 32);
tcg_gen_gvec_dup_imm_var(MO_64, vec3, 0, 32, 32, 0x807060504030201);
tcg_gen_gvec_add_var(MO_8, d, 0, a, 0, vec3, 0, 32, 32);
}

/* void helper_vec_trunc_uint64_t_uint8_t */
void emit_vec_trunc_uint64_t_uint8_t(TCGv_ptr d, TCGv_ptr a, TCGv_ptr b)
{
VectorMem mem = {0};
TCGv_ptr vec4 = temp_new_gvec(&mem, 32);
gen_vec_trunc_64_8(vec4, 0, a, 0, 256);
TCGv_ptr vec3 = temp_new_gvec(&mem, 32);
gen_vec_trunc_64_8(vec3, 0, b, 0, 256);
tcg_gen_gvec_add_var(MO_8, d, 0, vec3, 0, vec4, 0, 32, 32);
}

/* void helper_vec_trunc_uint64_t_uint16_t */
void emit_vec_trunc_uint64_t_uint16_t(TCGv_ptr d, TCGv_ptr a, TCGv_ptr b)
{
VectorMem mem = {0};
TCGv_ptr vec4 = temp_new_gvec(&mem, 64);
gen_vec_trunc_64_16(vec4, 0, a, 0, 256);
TCGv_ptr vec3 = temp_new_gvec(&mem, 64);
gen_vec_trunc_64_16(vec3, 0, b, 0, 256);
tcg_gen_gvec_add_var(MO_16, d, 0, vec3, 0, vec4, 0, 64, 64);
}

/* void helper_vec_trunc_uint32_t_uint8_t */
void emit_vec_trunc_uint32_t_uint8_t(TCGv_ptr d, TCGv_ptr a, TCGv_ptr b)
{
VectorMem mem = {0};
TCGv_ptr vec4 = temp_new_gvec(&mem, 128);
tcg_gen_gvec_add_var(MO_32, vec4, 0, b, 0, a, 0, 128, 128);
gen_vec_trunc_32_8(d, 0, vec4, 0, 128);
}

/* void helper_vec_trunc_uint32_t_uint16_t */
void emit_vec_trunc_uint32_t_uint16_t(TCGv_ptr d, TCGv_ptr a, TCGv_ptr b)
{
VectorMem mem = {0};
TCGv_ptr vec4 = temp_new_gvec(&mem, 128);
tcg_gen_gvec_add_var(MO_32, vec4, 0, b, 0, a, 0, 128, 128);
gen_vec_trunc_32_16(d, 0, vec4, 0, 128);
}

/* void helper_vec_trunc_uint16_t_uint8_t */
void emit_vec_trunc_uint16_t_uint8_t(TCGv_ptr d, TCGv_ptr a, TCGv_ptr b)
{
VectorMem mem = {0};
TCGv_ptr vec4 = temp_new_gvec(&mem, 64);
tcg_gen_gvec_add_var(MO_16, vec4, 0, b, 0, a, 0, 64, 64);
gen_vec_trunc_16_8(d, 0, vec4, 0, 64);
}

/* void helper_vec_zext_uint8_t_uint64_t */
void emit_vec_zext_uint8_t_uint64_t(TCGv_ptr d, TCGv_ptr a, TCGv_ptr b)
{
VectorMem mem = {0};
TCGv_ptr vec4 = temp_new_gvec(&mem, 256);
gen_vec_zext_8_64(vec4, 0, a, 0, 32);
TCGv_ptr vec3 = temp_new_gvec(&mem, 256);
gen_vec_zext_8_64(vec3, 0, b, 0, 32);
tcg_gen_gvec_add_var(MO_64, d, 0, vec3, 0, vec4, 0, 256, 256);
}

/* void helper_vec_zext_uint16_t_uint64_t */
void emit_vec_zext_uint16_t_uint64_t(TCGv_ptr d, TCGv_ptr a, TCGv_ptr b)
{
VectorMem mem = {0};
TCGv_ptr vec4 = temp_new_gvec(&mem, 256);
gen_vec_zext_16_64(vec4, 0, a, 0, 64);
TCGv_ptr vec3 = temp_new_gvec(&mem, 256);
gen_vec_zext_16_64(vec3, 0, b, 0, 64);
tcg_gen_gvec_add_var(MO_64, d, 0, vec3, 0, vec4, 0, 256, 256);
}

/* void helper_vec_zext_uint8_t_uint32_t */
void emit_vec_zext_uint8_t_uint32_t(TCGv_ptr d, TCGv_ptr a, TCGv_ptr b)
{
VectorMem mem = {0};
TCGv_ptr vec4 = temp_new_gvec(&mem, 128);
gen_vec_zext_8_32(vec4, 0, a, 0, 32);
TCGv_ptr vec3 = temp_new_gvec(&mem, 128);
gen_vec_zext_8_32(vec3, 0, b, 0, 32);
tcg_gen_gvec_add_var(MO_32, d, 0, vec3, 0, vec4, 0, 128, 128);
}

/* void helper_vec_zext_uint16_t_uint32_t */
void emit_vec_zext_uint16_t_uint32_t(TCGv_ptr d, TCGv_ptr a, TCGv_ptr b)
{
VectorMem mem = {0};
TCGv_ptr vec4 = temp_new_gvec(&mem, 128);
gen_vec_zext_16_32(vec4, 0, a, 0, 64);
TCGv_ptr vec3 = temp_new_gvec(&mem, 128);
gen_vec_zext_16_32(vec3, 0, b, 0, 64);
tcg_gen_gvec_add_var(MO_32, d, 0, vec3, 0, vec4, 0, 128, 128);
}

/* void helper_vec_zext_uint8_t_uint16_t */
void emit_vec_zext_uint8_t_uint16_t(TCGv_ptr d, TCGv_ptr a, TCGv_ptr b)
{
VectorMem mem = {0};
TCGv_ptr vec4 = temp_new_gvec(&mem, 64);
gen_vec_zext_8_16(vec4, 0, a, 0, 32);
TCGv_ptr vec3 = temp_new_gvec(&mem, 64);
gen_vec_zext_8_16(vec3, 0, b, 0, 32);
tcg_gen_gvec_add_var(MO_16, d, 0, vec3, 0, vec4, 0, 64, 64);
}

/* void helper_vec_sext_int8_t_int64_t */
void emit_vec_sext_int8_t_int64_t(TCGv_ptr d, TCGv_ptr a, TCGv_ptr b)
{
VectorMem mem = {0};
TCGv_ptr vec4 = temp_new_gvec(&mem, 256);
gen_vec_sext_8_64(vec4, 0, a, 0, 32);
TCGv_ptr vec3 = temp_new_gvec(&mem, 256);
gen_vec_sext_8_64(vec3, 0, b, 0, 32);
tcg_gen_gvec_add_var(MO_64, d, 0, vec3, 0, vec4, 0, 256, 256);
}

/* void helper_vec_sext_int16_t_int64_t */
void emit_vec_sext_int16_t_int64_t(TCGv_ptr d, TCGv_ptr a, TCGv_ptr b)
{
VectorMem mem = {0};
TCGv_ptr vec4 = temp_new_gvec(&mem, 256);
gen_vec_sext_16_64(vec4, 0, a, 0, 64);
TCGv_ptr vec3 = temp_new_gvec(&mem, 256);
gen_vec_sext_16_64(vec3, 0, b, 0, 64);
tcg_gen_gvec_add_var(MO_64, d, 0, vec3, 0, vec4, 0, 256, 256);
}

/* void helper_vec_sext_int8_t_int32_t */
void emit_vec_sext_int8_t_int32_t(TCGv_ptr d, TCGv_ptr a, TCGv_ptr b)
{
VectorMem mem = {0};
TCGv_ptr vec4 = temp_new_gvec(&mem, 128);
gen_vec_sext_8_32(vec4, 0, a, 0, 32);
TCGv_ptr vec3 = temp_new_gvec(&mem, 128);
gen_vec_sext_8_32(vec3, 0, b, 0, 32);
tcg_gen_gvec_add_var(MO_32, d, 0, vec3, 0, vec4, 0, 128, 128);
}

/* void helper_vec_sext_int16_t_int32_t */
void emit_vec_sext_int16_t_int32_t(TCGv_ptr d, TCGv_ptr a, TCGv_ptr b)
{
VectorMem mem = {0};
TCGv_ptr vec4 = temp_new_gvec(&mem, 128);
gen_vec_sext_16_32(vec4, 0, a, 0, 64);
TCGv_ptr vec3 = temp_new_gvec(&mem, 128);
gen_vec_sext_16_32(vec3, 0, b, 0, 64);
tcg_gen_gvec_add_var(MO_32, d, 0, vec3, 0, vec4, 0, 128, 128);
}

/* void helper_vec_sext_int8_t_int16_t */
void emit_vec_sext_int8_t_int16_t(TCGv_ptr d, TCGv_ptr a, TCGv_ptr b)
{
VectorMem mem = {0};
TCGv_ptr vec4 = temp_new_gvec(&mem, 64);
gen_vec_sext_8_16(vec4, 0, a, 0, 32);
TCGv_ptr vec3 = temp_new_gvec(&mem, 64);
gen_vec_sext_8_16(vec3, 0, b, 0, 32);
tcg_gen_gvec_add_var(MO_16, d, 0, vec3, 0, vec4, 0, 64, 64);
}
