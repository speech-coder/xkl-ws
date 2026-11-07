#pragma once
//
// energy.rms.v1 - short-time RMS in dB, one int32 per frame.
//
// The simplest analyzer that produces a layer, and therefore the one that
// proves the sink and the range machinery end to end. wave.pcm is simpler
// still but emits no rows: the waveform travels by URL, not as a layer
// (xkl-arrow-schema.md V2.0).
//
#include <cstdint>
#include <string>

#include "registry.h"

namespace xkl::analysis {

struct EnergyParams {
    double window_ms = 25.0;
    double hop_ms    = 10.0;
};

// Emits frames on the absolute grid whose centres fall in the context's
// range. Returns false if the span does not cover the signal the range needs -
// a planner error, never silently padded.
bool RunEnergy(const AnalysisCtx& ctx, const EnergyParams& p,
               const std::string& layer_id, LayerSink& sink,
               std::string* error);

std::int64_t EnergyWindowSamples(const EnergyParams& p, int rate);
std::int64_t EnergyHopSamples(const EnergyParams& p, int rate);

}  // namespace xkl::analysis
