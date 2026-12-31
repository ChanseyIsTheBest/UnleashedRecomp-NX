# pack_files (the game's archives with LZ4 instead of LZX, other files in ZXC blocks) for the PC: docs/SWITCH-DEKO3D.md, "Smaller game files".
#   cmake -S tools/media -B build/media-tools -DCMAKE_BUILD_TYPE=Release && cmake --build build/media-tools
# reader_test (test_readers.py uses it) and player_test are built too where libopus is found.
cmake_minimum_required(VERSION 3.20)
project(UnleashedRecompMediaTools C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(ZXC "${ROOT}/thirdparty/zxc")
set(LZ4 "${ROOT}/tools/XenosRecomp/thirdparty/smol-v/testing/external/lz4" CACHE PATH "a folder with LZ4's lz4.c and lz4hc.c")
set(FMT "${ROOT}/tools/XenonRecomp/thirdparty/fmt/include" CACHE PATH "fmt's include folder")
find_package(Threads REQUIRED)

add_library(codecs STATIC
    "${ZXC}/src/lib/zxc_common.c" "${ZXC}/src/lib/zxc_pivco_tables.c" "${ZXC}/src/lib/zxc_dict.c" "${ZXC}/src/lib/zxc_dispatch.c"
    "${ZXC}/src/lib/zxc_pstream.c" "${ZXC}/src/lib/zxc_seekable.c" "${ZXC}/src/lib/zxc_compress.c" "${ZXC}/src/lib/zxc_decompress.c"
    "${ZXC}/src/lib/zxc_huffman.c" "${LZ4}/lz4.c" "${LZ4}/lz4hc.c")
target_compile_definitions(codecs PUBLIC ZXC_STATIC_DEFINE PRIVATE ZXC_ONLY_DEFAULT ZXC_FUNCTION_SUFFIX=_default RENUT_ZXC_SMALL)
target_include_directories(codecs PUBLIC "${ZXC}/include" "${LZ4}" PRIVATE "${ZXC}/src/lib" "${ZXC}/src/lib/vendors")

set(MEDIA "${ROOT}/UnleashedRecomp/media")
add_library(media STATIC "${MEDIA}/common.cpp" "${MEDIA}/archive_file.cpp" "${MEDIA}/lz4_blocks.cpp"
    "${ROOT}/UnleashedRecomp/os/switch/lzx_switch.cpp")
target_compile_definitions(media PUBLIC FMT_HEADER_ONLY)
target_include_directories(media PUBLIC "${MEDIA}/base" "${ROOT}/UnleashedRecomp" "${FMT}")
target_link_libraries(media PUBLIC codecs Threads::Threads)

add_executable(pack_files pack_files.cpp)
target_link_libraries(pack_files PRIVATE media)

find_path(OPUS_INCLUDE opus/opus.h)
find_library(OPUS_LIBRARY opus)
if (OPUS_INCLUDE AND OPUS_LIBRARY)
    add_executable(reader_test reader_test.cpp "${MEDIA}/movie_file.cpp" "${MEDIA}/sound_file.cpp" "${MEDIA}/sound_player.cpp" "${MEDIA}/stand_in.cpp")
    target_include_directories(reader_test PRIVATE "${OPUS_INCLUDE}")
    target_link_libraries(reader_test PRIVATE media "${OPUS_LIBRARY}")
    add_executable(player_test player_test.cpp "${ROOT}/UnleashedRecomp/os/switch/movie_player_switch.cpp" "${MEDIA}/movie_file.cpp" "${MEDIA}/sound_file.cpp"
        "${MEDIA}/sound_player.cpp" "${MEDIA}/stand_in.cpp")
    target_include_directories(player_test PRIVATE "${OPUS_INCLUDE}" "${ROOT}/thirdparty/nxvideo")
    target_link_libraries(player_test PRIVATE media "${OPUS_LIBRARY}")
endif()
