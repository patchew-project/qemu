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

#include "PseudoInst.hpp"
#include "LlvmCompat.hpp"

#include <llvm/ADT/DenseMap.h>
#include <llvm/ADT/Twine.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/Instructions.h>
#include <llvm/Support/Casting.h>

using namespace llvm;

// Converts llvm `Type`s to a string representation
// that can be embedded in function names for basic overloading.
//
// Ex.
//
//      [8 x i8] -> "a8xi8"
//      <128 x i8> -> "v128xi8"
//
// LLVM has an implementation of a similar function used by intrinsics,
// called `getMangledTypeStr`, but it's not exposed.
static std::string getMangledTypeStr(Type *Ty) {
    std::string TypeStr = "";
    llvm::raw_string_ostream TypeStream(TypeStr);
    switch (Ty->getTypeID()) {
    case Type::ArrayTyID: {
        auto *ArrayTy = cast<ArrayType>(Ty);
        std::string ElementStr = getMangledTypeStr(ArrayTy->getElementType());
        TypeStream << "a" << ArrayTy->getNumElements() << "x" << ElementStr;
    } break;
    case Type::FixedVectorTyID: {
        auto *VecTy = cast<VectorType>(Ty);
        uint32_t ElementCount = compat::getVectorElementCount(VecTy);
        std::string ElementStr = getMangledTypeStr(VecTy->getElementType());
        TypeStream << "v" << ElementCount << "x" << ElementStr;
    } break;
    case Type::StructTyID: {
        auto *StructTy = cast<StructType>(Ty);
        TypeStream << StructTy->getName();
    } break;
    case Type::IntegerTyID: {
        auto *IntTy = cast<IntegerType>(Ty);
        TypeStream << "i" << IntTy->getBitWidth();
    } break;
    case Type::PointerTyID: {
        TypeStream << "p";
    } break;
    default:
        abort();
    }
    return TypeStream.str();
}

// Match LLVM type against `PseudoIntsArg`.
static void assertMatchingType(PseudoInst::Arg Expected, Type *Ty) {
    const Type::TypeID Id = Ty->getTypeID();
    switch (Expected) {
    case PseudoInst::ArgAny:
        return;
    case PseudoInst::ArgInt:
        assert(Id == Type::IntegerTyID);
        return;
    case PseudoInst::ArgVec:
        assert(Id == Type::FixedVectorTyID);
        return;
    case PseudoInst::ArgPtr:
        assert(Id == Type::PointerTyID);
        return;
    case PseudoInst::ArgLabel:
        // Labels are passed through `BlockAddress`
        assert(Id == Type::PointerTyID);
        return;
    case PseudoInst::ArgVoid:
        assert(Id == Type::VoidTyID);
        return;
    default:
        abort();
    };
}

namespace PseudoInst {

// Prefix to append to all pseudo instruction call sites, to avoid any
// accidental overlap with input code.
static constexpr const char *Prefix = "h2t.";

// Define an array `PseudoInstName[]`, indexed by `PseudoInst::ID` and mapping
// to a string representation of the enum.
#define PSEUDO_INST_DEF(name, ret, args) #name,
static const char *PseudoInstName[] = {
#include "PseudoInst.inc"
};
#undef PSEUDO_INST_DEF

// Define an array `PseudoInstArgTypes[]` indexed by `PseudoInst::ID` and
// mapping to an array of `PseudoInst::Arg` representing allowed argument types.
#define PSEUDO_INST_ARGVEC(...) {__VA_ARGS__}

#define PSEUDO_INST_DEF(name, ret, args) args,
static const SmallVector<Arg, 6> PseudoInstArgTypes[] = {
#include "PseudoInst.inc"
};
#undef PSEUDO_INST_DEF
#undef PSEUDO_INST_ARGVEC

// Access functions into the static defined above.

const char *name(ID Inst) { return PseudoInstName[Inst]; }

uint8_t argCount(ID Inst) { return PseudoInstArgTypes[Inst].size(); }

llvm::ArrayRef<Arg> argTypes(ID Inst) { return PseudoInstArgTypes[Inst]; }

// Functions for creating and mapping between PseudoInst::ID <-> Function *.

llvm::FunctionCallee createFunction(llvm::Module *M, ID Inst,
                                    llvm::Type *RetType,
                                    llvm::ArrayRef<llvm::Type *> ArgTypes) {
    ArrayRef<Arg> PArgTypes = argTypes(Inst);
    assert(PArgTypes.size() == ArgTypes.size());
    for (size_t I = 0; I < ArgTypes.size(); ++I) {
        assertMatchingType(PArgTypes[I], ArgTypes[I]);
    }

    auto *FT = llvm::FunctionType::get(RetType, ArgTypes, false);

    std::string FnName{Prefix};
    FnName += PseudoInstName[Inst];
    if (!RetType->isVoidTy()) {
        FnName += ".";
        FnName += getMangledTypeStr(RetType);
    }
    for (llvm::Type *Ty : ArgTypes) {
        if (Ty->isLabelTy()) {
            continue;
        }
        FnName += ".";
        FnName += getMangledTypeStr(Ty);
    }

    return M->getOrInsertFunction(FnName, FT);
}

llvm::CallInst *createCall(IRBuilder<> &Builder, ID Inst, llvm::Type *RetType,
                           llvm::ArrayRef<llvm::Value *> Values) {
    Module *M = Builder.GetInsertBlock()->getModule();
    SmallVector<Type *, 8> ArgTypes;
    for (Value *V : Values) {
        ArgTypes.push_back(V->getType());
    }

    FunctionCallee Fn = createFunction(M, Inst, RetType, ArgTypes);
    return Builder.CreateCall(Fn, Values);
}

static ID lookupIDByName(StringRef Name) {
    if (!Name.consume_front(Prefix)) {
        return Invalid;
    }
    StringRef Base = Name.take_until([](char C) { return C == '.'; });
    return StringSwitch<ID>(Base)
#define PSEUDO_INST_DEF(name, ret, args) .Case(#name, name)
#include "PseudoInst.inc"
#undef PSEUDO_INST_DEF
        .Default(Invalid);
}

ID fromCall(const CallInst *Call) {
    const Function *F = Call->getCalledFunction();
    return F ? lookupIDByName(F->getName()) : Invalid;
}

} // namespace PseudoInst
