// A real round trip against the S3 server named by the XKLWS_S3_* variables:
// PUT, GET, a missing key (404), DELETE, and a GET after the delete (404).
// Without the variables there is nothing to test against, and it says SKIP and
// succeeds, so that tests/run-all.sh stays runnable on a fresh checkout and on
// pull requests from forks, where CI secrets are empty.
//
// The keys are random per run and removed at the end, so the bucket's object
// count (the test bucket has a quota) does not grow.
#include <cstdio>
#include <random>
#include <string>

#include "../src/s3/S3Env.h"

namespace {
int failures = 0;
void Check(const std::string &what, bool ok) {
    std::printf("%-4s %s\n", ok ? "OK" : "FAIL", what.c_str());
    if (!ok) ++failures;
}
}  // namespace

int main() {
    S3Client::Config cfg = s3ConfigFromEnvironment(S3Client::Config{"", "us-east-1", "", "", ""});
    if (cfg.endpoint.empty() || cfg.bucket.empty() || cfg.accessKey.empty() || cfg.secretKey.empty()) {
        std::printf("SKIP s3 live test: set XKLWS_S3_ENDPOINT, _BUCKET, _ACCESS_KEY and _SECRET_KEY to run it\n");
        return 0;
    }

    S3Client client(cfg);
    // Random, so that two CI jobs on the same bucket never share a key.
    std::random_device rd;
    char suffix[17];
    std::snprintf(suffix, sizeof suffix, "%08x%08x", rd(), rd());
    const std::string key = std::string("tests/live-") + suffix + ".txt";
    const std::string body = "s3-live-test\n";

    auto put = client.putObject(key, body, "text/plain");
    Check("PUT succeeds (status " + std::to_string(put.httpStatus) + ") " + put.error, put.ok);

    auto get = client.getObject(key);
    Check("GET returns the same bytes", get.found && get.body == body);

    auto missing = client.getObject(key + ".absent");
    Check("GET of a missing key is 404", !missing.found && missing.httpStatus == 404);

    auto del = client.deleteObject(key);
    Check("DELETE succeeds (status " + std::to_string(del.httpStatus) + ") " + del.error, del.ok);

    auto gone = client.getObject(key);
    Check("GET after DELETE is 404", !gone.found && gone.httpStatus == 404);

    std::printf("%s\n", failures == 0 ? "ALL OK" : "FAILED");
    return failures == 0 ? 0 : 1;
}
