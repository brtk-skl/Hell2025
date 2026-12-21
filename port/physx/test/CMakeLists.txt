# A C++20 program with exceptions and RTTI, like the game, that uses PhysX only through PhysXConfig.cmake.
cmake_minimum_required(VERSION 3.20)
project(PhysXSmoke CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(PhysX REQUIRED CONFIG)
add_executable(physx_smoke physx_smoke.cpp)
target_compile_options(physx_smoke PRIVATE -Wall -Wextra)
target_link_libraries(physx_smoke PRIVATE PhysX::PhysX)
