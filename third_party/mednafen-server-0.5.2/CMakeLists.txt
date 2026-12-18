# gens64: mednafen-server 0.5.2 (GPL-2.0-or-later, see COPYING) as a library run inside the emulator
# (GENS64_EMBED: mednafen_server_run in src/gens64_embed.h). See README.gens64.md.
enable_language(CXX)
add_library(mednafen_server_embed STATIC
	src/mednafen-server.cpp src/md5.cpp src/time64.cpp src/errno_holder.cpp)
target_include_directories(mednafen_server_embed PUBLIC src)
target_compile_definitions(mednafen_server_embed PRIVATE GENS64_EMBED VERSION="0.5.2")
target_compile_options(mednafen_server_embed PRIVATE -w)
if(WIN32)
	target_link_libraries(mednafen_server_embed PUBLIC ws2_32)
else()
	target_compile_definitions(mednafen_server_embed PRIVATE HAVE_CLOCK_GETTIME=1 HAVE_NANOSLEEP=1)
endif()
