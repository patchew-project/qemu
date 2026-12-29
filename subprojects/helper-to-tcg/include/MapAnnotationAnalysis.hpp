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

#include "llvm/IR/Module.h"
#include <llvm/ADT/DenseMap.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/PassManager.h>
#include <llvm/Support/Format.h>
#include <llvm/Support/raw_ostream.h>
#include <stdint.h>

namespace llvm {
class Function;
}

// Different kind of function annotations which control the behaviour
// of helper-to-tcg.
enum class ArgumentAnnotation : uint8_t {
    // Declares a list of arguments as immediates
    Immediate = 1 << 0,
    // Declares a list of arguments as vectors, represented by offsets into
    // the CPU state
    PtrToVector = 1 << 1,
};

constexpr uint8_t ArgumentMask = (1 << 2) - 1;
constexpr uint8_t MaxArgumentCount = 2;
static_assert(((uint8_t)ArgumentAnnotation::Immediate |
               (uint8_t)ArgumentAnnotation::PtrToVector) == ArgumentMask);

// Different kind of function annotations which control the behaviour
// of helper-to-tcg.
enum class FunctionAnnotation : uint8_t {
    // Function should be translated.
    HelperToTcg = 1 << 0,
    // Return value of function is an immediate.
    ReturnsImmediate = 1 << 1,
    // Forward `DisasContext` to translated function.
    ForwardContext = 1 << 2,
};

// Annotation data which may be attached to a function
class Annotations {
    // Packed per-argument flags, if we run out of fields in the below integer
    // annotations will silently be dropped.  We do this to keep the size of
    // `Annotations` at most 128-bits since they're stored inline in a
    // `DenseMap`, `SmallVector<uint8_t, 0>` with no backing storage is 24
    // bytes.
    uint64_t ArgumentAnnotations = 0;
    // Flag of function annotations, fields defined by `FunctionsAnnotations`.
    uint8_t FunctionAnnotations = 0;

  public:
    // Getters and setters for annotations flags.

    bool validArgumentIndex(size_t Index) const {
        return Index < 8 * sizeof(ArgumentAnnotations) / MaxArgumentCount;
    }

    uint8_t getArgFlag(size_t Index) const {
        const uint8_t NumFields = MaxArgumentCount;
        if (!validArgumentIndex(Index)) {
            return 0;
        }
        return (ArgumentAnnotations >> NumFields * Index) & ArgumentMask;
    }

    void set(FunctionAnnotation FA) { FunctionAnnotations |= (uint8_t)FA; }

    void set(size_t Index, ArgumentAnnotation AA) {
        const uint8_t NumFields = MaxArgumentCount;
        assert(validArgumentIndex(Index));
        ArgumentAnnotations |= (uint64_t)AA << NumFields * Index;
    }

    bool isSet(FunctionAnnotation FA) const {
        return (FunctionAnnotations & (uint8_t)FA) != 0;
    }

    bool isSet(size_t Index, ArgumentAnnotation AA) const {
        uint8_t Flag = getArgFlag(Index);
        return (Flag & (uint8_t)AA) != 0;
    }

    // Pretty printing debug information
    void dump(llvm::raw_ostream &Out) const {
        Out << "Annotations:\n";
        Out << "  Function: " << llvm::format_hex(FunctionAnnotations, 4)
            << "\n";
        Out << "  Argument: " << llvm::format_hex(ArgumentAnnotations, 10)
            << "\n";
    }
};

// Mapping from functions to annotations, this is the main structure to be used
// by other parts of the codebase when referencing annotations, filled out by
// `MapAnnotationAnalysis`.
static_assert(sizeof(Annotations) <= 16);
using AnnotationMapTy = llvm::DenseMap<llvm::Function *, Annotations>;

inline bool isForwardDecl(const AnnotationMapTy &Annotations,
                          const llvm::Function *F) {
    if (F and F->isDeclaration()) {
        auto It = Annotations.find(F);
        if (It != Annotations.end()) {
            return It->second.isSet(FunctionAnnotation::HelperToTcg);
        }
    }
    return false;
}

class MapAnnotationAnalysis
    : public llvm::AnalysisInfoMixin<MapAnnotationAnalysis> {
    friend llvm::AnalysisInfoMixin<MapAnnotationAnalysis>;
    static llvm::AnalysisKey Key;

  public:
    struct Result {
        AnnotationMapTy Annotations;

        // Make sure our mapped data persist across invalidations.
        bool invalidate(llvm::Module &, const llvm::PreservedAnalyses &,
                        llvm::ModuleAnalysisManager::Invalidator &) {
            return false;
        }
    };

    Result run(llvm::Module &M, llvm::ModuleAnalysisManager &MAM);
};
