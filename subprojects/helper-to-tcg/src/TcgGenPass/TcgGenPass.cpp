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

#include "TcgGenPass.hpp"
#include "CmdLineCategories.hpp"
#include "Error.hpp"
#include "HelperName.hpp"
#include "LlvmCompat.hpp"
#include "MapAnnotationAnalysis.hpp"
#include "MapDebugInfoAnalysis.hpp"
#include "MapTcgGlobalAnalysis.hpp"
#include "TcgType.hpp"

#include <llvm/ADT/PostOrderIterator.h>
#include <llvm/ADT/SmallBitVector.h>
#include <llvm/ADT/StringRef.h>
#include <llvm/ADT/StringSet.h>
#include <llvm/Analysis/CallGraph.h>
#include <llvm/IR/BasicBlock.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/DerivedTypes.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/Module.h>
#include <llvm/Support/Debug.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/FormatVariadic.h>
#include <llvm/Support/ToolOutputFile.h>
#include <llvm/Support/raw_ostream.h>

#define DEBUG_TYPE "tcg-gen-pass"

using namespace llvm;

static cl::opt<std::string>
    OutputSourceFilename("output-source", cl::desc("output .c file."),
                         cl::init("helper-to-tcg-emitted.c"),
                         cl::cat(CatPipeline));

static cl::opt<std::string>
    OutputHeaderFilename("output-header", cl::desc("output .h file."),
                         cl::init("helper-to-tcg-emitted.h"),
                         cl::cat(CatPipeline));

static cl::opt<std::string> OutputHelpersFilename(
    "output-helpers", cl::desc("output support helper.h file."),
    cl::init("helper-to-tcg-support-helpers.h"), cl::cat(CatPipeline));

static cl::opt<std::string> OutputEnabledFilename(
    "output-enabled", cl::desc("output list of tranlated functions."),
    cl::init("helper-to-tcg-enabled"), cl::cat(CatPipeline));

static cl::opt<std::string> OutputManualFilename(
    "output-manual-call",
    cl::desc(
        "output list of tranlated functions that need to be called manually."),
    cl::init("helper-to-tcg-manual"), cl::cat(CatPipeline));

static cl::opt<bool>
    ErrorOnTranslationFailure("error-on-translation-failure",
                              cl::desc("Abort translation on first failure."),
                              cl::init(false), cl::cat(CatPipeline));

static cl::opt<bool>
    SilentErrors("silent-errors",
                 cl::desc("Don't log failed translations to stderr"),
                 cl::init(false), cl::cat(CatVector));

struct TranslatedFunction {
    StringRef Name;
    StringRef Decl;
    StringRef Code;
    StringRef DispatchCode;
    bool IsHelper = false;
};

static Expected<TranslatedFunction>
translateFunction(Module &M, FunctionAnalysisManager &FAM, Function *F,
                  const TcgGlobalMapTy &TcgGlobals,
                  const AnnotationMapTy &Annotations,
                  const DebugInfoMapTy &DebugInfo) {
    assert(!F->isDeclaration());

    TranslatedFunction TF = {
        .Name = F->getName(),
    };

    {
        // Remove prefix for helper functions to get cleaner emitted names
        TF.IsHelper = consumeHelperPrefix(TF.Name);
    }

    return mkError("Not implemented.");
}

// Backend pass to translate a LLVM IR module to TCG, producing:
//
//   helper-to-tcg-emitted.c          Emitted translated and support function
//                                    definitions.
//   helper-to-tcg-emitted.h          Emitted declarations and `gen_helper_*()`
//                                    overrides.
//   helper-to-tcg-support-helpers.h  Emitted support-helper declarations.
//   helper-to-tcg-enabled            List of successfully translated functions.
//   helper-to-tcg-manual             List of successfully translated functions
//                                    that need to be called manually (not via
//                                    `gen_helper_*()` override).
//
PreservedAnalyses TcgGenPass::run(Module &M, ModuleAnalysisManager &MAM) {
    const auto &Annotations =
        MAM.getResult<MapAnnotationAnalysis>(M).Annotations;
    const auto &DebugInfo = MAM.getResult<MapDebugInfoAnalysis>(M);
    const auto &TcgGlobals = MAM.getResult<MapTcgGlobalAnalysis>(M).Globals;
    auto &CG = MAM.getResult<CallGraphAnalysis>(M);
    auto &FAM =
        MAM.getResult<FunctionAnalysisManagerModuleProxy>(M).getManager();

    // Open files
    std::error_code EC;
    auto OF = sys::fs::OF_TextWithCRLF;
    ToolOutputFile OutSourceFile(OutputSourceFilename, EC, OF);
    ToolOutputFile OutHeaderFile(OutputHeaderFilename, EC, OF);
    ToolOutputFile OutHelpersFile(OutputHelpersFilename, EC, OF);
    ToolOutputFile OutEnabledFile(OutputEnabledFilename, EC, OF);
    ToolOutputFile OutManualFile(OutputManualFilename, EC, OF);
    if (EC) {
        compat::reportFatalUsageError(mkError("Failed to open output files"));
    }
    raw_ostream &OutSource = OutSourceFile.os();
    raw_ostream &OutHeader = OutHeaderFile.os();
    raw_ostream &OutHelpers = OutHelpersFile.os();
    raw_ostream &OutEnabled = OutEnabledFile.os();
    raw_ostream &OutManual = OutManualFile.os();

    // Vector of translation results, order matters, lower indices are emitted
    // higher up in the output file, and may be used by the higher indices.
    SmallVector<TranslatedFunction, 16> TranslatedFunctions;
    // Two sets used for quickly looking up whether or not a function has
    // already been translated, or the translation failed.
    SmallPtrSet<Function *, 16> FailedToTranslateFunction;
    SmallPtrSet<Function *, 16> HasTranslatedFunction;

    // Iterate over and try to translate all non-declaration functions that
    // remain in the module.  Take some care to propagate translation failures
    // deeper in the call-stack to shallower functions.
    for (Function &F : M) {
        if (F.isDeclaration()) {
            continue;
        }

        // Depth first traversal of call graph.  Needed to ensure called
        // functions are translated before the current function.
        CallGraphNode *Node = CG[&F];
        for (auto *N : post_order(Node)) {
            Function *F = N->getFunction();
            // Skip translation of invalid functions or those that have been
            // successfully translated.
            if (!F or F->isDeclaration() or HasTranslatedFunction.contains(F)) {
                continue;
            }

            // If any of the functions callees have failed to translate, fail
            // this one as well.
            if (any_of(*N, [&](const auto &C) {
                    return FailedToTranslateFunction.contains(
                        C.second->getFunction());
                })) {
                FailedToTranslateFunction.insert(F);
                continue;
            }

            // Reset variable IDs for the current function, since al TcgVs are
            // function-local.
            TcgV::resetId();

            auto Translated = translateFunction(M, FAM, F, TcgGlobals,
                                                Annotations, DebugInfo);
            if (!Translated) {
                FailedToTranslateFunction.insert(F);
                if (!SilentErrors) {
                    errs() << "Failed to translate " << F->getName() << " ("
                           << Translated.takeError() << "), skipping callers\n";
                }
                if (ErrorOnTranslationFailure) {
                    return PreservedAnalyses::all();
                }
            } else {
                TranslatedFunctions.push_back(*Translated);
                HasTranslatedFunction.insert(F);
            }
        }
    }

    // Preamble
    OutSource << "#include \"qemu/osdep.h\"\n";
    OutSource << "#include \"qemu/log.h\"\n";
    OutSource << "#include \"cpu.h\"\n";
    OutSource << "#include \"translate.h\"\n";
    OutSource << "#include \"tcg/tcg-op.h\"\n";
    OutSource << "#include \"tcg/tcg-op-gvec.h\"\n";
    OutSource << "#include \"tcg/tcg.h\"\n";
    OutSource << "#include \"tcg/tcg-global-mappings.h\"\n";

    StringRef HeaderPath = OutputHeaderFilename;
    HeaderPath = HeaderPath.substr(HeaderPath.find_last_of('/') + 1);
    OutSource << "#include \"" << HeaderPath << "\"\n";

    // Emit translated functions
    for (auto &TF : TranslatedFunctions) {
        OutSource << '\n' << TF.Code;
        OutHeader << TF.Decl << '\n';
        OutEnabled << TF.Name << '\n';
    }

    OutSourceFile.keep();
    OutHeaderFile.keep();
    OutHelpersFile.keep();
    OutEnabledFile.keep();
    OutManualFile.keep();

    return PreservedAnalyses::all();
}
