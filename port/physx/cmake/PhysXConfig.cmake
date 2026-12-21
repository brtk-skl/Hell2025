# Usage in the game:
#   find_package(PhysX REQUIRED CONFIG PATHS <prefix> NO_DEFAULT_PATH)
#   target_link_libraries(<target> PRIVATE PhysX::PhysX)
#
# Works with <physx/PxPhysicsAPI.h> and with <PxPhysicsAPI.h>.
get_filename_component(_physx_prefix "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

if(NOT TARGET PhysX::PhysX)
    find_package(Threads REQUIRED)

    # Order matters for GNU ld: every library comes before the ones it uses.
    set(_physx_libs)
    foreach(_lib PhysXVehicle2 PhysXVehicle PhysXCharacterKinematic PhysXExtensions PhysX PhysXPvdSDK PhysXCooking
                 PhysXCommon PhysXFoundation)
        if(NOT EXISTS "${_physx_prefix}/lib/lib${_lib}.a")
            message(FATAL_ERROR "PhysX library is missing: ${_physx_prefix}/lib/lib${_lib}.a")
        endif()
        list(APPEND _physx_libs "${_physx_prefix}/lib/lib${_lib}.a")
    endforeach()

    add_library(PhysX::PhysX INTERFACE IMPORTED)
    set_target_properties(PhysX::PhysX PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${_physx_prefix}/include;${_physx_prefix}/include/physx"
        INTERFACE_COMPILE_DEFINITIONS "PX_PHYSX_STATIC_LIB;DISABLE_CUDA_PHYSX@PHYSX_EXTRA_DEFINITIONS@"
        INTERFACE_LINK_LIBRARIES "${_physx_libs};Threads::Threads;${CMAKE_DL_LIBS}")
    unset(_physx_libs)
endif()
unset(_physx_prefix)
