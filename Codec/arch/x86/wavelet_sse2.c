/*! @file wavelet_sse2.c
*
*  @brief x86 SSE2 wavelet row kernels separated from Codec/wavelet.c.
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

void InvertTemporalRow16s_sse2(const PIXEL *lowpass, const PIXEL *highpass,
                               PIXEL *even, PIXEL *odd, int width)
{
	int column = 0;
	const __m128i *low_ptr = (const __m128i *)lowpass;
	const __m128i *high_ptr = (const __m128i *)highpass;
	__m128i *even_ptr = (__m128i *)even;
	__m128i *odd_ptr = (__m128i *)odd;

	const int column_step = 8;
	const int post_column = width - (width % column_step);

	for (; column < post_column; column += column_step)
	{
		__m128i low_epi16;
		__m128i high_epi16;
		__m128i even_epi16;
		__m128i odd_epi16;

		assert(ISALIGNED16(low_ptr));
		assert(ISALIGNED16(high_ptr));

		low_epi16 = _mm_load_si128(low_ptr++);
		high_epi16 = _mm_load_si128(high_ptr++);

		even_epi16 = _mm_subs_epi16(low_epi16, high_epi16);
		even_epi16 = _mm_srai_epi16(even_epi16, 1);
		_mm_store_si128(even_ptr++, even_epi16);

		odd_epi16 = _mm_adds_epi16(low_epi16, high_epi16);
		odd_epi16 = _mm_srai_epi16(odd_epi16, 1);
		_mm_store_si128(odd_ptr++, odd_epi16);
	}

	assert(column == post_column);

	if (column < width)
	{
		InvertTemporalRow16s_scalar(lowpass + column, highpass + column,
		                            even + column, odd + column,
		                            width - column);
	}
}

void FilterVerticalMiddleRow6Tap16s_sse2(PIXEL *lowpass[6], PIXEL *highpass[6],
                                         int offset,
                                         PIXEL *lowlow_out, PIXEL *highlow_out,
                                         PIXEL *lowhigh_out, PIXEL *highhigh_out,
                                         int width)
{
	__m128i *lowlow_ptr = (__m128i *)lowlow_out;
	__m128i *highlow_ptr = (__m128i *)highlow_out;
	__m128i *lowhigh_ptr = (__m128i *)lowhigh_out;
	__m128i *highhigh_ptr = (__m128i *)highhigh_out;
	__m128i half_epi16 = _mm_set1_epi16(4);

	const int column_step = 8;
	const int post_column = width - (width % column_step);
	int column = 0;

	for (; column < post_column; column += column_step)
	{
		__m128i low_epi16;
		__m128i sum_epi16;
		__m128i sum8_epi16;
		__m128i quad_epi16;

		/* Vertical filters on horizontal lowpass */
		quad_epi16 = _mm_load_si128((__m128i *)&lowpass[0][offset]);
		sum_epi16 = _mm_setzero_si128();
		sum_epi16 = _mm_subs_epi16(sum_epi16, quad_epi16);

		quad_epi16 = _mm_load_si128((__m128i *)&lowpass[1][offset]);
		sum_epi16 = _mm_subs_epi16(sum_epi16, quad_epi16);

		quad_epi16 = _mm_load_si128((__m128i *)&lowpass[2][offset]);
		low_epi16 = quad_epi16;
		sum8_epi16 = _mm_setzero_si128();
		sum8_epi16 = _mm_adds_epi16(sum8_epi16, quad_epi16);

		quad_epi16 = _mm_load_si128((__m128i *)&lowpass[3][offset]);
		low_epi16 = _mm_adds_epi16(low_epi16, quad_epi16);
		_mm_store_si128(lowlow_ptr++, low_epi16);

		sum8_epi16 = _mm_subs_epi16(sum8_epi16, quad_epi16);

		quad_epi16 = _mm_load_si128((__m128i *)&lowpass[4][offset]);
		sum_epi16 = _mm_adds_epi16(sum_epi16, quad_epi16);

		quad_epi16 = _mm_load_si128((__m128i *)&lowpass[5][offset]);
		sum_epi16 = _mm_adds_epi16(sum_epi16, quad_epi16);

		sum_epi16 = _mm_adds_epi16(sum_epi16, half_epi16);
		sum_epi16 = _mm_srai_epi16(sum_epi16, 3);
		sum_epi16 = _mm_adds_epi16(sum_epi16, sum8_epi16);
		_mm_store_si128(highlow_ptr++, sum_epi16);

		/* Vertical filters on horizontal highpass */
		sum_epi16 = _mm_setzero_si128();
		quad_epi16 = _mm_load_si128((__m128i *)&highpass[0][offset]);
		sum_epi16 = _mm_subs_epi16(sum_epi16, quad_epi16);

		quad_epi16 = _mm_load_si128((__m128i *)&highpass[1][offset]);
		sum_epi16 = _mm_subs_epi16(sum_epi16, quad_epi16);

		quad_epi16 = _mm_load_si128((__m128i *)&highpass[2][offset]);
		low_epi16 = quad_epi16;
		sum8_epi16 = _mm_setzero_si128();
		sum8_epi16 = _mm_adds_epi16(sum8_epi16, quad_epi16);

		quad_epi16 = _mm_load_si128((__m128i *)&highpass[3][offset]);
		low_epi16 = _mm_adds_epi16(low_epi16, quad_epi16);
		_mm_store_si128(lowhigh_ptr++, low_epi16);

		sum8_epi16 = _mm_subs_epi16(sum8_epi16, quad_epi16);

		quad_epi16 = _mm_load_si128((__m128i *)&highpass[4][offset]);
		sum_epi16 = _mm_adds_epi16(sum_epi16, quad_epi16);

		quad_epi16 = _mm_load_si128((__m128i *)&highpass[5][offset]);
		sum_epi16 = _mm_adds_epi16(sum_epi16, quad_epi16);

		sum_epi16 = _mm_adds_epi16(sum_epi16, half_epi16);
		sum_epi16 = _mm_srai_epi16(sum_epi16, 3);
		sum_epi16 = _mm_adds_epi16(sum_epi16, sum8_epi16);
		_mm_store_si128(highhigh_ptr++, sum_epi16);

		offset += column_step;
	}

	assert(column == post_column);

	if (column < width)
	{
		FilterVerticalMiddleRow6Tap16s_scalar(lowpass, highpass, offset,
		                                      lowlow_out + column,
		                                      highlow_out + column,
		                                      lowhigh_out + column,
		                                      highhigh_out + column,
		                                      width - column);
	}
}

#endif /* CFHD_HAS_X86_SSE2 */
