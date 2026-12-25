// SPDX-License-Identifier: GPL-2.0-or-later
// The SRT walkers' code buffers and ReadConst window copies (srt_walker_code.h, issue #92).
#undef NDEBUG
#include <cassert>
#include <csignal>
#include <cstdio>
#include <vector>
#include <sys/mman.h>
#include <unistd.h>
#include "shader_recompiler/ir/passes/srt_walker_code.h"

using namespace Xbyak::util;
using Walker = void (*)(const u32*, u32*);

static Shader::WalkerCode code;
static int faults;

static void OnFault(int, siginfo_t*, void* context) {
    const void* const at = Common::GetRip(context);
    if (!code.Contains(at) || !Shader::IsWindowCopy(at) || Common::IsWriteError(context)) {
        _exit(3);
    }
    ++faults;
    Shader::FinishWindowCopy(context);
}

// As VisitPointer makes them: a load before the window, the window, a load after it (which needs
// rdi and rsi as they were), and a second window behind those.
static Walker Make(u32 window, size_t* size) {
    Xbyak::CodeGenerator& c = code.For(Shader::WalkerCode::GenerateRoom);
    const auto walker = c.getCurr<Walker>();
    c.push(rdi);
    c.mov(rdi, ptr[rdi]);
    c.mov(r10d, ptr[rdi + 4]);
    c.mov(ptr[rsi + (16 << 2)], r10d);
    Shader::EmitWindowCopy(c, 17, window);
    c.mov(r10d, ptr[rdi + 8]);
    c.mov(ptr[rsi + ((17 + window) << 2)], r10d);
    Shader::EmitWindowCopy(c, 18 + window, 256);
    c.pop(rdi);
    c.mov(r10d, ptr[rdi + 8]);
    c.mov(ptr[rsi], r10d);
    c.ret();
    c.ready();
    *size = c.getCurr() - reinterpret_cast<const u8*>(walker);
    return walker;
}

static void Check(Walker walker, const u32* block, u32 window, u32 readable) {
    struct { const u32* block; u32 tail; } table{block, 0x55AA55AA};
    std::vector<u32> flat(18 + window + 256 + 8, 0xCDCDCDCDu);
    walker(reinterpret_cast<const u32*>(&table), flat.data());
    assert(flat[0] == 0x55AA55AA && flat[16] == block[1] && flat[17 + window] == block[2]);
    for (u32 i = 0; i < window; ++i) {
        assert(flat[17 + i] == (i < readable ? block[i] : 0u));
    }
    for (u32 i = 0; i < 256; ++i) {
        assert(flat[18 + window + i] == (i < readable ? block[i] : 0u));
    }
    for (u32 i = 1; i < 16; ++i) {
        assert(flat[i] == 0xCDCDCDCDu);
    }
    for (size_t i = 18 + window + 256; i < flat.size(); ++i) {
        assert(flat[i] == 0xCDCDCDCDu); // nothing written past the end
    }
}

int main() {
    struct sigaction action{};
    action.sa_sigaction = OnFault;
    action.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &action, nullptr);

    const size_t page = 4096;
    auto* const memory = static_cast<u8*>(mmap(nullptr, 32 * page, PROT_READ | PROT_WRITE,
                                               MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(memory != MAP_FAILED);
    auto* const words = reinterpret_cast<u32*>(memory);
    for (u32 i = 0; i < 32 * page / 4; ++i) {
        words[i] = i * 2654435761u + 1;
    }

    size_t size = 0;
    const Walker walker = Make(8192, &size);
    assert(size < 256); // it was 112 KiB
    Check(walker, words, 8192, 8192);
    Check(walker, words + 3, 8192, 8192); // a block that is not aligned
    size_t small = 0;
    Check(Make(256, &small), words, 256, 256);
    assert(faults == 0);

    // A block whose window runs into unmapped memory, at several places.
    assert(mprotect(memory + 20 * page, 12 * page, PROT_NONE) == 0);
    for (const u32 before : {1024u * 5, 1024u * 5 + 1, 1027u, 8191u, 300u}) {
        faults = 0;
        Check(walker, words + 20 * 1024 - before, 8192, before);
        assert(faults == (before < 256 ? 2 : 1));
    }
    // The same code later finds the memory mapped: nothing was patched away.
    assert(mprotect(memory + 20 * page, 12 * page, PROT_READ | PROT_WRITE) == 0);
    faults = 0;
    Check(walker, words + 20 * 1024 - 300, 8192, 8192);
    assert(faults == 0);

    // Walkers come back from the shader cache as bytes, at another address.
    std::vector<u8> stored(reinterpret_cast<const u8*>(walker),
                           reinterpret_cast<const u8*>(walker) + size);
    std::vector<u8> old_walker(112 * 1024, 0x90); // of the size the old windows had
    size_t loaded = 0;
    for (; loaded < 1000; ++loaded) { // 109 MiB; the one 32 MiB buffer held 292
        Xbyak::CodeGenerator& c = code.For(old_walker.size());
        c.db(old_walker.data(), old_walker.size());
        assert(code.Contains(c.getCurr() - 1));
    }
    assert(code.Buffers() == 4);
    Xbyak::CodeGenerator& c = code.For(stored.size());
    const auto again = c.getCurr<Walker>();
    c.db(stored.data(), stored.size());
    assert(again != walker && code.Contains(reinterpret_cast<const void*>(again)));
    Check(again, words, 8192, 8192);
    Check(walker, words, 8192, 8192); // the first buffer still works
    assert(!code.Contains(memory) && !code.Contains(nullptr));
    std::printf("SRT walker code: window of 8192 dwords in %zu bytes, %zu buffers: pass\n", size,
                code.Buffers());
}
