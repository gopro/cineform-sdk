/*! @file spatial_sse2.c
*
*  @brief x86 SSE2 horizontal spatial wavelet row kernel separated from Codec/spatial.c.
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
#include <emmintrin.h>

#include "filter.h"

void FilterHorizontalRow16s_sse2(PIXEL *input, PIXEL *lowpass, PIXEL *highpass, int width)
{
	int column_step = 16;
	int last_column = width - 2;
	int post_column = last_column - (last_column % column_step);
	int32_t sum;

	PIXEL *lowptr = lowpass;
	PIXEL *highptr = highpass;
	int column = 0;

	__m128i *input_ptr = (__m128i *)input;
	__m128i *lowpass_ptr;
	__m128i *highpass_ptr;
	__m128i input1_epi16;
	__m128i mask_epi16;
	int highpass_value;

	sum = 0;
	sum +=  5 * input[column + 0];
	sum -= 11 * input[column + 1];
	sum +=  4 * input[column + 2];
	sum +=  4 * input[column + 3];
	sum -=  1 * input[column + 4];
	sum -=  1 * input[column + 5];
	sum += ROUNDING(sum, 8);
	sum = DivideByShift(sum, 3);
	highpass_value = SATURATE(sum);

	input_ptr = (__m128i *)&input[column];
	assert(ISALIGNED16(input_ptr));
	input1_epi16 = _mm_load_si128(input_ptr++);

	lowpass_ptr = (__m128i *)lowptr;
	highpass_ptr = (__m128i *)highptr;
	assert(ISALIGNED16(lowpass_ptr));
	assert(ISALIGNED16(highpass_ptr));

	mask_epi16 = _mm_set1_epi32(0x0000FFFF);
	(void)mask_epi16;

	for (; column < post_column; column += column_step)
	{
		__m128i input2_epi16;
		__m128i shift2_epi16;
		__m128i half_epi16;
		__m128i sum1_epi16;
		__m128i sum2_epi16;
		__m128i sum1b_epi16;
		__m128i sum2b_epi16;
		__m128i low1_epi16;
		__m128i low2_epi16;

		/* First eight input pairs -> four output points */
		sum1_epi16 = _mm_setzero_si128();
		sum1_epi16 = _mm_subs_epi16(sum1_epi16, input1_epi16);

		assert(ISALIGNED16(input_ptr));
		input2_epi16 = _mm_load_si128(input_ptr++);

		low1_epi16 = input1_epi16;

		shift2_epi16 = _mm_slli_si128(input2_epi16, 7 * 2);
		input1_epi16 = _mm_srli_si128(input1_epi16, 1 * 2);
		input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);
		sum1_epi16 = _mm_subs_epi16(sum1_epi16, input1_epi16);
		low1_epi16 = _mm_adds_epi16(low1_epi16, input1_epi16);
		low1_epi16 = _mm_slli_epi32(low1_epi16, 16);
		low1_epi16 = _mm_srai_epi32(low1_epi16, 16);

		shift2_epi16 = _mm_slli_si128(input2_epi16, 6 * 2);
		input1_epi16 = _mm_srli_si128(input1_epi16, 1 * 2);
		input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);
		sum1b_epi16 = input1_epi16;

		shift2_epi16 = _mm_slli_si128(input2_epi16, 5 * 2);
		input1_epi16 = _mm_srli_si128(input1_epi16, 1 * 2);
		input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);
		sum1b_epi16 = _mm_subs_epi16(sum1b_epi16, input1_epi16);

		shift2_epi16 = _mm_slli_si128(input2_epi16, 4 * 2);
		input1_epi16 = _mm_srli_si128(input1_epi16, 1 * 2);
		input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);
		sum1_epi16 = _mm_adds_epi16(sum1_epi16, input1_epi16);

		shift2_epi16 = _mm_slli_si128(input2_epi16, 3 * 2);
		input1_epi16 = _mm_srli_si128(input1_epi16, 1 * 2);
		input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);
		sum1_epi16 = _mm_adds_epi16(sum1_epi16, input1_epi16);

		half_epi16 = _mm_set1_epi16(4);
		sum1_epi16 = _mm_adds_epi16(sum1_epi16, half_epi16);
		sum1_epi16 = _mm_srai_epi16(sum1_epi16, 3);
		sum1_epi16 = _mm_adds_epi16(sum1_epi16, sum1b_epi16);
		sum1_epi16 = _mm_slli_epi32(sum1_epi16, 16);
		sum1_epi16 = _mm_srai_epi32(sum1_epi16, 16);

		input1_epi16 = input2_epi16;

		/* Second eight input pairs -> four output points */
		sum2_epi16 = _mm_setzero_si128();
		sum2_epi16 = _mm_subs_epi16(sum2_epi16, input1_epi16);

		assert(ISALIGNED16(input_ptr));
		input2_epi16 = _mm_load_si128(input_ptr++);

		low2_epi16 = input1_epi16;

		shift2_epi16 = _mm_slli_si128(input2_epi16, 7 * 2);
		input1_epi16 = _mm_srli_si128(input1_epi16, 1 * 2);
		input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);
		sum2_epi16 = _mm_subs_epi16(sum2_epi16, input1_epi16);
		low2_epi16 = _mm_adds_epi16(low2_epi16, input1_epi16);
		low2_epi16 = _mm_slli_epi32(low2_epi16, 16);
		low2_epi16 = _mm_srai_epi32(low2_epi16, 16);

		shift2_epi16 = _mm_slli_si128(input2_epi16, 6 * 2);
		input1_epi16 = _mm_srli_si128(input1_epi16, 1 * 2);
		input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);
		sum2b_epi16 = input1_epi16;

		shift2_epi16 = _mm_slli_si128(input2_epi16, 5 * 2);
		input1_epi16 = _mm_srli_si128(input1_epi16, 1 * 2);
		input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);
		sum2b_epi16 = _mm_subs_epi16(sum2b_epi16, input1_epi16);

		shift2_epi16 = _mm_slli_si128(input2_epi16, 4 * 2);
		input1_epi16 = _mm_srli_si128(input1_epi16, 1 * 2);
		input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);
		sum2_epi16 = _mm_adds_epi16(sum2_epi16, input1_epi16);

		shift2_epi16 = _mm_slli_si128(input2_epi16, 3 * 2);
		input1_epi16 = _mm_srli_si128(input1_epi16, 1 * 2);
		input1_epi16 = _mm_or_si128(input1_epi16, shift2_epi16);
		sum2_epi16 = _mm_adds_epi16(sum2_epi16, input1_epi16);

		sum2_epi16 = _mm_adds_epi16(sum2_epi16, half_epi16);
		sum2_epi16 = _mm_srai_epi16(sum2_epi16, 3);
		sum2_epi16 = _mm_adds_epi16(sum2_epi16, sum2b_epi16);
		sum2_epi16 = _mm_slli_epi32(sum2_epi16, 16);
		sum2_epi16 = _mm_srai_epi32(sum2_epi16, 16);

		low1_epi16 = _mm_packs_epi32(low1_epi16, low2_epi16);
		sum1_epi16 = _mm_packs_epi32(sum1_epi16, sum2_epi16);

		_mm_store_si128(lowpass_ptr++, low1_epi16);

		sum2_epi16 = _mm_srli_si128(sum1_epi16, 7 * 2);
		sum1_epi16 = _mm_slli_si128(sum1_epi16, 1 * 2);
		sum1_epi16 = _mm_insert_epi16(sum1_epi16, highpass_value, 0);
		highpass_value = _mm_cvtsi128_si32(sum2_epi16);
		_mm_store_si128(highpass_ptr++, sum1_epi16);

		input1_epi16 = input2_epi16;
	}

	assert(column == post_column);
	lowptr = (PIXEL *)lowpass_ptr;
	highptr = (PIXEL *)highpass_ptr;

	for (; column < last_column; column += 2)
	{
		sum = input[column] + input[column + 1];
		*(lowptr++) = SATURATE(sum);

		sum = 0;
		sum -= input[column - 2];
		sum -= input[column - 1];
		sum += input[column + 2];
		sum += input[column + 3];
		sum += ROUNDING(sum, 8);
		sum = DivideByShift(sum, 3);
		sum += input[column + 0];
		sum -= input[column + 1];
		*(highptr++) = SATURATE(sum);
	}

	assert(column == last_column);

	sum = input[column] + input[column + 1];
	*(lowptr++) = SATURATE(sum);

	sum = 0;
	sum += 11 * input[column + 0];
	sum -=  5 * input[column + 1];
	sum -=  4 * input[column - 1];
	sum -=  4 * input[column - 2];
	sum +=  1 * input[column - 3];
	sum +=  1 * input[column - 4];
	sum += ROUNDING(sum, 8);
	sum = DivideByShift(sum, 3);
	*(highptr++) = SATURATE(sum);
}

#endif /* CFHD_HAS_X86_SSE2 */
