// Counts graphics memory, logs how much memory the game uses and stops the game before it uses up the machine.
//   HELL_MEMORY_LIMIT=5000   limit in MB (0 or not set: no limit)
//   HELL_MEMORY_REPORT=1     also list the largest textures and buffers
#include "MemoryGuard.h"

#include <glad/gl.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include <unistd.h>
#ifdef __APPLE__
#include <mach/mach.h>
#include <malloc/malloc.h>
#include <sys/sysctl.h>
#endif

namespace {
    struct Entry { size_t bytes; std::string what; };
    std::mutex g_mutex;
    auto& g_textures = *new std::unordered_map<GLuint, Entry>; // Never freed: the watcher thread runs until the very end
    auto& g_buffers = *new std::unordered_map<GLuint, Entry>;
    size_t g_textureBytes = 0, g_bufferBytes = 0;

    PFNGLTEXTURESTORAGE2DPROC g_storage2D;
    PFNGLTEXTURESTORAGE3DPROC g_storage3D;
    PFNGLNAMEDBUFFERSTORAGEPROC g_bufferStorage;
    PFNGLNAMEDBUFFERDATAPROC g_bufferData;
    PFNGLDELETETEXTURESPROC g_deleteTextures;
    PFNGLDELETEBUFFERSPROC g_deleteBuffers;

    double BytesPerPixel(GLenum format) {
        switch (format) {
            case GL_COMPRESSED_RGB_S3TC_DXT1_EXT: case GL_COMPRESSED_RGBA_S3TC_DXT1_EXT: case GL_COMPRESSED_RED_RGTC1: return 0.5;
            case GL_COMPRESSED_RGBA_S3TC_DXT3_EXT: case GL_COMPRESSED_RGBA_S3TC_DXT5_EXT: case GL_COMPRESSED_RG_RGTC2:
            case GL_COMPRESSED_RGBA_BPTC_UNORM: case GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM:
            case GL_COMPRESSED_RGB_BPTC_SIGNED_FLOAT: case GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT: return 1;
            case GL_R8: case GL_R8UI: return 1;
            case GL_RG8: case GL_R16F: case GL_R16: return 2;
            case GL_RGBA16F: case GL_RG32F: case GL_RG32UI: case GL_RGBA16: case GL_DEPTH32F_STENCIL8: return 8;
            case GL_RGBA32F: case GL_RGBA32UI: case GL_RGB32F: return 16;
            default: return 4;
        }
    }

    void Add(std::unordered_map<GLuint, Entry>& map, size_t& total, GLuint id, size_t bytes, std::string what) {
        std::lock_guard lock(g_mutex);
        if (auto it = map.find(id); it != map.end()) { total -= it->second.bytes; map.erase(it); }
        if (bytes == 0) return;
        total += bytes;
        map[id] = { bytes, std::move(what) };
    }

    void AddTexture(GLuint id, GLsizei levels, GLenum format, double width, double height, double depth) {
        double bytes = 0;
        for (double w = width, h = height; levels-- > 0; w = std::max(1.0, w / 2), h = std::max(1.0, h / 2)) bytes += w * h * depth * BytesPerPixel(format);
        char what[96];
        std::snprintf(what, sizeof what, "%.0fx%.0fx%.0f format 0x%x", width, height, depth, format);
        Add(g_textures, g_textureBytes, id, size_t(bytes), what);
    }

    void GLAD_API_PTR Storage2D(GLuint id, GLsizei levels, GLenum format, GLsizei width, GLsizei height) {
        g_storage2D(id, levels, format, width, height);
        AddTexture(id, levels, format, width, height, 1);
    }
    void GLAD_API_PTR Storage3D(GLuint id, GLsizei levels, GLenum format, GLsizei width, GLsizei height, GLsizei depth) {
        g_storage3D(id, levels, format, width, height, depth);
        AddTexture(id, levels, format, width, height, depth);
    }
    void GLAD_API_PTR BufferStorage(GLuint id, GLsizeiptr size, const void* data, GLbitfield flags) {
        g_bufferStorage(id, size, data, flags);
        Add(g_buffers, g_bufferBytes, id, size_t(size), "buffer");
    }
    void GLAD_API_PTR BufferData(GLuint id, GLsizeiptr size, const void* data, GLenum usage) {
        g_bufferData(id, size, data, usage);
        Add(g_buffers, g_bufferBytes, id, size_t(size), "buffer (upload)");
    }
    void GLAD_API_PTR DeleteTextures(GLsizei count, const GLuint* ids) {
        for (GLsizei i = 0; i < count; i++) Add(g_textures, g_textureBytes, ids[i], 0, {});
        g_deleteTextures(count, ids);
    }
    void GLAD_API_PTR DeleteBuffers(GLsizei count, const GLuint* ids) {
        for (GLsizei i = 0; i < count; i++) Add(g_buffers, g_bufferBytes, ids[i], 0, {});
        g_deleteBuffers(count, ids);
    }

    size_t UsedMB() {
    #ifdef __APPLE__
        task_vm_info_data_t info{};
        mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
        if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) != KERN_SUCCESS) return 0;
        return size_t(info.phys_footprint >> 20);
    #else
        long pages = 0, resident = 0;
        if (FILE* f = std::fopen("/proc/self/statm", "r")) { if (std::fscanf(f, "%ld %ld", &pages, &resident) != 2) resident = 0; std::fclose(f); }
        return size_t(resident) * size_t(sysconf(_SC_PAGESIZE)) >> 20;
    #endif
    }

    // macOS: 1 normal, 2 warning, 4 critical
    int MemoryPressure() {
    #ifdef __APPLE__
        int level = 1;
        size_t size = sizeof level;
        if (sysctlbyname("kern.memorystatus_vm_pressure_level", &level, &size, nullptr, 0) == 0) return level;
    #endif
        return 1;
    }

    void Report() {
        std::lock_guard lock(g_mutex);
        std::map<std::string, std::pair<size_t, int>> groups;
        for (auto* map : { &g_textures, &g_buffers })
            for (auto& [id, e] : *map) { auto& g = groups[map == &g_buffers ? e.what + " " + std::to_string(e.bytes >> 20) + " MB" : e.what]; g.first += e.bytes; g.second++; }
        std::vector<std::pair<std::string, std::pair<size_t, int>>> list(groups.begin(), groups.end());
        std::sort(list.begin(), list.end(), [](auto& a, auto& b) { return a.second.first > b.second.first; });
        for (size_t i = 0; i < list.size() && i < 40; i++)
            std::fprintf(stderr, "[MEMORY]   %6zu MB  %4d x %s\n", list[i].second.first >> 20, list[i].second.second, list[i].first.c_str());
    }

    // What the memory consists of, from macOS itself. Goes to the log.
    void SystemReport() {
    #ifdef __APPLE__
        std::fflush(nullptr);
        const std::string pid = std::to_string(getpid());
        if (std::system(("/usr/bin/footprint -p " + pid + " 1>&2; /usr/bin/vmmap -summary " + pid + " 1>&2").c_str()) != 0) std::fprintf(stderr, "[MEMORY] footprint failed\n");
    #endif
    }

    // Loading frees a lot of small blocks, which macOS would keep for the game
    void ReturnFreeMemory() {
    #ifdef __APPLE__
        malloc_zone_pressure_relief(nullptr, 0);
    #endif
    }

    void Watch(size_t limit, bool report) {
        bool systemReport = false;
        size_t logged = 0;
        int critical = 0;
        for (int tick = 0;; tick++) {
            const size_t used = UsedMB();
            const int pressure = MemoryPressure();
            if (tick % 8 == 0 && (tick < 240 || pressure >= 2)) ReturnFreeMemory();
            if (report && !systemReport && tick >= 160) { systemReport = true; SystemReport(); }
            critical = pressure >= 4 ? critical + 1 : 0;
            if (used > logged + 250 || used + 250 < logged || tick % 120 == 0) {
                logged = used;
                std::fprintf(stderr, "[MEMORY] %d s: %zu MB used, textures %zu MB, buffers %zu MB, pressure %d\n", tick / 4, used, g_textureBytes >> 20, g_bufferBytes >> 20, pressure);
                if (report && tick % 120 == 0) Report();
            }
            if (limit != 0 && (used > limit || critical >= 12)) { // critical for 3 seconds
                std::fprintf(stderr, "[MEMORY] Stopped: %zu MB used, limit %zu MB, pressure %d\n", used, limit, pressure);
                Report();
                if (report && pressure < 4) SystemReport();
                std::fflush(nullptr);
                _exit(77);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
    }
}

void MemoryGuard::Start() {
    const char* limit = std::getenv("HELL_MEMORY_LIMIT");
    std::thread(Watch, limit ? size_t(std::max(0, std::atoi(limit))) : 0, std::getenv("HELL_MEMORY_REPORT") != nullptr).detach();
}

bool MemoryGuard::LowMemory() {
    static const bool low = std::getenv("HELL_LOW_MEMORY") != nullptr;
    return low;
}

void MemoryGuard::HookOpenGL() {
    g_storage2D = glad_glTextureStorage2D;         glad_glTextureStorage2D = Storage2D;
    g_storage3D = glad_glTextureStorage3D;         glad_glTextureStorage3D = Storage3D;
    g_bufferStorage = glad_glNamedBufferStorage;   glad_glNamedBufferStorage = BufferStorage;
    g_bufferData = glad_glNamedBufferData;         glad_glNamedBufferData = BufferData;
    g_deleteTextures = glad_glDeleteTextures;      glad_glDeleteTextures = DeleteTextures;
    g_deleteBuffers = glad_glDeleteBuffers;        glad_glDeleteBuffers = DeleteBuffers;
}
