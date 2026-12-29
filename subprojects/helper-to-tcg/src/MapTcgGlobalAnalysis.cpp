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

#include "MapTcgGlobalAnalysis.hpp"
#include "CmdLineCategories.hpp"
#include "Error.hpp"
#include "LlvmCompat.hpp"

#include <llvm/IR/Constants.h>
#include <llvm/IR/GlobalVariable.h>
#include <llvm/IR/Module.h>

using namespace llvm;
using Result = MapTcgGlobalAnalysis::Result;

AnalysisKey MapTcgGlobalAnalysis::Key;

static cl::opt<std::string> TcgGlobalMappingsName(
    "tcg-global-mappings",
    cl::desc("Name of global cpu_mappings[] used for mapping accesses"
             "into a struct to TCG globals"),
    cl::init("mappings"), cl::cat(CatQemu));

static StringRef parseCString(Constant *C) {
    auto *GV = dyn_cast<GlobalVariable>(C);
    if (!GV->getType()->isPointerTy() or !GV->hasInitializer()) {
        return {};
    }
    auto *Str = dyn_cast<ConstantDataArray>(GV->getInitializer());
    if (!Str or !Str->isCString()) {
        return {};
    }
    return Str->getAsCString();
}

static Expected<Result> parseTcgMappingsStruct(Module &M) {
    Result Mappings;
    auto &ResultTcgGlobalMap = Mappings.Globals;
    auto &TypeIndexMap = Mappings.TypeIndexMap;
    auto *Map = M.getGlobalVariable(TcgGlobalMappingsName,
                                    /* AllowInternal= */ true);
    if (!Map) {
        return Mappings;
    }

    // In case the `tcg_global_mappings` array is empty,
    // casting to `ConstantArray` will fail, even though it's a
    // `[0 x %struct.cpu_tcg_mapping]`.
    auto *MapElems = dyn_cast<ConstantArray>(Map->getOperand(0));
    if (!MapElems) {
        return Mappings;
    }

    for (auto Row : MapElems->operand_values()) {
        // parse struct cpu_tcg_mapping from QEMU,
        // this must be in sync with the struct definition in
        // include/tcg/tcg-global-mappings.h
        //
        // TODO: We don't check for padding elements here, an alternative is to
        //       use debug info and offsets.
        //
        auto *ConstRow = dyn_cast<ConstantStruct>(Row);
        if (!ConstRow) {
            return mkError("invalid cpu_tcg_mapping[] given ", Row);
        }
        if (ConstRow->getNumOperands() < 8) {
            return mkError(
                "cpu_tcg_mapping may have drifted, different element count ",
                Row);
        }

        // 1st field should be a C string with the name of the destination
        //     TCG variable.
        const StringRef CodeStr = parseCString(ConstRow->getOperand(0));
        if (CodeStr.empty()) {
            return mkError(
                "invalid cpu_tcg_mapping: field 1 expected C string");
        }

        // 2nd field is unused by helper-to-tcg.

        // 3rd field should be a C string with the name of the base struct
        //     being mapped from, e.g. "CPUArchState" when mapping "env".
        const StringRef TypeNameStr = parseCString(ConstRow->getOperand(2));
        if (TypeNameStr.empty()) {
            return mkError(
                "invalid cpu_tcg_mapping: field 3 expected C string");
        }

        // 4th field is unused by helper-to-tcg.

        // 5th field should be the integer offset of the source field being
        //     mapped.
        auto *Offset = dyn_cast<ConstantInt>(ConstRow->getOperand(4));
        if (!Offset) {
            return mkError(
                "invalid cpu_tcg_mapping: field 5 expected constant integer");
        }

        // 6th field should be the stride in bytes of the source field being
        //     mapped, only useful for array types.
        auto *Stride = dyn_cast<ConstantInt>(ConstRow->getOperand(5));
        if (!Stride) {
            return mkError(
                "invalid cpu_tcg_mapping: field 6 expected constant integer");
        }

        // 7th field should be the number of elements in the source field being
        //     mapped, only useful for array types.
        auto *NumElements = dyn_cast<ConstantInt>(ConstRow->getOperand(6));
        if (!NumElements) {
            return mkError(
                "invalid cpu_tcg_mapping: field 7 expected constant integer");
        }

        // 8th field is the TCG type of the destination variable, must
        //     be TCG_TYPE_I32 or TCG_TYPE_I64.
        auto *TcgType = dyn_cast<ConstantInt>(ConstRow->getOperand(7));
        if (!TcgType) {
            return mkError(
                "invalid cpu_tcg_mapping: field 8 expected constant integer");
        }
        const uint8_t TypeVal = TcgType->getLimitedValue();
        if (TypeVal != 0 and TypeVal != 1) {
            return mkError(Twine("invalid cpu_tcg_mapping: Mapped variable ")
                               .concat(CodeStr)
                               .concat(" must be a 32/64-bit integer")
                               .str());
        }
        const unsigned SizeInBits = 8 * (4 << TypeVal);

        if (auto It = TypeIndexMap.find(TypeNameStr);
            It == TypeIndexMap.end()) {
            TypeIndexMap[TypeNameStr] = ResultTcgGlobalMap.size();
            ResultTcgGlobalMap.emplace_back();
        }

        const size_t Index = TypeIndexMap[TypeNameStr];
        ResultTcgGlobalMap[Index][Offset->getLimitedValue()] = {
            CodeStr.str(),
            SizeInBits,
            NumElements->getLimitedValue(),
            Stride->getLimitedValue(),
        };
    }
    return Mappings;
}

MapTcgGlobalAnalysis::Result
MapTcgGlobalAnalysis::run(Module &M, ModuleAnalysisManager &MAM) {
    Expected<Result> Mappings = parseTcgMappingsStruct(M);
    if (!Mappings) {
        compat::reportFatalUsageError(Mappings.takeError());
    }
    return *Mappings;
}
