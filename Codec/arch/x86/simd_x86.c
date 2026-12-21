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
	ops->convert_lines_to_output = ConvertLinesToOutput_sse2;
	ops->fast_blend_wp13 = FastBlendWP13_sse2;
	ops->fast_blur_v = FastBlurV_sse2;
	ops->fast_sharpening_blur_v = FastSharpeningBlurV_sse2;
	ops->no_demosaic_raw = NoDemosaicRAW_sse2;
	ops->row16u_half2_output_format = Row16uHalf2OutputFormat_sse2;
	ops->row16u_quarter2_output_format = Row16uQuarter2OutputFormat_sse2;
	ops->invert_horizontal_strip_16s_bayer_thru_lut = InvertHorizontalStrip16sBayerThruLUT_sse2;
	ops->invert_horizontal_strip_16s_444_thru_lut = InvertHorizontalStrip16s444ThruLUT_sse2;
	ops->convert_4444_lines_to_output = Convert4444LinesToOutput_sse2;
	ops->fast_sharpening_blur_vwp13 = FastSharpeningBlurVWP13_sse2;
	ops->fast_sharpening_blur_vw13a = FastSharpeningBlurVW13A_sse2;
	ops->color_difference_2_bayer = ColorDifference2Bayer_sse2;
	ops->chunky_rgb16to_planar_rgb16 = ChunkyRGB16toPlanarRGB16_sse2;
	ops->chunky_rgb8to_planar_rgb16 = ChunkyRGB8toPlanarRGB16_sse2;
	ops->chunky_rgb8to_chunky_rgb16 = ChunkyRGB8toChunkyRGB16_sse2;
	ops->chunky_bgr8to_planar_rgb16 = ChunkyBGR8toPlanarRGB16_sse2;
	ops->chunky_bgra8to_planar_rgb16 = ChunkyBGRA8toPlanarRGB16_sse2;
	ops->chunky_argb8to_planar_rgb16 = ChunkyARGB8toPlanarRGB16_sse2;
	ops->planar_rgb16to_chunky_rgb16 = PlanarRGB16toChunkyRGB16_sse2;
	ops->planar_yuv16to_channel_yuyv16 = PlanarYUV16toChannelYUYV16_sse2;
	ops->planar_yuv16to_chunky_yuyv16 = PlanarYUV16toChunkyYUYV16_sse2;
	ops->chunky_yuyv16to_planar_yuv16 = ChunkyYUYV16toPlanarYUV16_sse2;
	ops->up_shift16 = UpShift16_sse2;
	ops->channel_yuyv16to_planar_yuv16 = ChannelYUYV16toPlanarYUV16_sse2;
	ops->planar_rgb16to_planar_yuv16 = PlanarRGB16toPlanarYUV16_sse2;
	ops->planar_yuv16to_planar_rgb16 = PlanarYUV16toPlanarRGB16_sse2;
	ops->chunky_rgb16to_chunky_yuv16 = ChunkyRGB16toChunkyYUV16_sse2;
	ops->rgb48_vertical_shift_zoom = RGB48VerticalShiftZoom_sse2;
	ops->rgb48_vertical_shift_zoom_fine = RGB48VerticalShiftZoomFine_sse2;
	ops->rgb48_vertical_shift = RGB48VerticalShift_sse2;
	ops->rgb48_hori_shift_zoom = RGB48HoriShiftZoom_sse2;
	ops->rgba64_hori_shift_zoom = RGBA64HoriShiftZoom_sse2;
	ops->rgb48_hori_shift = RGB48HoriShift_sse2;
	ops->rgba64_hori_shift = RGBA64HoriShift_sse2;
	ops->rgb48_hori_shift_anaglyph = RGB48HoriShiftAnaglyph_sse2;
	ops->ghost_bust = GhostBust_sse2;
	ops->ghost_bust_rc = GhostBustRC_sse2;
	ops->process_line3_d = ProcessLine3D_sse2;
	ops->reconstruct_sample_frame_to_buffer = ReconstructSampleFrameToBuffer_sse2;
	ops->convert_rgb32to10bit_yuv_frame = ConvertRGB32to10bitYUVFrame_sse2;
	ops->convert_yuyv_to_frame16s = ConvertYUYVToFrame16s_sse2;
	ops->convert_byr1_to_frame16s = ConvertBYR1ToFrame16s_sse2;
	ops->convert_byr2_to_frame16s = ConvertBYR2ToFrame16s_sse2;
	ops->convert_packed_to_byr2 = ConvertPackedToBYR2_sse2;
	ops->convert_packed_to_byr3 = ConvertPackedToBYR3_sse2;
	ops->convert_byr3_to_packed = ConvertBYR3ToPacked_sse2;
	ops->convert_byr4_to_packed = ConvertBYR4ToPacked_sse2;
	ops->convert_byr3_to_frame16s = ConvertBYR3ToFrame16s_sse2;
	ops->convert_lowpass_rgb444_to_rgba64 = ConvertLowpassRGB444ToRGBA64_sse2;
	ops->convert_lowpass_rgb444_to_b64_a = ConvertLowpassRGB444ToB64A_sse2;
	ops->convert_lowpass16s_to_rgb_no_ipp_fast = ConvertLowpass16sToRGBNoIPPFast_sse2;
	ops->convert_lowpass16s_rgb48_to_rgb = ConvertLowpass16sRGB48ToRGB_sse2;
	ops->convert_lowpass16s_rgba64_to_rgba64 = ConvertLowpass16sRGBA64ToRGBA64_sse2;
	ops->convert_lowpass16s_to_yuv = ConvertLowpass16sToYUV_sse2;
	ops->convert_lowpass16s_to_yuv64 = ConvertLowpass16sToYUV64_sse2;
	ops->convert_lowpass16s_to_yr16 = ConvertLowpass16sToYR16_sse2;
	ops->convert_lowpass16s10bit_to_yuv = ConvertLowpass16s10bitToYUV_sse2;
	ops->convert_lowpass16s10bit_to_v210 = ConvertLowpass16s10bitToV210_sse2;
	ops->filter_temporal = FilterTemporal_sse2;
	ops->filter_temporal16s = FilterTemporal16s_sse2;
	ops->filter_temporal_row8u_to16s = FilterTemporalRow8uTo16s_sse2;
	ops->filter_temporal_row_yuyv_channel_to16s = FilterTemporalRowYUYVChannelTo16s_sse2;
	ops->filter_temporal_row_uyvy_channel_to16s = FilterTemporalRowUYVYChannelTo16s_sse2;
	ops->invert_temporal16s = InvertTemporal16s_sse2;
	ops->filter_interlaced = FilterInterlaced_sse2;
	ops->invert_interlaced16s = InvertInterlaced16s_sse2;
	ops->invert_interlaced16s_to8u = InvertInterlaced16sTo8u_sse2;
	ops->invert_interlaced_row16s_to_yuv = InvertInterlacedRow16sToYUV_sse2;
	ops->invert_interlaced_row16s10bit_to_yuv = InvertInterlacedRow16s10bitToYUV_sse2;
	ops->invert_interlaced_row16s10bit_to_uyvy = InvertInterlacedRow16s10bitToUYVY_sse2;
	ops->invert_interlaced_row16s_to_row16u = InvertInterlacedRow16sToRow16u_sse2;
	ops->invert_interlaced_row16s = InvertInterlacedRow16s_sse2;
	ops->invert_interlaced_row16s_to_v210 = InvertInterlacedRow16sToV210_sse2;
	ops->invert_temporal16s8s_to16s = InvertTemporal16s8sTo16s_sse2;
	ops->invert_temporal_quant16s = InvertTemporalQuant16s_sse2;
	ops->invert_temporal_quant16s8s_to16s = InvertTemporalQuant16s8sTo16s_sse2;
	ops->invert_temporal_quarter_even_row16s = InvertTemporalQuarterEvenRow16s_sse2;
	ops->invert_temporal_quarter_odd_row16s = InvertTemporalQuarterOddRow16s_sse2;
	ops->copy_quarter_row_to_buffer = CopyQuarterRowToBuffer_sse2;
	ops->invert_horizontal_strip16s = InvertHorizontalStrip16s_sse2;
	ops->invert_horizontal_strip16s10bit_limit = InvertHorizontalStrip16s10bitLimit_sse2;
	ops->invert_horizontal_strip_descale16s = InvertHorizontalStripDescale16s_sse2;
	ops->invert_horizontal_strip1x16s = InvertHorizontalStrip1x16s_sse2;
	ops->invert_horizontal_strip_prescaled16s = InvertHorizontalStripPrescaled16s_sse2;
	ops->invert_horizontal_strip16s_to_yuyv = InvertHorizontalStrip16sToYUYV_sse2;
	ops->invert_horizontal_strip16s_to_uyvy = InvertHorizontalStrip16sToUYVY_sse2;
	ops->invert_horizontal_strip16s_to_bayer_yuv = InvertHorizontalStrip16sToBayerYUV_sse2;
	ops->invert_horizontal_strip16s_rgb2_yuv = InvertHorizontalStrip16sRGB2YUV_sse2;
	ops->invert_horizontal_strip16s_rgba2_yuva = InvertHorizontalStrip16sRGBA2YUVA_sse2;
	ops->invert_horizontal_strip16s_rgb2_yr16 = InvertHorizontalStrip16sRGB2YR16_sse2;
	ops->invert_horizontal_strip16s_rgb2_b64_a = InvertHorizontalStrip16sRGB2B64A_sse2;
	ops->invert_horizontal_strip16s_rgb2_rg30 = InvertHorizontalStrip16sRGB2RG30_sse2;
	ops->invert_horizontal_bypass_strip16s_to_row16u = InvertHorizontalBypassStrip16sToRow16u_sse2;
	ops->convert_yuv16s_row_to_v210 = ConvertYUV16sRowToV210_sse2;
	ops->convert_yuv16u_row_to_yuv = ConvertYUV16uRowToYUV_sse2;
	ops->convert_yuv16u_row_to_v210 = ConvertYUV16uRowToV210_sse2;
	ops->convert_v210_row_to_planar16s = ConvertV210RowToPlanar16s_sse2;
	ops->unpack_row_yuv16s = UnpackRowYUV16s_sse2;
	ops->unpack_yuv_row16s = UnpackYUVRow16s_sse2;
	ops->convert_planar_rgb16u_to_packed_b64_a = ConvertPlanarRGB16uToPackedB64A_sse2;
	ops->convert_planar_rgb16u_to_packed_rgb32 = ConvertPlanarRGB16uToPackedRGB32_sse2;
	ops->convert_planar_rgb16u_to_packed_rgb24 = ConvertPlanarRGB16uToPackedRGB24_sse2;
	ops->convert_planar_rgb16u_to_packed_rgba64 = ConvertPlanarRGB16uToPackedRGBA64_sse2;
	ops->convert_planar_rgb16u_to_packed_rgb30 = ConvertPlanarRGB16uToPackedRGB30_sse2;
	ops->convert_yuv_strip_planar16u_to_packed = ConvertYUVStripPlanar16uToPacked_sse2;
	ops->convert_cgrg_bto_vsrgb = ConvertCGRGBtoVSRGB_sse2;
	ops->convert_yuv_row16u_to_bgra64 = ConvertYUVRow16uToBGRA64_sse2;
	ops->convert_yuv_row16u_to_yuv444 = ConvertYUVRow16uToYUV444_sse2;
	ops->convert_planar_yuv_to_yr16 = ConvertPlanarYUVToYR16_sse2;
	ops->convert_unpacked16s_row_to_packed8u = ConvertUnpacked16sRowToPacked8u_sse2;
	ops->convert_unpacked16s_row_to_yu64 = ConvertUnpacked16sRowToYU64_sse2;
	ops->convert_unpacked16s_row_to_b64_a = ConvertUnpacked16sRowToB64A_sse2;
	ops->convert_unpacked16s_row_to_rgb30 = ConvertUnpacked16sRowToRGB30_sse2;
	ops->convert_unpacked16s_row_to_rgba64 = ConvertUnpacked16sRowToRGBA64_sse2;
	ops->convert_rgb2_yuv = ConvertRGB2YUV_sse2;
	ops->convert_rgb2_uyvy = ConvertRGB2UYVY_sse2;
	ops->convert_rgba48to_rgb32 = ConvertRGBA48toRGB32_sse2;
	ops->convert_rgb48to_rgb24 = ConvertRGB48toRGB24_sse2;
	ops->convert_yuv16_to_cb_y_cr_y_8bit = ConvertYUV16ToCbYCrY_8bit_sse2;
	ops->filter_horizontal_row_byr3_16s = FilterHorizontalRowBYR3_16s_sse2;
	ops->filter_horizontal_row_rgb30_16s = FilterHorizontalRowRGB30_16s_sse2;
	ops->filter_horizontal_row10bit16s = FilterHorizontalRow10bit16s_sse2;
	ops->filter_horizontal_row_scaled16s = FilterHorizontalRowScaled16s_sse2;
	ops->filter_horizontal_row_scaled16s_difference_filtered = FilterHorizontalRowScaled16sDifferenceFiltered_sse2;
	ops->filter_horizontal_row_quant16s = FilterHorizontalRowQuant16s_sse2;
	ops->filter_spatial_quant16s = FilterSpatialQuant16s_sse2;
	ops->filter_spatial_quant_difference_ll16s = FilterSpatialQuantDifferenceLL16s_sse2;
	ops->filter_spatial_v210_quant16s = FilterSpatialV210Quant16s_sse2;
	ops->filter_spatial_yuv_quant16s = FilterSpatialYUVQuant16s_sse2;
	ops->invert_horizontal_row16s8s_to16s_buffered = InvertHorizontalRow16s8sTo16sBuffered_sse2;
	ops->invert_horizontal_row16s = InvertHorizontalRow16s_sse2;
	ops->bypass_horizontal_row16s = BypassHorizontalRow16s_sse2;
	ops->invert_horizontal_row8s_buffered = InvertHorizontalRow8sBuffered_sse2;
	ops->invert_spatial_quant16s = InvertSpatialQuant16s_sse2;
	ops->invert_spatial_quant_descale16s = InvertSpatialQuantDescale16s_sse2;
	ops->invert_spatial_prescaled_quant8s = InvertSpatialPrescaledQuant8s_sse2;
	ops->invert_spatial8s_to16s = InvertSpatial8sTo16s_sse2;
	ops->invert_horizontal_strip_rgb16s_to_packed_yuv8u = InvertHorizontalStripRGB16sToPackedYUV8u_sse2;
}

#endif /* CFHD_HAS_X86_SSE2 */
