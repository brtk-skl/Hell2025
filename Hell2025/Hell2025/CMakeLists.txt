# Builds the game on macOS (Apple Silicon) and Linux. Windows keeps using Hell2025.vcxproj.
# The source list comes from Hell2025.vcxproj, so files added there are picked up here as well.
cmake_minimum_required(VERSION 3.25)
project(Hell2025 LANGUAGES C CXX)

if(APPLE)
    enable_language(OBJC)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(PHYSX_ROOT "" CACHE PATH "Folder with the static PhysX 5.3.1 libraries")
option(HELL_SYSTEM_LIBS "Use installed GLFW, assimp and FluidSynth instead of building them" OFF)

# ---- Source list -----------------------------------------------------------------------------
file(STRINGS Hell2025.vcxproj PROJECT_LINES REGEX "<ClCompile Include=")
file(GLOB_RECURSE FILES_ON_DISK RELATIVE ${CMAKE_SOURCE_DIR} src/*.cpp src/*.c vendor/*.cpp vendor/*.c)
foreach(FILE IN LISTS FILES_ON_DISK)
    string(TOLOWER "${FILE}" KEY)
    set("DISK_${KEY}" "${FILE}")
endforeach()

set(SOURCES)
foreach(LINE IN LISTS PROJECT_LINES)
    string(REGEX REPLACE ".*Include=\"([^\"]+)\".*" "\\1" FILE "${LINE}")
    string(REPLACE "\\" "/" FILE "${FILE}")
    if(FILE STREQUAL "src/Hell/ImageTools/ImageCompressor.cpp")
        continue() # Needs Compressonator, see platform/ImageCompressor_bc7enc.cpp
    endif()
    if(FILE STREQUAL "src/Hell/Backend/Integration/SDL.cpp" OR FILE STREQUAL "src/Hell/Input/InputMulti2.cpp")
        continue() # SDL backend, the game uses GLFW
    endif()
    string(TOLOWER "${FILE}" KEY) # Visual Studio does not care about upper and lower case
    if(NOT DEFINED "DISK_${KEY}")
        message(FATAL_ERROR "Hell2025.vcxproj lists ${FILE}, which does not exist")
    endif()
    list(APPEND SOURCES "${DISK_${KEY}}")
endforeach()
list(APPEND SOURCES
    platform/fmod_miniaudio.cpp
    platform/MemoryGuard.cpp
    platform/CrashLog.cpp
    platform/ImageCompressor_bc7enc.cpp
    vendor/bc7enc/bc7enc.cpp)

if(APPLE)
    list(APPEND SOURCES platform/MacWindow.m)
endif()

add_executable(Hell2025 ${SOURCES})

target_compile_definitions(Hell2025 PRIVATE
    NDEBUG TRACY_ENABLE GLM_FORCE_DEPTH_ZERO_TO_ONE _USE_MATH_DEFINES
    VK_NO_PROTOTYPES HELL_NO_SHADERC) # The Vulkan renderer needs ray query. No Metal driver has it, so it is compiled but not usable.

# ---- Libraries -------------------------------------------------------------------------------
if(HELL_SYSTEM_LIBS)
    find_package(glfw3 3.4 REQUIRED)
    find_package(assimp REQUIRED)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FLUIDSYNTH REQUIRED IMPORTED_TARGET fluidsynth)
    target_link_libraries(Hell2025 PRIVATE glfw assimp::assimp PkgConfig::FLUIDSYNTH)
else()
    include(platform/Dependencies.cmake)
endif()

if(NOT PHYSX_ROOT)
    message(FATAL_ERROR "Set PHYSX_ROOT to the folder with the PhysX libraries")
endif()
foreach(LIB PhysXExtensions PhysXCharacterKinematic PhysX PhysXPvdSDK PhysXCooking PhysXCommon PhysXFoundation PhysXTask)
    find_library(PHYSX_${LIB} NAMES ${LIB} ${LIB}_static_64 ${LIB}_static PATHS ${PHYSX_ROOT} ${PHYSX_ROOT}/lib NO_DEFAULT_PATH)
    if(PHYSX_${LIB})
        list(APPEND PHYSX_LIBS ${PHYSX_${LIB}})
    else()
        message(STATUS "PhysX: no separate ${LIB}")
    endif()
endforeach()
target_compile_definitions(Hell2025 PRIVATE PX_PHYSX_STATIC_LIB)
if(APPLE)
    target_link_libraries(Hell2025 PRIVATE ${PHYSX_LIBS})
else()
    target_link_libraries(Hell2025 PRIVATE -Wl,--start-group ${PHYSX_LIBS} -Wl,--end-group)
endif()

find_package(Threads REQUIRED)
target_link_libraries(Hell2025 PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
if(APPLE)
    # GLFW loads libEGL.dylib from the app bundle, see platform/MesaMac.h
    set_target_properties(Hell2025 PROPERTIES BUILD_RPATH "@executable_path/../Frameworks" INSTALL_RPATH "@executable_path/../Frameworks")
    target_link_libraries(Hell2025 PRIVATE "-framework AppKit" "-framework CoreAudio" "-framework AudioToolbox" "-framework CoreFoundation")
endif()

# ---- Include paths, same order as in Hell2025.vcxproj ------------------------------------------
target_include_directories(Hell2025 PRIVATE
    ${CMAKE_SOURCE_DIR} vendor/earcut/include vendor/clipper/include src src/Legacy src/Legacy/Common
    vendor/glad/include)
target_include_directories(Hell2025 SYSTEM PRIVATE
    vendor/glm vendor/stb_image vendor vendor/fmod/include vendor/tinyexr vendor/nlohmann_json/include
    vendor/lodepng/include vendor/bvh/include vendor/midifile/include vendor/magic_enum/include
    vendor/tinyies/include vendor/Vulkan/Include vendor/VulkanMemoryAllocator/include
    vendor/physx/include vendor/physx/include/physx)

# Some #includes differ from the file name in upper and lower case. Fine on Windows and macOS, not on Linux.
if(NOT APPLE)
    set(CASE_DIR ${CMAKE_BINARY_DIR}/case)
    file(WRITE ${CASE_DIR}/volk/volk.h "#include \"${CMAKE_SOURCE_DIR}/vendor/Vulkan/Include/Volk/volk.h\"\n")
    file(WRITE ${CASE_DIR}/Hell/Bvh/BVH.h "#include \"${CMAKE_SOURCE_DIR}/src/Hell/BVH/BVH.h\"\n")
    file(WRITE ${CASE_DIR}/assimp/Scene.h "#include <assimp/scene.h>\n")
    file(WRITE ${CASE_DIR}/assimp/PostProcess.h "#include <assimp/postprocess.h>\n")
    target_include_directories(Hell2025 PRIVATE ${CASE_DIR})
endif()

# ---- Compiler --------------------------------------------------------------------------------
# -ffp-contract=off and -fno-strict-aliasing: behave like MSVC. -Wno-c++11-narrowing: MSVC accepts int to unsigned in { }.
target_compile_options(Hell2025 PRIVATE
    -w -ffp-contract=off -fno-strict-aliasing
    $<$<COMPILE_LANGUAGE:CXX>:-Wno-c++11-narrowing>
    "SHELL:-include ${CMAKE_SOURCE_DIR}/platform/compat.h")
