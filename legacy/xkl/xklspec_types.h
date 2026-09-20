/*  xklspec_types.h - numeric-only XSPECTRO for libxkl-core.
 *
 *  Derived from legacy/xkl/xspec_util.h:165-435. Field names, types and array
 *  dimensions are the originals so that the extracted analysis functions
 *  compile byte-identical to the upstream sources (see docs/port-xklspec.md
 *  Section 2). The Motif members of the original struct - Widget, Pixmap,
 *  Display and friends - are deliberately absent: no X11 may reach
 *  libxkl-core.
 *
 *  This header grows as the remaining functions are extracted. It currently
 *  carries what xkl_makefbank() needs (Section 3.1).
 *
 *  sizeof(XSPECTRO) is roughly 600 KB, dominated by pweight[NPMAX]. Allocate
 *  it, do not put it on the stack.
 */

#ifndef XKLSPEC_TYPES_H
#define XKLSPEC_TYPES_H

/* Dimensions, from xspec_util.h:109-111. NPMAX was raised from lspecto's
   32000 "to support larger DFT sizes (up to 4096)". */
#define NPMAX       256000
#define NFMAX       257
#define SIZCBSKIRT  200

/* Spectrum types, from xklspec.h:17-25. Identical to lspfbank.c:67-70. */
#define DFT_SPEC    0
#define CRIT_BAND   1
#define SPECTROGRAM 2
#define LPC_SPECT   3
#define AVG_SPECT   4

typedef enum {
    XKL_OK = 0,
    XKL_ERR_NPMAX_EXCEEDED = 1
} xkl_status;

typedef struct XSPECTRO {

    /* ---- analysis configuration ------------------------------------ */
    int type_spec;              /* flag for type of spectrum */
    int sizfft;                 /* Set here, max{usersizfft, sizwin} */
    int nsdftmag;               /* Set in KLSPEC */

    /* Eight fields the original XSPECTRO does not carry, because the xkl
       tree never held makefbank (docs/port-xklspec.md Section 3.1). Names
       and types follow the lspecto globals they replace. */
    int samrat;                 /* was srate[nwave] */
    int noutchan;               /* output channels; LPC_SPECT/AVG_SPECT path */
    int ffilt1;                 /* centre freq of first filter   (CRIT_BAND) */
    int ffilt2;                 /* centre freq of second filter  (CRIT_BAND) */
    int bw1000;                 /* filter bandwidth at 1000 Hz   (CRIT_BAND) */
    int bw0;                    /* bandwidth asymptote as f -> 0 (CRIT_BAND) */
    int flinlog;                /* linear-to-log transition freq (CRIT_BAND) */
    int bwspecto;               /* spectrogram filter bandwidth (SPECTROGRAM) */

    /* ---- filter bank, computed by xkl_makefbank() ------------------- */
    float cbskrt[SIZCBSKIRT];   /* skirt attenuation vs frequency */
    int   sizcbskirt;           /* # pts in cbskrt[] */
    int   nfr[4096];            /* Center freq (Hz) of output filters */
    int   savnfr[4096];         /* Center freq (Hz) of output filters */
    short nbw[NFMAX];           /* Bandwidths (Hz) of output filters */
    short pweight[NPMAX];       /* Weights of indiv. filter coefs */
    short nstart[NFMAX], ntot[NFMAX]; /* First sample contributing to filt */
    int   nchan;                /* cb */
    int   lenfltr, lensavfltr;

    /* ---- memoisation: "does the bank already match these params?" ---
       Was ten function-local statics in lspfbank.c:80-82. These and the
       filter-bank arrays above are a matched pair - see Section 3.1. */
    int oldsamrat, oldnsdftmag, oldbw1000, oldbw0, oldffilt1, oldffilt2;
    int oldbwspecto, oldflinlog;
    int current_filters;

    /* ---- diagnostics ------------------------------------------------
       libxkl-core may not print or exit, so the NPMAX overflow that was
       fprintf + exit(0) upstream reports through a status return plus the
       filter index it failed on. */
    int err_filter;

} XSPECTRO;

void       xkl_spectro_init(XSPECTRO *spectro);
xkl_status xkl_makefbank(XSPECTRO *spectro);

#endif /* XKLSPEC_TYPES_H */
