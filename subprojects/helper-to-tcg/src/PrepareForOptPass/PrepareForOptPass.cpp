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

#include "PrepareForOptPass.hpp"
#include "CmdLineCategories.hpp"
#include "HelperName.hpp"
#include "LlvmCompat.hpp"
#include "MapAnnotationAnalysis.hpp"

#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/ADT/StringRef.h>
#include <llvm/ADT/StringSet.h>
#include <llvm/Analysis/CallGraph.h>
#include <llvm/Demangle/Demangle.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/Instruction.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/Intrinsics.h>
#include <llvm/IR/Module.h>
#include <llvm/Transforms/Utils/Local.h>

using namespace llvm;

static cl::opt<bool> TranslateAllHelpers(
    "translate-all-helpers", cl::init(false),
    cl::desc("Translate all functions starting with helper_*"),
    cl::cat(CatPipeline));

static void demangleFunctionNames(Module &M) {
    ItaniumPartialDemangler Demangler;
    StringSet DemangledNames;
    for (Function &F : M) {
        if (Demangler.partialDemangle(F.getName().str().c_str())) {
            // partialDemangle() returns true on failure,
            // name not mangled so skip.
            continue;
        }

        char *BaseName = Demangler.getFunctionBaseName(nullptr, nullptr);
        if (!BaseName) {
            continue;
        }

        // If another function had the same basename we just accept and
        // use the mangled name.
        if (DemangledNames.contains(BaseName)) {
            free(BaseName);
            continue;
        }
        DemangledNames.insert(BaseName);

        // Overwrite function name by its base name, this gives us better
        // naming in generated code without having to carry around a separate
        // Function -> StringRef mapping for names.
        F.setName(BaseName);

        free(BaseName);
    }
}

static bool hasValidReturnTy(const Module &M, const Function *F) {
    Type *RetTy = F->getReturnType();
    return RetTy->isStructTy() || RetTy == Type::getVoidTy(F->getContext()) ||
           RetTy == Type::getInt8Ty(M.getContext()) ||
           RetTy == Type::getInt16Ty(M.getContext()) ||
           RetTy == Type::getInt32Ty(M.getContext()) ||
           RetTy == Type::getInt64Ty(M.getContext());
}

static bool hasValidAnnotation(const AnnotationMapTy &AnnotationMap,
                               const Function *F) {
    if (TranslateAllHelpers and isHelperName(F->getName())) {
        // If --translate-all-helpers is provided and `F` starts with
        // "helper_*", then don't skip it.
        return true;
    } else if (auto It = AnnotationMap.find(F); It != AnnotationMap.end()) {
        // Otherwise check "helper-to-tcg" annotation.
        const Annotations &Ann = It->second;
        if (Ann.isSet(FunctionAnnotation::HelperToTcg)) {
            return true;
        }
    }
    return false;
}

static void purgeUnusedFunctions(Module &M, AnnotationMapTy &Annotations) {
    // First mark functions with suitable return types and correct annotations.
    SmallPtrSet<const Function *, 16> FunctionsToKeep;
    for (const Function &F : M) {
        if (hasValidAnnotation(Annotations, &F)) {
            if (hasValidReturnTy(M, &F)) {
                FunctionsToKeep.insert(&F);
            } else {
                errs() << "Function " << F.getName()
                       << " marked for translation but has invalid return type "
                          "and will be skipped.\n";
            }
        }
    }

    // Second, mark functions that are called downstream from functions in
    // `FunctionsToKeep`.
    CallGraph CG(M);
    SmallPtrSet<const Function *, 16> Visited;
    SmallVector<const CallGraphNode *, 16> Worklist;
    for (const Function *KeepF : FunctionsToKeep) {
        Worklist.clear();
        Worklist.push_back(CG[KeepF]);

        while (!Worklist.empty()) {
            const CallGraphNode *N = Worklist.back();
            const Function *F = N->getFunction();
            Worklist.pop_back();

            if (!F or Visited.contains(F)) {
                continue;
            }

            if (hasValidReturnTy(M, F)) {
                Visited.insert(F);
                for (auto &[_, Callee] : *N) {
                    Worklist.push_back(Callee);
                }
            }
        }
    }

    // Finally, purge all functions which have not been marked for translation.
    for (Function &F : M) {
        if (!Visited.contains(&F)) {
            Annotations.erase(&F);
            F.setComdat(nullptr);
            F.deleteBody();
        }
    }
}

static void replaceRetaddrWithUndef(Module &M) {
    // Replace uses of `llvm.returnaddress` with `undef`, and let optimizations
    // remove it.  In helper functions, `llvm.returnaddress` usually comes from
    // `GETPC()` which is needed to correctly recover execution after e.g. a
    // faulting load, and has no equivalent in tinycode.
    SmallVector<const Use *, 24> UsesToReplace;
    // Since LLVM 23 `llvm.returnaddress` is overloaded on the address spaces of
    // the returned pointer, look for all definitions.
    for (Function &Retaddr : M) {
        if (Retaddr.getIntrinsicID() != Intrinsic::returnaddress) {
            continue;
        }
        // Loop over all calls to `llvm.returnaddress`
        for (auto *CallUser : Retaddr.users()) {
            auto *Call = dyn_cast<CallInst>(CallUser);
            if (!Call) {
                continue;
            }
            // Find all `ptrtoint` users of the llvm.returnaddress call, and
            // append its uses to a list for later replacement.
            for (auto *PtrToIntUser : Call->users()) {
                auto *Cast = dyn_cast<PtrToIntInst>(PtrToIntUser);
                if (!Cast) {
                    continue;
                }
                for (const Use &U : Cast->uses()) {
                    UsesToReplace.push_back(&U);
                }
            }
        }
    }

    // Defer replacement to not invalidate iterators
    for (const Use *U : UsesToReplace) {
        auto *Undef = UndefValue::get((*U)->getType());
        U->getUser()->setOperand(U->getOperandNo(), Undef);
    }
}

PreservedAnalyses PrepareForOptPass::run(Module &M,
                                         ModuleAnalysisManager &MAM) {
    demangleFunctionNames(M);
    auto &Annotations = MAM.getResult<MapAnnotationAnalysis>(M).Annotations;
    purgeUnusedFunctions(M, Annotations);
    replaceRetaddrWithUndef(M);
    // Remove noinline function attributes automatically added by -O0, add
    // alwaysinline attribute to functions with a struct return value as these
    // can not be translated to TCG and we rely on inlining to hopefully get
    // rid of them.  Structs could ideally be translated to either tinycode
    // vectors or as "return-value arguments", but these don't mesh well with
    // already existing helper prototypes.
    for (Function &F : M) {
        if (F.hasFnAttribute(Attribute::AttrKind::NoInline)) {
            F.removeFnAttr(Attribute::AttrKind::NoInline);
        }
        if (F.getReturnType()->isStructTy()) {
            F.addFnAttr(Attribute::AttrKind::AlwaysInline);
        }
    }

    return PreservedAnalyses::none();
}
