/*

███    █▄  ███▄▄▄▄    ▄█        ▄██████▄   ▄█    █▄     ▄████████ ████████▄
███    ███ ███▀▀▀██▄ ███       ███    ███ ███    ███   ███    ███ ███   ▀███
███    ███ ███   ███ ███       ███    ███ ███    ███   ███    █▀  ███    ███
███    ███ ███   ███ ███       ███    ███ ███    ███  ▄███▄▄▄     ███    ███
███    ███ ███   ███ ███       ███    ███ ███    ███ ▀▀███▀▀▀     ███    ███
███    ███ ███   ███ ███       ███    ███ ███    ███   ███    █▄  ███    ███N
███    ███ ███   ███ ███▌    ▄ ███    ███ ███    ███   ███    ███ ███   ▄███
████████▀   ▀█   █▀  █████▄▄██  ▀██████▀   ▀██████▀    ██████████ ████████▀

*/

#include "Hell/Backend/BackEnd.h"
#include "Hell/Logging.h"
#include "Hell/Profiling/CPUProfiler.h"

#include "Unloved/Unloved.h"

#ifndef _WIN32
#include "platform/CrashLog.h"
#include "platform/MemoryGuard.h"
#include <unistd.h>
#endif

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>

#define GLM_FORCE_DEPTH_ZERO_TO_ONE

int main() {
    #ifndef _WIN32
    CrashLog::Install();
    #endif
    std::cout << "\x1B[2J\x1B[H";
    std::cout << "We are all alone on life's journey, held captive by the limitations of human consciousness.\n";

    // Engine Init
    uint32_t maxTextureResolution = 2048;
    WindowedMode windowedMode = WindowedMode::WINDOWED;
    #ifdef __APPLE__
    windowedMode = WindowedMode::FULLSCREEN;
    #endif
    #ifndef _WIN32
    // HELL_WINDOWED=1 starts in a window, HELL_WINDOWED=0 in full screen
    if (const char* value = std::getenv("HELL_WINDOWED")) windowedMode = std::atoi(value) != 0 ? WindowedMode::WINDOWED : WindowedMode::FULLSCREEN;
    MemoryGuard::Start();
    // Lower values save graphics memory, 0 keeps the default
    if (const char* value = std::getenv("HELL_MAX_TEXTURE")) {
        if (const int resolution = std::atoi(value); resolution > 0) maxTextureResolution = uint32_t(resolution);
    }
    #endif
    if (!Hell::BackEnd::Init(API::OPENGL, windowedMode, "Unloved", maxTextureResolution)) {
        return -1;
    }

    // Game Init
    if (!Unloved::Init()) {
        return -1;
    }

    // Program loop
    while (Hell::BackEnd::WindowIsOpen()) {
        ProfilerCPUFrame();

        Hell::BackEnd::BeginFrame();

        Unloved::BeginFrame();
        Unloved::Update();
        Unloved::Render();
        Unloved::EndFrame();

        Hell::BackEnd::EndFrame();
    }

    // Clean Up
    Unloved::CleanUp();
    Hell::BackEnd::CleanUp();

    #ifndef _WIN32
    // Everything is closed and saved. End here, so that no thread of a library runs into objects that exit() destroys.
    std::cout.flush();
    std::fflush(nullptr);
    _exit(0);
    #endif

    return 0;
}
