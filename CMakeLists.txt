cmake_minimum_required(VERSION 3.16)
project(xkl-ws CXX)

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

if(XKL_WS_BUILD_S3_SMOKETEST)
    add_executable(s3_client_smoketest
        tools/s3_client_smoketest.cpp
        src/s3/S3Client.cpp
    )
    target_link_libraries(s3_client_smoketest PRIVATE CURL::libcurl OpenSSL::SSL OpenSSL::Crypto)
endif()
