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

#include "LinearizeBlocks.hpp"
#include "LlvmCompat.hpp"
#include "PseudoInst.hpp"

#include <llvm/ADT/PostOrderIterator.h>
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/ADT/SmallSet.h>
#include <llvm/ADT/SmallVector.h>
#include <llvm/Analysis/RegionInfo.h>
#include <llvm/Analysis/VectorUtils.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/DerivedTypes.h>
#include <llvm/IR/Dominators.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/InstrTypes.h>
#include <llvm/IR/Instruction.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/Intrinsics.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/PassManager.h>
#include <llvm/IR/PatternMatch.h>
#include <llvm/Support/Casting.h>

using namespace llvm;
using namespace PatternMatch;

// Save instructions to be removed to not break iteration.
using InstructionVector = SmallVector<Instruction *, 16>;

// Fold
//
//   %0 = icmp %cond, iN %lhs, iN %rhs
//   ...
//   br %0, %true, %false
//
// into
//
//   call @Brcond(%cond, %lhs, %rhs, %true, %false)
//
// This allows us to directly map `@Brcond` into its TCG equivalent, and gives
// us better TCG code in the end, but it comes at a heavy cost.
//
// `@Brcond` is not an LLVM branch instruction and by replacing `br` we break
// the IR making it non-iterable from the `Function`. This is ok as we linearize
// the block order here and will only iterate over the linearized blocks going
// forward.  No further passes will run after this point.
//
// The main benefit to this transformation is simpler register allocation. If
// the folding is instead done at TCG emission time, after TCG temporaries have
// been allocated, we might accidendaly branch on incorrect values if the `icmp`
// operands were deemed "dead" and reused, so the register allocator would have
// to take the `br` <-> `icmp` link into account.
static void convertICmpBrToBrcond(InstructionVector &InstToErase,
                                  Instruction *I) {
    // `icmp` instructions on integers whos only users are branching
    // instructions can be folded into a `@Brcond`.
    auto *ICmp = dyn_cast<ICmpInst>(I);
    auto IsBranch = [](const User *U) { return compat::isBranch(U); };
    if (!ICmp or !ICmp->getOperand(0)->getType()->isIntegerTy() or
        !all_of(ICmp->users(), IsBranch)) {
        return;
    }

    auto *CmpIntTy = cast<IntegerType>(ICmp->getOperand(0)->getType());
    for (User *U : ICmp->users()) {
        auto *Br = cast<Instruction>(U);
        IRBuilder<> Builder(Br);
        auto *True = BlockAddress::get(Br->getSuccessor(0));
        auto *False = BlockAddress::get(Br->getSuccessor(1));
        PseudoInst::createCall(
            Builder, PseudoInst::Brcond, Builder.getVoidTy(),
            {ConstantInt::get(CmpIntTy, ICmp->getPredicate()),
             ICmp->getOperand(0), ICmp->getOperand(1), True, False});
        // Insert an unreachable as a block terminator to keep LLVM happy, in
        // the event that this block ends up in the verifier, the backend will
        // no-op it.
        Builder.CreateUnreachable();
        InstToErase.push_back(Br);
    }
    InstToErase.push_back(ICmp);
}

LinearBlocks linearizeAndOptimizeBlocks(Function &F) {
    assert(!F.isDeclaration());

    LinearBlocks Blocks{};

    InstructionVector InstToErase;

    // "Linearize" basic blocks by flattening a reverse-post-order iteration
    // into an array, this array will be used by subsequent parts of the backend
    // to iterate over basic blocks.
    for (BasicBlock *BB : ReversePostOrderTraversal<Function *>(&F)) {
        Blocks.push_back(BB);
        for (Instruction &I : *BB) {
            convertICmpBrToBrcond(InstToErase, &I);
        }
    }

    // Finally clean up instructions we need to remove manually
    for (Instruction *I : InstToErase) {
        I->eraseFromParent();
    }

    return Blocks;
}
