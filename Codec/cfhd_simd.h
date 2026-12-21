/*! @file cfhd_simd.h
*
*  @brief Architecture-neutral runtime SIMD kernel dispatch table.
*
*  Portable codec translation units under Codec/ contain only scalar C
*  implementations and call through `g_cfhd_simd`.  Architecture-specific
*  backends live under Codec/arch/<isa>/ (x86 SSE2 today, with hooks ready
*  for AVX2, ARM64 NEON, or OpenCL later) and are selected at runtime based
*  on CPU capability detection via `cfhd_cpu_caps()`.
*
*  (C) Copyright 2017 GoPro Inc (http://gopro.com/).
*
*  Licensed under either:
*  - Apache License, Version 2.0, http://www.apache.org/licenses/LICENSE-2.0
*  - MIT license, http://opensource.org/licenses/MIT
*  at your option.
*/

#ifndef _CFHD_SIMD_H
#define _CFHD_SIMD_H

#include <stdint.h>
#include "config.h"
#include "image.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Compile-time backend availability (purely target-ISA based, no _XMMOPT). */
#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
#define CFHD_HAS_X86_SSE2 1
#else
#define CFHD_HAS_X86_SSE2 0
#endif

#ifndef CFHD_HAS_X86_AVX2
#define CFHD_HAS_X86_AVX2 0
#endif

#ifndef CFHD_HAS_ARM_NEON
#define CFHD_HAS_ARM_NEON 0
#endif

typedef enum cfhd_simd_backend {
	CFHD_SIMD_BACKEND_SCALAR = 0,
	CFHD_SIMD_BACKEND_SSE2   = 1,
	CFHD_SIMD_BACKEND_AVX2   = 2,
	CFHD_SIMD_BACKEND_NEON   = 3,
} CFHD_SIMD_BACKEND;

typedef struct cfhd_simd_ops {
	/* Quantization kernels (Codec/quantize.c -> Codec/arch/x86/quantize_sse2.c) */
	void (*quantize_row_16s)(PIXEL16S *rowptr, int length, int divisor);
	void (*quantize_row_16s_to_16s)(PIXEL *input, PIXEL *output, int length,
	                                int divisor, int midpoint_prequant);
	void (*quantize_row_16s_to_8s)(PIXEL16S *input, PIXEL8S *output, int length,
	                               int divisor, int midpoint_prequant);
	void (*dequantize_band_row_8s)(PIXEL8S *input, int width,
	                               int quantization, PIXEL *output);

	/* Wavelet kernels (Codec/wavelet.c -> Codec/arch/x86/wavelet_sse2.c) */
	void (*invert_temporal_row_16s)(const PIXEL *lowpass, const PIXEL *highpass,
	                                PIXEL *even, PIXEL *odd, int width);
	void (*filter_vertical_middle_row_6tap_16s)(PIXEL *lowpass[6], PIXEL *highpass[6],
	                                            int offset,
	                                            PIXEL *lowlow_out, PIXEL *highlow_out,
	                                            PIXEL *lowhigh_out, PIXEL *highhigh_out,
	                                            int width);

	/* Spatial & temporal kernels (Codec/spatial.c, Codec/temporal.c -> Codec/arch/x86/) */
	void (*filter_horizontal_row_16s)(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width);
	void (*filter_temporal_row_16s)(PIXEL *row1, PIXEL *row2, int length,
	                                PIXEL *lowpass, PIXEL *highpass, int offset);
} CFHD_SIMD_OPS;

/* Active dispatch table (statically initialized to scalar; upgraded at runtime
   by cfhd_simd_init() based on cfhd_cpu_caps() and optional CFHD_SIMD env var). */
extern CFHD_SIMD_OPS g_cfhd_simd;

/* Runtime backend initialization and inspection. */
void cfhd_simd_init(void);
void cfhd_simd_init_with_caps(uint32_t caps);
CFHD_SIMD_BACKEND cfhd_simd_active_backend(void);
const char *cfhd_simd_backend_name(void);
uint32_t cfhd_simd_active_caps(void);

/* Backend registration helpers. */
void cfhd_simd_register_scalar(CFHD_SIMD_OPS *ops);
#if CFHD_HAS_X86_SSE2
void cfhd_simd_register_sse2(CFHD_SIMD_OPS *ops);
#endif
#if CFHD_HAS_X86_AVX2
void cfhd_simd_register_avx2(CFHD_SIMD_OPS *ops);
#endif
#if CFHD_HAS_ARM_NEON
void cfhd_simd_register_neon(CFHD_SIMD_OPS *ops);
#endif

/* Portable scalar C reference implementations (always compiled). */
void QuantizeRow16s_scalar(PIXEL16S *rowptr, int length, int divisor);
void QuantizeRow16sTo16s_scalar(PIXEL *input, PIXEL *output, int length,
                                int divisor, int midpoint_prequant);
void QuantizeRow16sTo8s_scalar(PIXEL16S *input, PIXEL8S *output, int length,
                               int divisor, int midpoint_prequant);
void DequantizeBandRow_scalar(PIXEL8S *input, int width,
                              int quantization, PIXEL *output);
void InvertTemporalRow16s_scalar(const PIXEL *lowpass, const PIXEL *highpass,
                                 PIXEL *even, PIXEL *odd, int width);
void FilterVerticalMiddleRow6Tap16s_scalar(PIXEL *lowpass[6], PIXEL *highpass[6],
                                           int offset,
                                           PIXEL *lowlow_out, PIXEL *highlow_out,
                                           PIXEL *lowhigh_out, PIXEL *highhigh_out,
                                           int width);
void FilterHorizontalRow16s_scalar(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width);
void FilterTemporalRow16s_scalar(PIXEL *row1, PIXEL *row2, int length,
                                 PIXEL *lowpass, PIXEL *highpass, int offset);

/* x86 SSE2 backend implementations (compiled when targeting x86/x64). */
#if CFHD_HAS_X86_SSE2
void QuantizeRow16s_sse2(PIXEL16S *rowptr, int length, int divisor);
void QuantizeRow16sTo16s_sse2(PIXEL *input, PIXEL *output, int length,
                              int divisor, int midpoint_prequant);
void QuantizeRow16sTo8s_sse2(PIXEL16S *input, PIXEL8S *output, int length,
                             int divisor, int midpoint_prequant);
void DequantizeBandRow_sse2(PIXEL8S *input, int width,
                            int quantization, PIXEL *output);
void InvertTemporalRow16s_sse2(const PIXEL *lowpass, const PIXEL *highpass,
                               PIXEL *even, PIXEL *odd, int width);
void FilterVerticalMiddleRow6Tap16s_sse2(PIXEL *lowpass[6], PIXEL *highpass[6],
                                         int offset,
                                         PIXEL *lowlow_out, PIXEL *highlow_out,
                                         PIXEL *lowhigh_out, PIXEL *highhigh_out,
                                         int width);
void FilterHorizontalRow16s_sse2(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width);
void FilterTemporalRow16s_sse2(PIXEL *row1, PIXEL *row2, int length,
                               PIXEL *lowpass, PIXEL *highpass, int offset);
#endif

#ifdef __cplusplus
}
#endif

#endif /* _CFHD_SIMD_H */
