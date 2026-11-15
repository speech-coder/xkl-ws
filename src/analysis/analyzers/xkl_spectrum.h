#pragma once
//
// One spectral slice from the ported xkl analysis: quickspec plus getform.
//
// Shared by POST /spectral-slice and by tests/characterize.c, deliberately.
// The golden fixtures (tests/python/test_golden_motif_slices.py) prove that
// this setup reproduces the Motif application exactly - if the service set
// XSPECTRO up even slightly differently, that proof would say nothing about
// the service. One recipe, one place.
//
// The parameter defaults come from the original application, xkl.c:219-235,
// NOT from lsp.h - the two trees ship materially different values and
// src/core/xkl_core_config.c copied lsp.h's. Reproducing the Motif readings
// requires the application's own.
//
#include <cstdint>
#include <string>
#include <vector>

namespace xkl::analysis {

// The UI's four spectrum options. "Smoothed" is SPECTROGRAM, NOT CRIT_BAND -
// xkl.c:381-384 lists "s Smoothed spectrum" and "c Critical-band" as separate
// menu items, and the golden readings are the former.
enum class Representation { Smoothed, CriticalBand, Lpc, Dft };

bool ParseRepresentation(const std::string& name, Representation* out);
const char* RepresentationName(Representation r);

struct SliceResult {
    bool ok = false;
    std::string error;

    std::vector<float> spectrum;   // lenfltr values, dB (see below)
    int   f0_hz = 0;               // 0 is a real reading: unvoiced
    int   rms_db = 0;

    // A NEGATIVE frequency marks a HIDDEN formant, inferred from the
    // derivative rather than located as a peak; the UI renders it "*". The
    // magnitude is the estimate either way, so a consumer takes abs().
    std::vector<int> formant_hz;
    std::vector<int> formant_amp;

    int sizwin = 0;
    int sizfft = 0;
};

// Analyse one frame centred at `centre_sample`.
//
// fltr[] holds dB times ten upstream (xklspec.c:655 renders RMS as
// fltr[lenfltr]/10); the spectrum returned here is divided by ten, so it is
// dB in the units the UI shows and section 1.5 wants kept at full precision.
SliceResult AnalyseSlice(const std::int16_t* samples, std::int64_t total_frames,
                         int sample_rate_hz, std::int64_t centre_sample,
                         double window_ms, Representation rep);

}  // namespace xkl::analysis
