#include "xkl_spectrum.h"

#include <cstdio>
#include <cstring>
#include <vector>

extern "C" {
#include "xklspec_types.h"
}

namespace xkl::analysis {

// The DFT size must cover the window, and the window is set in milliseconds
// against the file's own rate - so it scales with the rate rather than sitting
// at a constant. 4096 is the structural ceiling: hamm[4096], nfr[4096], and
// dftmag[8448] sized for 2*sizfft.
int XklSizfftFor(int n) {
    int v = 256;
    while (v < n && v < 4096) v <<= 1;
    return v;
}

namespace {

void SetDefaultParamsImpl(XSPECTRO* sp) {
    sp->params[NC] =  14;   /* # coefficients for LPC                    */
    sp->params[FD] =   0;   /* first difference; pre-emphasis if = 100   */
    sp->params[B0] =  70;   /* bandwidth of CB filter at lowest freq     */
    sp->params[B1] = 180;   /* bandwidth of CB filter at 1000 Hz         */
    sp->params[BS] = 300;   /* bandwidth of smoothed spectrum filter     */
    sp->params[F1] = 100;   /* centre frequency of first CB filter       */
    sp->params[F2] = 124;   /* centre frequency of second CB filter      */
    sp->params[FL] = 700;   /* freq at which CB goes from linear to log  */
    sp->params[SG] = 450;   /* spectrum gain in dB times 10              */
    sp->params[NW] =   1;   /* use window if = 1                         */
    sp->params[SD] = 512;   /* size of DFT (overridden below per rate)   */
    sp->params[KN] =  10;   /* ms either side of cursor averaged         */
}

int TypeSpecFor(Representation r) {
    switch (r) {
        case Representation::Smoothed:     return SPECTROGRAM;
        case Representation::CriticalBand: return CRIT_BAND;
        case Representation::Lpc:          return LPC_SPECT;
        case Representation::Dft:          return DFT_MAG;
    }
    return SPECTROGRAM;
}

}  // namespace

void SetXklDefaultParams(void* xspectro) {
    SetDefaultParamsImpl(reinterpret_cast<XSPECTRO*>(xspectro));
}

bool ParseRepresentation(const std::string& name, Representation* out) {
    if (name == "smoothed")      { *out = Representation::Smoothed;     return true; }
    if (name == "critband")      { *out = Representation::CriticalBand; return true; }
    if (name == "lpc")           { *out = Representation::Lpc;          return true; }
    if (name == "dft")           { *out = Representation::Dft;          return true; }
    return false;
}

const char* RepresentationName(Representation r) {
    switch (r) {
        case Representation::Smoothed:     return "smoothed";
        case Representation::CriticalBand: return "critband";
        case Representation::Lpc:          return "lpc";
        case Representation::Dft:          return "dft";
    }
    return "smoothed";
}

SliceResult AnalyseSlice(const std::int16_t* samples, std::int64_t total_frames,
                         int sample_rate_hz, std::int64_t centre_sample,
                         double window_ms, Representation rep,
                         int lpc_coefficients) {
    SliceResult out;

    const int sizwin = static_cast<int>(
        window_ms * sample_rate_hz / 1000.0 + 0.5);
    if (sizwin < 16) { out.error = "window too small"; return out; }

    const std::int64_t first = centre_sample - sizwin / 2;
    if (first < 0 || first + sizwin > total_frames) {
        out.error = "cursor too close to an end for a " +
                    std::to_string(sizwin) + "-sample window";
        return out;
    }

    // ~585 KB. Heap, never the stack - and one per call, which is what makes
    // concurrent slices safe now that the analysis carries no globals.
    std::vector<char> storage(sizeof(XSPECTRO), 0);
    XSPECTRO* sp = reinterpret_cast<XSPECTRO*>(storage.data());

    SetDefaultParamsImpl(sp);
    // After the defaults, which set params[NC] to the original's 14. Clamped
    // rather than rejected here because the route validates first and reports
    // a 400; this is the last line of defence for a direct caller.
    if (lpc_coefficients < kLpcCoefficientsMin) lpc_coefficients = kLpcCoefficientsMin;
    if (lpc_coefficients > kLpcCoefficientsMax) lpc_coefficients = kLpcCoefficientsMax;
    sp->params[NC] = lpc_coefficients;
    out.lpc_coefficients = lpc_coefficients;

    sp->spers    = static_cast<float>(sample_rate_hz);
    sp->sizwin   = sizwin;
    sp->sizfft   = XklSizfftFor(sizwin);
    sp->nsdftmag = sp->sizfft / 2;
    if (sp->sizwin > sp->sizfft) {
        out.error = "window " + std::to_string(sizwin) +
                    " samples exceeds the 4096-point DFT ceiling";
        return out;
    }

    // f0 comes from the DFT spectrum, not the displayed representation:
    // xklspec.c calls getf0 only in the option=='d' branch, and the UI's
    // "Smoothed spectrum + DFT" mode runs savdft() over the SAME window first.
    // That is why the fixture carries both dft_window_ms and
    // smoothed_window_ms at one value.
    sp->type_spec = DFT_MAG;
    xkl_quickspec(sp, const_cast<short*>(samples + first));
    out.f0_hz = xkl_getf0(sp->fltr, sp->sizfft, static_cast<int>(sp->spers));

    sp->type_spec = TypeSpecFor(rep);
    xkl_quickspec(sp, const_cast<short*>(samples + first));
    xkl_getform(sp);

    out.rms_db = sp->fltr[sp->lenfltr] / 10;
    out.spectrum.reserve(static_cast<std::size_t>(sp->lenfltr));
    for (int i = 0; i < sp->lenfltr; ++i)
        out.spectrum.push_back(static_cast<float>(sp->fltr[i]) / 10.0f);

    for (int i = 0; i < sp->nforfreq; ++i) {
        out.formant_hz.push_back(sp->forfreq[i]);   // sign preserved: hidden
        out.formant_amp.push_back(sp->foramp[i] / 10);
    }

    out.sizwin = sp->sizwin;
    out.sizfft = sp->sizfft;
    out.ok = true;
    return out;
}

}  // namespace xkl::analysis

// C shim, so tests/characterize.c (which is C, and must stay C because it
// compiles the K&R legacy sources) can call the same recipe the service uses.
extern "C" int xkl_slice_c(const short* samples, long long total_frames,
                           int sample_rate_hz, long long centre_sample,
                           double window_ms, const char* representation,
                           float* spectrum_out, int spectrum_cap,
                           int* lenfltr_out, int* f0_out, int* rms_out,
                           int* formant_hz_out, int* formant_amp_out,
                           int* nformants_out, char* error_out, int error_cap) {
    xkl::analysis::Representation rep;
    if (!xkl::analysis::ParseRepresentation(representation, &rep)) {
        std::snprintf(error_out, error_cap, "unknown representation: %s",
                      representation);
        return 0;
    }
    const xkl::analysis::SliceResult r = xkl::analysis::AnalyseSlice(
        samples, total_frames, sample_rate_hz, centre_sample, window_ms, rep);
    if (!r.ok) {
        std::snprintf(error_out, error_cap, "%s", r.error.c_str());
        return 0;
    }
    const int n = static_cast<int>(r.spectrum.size());
    *lenfltr_out = n;
    for (int i = 0; i < n && i < spectrum_cap; ++i) spectrum_out[i] = r.spectrum[i];
    *f0_out  = r.f0_hz;
    *rms_out = r.rms_db;
    *nformants_out = static_cast<int>(r.formant_hz.size());
    for (std::size_t i = 0; i < r.formant_hz.size() && i < 16; ++i) {
        formant_hz_out[i]  = r.formant_hz[i];
        formant_amp_out[i] = r.formant_amp[i];
    }
    return 1;
}
