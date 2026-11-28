/* Zaxxon sound samples in flash, generated into zaxxon_samples.c by
   tools/make_sound_header.py.  Index = MAME zaxxon_a.cpp channel. */
#ifndef ZAXXON_SAMPLES_H
#define ZAXXON_SAMPLES_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define ZX_SAMPLE_RATE 16000
#define ZX_NUM_SAMPLES 12
typedef struct { const int8_t *data; uint32_t length; } zx_sample;
extern const zx_sample zaxxon_samples[ZX_NUM_SAMPLES];
#ifdef __cplusplus
}
#endif
#endif
