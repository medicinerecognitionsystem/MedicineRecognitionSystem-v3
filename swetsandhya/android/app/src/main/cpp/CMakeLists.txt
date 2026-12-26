# The core of v3 with the functions Kotlin calls, as one library.
cmake_minimum_required(VERSION 3.22)
project(swetsandhya LANGUAGES C CXX)

set(MEDREC_SHARED OFF)
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../../../../../core" core)

add_library(swetsandhya SHARED jni.cpp)
set_target_properties(swetsandhya PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_compile_options(swetsandhya PRIVATE -Wall -Wextra -fvisibility=hidden)
target_link_libraries(swetsandhya PRIVATE medrec_core)
target_link_options(swetsandhya PRIVATE
  -Wl,--gc-sections -Wl,--exclude-libs,ALL -Wl,-z,max-page-size=16384)

# Microsoft's library is linked by its path, so Gradle would not pack it by itself.
add_custom_command(TARGET swetsandhya POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
  "${ONNXRUNTIME_LIBRARY}" "$<TARGET_FILE_DIR:swetsandhya>")
