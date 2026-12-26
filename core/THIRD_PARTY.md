# Work by others in the core

| What | Version | Licence | How it is used |
|---|---|---|---|
| [RapidOCR](https://github.com/RapidAI/RapidOCR), Python package `rapidocr` (RapidAI; model steps by the PaddlePaddle Authors) | 3.10.1 | Apache-2.0 | `src/ocr.cpp` and `src/ocr.h` are a C++ rewrite of its reading steps, with only the options v2 uses |
| PP-OCRv6 small detection and recognition models (and the tiny recognition model, only in the phone apps), PP-OCR mobile v2.0 direction model (PaddlePaddle), as ONNX files from RapidOCR | v3.10.0 of RapidOCR's model collection | Apache-2.0 | Downloaded, unchanged |
| [Clipper](http://www.angusj.com) (Angus Johnson) | 6.4.2, the copy in pyclipper 1.4.0 | BSL-1.0 | `third_party/clipper`, unchanged |
| [OpenCV](https://opencv.org) | 5.1.0 | Apache-2.0 | Built from source: `core`, `imgproc`, `imgcodecs`, `geometry` and what they need |
| libjpeg-turbo, libpng, libtiff, libwebp, zlib, inside OpenCV | as in OpenCV 5.1.0 | BSD-style, libpng, libtiff, BSD, zlib | Reading picture files |
| Intel IPP, inside OpenCV | 2026.1.0 | Intel Simplified Software License | Windows only |
| [ONNX Runtime](https://onnxruntime.ai) (Microsoft) | 1.32.0 | MIT | Microsoft's own build, unchanged |
| [PCRE2](https://www.pcre.org) | 10.47 | BSD-3-Clause with an exception for binaries | Built from source |
| [utf8proc](https://juliastrings.github.io/utf8proc/) | 2.11.3 | MIT, and the Unicode licence for its data | Built from source |
| [JSON for Modern C++](https://json.nlohmann.me) (Niels Lohmann) | 3.12.0 | MIT | One header |

The edit distance in `src/levenshtein.c` and the name lists in `data` come from v2 of this project.

RapidOCR's own C++ project, [RapidOcrOnnx](https://github.com/RapidAI/RapidOcrOnnx) (Apache-2.0), was read at commit
`675e73f` and no code of it is used. It follows an older set of steps: white borders, lines read one at a time, no
second sorting of the boxes, no minimum score, and long lines squeezed for the direction model. Its results would not
be v2's.

Licence texts are in `third_party/licenses`, and OpenCV's and those of the libraries inside it in
`deps/src/opencv_python_headless-5.1.0.95/opencv` after `deps/build.cmake`. An app or server that is given to others
must carry these notices.
