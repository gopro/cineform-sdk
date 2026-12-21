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
	ConvertLinesToOutput_scalar,
	FastBlendWP13_scalar,
	FastBlurV_scalar,
	FastSharpeningBlurV_scalar,
	NoDemosaicRAW_scalar,
	Row16uHalf2OutputFormat_scalar,
	Row16uQuarter2OutputFormat_scalar,
	InvertHorizontalStrip16sBayerThruLUT_scalar,
	InvertHorizontalStrip16s444ThruLUT_scalar,
	Convert4444LinesToOutput_scalar,
	FastSharpeningBlurVWP13_scalar,
	FastSharpeningBlurVW13A_scalar,
	ColorDifference2Bayer_scalar,
	ChunkyRGB16toPlanarRGB16_scalar,
	ChunkyRGB8toPlanarRGB16_scalar,
	ChunkyRGB8toChunkyRGB16_scalar,
	ChunkyBGR8toPlanarRGB16_scalar,
	ChunkyBGRA8toPlanarRGB16_scalar,
	ChunkyARGB8toPlanarRGB16_scalar,
	PlanarRGB16toChunkyRGB16_scalar,
	PlanarYUV16toChannelYUYV16_scalar,
	PlanarYUV16toChunkyYUYV16_scalar,
	ChunkyYUYV16toPlanarYUV16_scalar,
	UpShift16_scalar,
	ChannelYUYV16toPlanarYUV16_scalar,
	PlanarRGB16toPlanarYUV16_scalar,
	PlanarYUV16toPlanarRGB16_scalar,
	ChunkyRGB16toChunkyYUV16_scalar,
	RGB48VerticalShiftZoom_scalar,
	RGB48VerticalShiftZoomFine_scalar,
	RGB48VerticalShift_scalar,
	RGB48HoriShiftZoom_scalar,
	RGBA64HoriShiftZoom_scalar,
	RGB48HoriShift_scalar,
	RGBA64HoriShift_scalar,
	RGB48HoriShiftAnaglyph_scalar,
	GhostBust_scalar,
	GhostBustRC_scalar,
	ProcessLine3D_scalar,
	ReconstructSampleFrameToBuffer_scalar,
	ConvertRGB32to10bitYUVFrame_scalar,
	ConvertYUYVToFrame16s_scalar,
	ConvertBYR1ToFrame16s_scalar,
	ConvertBYR2ToFrame16s_scalar,
	ConvertPackedToBYR2_scalar,
	ConvertPackedToBYR3_scalar,
	ConvertBYR3ToPacked_scalar,
	ConvertBYR4ToPacked_scalar,
	ConvertBYR3ToFrame16s_scalar,
	ConvertLowpassRGB444ToRGBA64_scalar,
	ConvertLowpassRGB444ToB64A_scalar,
	ConvertLowpass16sToRGBNoIPPFast_scalar,
	ConvertLowpass16sRGB48ToRGB_scalar,
	ConvertLowpass16sRGBA64ToRGBA64_scalar,
	ConvertLowpass16sToYUV_scalar,
	ConvertLowpass16sToYUV64_scalar,
	ConvertLowpass16sToYR16_scalar,
	ConvertLowpass16s10bitToYUV_scalar,
	ConvertLowpass16s10bitToV210_scalar,
	FilterTemporal_scalar,
	FilterTemporal16s_scalar,
	FilterTemporalRow8uTo16s_scalar,
	FilterTemporalRowYUYVChannelTo16s_scalar,
	FilterTemporalRowUYVYChannelTo16s_scalar,
	InvertTemporal16s_scalar,
	FilterInterlaced_scalar,
	InvertInterlaced16s_scalar,
	InvertInterlaced16sTo8u_scalar,
	InvertInterlacedRow16sToYUV_scalar,
	InvertInterlacedRow16s10bitToYUV_scalar,
	InvertInterlacedRow16s10bitToUYVY_scalar,
	InvertInterlacedRow16sToRow16u_scalar,
	InvertInterlacedRow16s_scalar,
	InvertInterlacedRow16sToV210_scalar,
	InvertTemporal16s8sTo16s_scalar,
	InvertTemporalQuant16s_scalar,
	InvertTemporalQuant16s8sTo16s_scalar,
	InvertTemporalQuarterEvenRow16s_scalar,
	InvertTemporalQuarterOddRow16s_scalar,
	CopyQuarterRowToBuffer_scalar,
	InvertHorizontalStrip16s_scalar,
	InvertHorizontalStrip16s10bitLimit_scalar,
	InvertHorizontalStripDescale16s_scalar,
	InvertHorizontalStrip1x16s_scalar,
	InvertHorizontalStripPrescaled16s_scalar,
	InvertHorizontalStrip16sToYUYV_scalar,
	InvertHorizontalStrip16sToUYVY_scalar,
	InvertHorizontalStrip16sToBayerYUV_scalar,
	InvertHorizontalStrip16sRGB2YUV_scalar,
	InvertHorizontalStrip16sRGBA2YUVA_scalar,
	InvertHorizontalStrip16sRGB2YR16_scalar,
	InvertHorizontalStrip16sRGB2B64A_scalar,
	InvertHorizontalStrip16sRGB2RG30_scalar,
	InvertHorizontalBypassStrip16sToRow16u_scalar,
	ConvertYUV16sRowToV210_scalar,
	ConvertYUV16uRowToYUV_scalar,
	ConvertYUV16uRowToV210_scalar,
	ConvertV210RowToPlanar16s_scalar,
	UnpackRowYUV16s_scalar,
	UnpackYUVRow16s_scalar,
	ConvertPlanarRGB16uToPackedB64A_scalar,
	ConvertPlanarRGB16uToPackedRGB32_scalar,
	ConvertPlanarRGB16uToPackedRGB24_scalar,
	ConvertPlanarRGB16uToPackedRGBA64_scalar,
	ConvertPlanarRGB16uToPackedRGB30_scalar,
	ConvertYUVStripPlanar16uToPacked_scalar,
	ConvertCGRGBtoVSRGB_scalar,
	ConvertYUVRow16uToBGRA64_scalar,
	ConvertYUVRow16uToYUV444_scalar,
	ConvertPlanarYUVToYR16_scalar,
	ConvertUnpacked16sRowToPacked8u_scalar,
	ConvertUnpacked16sRowToYU64_scalar,
	ConvertUnpacked16sRowToB64A_scalar,
	ConvertUnpacked16sRowToRGB30_scalar,
	ConvertUnpacked16sRowToRGBA64_scalar,
	ConvertRGB2YUV_scalar,
	ConvertRGB2UYVY_scalar,
	ConvertRGBA48toRGB32_scalar,
	ConvertRGB48toRGB24_scalar,
	ConvertYUV16ToCbYCrY_8bit_scalar,
	FilterHorizontalRowBYR3_16s_scalar,
	FilterHorizontalRowRGB30_16s_scalar,
	FilterHorizontalRow10bit16s_scalar,
	FilterHorizontalRowScaled16s_scalar,
	FilterHorizontalRowScaled16sDifferenceFiltered_scalar,
	FilterHorizontalRowQuant16s_scalar,
	FilterSpatialQuant16s_scalar,
	FilterSpatialQuantDifferenceLL16s_scalar,
	FilterSpatialV210Quant16s_scalar,
	FilterSpatialYUVQuant16s_scalar,
	InvertHorizontalRow16s8sTo16sBuffered_scalar,
	InvertHorizontalRow16s_scalar,
	BypassHorizontalRow16s_scalar,
	InvertHorizontalRow8sBuffered_scalar,
	InvertSpatialQuant16s_scalar,
	InvertSpatialQuantDescale16s_scalar,
	InvertSpatialPrescaledQuant8s_scalar,
	InvertSpatial8sTo16s_scalar,
	InvertHorizontalStripRGB16sToPackedYUV8u_scalar,
};

static CFHD_SIMD_BACKEND s_active_backend = CFHD_SIMD_BACKEND_SCALAR;
static uint32_t s_active_caps = CFHD_CPU_SCALAR;

void cfhd_simd_register_scalar(CFHD_SIMD_OPS *ops)
{
	ops->quantize_row_16s = QuantizeRow16s_scalar;
	ops->quantize_row_16s_to_16s = QuantizeRow16sTo16s_scalar;
	ops->quantize_row_16s_to_8s = QuantizeRow16sTo8s_scalar;
	ops->dequantize_band_row_8s = DequantizeBandRow_scalar;
	ops->filter_vertical_middle_row_6tap_16s = FilterVerticalMiddleRow6Tap16s_scalar;
	ops->filter_horizontal_row_16s = FilterHorizontalRow16s_scalar;
	ops->filter_temporal_row_16s = FilterTemporalRow16s_scalar;
	ops->convert_lines_to_output = ConvertLinesToOutput_scalar;
	ops->fast_blend_wp13 = FastBlendWP13_scalar;
	ops->fast_blur_v = FastBlurV_scalar;
	ops->fast_sharpening_blur_v = FastSharpeningBlurV_scalar;
	ops->no_demosaic_raw = NoDemosaicRAW_scalar;
	ops->row16u_half2_output_format = Row16uHalf2OutputFormat_scalar;
	ops->row16u_quarter2_output_format = Row16uQuarter2OutputFormat_scalar;
	ops->invert_horizontal_strip_16s_bayer_thru_lut = InvertHorizontalStrip16sBayerThruLUT_scalar;
	ops->invert_horizontal_strip_16s_444_thru_lut = InvertHorizontalStrip16s444ThruLUT_scalar;
	ops->convert_4444_lines_to_output = Convert4444LinesToOutput_scalar;
	ops->fast_sharpening_blur_vwp13 = FastSharpeningBlurVWP13_scalar;
	ops->fast_sharpening_blur_vw13a = FastSharpeningBlurVW13A_scalar;
	ops->color_difference_2_bayer = ColorDifference2Bayer_scalar;
	ops->chunky_rgb16to_planar_rgb16 = ChunkyRGB16toPlanarRGB16_scalar;
	ops->chunky_rgb8to_planar_rgb16 = ChunkyRGB8toPlanarRGB16_scalar;
	ops->chunky_rgb8to_chunky_rgb16 = ChunkyRGB8toChunkyRGB16_scalar;
	ops->chunky_bgr8to_planar_rgb16 = ChunkyBGR8toPlanarRGB16_scalar;
	ops->chunky_bgra8to_planar_rgb16 = ChunkyBGRA8toPlanarRGB16_scalar;
	ops->chunky_argb8to_planar_rgb16 = ChunkyARGB8toPlanarRGB16_scalar;
	ops->planar_rgb16to_chunky_rgb16 = PlanarRGB16toChunkyRGB16_scalar;
	ops->planar_yuv16to_channel_yuyv16 = PlanarYUV16toChannelYUYV16_scalar;
	ops->planar_yuv16to_chunky_yuyv16 = PlanarYUV16toChunkyYUYV16_scalar;
	ops->chunky_yuyv16to_planar_yuv16 = ChunkyYUYV16toPlanarYUV16_scalar;
	ops->up_shift16 = UpShift16_scalar;
	ops->channel_yuyv16to_planar_yuv16 = ChannelYUYV16toPlanarYUV16_scalar;
	ops->planar_rgb16to_planar_yuv16 = PlanarRGB16toPlanarYUV16_scalar;
	ops->planar_yuv16to_planar_rgb16 = PlanarYUV16toPlanarRGB16_scalar;
	ops->chunky_rgb16to_chunky_yuv16 = ChunkyRGB16toChunkyYUV16_scalar;
	ops->rgb48_vertical_shift_zoom = RGB48VerticalShiftZoom_scalar;
	ops->rgb48_vertical_shift_zoom_fine = RGB48VerticalShiftZoomFine_scalar;
	ops->rgb48_vertical_shift = RGB48VerticalShift_scalar;
	ops->rgb48_hori_shift_zoom = RGB48HoriShiftZoom_scalar;
	ops->rgba64_hori_shift_zoom = RGBA64HoriShiftZoom_scalar;
	ops->rgb48_hori_shift = RGB48HoriShift_scalar;
	ops->rgba64_hori_shift = RGBA64HoriShift_scalar;
	ops->rgb48_hori_shift_anaglyph = RGB48HoriShiftAnaglyph_scalar;
	ops->ghost_bust = GhostBust_scalar;
	ops->ghost_bust_rc = GhostBustRC_scalar;
	ops->process_line3_d = ProcessLine3D_scalar;
	ops->reconstruct_sample_frame_to_buffer = ReconstructSampleFrameToBuffer_scalar;
	ops->convert_rgb32to10bit_yuv_frame = ConvertRGB32to10bitYUVFrame_scalar;
	ops->convert_yuyv_to_frame16s = ConvertYUYVToFrame16s_scalar;
	ops->convert_byr1_to_frame16s = ConvertBYR1ToFrame16s_scalar;
	ops->convert_byr2_to_frame16s = ConvertBYR2ToFrame16s_scalar;
	ops->convert_packed_to_byr2 = ConvertPackedToBYR2_scalar;
	ops->convert_packed_to_byr3 = ConvertPackedToBYR3_scalar;
	ops->convert_byr3_to_packed = ConvertBYR3ToPacked_scalar;
	ops->convert_byr4_to_packed = ConvertBYR4ToPacked_scalar;
	ops->convert_byr3_to_frame16s = ConvertBYR3ToFrame16s_scalar;
	ops->convert_lowpass_rgb444_to_rgba64 = ConvertLowpassRGB444ToRGBA64_scalar;
	ops->convert_lowpass_rgb444_to_b64_a = ConvertLowpassRGB444ToB64A_scalar;
	ops->convert_lowpass16s_to_rgb_no_ipp_fast = ConvertLowpass16sToRGBNoIPPFast_scalar;
	ops->convert_lowpass16s_rgb48_to_rgb = ConvertLowpass16sRGB48ToRGB_scalar;
	ops->convert_lowpass16s_rgba64_to_rgba64 = ConvertLowpass16sRGBA64ToRGBA64_scalar;
	ops->convert_lowpass16s_to_yuv = ConvertLowpass16sToYUV_scalar;
	ops->convert_lowpass16s_to_yuv64 = ConvertLowpass16sToYUV64_scalar;
	ops->convert_lowpass16s_to_yr16 = ConvertLowpass16sToYR16_scalar;
	ops->convert_lowpass16s10bit_to_yuv = ConvertLowpass16s10bitToYUV_scalar;
	ops->convert_lowpass16s10bit_to_v210 = ConvertLowpass16s10bitToV210_scalar;
	ops->filter_temporal = FilterTemporal_scalar;
	ops->filter_temporal16s = FilterTemporal16s_scalar;
	ops->filter_temporal_row8u_to16s = FilterTemporalRow8uTo16s_scalar;
	ops->filter_temporal_row_yuyv_channel_to16s = FilterTemporalRowYUYVChannelTo16s_scalar;
	ops->filter_temporal_row_uyvy_channel_to16s = FilterTemporalRowUYVYChannelTo16s_scalar;
	ops->invert_temporal16s = InvertTemporal16s_scalar;
	ops->filter_interlaced = FilterInterlaced_scalar;
	ops->invert_interlaced16s = InvertInterlaced16s_scalar;
	ops->invert_interlaced16s_to8u = InvertInterlaced16sTo8u_scalar;
	ops->invert_interlaced_row16s_to_yuv = InvertInterlacedRow16sToYUV_scalar;
	ops->invert_interlaced_row16s10bit_to_yuv = InvertInterlacedRow16s10bitToYUV_scalar;
	ops->invert_interlaced_row16s10bit_to_uyvy = InvertInterlacedRow16s10bitToUYVY_scalar;
	ops->invert_interlaced_row16s_to_row16u = InvertInterlacedRow16sToRow16u_scalar;
	ops->invert_interlaced_row16s = InvertInterlacedRow16s_scalar;
	ops->invert_interlaced_row16s_to_v210 = InvertInterlacedRow16sToV210_scalar;
	ops->invert_temporal16s8s_to16s = InvertTemporal16s8sTo16s_scalar;
	ops->invert_temporal_quant16s = InvertTemporalQuant16s_scalar;
	ops->invert_temporal_quant16s8s_to16s = InvertTemporalQuant16s8sTo16s_scalar;
	ops->invert_temporal_quarter_even_row16s = InvertTemporalQuarterEvenRow16s_scalar;
	ops->invert_temporal_quarter_odd_row16s = InvertTemporalQuarterOddRow16s_scalar;
	ops->copy_quarter_row_to_buffer = CopyQuarterRowToBuffer_scalar;
	ops->invert_horizontal_strip16s = InvertHorizontalStrip16s_scalar;
	ops->invert_horizontal_strip16s10bit_limit = InvertHorizontalStrip16s10bitLimit_scalar;
	ops->invert_horizontal_strip_descale16s = InvertHorizontalStripDescale16s_scalar;
	ops->invert_horizontal_strip1x16s = InvertHorizontalStrip1x16s_scalar;
	ops->invert_horizontal_strip_prescaled16s = InvertHorizontalStripPrescaled16s_scalar;
	ops->invert_horizontal_strip16s_to_yuyv = InvertHorizontalStrip16sToYUYV_scalar;
	ops->invert_horizontal_strip16s_to_uyvy = InvertHorizontalStrip16sToUYVY_scalar;
	ops->invert_horizontal_strip16s_to_bayer_yuv = InvertHorizontalStrip16sToBayerYUV_scalar;
	ops->invert_horizontal_strip16s_rgb2_yuv = InvertHorizontalStrip16sRGB2YUV_scalar;
	ops->invert_horizontal_strip16s_rgba2_yuva = InvertHorizontalStrip16sRGBA2YUVA_scalar;
	ops->invert_horizontal_strip16s_rgb2_yr16 = InvertHorizontalStrip16sRGB2YR16_scalar;
	ops->invert_horizontal_strip16s_rgb2_b64_a = InvertHorizontalStrip16sRGB2B64A_scalar;
	ops->invert_horizontal_strip16s_rgb2_rg30 = InvertHorizontalStrip16sRGB2RG30_scalar;
	ops->invert_horizontal_bypass_strip16s_to_row16u = InvertHorizontalBypassStrip16sToRow16u_scalar;
	ops->convert_yuv16s_row_to_v210 = ConvertYUV16sRowToV210_scalar;
	ops->convert_yuv16u_row_to_yuv = ConvertYUV16uRowToYUV_scalar;
	ops->convert_yuv16u_row_to_v210 = ConvertYUV16uRowToV210_scalar;
	ops->convert_v210_row_to_planar16s = ConvertV210RowToPlanar16s_scalar;
	ops->unpack_row_yuv16s = UnpackRowYUV16s_scalar;
	ops->unpack_yuv_row16s = UnpackYUVRow16s_scalar;
	ops->convert_planar_rgb16u_to_packed_b64_a = ConvertPlanarRGB16uToPackedB64A_scalar;
	ops->convert_planar_rgb16u_to_packed_rgb32 = ConvertPlanarRGB16uToPackedRGB32_scalar;
	ops->convert_planar_rgb16u_to_packed_rgb24 = ConvertPlanarRGB16uToPackedRGB24_scalar;
	ops->convert_planar_rgb16u_to_packed_rgba64 = ConvertPlanarRGB16uToPackedRGBA64_scalar;
	ops->convert_planar_rgb16u_to_packed_rgb30 = ConvertPlanarRGB16uToPackedRGB30_scalar;
	ops->convert_yuv_strip_planar16u_to_packed = ConvertYUVStripPlanar16uToPacked_scalar;
	ops->convert_cgrg_bto_vsrgb = ConvertCGRGBtoVSRGB_scalar;
	ops->convert_yuv_row16u_to_bgra64 = ConvertYUVRow16uToBGRA64_scalar;
	ops->convert_yuv_row16u_to_yuv444 = ConvertYUVRow16uToYUV444_scalar;
	ops->convert_planar_yuv_to_yr16 = ConvertPlanarYUVToYR16_scalar;
	ops->convert_unpacked16s_row_to_packed8u = ConvertUnpacked16sRowToPacked8u_scalar;
	ops->convert_unpacked16s_row_to_yu64 = ConvertUnpacked16sRowToYU64_scalar;
	ops->convert_unpacked16s_row_to_b64_a = ConvertUnpacked16sRowToB64A_scalar;
	ops->convert_unpacked16s_row_to_rgb30 = ConvertUnpacked16sRowToRGB30_scalar;
	ops->convert_unpacked16s_row_to_rgba64 = ConvertUnpacked16sRowToRGBA64_scalar;
	ops->convert_rgb2_yuv = ConvertRGB2YUV_scalar;
	ops->convert_rgb2_uyvy = ConvertRGB2UYVY_scalar;
	ops->convert_rgba48to_rgb32 = ConvertRGBA48toRGB32_scalar;
	ops->convert_rgb48to_rgb24 = ConvertRGB48toRGB24_scalar;
	ops->convert_yuv16_to_cb_y_cr_y_8bit = ConvertYUV16ToCbYCrY_8bit_scalar;
	ops->filter_horizontal_row_byr3_16s = FilterHorizontalRowBYR3_16s_scalar;
	ops->filter_horizontal_row_rgb30_16s = FilterHorizontalRowRGB30_16s_scalar;
	ops->filter_horizontal_row10bit16s = FilterHorizontalRow10bit16s_scalar;
	ops->filter_horizontal_row_scaled16s = FilterHorizontalRowScaled16s_scalar;
	ops->filter_horizontal_row_scaled16s_difference_filtered = FilterHorizontalRowScaled16sDifferenceFiltered_scalar;
	ops->filter_horizontal_row_quant16s = FilterHorizontalRowQuant16s_scalar;
	ops->filter_spatial_quant16s = FilterSpatialQuant16s_scalar;
	ops->filter_spatial_quant_difference_ll16s = FilterSpatialQuantDifferenceLL16s_scalar;
	ops->filter_spatial_v210_quant16s = FilterSpatialV210Quant16s_scalar;
	ops->filter_spatial_yuv_quant16s = FilterSpatialYUVQuant16s_scalar;
	ops->invert_horizontal_row16s8s_to16s_buffered = InvertHorizontalRow16s8sTo16sBuffered_scalar;
	ops->invert_horizontal_row16s = InvertHorizontalRow16s_scalar;
	ops->bypass_horizontal_row16s = BypassHorizontalRow16s_scalar;
	ops->invert_horizontal_row8s_buffered = InvertHorizontalRow8sBuffered_scalar;
	ops->invert_spatial_quant16s = InvertSpatialQuant16s_scalar;
	ops->invert_spatial_quant_descale16s = InvertSpatialQuantDescale16s_scalar;
	ops->invert_spatial_prescaled_quant8s = InvertSpatialPrescaledQuant8s_scalar;
	ops->invert_spatial8s_to16s = InvertSpatial8sTo16s_scalar;
	ops->invert_horizontal_strip_rgb16s_to_packed_yuv8u = InvertHorizontalStripRGB16sToPackedYUV8u_scalar;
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
