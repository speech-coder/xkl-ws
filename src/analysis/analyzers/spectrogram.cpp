#include "spectrogram.h"

#include "xkl_spectrum.h"

#include <cstring>
#include <string>
#include <vector>

extern "C" {
#include "xklspec_types.h"
}

namespace xkl::analysis {
namespace {

// The largest DFT this port supports. 4096 is structural - hamm[4096],
// nfr[4096], dftmag[8448] - and NFMAX was raised to 2049 precisely so a
// spectrogram at 44.1 kHz can cover its own Nyquist (xklspec_types.h:23-35).
constexpr int kMaxSizfft = 4096;
constexpr int kMinSizfft = 16;

bool IsPowerOfTwo(int v) { return v > 0 && (v & (v - 1)) == 0; }

struct SpectrogramParamsBox : Params {
    SpectrogramParams p;
};

ParamsPtr ParseSpectrogram(const Json::Value& v, std::string* error) {
    auto box = std::make_unique<SpectrogramParamsBox>();

    if (v.isMember("window_ms")) {
        if (!v["window_ms"].isNumeric()) { *error = "window_ms must be a number"; return nullptr; }
        box->p.window_ms = v["window_ms"].asDouble();
    }
    if (v.isMember("hop_ms")) {
        if (!v["hop_ms"].isNumeric()) { *error = "hop_ms must be a number"; return nullptr; }
        box->p.hop_ms = v["hop_ms"].asDouble();
    }
    if (v.isMember("sizfft")) {
        if (!v["sizfft"].isInt()) { *error = "sizfft must be an integer"; return nullptr; }
        box->p.sizfft = v["sizfft"].asInt();
    }

    // Reject rather than clamp, as elsewhere: quietly substituting a different
    // window returns numbers that do not answer the question that was asked,
    // and nothing in the output records the substitution.
    if (box->p.window_ms <= 0.0 || box->p.window_ms > 1000.0) {
        *error = "window_ms out of range (0, 1000]"; return nullptr;
    }
    // NOT bounded by window_ms, unlike energy.
    //
    // For energy a hop longer than the window would skip signal, so the rule
    // is right there. A spectrogram is a picture: a hop longer than the window
    // SAMPLES the spectrum instead of covering it continuously, which is
    // exactly what the original does when it decimates a long file onto a
    // finite display. Forbidding it would force a caller drawing a
    // twenty-second file into a lane either to widen the window - changing the
    // analysis to suit the pixel count - or to fetch far more frames than it
    // can draw.
    if (box->p.hop_ms <= 0.0 || box->p.hop_ms > 60000.0) {
        *error = "hop_ms must be in (0, 60000]"; return nullptr;
    }
    if (!IsPowerOfTwo(box->p.sizfft) ||
        box->p.sizfft < kMinSizfft || box->p.sizfft > kMaxSizfft) {
        *error = "sizfft must be a power of two in [" +
                 std::to_string(kMinSizfft) + ", " +
                 std::to_string(kMaxSizfft) + "]";
        return nullptr;
    }
    return box;
}

std::string SpectrogramLayerId(const Params& p, int rate) {
    const auto& s = static_cast<const SpectrogramParamsBox&>(p).p;
    return "xkl.spectrogram.v1"
           ".w" + std::to_string(SpectrogramWindowSamples(s, rate)) +
           ".h" + std::to_string(SpectrogramHopSamples(s, rate)) +
           ".n" + std::to_string(s.sizfft);
}

// Half a window either side, so a frame near a range edge is computed from
// real signal and analyze(range) matches analyze(whole)[range] at the seams.
std::int64_t SpectrogramContext(const Params& p, int rate) {
    return SpectrogramWindowSamples(static_cast<const SpectrogramParamsBox&>(p).p, rate) / 2 + 1;
}

// The window must fit inside the DFT, which is only decidable once the rate
// turns window_ms into samples - hence a validate hook rather than a check in
// ParseSpectrogram.
bool ValidateSpectrogram(const Params& p, int rate, std::string* error) {
    const auto& s = static_cast<const SpectrogramParamsBox&>(p).p;
    const std::int64_t win = SpectrogramWindowSamples(s, rate);
    if (win <= 0) { *error = "window_ms resolves to 0 samples at " +
                             std::to_string(rate) + " Hz"; return false; }
    if (SpectrogramHopSamples(s, rate) <= 0) {
        *error = "hop_ms resolves to 0 samples at " + std::to_string(rate) + " Hz";
        return false;
    }
    if (win > s.sizfft) {
        *error = "window of " + std::to_string(win) + " samples at " +
                 std::to_string(rate) + " Hz exceeds the " +
                 std::to_string(s.sizfft) + "-point DFT; raise sizfft or "
                 "shorten window_ms";
        return false;
    }
    return true;
}

bool RunSpectrogramSpec(const AnalysisCtx& ctx, const Params& p,
                        LayerSink& sink, std::string* error) {
    const auto& box = static_cast<const SpectrogramParamsBox&>(p);
    return RunSpectrogram(ctx, box.p, SpectrogramLayerId(p, ctx.sample_rate_hz),
                          sink, error);
}

Json::Value SpectrogramSchema() {
    Json::Value schema;
    schema["type"] = "object";
    schema["additionalProperties"] = false;

    Json::Value props;

    Json::Value window;
    window["type"] = "number";
    window["default"] = 6.4;
    window["exclusiveMinimum"] = 0;
    window["description"] = "analysis window, milliseconds; the original's "
                            "wideband default is 6.4";
    props["window_ms"] = window;

    Json::Value hop;
    hop["type"] = "number";
    hop["default"] = 1.0;
    hop["exclusiveMinimum"] = 0;
    hop["description"] = "grid spacing, milliseconds; must not exceed window_ms";
    props["hop_ms"] = hop;

    Json::Value fft;
    fft["type"] = "integer";
    fft["default"] = 128;
    fft["minimum"] = kMinSizfft;
    fft["maximum"] = kMaxSizfft;
    fft["description"] = "DFT size, a power of two. Frames carry sizfft/2 "
                         "channels spanning 0..Nyquist";
    props["sizfft"] = fft;

    schema["properties"] = props;
    schema["description"] = "wideband spectrogram: quickspec with "
                            "type_spec = SPECTROGRAM on the absolute grid";
    return schema;
}

}  // namespace

std::int64_t SpectrogramWindowSamples(const SpectrogramParams& p, int rate) {
    return static_cast<std::int64_t>(p.window_ms * rate / 1000.0 + 0.5);
}
std::int64_t SpectrogramHopSamples(const SpectrogramParams& p, int rate) {
    return static_cast<std::int64_t>(p.hop_ms * rate / 1000.0 + 0.5);
}
int SpectrogramChannels(const SpectrogramParams& p) {
    const int bins = p.sizfft / 2;
    return bins < NFMAX ? bins : NFMAX;
}

bool RunSpectrogram(const AnalysisCtx& ctx, const SpectrogramParams& p,
                    const std::string& layer_id, LayerSink& sink,
                    std::string* error) {
    const int rate = ctx.sample_rate_hz;
    const std::int64_t win = SpectrogramWindowSamples(p, rate);
    const std::int64_t hop = SpectrogramHopSamples(p, rate);
    if (win <= 0 || hop <= 0) { *error = "window or hop resolves to 0 samples"; return false; }
    if (ctx.total_frames <= 0) { *error = "no signal"; return false; }
    if (win > p.sizfft) {
        *error = "window of " + std::to_string(win) + " samples exceeds the " +
                 std::to_string(p.sizfft) + "-point DFT; raise sizfft or "
                 "shorten window_ms";
        return false;
    }

    const int dim = SpectrogramChannels(p);

    LayerSpec spec;
    spec.layer_id       = layer_id;
    spec.type           = "spectrogram";
    spec.dim            = dim;
    spec.hop_samples    = hop;
    spec.window_samples = win;
    sink.BeginLayer(spec);

    // ~585 KB, allocated ONCE for the whole run rather than per frame. A one
    // millisecond hop over a minute is sixty thousand frames, and the window
    // cache in quickspec (oldsizwin) only pays off across calls that share a
    // struct. Still heap and still per-call, so concurrent runs stay
    // independent - which is what the globals audit bought.
    std::vector<char> storage(sizeof(XSPECTRO), 0);
    XSPECTRO* sp = reinterpret_cast<XSPECTRO*>(storage.data());
    SetXklDefaultParams(sp);
    sp->spers     = static_cast<float>(rate);
    sp->sizwin    = static_cast<int>(win);
    sp->sizfft    = p.sizfft;
    sp->nsdftmag  = p.sizfft / 2;
    sp->type_spec = SPECTROGRAM;

    // One sample of lead-in. The legacy DFT forms iwave[j] - fdifcoef*iwave[j-1] for every
    // sample, first one included, and fdifcoef is 0 here, so the term is multiplied away; but
    // iwave[-1] is still read, which is outside a buffer that starts at the window.
    std::vector<short> storage_frame(static_cast<std::size_t>(win) + 1, 0);
    short* const frame = storage_frame.data() + 1;
    std::vector<std::int32_t> out(static_cast<std::size_t>(dim));

    const std::int64_t half     = win / 2;
    const std::int64_t range_to = ctx.RangeEnd();

    // The grid is absolute: frame k is centred at k*hop from sample 0 of the
    // SOURCE, whatever range was asked for (C9).
    std::int64_t k = (ctx.range_from + hop - 1) / hop;
    if (ctx.range_from <= 0) k = 0;

    bool checked_dim = false;
    for (; k * hop < range_to && k * hop < ctx.total_frames; ++k) {
        const std::int64_t centre = k * hop;
        const std::int64_t lo = centre - half;

        for (std::int64_t i = 0; i < win; ++i) {
            std::int16_t v = 0;
            if (!ctx.Sample(lo + i, &v)) {
                *error = "span does not cover sample " + std::to_string(lo + i) +
                         " needed by frame " + std::to_string(k) +
                         "; context_samples too small";
                return false;
            }
            frame[i] = v;
        }

        xkl_quickspec(sp, frame);

        // Verify the channel count rather than trust it. SpectrogramChannels
        // predicts what makefbank will build; if that prediction is ever wrong
        // the layer's dim would disagree with the data and every consumer
        // would silently read a shifted image.
        if (!checked_dim) {
            if (sp->lenfltr != dim) {
                *error = "filter bank produced " + std::to_string(sp->lenfltr) +
                         " channels, layer declared " + std::to_string(dim);
                return false;
            }
            checked_dim = true;
        }

        for (int c = 0; c < dim; ++c) out[static_cast<std::size_t>(c)] = sp->fltr[c];
        sink.EmitFrame(centre, out.data(), dim);
    }

    sink.EndLayer();
    return true;
}

void RegisterSpectrogram(Registry& r) {
    AnalyzerSpec s;
    s.type            = "spectrogram";
    s.deps            = {"wave.pcm"};
    s.salient_params  = {"window_ms", "hop_ms", "sizfft"};
    s.salient_short   = {"w", "h", "n"};
    s.param_schema    = SpectrogramSchema();
    s.parse           = &ParseSpectrogram;
    s.layer_id        = &SpectrogramLayerId;
    s.context_samples = &SpectrogramContext;
    s.validate        = &ValidateSpectrogram;
    s.run             = &RunSpectrogramSpec;
    r.Add(std::move(s));
}

}  // namespace xkl::analysis
