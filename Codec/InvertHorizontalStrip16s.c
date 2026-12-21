/*! @file InvertHorizontalStrip16s.c

*  @brief 
*
*  @version 1.0.0
*
*  (C) Copyright 2017 GoPro Inc (http://gopro.com/).
*
*  Licensed under either:
*  - Apache License, Version 2.0, http://www.apache.org/licenses/LICENSE-2.0  
*  - MIT license, http://opensource.org/licenses/MIT
*  at your option.
*
*  Unless required by applicable law or agreed to in writing, software
*  distributed under the License is distributed on an "AS IS" BASIS,
*  WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
*  See the License for the specific language governing permissions and
*  limitations under the License.
*
*/
#include "config.h"
#include "cfhd_simd.h"
#include "timing.h"

#ifndef DEBUG
#define DEBUG  (1 && _DEBUG)
#endif
#define TIMING (1 && _TIMING)

#define PREFETCH (1 && _PREFETCH)

#include <assert.h>
#include <math.h>
#include <limits.h>

#include "spatial.h"
#include "filter.h"			// Declarations of filter routines
//#include "image.h"		// Image processing data types
//#include "ipp.h"			// Use Intel Performance Primitives
//#include "debug.h"
#include "codec.h"
#include "buffer.h"
#include "quantize.h"
#include "convert.h"
#include "decoder.h"
#include "bayer.h"
#include "swap.h"
#include "RGB2YUV.h"

#define _PREROLL 1		// Enable loop preprocessing for memory alignment

// Forward reference (to avoid including encoder.h)
//typedef struct encoder ENCODER;
struct encoder;

#if DEBUG
// Make the logfile available for debugging
#include <stdio.h>
extern FILE *logfile;
#endif

#ifndef _QUANTIZE_SPATIAL_LOWPASS
#define _QUANTIZE_SPATIAL_LOWPASS	0
#endif

//#ifndef _UNALIGNED
//#define _UNALIGNED	0
//#endif
#ifndef _UNALIGNED
#define _UNALIGNED	0
//#elif (_UNALIGNED == 1)    // Hack for VS2012 and beyond as default behavior for VS sets _UNALIGNED == __unaligned keyword)
//do nothing
#else
#undef _UNALIGNED
#define _UNALIGNED	0
#endif

#ifndef _FASTLOOP
#define _FASTLOOP	1
#endif


// Shifts used to remove prescaling in the thumbnail spatial transform
#define V210_HORIZONTAL_SHIFT	2
#define V210_VERTICAL_SHIFT		0











// Apply the inverse horizontal transform to reconstruct a strip of rows
void InvertHorizontalStrip16s_scalar(PIXEL *lowpass_band,	// Horizontal lowpass coefficients
							  int lowpass_pitch,	// Distance between rows in bytes
							  PIXEL *highpass_band,	// Horizontal highpass coefficients
							  int highpass_pitch,	// Distance between rows in bytes
							  PIXEL *output_image,	// Row of reconstructed results
							  int output_pitch,		// Distance between rows in bytes
							  ROI roi)				// Height and width of the strip
{
	int height = roi.height;
	int width = roi.width;
	PIXEL *lowpass = lowpass_band;
	PIXEL *highpass = highpass_band;
	PIXEL *output = output_image;
	const int column_step = 8;
	const int last_column = width - 1;
	int post_column = last_column - (last_column % column_step);
	int row;

	// Convert the pitch to units of pixels
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	// Adjust the end of the fast loop if necessary
	if (post_column == last_column)
		post_column -= column_step;

	// Process each row of the strip
	for (row = 0; row < height; row++)
	{

		PIXEL *colptr;

		int32_t even;
		int32_t odd;

		// Start processing at the beginning of the row
		int column = 0;

		// Process the first two output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowpass[column + 0];
		even -=  4 * lowpass[column + 1];
		even +=  1 * lowpass[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highpass[column];
		even >>= 1;//DAN20050913 - DivideByShift(even, 1);

#if _UNALIGNED
		// Place the even result in the even column
		output[0] = SATURATE(even);
#else
		// The output value will be stored later
		//remainder[0] = SATURATE(even);
#endif
		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowpass[column + 0];
		odd += 4 * lowpass[column + 1];
		odd -= 1 * lowpass[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highpass[column];
		odd >>= 1;//DAN20050913 - DivideByShift(odd, 1);

#if _UNALIGNED
		// Place the odd result in the odd column
		output[1] = SATURATE(odd);
#else
		// The output value will be stored later
		//remainder[1] = SATURATE(odd);
#endif


		// The fast processing loop is one column behind the actual column
		column++;

		colptr = output;

#if _UNALIGNED
		// The last two output points have already been stored
#elif 0
		// Store the last two output points produced by the loop
		*(colptr++) = remainder[0];
		*(colptr++) = remainder[1];
#else
		// Store the last two output points produced by the loop
		*(colptr++) = SATURATE(even);
		*(colptr++) = SATURATE(odd);
#endif

		// Process the rest of the columns up to the last column in the row
		for (; column < last_column; column++)
		{
			short even = 0;		// Result of convolution with even filter
			short odd = 0;		// Result of convolution with odd filter

			// Apply the even reconstruction filter to the lowpass band

			even += lowpass[column - 1];
			even -= lowpass[column + 1];
			even += 4;  //DAN20050921
			even >>= 3;
			even += lowpass[column + 0];

			// Add the highpass correction
			even += highpass[column];
			even >>= 1;//DAN20050913 - DivideByShift(even, 1);

			// Place the even result in the even column
			*(colptr++) = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowpass[column - 1];
			odd += lowpass[column + 1];
			odd += 4;   //DAN20050921
			odd >>= 3;
			odd += lowpass[column + 0];

			// Subtract the highpass correction
			odd -= highpass[column];
			odd >>= 1;//DAN20050913 - DivideByShift(odd, 1);

			// Place the odd result in the odd column
			*(colptr++) = SATURATE(odd);
		}

		// Should have exited the loop at the column for right border processing
		assert(column == last_column);

		// Process the last two output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowpass[column + 0];
		even += 4 * lowpass[column - 1];
		even -= 1 * lowpass[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highpass[column];
		even >>= 1;//DAN20050913 - DivideByShift(even, 1);

		// Place the even result in the even column
		*(colptr++) = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowpass[column + 0];
		odd -=  4 * lowpass[column - 1];
		odd +=  1 * lowpass[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highpass[column];
		odd >>= 1;//DAN20050913 - DivideByShift(odd, 1);

		// Place the odd result in the odd column
		*(colptr++) = SATURATE(odd);

		// Advance to the next row of coefficients and output values
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
		output += output_pitch;
	}
}

void InvertHorizontalStrip16s(PIXEL *lowpass_band, int lowpass_pitch, PIXEL *highpass_band, int highpass_pitch, PIXEL *output_image, int output_pitch, ROI roi)
{
	g_cfhd_simd.invert_horizontal_strip16s(lowpass_band, lowpass_pitch, highpass_band, highpass_pitch, output_image, output_pitch, roi);
}




// Apply the inverse horizontal transform to reconstruct a strip of rows
void InvertHorizontalStrip16s10bitLimit_scalar(PIXEL *lowpass_band,	// Horizontal lowpass coefficients
							  int lowpass_pitch,	// Distance between rows in bytes
							  PIXEL *highpass_band,	// Horizontal highpass coefficients
							  int highpass_pitch,	// Distance between rows in bytes
							  PIXEL *output_image,	// Row of reconstructed results
							  int output_pitch,		// Distance between rows in bytes
							  ROI roi)				// Height and width of the strip
{
	int height = roi.height;
	int width = roi.width;
	PIXEL *lowpass = lowpass_band;
	PIXEL *highpass = highpass_band;
	PIXEL *output = output_image;
	const int column_step = 8;
	const int last_column = width - 1;
	int post_column = last_column - (last_column % column_step);
	int row;

	// Convert the pitch to units of pixels
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	// Adjust the end of the fast loop if necessary
	if (post_column == last_column)
		post_column -= column_step;

	// Process each row of the strip
	for (row = 0; row < height; row++)
	{

		PIXEL *colptr;

		int32_t even;
		int32_t odd;

		// Start processing at the beginning of the row
		int column = 0;

		// Process the first two output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowpass[column + 0];
		even -=  4 * lowpass[column + 1];
		even +=  1 * lowpass[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highpass[column];
		even = DivideByShift(even, 1);

#if _UNALIGNED
		// Place the even result in the even column
		output[0] = SATURATE(even);
#else
		// The output value will be stored later
		//remainder[0] = SATURATE(even);
#endif
		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowpass[column + 0];
		odd += 4 * lowpass[column + 1];
		odd -= 1 * lowpass[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highpass[column];
		odd = DivideByShift(odd, 1);

#if _UNALIGNED
		// Place the odd result in the odd column
		output[1] = SATURATE(odd);
#else
		// The output value will be stored later
		//remainder[1] = SATURATE(odd);
#endif


		// The fast processing loop is one column behind the actual column
		column++;

		colptr = output;

#if _UNALIGNED
		// The last two output points have already been stored
#elif 0
		// Store the last two output points produced by the loop
		*(colptr++) = remainder[0];
		*(colptr++) = remainder[1];
#else
		// Store the last two output points produced by the loop
		*(colptr++) = SATURATE(even);
		*(colptr++) = SATURATE(odd);
#endif

		// Process the rest of the columns up to the last column in the row
		for (; column < last_column; column++)
		{
			short even = 0;		// Result of convolution with even filter
			short odd = 0;		// Result of convolution with odd filter

			// Apply the even reconstruction filter to the lowpass band

			even += lowpass[column - 1];
			even -= lowpass[column + 1];
			even += 4;   //DAN20050921
			even >>= 3;
			even += lowpass[column + 0];

			// Add the highpass correction
			even += highpass[column];
			even = DivideByShift(even, 1);

			if(even < 0) even = 0;
			if(even > 1023) even = 1023;

			// Place the even result in the even column
			*(colptr++) = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowpass[column - 1];
			odd += lowpass[column + 1];
			odd += 4;  //DAN20050921
			odd >>= 3;
			odd += lowpass[column + 0];

			// Subtract the highpass correction
			odd -= highpass[column];
			odd = DivideByShift(odd, 1);

			if(odd < 0) odd = 0;
			if(odd > 1023) odd = 1023;

			// Place the odd result in the odd column
			*(colptr++) = SATURATE(odd);
		}

		// Should have exited the loop at the column for right border processing
		assert(column == last_column);

		// Process the last two output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowpass[column + 0];
		even += 4 * lowpass[column - 1];
		even -= 1 * lowpass[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highpass[column];
		even = DivideByShift(even, 1);

		if(even < 0) even = 0;
		if(even > 1023) even = 1023;

		// Place the even result in the even column
		*(colptr++) = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowpass[column + 0];
		odd -=  4 * lowpass[column - 1];
		odd +=  1 * lowpass[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highpass[column];
		odd = DivideByShift(odd, 1);

		if(odd < 0) odd = 0;
		if(odd > 1023) odd = 1023;

		// Place the odd result in the odd column
		*(colptr++) = SATURATE(odd);

		// Advance to the next row of coefficients and output values
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
		output += output_pitch;
	}
}

void InvertHorizontalStrip16s10bitLimit(PIXEL *lowpass_band, int lowpass_pitch, PIXEL *highpass_band, int highpass_pitch, PIXEL *output_image, int output_pitch, ROI roi)
{
	g_cfhd_simd.invert_horizontal_strip16s10bit_limit(lowpass_band, lowpass_pitch, highpass_band, highpass_pitch, output_image, output_pitch, roi);
}










// Apply the inverse horizontal transform to reconstruct a strip of rows
void InvertHorizontalStripDescale16s_scalar(PIXEL *lowpass_band, int lowpass_pitch,
									 PIXEL *highpass_band, int highpass_pitch,
									 PIXEL *output_image, int output_pitch,
									 ROI roi, int descale)
{
	int height = roi.height;
	int width = roi.width;
	PIXEL *lowpass = lowpass_band;
	PIXEL *highpass = highpass_band;
	PIXEL *output = output_image;
	const int column_step = 8;
	const int last_column = width - 1;
	int post_column = last_column - (last_column % column_step);
	int row;
	int descaleshift = 0;

	// The algorithm incorporates descaling by a factor of two
	if(descale == 2)
		descaleshift = 1;

	// Check that the descaling value is reasonable
	assert(descaleshift >= 0);

	// Convert the pitch to units of pixels
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	// Adjust the end of the fast loop if necessary
	if (post_column == last_column)
		post_column -= column_step;

	// Process each row of the strip
	for (row = 0; row < height; row++)
	{

		PIXEL *colptr;

		int32_t even;
		int32_t odd;

		// Start processing at the beginning of the row
		int column = 0;

		// Process the first two output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowpass[column + 0];
		even -=  4 * lowpass[column + 1];
		even +=  1 * lowpass[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highpass[column];
		//even = DivideByShift(even, 1);

		// Remove any scaling used during encoding
		//even <<= descaleshift;

#if _UNALIGNED
		// Place the even result in the even column
		output[0] = SATURATE(even);
#else
		// The output value will be stored later
		//remainder[0] = SATURATE(even);
#endif
		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowpass[column + 0];
		odd += 4 * lowpass[column + 1];
		odd -= 1 * lowpass[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highpass[column];
		//odd = DivideByShift(odd, 1);

		// Remove any scaling used during encoding
		//odd <<= descaleshift;

#if _UNALIGNED
		// Place the odd result in the odd column
		output[1] = SATURATE(odd);
#else
		// The output value will be stored later
		//remainder[1] = SATURATE(odd);
#endif


		// The fast processing loop is one column behind the actual column
		column++;

		colptr = output;

#if _UNALIGNED
		// The last two output points have already been stored
#elif 0
		// Store the last two output points produced by the loop
		*(colptr++) = remainder[0];
		*(colptr++) = remainder[1];
#else
		// Store the last two output points produced by the loop
		even <<= descaleshift;
		odd <<= descaleshift;

		*(colptr++) = SATURATE(even);
		*(colptr++) = SATURATE(odd);
#endif

		// Process the rest of the columns up to the last column in the row
		for (; column < last_column; column++)
		{
			int even = 0;		// Result of convolution with even filter
			int odd = 0;		// Result of convolution with odd filter

			// Apply the even reconstruction filter to the lowpass band
			even += lowpass[column - 1];
			even -= lowpass[column + 1];
			even += 4;  //DAN20050921
			even >>= 3;
			even += lowpass[column + 0];

			// Add the highpass correction
			even += highpass[column];
			//even = DivideByShift(even, 1);

			// Remove any scaling used during encoding
			even <<= descaleshift;

			// Place the even result in the even column
			*(colptr++) = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowpass[column - 1];
			odd += lowpass[column + 1];
			odd += 4;  //DAN20050921
			odd >>= 3;
			odd += lowpass[column + 0];

			// Subtract the highpass correction
			odd -= highpass[column];
			//odd = DivideByShift(odd, 1);

			// Remove any scaling used during encoding
			odd <<= descaleshift;

			// Place the odd result in the odd column
			*(colptr++) = SATURATE(odd);
		}

		// Should have exited the loop at the column for right border processing
		assert(column == last_column);

		// Process the last two output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowpass[column + 0];
		even += 4 * lowpass[column - 1];
		even -= 1 * lowpass[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highpass[column];
		//even = DivideByShift(even, 1);

		// Remove any scaling used during encoding
		even <<= descaleshift;

		// Place the even result in the even column
		*(colptr++) = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowpass[column + 0];
		odd -=  4 * lowpass[column - 1];
		odd +=  1 * lowpass[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highpass[column];
		//odd = DivideByShift(odd, 1);

		// Remove any scaling used during encoding
		odd <<= descaleshift;

		// Place the odd result in the odd column
		*(colptr++) = SATURATE(odd);

		// Advance to the next row of coefficients and output values
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
		output += output_pitch;
	}
}

void InvertHorizontalStripDescale16s(PIXEL *lowpass_band, int lowpass_pitch, PIXEL *highpass_band, int highpass_pitch, PIXEL *output_image, int output_pitch, ROI roi, int descale)
{
	g_cfhd_simd.invert_horizontal_strip_descale16s(lowpass_band, lowpass_pitch, highpass_band, highpass_pitch, output_image, output_pitch, roi, descale);
}








// Apply the inverse horizontal transform to reconstruct a strip of rows
void InvertHorizontalStrip1x16s_scalar(PIXEL *lowpass_band, int lowpass_pitch,
								PIXEL *highpass_band, int highpass_pitch,
								PIXEL *output_image, int output_pitch,
								ROI roi)
{
	int height = roi.height;
	int width = roi.width;
	PIXEL *lowpass = lowpass_band;
	PIXEL *highpass = highpass_band;
	PIXEL *output = output_image;
	const int column_step = 8;
	const int last_column = width - 1;
	int post_column = last_column - (last_column % column_step);
	int row;

	// Convert the pitch to units of pixels
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	// Adjust the end of the fast loop if necessary
	if (post_column == last_column)
		post_column -= column_step;

	// Process each row of the strip
	for (row = 0; row < height; row++)
	{

		PIXEL *colptr;

		int32_t even;
		int32_t odd;

		// Start processing at the beginning of the row
		int column = 0;

		// Process the first two output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowpass[column + 0];
		even -=  4 * lowpass[column + 1];
		even +=  1 * lowpass[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highpass[column];
		//even = DivideByShift(even, 1);

#if _UNALIGNED
		// Place the even result in the even column
		output[0] = SATURATE(even);
#else
		// The output value will be stored later
		//remainder[0] = SATURATE(even);
#endif
		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowpass[column + 0];
		odd += 4 * lowpass[column + 1];
		odd -= 1 * lowpass[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highpass[column];
		//odd = DivideByShift(odd, 1);

#if _UNALIGNED
		// Place the odd result in the odd column
		output[1] = SATURATE(odd);
#else
		// The output value will be stored later
		//remainder[1] = SATURATE(odd);
#endif


		// The fast processing loop is one column behind the actual column
		column++;

		colptr = output;

#if _UNALIGNED
		// The last two output points have already been stored
#elif 0
		// Store the last two output points produced by the loop
		*(colptr++) = remainder[0];
		*(colptr++) = remainder[1];
#else
		// Store the last two output points produced by the loop
		*(colptr++) = SATURATE(even);
		*(colptr++) = SATURATE(odd);
#endif

		// Process the rest of the columns up to the last column in the row
		for (; column < last_column; column++)
		{
			short even = 0;		// Result of convolution with even filter
			short odd = 0;		// Result of convolution with odd filter

			// Apply the even reconstruction filter to the lowpass band
			even += lowpass[column - 1];
			even -= lowpass[column + 1];
			even += 4;   //DAN20050921
			even >>= 3;
			even += lowpass[column + 0];

			// Add the highpass correction
			even += highpass[column];
			//even = DivideByShift(even, 1);

			// Place the even result in the even column
			*(colptr++) = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowpass[column - 1];
			odd += lowpass[column + 1];
			odd += 4;  //DAN20050921
			odd >>= 3;
			odd += lowpass[column + 0];

			// Subtract the highpass correction
			odd -= highpass[column];
			//odd = DivideByShift(odd, 1);

			// Place the odd result in the odd column
			*(colptr++) = SATURATE(odd);
		}

		// Should have exited the loop at the column for right border processing
		assert(column == last_column);

		// Process the last two output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowpass[column + 0];
		even += 4 * lowpass[column - 1];
		even -= 1 * lowpass[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highpass[column];
		//even = DivideByShift(even, 1);

		// Place the even result in the even column
		*(colptr++) = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowpass[column + 0];
		odd -=  4 * lowpass[column - 1];
		odd +=  1 * lowpass[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highpass[column];
		//odd = DivideByShift(odd, 1);

		// Place the odd result in the odd column
		*(colptr++) = SATURATE(odd);

		// Advance to the next row of coefficients and output values
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
		output += output_pitch;
	}
}

void InvertHorizontalStrip1x16s(PIXEL *lowpass_band, int lowpass_pitch, PIXEL *highpass_band, int highpass_pitch, PIXEL *output_image, int output_pitch, ROI roi)
{
	g_cfhd_simd.invert_horizontal_strip1x16s(lowpass_band, lowpass_pitch, highpass_band, highpass_pitch, output_image, output_pitch, roi);
}

#if 0
// Apply the inverse horizontal transform to reconstruct a strip of prescaled rows
void InvertHorizontalStripScaled16s(PIXEL *lowpass_band,	// Horizontal lowpass coefficients
									int lowpass_pitch,		// Distance between rows in bytes
									PIXEL *highpass_band,	// Horizontal highpass coefficients
									int highpass_pitch,		// Distance between rows in bytes
									PIXEL *output_image,	// Row of reconstructed results
									int output_pitch,		// Distance between rows in bytes
									ROI roi)				// Height and width of the strip
{
	int height = roi.height;
	int width = roi.width;
	PIXEL *lowpass = lowpass_band;
	PIXEL *highpass = highpass_band;
	PIXEL *output = output_image;
	const int column_step = 4;
	const int last_column = width - 1;
	int post_column = last_column - (last_column % column_step);
	int row;

	// Convert the pitch to units of pixels
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	// Adjust the end of the fast loop if necessary
	if (post_column == last_column)
		post_column -= column_step;

	// Process each row of the strip
	for (row = 0; row < height; row++)
	{
		__m64 low1_pi16;	// Lowpass coefficients
		__m64 low2_pi16;
		__m64 high1_pi16;	// Highpass coefficients
		__m64 high2_pi16;

		PIXEL *colptr;

		int32_t even;
		int32_t odd;

		// The fast loop computes output points starting at the third column
		__m64 *outptr = (__m64 *)&output[2];

		// Start processing at the beginning of the row
		int column = 0;

		// Process the first two output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowpass[column + 0];
		even -=  4 * lowpass[column + 1];
		even +=  1 * lowpass[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highpass[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even column
		even <<= V210_HORIZONTAL_SHIFT;
		output[0] = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowpass[column + 0];
		odd += 4 * lowpass[column + 1];
		odd -= 1 * lowpass[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highpass[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd column
		odd <<= V210_HORIZONTAL_SHIFT;
		output[1] = SATURATE(odd);


		// The fast processing loop is one column behind the actual column
		column++;

		// Process the rest of the columns up to the last column in the row
		colptr = (PIXEL *)outptr;

		for (; column < last_column; column++)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter

			// Apply the even reconstruction filter to the lowpass band
			even += lowpass[column - 1];
			even -= lowpass[column + 1];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);
			even += lowpass[column + 0];

			// Add the highpass correction
			even += highpass[column];
			even = DivideByShift(even, 1);

			// Place the even result in the even column
			even <<= V210_HORIZONTAL_SHIFT;
			*(colptr++) = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowpass[column - 1];
			odd += lowpass[column + 1];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);
			odd += lowpass[column + 0];

			// Subtract the highpass correction
			odd -= highpass[column];
			odd = DivideByShift(odd, 1);

			// Place the odd result in the odd column
			odd <<= V210_HORIZONTAL_SHIFT;
			*(colptr++) = SATURATE(odd);
		}

		// Should have exited the loop at the column for right border processing
		assert(column == last_column);

		// Process the last two output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowpass[column + 0];
		even += 4 * lowpass[column - 1];
		even -= 1 * lowpass[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highpass[column];
		even = DivideByShift(even, 1);

		// Place the even result in the even column
		even <<= V210_HORIZONTAL_SHIFT;
		*(colptr++) = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowpass[column + 0];
		odd -=  4 * lowpass[column - 1];
		odd +=  1 * lowpass[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highpass[column];
		odd = DivideByShift(odd, 1);

		// Place the odd result in the odd column
		odd <<= V210_HORIZONTAL_SHIFT;
		*(colptr++) = SATURATE(odd);

		// Advance to the next row of coefficients and output values
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
		output += output_pitch;
	}

	//_mm_empty();	// Clear the mmx register state
}

#endif







// Apply the inverse horizontal transform to reconstruct a strip of prescaled rows
void InvertHorizontalStripPrescaled16s_scalar(PIXEL *lowpass_band,		// Horizontal lowpass coefficients
									   int lowpass_pitch,		// Distance between rows in bytes
									   PIXEL *highpass_band,	// Horizontal highpass coefficients
									   int highpass_pitch,		// Distance between rows in bytes
									   PIXEL *output_image,		// Row of reconstructed results
									   int output_pitch,		// Distance between rows in bytes
									   ROI roi)					// Height and width of the strip
{
	int height = roi.height;
	int width = roi.width;
	PIXEL *lowpass = lowpass_band;
	PIXEL *highpass = highpass_band;
	PIXEL *output = output_image;
	const int column_step = 8;
	const int last_column = width - 1;
	int post_column = last_column - (last_column % column_step);
	int row;

	// Convert the pitch to units of pixels
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	// Adjust the end of the fast loop if necessary
	if (post_column == last_column)
		post_column -= column_step;

	// Process each row of the strip
	for (row = 0; row < height; row++)
	{

		PIXEL *colptr;

		int32_t even;
		int32_t odd;

		// Start processing at the beginning of the row
		int column = 0;

		// Process the first two output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowpass[column + 0];
		even -=  4 * lowpass[column + 1];
		even +=  1 * lowpass[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highpass[column];

#if (_LOWPASS_PRESCALE == 0)
		even = DivideByShift(even, 1);
#elif (_LOWPASS_PRESCALE > 1)
		even <<= (_LOWPASS_PRESCALE - 1);
#endif
#if _UNALIGNED
		// Place the even result in the even column
		output[0] = SATURATE(even);
#else
		// The even result will be stored later
		//remainder[0] = SATURATE(even);
#endif
		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowpass[column + 0];
		odd += 4 * lowpass[column + 1];
		odd -= 1 * lowpass[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highpass[column];

#if (_LOWPASS_PRESCALE == 0)
		odd = DivideByShift(odd, 1);
#elif (_LOWPASS_PRESCALE > 1)
		odd <<= (_LOWPASS_PRESCALE - 1);
#endif
#if _UNALIGNED
		// Place the odd result in the odd column
		output[1] = SATURATE(odd);
#else
		// The odd result will be stored later
		//remainder[1] = SATURATE(odd);
#endif


		// The fast processing loop is one column behind the actual column
		column++;

		colptr = output;

#if _UNALIGNED
		// The last two output points have already been stored
#elif 0
		// Store the last two output points produced by the loop
		*(colptr++) = remainder[0];
		*(colptr++) = remainder[1];
#else
		// Store the last two output points produced by the loop
		*(colptr++) = SATURATE(even);
		*(colptr++) = SATURATE(odd);
#endif

		// Process the rest of the columns up to the last column in the row
		for (; column < last_column; column++)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter

			// Apply the even reconstruction filter to the lowpass band
			even += lowpass[column - 1];
			even -= lowpass[column + 1];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);
			even += lowpass[column + 0];

			// Add the highpass correction
			even += highpass[column];

#if (_LOWPASS_PRESCALE == 0)
			even = DivideByShift(even, 1);
#elif (_LOWPASS_PRESCALE > 1)
			even <<= (_LOWPASS_PRESCALE - 1);
#endif
			// Place the even result in the even column
			*(colptr++) = SATURATE(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowpass[column - 1];
			odd += lowpass[column + 1];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);
			odd += lowpass[column + 0];

			// Subtract the highpass correction
			odd -= highpass[column];

#if (_LOWPASS_PRESCALE == 0)
			odd = DivideByShift(odd, 1);
#elif (_LOWPASS_PRESCALE > 1)
			odd <<= (_LOWPASS_PRESCALE - 1);
#endif
			// Place the odd result in the odd column
			*(colptr++) = SATURATE(odd);
		}

		// Should have exited the loop at the column for right border processing
		assert(column == last_column);

		// Process the last two output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowpass[column + 0];
		even += 4 * lowpass[column - 1];
		even -= 1 * lowpass[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highpass[column];

#if (_LOWPASS_PRESCALE == 0)
		even = DivideByShift(even, 1);
#elif (_LOWPASS_PRESCALE > 1)
		even <<= (_LOWPASS_PRESCALE - 1);
#endif
		// Place the even result in the even column
		*(colptr++) = SATURATE(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowpass[column + 0];
		odd -=  4 * lowpass[column - 1];
		odd +=  1 * lowpass[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highpass[column];

#if (_LOWPASS_PRESCALE == 0)
		odd = DivideByShift(odd, 1);
#elif (_LOWPASS_PRESCALE > 1)
		odd <<= (_LOWPASS_PRESCALE - 1);
#endif
		// Place the odd result in the odd column
		*(colptr++) = SATURATE(odd);

		// Advance to the next row of coefficients and output values
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
		output += output_pitch;
	}
}

void InvertHorizontalStripPrescaled16s(PIXEL *lowpass_band, int lowpass_pitch, PIXEL *highpass_band, int highpass_pitch, PIXEL *output_image, int output_pitch, ROI roi)
{
	g_cfhd_simd.invert_horizontal_strip_prescaled16s(lowpass_band, lowpass_pitch, highpass_band, highpass_pitch, output_image, output_pitch, roi);
}



// Apply the inverse horizontal transform to reconstruct a strip of rows into packed YUV pixels
void InvertHorizontalStrip16sToYUYV_scalar(PIXEL *lowpass_band[],	// Horizontal lowpass coefficients
									int lowpass_pitch[],	// Distance between rows in bytes
									PIXEL *highpass_band[],	// Horizontal highpass coefficients
									int highpass_pitch[],	// Distance between rows in bytes
									uint8_t *output_image,		// Row of reconstructed results
									int output_pitch,		// Distance between rows in bytes
									ROI roi,				// Height and width of the strip
									int precision)			// Precision of the original video
{
	int num_channels = CODEC_NUM_CHANNELS;
	int height = roi.height;
	int width = roi.width;

	// Note that the u and v chroma values are swapped
	PIXEL *y_lowpass_ptr = lowpass_band[0];
	PIXEL *u_lowpass_ptr = lowpass_band[2];
	PIXEL *v_lowpass_ptr = lowpass_band[1];
	PIXEL *y_highpass_ptr = highpass_band[0];
	PIXEL *u_highpass_ptr = highpass_band[2];
	PIXEL *v_highpass_ptr = highpass_band[1];

	uint8_t *output = output_image;

	// Process sixteen luma coefficients per loop iteration
	const int column_step = 16;

	// Need to process two luma coefficients up to the last column to allow for chroma output
	const int last_column = width;
	int post_column = last_column - (last_column % column_step);

	// Need at least four luma values of border processing up to the last column
	//const int post_border = 2;

	int channel;
	int row;

	// Compute the amount of scaling required to reduce the output precision
	const int descale_shift = (precision - 8); //DAN060725 -- dither is > 8-bit
	const int descale_offset = (precision - 8); //DAN060725 -- dither is > 8-bit

	// Convert the pitch to units of pixels
	for (channel = 0; channel < num_channels; channel++)
	{
		lowpass_pitch[channel] /= sizeof(PIXEL);
		highpass_pitch[channel] /= sizeof(PIXEL);
	}

	output_pitch /= sizeof(uint8_t);

	// Adjust the end of the fast loop if necessary for border processing
	//if (post_column > (last_column - post_border))  // DAN08112004 - ignore end row calc -- use SSE to edge.
	//	post_column -= column_step;

	// Check that there is enough margin to accommodate border processing
//	assert(post_column <= (last_column - post_border));

	// Process each row of the strip
	for (row = 0; row < height; row++)
	{
		uint8_t *colptr = (uint8_t *)&output[0];

		int32_t y_even_value;
		int32_t u_even_value;
		int32_t v_even_value;
		int32_t y_odd_value;
		int32_t u_odd_value;
		int32_t v_odd_value;


		// Start processing at the beginning of the row
		int column = 0;

		// Process the first two luma output points with special filters for the left border
		int32_t even = 0;
		int32_t odd = 0;

		int chroma_column;


		// Apply the even reconstruction filter to the lowpass band
		even += 11 * y_lowpass_ptr[column + 0];
		even -=  4 * y_lowpass_ptr[column + 1];
		even +=  1 * y_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += y_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the value for use in the fast loop
		y_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * y_lowpass_ptr[column + 0];
		odd += 4 * y_lowpass_ptr[column + 1];
		odd -= 1 * y_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= y_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the value for use in the fast loop
		y_odd_value = odd;


		// Process the first two u chroma output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * u_lowpass_ptr[column + 0];
		even -=  4 * u_lowpass_ptr[column + 1];
		even +=  1 * u_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += u_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the value for use in the fast loop
		u_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * u_lowpass_ptr[column + 0];
		odd += 4 * u_lowpass_ptr[column + 1];
		odd -= 1 * u_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= u_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the value for use in the fast loop
		u_odd_value = odd;


		// Process the first two v chroma output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * v_lowpass_ptr[column + 0];
		even -=  4 * v_lowpass_ptr[column + 1];
		even +=  1 * v_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += v_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the value for use in the fast loop
		v_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * v_lowpass_ptr[column + 0];
		odd += 4 * v_lowpass_ptr[column + 1];
		odd -= 1 * v_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= v_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the value for use in the fast loop
		v_odd_value = odd;


		// Process the rest of the columns up to the last column in the row
		for (; column < last_column; column += 2)
		{
			int y1_even_value;
			int y2_even_value;
			int y1_odd_value;
			int y2_odd_value;

			chroma_column = column/2;


			/***** First pair of luma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += y_lowpass_ptr[column - 1];
			even -= y_lowpass_ptr[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += y_lowpass_ptr[column + 0];

			// Add the highpass correction
			even += y_highpass_ptr[column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
			even >>= descale_shift;

			// Save the luma result for later output in the correct order
			y1_even_value = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= y_lowpass_ptr[column - 1];
			odd += y_lowpass_ptr[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += y_lowpass_ptr[column + 0];

			// Subtract the highpass correction
			odd -= y_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
			odd >>= descale_shift;

			// Save the luma result for later output in the correct order
			y1_odd_value = odd;


			/***** Pair of u chroma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += u_lowpass_ptr[chroma_column - 1];
			even -= u_lowpass_ptr[chroma_column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += u_lowpass_ptr[chroma_column + 0];

			// Add the highpass correction
			even += u_highpass_ptr[chroma_column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
			even >>= descale_shift;

			// Save the u chroma result for later output in the correct order
			u_even_value = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= u_lowpass_ptr[chroma_column - 1];
			odd += u_lowpass_ptr[chroma_column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += u_lowpass_ptr[chroma_column + 0];

			// Subtract the highpass correction
			odd -= u_highpass_ptr[chroma_column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
			odd >>= descale_shift;

			// Save the u chroma result for later output in the correct order
			u_odd_value = odd;


			/***** Second pair of luma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += y_lowpass_ptr[column + 0];
			even -= y_lowpass_ptr[column + 2];
			even += 4; //DAN20050921
			even >>= 3;
			even += y_lowpass_ptr[column + 1];

			// Add the highpass correction
			even += y_highpass_ptr[column + 1];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
			even >>= descale_shift;

			// Save the luma result for later output in the correct order
			y2_even_value = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= y_lowpass_ptr[column + 0];
			odd += y_lowpass_ptr[column + 2];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += y_lowpass_ptr[column + 1];

			// Subtract the highpass correction
			odd -= y_highpass_ptr[column + 1];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
			odd >>= descale_shift;

			// Save the luma result for later output in the correct order
			y2_odd_value = odd;


			/***** Pair of v chroma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += v_lowpass_ptr[chroma_column - 1];
			even -= v_lowpass_ptr[chroma_column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += v_lowpass_ptr[chroma_column + 0];

			// Add the highpass correction
			even += v_highpass_ptr[chroma_column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
			even >>= descale_shift;

			// Save the v chroma result for later output in the correct order
			v_even_value = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= v_lowpass_ptr[chroma_column - 1];
			odd += v_lowpass_ptr[chroma_column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += v_lowpass_ptr[chroma_column + 0];

			// Subtract the highpass correction
			odd -= v_highpass_ptr[chroma_column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
			odd >>= descale_shift;

			// Save the v chroma result for later output in the correct order
			v_odd_value = odd;


			// Output the luma and chroma values in the correct order
			*(colptr++) = SATURATE_8U(y1_even_value);
			*(colptr++) = SATURATE_8U(u_even_value);
			*(colptr++) = SATURATE_8U(y1_odd_value);
			*(colptr++) = SATURATE_8U(v_even_value);

			// Need to output the second set of values?
			if ((column + 1) < last_column)
			{
				*(colptr++) = SATURATE_8U(y2_even_value);
				*(colptr++) = SATURATE_8U(u_odd_value);
				*(colptr++) = SATURATE_8U(y2_odd_value);
				*(colptr++) = SATURATE_8U(v_odd_value);
			}
			else
			{
				column++;
				break;
			}
		}

		// Should have exited the loop at the column for right border processing
		//	assert(column == last_column);

		column = last_column - 1;
		colptr -= 4;

		// Compute the last chroma column
		chroma_column = column/2;

		// Process the last luma output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even border filter to the lowpass band
		even += 5 * y_lowpass_ptr[column + 0];
		even += 4 * y_lowpass_ptr[column - 1];
		even -= 1 * y_lowpass_ptr[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += y_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the luma result for later output in the correct order
		y_even_value = even;

		// Apply the odd border filter to the lowpass band
		odd += 11 * y_lowpass_ptr[column + 0];
		odd -=  4 * y_lowpass_ptr[column - 1];
		odd +=  1 * y_lowpass_ptr[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= y_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the luma result for later output in the correct order
		y_odd_value = odd;

		// Process the last u chroma output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even border filter to the lowpass band
		even += 5 * u_lowpass_ptr[chroma_column + 0];
		even += 4 * u_lowpass_ptr[chroma_column - 1];
		even -= 1 * u_lowpass_ptr[chroma_column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += u_highpass_ptr[chroma_column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the u chroma result for later output in the correct order
		u_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * u_lowpass_ptr[chroma_column + 0];
		odd -=  4 * u_lowpass_ptr[chroma_column - 1];
		odd +=  1 * u_lowpass_ptr[chroma_column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= u_highpass_ptr[chroma_column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the u chroma result for later output in the correct order
		u_odd_value = odd;

		// Process the last v chroma output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even border filter to the lowpass band
		even += 5 * v_lowpass_ptr[chroma_column + 0];
		even += 4 * v_lowpass_ptr[chroma_column - 1];
		even -= 1 * v_lowpass_ptr[chroma_column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += v_highpass_ptr[chroma_column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the v chroma result for later output in the correct order
		v_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * v_lowpass_ptr[chroma_column + 0];
		odd -=  4 * v_lowpass_ptr[chroma_column - 1];
		odd +=  1 * v_lowpass_ptr[chroma_column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= v_highpass_ptr[chroma_column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the v chroma result for later output in the correct order
		v_odd_value = odd;

		//DAN06052005 - Fix for PSNR errors in UV on right edge
		colptr-=4;
		colptr++; // Y fine
		*(colptr++) = SATURATE_8U(u_even_value);
		colptr++; // Y2 fine
		*(colptr++) = SATURATE_8U(v_even_value);

		// Output the last luma and chroma values in the correct order
		*(colptr++) = SATURATE_8U(y_even_value);
		*(colptr++) = SATURATE_8U(u_odd_value);
		*(colptr++) = SATURATE_8U(y_odd_value);
		*(colptr++) = SATURATE_8U(v_odd_value);

		// Advance to the next row of coefficients in each channel
		y_lowpass_ptr += lowpass_pitch[0];
		u_lowpass_ptr += lowpass_pitch[1];
		v_lowpass_ptr += lowpass_pitch[2];
		y_highpass_ptr += highpass_pitch[0];
		u_highpass_ptr += highpass_pitch[1];
		v_highpass_ptr += highpass_pitch[2];

		// Advance the output pointer to the next row
		output += output_pitch;
	}
}

void InvertHorizontalStrip16sToYUYV(PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision)
{
	g_cfhd_simd.invert_horizontal_strip16s_to_yuyv(lowpass_band, lowpass_pitch, highpass_band, highpass_pitch, output_image, output_pitch, roi, precision);
}

// Apply the inverse horizontal transform to reconstruct a strip of rows into packed UYVY
void InvertHorizontalStrip16sToUYVY_scalar(PIXEL *lowpass_band[],	// Horizontal lowpass coefficients
									int lowpass_pitch[],	// Distance between rows in bytes
									PIXEL *highpass_band[],	// Horizontal highpass coefficients
									int highpass_pitch[],	// Distance between rows in bytes
									uint8_t *output_image,		// Row of reconstructed results
									int output_pitch,		// Distance between rows in bytes
									ROI roi,				// Height and width of the strip
									int precision)			// Precision of the original video
{
	int num_channels = CODEC_NUM_CHANNELS;
	int height = roi.height;
	int width = roi.width;

	// Note that the u and v chroma values are swapped
	PIXEL *y_lowpass_ptr = lowpass_band[0];
	PIXEL *u_lowpass_ptr = lowpass_band[2];
	PIXEL *v_lowpass_ptr = lowpass_band[1];
	PIXEL *y_highpass_ptr = highpass_band[0];
	PIXEL *u_highpass_ptr = highpass_band[2];
	PIXEL *v_highpass_ptr = highpass_band[1];

	uint8_t *output = output_image;

	// Process sixteen luma coefficients per loop iteration
	const int column_step = 16;

	// Need to process two luma coefficients up to the last column to allow for chroma output
	const int last_column = width;
	int post_column = last_column - (last_column % column_step);

	int channel;
	int row;

	// Compute the amount of scaling required to reduce the output precision
	int descale_shift = (precision - 8); //DAN060725 -- dither is > 8-bit
	int descale_offset = (precision - 8); //DAN060725 -- dither is > 8-bit

	// Convert the pitch to units of pixels
	for (channel = 0; channel < num_channels; channel++)
	{
		lowpass_pitch[channel] /= sizeof(PIXEL);
		highpass_pitch[channel] /= sizeof(PIXEL);
	}

	output_pitch /= sizeof(uint8_t);

	// Adjust the end of the fast loop if necessary for border processing
	//if (post_column > (last_column - post_border))  // DAN08112004 - ignore end row calc -- use SSE to edge.
	//	post_column -= column_step;

	// Check that there is enough margin to accommodate border processing
//	assert(post_column <= (last_column - post_border));

	// Process each row of the strip
	for (row = 0; row < height; row++)
	{
		uint8_t *colptr = (uint8_t *)&output[0];

		int32_t y_even_value;
		int32_t u_even_value;
		int32_t v_even_value;
		int32_t y_odd_value;
		int32_t u_odd_value;
		int32_t v_odd_value;


		// Start processing at the beginning of the row
		int column = 0;

		// Process the first two luma output points with special filters for the left border
		int32_t even = 0;
		int32_t odd = 0;

		int chroma_column;


		// Apply the even reconstruction filter to the lowpass band
		even += 11 * y_lowpass_ptr[column + 0];
		even -=  4 * y_lowpass_ptr[column + 1];
		even +=  1 * y_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += y_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the value for use in the fast loop
		y_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * y_lowpass_ptr[column + 0];
		odd += 4 * y_lowpass_ptr[column + 1];
		odd -= 1 * y_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= y_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the value for use in the fast loop
		y_odd_value = odd;


		// Process the first two u chroma output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * u_lowpass_ptr[column + 0];
		even -=  4 * u_lowpass_ptr[column + 1];
		even +=  1 * u_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += u_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the value for use in the fast loop
		u_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * u_lowpass_ptr[column + 0];
		odd += 4 * u_lowpass_ptr[column + 1];
		odd -= 1 * u_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= u_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the value for use in the fast loop
		u_odd_value = odd;


		// Process the first two v chroma output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * v_lowpass_ptr[column + 0];
		even -=  4 * v_lowpass_ptr[column + 1];
		even +=  1 * v_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += v_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the value for use in the fast loop
		v_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * v_lowpass_ptr[column + 0];
		odd += 4 * v_lowpass_ptr[column + 1];
		odd -= 1 * v_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= v_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the value for use in the fast loop
		v_odd_value = odd;


		// Process the rest of the columns up to the last column in the row
		for (; column < last_column; column += 2)
		{
			int y1_even_value;
			int y2_even_value;
			int y1_odd_value;
			int y2_odd_value;

			chroma_column = column/2;


			/***** First pair of luma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += y_lowpass_ptr[column - 1];
			even -= y_lowpass_ptr[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += y_lowpass_ptr[column + 0];

			// Add the highpass correction
			even += y_highpass_ptr[column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
			even >>= descale_shift;

			// Save the luma result for later output in the correct order
			y1_even_value = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= y_lowpass_ptr[column - 1];
			odd += y_lowpass_ptr[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += y_lowpass_ptr[column + 0];

			// Subtract the highpass correction
			odd -= y_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
			odd >>= descale_shift;

			// Save the luma result for later output in the correct order
			y1_odd_value = odd;


			/***** Pair of u chroma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += u_lowpass_ptr[chroma_column - 1];
			even -= u_lowpass_ptr[chroma_column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += u_lowpass_ptr[chroma_column + 0];

			// Add the highpass correction
			even += u_highpass_ptr[chroma_column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
			even >>= descale_shift;

			// Save the u chroma result for later output in the correct order
			u_even_value = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= u_lowpass_ptr[chroma_column - 1];
			odd += u_lowpass_ptr[chroma_column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += u_lowpass_ptr[chroma_column + 0];

			// Subtract the highpass correction
			odd -= u_highpass_ptr[chroma_column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
			odd >>= descale_shift;

			// Save the u chroma result for later output in the correct order
			u_odd_value = odd;


			/***** Second pair of luma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += y_lowpass_ptr[column + 0];
			even -= y_lowpass_ptr[column + 2];
			even += 4; //DAN20050921
			even >>= 3;
			even += y_lowpass_ptr[column + 1];

			// Add the highpass correction
			even += y_highpass_ptr[column + 1];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
			even >>= descale_shift;

			// Save the luma result for later output in the correct order
			y2_even_value = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= y_lowpass_ptr[column + 0];
			odd += y_lowpass_ptr[column + 2];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += y_lowpass_ptr[column + 1];

			// Subtract the highpass correction
			odd -= y_highpass_ptr[column + 1];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
			odd >>= descale_shift;

			// Save the luma result for later output in the correct order
			y2_odd_value = odd;


			/***** Pair of v chroma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += v_lowpass_ptr[chroma_column - 1];
			even -= v_lowpass_ptr[chroma_column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += v_lowpass_ptr[chroma_column + 0];

			// Add the highpass correction
			even += v_highpass_ptr[chroma_column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
			even >>= descale_shift;

			// Save the v chroma result for later output in the correct order
			v_even_value = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= v_lowpass_ptr[chroma_column - 1];
			odd += v_lowpass_ptr[chroma_column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += v_lowpass_ptr[chroma_column + 0];

			// Subtract the highpass correction
			odd -= v_highpass_ptr[chroma_column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
			odd >>= descale_shift;

			// Save the v chroma result for later output in the correct order
			v_odd_value = odd;


			// Output the luma and chroma values in the correct order
			*(colptr++) = SATURATE_8U(u_even_value);
			*(colptr++) = SATURATE_8U(y1_even_value);
			*(colptr++) = SATURATE_8U(v_even_value);
			*(colptr++) = SATURATE_8U(y1_odd_value);

			// Need to output the second set of values?
			if ((column + 1) < last_column)
			{
				*(colptr++) = SATURATE_8U(u_odd_value);
				*(colptr++) = SATURATE_8U(y2_even_value);
				*(colptr++) = SATURATE_8U(v_odd_value);
				*(colptr++) = SATURATE_8U(y2_odd_value);
			}
			else
			{
				column++;
				break;
			}
		}

		// Should have exited the loop at the column for right border processing
		//	assert(column == last_column);

		column = last_column - 1;
		colptr -= 4;

		// Compute the last chroma column
		chroma_column = column/2;

		// Process the last luma output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even border filter to the lowpass band
		even += 5 * y_lowpass_ptr[column + 0];
		even += 4 * y_lowpass_ptr[column - 1];
		even -= 1 * y_lowpass_ptr[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += y_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the luma result for later output in the correct order
		y_even_value = even;

		// Apply the odd border filter to the lowpass band
		odd += 11 * y_lowpass_ptr[column + 0];
		odd -=  4 * y_lowpass_ptr[column - 1];
		odd +=  1 * y_lowpass_ptr[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= y_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the luma result for later output in the correct order
		y_odd_value = odd;

		// Process the last u chroma output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even border filter to the lowpass band
		even += 5 * u_lowpass_ptr[chroma_column + 0];
		even += 4 * u_lowpass_ptr[chroma_column - 1];
		even -= 1 * u_lowpass_ptr[chroma_column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += u_highpass_ptr[chroma_column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the u chroma result for later output in the correct order
		u_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * u_lowpass_ptr[chroma_column + 0];
		odd -=  4 * u_lowpass_ptr[chroma_column - 1];
		odd +=  1 * u_lowpass_ptr[chroma_column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= u_highpass_ptr[chroma_column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the u chroma result for later output in the correct order
		u_odd_value = odd;

		// Process the last v chroma output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even border filter to the lowpass band
		even += 5 * v_lowpass_ptr[chroma_column + 0];
		even += 4 * v_lowpass_ptr[chroma_column - 1];
		even -= 1 * v_lowpass_ptr[chroma_column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += v_highpass_ptr[chroma_column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the v chroma result for later output in the correct order
		v_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * v_lowpass_ptr[chroma_column + 0];
		odd -=  4 * v_lowpass_ptr[chroma_column - 1];
		odd +=  1 * v_lowpass_ptr[chroma_column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= v_highpass_ptr[chroma_column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the v chroma result for later output in the correct order
		v_odd_value = odd;

		//DAN06052005 - Fix for PSNR errors in UV on right edge
		colptr-=4;
		*(colptr++) = SATURATE_8U(u_even_value);
		colptr++; // Y fine
		*(colptr++) = SATURATE_8U(v_even_value);
		colptr++; // Y2 fine

		// Output the last luma and chroma values in the correct order
		*(colptr++) = SATURATE_8U(u_odd_value);
		*(colptr++) = SATURATE_8U(y_even_value);
		*(colptr++) = SATURATE_8U(v_odd_value);
		*(colptr++) = SATURATE_8U(y_odd_value);

		// Advance to the next row of coefficients in each channel
		y_lowpass_ptr += lowpass_pitch[0];
		u_lowpass_ptr += lowpass_pitch[1];
		v_lowpass_ptr += lowpass_pitch[2];
		y_highpass_ptr += highpass_pitch[0];
		u_highpass_ptr += highpass_pitch[1];
		v_highpass_ptr += highpass_pitch[2];

		// Advance the output pointer to the next row
		output += output_pitch;
	}
}

void InvertHorizontalStrip16sToUYVY(PIXEL *lowpass_band[], int lowpass_pitch[], PIXEL *highpass_band[], int highpass_pitch[], uint8_t *output_image, int output_pitch, ROI roi, int precision)
{
	g_cfhd_simd.invert_horizontal_strip16s_to_uyvy(lowpass_band, lowpass_pitch, highpass_band, highpass_pitch, output_image, output_pitch, roi, precision);
}


void HalfHorizontalStrip16sToYUYV(PIXEL *lowpass_band[],	// Horizontal lowpass coefficients
									int lowpass_pitch[],	// Distance between rows in bytes
									PIXEL *highpass_band[],	// Horizontal highpass coefficients
									int highpass_pitch[],	// Distance between rows in bytes
									uint8_t *output_image,		// Row of reconstructed results
									int output_pitch,		// Distance between rows in bytes
									ROI roi,				// Height and width of the strip
									int precision,			// Precision of the original video
									int format)				// COLOR_FORMAT_YUYV or COLOR_FORMAT_UYVY
{
	int num_channels = CODEC_NUM_CHANNELS;
	int height = roi.height;
	int width = roi.width;

	// Note that the u and v chroma values are swapped
	PIXEL *y_lowpass_ptr = lowpass_band[0];
	PIXEL *u_lowpass_ptr = lowpass_band[2];
	PIXEL *v_lowpass_ptr = lowpass_band[1];
	PIXEL *y_highpass_ptr = highpass_band[0];
	PIXEL *u_highpass_ptr = highpass_band[2];
	PIXEL *v_highpass_ptr = highpass_band[1];

	uint8_t *output = output_image;
	uint8_t *colptr;

	// Process sixteen luma coefficients per loop iteration
//	const int column_step = 16;

	// Need to process two luma coefficients up to the last column to allow for chroma output
	const int last_column = width;

	// Need at least four luma values of border processing up to the last column
//	const int post_border = 2;

	int channel;
	int row;

	// Compute the amount of scaling required to reduce the output precision
	int descale_shift = (precision - 8); //DAN060725 -- dither is > 8-bit

	// Convert the pitch to units of pixels
	for (channel = 0; channel < num_channels; channel++)
	{
		lowpass_pitch[channel] /= sizeof(PIXEL);
		highpass_pitch[channel] /= sizeof(PIXEL);
	}

	output_pitch /= sizeof(uint8_t);


	// Process each row of the strip
	for (row = 0; row < height; row++)
	{
		int column;
		int shift = descale_shift+1;
		colptr = (uint8_t *)output;
		// Process the rest of the columns up to the last column in the row

		if(format == COLOR_FORMAT_YUYV)
		{
			for (column = 0; column < last_column; column += 2)
			{
				int chroma_column = column>>1;

				*(colptr++) = SATURATE_8U(y_lowpass_ptr[column]>>shift);
				*(colptr++) = SATURATE_8U(u_lowpass_ptr[chroma_column]>>shift);
				*(colptr++) = SATURATE_8U(y_lowpass_ptr[column+1]>>shift);
				*(colptr++) = SATURATE_8U(v_lowpass_ptr[chroma_column]>>shift);
			}
		}
		else
		{
			for (column = 0; column < last_column; column += 2)
			{
				int chroma_column = column>>1;

				*(colptr++) = SATURATE_8U(u_lowpass_ptr[chroma_column]>>shift);
				*(colptr++) = SATURATE_8U(y_lowpass_ptr[column]>>shift);
				*(colptr++) = SATURATE_8U(v_lowpass_ptr[chroma_column]>>shift);
				*(colptr++) = SATURATE_8U(y_lowpass_ptr[column+1]>>shift);
			}
		}

		// Advance to the next row of coefficients in each channel
		y_lowpass_ptr += lowpass_pitch[0];
		u_lowpass_ptr += lowpass_pitch[1];
		v_lowpass_ptr += lowpass_pitch[2];
		y_highpass_ptr += highpass_pitch[0];
		u_highpass_ptr += highpass_pitch[1];
		v_highpass_ptr += highpass_pitch[2];

		// Advance the output pointer to the next row
		output += output_pitch;
	}
}

// Apply the inverse horizontal transform to reconstruct a strip of rows into packed YUV pixels
void InvertHorizontalStrip16sToYUV(HorizontalFilterParams)
{
	if((decoder->channel_blend_type == 2 || decoder->channel_blend_type == 7) && decoder->frame.format == DECODED_FORMAT_YUYV) //3d work
	{
		HalfHorizontalStrip16sToYUYV(lowpass_band, lowpass_pitch,
										highpass_band, highpass_pitch,
										output_image, output_pitch,
										roi, precision, format);
	}
	else
	{
		if (format == COLOR_FORMAT_YUYV)
		{
			InvertHorizontalStrip16sToYUYV(lowpass_band, lowpass_pitch,
										highpass_band, highpass_pitch,
										output_image, output_pitch,
										roi, precision);
		}
		else
		{
			assert(format == COLOR_FORMAT_UYVY);

			InvertHorizontalStrip16sToUYVY(lowpass_band, lowpass_pitch,
										highpass_band, highpass_pitch,
										output_image, output_pitch,
										roi, precision);
		}
	}
}

// Apply the inverse horizontal transform to reconstruct a strip of rows into packed YUV pixels
void InvertHorizontalStrip16sToOutput(HorizontalFilterParams)
{
	int i;
	int channels = decoder->codec.num_channels;
	//uint8_t *chroma_buffer = output_buffer;
	uint8_t *plane_array[TRANSFORM_MAX_CHANNELS] = {0};
	int plane_pitch[TRANSFORM_MAX_CHANNELS] = {0};

	uint8_t *output_row_ptr = output_image;

	// Scratch buffer for the reconstructed rows allocated on the stack
	//unsigned short scanline2[6 * 2048];

	void *scratch = NULL;
	size_t scratchsize = 0;
	int local_pitch = roi.width * 2 * 2 * 2;
	uint8_t *sptr;
	uint8_t *sptr2;
	ROI output_strip = roi;
	int color_space = decoder->frame.colorspace;

	scratch = decoder->threads_buffer[thread_index];
	scratchsize = decoder->threads_buffer_size;
	if((int)scratchsize < local_pitch)
	{
		assert(0);
		return;
	}


	// Two rows of 4:2:2 YUV components, two components per pixel, each component is 16 bits
	output_strip.width *= 2;

	// Pointer for allocating row buffers that are 16 byte aligned
	//sptr = (uint8_t *)&scanline2[0];
	sptr = (uint8_t *)scratch;
	sptr = sptr2 = (uint8_t *)((((uintptr_t)sptr)+15) & ~0x0F);
	sptr2 += output_strip.width * 6;

	// Invert the horizontal strip in each channel
	for (i = 0; i < channels; i++)
	{
		ROI temp_strip = roi;

		if (i > 0)
		{
			temp_strip.width >>= 1;
		}

		InvertHorizontalStrip16sToRow16u(lowpass_band[i], lowpass_pitch[i],
										 highpass_band[i], highpass_pitch[i],
										 (PIXEL16U *)sptr2, local_pitch, temp_strip,
										 precision);
		plane_array[i] = (uint8_t *)sptr2;
		plane_pitch[i] = local_pitch;

		// Move the buffer allocation pointer to the next row
		sptr2 += temp_strip.width*2*2;
	}

	// Convert the strip to the output format
	for (i = 0; i < roi.height; i++)
	{
		int flags = ACTIVEMETADATA_PLANAR;		// Unpacked rows of YUV422
		int white_bit_depth = 16;

		//convert to YUV444
		ChannelYUYV16toPlanarYUV16((unsigned short **)plane_array, (PIXEL16U *)sptr, output_strip.width, color_space);
		if(LUTYUV(decoder->frame.format))
			flags |= ACTIVEMETADATA_COLORFORMATDONE;  // leave in YUV
		else
			PlanarYUV16toPlanarRGB16((PIXEL16U *)sptr, (PIXEL16U *)sptr, output_strip.width, color_space);

		ConvertLinesToOutput(decoder, output_strip.width, 1, 1, (PIXEL16U *)sptr,
					output_row_ptr, output_pitch, decoder->frame.format,
					white_bit_depth, flags);

		plane_array[0] += plane_pitch[0];
		plane_array[1] += plane_pitch[1];
		plane_array[2] += plane_pitch[2];

		output_row_ptr += output_pitch;
	}
}

// Apply the inverse horizontal transform to reconstruct a strip of rows into packed YUV pixels
void InvertHorizontalYUVStrip16sToYUVOutput(HorizontalFilterParams)
{
	int i;
	int channels = decoder->codec.num_channels;
	//uint8_t *chroma_buffer = output_buffer;
	PIXEL *plane_array[TRANSFORM_MAX_CHANNELS] = {0};
	int plane_pitch[TRANSFORM_MAX_CHANNELS] = {0};

	uint8_t *output_row_ptr = output_image;

	// Scratch buffer for the reconstructed rows allocated on the stack
	//unsigned short scanline2[6 * 2048];
	
	void *scratch = NULL;
	size_t scratchsize = 0;
	int local_pitch = roi.width * 2 * 2 * 2;
	uint8_t *sptr;
	uint8_t *sptr2;
	ROI output_strip = roi;

	scratch = decoder->threads_buffer[thread_index];
	scratchsize = decoder->threads_buffer_size;
	if((int)scratchsize < local_pitch)
	{
		assert(0);
		return;
	}


	// Two rows of 4:2:2 YUV components, two components per pixel, each component is 16 bits
	output_strip.width *= 2;

	// Pointer for allocating row buffers that are 16 byte aligned
	//sptr = (uint8_t *)&scanline2[0];
	sptr = (uint8_t *)scratch;
	sptr = sptr2 = (uint8_t *)((((uintptr_t)sptr)+15) & ~0x0F);

	if(format == COLOR_FORMAT_V210 || format == COLOR_FORMAT_YU64) //DAN20081222 //works
	{

		// Invert the horizontal strip in each channel
		for (i = 0; i < channels; i++)
		{
			ROI temp_strip = roi;

			if (i > 0)
			{
				temp_strip.width >>= 1;
			}

			InvertHorizontalStrip16sToRow16u(lowpass_band[i], lowpass_pitch[i],
											highpass_band[i], highpass_pitch[i],
											(PIXEL16U *)sptr2, local_pitch, temp_strip,
											precision);
			plane_array[i] = (PIXEL *)sptr2;
			plane_pitch[i] = local_pitch;

			// Move the buffer allocation pointer to the next row
			sptr2 += temp_strip.width*2*2;
		}

		// Convert the strip to the output format
		for (i = 0; i < roi.height; i++)
		{
//			int flags = ACTIVEMETADATA_PLANAR;		// Unpacked rows of YUV
//			int whitebitdepth = 16;

			ROI new_strip = output_strip;
			new_strip.height = 1;

			ConvertYUVStripPlanarToV210(plane_array, plane_pitch, new_strip,
				output_row_ptr, output_pitch, new_strip.width, format, decoder->frame.colorspace, 16);

			plane_array[0] += plane_pitch[0]/sizeof(PIXEL);
			plane_array[1] += plane_pitch[1]/sizeof(PIXEL);
			plane_array[2] += plane_pitch[2]/sizeof(PIXEL);

			output_row_ptr += output_pitch;
		}
	}
	else
	{
		assert(0);
	}
}

// Used in RT YUYV playback
// Apply the inverse horizontal transform to reconstruct a strip of rows into packed YUV pixels
void InvertHorizontalStrip16sToBayerYUV_scalar(HorizontalFilterParams)
{
	int num_channels = CODEC_NUM_CHANNELS;
	int height = roi.height;
	int width = roi.width;

	// Note that the u and v chroma values are swapped
	PIXEL *gg_lowpass_ptr = lowpass_band[0];
	PIXEL *rg_lowpass_ptr = lowpass_band[1];
	PIXEL *bg_lowpass_ptr = lowpass_band[2];
	PIXEL *gg_highpass_ptr = highpass_band[0];
	PIXEL *rg_highpass_ptr = highpass_band[1];
	PIXEL *bg_highpass_ptr = highpass_band[2];

	uint8_t *output = output_image;

	// Process 8 luma coefficients per loop iteration
	const int column_step = 8;

	// Need to process two luma coefficients up to the last column to allow for chroma output
	const int last_column = width;
	int post_column = last_column - (last_column % column_step);

	// Need at least four luma values of border processing up to the last column
	//const int post_border = 2;

	int channel;
	int row;

	// Compute the amount of scaling required to reduce the output precision
	int descale_shift = (precision - 8);

	int shift = 8;

	//int y_rmult,y_gmult,y_bmult,y_offset;
	//int u_rmult,u_gmult,u_bmult,u_offset;
	//int v_rmult,v_gmult,v_bmult,v_offset;

	float fy_rmult,fy_gmult,fy_bmult,fy_offset;
	float fu_rmult,fu_gmult,fu_bmult,fu_offset;
	float fv_rmult,fv_gmult,fv_bmult,fv_offset;

	float fr_rmult,fr_gmult,fr_bmult;
	float fg_rmult,fg_gmult,fg_bmult;
	float fb_rmult,fb_gmult,fb_bmult;

	//int y_rmult_sign,y_gmult_sign,y_bmult_sign;
	//int u_rmult_sign,u_gmult_sign,u_bmult_sign;
	//int v_rmult_sign,v_gmult_sign,v_bmult_sign;

	//int color_space = decoder->frame.colorspace;
	int matrix_non_unity = 0;

	float rgb2yuv[3][4] =
	{
        {0.183f, 0.614f, 0.062f, 16.0f/255.0f},
        {-0.101f,-0.338f, 0.439f, 128.0f/255.0f},
        {0.439f,-0.399f,-0.040f, 128.0f/255.0f}
	};

	// this can't be a static (lines of cross talk between two decoders using different color matrices)
	float mtrx[3][4] =
	{
        {1.0f,  0,   0,   0},
        {0,  1.0f,   0,   0},
        {0,    0, 1.0f,   0}
	};

	//3560
	/*	float mtrx[3][4] =
	{
		 1.60,   -0.38,   -0.22,    0,
		-0.45,    2.31,   -0.86,    0,
		-0.35,   -0.24,    1.59,    0
	};*/

/*	//3570
	float mtrx[3][4] =
	{
		 1.095,   0.405,    -0.500,    0,
		-0.491,   2.087,    -0.596,    0,
		-0.179,  -0.994,     2.173,    0
	};
*/


	float scale;

	// We use 16-bit fixed-point arithmetic to approximate the color conversion coefficients
	//
	// Floating point arithmetic is
	//
	// Y  = 0.257 * R + 0.504 * G + 0.098 * B + 16.5;
	// Cb =-0.148 * R - 0.291 * G + 0.439 * B + 128.5;
	// Cr = 0.439 * R - 0.368 * G - 0.071 * B + 128.5;
	//
	// Fixed point approximation (8-bit) is
	//
	// Y  = ( 66 * R + 129 * G +  25 * B +  4224) >> 8;
	// Cb = (-38 * R -  74 * G + 112 * B + 32896) >> 8;
	// Cr = (112 * R -  94 * G -  18 * B + 32896) >> 8;

	// 601 video systems
	// Y = 0.299R + 0.587G + 0.114B
	// Cb = -0.172R - 0.339G + 0.511B + 128
	// Cr = 0.511R - 0.428G - 0.083B + 128

	// 709 video systems
	// Y = 0.213R + 0.715G + 0.072B
	// Cb = -0.117R - 0.394G + 0.511B + 128
	// Cr = 0.511R - 0.464G - 0.047B + 128

	// 709 sRGB
	// Y = 0.183R + 0.614G + 0.062B + 16
	// Cb = -0.101R - 0.338G + 0.439B + 128
	// Cr = 0.439R - 0.399G - 0.040B + 128

#if MMXSUPPORTED //TODO DANREMOVE
	//_mm_empty();
#endif
/*
	scale = 256.0; //TODO We can;t multiple the matrices together as the R' = aR+bG+cB muast be saturated, so all this must change.
	y_rmult = (int)((rgb2yuv[0][0]*mtrx[0][0] + rgb2yuv[1][0]*mtrx[0][1] + rgb2yuv[2][0]*mtrx[0][2]) * scale);
	y_gmult = (int)((rgb2yuv[0][1]*mtrx[0][0] + rgb2yuv[1][1]*mtrx[0][1] + rgb2yuv[2][1]*mtrx[0][2]) * scale);
	y_bmult = (int)((rgb2yuv[0][2]*mtrx[0][0] + rgb2yuv[1][2]*mtrx[0][1] + rgb2yuv[2][2]*mtrx[0][2]) * scale);
	y_offset= (int)((rgb2yuv[0][3]*mtrx[0][0] + rgb2yuv[1][3]*mtrx[0][1] + rgb2yuv[2][3]*mtrx[0][2]) * 65536.0);

	u_rmult = (int)((rgb2yuv[0][0]*mtrx[1][0] + rgb2yuv[1][0]*mtrx[1][1] + rgb2yuv[2][0]*mtrx[1][2]) * scale);
	u_gmult = (int)((rgb2yuv[0][1]*mtrx[1][0] + rgb2yuv[1][1]*mtrx[1][1] + rgb2yuv[2][1]*mtrx[1][2]) * scale);
	u_bmult = (int)((rgb2yuv[0][2]*mtrx[1][0] + rgb2yuv[1][2]*mtrx[1][1] + rgb2yuv[2][2]*mtrx[1][2]) * scale);
	u_offset= (int)((rgb2yuv[0][3]*mtrx[1][0] + rgb2yuv[1][3]*mtrx[1][1] + rgb2yuv[2][3]*mtrx[1][2]) * 65536.0);

	v_rmult = (int)((rgb2yuv[0][0]*mtrx[2][0] + rgb2yuv[1][0]*mtrx[2][1] + rgb2yuv[2][0]*mtrx[2][2]) * scale);
	v_gmult = (int)((rgb2yuv[0][1]*mtrx[2][0] + rgb2yuv[1][1]*mtrx[2][1] + rgb2yuv[2][1]*mtrx[2][2]) * scale);
	v_bmult = (int)((rgb2yuv[0][2]*mtrx[2][0] + rgb2yuv[1][2]*mtrx[2][1] + rgb2yuv[2][2]*mtrx[2][2]) * scale);
	v_offset= (int)((rgb2yuv[0][3]*mtrx[2][0] + rgb2yuv[1][3]*mtrx[2][1] + rgb2yuv[2][3]*mtrx[2][2]) * 65536.0);
	*/
	scale = 64.0;
/*	fy_rmult = ((rgb2yuv[0][0]*mtrx[0][0] + rgb2yuv[1][0]*mtrx[0][1] + rgb2yuv[2][0]*mtrx[0][2]) * scale);
	fy_gmult = ((rgb2yuv[0][1]*mtrx[0][0] + rgb2yuv[1][1]*mtrx[0][1] + rgb2yuv[2][1]*mtrx[0][2]) * scale);
	fy_bmult = ((rgb2yuv[0][2]*mtrx[0][0] + rgb2yuv[1][2]*mtrx[0][1] + rgb2yuv[2][2]*mtrx[0][2]) * scale);
	fy_offset= ((rgb2yuv[0][3]*mtrx[0][0] + rgb2yuv[1][3]*mtrx[0][1] + rgb2yuv[2][3]*mtrx[0][2]) * 16384.0);

	fu_rmult = ((rgb2yuv[0][0]*mtrx[1][0] + rgb2yuv[1][0]*mtrx[1][1] + rgb2yuv[2][0]*mtrx[1][2]) * scale);
	fu_gmult = ((rgb2yuv[0][1]*mtrx[1][0] + rgb2yuv[1][1]*mtrx[1][1] + rgb2yuv[2][1]*mtrx[1][2]) * scale);
	fu_bmult = ((rgb2yuv[0][2]*mtrx[1][0] + rgb2yuv[1][2]*mtrx[1][1] + rgb2yuv[2][2]*mtrx[1][2]) * scale);
	fu_offset= ((rgb2yuv[0][3]*mtrx[1][0] + rgb2yuv[1][3]*mtrx[1][1] + rgb2yuv[2][3]*mtrx[1][2]) * 16384.0);

	fv_rmult = ((rgb2yuv[0][0]*mtrx[2][0] + rgb2yuv[1][0]*mtrx[2][1] + rgb2yuv[2][0]*mtrx[2][2]) * scale);
	fv_gmult = ((rgb2yuv[0][1]*mtrx[2][0] + rgb2yuv[1][1]*mtrx[2][1] + rgb2yuv[2][1]*mtrx[2][2]) * scale);
	fv_bmult = ((rgb2yuv[0][2]*mtrx[2][0] + rgb2yuv[1][2]*mtrx[2][1] + rgb2yuv[2][2]*mtrx[2][2]) * scale);
	fv_offset= ((rgb2yuv[0][3]*mtrx[2][0] + rgb2yuv[1][3]*mtrx[2][1] + rgb2yuv[2][3]*mtrx[2][2]) * 16384.0);
*/

/*
	if(decoder->cfhddata.MagicNumber == CFHDDATA_MAGIC_NUMBER && decoder->cfhddata.version >= 2)
	{
		float fval = 0.0;
		int i;

#if 0 // Matrix disabled as it can only be correct handled by the 3D LUT due to the required linear conversions
		for(i=0; i<12; i++)
		{
			mtrx[i>>2][i&3] = fval = decoder->cfhddata.colormatrix[i>>2][i&3];

			if((i>>2) == (i&3))
			{
				if(fval != 1.0)
				{
					matrix_non_unity = 1;
				}
			}
			else
			{
				if(fval != 0.0)
				{
					matrix_non_unity = 1;
				}
			}
		}
#endif
	}
	*/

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


	fr_rmult= (mtrx[0][0]);
	fr_gmult= (mtrx[0][1]);
	fr_bmult= (mtrx[0][2]);

	fg_rmult= (mtrx[1][0]);
	fg_gmult= (mtrx[1][1]);
	fg_bmult= (mtrx[1][2]);

	fb_rmult= (mtrx[2][0]);
	fb_gmult= (mtrx[2][1]);
	fb_bmult= (mtrx[2][2]);

/*	y_rmult_sign = (abs(y_rmult) != y_rmult);
	y_gmult_sign = (abs(y_gmult) != y_gmult);
	y_bmult_sign = (abs(y_bmult) != y_bmult);

	u_rmult_sign = (abs(u_rmult) != u_rmult);
	u_gmult_sign = (abs(u_gmult) != u_gmult);
	u_bmult_sign = (abs(u_bmult) != u_bmult);

	v_rmult_sign = (abs(v_rmult) != v_rmult);
	v_gmult_sign = (abs(v_gmult) != v_gmult);
	v_bmult_sign = (abs(v_bmult) != v_bmult);

	y_rmult = abs(y_rmult);
	y_gmult = abs(y_gmult);
	y_bmult = abs(y_bmult);
	y_offset= abs(y_offset);

	u_rmult = abs(u_rmult);
	u_gmult = abs(u_gmult);
	u_bmult = abs(u_bmult);
	u_offset= abs(u_offset);

	v_rmult = abs(v_rmult);
	v_gmult = abs(v_gmult);
	v_bmult = abs(v_bmult);
	v_offset= abs(v_offset);

	y_offset>>=2;
	u_offset>>=2;
	v_offset>>=2;*/
	shift-=2;


	// Convert the pitch to units of pixels
	for (channel = 0; channel < num_channels; channel++)
	{
		lowpass_pitch[channel] /= sizeof(PIXEL);
		highpass_pitch[channel] /= sizeof(PIXEL);
	}

	output_pitch /= sizeof(uint8_t);

	// Adjust the end of the fast loop if necessary for border processing
	//if (post_column > (last_column - post_border))  // DAN08112004 - ignore end row calc -- use SSE to edge.
	//	post_column -= column_step;

	// Check that there is enough margin to accommodate border processing
//	assert(post_column <= (last_column - post_border));

	// Process each row of the strip
	for (row = 0; row < height; row++)
	{
		uint8_t *colptr = (uint8_t *)&output[0];

		int32_t gg_even_value;
		int32_t bg_even_value;
		int32_t rg_even_value;
		int32_t gg_odd_value;
		int32_t bg_odd_value;
		int32_t rg_odd_value;


		// Start processing at the beginning of the row
		int column = 0;

		// Process the first two luma output points with special filters for the left border
		int32_t even = 0;
		int32_t odd = 0;





		// Apply the even reconstruction filter to the lowpass band
		even += 11 * gg_lowpass_ptr[column + 0];
		even -=  4 * gg_lowpass_ptr[column + 1];
		even +=  1 * gg_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += gg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the value for use in the fast loop
		gg_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * gg_lowpass_ptr[column + 0];
		odd += 4 * gg_lowpass_ptr[column + 1];
		odd -= 1 * gg_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= gg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the value for use in the fast loop
		gg_odd_value = odd;


		// Process the first two u chroma output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * bg_lowpass_ptr[column + 0];
		even -=  4 * bg_lowpass_ptr[column + 1];
		even +=  1 * bg_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += bg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the value for use in the fast loop
		bg_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * bg_lowpass_ptr[column + 0];
		odd += 4 * bg_lowpass_ptr[column + 1];
		odd -= 1 * bg_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= bg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the value for use in the fast loop
		bg_odd_value = odd;


		// Process the first two v chroma output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * rg_lowpass_ptr[column + 0];
		even -=  4 * rg_lowpass_ptr[column + 1];
		even +=  1 * rg_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += rg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the value for use in the fast loop
		rg_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * rg_lowpass_ptr[column + 0];
		odd += 4 * rg_lowpass_ptr[column + 1];
		odd -= 1 * rg_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= rg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the value for use in the fast loop
		rg_odd_value = odd;


//////////////////////////////////////////// *******************************************************************************************************************
//TODO: Non-SSE code not upgraded for Bayer. *******************************************************************************************************************
//////////////////////////////////////////// *******************************************************************************************************************

		// Process the rest of the columns up to the last column in the row
		for (; column < last_column; column += 2)
		{
			int y1_even_value;
			int y2_even_value;
			int y1_odd_value;
			int y2_odd_value;


			/***** First pair of luma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += gg_lowpass_ptr[column - 1];
			even -= gg_lowpass_ptr[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += gg_lowpass_ptr[column + 0];

			// Add the highpass correction
			even += gg_highpass_ptr[column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
			even >>= descale_shift;

			// Save the luma result for later output in the correct order
			y1_even_value = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= gg_lowpass_ptr[column - 1];
			odd += gg_lowpass_ptr[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += gg_lowpass_ptr[column + 0];

			// Subtract the highpass correction
			odd -= gg_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
			odd >>= descale_shift;

			// Save the luma result for later output in the correct order
			y1_odd_value = odd;


			/***** Pair of u chroma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += bg_lowpass_ptr[column - 1];
			even -= bg_lowpass_ptr[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += bg_lowpass_ptr[column + 0];

			// Add the highpass correction
			even += bg_highpass_ptr[column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
			even >>= descale_shift;

			// Save the u chroma result for later output in the correct order
			bg_even_value = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= bg_lowpass_ptr[column - 1];
			odd += bg_lowpass_ptr[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += bg_lowpass_ptr[column + 0];

			// Subtract the highpass correction
			odd -= bg_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
			odd >>= descale_shift;

			// Save the u chroma result for later output in the correct order
			bg_odd_value = odd;


			/***** Second pair of luma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += gg_lowpass_ptr[column + 0];
			even -= gg_lowpass_ptr[column + 2];
			even += 4; //DAN20050921
			even >>= 3;
			even += gg_lowpass_ptr[column + 1];

			// Add the highpass correction
			even += gg_highpass_ptr[column + 1];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
			even >>= descale_shift;

			// Save the luma result for later output in the correct order
			y2_even_value = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= gg_lowpass_ptr[column + 0];
			odd += gg_lowpass_ptr[column + 2];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += gg_lowpass_ptr[column + 1];

			// Subtract the highpass correction
			odd -= gg_highpass_ptr[column + 1];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
			odd >>= descale_shift;

			// Save the luma result for later output in the correct order
			y2_odd_value = odd;


			/***** Pair of v chroma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += rg_lowpass_ptr[column - 1];
			even -= rg_lowpass_ptr[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += rg_lowpass_ptr[column + 0];

			// Add the highpass correction
			even += rg_highpass_ptr[column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
			even >>= descale_shift;

			// Save the v chroma result for later output in the correct order
			rg_even_value = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= rg_lowpass_ptr[column - 1];
			odd += rg_lowpass_ptr[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += rg_lowpass_ptr[column + 0];

			// Subtract the highpass correction
			odd -= rg_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
			odd >>= descale_shift;

			// Save the v chroma result for later output in the correct order
			rg_odd_value = odd;

			
			if(format == DECODED_FORMAT_YUYV)
			{
				// Output the luma and chroma values in the correct order
				*(colptr++) = SATURATE_8U(y1_even_value);
				*(colptr++) = SATURATE_8U(bg_even_value);
				*(colptr++) = SATURATE_8U(y1_odd_value);
				*(colptr++) = SATURATE_8U(rg_even_value);

				// Need to output the second set of values?
				if ((column + 1) < last_column)
				{
					*(colptr++) = SATURATE_8U(y2_even_value);
					*(colptr++) = SATURATE_8U(bg_odd_value);
					*(colptr++) = SATURATE_8U(y2_odd_value);
					*(colptr++) = SATURATE_8U(rg_odd_value);
				}
				else
				{
					column++;
					break;
				}
			}
			else
			{
				// Output the luma and chroma values in the correct order
				*(colptr++) = SATURATE_8U(bg_even_value);
				*(colptr++) = SATURATE_8U(y1_even_value);
				*(colptr++) = SATURATE_8U(rg_even_value);
				*(colptr++) = SATURATE_8U(y1_odd_value);

				// Need to output the second set of values?
				if ((column + 1) < last_column)
				{
					*(colptr++) = SATURATE_8U(bg_odd_value);
					*(colptr++) = SATURATE_8U(y2_even_value);
					*(colptr++) = SATURATE_8U(rg_odd_value);
					*(colptr++) = SATURATE_8U(y2_odd_value);
				}
				else
				{
					column++;
					break;
				}
			}
		}

		// Should have exited the loop at the column for right border processing
	//	assert(column == last_column);


		column = last_column - 1;
		colptr -= 4;

		// Process the last luma output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even border filter to the lowpass band
		even += 5 * gg_lowpass_ptr[column + 0];
		even += 4 * gg_lowpass_ptr[column - 1];
		even -= 1 * gg_lowpass_ptr[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += gg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the luma result for later output in the correct order
		gg_even_value = even;

		// Apply the odd border filter to the lowpass band
		odd += 11 * gg_lowpass_ptr[column + 0];
		odd -=  4 * gg_lowpass_ptr[column - 1];
		odd +=  1 * gg_lowpass_ptr[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= gg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the luma result for later output in the correct order
		gg_odd_value = odd;

		// Process the last u chroma output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even border filter to the lowpass band
		even += 5 * bg_lowpass_ptr[column + 0];
		even += 4 * bg_lowpass_ptr[column - 1];
		even -= 1 * bg_lowpass_ptr[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += bg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the u chroma result for later output in the correct order
		bg_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * bg_lowpass_ptr[column + 0];
		odd -=  4 * bg_lowpass_ptr[column - 1];
		odd +=  1 * bg_lowpass_ptr[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= bg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the u chroma result for later output in the correct order
		bg_odd_value = odd;

		// Process the last v chroma output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even border filter to the lowpass band
		even += 5 * rg_lowpass_ptr[column + 0];
		even += 4 * rg_lowpass_ptr[column - 1];
		even -= 1 * rg_lowpass_ptr[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += rg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the v chroma result for later output in the correct order
		rg_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * rg_lowpass_ptr[column + 0];
		odd -=  4 * rg_lowpass_ptr[column - 1];
		odd +=  1 * rg_lowpass_ptr[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= rg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the v chroma result for later output in the correct order
		rg_odd_value = odd;

			
		if(format == DECODED_FORMAT_YUYV)
		{
			//DAN06052005 - Fix for PSNR errors in UV on right edge
			colptr-=4;
			colptr++; // Y fine
			*(colptr++) = SATURATE_8U(bg_even_value);
			colptr++; // Y2 fine
			*(colptr++) = SATURATE_8U(rg_even_value);

			// Output the last luma and chroma values in the correct order
			*(colptr++) = SATURATE_8U(gg_even_value);
			*(colptr++) = SATURATE_8U(bg_odd_value);
			*(colptr++) = SATURATE_8U(gg_odd_value);
			*(colptr++) = SATURATE_8U(rg_odd_value);
		}
		else
		{
			//DAN06052005 - Fix for PSNR errors in UV on right edge
			colptr-=4;
			*(colptr++) = SATURATE_8U(bg_even_value);
			colptr++; // Y fine
			*(colptr++) = SATURATE_8U(rg_even_value);
			colptr++; // Y2 fine

			// Output the last luma and chroma values in the correct order
			*(colptr++) = SATURATE_8U(bg_odd_value);
			*(colptr++) = SATURATE_8U(gg_even_value);
			*(colptr++) = SATURATE_8U(rg_odd_value);
			*(colptr++) = SATURATE_8U(gg_odd_value);
		}

		// Advance to the next row of coefficients in each channel
		gg_lowpass_ptr += lowpass_pitch[0];
		bg_lowpass_ptr += lowpass_pitch[1];
		rg_lowpass_ptr += lowpass_pitch[2];
		gg_highpass_ptr += highpass_pitch[0];
		bg_highpass_ptr += highpass_pitch[1];
		rg_highpass_ptr += highpass_pitch[2];

		// Advance the output pointer to the next row
		output += output_pitch;
	}
}

void InvertHorizontalStrip16sToBayerYUV(HorizontalFilterParams)
{
	g_cfhd_simd.invert_horizontal_strip16s_to_bayer_yuv(decoder, thread_index, lowpass_band, lowpass_pitch, highpass_band, highpass_pitch, output_image, output_pitch, roi, precision, format);
}



// Used in RT YUYV playback
// Apply the inverse horizontal transform to reconstruct a strip of rows into packed YUV pixels
void InvertHorizontalStrip16sRGB2YUV_scalar(HorizontalFilterParams)
{
	int num_channels = CODEC_NUM_CHANNELS;
	int height = roi.height;
	int width = roi.width;

	// Note that the u and v chroma values are swapped
	PIXEL *gg_lowpass_ptr = lowpass_band[0];
	PIXEL *rg_lowpass_ptr = lowpass_band[1];
	PIXEL *bg_lowpass_ptr = lowpass_band[2];
	PIXEL *gg_highpass_ptr = highpass_band[0];
	PIXEL *rg_highpass_ptr = highpass_band[1];
	PIXEL *bg_highpass_ptr = highpass_band[2];

	uint8_t *output = output_image;

	// Process 8 luma coefficients per loop iteration
	const int column_step = 8;

	// Need to process two luma coefficients up to the last column to allow for chroma output
	const int last_column = width;
	int post_column = last_column - (last_column % column_step);

	// Need at least four luma values of border processing up to the last column
	//const int post_border = 2;

	int channel;
	int row;

	// Compute the amount of scaling required to reduce the output precision
	int descale_shift = (precision - 8);

	int shift = 8;

	float fy_rmult,fy_gmult,fy_bmult,fy_offset;
	float fu_rmult,fu_gmult,fu_bmult,fu_offset;
	float fv_rmult,fv_gmult,fv_bmult,fv_offset;

	int color_space = decoder->frame.colorspace;

	float rgb2yuv[3][4];
	float scale;

	switch(color_space & COLORSPACE_MASK)
	{
		case COLOR_SPACE_CG_601: //601
			{
			float rgb2yuv601[3][4] =
			{	{0.257f, 0.504f, 0.098f, 16.0f/255.0f},
                {-0.148f,-0.291f, 0.439f, 128.0f/255.0f},
                {0.439f,-0.368f,-0.071f, 128.0f/255.0f}
			};
			memcpy(rgb2yuv,rgb2yuv601, sizeof(rgb2yuv));
			}
			break;
		default: assert(0);
		case COLOR_SPACE_CG_709:
			{
			float rgb2yuv709[3][4] =
			{
                {0.183f, 0.614f, 0.062f, 16.0f/255.0f},
                {-0.101f,-0.338f, 0.439f, 128.0f/255.0f},
                {0.439f,-0.399f,-0.040f, 128.0f/255.0f}
			};
			memcpy(rgb2yuv,rgb2yuv709, sizeof(rgb2yuv));
			}
			break;
		case COLOR_SPACE_VS_601: //VS 601
			{
			float rgb2yuvVS601[3][4] =
			{
                {0.299f,0.587f,0.114f,0},
                {-0.172f,-0.339f,0.511f,128.0f/255.0f},
                {0.511f,-0.428f,-0.083f,128.0f/255.0f}
			};
			memcpy(rgb2yuv,rgb2yuvVS601, sizeof(rgb2yuv));
			}
			break;
		case COLOR_SPACE_VS_709:
			{
			float rgb2yuvVS709[3][4] =
			{
                {0.213f,0.715f,0.072f,0},
                {-0.117f,-0.394f,0.511f,128.0f/255.0f},
                {0.511f,-0.464f,-0.047f,128.0f/255.0f}
			};
			memcpy(rgb2yuv,rgb2yuvVS709, sizeof(rgb2yuv));
			}
			break;
	}



	// We use 16-bit fixed-point arithmetic to approximate the color conversion coefficients
	//
	// Floating point arithmetic is
	//
	// Y  = 0.257 * R + 0.504 * G + 0.098 * B + 16.5;
	// Cb =-0.148 * R - 0.291 * G + 0.439 * B + 128.5;
	// Cr = 0.439 * R - 0.368 * G - 0.071 * B + 128.5;
	//
	// Fixed point approximation (8-bit) is
	//
	// Y  = ( 66 * R + 129 * G +  25 * B +  4224) >> 8;
	// Cb = (-38 * R -  74 * G + 112 * B + 32896) >> 8;
	// Cr = (112 * R -  94 * G -  18 * B + 32896) >> 8;

	// 601 video systems
	// Y = 0.299R + 0.587G + 0.114B
	// Cb = -0.172R - 0.339G + 0.511B + 128
	// Cr = 0.511R - 0.428G - 0.083B + 128

	// 709 video systems
	// Y = 0.213R + 0.715G + 0.072B
	// Cb = -0.117R - 0.394G + 0.511B + 128
	// Cr = 0.511R - 0.464G - 0.047B + 128

	// 709 sRGB
	// Y = 0.183R + 0.614G + 0.062B + 16
	// Cb = -0.101R - 0.338G + 0.439B + 128
	// Cr = 0.439R - 0.399G - 0.040B + 128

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


	// Convert the pitch to units of pixels
	for (channel = 0; channel < num_channels; channel++)
	{
		lowpass_pitch[channel] /= sizeof(PIXEL);
		highpass_pitch[channel] /= sizeof(PIXEL);
	}

	output_pitch /= sizeof(uint8_t);

	// Adjust the end of the fast loop if necessary for border processing
	//if (post_column > (last_column - post_border))  // DAN08112004 - ignore end row calc -- use SSE to edge.
	//	post_column -= column_step;

	// Check that there is enough margin to accommodate border processing
//	assert(post_column <= (last_column - post_border));

	// Process each row of the strip
	for (row = 0; row < height; row++)
	{
		uint8_t *colptr = (uint8_t *)&output[0];

		int32_t gg_even_value;
		int32_t bg_even_value;
		int32_t rg_even_value;
		int32_t gg_odd_value;
		int32_t bg_odd_value;
		int32_t rg_odd_value;


		// Start processing at the beginning of the row
		int column = 0;

		// Process the first two luma output points with special filters for the left border
		int32_t even = 0;
		int32_t odd = 0;





		// Apply the even reconstruction filter to the lowpass band
		even += 11 * gg_lowpass_ptr[column + 0];
		even -=  4 * gg_lowpass_ptr[column + 1];
		even +=  1 * gg_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += gg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the value for use in the fast loop
		gg_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * gg_lowpass_ptr[column + 0];
		odd += 4 * gg_lowpass_ptr[column + 1];
		odd -= 1 * gg_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= gg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the value for use in the fast loop
		gg_odd_value = odd;


		// Process the first two u chroma output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * bg_lowpass_ptr[column + 0];
		even -=  4 * bg_lowpass_ptr[column + 1];
		even +=  1 * bg_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += bg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the value for use in the fast loop
		bg_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * bg_lowpass_ptr[column + 0];
		odd += 4 * bg_lowpass_ptr[column + 1];
		odd -= 1 * bg_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= bg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the value for use in the fast loop
		bg_odd_value = odd;


		// Process the first two v chroma output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * rg_lowpass_ptr[column + 0];
		even -=  4 * rg_lowpass_ptr[column + 1];
		even +=  1 * rg_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += rg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the value for use in the fast loop
		rg_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * rg_lowpass_ptr[column + 0];
		odd += 4 * rg_lowpass_ptr[column + 1];
		odd -= 1 * rg_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= rg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the value for use in the fast loop
		rg_odd_value = odd;


		// Process the rest of the columns up to the last column in the row
		for (; column < last_column; column ++)
		{
			int re,ge,be;
			int ro,go,bo;
			int ye,yo,u,v;
			int ue,uo,ve,vo;


			/***** First pair of luma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += gg_lowpass_ptr[column - 1];
			even -= gg_lowpass_ptr[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += gg_lowpass_ptr[column + 0];

			// Add the highpass correction
			even += gg_highpass_ptr[column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
		//	even >>= descale_shift;

			// Save the luma result for later output in the correct order
		//	y1_even_value = even;
			ge = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= gg_lowpass_ptr[column - 1];
			odd += gg_lowpass_ptr[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += gg_lowpass_ptr[column + 0];

			// Subtract the highpass correction
			odd -= gg_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
		//	odd >>= descale_shift;

			// Save the luma result for later output in the correct order
		//	y1_odd_value = odd;
			go = odd;


			/***** Pair of u chroma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += bg_lowpass_ptr[column - 1];
			even -= bg_lowpass_ptr[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += bg_lowpass_ptr[column + 0];

			// Add the highpass correction
			even += bg_highpass_ptr[column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
		//	even >>= descale_shift;

			// Save the u chroma result for later output in the correct order
		//	bg_even_value = even;
			be = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= bg_lowpass_ptr[column - 1];
			odd += bg_lowpass_ptr[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += bg_lowpass_ptr[column + 0];

			// Subtract the highpass correction
			odd -= bg_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
		//	odd >>= descale_shift;

			// Save the u chroma result for later output in the correct order
		//	bg_odd_value = odd;
			bo = odd;



			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += rg_lowpass_ptr[column - 1];
			even -= rg_lowpass_ptr[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += rg_lowpass_ptr[column + 0];

			// Add the highpass correction
			even += rg_highpass_ptr[column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
		//	even >>= descale_shift;

			// Save the v chroma result for later output in the correct order
		//	rg_even_value = even;
			re = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= rg_lowpass_ptr[column - 1];
			odd += rg_lowpass_ptr[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += rg_lowpass_ptr[column + 0];

			// Subtract the highpass correction
			odd -= rg_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
		//	odd >>= descale_shift;

			// Save the v chroma result for later output in the correct order
		//	rg_odd_value = odd;
			ro = odd;


		// We use 16-bit fixed-point arithmetic to approximate the color conversion coefficients
		//
		// Floating point arithmetic is
		//

			switch(decoder->frame.format)
			{
			case DECODED_FORMAT_R408: //AYUV
			case DECODED_FORMAT_V408: //UYVA
				ye = ((int)((fy_rmult * (float)re + fy_gmult * (float)ge + fy_bmult * (float)be)) >> (descale_shift + 6)) + 16;
				yo = ((int)((fy_rmult * (float)ro + fy_gmult * (float)go + fy_bmult * (float)bo)) >> (descale_shift + 6)) + 16;
				ue = ((int)((fu_rmult * (float)re + fu_gmult * (float)ge + fu_bmult * (float)be)) >> (descale_shift + 6)) + 128;
				uo = ((int)((fu_rmult * (float)ro + fu_gmult * (float)go + fu_bmult * (float)bo)) >> (descale_shift + 6)) + 128;
				ve = ((int)((fv_rmult * (float)re + fv_gmult * (float)ge + fv_bmult * (float)be)) >> (descale_shift + 6)) + 128;
				vo = ((int)((fv_rmult * (float)ro + fv_gmult * (float)go + fv_bmult * (float)bo)) >> (descale_shift + 6)) + 128;
			
				if(decoder->frame.format == DECODED_FORMAT_R408)//AYUV
				{
					*(colptr++) = 0xff;
					*(colptr++) = SATURATE_8U(ye);
					*(colptr++) = SATURATE_8U(ue);
					*(colptr++) = SATURATE_8U(ve);

					*(colptr++) = 0xff;
					*(colptr++) = SATURATE_8U(yo);
					*(colptr++) = SATURATE_8U(uo);
					*(colptr++) = SATURATE_8U(vo);
				}
				else	//UYVA
				{
					*(colptr++) = SATURATE_8U(ue);
					*(colptr++) = SATURATE_8U(ye);
					*(colptr++) = SATURATE_8U(ve);
					*(colptr++) = 0xff;

					*(colptr++) = SATURATE_8U(vo);
					*(colptr++) = SATURATE_8U(yo);
					*(colptr++) = SATURATE_8U(uo);
					*(colptr++) = 0xff;
				}
				break;
			case DECODED_FORMAT_YUYV:// Output the luma and chroma values in the correct order	
			case DECODED_FORMAT_UYVY:
				ye = ((int)((fy_rmult * (float)re + fy_gmult * (float)ge + fy_bmult * (float)be)) >> (descale_shift + 6)) + 16;
				yo = ((int)((fy_rmult * (float)ro + fy_gmult * (float)go + fy_bmult * (float)bo)) >> (descale_shift + 6)) + 16;
				u  = ((int)((fu_rmult * (float)(re+ro) + fu_gmult * (float)(ge+go) + fu_bmult * (float)(be+bo))) >> (1 + descale_shift + 6)) + 128;
				v  = ((int)((fv_rmult * (float)(re+ro) + fv_gmult * (float)(ge+go) + fv_bmult * (float)(be+bo))) >> (1 + descale_shift + 6)) + 128;

				if(decoder->frame.format == DECODED_FORMAT_YUYV)
				{
					*(colptr++) = SATURATE_8U(ye);
					*(colptr++) = SATURATE_8U(u);
					*(colptr++) = SATURATE_8U(yo);
					*(colptr++) = SATURATE_8U(v);
				}
				else
				{
					*(colptr++) = SATURATE_8U(u);
					*(colptr++) = SATURATE_8U(ye);
					*(colptr++) = SATURATE_8U(v);
					*(colptr++) = SATURATE_8U(yo);
				}
				break;
			}
		}

		// Should have exited the loop at the column for right border processing
	//	assert(column == last_column);


		// Redo the last two RGB444 pixels.
		column = last_column - 1;
		colptr -= 4; //two pixels

		// Process the last luma output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even border filter to the lowpass band
		even += 5 * gg_lowpass_ptr[column + 0];
		even += 4 * gg_lowpass_ptr[column - 1];
		even -= 1 * gg_lowpass_ptr[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += gg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		//even >>= descale_shift;

		// Save the luma result for later output in the correct order
		gg_even_value = even;

		// Apply the odd border filter to the lowpass band
		odd += 11 * gg_lowpass_ptr[column + 0];
		odd -=  4 * gg_lowpass_ptr[column - 1];
		odd +=  1 * gg_lowpass_ptr[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= gg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		//odd >>= descale_shift;

		// Save the luma result for later output in the correct order
		gg_odd_value = odd;

		// Process the last u chroma output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even border filter to the lowpass band
		even += 5 * bg_lowpass_ptr[column + 0];
		even += 4 * bg_lowpass_ptr[column - 1];
		even -= 1 * bg_lowpass_ptr[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += bg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		//even >>= descale_shift;

		// Save the u chroma result for later output in the correct order
		bg_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * bg_lowpass_ptr[column + 0];
		odd -=  4 * bg_lowpass_ptr[column - 1];
		odd +=  1 * bg_lowpass_ptr[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= bg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		//odd >>= descale_shift;

		// Save the u chroma result for later output in the correct order
		bg_odd_value = odd;

		// Process the last v chroma output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even border filter to the lowpass band
		even += 5 * rg_lowpass_ptr[column + 0];
		even += 4 * rg_lowpass_ptr[column - 1];
		even -= 1 * rg_lowpass_ptr[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += rg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		//even >>= descale_shift;

		// Save the v chroma result for later output in the correct order
		rg_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * rg_lowpass_ptr[column + 0];
		odd -=  4 * rg_lowpass_ptr[column - 1];
		odd +=  1 * rg_lowpass_ptr[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= rg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		//odd >>= descale_shift;

		// Save the v chroma result for later output in the correct order
		rg_odd_value = odd;

		{
			int ye,yo,ue,uo,ve,vo,u,v;
			int re = rg_even_value;
			int ro = rg_odd_value;
			int ge = gg_even_value;
			int go = gg_odd_value;
			int be = bg_even_value;
			int bo = bg_odd_value;

			switch(decoder->frame.format)
			{
			case DECODED_FORMAT_R408: //AYUV
			case DECODED_FORMAT_V408: //UYVA
				ye = ((int)((fy_rmult * (float)re + fy_gmult * (float)ge + fy_bmult * (float)be)) >> (descale_shift + 6)) + 16;
				yo = ((int)((fy_rmult * (float)ro + fy_gmult * (float)go + fy_bmult * (float)bo)) >> (descale_shift + 6)) + 16;
				ue = ((int)((fu_rmult * (float)re + fu_gmult * (float)ge + fu_bmult * (float)be)) >> (descale_shift + 6)) + 128;
				uo = ((int)((fu_rmult * (float)ro + fu_gmult * (float)go + fu_bmult * (float)bo)) >> (descale_shift + 6)) + 128;
				ve = ((int)((fv_rmult * (float)re + fv_gmult * (float)ge + fv_bmult * (float)be)) >> (descale_shift + 6)) + 128;
				vo = ((int)((fv_rmult * (float)ro + fv_gmult * (float)go + fv_bmult * (float)bo)) >> (descale_shift + 6)) + 128;
			
				if(decoder->frame.format == DECODED_FORMAT_R408)//AYUV
				{
					*(colptr++) = 0xff;
					*(colptr++) = SATURATE_8U(ye);
					*(colptr++) = SATURATE_8U(ue);
					*(colptr++) = SATURATE_8U(ve);

					*(colptr++) = 0xff;
					*(colptr++) = SATURATE_8U(yo);
					*(colptr++) = SATURATE_8U(uo);
					*(colptr++) = SATURATE_8U(vo);
				}
				else	//UYVA
				{
					*(colptr++) = SATURATE_8U(ue);
					*(colptr++) = SATURATE_8U(ye);
					*(colptr++) = SATURATE_8U(ve);
					*(colptr++) = 0xff;

					*(colptr++) = SATURATE_8U(vo);
					*(colptr++) = SATURATE_8U(yo);
					*(colptr++) = SATURATE_8U(uo);
					*(colptr++) = 0xff;
				}
				break;
			case DECODED_FORMAT_YUYV:// Output the luma and chroma values in the correct order	
			case DECODED_FORMAT_UYVY:
				ye = ((int)((fy_rmult * (float)re + fy_gmult * (float)ge + fy_bmult * (float)be)) >> (descale_shift + 6)) + 16;
				yo = ((int)((fy_rmult * (float)ro + fy_gmult * (float)go + fy_bmult * (float)bo)) >> (descale_shift + 6)) + 16;
				u  = ((int)((fu_rmult * (float)(re+ro) + fu_gmult * (float)(ge+go) + fu_bmult * (float)(be+bo))) >> (1 + descale_shift + 6)) + 128;
				v  = ((int)((fv_rmult * (float)(re+ro) + fv_gmult * (float)(ge+go) + fv_bmult * (float)(be+bo))) >> (1 + descale_shift + 6)) + 128;

				if(decoder->frame.format == DECODED_FORMAT_YUYV)
				{
					*(colptr++) = SATURATE_8U(ye);
					*(colptr++) = SATURATE_8U(u);
					*(colptr++) = SATURATE_8U(yo);
					*(colptr++) = SATURATE_8U(v);
				}
				else
				{
					*(colptr++) = SATURATE_8U(u);
					*(colptr++) = SATURATE_8U(ye);
					*(colptr++) = SATURATE_8U(v);
					*(colptr++) = SATURATE_8U(yo);
				}
				break;
			}
		}


		// Advance to the next row of coefficients in each channel
		gg_lowpass_ptr += lowpass_pitch[0];
		bg_lowpass_ptr += lowpass_pitch[1];
		rg_lowpass_ptr += lowpass_pitch[2];
		gg_highpass_ptr += highpass_pitch[0];
		bg_highpass_ptr += highpass_pitch[1];
		rg_highpass_ptr += highpass_pitch[2];

		// Advance the output pointer to the next row
		output += output_pitch;
	}
}

void InvertHorizontalStrip16sRGB2YUV(HorizontalFilterParams)
{
	g_cfhd_simd.invert_horizontal_strip16s_rgb2_yuv(decoder, thread_index, lowpass_band, lowpass_pitch, highpass_band, highpass_pitch, output_image, output_pitch, roi, precision, format);
}


void InvertHorizontalStrip16sRGBA2YUVA_scalar(HorizontalFilterParams)
{
	int num_channels = CODEC_MAX_CHANNELS; // need alpha
	int height = roi.height;
	int width = roi.width;

	// Note that the u and v chroma values are swapped
	PIXEL *g_lowpass_ptr = lowpass_band[0];
	PIXEL *r_lowpass_ptr = lowpass_band[1];
	PIXEL *b_lowpass_ptr = lowpass_band[2];
	PIXEL *a_lowpass_ptr = lowpass_band[3];
	PIXEL *g_highpass_ptr = highpass_band[0];
	PIXEL *r_highpass_ptr = highpass_band[1];
	PIXEL *b_highpass_ptr = highpass_band[2];
	PIXEL *a_highpass_ptr = highpass_band[3];

	uint8_t *output = output_image;

	// Process 8 luma coefficients per loop iteration
	const int column_step = 8;

	// Need to process two luma coefficients up to the last column to allow for chroma output
	const int last_column = width;
	int post_column = last_column - (last_column % column_step);

	// Need at least four luma values of border processing up to the last column
	//const int post_border = 2;

	int channel;
	int row;

	// Compute the amount of scaling required to reduce the output precision
	int descale_shift = (precision - 8);

	int shift = 8;

	float fy_rmult,fy_gmult,fy_bmult,fy_offset;
	float fu_rmult,fu_gmult,fu_bmult,fu_offset;
	float fv_rmult,fv_gmult,fv_bmult,fv_offset;

	int color_space = decoder->frame.colorspace;

	float rgb2yuv[3][4];
	float scale;

	
	decoder->frame.alpha_Companded = 1;

	switch(color_space & COLORSPACE_MASK)
	{
		case COLOR_SPACE_CG_601: //601
			{
			float rgb2yuv601[3][4] =
                {	{0.257f, 0.504f, 0.098f, 16.0f/255.0f},
                    {-0.148f,-0.291f, 0.439f, 128.0f/255.0f},
                    {0.439f,-0.368f,-0.071f, 128.0f/255.0f}
			};
			memcpy(rgb2yuv,rgb2yuv601, sizeof(rgb2yuv));
			}
			break;
		default: assert(0);
		case COLOR_SPACE_CG_709:
			{
			float rgb2yuv709[3][4] =
			{
                {0.183f, 0.614f, 0.062f, 16.0f/255.0f},
                {-0.101f,-0.338f, 0.439f, 128.0f/255.0f},
                {0.439f,-0.399f,-0.040f, 128.0f/255.0f}
			};
			memcpy(rgb2yuv,rgb2yuv709, sizeof(rgb2yuv));
			}
			break;
		case COLOR_SPACE_VS_601: //VS 601
			{
			float rgb2yuvVS601[3][4] =
			{
                {0.299f,0.587f,0.114f,0},
                {-0.172f,-0.339f,0.511f,128.0f/255.0f},
                {0.511f,-0.428f,-0.083f,128.0f/255.0f}
			};
			memcpy(rgb2yuv,rgb2yuvVS601, sizeof(rgb2yuv));
			}
			break;
		case COLOR_SPACE_VS_709:
			{
			float rgb2yuvVS709[3][4] =
			{
                {0.213f,0.715f,0.072f,0},
                {-0.117f,-0.394f,0.511f,128.0f/255.0f},
                {0.511f,-0.464f,-0.047f,128.0f/255.0f}
			};
			memcpy(rgb2yuv,rgb2yuvVS709, sizeof(rgb2yuv));
			}
			break;
	}



	// We use 16-bit fixed-point arithmetic to approximate the color conversion coefficients
	//
	// Floating point arithmetic is
	//
	// Y  = 0.257 * R + 0.504 * G + 0.098 * B + 16.5;
	// Cb =-0.148 * R - 0.291 * G + 0.439 * B + 128.5;
	// Cr = 0.439 * R - 0.368 * G - 0.071 * B + 128.5;
	//
	// Fixed point approximation (8-bit) is
	//
	// Y  = ( 66 * R + 129 * G +  25 * B +  4224) >> 8;
	// Cb = (-38 * R -  74 * G + 112 * B + 32896) >> 8;
	// Cr = (112 * R -  94 * G -  18 * B + 32896) >> 8;

	// 601 video systems
	// Y = 0.299R + 0.587G + 0.114B
	// Cb = -0.172R - 0.339G + 0.511B + 128
	// Cr = 0.511R - 0.428G - 0.083B + 128

	// 709 video systems
	// Y = 0.213R + 0.715G + 0.072B
	// Cb = -0.117R - 0.394G + 0.511B + 128
	// Cr = 0.511R - 0.464G - 0.047B + 128

	// 709 sRGB
	// Y = 0.183R + 0.614G + 0.062B + 16
	// Cb = -0.101R - 0.338G + 0.439B + 128
	// Cr = 0.439R - 0.399G - 0.040B + 128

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


	// Convert the pitch to units of pixels
	for (channel = 0; channel < num_channels; channel++)
	{
		lowpass_pitch[channel] /= sizeof(PIXEL);
		highpass_pitch[channel] /= sizeof(PIXEL);
	}

	output_pitch /= sizeof(uint8_t);

	// Adjust the end of the fast loop if necessary for border processing
	//if (post_column > (last_column - post_border))  // DAN08112004 - ignore end row calc -- use SSE to edge.
	//	post_column -= column_step;

	// Check that there is enough margin to accommodate border processing
//	assert(post_column <= (last_column - post_border));

	// Process each row of the strip
	for (row = 0; row < height; row++)
	{
		uint8_t *colptr = (uint8_t *)&output[0];

		int32_t g_even_value;
		int32_t b_even_value;
		int32_t r_even_value;
		int32_t a_even_value;
		int32_t g_odd_value;
		int32_t b_odd_value;
		int32_t r_odd_value;
		int32_t a_odd_value;


		// Start processing at the beginning of the row
		int column = 0;

		// Process the first two luma output points with special filters for the left border
		int32_t even = 0;
		int32_t odd = 0;





		// Apply the even reconstruction filter to the lowpass band
		even += 11 * g_lowpass_ptr[column + 0];
		even -=  4 * g_lowpass_ptr[column + 1];
		even +=  1 * g_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += g_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the value for use in the fast loop
		g_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * g_lowpass_ptr[column + 0];
		odd += 4 * g_lowpass_ptr[column + 1];
		odd -= 1 * g_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= g_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the value for use in the fast loop
		g_odd_value = odd;


		// Process the first two u chroma output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * b_lowpass_ptr[column + 0];
		even -=  4 * b_lowpass_ptr[column + 1];
		even +=  1 * b_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += b_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the value for use in the fast loop
		b_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * b_lowpass_ptr[column + 0];
		odd += 4 * b_lowpass_ptr[column + 1];
		odd -= 1 * b_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= b_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the value for use in the fast loop
		b_odd_value = odd;


		// Process the first two v chroma output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * r_lowpass_ptr[column + 0];
		even -=  4 * r_lowpass_ptr[column + 1];
		even +=  1 * r_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += r_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		even >>= descale_shift;

		// Save the value for use in the fast loop
		r_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * r_lowpass_ptr[column + 0];
		odd += 4 * r_lowpass_ptr[column + 1];
		odd -= 1 * r_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= r_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		odd >>= descale_shift;

		// Save the value for use in the fast loop
		r_odd_value = odd;
		
		
		
		// Process the first two v chroma output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		if(decoder->codec.num_channels == 4)
		{
			even += 11 * a_lowpass_ptr[column + 0];
			even -=  4 * a_lowpass_ptr[column + 1];
			even +=  1 * a_lowpass_ptr[column + 2];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);

			// Add the highpass correction
			even += a_highpass_ptr[column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
			even >>= descale_shift;

			// Save the value for use in the fast loop
			a_even_value = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd += 5 * a_lowpass_ptr[column + 0];
			odd += 4 * a_lowpass_ptr[column + 1];
			odd -= 1 * a_lowpass_ptr[column + 2];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);

			// Subtract the highpass correction
			odd -= a_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
			odd >>= descale_shift;

			// Save the value for use in the fast loop
			a_odd_value = odd;
		}
		else
		{
			a_odd_value = a_even_value = 255;
		}




		// Process the rest of the columns up to the last column in the row
		for (; column < last_column; column ++)
		{
			int re,ge,be,ae;
			int ro,go,bo,ao;
			int ye,yo;
			int ue,uo,ve,vo;


			/***** First pair of luma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += g_lowpass_ptr[column - 1];
			even -= g_lowpass_ptr[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += g_lowpass_ptr[column + 0];

			// Add the highpass correction
			even += g_highpass_ptr[column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
		//	even >>= descale_shift;

			// Save the luma result for later output in the correct order
		//	y1_even_value = even;
			ge = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= g_lowpass_ptr[column - 1];
			odd += g_lowpass_ptr[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += g_lowpass_ptr[column + 0];

			// Subtract the highpass correction
			odd -= g_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
		//	odd >>= descale_shift;

			// Save the luma result for later output in the correct order
		//	y1_odd_value = odd;
			go = odd;


			/***** Pair of u chroma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += b_lowpass_ptr[column - 1];
			even -= b_lowpass_ptr[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += b_lowpass_ptr[column + 0];

			// Add the highpass correction
			even += b_highpass_ptr[column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
		//	even >>= descale_shift;

			// Save the u chroma result for later output in the correct order
		//	b_even_value = even;
			be = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= b_lowpass_ptr[column - 1];
			odd += b_lowpass_ptr[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += b_lowpass_ptr[column + 0];

			// Subtract the highpass correction
			odd -= b_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
		//	odd >>= descale_shift;

			// Save the u chroma result for later output in the correct order
		//	b_odd_value = odd;
			bo = odd;



			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += r_lowpass_ptr[column - 1];
			even -= r_lowpass_ptr[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += r_lowpass_ptr[column + 0];

			// Add the highpass correction
			even += r_highpass_ptr[column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
		//	even >>= descale_shift;

			// Save the v chroma result for later output in the correct order
		//	r_even_value = even;
			re = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= r_lowpass_ptr[column - 1];
			odd += r_lowpass_ptr[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += r_lowpass_ptr[column + 0];

			// Subtract the highpass correction
			odd -= r_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
		//	odd >>= descale_shift;

			// Save the v chroma result for later output in the correct order
		//	r_odd_value = odd;
			ro = odd;


			// Apply the even reconstruction filter to the lowpass band
			if(decoder->codec.num_channels == 4)
			{
				even = 0;
				even += a_lowpass_ptr[column - 1];
				even -= a_lowpass_ptr[column + 1];
				even += 4; //DAN20050921
				even >>= 3;
				even += a_lowpass_ptr[column + 0];

				// Add the highpass correction
				even += a_highpass_ptr[column];
				even = DivideByShift(even, 1);

				// Reduce the precision to eight bits
			//	even >>= descale_shift;

				// Save the v chroma result for later output in the correct order
			//	a_even_value = even;
				ae = even << 4; //12-bit
				
				ae -= alphacompandDCoffset;
				ae <<= 3; //15-bit
				ae *= alphacompandGain;
				ae >>= 16; //12-bit
				ae >>= 4; //8-bit
				if (ae < 0) ae = 0; else if (ae > 255) ae = 255;

				// Apply the odd reconstruction filter to the lowpass band
				odd = 0;
				odd -= a_lowpass_ptr[column - 1];
				odd += a_lowpass_ptr[column + 1];
				odd += 4; //DAN20050921
				odd >>= 3;
				odd += a_lowpass_ptr[column + 0];

				// Subtract the highpass correction
				odd -= a_highpass_ptr[column];
				odd = DivideByShift(odd, 1);

				// Reduce the precision to eight bits
			//	odd >>= descale_shift;

				// Save the v chroma result for later output in the correct order
			//	a_odd_value = odd;
				ao = odd << 4; //12-bit
				
				ao -= alphacompandDCoffset;
				ao <<= 3; //15-bit
				ao *= alphacompandGain;
				ao >>= 16; //12-bit
				ao >>= 4; //8-bit
				if (ao < 0) ao = 0; else if (ao > 255) ao = 255;
			}
			else
			{
				ae = ao = 255;
			}


		// We use 16-bit fixed-point arithmetic to approximate the color conversion coefficients
		//
		// Floating point arithmetic is
		//

			switch(decoder->frame.format)
			{
			case DECODED_FORMAT_R408: //AYUV
			case DECODED_FORMAT_V408: //UYVA
				ye = ((int)((fy_rmult * (float)re + fy_gmult * (float)ge + fy_bmult * (float)be)) >> (descale_shift + 6)) + 16;
				yo = ((int)((fy_rmult * (float)ro + fy_gmult * (float)go + fy_bmult * (float)bo)) >> (descale_shift + 6)) + 16;
				ue = ((int)((fu_rmult * (float)re + fu_gmult * (float)ge + fu_bmult * (float)be)) >> (descale_shift + 6)) + 128;
				uo = ((int)((fu_rmult * (float)ro + fu_gmult * (float)go + fu_bmult * (float)bo)) >> (descale_shift + 6)) + 128;
				ve = ((int)((fv_rmult * (float)re + fv_gmult * (float)ge + fv_bmult * (float)be)) >> (descale_shift + 6)) + 128;
				vo = ((int)((fv_rmult * (float)ro + fv_gmult * (float)go + fv_bmult * (float)bo)) >> (descale_shift + 6)) + 128;
			
				if(decoder->frame.format == DECODED_FORMAT_R408)//AYUV
				{
					*(colptr++) = SATURATE_8U(ae);
					*(colptr++) = SATURATE_8U(ye);
					*(colptr++) = SATURATE_8U(ue);
					*(colptr++) = SATURATE_8U(ve);

					*(colptr++) = SATURATE_8U(ao);
					*(colptr++) = SATURATE_8U(yo);
					*(colptr++) = SATURATE_8U(uo);
					*(colptr++) = SATURATE_8U(vo);
				}
				else	//UYVA
				{
					*(colptr++) = SATURATE_8U(ue);
					*(colptr++) = SATURATE_8U(ye);
					*(colptr++) = SATURATE_8U(ve);
					*(colptr++) = SATURATE_8U(ae);

					*(colptr++) = SATURATE_8U(vo);
					*(colptr++) = SATURATE_8U(yo);
					*(colptr++) = SATURATE_8U(uo);
					*(colptr++) = SATURATE_8U(ao);
				}
				break;
			}
		}

		// Should have exited the loop at the column for right border processing
	//	assert(column == last_column);


		// Redo the last two RGB444 pixels.
		column = last_column - 1;
		colptr -= 4; //two pixels

		// Process the last luma output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even border filter to the lowpass band
		even += 5 * g_lowpass_ptr[column + 0];
		even += 4 * g_lowpass_ptr[column - 1];
		even -= 1 * g_lowpass_ptr[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += g_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		//even >>= descale_shift;

		// Save the luma result for later output in the correct order
		g_even_value = even;

		// Apply the odd border filter to the lowpass band
		odd += 11 * g_lowpass_ptr[column + 0];
		odd -=  4 * g_lowpass_ptr[column - 1];
		odd +=  1 * g_lowpass_ptr[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= g_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		//odd >>= descale_shift;

		// Save the luma result for later output in the correct order
		g_odd_value = odd;

		// Process the last u chroma output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even border filter to the lowpass band
		even += 5 * b_lowpass_ptr[column + 0];
		even += 4 * b_lowpass_ptr[column - 1];
		even -= 1 * b_lowpass_ptr[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += b_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		//even >>= descale_shift;

		// Save the u chroma result for later output in the correct order
		b_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * b_lowpass_ptr[column + 0];
		odd -=  4 * b_lowpass_ptr[column - 1];
		odd +=  1 * b_lowpass_ptr[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= b_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		//odd >>= descale_shift;

		// Save the u chroma result for later output in the correct order
		b_odd_value = odd;

		
		// Process the last v chroma output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even border filter to the lowpass band
		even += 5 * r_lowpass_ptr[column + 0];
		even += 4 * r_lowpass_ptr[column - 1];
		even -= 1 * r_lowpass_ptr[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += r_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		//even >>= descale_shift;

		// Save the v chroma result for later output in the correct order
		r_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * r_lowpass_ptr[column + 0];
		odd -=  4 * r_lowpass_ptr[column - 1];
		odd +=  1 * r_lowpass_ptr[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= r_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		//odd >>= descale_shift;

		// Save the v chroma result for later output in the correct order
		r_odd_value = odd;
		
		
		// Process the last v chroma output points with special filters for the right border
		even = 0;
		odd = 0;

		if(decoder->codec.num_channels == 4)
		{
			// Apply the even border filter to the lowpass band
			even += 5 * a_lowpass_ptr[column + 0];
			even += 4 * a_lowpass_ptr[column - 1];
			even -= 1 * a_lowpass_ptr[column - 2];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);

			// Add the highpass correction
			even += a_highpass_ptr[column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
			//even >>= descale_shift;

			// Save the v chroma result for later output in the correct order
			a_even_value = even; //12-bit
			
			a_even_value -= alphacompandDCoffset;
			a_even_value <<= 3; //15-bit
			a_even_value *= alphacompandGain;
			a_even_value >>= 16; //12-bit
			a_even_value >>= 4; //8-bit
			if (a_even_value < 0) a_even_value = 0; else if (a_even_value > 255) a_even_value = 255;

			// Apply the odd reconstruction filter to the lowpass band
			odd += 11 * a_lowpass_ptr[column + 0];
			odd -=  4 * a_lowpass_ptr[column - 1];
			odd +=  1 * a_lowpass_ptr[column - 2];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);

			// Subtract the highpass correction
			odd -= a_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
			//odd >>= descale_shift;

			// Save the v chroma result for later output in the correct order
			a_odd_value = odd; //12-bit
					
			a_odd_value -= alphacompandDCoffset;
			a_odd_value <<= 3; //15-bit
			a_odd_value *= alphacompandGain;
			a_odd_value >>= 16; //12-bit
			a_odd_value >>= 4; //8-bit
			if (a_odd_value < 0) a_odd_value = 0; else if (a_odd_value > 255) a_odd_value = 255;
		}
		else
		{
			a_even_value = a_odd_value = 255;
		}
	
		{
			int ye,yo,ue,uo,ve,vo;
			int re = r_even_value;
			int ro = r_odd_value;
			int ge = g_even_value;
			int go = g_odd_value;
			int be = b_even_value;
			int bo = b_odd_value;
			int ae = a_even_value;
			int ao = a_odd_value;

			switch(decoder->frame.format)
			{
			case DECODED_FORMAT_R408: //AYUV
			case DECODED_FORMAT_V408: //UYVA
				ye = ((int)((fy_rmult * (float)re + fy_gmult * (float)ge + fy_bmult * (float)be)) >> (descale_shift + 6)) + 16;
				yo = ((int)((fy_rmult * (float)ro + fy_gmult * (float)go + fy_bmult * (float)bo)) >> (descale_shift + 6)) + 16;
				ue = ((int)((fu_rmult * (float)re + fu_gmult * (float)ge + fu_bmult * (float)be)) >> (descale_shift + 6)) + 128;
				uo = ((int)((fu_rmult * (float)ro + fu_gmult * (float)go + fu_bmult * (float)bo)) >> (descale_shift + 6)) + 128;
				ve = ((int)((fv_rmult * (float)re + fv_gmult * (float)ge + fv_bmult * (float)be)) >> (descale_shift + 6)) + 128;
				vo = ((int)((fv_rmult * (float)ro + fv_gmult * (float)go + fv_bmult * (float)bo)) >> (descale_shift + 6)) + 128;
			
				if(decoder->frame.format == DECODED_FORMAT_R408)//AYUV
				{
					*(colptr++) = SATURATE_8U(ae);
					*(colptr++) = SATURATE_8U(ye);
					*(colptr++) = SATURATE_8U(ue);
					*(colptr++) = SATURATE_8U(ve);

					*(colptr++) = SATURATE_8U(ao);
					*(colptr++) = SATURATE_8U(yo);
					*(colptr++) = SATURATE_8U(uo);
					*(colptr++) = SATURATE_8U(vo);
				}
				else	//UYVA
				{
					*(colptr++) = SATURATE_8U(ue);
					*(colptr++) = SATURATE_8U(ye);
					*(colptr++) = SATURATE_8U(ve);
					*(colptr++) = SATURATE_8U(ae);

					*(colptr++) = SATURATE_8U(vo);
					*(colptr++) = SATURATE_8U(yo);
					*(colptr++) = SATURATE_8U(uo);
					*(colptr++) = SATURATE_8U(ao);
				}
				break;
			}
		}


		// Advance to the next row of coefficients in each channel
		g_lowpass_ptr += lowpass_pitch[0];
		b_lowpass_ptr += lowpass_pitch[1];
		r_lowpass_ptr += lowpass_pitch[2];
		g_highpass_ptr += highpass_pitch[0];
		b_highpass_ptr += highpass_pitch[1];
		r_highpass_ptr += highpass_pitch[2];
		if(decoder->codec.num_channels == 4)
		{
			a_lowpass_ptr += lowpass_pitch[3];
			a_highpass_ptr += highpass_pitch[3];
		}

		// Advance the output pointer to the next row
		output += output_pitch;
	}
}

void InvertHorizontalStrip16sRGBA2YUVA(HorizontalFilterParams)
{
	g_cfhd_simd.invert_horizontal_strip16s_rgba2_yuva(decoder, thread_index, lowpass_band, lowpass_pitch, highpass_band, highpass_pitch, output_image, output_pitch, roi, precision, format);
}


// Used in RT YR16 playback
// Apply the inverse horizontal transform to reconstruct a strip of rows into packed YUV pixels
void InvertHorizontalStrip16sRGB2YR16_scalar(HorizontalFilterParams)
{
	int num_channels = CODEC_NUM_CHANNELS;
	int height = roi.height;
	int width = roi.width;

	// Note that the u and v chroma values are swapped
	PIXEL *gg_lowpass_ptr = lowpass_band[0];
	PIXEL *rg_lowpass_ptr = lowpass_band[1];
	PIXEL *bg_lowpass_ptr = lowpass_band[2];
	PIXEL *gg_highpass_ptr = highpass_band[0];
	PIXEL *rg_highpass_ptr = highpass_band[1];
	PIXEL *bg_highpass_ptr = highpass_band[2];

	uint8_t *output = output_image;

	// Process 8 luma coefficients per loop iteration
	const int column_step = 8;

	// Need to process two luma coefficients up to the last column to allow for chroma output
	const int last_column = width;
	int post_column = last_column - (last_column % column_step);

	// Need at least four luma values of border processing up to the last column
	//const int post_border = 2;

	int channel;
	int row;

	// Compute the amount of scaling required to reduce the output precision
	//int descale_shift = (precision - 8);

	int shift = 8;
	float scale;

	float fy_rmult,fy_gmult,fy_bmult,fy_offset;
	float fu_rmult,fu_gmult,fu_bmult,fu_offset;
	float fv_rmult,fv_gmult,fv_bmult,fv_offset;

	int color_space = decoder->frame.colorspace;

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
	//int yoffset = 16;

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

	scale = 4.0;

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


	// Convert the pitch to units of pixels
	for (channel = 0; channel < num_channels; channel++)
	{
		lowpass_pitch[channel] /= sizeof(PIXEL);
		highpass_pitch[channel] /= sizeof(PIXEL);
	}

	output_pitch /= sizeof(uint8_t);

	// Adjust the end of the fast loop if necessary for border processing
	//if (post_column > (last_column - post_border))  // DAN08112004 - ignore end row calc -- use SSE to edge.
	//	post_column -= column_step;

	// Check that there is enough margin to accommodate border processing
//	assert(post_column <= (last_column - post_border));

	// Process each row of the strip
	for (row = 0; row < height; row++)
	{
		uint8_t *colptr = (uint8_t *)&output[0];
		PIXEL16U *Yptr = (PIXEL16U *)&output[0];
		PIXEL16U *Vptr = Yptr + width*2;
		PIXEL16U *Uptr = Vptr + (width);
		int32_t lastU0=0,lastV0=0;

		int32_t gg_even_value;
		int32_t bg_even_value;
		int32_t rg_even_value;
		int32_t gg_odd_value;
		int32_t bg_odd_value;
		int32_t rg_odd_value;


		// Start processing at the beginning of the row
		int column = 0;

		// Process the first two luma output points with special filters for the left border
		int32_t even = 0;
		int32_t odd = 0;


		// Apply the even reconstruction filter to the lowpass band
		even += 11 * gg_lowpass_ptr[column + 0];
		even -=  4 * gg_lowpass_ptr[column + 1];
		even +=  1 * gg_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += gg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
	//	even >>= descale_shift;

		// Save the value for use in the fast loop
		gg_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * gg_lowpass_ptr[column + 0];
		odd += 4 * gg_lowpass_ptr[column + 1];
		odd -= 1 * gg_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= gg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
	//	odd >>= descale_shift;

		// Save the value for use in the fast loop
		gg_odd_value = odd;


		// Process the first two u chroma output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * bg_lowpass_ptr[column + 0];
		even -=  4 * bg_lowpass_ptr[column + 1];
		even +=  1 * bg_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += bg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
	//	even >>= descale_shift;

		// Save the value for use in the fast loop
		bg_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * bg_lowpass_ptr[column + 0];
		odd += 4 * bg_lowpass_ptr[column + 1];
		odd -= 1 * bg_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= bg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
	//	odd >>= descale_shift;

		// Save the value for use in the fast loop
		bg_odd_value = odd;


		// Process the first two v chroma output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * rg_lowpass_ptr[column + 0];
		even -=  4 * rg_lowpass_ptr[column + 1];
		even +=  1 * rg_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += rg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
	//	even >>= descale_shift;

		// Save the value for use in the fast loop
		rg_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * rg_lowpass_ptr[column + 0];
		odd += 4 * rg_lowpass_ptr[column + 1];
		odd -= 1 * rg_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= rg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
	//	odd >>= descale_shift;

		// Save the value for use in the fast loop
		rg_odd_value = odd;


		// Process the rest of the columns up to the last column in the row
		for (; column < last_column; column ++)
		{
			int re,ge,be;
			int ro,go,bo;
			int ye,yo,u,v;


			/***** First pair of luma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += gg_lowpass_ptr[column - 1];
			even -= gg_lowpass_ptr[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += gg_lowpass_ptr[column + 0];

			// Add the highpass correction
			even += gg_highpass_ptr[column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
		//	even >>= descale_shift;

			// Save the luma result for later output in the correct order
		//	y1_even_value = even;
			ge = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= gg_lowpass_ptr[column - 1];
			odd += gg_lowpass_ptr[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += gg_lowpass_ptr[column + 0];

			// Subtract the highpass correction
			odd -= gg_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
		//	odd >>= descale_shift;

			// Save the luma result for later output in the correct order
		//	y1_odd_value = odd;
			go = odd;


			/***** Pair of u chroma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += bg_lowpass_ptr[column - 1];
			even -= bg_lowpass_ptr[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += bg_lowpass_ptr[column + 0];

			// Add the highpass correction
			even += bg_highpass_ptr[column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
		//	even >>= descale_shift;

			// Save the u chroma result for later output in the correct order
		//	bg_even_value = even;
			be = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= bg_lowpass_ptr[column - 1];
			odd += bg_lowpass_ptr[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += bg_lowpass_ptr[column + 0];

			// Subtract the highpass correction
			odd -= bg_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
		//	odd >>= descale_shift;

			// Save the u chroma result for later output in the correct order
		//	bg_odd_value = odd;
			bo = odd;



			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += rg_lowpass_ptr[column - 1];
			even -= rg_lowpass_ptr[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += rg_lowpass_ptr[column + 0];

			// Add the highpass correction
			even += rg_highpass_ptr[column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
		//	even >>= descale_shift;

			// Save the v chroma result for later output in the correct order
		//	rg_even_value = even;
			re = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= rg_lowpass_ptr[column - 1];
			odd += rg_lowpass_ptr[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += rg_lowpass_ptr[column + 0];

			// Subtract the highpass correction
			odd -= rg_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
		//	odd >>= descale_shift;

			// Save the v chroma result for later output in the correct order
		//	rg_odd_value = odd;
			ro = odd;


		// We use 16-bit fixed-point arithmetic to approximate the color conversion coefficients
		//
		// Floating point arithmetic is
		//
			ye = ((int)((fy_rmult * (float)re + fy_gmult * (float)ge + fy_bmult * (float)be))) + (int)fy_offset;
			yo = ((int)((fy_rmult * (float)ro + fy_gmult * (float)go + fy_bmult * (float)bo))) + (int)fy_offset;



#if 1	// 4:4:4 to 4:2:2 // U = (U1+U2)/2
			u  = ((int)((fu_rmult * (float)(re+ro) + fu_gmult * (float)(ge+go) + fu_bmult * (float)(be+bo))) >> (1)) + (int)fu_offset;
			v  = ((int)((fv_rmult * (float)(re+ro) + fv_gmult * (float)(ge+go) + fv_bmult * (float)(be+bo))) >> (1)) + (int)fv_offset;
#else	// 4:4:4 to 4:2:2 // U = (U1+2.U2+U3)/4 (correct centre weighting)
			//TODO non-SSE2 version of this down sample
#endif
			// Output the luma and chroma values in the correct order
			*(Yptr++) = SATURATE_16U(ye<<2);
			*(Yptr++) = SATURATE_16U(yo<<2);
			*(Vptr++) = SATURATE_16U(v<<2);
			*(Uptr++) = SATURATE_16U(u<<2);
		}




		// Redo the last two RGB444 pixels.
		column = last_column - 1;
		Yptr -= 2; //two pixels
		Uptr--;
		Vptr--;

		// Process the last luma output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even border filter to the lowpass band
		even += 5 * gg_lowpass_ptr[column + 0];
		even += 4 * gg_lowpass_ptr[column - 1];
		even -= 1 * gg_lowpass_ptr[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += gg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		//even >>= descale_shift;

		// Save the luma result for later output in the correct order
		gg_even_value = even;

		// Apply the odd border filter to the lowpass band
		odd += 11 * gg_lowpass_ptr[column + 0];
		odd -=  4 * gg_lowpass_ptr[column - 1];
		odd +=  1 * gg_lowpass_ptr[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= gg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		//odd >>= descale_shift;

		// Save the luma result for later output in the correct order
		gg_odd_value = odd;

		// Process the last u chroma output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even border filter to the lowpass band
		even += 5 * bg_lowpass_ptr[column + 0];
		even += 4 * bg_lowpass_ptr[column - 1];
		even -= 1 * bg_lowpass_ptr[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += bg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		//even >>= descale_shift;

		// Save the u chroma result for later output in the correct order
		bg_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * bg_lowpass_ptr[column + 0];
		odd -=  4 * bg_lowpass_ptr[column - 1];
		odd +=  1 * bg_lowpass_ptr[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= bg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		//odd >>= descale_shift;

		// Save the u chroma result for later output in the correct order
		bg_odd_value = odd;

		// Process the last v chroma output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even border filter to the lowpass band
		even += 5 * rg_lowpass_ptr[column + 0];
		even += 4 * rg_lowpass_ptr[column - 1];
		even -= 1 * rg_lowpass_ptr[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += rg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
		//even >>= descale_shift;

		// Save the v chroma result for later output in the correct order
		rg_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * rg_lowpass_ptr[column + 0];
		odd -=  4 * rg_lowpass_ptr[column - 1];
		odd +=  1 * rg_lowpass_ptr[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= rg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		//odd >>= descale_shift;

		// Save the v chroma result for later output in the correct order
		rg_odd_value = odd;

		{
			int ye,yo,u,v;
			int re = rg_even_value;
			int ro = rg_odd_value;
			int ge = gg_even_value;
			int go = gg_odd_value;
			int be = bg_even_value;
			int bo = bg_odd_value;

			// We use 16-bit fixed-point arithmetic to approximate the color conversion coefficients
			//
			// Floating point arithmetic is
		//
			ye = ((int)((fy_rmult * (float)re + fy_gmult * (float)ge + fy_bmult * (float)be))) + (int)fy_offset;
			yo = ((int)((fy_rmult * (float)ro + fy_gmult * (float)go + fy_bmult * (float)bo))) + (int)fy_offset;


#if 1	// 4:4:4 to 4:2:2 // U = (U1+U2)/2
			u  = ((int)((fu_rmult * (float)(re+ro) + fu_gmult * (float)(ge+go) + fu_bmult * (float)(be+bo))) >> (1)) + (int)fu_offset;
			v  = ((int)((fv_rmult * (float)(re+ro) + fv_gmult * (float)(ge+go) + fv_bmult * (float)(be+bo))) >> (1)) + (int)fv_offset;
#else	// 4:4:4 to 4:2:2 // U = (U1+2.U2+U3)/4 (correct centre weighting)
			//TODO non-SSE2 version of this down sample
#endif
			// Output the luma and chroma values in the correct order
			*(Yptr++) = SATURATE_16U(ye<<2);
			*(Yptr++) = SATURATE_16U(yo<<2);
			*(Vptr++) = SATURATE_16U(v<<2);
			*(Uptr++) = SATURATE_16U(u<<2);
		}


		// Should have exited the loop at the column for right border processing
	//	assert(column == last_column);
		// Advance to the next row of coefficients in each channel
		gg_lowpass_ptr += lowpass_pitch[0];
		bg_lowpass_ptr += lowpass_pitch[1];
		rg_lowpass_ptr += lowpass_pitch[2];
		gg_highpass_ptr += highpass_pitch[0];
		bg_highpass_ptr += highpass_pitch[1];
		rg_highpass_ptr += highpass_pitch[2];

		// Advance the output pointer to the next row
		output += output_pitch;
	}
}

void InvertHorizontalStrip16sRGB2YR16(HorizontalFilterParams)
{
	g_cfhd_simd.invert_horizontal_strip16s_rgb2_yr16(decoder, thread_index, lowpass_band, lowpass_pitch, highpass_band, highpass_pitch, output_image, output_pitch, roi, precision, format);
}

void InvertHorizontalStrip16sRGB2v210(HorizontalFilterParams)
{
	uint8_t buffer[8200*4],*bptr = buffer;
	int width = roi.width;
	//int height = roi.height;

	//align for SSE2
	bptr += 15;
	bptr = (uint8_t*)(((uintptr_t)bptr) & ~15);

	InvertHorizontalStrip16sRGB2YR16(decoder, thread_index,
			lowpass_band, lowpass_pitch,
			highpass_band, highpass_pitch,
			bptr,
			width * 2 * 4,
			roi,
			precision,
			format);

	{
		PIXEL *plane_array[3];
		int plane_pitch[3];
		ROI newroi;

		plane_array[0] = (PIXEL *)bptr;
		plane_array[1] = (PIXEL *)(bptr + width * 4);
		plane_array[2] = (PIXEL *)(bptr + width * 6);

		plane_pitch[0] = width * 4 * 2;
		plane_pitch[1] = width * 4 * 2;
		plane_pitch[2] = width * 4 * 2;

		newroi.width = width*2;
		newroi.height = 2;

		//TODO support YU64 as well, so we could YU64 this way
		ConvertYUVStripPlanarToV210(plane_array, plane_pitch, newroi, output_image,
			output_pitch, width * 2, format, decoder->frame.colorspace, 16);

	}
}

// Used in RT B64A playback
// Apply the inverse horizontal transform to reconstruct a strip of rows into packed RG30 pixels
void InvertHorizontalStrip16sRGB2B64A_scalar(HorizontalFilterParams)
{
	int num_channels = CODEC_NUM_CHANNELS;
	int height = roi.height;
	int width = roi.width;

	// Note that the u and v chroma values are swapped
	PIXEL *g_lowpass_ptr = lowpass_band[0];
	PIXEL *r_lowpass_ptr = lowpass_band[1];
	PIXEL *b_lowpass_ptr = lowpass_band[2];
	PIXEL *a_lowpass_ptr = lowpass_band[3];
	PIXEL *g_highpass_ptr = highpass_band[0];
	PIXEL *r_highpass_ptr = highpass_band[1];
	PIXEL *b_highpass_ptr = highpass_band[2];
	PIXEL *a_highpass_ptr = highpass_band[3];

	uint8_t *output = output_image;

	// Process 8 luma coefficients per loop iteration
	const int column_step = 8;

	// Need to process two luma coefficients up to the last column to allow for chroma output
	const int last_column = width;
	int post_column = last_column - (last_column % column_step);

	// Need at least four luma values of border processing up to the last column
	//const int post_border = 2;

	int channel;
	int row;

	// Compute the amount of scaling required to reduce the output precision
	//int descale_shift = (precision - 8);

	int shift = 8;

	float scale;

	
	decoder->frame.alpha_Companded = 1;

	num_channels = decoder->codec.num_channels;


	scale = 4.0;

	shift-=2;


	// Convert the pitch to units of pixels
	for (channel = 0; channel < num_channels; channel++)
	{
		lowpass_pitch[channel] /= sizeof(PIXEL);
		highpass_pitch[channel] /= sizeof(PIXEL);
	}

	output_pitch /= sizeof(uint8_t);

	// Adjust the end of the fast loop if necessary for border processing
	//if (post_column > (last_column - post_border))  // DAN08112004 - ignore end row calc -- use SSE to edge.
	//	post_column -= column_step;

	// Check that there is enough margin to accommodate border processing
//	assert(post_column <= (last_column - post_border));

	// Process each row of the strip
	for (row = 0; row < height; row++)
	{
		PIXEL16U *colptr = (PIXEL16U *)&output[0];
		//uint32_t *RG30ptr = (uint32_t *)&output[0];

		int32_t g_even_value;
		int32_t b_even_value;
		int32_t r_even_value;
		int32_t a_even_value;
		int32_t g_odd_value;
		int32_t b_odd_value;
		int32_t r_odd_value;
		int32_t a_odd_value;


		// Start processing at the beginning of the row
		int column = 0;

		// Process the first two luma output points with special filters for the left border
		int32_t even = 0;
		int32_t odd = 0;


		// Apply the even reconstruction filter to the lowpass band
		even += 11 * g_lowpass_ptr[column + 0];
		even -=  4 * g_lowpass_ptr[column + 1];
		even +=  1 * g_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += g_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
	//	even >>= descale_shift;

		// Save the value for use in the fast loop
		g_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * g_lowpass_ptr[column + 0];
		odd += 4 * g_lowpass_ptr[column + 1];
		odd -= 1 * g_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= g_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
	//	odd >>= descale_shift;

		// Save the value for use in the fast loop
		g_odd_value = odd;


		// Process the first two u chroma output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * b_lowpass_ptr[column + 0];
		even -=  4 * b_lowpass_ptr[column + 1];
		even +=  1 * b_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += b_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
	//	even >>= descale_shift;

		// Save the value for use in the fast loop
		b_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * b_lowpass_ptr[column + 0];
		odd += 4 * b_lowpass_ptr[column + 1];
		odd -= 1 * b_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= b_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
	//	odd >>= descale_shift;

		// Save the value for use in the fast loop
		b_odd_value = odd;


		// Process the first two v chroma output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * r_lowpass_ptr[column + 0];
		even -=  4 * r_lowpass_ptr[column + 1];
		even +=  1 * r_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += r_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
	//	even >>= descale_shift;

		// Save the value for use in the fast loop
		r_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * r_lowpass_ptr[column + 0];
		odd += 4 * r_lowpass_ptr[column + 1];
		odd -= 1 * r_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= r_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
		//odd >>= descale_shift;

		// Save the value for use in the fast loop
		r_odd_value = odd;


		if(num_channels == 4)
		{
			// Process the first two v chroma output points with special filters for the left border
			even = 0;
			odd = 0;

			// Apply the even reconstruction filter to the lowpass band
			even += 11 * a_lowpass_ptr[column + 0];
			even -=  4 * a_lowpass_ptr[column + 1];
			even +=  1 * a_lowpass_ptr[column + 2];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);

			// Add the highpass correction
			even += a_highpass_ptr[column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
			//even >>= descale_shift;

			// Save the value for use in the fast loop
			a_even_value = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd += 5 * a_lowpass_ptr[column + 0];
			odd += 4 * a_lowpass_ptr[column + 1];
			odd -= 1 * a_lowpass_ptr[column + 2];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);

			// Subtract the highpass correction
			odd -= a_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
		//	odd >>= descale_shift;

			// Save the value for use in the fast l}oop
			a_odd_value = odd;
		}


		// Process the rest of the columns up to the last column in the row
		for (; column < last_column; column ++)
		{
			int re,ge,be,ae;
			int ro,go,bo,ao;

			/***** First pair of luma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += g_lowpass_ptr[column - 1];
			even -= g_lowpass_ptr[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += g_lowpass_ptr[column + 0];

			// Add the highpass correction
			even += g_highpass_ptr[column];
			even = DivideByShift(even, 1);

			ge = even;


			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= g_lowpass_ptr[column - 1];
			odd += g_lowpass_ptr[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += g_lowpass_ptr[column + 0];

			// Subtract the highpass correction
			odd -= g_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			go = odd;


			/***** Pair of u chroma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += b_lowpass_ptr[column - 1];
			even -= b_lowpass_ptr[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += b_lowpass_ptr[column + 0];

			// Add the highpass correction
			even += b_highpass_ptr[column];
			even = DivideByShift(even, 1);

			be = even;


			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= b_lowpass_ptr[column - 1];
			odd += b_lowpass_ptr[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += b_lowpass_ptr[column + 0];

			// Subtract the highpass correction
			odd -= b_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			bo = odd;



			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += r_lowpass_ptr[column - 1];
			even -= r_lowpass_ptr[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += r_lowpass_ptr[column + 0];

			// Add the highpass correction
			even += r_highpass_ptr[column];
			even = DivideByShift(even, 1);

			re = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= r_lowpass_ptr[column - 1];
			odd += r_lowpass_ptr[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += r_lowpass_ptr[column + 0];

			// Subtract the highpass correction
			odd -= r_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			ro = odd;

//TODO -- alpha companding
			if(num_channels == 4)
			{
				// Apply the even reconstruction filter to the lowpass band
				even = 0;
				even += a_lowpass_ptr[column - 1];
				even -= a_lowpass_ptr[column + 1];
				even += 4; //DAN20050921
				even >>= 3;
				even += a_lowpass_ptr[column + 0];

				// Add the highpass correction
				even += a_highpass_ptr[column];
				even = DivideByShift(even, 1);

				ae = even;

				// Apply the odd reconstruction filter to the lowpass band
				odd = 0;
				odd -= a_lowpass_ptr[column - 1];
				odd += a_lowpass_ptr[column + 1];
				odd += 4; //DAN20050921
				odd >>= 3;
				odd += a_lowpass_ptr[column + 0];

				// Subtract the highpass correction
				odd -= a_highpass_ptr[column];
				odd = DivideByShift(odd, 1);

				ao = odd;

				// Remove the alpha encoding curve.
				//ae -= 16<<4;
				//ae <<= 8;
				//ae += 111;
				//ae /= 223;
				//12-bit SSE calibrated code
				//a2_output_epi16 = _mm_subs_epu16(a2_output_epi16, _mm_set1_epi16(alphacompandDCoffset)); //12-bit  -16
				//a2_output_epi16 = _mm_slli_epi16(a2_output_epi16, 3);  //15-bit
				//a2_output_epi16 = _mm_mulhi_epi16(a2_output_epi16, _mm_set1_epi16(alphacompandGain));
				ae -= alphacompandDCoffset;
				ae <<= 3; //15-bit
				ae *= alphacompandGain;
				ae >>= 16; //12-bit
				if (ae < 0) ae = 0; else if (ae > 4095) ae = 4095;



				//ao -= 16<<4;
				//ao <<= 8;
				//ao += 111;
				//ao /= 223;
				//12-bit SSE calibrated code
				//a2_output_epi16 = _mm_subs_epu16(a2_output_epi16, _mm_set1_epi16(alphacompandDCoffset)); //12-bit  -16
				//a2_output_epi16 = _mm_slli_epi16(a2_output_epi16, 3);  //15-bit
				//a2_output_epi16 = _mm_mulhi_epi16(a2_output_epi16, _mm_set1_epi16(alphacompandGain));
				ao -= alphacompandDCoffset;
				ao <<= 3; //15-bit
				ao *= alphacompandGain;
				ao >>= 16; //12-bit
				if (ao < 0) ao = 0; else if (ao > 4095) ao = 4095;

				
				*(colptr++) = SATURATE_16U(ae<<4);
				*(colptr++) = SATURATE_16U(re<<4);
				*(colptr++) = SATURATE_16U(ge<<4);
				*(colptr++) = SATURATE_16U(be<<4);
				*(colptr++) = SATURATE_16U(ao<<4);
				*(colptr++) = SATURATE_16U(ro<<4);
				*(colptr++) = SATURATE_16U(go<<4);
				*(colptr++) = SATURATE_16U(bo<<4);
			}
			else
			{
				*(colptr++) = 0xfff0; //a
				*(colptr++) = SATURATE_16U(re<<4);
				*(colptr++) = SATURATE_16U(ge<<4);
				*(colptr++) = SATURATE_16U(be<<4);
				*(colptr++) = 0xfff0; //a
				*(colptr++) = SATURATE_16U(ro<<4);
				*(colptr++) = SATURATE_16U(go<<4);
				*(colptr++) = SATURATE_16U(bo<<4);
			}
		}


		assert(column == last_column);


		//right hand border processing
		column = last_column - 1;
		colptr -= 8; // two B64A pixels

		// Process the last luma output points with special filters for the right border

		//Green
		even = 0;
		odd = 0;
		// Apply the even border filter to the lowpass band
		even += 5 * g_lowpass_ptr[column + 0];
		even += 4 * g_lowpass_ptr[column - 1];
		even -= 1 * g_lowpass_ptr[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += g_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Save the luma result for later output in the correct order
		g_even_value = even;

		// Apply the odd border filter to the lowpass band
		odd += 11 * g_lowpass_ptr[column + 0];
		odd -=  4 * g_lowpass_ptr[column - 1];
		odd +=  1 * g_lowpass_ptr[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= g_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Save the luma result for later output in the correct order
		g_odd_value = odd;



		//Red
		even = 0;
		odd = 0;
		// Apply the even border filter to the lowpass band
		even += 5 * r_lowpass_ptr[column + 0];
		even += 4 * r_lowpass_ptr[column - 1];
		even -= 1 * r_lowpass_ptr[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += r_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Save the luma result for later output in the correct order
		r_even_value = even;

		// Apply the odd border filter to the lowpass band
		odd += 11 * r_lowpass_ptr[column + 0];
		odd -=  4 * r_lowpass_ptr[column - 1];
		odd +=  1 * r_lowpass_ptr[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= r_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Save the luma result for later output in the correct order
		r_odd_value = odd;




		//Blue
		even = 0;
		odd = 0;
		// Apply the even border filter to the lowpass band
		even += 5 * b_lowpass_ptr[column + 0];
		even += 4 * b_lowpass_ptr[column - 1];
		even -= 1 * b_lowpass_ptr[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += b_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Save the luma result for later output in the correct order
		b_even_value = even;

		// Apply the odd border filter to the lowpass band
		odd += 11 * b_lowpass_ptr[column + 0];
		odd -=  4 * b_lowpass_ptr[column - 1];
		odd +=  1 * b_lowpass_ptr[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= b_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Save the luma result for later output in the correct order
		b_odd_value = odd;


		//Alpha
		if(num_channels == 4)
		{
			even = 0;
			odd = 0;
			// Apply the even border filter to the lowpass band
			even += 5 * a_lowpass_ptr[column + 0];
			even += 4 * a_lowpass_ptr[column - 1];
			even -= 1 * a_lowpass_ptr[column - 2];
			even += ROUNDING(even,8);
			even = DivideByShift(even, 3);

			// Add the highpass correction
			even += a_highpass_ptr[column];
			even = DivideByShift(even, 1);

			// Save the luma result for later output in the correct order
			a_even_value = even;

			// Apply the odd border filter to the lowpass band
			odd += 11 * a_lowpass_ptr[column + 0];
			odd -=  4 * a_lowpass_ptr[column - 1];
			odd +=  1 * a_lowpass_ptr[column - 2];
			odd += ROUNDING(odd,8);
			odd = DivideByShift(odd, 3);

			// Subtract the highpass correction
			odd -= a_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			// Save the luma result for later output in the correct order
			a_odd_value = odd;

			// Remove the alpha encoding curve.
			//a_even_value -= 16<<4;
			//a_even_value <<= 8;
			//a_even_value += 111;
			//a_even_value /= 223;
			//12-bit SSE calibrated code
			//a2_output_epi16 = _mm_subs_epu16(a2_output_epi16, _mm_set1_epi16(alphacompandDCoffset)); //12-bit  -16
			//a2_output_epi16 = _mm_slli_epi16(a2_output_epi16, 3);  //15-bit
			//a2_output_epi16 = _mm_mulhi_epi16(a2_output_epi16, _mm_set1_epi16(alphacompandGain));
			a_even_value -= alphacompandDCoffset;
			a_even_value <<= 3; //15-bit
			a_even_value *= alphacompandGain;
			a_even_value >>= 16; //12-bit
			if (a_even_value < 0) a_even_value = 0; else if (a_even_value > 4095) a_even_value = 4095;

			//a_odd_value -= 16<<4;
			//a_odd_value <<= 8;
			//a_odd_value += 111;
			//a_odd_value /= 223;
			//12-bit SSE calibrated code
			//a2_output_epi16 = _mm_subs_epu16(a2_output_epi16, _mm_set1_epi16(alphacompandDCoffset)); //12-bit  -16
			//a2_output_epi16 = _mm_slli_epi16(a2_output_epi16, 3);  //15-bit
			//a2_output_epi16 = _mm_mulhi_epi16(a2_output_epi16, _mm_set1_epi16(alphacompandGain));
			a_odd_value -= alphacompandDCoffset;
			a_odd_value <<= 3; //15-bit
			a_odd_value *= alphacompandGain;
			a_odd_value >>= 16; //12-bit
			if (a_odd_value < 0) a_odd_value = 0; else if (a_odd_value > 4095) a_odd_value = 4095;


			*colptr = SATURATE_16U(a_even_value<<4);
			*(colptr+4) = SATURATE_16U(a_odd_value<<4);
		}


		colptr++; //a
		*(colptr++) = SATURATE_16U(r_even_value<<4);
		*(colptr++) = SATURATE_16U(g_even_value<<4);
		*(colptr++) = SATURATE_16U(b_even_value<<4);
		colptr++; //a
		*(colptr++) = SATURATE_16U(r_odd_value<<4);
		*(colptr++) = SATURATE_16U(g_odd_value<<4);
		*(colptr++) = SATURATE_16U(b_odd_value<<4);


		// Should have exited the loop at the column for right border processing
	//	assert(column == last_column);
		// Advance to the next row of coefficients in each channel
		g_lowpass_ptr += lowpass_pitch[0];
		b_lowpass_ptr += lowpass_pitch[1];
		r_lowpass_ptr += lowpass_pitch[2];
		g_highpass_ptr += highpass_pitch[0];
		b_highpass_ptr += highpass_pitch[1];
		r_highpass_ptr += highpass_pitch[2];

		if(num_channels == 4)
		{
			a_lowpass_ptr += lowpass_pitch[3];
			a_highpass_ptr += highpass_pitch[3];
		}

		// Advance the output pointer to the next row
		output += output_pitch;
	}
}

void InvertHorizontalStrip16sRGB2B64A(HorizontalFilterParams)
{
	g_cfhd_simd.invert_horizontal_strip16s_rgb2_b64_a(decoder, thread_index, lowpass_band, lowpass_pitch, highpass_band, highpass_pitch, output_image, output_pitch, roi, precision, format);
}

// Used in RT RG30 playback
// Apply the inverse horizontal transform to reconstruct a strip of rows into packed RG30 pixels
void InvertHorizontalStrip16sRGB2RG30_scalar(HorizontalFilterParams)
{
	int num_channels = CODEC_NUM_CHANNELS;
	int height = roi.height;
	int width = roi.width;

	// Note that the u and v chroma values are swapped
	PIXEL *gg_lowpass_ptr = lowpass_band[0];
	PIXEL *rg_lowpass_ptr = lowpass_band[1];
	PIXEL *bg_lowpass_ptr = lowpass_band[2];
	PIXEL *gg_highpass_ptr = highpass_band[0];
	PIXEL *rg_highpass_ptr = highpass_band[1];
	PIXEL *bg_highpass_ptr = highpass_band[2];

	uint8_t *output = output_image;

	// Process 8 luma coefficients per loop iteration
	const int column_step = 8;

	// Need to process two luma coefficients up to the last column to allow for chroma output
	const int last_column = width;
	int post_column = last_column - (last_column % column_step);

	// Need at least four luma values of border processing up to the last column
	//const int post_border = 2;

	int channel;
	int row;

	// Compute the amount of scaling required to reduce the output precision
	//int descale_shift = (precision - 8);

	int shift = 8;

	float scale;

	scale = 4.0;

	shift-=2;

	format = format & 0xffff;// mask off color_space

	// Convert the pitch to units of pixels
	for (channel = 0; channel < num_channels; channel++)
	{
		lowpass_pitch[channel] /= sizeof(PIXEL);
		highpass_pitch[channel] /= sizeof(PIXEL);
	}

	output_pitch /= sizeof(uint8_t);

	// Adjust the end of the fast loop if necessary for border processing
	//if (post_column > (last_column - post_border))  // DAN08112004 - ignore end row calc -- use SSE to edge.
	//	post_column -= column_step;

	// Check that there is enough margin to accommodate border processing
//	assert(post_column <= (last_column - post_border));

	// Process each row of the strip
	for (row = 0; row < height; row++)
	{
		//PIXEL16U *colptr = (PIXEL16U *)&output[0];
		uint32_t *RG30ptr = (uint32_t *)&output[0];

		int32_t gg_even_value;
		int32_t bg_even_value;
		int32_t rg_even_value;
		int32_t gg_odd_value;
		int32_t bg_odd_value;
		int32_t rg_odd_value;


		// Start processing at the beginning of the row
		int column = 0;

		// Process the first two luma output points with special filters for the left border
		int32_t even = 0;
		int32_t odd = 0;


		// Apply the even reconstruction filter to the lowpass band
		even += 11 * gg_lowpass_ptr[column + 0];
		even -=  4 * gg_lowpass_ptr[column + 1];
		even +=  1 * gg_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += gg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
	//	even >>= descale_shift;

		// Save the value for use in the fast loop
		gg_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * gg_lowpass_ptr[column + 0];
		odd += 4 * gg_lowpass_ptr[column + 1];
		odd -= 1 * gg_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= gg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
	//	odd >>= descale_shift;

		// Save the value for use in the fast loop
		gg_odd_value = odd;


		// Process the first two u chroma output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * bg_lowpass_ptr[column + 0];
		even -=  4 * bg_lowpass_ptr[column + 1];
		even +=  1 * bg_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += bg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
	//	even >>= descale_shift;

		// Save the value for use in the fast loop
		bg_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * bg_lowpass_ptr[column + 0];
		odd += 4 * bg_lowpass_ptr[column + 1];
		odd -= 1 * bg_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= bg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
	//	odd >>= descale_shift;

		// Save the value for use in the fast loop
		bg_odd_value = odd;


		// Process the first two v chroma output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * rg_lowpass_ptr[column + 0];
		even -=  4 * rg_lowpass_ptr[column + 1];
		even +=  1 * rg_lowpass_ptr[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += rg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Reduce the precision to eight bits
	//	even >>= descale_shift;

		// Save the value for use in the fast loop
		rg_even_value = even;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * rg_lowpass_ptr[column + 0];
		odd += 4 * rg_lowpass_ptr[column + 1];
		odd -= 1 * rg_lowpass_ptr[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= rg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Reduce the precision to eight bits
	//	odd >>= descale_shift;

		// Save the value for use in the fast loop
		rg_odd_value = odd;


		// Process the rest of the columns up to the last column in the row
		for (; column < last_column; column ++)
		{
			int re,ge,be;
			int ro,go,bo;

			/***** First pair of luma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += gg_lowpass_ptr[column - 1];
			even -= gg_lowpass_ptr[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += gg_lowpass_ptr[column + 0];

			// Add the highpass correction
			even += gg_highpass_ptr[column];
			even = DivideByShift(even, 1);

			ge = even;


			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= gg_lowpass_ptr[column - 1];
			odd += gg_lowpass_ptr[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += gg_lowpass_ptr[column + 0];

			// Subtract the highpass correction
			odd -= gg_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			go = odd;


			/***** Pair of u chroma output values *****/

			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += bg_lowpass_ptr[column - 1];
			even -= bg_lowpass_ptr[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += bg_lowpass_ptr[column + 0];

			// Add the highpass correction
			even += bg_highpass_ptr[column];
			even = DivideByShift(even, 1);

			be = even;


			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= bg_lowpass_ptr[column - 1];
			odd += bg_lowpass_ptr[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += bg_lowpass_ptr[column + 0];

			// Subtract the highpass correction
			odd -= bg_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			bo = odd;



			// Apply the even reconstruction filter to the lowpass band
			even = 0;
			even += rg_lowpass_ptr[column - 1];
			even -= rg_lowpass_ptr[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += rg_lowpass_ptr[column + 0];

			// Add the highpass correction
			even += rg_highpass_ptr[column];
			even = DivideByShift(even, 1);

			re = even;

			// Apply the odd reconstruction filter to the lowpass band
			odd = 0;
			odd -= rg_lowpass_ptr[column - 1];
			odd += rg_lowpass_ptr[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += rg_lowpass_ptr[column + 0];

			// Subtract the highpass correction
			odd -= rg_highpass_ptr[column];
			odd = DivideByShift(odd, 1);

			ro = odd;

			re >>= 2;
			ge >>= 2;
			be >>= 2;
			ro >>= 2;
			go >>= 2;
			bo >>= 2;

			if(re < 0) re = 0; if(re > 1023) re = 1023;
			if(ge < 0) ge = 0; if(ge > 1023) ge = 1023;
			if(be < 0) be = 0; if(be > 1023) be = 1023;
			if(ro < 0) ro = 0; if(ro > 1023) ro = 1023;
			if(go < 0) go = 0; if(go > 1023) go = 1023;
			if(bo < 0) bo = 0; if(bo > 1023) bo = 1023;

			switch(format)
			{
			case DECODED_FORMAT_RG30:
			case DECODED_FORMAT_AB10:
				*(RG30ptr++) = (be<<20)+(ge<<10)+re;
				*(RG30ptr++) = (bo<<20)+(go<<10)+ro;
				break;
			case DECODED_FORMAT_AR10:
				*(RG30ptr++) = (re<<20)+(ge<<10)+be;
				*(RG30ptr++) = (ro<<20)+(go<<10)+bo;
				break;
			case DECODED_FORMAT_R210:
				*(RG30ptr++) = SwapInt32((re<<20)+(ge<<10)+(be));
				*(RG30ptr++) = SwapInt32((ro<<20)+(go<<10)+(bo));
				break;
			case DECODED_FORMAT_DPX0:
				*(RG30ptr++) = SwapInt32((re<<22)+(ge<<12)+(be<<2));
				*(RG30ptr++) = SwapInt32((ro<<22)+(go<<12)+(bo<<2));
				break;
			}
		}



		assert(column == last_column);


		//right hand border processing
		column = last_column - 1;
		RG30ptr -= 2; // two pixels

		// Process the last luma output points with special filters for the right border

		//Green
		even = 0;
		odd = 0;
		// Apply the even border filter to the lowpass band
		even += 5 * gg_lowpass_ptr[column + 0];
		even += 4 * gg_lowpass_ptr[column - 1];
		even -= 1 * gg_lowpass_ptr[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += gg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Save the luma result for later output in the correct order
		gg_even_value = even;

		// Apply the odd border filter to the lowpass band
		odd += 11 * gg_lowpass_ptr[column + 0];
		odd -=  4 * gg_lowpass_ptr[column - 1];
		odd +=  1 * gg_lowpass_ptr[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= gg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Save the luma result for later output in the correct order
		gg_odd_value = odd;



		//Red
		even = 0;
		odd = 0;
		// Apply the even border filter to the lowpass band
		even += 5 * rg_lowpass_ptr[column + 0];
		even += 4 * rg_lowpass_ptr[column - 1];
		even -= 1 * rg_lowpass_ptr[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += rg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Save the luma result for later output in the correct order
		rg_even_value = even;

		// Apply the odd border filter to the lowpass band
		odd += 11 * rg_lowpass_ptr[column + 0];
		odd -=  4 * rg_lowpass_ptr[column - 1];
		odd +=  1 * rg_lowpass_ptr[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= rg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Save the luma result for later output in the correct order
		rg_odd_value = odd;




		//Blue
		even = 0;
		odd = 0;
		// Apply the even border filter to the lowpass band
		even += 5 * bg_lowpass_ptr[column + 0];
		even += 4 * bg_lowpass_ptr[column - 1];
		even -= 1 * bg_lowpass_ptr[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += bg_highpass_ptr[column];
		even = DivideByShift(even, 1);

		// Save the luma result for later output in the correct order
		bg_even_value = even;

		// Apply the odd border filter to the lowpass band
		odd += 11 * bg_lowpass_ptr[column + 0];
		odd -=  4 * bg_lowpass_ptr[column - 1];
		odd +=  1 * bg_lowpass_ptr[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= bg_highpass_ptr[column];
		odd = DivideByShift(odd, 1);

		// Save the luma result for later output in the correct order
		bg_odd_value = odd;

		rg_even_value >>= 2;
		gg_even_value >>= 2;
		bg_even_value >>= 2;
		rg_odd_value >>= 2;
		gg_odd_value >>= 2;
		bg_odd_value >>= 2;

		if(rg_even_value < 0) rg_even_value = 0; if(rg_even_value > 1023) rg_even_value = 1023;
		if(gg_even_value < 0) gg_even_value = 0; if(gg_even_value > 1023) gg_even_value = 1023;
		if(bg_even_value < 0) bg_even_value = 0; if(bg_even_value > 1023) bg_even_value = 1023;
		if(rg_odd_value < 0) rg_odd_value = 0; if(rg_odd_value > 1023) rg_odd_value = 1023;
		if(gg_odd_value < 0) gg_odd_value = 0; if(gg_odd_value > 1023) gg_odd_value = 1023;
		if(bg_odd_value < 0) bg_odd_value = 0; if(bg_odd_value > 1023) bg_odd_value = 1023;

		switch(format)
		{
		case DECODED_FORMAT_RG30:
		case DECODED_FORMAT_AB10:
			*(RG30ptr++) = (bg_even_value<<20)+(gg_even_value<<10)+rg_even_value;
			*(RG30ptr++) = (bg_odd_value<<20)+(gg_odd_value<<10)+rg_odd_value;
			break;
		case DECODED_FORMAT_AR10:
			*(RG30ptr++) = (rg_even_value<<20)+(gg_even_value<<10)+bg_even_value;
			*(RG30ptr++) = (rg_odd_value<<20)+(gg_odd_value<<10)+bg_odd_value;
			break;
		case DECODED_FORMAT_R210:
			*(RG30ptr++) = SwapInt32((rg_even_value<<20)+(gg_even_value<<10)+(bg_even_value));
			*(RG30ptr++) = SwapInt32((rg_odd_value<<20)+(gg_odd_value<<10)+(bg_odd_value));
			break;
		case DECODED_FORMAT_DPX0:
			*(RG30ptr++) = SwapInt32((rg_even_value<<22)+(gg_even_value<<12)+(bg_even_value<<2));
			*(RG30ptr++) = SwapInt32((rg_odd_value<<22)+(gg_odd_value<<12)+(bg_odd_value<<2));
			break;
		}


		// Should have exited the loop at the column for right border processing
	//	assert(column == last_column);
		// Advance to the next row of coefficients in each channel
		gg_lowpass_ptr += lowpass_pitch[0];
		bg_lowpass_ptr += lowpass_pitch[1];
		rg_lowpass_ptr += lowpass_pitch[2];
		gg_highpass_ptr += highpass_pitch[0];
		bg_highpass_ptr += highpass_pitch[1];
		rg_highpass_ptr += highpass_pitch[2];

		// Advance the output pointer to the next row
		output += output_pitch;
	}
}

void InvertHorizontalStrip16sRGB2RG30(HorizontalFilterParams)
{
	g_cfhd_simd.invert_horizontal_strip16s_rgb2_rg30(decoder, thread_index, lowpass_band, lowpass_pitch, highpass_band, highpass_pitch, output_image, output_pitch, roi, precision, format);
}



#if 0

// Apply the inverse horizontal transform to reconstruct a strip of rows (old version using MMX)
void InvertHorizontalStrip16sToRow16u(PIXEL *lowpass_band, int lowpass_pitch,
									  PIXEL *highpass_band, int highpass_pitch,
									  PIXEL16U *output, int output_pitch,
									  ROI roi, int precision)
{
	int height = roi.height;
	int width = roi.width;
	PIXEL *lowpass = lowpass_band;
	PIXEL *highpass = highpass_band;
	const int column_step = 4;
	const int last_column = width - 1;
	int post_column = last_column - (last_column % column_step);
	int row;

	// Calculate the shift required to output 16-bit pixels
	int scale_shift = (16 - precision);
//	int protection = 0x7fff - 2047;
	int protection = 0x7fff - (2<<precision) + 1;


	// Convert the pitch to units of pixels
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL16U);

	// Adjust the end of the fast loop if necessary
	if (post_column == last_column)
		post_column -= column_step;

	// Process each row of the strip
	for (row = 0; row < height; row++)
	{
		__m64 low1_pi16;	// Lowpass coefficients
		__m64 low2_pi16;
		__m64 high1_pi16;	// Highpass coefficients
		__m64 high2_pi16;

		__m64 overflowprotect_pi16 = _mm_set1_pi16(protection);

		PIXEL16U *colptr;

		int32_t even;
		int32_t odd;

		// The fast loop computes output points starting at the third column
		__m64 *outptr = (__m64 *)&output[2];

		// Start processing at the beginning of the row
		int column = 0;

		// Process the first two output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowpass[column + 0];
		even -=  4 * lowpass[column + 1];
		even +=  1 * lowpass[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highpass[column];
		even = DivideByShift(even, 1);

		// Scale the result to the full 16-bit range
		even <<= scale_shift;

		// Place the even result in the even column
		//even >>= _INVERSE_TEMPORAL_PRESCALE;
		output[0] = SATURATE_16U(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowpass[column + 0];
		odd += 4 * lowpass[column + 1];
		odd -= 1 * lowpass[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highpass[column];
		odd = DivideByShift(odd, 1);

		// Scale the result to the full 16-bit range
		odd <<= scale_shift;

		// Place the odd result in the odd column
		//odd >>= _INVERSE_TEMPORAL_PRESCALE;
		output[1] = SATURATE_16U(odd);

		// Preload the first four lowpass coefficients
		low1_pi16 = *((__m64 *)&lowpass[column]);

		// Preload the first four highpass coefficients
		high1_pi16 = *((__m64 *)&highpass[column]);

		// The reconstruction filters use pixels starting at the first column
		for (; column < post_column; column += column_step)
		{
			__m64 even_pi16;	// Result of convolution with even filter
			__m64 odd_pi16;		// Result of convolution with odd filter
			__m64 temp_pi16;
			__m64 out1_pi16;	// Reconstructed data - first set of four
			__m64 out2_pi16;	// Reconstructed data - second set of four
			__m64 mask_pi16;
			__m64 lsb_pi16;
			__m64 sign_pi16;
			__m64 high_pi16;
			__m64 half_pi16 = _mm_set1_pi16(4); //DAN031604 4 to 6

			// Right shift to reduce the output pixel size to one byte
			//__m64 scale_si64 = _mm_cvtsi32_si64(scale_shift);

			// Preload the next four lowpass coefficients
			low2_pi16 = *((__m64 *)&lowpass[column+4]);

#define COLUMN_0		_MM_SHUFFLE(0, 3, 2, 1)
#define COLUMN_PLUS_1	_MM_SHUFFLE(1, 0, 3, 2)

			/***** Compute the first two even and two odd output points *****/

			// Apply the even reconstruction filter to the lowpass band
		/*	even_pi16 = low1_pi16;  //- 1
			temp_pi16 = _mm_slli_pi16(low1_pi16, 3);  // temp = low[0]<<3
			temp_pi16 = _mm_shuffle_pi16(temp_pi16, _MM_SHUFFLE(0, 3, 2, 1)); // + 0
			even_pi16 = _mm_adds_pi16(even_pi16, temp_pi16);
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, _MM_SHUFFLE(1, 0, 3, 2)); // + 1
			even_pi16 = _mm_subs_pi16(even_pi16, temp_pi16);

			#if 1
			// Apply the rounding adjustment
			even_pi16 = _mm_adds_pi16(even_pi16, _mm_set1_pi16(4));
			#endif
			// Divide by eight
			even_pi16 = _mm_srai_pi16(even_pi16, 3);
	*/
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, COLUMN_PLUS_1); 			// [col+1]
			even_pi16 = _mm_subs_pi16(low1_pi16, temp_pi16);  					// [col-1] - [col+1]
			even_pi16 = _mm_adds_pi16(even_pi16, half_pi16);  					// [col-1] - [col+1] + 4
			even_pi16 = _mm_srai_pi16(even_pi16, 3);		  					// ([col-1] - [col+1] + 4) >> 3
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, COLUMN_0); 	//
			even_pi16 = _mm_adds_pi16(even_pi16, temp_pi16); 					// (([col-1] - [col+1] + 4) >> 3) + [col+0]

			// Shift the highpass correction by one column
			high1_pi16 = _mm_srli_si64(high1_pi16, 16);

			// Prescale for 8bit output - DAN 4/5/02
			high_pi16 = high1_pi16;

			// Add the highpass correction
			even_pi16 = _mm_adds_pi16(even_pi16, high_pi16);
			even_pi16 = _mm_adds_pi16(even_pi16, overflowprotect_pi16);
			even_pi16 = _mm_subs_pu16(even_pi16, overflowprotect_pi16);
			even_pi16 = _mm_srai_pi16(even_pi16, 1);

			// Apply the odd reconstruction filter to the lowpass band
	/*		odd_pi16 = _mm_slli_pi16(low1_pi16, 3);
			odd_pi16 = _mm_shuffle_pi16(odd_pi16, _MM_SHUFFLE(0, 3, 2, 1));
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, _MM_SHUFFLE(1, 0, 3, 2));
			odd_pi16 = _mm_adds_pi16(odd_pi16, temp_pi16);
			odd_pi16 = _mm_subs_pi16(odd_pi16, low1_pi16);

			#if 1
			// Apply the rounding adjustment
			odd_pi16 = _mm_adds_pi16(odd_pi16, _mm_set1_pi16(4));
			#endif
			// Divide by eight
			odd_pi16 = _mm_srai_pi16(odd_pi16, 3);
	*/

			temp_pi16 = _mm_shuffle_pi16(low1_pi16, COLUMN_PLUS_1); 			// [col+1]
			odd_pi16 = _mm_subs_pi16(temp_pi16, low1_pi16);  					// [col+1] - [col-1]
			odd_pi16 = _mm_adds_pi16(odd_pi16, half_pi16);  					// [col+1] - [col-1] + 4
			odd_pi16 = _mm_srai_pi16(odd_pi16, 3);		  						// ([col+1] - [col-1] + 4) >> 3
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, COLUMN_0); 	//
			odd_pi16 = _mm_adds_pi16(odd_pi16, temp_pi16); 						// (([col+1] - [col-1] + 4) >> 3) + [col+0]

			// Subtract the highpass correction
			odd_pi16 = _mm_subs_pi16(odd_pi16, high_pi16);
			odd_pi16 = _mm_adds_pi16(odd_pi16, overflowprotect_pi16);
			odd_pi16 = _mm_subs_pu16(odd_pi16, overflowprotect_pi16);
			odd_pi16 = _mm_srai_pi16(odd_pi16, 1);

			// Interleave the even and odd results
			out1_pi16 = _mm_unpacklo_pi16(even_pi16, odd_pi16);
			//out_pi16 = _mm_max_pi16(out_pi16, _mm_setzero_si64());

			// Scale the result to the full 16-bit range
			out1_pi16 = _mm_slli_pi16(out1_pi16, scale_shift);

			// Store the first four results
			*(outptr++) = out1_pi16;


			/***** Compute the second two even and two odd output points *****/

			// Preload the highpass correction
			high2_pi16 = *((__m64 *)&highpass[column+4]);

			// Shift in the new pixels for the next stage of the loop
			low1_pi16 = _mm_srli_si64(low1_pi16, 32);
			temp_pi16 = _mm_slli_si64(low2_pi16, 32);
			low1_pi16 = _mm_or_si64(low1_pi16, temp_pi16);

			// Apply the even reconstruction filter to the lowpass band
	/*		even_pi16 = low1_pi16;
			temp_pi16 = _mm_slli_pi16(low1_pi16, 3);
			temp_pi16 = _mm_shuffle_pi16(temp_pi16, _MM_SHUFFLE(0, 3, 2, 1));
			even_pi16 = _mm_adds_pi16(even_pi16, temp_pi16);
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, _MM_SHUFFLE(1, 0, 3, 2));
			even_pi16 = _mm_subs_pi16(even_pi16, temp_pi16);

			#if 1
			// Apply the rounding adjustment
			even_pi16 = _mm_adds_pi16(even_pi16, _mm_set1_pi16(4));
			#endif
			// Divide by eight
			even_pi16 = _mm_srai_pi16(even_pi16, 3);
	*/
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, COLUMN_PLUS_1); 			// [col+1]
			even_pi16 = _mm_subs_pi16(low1_pi16, temp_pi16);  					// [col-1] - [col+1]
			even_pi16 = _mm_adds_pi16(even_pi16, half_pi16);  					// [col-1] - [col+1] + 4
			even_pi16 = _mm_srai_pi16(even_pi16, 3);		  					// ([col-1] - [col+1] + 4) >> 3
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, COLUMN_0); 	//
			even_pi16 = _mm_adds_pi16(even_pi16, temp_pi16); 					// (([col-1] - [col+1] + 4) >> 3) + [col+0]


			// Shift in the next two highpass coefficients
			high1_pi16 = _mm_srli_si64(high1_pi16, 2*16);
			high1_pi16 = _mm_or_si64(high1_pi16, _mm_slli_si64(high2_pi16, 16));

			// Prescale for 8bit output - DAN 4/5/02
			high_pi16 = high1_pi16;

			// Add the highpass correction
			even_pi16 = _mm_adds_pi16(even_pi16, high_pi16);
			even_pi16 = _mm_adds_pi16(even_pi16, overflowprotect_pi16);
			even_pi16 = _mm_subs_pu16(even_pi16, overflowprotect_pi16);
			even_pi16 = _mm_srai_pi16(even_pi16, 1);

			// Apply the odd reconstruction filter to the lowpass band
	/*		odd_pi16 = _mm_slli_pi16(low1_pi16, 3);
			odd_pi16 = _mm_shuffle_pi16(odd_pi16, _MM_SHUFFLE(0, 3, 2, 1));
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, _MM_SHUFFLE(1, 0, 3, 2));
			odd_pi16 = _mm_adds_pi16(odd_pi16, temp_pi16);
			odd_pi16 = _mm_subs_pi16(odd_pi16, low1_pi16);

			#if 1
			// Apply the rounding adjustment
			odd_pi16 = _mm_adds_pi16(odd_pi16, _mm_set1_pi16(4));
			#endif
			// Divide by eight
			odd_pi16 = _mm_srai_pi16(odd_pi16, 3);
	*/
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, COLUMN_PLUS_1); 			// [col+1]
			odd_pi16 = _mm_subs_pi16(temp_pi16, low1_pi16);  					// [col+1] - [col-1]
			odd_pi16 = _mm_adds_pi16(odd_pi16, half_pi16);  					// [col+1] - [col-1] + 4
			odd_pi16 = _mm_srai_pi16(odd_pi16, 3);		  						// ([col+1] - [col-1] + 4) >> 3
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, COLUMN_0); 	//
			odd_pi16 = _mm_adds_pi16(odd_pi16, temp_pi16); 						// (([col+1] - [col-1] + 4) >> 3) + [col+0]

			// Subtract the highpass correction
			odd_pi16 = _mm_subs_pi16(odd_pi16, high_pi16);
			odd_pi16 = _mm_adds_pi16(odd_pi16, overflowprotect_pi16);
			odd_pi16 = _mm_subs_pu16(odd_pi16, overflowprotect_pi16);
			odd_pi16 = _mm_srai_pi16(odd_pi16, 1);

			// Interleave the even and odd results
			out2_pi16 = _mm_unpacklo_pi16(even_pi16, odd_pi16);
			//out_pi16 = _mm_max_pi16(out_pi16, _mm_setzero_si64());

			// Scale the result to the full 16-bit range
			out2_pi16 = _mm_slli_pi16(out2_pi16, scale_shift);

			// Store the second four results
			*(outptr++) = out2_pi16;

			// The second four lowpass coefficients will be the current values
			low1_pi16 = low2_pi16;

			// The second four highpass coefficients will be the current values
			high1_pi16 = high2_pi16;
		}

		// Should have exited the loop with the column equal to the post processing column
		assert(column == post_column);

		// The fast processing loop is one column behind the actual column
		column++;

		// Process the rest of the columns up to the last column in the row
		colptr = (PIXEL16U *)outptr;

		for (; column < last_column; column++)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter

			// Apply the even reconstruction filter to the lowpass band
			even += lowpass[column - 1];
			even -= lowpass[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += lowpass[column + 0];

			// Add the highpass correction
			even += highpass[column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
			even <<= scale_shift;

			// Place the even result in the even column
			//even >>= _INVERSE_TEMPORAL_PRESCALE;
			*(colptr++) = SATURATE_16U(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowpass[column - 1];
			odd += lowpass[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += lowpass[column + 0];

			// Subtract the highpass correction
			odd -= highpass[column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
			odd <<= scale_shift;

			// Place the odd result in the odd column
			//odd >>= _INVERSE_TEMPORAL_PRESCALE;
			*(colptr++) = SATURATE_16U(odd);
		}

		// Should have exited the loop at the column for right border processing
		assert(column == last_column);

		// Process the last two output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowpass[column + 0];
		even += 4 * lowpass[column - 1];
		even -= 1 * lowpass[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highpass[column];
		even = DivideByShift(even, 1);

		// Scale the result to the full 16-bit range
		even <<= scale_shift;

		// Place the even result in the even column
		//even >>= _INVERSE_TEMPORAL_PRESCALE;
		*(colptr++) = SATURATE_16U(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowpass[column + 0];
		odd -=  4 * lowpass[column - 1];
		odd +=  1 * lowpass[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highpass[column];
		odd = DivideByShift(odd, 1);

		// Scale the result to the full 16-bit range
		odd <<= scale_shift;

		// Place the odd result in the odd column
		//odd >>= _INVERSE_TEMPORAL_PRESCALE;
		*(colptr++) = SATURATE_16U(odd);

		// Advance to the next row of coefficients and output values
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
		output += output_pitch;
	}

	//_mm_empty();	// Clear the mmx register state
}


#else

// Apply the inverse horizontal transform to reconstruct a strip of rows (new version using SSE2)
void InvertHorizontalStrip16sToRow16u(PIXEL *lowpass_band, int lowpass_pitch,
									  PIXEL *highpass_band, int highpass_pitch,
									  PIXEL16U *output, int output_pitch,
									  ROI roi, int precision)
{
	int height = roi.height;
	int width = roi.width;
	PIXEL *lowpass = lowpass_band;
	PIXEL *highpass = highpass_band;
	const int last_column = width - 1;

	// The fast loop processes eight columns per iteration
	const int column_step = 8;

	// The fast loop preloads eight columns of coefficients for the next iteration
	const int fast_loop_width = 2 * column_step;

	// Must terminate the fast loop when it reaches the post processing column
	const int fast_loop_column = width - (width % column_step) - fast_loop_width;
	const int post_column = fast_loop_column - (fast_loop_width % column_step);

	// Calculate the shift required to output 16-bit pixels
	int scale_shift = (16 - precision);

	//	int protection = 0x7fff - 2047;
	int protection = 0x7fff - (2 << precision) + 1;

	int row;

	// Convert the pitch to units of pixels
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	// Process each row of the strip
	for (row = 0; row < height; row++)
	{

		PIXEL16U *colptr;

		int32_t even;
		int32_t odd;

		// Start processing at the beginning of the row
		int column = 0;


		// Process the first two output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowpass[column + 0];
		even -=  4 * lowpass[column + 1];
		even +=  1 * lowpass[column + 2];
		even += ROUNDING(even, 8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highpass[column];
		even = DivideByShift(even, 1);

		// Scale the result to the full 16-bit range
		//even <<= scale_shift;

		// Place the even result in the even column
		//even >>= _INVERSE_TEMPORAL_PRESCALE;
		//output[0] = SATURATE_16U(even);
		even <<= scale_shift;
		even = SATURATE_16U(even); //DAN20070813 -- fix for left edge of alpha channels.
		even >>= scale_shift;

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowpass[column + 0];
		odd += 4 * lowpass[column + 1];
		odd -= 1 * lowpass[column + 2];
		odd += ROUNDING(odd, 8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highpass[column];
		odd = DivideByShift(odd, 1);

		// Scale the result to the full 16-bit range
		//odd <<= scale_shift;

		// Place the odd result in the odd column
		//odd >>= _INVERSE_TEMPORAL_PRESCALE;
		//output[1] = SATURATE_16U(odd);
		odd <<= scale_shift;
		odd = SATURATE_16U(odd);//DAN20070813 -- fix for left edge of alpha channels.
		odd >>= scale_shift;

		// Save the even and odd output values for use in the prolog to the fast loop


		colptr = output;
		*(colptr++) = (PIXEL16U)(even << scale_shift);
		*(colptr++) = (PIXEL16U)(odd << scale_shift);
		column = 1;

		// Process the rest of the columns up to the last column in the row
		for (; column < last_column; column++)
		{
			even = 0;
			odd = 0;

			// Apply the even reconstruction filter to the lowpass band
			even += lowpass[column - 1];
			even -= lowpass[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += lowpass[column + 0];

			// Add the highpass correction
			even += highpass[column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
			even <<= scale_shift;

			// Place the even result in the even column
			//even >>= _INVERSE_TEMPORAL_PRESCALE;
			*(colptr++) = SATURATE_16U(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowpass[column - 1];
			odd += lowpass[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += lowpass[column + 0];

			// Subtract the highpass correction
			odd -= highpass[column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
			odd <<= scale_shift;

			// Place the odd result in the odd column
			//odd >>= _INVERSE_TEMPORAL_PRESCALE;
			*(colptr++) = SATURATE_16U(odd);
		}

		// Should have exited the loop at the column for right border processing
		assert(column == last_column);

		// Process the last two output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowpass[column + 0];
		even += 4 * lowpass[column - 1];
		even -= 1 * lowpass[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highpass[column];
		even = DivideByShift(even, 1);

		// Scale the result to the full 16-bit range
		even <<= scale_shift;

		// Place the even result in the even column
		//even >>= _INVERSE_TEMPORAL_PRESCALE;
		*(colptr++) = SATURATE_16U(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowpass[column + 0];
		odd -=  4 * lowpass[column - 1];
		odd +=  1 * lowpass[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highpass[column];
		odd = DivideByShift(odd, 1);

		// Scale the result to the full 16-bit range
		odd <<= scale_shift;

		// Place the odd result in the odd column
		//odd >>= _INVERSE_TEMPORAL_PRESCALE;
		*(colptr++) = SATURATE_16U(odd);

		// Advance to the next row of coefficients and output values
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
		output += output_pitch;
	}
}

#endif



// Apply the inverse horizontal transform to reconstruct a strip of rows (new version using SSE2)
void InvertHorizontalBypassStrip16sToRow16u_scalar(PIXEL *lowpass_band, int lowpass_pitch,
									  PIXEL16U *output, int output_pitch,
									  ROI roi, int precision)
{
	int height = roi.height;
	int width = roi.width<<1;
	PIXEL *lowpass = lowpass_band;

	// Calculate the shift required to output 16-bit pixels
	int scale_shift = (16 - precision)-1;

	//	int protection = 0x7fff - 2047;
	int protection = 0x7fff - (2 << precision) + 1;

	int row;

	// Convert the pitch to units of pixels
	lowpass_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL);

	// Process each row of the strip
	for (row = 0; row < height; row++)
	{	
		PIXEL16U *colptr = output;
		int column = 0;
		for (; column < width; column++)
		{
			int32_t v = (int32_t)lowpass[column] + protection;
			if (v > 32767) v = 32767;
			v -= protection;
			if (v < 0) v = 0;
			colptr[column] = (PIXEL16U)(v << scale_shift);
		}

		// Advance to the next row of coefficients and output values
		lowpass += lowpass_pitch;
		output += output_pitch;
	}
}

void InvertHorizontalBypassStrip16sToRow16u(PIXEL *lowpass_band, int lowpass_pitch, PIXEL16U *output, int output_pitch, ROI roi, int precision)
{
	g_cfhd_simd.invert_horizontal_bypass_strip16s_to_row16u(lowpass_band, lowpass_pitch, output, output_pitch, roi, precision);
}


#if 0
// Apply the inverse horizontal transform to reconstruct a strip of rows
void InvertHorizontalStripRGB444ToB64A(PIXEL *lowpass_band, int lowpass_pitch,
									   PIXEL *highpass_band, int highpass_pitch,
									   PIXEL16U *output, int output_pitch,
									   ROI roi, int precision)
{
	int height = roi.height;
	int width = roi.width;
	PIXEL *lowpass = lowpass_band;
	PIXEL *highpass = highpass_band;
	const int column_step = 4;
	const int last_column = width - 1;
	int post_column = last_column - (last_column % column_step);
	int row;

	// Calculate the shift required to output 16-bit pixels
	int scale_shift = (16 - precision);
//	int protection = 0x7fff - 2047;
	int protection = 0x7fff - (2<<precision) + 1;

	// Convert the pitch to units of pixels
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);
	output_pitch /= sizeof(PIXEL16U);

	// Adjust the end of the fast loop if necessary
	if (post_column == last_column)
		post_column -= column_step;

	// Process each row of the strip
	for (row = 0; row < height; row++)
	{
		__m64 low1_pi16;	// Lowpass coefficients
		__m64 low2_pi16;
		__m64 high1_pi16;	// Highpass coefficients
		__m64 high2_pi16;

		__m64 overflowprotect_pi16 = _mm_set1_pi16(protection);

		PIXEL16U *colptr;

		int32_t even;
		int32_t odd;

		// The fast loop computes output points starting at the third column
		__m64 *outptr = (__m64 *)&output[2];

		// Start processing at the beginning of the row
		int column = 0;

		// Process the first two output points with special filters for the left border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 11 * lowpass[column + 0];
		even -=  4 * lowpass[column + 1];
		even +=  1 * lowpass[column + 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highpass[column];
		even = DivideByShift(even, 1);

		// Scale the result to the full 16-bit range
		even <<= scale_shift;

		// Place the even result in the even column
		//even >>= _INVERSE_TEMPORAL_PRESCALE;
		output[0] = SATURATE_16U(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 5 * lowpass[column + 0];
		odd += 4 * lowpass[column + 1];
		odd -= 1 * lowpass[column + 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highpass[column];
		odd = DivideByShift(odd, 1);

		// Scale the result to the full 16-bit range
		odd <<= scale_shift;

		// Place the odd result in the odd column
		//odd >>= _INVERSE_TEMPORAL_PRESCALE;
		output[1] = SATURATE_16U(odd);

		// Preload the first four lowpass coefficients
		low1_pi16 = *((__m64 *)&lowpass[column]);

		// Preload the first four highpass coefficients
		high1_pi16 = *((__m64 *)&highpass[column]);

		// The reconstruction filters use pixels starting at the first column
		for (; column < post_column; column += column_step)
		{
			__m64 even_pi16;	// Result of convolution with even filter
			__m64 odd_pi16;		// Result of convolution with odd filter
			__m64 temp_pi16;
			__m64 out1_pi16;	// Reconstructed data - first set of four
			__m64 out2_pi16;	// Reconstructed data - second set of four
			__m64 mask_pi16;
			__m64 lsb_pi16;
			__m64 sign_pi16;
			__m64 high_pi16;
			__m64 half_pi16 = _mm_set1_pi16(4); //DAN031604 4 to 6

			// Right shift to reduce the output pixel size to one byte
			//__m64 scale_si64 = _mm_cvtsi32_si64(scale_shift);

			// Preload the next four lowpass coefficients
			low2_pi16 = *((__m64 *)&lowpass[column+4]);

#define COLUMN_0		_MM_SHUFFLE(0, 3, 2, 1)
#define COLUMN_PLUS_1	_MM_SHUFFLE(1, 0, 3, 2)

			/***** Compute the first two even and two odd output points *****/

			// Apply the even reconstruction filter to the lowpass band
		/*	even_pi16 = low1_pi16;  //- 1
			temp_pi16 = _mm_slli_pi16(low1_pi16, 3);  // temp = low[0]<<3
			temp_pi16 = _mm_shuffle_pi16(temp_pi16, _MM_SHUFFLE(0, 3, 2, 1)); // + 0
			even_pi16 = _mm_adds_pi16(even_pi16, temp_pi16);
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, _MM_SHUFFLE(1, 0, 3, 2)); // + 1
			even_pi16 = _mm_subs_pi16(even_pi16, temp_pi16);

			#if 1
			// Apply the rounding adjustment
			even_pi16 = _mm_adds_pi16(even_pi16, _mm_set1_pi16(4));
			#endif
			// Divide by eight
			even_pi16 = _mm_srai_pi16(even_pi16, 3);
	*/
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, COLUMN_PLUS_1); 			// [col+1]
			even_pi16 = _mm_subs_pi16(low1_pi16, temp_pi16);  					// [col-1] - [col+1]
			even_pi16 = _mm_adds_pi16(even_pi16, half_pi16);  					// [col-1] - [col+1] + 4
			even_pi16 = _mm_srai_pi16(even_pi16, 3);		  					// ([col-1] - [col+1] + 4) >> 3
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, COLUMN_0); 	//
			even_pi16 = _mm_adds_pi16(even_pi16, temp_pi16); 					// (([col-1] - [col+1] + 4) >> 3) + [col+0]

			// Shift the highpass correction by one column
			high1_pi16 = _mm_srli_si64(high1_pi16, 16);

			// Prescale for 8bit output - DAN 4/5/02
			high_pi16 = high1_pi16;

			// Add the highpass correction
			even_pi16 = _mm_adds_pi16(even_pi16, high_pi16);
			even_pi16 = _mm_adds_pi16(even_pi16, overflowprotect_pi16);
			even_pi16 = _mm_subs_pu16(even_pi16, overflowprotect_pi16);
			even_pi16 = _mm_srai_pi16(even_pi16, 1);

			// Apply the odd reconstruction filter to the lowpass band
	/*		odd_pi16 = _mm_slli_pi16(low1_pi16, 3);
			odd_pi16 = _mm_shuffle_pi16(odd_pi16, _MM_SHUFFLE(0, 3, 2, 1));
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, _MM_SHUFFLE(1, 0, 3, 2));
			odd_pi16 = _mm_adds_pi16(odd_pi16, temp_pi16);
			odd_pi16 = _mm_subs_pi16(odd_pi16, low1_pi16);

			#if 1
			// Apply the rounding adjustment
			odd_pi16 = _mm_adds_pi16(odd_pi16, _mm_set1_pi16(4));
			#endif
			// Divide by eight
			odd_pi16 = _mm_srai_pi16(odd_pi16, 3);
	*/

			temp_pi16 = _mm_shuffle_pi16(low1_pi16, COLUMN_PLUS_1); 			// [col+1]
			odd_pi16 = _mm_subs_pi16(temp_pi16, low1_pi16);  					// [col+1] - [col-1]
			odd_pi16 = _mm_adds_pi16(odd_pi16, half_pi16);  					// [col+1] - [col-1] + 4
			odd_pi16 = _mm_srai_pi16(odd_pi16, 3);		  						// ([col+1] - [col-1] + 4) >> 3
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, COLUMN_0); 	//
			odd_pi16 = _mm_adds_pi16(odd_pi16, temp_pi16); 						// (([col+1] - [col-1] + 4) >> 3) + [col+0]

			// Subtract the highpass correction
			odd_pi16 = _mm_subs_pi16(odd_pi16, high_pi16);
			odd_pi16 = _mm_adds_pi16(odd_pi16, overflowprotect_pi16);
			odd_pi16 = _mm_subs_pu16(odd_pi16, overflowprotect_pi16);
			odd_pi16 = _mm_srai_pi16(odd_pi16, 1);

			// Interleave the even and odd results
			out1_pi16 = _mm_unpacklo_pi16(even_pi16, odd_pi16);
			//out_pi16 = _mm_max_pi16(out_pi16, _mm_setzero_si64());

			// Scale the result to the full 16-bit range
			out1_pi16 = _mm_slli_pi16(out1_pi16, scale_shift);

			// Store the first four results
			*(outptr++) = out1_pi16;


			/***** Compute the second two even and two odd output points *****/

			// Preload the highpass correction
			high2_pi16 = *((__m64 *)&highpass[column+4]);

			// Shift in the new pixels for the next stage of the loop
			low1_pi16 = _mm_srli_si64(low1_pi16, 32);
			temp_pi16 = _mm_slli_si64(low2_pi16, 32);
			low1_pi16 = _mm_or_si64(low1_pi16, temp_pi16);

			// Apply the even reconstruction filter to the lowpass band
	/*		even_pi16 = low1_pi16;
			temp_pi16 = _mm_slli_pi16(low1_pi16, 3);
			temp_pi16 = _mm_shuffle_pi16(temp_pi16, _MM_SHUFFLE(0, 3, 2, 1));
			even_pi16 = _mm_adds_pi16(even_pi16, temp_pi16);
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, _MM_SHUFFLE(1, 0, 3, 2));
			even_pi16 = _mm_subs_pi16(even_pi16, temp_pi16);

			#if 1
			// Apply the rounding adjustment
			even_pi16 = _mm_adds_pi16(even_pi16, _mm_set1_pi16(4));
			#endif
			// Divide by eight
			even_pi16 = _mm_srai_pi16(even_pi16, 3);
	*/
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, COLUMN_PLUS_1); 			// [col+1]
			even_pi16 = _mm_subs_pi16(low1_pi16, temp_pi16);  					// [col-1] - [col+1]
			even_pi16 = _mm_adds_pi16(even_pi16, half_pi16);  					// [col-1] - [col+1] + 4
			even_pi16 = _mm_srai_pi16(even_pi16, 3);		  					// ([col-1] - [col+1] + 4) >> 3
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, COLUMN_0); 	//
			even_pi16 = _mm_adds_pi16(even_pi16, temp_pi16); 					// (([col-1] - [col+1] + 4) >> 3) + [col+0]


			// Shift in the next two highpass coefficients
			high1_pi16 = _mm_srli_si64(high1_pi16, 2*16);
			high1_pi16 = _mm_or_si64(high1_pi16, _mm_slli_si64(high2_pi16, 16));

			// Prescale for 8bit output - DAN 4/5/02
			high_pi16 = high1_pi16;

			// Add the highpass correction
			even_pi16 = _mm_adds_pi16(even_pi16, high_pi16);
			even_pi16 = _mm_adds_pi16(even_pi16, overflowprotect_pi16);
			even_pi16 = _mm_subs_pu16(even_pi16, overflowprotect_pi16);
			even_pi16 = _mm_srai_pi16(even_pi16, 1);

			// Apply the odd reconstruction filter to the lowpass band
	/*		odd_pi16 = _mm_slli_pi16(low1_pi16, 3);
			odd_pi16 = _mm_shuffle_pi16(odd_pi16, _MM_SHUFFLE(0, 3, 2, 1));
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, _MM_SHUFFLE(1, 0, 3, 2));
			odd_pi16 = _mm_adds_pi16(odd_pi16, temp_pi16);
			odd_pi16 = _mm_subs_pi16(odd_pi16, low1_pi16);

			#if 1
			// Apply the rounding adjustment
			odd_pi16 = _mm_adds_pi16(odd_pi16, _mm_set1_pi16(4));
			#endif
			// Divide by eight
			odd_pi16 = _mm_srai_pi16(odd_pi16, 3);
	*/
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, COLUMN_PLUS_1); 			// [col+1]
			odd_pi16 = _mm_subs_pi16(temp_pi16, low1_pi16);  					// [col+1] - [col-1]
			odd_pi16 = _mm_adds_pi16(odd_pi16, half_pi16);  					// [col+1] - [col-1] + 4
			odd_pi16 = _mm_srai_pi16(odd_pi16, 3);		  						// ([col+1] - [col-1] + 4) >> 3
			temp_pi16 = _mm_shuffle_pi16(low1_pi16, COLUMN_0); 	//
			odd_pi16 = _mm_adds_pi16(odd_pi16, temp_pi16); 						// (([col+1] - [col-1] + 4) >> 3) + [col+0]

			// Subtract the highpass correction
			odd_pi16 = _mm_subs_pi16(odd_pi16, high_pi16);
			odd_pi16 = _mm_adds_pi16(odd_pi16, overflowprotect_pi16);
			odd_pi16 = _mm_subs_pu16(odd_pi16, overflowprotect_pi16);
			odd_pi16 = _mm_srai_pi16(odd_pi16, 1);

			// Interleave the even and odd results
			out2_pi16 = _mm_unpacklo_pi16(even_pi16, odd_pi16);
			//out_pi16 = _mm_max_pi16(out_pi16, _mm_setzero_si64());

			// Scale the result to the full 16-bit range
			out2_pi16 = _mm_slli_pi16(out2_pi16, scale_shift);

			// Store the second four results
			*(outptr++) = out2_pi16;

			// The second four lowpass coefficients will be the current values
			low1_pi16 = low2_pi16;

			// The second four highpass coefficients will be the current values
			high1_pi16 = high2_pi16;
		}

		// Should have exited the loop with the column equal to the post processing column
		assert(column == post_column);

		// The fast processing loop is one column behind the actual column
		column++;

		// Process the rest of the columns up to the last column in the row
		colptr = (PIXEL16U *)outptr;

		for (; column < last_column; column++)
		{
			int32_t even = 0;		// Result of convolution with even filter
			int32_t odd = 0;		// Result of convolution with odd filter

			// Apply the even reconstruction filter to the lowpass band
			even += lowpass[column - 1];
			even -= lowpass[column + 1];
			even += 4; //DAN20050921
			even >>= 3;
			even += lowpass[column + 0];

			// Add the highpass correction
			even += highpass[column];
			even = DivideByShift(even, 1);

			// Reduce the precision to eight bits
			even <<= scale_shift;

			// Place the even result in the even column
			//even >>= _INVERSE_TEMPORAL_PRESCALE;
			*(colptr++) = SATURATE_16U(even);

			// Apply the odd reconstruction filter to the lowpass band
			odd -= lowpass[column - 1];
			odd += lowpass[column + 1];
			odd += 4; //DAN20050921
			odd >>= 3;
			odd += lowpass[column + 0];

			// Subtract the highpass correction
			odd -= highpass[column];
			odd = DivideByShift(odd, 1);

			// Reduce the precision to eight bits
			odd <<= scale_shift;

			// Place the odd result in the odd column
			//odd >>= _INVERSE_TEMPORAL_PRESCALE;
			*(colptr++) = SATURATE_16U(odd);
		}

		// Should have exited the loop at the column for right border processing
		assert(column == last_column);

		// Process the last two output points with special filters for the right border
		even = 0;
		odd = 0;

		// Apply the even reconstruction filter to the lowpass band
		even += 5 * lowpass[column + 0];
		even += 4 * lowpass[column - 1];
		even -= 1 * lowpass[column - 2];
		even += ROUNDING(even,8);
		even = DivideByShift(even, 3);

		// Add the highpass correction
		even += highpass[column];
		even = DivideByShift(even, 1);

		// Scale the result to the full 16-bit range
		even <<= scale_shift;

		// Place the even result in the even column
		//even >>= _INVERSE_TEMPORAL_PRESCALE;
		*(colptr++) = SATURATE_16U(even);

		// Apply the odd reconstruction filter to the lowpass band
		odd += 11 * lowpass[column + 0];
		odd -=  4 * lowpass[column - 1];
		odd +=  1 * lowpass[column - 2];
		odd += ROUNDING(odd,8);
		odd = DivideByShift(odd, 3);

		// Subtract the highpass correction
		odd -= highpass[column];
		odd = DivideByShift(odd, 1);

		// Scale the result to the full 16-bit range
		odd <<= scale_shift;

		// Place the odd result in the odd column
		//odd >>= _INVERSE_TEMPORAL_PRESCALE;
		*(colptr++) = SATURATE_16U(odd);

		// Advance to the next row of coefficients and output values
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
		output += output_pitch;
	}

	//_mm_empty();	// Clear the mmx register state
}

void InvertHorizontalStripRGB444ToB64A(PIXEL *lowpass_band, int lowpass_pitch, PIXEL *highpass_band, int highpass_pitch, PIXEL16U *output, int output_pitch, ROI roi, int precision)
{
	g_cfhd_simd.invert_horizontal_strip_rgb444_to_b64_a(lowpass_band, lowpass_pitch, highpass_band, highpass_pitch, output, output_pitch, roi, precision);
}
#endif



void
InvertHorizontalStrip16sToRow16uPlanar(HorizontalFilterParams)
{
	int i;
	int channels = decoder->codec.num_channels;
	int stripwidthC = roi.width/2;

	if(false == ALPHAOUTPUT(decoder->frame.format) && decoder->codec.encoded_format != ENCODED_FORMAT_BAYER)
		channels = 3;

	if(decoder->frame.resolution == DECODED_RESOLUTION_HALF_HORIZONTAL)
	{
		roi.width >>= 1;
		stripwidthC >>= 1;
	}

	for(i=0; i<channels; i++)
	{
		if(i > 0 && decoder->codec.encoded_format == ENCODED_FORMAT_YUV_422)
			roi.width = stripwidthC; //DAN20080730 -- added to allow this routine to handle 4:2:2 sources.

		if(decoder->frame.resolution == DECODED_RESOLUTION_HALF_HORIZONTAL)
		{
			InvertHorizontalBypassStrip16sToRow16u(
				lowpass_band[i], lowpass_pitch[i],
				(PIXEL16U*)output_image, output_pitch, roi,
				precision);
		}
		else
		{
			InvertHorizontalStrip16sToRow16u(
				lowpass_band[i], lowpass_pitch[i],
				highpass_band[i], highpass_pitch[i],
				(PIXEL16U*)output_image, output_pitch, roi,
				precision);
		}

		//output_buffer += output_pitch/channels;  //DAN20080702 -- this only works for 4:4:4:(4) and bayer sources.
		//output_buffer += lowpass_pitch[i];
		output_image += roi.width * 4;
	}
}



// Apply the inverse horizontal transform to reconstruct a strip of rows (new version using SSE2)
void
InvertHorizontalStrip16sYUVtoRGB(HorizontalFilterParams)
{
	int i;
	int channels = decoder->codec.num_channels;
	//uint8_t *chroma_buffer = output_image;
	uint8_t *plane_array[TRANSFORM_MAX_CHANNELS] = {0};
	int plane_pitch[TRANSFORM_MAX_CHANNELS] = {0};
	//unsigned short scanline[4096*6];
	uint8_t *sptr, *sptr2;
	int local_pitch = roi.width * 2 * 2 * 2; // 422 yuv 16-bit per channel

	void *scratch = NULL;
	size_t scratchsize = 0;

	scratch = decoder->threads_buffer[thread_index];
	scratchsize = decoder->threads_buffer_size;
	if(((int)scratchsize) < local_pitch)
	{
		assert(0);
		return;
	}

	//sptr = (uint8_t *)&scanline[0];
	sptr = scratch;
	sptr = sptr2 = (uint8_t *)((((uintptr_t)sptr)+15) & ~0xf);

	for(i=0; i<channels; i++)
	{
		int channel_pitch;
		ROI newstrip = roi;


		if(i>0)
		{
			newstrip.width >>= 1;
		}
		channel_pitch = newstrip.width*2*2;

		InvertHorizontalStrip16sToRow16u(
			lowpass_band[i], lowpass_pitch[i],
			highpass_band[i], highpass_pitch[i],
			(PIXEL16U*)sptr2, channel_pitch, newstrip,
			precision);

		plane_array[i] = (uint8_t *)sptr2;
		plane_pitch[i] = channel_pitch;

		if(i == 0)
			sptr2 += channel_pitch*2;
		else
			sptr2 += channel_pitch*2;
	}

	{
		ROI newstrip;

		newstrip.width = roi.width*2;
		newstrip.height = roi.height;
		if(channels >= 3)
			ConvertRow16uToDitheredBuffer(decoder, plane_array, plane_pitch, newstrip,
								   output_image, output_pitch, newstrip.width*2,
								   format, decoder->frame.colorspace);
	}
}


// Apply the inverse horizontal transform to reconstruct a strip of rows (new version using SSE2)
void
InvertHorizontalStrip16sThruActiveMetadata(HorizontalFilterParams)
{
	int i;
	int channels = decoder->codec.num_channels;
	//uint8_t *chroma_buffer = output_image;
	uint8_t *plane_array[TRANSFORM_MAX_CHANNELS] = {0};
	int plane_pitch[TRANSFORM_MAX_CHANNELS] = {0};
	unsigned short *scanline2;
	unsigned short *scanline3;
	unsigned short *scanline4;

	uint8_t *sptr, *sptr2;
	int local_pitch;

	uint8_t *scratch = decoder->threads_buffer[thread_index];
	size_t scratchsize = decoder->threads_buffer_size;

	scanline2 = (unsigned short *)scratch;
	scanline3 = (unsigned short *)(scratch + ((scratchsize/3)&0xffffff00));
	scanline4 = (unsigned short *)(scratch + ((scratchsize*2/3)&0xffffff00));


	sptr = (uint8_t *)&scanline2[0];
	sptr = sptr2 = (uint8_t *)((((uintptr_t)sptr)+15) & ~0xf);

	if(decoder->frame.resolution == DECODED_RESOLUTION_HALF_HORIZONTAL)
	{
		roi.width >>= 1;
	}
	
	local_pitch = roi.width * 2 * 2 * 2; // 422 yuv 16-bit per channel

	for(i=0; i<channels; i++)
	{
		ROI newstrip = roi;

		if(i>0)
		{
			newstrip.width >>= 1;
		}

		if(decoder->frame.resolution == DECODED_RESOLUTION_HALF_HORIZONTAL)
		{
			InvertHorizontalBypassStrip16sToRow16u(
				lowpass_band[i], lowpass_pitch[i],
				(PIXEL16U*)sptr2, local_pitch, newstrip,
				precision);
		}
		else
		{
			InvertHorizontalStrip16sToRow16u(
				lowpass_band[i], lowpass_pitch[i],
				highpass_band[i], highpass_pitch[i],
				(PIXEL16U*)sptr2, local_pitch, newstrip,
				precision);
		}

		plane_array[i] = (uint8_t *)sptr2;
		plane_pitch[i] = local_pitch;

		sptr2 += newstrip.width*2*2;
	}

	{
		ROI newstrip;
		uint8_t *sptr3, *sptr4;

		sptr = (uint8_t *)&scanline3[0];
		sptr = sptr3 = (uint8_t *)((((uintptr_t)sptr)+15) & ~0xf);
		sptr = (uint8_t *)&scanline4[0];
		sptr = sptr4 = (uint8_t *)((((uintptr_t)sptr)+15) & ~0xf);
		
		newstrip.width = roi.width*2;
		newstrip.height = 1;
		{
			unsigned char *output = (unsigned char *)output_image;
			int i;
			int height = roi.height;

			for(i=0; i<height; i++)
			{
				int whitebitdepth = 16;
				int flags = 0;
				int colorspace = decoder->frame.colorspace & (8|3); // VSRGB is done in cube

				ConvertYUVRow16uToBGRA64(plane_array, plane_pitch, newstrip,
					(unsigned char *)sptr3, newstrip.width, output_pitch,
					COLOR_FORMAT_RGB_8PIXEL_PLANAR, colorspace, &whitebitdepth, &flags);

				//flags = (ACTIVEMETADATA_PRESATURATED|ACTIVEMETADATA_SRC_8PIXEL_PLANAR);

				//TODO: Get the scanline number
				sptr = sptr3;
				if(decoder->apply_color_active_metadata)
					sptr = (uint8_t *)ApplyActiveMetaData(decoder, newstrip.width, 1, -1,
						(uint32_t *)sptr3, (uint32_t *)sptr4,
						decoder->frame.format, &whitebitdepth, &flags);					
				
				if(decoder->frame.colorspace & COLOR_SPACE_VS_RGB)
				{
					ConvertCGRGBtoVSRGB((PIXEL *)sptr, newstrip.width, whitebitdepth, flags);
				}

				ConvertLinesToOutput(decoder, newstrip.width, 1, 1, (PIXEL16U *)sptr,
					output, output_pitch, decoder->frame.format, whitebitdepth, flags);

				plane_array[0] += plane_pitch[0];
				plane_array[1] += plane_pitch[1];
				plane_array[2] += plane_pitch[2];

				output += output_pitch;
			}
		}
	}
}

