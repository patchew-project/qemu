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
#include "IdentityMap.hpp"
#include "MapDebugInfoAnalysis.hpp"
#include "MapTcgGlobalAnalysis.hpp"
#include "TcgInstructionSelection.hpp"
#include "TransformGEPs.hpp"

#include <llvm/ADT/PostOrderIterator.h>
#include <llvm/ADT/SCCIterator.h>
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/ADT/SmallVector.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/Module.h>
#include <llvm/Support/CommandLine.h>
#include <llvm/Transforms/Utils/BasicBlockUtils.h>
#include <llvm/Transforms/Utils/Local.h>

using namespace llvm;

// Post-optimization, make another pass over the functions in the module and
// drop anything unsupported by downstream part of the pipeline. Functions with
// cycles are removed for three primary reasons:
//
//   * As a simplifying assumption for register allocation which occurs down
//     the line, and;
//
//   * If a function contains cycles post-optimization neither unrolling or
//     loop vectorization were deemed beneficial, and the function _might_ be
//     better suited as a helper anyway.
//
//   * Translation of backedges as TCG branches (tcg_gen_br*()) proved slower
//     than the helper counterpart.  Translation-time "for (...)" loops are
//     still worthwhile but not something we handle currently.

static bool hasSingleTerminatingReturn(Function &F) {
    ReversePostOrderTraversal<Function *> RPOT(&F);
    BasicBlock *Exit = nullptr;
    BasicBlock *Last = nullptr;
    for (BasicBlock *BB : RPOT) {
        if (isa<ReturnInst>(BB->getTerminator())) {
            if (Exit) {
                return false;
            }
            Exit = BB;
        }
        Last = BB;
    }
    return Exit and Exit == Last;
}

static void removeUnsupportedFunctions(Module &M, ModuleAnalysisManager &MAM) {
    SmallPtrSet<Function *, 16> FunctionsToRemove;
    for (Function &F : M) {
        if (F.isDeclaration()) {
            continue;
        }
        // Drop functions with indirect calls, or vectors of pointers, these
        // break TCG instruction selection and the backend.
        for (Instruction &I : instructions(F)) {
            auto *Call = dyn_cast<CallBase>(&I);
            if (Call && !Call->getCalledFunction()) {
                FunctionsToRemove.insert(&F);
                break;
            }
            if (I.getType()->isPtrOrPtrVectorTy() and
                I.getType()->isVectorTy()) {
                FunctionsToRemove.insert(&F);
                break;
            }
        }
        // Previously we relied on `UnifyFunctionExitNodes` (which was dropped
        // in LLVM 22) to guarantee a single terminating `return`, nowadays the
        // default O2 pipeline does a good enough job and we only have to reject
        // functions with multiple exits or a non-terminating-block exit.
        if (!hasSingleTerminatingReturn(F)) {
            FunctionsToRemove.insert(&F);
            continue;
        }
        // Drop functions with cycles by iterating over all Strongly Connected
        // Components (SCCs), a SCC implies the existence of loops if: it has
        // more than one node, or; it has a self-edge.
        for (auto It = scc_begin(&F); !It.isAtEnd(); ++It) {
            if (It.hasCycle()) {
                FunctionsToRemove.insert(&F);
                break;
            }
        }
    }

    for (Function *F : FunctionsToRemove) {
        F->setComdat(nullptr);
        F->deleteBody();
    }
}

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

static void demotePhis(Function &F) {
    if (F.isDeclaration()) {
        return;
    }

    SmallVector<PHINode *, 10> Phis;
    for (auto &I : instructions(F)) {
        if (auto *Phi = dyn_cast<PHINode>(&I)) {
            Phis.push_back(Phi);
        }
    }

    for (auto *Phi : Phis) {
        DemotePHIToStack(Phi);
    }
}

PreservedAnalyses PrepareForTcgPass::run(Module &M,
                                         ModuleAnalysisManager &MAM) {
    for (Function &F : M) {
        dropUnreachableSwitchDefaults(F);
    }
    removeUnsupportedFunctions(M, MAM);
    for (Function &F : M) {
        demotePhis(F);
    }
    const auto &Mappings = MAM.getResult<MapTcgGlobalAnalysis>(M);
    const auto &DebugInfo = MAM.getResult<MapDebugInfoAnalysis>(M);
    for (Function &F : M) {
        transformGEPs(M, F, Mappings.Globals, Mappings.TypeIndexMap, DebugInfo);
    }
    tcgInstructionSelection(M, MAM, VL);
    for (Function &F : M) {
        identityMap(M, F);
    }
    // The mapping table is unchanged, and the generated pseudo instructions
    // refer to the type indices assigned by this analysis.
    PreservedAnalyses PA;
    PA.preserve<MapTcgGlobalAnalysis>();
    return PA;
}
