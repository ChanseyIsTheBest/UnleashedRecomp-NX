# The deko3d back end of plume, the Switch's renderer (thirdparty/plume is the Windows build's). The interface headers and plume_deko3d* are renut_nx_ultimate_base's (app/thirdparty/plume, GPL-3.0 with
# plume's own MIT files; see README.md here), unchanged unless README.md says so.
cmake_minimum_required(VERSION 3.12)
project(plume_deko3d_backend C CXX)

if(NOT UNLEASHED_RECOMP_SWITCH)
    message(FATAL_ERROR "plume-deko3d is for the Switch build only")
endif()

set(PLUME_SWITCH_UAM_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../uam" CACHE PATH "uam's source (the shader compiler for deko3d)")
option(PLUME_DEKO3D_DEBUG "Link the debug deko3d library (input checks)" OFF)

add_library(plume STATIC
    plume_deko3d.cpp
    plume_deko3d_commands.cpp
    plume_deko3d_raw_compute.cpp
    plume_deko3d_port.cpp
)
target_compile_features(plume PUBLIC cxx_std_20)
target_compile_definitions(plume PUBLIC PLUME_DEKO3D=1 __SWITCH__ NX)
target_include_directories(plume PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${DEVKITPRO}/libnx/include")

if(NOT TARGET uamlib)
    set(NX_ROOT "${DEVKITPRO}/libnx")
    add_subdirectory("${PLUME_SWITCH_UAM_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/uam")
endif()
target_include_directories(plume PRIVATE "${PLUME_SWITCH_UAM_DIR}")
# uam is built with -fPIC, and with -mtp=soft GCC then addresses a thread_local variable through the wrong register. The
# whole program is one executable, so the plain form is right for both (the base has the flag for everything).
target_compile_options(uamlib PRIVATE -ftls-model=local-exec)
target_compile_options(plume PRIVATE -ftls-model=local-exec)

# uam in one object whose strong symbols are local but its API (plume_uam_localize.cmake).
set(PLUME_DEKO3D_BIN "${DEVKITPRO}/devkitA64/bin")
set(PLUME_DEKO3D_HOST_EXE "")
if(CMAKE_HOST_WIN32)
    set(PLUME_DEKO3D_HOST_EXE ".exe")
endif()
set(plume_uam_local "${CMAKE_CURRENT_BINARY_DIR}/uam_local.o")
add_custom_command(
    OUTPUT "${plume_uam_local}"
    COMMAND "${CMAKE_COMMAND}" "-DLD=${PLUME_DEKO3D_BIN}/aarch64-none-elf-ld${PLUME_DEKO3D_HOST_EXE}"
            "-DNM=${PLUME_DEKO3D_BIN}/aarch64-none-elf-nm${PLUME_DEKO3D_HOST_EXE}"
            "-DOBJCOPY=${PLUME_DEKO3D_BIN}/aarch64-none-elf-objcopy${PLUME_DEKO3D_HOST_EXE}"
            "-DARCHIVE=$<TARGET_FILE:uamlib>" "-DOUT=${plume_uam_local}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/plume_uam_localize.cmake"
    DEPENDS uamlib "${CMAKE_CURRENT_SOURCE_DIR}/plume_uam_localize.cmake"
    COMMENT "uam with its strong symbols local but its API (uam_local.o)"
    VERBATIM)
add_custom_target(plume_uam_local DEPENDS "${plume_uam_local}")
add_dependencies(plume plume_uam_local)

if(PLUME_DEKO3D_DEBUG)
    set(plume_deko3d_lib "${DEVKITPRO}/libnx/lib/libdeko3dd.a")
    target_compile_definitions(plume PRIVATE PLUME_DEKO3D_GUARDS=1)
else()
    set(plume_deko3d_lib "${DEVKITPRO}/libnx/lib/libdeko3d.a")
endif()
# The gpfifo kickoff ioctl wrapped: a refused submission is logged and sent again in parts (plume_deko3d.cpp).
target_link_options(plume INTERFACE "LINKER:--wrap=nvioctlChannel_KickoffPb")
target_link_libraries(plume PUBLIC "${plume_uam_local}" "${plume_deko3d_lib}" zstd z nx)
message(STATUS "plume: deko3d back end, uam from ${PLUME_SWITCH_UAM_DIR}, debug library ${PLUME_DEKO3D_DEBUG}")
