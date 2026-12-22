# Libraries the repo only ships as Windows binaries, built from source as static libraries (exact versions).
include(FetchContent)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

FetchContent_Declare(glfw GIT_REPOSITORY https://github.com/glfw/glfw.git GIT_TAG 3.4 GIT_SHALLOW TRUE SYSTEM)
foreach(OPTION GLFW_BUILD_DOCS GLFW_BUILD_TESTS GLFW_BUILD_EXAMPLES GLFW_INSTALL)
    set(${OPTION} OFF CACHE BOOL "" FORCE)
endforeach()

FetchContent_Declare(assimp GIT_REPOSITORY https://github.com/assimp/assimp.git GIT_TAG v5.4.3 GIT_SHALLOW TRUE SYSTEM)
foreach(OPTION ASSIMP_BUILD_TESTS ASSIMP_INSTALL ASSIMP_BUILD_ASSIMP_TOOLS ASSIMP_WARNINGS_AS_ERRORS
        ASSIMP_BUILD_ALL_IMPORTERS_BY_DEFAULT ASSIMP_BUILD_ALL_EXPORTERS_BY_DEFAULT)
    set(${OPTION} OFF CACHE BOOL "" FORCE)
endforeach()
set(ASSIMP_BUILD_FBX_IMPORTER ON CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_OBJ_IMPORTER ON CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ZLIB ON CACHE BOOL "" FORCE)

FetchContent_Declare(fluidsynth GIT_REPOSITORY https://github.com/FluidSynth/fluidsynth.git GIT_TAG v2.6.4 GIT_SHALLOW TRUE SYSTEM)
set(osal cpp11 CACHE STRING "" FORCE) # No glib
foreach(OPTION enable-aufile enable-dbus enable-jack enable-ladspa enable-libsndfile enable-midishare enable-network
        enable-sdl3 enable-pulseaudio enable-pipewire enable-readline enable-openmp enable-framework enable-portaudio
        enable-signalsmith enable-native-dls)
    set(${OPTION} OFF CACHE BOOL "" FORCE)
endforeach()

FetchContent_MakeAvailable(glfw assimp fluidsynth)
if(APPLE AND TARGET zlibstatic)
    # The old zlib in assimp replaces fdopen() with NULL on a Mac unless fdopen is already a macro
    target_compile_definitions(zlibstatic PRIVATE fdopen=fdopen)
endif()
target_link_libraries(Hell2025 PRIVATE glfw assimp::assimp libfluidsynth)
