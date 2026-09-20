/*  xklfbank.c - critical-band / spectrogram filter bank.
 *
 *  Adapted from legacy/lspecto/lspfbank.c:78-234 (makefbank), originally
 *  "M A K E F B A N K . C  D.H. Klatt". The algorithm is unchanged; the edits
 *  are exactly the three the port required:
 *
 *    1. Signature. void makefbank(int) -> xkl_status xkl_makefbank(XSPECTRO *).
 *       xklspec.c calls the context-struct form; lspecto predates it. Renamed
 *       to xkl_makefbank so this links alongside lspfbank.o while the two
 *       paths are compared (docs/port-xklspec.md Section 3).
 *    2. State. The nine extern config globals, the six file-scope output
 *       arrays and the ten function-local statics all move into XSPECTRO.
 *       They move together by necessity: the statics assert that the arrays
 *       hold the bank for those parameters (Section 3.1).
 *    3. I/O. fprintf + exit(0) on NPMAX overflow becomes a status return.
 *
 *  cbskrt[] initialisation moved to xkl_spectro_init(); the "initskrt" static
 *  that guarded it is gone. The local sizcbskrt is left exactly as it was -
 *  it is NOT the same identifier as the struct's sizcbskirt (Section 3.1).
 */

#include <math.h>
#include "xklspec_types.h"

/*    Filter skirt attenuation vs frequency (down 3 dB in 6.4 dft mag
      samples (Gaussian shape vs linear freq, see Patterson 1976, JASA
      59, 640-654, Fig. 3).  Note skirt truncated when down 22 dB. */
static const float cbskrt_seed[100] = {
	 1.000,  .998,  .995,  .984,  .972,  .952,  .931,  .907,  .883,  .849,
	  .814,  .775,  .735,  .699,  .662,  .618,  .573,  .529,  .484,  .447,
	  .410,  .370,  .329,  .292,  .255,  .238,  .221,  .206,  .191,  .179,
	  .167,  .157,  .146,  .137,  .128,  .120,  .112,  .106,  .099,  .093,
	  .087,  .082,  .077,  .073,  .069,  .065,  .061,  .058,  .055,  .052,
	  .049,  .047,  .044,  .042,  .040,  .038,  .036,  .035,  .033,  .032,
	  .030,  .029,  .027,  .026,  .025,  .024,  .023,  .022,  .021,  .021,
	  .020,  .019,  .018,  .018,  .017,  .017,  .016,  .016,  .015,  .015,
	  .014,  .014,  .013,  .013,  .012,  .012,  .0115, .0113, .011,  .0105,
	  .010,  .0098, .0095, .0093, .009,  .0088, .0085, .0083, .008,  .0077
};

/*  Seed cbskrt[] and extend its tail, replacing lspfbank.c's one-shot
 *  "initskrt" static. The recurrence reads cbskrt[99], which it never writes,
 *  so upstream's repeated execution was idempotent - but it mutated a shared
 *  file-scope table, which a threaded service cannot do. Per-context here.
 */
void xkl_spectro_init(XSPECTRO *spectro)
{
    int np;

    for (np=0; np<100; np++) {
        spectro->cbskrt[np] = cbskrt_seed[np];
    }
/* Initialization to make filter skirts go down further (to 0.00062) */
    for (np=100; np<SIZCBSKIRT; np++) {
        spectro->cbskrt[np] = 0.975 * spectro->cbskrt[np-1];
    }
    spectro->sizcbskirt = SIZCBSKIRT;
    spectro->err_filter = -1;
}

xkl_status xkl_makefbank(XSPECTRO *spectro)
{
    int type_of_filters = spectro->type_spec;
    int np,i1,i3,nsmin,n1000,nfmax,sizcbskrt;
    float x2,xfmax,fcenter,bwcenter,bwscal,bwscale,xbw1000,xsdftmag,linlogfreq;
    double a,b,c,d,temp1,temp2;

/* See if any defining properties of the filters have changed */
    if ((spectro->samrat != spectro->oldsamrat)
     || (spectro->nsdftmag != spectro->oldnsdftmag)
     || (((spectro->bw1000 != spectro->oldbw1000)
     ||   (spectro->bw0 != spectro->oldbw0)
     ||   (spectro->flinlog != spectro->oldflinlog)
     ||   (spectro->ffilt1 != spectro->oldffilt1)
     ||   (spectro->ffilt2 != spectro->oldffilt2)) && (type_of_filters == CRIT_BAND) )
     || ((spectro->bwspecto != spectro->oldbwspecto) && (type_of_filters == SPECTROGRAM) )
     || (spectro->current_filters != type_of_filters)) {

        spectro->oldsamrat = spectro->samrat;
        spectro->oldnsdftmag = spectro->nsdftmag;
        spectro->oldbw1000 = spectro->bw1000;
        spectro->oldbw0 = spectro->bw0;
        spectro->oldflinlog = spectro->flinlog;
        spectro->oldffilt1 = spectro->ffilt1;
        spectro->oldffilt2 = spectro->ffilt2;
        spectro->oldbwspecto = spectro->bwspecto;
        spectro->current_filters = type_of_filters;

/*    Highest frequency in input dft magnitude array */
        nfmax = spectro->samrat >> 1;
        xfmax = nfmax;
        xsdftmag = spectro->nsdftmag;

        if ((type_of_filters == LPC_SPECT) || (type_of_filters == AVG_SPECT)) {
/*        Reset nfr[] */
            i3 = spectro->noutchan>>1;      /* For rounding up */
            for (i1=0; i1<spectro->noutchan; i1++) {
                spectro->nfr[i1] = ((i1 * nfmax) + i3) / spectro->noutchan;
            }
            return XKL_OK;
        }

        if (type_of_filters == CRIT_BAND) {
/*        Do not include samples below 80 Hz */
            nsmin = ((80*spectro->nsdftmag)/nfmax) + 1;
/*        Determine center frequencies of filters, use frequency spacing of
 *        equal increments in log(1+(f/flinlog)) */
            linlogfreq = (float) spectro->flinlog;
            temp1 = 1. + (spectro->ffilt1/linlogfreq);
            temp1 = log(temp1);
            temp2 = 1. + (spectro->ffilt2/linlogfreq);
            temp2 = log(temp2);
            a = temp2 - temp1;
            b = (temp1/a) - 1.;
            c = (xsdftmag*linlogfreq)/xfmax;
        }
        else {
            nsmin = 1;
        }
        n1000 = (1000*spectro->nsdftmag)/nfmax;
        xbw1000 = spectro->bw1000;
        xbw1000 = xbw1000/n1000;
        bwscal = (360.*xfmax)/xsdftmag;         /* 360 is a magic number */

        np = 0;
        spectro->nchan = 0;
        while (spectro->nchan < NFMAX) {

            if (type_of_filters == SPECTROGRAM) {
/*            Center frequency in Hz of filter i */
                fcenter = spectro->nchan;
/*            Bandwidth in Hz of filter i */
                bwcenter = spectro->bwspecto;
            }

            else {
/*            Center frequency in Hz of filter i */
                d = a*(b+spectro->nchan+1);
                fcenter = c * (exp(d) - 1.);

/*            Bandwidth in Hz of filter i */
                bwcenter = xbw1000*fcenter;
                if (bwcenter < spectro->bw0) {
                    bwcenter = spectro->bw0;
                }
            }
/*        See if done */
            if (fcenter >= xsdftmag) {
                break;
            }

/*        Center frequency and bandwidth in Hz of filter i */
            spectro->nfr[spectro->nchan] = ((fcenter*xfmax) / xsdftmag) + .5;
            spectro->nbw[spectro->nchan] = bwcenter;

/*        Find weights for each filter */
            spectro->nstart[spectro->nchan] = 0;
            spectro->ntot[spectro->nchan] = 0;
            bwscale = bwscal/(10.*spectro->nbw[spectro->nchan]);
            for (i1=nsmin; i1<spectro->nsdftmag; i1++) {
/*            Let x2 be difference between i1 and filter center frequency */
                x2 = fcenter - i1;
                if (x2 < 0) {
                    x2 = -x2;
                    sizcbskrt = SIZCBSKIRT;     /* Go down 22 dB on low side */
                }
                else sizcbskrt = SIZCBSKIRT>>1; /* Go down 32 dB on high side */
                i3 = x2 * bwscale;
                if (i3 < sizcbskrt) {
/*                Remember which was first dft sample to be included */
                    if (spectro->nstart[spectro->nchan] == 0) {
                        spectro->nstart[spectro->nchan] = i1;
                    }
/*                Remember pointer to weight for this dft sample */
                    spectro->pweight[np++] = i3;
                    if (np >= NPMAX) {
/*                    Upstream printed to stderr and called exit(0) - with a
                      zero status, reporting success to the shell. libxkl-core
                      may do neither. Too many filters, or bw's too wide. */
                        spectro->err_filter = spectro->nchan;
                        return XKL_ERR_NPMAX_EXCEEDED;
                    }
/*                Increment counter of number of dft samples in sum */
                    spectro->ntot[spectro->nchan]++;
                }
            }
            spectro->nchan++;
        }
/*    NCHAN is now set to be the total number of filter channels */
    }
    return XKL_OK;
}
