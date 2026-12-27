# gens64: the emulation core and gens-movietest built for Linux (docs/core-split.md, stage 3); also macOS
# (25.12, docs/macos-build.md: the same sources, clang of Xcode or zig, cmake/toolchain-x86_64-macos-zig.cmake).
# No interface yet: gens_core (the same sources and options as the Windows build) and the console
# program gens-movietest, which plays a movie and writes the hash log (tools/movietest.py --exe).
# Configure with:  CC=clang CXX=clang++ cmake -S . -B build/linux -G Ninja
include(sources.cmake)

set(R ${CMAKE_CURRENT_SOURCE_DIR})
set(TOOLS ${PROJECT_SOURCE_DIR}/tools/refbuild)
set(GEN ${CMAKE_CURRENT_BINARY_DIR}/gen)
set(GENS_SVN_REV "341" CACHE STRING "Revision shown in the window title")
find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_program(HOST_CC NAMES gcc cc REQUIRED)
find_package(Threads REQUIRED)

# the include shim: case-insensitive aliases of the quoted includes, svnrev.h
# (the last argument is for a Windows header only: on macOS /usr/include may not exist, it does not matter)
execute_process(COMMAND ${Python3_EXECUTABLE} ${TOOLS}/mkshim.py ${R} ${GEN}/ci ${GENS_SVN_REV} /usr/include
                COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND ${Python3_EXECUTABLE} ${TOOLS}/mkshim.py ${R} ${GEN}/ci_core ${GENS_SVN_REV} /usr/include
                        core ${GEN}/ci/gens64_version.h
                COMMAND_ERROR_IS_FATAL ANY)

set(GENS_ORIGINAL_ASM_MODULES blit gfx_cd io Mem_M68k Mem_S68k Mem_SH2 Mem_Z80 Misc pwm SH2a vdp_32X vdp_io vdp_rend z80 Starscream)
set(GENS_VERSION_H ${GEN}/ci/gens64_version.h)
if(APPLE)
  set(GENS_TITLE_ARCH macos)
else()
  set(GENS_TITLE_ARCH linux)
endif()
add_custom_target(gens64_version
  COMMAND ${CMAKE_COMMAND} -DROOT=${PROJECT_SOURCE_DIR} -DOUT=${GENS_VERSION_H}
          "-DPORTED=${GENS_ORIGINAL_ASM_MODULES}" "-DARCH=${GENS_TITLE_ARCH}" -P ${TOOLS}/version.cmake
  BYPRODUCTS ${GENS_VERSION_H} COMMENT "gens64 version tag" VERBATIM)

# Starscream 68000 cores, generated and translated to C as in CMakeLists.txt
set(STAR2C ${PROJECT_SOURCE_DIR}/tools/star2c)
set(GENS_STAR_SOURCES)
foreach(cpu Main Sub)
  string(TOLOWER ${cpu} lc)
  set(gen_exe ${GEN}/${cpu}Star)
  set(asm ${GEN}/${lc}68k.asm)
  set(csrc ${GEN}/${lc}68k.c)
  set(s2c_opt)
  if(cpu STREQUAL "Sub")
    set(s2c_opt --sub)
  endif()
  add_custom_command(OUTPUT ${gen_exe}
    COMMAND ${HOST_CC} -O1 -w -o ${gen_exe} ${R}/Starscream/${cpu}68k/Star.c
    DEPENDS ${R}/Starscream/${cpu}68k/Star.c COMMENT "Starscream generator (${cpu})" VERBATIM)
  add_custom_command(OUTPUT ${asm}
    COMMAND ${gen_exe} ${lc}68k.asm -hog -name ${lc}68k_
    WORKING_DIRECTORY ${GEN} DEPENDS ${gen_exe} COMMENT "Starscream ${lc}68k.asm" VERBATIM)
  add_custom_command(OUTPUT ${csrc}
    COMMAND ${Python3_EXECUTABLE} ${STAR2C}/star2c.py ${asm} ${csrc} ${s2c_opt}
    DEPENDS ${asm} ${STAR2C}/star2c.py COMMENT "star2c ${lc}68k.c" VERBATIM)
  list(APPEND GENS_STAR_SOURCES ${csrc})
endforeach()
set_source_files_properties(${GENS_STAR_SOURCES} PROPERTIES GENERATED TRUE
  OBJECT_DEPENDS ${STAR2C}/x86ops.h COMPILE_OPTIONS "-I${STAR2C};-Wno-unused-label")
set_source_files_properties(src/core/yx5200.c src/core/paprium.c src/core/paprium_lm.c src/core/cd_chd.c PROPERTIES COMPILE_OPTIONS "-std=gnu99")

if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
  set(GENS_MARCH -march=x86-64)
else()
  set(GENS_MARCH)
endif()
function(gens64_linux_options t)
  # the core: src/core and its own shim; gens-movietest: src/movietest too (no interface on Linux)
  if(t STREQUAL "gens_core")
    target_include_directories(${t} PRIVATE ${GEN}/ci_core ${R}/src/core)
  else()
    target_include_directories(${t} PRIVATE ${GEN}/ci ${R}/src/core ${R}/src/movietest)
  endif()
  target_include_directories(${t} PRIVATE ${R}/dependencies ${R}
    ${PROJECT_SOURCE_DIR}/third_party/libchdr/include ${PROJECT_SOURCE_DIR}/third_party/libchdr/compat)
  target_compile_definitions(${t} PRIVATE NDEBUG GENS64_PAPRIUM)
  target_compile_options(${t} PRIVATE
    -O2 ${GENS_MARCH}
    -fms-extensions -fno-strict-aliasing -fwrapv -fsigned-char -ffp-contract=off -w
    $<$<COMPILE_LANGUAGE:C>:-std=gnu89 -fcommon
       -Wno-error=incompatible-function-pointer-types -Wno-error=int-conversion
       -Wno-error=implicit-function-declaration -Wno-error=incompatible-pointer-types>
    $<$<COMPILE_LANGUAGE:CXX>:-std=gnu++11 -include ${R}/src/core/core_compat.h -fdelayed-template-parsing
       -Wno-error=incompatible-function-pointer-types -Wno-error=invalid-token-paste>)
endfunction()

add_library(gens_core STATIC ${GENS_CORE_SOURCES} ${GENS_STAR_SOURCES} src/core/paprium.c src/core/paprium_lm.c src/core/core_posix.c)
add_dependencies(gens_core gens64_version)
gens64_linux_options(gens_core)
target_include_directories(gens_core BEFORE PRIVATE ${R}/src/core/nowin)

set(TP ${PROJECT_SOURCE_DIR}/third_party)
file(GLOB GENS_ZLIB_SRC ${TP}/zlib-1.1.3/*.c)
add_library(gens_zlib STATIC ${GENS_ZLIB_SRC})
# hidden: zlib 1.1.3 exported from gens-fltk (deflate of fltk_record.cpp) would take the place of the
# system's libz in GTK (the file dialog failed: "bad parameters to zlib")
target_compile_options(gens_zlib PRIVATE -O2 -w -fvisibility=hidden)

set(CHD ${TP}/libchdr)
set(CHD_LZMA Alloc Bra86 BraIA64 CpuArch Delta LzFind Lzma86Dec LzmaDec LzmaEnc Sort)
list(TRANSFORM CHD_LZMA PREPEND ${CHD}/deps/lzma-19.00/src/)
list(TRANSFORM CHD_LZMA APPEND .c)
add_library(gens_chd STATIC
  ${CHD}/src/libchdr_bitstream.c ${CHD}/src/libchdr_cdrom.c ${CHD}/src/libchdr_chd.c
  ${CHD}/src/libchdr_flac.c ${CHD}/src/libchdr_huffman.c
  ${CHD_LZMA}
  ${CHD}/deps/zstd/lib/common/entropy_common.c ${CHD}/deps/zstd/lib/common/error_private.c
  ${CHD}/deps/zstd/lib/common/fse_decompress.c ${CHD}/deps/zstd/lib/common/zstd_common.c
  ${CHD}/deps/zstd/lib/common/xxhash.c ${CHD}/deps/zstd/lib/decompress/huf_decompress.c
  ${CHD}/deps/zstd/lib/decompress/zstd_ddict.c ${CHD}/deps/zstd/lib/decompress/zstd_decompress.c
  ${CHD}/deps/zstd/lib/decompress/zstd_decompress_block.c
  ${CHD}/deps/zlib-1.2.11/adler32.c ${CHD}/deps/zlib-1.2.11/crc32.c ${CHD}/deps/zlib-1.2.11/inffast.c
  ${CHD}/deps/zlib-1.2.11/inflate.c ${CHD}/deps/zlib-1.2.11/inftrees.c ${CHD}/deps/zlib-1.2.11/zutil.c)
target_include_directories(gens_chd PRIVATE ${CHD}/compat ${CHD}/include ${CHD}/deps/lzma-19.00/include
  ${CHD}/deps/zlib-1.2.11 ${CHD}/deps/zstd/lib)
target_compile_definitions(gens_chd PRIVATE _7ZIP_ST ZSTD_DISABLE_ASM Z_PREFIX
  z_errmsg=chdz_errmsg inflate_fast=chdz_inflate_fast inflate_table=chdz_inflate_table zcalloc=chdz_zcalloc zcfree=chdz_zcfree)
target_compile_options(gens_chd PRIVATE -O2 -w -std=gnu99 -include ${CHD}/compat/lzma_rename.h)
target_link_libraries(gens_core PRIVATE gens_chd)

# src/hostlib: what the programs other than Gens.exe share (threads and time, files without archives,
# no CD drive)
set(GENS_HOSTLIB_SOURCES src/hostlib/host_threads.cpp src/hostlib/host_plain_files.cpp src/hostlib/host_no_cd_drive.cpp)
add_executable(gens-movietest src/movietest/movietest_main.cpp src/movietest/movietest_host.cpp ${GENS_HOSTLIB_SOURCES})
gens64_linux_options(gens-movietest)
set_target_properties(gens-movietest PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
target_link_libraries(gens-movietest PRIVATE gens_core gens_zlib Threads::Threads)
# a program that runs on other distributions too (no shared libraries): -DGENS64_LINUX_STATIC=ON
option(GENS64_LINUX_STATIC "gens-movietest: link statically" OFF)
if(GENS64_LINUX_STATIC)
  target_link_options(gens-movietest PRIVATE -static)
endif()

# gens-fltk: the FLTK interface (fltk.cmake)
include(fltk.cmake)
