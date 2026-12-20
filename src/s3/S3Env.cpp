#include "S3Env.h"

#include <cstdlib>
#include <string>
#include <utility>

S3Client::Config s3ConfigFromEnvironment(S3Client::Config base, const S3EnvLookup &lookup)
{
    auto take = [&lookup](const char *name, std::string &field) {
        const char *v = lookup(name);
        if (v != nullptr && *v != '\0') field = v;
    };
    take("XKLWS_S3_ENDPOINT", base.endpoint);
    take("XKLWS_S3_REGION", base.region);
    take("XKLWS_S3_BUCKET", base.bucket);
    take("XKLWS_S3_ACCESS_KEY", base.accessKey);
    take("XKLWS_S3_SECRET_KEY", base.secretKey);
    // The client appends "/<bucket>/<key>" itself.
    while (!base.endpoint.empty() && base.endpoint.back() == '/') base.endpoint.pop_back();
    return base;
}

S3Client::Config s3ConfigFromEnvironment(S3Client::Config base)
{
    return s3ConfigFromEnvironment(std::move(base), [](const char *name) { return std::getenv(name); });
}
