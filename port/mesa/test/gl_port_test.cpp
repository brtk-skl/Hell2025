// Checks the OpenGL features Hell2025 needs on the bundled Mesa.
// Exits with the number of failed required checks (at most 100).
//
//   gl_port_test [--frames N] [--screenshot file.png] [--hold SECONDS] [--no-window-checks]

#include <glad/gl.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "MesaMac.h"

using std::string;
using std::vector;

// ------------------------------------------------------------------ helpers

static int g_failed = 0;
static int g_optionalFailed = 0;
static int g_passed = 0;
static int g_glErrors = 0;

static string Format(const char* format, ...) {
    char text[1024];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    return text;
}

static bool Check(bool ok, const string& name, const string& detail = "", bool required = true) {
    if (ok) g_passed++;
    else if (required) g_failed++;
    else g_optionalFailed++;
    printf("[%s] %s%s%s\n", ok ? " OK " : required ? "FAIL" : "MISS", name.c_str(), detail.empty() ? "" : ": ", detail.c_str());
    fflush(stdout);
    return ok;
}

static void Section(const char* name) {
    printf("\n== %s\n", name);
    fflush(stdout);
}

static void PostCall(void*, const char* name, GLADapiproc, int, ...) {
    const GLenum error = glad_glGetError();
    if (error != GL_NO_ERROR) {
        g_glErrors++;
        printf("       GL error 0x%04x in %s\n", error, name);
    }
}

static void GLAPIENTRY DebugMessage(GLenum, GLenum type, GLuint, GLenum severity, GLsizei, const GLchar* message, const void*) {
    if (severity == GL_DEBUG_SEVERITY_NOTIFICATION || type == GL_DEBUG_TYPE_PERFORMANCE || type == GL_DEBUG_TYPE_OTHER) return;
    static int count = 0;
    if (count++ < 40) printf("       GL debug: %s\n", message);
}

static GLuint Program(std::initializer_list<std::pair<GLenum, string>> stages, const char* name) {
    const GLuint program = glCreateProgram();
    bool ok = true;
    for (const auto& [type, body] : stages) {
        const string source = "#version 460 core\n" + body;
        const char* text = source.c_str();
        const GLuint shader = glCreateShader(type);
        glShaderSource(shader, 1, &text, nullptr);
        glCompileShader(shader);
        GLint status = 0;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &status);
        if (!status) {
            char log[4096] = "";
            glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
            printf("       %s, stage 0x%04x: %s\n", name, type, log);
            ok = false;
        }
        glAttachShader(program, shader);
        glDeleteShader(shader);
    }
    if (ok) {
        glLinkProgram(program);
        GLint status = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &status);
        if (!status) {
            char log[4096] = "";
            glGetProgramInfoLog(program, sizeof(log), nullptr, log);
            printf("       %s, link: %s\n", name, log);
            ok = false;
        }
    }
    if (!ok) {
        glDeleteProgram(program);
        return 0;
    }
    return program;
}

static GLuint Buffer(size_t size, const void* data = nullptr, GLbitfield flags = GL_DYNAMIC_STORAGE_BIT) {
    GLuint buffer = 0;
    glCreateBuffers(1, &buffer);
    glNamedBufferStorage(buffer, (GLsizeiptr)size, data, flags);
    return buffer;
}

static GLuint Texture2D(GLenum format, int width, int height, int levels = 1) {
    GLuint texture = 0;
    glCreateTextures(GL_TEXTURE_2D, 1, &texture);
    glTextureStorage2D(texture, levels, format, width, height);
    glTextureParameteri(texture, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTextureParameteri(texture, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    return texture;
}

struct Pixel {
    uint8_t r, g, b, a;
};

static string Text(Pixel p) {
    return Format("(%d %d %d %d)", p.r, p.g, p.b, p.a);
}

static bool Near(Pixel a, Pixel b, int tolerance = 2) {
    return abs(a.r - b.r) <= tolerance && abs(a.g - b.g) <= tolerance && abs(a.b - b.b) <= tolerance && abs(a.a - b.a) <= tolerance;
}

// Color target of a size, optionally with a depth/stencil texture.
struct Target {
    GLuint fbo = 0, color = 0, depth = 0;
    int width, height;

    Target(int w, int h, GLenum depthFormat = GL_NONE, GLenum colorFormat = GL_RGBA8) : width(w), height(h) {
        glCreateFramebuffers(1, &fbo);
        color = Texture2D(colorFormat, w, h);
        glNamedFramebufferTexture(fbo, GL_COLOR_ATTACHMENT0, color, 0);
        if (depthFormat != GL_NONE) {
            depth = Texture2D(depthFormat, w, h);
            const bool stencil = depthFormat == GL_DEPTH32F_STENCIL8 || depthFormat == GL_DEPTH24_STENCIL8;
            glNamedFramebufferTexture(fbo, stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT, depth, 0);
        }
        const GLenum status = glCheckNamedFramebufferStatus(fbo, GL_FRAMEBUFFER);
        if (status != GL_FRAMEBUFFER_COMPLETE) Check(false, "framebuffer complete", Format("0x%04x", status));
    }
    ~Target() {
        glDeleteFramebuffers(1, &fbo);
        glDeleteTextures(1, &color);
        if (depth) glDeleteTextures(1, &depth);
    }
    void Bind() {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glViewport(0, 0, width, height);
    }
    void Clear(float r = 0, float g = 0, float b = 0, float a = 0) {
        const float value[4] = {r, g, b, a};
        glClearNamedFramebufferfv(fbo, GL_COLOR, 0, value);
    }
    vector<Pixel> Read() {
        vector<Pixel> pixels((size_t)width * height);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
        glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        return pixels;
    }
};

static const string kFullscreenVertex = R"(
out vec2 uv;
void main() {
    uv = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
)";

static bool HasExtension(const char* name) {
    GLint count = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &count);
    for (GLint i = 0; i < count; i++) {
        if (!strcmp((const char*)glGetStringi(GL_EXTENSIONS, i), name)) return true;
    }
    return false;
}

static bool WritePng(const string& path, int width, int height, const vector<Pixel>& bottomUp) {
    // Deflate without compression, so no library is needed.
    vector<uint8_t> raw;
    for (int y = height - 1; y >= 0; y--) {
        raw.push_back(0);
        for (int x = 0; x < width; x++) {
            const Pixel& p = bottomUp[(size_t)y * width + x];
            raw.insert(raw.end(), {p.r, p.g, p.b});
        }
    }
    static uint32_t table[256];
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
        table[n] = c;
    }
    FILE* file = fopen(path.c_str(), "wb");
    if (!file) return false;
    const auto be32 = [](uint32_t v) { return std::array<uint8_t, 4>{uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)}; };
    const auto chunk = [&](const char* type, const vector<uint8_t>& data) {
        fwrite(be32((uint32_t)data.size()).data(), 1, 4, file);
        vector<uint8_t> body(type, type + 4);
        body.insert(body.end(), data.begin(), data.end());
        uint32_t crc = 0xffffffffu;
        for (uint8_t byte : body) crc = table[(crc ^ byte) & 255] ^ (crc >> 8);
        fwrite(body.data(), 1, body.size(), file);
        fwrite(be32(crc ^ 0xffffffffu).data(), 1, 4, file);
    };
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, file);
    vector<uint8_t> header;
    for (uint8_t b : be32((uint32_t)width)) header.push_back(b);
    for (uint8_t b : be32((uint32_t)height)) header.push_back(b);
    header.insert(header.end(), {8, 2, 0, 0, 0});
    chunk("IHDR", header);
    vector<uint8_t> z = {0x78, 0x01};
    uint32_t a = 1, b = 0;
    for (uint8_t byte : raw) {
        a = (a + byte) % 65521;
        b = (b + a) % 65521;
    }
    for (size_t offset = 0; offset < raw.size(); offset += 65535) {
        const size_t size = std::min<size_t>(65535, raw.size() - offset);
        z.push_back(offset + size == raw.size());
        z.push_back(size & 255);
        z.push_back(size >> 8);
        z.push_back(~size & 255);
        z.push_back((~size >> 8) & 255);
        z.insert(z.end(), raw.begin() + offset, raw.begin() + offset + size);
    }
    for (uint8_t v : be32((b << 16) | a)) z.push_back(v);
    chunk("IDAT", z);
    chunk("IEND", {});
    return fclose(file) == 0;
}

// --------------------------------------------------------- compressed blocks

struct BitWriter {
    std::array<uint8_t, 16> data{};
    int position = 0;
    void Put(uint32_t value, int bits) {
        for (int i = 0; i < bits; i++, position++) {
            if (value >> i & 1) data[position / 8] |= 1 << (position % 8);
        }
    }
};

// BC7 mode 6 with equal end points: every texel is color * 2 + 1.
static std::array<uint8_t, 16> Bc7(int r7, int g7, int b7, int a7) {
    BitWriter w;
    w.Put(1 << 6, 7);
    for (int value : {r7, g7, b7, a7}) {
        w.Put(value, 7);
        w.Put(value, 7);
    }
    w.Put(1, 1);
    w.Put(1, 1);
    return w.data;
}

// BC6H mode 11 (10 bit end points, no delta) with equal end points.
static std::array<uint8_t, 16> Bc6h(int r10, int g10, int b10) {
    BitWriter w;
    w.Put(3, 5);
    for (int i = 0; i < 2; i++) {
        w.Put(r10, 10);
        w.Put(g10, 10);
        w.Put(b10, 10);
    }
    return w.data;
}

static float Bc6hValue(int endpoint10) {
    const uint32_t half = ((((uint32_t)endpoint10 << 16) + 0x8000) >> 10) * 31 >> 6;
    const int exponent = half >> 10 & 31;
    const float mantissa = (half & 1023) / 1024.0f;
    return exponent ? std::ldexp(1.0f + mantissa, exponent - 15) : std::ldexp(mantissa, -14);
}

static std::array<uint8_t, 8> Bc1(uint16_t rgb565) {
    return {uint8_t(rgb565), uint8_t(rgb565 >> 8), uint8_t(rgb565), uint8_t(rgb565 >> 8), 0, 0, 0, 0};
}

static vector<uint8_t> Repeat(const vector<uint8_t>& block, int count) {
    vector<uint8_t> result;
    for (int i = 0; i < count; i++) result.insert(result.end(), block.begin(), block.end());
    return result;
}

template <size_t N>
static vector<uint8_t> Vec(const std::array<uint8_t, N>& a) {
    return vector<uint8_t>(a.begin(), a.end());
}

static GLuint CompressedTexture(GLenum format, const vector<uint8_t>& block) {
    const GLuint texture = Texture2D(format, 16, 16);
    const vector<uint8_t> data = Repeat(block, 16);
    glCompressedTextureSubImage2D(texture, 0, 0, 0, 16, 16, format, (GLsizei)data.size(), data.data());
    return texture;
}

static GLuint SolidTexture(Pixel color) {
    const GLuint texture = Texture2D(GL_RGBA8, 4, 4);
    const vector<Pixel> data(16, color);
    glTextureSubImage2D(texture, 0, 0, 0, 4, 4, GL_RGBA, GL_UNSIGNED_BYTE, data.data());
    return texture;
}

static GLuint64 Resident(GLuint texture) {
    const GLuint64 handle = glGetTextureHandleARB(texture);
    if (handle) glMakeTextureHandleResidentARB(handle);
    return handle;
}

// ------------------------------------------------------------------- checks

static void TestBindless() {
    Section("bindless textures from an SSBO");
    // Same declarations as in the game's shaders.
    const GLuint program = Program({{GL_VERTEX_SHADER, kFullscreenVertex}, {GL_FRAGMENT_SHADER, R"(
#extension GL_ARB_bindless_texture : enable
readonly restrict layout(std430, binding = 0) buffer textureSamplersBuffer { uvec2 textureSamplers[]; };
in vec2 uv;
layout(location = 0) out vec4 color;
void main() {
    int column = int(gl_FragCoord.x) / 32;
    color = texture(sampler2D(textureSamplers[column]), uv);
}
)"}}, "bindless");
    if (!Check(program != 0, "program links")) return;

    const vector<uint8_t> bc3 = {200, 200, 0, 0, 0, 0, 0, 0, 0x1f, 0xf8, 0x1f, 0xf8, 0, 0, 0, 0}; // alpha 200, magenta
    const vector<uint8_t> bc5 = {64, 64, 0, 0, 0, 0, 0, 0, 192, 192, 0, 0, 0, 0, 0, 0};
    const vector<uint8_t> bc2 = {0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0xe0, 0x07, 0xe0, 0x07, 0, 0, 0, 0}; // alpha 8/15, green
    const int e[3] = {300, 350, 200};
    const auto unorm = [](float v) { return (uint8_t)std::lround(std::clamp(v, 0.0f, 1.0f) * 255); };
    struct Entry {
        const char* name;
        GLuint texture;
        Pixel expected;
    };
    const vector<Entry> entries = {
        {"RGBA8", SolidTexture({10, 200, 30, 128}), {10, 200, 30, 128}},
        {"BC7", CompressedTexture(GL_COMPRESSED_RGBA_BPTC_UNORM, Vec(Bc7(100, 50, 10, 127))), {201, 101, 21, 255}},
        {"BC1", CompressedTexture(GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, Vec(Bc1(0xf800))), {255, 0, 0, 255}},
        {"BC2", CompressedTexture(GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, bc2), {0, 255, 0, 136}},
        {"BC3", CompressedTexture(GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, bc3), {255, 0, 255, 200}},
        {"BC5", CompressedTexture(GL_COMPRESSED_RG_RGTC2, bc5), {64, 192, 0, 255}},
        {"BC6H", CompressedTexture(GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT, Vec(Bc6h(e[0], e[1], e[2]))),
         {unorm(Bc6hValue(e[0])), unorm(Bc6hValue(e[1])), unorm(Bc6hValue(e[2])), 255}},
        {"BC7 sRGB", CompressedTexture(GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM, Vec(Bc7(100, 50, 10, 127))), {149, 33, 2, 255}},
    };
    vector<GLuint64> handles;
    bool nonZero = true;
    for (const Entry& entry : entries) {
        handles.push_back(Resident(entry.texture));
        nonZero &= handles.back() != 0;
    }
    Check(nonZero, "texture handles");
    const GLuint ssbo = Buffer(handles.size() * 8, handles.data());
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, ssbo);

    Target target(32 * (int)entries.size(), 32);
    target.Bind();
    target.Clear();
    glUseProgram(program);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    const vector<Pixel> pixels = target.Read();
    for (size_t i = 0; i < entries.size(); i++) {
        const Pixel got = pixels[16 * target.width + i * 32 + 16];
        Check(Near(got, entries[i].expected), string("sampled ") + entries[i].name, Text(got) + " expected " + Text(entries[i].expected));
    }
    for (size_t i = 0; i < entries.size(); i++) {
        glMakeTextureHandleNonResidentARB(handles[i]);
        glDeleteTextures(1, &entries[i].texture);
    }
    glDeleteBuffers(1, &ssbo);
    glDeleteProgram(program);
}

static void TestManyBindless() {
    Section("many resident bindless textures");
    const GLuint program = Program({{GL_COMPUTE_SHADER, R"(
#extension GL_ARB_bindless_texture : enable
layout(local_size_x = 64) in;
readonly restrict layout(std430, binding = 0) buffer A { uvec2 textureSamplers[]; };
writeonly restrict layout(std430, binding = 1) buffer B { uint result[]; };
void main() {
    uint i = gl_GlobalInvocationID.x;
    if (i >= textureSamplers.length()) return;
    result[i] = packUnorm4x8(textureLod(sampler2D(textureSamplers[i]), vec2(0.5), 0.0));
}
)"}}, "many bindless");
    // Every invocation samples the same handle at the same time, as GL_ARB_bindless_texture asks for.
    const GLuint uniformProgram = Program({{GL_COMPUTE_SHADER, R"(
#extension GL_ARB_bindless_texture : enable
layout(local_size_x = 64) in;
readonly restrict layout(std430, binding = 0) buffer A { uvec2 textureSamplers[]; };
writeonly restrict layout(std430, binding = 1) buffer B { uint result[]; };
void main() {
    for (uint i = 0u; i < uint(textureSamplers.length()); i++) {
        uint color = packUnorm4x8(textureLod(sampler2D(textureSamplers[i]), vec2(0.5), 0.0));
        if (i % 64u == gl_LocalInvocationIndex) result[i] = color;
    }
}
)"}}, "many bindless, uniform handle");
    if (!Check(program != 0 && uniformProgram != 0, "programs link")) return;
    // The game keeps about 800 textures resident.
    for (int count : {1000, 3000}) {
        vector<GLuint> textures;
        vector<GLuint64> handles;
        for (int i = 0; i < count; i++) {
            textures.push_back(SolidTexture({uint8_t(i), uint8_t(i >> 8), uint8_t(255 - (i & 255)), 255}));
            handles.push_back(Resident(textures.back()));
        }
        const GLuint in = Buffer(count * 8, handles.data());
        const GLuint out = Buffer(count * 4);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, in);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, out);
        for (const bool uniformHandle : {true, false}) {
            glUseProgram(uniformHandle ? uniformProgram : program);
            glDispatchCompute(uniformHandle ? 1 : (count + 63) / 64, 1, 1);
            glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
            vector<uint32_t> result(count);
            glGetNamedBufferSubData(out, 0, count * 4, result.data());
            glClearNamedBufferData(out, GL_R32UI, GL_RED_INTEGER, GL_UNSIGNED_INT, nullptr);
            int wrong = 0, zero = 0;
            for (int i = 0; i < count; i++) {
                const uint32_t expected = uint32_t(i & 255) | uint32_t(i >> 8) << 8 | uint32_t(255 - (i & 255)) << 16 | 0xff000000u;
                wrong += result[i] != expected;
                zero += handles[i] == 0;
            }
            Check(wrong == 0 && zero == 0, Format("%d textures, %s", count, uniformHandle ? "one handle at a time" : "a different handle per invocation"),
                  Format("%d wrong, %d without handle", wrong, zero), uniformHandle && count <= 1000);
        }
        for (int i = 0; i < count; i++) {
            if (handles[i]) glMakeTextureHandleNonResidentARB(handles[i]);
        }
        glDeleteTextures(count, textures.data());
        glDeleteBuffers(1, &in);
        glDeleteBuffers(1, &out);
        glFinish();
    }
    glDeleteProgram(program);
}

static void TestCompute() {
    Section("compute");
    const GLuint program = Program({{GL_COMPUTE_SHADER, R"(
layout(local_size_x = 8, local_size_y = 8) in;
layout(std430, binding = 0) buffer A { uint values[]; };
layout(std430, binding = 1) buffer B { uint total; uint dispatchArgs[3]; };
layout(rgba16f, binding = 0) uniform writeonly image2D image;
layout(r32ui, binding = 1) uniform uimage2D counter;
layout(r11f_g11f_b10f, binding = 2) uniform writeonly image2D packedColor;
layout(r8, binding = 3) uniform writeonly image2D small;
shared uint sum;
void main() {
    uint i = gl_GlobalInvocationID.y * 64u + gl_GlobalInvocationID.x;
    ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    values[i] = i * 3u + 7u;
    imageStore(image, p, vec4(vec2(p) / 64.0, 0.25, 1.0));
    imageStore(packedColor, p, vec4(0.5, vec2(p) / 64.0, 1.0));
    imageStore(small, p, vec4(float(p.x) / 64.0));
    imageAtomicAdd(counter, ivec2(0), 1u);
    if (gl_LocalInvocationIndex == 0u) sum = 0u;
    barrier();
    atomicAdd(sum, 1u);
    barrier();
    if (gl_LocalInvocationIndex == 0u) {
        atomicAdd(total, sum);
        dispatchArgs[0] = 4u;
        dispatchArgs[1] = 1u;
        dispatchArgs[2] = 1u;
    }
}
)"}}, "compute");
    if (!Check(program != 0, "program links")) return;
    const vector<uint32_t> zeros(64 * 64, 0);
    const GLuint values = Buffer(64 * 64 * 4, zeros.data());
    const GLuint totals = Buffer(16, zeros.data(), GL_DYNAMIC_STORAGE_BIT);
    const GLuint image = Texture2D(GL_RGBA16F, 64, 64);
    const GLuint counter = Texture2D(GL_R32UI, 1, 1);
    const GLuint packed = Texture2D(GL_R11F_G11F_B10F, 64, 64);
    const GLuint small = Texture2D(GL_R8, 64, 64);
    glClearTexImage(counter, 0, GL_RED_INTEGER, GL_UNSIGNED_INT, nullptr);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, values);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, totals);
    glBindImageTexture(0, image, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
    glBindImageTexture(1, counter, 0, GL_FALSE, 0, GL_READ_WRITE, GL_R32UI);
    glBindImageTexture(2, packed, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R11F_G11F_B10F);
    glBindImageTexture(3, small, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R8);
    glUseProgram(program);
    glDispatchCompute(8, 8, 1);
    glMemoryBarrier(GL_ALL_BARRIER_BITS);

    vector<uint32_t> result(64 * 64);
    glGetNamedBufferSubData(values, 0, 64 * 64 * 4, result.data());
    int wrong = 0;
    for (uint32_t i = 0; i < result.size(); i++) wrong += result[i] != i * 3 + 7;
    Check(wrong == 0, "SSBO written by a compute shader", Format("%d of %zu wrong", wrong, result.size()));

    const auto checkImage = [&](GLuint texture, const char* name, int channels, std::function<std::array<float, 4>(int, int)> expected) {
        vector<float> texels(64 * 64 * 4);
        glGetTextureImage(texture, 0, GL_RGBA, GL_FLOAT, (GLsizei)(texels.size() * 4), texels.data());
        int bad = 0;
        for (int y = 0; y < 64; y++) {
            for (int x = 0; x < 64; x++) {
                const std::array<float, 4> e = expected(x, y);
                for (int c = 0; c < channels; c++) bad += std::fabs(texels[(y * 64 + x) * 4 + c] - e[c]) > 0.02f;
            }
        }
        Check(bad == 0, string("image written by a compute shader, ") + name, Format("%d values wrong", bad));
    };
    checkImage(image, "RGBA16F", 4, [](int x, int y) { return std::array<float, 4>{x / 64.0f, y / 64.0f, 0.25f, 1.0f}; });
    checkImage(packed, "R11F_G11F_B10F", 3, [](int x, int y) { return std::array<float, 4>{0.5f, x / 64.0f, y / 64.0f, 1.0f}; });
    checkImage(small, "R8", 1, [](int x, int) { return std::array<float, 4>{x / 64.0f, 0, 0, 0}; });

    uint32_t count = 0;
    glGetTextureImage(counter, 0, GL_RED_INTEGER, GL_UNSIGNED_INT, 4, &count);
    Check(count == 4096, "imageAtomicAdd", Format("%u", count));
    uint32_t total[4];
    glGetNamedBufferSubData(totals, 0, 16, total);
    Check(total[0] == 4096, "shared variables and barrier()", Format("%u", total[0]));

    const GLuint indirect = Program({{GL_COMPUTE_SHADER, R"(
layout(local_size_x = 16) in;
layout(std430, binding = 0) buffer A { uint values[]; };
void main() { values[gl_GlobalInvocationID.x] = 1000u + gl_NumWorkGroups.x; }
)"}}, "indirect compute");
    if (Check(indirect != 0, "indirect program links")) {
        glClearNamedBufferData(values, GL_R32UI, GL_RED_INTEGER, GL_UNSIGNED_INT, nullptr);
        glUseProgram(indirect);
        glBindBuffer(GL_DISPATCH_INDIRECT_BUFFER, totals);
        glDispatchComputeIndirect(4);
        glMemoryBarrier(GL_ALL_BARRIER_BITS);
        glGetNamedBufferSubData(values, 0, 64 * 64 * 4, result.data());
        wrong = 0;
        for (uint32_t i = 0; i < result.size(); i++) wrong += result[i] != (i < 64 ? 1004u : 0u);
        Check(wrong == 0, "glDispatchComputeIndirect with GPU-written arguments", Format("%d wrong", wrong));
        glDeleteProgram(indirect);
    }

    glDeleteProgram(program);
    for (GLuint texture : {image, counter, packed, small}) glDeleteTextures(1, &texture);
    glDeleteBuffers(1, &values);
    glDeleteBuffers(1, &totals);
}

static void TestComputeExtensions() {
    Section("64-bit integers and subgroups");
    const uint32_t input[4] = {0xffffffffu, 1u, 3u, 0u};
    const GLuint in = Buffer(16, input);
    const GLuint out = Buffer(64 * 16);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, in);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, out);

    GLuint program = Program({{GL_COMPUTE_SHADER, R"(
#extension GL_ARB_gpu_shader_int64 : require
layout(local_size_x = 1) in;
layout(std430, binding = 0) buffer A { uvec4 a; };
layout(std430, binding = 1) buffer B { uint64_t r[]; };
void main() {
    uint64_t x = packUint2x32(a.xy); // 0x1ffffffff
    uint64_t y = uint64_t(a.z);
    r[0] = x + y;
    r[1] = x * y;
    r[2] = x / y;
    r[3] = (x << 20) | (x >> 30);
    r[4] = uint64_t(unpackUint2x32(x).y);
}
)"}}, "int64");
    if (Check(program != 0, "GL_ARB_gpu_shader_int64 program links")) {
        glUseProgram(program);
        glDispatchCompute(1, 1, 1);
        glMemoryBarrier(GL_ALL_BARRIER_BITS);
        uint64_t r[5];
        glGetNamedBufferSubData(out, 0, sizeof(r), r);
        const uint64_t x = 0x1ffffffffull;
        Check(r[0] == x + 3 && r[1] == x * 3 && r[2] == x / 3 && r[3] == ((x << 20) | (x >> 30)) && r[4] == 1, "uint64_t arithmetic",
              Format("%llx %llx %llx %llx %llx", (unsigned long long)r[0], (unsigned long long)r[1], (unsigned long long)r[2], (unsigned long long)r[3], (unsigned long long)r[4]));
        glDeleteProgram(program);
    }

    program = Program({{GL_COMPUTE_SHADER, R"(
#extension GL_KHR_shader_subgroup_basic : require
#extension GL_KHR_shader_subgroup_arithmetic : require
#extension GL_KHR_shader_subgroup_ballot : require
#extension GL_KHR_shader_subgroup_shuffle : require
#extension GL_KHR_shader_subgroup_quad : require
layout(local_size_x = 64) in;
layout(std430, binding = 1) buffer B { uvec4 r[]; };
void main() {
    uint i = gl_LocalInvocationIndex;
    uint ones = subgroupAdd(1u);
    uint lowest = subgroupMin(i);
    uint quad = subgroupQuadBroadcast(i, 0u);
    uint first = subgroupShuffle(gl_SubgroupInvocationID, 0u);
    r[i] = uvec4(ones, uint(lowest == subgroupBroadcastFirst(lowest)), uint(quad <= i), first + (subgroupBallotBitCount(subgroupBallot(true)) << 8));
}
)"}}, "subgroup");
    if (Check(program != 0, "GL_KHR_shader_subgroup program links")) {
        glUseProgram(program);
        glDispatchCompute(1, 1, 1);
        glMemoryBarrier(GL_ALL_BARRIER_BITS);
        vector<uint32_t> r(256);
        glGetNamedBufferSubData(out, 0, 1024, r.data());
        GLint size = 0;
        glGetIntegerv(0x9532 /* GL_SUBGROUP_SIZE_KHR */, &size);
        int bad = 0;
        double groups = 0;
        for (int i = 0; i < 64; i++) {
            const uint32_t* v = &r[i * 4];
            bad += v[0] == 0 || v[0] > 64 || v[1] != 1 || v[2] != 1 || v[3] != v[0] << 8;
            if (v[0]) groups += 1.0 / v[0];
        }
        Check(bad == 0 && std::fabs(groups - std::round(groups)) < 0.001, "subgroup operations", Format("GL_SUBGROUP_SIZE_KHR %d, %u invocations in the first one, %d wrong", size, r[0], bad));
        glDeleteProgram(program);
    }

    if (HasExtension("GL_NV_shader_atomic_int64")) {
        program = Program({{GL_COMPUTE_SHADER, R"(
#extension GL_ARB_gpu_shader_int64 : require
#extension GL_NV_shader_atomic_int64 : require
layout(local_size_x = 64) in;
layout(std430, binding = 1) buffer B { int64_t r[]; };
void main() { atomicAdd(r[127], int64_t(0x100000001l)); }
)"}}, "atomic int64");
        Check(program != 0, "GL_NV_shader_atomic_int64 program links", "", false);
        if (program) glDeleteProgram(program);
    }
    glDeleteBuffers(1, &in);
    glDeleteBuffers(1, &out);
}

static void TestMultiDrawIndirect() {
    Section("glMultiDrawElementsIndirect");
    // The varyings mix types and interpolation on purpose.
    const GLuint program = Program({{GL_VERTEX_SHADER, R"(
layout(location = 0) in vec2 position;
layout(location = 1) in vec2 texCoord;
readonly restrict layout(std430, binding = 0) buffer A { vec4 colors[]; };
out vec2 v_uv;
flat out int v_draw;
flat out uvec2 v_base;
out float v_one;
flat out vec4 v_color;
void main() {
    v_uv = texCoord;
    v_draw = gl_DrawID;
    v_base = uvec2(gl_BaseInstance, gl_BaseVertex);
    v_one = 1.0;
    v_color = colors[gl_DrawID];
    vec2 cell = vec2(gl_DrawID % 4, gl_DrawID / 4 + 2 * gl_InstanceID);
    gl_Position = vec4((position + cell) * 0.5 - 1.0, 0.5, 1.0);
}
)"}, {GL_FRAGMENT_SHADER, R"(
in vec2 v_uv;
flat in int v_draw;
flat in uvec2 v_base;
in float v_one;
flat in vec4 v_color;
layout(location = 0) out vec4 color;
layout(location = 1) out uvec4 ids;
void main() {
    color = vec4(v_color.rg, v_uv.x * v_one, 1.0);
    ids = uvec4(v_draw, v_base, gl_PrimitiveID);
}
)"}}, "multi draw");
    if (!Check(program != 0, "program links")) return;

    // 8 draws with 2 instances each. Every draw has its own vertices and index range.
    struct Vertex {
        float x, y, u, v;
    };
    struct Command {
        uint32_t count, instanceCount, firstIndex;
        int32_t baseVertex;
        uint32_t baseInstance;
    };
    vector<Vertex> vertices;
    vector<uint32_t> indices;
    vector<Command> commands;
    vector<float> colors;
    for (uint32_t i = 0; i < 8; i++) {
        commands.push_back({6, 2, (uint32_t)indices.size(), (int32_t)vertices.size(), 100 + i});
        vertices.insert(vertices.end(), {{0, 0, 0, 0}, {1, 0, 1, 0}, {1, 1, 1, 1}, {0, 1, 0, 1}});
        indices.insert(indices.end(), {0, 1, 2, 0, 2, 3});
        colors.insert(colors.end(), {i / 8.0f, 1 - i / 8.0f, 0, 1});
    }
    const GLuint vbo = Buffer(vertices.size() * sizeof(Vertex), vertices.data());
    const GLuint ebo = Buffer(indices.size() * 4, indices.data());
    const GLuint cbo = Buffer(commands.size() * sizeof(Command), commands.data());
    const GLuint ssbo = Buffer(colors.size() * 4, colors.data());
    GLuint vao = 0;
    glCreateVertexArrays(1, &vao);
    glVertexArrayVertexBuffer(vao, 0, vbo, 0, sizeof(Vertex));
    glVertexArrayElementBuffer(vao, ebo);
    for (GLuint i = 0; i < 2; i++) {
        glEnableVertexArrayAttrib(vao, i);
        glVertexArrayAttribFormat(vao, i, 2, GL_FLOAT, GL_FALSE, i * 8);
        glVertexArrayAttribBinding(vao, i, 0);
    }

    Target target(256, 256, GL_DEPTH_COMPONENT32F);
    const GLuint ids = Texture2D(GL_RGBA32UI, 256, 256);
    glNamedFramebufferTexture(target.fbo, GL_COLOR_ATTACHMENT1, ids, 0);
    const GLenum buffers[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glNamedFramebufferDrawBuffers(target.fbo, 2, buffers);
    target.Bind();
    target.Clear();
    const GLuint none[4] = {99, 99, 99, 99};
    const float far = 1;
    glClearNamedFramebufferuiv(target.fbo, GL_COLOR, 1, none);
    glClearNamedFramebufferfv(target.fbo, GL_DEPTH, 0, &far);
    glEnable(GL_DEPTH_TEST);
    glUseProgram(program);
    glBindVertexArray(vao);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, ssbo);
    glBindBuffer(GL_DRAW_INDIRECT_BUFFER, cbo);
    glMultiDrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_INT, nullptr, 8, sizeof(Command));
    glDisable(GL_DEPTH_TEST);

    const vector<Pixel> pixels = target.Read();
    vector<uint32_t> idPixels(256 * 256 * 4);
    glGetTextureImage(ids, 0, GL_RGBA_INTEGER, GL_UNSIGNED_INT, (GLsizei)(idPixels.size() * 4), idPixels.data());
    int badColor = 0, badId = 0;
    string firstColor, firstId;
    for (int cell = 0; cell < 16; cell++) {
        const int draw = cell % 8;
        const int x = (cell % 4) * 64 + 40, y = (cell / 4) * 64 + 20;
        const Pixel expected = {(uint8_t)std::lround(draw / 8.0f * 255), (uint8_t)std::lround((1 - draw / 8.0f) * 255), (uint8_t)std::lround(40.5f / 64 * 255), 255};
        const Pixel got = pixels[y * 256 + x];
        if (!Near(got, expected) && !badColor++) firstColor = Format(", cell %d is ", cell) + Text(got) + " expected " + Text(expected);
        const uint32_t* id = &idPixels[(y * 256 + x) * 4];
        const bool ok = id[0] == (uint32_t)draw && id[1] == 100u + draw && id[2] == 4u * draw && id[3] == 0;
        if (!ok && !badId++) firstId = Format(", cell %d is (%u %u %u %u)", cell, id[0], id[1], id[2], id[3]);
    }
    Check(badColor == 0, "colors chosen with gl_DrawID, 8 draws of 2 instances", Format("%d of 16 cells wrong", badColor) + firstColor);
    Check(badId == 0, "gl_DrawID, gl_BaseInstance, gl_BaseVertex, gl_PrimitiveID", Format("%d of 16 cells wrong", badId) + firstId);

    // The same with the count from a buffer.
    const uint32_t drawCount = 3;
    const GLuint parameter = Buffer(4, &drawCount);
    target.Clear();
    glClearNamedFramebufferfv(target.fbo, GL_DEPTH, 0, &far);
    glBindBuffer(GL_PARAMETER_BUFFER, parameter);
    glMultiDrawElementsIndirectCount(GL_TRIANGLES, GL_UNSIGNED_INT, nullptr, 0, 8, sizeof(Command));
    const vector<Pixel> counted = target.Read();
    int covered = 0;
    for (int cell = 0; cell < 16; cell++) covered += counted[((cell / 4) * 64 + 20) * 256 + (cell % 4) * 64 + 40].a == 255;
    Check(covered == 6, "glMultiDrawElementsIndirectCount", Format("%d of 6 cells", covered), false);

    glBindVertexArray(0);
    glDeleteVertexArrays(1, &vao);
    for (GLuint buffer : {vbo, ebo, cbo, ssbo, parameter}) glDeleteBuffers(1, &buffer);
    glDeleteTextures(1, &ids);
    glDeleteProgram(program);
}

static void TestTessellation() {
    Section("tessellation");
    const GLuint program = Program({{GL_VERTEX_SHADER, R"(
out vec2 v_position;
void main() {
    v_position = vec2(gl_VertexID & 1, gl_VertexID >> 1) * 1.6 - 0.8;
    gl_Position = vec4(v_position, 0.0, 1.0);
}
)"}, {GL_TESS_CONTROL_SHADER, R"(
layout(vertices = 4) out;
in vec2 v_position[];
out vec2 tc_position[];
patch out float tc_scale;
void main() {
    tc_position[gl_InvocationID] = v_position[gl_InvocationID];
    if (gl_InvocationID == 0) {
        gl_TessLevelOuter[0] = gl_TessLevelOuter[1] = gl_TessLevelOuter[2] = gl_TessLevelOuter[3] = 16.0;
        gl_TessLevelInner[0] = gl_TessLevelInner[1] = 16.0;
        tc_scale = 0.5;
    }
}
)"}, {GL_TESS_EVALUATION_SHADER, R"(
layout(quads, fractional_odd_spacing, ccw) in;
in vec2 tc_position[];
patch in float tc_scale;
out vec2 te_uv;
flat out uint te_id;
void main() {
    vec2 p = mix(mix(tc_position[0], tc_position[1], gl_TessCoord.x), mix(tc_position[2], tc_position[3], gl_TessCoord.x), gl_TessCoord.y);
    te_uv = gl_TessCoord.xy;
    te_id = 77u;
    // The upper edge becomes an arc: 0.8 in the middle, 0.4 at the sides.
    p.y = mix(-0.8, 0.8 * (tc_scale + 0.5 * (1.0 - pow(2.0 * gl_TessCoord.x - 1.0, 2.0))), gl_TessCoord.y);
    gl_Position = vec4(p, 0.0, 1.0);
}
)"}, {GL_FRAGMENT_SHADER, R"(
in vec2 te_uv;
flat in uint te_id;
layout(location = 0) out vec4 color;
void main() { color = vec4(te_uv, float(te_id) / 255.0, 1.0); }
)"}}, "tessellation");
    if (!Check(program != 0, "program links")) return;
    Target target(256, 256);
    target.Bind();
    target.Clear();
    glUseProgram(program);
    glPatchParameteri(GL_PATCH_VERTICES, 4);
    glDrawArrays(GL_PATCHES, 0, 4);
    const vector<Pixel> pixels = target.Read();
    const auto at = [&](float x, float y) { return pixels[(int)((y * 0.5f + 0.5f) * 256) * 256 + (int)((x * 0.5f + 0.5f) * 256)]; };
    const Pixel middle = at(0, 0.7f), side = at(-0.75f, 0.7f), low = at(-0.75f, -0.75f), outside = at(0.9f, 0);
    Check(middle.b == 77 && middle.a == 255 && abs(middle.r - 128) < 6, "displaced patch covers the middle", Text(middle));
    Check(side.a == 0 && outside.a == 0, "nothing outside the displaced patch", Text(side) + " " + Text(outside));
    Check(low.b == 77 && low.r < 20 && low.g < 20, "coordinates in the corner", Text(low));
    glDeleteProgram(program);
}

static void TestGeometryShader() {
    Section("geometry shader into layers");
    // Like the shadow cascades of the game: one invocation for each layer.
    const GLuint program = Program({{GL_VERTEX_SHADER, R"(
void main() { gl_Position = vec4(vec2(gl_VertexID & 1, gl_VertexID >> 1) * 4.0 - 1.0, 0.0, 1.0); }
)"}, {GL_GEOMETRY_SHADER, R"(
layout(triangles, invocations = 5) in;
layout(triangle_strip, max_vertices = 3) out;
layout(std430, binding = 0) readonly buffer A { vec4 offsets[]; };
flat out int g_layer;
out vec2 g_uv;
void main() {
    for (int i = 0; i < 3; ++i) {
        gl_Position = gl_in[i].gl_Position + vec4(0.0, 0.0, offsets[gl_InvocationID].x, 0.0);
        gl_Layer = gl_InvocationID;
        g_layer = gl_InvocationID;
        g_uv = gl_in[i].gl_Position.xy * 0.5 + 0.5;
        EmitVertex();
    }
    EndPrimitive();
}
)"}, {GL_FRAGMENT_SHADER, R"(
flat in int g_layer;
in vec2 g_uv;
layout(location = 0) out vec4 color;
void main() { color = vec4(float(g_layer * 10) / 255.0, g_uv, 1.0); }
)"}}, "geometry");
    if (!Check(program != 0, "program links")) return;
    float offsets[5][4] = {};
    for (int i = 0; i < 5; i++) offsets[i][0] = i * 0.2f - 0.4f;
    const GLuint ssbo = Buffer(sizeof(offsets), offsets);
    GLuint color = 0, depth = 0, fbo = 0;
    glCreateTextures(GL_TEXTURE_2D_ARRAY, 1, &color);
    glTextureStorage3D(color, 1, GL_RGBA8, 64, 64, 5);
    glCreateTextures(GL_TEXTURE_2D_ARRAY, 1, &depth);
    glTextureStorage3D(depth, 1, GL_DEPTH_COMPONENT32F, 64, 64, 5);
    glCreateFramebuffers(1, &fbo);
    glNamedFramebufferTexture(fbo, GL_COLOR_ATTACHMENT0, color, 0);
    glNamedFramebufferTexture(fbo, GL_DEPTH_ATTACHMENT, depth, 0);
    Check(glCheckNamedFramebufferStatus(fbo, GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE, "layered framebuffer complete");
    const float black[4] = {}, one = 1;
    glClearNamedFramebufferfv(fbo, GL_COLOR, 0, black);
    glClearNamedFramebufferfv(fbo, GL_DEPTH, 0, &one);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, 64, 64);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, ssbo);
    glUseProgram(program);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glDisable(GL_DEPTH_TEST);
    vector<Pixel> pixels(64 * 64 * 5);
    vector<float> depths(64 * 64 * 5);
    glGetTextureImage(color, 0, GL_RGBA, GL_UNSIGNED_BYTE, (GLsizei)(pixels.size() * 4), pixels.data());
    glGetTextureImage(depth, 0, GL_DEPTH_COMPONENT, GL_FLOAT, (GLsizei)(depths.size() * 4), depths.data());
    int bad = 0;
    string first;
    for (int layer = 0; layer < 5; layer++) {
        const size_t index = layer * 64 * 64 + 32 * 64 + 16;
        const Pixel expected = {(uint8_t)(layer * 10), 66, 130, 255};
        const float expectedDepth = (offsets[layer][0] + 1) * 0.5f;
        if (!Near(pixels[index], expected) || std::fabs(depths[index] - expectedDepth) > 0.001f) {
            if (!bad++) first = Format(", layer %d is %s depth %.3f, expected %s %.3f", layer, Text(pixels[index]).c_str(), depths[index], Text(expected).c_str(), expectedDepth);
        }
    }
    Check(bad == 0, "5 invocations render to 5 layers", Format("%d wrong", bad) + first);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &color);
    glDeleteTextures(1, &depth);
    glDeleteBuffers(1, &ssbo);
    glDeleteProgram(program);
}

static void TestCubeMapArray() {
    Section("cube map array, layer from the vertex shader");
    const GLuint program = Program({{GL_VERTEX_SHADER, R"(
#extension GL_ARB_shader_viewport_layer_array : require
void main() {
    gl_Layer = gl_InstanceID;
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(p * 2.0 - 1.0, float(gl_InstanceID) / 12.0 * 2.0 - 1.0, 1.0);
}
)"}, {GL_FRAGMENT_SHADER, "void main() {}\n"}}, "cube layers");
    if (!Check(program != 0, "GL_ARB_shader_viewport_layer_array program links")) return;
    GLuint depth = 0, fbo = 0;
    glCreateTextures(GL_TEXTURE_CUBE_MAP_ARRAY, 1, &depth);
    glTextureStorage3D(depth, 1, GL_DEPTH_COMPONENT16, 64, 64, 12);
    glTextureParameteri(depth, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(depth, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glCreateFramebuffers(1, &fbo);
    glNamedFramebufferTexture(fbo, GL_DEPTH_ATTACHMENT, depth, 0);
    glNamedFramebufferDrawBuffer(fbo, GL_NONE);
    Check(glCheckNamedFramebufferStatus(fbo, GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE, "layered depth framebuffer complete");
    const float one = 1;
    glClearNamedFramebufferfv(fbo, GL_DEPTH, 0, &one);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, 64, 64);
    glEnable(GL_DEPTH_TEST);
    glUseProgram(program);
    glDrawArraysInstanced(GL_TRIANGLES, 0, 3, 12);
    glDisable(GL_DEPTH_TEST);

    const GLuint sample = Program({{GL_COMPUTE_SHADER, R"(
layout(local_size_x = 1) in;
layout(binding = 0) uniform samplerCubeArray depthMaps;
layout(binding = 1) uniform samplerCubeArrayShadow shadowMaps;
layout(std430, binding = 1) buffer B { vec4 r[12]; };
const vec3 directions[6] = vec3[](vec3(1, 0, 0), vec3(-1, 0, 0), vec3(0, 1, 0), vec3(0, -1, 0), vec3(0, 0, 1), vec3(0, 0, -1));
void main() {
    for (int i = 0; i < 12; i++) {
        vec4 p = vec4(directions[i % 6], float(i / 6));
        float expected = float(i) / 12.0;
        r[i] = vec4(textureLod(depthMaps, p, 0.0).r, texture(shadowMaps, p, expected - 0.02), texture(shadowMaps, p, expected + 0.02), 1.0);
    }
}
)"}}, "cube sample");
    if (Check(sample != 0, "samplerCubeArray and samplerCubeArrayShadow program links")) {
        GLuint shadow = 0;
        glCreateSamplers(1, &shadow);
        glSamplerParameteri(shadow, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glSamplerParameteri(shadow, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glSamplerParameteri(shadow, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
        glSamplerParameteri(shadow, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
        glBindTextureUnit(0, depth);
        glBindTextureUnit(1, depth);
        glBindSampler(1, shadow);
        const GLuint out = Buffer(12 * 16);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, out);
        glUseProgram(sample);
        glDispatchCompute(1, 1, 1);
        glMemoryBarrier(GL_ALL_BARRIER_BITS);
        float r[12][4];
        glGetNamedBufferSubData(out, 0, sizeof(r), r);
        int badDepth = 0, badShadow = 0;
        string first;
        for (int i = 0; i < 12; i++) {
            if (std::fabs(r[i][0] - i / 12.0f) > 0.001f && !badDepth++) first = Format(", layer %d is %.3f expected %.3f", i, r[i][0], i / 12.0f);
            badShadow += r[i][1] < 0.99f || r[i][2] > 0.01f;
        }
        Check(badDepth == 0, "12 layers rendered and sampled", Format("%d wrong", badDepth) + first);
        Check(badShadow == 0, "shadow comparison", Format("%d wrong", badShadow));
        glBindSampler(1, 0);
        glDeleteSamplers(1, &shadow);
        glDeleteBuffers(1, &out);
        glDeleteProgram(sample);
    }
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &depth);
    glDeleteProgram(program);
}

static void TestDepthStencilAndCopies() {
    Section("depth/stencil, copies and views");
    const GLuint program = Program({{GL_VERTEX_SHADER, kFullscreenVertex}, {GL_FRAGMENT_SHADER, R"(
in vec2 uv;
layout(location = 0) uniform vec4 u_color;
layout(location = 0) out vec4 color;
void main() { color = u_color; }
)"}}, "solid");
    if (!Check(program != 0, "program links")) return;
    glUseProgram(program);
    for (GLenum format : {GL_DEPTH32F_STENCIL8, GL_DEPTH24_STENCIL8}) {
        const string name = format == GL_DEPTH32F_STENCIL8 ? "DEPTH32F_STENCIL8" : "DEPTH24_STENCIL8";
        Target target(64, 64, format), copy(64, 64, format);
        target.Bind();
        target.Clear();
        glClearNamedFramebufferfi(target.fbo, GL_DEPTH_STENCIL, 0, 1.0f, 0);
        glEnable(GL_STENCIL_TEST);
        glStencilFunc(GL_ALWAYS, 5, 0xff);
        glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
        glEnable(GL_SCISSOR_TEST);
        glScissor(0, 0, 32, 64);
        glUniform4f(0, 1, 0, 0, 1);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glDisable(GL_SCISSOR_TEST);
        // A readback ends the render pass, the stencil must still be there.
        target.Read();
        glBlitNamedFramebuffer(target.fbo, copy.fbo, 0, 0, 64, 64, 0, 0, 64, 64, GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT, GL_NEAREST);
        glStencilFunc(GL_EQUAL, 5, 0xff);
        glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
        glUniform4f(0, 0, 1, 0, 1);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        copy.Bind();
        copy.Clear();
        glUniform4f(0, 0, 0, 1, 1);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glDisable(GL_STENCIL_TEST);
        const vector<Pixel> a = target.Read(), b = copy.Read();
        const size_t left = 32 * 64 + 8, right = 32 * 64 + 56;
        Check(Near(a[left], {0, 255, 0, 255}) && a[right].a == 0, name + " stencil test", Text(a[left]) + " " + Text(a[right]));
        Check(Near(b[left], {0, 0, 255, 255}) && b[right].a == 0, name + " blit", Text(b[left]) + " " + Text(b[right]));
    }
    glDeleteProgram(program);

    const GLuint source = SolidTexture({1, 2, 3, 4});
    const GLuint copy = Texture2D(GL_RGBA8, 4, 4);
    glCopyImageSubData(source, GL_TEXTURE_2D, 0, 0, 0, 0, copy, GL_TEXTURE_2D, 0, 0, 0, 0, 4, 4, 1);
    const uint8_t clear[4] = {9, 8, 7, 6};
    glClearTexSubImage(copy, 0, 0, 0, 0, 2, 4, 1, GL_RGBA, GL_UNSIGNED_BYTE, clear);
    Pixel texels[16];
    glGetTextureImage(copy, 0, GL_RGBA, GL_UNSIGNED_BYTE, sizeof(texels), texels);
    Check(Near(texels[0], {9, 8, 7, 6}, 0) && Near(texels[3], {1, 2, 3, 4}, 0), "glCopyImageSubData, glClearTexSubImage", Text(texels[0]) + " " + Text(texels[3]));
    GLuint view = 0;
    glGenTextures(1, &view);
    glTextureView(view, GL_TEXTURE_2D, copy, GL_R32UI, 0, 1, 0, 1);
    uint32_t words[16] = {};
    glGetTextureImage(view, 0, GL_RED_INTEGER, GL_UNSIGNED_INT, sizeof(words), words);
    Check(words[3] == 0x04030201u, "glTextureView with another format", Format("%08x", words[3]));
    glDeleteTextures(1, &view);
    glDeleteTextures(1, &source);
    glDeleteTextures(1, &copy);

    const GLuint rgb = Texture2D(GL_RGB8, 5, 3);
    const vector<uint8_t> rgbData(5 * 3 * 3, 77);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTextureSubImage2D(rgb, 0, 0, 0, 5, 3, GL_RGB, GL_UNSIGNED_BYTE, rgbData.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    vector<Pixel> rgbResult(15);
    glGetTextureImage(rgb, 0, GL_RGBA, GL_UNSIGNED_BYTE, 60, rgbResult.data());
    Check(Near(rgbResult[14], {77, 77, 77, 255}, 0), "GL_RGB8", Text(rgbResult[14]));
    glDeleteTextures(1, &rgb);
}

static void TestSamplingState() {
    Section("border colors, mip maps, clip control");
    const GLuint program = Program({{GL_VERTEX_SHADER, kFullscreenVertex}, {GL_FRAGMENT_SHADER, R"(
layout(binding = 0) uniform sampler2D image;
in vec2 uv;
layout(location = 0) out vec4 color;
void main() { color = textureLod(image, uv * 3.0 - 1.0, 0.0); }
)"}}, "border");
    if (!Check(program != 0, "program links")) return;
    glUseProgram(program);
    const GLuint texture = SolidTexture({0, 0, 255, 255});
    glTextureParameteri(texture, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTextureParameteri(texture, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    glBindTextureUnit(0, texture);
    Target target(63, 63);
    struct Border {
        const char* name;
        float color[4];
        bool required;
    };
    // The game sets white or transparent black.
    for (const Border& border : {Border{"white", {1, 1, 1, 1}, true}, Border{"transparent black", {0, 0, 0, 0}, true}, Border{"orange", {1, 0.5f, 0, 1}, false}}) {
        glTextureParameterfv(texture, GL_TEXTURE_BORDER_COLOR, border.color);
        target.Bind();
        target.Clear(0.2f, 0.2f, 0.2f, 0.2f);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        const vector<Pixel> pixels = target.Read();
        const Pixel expected = {(uint8_t)(border.color[0] * 255), (uint8_t)std::lround(border.color[1] * 255), (uint8_t)(border.color[2] * 255), (uint8_t)(border.color[3] * 255)};
        Check(Near(pixels[5 * 63 + 5], expected) && Near(pixels[31 * 63 + 31], {0, 0, 255, 255}), string("border color ") + border.name, Text(pixels[5 * 63 + 5]), border.required);
    }
    glDeleteTextures(1, &texture);

    const GLuint mips = Texture2D(GL_RGBA8, 16, 16, 5);
    vector<Pixel> checker(256);
    for (int i = 0; i < 256; i++) checker[i] = (i + i / 16) & 1 ? Pixel{255, 0, 0, 255} : Pixel{0, 0, 0, 255};
    glTextureSubImage2D(mips, 0, 0, 0, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, checker.data());
    glGenerateTextureMipmap(mips);
    Pixel last{};
    glGetTextureImage(mips, 4, GL_RGBA, GL_UNSIGNED_BYTE, 4, &last);
    Check(Near(last, {128, 0, 0, 255}, 3), "glGenerateTextureMipmap", Text(last));
    glDeleteTextures(1, &mips);
    glDeleteProgram(program);

    // The game uses upper left origin and a depth range of 0 to 1.
    const GLuint clip = Program({{GL_VERTEX_SHADER, R"(
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(p * 2.0 - 1.0 + vec2(0.0, 1.0), 0.25, 1.0);
}
)"}, {GL_FRAGMENT_SHADER, "layout(location = 0) out vec4 color;\nvoid main() { color = vec4(1.0); }\n"}}, "clip control");
    if (Check(clip != 0, "clip control program links")) {
        glClipControl(GL_UPPER_LEFT, GL_ZERO_TO_ONE);
        Target layered(32, 32, GL_DEPTH_COMPONENT32F);
        layered.Bind();
        layered.Clear();
        const float one = 1;
        glClearNamedFramebufferfv(layered.fbo, GL_DEPTH, 0, &one);
        glEnable(GL_DEPTH_TEST);
        glUseProgram(clip);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glDisable(GL_DEPTH_TEST);
        const vector<Pixel> pixels = layered.Read();
        vector<float> depths(32 * 32);
        glGetTextureImage(layered.depth, 0, GL_DEPTH_COMPONENT, GL_FLOAT, 4096, depths.data());
        Check(pixels[4 * 32 + 16].a == 255 && pixels[28 * 32 + 16].a == 0 && std::fabs(depths[4 * 32 + 16] - 0.25f) < 0.001f, "glClipControl(GL_UPPER_LEFT, GL_ZERO_TO_ONE)",
              Text(pixels[4 * 32 + 16]) + Text(pixels[28 * 32 + 16]) + Format(" depth %.3f", depths[4 * 32 + 16]));
        glClipControl(GL_LOWER_LEFT, GL_NEGATIVE_ONE_TO_ONE);
        glDeleteProgram(clip);
    }
}

static void TestBuffersAndQueries() {
    Section("persistent mapping, fences, queries");
    const GLbitfield flags = GL_MAP_WRITE_BIT | GL_MAP_READ_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
    const GLuint mapped = Buffer(1024, nullptr, flags);
    uint32_t* memory = (uint32_t*)glMapNamedBufferRange(mapped, 0, 1024, flags);
    const GLuint program = Program({{GL_COMPUTE_SHADER, R"(
layout(local_size_x = 64) in;
layout(std430, binding = 0) buffer A { uint v[]; };
void main() { v[gl_GlobalInvocationID.x + 128u] = v[gl_GlobalInvocationID.x] * 2u; }
)"}}, "mapped");
    if (Check(memory && program, "persistent coherent mapping")) {
        int wrong = 0;
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, mapped);
        glUseProgram(program);
        GLuint query = 0;
        glCreateQueries(GL_TIMESTAMP, 1, &query);
        for (uint32_t round = 1; round <= 5; round++) {
            for (uint32_t i = 0; i < 128; i++) memory[i] = i * round;
            glDispatchCompute(2, 1, 1);
            glMemoryBarrier(GL_CLIENT_MAPPED_BUFFER_BARRIER_BIT);
            const GLsync fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
            const GLenum status = glClientWaitSync(fence, GL_SYNC_FLUSH_COMMANDS_BIT, 5000000000ull);
            glDeleteSync(fence);
            wrong += status == GL_TIMEOUT_EXPIRED || status == GL_WAIT_FAILED;
            for (uint32_t i = 0; i < 128; i++) wrong += memory[i + 128] != i * round * 2;
        }
        Check(wrong == 0, "GPU reads and writes mapped memory", Format("%d wrong", wrong));
        glQueryCounter(query, GL_TIMESTAMP);
        GLuint64 time = 0;
        glGetQueryObjectui64v(query, GL_QUERY_RESULT, &time);
        Check(time != 0, "timestamp query", Format("%llu", (unsigned long long)time), false);
        glDeleteQueries(1, &query);
        glUnmapNamedBuffer(mapped);
    }
    glDeleteBuffers(1, &mapped);
    if (program) glDeleteProgram(program);
}

// ------------------------------------------------------------------- window

static bool TestWindow(GLFWwindow* window, int frames, const string& screenshot, double hold, bool strict) {
    Section("window");
    int width = 0, height = 0;
    GLint viewport[4] = {};
    float scaleX = 0, scaleY = 0;
    glfwGetFramebufferSize(window, &width, &height);
    glfwGetWindowContentScale(window, &scaleX, &scaleY);
    int windowWidth = 0, windowHeight = 0;
    glfwGetWindowSize(window, &windowWidth, &windowHeight);
    printf("       window %dx%d, framebuffer %dx%d, content scale %.2f\n", windowWidth, windowHeight, width, height, scaleX);

    const GLuint program = Program({{GL_VERTEX_SHADER, R"(
layout(location = 0) uniform vec2 u_angle; // angle, aspect ratio
out vec2 uv;
void main() {
    uv = vec2(gl_VertexID & 1, gl_VertexID >> 1);
    vec2 p = uv * 1.2 - 0.6;
    float c = cos(u_angle.x), s = sin(u_angle.x);
    gl_Position = vec4((c * p.x - s * p.y) / u_angle.y, s * p.x + c * p.y, 0.0, 1.0);
}
)"}, {GL_FRAGMENT_SHADER, R"(
#extension GL_ARB_bindless_texture : enable
readonly restrict layout(std430, binding = 0) buffer textureSamplersBuffer { uvec2 textureSamplers[]; };
in vec2 uv;
layout(location = 0) out vec4 color;
void main() {
    color = texture(sampler2D(textureSamplers[(int(uv.x * 8.0) + int(uv.y * 8.0)) & 1]), uv) * vec4(uv, 1.0, 1.0);
    color.a = 0.5; // must not show through the window
}
)"}}, "present");
    if (!Check(program != 0, "present program links")) return false;
    const GLuint textures[2] = {SolidTexture({255, 255, 255, 255}), SolidTexture({255, 120, 40, 255})};
    const GLuint64 handles[2] = {Resident(textures[0]), Resident(textures[1])};
    const GLuint ssbo = Buffer(16, handles);

    vector<Pixel> last;
    int lastWidth = 0, lastHeight = 0, wrongCorner = 0, wrongSize = 0, wrongMiddle = 0;
    const auto draw = [&](int frame, bool read) {
        glfwGetFramebufferSize(window, &width, &height);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, width, height);
        glClearColor(0.1f, 0.2f, 0.3f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glUseProgram(program);
        glUniform2f(0, frame * 0.02f, (float)width / height);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, ssbo);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        if (read) {
            lastWidth = width;
            lastHeight = height;
            last.assign((size_t)width * height, Pixel{});
            glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, last.data());
            // Every corner must have the clear color, otherwise the drawable has another size.
            for (size_t index : {size_t(0), size_t(width - 1), (size_t)(height - 1) * width, (size_t)height * width - 1}) {
                Pixel p = last[index];
                p.a = 255;
                wrongCorner += !Near(p, {26, 51, 77, 255});
            }
            const Pixel middle = last[(size_t)(height / 2 + 3) * width + width / 2 + 3];
            wrongMiddle += middle.b < 15 || (middle.r == 26 && middle.g == 51);
        }
        glfwSwapBuffers(window);
        glfwPollEvents();
    };

    draw(0, true);
    Check(wrongCorner == 0, "default framebuffer has the size GLFW reports", Format("%d wrong corners at %dx%d", wrongCorner, width, height), strict);

    using Clock = std::chrono::steady_clock;
    for (int interval : {1, 0}) {
        glfwSwapInterval(interval);
        for (int i = 0; i < 5; i++) draw(i, false);
        glFinish();
        const auto start = Clock::now();
        for (int frame = 0; frame < frames; frame++) draw(frame, false);
        glFinish();
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        Check(true, Format("presented %d frames, swap interval %d", frames, interval), Format("%.2f ms per frame", ms / frames));
    }

    wrongCorner = wrongMiddle = 0;
    glfwSetWindowSize(window, 900, 500);
    for (int i = 0; i < 20; i++) draw(i, i == 19);
    glfwGetWindowSize(window, &windowWidth, &windowHeight);
    Check(wrongCorner == 0 && wrongMiddle == 0, "after resizing", Format("window %dx%d, framebuffer %dx%d, %d wrong corners", windowWidth, windowHeight, width, height, wrongCorner), strict);
    glfwSetWindowSize(window, 1280, 720);
    wrongCorner = wrongMiddle = 0;
    for (int i = 0; i < 20; i++) draw(i, i == 19);
    Check(wrongCorner == 0 && wrongMiddle == 0, "after resizing back", Format("framebuffer %dx%d, %d wrong corners", width, height, wrongCorner), strict);
    (void)wrongSize;
    (void)viewport;

    if (!screenshot.empty()) {
        Check(WritePng(screenshot, lastWidth, lastHeight, last), "screenshot", screenshot);
    }
    if (hold > 0) {
        printf("       showing the window for %.1f s\n", hold);
        fflush(stdout);
        glfwSwapInterval(1);
        const double end = glfwGetTime() + hold;
        for (int frame = 0; glfwGetTime() < end && !glfwWindowShouldClose(window); frame++) draw(30, false);
    }
    glMakeTextureHandleNonResidentARB(handles[0]);
    glMakeTextureHandleNonResidentARB(handles[1]);
    glDeleteTextures(2, textures);
    glDeleteBuffers(1, &ssbo);
    glDeleteProgram(program);
    return true;
}

int main(int argc, char** argv) {
    int frames = 100;
    double hold = 0;
    bool strict = true;
    string screenshot;
    for (int i = 1; i < argc; i++) {
        const string argument = argv[i];
        if (argument == "--frames" && i + 1 < argc) frames = std::max(1, atoi(argv[++i]));
        else if (argument == "--screenshot" && i + 1 < argc) screenshot = argv[++i];
        else if (argument == "--hold" && i + 1 < argc) hold = atof(argv[++i]);
        else if (argument == "--no-window-checks") strict = false;
        else {
            fprintf(stderr, "unknown argument %s\n", argument.c_str());
            return 100;
        }
    }
    setvbuf(stdout, nullptr, _IOLBF, 0);

#ifdef __APPLE__
    if (!MesaMac::SetupEnvironment()) printf("warning: no Vulkan driver manifest found next to the program\n");
    glfwInitHint(GLFW_COCOA_CHDIR_RESOURCES, GLFW_FALSE); // the screenshot goes to the current folder
#endif
    glfwSetErrorCallback([](int code, const char* text) { printf("GLFW error %d: %s\n", code, text); });
    if (!glfwInit()) return 100;
    printf("GLFW %s\n", glfwGetVersionString());

    glfwWindowHint(GLFW_CONTEXT_CREATION_API, GLFW_EGL_CONTEXT_API);
    glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_API);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_DEBUG_CONTEXT, GLFW_TRUE);
    GLFWwindow* window = glfwCreateWindow(1280, 720, "Hell2025 OpenGL test", nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        return 100;
    }
    glfwMakeContextCurrent(window);
    const int version = gladLoadGL((GLADloadfunc)glfwGetProcAddress);
    if (!version) {
        printf("glad found no OpenGL functions\n");
        return 100;
    }
    gladSetGLPostCallback(PostCall);

    Section("context");
    printf("GL_VENDOR:   %s\n", (const char*)glGetString(GL_VENDOR));
    printf("GL_RENDERER: %s\n", (const char*)glGetString(GL_RENDERER));
    printf("GL_VERSION:  %s\n", (const char*)glGetString(GL_VERSION));
    printf("GLSL:        %s\n", (const char*)glGetString(GL_SHADING_LANGUAGE_VERSION));
    Check(GLAD_VERSION_MAJOR(version) == 4 && GLAD_VERSION_MINOR(version) >= 6, "OpenGL 4.6 core", Format("glad loaded %d.%d", GLAD_VERSION_MAJOR(version), GLAD_VERSION_MINOR(version)));
    glEnable(GL_DEBUG_OUTPUT);
    glDebugMessageCallback(DebugMessage, nullptr);

    for (const char* name : {"GL_ARB_bindless_texture", "GL_ARB_shader_viewport_layer_array", "GL_ARB_gpu_shader_int64", "GL_KHR_shader_subgroup", "GL_EXT_texture_compression_s3tc",
                             "GL_ARB_texture_compression_rgtc", "GL_ARB_texture_compression_bptc", "GL_ARB_texture_cube_map_array", "GL_ARB_tessellation_shader", "GL_ARB_shader_draw_parameters",
                             "GL_ARB_texture_filter_anisotropic"}) {
        Check(HasExtension(name), name);
    }
    for (const char* name : {"GL_NV_shader_atomic_int64", "GL_ARB_transform_feedback2", "GL_ARB_texture_buffer_object_rgb32", "GL_ARB_pipeline_statistics_query", "GL_ARB_gpu_shader_fp64",
                             "GL_ARB_indirect_parameters", "GL_ARB_seamless_cubemap_per_texture"}) {
        Check(HasExtension(name), name, "not needed by the game", false);
    }
    struct Limit {
        const char* name;
        GLenum value;
        GLint minimum;
    };
    for (const Limit& limit : {Limit{"GL_MAX_COMPUTE_SHADER_STORAGE_BLOCKS", GL_MAX_COMPUTE_SHADER_STORAGE_BLOCKS, 8}, Limit{"GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS", GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS, 1},
                               Limit{"GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS", GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS, 8}, Limit{"GL_MAX_IMAGE_UNITS", GL_MAX_IMAGE_UNITS, 8},
                               Limit{"GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS", GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, 80}, Limit{"GL_MAX_TEXTURE_SIZE", GL_MAX_TEXTURE_SIZE, 16384},
                               Limit{"GL_MAX_ARRAY_TEXTURE_LAYERS", GL_MAX_ARRAY_TEXTURE_LAYERS, 2048}, Limit{"GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS", GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS, 1024},
                               Limit{"GL_MAX_TESS_GEN_LEVEL", GL_MAX_TESS_GEN_LEVEL, 64}, Limit{"GL_MAX_VARYING_VECTORS", GL_MAX_VARYING_VECTORS, 15}}) {
        GLint value = 0;
        glGetIntegerv(limit.value, &value);
        Check(value >= limit.minimum, limit.name, Format("%d", value));
    }

    GLuint vao = 0;
    glCreateVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    for (const auto& test : {TestBindless, TestManyBindless, TestCompute, TestComputeExtensions, TestMultiDrawIndirect, TestTessellation, TestGeometryShader, TestCubeMapArray,
                             TestDepthStencilAndCopies, TestSamplingState, TestBuffersAndQueries}) {
        test();
        glBindVertexArray(vao);
        glFinish();
    }
    TestWindow(window, frames, screenshot, hold, strict);

    Section("result");
    Check(g_glErrors == 0, "no OpenGL errors", Format("%d", g_glErrors));
    Check(glGetGraphicsResetStatus() == GL_NO_ERROR, "device not lost");
    glDeleteVertexArrays(1, &vao);
    glfwDestroyWindow(window);
    glfwTerminate();
    printf("\n%d passed, %d failed, %d optional missing\n", g_passed, g_failed, g_optionalFailed);
    return std::min(g_failed, 100);
}
