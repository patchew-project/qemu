//
//  Copyright(c) 2026 rev.ng Labs Srl. All Rights Reserved.
//
//  This program is free software; you can redistribute it and/or modify
//  it under the terms of the GNU General Public License as published by
//  the Free Software Foundation; either version 2 of the License, or
//  (at your option) any later version.
//
//  This program is distributed in the hope that it will be useful,
//  but WITHOUT ANY WARRANTY; without even the implied warranty of
//  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
//  GNU General Public License for more details.
//
//  You should have received a copy of the GNU General Public License
//  along with this program; if not, see <http://www.gnu.org/licenses/>.
//

#pragma once

#include "StringBuilder.hpp"
#include "TcgType.hpp"

#include <llvm/ADT/StringRef.h>
#include <llvm/ADT/Twine.h>
#include <llvm/IR/InstrTypes.h> // for CmpInst::Predicate
#include <llvm/IR/Instruction.h>
#include <llvm/IR/Value.h>
#include <llvm/Support/raw_ostream.h>

using llvm::CmpInst;
using llvm::Instruction;
using llvm::raw_ostream;
using llvm::SmallVector;
using llvm::StringRef;
using llvm::Twine;
using llvm::Type;
using llvm::Value;

class CEmitter;

struct VectorLayout;

// Components of a TCG `MemOp`, printed as e.g. `MO_32 | MO_LE | MO_SIGN`.
struct MemOp {
    uint8_t Size;
    uint8_t Endianness;
    uint8_t Sign;
    uint8_t Align = 0;
};

enum Signedness { Unknown, Signed, Unsigned };

class TcgEmitter {
    raw_ostream &Out;
    CEmitter &C;
    StringBuilder &SB;
    size_t AllocatedVectorMemory = 0;
    size_t NumVectorInstructions = 0;
    bool EmittedVectorMem = false;

    const TcgV mmuindex();

    // Print a list of comma-separated `TcgV`s.
    void printArgList(raw_ostream &OS, llvm::ArrayRef<TcgV> Args);

    void genVecCall(const Twine &Name, llvm::ArrayRef<TcgV> Args,
                    const VectorSize OpSize, const VectorSize MaxSize);
    void genVecSizeChange(StringRef Name, uint8_t DstElementBits,
                          const TcgV &Dst, const TcgV &Src);

  public:
    bool NeedVectorSizeChangeOps = false;
    bool NeedDisasContext = false;

    TcgEmitter(raw_ostream &Out, CEmitter &C, StringBuilder &SB)
        : Out(Out), C(C), SB(SB) {}

    size_t allocatedVectorMemory() const { return AllocatedVectorMemory; }
    size_t numVectorInstructions() const { return NumVectorInstructions; }

    TcgV getDisasContext() {
        NeedDisasContext = true;
        return TcgV::makeConstantExpression("ctx", {}, IrPtr);
    }

    // String representation of types
    StringRef getType(const TcgV &Value);

    // Returns the C call expression `Name(Args...)` as a string.
    StringRef callTcgStr(const Twine &Name, llvm::ArrayRef<TcgV> Args) {
        StringStream SS(SB);
        SS << Name << "(";
        printArgList(SS, Args);
        SS << ")";
        return SS.ref();
    }

    // Emits a call expression `Name(Args...)` to the output stream.
    void emitCall(const Twine &S, llvm::ArrayRef<TcgV> Args) {
        Out << S << '(';
        printArgList(Out, Args);
        Out << ")";
    }

    // Emits a call statement `Name(Args...);` to the output stream.
    void emitCallStatement(const Twine &S, llvm::ArrayRef<TcgV> Args) {
        emitCall(S, Args);
        Out << ";\n";
    }

    // Emits a TCG call statement `[Name]i_i[Size](Args...);` to the output
    // stream.
    void emitCallTcgStatement(const Twine &S, TcgKind Kind, int Size,
                              llvm::ArrayRef<TcgV> Args) {
        for (auto &Arg : Args) {
            assert(Arg.Kind != IrValue or Arg.tcgBitWidth() == Size);
        }
        const char *ImmStr = (Kind == IrImmediate) ? "i" : "";
        Out << S << ImmStr << "_i" << Size << '(';
        printArgList(Out, Args);
        Out << ");\n";
    }

    void genCallHelper(const Twine &Helper, llvm::ArrayRef<TcgV> Args) {
        emitCallStatement("gen_helper_" + Helper, Args);
    }

    void defineNewTemp(const TcgV &Tcg);
    void defineExpression(const TcgV &Tcg, const StringRef Rhs);

    // `TcgV`s may hold values of smaller LLVM sizes, to correctly emit narrow
    // signed operations (less than 32-bit in size) we need to sign extend.
    // Returns a LLVM to TCG sized sign extended `TcgV`, or `V` directly if sign
    // extension is not needed.
    TcgV signExtendToTcgSize(const TcgV &V);

    // The below `gen*()` functions map pretty directly to their `tcg_gen_*()`
    // counterparts in QEMU, thereby the naming.  All calls are emitted to the
    // output stream.

    // Branching.
    void genSetLabel(const TcgV &L);
    void genBr(const TcgV &L);
    void genBrcond(const CmpInst::Predicate &Pred, const TcgV &Lhs,
                   const TcgV &Rhs, const TcgV &Label);

    // Scalar extension, truncation, and bit ops.
    void genExts(const TcgV &Dst, const TcgV &Src);
    void genExtI32I64(const TcgV &Dst, const TcgV &Src);
    void genExtrlI64I32(const TcgV &Dst, const TcgV &Src);
    void genExtuI32I64(const TcgV &Dst, const TcgV &Src);
    void genExtrhI64I32(const TcgV &Dst, const TcgV &Src);
    void genExtract(Signedness S, const TcgV &Dst, const TcgV &Src,
                    const TcgV &Offset, const TcgV &Length);
    void genExtract(Signedness S, const TcgV &Dst, const TcgV &Src,
                    size_t Offset, size_t Length);
    void genDeposit(const TcgV &Dst, const TcgV &Into, const TcgV &From,
                    const TcgV &Offset, const TcgV &Length);

    // Type conversion ops.
    void genPtrToValue(const TcgV &Dst, const TcgV &Src);
    void genValueToPtr(const TcgV &Dst, const TcgV &Src);

    // Scalar mov ops.
    void genConcat(const TcgV &Dst, const TcgV &Src0, const TcgV &Src1);
    void genMov(const TcgV &Dst, const TcgV &Src);
    void genMovPtr(const TcgV &Dst, const TcgV &Src);

    // Scalar conditional ops.
    void genSetcond(const CmpInst::Predicate &Pred, const TcgV &Dst,
                    const TcgV &Lhs, const TcgV &Rhs);
    void genMovcond(const CmpInst::Predicate &Pred, const TcgV &Dst,
                    const TcgV &Lhs, const TcgV &Rhs, const TcgV &True,
                    const TcgV &False);

    // Scalar binary ops.
    void genAddPtr(const TcgV &Dst, const TcgV &Ptr, const TcgV &Offset);
    void genBinOp(const TcgV &Dst, const Instruction::BinaryOps Opcode,
                  const TcgV &Lhs, const TcgV &Rhs);
    void genUnsignedSatSub(const TcgV &Dst, const TcgV &Lhs, const TcgV &Rhs);
    void genFunnelShl(const TcgV &Dst, const TcgV &Hi, const TcgV &Lo,
                      const TcgV &Shift);

    // Memory ops.
    void genGuestLoad(const TcgV &Dst, const TcgV &Ptr, MemOp MO);
    void genGuestStore(const TcgV &Ptr, const TcgV &Src, MemOp MO);
    void genHostLoad(const TcgV &Dst, const TcgV &Ptr, const TcgV &Offset);
    void genHostLoadFromVec(const TcgV &Dst, const TcgV &Vec);
    void genHostStore(const TcgV &Ptr, const TcgV &Src, const TcgV &Offset);
    void genHostStoreToVec(const TcgV &Vec, const TcgV &Src);

    // Scalar bit ops.
    void genBitreverse(const TcgV &Dst, const TcgV &Src);
    void genCountLeadingZeros(const TcgV &Dst, const TcgV &Src);
    void genCountTrailingZeros(const TcgV &Dst, const TcgV &Src);
    void genCountOnes(const TcgV &Dst, const TcgV &Src);
    void genByteswap(const TcgV &Dst, const TcgV &Src);

    // Vector or scalar unary ops.
    void genAbs(const TcgV &Dst, const TcgV &Src);

    // Vector or scalar binary ops.
    void genVecOrScalarBinOp(StringRef Op, const TcgV &Dst, const TcgV &Lhs,
                             const TcgV &Rhs);
    void genSignedMax(const TcgV &Dst, const TcgV &Lhs, const TcgV &Rhs);
    void genUnsignedMax(const TcgV &Dst, const TcgV &Lhs, const TcgV &Rhs);
    void genSignedMin(const TcgV &Dst, const TcgV &Lhs, const TcgV &Rhs);
    void genUnsignedMin(const TcgV &Dst, const TcgV &Lhs, const TcgV &Rhs);

    // Vector binary ops.
    void genVecBinOp(const Instruction::BinaryOps Opcode, const TcgV &Dst,
                     const TcgV &Lhs, const TcgV &Rhs);
    void genVecSignedSatAdd(const TcgV &Dst, const TcgV &Lhs, const TcgV &Rhs);
    void genVecSignedSatSub(const TcgV &Dst, const TcgV &Lhs, const TcgV &Rhs);
    void genVecUnsignedSatSub(const TcgV &Dst, const TcgV &Lhs,
                              const TcgV &Rhs);
    void genVecMemcpy(const TcgV &Dst, const TcgV &Src, const TcgV &Size);
    void genVecMemset(const TcgV &Dst, const TcgV &Src, const TcgV &Size);

    // Vector unary ops.
    void genVecNot(const TcgV &Dst, const TcgV &Src);
    void genVecSplat(const TcgV &Dst, const TcgV &Src);
    // `Vec` is clobbered.
    void genVecReduce(const Instruction::BinaryOps Opcode, const TcgV &Dst,
                      const TcgV &Vec);
    void genVecArrSplat(const TcgV &Dst, const TcgV &Src);

    // Vector conditional ops.
    void genVecBitsel(const TcgV &Dst, const TcgV &Cond, const TcgV &Lhs,
                      const TcgV &Rhs);
    void genVecCmp(const TcgV &Dst, const CmpInst::Predicate &Pred,
                   const TcgV &Lhs, const TcgV &Rhs);

    // Vector element size-changing ops.
    void genVecTrunc(uint8_t DstElementBits, const TcgV &Dst, const TcgV &Src);
    void genVecSext(uint8_t DstElementBits, const TcgV &Dst, const TcgV &Src);
    void genVecZext(uint8_t DstElementBits, const TcgV &Dst, const TcgV &Src);
};

// Forward declare.
struct TcgGlobal;

// Produces C expressions in string form, all strings are owned by the
// `StringBuilder`.
class CEmitter {
    StringBuilder &SB;

  public:
    CEmitter(StringBuilder &SB) : SB(SB) {}

    StringBuilder &strings() { return SB; }

    // Convert `IrImmediate`s to `IrValue`s via `tcg_constant_i*()`.
    TcgV materialize(const TcgV &V);

    TcgV globalArrayAccess(const TcgGlobal &Global, const TcgV &Index);
    TcgV globalAccess(const TcgGlobal &Global);
    TcgV vectorBasePtr(const TcgV &Vec);
    TcgV vectorOffset(const TcgV &Vec);
    TcgV ptrAdd(const TcgV &Ptr, const TcgV &Offset);
    TcgV ternary(const TcgV &Cond, const TcgV &True, const TcgV &False);
    TcgV deref(const TcgV &Ptr, ValueSize Size);
    TcgV compare(const CmpInst::Predicate &Pred, const TcgV &Lhs,
                 const TcgV &Rhs);
    TcgV extend(Signedness S, const TcgV &V, ValueSize Size);
    TcgV trunc(const TcgV &V, ValueSize Size);
    TcgV binop(Instruction::BinaryOps Opcode, const TcgV &Lhs, const TcgV &Rhs);
};

// The below function deal with a lot of code generation that we expect to be
// present in the output.

// Emits `VectorMem` struct definition along with allocation funcs needed for
// producing vector temporaries.
void emitVectorMem(raw_ostream &Out, StringRef TempVectorBlock);
// Emit `gen_vec_zext*()` and friends for performing vector size changing
// operations, taking target vector layout into account.
void emitVectorSizeChangeOps(raw_ostream &OutSource, raw_ostream &OutHeader,
                             const VectorLayout &VL);
// Emits `gen_helper_*()` definition for helpers that failed to translate.
void emitHelperGen(raw_ostream &Out, StringRef Name, Type *ReturnTy,
                   llvm::ArrayRef<Type *> ArgTys);
// Emit `emit_*()` declaration for functions that successfully translate.
StringRef translatedDeclaration(TcgEmitter &TE, StringBuilder &SB,
                                StringRef Name, llvm::ArrayRef<TcgV> Args,
                                bool NeedDisasContext);
// Emit `emit_*()` definitions for functions that successfully translate.
StringRef translatedDefinition(StringBuilder &SB, llvm::Function *F,
                               StringRef Declaration, StringRef Body);
// Emit `gen_helper_*()` definitions for functions that successfully translate.
StringRef translatedHelperCall(TcgEmitter &TE, CEmitter &C, StringBuilder &SB,
                               StringRef Name, llvm::ArrayRef<TcgV> Args);
