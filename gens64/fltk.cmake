# gens64: gens-fltk - the interface on FLTK (src/fltk) over the emulation core gens_core, for Linux and
# Windows (docs/architecture.md). Included at the end of CMakeLists.txt (Windows) and linux.cmake.
# FLTK 1.4.4 comes with the sources (third_party/fltk-1.4.4) and is linked statically.
if(WIN32 AND NOT GENS_WIN64)
  set(gens_fltk_default OFF)	# the 32-bit reference build: Gens.exe only (-DGENS64_FLTK=ON for gens-fltk)
else()
  set(gens_fltk_default ON)
endif()
option(GENS64_FLTK "Build gens-fltk, the FLTK interface (src/fltk)" ${gens_fltk_default})
if(NOT GENS64_FLTK)
  return()
endif()

# FLTK: the library only (no fluid, tests, shared libraries); X11 without Wayland on Linux
set(FLTK_DIR_SRC ${PROJECT_SOURCE_DIR}/third_party/fltk-1.4.4)
foreach(o FLTK_BUILD_TEST FLTK_BUILD_EXAMPLES FLTK_BUILD_FLUID FLTK_BUILD_FLTK_OPTIONS FLTK_BUILD_SHARED_LIBS
          FLTK_BUILD_FORMS FLTK_BACKEND_WAYLAND FLTK_GRAPHICS_CAIRO FLTK_USE_PANGO
          FLTK_USE_SYSTEM_LIBJPEG FLTK_USE_SYSTEM_LIBPNG FLTK_USE_SYSTEM_ZLIB FLTK_BUILD_HTML_DOCS
          FLTK_BUILD_PDF_DOCS FLTK_INSTALL_HTML_DOCS FLTK_INSTALL_PDF_DOCS)
  set(${o} OFF CACHE BOOL "gens64: fltk.cmake" FORCE)
endforeach()
if(WIN32 OR APPLE)
  set(FLTK_BACKEND_X11 OFF CACHE BOOL "gens64: fltk.cmake" FORCE)	# else FLTK links -lGL -lGLU on Windows too; macOS: Cocoa
else()
  set(FLTK_BACKEND_X11 ON CACHE BOOL "gens64: fltk.cmake" FORCE)
endif()
set(FLTK_BUILD_GL ON CACHE BOOL "gens64: fltk.cmake: the OpenGL output (fltk_video.cpp)" FORCE)
add_subdirectory(${FLTK_DIR_SRC} ${CMAKE_BINARY_DIR}/fltk EXCLUDE_FROM_ALL)

# SDL3: the sound output, the gamepads and the timers (no window: FLTK has them), static
set(SDL_DIR_SRC ${PROJECT_SOURCE_DIR}/third_party/SDL-3.4.20)
foreach(o SDL_SHARED SDL_TEST_LIBRARY SDL_TESTS SDL_EXAMPLES SDL_INSTALL SDL_UNINSTALL SDL_VIDEO SDL_GPU
          SDL_RENDER SDL_CAMERA SDL_DIALOG SDL_TRAY SDL_POWER SDL_DISKAUDIO SDL_LIBURING SDL_IBUS)
  set(${o} OFF CACHE BOOL "gens64: fltk.cmake" FORCE)
endforeach()
foreach(o SDL_STATIC SDL_AUDIO SDL_JOYSTICK SDL_HAPTIC SDL_HIDAPI SDL_SENSOR SDL_UNIX_CONSOLE_BUILD)
  set(${o} ON CACHE BOOL "gens64: fltk.cmake" FORCE)
endforeach()
add_subdirectory(${SDL_DIR_SRC} ${CMAKE_BINARY_DIR}/sdl3 EXCLUDE_FROM_ALL)

# the dark theme: the boxes of the Gleam, GTK+, Plastic and Oxy schemes with a variable shine colour,
# generated from FLTK's own sources (tools/fltk/gen_dark_boxes.py)
set(GENS_DARK_BOXES ${GEN}/fltk_dark_boxes.cpp)
add_custom_command(OUTPUT ${GENS_DARK_BOXES}
  COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/fltk/gen_dark_boxes.py ${FLTK_DIR_SRC}/src ${GENS_DARK_BOXES}
  DEPENDS ${PROJECT_SOURCE_DIR}/tools/fltk/gen_dark_boxes.py ${FLTK_DIR_SRC}/src/fl_gleam.cxx ${FLTK_DIR_SRC}/src/fl_gtk.cxx
          ${FLTK_DIR_SRC}/src/fl_plastic.cxx ${FLTK_DIR_SRC}/src/fl_oxy.cxx
  COMMENT "FLTK boxes of the dark theme" VERBATIM)

# archives (host_archives.cpp): zip through Gens' minizip (zlib), 7z through the 7z decoder of the LZMA SDK
# 19.00 (third_party/lzma-sdk-19.00, public domain; its LzmaDec etc. are not libchdr's: those are renamed)
set(SDK7Z ${PROJECT_SOURCE_DIR}/third_party/lzma-sdk-19.00/C)
add_library(gens_7z STATIC ${SDK7Z}/7zAlloc.c ${SDK7Z}/7zArcIn.c ${SDK7Z}/7zBuf.c ${SDK7Z}/7zBuf2.c ${SDK7Z}/7zCrc.c
  ${SDK7Z}/7zCrcOpt.c ${SDK7Z}/7zDec.c ${SDK7Z}/7zFile.c ${SDK7Z}/7zStream.c ${SDK7Z}/Alloc.c ${SDK7Z}/Bcj2.c
  ${SDK7Z}/Bra.c ${SDK7Z}/Bra86.c ${SDK7Z}/BraIA64.c ${SDK7Z}/CpuArch.c ${SDK7Z}/Delta.c ${SDK7Z}/Lzma2Dec.c
  ${SDK7Z}/LzmaDec.c ${SDK7Z}/Ppmd7.c ${SDK7Z}/Ppmd7Dec.c ${R}/src/win32/unzip.c)
target_include_directories(gens_7z PRIVATE ${SDK7Z} ${R}/src/core ${PROJECT_SOURCE_DIR}/third_party/zlib-1.1.3)
target_compile_definitions(gens_7z PRIVATE _7ZIP_ST)
target_compile_options(gens_7z PRIVATE -O2 -w)
set(GENS_FLTK_HOSTLIB src/hostlib/host_threads.cpp src/hostlib/host_archives.cpp src/hostlib/host_no_cd_drive.cpp
	src/hostlib/host_temp.cpp)

set(GENS_FLTK_SOURCES src/fltk/fltk_main.cpp src/fltk/fltk_window.cpp src/fltk/fltk_host.cpp
  src/fltk/fltk_theme.cpp src/fltk/fltk_lang.cpp src/fltk/fltk_config.cpp src/fltk/fltk_sound.cpp src/fltk/fltk_hotkeys.cpp src/fltk/fltk_movie.cpp src/fltk/fltk_files.cpp src/fltk/fltk_input.cpp src/fltk/fltk_options.cpp src/fltk/fltk_cpu_sound.cpp src/fltk/fltk_video.cpp src/fltk/fltk_graphics.cpp src/fltk/fltk_shaders.cpp src/fltk/ram_search_engine.cpp src/fltk/fltk_ram_tools.cpp src/fltk/fltk_viewers.cpp src/fltk/fltk_debugger.cpp src/fltk/fltk_tas.cpp src/fltk/fltk_tracer.cpp src/fltk/fltk_ggenie.cpp src/fltk/fltk_lua.cpp src/fltk/fltk_record.cpp src/fltk/fltk_idle.cpp src/fltk/fltk_vgm.cpp src/fltk/fltk_romcd.cpp src/fltk/fltk_history.cpp src/fltk/fltk_about.cpp src/fltk/fltk_netplay.cpp src/fltk/fltk_netplay_nat.cpp src/fltk/gens_lua_win32.cpp src/fltk/gens_tracer_win32.cpp src/fltk/gens_tracer_cd_win32.cpp src/win32/sprite_boxing.cpp
  ${GENS_DARK_BOXES} ${GENS_FLTK_HOSTLIB})
if(WIN32)
  # the icon of the .exe: Gens.exe's (IDI_GENS, Gens2.ico); the windows and the taskbar have Sonic
  # (Fl_Window::default_icons). windres needs the bit depth in the .ico (fix_ico.py)
  set(fltk_res ${CMAKE_CURRENT_BINARY_DIR}/gens-fltk.res.o)
  add_custom_command(OUTPUT ${fltk_res}
    COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/refbuild/fix_ico.py ${R}/resource/Gens2.ico ${CMAKE_CURRENT_BINARY_DIR}/Gens2.ico
    COMMAND ${CMAKE_RC_COMPILER} -I ${CMAKE_CURRENT_BINARY_DIR} -I ${R}/src/fltk ${R}/src/fltk/gens-fltk.rc -O coff -o ${fltk_res}
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    DEPENDS ${R}/src/fltk/gens-fltk.rc ${R}/src/fltk/gens-fltk.manifest ${R}/resource/Gens2.ico ${PROJECT_SOURCE_DIR}/tools/refbuild/fix_ico.py
    COMMENT "gens-fltk resources" VERBATIM)
  set_source_files_properties(${fltk_res} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
  add_executable(gens-fltk WIN32 ${GENS_FLTK_SOURCES} ${fltk_res})
  gens64_compile_options(gens-fltk)
  # the old code's folders only for the "quoted" includes: its io.h (the controllers) would hide the
  # C runtime's <io.h>, which FLTK's headers include (through <dirent.h>)
  get_target_property(dirs gens-fltk INCLUDE_DIRECTORIES)
  set_property(TARGET gens-fltk PROPERTY INCLUDE_DIRECTORIES "")
  foreach(d ${dirs})
    target_compile_options(gens-fltk PRIVATE "SHELL:-iquote ${d}")
  endforeach()
  target_link_libraries(gens-fltk PRIVATE gens_core gens_lua gens_7z ${GENS_IMAGE_LIBS} fltk::gl fltk::images fltk::fltk SDL3::SDL3-static opengl32 winmm dwmapi advapi32)
  target_link_options(gens-fltk PRIVATE -static -static-libgcc -static-libstdc++ -Wl,--stack,8388608)
  # UTF-8 file names on Windows 7/8 too (hostlib/host_win_utf8.c, 24.12): these C runtime functions of
  # the core and the libraries go through the wide ones
  target_sources(gens-fltk PRIVATE src/hostlib/host_win_utf8.c)
  foreach(f fopen freopen remove rename unlink stat _mkdir _rmdir _chdir _access)
    target_link_options(gens-fltk PRIVATE "-Wl,--wrap=${f}")
  endforeach()
elseif(APPLE)
  # macOS (25.12, docs/macos-build.md): the application bundle Gens64.app (Contents/MacOS/Gens64, the icon and
  # the shader presets in Contents/Resources); FLTK on Cocoa, SDL3 on CoreAudio / IOKit / GameController
  set(GENS_MACOS_ICON ${R}/src/fltk/macos/Gens64.icns)
  set_source_files_properties(${GENS_MACOS_ICON} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  add_executable(gens-fltk MACOSX_BUNDLE ${GENS_FLTK_SOURCES} ${GENS_MACOS_ICON})
  gens64_linux_options(gens-fltk)
  set_target_properties(gens-fltk PROPERTIES OUTPUT_NAME Gens64
    MACOSX_BUNDLE_INFO_PLIST ${R}/src/fltk/macos/Info.plist.in
    MACOSX_BUNDLE_SHORT_VERSION_STRING 2.31 MACOSX_BUNDLE_BUNDLE_VERSION 2.31)
  target_link_libraries(gens-fltk PRIVATE gens_core gens_lua gens_7z gens_zlib fltk::gl fltk::images fltk::fltk SDL3::SDL3-static
    Threads::Threads ${CMAKE_DL_LIBS} "-framework IOKit" "-framework CoreFoundation")
else()
  add_executable(gens-fltk ${GENS_FLTK_SOURCES})
  gens64_linux_options(gens-fltk)
  target_link_options(gens-fltk PRIVATE -Wl,--as-needed)	# no libGLU (fltk_video.cpp has gluUnProject)
  target_link_libraries(gens-fltk PRIVATE gens_core gens_lua gens_7z gens_zlib fltk::gl fltk::images fltk::fltk SDL3::SDL3-static Threads::Threads ${CMAKE_DL_LIBS})
endif()
target_include_directories(gens-fltk PRIVATE ${R}/src/fltk ${R}/src/hostlib
  ${PROJECT_SOURCE_DIR}/third_party/libchdr/include ${PROJECT_SOURCE_DIR}/third_party/libchdr/compat)
# netplay (fltk_netplay.cpp): the Mednafen protocol client (libmnp, LGPL) and mednafen-server (GPL) in a thread
set(MNP_ZLIB_TARGET gens_zlib)
add_subdirectory(${PROJECT_SOURCE_DIR}/libmnp ${CMAKE_BINARY_DIR}/libmnp EXCLUDE_FROM_ALL)
target_include_directories(mnp PRIVATE ${PROJECT_SOURCE_DIR}/third_party/zlib-1.1.3)
add_subdirectory(${PROJECT_SOURCE_DIR}/third_party/mednafen-server-0.5.2 ${CMAKE_BINARY_DIR}/mednafen_server EXCLUDE_FROM_ALL)
target_link_libraries(gens-fltk PRIVATE mnp mednafen_server_embed)
# the port of that server on the router: UPnP IGD (miniupnpc), NAT-PMP (libnatpmp); fltk_netplay_nat.cpp
include(${PROJECT_SOURCE_DIR}/third_party/miniupnpc-2.3.5/CMakeLists.gens64.cmake)
include(${PROJECT_SOURCE_DIR}/third_party/libnatpmp-20120821/CMakeLists.gens64.cmake)
target_link_libraries(gens-fltk PRIVATE gens_miniupnpc gens_natpmp)
# librashader: the C headers only (the library is loaded at run time, fltk_shaders.cpp)
set_source_files_properties(src/fltk/fltk_shaders.cpp PROPERTIES INCLUDE_DIRECTORIES "${PROJECT_SOURCE_DIR}/third_party/librashader-0.12.1/include")
# the tracers and the Lua of Gens.exe are built into gens-fltk through src/fltk/gens_*_win32.cpp (they include
# them with GENS64_FLTK: without the windows of Gens.exe); Lua 5.1 of dependencies/lua
file(GLOB gens_lua_c ${R}/dependencies/lua/src/*.c)
list(FILTER gens_lua_c EXCLUDE REGEX "/(lua|luac|print)\\.c$")
add_library(gens_lua STATIC ${gens_lua_c})
target_compile_options(gens_lua PRIVATE -O2 -w)
# the ZMBV video of fltk_record.cpp: zlib
set_source_files_properties(src/fltk/fltk_record.cpp PROPERTIES INCLUDE_DIRECTORIES "${PROJECT_SOURCE_DIR}/third_party/zlib-1.1.3")
set_source_files_properties(src/hostlib/host_archives.cpp PROPERTIES INCLUDE_DIRECTORIES "${SDK7Z};${PROJECT_SOURCE_DIR}/third_party/zlib-1.1.3" COMPILE_DEFINITIONS _7ZIP_ST)
set_target_properties(gens-fltk PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
# the slang shader presets (shaders/, a subset of libretro/slang-shaders) beside the program (macOS: in the
# bundle's Resources)
if(APPLE)
  add_custom_command(TARGET gens-fltk POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/shaders $<TARGET_BUNDLE_CONTENT_DIR:gens-fltk>/Resources/shaders)
else()
  add_custom_command(TARGET gens-fltk POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/shaders ${PROJECT_BINARY_DIR}/shaders)
endif()
# FLTK's sources: C++ of today, without the force-included compatibility header of the old code
set_source_files_properties(${GENS_DARK_BOXES} src/fltk/fltk_theme.cpp src/fltk/fltk_sound.cpp PROPERTIES COMPILE_OPTIONS "-std=gnu++17")
