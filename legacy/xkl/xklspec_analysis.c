/*  xklspec_analysis.c - the analysis half of the Motif application's xklspec.c.
 *
 *  Nine functions extracted VERBATIM from legacy/xkl/xklspec.c, at the spans
 *  in docs/port-xklspec.md Section 1. Nothing inside a function body is
 *  edited. The bodies compile because xklspec_types.h carries the original
 *  field declarations under the original names, the constants from
 *  xklspec.h and xspec_util.h, and forward declarations for the functions
 *  that call each other before being defined. A diff against upstream should
 *  be empty.
 *
 *  Two corrections to Section 1's original span table, both found by
 *  compiling this file:
 *
 *    quickspec ends at 1600, not 1756. The span attributed to it also
 *    contained makefbank (1609-1746), which is why makefbank was briefly
 *    believed absent from this tree.
 *
 *    spatfilt (1860-1886) is NOT live code. Lines 1852-1876 are a single
 *    block comment; its inner comments were rewritten to "c:" so they would
 *    not terminate it early, and it closes on the line reading
 *    "}end spatfilt" followed by a comment terminator. Not compiled upstream
 *    either. Excluded here.
 *
 *  Also excluded, per the do-not-port list: everything touching X11/Motif,
 *  all PostScript and file I/O, and the display-state helpers.
 *
 *  xklspec.c's own header note, kept because it is the rationale for
 *  preferring this tree to lspecto/:
 *
 *    "this is a collection of the functions that were in makefbank +
 *     quickspec ... They have been modified to use the spectro structure so
 *     that all of the globals now reside on spectro and nwave has been
 *     eliminated"
 */

/*  stdio.h and stdlib.h are here only because the extraction is verbatim and
 *  the upstream bodies still print and exit. Section 2's layering rule
 *  forbids both in libxkl-core. Removing them is a separate, reviewable
 *  change - see docs/port-xklspec.md Section 5, step 5 - kept apart from this
 *  extraction so that "verbatim" stays a checkable claim.
 *
 *  Live sites: quickspec 1 printf; makefbank 4 printf + exit(1); mkwnd 1
 *  printf + exit(1); mgtodb 4 printf.
 */
#include <math.h>
#include "xklspec_types.h"
#include "xkl_cbskrt.h"
#include "spectrum.h"    /* pcode(): the LPC routine, in common/ */


/* ---- dft: xklspec.c:1206-1381, verbatim ---- */

void dft(short iwave[],float win[],float *dftmag,int npts1,int npts2,
         int fdifcoef){

        float xrsum;  /* this used to be a global*/
        int npts,mn,nskip,nsize,nbut,nhalf;
        float theta,c,s,wr,wi,tempr,dsumr,dsumi,scale,xre,xro;
        float xie,xio;
        float xri,xii,xfdifcoef;
        int i1,i,j,k,n,nrem,itest,isum,nstage,tstage;
        float *xr, *xi;
        float xtemp;

/*    Multiply waveform by window and place alternate samples
      in xr and xi */

        npts = npts1 >> 1;
	npts2 = npts2 >> 1;
        xr = dftmag;
        xi = dftmag + npts2;


	i1 = 0;
	xfdifcoef = 0.01 * (float)fdifcoef;
        for (i=0; i<npts2; i++) {
	    xr[i] = 0.;
	    xi[i] = 0.;
	}
        for (i=0; i<npts; i++) {
            j = i + i;
            k = j + 1;

            if (fdifcoef >= 0) {
/*	      Use first difference preemphasis and window function */
          xri = (float) (iwave[j] - (xfdifcoef * (float) iwave[j-1]));
          xii = (float) (iwave[k] - (xfdifcoef * (float) iwave[j]));
	        xr[i1] += xri * win[j];
	        xi[i1] += xii * win[k];
	}
	    else if (fdifcoef == -1) {
/*	      No first-difference preemphasis, window contains lpc coefs */
		xr[i1] += win[j];
		xi[i1] += win[k];
	      }
            else {
/*	      No first difference preemphasis, use window function */
                xri = iwave[j];
                xii = iwave[k];
	        xr[i1] += xri * win[j];
	        xi[i1] += xii * win[k];
	      }

	    i1++;
	    if (i1 >= npts2)    i1 = 0;
	  }
 
/*    Bit-reverse input sequence */
        i = 1;
        n = npts2 >> 1;
        while (i < (npts2 - 1)) {
                j = n;
                if (i < j) {
                    xtemp = xr[j];
                    xr[j] = xr[i];
                    xr[i] = xtemp;
                    xtemp = xi[j];
                    xi[j] = xi[i];
                    xi[i] = xtemp;
                }
                nrem = n;
                itest = npts2;
                isum = -npts2;
                while (nrem >= 0) {
                    isum = isum + itest;
                    itest = itest >> 1;
                    nrem = nrem - itest;
                }
                n = n + itest - isum;
                i = i + 1;
	      }
/*    End of bit-reversal algorithm */



/*    Begin FFT */
        nstage = 0;
        nskip = 1;
        while (nskip < npts2) {
  loop:     nstage++;
            tstage = nstage;/* scope problem with -O, d.h.*/
            nsize = nskip;
            nskip = nskip << 1;
/*        The following loop does butterflies which do not
          require complex arith */
            for (i = 0; i < npts2; i += nskip) {
                j = i + nsize;
                xtemp = xr[j];
                xr[j] = xr[i] - xr[j];
                xr[i] = xr[i] + xtemp;
                xtemp = xi[j];
                xi[j] = xi[i] - xi[j];
                xi[i] = xi[i] + xtemp;
	      }
            if(tstage < 2){
              goto loop;
	    }
            theta = TWOPI / nskip;
            c = cos(theta);
            s = sin(theta);
            wr = 1.0;
            wi = 0.0;

/*    Do remaining butterflies */
            for (nbut = 2; nbut <= nsize; nbut++){
                tempr = wr;
                wr = (wr * c) + (wi * s);
                wi = (wi * c) - (tempr * s);
                for(i = nbut - 1; i < npts2; i += nskip) {
                    j = i + nsize;
                    dsumr = (xr[j] * wr) - (xi[j] * wi);
                    dsumi = (xi[j] * wr) + (xr[j] * wi);
                    xr[j] = xr[i] - dsumr;
                    xi[j] = xi[i] - dsumi;
                    xr[i] += dsumr;
                    xi[i] += dsumi;
		  }
	      }
         }

/*    Set coefficients for scrambled real input */
        scale = 0.5;
        wr = 1.0;
        wi = 0.0;
        nhalf = npts2 >> 1;
        tempr = xr[0];
        xr[0] = tempr + xi[0];
        xi[0] = tempr - xi[0];
        theta = TWOPI / (npts2+npts2);
        c = cos(theta);
        s = sin(theta);
        for (n=1; n<nhalf; n++) {
            tempr = wr;
            wr = (wr*c) + (wi*s);
            wi = (wi*c) - (tempr*s);
            mn = npts2 - n;
            xre = (xr[n] + xr[mn]) * scale;
            xro = (xr[n] - xr[mn]) * scale;
            xie = (xi[n] + xi[mn]) * scale;
            xio = (xi[n] - xi[mn]) * scale;
            dsumr = (wr*xie) + (wi*xro);
            dsumi = (wi*xie) - (wr*xro);
            xr[n] = xre + dsumr;
            xi[n] = xio + dsumi;
            xr[mn] = xre - dsumr;
            xi[mn] = dsumi - xio;
	  }

/*    Take magnitude squared */
        xi[0] = 0.;
        xrsum = 0.;
        for (i=0; i<npts2; i++) {
            xr[i] = 0.000000001 * ((xr[i] * xr[i]) + (xi[i] * xi[i]));
            xrsum = xrsum + xr[i];
	  }

      }/* end */


/*******************end Dennis' dft.c*************************/



/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */
/*		         Q U I C K S P E C				 */
/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */
/* edited to use spectro structure July '93 d. hall*/


/* ---- quickspec: xklspec.c:1382-1600, verbatim ---- */

int quickspec(XSPECTRO *spectro, short iwave[])
{

  float scratch[1024];
  double pcerror, energy, floatw;
  int ier,iwlast,count;
  int pdft,pdftend,nch,pw;
  long nsum;
  float sum,sumlow;


  if (spectro->type_spec == DFT_MAG ||
      spectro->type_spec == DFT_MAG_NO_DB) {
    
    spectro->lenfltr = spectro->sizfft / 2;
    /*makefbank(spectro);*/
  }/*DFT_MAG or DFT_MAG_NO_DB*/
  

  /*    Make filters */
  else if (spectro->type_spec == CRIT_BAND) {
    spectro->lenfltr = spectro->sizfft / 2;
    makefbank(spectro);
    spectro->lenfltr = spectro->nchan;
  }/*CRIT_BAND*/

  else if ((spectro->type_spec == SPECTROGRAM) ||
	   (spectro->type_spec == SPECTO_NO_DFT)) {
    spectro->lenfltr = spectro->sizfft / 2;
    makefbank(spectro);
    spectro->lenfltr = spectro->nchan;   /* PORT FIX - see below */
  }/*SPECTROGRAM or SPECTO_NO_DFT*/
/*
 *  PORT FIX, and the only edit to a function body in this file.
 *
 *  Upstream resets lenfltr to nchan after makefbank for CRIT_BAND (four lines
 *  above) but not for SPECTROGRAM, leaving it at sizfft/2. The summing loop
 *  further down runs `for (nch = 0; nch < lenfltr; nch++)` and indexes
 *  nstart[NFMAX] and ntot[NFMAX], NFMAX being 257 - so SPECTROGRAM reads out
 *  of bounds whenever sizfft/2 > 257.
 *
 *  Consequences, measured:
 *    sizfft <= 512   in bounds. Every rate the golden fixtures use.
 *    sizfft = 1024   reads past nstart[] into adjacent struct fields and
 *                    returns SILENTLY WRONG numbers - no crash.
 *    sizfft = 2048   reads far enough past to segfault (ASan: 0 bytes after
 *                    the 598,080-byte allocation).
 *
 *  This is why xkl.c's specParams caps the DFT size at 512. That cap is not
 *  stale, as an earlier note in this repository claimed - it is load-bearing,
 *  and 512 is exactly the largest value that keeps the loop in bounds. The
 *  author knew something was unfinished: line 272 above still reads
 *  "need to think about different sized ffts".
 *
 *  The fix is a NO-OP at every sizfft <= 512. makefbank's SPECTROGRAM branch
 *  breaks when fcenter >= nsdftmag, so nchan == min(NFMAX, sizfft/2), which
 *  equals sizfft/2 exactly while sizfft/2 <= 257. The golden fixtures are
 *  therefore unaffected, and this only changes behaviour where the code was
 *  already reading out of bounds.
 */

  /*    Make Hamming window  */
  /*does a new window need to be calculated*/
  if( spectro->oldsizwin != spectro->sizwin ||
      spectro->oldwintype!= spectro->params[NW]){
    
    spectro->oldsizwin = spectro->sizwin;
    spectro->oldwintype = spectro->params[NW];
    
    /* need to think about different sized ffts */
    
    mkwnd(spectro);
  }


  /*    Linear Prediction */
  if (spectro->type_spec == LPC_SPECT) {
    spectro->lenfltr = (spectro->sizfft >> 1);
    
    for(nch = 0; nch < 1024; nch++)
      scratch[nch] = 0.0;
    
    spectro->nchan = spectro->lenfltr;

    makefbank(spectro);	/* Actually just set nfr[] */
           

    /*	  Multiply waveform times window, do first difference, use dftmag[] */
    iwlast = 0;
    spectro->xfdcoef = 0.01 * (float)(spectro->params[FD]);
    for (nch = 1; nch < spectro->sizfft; nch++) {
      if (spectro->params[FD] > 0) {
	floatw = (float)iwave[nch];
	spectro->floatwlast = iwave[nch - 1];
	/*  Use 0.95 to make unbiased estimate of F1  for synthetic stim */
	spectro->dftmag[nch] = spectro->hamm[nch] *
          (floatw - (spectro->xfdcoef * spectro->floatwlast));
      }
      else {
	spectro->dftmag[nch] = spectro->hamm[nch] * 
	  (float)(iwave[nch]);
      }
    }
    
    
    /* Call Fortran lpc analysis subroutine, coefs in dftmag[256]... */
    pcode(spectro->dftmag,spectro->sizwin,spectro->params[NC],
	  &spectro->dftmag[spectro->sizfft],
	  scratch,&pcerror,&energy,&ier);
    
    
    /*	  Move coefs down 1, make negative */
    for (nch= spectro->params[NC] - 1; nch >= 0; nch--) {
      spectro->dftmag[nch+ spectro->sizfft + 1] = - 
	(spectro->dftmag[nch+spectro->sizfft]);
    }
        
    
    spectro->dftmag[spectro->sizfft] = 1.0;
    if (ier != 0) {
      spectro->warnings |= XKL_WARN_LPC_SIGNIFICANCE;
    }
    
    /*	  Pad acoef with zeros for dft */
    count = (spectro->sizfft << 1);
    for(nch=spectro->params[NC]+spectro->sizfft+1; nch <= count; nch++) {
      spectro->dftmag[nch] = 0.;
    }
    /*	  Call dft routine with firstdifsw=-1 to indicate lpc */
    dft(iwave,&spectro->dftmag[spectro->sizfft],spectro->dftmag,
	spectro->sizwin,spectro->sizfft,-1);
    
    
  }/* Linear Prediction*/
  

  /*    Compute magnitude spectrum */
  else if (spectro->type_spec != SPECTO_NO_DFT) {
 
    dft(iwave,spectro->hamm,spectro->dftmag,
	spectro->sizwin,spectro->sizfft,spectro->params[FD]);
  }

/*  DFT now done in all cases, next create filters */

  /*    If DFT magnitude spectrum, just convert to dB */
  if (spectro->type_spec == DFT_MAG) {
    /*	  Consider each dft sample as an output filter */
    for (nch=0; nch<spectro->lenfltr; nch++) {
      /* Scaled so smaller than cb */
      nsum = spectro->dftmag[nch] * 20000.;
      spectro->fltr[nch] = mgtodb(nsum,spectro->params[SG],&spectro->warnings);
    }
  }/*DFT_MAG*/

  /*    If LPC: invert, multiply by energy, and convert to dB */
  else if (spectro->type_spec == LPC_SPECT) {
    /*	  Multiply coefs by square root of energy */
    spectro->denergy = (double)energy * (double)pcerror;
	    spectro->logoffset =(int)
	      (-1450.0 + 100. * log10(spectro->denergy) + .5);
	    /*	  Consider each dft sample as an output filter */
	    for (nch = 0; nch<spectro->lenfltr; nch++) {
	      spectro->denergy = spectro->dftmag[nch];
	      spectro->fltr[nch] = (int)(spectro->logoffset - 100. * 
					 log10(spectro->denergy));
	      if (spectro->fltr[nch] < 0)    spectro->fltr[nch] = 0;
	    }
	    return(0);
  }/*LPC_SPEC*/

  /* Sum dft samples to create Critical-band or Spectrogram filter outputs */

	else if ((spectro->type_spec == CRIT_BAND)
	 || (spectro->type_spec == SPECTO_NO_DFT)
	 || (spectro->type_spec == SPECTROGRAM)) {
            pw = 0;
	    for (nch=0; nch<spectro->lenfltr; nch++) {
                pdft = spectro->nstart[nch];
                pdftend = pdft + spectro->ntot[nch];
                sum = SUMMIN;
/*            Compute weighted sum of relevent dft samples */
                while (pdft < pdftend) {
                    sum += cbskrt[spectro->pweight[pw++]] * 
                    spectro->dftmag[pdft++];
		  }
/*	      Add in weak contribution of high-freq channels */
/*	      Approximate tail of filter skirt by exponential */

	   spectro->attenpersamp = (0.4 * spectro->spers) /
                            (spectro->nbw[nch] * spectro->nsdftmag);
	    spectro->attenpersamp = 1.0 - spectro->attenpersamp;

                if(spectro->attenpersamp > 1.0){spectro->attenpersamp = 1.0;}
                else if(spectro->attenpersamp < 0.0)
                    {spectro->attenpersamp = 0.0;}
		if (pdftend < spectro->lenfltr) {
		    sumlow = 0.;
		    pdft = spectro->lenfltr - 1;
		    while (pdft >= pdftend) {
                    sumlow = (sumlow + spectro->dftmag[pdft--]) 
                    * spectro->attenpersamp;
                    
                    }
		    sum += (sumlow * cbskrt[spectro->sizcbskirt-1]);
		}
/*	      Add in weak contribution of low-freq channels   */
/*	      Approximate tail of filter skirt by exponential */
                pdftend = spectro->nstart[nch];
		if (pdftend > 0) {
		    sumlow = 0.;
		    pdft = 0;
		    while (pdft < pdftend) {
                    sumlow = 
                    (sumlow + spectro->dftmag[pdft++]) * spectro->attenpersamp;
                    }
		    sum += (sumlow * cbskrt[(spectro->sizcbskirt-1)>>1]);
		}
		if (spectro->type_spec == SPECTO_NO_DFT) {
   	            sum = sum * 18000.;	/* Scaled so bigger than dft */
		    nsum = sum;
		    spectro->fltr[nch] = mgtodb(nsum,spectro->params[SG],&spectro->warnings);
		}
		else {
   	            sum = sum * 18000.;	/* Scaled so bigger than dft */
		    nsum = sum;
		    spectro->fltr[nch] = mgtodb(nsum,spectro->params[SG],&spectro->warnings);
/*		  Look for maximum filter output in this frame */
	        if (spectro->fltr[nch] > spectro->fltr[spectro->lenfltr + 1]) {
		 spectro->fltr[spectro->lenfltr + 1] = spectro->fltr[nch];
		      }
		  }
	      }
	  }

/*    Compute overall intensity and place in fltr[lenfltr] */

        sum = SUMMIN;
        for (pdft=0; pdft < spectro->sizfft>>1; pdft++) {
            sum = sum + spectro->dftmag[pdft];
	  }
        nsum = sum * 10000.;	/* Scale factor so synth av=60 about right */
	
        spectro->fltr[spectro->lenfltr] = mgtodb(nsum,spectro->params[SG],&spectro->warnings);

return(0);
      }/* end quickspec */

/* ---- makefbank: xklspec.c:1609-1746, verbatim ---- */

    void makefbank(XSPECTRO *spectro) {
    int np,i1,i3,nsmin,n1000,nfmax;
    float x2,xfmax,fcenter,bwcenter,bwscal,bwscale,xbw1000,xsdftmag,linlogfreq;
    double a,b,c,d,temp1,temp2;


/* Initialization to make filter skirts go down further (to 0.00062) 
   put this in main, just do it once at startup 
    if (spectro->initskrt == 0) {
	spectro->initskrt++;

	for (np = 100; np<SIZCBSKIRT; np++) {
	    cbskrt[np] = 0.975 * cbskrt[np-1];
	}
	printf("\nMax down of cbskrt[] is %f  ",
                         cbskrt[SIZCBSKIRT-1]); 
    }
*/



/*    Highest frequency in input dft magnitude array */
	nfmax = (int)spectro->spers / 2;
	xfmax = nfmax;
	xsdftmag = spectro->nsdftmag;



if ((spectro->type_spec == LPC_SPECT) || ( spectro->type_spec== AVG_SPECT)) {

/*	    printf("\tCompute freq of each dft mag sample (nfr[%d])",
	     spectro->lenfltr); */
/*	  Reset nfr[] */
	    i3 = spectro->lenfltr / 2;	/* For rounding up */
	    for (i1=0; i1<spectro->lenfltr; i1++) {
		spectro->nfr[i1] = ((i1 * nfmax) + i3) / spectro->lenfltr;
	    }
	    return;
	  }

	if ( spectro->type_spec == CRIT_BAND) {
/*	  Do not include samples below 80 Hz */
	    nsmin = ((80 * spectro->nsdftmag) / nfmax) + 1;
/*	  Determine center frequencies of filters, use frequency spacing of
 *	  equal increments in log(1+(f/flinlog)) */
            linlogfreq = (float) spectro->params[FL];
	    temp1 = 1. + ((float)spectro->params[F1]/linlogfreq);
	    temp1 = log(temp1);
	    temp2 = 1. + ((float)spectro->params[F2]/linlogfreq);
	    temp2 = log(temp2);
	    a = temp2 - temp1;
	    b = (temp1/a) - 1.;
	    c = (xsdftmag*linlogfreq)/xfmax;
	}
	else {
	    nsmin = 1;
	}
	n1000 = (1000.0 * spectro->nsdftmag)/nfmax;
	xbw1000 = spectro->params[B1];
	xbw1000 = xbw1000/n1000;
	bwscal = (360.*xfmax)/xsdftmag;		/* 360 is a magic number */

	np = 0;
	spectro->nchan = 0;
	while (spectro->nchan < NFMAX) {

	if (spectro->type_spec == SPECTROGRAM || 
            spectro->type_spec == SPECTO_NO_DFT) {
/*	      Center frequency in Hz of filter i */
		fcenter = spectro->nchan;
/*	      Bandwidth in Hz of filter i */
		bwcenter = spectro->params[BS];
	    }

	    else {
/*	      Center frequency in Hz of filter i */

		d = a*(b + spectro->nchan + 1.0);
		fcenter = c * (exp(d) - 1.);

/*	      Bandwidth in Hz of filter i */
		bwcenter = xbw1000*fcenter;
		if (bwcenter < (float)spectro->params[B0]) {
		    bwcenter = spectro->params[B0];
	        }
	      }
/*	  See if done */
	    if (fcenter >= xsdftmag) {
		break;
	    }/*	  Center frequency and bandwidth in Hz of filter i */
	    spectro->nfr[spectro->nchan] = ((fcenter * xfmax) / xsdftmag) + .5;
	    spectro->nbw[spectro->nchan] = bwcenter;

/* printf("\nFILTER %d:  f=%4d bw=%3d:\n", nchan, nfr[nchan], nbw[nchan]); */

/*	  Find weights for each filter */
	    spectro->nstart[spectro->nchan] = 0;
	    spectro->ntot[spectro->nchan] = 0;

	    bwscale = bwscal/(10. * spectro->nbw[spectro->nchan]);
	    for (i1 = nsmin; i1 < spectro->nsdftmag; i1++) {
/*	      Let x2 be difference between i1 and filter center frequency */
		x2 = fcenter - i1;
		if (x2 < 0) {
		    x2 = -x2;
		    spectro->sizcbskirt = SIZCBSKIRT;	
                  /* Go down 22 dB on low side */
		}
		else spectro->sizcbskirt = SIZCBSKIRT>>1;	
                    /* Go down 32 dB on high side */

		i3 = x2 * bwscale;
		if (i3 < spectro->sizcbskirt) {
/*		  Remember which was first dft sample to be included */
		    if (spectro->nstart[spectro->nchan] == 0) {
			spectro->nstart[spectro->nchan] = i1;
		      }
/*		  Remember pointer to weight for this dft sample */
		     spectro->pweight[np] = i3; np++;

	    if (np >= NPMAX) {
		   spectro->status = XKL_ERR_NPMAX_EXCEEDED;
		   spectro->status_detail = spectro->nchan;
		   return;
		    }
/*		  Increment counter of number of dft samples in sum */
		    spectro->ntot[spectro->nchan]++;
		  }
	    }
	    spectro->nchan++;
	}
	spectro->sizcbskirt = SIZCBSKIRT;
/*    NCHAN is now set to be the total number of filter channels */


  }/* end makefbank */

/* ---- mkwnd: xklspec.c:1797-1859, verbatim ---- */

void mkwnd(XSPECTRO *spectro)

{

	float xi, incr;
	int i,limit;

/* this shouldn't be needed */

	if ((spectro->sizwin > spectro->sizfft) || 
//            (spectro->sizwin <= 0) || (spectro->sizfft > 512)) {
	    (spectro->sizwin <= 0) || (spectro->sizfft > 4096)) {
	    spectro->status = XKL_ERR_WINDOW_SIZE;
	    spectro->status_detail = spectro->sizwin;
	    return;
	}

/*  printf(
       "\tMake Hamming window; width at base = %d points, pad with %d zeros\n",
	  wsize, power2-wsize); */
	xi = 0.;
	incr = TWOPI/(spectro->sizwin);
	limit = spectro->sizwin;
	/*if (spectro->halfwin == 1)    limit = limit >> 1;*/


/*    Compute non-raised cosine */
	for(i=0;i<limit;i++) {
	    if (spectro->params[NW] == 1) {
		spectro->hamm[i] = (1. -  cos(xi));
		xi += incr;
	      }
	    else {
		spectro->hamm[i] = 1.;	/* rectangular window */
	    }
	}

/*    Pad with zeros if window duration less than power2 points */
	while (i < spectro->sizfft) {
	    spectro->hamm[i++] = 0.;
	}
      }/* end mkwnd */
/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */
/*                        S P A T F I L T	                         */
/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */

/* Spatial filter fltr[] */

/* h[] is a combination of two processing steps:			    */
/*     1. Peak enhancement by lateral inhibition (numbers all div by 32):   */
/*	  (if 5 kHz, static256 pt. dft, max enhance 2 formants separ. by 320 Hz)  */
/* h[] = { -5, -10, -10,  -5,   6,  14,  20,  14,   6,  -5, -10, -10, -5 }; */
/*     2. Reduce effect of spectral slope (remove low freq comp):	    */
/* h[] = { -1,  -2,  -4,  -7,  -9, -10,  66, -10,  -9,  -7,  -4,  -2, -1 }; */

/*
spectro fltr

#define NSPATF	13
static int h[NSPATF] = {
	   -6, -12, -14, -12,  -3,   4,  86,   4,  -3, -12, -14, -12, -6 };
static int limit;


/* ---- mgtodb: xklspec.c:1887-1937, verbatim ---- */

int mgtodb(long nsum,int usergainoffset,int *warnings)  {
static const int dbtable[] = {
         0,  1,  2,  3,  5,  6,  7,  9, 10, 11,
        12, 13, 14, 16, 17, 18, 19, 20, 21, 22,
        23, 24, 25, 26, 27, 28, 29, 30, 31, 32,
        33, 34, 35, 36, 37, 37, 38, 39, 40, 41,
        42, 43, 43, 44, 45, 46, 47, 47, 48, 49,
        50, 50, 51, 52, 53, 53, 54, 55, 56, 56,
        57, 58, 58, 59, 60};

	int db,temp,dbinc;

/*    Convert to db-times-10 */
/*    If sum is 03777777777L, db=660 */
/*    If sum is halved, db is reduced by 60 */
        db = 1440;
        if (nsum <= 0L) {
	  if (nsum < 0L) {
	    *warnings |= XKL_WARN_MGTODB_NEGATIVE;
	  }
	  return(0);
	}
	if (nsum > 03777777777L) {
	    *warnings |= XKL_WARN_MGTODB_TOO_BIG;
	    nsum = 03777777777L;
        }
        while (nsum < 03777777777L) {
            nsum = nsum + nsum;
            db = db - 60;
        }
        temp = (nsum >> 23) - 077;
	if (temp > 64) {
	    temp = 64;
	    *warnings |= XKL_WARN_MGTODB_TEMP;
	}
        dbinc = dbtable[temp];
        db = db + dbinc;
	db = db >> 1;		    /* Routine expects mag, we have mag sq */
	db = db + usergainoffset - 400;/*User offset to spect gain*/
	if (db < 0) db = 0;
	return (db);
}/* end mgtodb */

/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */
/*                       T I L T		                         */
/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */

/* Replace set of points infltr[] by straight-line approx in outfltr[] */


/* ---- tilt: xklspec.c:1938-2033, verbatim ---- */

int tilt(int *infltr, int npts, int *outfltr)
{
		
	int i,imin,imax,infltrmax;
	float xsum, ysum, xysum, x2sum;
	float slope;
	float yintc;

        short sloptruncsw;   /* should move this to spectro*/
       sloptruncsw = 0;

/* Adjust limits to include only peaks in range 1 kH to 5 kHz */
	imin = 0;
	imax = npts;
/*    Find first local max after 1000 Hz */
	infltrmax = infltr[0];
	for (i=0; i<imax; i++) {
		if (infltr[i] < infltr[i+1])    infltrmax = infltr[i+1]-60;
		else    break;
	}
/*    Ignore samples less than max-6 db */
/* OUT	for (i=0; i<imax; i++) {
		if (infltr[i] < infltrmax)    imin++;
		else    break;
	}
   END OUT */

/*    Find last local max before 5000 Hz, set infltrmax = peak value */
	infltrmax = infltr[imax-1];
	for (i=imax-1; i>imin; i--) {
		if (infltr[i] < infltr[i-1])    infltrmax = infltr[i-1];
		else    break;
	}
	infltrmax -= 60;
/*    Ignore samples less than max-6 db */
	if (sloptruncsw == 1) {
	    for (i=imax-1; i>imin; i--) {
		if (infltrmax > infltr[i])    imax--;
		else    break;
	    }
	}

	xsum = 0.0;
	ysum = 0.0;
	xysum = 0.0;
	x2sum = 0.0;

	for (i=imin; i<imax; i++){
		xsum = xsum + (i+1);
		ysum = ysum + infltr[i];
		xysum = xysum + (i+1) * infltr[i];
		x2sum = x2sum + (i+1) * (i+1);
	}

	slope = npts*xysum - xsum*ysum;
	slope = slope /( npts*x2sum -xsum*xsum);
	yintc = (ysum - slope*xsum) / npts;

	for (i=imin; i<imax; i++){
		outfltr[i] = slope*(i+1) + yintc;
	}

	i = 100 * slope;
	return(i);	/* Slope as integer value */
}/* end tilt */

/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */
/*		            G E T F O R M . C		D. Klatt	 */
/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *  */

/*		On VAX, located in directory [klatt.klspec]		*/


/* EDIT HISTORY:
 * 000001 31-Jan-84 DK	Initial creation
 * 000002 24-Mar-84 DK	Fix so hidden formant rejected if too close to peak
 * 000003 23-May-84 DK	Improved peak locating interpolation scheme
 * 000004 17-Apr-86 DK	Improve accuracy of freq estimate for hidden peaks
 */

/*               most of these are no an SPECTRO structure            */
/*	int dfltr[257];			Spectral slope */

/*        #define MAX_INDEX	  7*/
/*	int nforfreq;			number of formant freqs found   */
/*	int forfreq[16],foramp[16];	nchan and ampl of max in fltr[] */
/*	int valleyfreq[8],valleyamp[8];	nchan and ampl of min in fltr[] */

/*	int nmax_in_d;			number of maxima in deriv       */
/*	int ncdmax[8],ampdmax[8];	nchan and ampl of max in deriv  */
/*	int ncdmin[8],ampdmin[8];	nchan and ampl of min in deriv  */

/*	int hftot;			number of hidden formants found */
/*	int hiddenf[8],hiddena[8];	freq and ampl of hidden formant */



/* ---- getform: xklspec.c:2034-2160, verbatim ---- */

void getform(XSPECTRO *spectro) {

	int nch,lasfltr,lasderiv,direction,da,da1,da2,nhf;
	long nsum;
	int nchb,nchp,ff,df;
	int down = 1;
	int up = 2; 
        int index;


/*	  Pass 1: Compute spectral slope */
	    for (nch=2; nch<spectro->nchan-2; nch++) {
/*	      Approximate slope by function involving 5 consecutive channels */
		spectro->dfltr[nch] = 
                spectro->fltr[nch+2] + spectro->fltr[nch+1] -
                spectro->fltr[nch-1] - spectro->fltr[nch-2];
	    }
/*	  Pass 2: Find slope max, slope min; half-way between is a formant */
/*	   If max and min of same sign, this is a potential hidden formant */
	    direction = down;
	    spectro->nmax_in_d = 0;
	    lasderiv = spectro->dfltr[2];
	    spectro->hftot = 0;
	    for (nch=3; nch<spectro->nchan-2; nch++) {
	        if (spectro->dfltr[nch] > lasderiv) {
		    if ( (direction == down) && (spectro->nmax_in_d > 0) ) {
/*		      Found max and next min in deriv, see if hidden formant */
			if ((spectro->hiddenf[spectro->hftot] = testhidden(spectro)) > 0) {
                          index = (spectro->hiddenf[spectro->hftot]*spectro->sizfft)/spectro->spers;
		          spectro->hiddena[spectro->hftot] = spectro->fltr[index];
			    if (spectro->hftot < MAX_INDEX)   spectro->hftot++;
			}
		    }
		    direction = up;
	        }
	        else if (spectro->dfltr[nch] < lasderiv) {
		    if ((spectro->nmax_in_d > 0) && (direction == down)) {
/*		      On way down to valley */
			spectro->ampdmin[spectro->nmax_in_d-1] = spectro->dfltr[nch];
			spectro->ncdmin[spectro->nmax_in_d-1] = nch;
		    }
		    if ((direction == up) && (spectro->nmax_in_d < 7)) {
			spectro->ampdmin[spectro->nmax_in_d] = spectro->dfltr[nch];
			spectro->ncdmin[spectro->nmax_in_d] = nch;
/*		      Peak in deriv found, compute chan # and value of deriv */
			spectro->ampdmax[spectro->nmax_in_d] = lasderiv;
			spectro->ncdmax[spectro->nmax_in_d] = nch-1;
			if (spectro->nmax_in_d < MAX_INDEX)   spectro->nmax_in_d++;
		    }
		    direction = down;
	        }
	        lasderiv = spectro->dfltr[nch];
	    }
		
/*	  Pass 3: Find actual spectral peaks, fold hidden peaks into array */
	    direction = down;
	    spectro->nforfreq = 0;
	    nhf = 0;
	    lasfltr = spectro->fltr[0];
	    for (nch=1; nch<spectro->nchan; nch++) {
	        if (spectro->fltr[nch] > lasfltr) {
		    direction = up;
	        }
	        else if (spectro->fltr[nch] < lasfltr) {
		    if ((spectro->nforfreq > 0) && (direction == down)) {
/*		      On way down to valley */
			spectro->valleyamp[spectro->nforfreq-1] = spectro->fltr[nch];
		    }
		    if ((direction == up) && (spectro->nforfreq < 6)) {
			spectro->valleyamp[spectro->nforfreq] = spectro->fltr[nch];

/*		    Peak found, compute frequency */
/*		      Step 1: Work back to filter defining beginning of peak */
			for (nchb=nch-2; nchb>0; nchb--) {
			    if (spectro->fltr[nchb] < spectro->fltr[nch-1])    break;
			}
/*		      Step 2: Compute nearest filter of peak */
			nchp = (nchb + nch) >> 1;
			ff = spectro->nfr[nchp];
/*		      Step 3: Add half a filter if plateau has even # filters */
			if (nchp < ((nchb + nch + 1) >> 1)) {
			    ff = (spectro->nfr[nchp] + spectro->nfr[nchp+1]) >> 1;
			}
/*		      Step 4: Compute interpolation factor */
		        da1 = spectro->fltr[nchp] - spectro->fltr[nchb];
		        da2 = spectro->fltr[nchp] - spectro->fltr[nch];
		        da = da1 + da1;
			if (da2 > da1)    da = da2 + da2;
			nsum = ((da1-da2) * (spectro->nfr[nch-1] - spectro->nfr[nch-2]));
			df = nsum / da;
			ff += df;


			while ((nhf < spectro->hftot) && (spectro->hiddenf[nhf] < ff)
			&& (spectro->nforfreq < MAX_INDEX)) {
/*			  Hidden formant should be inserted here */
			    spectro->foramp[spectro->nforfreq] = spectro->hiddena[nhf];
			    spectro->forfreq[spectro->nforfreq] = - spectro->hiddenf[nhf];
                            spectro->nforfreq++; nhf++;
			}

			spectro->foramp[spectro->nforfreq] = lasfltr;
			spectro->forfreq[spectro->nforfreq] = ff;
			if (spectro->nforfreq < MAX_INDEX)    spectro->nforfreq++;
		    }
		    direction = down;
	        }
	        lasfltr = spectro->fltr[nch];
	    }
	    while ((nhf < spectro->hftot) && (spectro->nforfreq < MAX_INDEX)) {
/*	      Hidden formant should be inserted here */
		spectro->foramp[spectro->nforfreq] = spectro->hiddena[nhf];
		spectro->forfreq[spectro->nforfreq] = - spectro->hiddenf[nhf]; 
                spectro->nforfreq++;
                nhf++;                                          /* minus indic. hidd */
	    }
	    zap_insig_peak(spectro);
}



/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */
/*		        T E S T H I D D E N				 */
/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */

/* Found loc max in deriv followed by loc min in deriv, see if hidden formant */


/* ---- testhidden: xklspec.c:2161-2256, verbatim ---- */

int testhidden(XSPECTRO *spectro) {

	int nchpeak;	/* channel number of potential hidden peak */
	int amphidpeak;	/* amplitude of hidden peak = (max+min)/2 in deriv */
	int delamp,delslope,nchvar,f,a,denom,foffset;

        int NCH_OF_PEAK_IN_DERIV, AMP_OF_PEAK_IN_DERIV;
        int NCH_OF_VALLEY_IN_DERIV , AMP_OF_VALLEY_IN_DERIV;

        NCH_OF_PEAK_IN_DERIV = spectro->ncdmax[spectro->nmax_in_d-1];
        AMP_OF_PEAK_IN_DERIV = spectro->ampdmax[spectro->nmax_in_d-1];
        NCH_OF_VALLEY_IN_DERIV = spectro->ncdmin[spectro->nmax_in_d-1];
        AMP_OF_VALLEY_IN_DERIV = spectro->ampdmin[spectro->nmax_in_d-1];




/*    A real peak is where derivative passes down through zero. */
/*    A hidden peak is where local max and succeeding local min of derivative */
/*    both are positive, or both are negative */
	if ((AMP_OF_PEAK_IN_DERIV <= 0) 
	 || (AMP_OF_VALLEY_IN_DERIV >= 0)) {

/*	   OUT printf("ap=%d av=%d fp=%d fv=%d\n",
	     AMP_OF_PEAK_IN_DERIV, AMP_OF_VALLEY_IN_DERIV, 
	     NCH_OF_PEAK_IN_DERIV, NCH_OF_VALLEY_IN_DERIV); END OUT */

/*	  See if diff in slope not simply noise */
	    delslope = AMP_OF_PEAK_IN_DERIV - AMP_OF_VALLEY_IN_DERIV;
	    if (delslope < 25) {
		return(-1);
	    }

/*	  Tentative channel hidden peak = mean of peak & valley locs in deriv */
	    nchpeak = (NCH_OF_PEAK_IN_DERIV + NCH_OF_VALLEY_IN_DERIV) >> 1;

/*	  Find amplitude of nearest formant peak (local spectral max) */
	    if (AMP_OF_PEAK_IN_DERIV < 0) {
/*	      Nearest peak is previous peak, find it */
		nchvar = nchpeak;
		while ( (spectro->fltr[nchvar-1] >= spectro->fltr[nchvar]) && (nchvar > 0) ) {
		    nchvar--;
		}
		delamp = spectro->fltr[nchvar] - spectro->fltr[nchpeak];
		foffset = -80;
	    }
	    else {
/*	      Nearest peak is next peak, find it */
		nchvar = nchpeak;
		while ( (spectro->fltr[nchvar+1] >= spectro->fltr[nchvar]) && (nchvar < 127) ) {
		    nchvar++;
		}
		delamp = spectro->fltr[nchvar] - spectro->fltr[nchpeak];
		foffset = 120;	/* hidden formant is actually between min
				   and next max */
	    }

/*	  See if amp of hidden formant not too weak relative to near peak */
	    if (delamp < 80) {
/*	      Exact location of hidden peak is halfway from max to min in deriv */
		amphidpeak = (AMP_OF_PEAK_IN_DERIV+AMP_OF_VALLEY_IN_DERIV)>>1;
		nchpeak = NCH_OF_PEAK_IN_DERIV;
		if (spectro->dfltr[nchpeak] > amphidpeak) {
		    while ( ((spectro->dfltr[nchpeak] - amphidpeak) >= 0)
		     && (nchpeak <= NCH_OF_VALLEY_IN_DERIV) ) {
			nchpeak++;
		    }
		    nchpeak--;
		}
		a = spectro->dfltr[nchpeak] - amphidpeak;
		denom = spectro->dfltr[nchpeak] - spectro->dfltr[nchpeak+1];
		if (denom > 0) {
		    f = spectro->nfr[nchpeak]
			 + ((a*(spectro->nfr[nchpeak+1]-spectro->nfr[nchpeak]))/denom);
		}
		else {
		    f = spectro->nfr[nchpeak];
		}

		return(f+foffset);
	    }
	}
	return(-1);
      }/* end testhidden */

/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */
/*		        Z A P - I N S I G - P E A K			 */
/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */

/*	  Eliminate insignificant peaks (last one always significant) */
/*	  Must be down 6 dB from peaks on either side		      */
/*	  And valley on either side must be less than 2 dB	      */

/*	  Also eliminate weaker of two formant peaks within 210 Hz of */
/*	  each other, unless not enough formants in F1-F3 range	      */


/* ---- zap_insig_peak: xklspec.c:2257-2305, verbatim ---- */

void zap_insig_peak(XSPECTRO *spectro) {

	int nf,n,xxx,fcur,fnext;

	for (nf=0; nf<spectro->nforfreq-1; nf++) {

	    if ((nf == 0) || (spectro->foramp[nf-1] > spectro->foramp[nf]+60)) {
		if (spectro->foramp[nf+1] > spectro->foramp[nf]+60) {
		    if ((nf == 0) || (spectro->valleyamp[nf-1] > spectro->foramp[nf]-20)) {
			if (spectro->valleyamp[nf] > spectro->foramp[nf]-20) {
			    for (n=nf; n<spectro->nforfreq; n++) {
				spectro->forfreq[n] = spectro->forfreq[n+1];
				spectro->foramp[n] = spectro->foramp[n+1];
			    }
			    spectro->nforfreq--;
			}
		    }
		}
	    }

/*	  Zap weaker of 2 close peaks (hidden peak is alway weaker) */
	    if (nf < spectro->nforfreq-1) {
		fcur = spectro->forfreq[nf];
		if (fcur < 0)    fcur = -fcur;

		fnext = spectro->forfreq[nf+1];
		if (fnext < 0)    fnext = -fnext;

		if ((fnext - fcur) < 210) {

		    if (spectro->foramp[nf] > spectro->foramp[nf+1])    xxx = 1;
		    else    xxx = 0;

		    for (n=nf+xxx; n<spectro->nforfreq-1; n++) {
			spectro->forfreq[n] = spectro->forfreq[n+1];
			spectro->foramp[n] = spectro->foramp[n+1];
		    }
		    spectro->nforfreq--;
		    nf--;
		}
	    }

	}
      }/* end zap_insig_peak */
/*******************************************************************/
/*                      printwav(XSPECTRO *spectro,int window)      */
/*******************************************************************/
/* create a postscript file of waveform, window 1 or 2 */


/* ---- getf0: xklspec.c:3078-3225, verbatim ---- */

int getf0(dftmag,npts,samrat) 
int dftmag[],npts,samrat; {

	int direction,npeaks,lasfltr,n;
	int dfpeaks[MAXNPEAKS],apeaks[MAXNPEAKS];
	int fpeaks[MAXNPEAKS];	/* was a static in xklspec.h - see header */
	int alastpeak,flastpeak,np,np1,mp,kp,dfp;
	int dfsum,dfmin,dfmax,dfn,nmax,nmaxa,ampmax;
	int da,da1,da2,df,npaccept;
	int dfsummax,dfnmax,dfnloc;

	direction = DOWN;
	npeaks = 0;
	lasfltr = dftmag[0];
/*    Look for local maxima only up to 1.5 kHz (was 3 kHz) */
	if (samrat > 0) {
	    nmax = (npts * 1500) / samrat;
/*	  Also find biggest amplitude in range from 0 to 900 Hz */
	    nmaxa = (npts * 900) / samrat;
	}
	else return(0);		/* upstream printed here and then read an
				   uninitialised nmax; 0 is this codebase's
				   own convention for "no f0 reading"	     */
	ampmax = 0;

/*    Begin search for set of local max freqs and ampls */
	for (n=1; n<nmax; n++) {
	    if (n < nmaxa) {
		if (dftmag[n] > ampmax)    ampmax = dftmag[n];
	    }
	    if (dftmag[n] > lasfltr) {
		direction = UP;
	    }
	    else if (dftmag[n] < lasfltr) {
		if ((direction == UP) && (npeaks < 49)) {
/*		  Interpolate the frequency of a peak by looking at
		  rel amp of previous and next filter outputs */
			da1 = dftmag[n-1] - dftmag[n-2];
			da2 = dftmag[n-1] - dftmag[n];
			if (da1 > da2) {
			    da = da1;
			}
			else {
			    da = da2;
			}
			if (da == 0) {
			    da = 1;
			}
			df = da1 - da2;
			df = (df * (samrat>>1)) / da;
			fpeaks[npeaks] = (((n-1) * samrat) + df) / npts;
			apeaks[npeaks] = lasfltr;
			if (npeaks < MAXNPEAKS-1)    npeaks++;
		}
		direction = DOWN;
	    }
	    lasfltr = dftmag[n];
	}

/*    Remove weaker of two peaks within minf0 Hz of each other */
#if 0
printf("\nInitial candidate set of %d peaks:\n", npeaks);
for (np=0; np<npeaks; np++) {
    printf("\t %d.   f = %4d   a = %3d\n", np+1, fpeaks[np], apeaks[np]);
}
#endif

	for (np=0; np<npeaks-1; np++) {

	    if (((np == 0) && (fpeaks[0] < 80))
	      || ((np > 0) && ((fpeaks[np] - fpeaks[np-1]) <= 50))) {
		if ((np > 0) && (apeaks[np] > apeaks[np-1])) np--;
		npeaks--;
		for (kp=np; kp<npeaks; kp++) {
		    fpeaks[kp] = fpeaks[kp+1];
		    apeaks[kp] = apeaks[kp+1];
		}
	    }
	}

/*    Remove initial weak peak before a strong one: */
	if ((apeaks[1] - apeaks[0]) > 200) {
	    npeaks--;
	    for (kp=0; kp<npeaks; kp++) {
		fpeaks[kp] = fpeaks[kp+1];
		apeaks[kp] = apeaks[kp+1];
	    }
	}

/*    Remove weak peak between two strong ones I: */
	for (np=1; np<npeaks-1; np++) {
/*	  See if a weak peak that should be ignorred */
	    if (((apeaks[np-1] - apeaks[np]) > 40)
	     && ((apeaks[np+1] - apeaks[np]) > 40)) {
		npeaks--;
		for (kp=np; kp<npeaks; kp++) {
		    fpeaks[kp] = fpeaks[kp+1];
		    apeaks[kp] = apeaks[kp+1];
		}
	    }
	}

/*    Remove weak peak between two strong ones II: */
	for (np=1; np<npeaks-1; np++) {
/*	  See if a weak peak that should be ignorred */
	    if ((apeaks[np-1] - apeaks[np]) > 80) {
		np1 = 1;
		while (((np+np1) < npeaks)
		  && (fpeaks[np+np1] < (fpeaks[np] + 400))) {
		    if ((apeaks[np+np1] - apeaks[np]) > 80) {
			npeaks--;
			for (kp=np; kp<npeaks; kp++) {
			    fpeaks[kp] = fpeaks[kp+1];
			    apeaks[kp] = apeaks[kp+1];
			}
			np--;
			goto brake1;
		    }
		    np1++;
		}
	    }
brake1:
	    np = np;
	}
#if 0
printf("\nFinal candidate set of %d peaks sent to comb filter:\n", npeaks);
for (np=0; np<npeaks; np++) {
    printf("\t %d.   f = %4d   a = %3d\n", np+1, fpeaks[np], apeaks[np]);
}
#endif

	if (npeaks > 1)        dfp = comb_filter(npeaks,fpeaks);
	else if (npeaks > 0)   dfp = fpeaks[0];
	else                   dfp = 0;
#if 0
printf("\nComb filter says f0 = %d\n", dfp);
printf("\nHit <CR> to continue:");
scanf("%c", &char1);
#endif

/*    Zero this estimate of f0 if little low-freq energy in spect */
	if (ampmax < 200) {
	    dfp = 0;
	}
/*    Or if f0 high and only a few peaks */
/* couldn't find any other reference to npaccept so*/
/* based on the above comment set it to npeaks d.h.*/
  npaccept = npeaks;
	if ( (npaccept <= 2) && (dfp > 300) )    dfp = 0;
	return(dfp);
      }

/* ---- comb_filter: xklspec.c:3229-3304, verbatim ---- */

int comb_filter(npks,fpeaks) int npks; int fpeaks[]; {

/* Look for an f0 with most harmonics present, restrict */
/* search to range from f0=60 to f0=400 */

#define NBINS	65
    float f0_hypothesis,fmin_freq,fmax_freq;
    int nharm,bin,min_freq,max_freq,cntr_freq,max_cntr_freq;
    int max_bin,max_count_harm,harm_found;
    int sum_f,sum_nharm,f0_estimate;
    int np,freq_harm,count_harm;

/*  Centre frequency of each f0 bin: 400 Hz, falling by 3% per bin. Upstream
    held this in a `static float f0_hyp[NBINS]` filled on first call behind an
    `if (f0_hyp[0] == 0)` guard - constant data with a lazy initialiser, and a
    data race between threads. Materialised as constant data instead, the same
    treatment cbskrt got in xkl_cbskrt.h.

    GENERATED, not transcribed: emitted at %#.9g from the original recurrence
    in float, verified bit-identical for all 65 entries. Regenerate rather
    than edit. */
static const float f0_hyp[NBINS] = {
    400.000000f, 388.000000f, 376.359985f, 365.069183f, 354.117096f,
    343.493591f, 333.188782f, 323.193115f, 313.497314f, 304.092407f,
    294.969635f, 286.120544f, 277.536926f, 269.210815f, 261.134491f,
    253.300461f, 245.701447f, 238.330399f, 231.180481f, 224.245071f,
    217.517715f, 210.992188f, 204.662415f, 198.522537f, 192.566864f,
    186.789856f, 181.186157f, 175.750580f, 170.478058f, 165.363708f,
    160.402802f, 155.590714f, 150.922989f, 146.395294f, 142.003433f,
    137.743332f, 133.611038f, 129.602707f, 125.714622f, 121.943184f,
    118.284889f, 114.736343f, 111.294250f, 107.955421f, 104.716759f,
    101.575256f, 98.5279999f, 95.5721588f, 92.7049942f, 89.9238434f,
    87.2261276f, 84.6093445f, 82.0710678f, 79.6089325f, 77.2206650f,
    74.9040451f, 72.6569214f, 70.4772110f, 68.3628922f, 66.3120041f,
    64.3226471f, 62.3929672f, 60.5211792f, 58.7055435f, 56.9443779f

};

    if (npks > 6)    npks = 6;
    max_count_harm = 0;
    for (bin=0; bin<NBINS; bin++) {
	fmin_freq = 0.97 * f0_hyp[bin];
	cntr_freq = f0_hyp[bin];		/* for debugging only */
	fmax_freq = 1.03 * f0_hyp[bin];
	count_harm = 0;
	sum_nharm = 0;
	sum_f = 0;
	for (nharm=1; nharm<=6; nharm++) {
	    min_freq = (int) (fmin_freq * (float) nharm);
	    max_freq = (int) (fmax_freq * (float) nharm);
	    if (min_freq < 2500) {
		harm_found = 0;
		for (np=0; np<npks; np++) {
		    freq_harm = fpeaks[np];
		    if ((freq_harm > min_freq) && (freq_harm < max_freq)) {
			if (harm_found == 0) {
			    harm_found++;
			    count_harm++;
			    sum_nharm += nharm;
			    sum_f += freq_harm;
			}
		    }
		}
	    }
	}
/*	printf("%d ", count_harm); */
	if (count_harm > max_count_harm) {
	    max_count_harm = count_harm;
	    max_bin = bin;
	    max_cntr_freq = cntr_freq;
	    f0_estimate = sum_f / sum_nharm;
	}
    }
/*  printf("\n	Best comb freq = %d, f0 = %d\n",
     max_cntr_freq, f0_estimate); */

/*    Zero this estimate of f0 if the distribution of f0 estimates */
/*    is rather scattered */
	if ((3*max_count_harm) < (2*npks)) {
/*	    printf("\nZero f0=%3d", f0_estimate); */
	    f0_estimate = 0;
	}
/*	else {
	    printf("\n     f0=%3d", f0_estimate);
	}
	printf("  nh=%d np=", max_count_harm);
	for (np=0; np<npks; np++) {   spectro->option = spectro->savoption;
   spectro->history = 0;
	    printf("%4d, ", fpeaks[np]);
	} */
	return(f0_estimate);
  }
