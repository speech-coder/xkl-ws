### Simplified Arrow Schema 

#### Header 

string key value pairs with the schema for each layer, including the size and type of each column.

The header includes other metadata such as corpus name, recording date, and annotations schema url, text transcription, language, and anonymous speaker information, attributions, copyright and license information.

Each layer can be of a different type. The type defines the parameters used to calculate the layer values (e.g. sampling rate, window type and size, algorithm name, algorithm parameters annotation grammar and parsing rules). The header contains the url for the schema used to calculate or parse each layer.type, e.g:

types.formants.lpc.klatt_v1=/parameters/formants.klatt.yaml
types.formants.lpc.klatt_v2=/parameters/formants.klatt_v2.yaml

Each arrow file contains at least one layer.

layer ids:

waveform.type: 1 sample column in float32, unless the recording is stereo in which case 2 columns in float32. The sample rate is in the header, typically: 1 ms. 

spectrogram.lpc.type: spectrogram in lpc format, each column is a band and each row is a frame. There are 128, 256 or 512 columns in 1 or 2-byte integer amplitude range in dB. The header includes the formula to convert the integer amplitude to float32 dB value, and the band frequency range. The sample rate is in the header, typically: 5 or 10 ms.

spectrogram.dft.type: spectrogram in dft format, each column is a band and each row is a frame. 

spectrum-slice.lpc.type: point spectrum slice in lpc format, each column is a band and each row is a frame. Same format as spectro.*. A spectrum slice is a single frame of the spectrum, it can be anywhere in time in the waveform with precision 1 ms, and parameters may be different than the spectrogram, typically higher resolution. 

formants.lpc.type: two columns: up to 5 formant frequencies between 0 and 20 kHz and f0, formant amplitude between 0 and 100 dB, each row is a frame. it can be anywhere in time in the waveform with precision 1 ms.

pitch.lpc.type: two columns: pitch frequency between 0 and 20 kHz and pitch amplitude between 0 and 100 dB, each row is a frame. it can be anywhere in time in the waveform with precision 1 ms.

energy.lpc.type: one column: energy amplitude between 0 and 100 dB, each row is a frame. it can be anywhere in time in the waveform with precision 1 ms.

zero-crossing.lpc: one column: zero-crossing amplitude between 0 and 100 dB, each row is a frame. it can be anywhere in time in the waveform with precision 1 ms.

annotation.{annotation_tier}.type: each row is a frame. it can be anywhere in time in the waveform with precision 1 ms, there is one column that store a string annotation in utf-8 encoding, with at most 256 bytes (64 utf-8 unicode code points). If the annotation type is ascii, then 64 bytes of storage will be sufficient. The header specifies regular expressions for parsing the annotation string by {annotation_tier}. Each row can be anywhere in time in the waveform with precision 1 ms. The time specifies the start time of annotation in the waveform. Rules in the header speficy when the annotation should end in the waveform. Annotations within the same annotation tier never ovelaop and are sequentially ordered by time in ascending order.

### Record Batches

layer_id: one of the layer layers specified above, so it is enumeration. 

t0: reference time in the waveform in milliseconds, 32 bit float, in ascending order. The initial value can be a number greater than zero if this waveform is a section of a longer waveform. For the waveform and the spectrum slices, the resolution can be 1 ms or less. For the spectrogram, the resolution is typically 5-10 ms. 

data: the layer column values of the type specificied in the header it can range from 1 column of float for the waveform, to 512 columns of integers for spectrogram, to 256 bytes for text annotations.
