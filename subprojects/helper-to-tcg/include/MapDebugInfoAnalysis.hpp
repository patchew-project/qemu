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

#include <llvm/ADT/StringRef.h>
#include <llvm/IR/PassManager.h>
#include <llvm/IR/ValueMap.h>
#include <memory>

namespace llvm {
class Value;
}

// Variable names improve generated code, while base type names identify
// pointers to structs mapped to TCG globals. The latter are required for
// translation because opaque LLVM pointers do not carry the C type name.
// StringRefs refer to debug metadata fields which have the same lifetime as
// the LLVMContext and survive optimizations and deletions of values.
struct DebugInfo {
    llvm::StringRef VarName;
    llvm::StringRef BaseTypeName;
};

class DebugInfoMapTy {
    using MapTy = llvm::ValueMap<const llvm::Value *, DebugInfo>;
    // ValueMap cannot be moved because its callbacks refer to the map itself.
    // Keep it at a stable address while the analysis result is moved.
    std::unique_ptr<MapTy> Map = std::make_unique<MapTy>();

  public:
    DebugInfo &operator[](const llvm::Value *V) { return (*Map)[V]; }
    MapTy::const_iterator find(const llvm::Value *V) const {
        return Map->find(V);
    }
    MapTy::const_iterator end() const { return Map->end(); }

    // Helper to get the variable name from debug info associated with a particular
    // value, or default construct an empty name.
    llvm::StringRef getVarName(const llvm::Value *V) const {
        auto It = find(V);
        if (It != end()) {
            return It->second.VarName;
        }
        return {};
    }

    // Make sure our debug info map persists across invalidations.
    bool invalidate(llvm::Module &, const llvm::PreservedAnalyses &,
                    llvm::ModuleAnalysisManager::Invalidator &) {
        return false;
    }
};

class MapDebugInfoAnalysis : public llvm::AnalysisInfoMixin<MapDebugInfoAnalysis> {
    friend llvm::AnalysisInfoMixin<MapDebugInfoAnalysis>;
    static llvm::AnalysisKey Key;

  public:
    using Result = DebugInfoMapTy;
    Result run(llvm::Module &M, llvm::ModuleAnalysisManager &MAM);
};
