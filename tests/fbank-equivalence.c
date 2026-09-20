/* Equivalence harness: lspecto makefbank() vs ported xkl_makefbank().
   Same config in, outputs compared value by value. */
#include <stdio.h>
#include <string.h>
#include "xklspec_types.h"

/* lspecto side: config globals live in xkl_core_config.c */
extern int srate[], nwave, nsdftmag, noutchan;
extern int ffilt1, ffilt2, bw1000, bw0, bwspecto, flinlog;
void makefbank(int type_of_filters);

/* lspecto file-scope outputs. SHORT is #defined to int in lspfbank.c. */
extern int nchan;
extern int nbw[], nfr[], nstart[], ntot[], pweight[];

static XSPECTRO s;
static int failures;

static void cmp(const char *what, int mode, int rate, int nsd,
                int i, long a, long b)
{
    if (a != b) {
        if (failures < 12)
            printf("  MISMATCH mode=%d rate=%d nsd=%d %s[%d]: lspecto=%ld ported=%ld\n",
                   mode, rate, nsd, what, i, a, b);
        failures++;
    }
}

static void run(int mode, int rate, int nsd)
{
    int i, np_total = 0;

    srate[0] = rate; nwave = 0; nsdftmag = nsd; noutchan = 128;
    ffilt1 = 200; ffilt2 = 248; bw1000 = 250; bw0 = 210;
    bwspecto = 300; flinlog = 700;

    s.samrat = rate; s.nsdftmag = nsd; s.noutchan = 128;
    s.ffilt1 = 200; s.ffilt2 = 248; s.bw1000 = 250; s.bw0 = 210;
    s.bwspecto = 300; s.flinlog = 700;
    s.type_spec = mode;

    makefbank(mode);
    if (xkl_makefbank(&s) != XKL_OK) {
        printf("  ported returned error at filter %d\n", s.err_filter);
        failures++;
        return;
    }

    if (mode == LPC_SPECT || mode == AVG_SPECT) {
        for (i = 0; i < noutchan; i++)
            cmp("nfr", mode, rate, nsd, i, nfr[i], s.nfr[i]);
        printf("  mode=%d rate=%5d nsd=%4d  nfr[0..%d) compared\n",
               mode, rate, nsd, noutchan);
        return;
    }

    cmp("nchan", mode, rate, nsd, 0, nchan, s.nchan);
    for (i = 0; i < nchan; i++) {
        cmp("nfr",    mode, rate, nsd, i, nfr[i],    s.nfr[i]);
        cmp("nbw",    mode, rate, nsd, i, nbw[i],    s.nbw[i]);
        cmp("nstart", mode, rate, nsd, i, nstart[i], s.nstart[i]);
        cmp("ntot",   mode, rate, nsd, i, ntot[i],   s.ntot[i]);
        np_total += ntot[i];
    }
    for (i = 0; i < np_total; i++)
        cmp("pweight", mode, rate, nsd, i, pweight[i], s.pweight[i]);

    printf("  mode=%d rate=%5d nsd=%4d  nchan=%3d  pweight=%6d compared\n",
           mode, rate, nsd, nchan, np_total);
}

int main(void)
{
    int modes[3], rates[2], nsds[2], m, r, n;
    modes[0] = CRIT_BAND; modes[1] = SPECTROGRAM; modes[2] = LPC_SPECT;
    rates[0] = 10000; rates[1] = 16000;
    nsds[0] = 128; nsds[1] = 256;

    xkl_spectro_init(&s);

    for (m = 0; m < 3; m++)
        for (r = 0; r < 2; r++)
            for (n = 0; n < 2; n++)
                run(modes[m], rates[r], nsds[n]);

    printf(failures ? "\nFAIL: %d mismatches\n" : "\nOK: outputs identical\n",
           failures);
    return failures != 0;
}
