/*! @file temporal_sse2.c
*
*  @brief x86 SSE2 temporal row kernel separated from Codec/temporal.c.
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

void FilterTemporalRow16s_sse2(PIXEL *row1, PIXEL *row2, int length,
                               PIXEL *lowpass, PIXEL *highpass, int offset)
{
	int column_step = 8;
	int post_column = length - (length % column_step);
	int column = 0;

	__m128i *input1_ptr = (__m128i *)row1;
	__m128i *input2_ptr = (__m128i *)row2;
	__m128i *lowpass_ptr = (__m128i *)lowpass;
	__m128i *highpass_ptr = (__m128i *)highpass;

	__m128i temp1_epi16;
	__m128i diff1_epi16;
	__m128i input1_epi16;
	__m128i input2_epi16;

#if _ENCODE_CHROMA_OFFSET
	__m128i offset_epi16 = _mm_set1_epi16(offset);
#endif

	assert(ISALIGNED16(input1_ptr));
	assert(ISALIGNED16(input2_ptr));
	assert(ISALIGNED16(lowpass_ptr));
	assert(ISALIGNED16(highpass_ptr));

	input1_epi16 = _mm_load_si128(input1_ptr++);
	input2_epi16 = _mm_load_si128(input2_ptr++);

	for (; column < post_column; column += column_step)
	{
		__m128i input3_epi16 = _mm_load_si128(input1_ptr++);
		__m128i input4_epi16 = _mm_load_si128(input2_ptr++);

#if _ENCODE_CHROMA_OFFSET
		input1_epi16 = _mm_subs_epi16(input1_epi16, offset_epi16);
		input2_epi16 = _mm_subs_epi16(input2_epi16, offset_epi16);
#endif
		temp1_epi16 = _mm_adds_epi16(input1_epi16, input2_epi16);
		_mm_store_si128(lowpass_ptr++, temp1_epi16);

		diff1_epi16 = _mm_subs_epi16(input2_epi16, input1_epi16);
		_mm_store_si128(highpass_ptr++, diff1_epi16);

		input1_epi16 = input3_epi16;
		input2_epi16 = input4_epi16;
	}

	assert(column == post_column);

	if (column < length)
	{
		FilterTemporalRow16s_scalar(row1 + column, row2 + column, length - column,
		                            lowpass + column, highpass + column, offset);
	}
}

#endif /* CFHD_HAS_X86_SSE2 */
