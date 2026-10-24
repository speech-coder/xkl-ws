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

/* The xkl tree. Its header macro-renames every analysis entry point to xkl_*
   so both trees can live in one archive; undo that here, because this file
   also drives lspecto's getform() and getspec() under their own names. The
   xkl path is called through the xkl_ names explicitly. */
#include "xklspec_types.h"
#undef dft
#undef quickspec
#undef mkwnd
#undef mgtodb
#undef tilt
#undef getform
#undef testhidden
#undef zap_insig_peak
#undef makefbank
#undef getf0
#undef comb_filter

int  xkl_quickspec(XSPECTRO *spectro, short iwave[]);
void xkl_getform(XSPECTRO *spectro);
int  xkl_getf0(int dftmag[], int npts, int samrat);

/*
 * Defaults for spectro->params[], from the original application:
 * xkl/src/xkl_linux/xkl/xkl.c:219-235 (specParams[]). Not from lsp.h - the
 * two trees ship materially different values, and lsp.h's are what
 * src/core/xkl_core_config.c copied:
 *
 *      param            xkl.c   lsp.h
 *      F1 first CB cf     100     200
 *      F2 second CB cf    124     248
 *      B0 CB bw lowest     70     210
 *      B1 CB bw @1000     180     250
 *
 * Reproducing the Motif readings requires the application's own values.
 */
static void set_default_params(XSPECTRO *sp)
{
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
    sp->params[SD] = 512;   /* size of DFT                               */
    sp->params[KN] =  10;   /* ms either side of cursor averaged         */
}

/*
 * Initialise exactly as dofltr() does (xklspec.c:420-444) - the only record of
 * how quickspec expects to be set up:
 *
 *     sizwin   = winsize
 *     sizfft   = params[SD]
 *     nsdftmag = sizfft / 2
 *     require sizwin <= sizfft
 *     quickspec(spectro, &iwave[cursor - sizwin/2])
 */
/*
 * The DFT size must cover the window, and the window is set in milliseconds
 * against the file's own rate - so sizfft has to scale with the sample rate,
 * not sit at a constant.
 *
 * 25.6 ms is 256 samples at 10 kHz, 410 at 16 kHz, and 1129 at 44.1 kHz, so
 * a fixed DFT size cannot serve all three.
 *
 * xkl.c's specParams caps SD at 512. An earlier version of this comment called
 * that cap stale, on the grounds that xspec_util.h:109 raised NPMAX "to
 * support larger DFT sizes (up to 4096)" and xklspec.c's RCS log carries
 * "2002-06-13 tiede: support 4096 point FFT". THAT WAS WRONG. The cap is
 * load-bearing: above sizfft 512 the SPECTROGRAM path in quickspec read
 * nstart[NFMAX] out of bounds - see the PORT FIX note in
 * legacy/xkl/xklspec_analysis.c. 512 is exactly the largest value that kept it
 * in bounds, which is presumably why it is the cap.
 *
 * With that fixed and NFMAX raised, 4096 is the real ceiling, and it is
 * structural: hamm[4096], nfr[4096], and dftmag[8448] sized for "2*sizfft
 * (max 2*4096=8192, inclusive)".
 */
static int next_pow2_at_least(int n) {
    int v = 256;                 /* the smallest the legacy paths ever use */
    while (v < n && v < 4096) v <<= 1;
    return v;
}

static int qs_setup(XSPECTRO *sp, int type, int sizwin, float rate)
{
    set_default_params(sp);
    sp->spers     = rate;
    sp->sizwin    = sizwin;
    sp->sizfft    = next_pow2_at_least(sizwin);
    sp->type_spec = type;
    sp->nsdftmag  = sp->sizfft / 2;
    if (sp->sizwin > sp->sizfft) {
        fprintf(stderr,
                "window %d samples exceeds the 4096-point DFT ceiling "
                "(%.1f ms at %.0f Hz); shorten the window or lower the rate\n",
                sp->sizwin, sp->sizwin * 1000.0 / rate, (double) rate);
        return 0;
    }
    return 1;
}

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
 * CRIT_BAND is NOT what the Motif app labels "Smoothed spectrum". The UI menu
 * (xkl/xkl.c:381-384) lists them as separate items:
 *
 *     "s Smoothed spectrum"   -> dofltr(spectro, SPECTROGRAM, params[WS])
 *     "c Critical-band"       -> dofltr(spectro, CRIT_BAND,   params[WC])
 *
 * The FREQ/AMP peak list in the screenshots is the SMOOTHED spectrum, i.e.
 * SPECTROGRAM with the bandwidth in params[BS] - "Bandwidth of smoothed
 * spectrum filter". Verified: the qs/slice modes below reproduce every
 * reading in tests/fixtures/golden-motif-xkl.json exactly using SPECTROGRAM.
 *
 * getspec() has no CRIT_BAND branch, so a caller wanting that representation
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
        "  xkl-tree modes (quickspec, the representation the Motif app shows):\n"
        "    qs         smoothed spectrum   (SPECTROGRAM, the UI's 's' option)\n"
        "    qs-cb      critical band       (CRIT_BAND,   the UI's 'c' option)\n"
        "    qs-lpc     linear prediction   (LPC_SPECT)\n"
        "    qs-dft     raw DFT magnitude   (DFT_MAG)\n"
        "    qsformants peak list from the smoothed spectrum\n"
        "\n"
        "  slice mode - one analysis at an exact time, for golden comparison:\n"
        "    %s <wavfile> slice <t_ms> [window_ms] [rep]\n"
        "      rep: smoothed (default) | critband | lpc | dft\n"
        "      prints f0, rms and the peak list, all in the UI's units\n"
        "\n"
        "  window_ms overrides the default analysis window. It is converted to\n"
        "  samples using the file's own rate and clamped to the legacy limits\n"
        "  (256 for LPC/spectrogram paths, 512 for DFT); exceeding them makes\n"
        "  getspec() read past the buffer it filled.\n"
        "\n"
        "  writes CSV of the raw legacy analysis output to stdout\n",
        argv0, argv0);
}

/*
 * One analysis at an exact time, printed in the units the Motif UI shows.
 *
 * fltr[] holds dB times ten: xklspec.c:655 renders RMS as
 * `spectro->fltr[spectro->lenfltr]/10`. The peak amplitudes in foramp[] are on
 * the same scale, so both are divided by 10 here to line up with the readings
 * in tests/fixtures/golden-motif-xkl.json.
 *
 * A negative forfreq[] marks a HIDDEN formant - one inferred from the
 * derivative rather than located as a real peak. The UI prefixes those with
 * '*'; the fixture records them as "hidden": true. Take abs() for the value.
 */
static int run_slice(int argc, char **argv)
{
    XSPECTRO *sp;
    short *wave;
    float rate = 0.0f;
    double t_ms, window_ms = 25.6;
    int numSamples = 0, sizwin, cursor, firstsamp, i, f0, type = SPECTROGRAM;
    const char *rep = (argc > 5) ? argv[5] : "smoothed";

    if (argc < 4) { usage(argv[0]); return 2; }
    t_ms = atof(argv[3]);
    if (argc > 4) window_ms = atof(argv[4]);

    if      (strcmp(rep, "smoothed") == 0) type = SPECTROGRAM;
    else if (strcmp(rep, "critband") == 0) type = CRIT_BAND;
    else if (strcmp(rep, "lpc")      == 0) type = LPC_SPECT;
    else if (strcmp(rep, "dft")      == 0) type = DFT_MAG;
    else { fprintf(stderr, "unknown representation: %s\n", rep); return 2; }

    wave = getWavWaveform(argv[1], &rate, &numSamples, 0);
    if (wave == NULL) {
        fprintf(stderr, "could not read waveform: %s\n", argv[1]);
        return 1;
    }

    sizwin = (int) (window_ms * rate / 1000.0 + 0.5);
    cursor = (int) (t_ms * rate / 1000.0 + 0.5);

    /* 585 KB. Never on the stack. */
    sp = (XSPECTRO *) calloc(1, sizeof *sp);
    if (sp == NULL) { fprintf(stderr, "out of memory\n"); free(wave); return 1; }

    if (!qs_setup(sp, type, sizwin, rate)) { free(sp); free(wave); return 2; }

    firstsamp = cursor - sizwin / 2;
    if (firstsamp < 0 || firstsamp + sizwin > numSamples) {
        fprintf(stderr, "cursor %d too close to an end for a %d-sample window\n",
                cursor, sizwin);
        free(sp); free(wave); return 2;
    }

    fprintf(stderr,
            "%s: %d samples @ %.0f Hz, rep=%s t=%.2f ms (sample %d) "
            "sizwin=%d (%.2f ms) sizfft=%d\n",
            argv[1], numSamples, rate, rep, t_ms, cursor,
            sizwin, sizwin * 1000.0 / rate, sp->sizfft);

    /*
     * f0 comes from the DFT spectrum, not from the displayed representation.
     * xklspec.c computes it only in the `option == 'd'` branch (line 654), and
     * the UI's "Smoothed spectrum + DFT" mode ('S', line 340) runs savdft()
     * over the *same* window before dofltr() - which is why the fixture
     * records both dft_window_ms and smoothed_window_ms, at the same value.
     *
     * So: analyse twice over one window. DFT_MAG for f0, then the requested
     * representation for the peak list and RMS.
     */
    sp->type_spec = DFT_MAG;
    xkl_quickspec(sp, &wave[firstsamp]);
    f0 = xkl_getf0(sp->fltr, sp->sizfft, (int) sp->spers);

    sp->type_spec = type;
    xkl_quickspec(sp, &wave[firstsamp]);
    xkl_getform(sp);

    printf("t_ms,%.2f\n", t_ms);
    printf("f0_hz,%d\n", f0);
    printf("rms_db,%d\n", sp->fltr[sp->lenfltr] / 10);
    printf("index,freq_hz,amp,hidden\n");
    for (i = 0; i < sp->nforfreq; i++)
        printf("%d,%d,%d,%s\n", i,
               sp->forfreq[i] < 0 ? -sp->forfreq[i] : sp->forfreq[i],
               sp->foramp[i] / 10,
               sp->forfreq[i] < 0 ? "true" : "false");

    free(sp);
    free(wave);
    return 0;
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

    if (strcmp(mode, "slice") == 0)
        return run_slice(argc, argv);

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
         * Separately: the Motif application's "Smoothed spectrum" is not this
         * representation at all - it is SPECTROGRAM (see the note at the top).
         * It comes from xkl/xklspec.c, a separate implementation with its own
         * getform()/dft()/mkwnd(), not linked into lspecto. Use the qs or
         * slice modes for it.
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
