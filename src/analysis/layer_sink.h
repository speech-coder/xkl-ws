#pragma once
//
// The only way an analyzer produces output.
//
// An analyzer never sees Arrow, HTTP, a file or the cache - it emits frames
// into a sink and something else decides what those become
// (docs/xkl-ws-implementation.md section 2).
//
// This follows the v2 schema, NOT the signature sketched in section 4.4 of the
// implementation plan. That sketch predates the schema revision and still
// carries `seq`, `t1` and `hop`, all three of which v2 removed:
//
//   - one row per FRAME, not per chunk of frames, so `seq` has nothing to
//     ordinate and `n` is always 1;
//   - every row carries its own `t0`, so `hop` is no longer needed to place
//     frames within a chunk - it moves into the layer's parameter schema as a
//     property of the analysis;
//   - `t1` is derivable (xkl-arrow-schema.md V2.3).
//
// Times are int64 counts of CANONICAL samples, never milliseconds and never
// floats. Frame k is centred at k * hop_samples measured from sample 0 of the
// source - an absolute grid (C9), so a range-scoped request selects grid
// points and never defines them.
//
#include <cstdint>
#include <string>
#include <vector>

namespace xkl::analysis {

// How a layer's values are carried.
//
// Section 1.5 draws the line: "layers where precision IS the measurement -
// f0, energy, formants, lpc.coef, slice.spectrum - stay float32. Only
// rendered spectrograms use quantized blob." The stored spectrogram is a
// display artifact; a measurement always recomputes from wave.pcm at full
// precision, which is what POST /spectral-slice is for.
//
// Note V2.2's layer table disagrees for two rows - it gives spectrum-slice
// int16 and energy int32. Section 1.5 is the later and reasoned statement and
// wins for the slice, whose whole purpose is full precision. Recorded here
// rather than silently resolved.
enum class ValueType { Int32, Float32 };

// What a layer is, before any of its frames arrive.
struct LayerSpec {
    std::string layer_id;      // e.g. "energy.rms.v1"
    std::string type;          // e.g. "energy"
    int         dim = 1;       // values per frame; 1 for scalar layers
    ValueType   value_type = ValueType::Int32;
    std::int64_t hop_samples = 0;   // grid spacing; 0 for a single slice
    std::int64_t window_samples = 0;
};

// Metadata for the whole emission, written into Arrow schema metadata.
// Field names mirror xkl-arrow-schema.md V2.1 exactly.
struct SourceInfo {
    std::string  source_uri;
    std::string  source_sha256;
    int          capture_rate_hz = 0;   // as recorded
    std::string  container;             // riff | aiff | klatt-native
    int          pcm_sample_rate = 0;   // canonical rate analysis ran at
    std::string  pcm_encoding = "pcm_s16le";
    std::int64_t pcm_duration_samples = 0;
    std::string  pcm_sha256;
    std::string  resampler;             // "impl/version/quality", or "none"
};

class LayerSink {
public:
    virtual ~LayerSink() = default;

    virtual void BeginLayer(const LayerSpec& spec) = 0;

    // One frame. `values` has exactly spec.dim entries. t0 is the frame's
    // centre in canonical samples. Call the overload matching the layer's
    // declared value_type; a sink rejects the other.
    virtual void EmitFrame(std::int64_t t0_samples,
                           const std::int32_t* values, int dim) = 0;
    virtual void EmitFrame(std::int64_t t0_samples,
                           const float* values, int dim) = 0;

    virtual void EndLayer() = 0;
};

// Fans one analyzer run into several sinks. Used by tests to get the same
// frames out in two encodings without running the analysis twice - running it
// twice would compare two runs, not two encodings.
class TeeLayerSink : public LayerSink {
public:
    void Add(LayerSink* s) { sinks_.push_back(s); }

    void BeginLayer(const LayerSpec& spec) override {
        for (auto* s : sinks_) s->BeginLayer(spec);
    }
    void EmitFrame(std::int64_t t0, const std::int32_t* v, int dim) override {
        for (auto* s : sinks_) s->EmitFrame(t0, v, dim);
    }
    void EmitFrame(std::int64_t t0, const float* v, int dim) override {
        for (auto* s : sinks_) s->EmitFrame(t0, v, dim);
    }
    void EndLayer() override {
        for (auto* s : sinks_) s->EndLayer();
    }

private:
    std::vector<LayerSink*> sinks_;
};

}  // namespace xkl::analysis
