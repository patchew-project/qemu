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

#include "MapAnnotationAnalysis.hpp"
#include "Error.hpp"

#include <llvm/IR/Constants.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/Module.h>
#include <llvm/Support/Debug.h>

#define DEBUG_TYPE "map-annotation"

using namespace llvm;

AnalysisKey MapAnnotationAnalysis::Key;

static Error parseAnnotationStr(Annotations &Ann, StringRef Str,
                                size_t NumArgs) {
    Str = Str.trim();

    // Function annotations, single string annotations.
    if (Str == "helper-to-tcg") {
        Ann.set(FunctionAnnotation::HelperToTcg);
        return Error::success();
    } else if (Str == "returns-immediate") {
        Ann.set(FunctionAnnotation::ReturnsImmediate);
        return Error::success();
    } else if (Str == "forward-context") {
        Ann.set(FunctionAnnotation::ForwardContext);
        return Error::success();
    }

    // Argument annotations, string followed by argument indices,
    // such as:
    //
    //  "immediate: 0, 1, 2".
    //
    ArgumentAnnotation AA;
    if (Str.consume_front("immediate")) {
        AA = ArgumentAnnotation::Immediate;
    } else if (Str.consume_front("ptr-to-vector")) {
        AA = ArgumentAnnotation::PtrToVector;
    } else {
        return mkError("Unknown annotation");
    }

    // parse the comma separated list of argument indices.
    if (!Str.consume_front(":")) {
        return mkError("Expected \":\"");
    }
    Str = Str.ltrim(' ');
    do {
        Str = Str.ltrim(' ');
        size_t I = 0;
        if (Str.consumeInteger(10, I) or I >= NumArgs or
            !Ann.validArgumentIndex(I)) {
            return mkError("Annotation has out of bounds argument index");
        }
        Ann.set(I, AA);
    } while (Str.consume_front(","));

    if (!Str.empty()) {
        return mkError(Twine("Annotation string not empty post parsing: ")
                           .concat(Str)
                           .str());
    }

    return Error::success();
}

using Result = MapAnnotationAnalysis::Result;
static Result collectAnnotations(Module &M) {
    Result Res;
    // `cast` is used over `dyn_cast` here to assert that the structure of
    //
    //     llvm.global.annotation
    //
    // is what we expect.

    GlobalVariable *GA = M.getGlobalVariable("llvm.global.annotations");
    if (!GA) {
        return Res;
    }

    // Get the metadata which is stored in the first op
    auto *CA = cast<ConstantArray>(GA->getOperand(0));
    // Loop over metadata
    for (Value *CAOp : CA->operands()) {
        auto *Struct = cast<ConstantStruct>(CAOp);
        assert(Struct->getNumOperands() >= 2);

        Function *F = cast<Function>(Struct->getOperand(0));
        ConstantDataArray *AnnData =
            cast<ConstantDataArray>(Struct->getOperand(1)->getOperand(0));

        StringRef AnnStr = AnnData->getAsString();
        AnnStr = AnnStr.substr(0, AnnStr.size() - 1);
        Annotations Ann = Res.Annotations[F];
        if (auto Err = parseAnnotationStr(Ann, AnnStr, F->arg_size()); Err) {
            errs() << "Failed to parse annotation: \"" << Err
                   << "\" for function " << F->getName() << "\n";
            continue;
        }
        Res.Annotations[F] = Ann;
    }

    LLVM_DEBUG({
        for (auto &P : Res.Annotations) {
            dbgs() << "Annotations for " << P.first->getName() << "\n";
            P.second.dump(dbgs());
        }
    });

    return Res;
}

MapAnnotationAnalysis::Result
MapAnnotationAnalysis::run(Module &M, ModuleAnalysisManager &MAM) {
    return collectAnnotations(M);
}
