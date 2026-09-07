/*
 * xkl-ws: characterization harness for libxkl-core.
 *
 * Drives the legacy analysis routines over a waveform and writes their raw
 * numeric output to stdout as CSV. The point is to capture what the
 * *unmodified* legacy code produces, so that the global-state refactor
 * (docs/xkl-ws-implementation.md §3) can be verified to change nothing.
 *
 * Workflow:
 *     ./characterize wave.wav specto > fixtures/wave.specto.csv   # before refactor
 *     ...refactor...
 *     ./characterize wave.wav specto | diff - fixtures/wave.specto.csv
 *
 * The call sequence mirrors legacy/lspecto/lsp.c:461-476 and 628-663, which is
 * the only documentation of how these routines expect to be initialised:
 *
 *     nwave = 0; srate[nwave] = <rate>;
 *     sizwin = size_win_specto (64) or size_win_dft (299);
 *     sizhalfwin = sizwin >> 1;
 *     for (nw = 0; nw < nwtot; nw += incr)
 *         if (nw >= sizhalfwin && nw <= nwtot - sizhalfwin)
 *             getspec(&iwave[nw - sizhalfwin], type);
 *
 * NOT a correctness test - it asserts nothing about whether the numbers are
 * right, only that they do not change. Correctness against the original xkl
 * binary is M4's golden fixtures.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wavio.h"
#include "lspspec.h"
#include "lspformant.h"

/*
 * Legacy spectral representation types. lsp.h names three; lspfbank.c defines
 * the full set, and the two headers overlap only partially:
 *
 *   0  DFT_MAG / DFT_SPEC      raw DFT magnitude
 *   1  CRIT_BAND               critical-band "smoothed spectrum"
 *   2  SPECTROGRAM             wideband spectrogram (bwspecto = 300 Hz)
 *   3  LPC_SPECT               linear prediction
 *   4  AVG_SPECT / DFT_SPECT   averaged
 *
 * CRIT_BAND is what the Motif app labels "Smoothed spectrum", and it is the
 * representation its FREQ/AMP peak list is read from - see the screenshots in
 * xkl/src/xkl_linux/screenshots. getspec() has no branch for it, so the caller
 * must call makefbank(CRIT_BAND) itself; the tail of getspec() then sums the
 * DFT into whatever filter bank is current.
 */
#define DFT_SPEC     0
#define CRIT_BAND    1
#define SPECTO_SPEC  2
#define LPC_SPEC     3

/* Default window sizes, from lspecto/lsp.h:85-89. */
#define SIZEWINDFT     299
#define SIZEWINSPECTO   64

/*
 * Window bounds enforced by the legacy driver, and why they matter:
 *
 *   lsp.c:458   if (size_win_specto > 256) size_win_specto = 256;
 *   lsp.c:626   if (size_win_dft    > 512) size_win_dft    = 512;
 *
 * getspec() folds the waveform for SPECTROGRAM when the window exceeds 256 but
 * *truncates* it for LPC_SPECT - its inner loop fills dftmag[0..sizfft-1] with
 * sizfft = 256, then calls pcode(dftmag, sizwin, ...). With sizwin > 256, pcode
 * reads past what was just written and picks up values left over from a
 * previous call, because dftmag is file-scope.
 *
 * hamm[513] caps everything at 512 regardless.
 */
#define MAX_WIN_LPC  256
#define MAX_WIN_DFT  512

/* Analysis config owned by src/core/xkl_core_config.c. */
extern int srate[2], nwave;
extern int sizwin, halfwin;
extern int noutchan;                 /* Number of pseudo-specto filters */

void makefbank(int type_of_filters);  /* lspfbank.c */

/* Analysis outputs, owned by the legacy translation units. */
extern int fltr[];                   /* lspspec.c:75  - spectrum out */
extern int forfreq[], foramp[];      /* lspformant.c:32 */
extern int nforfreq;                 /* lspformant.c:31 */

/*
 * The valid length of fltr[] is noutchan, NOT nchan. All three branches at the
 * tail of getspec() (DFT_MAG, LPC_SPECT, and the critical-band/spectrogram
 * else-branch) loop `for (nch = 0; nch < noutchan; nch++) fltr[nch] = ...`.
 *
 * nchan is a different quantity, set only by makefbank(), which getspec() calls
 * for SPECTROGRAM and LPC_SPECT but not for DFT_MAG. Using it here silently
 * produced zero rows for the dft and lpc modes - i.e. a baseline that appeared
 * to pass while covering only the spectrogram path.
 */

static void usage(const char *argv0)
{
    fprintf(stderr,
        "usage: %s <wavfile> <mode> [incr_samples] [window_ms]\n"
        "\n"
        "  modes:\n"
        "    specto     wideband spectrogram   (SPECTROGRAM, default win 64 samples)\n"
        "    dft        raw DFT magnitude      (DFT_MAG,     default win 299 samples)\n"
        "    lpc        linear prediction      (LPC_SPECT)\n"
        "    formants   peak-picked formants from the LPC spectrum\n"
        "    critband, cbformants   rejected - see the note in the source\n"
        "\n"
        "  window_ms overrides the default analysis window. It is converted to\n"
        "  samples using the file's own rate and clamped to the legacy limits\n"
        "  (256 for LPC/spectrogram paths, 512 for DFT); exceeding them makes\n"
        "  getspec() read past the buffer it filled.\n"
        "\n"
        "  writes CSV of the raw legacy analysis output to stdout\n",
        argv0);
}

int main(int argc, char **argv)
{
    float rate = 0.0f;
    int numSamples = 0, sizhalfwin, nw, i, incr, type, want_formants = 0;
    int default_win, max_win, need_fbank = 0;
    double window_ms = 0.0;
    short *wave;
    const char *mode;

    if (argc < 3) { usage(argv[0]); return 2; }
    mode = argv[2];
    incr = (argc > 3) ? atoi(argv[3]) : 100;   /* 10 ms at 10 kHz */
    if (incr <= 0) { fprintf(stderr, "incr must be > 0\n"); return 2; }
    if (argc > 4) window_ms = atof(argv[4]);

    if (strcmp(mode, "specto") == 0) {
        type = SPECTO_SPEC; default_win = SIZEWINSPECTO; max_win = MAX_WIN_LPC;
    } else if (strcmp(mode, "critband") == 0 || strcmp(mode, "cbformants") == 0) {
        /*
         * Not supported by this code path, and it fails silently rather than
         * loudly, so refuse it explicitly.
         *
         * getspec() branches on SPECTROGRAM, DFT_MAG and LPC_SPECT only. There
         * is no CRIT_BAND branch, and sizfft is a *static* local, so on a
         * CRIT_BAND call it keeps whatever the previous call left - zero on the
         * first. mkwnd(hamm, sizwin, 0) and dft(..., sizfft = 0, ...) then
         * produce nothing: measured 0 non-zero values across 116,352 rows.
         *
         * The Motif application's "Smoothed spectrum" - the representation its
         * FREQ/AMP peak list is read from - comes from xkl/xklspec.c, which is
         * a separate implementation with its own getform()/dft()/mkwnd() and is
         * not linked into lspecto (confirmed by the build line in
         * screenshots/spectrum-slice-3.jpg). Reproducing the reference readings
         * therefore needs that code ported, not a flag here.
         */
        fprintf(stderr,
            "mode '%s' is not available: lspecto's getspec() has no CRIT_BAND\n"
            "branch, and would emit all zeros. The smoothed spectrum lives in\n"
            "xkl/xklspec.c, which is not part of libxkl-core. See the comment\n"
            "in tests/characterize.c and docs/xkl-ws-implementation.md C5.\n",
            mode);
        return 3;
    } else if (strcmp(mode, "dft") == 0) {
        type = DFT_SPEC;    default_win = SIZEWINDFT;    max_win = MAX_WIN_DFT;
    } else if (strcmp(mode, "lpc") == 0) {
        type = LPC_SPEC;    default_win = SIZEWINDFT;    max_win = MAX_WIN_LPC;
    } else if (strcmp(mode, "formants") == 0) {
        type = LPC_SPEC;    default_win = SIZEWINDFT;    max_win = MAX_WIN_LPC;
        want_formants = 1;
    } else {
        usage(argv[0]); return 2;
    }
    (void) need_fbank;

    /* getWavWaveform dispatches RIFF / AIFF / native Klatt containers - see
       legacy/common/wavio.c:99. swap=0: we are little-endian throughout. */
    wave = getWavWaveform(argv[1], &rate, &numSamples, 0);
    if (wave == NULL) {
        fprintf(stderr, "could not read waveform: %s\n", argv[1]);
        return 1;
    }

    nwave = 0;
    srate[nwave] = (int) rate;
    halfwin = 0;

    /* Window in samples depends on the file's rate, so it is resolved only
       after the header has been read. 25.6 ms is 410 samples at 16 kHz but
       256 at 10 kHz - the same request means different windows per file. */
    if (window_ms > 0.0) {
        sizwin = (int) (window_ms * srate[nwave] / 1000.0 + 0.5);
    } else {
        sizwin = default_win;
    }
    if (sizwin > max_win) {
        fprintf(stderr,
                "note: window %d samples (%.1f ms) exceeds the %d-sample limit "
                "for this path; clamping (see lsp.c:458,626)\n",
                sizwin, sizwin * 1000.0 / srate[nwave], max_win);
        sizwin = max_win;
    }
    if (sizwin < 16) { fprintf(stderr, "window too small: %d samples\n", sizwin); return 2; }
    sizhalfwin = sizwin >> 1;

    fprintf(stderr, "%s: %d samples @ %d Hz, mode=%s sizwin=%d (%.2f ms) incr=%d\n",
            argv[1], numSamples, srate[nwave], mode, sizwin,
            sizwin * 1000.0 / srate[nwave], incr);

    if (want_formants) {
        printf("t_samples,nforfreq,index,freq,amp\n");
    } else {
        printf("t_samples,noutchan,index,value\n");
    }

    for (nw = 0; nw < numSamples; nw += incr) {
        if (nw < sizhalfwin || nw > numSamples - sizhalfwin)
            continue;

        getspec(&wave[nw - sizhalfwin], type);

        if (want_formants) {
            getform();
            for (i = 0; i < nforfreq; i++)
                printf("%d,%d,%d,%d,%d\n", nw, nforfreq, i, forfreq[i], foramp[i]);
        } else {
            for (i = 0; i < noutchan; i++)
                printf("%d,%d,%d,%d\n", nw, noutchan, i, fltr[i]);
        }
    }

    free(wave);
    return 0;
}
