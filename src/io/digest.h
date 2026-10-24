#pragma once
//
// SHA-256, for the xkl.source.sha256 and xkl.pcm.sha256 header fields.
//
// Not decoration. xkl-arrow-schema.md V2.1: the PCM digest "lets a consumer
// prove it has the exact signal" and "is what turns 'probably reproducible'
// into 'verifiable'". Without it a consumer can see which resampler was
// claimed but cannot check the claim.
//
#include <cstdint>
#include <string>

namespace xkl::io {

// Lowercase hex. Empty string on failure.
std::string Sha256Bytes(const void* data, std::size_t len);
std::string Sha256File(const std::string& path);

}  // namespace xkl::io
