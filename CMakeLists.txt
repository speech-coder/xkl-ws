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

find_package(Threads REQUIRED)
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
# The library ships the xkl analysis path ONLY. lspecto is gone from it: the
# golden test (tests/python/test_golden_motif_slices.py) showed the xkl path
# reproduces the Motif application exactly, which is what had been pinning
# lspecto into the build.
#
# What that removes: ~80 mutable globals across lspdft/lspfbank/lspformant/
# lspgetf0/lspspec, and with them the need for any analyzer to be serialized.
# What remains is reentrant - measured zero mutable globals in both
# xklspec_analysis.o and spectrum.o - so Drogon may run one XSPECTRO per
# request with no lock.
#
# lspecto has NOT been deleted from legacy/. It stays as reference material and
# is still compiled into the two test targets below, which is where comparing
# the trees belongs.
add_library(xkl-core STATIC
    legacy/common/spectrum.c
    legacy/common/wavio.c
    legacy/common/wavdata.c
    legacy/xkl/xklspec_analysis.c
)
target_include_directories(xkl-core PUBLIC legacy/common legacy/xkl)
target_compile_options(xkl-core PRIVATE
    -std=gnu89
    -Wno-unused-result
    -Wno-stringop-overflow
)
target_link_libraries(xkl-core PUBLIC m)

add_executable(xkl-ws
    src/main.cpp
    src/service/access_log.cpp
    src/controllers/HealthController.cpp
    src/controllers/AnalyzeController.cpp
    src/controllers/WaveformStateController.cpp
    src/s3/S3Client.cpp
    src/docvalidate/DocCheck.cpp
)

target_link_libraries(xkl-ws PRIVATE
    xkl-analysis
    xkl-io
    xkl-service
    xkl-cli
    Drogon::Drogon
    yaml-cpp
    CURL::libcurl
    OpenSSL::SSL
    OpenSSL::Crypto
)

# Characterization harness: captures raw legacy analysis output so the global
# refactor can be shown to change nothing. See tests/characterize.c.
# ---------------------------------------------------------------------------
# lspecto, as reference material rather than shipped code.
#
# NOT part of libxkl-core and never linked into the service. It exists so the
# two trees can be run against the same input and compared - which is what
# keeps "the port preserves the legacy numerics" a tested fact. It carries ~80
# mutable globals and is not reentrant; nothing that links it may be threaded.
#
# Keeping it available also means the existing numeric baseline stays valid:
# lspecto's output does not change just because the library stopped shipping
# it, so removing lspecto is not a numeric change and needs no re-capture.
# ---------------------------------------------------------------------------
add_library(xkl-lspecto-reference STATIC
    legacy/lspecto/lspdft.c
    legacy/lspecto/lspfbank.c
    legacy/lspecto/lspformant.c
    legacy/lspecto/lspgetf0.c
    legacy/lspecto/lspspec.c
    src/core/xkl_core_config.c
)
target_include_directories(xkl-lspecto-reference PUBLIC legacy/lspecto legacy/common src/core)
target_compile_options(xkl-lspecto-reference PRIVATE
    -std=gnu89 -Wno-unused-result -Wno-stringop-overflow)
# lspecto's getspec() calls pcode(), which lives in common/spectrum.c - shared
# by both trees and shipped in xkl-core. So the reference tree depends on the
# library rather than duplicating it; linking both gives one copy of common/.
target_link_libraries(xkl-lspecto-reference PUBLIC xkl-core m)

# ---------------------------------------------------------------------------
# xkl-io: decoding and, later, URI I/O. C++ over the legacy C, so that the
# service never handles a raw malloc or a NULL-plus-stderr error convention.
# ---------------------------------------------------------------------------
find_library(SOXR_LIB soxr REQUIRED)
add_library(xkl-io STATIC
    src/io/audio_decode.cpp
    src/io/digest.cpp
    src/io/resample.cpp
)
target_include_directories(xkl-io PUBLIC src/io)
target_link_libraries(xkl-io PUBLIC xkl-core OpenSSL::Crypto ${SOXR_LIB})

# Lets tests/python exercise every container format without linking C++.
add_executable(decode_probe tools/decode_probe.cpp)
target_link_libraries(decode_probe PRIVATE xkl-io)

# Concurrency regression for the resampler. Must be C++: every resample_probe
# run is a separate process, so the Python suite cannot exercise shared
# in-process state at all.
add_executable(work_pool_test tests/work-pool-test.cpp)
target_link_libraries(work_pool_test PRIVATE xkl-service)

add_executable(cli_test tests/cli-test.cpp)
target_link_libraries(cli_test PRIVATE xkl-cli)

add_executable(cache_test tests/cache-test.cpp)
target_link_libraries(cache_test PRIVATE xkl-analysis Threads::Threads)

add_executable(log_policy_test tests/log-policy-test.cpp)
target_link_libraries(log_policy_test PRIVATE xkl-service)

add_executable(resample_determinism tests/resample-determinism.cpp)
target_link_libraries(resample_determinism PRIVATE xkl-io Threads::Threads)

# Raw PCM in and out, so the resampler can be tested with nothing else in the
# path - a failure cannot be a decode problem in disguise.
add_executable(resample_probe tools/resample_probe.cpp)
target_link_libraries(resample_probe PRIVATE xkl-io)

# ---------------------------------------------------------------------------
# xkl-analysis: analyzers and the Arrow sink. The only layer that knows the
# wire format; analyzers below it emit frames and never see Arrow (section 2).
#
# This is where Arrow stops being an opt-in example dependency and becomes a
# build requirement for the service - libarrow-dev, an apt package (C12).
# ---------------------------------------------------------------------------
find_package(Arrow REQUIRED)
# The command line, and reading the YAML configuration as JSON when it has to be changed
# before Drogon sees it. Kept out of main.cpp so it can be tested without a server.
add_library(xkl-cli STATIC src/service/cli.cpp)
target_include_directories(xkl-cli PUBLIC src/service /usr/include/jsoncpp)
target_link_libraries(xkl-cli PUBLIC jsoncpp yaml-cpp)

# log_policy.cpp is here rather than beside the Drogon wiring so the rule can
# be tested with no server, no port and no framework in the way. access_log.cpp,
# which knows about Drogon, is compiled into the executable instead.
add_library(xkl-service STATIC
    src/service/work_pool.cpp
    src/service/log_policy.cpp
)
target_include_directories(xkl-service PUBLIC src/service)
target_link_libraries(xkl-service PUBLIC Threads::Threads)

add_library(xkl-analysis STATIC
    src/analysis/arrow_sink.cpp
    src/analysis/csv_sink.cpp
    src/analysis/registry.cpp
    src/analysis/planner.cpp
    src/analysis/kv_cache.cpp
    src/analysis/analyzers/energy_spec.cpp
    src/analysis/analyzers/zcr.cpp
    src/analysis/analyzers/xkl_spectrum.cpp
    src/analysis/analyzers/energy.cpp
    src/analysis/analyzers/spectrogram.cpp
    src/analysis/analyzers/f0.cpp
)
target_include_directories(xkl-analysis PUBLIC src/analysis src/analysis/analyzers legacy/xkl)
target_link_libraries(xkl-analysis PUBLIC Arrow::arrow_shared jsoncpp xkl-io xkl-core)
target_include_directories(xkl-analysis PUBLIC /usr/include/jsoncpp)

# Decode + analyse + emit: the M2 chain end to end, minus HTTP.
add_executable(analyze_probe tools/analyze_probe.cpp)
target_link_libraries(analyze_probe PRIVATE xkl-analysis xkl-io jsoncpp)

# characterize drives BOTH trees - that is its job.
add_executable(characterize tests/characterize.c)
target_link_libraries(characterize PRIVATE xkl-analysis xkl-core xkl-lspecto-reference)
target_compile_options(characterize PRIVATE -std=gnu89 -Wno-unused-result)

# Tree equivalence: the xkl analysis functions against their lspecto
# counterparts, same inputs in, outputs compared value by value. This is what
# keeps "the port preserves the legacy numerics" a tested fact rather than a
# claim, and it must keep passing as XSPECTRO grows.
add_executable(xkl_vs_lspecto tests/xkl-vs-lspecto.c)

target_compile_options(xkl_vs_lspecto PRIVATE -std=gnu89 -Wno-unused-result -Wno-comment)
# lspecto's makefbank keeps its name; the xkl one is renamed by a macro in
# xklspec_types.h, so both link. The harness #undefs it to reach both.
target_link_libraries(xkl_vs_lspecto PRIVATE xkl-core xkl-lspecto-reference)

# Schema v2 example: one Arrow IPC stream per layer. Opt-in because it needs
# libarrow-dev, which the service itself does not link yet.
if(XKL_WS_BUILD_ARROW_EXAMPLE)
    find_package(Arrow REQUIRED)
    add_executable(arrow_v2_writer examples/arrow_v2_writer.cpp)
    target_link_libraries(arrow_v2_writer PRIVATE Arrow::arrow_shared)

    # End-to-end: real analysis from libxkl-core, emitted as schema v2.
    add_executable(analyze_to_arrow examples/analyze_to_arrow.cpp)
    target_link_libraries(analyze_to_arrow PRIVATE xkl-core xkl-lspecto-reference Arrow::arrow_shared)
endif()

if(XKL_WS_BUILD_S3_SMOKETEST)
    add_executable(s3_client_smoketest
        tools/s3_client_smoketest.cpp
        src/s3/S3Client.cpp
    )
    target_link_libraries(s3_client_smoketest PRIVATE CURL::libcurl OpenSSL::SSL OpenSSL::Crypto)
endif()
