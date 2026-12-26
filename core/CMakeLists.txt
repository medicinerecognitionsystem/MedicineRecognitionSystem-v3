cmake_minimum_required(VERSION 3.22)
project(medrec_core VERSION 3.0.0 LANGUAGES C CXX)

# Where deps/build.cmake put the libraries.
if(NOT MEDREC_DEPS)
  if(ANDROID)
    set(MEDREC_DEPS "${CMAKE_CURRENT_SOURCE_DIR}/deps/android-${ANDROID_ABI}")
  else()
    set(MEDREC_DEPS "${CMAKE_CURRENT_SOURCE_DIR}/deps/windows-x64")
  endif()
endif()
if(NOT EXISTS "${MEDREC_DEPS}/opencv.done")
  message(FATAL_ERROR "Run deps/build.cmake for this platform first; see README.md")
endif()

option(MEDREC_SHARED "Also build the C interface as a shared library" ON)
if(PROJECT_IS_TOP_LEVEL AND NOT ANDROID)
  option(MEDREC_TOOLS "Build the command-line tool and the tests" ON)
else()
  option(MEDREC_TOOLS "Build the command-line tool and the tests" OFF)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

find_package(Threads REQUIRED)
set(OpenCV_STATIC ON)
# The Android toolchain otherwise looks only inside the NDK.
find_package(OpenCV REQUIRED COMPONENTS core imgproc imgcodecs geometry
  PATHS "${MEDREC_DEPS}" "${MEDREC_DEPS}/sdk/native/jni" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)

function(find_dependency_library variable)
  find_library(${variable} NAMES ${ARGN} PATHS "${MEDREC_DEPS}/lib" "${MEDREC_DEPS}/onnxruntime/lib"
    NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH REQUIRED)
endfunction()
find_dependency_library(PCRE2_LIBRARY pcre2-8-static pcre2-8)
find_dependency_library(UTF8PROC_LIBRARY utf8proc_static utf8proc)
find_dependency_library(ONNXRUNTIME_LIBRARY onnxruntime)

add_library(medrec_core STATIC
  src/c_api.cpp src/core.cpp src/label_text.cpp src/label_words.cpp src/labels.cpp src/levenshtein.c
  src/matcher.cpp src/ocr.cpp src/text.cpp third_party/clipper/clipper.cpp)
target_include_directories(medrec_core PUBLIC include
  PRIVATE src third_party/clipper "${MEDREC_DEPS}/include" "${MEDREC_DEPS}/onnxruntime/include"
  ${OpenCV_INCLUDE_DIRS})
target_compile_definitions(medrec_core PRIVATE PCRE2_STATIC UTF8PROC_STATIC)
target_link_libraries(medrec_core PRIVATE ${OpenCV_LIBS} "${PCRE2_LIBRARY}" "${UTF8PROC_LIBRARY}"
  "${ONNXRUNTIME_LIBRARY}" Threads::Threads)
if(MSVC)
  target_compile_options(medrec_core PRIVATE /utf-8 /W4 /MP)
  target_compile_definitions(medrec_core PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS
    _SILENCE_CXX17_U8PATH_DEPRECATION_WARNING)
  set_source_files_properties(third_party/clipper/clipper.cpp PROPERTIES COMPILE_OPTIONS /w)
else()
  # No fused multiply-add: it rounds differently from the Python version.
  target_compile_options(medrec_core PRIVATE -Wall -Wextra -ffp-contract=off -fvisibility=hidden)
  set_source_files_properties(third_party/clipper/clipper.cpp PROPERTIES COMPILE_OPTIONS -w)
endif()

if(MEDREC_SHARED)
  add_library(medrec SHARED src/c_api.cpp)
  target_compile_definitions(medrec PUBLIC MEDREC_SHARED PRIVATE MEDREC_BUILDING)
  target_include_directories(medrec PUBLIC include)
  target_link_libraries(medrec PRIVATE medrec_core)
  if(NOT MSVC)
    target_compile_options(medrec PRIVATE -fvisibility=hidden)
  endif()
  if(ANDROID)
    target_link_options(medrec PRIVATE -Wl,--gc-sections -Wl,--exclude-libs,ALL -Wl,-z,max-page-size=16384)
  endif()
endif()

if(MEDREC_TOOLS)
  add_executable(medrec_tool tools/medrec_tool.cpp)
  add_executable(medrec_tests tests/main.cpp tests/test_text.cpp tests/test_matcher.cpp
    tests/test_label_text.cpp tests/test_labels.cpp tests/test_core.cpp)
  foreach(program IN ITEMS medrec_tool medrec_tests)
    target_include_directories(${program} PRIVATE src "${MEDREC_DEPS}/include" ${OpenCV_INCLUDE_DIRS})
    target_link_libraries(${program} PRIVATE medrec_core ${OpenCV_LIBS})
    if(MSVC)
      target_compile_options(${program} PRIVATE /utf-8 /W4)
      target_compile_definitions(${program} PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)
    endif()
    if(WIN32)
      add_custom_command(TARGET ${program} POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${MEDREC_DEPS}/onnxruntime/lib/onnxruntime.dll" "$<TARGET_FILE_DIR:${program}>")
    endif()
  endforeach()
  target_compile_definitions(medrec_tests PRIVATE MEDREC_ROOT="${CMAKE_CURRENT_SOURCE_DIR}")
  enable_testing()
  add_test(NAME medrec_tests COMMAND medrec_tests)
endif()
