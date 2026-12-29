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

#include "TransformGEPs.hpp"
#include "Error.hpp"
#include "MapDebugInfoAnalysis.hpp"
#include "PseudoInst.hpp"

#include <llvm/ADT/SmallSet.h>
#include <llvm/ADT/SmallVector.h>
#include <llvm/ADT/iterator_range.h>
#include <llvm/IR/DerivedTypes.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Operator.h>
#include <llvm/IR/PatternMatch.h>
#include <llvm/IR/Value.h>
#include <llvm/Support/Debug.h>
#include <llvm/Transforms/Utils/Local.h>

#define DEBUG_TYPE "transform-geps"

using namespace llvm;
using namespace PatternMatch;

// collectIndices will, given a `getelementptr` (GEP) instruction, construct an
// array of `GepIndex` structs keeping track of the total offset into the struct
// along with some access information.  For instance,
//
//   struct SubS {
//      uint8_t a;
//      uint8_t b;
//      uint8_t c;
//   };
//
//   struct S {
//      uint64_t i;
//      struct SubS sub[3];
//   };
//
//   void f(struct S *s, int idx) {
//      S->sub[idx].a = ...
//      S->sub[idx].b = ...
//      S->sub[idx].c = ...
//   }
//
// would correspond to the following GEPs
//
//   getelementptr %struct.S, ptr %s, i64 0, i32 1, %idx, i32 0
//   getelementptr %struct.S, ptr %s, i64 0, i32 1, %idx, i32 1
//   getelementptr %struct.S, ptr %s, i64 0, i32 1, %idx, i32 2
//
// or the following GepIndex's
//
//   {`0`,20,false}, {`1`,8,false}, {`%idx`,4,true}, {`0`,0,false};
//   {`0`,20,false}, {`1`,8,false}, {`%idx`,4,true}, {`1`,0,false};
//   {`0`,20,false}, {`1`,8,false}, {`%idx`,4,true}, {`2`,0,false};
//

// Represents a single index in `getelementptr`
struct GepIndex {
    // Index value
    Value *V;
    // Size indexed
    uint64_t Size;
    // Wether the index corresponds to a C `array[index]` access.  Non-constant
    // array accesses cannot be folded into an offset that is easily mapped to a
    // TCG global, we allow a single array access and map `array[index].field`
    // to `tcg_array[index]`.  All non-array offsets are assumed to be constants
    // and are folded into a single constant used to identify the TCG global
    // being mapped.
    bool IsArrayAccess = false;
};

using GepIndices = SmallVector<GepIndex, 2>;

// Represents a `getelementptr` that's been reduced to global access.
struct GlobalAccessInfo {
    uint64_t Offset;
    StringRef BaseTypeName;
    // Array access information, corresponds to `GepIndex::Value` and
    // `GepIndex::Size` when `GepIndex::IsArrayAccess` is set.  Only allow a
    // single level or array accesses.
    Value *ArrayIndex;
    uint64_t ArrayIndexSize;
};

using GlobalAccessMap = DenseMap<Value *, GlobalAccessInfo>;

static Expected<GepIndices> collectIndices(const DataLayout &DL,
                                           GEPOperator *Gep) {
    Type *PtrOpTy = Gep->getPointerOperandType();
    if (!PtrOpTy->isPointerTy() or Gep->getType()->isVectorTy()) {
        return mkError("GEPs on vectors are not handled!");
    }
    Type *InternalTy = Type::getIntNTy(Gep->getContext(), 64);
    auto *One = ConstantInt::get(InternalTy, 1u);

    GepIndices Result;
    Type *CurrentTy = PtrOpTy;

    // Handle initial pointer dereference
    auto Begin = Gep->idx_begin();
    {
        CurrentTy = Gep->getSourceElementType();
        size_t FixedSize = DL.getTypeAllocSize(CurrentTy).getFixedValue();
        Result.push_back(
            GepIndex{*Begin, FixedSize,
                     /* IsArrayAccess= */ !isa<ConstantInt>(*Begin)});
        ++Begin;
    }

    for (auto &Arg : make_range(Begin, Gep->idx_end())) {
        switch (CurrentTy->getTypeID()) {
        case Type::ArrayTyID: {
            CurrentTy = cast<ArrayType>(CurrentTy)->getElementType();
            size_t FixedSize = DL.getTypeAllocSize(CurrentTy).getFixedValue();
            Result.push_back(
                GepIndex{Arg.get(), FixedSize, /* IsArrayAccess= */ true});
        } break;
        case Type::StructTyID: {
            auto *StructTy = cast<StructType>(CurrentTy);
            auto *Constant = cast<ConstantInt>(Arg.get());
            if (Constant->getBitWidth() > DL.getPointerSizeInBits()) {
                return mkError(
                    "GEP to struct with unsupported index bit width!");
            }
            uint64_t ConstantValue = Constant->getZExtValue();
            uint64_t ElementOffset =
                DL.getStructLayout(StructTy)->getElementOffset(ConstantValue);
            CurrentTy = StructTy->getTypeAtIndex(ConstantValue);
            Result.push_back(GepIndex{One, ElementOffset});
        } break;
        default:
            return mkError("GEP unsupported index type");
        }
    }

    return Result;
}

// Takes indices associated with a `getelementptr` instruction and expands
// it into pointer math.
static void replaceGEPWithPointerMath(Module &M, Instruction *ParentInst,
                                      GEPOperator *Gep,
                                      const GepIndices &Indices) {
    assert(Indices.size() > 0);
    IRBuilder<> Builder(ParentInst);
    Value *PtrOp = Gep->getPointerOperand();

    // Sum indices to get the total offset from the base pointer
    Value *PrevV = nullptr;
    for (auto &Index : Indices) {
        Value *Mul = Builder.CreateMul(
            Index.V, ConstantInt::get(Index.V->getType(), Index.Size));
        if (PrevV) {
            uint32_t BitWidthLeft =
                cast<IntegerType>(PrevV->getType())->getIntegerBitWidth();
            uint32_t BitWidthRight =
                cast<IntegerType>(Mul->getType())->getIntegerBitWidth();
            if (BitWidthLeft < BitWidthRight) {
                PrevV = Builder.CreateZExt(PrevV, Mul->getType());
            } else if (BitWidthLeft > BitWidthRight) {
                Mul = Builder.CreateZExt(Mul, PrevV->getType());
            }
            PrevV = Builder.CreateAdd(PrevV, Mul);
        } else {
            PrevV = Mul;
        }
    }

    Gep->replaceAllUsesWith(PseudoInst::createCall(
        Builder, PseudoInst::PtrAdd, Gep->getType(), {PtrOp, PrevV}));
}

// Takes indices associated with a getelementpointer instruction and expands
// it into pointer math.
static Value *replaceGEPWithGlobalAccess(Module &M, Instruction *ParentInst,
                                         GEPOperator *Gep, size_t TypeIndex,
                                         uint64_t BaseOffset,
                                         Value *ArrayIndex) {
    CallInst *Call;
    IRBuilder<> Builder(ParentInst);
    Type *IndexTy = Type::getIntNTy(M.getContext(), 64);
    auto *ConstBaseOffset = ConstantInt::get(IndexTy, BaseOffset);
    auto *ConstTypeIndex = ConstantInt::get(IndexTy, TypeIndex);
    if (ArrayIndex) {
        Call = PseudoInst::createCall(
            Builder, PseudoInst::AccessGlobalArray, Gep->getType(),
            {ConstTypeIndex, ConstBaseOffset, ArrayIndex});
    } else {
        Call = PseudoInst::createCall(Builder, PseudoInst::AccessGlobalValue,
                                      Gep->getType(),
                                      {ConstTypeIndex, ConstBaseOffset});
    }
    Gep->replaceAllUsesWith(Call);
    return cast<Value>(Call);
}

// Returns true if the access `Info` matches the mapped global defined by
// `Global`, `Offset`.
static bool accessMatchesGlobal(const GlobalAccessInfo &Info,
                                const TcgGlobal &Global,
                                const uint32_t Offset) {
    if (Global.NumElements == 1 or Info.ArrayIndex) {
        // Match exact offset if a single element is being accessed
        //
        //   env->pc
        //
        // or if an array is being accessed by a non-constant index
        //
        //   uint32_t index = ...
        //   env->gpr[index]
        //
        // where index is not known at translation time.
        //
        // In the latter case the index is used as-is as an element index
        // into the mapped array, so the indexed element size must match the
        // stride of the mapped global, e.g. reject a byte offset
        //
        //   getelementptr i8, ptr %0, i64 %offset
        //
        // into a mapped `uint32_t gpr[]`.  For a mapped array of structs the
        // indexed element is the struct, whose size is the stride.
        if (Info.ArrayIndex and Global.NumElements > 1 and
            Info.ArrayIndexSize != Global.Stride) {
            return false;
        }
        return Info.Offset == Offset;
    } else {
        // Match an array access with constant index
        //
        //   env->gpr[16]
        //
        // by making sure that accessed offset falls within the span of the
        // mapped array field, and that the offset matches the stride of the
        // element being accessed. The latter is required to handle mapped array
        // of structs.
        assert(Global.Stride > 0);
        return Info.Offset >= Offset and
               Info.Offset < Offset + Global.NumElements * Global.Stride and
               (Info.Offset - Offset) % Global.Stride == 0;
    }
}

// Reduce the input `getelementptr` into an `structindex` identifying the base
// type, a constant `offset`, and an optional array access `index`.  The GEP can
// then be transformed to pseudo instructions `@AccessGlobalValue(structindex,
// offset)` or `@AccessGlobalArray(structindex, offset, index)`, or pointer math
// if it cannot be mapped to a global.  Return `true` if the input GEP can be
// erased.
static bool lowerGEP(Module &M, const TcgGlobalMapTy &TcgGlobals,
                     GlobalAccessMap &GAMap,
                     const StringMap<size_t> &TypeIndexMap,
                     const DebugInfoMapTy &DebugInfo, const GepIndices &Indices,
                     Instruction *ParentInst, GEPOperator *Gep) {
    GlobalAccessInfo Info{};

    Value *PtrOp = Gep->getPointerOperand();
    bool PossibleGlobalAccess = isa<Argument>(PtrOp);
    if (auto It = GAMap.find(PtrOp); It != GAMap.end()) {
        // If the pointer operand is a previously mapped GEP, copy over info.
        Info = It->second;
        // We only insert into `GAMap` for mapped global accesses.
        PossibleGlobalAccess = true;
    } else if (auto It = DebugInfo.find(PtrOp); It != DebugInfo.end()) {
        Info.BaseTypeName = It->second.BaseTypeName;
        PossibleGlobalAccess =
            PossibleGlobalAccess and TypeIndexMap.count(Info.BaseTypeName);
    }

    // Fold into `Offset` and track array access.
    for (const GepIndex &Index : Indices) {
        if (Index.IsArrayAccess) {
            if (Info.ArrayIndex) {
                // Only allow a single level of array accesses for globals.
                PossibleGlobalAccess = false;
            }
            Info.ArrayIndex = Index.V;
            Info.ArrayIndexSize = Index.Size;
        } else if (auto *Const = dyn_cast<ConstantInt>(Index.V)) {
            Info.Offset += Const->getZExtValue() * Index.Size;
        }
    }

    LLVM_DEBUG({
        dbgs() << "For " << *Gep << "\n";
        dbgs() << "  possible global access: " << PossibleGlobalAccess << "\n";
    });

    if (PossibleGlobalAccess) {
        if (!isa<ConstantExpr>(Gep)) {
            bool HasOnlyGEPUsers = true;
            for (auto *U : cast<Instruction>(Gep)->users()) {
                if (!isa<GEPOperator>(U)) {
                    HasOnlyGEPUsers = false;
                    break;
                }
            }
            if (HasOnlyGEPUsers) {
                GAMap[cast<Value>(Gep)] = Info;
                return true;
            }
        }

        const size_t Index = TypeIndexMap.lookup(Info.BaseTypeName);

        // Array accesses, particularly those to an array at the beginning of a
        // mapped structs, e.g. `uint32_t v = env->gpr[40]`, might appear either
        // as
        //
        //   getelementptr struct.CPUArchState, ptr %0, i64 0, i64 40,
        //
        // or
        //
        //   getelementptr i8, ptr %0, i64 160.
        //
        // The former and simpler one being more common in older LLVM versions.
        // For the latter we need to manually compute the array index.
        for (const auto &[Offset, Global] : TcgGlobals[Index]) {
            if (accessMatchesGlobal(Info, Global, Offset)) {
                Value *ArrayIndexV = Info.ArrayIndex;
                if (!ArrayIndexV and Global.NumElements > 1) {
                    // If it's a constant array access, compute the index.
                    uint64_t ArrayIndex =
                        (Info.Offset - Offset) / Global.Stride;
                    Info.Offset = Offset;
                    ArrayIndexV = ConstantInt::get(
                        Type::getInt64Ty(M.getContext()), ArrayIndex);
                }

                LLVM_DEBUG(dbgs() << "  replacing with global access\n");
                Value *Access = replaceGEPWithGlobalAccess(
                    M, ParentInst, Gep, Index, Info.Offset, ArrayIndexV);
                GAMap[Access] = Info;
                return !isa<ConstantExpr>(Gep);
            }
        }
    }

    LLVM_DEBUG(dbgs() << "  replacing with pointer math\n");
    replaceGEPWithPointerMath(M, ParentInst, Gep, Indices);
    return !isa<ConstantExpr>(Gep);
}

static GEPOperator *getGEPOperator(Instruction *I) {
    // If the instructions is directly a GEP, simply return it.
    auto *GEP = dyn_cast<GEPOperator>(I);
    if (GEP) {
        return GEP;
    }

    // Hard-code handling of GEPs that appear as an inline operand to loads
    // and stores.
    if (isa<LoadInst>(I)) {
        auto *Load = cast<LoadInst>(I);
        auto *ConstExpr = dyn_cast<ConstantExpr>(Load->getPointerOperand());
        if (ConstExpr) {
            return dyn_cast<GEPOperator>(ConstExpr);
        }
    } else if (isa<StoreInst>(I)) {
        auto *Store = dyn_cast<StoreInst>(I);
        auto *ConstExpr = dyn_cast<ConstantExpr>(Store->getPointerOperand());
        if (ConstExpr) {
            return dyn_cast<GEPOperator>(ConstExpr);
        }
    }

    return nullptr;
}

// LLVM's optimizer might merge multiple accesses into a single `getelementptr`
// with a `select` index, such as:
//
//   %idx = select i1 %c, i64 A, i64 B
//   %p   = getelementptr i8, ptr %env, i64 %idx
//
//   %v   = load i32, ptr %p
//
//   store i32 %w, ptr %p
//
// this keeps us from folding the indices of `getelementptr` into a global
// access.  Split the above into:
//
//   %pa  = getelementptr i8, ptr %env, i64 A
//   %pb  = getelementptr i8, ptr %env, i64 B
//
//   %v   = select i1 %c, (load %pa), (load %pb)
//
//   store (select i1 %c, %w, (load %pa)), %pa
//   store (select i1 %c, (load %pb), %w), %pb
//
// where `A` and `B` are accessed unconditionally and then selected on.
static void
splitSelectOfConstantsGEP(SmallVector<Instruction *, 4> &InstToErase,
                          GetElementPtrInst *Gep) {
    // Find a single index of the form [zext|sext] select(%c, A, B)
    unsigned SelectIdx = 0;
    Value *Cond = nullptr;
    ConstantInt *A = nullptr, *B = nullptr;
    for (unsigned I = 1; I < Gep->getNumOperands(); ++I) {
        Value *C;
        ConstantInt *CA, *CB;
        if (match(Gep->getOperand(I),
                  m_Select(m_Value(C), m_ConstantInt(CA), m_ConstantInt(CB)))) {
            if (Cond) {
                // Only handle a single select index.
                return;
            }
            SelectIdx = I;
            Cond = C;
            A = CA;
            B = CB;
        }
    }
    if (!Cond) {
        return;
    }

    // All users need to be loads/stores through the GEP.
    for (User *U : Gep->users()) {
        if (!isa<LoadInst>(U) and !isa<StoreInst>(U)) {
            return;
        }
    }

    // Create one GEP per constant.
    auto *GepA = cast<GetElementPtrInst>(Gep->clone());
    auto *GepB = cast<GetElementPtrInst>(Gep->clone());
    GepA->setOperand(SelectIdx, A);
    GepB->setOperand(SelectIdx, B);
    IRBuilder<> Builder(Gep);
    Builder.Insert(GepA);
    Builder.Insert(GepB);

    for (User *U : Gep->users()) {
        auto *I = cast<Instruction>(U);
        IRBuilder<> Builder(I);
        if (auto *Load = dyn_cast<LoadInst>(U)) {
            Type *Ty = Load->getType();
            Value *LoadA = Builder.CreateLoad(Ty, GepA);
            Value *LoadB = Builder.CreateLoad(Ty, GepB);
            Load->replaceAllUsesWith(Builder.CreateSelect(Cond, LoadA, LoadB));
        } else {
            auto *Store = cast<StoreInst>(U);
            Value *V = Store->getValueOperand();
            Type *Ty = V->getType();
            Value *OldA = Builder.CreateLoad(Ty, GepA);
            Value *OldB = Builder.CreateLoad(Ty, GepB);
            Builder.CreateStore(Builder.CreateSelect(Cond, V, OldA), GepA);
            Builder.CreateStore(Builder.CreateSelect(Cond, OldB, V), GepB);
        }
        InstToErase.push_back(I);
    }

    InstToErase.push_back(cast<Instruction>(Gep));
}

void transformGEPs(Module &M, Function &F, const TcgGlobalMapTy &TcgGlobals,
                   const StringMap<size_t> &TypeIndexMap,
                   const DebugInfoMapTy &DebugInfo) {
    // In program order, see below.
    SmallVector<Instruction *, 8> InstToErase;
    GlobalAccessMap GAMap;

    LLVM_DEBUG(dbgs() << "Transforming GEPs for:" << F.getName() << "\n");

    {
        SmallVector<Instruction *, 4> InstToErase;
        for (auto &I : instructions(F)) {
            if (auto *Gep = dyn_cast<GetElementPtrInst>(&I)) {
                splitSelectOfConstantsGEP(InstToErase, Gep);
            }
        }
        for (Instruction *I : InstToErase) {
            I->eraseFromParent();
        }
    }

    for (auto &I : instructions(F)) {
        GEPOperator *GEP = getGEPOperator(&I);
        if (!GEP) {
            continue;
        }

        Expected<GepIndices> Indices = collectIndices(M.getDataLayout(), GEP);
        if (!Indices) {
            LLVM_DEBUG({
                dbgs() << "Failed collecting GEP indices for:\n\t" << I << "\n";
                dbgs() << "Reason: " << Indices.takeError() << "\n";
            });
            continue;
        }

        bool ShouldErase = lowerGEP(M, TcgGlobals, GAMap, TypeIndexMap,
                                    DebugInfo, Indices.get(), &I, GEP);
        if (ShouldErase) {
            InstToErase.push_back(&I);
        }
    }

    // Cleanup users first.
    for (Instruction *I : reverse(InstToErase)) {
        assert(I->use_empty());
        I->eraseFromParent();
    }
}
