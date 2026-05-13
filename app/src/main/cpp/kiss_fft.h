/*
 * kiss_fft.h — KISS FFT (Keep It Simple, Stupid)
 * Public Domain / BSD — Mark Borgerding
 * Minimal subset for real/complex FFT used by the phase vocoder.
 */
#pragma once
#include <stdlib.h>
#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

typedef struct { float r; float i; } kiss_fft_cpx;

typedef struct kiss_fft_state* kiss_fft_cfg;

#ifdef __cplusplus
extern "C" {
#endif

kiss_fft_cfg kiss_fft_alloc(int nfft, int inverse_fft, void* mem, size_t* lenmem);
void kiss_fft(kiss_fft_cfg cfg, const kiss_fft_cpx* fin, kiss_fft_cpx* fout);
void kiss_fft_free(kiss_fft_cfg cfg);

#ifdef __cplusplus
}
#endif
