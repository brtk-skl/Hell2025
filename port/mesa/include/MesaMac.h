// Points the process at the bundled Mesa (Zink on KosmicKrisp).
//
// Call MesaMac::SetupEnvironment() once, before glfwInit(). It only sets
// variables that are not set yet, so a developer can override them.
//
// Needed next to it:
//   - the executable has an LC_RPATH entry for the folder with libEGL.dylib,
//     because stock GLFW 3.4 calls dlopen("libEGL.dylib")
//   - glfwWindowHint(GLFW_CONTEXT_CREATION_API, GLFW_EGL_CONTEXT_API)
#pragma once

#ifdef __APPLE__
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <mach-o/dyld.h>
#include <string>
#include <unistd.h>

namespace MesaMac {

// Folder of the executable, symbolic links resolved.
inline std::string ExecutableDirectory() {
    char path[PATH_MAX];
    char resolved[PATH_MAX];
    uint32_t size = sizeof(path);
    if (_NSGetExecutablePath(path, &size) != 0 || !realpath(path, resolved)) return ".";
    std::string result = resolved;
    return result.substr(0, result.find_last_of('/'));
}

// Returns false if the driver manifest is missing.
inline bool SetupEnvironment() {
    const std::string directory = ExecutableDirectory();
    const std::string candidates[] = {
        directory + "/../Resources/vulkan/icd.d/kosmickrisp_icd.json", // app bundle
        directory + "/mesa/kosmickrisp_icd.json",                      // folder next to the program
    };
    bool found = false;
    for (const std::string& manifest : candidates) {
        if (access(manifest.c_str(), R_OK) != 0) continue;
        // Without this the Vulkan loader would also start other installed
        // drivers, for example a MoltenVK from Homebrew.
        setenv("VK_DRIVER_FILES", manifest.c_str(), 0);
        found = true;
        break;
    }

    // KosmicKrisp has no transform feedback, so Zink only reports OpenGL 2.1.
    // Everything else the game uses is there.
    setenv("MESA_GL_VERSION_OVERRIDE", "4.6", 0);
    setenv("MESA_GLSL_VERSION_OVERRIDE", "460", 0);
    return found || getenv("VK_DRIVER_FILES");
}

} // namespace MesaMac
#endif
