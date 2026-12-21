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

struct decoder;
struct frame_info;
struct frame;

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

	/* Bayer/output-conversion kernels (Codec/bayer.c -> Codec/arch/x86/bayer_sse2.c) */
	void (*convert_lines_to_output)(struct decoder *decoder, int width, int height, int linenum,
	                                unsigned short *src, uint8_t *output, int pitch,
	                                int format, int whitepoint, int flags);
	void (*fast_blend_wp13)(short *Aptr, short *Bptr, short *output, int bytes);
	void (*fast_blur_v)(unsigned short *Aptr, unsigned short *Bptr, unsigned short *Cptr,
	                    unsigned short *output, int pixels);
	void (*fast_sharpening_blur_v)(unsigned short *Aptr, unsigned short *Bptr, unsigned short *Cptr,
	                               unsigned short *Dptr, unsigned short *Eptr,
	                               unsigned short *output, int pixels, int sharpness);
	void (*no_demosaic_raw)(struct decoder *decoder, struct frame_info *info, int thread_index,
	                        uint8_t *output, int pitch, uint8_t *scratch, int scratchsize);
	void (*row16u_half2_output_format)(struct decoder *decoder, struct frame_info *info,
	                                   int thread_index, uint8_t *output, int pitch, int frame,
	                                   uint8_t *scratch, int scratchsize, int threading);
	void (*row16u_quarter2_output_format)(struct decoder *decoder, struct frame_info *info,
	                                      int thread_index, uint8_t *output, int pitch, int frame,
	                                      uint8_t *scratch, size_t scratchsize, int threading,
	                                      uint8_t *channeldata[], int channelpitch[]);
	void (*invert_horizontal_strip_16s_bayer_thru_lut)(
	        struct decoder *decoder, int thread_index,
	        PIXEL *lowpass_band[], int lowpass_pitch[],
	        PIXEL *highpass_band[], int highpass_pitch[],
	        uint8_t *output_image, int output_pitch,
	        ROI roi, int precision, int format);
	void (*invert_horizontal_strip_16s_444_thru_lut)(
	        struct decoder *decoder, int thread_index,
	        PIXEL *lowpass_band[], int lowpass_pitch[],
	        PIXEL *highpass_band[], int highpass_pitch[],
	        uint8_t *output_image, int output_pitch,
	        ROI roi, int precision, int format);
	void (*convert_4444_lines_to_output)(struct decoder *decoder, int width, int height, int linenum,
	                                     unsigned short *src, uint8_t *output, int pitch,
	                                     int format, int whitepoint, int flags);

	/* Codec/DemoasicFrames.cpp -> Codec/arch/x86/demosaic_sse2.cpp */
	void (*fast_sharpening_blur_vwp13)(short *Aptr, short *Bptr, short *Cptr, short *Dptr, short *Eptr,
	                                   int pitch, int edgenear, short *output, int pixels,
	                                   float sharpness, int resolution, int channel_blend_type);
	void (*fast_sharpening_blur_vw13a)(short *Aptr, short *Bptr, short *Cptr, short *Dptr, short *Eptr,
	                                   int pitch, int edgenear, short *output, int pixels,
	                                   float sharpness, int resolution, int channel_blend_type);
	void (*color_difference_2_bayer)(int width, unsigned short *srcptr, int bayer_pitch, int bayer_format);

	/* Codec/RGB2YUV.c -> Codec/arch/x86/rgb2yuv_sse2.c */
	void (*chunky_rgb16to_planar_rgb16)(unsigned short *in_rgb16, unsigned short *out_rgb16, int width);
	void (*chunky_rgb8to_planar_rgb16)(unsigned char *in_rgb8, unsigned short *out_rgb16, int width);
	void (*chunky_rgb8to_chunky_rgb16)(unsigned char *in_rgb8, unsigned short *out_rgb16, int width);
	void (*chunky_bgr8to_planar_rgb16)(unsigned char *in_rgb8, unsigned short *out_rgb16, int width);
	void (*chunky_bgra8to_planar_rgb16)(unsigned char *in_rgb8, unsigned short *out_rgb16, int width);
	void (*chunky_argb8to_planar_rgb16)(unsigned char *in_rgb8, unsigned short *out_rgb16, int width);
	void (*planar_rgb16to_chunky_rgb16)(unsigned short *in_rgb16, unsigned short *out_rgb16, int width);
	void (*planar_yuv16to_channel_yuyv16)(unsigned short *in_YUV, unsigned short *planar_output[], int width, int colorspace, int shift);
	void (*planar_yuv16to_chunky_yuyv16)(unsigned short *in_YUV, unsigned short *out_YUYV, int width, int colorspace);
	void (*chunky_yuyv16to_planar_yuv16)(unsigned short *in_YUYV, unsigned short *out_YUV, int width, int colorspace);
	void (*up_shift16)(unsigned short *in_rgb16, int pixels, int upshift, int saturate);
	void (*channel_yuyv16to_planar_yuv16)(unsigned short *planar_output[], unsigned short *out_YUV, int width, int colorspace);
	void (*planar_rgb16to_planar_yuv16)(unsigned short *linebufRGB, unsigned short *linebufYUV, int width, int colorspace);
	void (*planar_yuv16to_planar_rgb16)(unsigned short *linebufYUV, unsigned short *linebufRGB, int width, int colorspace);
	void (*chunky_rgb16to_chunky_yuv16)(unsigned short *linebufRGB, unsigned short *linebufYUV, int width, int colorspace);

	/* Codec/decoder.c -> Codec/arch/x86/decoder_sse2.c */
	void (*rgb48_vertical_shift_zoom)(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int widthbytes, int height, int pitch, float offset, float zoom);
	void (*rgb48_vertical_shift_zoom_fine)(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int widthbytes, int height, int pitch, float offset, float zoom, int xx);
	void (*rgb48_vertical_shift)(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int widthbytes, int height, int pitch, float offset);
	void (*rgb48_hori_shift_zoom)(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int width, int height, int line, float hoffset, float roffset, float zoom, int flip, float frameTilt, int eye);
	void (*rgba64_hori_shift_zoom)(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int width, int height, int line, float hoffset, float roffset, float zoom, int flip, float frameTilt, int eye);
	void (*rgb48_hori_shift)(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int width, float offset, int flip);
	void (*rgba64_hori_shift)(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int width, float offset, int flip);
	void (*rgb48_hori_shift_anaglyph)(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int width, float offsetR, float offsetG, float offsetB , int flipR, int flipG, int flipB);
	void (*ghost_bust)(struct decoder *decoder, unsigned short *sbaseL, unsigned short *sbaseR, int width, int ileakL, int ileakR);
	void (*ghost_bust_rc)(struct decoder *decoder, unsigned short *sbase, int width, int ileakL, int ileakR);
	void (*process_line3_d)(struct decoder *decoder, uint8_t *buffer, int bufferremain, uint8_t *output, int pitch, uint8_t *source_buffer, int source_pitch, int channel_offset, int y, int blank);
	void (*reconstruct_sample_frame_to_buffer)(struct decoder *decoder, int frame, uint8_t *output, int pitch);

	/* Codec/frame.c -> Codec/arch/x86/frame_sse2.c */
	void (*convert_rgb32to10bit_yuv_frame)(uint8_t *rgb, int pitch, struct frame *frame, uint8_t *scratch, int scratchsize, int color_space, int precision, int srcHasAlpha, int rgbaswap);
	void (*convert_yuyv_to_frame16s)(uint8_t *yuv, int pitch, struct frame *frame, uint8_t *buffer);
	void (*convert_byr1_to_frame16s)(int bayer_format, uint8_t *data, int pitch, struct frame *frame, uint8_t *buffer);
	void (*convert_byr2_to_frame16s)(uint8_t *data, int pitch, struct frame *frame, uint8_t *buffer);
	int (*convert_packed_to_byr2)(int width, int height, uint32_t *uncompressed_chunk, uint32_t uncompressed_size, uint8_t *output_buffer, int output_pitch, unsigned short *curve);
	int (*convert_packed_to_byr3)(int width, int height, uint32_t *uncompressed_chunk, uint32_t uncompressed_size, uint8_t *output_buffer, int output_pitch);
	int (*convert_byr3_to_packed)(uint8_t *data, int pitch, int width, int height, uint8_t *buffer);
	int (*convert_byr4_to_packed)(uint8_t *data, int pitch, int width, int height, uint8_t *buffer, int bayer_format);
	void (*convert_byr3_to_frame16s)(uint8_t *data, int pitch, struct frame *frame, uint8_t *buffer);
	void (*convert_lowpass_rgb444_to_rgba64)(PIXEL *plane_array[], int pitch_array[], uint8_t *output_buffer, int output_pitch, ROI roi, bool inverted, int shift);
	void (*convert_lowpass_rgb444_to_b64_a)(PIXEL *plane_array[], int pitch_array[], uint8_t *output_buffer, int output_pitch, ROI roi, bool inverted, int shift, int num_channels);
	void (*convert_lowpass16s_to_rgb_no_ipp_fast)(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, int colorspace, bool inverted, int descale);
	void (*convert_lowpass16s_rgb48_to_rgb)(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, int colorspace, bool inverted, int descale, int num_channels);
	void (*convert_lowpass16s_rgba64_to_rgba64)(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int descale, int num_channels, int format);
	void (*convert_lowpass16s_to_yuv)(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, bool inverted);
	void (*convert_lowpass16s_to_yuv64)(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, bool inverted, int precision);
	void (*convert_lowpass16s_to_yr16)(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, bool inverted, int precision);
	void (*convert_lowpass16s10bit_to_yuv)(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, bool inverted, int lineskip);
	void (*convert_lowpass16s10bit_to_v210)(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, bool inverted);

	/* Codec/temporal.c -> Codec/arch/x86/temporal_extra_sse2.c */
	void (*filter_temporal)(PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch, ROI roi);
	void (*filter_temporal16s)(PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch, ROI roi);
	void (*filter_temporal_row8u_to16s)(PIXEL8U *row1, PIXEL8U *row2, int length, PIXEL16S *lowpass, PIXEL16S *highpass, int offset);
	void (*filter_temporal_row_yuyv_channel_to16s)(uint8_t *row1, uint8_t *row2, int frame_width, int channel, PIXEL *lowpass, PIXEL *highpass, int offset, int precision, int limit_yuv);
	void (*filter_temporal_row_uyvy_channel_to16s)(uint8_t *row1, uint8_t *row2, int frame_width, int channel, PIXEL *lowpass, PIXEL *highpass, int offset, int precision, int limit_yuv);
	void (*invert_temporal16s)(PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch, PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, ROI roi);
	void (*filter_interlaced)(PIXEL *frame, int frame_pitch, PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch, ROI roi);
	void (*invert_interlaced16s)(PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch, PIXEL *even, int even_pitch, PIXEL *odd, int odd_pitch, ROI roi);
	void (*invert_interlaced16s_to8u)(PIXEL16S *lowpass, int lowpass_pitch, PIXEL16S *highpass, int highpass_pitch, PIXEL8U *even_field, int even_pitch, PIXEL8U *odd_field, int odd_pitch, ROI roi);
	void (*invert_interlaced_row16s_to_yuv)(PIXEL *lowpass[], PIXEL *highpass[], int num_channels, uint8_t *output, int pitch, int output_width, int frame_width, int chroma_offset, int format);
	void (*invert_interlaced_row16s10bit_to_yuv)(PIXEL *lowpass[], PIXEL *highpass[], int num_channels, uint8_t *output, int pitch, int output_width, int frame_width, int chroma_offset);
	void (*invert_interlaced_row16s10bit_to_uyvy)(PIXEL *lowpass[], PIXEL *highpass[], int num_channels, uint8_t *output, int pitch, int output_width, int frame_width, int chroma_offset);
	void (*invert_interlaced_row16s_to_row16u)(PIXEL *lowpass, PIXEL *highpass, PIXEL16U *output, int pitch, int output_width, int frame_width, int chroma_offset, int precision);
	void (*invert_interlaced_row16s)(PIXEL *lowpass[], PIXEL *highpass[], int num_channels, uint8_t *output, int pitch, int output_width, int frame_width, char *buffer, size_t buffer_size, int format, int colorspace, int chroma_offset, int precision, int row);
	void (*invert_interlaced_row16s_to_v210)(PIXEL *lowpass[], PIXEL *highpass[], int num_channels, uint8_t *output, int pitch, int output_width, int frame_width, char *buffer, size_t buffer_size, int format, int chroma_offset, int precision);
	void (*invert_temporal16s8s_to16s)(PIXEL *lowpass, int lowpass_quantization, int lowpass_pitch, PIXEL8S *highpass, int highpass_quantization, int highpass_pitch, PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, ROI roi);
	void (*invert_temporal_quant16s)(PIXEL *lowpass, int lowpass_quantization, int lowpass_pitch, PIXEL *highpass, int highpass_quantization, int highpass_pitch, PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, ROI roi, PIXEL *buffer, size_t buffer_size, int precision);
	void (*invert_temporal_quant16s8s_to16s)(PIXEL *lowpass, int lowpass_quantization, int lowpass_pitch, PIXEL8S *highpass, int highpass_quantization, int highpass_pitch, PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, ROI roi, PIXEL *buffer, size_t buffer_size);
	void (*invert_temporal_quarter_even_row16s)(PIXEL *lowpass, PIXEL *highpass, PIXEL *output, int width, int precision);
	void (*invert_temporal_quarter_odd_row16s)(PIXEL *lowpass, PIXEL *highpass, PIXEL *output, int width, int precision);
	void (*copy_quarter_row_to_buffer)(PIXEL **input, int num_channels, uint8_t *output, int width, int precision, int format);

	/* Codec/InvertHorizontalStrip16s.c -> Codec/arch/x86/invert_horiz_sse2.c */
	void (*invert_horizontal_strip16s)(PIXEL *lowpass_band, int lowpass_pitch, PIXEL *highpass_band, int highpass_pitch, PIXEL *output_image, int output_pitch, ROI roi);
	void (*invert_horizontal_strip16s10bit_limit)(PIXEL *lowpass_band, int lowpass_pitch, PIXEL *highpass_band, int highpass_pitch, PIXEL *output_image, int output_pitch, ROI roi);
	void (*invert_horizontal_strip_descale16s)(PIXEL *lowpass_band, int lowpass_pitch, PIXEL *highpass_band, int highpass_pitch, PIXEL *output_image, int output_pitch, ROI roi, int descale);
	void (*invert_horizontal_strip1x16s)(PIXEL *lowpass_band, int lowpass_pitch, PIXEL *highpass_band, int highpass_pitch, PIXEL *output_image, int output_pitch, ROI roi);
	void (*invert_horizontal_strip_prescaled16s)(PIXEL *lowpass_band, int lowpass_pitch, PIXEL *highpass_band, int highpass_pitch, PIXEL *output_image, int output_pitch, ROI roi);
	void (*invert_horizontal_strip16s_to_yuyv)(PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision);
	void (*invert_horizontal_strip16s_to_uyvy)(PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision);
	void (*invert_horizontal_strip16s_to_bayer_yuv)(struct decoder *decoder, int thread_index, PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision, int format);
	void (*invert_horizontal_strip16s_rgb2_yuv)(struct decoder *decoder, int thread_index, PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision, int format);
	void (*invert_horizontal_strip16s_rgba2_yuva)(struct decoder *decoder, int thread_index, PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision, int format);
	void (*invert_horizontal_strip16s_rgb2_yr16)(struct decoder *decoder, int thread_index, PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision, int format);
	void (*invert_horizontal_strip16s_rgb2_b64_a)(struct decoder *decoder, int thread_index, PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision, int format);
	void (*invert_horizontal_strip16s_rgb2_rg30)(struct decoder *decoder, int thread_index, PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision, int format);
	void (*invert_horizontal_bypass_strip16s_to_row16u)(PIXEL *lowpass_band, int lowpass_pitch, PIXEL16U *output, int output_pitch, ROI roi, int precision);

	/* Codec/convert.c -> Codec/arch/x86/convert_sse2.c */
	void (*convert_yuv16s_row_to_v210)(PIXEL *input, uint8_t *output, int frame_width);
	void (*convert_yuv16u_row_to_yuv)(PIXEL16U *y_input, PIXEL16U *u_input, PIXEL16U *v_input, uint8_t *yuv_output, int length);
	void (*convert_yuv16u_row_to_v210)(PIXEL16U *y_input, PIXEL16U *u_input, PIXEL16U *v_input, uint32_t *output, int length);
	void (*convert_v210_row_to_planar16s)(uint8_t *input, int length, PIXEL *y_output, PIXEL *u_output, PIXEL *v_output);
	void (*unpack_row_yuv16s)(uint8_t *input, PIXEL *output, int width, int channel, int format, int shift, int limit_yuv, int conv_601_709);
	void (*unpack_yuv_row16s)(uint8_t *input, int width, PIXEL *output[3]);
	void (*convert_planar_rgb16u_to_packed_b64_a)(PIXEL *planar_output[], int planar_pitch[], ROI strip, uint8_t *output, int output_pitch, int frame_width);
	void (*convert_planar_rgb16u_to_packed_rgb32)(PIXEL *planar_output[], int planar_pitch[], ROI strip, uint8_t *output, int output_pitch, int frame_width, int shift, int num_channels);
	void (*convert_planar_rgb16u_to_packed_rgb24)(PIXEL *planar_output[], int planar_pitch[], ROI strip, uint8_t *output, int output_pitch, int frame_width, int shift);
	void (*convert_planar_rgb16u_to_packed_rgba64)(PIXEL *planar_output[], int planar_pitch[], ROI strip, uint8_t *output_buffer, int output_pitch, int frame_width);
	void (*convert_planar_rgb16u_to_packed_rgb30)(PIXEL *planar_output[], int planar_pitch[], ROI strip, uint8_t *output_buffer, int output_pitch, int frame_width, int format, int colorspace);
	void (*convert_yuv_strip_planar16u_to_packed)(PIXEL16U *planar_output[], int planar_pitch[], ROI strip, PIXEL16U *output, int output_pitch, int frame_width, int format);
	void (*convert_cgrg_bto_vsrgb)(PIXEL *sptr, int width, int whitebitdepth, int flags);
	void (*convert_yuv_row16u_to_bgra64)(uint8_t *planar_output[], int planar_pitch[], ROI roi, uint8_t *output_buffer, int output_width, int output_pitch, int format, int colorspace, int *whitebitdepth, int *ret_flags);
	void (*convert_yuv_row16u_to_yuv444)(uint8_t *planar_output[], int planar_pitch[], ROI roi, uint8_t *output_buffer, int output_width, int output_pitch, int format);
	void (*convert_planar_yuv_to_yr16)(PIXEL *planar_output[], int planar_pitch[], ROI roi, uint8_t *output_buffer, int output_width, int output_pitch, int format, int colorspace, bool inverted, int precision);
	void (*convert_unpacked16s_row_to_packed8u)(PIXEL **channel_row_ptr, int num_channels, uint8_t *output_ptr, int length, int format);
	void (*convert_unpacked16s_row_to_yu64)(PIXEL **input, int num_channels, uint8_t *output, int width, const int descale, int precision, int format);
	void (*convert_unpacked16s_row_to_b64_a)(PIXEL **input_plane, int num_channels, uint8_t *output, int width, const int descale, int precision);
	void (*convert_unpacked16s_row_to_rgb30)(PIXEL **input_plane, int num_channels, uint8_t *output, int width, const int descale, int precision, int format, int colorspace);
	void (*convert_unpacked16s_row_to_rgba64)(PIXEL **input_plane, int num_channels, uint8_t *output, int width, const int descale, int precision);
	void (*convert_rgb2_yuv)(PIXEL *rlineptr, PIXEL *glineptr, PIXEL *blineptr, int pitchr, int pitchg, int pitchb, uint8_t *output_image, int output_pitch, int width, int height, int precision, int color_space, int format);
	void (*convert_rgb2_uyvy)(PIXEL *rlineptr, PIXEL *glineptr, PIXEL *blineptr, int pitchr, int pitchg, int pitchb, uint8_t *output_image, int output_pitch, int width, int height, int precision, int color_space, int format);
	void (*convert_rgba48to_rgb32)(PIXEL *rlineptr, PIXEL *glineptr, PIXEL *blineptr, PIXEL *alineptr, int input_pitch, uint8_t *output_image, int output_pitch, int width, int height, int precision, int color_space, int num_channels);
	void (*convert_rgb48to_rgb24)(PIXEL *rlineptr, PIXEL *glineptr, PIXEL *blineptr, int pitchr, int pitchg, int pitchb, uint8_t *output_image, int output_pitch, int width, int height, int precision, int color_space);
	void (*convert_yuv16_to_cb_y_cr_y_8bit)(struct decoder *decoder, int width, int height, int linenum, PIXEL16U *input, uint8_t *output, int pitch, int format, int whitepoint, int flags, int rgb2yuv[3][4], int yoffset);

	/* Codec/spatial.c -> Codec/arch/x86/spatial_extra_sse2.c */
	void (*filter_horizontal_row_byr3_16s)(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width);
	void (*filter_horizontal_row_rgb30_16s)(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, int precision, int format);
	void (*filter_horizontal_row10bit16s)(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, PIXEL *buffer);
	void (*filter_horizontal_row_scaled16s)(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, int lowpass_scale, int highpass_scale);
	void (*filter_horizontal_row_scaled16s_difference_filtered)(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, int lowpass_scale, int highpass_scale, int lp_divisor, int midpoint_prequant);
	void (*filter_horizontal_row_quant16s)(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, int lp_div, int hp_div);
	void (*filter_spatial_quant16s)(PIXEL *input_image, int input_pitch, PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *buffer, size_t buffer_size, ROI roi, int quantization[4], int midpoint_prequant);
	void (*filter_spatial_quant_difference_ll16s)(PIXEL *input_image, int input_pitch, PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *buffer, size_t buffer_size, ROI roi, int quantization[4], int midpoint_prequant);
	void (*filter_spatial_v210_quant16s)(PIXEL *input_image, int input_pitch, PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *buffer, size_t buffer_size, ROI roi, int quantization[4], int midpoint_prequant);
	void (*filter_spatial_yuv_quant16s)(uint8_t *input_data, int input_pitch, PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *buffer, size_t buffer_size, ROI roi, int channel, int quantization[4], struct frame_info *frame, int precision, int limit_yuv, int conv_601_709, int midpoint_prequant);
	void (*invert_horizontal_row16s8s_to16s_buffered)(PIXEL *lowpass, int lowpass_quantization, PIXEL8S *highpass_data, int highpass_quantization, PIXEL *output, int width, PIXEL *buffer);
	void (*invert_horizontal_row16s)(PIXEL *lowpass, PIXEL *highpass, PIXEL *output, int width);
	void (*bypass_horizontal_row16s)(PIXEL *lowpass, PIXEL *highpass, PIXEL *output, int width);
	void (*invert_horizontal_row8s_buffered)(PIXEL8S *lowpass_data, int lowpass_quantization, PIXEL8S *highpass_data, int highpass_quantization, PIXEL *output, int width, PIXEL *buffer);
	void (*invert_spatial_quant16s)(PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *output_image, int output_pitch, ROI roi, PIXEL *buffer, size_t buffer_size, int quantization[]);
	void (*invert_spatial_quant_descale16s)(PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *output_image, int output_pitch, ROI roi, PIXEL *buffer, size_t buffer_size, int descale, int quantization[]);
	void (*invert_spatial_prescaled_quant8s)(PIXEL8S *lowlow_band, int lowlow_pitch, PIXEL8S *lowhigh_band, int lowhigh_pitch, PIXEL8S *highlow_band, int highlow_pitch, PIXEL8S *highhigh_band, int highhigh_pitch, PIXEL *output_image, int output_pitch, ROI roi, PIXEL *buffer, size_t buffer_size, int quantization[]);
	void (*invert_spatial8s_to16s)(PIXEL8S *lowlow_band, int lowlow_pitch, PIXEL8S *lowhigh_band, int lowhigh_pitch, PIXEL8S *highlow_band, int highlow_pitch, PIXEL8S *highhigh_band, int highhigh_pitch, PIXEL16S *output_image, int output_pitch, ROI roi, PIXEL *buffer, int quantization[], PIXEL *line_buffer);
	void (*invert_horizontal_strip_rgb16s_to_packed_yuv8u)(PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision);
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
void ConvertLinesToOutput_scalar(struct decoder *decoder, int width, int height, int linenum,
                                 unsigned short *src, uint8_t *output, int pitch,
                                 int format, int whitepoint, int flags);
void FastBlendWP13_scalar(short *Aptr, short *Bptr, short *output, int bytes);
void FastBlurV_scalar(unsigned short *Aptr, unsigned short *Bptr, unsigned short *Cptr,
                      unsigned short *output, int pixels);
void FastSharpeningBlurV_scalar(unsigned short *Aptr, unsigned short *Bptr, unsigned short *Cptr,
                                unsigned short *Dptr, unsigned short *Eptr,
                                unsigned short *output, int pixels, int sharpness);
void NoDemosaicRAW_scalar(struct decoder *decoder, struct frame_info *info, int thread_index,
                          uint8_t *output, int pitch, uint8_t *scratch, int scratchsize);
void Row16uHalf2OutputFormat_scalar(struct decoder *decoder, struct frame_info *info,
                                    int thread_index, uint8_t *output, int pitch, int frame,
                                    uint8_t *scratch, int scratchsize, int threading);
void Row16uQuarter2OutputFormat_scalar(struct decoder *decoder, struct frame_info *info,
                                       int thread_index, uint8_t *output, int pitch, int frame,
                                       uint8_t *scratch, size_t scratchsize, int threading,
                                       uint8_t *channeldata[], int channelpitch[]);
void InvertHorizontalStrip16sBayerThruLUT_scalar(
        struct decoder *decoder, int thread_index,
        PIXEL *lowpass_band[], int lowpass_pitch[],
        PIXEL *highpass_band[], int highpass_pitch[],
        uint8_t *output_image, int output_pitch,
        ROI roi, int precision, int format);
void InvertHorizontalStrip16s444ThruLUT_scalar(
        struct decoder *decoder, int thread_index,
        PIXEL *lowpass_band[], int lowpass_pitch[],
        PIXEL *highpass_band[], int highpass_pitch[],
        uint8_t *output_image, int output_pitch,
        ROI roi, int precision, int format);
void Convert4444LinesToOutput_scalar(struct decoder *decoder, int width, int height, int linenum,
                                      unsigned short *src, uint8_t *output, int pitch,
                                      int format, int whitepoint, int flags);
void FastSharpeningBlurVWP13_scalar(short *Aptr, short *Bptr, short *Cptr, short *Dptr, short *Eptr,
                                    int pitch, int edgenear, short *output, int pixels,
                                    float sharpness, int resolution, int channel_blend_type);
void FastSharpeningBlurVW13A_scalar(short *Aptr, short *Bptr, short *Cptr, short *Dptr, short *Eptr,
                                    int pitch, int edgenear, short *output, int pixels,
                                    float sharpness, int resolution, int channel_blend_type);
void ColorDifference2Bayer_scalar(int width, unsigned short *srcptr, int bayer_pitch, int bayer_format);

void ChunkyRGB16toPlanarRGB16_scalar(unsigned short *in_rgb16, unsigned short *out_rgb16, int width);
void ChunkyRGB8toPlanarRGB16_scalar(unsigned char *in_rgb8, unsigned short *out_rgb16, int width);
void ChunkyRGB8toChunkyRGB16_scalar(unsigned char *in_rgb8, unsigned short *out_rgb16, int width);
void ChunkyBGR8toPlanarRGB16_scalar(unsigned char *in_rgb8, unsigned short *out_rgb16, int width);
void ChunkyBGRA8toPlanarRGB16_scalar(unsigned char *in_rgb8, unsigned short *out_rgb16, int width);
void ChunkyARGB8toPlanarRGB16_scalar(unsigned char *in_rgb8, unsigned short *out_rgb16, int width);
void PlanarRGB16toChunkyRGB16_scalar(unsigned short *in_rgb16, unsigned short *out_rgb16, int width);
void PlanarYUV16toChannelYUYV16_scalar(unsigned short *in_YUV, unsigned short *planar_output[], int width, int colorspace, int shift);
void PlanarYUV16toChunkyYUYV16_scalar(unsigned short *in_YUV, unsigned short *out_YUYV, int width, int colorspace);
void ChunkyYUYV16toPlanarYUV16_scalar(unsigned short *in_YUYV, unsigned short *out_YUV, int width, int colorspace);
void UpShift16_scalar(unsigned short *in_rgb16, int pixels, int upshift, int saturate);
void ChannelYUYV16toPlanarYUV16_scalar(unsigned short *planar_output[], unsigned short *out_YUV, int width, int colorspace);
void PlanarRGB16toPlanarYUV16_scalar(unsigned short *linebufRGB, unsigned short *linebufYUV, int width, int colorspace);
void PlanarYUV16toPlanarRGB16_scalar(unsigned short *linebufYUV, unsigned short *linebufRGB, int width, int colorspace);
void ChunkyRGB16toChunkyYUV16_scalar(unsigned short *linebufRGB, unsigned short *linebufYUV, int width, int colorspace);

void RGB48VerticalShiftZoom_scalar(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int widthbytes, int height, int pitch, float offset, float zoom);
void RGB48VerticalShiftZoomFine_scalar(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int widthbytes, int height, int pitch, float offset, float zoom, int xx);
void RGB48VerticalShift_scalar(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int widthbytes, int height, int pitch, float offset);
void RGB48HoriShiftZoom_scalar(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int width, int height, int line, float hoffset, float roffset, float zoom, int flip, float frameTilt, int eye);
void RGBA64HoriShiftZoom_scalar(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int width, int height, int line, float hoffset, float roffset, float zoom, int flip, float frameTilt, int eye);
void RGB48HoriShift_scalar(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int width, float offset, int flip);
void RGBA64HoriShift_scalar(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int width, float offset, int flip);
void RGB48HoriShiftAnaglyph_scalar(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int width, float offsetR, float offsetG, float offsetB , int flipR, int flipG, int flipB);
void GhostBust_scalar(struct decoder *decoder, unsigned short *sbaseL, unsigned short *sbaseR, int width, int ileakL, int ileakR);
void GhostBustRC_scalar(struct decoder *decoder, unsigned short *sbase, int width, int ileakL, int ileakR);
void ProcessLine3D_scalar(struct decoder *decoder, uint8_t *buffer, int bufferremain, uint8_t *output, int pitch, uint8_t *source_buffer, int source_pitch, int channel_offset, int y, int blank);
void ReconstructSampleFrameToBuffer_scalar(struct decoder *decoder, int frame, uint8_t *output, int pitch);

void ConvertRGB32to10bitYUVFrame_scalar(uint8_t *rgb, int pitch, struct frame *frame, uint8_t *scratch, int scratchsize, int color_space, int precision, int srcHasAlpha, int rgbaswap);
void ConvertYUYVToFrame16s_scalar(uint8_t *yuv, int pitch, struct frame *frame, uint8_t *buffer);
void ConvertBYR1ToFrame16s_scalar(int bayer_format, uint8_t *data, int pitch, struct frame *frame, uint8_t *buffer);
void ConvertBYR2ToFrame16s_scalar(uint8_t *data, int pitch, struct frame *frame, uint8_t *buffer);
int ConvertPackedToBYR2_scalar(int width, int height, uint32_t *uncompressed_chunk, uint32_t uncompressed_size, uint8_t *output_buffer, int output_pitch, unsigned short *curve);
int ConvertPackedToBYR3_scalar(int width, int height, uint32_t *uncompressed_chunk, uint32_t uncompressed_size, uint8_t *output_buffer, int output_pitch);
int ConvertBYR3ToPacked_scalar(uint8_t *data, int pitch, int width, int height, uint8_t *buffer);
int ConvertBYR4ToPacked_scalar(uint8_t *data, int pitch, int width, int height, uint8_t *buffer, int bayer_format);
void ConvertBYR3ToFrame16s_scalar(uint8_t *data, int pitch, struct frame *frame, uint8_t *buffer);
void ConvertLowpassRGB444ToRGBA64_scalar(PIXEL *plane_array[], int pitch_array[], uint8_t *output_buffer, int output_pitch, ROI roi, bool inverted, int shift);
void ConvertLowpassRGB444ToB64A_scalar(PIXEL *plane_array[], int pitch_array[], uint8_t *output_buffer, int output_pitch, ROI roi, bool inverted, int shift, int num_channels);
void ConvertLowpass16sToRGBNoIPPFast_scalar(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, int colorspace, bool inverted, int descale);
void ConvertLowpass16sRGB48ToRGB_scalar(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, int colorspace, bool inverted, int descale, int num_channels);
void ConvertLowpass16sRGBA64ToRGBA64_scalar(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int descale, int num_channels, int format);
void ConvertLowpass16sToYUV_scalar(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, bool inverted);
void ConvertLowpass16sToYUV64_scalar(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, bool inverted, int precision);
void ConvertLowpass16sToYR16_scalar(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, bool inverted, int precision);
void ConvertLowpass16s10bitToYUV_scalar(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, bool inverted, int lineskip);
void ConvertLowpass16s10bitToV210_scalar(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, bool inverted);

void FilterTemporal_scalar(PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch, ROI roi);
void FilterTemporal16s_scalar(PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch, ROI roi);
void FilterTemporalRow8uTo16s_scalar(PIXEL8U *row1, PIXEL8U *row2, int length, PIXEL16S *lowpass, PIXEL16S *highpass, int offset);
void FilterTemporalRowYUYVChannelTo16s_scalar(uint8_t *row1, uint8_t *row2, int frame_width, int channel, PIXEL *lowpass, PIXEL *highpass, int offset, int precision, int limit_yuv);
void FilterTemporalRowUYVYChannelTo16s_scalar(uint8_t *row1, uint8_t *row2, int frame_width, int channel, PIXEL *lowpass, PIXEL *highpass, int offset, int precision, int limit_yuv);
void InvertTemporal16s_scalar(PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch, PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, ROI roi);
void FilterInterlaced_scalar(PIXEL *frame, int frame_pitch, PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch, ROI roi);
void InvertInterlaced16s_scalar(PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch, PIXEL *even, int even_pitch, PIXEL *odd, int odd_pitch, ROI roi);
void InvertInterlaced16sTo8u_scalar(PIXEL16S *lowpass, int lowpass_pitch, PIXEL16S *highpass, int highpass_pitch, PIXEL8U *even_field, int even_pitch, PIXEL8U *odd_field, int odd_pitch, ROI roi);
void InvertInterlacedRow16sToYUV_scalar(PIXEL *lowpass[], PIXEL *highpass[], int num_channels, uint8_t *output, int pitch, int output_width, int frame_width, int chroma_offset, int format);
void InvertInterlacedRow16s10bitToYUV_scalar(PIXEL *lowpass[], PIXEL *highpass[], int num_channels, uint8_t *output, int pitch, int output_width, int frame_width, int chroma_offset);
void InvertInterlacedRow16s10bitToUYVY_scalar(PIXEL *lowpass[], PIXEL *highpass[], int num_channels, uint8_t *output, int pitch, int output_width, int frame_width, int chroma_offset);
void InvertInterlacedRow16sToRow16u_scalar(PIXEL *lowpass, PIXEL *highpass, PIXEL16U *output, int pitch, int output_width, int frame_width, int chroma_offset, int precision);
void InvertInterlacedRow16s_scalar(PIXEL *lowpass[], PIXEL *highpass[], int num_channels, uint8_t *output, int pitch, int output_width, int frame_width, char *buffer, size_t buffer_size, int format, int colorspace, int chroma_offset, int precision, int row);
void InvertInterlacedRow16sToV210_scalar(PIXEL *lowpass[], PIXEL *highpass[], int num_channels, uint8_t *output, int pitch, int output_width, int frame_width, char *buffer, size_t buffer_size, int format, int chroma_offset, int precision);
void InvertTemporal16s8sTo16s_scalar(PIXEL *lowpass, int lowpass_quantization, int lowpass_pitch, PIXEL8S *highpass, int highpass_quantization, int highpass_pitch, PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, ROI roi);
void InvertTemporalQuant16s_scalar(PIXEL *lowpass, int lowpass_quantization, int lowpass_pitch, PIXEL *highpass, int highpass_quantization, int highpass_pitch, PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, ROI roi, PIXEL *buffer, size_t buffer_size, int precision);
void InvertTemporalQuant16s8sTo16s_scalar(PIXEL *lowpass, int lowpass_quantization, int lowpass_pitch, PIXEL8S *highpass, int highpass_quantization, int highpass_pitch, PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, ROI roi, PIXEL *buffer, size_t buffer_size);
void InvertTemporalQuarterEvenRow16s_scalar(PIXEL *lowpass, PIXEL *highpass, PIXEL *output, int width, int precision);
void InvertTemporalQuarterOddRow16s_scalar(PIXEL *lowpass, PIXEL *highpass, PIXEL *output, int width, int precision);
void CopyQuarterRowToBuffer_scalar(PIXEL **input, int num_channels, uint8_t *output, int width, int precision, int format);

void InvertHorizontalStrip16s_scalar(PIXEL *lowpass_band, int lowpass_pitch, PIXEL *highpass_band, int highpass_pitch, PIXEL *output_image, int output_pitch, ROI roi);
void InvertHorizontalStrip16s10bitLimit_scalar(PIXEL *lowpass_band, int lowpass_pitch, PIXEL *highpass_band, int highpass_pitch, PIXEL *output_image, int output_pitch, ROI roi);
void InvertHorizontalStripDescale16s_scalar(PIXEL *lowpass_band, int lowpass_pitch, PIXEL *highpass_band, int highpass_pitch, PIXEL *output_image, int output_pitch, ROI roi, int descale);
void InvertHorizontalStrip1x16s_scalar(PIXEL *lowpass_band, int lowpass_pitch, PIXEL *highpass_band, int highpass_pitch, PIXEL *output_image, int output_pitch, ROI roi);
void InvertHorizontalStripPrescaled16s_scalar(PIXEL *lowpass_band, int lowpass_pitch, PIXEL *highpass_band, int highpass_pitch, PIXEL *output_image, int output_pitch, ROI roi);
void InvertHorizontalStrip16sToYUYV_scalar(PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision);
void InvertHorizontalStrip16sToUYVY_scalar(PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision);
void InvertHorizontalStrip16sToBayerYUV_scalar(struct decoder *decoder, int thread_index, PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision, int format);
void InvertHorizontalStrip16sRGB2YUV_scalar(struct decoder *decoder, int thread_index, PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision, int format);
void InvertHorizontalStrip16sRGBA2YUVA_scalar(struct decoder *decoder, int thread_index, PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision, int format);
void InvertHorizontalStrip16sRGB2YR16_scalar(struct decoder *decoder, int thread_index, PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision, int format);
void InvertHorizontalStrip16sRGB2B64A_scalar(struct decoder *decoder, int thread_index, PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision, int format);
void InvertHorizontalStrip16sRGB2RG30_scalar(struct decoder *decoder, int thread_index, PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision, int format);
void InvertHorizontalBypassStrip16sToRow16u_scalar(PIXEL *lowpass_band, int lowpass_pitch, PIXEL16U *output, int output_pitch, ROI roi, int precision);

void ConvertYUV16sRowToV210_scalar(PIXEL *input, uint8_t *output, int frame_width);
void ConvertYUV16uRowToYUV_scalar(PIXEL16U *y_input, PIXEL16U *u_input, PIXEL16U *v_input, uint8_t *yuv_output, int length);
void ConvertYUV16uRowToV210_scalar(PIXEL16U *y_input, PIXEL16U *u_input, PIXEL16U *v_input, uint32_t *output, int length);
void ConvertV210RowToPlanar16s_scalar(uint8_t *input, int length, PIXEL *y_output, PIXEL *u_output, PIXEL *v_output);
void UnpackRowYUV16s_scalar(uint8_t *input, PIXEL *output, int width, int channel, int format, int shift, int limit_yuv, int conv_601_709);
void UnpackYUVRow16s_scalar(uint8_t *input, int width, PIXEL *output[3]);
void ConvertPlanarRGB16uToPackedB64A_scalar(PIXEL *planar_output[], int planar_pitch[], ROI strip, uint8_t *output, int output_pitch, int frame_width);
void ConvertPlanarRGB16uToPackedRGB32_scalar(PIXEL *planar_output[], int planar_pitch[], ROI strip, uint8_t *output, int output_pitch, int frame_width, int shift, int num_channels);
void ConvertPlanarRGB16uToPackedRGB24_scalar(PIXEL *planar_output[], int planar_pitch[], ROI strip, uint8_t *output, int output_pitch, int frame_width, int shift);
void ConvertPlanarRGB16uToPackedRGBA64_scalar(PIXEL *planar_output[], int planar_pitch[], ROI strip, uint8_t *output_buffer, int output_pitch, int frame_width);
void ConvertPlanarRGB16uToPackedRGB30_scalar(PIXEL *planar_output[], int planar_pitch[], ROI strip, uint8_t *output_buffer, int output_pitch, int frame_width, int format, int colorspace);
void ConvertYUVStripPlanar16uToPacked_scalar(PIXEL16U *planar_output[], int planar_pitch[], ROI strip, PIXEL16U *output, int output_pitch, int frame_width, int format);
void ConvertCGRGBtoVSRGB_scalar(PIXEL *sptr, int width, int whitebitdepth, int flags);
void ConvertYUVRow16uToBGRA64_scalar(uint8_t *planar_output[], int planar_pitch[], ROI roi, uint8_t *output_buffer, int output_width, int output_pitch, int format, int colorspace, int *whitebitdepth, int *ret_flags);
void ConvertYUVRow16uToYUV444_scalar(uint8_t *planar_output[], int planar_pitch[], ROI roi, uint8_t *output_buffer, int output_width, int output_pitch, int format);
void ConvertPlanarYUVToYR16_scalar(PIXEL *planar_output[], int planar_pitch[], ROI roi, uint8_t *output_buffer, int output_width, int output_pitch, int format, int colorspace, bool inverted, int precision);
void ConvertUnpacked16sRowToPacked8u_scalar(PIXEL **channel_row_ptr, int num_channels, uint8_t *output_ptr, int length, int format);
void ConvertUnpacked16sRowToYU64_scalar(PIXEL **input, int num_channels, uint8_t *output, int width, const int descale, int precision, int format);
void ConvertUnpacked16sRowToB64A_scalar(PIXEL **input_plane, int num_channels, uint8_t *output, int width, const int descale, int precision);
void ConvertUnpacked16sRowToRGB30_scalar(PIXEL **input_plane, int num_channels, uint8_t *output, int width, const int descale, int precision, int format, int colorspace);
void ConvertUnpacked16sRowToRGBA64_scalar(PIXEL **input_plane, int num_channels, uint8_t *output, int width, const int descale, int precision);
void ConvertRGB2YUV_scalar(PIXEL *rlineptr, PIXEL *glineptr, PIXEL *blineptr, int pitchr, int pitchg, int pitchb, uint8_t *output_image, int output_pitch, int width, int height, int precision, int color_space, int format);
void ConvertRGB2UYVY_scalar(PIXEL *rlineptr, PIXEL *glineptr, PIXEL *blineptr, int pitchr, int pitchg, int pitchb, uint8_t *output_image, int output_pitch, int width, int height, int precision, int color_space, int format);
void ConvertRGBA48toRGB32_scalar(PIXEL *rlineptr, PIXEL *glineptr, PIXEL *blineptr, PIXEL *alineptr, int input_pitch, uint8_t *output_image, int output_pitch, int width, int height, int precision, int color_space, int num_channels);
void ConvertRGB48toRGB24_scalar(PIXEL *rlineptr, PIXEL *glineptr, PIXEL *blineptr, int pitchr, int pitchg, int pitchb, uint8_t *output_image, int output_pitch, int width, int height, int precision, int color_space);
void ConvertYUV16ToCbYCrY_8bit_scalar(struct decoder *decoder, int width, int height, int linenum, PIXEL16U *input, uint8_t *output, int pitch, int format, int whitepoint, int flags, int rgb2yuv[3][4], int yoffset);

void FilterHorizontalRowBYR3_16s_scalar(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width);
void FilterHorizontalRowRGB30_16s_scalar(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, int precision, int format);
void FilterHorizontalRow10bit16s_scalar(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, PIXEL *buffer);
void FilterHorizontalRowScaled16s_scalar(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, int lowpass_scale, int highpass_scale);
void FilterHorizontalRowScaled16sDifferenceFiltered_scalar(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, int lowpass_scale, int highpass_scale, int lp_divisor, int midpoint_prequant);
void FilterHorizontalRowQuant16s_scalar(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, int lp_div, int hp_div);
void FilterSpatialQuant16s_scalar(PIXEL *input_image, int input_pitch, PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *buffer, size_t buffer_size, ROI roi, int quantization[4], int midpoint_prequant);
void FilterSpatialQuantDifferenceLL16s_scalar(PIXEL *input_image, int input_pitch, PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *buffer, size_t buffer_size, ROI roi, int quantization[4], int midpoint_prequant);
void FilterSpatialV210Quant16s_scalar(PIXEL *input_image, int input_pitch, PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *buffer, size_t buffer_size, ROI roi, int quantization[4], int midpoint_prequant);
void FilterSpatialYUVQuant16s_scalar(uint8_t *input_data, int input_pitch, PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *buffer, size_t buffer_size, ROI roi, int channel, int quantization[4], struct frame_info *frame, int precision, int limit_yuv, int conv_601_709, int midpoint_prequant);
void InvertHorizontalRow16s8sTo16sBuffered_scalar(PIXEL *lowpass, int lowpass_quantization, PIXEL8S *highpass_data, int highpass_quantization, PIXEL *output, int width, PIXEL *buffer);
void InvertHorizontalRow16s_scalar(PIXEL *lowpass, PIXEL *highpass, PIXEL *output, int width);
void BypassHorizontalRow16s_scalar(PIXEL *lowpass, PIXEL *highpass, PIXEL *output, int width);
void InvertHorizontalRow8sBuffered_scalar(PIXEL8S *lowpass_data, int lowpass_quantization, PIXEL8S *highpass_data, int highpass_quantization, PIXEL *output, int width, PIXEL *buffer);
void InvertSpatialQuant16s_scalar(PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *output_image, int output_pitch, ROI roi, PIXEL *buffer, size_t buffer_size, int quantization[]);
void InvertSpatialQuantDescale16s_scalar(PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *output_image, int output_pitch, ROI roi, PIXEL *buffer, size_t buffer_size, int descale, int quantization[]);
void InvertSpatialPrescaledQuant8s_scalar(PIXEL8S *lowlow_band, int lowlow_pitch, PIXEL8S *lowhigh_band, int lowhigh_pitch, PIXEL8S *highlow_band, int highlow_pitch, PIXEL8S *highhigh_band, int highhigh_pitch, PIXEL *output_image, int output_pitch, ROI roi, PIXEL *buffer, size_t buffer_size, int quantization[]);
void InvertSpatial8sTo16s_scalar(PIXEL8S *lowlow_band, int lowlow_pitch, PIXEL8S *lowhigh_band, int lowhigh_pitch, PIXEL8S *highlow_band, int highlow_pitch, PIXEL8S *highhigh_band, int highhigh_pitch, PIXEL16S *output_image, int output_pitch, ROI roi, PIXEL *buffer, int quantization[], PIXEL *line_buffer);
void InvertHorizontalStripRGB16sToPackedYUV8u_scalar(PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision);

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
void ConvertLinesToOutput_sse2(struct decoder *decoder, int width, int height, int linenum,
                               unsigned short *src, uint8_t *output, int pitch,
                               int format, int whitepoint, int flags);
void FastBlendWP13_sse2(short *Aptr, short *Bptr, short *output, int bytes);
void FastBlurV_sse2(unsigned short *Aptr, unsigned short *Bptr, unsigned short *Cptr,
                    unsigned short *output, int pixels);
void FastSharpeningBlurV_sse2(unsigned short *Aptr, unsigned short *Bptr, unsigned short *Cptr,
                              unsigned short *Dptr, unsigned short *Eptr,
                              unsigned short *output, int pixels, int sharpness);
void NoDemosaicRAW_sse2(struct decoder *decoder, struct frame_info *info, int thread_index,
                        uint8_t *output, int pitch, uint8_t *scratch, int scratchsize);
void Row16uHalf2OutputFormat_sse2(struct decoder *decoder, struct frame_info *info,
                                  int thread_index, uint8_t *output, int pitch, int frame,
                                  uint8_t *scratch, int scratchsize, int threading);
void Row16uQuarter2OutputFormat_sse2(struct decoder *decoder, struct frame_info *info,
                                     int thread_index, uint8_t *output, int pitch, int frame,
                                     uint8_t *scratch, size_t scratchsize, int threading,
                                     uint8_t *channeldata[], int channelpitch[]);
void InvertHorizontalStrip16sBayerThruLUT_sse2(
        struct decoder *decoder, int thread_index,
        PIXEL *lowpass_band[], int lowpass_pitch[],
        PIXEL *highpass_band[], int highpass_pitch[],
        uint8_t *output_image, int output_pitch,
        ROI roi, int precision, int format);
void InvertHorizontalStrip16s444ThruLUT_sse2(
        struct decoder *decoder, int thread_index,
        PIXEL *lowpass_band[], int lowpass_pitch[],
        PIXEL *highpass_band[], int highpass_pitch[],
        uint8_t *output_image, int output_pitch,
        ROI roi, int precision, int format);
void Convert4444LinesToOutput_sse2(struct decoder *decoder, int width, int height, int linenum,
                                    unsigned short *src, uint8_t *output, int pitch,
                                    int format, int whitepoint, int flags);
void FastSharpeningBlurVWP13_sse2(short *Aptr, short *Bptr, short *Cptr, short *Dptr, short *Eptr,
                                  int pitch, int edgenear, short *output, int pixels,
                                  float sharpness, int resolution, int channel_blend_type);
void FastSharpeningBlurVW13A_sse2(short *Aptr, short *Bptr, short *Cptr, short *Dptr, short *Eptr,
                                  int pitch, int edgenear, short *output, int pixels,
                                  float sharpness, int resolution, int channel_blend_type);
void ColorDifference2Bayer_sse2(int width, unsigned short *srcptr, int bayer_pitch, int bayer_format);
void ChunkyRGB16toPlanarRGB16_sse2(unsigned short *in_rgb16, unsigned short *out_rgb16, int width);
void ChunkyRGB8toPlanarRGB16_sse2(unsigned char *in_rgb8, unsigned short *out_rgb16, int width);
void ChunkyRGB8toChunkyRGB16_sse2(unsigned char *in_rgb8, unsigned short *out_rgb16, int width);
void ChunkyBGR8toPlanarRGB16_sse2(unsigned char *in_rgb8, unsigned short *out_rgb16, int width);
void ChunkyBGRA8toPlanarRGB16_sse2(unsigned char *in_rgb8, unsigned short *out_rgb16, int width);
void ChunkyARGB8toPlanarRGB16_sse2(unsigned char *in_rgb8, unsigned short *out_rgb16, int width);
void PlanarRGB16toChunkyRGB16_sse2(unsigned short *in_rgb16, unsigned short *out_rgb16, int width);
void PlanarYUV16toChannelYUYV16_sse2(unsigned short *in_YUV, unsigned short *planar_output[], int width, int colorspace, int shift);
void PlanarYUV16toChunkyYUYV16_sse2(unsigned short *in_YUV, unsigned short *out_YUYV, int width, int colorspace);
void ChunkyYUYV16toPlanarYUV16_sse2(unsigned short *in_YUYV, unsigned short *out_YUV, int width, int colorspace);
void UpShift16_sse2(unsigned short *in_rgb16, int pixels, int upshift, int saturate);
void ChannelYUYV16toPlanarYUV16_sse2(unsigned short *planar_output[], unsigned short *out_YUV, int width, int colorspace);
void PlanarRGB16toPlanarYUV16_sse2(unsigned short *linebufRGB, unsigned short *linebufYUV, int width, int colorspace);
void PlanarYUV16toPlanarRGB16_sse2(unsigned short *linebufYUV, unsigned short *linebufRGB, int width, int colorspace);
void ChunkyRGB16toChunkyYUV16_sse2(unsigned short *linebufRGB, unsigned short *linebufYUV, int width, int colorspace);
void RGB48VerticalShiftZoom_sse2(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int widthbytes, int height, int pitch, float offset, float zoom);
void RGB48VerticalShiftZoomFine_sse2(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int widthbytes, int height, int pitch, float offset, float zoom, int xx);
void RGB48VerticalShift_sse2(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int widthbytes, int height, int pitch, float offset);
void RGB48HoriShiftZoom_sse2(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int width, int height, int line, float hoffset, float roffset, float zoom, int flip, float frameTilt, int eye);
void RGBA64HoriShiftZoom_sse2(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int width, int height, int line, float hoffset, float roffset, float zoom, int flip, float frameTilt, int eye);
void RGB48HoriShift_sse2(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int width, float offset, int flip);
void RGBA64HoriShift_sse2(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int width, float offset, int flip);
void RGB48HoriShiftAnaglyph_sse2(struct decoder *decoder, unsigned short *RGB48, unsigned short *buffer, int width, float offsetR, float offsetG, float offsetB , int flipR, int flipG, int flipB);
void GhostBust_sse2(struct decoder *decoder, unsigned short *sbaseL, unsigned short *sbaseR, int width, int ileakL, int ileakR);
void GhostBustRC_sse2(struct decoder *decoder, unsigned short *sbase, int width, int ileakL, int ileakR);
void ProcessLine3D_sse2(struct decoder *decoder, uint8_t *buffer, int bufferremain, uint8_t *output, int pitch, uint8_t *source_buffer, int source_pitch, int channel_offset, int y, int blank);
void ReconstructSampleFrameToBuffer_sse2(struct decoder *decoder, int frame, uint8_t *output, int pitch);
void ConvertRGB32to10bitYUVFrame_sse2(uint8_t *rgb, int pitch, struct frame *frame, uint8_t *scratch, int scratchsize, int color_space, int precision, int srcHasAlpha, int rgbaswap);
void ConvertYUYVToFrame16s_sse2(uint8_t *yuv, int pitch, struct frame *frame, uint8_t *buffer);
void ConvertBYR1ToFrame16s_sse2(int bayer_format, uint8_t *data, int pitch, struct frame *frame, uint8_t *buffer);
void ConvertBYR2ToFrame16s_sse2(uint8_t *data, int pitch, struct frame *frame, uint8_t *buffer);
int ConvertPackedToBYR2_sse2(int width, int height, uint32_t *uncompressed_chunk, uint32_t uncompressed_size, uint8_t *output_buffer, int output_pitch, unsigned short *curve);
int ConvertPackedToBYR3_sse2(int width, int height, uint32_t *uncompressed_chunk, uint32_t uncompressed_size, uint8_t *output_buffer, int output_pitch);
int ConvertBYR3ToPacked_sse2(uint8_t *data, int pitch, int width, int height, uint8_t *buffer);
int ConvertBYR4ToPacked_sse2(uint8_t *data, int pitch, int width, int height, uint8_t *buffer, int bayer_format);
void ConvertBYR3ToFrame16s_sse2(uint8_t *data, int pitch, struct frame *frame, uint8_t *buffer);
void ConvertLowpassRGB444ToRGBA64_sse2(PIXEL *plane_array[], int pitch_array[], uint8_t *output_buffer, int output_pitch, ROI roi, bool inverted, int shift);
void ConvertLowpassRGB444ToB64A_sse2(PIXEL *plane_array[], int pitch_array[], uint8_t *output_buffer, int output_pitch, ROI roi, bool inverted, int shift, int num_channels);
void ConvertLowpass16sToRGBNoIPPFast_sse2(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, int colorspace, bool inverted, int descale);
void ConvertLowpass16sRGB48ToRGB_sse2(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, int colorspace, bool inverted, int descale, int num_channels);
void ConvertLowpass16sRGBA64ToRGBA64_sse2(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int descale, int num_channels, int format);
void ConvertLowpass16sToYUV_sse2(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, bool inverted);
void ConvertLowpass16sToYUV64_sse2(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, bool inverted, int precision);
void ConvertLowpass16sToYR16_sse2(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, bool inverted, int precision);
void ConvertLowpass16s10bitToYUV_sse2(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, bool inverted, int lineskip);
void ConvertLowpass16s10bitToV210_sse2(IMAGE *images[], uint8_t *output_buffer, int output_width, int output_height, int32_t output_pitch, int format, bool inverted);
void FilterTemporal_sse2(PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch, ROI roi);
void FilterTemporal16s_sse2(PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch, ROI roi);
void FilterTemporalRow8uTo16s_sse2(PIXEL8U *row1, PIXEL8U *row2, int length, PIXEL16S *lowpass, PIXEL16S *highpass, int offset);
void FilterTemporalRowYUYVChannelTo16s_sse2(uint8_t *row1, uint8_t *row2, int frame_width, int channel, PIXEL *lowpass, PIXEL *highpass, int offset, int precision, int limit_yuv);
void FilterTemporalRowUYVYChannelTo16s_sse2(uint8_t *row1, uint8_t *row2, int frame_width, int channel, PIXEL *lowpass, PIXEL *highpass, int offset, int precision, int limit_yuv);
void InvertTemporal16s_sse2(PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch, PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, ROI roi);
void FilterInterlaced_sse2(PIXEL *frame, int frame_pitch, PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch, ROI roi);
void InvertInterlaced16s_sse2(PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch, PIXEL *even, int even_pitch, PIXEL *odd, int odd_pitch, ROI roi);
void InvertInterlaced16sTo8u_sse2(PIXEL16S *lowpass, int lowpass_pitch, PIXEL16S *highpass, int highpass_pitch, PIXEL8U *even_field, int even_pitch, PIXEL8U *odd_field, int odd_pitch, ROI roi);
void InvertInterlacedRow16sToYUV_sse2(PIXEL *lowpass[], PIXEL *highpass[], int num_channels, uint8_t *output, int pitch, int output_width, int frame_width, int chroma_offset, int format);
void InvertInterlacedRow16s10bitToYUV_sse2(PIXEL *lowpass[], PIXEL *highpass[], int num_channels, uint8_t *output, int pitch, int output_width, int frame_width, int chroma_offset);
void InvertInterlacedRow16s10bitToUYVY_sse2(PIXEL *lowpass[], PIXEL *highpass[], int num_channels, uint8_t *output, int pitch, int output_width, int frame_width, int chroma_offset);
void InvertInterlacedRow16sToRow16u_sse2(PIXEL *lowpass, PIXEL *highpass, PIXEL16U *output, int pitch, int output_width, int frame_width, int chroma_offset, int precision);
void InvertInterlacedRow16s_sse2(PIXEL *lowpass[], PIXEL *highpass[], int num_channels, uint8_t *output, int pitch, int output_width, int frame_width, char *buffer, size_t buffer_size, int format, int colorspace, int chroma_offset, int precision, int row);
void InvertInterlacedRow16sToV210_sse2(PIXEL *lowpass[], PIXEL *highpass[], int num_channels, uint8_t *output, int pitch, int output_width, int frame_width, char *buffer, size_t buffer_size, int format, int chroma_offset, int precision);
void InvertTemporal16s8sTo16s_sse2(PIXEL *lowpass, int lowpass_quantization, int lowpass_pitch, PIXEL8S *highpass, int highpass_quantization, int highpass_pitch, PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, ROI roi);
void InvertTemporalQuant16s_sse2(PIXEL *lowpass, int lowpass_quantization, int lowpass_pitch, PIXEL *highpass, int highpass_quantization, int highpass_pitch, PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, ROI roi, PIXEL *buffer, size_t buffer_size, int precision);
void InvertTemporalQuant16s8sTo16s_sse2(PIXEL *lowpass, int lowpass_quantization, int lowpass_pitch, PIXEL8S *highpass, int highpass_quantization, int highpass_pitch, PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, ROI roi, PIXEL *buffer, size_t buffer_size);
void InvertTemporalQuarterEvenRow16s_sse2(PIXEL *lowpass, PIXEL *highpass, PIXEL *output, int width, int precision);
void InvertTemporalQuarterOddRow16s_sse2(PIXEL *lowpass, PIXEL *highpass, PIXEL *output, int width, int precision);
void CopyQuarterRowToBuffer_sse2(PIXEL **input, int num_channels, uint8_t *output, int width, int precision, int format);
void InvertHorizontalStrip16s_sse2(PIXEL *lowpass_band, int lowpass_pitch, PIXEL *highpass_band, int highpass_pitch, PIXEL *output_image, int output_pitch, ROI roi);
void InvertHorizontalStrip16s10bitLimit_sse2(PIXEL *lowpass_band, int lowpass_pitch, PIXEL *highpass_band, int highpass_pitch, PIXEL *output_image, int output_pitch, ROI roi);
void InvertHorizontalStripDescale16s_sse2(PIXEL *lowpass_band, int lowpass_pitch, PIXEL *highpass_band, int highpass_pitch, PIXEL *output_image, int output_pitch, ROI roi, int descale);
void InvertHorizontalStrip1x16s_sse2(PIXEL *lowpass_band, int lowpass_pitch, PIXEL *highpass_band, int highpass_pitch, PIXEL *output_image, int output_pitch, ROI roi);
void InvertHorizontalStripPrescaled16s_sse2(PIXEL *lowpass_band, int lowpass_pitch, PIXEL *highpass_band, int highpass_pitch, PIXEL *output_image, int output_pitch, ROI roi);
void InvertHorizontalStrip16sToYUYV_sse2(PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision);
void InvertHorizontalStrip16sToUYVY_sse2(PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision);
void InvertHorizontalStrip16sToBayerYUV_sse2(struct decoder *decoder, int thread_index, PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision, int format);
void InvertHorizontalStrip16sRGB2YUV_sse2(struct decoder *decoder, int thread_index, PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision, int format);
void InvertHorizontalStrip16sRGBA2YUVA_sse2(struct decoder *decoder, int thread_index, PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision, int format);
void InvertHorizontalStrip16sRGB2YR16_sse2(struct decoder *decoder, int thread_index, PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision, int format);
void InvertHorizontalStrip16sRGB2B64A_sse2(struct decoder *decoder, int thread_index, PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision, int format);
void InvertHorizontalStrip16sRGB2RG30_sse2(struct decoder *decoder, int thread_index, PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision, int format);
void InvertHorizontalBypassStrip16sToRow16u_sse2(PIXEL *lowpass_band, int lowpass_pitch, PIXEL16U *output, int output_pitch, ROI roi, int precision);
void ConvertYUV16sRowToV210_sse2(PIXEL *input, uint8_t *output, int frame_width);
void ConvertYUV16uRowToYUV_sse2(PIXEL16U *y_input, PIXEL16U *u_input, PIXEL16U *v_input, uint8_t *yuv_output, int length);
void ConvertYUV16uRowToV210_sse2(PIXEL16U *y_input, PIXEL16U *u_input, PIXEL16U *v_input, uint32_t *output, int length);
void ConvertV210RowToPlanar16s_sse2(uint8_t *input, int length, PIXEL *y_output, PIXEL *u_output, PIXEL *v_output);
void UnpackRowYUV16s_sse2(uint8_t *input, PIXEL *output, int width, int channel, int format, int shift, int limit_yuv, int conv_601_709);
void UnpackYUVRow16s_sse2(uint8_t *input, int width, PIXEL *output[3]);
void ConvertPlanarRGB16uToPackedB64A_sse2(PIXEL *planar_output[], int planar_pitch[], ROI strip, uint8_t *output, int output_pitch, int frame_width);
void ConvertPlanarRGB16uToPackedRGB32_sse2(PIXEL *planar_output[], int planar_pitch[], ROI strip, uint8_t *output, int output_pitch, int frame_width, int shift, int num_channels);
void ConvertPlanarRGB16uToPackedRGB24_sse2(PIXEL *planar_output[], int planar_pitch[], ROI strip, uint8_t *output, int output_pitch, int frame_width, int shift);
void ConvertPlanarRGB16uToPackedRGBA64_sse2(PIXEL *planar_output[], int planar_pitch[], ROI strip, uint8_t *output_buffer, int output_pitch, int frame_width);
void ConvertPlanarRGB16uToPackedRGB30_sse2(PIXEL *planar_output[], int planar_pitch[], ROI strip, uint8_t *output_buffer, int output_pitch, int frame_width, int format, int colorspace);
void ConvertYUVStripPlanar16uToPacked_sse2(PIXEL16U *planar_output[], int planar_pitch[], ROI strip, PIXEL16U *output, int output_pitch, int frame_width, int format);
void ConvertCGRGBtoVSRGB_sse2(PIXEL *sptr, int width, int whitebitdepth, int flags);
void ConvertYUVRow16uToBGRA64_sse2(uint8_t *planar_output[], int planar_pitch[], ROI roi, uint8_t *output_buffer, int output_width, int output_pitch, int format, int colorspace, int *whitebitdepth, int *ret_flags);
void ConvertYUVRow16uToYUV444_sse2(uint8_t *planar_output[], int planar_pitch[], ROI roi, uint8_t *output_buffer, int output_width, int output_pitch, int format);
void ConvertPlanarYUVToYR16_sse2(PIXEL *planar_output[], int planar_pitch[], ROI roi, uint8_t *output_buffer, int output_width, int output_pitch, int format, int colorspace, bool inverted, int precision);
void ConvertUnpacked16sRowToPacked8u_sse2(PIXEL **channel_row_ptr, int num_channels, uint8_t *output_ptr, int length, int format);
void ConvertUnpacked16sRowToYU64_sse2(PIXEL **input, int num_channels, uint8_t *output, int width, const int descale, int precision, int format);
void ConvertUnpacked16sRowToB64A_sse2(PIXEL **input_plane, int num_channels, uint8_t *output, int width, const int descale, int precision);
void ConvertUnpacked16sRowToRGB30_sse2(PIXEL **input_plane, int num_channels, uint8_t *output, int width, const int descale, int precision, int format, int colorspace);
void ConvertUnpacked16sRowToRGBA64_sse2(PIXEL **input_plane, int num_channels, uint8_t *output, int width, const int descale, int precision);
void ConvertRGB2YUV_sse2(PIXEL *rlineptr, PIXEL *glineptr, PIXEL *blineptr, int pitchr, int pitchg, int pitchb, uint8_t *output_image, int output_pitch, int width, int height, int precision, int color_space, int format);
void ConvertRGB2UYVY_sse2(PIXEL *rlineptr, PIXEL *glineptr, PIXEL *blineptr, int pitchr, int pitchg, int pitchb, uint8_t *output_image, int output_pitch, int width, int height, int precision, int color_space, int format);
void ConvertRGBA48toRGB32_sse2(PIXEL *rlineptr, PIXEL *glineptr, PIXEL *blineptr, PIXEL *alineptr, int input_pitch, uint8_t *output_image, int output_pitch, int width, int height, int precision, int color_space, int num_channels);
void ConvertRGB48toRGB24_sse2(PIXEL *rlineptr, PIXEL *glineptr, PIXEL *blineptr, int pitchr, int pitchg, int pitchb, uint8_t *output_image, int output_pitch, int width, int height, int precision, int color_space);
void ConvertYUV16ToCbYCrY_8bit_sse2(struct decoder *decoder, int width, int height, int linenum, PIXEL16U *input, uint8_t *output, int pitch, int format, int whitepoint, int flags, int rgb2yuv[3][4], int yoffset);
void FilterHorizontalRowBYR3_16s_sse2(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width);
void FilterHorizontalRowRGB30_16s_sse2(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, int precision, int format);
void FilterHorizontalRow10bit16s_sse2(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, PIXEL *buffer);
void FilterHorizontalRowScaled16s_sse2(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, int lowpass_scale, int highpass_scale);
void FilterHorizontalRowScaled16sDifferenceFiltered_sse2(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, int lowpass_scale, int highpass_scale, int lp_divisor, int midpoint_prequant);
void FilterHorizontalRowQuant16s_sse2(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width, int lp_div, int hp_div);
void FilterSpatialQuant16s_sse2(PIXEL *input_image, int input_pitch, PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *buffer, size_t buffer_size, ROI roi, int quantization[4], int midpoint_prequant);
void FilterSpatialQuantDifferenceLL16s_sse2(PIXEL *input_image, int input_pitch, PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *buffer, size_t buffer_size, ROI roi, int quantization[4], int midpoint_prequant);
void FilterSpatialV210Quant16s_sse2(PIXEL *input_image, int input_pitch, PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *buffer, size_t buffer_size, ROI roi, int quantization[4], int midpoint_prequant);
void FilterSpatialYUVQuant16s_sse2(uint8_t *input_data, int input_pitch, PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *buffer, size_t buffer_size, ROI roi, int channel, int quantization[4], struct frame_info *frame, int precision, int limit_yuv, int conv_601_709, int midpoint_prequant);
void InvertHorizontalRow16s8sTo16sBuffered_sse2(PIXEL *lowpass, int lowpass_quantization, PIXEL8S *highpass_data, int highpass_quantization, PIXEL *output, int width, PIXEL *buffer);
void InvertHorizontalRow16s_sse2(PIXEL *lowpass, PIXEL *highpass, PIXEL *output, int width);
void BypassHorizontalRow16s_sse2(PIXEL *lowpass, PIXEL *highpass, PIXEL *output, int width);
void InvertHorizontalRow8sBuffered_sse2(PIXEL8S *lowpass_data, int lowpass_quantization, PIXEL8S *highpass_data, int highpass_quantization, PIXEL *output, int width, PIXEL *buffer);
void InvertSpatialQuant16s_sse2(PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *output_image, int output_pitch, ROI roi, PIXEL *buffer, size_t buffer_size, int quantization[]);
void InvertSpatialQuantDescale16s_sse2(PIXEL *lowlow_band, int lowlow_pitch, PIXEL *lowhigh_band, int lowhigh_pitch, PIXEL *highlow_band, int highlow_pitch, PIXEL *highhigh_band, int highhigh_pitch, PIXEL *output_image, int output_pitch, ROI roi, PIXEL *buffer, size_t buffer_size, int descale, int quantization[]);
void InvertSpatialPrescaledQuant8s_sse2(PIXEL8S *lowlow_band, int lowlow_pitch, PIXEL8S *lowhigh_band, int lowhigh_pitch, PIXEL8S *highlow_band, int highlow_pitch, PIXEL8S *highhigh_band, int highhigh_pitch, PIXEL *output_image, int output_pitch, ROI roi, PIXEL *buffer, size_t buffer_size, int quantization[]);
void InvertSpatial8sTo16s_sse2(PIXEL8S *lowlow_band, int lowlow_pitch, PIXEL8S *lowhigh_band, int lowhigh_pitch, PIXEL8S *highlow_band, int highlow_pitch, PIXEL8S *highhigh_band, int highhigh_pitch, PIXEL16S *output_image, int output_pitch, ROI roi, PIXEL *buffer, int quantization[], PIXEL *line_buffer);
void InvertHorizontalStripRGB16sToPackedYUV8u_sse2(PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision);
#endif

#ifdef __cplusplus
}
#endif

#endif /* _CFHD_SIMD_H */
