# gens64: miniupnpc as a static library for gens-fltk (netplay: opening the server's port on the router
# by UPnP IGD). The sources of the library from upstream, without its tests and tools.
set(_MU ${CMAKE_CURRENT_LIST_DIR})
file(STRINGS ${_MU}/VERSION _MU_VERSION)
set(PROJECT_VERSION ${_MU_VERSION})
set(_MU_GEN ${CMAKE_BINARY_DIR}/miniupnpc_gen)
configure_file(${_MU}/miniupnpcstrings.h.cmake ${_MU_GEN}/miniupnpcstrings.h)
set(_MU_SRC igd_desc_parse miniupnpc minixml minisoap minissdpc miniwget upnpcommands upnpdev upnpreplyparse
    upnperrors connecthostport portlistingparse receivedata addr_is_reserved)
list(TRANSFORM _MU_SRC PREPEND ${_MU}/src/)
list(TRANSFORM _MU_SRC APPEND .c)
add_library(gens_miniupnpc STATIC EXCLUDE_FROM_ALL ${_MU_SRC})
target_include_directories(gens_miniupnpc PUBLIC ${_MU}/include PRIVATE ${_MU}/src ${_MU_GEN})
target_compile_definitions(gens_miniupnpc PUBLIC MINIUPNP_STATICLIB)
target_compile_options(gens_miniupnpc PRIVATE -O2 -w)
if (WIN32)
  target_compile_definitions(gens_miniupnpc PRIVATE _WIN32_WINNT=0x0501 _CRT_SECURE_NO_WARNINGS _WINSOCK_DEPRECATED_NO_WARNINGS)
  target_link_libraries(gens_miniupnpc PUBLIC ws2_32 iphlpapi)
else()
  target_compile_definitions(gens_miniupnpc PRIVATE MINIUPNPC_SET_SOCKET_TIMEOUT MINIUPNPC_GET_SRC_ADDR
                             _BSD_SOURCE _DEFAULT_SOURCE _XOPEN_SOURCE=600)
  if (APPLE)
    target_compile_definitions(gens_miniupnpc PRIVATE _DARWIN_C_SOURCE)	# gens64 (25.12): as upstream's CMakeLists
  endif()
endif()
set_target_properties(gens_miniupnpc PROPERTIES C_STANDARD 99)
