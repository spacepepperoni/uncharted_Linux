// SPDX-FileCopyrightText: Copyright 2026 uncharted_Linux contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <cstring>
#include <memory>
#include <xbyak/xbyak.h>
#include "common/signal_context.h"
#include "common/types.h"

namespace Shader {

/// Linux fork: the memory the SRT walkers' machine code lives in. It was one buffer of 32 MiB: once
/// it was full, xbyak threw "code is too big" at the next shader and nothing caught it (issue #92,
/// U2 chapter 25; upstream's exception 0x20474343 reports). Walkers are never freed and the ones of
/// the shader cache are loaded at every start, so a large enough cache stopped the game at the
/// same place each time. Now another buffer is added instead.
class WalkerCode {
public:
    static constexpr size_t BufferSize = 32u << 20;
    /// Room left in a buffer before a walker of unknown size is generated into it. Flat buffer
    /// offsets are 16-bit: 65535 dwords of ~14 bytes each stay below this.
    static constexpr size_t GenerateRoom = 1u << 20;
    static constexpr size_t MaxBuffers = 64;

    /// The buffer to append a walker of up to `bytes` to. The caller holds the walker mutex.
    Xbyak::CodeGenerator& For(size_t bytes) {
        const size_t used = count.load(std::memory_order_relaxed);
        if (used != 0) {
            Xbyak::CodeGenerator& last = *buffers[used - 1];
            if (last.getSize() + bytes <= BufferSize || used == MaxBuffers) {
                return last;
            }
        }
        buffers[used] = std::make_unique<Xbyak::CodeGenerator>(BufferSize);
        starts[used] = buffers[used]->getCode();
        count.store(used + 1, std::memory_order_release); // the fault handler reads up to here
        return *buffers[used];
    }

    /// Whether `code` is inside a walker buffer. Called from the fault handler: no lock.
    bool Contains(const void* code) const {
        const auto* const at = static_cast<const u8*>(code);
        const size_t used = count.load(std::memory_order_acquire);
        for (size_t i = 0; i < used; ++i) {
            if (at >= starts[i] && at < starts[i] + BufferSize) {
                return true;
            }
        }
        return false;
    }

    size_t Buffers() const {
        return count.load(std::memory_order_acquire);
    }

private:
    std::array<std::unique_ptr<Xbyak::CodeGenerator>, MaxBuffers> buffers{};
    std::array<const u8*, MaxBuffers> starts{};
    std::atomic<size_t> count{0};
};

/// Copies `dwords` dwords from [rdi] to the flat buffer (rsi) at dword `start`: a ReadConst window.
/// It was a load and a store per dword, 112 KiB of code for a window of 8192 (BufferSize held 292
/// of them). Changes rcx, r8 and r9, which a walker's caller does not expect to keep.
inline void EmitWindowCopy(Xbyak::CodeGenerator& c, u32 start, u32 dwords) {
    using namespace Xbyak::util;
    c.mov(r8, rdi);
    c.mov(r9, rsi);
    c.lea(rdi, ptr[rsi + (start << 2)]);
    c.mov(rsi, r8);
    c.mov(ecx, dwords);
    c.rep();
    c.movsd();
    c.mov(rdi, r8);
    c.mov(rsi, r9);
}

/// Whether the instruction at `code` is EmitWindowCopy's copy (rep movsd; no other walker
/// instruction starts like this).
inline bool IsWindowCopy(const void* code) {
    static constexpr u8 RepMovsd[] = {0xF3, 0xA5};
    return std::memcmp(code, RepMovsd, sizeof(RepMovsd)) == 0;
}

/// A window copy that ran into memory the game has not mapped: the rest of the window reads as
/// zero and the walker goes on. (The registers of an interrupted rep movsd say how far it got;
/// with rcx = 0 it is done.) The code is not patched: the next walk may find the block mapped.
inline void FinishWindowCopy(void* context) {
    const Common::StringRegisters regs = Common::GetStringRegisters(context);
    const u64 bytes = *regs.rcx * sizeof(u32);
    std::memset(reinterpret_cast<void*>(*regs.rdi), 0, bytes);
    *regs.rdi += bytes;
    *regs.rsi += bytes;
    *regs.rcx = 0;
}

} // namespace Shader
