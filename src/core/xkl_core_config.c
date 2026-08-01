/*
 * xkl-ws: analysis configuration globals for libxkl-core.
 *
 * The legacy analysis routines (getspec, getform, getf0, ...) read their
 * configuration from file-scope globals rather than from parameters. In the
 * original xkl those globals were *defined* in lspecto/lsp.h, which is not a
 * header in the modern sense - it defines variables rather than declaring
 * them, and the build relies on -fcommon to merge the resulting tentative
 * definitions across translation units.
 *
 * lsp.h also drags in the Motif driver's state (file handles, cursor
 * position, plot geometry), so libxkl-core cannot include it. This file
 * therefore provides exactly the fourteen symbols the analysis subset
 * actually references, with the original values and comments from lsp.h.
 *
 * This is a staging post, not the destination. These become fields of an
 * XklCtx passed as a first argument - see docs/xkl-ws-implementation.md §3,
 * tier 2 of the globals ladder. Until then the analyzers are NOT reentrant
 * and must not be called concurrently.
 *
 * Provenance: values copied verbatim from legacy/lspecto/lsp.h:42-100.
 */

/* --- set by the caller before each analysis (were uninitialised in lsp.h) - */

int srate[2];              /* Waveform sampling rate srate[nwave]            */
int nwave;                 /* Index into srate[] for the current waveform    */
int sizwin;                /* Size of time weighting window                  */
int halfwin;               /* If =1, use only 1st half of window             */

/* --- analysis defaults (initialised in lsp.h, values preserved) ----------- */

#define NUMBERLPCOEFS 14

int nlpcoefs = NUMBERLPCOEFS;   /* LPC number of coefs                       */
int firstdifsw =          1;    /* Do first diff preemphasis if =1, not if=0 */
int bw1000 =            250;    /* CB filter bandwidth at 1000 Hz            */
int bw0    =            210;    /* CB filters minimum bandwidth              */
int bwspecto =          300;    /* Spectrogram filters bandwidth             */
int ffilt1 =            200;    /* CB filter 1 center freq                   */
int ffilt2 =            248;    /* CB filter 2 center freq                   */
int flinlog =           700;    /* Freq at which cb goes from linear to log  */
int noutchan =          128;    /* Number of pseudo-specto filters           */
int nsdftmag =          128;    /* Number of dft mag samples for dft anal    */
