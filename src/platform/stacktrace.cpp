/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025-2026 The TokTok team.
 */

#include "stacktrace.h"

#include <QDebug>

#include <cstring>
#include <cxxabi.h> // __cxa_demangle (GNU-like dependency)

#ifdef QTOX_USE_LIBUNWIND
#define UNW_LOCAL_ONLY
#include <dlfcn.h>
#include <libunwind.h>

namespace {
void describe(unw_cursor_t& cursor, int number, Stacktrace::detail::Callback* callback, void* userdata)
{
    unw_word_t offset, pc;
    unw_get_reg(&cursor, UNW_REG_IP, &pc);
    char name[256];
    unw_get_proc_name(&cursor, name, sizeof(name), &offset);

    Dl_info info;
    if (dladdr(reinterpret_cast<void*>(pc), &info) == 0) {
        callback(userdata, Stacktrace::Frame{number, pc, "", name, offset});
        return;
    }

    const auto base = pc - reinterpret_cast<uintptr_t>(info.dli_fbase);
    callback(userdata, Stacktrace::Frame{number, base, info.dli_fname, name, offset});
}
} // namespace

void Stacktrace::detail::process(Stacktrace::detail::Callback* callback, void* userdata)
{
    unw_cursor_t cursor;
    unw_context_t context;

    unw_getcontext(&context);
    unw_init_local(&cursor, &context);

    for (int i = 0; unw_step(&cursor) > 0; ++i) {
        describe(cursor, i, callback, userdata);
    }
}

void Stacktrace::detail::processInterrupted(const void* context,
                                            Stacktrace::detail::Callback* callback, void* userdata)
{
    unw_cursor_t cursor;
    unw_init_local2(&cursor, static_cast<unw_context_t*>(const_cast<void*>(context)),
                    UNW_INIT_SIGNAL_FRAME);

    int i = 0;
    do {
        describe(cursor, i++, callback, userdata);
    } while (unw_step(&cursor) > 0);
}
#elif defined(Q_OS_MACOS) || defined(__GLIBC__)
#include <algorithm>
#include <dlfcn.h>
#include <execinfo.h>
#include <sys/ucontext.h>

namespace {
constexpr int maxFrames = 256;

void describe(void* const* begin, void* const* end, Stacktrace::detail::Callback* callback,
              void* userdata)
{
    for (int i = 0; begin + i != end; ++i) {
        const auto pc = reinterpret_cast<uintptr_t>(begin[i]);
        Dl_info info;
        if (dladdr(begin[i], &info) == 0) {
            callback(userdata, Stacktrace::Frame{i, pc, "<binary>", "<function>", 0});
            continue;
        }

        const auto base = pc - reinterpret_cast<uintptr_t>(info.dli_fbase);
        // Without a symbol, the offset would be the address in memory.
        const auto offset =
            info.dli_saddr != nullptr ? pc - reinterpret_cast<uintptr_t>(info.dli_saddr) : 0;
        callback(userdata, Stacktrace::Frame{i, base, info.dli_fname, info.dli_sname, offset});
    }
}
} // namespace

void Stacktrace::detail::process(Stacktrace::detail::Callback* callback, void* userdata)
{
    void* frames[maxFrames];
    describe(frames, frames + backtrace(frames, maxFrames), callback, userdata);
}

void Stacktrace::detail::processInterrupted(const void* context,
                                            Stacktrace::detail::Callback* callback, void* userdata)
{
    void* frames[maxFrames];
#ifdef Q_OS_MACOS
    // backtrace() follows the frame pointers from the handler, and loses the
    // interrupted frame at the signal trampoline. We follow them from the
    // interrupted frame instead: macOS code always keeps frame pointers.
    const auto& state = static_cast<const ucontext_t*>(context)->uc_mcontext->__ss;
#ifdef __x86_64__
    const uintptr_t pc = state.__rip;
    const uintptr_t fp = state.__rbp;
#else
    const uintptr_t pc = __darwin_arm_thread_state64_get_pc(state);
    const uintptr_t fp = __darwin_arm_thread_state64_get_fp(state);
#endif
    frames[0] = reinterpret_cast<void*>(pc);
    const int size = 1 + backtrace_from_fp(reinterpret_cast<void*>(fp), frames + 1, maxFrames - 1);
    describe(frames, frames + size, callback, userdata);
#else
    uintptr_t pc = 0;
#ifdef __x86_64__
    pc = static_cast<const ucontext_t*>(context)->uc_mcontext.gregs[REG_RIP];
#elif defined(__aarch64__)
    pc = static_cast<const ucontext_t*>(context)->uc_mcontext.pc;
#else
    std::ignore = context;
#endif
    // backtrace() steps over the signal handler to the interrupted frame, so we
    // start there, or at the handler if we can't find it.
    void** const end = frames + backtrace(frames, maxFrames);
    void* const* const interrupted = std::find(&frames[0], end, reinterpret_cast<void*>(pc));
    describe(interrupted != end ? interrupted : &frames[0], end, callback, userdata);
#endif
}
#else
void Stacktrace::detail::process(Stacktrace::detail::Callback* callback, void* userdata)
{
    std::ignore = callback;
    std::ignore = userdata;
}

void Stacktrace::detail::processInterrupted(const void* context,
                                            Stacktrace::detail::Callback* callback, void* userdata)
{
    std::ignore = context;
    std::ignore = callback;
    std::ignore = userdata;
}
#endif

namespace {
struct FreeDeleter
{
    Q_DECL_UNUSED
    void operator()(char* ptr) const
    {
        std::free(ptr);
    }
};
using char_ptr = std::unique_ptr<char, FreeDeleter>;

const char* pathBasename(const char* path)
{
    const char* base = std::strrchr(path, '/');
    return (base != nullptr) ? base + 1 : path;
}

char_ptr demangle(const char* name)
{
    int status;
    char_ptr demangled{abi::__cxa_demangle(name, nullptr, nullptr, &status)};
    if (status == 0) {
        return demangled;
    }

    return char_ptr{strdup(name != nullptr ? name : "<unknown>")};
}
} // namespace

QDebug Stacktrace::operator<<(QDebug dbg, const Stacktrace::Frame& frame)
{
    return dbg.nospace().noquote()
           << "    #" << frame.number << " 0x" << QString::number(frame.base, 16) << " in "
           << demangle(frame.function).get() << "+0x" << QString::number(frame.offset, 16) << " ("
           << pathBasename(frame.object) << ")";
}
