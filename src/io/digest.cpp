#include "digest.h"

#include <openssl/evp.h>

#include <cstdio>
#include <vector>

namespace xkl::io {
namespace {

std::string ToHex(const unsigned char* d, unsigned int n) {
    static const char* k = "0123456789abcdef";
    std::string out;
    out.reserve(n * 2);
    for (unsigned int i = 0; i < n; ++i) {
        out.push_back(k[d[i] >> 4]);
        out.push_back(k[d[i] & 0x0f]);
    }
    return out;
}

}  // namespace

std::string Sha256Bytes(const void* data, std::size_t len) {
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int  md_len = 0;
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (ctx == nullptr) return {};
    std::string out;
    if (EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) == 1 &&
        EVP_DigestUpdate(ctx, data, len) == 1 &&
        EVP_DigestFinal_ex(ctx, md, &md_len) == 1) {
        out = ToHex(md, md_len);
    }
    EVP_MD_CTX_free(ctx);
    return out;
}

std::string Sha256File(const std::string& path) {
    std::FILE* fp = std::fopen(path.c_str(), "rb");
    if (fp == nullptr) return {};

    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (ctx == nullptr) { std::fclose(fp); return {}; }

    std::string out;
    if (EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) == 1) {
        std::vector<unsigned char> buf(64 * 1024);
        bool ok = true;
        for (;;) {
            const std::size_t got = std::fread(buf.data(), 1, buf.size(), fp);
            if (got == 0) break;
            if (EVP_DigestUpdate(ctx, buf.data(), got) != 1) { ok = false; break; }
        }
        unsigned char md[EVP_MAX_MD_SIZE];
        unsigned int  md_len = 0;
        if (ok && EVP_DigestFinal_ex(ctx, md, &md_len) == 1)
            out = ToHex(md, md_len);
    }
    EVP_MD_CTX_free(ctx);
    std::fclose(fp);
    return out;
}

}  // namespace xkl::io
