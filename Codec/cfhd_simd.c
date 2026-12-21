/*! @file cfhd_simd.c
*
*  @brief Active SIMD kernel dispatch table definition.
*
*  Defaults to the portable scalar C implementations, or to the x86 SSE2
*  backend when built for x86/x64 with _XMMOPT=1.  Future backends (AVX2,
*  ARM64 NEON, OpenCL) plug in here without touching portable Codec/ files.
*
*  (C) Copyright 2017 GoPro Inc (http://gopro.com/).
*
*  Licensed under either:
*  - Apache License, Version 2.0, http://www.apache.org/licenses/LICENSE-2.0
*  - MIT license, http://opensource.org/licenses/MIT
*  at your option.
*/

#include "cfhd_simd.h"

CFHD_SIMD_OPS g_cfhd_simd = {
#if CFHD_HAS_X86_SSE2
	QuantizeRow16s_sse2,
	QuantizeRow16sTo16s_sse2,
	QuantizeRow16sTo8s_sse2,
	DequantizeBandRow_sse2,
	InvertTemporalRow16s_sse2,
	FilterVerticalMiddleRow6Tap16s_sse2,
#else
	QuantizeRow16s_scalar,
	QuantizeRow16sTo16s_scalar,
	QuantizeRow16sTo8s_scalar,
	DequantizeBandRow_scalar,
	InvertTemporalRow16s_scalar,
	FilterVerticalMiddleRow6Tap16s_scalar,
#endif
};
