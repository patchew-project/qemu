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

#include "Error.hpp"
#include "LlvmCompat.hpp"

#include <llvm/ADT/ArrayRef.h>
#include <llvm/ADT/StringRef.h>
#include <llvm/IR/DerivedTypes.h>
#include <llvm/Support/raw_ostream.h>

#include <assert.h>
#include <stdint.h>
#include <utility> // std::pair

// Data representing allowed vector and value sizes.

// Sizes corresponding to a TCGv_i* register.
enum AllowedTcgSize : uint8_t {
    T32 = 32,
    T64 = 64,
    T128 = 128,
};

// Sizes corresponding of allowed LLVM values, operations smaller than
// `AllowedTcgSize` act on these sizes.
enum AllowedLlvmSize : uint8_t {
    I1 = 1,
    I8 = 8,
    I16 = 16,
    I32 = 32,
    I64 = 64,
};

// Despite limiting sizes to an enum, when assigned from runtime values they may
// still differ.
inline bool verifyLlvmSize(AllowedLlvmSize S) {
    switch (S) {
    case I1:
    case I8:
    case I16:
    case I32:
    case I64:
        return true;
    default:
        return false;
    };
}

// Size of an integer value, combining a TCG and LLVM size.
struct ValueSize {
    AllowedTcgSize TcgBitWidth;
    AllowedLlvmSize LlvmBitWidth;

    static llvm::Expected<ValueSize> fromBitWidth(size_t BitWidth) {
        ValueSize Ret;
        if (BitWidth <= 32) {
            Ret.TcgBitWidth = T32;
        } else if (BitWidth <= 64) {
            Ret.TcgBitWidth = T64;
        } else {
            Ret.TcgBitWidth = T128;
        }
        Ret.LlvmBitWidth = (AllowedLlvmSize)BitWidth;
        // There's no runtime sanity checks that an enum is not just any integer
        // value, so verify manually.
        if (verifyLlvmSize(Ret.LlvmBitWidth)) {
            return Ret;
        } else {
            return mkError("Invalid bit width");
        }
    }

    static llvm::Expected<ValueSize> fromLlvmType(const llvm::IntegerType *Ty) {
        return fromBitWidth(Ty->getBitWidth());
    }
};

struct VectorSize {
    uint8_t ElementCount;
    AllowedLlvmSize ElementBitWidth;

    size_t bytes() const { return (ElementCount * ElementBitWidth) / 8; }

    static llvm::Expected<VectorSize> fromLlvmType(llvm::VectorType *Ty) {
        auto *IntTy = llvm::dyn_cast<llvm::IntegerType>(Ty->getElementType());
        if (!IntTy) {
            return mkError(
                "Vectors of non-integer element type not supported!\n");
        }
        VectorSize Ret{
            (uint8_t)compat::getVectorElementCount(Ty),
            (AllowedLlvmSize)IntTy->getBitWidth(),
        };
        // There's no runtime sanity checks that an enum is not just any integer
        // value, so verify manually.
        if (verifyLlvmSize(Ret.ElementBitWidth)) {
            return Ret;
        } else {
            return mkError("Invalid bit width");
        }
    }
};

union TcgSize {
    VectorSize Vec;
    ValueSize Val;
};

// clang-format off
enum TcgKind : uint8_t {
    IrInvalid     = 0,
    IrValue       = 1 << 0, // TCG register value (TCGv_i*)
    IrImmediate   = 1 << 1, // Immediate argument to TCG operation ([u]int*_t)
    IrPtr         = 1 << 2, // TCG host pointer (TCGv_ptr)
    IrPtrToVector = 1 << 3, // Target "gvec" vector (intptr_t)
    IrLabel       = 1 << 4, // TCG label (TCGv_label)
};
// clang-format on

// clang-format off
enum TcgFlag : uint8_t {
    // This `TcgV` represents an inline C expression in `Name` that can be
    // printed upon each use without needing to be defined.  Extends
    // `IrImmediate`-style semantics to the other kinds.
    ConstantExpression = 1 << 0,
    // This `TcgV` is mapped to an argument in the function being translated,
    // take extra care not to clobber.
    MappedToArgument   = 1 << 1,
};
// clang-format on

// Describes a single value to be output in TCG, discriminated by `TcgKind`.
//
// This data is designed to be copied around and each value is identified via a
// unique `Id`, as a result the "same" `TcgV` can take on e.g. different sizes
// at different points in function, which allows one TCG variable to represent
// multiple smaller "logical" LLVM sizes.
//
// TODO:
//
//  * Vectors `IrPtrToVector` are currently split in two, they have a `TcgV`
//    which represents a pointer to the base of the vector, along with an offset
//    in `VectorOffset`.  This is very ad-hoc and not too nice to work with.
//
//  * `TcgV`s are designed to be copied around and therefore need to remain
//    small.  On LLVM 18 for Hexagon roughly ~1.5% out of the 23k `TcgV`s use
//    `VectorOffset`.  Storing it out-of-line makes sense and removes 16-bytes
//    in size.  `Name` on the other hand is used for ~60% of `TcgV` half of
//    those uses are to represent an integer literal.
//
struct TcgV {
    uint16_t Id = 0;
    TcgKind Kind = IrInvalid;
    TcgSize Size;
    uint8_t Flags = 0;
    // When `Kind == PtrToVector`, an inline offset expression is kept in
    // `VectorOffset`.
    llvm::StringRef VectorOffset;
    // `Name` holds A C expression that can be printed when refrerring to this
    // value, can be a variable name copied from debug info, an integer literal,
    // a ternary expression, etc.
    llvm::StringRef Name;

    // Static id used to identify `TcgV`s
    inline static uint16_t IdCounter = 0;
    static void resetId() { IdCounter = 0; }
    static uint16_t getId() { return IdCounter++; }

    // Helper functions for accessing size fields.
    ValueSize intSize() const {
        assert(Kind == IrImmediate or Kind == IrValue);
        return Size.Val;
    }

    VectorSize vecSize() const {
        assert(Kind == IrPtrToVector);
        return Size.Vec;
    }

    bool isSet(TcgFlag F) const { return (Flags & F) != 0; }

    // `IrImmediate` and `ConstantExpression`s can be emitted as is, everything
    // else needs to be defined first these are "temporaries".
    bool isTemp() const {
        return Kind != IrImmediate and !isSet(ConstantExpression);
    }

    // Return as `int` to reduce casts when printing and to ease comparisons.
    int tcgBitWidth() const { return intSize().TcgBitWidth; }
    int llvmBitWidth() const { return intSize().LlvmBitWidth; }

    static TcgV makeVector(VectorSize Size) {
        return TcgV({}, {.Vec = Size}, IrPtrToVector);
    }

    static TcgV makeImmediate(llvm::StringRef Name, ValueSize Size) {
        return TcgV(Name, {.Val = Size}, IrImmediate);
    }

    static TcgV makeTemp(ValueSize Size, TcgKind Kind) {
        return TcgV({}, {.Val = Size}, Kind);
    }

    static TcgV makeConstantExpression(llvm::StringRef Expression,
                                       ValueSize Size, TcgKind Kind) {
        TcgV Tcg(Expression, {.Val = Size}, Kind);
        Tcg.Flags |= ConstantExpression;
        return Tcg;
    }

    static TcgV makeLabel() { return TcgV({}, {.Val = {T32, I32}}, IrLabel); }

    TcgV() = default;

    TcgV(llvm::StringRef Name, TcgSize Size, TcgKind Kind)
        : Id(getId()), Kind(Kind), Size(Size), Name(Name) {}

    // Equality between two values it determined only by the assigned id,
    // consider a 16- to 8-bit truncation:
    //
    //   %1 = trunc i8, i16 %0,
    //
    // which after identity mapping becomes
    //
    //   %1 = call i8 @IdentityMap.i16.i8(i16 %0).
    //
    // Identity mapping will copy the `TcgV` assigned to `%0` to `%1`, but `%1`
    // will retain its `LlvmSize` needed to emit correctly sized operations down
    // the line.  Despite differing in `LlvmSize` both `%0` and `%1` will be
    // emitted as the same TCG value with type `TCGv_i32`.
    bool operator==(const TcgV &Other) const { return Other.Id == Id; }
    bool operator!=(const TcgV &Other) const { return !operator==(Other); }

    // Print out struct fields, useful for debugging.
    void dump(llvm::raw_ostream &Out) const {
        Out << "TcgV " << Id;
        if (!Name.empty()) {
            Out << " (" << Name << ")";
        }
        Out << ":\n";
        Out << "  Kind: ";
        switch (Kind) {
        case IrInvalid:
            Out << "IrInvalid\n";
            break;
        case IrValue:
            Out << "IrValue\n";
            break;
        case IrImmediate:
            Out << "IrImmediate\n";
            break;
        case IrPtr:
            Out << "IrPtr\n";
            break;
        case IrPtrToVector:
            Out << "IrPtrToVector\n";
            break;
        case IrLabel:
            Out << "IrLabel\n";
            break;
        }
        if (Kind == IrPtrToVector) {
            Out << "  VectorElementCount: " << (int)Size.Vec.ElementCount
                << "\n";
            Out << "  VectorElementBitWidth: " << (int)Size.Vec.ElementBitWidth
                << "\n";
        } else {
            Out << "  TcgSize: " << (int)Size.Val.TcgBitWidth << "\n";
            Out << "  LlvmSize: " << (int)Size.Val.LlvmBitWidth << "\n";
        }
        Out << "  Flags: " << llvm::format_hex(Flags, 4) << "\n";
    }
};

// Helper function for verifying that a set of `TcgV` are of acceptable types,
// use with flags like
//
//   assertKinds({{Dst, IrPtr}, {Src, IrValue | IrImmediate}))
//
inline void assertKinds(llvm::ArrayRef<std::pair<const TcgV, uint8_t>> Pairs) {
    for (auto &[Tcg, Flag] : Pairs) {
        assert(Tcg.Kind & Flag);
    }
}
