/* Equivalence harness: the lspecto tree against the xkl tree.
 *
 * Same filter bank, two eras. lspecto reads nine config globals and writes
 * six file-scope arrays; xkl reads spectro->params[] plus spers and writes
 * the same six as struct fields. This drives both from one set of values and
 * compares the outputs entry by entry.
 *
 * The parameter mapping is the substitution that IS the refactor:
 *
 *     lspecto global          xkl field
 *     ffilt1                  params[F1]
 *     ffilt2                  params[F2]
 *     bw1000                  params[B1]
 *     bw0                     params[B0]
 *     bwspecto                params[BS]
 *     flinlog                 params[FL]
 *     srate[nwave]            spers        (float, not int)
 *     noutchan                lenfltr      (LPC_SPECT / AVG_SPECT path only)
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "xklspec_types.h"

/* xklspec_types.h renames the xkl makefbank through a macro so it can link
   beside lspfbank.o. Undo that here so both names are reachable: plain
   makefbank() is lspecto's, xkl_makefbank() is the ported one. */
#undef makefbank
#undef getf0
#undef comb_filter
void makefbank(int type_of_filters);        /* lspecto/lspfbank.c:78   */
void xkl_makefbank(XSPECTRO *spectro);      /* xkl/xklspec.c:1609      */
int  getf0(int dftmag[], int npts, int samrat);      /* lspecto        */
int  xkl_getf0(int dftmag[], int npts, int samrat);  /* xkl            */

/* lspecto side: config globals from src/core/xkl_core_config.c */
extern int srate[], nwave, nsdftmag, noutchan;
extern int ffilt1, ffilt2, bw1000, bw0, bwspecto, flinlog;

/* lspecto file-scope outputs. SHORT is #defined to int in lspfbank.c. */
extern int nchan;
extern int nbw[], nfr[], nstart[], ntot[], pweight[];

static XSPECTRO s;
static int failures, compared;

static void cmp(const char *what, int mode, int rate, int nsd, int i,
                long a, long b)
{
    compared++;
    if (a != b) {
        if (failures < 12)
            printf("  MISMATCH mode=%d rate=%d nsd=%d %s[%d]: lspecto=%ld xkl=%ld\n",
                   mode, rate, nsd, what, i, a, b);
        failures++;
    }
}

static void run(int mode, int rate, int nsd)
{
    int i, np_total = 0, before = failures;

    srate[0] = rate; nwave = 0; nsdftmag = nsd; noutchan = 128;
    ffilt1 = 200; ffilt2 = 248; bw1000 = 250; bw0 = 210;
    bwspecto = 300; flinlog = 700;

    memset(&s, 0, sizeof s);
    s.spers = (float) rate;
    s.nsdftmag = nsd;
    s.lenfltr = 128;              /* xkl's stand-in for noutchan here */
    s.params[F1] = 200; s.params[F2] = 248;
    s.params[B1] = 250; s.params[B0] = 210;
    s.params[BS] = 300; s.params[FL] = 700;
    s.type_spec = mode;

    makefbank(mode);              /* lspecto */
    xkl_makefbank(&s);            /* xkl     */

    if (mode == LPC_SPECT || mode == AVG_SPECT) {
        for (i = 0; i < noutchan; i++)
            cmp("nfr", mode, rate, nsd, i, nfr[i], s.nfr[i]);
    } else {
        cmp("nchan", mode, rate, nsd, 0, nchan, s.nchan);
        for (i = 0; i < nchan && i < s.nchan; i++) {
            cmp("nfr",    mode, rate, nsd, i, nfr[i],    s.nfr[i]);
            cmp("nbw",    mode, rate, nsd, i, nbw[i],    s.nbw[i]);
            cmp("nstart", mode, rate, nsd, i, nstart[i], s.nstart[i]);
            cmp("ntot",   mode, rate, nsd, i, ntot[i],   s.ntot[i]);
            np_total += ntot[i];
        }
        for (i = 0; i < np_total; i++)
            cmp("pweight", mode, rate, nsd, i, pweight[i], s.pweight[i]);
    }
    printf("  mode=%d rate=%5d nsd=%4d  nchan=%3d/%3d  %s\n",
           mode, rate, nsd, nchan, s.nchan,
           failures == before ? "identical" : "DIFFERS");
}

/* --- f0 estimation -------------------------------------------------------
   Both trees take (dftmag[], npts, samrat) and return an f0 in Hz, so they
   compare directly. The spectra are synthetic: a harmonic series at a known
   f0, plus the degenerate cases that decide the early exits. */

static int dftmag[4096];

static void spectrum_harmonic(int npts, int samrat, int f0, int amp)
{
    int n, h, bin;
    for (n = 0; n < npts; n++) dftmag[n] = 10;
    for (h = 1; h <= 20; h++) {
        bin = (h * f0 * npts) / samrat;
        if (bin > 0 && bin < npts - 1) {
            dftmag[bin-1] = amp / 2;
            dftmag[bin]   = amp;
            dftmag[bin+1] = amp / 2;
        }
    }
}

/* The two trees disagree on units, deliberately and in the source:
 *
 *     lspecto  f0_estimate = (sum_f * 10) / sum_nharm;   / * Ten times f0 * /
 *     xkl      f0_estimate =  sum_f       / sum_nharm;
 *
 * So lspecto reports tenths of a Hz and xkl reports Hz. Because each divides
 * before the other would multiply, 10*xkl is not exactly lspecto - integer
 * truncation loses up to 9 in the last place - but lspecto/10 == xkl holds.
 * Asserting that keeps the known difference documented while still catching
 * any divergence that is not this one. */
static void run_f0(const char *what, int npts, int samrat)
{
    int a, b;
    a = getf0(dftmag, npts, samrat);      /* tenths of a Hz */
    b = xkl_getf0(dftmag, npts, samrat);  /* Hz             */
    compared++;
    if (a / 10 != b) {
        printf("  MISMATCH getf0 %-22s npts=%d rate=%d: lspecto=%d (=%d Hz) xkl=%d\n",
               what, npts, samrat, a, a / 10, b);
        failures++;
    } else {
        printf("  getf0 %-22s npts=%4d rate=%5d -> %4d Hz  agrees (lspecto %d)\n",
               what, npts, samrat, b, a);
    }
}

static void f0_cases(void)
{
    int rates[2], f0s[4], r, f, npts = 256;
    char label[64];
    rates[0] = 10000; rates[1] = 16000;
    f0s[0] = 100; f0s[1] = 150; f0s[2] = 220; f0s[3] = 320;

    for (r = 0; r < 2; r++)
        for (f = 0; f < 4; f++) {
            sprintf(label, "harmonic f0=%d", f0s[f]);
            spectrum_harmonic(npts, rates[r], f0s[f], 900);
            run_f0(label, npts, rates[r]);
        }

    /* flat: no peaks at all */
    { int n; for (n = 0; n < npts; n++) dftmag[n] = 100; }
    run_f0("flat spectrum", npts, 10000);

    /* low energy: ampmax < 200 forces f0 = 0 */
    spectrum_harmonic(npts, 10000, 150, 150);
    run_f0("low energy", npts, 10000);

    /* samrat <= 0 is xkl-only, deliberately.
     *
     * lspecto's getf0 assigns nmax only inside `if (samrat > 0)`, prints in
     * the else, and then falls through to `for (n=1; n<nmax; n++)` reading
     * dftmag[n]. With nmax uninitialised that walks off the array: measured
     * here as a SEGV, not a wrong answer. So it is not called - there is no
     * defined behaviour to compare against.
     *
     * The port returns 0, this codebase's convention for "no f0 reading". */
    spectrum_harmonic(npts, 10000, 150, 900);
    {
        int b = xkl_getf0(dftmag, npts, 0);
        compared++;
        if (b != 0) {
            printf("  MISMATCH getf0 samrat=0: xkl=%d, expected 0\n", b);
            failures++;
        } else {
            printf("  getf0 %-22s npts=%4d rate=%5d -> %4d Hz  "
                   "(xkl only: lspecto SEGVs)\n", "samrat = 0", npts, 0, b);
        }
    }
}

int main(void)
{
    int modes[3], rates[2], nsds[2], m, r, n;
    modes[0] = CRIT_BAND; modes[1] = SPECTROGRAM; modes[2] = LPC_SPECT;
    rates[0] = 10000; rates[1] = 16000;
    nsds[0] = 128; nsds[1] = 256;

    for (m = 0; m < 3; m++)
        for (r = 0; r < 2; r++)
            for (n = 0; n < 2; n++)
                run(modes[m], rates[r], nsds[n]);

    printf("\n");
    f0_cases();

    printf(failures ? "\nFAIL: %d of %d values differ\n"
                    : "\nOK: all %d compared values identical\n",
           failures ? failures : compared, compared);
    return failures != 0;
}
