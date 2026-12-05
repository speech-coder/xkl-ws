#pragma once
//
// xkl.f0.v1 - the fundamental frequency contour.
//
// Until this existed, F0 was available at ONE instant only: the spectral slice
// computes it as a by-product (xkl_spectrum.cpp), so the UI could show a
// reading under the cursor and nothing else. There was no contour, because
// nothing ever ran getf0 over a grid.
//
// It is the same computation, over the absolute grid (C9): a DFT magnitude
// spectrum per frame, then getf0 on it. Deliberately the same, and sharing
// XklSizfftFor with the slice, because a user reads the contour and the
// cursor's F0 in the same glance - two implementations would disagree at some
// instant and there would be no way to tell which was right.
//
// The window default is the SLICE's 25.6 ms rather than the spectrogram's
// 6.4 ms. getf0 finds the spacing of harmonics in a magnitude spectrum, and a
// 6.4 ms window at 10 kHz is 64 samples - far too coarse in frequency to
// resolve a harmonic series at all. A wideband window is right for a
// spectrogram and useless for pitch; they are different analyses that happen
// to share a transform.
//
// Frames carry Hz as an integer, and ZERO IS A READING - unvoiced, not
// missing. That is the single most important thing about this layer: a
// consumer that treats 0 as a null will draw a pitch contour through silence,
// and one that treats it as a pitch will draw it at the bottom of the lane.
// It must break the line.
//
#include <cstdint>
#include <string>

#include "registry.h"

namespace xkl::analysis {

struct F0Params {
    // The slice's window, so the contour and the cursor's reading agree.
    double window_ms = 25.6;
    // 10 ms, matching energy's default hop: the two lanes are read stacked and
    // a contour on a different grid than the level beneath it is harder to
    // read than either alone.
    double hop_ms = 10.0;
};

std::int64_t F0WindowSamples(const F0Params& p, int rate);
std::int64_t F0HopSamples(const F0Params& p, int rate);

bool RunF0(const AnalysisCtx& ctx, const F0Params& p,
           const std::string& layer_id, LayerSink& sink, std::string* error);

void RegisterF0(Registry& r);

}  // namespace xkl::analysis
