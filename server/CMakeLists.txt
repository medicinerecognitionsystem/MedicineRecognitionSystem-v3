cmake_minimum_required(VERSION 3.24)
project(medrec_server VERSION 3.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# --- Work by others, at fixed versions ----------------------------------------

# Kept in deps, so that a new build does not download again.
function(download name url sha256)
  file(DOWNLOAD "${url}" "${CMAKE_CURRENT_SOURCE_DIR}/deps/${name}"
    EXPECTED_HASH SHA256=${sha256} TLS_VERIFY ON)
endfunction()

download(crow-1.3.5/crow_all.h
  https://github.com/CrowCpp/Crow/releases/download/v1.3.5/crow_all.h
  079b1b59cb7c906f5a1a386bf008cde4f5f21b34dc3d783a022bebd8b330f15e)
download(asio-1.40.0.tar.gz
  https://github.com/chriskohlhoff/asio/archive/refs/tags/asio-1-40-0.tar.gz
  804a4650416f63be74d429ce1ce72d39df9409ed8af4ab23346193561ff5bb97)
download(zlib-1.4.tar.gz
  https://github.com/madler/zlib/releases/download/v1.4/zlib-1.4.tar.gz
  02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584)
download(curl-8.24.0.tar.gz
  https://github.com/curl/curl/releases/download/curl-8_24_0/curl-8.24.0.tar.gz
  879678355aba249bff88332d297dae28c606dbd435720faa52d166c2abf15ef4)

include(FetchContent)
set(archives "${CMAKE_CURRENT_SOURCE_DIR}/deps")
FetchContent_Declare(asio URL "${archives}/asio-1.40.0.tar.gz")
FetchContent_Declare(zlib URL "${archives}/zlib-1.4.tar.gz" EXCLUDE_FROM_ALL OVERRIDE_FIND_PACKAGE)
FetchContent_Declare(curl URL "${archives}/curl-8.24.0.tar.gz" EXCLUDE_FROM_ALL)

set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)  # the options below count, although nobody typed them
set(ZLIB_BUILD_SHARED OFF)
set(ZLIB_BUILD_TESTING OFF)
set(ZLIB_INSTALL OFF)
FetchContent_MakeAvailable(asio zlib)
add_library(ZLIB::ZLIB ALIAS zlibstatic)

# Only the tests use it, to ask the server. A library of its own (libcurl.dll), because OpenCV in the core brings another zlib.
set(BUILD_SHARED_LIBS ON)
set(BUILD_CURL_EXE OFF)
set(BUILD_TESTING OFF)
set(BUILD_LIBCURL_DOCS OFF)
set(BUILD_MISC_DOCS OFF)
set(ENABLE_CURL_MANUAL OFF)
set(CURL_DISABLE_INSTALL ON)
set(CURL_ZLIB ON)
set(CURL_BROTLI OFF)
set(CURL_ZSTD OFF)
set(CURL_USE_LIBPSL OFF)
set(CURL_USE_LIBSSH2 OFF)
set(USE_NGHTTP2 OFF)
set(USE_LIBIDN2 OFF)
if(WIN32)
  set(CURL_USE_SCHANNEL ON)  # Windows' own TLS and certificates
endif()
FetchContent_MakeAvailable(curl)
unset(BUILD_SHARED_LIBS)

# --- The core -----------------------------------------------------------------

set(MEDREC_CORE "${CMAKE_CURRENT_SOURCE_DIR}/../core" CACHE PATH "The folder of v3's core")
set(MEDREC_SHARED OFF)
set(CMAKE_FIND_PACKAGE_TARGETS_GLOBAL ON)  # the core's OpenCV must be known here too
add_subdirectory("${MEDREC_CORE}" core)

# --- The server ---------------------------------------------------------------

find_package(Threads REQUIRED)
add_library(server_parts STATIC src/descriptions.cpp src/server.cpp src/uploads.cpp)
target_include_directories(server_parts PUBLIC src)
target_include_directories(server_parts SYSTEM PRIVATE "${archives}/crow-1.3.5" "${asio_SOURCE_DIR}/include")
target_compile_definitions(server_parts PRIVATE ASIO_STANDALONE CROW_DISABLE_STATIC_DIR)
target_link_libraries(server_parts PUBLIC medrec_core PRIVATE Threads::Threads)
if(WIN32)
  target_link_libraries(server_parts PRIVATE winsqlite3)  # part of Windows
else()
  find_package(SQLite3 REQUIRED)
  target_link_libraries(server_parts PRIVATE SQLite::SQLite3)
endif()

add_executable(medrec_server src/main.cpp)
target_link_libraries(medrec_server PRIVATE server_parts)

enable_testing()
add_executable(server_tests "${MEDREC_CORE}/tests/main.cpp" tests/test_descriptions.cpp
  tests/test_server.cpp tests/test_uploads.cpp)
target_include_directories(server_tests PRIVATE "${MEDREC_CORE}/tests")
target_include_directories(server_tests SYSTEM PRIVATE "${asio_SOURCE_DIR}/include")
target_compile_definitions(server_tests PRIVATE ASIO_STANDALONE CORE_FOLDER="${MEDREC_CORE}"
  PAGE_FOLDER="${CMAKE_CURRENT_SOURCE_DIR}/static")
target_link_libraries(server_tests PRIVATE server_parts CURL::libcurl)
add_test(NAME server_tests COMMAND server_tests)

find_program(NODE node)
if(NODE)
  add_test(NAME page_tests COMMAND "${NODE}" --test "${CMAKE_CURRENT_SOURCE_DIR}/tests/label.test.mjs")
endif()

foreach(target IN ITEMS server_parts medrec_server server_tests)
  if(MSVC)
    target_compile_options(${target} PRIVATE /utf-8 /W4 /bigobj /external:W0)
    target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra)
  endif()
endforeach()

if(WIN32)
  foreach(program IN ITEMS medrec_server server_tests)
    add_custom_command(TARGET ${program} POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${MEDREC_CORE}/deps/windows-x64/onnxruntime/lib/onnxruntime.dll" "$<TARGET_FILE_DIR:${program}>")
  endforeach()
  add_custom_command(TARGET server_tests POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "$<TARGET_FILE:libcurl_shared>" "$<TARGET_FILE_DIR:server_tests>")
endif()
