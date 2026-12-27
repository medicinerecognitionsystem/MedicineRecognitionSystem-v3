# Work by others in the server

What the core uses is in [../core/THIRD_PARTY.md](../core/THIRD_PARTY.md); those notices belong to the server too.

| What | Version | Licence | How it is used |
|---|---|---|---|
| [Crow](https://crowcpp.org) (ipkn, CrowCpp) | 1.3.5 | BSD-3-Clause, with parts under ISC and MIT | The web server, unchanged: one header. Also its SHA-1, which recognises the same photo |
| [Asio](https://think-async.com/Asio/) (Christopher Kohlhoff) | 1.40.0 | BSL-1.0 | Sockets for Crow, and the threads for uploads |
| [libcurl](https://curl.se/libcurl/) (Daniel Stenberg and others) | 8.24.0 | curl licence (MIT-like) | Only in the tests, to ask the server. Built from source as `libcurl.dll` |
| [zlib](https://zlib.net) (Jean-loup Gailly, Mark Adler) | 1.4 | zlib | Inside libcurl |

[SQLite](https://sqlite.org) reads the descriptions. It is in the public domain, and the copy inside Windows is used.

CMake downloads the four above at these versions and checks each against a fixed SHA-256. The licence texts are in
`third_party/licenses`; those of the parts inside Crow are at the top of each part in `crow_all.h`.

The core's list includes two parts of the server whose licence texts are not among the core's:

| What | Version | Licence | Text |
|---|---|---|---|
| [JSON for Modern C++](https://json.nlohmann.me) (Niels Lohmann), in the core and the server | 3.12.0 | MIT | `third_party/licenses/nlohmann-json.txt` |
| [libwebp](https://chromium.googlesource.com/webm/libwebp) (Google), inside OpenCV | as in OpenCV 5.1.0 | BSD-3-Clause | `third_party/licenses/libwebp.txt` |

A server that is given to others needs these texts, the core's `third_party/licenses`, and from the core's
`deps/windows-x64`: `LICENSE` (OpenCV), `etc/licenses` (the libraries inside OpenCV) and
`onnxruntime/ThirdPartyNotices.txt`.

The page in `static` and its test come from v2 of this project, unchanged.
