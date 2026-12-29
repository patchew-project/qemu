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

#include <llvm/ADT/SmallVector.h>
#include <llvm/IR/PassManager.h>

namespace llvm {
class BasicBlock;
class Function;
class Module;
} // namespace llvm

using LinearBlocks = llvm::SmallVector<llvm::BasicBlock *, 16>;

// Return an array of basic blocks representing the final ordering of blocks.
// Simple optimizations which in one way or another break the IR will be
// included here as a part of the backend pass.
LinearBlocks linearizeAndOptimizeBlocks(llvm::Function &F);
