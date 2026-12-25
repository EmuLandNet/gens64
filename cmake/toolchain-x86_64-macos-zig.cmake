# gens64: a check build of the emulation core and gens-movietest for macOS x86-64 from Linux with zig
# (docs/macos-build.md). zig has the C library headers of macOS but not its frameworks (Cocoa,
# OpenGL...): gens-fltk is built on a Mac (GitHub Actions, .github/workflows/macos.yml).
# cmake -S . -B build/macos-zig -G Ninja --toolchain cmake/toolchain-x86_64-macos-zig.cmake -DGENS64_FLTK=OFF
set(CMAKE_SYSTEM_NAME Darwin)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER ${CMAKE_CURRENT_LIST_DIR}/../tools/zig-macos/mcc)
set(CMAKE_CXX_COMPILER ${CMAKE_CURRENT_LIST_DIR}/../tools/zig-macos/mc++)
set(CMAKE_AR ${CMAKE_CURRENT_LIST_DIR}/../tools/zig/zar CACHE FILEPATH "")
set(CMAKE_RANLIB ${CMAKE_CURRENT_LIST_DIR}/../tools/zig/zranlib CACHE FILEPATH "")
set(CMAKE_OSX_SYSROOT "" CACHE PATH "")
set(CMAKE_OSX_DEPLOYMENT_TARGET "" CACHE STRING "")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
