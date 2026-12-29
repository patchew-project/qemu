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

#include <llvm/ADT/SmallString.h>
#include <llvm/ADT/StringRef.h>
#include <llvm/ADT/Twine.h>
#include <llvm/Support/Allocator.h>
#include <llvm/Support/FormatVariadic.h>
#include <llvm/Support/StringSaver.h>
#include <llvm/Support/raw_ostream.h>

#include <initializer_list>
#include <string.h> // for memcpy

//
// StringBuilder
//
// Provides bulk creation, storage, and lifetime management of strings.
//
class StringBuilder {
    llvm::BumpPtrAllocator Alloc;
    llvm::StringSaver Saver{Alloc};

  public:
    StringBuilder() = default;
    StringBuilder(const StringBuilder &) = delete;
    StringBuilder &operator=(const StringBuilder &) = delete;

    llvm::StringRef save(llvm::StringRef S) { return Saver.save(S); }
    llvm::StringRef save(const llvm::Twine &T) { return Saver.save(T); }

    template <typename... Ts>
    llvm::StringRef format(const char *Fmt, Ts &&...Vals) {
        return save(llvm::formatv<Ts...>(Fmt, std::forward<Ts>(Vals)...));
    }

    void reset() { Alloc.Reset(); }
};

//
// Stream wrapper around a StringBuilder, allowing easy formatting and saving of
// strings through
//
//   StringRef Str = (StringStream(SB) << "uint" << Size << "_t").ref();
//
class StringStream : public llvm::raw_ostream {
    StringBuilder &SB;
    llvm::SmallString<128> Buf;

    void write_impl(const char *P, size_t N) override { Buf.append(P, P + N); }
    uint64_t current_pos() const override { return Buf.size(); }

  public:
    explicit StringStream(StringBuilder &SB)
        : raw_ostream(/*unbuffered=*/true), SB(SB) {}

    template <typename T> StringStream &operator<<(T &&V) {
        static_cast<llvm::raw_ostream &>(*this) << std::forward<T>(V);
        return *this;
    }

    llvm::StringRef ref() { return SB.save(Buf.str()); }
};
