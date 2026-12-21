/*! @file temporal.c

*  @brief 3D Wavelet tools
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
#include "timing.h"
#include "cfhd_simd.h"

#ifndef DEBUG
#define DEBUG  (1 && _DEBUG)
#endif
#define TIMING (1 && _TIMING)

#include <assert.h>
#include <limits.h>

#include "temporal.h"
#include "filter.h"			// Declarations of filter routines
//#include "image.h"		// Image processing data types
//#include "ipp.h"			// Use Intel Performance Primitives
//#include "debug.h"
#include "codec.h"
//#include "buffer.h"
#include "quantize.h"
#include "convert.h"
#include "decoder.h"

// Control whether the code in this file uses prefetching
#define PREFETCH (1 && _PREFETCH)

#ifndef STRICT_SATURATE
#define STRICT_SATURATE			0
#endif

#ifndef _TEMPORAL_TWO_ROWS
#define _TEMPORAL_TWO_ROWS		1
#endif

#ifndef _SWAP_CHROMA
#define _SWAP_CHROMA	1		// Chroma channels must be swapped
#endif

#if TIMING
extern TIMER tk_inverse;
#endif








// Apply the temporal transform between two images producing 16-bit coefficients
void FilterTemporal_scalar(PIXEL *field1, int pitch1, PIXEL *field2, int pitch2,
					PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch,
					ROI roi)
{
	int column_step = 16;
	int post_column = roi.width - (roi.width % column_step);
	int row, column;

	// Convert pitch to units of pixels
	pitch1 /= sizeof(PIXEL);
	pitch2 /= sizeof(PIXEL);
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);

	// Processing loops may require an integral number of eight word blocks
	//assert((roi.width % 16) == 0);

	// Process a pair of rows from each field
	for (row = 0; row < roi.height; row++)
	{
		column = 0;


		// Process the rest of the row
		for (; column < roi.width; column++)
		{
			int value1 = field1[column];
			int value2 = field2[column];

			int temp = value1 + value2;
			int diff = value2 - value1;

			lowpass[column] = SATURATE(temp);
			highpass[column] = SATURATE(diff);
		}

		// Advance to the next input and output rows
		field1 += pitch1;
		field2 += pitch2;
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
	}
}

void FilterTemporal(PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch, ROI roi)
{
	g_cfhd_simd.filter_temporal(field1, pitch1, field2, pitch2, lowpass, lowpass_pitch, highpass, highpass_pitch, roi);
}









// Apply the temporal transform between two images of 16-bit signed pixels
void FilterTemporal16s_scalar(PIXEL *field1, int pitch1, PIXEL *field2, int pitch2,
					   PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch,
					   ROI roi)
{
#if _HIGHPASS_8S

	int column_step = 16;	// Number of elements processed per column iteration
	int post_column;		// Column where end of row processing begins
	int row, column;
	PIXEL8S *highrow;

	// Convert pitch to units of pixels
	pitch1 /= sizeof(PIXEL);
	pitch2 /= sizeof(PIXEL);
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);

	// Processing loops may require an integral number of eight word blocks
	//assert((roi.width % 16) == 0);

	// Compute the column where end of row processing must begin
	post_column = roi.width - (roi.width % column_step);

	// Process a pair of rows from each field
	for (row = 0; row < roi.height; row++)
	{
		__m128i *input1_ptr = (__m128i *)field1;
		__m128i *input2_ptr = (__m128i *)field2;
		__m128i *low_ptr = (__m128i *)lowpass;
		__m128i *high_ptr = (__m128i *)highpass;

		column = 0;


		// Handle end of row processing for the remaining columns
		highrow = (PIXEL8S *)highpass;
		for (; column < roi.width; column++) {
			int value1 = field1[column];
			int value2 = field2[column];

			int temp = value1 + value2;
			int diff = value2 - value1;

			lowpass[column] = SATURATE_16S(temp);
			highrow[column] = SATURATE_8S(diff);
		}

		// Advance to the next input and output rows
		field1 += pitch1;
		field2 += pitch2;
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
	}

#else

	int row, column;

	// Convert pitch to units of pixels
	pitch1 /= sizeof(PIXEL);
	pitch2 /= sizeof(PIXEL);
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);

	// Processing loops may require an integral number of eight word blocks
	assert((roi.width % 16) == 0);

	// Process a pair of rows from each field
	for (row = 0; row < roi.height; row++)
	{
		for (column = 0; column < roi.width; column++)
		{
			int value1 = field1[column];
			int value2 = field2[column];
			int sum = value1 + value2;
			int diff = value2 - value1;
			lowpass[column] = SATURATE(sum);
			highpass[column] = SATURATE(diff);
		}

		// Advance to the next input and output rows
		field1 += pitch1;
		field2 += pitch2;
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
	}

#endif
}

void FilterTemporal16s(PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch, ROI roi)
{
	g_cfhd_simd.filter_temporal16s(field1, pitch1, field2, pitch2, lowpass, lowpass_pitch, highpass, highpass_pitch, roi);
}



#if 0
void FilterTemporalQuant16s(PIXEL *field1, int pitch1, PIXEL *field2, int pitch2,
							PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch,
							ROI roi, PIXEL *buffer, size_t buffer_size, int quantization)
{
	int column_step = 8;	// Number of elements processed per column iteration
	int post_column;		// Column where end of row processing begins
	int row, column;
	PIXEL *highrow;

	// Check that the buffer is large enough
	assert(buffer_size >= roi.width * sizeof(PIXEL));

	// Convert pitch to units of pixels
	pitch1 /= sizeof(PIXEL);
	pitch2 /= sizeof(PIXEL);
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);

	// Processing loops may require an integral number of eight word blocks
	//assert((roi.width % 8) == 0);

	// Compute the column where end of row processing must begin
	post_column = roi.width - (roi.width % column_step);

	// Process a pair of rows from each field
	for (row = 0; row < roi.height; row++)
	{
		__m64 *input1_ptr = (__m64 *)field1;
		__m64 *input2_ptr = (__m64 *)field2;
		__m64 *low_ptr = (__m64 *)lowpass;
		__m64 *high_ptr = (__m64 *)buffer;

		column = 0;


		// Handle end of row processing for the remaining columns
		highrow = buffer;
		for (; column < roi.width; column++) {
			int value1 = field1[column];
			int value2 = field2[column];

			int temp = value1 + value2;
			int diff = value2 - value1;

			lowpass[column] = SATURATE_16S(temp);
			highrow[column] = SATURATE_16S(diff);
		}

		// Quantize the row of highpass results
		QuantizeRow16sTo8s(buffer, (PIXEL8S *)highpass, roi.width, quantization);

		// Advance to the next input and output rows
		field1 += pitch1;
		field2 += pitch2;
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
	}

	//_mm_empty();	// Clear the mmx register state
}

#endif







#if _TEMPORAL_TWO_ROWS

// This version reads the two rows at the same time

// Perform the temporal transform on a pair of rows producing 16-bit coefficients
void FilterTemporalRow8uTo16s_scalar(PIXEL8U *row1, PIXEL8U *row2, int length,
							  PIXEL16S *lowpass, PIXEL16S *highpass,
							  int offset)
{
	int column_step = 16;
	int post_column = length - (length % column_step);
	int column;


	column = 0;


	// Process the rest of the pixels in the pair of rows
	for (; column < length; column++)
	{
#if _ENCODE_CHROMA_OFFSET
		int value1 = row1[column] - offset;
		int value2 = row2[column] - offset;
#else
		int value1 = row1[column];
		int value2 = row2[column];
#endif
		int temp = value1 + value2;
		int diff = value2 - value1;

		lowpass[column] = SATURATE(temp);
		highpass[column] = SATURATE(diff);
	}
}

void FilterTemporalRow8uTo16s(PIXEL8U *row1, PIXEL8U *row2, int length, PIXEL16S *lowpass, PIXEL16S *highpass, int offset)
{
	g_cfhd_simd.filter_temporal_row8u_to16s(row1, row2, length, lowpass, highpass, offset);
}

#else

// This version reads one row at a time to enable hardware prefetching

// Perform the temporal transform on a pair of rows producing 16-bit coefficients
void FilterTemporalRow8uTo16s(PIXEL8U *row1, PIXEL8U *row2, int length,
							  PIXEL16S *lowpass, PIXEL16S *highpass, int offset)
{
	int column_step = 16;
	int post_column = length - (length % column_step);
	int column;


	column = 0;


	for (; column < length; column++)
	{
#if _ENCODE_CHROMA_OFFSET
		lowpass[column] = row1[column] - offset;
#else
		lowpass[column] = row1[column];
#endif
	}

	// Start at the first column of the second row of pixels
	column = 0;


	// Process the rest of the pixels in the second row
	for (; column < length; column++)
	{
		int value1 = lowpass[column];
#if _ENCODE_CHROMA_OFFSET
		int value2 = row2[column] - offset;
#else
		int value2 = row2[column];
#endif
		int temp = value1 + value2;
		int diff = value2 - value1;

		lowpass[column] = SATURATE(temp);
		highpass[column] = SATURATE(diff);
	}
}

#endif



// Perform the temporal transform on a pair of rows of 16-bit coefficients (portable scalar)
void FilterTemporalRow16s_scalar(PIXEL *row1, PIXEL *row2, int length,
                                 PIXEL *lowpass, PIXEL *highpass, int offset)
{
	int column = 0;

	for (; column < length; column++)
	{
#if _ENCODE_CHROMA_OFFSET
		int value1 = row1[column] - offset;
		int value2 = row2[column] - offset;
#else
		int value1 = row1[column];
		int value2 = row2[column];
#endif
		int temp = value1 + value2;
		int diff = value2 - value1;

		lowpass[column] = SATURATE(temp);
		highpass[column] = SATURATE(diff);
	}
}

void FilterTemporalRow16s(PIXEL *row1, PIXEL *row2, int length,
						  PIXEL *lowpass, PIXEL *highpass, int offset)
{
	g_cfhd_simd.filter_temporal_row_16s(row1, row2, length, lowpass, highpass, offset);
}


#if 0  // not used
// Apply the temporal transform to a row of packed YUV pixels
void FilterTemporalRowYUVTo16s(BYTE *row1, BYTE *row2, int frame_width,
							   PIXEL *lowpass[], PIXEL *highpass[], int num_channels)
{
	int column_step = 32;
	int length = frame_width * 2;
	int post_column = length - (length % column_step);
	int column;


	column = 0;


	// Process the rest of the pixels in the pair of rows
	for (; column < length; column += 4)
	{
		int value1;
		int value2;
		int temp;
		int diff;


		/***** Process first pair of luma pixels *****/

		value1 = row1[column + 0];
		value2 = row2[column + 0];

		temp = value1 + value2;
		diff = value2 - value1;

		lowpass[0][column] = SATURATE(temp);
		highpass[0][column] = SATURATE(diff);


		/***** Process the pair of u chroma pixels *****/

		value1 = row1[column + 1];
		value2 = row2[column + 1];

		temp = value1 + value2;
		diff = value2 - value1;

		lowpass[1][column] = SATURATE(temp);
		highpass[1][column] = SATURATE(diff);


		/***** Process second pair of luma pixels *****/

		value1 = row1[column + 2];
		value2 = row2[column + 2];

		temp = value1 + value2;
		diff = value2 - value1;

		lowpass[0][column] = SATURATE(temp);
		highpass[0][column] = SATURATE(diff);


		/***** Process the pair of v chroma pixels *****/

		value1 = row1[column + 3];
		value2 = row2[column + 3];

		temp = value1 + value2;
		diff = value2 - value1;

		lowpass[2][column] = SATURATE(temp);
		highpass[2][column] = SATURATE(diff);
	}

}

#endif







// Apply the temporal transform to one channel in the even and odd rows
void FilterTemporalRowYUYVChannelTo16s_scalar(uint8_t *row1, uint8_t *row2, int frame_width,
									   int channel, PIXEL *lowpass, PIXEL *highpass,
									   int offset, int precision, int limit_yuv)
{
	int column_step = 32;
	int length = frame_width * 2;
	int post_column = length - (length % column_step);
	int column;
	int shift = precision - 8;


	// Adjust the post column so that pixels are not preloaded beyond the end of the row
	if (post_column == length) post_column -= column_step;

	// Check that the post column is an integral number of column steps
	assert((post_column % column_step) == 0);

	// Start processing at the first (leftmost) column
	column = 0;


	// Process the rest of the pixels in the pair of rows
	for (; column < length; column += 4)
	{
		int value1;
		int value2;
		int temp;
		int diff;

		if (channel == 0)
		{
			value1 = row1[column + 0];
#if (0 && STRICT_SATURATE)
			if(value1 < 16) value1 = 16;
			if(value1 > 235) value1 = 235;
#endif
			value2 = row2[column + 0];
#if (0 && STRICT_SATURATE)
			if(value2 < 16) value2 = 16;
			if(value2 > 235) value2 = 235;
#endif
		//	value1 *= 234; // fix for the "Highlight compensation"
		//	value1 >>= 8;
		//	value2 *= 234;
		//	value2 >>= 8;

			if(limit_yuv && shift == 2) //TODO DAN 20090226 Much this active for Canon 5D
			{
				value1 *= 55;
				value2 *= 55;
				value1 >>= 4;
				value2 >>= 4;
				value1 += 64;
				value2 += 64;
			}
			else
			{
				value1 <<= shift;
				value2 <<= shift;
			}


			temp = value1 + value2;
			diff = value2 - value1;

			lowpass[column/2] = SATURATE(temp);
			highpass[column/2] = SATURATE(diff);

			value1 = row1[column + 2];
			value2 = row2[column + 2];

			if(limit_yuv && shift == 2) //TODO DAN 20090226 Much this active for Canon 5D
			{
				value1 *= 55;
				value2 *= 55;
				value1 >>= 4;
				value2 >>= 4;
				value1 += 64;
				value2 += 64;
			}
			else
			{
				value1 <<= shift;
				value2 <<= shift;
			}

			temp = value1 + value2;
			diff = value2 - value1;

			lowpass[column/2 + 1] = SATURATE(temp);
			highpass[column/2 + 1] = SATURATE(diff);

		}
		else if (channel == 1)
		{
#if _SWAP_CHROMA
			int index = column + 3;
#else
			int index = column + 1;
#endif
			value1 = row1[index];
			value2 = row2[index];

#if _ENCODE_CHROMA_OFFSET
			value1 -= offset;
			value2 -= offset;
#endif

			if(limit_yuv && shift == 2) //TODO DAN 20090226 Much this active for Canon 5D
			{
				value1 *= 56;
				value2 *= 56;
				value1 >>= 4;
				value2 >>= 4;
				value1 += 64;
				value2 += 64;
			}
			else
			{
				value1 <<= shift;
				value2 <<= shift;
			}

			temp = value1 + value2;
			diff = value2 - value1;

			lowpass[column/4] = SATURATE(temp);
			highpass[column/4] = SATURATE(diff);
		}
		else
		{
#if _SWAP_CHROMA
			int index = column + 1;
#else
			int index = column + 3;
#endif
			value1 = row1[index];
			value2 = row2[index];

#if _ENCODE_CHROMA_OFFSET
			value1 -= offset;
			value2 -= offset;
#endif

			if(limit_yuv && shift == 2) //TODO DAN 20090226 Much this active for Canon 5D
			{
				value1 *= 56;
				value2 *= 56;
				value1 >>= 4;
				value2 >>= 4;
				value1 += 64;
				value2 += 64;
			}
			else
			{
				value1 <<= shift;
				value2 <<= shift;
			}

			temp = value1 + value2;
			diff = value2 - value1;

			lowpass[column/4] = SATURATE(temp);
			highpass[column/4] = SATURATE(diff);
		}
	}
}

void FilterTemporalRowYUYVChannelTo16s(uint8_t *row1, uint8_t *row2, int frame_width, int channel, PIXEL *lowpass, PIXEL *highpass, int offset, int precision, int limit_yuv)
{
	g_cfhd_simd.filter_temporal_row_yuyv_channel_to16s(row1, row2, frame_width, channel, lowpass, highpass, offset, precision, limit_yuv);
}









// Apply the temporal transform to one channel in the even and odd rows
void FilterTemporalRowUYVYChannelTo16s_scalar(uint8_t *row1, uint8_t *row2, int frame_width,
									   int channel, PIXEL *lowpass, PIXEL *highpass,
									   int offset, int precision, int limit_yuv)
{
	int column_step = 32;
	int length = frame_width * 2;
	int post_column = length - (length % column_step);
	int column;
	int shift = precision - 8;


	// Adjust the post column so that pixels are not preloaded beyond the end of the row
	if (post_column == length)
		post_column -= column_step;

	// Check that the post column is an integral number of column steps
	assert((post_column % column_step) == 0);

	// Start processing at the first (leftmost) column
	column = 0;


	// Process the rest of the pixels in the pair of rows
	for (; column < length; column += 4)
	{
		int value1;
		int value2;
		int temp;
		int diff;

		if (channel == 0)
		{
			value1 = row1[column + 1];
			value2 = row2[column + 1];

#if (0 && STRICT_SATURATE)
			if(value1 < 16) value1 = 16;
			else if(value1 > 235) value1 = 235;

			if(value2 < 16) value2 = 16;
			else if(value2 > 235) value2 = 235;
#endif
			if(limit_yuv && shift == 2) //TODO DAN 20090226 Much this active for Canon 5D
			{
				value1 *= 55;
				value2 *= 55;
				value1 >>= 4;
				value2 >>= 4;
				value1 += 64;
				value2 += 64;
			}
			else
			{
				value1 <<= shift;
				value2 <<= shift;
			}

			temp = value1 + value2;
			diff = value2 - value1;

			lowpass[column/2] = SATURATE(temp);
			highpass[column/2] = SATURATE(diff);

			value1 = row1[column + 3];
			value2 = row2[column + 3];

#if (0 && STRICT_SATURATE)
			if(value1 < 16) value1 = 16;
			else if(value1 > 235) value1 = 235;

			if(value2 < 16) value2 = 16;
			else if(value2 > 235) value2 = 235;
#endif
			if(limit_yuv && shift == 2) //TODO DAN 20090226 Much this active for Canon 5D
			{
				value1 *= 55;
				value2 *= 55;
				value1 >>= 4;
				value2 >>= 4;
				value1 += 64;
				value2 += 64;
			}
			else
			{
				value1 <<= shift;
				value2 <<= shift;
			}

			temp = value1 + value2;
			diff = value2 - value1;

			lowpass[column/2 + 1] = SATURATE(temp);
			highpass[column/2 + 1] = SATURATE(diff);
		}
		else if (channel == 1)
		{
#if _SWAP_CHROMA
			int index = column + 2;
#else
			int index = column + 0;
#endif
			value1 = row1[index];
			value2 = row2[index];

#if _ENCODE_CHROMA_OFFSET
			value1 -= offset;
			value2 -= offset;
#endif
			if(limit_yuv && shift == 2) //TODO DAN 20090226 Much this active for Canon 5D
			{
				value1 *= 56;
				value2 *= 56;
				value1 >>= 4;
				value2 >>= 4;
				value1 += 64;
				value2 += 64;
			}
			else
			{
				value1 <<= shift;
				value2 <<= shift;
			}
			temp = value1 + value2;
			diff = value2 - value1;

			lowpass[column/4] = SATURATE(temp);
			highpass[column/4] = SATURATE(diff);
		}
		else
		{
#if _SWAP_CHROMA
			int index = column + 0;
#else
			int index = column + 2;
#endif
			value1 = row1[index];
			value2 = row2[index];

#if _ENCODE_CHROMA_OFFSET
			value1 -= offset;
			value2 -= offset;
#endif
			if(limit_yuv && shift == 2) //TODO DAN 20090226 Much this active for Canon 5D
			{
				value1 *= 56;
				value2 *= 56;
				value1 >>= 4;
				value2 >>= 4;
				value1 += 64;
				value2 += 64;
			}
			else
			{
				value1 <<= shift;
				value2 <<= shift;
			}

			temp = value1 + value2;
			diff = value2 - value1;

			lowpass[column/4] = SATURATE(temp);
			highpass[column/4] = SATURATE(diff);
		}
	}
}

void FilterTemporalRowUYVYChannelTo16s(uint8_t *row1, uint8_t *row2, int frame_width, int channel, PIXEL *lowpass, PIXEL *highpass, int offset, int precision, int limit_yuv)
{
	g_cfhd_simd.filter_temporal_row_uyvy_channel_to16s(row1, row2, frame_width, channel, lowpass, highpass, offset, precision, limit_yuv);
}



// Invert the temporal transform between two images of 16-bit signed pixels
void InvertTemporal16s_scalar(PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch,
					   PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, ROI roi)
{
#if _HIGHPASS_8S

	int column_step = 16;	// Number of elements processed per column iteration
	int post_column;		// Column where end of row processing begins
	PIXEL8S *highrow;
	int row, column;

	// Convert pitch to units of pixels
	pitch1 /= sizeof(PIXEL);
	pitch2 /= sizeof(PIXEL);
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);

	// Processing loops may require an integral number of eight word blocks
	//assert((roi.width % 16) == 0);

	// Compute the column where end of row processing must begin
	post_column = roi.width - (roi.width % column_step);

	// Process a pair of rows from each field
	for (row = 0; row < roi.height; row++)
	{
		column = 0;


		// Handle end of row processing for the remaining columns
		highrow = (PIXEL8S *)highpass;
		for (; column < roi.width; column++) {
			// Get the lowpass and highpass coefficients
			PIXEL low = lowpass[column];
			PIXEL high = highrow[column];

			// Reconstruct the pixels in the even and odd rows
			field1[column] = (low - high)/2;
			field2[column] = (low + high)/2;
		}

		// Advance to the next input and output rows
		field1 += pitch1;
		field2 += pitch2;
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
	}

#else

	// Have not written the version that uses 16-bit pixels for the highpass band
	assert(0);

#endif
}

void InvertTemporal16s(PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch, PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, ROI roi)
{
	g_cfhd_simd.invert_temporal16s(lowpass, lowpass_pitch, highpass, highpass_pitch, field1, pitch1, field2, pitch2, roi);
}

// Apply the temporal transform between two images of 8-bit unsigned pixels
void FilterTemporal8u(PIXEL8U *field1, int pitch1, PIXEL8U *field2, int pitch2,
					  PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch,
					  ROI roi)
{
	assert(0);
}

// Invert the temporal transform between two images of 8-bit unsigned pixels
void InvertTemporalTo8u(PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch,
						PIXEL8U *field1, int pitch1, PIXEL8U *field2, int pitch2, ROI roi)
{
	PIXEL *lowpass_row_ptr = lowpass;
	PIXEL *highpass_row_ptr = highpass;
	PIXEL8U *field1_row_ptr = field1;
	PIXEL8U *field2_row_ptr = field2;
	int row, column;

	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);
	pitch1 /= sizeof(PIXEL8S);
	pitch2 /= sizeof(PIXEL8S);

	for (row = 0; row < roi.height; row++) {
		for (column = 0; column < roi.width; column++) {
			int low = lowpass_row_ptr[column];
			int high = highpass_row_ptr[column];

			field1[column] = low + high;
			field2[column] = low - high;
		}

		lowpass_row_ptr += lowpass_pitch;
		highpass_row_ptr += highpass_pitch;
		field1_row_ptr += pitch1;
		field2_row_ptr += pitch2;
	}
}








// Apply the forward temporal transform between the even and odd rows
// of an interlaced frame.  This version supports in place computation.
void FilterInterlaced_scalar(PIXEL *frame, int frame_pitch,
					  PIXEL *lowpass, int lowpass_pitch,
					  PIXEL *highpass, int highpass_pitch,
					  ROI roi)
{
	int row, column;

	// Convert pitch to units of pixels
	frame_pitch /= sizeof(PIXEL);
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);

	// Processing loops may require an integral number of eight word blocks
	//assert((roi.width % 16) == 0);
	assert((roi.width % 8) == 0);

	// Process each pair of even and odd rows
	for (row = 0; row < roi.height; row += 2)
	{
#if 0
		__m64 *evenptr = (__m64 *)frame;
		__m64 *oddptr = (__m64 *)(frame + frame_pitch);
		__m64 *lowptr = (__m64 *)lowpass;
		__m64 *highptr = (__m64 *)highpass;
		int column_step = 4;

		for (column = 0; column < roi.width; column += column_step)
		{
			// Load the input values which may be overwritten
			__m64 even_pi16 = *(evenptr++);
			__m64 odd_pi16 = *(oddptr++);

			// Compute the sum and differences of the pixels in each row
			*(lowptr++) = _mm_adds_pi16(even_pi16, odd_pi16);
			*(highptr++) = _mm_subs_pi16(odd_pi16, even_pi16);
		}
#else
		PIXEL *evenptr = frame;
		PIXEL *oddptr = frame + frame_pitch;
		PIXEL *lowptr = lowpass;
		PIXEL *highptr = highpass;

		for (column = 0; column < roi.width; column++)
		{
			// Get the input value since it may be overwritten
			PIXEL even = *(evenptr++);
			PIXEL odd = *(oddptr++);

			// Compute the sum and differences of the pixels in each row
			*(lowptr++) = even + odd;
			*(highptr++) = odd - even;
		}
#endif
		// Advance to the next input and output rows
		frame += 2 * frame_pitch;
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
	}

	//_mm_empty();	// Clear the mmx register state
}

void FilterInterlaced(PIXEL *frame, int frame_pitch, PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch, ROI roi)
{
	g_cfhd_simd.filter_interlaced(frame, frame_pitch, lowpass, lowpass_pitch, highpass, highpass_pitch, roi);
}













// Apply inverse temporal transform to reconstruct two fields
void InvertInterlaced16s_scalar(PIXEL *lowpass, int lowpass_pitch,
						 PIXEL *highpass, int highpass_pitch,
						 PIXEL *even, int even_pitch,
						 PIXEL *odd, int odd_pitch,
						 ROI roi)
{
	int row, column;

	// Convert pitch to units of pixels
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);
	even_pitch /= sizeof(PIXEL);
	odd_pitch /= sizeof(PIXEL);

	// Processing loops may require an integral number of 8 word blocks
	//assert((roi.width % 8) == 0);

	// Process each pair of lowpass and highpass rows
	for (row = 0; row < roi.height; row++)
	{
		// Start at the beginning of the row
		column = 0;

		for (; column < roi.width; column++)
		{
			// Get the lowpass and highpass coefficients
			PIXEL low = lowpass[column];
			PIXEL high = highpass[column];

			// Reconstruct the pixels in the even and odd rows
			odd[column] = (low + high)/2;
			even[column] = (low - high)/2;
		}

		// Advance to the next input and output rows
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
		even += even_pitch;
		odd += odd_pitch;
	}

	//_mm_empty();	// Clear the mmx register state
}

void InvertInterlaced16s(PIXEL *lowpass, int lowpass_pitch, PIXEL *highpass, int highpass_pitch, PIXEL *even, int even_pitch, PIXEL *odd, int odd_pitch, ROI roi)
{
	g_cfhd_simd.invert_interlaced16s(lowpass, lowpass_pitch, highpass, highpass_pitch, even, even_pitch, odd, odd_pitch, roi);
}









// Apply the inverse temporal transform to reconstruct two fields with
// 8-bit pixels from 16-bit signed lowpass and highpass coefficients.
// This version is optimized using SSE2 instructions for the Pentium 4.
void InvertInterlaced16sTo8u_scalar(PIXEL16S *lowpass, int lowpass_pitch,
							 PIXEL16S *highpass, int highpass_pitch,
							 PIXEL8U *even_field, int even_pitch,
							 PIXEL8U *odd_field, int odd_pitch, ROI roi)
{
	int row, column;

	// Convert pitch to units of pixels
	lowpass_pitch /= sizeof(PIXEL16S);
	highpass_pitch /= sizeof(PIXEL16S);
	even_pitch /= sizeof(PIXEL8U);
	odd_pitch /= sizeof(PIXEL8U);

	// Process each pair of lowpass and highpass rows
	for (row = 0; row < roi.height; row++)
	{


		// Start at the beginning of the row
		column = 0;


		for (; column < roi.width; column++)
		{
			// Get the lowpass and highpass coefficients
			PIXEL low = lowpass[column];
			PIXEL high = highpass[column];

			// Reconstruct the pixels in the even and odd rows
			odd_field[column] = (low + high)/2;
			even_field[column] = (low - high)/2;
		}

		// Advance to the next input and output rows
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
		even_field += even_pitch;
		odd_field += odd_pitch;
	}
}

void InvertInterlaced16sTo8u(PIXEL16S *lowpass, int lowpass_pitch, PIXEL16S *highpass, int highpass_pitch, PIXEL8U *even_field, int even_pitch, PIXEL8U *odd_field, int odd_pitch, ROI roi)
{
	g_cfhd_simd.invert_interlaced16s_to8u(lowpass, lowpass_pitch, highpass, highpass_pitch, even_field, even_pitch, odd_field, odd_pitch, roi);
}



#if 0
// Apply the inverse temporal transform to reconstruct an interlaced
// color frame of packed YUV planes from 16-bit signed coefficients
void InvertInterlaced16sToYUV(PIXEL16S *y_lowpass, int y_lowpass_pitch,
							  PIXEL16S *y_highpass, int y_highpass_pitch,
							  PIXEL16S *u_lowpass, int u_lowpass_pitch,
							  PIXEL16S *u_highpass, int u_highpass_pitch,
							  PIXEL16S *v_lowpass, int v_lowpass_pitch,
							  PIXEL16S *v_highpass, int v_highpass_pitch,
							  PIXEL8U *output, int output_pitch, ROI roi)
{
	PIXEL8U *even_field;
	PIXEL8U *odd_field;
	int field_pitch;
	int row, column;

	// Set pointers into the interlaced rows
	output_pitch /= sizeof(PIXEL8U);
	even_field = output;
	odd_field = even_field + output_pitch;
	field_pitch = 2 * output_pitch;

	// Convert pitch to units of pixels
	y_lowpass_pitch /= sizeof(PIXEL16S);
	u_lowpass_pitch /= sizeof(PIXEL16S);
	v_lowpass_pitch /= sizeof(PIXEL16S);
	y_highpass_pitch /= sizeof(PIXEL16S);
	u_highpass_pitch /= sizeof(PIXEL16S);
	v_highpass_pitch /= sizeof(PIXEL16S);

	// Process each pair of lowpass and highpass rows
	for (row = 0; row < roi.height; row++)
	{

		// Start at the beginning of the row
		column = 0;


		// Process the remaining portion of the row
		for (; column < roi.width; column += 2)
		{
			int chroma_column = column / 2;
			int output_column = column * 2;
			int low;
			int high;
			int k0 = output_column;
			int k1 = output_column + 1;
			int k2 = output_column + 2;
			int k3 = output_column + 3;

			// Get the lowpass and highpass coefficients for the first luma value
			low = y_lowpass[column];
			high = y_highpass[column];

			// Reconstruct the luma in the even and odd rows
			odd_field[k0] = (low + high)/2;
			even_field[k0] = (low - high)/2;

			// Get the lowpass and highpass coefficients for the first chroma value
			low = v_lowpass[chroma_column];
			high = v_highpass[chroma_column];

			// Reconstruct the chroma in the even and odd rows
			odd_field[k1] = (low + high)/2;
			even_field[k1] = (low - high)/2;

			// Get the lowpass and highpass coefficients for the second luma value
			low = y_lowpass[column + 1];
			high = y_highpass[column + 1];

			// Reconstruct the luma in the even and odd rows
			odd_field[k2] = (low + high)/2;
			even_field[k2] = (low - high)/2;

			// Get the lowpass and highpass coefficients for the second chroma value
			low = u_lowpass[chroma_column];
			high = u_highpass[chroma_column];

			// Reconstruct the chroma in the even and odd rows
			odd_field[k3] = (low + high)/2;
			even_field[k3] = (low - high)/2;
		}

		// Advance to the next input and output rows
		y_lowpass += y_lowpass_pitch;
		u_lowpass += u_lowpass_pitch;
		v_lowpass += v_lowpass_pitch;
		y_highpass += y_highpass_pitch;
		u_highpass += u_highpass_pitch;
		v_highpass += v_highpass_pitch;
		even_field += field_pitch;
		odd_field += field_pitch;
	}
}

#endif







// Invert the temporal bands from all channels and pack the output pixels
void InvertInterlacedRow16sToYUV_scalar(PIXEL *lowpass[], PIXEL *highpass[], int num_channels,
								 uint8_t *output, int pitch, int output_width, int frame_width,
								 int chroma_offset, int format)
{
	uint8_t *even_field = output;
	uint8_t *odd_field = output + pitch;
	int column;


	// Check that the output pointers are properly aligned
	//assert(ISALIGNED16(even_ptr));
	//assert(ISALIGNED16(odd_ptr));

	// Start at the beginning of the row
	column = 0;


#if 1
	// Process the remaining portion of the row
	for (; column < output_width; column += 2)
	{
		int chroma_column = column / 2;
		int output_column = column * 2;
		int k0 = output_column;
		int k1 = output_column + 1;
		int k2 = output_column + 2;
		int k3 = output_column + 3;
		int low, high;
		int even, odd;

		if((format&0xffff) == COLOR_FORMAT_UYVY)
		{
			k0 = output_column + 1;
			k1 = output_column;
			k2 = output_column + 3;
			k3 = output_column + 2;
		}



		// Get the lowpass and highpass coefficients for the first luma value
		low = lowpass[0][column];
		high = highpass[0][column];

		// Reconstruct the luma in the even and odd rows
		odd = (low + high)>>1;
		even = (low - high)>>1;

#if (0 && DEBUG)
		// Suppress the luminance for debugging
		odd = 0;
		even = 0;
#endif
		// Store the luma values for the even and odd rows
#if STRICT_SATURATE
		odd_field[k0] = SATURATE_Y(odd);
		even_field[k0] = SATURATE_Y(even);
#else
		odd_field[k0] = (odd);
		even_field[k0] = (even);
#endif
		// Get the lowpass and highpass coefficients for the first chroma value
		// Note that the v chroma value is the second byte in the four tuple
		low = lowpass[2][chroma_column];
		high = highpass[2][chroma_column];

		// Reconstruct the chroma in the even and odd rows
		odd = (low + high)>>1;
		even = (low - high)>>1;

#if _ENCODE_CHROMA_OFFSET
		// Add the chroma offset the values for the even and odd rows
		odd += chroma_offset;
		even += chroma_offset;
#endif

#if (0 && DEBUG)
		// Suppress the chrominance for debugging
		odd = 128;
		even = 128;
#endif
		// Store the chroma values for the even and odd rows
#if STRICT_SATURATE
		odd_field[k1] = SATURATE_Cr(odd);
		even_field[k1] = SATURATE_Cr(even);
#else
		odd_field[k1] = (odd);
		even_field[k1] = (even);
#endif

		// Get the lowpass and highpass coefficients for the second luma value
		low = lowpass[0][column + 1];
		high = highpass[0][column + 1];

		// Reconstruct the luma in the even and odd rows
		odd = (low + high)>>1;
		even = (low - high)>>1;

#if (0 && DEBUG)
		// Suppress the luminance for debugging
		odd = 0;
		even = 0;
#endif
		// Store the luma values for the even and odd rows

#if STRICT_SATURATE
		odd_field[k2] = SATURATE_Y(odd);
		even_field[k2] = SATURATE_Y(even);
#else
		odd_field[k2] = (odd);
		even_field[k2] = (even);
#endif

		// Get the lowpass and highpass coefficients for the second chroma value
		// Note that the u chroma value is the fourth byte in the four tuple
		low = lowpass[1][chroma_column];
		high = highpass[1][chroma_column];

		// Reconstruct the chroma in the even and odd rows
		odd = (low + high)>>1;
		even = (low - high)>>1;

#if _ENCODE_CHROMA_OFFSET
		// Add the chroma offset the values for the even and odd rows
		odd += chroma_offset;
		even += chroma_offset;
#endif

#if (0 && DEBUG)
		// Suppress the chrominance for debugging
		odd = 128;
		even = 128;
#endif
		// Store the chroma values for the even and odd rows
#if STRICT_SATURATE
		odd_field[k3] = SATURATE_Cb(odd);
		even_field[k3] = SATURATE_Cb(even);
#else
		odd_field[k3] = (odd);
		even_field[k3] = (even);
#endif
	}

#else

	// Fill the remaining portion of the row with a debugging value
	for (; column < output_width; column += 2)
	{
		int chroma_column = column / 2;
		int output_column = column * 2;
		int k0 = output_column;
		int k1 = output_column + 1;
		int k2 = output_column + 2;
		int k3 = output_column + 3;
		int low, high;
		int even, odd;
		const int DEBUG_COLOR_LUMA  = 0;
		const int DEBUG_COLOR_CHROMA = 128;

		// Get the lowpass and highpass coefficients for the first luma value
		low = lowpass[0][column];
		high = highpass[0][column];

		// Reconstruct the luma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;
		odd_field[k0] = DEBUG_COLOR_LUMA;		//SATURATE_8U(odd);
		even_field[k0] = DEBUG_COLOR_LUMA;		//SATURATE_8U(even);

		// Get the lowpass and highpass coefficients for the first chroma value
		// Note that the v chroma value is the second byte in the four tuple
		low = lowpass[2][chroma_column];
		high = highpass[2][chroma_column];

		// Reconstruct the chroma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;
		odd_field[k1] = DEBUG_COLOR_CHROMA;		//SATURATE_8U(odd);
		even_field[k1] = DEBUG_COLOR_CHROMA;	//SATURATE_8U(even);

		// Get the lowpass and highpass coefficients for the second luma value
		low = lowpass[0][column + 1];
		high = highpass[0][column + 1];

		// Reconstruct the luma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;
		odd_field[k2] = DEBUG_COLOR_LUMA;		//SATURATE_8U(odd);
		even_field[k2] = DEBUG_COLOR_LUMA;		//SATURATE_8U(even);

		// Get the lowpass and highpass coefficients for the second chroma value
		// Note that the u chroma value is the fourth byte in the four tuple
		low = lowpass[1][chroma_column];
		high = highpass[1][chroma_column];

		// Reconstruct the chroma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;
		odd_field[k3] = DEBUG_COLOR_CHROMA;		//SATURATE_8U(odd);
		even_field[k3] = DEBUG_COLOR_CHROMA;	//SATURATE_8U(even);
	}
#endif

#if 0
	// Fill the rest of the row with background values
	for (; column < frame_width; column += 2)
	{
		int output_column = column * 2;
#if 1
		int k0 = output_column;
		int k1 = output_column + 1;
		int k2 = output_column + 2;
		int k3 = output_column + 3;

		even_field[k0] = COLOR_LUMA_BLACK;
		odd_field[k0] = COLOR_LUMA_BLACK;

		even_field[k1] = COLOR_CHROMA_ZERO;
		odd_field[k1] = COLOR_CHROMA_ZERO;

		even_field[k2] = COLOR_LUMA_BLACK;
		odd_field[k2] = COLOR_LUMA_BLACK;

		even_field[k3] = COLOR_CHROMA_ZERO;
		odd_field[k3] = COLOR_CHROMA_ZERO;
#else
		int i;

		for (i = 0; i < 4; i++) {
			even_field[output_column + i] = 0;
			odd_field[output_column + i] = 0;
		}
#endif
	}
#endif
}

void InvertInterlacedRow16sToYUV(PIXEL *lowpass[], PIXEL *highpass[], int num_channels, uint8_t *output, int pitch, int output_width, int frame_width, int chroma_offset, int format)
{
	g_cfhd_simd.invert_interlaced_row16s_to_yuv(lowpass, highpass, num_channels, output, pitch, output_width, frame_width, chroma_offset, format);
}



// Invert the temporal bands from all channels and pack the output pixels into YUV format (this routine is SSE2 only)
void InvertInterlacedRow16s10bitToYUV_scalar(PIXEL *lowpass[], PIXEL *highpass[], int num_channels,
									  uint8_t *output, int pitch, int output_width, int frame_width,
									  int chroma_offset)
{
	uint8_t *even_field = output;
	uint8_t *odd_field = even_field + pitch;
	int column;


	// This code assumes that there are three channels
	assert(num_channels == 3);


	// Check that the output pointers are properly aligned
	//assert(ISALIGNED16(even_ptr));
	//assert(ISALIGNED16(odd_ptr));

	// Start at the beginning of the row
	column = 0;


#if 1
	// Process the remaining portion of the row
	for (; column < output_width; column += 2)
	{
		int chroma_column = column / 2;
		int output_column = column * 2;
		int k0 = output_column;
		int k1 = output_column + 1;
		int k2 = output_column + 2;
		int k3 = output_column + 3;
		int low, high;
		int even, odd;

		// Get the lowpass and highpass coefficients for the first luma value
		low = lowpass[0][column];
		high = highpass[0][column];

		// Reconstruct the luma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;

#if (0 && DEBUG)
		// Suppress the luminance for debugging
		odd = 0;
		even = 0;
#endif
		// Reduce the output values to eight bits
		even >>= PRESCALE_V210_OUTPUT;
		odd >>= PRESCALE_V210_OUTPUT;

		if(odd > 255) odd = 255;
		if(even > 255) even = 255;
		if(odd < 0) odd = 0;
		if(even < 0) even = 0;

		// Store the luma values for the even and odd rows
		odd_field[k0] = SATURATE_Y(odd);
		even_field[k0] = SATURATE_Y(even);

		// Get the lowpass and highpass coefficients for the first chroma value
		// Note that the v chroma value is the second byte in the four tuple
		low = lowpass[2][chroma_column];
		high = highpass[2][chroma_column];

		// Reconstruct the chroma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;

#if _ENCODE_CHROMA_OFFSET
		// Add the chroma offset the values for the even and odd rows
		odd += chroma_offset;
		even += chroma_offset;
#endif

#if (0 && DEBUG)
		// Suppress the chrominance for debugging
		odd = 128;
		even = 128;
#endif
		// Reduce the output values to eight bits
		even >>= PRESCALE_V210_OUTPUT;
		odd >>= PRESCALE_V210_OUTPUT;

		if(odd > 255) odd = 255;
		if(even > 255) even = 255;
		if(odd < 0) odd = 0;
		if(even < 0) even = 0;

		// Store the chroma values for the even and odd rows
		odd_field[k1] = SATURATE_Cr(odd);
		even_field[k1] = SATURATE_Cr(even);

		// Get the lowpass and highpass coefficients for the second luma value
		low = lowpass[0][column + 1];
		high = highpass[0][column + 1];

		// Reconstruct the luma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;

#if (0 && DEBUG)
		// Suppress the luminance for debugging
		odd = 0;
		even = 0;
#endif
		// Reduce the output values to eight bits
		even >>= PRESCALE_V210_OUTPUT;
		odd >>= PRESCALE_V210_OUTPUT;

		if(odd > 255) odd = 255;
		if(even > 255) even = 255;
		if(odd < 0) odd = 0;
		if(even < 0) even = 0;

		// Store the luma values for the even and odd rows
		odd_field[k2] = SATURATE_Y(odd);
		even_field[k2] = SATURATE_Y(even);

		// Get the lowpass and highpass coefficients for the second chroma value
		// Note that the u chroma value is the fourth byte in the four tuple
		low = lowpass[1][chroma_column];
		high = highpass[1][chroma_column];

		// Reconstruct the chroma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;

#if _ENCODE_CHROMA_OFFSET
		// Add the chroma offset the values for the even and odd rows
		odd += chroma_offset;
		even += chroma_offset;
#endif

#if (0 && DEBUG)
		// Suppress the chrominance for debugging
		odd = 128;
		even = 128;
#endif
		// Reduce the output values to eight bits
		even >>= PRESCALE_V210_OUTPUT;
		odd >>= PRESCALE_V210_OUTPUT;

		if(odd > 255) odd = 255;
		if(even > 255) even = 255;
		if(odd < 0) odd = 0;
		if(even < 0) even = 0;

		// Store the chroma values for the even and odd rows
		odd_field[k3] = SATURATE_Cb(odd);
		even_field[k3] = SATURATE_Cb(even);
	}

#else

	// Fill the remaining portion of the row with a debugging value
	for (; column < output_width; column += 2)
	{
		int chroma_column = column / 2;
		int output_column = column * 2;
		int k0 = output_column;
		int k1 = output_column + 1;
		int k2 = output_column + 2;
		int k3 = output_column + 3;
		int low, high;
		int even, odd;
		const int DEBUG_COLOR_LUMA  = 0;
		const int DEBUG_COLOR_CHROMA = 128;

		// Get the lowpass and highpass coefficients for the first luma value
		low = lowpass[0][column];
		high = highpass[0][column];

		// Reconstruct the luma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;
		odd_field[k0] = DEBUG_COLOR_LUMA;		//SATURATE_8U(odd);
		even_field[k0] = DEBUG_COLOR_LUMA;		//SATURATE_8U(even);

		// Get the lowpass and highpass coefficients for the first chroma value
		// Note that the v chroma value is the second byte in the four tuple
		low = lowpass[2][chroma_column];
		high = highpass[2][chroma_column];

		// Reconstruct the chroma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;
		odd_field[k1] = DEBUG_COLOR_CHROMA;		//SATURATE_8U(odd);
		even_field[k1] = DEBUG_COLOR_CHROMA;	//SATURATE_8U(even);

		// Get the lowpass and highpass coefficients for the second luma value
		low = lowpass[0][column + 1];
		high = highpass[0][column + 1];

		// Reconstruct the luma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;
		odd_field[k2] = DEBUG_COLOR_LUMA;		//SATURATE_8U(odd);
		even_field[k2] = DEBUG_COLOR_LUMA;		//SATURATE_8U(even);

		// Get the lowpass and highpass coefficients for the second chroma value
		// Note that the u chroma value is the fourth byte in the four tuple
		low = lowpass[1][chroma_column];
		high = highpass[1][chroma_column];

		// Reconstruct the chroma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;
		odd_field[k3] = DEBUG_COLOR_CHROMA;		//SATURATE_8U(odd);
		even_field[k3] = DEBUG_COLOR_CHROMA;	//SATURATE_8U(even);
	}
#endif

#if 0
	// Fill the rest of the row with background values
	for (; column < frame_width; column += 2)
	{
		int output_column = column * 2;
#if 1
		int k0 = output_column;
		int k1 = output_column + 1;
		int k2 = output_column + 2;
		int k3 = output_column + 3;

		even_field[k0] = COLOR_LUMA_BLACK;
		odd_field[k0] = COLOR_LUMA_BLACK;

		even_field[k1] = COLOR_CHROMA_ZERO;
		odd_field[k1] = COLOR_CHROMA_ZERO;

		even_field[k2] = COLOR_LUMA_BLACK;
		odd_field[k2] = COLOR_LUMA_BLACK;

		even_field[k3] = COLOR_CHROMA_ZERO;
		odd_field[k3] = COLOR_CHROMA_ZERO;
#else
		int i;

		for (i = 0; i < 4; i++) {
			even_field[output_column + i] = 0;
			odd_field[output_column + i] = 0;
		}
#endif
	}
#endif
}

void InvertInterlacedRow16s10bitToYUV(PIXEL *lowpass[], PIXEL *highpass[], int num_channels, uint8_t *output, int pitch, int output_width, int frame_width, int chroma_offset)
{
	g_cfhd_simd.invert_interlaced_row16s10bit_to_yuv(lowpass, highpass, num_channels, output, pitch, output_width, frame_width, chroma_offset);
}

// Invert the temporal bands from all channels and pack the output pixels into UYVY format (this routine is SSE2 only)
void InvertInterlacedRow16s10bitToUYVY_scalar(PIXEL *lowpass[], PIXEL *highpass[], int num_channels,
									   uint8_t *output, int pitch, int output_width, int frame_width,
									   int chroma_offset)
{
	uint8_t *even_field = output;
	uint8_t *odd_field = even_field + pitch;
	int column;


	// This code assumes that there are three channels
	assert(num_channels == 3);


	// Check that the output pointers are properly aligned
	//assert(ISALIGNED16(even_ptr));
	//assert(ISALIGNED16(odd_ptr));

	// Start at the beginning of the row
	column = 0;


#if 1
	// Process the remaining portion of the row
	for (; column < output_width; column += 2)
	{
		int chroma_column = column / 2;
		int output_column = column * 2;
#if 0
		int k0 = output_column;
		int k1 = output_column + 1;
		int k2 = output_column + 2;
		int k3 = output_column + 3;
#else
		int k0 = output_column + 1;
		int k1 = output_column + 0;
		int k2 = output_column + 3;
		int k3 = output_column + 2;
#endif
		int low, high;
		int even, odd;

		// Get the lowpass and highpass coefficients for the first luma value
		low = lowpass[0][column];
		high = highpass[0][column];

		// Reconstruct the luma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;

#if (0 && DEBUG)
		// Suppress the luminance for debugging
		odd = 0;
		even = 0;
#endif
		// Reduce the output values to eight bits
		even >>= PRESCALE_V210_OUTPUT;
		odd >>= PRESCALE_V210_OUTPUT;

		if(odd > 255) odd = 255;
		if(even > 255) even = 255;
		if(odd < 0) odd = 0;
		if(even < 0) even = 0;

		// Store the luma values for the even and odd rows
		odd_field[k0] = SATURATE_Y(odd);
		even_field[k0] = SATURATE_Y(even);

		// Get the lowpass and highpass coefficients for the first chroma value
		// Note that the v chroma value is the second byte in the four tuple
		low = lowpass[2][chroma_column];
		high = highpass[2][chroma_column];

		// Reconstruct the chroma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;

#if _ENCODE_CHROMA_OFFSET
		// Add the chroma offset the values for the even and odd rows
		odd += chroma_offset;
		even += chroma_offset;
#endif

#if (0 && DEBUG)
		// Suppress the chrominance for debugging
		odd = 128;
		even = 128;
#endif
		// Reduce the output values to eight bits
		even >>= PRESCALE_V210_OUTPUT;
		odd >>= PRESCALE_V210_OUTPUT;

		if(odd > 255) odd = 255;
		if(even > 255) even = 255;
		if(odd < 0) odd = 0;
		if(even < 0) even = 0;

		// Store the chroma values for the even and odd rows
		odd_field[k1] = SATURATE_Cr(odd);
		even_field[k1] = SATURATE_Cr(even);

		// Get the lowpass and highpass coefficients for the second luma value
		low = lowpass[0][column + 1];
		high = highpass[0][column + 1];

		// Reconstruct the luma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;

#if (0 && DEBUG)
		// Suppress the luminance for debugging
		odd = 0;
		even = 0;
#endif
		// Reduce the output values to eight bits
		even >>= PRESCALE_V210_OUTPUT;
		odd >>= PRESCALE_V210_OUTPUT;

		if(odd > 255) odd = 255;
		if(even > 255) even = 255;
		if(odd < 0) odd = 0;
		if(even < 0) even = 0;

		// Store the luma values for the even and odd rows
		odd_field[k2] = SATURATE_Y(odd);
		even_field[k2] = SATURATE_Y(even);

		// Get the lowpass and highpass coefficients for the second chroma value
		// Note that the u chroma value is the fourth byte in the four tuple
		low = lowpass[1][chroma_column];
		high = highpass[1][chroma_column];

		// Reconstruct the chroma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;

#if _ENCODE_CHROMA_OFFSET
		// Add the chroma offset the values for the even and odd rows
		odd += chroma_offset;
		even += chroma_offset;
#endif

#if (0 && DEBUG)
		// Suppress the chrominance for debugging
		odd = 128;
		even = 128;
#endif
		// Reduce the output values to eight bits
		even >>= PRESCALE_V210_OUTPUT;
		odd >>= PRESCALE_V210_OUTPUT;

		if(odd > 255) odd = 255;
		if(even > 255) even = 255;
		if(odd < 0) odd = 0;
		if(even < 0) even = 0;

		// Store the chroma values for the even and odd rows
		odd_field[k3] = SATURATE_Cb(odd);
		even_field[k3] = SATURATE_Cb(even);
	}

#else

	// Fill the remaining portion of the row with a debugging value
	for (; column < output_width; column += 2)
	{
		int chroma_column = column / 2;
		int output_column = column * 2;
		int k0 = output_column;
		int k1 = output_column + 1;
		int k2 = output_column + 2;
		int k3 = output_column + 3;
		int low, high;
		int even, odd;
		const int DEBUG_COLOR_LUMA  = 0;
		const int DEBUG_COLOR_CHROMA = 128;

		// Get the lowpass and highpass coefficients for the first luma value
		low = lowpass[0][column];
		high = highpass[0][column];

		// Reconstruct the luma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;
		odd_field[k0] = DEBUG_COLOR_LUMA;		//SATURATE_8U(odd);
		even_field[k0] = DEBUG_COLOR_LUMA;		//SATURATE_8U(even);

		// Get the lowpass and highpass coefficients for the first chroma value
		// Note that the v chroma value is the second byte in the four tuple
		low = lowpass[2][chroma_column];
		high = highpass[2][chroma_column];

		// Reconstruct the chroma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;
		odd_field[k1] = DEBUG_COLOR_CHROMA;		//SATURATE_8U(odd);
		even_field[k1] = DEBUG_COLOR_CHROMA;	//SATURATE_8U(even);

		// Get the lowpass and highpass coefficients for the second luma value
		low = lowpass[0][column + 1];
		high = highpass[0][column + 1];

		// Reconstruct the luma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;
		odd_field[k2] = DEBUG_COLOR_LUMA;		//SATURATE_8U(odd);
		even_field[k2] = DEBUG_COLOR_LUMA;		//SATURATE_8U(even);

		// Get the lowpass and highpass coefficients for the second chroma value
		// Note that the u chroma value is the fourth byte in the four tuple
		low = lowpass[1][chroma_column];
		high = highpass[1][chroma_column];

		// Reconstruct the chroma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;
		odd_field[k3] = DEBUG_COLOR_CHROMA;		//SATURATE_8U(odd);
		even_field[k3] = DEBUG_COLOR_CHROMA;	//SATURATE_8U(even);
	}
#endif

#if 0
	// Fill the rest of the row with background values
	for (; column < frame_width; column += 2)
	{
		int output_column = column * 2;
#if 1
#if 0
		int k0 = output_column;
		int k1 = output_column + 1;
		int k2 = output_column + 2;
		int k3 = output_column + 3;
#else
		int k0 = output_column + 1;
		int k1 = output_column + 0;
		int k2 = output_column + 3;
		int k3 = output_column + 2;
#endif

		even_field[k0] = COLOR_LUMA_BLACK;
		odd_field[k0] = COLOR_LUMA_BLACK;

		even_field[k1] = COLOR_CHROMA_ZERO;
		odd_field[k1] = COLOR_CHROMA_ZERO;

		even_field[k2] = COLOR_LUMA_BLACK;
		odd_field[k2] = COLOR_LUMA_BLACK;

		even_field[k3] = COLOR_CHROMA_ZERO;
		odd_field[k3] = COLOR_CHROMA_ZERO;
#else
		int i;

		for (i = 0; i < 4; i++) {
			even_field[output_column + i] = 0;
			odd_field[output_column + i] = 0;
		}
#endif
	}
#endif
}

void InvertInterlacedRow16s10bitToUYVY(PIXEL *lowpass[], PIXEL *highpass[], int num_channels, uint8_t *output, int pitch, int output_width, int frame_width, int chroma_offset)
{
	g_cfhd_simd.invert_interlaced_row16s10bit_to_uyvy(lowpass, highpass, num_channels, output, pitch, output_width, frame_width, chroma_offset);
}








/***SSE2 Only***/

// Invert the temporal bands from one channel and output sixteen bit pixels
void InvertInterlacedRow16sToRow16u_scalar(PIXEL *lowpass, PIXEL *highpass,
									PIXEL16U *output, int pitch, int output_width,
									int frame_width, int chroma_offset, int precision)
{
	PIXEL *even_field = (PIXEL *)output;
	PIXEL *odd_field = even_field + pitch/sizeof(PIXEL);

	// Compute the shift required to scale the results to sixteen bits
	int scale = (precision == CODEC_PRECISION_8BIT) ? 8 : 6;


	// Start at the beginning of the row
	int column = 0;


	if(precision == CODEC_PRECISION_8BIT)
	{
		// Process the remaining portion of the row
		for (; column < output_width; column++)
		{
			int low, high;
			int even, odd;

			// Get the lowpass and highpass coefficients
			low = lowpass[column];
			high = highpass[column];

			// Reconstruct the luma in the even and odd rows
			even = (low - high)/2;
			odd = (low + high)/2;

			if(even < 0) even = 0;
			if(even > 255) even = 255;
			if(odd < 0) odd = 0;
			if(odd > 255) odd = 255;

			// Scale the output values to the full 16-bit range
			even <<= scale;
			odd <<= scale;

			// Store the output values for the even and odd rows
			even_field[column] = even;
			odd_field[column] = odd;
		}
	}
	else
	{
		// Process the remaining portion of the row
		for (; column < output_width; column++)
		{
			int low, high;
			int even, odd;

			// Get the lowpass and highpass coefficients
			low = lowpass[column];
			high = highpass[column];

			// Reconstruct the luma in the even and odd rows
			even = (low - high)/2;
			odd = (low + high)/2;

			if(even < 0) even = 0;
			if(even > 1023) even = 1023;
			if(odd < 0) odd = 0;
			if(odd > 1023) odd = 1023;

			// Scale the output values to the full 16-bit range
			even <<= scale;
			odd <<= scale;

			// Store the output values for the even and odd rows
			even_field[column] = even;
			odd_field[column] = odd;
		}	}
}

void InvertInterlacedRow16sToRow16u(PIXEL *lowpass, PIXEL *highpass, PIXEL16U *output, int pitch, int output_width, int frame_width, int chroma_offset, int precision)
{
	g_cfhd_simd.invert_interlaced_row16s_to_row16u(lowpass, highpass, output, pitch, output_width, frame_width, chroma_offset, precision);
}


static unsigned int g_seed = 1;

//Used to seed the generator.
/*inline*/ void fast_srand( int seed )
{
   g_seed = seed;
}


//fastrand routine returns one integer, similar output value range as C lib.
/*inline*/ int fast_rand()
{
   g_seed = (214013*g_seed+2531011);
   return (g_seed>>16)&0x7FFF;
}








// Invert the temporal bands from all channels and pack the output pixels
void InvertInterlacedRow16s_scalar(PIXEL *lowpass[], PIXEL *highpass[], int num_channels,
							uint8_t *output, int pitch, int output_width, int frame_width,
							char *buffer, size_t buffer_size,
							int format, int colorspace, int chroma_offset, int precision, int row)
{
	size_t row_size = abs(pitch);
	int shift = precision - 8;

	uint8_t *even_field = (uint8_t *)buffer;
	uint8_t *odd_field = even_field + row_size * (precision == 8 ? 1 : 2);

	uint8_t *even_output = output;
	uint8_t *odd_output = even_output + pitch;

	int column;


	// This code assumes that there are three channels
	assert(num_channels == 3);


	// Check that the output pointers are properly aligned
	//assert(ISALIGNED16(even_ptr));
	//assert(ISALIGNED16(odd_ptr));

	// Must have enough space for two rows of pixels (four bytes per RGBA pixel)
	//assert(buffer_size >= 4 * frame_width);
	assert(buffer_size >= 4 * row_size);

	// Start at the beginning of the row
	column = 0;


#if 1
	{
		int offset = 0;

		// Process the remaining portion of the row
		for (; column < output_width; column += 2)
		{
			int chroma_column = column / 2;
			int output_column = column * 2;
			int k0 = output_column;
			int k1 = output_column + 1;
			int k2 = output_column + 2;
			int k3 = output_column + 3;
			int low, high;
			int even, odd;

			// Get the lowpass and highpass coefficients for the first luma value
			low = lowpass[0][column];
			high = highpass[0][column];

			// Reconstruct the luma in the even and odd rows
			odd = (low + high + offset)>>(1+shift);
			even = (low - high + offset)>>(1+shift);

	#if (0 && DEBUG)
			// Suppress the luminance for debugging
			odd = 0;
			even = 0;
	#endif
			// Store the luma values for the even and odd rows
			if(odd < 16) odd = 16; else if(odd>235) odd = 235;
			if(even < 16) even = 16; else if(even>235) even = 235;
			odd_field[k0] = odd;//SATURATE_8U(odd);
			even_field[k0] = even;//SATURATE_8U(even);

			// Get the lowpass and highpass coefficients for the first chroma value
			// Note that the v chroma value is the second byte in the four tuple
			low = lowpass[2][chroma_column];
			high = highpass[2][chroma_column];

			// Reconstruct the chroma in the even and odd rows
			odd = (low + high + offset)>>(1+shift);
			even = (low - high + offset)>>(1+shift);

	#if _ENCODE_CHROMA_OFFSET
			// Add the chroma offset the values for the even and odd rows
			odd += chroma_offset;
			even += chroma_offset;
	#endif

	#if (0 && DEBUG)
			// Suppress the chrominance for debugging
			odd = 128;
			even = 128;
	#endif
			// Store the chroma values for the even and odd rows
			if(odd < 16) odd = 16; else if(odd>240) odd = 240;
			if(even < 16) even = 16; else if(even>240) even = 240;
			odd_field[k1] = odd;//SATURATE_8U(odd);
			even_field[k1] = even;//SATURATE_8U(even);

			// Get the lowpass and highpass coefficients for the second luma value
			low = lowpass[0][column + 1];
			high = highpass[0][column + 1];

			// Reconstruct the luma in the even and odd rows
			odd = (low + high + offset)>>(1+shift);
			even = (low - high + offset)>>(1+shift);

	#if (0 && DEBUG)
			// Suppress the luminance for debugging
			odd = 0;
			even = 0;
	#endif
			// Store the luma values for the even and odd rows
			if(odd < 16) odd = 16; else if(odd>235) odd = 235;
			if(even < 16) even = 16; else if(even>235) even = 235;
			odd_field[k2] = odd;//SATURATE_8U(odd);
			even_field[k2] = even;//SATURATE_8U(even);

			// Get the lowpass and highpass coefficients for the second chroma value
			// Note that the u chroma value is the fourth byte in the four tuple
			low = lowpass[1][chroma_column];
			high = highpass[1][chroma_column];

			// Reconstruct the chroma in the even and odd rows
			odd = (low + high + offset)>>(1+shift);
			even = (low - high + offset)>>(1+shift);

	#if _ENCODE_CHROMA_OFFSET
			// Add the chroma offset the values for the even and odd rows
			odd += chroma_offset;
			even += chroma_offset;
	#endif

	#if (0 && DEBUG)
			// Suppress the chrominance for debugging
			odd = 128;
			even = 128;
	#endif
			// Store the chroma values for the even and odd rows
			if(odd < 16) odd = 16; else if(odd>240) odd = 240;
			if(even < 16) even = 16; else if(even>240) even = 240;
			odd_field[k3] = odd;//SATURATE_8U(odd);
			even_field[k3] = even;//SATURATE_8U(even);
		}
	}

#else

	// Fill the remaining portion of the row with a debugging value
	for (; column < output_width; column += 2)
	{
		int chroma_column = column / 2;
		int output_column = column * 2;
		int k0 = output_column;
		int k1 = output_column + 1;
		int k2 = output_column + 2;
		int k3 = output_column + 3;
		int low, high;
		int even, odd;
		const int DEBUG_COLOR_LUMA  = 0;
		const int DEBUG_COLOR_CHROMA = 128;

		// Get the lowpass and highpass coefficients for the first luma value
		low = lowpass[0][column];
		high = highpass[0][column];

		// Reconstruct the luma in the even and odd rows
		odd = (low + high)>>(1+shift);
		even = (low - high)>>(1+shift);
		odd_field[k0] = DEBUG_COLOR_LUMA;		//SATURATE_8U(odd);
		even_field[k0] = DEBUG_COLOR_LUMA;		//SATURATE_8U(even);

		// Get the lowpass and highpass coefficients for the first chroma value
		// Note that the v chroma value is the second byte in the four tuple
		low = lowpass[2][chroma_column];
		high = highpass[2][chroma_column];

		// Reconstruct the chroma in the even and odd rows
		odd = (low + high)>>(1+shift);
		even = (low - high)>>(1+shift);
		odd_field[k1] = DEBUG_COLOR_CHROMA;		//SATURATE_8U(odd);
		even_field[k1] = DEBUG_COLOR_CHROMA;	//SATURATE_8U(even);

		// Get the lowpass and highpass coefficients for the second luma value
		low = lowpass[0][column + 1];
		high = highpass[0][column + 1];

		// Reconstruct the luma in the even and odd rows
		odd = (low + high)>>(1+shift);
		even = (low - high)>>(1+shift);
		odd_field[k2] = DEBUG_COLOR_LUMA;		//SATURATE_8U(odd);
		even_field[k2] = DEBUG_COLOR_LUMA;		//SATURATE_8U(even);

		// Get the lowpass and highpass coefficients for the second chroma value
		// Note that the u chroma value is the fourth byte in the four tuple
		low = lowpass[1][chroma_column];
		high = highpass[1][chroma_column];

		// Reconstruct the chroma in the even and odd rows
		odd = (low + high)>>(1+shift);
		even = (low - high)>>(1+shift);
		odd_field[k3] = DEBUG_COLOR_CHROMA;		//SATURATE_8U(odd);
		even_field[k3] = DEBUG_COLOR_CHROMA;	//SATURATE_8U(even);
	}
#endif

#if 0
	// Fill the rest of the row with background values
	for (; column < frame_width; column += 2)
	{
		int output_column = column * 2;
#if 1
		int k0 = output_column;
		int k1 = output_column + 1;
		int k2 = output_column + 2;
		int k3 = output_column + 3;

		even_field[k0] = COLOR_LUMA_BLACK;
		odd_field[k0] = COLOR_LUMA_BLACK;

		even_field[k1] = COLOR_CHROMA_ZERO;
		odd_field[k1] = COLOR_CHROMA_ZERO;

		even_field[k2] = COLOR_LUMA_BLACK;
		odd_field[k2] = COLOR_LUMA_BLACK;

		even_field[k3] = COLOR_CHROMA_ZERO;
		odd_field[k3] = COLOR_CHROMA_ZERO;
#else
		int i;

		for (i = 0; i < 4; i++) {
			even_field[output_column + i] = 0;
			odd_field[output_column + i] = 0;
		}
#endif
	}
#endif

	// Convert the even and odd rows of YUV to the specified color
	STOP(tk_inverse);
	ConvertRowYUYV(even_field, even_output, frame_width, format, colorspace, precision);
	ConvertRowYUYV(odd_field, odd_output, frame_width, format, colorspace, precision);
	START(tk_inverse);
}

void InvertInterlacedRow16s(PIXEL *lowpass[], PIXEL *highpass[], int num_channels, uint8_t *output, int pitch, int output_width, int frame_width, char *buffer, size_t buffer_size, int format, int colorspace, int chroma_offset, int precision, int row)
{
	g_cfhd_simd.invert_interlaced_row16s(lowpass, highpass, num_channels, output, pitch, output_width, frame_width, buffer, buffer_size, format, colorspace, chroma_offset, precision, row);
}



// This routine is SSE2 only
// Invert the temporal bands from all channels and pack the output pixels
void InvertInterlacedRow16sToV210_scalar(PIXEL *lowpass[], PIXEL *highpass[], int num_channels,
								  uint8_t *output, int pitch, int output_width, int frame_width,
								  char *buffer, size_t buffer_size, int format, int chroma_offset, int precision)
{
	int row_size = abs(pitch) * sizeof(PIXEL);
	int shift = 10 - precision;

	// Allocate field buffers large enough for the end of row processing required for v210
	PIXEL *even_field = (PIXEL *)buffer;
	PIXEL *odd_field = (PIXEL *)(even_field + row_size);

	uint8_t *even_output = output;
	uint8_t *odd_output = output + pitch;

	int column;


	// This code assumes that there are three channels
	assert(num_channels == 3);


	// Check that the output pointers are properly aligned
	//assert(ISALIGNED16(even_ptr));
	//assert(ISALIGNED16(odd_ptr));

	// Must have enough space for two rows of pixels (four bytes per RGBA pixel)
	//assert(buffer_size >= 4 * frame_width);
//	assert(buffer_size >= 2 * row_size);

	// Start at the beginning of the row
	column = 0;


#if 1
	// Process the remaining portion of the row
	for (; column < output_width; column += 2)
	{
		int chroma_column = column / 2;
		int output_column = column * 2;
		int k0 = output_column;
		int k1 = output_column + 1;
		int k2 = output_column + 2;
		int k3 = output_column + 3;
		int low, high;
		int even, odd;

		// Get the lowpass and highpass coefficients for the first luma value
		low = lowpass[0][column];
		high = highpass[0][column];

		// Reconstruct the luma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;

		odd <<= shift;
		even <<= shift;

#if (0 && DEBUG)
		// Suppress the luminance for debugging
		odd = 0;
		even = 0;
#endif
		// Store the luma values for the even and odd rows
		odd_field[k0] = SATURATE_LUMA(odd);
		even_field[k0] = SATURATE_LUMA(even);

		// Get the lowpass and highpass coefficients for the first chroma value
		// Note that the v chroma value is the second byte in the four tuple
		low = lowpass[2][chroma_column];
		high = highpass[2][chroma_column];

		// Reconstruct the chroma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;

		odd <<= shift;
		even <<= shift;

#if _ENCODE_CHROMA_OFFSET
		// Add the chroma offset the values for the even and odd rows
		odd += chroma_offset;
		even += chroma_offset;
#endif

#if (0 && DEBUG)
		// Suppress the chrominance for debugging
		odd = 128;
		even = 128;
#endif
		// Store the chroma values for the even and odd rows
		odd_field[k1] = SATURATE_CHROMA(odd);
		even_field[k1] = SATURATE_CHROMA(even);

		// Get the lowpass and highpass coefficients for the second luma value
		low = lowpass[0][column + 1];
		high = highpass[0][column + 1];

		// Reconstruct the luma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;

		odd <<= shift;
		even <<= shift;

#if (0 && DEBUG)
		// Suppress the luminance for debugging
		odd = 0;
		even = 0;
#endif
		// Store the luma values for the even and odd rows
		odd_field[k2] = SATURATE_LUMA(odd);
		even_field[k2] = SATURATE_LUMA(even);

		// Get the lowpass and highpass coefficients for the second chroma value
		// Note that the u chroma value is the fourth byte in the four tuple
		low = lowpass[1][chroma_column];
		high = highpass[1][chroma_column];

		// Reconstruct the chroma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;

		odd <<= shift;
		even <<= shift;

#if _ENCODE_CHROMA_OFFSET
		// Add the chroma offset the values for the even and odd rows
		odd += chroma_offset;
		even += chroma_offset;
#endif

#if (0 && DEBUG)
		// Suppress the chrominance for debugging
		odd = 128;
		even = 128;
#endif
		// Store the chroma values for the even and odd rows
		odd_field[k3] = SATURATE_CHROMA(odd);
		even_field[k3] = SATURATE_CHROMA(even);
	}

#else

	// Fill the remaining portion of the row with a debugging value
	for (; column < output_width; column += 2)
	{
		int chroma_column = column / 2;
		int output_column = column * 2;
		int k0 = output_column;
		int k1 = output_column + 1;
		int k2 = output_column + 2;
		int k3 = output_column + 3;
		int low, high;
		int even, odd;
		const int DEBUG_COLOR_LUMA  = 0;
		const int DEBUG_COLOR_CHROMA = 128;

		// Get the lowpass and highpass coefficients for the first luma value
		low = lowpass[0][column];
		high = highpass[0][column];

		// Reconstruct the luma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;

		odd <<= shift;
		even <<= shift;

		odd_field[k0] = DEBUG_COLOR_LUMA;		//SATURATE_8U(odd);
		even_field[k0] = DEBUG_COLOR_LUMA;		//SATURATE_8U(even);

		// Get the lowpass and highpass coefficients for the first chroma value
		// Note that the v chroma value is the second byte in the four tuple
		low = lowpass[2][chroma_column];
		high = highpass[2][chroma_column];

		// Reconstruct the chroma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;

		odd <<= shift;
		even <<= shift;

		odd_field[k1] = DEBUG_COLOR_CHROMA;		//SATURATE_8U(odd);
		even_field[k1] = DEBUG_COLOR_CHROMA;	//SATURATE_8U(even);

		// Get the lowpass and highpass coefficients for the second luma value
		low = lowpass[0][column + 1];
		high = highpass[0][column + 1];

		// Reconstruct the luma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;

		odd <<= shift;
		even <<= shift;

		odd_field[k2] = DEBUG_COLOR_LUMA;		//SATURATE_8U(odd);
		even_field[k2] = DEBUG_COLOR_LUMA;		//SATURATE_8U(even);

		// Get the lowpass and highpass coefficients for the second chroma value
		// Note that the u chroma value is the fourth byte in the four tuple
		low = lowpass[1][chroma_column];
		high = highpass[1][chroma_column];

		// Reconstruct the chroma in the even and odd rows
		odd = (low + high)/2;
		even = (low - high)/2;

		odd <<= shift;
		even <<= shift;

		odd_field[k3] = DEBUG_COLOR_CHROMA;		//SATURATE_8U(odd);
		even_field[k3] = DEBUG_COLOR_CHROMA;	//SATURATE_8U(even);
	}
#endif

	// Convert the even and odd rows into V210 pixels
	STOP(tk_inverse);


//#if BUILD_PROSPECT
	if(format == DECODED_FORMAT_V210)
	{
		// Adjust the frame width to fill the row (the v210 loop requires six pixels per iteration)
		frame_width = (3 * pitch )/8;
		assert(frame_width >= output_width);

		ConvertYUV16sRowToV210(even_field, even_output, frame_width);
		ConvertYUV16sRowToV210(odd_field, odd_output, frame_width);
	}
	else if(format == DECODED_FORMAT_YU64)
	{
		ConvertYUV16sRowToYU64(even_field, even_output, frame_width);
		ConvertYUV16sRowToYU64(odd_field, odd_output, frame_width);
	}
//#endif

	START(tk_inverse);
}

void InvertInterlacedRow16sToV210(PIXEL *lowpass[], PIXEL *highpass[], int num_channels, uint8_t *output, int pitch, int output_width, int frame_width, char *buffer, size_t buffer_size, int format, int chroma_offset, int precision)
{
	g_cfhd_simd.invert_interlaced_row16s_to_v210(lowpass, highpass, num_channels, output, pitch, output_width, frame_width, buffer, buffer_size, format, chroma_offset, precision);
}


// Invert the temporal bands from all channels and pack the output pixels
void InvertInterlacedRow8sToYUV(PIXEL8S *lowpass[], PIXEL8S *highpass[], int num_channels,
								uint8_t *output, int pitch, int output_width, int frame_width)
{
	// Need to implement this routine for 8-bit decoding

#if _DECODE_LOWPASS_16S

#else
#error Have not implemented 8-bit lowpass coefficients
#endif
}



// Invert the temporal transform between two images of 16-bit signed pixels
void InvertTemporal16s8sTo16s_scalar(PIXEL *lowpass, int lowpass_quantization, int lowpass_pitch,
							  PIXEL8S *highpass, int highpass_quantization, int highpass_pitch,
							  PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, ROI roi)
{
	int column_step = 16;	// Number of elements processed per column iteration
	int post_column;		// Column where end of row processing begins
	int row, column;

	//PIXEL *field1ptr = field1;
	//PIXEL *field2ptr = field2;

	// Convert pitch to units of pixels
	pitch1 /= sizeof(PIXEL);
	pitch2 /= sizeof(PIXEL);
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL8S);

	// Processing loops may require an integral number of eight word blocks
	//assert((roi.width % 16) == 0);

	// Compute the column where end of row processing must begin
	post_column = roi.width - (roi.width % column_step);

	// Process a pair of rows from each field
	for (row = 0; row < roi.height; row++)
	{
		column = 0;


		// Handle end of row processing for the remaining columns
		for (; column < roi.width; column++) {
			// Get the lowpass and highpass coefficients
			PIXEL low = lowpass[column];
			PIXEL high = highpass[column] * highpass_quantization;

			// Reconstruct the pixels in the even and odd rows
			field1[column] = (low - high)/2;
			field2[column] = (low + high)/2;
			//field1[column] = (low - high);
			//field2[column] = (low + high);
		}

		// Advance to the next input and output rows
		field1 += pitch1;
		field2 += pitch2;
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
	}
}

void InvertTemporal16s8sTo16s(PIXEL *lowpass, int lowpass_quantization, int lowpass_pitch, PIXEL8S *highpass, int highpass_quantization, int highpass_pitch, PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, ROI roi)
{
	g_cfhd_simd.invert_temporal16s8s_to16s(lowpass, lowpass_quantization, lowpass_pitch, highpass, highpass_quantization, highpass_pitch, field1, pitch1, field2, pitch2, roi);
}








// Invert the temporal transform between two images of 16-bit signed pixels
// and dequantize the results
void InvertTemporalQuant16s_scalar(PIXEL *lowpass, int lowpass_quantization, int lowpass_pitch,
							PIXEL *highpass, int highpass_quantization, int highpass_pitch,
							PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, ROI roi,
							PIXEL *buffer, size_t buffer_size, int precision)
{
	int column_step = 40;	// Number of elements processed per column iteration
	int post_column;		// Column where end of row processing begins
	//PIXEL *field1ptr = field1;
	//PIXEL *field2ptr = field2;
	int width = roi.width;
	int row, column;

	// Length of the row in bytes
	const int row_size = width * sizeof(PIXEL);

	// Compute the cache line size for the prefetch cache
	const size_t prefetch_size = 2 * _CACHE_LINE_SIZE;

	// The distance (in bytes) for prefetching the next block of input data
	const size_t prefetch_offset = 1 * ALIGN(row_size, prefetch_size);

	// Convert pitch to units of pixels
	pitch1 /= sizeof(PIXEL);
	pitch2 /= sizeof(PIXEL);
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL);

	// Processing loops may require an integral number of eight word blocks
	//assert((roi.width % 16) == 0);

	// Compute the column where end of row processing must begin
	post_column = width - (width % column_step);

	// Process a pair of rows from each field
	for (row = 0; row < roi.height; row++)
	{
		// Start at the left column
		column = 0;


		// Handle end of row processing for the remaining columns
		if(precision == 8)
		{
			for (; column < width; column++) {
				// Get the lowpass and highpass coefficients
				PIXEL low = lowpass[column];
				PIXEL high = highpass[column];

				// Reconstruct the pixels in the even and odd rows
				field1[column] = (low - high)>>1;
				field2[column] = (low + high
#if !LOSSLESS //This fixes luma/chroma offsets between A & B frames in a GOP.
				+ ((column+row) & 1)
#endif
				)>>1;
				//field1[column] = (low - high);
				//field2[column] = (low + high);
			}
		}
		else
		{
			for (; column < width; column++) {
				// Get the lowpass and highpass coefficients
				PIXEL low = lowpass[column];
				PIXEL high = highpass[column];

				// Reconstruct the pixels in the even and odd rows
				field1[column] = (low - high)>>1;
				field2[column] = (low + high)>>1;
				//field1[column] = (low - high);
				//field2[column] = (low + high);
			}
		}

		// Advance to the next input and output rows
		field1 += pitch1;
		field2 += pitch2;
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
	}
}

void InvertTemporalQuant16s(PIXEL *lowpass, int lowpass_quantization, int lowpass_pitch, PIXEL *highpass, int highpass_quantization, int highpass_pitch, PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, ROI roi, PIXEL *buffer, size_t buffer_size, int precision)
{
	g_cfhd_simd.invert_temporal_quant16s(lowpass, lowpass_quantization, lowpass_pitch, highpass, highpass_quantization, highpass_pitch, field1, pitch1, field2, pitch2, roi, buffer, buffer_size, precision);
}









// Invert the temporal transform between two images of 16-bit signed pixels
// Version optimized for the integer SSE2 instructions of the Pentium 4
void InvertTemporalQuant16s8sTo16s_scalar(PIXEL *lowpass, int lowpass_quantization, int lowpass_pitch,
								   PIXEL8S *highpass, int highpass_quantization, int highpass_pitch,
								   PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, ROI roi,
								   PIXEL *buffer, size_t buffer_size)
{
	int column_step = 8;	// Number of elements processed per column iteration
	int post_column;		// Column where end of row processing begins
	//PIXEL *field1ptr = field1;
	//PIXEL *field2ptr = field2;
	PIXEL *highline = buffer;
	int width = roi.width;
	int row, column;

	// Check that the buffer is large enough for dequantizing the highpass coefficients
	assert(buffer_size >= (width * sizeof(PIXEL)));

	// Convert pitch to units of pixels
	pitch1 /= sizeof(PIXEL);
	pitch2 /= sizeof(PIXEL);
	lowpass_pitch /= sizeof(PIXEL);
	highpass_pitch /= sizeof(PIXEL8S);

	// Processing loops may require an integral number of eight word blocks
	//assert((roi.width % 16) == 0);

	// Compute the column where end of row processing must begin
	post_column = width - (width % column_step);

	// Process a pair of rows from each field
	for (row = 0; row < roi.height; row++)
	{

		// Undo quantization for one highpass row
		DequantizeBandRow(highpass, width, highpass_quantization, highline);

		column = 0;


		// Handle end of row processing for the remaining columns
		for (; column < width; column++) {
			// Get the lowpass and highpass coefficients
			PIXEL low = lowpass[column];
			PIXEL high = highline[column];

			// Reconstruct the pixels in the even and odd rows
			field1[column] = (low - high)/2;
			field2[column] = (low + high)/2;
			//field1[column] = (low - high);
			//field2[column] = (low + high);
		}

		// Advance to the next input and output rows
		field1 += pitch1;
		field2 += pitch2;
		lowpass += lowpass_pitch;
		highpass += highpass_pitch;
	}

	////_mm_empty();
}

void InvertTemporalQuant16s8sTo16s(PIXEL *lowpass, int lowpass_quantization, int lowpass_pitch, PIXEL8S *highpass, int highpass_quantization, int highpass_pitch, PIXEL *field1, int pitch1, PIXEL *field2, int pitch2, ROI roi, PIXEL *buffer, size_t buffer_size)
{
	g_cfhd_simd.invert_temporal_quant16s8s_to16s(lowpass, lowpass_quantization, lowpass_pitch, highpass, highpass_quantization, highpass_pitch, field1, pitch1, field2, pitch2, roi, buffer, buffer_size);
}



#if 0
// Invert the temporal transform between two rows of 16-bit signed pixels.
// The lowpass coefficients are 16-bit signed, the highpass are 8-bit signed,
// This routine assumes that the coefficients have already been dequantized.
void InvertTemporalRow16s8sTo16s(PIXEL *lowpass, PIXEL8S *highpass,
								 PIXEL *even, PIXEL *odd, int width)
{
	// Number of elements processed per column iteration
	int column_step = 16;

	// Compute the column where end of row processing must begin
	int post_column = width - (width % column_step);

	__m128i *lowpass_ptr = (__m128i *)lowpass;
	__m128i *highpass_ptr = (__m128i *)highpass;
	__m128i *even_ptr = (__m128i *)even;
	__m128i *odd_ptr = (__m128i *)odd;

	int column;

	// Process column elements in parallel until end of row processing is required
	for (column = 0; column < post_column; column += column_step)
	{
		__m128i lowpass_epi16;		// Eight lowpass coefficient
		__m128i highpass_epi8;		// Sixteen highpass coefficients
		__m128i high_epi16;			// Eight highpass coefficients
		__m128i sign_epi8;			// High sign byte for unpacking
		__m128i even_epi16;			// Result in the even output row
		__m128i odd_epi16;			// Result in the odd output row

		// Check that the pointers to the next groups of pixels are properly aligned
		assert(ISALIGNED16(lowpass_ptr));
		assert(ISALIGNED16(highpass_ptr));

		// Load sixteen highpass coefficients
		highpass_epi8 = _mm_load_si128(highpass_ptr++);
		sign_epi8 = _mm_cmplt_epi8(highpass_epi8, _mm_setzero_si128());

		// Load the first eight lowpass coefficients
		lowpass_epi16 = _mm_load_si128(lowpass_ptr++);

		// Unpack the first (lower) eight highpass coefficients
		high_epi16 = _mm_unpacklo_epi8(highpass_epi8, sign_epi8);

		// Reconstruct eight pixels in the first field
		even_epi16 = _mm_subs_epi16(lowpass_epi16, high_epi16);
		even_epi16 = _mm_srai_epi16(even_epi16, 1);
		_mm_store_si128(even_ptr++, even_epi16);

		// Reconstruct eight pixels in the second field
		odd_epi16 = _mm_adds_epi16(lowpass_epi16, high_epi16);
		odd_epi16 = _mm_srai_epi16(odd_epi16, 1);
		_mm_store_si128(odd_ptr++, odd_epi16);

		// Load the next eight lowpass coefficients
		lowpass_epi16 = _mm_load_si128(lowpass_ptr++);

		// Unpack the second (upper) eight highpass coefficients
		high_epi16 = _mm_unpackhi_epi8(highpass_epi8, sign_epi8);

		// Reconstruct eight pixels in the first field
		even_epi16 = _mm_subs_epi16(lowpass_epi16, high_epi16);
		even_epi16 = _mm_srai_epi16(even_epi16, 1);
		_mm_store_si128(even_ptr++, even_epi16);

		// Reconstruct eight pixels in the second field
		odd_epi16 = _mm_adds_epi16(lowpass_epi16, high_epi16);
		odd_epi16 = _mm_srai_epi16(odd_epi16, 1);
		_mm_store_si128(odd_ptr++, odd_epi16);
	}

	// Check that the loop terminated at the post processing column
	assert(column == post_column);

	// Handle end of row processing for the remaining columns
	for (; column < width; column++)
	{
		// Get the lowpass and highpass coefficients
		PIXEL low = lowpass[column];
		PIXEL high = highpass[column];

		// Reconstruct the pixels in the even and odd rows
		even[column] = (low - high)/2;
		odd[column] = (low + high)/2;
	}
}

#endif


#if 0
// Invert the temporal transform between two rows of 16-bit signed pixels.
// This routine assumes that the coefficients have already been dequantized.
void InvertTemporalRow16s_scalar(PIXEL *lowpass, PIXEL *highpass,
						  PIXEL *even, PIXEL *odd, int width)
{
	// Number of elements processed per column iteration
	int column_step = 8;

	// Compute the column where end of row processing must begin
	int post_column = width - (width % column_step);

	__m128i *lowpass_ptr = (__m128i *)lowpass;
	__m128i *highpass_ptr = (__m128i *)highpass;
	__m128i *even_ptr = (__m128i *)even;
	__m128i *odd_ptr = (__m128i *)odd;

	int column = 0;


	// Handle end of row processing for the remaining columns
	for (; column < width; column++)
	{
		// Get the lowpass and highpass coefficients
		PIXEL low = lowpass[column];
		PIXEL high = highpass[column];

		// Reconstruct the pixels in the even and odd rows
		even[column] = (low - high)/2;
		odd[column] = (low + high)/2;
	}
}

void InvertTemporalRow16s(PIXEL *lowpass, PIXEL *highpass, PIXEL *even, PIXEL *odd, int width)
{
	g_cfhd_simd.invert_temporal_row16s(lowpass, highpass, even, odd, width);
}
#endif



#if 0

// Note: InvertTemporalQuarterRow16s was not finished before the routine
// was split into even and odd versions to handle each output seperately








// Invert the temporal transform at quarter resolution
void InvertTemporalQuarterRow16s(PIXEL *lowpass, PIXEL *highpass, PIXEL *even, PIXEL *odd, int width)
{
	int column_step = 40;	// Number of elements processed per column iteration
	int post_column;		// Column where end of row processing begins

	int column;


	// Compute the column where end of row processing must begin
	post_column = width - (width % column_step);

	// Start at the left column
	column = 0;


	// Handle end of row processing for the remaining columns
	for (; column < width; column++)
	{
		// Get the lowpass and highpass coefficients
		PIXEL low = lowpass[column];
		PIXEL high = highpass[column];

		// Reconstruct the pixels in the even and odd rows
		even[column] = (low - high)/8;
		odd[column] = (low + high)/8;
	}
}



#endif


// Descale by a factor of sixteen and divide by two for the inverse temporal transform
#define QUARTER_RESOLUTION_DESCALING	5
#define QUARTER_RESOLUTION_ROUNDING		(1 << (QUARTER_RESOLUTION_DESCALING - 1))
#define QUARTER_RESOLUTION_PRESCALE		2








void InvertTemporalQuarterEvenRow16s_scalar(PIXEL *lowpass, PIXEL *highpass, PIXEL *output, int width, int precision)
{
	int column_step = 40;	// Number of elements processed per column iteration
	int post_column;		// Column where end of row processing begins

	const int descaling = QUARTER_RESOLUTION_DESCALING;
	const int rounding = QUARTER_RESOLUTION_ROUNDING;
	const int prescale = (precision - 8);

	int column;


	// Compute the column where end of row processing must begin
	post_column = width - (width % column_step);

	// Start at the left column
	column = 0;


	// Handle end of row processing for the remaining columns
	for (; column < width; column++)
	{
		// Get the lowpass and highpass coefficients
		PIXEL low = lowpass[column];
		PIXEL high = highpass[column];

		// Prescale the highpass coefficient
		high >>= prescale;

		// Reconstruct the pixels in the even row
		output[column] = (low - high + rounding) >> descaling;
	}
}

void InvertTemporalQuarterEvenRow16s(PIXEL *lowpass, PIXEL *highpass, PIXEL *output, int width, int precision)
{
	g_cfhd_simd.invert_temporal_quarter_even_row16s(lowpass, highpass, output, width, precision);
}









void InvertTemporalQuarterOddRow16s_scalar(PIXEL *lowpass, PIXEL *highpass, PIXEL *output, int width, int precision)
{
	int column_step = 40;	// Number of elements processed per column iteration
	int post_column;		// Column where end of row processing begins

	const int descaling = QUARTER_RESOLUTION_DESCALING;
	const int rounding = QUARTER_RESOLUTION_ROUNDING;
	const int prescale = (precision - 8);

	int column;


	// Compute the column where end of row processing must begin
	post_column = width - (width % column_step);

	// Start at the left column
	column = 0;


	// Handle end of row processing for the remaining columns
	for (; column < width; column++)
	{
		// Get the lowpass and highpass coefficients
		PIXEL low = lowpass[column];
		PIXEL high = highpass[column];

		// Prescale the highpass coefficient
		high >>= prescale;

		// Reconstruct the pixels in the odd row
		output[column] = (low + high + rounding) >> descaling;
	}
}

void InvertTemporalQuarterOddRow16s(PIXEL *lowpass, PIXEL *highpass, PIXEL *output, int width, int precision)
{
	g_cfhd_simd.invert_temporal_quarter_odd_row16s(lowpass, highpass, output, width, precision);
}


// Descale and pack the pixels in each output row
void CopyQuarterRowToBuffer_scalar(PIXEL **input,
							int num_channels,
							uint8_t *output,
							int width,
							int precision,
							int format)
{
	// Note: This routine swaps the chroma values
	PIXEL16U *y_input_ptr = (PIXEL16U *)input[0];
	PIXEL16U *u_input_ptr = (PIXEL16U *)input[2];
	PIXEL16U *v_input_ptr = (PIXEL16U *)input[1];

	uint8_t *yuv_output_ptr = output;

	// Right shift for converting 16-bit pixels to 8-bit pixels
	const int descale = 4;

	int column;



	// Start procesing at the left column
	column = 0;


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
		y1 >>= descale;
		y2 >>= descale;

		u >>= descale;
		v >>= descale;

		if(format == DECODED_FORMAT_UYVY)
		{
			*(yuv_output_ptr++) = u;
			*(yuv_output_ptr++) = y1;
			*(yuv_output_ptr++) = v;
			*(yuv_output_ptr++) = y2;
		}
		else
		{
			*(yuv_output_ptr++) = y1;
			*(yuv_output_ptr++) = u;
			*(yuv_output_ptr++) = y2;
			*(yuv_output_ptr++) = v;
		}
	}
}

void CopyQuarterRowToBuffer(PIXEL **input, int num_channels, uint8_t *output, int width, int precision, int format)
{
	g_cfhd_simd.copy_quarter_row_to_buffer(input, num_channels, output, width, precision, format);
}
