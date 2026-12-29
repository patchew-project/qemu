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

#include "Error.hpp"
#include "HelperName.hpp"
#include "LlvmCompat.hpp"
#include "MapAnnotationAnalysis.hpp"
#include "MapDebugInfoAnalysis.hpp"
#include "MapTcgGlobalAnalysis.hpp"
#include "PrepareForOptPass.hpp"
#include "PrepareForTcgPass.hpp"
#include "TcgGenPass.hpp"
#include "VectorLayout.hpp"

#include <llvm/Analysis/AliasAnalysis.h>
#include <llvm/Analysis/CGSCCPassManager.h>
#include <llvm/Analysis/LoopAnalysisManager.h>
#include <llvm/Analysis/TargetTransformInfo.h>
#include <llvm/CodeGen/BasicTTIImpl.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/PassManager.h>
#include <llvm/IR/Verifier.h>
#include <llvm/IRReader/IRReader.h>
#include <llvm/InitializePasses.h>
#include <llvm/Linker/Linker.h>
#include <llvm/Pass.h>
#include <llvm/PassRegistry.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Support/CommandLine.h>
#include <llvm/Support/Debug.h>
#include <llvm/Support/FormatVariadic.h>
#include <llvm/Support/InitLLVM.h>
#include <llvm/Support/MathExtras.h>
#include <llvm/Support/SourceMgr.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/ToolOutputFile.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/TargetParser/Triple.h>
#include <llvm/Transforms/Scalar/DCE.h>
#include <llvm/Transforms/Scalar/SROA.h>

#define DEBUG_TYPE "pipeline"

using namespace llvm;

cl::OptionCategory CatPipeline("Pipeline Options");
cl::OptionCategory CatQemu("QEMU Integration Options");
cl::OptionCategory CatVector("Vector Layout Options");
cl::OptionCategory CatBranch("User Branch Integration Options");
cl::OptionCategory CatBackend("Backend Options");

cl::opt<std::string>
    HelperPrefix("helper-prefix",
                 cl::desc("Prefix of target helper names, e.g. "
                          "\"target_hexagon_\" for "
                          "\"target_hexagon_helper_A2_add\""),
                 cl::init(""), cl::cat(CatPipeline));

static cl::opt<std::string> InputFile(cl::Positional,
                                      cl::desc("[input LLVM module]"),
                                      cl::cat(CatPipeline));

// Debug options
#ifndef NDEBUG
static cl::opt<bool> Debug("debug", cl::desc("Enable debug logging (slow)"),
                           cl::init(false), cl::cat(CatPipeline));
static cl::opt<std::string>
    DebugOnly("debug-only",
              cl::desc("Enable debug logging for a specific pass"),
              cl::init(""), cl::cat(CatPipeline));
#endif

static llvm::cl::opt<bool> VecForceBigEndian(
    "vec-force-big-endian",
    cl::desc("Force emission of vector operations as if on a big-endian host."),
    cl::init(false), cl::cat(CatVector));

static llvm::cl::opt<size_t>
    VecBlockBytes("vec-block-bytes",
                  cl::desc("Sets the size of the host-endian blocks vector "
                           "used to represent target vectors."),
                  cl::init(64), cl::cat(CatVector));

static llvm::cl::opt<LanePreference> VecLane0(
    "vec-lane-0",
    cl::desc("Set whether lane 0 is treated as the high- or low-end "
             "bytes of the vector blocks ([most|least]-significant)."),
    cl::values(clEnumVal(LeastSignificant,
                         "Vector lane 0 is in the least-significant bytes"),
               clEnumVal(MostSignificant,
                         "Vector lane 0 is in the most-significant bytes")),
    cl::init(LeastSignificant), cl::cat(CatVector));

// Define a TargetTransformInfo (TTI) subclass, this allows for overriding
// common per-llvm-target information expected by other LLVM passes, such
// as the width of the largest scalar/vector registers.  Needed for consistent
// behaviour across different hosts.
class TcgTTI : public BasicTTIImplBase<TcgTTI> {
    friend class BasicTTIImplBase<TcgTTI>;

    // We need to provide ST, TLI, getST(), getTLI()
    const TargetSubtargetInfo *ST;
    const TargetLoweringBase *TLI;

    const TargetSubtargetInfo *getST() const { return ST; }
    const TargetLoweringBase *getTLI() const { return TLI; }

  public:
    // Initialize ST and TLI from the target machine, e.g. if we're
    // targeting x86 we'll get the Subtarget and TargetLowering to
    // match that architechture.
    TcgTTI(TargetMachine *TM, Function const &F)
        : BasicTTIImplBase(TM, F.getParent()->getDataLayout()),
          ST(TM->getSubtargetImpl(F)), TLI(ST->getTargetLowering()) {}

    TypeSize getRegisterBitWidth(TargetTransformInfo::RegisterKind K) const {
        switch (K) {
        case TargetTransformInfo::RGK_Scalar:
            // We pretend we always support 64-bit registers
            return TypeSize::getFixed(64);
        case TargetTransformInfo::RGK_FixedWidthVector:
            // We pretend we always support 2048-bit vector registers
            return TypeSize::getFixed(2048);
        case TargetTransformInfo::RGK_ScalableVector:
            return TypeSize::getScalable(0);
        default:
            abort();
        }
    }
};

int main(int argc, char **argv) {
    InitLLVM X(argc, argv);
    cl::HideUnrelatedOptions(
        {&CatPipeline, &CatQemu, &CatVector, &CatBranch, &CatBackend});
    InitializeAllTargets();
    InitializeAllTargetMCs();
    PassRegistry &Registry = *PassRegistry::getPassRegistry();
    initializeCore(Registry);
    initializeScalarOpts(Registry);
    initializeVectorization(Registry);
    initializeAnalysis(Registry);
    initializeTransformUtils(Registry);
    initializeInstCombine(Registry);
    initializeTarget(Registry);

    cl::ParseCommandLineOptions(argc, argv);

    // Enable debug logging, -debug and -debug-only are normally provided by
    // LLVMs default debug options, but since we want to hide most default
    // options and keep them visible during a debug build it's easiest to add
    // them back manually
#ifndef NDEBUG
    DebugFlag = Debug;
    if (!DebugOnly.empty()) {
        setCurrentDebugType(DebugOnly.c_str());
    }
#endif

    if (!isPowerOf2_32(VecBlockBytes) or VecBlockBytes < 8) {
        compat::reportFatalUsageError(mkError(
            formatv("--{0} must be a power-of-two and at least 8 bytes.",
                    VecBlockBytes.ArgStr)
                .str()));
    }

    LLVMContext Context;
    SMDiagnostic Err;
    std::unique_ptr<Module> M = parseIRFile(InputFile, Err, Context);

    // After we have a module we can get the data layout and determine host
    // endianness.
    VectorLayout VL = {
        .HostBigEndian = VecForceBigEndian or M->getDataLayout().isBigEndian(),
        .Lane0 = VecLane0,
        .BlockBytes = VecBlockBytes,
    };

    // Create a new TargetMachine to represent a TCG target,
    // we use x86_64 as a base and derive from that using a
    // TargetTransformInfo to provide allowed scalar and vector
    // register sizes.
    Triple ModuleTriple("x86_64-pc-unknown");
    assert(ModuleTriple.getArch());
    TargetMachine *TM = compat::getTargetMachine(ModuleTriple);

    PipelineTuningOptions PTO;
    PassBuilder PB(TM, PTO, std::nullopt);
    LoopAnalysisManager LAM;
    FunctionAnalysisManager FAM;
    CGSCCAnalysisManager CGAM;
    ModuleAnalysisManager MAM;

    // Register our TargetIrAnalysis pass using our own TTI
    FAM.registerPass([&] {
        return TargetIRAnalysis(
            [&TM](const Function &F) -> TargetIRAnalysis::Result {
                return compat::makeTTI<TcgTTI>(TM, F);
            });
    });

    MAM.registerPass([] { return MapAnnotationAnalysis(); });
    MAM.registerPass([] { return MapDebugInfoAnalysis(); });
    MAM.registerPass([] { return MapTcgGlobalAnalysis(); });

    // Register other default LLVM Analyses
    PB.registerFunctionAnalyses(FAM);
    PB.registerModuleAnalyses(MAM);
    PB.registerLoopAnalyses(LAM);
    PB.registerCGSCCAnalyses(CGAM);
    PB.crossRegisterProxies(LAM, FAM, CGAM, MAM);

    ModulePassManager MPM;

    //
    // Start by Filtering out functions we don't want to translate,
    // following by a pass that removes `noinline`s that are inserted
    // by clang on -O0.
    //

    {
        FunctionPassManager FPM;
        FPM.addPass(SROAPass(SROAOptions::ModifyCFG));
        MPM.addPass(createModuleToFunctionPassAdaptor(std::move(FPM)));
    }

    // Force the TCG global mapping pass to run early, even if it's only used
    // by later passes, as the backing global data may be removed by
    // optimizations.
    MPM.addPass(RequireAnalysisPass<MapTcgGlobalAnalysis, Module>());
    MPM.addPass(PrepareForOptPass());
    // Force `MapDebugInfoAnalysis` to run before any optimization passes can
    // discard debug info.
    MPM.addPass(RequireAnalysisPass<MapDebugInfoAnalysis, Module>());

    //
    // Run a -O2 optimization pass.  Prefer -O2 compared to -O3 as it's a
    // smaller pipeline and tend to produces smaller code, which in TCG
    // corresponds to smaller TBs.
    //

    // Optimization passes
    MPM.addPass(PB.buildModuleSimplificationPipeline(OptimizationLevel::O2,
                                                     ThinOrFullLTOPhase::None));
    MPM.addPass(PB.buildModuleOptimizationPipeline(OptimizationLevel::O2, {}));

    //
    // Next, we run our final transformations, including removing phis and our
    // own instruction combining that prioritizes instructions that map more
    // easily to TCG.
    //

    MPM.addPass(PrepareForTcgPass(VL));
    MPM.addPass(VerifierPass());
    {
        FunctionPassManager FPM;
        FPM.addPass(DCEPass());
        MPM.addPass(createModuleToFunctionPassAdaptor(std::move(FPM)));
    }

    //
    // Finally we run a backend pass that converts from LLVM IR to TCG,
    // and emits the final code.
    //

    MPM.addPass(TcgGenPass(VL));

    MPM.run(*M.get(), MAM);

    return 0;
}
