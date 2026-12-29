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
#include "HelperName.hpp"
#include "MapAnnotationAnalysis.hpp"
#include "PseudoInst.hpp"
#include "TcgEmit.hpp"
#include "TcgType.hpp"
#include "ValueMapping.hpp"

#include <llvm/ADT/PostOrderIterator.h>
#include <llvm/ADT/STLExtras.h>
#include <llvm/ADT/SmallBitVector.h>
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/ADT/StringRef.h>
#include <llvm/ADT/StringSet.h>
#include <llvm/Analysis/CallGraph.h>
#include <llvm/IR/BasicBlock.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/DerivedTypes.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/GlobalValue.h>
#include <llvm/IR/GlobalVariable.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/Intrinsics.h>
#include <llvm/IR/Module.h>
#include <llvm/Support/Debug.h>
#include <llvm/Support/FormatVariadic.h>
#include <llvm/Support/raw_ostream.h>

#include <optional>

#define DEBUG_TYPE "map-tcg-ops"

//
// Map TCG Operations
//
// Forward pass over the IR, emitting expressions to TCG using the provided
// `TempAllocationData` value mapping.
//

using namespace llvm;

// Wrapper class around a TcgV to cast it to/from 32-/64-bit
class TcgSizeAdapter {
    TcgEmitter &TE;
    const TcgV Orig;
    TcgV Adapted;

  public:
    TcgSizeAdapter(TcgEmitter &TE, const TcgV Orig) : TE(TE), Orig(Orig) {}

    const TcgV get(ValueSize Size) {
        const ValueSize OrigSize = Orig.intSize();
        if (Orig.Kind == IrImmediate or
            (OrigSize.TcgBitWidth == Size.TcgBitWidth)) {
            return Orig;
        } else if (Adapted.Kind == IrInvalid) {
            initAdapted(Size.TcgBitWidth);
        }
        return Adapted;
    }

  private:
    void initAdapted(AllowedTcgSize Size) {
        assert(Adapted.Kind == IrInvalid);
        const ValueSize OrigSize = Orig.intSize();
        assert(OrigSize.TcgBitWidth != Size);
        Adapted = TcgV::makeTemp({Size, OrigSize.LlvmBitWidth}, Orig.Kind);
        TE.defineNewTemp(Adapted);
        if (Size == 32) {
            TE.genExtrlI64I32(Adapted, Orig);
        } else {
            TE.genExtuI32I64(Adapted, Orig);
        }
    }
};

class Mapper {
    TcgEmitter &TE;
    const TempAllocationData &TAD;

    llvm::DenseMap<const BasicBlock *, TcgV> Labels;
    // Keep track of whether a TcgV has been defined already, or not.  Using the
    // fact that `TcgV::Id` is sequential star
    SmallBitVector HasBeenDefined;
    // Tracks next block so we can determine if branches should fall through or
    // not.
    const BasicBlock *Next = nullptr;

  public:
    Mapper(TcgEmitter &TE, const TempAllocationData &TAD) : TE(TE), TAD(TAD) {
        // All values have been mapped at this point, we know we'll have at most
        // `TcgV::IdCounter` definitions since `TcgV::Id` is sequential.
        HasBeenDefined.resize(TcgV::IdCounter + 1);
    }

    bool hasBeenDefined(const TcgV &V) { return HasBeenDefined[V.Id]; }

    void define(const TcgV &V) { HasBeenDefined.set(V.Id); }

    TcgV defineLabel(const BasicBlock *BB) {
        auto It = Labels.find(BB);
        if (It != Labels.end()) {
            return It->second;
        }
        const TcgV Label = TcgV::makeLabel();
        TE.defineNewTemp(Label);
        return Labels.try_emplace(BB, Label).first->second;
    }

    std::optional<TcgV> beginBlock(const BasicBlock *BB,
                                   const BasicBlock *NextBB) {
        Next = NextBB;
        auto It = Labels.find(BB);
        if (It != Labels.end()) {
            return It->second;
        } else {
            return std::nullopt;
        }
    }

    std::optional<TcgV> defineSuccessorLabel(const BasicBlock *BB) {
        if (BB == Next) {
            return std::nullopt;
        }
        return defineLabel(BB);
    }

    bool isNextBlock(const BasicBlock *BB) const { return BB == Next; }

    const TcgV defineValue(const Value *V) {
        // `Value` should have already been mapped by previous passes.
        auto It = TAD.Map.find(V);
        assert(It != TAD.Map.end());
        const TcgV Tcg = It->second;

        assert(Tcg.Id < HasBeenDefined.size());

        if (!HasBeenDefined[Tcg.Id]) {
            const bool ShouldDef =
                !isa<Argument>(V) and
                (!TAD.hasReturnValue() or Tcg != TAD.ReturnValue) and
                Tcg.isTemp();
            if (ShouldDef) {
                HasBeenDefined.set(Tcg.Id);
                TE.defineNewTemp(Tcg);
            }
        }

        return Tcg;
    }
};

// Collapse `Vec[op]Scalar`, `Vec[op]Store`, `Vec[op]ScalarStore` binary vector
// operations to the LLVM form of `op`.
static Instruction::BinaryOps mapVecPseudoInstToOpcode(PseudoInst::ID Inst) {
    switch (Inst) {
    case PseudoInst::VecAddScalar:
    case PseudoInst::VecAddStore:
    case PseudoInst::VecAddScalarStore:
        return Instruction::Add;
    case PseudoInst::VecSubScalar:
    case PseudoInst::VecSubStore:
    case PseudoInst::VecSubScalarStore:
        return Instruction::Sub;
    case PseudoInst::VecMulScalar:
    case PseudoInst::VecMulStore:
    case PseudoInst::VecMulScalarStore:
        return Instruction::Mul;
    case PseudoInst::VecXorScalar:
    case PseudoInst::VecXorStore:
    case PseudoInst::VecXorScalarStore:
        return Instruction::Xor;
    case PseudoInst::VecOrScalar:
    case PseudoInst::VecOrStore:
    case PseudoInst::VecOrScalarStore:
        return Instruction::Or;
    case PseudoInst::VecAndScalar:
    case PseudoInst::VecAndStore:
    case PseudoInst::VecAndScalarStore:
        return Instruction::And;
    case PseudoInst::VecShlScalar:
    case PseudoInst::VecShlStore:
    case PseudoInst::VecShlScalarStore:
        return Instruction::Shl;
    case PseudoInst::VecLShrScalar:
    case PseudoInst::VecLShrStore:
    case PseudoInst::VecLShrScalarStore:
        return Instruction::LShr;
    case PseudoInst::VecAShrScalar:
    case PseudoInst::VecAShrStore:
    case PseudoInst::VecAShrScalarStore:
        return Instruction::AShr;
    default:
        abort();
    }
}

// Translate non-constant-expression pseudo-instruction calls to TCG.  Return
// `false` on calls to an unhandled pseudo instructions.
static bool translatePseudoInstCall(CEmitter &CE, TcgEmitter &TE,
                                    const CallInst *Call, PseudoInst::ID PInst,
                                    Mapper &Mapper, const TcgV &Ret,
                                    ArrayRef<TcgV> Args) {
    switch (PInst) {
    case PseudoInst::IdentityMap: {
        // Nothing to do.
    } break;
    case PseudoInst::PtrAdd: {
        assert(Args[0].Kind == IrPtr or Args[0].Kind == IrPtrToVector);
        if (Args[0].Kind == IrPtr) {
            TE.genAddPtr(Ret, Args[0], Args[1]);
        } else {
            assert(Args[1].Kind == IrValue);
            TE.genValueToPtr(Ret, Args[1]);
            TE.genAddPtr(Ret, Ret, CE.vectorBasePtr(Args[0]));
            TE.genAddPtr(Ret, Ret, CE.vectorOffset(Args[0]));
        }
    } break;
    case PseudoInst::Brcond: {
        auto Pred = static_cast<ICmpInst::Predicate>(
            cast<ConstantInt>(Call->getArgOperand(0))->getZExtValue());
        auto *True =
            cast<BlockAddress>(Call->getArgOperand(3))->getBasicBlock();
        auto *False =
            cast<BlockAddress>(Call->getArgOperand(4))->getBasicBlock();
        // If the true block is next, invert the condition to fall through
        // instead.
        if (Mapper.isNextBlock(True)) {
            std::swap(True, False);
            Pred = ICmpInst::getInversePredicate(Pred);
        }
        TE.genBrcond(Pred, Args[1], Args[2], Mapper.defineLabel(True));
        if (auto L = Mapper.defineSuccessorLabel(False)) {
            TE.genBr(*L);
        }
    } break;
    case PseudoInst::Movcond: {
        auto LlvmPred = static_cast<ICmpInst::Predicate>(
            cast<ConstantInt>(Call->getOperand(0))->getZExtValue());
        TcgV Lhs = Args[1];
        TcgV Rhs = Args[2];
        if (Lhs.Kind == IrImmediate and Rhs.Kind == IrImmediate) {
            const TcgV Cond = CE.compare(LlvmPred, Lhs, Rhs);
            TE.genMov(Ret, CE.ternary(Cond, CE.materialize(Args[3]),
                                      CE.materialize(Args[4])));
        } else {
            TE.genMovcond(LlvmPred, Ret, Lhs, Rhs, Args[3], Args[4]);
        }
    } break;
    case PseudoInst::VecSplat: {
        TE.genVecSplat(Ret, Args[0]);
    } break;
    case PseudoInst::VecSplatStore: {
        TE.genVecMemset(Args[0], Args[1], Args[2]);
    } break;
    case PseudoInst::VecConstant: {
        TE.genVecArrSplat(Ret, Args[0]);
    } break;
    case PseudoInst::VecNot: {
        TE.genVecNot(Ret, Args[0]);
    } break;
    case PseudoInst::VecNotStore: {
        TE.genVecNot(Args[0], Args[1]);
    } break;
    case PseudoInst::VecAddScalar:
    case PseudoInst::VecSubScalar:
    case PseudoInst::VecMulScalar:
    case PseudoInst::VecXorScalar:
    case PseudoInst::VecOrScalar:
    case PseudoInst::VecAndScalar:
    case PseudoInst::VecShlScalar:
    case PseudoInst::VecLShrScalar:
    case PseudoInst::VecAShrScalar: {
        auto Opcode = mapVecPseudoInstToOpcode(PInst);
        TE.genVecBinOp(Opcode, Ret, Args[0], Args[1]);
    } break;
    case PseudoInst::VecAddStore:
    case PseudoInst::VecSubStore:
    case PseudoInst::VecMulStore:
    case PseudoInst::VecXorStore:
    case PseudoInst::VecOrStore:
    case PseudoInst::VecAndStore:
    case PseudoInst::VecShlStore:
    case PseudoInst::VecLShrStore:
    case PseudoInst::VecAShrStore:
    case PseudoInst::VecAddScalarStore:
    case PseudoInst::VecSubScalarStore:
    case PseudoInst::VecMulScalarStore:
    case PseudoInst::VecXorScalarStore:
    case PseudoInst::VecOrScalarStore:
    case PseudoInst::VecAndScalarStore:
    case PseudoInst::VecShlScalarStore:
    case PseudoInst::VecLShrScalarStore:
    case PseudoInst::VecAShrScalarStore: {
        auto Opcode = mapVecPseudoInstToOpcode(PInst);
        TE.genVecBinOp(Opcode, Args[0], Args[1], Args[2]);
    } break;
    case PseudoInst::VecSignedSatAddStore: {
        TE.genVecSignedSatAdd(Args[0], Args[1], Args[2]);
    } break;
    case PseudoInst::VecSignedSatSubStore: {
        TE.genVecSignedSatSub(Args[0], Args[1], Args[2]);
    } break;
    case PseudoInst::VecAbsStore: {
        TE.genAbs(Args[0], Args[1]);
    } break;
    case PseudoInst::VecSignedMaxStore: {
        TE.genSignedMax(Args[0], Args[1], Args[2]);
    } break;
    case PseudoInst::VecUnsignedMaxStore: {
        TE.genUnsignedMax(Args[0], Args[1], Args[2]);
    } break;
    case PseudoInst::VecSignedMinStore: {
        TE.genSignedMin(Args[0], Args[1], Args[2]);
    } break;
    case PseudoInst::VecUnsignedMinStore: {
        TE.genUnsignedMin(Args[0], Args[1], Args[2]);
    } break;
    case PseudoInst::VecTruncStore: {
        uint8_t DstElementBits =
            cast<ConstantInt>(Call->getOperand(0))->getZExtValue();
        TE.genVecTrunc(DstElementBits, Args[1], Args[2]);
    } break;
    case PseudoInst::VecCompare: {
        auto LlvmPred = static_cast<ICmpInst::Predicate>(
            cast<ConstantInt>(Call->getOperand(0))->getZExtValue());
        TE.genVecCmp(Ret, LlvmPred, Args[1], Args[2]);
    } break;
    case PseudoInst::VecWideCondBitsel: {
        TE.genVecBitsel(Ret, Args[0], Args[1], Args[2]);
        break;
    } break;
    case PseudoInst::VecWideCondBitselStore: {
        TE.genVecBitsel(Args[0], Args[1], Args[2], Args[3]);
        break;
    } break;
    case PseudoInst::GuestLoad: {
        uint8_t Sign = cast<ConstantInt>(Call->getOperand(1))->getZExtValue();
        uint8_t Size = cast<ConstantInt>(Call->getOperand(2))->getZExtValue();
        uint8_t Endianness =
            cast<ConstantInt>(Call->getOperand(3))->getZExtValue();
        uint8_t Align = cast<ConstantInt>(Call->getOperand(4))->getZExtValue();
        TE.genGuestLoad(Ret, CE.materialize(Args[0]),
                        MemOp{Size, Endianness, Sign, Align});
    } break;
    case PseudoInst::Extract:
    case PseudoInst::SExtract: {
        if (Ret.Kind == IrInvalid) {
            break;
        }
        Signedness Sign = (PInst == PseudoInst::SExtract) ? Signed : Unsigned;
        TE.genExtract(Sign, Ret, Args[0], Args[1], Args[2]);
    } break;
    case PseudoInst::Deposit: {
        if (Ret.Kind == IrInvalid) {
            break;
        }
        // Args: value, start, length, fieldval
        assert(Args[1].Kind == IrImmediate and Args[2].Kind == IrImmediate);
        TE.genDeposit(Ret, Args[0], Args[1], Args[2], Args[3]);
    } break;
    case PseudoInst::GuestStore: {
        uint8_t Size = cast<ConstantInt>(Call->getOperand(2))->getZExtValue();
        uint8_t Endianness =
            cast<ConstantInt>(Call->getOperand(3))->getZExtValue();
        uint8_t Align = cast<ConstantInt>(Call->getOperand(4))->getZExtValue();
        TE.genGuestStore(Args[0], Args[1], MemOp{Size, Endianness, 0, Align});
    } break;
    case PseudoInst::Exception: {
        // Map and adapt arguments to the call
        SmallVector<TcgV, 8> IArgs;
        for (auto Arg : Args) {
            IArgs.push_back(CE.materialize(Arg));
        }
        TE.genCallHelper("raise_exception", IArgs);
    } break;
    default:
        // unmapped pseudo inst
        return false;
    }
    return true;
}

static Instruction::BinaryOps mapReductionToOpcode(Intrinsic::ID ID) {
    switch (ID) {
    case Intrinsic::vector_reduce_add:
        return Instruction::Add;
    case Intrinsic::vector_reduce_and:
        return Instruction::And;
    case Intrinsic::vector_reduce_or:
        return Instruction::Or;
    case Intrinsic::vector_reduce_xor:
        return Instruction::Xor;
    default:
        abort();
    }
}

// Translate an intrinsic `call` to TCG, return `afalse` on an unhandled or
// unsupported instrinsic.
static bool translateIntrinsicCall(TcgEmitter &TE, CEmitter &CE,
                                   const CallInst *Call, const Function *F,
                                   const TcgV &Ret, ArrayRef<TcgV> Args,
                                   Mapper &Mapper) {
    // For instrinsics that map to signed comparisons we need to ensure smaller
    // LLVM values are correctly sign extended.
    switch (F->getIntrinsicID()) {
    case Intrinsic::abs: {
        TE.genAbs(Ret, TE.signExtendToTcgSize(Args[0]));
    } break;
    case Intrinsic::smax: {
        TE.genSignedMax(Ret, TE.signExtendToTcgSize(Args[0]),
                        TE.signExtendToTcgSize(Args[1]));
    } break;
    case Intrinsic::smin: {
        TE.genSignedMin(Ret, TE.signExtendToTcgSize(Args[0]),
                        TE.signExtendToTcgSize(Args[1]));
    } break;
    case Intrinsic::umax: {
        TE.genUnsignedMax(Ret, Args[0], Args[1]);
    } break;
    case Intrinsic::umin: {
        TE.genUnsignedMin(Ret, Args[0], Args[1]);
    } break;
    case Intrinsic::sadd_sat: {
        TE.genVecSignedSatAdd(Ret, Args[0], Args[1]);
    } break;
    case Intrinsic::ssub_sat: {
        TE.genVecSignedSatSub(Ret, Args[0], Args[1]);
    } break;
    case Intrinsic::usub_sat: {
        if (Args[0].Kind == IrPtrToVector) {
            TE.genVecUnsignedSatSub(Ret, Args[0], Args[1]);
        } else {
            // Only non-vector saturating arithmetic in QEMU.
            TE.genUnsignedSatSub(Ret, Args[0], Args[1]);
        }
    } break;
    case Intrinsic::ctlz: {
        if (Args[0].Kind == IrPtrToVector) {
            // no gvec equivalent to `clzi`
            return false;
        }
        TE.genCountLeadingZeros(Ret, Args[0]);
    } break;
    case Intrinsic::cttz: {
        if (Args[0].Kind == IrPtrToVector) {
            // no gvec equivalent to `ctti`
            return false;
        }
        TE.genCountTrailingZeros(Ret, Args[0]);
    } break;
    case Intrinsic::ctpop: {
        if (Args[0].Kind == IrPtrToVector) {
            // no gvec equivalent to `ctpop`
            return false;
        }
        TE.genCountOnes(Ret, Args[0]);
    } break;
    case Intrinsic::bswap: {
        TE.genByteswap(Ret, Args[0]);
    } break;
    case Intrinsic::fshl: {
        if (Ret.Kind == IrPtrToVector) {
            // No gvec equivalent to `fshl`.
            return false;
        }
        if (Args[2].Kind != IrImmediate or
            Ret.llvmBitWidth() != Ret.tcgBitWidth()) {
            // Size must be an immediate and the operation must be "TCG-sized".
            return false;
        }
        TE.genFunnelShl(Ret, Args[0], Args[1], Args[2]);
    } break;
    case Intrinsic::bitreverse: {
        TE.genBitreverse(Ret, Args[0]);
    } break;
    case Intrinsic::memcpy: {
        TE.genVecMemcpy(Args[0], Args[1], Args[2]);
    } break;
    case Intrinsic::memset: {
        TE.genVecMemset(Args[0], Args[1], Args[2]);
    } break;
    case Intrinsic::vector_reduce_add:
    case Intrinsic::vector_reduce_and:
    case Intrinsic::vector_reduce_or:
    case Intrinsic::vector_reduce_xor: {
        const auto *Vec = Call->getArgOperand(0);
        // `genVecReduce()` reuses the source vector to avoid using extra vector
        // temporaries, make sure the source is not mapped to a function
        // argument since those must be preserved.  Same goes for having
        // multiple users.
        if (!Vec->hasOneUse() or Args[0].isSet(MappedToArgument)) {
            return false;
        }
        if (Args[0].Kind != IrPtrToVector or
            Args[0].vecSize().ElementBitWidth < 8) {
            return false;
        }
        TE.genVecReduce(mapReductionToOpcode(F->getIntrinsicID()), Ret,
                        Args[0]);
    } break;
    default:
        // Unhandled LLVM intrinsic
        return false;
    }
    return true;
}

// Translate a `call` instruction to TCG in the following order: 1.
// intrinsics; 2. pseudo instructions; 3. helper calls; 4. translated and
// forward-declaredfunctions.
static Error translateCall(const AnnotationMapTy &AnnotationMap, TcgEmitter &TE,
                           CEmitter &CE, Mapper &Mapper, const CallInst *Call) {
    Function *F = Call->getCalledFunction();
    if (!F) {
        return mkError("Indirect function calls not handled: ", Call);
    }

    assert(F->hasName());
    StringRef Name{F->getName()};

    // Filter out calls we don't care about. Note we don't have to manually deal
    // with debug instructions after LLVM 18.
    if (Name == "__assert_fail" or Name == "g_assertion_message_expr" or
        Call->isDebugOrPseudoInst() or
        (F->isIntrinsic() and
         (F->getIntrinsicID() == Intrinsic::lifetime_start or
          F->getIntrinsicID() == Intrinsic::lifetime_end))) {
        return Error::success();
    }

    // Only map return value if it has > 0 uses.  Destination values of call
    // instructions are the only ones which LLVM will not remove if unused.
    TcgV Ret = {};
    if (!Call->getType()->isVoidTy() and Call->getNumUses() > 0) {
        Ret = Mapper.defineValue(Call);
    }

    SmallVector<TcgV, 6> Args;
    for (unsigned i = 0; i < Call->arg_size(); ++i) {
        if (isa<BlockAddress>(Call->getArgOperand(i))) {
            // Labels are mapped by the user, as mapping a label means it has
            // to be set even if the block is only reached by falling through.
            Args.push_back({});
        } else {
            Args.push_back(Mapper.defineValue(Call->getArgOperand(i)));
        }
    }

    if (F->isIntrinsic()) {
        if (!translateIntrinsicCall(TE, CE, Call, F, Ret, Args, Mapper)) {
            return mkError("Unable to map intrinsic: ", Call);
        }
    } else if (PseudoInst::ID PInst = PseudoInst::fromCall(Call);
               PInst != PseudoInst::Invalid) {
        if (!translatePseudoInstCall(CE, TE, Call, PInst, Mapper, Ret, Args)) {
            return mkError("Unable to map pseudo inst: ", Call);
        }
    } else if (StringRef HelperName = Name; consumeHelperPrefix(HelperName)) {
        // Map and adapt arguments to the call
        SmallVector<TcgV, 8> IArgs;
        for (auto Arg : Args) {
            IArgs.push_back(CE.materialize(Arg));
        }
        TE.genCallHelper(HelperName, IArgs);
    } else {
        if (F->isDeclaration() and !isForwardDecl(AnnotationMap, F)) {
            return mkError("call to declaration: ", Call);
        }

        StringRef Name = F->getName();
        consumeHelperPrefix(Name);

        Annotations Ann{};
        if (auto It = AnnotationMap.find(F); It != AnnotationMap.end()) {
            // TODO: This is an unnecessary copy, we currently
            // use that a default constructed `Annotations` will
            // return 0 for all argument flags without
            // allocating any extra space.
            Ann = It->second;
        }

        SmallVector<TcgV, 6> TcgArgs;
        if (Ann.isSet(FunctionAnnotation::ForwardContext)) {
            TcgArgs.push_back(TE.getDisasContext());
        }
        if (!F->isDeclaration() and Ret.Kind != IrInvalid) {
            TcgArgs.push_back(Ret);
        }
        for (size_t I = 0; I < Args.size(); ++I) {
            if (Ann.isSet(I, ArgumentAnnotation::Immediate)) {
                if (Args[I].Kind != IrImmediate) {
                    return mkError("call to function passing non-immediate to "
                                   "immediate argument: ",
                                   Call);
                }
                TcgArgs.push_back(Args[I]);
            } else {
                TcgArgs.push_back(CE.materialize(Args[I]));
            }
        }

        if (!F->isDeclaration()) {
            TE.emitCallStatement("emit_" + Name, TcgArgs);
        } else if (Ret.Kind == IrInvalid) {
            TE.emitCallStatement(Name, TcgArgs);
        } else if (Ret.Kind == IrImmediate) {
            TE.defineNewTemp(Ret);
            TE.emitCallStatement(Name, TcgArgs);
        } else {
            const TcgKind Kind = Ann.isSet(FunctionAnnotation::ReturnsImmediate)
                                     ? IrImmediate
                                     : Ret.Kind;
            TE.genMov(Ret,
                      TcgV::makeConstantExpression(TE.callTcgStr(Name, TcgArgs),
                                                   Ret.Size.Val, Kind));
        }
    }

    return Error::success();
}

// Given `TempAllocationData` mapping from LLVM `Value`s to `TcgV`s, tranlsate
// instructions in the linearized basic blocks `Blocks` to TCG.
Error mapTcgOperations(const LinearBlocks &Blocks,
                       const AnnotationMapTy &AnnotationMap,
                       const TempAllocationData &TAD, TcgEmitter &TE,
                       CEmitter &CE) {
    Mapper Mapper(TE, TAD);
    for (const auto &[Cur, Next] : zip_longest(Blocks, drop_begin(Blocks))) {
        const BasicBlock *BB = *Cur;
        const BasicBlock *NextBB = Next.value_or(nullptr);
        // `beginBlock` return a label if this block has branches targetting it
        // and needs a label.
        if (std::optional<TcgV> Label = Mapper.beginBlock(BB, NextBB)) {
            TE.genSetLabel(*Label);
        }

        // Emit TCG generators for the current BB.
        for (const Instruction &I : *BB) {
            // Immediates and constant expressions have been fully mapped and
            // can safely be skipped, with the exception of "returns-immediate"
            // functions.  These have been assigned an immediate during constant
            // propagation but still needs to be emitted here, take care to
            // preserver them.
            const TcgV Mapped = TAD.Map.lookup(&I);
            bool ReturnsImmediate = false;
            if (auto *Call = dyn_cast<CallInst>(&I)) {
                auto It = AnnotationMap.find(Call->getCalledFunction());
                ReturnsImmediate =
                    It != AnnotationMap.end() and
                    It->second.isSet(FunctionAnnotation::ReturnsImmediate);
            }
            if (!Mapped.isTemp() and !ReturnsImmediate) {
                continue;
            }

            switch (I.getOpcode()) {
            case Instruction::Alloca: {
                auto Alloca = cast<AllocaInst>(&I);
                Mapper.defineValue(Alloca);
            } break;
#if LLVM_VERSION_MAJOR >= 23
            case Instruction::UncondBr:
            case Instruction::CondBr: {
#else
            case Instruction::Br: {
#endif
                const Instruction *Branch = &I;
                BasicBlock *Successor;
                if (Value *Cond = compat::getBranchCondition(Branch)) {
                    assert(Branch->getNumSuccessors() == 2);
                    const TcgV Condition = Mapper.defineValue(Cond);
                    const TcgV CCondition = CE.materialize(Condition);
                    BasicBlock *True = Branch->getSuccessor(0);
                    BasicBlock *False = Branch->getSuccessor(1);

                    // Jump to true if condition is != 0, if the true block is
                    // next, invert the condition to fall through instead.
                    auto Pred = CmpInst::Predicate::ICMP_NE;
                    if (Mapper.isNextBlock(True)) {
                        std::swap(True, False);
                        Pred = CmpInst::Predicate::ICMP_EQ;
                    }
                    auto Zero = TcgV::makeImmediate("0", CCondition.intSize());
                    TE.genBrcond(Pred, CCondition, Zero,
                                 Mapper.defineLabel(True));
                    Successor = False;
                } else {
                    Successor = Branch->getSuccessor(0);
                }
                if (auto L = Mapper.defineSuccessorLabel(Successor)) {
                    TE.genBr(*L);
                }
            } break;
            case Instruction::SExt: {
                auto SExt = cast<SExtInst>(&I);

                const TcgV Src = Mapper.defineValue(SExt->getOperand(0));
                const TcgV Dst = Mapper.defineValue(&I);
                if (Src.Kind == IrPtrToVector) {
                    TE.genVecSext(Dst.vecSize().ElementBitWidth, Dst, Src);
                } else {
                    const ValueSize SrcSize = Src.intSize();
                    const ValueSize DstSize = Dst.intSize();
                    if (DstSize.LlvmBitWidth < 32) {
                        return mkError("sext to unsupported size: ", &I);
                    }
                    if (SrcSize.LlvmBitWidth > 1 and
                        SrcSize.LlvmBitWidth < 32) {
                        auto ASrc = TcgSizeAdapter(TE, Src);
                        TE.genExts(Dst, ASrc.get(DstSize));
                    } else if (SrcSize.LlvmBitWidth == 1 and
                               DstSize.TcgBitWidth == 32) {
                        TE.genMov(Dst, Src);
                    } else {
                        TE.genExtI32I64(Dst, Src);
                    }
                }
            } break;
            case Instruction::ZExt: {
                auto ZExt = cast<ZExtInst>(&I);

                const TcgV Src = Mapper.defineValue(ZExt->getOperand(0));
                const TcgV Dst = Mapper.defineValue(&I);
                if (Dst.Kind == IrValue) {
                    const ValueSize SrcSize = Src.intSize();
                    const ValueSize DstSize = Dst.intSize();
                    if (SrcSize.TcgBitWidth == DstSize.TcgBitWidth) {
                        TE.genMov(Dst, Src);
                    } else if (SrcSize.TcgBitWidth > DstSize.TcgBitWidth and
                               SrcSize.LlvmBitWidth == 1) {
                        // Paradoxically we may need to emit an extract
                        // instruction for when a zero extension is requested.
                        // This is to account for the fact that "booleans" in
                        // tcg can be both 64- and 32-bit. So for instance zext
                        // i1 -> i32, here i1 may actually be 64-bit.
                        TE.genExtrlI64I32(Dst, Src);
                    } else {
                        TE.genExtuI32I64(Dst, Src);
                    }
                } else if (Dst.Kind == IrPtrToVector) {
                    TE.genVecZext(Dst.vecSize().ElementBitWidth, Dst, Src);
                } else {
                    Dst.dump(errs());
                    Src.dump(errs());
                    return mkError("Invalid TcgSize!");
                }
            } break;
            case Instruction::Trunc: {
                auto Trunc = cast<TruncInst>(&I);

                const TcgV Src = Mapper.defineValue(Trunc->getOperand(0));
                const TcgV Dst = Mapper.defineValue(&I);
                if (Dst.Kind == IrValue) {
                    const ValueSize SrcSize = Src.intSize();
                    const ValueSize DstSize = Dst.intSize();
                    if (SrcSize.TcgBitWidth == 64) {
                        if (DstSize.LlvmBitWidth == 32) {
                            // 64 -> 32
                            TE.genExtrlI64I32(Dst, Src);
                        } else {
                            // 64 -> 16,8,1
                            auto Temp = TcgV::makeTemp({T64, I64}, IrValue);
                            TE.defineNewTemp(Temp);
                            TE.genExtract(Unsigned, Temp, Src, 0,
                                          Dst.llvmBitWidth());
                            TE.genExtrlI64I32(Dst, Temp);
                        }
                    } else {
                        // 32 -> 16,8,1
                        // 16 -> 8,1
                        //  8 -> 1
                        TE.genExtract(Unsigned, Dst, Src, 0,
                                      Dst.llvmBitWidth());
                    }
                } else if (Dst.Kind == IrPtrToVector) {
                    TE.genVecTrunc(Dst.vecSize().ElementBitWidth, Dst, Src);
                } else {
                    abort();
                }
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
                // Check we are working on integers
                TcgV Op1 = Mapper.defineValue(Bin->getOperand(0));
                TcgV Op2 = Mapper.defineValue(Bin->getOperand(1));
                const TcgV Res = Mapper.defineValue(Bin);

                // Swap operands if the first op. is an immediate
                // and the operator is commutative
                if (Op1.Kind == IrImmediate and Op2.Kind != IrImmediate and
                    Bin->isCommutative()) {
                    std::swap(Op1, Op2);
                }

                if (Res.Kind == IrValue) {
                    // Adapt sizes to account for boolean values where
                    // `LlvmSize` is 1, and `TcgSize` is either 32 or 64.
                    //
                    // Also materialize both arguments to skip trivial sanity
                    // checks found in `tcg_gen_[op]i*()` since e.g. LLVM
                    // wouldn't leave an add instruction with a 0 operand.  This
                    // is also important to handle situations such as
                    //
                    //   TCGv_i32 tmp = tcg_temp_new_i32();
                    //   tcg_gen_shli_i32(tmp, src, arg);
                    //   tcg_gen_movcond_i32(TCG_COND_GTU, res
                    //                       tcg_constant_i32(arg),
                    //                       tcg_constant_i32(31),
                    //                       tcg_constant_i32(0),
                    //                       tmp);
                    //
                    // where LLVM might produce an "unsafe" operation and only
                    // guard it afterwards with a conditional move.
                    //
                    // TODO: Emitting
                    //
                    //    if (arg > 31) {
                    //        tcg_gen_movi(res, 0);
                    //    } else {
                    //        tcg_gen_[op]i*(res, src, arg);
                    //    }
                    //
                    // is feasible with some help from
                    // `tcgInstructionSelection`.
                    TcgSizeAdapter AOp1(TE, CE.materialize(Op1));
                    TcgSizeAdapter AOp2(TE, CE.materialize(Op2));
                    const TcgV Lhs = AOp1.get(Res.intSize());
                    const TcgV Rhs = AOp2.get(Res.intSize());
                    TE.genBinOp(Res, Bin->getOpcode(), Lhs, Rhs);
                } else if (Res.Kind == IrPtrToVector) {
                    TE.genVecBinOp(Bin->getOpcode(), Res, Op1, Op2);
                }
            } break;
            case Instruction::Call: {
                auto Call = cast<CallInst>(&I);
                auto Err = translateCall(AnnotationMap, TE, CE, Mapper, Call);
                if (Err) {
                    return Err;
                }
            } break;
            case Instruction::ICmp: {
                auto *ICmp = cast<ICmpInst>(&I);
                TcgV Lhs = Mapper.defineValue(I.getOperand(0));
                TcgV Rhs = Mapper.defineValue(I.getOperand(1));
                const TcgV Res = Mapper.defineValue(ICmp);

                ICmpInst::Predicate LlvmPred = ICmp->getPredicate();

                if (Lhs.Kind == IrPtrToVector) {
                    TE.genVecCmp(Res, LlvmPred, Lhs, Rhs);
                } else {
                    if (ICmp->isSigned()) {
                        Lhs = TE.signExtendToTcgSize(Lhs);
                        Rhs = TE.signExtendToTcgSize(Rhs);
                    }
                    TE.genSetcond(LlvmPred, Res, CE.materialize(Lhs), Rhs);
                }
            } break;
            case Instruction::Select: {
                auto Select = cast<SelectInst>(&I);
                const TcgV Res = Mapper.defineValue(Select);

                if (Res.Kind == IrPtr) {
                    return mkError(
                        "Select statements for pointer types not supported: ",
                        Select);
                }
                const TcgV Cond = Mapper.defineValue(Select->getCondition());
                const TcgV True = Mapper.defineValue(Select->getTrueValue());
                const TcgV False = Mapper.defineValue(Select->getFalseValue());

                if (Res.Kind == IrPtrToVector) {
                    TE.genVecBitsel(Res, Cond, True, False);
                } else if (Cond.Kind == IrImmediate) {
                    assert(Res.Kind != IrImmediate);
                    const TcgV MTrue = CE.materialize(True);
                    const TcgV MFalse = CE.materialize(False);
                    TE.genMov(Res, CE.ternary(Cond, MTrue, MFalse));
                } else {
                    const TcgV Zero = TcgV::makeImmediate("0", Res.intSize());
                    TcgSizeAdapter ACond(TE, Cond);
                    TcgSizeAdapter ATrue(TE, True);
                    TcgSizeAdapter AFalse(TE, False);
                    if (True.Kind == IrImmediate or False.Kind == IrImmediate) {
                        auto CTrue = CE.materialize(ATrue.get(Res.intSize()));
                        auto CFalse = CE.materialize(AFalse.get(Res.intSize()));
                        auto CCond = ACond.get(CTrue.intSize());

                        TE.genMovcond(CmpInst::Predicate::ICMP_NE, Res, CCond,
                                      Zero, CTrue, CFalse);
                    } else {
                        auto CCond = ACond.get(Res.intSize());
                        auto CTrue = ATrue.get(Res.intSize());
                        auto CFalse = AFalse.get(Res.intSize());
                        TE.genMovcond(CmpInst::Predicate::ICMP_NE, Res, CCond,
                                      Zero, CTrue, CFalse);
                    }
                }
            } break;
            case Instruction::Ret: {
                auto Ret = cast<ReturnInst>(&I);
                if (Ret->getNumOperands() == 0) {
                    break;
                }
                assert(TAD.hasReturnValue());
                const TcgV Tcg = TAD.Map.lookup(Ret->getReturnValue());
                // Even if `SkipReturnMov` is set we need to emit a mov for
                // constant expressions and immediates.
                if (!Tcg.isTemp() or (TAD.flags & SkipReturnMov) == 0) {
                    TE.genMov(TAD.ReturnValue, Tcg);
                }
            } break;
            case Instruction::Load: {
                auto *Load = cast<LoadInst>(&I);
                auto *LlvmPtr = Load->getPointerOperand();
                const TcgV Ptr = Mapper.defineValue(LlvmPtr);
                const TcgV Res = Mapper.defineValue(Load);
                if (Res.Kind == IrPtr) {
                    return mkError("Pointer loads are not supported: ", Load);
                }

                switch (Ptr.Kind) {
                case IrPtr: {
                    auto Zero = TcgV::makeImmediate("0", Res.intSize());
                    TE.genHostLoad(Res, Ptr, Zero);
                } break;
                case IrImmediate: {
                    // Add pointer dereference to immediate address
                    TE.genMov(Res, CE.deref(Ptr, Res.intSize()));
                } break;
                case IrValue: {
                    TE.genMov(Res, Ptr);
                } break;
                case IrPtrToVector: {
                    TE.genHostLoadFromVec(Res, Ptr);
                } break;
                default:
                    return mkError("Load from unsupported TcgV type");
                };
            } break;
            case Instruction::Store: {
                auto *Store = cast<StoreInst>(&I);
                auto *LlvmPtr = Store->getPointerOperand();
                const TcgV Val = Mapper.defineValue(Store->getValueOperand());
                const TcgV Ptr = Mapper.defineValue(LlvmPtr);
                if (Val.Kind == IrPtr) {
                    return mkError("Pointer stores are not supported: ", Store);
                }
                if (Ptr.Kind == IrValue) {
                    switch (Val.Kind) {
                    case IrImmediate:
                    case IrValue: {
                        TE.genMov(Ptr, Val);
                    } break;
                    default:
                        return mkError("Store from unsupported TcgV type");
                    };
                } else if (Ptr.Kind == IrPtr) {
                    TE.genHostStore(Ptr, CE.materialize(Val),
                                    TcgV::makeImmediate("0", {T32, I32}));
                } else if (Ptr.Kind == IrPtrToVector) {
                    TE.genHostStoreToVec(Ptr, CE.materialize(Val));
                } else {
                    return mkError("Store to unsupported TcgV kind: ", Store);
                }
            } break;
            case Instruction::Unreachable: {
                // Unreachables can survive optimization for a variety of
                // reason, a `[noreturn]` function is one of them, e.g. an
                // `assert()`, default branches on a fully covered switch is
                // another.   Try to account for these earlier in the pipeline
                // since extra branches can often be avoided as a result.
            } break;
            case Instruction::Switch: {
                auto Switch = cast<SwitchInst>(&I);
                const TcgV Val = Mapper.defineValue(Switch->getCondition());
                BasicBlock *Default = Switch->getDefaultDest();
                for (auto &Case : Switch->cases()) {
                    const TcgV BranchVal =
                        Mapper.defineValue(Case.getCaseValue());
                    const TcgV Branch =
                        Mapper.defineLabel(Case.getCaseSuccessor());
                    TE.genBrcond(CmpInst::Predicate::ICMP_EQ, Val, BranchVal,
                                 Branch);
                }
                if (auto L = Mapper.defineSuccessorLabel(Default)) {
                    TE.genBr(*L);
                }
            } break;
            default: {
                return mkError("Instruction not yet implemented: ", &I);
            }
            }
        }
    }

    return Error::success();
}
