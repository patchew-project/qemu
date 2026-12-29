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

#include "MapDebugInfoAnalysis.hpp"

#include <llvm/ADT/StringSet.h>
#if LLVM_VERSION_MAJOR >= 19
#include <llvm/IR/DebugProgramInstruction.h>
#endif
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/Module.h>

using namespace llvm;

AnalysisKey MapDebugInfoAnalysis::Key;

static StringRef getBaseTypeName(DIType *Ty) {
    // The base type is `nullptr` for `void *`
    auto *Derived = dyn_cast<DIDerivedType>(Ty);
    if (Derived and Derived->getBaseType()) {
        return Derived->getBaseType()->getName();
    }
    return {};
}

static void collectDebugInfo(Function &F, DebugInfoMapTy &ResultDebugInfo) {
    // One variable name in C can map to multiple SSA values in LLVM IR,
    // therefore keep track of encountered variables names and only assign the
    // name to the first one.
    StringSet EncounteredNames;
    // Helper function to keep the LLVM_VERSION_MAJOR branches as minimal as
    // possible.
    auto SaveName = [&](Value *V, DILocalVariable *Var) {
        const StringRef BaseType = getBaseTypeName(Var->getType());
        const StringRef Name = Var->getName();
        if (Name.empty() or EncounteredNames.contains(Name)) {
            return;
        }
        if (ResultDebugInfo.find(V) == ResultDebugInfo.end()) {
            ResultDebugInfo[V] = {Name, BaseType};
            EncounteredNames.insert(Name);
        }
    };
    for (auto &BB : F) {
        for (Instruction &I : BB) {
#if LLVM_VERSION_MAJOR >= 19
            for (DbgVariableRecord &DVR :
                 filterDbgVars(I.getDbgRecordRange())) {
                if (!DVR.isDbgValue()) {
                    continue;
                }
                SaveName(DVR.getValue(0), DVR.getVariable());
            }
#else
            if (I.isDebugOrPseudoInst()) {
                if (const auto *Dbg = dyn_cast<DbgValueInst>(&I)) {
                    SaveName(Dbg->getValue(0), Dbg->getVariable());
                }
            }
#endif
        }
    }
}

MapDebugInfoAnalysis::Result
MapDebugInfoAnalysis::run(Module &M, ModuleAnalysisManager &MAM) {
    Result DebugInfo;
    for (Function &F : M) {
        collectDebugInfo(F, DebugInfo);
    }
    return DebugInfo;
}
