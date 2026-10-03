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
#define NFMAX       257
#define SIZCBSKIRT  200
#define MAX_INDEX   7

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

typedef struct XSPECTRO{
/*******************things from quickspec ****************/
        int type_spec;               /* flag for type of spectrum */

         int oldsizwin, oldwintype;/* does a new hamming window need
                                      to be calculated */
	 int sizfft;		/*Set here, max{usersizfft, sizwin} */

	 int sizwin,savsizwin;	/* # pts in time weighting window    */

	 int nsdftmag;		/* Set in KLSPEC */

/*    Arrays from MAKEFBANK.C */

/* Defines shape of pseudo-Gaus filt */
        float cbskrt[SIZCBSKIRT];
        int nfr[4096];	        /* Center freq (Hz) of output filters */

	short nbw[NFMAX];	/* Bandwidths (Hz) of output filters */
	short pweight[NPMAX];	/* Weights of indiv. filter coefs    */
	int sizcbskirt;		/* # pts in cbskrt[]		     */
        int nchan;		/* cb		     */
        short nstart[NFMAX],ntot[NFMAX]; /*First sample contributing to filt*/
	int logoffset;
	float attenpersamp;

/*    Configuration MAKEFBANK.C reads, which the original XSPECTRO does not
      carry because this tree never held the function - see Section 3.1.
      Names and types follow the lspecto globals they replace. */
	int samrat;		/* was srate[nwave]			     */
	int noutchan;		/* output channels; LPC_SPECT/AVG_SPECT path  */
	int ffilt1;		/* CB filter 1 center freq		     */
	int ffilt2;		/* CB filter 2 center freq		     */
	int bw1000;		/* CB filter bandwidth at 1000 Hz	     */
	int bw0;		/* CB filters minimum bandwidth		     */
	int flinlog;		/* Freq at which cb goes from linear to log  */
	int bwspecto;		/* Spectrogram filters bandwidth	     */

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

/*    Memoisation for the filter bank: "does the bank already match these
      parameters?". Was ten function-local statics in lspfbank.c:80-82. These
      and the filter-bank arrays above are a matched pair - Section 3.1. */
	int oldsamrat, oldnsdftmag, oldbw1000, oldbw0, oldffilt1, oldffilt2;
	int oldbwspecto, oldflinlog;
	int current_filters;

/*    Diagnostics. libxkl-core may not print or exit, so the NPMAX overflow
      that was fprintf + exit(0) upstream reports through a status return plus
      the filter index it failed on. */
	int err_filter;

} XSPECTRO;

void       xkl_spectro_init(XSPECTRO *spectro);
xkl_status xkl_makefbank(XSPECTRO *spectro);

#endif /* XKLSPEC_TYPES_H */
