// Default "invalid" instruction, keep at top.  Encoutering it in code always
// indicate an error.
PSEUDO_INST_DEF(Invalid,            ArgVoid, PSEUDO_INST_ARGVEC())
// Identity map, indicates that the source and destination LLVM values should
// be mapped to the same value in the emitted TCG code.  Effectively a nop that
// retains LLVM type information in the module.
PSEUDO_INST_DEF(IdentityMap,        ArgAny, PSEUDO_INST_ARGVEC(ArgAny))
// Pointer arithmetic, models addition between a pointer and an offset.  Used
// to replace LLVM's getelementptr expressions that could be folded to a single
// pointer and offset that makes sense in TCG, either as a C or TCG addition.
PSEUDO_INST_DEF(PtrAdd,             ArgPtr, PSEUDO_INST_ARGVEC(ArgPtr, ArgInt))
// Global accesses, models an access to a TCG global that's mapped to a an
// offset in a struct, requires --tcg-global-mappings to specify an array
// of mappings.
PSEUDO_INST_DEF(AccessGlobalArray,  ArgInt, PSEUDO_INST_ARGVEC(ArgInt, ArgInt, ArgInt))
PSEUDO_INST_DEF(AccessGlobalValue,  ArgInt, PSEUDO_INST_ARGVEC(ArgInt, ArgInt))
// Guest memory operations
//                                                      vaddr,  value   sign    size    endian  align
PSEUDO_INST_DEF(GuestLoad,  ArgInt,  PSEUDO_INST_ARGVEC(ArgInt,         ArgInt, ArgInt, ArgInt, ArgInt))
PSEUDO_INST_DEF(GuestStore, ArgVoid, PSEUDO_INST_ARGVEC(ArgInt, ArgInt,         ArgInt, ArgInt, ArgInt))
// Bitfield operations, corresponds to QEMU's [s]extract{32,64}() and
// deposit{32,64}() from "qemu/bitops.h".  Kept as calls through
// optimization so they can be mapped to the TCG equivalents.
//                                                      value   start   length  fieldval
PSEUDO_INST_DEF(Extract,    ArgInt,  PSEUDO_INST_ARGVEC(ArgInt, ArgInt, ArgInt))
PSEUDO_INST_DEF(SExtract,   ArgInt,  PSEUDO_INST_ARGVEC(ArgInt, ArgInt, ArgInt))
PSEUDO_INST_DEF(Deposit,    ArgInt,  PSEUDO_INST_ARGVEC(ArgInt, ArgInt, ArgInt, ArgInt))
// Conditional branch, corresponds to a LLVM icmp and conditional br,
// avoids having to pattern match in the backend and gives inspectable
// pre-TCG LLVM IR.  Operands are the predicate, the compared values, and the
// true and false blocks.
PSEUDO_INST_DEF(Brcond,             ArgVoid, PSEUDO_INST_ARGVEC(ArgInt, ArgInt, ArgInt, ArgLabel, ArgLabel))
// Conditional move, corresponds to a LLVM icmp and select.
PSEUDO_INST_DEF(Movcond,            ArgInt, PSEUDO_INST_ARGVEC(ArgInt, ArgInt, ArgInt, ArgInt, ArgInt))
// Represents an instruction raising an exception.
PSEUDO_INST_DEF(Exception,          ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgInt))
// Vector creation ops
PSEUDO_INST_DEF(VecSplat,           ArgVec, PSEUDO_INST_ARGVEC(ArgInt))
PSEUDO_INST_DEF(VecConstant,        ArgVec, PSEUDO_INST_ARGVEC(ArgVec))
// Vector compare and bitselect, needed because a <MxiN> LLVM vector compares
// return <Mxi1>, whereas TCG expects a <MxiN> vector.  The below operations
// implement `select`, `icmp` for operand-sized vectors.
PSEUDO_INST_DEF(VecWideCondBitsel,    ArgVec, PSEUDO_INST_ARGVEC(ArgVec, ArgVec, ArgVec))
PSEUDO_INST_DEF(VecCompare,           ArgVec, PSEUDO_INST_ARGVEC(ArgInt, ArgVec, ArgVec))
// Vector unary ops
PSEUDO_INST_DEF(VecNot,             ArgVec, PSEUDO_INST_ARGVEC(ArgVec))
// Vector scalar binary ops representing an elementwise addition with a scalar.
PSEUDO_INST_DEF(VecAddScalar,       ArgVec, PSEUDO_INST_ARGVEC(ArgVec, ArgInt))
PSEUDO_INST_DEF(VecSubScalar,       ArgVec, PSEUDO_INST_ARGVEC(ArgVec, ArgInt))
PSEUDO_INST_DEF(VecMulScalar,       ArgVec, PSEUDO_INST_ARGVEC(ArgVec, ArgInt))
PSEUDO_INST_DEF(VecXorScalar,       ArgVec, PSEUDO_INST_ARGVEC(ArgVec, ArgInt))
PSEUDO_INST_DEF(VecOrScalar,        ArgVec, PSEUDO_INST_ARGVEC(ArgVec, ArgInt))
PSEUDO_INST_DEF(VecAndScalar,       ArgVec, PSEUDO_INST_ARGVEC(ArgVec, ArgInt))
PSEUDO_INST_DEF(VecShlScalar,       ArgVec, PSEUDO_INST_ARGVEC(ArgVec, ArgInt))
PSEUDO_INST_DEF(VecLShrScalar,      ArgVec, PSEUDO_INST_ARGVEC(ArgVec, ArgInt))
PSEUDO_INST_DEF(VecAShrScalar,      ArgVec, PSEUDO_INST_ARGVEC(ArgVec, ArgInt))
// Below is a set of vector operation which takes a destination vector as an
// opaque pointer, these are required to produce correct LLVM IR for helpers
// taking pointer arguments which need to be emitted as vectors.  Representing
// these operations separately makes the final IR more inspectable.
//
// Vector creation op that stores to pointer
// Takes the size of the destination in bytes as the last argument, as it can't
// be inferred from the destination pointer.
PSEUDO_INST_DEF(VecSplatStore,      ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgInt, ArgInt))
// Vector unary ops that stores to pointer
PSEUDO_INST_DEF(VecNotStore,        ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec))
PSEUDO_INST_DEF(VecAbsStore,        ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec))
PSEUDO_INST_DEF(VecCtlzStore,       ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec))
PSEUDO_INST_DEF(VecCttzStore,       ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec))
PSEUDO_INST_DEF(VecCtpopStore,      ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec))
// Vector binary ops that stores to pointer
PSEUDO_INST_DEF(VecAddStore,        ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgVec))
PSEUDO_INST_DEF(VecSubStore,        ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgVec))
PSEUDO_INST_DEF(VecMulStore,        ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgVec))
PSEUDO_INST_DEF(VecXorStore,        ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgVec))
PSEUDO_INST_DEF(VecOrStore,         ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgVec))
PSEUDO_INST_DEF(VecAndStore,        ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgVec))
PSEUDO_INST_DEF(VecShlStore,        ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgVec))
PSEUDO_INST_DEF(VecLShrStore,       ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgVec))
PSEUDO_INST_DEF(VecAShrStore,       ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgVec))
PSEUDO_INST_DEF(VecAddScalarStore,  ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgInt))
PSEUDO_INST_DEF(VecSubScalarStore,  ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgInt))
PSEUDO_INST_DEF(VecMulScalarStore,  ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgInt))
PSEUDO_INST_DEF(VecXorScalarStore,  ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgInt))
PSEUDO_INST_DEF(VecOrScalarStore,   ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgInt))
PSEUDO_INST_DEF(VecAndScalarStore,  ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgInt))
PSEUDO_INST_DEF(VecShlScalarStore,  ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgInt))
PSEUDO_INST_DEF(VecLShrScalarStore, ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgInt))
PSEUDO_INST_DEF(VecAShrScalarStore, ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgInt))
PSEUDO_INST_DEF(VecTruncStore,        ArgVoid, PSEUDO_INST_ARGVEC(ArgInt, ArgPtr, ArgVec))
PSEUDO_INST_DEF(VecZExtStore,         ArgVoid, PSEUDO_INST_ARGVEC(ArgInt, ArgPtr, ArgVec))
PSEUDO_INST_DEF(VecSExtStore,         ArgVoid, PSEUDO_INST_ARGVEC(ArgInt, ArgPtr, ArgVec))
PSEUDO_INST_DEF(VecSignedSatAddStore, ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgVec))
PSEUDO_INST_DEF(VecSignedSatSubStore, ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgVec))
PSEUDO_INST_DEF(VecSignedMaxStore,    ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgVec))
PSEUDO_INST_DEF(VecUnsignedMaxStore,  ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgVec))
PSEUDO_INST_DEF(VecSignedMinStore,    ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgVec))
PSEUDO_INST_DEF(VecUnsignedMinStore,  ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgVec))
// Vector compare and select ops that store to pointers
PSEUDO_INST_DEF(VecFunnelShrStore,    ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgVec, ArgVec))
PSEUDO_INST_DEF(VecWideCondBitselStore,    ArgVoid, PSEUDO_INST_ARGVEC(ArgPtr, ArgVec, ArgVec, ArgVec))
