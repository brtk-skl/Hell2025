# Builds PhysX 5.3.1 as static, CPU-only libraries on Linux x86_64 and macOS arm64.
#
# This replaces NVIDIA's two top-level CMake files (source/compiler/cmake/CMakeLists.txt and
# source/compiler/cmake/linux/CMakeLists.txt). The per-library files from NVIDIA, which hold the source lists, are used
# unchanged. The "linux" platform files only pick the unix/ sources, so they fit macOS as well.
#
# Normally called by build-physx.sh.
cmake_minimum_required(VERSION 3.20)
project(PhysXStatic C CXX)

set(PHYSX_ROOT_DIR "" CACHE PATH "The physx/ folder of a patched PhysX 5.3.1 checkout")
option(PHYSX_USE_NEON "arm64 only: use the NEON vector code that NVIDIA enables only for Nintendo Switch" OFF)

if(NOT EXISTS "${PHYSX_ROOT_DIR}/include/PxPhysicsAPI.h")
    message(FATAL_ERROR "PHYSX_ROOT_DIR does not point to a PhysX source tree: '${PHYSX_ROOT_DIR}'")
endif()
if(NOT CMAKE_BUILD_TYPE STREQUAL "Release")
    message(FATAL_ERROR "Only CMAKE_BUILD_TYPE=Release is supported, got '${CMAKE_BUILD_TYPE}'")
endif()

# --- Compiler settings -----------------------------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# As in NVIDIA's build: -O3, no exceptions, hidden visibility, no fused multiply-add contraction, no fast-math.
# Different from NVIDIA's build:
#   RTTI stays on, so that a program with RTTI can derive from PhysX classes and use dynamic_cast/typeid on PhysX objects.
#   -fno-strict-aliasing also for Clang (NVIDIA: GCC only), because the code relies on type punning.
#   No -Werror, because these compilers are newer than the ones NVIDIA tested.
add_compile_options(
    $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>
    $<$<COMPILE_LANGUAGE:CXX>:-frtti>
    -ffunction-sections -fdata-sections
    -fvisibility=hidden
    -fno-strict-aliasing
    -ffp-contract=off
    "-ffile-prefix-map=${PHYSX_ROOT_DIR}=physx"
    -Wall -Wno-unused-function -Wno-invalid-offsetof -Wno-unknown-pragmas)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options(-ffp-exception-behavior=maytrap -Wno-unused-private-field -Wno-unused-local-typedef)
else()
    add_compile_options(-fno-delete-null-pointer-checks -Wno-class-memaccess -Wno-array-bounds -Wno-stringop-overflow
                        -Wno-uninitialized -Wno-maybe-uninitialized -Wno-nonnull-compare -Wno-template-id-cdtor)
endif()
set(CMAKE_CXX_FLAGS_RELEASE "-O3")
set(CMAKE_C_FLAGS_RELEASE "-O3")

# --- Variables that NVIDIA's per-library files expect ----------------------------------------------------------------
set(PROJECT_CMAKE_FILES_DIR source/compiler/cmake)
set(TARGET_BUILD_PLATFORM linux)
set(PX_GENERATE_STATIC_LIBRARIES ON)
set(PX_GENERATE_SOURCE_DISTRO OFF)
set(PX_GENERATE_GPU_PROJECTS OFF)
set(PUBLIC_RELEASE ON) # leaves out files that are not part of the public source

# DISABLE_CUDA_PHYSX switches PX_SUPPORT_GPU_PHYSX off. macOS has it off anyway, Linux needs the define.
set(PHYSX_LINUX_COMPILE_DEFS "PX_PHYSX_STATIC_LIB;DISABLE_CUDA_PHYSX")
if(PHYSX_USE_NEON)
    list(APPEND PHYSX_LINUX_COMPILE_DEFS "PX_USE_NEON_AOS")
endif()
set(PHYSX_LINUX_RELEASE_COMPILE_DEFS "NDEBUG;PX_SUPPORT_PVD=0;PX_SUPPORT_OMNI_PVD=0")

# --- Libraries -------------------------------------------------------------------------------------------------------
set(PHYSX_LIBRARIES
    PhysXFoundation PhysX PhysXCharacterKinematic PhysXCommon PhysXCooking PhysXExtensions PhysXPvdSDK
    PhysXVehicle PhysXVehicle2)
# Object libraries. NVIDIA's files put them into libPhysX.a (FastXml into libPhysXExtensions.a).
set(PHYSX_OBJECT_LIBRARIES LowLevel LowLevelAABB LowLevelDynamics SceneQuery SimulationController FastXml PhysXTask)

foreach(lib IN LISTS PHYSX_LIBRARIES PHYSX_OBJECT_LIBRARIES)
    include("${PHYSX_ROOT_DIR}/${PROJECT_CMAKE_FILES_DIR}/${lib}.cmake")
endforeach()

foreach(lib IN LISTS PHYSX_LIBRARIES)
    set_target_properties(${lib} PROPERTIES
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
        ARCHIVE_OUTPUT_NAME_RELEASE "${lib}")
endforeach()
