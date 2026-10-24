/*  xklspec_types.h - numeric-only XSPECTRO for libxkl-core.
 *
 *  Derived from legacy/xkl/xspec_util.h:165-435. Field names, types, array
 *  dimensions and comments are the originals, so the analysis functions
 *  extracted from xklspec.c compile byte-identical to upstream (see
 *  docs/port-xklspec.md Section 2).
 *
 *  Two categories of the original struct are deliberately absent:
 *    - Motif and X11 members (Widget, XImage, Dimension, Pixmap) - no X11 may
 *      reach libxkl-core;
 *    - display, file, PostScript and averaging state used only by functions on
 *      the do-not-port list (savfltr, xfltr/yfltr, avgtimes, history, ...).
 *
 *  sizeof(XSPECTRO) is roughly 600 KB, dominated by pweight[NPMAX]. Allocate
 *  it; do not put it on the stack.
 */

#ifndef XKLSPEC_TYPES_H
#define XKLSPEC_TYPES_H

/* Dimensions, from xspec_util.h:109-111. NPMAX was raised from lspecto's
   32000 "to support larger DFT sizes (up to 4096)". */
#define NPMAX       256000
/*  NFMAX bounds the filter bank. Upstream is 257, which is enough for the
    rates the legacy system used and not for 44.1 kHz.
    
    For SPECTROGRAM each channel is one DFT bin (makefbank sets fcenter =
    nchan), so the band covered is NFMAX * (rate/2) / nsdftmag:
    
        10 kHz, sizfft  256:  128 bins -> 5 kHz    = full Nyquist
        16 kHz, sizfft  512:  256 bins -> 8 kHz    = full Nyquist
        44.1 kHz, sizfft 2048: 257 bins -> 5.5 kHz = the bottom quarter
    
    Raising it is a no-op below 16 kHz - makefbank breaks on
    `fcenter >= nsdftmag` long before the bound - and is what lets a 44.1 kHz
    spectrogram cover its own signal. 2049 carries sizfft up to 4096.  */
#define NFMAX       2049
#define SIZCBSKIRT  200
#define MAX_INDEX   7

/* Spectrum types, from xklspec.h:17-25. Note the deliberate overlaps and
   xklspec.h's own warning, "DFT_SPEC is different in makefbank & quickspec":
   DFT_SPEC and DFT_MAG are both 0; AVG_SPEC, AVG_SPECT and DFT_MAG_NO_DB are
   all 4. Preserved as-is rather than tidied - the aliasing is load-bearing. */
#define DFT_SPEC        0
#define AVG_SPEC        4
#define TWOPI           6.283185307

#define DFT_MAG		0
#define CRIT_BAND	1
#define SPECTROGRAM	2
#define LPC_SPECT	3
#define AVG_SPECT       4
#define DFT_MAG_NO_DB	4
#define SPECTO_NO_DFT	5
#define MAX_LPC_COEFS	20

/*  Minimum value allowed as input to log conversion, to prevent
    quantization noise problems. xklspec.h:41. */
#define SUMMIN  .001

/*  Indices into spectro->params[]. xspec_util.h:59-76; see xkl.c. */
#define WC 0
#define WD 1
#define WS 2
#define WL 3
#define NC 4
#define FD 5
#define B0 6
#define B1 7
#define BS 8
#define F1 9
#define F2 10
#define FL 11
#define SG 12
#define NW 13
#define SD 14
#define KN 15

#define numSpecParams 16

/*  getf0's peak search. xklspec.h:34-36 - where they sit beside
    `static int fpeaks[MAXNPEAKS]`, a header-declared static giving every
    translation unit its own mutable copy. fpeaks is a local here, passed to
    comb_filter, so no copy is shared. */
#define UP		2
#define DOWN		1
#define MAXNPEAKS	50

/*  Diagnostics. libxkl-core may not print and may not exit: linked into the
    Drogon service, exit() would kill every in-flight request on every
    connection, not just the offending one, and lspecto's exit(0) would do it
    with a success status that a supervisor reads as a clean shutdown.

    So the C core records what happened and the C++ layer decides how to say
    it. No callback, no varargs, no formatting in C - and nothing shared
    between contexts. */

#define XKL_OK                    0
#define XKL_ERR_NPMAX_EXCEEDED    1   /* detail: filter index reached      */
#define XKL_ERR_WINDOW_SIZE       2   /* detail: the offending sizwin      */

#define XKL_WARN_LPC_SIGNIFICANCE 0x01  /* pcode reported ier != 0         */
#define XKL_WARN_MGTODB_NEGATIVE  0x02  /* nsum < 0, clamped to 0          */
#define XKL_WARN_MGTODB_TOO_BIG   0x04  /* nsum saturated                  */
#define XKL_WARN_MGTODB_TEMP      0x08  /* temp > 64, truncated            */

typedef struct XSPECTRO{
/*******************things from quickspec ****************/
        int type_spec;               /* flag for type of spectrum */

         int oldsizwin, oldwintype;/* does a new hamming window need
                                      to be calculated */
	 int sizfft;		/*Set here, max{usersizfft, sizwin} */

	 int sizwin,savsizwin;	/* # pts in time weighting window    */

	 int nsdftmag;		/* Set in KLSPEC */

/*    Arrays from MAKEFBANK.C */

/* cbskrt[] is NOT here: it is constant data, in xkl_cbskrt.h. */
        int nfr[4096];	        /* Center freq (Hz) of output filters */

	short nbw[NFMAX];	/* Bandwidths (Hz) of output filters */
	short pweight[NPMAX];	/* Weights of indiv. filter coefs    */
	int sizcbskirt;		/* # pts in cbskrt[]		     */
        int nchan;		/* cb		     */
        short nstart[NFMAX],ntot[NFMAX]; /*First sample contributing to filt*/
	int logoffset;
	float attenpersamp;

/*    No separate ffilt1/ffilt2/bw1000/bw0/flinlog/bwspecto/samrat fields:
      this tree's makefbank reads its configuration from params[B0,B1,BS,F1,
      F2,FL] and spers. That substitution IS the refactor - the lspecto
      globals became entries in the params array. */

/*    From GETFORM.C */

	int dfltr[257];			/* Spectral slope */

	int nforfreq;			/* number of formant freqs found   */
	int forfreq[16],foramp[16];	/* nchan and ampl of max in fltr[] */
	int valleyfreq[8],valleyamp[8];	/* nchan and ampl of min in fltr[] */

	int nmax_in_d;			/* number of maxima in deriv       */
	int ncdmax[8],ampdmax[8];	/* nchan and ampl of max in deriv  */
	int ncdmin[8],ampdmin[8];	/* nchan and ampl of min in deriv  */

	int hftot;			/* number of hidden formants found */
	int hiddenf[8],hiddena[8];	/* freq and ampl of hidden formant */

/* spectrum stuff */

        float hamm[4096];
        float dftmag[8448]; /* LPC path indexes up to 2*sizfft (max 2*4096=8192, inclusive) */
        int fltr[4098]; /* spectrum */ /* store RMS in last element */
        int lenfltr,lensavfltr;
	double denergy;

int params[16];            /* wc,wd,ws..etc. */

float  spers;                             /* samples per second 
                                             used in wave file*/

/*    No memoisation fields. lspecto's makefbank wrapped its whole body in a
      "have the defining properties changed?" guard backed by ten statics;
      this tree deleted that when it moved to the context struct, and
      rebuilds unconditionally. See docs/port-xklspec.md Section 3.1. */
	int initskrt;		/* reached only from a commented-out block;
				   present so the verbatim body compiles    */

/*    Per-context replacements for what upstream held in function-local
      statics. quickspec's first-difference pre-emphasis carries these
      between calls; as statics they were a data race between Drogon worker
      threads and a correctness bug across interleaved analyses. */
	float floatwlast;	/* was static in quickspec		     */
	float xfdcoef;		/* was static in quickspec		     */

/*    Diagnostics, replacing printf/exit. status holds the first error; the
      warning bits accumulate across a call and are cleared by the caller. */
	int status;
	int status_detail;
	int warnings;

} XSPECTRO;

/*  lspfbank.o also exports makefbank, and the two must link side by side
    while the trees are compared. Renaming through a macro rewrites the
    definition and all four call sites at once, so no function body is
    edited. */
#define makefbank      xkl_makefbank
#define getf0          xkl_getf0
#define comb_filter    xkl_comb_filter
#define dft            xkl_dft
#define quickspec      xkl_quickspec
#define mkwnd          xkl_mkwnd
#define mgtodb         xkl_mgtodb
#define tilt           xkl_tilt
#define getform        xkl_getform
#define testhidden     xkl_testhidden
#define zap_insig_peak xkl_zap_insig_peak

void makefbank(XSPECTRO *spectro);

/*  The eight analysis functions, extracted verbatim into
    xklspec_analysis.c. Declared here because several call each other before
    their definitions, and K&R-era code carried no prototypes. */
void dft(short iwave[],float win[],float *dftmag,int npts1,int npts2,
         int fdifcoef);
int  quickspec(XSPECTRO *spectro, short iwave[]);
void mkwnd(XSPECTRO *spectro);
int  mgtodb(long nsum, int usergainoffset, int *warnings);
int  tilt(int *infltr, int npts, int *outfltr);
void getform(XSPECTRO *spectro);
int  testhidden(XSPECTRO *spectro);
void zap_insig_peak(XSPECTRO *spectro);
int  getf0(int dftmag[], int npts, int samrat);
int  comb_filter(int npks, int fpeaks[]);

#endif /* XKLSPEC_TYPES_H */
