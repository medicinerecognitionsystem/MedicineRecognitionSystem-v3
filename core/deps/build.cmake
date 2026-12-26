# Downloads, checks and builds everything the core needs, for one platform.
#
#   cmake -DPLATFORM=windows-x64 -P deps/build.cmake
#   cmake -DPLATFORM=android-arm64-v8a -DANDROID_NDK=<ndk> -P deps/build.cmake
#   cmake -DPLATFORM=android-x86_64    -DANDROID_NDK=<ndk> -P deps/build.cmake
#   cmake -DPLATFORM=ios-arm64 -P deps/build.cmake             on a Mac; never tried
#   cmake -DPLATFORM=ios-simulator-arm64 -P deps/build.cmake   the same, or -x86_64
#
# Everything stays in deps/downloads, deps/src and deps/<platform>, and models/.
# Nothing is installed on the computer. Running it again only does what is missing.
cmake_minimum_required(VERSION 3.22)

if(NOT PLATFORM MATCHES "^(windows-x64|android-(arm64-v8a|x86_64)|ios-(arm64|simulator-(arm64|x86_64)))$")
  message(FATAL_ERROR "Give -DPLATFORM=windows-x64, android-arm64-v8a, android-x86_64, ios-arm64, "
    "ios-simulator-arm64 or ios-simulator-x86_64")
endif()
if(PLATFORM MATCHES "^ios-" AND NOT CMAKE_HOST_APPLE)
  message(FATAL_ERROR "The libraries for iOS can only be built on a Mac with Xcode")
endif()

set(HERE "${CMAKE_CURRENT_LIST_DIR}")
set(DOWNLOADS "${HERE}/downloads")
set(SOURCES "${HERE}/src")
set(PREFIX "${HERE}/${PLATFORM}")
set(WORK "${PREFIX}/build")

# checksum: SHA256, or SHA512 where only that one is published.
function(fetch name url checksum)
  set(file "${DOWNLOADS}/${name}")
  string(LENGTH "${checksum}" length)
  if(length EQUAL 128)
    set(kind SHA512)
  else()
    set(kind SHA256)
  endif()
  if(EXISTS "${file}")
    file(${kind} "${file}" found)
    if(found STREQUAL checksum)
      return()
    endif()
  endif()
  message(STATUS "Downloading ${name}")
  file(DOWNLOAD "${url}" "${file}" EXPECTED_HASH ${kind}=${checksum} STATUS status TLS_VERIFY ON)
  list(GET status 0 code)
  if(code)
    file(REMOVE "${file}")
    message(FATAL_ERROR "${name}: ${status}")
  endif()
endfunction()

function(unpack archive)
  if(NOT EXISTS "${SOURCES}/${archive}.done")
    message(STATUS "Unpacking ${archive}")
    file(ARCHIVE_EXTRACT INPUT "${DOWNLOADS}/${archive}" DESTINATION "${SOURCES}" ${ARGN})
    file(TOUCH "${SOURCES}/${archive}.done")
  endif()
endfunction()

function(run)
  execute_process(COMMAND ${ARGV} COMMAND_ERROR_IS_FATAL ANY)
endfunction()

# --- Downloads --------------------------------------------------------------

# OpenCV 5.1.0. The source package of the very wheel v2 uses.
set(OPENCV_DIR "opencv_python_headless-5.1.0.95/opencv")
fetch(opencv-python-headless-5.1.0.95.tar.gz
  https://files.pythonhosted.org/packages/6b/51/33b8c7255f3bdd920d6238aa478faf1e2136d5a51f17d826c13902ca7195/opencv_python_headless-5.1.0.95.tar.gz
  9002add14b121b9a0d64dcaff48e5cac69a7987efcf2847f7db075c2d3b9633b)
fetch(pcre2-10.47.tar.gz
  https://github.com/PCRE2Project/pcre2/releases/download/pcre2-10.47/pcre2-10.47.tar.gz
  c08ae2388ef333e8403e670ad70c0a11f1eed021fd88308d7e02f596fcd9dc16)
fetch(utf8proc-2.11.3.tar.gz
  https://github.com/JuliaStrings/utf8proc/releases/download/v2.11.3/utf8proc-2.11.3.tar.gz
  415189fd2c85cd6ee5ff26af500fa387de9ada1e3e316e93f7338551481d557d)
fetch(json-3.12.0.hpp
  https://github.com/nlohmann/json/releases/download/v3.12.0/json.hpp
  aaf127c04cb31c406e5b04a63f1ae89369fccde6d8fa7cdda1ed4f32dfc5de63)
if(PLATFORM STREQUAL "windows-x64")
  # Intel's IPP for OpenCV, at the commit that OpenCV 5.1.0 names.
  fetch(ippicv_2026.1.0_win_intel64_20260922_general.zip
    https://raw.githubusercontent.com/opencv/opencv_3rdparty/4fe81acdb1688d5f2a3fa6f34b1c28793e706f0b/ippicv/ippicv_2026.1.0_win_intel64_20260922_general.zip
    b3821238b07bd25f33cba7c2756557a90bb7f20584c406003881a480b7a31be4)
  set(ORT onnxruntime-win-x64-1.32.0.zip)
  fetch(${ORT} https://github.com/microsoft/onnxruntime/releases/download/v1.32.0/${ORT}
    aaa1d04fcf86bd31e84b90bc0cbde80e632bd0720dcc5d8ba05c4fe45c09d127)
elseif(PLATFORM MATCHES "^ios-")
  # Microsoft's NuGet package holds its iOS build too (184 MB with all the others).
  # CocoaPods stops at 1.30.0. The checksum is the one that nuget.org publishes.
  set(ORT microsoft.ml.onnxruntime.1.32.0.nupkg)
  fetch(${ORT} https://api.nuget.org/v3-flatcontainer/microsoft.ml.onnxruntime/1.32.0/${ORT}
    7e3d8ff6ce68dace4cbf0c1d0e2085e1faf05d425e77580b875c1bd22802527a276ebbdfa07326005b5a8fd6ad8186c17e5710b44dc543acc6bffb3be45404b1)
else()
  set(ORT onnxruntime-android-1.32.0.aar)
  fetch(${ORT} https://repo1.maven.org/maven2/com/microsoft/onnxruntime/onnxruntime-android/1.32.0/${ORT}
    8e8dbb412ed4939675a157702f0c1e3621b436a645af7f7244536ac20bfad628)
endif()

# The models, with the addresses and checksums in rapidocr 3.10.1's default_models.yaml.
set(MODEL_URL https://www.modelscope.cn/models/RapidAI/RapidOCR/resolve/v3.10.0/onnx)
# The smaller one is for "A mix of models" in README.md. The phone apps need it. On Windows
# only tools/compare/mixed.py does, and gets it with -DTINY_MODEL=ON.
if(NOT DEFINED TINY_MODEL AND PLATFORM MATCHES "^(android|ios)-")
  set(TINY_MODEL ON)
endif()
if(TINY_MODEL)
  set(TINY
    "PP-OCRv6/rec/PP-OCRv6_rec_tiny.onnx|e16e242de5937ad92609223f19bc2aff3727ee40b095f996907c24749bad251b")
endif()
foreach(model IN ITEMS ${TINY}
    "PP-OCRv6/det/PP-OCRv6_det_small.onnx|090f04abcd9d9a7498bc4ebf677e4cb9bdce1fe4197ddb7e529f1ef44e1ff94f"
    "PP-OCRv6/rec/PP-OCRv6_rec_small.onnx|6f327246b50388f3c176ae304bd95767ea6dc0c9ae92153ef8cbe210b3c14884"
    "PP-OCRv4/cls/ch_ppocr_mobile_v2.0_cls_mobile.onnx|e47acedf663230f8863ff1ab0e64dd2d82b838fceb5957146dab185a89d6215c")
  string(REPLACE "|" ";" model "${model}")
  list(GET model 0 path)
  list(GET model 1 sha256)
  get_filename_component(name "${path}" NAME)
  fetch(../../models/${name} ${MODEL_URL}/${path} ${sha256})
endforeach()

# --- Unpacking --------------------------------------------------------------

unpack(opencv-python-headless-5.1.0.95.tar.gz PATTERNS
  "${OPENCV_DIR}/CMakeLists.txt" "${OPENCV_DIR}/LICENSE" "${OPENCV_DIR}/COPYRIGHT"
  "${OPENCV_DIR}/3rdparty/*" "${OPENCV_DIR}/cmake/*" "${OPENCV_DIR}/hal/*"
  "${OPENCV_DIR}/include/*" "${OPENCV_DIR}/platforms/*"
  "${OPENCV_DIR}/modules/core/*" "${OPENCV_DIR}/modules/imgproc/*" "${OPENCV_DIR}/modules/flann/*"
  "${OPENCV_DIR}/modules/imgcodecs/*" "${OPENCV_DIR}/modules/geometry/*"
  "${OPENCV_DIR}/doc/CMakeLists.txt" "${OPENCV_DIR}/docs_sphinx/CMakeLists.txt" "${OPENCV_DIR}/apps/CMakeLists.txt")
unpack(pcre2-10.47.tar.gz)
unpack(utf8proc-2.11.3.tar.gz)

if(NOT EXISTS "${PREFIX}/onnxruntime/include/onnxruntime_cxx_api.h")
  set(temporary "${WORK}/onnxruntime")
  if(PLATFORM STREQUAL "windows-x64")
    set(wanted "*/include/*" "*/lib/onnxruntime.*" "*/LICENSE" "*/ThirdPartyNotices.txt")
  elseif(PLATFORM MATCHES "^ios-")
    set(wanted "build/native/include/*" "runtimes/ios/*" "LICENSE" "ThirdPartyNotices.txt")
  else()
    set(wanted "headers/*" "jni/*")
  endif()
  file(ARCHIVE_EXTRACT INPUT "${DOWNLOADS}/${ORT}" DESTINATION "${temporary}" PATTERNS ${wanted})
  if(PLATFORM STREQUAL "windows-x64")
    set(temporary "${temporary}/onnxruntime-win-x64-1.32.0")
    file(COPY "${temporary}/include" "${temporary}/LICENSE" "${temporary}/ThirdPartyNotices.txt"
      DESTINATION "${PREFIX}/onnxruntime")
    file(COPY "${temporary}/lib/onnxruntime.dll" "${temporary}/lib/onnxruntime.lib"
      DESTINATION "${PREFIX}/onnxruntime/lib")
  elseif(PLATFORM MATCHES "^ios-")
    file(ARCHIVE_EXTRACT INPUT "${temporary}/runtimes/ios/native/onnxruntime.xcframework.zip"
      DESTINATION "${PREFIX}/onnxruntime")
    # The static library is inside a framework. The core looks for a plain one.
    if(PLATFORM STREQUAL "ios-arm64")
      set(inside "onnxruntime.xcframework/ios-arm64/onnxruntime.framework/onnxruntime")
    else()
      set(inside "onnxruntime.xcframework/ios-arm64_x86_64-simulator/onnxruntime.framework/onnxruntime")
    endif()
    if(NOT EXISTS "${PREFIX}/onnxruntime/${inside}")
      message(FATAL_ERROR "Not where it was expected: ${PREFIX}/onnxruntime/${inside}")
    endif()
    file(MAKE_DIRECTORY "${PREFIX}/onnxruntime/lib")
    file(CREATE_LINK "../${inside}" "${PREFIX}/onnxruntime/lib/libonnxruntime.a" SYMBOLIC)
    file(COPY "${temporary}/LICENSE" "${temporary}/ThirdPartyNotices.txt" DESTINATION "${PREFIX}/onnxruntime")
    # Last, because it marks this part as done.
    file(COPY "${temporary}/build/native/include" DESTINATION "${PREFIX}/onnxruntime")
  else()
    string(REPLACE "android-" "" abi "${PLATFORM}")
    file(COPY "${temporary}/headers/" DESTINATION "${PREFIX}/onnxruntime/include")
    file(COPY "${temporary}/jni/${abi}/libonnxruntime.so" DESTINATION "${PREFIX}/onnxruntime/lib")
  endif()
  file(REMOVE_RECURSE "${WORK}/onnxruntime")
endif()

file(MAKE_DIRECTORY "${PREFIX}/include/nlohmann")
file(COPY_FILE "${DOWNLOADS}/json-3.12.0.hpp" "${PREFIX}/include/nlohmann/json.hpp" ONLY_IF_DIFFERENT)

# --- Building ---------------------------------------------------------------

if(PLATFORM STREQUAL "windows-x64")
  set(TOOLS -A x64)
  # OpenCV's geometry module uses M_PI, which Microsoft's headers hide without this.
  set(ENV{CL} "/D_USE_MATH_DEFINES")
elseif(PLATFORM MATCHES "^ios-")
  string(REGEX REPLACE "^ios-(simulator-)?" "" arch "${PLATFORM}")
  if(PLATFORM MATCHES "simulator")
    set(sdk iphonesimulator)
  else()
    set(sdk iphoneos)
  endif()
  # The same as in swetsandhya/ios/build-core.sh.
  set(TOOLS -G "Unix Makefiles" -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_SYSTEM_PROCESSOR=${arch}
    -DCMAKE_OSX_SYSROOT=${sdk} -DCMAKE_OSX_ARCHITECTURES=${arch} -DCMAKE_OSX_DEPLOYMENT_TARGET=17.0)
  # Without a number, make would start everything at once.
  cmake_host_system_information(RESULT JOBS QUERY NUMBER_OF_LOGICAL_CORES)
else()
  if(NOT ANDROID_NDK)
    message(FATAL_ERROR "Give -DANDROID_NDK=<folder of the NDK>")
  endif()
  string(REPLACE "android-" "" abi "${PLATFORM}")
  set(TOOLS -G Ninja
    -DCMAKE_TOOLCHAIN_FILE=${ANDROID_NDK}/build/cmake/android.toolchain.cmake
    -DANDROID_ABI=${abi} -DANDROID_PLATFORM=android-28 -DANDROID_STL=c++_static)
  if(NINJA)
    list(APPEND TOOLS -DCMAKE_MAKE_PROGRAM=${NINJA})
  endif()
endif()
list(APPEND TOOLS -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF "-DCMAKE_INSTALL_PREFIX=${PREFIX}"
  -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DCMAKE_POLICY_VERSION_MINIMUM=3.5)

function(build name source)
  if(EXISTS "${PREFIX}/${name}.done")
    return()
  endif()
  message(STATUS "Building ${name}")
  run(${CMAKE_COMMAND} -S "${SOURCES}/${source}" -B "${WORK}/${name}" ${TOOLS} ${ARGN})
  run(${CMAKE_COMMAND} --build "${WORK}/${name}" --config Release --parallel ${JOBS})
  run(${CMAKE_COMMAND} --install "${WORK}/${name}" --config Release)
  file(TOUCH "${PREFIX}/${name}.done")
endfunction()

# No JIT: iOS does not allow it, and the patterns are quick enough without.
build(pcre2 pcre2-10.47 -DPCRE2_BUILD_TESTS=OFF -DPCRE2_BUILD_PCRE2GREP=OFF -DPCRE2_SUPPORT_JIT=OFF
  -DPCRE2_BUILD_PCRE2_16=OFF -DPCRE2_BUILD_PCRE2_32=OFF -DPCRE2_STATIC_RUNTIME=OFF)
build(utf8proc utf8proc-2.11.3 -DUTF8PROC_ENABLE_TESTING=OFF)

# Only the four modules the core uses. Intel's IPP stays on for Windows, because
# v2's wheel has it and it changes some pixels by one.
set(OPENCV_OPTIONS
  -DBUILD_LIST=core,imgproc,imgcodecs,geometry
  -DBUILD_TESTS=OFF -DBUILD_PERF_TESTS=OFF -DBUILD_DOCS=OFF -DBUILD_EXAMPLES=OFF -DBUILD_opencv_apps=OFF
  -DBUILD_JAVA=OFF -DBUILD_ANDROID_PROJECTS=OFF -DBUILD_ANDROID_EXAMPLES=OFF
  -DBUILD_KOTLIN_EXTENSIONS=OFF -DBUILD_WITH_STATIC_CRT=OFF
  -DWITH_OPENCL=OFF -DWITH_DIRECTX=OFF -DWITH_DIRECTML=OFF -DWITH_ITT=OFF -DWITH_PROTOBUF=OFF
  -DWITH_FLATBUFFERS=OFF -DWITH_LAPACK=OFF -DWITH_EIGEN=OFF -DWITH_VA=OFF -DWITH_HARFBUZZ=OFF
  -DOPENCV_PYTHON_SKIP_DETECTION=ON -DWITH_OPENEXR=OFF -DWITH_OPENJPEG=OFF -DWITH_JASPER=OFF -DWITH_AVIF=OFF)
if(PLATFORM STREQUAL "windows-x64")
  # Without an assembler, as the wheel: CMake would take any GCC in the PATH for
  # it, and then treat the whole build as one for GCC.
  list(APPEND OPENCV_OPTIONS -DCMAKE_ASM_COMPILER= -DWITH_IPP=ON -DBUILD_IPP_IW=ON "-DOPENCV_IPPICV_URL=file:///${DOWNLOADS}/")
else()
  # The same plain code path on all, rather than one that rounds differently.
  list(APPEND OPENCV_OPTIONS -DWITH_IPP=OFF -DWITH_KLEIDICV=OFF -DWITH_CAROTENE=OFF)
endif()
build(opencv ${OPENCV_DIR} ${OPENCV_OPTIONS})

# Half a gigabyte or more that nothing needs any longer.
file(REMOVE_RECURSE "${WORK}")
message(STATUS "Ready: ${PREFIX}")
