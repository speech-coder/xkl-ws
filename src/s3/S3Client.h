#pragma once
#include <optional>
#include <string>

// Minimal S3-compatible object client (PUT/GET only), signing requests with
// AWS Signature Version 4. Works against any S3-compatible endpoint that
// accepts SigV4-signed path-style requests (S2 locally, Garage in production).
class S3Client
{
public:
    struct Config
    {
        std::string endpoint;   // e.g. "http://localhost:9000" (no trailing slash)
        std::string region;     // e.g. "us-east-1" (arbitrary for non-AWS endpoints)
        std::string accessKey;
        std::string secretKey;
        std::string bucket;
    };

    struct GetResult
    {
        bool found = false;      // true if object existed (2xx)
        long httpStatus = 0;
        std::string body;
        std::string contentType;
        std::string error;       // set if the request itself failed (network, non-2xx/404)
    };

    struct PutResult
    {
        bool ok = false;
        long httpStatus = 0;
        std::string error;
    };

    explicit S3Client(Config config);

    PutResult putObject(const std::string &key, const std::string &body, const std::string &contentType) const;
    GetResult getObject(const std::string &key) const;

private:
    struct SignedHeaders
    {
        std::string authorization;
        std::string amzDate;
        std::string contentSha256;
    };

    Config config_;

    SignedHeaders sign(const std::string &method,
                        const std::string &canonicalUri,
                        const std::string &body,
                        const std::string &host) const;
};
