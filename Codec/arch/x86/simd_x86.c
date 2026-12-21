/*! @file simd_x86.c
*
*  @brief x86/x64 SIMD backend registration.
*
*  Overlays accelerated SSE2 kernels onto a CFHD_SIMD_OPS dispatch table
*  initialized with scalar fallbacks.  Future AVX2 registration plugs in
*  alongside this function without modifying portable Codec/ code.
*
*  (C) Copyright 2017 GoPro Inc (http://gopro.com/).
*
*  Licensed under either:
*  - Apache License, Version 2.0, http://www.apache.org/licenses/LICENSE-2.0
*  - MIT license, http://opensource.org/licenses/MIT
*  at your option.
*/

#include "cfhd_simd.h"

#if CFHD_HAS_X86_SSE2

void cfhd_simd_register_sse2(CFHD_SIMD_OPS *ops)
{
	ops->quantize_row_16s = QuantizeRow16s_sse2;
	ops->quantize_row_16s_to_16s = QuantizeRow16sTo16s_sse2;
	ops->quantize_row_16s_to_8s = QuantizeRow16sTo8s_sse2;
	ops->dequantize_band_row_8s = DequantizeBandRow_sse2;
	ops->invert_temporal_row_16s = InvertTemporalRow16s_sse2;
	ops->filter_vertical_middle_row_6tap_16s = FilterVerticalMiddleRow6Tap16s_sse2;
	ops->filter_horizontal_row_16s = FilterHorizontalRow16s_sse2;
	ops->filter_temporal_row_16s = FilterTemporalRow16s_sse2;
}

#endif /* CFHD_HAS_X86_SSE2 */
