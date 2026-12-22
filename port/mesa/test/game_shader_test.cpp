// Compiles, links and uses once every OpenGL program the game loads.
// The list of programs is read from the game's own GL_create_shaders.cpp.
//
//   game_shader_test <GL_create_shaders.cpp> <res/shaders/OpenGL> [--only NAME] [--no-draw] [--from NUMBER]
//
// Every program is used with zeroed buffers and no textures: this builds the
// pipelines in the driver, it does not check what the shaders draw. Exits with
// the number of programs with a problem (at most 100).

#include <glad/gl.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

#include "MesaMac.h"

using std::string;
using std::vector;
namespace fs = std::filesystem;

struct ProgramEntry {
    string name, folder;
    vector<string> files, defines;
};

static string ReadFile(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

static vector<string> Quoted(const string& text) {
    vector<string> result;
    for (size_t at = text.find('"'); at != string::npos;) {
        const size_t end = text.find('"', at + 1);
        if (end == string::npos) break;
        result.push_back(text.substr(at + 1, end - at - 1));
        at = text.find('"', end + 1);
    }
    return result;
}

static vector<ProgramEntry> ReadPrograms(const string& path) {
    vector<ProgramEntry> result;
    std::istringstream source(ReadFile(path));
    for (string line; std::getline(source, line);) {
        const size_t call = line.find("LoadShader(");
        const size_t comment = line.find("//");
        if (call == string::npos || comment < call) continue;
        const size_t open = line.find('{', call), close = line.find('}', open);
        if (close == string::npos) continue;
        const vector<string> names = Quoted(line.substr(call, open - call));
        ProgramEntry entry;
        entry.name = names.back();
        if (names.size() > 1) entry.folder = names.front();
        entry.files = Quoted(line.substr(open, close - open));
        const size_t open2 = line.find('{', close);
        if (open2 != string::npos) entry.defines = Quoted(line.substr(open2, line.find('}', open2) - open2));
        result.push_back(entry);
    }
    return result;
}

// The game was made on Windows, so the case of file names does not always match.
static fs::path FindFile(const fs::path& path) {
    std::error_code error;
    if (fs::exists(path, error)) return path;
    const auto lower = [](string text) {
        std::transform(text.begin(), text.end(), text.begin(), ::tolower);
        return text;
    };
    for (const auto& entry : fs::directory_iterator(path.parent_path(), error)) {
        if (lower(entry.path().filename().string()) == lower(path.filename().string())) return entry.path();
    }
    return path;
}

// Same rules as OpenGLShaderModule in the game: every include once, #version only from the root.
static void Parse(const fs::path& path, bool root, std::set<string>& included, string& output) {
    std::ifstream file(FindFile(path));
    if (!file) output += "#error missing file " + path.string() + "\n";
    bool first = true;
    for (string line; std::getline(file, line);) {
        if (first && line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3);
        first = false;
        const size_t start = line.find_first_not_of(" \t\r");
        const string trimmed = start == string::npos ? "" : line.substr(start);
        if (trimmed.rfind("#include", 0) == 0 && Quoted(trimmed).size() == 1) {
            const fs::path include = fs::weakly_canonical(path.parent_path() / Quoted(trimmed)[0]);
            if (included.insert(include.string()).second) Parse(include, false, included, output);
            continue;
        }
        if (trimmed.rfind("#version", 0) == 0 && !root) continue;
        output += line + "\n";
    }
}

static GLenum StageType(const string& file) {
    static const std::map<string, GLenum> types = {{".vert", GL_VERTEX_SHADER}, {".frag", GL_FRAGMENT_SHADER}, {".geom", GL_GEOMETRY_SHADER},
                                                   {".tesc", GL_TESS_CONTROL_SHADER}, {".tese", GL_TESS_EVALUATION_SHADER}, {".comp", GL_COMPUTE_SHADER}};
    return types.at(fs::path(file).extension().string());
}

// Everything the driver writes to stderr goes to a file, so it can be assigned to a program.
struct ErrorOutput {
    FILE* file = tmpfile();
    long position = 0;
    ErrorOutput() { dup2(fileno(file), 2); }
    string Next() {
        fflush(stderr);
        const long end = lseek(fileno(file), 0, SEEK_END);
        string text((size_t)(end - position), 0);
        const ssize_t size = pread(fileno(file), text.data(), text.size(), position);
        text.resize(size > 0 ? (size_t)size : 0);
        position = end;
        return text;
    }
};

static void PostCall(void*, const char* name, GLADapiproc, int, ...) {
    const GLenum error = glad_glGetError();
    if (error) fprintf(stderr, "GL error 0x%04x in %s\n", error, name);
}

struct Use {
    GLuint buffer = 0;
    GLuint words[2] = {};
    void Prepare() {
        glCreateBuffers(1, &buffer);
        glNamedBufferStorage(buffer, 1 << 20, nullptr, GL_DYNAMIC_STORAGE_BIT);
        // The buffer is bound everywhere, so every texture handle in it has to be valid. Zink's handles
        // are small numbers, and all other values get small as well.
        GLuint texture = 0;
        glCreateTextures(GL_TEXTURE_2D, 1, &texture);
        glTextureStorage2D(texture, 1, GL_RGBA8, 4, 4);
        const GLuint64 handle = glGetTextureHandleARB(texture);
        const float white[4] = {1, 1, 1, 1}; // lavapipe crashes on bindless textures nobody wrote to
        glClearTexImage(texture, 0, GL_RGBA, GL_FLOAT, white);
        glMakeTextureHandleResidentARB(handle);
        words[0] = (GLuint)handle;
        words[1] = (GLuint)(handle >> 32);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    }

    static vector<std::pair<GLint, GLint>> Interface(GLuint program, GLenum interface) {
        vector<std::pair<GLint, GLint>> result; // location, type
        GLint count = 0;
        glGetProgramInterfaceiv(program, interface, GL_ACTIVE_RESOURCES, &count);
        for (GLint i = 0; i < count; i++) {
            const GLenum properties[] = {GL_LOCATION, GL_TYPE, GL_ARRAY_SIZE};
            GLint values[3] = {};
            glGetProgramResourceiv(program, interface, i, 3, properties, 3, nullptr, values);
            for (GLint k = 0; k < std::max(1, values[2]) && values[0] >= 0; k++) result.push_back({values[0] + k, values[1]});
        }
        return result;
    }

    static int BaseType(GLint type) { // 0 float, 1 int, 2 uint
        switch (type) {
        case GL_INT: case GL_INT_VEC2: case GL_INT_VEC3: case GL_INT_VEC4: return 1;
        case GL_UNSIGNED_INT: case GL_UNSIGNED_INT_VEC2: case GL_UNSIGNED_INT_VEC3: case GL_UNSIGNED_INT_VEC4: return 2;
        default: return 0;
        }
    }

    static int Components(GLint type) {
        switch (type) {
        case GL_FLOAT: case GL_INT: case GL_UNSIGNED_INT: return 1;
        case GL_FLOAT_VEC2: case GL_INT_VEC2: case GL_UNSIGNED_INT_VEC2: return 2;
        case GL_FLOAT_VEC3: case GL_INT_VEC3: case GL_UNSIGNED_INT_VEC3: return 3;
        default: return 4;
        }
    }

    void Run(GLuint program, const ProgramEntry& entry) {
        // The program before may have written to it.
        glClearNamedBufferData(buffer, GL_RG32UI, GL_RG_INTEGER, GL_UNSIGNED_INT, words);
        glUseProgram(program);
        GLint maxStorage = 0, maxUniform = 0;
        glGetIntegerv(GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS, &maxStorage);
        glGetIntegerv(GL_MAX_UNIFORM_BUFFER_BINDINGS, &maxUniform);
        for (GLint i = 0; i < std::min(maxStorage, 128); i++) glBindBufferBase(GL_SHADER_STORAGE_BUFFER, i, buffer);
        for (GLint i = 0; i < std::min(maxUniform, 16); i++) glBindBufferRange(GL_UNIFORM_BUFFER, i, buffer, 0, 65536);

        if (StageType(entry.files[0]) == GL_COMPUTE_SHADER) {
            glDispatchCompute(1, 1, 1);
            glMemoryBarrier(GL_ALL_BARRIER_BITS);
            return;
        }

        GLuint vao = 0, fbo = 0;
        glCreateVertexArrays(1, &vao);
        glVertexArrayVertexBuffer(vao, 0, buffer, 0, 64);
        for (const auto& [location, type] : Interface(program, GL_PROGRAM_INPUT)) {
            glEnableVertexArrayAttrib(vao, location);
            if (BaseType(type)) glVertexArrayAttribIFormat(vao, location, Components(type), BaseType(type) == 1 ? GL_INT : GL_UNSIGNED_INT, 0);
            else glVertexArrayAttribFormat(vao, location, Components(type), GL_FLOAT, GL_FALSE, 0);
            glVertexArrayAttribBinding(vao, location, 0);
        }
        glCreateFramebuffers(1, &fbo);
        vector<GLuint> textures;
        vector<GLenum> drawBuffers;
        for (const auto& [location, type] : Interface(program, GL_PROGRAM_OUTPUT)) {
            if (location > 7) continue;
            GLuint texture = 0;
            glCreateTextures(GL_TEXTURE_2D, 1, &texture);
            const GLenum formats[] = {GL_RGBA16F, GL_RGBA32I, GL_RGBA32UI};
            glTextureStorage2D(texture, 1, formats[BaseType(type)], 32, 32);
            glNamedFramebufferTexture(fbo, GL_COLOR_ATTACHMENT0 + location, texture, 0);
            textures.push_back(texture);
            drawBuffers.resize(std::max<size_t>(drawBuffers.size(), location + 1), GL_NONE);
            drawBuffers[location] = GL_COLOR_ATTACHMENT0 + location;
        }
        GLuint depth = 0;
        glCreateTextures(GL_TEXTURE_2D, 1, &depth);
        glTextureStorage2D(depth, 1, GL_DEPTH32F_STENCIL8, 32, 32);
        glNamedFramebufferTexture(fbo, GL_DEPTH_STENCIL_ATTACHMENT, depth, 0);
        if (drawBuffers.empty()) glNamedFramebufferDrawBuffer(fbo, GL_NONE);
        else glNamedFramebufferDrawBuffers(fbo, (GLsizei)drawBuffers.size(), drawBuffers.data());

        GLenum mode = GL_TRIANGLES;
        for (const string& file : entry.files) {
            if (StageType(file) == GL_TESS_CONTROL_SHADER) mode = GL_PATCHES;
        }
        glPatchParameteri(GL_PATCH_VERTICES, 4);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glViewport(0, 0, 32, 32);
        glEnable(GL_DEPTH_TEST);
        glBindVertexArray(vao);
        glDrawArrays(mode, 0, 12);
        glDisable(GL_DEPTH_TEST);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glBindVertexArray(0);
        glDeleteVertexArrays(1, &vao);
        glDeleteFramebuffers(1, &fbo);
        glDeleteTextures((GLsizei)textures.size(), textures.data());
        glDeleteTextures(1, &depth);
    }
};

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: game_shader_test <GL_create_shaders.cpp> <res/shaders/OpenGL> [--only NAME] [--no-draw] [--from NUMBER]\n");
        return 100;
    }
    string only;
    bool use = true;
    int from = 0;
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--only") && i + 1 < argc) only = argv[++i];
        else if (!strcmp(argv[i], "--no-draw")) use = false;
        else if (!strcmp(argv[i], "--from") && i + 1 < argc) from = atoi(argv[++i]); // goes on after a crash
    }
    const fs::path root = fs::absolute(argv[2]);
    const vector<ProgramEntry> programs = ReadPrograms(argv[1]);
    setvbuf(stdout, nullptr, _IOLBF, 0);

#ifdef __APPLE__
    MesaMac::SetupEnvironment();
#endif
    glfwSetErrorCallback([](int code, const char* text) { printf("GLFW error %d: %s\n", code, text); });
    if (!glfwInit()) return 100;
    glfwWindowHint(GLFW_CONTEXT_CREATION_API, GLFW_EGL_CONTEXT_API);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    GLFWwindow* window = glfwCreateWindow(640, 360, "shaders", nullptr, nullptr);
    if (!window) return 100;
    glfwMakeContextCurrent(window);
    if (!gladLoadGL((GLADloadfunc)glfwGetProcAddress)) return 100;
    gladSetGLPostCallback(PostCall);
    printf("%s, %s\n%zu programs\n", (const char*)glGetString(GL_RENDERER), (const char*)glGetString(GL_VERSION), programs.size());

    // KosmicKrisp has no transform feedback, software Vulkan has it unless it is told to hide it.
    bool transformFeedback = false;
    GLint extensions = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &extensions);
    for (GLint i = 0; i < extensions; i++) transformFeedback |= !strcmp((const char*)glGetStringi(GL_EXTENSIONS, i), "GL_EXT_transform_feedback");
    printf("transform feedback: %s\n", transformFeedback ? "yes" : "no");

    Use user;
    user.Prepare();
    ErrorOutput errors;
    int failed = 0, done = 0;
    double total = 0;
    using Clock = std::chrono::steady_clock;
    for (int number = from; number < (int)programs.size(); number++) {
        const ProgramEntry& entry = programs[number];
        if (!only.empty() && entry.name != only) continue;
        printf("%3d %-34s ", number, (entry.folder.empty() ? entry.name : entry.folder + "/" + entry.name).c_str());
        fflush(stdout);
        const auto start = Clock::now();
        const GLuint program = glCreateProgram();
        string log;
        for (const string& file : entry.files) {
            std::set<string> included;
            string source;
            const fs::path path = root / entry.folder / file;
            Parse(path, true, included, source);
            string defines;
            for (const string& define : entry.defines) defines += "#define " + define + "\n";
            const size_t version = source.find("#version");
            if (version != string::npos) source.insert(source.find('\n', version) + 1, defines);
            const char* text = source.c_str();
            const GLuint shader = glCreateShader(StageType(file));
            glShaderSource(shader, 1, &text, nullptr);
            glCompileShader(shader);
            GLint status = 0;
            glGetShaderiv(shader, GL_COMPILE_STATUS, &status);
            if (!status) {
                char info[2048] = "";
                glGetShaderInfoLog(shader, sizeof(info), nullptr, info);
                log += file + ": " + info + "\n";
            }
            glAttachShader(program, shader);
            glDeleteShader(shader);
        }
        if (log.empty()) {
            glLinkProgram(program);
            GLint status = 0;
            glGetProgramiv(program, GL_LINK_STATUS, &status);
            if (!status) {
                char info[2048] = "";
                glGetProgramInfoLog(program, sizeof(info), nullptr, info);
                log += string("link: ") + info + "\n";
            }
        }
        const double linked = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        if (log.empty() && use) {
            user.Run(program, entry);
            glFinish();
        }
        glUseProgram(0);
        glDeleteProgram(program);
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        total += ms;
        done++;
        log += errors.Next();
        failed += !log.empty();
        printf("%s %7.0f ms, %6.0f ms of it first use\n", log.empty() ? "ok  " : "FAIL", ms, ms - linked);
        if (!log.empty()) printf("%s\n", log.substr(0, 6000).c_str());
        if (glGetGraphicsResetStatus() != GL_NO_ERROR) {
            printf("device lost, stopping\n");
            failed++;
            break;
        }
    }
    printf("\n%d programs, %d with problems, %.1f s\n", done, failed, total / 1000);
    glfwTerminate();
    return std::min(failed, 100);
}
