#include "audio_decode.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "wavio.h"
}

namespace xkl::io {

const char* ContainerName(Container c) {
    switch (c) {
        case Container::Riff:        return "riff";
        case Container::Aiff:        return "aiff";
        case Container::KlattNative: return "klatt-native";
    }
    return "unknown";
}

bool ProbeContainer(const std::string& path, Container* out, std::string* error) {
    std::FILE* fp = std::fopen(path.c_str(), "rb");
    if (fp == nullptr) {
        if (error) *error = "cannot open: " + path;
        return false;
    }
    char magic[4] = {0, 0, 0, 0};
    const std::size_t got = std::fread(magic, 1, sizeof magic, fp);
    std::fclose(fp);

    if (got != sizeof magic) {
        if (error) *error = "file shorter than a container magic: " + path;
        return false;
    }

    // Same dispatch getWavWaveform uses (wavio.c:99): RIFF, then AIFF's FORM,
    // otherwise the native Klatt header. The native header has no magic of its
    // own - it is identified by being neither of the other two - so this is a
    // fallthrough, not a positive match.
    if (std::memcmp(magic, "RIFF", 4) == 0)      *out = Container::Riff;
    else if (std::memcmp(magic, "FORM", 4) == 0) *out = Container::Aiff;
    else                                          *out = Container::KlattNative;
    return true;
}

DecodeResult DecodeFile(const std::string& path) {
    DecodeResult r;

    if (!ProbeContainer(path, &r.container, &r.error)) return r;

    float rate = 0.0f;
    int   numSamples = 0;

    // swap = 0: little-endian throughout, matching tests/characterize.c.
    // getWavWaveform prints its own diagnostics to stderr and returns NULL; we
    // cannot suppress that without editing legacy code, so the message here
    // says what failed rather than why.
    std::vector<char> mutable_path(path.begin(), path.end());
    mutable_path.push_back('\0');
    short* wave = getWavWaveform(mutable_path.data(), &rate, &numSamples, 0);

    if (wave == nullptr) {
        r.error = "getWavWaveform failed for " + path + " (container=" +
                  ContainerName(r.container) + "); see stderr";
        return r;
    }
    if (numSamples <= 0 || rate <= 0.0f) {
        std::free(wave);
        r.error = "decoded but implausible: rate=" + std::to_string(rate) +
                  " samples=" + std::to_string(numSamples);
        return r;
    }

    r.samples.assign(wave, wave + numSamples);
    std::free(wave);   // getWavWaveform mallocs; wavio.c:readWav

    r.sample_rate_hz    = static_cast<int>(rate + 0.5f);
    r.source_rate_exact = rate;
    r.frames            = numSamples;
    r.ok                = true;
    return r;
}

}  // namespace xkl::io
