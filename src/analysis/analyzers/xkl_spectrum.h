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

// The one XSPECTRO recipe, shared rather than copied.
//
// The golden fixtures prove that THIS setup reproduces the Motif readings. A
// second analyzer setting the struct up its own way would be proved by
// nothing, and would drift the first time a default changed here. Declared as
// taking void* so callers need not pull in the legacy headers to see it; the
// argument is an XSPECTRO*.
void SetXklDefaultParams(void* xspectro);

// The DFT size this recipe uses for a window of `sizwin` samples.
//
// Exported because the F0 CONTOUR must choose the same one. getf0 reads a
// magnitude spectrum and finds its peak spacing, so the answer depends on the
// bin width: a contour that picked its own DFT size would disagree with the
// reading under the cursor at the same instant, in the one place a user can
// see both numbers at once. One rule, one place - the same argument as
// SetXklDefaultParams above.
//
// 4096 is the structural ceiling: hamm[4096], nfr[4096], dftmag[8448].
int XklSizfftFor(int sizwin);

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
    // What the LPC path actually ran with. Echoed rather than assumed: a
    // client that sent nothing still needs to know the order it got.
    int lpc_coefficients = 0;
};

// The LPC order: params[NC], "# of coefficients in analysis for LPC".
//
// The bounds and the default are the original application's own, from its
// parameter table (xkl.c:224):
//
//     {INT, "n", 2, 20, 14, "# of coefficients in analysis for LPC"}
//
// It is the predictor order handed to pcode(), so it sets how many resonances
// the model can have - roughly one per pair. Lowering it is how an analyst
// asks the envelope to commit to fewer formants; it does nothing at all to the
// other representations, which is why it is a parameter of the slice and not
// of the file.
constexpr int kLpcCoefficientsMin     = 2;
constexpr int kLpcCoefficientsMax     = 20;   // xklspec.h: MAX_LPC_COEFS
constexpr int kLpcCoefficientsDefault = 14;

// Analyse one frame centred at `centre_sample`.
//
// fltr[] holds dB times ten upstream (xklspec.c:655 renders RMS as
// fltr[lenfltr]/10); the spectrum returned here is divided by ten, so it is
// dB in the units the UI shows and section 1.5 wants kept at full precision.
//
// `lpc_coefficients` is ignored unless rep is Lpc. Passing it regardless keeps
// the signature one shape rather than two, and the manifest reports what was
// actually used so a caller never has to infer it.
SliceResult AnalyseSlice(const std::int16_t* samples, std::int64_t total_frames,
                         int sample_rate_hz, std::int64_t centre_sample,
                         double window_ms, Representation rep,
                         int lpc_coefficients = kLpcCoefficientsDefault);

}  // namespace xkl::analysis
