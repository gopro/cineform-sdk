/*! @file cfhd_simd.h
*
*  @brief Architecture-neutral SIMD kernel dispatch table.
*
*  Portable codec translation units under Codec/ contain only scalar C
*  implementations and call through `cfhd_simd_ops()`.  Architecture-specific
*  backends live under Codec/arch/<isa>/ (starting with Codec/arch/x86/ for
*  SSE2, with room for AVX2, ARM64 NEON, or OpenCL later) and register their
*  accelerated kernels into this table.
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

#include "config.h"
#include "image.h"

#ifdef __cplusplus
extern "C" {
#endif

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
} CFHD_SIMD_OPS;

/* Active dispatch table (statically initialized to the selected backend;
   may be overridden at runtime via cfhd_simd_init() in the future). */
extern CFHD_SIMD_OPS g_cfhd_simd;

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

/* x86 SSE2 backend implementations (compiled only when CFHD_HAS_X86_SSE2). */
#if defined(_XMMOPT) && _XMMOPT && (defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__))
#define CFHD_HAS_X86_SSE2 1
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
#else
#define CFHD_HAS_X86_SSE2 0
#endif

#ifdef __cplusplus
}
#endif

#endif /* _CFHD_SIMD_H */
