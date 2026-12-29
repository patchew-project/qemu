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

#include "ValueMapping.hpp"

#include "Error.hpp"
#include "MapDebugInfoAnalysis.hpp"
#include "MapTcgGlobalAnalysis.hpp"
#include "PseudoInst.hpp"
#include "TcgEmit.hpp"
#include "TcgType.hpp"

#include <llvm/IR/BasicBlock.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/DerivedTypes.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/Module.h>

using namespace llvm;

//
// Functions for mapping an LLVM Value to a TcgV
//

// Prints a C representation of a ConstantInt
static void printConstantInt(raw_ostream &OS, const ConstantInt *C) {
    SmallString<20> ResultStr;
    auto *Int = cast<ConstantInt>(C);
    const APInt Value = Int->getUniqueInteger();
    const unsigned BitWidth = Int->getBitWidth();
    if (BitWidth == 1) {
        // Emit i1 as bool.
        OS << ((Value.getBoolValue()) ? "true" : "false");
    } else if (BitWidth == 8 or BitWidth == 16) {
        // Emit i8 and i16 as unsigned constants to avoid accidental sign
        // extensions due to C integer promotion rules.
        Value.toString(ResultStr, 10, false);
        OS << ResultStr;
    } else if (BitWidth == 64 and !Int->isNegative() and Int->uge(0xefff)) {
        // Emit non-negative i64 (minimum value is a heuristic) as hex-formatted
        // integers, these often occur in vector expressions and are easier to
        // read.
        Value.toString(ResultStr, 16, false, true);
        OS << ResultStr;
    } else {
        // Emit i32 and i64 as signed integers.
        const char *SuffixStr = "";
        if (Value.ugt(UINT32_MAX) or C->getBitWidth() == 64) {
            SuffixStr = (Int->isZero() or Int->isNegative()) ? "ll" : "ull";
        }
        bool IsMax =
            (Int->isNegative()) ? Value.isMaxSignedValue() : Value.isMaxValue();
        bool IsMin = Int->isNegative() and Value.isMinSignedValue();
        unsigned Bitwidth = Value.getBitWidth();
        if (IsMax) {
            OS << "INT" << Bitwidth << "_MAX";
        } else if (IsMin) {
            OS << "INT" << Bitwidth << "_MIN";
        } else {
            Value.toString(ResultStr, 10, Value.isNegative(), true);
            OS << ResultStr << SuffixStr;
        }
    }
}

static Expected<TcgV> mapIntegerConstant(StringBuilder &SB,
                                         TempAllocationData &TAD,
                                         const ConstantInt *V) {
    auto Size = ValueSize::fromLlvmType(cast<IntegerType>(V->getType()));
    if (!Size) {
        return Size.takeError();
    }
    auto Tcg = TcgV::makeTemp(*Size, IrImmediate);
    StringStream SS(SB);
    // Negative literals are of type `int`, cast to zero-extend narrow ones.
    const int BitWidth = Tcg.llvmBitWidth();
    if ((BitWidth == 8 or BitWidth == 16) and V->isNegative()) {
        SS << "(uint" << BitWidth << "_t) ";
    }
    printConstantInt(SS, V);
    Tcg.Name = SS.ref();
    return TAD.map(V, Tcg);
}

static Expected<TcgV> mapVectorConstant(StringBuilder &SB,
                                        TempAllocationData &TAD, const Value *V,
                                        VectorType *VecTy) {
    auto *Const = dyn_cast<Constant>(V);
    if (!Const) {
        return mkError("Non-constant vector");
    }

    auto Size = VectorSize::fromLlvmType(VecTy);
    if (!Size) {
        return Size.takeError();
    }
    auto Tcg = TcgV::makeVector(*Size);

    // At this point, splatted vectors should have been converted to calls to
    // @VecSplat, to more closely match TCG and benefit from future variable
    // assignments.
    assert(!Const->getSplatValue());

    // Map constant elements of vector where elements differ
    //   <32 x i32> <i32 1, i32 2, ..., i32 16>
    StringStream SS(SB);
    SS << "{";
    for (unsigned I = 0; I < Size->ElementCount; ++I) {
        ConstantInt *C = cast<ConstantInt>(Const->getAggregateElement(I));
        printConstantInt(SS, C);
        if (I + 1 < Size->ElementCount) {
            SS << ", ";
        }
    }
    SS << "}";
    Tcg.Name = SS.ref();
    Tcg.Flags |= ConstantExpression;

    return TAD.map(V, Tcg);
}

// Given a LLVM value, assigns a TcgV by type (integer, pointer, vector).  If
// the given value has already been mapped to a TcgV, return it.
static Expected<TcgV> mapConstant(StringBuilder &SB, TempAllocationData &TAD,
                                  const Value *V) {
    // Return previously mapped value
    auto It = TAD.Map.find(V);
    if (It != TAD.Map.end()) {
        return It->second;
    }

    Type *Ty = V->getType();
    if (auto *ConstInt = dyn_cast<ConstantInt>(V)) {
        return mapIntegerConstant(SB, TAD, ConstInt);
    } else if (isa<VectorType>(Ty)) {
        return mapVectorConstant(SB, TAD, V, cast<VectorType>(Ty));
    }

    return mkError("Unable to map value ", V);
}

// Iterate forward over the linearized blocks `Blocks` and propagate/construct
// constant expressions of instructions known at translation time.
Error propagateConstantExpressions(const LinearBlocks &Blocks,
                                   const AnnotationMapTy &AnnotationMap,
                                   const DebugInfoMapTy &DebugInfo,
                                   const TcgGlobalMapTy &TcgGlobals,
                                   TempAllocationData &TAD, CEmitter &CE) {
    SmallVector<Value *, 16> Worklist;
    for (BasicBlock *BB : Blocks) {
        for (Instruction &I : *BB) {
            // `switch` needs some special attention, with LLVM 22 case values
            // are no longer stored as operands, so the operand mapping below
            // fails.
            if (auto *Switch = dyn_cast<SwitchInst>(&I)) {
                for (auto &Case : Switch->cases()) {
                    Expected<TcgV> T =
                        mapConstant(CE.strings(), TAD, Case.getCaseValue());
                    // Try and map all operands irregardless of earlier
                    // failures.
                    (void)T;
                }
                continue;
            }

            // Skip all instructions for which all operands have not been
            // mapped, at this point we're only mapping constant expressions, so
            // this is equivalent to all operands being constant expressions.
            bool SkipInstruction = false;
            SmallVector<TcgV, 4> Ops;
            for (Value *V : getOperands(&I)) {
                // Try and map `V` as a constant, or return previously mapped
                // value. At this point any previously mapped value must be an
                // argument to the function.
                Expected<TcgV> T = mapConstant(CE.strings(), TAD, V);
                if (!T or T->Kind == IrValue or T->Kind == IrPtr) {
                    // Do not break out here, we still need to map all operands,
                    // consider
                    //
                    //   call @func(i32 %nonconst, i32 0).
                    SkipInstruction = true;
                    continue;
                }
                Ops.push_back(*T);
            }
            if (SkipInstruction) {
                continue;
            }

            switch (I.getOpcode()) {
            case Instruction::SExt:
            case Instruction::ZExt: {
                auto *IntTy = dyn_cast<IntegerType>(I.getType());
                if (!IntTy) {
                    continue;
                }
                auto Size = ValueSize::fromLlvmType(IntTy);
                if (!Size) {
                    return Size.takeError();
                }
                Signedness S =
                    (I.getOpcode() == Instruction::SExt) ? Signed : Unsigned;
                TAD.Map[&I] = CE.extend(S, Ops[0], *Size);
            } break;
            case Instruction::Trunc: {
                auto Trunc = cast<TruncInst>(&I);
                auto *IntTy = dyn_cast<IntegerType>(Trunc->getDestTy());
                if (!IntTy) {
                    continue;
                }
                auto Size = ValueSize::fromLlvmType(IntTy);
                if (!Size) {
                    return Size.takeError();
                }
                TAD.Map[&I] = CE.trunc(Ops[0], *Size);
            } break;
            case Instruction::Add:
            case Instruction::And:
            case Instruction::AShr:
            case Instruction::LShr:
            case Instruction::Mul:
            case Instruction::UDiv:
            case Instruction::SDiv:
            case Instruction::Or:
            case Instruction::Shl:
            case Instruction::Sub:
            case Instruction::Xor: {
                auto Bin = cast<BinaryOperator>(&I);
                if (!isa<IntegerType>(Bin->getType())) {
                    continue;
                }
                assert(Ops[0].Kind == Ops[1].Kind);
                TAD.Map[&I] = CE.binop(Bin->getOpcode(), Ops[0], Ops[1]);
            } break;
            case Instruction::ICmp: {
                auto *ICmp = cast<ICmpInst>(&I);
                assert(Ops[0].Kind == Ops[1].Kind);
                TAD.Map[&I] = CE.compare(ICmp->getPredicate(), Ops[0], Ops[1]);
            } break;
            case Instruction::Call: {
                auto *Call = cast<CallInst>(&I);

                // Rule out calls which are marked as returning integer
                // immediates first, then handle specific pseudo instructions.

                Type *RetTy = Call->getType();

                if (auto IntTy = dyn_cast<IntegerType>(RetTy)) {
                    auto It = AnnotationMap.find(Call->getCalledFunction());
                    if (It != AnnotationMap.end() and
                        It->second.isSet(
                            FunctionAnnotation::ReturnsImmediate)) {
                        auto Size = ValueSize::fromLlvmType(IntTy);
                        if (!Size) {
                            return Size.takeError();
                        }
                        auto Tcg = TcgV::makeTemp(*Size, IrImmediate);
                        Tcg.Name = DebugInfo.getVarName(Call);
                        Tcg.Kind = IrImmediate;
                        TAD.Map[Call] = Tcg;
                        continue;
                    }
                }

                switch (PseudoInst::fromCall(Call)) {
                case PseudoInst::IdentityMap: {
                    TcgV Tcg = Ops[0];
                    if (auto *IntTy = dyn_cast<IntegerType>(RetTy)) {
                        auto Size = ValueSize::fromLlvmType(IntTy);
                        if (!Size) {
                            return Size.takeError();
                        }
                        assert(Tcg.Kind == IrImmediate);
                        Tcg.Size.Val = *Size;
                        TAD.Map[&I] = Tcg;
                        continue;
                    } else if (auto *VecTy = dyn_cast<VectorType>(RetTy)) {
                        auto Size = VectorSize::fromLlvmType(VecTy);
                        if (!Size) {
                            return Size.takeError();
                        }
                        Tcg.Kind = IrPtrToVector;
                        Tcg.Size.Vec = *Size;
                    } else {
                        abort();
                    }
                    Tcg.Flags |= ConstantExpression;
                    TAD.Map[&I] = Tcg;
                } break;
                case PseudoInst::PtrAdd: {
                    TAD.Map[&I] = CE.ptrAdd(Ops[0], Ops[1]);
                } break;
                case PseudoInst::Movcond: {
                    auto LlvmPred = static_cast<ICmpInst::Predicate>(
                        cast<ConstantInt>(Call->getOperand(0))->getZExtValue());
                    const TcgV Cond = CE.compare(LlvmPred, Ops[1], Ops[2]);
                    TAD.Map[&I] = CE.ternary(Cond, Ops[3], Ops[4]);
                } break;
                case PseudoInst::AccessGlobalArray: {
                    const uint64_t TypeIndex =
                        cast<ConstantInt>(Call->getArgOperand(0))
                            ->getZExtValue();
                    const uint64_t Offset =
                        cast<ConstantInt>(Call->getArgOperand(1))
                            ->getZExtValue();
                    assert(TypeIndex < TcgGlobals.size());
                    auto It = TcgGlobals[TypeIndex].find(Offset);
                    assert(It != TcgGlobals[TypeIndex].end());
                    if (Ops[2].Kind != IrImmediate) {
                        return mkError(
                            "Global array access with non-immediate index");
                    }
                    TAD.Map[&I] = CE.globalArrayAccess(It->second, Ops[2]);
                } break;
                case PseudoInst::AccessGlobalValue: {
                    const uint64_t TypeIndex =
                        cast<ConstantInt>(Call->getArgOperand(0))
                            ->getZExtValue();
                    const uint64_t Offset =
                        cast<ConstantInt>(Call->getArgOperand(1))
                            ->getZExtValue();
                    assert(TypeIndex < TcgGlobals.size());
                    auto It = TcgGlobals[TypeIndex].find(Offset);
                    assert(It != TcgGlobals[TypeIndex].end());
                    TAD.Map[&I] = CE.globalAccess(It->second);
                } break;
                default:
                    continue;
                }
            } break;
            default:
                continue;
            }
        }
    }
    return Error::success();
}
