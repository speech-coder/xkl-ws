cmake_minimum_required(VERSION 3.16)
project(xkl-ws C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Ubuntu's libdrogon-dev is built with postgres/sqlite3/mysql/brotli/hiredis
# client support linked into libdrogon.so itself, so those dev packages are
# required for linking even though this project doesn't use any of them.
#
# Ubuntu's bundled FindMySQL.cmake (shipped inside libdrogon-dev) only
# searches for library names mysqlclient_r/mariadbclient/mariadb in
# non-standard paths, so it fails to find the actually-installed
# libmysqlclient.so. Pre-seed the cache vars it looks for so it short-circuits
# instead of re-searching.
set(MYSQL_LIBRARIES /usr/lib/x86_64-linux-gnu/libmysqlclient.so CACHE FILEPATH "" FORCE)
set(MYSQL_INCLUDE_DIRS /usr/include/mysql CACHE PATH "" FORCE)

find_package(Drogon CONFIG REQUIRED)
find_package(yaml-cpp REQUIRED)
find_package(CURL REQUIRED)
find_package(OpenSSL REQUIRED)

# ---------------------------------------------------------------------------
# libxkl-core: the original xkl analysis numerics, minimally modified.
#
# Deliberately excluded (see docs/xkl-ws-implementation.md §3):
#   lspecto/lsp.c       driver + Motif-era globals (88 mutable globals)
#   lspecto/lspgrid.c   X11 plotting
#   lspecto/lspscrip.c  PostScript/script output
#   common/wavaudio.c   /dev/audio device I/O (superseded by browser capture, C2)
#   common/getargs.c    CLI argument parsing
#   syn/                KLSYN93 synthesiser - deferred, and 432 more globals
#
# -std=gnu89 matches the original build (legacy/../Makefile.vars). Unlike the
# full legacy build this subset does NOT need -fcommon: it only references the
# analysis config globals, which src/core/xkl_core_config.c defines once.
#
# NOT YET REENTRANT - see xkl_core_config.c. Do not call concurrently.
# ---------------------------------------------------------------------------
add_library(xkl-core STATIC
    legacy/common/spectrum.c
    legacy/common/wavio.c
    legacy/common/wavdata.c
    legacy/lspecto/lspdft.c
    legacy/lspecto/lspfbank.c
    legacy/lspecto/lspformant.c
    legacy/lspecto/lspgetf0.c
    legacy/lspecto/lspspec.c
    legacy/xkl/xklspec_analysis.c
    src/core/xkl_core_config.c
)
target_include_directories(xkl-core PUBLIC legacy/common legacy/lspecto legacy/xkl src/core)
target_compile_options(xkl-core PRIVATE
    -std=gnu89
    -Wno-unused-result
    -Wno-stringop-overflow
)
target_link_libraries(xkl-core PUBLIC m)

add_executable(xkl-ws
    src/main.cpp
    src/controllers/HealthController.cpp
    src/controllers/WaveformStateController.cpp
    src/s3/S3Client.cpp
    src/docvalidate/DocCheck.cpp
)

target_link_libraries(xkl-ws PRIVATE
    Drogon::Drogon
    yaml-cpp
    CURL::libcurl
    OpenSSL::SSL
    OpenSSL::Crypto
)

# Characterization harness: captures raw legacy analysis output so the global
# refactor can be shown to change nothing. See tests/characterize.c.
add_executable(characterize tests/characterize.c)
target_link_libraries(characterize PRIVATE xkl-core)
target_compile_options(characterize PRIVATE -std=gnu89 -Wno-unused-result)

# Tree equivalence: the xkl analysis functions against their lspecto
# counterparts, same inputs in, outputs compared value by value. This is what
# keeps "the port preserves the legacy numerics" a tested fact rather than a
# claim, and it must keep passing as XSPECTRO grows.
add_executable(xkl_vs_lspecto
    tests/xkl-vs-lspecto.c
    legacy/xkl/xklspec_analysis.c
    legacy/lspecto/lspfbank.c
    legacy/lspecto/lspgetf0.c
    legacy/common/spectrum.c
    src/core/xkl_core_config.c
)
target_include_directories(xkl_vs_lspecto PRIVATE legacy/xkl legacy/common)
target_compile_options(xkl_vs_lspecto PRIVATE -std=gnu89 -Wno-unused-result -Wno-comment)
# lspecto's makefbank keeps its name; the xkl one is renamed by a macro in
# xklspec_types.h, so both link. The harness #undefs it to reach both.
target_link_libraries(xkl_vs_lspecto PRIVATE m)

# Schema v2 example: one Arrow IPC stream per layer. Opt-in because it needs
# libarrow-dev, which the service itself does not link yet.
if(XKL_WS_BUILD_ARROW_EXAMPLE)
    find_package(Arrow REQUIRED)
    add_executable(arrow_v2_writer examples/arrow_v2_writer.cpp)
    target_link_libraries(arrow_v2_writer PRIVATE Arrow::arrow_shared)

    # End-to-end: real analysis from libxkl-core, emitted as schema v2.
    add_executable(analyze_to_arrow examples/analyze_to_arrow.cpp)
    target_link_libraries(analyze_to_arrow PRIVATE xkl-core Arrow::arrow_shared)
endif()

if(XKL_WS_BUILD_S3_SMOKETEST)
    add_executable(s3_client_smoketest
        tools/s3_client_smoketest.cpp
        src/s3/S3Client.cpp
    )
    target_link_libraries(s3_client_smoketest PRIVATE CURL::libcurl OpenSSL::SSL OpenSSL::Crypto)
endif()
