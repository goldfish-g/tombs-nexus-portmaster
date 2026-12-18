// Logs a backtrace when the launcher crashes, as offsets into the binary,
// which addr2line on the unstripped build turns into source lines.

#include "crash.h"

#include <dlfcn.h>
#include <execinfo.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void on_crash(const int sig)
{
    void *frames[48];
    const int count = backtrace(frames, 48);
    char line[256];
    int length = snprintf(line, sizeof(line), "CRASH signal %d (%s), %d frames:\n", sig, strsignal(sig), count);
    write(STDERR_FILENO, line, (size_t)length);
    for (int i = 0; i < count; i++) {
        Dl_info info;
        if (dladdr(frames[i], &info) && info.dli_fname != NULL) {
            length = snprintf(line, sizeof(line), "  #%d %s+0x%lx\n", i, info.dli_fname,
                              (unsigned long)((char *)frames[i] - (char *)info.dli_fbase));
        } else {
            length = snprintf(line, sizeof(line), "  #%d %p\n", i, frames[i]);
        }
        write(STDERR_FILENO, line, (size_t)length);
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

void Crash_Install(void)
{
    // Loads libgcc's unwinder now, not inside the handler.
    void *warm[1];
    backtrace(warm, 1);
    const int signals[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT };
    for (size_t i = 0; i < sizeof(signals) / sizeof(signals[0]); i++) {
        signal(signals[i], on_crash);
    }
}
