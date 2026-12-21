/*! @file cfhd_simd.c
*
*  @brief Runtime SIMD kernel dispatch table and backend selection.
*
*  Statically defaults to the portable scalar C implementations so calls
*  before `cfhd_simd_init()` are always safe.  At runtime, `cfhd_simd_init()`
*  queries `cfhd_cpu_caps()` (with optional `CFHD_SIMD` override) and
*  overlays the best compiled backend (SSE2 today; AVX2/NEON hooks ready).
*
*  (C) Copyright 2017 GoPro Inc (http://gopro.com/).
*
*  Licensed under either:
*  - Apache License, Version 2.0, http://www.apache.org/licenses/LICENSE-2.0
*  - MIT license, http://opensource.org/licenses/MIT
*  at your option.
*/

#include <stdlib.h>
#include <string.h>

#include "cfhd_simd.h"
#include "cpuid.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

CFHD_SIMD_OPS g_cfhd_simd = {
	QuantizeRow16s_scalar,
	QuantizeRow16sTo16s_scalar,
	QuantizeRow16sTo8s_scalar,
	DequantizeBandRow_scalar,
	InvertTemporalRow16s_scalar,
	FilterVerticalMiddleRow6Tap16s_scalar,
	FilterHorizontalRow16s_scalar,
	FilterTemporalRow16s_scalar,
};

static CFHD_SIMD_BACKEND s_active_backend = CFHD_SIMD_BACKEND_SCALAR;
static uint32_t s_active_caps = CFHD_CPU_SCALAR;

void cfhd_simd_register_scalar(CFHD_SIMD_OPS *ops)
{
	ops->quantize_row_16s = QuantizeRow16s_scalar;
	ops->quantize_row_16s_to_16s = QuantizeRow16sTo16s_scalar;
	ops->quantize_row_16s_to_8s = QuantizeRow16sTo8s_scalar;
	ops->dequantize_band_row_8s = DequantizeBandRow_scalar;
	ops->invert_temporal_row_16s = InvertTemporalRow16s_scalar;
	ops->filter_vertical_middle_row_6tap_16s = FilterVerticalMiddleRow6Tap16s_scalar;
	ops->filter_horizontal_row_16s = FilterHorizontalRow16s_scalar;
	ops->filter_temporal_row_16s = FilterTemporalRow16s_scalar;
}

void cfhd_simd_init_with_caps(uint32_t caps)
{
	CFHD_SIMD_OPS ops;
	CFHD_SIMD_BACKEND backend = CFHD_SIMD_BACKEND_SCALAR;

	cfhd_simd_register_scalar(&ops);

#if CFHD_HAS_X86_SSE2
	if (caps & CFHD_CPU_SSE2)
	{
		cfhd_simd_register_sse2(&ops);
		backend = CFHD_SIMD_BACKEND_SSE2;
	}
#endif

#if CFHD_HAS_X86_AVX2
	if (caps & CFHD_CPU_AVX2)
	{
		cfhd_simd_register_avx2(&ops);
		backend = CFHD_SIMD_BACKEND_AVX2;
	}
#endif

#if CFHD_HAS_ARM_NEON
	if (caps & CFHD_CPU_NEON)
	{
		cfhd_simd_register_neon(&ops);
		backend = CFHD_SIMD_BACKEND_NEON;
	}
#endif

	g_cfhd_simd = ops;
	s_active_backend = backend;
	s_active_caps = caps;
}

static void cfhd_simd_init_once_impl(void)
{
	uint32_t caps = cfhd_cpu_caps();
	const char *env = getenv("CFHD_SIMD");

	if (env != NULL && env[0] != '\0')
	{
		if (strcmp(env, "scalar") == 0)
			caps = CFHD_CPU_SCALAR;
		else if (strcmp(env, "sse2") == 0)
			caps &= CFHD_CPU_SSE2;
		else if (strcmp(env, "avx2") == 0)
			caps &= (CFHD_CPU_SSE2 | CFHD_CPU_SSSE3 | CFHD_CPU_SSE41 | CFHD_CPU_AVX | CFHD_CPU_AVX2);
		else if (strcmp(env, "neon") == 0)
			caps &= CFHD_CPU_NEON;
		/* "auto" or unrecognized value keeps detected caps */
	}

	cfhd_simd_init_with_caps(caps);
}

#ifdef _WIN32
static INIT_ONCE s_simd_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK cfhd_simd_init_cb(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
	(void)once;
	(void)param;
	(void)ctx;
	cfhd_simd_init_once_impl();
	return TRUE;
}

void cfhd_simd_init(void)
{
	InitOnceExecuteOnce(&s_simd_once, cfhd_simd_init_cb, NULL, NULL);
}
#else
static pthread_once_t s_simd_once = PTHREAD_ONCE_INIT;

void cfhd_simd_init(void)
{
	pthread_once(&s_simd_once, cfhd_simd_init_once_impl);
}
#endif

CFHD_SIMD_BACKEND cfhd_simd_active_backend(void)
{
	return s_active_backend;
}

const char *cfhd_simd_backend_name(void)
{
	switch (s_active_backend)
	{
	case CFHD_SIMD_BACKEND_SSE2: return "sse2";
	case CFHD_SIMD_BACKEND_AVX2: return "avx2";
	case CFHD_SIMD_BACKEND_NEON: return "neon";
	default:                     return "scalar";
	}
}

uint32_t cfhd_simd_active_caps(void)
{
	return s_active_caps;
}
