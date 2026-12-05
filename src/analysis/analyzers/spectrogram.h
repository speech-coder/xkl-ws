#pragma once
//
// xkl.spectrogram.v1 - the wideband spectrogram, one filter-bank frame per
// grid point.
//
// This is quickspec run with type_spec = SPECTROGRAM over the absolute grid,
// which is the same code path the "smoothed" spectral slice uses. That is not
// a convenience: the spectrogram and the slice must agree, because a user
// clicks a column of the one to read the other, and two implementations of the
// same analysis eventually disagree at the third decimal.
//
// The defaults are the original application's, from set_defaults() in
// xspec_util.c: a 6.4 ms window, a 1 ms hop and a 128-point DFT. That is a
// wideband spectrogram - short window, fine in time, coarse in frequency, so
// individual glottal pulses show as vertical striations - which is what a
// phonetician expects from xkl.
//
// Frames are dim = sizfft/2 channels of dB times ten, the units fltr[] carries
// upstream. Scaling to a grey ramp is the renderer's business and is not done
// here: minmag/maxmag are display parameters in the original too, adjusted
// live with ',' and '.', and baking them into the data would make the stored
// layer depend on how it happened to be looked at.
//
#include <cstdint>
#include <string>

#include "registry.h"

namespace xkl::analysis {

struct SpectrogramParams {
    double window_ms = 6.4;    // set_defaults: winms
    double hop_ms    = 1.0;    // set_defaults: msdelta
    int    sizfft    = 128;    // set_defaults: slice
};

std::int64_t SpectrogramWindowSamples(const SpectrogramParams& p, int rate);
std::int64_t SpectrogramHopSamples(const SpectrogramParams& p, int rate);

// Channels per frame. makefbank's SPECTROGRAM branch stops when
// `fcenter >= nsdftmag` and sets fcenter = nchan, so the bank ends up with
// exactly nsdftmag = sizfft/2 channels, bounded by NFMAX.
int SpectrogramChannels(const SpectrogramParams& p);

bool RunSpectrogram(const AnalysisCtx& ctx, const SpectrogramParams& p,
                    const std::string& layer_id, LayerSink& sink,
                    std::string* error);

void RegisterSpectrogram(Registry& r);

}  // namespace xkl::analysis
