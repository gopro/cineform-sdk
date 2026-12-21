/*! @file convert_sse2.c
*
*  @brief x86 SSE2 kernels separated from Codec/convert.c.
*/

#include "cfhd_simd.h"

#if CFHD_HAS_X86_SSE2

#include <emmintrin.h>
#include "stdint.h"
#include "assert.h"
#include "limits.h"
#include "memory.h"
#include "config.h"
#include "timing.h"
#include "convert.h"
#include "filter.h"
#include "codec.h"
#include "quantize.h"
#include "image.h"
#include "decoder.h"
#include "bayer.h"
#include "swap.h"

#ifndef min
#define min(x,y) (((x)<(y))?(x):(y))
#endif
#ifndef max
#define max(x,y) (((x)>(y))?(x):(y))
#endif

/* ---- ConvertYUV16sRowToV210_sse2 ---- */
void ConvertYUV16sRowToV210_sse2(PIXEL *input, uint8_t *output, int frame_width)
{
	PIXEL *input_ptr = input;
	uint32_t *v210_output_ptr = (uint32_t *)output;

	// Process six pixels in each group of four double words
	const int v210_column_step = 6;

	// Reduce the width to a multiple pixels packed in four double words
	//int v210_fast_width = output_width - (output_width % v210_column_step);
	int v210_fast_width = frame_width - (frame_width % v210_column_step);

	// Compute the ending column in the row of luma and chroma values
	int end_column = 2 * frame_width;

	// Start processing at the leftmost column
	int column = 0;

	// Process twelve values of luma and chroma per loop iteration
	const int column_step = 2 * v210_column_step;


	const int fast_width = 2 * v210_fast_width;

	// Column at which post processing must begin
	int post_column = fast_width - (fast_width % column_step);

	__m128i *output_ptr = (__m128i *)v210_output_ptr;

	// Must process an integer number of four double word groups
	assert((post_column % column_step) == 0);

	for (; column < post_column; column += column_step)
	{
		__m128i yuv1_epi32;
		__m128i yuv2_epi32;
		__m128i yuv3_epi32;
		//__m128i mask_epi32;

		// Four double words in packed V210 format
		__m128i v210_epi32;

		//TODO: Implement faster algorithm for packing v210

		// Load the first group of four pixels
		yuv1_epi32 = _mm_setr_epi32(input[column + 3],  //v0
									input[column + 4],  //y2
									input[column + 9],  //u2
									input[column + 10]);//y5

		// Load the second group of four pixels
		yuv2_epi32 = _mm_setr_epi32(input[column + 0],  //y0
									input[column + 5],  //u1
									input[column + 6],  //y3
									input[column + 11]);//v2

		// Load the third group of four pixels
		yuv3_epi32 = _mm_setr_epi32(input[column + 1],  //u0
									input[column + 2],  //y1
									input[column + 7],  //v1
									input[column + 8]); //y4

		// Pack the first group of pixels into the V210 output
		v210_epi32 = yuv1_epi32;
		v210_epi32 = _mm_slli_epi32(v210_epi32, V210_VALUE2_SHIFT);

		// Pack the second group of pixels into the V210 output
		v210_epi32 = _mm_or_si128(v210_epi32, yuv2_epi32);
		v210_epi32 = _mm_slli_epi32(v210_epi32, V210_VALUE2_SHIFT);

		// Pack the third group of pixels into the V210 output
		v210_epi32 = _mm_or_si128(v210_epi32, yuv3_epi32);

		// Store the group of V210 packed pixels
		_mm_store_si128(output_ptr++, v210_epi32);
	}

	// Should have exited the loop at the post processing column
	assert(column == post_column);

	input_ptr = &input[column];
	v210_output_ptr = (uint32_t *)output_ptr;


	// Must process an integer number of four double word groups
	//assert((end_column % column_step) == 0);

	// Note: The fast loop processes 12 luma and chroma values per iteration and
	// has the same end condition so the post processing loop is not necessary

	// Pack luma and chroma values (12 per iteration) up to the edge of the frame
	for (; column < end_column; column += column_step)
	{
		uint32_t yuv;

		// Read the first twelve YUV values
		int y1 = *(input_ptr++);
		int u1 = *(input_ptr++);
		int y2 = *(input_ptr++);
		int v1 = *(input_ptr++);

		int y3 = *(input_ptr++);
		int u2 = *(input_ptr++);
		int y4 = *(input_ptr++);
		int v2 = *(input_ptr++);

		int y5 = *(input_ptr++);
		int u3 = *(input_ptr++);
		int y6 = *(input_ptr++);
		int v3 = *(input_ptr++);

		// Assemble and store the first word of packed values
		yuv = (v1 << V210_VALUE3_SHIFT) | (y1 << V210_VALUE2_SHIFT) | (u1 << V210_VALUE1_SHIFT);
		*(v210_output_ptr++) = yuv;

		// Assemble and store the second word of packed values
		yuv = (y3 << V210_VALUE3_SHIFT) | (u2 << V210_VALUE2_SHIFT) | (y2 << V210_VALUE1_SHIFT);
		*(v210_output_ptr++) = yuv;

		// Assemble and store the third word of packed values
		yuv = (u3 << V210_VALUE3_SHIFT) | (y4 << V210_VALUE2_SHIFT) | (v2 << V210_VALUE1_SHIFT);
		*(v210_output_ptr++) = yuv;

		// Assemble and store the fourth word of packed values
		yuv = (y6 << V210_VALUE3_SHIFT) | (v3 << V210_VALUE2_SHIFT) | (y5 << V210_VALUE1_SHIFT);
		*(v210_output_ptr++) = yuv;
	}
}


/* ---- ConvertYUV16uRowToYUV_sse2 ---- */
void ConvertYUV16uRowToYUV_sse2(PIXEL16U *y_input, PIXEL16U *u_input, PIXEL16U *v_input, uint8_t *yuv_output, int length)
{
	// Note: This routine swaps the chroma values
	PIXEL16U *y_input_ptr = y_input;
	PIXEL16U *u_input_ptr = v_input;
	PIXEL16U *v_input_ptr = u_input;

	uint8_t *yuv_output_ptr = yuv_output;

	// The scale shift for converting 16-bit pixels to 8-bit pixels
	const int descale = 8;

	// Start processing at the leftmost column
	int column = 0;


	// Process sixteen values of luma and chroma per loop iteration
	const int column_step = 16;

	// Column at which post processing must begin
	//int post_column = fast_width - (fast_width % column_step);
	int post_column = length - (length % column_step);

	// Initialize the input pointers into each channel
	__m128i *y_ptr = (__m128i *)y_input_ptr;
	__m128i *u_ptr = (__m128i *)u_input_ptr;
	__m128i *v_ptr = (__m128i *)v_input_ptr;

	// Initialize the output pointer for the packed YUV results
	__m128i *yuv_ptr = (__m128i *)yuv_output_ptr;

	for (; column < post_column; column += column_step)
	{
		//int chroma_column = column/2;

		__m128i y1_epi16;
		__m128i y2_epi16;
		__m128i u1_epi16;
		__m128i v1_epi16;
		__m128i uv_epi16;
		__m128i yuv1_epi16;
		__m128i yuv2_epi16;
		__m128i yuv_epi8;

		// Load eight u chroma values
		u1_epi16 = _mm_load_si128(u_ptr++);

		// Load eight v chroma values
		v1_epi16 = _mm_load_si128(v_ptr++);

		// Load the first eight luma values
		y1_epi16 = _mm_load_si128(y_ptr++);

		// Load the second eight luma values
		y2_epi16 = _mm_load_si128(y_ptr++);

		// Reduce the pixel values to eight bits
		u1_epi16 = _mm_srli_epi16(u1_epi16, descale);
		v1_epi16 = _mm_srli_epi16(v1_epi16, descale);
		y1_epi16 = _mm_srli_epi16(y1_epi16, descale);
		y2_epi16 = _mm_srli_epi16(y2_epi16, descale);

		// Interleave the first four chroma values
		uv_epi16 = _mm_unpacklo_epi16(u1_epi16, v1_epi16);

		// Interleave the first four luma values with the chroma pairs
		yuv1_epi16 = _mm_unpacklo_epi16(y1_epi16, uv_epi16);

		// Interleave the second four luma values with the chroma pairs
		yuv2_epi16 = _mm_unpackhi_epi16(y1_epi16, uv_epi16);

		// Pack the first eight luma and chroma pairs
		yuv_epi8 = _mm_packus_epi16(yuv1_epi16, yuv2_epi16);

		// Store the first eight luma and chroma pairs
		_mm_store_si128(yuv_ptr++, yuv_epi8);

		// Interleave the second four chroma values
		uv_epi16 = _mm_unpackhi_epi16(u1_epi16, v1_epi16);

		// Interleave the third four luma values with the chroma pairs
		yuv1_epi16 = _mm_unpacklo_epi16(y2_epi16, uv_epi16);

		// Interleave the fourth four luma values with the chroma pairs
		yuv2_epi16 = _mm_unpackhi_epi16(y2_epi16, uv_epi16);

		// Pack the second eight luma and chroma pairs
		yuv_epi8 = _mm_packus_epi16(yuv1_epi16, yuv2_epi16);

		// Store the second eight luma and chroma pairs
		_mm_store_si128(yuv_ptr++, yuv_epi8);
	}


	// Need to handle the rest of the conversion outside of the fast loop
}


/* ---- ConvertYUV16uRowToV210_sse2 ---- */
void ConvertYUV16uRowToV210_sse2(PIXEL16U *y_input, PIXEL16U *u_input, PIXEL16U *v_input, uint32_t *output, int length)
{
	// Note: This routine swaps the chroma values
	PIXEL16U *y_input_ptr = y_input;
	PIXEL16U *u_input_ptr = v_input;
	PIXEL16U *v_input_ptr = u_input;

	uint32_t *v210_output_ptr = output;

	// Process six pixels in each group of four double words
	const int v210_column_step = 6;

	// Reduce the width to a multiple pixels packed in four double words
	int v210_width = length - (length % v210_column_step);

	// The scale shift for converting 16-bit pixels to 10-bit pixels
	const int descale = 6;

	// Start processing at the leftmost column
	int column = 0;


	// Process twelve values of luma and chroma per loop iteration
	const int column_step = 6;
	//const int fast_width = 2 * v210_width;

	// Column at which post processing must begin
	//int post_column = fast_width - (fast_width % column_step);
	int post_column = v210_width - (v210_width % column_step);

	__m128i *output_ptr = (__m128i *)v210_output_ptr;

	// Must process and integer number of four double word groups
	assert((post_column % v210_column_step) == 0);

	for (; column < post_column; column += column_step)
	{
		int chroma_column = column/2;

		__m128i yuv1_epi32;
		__m128i yuv2_epi32;
		__m128i yuv3_epi32;
		//__m128i mask_epi32;

		//__m128i limit_epi32 = _mm_set1_epi32(_m_from_int(V210_VALUE_MASK));

		// Four double words in packed V210 format
		__m128i v210_epi32;

		// Load the first group of four pixels
		yuv1_epi32 = _mm_setr_epi32(v_input_ptr[chroma_column + 0],
									y_input_ptr[column + 2],
									u_input_ptr[chroma_column + 2],
									y_input_ptr[column + 5]);

		// Load the second group of four pixels
		yuv2_epi32 = _mm_setr_epi32(y_input_ptr[column + 0],
									u_input_ptr[chroma_column + 1],
									y_input_ptr[column + 3],
									v_input_ptr[chroma_column + 2]);

		// Load the third group of four pixels
		yuv3_epi32 = _mm_setr_epi32(u_input_ptr[chroma_column + 0],
									y_input_ptr[column + 1],
									v_input_ptr[chroma_column + 1],
									y_input_ptr[column + 4]);

		// Reduce the scale to 10 bits
		yuv1_epi32 = _mm_srli_epi32(yuv1_epi32, descale);
		yuv2_epi32 = _mm_srli_epi32(yuv2_epi32, descale);
		yuv3_epi32 = _mm_srli_epi32(yuv3_epi32, descale);
#if 0
		// Saturate the pixels
		mask_epi32 = _mm_cmpgt_epi32(yuv1_epi32, limit_epi32);
		yuv1_epi32 = _mm_andnot_si128(mask_epi32, yuv1_epi32);
		mask_epi32 = _mm_and_si128(mask_epi32, limit_epi32);
		yuv1_epi32 = _mm_or_si128(yuv1_epi32, mask_epi32);

		// Saturate the pixels
		mask_epi32 = _mm_cmpgt_epi32(yuv2_epi32, limit_epi32);
		yuv2_epi32 = _mm_andnot_si128(mask_epi32, yuv2_epi32);
		mask_epi32 = _mm_and_si128(mask_epi32, limit_epi32);
		yuv2_epi32 = _mm_or_si128(yuv2_epi32, mask_epi32);

		// Saturate the pixels
		mask_epi32 = _mm_cmpgt_epi32(yuv3_epi32, limit_epi32);
		yuv3_epi32 = _mm_andnot_si128(mask_epi32, yuv3_epi32);
		mask_epi32 = _mm_and_si128(mask_epi32, limit_epi32);
		yuv3_epi32 = _mm_or_si128(yuv3_epi32, mask_epi32);
#endif
		// Pack the first group of pixels into the V210 output
		v210_epi32 = yuv1_epi32;
		v210_epi32 = _mm_slli_epi32(v210_epi32, V210_VALUE2_SHIFT);

		// Pack the second group of pixels into the V210 output
		v210_epi32 = _mm_or_si128(v210_epi32, yuv2_epi32);
		v210_epi32 = _mm_slli_epi32(v210_epi32, V210_VALUE2_SHIFT);

		// Pack the third group of pixels into the V210 output
		v210_epi32 = _mm_or_si128(v210_epi32, yuv3_epi32);

		// Store the group of V210 packed pixels
		_mm_store_si128(output_ptr++, v210_epi32);
	}

	// Should have exited the loop at the post processing column
	assert(column == post_column);

	y_input_ptr = &y_input_ptr[column];
	u_input_ptr = &u_input_ptr[column/2];
	v_input_ptr = &v_input_ptr[column/2];
	v210_output_ptr = (uint32_t *)output_ptr;


	// Must process an integer number of four double word groups
	assert((v210_width % v210_column_step) == 0);

	//for (; column < v210_width; column += v210_column_step)
	if(length > v210_width)
	{
		uint32_t yuv;

		// Read the first twelve YUV values
		int y1 = *(y_input_ptr++) >> descale;
		int u1 = *(u_input_ptr++) >> descale;
		int y2 = *(y_input_ptr++) >> descale;
		int v1 = *(v_input_ptr++) >> descale;


		// Assemble and store the first word of packed values
		yuv = (v1 << V210_VALUE3_SHIFT) | (y1 << V210_VALUE2_SHIFT) | (u1 << V210_VALUE1_SHIFT);
		*(v210_output_ptr++) = yuv;

		// Assemble and store the second word of packed values
		yuv = (y1 << V210_VALUE3_SHIFT) | (u1 << V210_VALUE2_SHIFT) | (y2 << V210_VALUE1_SHIFT);
		*(v210_output_ptr++) = yuv;

		// Assemble and store the third word of packed values
		yuv = (u1 << V210_VALUE3_SHIFT) | (y2 << V210_VALUE2_SHIFT) | (v1 << V210_VALUE1_SHIFT);
		*(v210_output_ptr++) = yuv;

		// Assemble and store the fourth word of packed values
		yuv = (y2 << V210_VALUE3_SHIFT) | (v1 << V210_VALUE2_SHIFT) | (y1 << V210_VALUE1_SHIFT);
		*(v210_output_ptr++) = yuv;
	}
}


/* ---- ConvertV210RowToPlanar16s_sse2 ---- */
void ConvertV210RowToPlanar16s_sse2(uint8_t *input, int length, PIXEL *y_output, PIXEL *u_output, PIXEL *v_output)
{
	// Note: This routine swaps the chroma values

	uint32_t *yuv_ptr;
	PIXEL *y_ptr;
	PIXEL *u_ptr;
	PIXEL *v_ptr;

	// Start processing at the leftmost column
	int column = 0;

	__m128i *input_ptr = (__m128i *)input;
	__m128i *y_output_ptr = (__m128i *)y_output;
	__m128i *u_output_ptr = (__m128i *)v_output;
	__m128i *v_output_ptr = (__m128i *)u_output;


	int column_step = 48;
	int post_column = length - (length % column_step);

	//which replaces _mm_set1_epi64(_m_from_int(V210_VALUE_MASK))?
	const __m128i mask64_epi32 = _mm_setr_epi32(V210_VALUE_MASK, 0, V210_VALUE_MASK, 0);  

	// Must have an even number of pixels
	assert((length % 2) == 0);

	for (; column < post_column; column += column_step)
	{
		const __m128i mask_epi32 = _mm_set1_epi32(V210_VALUE_MASK);

		__m128i input_si128;

		__m128i yuv1_epi32;
		__m128i yuv2_epi32;
		__m128i yuv3_epi32;

		__m128i y1_epi32;
		__m128i y2_epi32;
		__m128i y3_epi32;

		__m128i yy1_epi32;
		__m128i yy2_epi32;
		__m128i yy3_epi32;
		__m128i yy4_epi32;

		__m128i yyyy1_epi32;
		__m128i yyyy2_epi32;
		__m128i yyyy3_epi32;

		__m128i uv1_epi32;
		__m128i uv2_epi32;
		__m128i uv3_epi32;
		__m128i uv4_epi32;
		__m128i uv5_epi32;
		__m128i uv6_epi32;

		__m128i u1_epi32;
		__m128i v1_epi32;
		__m128i u2_epi32;
		__m128i v2_epi32;

		__m128i u3_epi32;
		__m128i v3_epi32;
		__m128i u4_epi32;
		__m128i v4_epi32;

		__m128i u5_epi32;
		__m128i v5_epi32;
		__m128i u6_epi32;
		__m128i v6_epi32;

		__m128i uuuu1_epi32;
		__m128i uuuu2_epi32;
		__m128i uuuu3_epi32;
		__m128i vvvv1_epi32;
		__m128i vvvv2_epi32;
		__m128i vvvv3_epi32;

		__m128i y1_epi16;
		__m128i y2_epi16;
		__m128i y3_epi16;
		__m128i u1_epi16;
		__m128i u2_epi16;
		__m128i u3_epi16;
		__m128i v1_epi16;
		__m128i v2_epi16;
		__m128i v3_epi16;


		/***** Phase One *****/

		// Read the first group of six packed 10-bit pixels
		//input_si128 = _mm_loadu_si128(input_ptr++);
		input_si128 = _mm_load_si128(input_ptr++);

		// Unpack the twelve luma and chroma values into three sets of values
		yuv1_epi32 = _mm_and_si128(input_si128, mask_epi32);

		input_si128 = _mm_srli_epi32(input_si128, V210_VALUE2_SHIFT);
		yuv2_epi32 = _mm_and_si128(input_si128, mask_epi32);

		input_si128 = _mm_srli_epi32(input_si128, V210_VALUE2_SHIFT);
		yuv3_epi32 = _mm_and_si128(input_si128, mask_epi32);

		// Unpack the luma values
		y1_epi32 = _mm_and_si128(yuv2_epi32, mask64_epi32);
		y2_epi32 = _mm_srli_epi64(yuv1_epi32, 32);
		y3_epi32 = _mm_srli_epi64(yuv3_epi32, 32);

		// Repack the luma values in the correct order
		yy1_epi32 = _mm_unpacklo_epi64(y1_epi32, y2_epi32);
		yy2_epi32 = _mm_unpackhi_epi64(y1_epi32, y2_epi32);

		yy3_epi32 = _mm_unpacklo_epi64(y3_epi32, yy2_epi32);
		yy4_epi32 = _mm_unpackhi_epi64(yy2_epi32, y3_epi32);

		// Pack the first four luma values
		yyyy1_epi32 = _mm_packs_epi32(yy1_epi32, yy3_epi32);

		// Unpack the chroma values
		uv1_epi32 = _mm_and_si128(yuv1_epi32, mask64_epi32);
		uv2_epi32 = _mm_srli_epi64(yuv2_epi32, 32);
		uv3_epi32 = _mm_and_si128(yuv3_epi32, mask64_epi32);

		// Repack the first pair of chroma values
		u1_epi32 = _mm_unpacklo_epi32(uv1_epi32, uv2_epi32);
		uv3_epi32 = _mm_shuffle_epi32(uv3_epi32, _MM_SHUFFLE(1, 0, 3, 2));
		v1_epi32 = _mm_unpackhi_epi32(uv3_epi32, uv1_epi32);


		/***** Phase Two *****/

		// Read the second group of six packed 10-bit pixels
		//input_si128 = _mm_loadu_si128(input_ptr++);
		input_si128 = _mm_load_si128(input_ptr++);

		// Unpack the twelve luma and chroma values into three sets of values
		yuv1_epi32 = _mm_and_si128(input_si128, mask_epi32);

		input_si128 = _mm_srli_epi32(input_si128, V210_VALUE2_SHIFT);
		yuv2_epi32 = _mm_and_si128(input_si128, mask_epi32);

		input_si128 = _mm_srli_epi32(input_si128, V210_VALUE2_SHIFT);
		yuv3_epi32 = _mm_and_si128(input_si128, mask_epi32);

		// Unpack the luma values
		y1_epi32 = _mm_and_si128(yuv2_epi32, mask64_epi32);
		y2_epi32 = _mm_srli_epi64(yuv1_epi32, 32);
		y3_epi32 = _mm_srli_epi64(yuv3_epi32, 32);

		// Repack the luma values in the correct order
		yy1_epi32 = _mm_unpacklo_epi64(y1_epi32, y2_epi32);
		yy2_epi32 = _mm_unpackhi_epi64(y1_epi32, y2_epi32);

		// Combine the first two luma values with two values from the previous phase
		yyyy2_epi32 = _mm_packs_epi32(yy4_epi32, yy1_epi32);

		// Repack the last four of six luma values from this phase
		yyyy3_epi32 = _mm_packs_epi32(y3_epi32, yy2_epi32);
		yyyy3_epi32 = _mm_shuffle_epi32(yyyy3_epi32, _MM_SHUFFLE(1, 3, 2, 0));

		// Unpack the chroma values
		uv4_epi32 = _mm_and_si128(yuv1_epi32, mask64_epi32);
		uv5_epi32 = _mm_srli_epi64(yuv2_epi32, 32);
		uv6_epi32 = _mm_and_si128(yuv3_epi32, mask64_epi32);

		// Repack the second pair of chroma values
		u2_epi32 = _mm_unpacklo_epi32(uv3_epi32, uv4_epi32);
		uv2_epi32 = _mm_shuffle_epi32(uv2_epi32, _MM_SHUFFLE(1, 0, 3, 2));
		v2_epi32 = _mm_unpacklo_epi32(uv2_epi32, uv6_epi32);

		// Repack the third pair of chroma values
		v3_epi32 = _mm_unpackhi_epi32(uv4_epi32, uv5_epi32);
		uv6_epi32 = _mm_shuffle_epi32(uv6_epi32, _MM_SHUFFLE(1, 0, 3, 2));
		u3_epi32 = _mm_unpacklo_epi32(uv5_epi32, uv6_epi32);

		// Combine the first and second pairs of chroma values
		uuuu1_epi32 = _mm_unpacklo_epi64(u1_epi32, u2_epi32);
		vvvv1_epi32 = _mm_unpacklo_epi64(v1_epi32, v2_epi32);

		// Combine the first eight luma values
		y1_epi16 = _mm_packs_epi32(yyyy1_epi32, yyyy2_epi32);

		// Store the first eight luma values
		_mm_store_si128(y_output_ptr++, y1_epi16);


		/***** Phase Three *****/

		// Read the third group of six packed 10-bit pixels
		//input_si128 = _mm_loadu_si128(input_ptr++);
		input_si128 = _mm_load_si128(input_ptr++);

		// Unpack the twelve luma and chroma values into three sets of values
		yuv1_epi32 = _mm_and_si128(input_si128, mask_epi32);

		input_si128 = _mm_srli_epi32(input_si128, V210_VALUE2_SHIFT);
		yuv2_epi32 = _mm_and_si128(input_si128, mask_epi32);

		input_si128 = _mm_srli_epi32(input_si128, V210_VALUE2_SHIFT);
		yuv3_epi32 = _mm_and_si128(input_si128, mask_epi32);

		// Unpack the luma values
		y1_epi32 = _mm_and_si128(yuv2_epi32, mask64_epi32);
		y2_epi32 = _mm_srli_epi64(yuv1_epi32, 32);
		y3_epi32 = _mm_srli_epi64(yuv3_epi32, 32);

		// Repack the luma values in the correct order
		yy1_epi32 = _mm_unpacklo_epi64(y1_epi32, y2_epi32);
		yy2_epi32 = _mm_unpackhi_epi64(y1_epi32, y2_epi32);

		yy3_epi32 = _mm_unpacklo_epi64(y3_epi32, yy2_epi32);
		yy4_epi32 = _mm_unpackhi_epi64(yy2_epi32, y3_epi32);

		// Pack the first four luma values from this phase
		yyyy1_epi32 = _mm_packs_epi32(yy1_epi32, yy3_epi32);

		// Combine the four luma values with four luma from the last phase
		y2_epi16 = _mm_packs_epi32(yyyy3_epi32, yyyy1_epi32);

		// Store the second eight luma values
		_mm_store_si128(y_output_ptr++, y2_epi16);

		// Unpack the chroma values
		uv1_epi32 = _mm_and_si128(yuv1_epi32, mask64_epi32);
		uv2_epi32 = _mm_srli_epi64(yuv2_epi32, 32);
		uv3_epi32 = _mm_and_si128(yuv3_epi32, mask64_epi32);

		// Repack the fourth pair of chroma values
		u4_epi32 = _mm_unpacklo_epi32(uv1_epi32, uv2_epi32);
		uv3_epi32 = _mm_shuffle_epi32(uv3_epi32, _MM_SHUFFLE(1, 0, 3, 2));
		v4_epi32 = _mm_unpackhi_epi32(uv3_epi32, uv1_epi32);

		// Combine the third and fourth pairs of chroma values
		uuuu2_epi32 = _mm_unpacklo_epi64(u3_epi32, u4_epi32);
		vvvv2_epi32 = _mm_unpacklo_epi64(v3_epi32, v4_epi32);

		// Combine the first eight chroma values
		u1_epi16 = _mm_packs_epi32(uuuu1_epi32, uuuu2_epi32);
		v1_epi16 = _mm_packs_epi32(vvvv1_epi32, vvvv2_epi32);

		// Store the first eight chroma values
		_mm_store_si128(u_output_ptr++, u1_epi16);
		_mm_store_si128(v_output_ptr++, v1_epi16);


		/***** Phase Four *****/

		// Read the fourth group of six packed 10-bit pixels
		//input_si128 = _mm_loadu_si128(input_ptr++);
		input_si128 = _mm_load_si128(input_ptr++);

		// Unpack the twelve luma and chroma values into three sets of values
		yuv1_epi32 = _mm_and_si128(input_si128, mask_epi32);

		input_si128 = _mm_srli_epi32(input_si128, V210_VALUE2_SHIFT);
		yuv2_epi32 = _mm_and_si128(input_si128, mask_epi32);

		input_si128 = _mm_srli_epi32(input_si128, V210_VALUE2_SHIFT);
		yuv3_epi32 = _mm_and_si128(input_si128, mask_epi32);

		// Unpack the luma values
		y1_epi32 = _mm_and_si128(yuv2_epi32, mask64_epi32);
		y2_epi32 = _mm_srli_epi64(yuv1_epi32, 32);
		y3_epi32 = _mm_srli_epi64(yuv3_epi32, 32);

		// Repack the luma values in the correct order
		yy1_epi32 = _mm_unpacklo_epi64(y1_epi32, y2_epi32);
		yy2_epi32 = _mm_unpackhi_epi64(y1_epi32, y2_epi32);

		// Combine the first two luma values with two values from the previous phase
		yyyy2_epi32 = _mm_packs_epi32(yy4_epi32, yy1_epi32);

		// Repack the last four of six luma values from this phase
		yyyy3_epi32 = _mm_packs_epi32(y3_epi32, yy2_epi32);
		yyyy3_epi32 = _mm_shuffle_epi32(yyyy3_epi32, _MM_SHUFFLE(1, 3, 2, 0));

		// Unpack the chroma values
		uv4_epi32 = _mm_and_si128(yuv1_epi32, mask64_epi32);
		uv5_epi32 = _mm_srli_epi64(yuv2_epi32, 32);
		uv6_epi32 = _mm_and_si128(yuv3_epi32, mask64_epi32);

		// Repack the fifth pair of chroma values
		u5_epi32 = _mm_unpacklo_epi32(uv3_epi32, uv4_epi32);
		uv2_epi32 = _mm_shuffle_epi32(uv2_epi32, _MM_SHUFFLE(1, 0, 3, 2));
		v5_epi32 = _mm_unpacklo_epi32(uv2_epi32, uv6_epi32);

		// Repack the sixth pair of chroma values
		v6_epi32 = _mm_unpackhi_epi32(uv4_epi32, uv5_epi32);
		uv6_epi32 = _mm_shuffle_epi32(uv6_epi32, _MM_SHUFFLE(1, 0, 3, 2));
		u6_epi32 = _mm_unpacklo_epi32(uv5_epi32, uv6_epi32);

		// Combine the third eight luma values
		y3_epi16 = _mm_packs_epi32(yyyy2_epi32, yyyy3_epi32);

		// Store the third eight luma values
		_mm_store_si128(y_output_ptr++, y3_epi16);

		// Combine the fifth and sixth pairs of chroma values
		uuuu3_epi32 = _mm_unpacklo_epi64(u5_epi32, u6_epi32);
		vvvv3_epi32 = _mm_unpacklo_epi64(v5_epi32, v6_epi32);


		/***** Phase Five *****/

		// Read the fifth group of six packed 10-bit pixels
		//input_si128 = _mm_loadu_si128(input_ptr++);
		input_si128 = _mm_load_si128(input_ptr++);

		// Unpack the twelve luma and chroma values into three sets of values
		yuv1_epi32 = _mm_and_si128(input_si128, mask_epi32);

		input_si128 = _mm_srli_epi32(input_si128, V210_VALUE2_SHIFT);
		yuv2_epi32 = _mm_and_si128(input_si128, mask_epi32);

		input_si128 = _mm_srli_epi32(input_si128, V210_VALUE2_SHIFT);
		yuv3_epi32 = _mm_and_si128(input_si128, mask_epi32);

		// Unpack the luma values
		y1_epi32 = _mm_and_si128(yuv2_epi32, mask64_epi32);
		y2_epi32 = _mm_srli_epi64(yuv1_epi32, 32);
		y3_epi32 = _mm_srli_epi64(yuv3_epi32, 32);

		// Repack the luma values in the correct order
		yy1_epi32 = _mm_unpacklo_epi64(y1_epi32, y2_epi32);
		yy2_epi32 = _mm_unpackhi_epi64(y1_epi32, y2_epi32);

		yy3_epi32 = _mm_unpacklo_epi64(y3_epi32, yy2_epi32);
		yy4_epi32 = _mm_unpackhi_epi64(yy2_epi32, y3_epi32);

		// Pack the first four luma values from this phase
		yyyy1_epi32 = _mm_packs_epi32(yy1_epi32, yy3_epi32);

		// Unpack the chroma values
		uv1_epi32 = _mm_and_si128(yuv1_epi32, mask64_epi32);
		uv2_epi32 = _mm_srli_epi64(yuv2_epi32, 32);
		uv3_epi32 = _mm_and_si128(yuv3_epi32, mask64_epi32);

		// Repack the seventh pair of chroma values
		u1_epi32 = _mm_unpacklo_epi32(uv1_epi32, uv2_epi32);
		uv3_epi32 = _mm_shuffle_epi32(uv3_epi32, _MM_SHUFFLE(1, 0, 3, 2));
		v1_epi32 = _mm_unpackhi_epi32(uv3_epi32, uv1_epi32);


		/***** Phase Six *****/

		// Read the sixth group of six packed 10-bit pixels
		//input_si128 = _mm_loadu_si128(input_ptr++);
		input_si128 = _mm_load_si128(input_ptr++);

		// Unpack the twelve luma and chroma values into three sets of values
		yuv1_epi32 = _mm_and_si128(input_si128, mask_epi32);

		input_si128 = _mm_srli_epi32(input_si128, V210_VALUE2_SHIFT);
		yuv2_epi32 = _mm_and_si128(input_si128, mask_epi32);

		input_si128 = _mm_srli_epi32(input_si128, V210_VALUE2_SHIFT);
		yuv3_epi32 = _mm_and_si128(input_si128, mask_epi32);

		// Unpack the luma values
		y1_epi32 = _mm_and_si128(yuv2_epi32, mask64_epi32);
		y2_epi32 = _mm_srli_epi64(yuv1_epi32, 32);
		y3_epi32 = _mm_srli_epi64(yuv3_epi32, 32);

		// Repack the luma values in the correct order
		yy1_epi32 = _mm_unpacklo_epi64(y1_epi32, y2_epi32);
		yy2_epi32 = _mm_unpackhi_epi64(y1_epi32, y2_epi32);

		// Combine the first two luma values with two values from the previous phase
		yyyy2_epi32 = _mm_packs_epi32(yy4_epi32, yy1_epi32);

		// Repack the last four of six luma values from this phase
		yyyy3_epi32 = _mm_packs_epi32(y3_epi32, yy2_epi32);
		yyyy3_epi32 = _mm_shuffle_epi32(yyyy3_epi32, _MM_SHUFFLE(1, 3, 2, 0));

		// Unpack the chroma values
		uv4_epi32 = _mm_and_si128(yuv1_epi32, mask64_epi32);
		uv5_epi32 = _mm_srli_epi64(yuv2_epi32, 32);
		uv6_epi32 = _mm_and_si128(yuv3_epi32, mask64_epi32);

		// Repack the eighth pair of chroma values
		u2_epi32 = _mm_unpacklo_epi32(uv3_epi32, uv4_epi32);
		uv2_epi32 = _mm_shuffle_epi32(uv2_epi32, _MM_SHUFFLE(1, 0, 3, 2));
		v2_epi32 = _mm_unpacklo_epi32(uv2_epi32, uv6_epi32);

		// Repack the ninth pair of chroma values
		v3_epi32 = _mm_unpackhi_epi32(uv4_epi32, uv5_epi32);
		uv6_epi32 = _mm_shuffle_epi32(uv6_epi32, _MM_SHUFFLE(1, 0, 3, 2));
		u3_epi32 = _mm_unpacklo_epi32(uv5_epi32, uv6_epi32);

		// Combine the seventh and eighth pairs of chroma values
		uuuu1_epi32 = _mm_unpacklo_epi64(u1_epi32, u2_epi32);
		vvvv1_epi32 = _mm_unpacklo_epi64(v1_epi32, v2_epi32);

		// Combine the fourth eight luma values
		y1_epi16 = _mm_packs_epi32(yyyy1_epi32, yyyy2_epi32);

		// Store the fourth eight luma values
		_mm_store_si128(y_output_ptr++, y1_epi16);

		// Combine the second eight chroma values
		u2_epi16 = _mm_packs_epi32(uuuu3_epi32, uuuu1_epi32);
		v2_epi16 = _mm_packs_epi32(vvvv3_epi32, vvvv1_epi32);

		// Store the second eight chroma values
		_mm_store_si128(u_output_ptr++, u2_epi16);
		_mm_store_si128(v_output_ptr++, v2_epi16);


		/***** Phase Seven *****/

		// Read the seventh group of six packed 10-bit pixels
		//input_si128 = _mm_loadu_si128(input_ptr++);
		input_si128 = _mm_load_si128(input_ptr++);

		// Unpack the twelve luma and chroma values into three sets of values
		yuv1_epi32 = _mm_and_si128(input_si128, mask_epi32);

		input_si128 = _mm_srli_epi32(input_si128, V210_VALUE2_SHIFT);
		yuv2_epi32 = _mm_and_si128(input_si128, mask_epi32);

		input_si128 = _mm_srli_epi32(input_si128, V210_VALUE2_SHIFT);
		yuv3_epi32 = _mm_and_si128(input_si128, mask_epi32);

		// Unpack the luma values
		y1_epi32 = _mm_and_si128(yuv2_epi32, mask64_epi32);
		y2_epi32 = _mm_srli_epi64(yuv1_epi32, 32);
		y3_epi32 = _mm_srli_epi64(yuv3_epi32, 32);

		// Repack the luma values in the correct order
		yy1_epi32 = _mm_unpacklo_epi64(y1_epi32, y2_epi32);
		yy2_epi32 = _mm_unpackhi_epi64(y1_epi32, y2_epi32);

		yy3_epi32 = _mm_unpacklo_epi64(y3_epi32, yy2_epi32);
		yy4_epi32 = _mm_unpackhi_epi64(yy2_epi32, y3_epi32);

		// Pack the first four luma values from this phase
		yyyy1_epi32 = _mm_packs_epi32(yy1_epi32, yy3_epi32);

		// Combine the four luma values with four luma from the last phase
		y2_epi16 = _mm_packs_epi32(yyyy3_epi32, yyyy1_epi32);

		// Store the fifth eight luma values
		_mm_store_si128(y_output_ptr++, y2_epi16);

		// Unpack the chroma values
		uv1_epi32 = _mm_and_si128(yuv1_epi32, mask64_epi32);
		uv2_epi32 = _mm_srli_epi64(yuv2_epi32, 32);
		uv3_epi32 = _mm_and_si128(yuv3_epi32, mask64_epi32);

		// Repack the tenth pair of chroma values
		u4_epi32 = _mm_unpacklo_epi32(uv1_epi32, uv2_epi32);
		uv3_epi32 = _mm_shuffle_epi32(uv3_epi32, _MM_SHUFFLE(1, 0, 3, 2));
		v4_epi32 = _mm_unpackhi_epi32(uv3_epi32, uv1_epi32);

		// Combine the ninth and tenth pairs of chroma values
		uuuu2_epi32 = _mm_unpacklo_epi64(u3_epi32, u4_epi32);
		vvvv2_epi32 = _mm_unpacklo_epi64(v3_epi32, v4_epi32);


		/***** Phase Eight *****/

		// Read the eighth group of six packed 10-bit pixels
		//input_si128 = _mm_loadu_si128(input_ptr++);
		input_si128 = _mm_loadu_si128(input_ptr++);

		// Unpack the twelve luma and chroma values into three sets of values
		yuv1_epi32 = _mm_and_si128(input_si128, mask_epi32);

		input_si128 = _mm_srli_epi32(input_si128, V210_VALUE2_SHIFT);
		yuv2_epi32 = _mm_and_si128(input_si128, mask_epi32);

		input_si128 = _mm_srli_epi32(input_si128, V210_VALUE2_SHIFT);
		yuv3_epi32 = _mm_and_si128(input_si128, mask_epi32);

		// Unpack the luma values
		y1_epi32 = _mm_and_si128(yuv2_epi32, mask64_epi32);
		y2_epi32 = _mm_srli_epi64(yuv1_epi32, 32);
		y3_epi32 = _mm_srli_epi64(yuv3_epi32, 32);

		// Repack the luma values in the correct order
		yy1_epi32 = _mm_unpacklo_epi64(y1_epi32, y2_epi32);
		yy2_epi32 = _mm_unpackhi_epi64(y1_epi32, y2_epi32);

		// Combine the first two luma values with two values from the previous phase
		yyyy2_epi32 = _mm_packs_epi32(yy4_epi32, yy1_epi32);

		// Repack the last four of six luma values from this phase
		yyyy3_epi32 = _mm_packs_epi32(y3_epi32, yy2_epi32);
		yyyy3_epi32 = _mm_shuffle_epi32(yyyy3_epi32, _MM_SHUFFLE(1, 3, 2, 0));

		// Unpack the chroma values
		uv4_epi32 = _mm_and_si128(yuv1_epi32, mask64_epi32);
		uv5_epi32 = _mm_srli_epi64(yuv2_epi32, 32);
		uv6_epi32 = _mm_and_si128(yuv3_epi32, mask64_epi32);

		// Repack the eleventh pair of chroma values
		u5_epi32 = _mm_unpacklo_epi32(uv3_epi32, uv4_epi32);
		uv2_epi32 = _mm_shuffle_epi32(uv2_epi32, _MM_SHUFFLE(1, 0, 3, 2));
		v5_epi32 = _mm_unpacklo_epi32(uv2_epi32, uv6_epi32);

		// Repack the twelfth pair of chroma values
		v6_epi32 = _mm_unpackhi_epi32(uv4_epi32, uv5_epi32);
		uv6_epi32 = _mm_shuffle_epi32(uv6_epi32, _MM_SHUFFLE(1, 0, 3, 2));
		u6_epi32 = _mm_unpacklo_epi32(uv5_epi32, uv6_epi32);

		// Combine the sixth eight luma values
		y3_epi16 = _mm_packs_epi32(yyyy2_epi32, yyyy3_epi32);

		// Store the sixth eight luma values
		_mm_store_si128(y_output_ptr++, y3_epi16);

		// Combine the eleventh and twelfth pairs of chroma values
		uuuu3_epi32 = _mm_unpacklo_epi64(u5_epi32, u6_epi32);
		vvvv3_epi32 = _mm_unpacklo_epi64(v5_epi32, v6_epi32);

		// Combine the third eight chroma values
		u3_epi16 = _mm_packs_epi32(uuuu2_epi32, uuuu3_epi32);
		v3_epi16 = _mm_packs_epi32(vvvv2_epi32, vvvv3_epi32);

		// Store the third eight chroma values
		_mm_store_si128(u_output_ptr++, u3_epi16);
		_mm_store_si128(v_output_ptr++, v3_epi16);
	}
	
	// Check that the fast loop terminated at the post processing column
	assert(column == post_column);


	// Must have an even number of pixels
	assert((length % 2) == 0);

	yuv_ptr = (uint32_t *)input_ptr;
	y_ptr = (PIXEL *)y_output_ptr;
	u_ptr = (PIXEL *)u_output_ptr;
	v_ptr = (PIXEL *)v_output_ptr;
	{

		uint32_t yuv;

		int y;
		int u;
		int v;

		for (; column < length - (length % 6); column += 6)
		{
			// Note: This routine swaps the chroma values

			// Read the first word
			yuv = *(yuv_ptr++);

			u = (yuv >> V210_VALUE1_SHIFT) & V210_VALUE_MASK;
			y = (yuv >> V210_VALUE2_SHIFT) & V210_VALUE_MASK;
			v = (yuv >> V210_VALUE3_SHIFT) & V210_VALUE_MASK;

			*(y_ptr++) = y;
			*(v_ptr++) = v;

			// Read the second word
			yuv = *(yuv_ptr++);

			y = (yuv >> V210_VALUE1_SHIFT) & V210_VALUE_MASK;

			*(y_ptr++) = y;
			*(u_ptr++) = u;

			u = (yuv >> V210_VALUE2_SHIFT) & V210_VALUE_MASK;
			y = (yuv >> V210_VALUE3_SHIFT) & V210_VALUE_MASK;

			*(y_ptr++) = y;
			*(v_ptr++) = v;

			// Read the third word
			yuv = *(yuv_ptr++);

			v = (yuv >> V210_VALUE1_SHIFT) & V210_VALUE_MASK;
			y = (yuv >> V210_VALUE2_SHIFT) & V210_VALUE_MASK;

			*(y_ptr++) = y;
			*(u_ptr++) = u;

			u = (yuv >> V210_VALUE3_SHIFT) & V210_VALUE_MASK;

			// Read the fourth word
			yuv = *(yuv_ptr++);
			y = (yuv >> V210_VALUE1_SHIFT) & V210_VALUE_MASK;

			*(y_ptr++) = y;
			*(v_ptr++) = v;

			v = (yuv >> V210_VALUE2_SHIFT) & V210_VALUE_MASK;
			y = (yuv >> V210_VALUE3_SHIFT) & V210_VALUE_MASK;

			*(y_ptr++) = y;
			*(u_ptr++) = u;
		}

		if(column < length)
		{
			// Note: This routine swaps the chroma values

			// Read the first word
			yuv = *(yuv_ptr++);

			u = (yuv >> V210_VALUE1_SHIFT) & V210_VALUE_MASK;
			y = (yuv >> V210_VALUE2_SHIFT) & V210_VALUE_MASK;
			v = (yuv >> V210_VALUE3_SHIFT) & V210_VALUE_MASK;

			*(y_ptr++) = y;
			*(v_ptr++) = v;

			// Read the second word
			yuv = *(yuv_ptr++);

			y = (yuv >> V210_VALUE1_SHIFT) & V210_VALUE_MASK;

			*(y_ptr++) = y;
			*(u_ptr++) = u;

			column+=2;
		}

		if(column < length)
		{
			u = (yuv >> V210_VALUE2_SHIFT) & V210_VALUE_MASK;
			y = (yuv >> V210_VALUE3_SHIFT) & V210_VALUE_MASK;

			*(y_ptr++) = y;
			*(v_ptr++) = v;

			// Read the third word
			yuv = *(yuv_ptr++);

			v = (yuv >> V210_VALUE1_SHIFT) & V210_VALUE_MASK;
			y = (yuv >> V210_VALUE2_SHIFT) & V210_VALUE_MASK;

			*(y_ptr++) = y;
			*(u_ptr++) = u;

			column+=2;
		}

		if(column < length)
		{
			u = (yuv >> V210_VALUE3_SHIFT) & V210_VALUE_MASK;

			// Read the fourth word
			yuv = *(yuv_ptr++);
			y = (yuv >> V210_VALUE1_SHIFT) & V210_VALUE_MASK;

			*(y_ptr++) = y;
			*(v_ptr++) = v;

			v = (yuv >> V210_VALUE2_SHIFT) & V210_VALUE_MASK;
			y = (yuv >> V210_VALUE3_SHIFT) & V210_VALUE_MASK;

			*(y_ptr++) = y;
			*(u_ptr++) = u;

			column+=2;
		}
	}
}


/* ---- UnpackRowYUV16s_sse2 ---- */
void UnpackRowYUV16s_sse2(uint8_t *input, PIXEL *output, int width, int channel, 
					 int format, int shift, int limit_yuv, int conv_601_709) 
{
	// Compute the length of the input row (in bytes) from the output width
	int length = width * ((channel == 0) ? 2 : 4);

	// Process two groups of eight bytes per loop iteration
	int column_step = 16;
	int post_column = length - (length % column_step);
	int column;

	// Start processing at the leftmost column
	column = 0;

	if(format == COLOR_FORMAT_YUYV)
	{

		{
			__m128i *input_ptr = (__m128i *)input;
			__m128i *output_ptr = (__m128i *)output;
			__m128i input_epu8;
			__m128i y1y2_epi16;
			__m128i u1v1_epi16;
			__m128i u1u1_epi16;
			__m128i v1v1_epi16;
			__m128i tmp_epi16;
			
			__m128i limit_epi16 = _mm_set1_epi16(0x7fff - 0x03ff);

			if (channel == 0)
			{
				for (; column < post_column; column += column_step)
				{
					input_epu8 = _mm_load_si128(input_ptr++); //yuyvyuyvyuyvyuyv

					// Unpack the first eight luma values
					y1y2_epi16 = _mm_and_si128(input_epu8, _mm_set1_epi16(0x00FF));

					if(limit_yuv && shift == 2)//luma range and 709 fix for Canon 5D
					{					
						if(conv_601_709)// 601  to 709 conversion
						{
							// Unpack the first eight luma values
							u1v1_epi16 = _mm_and_si128(input_epu8, _mm_set1_epi16(0xFF00));
							u1v1_epi16 = _mm_srli_epi16(u1v1_epi16, 8);

							y1y2_epi16 = _mm_mullo_epi16(y1y2_epi16, _mm_set1_epi16(55));
							y1y2_epi16 = _mm_srai_epi16(y1y2_epi16, 4);
							y1y2_epi16 = _mm_adds_epi16(y1y2_epi16, _mm_set1_epi16(64));

							// assume 601 to 709 for Canon limit_yuv fixes
							u1v1_epi16 = _mm_mullo_epi16(u1v1_epi16, _mm_set1_epi16(56));
							u1v1_epi16 = _mm_srai_epi16(u1v1_epi16, 4);
							u1v1_epi16 = _mm_adds_epi16(u1v1_epi16, _mm_set1_epi16(64));

							u1v1_epi16 = _mm_subs_epi16(u1v1_epi16, _mm_set1_epi16(512));

							u1u1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF));
							tmp_epi16  = _mm_slli_epi32(u1v1_epi16, 16);
							u1u1_epi16 = _mm_or_si128(u1u1_epi16, tmp_epi16); 

							v1v1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF0000));
							tmp_epi16  = _mm_srli_epi32(v1v1_epi16, 16);
							v1v1_epi16 = _mm_or_si128(v1v1_epi16, tmp_epi16); 

							u1u1_epi16 = _mm_mulhi_epi16(u1u1_epi16, _mm_set1_epi16(118<<6));  //10*10<<6 = 10bit
							v1v1_epi16 = _mm_mulhi_epi16(v1v1_epi16, _mm_set1_epi16(212<<6));  //10*10<<6 = 10bit

							// convert Luma 601 to 709
							//y1 = (1024*y1 - 212*(v-512) - 118*(u-512))>>10;
							//y2 = (1024*y2 - 212*(v-512) - 118*(u-512))>>10;
							y1y2_epi16 = _mm_subs_epi16(y1y2_epi16, v1v1_epi16); 
							y1y2_epi16 = _mm_subs_epi16(y1y2_epi16, u1u1_epi16);

							// limit to 10-bit rnge - 0 to 1023						
							y1y2_epi16 = _mm_adds_epi16(y1y2_epi16, limit_epi16);
							y1y2_epi16 = _mm_subs_epu16(y1y2_epi16, limit_epi16);
						}
						else
						{
							y1y2_epi16 = _mm_mullo_epi16(y1y2_epi16, _mm_set1_epi16(55));
							y1y2_epi16 = _mm_srai_epi16(y1y2_epi16, 4);
							y1y2_epi16 = _mm_adds_epi16(y1y2_epi16, _mm_set1_epi16(64));
						}
					}
					else if(conv_601_709 && shift == 2)//bump 8-bit 601 to 10-bit 709
					{					
						// Unpack the first eight luma values
						u1v1_epi16 = _mm_and_si128(input_epu8, _mm_set1_epi16(0xFF00));
						u1v1_epi16 = _mm_srli_epi16(u1v1_epi16, 6); // 10-bit
						y1y2_epi16 = _mm_slli_epi16(y1y2_epi16, 2); // 10-bit

						u1v1_epi16 = _mm_subs_epi16(u1v1_epi16, _mm_set1_epi16(512));

						u1u1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF));
						tmp_epi16  = _mm_slli_epi32(u1v1_epi16, 16);
						u1u1_epi16 = _mm_or_si128(u1u1_epi16, tmp_epi16); 

						v1v1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF0000));
						tmp_epi16  = _mm_srli_epi32(v1v1_epi16, 16);
						v1v1_epi16 = _mm_or_si128(v1v1_epi16, tmp_epi16); 

						u1u1_epi16 = _mm_mulhi_epi16(u1u1_epi16, _mm_set1_epi16(118<<6));  //10*10<<6 = 10bit
						v1v1_epi16 = _mm_mulhi_epi16(v1v1_epi16, _mm_set1_epi16(212<<6));  //10*10<<6 = 10bit

						// convert Luma 601 to 709
						//y1 = (1024*y1 - 212*(v-512) - 118*(u-512))>>10;
						//y2 = (1024*y2 - 212*(v-512) - 118*(u-512))>>10;
						y1y2_epi16 = _mm_subs_epi16(y1y2_epi16, v1v1_epi16); 
						y1y2_epi16 = _mm_subs_epi16(y1y2_epi16, u1u1_epi16);

						// limit to 10-bit rnge - 0 to 1023						
						y1y2_epi16 = _mm_adds_epi16(y1y2_epi16, limit_epi16);
						y1y2_epi16 = _mm_subs_epu16(y1y2_epi16, limit_epi16);
					}
					else
					{
						y1y2_epi16 = _mm_slli_epi16(y1y2_epi16, shift);
					}


					// Store the unpacked luma values
					_mm_store_si128(output_ptr++, y1y2_epi16);
				}
			}
			else if (channel == 2) // U channel
			{
				__m128i u1uA_epi16;

				for (; column < post_column; column += column_step*2)
				{
					input_epu8 = _mm_load_si128(input_ptr++); //yuyvyuyvyuyvyuyv

					// Unpack the first eight uv pairs values
					u1v1_epi16 = _mm_and_si128(input_epu8, _mm_set1_epi16(0xFF00));
					u1v1_epi16 = _mm_srli_epi16(u1v1_epi16, 8);

					if(limit_yuv && shift == 2) //luma range and 709 fix for Canon 5D
					{
						if(conv_601_709)// 601  to 709 conversion
						{
							u1v1_epi16 = _mm_mullo_epi16(u1v1_epi16, _mm_set1_epi16(56));
							u1v1_epi16 = _mm_srai_epi16(u1v1_epi16, 1);
							u1v1_epi16 = _mm_adds_epi16(u1v1_epi16, _mm_set1_epi16(64<<3)); //should be 64 -- fixing a rounding error 

							u1v1_epi16 = _mm_subs_epi16(u1v1_epi16, _mm_set1_epi16(4096));

							u1u1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF));
							tmp_epi16  = _mm_slli_epi32(u1v1_epi16, 16);
							u1u1_epi16 = _mm_or_si128(u1u1_epi16, tmp_epi16); 

							v1v1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF0000));
							tmp_epi16  = _mm_srli_epi32(v1v1_epi16, 16);
							v1v1_epi16 = _mm_or_si128(v1v1_epi16, tmp_epi16); 

							// convert Chroma 601 to 709
							//u = (( 116*(v-512) + 1043*(u-512))>>10) + 512
							//v1v1_epi16 = _mm_slli_epi32(v1v1_epi16, 3);
							tmp_epi16  = _mm_mulhi_epi16(v1v1_epi16, _mm_set1_epi16(116<<3));    //10<<3*10<<3 = 10bit
							//u1u1_epi16 = _mm_slli_epi32(u1u1_epi16, 3);
							u1u1_epi16 = _mm_mulhi_epi16(u1u1_epi16, _mm_set1_epi16(1043<<3));     //10<<3*10<<3 = 10bit
							u1u1_epi16 = _mm_adds_epi16(u1u1_epi16, tmp_epi16);
							u1u1_epi16 = _mm_adds_epi16(u1u1_epi16, _mm_set1_epi16(512));

							// limit to 10-bit rnge - 0 to 1023						
							u1u1_epi16 = _mm_adds_epi16(u1u1_epi16, limit_epi16);
							u1u1_epi16 = _mm_subs_epu16(u1u1_epi16, limit_epi16);
							
							u1uA_epi16 = _mm_and_si128(u1u1_epi16, _mm_set1_epi32(0xFFFF));  //00uu00uu00uu00uu
						}
						else
						{
							u1v1_epi16 = _mm_mullo_epi16(u1v1_epi16, _mm_set1_epi16(56));
							u1v1_epi16 = _mm_srai_epi16(u1v1_epi16, 4);
							u1v1_epi16 = _mm_adds_epi16(u1v1_epi16, _mm_set1_epi16(64));
														
							u1uA_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF));  //00uu00uu00uu00uu
						}
					}
					else if(conv_601_709 && shift == 2)//bump 8-bit 601 to 10-bit 709
					{			
						u1v1_epi16 = _mm_slli_epi16(u1v1_epi16, 2); // 10-bit
						u1v1_epi16 = _mm_subs_epi16(u1v1_epi16, _mm_set1_epi16(512));

						u1u1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF));
						tmp_epi16  = _mm_slli_epi32(u1v1_epi16, 16);
						u1u1_epi16 = _mm_or_si128(u1u1_epi16, tmp_epi16); 

						v1v1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF0000));
						tmp_epi16  = _mm_srli_epi32(v1v1_epi16, 16);
						v1v1_epi16 = _mm_or_si128(v1v1_epi16, tmp_epi16); 

						// convert Chroma 601 to 709
						//u = (( 116*(v-512) + 1043*(u-512))>>10) + 512
						v1v1_epi16 = _mm_slli_epi32(v1v1_epi16, 3);
						tmp_epi16  = _mm_mulhi_epi16(v1v1_epi16, _mm_set1_epi16(116<<3));    //10<<3*10<<3 = 10bit
						u1u1_epi16 = _mm_slli_epi32(u1u1_epi16, 3);
						u1u1_epi16 = _mm_mulhi_epi16(u1u1_epi16, _mm_set1_epi16(1043<<3));     //10<<3*10<<3 = 10bit
						u1u1_epi16 = _mm_adds_epi16(u1u1_epi16, tmp_epi16);
						u1u1_epi16 = _mm_adds_epi16(u1u1_epi16, _mm_set1_epi16(512));

						// limit to 10-bit rnge - 0 to 1023						
						u1u1_epi16 = _mm_adds_epi16(u1u1_epi16, limit_epi16);
						u1u1_epi16 = _mm_subs_epu16(u1u1_epi16, limit_epi16);
						
						u1uA_epi16 = _mm_and_si128(u1u1_epi16, _mm_set1_epi32(0xFFFF));  //00uu00uu00uu00uu
					}
					else
					{
						u1v1_epi16 = _mm_slli_epi16(u1v1_epi16, shift);
						u1uA_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF));  //00uu00uu00uu00uu
					}



					input_epu8 = _mm_load_si128(input_ptr++); //yuyvyuyvyuyvyuyv

					// Unpack the first eight uv pairs values
					u1v1_epi16 = _mm_and_si128(input_epu8, _mm_set1_epi16(0xFF00));
					u1v1_epi16 = _mm_srli_epi16(u1v1_epi16, 8);

					if(limit_yuv && shift == 2) //luma range and 709 fix for Canon 5D
					{
						if(conv_601_709)// 601  to 709 conversion
						{
							u1v1_epi16 = _mm_mullo_epi16(u1v1_epi16, _mm_set1_epi16(56));
							u1v1_epi16 = _mm_srai_epi16(u1v1_epi16, 1);
							u1v1_epi16 = _mm_adds_epi16(u1v1_epi16, _mm_set1_epi16(64<<3));

							u1v1_epi16 = _mm_subs_epi16(u1v1_epi16, _mm_set1_epi16(4096));

							u1u1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF));
							tmp_epi16  = _mm_slli_epi32(u1v1_epi16, 16);
							u1u1_epi16 = _mm_or_si128(u1u1_epi16, tmp_epi16); 

							v1v1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF0000));
							tmp_epi16  = _mm_srli_epi32(v1v1_epi16, 16);
							v1v1_epi16 = _mm_or_si128(v1v1_epi16, tmp_epi16); 

							// convert Chroma 601 to 709
							//u = (( 116*(v-512) + 1043*(u-512))>>10) + 512
							//v1v1_epi16 = _mm_slli_epi32(v1v1_epi16, 3);
							tmp_epi16  = _mm_mulhi_epi16(v1v1_epi16, _mm_set1_epi16(116<<3));    //10<<3*10<<3 = 10bit
							//u1u1_epi16 = _mm_slli_epi32(u1u1_epi16, 3);
							u1u1_epi16 = _mm_mulhi_epi16(u1u1_epi16, _mm_set1_epi16(1043<<3));     //10<<3*10<<3 = 10bit
							u1u1_epi16 = _mm_adds_epi16(u1u1_epi16, tmp_epi16);
							u1u1_epi16 = _mm_adds_epi16(u1u1_epi16, _mm_set1_epi16(512));

							// limit to 10-bit rnge - 0 to 1023						
							u1u1_epi16 = _mm_adds_epi16(u1u1_epi16, limit_epi16);
							u1u1_epi16 = _mm_subs_epu16(u1u1_epi16, limit_epi16);

							u1u1_epi16 = _mm_and_si128(u1u1_epi16, _mm_set1_epi32(0xFFFF));  //00uu00uu00uu00uu
						}
						else
						{
							u1v1_epi16 = _mm_mullo_epi16(u1v1_epi16, _mm_set1_epi16(56));
							u1v1_epi16 = _mm_srai_epi16(u1v1_epi16, 4);
							u1v1_epi16 = _mm_adds_epi16(u1v1_epi16, _mm_set1_epi16(64));
														
							u1u1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF));  //00uu00uu00uu00uu
						}
					}
					else if(conv_601_709 && shift == 2)//bump 8-bit 601 to 10-bit 709
					{	
						u1v1_epi16 = _mm_slli_epi16(u1v1_epi16, 2); //10-bit

						u1v1_epi16 = _mm_subs_epi16(u1v1_epi16, _mm_set1_epi16(512));

						u1u1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF));
						tmp_epi16  = _mm_slli_epi32(u1v1_epi16, 16);
						u1u1_epi16 = _mm_or_si128(u1u1_epi16, tmp_epi16); 

						v1v1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF0000));
						tmp_epi16  = _mm_srli_epi32(v1v1_epi16, 16);
						v1v1_epi16 = _mm_or_si128(v1v1_epi16, tmp_epi16); 

						// convert Chroma 601 to 709
						//u = (( 116*(v-512) + 1043*(u-512))>>10) + 512
						v1v1_epi16 = _mm_slli_epi32(v1v1_epi16, 3);
						tmp_epi16  = _mm_mulhi_epi16(v1v1_epi16, _mm_set1_epi16(116<<3));    //10<<3*10<<3 = 10bit
						u1u1_epi16 = _mm_slli_epi32(u1u1_epi16, 3);
						u1u1_epi16 = _mm_mulhi_epi16(u1u1_epi16, _mm_set1_epi16(1043<<3));     //10<<3*10<<3 = 10bit
						u1u1_epi16 = _mm_adds_epi16(u1u1_epi16, tmp_epi16);
						u1u1_epi16 = _mm_adds_epi16(u1u1_epi16, _mm_set1_epi16(512));

						// limit to 10-bit rnge - 0 to 1023						
						u1u1_epi16 = _mm_adds_epi16(u1u1_epi16, limit_epi16);
						u1u1_epi16 = _mm_subs_epu16(u1u1_epi16, limit_epi16);

						u1u1_epi16 = _mm_and_si128(u1u1_epi16, _mm_set1_epi32(0xFFFF));  //00uu00uu00uu00uu
					}
					else
					{
						u1v1_epi16 = _mm_slli_epi16(u1v1_epi16, shift);
						u1u1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF));  //00uu00uu00uu00uu
					}



					u1u1_epi16 = _mm_packs_epi32 (u1uA_epi16, u1u1_epi16);

					// Store the unpacked chroma values
					_mm_store_si128(output_ptr++, u1u1_epi16);
				}
			}
			else
			{
				__m128i v1vA_epi16;

				for (; column < post_column; column += column_step*2)
				{
					input_epu8 = _mm_load_si128(input_ptr++); //yuyvyuyvyuyvyuyv

					// Unpack the first eight uv pairs values
					u1v1_epi16 = _mm_and_si128(input_epu8, _mm_set1_epi16(0xFF00));
					u1v1_epi16 = _mm_srli_epi16(u1v1_epi16, 8);

					if(limit_yuv && shift == 2) //luma range and 709 fix for Canon 5D
					{
						if(conv_601_709)// 601  to 709 conversion
						{
							u1v1_epi16 = _mm_mullo_epi16(u1v1_epi16, _mm_set1_epi16(56));
							u1v1_epi16 = _mm_srai_epi16(u1v1_epi16, 1);
							u1v1_epi16 = _mm_adds_epi16(u1v1_epi16, _mm_set1_epi16(64<<3));

							u1v1_epi16 = _mm_subs_epi16(u1v1_epi16, _mm_set1_epi16(4096));

							u1u1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF));
							tmp_epi16  = _mm_slli_epi32(u1v1_epi16, 16);
							u1u1_epi16 = _mm_or_si128(u1u1_epi16, tmp_epi16); 

							v1v1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF0000));
							tmp_epi16  = _mm_srli_epi32(v1v1_epi16, 16);
							v1v1_epi16 = _mm_or_si128(v1v1_epi16, tmp_epi16); 

							// convert Chroma 601 to 709
							//v = ((1049*(v-512) +   76*(u-512))>>10) + 512;
							//u1u1_epi16 = _mm_slli_epi32(u1u1_epi16, 3);
							tmp_epi16  = _mm_mulhi_epi16(u1u1_epi16, _mm_set1_epi16(76<<3));    //10<<3*10<<3 = 10bit
							//v1v1_epi16 = _mm_slli_epi32(v1v1_epi16, 3);
							v1v1_epi16 = _mm_mulhi_epi16(v1v1_epi16, _mm_set1_epi16(1049<<3));     //10<<3*10<<3 = 10bit
							v1v1_epi16 = _mm_adds_epi16(v1v1_epi16, tmp_epi16);
							v1v1_epi16 = _mm_adds_epi16(v1v1_epi16, _mm_set1_epi16(512));

							// limit to 10-bit rnge - 0 to 1023						
							v1v1_epi16 = _mm_adds_epi16(v1v1_epi16, limit_epi16);
							v1v1_epi16 = _mm_subs_epu16(v1v1_epi16, limit_epi16);
							
							v1v1_epi16 = _mm_and_si128(v1v1_epi16, _mm_set1_epi32(0xFFFF0000));
							v1vA_epi16  = _mm_srli_epi32(v1v1_epi16, 16); //00vv00vv00vv00vv
						}
						else
						{
							u1v1_epi16 = _mm_mullo_epi16(u1v1_epi16, _mm_set1_epi16(56));
							u1v1_epi16 = _mm_srai_epi16(u1v1_epi16, 4);
							u1v1_epi16 = _mm_adds_epi16(u1v1_epi16, _mm_set1_epi16(64));
							
							v1v1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF0000));
							v1vA_epi16  = _mm_srli_epi32(v1v1_epi16, 16); //00vv00vv00vv00vv
						}
					}
					else if(conv_601_709 && shift == 2)//bump 8-bit 601 to 10-bit 709
					{	
						u1v1_epi16 = _mm_slli_epi16(u1v1_epi16, 2); //10-bit

						u1v1_epi16 = _mm_subs_epi16(u1v1_epi16, _mm_set1_epi16(512));

						u1u1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF));
						tmp_epi16  = _mm_slli_epi32(u1v1_epi16, 16);
						u1u1_epi16 = _mm_or_si128(u1u1_epi16, tmp_epi16); 

						v1v1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF0000));
						tmp_epi16  = _mm_srli_epi32(v1v1_epi16, 16);
						v1v1_epi16 = _mm_or_si128(v1v1_epi16, tmp_epi16); 

						// convert Chroma 601 to 709
						//v = ((1049*(v-512) +   76*(u-512))>>10) + 512;
						u1u1_epi16 = _mm_slli_epi32(u1u1_epi16, 3);
						tmp_epi16  = _mm_mulhi_epi16(u1u1_epi16, _mm_set1_epi16(76<<3));    //10<<3*10<<3 = 10bit
						v1v1_epi16 = _mm_slli_epi32(v1v1_epi16, 3);
						v1v1_epi16 = _mm_mulhi_epi16(v1v1_epi16, _mm_set1_epi16(1049<<3));     //10<<3*10<<3 = 10bit
						v1v1_epi16 = _mm_adds_epi16(v1v1_epi16, tmp_epi16);
						v1v1_epi16 = _mm_adds_epi16(v1v1_epi16, _mm_set1_epi16(512));

						// limit to 10-bit rnge - 0 to 1023						
						v1v1_epi16 = _mm_adds_epi16(v1v1_epi16, limit_epi16);
						v1v1_epi16 = _mm_subs_epu16(v1v1_epi16, limit_epi16);
						
						v1v1_epi16 = _mm_and_si128(v1v1_epi16, _mm_set1_epi32(0xFFFF0000));
						v1vA_epi16  = _mm_srli_epi32(v1v1_epi16, 16); //00vv00vv00vv00vv
					}
					else
					{
						u1v1_epi16 = _mm_slli_epi16(u1v1_epi16, shift);

						v1v1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF0000));
						v1vA_epi16  = _mm_srli_epi32(v1v1_epi16, 16); //00vv00vv00vv00vv
					}




					input_epu8 = _mm_load_si128(input_ptr++); //yuyvyuyvyuyvyuyv

					// Unpack the first eight uv pairs values
					u1v1_epi16 = _mm_and_si128(input_epu8, _mm_set1_epi16(0xFF00));
					u1v1_epi16 = _mm_srli_epi16(u1v1_epi16, 8);

					if(limit_yuv && shift == 2) //luma range and 709 fix for Canon 5D
					{
						if(conv_601_709)
						{
							u1v1_epi16 = _mm_mullo_epi16(u1v1_epi16, _mm_set1_epi16(56));
							u1v1_epi16 = _mm_srai_epi16(u1v1_epi16, 1);
							u1v1_epi16 = _mm_adds_epi16(u1v1_epi16, _mm_set1_epi16(64<<3));

							u1v1_epi16 = _mm_subs_epi16(u1v1_epi16, _mm_set1_epi16(4096));

							u1u1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF));
							tmp_epi16  = _mm_slli_epi32(u1v1_epi16, 16);
							u1u1_epi16 = _mm_or_si128(u1u1_epi16, tmp_epi16); 

							v1v1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF0000));
							tmp_epi16  = _mm_srli_epi32(v1v1_epi16, 16);
							v1v1_epi16 = _mm_or_si128(v1v1_epi16, tmp_epi16); 

							// convert Chroma 601 to 709
							//v = ((1049*(v-512) +   76*(u-512))>>10) + 512;
							//u1u1_epi16 = _mm_slli_epi32(u1u1_epi16, 3);
							tmp_epi16  = _mm_mulhi_epi16(u1u1_epi16, _mm_set1_epi16(76<<3));    //10<<3*10<<3 = 10bit
							//v1v1_epi16 = _mm_slli_epi32(v1v1_epi16, 3);
							v1v1_epi16 = _mm_mulhi_epi16(v1v1_epi16, _mm_set1_epi16(1049<<3));     //10<<3*10<<3 = 10bit
							v1v1_epi16 = _mm_adds_epi16(v1v1_epi16, tmp_epi16);
							v1v1_epi16 = _mm_adds_epi16(v1v1_epi16, _mm_set1_epi16(512));

							// limit to 10-bit rnge - 0 to 1023						
							v1v1_epi16 = _mm_adds_epi16(v1v1_epi16, limit_epi16);
							v1v1_epi16 = _mm_subs_epu16(v1v1_epi16, limit_epi16);

							v1v1_epi16 = _mm_and_si128(v1v1_epi16, _mm_set1_epi32(0xFFFF0000));
							v1v1_epi16  = _mm_srli_epi32(v1v1_epi16, 16); //00vv00vv00vv00vv
						}
						else
						{
							u1v1_epi16 = _mm_mullo_epi16(u1v1_epi16, _mm_set1_epi16(56));
							u1v1_epi16 = _mm_srai_epi16(u1v1_epi16, 4);
							u1v1_epi16 = _mm_adds_epi16(u1v1_epi16, _mm_set1_epi16(64));
							
							v1v1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF0000));
							v1v1_epi16  = _mm_srli_epi32(v1v1_epi16, 16); //00vv00vv00vv00vv
						}
					}					
					else if(conv_601_709 && shift == 2)//bump 8-bit 601 to 10-bit 709
					{	
						u1v1_epi16 = _mm_slli_epi16(u1v1_epi16, 2); // 10-bit

						u1v1_epi16 = _mm_subs_epi16(u1v1_epi16, _mm_set1_epi16(512));

						u1u1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF));
						tmp_epi16  = _mm_slli_epi32(u1v1_epi16, 16);
						u1u1_epi16 = _mm_or_si128(u1u1_epi16, tmp_epi16); 

						v1v1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF0000));
						tmp_epi16  = _mm_srli_epi32(v1v1_epi16, 16);
						v1v1_epi16 = _mm_or_si128(v1v1_epi16, tmp_epi16); 

						// convert Chroma 601 to 709
						//v = ((1049*(v-512) +   76*(u-512))>>10) + 512;
						u1u1_epi16 = _mm_slli_epi32(u1u1_epi16, 3);
						tmp_epi16  = _mm_mulhi_epi16(u1u1_epi16, _mm_set1_epi16(76<<3));    //10<<3*10<<3 = 10bit
						v1v1_epi16 = _mm_slli_epi32(v1v1_epi16, 3);
						v1v1_epi16 = _mm_mulhi_epi16(v1v1_epi16, _mm_set1_epi16(1049<<3));     //10<<3*10<<3 = 10bit
						v1v1_epi16 = _mm_adds_epi16(v1v1_epi16, tmp_epi16);
						v1v1_epi16 = _mm_adds_epi16(v1v1_epi16, _mm_set1_epi16(512));

						// limit to 10-bit rnge - 0 to 1023						
						v1v1_epi16 = _mm_adds_epi16(v1v1_epi16, limit_epi16);
						v1v1_epi16 = _mm_subs_epu16(v1v1_epi16, limit_epi16);

						v1v1_epi16 = _mm_and_si128(v1v1_epi16, _mm_set1_epi32(0xFFFF0000));
						v1v1_epi16  = _mm_srli_epi32(v1v1_epi16, 16); //00vv00vv00vv00vv
					}
					else
					{
						u1v1_epi16 = _mm_slli_epi16(u1v1_epi16, shift);
						
						v1v1_epi16 = _mm_and_si128(u1v1_epi16, _mm_set1_epi32(0xFFFF0000));
						v1v1_epi16  = _mm_srli_epi32(v1v1_epi16, 16); //00vv00vv00vv00vv
					}



					v1v1_epi16 = _mm_packs_epi32 (v1vA_epi16, v1v1_epi16);
					// Store the unpacked chroma values
					_mm_store_si128(output_ptr++, v1v1_epi16);
				}
			}

			// Should have exited the loop at the post processing column
			assert(column == post_column);
		}


		// Process the rest of the pixels in the pair of rows
		if(channel == 0)
		{
			for (; column < length; column += 4)
			{
				int y1 = input[column + 0];
				int u  = input[column + 1];
				int y2 = input[column + 2];
				int v  = input[column + 3];

				if(limit_yuv && shift == 2)
				{
					y1 *= 55;
					u  *= 56;
					y2 *= 55;
					v  *= 56;
					//y1 += rand() & 0x7f; y1 -= 0x3f; if(y1 < 0) y1 = 0;  -- idea for adding noise to smooth out shadows -- didn't work that well.
					//y2 += rand() & 0x7f; y2 -= 0x3f; if(y2 < 0) y2 = 0;
					y1 >>= 4;
					u  >>= 4;
					y2 >>= 4;
					v  >>= 4;
					y1 += 64;
					u  += 64;
					y2 += 64;
					v  += 64;		
					
					if(conv_601_709)
					{
						y1 = (1024*y1 - 212*(v-512) - 118*(u-512))>>10;
						y2 = (1024*y2 - 212*(v-512) - 118*(u-512))>>10;		
					}
				}
				else if(conv_601_709 && shift == 2)
				{
					y1 = (1024*y1 - 212*(v-128) - 118*(u-128))>>8;
					y2 = (1024*y2 - 212*(v-128) - 118*(u-128))>>8;		
				}
				else
				{
					y1 <<= shift;
					y2 <<= shift;
				}

				output[column/2 + 0] = y1;
				output[column/2 + 1] = y2;
			}
		}
		else if (channel == 1) //V
		{
			for (; column < length; column += 4)
			{				
				int u  = input[column + 1];
				int v  = input[column + 3];

				if(limit_yuv && shift == 2)
				{
					u  *= 56;
					v  *= 56;
					u  >>= 4;
					v  >>= 4;
					u  += 64;
					v  += 64;

					if(conv_601_709)
					{
						v = ((1049*(v-512) +   76*(u-512))>>10) + 512;
					}
				}
				else if(conv_601_709 && shift == 2)
				{
					v = ((1049*(v-128) +   76*(u-128))>>8) + 512;
				}
				else
				{
					v  <<= shift;
				}

				output[column/4] = v;
			}
		}
		else //U
		{
			for (; column < length; column += 4)
			{
				int u  = input[column + 1];
				int v  = input[column + 3];

				if(limit_yuv && shift == 2)
				{
					u  *= 56;
					v  *= 56;
					u  >>= 4;
					v  >>= 4;
					u  += 64;
					v  += 64;

					if(conv_601_709)
					{
						u = (( 116*(v-512) + 1043*(u-512))>>10) + 512;
					}
				}
				else if(conv_601_709 && shift == 2)
				{
					u = (( 116*(v-128) + 1043*(u-128))>>8) + 512;
				}
				else
				{
					u  <<= shift;
				}	
				
				output[column/4] = u;
			}
		}
	}

	else // UYVY
	{


		// Process the rest of the pixels in the pair of rows
		if(channel == 0)
		{
			for (; column < length; column += 4)
			{
				int y1 = input[column + 1];
				int u  = input[column + 0];
				int y2 = input[column + 3];
				int v  = input[column + 2];

				if(limit_yuv && shift == 2)
				{
					y1 *= 55;
					u  *= 56;
					y2 *= 55;
					v  *= 56;
					//y1 += rand() & 0x7f; y1 -= 0x3f; if(y1 < 0) y1 = 0;  -- idea for adding noise to smooth out shadows -- didn't work that well.
					//y2 += rand() & 0x7f; y2 -= 0x3f; if(y2 < 0) y2 = 0;
					y1 >>= 4;
					u  >>= 4;
					y2 >>= 4;
					v  >>= 4;
					y1 += 64;
					u  += 64;
					y2 += 64;
					v  += 64;		
					
					if(conv_601_709)
					{
						y1 = (1024*y1 - 212*(v-512) - 118*(u-512))>>10;
						y2 = (1024*y2 - 212*(v-512) - 118*(u-512))>>10;		
					}
				}
				else if(conv_601_709 && shift == 2)
				{
					y1 = (1024*y1 - 212*(v-128) - 118*(u-128))>>8;
					y2 = (1024*y2 - 212*(v-128) - 118*(u-128))>>8;		
				}
				else
				{
					y1 <<= shift;
					y2 <<= shift;
				}

				output[column/2 + 0] = y1;
				output[column/2 + 1] = y2;
			}
		}
		else if (channel == 1) //V
		{
			for (; column < length; column += 4)
			{				
				int u  = input[column + 0];
				int v  = input[column + 2];

				if(limit_yuv && shift == 2)
				{
					u  *= 56;
					v  *= 56;
					u  >>= 4;
					v  >>= 4;
					u  += 64;
					v  += 64;

					if(conv_601_709)
					{
						v = ((1049*(v-512) +   76*(u-512))>>10) + 512;
					}
				}
				else if(conv_601_709 && shift == 2)
				{
					v = ((1049*(v-128) +   76*(u-128))>>8) + 512;
				}
				else
				{
					v  <<= shift;
				}

				output[column/4] = v;
			}
		}
		else //U
		{
			for (; column < length; column += 4)
			{
				int u  = input[column + 0];
				int v  = input[column + 2];

				if(limit_yuv && shift == 2)
				{
					u  *= 56;
					v  *= 56;
					u  >>= 4;
					v  >>= 4;
					u  += 64;
					v  += 64;

					if(conv_601_709)
					{
						u = (( 116*(v-512) + 1043*(u-512))>>10) + 512;
					}
				}
				else if(conv_601_709 && shift == 2)
				{
					u = (( 116*(v-128) + 1043*(u-128))>>8) + 512;
				}
				else
				{
					u  <<= shift;
				}	
				
				output[column/4] = u;
			}
		}
	}
}


/* ---- UnpackYUVRow16s_sse2 ---- */
void UnpackYUVRow16s_sse2(uint8_t *input, int width, PIXEL *output[3])
{
	// The chroma values are swapped during unpacking
	PIXEL *y_output = output[0];
	PIXEL *u_output = output[1];
	PIXEL *v_output = output[2];


	__m128i *input_ptr = (__m128i *)input;
	//__m128i *input_ptr = (__m128i *)test_input;

	__m128i *y_ptr = (__m128i *)y_output;
	__m128i *u_ptr = (__m128i *)u_output;
	__m128i *v_ptr = (__m128i *)v_output;

	__m128i input1_epu8;
	__m128i input2_epu8;
	__m128i input3_epu8;
	__m128i input4_epu8;


	// Compute the length of the row (in bytes) from the row width (in pixels)
	int length = 2 * width;
	//int length = sizeof(test_input);

	// Process 64 bytes to get 32 bytes of luma and 32 bytes of chroma per loop iteration
	int column_step = 64;
	int post_column = length - (length % column_step);

	int column = 0;


	//__m128i input1_epi16;
	//__m128i input2_epi16;
	//__m128i input3_epi16;
	//__m128i input4_epi16;

	__m128i y1_epi16;
	__m128i y2_epi16;

	__m128i u1_epi16;
	__m128i u2_epi16;
	__m128i u3_epi16;
	__m128i u4_epi16;

	__m128i v1_epi16;
	__m128i v2_epi16;
	__m128i v3_epi16;
	__m128i v4_epi16;

	//__m128i output_epu8;

	// Preload the first set of packed pixels
	input1_epu8 = _mm_load_si128(input_ptr++);

	for (; column < post_column - column_step; column += column_step)
	{
		// Preload the second set of packed pixels
		input2_epu8 = _mm_load_si128(input_ptr++);

		// Unpack the first four luma values
		y1_epi16 = _mm_and_si128(input1_epu8, _mm_set1_epi16(0x00FF));

		// Unpack the first two u chroma values
		u1_epi16 = _mm_srli_epi32(input1_epu8, 24);

		// Unpack the first two v chroma values
		v1_epi16 = _mm_slli_epi32(input1_epu8, 16);
		v1_epi16 = _mm_srli_epi32(v1_epi16, 24);

		// Preload the next set of packed pixels
		input3_epu8 = _mm_load_si128(input_ptr++);

		// Unpack the second four luma values
		y2_epi16 = _mm_and_si128(input2_epu8, _mm_set1_epi16(0x00FF));

		// Pack and store eight bytes of luma
		//output_pu8 = _mm_packs_epu16(y1_epi16, y2_epi16);

		// Store the luma values
		_mm_store_si128(y_ptr++, y1_epi16);
		_mm_store_si128(y_ptr++, y2_epi16);

		// Unpack the second two u chroma values
		u2_epi16 = _mm_srli_epi32(input2_epu8, 24);

		// Unpack the second two v chroma values
		v2_epi16 = _mm_slli_epi32(input2_epu8, 16);
		v2_epi16 = _mm_srli_epi32(v2_epi16, 24);

		// Combine the first and second sets of u chroma values
		u1_epi16 = _mm_packs_epi32(u1_epi16, u2_epi16);

		// Combine the first and second sets of v chroma values
		v1_epi16 = _mm_packs_epi32(v1_epi16, v2_epi16);

		// Preload the next set of packed pixels
		input4_epu8 = _mm_load_si128(input_ptr++);

		// Unpack the third four luma values
		y1_epi16 = _mm_and_si128(input3_epu8, _mm_set1_epi16(0x00FF));

		// Unpack the third two u chroma values
		u3_epi16 = _mm_srli_epi32(input3_epu8, 24);

		// Unpack the third two v chroma values
		v3_epi16 = _mm_slli_epi32(input3_epu8, 16);
		v3_epi16 = _mm_srli_epi32(v3_epi16, 24);

		// Preload the next set of packed pixels
		input1_epu8 = *(input_ptr++);

		// Unpack the fourth four luma values
		y2_epi16 = _mm_and_si128(input4_epu8, _mm_set1_epi16(0x00FF));

		// Pack and store eight bytes of luma
		//output_pu8 = _mm_packs_epu16(y1_epi16, y2_epi16);
		//*(y_ptr++) = output_epu8;

		// Store the luma values
		_mm_store_si128(y_ptr++, y1_epi16);
		_mm_store_si128(y_ptr++, y2_epi16);

		// Unpack the fourth two u chroma values
		u4_epi16 = _mm_srli_epi32(input4_epu8, 24);

		// Unpack the fourth two v chroma values
		v4_epi16 = _mm_slli_epi32(input4_epu8, 16);
		v4_epi16 = _mm_srli_epi32(v4_epi16, 24);

		// Combine the third and fourth sets of u chroma values
		u3_epi16 = _mm_packs_epi32(u3_epi16, u4_epi16);

		// Pack and store eight bytes of u chroma
		//output_epu8 = _mm_packs_epu16(u1_epi16, u3_epi16);
		//*(u_ptr++) = output_epu8;
		//_mm_stream_pi(u_eptr++, output_epu8);

		// Store the chroma values
		_mm_store_si128(u_ptr++, u1_epi16);
		_mm_store_si128(u_ptr++, u3_epi16);

		// Combine the third and fourth sets of v chroma values
		v3_epi16 = _mm_packs_epi32(v3_epi16, v4_epi16);

		// Pack and store eight bytes of v chroma
		//output_epu8 = _mm_packs_epu16(v1_epi16, v3_epi16);
		//*(v_ptr++) = output_epu8;
		//_mm_stream_pi(v_eptr++, output_epu8);

		// Store the chroma values
		_mm_store_si128(v_ptr++, v1_epi16);
		_mm_store_si128(v_ptr++, v3_epi16);
	}

	// Process the last group of columns without preloading the last set
	column += column_step;
	input2_epu8 = *(input_ptr++);

	// Unpack the first four luma values
	y1_epi16 = _mm_and_si128(input1_epu8, _mm_set1_epi16(0x00FF));

	// Unpack the first two u chroma values
	u1_epi16 = _mm_srli_epi32(input1_epu8, 24);

	// Unpack the first two v chroma values
	v1_epi16 = _mm_slli_epi32(input1_epu8, 16);
	v1_epi16 = _mm_srli_epi32(v1_epi16, 24);

	// Preload the next set of packed pixels
	input3_epu8 = *(input_ptr++);

	// Unpack the second four luma values
	y2_epi16 = _mm_and_si128(input2_epu8, _mm_set1_epi16(0x00FF));

	// Pack and store eight bytes of luma
	//output_epu8 = _mm_packs_epu16(y1_epi16, y2_epi16);
	//*(y_ptr++) = output_epu8;

	// Store the luma values
	*(y_ptr++) = y1_epi16;
	*(y_ptr++) = y2_epi16;

	// Unpack the second two u chroma values
	u2_epi16 = _mm_srli_epi32(input2_epu8, 24);

	// Unpack the second two v chroma values
	v2_epi16 = _mm_slli_epi32(input2_epu8, 16);
	v2_epi16 = _mm_srli_epi32(v2_epi16, 24);

	// Combine the first and second sets of u chroma values
	u1_epi16 = _mm_packs_epi32(u1_epi16, u2_epi16);

	// Combine the first and second sets of v chroma values
	v1_epi16 = _mm_packs_epi32(v1_epi16, v2_epi16);

	// Preload the next set of packed pixels
	input4_epu8 = *(input_ptr++);

	// Unpack the third four luma values
	y1_epi16 = _mm_and_si128(input3_epu8, _mm_set1_epi16(0x00FF));

	// Unpack the third two u chroma values
	u3_epi16 = _mm_srli_epi32(input3_epu8, 24);

	// Unpack the third two v chroma values
	v3_epi16 = _mm_slli_epi32(input3_epu8, 16);
	v3_epi16 = _mm_srli_epi32(v3_epi16, 24);

	// Unpack the fourth four luma values
	y1_epi16 = _mm_and_si128(input4_epu8, _mm_set1_epi16(0x00FF));

	// Pack and store eight bytes of luma
	//output_epu8 = _mm_packs_epu16(y1_epi16, y2_epi16);
	//*(y_ptr++) = output_epu8;

	// Store the luma values
	*(y_ptr++) = y1_epi16;
	*(y_ptr++) = y2_epi16;

	// Unpack the fourth two u chroma values
	u4_epi16 = _mm_srli_epi32(input4_epu8, 24);

	// Unpack the fourth two v chroma values
	v4_epi16 = _mm_slli_epi32(input4_epu8, 16);
	v4_epi16 = _mm_srli_epi32(v4_epi16, 24);

	// Combine the third and fourth sets of u chroma values
	u3_epi16 = _mm_packs_epi32(u3_epi16, u4_epi16);

	// Pack and store eight bytes of u chroma
	//output_epu8 = _mm_packs_epu16(u1_epi16, u3_epi16);
	//*(u_ptr++) = output_epu8;
	//_mm_stream_pi(u_eptr++, output_epu8);

	// Store the chroma values
	*(u_ptr++) = u1_epi16;
	*(u_ptr++) = u3_epi16;

	// Combine the third and fourth sets of v chroma values
	v3_epi16 = _mm_packs_epi32(v3_epi16, v4_epi16);

	// Pack and store eight bytes of v chroma
	//output_epu8 = _mm_packs_epu16(v1_epi16, v3_epi16);
	//*(v_eptr++) = output_pu8;
	//_mm_stream_pi(v_eptr++, output_epu8);

	// Store the chroma values
	*(v_ptr++) = v1_epi16;
	*(v_ptr++) = v3_epi16;

	// Should have exited the loop at the post processing column
	assert(column == post_column);


	// Process the rest of the pixels in the row
	for (; column < length; column += 4)
	{
		y_output[column/2 + 0] = input[column + 0];
		y_output[column/2 + 1] = input[column + 2];

		u_output[column/4] = input[column + 3];
		v_output[column/4] = input[column + 1];
	}
}


/* ---- ConvertPlanarRGB16uToPackedB64A_sse2 ---- */
void ConvertPlanarRGB16uToPackedB64A_sse2(PIXEL *planar_output[], int planar_pitch[], ROI strip,
									 uint8_t *output, int output_pitch, int frame_width)
{
	int width = strip.width;
	int height = strip.height;
	uint8_t *r_row_ptr = (uint8_t *)planar_output[1];
	uint8_t *g_row_ptr = (uint8_t *)planar_output[0];
	uint8_t *b_row_ptr = (uint8_t *)planar_output[2];
	uint8_t *output_row_ptr = output;
	int row;

	const int alpha = USHRT_MAX;

	// Must have an even number of output pixels
	//assert((width % 2) == 0);

	for (row = 0; row < height; row++)
	{
		int column = 0;


		int column_step = 8;
		int post_column = width - (width % column_step);

		__m128i *r_ptr = (__m128i *)r_row_ptr;
		__m128i *g_ptr = (__m128i *)g_row_ptr;
		__m128i *b_ptr = (__m128i *)b_row_ptr;
		__m128i *argb_ptr = (__m128i *)output_row_ptr;

		__m128i a_epi16 = _mm_set1_epi16(alpha);

		for (; column < post_column; column += column_step)
		{
			__m128i ar_epi16;
			__m128i gb_epi16;
			__m128i argb_epi16;

			// Load eight of each RGB component
			__m128i r_epi16 = _mm_load_si128(r_ptr++);
			__m128i g_epi16 = _mm_load_si128(g_ptr++);
			__m128i b_epi16 = _mm_load_si128(b_ptr++);

			// Shift the RGB components to 16 bits
			//r_epi16 = _mm_slli_epi16(r_epi16, 4);
			//g_epi16 = _mm_slli_epi16(g_epi16, 4);
			//b_epi16 = _mm_slli_epi16(b_epi16, 4);

			// Interleave the first four alpha and red values
			ar_epi16 = _mm_unpacklo_epi16(a_epi16, r_epi16);

			// Interleave the first four green and blue values
			gb_epi16 = _mm_unpacklo_epi16(g_epi16, b_epi16);

			// Interleave and store the first pair of ARGB tuples
			argb_epi16 = _mm_unpacklo_epi32(ar_epi16, gb_epi16);
			*(argb_ptr++) = argb_epi16;

			// Interleave and store the second pair of ARGB tuples
			argb_epi16 = _mm_unpackhi_epi32(ar_epi16, gb_epi16);
			*(argb_ptr++) = argb_epi16;

			// Interleave the second four alpha and red values
			ar_epi16 = _mm_unpackhi_epi16(a_epi16, r_epi16);

			// Interleave the second four green and blue values
			gb_epi16 = _mm_unpackhi_epi16(g_epi16, b_epi16);

			// Interleave and store the third pair of ARGB tuples
			argb_epi16 = _mm_unpacklo_epi32(ar_epi16, gb_epi16);
			*(argb_ptr++) = argb_epi16;

			// Interleave and store the fourth pair of ARGB tuples
			argb_epi16 = _mm_unpackhi_epi32(ar_epi16, gb_epi16);
			*(argb_ptr++) = argb_epi16;
		}

		// Should have exited the loop at the post processing column
		assert(column == post_column);

		// Process the rest of the row
		for (; column < width; column++)
		{
			int r = r_row_ptr[column];
			int g = g_row_ptr[column];
			int b = b_row_ptr[column];

			output_row_ptr[4 * column + 0] = alpha;
			output_row_ptr[4 * column + 1] = r;
			output_row_ptr[4 * column + 2] = g;
			output_row_ptr[4 * column + 3] = b;
		}

		// Fill the rest of the frame with black
		for (; column < frame_width; column++)
		{
			output_row_ptr[4 * column + 0] = 0;		//alpha;
			output_row_ptr[4 * column + 1] = 0;
			output_row_ptr[4 * column + 2] = 0;
			output_row_ptr[4 * column + 3] = 0;
		}

		// Advance the input and output row pointers
		r_row_ptr += planar_pitch[0];
		g_row_ptr += planar_pitch[1];
		b_row_ptr += planar_pitch[2];
		output_row_ptr += output_pitch;
	}
}


/* ---- ConvertPlanarRGB16uToPackedRGB32_sse2 ---- */
void ConvertPlanarRGB16uToPackedRGB32_sse2(PIXEL *planar_output[], int planar_pitch[], ROI strip,
									  uint8_t *output, int output_pitch, int frame_width,
									  int shift, int num_channels)
{
	int width = strip.width;
	int height = strip.height;
	PIXEL16U *r_row_ptr = (PIXEL16U *)planar_output[1];
	PIXEL16U *g_row_ptr = (PIXEL16U *)planar_output[0];
	PIXEL16U *b_row_ptr = (PIXEL16U *)planar_output[2];
	PIXEL16U *a_row_ptr = (PIXEL16U *)planar_output[3];
	uint8_t *output_row_ptr = output;
	int row;

	const int alpha = UCHAR_MAX;
	const int mask = (1<<(shift-1))-1; //DAN20090601

	//alpha_Companded likely doesn't set as the is not does to go through Convert4444LinesToOutput

	for (row = 0; row < height; row++)
	{
		int column = 0;


		int column_step = 8,pos=0;
		int post_column = width - (width % column_step);

		__m128i *r_ptr = (__m128i *)r_row_ptr;
		__m128i *g_ptr = (__m128i *)g_row_ptr;
		__m128i *b_ptr = (__m128i *)b_row_ptr;
		__m128i *a_ptr = (__m128i *)a_row_ptr;
		__m128i *bgra_ptr = (__m128i *)output_row_ptr;

		__m128i a_epi16 = _mm_set1_epi16(alpha);
		__m128i rounding1 = _mm_set1_epi16(0);
		__m128i rounding2 = _mm_set1_epi16(0);
		__m128i overflowprotect_epi16 = _mm_set1_epi16(0x7fff-0x3fff);
		__m128i limiterRGB = _mm_set1_epi16(0x7fff - 0x0fff);

		if(shift >= 2)
		{
			rounding1 = _mm_insert_epi16(rounding1, rand()&mask, 0);
			rounding1 = _mm_insert_epi16(rounding1, rand()&mask, 1);
			rounding1 = _mm_insert_epi16(rounding1, rand()&mask, 2);
			rounding1 = _mm_insert_epi16(rounding1, rand()&mask, 3);
			rounding1 = _mm_insert_epi16(rounding1, rand()&mask, 4);
			rounding1 = _mm_insert_epi16(rounding1, rand()&mask, 5);
			rounding1 = _mm_insert_epi16(rounding1, rand()&mask, 6);
			rounding1 = _mm_insert_epi16(rounding1, rand()&mask, 7);

			rounding2 = _mm_insert_epi16(rounding2, rand()&mask, 0);
			rounding2 = _mm_insert_epi16(rounding2, rand()&mask, 1);
			rounding2 = _mm_insert_epi16(rounding2, rand()&mask, 2);
			rounding2 = _mm_insert_epi16(rounding2, rand()&mask, 3);
			rounding2 = _mm_insert_epi16(rounding2, rand()&mask, 4);
			rounding2 = _mm_insert_epi16(rounding2, rand()&mask, 5);
			rounding2 = _mm_insert_epi16(rounding2, rand()&mask, 6);
			rounding2 = _mm_insert_epi16(rounding2, rand()&mask, 7);

			rounding1 = _mm_adds_epi16(rounding1, _mm_set1_epi16(10*mask/32)); //DAN20090601
			rounding2 = _mm_adds_epi16(rounding2, _mm_set1_epi16(10*mask/32));
		}

		for (; column < post_column; column += column_step,pos++)
		{
			// Load eight of each RGB component
			__m128i r_epi16 = _mm_load_si128(r_ptr++);
			__m128i g_epi16 = _mm_load_si128(g_ptr++);
			__m128i b_epi16 = _mm_load_si128(b_ptr++);
			__m128i bg_epi16;
			__m128i ra_epi16;
			__m128i bgra1_epi16;
			__m128i bgra2_epi16;
			__m128i bgra_epi8;

			if(shift < 8) // input data may be signed
			{
				if(pos & 1)
				{
					r_epi16 = _mm_adds_epi16(r_epi16, rounding1);
					g_epi16 = _mm_adds_epi16(g_epi16, rounding1);
					b_epi16 = _mm_adds_epi16(b_epi16, rounding1);
				}
				else
				{
					r_epi16 = _mm_adds_epi16(r_epi16, rounding2);
					g_epi16 = _mm_adds_epi16(g_epi16, rounding2);
					b_epi16 = _mm_adds_epi16(b_epi16, rounding2);
				}


				r_epi16 = _mm_adds_epi16(r_epi16, overflowprotect_epi16);
				r_epi16 = _mm_subs_epu16(r_epi16, overflowprotect_epi16);
				g_epi16 = _mm_adds_epi16(g_epi16, overflowprotect_epi16);
				g_epi16 = _mm_subs_epu16(g_epi16, overflowprotect_epi16);
				b_epi16 = _mm_adds_epi16(b_epi16, overflowprotect_epi16);
				b_epi16 = _mm_subs_epu16(b_epi16, overflowprotect_epi16);
			}
			else
			{
				if(pos & 1)
				{
					r_epi16 = _mm_adds_epu16(r_epi16, rounding1);
					g_epi16 = _mm_adds_epu16(g_epi16, rounding1);
					b_epi16 = _mm_adds_epu16(b_epi16, rounding1);
				}
				else
				{
					r_epi16 = _mm_adds_epu16(r_epi16, rounding2);
					g_epi16 = _mm_adds_epu16(g_epi16, rounding2);
					b_epi16 = _mm_adds_epu16(b_epi16, rounding2);
				}
			}

			// Shift the RGB components to 8 bits of precision
			r_epi16 = _mm_srli_epi16(r_epi16, shift);
			g_epi16 = _mm_srli_epi16(g_epi16, shift);
			b_epi16 = _mm_srli_epi16(b_epi16, shift);

			if(num_channels == 4)
			{
				a_epi16 = _mm_load_si128(a_ptr++);

				if(shift < 8) // input data may be signed
				{
					a_epi16 = _mm_adds_epi16(a_epi16, overflowprotect_epi16);
					a_epi16 = _mm_subs_epu16(a_epi16, overflowprotect_epi16);
				}

				a_epi16 = _mm_srli_epi16(a_epi16, shift); //8-bit

				// Remove the alpha encoding curve. // 12-bit precision
				a_epi16 = _mm_slli_epi16(a_epi16, 4); // 12-bit
				a_epi16 = _mm_subs_epu16(a_epi16, _mm_set1_epi16(alphacompandDCoffset)); //12-bit  -16
				a_epi16 = _mm_slli_epi16(a_epi16, 3);  //15-bit
				a_epi16 = _mm_mulhi_epi16(a_epi16, _mm_set1_epi16(alphacompandGain));

				a_epi16 = _mm_adds_epi16(a_epi16, limiterRGB); //12-bit limit
				a_epi16 = _mm_subs_epu16(a_epi16, limiterRGB);
				
				a_epi16 = _mm_srli_epi16(a_epi16, 4); // 8-bit
			}
			else
			{
				a_epi16 = _mm_set1_epi16(0xff);
			}

#if (0 && DEBUG)
			r_epi16 = _mm_set_epi16(0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8);
			g_epi16 = _mm_set_epi16(0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8);
			b_epi16 = _mm_set_epi16(0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8);
#endif
			// Interleave the first four blue and green values
			bg_epi16 = _mm_unpacklo_epi16(b_epi16, g_epi16);

			// Interleave the first four red and alpha values
			ra_epi16 = _mm_unpacklo_epi16(r_epi16, a_epi16);

			// Interleave the first pair of BGRA tuples
			bgra1_epi16 = _mm_unpacklo_epi32(bg_epi16, ra_epi16);

			// Interleave the second pair of BGRA tuples
			bgra2_epi16 = _mm_unpackhi_epi32(bg_epi16, ra_epi16);

			// Pack the BGRA values in 8 bits
			bgra_epi8 = _mm_packus_epi16(bgra1_epi16, bgra2_epi16);

			// Store the first four BGRA tuples
			if((uintptr_t)bgra_ptr & 15)
				_mm_storeu_si128(bgra_ptr++, bgra_epi8);
			else
				_mm_store_si128(bgra_ptr++, bgra_epi8);

			// Interleave the second four blue and green values
			bg_epi16 = _mm_unpackhi_epi16(b_epi16, g_epi16);

			// Interleave the second four red and alpha values
			ra_epi16 = _mm_unpackhi_epi16(r_epi16, a_epi16);

			// Interleave the third pair of BGRA tuples
			bgra1_epi16 = _mm_unpacklo_epi32(bg_epi16, ra_epi16);

			// Interleave the fourth pair of BGRA tuples
			bgra2_epi16 = _mm_unpackhi_epi32(bg_epi16, ra_epi16);

			// Pack the BGRA values in 8 bits
			bgra_epi8 = _mm_packus_epi16(bgra1_epi16, bgra2_epi16);

			// Store the second four BGRA tuples
			if((uintptr_t)bgra_ptr & 15)
				_mm_storeu_si128(bgra_ptr++, bgra_epi8);
			else
				_mm_store_si128(bgra_ptr++, bgra_epi8);
		}

		// Should have exited the loop at the post processing column
		assert(column == post_column);

		//TODO: Finish this post processing code

		// Process the rest of the row
		if(shift < 8) // signed input data from lowpass decode
		{
			PIXEL *rs_row_ptr = (PIXEL *)r_row_ptr;
			PIXEL *gs_row_ptr = (PIXEL *)g_row_ptr;
			PIXEL *bs_row_ptr = (PIXEL *)b_row_ptr;
			PIXEL *as_row_ptr = (PIXEL *)a_row_ptr;
			for (; column < width; column++)
			{
				int r = rs_row_ptr[column];
				int g = gs_row_ptr[column];
				int b = bs_row_ptr[column];
				int a = alpha;
				int rnd = rand() & mask;

				r += rnd;
				g += rnd;
				b += rnd;

				r >>= shift;
				g >>= shift;
				b >>= shift;

				if(num_channels == 4)
				{
					a = as_row_ptr[column];
					a >>= shift;

					// Remove the alpha encoding curve.
					//a -= 16;
					//a <<= 8;
					//a += 111;
					//a /= 223;

					//12-bit SSE calibrated code
					//a2_output_epi16 = _mm_slli_epi16(a2_output_epi16, 4); // 12-bit
					//a2_output_epi16 = _mm_subs_epu16(a2_output_epi16, _mm_set1_epi16(alphacompandDCoffset)); //12-bit  -16
					//a2_output_epi16 = _mm_slli_epi16(a2_output_epi16, 3);  //15-bit
					//a2_output_epi16 = _mm_mulhi_epi16(a2_output_epi16, _mm_set1_epi16(alphacompandGain));
					//a2_output_epi16 = _mm_srai_epi16(a2_output_epi16, 4); // 8-bit

					a <<= 4; //12-bit
					a -= alphacompandDCoffset;
					a <<= 3; //15-bit
					a *= alphacompandGain;
					a >>= 16; //12-bit
					a >>= 4; // 8-bit;


					if(a < 0) a = 0;
					if(a > 255) a = 255;
				}

				if(r < 0) r = 0;
				if(g < 0) g = 0;
				if(b < 0) b = 0;
				if(r > 255) r = 255;
				if(g > 255) g = 255;
				if(b > 255) b = 255;

				output_row_ptr[4 * column + 0] = a;
				output_row_ptr[4 * column + 1] = r;
				output_row_ptr[4 * column + 2] = g;
				output_row_ptr[4 * column + 3] = b;
			}
		}
		else
		{
			for (; column < width; column++)
			{
				int r = r_row_ptr[column];
				int g = g_row_ptr[column];
				int b = b_row_ptr[column];
				int a = alpha;
				int rnd = rand() & mask;

				r += rnd;
				g += rnd;
				b += rnd;

				r >>= shift;
				g >>= shift;
				b >>= shift;

				if(num_channels == 4)
				{
					a = a_row_ptr[column];
					a >>= shift;
					if(a < 0) a = 0;
					if(a > 255) a = 255;
				}

				if(r > 255) r = 255;
				if(g > 255) g = 255;
				if(b > 255) b = 255;

				output_row_ptr[4 * column + 0] = a;
				output_row_ptr[4 * column + 1] = r;
				output_row_ptr[4 * column + 2] = g;
				output_row_ptr[4 * column + 3] = b;
			}
		}

		// Fill the rest of the frame with black
		for (; column < frame_width; column++)
		{
			output_row_ptr[4 * column + 0] = 0;		//alpha;
			output_row_ptr[4 * column + 1] = 0;
			output_row_ptr[4 * column + 2] = 0;
			output_row_ptr[4 * column + 3] = 0;
		}

		// Advance the input and output row pointers
		r_row_ptr += planar_pitch[0]/sizeof(PIXEL16U);
		g_row_ptr += planar_pitch[1]/sizeof(PIXEL16U);
		b_row_ptr += planar_pitch[2]/sizeof(PIXEL16U);
		if(num_channels == 4)
			a_row_ptr += planar_pitch[3]/sizeof(PIXEL16U);
		output_row_ptr += output_pitch;
	}
}


/* ---- ConvertPlanarRGB16uToPackedRGB24_sse2 ---- */
void ConvertPlanarRGB16uToPackedRGB24_sse2(PIXEL *planar_output[], int planar_pitch[], ROI strip,
									  uint8_t *output, int output_pitch, int frame_width, int shift)
{
	int width = strip.width;
	int height = strip.height;
	PIXEL16U *r_row_ptr = (PIXEL16U *)planar_output[1];
	PIXEL16U *g_row_ptr = (PIXEL16U *)planar_output[0];
	PIXEL16U *b_row_ptr = (PIXEL16U *)planar_output[2];
	uint8_t *output_row_ptr = output;
	int row;
	const int mask = (1<<(shift-1))-1; //DAN20090601

	for (row = 0; row < height; row++)
	{
		int column = 0;



		int column_step = 8,pos=0;
		int post_column = width - (width % column_step);

		__m128i *r_ptr = (__m128i *)r_row_ptr;
		__m128i *g_ptr = (__m128i *)g_row_ptr;
		__m128i *b_ptr = (__m128i *)b_row_ptr;

		__m128i *rgba_group1_ptr = (__m128i *)r_row_ptr;
		__m128i *rgba_group2_ptr = (__m128i *)g_row_ptr;

		//__m128i *bgra_ptr = (__m128i *)output_row_ptr;

		__m128i rounding1 = _mm_set1_epi16(0);
		__m128i rounding2 = _mm_set1_epi16(0);
		__m128i overflowprotect_epi16 = _mm_set1_epi16(0x7fff-0x3fff);
		__m128i a_epi16 = _mm_set1_epi16(0);

		if(shift>=2)
		{
			rounding1 = _mm_insert_epi16(rounding1, rand()&mask, 0);
			rounding1 = _mm_insert_epi16(rounding1, rand()&mask, 1);
			rounding1 = _mm_insert_epi16(rounding1, rand()&mask, 2);
			rounding1 = _mm_insert_epi16(rounding1, rand()&mask, 3);
			rounding1 = _mm_insert_epi16(rounding1, rand()&mask, 4);
			rounding1 = _mm_insert_epi16(rounding1, rand()&mask, 5);
			rounding1 = _mm_insert_epi16(rounding1, rand()&mask, 6);
			rounding1 = _mm_insert_epi16(rounding1, rand()&mask, 7);

			rounding2 = _mm_insert_epi16(rounding2, rand()&mask, 0);
			rounding2 = _mm_insert_epi16(rounding2, rand()&mask, 1);
			rounding2 = _mm_insert_epi16(rounding2, rand()&mask, 2);
			rounding2 = _mm_insert_epi16(rounding2, rand()&mask, 3);
			rounding2 = _mm_insert_epi16(rounding2, rand()&mask, 4);
			rounding2 = _mm_insert_epi16(rounding2, rand()&mask, 5);
			rounding2 = _mm_insert_epi16(rounding2, rand()&mask, 6);
			rounding2 = _mm_insert_epi16(rounding2, rand()&mask, 7);

			rounding1 = _mm_adds_epi16(rounding1, _mm_set1_epi16(10*mask/32)); //DAN20090601
			rounding2 = _mm_adds_epi16(rounding2, _mm_set1_epi16(10*mask/32));
		}

		for (; column < post_column; column += column_step,pos++)
		{
			// Load eight of each RGB component
			__m128i r_epi16 = _mm_load_si128(r_ptr++);
			__m128i g_epi16 = _mm_load_si128(g_ptr++);
			__m128i b_epi16 = _mm_load_si128(b_ptr++);
			__m128i bg_epi16;
			__m128i ra_epi16;
			__m128i bgra1_epi16;
			__m128i bgra2_epi16;
			__m128i bgra_epi8;

			if(shift < 8) // input data may be signed
			{
				if(pos & 1)
				{
					r_epi16 = _mm_adds_epi16(r_epi16, rounding1);
					g_epi16 = _mm_adds_epi16(g_epi16, rounding1);
					b_epi16 = _mm_adds_epi16(b_epi16, rounding1);
				}
				else
				{
					r_epi16 = _mm_adds_epi16(r_epi16, rounding2);
					g_epi16 = _mm_adds_epi16(g_epi16, rounding2);
					b_epi16 = _mm_adds_epi16(b_epi16, rounding2);
				}


				r_epi16 = _mm_adds_epi16(r_epi16, overflowprotect_epi16);
				r_epi16 = _mm_subs_epu16(r_epi16, overflowprotect_epi16);
				g_epi16 = _mm_adds_epi16(g_epi16, overflowprotect_epi16);
				g_epi16 = _mm_subs_epu16(g_epi16, overflowprotect_epi16);
				b_epi16 = _mm_adds_epi16(b_epi16, overflowprotect_epi16);
				b_epi16 = _mm_subs_epu16(b_epi16, overflowprotect_epi16);
			}
			else
			{
				if(pos & 1)
				{
					r_epi16 = _mm_adds_epu16(r_epi16, rounding1);
					g_epi16 = _mm_adds_epu16(g_epi16, rounding1);
					b_epi16 = _mm_adds_epu16(b_epi16, rounding1);
				}
				else
				{
					r_epi16 = _mm_adds_epu16(r_epi16, rounding2);
					g_epi16 = _mm_adds_epu16(g_epi16, rounding2);
					b_epi16 = _mm_adds_epu16(b_epi16, rounding2);
				}
			}

			// Shift the RGB components to 8 bits of precision
			r_epi16 = _mm_srli_epi16(r_epi16, shift);
			g_epi16 = _mm_srli_epi16(g_epi16, shift);
			b_epi16 = _mm_srli_epi16(b_epi16, shift);

			// Interleave the first four blue and green values
			bg_epi16 = _mm_unpacklo_epi16(b_epi16, g_epi16);

			// Interleave the first four red and alpha values
			ra_epi16 = _mm_unpacklo_epi16(r_epi16, a_epi16);

			// Interleave the first pair of BGRA tuples
			bgra1_epi16 = _mm_unpacklo_epi32(bg_epi16, ra_epi16);

			// Interleave the second pair of BGRA tuples
			bgra2_epi16 = _mm_unpackhi_epi32(bg_epi16, ra_epi16);

			// Pack the BGRA values in 8 bits
			bgra_epi8 = _mm_packus_epi16(bgra1_epi16, bgra2_epi16);

			// Store the first four BGRA tuples
			if((uintptr_t)rgba_group1_ptr & 15)
				_mm_storeu_si128(rgba_group1_ptr++, bgra_epi8);
			else
				_mm_store_si128(rgba_group1_ptr++, bgra_epi8);

			// Interleave the second four blue and green values
			bg_epi16 = _mm_unpackhi_epi16(b_epi16, g_epi16);

			// Interleave the second four red and alpha values
			ra_epi16 = _mm_unpackhi_epi16(r_epi16, a_epi16);

			// Interleave the third pair of BGRA tuples
			bgra1_epi16 = _mm_unpacklo_epi32(bg_epi16, ra_epi16);

			// Interleave the fourth pair of BGRA tuples
			bgra2_epi16 = _mm_unpackhi_epi32(bg_epi16, ra_epi16);

			// Pack the BGRA values in 8 bits
			bgra_epi8 = _mm_packus_epi16(bgra1_epi16, bgra2_epi16);

			// Store the second four BGRA tuples
			if((uintptr_t)rgba_group2_ptr & 15)
				_mm_storeu_si128(rgba_group2_ptr++, bgra_epi8);
			else
				_mm_store_si128(rgba_group2_ptr++, bgra_epi8);
		}

		// Should have exited the loop at the post processing column
		assert(column == post_column);

		{
			uint8_t *rgba_group1_ptr = (uint8_t *)r_row_ptr;
			uint8_t *rgba_group2_ptr = (uint8_t *)g_row_ptr;
			for (column=0; column < post_column; column+=column_step)
			{
				int group = column;
				for(;group < column+4; group++)
				{
					int r = *rgba_group1_ptr++;
					int g = *rgba_group1_ptr++;
					int b = *rgba_group1_ptr++;
					rgba_group1_ptr++;

					output_row_ptr[3 * group + 0] = r;
					output_row_ptr[3 * group + 1] = g;
					output_row_ptr[3 * group + 2] = b;
				}
				for(;group < column+8; group++)
				{
					int r = *rgba_group2_ptr++;
					int g = *rgba_group2_ptr++;
					int b = *rgba_group2_ptr++;
					rgba_group2_ptr++;

					output_row_ptr[3 * group + 0] = r;
					output_row_ptr[3 * group + 1] = g;
					output_row_ptr[3 * group + 2] = b;
				}
			}
		}

		//TODO: Finish this post processing code

		// Process the rest of the row
		if(shift < 8) // signed input data from lowpass decode
		{
			PIXEL *rs_row_ptr = (PIXEL *)r_row_ptr;
			PIXEL *gs_row_ptr = (PIXEL *)g_row_ptr;
			PIXEL *bs_row_ptr = (PIXEL *)b_row_ptr;
			for (; column < width; column++)
			{
				int r = rs_row_ptr[column];
				int g = gs_row_ptr[column];
				int b = bs_row_ptr[column];
				int rnd = rand() & mask;

				r += rnd;
				g += rnd;
				b += rnd;

				r >>= shift;
				g >>= shift;
				b >>= shift;

				if(r < 0) r = 0;
				if(g < 0) g = 0;
				if(b < 0) b = 0;
				if(r > 255) r = 255;
				if(g > 255) g = 255;
				if(b > 255) b = 255;

				output_row_ptr[3 * column + 0] = b;
				output_row_ptr[3 * column + 1] = g;
				output_row_ptr[3 * column + 2] = r;
			}
		}
		else
		{
			for (; column < width; column++)
			{
				int r = r_row_ptr[column];
				int g = g_row_ptr[column];
				int b = b_row_ptr[column];
				int rnd = rand() & mask;

				r += rnd;
				g += rnd;
				b += rnd;

				r >>= shift;
				g >>= shift;
				b >>= shift;

				if(r > 255) r = 255;
				if(g > 255) g = 255;
				if(b > 255) b = 255;

				output_row_ptr[3 * column + 0] = b;
				output_row_ptr[3 * column + 1] = g;
				output_row_ptr[3 * column + 2] = r;
			}
		}

		// Fill the rest of the frame with black
		for (; column < frame_width; column++)
		{
			output_row_ptr[3 * column + 0] = 0;
			output_row_ptr[3 * column + 1] = 0;
			output_row_ptr[3 * column + 2] = 0;
		}

		// Advance the input and output row pointers
		r_row_ptr += planar_pitch[0]/sizeof(PIXEL16U);
		g_row_ptr += planar_pitch[1]/sizeof(PIXEL16U);
		b_row_ptr += planar_pitch[2]/sizeof(PIXEL16U);
		output_row_ptr += output_pitch;
	}
}


/* ---- ConvertPlanarRGB16uToPackedRGBA64_sse2 ---- */
void ConvertPlanarRGB16uToPackedRGBA64_sse2(PIXEL *planar_output[], int planar_pitch[], ROI strip,
									  uint8_t *output_buffer, int output_pitch, int frame_width)
{
	uint8_t *r_row_ptr = (uint8_t *)planar_output[1];
	uint8_t *g_row_ptr = (uint8_t *)planar_output[0];
	uint8_t *b_row_ptr = (uint8_t *)planar_output[2];
	uint8_t *a_row_ptr = (uint8_t *)planar_output[3];

	uint8_t *output_row_ptr = output_buffer;

	const int rgb_max = USHRT_MAX;

	int width = strip.width;
	int height = strip.height;
	int row;

	//alpha_Companded likely doesn't set as the is not does to go through Convert4444LinesToOutput

	for (row = 0; row < height; row++)
	{
		int column = 0;

		//TODO: Need to finish the optimized code


		if (column < frame_width)
		{
			PIXEL16U *r_input_ptr = (PIXEL16U *)r_row_ptr;
			PIXEL16U *g_input_ptr = (PIXEL16U *)g_row_ptr;
			PIXEL16U *b_input_ptr = (PIXEL16U *)b_row_ptr;
			PIXEL16U *a_input_ptr = (PIXEL16U *)a_row_ptr;

			PIXEL16U *rgb_output_ptr = (PIXEL16U *)output_row_ptr;

			// Process the rest of the input and output rows
			for (; column < width; column++)
			{
				int r = r_input_ptr[column];
				int g = g_input_ptr[column];
				int b = b_input_ptr[column];
				int a = a_input_ptr[column];

				// Remove the alpha encoding curve.
				//a -= 16<<8;
				//a <<= 8;
				//a += 111;
				//a /= 223;
				//if (a < 0) a = 0; else if (a > rgb_max) a = rgb_max;

				//12-bit SSE calibrated code
				//a2_output_epi16 = _mm_subs_epu16(a2_output_epi16, _mm_set1_epi16(alphacompandDCoffset)); //12-bit  -16
				//a2_output_epi16 = _mm_slli_epi16(a2_output_epi16, 3);  //15-bit
				//a2_output_epi16 = _mm_mulhi_epi16(a2_output_epi16, _mm_set1_epi16(alphacompandGain));

				a >>= 4; //12-bit
				a -= alphacompandDCoffset;
				a <<= 3; //15-bit
				a *= alphacompandGain;
				a >>= 16; //12-bit
				a <<= 4;  //16-bit;
				if (a < 0) a = 0; else if (a > rgb_max) a = rgb_max;

#if 0
				if (r < 0) r = 0; else if (r > rgb_max) r = rgb_max;
				if (g < 0) g = 0; else if (g > rgb_max) g = rgb_max;
				if (b < 0) b = 0; else if (b > rgb_max) b = rgb_max;
#endif
				rgb_output_ptr[4 * column + 0] = r;
				rgb_output_ptr[4 * column + 1] = g;
				rgb_output_ptr[4 * column + 2] = b;
				rgb_output_ptr[4 * column + 3] = a;
			}

			// Fill the rest of the frame with black
			for (; column < frame_width; column++)
			{
				rgb_output_ptr[4 * column + 0] = 0;
				rgb_output_ptr[4 * column + 1] = 0;
				rgb_output_ptr[4 * column + 2] = 0;
				rgb_output_ptr[4 * column + 3] = 0;
			}
		}

		// Advance the input row pointers
		r_row_ptr += planar_pitch[1];
		g_row_ptr += planar_pitch[0];
		b_row_ptr += planar_pitch[2];
		a_row_ptr += planar_pitch[3];

		// Advance the output row pointer
		output_row_ptr += output_pitch;
	}
}


/* ---- ConvertPlanarRGB16uToPackedRGB30_sse2 ---- */
void ConvertPlanarRGB16uToPackedRGB30_sse2(PIXEL *planar_output[], int planar_pitch[], ROI strip,
									  uint8_t *output_buffer, int output_pitch, int frame_width,
									  int format, int colorspace)
{
	uint8_t *r_row_ptr = (uint8_t *)planar_output[1];
	uint8_t *g_row_ptr = (uint8_t *)planar_output[0];
	uint8_t *b_row_ptr = (uint8_t *)planar_output[2];

	uint8_t *output_row_ptr = output_buffer;

	//const int rgb_max = UINT16_MAX;

	int width = strip.width;
	int height = strip.height;
	int row;

	for (row = 0; row < height; row++)
	{
		int column = 0;

		//TODO: Need to finish the optimized code


		int column_step = 8;
		int post_column = width - (width % column_step);

		__m128i *r_ptr = (__m128i *)r_row_ptr;
		__m128i *g_ptr = (__m128i *)g_row_ptr;
		__m128i *b_ptr = (__m128i *)b_row_ptr;
		__m128i *rgb_ptr = (__m128i *)output_row_ptr;

		__m128i zero_epi16 = _mm_set1_epi16(0);

		for (; column < post_column; column += column_step)
		{
			// Load eight of each RGB component
			__m128i r_epi16 = _mm_load_si128(r_ptr++);
			__m128i g_epi16 = _mm_load_si128(g_ptr++);
			__m128i b_epi16 = _mm_load_si128(b_ptr++);
			__m128i rr_epi32;
			__m128i gg_epi32;
			__m128i bb_epi32;
			//__m128i rgb_epi8;

			// Shift the RGB components to 8 bits of precision
			r_epi16 = _mm_srli_epi16(r_epi16, 6);
			g_epi16 = _mm_srli_epi16(g_epi16, 6);
			b_epi16 = _mm_srli_epi16(b_epi16, 6);


			switch(format)
			{
			case DECODED_FORMAT_RG30:
			case DECODED_FORMAT_AB10:
				// Interleave the first four blue and green values
				rr_epi32 = _mm_unpacklo_epi16(r_epi16, zero_epi16);
				gg_epi32 = _mm_unpacklo_epi16(g_epi16, zero_epi16);
				bb_epi32 = _mm_unpacklo_epi16(b_epi16, zero_epi16);

				gg_epi32 = _mm_slli_epi32(gg_epi32, 10);
				bb_epi32 = _mm_slli_epi32(bb_epi32, 20);

				rr_epi32 = _mm_add_epi32(rr_epi32, gg_epi32);
				rr_epi32 = _mm_add_epi32(rr_epi32, bb_epi32);

				_mm_store_si128(rgb_ptr++, rr_epi32);


				rr_epi32 = _mm_unpackhi_epi16(r_epi16, zero_epi16);
				gg_epi32 = _mm_unpackhi_epi16(g_epi16, zero_epi16);
				bb_epi32 = _mm_unpackhi_epi16(b_epi16, zero_epi16);

				gg_epi32 = _mm_slli_epi32(gg_epi32, 10);
				bb_epi32 = _mm_slli_epi32(bb_epi32, 20);

				rr_epi32 = _mm_add_epi32(rr_epi32, gg_epi32);
				rr_epi32 = _mm_add_epi32(rr_epi32, bb_epi32);

				_mm_store_si128(rgb_ptr++, rr_epi32);
				break;
			case DECODED_FORMAT_AR10:
				// Interleave the first four blue and green values
				rr_epi32 = _mm_unpacklo_epi16(r_epi16, zero_epi16);
				gg_epi32 = _mm_unpacklo_epi16(g_epi16, zero_epi16);
				bb_epi32 = _mm_unpacklo_epi16(b_epi16, zero_epi16);

				rr_epi32 = _mm_slli_epi32(rr_epi32, 20);
				gg_epi32 = _mm_slli_epi32(gg_epi32, 10);

				rr_epi32 = _mm_add_epi32(rr_epi32, gg_epi32);
				rr_epi32 = _mm_add_epi32(rr_epi32, bb_epi32);

				_mm_store_si128(rgb_ptr++, rr_epi32);


				rr_epi32 = _mm_unpackhi_epi16(r_epi16, zero_epi16);
				gg_epi32 = _mm_unpackhi_epi16(g_epi16, zero_epi16);
				bb_epi32 = _mm_unpackhi_epi16(b_epi16, zero_epi16);

				rr_epi32 = _mm_slli_epi32(rr_epi32, 20);
				gg_epi32 = _mm_slli_epi32(gg_epi32, 10);

				rr_epi32 = _mm_add_epi32(rr_epi32, gg_epi32);
				rr_epi32 = _mm_add_epi32(rr_epi32, bb_epi32);

				_mm_store_si128(rgb_ptr++, rr_epi32);
				break;
			case DECODED_FORMAT_R210:
				// Interleave the first four blue and green values
				rr_epi32 = _mm_unpacklo_epi16(r_epi16, zero_epi16);
				gg_epi32 = _mm_unpacklo_epi16(g_epi16, zero_epi16);
				bb_epi32 = _mm_unpacklo_epi16(b_epi16, zero_epi16);

				rr_epi32 = _mm_slli_epi32(rr_epi32, 20);
				gg_epi32 = _mm_slli_epi32(gg_epi32, 10);
				//bb_epi32 = _mm_slli_epi32(bb_epi32, 0);

				rr_epi32 = _mm_add_epi32(rr_epi32, gg_epi32);
				rr_epi32 = _mm_add_epi32(rr_epi32, bb_epi32);

				// the algorithm is:
				// 1) [A B C D] => [B A D C]
				// 2) [B A D C] => [D C B A]

				// do first swap
				rr_epi32 = _mm_or_si128( _mm_slli_epi16( rr_epi32, 8 ),
										_mm_srli_epi16( rr_epi32, 8 ) ); //swap it
				// do second swap
				rr_epi32 = _mm_or_si128( _mm_slli_epi32( rr_epi32, 16 ),
										_mm_srli_epi32( rr_epi32, 16 ) ); //swap it

				_mm_store_si128(rgb_ptr++, rr_epi32);


				rr_epi32 = _mm_unpackhi_epi16(r_epi16, zero_epi16);
				gg_epi32 = _mm_unpackhi_epi16(g_epi16, zero_epi16);
				bb_epi32 = _mm_unpackhi_epi16(b_epi16, zero_epi16);

				rr_epi32 = _mm_slli_epi32(rr_epi32, 20);
				gg_epi32 = _mm_slli_epi32(gg_epi32, 10);
				//bb_epi32 = _mm_slli_epi32(bb_epi32, 0);

				rr_epi32 = _mm_add_epi32(rr_epi32, gg_epi32);
				rr_epi32 = _mm_add_epi32(rr_epi32, bb_epi32);

				// the algorithm is:
				// 1) [A B C D] => [B A D C]
				// 2) [B A D C] => [D C B A]

				// do first swap
				rr_epi32 = _mm_or_si128( _mm_slli_epi16( rr_epi32, 8 ),
										_mm_srli_epi16( rr_epi32, 8 ) ); //swap it
				// do second swap
				rr_epi32 = _mm_or_si128( _mm_slli_epi32( rr_epi32, 16 ),
										_mm_srli_epi32( rr_epi32, 16 ) ); //swap it

				_mm_store_si128(rgb_ptr++, rr_epi32);
				break;
			case DECODED_FORMAT_DPX0:
				// Interleave the first four blue and green values
				rr_epi32 = _mm_unpacklo_epi16(r_epi16, zero_epi16);
				gg_epi32 = _mm_unpacklo_epi16(g_epi16, zero_epi16);
				bb_epi32 = _mm_unpacklo_epi16(b_epi16, zero_epi16);

				rr_epi32 = _mm_slli_epi32(rr_epi32, 22);
				gg_epi32 = _mm_slli_epi32(gg_epi32, 12);
				bb_epi32 = _mm_slli_epi32(bb_epi32, 2);

				rr_epi32 = _mm_add_epi32(rr_epi32, gg_epi32);
				rr_epi32 = _mm_add_epi32(rr_epi32, bb_epi32);

				// the algorithm is:
				// 1) [A B C D] => [B A D C]
				// 2) [B A D C] => [D C B A]

				// do first swap
				rr_epi32 = _mm_or_si128( _mm_slli_epi16( rr_epi32, 8 ),
										_mm_srli_epi16( rr_epi32, 8 ) ); //swap it
				// do second swap
				rr_epi32 = _mm_or_si128( _mm_slli_epi32( rr_epi32, 16 ),
										_mm_srli_epi32( rr_epi32, 16 ) ); //swap it

				_mm_store_si128(rgb_ptr++, rr_epi32);


				rr_epi32 = _mm_unpackhi_epi16(r_epi16, zero_epi16);
				gg_epi32 = _mm_unpackhi_epi16(g_epi16, zero_epi16);
				bb_epi32 = _mm_unpackhi_epi16(b_epi16, zero_epi16);

				rr_epi32 = _mm_slli_epi32(rr_epi32, 22);
				gg_epi32 = _mm_slli_epi32(gg_epi32, 12);
				bb_epi32 = _mm_slli_epi32(bb_epi32, 2);

				rr_epi32 = _mm_add_epi32(rr_epi32, gg_epi32);
				rr_epi32 = _mm_add_epi32(rr_epi32, bb_epi32);

				// the algorithm is:
				// 1) [A B C D] => [B A D C]
				// 2) [B A D C] => [D C B A]

				// do first swap
				rr_epi32 = _mm_or_si128( _mm_slli_epi16( rr_epi32, 8 ),
										_mm_srli_epi16( rr_epi32, 8 ) ); //swap it
				// do second swap
				rr_epi32 = _mm_or_si128( _mm_slli_epi32( rr_epi32, 16 ),
										_mm_srli_epi32( rr_epi32, 16 ) ); //swap it

				_mm_store_si128(rgb_ptr++, rr_epi32);
				break;
			}
		}

		// Should have exited the loop at the post processing column
		assert(column == post_column);

		if (column < frame_width)
		{
			PIXEL16U *r_input_ptr = (PIXEL16U *)r_row_ptr;
			PIXEL16U *g_input_ptr = (PIXEL16U *)g_row_ptr;
			PIXEL16U *b_input_ptr = (PIXEL16U *)b_row_ptr;

			uint32_t *rgb_output_ptr = (uint32_t *)output_row_ptr;

			// Process the rest of the input and output rows
			for (; column < width; column++)
			{
				int r = r_input_ptr[column]>>6;
				int g = g_input_ptr[column]>>6;
				int b = b_input_ptr[column]>>6;

				//r = g = b = column & 1023;
				rgb_output_ptr[column] = (b<<20)+(g<<10)+r;
			}

			// Fill the rest of the frame with black
			for (; column < frame_width; column++)
			{
				rgb_output_ptr[column] = 0;
			}
		}

		// Advance the input row pointers
		r_row_ptr += planar_pitch[1];
		g_row_ptr += planar_pitch[0];
		b_row_ptr += planar_pitch[2];

		// Advance the output row pointer
		output_row_ptr += output_pitch;
	}
}


/* ---- ConvertYUVStripPlanar16uToPacked_sse2 ---- */
void ConvertYUVStripPlanar16uToPacked_sse2(PIXEL16U *planar_output[], int planar_pitch[], ROI strip,
									  PIXEL16U *output, int output_pitch, int frame_width, int format)
{
	int width = strip.width;
	int height = strip.height;
	PIXEL16U *y_row_ptr = planar_output[0];
	PIXEL16U *u_row_ptr = planar_output[1];
	PIXEL16U *v_row_ptr = planar_output[2];
	PIXEL16U *output_row_ptr = output;

	// Convert pitch to units of pixels
	int y_pitch = planar_pitch[0]/sizeof(PIXEL16U);
	int u_pitch = planar_pitch[1]/sizeof(PIXEL16U);
	int v_pitch = planar_pitch[2]/sizeof(PIXEL16U);

	int row;

	// Must have an even number of output pixels
	assert((width % 2) == 0);

	// This routine should only be called to output 16-bit pixels
	assert(format == DECODED_FORMAT_YR16);

	for (row = 0; row < height; row++)
	{
		int column = 0;


		int column_step = 8;
		int post_column = width - (width % column_step);

		__m128i *y_ptr = (__m128i *)y_row_ptr;
		__m128i *u_ptr = (__m128i *)u_row_ptr;
		__m128i *v_ptr = (__m128i *)v_row_ptr;
		__m128i *yuv_ptr = (__m128i *)output_row_ptr;

		for (; column < post_column; column += column_step)
		{
			__m128i y1_epi16 = _mm_load_si128(y_ptr++);
			__m128i y2_epi16 = _mm_load_si128(y_ptr++);
			__m128i u_epi16 = _mm_load_si128(u_ptr++);
			__m128i v_epi16 = _mm_load_si128(v_ptr++);
			__m128i uv_epi16;
			__m128i yuv_epi16;

			// Interleave the first four pairs of chroma values
			uv_epi16 = _mm_unpacklo_epi16(v_epi16, u_epi16);

			// Interleave and store the first group of luma and chroma pairs
			yuv_epi16 = _mm_unpacklo_epi16(uv_epi16, y1_epi16);
			_mm_store_si128(yuv_ptr++, yuv_epi16);

			// Interleave and store the second group of luma and chroma pairs
			yuv_epi16 = _mm_unpackhi_epi16(uv_epi16, y1_epi16);
			_mm_store_si128(yuv_ptr++, yuv_epi16);

			// Interleave the second four pairs of chroma values
			uv_epi16 = _mm_unpackhi_epi16(v_epi16, u_epi16);

			// Interleave and store the third group of luma and chroma pairs
			yuv_epi16 = _mm_unpacklo_epi16(uv_epi16, y2_epi16);
			_mm_store_si128(yuv_ptr++, yuv_epi16);

			// Interleave and store the fourth group of luma and chroma pairs
			yuv_epi16 = _mm_unpackhi_epi16(uv_epi16, y2_epi16);
			_mm_store_si128(yuv_ptr++, yuv_epi16);
		}
		
		// Should have exited the loop at the post processing column
		assert(column == post_column);

		// Process the rest of the row
		for (; column < width; column += 2)
		{
			int y1 = y_row_ptr[column + 0];
			int y2 = y_row_ptr[column + 1];

			int u = u_row_ptr[column/2];
			int v = v_row_ptr[column/2];

			output_row_ptr[2 * column + 0] = v;
			output_row_ptr[2 * column + 1] = y1;
			output_row_ptr[2 * column + 2] = u;
			output_row_ptr[2 * column + 3] = y2;
		}

		// Fill the rest of the frame with black
		for (; column < frame_width; column += 2)
		{
			output_row_ptr[2 * column + 0] = COLOR_CHROMA_ZERO;
			output_row_ptr[2 * column + 1] = COLOR_LUMA_BLACK;
		}

		// Advance the input and output row pointers
		y_row_ptr += y_pitch;
		u_row_ptr += u_pitch;
		v_row_ptr += v_pitch;
		output_row_ptr += output_pitch;
	}
}


/* ---- ConvertCGRGBtoVSRGB_sse2 ---- */
void ConvertCGRGBtoVSRGB_sse2(PIXEL *sptr, int width, int whitebitdepth, int flags)
{
	int i=0;
	__m128i *src_ptr = (__m128i *)sptr;
	__m128i blk16,mult16,inp16;
	int endcol = width*3;
	endcol -= (endcol % 8);

	if(flags & ACTIVEMETADATA_COLORFORMATDONE) //YUV ouptut does need cgRGB to vsRGB processing
		return;

	if(whitebitdepth == 16)
	{
		PIXEL16U *usptr = (PIXEL16U *)sptr;		
		uint32_t black = (1<<16)>>4;
		uint32_t mult = 65535 * 219 / 255;

		mult16 = _mm_set1_epi16(mult);
		blk16 = _mm_set1_epi16(black);
		
		for(i=0;i<endcol;i+=8)
		{
			inp16 = _mm_load_si128(src_ptr);			
			inp16 = _mm_mulhi_epu16(inp16, mult16);
			inp16 = _mm_adds_epu16(inp16, blk16);
			_mm_store_si128(src_ptr++, inp16);
		}

		usptr = (PIXEL16U *)src_ptr;
		for(;i<width*3;i++)
		{
			int val = *usptr;
			val *= 219;
			val /= 255;
			val += black;
			*usptr++ = val;
		}
	}
	else
	{
		uint32_t black = (1<<whitebitdepth)>>4;	
		uint32_t mult = 32767 * 219 / 255;

		mult16 = _mm_set1_epi16(mult);
		blk16 = _mm_set1_epi16(black);
		
		for(i=0;i<endcol;i+=8)
		{
			inp16 = _mm_load_si128(src_ptr);			
			inp16 = _mm_mulhi_epi16(inp16, mult16);
			inp16 = _mm_slli_epi16(inp16, 1);
			inp16 = _mm_adds_epi16(inp16, blk16);
			_mm_store_si128(src_ptr++, inp16);
		}

		sptr = (PIXEL *)src_ptr;
		for(;i<width*3;i++)
		{
			int val = *sptr;
			val *= 219;
			val /= 255;
			val += black;
			*sptr++ = val;
		}
	}
}


/* ---- ConvertYUVRow16uToBGRA64_sse2 ---- */
void ConvertYUVRow16uToBGRA64_sse2(uint8_t *planar_output[], int planar_pitch[], ROI roi,
						   uint8_t *output_buffer, int output_width, int output_pitch,
						   int format, int colorspace, int *whitebitdepth, int *ret_flags)
{
	int width = roi.width;
	int height = roi.height;

	// Note that this routine is called with the YUV channels in our own
	// internal order so the chroma values have not already been reversed255

	PIXEL16U *y_row_ptr = (PIXEL16U *)planar_output[0];
	PIXEL16U *u_row_ptr = (PIXEL16U *)planar_output[2];		// Reverse the chroma order
	PIXEL16U *v_row_ptr = (PIXEL16U *)planar_output[1];

	int y_pitch = planar_pitch[0]/sizeof(PIXEL16U);
	int u_pitch = planar_pitch[2]/sizeof(PIXEL16U);			// Reverse the chroma order
	int v_pitch = planar_pitch[1]/sizeof(PIXEL16U);

	uint8_t *output_row_ptr = output_buffer;

	// Definitions for optimization
	const int column_step = 16;

	// Column at which post processing must begin
	int post_column = width - (width % column_step);

	//CG601
	int y_offset = 16; // not VIDEO_RGB & not YUV709
	int i_mathprecision = (1<<13);
	float mathprecision;
	int ymult;
	int r_vmult;
	int g_vmult;
	int g_umult;
	int b_umult;
	int saturate;
	int mmx_y_offset;
	int upconvert422to444 = 0;
	int inverted = 0;
	
	mathprecision = (float)i_mathprecision;

	if(ret_flags)
		*ret_flags = 0;

	if(format == COLOR_FORMAT_RGB_8PIXEL_PLANAR || format == COLOR_FORMAT_WP13)
	{
		if(ret_flags && format == COLOR_FORMAT_RGB_8PIXEL_PLANAR)
			*ret_flags |= ACTIVEMETADATA_SRC_8PIXEL_PLANAR;
		//colorspace |= COLOR_SPACE_422_TO_444; //DAN20090601

		saturate = 0;
		if(whitebitdepth)
			*whitebitdepth = 13;

	}
	else
	{
		saturate = 1;
		if(whitebitdepth)
			*whitebitdepth = 16;
	}

	if(colorspace & COLOR_SPACE_422_TO_444)
	{
		upconvert422to444 = 1;
	}

	switch(colorspace & COLORSPACE_MASK)
	{
	case COLOR_SPACE_CG_601:
		y_offset = 16;
		ymult =   (int)(mathprecision*1.164f);
		r_vmult = (int)(mathprecision*1.596f);
		g_vmult = (int)(mathprecision*0.813f);
		g_umult = (int)(mathprecision*0.391f);
		b_umult = (int)(mathprecision*2.018f);
		break;

	default:// assert(0);
	case COLOR_SPACE_CG_709:
		y_offset = 16;
		ymult =   (int)(mathprecision*1.164f);
		r_vmult = (int)(mathprecision*1.793f);
		g_vmult = (int)(mathprecision*0.534f);
		g_umult = (int)(mathprecision*0.213f);
		b_umult = (int)(mathprecision*2.115f);
		break;

	case COLOR_SPACE_VS_601:
		y_offset = 0;
		ymult =   (int)(mathprecision*1.000f);
		r_vmult = (int)(mathprecision*1.371f);
		g_vmult = (int)(mathprecision*0.698f);
		g_umult = (int)(mathprecision*0.336f);
		b_umult = (int)(mathprecision*1.732f);
		break;

	case COLOR_SPACE_VS_709:
		y_offset = 0;
		ymult =   (int)(mathprecision*1.000f);
		r_vmult = (int)(mathprecision*1.540f);
		g_vmult = (int)(mathprecision*0.459f);
		g_umult = (int)(mathprecision*0.183f);
		b_umult = (int)(mathprecision*1.816f);
		break;
	}


	if(ret_flags && saturate)
		*ret_flags |= ACTIVEMETADATA_PRESATURATED;


	y_offset <<= 7;
	mmx_y_offset = (y_offset);


	// Should the image be inverted?
	if (inverted && output_pitch > 0) {
		output_row_ptr += (height - 1) * output_pitch;	// Start at the bottom row
		output_pitch = (- output_pitch);				// Negate the pitch to go up
	}

	{
		int row;

		for (row = 0; row < height; row++)
		{
			int column = 0;


			__m128i *output_ptr = (__m128i *)output_row_ptr;
			__m128i limiterRGB = _mm_set1_epi16(0x7fff - 0x3fff);
			__m128i AA = _mm_set1_epi16(0xffff);
			__m128i ZERO = _mm_set1_epi16(0);

			// Load 16 bytes of luma and 8 bytes of each chroma channel
			// to compute and store 3 times 16 = 48 bytes of RGB tuples.

			for (; column < post_column; column += column_step)
			{
				__m128i y_epi16;		// Four unpacked color values
				__m128i u_epi16;
				__m128i v_epi16;

				__m128i uu_epi16;		// Duplicated chroma values
				__m128i vv_epi16;

				__m128i R1, G1, B1;
				__m128i temp;

				__m128i BG;
				__m128i RA;
				__m128i RGBA;

				// Adjust the column for YUV 4:2:2 frame format
				int chroma_column = column>>1;


				/***** Process the first eight bytes of luma *****/

				// Load the first eight bytes of luma
				y_epi16 = _mm_loadu_si128((__m128i *)&y_row_ptr[column]);

				// Load eight bytes of chroma (u channel)
				u_epi16 = _mm_loadu_si128((__m128i *)&u_row_ptr[chroma_column]);

				// Load eight bytes of chroma (v channel)
				v_epi16 = _mm_loadu_si128((__m128i *)&v_row_ptr[chroma_column]);

				y_epi16 = _mm_srli_epi16(y_epi16, 1); //15-bit
				u_epi16 = _mm_srli_epi16(u_epi16, 1); //15-bit
				v_epi16 = _mm_srli_epi16(v_epi16, 1); //15-bit

				uu_epi16 = _mm_unpacklo_epi16(u_epi16, u_epi16);
				vv_epi16 = _mm_unpacklo_epi16(v_epi16, v_epi16);

#if CHROMA422to444
				if(upconvert422to444)
				{
					__m128i uua_epi16;
					__m128i vva_epi16;
					int next = chroma_column+4;
					//if(next >= (output_width>>1))
					//	next = (output_width>>1)-2;

					uu_epi16 = _mm_srli_epi16(uu_epi16, 1); //14-bit
					vv_epi16 = _mm_srli_epi16(vv_epi16, 1); //14-bit

					uua_epi16 = _mm_srli_si128(uu_epi16, 2);
					uua_epi16 = _mm_insert_epi16(uua_epi16, u_row_ptr[next]>>2, 7);

					vva_epi16 = _mm_srli_si128(vv_epi16, 2);
					vva_epi16 = _mm_insert_epi16(vva_epi16, v_row_ptr[next]>>2, 7);

					uu_epi16 = _mm_adds_epu16(uu_epi16, uua_epi16); //15-bit
					vv_epi16 = _mm_adds_epu16(vv_epi16, vva_epi16); //15-bit
				}
#endif

			//	uu_epi16 = _mm_srli_epi16(uu_epi16, 6);
			//	vv_epi16 = _mm_srli_epi16(vv_epi16, 6);
			//	temp = _mm_set1_epi16(128);

				temp = _mm_set1_epi16(16384); //15-bit mid point chroma
				uu_epi16 = _mm_subs_epi16(uu_epi16, temp); //15-bit
				vv_epi16 = _mm_subs_epi16(vv_epi16, temp); //15-bit

				// Convert to RGB
				temp = _mm_set1_epi16(mmx_y_offset); //15-bit offset
				y_epi16 = _mm_subs_epi16(y_epi16, temp); //15-bit

				temp = _mm_set1_epi16(ymult);		// 13-bit with some color produced interim values larger than 32768
				y_epi16 = _mm_mulhi_epi16(y_epi16, temp); // 15-bit * 13-bit = 12-bit
				y_epi16 = _mm_slli_epi16(y_epi16, 2);  //14-bit

				// Calculate R
				temp = _mm_set1_epi16(r_vmult);	//13-bit
				temp = _mm_mulhi_epi16(vv_epi16, temp); // 15-bit * 13-bit = 12-bit
				temp = _mm_slli_epi16(temp, 2); //14bit
				R1 = _mm_adds_epi16(y_epi16, temp);//14-bit
				if(saturate)
				{
					R1 = _mm_adds_epi16(R1, limiterRGB);
					R1 = _mm_subs_epu16(R1, limiterRGB);
					R1 = _mm_slli_epi16(R1, 2);//16-bit
				}
				else
				{
					R1 = _mm_srai_epi16(R1, 1);//13-bit signed
				}

				// Calculate G
				temp = _mm_set1_epi16(g_vmult);//13-bit
				temp = _mm_mulhi_epi16(vv_epi16, temp);// 15-bit * 13-bit = 12-bit
				temp = _mm_slli_epi16(temp, 2); //14-bit
				G1 = _mm_subs_epi16(y_epi16, temp);//14-bit
				temp = _mm_set1_epi16(g_umult);//13-bit
				temp = _mm_mulhi_epi16(uu_epi16, temp);// 15-bit * 13-bit = 12-bit
				temp = _mm_slli_epi16(temp, 2); //14-bit
				G1 = _mm_subs_epi16(G1, temp);//14-bit
				if(saturate)
				{
					G1 = _mm_adds_epi16(G1, limiterRGB);
					G1 = _mm_subs_epu16(G1, limiterRGB);
					G1 = _mm_slli_epi16(G1, 2);//16-bit
				}
				else
				{
					G1 = _mm_srai_epi16(G1, 1);//13-bit signed
				}

				// Calculate B
				temp = _mm_set1_epi16(b_umult);//13-bit
				temp = _mm_mulhi_epi16(uu_epi16, temp);// 15-bit * 13-bit = 12-bit
				temp = _mm_slli_epi16(temp, 2); //14-bit
				B1 = _mm_adds_epi16(y_epi16, temp);//14-bit
				if(saturate)
				{
					B1 = _mm_adds_epi16(B1, limiterRGB);
					B1 = _mm_subs_epu16(B1, limiterRGB);
					B1 = _mm_slli_epi16(B1, 2);//16-bit
				}
				else
				{
					B1 = _mm_srai_epi16(B1, 1);//13-bit signed
				}

				switch(format)
				{
				case COLOR_FORMAT_B64A: //BGRA64
					BG = _mm_unpacklo_epi16(AA,R1);
					RA = _mm_unpacklo_epi16(G1,B1);
					RGBA = _mm_unpacklo_epi32(BG, RA);
					_mm_storeu_si128(output_ptr++, RGBA);// Store the first group of eight bytes of RGBA values
					RGBA = _mm_unpackhi_epi32(BG, RA);
					_mm_storeu_si128(output_ptr++, RGBA);// Store the second group of eight bytes of RGBA values

					BG = _mm_unpackhi_epi16(AA,R1);
					RA = _mm_unpackhi_epi16(G1,B1);
					RGBA = _mm_unpacklo_epi32(BG, RA);
					_mm_storeu_si128(output_ptr++, RGBA);// Store the first group of eight bytes of RGBA values
					RGBA = _mm_unpackhi_epi32(BG, RA);
					_mm_storeu_si128(output_ptr++, RGBA);// Store the second group of eight bytes of RGBA values
					break;

				case COLOR_FORMAT_RG48: //RGB48
				case COLOR_FORMAT_WP13: //WP13
					{
						unsigned short *sptr = (unsigned short *)output_ptr;

						sptr[0] = _mm_extract_epi16(R1, 0);
						sptr[1] = _mm_extract_epi16(G1, 0);
						sptr[2] = _mm_extract_epi16(B1, 0);

						sptr[3] = _mm_extract_epi16(R1, 1);
						sptr[4] = _mm_extract_epi16(G1, 1);
						sptr[5] = _mm_extract_epi16(B1, 1);

						sptr[6] = _mm_extract_epi16(R1, 2);
						sptr[7] = _mm_extract_epi16(G1, 2);
						sptr[8] = _mm_extract_epi16(B1, 2);

						sptr[9] = _mm_extract_epi16(R1, 3);
						sptr[10] = _mm_extract_epi16(G1, 3);
						sptr[11] = _mm_extract_epi16(B1, 3);

						sptr[12] = _mm_extract_epi16(R1, 4);
						sptr[13] = _mm_extract_epi16(G1, 4);
						sptr[14] = _mm_extract_epi16(B1, 4);
							
						sptr[15] = _mm_extract_epi16(R1, 5);
						sptr[16] = _mm_extract_epi16(G1, 5);
						sptr[17] = _mm_extract_epi16(B1, 5);
							
						sptr[18] = _mm_extract_epi16(R1, 6);
						sptr[19] = _mm_extract_epi16(G1, 6);
						sptr[20] = _mm_extract_epi16(B1, 6);
							
						sptr[21] = _mm_extract_epi16(R1, 7);
						sptr[22] = _mm_extract_epi16(G1, 7);
						sptr[23] = _mm_extract_epi16(B1, 7);

						output_ptr++;
						output_ptr++;
						output_ptr++;
					}
					break;

				case COLOR_FORMAT_RGB_8PIXEL_PLANAR:
					_mm_storeu_si128(output_ptr++, R1);
					_mm_storeu_si128(output_ptr++, G1);
					_mm_storeu_si128(output_ptr++, B1);
					break;

				case COLOR_FORMAT_R210: //r210
					{
						__m128i RL,GL,BL;
						R1 = _mm_srli_epi16(R1, 6); //10bit
						G1 = _mm_srli_epi16(G1, 6);
						B1 = _mm_srli_epi16(B1, 6);

						RL = _mm_unpacklo_epi16(R1, ZERO);
						GL = _mm_unpacklo_epi16(G1, ZERO);
						BL = _mm_unpacklo_epi16(B1, ZERO);
						GL = _mm_slli_epi32(GL, 10);
						RL = _mm_slli_epi32(RL, 20);

						RGBA = _mm_add_epi32(RL, GL);
						RGBA = _mm_add_epi32(RGBA, BL);

						// the algorithm is:
						// 1) [A B C D] => [B A D C]
						// 2) [B A D C] => [D C B A]

						// do first swap
						RGBA = _mm_or_si128( _mm_slli_epi16( RGBA, 8 ),
												_mm_srli_epi16( RGBA, 8 ) ); //swap it
						// do second swap
						RGBA = _mm_or_si128( _mm_slli_epi32( RGBA, 16 ),
												_mm_srli_epi32( RGBA, 16 ) ); //swap it

						_mm_storeu_si128(output_ptr++, RGBA);// Store the second group of eight bytes of RGB values


						RL = _mm_unpackhi_epi16(R1, ZERO);
						GL = _mm_unpackhi_epi16(G1, ZERO);
						BL = _mm_unpackhi_epi16(B1, ZERO);
						GL = _mm_slli_epi32(GL, 10);
						RL = _mm_slli_epi32(RL, 20);

						RGBA = _mm_add_epi32(RL, GL);
						RGBA = _mm_add_epi32(RGBA, BL);

						// the algorithm is:
						// 1) [A B C D] => [B A D C]
						// 2) [B A D C] => [D C B A]

						// do first swap
						RGBA = _mm_or_si128( _mm_slli_epi16( RGBA, 8 ),
												_mm_srli_epi16( RGBA, 8 ) ); //swap it
						// do second swap
						RGBA = _mm_or_si128( _mm_slli_epi32( RGBA, 16 ),
												_mm_srli_epi32( RGBA, 16 ) ); //swap it

						_mm_storeu_si128(output_ptr++, RGBA);// Store the second group of eight bytes of RGB values
					}
					break;
				case COLOR_FORMAT_DPX0: //DPX0
					{
						__m128i RL,GL,BL;
						R1 = _mm_srli_epi16(R1, 6); //10bit
						G1 = _mm_srli_epi16(G1, 6);
						B1 = _mm_srli_epi16(B1, 6);

						RL = _mm_unpacklo_epi16(R1, ZERO);
						GL = _mm_unpacklo_epi16(G1, ZERO);
						BL = _mm_unpacklo_epi16(B1, ZERO);
						GL = _mm_slli_epi32(GL, 10);
						RL = _mm_slli_epi32(RL, 20);

						RGBA = _mm_add_epi32(RL, GL);
						RGBA = _mm_add_epi32(RGBA, BL);

						RGBA = _mm_slli_epi32(RGBA, 2);

						// the algorithm is:
						// 1) [A B C D] => [B A D C]
						// 2) [B A D C] => [D C B A]

						// do first swap
						RGBA = _mm_or_si128( _mm_slli_epi16( RGBA, 8 ),
												_mm_srli_epi16( RGBA, 8 ) ); //swap it
						// do second swap
						RGBA = _mm_or_si128( _mm_slli_epi32( RGBA, 16 ),
												_mm_srli_epi32( RGBA, 16 ) ); //swap it

						_mm_storeu_si128(output_ptr++, RGBA);// Store the second group of eight bytes of RGB values


						RL = _mm_unpackhi_epi16(R1, ZERO);
						GL = _mm_unpackhi_epi16(G1, ZERO);
						BL = _mm_unpackhi_epi16(B1, ZERO);
						GL = _mm_slli_epi32(GL, 10);
						RL = _mm_slli_epi32(RL, 20);

						RGBA = _mm_add_epi32(RL, GL);
						RGBA = _mm_add_epi32(RGBA, BL);

						RGBA = _mm_slli_epi32(RGBA, 2);

						// the algorithm is:
						// 1) [A B C D] => [B A D C]
						// 2) [B A D C] => [D C B A]

						// do first swap
						RGBA = _mm_or_si128( _mm_slli_epi16( RGBA, 8 ),
												_mm_srli_epi16( RGBA, 8 ) ); //swap it
						// do second swap
						RGBA = _mm_or_si128( _mm_slli_epi32( RGBA, 16 ),
												_mm_srli_epi32( RGBA, 16 ) ); //swap it

						_mm_storeu_si128(output_ptr++, RGBA);// Store the second group of eight bytes of RGB values
					}
					break;
				case COLOR_FORMAT_RG30: //RG30
				case COLOR_FORMAT_AB10: //AB10
					{
						__m128i RL,GL,BL;

						R1 = _mm_srli_epi16(R1, 6); //10bit
						G1 = _mm_srli_epi16(G1, 6);
						B1 = _mm_srli_epi16(B1, 6);

						RL = _mm_unpacklo_epi16(R1, ZERO);
						GL = _mm_unpacklo_epi16(G1, ZERO);
						BL = _mm_unpacklo_epi16(B1, ZERO);

						GL = _mm_slli_epi32(GL, 10);
						BL = _mm_slli_epi32(BL, 20);

						RGBA = _mm_add_epi32(RL, GL);
						RGBA = _mm_add_epi32(RGBA, BL);
						_mm_storeu_si128(output_ptr++, RGBA);// Store the second group of eight bytes of RGB values


						RL = _mm_unpackhi_epi16(R1, ZERO);
						GL = _mm_unpackhi_epi16(G1, ZERO);
						BL = _mm_unpackhi_epi16(B1, ZERO);

						GL = _mm_slli_epi32(GL, 10);
						BL = _mm_slli_epi32(BL, 20);

						RGBA = _mm_add_epi32(RL, GL);
						RGBA = _mm_add_epi32(RGBA, BL);
						_mm_storeu_si128(output_ptr++, RGBA);// Store the second group of eight bytes of RGB values

					}
					break;

				case COLOR_FORMAT_AR10: //AR10
					{
						__m128i RL,GL,BL;

						R1 = _mm_srli_epi16(R1, 6); //10bit
						G1 = _mm_srli_epi16(G1, 6);
						B1 = _mm_srli_epi16(B1, 6);

						RL = _mm_unpacklo_epi16(R1, ZERO);
						GL = _mm_unpacklo_epi16(G1, ZERO);
						BL = _mm_unpacklo_epi16(B1, ZERO);

						GL = _mm_slli_epi32(GL, 10);
						RL = _mm_slli_epi32(RL, 20);

						RGBA = _mm_add_epi32(RL, GL);
						RGBA = _mm_add_epi32(RGBA, BL);
						_mm_storeu_si128(output_ptr++, RGBA);// Store the second group of eight bytes of RGB values


						RL = _mm_unpackhi_epi16(R1, ZERO);
						GL = _mm_unpackhi_epi16(G1, ZERO);
						BL = _mm_unpackhi_epi16(B1, ZERO);

						GL = _mm_slli_epi32(GL, 10);
						RL = _mm_slli_epi32(RL, 20);

						RGBA = _mm_add_epi32(RL, GL);
						RGBA = _mm_add_epi32(RGBA, BL);
						_mm_storeu_si128(output_ptr++, RGBA);// Store the second group of eight bytes of RGB values

					}
					break;
				}

				// Unpack the second group of four bytes of luma
				y_epi16 = _mm_loadu_si128((__m128i *)&y_row_ptr[column + 8]);
				y_epi16 = _mm_srli_epi16(y_epi16, 1);


				// Duplicate the second two chroma values
				uu_epi16 = _mm_unpackhi_epi16(u_epi16, u_epi16);
				vv_epi16 = _mm_unpackhi_epi16(v_epi16, v_epi16);

#if CHROMA422to444
				if(upconvert422to444)
				{
					__m128i uua_epi16;
					__m128i vva_epi16;
					int extracted_u;
					int extracted_v;
					int next = chroma_column+8;
					if(next >= (output_width>>1))
						next = (output_width>>1)-2;

					extracted_u = u_row_ptr[next]>>2;
					extracted_v = v_row_ptr[next]>>2;



					uu_epi16 = _mm_srli_epi16(uu_epi16, 1); //14-bit
					vv_epi16 = _mm_srli_epi16(vv_epi16, 1); //14-bit

					uua_epi16 = _mm_srli_si128(uu_epi16, 2);
					uua_epi16 = _mm_insert_epi16(uua_epi16, extracted_u, 7);

					vva_epi16 = _mm_srli_si128(vv_epi16, 2);
					vva_epi16 = _mm_insert_epi16(vva_epi16, extracted_v, 7);

					uu_epi16 = _mm_adds_epu16(uu_epi16, uua_epi16); //15-bit
					vv_epi16 = _mm_adds_epu16(vv_epi16, vva_epi16); //15-bit
				}
#endif
			//	uu_epi16 = _mm_srli_epi16(uu_epi16, 6);
			//	vv_epi16 = _mm_srli_epi16(vv_epi16, 6);
			//	temp = _mm_set1_epi16(128);

				temp = _mm_set1_epi16(16384); //15-bit mid point chroma
				uu_epi16 = _mm_subs_epi16(uu_epi16, temp); //15-bit
				vv_epi16 = _mm_subs_epi16(vv_epi16, temp); //15-bit

				// Convert to RGB
				temp = _mm_set1_epi16(mmx_y_offset); //15-bit offset
				y_epi16 = _mm_subs_epi16(y_epi16, temp); //15-bit

				temp = _mm_set1_epi16(ymult);		// 13-bit with some color produced interim values larger than 32768
				y_epi16 = _mm_mulhi_epi16(y_epi16, temp); // 15-bit * 13-bit = 12-bit
				y_epi16 = _mm_slli_epi16(y_epi16, 2);  //14-bit

				// Calculate R
				temp = _mm_set1_epi16(r_vmult);	//13-bit
				temp = _mm_mulhi_epi16(vv_epi16, temp); // 15-bit * 13-bit = 12-bit
				temp = _mm_slli_epi16(temp, 2); //14bit
				R1 = _mm_adds_epi16(y_epi16, temp);//14-bit
				if(saturate)
				{
					R1 = _mm_adds_epi16(R1, limiterRGB);
					R1 = _mm_subs_epu16(R1, limiterRGB);
					R1 = _mm_slli_epi16(R1, 2);//16-bit
				}
				else
				{
					R1 = _mm_srai_epi16(R1, 1);//13-bit signed
				}

				// Calculate G
				temp = _mm_set1_epi16(g_vmult);//13-bit
				temp = _mm_mulhi_epi16(vv_epi16, temp);// 15-bit * 13-bit = 12-bit
				temp = _mm_slli_epi16(temp, 2); //14-bit
				G1 = _mm_subs_epi16(y_epi16, temp);//14-bit
				temp = _mm_set1_epi16(g_umult);//13-bit
				temp = _mm_mulhi_epi16(uu_epi16, temp);// 15-bit * 13-bit = 12-bit
				temp = _mm_slli_epi16(temp, 2); //14-bit
				G1 = _mm_subs_epi16(G1, temp);//14-bit
				if(saturate)
				{
					G1 = _mm_adds_epi16(G1, limiterRGB);
					G1 = _mm_subs_epu16(G1, limiterRGB);
					G1 = _mm_slli_epi16(G1, 2);//16-bit
				}
				else
				{
					G1 = _mm_srai_epi16(G1, 1);//13-bit signed
				}

				// Calculate B
				temp = _mm_set1_epi16(b_umult);//13-bit
				temp = _mm_mulhi_epi16(uu_epi16, temp);// 15-bit * 13-bit = 12-bit
				temp = _mm_slli_epi16(temp, 2); //14-bit
				B1 = _mm_adds_epi16(y_epi16, temp);//14-bit
				if(saturate)
				{
					B1 = _mm_adds_epi16(B1, limiterRGB);
					B1 = _mm_subs_epu16(B1, limiterRGB);
					B1 = _mm_slli_epi16(B1, 1);//16-bit
				}
				else
				{
					B1 = _mm_srai_epi16(B1, 1);//13-bit signed
				}

				switch(format)
				{
				case COLOR_FORMAT_B64A: //BGRA64
					BG = _mm_unpacklo_epi16(AA,R1);
					RA = _mm_unpacklo_epi16(G1,B1);
					RGBA = _mm_unpacklo_epi32(BG, RA);
					_mm_storeu_si128(output_ptr++, RGBA);// Store the first group of eight bytes of RGBA values
					RGBA = _mm_unpackhi_epi32(BG, RA);
					_mm_storeu_si128(output_ptr++, RGBA);// Store the second group of eight bytes of RGBA values

					BG = _mm_unpackhi_epi16(AA,R1);
					RA = _mm_unpackhi_epi16(G1,B1);
					RGBA = _mm_unpacklo_epi32(BG, RA);
					_mm_storeu_si128(output_ptr++, RGBA);// Store the first group of eight bytes of RGBA values
					RGBA = _mm_unpackhi_epi32(BG, RA);
					_mm_storeu_si128(output_ptr++, RGBA);// Store the second group of eight bytes of RGBA values
					break;

				case COLOR_FORMAT_RG48: //RGB48
				case COLOR_FORMAT_WP13: //WP13
					{
						unsigned short *sptr = (unsigned short *)output_ptr;

						sptr[0] = _mm_extract_epi16(R1, 0);
						sptr[1] = _mm_extract_epi16(G1, 0);
						sptr[2] = _mm_extract_epi16(B1, 0);

						sptr[3] = _mm_extract_epi16(R1, 1);
						sptr[4] = _mm_extract_epi16(G1, 1);
						sptr[5] = _mm_extract_epi16(B1, 1);

						sptr[6] = _mm_extract_epi16(R1, 2);
						sptr[7] = _mm_extract_epi16(G1, 2);
						sptr[8] = _mm_extract_epi16(B1, 2);

						sptr[9] = _mm_extract_epi16(R1, 3);
						sptr[10] = _mm_extract_epi16(G1, 3);
						sptr[11] = _mm_extract_epi16(B1, 3);

						sptr[12] = _mm_extract_epi16(R1, 4);
						sptr[13] = _mm_extract_epi16(G1, 4);
						sptr[14] = _mm_extract_epi16(B1, 4);
							
						sptr[15] = _mm_extract_epi16(R1, 5);
						sptr[16] = _mm_extract_epi16(G1, 5);
						sptr[17] = _mm_extract_epi16(B1, 5);
							
						sptr[18] = _mm_extract_epi16(R1, 6);
						sptr[19] = _mm_extract_epi16(G1, 6);
						sptr[20] = _mm_extract_epi16(B1, 6);
							
						sptr[21] = _mm_extract_epi16(R1, 7);
						sptr[22] = _mm_extract_epi16(G1, 7);
						sptr[23] = _mm_extract_epi16(B1, 7);

						output_ptr++;
						output_ptr++;
						output_ptr++;
					}
					break;

				case COLOR_FORMAT_RGB_8PIXEL_PLANAR:
					_mm_storeu_si128(output_ptr++, R1);
					_mm_storeu_si128(output_ptr++, G1);
					_mm_storeu_si128(output_ptr++, B1);
					break;

				case COLOR_FORMAT_R210: //r210
					{
						__m128i RL,GL,BL;
						R1 = _mm_srli_epi16(R1, 6); //10bit
						G1 = _mm_srli_epi16(G1, 6);
						B1 = _mm_srli_epi16(B1, 6);

						RL = _mm_unpacklo_epi16(R1, ZERO);
						GL = _mm_unpacklo_epi16(G1, ZERO);
						BL = _mm_unpacklo_epi16(B1, ZERO);
						GL = _mm_slli_epi32(GL, 10);
						RL = _mm_slli_epi32(RL, 20);

						RGBA = _mm_add_epi32(RL, GL);
						RGBA = _mm_add_epi32(RGBA, BL);

						// the algorithm is:
						// 1) [A B C D] => [B A D C]
						// 2) [B A D C] => [D C B A]

						// do first swap
						RGBA = _mm_or_si128( _mm_slli_epi16( RGBA, 8 ),
												_mm_srli_epi16( RGBA, 8 ) ); //swap it
						// do second swap
						RGBA = _mm_or_si128( _mm_slli_epi32( RGBA, 16 ),
												_mm_srli_epi32( RGBA, 16 ) ); //swap it

						_mm_storeu_si128(output_ptr++,RGBA);// Store the second group of eight bytes of RGB values


						RL = _mm_unpackhi_epi16(R1, ZERO);
						GL = _mm_unpackhi_epi16(G1, ZERO);
						BL = _mm_unpackhi_epi16(B1, ZERO);
						GL = _mm_slli_epi32(GL, 10);
						RL = _mm_slli_epi32(RL, 20);

						RGBA = _mm_add_epi32(RL, GL);
						RGBA = _mm_add_epi32(RGBA, BL);

						// the algorithm is:
						// 1) [A B C D] => [B A D C]
						// 2) [B A D C] => [D C B A]

						// do first swap
						RGBA = _mm_or_si128( _mm_slli_epi16( RGBA, 8 ),
												_mm_srli_epi16( RGBA, 8 ) ); //swap it
						// do second swap
						RGBA = _mm_or_si128( _mm_slli_epi32( RGBA, 16 ),
												_mm_srli_epi32( RGBA, 16 ) ); //swap it

						_mm_storeu_si128(output_ptr++,RGBA);// Store the second group of eight bytes of RGB values
					}
					break;

				case COLOR_FORMAT_DPX0: //DPX0
					{
						__m128i RL,GL,BL;
						R1 = _mm_srli_epi16(R1, 6); //10bit
						G1 = _mm_srli_epi16(G1, 6);
						B1 = _mm_srli_epi16(B1, 6);

						RL = _mm_unpacklo_epi16(R1, ZERO);
						GL = _mm_unpacklo_epi16(G1, ZERO);
						BL = _mm_unpacklo_epi16(B1, ZERO);
						GL = _mm_slli_epi32(GL, 10);
						RL = _mm_slli_epi32(RL, 20);

						RGBA = _mm_add_epi32(RL, GL);
						RGBA = _mm_add_epi32(RGBA, BL);

						RGBA = _mm_slli_epi32(RGBA, 2);

						// the algorithm is:
						// 1) [A B C D] => [B A D C]
						// 2) [B A D C] => [D C B A]

						// do first swap
						RGBA = _mm_or_si128( _mm_slli_epi16( RGBA, 8 ),
												_mm_srli_epi16( RGBA, 8 ) ); //swap it
						// do second swap
						RGBA = _mm_or_si128( _mm_slli_epi32( RGBA, 16 ),
												_mm_srli_epi32( RGBA, 16 ) ); //swap it

						_mm_storeu_si128(output_ptr++,RGBA);// Store the second group of eight bytes of RGB values


						RL = _mm_unpackhi_epi16(R1, ZERO);
						GL = _mm_unpackhi_epi16(G1, ZERO);
						BL = _mm_unpackhi_epi16(B1, ZERO);
						GL = _mm_slli_epi32(GL, 10);
						RL = _mm_slli_epi32(RL, 20);

						RGBA = _mm_add_epi32(RL, GL);
						RGBA = _mm_add_epi32(RGBA, BL);

						RGBA = _mm_slli_epi32(RGBA, 2);

						// the algorithm is:
						// 1) [A B C D] => [B A D C]
						// 2) [B A D C] => [D C B A]

						// do first swap
						RGBA = _mm_or_si128( _mm_slli_epi16( RGBA, 8 ),
												_mm_srli_epi16( RGBA, 8 ) ); //swap it
						// do second swap
						RGBA = _mm_or_si128( _mm_slli_epi32( RGBA, 16 ),
												_mm_srli_epi32( RGBA, 16 ) ); //swap it

						_mm_storeu_si128(output_ptr++,RGBA);// Store the second group of eight bytes of RGB values
					}
					break;
				case COLOR_FORMAT_RG30: //RG30
				case COLOR_FORMAT_AB10: //AB10
					{
						__m128i RL,GL,BL;

						R1 = _mm_srli_epi16(R1, 6); //10bit
						G1 = _mm_srli_epi16(G1, 6);
						B1 = _mm_srli_epi16(B1, 6);

						RL = _mm_unpacklo_epi16(R1, ZERO);
						GL = _mm_unpacklo_epi16(G1, ZERO);
						BL = _mm_unpacklo_epi16(B1, ZERO);

						GL = _mm_slli_epi32(GL, 10);
						BL = _mm_slli_epi32(BL, 20);

						RGBA = _mm_add_epi32(RL, GL);
						RGBA = _mm_add_epi32(RGBA, BL);
						_mm_storeu_si128(output_ptr++,RGBA);// Store the second group of eight bytes of RGB values


						RL = _mm_unpackhi_epi16(R1, ZERO);
						GL = _mm_unpackhi_epi16(G1, ZERO);
						BL = _mm_unpackhi_epi16(B1, ZERO);

						GL = _mm_slli_epi32(GL, 10);
						BL = _mm_slli_epi32(BL, 20);

						RGBA = _mm_add_epi32(RL, GL);
						RGBA = _mm_add_epi32(RGBA, BL);
						_mm_storeu_si128(output_ptr++,RGBA);// Store the second group of eight bytes of RGB values

					}
					break;

				case COLOR_FORMAT_AR10: //AR10
					{
						__m128i RL,GL,BL;

						R1 = _mm_srli_epi16(R1, 6); //10bit
						G1 = _mm_srli_epi16(G1, 6);
						B1 = _mm_srli_epi16(B1, 6);

						RL = _mm_unpacklo_epi16(R1, ZERO);
						GL = _mm_unpacklo_epi16(G1, ZERO);
						BL = _mm_unpacklo_epi16(B1, ZERO);

						GL = _mm_slli_epi32(GL, 10);
						RL = _mm_slli_epi32(RL, 20);

						RGBA = _mm_add_epi32(RL, GL);
						RGBA = _mm_add_epi32(RGBA, BL);
						_mm_storeu_si128(output_ptr++,RGBA);// Store the second group of eight bytes of RGB values


						RL = _mm_unpackhi_epi16(R1, ZERO);
						GL = _mm_unpackhi_epi16(G1, ZERO);
						BL = _mm_unpackhi_epi16(B1, ZERO);

						GL = _mm_slli_epi32(GL, 10);
						RL = _mm_slli_epi32(RL, 20);

						RGBA = _mm_add_epi32(RL, GL);
						RGBA = _mm_add_epi32(RGBA, BL);
						_mm_storeu_si128(output_ptr++,RGBA);// Store the second group of eight bytes of RGB values

					}
					break;
				}
			}

			// Should have exited the loop at the post processing column
			assert(column == post_column);


			// Process the rest of the row
			for (; column < width; column += 2)
			{
				// Convert to RGB
				int R, G, B;
				int Y1,Y2,U,V;
				PIXEL16U *outptr = (PIXEL16U *)output_row_ptr;

				Y1 = (y_row_ptr[column]);
				U = (u_row_ptr[column/2]);
				Y2 = (y_row_ptr[column + 1]);
				V = (v_row_ptr[column/2]);

				Y1 >>= 1;
				Y2 >>= 1;
				U >>= 1;
				V >>= 1;

				Y1 = Y1 - y_offset;
				Y2 = Y2 - y_offset;
				U = U - 16384;
				V = V - 16384;

				Y1 = Y1 * ymult; // 28-bit
				Y2 = Y2 * ymult;

				R = (Y1                + r_vmult * V + 64) >> 12;
				G = (Y1 -  g_umult * U - g_vmult * V + 128) >> 12;
				B = (Y1 +  b_umult * U + 64) >> 12;

				switch(format)
				{
				case COLOR_FORMAT_B64A: //BGRA64
					outptr[ 4 * column + 0] = SATURATE_16U(B);
					outptr[ 4 * column + 1] = SATURATE_16U(G);
					outptr[ 4 * column + 2] = SATURATE_16U(R);
					outptr[ 4 * column + 3] = 65535;
					break;

				case COLOR_FORMAT_RG48: //RGB48
					outptr[ 3 * column + 0] = SATURATE_16U(R);
					outptr[ 3 * column + 1] = SATURATE_16U(G);
					outptr[ 3 * column + 2] = SATURATE_16U(B);
					break;

				case COLOR_FORMAT_WP13: //WP13
					R>>=3;
					G>>=3;
					B>>=3;
				//	if(R > 32767) R = 32767;  // This shouldn't every be out of range DAN20121026
				//	if(G > 32767) G = 32767;
				//	if(B > 32767) B = 32767;
				//	if(R < -32767) R = -32767;
				//	if(G < -32767) G = -32767;
				//	if(B < -32767) B = -32767;
					((short *)outptr)[3 * column + 0] = (R);
					((short *)outptr)[3 * column + 1] = (G);
					((short *)outptr)[3 * column + 2] = (B);
					break;

				case COLOR_FORMAT_RGB_8PIXEL_PLANAR:
				case COLOR_FORMAT_R210:
				case COLOR_FORMAT_DPX0: //DPX0
				case COLOR_FORMAT_RG30: //RG30
				case COLOR_FORMAT_AB10: //AB10
				case COLOR_FORMAT_AR10: //AR10
				default :
					//TODO all the pixelformats
					//assert(0);
					break;
				}

				// Convert the second set of YCbCr values
				R = (Y2                + r_vmult * V + 64) >> 12;
				G = (Y2 -  g_umult * U - g_vmult * V + 128) >> 12;
				B = (Y2 +  b_umult * U + 64) >> 12;

				switch(format)
				{
				case COLOR_FORMAT_B64A: //BGRA64
					outptr[4 * column + 4] = SATURATE_16U(B);
					outptr[4 * column + 5] = SATURATE_16U(G);
					outptr[4 * column + 6] = SATURATE_16U(R);
					outptr[4 * column + 7] = 65535;
					break;
				case COLOR_FORMAT_RG48: //RGB48
					outptr[3 * column + 3] = SATURATE_16U(R);
					outptr[3 * column + 4] = SATURATE_16U(G);
					outptr[3 * column + 5] = SATURATE_16U(B);
					break;

				case COLOR_FORMAT_WP13: //WP13
					R>>=3;
					G>>=3;
					B>>=3;
				//	if(R > 32767) R = 32767;  // This shouldn't every be out of range DAN20121026
				//	if(G > 32767) G = 32767;
				//	if(B > 32767) B = 32767;
				//	if(R < -32767) R = -32767;
				//	if(G < -32767) G = -32767;
				//	if(B < -32767) B = -32767;
					((short *)outptr)[3 * column + 3] = (R);
					((short *)outptr)[3 * column + 4] = (G);
					((short *)outptr)[3 * column + 5] = (B);
					break;

				case COLOR_FORMAT_RGB_8PIXEL_PLANAR:
				case COLOR_FORMAT_R210:
				case COLOR_FORMAT_DPX0: //DPX0
				case COLOR_FORMAT_RG30: //RG30
				case COLOR_FORMAT_AB10: //AB10
				case COLOR_FORMAT_AR10: //AR10
				default :
					//TODO all the pixelformats
					//assert(0);
					break;
				}
			}

			// Should have exited the loop just after the last column
			assert(column == width);

			// Advance to the next rows in the input and output arrays
			y_row_ptr += y_pitch;
			u_row_ptr += u_pitch;
			v_row_ptr += v_pitch;
			output_row_ptr += output_pitch;
		}
	}
}


/* ---- ConvertYUVRow16uToYUV444_sse2 ---- */
void ConvertYUVRow16uToYUV444_sse2(uint8_t *planar_output[], int planar_pitch[], ROI roi,
						   uint8_t *output_buffer, int output_width, int output_pitch,
						   int format)
{
	int width = roi.width;
	int height = roi.height;

	// Note that this routine is called with the YUV channels in our own
	// internal order so the chroma values have not already been reversed255

	PIXEL16U *y_row_ptr = (PIXEL16U *)planar_output[0];
	PIXEL16U *u_row_ptr = (PIXEL16U *)planar_output[2];		// Reverse the chroma order
	PIXEL16U *v_row_ptr = (PIXEL16U *)planar_output[1];

	int y_pitch = planar_pitch[0]/sizeof(PIXEL16U);
	int u_pitch = planar_pitch[2]/sizeof(PIXEL16U);			// Reverse the chroma order
	int v_pitch = planar_pitch[1]/sizeof(PIXEL16U);

	uint8_t *output_row_ptr = output_buffer;

	// Definitions for optimization
	const int column_step = 16;

	// Column at which post processing must begin
	int post_column = width - (width % column_step);

	{
		int row;

		for (row = 0; row < height; row++)
		{
			int column = 0;


			__m128i *yptr = (__m128i *)y_row_ptr;
			__m128i *uptr = (__m128i *)u_row_ptr;
			__m128i *vptr = (__m128i *)v_row_ptr;

			__m128i *output_ptr = (__m128i *)output_row_ptr;
			int lastu = u_row_ptr[0];
			int lastv = v_row_ptr[0];

			// Load 16 bytes of luma and 8 bytes of each chroma channel
			// to compute and store 3 times 16 = 48 bytes of RGB tuples.

			for (; column < post_column; column += column_step)
			{
				__m128i y1,y2,u,v,u1,u2,v1,v2;

				y1 = _mm_load_si128(yptr++);
				y2 = _mm_load_si128(yptr++);
				u = _mm_load_si128(uptr++);
				v = _mm_load_si128(vptr++);


				// Duplicate the second two chroma values
				u1 = _mm_unpacklo_epi16(u, u);
				v1 = _mm_unpacklo_epi16(v, v);
				{
					__m128i ut,vt;

					ut = _mm_slli_si128(u1, 2);
					ut = _mm_insert_epi16(ut, lastu, 0);
					vt = _mm_slli_si128(v1, 2);
					vt = _mm_insert_epi16(vt, lastv, 0);

					ut = _mm_srli_epi16(ut, 1);
					vt = _mm_srli_epi16(vt, 1);
					u1 = _mm_srli_epi16(u1, 1);
					v1 = _mm_srli_epi16(v1, 1);

					u1 = _mm_adds_epu16(ut, u1);
					v1 = _mm_adds_epu16(vt, v1);
				}

				_mm_storeu_si128(output_ptr++,y1);
				_mm_storeu_si128(output_ptr++,u1);
				_mm_storeu_si128(output_ptr++,v1);

				lastu = _mm_extract_epi16(u, 3);
				lastv = _mm_extract_epi16(v, 3);


				u2 = _mm_unpackhi_epi16(u, u);
				v2 = _mm_unpackhi_epi16(v, v);
				{
					__m128i ut,vt;

					ut = _mm_slli_si128(u2, 2);
					ut = _mm_insert_epi16(ut, lastu, 0);
					vt = _mm_slli_si128(v2, 2);
					vt = _mm_insert_epi16(vt, lastv, 0);

					ut = _mm_srli_epi16(ut, 1);
					vt = _mm_srli_epi16(vt, 1);
					u2 = _mm_srli_epi16(u2, 1);
					v2 = _mm_srli_epi16(v2, 1);

					u2 = _mm_adds_epu16(ut, u2);
					v2 = _mm_adds_epu16(vt, v2);
				}

				_mm_storeu_si128(output_ptr++,y2);
				_mm_storeu_si128(output_ptr++,u2);
				_mm_storeu_si128(output_ptr++,v2);

				lastu = _mm_extract_epi16(u, 7);
				lastv = _mm_extract_epi16(v, 7);
			}

			// Should have exited the loop at the post processing column
			assert(column == post_column);

			// Should have exited the loop just after the last column
			assert(column == width);

			// Advance to the next rows in the input and output arrays
			y_row_ptr += y_pitch;
			u_row_ptr += u_pitch;
			v_row_ptr += v_pitch;
			output_row_ptr += output_pitch;
		}
	}
}


/* ---- ConvertPlanarYUVToYR16_sse2 ---- */
void ConvertPlanarYUVToYR16_sse2(PIXEL *planar_output[], int planar_pitch[], ROI roi,
							uint8_t *output_buffer, int output_width, int output_pitch,
							int format, int colorspace, bool inverted, int precision)
{
	int width = roi.width;
	int height = roi.height;
	int upshift = 16 - precision;// shift to 16 bit unsigned precision

	// Note that the U and v chroma values are swapped
	PIXEL *y_row_ptr = planar_output[0];
	PIXEL *u_row_ptr = planar_output[2];
	PIXEL *v_row_ptr = planar_output[1];

	int y_pitch = planar_pitch[0] / sizeof(PIXEL);
	int u_pitch = planar_pitch[1] / sizeof(PIXEL);
	int v_pitch = planar_pitch[2] / sizeof(PIXEL);

	uint32_t *output_row_ptr = (uint32_t *)output_buffer;
	PIXEL16U *output_row_ptr16U = (PIXEL16U *)output_buffer;

	const int yu64_column_step = 2;


	int row;

	// The output pitch should be a positive number
	assert(output_pitch > 0);
	output_pitch /= sizeof(uint32_t);
	//output_pitch /= ((2 * v210_column_step) / sizeof(uint32_t));

#if 1
	// This routine does not handle inversion
	assert(inverted == false);
#else
	// Should the image be inverted?
	if (inverted) {
		output_row_ptr += (height - 1) * output_pitch;	// Start at the bottom row
		output_pitch = (- output_pitch);				// Negate the pitch to go up
	}
#endif

	// Adjust the width to a multiple of the number of pixels packed into four words
	width -= (width % yu64_column_step);

	for (row = 0; row < height; row++)
	{
		int column = 0;

		//int output_column = 0;

		output_row_ptr16U = (PIXEL16U *)output_row_ptr;

		if(precision == 16)
		{

			PIXEL16U *y_row_ptr16u = (PIXEL16U *)y_row_ptr;
			//PIXEL16U *u_row_ptr16u = (PIXEL16U *)u_row_ptr;
			//PIXEL16U *v_row_ptr16u = (PIXEL16U *)v_row_ptr;

			memcpy(output_row_ptr16U, y_row_ptr16u, width*2);
			output_row_ptr16U += width;
			memcpy(output_row_ptr16U, y_row_ptr16u, width);
			output_row_ptr16U += width>>1;
			memcpy(output_row_ptr16U, y_row_ptr16u, width);
			output_row_ptr16U += width>>1;
		}
		else
		{
			int Uoffset = width+(width>>1);
			int Voffset = width;
			__m128i yy;
			__m128i limiter = _mm_set1_epi16(0x7fff - (1<<(16-upshift))-1);
			int sse2width = (width / 16) * 16;
			int sse2widthchroma = sse2width>>1;

			for (column = 0; column < sse2width; column+=8) //Y
			{
				yy =  _mm_loadu_si128((__m128i *)&y_row_ptr[column]);
				yy = _mm_adds_epi16(yy, limiter);
				yy = _mm_subs_epu16(yy, limiter);
				yy = _mm_slli_epi16(yy,upshift);
				_mm_storeu_si128((__m128i *)&output_row_ptr16U[column], yy);
			}
			for (column = 0; column<sse2widthchroma; column+=8) //U
			{
				yy =  _mm_loadu_si128((__m128i *)&u_row_ptr[column]);
				yy = _mm_adds_epi16(yy, limiter);
				yy = _mm_subs_epu16(yy, limiter);
				yy = _mm_slli_epi16(yy,upshift);
				_mm_storeu_si128((__m128i *)&output_row_ptr16U[Uoffset+column], yy);
			}
			for (column = 0; column<sse2widthchroma; column+=8) //V
			{
				yy =  _mm_loadu_si128((__m128i *)&v_row_ptr[column]);
				yy = _mm_adds_epi16(yy, limiter);
				yy = _mm_subs_epu16(yy, limiter);
				yy = _mm_slli_epi16(yy,upshift);
				_mm_storeu_si128((__m128i *)&output_row_ptr16U[Voffset+column], yy);
			}

			column = sse2width;
			// Process the rest of the column
			for (; column < width; column+=2)
			{
				int y1, y2;
				int u;
				int v;

				// Get the first luma value
				y1 = y_row_ptr[column]<<upshift;
				if(y1 > 0xffff) y1 = 0xffff;
				if(y1 < 0) y1 = 0;
				output_row_ptr16U[column]=y1;

				y2 = y_row_ptr[column+1]<<upshift;
				if(y2 > 0xffff) y2 = 0xffff;
				if(y2 < 0) y2 = 0;
				output_row_ptr16U[column+1]=y2;

				// Get the u chroma value
				u = u_row_ptr[column>>1]<<upshift;
				if(u > 0xffff) u = 0xffff;
				if(u < 0) u = 0;
				output_row_ptr16U[Uoffset+(column>>1)]=u;

				// Get the v chroma value
				v = v_row_ptr[column>>1]<<upshift;
				if(v > 0xffff) v = 0xffff;
				if(v < 0) v = 0;
				output_row_ptr16U[Voffset+(column>>1)]=v;
			}
		}

		// Should have exited the loop just after the last column
		assert(column == width);

		// Advance to the next rows in the input and output images
		y_row_ptr += y_pitch;
		u_row_ptr += u_pitch;
		v_row_ptr += v_pitch;
		output_row_ptr += output_pitch;
	}
}


/* ---- ConvertUnpacked16sRowToPacked8u_sse2 ---- */
void ConvertUnpacked16sRowToPacked8u_sse2(PIXEL **channel_row_ptr, int num_channels,
									 uint8_t *output_ptr, int length, int format)
{
	// Note: This routine swaps the chroma values
	PIXEL16U *y_input_ptr = (PIXEL16U *)channel_row_ptr[0];
	PIXEL16U *u_input_ptr = (PIXEL16U *)channel_row_ptr[2];
	PIXEL16U *v_input_ptr = (PIXEL16U *)channel_row_ptr[1];

	uint8_t *yuv_output_ptr = output_ptr;

	// The scale shift for converting 16-bit pixels to 8-bit pixels
	//const int descale = 8;

	// Start processing at the leftmost column
	int column = 0;


	// Process sixteen values of luma and chroma per loop iteration
	const int column_step = 16;

	// Column at which post processing must begin
	int post_column = length - (length % column_step);

	// Initialize the input pointers into each channel
	__m128i *y_ptr = (__m128i *)y_input_ptr;
	__m128i *u_ptr = (__m128i *)u_input_ptr;
	__m128i *v_ptr = (__m128i *)v_input_ptr;

	// Initialize the output pointer for the packed YUV results
	__m128i *yuv_ptr = (__m128i *)yuv_output_ptr;

	for (; column < post_column; column += column_step)
	{
		//int chroma_column = column/2;

		__m128i y1_epi16;
		__m128i y2_epi16;
		__m128i u1_epi16;
		__m128i v1_epi16;
		__m128i uv_epi16;
		__m128i yuv1_epi16;
		__m128i yuv2_epi16;
		__m128i yuv_epi8;

		// Load eight u chroma values
		u1_epi16 = _mm_load_si128(u_ptr++);

		// Load eight v chroma values
		v1_epi16 = _mm_load_si128(v_ptr++);

		// Load the first eight luma values
		y1_epi16 = _mm_load_si128(y_ptr++);

		// Load the second eight luma values
		y2_epi16 = _mm_load_si128(y_ptr++);
#if 0
		// Reduce the pixel values to eight bits
		u1_epi16 = _mm_srli_epi16(u1_epi16, descale);
		v1_epi16 = _mm_srli_epi16(v1_epi16, descale);
		y1_epi16 = _mm_srli_epi16(y1_epi16, descale);
		y2_epi16 = _mm_srli_epi16(y2_epi16, descale);
#endif
		// Interleave the first four chroma values
		uv_epi16 = _mm_unpacklo_epi16(u1_epi16, v1_epi16);

		// Interleave the first four luma values with the chroma pairs
		yuv1_epi16 = _mm_unpacklo_epi16(y1_epi16, uv_epi16);

		// Interleave the second four luma values with the chroma pairs
		yuv2_epi16 = _mm_unpackhi_epi16(y1_epi16, uv_epi16);

		// Pack the first eight luma and chroma pairs
		yuv_epi8 = _mm_packus_epi16(yuv1_epi16, yuv2_epi16);

		// Store the first eight luma and chroma pairs
		_mm_store_si128(yuv_ptr++, yuv_epi8);

		// Interleave the second four chroma values
		uv_epi16 = _mm_unpackhi_epi16(u1_epi16, v1_epi16);

		if(format == DECODED_FORMAT_UYVY)
		{
			// Interleave the third four luma values with the chroma pairs
			yuv1_epi16 = _mm_unpacklo_epi16(uv_epi16, y2_epi16);

			// Interleave the fourth four luma values with the chroma pairs
			yuv2_epi16 = _mm_unpackhi_epi16(uv_epi16, y2_epi16);

		}
		else
		{
			// Interleave the third four luma values with the chroma pairs
			yuv1_epi16 = _mm_unpacklo_epi16(y2_epi16, uv_epi16);

			// Interleave the fourth four luma values with the chroma pairs
			yuv2_epi16 = _mm_unpackhi_epi16(y2_epi16, uv_epi16);
		}

		// Pack the second eight luma and chroma pairs
		yuv_epi8 = _mm_packus_epi16(yuv1_epi16, yuv2_epi16);

		// Store the second eight luma and chroma pairs
		_mm_store_si128(yuv_ptr++, yuv_epi8);
	}

	// Check that the fast loop terminated at the post processing column
	assert(column == post_column);

	// Need to handle the rest of the conversion outside of the fast loop
	y_input_ptr = (PIXEL16U *)y_ptr;
	u_input_ptr = (PIXEL16U *)u_ptr;
	v_input_ptr = (PIXEL16U *)v_ptr;
	yuv_output_ptr = (uint8_t *)yuv_ptr;


	for (; column < length; column += 2)
	{
		int y1 = *(y_input_ptr++);
		int y2 = *(y_input_ptr++);

		int u = *(u_input_ptr++);
		int v = *(v_input_ptr++);

		if(format == DECODED_FORMAT_UYVY)
		{
			*(yuv_output_ptr++) = SATURATE_8U(u);
			*(yuv_output_ptr++) = SATURATE_8U(y1);
			*(yuv_output_ptr++) = SATURATE_8U(v);
			*(yuv_output_ptr++) = SATURATE_8U(y2);
		}
		else
		{
			*(yuv_output_ptr++) = SATURATE_8U(y1);
			*(yuv_output_ptr++) = SATURATE_8U(u);
			*(yuv_output_ptr++) = SATURATE_8U(y2);
			*(yuv_output_ptr++) = SATURATE_8U(v);
		}
	}
}


/* ---- ConvertUnpacked16sRowToYU64_sse2 ---- */
void ConvertUnpacked16sRowToYU64_sse2(PIXEL **input, int num_channels, uint8_t *output, int width,
								 const int descale, int precision, int format)
{
	// Note: This routine does not swap the chroma values
	PIXEL16U *y_input_ptr = (PIXEL16U *)input[0];
	PIXEL16U *u_input_ptr = (PIXEL16U *)input[1];
	PIXEL16U *v_input_ptr = (PIXEL16U *)input[2];

	unsigned short *yuv_output_ptr = (unsigned short *)output;

	// Left shift for converting intermediate wavelet coefficients into output pixels
	//const int descale = 4;

	int column;


	// Process sixteen values of luma and chroma per loop iteration
	const int column_step = 16;

	// Compute the column where end of row processing must begin
	int post_column = width - (width % column_step);

	// Initialize the input pointers into each channel
	__m128i *y_ptr = (__m128i *)y_input_ptr;
	__m128i *u_ptr = (__m128i *)u_input_ptr;
	__m128i *v_ptr = (__m128i *)v_input_ptr;

	// Initialize the output pointer for the packed YUV results
	__m128i *yuv_ptr = (__m128i *)yuv_output_ptr;


	// Start procesing at the left column
	column = 0;

	if (format == COLOR_FORMAT_V210)
	{
		PIXEL *plane_array[3];
		int plane_pitch[3];
		ROI newroi;
		newroi.width = width;
		newroi.height = 1;

		plane_array[0] = input[0];
		plane_array[1] = input[1];
		plane_array[2] = input[2];

		plane_pitch[0] = 0;
		plane_pitch[1] = 0;
		plane_pitch[2] = 0;

		ConvertYUVStripPlanarToV210(plane_array, plane_pitch, newroi, output,
									width*2, width, format, 0/*colorspace*/, 12);

		return;
	}
	//else YU64


	for (; column < post_column; column += column_step)
	{
		__m128i y1_epi16;
		__m128i y2_epi16;
		__m128i u1_epi16;
		__m128i v1_epi16;
		__m128i uv_epi16;
		__m128i yuv1_epi16;
		__m128i yuv2_epi16;
		//__m128i yuv_epi8;

		// Load eight u chroma values
		u1_epi16 = _mm_load_si128(u_ptr++);

		// Load eight v chroma values
		v1_epi16 = _mm_load_si128(v_ptr++);

		// Load the first eight luma values
		y1_epi16 = _mm_load_si128(y_ptr++);

		// Load the second eight luma values
		y2_epi16 = _mm_load_si128(y_ptr++);

		// Expand the pixel values to 16 bits
		u1_epi16 = _mm_slli_epi16(u1_epi16, descale);
		v1_epi16 = _mm_slli_epi16(v1_epi16, descale);
		y1_epi16 = _mm_slli_epi16(y1_epi16, descale);
		y2_epi16 = _mm_slli_epi16(y2_epi16, descale);

		// Interleave the first four chroma values
		uv_epi16 = _mm_unpacklo_epi16(u1_epi16, v1_epi16);

		// Interleave the first four luma values with the chroma pairs
		yuv1_epi16 = _mm_unpacklo_epi16(y1_epi16, uv_epi16);

		// Store the first group of 16-bit luma and chroma
		_mm_store_si128(yuv_ptr++, yuv1_epi16);

		// Interleave the second four luma values with the chroma pairs
		yuv2_epi16 = _mm_unpackhi_epi16(y1_epi16, uv_epi16);

		// Store the second group of 16-bit luma and chroma
		_mm_store_si128(yuv_ptr++, yuv2_epi16);

		// Pack the first eight luma and chroma pairs
		//yuv_epi8 = _mm_packus_epi16(yuv1_epi16, yuv2_epi16);

		// Store the first eight luma and chroma pairs
		//_mm_store_si128(yuv_ptr++, yuv_epi8);

		// Interleave the second four chroma values
		uv_epi16 = _mm_unpackhi_epi16(u1_epi16, v1_epi16);

		// Interleave the third four luma values with the chroma pairs
		yuv1_epi16 = _mm_unpacklo_epi16(y2_epi16, uv_epi16);

		// Store the third group of 16-bit luma and chroma
		_mm_store_si128(yuv_ptr++, yuv1_epi16);

		// Interleave the fourth four luma values with the chroma pairs
		yuv2_epi16 = _mm_unpackhi_epi16(y2_epi16, uv_epi16);

		// Store the fourth group of 16-bit luma and chroma
		_mm_store_si128(yuv_ptr++, yuv2_epi16);

		// Pack the second eight luma and chroma pairs
		//yuv_epi8 = _mm_packus_epi16(yuv1_epi16, yuv2_epi16);

		// Store the second eight luma and chroma pairs
		//_mm_store_si128(yuv_ptr++, yuv_epi8);
	}

	// Should have terminated the loop at the post processing column
	assert(column == post_column);

	// Set the output pointer to the rest of the row of packed YUV
	yuv_output_ptr = (unsigned short *)yuv_ptr;


	// Handle end of row processing for the remaining columns
	assert((width % 2) == 0);
	for (; column < width; column += 2)
	{
		int chroma_column = column / 2;

		int y1 = y_input_ptr[column];
		int y2 = y_input_ptr[column + 1];

		int u = u_input_ptr[chroma_column];
		int v = v_input_ptr[chroma_column];

		// Descale the luma and chroma values
		y1 <<= descale;
		y2 <<= descale;
		u  <<= descale;
		v  <<= descale;

		*(yuv_output_ptr++) = y1;
		*(yuv_output_ptr++) = u;
		*(yuv_output_ptr++) = y2;
		*(yuv_output_ptr++) = v;
	}
}


/* ---- ConvertUnpacked16sRowToB64A_sse2 ---- */
void ConvertUnpacked16sRowToB64A_sse2(PIXEL **input_plane, int num_channels,
								 uint8_t *output, int width,
								 const int descale, int precision)
{
	PIXEL *r_input_ptr = input_plane[1];
	PIXEL *g_input_ptr = input_plane[0];
	PIXEL *b_input_ptr = input_plane[2];
	PIXEL *a_input_ptr = input_plane[3];

	PIXEL16U *argb_output_ptr = (PIXEL16U *)output;

	const unsigned short alpha = USHRT_MAX;

	// Left shift for converting intermediate wavelet coefficients into output pixels
	const int shift = 16 - precision - descale;
	//const int shift = 2;

	const int rgb_max = USHRT_MAX;

	// Clamp the RGB values to 14 bits using saturated addition to 15 bits
	const int clamp = 0x7FFF - 0x3FFF;

	int column;

	

	//alpha_Companded likely doesn't set as the is not does to go through Convert4444LinesToOutput


	// Process eight ARGB tuples per loop iteration
	const int column_step = 8;

	// Compute the column where end of row processing must begin
	int post_column = width - (width % column_step);

	// Initialize the input pointers into each channel
	__m128i *r_ptr = (__m128i *)r_input_ptr;
	__m128i *g_ptr = (__m128i *)g_input_ptr;
	__m128i *b_ptr = (__m128i *)b_input_ptr;
	__m128i *a_ptr = (__m128i *)a_input_ptr;

	// Initialize the output pointer for the packed YUV results
	__m128i *argb_ptr = (__m128i *)argb_output_ptr;

	// Use a default value for the alpha channel
	__m128i a_epi16 = _mm_set1_epi16(alpha);

	__m128i clamp_epi16 = _mm_set1_epi16(clamp);
	__m128i limiterRGB = _mm_set1_epi16(0x7fff - 0x0fff);


	// The amount of left shift should be zero
	//assert(shift == 0);

	// Start processing at the left column
	column = 0;


	for (; column < post_column; column += column_step)
	{
		__m128i r_epi16;
		__m128i g_epi16;
		__m128i b_epi16;

		__m128i ar_epi16;
		__m128i gb_epi16;
		__m128i argb_epi16;

		// Load eight values from each channel
		r_epi16 = _mm_load_si128(r_ptr++);
		g_epi16 = _mm_load_si128(g_ptr++);
		b_epi16 = _mm_load_si128(b_ptr++);

		// Clamp the values to 14 bits
		r_epi16 = _mm_adds_epi16(r_epi16, clamp_epi16);
		g_epi16 = _mm_adds_epi16(g_epi16, clamp_epi16);
		b_epi16 = _mm_adds_epi16(b_epi16, clamp_epi16);

		r_epi16 = _mm_subs_epu16(r_epi16, clamp_epi16);
		g_epi16 = _mm_subs_epu16(g_epi16, clamp_epi16);
		b_epi16 = _mm_subs_epu16(b_epi16, clamp_epi16);

		// Expand the pixel values to 16 bits
		r_epi16 = _mm_slli_epi16(r_epi16, shift);
		g_epi16 = _mm_slli_epi16(g_epi16, shift);
		b_epi16 = _mm_slli_epi16(b_epi16, shift);

		if(num_channels == 4)
		{
			a_epi16 = _mm_load_si128(a_ptr++);
			a_epi16 = _mm_adds_epi16(a_epi16, clamp_epi16);
			a_epi16 = _mm_subs_epu16(a_epi16, clamp_epi16);
			a_epi16 = _mm_slli_epi16(a_epi16, shift);
			
			//12-bit SSE calibrated code
			a_epi16 = _mm_srli_epi16(a_epi16, 4); //12-bit

			a_epi16 = _mm_subs_epu16(a_epi16, _mm_set1_epi16(alphacompandDCoffset)); //12-bit  -16
			a_epi16 = _mm_slli_epi16(a_epi16, 3);  //15-bit
			a_epi16 = _mm_mulhi_epi16(a_epi16, _mm_set1_epi16(alphacompandGain));//12-bit
			a_epi16 = _mm_adds_epi16(a_epi16, limiterRGB); //12-bit limit
			a_epi16 = _mm_subs_epu16(a_epi16, limiterRGB);

			a_epi16 = _mm_slli_epi16(a_epi16, 4); //16-bit

		}

		// Interleave the first four alpha and red values
		ar_epi16 = _mm_unpacklo_epi16(a_epi16, r_epi16);

		// Interleave the first four green and blue values
		gb_epi16 = _mm_unpacklo_epi16(g_epi16, b_epi16);

		// Interleave and store the first pair of ARGB tuples
		argb_epi16 = _mm_unpacklo_epi32(ar_epi16, gb_epi16);
		_mm_store_si128(argb_ptr++, argb_epi16);

		// Interleave and store the second pair of ARGB tuples
		argb_epi16 = _mm_unpackhi_epi32(ar_epi16, gb_epi16);
		_mm_store_si128(argb_ptr++, argb_epi16);

		// Interleave the second four alpha and red values
		ar_epi16 = _mm_unpackhi_epi16(a_epi16, r_epi16);

		// Interleave the second four green and blue values
		gb_epi16 = _mm_unpackhi_epi16(g_epi16, b_epi16);

		// Interleave and store the third pair of ARGB tuples
		argb_epi16 = _mm_unpacklo_epi32(ar_epi16, gb_epi16);
		_mm_store_si128(argb_ptr++, argb_epi16);

		// Interleave and store the fourth pair of ARGB tuples
		argb_epi16 = _mm_unpackhi_epi32(ar_epi16, gb_epi16);
		_mm_store_si128(argb_ptr++, argb_epi16);
	}

	// Should have terminated the loop at the post processing column
	assert(column == post_column);

	// Set the output pointer to the rest of the row of packed YUV
	argb_output_ptr = (unsigned short *)argb_ptr;


	// Handle end of row processing for the remaining columns
	for (; column < width; column++)
	{
		int r = r_input_ptr[column];
		int g = g_input_ptr[column];
		int b = b_input_ptr[column];
		int a = a_input_ptr[column];

		// Descale the values
		r <<= shift;
		g <<= shift;
		b <<= shift;

		if (r < 0) r = 0; else if (r > rgb_max) r = rgb_max;
		if (g < 0) g = 0; else if (g > rgb_max) g = rgb_max;
		if (b < 0) b = 0; else if (b > rgb_max) b = rgb_max;

		if(num_channels == 4)
		{
			a <<= shift;
			
			a >>= 4; //12-bit
			a -= alphacompandDCoffset;
			a <<= 3; //15-bit
			a *= alphacompandGain;
			a >>= 16; //12-bit
			a <<= 4; // 16-bit;
			if (a < 0) a = 0; else if (a > rgb_max) a = rgb_max;
		}
		else
		{
			a = alpha;
		}


		*(argb_output_ptr++) = a;
		*(argb_output_ptr++) = r;
		*(argb_output_ptr++) = g;
		*(argb_output_ptr++) = b;
	}
}


/* ---- ConvertUnpacked16sRowToRGB30_sse2 ---- */
void ConvertUnpacked16sRowToRGB30_sse2(PIXEL **input_plane, int num_channels,
								 uint8_t *output, int width,
								 const int descale, int precision, int format, int colorspace)
{
	PIXEL *r_input_ptr = input_plane[1];
	PIXEL *g_input_ptr = input_plane[0];
	PIXEL *b_input_ptr = input_plane[2];

	unsigned int *argb_output_ptr = (unsigned int *)output;

	//const unsigned short alpha = USHRT_MAX;

	// Left shift for converting intermediate wavelet coefficients into output pixels
	const int shift = 16 - precision - descale;
	//const int shift = 2;

	const int rgb_max = USHRT_MAX;

	// Clamp the RGB values to 14 bits using saturated addition to 15 bits
	const int clamp = 0x7FFF - 0x3FFF;

	int column;


	// Process eight ARGB tuples per loop iteration
	const int column_step = 8;

	// Compute the column where end of row processing must begin
	int post_column = width - (width % column_step);

	// Initialize the input pointers into each channel
	__m128i *r_ptr = (__m128i *)r_input_ptr;
	__m128i *g_ptr = (__m128i *)g_input_ptr;
	__m128i *b_ptr = (__m128i *)b_input_ptr;

	// Initialize the output pointer for the packed YUV results
	__m128i *argb_ptr = (__m128i *)argb_output_ptr;
	
	__m128i clamp_epi16 = _mm_set1_epi16(clamp);
	__m128i zero128 = _mm_setzero_si128();


	// The amount of left shift should be zero
	//assert(shift == 0);

	// Start processing at the left column
	column = 0;


	for (; column < post_column; column += column_step)
	{
		__m128i r_epi16;
		__m128i g_epi16;
		__m128i b_epi16;
		
		__m128i rr_epi32;
		__m128i gg_epi32;
		__m128i bb_epi32;

		// Load eight values from each channel
		r_epi16 = _mm_load_si128(r_ptr++);
		g_epi16 = _mm_load_si128(g_ptr++);
		b_epi16 = _mm_load_si128(b_ptr++);

		// Clamp the values to 14 bits
		r_epi16 = _mm_adds_epi16(r_epi16, clamp_epi16);
		g_epi16 = _mm_adds_epi16(g_epi16, clamp_epi16);
		b_epi16 = _mm_adds_epi16(b_epi16, clamp_epi16);

		r_epi16 = _mm_subs_epu16(r_epi16, clamp_epi16);
		g_epi16 = _mm_subs_epu16(g_epi16, clamp_epi16);
		b_epi16 = _mm_subs_epu16(b_epi16, clamp_epi16);

		// Expand the pixel values to 16 bits
		r_epi16 = _mm_slli_epi16(r_epi16, shift);
		g_epi16 = _mm_slli_epi16(g_epi16, shift);
		b_epi16 = _mm_slli_epi16(b_epi16, shift);

		// Expand the pixel values to 10 bits
		r_epi16 = _mm_srli_epi16(r_epi16, 6);
		g_epi16 = _mm_srli_epi16(g_epi16, 6);
		b_epi16 = _mm_srli_epi16(b_epi16, 6);

		// Interleave the first four blue and green values
		rr_epi32 = _mm_unpacklo_epi16(r_epi16, zero128);
		gg_epi32 = _mm_unpacklo_epi16(g_epi16, zero128);
		bb_epi32 = _mm_unpacklo_epi16(b_epi16, zero128);

		//r210 bswap(R10G10B10A2)
		//RG30 A2B10G10R10
		switch(format)
		{
		case DECODED_FORMAT_RG30:
		case DECODED_FORMAT_AB10:
			gg_epi32 = _mm_slli_epi32(gg_epi32, 10);
			bb_epi32 = _mm_slli_epi32(bb_epi32, 20);

			rr_epi32 = _mm_add_epi32(rr_epi32, gg_epi32);
			rr_epi32 = _mm_add_epi32(rr_epi32, bb_epi32);

			_mm_store_si128(argb_ptr++, rr_epi32);

			rr_epi32 = _mm_unpackhi_epi16(r_epi16, zero128);
			gg_epi32 = _mm_unpackhi_epi16(g_epi16, zero128);
			bb_epi32 = _mm_unpackhi_epi16(b_epi16, zero128);

			gg_epi32 = _mm_slli_epi32(gg_epi32, 10);
			bb_epi32 = _mm_slli_epi32(bb_epi32, 20);

			rr_epi32 = _mm_add_epi32(rr_epi32, gg_epi32);
			rr_epi32 = _mm_add_epi32(rr_epi32, bb_epi32);

			_mm_store_si128(argb_ptr++, rr_epi32);
			break;

		case DECODED_FORMAT_R210:
			gg_epi32 = _mm_slli_epi32(gg_epi32, 10);
			rr_epi32 = _mm_slli_epi32(rr_epi32, 20);

			rr_epi32 = _mm_add_epi32(rr_epi32, gg_epi32);
			rr_epi32 = _mm_add_epi32(rr_epi32, bb_epi32);

			// the algorithm is:
			// 1) [A B C D] => [B A D C]
			// 2) [B A D C] => [D C B A]

			// do first swap
			rr_epi32 = _mm_or_si128( _mm_slli_epi16( rr_epi32, 8 ),
									_mm_srli_epi16( rr_epi32, 8 ) ); //swap it
			// do second swap
			rr_epi32 = _mm_or_si128( _mm_slli_epi32( rr_epi32, 16 ),
									_mm_srli_epi32( rr_epi32, 16 ) ); //swap it

			_mm_store_si128(argb_ptr++, rr_epi32);


			rr_epi32 = _mm_unpackhi_epi16(r_epi16, zero128);
			gg_epi32 = _mm_unpackhi_epi16(g_epi16, zero128);
			bb_epi32 = _mm_unpackhi_epi16(b_epi16, zero128);


			gg_epi32 = _mm_slli_epi32(gg_epi32, 10);
			rr_epi32 = _mm_slli_epi32(rr_epi32, 20);

			rr_epi32 = _mm_add_epi32(rr_epi32, gg_epi32);
			rr_epi32 = _mm_add_epi32(rr_epi32, bb_epi32);

			// the algorithm is:
			// 1) [A B C D] => [B A D C]
			// 2) [B A D C] => [D C B A]

			// do first swap
			rr_epi32 = _mm_or_si128( _mm_slli_epi16( rr_epi32, 8 ),
									_mm_srli_epi16( rr_epi32, 8 ) ); //swap it
			// do second swap
			rr_epi32 = _mm_or_si128( _mm_slli_epi32( rr_epi32, 16 ),
									_mm_srli_epi32( rr_epi32, 16 ) ); //swap it

			_mm_store_si128(argb_ptr++, rr_epi32);
			break;

		case DECODED_FORMAT_DPX0:
			gg_epi32 = _mm_slli_epi32(gg_epi32, 10);
			rr_epi32 = _mm_slli_epi32(rr_epi32, 20);

			rr_epi32 = _mm_add_epi32(rr_epi32, gg_epi32);
			rr_epi32 = _mm_add_epi32(rr_epi32, bb_epi32);

			rr_epi32 = _mm_slli_epi32(rr_epi32, 2);

			// the algorithm is:
			// 1) [A B C D] => [B A D C]
			// 2) [B A D C] => [D C B A]

			// do first swap
			rr_epi32 = _mm_or_si128( _mm_slli_epi16( rr_epi32, 8 ),
									_mm_srli_epi16( rr_epi32, 8 ) ); //swap it
			// do second swap
			rr_epi32 = _mm_or_si128( _mm_slli_epi32( rr_epi32, 16 ),
									_mm_srli_epi32( rr_epi32, 16 ) ); //swap it

			_mm_store_si128(argb_ptr++, rr_epi32);


			rr_epi32 = _mm_unpackhi_epi16(r_epi16, zero128);
			gg_epi32 = _mm_unpackhi_epi16(g_epi16, zero128);
			bb_epi32 = _mm_unpackhi_epi16(b_epi16, zero128);


			gg_epi32 = _mm_slli_epi32(gg_epi32, 10);
			rr_epi32 = _mm_slli_epi32(rr_epi32, 20);

			rr_epi32 = _mm_add_epi32(rr_epi32, gg_epi32);
			rr_epi32 = _mm_add_epi32(rr_epi32, bb_epi32);

			rr_epi32 = _mm_slli_epi32(rr_epi32, 2);

			// the algorithm is:
			// 1) [A B C D] => [B A D C]
			// 2) [B A D C] => [D C B A]

			// do first swap
			rr_epi32 = _mm_or_si128( _mm_slli_epi16( rr_epi32, 8 ),
									_mm_srli_epi16( rr_epi32, 8 ) ); //swap it
			// do second swap
			rr_epi32 = _mm_or_si128( _mm_slli_epi32( rr_epi32, 16 ),
									_mm_srli_epi32( rr_epi32, 16 ) ); //swap it

			_mm_store_si128(argb_ptr++, rr_epi32);
			break;

		case DECODED_FORMAT_AR10:
			rr_epi32 = _mm_slli_epi32(rr_epi32, 20);
			gg_epi32 = _mm_slli_epi32(gg_epi32, 10);

			rr_epi32 = _mm_add_epi32(rr_epi32, gg_epi32);
			rr_epi32 = _mm_add_epi32(rr_epi32, bb_epi32);

			_mm_store_si128(argb_ptr++, rr_epi32);

			rr_epi32 = _mm_unpackhi_epi16(r_epi16, zero128);
			gg_epi32 = _mm_unpackhi_epi16(g_epi16, zero128);
			bb_epi32 = _mm_unpackhi_epi16(b_epi16, zero128);

			rr_epi32 = _mm_slli_epi32(rr_epi32, 20);
			gg_epi32 = _mm_slli_epi32(gg_epi32, 10);

			rr_epi32 = _mm_add_epi32(rr_epi32, gg_epi32);
			rr_epi32 = _mm_add_epi32(rr_epi32, bb_epi32);

			_mm_store_si128(argb_ptr++, rr_epi32);
			break;
		default:
			assert(0); //unknown format
			break;
		}
	}

	// Should have terminated the loop at the post processing column
	assert(column == post_column);

	// Set the output pointer to the rest of the row of packed YUV
	argb_output_ptr = (unsigned int *)argb_ptr;


	// Handle end of row processing for the remaining columns
	for (; column < width; column++)
	{
		int rgb = 0;
		int r = r_input_ptr[column];
		int g = g_input_ptr[column];
		int b = b_input_ptr[column];

		// Descale the values
		r <<= shift;
		g <<= shift;
		b <<= shift;

		if (r < 0) r = 0; else if (r > rgb_max) r = rgb_max;
		if (g < 0) g = 0; else if (g > rgb_max) g = rgb_max;
		if (b < 0) b = 0; else if (b > rgb_max) b = rgb_max;

		r >>= 6; // 10-bit
		g >>= 6; // 10-bit
		b >>= 6; // 10-bit



		switch(format)
		{
		case DECODED_FORMAT_RG30:
		case DECODED_FORMAT_AB10:
			b <<= 20;
			g <<= 10;
			rgb |= r;
			rgb |= g;
			rgb |= b;

			*(argb_output_ptr++) = rgb;
			break;
		case DECODED_FORMAT_AR10:
			r <<= 20;
			g <<= 10;
			b <<= 0;
			rgb |= r;
			rgb |= g;
			rgb |= b;

			*(argb_output_ptr++) = (rgb);
			break;
		case DECODED_FORMAT_R210:
			r <<= 20;
			g <<= 10;
			//b <<= 0;
			rgb |= r;
			rgb |= g;
			rgb |= b;

			*(argb_output_ptr++) = SwapInt32(rgb);
			break;
		case DECODED_FORMAT_DPX0:
			r <<= 22;
			g <<= 12;
			b <<= 2;
			rgb |= r;
			rgb |= g;
			rgb |= b;

			*(argb_output_ptr++) = SwapInt32(rgb);
			break;
		}
	}
}


/* ---- ConvertUnpacked16sRowToRGBA64_sse2 ---- */
void ConvertUnpacked16sRowToRGBA64_sse2(PIXEL **input_plane, int num_channels,
								 uint8_t *output, int width,
								 const int descale, int precision)
{
	PIXEL *r_input_ptr = input_plane[1];
	PIXEL *g_input_ptr = input_plane[0];
	PIXEL *b_input_ptr = input_plane[2];
	PIXEL *a_input_ptr = input_plane[3];

	PIXEL16U *rgba_output_ptr = (PIXEL16U *)output;

	const unsigned short alpha = USHRT_MAX;

	// Left shift for converting intermediate wavelet coefficients into output pixels
	const int shift = 16 - precision - descale;
	//const int shiftTo12 = 12 - precision - descale;
	//const int shift = 2;

	const int rgb_max = USHRT_MAX;

	// Clamp the RGB values to 14 bits using saturated addition to 15 bits
	const int clamp = 0x7FFF - 0x3FFF;

	int column;


	// Process eight ARGB tuples per loop iteration
	const int column_step = 8;

	// Compute the column where end of row processing must begin
	int post_column = width - (width % column_step);

	// Initialize the input pointers into each channel
	__m128i *r_ptr = (__m128i *)r_input_ptr;
	__m128i *g_ptr = (__m128i *)g_input_ptr;
	__m128i *b_ptr = (__m128i *)b_input_ptr;
	__m128i *a_ptr = (__m128i *)a_input_ptr;

	// Initialize the output pointer for the packed YUV results
	__m128i *rgba_ptr = (__m128i *)rgba_output_ptr;

	// Use a default value for the alpha channel
	__m128i a_epi16 = _mm_set1_epi16(alpha);

	__m128i clamp_epi16 = _mm_set1_epi16(clamp);


	// The amount of left shift should be zero
	//assert(shift == 0);

	//alpha_Companded likely doesn't set as the is not does to go through Convert4444LinesToOutput

	// Start processing at the left column
	column = 0;


	for (; column < post_column; column += column_step)
	{
		__m128i r_epi16;
		__m128i g_epi16;
		__m128i b_epi16;

		__m128i rg_epi16;
		__m128i ba_epi16;
		__m128i rgba_epi16;

		// Load eight values from each channel
		r_epi16 = _mm_load_si128(r_ptr++);
		g_epi16 = _mm_load_si128(g_ptr++);
		b_epi16 = _mm_load_si128(b_ptr++);
		if(num_channels == 4)
		{
			a_epi16 = _mm_load_si128(a_ptr++);


		//	if(shift == 8)
			{
				// Remove the alpha encoding curve.

				if(shift < 8)
					a_epi16 = _mm_srai_epi16(a_epi16, 8-shift);

				/*
				//a -= 16;
				a_epi16 = _mm_subs_epu16(a_epi16, _mm_set1_epi16(16));
				//a <<= 8;
				a_epi16 = _mm_slli_epi16(a_epi16, 8);
				//a += 111;
				a_epi16 = _mm_adds_epu16(a_epi16, _mm_set1_epi16(111));
				a_epi16 = _mm_srli_epi16(a_epi16, 1);
				//a /= 223; // * high 294
				a_epi16 = _mm_mulhi_epi16(a_epi16, _mm_set1_epi16(588));
				*/

				//12-bit SSE calibrated code
				a_epi16 = _mm_slli_epi16(a_epi16, 4); //12-bit
				a_epi16 = _mm_subs_epu16(a_epi16, _mm_set1_epi16(alphacompandDCoffset)); //12-bit  -16
				a_epi16 = _mm_slli_epi16(a_epi16, 3);  //15-bit
				a_epi16 = _mm_mulhi_epi16(a_epi16, _mm_set1_epi16(alphacompandGain));//12-bit
				a_epi16 = _mm_srai_epi16(a_epi16, 4); //8-bit

				if(shift < 8)
					a_epi16 = _mm_slli_epi16(a_epi16, 8-shift);
			}
		//	else
		//	{
		//		assert(0);
		//	}
		}

		// Clamp the values to 14 bits
		r_epi16 = _mm_adds_epi16(r_epi16, clamp_epi16);
		g_epi16 = _mm_adds_epi16(g_epi16, clamp_epi16);
		b_epi16 = _mm_adds_epi16(b_epi16, clamp_epi16);
		a_epi16 = _mm_adds_epi16(a_epi16, clamp_epi16);

		r_epi16 = _mm_subs_epu16(r_epi16, clamp_epi16);
		g_epi16 = _mm_subs_epu16(g_epi16, clamp_epi16);
		b_epi16 = _mm_subs_epu16(b_epi16, clamp_epi16);
		a_epi16 = _mm_subs_epu16(a_epi16, clamp_epi16);

		// Expand the pixel values to 16 bits
		r_epi16 = _mm_slli_epi16(r_epi16, shift);
		g_epi16 = _mm_slli_epi16(g_epi16, shift);
		b_epi16 = _mm_slli_epi16(b_epi16, shift);
		a_epi16 = _mm_slli_epi16(a_epi16, shift);

		// Interleave the first four red and green values
		rg_epi16 = _mm_unpacklo_epi16(r_epi16, g_epi16);

		// Interleave the first four blue and alpha values
		ba_epi16 = _mm_unpacklo_epi16(b_epi16, a_epi16);

		// Interleave and store the first pair of RGBA tuples
		rgba_epi16 = _mm_unpacklo_epi32(rg_epi16, ba_epi16);
		_mm_store_si128(rgba_ptr++, rgba_epi16);

		// Interleave and store the second pair of RGBA tuples
		rgba_epi16 = _mm_unpackhi_epi32(rg_epi16, ba_epi16);
		_mm_store_si128(rgba_ptr++, rgba_epi16);

		// Interleave the second four red and green values
		rg_epi16 = _mm_unpackhi_epi16(r_epi16, g_epi16);

		// Interleave the second four blue and alpha values
		ba_epi16 = _mm_unpackhi_epi16(b_epi16, a_epi16);

		// Interleave and store the third pair of RGBA tuples
		rgba_epi16 = _mm_unpacklo_epi32(rg_epi16, ba_epi16);
		_mm_store_si128(rgba_ptr++, rgba_epi16);

		// Interleave and store the fourth pair of RGBA tuples
		rgba_epi16 = _mm_unpackhi_epi32(rg_epi16, ba_epi16);
		_mm_store_si128(rgba_ptr++, rgba_epi16);
	}

	// Should have terminated the loop at the post processing column
	assert(column == post_column);

	// Set the output pointer to the rest of the row of packed YUV
	rgba_output_ptr = (unsigned short *)rgba_ptr;


	// Handle end of row processing for the remaining columns
	for (; column < width; column++)
	{
		int r = r_input_ptr[column];
		int g = g_input_ptr[column];
		int b = b_input_ptr[column];
		int a = alpha;

		// Descale the values
		r <<= shift;
		g <<= shift;
		b <<= shift;

		if (r < 0) r = 0; else if (r > rgb_max) r = rgb_max;
		if (g < 0) g = 0; else if (g > rgb_max) g = rgb_max;
		if (b < 0) b = 0; else if (b > rgb_max) b = rgb_max;

		if(num_channels == 4)
		{
			a = a_input_ptr[column];

			if(shift == 8)
			{
				// Remove the alpha encoding curve.
				//a -= 16;
				//a <<= 8;
				//a += 111;
				//a /= 223;
				
				//12-bit SSE calibrated code
				//a2_output_epi16 = _mm_slli_epi16(a2_output_epi16, 4); // 12-bit
				//a2_output_epi16 = _mm_subs_epu16(a2_output_epi16, _mm_set1_epi16(alphacompandDCoffset)); //12-bit  -16
				//a2_output_epi16 = _mm_slli_epi16(a2_output_epi16, 3);  //15-bit
				//a2_output_epi16 = _mm_mulhi_epi16(a2_output_epi16, _mm_set1_epi16(alphacompandGain));
				//a2_output_epi16 = _mm_srai_epi16(a2_output_epi16, 4); // 8-bit

				a <<= 4; //12-bit
				a -= alphacompandDCoffset;
				a <<= 3; //15-bit
				a *= alphacompandGain;
				a >>= 16; //12-bit
				a >>= 4; // 8-bit;
			}
			else
			{
				assert(0);
			}

			a <<= shift;

			if (a < 0) a = 0; else if (a > rgb_max) a = rgb_max;
		}

		*(rgba_output_ptr++) = r;
		*(rgba_output_ptr++) = g;
		*(rgba_output_ptr++) = b;
		*(rgba_output_ptr++) = a;
	}
}


/* ---- ConvertRGB2YUV_sse2 ---- */
void ConvertRGB2YUV_sse2(PIXEL *rlineptr, PIXEL *glineptr, PIXEL *blineptr,
					int pitchr, int pitchg, int pitchb,
					uint8_t *output_image,		// Row of reconstructed results
					int output_pitch,		// Distance between rows in bytes
					int width,
					int height,
					int precision,
					int color_space,
					int format)
{
	//int num_channels = CODEC_NUM_CHANNELS;

	uint8_t *output = output_image;

	// Process 16 r,g,b coefficients per loop iteration
	const int column_step = 16;

	// Need to process two luma coefficients up to the last column to allow for chroma output
	const int last_column = width;
	int post_column = last_column - (last_column % column_step);

	// Need at least four luma values of border processing up to the last column
	//const int post_border = 2;

	int row;

	// Compute the amount of scaling required to reduce the output precision
	int descale_shift = (precision - 8);

	int shift = 8;

	float fy_rmult,fy_gmult,fy_bmult,fy_offset;
	float fu_rmult,fu_gmult,fu_bmult,fu_offset;
	float fv_rmult,fv_gmult,fv_bmult,fv_offset;
	const float rgb2yuv709[3][4] =
	{
        {0.183f, 0.614f, 0.062f, 16.0f/255.0f},
        {-0.101f,-0.338f, 0.439f, 128.0f/255.0f},
        {0.439f,-0.399f,-0.040f, 128.0f/255.0f}
	};
	const float rgb2yuv601[3][4] =
	{
        {0.257f, 0.504f, 0.098f, 16.0f/255.0f},
        {-0.148f,-0.291f, 0.439f, 128.0f/255.0f},
        {0.439f,-0.368f,-0.071f, 128.0f/255.0f}
	};
	const float rgb2yuvVS601[3][4] =
	{
        {0.299f,0.587f,0.114f,0},
        {-0.172f,-0.339f,0.511f,128.0f/255.0f},
        {0.511f,-0.428f,-0.083f,128.0f/255.0f}
	};
	const float rgb2yuvVS709[3][4] =
	{
        {0.213f,0.715f,0.072f,0},
        {-0.117f,-0.394f,0.511f,128.0f/255.0f},
        {0.511f,-0.464f,-0.047f,128.0f/255.0f}
	};

	float rgb2yuv[3][4];
	float scale;

	switch(color_space & COLORSPACE_MASK)
	{
	case COLOR_SPACE_CG_601:
		memcpy(rgb2yuv, rgb2yuv601, 12*sizeof(float));
		break;
	default: assert(0);
	case COLOR_SPACE_CG_709:
		memcpy(rgb2yuv, rgb2yuv709, 12*sizeof(float));
		break;
	case COLOR_SPACE_VS_601:
		memcpy(rgb2yuv, rgb2yuvVS601, 12*sizeof(float));
		break;
	case COLOR_SPACE_VS_709:
		memcpy(rgb2yuv, rgb2yuvVS709, 12*sizeof(float));
		break;
	}

	scale = 64.0;

	fy_rmult = ((rgb2yuv[0][0]) * scale);
	fy_gmult = ((rgb2yuv[0][1]) * scale);
	fy_bmult = ((rgb2yuv[0][2]) * scale);
	fy_offset= ((rgb2yuv[0][3]) * 16384.0f);

	fu_rmult = ((rgb2yuv[1][0]) * scale);
	fu_gmult = ((rgb2yuv[1][1]) * scale);
	fu_bmult = ((rgb2yuv[1][2]) * scale);
	fu_offset= ((rgb2yuv[1][3]) * 16384.0f);

	fv_rmult = ((rgb2yuv[2][0]) * scale);
	fv_gmult = ((rgb2yuv[2][1]) * scale);
	fv_bmult = ((rgb2yuv[2][2]) * scale);
	fv_offset= ((rgb2yuv[2][3]) * 16384.0f);

	shift-=2;

	// Adjust the end of the fast loop if necessary for border processing
	//if (post_column > (last_column - post_border))  // DAN08112004 - ignore end row calc -- use SSE to edge.
	//	post_column -= column_step;

	// Check that there is enough margin to accommodate border processing
//	assert(post_column <= (last_column - post_border));

	// Process each row of the strip


	for (row = 0; row < height; row++)
	{
		// The fast loop merges values from different phases to allow aligned stores
		__m128i *outptr;

		const __m128i mask_epi32 = _mm_set1_epi32(0xffff);

		__m128i limiterRGB = _mm_set1_epi16(0x7fff - 0x00ff);
		__m128i limiter = _mm_set1_epi16(0x7fff - 0x3fff);

		// Start processing at the beginning of the row
		int column = 0;

		// Process the first two luma output points with special filters for the left border
		//int32_t even = 0;
		//int32_t odd = 0;

		PIXEL *gptr = glineptr,*rptr = rlineptr,*bptr = blineptr;
		uint8_t *outputline = &output[0];

		__m128i rounding1_pi16 = _mm_set1_epi16(0); // for 6bit matm
		__m128i rounding2_pi16 = _mm_set1_epi16(0); // for 6bit matm

		if(descale_shift>=2)
		{
			int mask = (1<<(descale_shift-1))-1;//DAN20090601
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 0);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 1);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 2);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 3);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 4);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 5);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 6);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 7);

			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 0);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 1);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 2);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 3);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 4);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 5);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 6);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 7);

			rounding1_pi16 = _mm_adds_epi16(rounding1_pi16, _mm_set1_epi16(10*mask/32)); //DAN20090601
			rounding2_pi16 = _mm_adds_epi16(rounding2_pi16, _mm_set1_epi16(10*mask/32));
		}


	// Advance to the next row of coefficients in each channel
		rptr += (pitchr / sizeof(PIXEL)) * row;
		gptr += (pitchg / sizeof(PIXEL)) * row;
		bptr += (pitchb / sizeof(PIXEL)) * row;

		// Advance the output pointer to the next row
		outputline += output_pitch * row;

		outptr = (__m128i *)outputline;

		// The reconstruction filters use pixels starting at the first column
		for (; column < post_column; column += column_step)
		{
			__m128i g1_output_epi16;
			__m128i g2_output_epi16;
			__m128i r1_output_epi16;
			__m128i r2_output_epi16;
			__m128i b1_output_epi16;
			__m128i b2_output_epi16;

			__m128i y1_output_epi16;
			__m128i y2_output_epi16;
			__m128i u1_output_epi16;
			__m128i u2_output_epi16;
			__m128i v1_output_epi16;
			__m128i v2_output_epi16;

			__m128i urg_epi16;
			__m128i yuv1_epi16;
			__m128i yuv2_epi16;
			__m128i yuv1_epi8;
			__m128i yuv2_epi8;

			__m128i temp_epi16;
			__m128i temp_epi32;
			__m128i tempB_epi32;
			__m128i rgb_epi32;
			__m128i zero_epi128;
			__m128  temp_ps;
			__m128  rgb_ps;
			__m128	y1a_ps;
			__m128	y1b_ps;
			__m128	u1a_ps;
			__m128	u1b_ps;
			__m128	v1a_ps;
			__m128	v1b_ps;

			r1_output_epi16 = _mm_load_si128((__m128i *)rptr);	rptr += 8;
			r1_output_epi16 = _mm_adds_epi16(r1_output_epi16, rounding1_pi16);
			r1_output_epi16 = _mm_srai_epi16(r1_output_epi16, descale_shift);

			g1_output_epi16 = _mm_load_si128((__m128i *)gptr); gptr += 8;
			g1_output_epi16 = _mm_adds_epi16(g1_output_epi16, rounding1_pi16);
			g1_output_epi16 = _mm_srai_epi16(g1_output_epi16, descale_shift);

			b1_output_epi16 = _mm_load_si128((__m128i *)bptr); bptr += 8;
			b1_output_epi16 = _mm_adds_epi16(b1_output_epi16, rounding1_pi16);
			b1_output_epi16 = _mm_srai_epi16(b1_output_epi16, descale_shift);


			 r1_output_epi16 = _mm_adds_epi16(r1_output_epi16, limiterRGB);
			 r1_output_epi16 = _mm_subs_epu16(r1_output_epi16, limiterRGB);

			 g1_output_epi16 = _mm_adds_epi16(g1_output_epi16, limiterRGB);
			 g1_output_epi16 = _mm_subs_epu16(g1_output_epi16, limiterRGB);

			 b1_output_epi16 = _mm_adds_epi16(b1_output_epi16, limiterRGB);
			 b1_output_epi16 = _mm_subs_epu16(b1_output_epi16, limiterRGB);


			zero_epi128 = _mm_setzero_si128();


			// Compute Y,U,V
			rgb_epi32 = _mm_unpacklo_epi16(r1_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			y1a_ps = _mm_mul_ps(_mm_set_ps1(fy_rmult), rgb_ps);
			u1a_ps = _mm_mul_ps(_mm_set_ps1(fu_rmult), rgb_ps);
			v1a_ps = _mm_mul_ps(_mm_set_ps1(fv_rmult), rgb_ps);
			rgb_epi32 = _mm_unpackhi_epi16(r1_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			y1b_ps = _mm_mul_ps(_mm_set_ps1(fy_rmult), rgb_ps);
			u1b_ps = _mm_mul_ps(_mm_set_ps1(fu_rmult), rgb_ps);
			v1b_ps = _mm_mul_ps(_mm_set_ps1(fv_rmult), rgb_ps);

			rgb_epi32 = _mm_unpacklo_epi16(g1_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fy_gmult), rgb_ps);
			y1a_ps = _mm_add_ps(y1a_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fu_gmult), rgb_ps);
			u1a_ps = _mm_add_ps(u1a_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fv_gmult), rgb_ps);
			v1a_ps = _mm_add_ps(v1a_ps, temp_ps);
			rgb_epi32 = _mm_unpackhi_epi16(g1_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fy_gmult), rgb_ps);
			y1b_ps = _mm_add_ps(y1b_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fu_gmult), rgb_ps);
			u1b_ps = _mm_add_ps(u1b_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fv_gmult), rgb_ps);
			v1b_ps = _mm_add_ps(v1b_ps, temp_ps);

			rgb_epi32 = _mm_unpacklo_epi16(b1_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fy_bmult), rgb_ps);
			y1a_ps = _mm_add_ps(y1a_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fu_bmult), rgb_ps);
			u1a_ps = _mm_add_ps(u1a_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fv_bmult), rgb_ps);
			v1a_ps = _mm_add_ps(v1a_ps, temp_ps);
			rgb_epi32 = _mm_unpackhi_epi16(b1_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fy_bmult), rgb_ps);
			y1b_ps = _mm_add_ps(y1b_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fu_bmult), rgb_ps);
			u1b_ps = _mm_add_ps(u1b_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fv_bmult), rgb_ps);
			v1b_ps = _mm_add_ps(v1b_ps, temp_ps);

			temp_ps = _mm_set_ps1(fy_offset);
			y1a_ps = _mm_add_ps(y1a_ps, temp_ps);
			y1b_ps = _mm_add_ps(y1b_ps, temp_ps);
			temp_ps = _mm_set_ps1(fu_offset);
			u1a_ps = _mm_add_ps(u1a_ps, temp_ps);
			u1b_ps = _mm_add_ps(u1b_ps, temp_ps);
			temp_ps = _mm_set_ps1(fv_offset);
			v1a_ps = _mm_add_ps(v1a_ps, temp_ps);
			v1b_ps = _mm_add_ps(v1b_ps, temp_ps);

			temp_epi32 = _mm_cvtps_epi32(y1a_ps);
			tempB_epi32 = _mm_cvtps_epi32(y1b_ps);
			y1_output_epi16 = _mm_packs_epi32(temp_epi32, tempB_epi32);
			y1_output_epi16 = _mm_adds_epi16(y1_output_epi16, limiter);
			y1_output_epi16 = _mm_subs_epu16(y1_output_epi16, limiter);
			y1_output_epi16 = _mm_srli_epi16(y1_output_epi16, shift);

			temp_epi32 = _mm_cvtps_epi32(u1a_ps);
			tempB_epi32 = _mm_cvtps_epi32(u1b_ps);
			u1_output_epi16 = _mm_packs_epi32(temp_epi32, tempB_epi32);
			u1_output_epi16 = _mm_adds_epi16(u1_output_epi16, limiter);
			u1_output_epi16 = _mm_subs_epu16(u1_output_epi16, limiter);
			u1_output_epi16 = _mm_srli_epi16(u1_output_epi16, shift);

			temp_epi32 = _mm_cvtps_epi32(v1a_ps);
			tempB_epi32 = _mm_cvtps_epi32(v1b_ps);
			v1_output_epi16 = _mm_packs_epi32(temp_epi32, tempB_epi32);
			v1_output_epi16 = _mm_adds_epi16(v1_output_epi16, limiter);
			v1_output_epi16 = _mm_subs_epu16(v1_output_epi16, limiter);
			v1_output_epi16 = _mm_srli_epi16(v1_output_epi16, shift);







			r2_output_epi16 = _mm_load_si128((__m128i *)rptr);	rptr += 8;
			r2_output_epi16 = _mm_adds_epi16(r2_output_epi16, rounding2_pi16);
			r2_output_epi16 = _mm_srai_epi16(r2_output_epi16, descale_shift);

			g2_output_epi16 = _mm_load_si128((__m128i *)gptr); gptr += 8;
			g2_output_epi16 = _mm_adds_epi16(g2_output_epi16, rounding2_pi16);
			g2_output_epi16 = _mm_srai_epi16(g2_output_epi16, descale_shift);

			b2_output_epi16 = _mm_load_si128((__m128i *)bptr); bptr += 8;
			b2_output_epi16 = _mm_adds_epi16(b2_output_epi16, rounding2_pi16);
			b2_output_epi16 = _mm_srai_epi16(b2_output_epi16, descale_shift);



			 r2_output_epi16 = _mm_adds_epi16(r2_output_epi16, limiterRGB);
			 r2_output_epi16 = _mm_subs_epu16(r2_output_epi16, limiterRGB);

			 g2_output_epi16 = _mm_adds_epi16(g2_output_epi16, limiterRGB);
			 g2_output_epi16 = _mm_subs_epu16(g2_output_epi16, limiterRGB);

			 b2_output_epi16 = _mm_adds_epi16(b2_output_epi16, limiterRGB);
			 b2_output_epi16 = _mm_subs_epu16(b2_output_epi16, limiterRGB);


			// Compute Y,U,V
			rgb_epi32 = _mm_unpacklo_epi16(r2_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			y1a_ps = _mm_mul_ps(_mm_set_ps1(fy_rmult), rgb_ps);
			u1a_ps = _mm_mul_ps(_mm_set_ps1(fu_rmult), rgb_ps);
			v1a_ps = _mm_mul_ps(_mm_set_ps1(fv_rmult), rgb_ps);
			rgb_epi32 = _mm_unpackhi_epi16(r2_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			y1b_ps = _mm_mul_ps(_mm_set_ps1(fy_rmult), rgb_ps);
			u1b_ps = _mm_mul_ps(_mm_set_ps1(fu_rmult), rgb_ps);
			v1b_ps = _mm_mul_ps(_mm_set_ps1(fv_rmult), rgb_ps);

			rgb_epi32 = _mm_unpacklo_epi16(g2_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fy_gmult), rgb_ps);
			y1a_ps = _mm_add_ps(y1a_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fu_gmult), rgb_ps);
			u1a_ps = _mm_add_ps(u1a_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fv_gmult), rgb_ps);
			v1a_ps = _mm_add_ps(v1a_ps, temp_ps);
			rgb_epi32 = _mm_unpackhi_epi16(g2_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fy_gmult), rgb_ps);
			y1b_ps = _mm_add_ps(y1b_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fu_gmult), rgb_ps);
			u1b_ps = _mm_add_ps(u1b_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fv_gmult), rgb_ps);
			v1b_ps = _mm_add_ps(v1b_ps, temp_ps);

			rgb_epi32 = _mm_unpacklo_epi16(b2_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fy_bmult), rgb_ps);
			y1a_ps = _mm_add_ps(y1a_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fu_bmult), rgb_ps);
			u1a_ps = _mm_add_ps(u1a_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fv_bmult), rgb_ps);
			v1a_ps = _mm_add_ps(v1a_ps, temp_ps);
			rgb_epi32 = _mm_unpackhi_epi16(b2_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fy_bmult), rgb_ps);
			y1b_ps = _mm_add_ps(y1b_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fu_bmult), rgb_ps);
			u1b_ps = _mm_add_ps(u1b_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fv_bmult), rgb_ps);
			v1b_ps = _mm_add_ps(v1b_ps, temp_ps);

			temp_ps = _mm_set_ps1(fy_offset);
			y1a_ps = _mm_add_ps(y1a_ps, temp_ps);
			y1b_ps = _mm_add_ps(y1b_ps, temp_ps);
			temp_ps = _mm_set_ps1(fu_offset);
			u1a_ps = _mm_add_ps(u1a_ps, temp_ps);
			u1b_ps = _mm_add_ps(u1b_ps, temp_ps);
			temp_ps = _mm_set_ps1(fv_offset);
			v1a_ps = _mm_add_ps(v1a_ps, temp_ps);
			v1b_ps = _mm_add_ps(v1b_ps, temp_ps);

			temp_epi32 = _mm_cvtps_epi32(y1a_ps);
			tempB_epi32 = _mm_cvtps_epi32(y1b_ps);
			y2_output_epi16 = _mm_packs_epi32(temp_epi32, tempB_epi32);
			y2_output_epi16 = _mm_adds_epi16(y2_output_epi16, limiter);
			y2_output_epi16 = _mm_subs_epu16(y2_output_epi16, limiter);
			y2_output_epi16 = _mm_srli_epi16(y2_output_epi16, shift);

			temp_epi32 = _mm_cvtps_epi32(u1a_ps);
			tempB_epi32 = _mm_cvtps_epi32(u1b_ps);
			u2_output_epi16 = _mm_packs_epi32(temp_epi32, tempB_epi32);
			u2_output_epi16 = _mm_adds_epi16(u2_output_epi16, limiter);
			u2_output_epi16 = _mm_subs_epu16(u2_output_epi16, limiter);
			u2_output_epi16 = _mm_srli_epi16(u2_output_epi16, shift);

			temp_epi32 = _mm_cvtps_epi32(v1a_ps);
			tempB_epi32 = _mm_cvtps_epi32(v1b_ps);
			v2_output_epi16 = _mm_packs_epi32(temp_epi32, tempB_epi32);
			v2_output_epi16 = _mm_adds_epi16(v2_output_epi16, limiter);
			v2_output_epi16 = _mm_subs_epu16(v2_output_epi16, limiter);
			v2_output_epi16 = _mm_srli_epi16(v2_output_epi16, shift);


			// 4:4:4 to 4:2:2
			temp_epi16 = _mm_srli_si128(u1_output_epi16, 2);
			u1_output_epi16 = _mm_adds_epi16(u1_output_epi16, temp_epi16);
			u1_output_epi16 = _mm_srli_epi16(u1_output_epi16, 1);
			temp_epi16 = _mm_srli_si128(u2_output_epi16, 2);
			u2_output_epi16 = _mm_adds_epi16(u2_output_epi16, temp_epi16);
			u2_output_epi16 = _mm_srli_epi16(u2_output_epi16, 1);
			temp_epi16 = _mm_srli_si128(v1_output_epi16, 2);
			v1_output_epi16 = _mm_adds_epi16(v1_output_epi16, temp_epi16);
			v1_output_epi16 = _mm_srli_epi16(v1_output_epi16, 1);
			temp_epi16 = _mm_srli_si128(v2_output_epi16, 2);
			v2_output_epi16 = _mm_adds_epi16(v2_output_epi16, temp_epi16);
			v2_output_epi16 = _mm_srli_epi16(v2_output_epi16, 1);
			u1_output_epi16 = _mm_and_si128(u1_output_epi16, mask_epi32);
			u2_output_epi16 = _mm_and_si128(u2_output_epi16, mask_epi32);
			v1_output_epi16 = _mm_and_si128(v1_output_epi16, mask_epi32);
			v2_output_epi16 = _mm_and_si128(v2_output_epi16, mask_epi32);

			u1_output_epi16 = _mm_packs_epi32 (u1_output_epi16, u2_output_epi16);
			v1_output_epi16 = _mm_packs_epi32 (v1_output_epi16, v2_output_epi16);



			/***** Interleave the luma and chroma values *****/

			// Interleave the first four values from each chroma channel
			urg_epi16 = _mm_unpacklo_epi16(u1_output_epi16, v1_output_epi16);

			
			// Interleave the first eight chroma values with the first eight luma values
			if(format == DECODED_FORMAT_UYVY)
			{
				yuv1_epi16 = _mm_unpacklo_epi16(urg_epi16, y1_output_epi16);
				yuv2_epi16 = _mm_unpackhi_epi16(urg_epi16, y1_output_epi16);
			}
			else
			{
				yuv1_epi16 = _mm_unpacklo_epi16(y1_output_epi16, urg_epi16);
				yuv2_epi16 = _mm_unpackhi_epi16(y1_output_epi16, urg_epi16);
			}

			// Pack the first sixteen bytes of luma and chroma
			yuv1_epi8 = _mm_packus_epi16(yuv1_epi16, yuv2_epi16);

			// Store the first sixteen bytes of output values
			_mm_store_si128(outptr++, yuv1_epi8);

			// Interleave the second four values from each chroma channel
			urg_epi16 = _mm_unpackhi_epi16(u1_output_epi16, v1_output_epi16);

			// Interleave the second eight chroma values with the second eight luma values
			if(format == DECODED_FORMAT_UYVY)
			{
				yuv1_epi16 = _mm_unpacklo_epi16(urg_epi16, y2_output_epi16);
				yuv2_epi16 = _mm_unpackhi_epi16(urg_epi16, y2_output_epi16);
			}
			else
			{
				yuv1_epi16 = _mm_unpacklo_epi16(y2_output_epi16, urg_epi16);
				yuv2_epi16 = _mm_unpackhi_epi16(y2_output_epi16, urg_epi16);
			}

			// Pack the second sixteen bytes of luma and chroma
			yuv2_epi8 = _mm_packus_epi16(yuv1_epi16, yuv2_epi16);

			// Store the second sixteen bytes of output values
			_mm_store_si128(outptr++, yuv2_epi8);

		}

		// Should have exited the loop with the column equal to the post processing column
	//	assert(column == post_column);

	}
}


/* ---- ConvertRGB2UYVY_sse2 ---- */
void ConvertRGB2UYVY_sse2(PIXEL *rlineptr, PIXEL *glineptr, PIXEL *blineptr,
					 int pitchr, int pitchg, int pitchb,
					 uint8_t *output_image,		// Row of reconstructed results
					 int output_pitch,			// Distance between rows in bytes
					 int width,
					 int height,
					 int precision,
					 int color_space,
					 int format)
{
	//int num_channels = CODEC_NUM_CHANNELS;

	uint8_t *output = output_image;

	// Process 16 r,g,b coefficients per loop iteration
	const int column_step = 16;

	// Need to process two luma coefficients up to the last column to allow for chroma output
	const int last_column = width;
	int post_column = last_column - (last_column % column_step);

	// Need at least four luma values of border processing up to the last column
	//const int post_border = 2;

	int row;

	// Compute the amount of scaling required to reduce the output precision
	int descale_shift = (precision - 8);

	int shift = 8;

	float fy_rmult,fy_gmult,fy_bmult,fy_offset;
	float fu_rmult,fu_gmult,fu_bmult,fu_offset;
	float fv_rmult,fv_gmult,fv_bmult,fv_offset;
	const float rgb2yuv709[3][4] =
	{
        {0.183f, 0.614f, 0.062f, 16.0f/255.0f},
        {-0.101f,-0.338f, 0.439f, 128.0f/255.0f},
        {0.439f,-0.399f,-0.040f, 128.0f/255.0f}
	};
	const float rgb2yuv601[3][4] =
	{
        {0.257f, 0.504f, 0.098f, 16.0f/255.0f},
        {-0.148f,-0.291f, 0.439f, 128.0f/255.0f},
        {0.439f,-0.368f,-0.071f, 128.0f/255.0f}
	};
	const float rgb2yuvVS601[3][4] =
	{
        {0.299f,0.587f,0.114f,0},
        {-0.172f,-0.339f,0.511f,128.0f/255.0f},
        {0.511f,-0.428f,-0.083f,128.0f/255.0f}
	};
	const float rgb2yuvVS709[3][4] =
	{
        {0.213f,0.715f,0.072f,0},
        {-0.117f,-0.394f,0.511f,128.0f/255.0f},
        {0.511f,-0.464f,-0.047f,128.0f/255.0f}
	};

	float rgb2yuv[3][4];
	float scale;

	switch(color_space & COLORSPACE_MASK)
	{
	case COLOR_SPACE_CG_601:
		memcpy(rgb2yuv, rgb2yuv601, 12*sizeof(float));
		break;
	default: assert(0);
	case COLOR_SPACE_CG_709:
		memcpy(rgb2yuv, rgb2yuv709, 12*sizeof(float));
		break;
	case COLOR_SPACE_VS_601:
		memcpy(rgb2yuv, rgb2yuvVS601, 12*sizeof(float));
		break;
	case COLOR_SPACE_VS_709:
		memcpy(rgb2yuv, rgb2yuvVS709, 12*sizeof(float));
		break;
	}

	scale = 64.0;

	fy_rmult = ((rgb2yuv[0][0]) * scale);
	fy_gmult = ((rgb2yuv[0][1]) * scale);
	fy_bmult = ((rgb2yuv[0][2]) * scale);
	fy_offset= ((rgb2yuv[0][3]) * 16384.0f);

	fu_rmult = ((rgb2yuv[1][0]) * scale);
	fu_gmult = ((rgb2yuv[1][1]) * scale);
	fu_bmult = ((rgb2yuv[1][2]) * scale);
	fu_offset= ((rgb2yuv[1][3]) * 16384.0f);

	fv_rmult = ((rgb2yuv[2][0]) * scale);
	fv_gmult = ((rgb2yuv[2][1]) * scale);
	fv_bmult = ((rgb2yuv[2][2]) * scale);
	fv_offset= ((rgb2yuv[2][3]) * 16384.0f);

	shift-=2;

	// Adjust the end of the fast loop if necessary for border processing
	//if (post_column > (last_column - post_border))  // DAN08112004 - ignore end row calc -- use SSE to edge.
	//	post_column -= column_step;

	// Check that there is enough margin to accommodate border processing
//	assert(post_column <= (last_column - post_border));

	// Process each row of the strip


	for (row = 0; row < height; row++)
	{
		// The fast loop merges values from different phases to allow aligned stores
		__m128i *outptr;

		const __m128i mask_epi32 = _mm_set1_epi32(0xffff);

		__m128i limiterRGB = _mm_set1_epi16(0x7fff - 0x00ff);
		__m128i limiter = _mm_set1_epi16(0x7fff - 0x3fff);


		// Start processing at the beginning of the row
		int column = 0;

		// Process the first two luma output points with special filters for the left border
		//int32_t even = 0;
		//int32_t odd = 0;

		PIXEL *gptr = glineptr,*rptr = rlineptr,*bptr = blineptr;
		uint8_t *outputline = &output[0];

		__m128i rounding1_pi16 = _mm_set1_epi16(0); // for 6bit matm
		__m128i rounding2_pi16 = _mm_set1_epi16(0); // for 6bit matm

		if(descale_shift>=2)
		{
			int mask = (1<<(descale_shift-1))-1; //DAN20090601
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 0);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 1);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 2);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 3);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 4);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 5);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 6);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 7);

			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 0);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 1);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 2);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 3);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 4);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 5);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 6);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 7);

			rounding1_pi16 = _mm_adds_epi16(rounding1_pi16, _mm_set1_epi16(10*mask/32)); //DAN20090601
			rounding2_pi16 = _mm_adds_epi16(rounding2_pi16, _mm_set1_epi16(10*mask/32));
		}


	// Advance to the next row of coefficients in each channel
		rptr += (pitchr / sizeof(PIXEL)) * row;
		gptr += (pitchg / sizeof(PIXEL)) * row;
		bptr += (pitchb / sizeof(PIXEL)) * row;

		// Advance the output pointer to the next row
		outputline += output_pitch * row;

		outptr = (__m128i *)outputline;

		// The reconstruction filters use pixels starting at the first column
		for (; column < post_column; column += column_step)
		{
			__m128i g1_output_epi16;
			__m128i g2_output_epi16;
			__m128i r1_output_epi16;
			__m128i r2_output_epi16;
			__m128i b1_output_epi16;
			__m128i b2_output_epi16;

			__m128i y1_output_epi16;
			__m128i y2_output_epi16;
			__m128i u1_output_epi16;
			__m128i u2_output_epi16;
			__m128i v1_output_epi16;
			__m128i v2_output_epi16;

			__m128i urg_epi16;
			__m128i yuv1_epi16;
			__m128i yuv2_epi16;
			__m128i yuv1_epi8;
			__m128i yuv2_epi8;

			__m128i temp_epi16;
			__m128i temp_epi32;
			__m128i tempB_epi32;
			__m128i rgb_epi32;
			__m128i zero_epi128;
			__m128  temp_ps;
			__m128  rgb_ps;
			__m128	y1a_ps;
			__m128	y1b_ps;
			__m128	u1a_ps;
			__m128	u1b_ps;
			__m128	v1a_ps;
			__m128	v1b_ps;

			r1_output_epi16 = _mm_load_si128((__m128i *)rptr);	rptr += 8;
			r1_output_epi16 = _mm_adds_epi16(r1_output_epi16, rounding1_pi16);
			r1_output_epi16 = _mm_srai_epi16(r1_output_epi16, descale_shift);

			g1_output_epi16 = _mm_load_si128((__m128i *)gptr); gptr += 8;
			g1_output_epi16 = _mm_adds_epi16(g1_output_epi16, rounding1_pi16);
			g1_output_epi16 = _mm_srai_epi16(g1_output_epi16, descale_shift);

			b1_output_epi16 = _mm_load_si128((__m128i *)bptr); bptr += 8;
			b1_output_epi16 = _mm_adds_epi16(b1_output_epi16, rounding1_pi16);
			b1_output_epi16 = _mm_srai_epi16(b1_output_epi16, descale_shift);

			r1_output_epi16 = _mm_adds_epi16(r1_output_epi16, limiterRGB);
			r1_output_epi16 = _mm_subs_epu16(r1_output_epi16, limiterRGB);

			g1_output_epi16 = _mm_adds_epi16(g1_output_epi16, limiterRGB);
			g1_output_epi16 = _mm_subs_epu16(g1_output_epi16, limiterRGB);

			b1_output_epi16 = _mm_adds_epi16(b1_output_epi16, limiterRGB);
			b1_output_epi16 = _mm_subs_epu16(b1_output_epi16, limiterRGB);

			zero_epi128 = _mm_setzero_si128();


			// Compute Y,U,V
			rgb_epi32 = _mm_unpacklo_epi16(r1_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			y1a_ps = _mm_mul_ps(_mm_set_ps1(fy_rmult), rgb_ps);
			u1a_ps = _mm_mul_ps(_mm_set_ps1(fu_rmult), rgb_ps);
			v1a_ps = _mm_mul_ps(_mm_set_ps1(fv_rmult), rgb_ps);
			rgb_epi32 = _mm_unpackhi_epi16(r1_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			y1b_ps = _mm_mul_ps(_mm_set_ps1(fy_rmult), rgb_ps);
			u1b_ps = _mm_mul_ps(_mm_set_ps1(fu_rmult), rgb_ps);
			v1b_ps = _mm_mul_ps(_mm_set_ps1(fv_rmult), rgb_ps);

			rgb_epi32 = _mm_unpacklo_epi16(g1_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fy_gmult), rgb_ps);
			y1a_ps = _mm_add_ps(y1a_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fu_gmult), rgb_ps);
			u1a_ps = _mm_add_ps(u1a_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fv_gmult), rgb_ps);
			v1a_ps = _mm_add_ps(v1a_ps, temp_ps);
			rgb_epi32 = _mm_unpackhi_epi16(g1_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fy_gmult), rgb_ps);
			y1b_ps = _mm_add_ps(y1b_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fu_gmult), rgb_ps);
			u1b_ps = _mm_add_ps(u1b_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fv_gmult), rgb_ps);
			v1b_ps = _mm_add_ps(v1b_ps, temp_ps);

			rgb_epi32 = _mm_unpacklo_epi16(b1_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fy_bmult), rgb_ps);
			y1a_ps = _mm_add_ps(y1a_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fu_bmult), rgb_ps);
			u1a_ps = _mm_add_ps(u1a_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fv_bmult), rgb_ps);
			v1a_ps = _mm_add_ps(v1a_ps, temp_ps);
			rgb_epi32 = _mm_unpackhi_epi16(b1_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fy_bmult), rgb_ps);
			y1b_ps = _mm_add_ps(y1b_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fu_bmult), rgb_ps);
			u1b_ps = _mm_add_ps(u1b_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fv_bmult), rgb_ps);
			v1b_ps = _mm_add_ps(v1b_ps, temp_ps);

			temp_ps = _mm_set_ps1(fy_offset);
			y1a_ps = _mm_add_ps(y1a_ps, temp_ps);
			y1b_ps = _mm_add_ps(y1b_ps, temp_ps);
			temp_ps = _mm_set_ps1(fu_offset);
			u1a_ps = _mm_add_ps(u1a_ps, temp_ps);
			u1b_ps = _mm_add_ps(u1b_ps, temp_ps);
			temp_ps = _mm_set_ps1(fv_offset);
			v1a_ps = _mm_add_ps(v1a_ps, temp_ps);
			v1b_ps = _mm_add_ps(v1b_ps, temp_ps);

			temp_epi32 = _mm_cvtps_epi32(y1a_ps);
			tempB_epi32 = _mm_cvtps_epi32(y1b_ps);
			y1_output_epi16 = _mm_packs_epi32(temp_epi32, tempB_epi32);
			y1_output_epi16 = _mm_adds_epi16(y1_output_epi16, limiter);
			y1_output_epi16 = _mm_subs_epu16(y1_output_epi16, limiter);
			y1_output_epi16 = _mm_srli_epi16(y1_output_epi16, shift);

			temp_epi32 = _mm_cvtps_epi32(u1a_ps);
			tempB_epi32 = _mm_cvtps_epi32(u1b_ps);
			u1_output_epi16 = _mm_packs_epi32(temp_epi32, tempB_epi32);
			u1_output_epi16 = _mm_adds_epi16(u1_output_epi16, limiter);
			u1_output_epi16 = _mm_subs_epu16(u1_output_epi16, limiter);
			u1_output_epi16 = _mm_srli_epi16(u1_output_epi16, shift);

			temp_epi32 = _mm_cvtps_epi32(v1a_ps);
			tempB_epi32 = _mm_cvtps_epi32(v1b_ps);
			v1_output_epi16 = _mm_packs_epi32(temp_epi32, tempB_epi32);
			v1_output_epi16 = _mm_adds_epi16(v1_output_epi16, limiter);
			v1_output_epi16 = _mm_subs_epu16(v1_output_epi16, limiter);
			v1_output_epi16 = _mm_srli_epi16(v1_output_epi16, shift);

			r2_output_epi16 = _mm_load_si128((__m128i *)rptr);	rptr += 8;
			r2_output_epi16 = _mm_adds_epi16(r2_output_epi16, rounding2_pi16);
			r2_output_epi16 = _mm_srai_epi16(r2_output_epi16, descale_shift);

			g2_output_epi16 = _mm_load_si128((__m128i *)gptr); gptr += 8;
			g2_output_epi16 = _mm_adds_epi16(g2_output_epi16, rounding2_pi16);
			g2_output_epi16 = _mm_srai_epi16(g2_output_epi16, descale_shift);

			b2_output_epi16 = _mm_load_si128((__m128i *)bptr); bptr += 8;
			b2_output_epi16 = _mm_adds_epi16(b2_output_epi16, rounding2_pi16);
			b2_output_epi16 = _mm_srai_epi16(b2_output_epi16, descale_shift);

			r2_output_epi16 = _mm_adds_epi16(r2_output_epi16, limiterRGB);
			r2_output_epi16 = _mm_subs_epu16(r2_output_epi16, limiterRGB);

			g2_output_epi16 = _mm_adds_epi16(g2_output_epi16, limiterRGB);
			g2_output_epi16 = _mm_subs_epu16(g2_output_epi16, limiterRGB);

			b2_output_epi16 = _mm_adds_epi16(b2_output_epi16, limiterRGB);
			b2_output_epi16 = _mm_subs_epu16(b2_output_epi16, limiterRGB);


			// Compute Y,U,V
			rgb_epi32 = _mm_unpacklo_epi16(r2_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			y1a_ps = _mm_mul_ps(_mm_set_ps1(fy_rmult), rgb_ps);
			u1a_ps = _mm_mul_ps(_mm_set_ps1(fu_rmult), rgb_ps);
			v1a_ps = _mm_mul_ps(_mm_set_ps1(fv_rmult), rgb_ps);
			rgb_epi32 = _mm_unpackhi_epi16(r2_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			y1b_ps = _mm_mul_ps(_mm_set_ps1(fy_rmult), rgb_ps);
			u1b_ps = _mm_mul_ps(_mm_set_ps1(fu_rmult), rgb_ps);
			v1b_ps = _mm_mul_ps(_mm_set_ps1(fv_rmult), rgb_ps);

			rgb_epi32 = _mm_unpacklo_epi16(g2_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fy_gmult), rgb_ps);
			y1a_ps = _mm_add_ps(y1a_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fu_gmult), rgb_ps);
			u1a_ps = _mm_add_ps(u1a_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fv_gmult), rgb_ps);
			v1a_ps = _mm_add_ps(v1a_ps, temp_ps);
			rgb_epi32 = _mm_unpackhi_epi16(g2_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fy_gmult), rgb_ps);
			y1b_ps = _mm_add_ps(y1b_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fu_gmult), rgb_ps);
			u1b_ps = _mm_add_ps(u1b_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fv_gmult), rgb_ps);
			v1b_ps = _mm_add_ps(v1b_ps, temp_ps);

			rgb_epi32 = _mm_unpacklo_epi16(b2_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fy_bmult), rgb_ps);
			y1a_ps = _mm_add_ps(y1a_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fu_bmult), rgb_ps);
			u1a_ps = _mm_add_ps(u1a_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fv_bmult), rgb_ps);
			v1a_ps = _mm_add_ps(v1a_ps, temp_ps);
			rgb_epi32 = _mm_unpackhi_epi16(b2_output_epi16, zero_epi128);
			rgb_ps = _mm_cvtepi32_ps(rgb_epi32);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fy_bmult), rgb_ps);
			y1b_ps = _mm_add_ps(y1b_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fu_bmult), rgb_ps);
			u1b_ps = _mm_add_ps(u1b_ps, temp_ps);
			temp_ps = _mm_mul_ps(_mm_set_ps1(fv_bmult), rgb_ps);
			v1b_ps = _mm_add_ps(v1b_ps, temp_ps);

			temp_ps = _mm_set_ps1(fy_offset);
			y1a_ps = _mm_add_ps(y1a_ps, temp_ps);
			y1b_ps = _mm_add_ps(y1b_ps, temp_ps);
			temp_ps = _mm_set_ps1(fu_offset);
			u1a_ps = _mm_add_ps(u1a_ps, temp_ps);
			u1b_ps = _mm_add_ps(u1b_ps, temp_ps);
			temp_ps = _mm_set_ps1(fv_offset);
			v1a_ps = _mm_add_ps(v1a_ps, temp_ps);
			v1b_ps = _mm_add_ps(v1b_ps, temp_ps);

			temp_epi32 = _mm_cvtps_epi32(y1a_ps);
			tempB_epi32 = _mm_cvtps_epi32(y1b_ps);
			y2_output_epi16 = _mm_packs_epi32(temp_epi32, tempB_epi32);
			y2_output_epi16 = _mm_adds_epi16(y2_output_epi16, limiter);
			y2_output_epi16 = _mm_subs_epu16(y2_output_epi16, limiter);
			y2_output_epi16 = _mm_srli_epi16(y2_output_epi16, shift);

			temp_epi32 = _mm_cvtps_epi32(u1a_ps);
			tempB_epi32 = _mm_cvtps_epi32(u1b_ps);
			u2_output_epi16 = _mm_packs_epi32(temp_epi32, tempB_epi32);
			u2_output_epi16 = _mm_adds_epi16(u2_output_epi16, limiter);
			u2_output_epi16 = _mm_subs_epu16(u2_output_epi16, limiter);
			u2_output_epi16 = _mm_srli_epi16(u2_output_epi16, shift);

			temp_epi32 = _mm_cvtps_epi32(v1a_ps);
			tempB_epi32 = _mm_cvtps_epi32(v1b_ps);
			v2_output_epi16 = _mm_packs_epi32(temp_epi32, tempB_epi32);
			v2_output_epi16 = _mm_adds_epi16(v2_output_epi16, limiter);
			v2_output_epi16 = _mm_subs_epu16(v2_output_epi16, limiter);
			v2_output_epi16 = _mm_srli_epi16(v2_output_epi16, shift);


			// 4:4:4 to 4:2:2
			temp_epi16 = _mm_srli_si128(u1_output_epi16, 2);
			u1_output_epi16 = _mm_adds_epi16(u1_output_epi16, temp_epi16);
			u1_output_epi16 = _mm_srli_epi16(u1_output_epi16, 1);
			temp_epi16 = _mm_srli_si128(u2_output_epi16, 2);
			u2_output_epi16 = _mm_adds_epi16(u2_output_epi16, temp_epi16);
			u2_output_epi16 = _mm_srli_epi16(u2_output_epi16, 1);
			temp_epi16 = _mm_srli_si128(v1_output_epi16, 2);
			v1_output_epi16 = _mm_adds_epi16(v1_output_epi16, temp_epi16);
			v1_output_epi16 = _mm_srli_epi16(v1_output_epi16, 1);
			temp_epi16 = _mm_srli_si128(v2_output_epi16, 2);
			v2_output_epi16 = _mm_adds_epi16(v2_output_epi16, temp_epi16);
			v2_output_epi16 = _mm_srli_epi16(v2_output_epi16, 1);
			u1_output_epi16 = _mm_and_si128(u1_output_epi16, mask_epi32);
			u2_output_epi16 = _mm_and_si128(u2_output_epi16, mask_epi32);
			v1_output_epi16 = _mm_and_si128(v1_output_epi16, mask_epi32);
			v2_output_epi16 = _mm_and_si128(v2_output_epi16, mask_epi32);

			u1_output_epi16 = _mm_packs_epi32 (u1_output_epi16, u2_output_epi16);
			v1_output_epi16 = _mm_packs_epi32 (v1_output_epi16, v2_output_epi16);


			/***** Interleave the luma and chroma values *****/

			// Interleave the first four values from each chroma channel
			urg_epi16 = _mm_unpacklo_epi16(u1_output_epi16, v1_output_epi16);

			// Interleave the first eight chroma values with the first eight luma values
			//yuv1_epi16 = _mm_unpacklo_epi16(y1_output_epi16, urg_epi16);
			//yuv2_epi16 = _mm_unpackhi_epi16(y1_output_epi16, urg_epi16);
			yuv1_epi16 = _mm_unpacklo_epi16(urg_epi16, y1_output_epi16);
			yuv2_epi16 = _mm_unpackhi_epi16(urg_epi16, y1_output_epi16);

			// Pack the first sixteen bytes of luma and chroma
			yuv1_epi8 = _mm_packus_epi16(yuv1_epi16, yuv2_epi16);

			// Store the first sixteen bytes of output values
			_mm_store_si128(outptr++, yuv1_epi8);

			// Interleave the second four values from each chroma channel
			urg_epi16 = _mm_unpackhi_epi16(u1_output_epi16, v1_output_epi16);

			// Interleave the second eight chroma values with the second eight luma values
			//yuv1_epi16 = _mm_unpacklo_epi16(y2_output_epi16, urg_epi16);
			//yuv2_epi16 = _mm_unpackhi_epi16(y2_output_epi16, urg_epi16);
			yuv1_epi16 = _mm_unpacklo_epi16(urg_epi16, y2_output_epi16);
			yuv2_epi16 = _mm_unpackhi_epi16(urg_epi16, y2_output_epi16);

			// Pack the second sixteen bytes of luma and chroma
			yuv2_epi8 = _mm_packus_epi16(yuv1_epi16, yuv2_epi16);

			// Store the second sixteen bytes of output values
			_mm_store_si128(outptr++, yuv2_epi8);
		}

		// Should have exited the loop with the column equal to the post processing column
	//	assert(column == post_column);

	}
}


/* ---- ConvertRGBA48toRGB32_sse2 ---- */
void ConvertRGBA48toRGB32_sse2(PIXEL *rlineptr, PIXEL *glineptr, PIXEL *blineptr, PIXEL *alineptr,
					int input_pitch,
					uint8_t *output_image,		// Row of reconstructed results
					int output_pitch,		// Distance between rows in bytes
					int width, int height, int precision, int color_space, int num_channels)
{
	uint8_t *output = output_image;

	// Process 16 r,g,b coefficients per loop iteration
	const int column_step = 16;

	// Need to process two luma coefficients up to the last column to allow for chroma output
	const int last_column = width;
	int post_column = last_column - (last_column % column_step);

	// Need at least four luma values of border processing up to the last column
	//const int post_border = 2;

	int row;

	// Compute the amount of scaling required to reduce the output precision
	int descale_shift = (precision - 8);

	int shift = 8;
	float scale;

	//alpha_Companded likely doesn't set as the is not does to go through Convert4444LinesToOutput

	scale = 64.0;
	shift-=2;

	// Adjust the end of the fast loop if necessary for border processing
	//if (post_column > (last_column - post_border))  // DAN08112004 - ignore end row calc -- use SSE to edge.
	//	post_column -= column_step;

	// Check that there is enough margin to accommodate border processing
//	assert(post_column <= (last_column - post_border));

	// Process each row of the strip


	for (row = 0; row < height; row++)
	{
		// The fast loop merges values from different phases to allow aligned stores
		__m128i *outptr;

		const __m128i value128_epi16 = _mm_set1_epi16(128);
		const __m128i value128_epi8 = _mm_set1_epi8(128);

		__m128i limiterRGB = _mm_set1_epi16(0x7fff - 0x00ff);

		// Start processing at the beginning of the row
		int column = 0;

		// Process the first two luma output points with special filters for the left border
		//int32_t even = 0;
		//int32_t odd = 0;

		PIXEL *gptr = glineptr,*rptr = rlineptr,*bptr = blineptr,*aptr = alineptr;
		uint8_t *outputline = &output[0];
		unsigned char *outbyteptr;

		__m128i rounding1_pi16 = _mm_set1_epi16(0); // for 6bit matm
		__m128i rounding2_pi16 = _mm_set1_epi16(0); // for 6bit matm

		if(descale_shift>=2)
		{
			int mask = (1<<(descale_shift-1))-1;
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 0);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 1);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 2);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 3);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 4);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 5);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 6);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 7);

			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 0);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 1);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 2);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 3);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 4);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 5);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 6);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 7);

			rounding1_pi16 = _mm_adds_epi16(rounding1_pi16, _mm_set1_epi16(10*mask/32)); //DAN20090601
			rounding2_pi16 = _mm_adds_epi16(rounding2_pi16, _mm_set1_epi16(10*mask/32));
		}


	// Advance to the next row of coefficients in each channel
		rptr += (input_pitch / sizeof(PIXEL)) * row;
		gptr += (input_pitch / sizeof(PIXEL)) * row;
		bptr += (input_pitch / sizeof(PIXEL)) * row;
		aptr += (input_pitch / sizeof(PIXEL)) * row;

		// Advance the output pointer to the next row
		outputline += output_pitch * row;

		outbyteptr = (unsigned char *)outputline;

		outptr = (__m128i *)outputline;

		// The reconstruction filters use pixels starting at the first column
		for (; column < post_column; column += column_step)
		{
			__m128i g1_output_epi16;
			__m128i g2_output_epi16;
			__m128i r1_output_epi16;
			__m128i r2_output_epi16;
			__m128i b1_output_epi16;
			__m128i b2_output_epi16;
			__m128i a1_output_epi16;
			__m128i a2_output_epi16;

			__m128i R_epi8, G_epi8, B_epi8, A_epi8, RG, BA, RGBA;

			r1_output_epi16 = _mm_load_si128((__m128i *)rptr);	rptr += 8;
			r1_output_epi16 = _mm_adds_epi16(r1_output_epi16, rounding1_pi16);
			r1_output_epi16 = _mm_srai_epi16(r1_output_epi16, descale_shift);

			g1_output_epi16 = _mm_load_si128((__m128i *)gptr); gptr += 8;
			g1_output_epi16 = _mm_adds_epi16(g1_output_epi16, rounding1_pi16);
			g1_output_epi16 = _mm_srai_epi16(g1_output_epi16, descale_shift);

			b1_output_epi16 = _mm_load_si128((__m128i *)bptr); bptr += 8;
			b1_output_epi16 = _mm_adds_epi16(b1_output_epi16, rounding1_pi16);
			b1_output_epi16 = _mm_srai_epi16(b1_output_epi16, descale_shift);


			 r1_output_epi16 = _mm_adds_epi16(r1_output_epi16, limiterRGB);
			 r1_output_epi16 = _mm_subs_epu16(r1_output_epi16, limiterRGB);
			 r1_output_epi16 = _mm_subs_epi16(r1_output_epi16, value128_epi16);  //-128 to 127 so the 16 to 8 sign saturate will work

			 g1_output_epi16 = _mm_adds_epi16(g1_output_epi16, limiterRGB);
			 g1_output_epi16 = _mm_subs_epu16(g1_output_epi16, limiterRGB);
			 g1_output_epi16 = _mm_subs_epi16(g1_output_epi16, value128_epi16);  //-128 to 127 so the 16 to 8 sign saturate will work

			 b1_output_epi16 = _mm_adds_epi16(b1_output_epi16, limiterRGB);
			 b1_output_epi16 = _mm_subs_epu16(b1_output_epi16, limiterRGB);
			 b1_output_epi16 = _mm_subs_epi16(b1_output_epi16, value128_epi16);  //-128 to 127 so the 16 to 8 sign saturate will work


			if(num_channels == 4)
			{
				a1_output_epi16 = _mm_load_si128((__m128i *)aptr); aptr += 8;
				a1_output_epi16 = _mm_srai_epi16(a1_output_epi16, descale_shift);

				a1_output_epi16 = _mm_adds_epi16(a1_output_epi16, limiterRGB);
				a1_output_epi16 = _mm_subs_epu16(a1_output_epi16, limiterRGB);

					
				// Remove the alpha encoding curve. // 12-bit precision
				a1_output_epi16 = _mm_slli_epi16(a1_output_epi16, 4); // 12-bit
				a1_output_epi16 = _mm_subs_epu16(a1_output_epi16, _mm_set1_epi16(alphacompandDCoffset)); //12-bit  -16
				a1_output_epi16 = _mm_slli_epi16(a1_output_epi16, 3);  //15-bit
				a1_output_epi16 = _mm_mulhi_epi16(a1_output_epi16, _mm_set1_epi16(alphacompandGain));
				a1_output_epi16 = _mm_srai_epi16(a1_output_epi16, 4); // 8-bit


				a1_output_epi16 = _mm_adds_epi16(a1_output_epi16, limiterRGB);
				a1_output_epi16 = _mm_subs_epu16(a1_output_epi16, limiterRGB);
				a1_output_epi16 = _mm_subs_epi16(a1_output_epi16, value128_epi16);  //-128 to 127 so the 16 to 8 sign
			}


			r2_output_epi16 = _mm_load_si128((__m128i *)rptr);	rptr += 8;
			r2_output_epi16 = _mm_adds_epi16(r2_output_epi16, rounding2_pi16);
			r2_output_epi16 = _mm_srai_epi16(r2_output_epi16, descale_shift);

			g2_output_epi16 = _mm_load_si128((__m128i *)gptr); gptr += 8;
			g2_output_epi16 = _mm_adds_epi16(g2_output_epi16, rounding2_pi16);
			g2_output_epi16 = _mm_srai_epi16(g2_output_epi16, descale_shift);

			b2_output_epi16 = _mm_load_si128((__m128i *)bptr); bptr += 8;
			b2_output_epi16 = _mm_adds_epi16(b2_output_epi16, rounding2_pi16);
			b2_output_epi16 = _mm_srai_epi16(b2_output_epi16, descale_shift);



			 r2_output_epi16 = _mm_adds_epi16(r2_output_epi16, limiterRGB);
			 r2_output_epi16 = _mm_subs_epu16(r2_output_epi16, limiterRGB);
			 r2_output_epi16 = _mm_subs_epi16(r2_output_epi16, value128_epi16);  //-128 to 127 so the 16 to 8 sign saturate will work

			 g2_output_epi16 = _mm_adds_epi16(g2_output_epi16, limiterRGB);
			 g2_output_epi16 = _mm_subs_epu16(g2_output_epi16, limiterRGB);
			 g2_output_epi16 = _mm_subs_epi16(g2_output_epi16, value128_epi16);  //-128 to 127 so the 16 to 8 sign saturate will work

			 b2_output_epi16 = _mm_adds_epi16(b2_output_epi16, limiterRGB);
			 b2_output_epi16 = _mm_subs_epu16(b2_output_epi16, limiterRGB);
			 b2_output_epi16 = _mm_subs_epi16(b2_output_epi16, value128_epi16);  //-128 to 127 so the 16 to 8 sign saturate will work


			if(num_channels == 4)
			{
				a2_output_epi16 = _mm_load_si128((__m128i *)aptr); aptr += 8;
				a2_output_epi16 = _mm_srai_epi16(a2_output_epi16, descale_shift);

				a2_output_epi16 = _mm_adds_epi16(a2_output_epi16, limiterRGB);
				a2_output_epi16 = _mm_subs_epu16(a2_output_epi16, limiterRGB);

				// Remove the alpha encoding curve. // 12-bit precision
				a2_output_epi16 = _mm_slli_epi16(a2_output_epi16, 4); // 12-bit
				a2_output_epi16 = _mm_subs_epu16(a2_output_epi16, _mm_set1_epi16(alphacompandDCoffset)); //12-bit  -16
				a2_output_epi16 = _mm_slli_epi16(a2_output_epi16, 3);  //15-bit
				a2_output_epi16 = _mm_mulhi_epi16(a2_output_epi16, _mm_set1_epi16(alphacompandGain));
				a2_output_epi16 = _mm_srai_epi16(a2_output_epi16, 4); // 8-bit

				a2_output_epi16 = _mm_adds_epi16(a2_output_epi16, limiterRGB);
				a2_output_epi16 = _mm_subs_epu16(a2_output_epi16, limiterRGB);
				a2_output_epi16 = _mm_subs_epi16(a2_output_epi16, value128_epi16);  //-128 to 127 so the 16 to 8 sign
			}


			// Pack the RGB values
			R_epi8 = _mm_packs_epi16(b1_output_epi16, b2_output_epi16); //swapped with R
			R_epi8 = _mm_add_epi8(R_epi8,value128_epi8); //+128; 0 to 255
			G_epi8 = _mm_packs_epi16(g1_output_epi16, g2_output_epi16);
			G_epi8 = _mm_add_epi8(G_epi8,value128_epi8); //+128; 0 to 255
			B_epi8 = _mm_packs_epi16(r1_output_epi16, r2_output_epi16); //swapped with B
			B_epi8 = _mm_add_epi8(B_epi8,value128_epi8); //+128; 0 to 255

			if(num_channels == 4)
			{
				A_epi8 = _mm_packs_epi16(a1_output_epi16, a2_output_epi16); //swapped with B
				A_epi8 = _mm_add_epi8(A_epi8,value128_epi8); //+128; 0 to 255
			}
			else
			{
				A_epi8 = _mm_set1_epi8(RGBA_DEFAULT_ALPHA);
			}

			RG = _mm_unpacklo_epi8(R_epi8, G_epi8);
			BA = _mm_unpacklo_epi8(B_epi8, A_epi8);
			RGBA = _mm_unpacklo_epi16(RG, BA);
			_mm_storeu_si128(outptr++, RGBA);

			RGBA = _mm_unpackhi_epi16(RG, BA);
			_mm_storeu_si128(outptr++, RGBA);

			RG = _mm_unpackhi_epi8(R_epi8, G_epi8);
			BA = _mm_unpackhi_epi8(B_epi8, A_epi8);
			RGBA = _mm_unpacklo_epi16(RG, BA);
			_mm_storeu_si128(outptr++, RGBA);

			RGBA = _mm_unpackhi_epi16(RG, BA);
			_mm_storeu_si128(outptr++, RGBA);

		}

		// Should have exited the loop with the column equal to the post processing column
	//	assert(column == post_column);

	}
}


/* ---- ConvertRGB48toRGB24_sse2 ---- */
void ConvertRGB48toRGB24_sse2(PIXEL *rlineptr, PIXEL *glineptr, PIXEL *blineptr,
					int pitchr, int pitchg, int pitchb,
					uint8_t *output_image,		// Row of reconstructed results
					int output_pitch,		// Distance between rows in bytes
					int width, int height, int precision, int color_space)
{
	//int num_channels = CODEC_NUM_CHANNELS;

	uint8_t *output = output_image;

	// Process 16 r,g,b coefficients per loop iteration
	const int column_step = 16;

	// Need to process two luma coefficients up to the last column to allow for chroma output
	const int last_column = width;
	int post_column = last_column - (last_column % column_step);

	// Need at least four luma values of border processing up to the last column
	//const int post_border = 2;

	int row;

	// Compute the amount of scaling required to reduce the output precision
	int descale_shift = (precision - 8);

	int shift = 8;
	float scale;

	scale = 64.0;
	shift-=2;

	// Adjust the end of the fast loop if necessary for border processing
	//if (post_column > (last_column - post_border))  // DAN08112004 - ignore end row calc -- use SSE to edge.
	//	post_column -= column_step;

	// Check that there is enough margin to accommodate border processing
//	assert(post_column <= (last_column - post_border));

	// Process each row of the strip


	for (row = 0; row < height; row++)
	{
		// The fast loop merges values from different phases to allow aligned stores
		__m128i *outptr;

		const __m128i value128_epi16 = _mm_set1_epi16(128);
		const __m128i value128_epi8 = _mm_set1_epi8(128);

		__m128i limiterRGB = _mm_set1_epi16(0x7fff - 0x00ff);
		unsigned char Rbuffer[16];
		unsigned char Gbuffer[16];
		unsigned char Bbuffer[16];

		__m128i *r_ptr = (__m128i *)&Rbuffer[0];
		__m128i *g_ptr = (__m128i *)&Gbuffer[0];
		__m128i *b_ptr = (__m128i *)&Bbuffer[0];


		// Start processing at the beginning of the row
		int column = 0;

		// Process the first two luma output points with special filters for the left border
		//int32_t even = 0;
		//int32_t odd = 0;

		PIXEL *gptr = glineptr,*rptr = rlineptr,*bptr = blineptr;
		uint8_t *outputline = &output[0];
		unsigned char *outbyteptr;

		__m128i rounding1_pi16 = _mm_set1_epi16(0); // for 6bit matm
		__m128i rounding2_pi16 = _mm_set1_epi16(0); // for 6bit matm

		if(descale_shift>=2)
		{
			int mask = (1<<(descale_shift-1))-1;
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 0);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 1);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 2);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 3);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 4);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 5);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 6);
			rounding1_pi16 = _mm_insert_epi16(rounding1_pi16, rand()&mask, 7);

			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 0);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 1);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 2);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 3);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 4);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 5);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 6);
			rounding2_pi16 = _mm_insert_epi16(rounding2_pi16, rand()&mask, 7);

			rounding1_pi16 = _mm_adds_epi16(rounding1_pi16, _mm_set1_epi16(10*mask/32)); //DAN20090601
			rounding2_pi16 = _mm_adds_epi16(rounding2_pi16, _mm_set1_epi16(10*mask/32));
		}


	// Advance to the next row of coefficients in each channel
		rptr += (pitchr / sizeof(PIXEL)) * row;
		gptr += (pitchg / sizeof(PIXEL)) * row;
		bptr += (pitchb / sizeof(PIXEL)) * row;

		// Advance the output pointer to the next row
		outputline += output_pitch * row;

		outbyteptr = (unsigned char *)outputline;

		outptr = (__m128i *)outputline;

		// The reconstruction filters use pixels starting at the first column
		for (; column < post_column; column += column_step)
		{
			int i;
			__m128i g1_output_epi16;
			__m128i g2_output_epi16;
			__m128i r1_output_epi16;
			__m128i r2_output_epi16;
			__m128i b1_output_epi16;
			__m128i b2_output_epi16;
			
			__m128i R_epi8, G_epi8, B_epi8;

			r1_output_epi16 = _mm_load_si128((__m128i *)rptr);	rptr += 8;
			r1_output_epi16 = _mm_adds_epi16(r1_output_epi16, rounding1_pi16);
			r1_output_epi16 = _mm_srai_epi16(r1_output_epi16, descale_shift);

			g1_output_epi16 = _mm_load_si128((__m128i *)gptr); gptr += 8;
			g1_output_epi16 = _mm_adds_epi16(g1_output_epi16, rounding1_pi16);
			g1_output_epi16 = _mm_srai_epi16(g1_output_epi16, descale_shift);

			b1_output_epi16 = _mm_load_si128((__m128i *)bptr); bptr += 8;
			b1_output_epi16 = _mm_adds_epi16(b1_output_epi16, rounding1_pi16);
			b1_output_epi16 = _mm_srai_epi16(b1_output_epi16, descale_shift);


			 r1_output_epi16 = _mm_adds_epi16(r1_output_epi16, limiterRGB);
			 r1_output_epi16 = _mm_subs_epu16(r1_output_epi16, limiterRGB);
			 r1_output_epi16 = _mm_subs_epi16(r1_output_epi16, value128_epi16);  //-128 to 127 so the 16 to 8 sign saturate will work

			 g1_output_epi16 = _mm_adds_epi16(g1_output_epi16, limiterRGB);
			 g1_output_epi16 = _mm_subs_epu16(g1_output_epi16, limiterRGB);
			 g1_output_epi16 = _mm_subs_epi16(g1_output_epi16, value128_epi16);  //-128 to 127 so the 16 to 8 sign saturate will work

			 b1_output_epi16 = _mm_adds_epi16(b1_output_epi16, limiterRGB);
			 b1_output_epi16 = _mm_subs_epu16(b1_output_epi16, limiterRGB);
			 b1_output_epi16 = _mm_subs_epi16(b1_output_epi16, value128_epi16);  //-128 to 127 so the 16 to 8 sign saturate will work




			r2_output_epi16 = _mm_load_si128((__m128i *)rptr);	rptr += 8;
			r2_output_epi16 = _mm_adds_epi16(r2_output_epi16, rounding2_pi16);
			r2_output_epi16 = _mm_srai_epi16(r2_output_epi16, descale_shift);

			g2_output_epi16 = _mm_load_si128((__m128i *)gptr); gptr += 8;
			g2_output_epi16 = _mm_adds_epi16(g2_output_epi16, rounding2_pi16);
			g2_output_epi16 = _mm_srai_epi16(g2_output_epi16, descale_shift);

			b2_output_epi16 = _mm_load_si128((__m128i *)bptr); bptr += 8;
			b2_output_epi16 = _mm_adds_epi16(b2_output_epi16, rounding2_pi16);
			b2_output_epi16 = _mm_srai_epi16(b2_output_epi16, descale_shift);



			 r2_output_epi16 = _mm_adds_epi16(r2_output_epi16, limiterRGB);
			 r2_output_epi16 = _mm_subs_epu16(r2_output_epi16, limiterRGB);
			 r2_output_epi16 = _mm_subs_epi16(r2_output_epi16, value128_epi16);  //-128 to 127 so the 16 to 8 sign saturate will work

			 g2_output_epi16 = _mm_adds_epi16(g2_output_epi16, limiterRGB);
			 g2_output_epi16 = _mm_subs_epu16(g2_output_epi16, limiterRGB);
			 g2_output_epi16 = _mm_subs_epi16(g2_output_epi16, value128_epi16);  //-128 to 127 so the 16 to 8 sign saturate will work

			 b2_output_epi16 = _mm_adds_epi16(b2_output_epi16, limiterRGB);
			 b2_output_epi16 = _mm_subs_epu16(b2_output_epi16, limiterRGB);
			 b2_output_epi16 = _mm_subs_epi16(b2_output_epi16, value128_epi16);  //-128 to 127 so the 16 to 8 sign saturate will work


			// Pack the RGB values
			R_epi8 = _mm_packs_epi16(b1_output_epi16, b2_output_epi16); //swapped with R
			R_epi8 = _mm_add_epi8(R_epi8,value128_epi8); //+128; 0 to 255
			G_epi8 = _mm_packs_epi16(g1_output_epi16, g2_output_epi16);
			G_epi8 = _mm_add_epi8(G_epi8,value128_epi8); //+128; 0 to 255
			B_epi8 = _mm_packs_epi16(r1_output_epi16, r2_output_epi16); //swapped with B
			B_epi8 = _mm_add_epi8(B_epi8,value128_epi8); //+128; 0 to 255

			_mm_storeu_si128(r_ptr, R_epi8);
			_mm_storeu_si128(g_ptr, G_epi8);
			_mm_storeu_si128(b_ptr, B_epi8);

			for(i=0; i<16; i++)
			{
				*outbyteptr++ = Rbuffer[i];
				*outbyteptr++ = Gbuffer[i];
				*outbyteptr++ = Bbuffer[i];
			}
/*


			RG = _mm_unpacklo_epi8(R_epi8, G_epi8);
			BA = _mm_unpacklo_epi8(B_epi8, _mm_set1_epi8(RGBA_DEFAULT_ALPHA));
			RGBA = _mm_unpacklo_epi16(RG, BA);
			_mm_storeu_si128(outptr++, RGBA);

			RGBA = _mm_unpackhi_epi16(RG, BA);
			_mm_storeu_si128(outptr++, RGBA);

			RG = _mm_unpackhi_epi8(R_epi8, G_epi8);
			BA = _mm_unpackhi_epi8(B_epi8, _mm_set1_epi8(RGBA_DEFAULT_ALPHA));
			RGBA = _mm_unpacklo_epi16(RG, BA);
			_mm_storeu_si128(outptr++, RGBA);

			RGBA = _mm_unpackhi_epi16(RG, BA);
			_mm_storeu_si128(outptr++, RGBA);
			*/
		}

		// Should have exited the loop with the column equal to the post processing column
	//	assert(column == post_column);

	}
}


/* ---- ConvertYUV16ToCbYCrY_8bit_sse2 ---- */
void ConvertYUV16ToCbYCrY_8bit_sse2(DECODER *decoder,
								int width,
								int height,
								int linenum,
								PIXEL16U *input,
								uint8_t *output,
								int pitch,
								int format,
								int whitepoint,
								int flags,
								int rgb2yuv[3][4],
								int yoffset)
{
	int planar = (flags & ACTIVEMETADATA_PLANAR);
	//int saturate = !(flags & ACTIVEMETADATA_PRESATURATED);
	PIXEL16U *input_row_ptr = (PIXEL16U *)input;
	PIXEL8U *output_row_ptr = (PIXEL8U *)output;
	//int input_row_pitch = width * 3;
	int output_row_pitch = width * 2;
	int row, column;


	// based on logic in bayer.c for other YUV conversions.
	// If the colorformatdone is set, we can have either planar or chunky 444 YUV
	//		use some dithering to create 8-bit 422 YUV values
	// If colorformat is not done, we have RGB data.  This needs to be converted to YUV first

	__m128i yyyyyyyy;
	__m128i uuuuuuuu;
	__m128i vvvvvvvv;
	__m128i tttttttt;
	__m128i ditheryy;
	__m128i ditheruu;
	__m128i dithervv;

	for(row=linenum; row<linenum+height; row++)
	{
		// set up dithering based on the line number
		if(row & 1)
		{
			ditheryy = _mm_set_epi16( 1, 15,  3, 13,  5, 11,  7,  9); // 5 bits of dither
			ditheruu = _mm_set_epi16( 2, 30,  6, 26, 10, 22, 14, 18);
			dithervv = _mm_set_epi16(18, 14, 22, 10, 26,  6, 30,  2);
		}
		else
		{
			ditheryy = _mm_set_epi16( 9,  7, 11,  5, 13,  3, 15,  1);
			ditheruu = _mm_set_epi16(18, 14, 22, 10, 26,  6, 30,  2);
			dithervv = _mm_set_epi16( 2, 30,  6, 26, 10, 22, 14, 18);
		}

		for(column=0; column<width; column+=8)
		{
			if(planar)
			{
				// load YUV from planes
				yyyyyyyy = _mm_loadu_si128((__m128i *)&input_row_ptr[0]);
				uuuuuuuu = _mm_loadu_si128((__m128i *)&input_row_ptr[width]);
				vvvvvvvv = _mm_loadu_si128((__m128i *)&input_row_ptr[width*2]);
				input_row_ptr+=8;

				yyyyyyyy = _mm_srli_epi16(yyyyyyyy, 4); //12-bit
				uuuuuuuu = _mm_srli_epi16(uuuuuuuu, 4); //12-bit
				vvvvvvvv = _mm_srli_epi16(vvvvvvvv, 4); //12-bit

			}
			else
			{
				// load YUV individually
				yyyyyyyy = _mm_insert_epi16(yyyyyyyy, input_row_ptr[0], 0);
				uuuuuuuu = _mm_insert_epi16(uuuuuuuu, input_row_ptr[1], 0);
				vvvvvvvv = _mm_insert_epi16(vvvvvvvv, input_row_ptr[2], 0);
				yyyyyyyy = _mm_insert_epi16(yyyyyyyy, input_row_ptr[3], 1);
				uuuuuuuu = _mm_insert_epi16(uuuuuuuu, input_row_ptr[4], 1);
				vvvvvvvv = _mm_insert_epi16(vvvvvvvv, input_row_ptr[5], 1);
				yyyyyyyy = _mm_insert_epi16(yyyyyyyy, input_row_ptr[6], 2);
				uuuuuuuu = _mm_insert_epi16(uuuuuuuu, input_row_ptr[7], 2);
				vvvvvvvv = _mm_insert_epi16(vvvvvvvv, input_row_ptr[8], 2);
				yyyyyyyy = _mm_insert_epi16(yyyyyyyy, input_row_ptr[9], 3);
				uuuuuuuu = _mm_insert_epi16(uuuuuuuu, input_row_ptr[10], 3);
				vvvvvvvv = _mm_insert_epi16(vvvvvvvv, input_row_ptr[11], 3);
				yyyyyyyy = _mm_insert_epi16(yyyyyyyy, input_row_ptr[12], 4);
				uuuuuuuu = _mm_insert_epi16(uuuuuuuu, input_row_ptr[13], 4);
				vvvvvvvv = _mm_insert_epi16(vvvvvvvv, input_row_ptr[14], 4);
				yyyyyyyy = _mm_insert_epi16(yyyyyyyy, input_row_ptr[15], 5);
				uuuuuuuu = _mm_insert_epi16(uuuuuuuu, input_row_ptr[16], 5);
				vvvvvvvv = _mm_insert_epi16(vvvvvvvv, input_row_ptr[17], 5);
				yyyyyyyy = _mm_insert_epi16(yyyyyyyy, input_row_ptr[18], 6);
				uuuuuuuu = _mm_insert_epi16(uuuuuuuu, input_row_ptr[19], 6);
				vvvvvvvv = _mm_insert_epi16(vvvvvvvv, input_row_ptr[20], 6);
				yyyyyyyy = _mm_insert_epi16(yyyyyyyy, input_row_ptr[21], 7);
				uuuuuuuu = _mm_insert_epi16(uuuuuuuu, input_row_ptr[22], 7);
				vvvvvvvv = _mm_insert_epi16(vvvvvvvv, input_row_ptr[23], 7);

				input_row_ptr += 24;
				
				yyyyyyyy = _mm_srli_epi16(yyyyyyyy, 4); //12-bit
				uuuuuuuu = _mm_srli_epi16(uuuuuuuu, 4); //12-bit
				vvvvvvvv = _mm_srli_epi16(vvvvvvvv, 4); //12-bit
			}
	
			//
			// dither to convert to 422, shift right to 8 bits
			//
			{
				yyyyyyyy = _mm_srai_epi16(yyyyyyyy, 1);
				uuuuuuuu = _mm_srai_epi16(uuuuuuuu, 1);
				vvvvvvvv = _mm_srai_epi16(vvvvvvvv, 1);

				yyyyyyyy = _mm_adds_epi16(yyyyyyyy, ditheryy);
				yyyyyyyy = _mm_srai_epi16(yyyyyyyy, 3);

				tttttttt = _mm_slli_si128(uuuuuuuu, 2);
				uuuuuuuu = _mm_adds_epi16(uuuuuuuu, tttttttt);
				uuuuuuuu = _mm_adds_epi16(uuuuuuuu, ditheruu);
				uuuuuuuu = _mm_srai_epi16(uuuuuuuu, 4);//5);

				tttttttt = _mm_slli_si128(vvvvvvvv, 2);
				vvvvvvvv = _mm_adds_epi16(vvvvvvvv, tttttttt);
				vvvvvvvv = _mm_adds_epi16(vvvvvvvv, dithervv);
				vvvvvvvv = _mm_srai_epi16(vvvvvvvv, 4);//5);
			}
			//
			// store the pixel values
			//
			output_row_ptr[2 * column + 0] = _mm_extract_epi16(uuuuuuuu, 1);
			output_row_ptr[2 * column + 1] = _mm_extract_epi16(yyyyyyyy, 0);
			output_row_ptr[2 * column + 2] = _mm_extract_epi16(vvvvvvvv, 1);
			output_row_ptr[2 * column + 3] = _mm_extract_epi16(yyyyyyyy, 1);

			output_row_ptr[2 * column + 4] = _mm_extract_epi16(uuuuuuuu, 3);
			output_row_ptr[2 * column + 5] = _mm_extract_epi16(yyyyyyyy, 2);
			output_row_ptr[2 * column + 6] = _mm_extract_epi16(vvvvvvvv, 3);
			output_row_ptr[2 * column + 7] = _mm_extract_epi16(yyyyyyyy, 3);

			output_row_ptr[2 * column + 8] = _mm_extract_epi16(uuuuuuuu, 5);
			output_row_ptr[2 * column + 9] = _mm_extract_epi16(yyyyyyyy, 4);
			output_row_ptr[2 * column + 10] = _mm_extract_epi16(vvvvvvvv, 5);
			output_row_ptr[2 * column + 11] = _mm_extract_epi16(yyyyyyyy, 5);

			output_row_ptr[2 * column + 12] = _mm_extract_epi16(uuuuuuuu, 7);
			output_row_ptr[2 * column + 13] = _mm_extract_epi16(yyyyyyyy, 6);
			output_row_ptr[2 * column + 14] = _mm_extract_epi16(vvvvvvvv, 7);
			output_row_ptr[2 * column + 15] = _mm_extract_epi16(yyyyyyyy, 7);
		}

		if(planar)
		{
			input_row_ptr += width*2;
		}
		output_row_ptr += output_row_pitch;
	}

}


#endif /* CFHD_HAS_X86_SSE2 */
