// S3Client behaviour that needs no server: refusing an empty key (which would
// turn "/<bucket>/" into a bucket-level request), and the status mapping.
#include <cstdio>
#include <string>

#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <thread>
#endif

#include "../src/s3/S3Client.h"

namespace {
int failures = 0;
void Check(const std::string &what, bool ok) {
    std::printf("%-4s %s\n", ok ? "OK" : "FAIL", what.c_str());
    if (!ok) ++failures;
}
bool Mentions(const std::string &s, const char *needle) { return s.find(needle) != std::string::npos; }

#ifndef _WIN32
// A one-request listener on loopback that records the request line, so the test
// can see the path as it went on the wire (libcurl would otherwise have
// resolved "./" and "../" after the request was signed).
std::string RequestLineFor(const std::string &key) {
    int srv = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    ::bind(srv, reinterpret_cast<sockaddr *>(&addr), sizeof addr);
    ::listen(srv, 1);
    socklen_t len = sizeof addr;
    ::getsockname(srv, reinterpret_cast<sockaddr *>(&addr), &len);

    std::string line;
    std::thread t([&] {
        int c = ::accept(srv, nullptr, nullptr);
        char buf[4096];
        ssize_t n = ::recv(c, buf, sizeof buf, 0);
        if (n > 0) line.assign(buf, buf + n);
        line = line.substr(0, line.find("\r\n"));
        const char *reply = "HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n";
        ::send(c, reply, std::char_traits<char>::length(reply), 0);
        ::close(c);
    });
    S3Client c(S3Client::Config{"http://127.0.0.1:" + std::to_string(ntohs(addr.sin_port)), "us-east-1", "AK", "SK", "bucket"});
    c.deleteObject(key);
    t.join();
    ::close(srv);
    return line;
}
#endif

}  // namespace

int main() {
    // Port 1 on loopback: nothing listens, so a request that is really sent fails
    // with a curl error. Refusing an empty key must happen before that.
    S3Client c(S3Client::Config{"http://127.0.0.1:1", "us-east-1", "AK", "SK", "bucket"});

    auto del = c.deleteObject("");
    Check("DELETE with an empty key is refused", !del.ok && Mentions(del.error, "empty key"));
    auto put = c.putObject("", "x", "text/plain");
    Check("PUT with an empty key is refused", !put.ok && Mentions(put.error, "empty key"));
    auto get = c.getObject("");
    Check("GET with an empty key is refused", !get.found && Mentions(get.error, "empty key"));

#ifndef _WIN32
    Check("the path goes on the wire as signed, ./ and ../ kept",
          RequestLineFor("a/./b/../c.txt") == "DELETE /bucket/a/./b/../c.txt HTTP/1.1");
#endif

    using R = S3Client::GetResult;
    R found;     found.found = true;  found.httpStatus = 200;
    R missing;   missing.httpStatus = 404;
    R timeout;   timeout.timedOut = true;
    R refused;   // connection failed: no status at all
    R denied;    denied.httpStatus = 403;
    R broken;    broken.httpStatus = 500;
    Check("200 for a found object", S3Client::clientStatusForGet(found) == 200);
    Check("404 only when S3 said 404", S3Client::clientStatusForGet(missing) == 404);
    Check("504 for a timeout, not 404", S3Client::clientStatusForGet(timeout) == 504);
    Check("502 when S3 is unreachable, not 404", S3Client::clientStatusForGet(refused) == 502);
    Check("502 for S3's 403", S3Client::clientStatusForGet(denied) == 502);
    Check("502 for S3's 500", S3Client::clientStatusForGet(broken) == 502);

    std::printf("%s\n", failures == 0 ? "ALL OK" : "FAILED");
    return failures == 0 ? 0 : 1;
}
