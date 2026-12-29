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

#include <llvm/IR/Value.h>
#include <llvm/Support/Error.h>

// Custom LLVM error carrying a `Value` that is serialized lazily on being
// printed.  Serializing a `Value` is increadibly slow and we only want to do
// it when printing, instead of constructing, an error.
class ValueError : public llvm::ErrorInfo<ValueError> {
    std::string Msg;
    const llvm::Value *V;

  public:
    // Required by LLVM to identify a `ValueError`
    inline static char ID;

    ValueError(llvm::StringRef Msg, const llvm::Value *V)
        : Msg(Msg.str()), V(V) {}

    void log(llvm::raw_ostream &OS) const override { OS << Msg << *V; }

    std::error_code convertToErrorCode() const override {
        return llvm::inconvertibleErrorCode();
    }
};

inline llvm::Error mkError(const llvm::StringRef Msg) {
    return llvm::createStringError(llvm::inconvertibleErrorCode(), Msg);
}

inline llvm::Error mkError(const llvm::Twine &Msg, const llvm::Value *V) {
    return llvm::make_error<ValueError>(Msg.str(), V);
}
