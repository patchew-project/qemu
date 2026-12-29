/*
 * Declarative TCG Global Mapping
 *
 * Copyright(c) 2026 rev.ng Labs Srl. All Rights Reserved.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef TCG_GLOBAL_MAP_H
#define TCG_GLOBAL_MAP_H

/**
 * cpu_tcg_mapping: Declarative mapping of offsets into a struct to global
 *                  TCGvs.  Parseable by LLVM-based tools.
 * @tcg_var_name: String name of the TCGv to use as destination of the mapping.
 * @tcg_var_base_address: Address of the above TCGv.
 * @cpu_type_name: String name of the base type being mapped, e.g.
 *                 "CPUArchState".
 * @cpu_var_names: Array of printable names of TCGvs, used when calling
 *                 tcg_global_mem_new from tcg_init_cpu_mappings.  Contains
 *                 @number_of_elements strings.
 * @cpu_var_base_offset: Base offset of field in the source struct.
 * @cpu_var_stride: Stride between array elements in the source struct.  This
 *                  can be greater than the element size when mapping a field
 *                  in an array of structs.
 * @number_of_elements: Number of elements of array in the source struct.
 * @type: the base TCG type of the element being mapped.
 */
typedef struct cpu_tcg_mapping {
    const char *tcg_var_name;
    void *tcg_var_base_address;
    const char *cpu_type_name;
    const char *const *cpu_var_names;
    size_t cpu_var_base_offset;
    size_t cpu_var_stride;
    size_t number_of_elements;
    uint8_t type;
} cpu_tcg_mapping;

#define STRUCT_SIZEOF_FIELD(S, member) sizeof(((S *)0)->member)

#define STRUCT_TYPEOF_FIELD(S, member)                                         \
   _Generic(((S *)0)->member,                                                  \
            uint64_t: TCG_TYPE_I64,                                            \
            int64_t: TCG_TYPE_I64,                                             \
            uint32_t: TCG_TYPE_I32,                                            \
            int32_t: TCG_TYPE_I32)

#define STRUCT_ARRAY_SIZE(S, array)                                            \
    (STRUCT_SIZEOF_FIELD(S, array) / STRUCT_SIZEOF_FIELD(S, array[0]))

/*
 * Return the size of the TCG-side array `tcg[]`, and check at compile time that
 * it's at least as big as the struct-side array `S::reg[].  This is useful for
 * mapping subsets of fields.
 */
#define CHECKED_ARRAY_SIZE(S, tcg, reg)                                        \
    ARRAY_SIZE(tcg) +                                                          \
    QEMU_BUILD_BUG_ON_ZERO(ARRAY_SIZE(tcg) > STRUCT_ARRAY_SIZE(S, reg))

/*
 * Following are a few macros that aid in constructing
 * `cpu_tcg_mapping`s for a few common cases.
 */

/*
 * Map between single CPU register `S::reg` in struct `S` and a global TCG
 * variable `tcg`.
 */
#define CPU_TCG_MAP(S, tcg, reg)                                               \
    (cpu_tcg_mapping)                                                          \
    {                                                                          \
        .tcg_var_name = stringify(tcg),                                        \
        .tcg_var_base_address = &tcg,                                          \
        .cpu_type_name = stringify(S),                                         \
        .cpu_var_names = (const char *[]){stringify(reg)},                     \
        .cpu_var_base_offset = offsetof(S, reg),                               \
        .cpu_var_stride = 0,                                                   \
        .number_of_elements = 1,                                               \
        .type = STRUCT_TYPEOF_FIELD(S, reg)                                    \
    }

/*
 * Map between an array of CPU registers `S::reg[]` in struct `S`, and a global
 * TCG array `tcg[]`.
 */
#define CPU_TCG_MAP_ARRAY(S, tcg, reg, names)                                  \
    (cpu_tcg_mapping)                                                          \
    {                                                                          \
        .tcg_var_name = stringify(tcg),                                        \
        .tcg_var_base_address = tcg,                                           \
        .cpu_type_name = stringify(S),                                         \
        .cpu_var_names = names,                                                \
        .cpu_var_base_offset = offsetof(S, reg),                               \
        .cpu_var_stride = STRUCT_SIZEOF_FIELD(S, reg[0]),                      \
        .number_of_elements = CHECKED_ARRAY_SIZE(S, tcg, reg),                 \
        .type = STRUCT_TYPEOF_FIELD(S, reg[0])                                 \
    }

/*
 * Map between a field `reg` in an array of structs `S::array[]::reg` and a
 * global TCG array `tcg[]`.
 */
#define CPU_TCG_MAP_ARRAY_OF_STRUCTS(S, tcg, array, reg, names)                \
    (cpu_tcg_mapping)                                                          \
    {                                                                          \
        .tcg_var_name = stringify(tcg),                                        \
        .tcg_var_base_address = tcg,                                           \
        .cpu_type_name = stringify(S),                                         \
        .cpu_var_names = names,                                                \
        .cpu_var_base_offset = offsetof(S, array[0].reg),                      \
        .cpu_var_stride = STRUCT_SIZEOF_FIELD(S, array[0]),                    \
        .number_of_elements = CHECKED_ARRAY_SIZE(S, tcg, array),               \
        .type = STRUCT_TYPEOF_FIELD(S, array[0].reg)                           \
    }

void tcg_init_cpu_mappings(const cpu_tcg_mapping *mappings, size_t size);

#endif /* TCG_GLOBAL_MAP_H */
