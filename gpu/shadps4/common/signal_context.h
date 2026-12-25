// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "common/types.h"

namespace Common {

void* GetXmmPointer(void* ctx, u8 index);

void* GetRip(void* ctx);

void IncrementRip(void* ctx, u64 length);

bool IsWriteError(void* ctx);

/// The registers a string instruction (rep movs) works with, to read or change.
struct StringRegisters {
    u64* rsi;
    u64* rdi;
    u64* rcx;
};
StringRegisters GetStringRegisters(void* ctx);

} // namespace Common