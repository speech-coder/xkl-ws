#pragma once
//
// energy.rms.v1 - short-time RMS in dB, one int32 per frame.
//
// The simplest analyzer that produces a layer, and therefore the one that
// proves the sink end to end. wave.pcm is simpler still but emits no rows at
// all: the waveform travels by URL, not as a layer (xkl-arrow-schema.md V2.0),
// which is what makes every other layer uniformly one-row-per-frame.
//
#include <cstdint>
#include <vector>

#include "layer_sink.h"

namespace xkl::analysis {

struct EnergyParams {
    double window_ms = 25.0;
    double hop_ms    = 10.0;
};

// Emits energy.rms.v1 over the whole signal. Frames sit on the absolute grid
// (C9): frame k is centred at k * hop_samples from sample 0.
void RunEnergy(const std::int16_t* samples, std::int64_t frames,
               int sample_rate_hz, const EnergyParams& p, LayerSink& sink);

}  // namespace xkl::analysis
