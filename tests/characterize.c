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

/* Legacy spectral analysis types, from lspecto/lsp.h:34-36. */
#define DFT_SPEC     0
#define SPECTO_SPEC  2
#define LPC_SPEC     3

/* Window sizes, from lspecto/lsp.h:85-89. */
#define SIZEWINDFT     299
#define SIZEWINSPECTO   64

/* Analysis config owned by src/core/xkl_core_config.c. */
extern int srate[2], nwave;
extern int sizwin, halfwin;
extern int noutchan;                 /* Number of pseudo-specto filters */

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
            "usage: %s <wavfile> <specto|dft|lpc|formants> [incr_samples]\n"
            "  writes CSV of the raw legacy analysis output to stdout\n",
            argv0);
}

int main(int argc, char **argv)
{
    float rate = 0.0f;
    int numSamples = 0, sizhalfwin, nw, i, incr, type, want_formants = 0;
    short *wave;
    const char *mode;

    if (argc < 3) { usage(argv[0]); return 2; }
    mode = argv[2];
    incr = (argc > 3) ? atoi(argv[3]) : 100;   /* 10 ms at 10 kHz */
    if (incr <= 0) { fprintf(stderr, "incr must be > 0\n"); return 2; }

    if (strcmp(mode, "specto") == 0)        { type = SPECTO_SPEC; sizwin = SIZEWINSPECTO; }
    else if (strcmp(mode, "dft") == 0)      { type = DFT_SPEC;    sizwin = SIZEWINDFT; }
    else if (strcmp(mode, "lpc") == 0)      { type = LPC_SPEC;    sizwin = SIZEWINDFT; }
    else if (strcmp(mode, "formants") == 0) { type = LPC_SPEC;    sizwin = SIZEWINDFT;
                                              want_formants = 1; }
    else { usage(argv[0]); return 2; }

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
    sizhalfwin = sizwin >> 1;

    fprintf(stderr, "%s: %d samples @ %d Hz, mode=%s sizwin=%d incr=%d\n",
            argv[1], numSamples, srate[nwave], mode, sizwin, incr);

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
