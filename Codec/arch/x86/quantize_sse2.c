/*! @file quantize_sse2.c
*
*  @brief x86 SSE2 quantization and dequantization kernels.
*
*  Separated from Codec/quantize.c so the portable core stays ISA-neutral.
*  Only compiled on x86/x64 builds with _XMMOPT=1 (CFHD_HAS_X86_SSE2).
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

#include <assert.h>
#include <string.h>
#include <emmintrin.h>

#include "quantize.h"
#include "filter.h"
#include "convert.h"

#define PREFETCH (1 && _PREFETCH)

void QuantizeRow16s_sse2(PIXEL16S *rowptr, int length, int divisor)
{
	short multiplier;
	int column = 0;

	__m128i *group_ptr = (__m128i *)rowptr;
	__m128i zero_si128 = _mm_setzero_si128();
	__m128i quant_epi16;
	__m128i sign1_epi16;
	__m128i input1_epi16;
	__m128i output1_epi16;

	const int column_step = 8;
	const int post_column = length - (length % column_step);

	if (divisor <= 1) return;

	multiplier = (uint32_t)(1 << 16) / divisor;
	quant_epi16 = _mm_set1_epi16(multiplier);

	for (; column < post_column; column += column_step)
	{
		input1_epi16 = _mm_load_si128(group_ptr);
		sign1_epi16 = _mm_cmplt_epi16(input1_epi16, zero_si128);

		input1_epi16 = _mm_xor_si128(input1_epi16, sign1_epi16);
		input1_epi16 = _mm_sub_epi16(input1_epi16, sign1_epi16);

		output1_epi16 = _mm_mulhi_epu16(input1_epi16, quant_epi16);

		output1_epi16 = _mm_xor_si128(output1_epi16, sign1_epi16);
		output1_epi16 = _mm_sub_epi16(output1_epi16, sign1_epi16);

		_mm_store_si128(group_ptr++, output1_epi16);
	}

	assert(column == post_column);

	if (column < length)
	{
		QuantizeRow16s_scalar(rowptr + column, length - column, divisor);
	}
}

void QuantizeRow16sTo16s_sse2(PIXEL *input, PIXEL *output, int length,
                              int divisor, int midpoint_prequant)
{
	uint32_t multiplier;
	int column = 0;

	__m128i *input_ptr = (__m128i *)input;
	__m128i *output_ptr = (__m128i *)output;
	__m128i zero_si128 = _mm_setzero_si128();
	__m128i quant_epi16;
	__m128i sign1_epi16;
	__m128i input1_epi16;
	__m128i output1_epi16;
	__m128i offset_epi16;

	const int column_step = 8;
	const int post_column = length - (length % column_step);

#if MIDPOINT_PREQUANT
	int prequant_midpoint = 0;
	if (midpoint_prequant >= 2 && midpoint_prequant < 9)
	{
		prequant_midpoint = divisor / midpoint_prequant;
		if (midpoint_prequant == 2)
		{
			if (prequant_midpoint)
				prequant_midpoint--;
		}
	}
#endif

	if (divisor <= 1)
	{
		memcpy(output, input, length * sizeof(PIXEL));
		return;
	}

	multiplier = (uint32_t)(1 << 16) / divisor;
	quant_epi16 = _mm_set1_epi16((short)multiplier);

#if MIDPOINT_PREQUANT
	offset_epi16 = _mm_set1_epi16((short)prequant_midpoint);
#endif

	for (; column < post_column; column += column_step)
	{
		input1_epi16 = _mm_load_si128(input_ptr++);
		sign1_epi16 = _mm_cmplt_epi16(input1_epi16, zero_si128);

		input1_epi16 = _mm_xor_si128(input1_epi16, sign1_epi16);
		input1_epi16 = _mm_sub_epi16(input1_epi16, sign1_epi16);

#if MIDPOINT_PREQUANT
		input1_epi16 = _mm_add_epi16(input1_epi16, offset_epi16);
#endif

		output1_epi16 = _mm_mulhi_epu16(input1_epi16, quant_epi16);

		output1_epi16 = _mm_xor_si128(output1_epi16, sign1_epi16);
		output1_epi16 = _mm_sub_epi16(output1_epi16, sign1_epi16);

		_mm_stream_si128(output_ptr++, output1_epi16);
	}

	assert(column == post_column);

	if (column < length)
	{
		QuantizeRow16sTo16s_scalar(input + column, output + column,
		                           length - column, divisor, midpoint_prequant);
	}
}

void QuantizeRow16sTo8s_sse2(PIXEL16S *input, PIXEL8S *output, int length,
                             int divisor, int midpoint_prequant)
{
	unsigned short multiplier;
	int column = 0;

	__m128i *input_ptr = (__m128i *)input;
	__m128i *output_ptr = (__m128i *)output;
	__m128i zero_si128 = _mm_setzero_si128();
	__m128i quant_epi16;
	__m128i sign1_epi16;
	__m128i sign2_epi16;
	__m128i input1_epi16;
	__m128i input2_epi16;
	__m128i output1_epi16;
	__m128i output2_epi16;
	__m128i output_epi8;
	__m128i offset_epi16;

	const int column_step = 16;
	const int post_column = length - (length % column_step);

#if MIDPOINT_PREQUANT
	int prequant_midpoint = 0;
	if (midpoint_prequant >= 2 && midpoint_prequant < 9)
	{
		prequant_midpoint = divisor / midpoint_prequant;
		if (midpoint_prequant == 2)
		{
			if (prequant_midpoint)
				prequant_midpoint--;
		}
	}
#endif

	if (divisor <= 1)
	{
		ROI roi = {length, 1};
		Convert16sTo8s(input, 0, output, 0, roi);
		return;
	}

	multiplier = (unsigned short)((uint32_t)(1 << 16) / divisor);
	quant_epi16 = _mm_set1_epi16((short)multiplier);

	if (post_column > 0)
	{
		input1_epi16 = _mm_load_si128(input_ptr++);

#if MIDPOINT_PREQUANT
		offset_epi16 = _mm_set1_epi16((short)prequant_midpoint);
#endif

		for (; column < post_column; column += column_step)
		{
			input2_epi16 = _mm_load_si128(input_ptr++);

			sign1_epi16 = _mm_cmplt_epi16(input1_epi16, zero_si128);
			input1_epi16 = _mm_xor_si128(input1_epi16, sign1_epi16);
			input1_epi16 = _mm_sub_epi16(input1_epi16, sign1_epi16);
#if MIDPOINT_PREQUANT
			input1_epi16 = _mm_add_epi16(input1_epi16, offset_epi16);
#endif
			output1_epi16 = _mm_mulhi_epu16(input1_epi16, quant_epi16);
			output1_epi16 = _mm_xor_si128(output1_epi16, sign1_epi16);
			output1_epi16 = _mm_sub_epi16(output1_epi16, sign1_epi16);

			input1_epi16 = _mm_load_si128(input_ptr++);

			sign2_epi16 = _mm_cmplt_epi16(input2_epi16, zero_si128);
			input2_epi16 = _mm_xor_si128(input2_epi16, sign2_epi16);
			input2_epi16 = _mm_sub_epi16(input2_epi16, sign2_epi16);
#if MIDPOINT_PREQUANT
			input2_epi16 = _mm_add_epi16(input2_epi16, offset_epi16);
#endif
			output2_epi16 = _mm_mulhi_epu16(input2_epi16, quant_epi16);
			output2_epi16 = _mm_xor_si128(output2_epi16, sign2_epi16);
			output2_epi16 = _mm_sub_epi16(output2_epi16, sign2_epi16);

			output_epi8 = _mm_packs_epi16(output1_epi16, output2_epi16);
			_mm_store_si128(output_ptr++, output_epi8);
		}
	}

	assert(column == post_column);

	if (column < length)
	{
		QuantizeRow16sTo8s_scalar(input + column, output + column,
		                          length - column, divisor, midpoint_prequant);
	}
}

void DequantizeBandRow_sse2(PIXEL8S *input, int width,
                            int quantization, PIXEL *output)
{
	int column = 0;

#if !MIDPOINT_PREQUANT
	const int midpoint = (1 * quantization) / 2;
#endif

	const int row_size = width * (int)sizeof(PIXEL);
	const size_t prefetch_size = 2 * _CACHE_LINE_SIZE;
	const size_t prefetch_offset = 1 * ALIGN(row_size, prefetch_size);

	const int column_step = 16;
	const int post_column = width - (width % column_step);

	__m128i *input_ptr = (__m128i *)input;
	__m128i *output_ptr = (__m128i *)output;
	__m128i quant_epi16 = _mm_set1_epi16((short)quantization);
	__m128i input1_epi8;
	__m128i input2_epi8;
	__m128i input1_epi16;
	__m128i input2_epi16;
	__m128i output_epi16;
	__m128i sign_epi8;
	__m128i sign1_epi16;
	__m128i sign2_epi16;
	__m128i zero_si128 = _mm_setzero_si128();

	assert(ISALIGNED16(input));
	assert(ISALIGNED16(output));

	if (post_column > 0)
	{
		input1_epi8 = _mm_load_si128(input_ptr++);
		sign_epi8 = _mm_cmpgt_epi8(zero_si128, input1_epi8);
		input1_epi8 = _mm_xor_si128(input1_epi8, sign_epi8);
		input1_epi8 = _mm_subs_epi8(input1_epi8, sign_epi8);

		input1_epi16 = _mm_unpacklo_epi8(input1_epi8, zero_si128);
		sign1_epi16 = _mm_unpacklo_epi8(sign_epi8, sign_epi8);

		for (; column < post_column; column += column_step)
		{
#if (1 && PREFETCH)
			cfhd_prefetch_t2((const char *)input_ptr + prefetch_offset);
#endif
			input2_epi8 = _mm_load_si128(input_ptr++);

			input2_epi16 = _mm_unpackhi_epi8(input1_epi8, zero_si128);
			sign2_epi16 = _mm_unpackhi_epi8(sign_epi8, sign_epi8);

			output_epi16 = _mm_mullo_epi16(input1_epi16, quant_epi16);
#if !MIDPOINT_PREQUANT
			{
				__m128i offset_epi16 = _mm_set1_epi16((short)midpoint);
				__m128i mask_epi16 = _mm_cmpeq_epi16(output_epi16, zero_si128);
				offset_epi16 = _mm_andnot_si128(mask_epi16, offset_epi16);
				output_epi16 = _mm_add_epi16(output_epi16, offset_epi16);
			}
#endif
			output_epi16 = _mm_xor_si128(output_epi16, sign1_epi16);
			output_epi16 = _mm_sub_epi16(output_epi16, sign1_epi16);
			_mm_store_si128(output_ptr++, output_epi16);

			output_epi16 = _mm_mullo_epi16(input2_epi16, quant_epi16);
#if !MIDPOINT_PREQUANT
			{
				__m128i offset_epi16 = _mm_set1_epi16((short)midpoint);
				__m128i mask_epi16 = _mm_cmpeq_epi16(output_epi16, zero_si128);
				offset_epi16 = _mm_andnot_si128(mask_epi16, offset_epi16);
				output_epi16 = _mm_add_epi16(output_epi16, offset_epi16);
			}
#endif
			output_epi16 = _mm_xor_si128(output_epi16, sign2_epi16);
			output_epi16 = _mm_sub_epi16(output_epi16, sign2_epi16);
			_mm_store_si128(output_ptr++, output_epi16);

			input1_epi8 = input2_epi8;
			sign_epi8 = _mm_cmpgt_epi8(zero_si128, input1_epi8);
			input1_epi8 = _mm_xor_si128(input1_epi8, sign_epi8);
			input1_epi8 = _mm_subs_epi8(input1_epi8, sign_epi8);

			input1_epi16 = _mm_unpacklo_epi8(input1_epi8, zero_si128);
			sign1_epi16 = _mm_unpacklo_epi8(sign_epi8, sign_epi8);
		}
	}

	assert(column == post_column);

	if (column < width)
	{
		DequantizeBandRow_scalar(input + column, width - column, quantization, output + column);
	}
}

#endif /* CFHD_HAS_X86_SSE2 */
