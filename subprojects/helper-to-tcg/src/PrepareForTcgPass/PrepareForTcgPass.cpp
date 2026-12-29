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

#include "PrepareForTcgPass.hpp"

#include <llvm/ADT/SmallVector.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/Module.h>
#include <llvm/Support/CommandLine.h>
#include <llvm/Transforms/Utils/BasicBlockUtils.h>

using namespace llvm;

// A `switch` instruction covering all values still has a default branch that is
// just an empty block with a `unreachable`.  Drop the `unreachable` block.
static void dropUnreachableSwitchDefaults(Function &F) {
    SmallVector<BasicBlock *, 4> DeadBlocks;
    for (BasicBlock &BB : F) {
        auto *Switch = dyn_cast<SwitchInst>(BB.getTerminator());
        if (!Switch or Switch->getNumCases() == 0) {
            continue;
        }
        // NOTE: SwitchInst::defaultDestUnreachable() was added in LLVM 21, just
        // do it manually.
        auto *Default = Switch->getDefaultDest();
        if (!isa<UnreachableInst>(Default->getFirstNonPHIOrDbg())) {
            continue;
        }
        auto LastCase = std::prev(Switch->case_end());
        Switch->setDefaultDest(LastCase->getCaseSuccessor());
        Switch->removeCase(LastCase);
        if (pred_empty(Default)) {
            DeadBlocks.push_back(Default);
        }
    }
    for (BasicBlock *BB : DeadBlocks) {
        DeleteDeadBlock(BB);
    }
}

PreservedAnalyses PrepareForTcgPass::run(Module &M,
                                         ModuleAnalysisManager &MAM) {
    for (Function &F : M) {
        dropUnreachableSwitchDefaults(F);
    }
    return PreservedAnalyses::none();
}
