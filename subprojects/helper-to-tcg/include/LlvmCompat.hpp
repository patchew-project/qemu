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

//
// The purpose of this file is to both collect and hide most api-specific
// changes of the supported LLVM versions. Hopefully making it easier to keep
// track of the changes necessary to support our targeted versions.
//
// Note some #ifdefs still remain throughout the codebase for larger codeblocks
// that are specific enough such that pulling them here would be more cumbersome
// than it's worth.
//

#include <llvm/Analysis/TargetTransformInfo.h>
#include <llvm/IR/DerivedTypes.h>
#include <llvm/IR/Intrinsics.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/PassManager.h>
#include <llvm/IR/PatternMatch.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Passes/OptimizationLevel.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Support/Error.h>
#include <llvm/Support/FileSystem.h>

#include <stdint.h>

namespace compat {

// LLVM 21 moved to initializing a TargetTransformInfo via unique_ptr,
// instead of by value.
template <typename T>
auto makeTTI(llvm::TargetMachine *TM, const llvm::Function &F) {
    // Use explicit TargetTransformInfo() contructor
#if LLVM_VERSION_MAJOR >= 21
    return llvm::TargetTransformInfo(std::make_unique<T>(TM, F));
#else
    return llvm::TargetTransformInfo(T(TM, F));
#endif
}

// Name change in LLVM 21+
#if LLVM_VERSION_MAJOR < 21
[[noreturn]] inline void reportFatalUsageError(llvm::Error Err) {
    llvm::report_fatal_error(std::move(Err));
}
#else
using llvm::reportFatalUsageError;
#endif

// LLVM 20 deprecated getDeclaration() in favour of getOrInsertDeclaration(),
// and LLVM 22 overloads getOrInsertDeclaration(), so wrap it instead of
// aliasing it.
namespace Intrinsic {
inline llvm::Function *
getOrInsertDeclaration(llvm::Module *M, llvm::Intrinsic::ID Id,
                       llvm::ArrayRef<llvm::Type *> Tys = {}) {
#if LLVM_VERSION_MAJOR >= 20
    return llvm::Intrinsic::getOrInsertDeclaration(M, Id, Tys);
#else
    return llvm::Intrinsic::getDeclaration(M, Id, Tys);
#endif
}
} // namespace Intrinsic

// Wrapper to convert Function- to Module analysis manager
template <typename T>
inline const typename T::Result *
getModuleAnalysisManagerProxyResult(llvm::FunctionAnalysisManager &FAM,
                                    llvm::Function &F) {
    auto &MAMProxy = FAM.getResult<llvm::ModuleAnalysisManagerFunctionProxy>(F);
    return MAMProxy.getCachedResult<T>(*F.getParent());
}

llvm::TargetMachine *getTargetMachine(llvm::Triple &TheTriple);

// LLVM 23 split `BranchInst` into `UncondBrInst` and `CondBrInst`, and
// deprecated `BranchInst`.
inline bool isBranch(const llvm::Value *V) {
#if LLVM_VERSION_MAJOR >= 23
    return llvm::isa<llvm::UncondBrInst, llvm::CondBrInst>(V);
#else
    return llvm::isa<llvm::BranchInst>(V);
#endif
}

// Returns the condition of a conditional branch, or `nullptr` for an
// unconditional one.
inline llvm::Value *getBranchCondition(const llvm::Instruction *I) {
#if LLVM_VERSION_MAJOR >= 23
    if (auto *Br = llvm::dyn_cast<llvm::CondBrInst>(I)) {
        return Br->getCondition();
    }
    return nullptr;
#else
    auto *Br = llvm::cast<llvm::BranchInst>(I);
    return Br->isConditional() ? Br->getCondition() : nullptr;
#endif
}

inline uint32_t getVectorElementCount(const llvm::VectorType *VecTy) {
    auto ElementCount = VecTy->getElementCount();
    return ElementCount.getFixedValue();
}

} // namespace compat
