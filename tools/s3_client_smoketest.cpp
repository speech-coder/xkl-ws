// Standalone diagnostic: exercises S3Client's put/get against a running
// S3-compatible endpoint (S2 locally, Garage in production). Not built by
// default - enable with -DXKL_WS_BUILD_S3_SMOKETEST=ON.
//
// Usage: s3_client_smoketest <endpoint> <region> <accessKey> <secretKey> <bucket>
#include "../src/s3/S3Client.h"

#include <cstdlib>
#include <iostream>

int main(int argc, char **argv)
{
    if (argc != 6)
    {
        std::cerr << "usage: " << argv[0] << " <endpoint> <region> <accessKey> <secretKey> <bucket>\n";
        return 2;
    }

    S3Client client(S3Client::Config{argv[1], argv[2], argv[3], argv[4], argv[5]});

    int failures = 0;

    const std::string key = "smoketest/hello.txt";
    const std::string body = "hello from s3_client_smoketest";

    auto put = client.putObject(key, body, "text/plain");
    if (!put.ok)
    {
        std::cerr << "FAIL putObject: status=" << put.httpStatus << " error=" << put.error << "\n";
        ++failures;
    }
    else
    {
        std::cout << "OK putObject: status=" << put.httpStatus << "\n";
    }

    auto get = client.getObject(key);
    if (!get.found)
    {
        std::cerr << "FAIL getObject(existing): status=" << get.httpStatus << " error=" << get.error << "\n";
        ++failures;
    }
    else if (get.body != body)
    {
        std::cerr << "FAIL getObject(existing): body mismatch, got: " << get.body << "\n";
        ++failures;
    }
    else
    {
        std::cout << "OK getObject(existing): body matches\n";
    }

    auto missing = client.getObject("smoketest/does-not-exist.txt");
    if (missing.found)
    {
        std::cerr << "FAIL getObject(missing): expected not-found, got status=" << missing.httpStatus << "\n";
        ++failures;
    }
    else if (missing.httpStatus != 404)
    {
        std::cerr << "FAIL getObject(missing): expected 404, got status=" << missing.httpStatus << "\n";
        ++failures;
    }
    else
    {
        std::cout << "OK getObject(missing): correctly 404\n";
    }

    if (failures == 0)
    {
        std::cout << "ALL OK\n";
        return 0;
    }
    std::cerr << failures << " check(s) failed\n";
    return 1;
}
