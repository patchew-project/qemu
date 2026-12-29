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

#include "LinearizeBlocks.hpp"
#include "MapAnnotationAnalysis.hpp"
#include "MapDebugInfoAnalysis.hpp"
#include "MapTcgGlobalAnalysis.hpp"
#include "TcgEmit.hpp"
#include "TcgType.hpp"

#include <llvm/ADT/SmallSet.h>
#include <llvm/ADT/StringRef.h>
#include <llvm/IR/BasicBlock.h>
#include <llvm/IR/Instructions.h>
#include <llvm/Support/Error.h>

//
// Value Mapping
//
// Data structures and functions needed for mapping various LLVM `Value`s to
// `TcgV`s.
//

namespace llvm {
class Function;
}

// Flags reprensting common special cases for function return values, used when
// emitted TCG to produce better output.
// clang-format off
enum TempAllocationFlags {
    SkipReturnMov     = 1 << 0,
    ReturnsImmediate  = 1 << 1,
    ReturnsValue      = 1 << 2,

    HasReturn = (ReturnsImmediate | ReturnsValue),
};
// clang-format on

// Main data structure responsible for holding mappings between LLVM `Value`s
// and `TcgV`s for a function being translated.
struct TempAllocationData {
    // Mapping of LLVM Values to the corresponding TcgV
    llvm::DenseMap<const llvm::Value *, TcgV> Map;

    // Whether or not the final mov in an instruction can safely
    // be ignored or not.
    uint8_t flags = 0;
    TcgV ReturnValue;

    bool hasReturnValue() const { return flags & HasReturn; }

    TcgV map(const llvm::Value *V, const TcgV &T) {
        return Map.try_emplace(V, T).first->second;
    }
};

// Helper to deal with idiosyncrasies of operands().
inline const llvm::iterator_range<llvm::User::const_op_iterator>
getOperands(const llvm::Instruction *const I) {
    switch (I->getOpcode()) {
    case Instruction::GetElementPtr:
        return llvm::cast<llvm::GetElementPtrInst>(I)->operands();
    case Instruction::Call:
        return llvm::cast<llvm::CallInst>(I)->args();
    default:
        return I->operands();
    }
}

// Map arguments of function `F` to `TcgV`.
//
// Defined in MapArguments.cpp
llvm::Error mapArguments(const llvm::Function &F,
                         const AnnotationMapTy &AnnotationMap,
                         const DebugInfoMapTy &DebugInfo,
                         TempAllocationData &TAD);

// Pass over linearized `Blocks`, mapping immediates and constant expressions to
// `TcgV`.  Builds composite constant expressions as well, such as a ternary
// operator on immediate arguments.
//
// Defined in MapConstantExpressions.cpp
llvm::Error propagateConstantExpressions(const LinearBlocks &Blocks,
                                         const AnnotationMapTy &AnnotationMap,
                                         const DebugInfoMapTy &DebugInfo,
                                         const TcgGlobalMapTy &TcgGlobals,
                                         TempAllocationData &TAD, CEmitter &CE);

// TCG register allocation pass over linearized `Blocks`, mapping `Value *`s to
// `TcgV` for non-constant-expression types.
//
// Defined in MapTemporaries.cpp
llvm::Error allocateTemporaries(const LinearBlocks &Blocks,
                                const AnnotationMapTy &AnnotationMap,
                                const DebugInfoMapTy &DebugInfo,
                                const llvm::Type *RetTy,
                                TempAllocationData &TAD);

// Pass over linearized `Blocks` emitting TCG code for each instruction.
//
// Defined MapTcgOperations.cpp
llvm::Error mapTcgOperations(const LinearBlocks &Blocks,
                             const AnnotationMapTy &AnnotationMap,
                             const TempAllocationData &TAD, TcgEmitter &TE,
                             CEmitter &CE);
