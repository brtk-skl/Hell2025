// Writes the signal and a backtrace to stderr when the game crashes, then lets the system end the process as usual,
// so the exit code and the crash report of macOS stay the same.
#include "CrashLog.h"

#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <execinfo.h>
#include <pthread.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach/mach.h>
#include <sys/ucontext.h>
#endif

namespace {
    constexpr int SIGNALS[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT };
    constexpr int MAX_FRAMES = 64;
    alignas(16) char g_stack[128 * 1024]; // The main thread may have crashed because its own stack is full
    pthread_t g_mainThread;
    void* g_loadAddress = nullptr;
    std::atomic<uintptr_t> g_reportingThread = 0;

    void Print(const char* text) {
        if (write(STDERR_FILENO, text, std::strlen(text)) < 0) return;
    }

    void PrintHex(uintptr_t value) {
        char text[19] = "0x";
        for (int i = 0; i < 16; i++) text[2 + i] = "0123456789abcdef"[(value >> (60 - i * 4)) & 15];
        Print(text);
    }

    const char* Name(int signal) {
        switch (signal) {
            case SIGSEGV: return "SIGSEGV (invalid memory access)";
            case SIGBUS:  return "SIGBUS (invalid memory access)";
            case SIGILL:  return "SIGILL (invalid instruction)";
            case SIGFPE:  return "SIGFPE (arithmetic error)";
            case SIGABRT: return "SIGABRT (aborted)";
            default:      return "signal";
        }
    }

    int CollectFrames(void** frames, void* context) {
    #ifdef __APPLE__
        // backtrace() finds nothing from a signal stack, so start at the registers of the crashed code
        const auto& state = static_cast<ucontext_t*>(context)->uc_mcontext->__ss;
        int count = 0;
        #ifdef __arm64__
        frames[count++] = reinterpret_cast<void*>(__darwin_arm_thread_state64_get_pc(state));
        frames[count++] = reinterpret_cast<void*>(__darwin_arm_thread_state64_get_lr(state));
        void* framePointer = reinterpret_cast<void*>(__darwin_arm_thread_state64_get_fp(state));
        #else
        frames[count++] = reinterpret_cast<void*>(state.__rip);
        void* framePointer = reinterpret_cast<void*>(state.__rbp);
        #endif
        return count + backtrace_from_fp(framePointer, frames + count, MAX_FRAMES - count);
    #else
        return backtrace(frames, MAX_FRAMES);
    #endif
    }

    void Handle(int signal, siginfo_t* info, void* context) {
        const uintptr_t thisThread = reinterpret_cast<uintptr_t>(reinterpret_cast<void*>(pthread_self()));
        uintptr_t reportingThread = 0;
        const bool first = g_reportingThread.compare_exchange_strong(reportingThread, thisThread);
        if (!first && reportingThread != thisThread) {
            for (;;) pause(); // Another thread is already writing its report and ends the process
        }
        if (first) { // Otherwise the report itself crashed: give up on it
            alarm(10); // Never hang here
            Print("\n[CRASH] ");
            Print(Name(signal));
            Print(" at address ");
            PrintHex(reinterpret_cast<uintptr_t>(info->si_addr));
            Print(pthread_equal(pthread_self(), g_mainThread) ? ", main thread" : ", other thread");
            Print(", game loaded at ");
            PrintHex(reinterpret_cast<uintptr_t>(g_loadAddress));
            Print("\n");
            void* frames[MAX_FRAMES];
            backtrace_symbols_fd(frames, CollectFrames(frames, context), STDERR_FILENO);
            Print("[CRASH] end\n");
        }
        struct sigaction action {};
        action.sa_handler = SIG_DFL;
        sigaction(signal, &action, nullptr);
        // Code that crashed runs again after the return and ends the process. A signal that was sent, as by abort(), needs to be sent again.
        if (signal == SIGABRT || info->si_code <= 0) raise(signal);
    }
}

void CrashLog::Install() {
    g_mainThread = pthread_self();
    Dl_info image{};
    if (dladdr(reinterpret_cast<void*>(&CrashLog::Install), &image)) g_loadAddress = image.dli_fbase;
    std::setvbuf(stdout, nullptr, _IOLBF, 1 << 16); // Into a file it would be written in large blocks, and a crash loses the last one

    void* frames[4];
    backtrace(frames, 4); // The first call may allocate memory, which is not safe later on

    stack_t stack{};
    stack.ss_sp = g_stack;
    stack.ss_size = sizeof g_stack;
    sigaltstack(&stack, nullptr);

    struct sigaction action {};
    action.sa_sigaction = Handle;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER;
    for (int signal : SIGNALS) sigaction(signal, &action, nullptr);
}
