# Third-party notices

xkl-ws is under the MIT License (see `LICENSE`). It contains or uses the work below.

## In this repository

| What | Licence and copyright |
|---|---|
| `legacy/`: the analysis code of [xkl](https://github.com/lucadn/xkl) | MIT, Copyright (c) 2026 lucadn. Who wrote which part is set out in [`legacy/xkl/PROVENANCE.md`](legacy/xkl/PROVENANCE.md). |
| `tests/fixtures/waves/heavens.wav`, `tests/fixtures/waves/heavens_standard.wav`, `tests/fixtures/klatt/prosyn.wav` | Test waveforms from the xkl project. `prosyn.wav` is a copy of `src/xkl_linux/syn/prosyn.wav`; `heavens.wav` is a copy of `src/xkl_linux/WAVEFORMS/heavens.wav`, and `heavens_standard.wav` holds its samples in a standard WAV file. |

## Libraries the program is linked against

None of their source is in this repository. A packaged build that carries any of them must also carry
the full licence and notice files of the exact versions it was built with, including those of the
libraries they bring in themselves. That set differs by platform and by how each library was built.

| Library | Used for | Licence |
|---|---|---|
| [Drogon](https://github.com/drogonframework/drogon) | HTTP server | MIT |
| [Trantor](https://github.com/an-tao/trantor) (part of Drogon) | networking | BSD-3-Clause |
| [Apache Arrow](https://github.com/apache/arrow) | the analysis wire format | Apache-2.0, with a `NOTICE` file that must be passed on |
| [JsonCpp](https://github.com/open-source-parsers/jsoncpp) | JSON | MIT or public domain |
| [yaml-cpp](https://github.com/jbeder/yaml-cpp) | configuration | MIT |
| [libcurl](https://curl.se/) | S3 requests | curl license |
| [OpenSSL 3](https://www.openssl.org/) | digests and request signing | Apache-2.0 |
| [SoX Resampler library (libsoxr)](https://sourceforge.net/projects/soxr/) | sample-rate conversion | LGPL-2.1-or-later |

### libsoxr and the LGPL

libsoxr is used unmodified. A packaged build that includes it must include the LGPL-2.1 text, say that
the library is used, and provide the exact source of that version itself: beside the package, from the
same download place, or through a written offer valid for three years. A link to the upstream project
alone is not enough. Whether it is linked
dynamically or statically, the user must be able to rebuild xkl-ws with a different libsoxr: this
repository's complete source and `CMakeLists.txt` are what make that possible.

### Ubuntu's Drogon

Ubuntu builds Drogon with database client libraries (PostgreSQL, MariaDB, SQLite, hiredis) that xkl-ws
does not use. A build linked against it loads them anyway, so a package that bundles them must carry
their licences too. Building Drogon without database support avoids this.
