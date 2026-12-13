#pragma once
//
// Decode a waveform file into canonical PCM.
//
// Wraps the legacy getWavWaveform(), which is the only reader that handles all
// three container formats this corpus uses. Extension-based detection is wrong
// here: of the files surveyed, only four are RIFF - heavens_standard.wav,
// heavens_ms.wav, xkl-caldo-ghiaccio.wav and LDN_II_1.wav. Everything else
// (heavens.wav, every *_kl.wav, the synthesiser's output files) uses the native Klatt-lineage
// container with a .wav extension. See docs/xkl-ws-implementation.md section 9.2.
//
// What this adds over the C function:
//   - a status instead of NULL plus a message on stderr;
//   - the container it actually found, which belongs in the manifest;
//   - RAII: getWavWaveform mallocs, and every early return upstream leaks it.
//
#include <cstdint>
#include <string>
#include <vector>

namespace xkl::io {

enum class Container { Riff, Aiff, KlattNative };

const char* ContainerName(Container c);

struct DecodeResult {
    bool         ok = false;
    std::string  error;             // empty iff ok
    Container    container = Container::KlattNative;
    int          sample_rate_hz = 0;
    std::int64_t frames = 0;        // samples per channel
    std::vector<std::int16_t> samples;

    // The sample rate as stored. The legacy native header keeps it as a float
    // in some versions, so it is not always integral; the integer field above
    // is what the analysis uses, and this records what the file claimed.
    float source_rate_exact = 0.0f;
};

// Detect the container without decoding. Cheap: reads four bytes.
// Returns false if the file cannot be opened or is shorter than a magic.
bool ProbeContainer(const std::string& path, Container* out, std::string* error);

DecodeResult DecodeFile(const std::string& path);

}  // namespace xkl::io
