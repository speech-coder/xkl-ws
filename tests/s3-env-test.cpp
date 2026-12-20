// The S3 settings may come from the environment, so that CI keys live in
// secrets and not in config/config.yaml.
#include <cstdio>
#include <map>
#include <string>

#include "../src/s3/S3Env.h"

namespace {

int failures = 0;

void Check(const std::string &what, bool ok) {
    std::printf("%-4s %s\n", ok ? "OK" : "FAIL", what.c_str());
    if (!ok) ++failures;
}

S3EnvLookup From(const std::map<std::string, std::string> &env) {
    return [&env](const char *name) -> const char * {
        auto it = env.find(name);
        return it == env.end() ? nullptr : it->second.c_str();
    };
}

S3Client::Config Base() {
    return S3Client::Config{"https://s3.example.org", "us-east-1", "your-access-key", "your-secret-key", "your-bucket"};
}

}  // namespace

int main() {
    {
        std::map<std::string, std::string> env;
        auto c = s3ConfigFromEnvironment(Base(), From(env));
        Check("no variables: the file's values stay",
              c.endpoint == "https://s3.example.org" && c.region == "us-east-1" && c.accessKey == "your-access-key" &&
                  c.secretKey == "your-secret-key" && c.bucket == "your-bucket");
    }
    {
        std::map<std::string, std::string> env = {
            {"XKLWS_S3_ENDPOINT", "https://garage.example.net"}, {"XKLWS_S3_REGION", "eu-west"},
            {"XKLWS_S3_BUCKET", "ci"}, {"XKLWS_S3_ACCESS_KEY", "AK"}, {"XKLWS_S3_SECRET_KEY", "SK"}};
        auto c = s3ConfigFromEnvironment(Base(), From(env));
        Check("all five variables replace the file's values",
              c.endpoint == "https://garage.example.net" && c.region == "eu-west" && c.bucket == "ci" &&
                  c.accessKey == "AK" && c.secretKey == "SK");
    }
    {
        std::map<std::string, std::string> env = {{"XKLWS_S3_BUCKET", "ci"}};
        auto c = s3ConfigFromEnvironment(Base(), From(env));
        Check("one variable replaces only its own field",
              c.bucket == "ci" && c.endpoint == "https://s3.example.org" && c.accessKey == "your-access-key");
    }
    {
        std::map<std::string, std::string> env = {
            {"XKLWS_S3_ENDPOINT", ""}, {"XKLWS_S3_ACCESS_KEY", ""}, {"XKLWS_S3_SECRET_KEY", ""}};
        auto c = s3ConfigFromEnvironment(Base(), From(env));
        Check("empty variables (a CI secret that is not available) change nothing",
              c.endpoint == "https://s3.example.org" && c.accessKey == "your-access-key" &&
                  c.secretKey == "your-secret-key");
    }
    {
        std::map<std::string, std::string> env = {{"XKLWS_S3_ENDPOINT", "https://garage.example.net/"}};
        auto c = s3ConfigFromEnvironment(Base(), From(env));
        Check("a trailing slash on the endpoint is dropped", c.endpoint == "https://garage.example.net");
    }

    std::printf("%s\n", failures == 0 ? "ALL OK" : "FAILED");
    return failures == 0 ? 0 : 1;
}
