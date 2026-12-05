#include "f0.h"

#include "xkl_spectrum.h"

#include <string>
#include <vector>

extern "C" {
#include "xklspec_types.h"
}

namespace xkl::analysis {
namespace {

struct F0ParamsBox : Params {
    F0Params p;
};

ParamsPtr ParseF0(const Json::Value& v, std::string* error) {
    auto box = std::make_unique<F0ParamsBox>();

    if (v.isMember("window_ms")) {
        if (!v["window_ms"].isNumeric()) { *error = "window_ms must be a number"; return nullptr; }
        box->p.window_ms = v["window_ms"].asDouble();
    }
    if (v.isMember("hop_ms")) {
        if (!v["hop_ms"].isNumeric()) { *error = "hop_ms must be a number"; return nullptr; }
        box->p.hop_ms = v["hop_ms"].asDouble();
    }

    // Reject rather than clamp, as everywhere else here: a substituted window
    // answers a question nobody asked, and nothing in the output records that
    // the substitution happened.
    if (box->p.window_ms <= 0.0 || box->p.window_ms > 1000.0) {
        *error = "window_ms out of range (0, 1000]"; return nullptr;
    }
    // Bounded like the spectrogram's rather than like energy's: a hop longer
    // than the window SAMPLES the contour instead of covering it, which is
    // exactly what drawing a long file into a finite lane has to do.
    if (box->p.hop_ms <= 0.0 || box->p.hop_ms > 60000.0) {
        *error = "hop_ms must be in (0, 60000]"; return nullptr;
    }
    return box;
}

std::string F0LayerId(const Params& p, int rate) {
    const auto& s = static_cast<const F0ParamsBox&>(p).p;
    return "xkl.f0.v1"
           ".w" + std::to_string(F0WindowSamples(s, rate)) +
           ".h" + std::to_string(F0HopSamples(s, rate));
}

// Half a window either side, so a frame near a range edge is computed from
// real signal and analyze(range) matches analyze(whole)[range] at the seams.
std::int64_t F0Context(const Params& p, int rate) {
    return F0WindowSamples(static_cast<const F0ParamsBox&>(p).p, rate) / 2 + 1;
}

// Only decidable once the rate turns window_ms into samples, which is why this
// is a validate hook and not a check in ParseF0.
bool ValidateF0(const Params& p, int rate, std::string* error) {
    const auto& s = static_cast<const F0ParamsBox&>(p).p;
    const std::int64_t win = F0WindowSamples(s, rate);
    if (win <= 0) {
        *error = "window_ms resolves to 0 samples at " + std::to_string(rate) + " Hz";
        return false;
    }
    if (F0HopSamples(s, rate) <= 0) {
        *error = "hop_ms resolves to 0 samples at " + std::to_string(rate) + " Hz";
        return false;
    }
    if (win > XklSizfftFor(static_cast<int>(win))) {
        *error = "window of " + std::to_string(win) + " samples at " +
                 std::to_string(rate) + " Hz exceeds the 4096-point DFT ceiling; "
                 "shorten window_ms";
        return false;
    }
    return true;
}

bool RunF0Spec(const AnalysisCtx& ctx, const Params& p, LayerSink& sink,
               std::string* error) {
    const auto& box = static_cast<const F0ParamsBox&>(p);
    return RunF0(ctx, box.p, F0LayerId(p, ctx.sample_rate_hz), sink, error);
}

Json::Value F0Schema() {
    Json::Value schema;
    schema["type"] = "object";
    schema["additionalProperties"] = false;

    Json::Value props;

    Json::Value window;
    window["type"] = "number";
    window["default"] = 25.6;
    window["exclusiveMinimum"] = 0;
    window["description"] = "analysis window, milliseconds. The slice's 25.6, "
                            "not the spectrogram's 6.4: getf0 reads harmonic "
                            "spacing off a magnitude spectrum, and a wideband "
                            "window cannot resolve one";
    props["window_ms"] = window;

    Json::Value hop;
    hop["type"] = "number";
    hop["default"] = 10.0;
    hop["exclusiveMinimum"] = 0;
    hop["description"] = "grid spacing, milliseconds";
    props["hop_ms"] = hop;

    schema["properties"] = props;
    schema["description"] = "fundamental frequency contour: quickspec with "
                            "type_spec = DFT_MAG then getf0, on the absolute "
                            "grid. Frames carry Hz; 0 means UNVOICED, which is "
                            "a reading and not a missing value";
    return schema;
}

}  // namespace

std::int64_t F0WindowSamples(const F0Params& p, int rate) {
    return static_cast<std::int64_t>(p.window_ms * rate / 1000.0 + 0.5);
}
std::int64_t F0HopSamples(const F0Params& p, int rate) {
    return static_cast<std::int64_t>(p.hop_ms * rate / 1000.0 + 0.5);
}

bool RunF0(const AnalysisCtx& ctx, const F0Params& p,
           const std::string& layer_id, LayerSink& sink, std::string* error) {
    const int rate = ctx.sample_rate_hz;
    const std::int64_t win = F0WindowSamples(p, rate);
    const std::int64_t hop = F0HopSamples(p, rate);
    if (win <= 0 || hop <= 0) { *error = "window or hop resolves to 0 samples"; return false; }
    if (ctx.total_frames <= 0) { *error = "no signal"; return false; }

    const int sizfft = XklSizfftFor(static_cast<int>(win));
    if (win > sizfft) {
        *error = "window of " + std::to_string(win) +
                 " samples exceeds the 4096-point DFT ceiling";
        return false;
    }

    LayerSpec spec;
    spec.layer_id       = layer_id;
    spec.type           = "f0";
    spec.dim            = 1;
    spec.hop_samples    = hop;
    spec.window_samples = win;
    sink.BeginLayer(spec);

    // ~585 KB, allocated once for the run rather than per frame - same reason
    // as the spectrogram. Heap and per-call, so concurrent runs stay
    // independent, which is what the globals audit bought.
    std::vector<char> storage(sizeof(XSPECTRO), 0);
    XSPECTRO* sp = reinterpret_cast<XSPECTRO*>(storage.data());
    SetXklDefaultParams(sp);
    sp->spers     = static_cast<float>(rate);
    sp->sizwin    = static_cast<int>(win);
    sp->sizfft    = sizfft;
    sp->nsdftmag  = sizfft / 2;
    // DFT_MAG, not the displayed representation. xklspec.c calls getf0 only in
    // the option=='d' branch; the slice does the same and the fixture carries
    // dft_window_ms alongside smoothed_window_ms for exactly this reason.
    sp->type_spec = DFT_MAG;

    // One sample of lead-in. The legacy DFT forms iwave[j] - fdifcoef*iwave[j-1] for every
    // sample, first one included, and fdifcoef is 0 here, so the term is multiplied away; but
    // iwave[-1] is still read, which is outside a buffer that starts at the window.
    std::vector<short> storage_frame(static_cast<std::size_t>(win) + 1, 0);
    short* const frame = storage_frame.data() + 1;

    const std::int64_t half     = win / 2;
    const std::int64_t range_to = ctx.RangeEnd();

    // The grid is absolute: frame k is centred at k*hop from sample 0 of the
    // SOURCE, whatever range was asked for (C9).
    std::int64_t k = (ctx.range_from + hop - 1) / hop;
    if (ctx.range_from <= 0) k = 0;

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
        const std::int32_t hz = xkl_getf0(sp->fltr, sp->sizfft, static_cast<int>(sp->spers));
        sink.EmitFrame(centre, &hz, 1);
    }

    sink.EndLayer();
    return true;
}

void RegisterF0(Registry& r) {
    AnalyzerSpec s;
    s.type            = "f0";
    s.deps            = {"wave.pcm"};
    s.salient_params  = {"window_ms", "hop_ms"};
    s.salient_short   = {"w", "h"};
    s.param_schema    = F0Schema();
    s.parse           = &ParseF0;
    s.layer_id        = &F0LayerId;
    s.context_samples = &F0Context;
    s.validate        = &ValidateF0;
    s.run             = &RunF0Spec;
    r.Add(std::move(s));
}

}  // namespace xkl::analysis
