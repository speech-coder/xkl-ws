#pragma once
#include <optional>
#include <string>

// Minimal S3-compatible object client (PUT/GET only), signing requests with
// AWS Signature Version 4. Works against any S3-compatible endpoint that
// accepts SigV4-signed path-style requests (any S3-compatible server).
class S3Client
{
public:
    struct Config
    {
        std::string endpoint;   // e.g. "https://s3.example.org" (no trailing slash)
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
        bool timedOut = false;   // the request hit its deadline
    };

    struct PutResult
    {
        bool ok = false;
        long httpStatus = 0;
        std::string error;
    };

    struct DeleteResult
    {
        bool ok = false;         // 2xx; S3 answers 204 whether or not the object existed
        long httpStatus = 0;
        std::string error;
    };

    // The HTTP status xkl-ws answers with for a GET of an object: 200 found,
    // 404 only when S3 itself said 404, 504 for a timeout, 502 for anything
    // else that went wrong (so "S3 is slow or down" is never reported as
    // "no such state").
    static int clientStatusForGet(const GetResult &r)
    {
        if (r.found) return 200;
        if (r.timedOut) return 504;
        return r.httpStatus == 404 ? 404 : 502;
    }

    explicit S3Client(Config config);

    PutResult putObject(const std::string &key, const std::string &body, const std::string &contentType) const;
    GetResult getObject(const std::string &key) const;
    DeleteResult deleteObject(const std::string &key) const;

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
