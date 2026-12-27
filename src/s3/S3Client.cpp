#include "S3Client.h"

#include <curl/curl.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <ctime>

namespace
{

std::string toHex(const unsigned char *data, size_t len)
{
    static const char *hex = "0123456789abcdef";
    std::string result;
    result.reserve(len * 2);
    for (size_t i = 0; i < len; ++i)
    {
        result += hex[data[i] >> 4];
        result += hex[data[i] & 0xF];
    }
    return result;
}

std::string sha256Hex(const std::string &data)
{
    unsigned char hash[EVP_MAX_MD_SIZE];
    unsigned int hashLen = 0;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr);
    EVP_DigestUpdate(ctx, data.data(), data.size());
    EVP_DigestFinal_ex(ctx, hash, &hashLen);
    EVP_MD_CTX_free(ctx);
    return toHex(hash, hashLen);
}

std::string hmacSha256Raw(const std::string &key, const std::string &data)
{
    unsigned char out[EVP_MAX_MD_SIZE];
    unsigned int outLen = 0;
    HMAC(EVP_sha256(),
         key.data(), static_cast<int>(key.size()),
         reinterpret_cast<const unsigned char *>(data.data()), data.size(),
         out, &outLen);
    return std::string(reinterpret_cast<char *>(out), outLen);
}

std::string uriEncode(const std::string &input, bool encodeSlash)
{
    static const char *hex = "0123456789ABCDEF";
    std::string result;
    for (unsigned char c : input)
    {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
        {
            result += static_cast<char>(c);
        }
        else if (c == '/' && !encodeSlash)
        {
            result += static_cast<char>(c);
        }
        else
        {
            result += '%';
            result += hex[c >> 4];
            result += hex[c & 0xF];
        }
    }
    return result;
}

struct AmzDates
{
    std::string longDate;   // YYYYMMDDTHHMMSSZ
    std::string shortDate;  // YYYYMMDD
};

AmzDates nowAmzDates()
{
    std::time_t t = std::time(nullptr);
    std::tm tmUtc{};
#ifdef _WIN32
    gmtime_s(&tmUtc, &t);
#else
    gmtime_r(&t, &tmUtc);
#endif
    char longBuf[32];
    char shortBuf[16];
    std::strftime(longBuf, sizeof(longBuf), "%Y%m%dT%H%M%SZ", &tmUtc);
    std::strftime(shortBuf, sizeof(shortBuf), "%Y%m%d", &tmUtc);
    return {longBuf, shortBuf};
}

size_t curlWriteToString(void *contents, size_t size, size_t nmemb, void *userp)
{
    auto *out = static_cast<std::string *>(userp);
    out->append(static_cast<char *>(contents), size * nmemb);
    return size * nmemb;
}

size_t curlCaptureContentType(char *buffer, size_t size, size_t nitems, void *userp)
{
    auto *out = static_cast<std::string *>(userp);
    const size_t len = size * nitems;
    const std::string line(buffer, len);
    const std::string prefix = "content-type:";
    if (line.size() >= prefix.size())
    {
        std::string lower = line.substr(0, prefix.size());
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
        if (lower == prefix)
        {
            std::string value = line.substr(prefix.size());
            // trim leading/trailing whitespace and CRLF
            size_t start = value.find_first_not_of(" \t");
            size_t end = value.find_last_not_of(" \t\r\n");
            *out = (start == std::string::npos) ? "" : value.substr(start, end - start + 1);
        }
    }
    return len;
}

}  // namespace

S3Client::S3Client(Config config) : config_(std::move(config)) {}

S3Client::SignedHeaders S3Client::sign(const std::string &method,
                                        const std::string &canonicalUri,
                                        const std::string &body,
                                        const std::string &host) const
{
    const AmzDates dates = nowAmzDates();
    const std::string payloadSha256 = sha256Hex(body);

    // Canonical request
    const std::string canonicalHeaders = "host:" + host + "\n" +
                                          "x-amz-content-sha256:" + payloadSha256 + "\n" +
                                          "x-amz-date:" + dates.longDate + "\n";
    const std::string signedHeaders = "host;x-amz-content-sha256;x-amz-date";

    const std::string canonicalRequest = method + "\n" +
                                          canonicalUri + "\n" +
                                          "\n" +  // no query string for object PUT/GET
                                          canonicalHeaders + "\n" +
                                          signedHeaders + "\n" +
                                          payloadSha256;

    // String to sign
    const std::string credentialScope = dates.shortDate + "/" + config_.region + "/s3/aws4_request";
    const std::string stringToSign = "AWS4-HMAC-SHA256\n" +
                                      dates.longDate + "\n" +
                                      credentialScope + "\n" +
                                      sha256Hex(canonicalRequest);

    // Signing key derivation
    const std::string kDate = hmacSha256Raw("AWS4" + config_.secretKey, dates.shortDate);
    const std::string kRegion = hmacSha256Raw(kDate, config_.region);
    const std::string kService = hmacSha256Raw(kRegion, "s3");
    const std::string kSigning = hmacSha256Raw(kService, "aws4_request");

    const std::string signatureBytes = hmacSha256Raw(kSigning, stringToSign);
    const std::string signature = toHex(reinterpret_cast<const unsigned char *>(signatureBytes.data()),
                                         signatureBytes.size());

    const std::string authorization = "AWS4-HMAC-SHA256 Credential=" + config_.accessKey + "/" + credentialScope +
                                       ", SignedHeaders=" + signedHeaders + ", Signature=" + signature;

    return {authorization, dates.longDate, payloadSha256};
}

namespace
{
// Options every request shares. The path is sent exactly as it was signed
// (keys may contain "./" or "../" segments that libcurl would otherwise
// resolve), and the deadlines are finite, with no signals, because several
// Drogon event loops use this client at once.
void setCommonOptions(CURL *curl)
{
    curl_easy_setopt(curl, CURLOPT_PATH_AS_IS, 1L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
}

// Extracts "host[:port]" from an "http(s)://host[:port]" endpoint string.
std::string hostFromEndpoint(const std::string &endpoint)
{
    auto pos = endpoint.find("://");
    std::string rest = (pos == std::string::npos) ? endpoint : endpoint.substr(pos + 3);
    auto slashPos = rest.find('/');
    return (slashPos == std::string::npos) ? rest : rest.substr(0, slashPos);
}
}  // namespace

S3Client::PutResult S3Client::putObject(const std::string &key, const std::string &body,
                                         const std::string &contentType) const
{
    PutResult result;
    if (key.empty())
    {
        result.error = "empty key";
        return result;
    }

    const std::string host = hostFromEndpoint(config_.endpoint);
    const std::string canonicalUri = uriEncode("/" + config_.bucket + "/" + key, false);
    const std::string url = config_.endpoint + canonicalUri;
    const SignedHeaders headers = sign("PUT", canonicalUri, body, host);

    CURL *curl = curl_easy_init();
    if (!curl)
    {
        result.error = "failed to init curl";
        return result;
    }

    struct curl_slist *headerList = nullptr;
    headerList = curl_slist_append(headerList, ("Host: " + host).c_str());
    headerList = curl_slist_append(headerList, ("x-amz-date: " + headers.amzDate).c_str());
    headerList = curl_slist_append(headerList, ("x-amz-content-sha256: " + headers.contentSha256).c_str());
    headerList = curl_slist_append(headerList, ("Authorization: " + headers.authorization).c_str());
    headerList = curl_slist_append(headerList, ("Content-Type: " + contentType).c_str());

    std::string responseBody;
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    setCommonOptions(curl);
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "PUT");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headerList);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.data());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteToString);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &responseBody);

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK)
    {
        result.error = std::string("curl error: ") + curl_easy_strerror(res);
        curl_slist_free_all(headerList);
        curl_easy_cleanup(curl);
        return result;
    }

    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &result.httpStatus);
    result.ok = (result.httpStatus >= 200 && result.httpStatus < 300);
    if (!result.ok)
    {
        result.error = "S3 PUT failed with status " + std::to_string(result.httpStatus) + ": " + responseBody;
    }

    curl_slist_free_all(headerList);
    curl_easy_cleanup(curl);
    return result;
}

S3Client::GetResult S3Client::getObject(const std::string &key) const
{
    GetResult result;
    if (key.empty())
    {
        result.error = "empty key";
        return result;
    }

    const std::string host = hostFromEndpoint(config_.endpoint);
    const std::string canonicalUri = uriEncode("/" + config_.bucket + "/" + key, false);
    const std::string url = config_.endpoint + canonicalUri;
    const SignedHeaders headers = sign("GET", canonicalUri, "", host);

    CURL *curl = curl_easy_init();
    if (!curl)
    {
        result.error = "failed to init curl";
        return result;
    }

    struct curl_slist *headerList = nullptr;
    headerList = curl_slist_append(headerList, ("Host: " + host).c_str());
    headerList = curl_slist_append(headerList, ("x-amz-date: " + headers.amzDate).c_str());
    headerList = curl_slist_append(headerList, ("x-amz-content-sha256: " + headers.contentSha256).c_str());
    headerList = curl_slist_append(headerList, ("Authorization: " + headers.authorization).c_str());

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    setCommonOptions(curl);
    curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headerList);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteToString);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &result.body);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, curlCaptureContentType);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &result.contentType);

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK)
    {
        result.error = std::string("curl error: ") + curl_easy_strerror(res);
        result.timedOut = (res == CURLE_OPERATION_TIMEDOUT);
        curl_slist_free_all(headerList);
        curl_easy_cleanup(curl);
        return result;
    }

    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &result.httpStatus);
    result.found = (result.httpStatus >= 200 && result.httpStatus < 300);
    if (!result.found)
    {
        result.error = "S3 GET failed with status " + std::to_string(result.httpStatus);
        result.body.clear();
    }

    curl_slist_free_all(headerList);
    curl_easy_cleanup(curl);
    return result;
}

S3Client::DeleteResult S3Client::deleteObject(const std::string &key) const
{
    DeleteResult result;
    if (key.empty())
    {
        result.error = "empty key";
        return result;
    }

    const std::string host = hostFromEndpoint(config_.endpoint);
    const std::string canonicalUri = uriEncode("/" + config_.bucket + "/" + key, false);
    const std::string url = config_.endpoint + canonicalUri;
    const SignedHeaders headers = sign("DELETE", canonicalUri, "", host);

    CURL *curl = curl_easy_init();
    if (!curl)
    {
        result.error = "failed to init curl";
        return result;
    }

    struct curl_slist *headerList = nullptr;
    headerList = curl_slist_append(headerList, ("Host: " + host).c_str());
    headerList = curl_slist_append(headerList, ("x-amz-date: " + headers.amzDate).c_str());
    headerList = curl_slist_append(headerList, ("x-amz-content-sha256: " + headers.contentSha256).c_str());
    headerList = curl_slist_append(headerList, ("Authorization: " + headers.authorization).c_str());

    std::string responseBody;
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    setCommonOptions(curl);
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "DELETE");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headerList);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteToString);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &responseBody);

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK)
    {
        result.error = std::string("curl error: ") + curl_easy_strerror(res);
    }
    else
    {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &result.httpStatus);
        result.ok = (result.httpStatus >= 200 && result.httpStatus < 300);
        if (!result.ok)
        {
            result.error = "S3 DELETE failed with status " + std::to_string(result.httpStatus) + ": " + responseBody;
        }
    }

    curl_slist_free_all(headerList);
    curl_easy_cleanup(curl);
    return result;
}
