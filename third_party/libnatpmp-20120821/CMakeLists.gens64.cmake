# gens64: libnatpmp as a static library for gens-fltk (netplay: opening the server's port on routers
# with NAT-PMP when UPnP is not there)
# VERSION renamed to VERSION.txt: on case-insensitive file systems (macOS) the file in this include
# directory replaced the C++ header <version>.
set(_NP ${CMAKE_CURRENT_LIST_DIR})
set(_NP_SRC ${_NP}/natpmp.c ${_NP}/getgateway.c)
if (WIN32)
  list(APPEND _NP_SRC ${_NP}/wingettimeofday.c)
endif()
add_library(gens_natpmp STATIC EXCLUDE_FROM_ALL ${_NP_SRC})
target_include_directories(gens_natpmp PUBLIC ${_NP})
target_compile_definitions(gens_natpmp PRIVATE ENABLE_STRNATPMPERR)
target_compile_options(gens_natpmp PRIVATE -O2 -w)
if (WIN32)
  target_compile_definitions(gens_natpmp PUBLIC NATPMP_STATICLIB)
  target_link_libraries(gens_natpmp PUBLIC ws2_32 iphlpapi)
else()
  target_compile_definitions(gens_natpmp PRIVATE _BSD_SOURCE _DEFAULT_SOURCE)
endif()
